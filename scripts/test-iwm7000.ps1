# SPDX-License-Identifier: GPL-2.0-only
<#
.SYNOPSIS
  Intel Dual Band Wireless-AC 3168 (PCI\VEN_8086&DEV_24FB&SUBSYS_21108086&REV_10)
  iwm7000radio 真机只读验证与日志分阶段解析。

.DESCRIPTION
  只读/低风险：不安装驱动、不接管网卡、不启停服务、不启动 radio、不调用 restore.ps1。
  只读 Get-PnpDevice / Get-NetAdapter / powercfg / netsh show / 日志文件；
  输出写到 D 盘（默认 D:\tmp\iwm7000-verify），不写 C 盘，不改仓库文件。

  阶段：
    preflight  默认。硬件 ID、Windows build、蓝牙/有线回退、系统还原点人工确认、
               Win10 19045 的 MSI / ASPM / DMA 低内存只读检查。
    bringup    解析 bus/BAR -> firmware alive -> ready on channel N，失败即止损。
    airdrop    增加 AWDL 发现与 iPhone 双向 AirDrop（需人工确认双向结果）。
    handback   增加 On-Demand 交还 Windows Wi-Fi 的只读状态检查与日志解析。
    parse      仅解析日志（支持 -LogFile，离线可用，无真机门槛）。
    all        依次执行 preflight + bringup + airdrop + handback + 脱敏清单。

  进入真机驱动相关阶段（bringup/airdrop/handback/all）必须先由人确认已建立系统还原点
  并传入 -AcknowledgeRestorePoint；否则脚本拒绝继续并退出码 2。

.EXAMPLE
  powershell -NoProfile -ExecutionPolicy Bypass -File .\scripts\test-iwm7000.ps1 -Stage preflight
  powershell -NoProfile -ExecutionPolicy Bypass -File .\scripts\test-iwm7000.ps1 -Stage all -AcknowledgeRestorePoint
  powershell -NoProfile -ExecutionPolicy Bypass -File .\scripts\test-iwm7000.ps1 -Stage parse -LogFile D:\tmp\service.log
#>
[CmdletBinding()]
param(
  [ValidateSet('preflight', 'bringup', 'airdrop', 'handback', 'parse', 'all')]
  [string]$Stage = 'preflight',
  [string[]]$LogFile = @(),
  [string]$OutDir = 'D:\tmp\iwm7000-verify',
  [string]$Since = '',
  [switch]$AcknowledgeRestorePoint,
  [switch]$NoWrite,
  [switch]$NoOpen
)
$ErrorActionPreference = 'Continue'
Set-StrictMode -Off

# ------------------------------------------------------------------ constants
$ExpectedVendorId   = '8086'
$ExpectedDeviceId   = '24FB'
$ExpectedHardwareId = 'PCI\VEN_8086&DEV_24FB&SUBSYS_21108086&REV_10'
$ExpectedBuild      = '19045'
$StateDir           = Join-Path $env:ProgramData 'nekodrop'
$EngineDir          = Join-Path $env:LOCALAPPDATA 'nekodrop'
$ServiceLogs        = @((Join-Path $StateDir 'service.log.1'), (Join-Path $StateDir 'service.log'))
$EngineLogs         = @((Join-Path $EngineDir 'engine.log.old'), (Join-Path $EngineDir 'engine.log'))

# The five bring-up stages of add-wifi-card Stage 3, in order.
# The radio contract is radiocommon/include/radio_link.h + the `radio: ` text in
# .agents/skills/add-wifi-card/references/radio-bringup.md; iwm7000radio may
# prefix lines with "iwm7000radio:" / "iwm7000:" / "radio:", so patterns allow both.
$PipelineStages = @(
  [pscustomobject]@{
    Id       = 'bus'
    Name     = 'bus/BAR（驱动接管、PCI BAR 映射、MSI）'
    Ok       = '(?i)(checkpoint 1 \(bus\)|taking the card from|radio: card 0x|regproxy opened|iwm7000\w*:.*(?:BAR|MMIO|PCI|bus)\s*(?:ok|ready|mapped)|MSI(?:-X)?\s*(?:enabled|assigned|ok))'
    Fail     = '(?i)(taking the card failed|binding .* failed|register proxy (?:did not start|not openable)|checkpoint 1 \(bus\).*(?:fail|error|timeout)|(?:BAR|MMIO|PCI|bus|MSI).*(?:failed|error|not rout|timed out)|no MSI|code 12|中断.*失败)'
    Guidance = @(
      '确认 24FB 已由 Windows 原生 Intel 驱动接管后再测；本脚本不装驱动、不接管网卡。',
      'Win10 19045 查 MSISupported：INF 未声明 MSISupported 时 Windows 走 INTx，部分 HASEE 主板不给无线插槽路由中断（Code 12 / 总线挂死）；查 %windir%\INF\setupapi.dev.log 中的 MSI / Interrupt / 0xC000000D。',
      '若停在 checkpoint 1 (bus) 且无 BAR 行：先查设备管理器问题码（10/12/31/37/52）与 DEVPKEY_Device_ProblemStatus，再查 ASPM/L1 substates/CLKREQ（radio-bringup.md「Bus, power and lifecycle」）。',
      '区分「驱动未绑定」与「BAR 映射失败」：查日志行 radio: card 0x / regproxy opened / taking the card failed。'
    )
    LogHint  = 'checkpoint 1 \(bus\)|BAR|MMIO|MSI|taking the card|regproxy'
  },
  [pscustomobject]@{
    Id       = 'fw'
    Name     = 'firmware alive（固件加载与 ALIVE 通知）'
    Ok       = '(?i)(firmware alive|(?<!no )ALIVE notification|checkpoint [23]|iwm7000\w*:.*(?:firmware|ucode).*(?:loaded|booted|alive|ready)|radio: firmware \S+: \d+ LMAC)'
    Fail     = '(?i)(bring-up failed:|did not come alive|failed ALIVE|no ALIVE notification|APM init failed|hardware start failed|no image loader|cannot read|firmware file|firmware (?:has more sections|error|timeout)|SecBoot|UMAC error|LMAC error|UMAC PC|checkpoint [23].*(?:fail|error|timeout))'
    Guidance = @(
      '第一处 bring-up failed 决定下一轮改动；一轮只改一处，先给失败命令/寄存器加带编号的 checkpoint 日志，不要盲改硬件路径（radio-bringup.md「Readiness and diagnostics」）。',
      '核对 7000 系列固件通知组、命令版本与 ALIVE/INIT 语义；不要照抄 iwxradio 的 AX210 流程（AX210 INIT_COMPLETE 组、nic_config 省略、PNVM 等都是后续代际差异）。',
      'Win10 19045 低内存/锁定页不足会导致固件 DMA 分配失败：查 DMA: \d+ pages in use / out of DMA memory / DMA memory below 4 GiB / SeLockMemoryPrivilege；按 4 GiB 以下自适应批次重试并缩小 ring。',
      '固件文件校验：确认 fetch-deps.ps1 固定 commit 与每文件 SHA-256，查日志 firmware file / cannot read / SecBoot。'
    )
    LogHint  = 'firmware|ALIVE|APM|checkpoint [23]|SecBoot|UMAC|LMAC|DMA:'
  },
  [pscustomobject]@{
    Id       = 'ready'
    Name     = 'ready on channel N（radio 就绪）'
    Ok       = 'radio: ready on channel (\d+), waiting for a client'
    Fail     = '(?i)(bring-up failed:|radio exited during bring-up|never became ready|radio: .*failed|iwm7000\w*:.*(?:failed|exited))'
    Guidance = @(
      '必须先在 service.log 看到准确的 radio: ready on channel N, waiting for a client；没有这一行不得进入 AirDrop 与交还测试。',
      '如果 firmware alive 已 ok 但未 ready：查固件 init 命令（INIT_COMPLETE / NVM_ACCESS_COMPLETE / PHY/MAC context / 绑定失败）与 7000 系列适用的 channel/regulatory 设置。',
      '止损：2–3 天（建议 2 天无新证据、最多 3 天）仍到不了 firmware alive / ready on channel N 即停，保留脱敏日志提交上游，不做反复重试或强制接管。'
    )
    LogHint  = 'ready on channel|bring-up failed|INIT_COMPLETE|NVM|channel \d+ (active|passive)'
  },
  [pscustomobject]@{
    Id       = 'airdrop'
    Name     = 'iPhone 双向 AirDrop（AWDL 发现 + 收发）'
    Ok       = '(?i)("event":"peer"|"event":"done"|"state":"sent"|discovery: first frame addressed to us|event: peer-channel)'
    Fail     = '(?i)("state":"failed"|send failed|WinError|Traceback|\bERROR\b|transmitting allowed here.*FAIL|tx: \d+ submitted, 0 done.*held \(passive channel\))'
    Guidance = @(
      'iPhone 端设 AirDrop「所有人（10 分钟）」、解锁并打开 AirDrop 面板；PC 蓝牙须开启（BLE beacon 唤醒 iPhone），engine.log 中 beacon: false 说明无法发 beacon。',
      '发现慢/搜不到：查 discovery: first AWDL action frame、discovery: first AWDL MIF、transmitting allowed here、regulatory: firmware notice、被动信道 held 数量；5 GHz 被动信道未收到 beacon/AWDL peer 前不会发帧。',
      '发现到但发不出/收不到：查 engine.log 的 "event":"peer" / "event":"ask" / "event":"progress" / "event":"done" / "state":"failed" / WinError 10013（IPv6 TCP 8771-8779 等端口被排除或防火墙 Block 规则）。',
      '人工确认双向：PC→iPhone 发送同一文件成功，且 iPhone→PC 接收成功；仅本地解码不是空口 TX 证据（field-testing.md）。'
    )
    LogHint  = '"event":"peer"|"event":"ask"|"event":"done"|beacon|discovery: first|transmitting allowed|WinError|"state":"failed"'
  },
  [pscustomobject]@{
    Id       = 'handback'
    Name     = 'Windows Wi-Fi 交还（On-Demand 结束态）'
    Ok       = '(?i)(giving the card back|returning the card|event: wifi connected|Wi-Fi: .*connected|restoring the vendor driver|stopping:.*on-demand)'
    Fail     = '(?i)(cannot give|giving the card back failed|event: wifi failed|not supported beside AirDrop|still bound to|handback failed)'
    Guidance = @(
      '停止 AirDrop 后人工确认：3168 回到 Intel 原生驱动（服务非 WUDFRd / nekodrop-wlan）、设备管理器无问题码、Windows Wi-Fi 列表与连接恢复；本脚本不替你触发交还。',
      '若网卡仍被代理占用或 Windows Wi-Fi 不恢复：按 docs/SUPPORT.md 执行一键恢复 Start menu → "nekodrop - restore Windows Wi-Fi" 或 installer\restore.cmd（管理员），然后查 %ProgramData%\nekodrop\restore.log。',
      'restore.ps1 对「已绑定 nekodrop 代理/提供程序」的卡会按绑定特征选中并交还，即使 24FB 尚未写进 KnownCatalogIds；若仍失败，重启后再跑一次并附 restore.log 提交 issue。',
      '有线回退：确认 Realtek 有线网卡 Up 且默认路由可用，再继续下一轮。'
    )
    LogHint  = 'giving the card back|event: wifi |Wi-Fi:|cannot give|restore'
  }
)

# ------------------------------------------------------------------- helpers
function Write-Line([string]$Text = '') { Write-Host $Text }
function Write-Section([string]$Title) {
  Write-Host ''
  Write-Host ('=' * 72)
  Write-Host "  $Title"
  Write-Host ('=' * 72)
}
function Try-Get([scriptblock]$Block) { try { & $Block } catch { $null } }
function Read-Lines([string]$Path) {
  if ([string]::IsNullOrWhiteSpace($Path) -or -not (Test-Path -LiteralPath $Path)) { return @() }
  try { return @(Get-Content -LiteralPath $Path -Encoding UTF8 -ErrorAction Stop) } catch { return @() }
}
function Get-LogTime([string]$line) {
  if ($line -match '^(\d{4}-\d\d-\d\d \d\d:\d\d:\d\d)') {
    try { return [datetime]::ParseExact($Matches[1], 'yyyy-MM-dd HH:mm:ss', [Globalization.CultureInfo]::InvariantCulture) } catch { return $null }
  }
  if ($line -match '^(\d\d):(\d\d):(\d\d)(?:\.\d+)?\s+(\d{4}-\d\d-\d\d)') {
    try {
      $d = [datetime]::ParseExact($Matches[4], 'yyyy-MM-dd', [Globalization.CultureInfo]::InvariantCulture)
      return $d.AddHours([int]$Matches[1]).AddMinutes([int]$Matches[2]).AddSeconds([int]$Matches[3])
    } catch { return $null }
  }
  return $null
}
function Get-SafeHwId([string]$InstanceId) {
  if (-not $InstanceId) { return '' }
  $parts = "$InstanceId".ToUpper() -split '\\'
  if ($parts.Count -ge 2 -and $parts[0] -in @('PCI', 'USB')) { return ($parts[0] + '\' + $parts[1]) }
  return "$InstanceId"
}
function Run-Netsh([string[]]$NetshArgs) {
  # No temp files (keeps all writes off C:); Windows PowerShell 5.1 decodes
  # native netsh output with the OEM code page, which matches localized netsh.
  try { return @(& netsh.exe @NetshArgs 2>$null) } catch { return @() }
}
function Read-InfText([string]$Path) {
  # Windows 10 in-box INFs (e.g. netwtw04.inf) are UTF-16LE; published oem*.inf
  # can be ANSI or UTF-8. Decode by BOM so MSISupported is not missed.
  try {
    $bytes = [IO.File]::ReadAllBytes($Path)
    if ($bytes.Length -ge 2 -and $bytes[0] -eq 0xFF -and $bytes[1] -eq 0xFE) {
      return [Text.Encoding]::Unicode.GetString($bytes, 2, $bytes.Length - 2)
    }
    if ($bytes.Length -ge 3 -and $bytes[0] -eq 0xEF -and $bytes[1] -eq 0xBB -and $bytes[2] -eq 0xBF) {
      return (New-Object System.Text.UTF8Encoding($false)).GetString($bytes, 3, $bytes.Length - 3)
    }
    return [Text.Encoding]::GetEncoding([Globalization.CultureInfo]::CurrentCulture.TextInfo.OEMCodePage).GetString($bytes)
  } catch { return '' }
}

# ------------------------------------------------------------------ redaction
$RedactExact = New-Object System.Collections.Generic.List[string]
function Init-Redaction {
  $RedactExact.Clear()
  foreach ($v in @($env:USERNAME, $env:USERDOMAIN, $env:COMPUTERNAME, $env:USERPROFILE)) {
    if ($v -and $v.Length -ge 2) { $RedactExact.Add($v) }
  }
  $profileName = Try-Get { Split-Path (Split-Path (Split-Path $env:LOCALAPPDATA -Parent) -Parent) -Leaf }
  if ($profileName -and $profileName.Length -ge 2 -and $profileName -ne $env:USERNAME) { $RedactExact.Add($profileName) }
  # Machine / disk / motherboard serials, product ID.
  $bios = Try-Get { Get-CimInstance Win32_BIOS -ErrorAction Stop }
  if ($bios) {
    foreach ($k in 'SerialNumber', 'SystemSerialNumber') {
      $v = "$($bios.$k)".Trim()
      if ($v -and $v -notin @('', 'None', 'To be filled by O.E.M.', 'Default string')) { $RedactExact.Add($v) }
    }
  }
  $cs = Try-Get { Get-CimInstance Win32_ComputerSystem -ErrorAction Stop }
  if ($cs -and "$($cs.SerialNumber)".Trim()) { $RedactExact.Add("$($cs.SerialNumber)".Trim()) }
  foreach ($d in @(Try-Get { Get-CimInstance Win32_PhysicalMedia -ErrorAction Stop })) {
    if ($d -and "$($d.SerialNumber)".Trim()) { $RedactExact.Add("$($d.SerialNumber)".Trim()) }
  }
  $os = Try-Get { Get-ItemProperty 'HKLM:\SOFTWARE\Microsoft\Windows NT\CurrentVersion' -ErrorAction Stop }
  if ($os -and "$($os.ProductId)".Trim()) { $RedactExact.Add("$($os.ProductId)".Trim()) }
  # Saved Wi-Fi SSIDs, current SSID, and SSIDs quoted in the logs.
  foreach ($line in (Run-Netsh @('wlan', 'show', 'profiles'))) {
    if ($line -match '^\s{4}.+?\s:\s(.+)$') { $RedactExact.Add($Matches[1].Trim()) }
  }
  foreach ($line in (Run-Netsh @('wlan', 'show', 'interfaces'))) {
    if ($line -match '^\s*SSID\s*:\s(.+)$') { $RedactExact.Add($Matches[1].Trim()) }
  }
  # MAC addresses of local adapters (also caught by the generic regex below).
  foreach ($a in @(Try-Get { Get-NetAdapter -IncludeHidden -ErrorAction Stop })) {
    if ($a -and $a.MacAddress) { $RedactExact.Add("$($a.MacAddress)") }
  }
  $global:IwmRedactSsidIndex = 0
}
function Hide-Ssid([string]$s, [string]$name, [string]$tag) {
  if (-not $s -or -not $name) { return $s }
  $e = [regex]::Escape($name)
  $re = if ($name -match '^[\d\s.:/_-]+$') { '(?<=")' + $e + '(?=")|(?<=:\s*)' + $e + '(?=\s*$)' }
        else { '(?<![0-9A-Za-z])' + $e + '(?![0-9A-Za-z])' }
  return [regex]::Replace($s, $re, $tag.Replace('$', '$$'))
}
function Redact([string]$s) {
  if (-not $s) { return $s }
  $names = @($RedactExact | Where-Object { $_ -and $_.Length -ge 3 } | Sort-Object -Unique | Sort-Object Length -Descending)
  foreach ($name in $names) {
    $global:IwmRedactSsidIndex++
    $s = Hide-Ssid $s $name ("<PII-$($global:IwmRedactSsidIndex)>")
  }
  # PCI/USB instance serial suffix: keep VEN/DEV/SUBSYS/REV, drop the instance path.
  $s = [regex]::Replace($s, '(?i)\b((?:PCI|USB)\\(?:VEN|VID)_[0-9A-F]{4}&(?:DEV|PID)_[0-9A-F]{4}(?:&(?:SUBSYS|REV)_[0-9A-F]{4,8})*)\\[^\s"`'',;)]+', '$1')
  # MAC, private/link-local IPv4, IPv6, email, peer/device names, secrets, serial labels.
  $s = [regex]::Replace($s, '\b[0-9A-Fa-f]{2}([:-])[0-9A-Fa-f]{2}(\1[0-9A-Fa-f]{2}){4}\b', '<MAC>')
  $s = [regex]::Replace($s, '\b(?:10\.\d{1,3}|192\.168|172\.(?:1[6-9]|2\d|3[01])|169\.254|100\.(?:6[4-9]|[7-9]\d|1[01]\d|12[0-7]))\.\d{1,3}\.\d{1,3}\b', '<IP>')
  $s = [regex]::Replace($s, '(?i)\b(?:fe80|f[cd][0-9a-f]{2}|2[0-9a-f]{3}):[0-9a-f:%]{2,}[0-9a-f]', '<IPv6>')
  $s = [regex]::Replace($s, '\b[A-Za-z0-9._%+-]+@[A-Za-z0-9.-]+\.[A-Za-z]{2,}\b', '<email>')
  $s = [regex]::Replace($s, '("event":"peer"[^\r\n]*?"name":")(?:[^"\\]|\\.)*"', '$1<device>"')
  $s = [regex]::Replace($s, '("sender":")(?:[^"\\]|\\.)*"', '$1<device>"')
  $s = [regex]::Replace($s, '(?i)(\bask from ).+?( \([^()\r\n]*\):)', '$1<device>$2')
  $s = [regex]::Replace($s, '(?i)((?:X-Apple-GS-Token|X-Apple-I-MD(?:-M|-RINFO)?|X-Apple-Identity-Token|Authorization|Cookie|Set-Cookie|security-code|password)\s*[:=]\s*)(?:(?:Bearer|Basic)\s+)?\S+', '$1<redacted>')
  $s = [regex]::Replace($s, '(?i)(\b(?:Serial(?:Number)?|S/N|SN|ProductID|Product ID)\s*[:=]\s*)([A-Za-z0-9_-]{4,})', '$1<serial>')
  $s = [regex]::Replace($s, '(?i)([A-Z]:(?:\\\\|\\)Users(?:\\\\|\\))[^\\"\r\n]+', '$1<user>')
  return $s
}
function Log-Line([string]$Text) {
  $safe = (Redact $Text) -replace '\|', '/'
  if ($safe.Length -gt 220) { $safe = $safe.Substring(0, 217) + '...' }
  return "``$safe``"
}

# ------------------------------------------------------------- output gating
if ($OutDir -notmatch '^[A-Za-z]:') { $OutDir = Join-Path (Get-Location) $OutDir }
if ($OutDir -match '^[Cc]:' -or $OutDir -notmatch '^[A-Za-z]:') {
  Write-Host '[止损] 按磁盘规范，脚本输出只能写到 D 盘（或其他非 C 盘），拒绝写入 C 盘。'
  Write-Host "当前 -OutDir = $OutDir；请用 -OutDir 'D:\tmp\iwm7000-verify'。"
  exit 2
}
if (-not $NoWrite) {
  try { New-Item -ItemType Directory -Force -Path $OutDir | Out-Null } catch { Write-Host "[WARN] 无法创建输出目录 $OutDir：$($_.Exception.Message)"; $NoWrite = $true }
}
Init-Redaction

Write-Section 'iwm7000radio 真机只读验证 / 日志分阶段解析'
Write-Line "脚本阶段: $Stage | 时间: $(Get-Date -Format 'yyyy-MM-dd HH:mm:ss')"
Write-Line "目标硬件: $ExpectedHardwareId | 目标系统: Windows 10 build $ExpectedBuild"
Write-Line '边界: 只读，不安装驱动、不接管网卡、不启停服务、不启动 radio、不调用 restore.ps1。'

# ----------------------------------------------------------------- preflight
function Invoke-Preflight {
  [CmdletBinding()]
  param()
  Write-Section '阶段 0：前置检查（只读）'
  $summary = [ordered]@{}
  $blocking = @()

  # 1. Hardware ID 24FB
  $pnp = @(Try-Get { Get-PnpDevice -PresentOnly -ErrorAction Stop } | Where-Object { $_ })
  $dev = @($pnp | Where-Object { "$($_.InstanceId)" -match '(?i)^PCI\\VEN_8086&DEV_24FB(?=&|\\)' } | Select-Object -First 1)
  if (-not $dev.Count) {
    Write-Line '[FAIL] 未发现 PCI\VEN_8086&DEV_24FB（AC 3168）在位设备。'
    Write-Line '  下一步: 设备管理器确认网卡未被禁用；若仅有 Intel 驱动缺失，需人工先装回原生驱动（本脚本不安装）。'
    $blocking += 'hardware'
    $summary['hardware'] = 'absent'
  } else {
    $d = $dev[0]
    $hwIds = @(Try-Get { (Get-PnpDeviceProperty -InstanceId $d.InstanceId -KeyName DEVPKEY_Device_HardwareIds -ErrorAction Stop).Data })
    $fullId = if ($hwIds.Count) { "$($hwIds[0])" } else { "$($d.InstanceId)" }
    $summary['hardware'] = Get-SafeHwId $fullId
    $okSub = $fullId -match '(?i)SUBSYS_21108086' -and $fullId -match '(?i)REV_10'
    Write-Line ("$(if ($okSub) { '[PASS]' } else { '[WARN]' }) 硬件 ID: $(Redact (Get-SafeHwId $fullId))")
    if (-not $okSub) { Write-Line "  注意: 与约定 $ExpectedHardwareId 的子系统/修订不一致，需人工核对板卡版本。" }

    $svcName = Try-Get { (Get-PnpDeviceProperty -InstanceId $d.InstanceId -KeyName DEVPKEY_Device_Service -ErrorAction Stop).Data }
    $infName = Try-Get { (Get-PnpDeviceProperty -InstanceId $d.InstanceId -KeyName DEVPKEY_Device_DriverInfPath -ErrorAction Stop).Data }
    $drvVer  = Try-Get { (Get-PnpDeviceProperty -InstanceId $d.InstanceId -KeyName DEVPKEY_Device_DriverVersion -ErrorAction Stop).Data }
    $drvProv = Try-Get { (Get-PnpDeviceProperty -InstanceId $d.InstanceId -KeyName DEVPKEY_Device_DriverProvider -ErrorAction Stop).Data }
    $problem = Try-Get { (Get-PnpDeviceProperty -InstanceId $d.InstanceId -KeyName DEVPKEY_Device_ProblemCode -ErrorAction Stop).Data }
    $pStatus = Try-Get { (Get-PnpDeviceProperty -InstanceId $d.InstanceId -KeyName DEVPKEY_Device_ProblemStatus -ErrorAction Stop).Data }
    Write-Line "  状态: $($d.Status) | 服务: $(if ($svcName) { Redact "$svcName" } else { 'none' }) | INF: $(if ($infName) { Redact "$infName" } else { 'none' }) | 版本: $(if ($drvVer) { $drvVer } else { '?' }) | 提供方: $(if ($drvProv) { Redact "$drvProv" } else { '?' })"
    Write-Line "  问题码: $(if ($problem) { $problem } else { '0' })$(if ($pStatus) { " (0x{0:X8}" -f ([int64]$pStatus -band 0xFFFFFFFF) + ')' })"
    $summary['driver'] = "$(if ($svcName) { Redact "$svcName" } else { 'none' }) / $(if ($infName) { Redact "$infName" } else { 'none' })"
    if ("$problem" -notin @('', '0')) {
      Write-Line "  [WARN] 设备管理器问题码 $problem：12=资源/中断冲突（见 MSI 检查），10/31/37/39=驱动未加载，28=无驱动，52=签名。"
      $blocking += 'problem-code'
    }
    if ($svcName -in @('WUDFRd', 'nekodrop-wlan', 'WinUSB')) {
      Write-Line '  [WARN] 当前网卡仍绑定 nekodrop 代理/内核驱动；请先确认可一键恢复，不要在未确认还原点时继续。'
    }
    $global:IwmTargetDevice = $d
  }

  # 2. Windows build
  $cv = Try-Get { Get-ItemProperty 'HKLM:\SOFTWARE\Microsoft\Windows NT\CurrentVersion' -ErrorAction Stop }
  $os = Try-Get { Get-CimInstance Win32_OperatingSystem -ErrorAction Stop }
  $build = if ($cv) { "$($cv.CurrentBuild)" } else { '?' }
  $ubr   = if ($cv) { "$($cv.UBR)" } else { '?' }
  $summary['windows'] = "$(if ($os) { $os.Caption } else { 'Windows' }) $($cv.DisplayVersion) (build $build.$ubr, $($cv.EditionID))"
  Write-Line ("$(if ($build -eq $ExpectedBuild) { '[PASS]' } else { '[WARN]' }) Windows: $($summary['windows'])")
  if ($build -ne $ExpectedBuild) { Write-Line "  注意: 本清单针对 build $ExpectedBuild；其他 build 的 MSI/UMDF/驱动行为需另行核对。" }

  # 3. Bluetooth (BLE beacon for AirDrop discovery)
  $bt = @(Try-Get { Get-PnpDevice -PresentOnly -Class Bluetooth -ErrorAction Stop } | Where-Object { $_ })
  $btReal = @($bt | Where-Object { "$($_.FriendlyName)" -notmatch 'Enumerator|RFCOMM|LE Generic|Avrcp|Hands-?free|Audio' })
  $btOk = @($btReal | Where-Object { $_.Status -eq 'OK' }).Count -gt 0
  Write-Line ("$(if ($btOk) { '[PASS]' } else { '[WARN]' }) 蓝牙: $(if ($btReal.Count) { ($btReal | ForEach-Object { "$(Redact $_.FriendlyName)=$($_.Status)" }) -join '; ' } else { '未发现蓝牙适配器' })")
  if (-not $btOk) { Write-Line '  AirDrop 发现依赖 BLE beacon 唤醒 iPhone；engine.log 若出现 beacon: false 需先处理蓝牙/飞行模式。' }
  $summary['bluetooth'] = if ($btOk) { 'OK' } else { 'not OK' }

  # 4. Wired Ethernet fallback + IPv6 + WlanSvc
  $adapters = @(Try-Get { Get-NetAdapter -Physical -ErrorAction Stop } | Where-Object { $_ })
  $wired = @($adapters | Where-Object { $_.NdisPhysicalMedium -notin @(1, 9) -and "$($_.InterfaceDescription)" -notmatch '802\.11|Wireless|WLAN|Wi-?Fi' })
  $routes = @(Try-Get { Get-NetRoute -DestinationPrefix '0.0.0.0/0' -AddressFamily IPv4 -ErrorAction Stop } | Where-Object { $_ })
  $ethUp = @($wired | Where-Object { $_.Status -eq 'Up' }).Count -gt 0
  Write-Line ("$(if ($ethUp) { '[PASS]' } else { '[WARN]' }) 有线回退: $(if ($wired.Count) { ($wired | ForEach-Object { "$(Redact $_.Name)=$($_.Status) ($($_.LinkSpeed))" }) -join '; ' } else { '未发现有线网卡' }) | IPv4 默认路由 $($routes.Count) 条")
  if (-not $ethUp) { Write-Line '  建议先接好 Realtek 有线网并保持 Up，作为真机测试的唯一稳定回退路径。' }
  $summary['ethernet'] = if ($ethUp) { 'Up' } else { 'not Up' }
  $wlanSvc = Get-Service WlanSvc -ErrorAction SilentlyContinue
  Write-Line "  WlanSvc: $(if ($wlanSvc) { $wlanSvc.Status } else { 'not found' })"
  $v6 = Try-Get { (Get-ItemProperty 'HKLM:\SYSTEM\CurrentControlSet\Services\Tcpip6\Parameters' -ErrorAction Stop).DisabledComponents }
  $v6Off = ($null -ne $v6) -and (([uint32]($v6 -band 0xffffffffL) -band 0x10) -ne 0)
  Write-Line ("$(if (-not $v6Off) { '[PASS]' } else { '[FAIL]' }) IPv6: $(if ($v6Off) { '被系统策略关闭，AirDrop 无法工作' } else { '启用' })")

  # 5. System restore point (read-only query, manual confirmation required)
  $rps = @(Try-Get { Get-ComputerRestorePoint -ErrorAction Stop } | Sort-Object CreationTime -Descending | Select-Object -First 3)
  $sr = Try-Get { Get-ItemProperty 'HKLM:\SOFTWARE\Microsoft\Windows NT\CurrentVersion\SystemRestore' -ErrorAction Stop }
  if ($rps.Count) {
    Write-Line '[PASS] 检测到系统还原点:'
    foreach ($r in $rps) { Write-Line "  - $($r.CreationTime.ToString('yyyy-MM-dd HH:mm:ss')) #$($r.SequenceNumber) $(Redact "$($r.Description)")" }
  } else {
    Write-Line '[WARN] 未查询到系统还原点（或 Get-ComputerRestorePoint 不可访问/系统保护未开启）。'
  }
  if ($sr) { Write-Line "  系统保护频率设置: RPSessionInterval=$($sr.RPSessionInterval), SystemRestorePointCreationFrequency=$($sr.SystemRestorePointCreationFrequency)" }
  Write-Line '[人工确认] 请先由人确认以下两项，再进入任何真机驱动阶段：'
  Write-Line '  (1) 已在「系统保护 → 创建还原点」建立当前还原点（或 Checkpoint-Computer 可用且已执行）；'
  Write-Line '  (2) 已知一键恢复入口：开始菜单「nekodrop - restore Windows Wi-Fi」或 installer\restore.cmd。'
  Write-Line '  本脚本不创建还原点、不执行恢复。'

  # 6. Win10 19045 checkpoints: MSIs / ASPM / DMA low memory (all read-only)
  Write-Section '阶段 0b：Windows 10 19045 关注点（只读）'
  # 6a. MSISupported in the in-box / published INF naming 24FB
  $msiInfs = @()
  foreach ($f in @(Get-ChildItem -LiteralPath (Join-Path $env:windir 'INF') -File -ErrorAction SilentlyContinue |
                   Where-Object { $_.Name -match '^(oem|net).*\.inf$' -and $_.Length -lt 2MB })) {
    $txt = Read-InfText $f.FullName
    if ($txt -match '(?i)DEV_24FB(?![0-9A-F])' -and $txt -match '(?i)Class\s*=\s*"?Net"?') {
      $msiInfs += [pscustomobject]@{ Name = $f.Name; Msi = ($txt -match '(?i)MSISupported\s*,[^,\r\n]*,\s*1\b|MSISupported\s*=\s*"?1"?') }
    }
  }
  if ($msiInfs.Count) {
    foreach ($i in $msiInfs) {
      Write-Line ("$(if ($i.Msi) { '[PASS]' } else { '[WARN]' }) INF $($i.Name) (Net, 24FB): MSISupported=$(if ($i.Msi) { '1' } else { '未声明（可能走 INTx）' })")
    }
  } else {
    Write-Line '[WARN] 驱动存储中未找到匹配 24FB 的 Net INF；交还 Windows Wi-Fi 所需原生驱动可能缺失。'
  }
  Write-Line '  MSI 说明: 绑定 INF 应保留 MSISupported；否则 Windows 分配 INTx，部分板卡不路由该中断（Code 12 / 总线挂死）。'

  # 6b. ASPM / L1 substates (powercfg read-only + device parameters)
  $aspmOut = @(Try-Get { & powercfg /query SCHEME_CURRENT SUB_PCIEXPRESS ASPM 2>$null | Out-String } | ForEach-Object { $_ -split "`r?`n" })
  $aspmLines = @($aspmOut | Where-Object { $_ -match '(?i)ASPM|Link State Power Management|PCI Express|当前|索引|Index|0x[0-9a-f]' } | Select-Object -First 8)
  if ($aspmLines.Count) { Write-Line '[INFO] PCIe 链路状态电源管理（powercfg 只读）:'; $aspmLines | ForEach-Object { Write-Line "  $($_.Trim())" } }
  if ($global:IwmTargetDevice) {
    $dpKey = "HKLM:\SYSTEM\CurrentControlSet\Enum\PCI\$($global:IwmTargetDevice.InstanceId)\Device Parameters"
    $dp = Try-Get { Get-ItemProperty -LiteralPath $dpKey -ErrorAction Stop }
    if ($dp) {
      $aspmProps = @($dp.PSObject.Properties | Where-Object { $_.Name -match '(?i)ASPM|L1|CLKREQ' } | ForEach-Object { "$($_.Name)=$($_.Value)" })
      if ($aspmProps.Count) { Write-Line "  设备参数: $($aspmProps -join '; ')" }
    }
  }
  Write-Line '  ASPM 说明: 若卡在 checkpoint 1 (bus) / 总线访问挂死，参考 rtw89 端口在 radio 持有设备期间关闭 ASPM、L1 substates 与 CLKREQ；本脚本不修改。'

  # 6c. DMA low memory (<4 GiB locked pool)
  $memTotal = if ($os) { [math]::Round($os.TotalVisibleMemorySize / 1MB, 1) } else { '?' }
  $memFree  = if ($os) { [math]::Round($os.FreePhysicalMemory / 1MB, 1) } else { '?' }
  Write-Line "[INFO] 物理内存: 共 $memTotal GiB, 可用 $memFree GiB | 架构 $env:PROCESSOR_ARCHITECTURE"
  Write-Line '  DMA 说明: Win10 19045 的 32 位/DMA 低位内存池可能碎片化；固件与 ring 需 4 GiB 以下锁定页，'
  Write-Line '  应分批自适应分配与退避、缩小 ring，并打印 DMA: N pages in use。查 out of DMA memory / SeLockMemoryPrivilege。'

  return [pscustomobject]@{ Blocking = $blocking; Summary = $summary }
}

# ------------------------------------------------------------- log collection
function Get-Evidence {
  [CmdletBinding()]
  param()
  $svcLines = @()
  $engLines = @()
  $allLines = @()
  $startTime = $null
  if ($LogFile.Count -gt 0) {
    foreach ($f in $LogFile) {
      foreach ($l in (Read-Lines $f)) {
        $allLines += $l
        if ($l -match '(?i)"event":"(peer|ask|done|send|error)"|INFO |WARNING |ERROR |Traceback') { $engLines += $l }
        else { $svcLines += $l }
      }
    }
    Write-Line "[INFO] 离线日志源: $(($LogFile | ForEach-Object { Redact $_ }) -join '; ') (共 $($allLines.Count) 行)"
  } else {
    foreach ($f in $ServiceLogs) { $svcLines += @(Read-Lines $f) }
    foreach ($f in $EngineLogs)  { $engLines  += @(Read-Lines $f) }
    Write-Line "[INFO] 本机日志: service.log(+.1)=$($svcLines.Count) 行, engine.log(+.old)=$($engLines.Count) 行"
    if (-not $svcLines.Count) {
      Write-Line '[WARN] 读不到 service.log（可能需要管理员权限）。只读采集请用 installer\report.ps1 -NoOpen，或把日志经 -LogFile 交给本脚本解析。'
    }
    # Find the last radio start, including the "taking the card" line just before it.
    $lastRadio = -1; $lastTake = -1
    for ($i = 0; $i -lt $svcLines.Count; $i++) {
      if ($svcLines[$i] -match '(?i)(radio: card 0x|checkpoint 1 \(bus\)|mtkradio: regproxy opened|iwm7000\w*:.*(?:bus|BAR|start|regproxy))') { $lastRadio = $i }
      elseif ($svcLines[$i] -match '(?i)taking the card from') { $lastTake = $i }
    }
    $start = $lastRadio
    if ($lastTake -gt $lastRadio) { $start = $lastTake }
    elseif ($lastTake -ge 0 -and $lastRadio -ge 0) {
      $between = @($svcLines[$lastTake..$lastRadio] | Where-Object { $_ -match '(?i)(radio: card 0x|checkpoint 1 \(bus\)|iwm7000\w*:.*(?:bus|BAR|start|regproxy))' })
      if ($between.Count -eq 1) { $start = $lastTake }
    }
    $attempt = if ($start -ge 0) { @($svcLines[$start..($svcLines.Count - 1)]) } else { @($svcLines | Select-Object -Last 250) }
    if ($Since) {
      $sinceTime = $null
      try { $sinceTime = [datetime]::ParseExact($Since, 'yyyy-MM-dd HH:mm:ss', [Globalization.CultureInfo]::InvariantCulture) } catch { }
      if ($sinceTime) {
        $attempt = @($attempt | Where-Object { $t = Get-LogTime $_; $null -eq $t -or $t -ge $sinceTime })
      } else { Write-Line "[WARN] -Since 格式应为 'yyyy-MM-dd HH:mm:ss'，已忽略 '$Since'。" }
    }
    $svcLines = $attempt
    $startTime = Get-LogTime ($attempt | Where-Object { Get-LogTime $_ } | Select-Object -First 1)
    if ($startTime) {
      $engLines = @($engLines | Where-Object { $t = Get-LogTime $_; $null -eq $t -or $t -ge $startTime.AddSeconds(-5) } | Select-Object -Last 200)
    } else {
      $engLines = @($engLines | Select-Object -Last 150)
    }
  }
  if ($LogFile.Count -eq 0) { $allLines = @($svcLines) + @($engLines) }
  return [pscustomobject]@{ Service = $svcLines; Engine = $engLines; Combined = $allLines; StartTime = $startTime }
}

function Test-Stage([object]$StageDef, [string[]]$Pool) {
  $okLine = $null; $failLine = $null
  $okIdx = -1; $failIdx = -1
  for ($i = 0; $i -lt $Pool.Count; $i++) {
    $l = $Pool[$i]
    if (-not $l) { continue }
    if ($l -match $StageDef.Ok)   { $okIdx = $i;   $okLine = $l }
    if ($l -match $StageDef.Fail) { $failIdx = $i; $failLine = $l }
  }
  # On the same line, a failure marker wins over a generic positive marker.
  $status = if ($failIdx -ge 0 -and $failIdx -ge $okIdx) { 'FAIL' } elseif ($okIdx -ge 0) { 'ok' } elseif ($failIdx -ge 0) { 'FAIL' } else { '未到达' }
  return [pscustomobject]@{
    Id = $StageDef.Id; Name = $StageDef.Name; Status = $status
    OkLine = $okLine; FailLine = $failLine
    Guidance = $StageDef.Guidance; LogHint = $StageDef.LogHint
  }
}

function Write-StageReport($Results, [int]$MaxIndex) {
  Write-Section 'bring-up 逐阶段解析'
  Write-Line '| 阶段 | 结果 | 代表日志行（已脱敏） |'
  Write-Line '|---|---|---|'
  for ($i = 0; $i -le $MaxIndex -and $i -lt $Results.Count; $i++) {
    $r = $Results[$i]
    $line = if ($r.Status -eq 'FAIL') { $r.FailLine } elseif ($r.Status -eq 'ok') { $r.OkLine } else { $null }
    Write-Line ("| $($r.Name) | $($r.Status) | $(if ($line) { Log-Line $line } else { '日志中无对应行' }) |")
  }
  for ($i = 0; $i -le $MaxIndex -and $i -lt $Results.Count; $i++) {
    $r = $Results[$i]
    if ($r.Status -eq 'ok') { continue }
    Write-Line ''
    Write-Line "[止损 / 下一步] $($r.Name) -> $($r.Status)"
    Write-Line "  对应日志行: $(if ($r.FailLine) { Log-Line $r.FailLine } else { '（未捕获失败行；若 service.log 为空请提权运行 installer\report.ps1 -NoOpen）' })"
    Write-Line "  检索关键词: $($r.LogHint)"
    foreach ($g in $r.Guidance) { Write-Line "  - $g" }
    # Only the first failing stage decides the next build; stop here.
    break
  }
}

function Invoke-HandbackLiveCheck {
  Write-Section 'Windows Wi-Fi 交还：只读现场状态'
  Write-Line '人工操作（本脚本不执行）: 停止 AirDrop，等待 On-Demand 交还完成，然后重新运行本阶段读取状态。'
  $d = $global:IwmTargetDevice
  if (-not $d) {
    Write-Line '[WARN] 前置检查未定位 24FB，无法核对交还后的驱动绑定。'
    return
  }
  $svcName = Try-Get { (Get-PnpDeviceProperty -InstanceId $d.InstanceId -KeyName DEVPKEY_Device_Service -ErrorAction Stop).Data }
  $now = Try-Get { Get-PnpDevice -PresentOnly -InstanceId $d.InstanceId -ErrorAction Stop }
  $problem = Try-Get { (Get-PnpDeviceProperty -InstanceId $d.InstanceId -KeyName DEVPKEY_Device_ProblemCode -ErrorAction Stop).Data }
  $proxy = $svcName -in @('WUDFRd', 'nekodrop-wlan', 'WinUSB')
  Write-Line ("$(if (-not $proxy -and $now -and $now.Status -eq 'OK') { '[PASS]' } else { '[FAIL]' }) 24FB 驱动: $(if ($svcName) { Redact "$svcName" } else { 'none' }) | 设备状态: $(if ($now) { $now.Status } else { 'missing' }) | 问题码: $(if ($problem) { $problem } else { '0' })")
  $ifaces = @(Try-Get { Get-NetAdapter -Physical -ErrorAction Stop } | Where-Object { $_.PnPDeviceID -eq $d.InstanceId })
  if ($ifaces.Count) {
    foreach ($a in $ifaces) { Write-Line "  Windows WLAN 接口: $(Redact $a.Name) = $($a.Status)" }
  } else { Write-Line '  [WARN] Windows 尚未暴露该卡的 WLAN 网络接口。' }
  foreach ($line in (Run-Netsh @('wlan', 'show', 'interfaces'))) {
    if ($line -match '^\s*(State|状态|SSID|信号|Signal)\s*:') { Write-Line "  netsh: $(Redact $line.Trim())" }
  }
  Write-Line '[人工确认] Windows Wi-Fi 列表可见、能连回原网络；若仍被代理占用，请走 installer\restore.cmd 一键恢复，不要手动强拆驱动。'
  Write-Line '  恢复指引: 开始菜单「nekodrop - restore Windows Wi-Fi」或 (管理员) powershell -NoProfile -ExecutionPolicy Bypass -File .\installer\restore.ps1'
  Write-Line '  恢复日志: %ProgramData%\nekodrop\restore.log'
}

# --------------------------------------------------------------- issue output
function Write-IssueChecklist($Preflight, $Results, $Evidence) {
  if ($NoWrite) { return }
  $stamp = Get-Date -Format 'yyyyMMdd-HHmm'
  $mdPath  = Join-Path $OutDir "iwm7000-checklist-$stamp.md"
  $txtPath = Join-Path $OutDir "iwm7000-issue-log-$stamp.txt"
  $sb = New-Object System.Text.StringBuilder
  function A([string]$s = '') { [void]$sb.AppendLine($s) }

  A '# iwm7000radio / AC 3168 真机验证清单（已脱敏，发布前请再目视复核）'
  A ''
  A "生成时间: $(Get-Date -Format 'yyyy-MM-dd HH:mm')"
  A "目标硬件: ``$ExpectedHardwareId`` | 后端 id: ``nekodrop-iwm7000radio`` | 模式: On-Demand only"
  A ''
  A '## 环境'
  A ''
  foreach ($k in $Preflight.Summary.Keys) { A "- $k`: $($Preflight.Summary[$k])" }
  A "- 系统还原点人工确认: $(if ($AcknowledgeRestorePoint) { '是' } else { '否 / 仅日志解析' })"
  A ''
  A '## 逐阶段结果'
  A ''
  A '| 阶段 | 结果 | 代表日志行（脱敏） |'
  A '|---|---|---|'
  for ($i = 0; $i -lt $Results.Count; $i++) {
    $r = $Results[$i]
    $line = if ($r.Status -eq 'FAIL') { $r.FailLine } elseif ($r.Status -eq 'ok') { $r.OkLine } else { $null }
    A "| $($r.Name) | $($r.Status) | $(if ($line) { Log-Line $line } else { '日志中无对应行' }) |"
  }
  $firstBad = @($Results | Where-Object { $_.Status -ne 'ok' } | Select-Object -First 1)
  A ''
  A '## 第一处失败与下一步'
  A ''
  if ($firstBad.Count) {
    A "- 阶段: $($firstBad[0].Name) ($($firstBad[0].Status))"
    A "- 对应日志行: $(if ($firstBad[0].FailLine) { Log-Line $firstBad[0].FailLine } else { '无' })"
    A "- 检索关键词: ``$($firstBad[0].LogHint)``"
    foreach ($g in $firstBad[0].Guidance) { A "  - $g" }
  } else {
    A '- 所有阶段在日志中均出现阳性标记；仍需人工确认 iPhone 双向 AirDrop 与 Windows Wi-Fi 交还。'
  }
  A ''
  A '## 提交上游 issue / PR 前清单'
  A ''
  A '- [ ] 附 `installer\report.ps1 -NoOpen` 生成的 `nekodrop-report-*.md` 与 `nekodrop-logs-*.txt`'
  A '- [ ] 附本清单与 `iwm7000-issue-log-*.txt`（同目录，已脱敏）'
  A '- [ ] 写明精确提交/hash、每轮只改的一处改动、以及期望日志变化（field-testing.md）'
  A '- [ ] 写明 Windows build、完整硬件 ID（含 SUBSYS/REV）、模式 On-Demand、测试轮次与时间'
  A '- [ ] 目视复核并删除：SSID、BSSID/MAC、IPv4/IPv6、设备名/Apple ID、用户名/计算机名/本地路径、BIOS/磁盘序列号、文件名'
  A '- [ ] 未通过阶段写明 stop-loss（2–3 天到不了 firmware alive / ready on channel N 即停）'
  A ''
  A '## 一键恢复（人工执行，本脚本不代跑）'
  A ''
  A '- 开始菜单 → `nekodrop - restore Windows Wi-Fi`，或管理员 PowerShell 运行 `.\installer\restore.cmd` / `.\installer\restore.ps1`'
  A '- 恢复日志：`%ProgramData%\nekodrop\restore.log`；结果核对见 `docs/SUPPORT.md`'
  A ''
  A '## 脱敏日志摘录（可附 issue）'
  A ''
  A '```text'
  $keepRe = '(?i)bring-up failed|checkpoint|BAR|MMIO|MSI|DMA:|DMA memory|SeLockMemoryPrivilege|firmware|alive|ready on channel|INIT_COMPLETE|NVM:|event: (channel|peer|wifi)|transmitting allowed|discovery: first|rx: \d+ frames|tx: \d+|taking the card|giving the card|cannot give|WinError|Traceback|ERROR|"event":"(peer|ask|progress|done|error)"|"state":"failed"|beacon:'
  $svcKeep = @($Evidence.Service | Where-Object { $_ -match $keepRe } | Select-Object -Last 80 | ForEach-Object { Redact $_ })
  $engKeep = @($Evidence.Engine  | Where-Object { $_ -match $keepRe } | Select-Object -Last 40 | ForEach-Object { Redact $_ })
  foreach ($l in $svcKeep) { A $l }
  if ($engKeep.Count) { A '--- engine.log ---'; foreach ($l in $engKeep) { A $l } }
  A '```'
  [IO.File]::WriteAllText($mdPath, $sb.ToString(), (New-Object System.Text.UTF8Encoding($false)))
  [IO.File]::WriteAllText($txtPath, (@($svcKeep) + @('--- engine.log ---') + @($engKeep)) -join [Environment]::NewLine, (New-Object System.Text.UTF8Encoding($false)))
  Write-Line ''
  Write-Line "[PASS] 脱敏清单: $mdPath"
  Write-Line "[PASS] 脱敏日志: $txtPath"
  if (-not $NoOpen) {
    try { Set-Clipboard -Value ($sb.ToString()) } catch { }
  }
}

# ------------------------------------------------------------------- dispatch
$gate = ($Stage -in @('bringup', 'airdrop', 'handback', 'all'))
$preflight = $null
$evidence = $null
$results = @()

if ($Stage -ne 'parse') {
  $preflight = Invoke-Preflight
  if ($gate -and -not $AcknowledgeRestorePoint) {
    Write-Section '止损：缺少人工确认'
    Write-Line '[STOP] 尚未人工确认「已建立系统还原点」；拒绝进入真机驱动相关阶段。'
    Write-Line '  确认还原点已建立且 installer\restore.cmd 可用后，加 -AcknowledgeRestorePoint 重跑；'
    Write-Line '  仅离线分析日志请使用 -Stage parse -LogFile <path>。'
    exit 2
  }
  if (($preflight.Blocking -contains 'hardware') -and $gate) {
    Write-Line '[STOP] 硬件 ID 24FB 未在位，停止真机阶段。'
    exit 3
  }
}

$evidence = Get-Evidence
foreach ($def in $PipelineStages) { $results += Test-Stage $def $evidence.Combined }

$maxIndex = switch ($Stage) {
  'bringup' { 2 }
  'airdrop' { 3 }
  default   { 4 }
}
if ($Stage -ne 'preflight') { Write-StageReport $results $maxIndex }
else { Write-Line '[INFO] 默认仅执行 preflight；确认还原点后用 -Stage bringup / airdrop / handback / all 继续。' }

# Staged stop-loss: do not evaluate later stages when an earlier one has failed.
$firstBadIdx = -1
for ($i = 0; $i -le $maxIndex -and $i -lt $results.Count; $i++) {
  if ($results[$i].Status -ne 'ok') { $firstBadIdx = $i; break }
}
if ($firstBadIdx -ge 0 -and $Stage -in @('bringup', 'airdrop', 'handback', 'all')) {
  Write-Line ''
  Write-Line "[止损] 停在阶段 $($results[$firstBadIdx].Name)（$($results[$firstBadIdx].Status)），本轮不自动重试、不强制接管网卡。"
  Write-Line '  修复一轮后再重新采集；2–3 天到不了 firmware alive / ready on channel N 即停止适配，提交脱敏日志给上游。'
}
if (($Stage -in @('handback', 'all')) -and $firstBadIdx -lt 0 -and $Stage -ne 'parse') {
  Invoke-HandbackLiveCheck
}
if ($Stage -in @('bringup', 'airdrop', 'handback', 'all', 'parse')) {
  Write-IssueChecklist $(if ($preflight) { $preflight } else { [pscustomobject]@{ Summary = [ordered]@{ mode = 'offline-log-parse'; hardware = $ExpectedHardwareId; windows = 'from log / unknown' } } }) $results $evidence
}
Write-Line ''
Write-Line '[完成] 只读验证结束；任何驱动改动与一键恢复均由人执行。'
