# Builds the Intel Wireless-AC 3168 (7000-series, 8086:24FB) probe, radio daemon
# and offline self-test into build\iwm7000radio, then stages both API 29 firmwares
# (3168-29 default, 7265D-29 optional comparison) and their license.
# Links statically against the MSVC runtime (/MT).
$ErrorActionPreference = 'Stop'
. "$PSScriptRoot\toolchain.ps1"

$repo = Split-Path $PSScriptRoot -Parent
$tools = Initialize-Toolchain
$src = Join-Path $repo 'iwm7000radio'
$fwSource = Join-Path $repo 'third_party\linux-firmware-iwm7000'
$fwFiles = 'iwlwifi-3168-29.ucode', 'iwlwifi-7265D-29.ucode', 'LICENCE.iwlwifi_firmware'
foreach ($file in $fwFiles) {
  if (-not (Test-Path -LiteralPath (Join-Path $fwSource $file) -PathType Leaf)) {
    throw "$file missing in $fwSource. Run scripts\fetch-deps.ps1 -Iwm7000Only."
  }
}
if (-not (Test-Path (Join-Path $src 'CMakeLists.txt'))) {
  throw "iwm7000radio sources missing at $src."
}

$build = Join-Path $repo 'build\iwm7000radio'
& $tools.CMake -S $src -B $build -G Ninja `
  "-DCMAKE_MAKE_PROGRAM=$($tools.Ninja)" `
  "-DCMAKE_CXX_COMPILER=$($tools.Cl)" `
  -DCMAKE_BUILD_TYPE=Release `
  -DCMAKE_MSVC_RUNTIME_LIBRARY=MultiThreaded
if ($LASTEXITCODE -ne 0) { throw "cmake configure failed ($LASTEXITCODE)" }

& $tools.CMake --build $build
if ($LASTEXITCODE -ne 0) { throw "build failed ($LASTEXITCODE)" }

$selftest = Join-Path $build 'iwm7000_selftest.exe'
if (-not (Test-Path $selftest)) { throw "expected self-test missing: $selftest" }
& $selftest --fw-dir $fwSource
if ($LASTEXITCODE -ne 0) { throw 'iwm7000 self-test failed' }

$probe = Join-Path $build 'iwm7000_probe.exe'
if (-not (Test-Path $probe)) { throw "expected probe missing: $probe" }
$radio = Join-Path $build 'nekodrop-radio-iwm7000.exe'
if (-not (Test-Path $radio)) { throw "expected daemon missing: $radio" }

$fwDest = Join-Path $build 'firmware'
New-Item -ItemType Directory -Force $fwDest | Out-Null
foreach ($file in $fwFiles) {
  Copy-Item -LiteralPath (Join-Path $fwSource $file) -Destination $fwDest -Force
}
Get-ChildItem $build -Filter *.exe | Select-Object Name, Length
