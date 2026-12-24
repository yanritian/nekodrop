// SPDX-License-Identifier: GPL-2.0-only
#include "iwm7000_fw.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <fstream>

#include "iwm7000reg.h"

const char *const kIwm7000Sha3168 =
    "3afae7bf4bb5fbb83a895ec7ad097b9fd20b7d8794f405c2823cbea5284e65c3";
const char *const kIwm7000Sha7265D =
    "c52bcaa0595f64d5fb32b7db3dd4b832ea7bf78f1037bcafc19d9c0f5c5c617e";

namespace {

constexpr uint32_t kIwlTlvMagic = 0x0A4C5749u; /* "IWL\n" */
constexpr uint32_t kTlvFlags = 18;
constexpr uint32_t kTlvSecRt = 19;
constexpr uint32_t kTlvSecInit = 20;
constexpr uint32_t kTlvNumOfCpu = 27;
constexpr uint32_t kTlvDefaultCalib = 22;
constexpr uint32_t kTlvPhySku = 23;
constexpr uint32_t kTlvApiChangesSet = 29;
constexpr uint32_t kTlvEnabledCapabilities = 30;
constexpr uint32_t kTlvPaging = 32;

static inline uint32_t rd32(const uint8_t *p) {
  uint32_t v;
  std::memcpy(&v, p, 4);
  return v;
}
/* SHA-256 message schedule uses big-endian words (unlike IWL firmware TLVs). */
static inline uint32_t be32(const uint8_t *p) {
  return (uint32_t(p[0]) << 24) | (uint32_t(p[1]) << 16) |
         (uint32_t(p[2]) << 8) | uint32_t(p[3]);
}

inline uint32_t rotl(uint32_t x, unsigned n) { return (x << n) | (x >> (32 - n)); }
inline uint32_t rotr(uint32_t x, unsigned n) { return (x >> n) | (x << (32 - n)); }

} // namespace

std::string iwm7000_sha256_hex(const uint8_t *data, size_t len) {
  static constexpr uint32_t kK[64] = {
      0x428a2f98u, 0x71374491u, 0xb5c0fbcfu, 0xe9b5dba5u, 0x3956c25bu, 0x59f111f1u,
      0x923f82a4u, 0xab1c5ed5u, 0xd807aa98u, 0x12835b01u, 0x243185beu, 0x550c7dc3u,
      0x72be5d74u, 0x80deb1feu, 0x9bdc06a7u, 0xc19bf174u, 0xe49b69c1u, 0xefbe4786u,
      0x0fc19dc6u, 0x240ca1ccu, 0x2de92c6fu, 0x4a7484aau, 0x5cb0a9dcu, 0x76f988dau,
      0x983e5152u, 0xa831c66du, 0xb00327c8u, 0xbf597fc7u, 0xc6e00bf3u, 0xd5a79147u,
      0x06ca6351u, 0x14292967u, 0x27b70a85u, 0x2e1b2138u, 0x4d2c6dfcu, 0x53380d13u,
      0x650a7354u, 0x766a0abbu, 0x81c2c92eu, 0x92722c85u, 0xa2bfe8a1u, 0xa81a664bu,
      0xc24b8b70u, 0xc76c51a3u, 0xd192e819u, 0xd6990624u, 0xf40e3585u, 0x106aa070u,
      0x19a4c116u, 0x1e376c08u, 0x2748774cu, 0x34b0bcb5u, 0x391c0cb3u, 0x4ed8aa4au,
      0x5b9cca4fu, 0x682e6ff3u, 0x748f82eeu, 0x78a5636fu, 0x84c87814u, 0x8cc70208u,
      0x90befffau, 0xa4506cebu, 0xbef9a3f7u, 0xc67178f2u};

  uint32_t h[8] = {0x6a09e667u, 0xbb67ae85u, 0x3c6ef372u, 0xa54ff53au,
                   0x510e527fu, 0x9b05688cu, 0x1f83d9abu, 0x5be0cd19u};
  uint64_t bit_len = static_cast<uint64_t>(len) * 8u;
  size_t padded = ((len + 9u + 63u) / 64u) * 64u;
  std::vector<uint8_t> buf(padded, 0);
  if (len) std::memcpy(buf.data(), data, len);
  buf[len] = 0x80u;
  for (unsigned i = 0; i < 8; i++) {
    buf[padded - 1 - i] = static_cast<uint8_t>((bit_len >> (8 * i)) & 0xFFu);
  }

  for (size_t off = 0; off < padded; off += 64) {
    uint32_t w[64];
    for (unsigned i = 0; i < 16; i++) w[i] = be32(buf.data() + off + 4 * i);
    for (unsigned i = 16; i < 64; i++) {
      const uint32_t s0 = rotr(w[i - 15], 7) ^ rotr(w[i - 15], 18) ^ (w[i - 15] >> 3);
      const uint32_t s1 = rotr(w[i - 2], 17) ^ rotr(w[i - 2], 19) ^ (w[i - 2] >> 10);
      w[i] = w[i - 16] + s0 + w[i - 7] + s1;
    }
    uint32_t a = h[0], b = h[1], c = h[2], d = h[3];
    uint32_t e = h[4], f = h[5], g = h[6], hh = h[7];
    for (unsigned i = 0; i < 64; i++) {
      const uint32_t s1 = rotr(e, 6) ^ rotr(e, 11) ^ rotr(e, 25);
      const uint32_t ch = (e & f) ^ (~e & g);
      const uint32_t t1 = hh + s1 + ch + kK[i] + w[i];
      const uint32_t s0 = rotr(a, 2) ^ rotr(a, 13) ^ rotr(a, 22);
      const uint32_t maj = (a & b) ^ (a & c) ^ (b & c);
      const uint32_t t2 = s0 + maj;
      hh = g; g = f; f = e; e = d + t1;
      d = c; c = b; b = a; a = t1 + t2;
    }
    h[0] += a; h[1] += b; h[2] += c; h[3] += d;
    h[4] += e; h[5] += f; h[6] += g; h[7] += hh;
  }

  char out[65];
  for (unsigned i = 0; i < 8; i++) std::snprintf(out + i * 8, 9, "%08x", h[i]);
  out[64] = '\0';
  return out;
}

bool iwm7000_load_firmware_file(const std::string &path, const std::string &expected_sha,
                                Iwm7000FwImage &out, std::string &error) {
  std::ifstream f(path, std::ios::binary | std::ios::ate);
  if (!f) {
    error = "cannot open firmware file: " + path;
    return false;
  }
  const auto sz = f.tellg();
  if (sz < 80) {
    error = "firmware file too short: " + path;
    return false;
  }
  out = Iwm7000FwImage{};
  out.raw.resize(static_cast<size_t>(sz));
  f.seekg(0);
  if (!f.read(reinterpret_cast<char *>(out.raw.data()), sz)) {
    error = "failed reading firmware file: " + path;
    return false;
  }

  const uint8_t *buf = out.raw.data();
  const size_t len = out.raw.size();
  if (rd32(buf) != 0 || rd32(buf + 4) != kIwlTlvMagic) {
    error = "not a valid IWL TLV firmware image (bad magic)";
    return false;
  }
  out.sha256_hex = iwm7000_sha256_hex(buf, len);
  if (!expected_sha.empty() && out.sha256_hex != expected_sha) {
    error = "firmware SHA-256 mismatch: got " + out.sha256_hex + ", expected " + expected_sha;
    return false;
  }

  char human[65]{};
  std::memcpy(human, buf + 8, 64);
  out.version_str = human;
  out.build = rd32(buf + 76);
  const uint32_t ver = rd32(buf + 72);
  /* 7000-series (API 29) stores the API version in the low byte: 0x1D = 29. */
  out.api_ver = ver & 0xFFu;

  size_t pos = 80;
  while (pos + 8 <= len) {
    const uint32_t t = rd32(buf + pos);
    const uint32_t l = rd32(buf + pos + 4);
    pos += 8;
    if (l > len - pos) {
      error = "truncated TLV in firmware file";
      return false;
    }
    const uint8_t *v = buf + pos;

    switch (t) {
      case kTlvSecRt:
      case kTlvSecInit: {
        if (l >= 4) {
          Iwm7000FwSect s;
          s.devoff = rd32(v);
          s.data = v + 4;
          s.len = l - 4;
          if (t == kTlvSecRt) out.regular.push_back(s);
          else out.init.push_back(s);
        }
        break;
      }
      case kTlvDefaultCalib: {
        if (l >= 12) {
          const uint32_t utype = rd32(v);
          if (utype < 2) {
            out.calib_flow[utype] = rd32(v + 4);
            out.calib_event[utype] = rd32(v + 8);
          }
        }
        break;
      }
      case kTlvPhySku: {
        if (l >= 4) out.phy_config = rd32(v);
        break;
      }
      case kTlvNumOfCpu: {
        if (l >= 4) out.num_cpu = rd32(v);
        break;
      }
      case kTlvFlags: {
        if (l >= 4) out.tlv_flags = rd32(v);
        break;
      }
      case kTlvApiChangesSet: {
        if (l >= 8) {
          const uint32_t idx = rd32(v);
          const uint32_t flags = rd32(v + 4);
          if (idx < out.api_bits.size()) out.api_bits[idx] |= flags;
        }
        break;
      }
      case kTlvEnabledCapabilities: {
        if (l >= 8) {
          const uint32_t idx = rd32(v);
          const uint32_t flags = rd32(v + 4);
          if (idx < out.capa_bits.size()) out.capa_bits[idx] |= flags;
        }
        break;
      }
      case kTlvPaging: {
        if (l >= 4) out.paging_mem_size = rd32(v);
        break;
      }
      default:
        break;
    }

    const size_t aligned = (static_cast<size_t>(l) + 3u) & ~size_t(3u);
    if (aligned > len - pos) break;
    pos += aligned;
  }

  if (out.init.empty() || out.regular.empty()) {
    error = "firmware missing INIT or REGULAR sections";
    return false;
  }
  return true;
}
