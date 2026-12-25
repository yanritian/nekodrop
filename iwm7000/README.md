# iwm7000 — Intel Wireless-AC 3168 (7000 系) 实验性 On-Demand Radio

PCI `8086:24FB`（`SUBSYS_21108086&REV_10`），Windows 10 19045，UMDF `winawdl_regproxy` + 用户态 C++20，
NPP-Radio v1 管道 `\\.\pipe\winawdl-radio`（`radiocommon/include/radio_link.h`，`RADIO_LINK_VERSION=3`）。
仅 On-Demand（`concurrentWifi: false`）；不安装内核驱动、不启用 Test Signing、Secure Boot 保持开启。

## 固件

默认 `iwlwifi-3168-29.ucode`（3168 原生 1x1，`PHY_SKU=0x00110018`，SHA-256
`3afae7bf4bb5fbb83a895ec7ad097b9fd20b7d8794f405c2823cbea5284e65c3`）；
`--fw-7265d` 切到 `iwlwifi-7265D-29.ucode`（2x2，`PHY_SKU=0x00330018`，SHA-256
`c52bcaa0595f64d5fb32b7db3dd4b832ea7bf78f1037bcafc19d9c0f5c5c617e`）作对照。
两者由 `scripts/fetch-deps.ps1 -Iwm7000Only` 固定到 `third_party/linux-firmware-iwm7000/`，
加载时逐字节校验 SHA-256（自定义 `--fw` 路径或 `--no-fw-sha` 会跳过固定校验并旁路日志）。
配置点：resolve_firmware_path() in `src/iwm7000_radio_main.cpp`，或 `--fw-dir` / `--fw`。

## 与 9000 系 `iwmradio/` 的主要差异

| 项 | 7000 系（本后端） |
|---|---|
| 固件加载 | 单 CPU 直接按 section 分块走 `FH_SRVC_CHNL(9)`，**无** `FH_UCODE_LOAD_STATUS`、`RELEASE_CPU_RESET`；末尾 `CSR_RESET=0` |
| FW paging | 3168-29 / 7265D-29 无 TLV32，跳过 `FW_PAGING_BLOCK_CMD`（仍保留条件代码） |
| 上电 | APMG `CLK_EN` / `PCIDEV_STT L1_ACT_DIS` / `RTC_INT_STT`、`APMG_PS_CTRL VMAIN`，停机 `APMG_CLK_DIS` |
| RX | **legacy FH RX**：256 × 32-bit `(pa>>8)` 描述符、8 对齐 `FH_RSCSR_CHNL0_WPTR` 门铃、4 KiB RB |
| RX 元数据 | `REPLY_RX_PHY_CMD(0xC0)` `iwl_rx_phy_info` 缓存 + `REPLY_RX_MPDU_CMD(0xC1)` `iwm_rx_mpdu_res_start` + 尾部 4 B `rx_pkt_status` |
| 命令结构 | `ADD_STA v7`(44 B，无 `station_type`)、`PHY_CONTEXT_CMD v1`(36 B)、`BINDING_CONTEXT_CMD v1`(24 B)、`TIME_QUOTA v1`(48 B)、NVM HW=0/SW=1/REG_SDP=8 |
| 天线 | 1x1（禁止 2SS MIMO 速率）；`TX_CMD` offset 36/54 为保留字段 |
| SCD | 保留 `ssn++` 的 7000 SCD 写指针规避；`SCD_QUEUE_CFG` 必须先于引用该队列的 `ADD_STA` |
| TX A-MPDU | DQA 聚合队列 `10`（TID 0）、peer station `3`、`ADD_STA v7` 设置 64 KiB / 8 us 密度、`REPLY_BA_NOTIF(0xC5)` 回收 TFD |

依据：Linux `iwlwifi v5.15`（`cfg/7000.c`、`pcie/trans.c`、`mvm/fw.c`、`fw/api/*`）、
OpenBSD `if_iwm.c` / `if_iwmreg.h` / `if_iwmvar.h`、ForbiddenItlwm `96ff71e0`。
上游 opcode 以 Linux/OpenBSD 为准：`MAC_CONTEXT_CMD=0x28`、`BINDING_CONTEXT_CMD=0x2B`、`SCD_QUEUE_CFG=0x1D`。

## 离线构建（产物仅放 D 盘）

```powershell
$env:VSINSTALLDIR = 'D:\VSBuildTools'
. .\scripts\toolchain.ps1
$t = Initialize-Toolchain
& $t.CMake -S .\iwm7000 -B D:\tmp\iwm7000-build -G Ninja `
  "-DCMAKE_MAKE_PROGRAM=$($t.Ninja)" "-DCMAKE_CXX_COMPILER=$($t.Cl)" `
  -DCMAKE_BUILD_TYPE=Release -DCMAKE_MSVC_RUNTIME_LIBRARY=MultiThreaded
& $t.CMake --build D:\tmp\iwm7000-build
& D:\tmp\iwm7000-build\iwm7000_selftest.exe --fw-dir D:\tmp\iwm7000-research\fw
```

产物：`nekodrop-radio-iwm7000.exe`、`iwm7000_probe.exe`、`iwm7000_selftest.exe`。

## 运行与日志

```
nekodrop-radio-iwm7000.exe 44 --width 80 --country US --fw-dir <dir>
```

所有阶段日志带 `radio: ` 前缀：`STAGE 1`（RegProxy/HW_REV/APMG）、`STAGE 2`（DMA 环/close_ops）、
`STAGE 3A`（INIT uCode/NVM/PHY_DB）、`STAGE 3B`（REGULAR uCode/MVM）、`STAGE 4`（monitor/listener）。
每个超时轮询都会打印等待对象、最后读取的寄存器以及 `CSR_INT / CSR_INT_MASK / FH_INT / HW_IF_CFG / GP_CNTRL / CSR_RESET`。
启动失败输出 `radio: bring-up failed: <why>`；成功后输出 `radio: ready on channel N, waiting for a client`。

真机定位重点：
1. `FW ALIVE OK (INIT)` / `FW ALIVE OK (REGULAR)` 与 `INIT_COMPLETE received! Collected N PHY_DB sections`；
   若 INIT 校准超时或 PHY_DB 为 0，用 `--fw-7265d` 对照。
2. `Ch 6 (20 MHz, 3s): total_rx=...` 与 `stats ... closed_rb=...`；
   若 `closed_rb_num` 增长但 `total_rx=0`，检查 legacy 32-bit 描述符与 8 对齐门铃；
   若 `closed_rb_num` 恒 0，检查 `APMG_CLK_EN_REG` / `CSR_INT`。
3. `[rx-phy] ch=... energy=0x...` 与 `[rx-notif] code=0xc0`：确认 `iwl_rx_phy_info` 偏移与 FCS 剥离。

## TX Block Ack / A-MPDU 聚合（固件原生，实验性）

依据 Linux `iwlwifi` / ForbiddenItlwm `hal_iwm`（7000 DQA）：

1. 观察 awdld 发来的单播数据帧，用 `awdl::BaTxBulk` 检测 bulk 发送（≥1200 B 帧、6 帧 / 100 ms）；
2. 以 AWDL BSSID `00:25:00:ff:94:73`、TID 0、窗口 64 发 `ADDBA_REQ`（action 帧经监控 TFD 环 `qid=2`）；
3. 收到 `ADDBA_RESP`（status 0、token/TID/peer 匹配）后：先 `SCD_QUEUE_CFG(qid=10, aggregate=1, ssn, window=64, sta=3, tid=0)`，再 `ADD_STA v7`（`station_flags` 含 `MAX_AGG_SIZE_64K`、`AGG_MPDU_DENS_8US`、`FAT_EN_80MHZ`、`MIMO_EN_SISO`；`tid_disable_tx=0xFFFE`）；
4. 后续给该 peer 的 plain Data 帧转换成 QoS Data TID 0，802.11 序号与 TFD 环下标对齐（`ssn & 0xff` 起递增），写入 `qid=10`；固件自行拼 A-MPDU、发 BlockAckReq 并回 `REPLY_BA_NOTIF(0xC5)`；
5. `handle_ba_notif()` 按 `scd_ssn` 回收 TFD 与 `bc_tbl`，并释放待发队列；无 BA/DELBA/空闲/换信道时关闭队列、必要时发 DELBA，回退到原来的单帧路径。环内存不足或固件拒绝时同样静默回退到单帧。

每 5 秒或会话起止输出 `radio: aggregate: ...` 统计行（`frames`、`Block Acks`、`largest`、`asks/agreed/refused/DELBA/stalls`），字段含义见 `.agents/skills/add-wifi-card/references/throughput.md`。`highThroughput` 保持 `false`，待真机确认后再决定是否开启。

RX 侧：7000 legacy FH RX 本来就逐 MPDU 交付（每帧带 FCS），A-MPDU 不会当成一个大帧解析；`phy_flags & IWM_RX_RES_PHY_FLAGS_AGG` 计入 `rx-ampdu`。对端发来的 `ADDBA_REQ` 以 status 37 拒绝（monitor 模式无硬件 BA responder），避免对端反复重发卡住。

## TODO / 未实现（不虚报能力）

- 接收侧硬件 Block Ack responder / `ADD_STA add_immediate_ba_tid` 卸载（对端 ADDBA 当前以 status 37 拒绝）；A-MSDU 收发未实现。
- Concurrent Wi-Fi：`capabilities.concurrentWifi = false`，无 `WifiStation` 集成。
- 进程内 `recover()`：7000 需完整重跑 INIT→REGULAR，当前返回明确错误，由服务重启守护进程以完成干净交还。
- 温度阈值表（`capa bit75`）与 `iwm_config_ltr` 可选命令未实现；`CT_KILL_BY_FW` 此固件为 0。
