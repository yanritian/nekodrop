# AC 3168 / iwm7000radio 真机验收与止损清单

- 目标卡：Intel Dual Band Wireless-AC 3168，`PCI\VEN_8086&DEV_24FB&SUBSYS_21108086&REV_10`
- 测试机：HASEE P65xHP，Windows 10 家庭中文版 22H2（build 19045），Realtek 有线网卡可作回退
- 共享契约：实验性 On-Demand 后端 `iwm7000radio/`，id `nekodrop-iwm7000radio`，exe `nekodrop-radio-iwm7000.exe`；事件沿用 `radiocommon/include/radio_link.h` 与 `radio: ` 文本契约（`ready on channel N, waiting for a client`、`bring-up failed: <why>`、`event: ...`、`rx: ...`）
- 配套脚本：`scripts/test-iwm7000.ps1`（只读/低风险验证与脱敏清单）
- 依据：`.agents/skills/add-wifi-card/SKILL.md`（Stage 1–6）、`references/radio-bringup.md`、`references/field-testing.md`、`docs/SUPPORT.md`、`docs/TESTING.md`、`installer/report.ps1`、`installer/restore.ps1`

> 本清单只规定真机验收与止损；安装驱动、接管无线网卡、启动 radio、执行一键恢复均由卡主/主 agent 人工执行。测试方不得在诊断终端里装驱动或改系统状态。

## 0. 开测前底线（必须全部打勾）

- [ ] 已在 **Windows 原生 Intel 驱动**下运行 `powershell -NoProfile -ExecutionPolicy Bypass -File .\installer\report.ps1 -NoOpen` 留存基线报告（`nekodrop-report-*.md` + `nekodrop-logs-*.txt`）；目视复核隐私后再外发。
- [ ] 已通过「系统保护 → 创建还原点」建立当前系统还原点（或可用时执行 `Checkpoint-Computer`），并由人向 `scripts/test-iwm7000.ps1` 传入 `-AcknowledgeRestorePoint` 作人工确认。
- [ ] 已知恢复入口：开始菜单「nekodrop - restore Windows Wi-Fi」或 `installer\restore.cmd`（管理员自提权）；恢复日志 `%ProgramData%\nekodrop\restore.log`。
- [ ] Realtek 有线网卡为 Up 且有 IPv4 默认路由；测试期间保持可用，不用 Wi-Fi 作为唯一联网路径。
- [ ] 固定一个测试构建与提交 hash；**每轮只改一处**，记录「本轮期望日志变化」（field-testing.md）。
- [ ] 有可用于双向 AirDrop 的 iPhone，AirDrop 设为「所有人（10 分钟）」、解锁并保持面板打开；PC 蓝牙已开启。

## 1. Stage 1 — 识别硬件（Identify the hardware）

目标：拿到不可含糊的完整硬件 ID、板卡/系统信息与目标模式。

| 项 | 验收命令 / 方法 | 通过标准 |
|---|---|---|
| 完整硬件 ID | `.\dev.ps1 doctor`；`.\dev.ps1 card`；设备管理器 → 网卡属性 → 详细信息 → 硬件 ID | 完整记录 `PCI\VEN_8086&DEV_24FB&SUBSYS_21108086&REV_10`；保留 SUBSYS/REV，不公开实例路径尾部的序列号 |
| 系统版本 | `installer\report.ps1 -NoOpen` 或 `-Stage preflight` | Windows 10 家庭中文版 19045（记录 UBR）、64 位、UEFI/Legacy |
| 原厂驱动 | `Get-PnpDeviceProperty`（服务/INF/版本/提供方）、设备管理器问题码 | 原生 Intel 驱动运行正常、问题码 0；驱动存储内有 24FB 的 Net INF（如内置 `netwtw04.inf`）可交还 |
| 目标模式 | 共享契约 | **仅 On-Demand**；Windows 平时持有 Wi-Fi，AirDrop 时才临时接管 |
| 周边链路 | `-Stage preflight` | 蓝牙 OK（BLE beacon 可发）、有线回退 Up、IPv6 未禁用、WlanSvc Running |

出口检查：`scripts/test-iwm7000.ps1 -Stage preflight` 无 `[FAIL]`；硬件 ID 与约定逐段一致。

## 2. Stage 2 — 决定复用或移植（Decide reuse or port）

目标：以证据证明 7000 系列与现有后端的关系，而不是凭「同厂商/同型号/同 DEV」推断固件兼容。

- [ ] 对照 `iwxradio/src/cards.h`、上游 `iwlwifi` / OpenBSD `iwx` 的 7000 系列（3168 = 7265/7000 代）文档，记录总线与寄存器布局、固件 API/通知组、MAC/RF 与板卡 NVM/校准数据要求。
- [ ] 记录最近后端与差异：为何 `iwxradio`（AX200/AX210 世代）不能直接加 ID 驱动 24FB；新建 `iwm7000radio/` 的边界、能力位（`kCapabilities`）与仅 On-Demand 的约束。
- [ ] 固件与依赖固定到上游精确 commit + 每文件 SHA-256（`scripts/fetch-deps.ps1`），许可证与来源归属记录齐全；固件二进制不进 Git。
- [ ] 离线检查通过：`.\dev.ps1 check`、`.\dev.ps1 test`、云端 `gh workflow run verify.yml --ref <branch>`；Rust/C# 启动计划 parity 无回归。

出口检查：书面列出「证据 / 剩余未知 / 最近示例 / 下一步离线检查」，且明确 candidate 不等于可用 profile。

## 3. Stage 3 — On-Demand bring-up（关键验收）

目标：`radio: ready on channel N, waiting for a client` → iPhone 双向 AirDrop → Windows Wi-Fi 交还。

使用 `scripts/test-iwm7000.ps1` 分阶段采集与解析（先人工确认还原点并加 `-AcknowledgeRestorePoint`）：

| 子阶段 | 人工动作 | 日志阳性标记 | 通过标准 |
|---|---|---|---|
| 3.1 bus/BAR | 在原生驱动状态下由主 agent 触发一次测试启动 | `taking the card from …`、`radio: card 0x…`、`checkpoint 1 (bus)`、BAR/MMIO 映射、MSIs 分配 | 无 `taking the card failed` / `binding … failed`；设备管理器问题码 0（特别排除 Code 12） |
| 3.2 firmware alive | 等待固件加载 | `firmware alive` / `ALIVE notification` / `checkpoint 2|3`；`DMA: N pages in use` | 无 `bring-up failed:` / `no ALIVE notification` / `out of DMA memory` / `SecBoot` / `UMAC|LMAC error` |
| 3.3 ready on channel N | 等待 radio 就绪 | 精确文本 `radio: ready on channel <N>, waiting for a client` | 记录通道 N（常见 149/44）、主动/被动状态与 `regulatory: firmware notice`；这是进入后续阶段的硬门槛 |
| 3.4 AWDL 发现 | iPhone 解锁、AirDrop「所有人（10 分钟）」 | `discovery: first AWDL action frame`、`discovery: first AWDL MIF`、`event: peer-channel N`；engine.log `"event":"peer"` | PC 与 iPhone 互相可见，记录从 ready 到互相可见的秒数 |
| 3.5 iPhone 双向 AirDrop | PC→iPhone 发送同一测试文件；iPhone→PC 回传同一文件 | engine.log `"event":"ask"` / `"event":"progress"` / `"event":"done"` / `"state":"sent"`；service.log `rx: … addressed to us`、`tx: N submitted, N done` | **两个方向均成功**；仅本地解码不算空口 TX 证据（field-testing.md） |
| 3.6 Windows Wi-Fi 交还 | 停止 AirDrop，等待 On-Demand 交还 | `giving the card back`、`event: wifi connected` | 3168 回到 Intel 原生服务（非 `WUDFRd`/`nekodrop-wlan`）、设备状态 OK、Windows Wi-Fi 列表/连接恢复、有线回退仍正常 |

出口检查：3.1–3.6 全部 ok，且 `-Stage all` 生成脱敏清单；附 `installer\report.ps1` 的当次报告提交 issue/PR，标记 experimental（On-Demand only）。

> 遇到 FAIL：只处理**第一处失败**对应的下一项排查与日志关键词，不自动反复重试、不强制接管网卡；按 `scripts/test-iwm7000.ps1` 输出执行，补一条带寄存器/命令编号的 checkpoint 日志后再开下一轮。

## 4. Stage 4 — 吞吐（Throughput）

目标：在 7000 代芯片实际支持的范围内测 Block Ack / A-MPDU（双向），不虚构能力。

- [ ] 按 `docs/TESTING.md`：固定约 95 MiB 测试文件、同一条件 2–3 次，记录 `total`、`payload`、`asking→sending`（人工确认耗时）与 `sending→sent`（真实传输时长）、 MiB/s 与 Mbit/s。
- [ ] 从 service.log 读 `aggregate:` 快照（sent/acked、largest、rate code、gate holds）与 `tx:` 计数器；区分空口受限与供给受限。
- [ ] 若 3168/7000 固件不支持双向 A-MPDU 或 BA，明确记为「不支持/未实现」，不要把「未出现聚合行」写成通过。
- [ ] On-Demand 模式下确认没有 Wi-Fi station 干扰；记录 iPhone 型号（不写设备名）、距离与是否保持解锁。

出口检查：给出可复现环境下的双向速率表与计数器摘录，注明未支持项。

## 5. Stage 5 — Concurrent 模式（本卡不适用 / 延后）

- 3168 的目标契约是 **On-Demand only**，不启用 `SupportsConcurrentWifi`。
- [ ] 仅在将来出现明确支持 station 的新后端时才执行：复用 `WifiStation` / `StaDevice`，验证 2.4/5 GHz 支持范围、AirDrop 与 Wi-Fi 共信道/跨信道回退、扫描与切换。
- [ ] 若另加 USB/PCI 网卡做 Concurrent 对照，按对应卡的 Stage 5 清单单独验收，不把结果外推到 24FB。

出口检查：本卡标记「N/A（On-Demand only）」，并在兼容表中写明未验证 Concurrent。

## 6. Stage 6 — 生命周期加固（Lifecycle hardening）

目标：睡眠、扫描、停止、交还与恢复后卡仍可用。

- [ ] On-Demand 完整循环 3 次：接管 → ready → 一次 AirDrop → 停止 → 交还；每次检查驱动服务、问题码、Windows Wi-Fi 连接。
- [ ] 睡眠/唤醒：nekodrop 运行状态下让机器睡眠并唤醒，再跑一次完整循环；对照 `Get-WinEvent` Kernel-Power 42/107/506/507 时间（见 `installer/report.ps1` 的「Sleep / wake」）。
- [ ] 扫描/停止中：确认中途停止不会把卡卡死；DMA 关闭完成后再重启设备（radio-bringup.md「Stop cleanly」）。
- [ ] 一键恢复演练：人工执行 `installer\restore.cmd`，核对 `%ProgramData%\nekodrop\restore.log` 与 `Get-PnpDevice` 状态；确认恢复后 Windows Wi-Fi 正常、有线回退正常。
- [ ] 生成最终 `installer\report.ps1 -NoOpen` 报告与 `scripts/test-iwm7000.ps1 -Stage all` 脱敏清单，目视复核隐私后提交。

出口检查：3 次循环 + 睡眠唤醒 + 一键恢复全部通过，且无 Code 10/12/31 残留。

## 止损条件（强制）

1. **时间止损**：2–3 天（建议连续 2 天无新证据、上限 3 天）到不了 `firmware alive` 或 `ready on channel N`，立即停止 3168 适配；保留脱敏日志、第一处失败行与已排除假设提交上游 issue/PR，不再继续猜 BAR/DMA 或反复重试。
2. **阶段止损**：`firmware alive` 未 ok 不碰 AirDrop；`ready on channel N` 未出现不碰交还；每次只处理第一处失败。
3. **安全止损**：出现无法由 `installer\restore.cmd` 恢复的 Wi-Fi 失效、设备管理器 Code 12/10/31 且重启仍不恢复、或系统还原点未确认时，立即停止所有真机驱动阶段，先执行一键恢复并附 `restore.log`。
4. **行为止损**：不自动重试、不强制接管、不安装/替换驱动、不修改现有安装/恢复/诊断脚本、测试终端不启动 radio。
5. **资源止损**：每轮只改一处；一次测试窗口不超过必要时长，始终保留 Realtek 有线回退与系统还原点。

## Windows 10 19045 特别关注检查点（只读观察，不自行改系统）

| 检查点 | 为什么重要 | 只读观察方法 / 日志标记 | 处理方向（由主 agent 决定） |
|---|---|---|---|
| **MSIs / MSISupported** | 绑定 INF 应保留 `MSISupported`；缺失时 Windows 分配 INTx，部分 HASEE 板卡不向 Wi-Fi 插槽路由该中断 → Code 12 / 总线挂死 | `-Stage preflight` 解码 `%windir%\INF\*.inf`（含 UTF-16LE 内置 `netwtw04.inf`）核对 `DEV_24FB` + `MSISupported`；查 `setupapi.dev.log` 的 MSI / Interrupt；日志 `checkpoint 1 (bus)`、`MSI` | 在代理绑定 INF 保持 `MSISupported`；若仍 Code 12，重启并核对中断路由，不可反复强装 |
| **ASPM / L1 substates / CLKREQ** | PCIe 链路省电状态下总线访问可能挂死 | `powercfg /query SCHEME_CURRENT SUB_PCIEXPRESS ASPM`；`HKLM:\SYSTEM\CurrentControlSet\Enum\PCI\<实例>\Device Parameters` 中 ASPM/L1/CLKREQ 项；日志停在 `checkpoint 1 (bus)` 或 BAR 读超时 | 参考 `rtw89` 端口：radio 持有设备期间关闭 ASPM、L1 substates、CLKREQ；先加寄存器级 checkpoint 再改 |
| **DMA 低内存 / SeLockMemoryPrivilege** | Win10 19045 下 4 GiB 以下可锁定页池易碎片化，固件与 ring 分配失败 | `-Stage preflight` 报告物理内存；日志 `DMA: \d+ pages in use`、`out of DMA memory for …`、`DMA memory below 4 GiB: only`、`SeLockMemoryPrivilege`、`could not lock` | 4 GiB 以下分批自适应分配、退避重试、缩小 ring，并打印实际页数；不要用「加内存」掩盖分配缺陷 |
| **UMDF / 驱动存储** | 通用 regproxy 在 Win10 需 UMDF 2.31；`pnputil /enum-drivers /format xml` 在 19045 不可用 | `installer/report.ps1`、`installer/restore.ps1` 直接读 `%windir%\INF\oem*.inf`；`Get-PnpDeviceProperty` 查 `DEVPKEY_Device_Service` / `ProblemStatus` | 保持恢复脚本的 INF 文本读取路径；确保 24FB 的原生 Net INF 可被交还（代理绑定时 restore 按绑定特征仍可识别） |
| **7000 代固件语义** | 与 AX210 (iwxradio) 的 INIT_COMPLETE 通知组、nic_config、PNVM、FCS 处理不同 | `firmware alive`、`INIT_COMPLETE`、UMAC/LMAC error、`bring-up failed:` 与带编号 checkpoint | 按上游 7000 代源码核对通知组与命令版本，不照抄 AX210 假设 |
| **蓝牙 / IPv6 / 防火墙** | BLE beacon 唤醒 iPhone；AirDrop 走 awdl0 IPv6 与 TCP 8771–8779 等端口 | `Get-PnpDevice -Class Bluetooth`；`DisabledComponents`；engine.log `beacon: false` / `WinError 10013`；`netsh interface ipv6 show excludedportrange protocol=tcp` | 开启蓝牙与 IPv6；核对防火墙 Block 规则与端口排除（report.ps1 有对应告警） |

## `scripts/test-iwm7000.ps1` 用法

脚本默认**只读**：不安装驱动、不接管网卡、不启停服务、不启动 radio、不调用 `restore.ps1`；输出默认写到 `D:\tmp\iwm7000-verify`（拒绝 C 盘输出），可加 `-NoWrite` 只在终端显示。

```powershell
# 1. 只读前置检查（默认，无需人工确认开关）
powershell -NoProfile -ExecutionPolicy Bypass -File .\scripts\test-iwm7000.ps1 -Stage preflight

# 2. 人工确认已建立系统还原点、且已知 installer\restore.cmd 后，分阶段执行
powershell -NoProfile -ExecutionPolicy Bypass -File .\scripts\test-iwm7000.ps1 -Stage bringup -AcknowledgeRestorePoint
powershell -NoProfile -ExecutionPolicy Bypass -File .\scripts\test-iwm7000.ps1 -Stage airdrop  -AcknowledgeRestorePoint
powershell -NoProfile -ExecutionPolicy Bypass -File .\scripts\test-iwm7000.ps1 -Stage handback -AcknowledgeRestorePoint

# 3. 一次跑完前置 + 分阶段解析 + 交还现场状态 + 脱敏清单
powershell -NoProfile -ExecutionPolicy Bypass -File .\scripts\test-iwm7000.ps1 -Stage all -AcknowledgeRestorePoint

# 4. 离线解析任意日志（无需硬件、无真机门槛，也不会触发还原点确认；可用于分析 issue 附件）
powershell -NoProfile -ExecutionPolicy Bypass -File .\scripts\test-iwm7000.ps1 -Stage parse -LogFile D:\tmp\service.log -NoOpen
```

- 未传 `-AcknowledgeRestorePoint` 时，`bringup` / `airdrop` / `handback` / `all` 在前置检查后以退出码 2 停止，明确提示先人工建立系统还原点；硬件 24FB 未在位时以退出码 3 停止。
- 日志窗口默认取 `service.log(.1)` 中最后一次接管/radio 启动到末尾，并按起始时间过滤 `engine.log(.old)`；可用 `-Since 'yyyy-MM-dd HH:mm:ss'` 手工限定起点。
- 失败时输出「第一处失败阶段 + 对应日志行 + 检索关键词 + 下一步排查项」，不自动重试；前序阶段未 ok 时不评估后续阶段。
- 输出两个脱敏文件：`iwm7000-checklist-<时间>.md`（可贴 issue 的环境/阶段表/下一步/隐私复核清单）与 `iwm7000-issue-log-<时间>.txt`（脱敏日志摘录）。脱敏覆盖 SSID、MAC、私网 IPv4/IPv6、电脑/用户/设备名、PCI/USB 实例序列号、BIOS/磁盘序列号、ProductID 与 Apple 认证头；**发布前仍需人工目视复核**文件名与截图等残留隐私。

## 提交上游 issue / PR 的最小材料包

1. `installer\report.ps1 -NoOpen` 的 `.md` 与 `.txt`；
2. `scripts\test-iwm7000.ps1` 的 `iwm7000-checklist-*.md` 与 `iwm7000-issue-log-*.txt`；
3. 精确 commit/hash、每轮唯一的改动与期望日志变化、双向传输结果与速率、交还与恢复结果；
4. 明确标注未到达的阶段、2–3 天止损结论与仍缺的证据（寄存器/命令编号 checkpoint 等）。
