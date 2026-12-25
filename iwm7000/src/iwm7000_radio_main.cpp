// SPDX-License-Identifier: GPL-2.0-only
// nekodrop NPP-Radio v1 daemon for Intel Wireless-AC 3168 (8086:24FB, 7000-series).
// Speaks \\.\pipe\winawdl-radio (radio_link.h) to awdld.exe; On-Demand only.
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <timeapi.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <filesystem>
#include <mutex>
#include <span>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#include "awdl_policy.h"
#include "iwm7000.h"
#include "pipe_server.h"
#include "plat.h"
#include "radio_link.h"

namespace {

std::atomic<bool> g_stop{false};

BOOL WINAPI ctrl_handler(DWORD) {
  g_stop.store(true);
  return TRUE;
}

bool service_stdin_available() {
  const HANDLE h = GetStdHandle(STD_INPUT_HANDLE);
  return h != nullptr && h != INVALID_HANDLE_VALUE && GetFileType(h) == FILE_TYPE_PIPE;
}

void read_service_stdin() {
  const HANDLE h = GetStdHandle(STD_INPUT_HANDLE);
  std::string pending;
  std::array<char, 256> buf{};
  while (!g_stop.load()) {
    DWORD avail = 0;
    if (!PeekNamedPipe(h, nullptr, 0, nullptr, &avail, nullptr)) break;
    if (avail == 0) { Sleep(10); continue; }
    const DWORD req = (std::min)(avail, static_cast<DWORD>(buf.size()));
    DWORD got = 0;
    if (!ReadFile(h, buf.data(), req, &got, nullptr) || got == 0) break;
    pending.append(buf.data(), got);
    for (;;) {
      const size_t nl = pending.find('\n');
      if (nl == std::string::npos) break;
      std::string line = pending.substr(0, nl);
      pending.erase(0, nl + 1);
      if (!line.empty() && line.back() == '\r') line.pop_back();
      if (line == "quit") { g_stop.store(true); return; }
    }
  }
  if (!pending.empty() && pending.back() == '\r') pending.pop_back();
  if (pending == "quit") g_stop.store(true);
}

void log_line(const std::string &s) {
  std::printf("radio: %s\n", s.c_str());
  std::fflush(stdout);
}

std::filesystem::path exe_dir() {
  wchar_t p[MAX_PATH]{};
  const DWORD n = GetModuleFileNameW(nullptr, p, MAX_PATH);
  if (n == 0 || n >= MAX_PATH) return L".";
  return std::filesystem::path(p).parent_path();
}

std::string expected_sha_for(const std::string &path) {
  const std::string name = std::filesystem::path(path).filename().string();
  if (name.find("3168") != std::string::npos) return kIwm7000Sha3168;
  if (name.find("7265D") != std::string::npos || name.find("7265d") != std::string::npos) {
    return kIwm7000Sha7265D;
  }
  return {}; /* custom --fw path: no pinned hash */
}

std::string resolve_firmware_path(const std::string &explicit_dir, bool prefer_7265d) {
  static constexpr const char *kNames[] = {
      "iwlwifi-3168-29.ucode",
      "iwlwifi-7265D-29.ucode",
  };
  std::vector<std::filesystem::path> cands;
  if (!explicit_dir.empty()) {
    const std::filesystem::path p(explicit_dir);
    for (const char *name : kNames) cands.push_back(p / name);
    cands.push_back(p);
  }
  const auto ed = exe_dir();
  if (prefer_7265d) {
    cands.push_back(ed / "firmware" / kNames[1]);
    cands.push_back(ed / kNames[1]);
    cands.push_back(ed / ".." / ".." / "third_party" / "linux-firmware-iwm7000" / kNames[1]);
  }
  for (const char *name : kNames) cands.push_back(ed / "firmware" / name);
  for (const char *name : kNames) cands.push_back(ed / name);
  cands.push_back(ed / ".." / ".." / "third_party" / "linux-firmware-iwm7000" / kNames[0]);
  cands.push_back(ed / ".." / ".." / "third_party" / "ForbiddenItlwm" / "itlwm" / "firmware" / "iwm-3168-29");
  std::error_code ec;
  for (const auto &c : cands) {
    if (std::filesystem::is_regular_file(c, ec)) return c.string();
  }
  return cands.front().string();
}

uint16_t channel_to_mhz(uint8_t ch) {
  if (ch >= 1 && ch <= 13) return static_cast<uint16_t>(2407 + ch * 5);
  if (ch == 14) return 2484;
  return static_cast<uint16_t>(5000 + ch * 5);
}

#pragma pack(push, 1)
struct MinimalRadiotap {
  uint8_t version;
  uint8_t pad;
  uint16_t length;
  uint32_t present;
  uint16_t freq_mhz;
  uint16_t flags;
  int8_t dbm;
  uint8_t pad2;
};
#pragma pack(pop)
static_assert(sizeof(MinimalRadiotap) == 14);

struct TxRadiotapInfo {
  bool no_ack = false;
  uint8_t legacy_mbps_x2 = 0;
  bool has_mcs = false;
  uint8_t mcs_idx = 0;
  uint8_t mcs_bw = 0;
  bool mcs_sgi = false;
};

bool parse_tx_radiotap(std::span<const uint8_t> pkt, std::span<const uint8_t> &frame,
                       TxRadiotapInfo &info) {
  if (pkt.size() < 8 || pkt[0] != 0) return false;
  const uint16_t rt_len = static_cast<uint16_t>(pkt[2] | (pkt[3] << 8));
  if (rt_len < 8 || rt_len >= pkt.size()) return false;
  frame = pkt.subspan(rt_len);
  if (frame.size() < 16) return false;
  info = TxRadiotapInfo{};
  info.no_ack = (frame[4] & 1u) != 0;
  auto le32 = [&](size_t off) -> uint32_t {
    return uint32_t(pkt[off]) | (uint32_t(pkt[off + 1]) << 8) |
           (uint32_t(pkt[off + 2]) << 16) | (uint32_t(pkt[off + 3]) << 24);
  };
  const uint32_t present0 = le32(4);
  size_t pos = 8;
  uint32_t cur = present0;
  while (cur & (1u << 31)) {
    if (pos + 4 > rt_len) return false;
    cur = le32(pos);
    pos += 4;
  }
  struct Field { uint8_t align, size; };
  static constexpr std::array<Field, 22> kFields{{
      {8, 8}, {1, 1}, {1, 1}, {2, 4}, {2, 2}, {1, 1}, {1, 1}, {2, 2},
      {2, 2}, {2, 2}, {1, 1}, {1, 1}, {1, 1}, {1, 1}, {2, 2}, {2, 2},
      {1, 1}, {1, 1}, {4, 8}, {1, 3}, {4, 8}, {2, 12},
  }};
  for (size_t bit = 0; bit < kFields.size(); bit++) {
    if (!(present0 & (1u << bit))) continue;
    pos = (pos + kFields[bit].align - 1) & ~size_t(kFields[bit].align - 1);
    if (pos + kFields[bit].size > rt_len) return false;
    if (bit == 2 && pkt[pos] > 0) info.legacy_mbps_x2 = pkt[pos];
    else if (bit == 15) {
      const uint16_t tx_flags = static_cast<uint16_t>(pkt[pos] | (pkt[pos + 1] << 8));
      if (tx_flags & 0x0008u) info.no_ack = true;
    } else if (bit == 19) {
      const uint8_t known = pkt[pos], flags = pkt[pos + 1], mcs = pkt[pos + 2];
      if (known & 0x02u) {
        info.has_mcs = true;
        info.mcs_idx = mcs;
        info.mcs_bw = (known & 0x01u) ? (flags & 0x03u) : 0;
        info.mcs_sgi = (known & 0x04u) && ((flags & 0x04u) != 0);
      }
    }
    pos += kFields[bit].size;
  }
  return true;
}

/* 3168 is 1x1: never use 2SS MIMO rates. */
uint32_t choose_iwm7000_rate(uint8_t ch, uint8_t active_width, uint8_t valid_ant,
                             bool is_data, bool is_unicast, const TxRadiotapInfo &info) {
  /* iwm7000reg.h has VHT/LDPC/SGI/ANT masks but not these width/NSS constants;
   * keep them local (hal_iwm/rs.h, iwmradio/src/iwmreg.h). VHT bits 5:4 hold
   * (NSS - 1), so a 1x1 station like 3168 must leave them at 0. */
  constexpr uint32_t kRateVhtMcsNssPos = 4;
  constexpr uint32_t kRateMcsChanWidth40 = 1u << 11;
  constexpr uint32_t kRateMcsChanWidth80 = 2u << 11;
  const uint32_t ant = (valid_ant & 1u) ? IWM_RATE_MCS_ANT_A_MSK : IWM_RATE_MCS_ANT_B_MSK;
  if (ch <= 14) {
    if (is_data && is_unicast) return 0x09u | ant; /* 24 Mbps OFDM */
    return 0x0Du | ant;                            /* 6 Mbps OFDM */
  }
  if (!is_data || !is_unicast) return 0x0Du | ant; /* AWDL PSF/MIF Action: 6 Mbps OFDM */
  (void)info;
  /* 5 GHz unicast data: 1x1 VHT MCS9 + SGI + LDPC + 80 MHz (433 Mbps PHY).
   * Assumes the AWDL peer (iPhone) supports 802.11ac 1SS 80 MHz; the 3168 is
   * 1x1, so NSS-1 = 0 and bit 26 (VHT) replaces bit 8 (HT): HT+80 MHz
   * (0x7107) made 3168-29 LMAC assert (id 0x1049), VHT+80 is legal. */
  if (active_width >= 80) {
    return 0x09u | (0u << kRateVhtMcsNssPos) | IWM_RATE_MCS_VHT_MSK |
           IWM_RATE_MCS_LDPC_MSK | kRateMcsChanWidth80 | IWM_RATE_MCS_SGI_MSK | ant;
  }
  /* Below 80 MHz: 1x1 HT MCS 7 + SGI, capped at 40 MHz (HT has no 80 MHz). */
  const uint32_t width = (active_width >= 40) ? kRateMcsChanWidth40 : 0;
  return 0x07u | IWM_RATE_MCS_HT_MSK | width | IWM_RATE_MCS_SGI_MSK | ant;
}

std::string mac_fmt(const uint8_t m[6]) {
  char buf[24];
  std::snprintf(buf, sizeof(buf), "%02x:%02x:%02x:%02x:%02x:%02x",
                m[0], m[1], m[2], m[3], m[4], m[5]);
  return buf;
}

struct PendingCmd {
  uint16_t type = 0;
  std::vector<uint8_t> payload;
  uint64_t at_us = 0;
};

} // namespace

int main(int argc, char **argv) {
  if (argc < 2) {
    std::fputs("usage: nekodrop-radio-iwm7000 <channel> [--width 20|40|80] [--country XX] "
               "[--fw-dir DIR] [--fw PATH] [--fw-7265d] [--no-fw-sha] [--bt-coex 1|2|3] [--txop US]\n",
               stderr);
    return 2;
  }
  int init_ch = std::atoi(argv[1]);
  if (init_ch <= 0 || init_ch > 165) {
    std::fputs("nekodrop-radio-iwm7000: invalid channel\n", stderr);
    return 2;
  }

  int width = (init_ch <= 14) ? 20 : 80;
  int width_5g = 80;
  std::string country, fw_dir, fw_explicit;
  bool prefer_7265d = false, verify_fw_sha = true;
  uint32_t bt_coex = IWM_BT_COEX_WIFI;
  uint16_t edca_txop_us = 0;

  for (int i = 2; i < argc; i++) {
    const std::string_view a(argv[i]);
    if (a == "--width" && i + 1 < argc) {
      width = std::atoi(argv[++i]);
      if (width != 20 && width != 40 && width != 80) width = (init_ch <= 14) ? 20 : 80;
      if (init_ch > 14) width_5g = width;
    } else if (a == "--country" && i + 1 < argc) {
      country = argv[++i];
      for (char &c : country) if (c >= 'a' && c <= 'z') c = static_cast<char>(c - 'a' + 'A');
    } else if (a == "--fw-dir" && i + 1 < argc) {
      fw_dir = argv[++i];
    } else if (a == "--fw" && i + 1 < argc) {
      fw_explicit = argv[++i];
    } else if (a == "--fw-7265d") {
      prefer_7265d = true;
    } else if (a == "--no-fw-sha") {
      verify_fw_sha = false;
    } else if (a == "--bt-coex" && i + 1 < argc) {
      bt_coex = static_cast<uint32_t>(std::atoi(argv[++i]));
      if (bt_coex > 3) bt_coex = IWM_BT_COEX_WIFI;
    } else if (a == "--txop" && i + 1 < argc) {
      const int v = std::atoi(argv[++i]);
      if (v >= 0 && v <= 8160) edca_txop_us = static_cast<uint16_t>(v);
    } else if (a == "--he80" || a == "--json-events" || a == "--aggregate" ||
               a == "--fast-unlock" || a == "--coex-plan") {
      /* Accepted and ignored cleanly (On-Demand only) */
    } else if ((a == "--tx-window" || a == "--sta-config" || a == "--family") && i + 1 < argc) {
      i++;
    }
  }

  SetConsoleCtrlHandler(ctrl_handler, TRUE);
  const bool hires = (timeBeginPeriod(1) == TIMERR_NOERROR);
  std::thread stdin_thread;
  if (service_stdin_available()) stdin_thread = std::thread(read_service_stdin);

  Iwm7000Options opt;
  opt.fw_path = fw_explicit.empty() ? resolve_firmware_path(fw_dir, prefer_7265d) : fw_explicit;
  opt.fw_sha256 = verify_fw_sha ? expected_sha_for(opt.fw_path) : std::string{};
  opt.bt_coex = bt_coex;
  opt.edca_txop_us = edca_txop_us;
  opt.verbose = true;

  Iwm7000Device dev([](const std::string &s) { log_line(s); }, opt);

  auto shutdown = [&](bool failed) {
    g_stop.store(true);
    if (stdin_thread.joinable()) stdin_thread.join();
    dev.stop();
    if (hires) timeEndPeriod(1);
    return failed ? 1 : 0;
  };

  std::string err;
  if (!dev.start(err)) {
    log_line("bring-up failed: " + err);
    return shutdown(true);
  }
  if (g_stop.load()) return shutdown(false);
  if (country.size() == 2 && country != "ZZ" && country != "00") {
    dev.set_country(country);
    log_line("event: country " + country);
  }

  std::array<uint8_t, 6> own_mac = dev.hw_mac();
  own_mac[0] = (own_mac[0] | 0x02u) & ~0x01u;

  if (!dev.start_monitor(static_cast<uint8_t>(init_ch), static_cast<unsigned>(width), own_mac.data())) {
    log_line("bring-up failed: start_monitor failed");
    return shutdown(true);
  }
  if (g_stop.load()) return shutdown(false);

  auto stopping = []() -> bool { return g_stop.load(); };
  PipeServer pipe(RADIO_LINK_PIPE_NAME, stopping, 1u << 19);
  if (!pipe.valid()) {
    log_line("bring-up failed: cannot create named pipe " RADIO_LINK_PIPE_NAME);
    return shutdown(true);
  }

  std::mutex pipe_mu;
  uint64_t pipe_session = 0;
  bool hello_sent = false;
  std::deque<PendingCmd> cmds;

  uint8_t active_ch = static_cast<uint8_t>(init_ch);
  uint8_t active_width = static_cast<uint8_t>(width);
  std::array<uint8_t, 6> bssid_filter{};
  bool filter_active = false;

  log_line("event: channel " + std::to_string(active_ch) + " active");
  log_line("tx_ant=0x" + std::to_string(dev.valid_tx_ant()) +
           " rx_ant=0x" + std::to_string(dev.valid_rx_ant()) +
           " edca_txop=" + std::to_string(edca_txop_us) + "us");
  log_line("ready on channel " + std::to_string(active_ch) + ", waiting for a client");

  std::thread reader([&]() {
    while (!stopping()) {
      if (!pipe.wait_for_client()) continue;
      {
        std::lock_guard lk(pipe_mu);
        const radio_link_hello hello{RADIO_LINK_VERSION, active_ch, active_width,
                                     {pipe.shm_cap_flag(), 0}};
        if (!pipe.send_hello(hello)) { pipe.drop_client(); continue; }
        ++pipe_session;
        hello_sent = true;
        log_line(std::string("client connected (shm=") + (pipe.shm_cap_flag() ? "1)" : "0)"));
      }
      while (!stopping() && pipe.connected()) {
        radio_link_header hdr{};
        if (!pipe.read_exact(&hdr, sizeof(hdr))) break;
        if (hdr.length > RADIO_LINK_MAX_PAYLOAD) break;
        std::vector<uint8_t> payload(hdr.length);
        if (hdr.length && !pipe.read_exact(payload.data(), hdr.length)) break;
        std::lock_guard lk(pipe_mu);
        if (cmds.size() >= 4096) break;
        cmds.push_back({hdr.type, std::move(payload), now_us()});
      }
      {
        std::lock_guard lk(pipe_mu);
        hello_sent = false;
        cmds.clear();
        pipe.drop_client();
        log_line("client gone");
      }
    }
  });

  awdl::PeerCountry peer_country;
  std::array<uint8_t, 16> peer_seq{};
  unsigned peer_5g = 0;
  std::deque<PendingCmd> tx_q, local_q;
  uint64_t session = 0;
  bool client_addr_set = false, failed = false;
  uint64_t rx_total = 0, rx_awdl = 0, rx_fwd = 0, tx_sent = 0;
  auto last_stat = std::chrono::steady_clock::now();

  while (!stopping()) {
    local_q.clear();
    {
      std::lock_guard lk(pipe_mu);
      const uint64_t next_s = hello_sent ? pipe_session : 0;
      if (session != next_s) {
        session = next_s;
        tx_q.clear();
        client_addr_set = false;
        filter_active = false;
      }
      local_q.swap(cmds);
    }

    for (auto &c : local_q) {
      if (c.type == RADIO_LINK_TX) {
        if (tx_q.size() < 1024) tx_q.push_back(std::move(c));
      } else if (c.type == RADIO_LINK_SET_CHANNEL && c.payload.size() == 1) {
        const uint8_t next_ch = c.payload[0];
        if (next_ch != 0 && next_ch != active_ch) {
          const uint8_t next_w = static_cast<uint8_t>(next_ch <= 14 ? 20 : width_5g);
          if (!dev.set_channel(next_ch, next_w)) {
            log_line("channel move to " + std::to_string(next_ch) + " skipped (staying on " +
                     std::to_string(active_ch) + ")");
          } else {
            tx_q.clear();
            std::lock_guard lk(pipe_mu);
            active_ch = next_ch;
            active_width = next_w;
            log_line("event: channel " + std::to_string(active_ch) + " active");
          }
        }
      } else if (c.type == RADIO_LINK_SET_ADDRESS && c.payload.size() == 6) {
        std::memcpy(own_mac.data(), c.payload.data(), 6);
        if (!dev.set_mac_address(own_mac.data())) log_line("set_mac_address failed");
        else { client_addr_set = true; log_line("address set to " + mac_fmt(own_mac.data())); }
      } else if (c.type == RADIO_LINK_SET_BSSID_FILTER && c.payload.size() == 6) {
        std::memcpy(bssid_filter.data(), c.payload.data(), 6);
        filter_active = std::any_of(bssid_filter.begin(), bssid_filter.end(),
                                    [](uint8_t b) { return b != 0; });
      }
    }

    if (client_addr_set) {
      std::lock_guard lk(pipe_mu);
      if (hello_sent && session == pipe_session) {
        PendingCmd shm_tx{RADIO_LINK_TX, {}, now_us()};
        while (tx_q.size() < 1024 && pipe.pop_shm_tx(shm_tx.payload)) {
          tx_q.push_back(std::move(shm_tx));
          shm_tx.payload.clear();
        }
      }
    }

    /* 1x1 / 7000 conservative TX pacing: one frame at a time until first ACKs arrive. */
    const uint16_t max_inflight = (dev.tx_acked_count() + dev.tx_failed_count() < 25) ? 1u : 8u;
    while (client_addr_set && !tx_q.empty() && dev.tx_queued() < max_inflight) {
      const auto &c = tx_q.front();
      std::span<const uint8_t> frame;
      TxRadiotapInfo rt_info;
      if (parse_tx_radiotap(c.payload, frame, rt_info) && frame.size() >= 24) {
        const bool is_data = (frame[0] & 0x0Cu) == 0x08u;
        const bool is_unicast = (frame[4] & 1u) == 0;
        if (!is_data && now_us() > c.at_us && (now_us() - c.at_us) > 40000) {
          tx_q.pop_front();
          continue;
        }
        const uint32_t rate = choose_iwm7000_rate(active_ch, active_width, dev.valid_tx_ant(),
                                                  is_data, is_unicast, rt_info);
        const bool expect_ack = is_unicast && !rt_info.no_ack;
        if (dev.transmit_frame(frame.data(), frame.size(), expect_ack, rate)) tx_sent++;
      }
      tx_q.pop_front();
    }

    bool any_rx = false;
    const int n = dev.poll([&](const Iwm7000RxFrame &f) {
      rx_total++;
      if (f.len < 24) return;
      if (std::memcmp(f.data + 10, own_mac.data(), 6) == 0) return;
      if (filter_active && std::memcmp(f.data + 16, bssid_filter.data(), 6) != 0) return;

      if (awdl::is_awdl_action(f.data, f.len)) {
        rx_awdl++;
        std::array<uint8_t, 16> slots{};
        if (awdl::peer_sequence(f.data, f.len, slots.data()) && slots != peer_seq) {
          peer_seq = slots;
          const unsigned pch = awdl::peer_channel(peer_seq.data());
          if (pch && pch != peer_5g) {
            peer_5g = pch;
            log_line("event: peer-channel " + std::to_string(pch));
          }
        }
        char cc[3]{};
        if (awdl::peer_country(f.data, f.len, cc) && peer_country.note(cc)) {
          log_line("event: peer-country " + std::string(peer_country.confirmed));
        }
      }

      if (!client_addr_set) return;
      MinimalRadiotap rt{};
      rt.version = 0;
      rt.length = sizeof(rt);
      rt.present = (1u << 3) | (1u << 5);
      rt.freq_mhz = channel_to_mhz(f.channel ? f.channel : active_ch);
      rt.flags = (active_ch <= 14) ? 0x0080u : 0x0100u;
      rt.dbm = f.rssi_dbm;
      if (pipe.queue_rx({reinterpret_cast<const uint8_t *>(&rt), sizeof(rt)},
                        {f.data, f.len})) {
        rx_fwd++;
        any_rx = true;
      }
    });

    if (n < 0 || !dev.healthy()) {
      log_line("firmware/DMA error: device unhealthy; stopping for clean Windows driver handback");
      failed = true;
      break;
    }
    if (any_rx) pipe.flush_send();

    const auto now_tp = std::chrono::steady_clock::now();
    if (std::chrono::duration_cast<std::chrono::seconds>(now_tp - last_stat).count() >= 10) {
      last_stat = now_tp;
      char rbuf[64];
      std::snprintf(rbuf, sizeof(rbuf), " last_st=0x%04X last_rnf=0x%08X",
                    dev.last_tx_status(), dev.last_tx_rate());
      log_line("stats ch=" + std::to_string(active_ch) + " rx=" + std::to_string(rx_total) +
               " awdl=" + std::to_string(rx_awdl) + " fwd=" + std::to_string(rx_fwd) +
               " tx=" + std::to_string(tx_sent) + " ack=" + std::to_string(dev.tx_acked_count()) +
               " fail=" + std::to_string(dev.tx_failed_count()) +
               " closed_rb=" + std::to_string(dev.rx_closed_rb()) + rbuf);
    }
    if (n == 0 && tx_q.empty()) delay_us(200);
  }

  g_stop.store(true);
  if (reader.joinable()) reader.join();
  return shutdown(failed);
}
