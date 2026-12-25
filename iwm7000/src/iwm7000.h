// SPDX-License-Identifier: GPL-2.0-only
// Intel 7000-series (Wireless-AC 3168 / PCI 8086:24FB) user-mode radio engine.
#pragma once

#include <algorithm>
#include <array>
#include <cstdint>
#include <deque>
#include <functional>
#include <string>
#include <vector>

#include "dma.h"
#include "iwm7000_fw.h"
#include "iwm7000reg.h"
#include "proxy.h"

struct Iwm7000RxFrame {
  const uint8_t *data = nullptr;
  size_t len = 0;
  uint8_t channel = 0;
  int8_t rssi_dbm = -100;
  uint32_t rate_n_flags = 0;
  uint64_t tsf = 0;
};

struct Iwm7000Options {
  std::string fw_path;                 /* explicit path; empty -> resolve default */
  std::string fw_sha256;               /* expected SHA-256; empty -> auto by filename */
  uint32_t bt_coex = IWM_BT_COEX_WIFI; /* Wi-Fi first; 2=BT, 1=balanced */
  uint16_t edca_txop_us = 0;
  bool verbose = true;
};

class Iwm7000Device {
public:
  using LogFn = std::function<void(const std::string &)>;
  using RxFn = std::function<void(const Iwm7000RxFrame &)>;

  explicit Iwm7000Device(LogFn log_fn, Iwm7000Options opt = {});
  ~Iwm7000Device();

  Iwm7000Device(const Iwm7000Device &) = delete;
  Iwm7000Device &operator=(const Iwm7000Device &) = delete;

  /* Stage 1-3: RegProxy, DMA rings, INIT ucode + NVM/calibration, REGULAR ucode. */
  bool start(std::string &error);

  /* Stage 4: monitor/listener on channel + width. */
  bool start_monitor(uint8_t channel, unsigned width_mhz, const uint8_t mac[6]);
  bool set_channel(uint8_t channel, unsigned width_mhz);
  bool set_mac_address(const uint8_t mac[6]);
  bool set_country(const std::string &alpha2);

  uint32_t tx_resp_count() const { return _tx_resp_count; }
  uint32_t tx_acked_count() const { return _tx_acked_count; }
  uint32_t tx_failed_count() const { return _tx_failed_count; }
  uint16_t last_tx_status() const { return _last_tx_status; }
  uint32_t last_tx_rate() const { return _last_tx_rate; }
  uint16_t tx_queued() const { return _monq.queued; }
  uint8_t current_channel() const { return _channel; }
  unsigned current_width() const { return _width_mhz; }
  uint8_t valid_tx_ant() const;
  uint8_t valid_rx_ant() const;
  uint16_t rx_closed_rb() const;
  void dump_tx_debug();

  /* Block Ack / A-MPDU counters (also printed by the device as
   * "aggregate: ..." lines every 5 s; see throughput.md). */
  struct AggStats {
    bool agreed = false;
    uint16_t queued = 0, waiting = 0;
    uint64_t frames = 0, notifs = 0, txed = 0, acked = 0, peak_frames = 0, agg_resps = 0;
    uint32_t asks = 0, agreements = 0, refusals = 0, delbas = 0, stalls = 0, rx_declined = 0;
    uint64_t rx_ampdu_frames = 0;
  };
  AggStats agg_stats() const {
    AggStats s = _agg_stats;
    s.agreed = _agg.step == AggState::Step::Agreed;
    s.queued = _aggq.queued;
    s.waiting = static_cast<uint16_t>(_agg.pending.size());
    return s;
  }

  /* Stage 5: poll legacy FH RX ring / interrupts, dispatch 802.11 frames. */
  int poll(const RxFn &on_rx);

  bool transmit_frame(const uint8_t *frame, size_t len, bool expect_ack, uint32_t rate_n_flags = 0);

  /* Clean shutdown with 0 residual DMA before closing RegProxy. */
  void stop();

  bool recover(std::string &error);
  bool healthy() const { return !_fw_error && !_proxy.failed(); }
  const std::array<uint8_t, 6> &hw_mac() const { return _hw_mac; }
  uint32_t hw_rev() const { return _hw_rev_raw; }
  uint32_t hw_rf_id() const { return _hw_rf_id; }
  const Iwm7000FwImage &firmware() const { return _fw; }

private:
  struct TxRing {
    uint8_t qid = 0;
    DmaBuf desc;
    std::array<DmaBuf, IWM_TX_RING_COUNT> cmd_buf{};
    std::array<DmaBuf, IWM_TX_RING_COUNT> tx_payload{};
    uint16_t cur = 0, tail = 0, queued = 0;
  };

  struct PendingAgg {
    std::vector<uint8_t> frame;
    uint32_t rate_n_flags = 0;
  };

  struct AggState {
    enum class Step { Off, Asking, Agreed };
    Step step = Step::Off;
    bool available = false;        /* aggregation TX ring allocated */
    bool sta_added = false;        /* ADD_STA for the peer station issued */
    bool enabled = false;          /* SCD_QUEUE_CFG aggregate=1 active */
    bool setup_pending = false;    /* deferred from poll_once RX callback */
    bool disable_pending = false;  /* deferred from poll_once RX callback */
    bool in_tick = false;          /* guard against send_cmd()->poll_once()->tick */
    bool send_delba_on_disable = false;
    uint8_t token = 0x5a;
    uint8_t tid = 0;
    uint16_t window = 64;
    uint16_t ssn = 0, next_seq = 0;
    std::array<uint8_t, 6> peer{};
    std::array<uint8_t, 6> dest{};
    bool have_dest = false;
    uint32_t dest_frames = 0;
    uint64_t last_us = 0;
    uint32_t last_frames = 0, quiet_checks = 0;
    bool bulk = false;             /* awdl::BaTxBulk rolling state */
    uint64_t last_peer_us = 0, last_agg_us = 0, last_notif_us = 0;
    uint64_t agreed_us = 0, ask_started_us = 0, last_ask_us = 0, retry_us = 0;
    uint64_t frames_at_agree = 0, notifs_at_agree = 0, singles_at_agree = 0;
    unsigned asks = 0, stalls = 0, mgmt_seq = 0;
    uint16_t peer_window = 64;
    bool answered = false, refused = false, delba = false;
    std::deque<PendingAgg> pending;
  };

  struct PhyDbEntry {
    uint16_t type = 0;
    uint16_t chg_id = 0;
    std::vector<uint8_t> data;
  };

  /* MMIO / PRPH / SRAM */
  uint32_t rd(uint32_t off);
  void wr(uint32_t off, uint32_t val);
  void wr8(uint32_t off, uint8_t val);
  void setb(uint32_t off, uint32_t bits);
  void clrb(uint32_t off, uint32_t bits);
  bool poll_bit(uint32_t off, uint32_t bits, uint32_t mask, unsigned timeout_us, const char *what);
  bool wait_for(const char *what, uint32_t watch_reg, const std::function<bool()> &pred,
                unsigned timeout_ms);
  std::string reg_snapshot();

  bool nic_lock();
  void nic_unlock();
  uint32_t read_prph(uint32_t addr);
  void write_prph(uint32_t addr, uint32_t val);
  void write_prph64(uint32_t addr, uint64_t val);
  void set_bits_prph(uint32_t addr, uint32_t bits);
  void clear_bits_prph(uint32_t addr, uint32_t bits);
  void set_bits_mask_prph(uint32_t addr, uint32_t bits, uint32_t mask);
  bool write_mem(uint32_t addr, const uint32_t *vals, unsigned dwords);
  bool read_mem(uint32_t addr, void *out, unsigned dwords);

  /* Hardware lifecycle (7000 APMG) */
  bool set_hw_ready();
  bool prepare_card_hw();
  void sw_reset();
  bool apm_init();
  void apm_stop();
  bool start_hw(std::string &error);
  void stop_device();
  void disable_interrupts();
  void enable_interrupts();
  void enable_fwload_interrupt();
  void arm_close_ops();
  void nic_config();
  bool nic_rx_legacy_init();
  bool nic_tx_init();
  bool nic_init();

  /* DMA rings */
  bool alloc_rings(std::string &error);
  bool alloc_tx_ring(TxRing &ring, uint8_t qid, bool with_payload_bufs);
  void reset_tx_ring(TxRing &ring);
  void reset_rx_ring();
  void update_sched(uint8_t qid, uint16_t cur, uint8_t sta_id, uint16_t len);
  void reset_sched(uint8_t qid, uint16_t idx, uint8_t sta_id);

  /* Firmware loading (7000: no FH_UCODE_LOAD_STATUS, no RELEASE_CPU_RESET) */
  bool load_chunk(uint32_t dst_addr, const uint8_t *data, uint32_t len);
  bool load_sect(uint32_t dst_addr, const uint8_t *data, uint32_t len);
  bool load_sections_7000(const std::vector<Iwm7000FwSect> &sects, std::string &error);
  bool boot_ucode(const std::vector<Iwm7000FwSect> &sects, const char *name, std::string &error);
  bool post_alive();
  bool setup_and_send_paging();

  /* Host commands & RX polling */
  int send_cmd(uint32_t cmd_id, const void *data, size_t len, bool want_resp,
               std::vector<uint8_t> *resp_out = nullptr, bool async = false);
  int send_cmd_status(uint32_t cmd_id, const void *data, size_t len, uint32_t *status_out);
  int poll_once(const RxFn *on_rx);
  void handle_rx_slot(unsigned slot, const RxFn *on_rx);
  void handle_rx_mpdu(const uint8_t *payload, size_t payload_len, const RxFn *on_rx);
  void handle_tx_resp(const uint8_t *pay, size_t pay_len, uint8_t idx, uint8_t qid);
  void handle_ba_notif(const uint8_t *pay, size_t pay_len);

  /* Block Ack / A-MPDU aggregation (TX firmware-native, RX ADDBA decline). */
  bool transmit_on(TxRing &ring, uint8_t sta_id, uint8_t tid, const uint8_t *frame,
                   size_t len, bool expect_ack, uint32_t rate_n_flags,
                   bool agg = false, uint16_t agg_seq = 0);
  bool agg_enable(const uint8_t peer[6], uint16_t ssn, uint16_t window, uint8_t tid);
  bool agg_disable(bool send_delba);
  void agg_drop_pending();
  void drain_agg_pending();
  void observe_tx_frame(const uint8_t *frame, size_t len, bool expect_ack);
  void observe_rx_frame(const Iwm7000RxFrame &f);
  void agg_tick(uint64_t now_us);
  void log_agg_status(uint64_t now_us);
  bool inject_mgmt(const uint8_t *frame, size_t len);

  bool enable_ac_txq(uint8_t qid, uint8_t fifo);
  bool enable_txq(uint8_t sta_id, uint8_t qid, uint8_t fifo, uint16_t ssn, uint8_t tid, uint8_t agg);

  /* NVM, PHY_DB, MVM commands */
  bool read_nvm();
  bool nvm_read_section(uint16_t section, std::vector<uint8_t> &out);
  void store_phy_db(const iwm_calib_res_notif_phy_db *notif, size_t payload_len);
  bool send_phy_db_data();
  bool send_sf_config(uint32_t state);
  bool send_phy_cfg(const Iwm7000FwImage &img, unsigned type_idx);
  bool send_tx_ant_cfg();
  bool send_bt_coex();
  bool send_dqa_enable();
  bool add_aux_sta();
  bool send_phy_ctxt(unsigned phy_id, uint8_t channel, unsigned width_mhz, uint32_t action);
  bool send_mac_ctxt(uint32_t action, const uint8_t mac[6]);
  bool send_binding(uint32_t action);
  bool add_monitor_sta();
  bool send_mcc_update(const char alpha2[2]);
  bool send_mcast_filter_pass_all();
  bool send_mac_power();
  bool send_time_quota();
  bool send_thermal_backoff();
  bool disable_beacon_filter();

  void dump_fw_error();

  LogFn _log;
  Iwm7000Options _opt;
  RegProxy _proxy;
  DmaPool _dma;
  Iwm7000FwImage _fw;

  uint32_t _hw_rev_raw = 0;
  uint32_t _hw_rf_id = 0;
  int _nic_locks = 0;
  bool _started = false;
  bool _fw_error = false;
  bool _rfkill = false;

  std::array<uint8_t, 6> _hw_mac{0x02, 0x95, 0x60, 0x00, 0x00, 0x01};
  uint8_t _nvm_tx_ant = 0;
  uint8_t _nvm_rx_ant = 0;

  uint8_t _cmdqid = IWM_DQA_CMD_QUEUE;
  uint8_t _auxqid = IWM_DQA_AUX_QUEUE;
  uint8_t _monqid = IWM_DQA_INJECT_MONITOR_QUEUE;
  uint8_t _aggqid = IWM_AGG_TX_QUEUE;
  TxRing _cmdq, _auxq, _monq, _aggq;

  DmaBuf _kw_dma;
  DmaBuf _sched_dma;
  DmaBuf _fw_dma;
  DmaBuf _large_cmd_dma;

  /* Legacy FH RX (256 x 32-bit descriptors, 4 KiB RBs) */
  DmaBuf _rx_free;
  DmaBuf _rx_stat;
  std::array<DmaBuf, IWM_RX_QUEUE_SIZE> _rx_bufs{};
  unsigned _rx_cur = 0;
  unsigned _last_rx_doorbell = 8;

  /* Optional FW paging (absent on 3168-29 / 7265D-29) */
  std::vector<DmaBuf> _paging_blocks;
  uint32_t _num_paging_blk = 0;
  uint32_t _num_pages_last_blk = 0;

  uint32_t _sched_base = 0;
  uint32_t _lmac_err_ptr = 0;
  uint32_t _umac_err_ptr = 0;

  bool _fw_chunk_done = false;
  bool _alive_seen = false;
  bool _alive_ok = false;
  bool _init_complete = false;
  bool _calib_complete = false;
  bool _cmd_waiting = false;
  uint8_t _cmd_wait_idx = 0;
  bool _cmd_done = false;
  bool _cmd_failed = false;
  std::vector<uint8_t> _cmd_resp;
  std::vector<PhyDbEntry> _phy_db;

  /* Cached REPLY_RX_PHY_CMD (0xC0) metadata for the following MPDU */
  iwl_rx_phy_info _last_phy{};
  bool _has_phy_info = false;

  uint8_t _channel = 149;
  unsigned _width_mhz = 80;
  std::array<uint8_t, 6> _mon_mac{};
  std::string _country;
  uint32_t _tx_resp_count = 0;
  uint32_t _tx_acked_count = 0;
  uint32_t _tx_failed_count = 0;
  uint16_t _last_tx_status = 0;
  uint32_t _last_tx_rate = 0;
  unsigned _other_notif_logged = 0;
  unsigned _tx_status_bt_postpone = 0;
  unsigned _tx_status_life_expire = 0;
  unsigned _last_doorbell_written = 8;

  AggState _agg;
  AggStats _agg_stats;
  uint64_t _last_agg_status_us = 0;
};
