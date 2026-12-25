// SPDX-License-Identifier: GPL-2.0-only
// Intel Wireless-AC 3168 (8086:24FB, 7000-series / API 29) bring-up implementation.
#include "iwm7000.h"

#include <windows.h>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <sstream>

#include "awdl_policy.h"
#include "plat.h"

namespace {

constexpr uint16_t kIntelVendor = 0x8086;
constexpr uint16_t kDev3168 = 0x24FB;
constexpr uint64_t kDmaCeiling32Bit = 1ULL << 32;
constexpr uint64_t kDmaCeiling36Bit = 1ULL << 36;
constexpr uint32_t kFwChunkMax = 32768; /* 8 contiguous pages; conservative for AWE */
constexpr size_t kDmaScanPages = 65536;
constexpr size_t kDmaMinPages = 4096;
constexpr int kDmaGrowRounds = 6;
constexpr uint32_t kTxTb0Size = 20;
/* Firmware SCD window is IWM_FRAME_LIMIT (64) for a Block Ack queue; frames
 * in excess wait in _agg.pending so nothing is ever dropped while negotiating. */
constexpr unsigned kAggQueueCap = IWM_FRAME_LIMIT;
constexpr size_t kAggPendingCap = 256;
constexpr uint64_t kAggStallTimeoutUS = 3000000;
constexpr uint64_t kAggIdleEndUS = awdl::kBaTxIdleEndUS;
constexpr uint64_t kAggStatusIntervalUS = 5000000;

std::string hex32(uint32_t v) {
  char buf[16];
  std::snprintf(buf, sizeof(buf), "0x%08X", v);
  return buf;
}
std::string hex16(uint16_t v) {
  char buf[16];
  std::snprintf(buf, sizeof(buf), "0x%04X", v);
  return buf;
}
std::string mac_str(const uint8_t m[6]) {
  char buf[24];
  std::snprintf(buf, sizeof(buf), "%02x:%02x:%02x:%02x:%02x:%02x",
                m[0], m[1], m[2], m[3], m[4], m[5]);
  return buf;
}

int primary80_ctrl_pos(uint8_t ch) {
  static constexpr uint8_t kStarts[] = {36, 52, 100, 116, 132, 149};
  for (uint8_t s : kStarts) {
    if (ch == s) return IWM_PHY_VHT_CTRL_POS_2_BELOW;
    if (ch == s + 4) return IWM_PHY_VHT_CTRL_POS_1_BELOW;
    if (ch == s + 8) return IWM_PHY_VHT_CTRL_POS_1_ABOVE;
    if (ch == s + 12) return IWM_PHY_VHT_CTRL_POS_2_ABOVE;
  }
  return -1;
}

int primary40_ctrl_pos(uint8_t ch) {
  if (ch >= 1 && ch <= 7) return IWM_PHY_VHT_CTRL_POS_1_BELOW;
  if (ch >= 8 && ch <= 13) return IWM_PHY_VHT_CTRL_POS_1_ABOVE;
  static constexpr uint8_t kPairs[] = {36, 44, 52, 60, 100, 108, 116, 124, 132, 140, 149, 157};
  for (uint8_t s : kPairs) {
    if (ch == s) return IWM_PHY_VHT_CTRL_POS_1_BELOW;
    if (ch == s + 4) return IWM_PHY_VHT_CTRL_POS_1_ABOVE;
  }
  return -1;
}

size_t ieee80211_hdrlen(const uint8_t *frame, size_t len) {
  if (len < 2) return 0;
  const uint8_t fc0 = frame[0], fc1 = frame[1];
  const uint8_t type = fc0 & 0x0Cu;
  const uint8_t subtype = (fc0 >> 4) & 0x0Fu;
  if (type == 0x04) {
    if (subtype == 0x0C || subtype == 0x0D) return 10;
    return 16;
  }
  size_t hlen = 24;
  if (type == 0x08) {
    if ((fc1 & 0x03) == 0x03) hlen += 6;
    if (subtype & 0x08) hlen += 2;
  }
  if ((fc1 & 0x80) && (type == 0x00 || (type == 0x08 && (subtype & 0x08)))) hlen += 4;
  return hlen;
}

} // namespace

Iwm7000Device::Iwm7000Device(LogFn log_fn, Iwm7000Options opt)
    : _log(std::move(log_fn)), _opt(std::move(opt)) {}

Iwm7000Device::~Iwm7000Device() { stop(); }

/* ---- Low-level MMIO / PRPH / SRAM helpers ---- */

uint32_t Iwm7000Device::rd(uint32_t off) { return _proxy.read32(off); }
void Iwm7000Device::wr(uint32_t off, uint32_t val) { _proxy.write32(off, val); }
void Iwm7000Device::wr8(uint32_t off, uint8_t val) { _proxy.write8(off, val); }
void Iwm7000Device::setb(uint32_t off, uint32_t bits) { _proxy.set_bits(off, bits); }
void Iwm7000Device::clrb(uint32_t off, uint32_t bits) { _proxy.clear_bits(off, bits); }

std::string Iwm7000Device::reg_snapshot() {
  char b[256];
  std::snprintf(b, sizeof(b),
                "CSR_INT=0x%08X CSR_INT_MASK=0x%08X FH_INT=0x%08X "
                "HW_IF_CFG=0x%08X GP_CNTRL=0x%08X CSR_RESET=0x%08X",
                rd(IWM_CSR_INT), rd(IWM_CSR_INT_MASK), rd(IWM_CSR_FH_INT_STATUS),
                rd(IWM_CSR_HW_IF_CONFIG_REG), rd(IWM_CSR_GP_CNTRL), rd(IWM_CSR_RESET));
  return b;
}

bool Iwm7000Device::wait_for(const char *what, uint32_t watch_reg,
                             const std::function<bool()> &pred, unsigned timeout_ms) {
  const auto t0 = std::chrono::steady_clock::now();
  const auto deadline = t0 + std::chrono::milliseconds(timeout_ms);
  uint32_t last = 0;
  for (;;) {
    if (pred()) return true;
    last = rd(watch_reg);
    if (std::chrono::steady_clock::now() >= deadline) {
      _log(std::string("ERR: TIMEOUT waiting for ") + what + " (" + std::to_string(timeout_ms) +
           " ms); last reg[0x" + hex32(watch_reg) + "]=0x" + hex32(last) +
           "; " + reg_snapshot());
      return false;
    }
    if (poll_once(nullptr) < 0) return false;
    if (pred()) return true;
    delay_us(100);
  }
}

bool Iwm7000Device::poll_bit(uint32_t off, uint32_t bits, uint32_t mask,
                             unsigned timeout_us, const char *what) {
  constexpr unsigned kStepUs = 10;
  uint32_t last = 0;
  for (unsigned t = 0; t <= timeout_us; t += kStepUs) {
    last = rd(off);
    if ((last & mask) == (bits & mask)) return true;
    delay_us(kStepUs);
  }
  _log(std::string("ERR: TIMEOUT poll_bit ") + what + " (" + std::to_string(timeout_us) +
       " us); last reg[0x" + hex32(off) + "]=0x" + hex32(last) + "; " + reg_snapshot());
  return false;
}

bool Iwm7000Device::nic_lock() {
  if (_nic_locks > 0) {
    _nic_locks++;
    return true;
  }
  setb(IWM_CSR_GP_CNTRL, IWM_CSR_GP_CNTRL_REG_FLAG_MAC_ACCESS_REQ);
  delay_us(2);
  if (poll_bit(IWM_CSR_GP_CNTRL, IWM_CSR_GP_CNTRL_REG_VAL_MAC_ACCESS_EN,
               IWM_CSR_GP_CNTRL_REG_FLAG_MAC_CLOCK_READY |
                   IWM_CSR_GP_CNTRL_REG_FLAG_GOING_TO_SLEEP,
               150000, "nic_lock MAC_CLOCK_READY")) {
    _nic_locks++;
    return true;
  }
  return false;
}

void Iwm7000Device::nic_unlock() {
  if (_nic_locks > 0 && --_nic_locks == 0) {
    clrb(IWM_CSR_GP_CNTRL, IWM_CSR_GP_CNTRL_REG_FLAG_MAC_ACCESS_REQ);
  }
}

uint32_t Iwm7000Device::read_prph(uint32_t addr) {
  std::vector<RegOp> ops{
      {IWM_HBUS_TARG_PRPH_RADDR, (addr & 0x000FFFFFu) | (3u << 24), 1},
      {IWM_HBUS_TARG_PRPH_RDAT, 0, 0},
  };
  return _proxy.batch(ops) ? ops[1].value : 0xFFFFFFFFu;
}

void Iwm7000Device::write_prph(uint32_t addr, uint32_t val) {
  std::vector<RegOp> ops{
      {IWM_HBUS_TARG_PRPH_WADDR, (addr & 0x000FFFFFu) | (3u << 24), 1},
      {IWM_HBUS_TARG_PRPH_WDAT, val, 1},
  };
  _proxy.batch(ops);
}

void Iwm7000Device::write_prph64(uint32_t addr, uint64_t val) {
  write_prph(addr, static_cast<uint32_t>(val & 0xFFFFFFFFu));
  write_prph(addr + 4, static_cast<uint32_t>(val >> 32));
}

void Iwm7000Device::set_bits_prph(uint32_t addr, uint32_t bits) {
  if (nic_lock()) {
    write_prph(addr, read_prph(addr) | bits);
    nic_unlock();
  }
}

void Iwm7000Device::clear_bits_prph(uint32_t addr, uint32_t bits) {
  if (nic_lock()) {
    write_prph(addr, read_prph(addr) & ~bits);
    nic_unlock();
  }
}

void Iwm7000Device::set_bits_mask_prph(uint32_t addr, uint32_t bits, uint32_t mask) {
  if (nic_lock()) {
    write_prph(addr, (read_prph(addr) & ~mask) | (bits & mask));
    nic_unlock();
  }
}

bool Iwm7000Device::write_mem(uint32_t addr, const uint32_t *vals, unsigned dwords) {
  if (!nic_lock()) return false;
  wr(IWM_HBUS_TARG_MEM_WADDR, addr);
  for (unsigned i = 0; i < dwords; i++) wr(IWM_HBUS_TARG_MEM_WDAT, vals ? vals[i] : 0u);
  nic_unlock();
  return true;
}

bool Iwm7000Device::read_mem(uint32_t addr, void *out, unsigned dwords) {
  if (!nic_lock()) return false;
  wr(IWM_HBUS_TARG_MEM_RADDR, addr);
  auto *dst = reinterpret_cast<uint32_t *>(out);
  for (unsigned i = 0; i < dwords; i++) dst[i] = rd(IWM_HBUS_TARG_MEM_RDAT);
  nic_unlock();
  return true;
}

/* ---- Hardware Power / Reset / Interrupt Control (7000 APMG) ---- */

bool Iwm7000Device::set_hw_ready() {
  setb(IWM_CSR_HW_IF_CONFIG_REG, IWM_CSR_HW_IF_CONFIG_REG_BIT_NIC_READY);
  const bool ready = poll_bit(IWM_CSR_HW_IF_CONFIG_REG,
                              IWM_CSR_HW_IF_CONFIG_REG_BIT_NIC_READY,
                              IWM_CSR_HW_IF_CONFIG_REG_BIT_NIC_READY, 50,
                              "NIC_READY");
  if (ready) setb(IWM_CSR_MBOX_SET_REG, IWM_CSR_MBOX_SET_REG_OS_ALIVE);
  return ready;
}

bool Iwm7000Device::prepare_card_hw() {
  if (set_hw_ready()) return true;
  setb(IWM_CSR_DBG_LINK_PWR_MGMT_REG, IWM_CSR_RESET_LINK_PWR_MGMT_DISABLED);
  delay_us(1000);
  for (int ntries = 0; ntries < 10; ntries++) {
    setb(IWM_CSR_HW_IF_CONFIG_REG, IWM_CSR_HW_IF_CONFIG_REG_PREPARE);
    for (int t = 0; t < 150000; t += 200) {
      if (set_hw_ready()) return true;
      delay_us(200);
    }
    delay_us(25000);
  }
  _log("ERR: TIMEOUT prepare_card_hw: " + reg_snapshot());
  return false;
}

void Iwm7000Device::sw_reset() {
  wr(IWM_CSR_RESET, IWM_CSR_RESET_REG_FLAG_SW_RESET);
  delay_us(5000);
}

bool Iwm7000Device::apm_init() {
  setb(IWM_CSR_GIO_CHICKEN_BITS,
       IWM_CSR_GIO_CHICKEN_BITS_REG_BIT_DIS_L0S_EXIT_TIMER |
           IWM_CSR_GIO_CHICKEN_BITS_REG_BIT_L1A_NO_L0S_RX);
  setb(IWM_CSR_DBG_HPET_MEM_REG, IWM_CSR_DBG_HPET_MEM_REG_VAL);
  setb(IWM_CSR_HW_IF_CONFIG_REG, IWM_CSR_HW_IF_CONFIG_REG_BIT_HAP_WAKE_L1A);
  setb(IWM_CSR_GIO_REG, IWM_CSR_GIO_REG_VAL_L0S_DISABLED);

  setb(IWM_CSR_GP_CNTRL, IWM_CSR_GP_CNTRL_REG_FLAG_INIT_DONE);
  if (!poll_bit(IWM_CSR_GP_CNTRL, IWM_CSR_GP_CNTRL_REG_FLAG_MAC_CLOCK_READY,
                IWM_CSR_GP_CNTRL_REG_FLAG_MAC_CLOCK_READY, 25000,
                "APM_INIT MAC_CLOCK_READY")) {
    return false;
  }

  /* 7000-specific: enable APMG DMA clock, disable L1-Active, clear RFKILL APMG IRQ */
  if (nic_lock()) {
    write_prph(IWM_APMG_CLK_EN_REG, IWM_APMG_CLK_VAL_DMA_CLK_RQT);
    nic_unlock();
  } else {
    return false;
  }
  delay_us(20);
  set_bits_prph(IWM_APMG_PCIDEV_STT_REG, IWM_APMG_PCIDEV_STT_VAL_L1_ACT_DIS);
  if (nic_lock()) {
    write_prph(IWM_APMG_RTC_INT_STT_REG, IWM_APMG_RTC_INT_STT_RFKILL);
    nic_unlock();
  }
  return true;
}

void Iwm7000Device::apm_stop() {
  setb(IWM_CSR_DBG_LINK_PWR_MGMT_REG, IWM_CSR_RESET_LINK_PWR_MGMT_DISABLED);
  setb(IWM_CSR_HW_IF_CONFIG_REG,
       IWM_CSR_HW_IF_CONFIG_REG_PREPARE | IWM_CSR_HW_IF_CONFIG_REG_ENABLE_PME);
  delay_us(1000);
  clrb(IWM_CSR_DBG_LINK_PWR_MGMT_REG, IWM_CSR_RESET_LINK_PWR_MGMT_DISABLED);
  /* 7000 op_mode_leave: inform ME that we are leaving */
  set_bits_prph(IWM_APMG_PCIDEV_STT_REG, IWM_APMG_PCIDEV_STT_VAL_WAKE_ME);
  delay_us(5000);

  setb(IWM_CSR_RESET, IWM_CSR_RESET_REG_FLAG_STOP_MASTER);
  if (!poll_bit(IWM_CSR_RESET, IWM_CSR_RESET_REG_FLAG_MASTER_DISABLED,
                IWM_CSR_RESET_REG_FLAG_MASTER_DISABLED, 1000,
                "STOP_MASTER / MASTER_DISABLED")) {
    _log("WARN: MASTER_DISABLED poll failed, proceeding to SW_RESET");
  }
  clrb(IWM_CSR_GP_CNTRL, IWM_CSR_GP_CNTRL_REG_FLAG_INIT_DONE);
}

void Iwm7000Device::disable_interrupts() {
  wr(IWM_CSR_INT_MASK, 0);
  wr(IWM_CSR_INT, 0xFFFFFFFFu);
  wr(IWM_CSR_FH_INT_STATUS, 0xFFFFFFFFu);
}

void Iwm7000Device::enable_interrupts() { wr(IWM_CSR_INT_MASK, IWM_CSR_INI_SET_MASK); }

void Iwm7000Device::enable_fwload_interrupt() { wr(IWM_CSR_INT_MASK, IWM_CSR_INT_BIT_FH_TX); }

void Iwm7000Device::arm_close_ops() {
  /* Kernel/UMDF replays these on handle close even if this process crashes. */
  std::vector<RegOp> ops{
      {IWM_CSR_INT_MASK, 0, 1},
      {IWM_CSR_RESET, IWM_CSR_RESET_REG_FLAG_STOP_MASTER, 2},
      {IWM_CSR_RESET, IWM_CSR_RESET_REG_FLAG_SW_RESET, 1},
      {IWM_CSR_GP_CNTRL,
       IWM_CSR_GP_CNTRL_REG_FLAG_INIT_DONE | IWM_CSR_GP_CNTRL_REG_FLAG_MAC_ACCESS_REQ, 3},
  };
  if (!_proxy.set_close_ops(ops)) _log("WARN: failed to arm RegProxy close ops");
}

bool Iwm7000Device::start_hw(std::string &error) {
  if (!prepare_card_hw()) { error = "prepare_card_hw failed"; return false; }
  sw_reset();
  if (!apm_init()) { error = "apm_init failed (MAC_CLOCK_READY / APMG)"; return false; }
  /* 7000 defaults to legacy MSI; force CSR_INT polling mode (MSIX base 0x2000 is past BAR0). */
  if (!nic_lock()) { error = "nic_lock in start_hw failed"; return false; }
  write_prph(IWM_UREG_CHICK, IWM_UREG_CHICK_MSI_ENABLE);
  nic_unlock();
  disable_interrupts();
  _rfkill = (rd(IWM_CSR_GP_CNTRL) & IWM_CSR_GP_CNTRL_REG_FLAG_HW_RF_KILL_SW) == 0;
  return true;
}

void Iwm7000Device::stop_device() {
  if (!_proxy.is_open()) return;
  disable_interrupts();

  if (nic_lock()) {
    write_prph(IWM_SCD_TXFACT, 0);
    for (uint32_t ch = 0; ch < IWM_FH_TCSR_CHNL_NUM; ch++) {
      wr(IWM_FH_TCSR_CHNL_TX_CONFIG_REG(ch), 0);
      for (int i = 0; i < 200; i++) {
        if (rd(IWM_FH_TSSR_TX_STATUS_REG) & IWM_FH_TSSR_TX_STATUS_REG_MSK_CHNL_IDLE(ch)) break;
        delay_us(20);
      }
    }
    /* Stop legacy FH RX DMA and idle the APMG DMA clock (7000-specific). */
    wr(IWM_FH_MEM_RCSR_CHNL0_CONFIG_REG, 0);
    for (int i = 0; i < 1000; i++) {
      if (rd(IWM_FH_MEM_RSSR_RX_STATUS_REG) & IWM_FH_RSSR_CHNL0_RX_STATUS_CHNL_IDLE) break;
      delay_us(10);
    }
    write_prph(IWM_APMG_CLK_DIS_REG, IWM_APMG_CLK_VAL_DMA_CLK_RQT);
    delay_us(5);
    nic_unlock();
  }

  clrb(IWM_CSR_GP_CNTRL, IWM_CSR_GP_CNTRL_REG_FLAG_MAC_ACCESS_REQ);
  _nic_locks = 0;

  apm_stop();
  sw_reset();

  reset_rx_ring();
  reset_tx_ring(_cmdq);
  reset_tx_ring(_auxq);
  reset_tx_ring(_monq);

  disable_interrupts();
  prepare_card_hw();
}

void Iwm7000Device::nic_config() {
  const uint8_t radio_type = (_fw.phy_config & IWM_FW_PHY_CFG_RADIO_TYPE) >> IWM_FW_PHY_CFG_RADIO_TYPE_POS;
  const uint8_t radio_step = (_fw.phy_config & IWM_FW_PHY_CFG_RADIO_STEP) >> IWM_FW_PHY_CFG_RADIO_STEP_POS;
  const uint8_t radio_dash = (_fw.phy_config & IWM_FW_PHY_CFG_RADIO_DASH) >> IWM_FW_PHY_CFG_RADIO_DASH_POS;

  uint32_t reg_val = 0;
  reg_val |= iwm_hw_rev_step(_hw_rev_raw) << IWM_CSR_HW_IF_CONFIG_REG_POS_MAC_STEP;
  reg_val |= iwm_hw_rev_dash(_hw_rev_raw) << IWM_CSR_HW_IF_CONFIG_REG_POS_MAC_DASH;
  reg_val |= uint32_t(radio_type) << IWM_CSR_HW_IF_CONFIG_REG_POS_PHY_TYPE;
  reg_val |= uint32_t(radio_step) << IWM_CSR_HW_IF_CONFIG_REG_POS_PHY_STEP;
  reg_val |= uint32_t(radio_dash) << IWM_CSR_HW_IF_CONFIG_REG_POS_PHY_DASH;

  const uint32_t mask = IWM_CSR_HW_IF_CONFIG_REG_MSK_MAC_DASH |
                        IWM_CSR_HW_IF_CONFIG_REG_MSK_MAC_STEP |
                        IWM_CSR_HW_IF_CONFIG_REG_MSK_PHY_STEP |
                        IWM_CSR_HW_IF_CONFIG_REG_MSK_PHY_DASH |
                        IWM_CSR_HW_IF_CONFIG_REG_MSK_PHY_TYPE |
                        IWM_CSR_HW_IF_CONFIG_REG_BIT_RADIO_SI |
                        IWM_CSR_HW_IF_CONFIG_REG_BIT_MAC_SI;
  const uint32_t val = (rd(IWM_CSR_HW_IF_CONFIG_REG) & ~mask) | reg_val;
  wr(IWM_CSR_HW_IF_CONFIG_REG, val);

  /* 7000 W/A: NIC stuck in reset after early PCIe power off */
  set_bits_mask_prph(IWM_APMG_PS_CTRL_REG, IWM_APMG_PS_CTRL_EARLY_PWR_OFF_RESET_DIS,
                     ~IWM_APMG_PS_CTRL_EARLY_PWR_OFF_RESET_DIS);
}

bool Iwm7000Device::nic_rx_legacy_init() {
  reset_rx_ring();

  /* 256 x 32-bit RX buffer descriptors: physical address [35:8], 256B aligned. */
  auto *descs = reinterpret_cast<uint32_t *>(_rx_free.va);
  for (unsigned i = 0; i < IWM_RX_QUEUE_SIZE; i++) {
    descs[i] = htole32(static_cast<uint32_t>(_rx_bufs[i].pa >> 8));
  }
  MemoryBarrier();

  if (!nic_lock()) return false;
  wr(IWM_FH_MEM_RCSR_CHNL0_CONFIG_REG, 0);
  for (int i = 0; i < 1000; i++) {
    if (rd(IWM_FH_MEM_RSSR_RX_STATUS_REG) & IWM_FH_RSSR_CHNL0_RX_STATUS_CHNL_IDLE) break;
    delay_us(10);
  }

  wr(IWM_FH_MEM_RCSR_CHNL0_RBDCB_WPTR, 0);
  wr(IWM_FH_MEM_RCSR_CHNL0_FLUSH_RB_REQ, 0);
  wr(IWM_FH_RSCSR_CHNL0_RDPTR, 0);
  wr(IWM_FH_RSCSR_CHNL0_RBDCB_WPTR_REG, 0);
  wr(IWM_FH_RSCSR_CHNL0_RBDCB_BASE_REG, static_cast<uint32_t>(_rx_free.pa >> 8));
  wr(IWM_FH_RSCSR_CHNL0_STTS_WPTR_REG, static_cast<uint32_t>(_rx_stat.pa >> 4));

  wr(IWM_FH_MEM_RCSR_CHNL0_CONFIG_REG,
     IWM_FH_RCSR_RX_CONFIG_CHNL_EN_ENABLE_VAL |
     IWM_FH_RCSR_CHNL0_RX_IGNORE_RXF_EMPTY |
     IWM_FH_RCSR_CHNL0_RX_CONFIG_IRQ_DEST_INT_HOST_VAL |
     (uint32_t(IWM_RX_RB_TIMEOUT) << IWM_FH_RCSR_RX_CONFIG_REG_IRQ_RBTH_POS) |
     IWM_FH_RCSR_RX_CONFIG_REG_VAL_RB_SIZE_4K |
     (uint32_t(IWM_RX_QUEUE_SIZE_LOG) << IWM_FH_RCSR_RX_CONFIG_RBDCB_SIZE_POS));
  wr8(IWM_CSR_INT_COALESCING, IWM_HOST_INT_TIMEOUT_DEF);
  nic_unlock();

  _last_rx_doorbell = 8;
  _last_doorbell_written = 8;
  wr(IWM_FH_RSCSR_CHNL0_WPTR, 8);
  return true;
}

bool Iwm7000Device::nic_tx_init() {
  if (!nic_lock()) return false;
  write_prph(IWM_SCD_TXFACT, 0);
  wr(IWM_FH_KW_MEM_ADDR_REG, static_cast<uint32_t>(_kw_dma.pa >> 4));
  for (uint32_t q = 0; q < IWM_MAX_QUEUES; q++) {
    uint64_t pa = 0;
    if (q == _cmdq.qid) pa = _cmdq.desc.pa;
    else if (q == _auxq.qid) pa = _auxq.desc.pa;
    else if (q == _monq.qid) pa = _monq.desc.pa;
    wr(IWM_FH_MEM_CBBC_QUEUE(q), static_cast<uint32_t>(pa >> 8));
  }
  set_bits_prph(IWM_SCD_GP_CTRL,
                IWM_SCD_GP_CTRL_AUTO_ACTIVE_MODE | IWM_SCD_GP_CTRL_ENABLE_31_QUEUES);
  nic_unlock();
  return true;
}

bool Iwm7000Device::nic_init() {
  if (!apm_init()) return false;
  /* 7000-specific: VMAIN power source */
  set_bits_mask_prph(IWM_APMG_PS_CTRL_REG, IWM_APMG_PS_CTRL_VAL_PWR_SRC_VMAIN,
                     IWM_APMG_PS_CTRL_MSK_PWR_SRC);
  nic_config();
  if (!nic_rx_legacy_init()) return false;
  if (!nic_tx_init()) return false;
  setb(IWM_CSR_MAC_SHADOW_REG_CTRL, 0x800FFFFFu);
  return true;
}

/* ---- DMA Ring Allocation ---- */

bool Iwm7000Device::alloc_tx_ring(TxRing &ring, uint8_t qid, bool with_payload_bufs) {
  ring.qid = qid;
  ring.cur = ring.tail = ring.queued = 0;
  ring.desc = _dma.alloc(IWM_TX_RING_COUNT * sizeof(iwm_tfd), 256);
  if (!ring.desc) return false;
  for (unsigned i = 0; i < IWM_TX_RING_COUNT; i++) {
    ring.cmd_buf[i] = _dma.alloc(sizeof(iwm_device_cmd), 16);
    if (!ring.cmd_buf[i]) return false;
    if (with_payload_bufs) {
      ring.tx_payload[i] = _dma.alloc_page();
      if (!ring.tx_payload[i]) return false;
    }
  }
  return true;
}

void Iwm7000Device::reset_tx_ring(TxRing &ring) {
  if (ring.desc) std::memset(ring.desc.va, 0, ring.desc.size);
  ring.cur = ring.tail = ring.queued = 0;
}

void Iwm7000Device::reset_rx_ring() {
  _rx_cur = 0;
  _last_rx_doorbell = 8;
  if (_rx_stat) std::memset(_rx_stat.va, 0, sizeof(iwm_rb_status));
  for (unsigned i = 0; i < IWM_RX_QUEUE_SIZE; i++) {
    if (_rx_bufs[i]) std::memset(_rx_bufs[i].va, 0, 16);
  }
}

bool Iwm7000Device::alloc_rings(std::string &error) {
  if (!enable_lock_memory_privilege()) {
    _log("WARN: SeLockMemoryPrivilege could not be enabled (trying AWE anyway)");
  }
  if (!_dma.init(kDmaScanPages, kDmaMinPages, error, kDmaCeiling32Bit)) {
    _log("WARN: <4GiB DMA init failed (" + error + "), falling back to <64GiB");
    error.clear();
    if (!_dma.init(kDmaScanPages, kDmaMinPages, error, kDmaCeiling36Bit)) return false;
  }

  const auto pages_of = [](size_t b) { return (b + DmaPool::kPageBytes - 1) / DmaPool::kPageBytes; };
  std::vector<size_t> need;
  need.push_back(pages_of(kFwChunkMax));                                  /* 8 pages: fw_dma */
  need.push_back(pages_of(IWM_MAX_QUEUES * sizeof(iwm_agn_scd_bc_tbl)));  /* 5 pages: sched_dma */
  need.push_back(pages_of(IWM_TX_RING_COUNT * sizeof(iwm_tfd)));          /* 8 pages x3 rings */
  need.push_back(pages_of(IWM_TX_RING_COUNT * sizeof(iwm_tfd)));
  need.push_back(pages_of(IWM_TX_RING_COUNT * sizeof(iwm_tfd)));
  need.push_back(pages_of(IWM_RX_QUEUE_SIZE * sizeof(uint32_t)));         /* 1 page: legacy RX descs */
  need.push_back(pages_of(IWM_TX_RING_COUNT * sizeof(iwm_tfd)));          /* 8 pages: agg TFD ring */

  if (_fw.paging_mem_size > 0) {
    const uint32_t npages = _fw.paging_mem_size / IWM_FW_PAGING_SIZE;
    if (npages == 0) { error = "invalid FW paging size (< 4096 B)"; return false; }
    _num_paging_blk = ((npages - 1) / IWM_NUM_OF_PAGE_PER_GROUP) + 1;
    if (_num_paging_blk >= IWM_NUM_OF_FW_PAGING_BLOCKS) {
      error = "FW paging block count exceeds hardware limit";
      return false;
    }
    _num_pages_last_blk = npages - IWM_NUM_OF_PAGE_PER_GROUP * (_num_paging_blk - 1);
    for (uint32_t i = 0; i < _num_paging_blk; i++) need.push_back(pages_of(IWM_PAGING_BLOCK_SIZE));
  }

  for (int round = 0; round < kDmaGrowRounds && !_dma.fits(need); round++) {
    std::string why;
    if (!_dma.grow(kDmaScanPages, why)) { _log("DMA grow stopped: " + why); break; }
  }
  _log("DMA pool: locked " + std::to_string(_dma.pages_locked()) + " pages, longest run " +
       std::to_string(_dma.longest_run()) + " pages, runs_of(8)=" + std::to_string(_dma.runs_of(8)));

  if (!_dma.reserve_runs(need)) {
    error = "insufficient contiguous 36-bit DMA runs (need " + std::to_string(need.size()) +
            " runs up to 8 pages)";
    return false;
  }

  _fw_dma = _dma.alloc(kFwChunkMax, 4096);
  _sched_dma = _dma.alloc(IWM_MAX_QUEUES * sizeof(iwm_agn_scd_bc_tbl), 1024);
  _kw_dma = _dma.alloc_page();
  _large_cmd_dma = _dma.alloc_page();
  _rx_free = _dma.alloc(IWM_RX_QUEUE_SIZE * sizeof(uint32_t), 256);
  _rx_stat = _dma.alloc(sizeof(iwm_rb_status), 16);
  if (!_fw_dma || !_sched_dma || !_kw_dma || !_large_cmd_dma || !_rx_free || !_rx_stat) {
    error = "failed to allocate core DMA buffers";
    return false;
  }
  for (unsigned i = 0; i < IWM_RX_QUEUE_SIZE; i++) {
    _rx_bufs[i] = _dma.alloc_page();
    if (!_rx_bufs[i]) { error = "failed to allocate 256 legacy RX pages"; return false; }
  }

  if (!alloc_tx_ring(_cmdq, _cmdqid, false) ||
      !alloc_tx_ring(_auxq, _auxqid, false) ||
      !alloc_tx_ring(_monq, _monqid, true)) {
    error = "failed to allocate TX rings";
    return false;
  }
  _agg.available = alloc_tx_ring(_aggq, _aggqid, true);
  if (!_agg.available) {
    _log("aggregate: no DMA memory for the A-MPDU ring; staying on the single-frame path");
    std::memset(&_aggq, 0, sizeof(_aggq));
    _aggq.qid = _aggqid;
  }

  if (_num_paging_blk > 0) {
    _paging_blocks.resize(_num_paging_blk + 1);
    _paging_blocks[0] = _dma.alloc_page();
    if (!_paging_blocks[0]) { error = "failed to allocate FW paging CSS block"; return false; }
    for (uint32_t i = 1; i <= _num_paging_blk; i++) {
      _paging_blocks[i] = _dma.alloc(IWM_PAGING_BLOCK_SIZE, 4096);
      if (!_paging_blocks[i]) {
        error = "failed to allocate FW paging 32K block #" + std::to_string(i);
        return false;
      }
    }
  }

  _dma.trim();
  _log("DMA trimmed: keeping " + std::to_string(_dma.pages_used()) + " pages (" +
       std::to_string((_dma.pages_used() * 4) / 1024) + " MiB), sched_pa=" + hex32(uint32_t(_sched_dma.pa)));
  return true;
}

void Iwm7000Device::update_sched(uint8_t qid, uint16_t cur, uint8_t sta_id, uint16_t len) {
  auto *tbl = reinterpret_cast<iwm_agn_scd_bc_tbl *>(_sched_dma.va);
  const uint16_t bc = iwm_scd_bc_entry(sta_id, len);
  tbl[qid].tfd_offset[cur] = bc;
  if (cur < IWM_TFD_QUEUE_SIZE_BC_DUP) tbl[qid].tfd_offset[IWM_TFD_QUEUE_SIZE_MAX + cur] = bc;
  MemoryBarrier();
}

void Iwm7000Device::reset_sched(uint8_t qid, uint16_t idx, uint8_t sta_id) {
  auto *tbl = reinterpret_cast<iwm_agn_scd_bc_tbl *>(_sched_dma.va);
  const uint16_t val = iwm_scd_bc_reset(sta_id);
  tbl[qid].tfd_offset[idx] = val;
  if (idx < IWM_TFD_QUEUE_SIZE_BC_DUP) tbl[qid].tfd_offset[IWM_TFD_QUEUE_SIZE_MAX + idx] = val;
  MemoryBarrier();
}

/* ---- 7000 Firmware Chunk DMA & Single-CPU Boot ---- */

bool Iwm7000Device::load_chunk(uint32_t dst_addr, const uint8_t *data, uint32_t len) {
  if (len > kFwChunkMax || len > _fw_dma.size) return false;
  std::memcpy(_fw_dma.va, data, len);
  MemoryBarrier();

  const bool extended = (dst_addr >= IWM_FW_MEM_EXTENDED_START && dst_addr <= IWM_FW_MEM_EXTENDED_END);
  if (extended) set_bits_prph(IWM_LMPM_CHICK, IWM_LMPM_CHICK_EXTENDED_ADDR_SPACE);

  _fw_chunk_done = false;
  if (!nic_lock()) {
    if (extended) clear_bits_prph(IWM_LMPM_CHICK, IWM_LMPM_CHICK_EXTENDED_ADDR_SPACE);
    return false;
  }
  wr(IWM_FH_TCSR_CHNL_TX_CONFIG_REG(IWM_FH_SRVC_CHNL),
     IWM_FH_TCSR_TX_CONFIG_REG_VAL_DMA_CHNL_PAUSE);
  wr(IWM_FH_SRVC_CHNL_SRAM_ADDR_REG(IWM_FH_SRVC_CHNL), dst_addr);
  wr(IWM_FH_TFDIB_CTRL0_REG(IWM_FH_SRVC_CHNL), static_cast<uint32_t>(_fw_dma.pa & 0xFFFFFFFFu));
  wr(IWM_FH_TFDIB_CTRL1_REG(IWM_FH_SRVC_CHNL),
     (uint32_t(iwm_get_dma_hi_addr(_fw_dma.pa)) << IWM_FH_MEM_TFDIB_REG1_ADDR_BITSHIFT) | len);
  wr(IWM_FH_TCSR_CHNL_TX_BUF_STS_REG(IWM_FH_SRVC_CHNL),
     (1u << IWM_FH_TCSR_CHNL_TX_BUF_STS_REG_POS_TB_NUM) |
     (1u << IWM_FH_TCSR_CHNL_TX_BUF_STS_REG_POS_TB_IDX) |
     IWM_FH_TCSR_CHNL_TX_BUF_STS_REG_VAL_TFDB_VALID);
  wr(IWM_FH_TCSR_CHNL_TX_CONFIG_REG(IWM_FH_SRVC_CHNL),
     IWM_FH_TCSR_TX_CONFIG_REG_VAL_DMA_CHNL_ENABLE |
     IWM_FH_TCSR_TX_CONFIG_REG_VAL_DMA_CREDIT_DISABLE |
     IWM_FH_TCSR_TX_CONFIG_REG_VAL_CIRQ_HOST_ENDTFD);
  nic_unlock();

  const bool ok = wait_for("FW chunk DMA completion (CSR_INT_BIT_FH_TX)", IWM_CSR_INT,
                           [&] { return _fw_chunk_done; }, 1000);
  if (extended) clear_bits_prph(IWM_LMPM_CHICK, IWM_LMPM_CHICK_EXTENDED_ADDR_SPACE);
  if (!ok) {
    _log("ERR: FW chunk timeout dst=" + hex32(dst_addr) + " len=" + std::to_string(len) +
         "; " + reg_snapshot());
  }
  return ok;
}

bool Iwm7000Device::load_sect(uint32_t dst_addr, const uint8_t *data, uint32_t len) {
  for (uint32_t off = 0; off < len; off += kFwChunkMax) {
    const uint32_t n = std::min<uint32_t>(kFwChunkMax, len - off);
    if (!load_chunk(dst_addr + off, data + off, n)) return false;
  }
  return true;
}

bool Iwm7000Device::load_sections_7000(const std::vector<Iwm7000FwSect> &sects,
                                       std::string &error) {
  uint32_t sec_num = 0;
  for (const auto &s : sects) {
    /* 7000 has a single CPU; 0xFFFFCCCC / 0xAAAABBBB are section delimiters. */
    if (!s.data || s.len == 0 || s.devoff == IWM_CPU1_CPU2_SEPARATOR_SECTION ||
        s.devoff == IWM_PAGING_SEPARATOR_SECTION) {
      break;
    }
    _log("  FW section #" + std::to_string(sec_num) + " devoff=" + hex32(s.devoff) +
         " len=" + std::to_string(s.len));
    if (!load_sect(s.devoff, s.data, s.len)) {
      error = "failed loading FW section #" + std::to_string(sec_num);
      return false;
    }
    sec_num++;
  }
  /* 7000: no FH_UCODE_LOAD_STATUS, no RELEASE_CPU_RESET PRPH. */
  enable_interrupts();
  wr(IWM_CSR_RESET, 0);
  return true;
}

bool Iwm7000Device::boot_ucode(const std::vector<Iwm7000FwSect> &sects, const char *name,
                               std::string &error) {
  disable_interrupts();
  if (!nic_init()) { error = std::string("nic_init failed before ") + name; return false; }
  enable_fwload_interrupt();

  _alive_seen = false;
  _alive_ok = false;
  if (!load_sections_7000(sects, error)) return false;

  if (!wait_for((std::string("ALIVE (") + name + ")").c_str(), IWM_CSR_INT,
                [&] { return _alive_seen; }, 2000)) {
    error = std::string("timeout waiting for ALIVE (") + name + "); " + reg_snapshot();
    dump_fw_error();
    return false;
  }
  if (!_alive_ok) {
    error = std::string("firmware ALIVE reported error (") + name + ")";
    dump_fw_error();
    return false;
  }
  _log(std::string("FW ALIVE OK (") + name + "): sched_base=" + hex32(_sched_base) +
       " lmac_err=" + hex32(_lmac_err_ptr) + " umac_err=" + hex32(_umac_err_ptr));
  if (!post_alive()) { error = std::string("post_alive failed (") + name + ")"; return false; }
  return true;
}

bool Iwm7000Device::post_alive() {
  const unsigned nwords = (IWM_SCD_TRANS_TBL_MEM_UPPER_BOUND - IWM_SCD_CONTEXT_MEM_LOWER_BOUND) / 4;
  if (!write_mem(_sched_base + IWM_SCD_CONTEXT_MEM_LOWER_BOUND, nullptr, nwords)) return false;

  if (!nic_lock()) return false;
  write_prph(IWM_SCD_DRAM_BASE_ADDR, static_cast<uint32_t>(_sched_dma.pa >> 10));
  write_prph(IWM_SCD_CHAINEXT_EN, 0);
  enable_ac_txq(_cmdqid, IWM_TX_FIFO_CMD);
  write_prph(IWM_SCD_TXFACT, 0xFF);
  for (uint32_t ch = 0; ch < IWM_FH_TCSR_CHNL_NUM; ch++) {
    wr(IWM_FH_TCSR_CHNL_TX_CONFIG_REG(ch),
       IWM_FH_TCSR_TX_CONFIG_REG_VAL_DMA_CHNL_ENABLE |
       IWM_FH_TCSR_TX_CONFIG_REG_VAL_DMA_CREDIT_ENABLE);
  }
  setb(IWM_FH_TX_CHICKEN_BITS_REG, IWM_FH_TX_CHICKEN_BITS_SCD_AUTO_RETRY_EN);
  nic_unlock();

  /* 7000: re-enable L1-Active after FW load (OpenBSD iwm_post_alive). */
  clear_bits_prph(IWM_APMG_PCIDEV_STT_REG, IWM_APMG_PCIDEV_STT_VAL_L1_ACT_DIS);
  return true;
}

bool Iwm7000Device::setup_and_send_paging() {
  if (_num_paging_blk == 0) {
    _log("FW paging: not required (TLV32=0)");
    return true;
  }
  size_t sec_idx = _fw.regular.size();
  for (size_t i = 0; i < _fw.regular.size(); i++) {
    if (_fw.regular[i].devoff == IWM_PAGING_SEPARATOR_SECTION) { sec_idx = i + 1; break; }
  }
  if (sec_idx + 1 >= _fw.regular.size()) {
    _log("ERR: FW missing paging CSS/image sections");
    return false;
  }
  const auto &css = _fw.regular[sec_idx];
  const auto &img = _fw.regular[sec_idx + 1];
  const size_t full = size_t(_num_paging_blk - 1) * IWM_PAGING_BLOCK_SIZE;
  const size_t last = size_t(_num_pages_last_blk) * IWM_FW_PAGING_SIZE;
  if (img.len < full + last) { _log("ERR: FW paging image truncated"); return false; }
  std::memset(_paging_blocks[0].va, 0, IWM_FW_PAGING_SIZE);
  std::memcpy(_paging_blocks[0].va, css.data, std::min<size_t>(css.len, IWM_FW_PAGING_SIZE));
  size_t off = 0;
  for (uint32_t i = 1; i < _num_paging_blk; i++) {
    std::memcpy(_paging_blocks[i].va, img.data + off, IWM_PAGING_BLOCK_SIZE);
    off += IWM_PAGING_BLOCK_SIZE;
  }
  if (_num_pages_last_blk > 0) {
    std::memset(_paging_blocks[_num_paging_blk].va, 0, IWM_PAGING_BLOCK_SIZE);
    std::memcpy(_paging_blocks[_num_paging_blk].va, img.data + off, last);
  }
  MemoryBarrier();
  iwm_fw_paging_cmd cmd{};
  cmd.flags = htole32(IWM_PAGING_CMD_IS_SECURED | IWM_PAGING_CMD_IS_ENABLED | _num_pages_last_blk);
  cmd.block_size = htole32(IWM_BLOCK_2_EXP_SIZE);
  cmd.block_num = htole32(_num_paging_blk);
  for (uint32_t i = 0; i <= _num_paging_blk; i++) {
    cmd.device_phy_addr[i] = htole32(static_cast<uint32_t>(_paging_blocks[i].pa >> IWM_PAGE_2_EXP_SIZE));
  }
  const int err = send_cmd(IWM_WIDE_ID(IWM_LONG_GROUP, IWM_FW_PAGING_BLOCK_CMD), &cmd, sizeof(cmd), false);
  if (err) _log("ERR: FW_PAGING_BLOCK_CMD failed (" + std::to_string(err) + ")");
  else _log("FW paging configured (" + std::to_string(_num_paging_blk) + " x 32K blocks + CSS)");
  return err == 0;
}

/* ---- Host Command Transport & Legacy RX Polling ---- */

int Iwm7000Device::send_cmd(uint32_t cmd_id, const void *data, size_t len, bool want_resp,
                            std::vector<uint8_t> *resp_out, bool async) {
  if (_fw_error || _proxy.failed()) return -1;
  const uint8_t grp = iwm_cmd_groupid(cmd_id);
  const uint8_t op = iwm_cmd_opcode(cmd_id);
  const size_t hdrlen = (grp != 0) ? sizeof(iwm_cmd_header_wide) : sizeof(iwm_cmd_header);
  const size_t datasz = (grp != 0) ? (IWM_DEF_CMD_PAYLOAD_SIZE - 4) : IWM_DEF_CMD_PAYLOAD_SIZE;
  if (hdrlen + len > 4092) return -2;

  const uint16_t idx = _cmdq.cur;
  DmaBuf buf = (len > datasz) ? _large_cmd_dma : _cmdq.cmd_buf[idx];
  auto *devcmd = reinterpret_cast<iwm_device_cmd *>(buf.va);
  uint8_t *dst = nullptr;
  if (grp != 0) {
    devcmd->hdr_wide.opcode = op;
    devcmd->hdr_wide.group_id = grp;
    devcmd->hdr_wide.idx = static_cast<uint8_t>(idx);
    devcmd->hdr_wide.qid = _cmdq.qid;
    devcmd->hdr_wide.length = htole16(static_cast<uint16_t>(len));
    devcmd->hdr_wide.reserved = 0;
    devcmd->hdr_wide.version = 0;
    dst = devcmd->data_wide;
  } else {
    devcmd->hdr.code = op;
    devcmd->hdr.flags = 0;
    devcmd->hdr.idx = static_cast<uint8_t>(idx);
    devcmd->hdr.qid = _cmdq.qid;
    dst = devcmd->data;
  }
  if (len > 0 && data) std::memcpy(dst, data, len);

  auto *descs = reinterpret_cast<iwm_tfd *>(_cmdq.desc.va);
  iwm_tfd &d = descs[idx];
  std::memset(&d, 0, sizeof(d));
  d.num_tbs = 1;
  d.tbs[0].lo = htole32(static_cast<uint32_t>(buf.pa & 0xFFFFFFFFu));
  d.tbs[0].hi_n_len = htole16(static_cast<uint16_t>(
      iwm_get_dma_hi_addr(buf.pa) | ((hdrlen + len) << 4)));
  MemoryBarrier();

  _cmd_waiting = !async;
  _cmd_wait_idx = static_cast<uint8_t>(idx);
  _cmd_done = false;
  _cmd_failed = false;
  _cmd_resp.clear();

  update_sched(_cmdq.qid, idx, 0, 0);
  _cmdq.cur = static_cast<uint16_t>((_cmdq.cur + 1) % IWM_TX_RING_COUNT);
  wr(IWM_HBUS_TARG_WRPTR, (uint32_t(_cmdq.qid) << 8) | _cmdq.cur);

  if (async) return 0;
  const bool got = wait_for(("host command 0x" + hex16(uint16_t(cmd_id)) + " response (idx=" +
                             std::to_string(idx) + ")").c_str(),
                            IWM_CSR_INT, [&] { return _cmd_done; }, 2000);
  _cmd_waiting = false;
  if (!got) return -3;
  if (_cmd_failed) {
    _log("ERR: command " + hex16(uint16_t(cmd_id)) + " rejected by FW (FAILED flag)");
    return -4;
  }
  if (want_resp && resp_out) *resp_out = std::move(_cmd_resp);
  return 0;
}

int Iwm7000Device::send_cmd_status(uint32_t cmd_id, const void *data, size_t len,
                                   uint32_t *status_out) {
  std::vector<uint8_t> resp;
  const int err = send_cmd(cmd_id, data, len, true, &resp);
  if (err) return err;
  if (resp.size() < sizeof(uint32_t)) return -5;
  uint32_t st = 0;
  std::memcpy(&st, resp.data(), 4);
  if (status_out) *status_out = le32toh(st);
  return 0;
}

int Iwm7000Device::poll(const RxFn &on_rx) { return poll_once(&on_rx); }

int Iwm7000Device::poll_once(const RxFn *on_rx) {
  RxFn wrap_rx = [&](const Iwm7000RxFrame &f) {
    observe_rx_frame(f);
    if (on_rx && *on_rx) (*on_rx)(f);
  };
  const uint32_t r1 = rd(IWM_CSR_INT);
  if (r1 == 0xFFFFFFFFu || (r1 & 0xFFFFFFF0u) == 0xA5A5A5A0u) {
    _log("ERR: card returned " + hex32(r1) + " on CSR_INT (" + reg_snapshot() + ")");
    _fw_error = true;
    return -1;
  }
  if (r1 != 0) {
    wr(IWM_CSR_INT, r1);
    if (r1 & IWM_CSR_INT_BIT_FH_TX) {
      wr(IWM_CSR_FH_INT_STATUS, IWM_CSR_FH_INT_TX_MASK);
      _fw_chunk_done = true;
    }
    if (r1 & (IWM_CSR_INT_BIT_FH_RX | IWM_CSR_INT_BIT_SW_RX)) {
      wr(IWM_CSR_FH_INT_STATUS, IWM_CSR_FH_INT_RX_MASK);
    }
    if (r1 & IWM_CSR_INT_BIT_RX_PERIODIC) {
      wr(IWM_CSR_INT, r1 & IWM_CSR_INT_BIT_RX_PERIODIC);
      wr8(IWM_CSR_INT_PERIODIC_REG, 0xFF);
    }
    if (r1 & (IWM_CSR_INT_BIT_SW_ERR | IWM_CSR_INT_BIT_HW_ERR)) {
      _log("ERR: fatal interrupt CSR_INT=" + hex32(r1) + " FH_INT=" + hex32(rd(IWM_CSR_FH_INT_STATUS)));
      _fw_error = true;
      dump_fw_error();
      return -1;
    }
  }

  const auto *stat = reinterpret_cast<volatile iwm_rb_status *>(_rx_stat.va);
  if (!stat) return 0;
  MemoryBarrier();
  const unsigned hw = static_cast<unsigned>(le16toh(stat->closed_rb_num) & 0x0FFFu) &
                      (IWM_RX_QUEUE_SIZE - 1);
  int processed = 0;
  while (_rx_cur != hw) {
    handle_rx_slot(_rx_cur, &wrap_rx);
    _rx_cur = (_rx_cur + 1) & (IWM_RX_QUEUE_SIZE - 1);
    processed++;
  }
  if (processed > 0 || hw != _last_rx_doorbell) {
    _last_rx_doorbell = hw;
    const unsigned w = ((hw == 0) ? (IWM_RX_QUEUE_SIZE - 1) : (hw - 1)) & ~7u;
    if (w != _last_doorbell_written) {
      _last_doorbell_written = w;
      wr(IWM_FH_RSCSR_CHNL0_WPTR, w);
    }
  }
  /* Aggregation negotiation/setup never runs inside an RX slot handler:
   * send_cmd() waits on poll_once() itself. */
  agg_tick(now_us());
  return processed;
}

void Iwm7000Device::handle_rx_slot(unsigned slot, const RxFn *on_rx) {
  const uint8_t *base = _rx_bufs[slot].va;
  constexpr size_t kMinSz = sizeof(uint32_t) + sizeof(iwm_cmd_header);
  size_t offset = 0;

  while (offset + kMinSz <= IWM_RBUF_SIZE) {
    const auto *pkt = reinterpret_cast<const iwm_rx_packet *>(base + offset);
    if (pkt->len_n_flags == htole32(IWM_FH_RSCSR_FRAME_INVALID)) break;

    const uint8_t raw_qid = pkt->hdr.qid;
    const uint8_t qid = raw_qid & 0x7Fu;
    const bool unsolicited = (raw_qid & 0x80u) != 0;
    const uint8_t idx = pkt->hdr.idx;
    const uint8_t grp_or_flags = pkt->hdr.flags;
    const uint32_t code = IWM_WIDE_ID(grp_or_flags & 0x3Fu, pkt->hdr.code);

    if (qid == 0 && idx == 0 && pkt->hdr.code == 0 && grp_or_flags == 0) break;

    const uint32_t pkt_len = iwm_rx_packet_len(pkt);
    const uint32_t total_len = sizeof(uint32_t) + pkt_len;
    if (total_len < kMinSz || offset + total_len > IWM_RBUF_SIZE) break;

    const size_t pay_len = iwm_rx_packet_payload_len(pkt);
    const uint8_t *pay = pkt->data;

    if (!unsolicited && qid == _cmdqid) {
      if (_cmd_waiting && idx == _cmd_wait_idx) {
        _cmd_failed = (pkt->hdr.flags & IWM_CMD_FAILED_MSK) != 0;
        _cmd_resp.assign(pay, pay + pay_len);
        _cmd_done = true;
      }
    } else if (code == IWM_ALIVE) {
      uint16_t status = 0;
      if (pay_len >= sizeof(iwm_alive_resp_v3)) {
        const auto *r = reinterpret_cast<const iwm_alive_resp_v3 *>(pay);
        status = le16toh(r->status);
        _lmac_err_ptr = le32toh(r->error_event_table_ptr);
        _sched_base = le32toh(r->scd_base_ptr);
        _umac_err_ptr = le32toh(r->error_info_addr);
      } else if (pay_len >= sizeof(iwm_alive_resp_v1)) {
        const auto *r = reinterpret_cast<const iwm_alive_resp_v1 *>(pay);
        status = le16toh(r->status);
        _lmac_err_ptr = le32toh(r->error_event_table_ptr);
        _sched_base = le32toh(r->scd_base_ptr);
        _umac_err_ptr = 0;
      }
      _alive_ok = (status == IWM_ALIVE_STATUS_OK);
      _alive_seen = true;
      _log("  [alive] len=" + std::to_string(pay_len) + " status=0x" + hex16(status));
    } else if (code == IWM_REPLY_RX_PHY_CMD) {
      if (pay_len >= sizeof(iwl_rx_phy_info)) {
        std::memcpy(&_last_phy, pay, sizeof(iwl_rx_phy_info));
        _has_phy_info = true;
        if (_opt.verbose && _other_notif_logged < 6) {
          _log("  [rx-phy] ch=" + std::to_string(le16toh(_last_phy.channel)) +
               " rnf=0x" + hex32(le32toh(_last_phy.rate_n_flags)) +
               " energy=0x" + hex32(le32toh(_last_phy.non_cfg_phy[IWM_RX_INFO_ENERGY_ANT_ABC_IDX])));
        }
      }
    } else if (code == IWM_REPLY_RX_MPDU_CMD) {
      handle_rx_mpdu(pay, pay_len, on_rx);
    } else if (code == IWM_BA_NOTIF) {
      handle_ba_notif(pay, pay_len);
    } else if (code == IWM_CALIB_RES_NOTIF_PHY_DB) {
      if (pay_len >= 4) {
        store_phy_db(reinterpret_cast<const iwm_calib_res_notif_phy_db *>(pay), pay_len);
      }
    } else if (code == IWM_INIT_COMPLETE_NOTIF) {
      _init_complete = true;
    } else if (code == IWM_TX_CMD) {
      handle_tx_resp(pay, pay_len, idx, qid);
    } else if (_opt.verbose && _other_notif_logged < 12) {
      _other_notif_logged++;
      _log("  [rx-notif] qid=" + hex16(raw_qid) + " idx=" + std::to_string(idx) +
           " code=" + hex16(uint16_t(code)) + " flags=" + hex16(grp_or_flags) +
           " len=" + std::to_string(pay_len));
    }

    const size_t step = (total_len + IWM_FH_RSCSR_FRAME_ALIGN - 1) & ~size_t(IWM_FH_RSCSR_FRAME_ALIGN - 1);
    if (step == 0) break;
    offset += step;
  }

  /* Invalidate first header so stale descriptors cannot be re-parsed on wrap */
  std::memset(_rx_bufs[slot].va, 0, sizeof(uint32_t) + sizeof(iwm_cmd_header));
}

void Iwm7000Device::handle_rx_mpdu(const uint8_t *payload, size_t payload_len, const RxFn *on_rx) {
  if (!on_rx || !(*on_rx) || payload_len < sizeof(iwm_rx_mpdu_res_start) + 4) return;
  const auto *start = reinterpret_cast<const iwm_rx_mpdu_res_start *>(payload);
  const uint16_t byte_count = le16toh(start->byte_count);
  if (byte_count < 10 || sizeof(iwm_rx_mpdu_res_start) + size_t(byte_count) + 4 > payload_len) return;

  const uint32_t rx_status = le32toh(*reinterpret_cast<const uint32_t *>(
      payload + sizeof(iwm_rx_mpdu_res_start) + byte_count));
  if ((rx_status & (IWM_RX_MPDU_RES_STATUS_CRC_OK | IWM_RX_MPDU_RES_STATUS_OVERRUN_OK)) !=
      (IWM_RX_MPDU_RES_STATUS_CRC_OK | IWM_RX_MPDU_RES_STATUS_OVERRUN_OK)) {
    return;
  }

  const uint8_t *raw = payload + sizeof(iwm_rx_mpdu_res_start);
  size_t frame_len = byte_count;
  /* Monitor MAC filter IN_CRC32 includes a trailing 4-byte FCS. */
  if (frame_len >= 14) frame_len -= 4;

  Iwm7000RxFrame f;
  f.data = raw;
  f.len = frame_len;
  if (_has_phy_info) {
    const uint32_t val = le32toh(_last_phy.non_cfg_phy[IWM_RX_INFO_ENERGY_ANT_ABC_IDX]);
    const int ea = (val & 0xFFu) ? -int(val & 0xFFu) : -120;
    const int eb = ((val >> 8) & 0xFFu) ? -int((val >> 8) & 0xFFu) : -120;
    int rssi = std::max(ea, eb);
    if (((val >> 16) & 0xFFu)) rssi = std::max(rssi, -int((val >> 16) & 0xFFu));
    f.channel = static_cast<uint8_t>(le16toh(_last_phy.channel));
    f.rssi_dbm = static_cast<int8_t>(std::clamp(rssi, -120, -10));
    f.rate_n_flags = le32toh(_last_phy.rate_n_flags);
    f.tsf = le64toh(_last_phy.timestamp);
  }
  (*on_rx)(f);
}

void Iwm7000Device::handle_tx_resp(const uint8_t *pay, size_t pay_len, uint8_t idx, uint8_t qid) {
  if (qid == _aggqid) {
    /* ForbiddenItlwm iwm_rx_tx_cmd: on an aggregation queue with frame_count
     * > 1 this is the A-MPDU's aggregate TX response; BA_NOTIF owns reclaim,
     * so only account for the batch here. A lone frame (frame_count == 1) has
     * no BA batch, so reclaim just that TFD slot when it is at our tail. */
    if (pay_len >= 40 && pay[0] > 1) {
      uint32_t init_rate = 0;
      std::memcpy(&init_rate, pay + 4, 4);
      _agg_stats.agg_resps++;
      if (init_rate != 0) _last_tx_rate = le32toh(init_rate);
      _agg.last_agg_us = now_us();
    } else if (pay_len >= 40 && pay[0] == 1 && _agg.enabled && _aggq.queued > 0 &&
               idx == _aggq.tail) {
      reset_sched(_aggqid, _aggq.tail, IWM_AGG_STA_ID);
      _aggq.tail = static_cast<uint16_t>((_aggq.tail + 1u) % IWM_TX_RING_COUNT);
      _aggq.queued--;
      uint16_t tx_status = 0;
      std::memcpy(&tx_status, pay + 36, 2);
      const uint8_t st_code = static_cast<uint8_t>(le16toh(tx_status) & 0xFFu);
      if (st_code == 0x01 || st_code == 0x02) _tx_acked_count++;
      else _tx_failed_count++;
      drain_agg_pending();
    }
    return;
  }
  if (qid != _monqid) return;
  uint8_t frame_count = 1;
  uint32_t init_rate = 0;
  uint16_t frame_ctrl = 0;
  uint16_t tx_status = 0;
  uint16_t next_tail = static_cast<uint16_t>((idx + 1u) % IWM_TX_RING_COUNT);
  if (pay_len >= 40) {
    frame_count = pay[0];
    std::memcpy(&init_rate, pay + 4, 4);
    init_rate = le32toh(init_rate);
    std::memcpy(&frame_ctrl, pay + 34, 2);
    frame_ctrl = le16toh(frame_ctrl);
    std::memcpy(&tx_status, pay + 36, 2);
    tx_status = le16toh(tx_status);
    const size_t ssn_off = 36u + size_t(frame_count) * 4u;
    if (frame_count > 0 && ssn_off + 4u <= pay_len) {
      uint32_t raw_ssn = 0;
      std::memcpy(&raw_ssn, pay + ssn_off, 4);
      next_tail = static_cast<uint16_t>(le32toh(raw_ssn) & (IWM_TX_RING_COUNT - 1u));
    }
  }
  const uint16_t advance = static_cast<uint16_t>((next_tail - _monq.tail) & (IWM_TX_RING_COUNT - 1u));
  const uint16_t reclaim = (advance > 0 && advance <= _monq.queued) ? advance
                           : (_monq.queued > 0 ? 1u : 0u);
  for (uint16_t k = 0; k < reclaim; k++) {
    const uint16_t slot_idx = _monq.tail;
    reset_sched(_monqid, slot_idx, IWM_MONITOR_STA_ID);
    _monq.tail = static_cast<uint16_t>((slot_idx + 1u) % IWM_TX_RING_COUNT);
    if (_monq.queued > 0) _monq.queued--;
  }
  _tx_resp_count++;
  _last_tx_status = tx_status;
  if (init_rate != 0) {
    _last_tx_rate = init_rate;
  }
  const uint8_t st_code = static_cast<uint8_t>(tx_status & 0xFFu);
  if (st_code == 0x01 || st_code == 0x02) _tx_acked_count++;
  else {
    _tx_failed_count++;
    if (st_code == 0x42) _tx_status_bt_postpone++;
    if (st_code == 0x87) _tx_status_life_expire++;
  }
  if (_opt.verbose && _tx_resp_count <= 8) {
    _log("  [tx-resp #" + std::to_string(_tx_resp_count) + "] qid=" + std::to_string(qid) +
         " idx=" + std::to_string(idx) + " status=" + hex16(tx_status) +
         " rate=" + hex32(init_rate) + " reclaim=" + std::to_string(reclaim) +
         " len=" + std::to_string(pay_len));
  }
}

/* REPLY_BA_NOTIF (0xC5): firmware received a Block Ack for the A-MPDU queue.
 * scd_ssn is the first sequence number still in the firmware's BA window, so
 * every TFD slot from our tail up to (not including) scd_ssn is done. */
void Iwm7000Device::handle_ba_notif(const uint8_t *pay, size_t pay_len) {
  if (!_agg.enabled || pay_len < sizeof(iwm_ba_notif)) return;
  const auto *n = reinterpret_cast<const iwm_ba_notif *>(pay);
  if (le16toh(n->scd_flow) != _aggqid || n->sta_id != IWM_AGG_STA_ID || n->tid != _agg.tid) return;

  const uint16_t target = IWM_AGG_SSN_TO_TXQ_IDX(le16toh(n->scd_ssn) & 0x0FFFu);
  const uint16_t advance = static_cast<uint16_t>((target - _aggq.tail) & (IWM_TX_RING_COUNT - 1u));
  const uint16_t reclaim = std::min<uint16_t>(advance, _aggq.queued);
  for (uint16_t k = 0; k < reclaim; k++) {
    const uint16_t slot = _aggq.tail;
    reset_sched(_aggqid, slot, IWM_AGG_STA_ID);
    _aggq.tail = static_cast<uint16_t>((slot + 1u) % IWM_TX_RING_COUNT);
    _aggq.queued--;
  }
  if (advance > reclaim) {
    /* Firmware window skipped past our shadow (e.g. a retransmit timed out);
     * resynchronise rather than leaving stale entries stuck in the ring. */
    while (_aggq.queued > 0) {
      reset_sched(_aggqid, _aggq.tail, IWM_AGG_STA_ID);
      _aggq.tail = static_cast<uint16_t>((_aggq.tail + 1u) % IWM_TX_RING_COUNT);
      _aggq.queued--;
    }
    _aggq.tail = target;
  }

  const uint8_t txed = n->txed;
  const uint8_t done = n->txed_2_done;
  _agg_stats.notifs++;
  _agg_stats.txed += txed;
  _agg_stats.acked += done;
  _agg_stats.peak_frames = std::max<uint64_t>(_agg_stats.peak_frames, txed);
  _tx_acked_count += done;
  if (txed > done) _tx_failed_count += static_cast<uint32_t>(txed - done);

  const uint64_t now = now_us();
  _agg.last_notif_us = now;
  _agg.last_agg_us = now;
  if (_opt.verbose && _agg_stats.notifs <= 6) {
    _log("  [ba-notif #" + std::to_string(_agg_stats.notifs) + "] qid=" + std::to_string(_aggqid) +
         " tid=" + std::to_string(n->tid) + " ssn=" + std::to_string(le16toh(n->scd_ssn) & 0x0FFFu) +
         " txed=" + std::to_string(txed) + " done=" + std::to_string(done) +
         " reclaimed=" + std::to_string(reclaim) + " queued=" + std::to_string(_aggq.queued));
  }
  drain_agg_pending();
}

/* ---- TX Scheduler Queue Setup ---- */

bool Iwm7000Device::enable_ac_txq(uint8_t qid, uint8_t fifo) {
  wr(IWM_HBUS_TARG_WRPTR, (uint32_t(qid) << 8) | 0u);
  write_prph(IWM_SCD_QUEUE_STATUS_BITS(qid),
             (0u << IWM_SCD_QUEUE_STTS_REG_POS_ACTIVE) |
             (1u << IWM_SCD_QUEUE_STTS_REG_POS_SCD_ACT_EN));
  write_prph(IWM_SCD_AGGR_SEL, read_prph(IWM_SCD_AGGR_SEL) & ~(1u << qid));
  write_prph(IWM_SCD_QUEUE_RDPTR(qid), 0);
  const uint32_t reg2 =
      ((IWM_FRAME_LIMIT << IWM_SCD_QUEUE_CTX_REG2_WIN_SIZE_POS) & IWM_SCD_QUEUE_CTX_REG2_WIN_SIZE_MSK) |
      ((IWM_FRAME_LIMIT << IWM_SCD_QUEUE_CTX_REG2_FRAME_LIMIT_POS) & IWM_SCD_QUEUE_CTX_REG2_FRAME_LIMIT_MSK);
  const uint32_t ctx[2] = {0, reg2};
  write_mem(_sched_base + IWM_SCD_CONTEXT_QUEUE_OFFSET(qid), ctx, 2);
  write_prph(IWM_SCD_QUEUE_STATUS_BITS(qid),
             (1u << IWM_SCD_QUEUE_STTS_REG_POS_ACTIVE) |
             (uint32_t(fifo) << IWM_SCD_QUEUE_STTS_REG_POS_TXF) |
             (1u << IWM_SCD_QUEUE_STTS_REG_POS_WSL) |
             IWM_SCD_QUEUE_STTS_REG_MSK);
  if (qid == _cmdqid) {
    write_prph(IWM_SCD_EN_CTRL, read_prph(IWM_SCD_EN_CTRL) | (1u << qid));
  }
  return true;
}

bool Iwm7000Device::enable_txq(uint8_t sta_id, uint8_t qid, uint8_t fifo, uint16_t ssn,
                               uint8_t tid, uint8_t agg) {
  /* 7000 legacy-RX SCD write-pointer bug workaround (OpenBSD iwm_enable_txq).
   * For the A-MPDU queue the TFD ring index MUST equal the 802.11 sequence
   * number (mod 256), so ring->cur is aligned to ssn and the workaround must
   * not bump ssn (that would skip a frame and desynchronise the BA window). */
  TxRing *ring = (qid == _auxqid) ? &_auxq : (qid == _monqid) ? &_monq
                 : (qid == _aggqid) ? &_aggq : &_cmdq;
  if (agg != 0) {
    ring->cur = IWM_AGG_SSN_TO_TXQ_IDX(ssn);
    ring->tail = ring->cur;
    ring->queued = 0;
  } else if (!((ssn - ring->cur) & 0x3Fu) && ssn != ring->cur) {
    ssn = static_cast<uint16_t>((ssn + 1) & 0xFFFu);
  }

  const uint16_t idx = ssn & 0xFFu;
  ring->cur = idx;
  ring->tail = idx;
  ring->queued = 0;
  wr(IWM_HBUS_TARG_WRPTR, (uint32_t(qid) << 8) | idx);

  if (agg != 0 && nic_lock()) {
    /* ForbiddenItlwm iwm_enable_txq: SCD RDPTR is the 12-bit BA start SSN. */
    write_prph(IWM_SCD_QUEUE_RDPTR(qid), ssn);
    nic_unlock();
  }

  iwm_scd_txq_cfg_cmd cmd{};
  cmd.scd_queue = qid;
  cmd.enable = IWM_SCD_CFG_ENABLE_QUEUE;
  cmd.window = IWM_FRAME_LIMIT;
  cmd.sta_id = sta_id;
  cmd.ssn = htole16(ssn);
  cmd.tx_fifo = fifo;
  cmd.aggregate = agg;
  cmd.tid = tid;
  const int err = send_cmd(IWM_SCD_QUEUE_CFG, &cmd, sizeof(cmd), false);
  if (err) {
    _log("ERR: SCD_QUEUE_CFG qid=" + std::to_string(qid) + " sta=" + std::to_string(sta_id) +
         " err=" + std::to_string(err));
    return false;
  }
  if (nic_lock()) {
    write_prph(IWM_SCD_EN_CTRL, read_prph(IWM_SCD_EN_CTRL) | (1u << qid));
    nic_unlock();
  }
  return true;
}

/* ---- NVM, PHY_DB, MVM Commands ---- */

bool Iwm7000Device::nvm_read_section(uint16_t section, std::vector<uint8_t> &out) {
  out.clear();
  constexpr uint16_t kChunk = 2048;
  uint16_t offset = 0;
  while (offset < 32768) {
    iwm_nvm_access_cmd cmd{};
    cmd.op_code = 0; /* READ */
    cmd.target = 0;
    cmd.type = htole16(section);
    cmd.offset = htole16(offset);
    cmd.length = htole16(kChunk);
    std::vector<uint8_t> resp;
    if (send_cmd(IWM_NVM_ACCESS_CMD, &cmd, sizeof(cmd), true, &resp) != 0) return false;
    if (resp.size() < 8) return false;
    const auto *r = reinterpret_cast<const iwm_nvm_access_resp *>(resp.data());
    const uint16_t status = le16toh(r->status);
    const uint16_t rlen = le16toh(r->length);
    if (status != 0) return !out.empty();
    if (8u + rlen > resp.size()) return false;
    out.insert(out.end(), r->data, r->data + rlen);
    offset = static_cast<uint16_t>(offset + rlen);
    if (rlen < kChunk) break;
  }
  return !out.empty();
}

bool Iwm7000Device::read_nvm() {
  std::vector<uint8_t> hw, sw, reg, reg_sdp;
  const bool has_hw = nvm_read_section(IWM_NVM_SECTION_TYPE_HW, hw);
  const bool has_sw = nvm_read_section(IWM_NVM_SECTION_TYPE_SW, sw);
  nvm_read_section(IWM_NVM_SECTION_TYPE_REGULATORY, reg);
  nvm_read_section(IWM_NVM_SECTION_TYPE_REGULATORY_SDP, reg_sdp);
  _log("NVM sections: HW=" + std::to_string(hw.size()) +
       " SW=" + std::to_string(sw.size()) +
       " REG=" + std::to_string(reg.size()) +
       " REG_SDP=" + std::to_string(reg_sdp.size()));

  /* 7000 MAC address: HW section word 0x15 (byte 0x2A), 16-bit LE word byte swap. */
  bool got_mac = false;
  if (has_hw && hw.size() >= IWM_NVM_HW_ADDR_WORD * 2 + 6) {
    const uint8_t *b = hw.data() + IWM_NVM_HW_ADDR_WORD * 2;
    const uint8_t cand[6] = {b[1], b[0], b[3], b[2], b[5], b[4]};
    const bool all0 = std::all_of(cand, cand + 6, [](uint8_t x) { return x == 0; });
    const bool allf = std::all_of(cand, cand + 6, [](uint8_t x) { return x == 0xFF; });
    if (!all0 && !allf && (cand[0] & 1u) == 0) {
      std::memcpy(_hw_mac.data(), cand, 6);
      got_mac = true;
    }
  }
  if (!got_mac && nic_lock()) {
    const uint32_t m0 = read_prph(IWM_WFMP_MAC_ADDR_0);
    const uint32_t m1 = read_prph(IWM_WFMP_MAC_ADDR_1);
    nic_unlock();
    const uint8_t cand[6] = {
        uint8_t((m0 >> 24) & 0xFF), uint8_t((m0 >> 16) & 0xFF),
        uint8_t((m0 >> 8) & 0xFF),  uint8_t((m0 >> 0) & 0xFF),
        uint8_t((m1 >> 8) & 0xFF),  uint8_t((m1 >> 0) & 0xFF),
    };
    if (!std::all_of(cand, cand + 6, [](uint8_t x) { return x == 0 || x == 0xFF; })) {
      std::memcpy(_hw_mac.data(), cand, 6);
      got_mac = true;
    }
  }
  if (!got_mac) _log("WARN: could not read valid NVM/OTP MAC, using locally administered default");

  _log("NVM parsed: hw_mac=" + mac_str(_hw_mac.data()) +
       " tx_ant=0x" + hex16(valid_tx_ant()) + " rx_ant=0x" + hex16(valid_rx_ant()));
  return true;
}

uint8_t Iwm7000Device::valid_tx_ant() const {
  uint8_t a = static_cast<uint8_t>((_fw.phy_config & IWM_FW_PHY_CFG_TX_CHAIN) >> IWM_FW_PHY_CFG_TX_CHAIN_POS);
  if (_nvm_tx_ant) a &= _nvm_tx_ant;
  return a ? a : 0x1u;
}

uint8_t Iwm7000Device::valid_rx_ant() const {
  uint8_t a = static_cast<uint8_t>((_fw.phy_config & IWM_FW_PHY_CFG_RX_CHAIN) >> IWM_FW_PHY_CFG_RX_CHAIN_POS);
  if (_nvm_rx_ant) a &= _nvm_rx_ant;
  return a ? a : 0x1u;
}

void Iwm7000Device::store_phy_db(const iwm_calib_res_notif_phy_db *notif, size_t payload_len) {
  const uint16_t type = le16toh(notif->type);
  const uint16_t len = le16toh(notif->length);
  if (4u + len > payload_len) return;
  uint16_t chg_id = 0;
  if ((type == IWM_PHY_DB_CALIB_CHG_PAPD || type == IWM_PHY_DB_CALIB_CHG_TXP) && len >= 2) {
    std::memcpy(&chg_id, notif->data, 2);
    chg_id = le16toh(chg_id);
  }
  for (auto &e : _phy_db) {
    if (e.type == type && e.chg_id == chg_id) {
      e.data.assign(notif->data, notif->data + len);
      _calib_complete = true;
      return;
    }
  }
  PhyDbEntry e;
  e.type = type;
  e.chg_id = chg_id;
  e.data.assign(notif->data, notif->data + len);
  _phy_db.push_back(std::move(e));
  _calib_complete = true;
}

bool Iwm7000Device::send_phy_db_data() {
  static constexpr uint16_t kOrder[] = {IWM_PHY_DB_CFG, IWM_PHY_DB_CALIB_NCH,
                                        IWM_PHY_DB_CALIB_CHG_PAPD, IWM_PHY_DB_CALIB_CHG_TXP};
  unsigned sent = 0;
  for (uint16_t t : kOrder) {
    for (const auto &e : _phy_db) {
      if (e.type != t || e.data.empty()) continue;
      std::vector<uint8_t> buf(sizeof(iwm_phy_db_cmd_hdr) + e.data.size());
      auto *hdr = reinterpret_cast<iwm_phy_db_cmd_hdr *>(buf.data());
      hdr->type = htole16(e.type);
      hdr->length = htole16(static_cast<uint16_t>(e.data.size()));
      std::memcpy(buf.data() + sizeof(*hdr), e.data.data(), e.data.size());
      if (send_cmd(IWM_PHY_DB_CMD, buf.data(), buf.size(), false) != 0) {
        _log("ERR: PHY_DB_CMD failed for type=" + std::to_string(e.type) +
             " chg=" + std::to_string(e.chg_id));
        return false;
      }
      sent++;
    }
  }
  _log("Replayed " + std::to_string(sent) + " PHY_DB calibration sections");
  return true;
}

bool Iwm7000Device::send_sf_config(uint32_t state) {
  iwm_sf_cfg_cmd sf{};
  sf.state = htole32(state);
  sf.watermark[IWM_SF_LONG_DELAY_ON] = htole32(IWM_SF_W_MARK_SCAN);
  sf.watermark[IWM_SF_FULL_ON] = htole32(state == IWM_SF_FULL_ON ? IWM_SF_W_MARK_LEGACY : IWM_SF_W_MARK_MIMO2);
  for (unsigned i = 0; i < IWM_SF_NUM_SCENARIO; i++) {
    for (unsigned j = 0; j < IWM_SF_NUM_TIMEOUT_TYPES; j++) {
      sf.long_delay_timeouts[i][j] = htole32(IWM_SF_LONG_DELAY_AGING_TIMER);
    }
  }
  if (state == IWM_SF_FULL_ON) {
    for (unsigned i = 0; i < IWM_SF_NUM_SCENARIO; i++) {
      sf.full_on_timeouts[i][0] = htole32(i == 2 ? IWM_SF_MCAST_AGING : IWM_SF_UNICAST_AGING);
      sf.full_on_timeouts[i][1] = htole32(i == 2 ? IWM_SF_MCAST_IDLE : IWM_SF_UNICAST_IDLE);
    }
  } else {
    for (unsigned i = 0; i < IWM_SF_NUM_SCENARIO; i++) {
      sf.full_on_timeouts[i][0] = htole32(IWM_SF_AGING_DEF);
      sf.full_on_timeouts[i][1] = htole32(IWM_SF_IDLE_DEF);
    }
  }
  return send_cmd(IWM_REPLY_SF_CFG_CMD, &sf, sizeof(sf), false) == 0;
}

bool Iwm7000Device::send_phy_cfg(const Iwm7000FwImage &img, unsigned type_idx) {
  iwm_phy_cfg_cmd cmd{};
  cmd.phy_cfg = htole32(img.phy_config);
  cmd.calib_control.flow_trigger = htole32(img.calib_flow[type_idx]);
  cmd.calib_control.event_trigger = htole32(img.calib_event[type_idx]);
  return send_cmd(IWM_PHY_CONFIGURATION_CMD, &cmd, sizeof(cmd), false) == 0;
}

bool Iwm7000Device::send_tx_ant_cfg() {
  iwm_tx_ant_cfg_cmd cmd{};
  cmd.valid = htole32(valid_tx_ant());
  return send_cmd(IWM_TX_ANT_CONFIGURATION_CMD, &cmd, sizeof(cmd), false) == 0;
}

bool Iwm7000Device::send_bt_coex() {
  iwm_bt_coex_cmd cmd{};
  cmd.mode = htole32(_opt.bt_coex);
  cmd.enabled_modules = htole32(IWM_BT_COEX_HIGH_BAND_RET);
  _log("BT_CONFIG: mode=" + std::to_string(_opt.bt_coex) + " enabled_modules=0x" +
       hex32(cmd.enabled_modules));
  return send_cmd(IWM_BT_CONFIG, &cmd, sizeof(cmd), false) == 0;
}

bool Iwm7000Device::send_dqa_enable() {
  if (!_fw.has_capa(IWM_UCODE_TLV_CAPA_DQA_SUPPORT)) return true;
  iwm_dqa_enable_cmd cmd{};
  cmd.cmd_queue = htole32(_cmdqid);
  return send_cmd(IWM_WIDE_ID(5, IWM_DQA_ENABLE_CMD), &cmd, sizeof(cmd), false) == 0;
}

bool Iwm7000Device::add_aux_sta() {
  if (!enable_txq(IWM_AUX_STA_ID, _auxqid, IWM_TX_FIFO_MCAST, 0, IWM_MAX_TID_COUNT, 0)) return false;
  iwm_add_sta_cmd_v7 cmd{};
  cmd.sta_id = IWM_AUX_STA_ID;
  cmd.mac_id_n_color = htole32(IWM_FW_CMD_ID_AND_COLOR(IWM_MAC_INDEX_AUX, 0));
  cmd.tfd_queue_msk = htole32(1u << _auxqid);
  cmd.tid_disable_tx = htole16(0xFFFFu);
  uint32_t st = 0;
  const int err = send_cmd_status(IWM_ADD_STA, &cmd, sizeof(cmd), &st);
  if (err || (st & IWM_ADD_STA_STATUS_MASK) != IWM_ADD_STA_SUCCESS) {
    _log("ERR: add_aux_sta failed err=" + std::to_string(err) + " status=" + hex32(st));
    return false;
  }
  return true;
}

bool Iwm7000Device::send_phy_ctxt(unsigned phy_id, uint8_t channel, unsigned width_mhz, uint32_t action) {
  const bool is_2g = (channel <= 14);
  uint8_t width = (width_mhz >= 80 && !is_2g) ? IWM_PHY_VHT_CHANNEL_MODE80
                  : (width_mhz >= 40)         ? IWM_PHY_VHT_CHANNEL_MODE40
                                              : IWM_PHY_VHT_CHANNEL_MODE20;
  uint8_t pos = IWM_PHY_VHT_CTRL_POS_1_BELOW;
  if (width == IWM_PHY_VHT_CHANNEL_MODE80) {
    const int p = primary80_ctrl_pos(channel);
    if (p >= 0) pos = static_cast<uint8_t>(p);
    else width = IWM_PHY_VHT_CHANNEL_MODE20;
  } else if (width == IWM_PHY_VHT_CHANNEL_MODE40) {
    const int p = primary40_ctrl_pos(channel);
    if (p >= 0) pos = static_cast<uint8_t>(p);
    else width = IWM_PHY_VHT_CHANNEL_MODE20;
  }

  const uint8_t rx_ant = valid_rx_ant();
  const uint8_t chains = (rx_ant & (rx_ant - 1)) ? 2 : 1;
  const uint32_t rxchain = (uint32_t(rx_ant) << IWM_PHY_RX_CHAIN_VALID_POS) |
                           (uint32_t(chains) << IWM_PHY_RX_CHAIN_CNT_POS) |
                           (uint32_t(chains) << IWM_PHY_RX_CHAIN_MIMO_CNT_POS);

  /* 7000 uses PHY_CONTEXT_CMD v1 (36 B); no UHB variant. */
  iwm_phy_context_cmd_v1 cmd{};
  cmd.id_and_color = htole32(IWM_FW_CMD_ID_AND_COLOR(phy_id, 0));
  cmd.action = htole32(action);
  cmd.ci.band = is_2g ? IWM_PHY_BAND_24 : IWM_PHY_BAND_5;
  cmd.ci.channel = channel;
  cmd.ci.width = width;
  cmd.ci.ctrl_pos = pos;
  cmd.txchain_info = htole32(valid_tx_ant());
  cmd.rxchain_info = htole32(rxchain);
  return send_cmd(IWM_PHY_CONTEXT_CMD, &cmd, sizeof(cmd), false) == 0;
}

bool Iwm7000Device::send_mac_ctxt(uint32_t action, const uint8_t mac[6]) {
  static constexpr uint8_t kBcast[6] = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};
  iwm_mac_ctx_cmd cmd{};
  cmd.id_and_color = htole32(IWM_FW_CMD_ID_AND_COLOR(0, 0));
  cmd.action = htole32(action);
  cmd.mac_type = htole32(IWM_FW_MAC_TYPE_LISTENER);
  cmd.tsf_id = htole32(IWM_TSF_ID_A);
  std::memcpy(cmd.node_addr, mac, 6);
  std::memcpy(cmd.bssid_addr, kBcast, 6);
  cmd.cck_rates = htole32(_channel <= 14 ? 0x0Fu : 0u);
  cmd.ofdm_rates = htole32(0x15u);
  cmd.short_slot = htole32(_channel > 14 ? IWM_MAC_FLG_SHORT_SLOT : 0u);
  struct EdcaDef { uint8_t ac, fifo, aifsn; uint16_t cw_min, cw_max, txop_us; };
  const EdcaDef edca[IWM_AC_NUM] = {
      {IWM_AC_BK, IWM_TX_FIFO_BK, 7, 15, 1023, 0},
      {IWM_AC_BE, IWM_TX_FIFO_BE, 3, 15, 1023, _opt.edca_txop_us},
      {IWM_AC_VI, IWM_TX_FIFO_VI, 2, 7, 15, 3008},
      {IWM_AC_VO, IWM_TX_FIFO_VO, 2, 3, 7, 1504},
  };
  for (const auto &e : edca) {
    auto &a = cmd.ac[e.ac];
    a.cw_min = htole16(e.cw_min);
    a.cw_max = htole16(e.cw_max);
    a.aifsn = e.aifsn;
    a.fifos_mask = static_cast<uint8_t>(1u << e.fifo);
    a.edca_txop = htole16(e.txop_us);
  }
  cmd.qos_flags = htole32(IWM_MAC_QOS_FLG_UPDATE_EDCA);
  cmd.filter_flags = htole32(IWM_MAC_FILTER_IN_PROMISC |
                             IWM_MAC_FILTER_IN_CONTROL_AND_MGMT |
                             IWM_MAC_FILTER_ACCEPT_GRP |
                             IWM_MAC_FILTER_IN_BEACON |
                             IWM_MAC_FILTER_IN_PROBE_REQUEST |
                             IWM_MAC_FILTER_IN_CRC32);
  return send_cmd(IWM_MAC_CONTEXT_CMD, &cmd, sizeof(cmd), false) == 0;
}

bool Iwm7000Device::send_binding(uint32_t action) {
  /* 7000-29 has no CDB: BINDING_CONTEXT_CMD v1 (24 B, no lmac_id). */
  iwm_binding_cmd_v1 cmd{};
  cmd.id_and_color = htole32(IWM_FW_CMD_ID_AND_COLOR(0, 0));
  cmd.action = htole32(action);
  cmd.macs[0] = htole32(IWM_FW_CMD_ID_AND_COLOR(0, 0));
  for (unsigned i = 1; i < IWM_MAX_MACS_IN_BINDING; i++) cmd.macs[i] = htole32(IWM_FW_CTXT_INVALID);
  cmd.phy = htole32(IWM_FW_CMD_ID_AND_COLOR(0, 0));
  uint32_t st = 0;
  const int err = send_cmd_status(IWM_BINDING_CONTEXT_CMD, &cmd, sizeof(cmd), &st);
  if (err || st != 0) {
    _log("ERR: BINDING_CONTEXT_CMD err=" + std::to_string(err) + " status=" + hex32(st));
    return false;
  }
  return true;
}

bool Iwm7000Device::add_monitor_sta() {
  /* 3168-29 API bit30 STA_TYPE=0 -> ADD_STA v7 (40 B). */
  iwm_add_sta_cmd_v7 cmd{};
  cmd.sta_id = IWM_MONITOR_STA_ID;
  cmd.mac_id_n_color = htole32(IWM_FW_CMD_ID_AND_COLOR(0, 0));
  const uint8_t tx_ant = valid_tx_ant();
  const bool mimo2 = (tx_ant & (tx_ant - 1u)) != 0;
  const uint32_t fat = (_width_mhz >= 80 && _channel > 14) ? IWM_STA_FLG_FAT_EN_80MHZ
                       : (_width_mhz >= 40)                ? IWM_STA_FLG_FAT_EN_40MHZ
                                                           : IWM_STA_FLG_FAT_EN_20MHZ;
  cmd.tfd_queue_msk = htole32(1u << _monqid);
  cmd.station_flags = htole32(fat | (mimo2 ? IWM_STA_FLG_MIMO_EN_MIMO2 : IWM_STA_FLG_MIMO_EN_SISO));
  cmd.station_flags_msk = htole32(IWM_STA_FLG_FAT_EN_MSK | IWM_STA_FLG_MIMO_EN_MSK);
  cmd.tid_disable_tx = htole16(0xFFFFu);

  uint32_t st = 0;
  const int err = send_cmd_status(IWM_ADD_STA, &cmd, sizeof(cmd), &st);
  if (err || (st & IWM_ADD_STA_STATUS_MASK) != IWM_ADD_STA_SUCCESS) {
    _log("ERR: ADD_STA(monitor) err=" + std::to_string(err) + " status=" + hex32(st));
    return false;
  }
  return true;
}

bool Iwm7000Device::send_mcc_update(const char alpha2[2]) {
  if (!_fw.has_capa(IWM_UCODE_TLV_CAPA_LAR_SUPPORT)) return true;
  iwm_mcc_update_cmd cmd{};
  cmd.mcc = htole16(static_cast<uint16_t>((uint16_t(uint8_t(alpha2[0])) << 8) | uint8_t(alpha2[1])));
  cmd.source_id = (_fw.has_api(IWM_UCODE_TLV_API_WIFI_MCC_UPDATE) ||
                   _fw.has_capa(IWM_UCODE_TLV_CAPA_LAR_MULTI_MCC))
                      ? IWM_MCC_SOURCE_GET_CURRENT
                      : IWM_MCC_SOURCE_OLD_FW;
  std::vector<uint8_t> resp;
  const int err = send_cmd(IWM_MCC_UPDATE_CMD, &cmd, sizeof(cmd), true, &resp);
  if (err == 0 && resp.size() >= sizeof(iwm_mcc_update_resp_v3)) {
    const auto *r = reinterpret_cast<const iwm_mcc_update_resp_v3 *>(resp.data());
    const uint16_t got = le16toh(r->mcc);
    char cc[3] = {char((got >> 8) & 0xFF), char(got & 0xFF), 0};
    _log(std::string("LAR MCC_UPDATE('") + alpha2[0] + alpha2[1] + "') -> country='" + cc +
         "' channels=" + std::to_string(le32toh(r->n_channels)) +
         " status=" + std::to_string(le32toh(r->status)));
  }
  return err == 0;
}

bool Iwm7000Device::send_mcast_filter_pass_all() {
  iwm_mcast_filter_cmd cmd{};
  cmd.filter_own = 0;
  cmd.pass_all = 1;
  return send_cmd(IWM_MCAST_FILTER_CMD, &cmd, sizeof(cmd), false) == 0;
}

bool Iwm7000Device::send_mac_power() {
  iwm_mac_power_cmd cmd{};
  cmd.id_and_color = htole32(IWM_FW_CMD_ID_AND_COLOR(0, 0));
  cmd.keep_alive_seconds = htole16(25);
  return send_cmd(IWM_MAC_PM_POWER_TABLE, &cmd, sizeof(cmd), false) == 0;
}

bool Iwm7000Device::send_time_quota() {
  iwm_time_quota_cmd_v1 cmd{};
  for (unsigned i = 0; i < IWM_MAX_BINDINGS; i++) {
    cmd.quotas[i].id_and_color = htole32(IWM_FW_CTXT_INVALID);
  }
  cmd.quotas[0].id_and_color = htole32(IWM_FW_CMD_ID_AND_COLOR(0, 0));
  cmd.quotas[0].quota = htole32(IWM_MAX_QUOTA);
  return send_cmd(IWM_TIME_QUOTA_CMD, &cmd, sizeof(cmd), false) == 0;
}

bool Iwm7000Device::send_thermal_backoff() {
  uint32_t backoff = 0;
  return send_cmd(IWM_REPLY_THERMAL_MNG_BACKOFF, &backoff, sizeof(backoff), false) == 0;
}

bool Iwm7000Device::disable_beacon_filter() {
  // BEACON_FILTERING_CMD payload is struct iwl_beacon_filter_cmd (11 x u32 = 44 bytes).
  // Real 3168-29 firmware ignored a 20-byte payload: host command 0xD2 timed out.
  struct iwm_beacon_filter_cmd {
    uint32_t bf_energy_delta;
    uint32_t bf_roaming_energy_delta;
    uint32_t bf_roaming_state;
    uint32_t bf_temp_threshold;
    uint32_t bf_temp_fast_filter;
    uint32_t bf_temp_slow_filter;
    uint32_t bf_enable_beacon_filter;
    uint32_t bf_debug_flag;
    uint32_t bf_escape_timer;
    uint32_t ba_escape_timer;
    uint32_t ba_enable_beacon_abort;
  };
  static_assert(sizeof(iwm_beacon_filter_cmd) == 44, "beacon filter cmd size");
  iwm_beacon_filter_cmd cmd{};
  return send_cmd(IWM_REPLY_BEACON_FILTERING_CMD, &cmd, sizeof(cmd), false) == 0;
}

void Iwm7000Device::dump_fw_error() {
  if (_lmac_err_ptr >= 0x800000) {
    iwm_error_event_table t{};
    if (read_mem(_lmac_err_ptr, &t, sizeof(t) / 4) && t.valid) {
      _log("LMAC ERROR: id=" + hex32(t.error_id) + " valid=" + std::to_string(t.valid) +
           " pc=" + hex32(t.log_pc) + " blink2=" + hex32(t.blink2) +
           " ilink1=" + hex32(t.ilink1) + " data1=" + hex32(t.data1) +
           " data2=" + hex32(t.data2) + " data3=" + hex32(t.data3) +
           " last_cmd=" + hex32(t.last_cmd_id) + " fh=" + hex32(t.flow_handler));
    }
  }
  _log("  MONQ cur=" + std::to_string(_monq.cur) + " tail=" + std::to_string(_monq.tail) +
       " queued=" + std::to_string(_monq.queued) + " tx_resp=" + std::to_string(_tx_resp_count) +
       " bt_postpone=" + std::to_string(_tx_status_bt_postpone) +
       " life_expire=" + std::to_string(_tx_status_life_expire));
}

/* ---- Top-level Bring-up ---- */

bool Iwm7000Device::start(std::string &error) {
  /* Stage 0: verify and parse firmware before touching hardware */
  if (!iwm7000_load_firmware_file(_opt.fw_path, _opt.fw_sha256, _fw, error)) return false;
  _log("Loaded firmware: " + _fw.version_str + " (API " + std::to_string(_fw.api_ver) +
       ", SHA256=" + _fw.sha256_hex.substr(0, 16) + "..., PHY_SKU=" + hex32(_fw.phy_config) +
       ", paging=" + std::to_string(_fw.paging_mem_size) + " B" +
       ", DQA=" + (_fw.has_capa(IWM_UCODE_TLV_CAPA_DQA_SUPPORT) ? "1" : "0") +
       ", STA_TYPE=" + (_fw.has_api(IWM_UCODE_TLV_API_STA_TYPE) ? "1" : "0") + ")");
  if (_fw.api_ver < 22 || _fw.api_ver > 29) {
    error = "unexpected 7000-series firmware API version " + std::to_string(_fw.api_ver);
    return false;
  }
  _cmdqid = _fw.has_capa(IWM_UCODE_TLV_CAPA_DQA_SUPPORT) ? IWM_DQA_CMD_QUEUE : IWM_CMD_QUEUE_LEGACY;
  _auxqid = _fw.has_capa(IWM_UCODE_TLV_CAPA_DQA_SUPPORT) ? IWM_DQA_AUX_QUEUE : IWM_AUX_QUEUE_LEGACY;
  _monqid = _fw.has_capa(IWM_UCODE_TLV_CAPA_DQA_SUPPORT) ? IWM_DQA_INJECT_MONITOR_QUEUE : IWM_AUX_QUEUE_LEGACY;

  /* STAGE 1 */
  _log("=== STAGE 1: Open RegProxy & Probe Registers (8086:24FB) ===");
  bool opened = false;
  for (int attempt = 0; attempt < 8; attempt++) {
    std::string open_err;
    if (_proxy.open(open_err, kIntelVendor, kDev3168)) {
      _hw_rev_raw = rd(IWM_CSR_HW_REV);
      if (_hw_rev_raw != 0xFFFFFFFFu && _hw_rev_raw != 0u) {
        opened = true;
        break;
      }
      _proxy.close();
      open_err = "CSR_HW_REV read " + hex32(_hw_rev_raw) + " (waiting for PCIe wake)";
    }
    error = open_err;
    delay_us(250000);
  }
  if (!opened) return false;
  _hw_rf_id = rd(IWM_CSR_HW_RF_ID);
  _log("Opened PCI " + hex16(_proxy.vendor()) + ":" + hex16(_proxy.device()) +
       " subsys " + hex16(_proxy.subsystem_vendor()) + ":" + hex16(_proxy.subsystem()) +
       " BAR0=" + std::to_string(_proxy.bar_len()) +
       " HW_REV=" + hex32(_hw_rev_raw) + " RF_ID=" + hex32(_hw_rf_id));
  if (_proxy.bar_len() < 0x2000) {
    error = "BAR0 too small (< 0x2000), cannot access FH/CSR registers";
    return false;
  }
  if (!start_hw(error)) return false;
  _log("STAGE 1 OK: APMG clock enabled, MSI forced, " + reg_snapshot());
  if (_rfkill) { error = "Hardware RF-Kill switch is active"; return false; }

  /* STAGE 2 */
  _log("=== STAGE 2: Allocate 36-bit DMA Rings & Arm Close Ops ===");
  if (!alloc_rings(error)) return false;
  arm_close_ops();
  _started = true;

  /* STAGE 3A: INIT uCode */
  _log("=== STAGE 3A: Boot INIT uCode (NVM + PHY Calibration) ===");
  _init_complete = false;
  _calib_complete = false;
  _phy_db.clear();
  if (!boot_ucode(_fw.init, "INIT", error)) return false;
  if (!send_bt_coex()) { error = "INIT BT_CONFIG failed"; return false; }
  read_nvm();
  if (!send_sf_config(IWM_SF_INIT_OFF)) { error = "INIT SF_CFG failed"; return false; }
  if (!send_tx_ant_cfg()) { error = "INIT TX_ANT_CFG failed"; return false; }
  if (!send_phy_cfg(_fw, 1)) { error = "INIT PHY_CFG failed"; return false; }
  if (!wait_for("INIT_COMPLETE_NOTIF + CALIB_RES_NOTIF_PHY_DB", IWM_CSR_INT,
                [&] { return _init_complete && _calib_complete && !_phy_db.empty(); }, 4000)) {
    error = "timeout waiting for INIT_COMPLETE / PHY_DB (got " +
            std::to_string(_phy_db.size()) + " PHY_DB sections)";
    dump_fw_error();
    return false;
  }
  _log("STAGE 3A OK: INIT_COMPLETE received! Collected " + std::to_string(_phy_db.size()) +
       " PHY_DB sections");

  /* STAGE 3B: REGULAR uCode */
  _log("=== STAGE 3B: Boot REGULAR uCode + MVM Init ===");
  stop_device();
  if (!start_hw(error)) return false;
  if (!boot_ucode(_fw.regular, "REGULAR", error)) return false;
  if (!setup_and_send_paging()) { error = "FW paging setup failed"; return false; }
  if (!send_tx_ant_cfg()) { error = "RT TX_ANT_CFG failed"; return false; }
  if (!send_phy_db_data()) { error = "PHY_DB replay failed"; return false; }
  if (!send_phy_cfg(_fw, 0)) { error = "RT PHY_CFG failed"; return false; }
  if (!send_bt_coex()) { error = "BT_CONFIG failed"; return false; }
  if (_fw.has_capa(IWM_UCODE_TLV_CAPA_SOC_LATENCY_SUPPORT)) {
    /* 3168-29 capa bit37 = 0; keep the hook for other 7000 variants. */
    uint32_t cmd[2] = {IWM_SOC_CONFIG_CMD_FLAGS_DISCRETE, 0};
    send_cmd(IWM_WIDE_ID(IWM_SYSTEM_GROUP, IWM_SOC_CONFIGURATION_CMD), cmd, sizeof(cmd), false);
  }
  if (!send_dqa_enable()) { error = "DQA_ENABLE failed"; return false; }
  if (!add_aux_sta()) { error = "ADD_AUX_STA failed"; return false; }

  for (unsigned i = 0; i < IWM_NUM_PHY_CTX; i++) {
    if (!send_phy_ctxt(i, 1, 20, IWM_FW_CTXT_ACTION_ADD)) {
      error = "initial PHY_CONTEXT_CMD(ADD) #" + std::to_string(i) + " failed";
      return false;
    }
  }
  if (!send_thermal_backoff()) { error = "THERMAL_MNG_BACKOFF failed"; return false; }
  {
    iwm_device_power_cmd pwr{};
    if (send_cmd(IWM_POWER_TABLE_CMD, &pwr, sizeof(pwr), false) != 0) {
      error = "POWER_TABLE_CMD failed";
      return false;
    }
  }
  send_mcc_update("ZZ");
  if (!enable_txq(IWM_MONITOR_STA_ID, _monqid, IWM_TX_FIFO_BE, 0, IWM_MAX_TID_COUNT, 0)) {
    error = "enable monitor TX queue failed";
    return false;
  }
  if (!disable_beacon_filter()) { error = "BEACON_FILTERING_CMD failed"; return false; }
  _log("STAGE 3B OK: REGULAR firmware fully initialized and ready!");
  return true;
}

bool Iwm7000Device::start_monitor(uint8_t channel, unsigned width_mhz, const uint8_t mac[6]) {
  _log("=== STAGE 4: Start Monitor/Listener on Ch " + std::to_string(channel) +
       " @ " + std::to_string(width_mhz) + " MHz (MAC " + mac_str(mac) + ") ===");
  _channel = channel;
  _width_mhz = width_mhz;
  std::memcpy(_mon_mac.data(), mac, 6);

  if (!send_phy_ctxt(0, channel, width_mhz, IWM_FW_CTXT_ACTION_MODIFY)) {
    _log("ERR: PHY_CONTEXT_CMD(MODIFY) failed for ch " + std::to_string(channel));
    return false;
  }
  if (!send_mac_ctxt(IWM_FW_CTXT_ACTION_ADD, mac)) {
    _log("ERR: MAC_CONTEXT_CMD(ADD) failed");
    return false;
  }
  if (!send_binding(IWM_FW_CTXT_ACTION_ADD)) {
    _log("ERR: BINDING_CONTEXT_CMD(ADD) failed");
    return false;
  }
  if (!add_monitor_sta()) {
    _log("ERR: ADD_STA(monitor) failed");
    return false;
  }
  if (!send_mac_ctxt(IWM_FW_CTXT_ACTION_MODIFY, mac)) {
    _log("ERR: MAC_CONTEXT_CMD(MODIFY) failed");
    return false;
  }
  if (!send_sf_config(IWM_SF_FULL_ON)) { _log("ERR: SF_CFG(FULL_ON) failed"); return false; }
  if (!send_mcast_filter_pass_all()) { _log("ERR: MCAST_FILTER_CMD failed"); return false; }
  if (!send_mac_power()) { _log("ERR: MAC_PM_POWER_TABLE failed"); return false; }
  if (!send_time_quota()) { _log("ERR: TIME_QUOTA_CMD failed"); return false; }

  _log("STAGE 4 OK: Radio is LIVE and listening on Ch " + std::to_string(channel) +
       " (" + std::to_string(width_mhz) + " MHz)!");
  return true;
}

bool Iwm7000Device::set_channel(uint8_t channel, unsigned width_mhz) {
  if (channel == _channel && width_mhz == _width_mhz) return true;
  if ((_channel <= 14) != (channel <= 14)) {
    _log("channel change across bands (" + std::to_string(_channel) + " -> " +
         std::to_string(channel) + ") skipped live");
    return false;
  }
  const uint8_t old_ch = _channel;
  const unsigned old_w = _width_mhz;
  if (_agg.enabled) agg_disable(true);
  _channel = channel;
  _width_mhz = width_mhz;
  if (!send_phy_ctxt(0, channel, width_mhz, IWM_FW_CTXT_ACTION_MODIFY)) {
    _channel = old_ch;
    _width_mhz = old_w;
    return false;
  }
  _log("now on channel " + std::to_string(channel) + " (" + std::to_string(width_mhz) + " MHz)");
  return true;
}

bool Iwm7000Device::set_mac_address(const uint8_t mac[6]) {
  if (std::memcmp(_mon_mac.data(), mac, 6) == 0) return true;
  if (_agg.enabled) agg_disable(true);
  std::memcpy(_mon_mac.data(), mac, 6);
  return send_mac_ctxt(IWM_FW_CTXT_ACTION_MODIFY, mac);
}

bool Iwm7000Device::set_country(const std::string &alpha2) {
  _country = alpha2;
  if (!_fw.has_capa(IWM_UCODE_TLV_CAPA_LAR_SUPPORT) || alpha2.size() != 2) return false;
  static constexpr uint8_t kSources[] = {2, 5, 1, 9, IWM_MCC_SOURCE_GET_CURRENT};
  for (uint8_t src : kSources) {
    iwm_mcc_update_cmd cmd{};
    cmd.mcc = htole16(static_cast<uint16_t>((uint16_t(uint8_t(alpha2[0])) << 8) | uint8_t(alpha2[1])));
    cmd.source_id = src;
    std::vector<uint8_t> resp;
    if (send_cmd(IWM_MCC_UPDATE_CMD, &cmd, sizeof(cmd), true, &resp) == 0 &&
        resp.size() >= sizeof(iwm_mcc_update_resp_v3)) {
      const auto *r = reinterpret_cast<const iwm_mcc_update_resp_v3 *>(resp.data());
      const uint16_t got = le16toh(r->mcc);
      char cc[3] = {char((got >> 8) & 0xFF), char(got & 0xFF), 0};
      if (std::string(cc) == alpha2) {
        _log("LAR country set to '" + alpha2 + "' via source " + std::to_string(src));
        return true;
      }
    }
  }
  return false;
}

uint16_t Iwm7000Device::rx_closed_rb() const {
  if (!_rx_stat) return 0;
  const auto *stat = reinterpret_cast<const volatile iwm_rb_status *>(_rx_stat.va);
  return le16toh(stat->closed_rb_num) & 0x0FFFu;
}

void Iwm7000Device::dump_tx_debug() {
  if (!nic_lock()) return;
  const uint32_t en = read_prph(IWM_SCD_EN_CTRL);
  const uint32_t rdptr = read_prph(IWM_SCD_QUEUE_RDPTR(_monqid));
  const uint32_t wrptr = read_prph(IWM_SCD_QUEUE_WRPTR(_monqid));
  const uint32_t stts = read_prph(IWM_SCD_QUEUE_STATUS_BITS(_monqid));
  const uint32_t txfact = read_prph(IWM_SCD_TXFACT);
  const uint32_t tssr = rd(IWM_FH_TSSR_TX_STATUS_REG);
  nic_unlock();
  _log("TX DBG q=" + std::to_string(_monqid) + " SCD_EN=" + hex32(en) +
       " TXFACT=" + hex32(txfact) + " RD=" + hex32(rdptr) + " WR=" + hex32(wrptr) +
       " STTS=" + hex32(stts) + " TSSR=" + hex32(tssr) + "; " + reg_snapshot());
}

/* Shared TFD/TX_CMD submission for the monitor injection queue and the
 * firmware A-MPDU aggregation queue. With agg=true the frame is converted to
 * QoS Data on `tid` and stamped with `agg_seq`, so the TFD ring index equals
 * the 802.11 sequence number (IWM_AGG_SSN_TO_TXQ_IDX) as 7000 SCD requires. */
bool Iwm7000Device::transmit_on(TxRing &ring, uint8_t sta_id, uint8_t tid, const uint8_t *frame,
                                size_t len, bool expect_ack, uint32_t rate_n_flags,
                                bool agg, uint16_t agg_seq) {
  if (!healthy() || !frame || len < 24 || len > 3500) return false;
  if (ring.queued >= (agg ? kAggQueueCap : IWM_TX_RING_COUNT - 2)) return false;

  std::vector<uint8_t> qos;
  const uint8_t *f = frame;
  size_t n = len;
  if (agg) {
    if (ring.cur != IWM_AGG_SSN_TO_TXQ_IDX(agg_seq)) {
      _log("ERR: aggregate ring index drift (cur=" + std::to_string(ring.cur) +
           ", seq=" + std::to_string(agg_seq) + "); refusing frame");
      return false;
    }
    if (!awdl::build_qos_data(frame, len, tid, agg_seq, qos)) return false;
    f = qos.data();
    n = qos.size();
  }

  const size_t hdrlen = ieee80211_hdrlen(f, n);
  if (hdrlen < 24 || hdrlen > n) return false;
  const size_t body_len = n - hdrlen;

  const uint16_t idx = agg ? IWM_AGG_SSN_TO_TXQ_IDX(agg_seq) : ring.cur;
  DmaBuf cmd_buf = ring.cmd_buf[idx];
  DmaBuf pay_buf = ring.tx_payload[idx];
  auto *devcmd = reinterpret_cast<iwm_device_cmd *>(cmd_buf.va);
  std::memset(devcmd, 0, sizeof(iwm_cmd_header) + sizeof(iwm_tx_cmd) + hdrlen + 4);

  devcmd->hdr.code = IWM_TX_CMD;
  devcmd->hdr.flags = 0;
  devcmd->hdr.idx = static_cast<uint8_t>(idx);
  devcmd->hdr.qid = ring.qid;

  const bool is_data = (f[0] & 0x0Cu) == 0x08u;
  auto *tx = reinterpret_cast<iwm_tx_cmd *>(devcmd->data);
  tx->len = htole16(static_cast<uint16_t>(n));
  tx->sta_id = sta_id;
  tx->tid_tspec = agg ? tid : IWM_MAX_TID_COUNT;
  tx->life_time = htole32(IWM_TX_CMD_LIFE_TIME_PROBE_RESP);
  tx->rts_retry_limit = 7;
  tx->data_retry_limit = expect_ack ? (is_data ? 10u : 3u) : 0u;

  if (rate_n_flags == 0) {
    const uint32_t ant = (valid_tx_ant() & 1) ? IWM_RATE_MCS_ANT_A_MSK : IWM_RATE_MCS_ANT_B_MSK;
    rate_n_flags = (_channel > 14) ? (0x0Du | ant) : (0x0Au | IWM_RATE_MCS_CCK_MSK | ant);
  }
  tx->rate_n_flags = htole32(rate_n_flags);

  uint32_t flags = 0;
  if (expect_ack) flags |= IWM_TX_CMD_FLG_ACK;
  const uint64_t scratch_pa = cmd_buf.pa + sizeof(iwm_cmd_header) + offsetof(iwm_tx_cmd, scratch);
  tx->dram_lsb_ptr = htole32(static_cast<uint32_t>(scratch_pa & 0xFFFFFFFFu));
  tx->dram_msb_ptr = iwm_get_dma_hi_addr(scratch_pa);

  const size_t raw_tb1 = sizeof(iwm_cmd_header) + sizeof(iwm_tx_cmd) + hdrlen - kTxTb0Size;
  const size_t tb1_len = (raw_tb1 + 3u) & ~size_t(3u);
  if (tb1_len != raw_tb1) {
    flags |= IWM_TX_CMD_FLG_MH_PAD;
    tx->offload_assist |= htole16(IWM_TX_CMD_OFFLD_PAD);
  }
  tx->tx_flags = htole32(flags);

  std::memcpy(devcmd->data + sizeof(iwm_tx_cmd), f, hdrlen);
  if (body_len > 0) std::memcpy(pay_buf.va, f + hdrlen, body_len);

  auto *descs = reinterpret_cast<iwm_tfd *>(ring.desc.va);
  iwm_tfd &d = descs[idx];
  std::memset(&d, 0, sizeof(d));
  d.tbs[0].lo = htole32(static_cast<uint32_t>(cmd_buf.pa & 0xFFFFFFFFu));
  d.tbs[0].hi_n_len = htole16(static_cast<uint16_t>(
      iwm_get_dma_hi_addr(cmd_buf.pa) | (kTxTb0Size << 4)));
  const uint64_t tb1_pa = cmd_buf.pa + kTxTb0Size;
  d.tbs[1].lo = htole32(static_cast<uint32_t>(tb1_pa & 0xFFFFFFFFu));
  d.tbs[1].hi_n_len = htole16(static_cast<uint16_t>(
      iwm_get_dma_hi_addr(tb1_pa) | (tb1_len << 4)));
  if (body_len > 0) {
    d.tbs[2].lo = htole32(static_cast<uint32_t>(pay_buf.pa & 0xFFFFFFFFu));
    d.tbs[2].hi_n_len = htole16(static_cast<uint16_t>(
        iwm_get_dma_hi_addr(pay_buf.pa) | (body_len << 4)));
    d.num_tbs = 3;
  } else {
    d.num_tbs = 2;
  }
  MemoryBarrier();

  update_sched(ring.qid, idx, sta_id, static_cast<uint16_t>(n));
  ring.cur = agg ? IWM_AGG_SSN_TO_TXQ_IDX(static_cast<uint16_t>(agg_seq + 1u))
                 : static_cast<uint16_t>((ring.cur + 1) % IWM_TX_RING_COUNT);
  ring.queued++;
  wr(IWM_HBUS_TARG_WRPTR, (uint32_t(ring.qid) << 8) | ring.cur);
  return true;
}

bool Iwm7000Device::transmit_frame(const uint8_t *frame, size_t len, bool expect_ack,
                                   uint32_t rate_n_flags) {
  if (!healthy() || !frame || len < 24 || len > 3500) return false;
  const uint64_t now = now_us();
  observe_tx_frame(frame, len, expect_ack);

  /* Under an agreed TX Block Ack session, steer plain unicast data frames to
   * the peer into the 7000 firmware A-MPDU queue. The firmware chains them
   * into A-MPDUs and answers each burst with REPLY_BA_NOTIF (0xC5). Anything
   * outside this exact pattern (management, multicast, other peers, full
   * queue) stays on the proven monitor single-frame path. */
  if (_agg.enabled && _agg.step == AggState::Step::Agreed &&
      expect_ack && frame[0] == 0x08u && (frame[1] & 0x01u) == 0 &&
      std::memcmp(frame + 4, _agg.peer.data(), 6) == 0) {
    if (_agg.pending.empty() && _aggq.queued < kAggQueueCap &&
        transmit_on(_aggq, IWM_AGG_STA_ID, _agg.tid, frame, len,
                    true, rate_n_flags, true, _agg.next_seq)) {
      _agg.next_seq = static_cast<uint16_t>((_agg.next_seq + 1u) & 0x0FFFu);
      _agg_stats.frames++;
      _agg.last_agg_us = now;
      return true;
    }
    if (_agg.pending.size() < kAggPendingCap) {
      _agg.pending.push_back({std::vector<uint8_t>(frame, frame + len), rate_n_flags});
      _agg_stats.waiting = static_cast<uint16_t>(_agg.pending.size());
      return true;
    }
    _log("aggregate: pending FIFO full; sending a single frame on the monitor queue");
  }

  return transmit_on(_monq, IWM_MONITOR_STA_ID, IWM_MAX_TID_COUNT,
                     frame, len, expect_ack, rate_n_flags);
}

/* ---- Block Ack / A-MPDU aggregation (7000 DQA firmware offload) ---- */

static constexpr uint8_t kAwdlBssid[6] = {0x00, 0x25, 0x00, 0xff, 0x94, 0x73};

bool Iwm7000Device::inject_mgmt(const uint8_t *frame, size_t len) {
  if (!healthy() || !frame || len < 24) return false;
  const uint32_t ant = (valid_tx_ant() & 1) ? IWM_RATE_MCS_ANT_A_MSK : IWM_RATE_MCS_ANT_B_MSK;
  const uint32_t mgmt_rate = (_channel > 14) ? (0x0Du | ant) : (0x0Au | IWM_RATE_MCS_CCK_MSK | ant);
  return transmit_on(_monq, IWM_MONITOR_STA_ID, IWM_MAX_TID_COUNT,
                     frame, len, true, mgmt_rate);
}

/* ADD_STA + SCD_QUEUE_CFG for the TID-0 A-MPDU queue. Mirrors
 * ForbiddenItlwm iwm_ba_task + iwm_sta_tx_agg + iwm_enable_txq:
 * SCD_QUEUE_CFG (aggregate=1) must be issued before ADD_STA references qid. */
bool Iwm7000Device::agg_enable(const uint8_t peer[6], uint16_t ssn,
                               uint16_t window, uint8_t tid) {
  if (!_agg.available || !_fw.has_capa(IWM_UCODE_TLV_CAPA_DQA_SUPPORT) || tid >= IWM_MAX_TID_COUNT) {
    _log("aggregate: firmware has no DQA capability or no A-MPDU ring");
    return false;
  }
  /* send_cmd() waits through poll_once(), which must not re-enter agg_tick. */
  const bool prev_guard = _agg.in_tick;
  _agg.in_tick = true;
  const auto finish = [&](bool ok) {
    _agg.in_tick = prev_guard;
    return ok;
  };
  const uint8_t fifo = (tid == 0 || tid == 3) ? IWM_TX_FIFO_BE
                       : (tid == 1 || tid == 2) ? IWM_TX_FIFO_VI : IWM_TX_FIFO_VO;
  if (!enable_txq(IWM_AGG_STA_ID, _aggqid, fifo, ssn, tid, 1)) {
    _log("aggregate: SCD_QUEUE_CFG(aggregate=1) refused");
    return finish(false);
  }

  iwm_add_sta_cmd_v7 cmd{};
  cmd.add_modify = _agg.sta_added ? 1 : 0;
  cmd.sta_id = IWM_AGG_STA_ID;
  cmd.mac_id_n_color = htole32(IWM_FW_CMD_ID_AND_COLOR(0, 0));
  std::memcpy(cmd.addr, peer, 6);
  cmd.tfd_queue_msk = htole32(1u << _aggqid);
  cmd.tid_disable_tx = htole16(static_cast<uint16_t>(~(1u << tid)));
  const uint8_t tx_ant = valid_tx_ant();
  const bool mimo2 = (tx_ant & (tx_ant - 1u)) != 0;
  const uint32_t fat = (_width_mhz >= 80 && _channel > 14) ? IWM_STA_FLG_FAT_EN_80MHZ
                       : (_width_mhz >= 40)                ? IWM_STA_FLG_FAT_EN_40MHZ
                                                           : IWM_STA_FLG_FAT_EN_20MHZ;
  cmd.station_flags = htole32(fat | (mimo2 ? IWM_STA_FLG_MIMO_EN_MIMO2 : IWM_STA_FLG_MIMO_EN_SISO) |
                              IWM_STA_FLG_MAX_AGG_SIZE_64K | IWM_STA_FLG_AGG_MPDU_DENS_8US);
  cmd.station_flags_msk = htole32(IWM_STA_FLG_FAT_EN_MSK | IWM_STA_FLG_MIMO_EN_MSK |
                                  IWM_STA_FLG_MAX_AGG_SIZE_MSK | IWM_STA_FLG_AGG_MPDU_DENS_MSK);
  if (_agg.sta_added) {
    cmd.modify_mask = IWM_STA_MODIFY_QUEUES | IWM_STA_MODIFY_TID_DISABLE_TX;
  }
  uint32_t st = 0;
  int err = send_cmd_status(IWM_ADD_STA, &cmd, sizeof(cmd), &st);
  if (err || (st & IWM_ADD_STA_STATUS_MASK) != IWM_ADD_STA_SUCCESS) {
    if (_agg.sta_added) {
      /* The station may have been dropped by a channel/MAC change; retry as
       * a fresh station before giving up on aggregation. */
      _agg.sta_added = false;
      cmd.add_modify = 0;
      cmd.modify_mask = 0;
      err = send_cmd_status(IWM_ADD_STA, &cmd, sizeof(cmd), &st);
    }
  }
  if (err || (st & IWM_ADD_STA_STATUS_MASK) != IWM_ADD_STA_SUCCESS) {
    _log("ERR: ADD_STA(aggregate) err=" + std::to_string(err) + " status=" + hex32(st));
    return finish(false);
  }

  _agg.sta_added = true;
  _agg.enabled = true;
  _agg.tid = tid;
  _agg.window = (window == 0 || window > kAggQueueCap) ? kAggQueueCap : window;
  _agg.next_seq = ssn;
  _aggq.cur = _aggq.tail = IWM_AGG_SSN_TO_TXQ_IDX(ssn);
  _aggq.queued = 0;
  const uint64_t now = now_us();
  _agg.last_notif_us = now;
  _agg.frames_at_agree = _agg_stats.frames;
  _agg.notifs_at_agree = _agg_stats.notifs;
  _agg.singles_at_agree = _tx_resp_count;
  _log("aggregate: queue ready (qid=" + std::to_string(_aggqid) +
       ", sta=" + std::to_string(IWM_AGG_STA_ID) + ", tid=" + std::to_string(tid) +
       ", ssn=" + std::to_string(ssn) + ", window=" + std::to_string(_agg.window) + ")");
  return finish(true);
}

void Iwm7000Device::agg_drop_pending() {
  const size_t dropped = _agg.pending.size();
  _agg.pending.clear();
  _agg_stats.waiting = 0;
  if (dropped) _log("aggregate: dropped " + std::to_string(dropped) + " held frames on session stop");
}

bool Iwm7000Device::agg_disable(bool send_delba) {
  const bool prev_guard = _agg.in_tick;
  _agg.in_tick = true;
  if (!_agg.enabled) {
    _agg.pending.clear();
    _agg_stats.waiting = 0;
    _agg.in_tick = prev_guard;
    return true;
  }
  uint8_t delba[awdl::kDelbaLength]{};
  bool do_delba = false;
  if (send_delba && _agg.step == AggState::Step::Agreed) {
    awdl::build_delba(delba, _agg.peer.data(), _mon_mac.data(), kAwdlBssid,
                      _agg.tid, true, ++_agg.mgmt_seq);
    do_delba = true;
  }
  /* Stop accepting BA notifications and drain_agg_pending before any command
   * wait re-enters poll_once(). */
  _agg.enabled = false;

  iwm_scd_txq_cfg_cmd cfg{};
  cfg.scd_queue = _aggqid;
  cfg.enable = IWM_SCD_CFG_DISABLE_QUEUE;
  cfg.sta_id = IWM_AGG_STA_ID;
  cfg.tid = _agg.tid;
  const int err = send_cmd(IWM_SCD_QUEUE_CFG, &cfg, sizeof(cfg), false);
  if (err) _log("WARN: aggregate: SCD_QUEUE_CFG(disable) failed (" + std::to_string(err) + ")");

  if (_agg.sta_added) {
    iwm_add_sta_cmd_v7 cmd{};
    cmd.add_modify = 1;
    cmd.sta_id = IWM_AGG_STA_ID;
    cmd.mac_id_n_color = htole32(IWM_FW_CMD_ID_AND_COLOR(0, 0));
    cmd.tid_disable_tx = htole16(0xFFFFu);
    cmd.tfd_queue_msk = 0;
    cmd.modify_mask = IWM_STA_MODIFY_QUEUES | IWM_STA_MODIFY_TID_DISABLE_TX;
    uint32_t st = 0;
    send_cmd_status(IWM_ADD_STA, &cmd, sizeof(cmd), &st);
  }

  _agg.step = AggState::Step::Off;
  _aggq.queued = 0;
  _aggq.tail = _aggq.cur;
  /* Start the next BA agreement 64 sequence numbers later so a quick
   * re-negotiation never reuses frames still held at the peer. */
  _agg.next_seq = static_cast<uint16_t>((_agg.next_seq + 64u) & 0x0FFFu);
  agg_drop_pending();
  _agg.in_tick = prev_guard;
  if (do_delba) inject_mgmt(delba, sizeof(delba));
  return err == 0;
}

void Iwm7000Device::drain_agg_pending() {
  while (_agg.enabled && _agg.step == AggState::Step::Agreed &&
         _aggq.queued < kAggQueueCap && !_agg.pending.empty()) {
    const PendingAgg &p = _agg.pending.front();
    if (p.frame.size() < 24 ||
        !transmit_on(_aggq, IWM_AGG_STA_ID, _agg.tid, p.frame.data(), p.frame.size(),
                     true, p.rate_n_flags, true, _agg.next_seq)) {
      break;
    }
    _agg.next_seq = static_cast<uint16_t>((_agg.next_seq + 1u) & 0x0FFFu);
    _agg_stats.frames++;
    _agg.last_agg_us = now_us();
    _agg.pending.pop_front();
  }
  _agg_stats.waiting = static_cast<uint16_t>(_agg.pending.size());
}

/* Watch ADDBA action frames and bulk data to drive negotiation without any
 * changes to radio_main.cpp: awdld sends raw 802.11 frames through the device. */
void Iwm7000Device::observe_tx_frame(const uint8_t *frame, size_t len, bool expect_ack) {
  if (!frame || len < 24) return;
  const uint64_t now = now_us();

  if (len >= 28 && frame[0] == 0xd0 && frame[24] == 3 &&
      std::memcmp(frame + 10, _mon_mac.data(), 6) == 0) {
    if (frame[25] == 0 && len >= 33) { /* our ADDBA Request */
      const uint16_t params = static_cast<uint16_t>(frame[27] | (frame[28] << 8));
      const uint16_t seqctl = static_cast<uint16_t>(frame[31] | (frame[32] << 8));
      const unsigned tid = (params >> 2) & 15u;
      const unsigned asked = params >> 6;
      if (tid < IWM_MAX_TID_COUNT) {
        std::memcpy(_agg.peer.data(), frame + 4, 6);
        _agg.tid = static_cast<uint8_t>(tid);
        _agg.token = frame[26];
        _agg.ssn = seqctl >> 4;
        _agg.window = static_cast<uint16_t>((!asked || asked > awdl::kBaWindowMax)
                                                ? awdl::kBaWindowMax : asked);
        _agg.step = AggState::Step::Asking;
        _agg.ask_started_us = now;
        _agg.answered = _agg.refused = _agg.delba = false;
        _agg.last_peer_us = now;
      }
      return;
    }
    if (frame[25] == 2) { /* our DELBA */
      _agg.disable_pending = true;
      _agg.send_delba_on_disable = false;
      return;
    }
  }

  if ((frame[0] & 0x0Cu) == 0x08u && (frame[1] & 0x01u) == 0 && len >= 1200 && expect_ack) {
    if (!_agg.have_dest || std::memcmp(frame + 4, _agg.dest.data(), 6) != 0) {
      std::memcpy(_agg.dest.data(), frame + 4, 6);
      _agg.have_dest = true;
      _agg.dest_frames = 0;
      _agg.last_us = 0;
      _agg.last_frames = 0;
      _agg.quiet_checks = 0;
      _agg.bulk = false;
    }
    _agg.dest_frames++;
    _agg.last_peer_us = now;
  } else if (_agg.step == AggState::Step::Agreed && (frame[0] & 0x0Cu) == 0x08u &&
             std::memcmp(frame + 4, _agg.peer.data(), 6) == 0) {
    _agg.last_peer_us = now;
  }
}

void Iwm7000Device::observe_rx_frame(const Iwm7000RxFrame &f) {
  if (!f.data || f.len < 24) return;
  if (_has_phy_info && (le16toh(_last_phy.phy_flags) & IWM_RX_RES_PHY_FLAGS_AGG)) {
    _agg_stats.rx_ampdu_frames++;
  }
  if (f.data[0] != 0xd0 || f.len < 28 || std::memcmp(f.data + 4, _mon_mac.data(), 6) != 0 ||
      f.data[24] != 3) {
    return;
  }
  if (f.data[25] == 1 && f.len >= 33) { /* ADDBA Response to our request */
    awdl::AddbaAnswer ans{};
    if (awdl::parse_addba_answer(f.data, f.len, _mon_mac.data(), &ans) &&
        _agg.step == AggState::Step::Asking && ans.token == _agg.token &&
        ans.tid == _agg.tid && std::memcmp(f.data + 10, _agg.peer.data(), 6) == 0) {
      if (ans.status == 0 && ans.immediate) {
        _agg.peer_window = (ans.window == 0 || ans.window > awdl::kBaWindowMax)
                               ? awdl::kBaWindowMax : ans.window;
        _agg.answered = true;
      } else {
        _agg.refused = true;
      }
    }
  } else if (f.data[25] == 0 && f.len >= 33) { /* peer asks us to receive its A-MPDUs */
    awdl::AddbaRequest req{};
    if (awdl::parse_addba_request(f.data, f.len, _mon_mac.data(), &req) && req.immediate) {
      /* 7000 monitor-mode legacy FH RX has no hardware BA responder; a
       * status-37 answer keeps the peer on single frames instead of stalling
       * on unanswered ADDBA retries. Its A-MPDU MPDUs, if any, still arrive
       * one-by-one and are forwarded unchanged. */
      uint8_t answer[awdl::kAddbaResponseLength]{};
      awdl::build_addba_response(answer, req, _mon_mac.data(), ++_agg.mgmt_seq,
                                 false, awdl::kAddbaDeclined);
      inject_mgmt(answer, sizeof(answer));
      _agg_stats.rx_declined++;
      if (_agg_stats.rx_declined <= 3) {
        _log("aggregate: declined peer RX Block Ack (status 37; no monitor BA responder)");
      }
    }
  } else if (f.data[25] == 2) { /* DELBA */
    bool peer_was_sender = false;
    uint8_t tid = 0;
    if (awdl::parse_delba(f.data, f.len, _mon_mac.data(), &peer_was_sender, &tid) &&
        !peer_was_sender && _agg.step == AggState::Step::Agreed && tid == _agg.tid &&
        std::memcmp(f.data + 10, _agg.peer.data(), 6) == 0) {
      _agg.delba = true;
    }
  }
}

void Iwm7000Device::log_agg_status(uint64_t now_usec) {
  static const char *const kStep[] = {"idle", "asking", "agreed"};
  const auto &s = _agg_stats;
  char b[320];
  std::snprintf(b, sizeof(b),
                "aggregate: %s; queue %u, waiting %u; %llu frames, %llu Block Acks "
                "(largest %u, %llu sent, %llu acked, %llu agg-resps); asks %u, agreed %u, "
                "refused %u, DELBA %u, stalls %u; rx-ampdu %llu, rx-declined %u",
                kStep[static_cast<unsigned>(_agg.step)], _aggq.queued, s.waiting,
                static_cast<unsigned long long>(s.frames),
                static_cast<unsigned long long>(s.notifs),
                static_cast<unsigned>(s.peak_frames),
                static_cast<unsigned long long>(s.txed),
                static_cast<unsigned long long>(s.acked),
                static_cast<unsigned long long>(s.agg_resps),
                s.asks, s.agreements, s.refusals, s.delbas, s.stalls,
                static_cast<unsigned long long>(s.rx_ampdu_frames), s.rx_declined);
  _log(b);
  _last_agg_status_us = now_usec;
}

/* Driven from poll_once() so no firmware command is ever sent from inside an
 * RX slot handler (send_cmd's wait_for calls poll_once recursively). */
void Iwm7000Device::agg_tick(uint64_t now) {
  if (!_agg.available || _agg.in_tick) return;
  _agg.in_tick = true;

  if (_agg.setup_pending) {
    _agg.setup_pending = false;
    if (!_agg.enabled) agg_disable(false);
  }
  if (_agg.disable_pending) {
    _agg.disable_pending = false;
    agg_disable(_agg.send_delba_on_disable);
    _agg.send_delba_on_disable = false;
  }

  awdl::BaTxBulk bulk{};
  bulk.last_us = _agg.last_us;
  bulk.last_frames = _agg.last_frames;
  bulk.quiet_checks = _agg.quiet_checks;
  bulk.bulk = _agg.bulk;
  const bool was_bulk = bulk.bulk;
  bulk.note(now, _agg.dest_frames, _agg.step == AggState::Step::Agreed);
  _agg.last_us = bulk.last_us;
  _agg.last_frames = bulk.last_frames;
  _agg.quiet_checks = bulk.quiet_checks;
  _agg.bulk = bulk.bulk;
  if (was_bulk && !_agg.bulk && _agg.step != AggState::Step::Off) {
    log_agg_status(now);
  }

  switch (_agg.step) {
  case AggState::Step::Off:
    if (_agg.bulk && _agg.have_dest && now >= _agg.retry_us) {
      std::memcpy(_agg.peer.data(), _agg.dest.data(), 6);
      _agg.ssn = _agg.next_seq;
      _agg.token = static_cast<uint8_t>(_agg.token + 1u);
      _agg.window = awdl::kBaWindowMax;
      _agg.asks = 0;
      _agg.ask_started_us = now;
      _agg.last_ask_us = 0;
      _agg.answered = _agg.refused = _agg.delba = false;
      _agg.last_peer_us = now;
      _agg.step = AggState::Step::Asking;
      _agg.retry_us = 0;
      _log("aggregate: bulk send to " + mac_str(_agg.peer.data()) + "; asking for Block Ack");
    }
    break;

  case AggState::Step::Asking:
    if (_agg.answered) {
      _agg.answered = false;
      if (agg_enable(_agg.peer.data(), _agg.ssn, _agg.peer_window, _agg.tid)) {
        _agg.step = AggState::Step::Agreed;
        _agg.agreed_us = now;
        _agg_stats.agreements++;
        _log("aggregate: the peer agreed (window " + std::to_string(_agg.window) +
             "); sending A-MPDUs");
      } else {
        _agg.retry_us = now + 10000000ull;
        agg_disable(false);
        _log("aggregate: firmware refused aggregation; retrying in 10 s");
      }
    } else if (_agg.refused) {
      _agg.refused = false;
      _agg_stats.refusals++;
      agg_disable(false);
      _agg.retry_us = now + awdl::kBaTxFailBackoffUS;
      _log("aggregate: the peer refused Block Ack; falling back to single-frame queue");
    } else if (!_agg.bulk && now - _agg.last_peer_us > 15000000ull) {
      agg_disable(false);
      _log("aggregate: peer idle during ADDBA negotiation");
    } else if (_agg.asks >= awdl::kBaTxAskMax ||
               (_agg.ask_started_us && now - _agg.ask_started_us >= awdl::kBaTxAskTimeoutUS)) {
      agg_disable(false);
      _agg.retry_us = now + awdl::kBaTxFailBackoffUS;
      _log("aggregate: no ADDBA answer after " + std::to_string(_agg.asks) +
           " asks; falling back to single-frame queue");
    } else if (!_agg.last_ask_us || now - _agg.last_ask_us >= awdl::kBaTxAskIntervalUS) {
      uint8_t ask[awdl::kAddbaResponseLength];
      awdl::build_addba_request(ask, _agg.peer.data(), _mon_mac.data(), kAwdlBssid,
                                _agg.token, _agg.tid, _agg.window, _agg.ssn,
                                ++_agg.mgmt_seq, false);
      if (inject_mgmt(ask, sizeof(ask))) {
        _agg.asks++;
        _agg_stats.asks++;
        _agg.last_ask_us = now;
      }
    }
    break;

  case AggState::Step::Agreed:
    if (_agg.delba) {
      _agg.delba = false;
      _agg_stats.delbas++;
      log_agg_status(now);
      agg_disable(false);
      _agg.ssn = _agg.next_seq;
      _agg.token = static_cast<uint8_t>(_agg.token + 1u);
      _agg.asks = 0;
      _agg.ask_started_us = now;
      _agg.last_ask_us = 0;
      _agg.answered = _agg.refused = false;
      _agg.last_peer_us = now;
      _agg.step = AggState::Step::Asking;
      _log("aggregate: the peer ended our Block Ack session; asking again");
      break;
    }
    if (awdl::ba_tx_stalled_as_singles(_agg_stats.frames - _agg.frames_at_agree,
                                       _agg_stats.notifs - _agg.notifs_at_agree,
                                       _tx_resp_count - _agg.singles_at_agree) ||
        (_aggq.queued >= kAggQueueCap && _agg.last_notif_us &&
         now - _agg.last_notif_us > kAggStallTimeoutUS)) {
      _agg.stalls++;
      _agg_stats.stalls++;
      log_agg_status(now);
      agg_disable(true);
      _agg.retry_us = awdl::ba_tx_retry_us(_agg.stalls, now);
      _log("aggregate: no Block Acks; falling back to single frames, next attempt in " +
           std::to_string((_agg.retry_us - now) / 1000000ull) + " s");
      break;
    }
    if (awdl::ba_tx_session_idle(_agg.bulk, _agg.pending.size(), _aggq.queued,
                                 _agg.last_agg_us, _agg.agreed_us, now, kAggIdleEndUS)) {
      log_agg_status(now);
      agg_disable(true);
      _log("aggregate: bulk send ended; Block Ack session closed");
    }
    break;
  }

  if (now >= _last_agg_status_us + kAggStatusIntervalUS) log_agg_status(now);
  _agg.in_tick = false;
}

bool Iwm7000Device::recover(std::string &error) {
  /* TODO: full in-process INIT->REGULAR recovery for 7000 (reuses DMA pool & PHY_DB). */
  error = "7000 in-process recovery not implemented; restart daemon for clean handback";
  return false;
}

void Iwm7000Device::stop() {
  if (_started) {
    if (_agg.enabled) agg_disable(false);
    _log("=== Stopping Intel 3168 cleanly ===");
    stop_device();
    _proxy.set_close_ops({});
    _started = false;
    _log("regproxy close_ops cleared");
  }
  _proxy.close();
}
