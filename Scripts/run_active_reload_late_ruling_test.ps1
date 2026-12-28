# Focused deterministic active reload late-ruling check.
# The host runs one perfect reload case with no packet loss. The server holds the replicated
# ruling sequence until after the server reload end, then publishes it. The client must see
# the reliable reload end first, cancel its bar, and apply the ruling afterwards.
# Checks:
#  - the server makes the perfect ruling and keeps it held during the reload,
#  - the server reload ends before the base reload time and refills the magazine,
#  - the ruling sequence is still held at the reload end,
#  - the server publishes the ruling after the reload end,
#  - the client sees the ruling as a late ruling with the local bar already cancelled,
#  - the client bar end check passes with a reliable reload-end receipt.
param(
    [int]$LagMs = 0,
    [int]$HostLagMs = 0,
    [int]$LossPct = 0,
    [int]$HostLossPct = 0,
    [int]$ClientStartDelayMs = 14000
)
$ProjectRoot = Split-Path -Parent $PSScriptRoot
$EngineRoot = "C:\Program Files\Epic Games\UE_5.8"
$Cmd = Join-Path $EngineRoot "Engine\Binaries\Win64\UnrealEditor-Cmd.exe"
$UBT = Join-Path $EngineRoot "Engine\Binaries\DotNET\UnrealBuildTool\UnrealBuildTool.exe"
$Project = Join-Path $ProjectRoot "AetherwakeEmpires.uproject"
$Logs = Join-Path $ProjectRoot "Saved\Logs"
$HostLog = Join-Path $Logs "ActiveReloadLateRulingHost.log"
$ClientLog = Join-Path $Logs "ActiveReloadLateRulingClient.log"
$HostReport = Join-Path $ProjectRoot "Saved\ActiveReloadLateRulingHostReport.txt"
$ClientReport = Join-Path $ProjectRoot "Saved\ActiveReloadLateRulingClientReport.txt"
$SummaryPath = Join-Path $ProjectRoot "Saved\ActiveReloadLateRulingCheck.txt"

if (-not (Test-Path $UBT) -or -not (Test-Path $Project)) {
    Write-Host "Build tool or project not found. The active reload late-ruling test did not start."
    exit 1
}

Write-Host "Building AetherwakeEmpiresEditor Win64 Development before the active reload late-ruling test"
& $UBT AetherwakeEmpiresEditor Win64 Development -project="$Project" -waitmutex -NoHotReload -NoHotReloadFromIDE
if ($LASTEXITCODE -ne 0) {
    Write-Host "Editor build failed (exit $LASTEXITCODE). The active reload late-ruling test did not start."
    exit $LASTEXITCODE
}

New-Item -ItemType Directory -Force -Path $Logs | Out-Null
Remove-Item $HostReport, $ClientReport, $HostLog, $ClientLog -ErrorAction SilentlyContinue

$ServerArgs = @(
    "`"$Project`"", "`"/Game/Maps/L_CoverTest?listen`"", "-game", "-nullrhi", "-SRNetActiveReloadTest",
    "-SRActiveReloadLateRulingTest", "-port=7777", "-log", "-abslog=`"$HostLog`""
)
if ($HostLossPct -gt 0) { $ServerArgs += "-SRHostLoss=$HostLossPct" }
if ($HostLagMs -gt 0) { $ServerArgs += "-SRHostLag=$HostLagMs" }

$ClientArgs = @(
    "`"$Project`"", "127.0.0.1:7777", "-game", "-nullrhi", "-SRNetActiveReloadObserver",
    "-SRActiveReloadLateRulingTest", "-log", "-abslog=`"$ClientLog`""
)
if ($LagMs -gt 0) { $ClientArgs += "-SRLag=$LagMs" }
if ($LossPct -gt 0) { $ClientArgs += "-SRLoss=$LossPct" }

Write-Host "client latency: $LagMs ms; host latency: $HostLagMs ms; client loss: $LossPct percent; host loss: $HostLossPct percent"
$Server = Start-Process -FilePath $Cmd -PassThru -ArgumentList $ServerArgs
Start-Sleep -Milliseconds $ClientStartDelayMs
$Client = Start-Process -FilePath $Cmd -PassThru -ArgumentList $ClientArgs

$Deadline = (Get-Date).AddSeconds(120)
while ((Get-Date) -lt $Deadline) {
    if ($Server.HasExited -and $Client.HasExited) { break }
    Start-Sleep -Seconds 1
}
foreach ($Process in @($Server, $Client)) {
    if (-not $Process.HasExited) { Stop-Process -Id $Process.Id -Force }
}

$HostLines = if (Test-Path $HostReport) { @(Get-Content $HostReport) } else { @() }
$ClientLines = if (Test-Path $ClientReport) { @(Get-Content $ClientReport) } else { @() }
$HostLogLines = if (Test-Path $HostLog) { @(Get-Content $HostLog) } else { @() }
$ClientLogLines = if (Test-Path $ClientLog) { @(Get-Content $ClientLog) } else { @() }

function Has-Line([string[]]$Lines, [string]$Pattern) {
    return @($Lines | Where-Object { $_ -match $Pattern }).Count -gt 0
}

function Get-Result([string[]]$Lines) {
    $ResultLine = @($Lines | Where-Object { $_ -match '^RESULT:\s' })
    if ($ResultLine.Count -eq 0) { return "MISSING" }
    if ($ResultLine[-1] -match '^RESULT:\s*PASS') { return "PASS" }
    if ($ResultLine[-1] -match '^RESULT:\s*FAIL') { return "FAIL" }
    return "UNKNOWN"
}

$HostResult = Get-Result $HostLines
$ClientResult = Get-Result $ClientLines
$Problems = @()

if ($HostResult -ne "PASS") { $Problems += "host report $HostResult" }
if ($ClientResult -ne "PASS") { $Problems += "client report $ClientResult" }
if (-not (Has-Line $HostLines '^RESULT:\s*PASS \(6 checks, 0 failed\)')) { $Problems += "host report was not PASS (6 checks, 0 failed)" }
if (-not (Has-Line $ClientLines '^RESULT:\s*PASS \(2 checks, 0 failed\)')) { $Problems += "client report was not PASS (2 checks, 0 failed)" }

$RequiredHost = @(
    '^PASS\s+focused late ruling sets perfect reload on server\s+outcome Perfect, total 1\.155 s \(expected 1\.155 s\), multiplier 1\.25 \(expected 1\.25\)',
    '^PASS\s+focused server holds the ruling during the reload\s+outcome seq \d+, baseline \d+, server reload still active 1',
    '^PASS\s+focused late ruling reload ends before the base reload time\s+actual \d+\.\d+ s, perfect total 1\.155 s, base 2\.100 s',
    '^PASS\s+focused late ruling reload refills the magazine\s+ammo 30 / 30',
    '^PASS\s+focused server ruling is still held at the reload end\s+outcome seq \d+, baseline \d+, reloading 0',
    '^PASS\s+focused server delivers the ruling after the reload end\s+published 1, outcome seq \d+ \(expected \d+\), \d+\.\d+ s after the server reload end, reloading 0'
)
$RequiredClient = @(
    '^PASS\s+client reload bar matches server after perfect press\s+late ruling outcome Perfect \(expected Perfect\), server total 1\.155 s, server remaining 0\.000 s, local bar cancelled at server end \(phase 0, bar remaining 0\.000 s, reloading 0\), local press \d+\.\d+ s, predicted .*',
    '^PASS\s+client reload bar ends with the server reload after perfect press\s+server remaining 0\.000 s, client bar remaining 0\.000 s \(gap 0\.000 s, limit 0\.050 s\), local bar cancelled by reliable reload end \(phase 0, end remaining 0\.000 s, reloading 0, end receipts [1-9]\d*\), local bar ended \d+\.\d+ s after outcome'
)

foreach ($Pattern in $RequiredHost) {
    if (-not (Has-Line $HostLines $Pattern)) { $Problems += "missing host check: $Pattern" }
}
foreach ($Pattern in $RequiredClient) {
    if (-not (Has-Line $ClientLines $Pattern)) { $Problems += "missing client check: $Pattern" }
}

if ($HostLagMs -gt 0 -and -not (Has-Line $HostLogLines ("\[ActiveReloadHost\] host link latency " + $HostLagMs + " ms:"))) {
    $Problems += "host log did not show host latency $HostLagMs ms"
}
if ($LagMs -gt 0 -and -not (Has-Line $ClientLogLines ("\[ActiveReloadObserve\] client latency " + $LagMs + " ms:"))) {
    $Problems += "client log did not show client latency $LagMs ms"
}
if ($HostLossPct -gt 0 -and -not (Has-Line $HostLogLines ("\[ActiveReloadHost\] host link packet loss " + $HostLossPct + " percent"))) {
    $Problems += "host log did not show host packet loss $HostLossPct percent"
}
if ($LossPct -gt 0 -and -not (Has-Line $ClientLogLines ("\[ActiveReloadObserve\] client packet loss " + $LossPct + " percent"))) {
    $Problems += "client log did not show client packet loss $LossPct percent"
}
if (-not (Has-Line $HostLogLines 'held active reload ruling seq \d+ published after the server reload end')) {
    $Problems += "host log did not show the held ruling was published after the server reload end"
}
if (-not (Has-Line $ClientLogLines 'Late active reload outcome seq \d+ applied after the server reload end')) {
    $Problems += "client log did not show the ruling was applied after the server reload end"
}
if (-not (Has-Line $ClientLogLines 'Reliable reload end \d+ applied')) {
    $Problems += "client log did not show the reliable reload end was applied"
}

Write-Host ""
Write-Host "=== host report ==="
if ($HostLines.Count -gt 0) { $HostLines | Write-Host } else { Write-Host "no host report" }
Write-Host ""
Write-Host "=== client report ==="
if ($ClientLines.Count -gt 0) { $ClientLines | Write-Host } else { Write-Host "no client report" }

$Saved = @()
foreach ($Pair in @(
    @{ Src = $HostReport; Dst = Join-Path $ProjectRoot "Saved\ActiveReloadLateRulingCheck_HostReport.txt" },
    @{ Src = $ClientReport; Dst = Join-Path $ProjectRoot "Saved\ActiveReloadLateRulingCheck_ClientReport.txt" },
    @{ Src = $HostLog; Dst = Join-Path $ProjectRoot "Saved\ActiveReloadLateRulingCheck_Host.log" },
    @{ Src = $ClientLog; Dst = Join-Path $ProjectRoot "Saved\ActiveReloadLateRulingCheck_Client.log" }
)) {
    if (Test-Path $Pair.Src) {
        Copy-Item $Pair.Src $Pair.Dst -Force
        $Saved += $Pair.Dst
    }
}

$Ok = $Problems.Count -eq 0
$Summary = @(
    "Focused deterministic two-player active reload late-ruling test",
    "client lag: $LagMs ms; host lag: $HostLagMs ms; client loss: $LossPct percent; host loss: $HostLossPct percent",
    "host result: $HostResult; client result: $ClientResult; expectation: $(if ($Ok) { 'PASS' } else { 'FAIL' })",
    "checked: server holds the ruling during the reload and publishes it after the server reload end, server reload ends early with full magazine, client applies the ruling as a late ruling after the reliable reload end cancelled its bar",
    ""
)
if ($Ok) {
    $Summary += "problems: none"
} else {
    $Summary += "problems:"
    $Problems | ForEach-Object { $Summary += "  $_" }
}
$Summary += ""
$Summary += "saved files:"
$Saved | ForEach-Object { $Summary += "  $_" }
$Summary | Set-Content -Path $SummaryPath -Encoding ASCII
Write-Host ""
Write-Host ($Summary -join "`n")
Write-Host "summary written to $SummaryPath"
if (-not $Ok) { exit 1 }
Write-Host "script exit status: 0"
exit 0
