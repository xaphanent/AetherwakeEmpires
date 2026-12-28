# Focused two-player active reload clock check.
# The host runs three reload cases with one-way lag on both links: an early misleading
# report, a boundary misleading report, and a deterministic late-ruling perfect press.
# In the late-ruling case the server holds the ruling until the client acknowledges the
# reliable reload end, then publishes it late. The client reload bar must already be
# cancelled by that end, so the late-ruling check does not depend on random packet loss.
# Checks:
#  - the links have real delay,
#  - both misleading reports follow the server reload clock and still rule Miss,
#  - the server ignores the second press and the miss reloads last the miss duration,
#  - the late-ruling perfect press is held until after the reload end,
#  - the server reload refills the magazine,
#  - the client reload bar matches the replicated remaining time,
#  - the client reload bar is cancelled by the reliable server reload end,
#  - the late-ruling check always exercises the late-ruling client branch.
param(
    [int]$LagMs = 150,
    [int]$HostLagMs = 150,
    [int]$LossPct = 30,
    [int]$HostLossPct = 30,
    [int]$ClientStartDelayMs = 14000
)
$ProjectRoot = Split-Path -Parent $PSScriptRoot
$EngineRoot = "C:\Program Files\Epic Games\UE_5.8"
$Cmd = Join-Path $EngineRoot "Engine\Binaries\Win64\UnrealEditor-Cmd.exe"
$UBT = Join-Path $EngineRoot "Engine\Binaries\DotNET\UnrealBuildTool\UnrealBuildTool.exe"
$Project = Join-Path $ProjectRoot "AetherwakeEmpires.uproject"
$Logs = Join-Path $ProjectRoot "Saved\Logs"
$HostLog = Join-Path $Logs "ActiveReloadClockHost.log"
$ClientLog = Join-Path $Logs "ActiveReloadClockClient.log"
$HostReport = Join-Path $ProjectRoot "Saved\ActiveReloadClockHostReport.txt"
$ClientReport = Join-Path $ProjectRoot "Saved\ActiveReloadClockClientReport.txt"
$SummaryPath = Join-Path $ProjectRoot "Saved\ActiveReloadClockCheck.txt"

if (-not (Test-Path $UBT) -or -not (Test-Path $Project)) {
    Write-Host "Build tool or project not found. The active reload clock test did not start."
    exit 1
}

Write-Host "Building AetherwakeEmpiresEditor Win64 Development before the active reload clock test"
& $UBT AetherwakeEmpiresEditor Win64 Development -project="$Project" -waitmutex -NoHotReload -NoHotReloadFromIDE
if ($LASTEXITCODE -ne 0) {
    Write-Host "Editor build failed (exit $LASTEXITCODE). The active reload clock test did not start."
    exit $LASTEXITCODE
}

New-Item -ItemType Directory -Force -Path $Logs | Out-Null
Remove-Item $HostReport, $ClientReport, $HostLog, $ClientLog -ErrorAction SilentlyContinue

$ServerArgs = @(
    "`"$Project`"", "`"/Game/Maps/L_CoverTest?listen`"", "-game", "-nullrhi", "-SRNetActiveReloadTest",
    "-SRActiveReloadClockTest", "-port=7777", "-log", "-abslog=`"$HostLog`""
)
if ($HostLossPct -gt 0) { $ServerArgs += "-SRHostLoss=$HostLossPct" }
if ($HostLagMs -gt 0) { $ServerArgs += "-SRHostLag=$HostLagMs" }

$ClientArgs = @(
    "`"$Project`"", "127.0.0.1:7777", "-game", "-nullrhi", "-SRNetActiveReloadObserver",
    "-SRActiveReloadClockTest", "-log", "-abslog=`"$ClientLog`""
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
if (-not (Has-Line $HostLines '^RESULT:\s*PASS \(21 checks, 0 failed\)')) { $Problems += "host report was not PASS (21 checks, 0 failed)" }
if (-not (Has-Line $ClientLines '^RESULT:\s*PASS \(6 checks, 0 failed\)')) { $Problems += "client report was not PASS (6 checks, 0 failed)" }

$RequiredHost = @(
    '^PASS\s+focused link has one-way delay\s+round-trip ping \d+ ms, server elapsed \d+\.\d+ s',
    '^PASS\s+focused server ruling uses server elapsed, not misleading report\s+outcome Miss, server elapsed \d+\.\d+ s, window \[0\.945, 1\.065\] s \+/- \d+\.\d+ s, client reported 1\.000 s \(would be Perfect\)',
    '^PASS\s+focused ruling sets miss reload time on server\s+outcome Miss, total 2\.500 s \(expected 2\.500 s\), remaining \d+\.\d+ s, multiplier 1\.00 \(expected 1\.00\)',
    '^PASS\s+second press is ignored by the server\s+outcome seq \d+ to \d+, outcome Miss to Miss, duration 2\.500 to 2\.500 s, multiplier 1\.00 to 1\.00, second report 0\.990 s',
    '^PASS\s+focused reload lasts miss duration on server\s+actual 2\.\d+ s, expected 2\.500 s \(base 2\.100 \+ penalty 0\.400\), margin 0\.15 s',
    '^PASS\s+focused reload refills the magazine\s+ammo 30 / 30',
    '^PASS\s+focused boundary link has one-way delay\s+round-trip ping \d+ ms, server elapsed \d+\.\d+ s',
    '^PASS\s+focused boundary report would be Perfect if trusted\s+reported \d+\.\d+ s, perfect window \[0\.795, 1\.215\] s \+/- \d+\.\d+ s',
    '^PASS\s+focused boundary report sits just inside the 0\.60 s shift\s+reported \d+\.\d+ s, server elapsed \d+\.\d+ s, shift 0\.590 s \(limit 0\.600 s\)',
    '^PASS\s+focused boundary misleading report does not flip Miss to Perfect\s+outcome Miss, server elapsed \d+\.\d+ s \(Miss before 0\.795 s\), reported \d+\.\d+ s \(would be Perfect\)',
    '^PASS\s+focused late ruling link has one-way delay\s+round-trip ping \d+ ms, server elapsed \d+\.\d+ s',
    '^PASS\s+focused clock late ruling uses the server clock\s+outcome Perfect, server elapsed \d+\.\d+ s, window \[0\.945, 1\.065\] s \+/- \d+\.\d+ s',
    '^PASS\s+focused clock late ruling holds the ruling during the reload\s+outcome Perfect, outcome seq \d+ \(baseline \d+\), server reload still active 1, \d+\.\d+ s after the server reload start',
    '^PASS\s+focused clock late ruling sets perfect reload on server\s+outcome Perfect, total 1\.155 s \(expected 1\.155 s\), remaining \d+\.\d+ s, multiplier 1\.25 \(expected 1\.25\)',
    '^PASS\s+focused clock late ruling shortens the server reload\s+actual \d+\.\d+ s, perfect total 1\.155 s, base 2\.100 s',
    '^PASS\s+focused clock late ruling is still held at the reload end\s+outcome seq \d+ \(baseline \d+\), reloading 0, actual \d+\.\d+ s',
    '^PASS\s+focused server delivers the clock late ruling after the reload end\s+published 1, outcome seq \d+ \(expected \d+\), \d+\.\d+ s after the server reload end, reloading 0, client reload end ack seq \d+ \(server reload seq \d+\)'
)
$RequiredClient = @(
    '^PASS\s+focused client reload bar matches replicated remaining time\s+(?:outcome Miss, replicated remaining \d+\.\d+ s, client bar remaining \d+\.\d+ s \(gap \d+\.\d+ s, limit 0\.050 s\), server total 2\.500 s, client duration 2\.500 s \(limit diff 0\.010 s\), server progress \d+\.\d+, client progress \d+\.\d+ \(gap \d+\.\d+, limit 0\.080\), misleading report 1\.000 s ignored, second press 0\.990 s sent|late ruling outcome Miss, server total 2\.500 s, server remaining 0\.000 s, local bar cancelled at server end \(phase 0, bar remaining 0\.000 s, reloading 0\), misleading report 1\.000 s ignored, second press 0\.990 s sent)',
    '^PASS\s+focused client reload bar ends with replicated reload\s+server remaining \d+\.\d+ s, client bar remaining \d+\.\d+ s \(gap \d+\.\d+ s, limit 0\.050 s\), local bar cancelled by reliable reload end \(phase 0, end remaining 0\.000 s, reloading 0, end receipts [1-9]\d*\), local bar ended \d+\.\d+ s after outcome',
    '^PASS\s+client reload bar matches server after boundary press\s+(?:outcome Miss \(expected Miss\), server total 2\.500 s, client bar duration 2\.500 s \(limit diff 0\.010\), server remaining \d+\.\d+ s, client bar remaining \d+\.\d+ s \(limit diff 0\.050\), server progress \d+\.\d+, client progress \d+\.\d+ \(limit diff 0\.080\), local press -?\d+\.\d+ s, predicted Miss|late ruling outcome Miss \(expected Miss\), server total 2\.500 s, server remaining 0\.000 s, local bar cancelled at server end \(phase 0, bar remaining 0\.000 s, reloading 0\), local press -?\d+\.\d+ s, predicted Miss)',
    '^PASS\s+client reload bar ends with the server reload after boundary press\s+server remaining \d+\.\d+ s, client bar remaining \d+\.\d+ s \(gap \d+\.\d+ s, limit 0\.050 s\), local bar cancelled by reliable reload end \(phase 0, end remaining 0\.000 s, reloading 0, end receipts [1-9]\d*\), local bar ended \d+\.\d+ s after outcome',
    '^PASS\s+client reload bar matches server after clock late ruling press\s+late ruling outcome Perfect \(expected Perfect\), server total 1\.155 s, server remaining 0\.000 s, local bar cancelled at server end \(phase 0, bar remaining 0\.000 s, reloading 0\), local press \d+\.\d+ s, predicted .*',
    '^PASS\s+client reload bar ends with the server reload after clock late ruling press\s+server remaining 0\.000 s, client bar remaining 0\.000 s \(gap 0\.000 s, limit 0\.050 s\), local bar cancelled by reliable reload end \(phase 0, end remaining 0\.000 s, reloading 0, end receipts [1-9]\d*\), local bar ended \d+\.\d+ s after outcome'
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
if (-not (Has-Line $HostLogLines 'reported 1\.000 s \(ignored\)')) {
    $Problems += "host log did not show the misleading 1.000 s report was ignored"
}
if (-not (Has-Line $HostLogLines '\[ActiveReloadHost\] focused boundary misleading report \d+\.\d+ s sent at server \d+\.\d+ s \(shift 0\.590 s, just inside 0\.600 s\)')) {
    $Problems += "host log did not show the boundary misleading report just inside the 0.60 s shift"
}
if (-not (Has-Line $ClientLogLines 'case clock focused misleading report 1\.000 s sent at local')) {
    $Problems += "client log did not show the misleading 1.000 s report was sent"
}
if (-not (Has-Line $ClientLogLines 'case clock focused second press 0\.990 s sent after replicated ruling')) {
    $Problems += "client log did not show the second press was sent"
}
if (-not (Has-Line $HostLogLines '\[ActiveReloadHost\] focused clock late ruling published=1 outcome seq \d+ at \d+\.\d+ s, \d+\.\d+ s after the server reload end, reloading 0, client reload end ack seq \d+ \(server reload seq \d+\)')) {
    $Problems += "host log did not show the deterministic clock late ruling was published after the reload end"
}
if (-not (Has-Line $ClientLogLines 'case clock late ruling R pressed at local \d+\.\d+ s, outcome baseline \d+')) {
    $Problems += "client log did not show the late ruling perfect R press"
}
if (-not (Has-Line $ClientLogLines 'case clock late ruling acknowledged reliable reload end seq \d+, receipts [1-9]\d*')) {
    $Problems += "client log did not show the late ruling reload end acknowledgement"
}

Write-Host ""
Write-Host "=== host report ==="
if ($HostLines.Count -gt 0) { $HostLines | Write-Host } else { Write-Host "no host report" }
Write-Host ""
Write-Host "=== client report ==="
if ($ClientLines.Count -gt 0) { $ClientLines | Write-Host } else { Write-Host "no client report" }

$Saved = @()
foreach ($Pair in @(
    @{ Src = $HostReport; Dst = Join-Path $ProjectRoot "Saved\ActiveReloadClockCheck_HostReport.txt" },
    @{ Src = $ClientReport; Dst = Join-Path $ProjectRoot "Saved\ActiveReloadClockCheck_ClientReport.txt" },
    @{ Src = $HostLog; Dst = Join-Path $ProjectRoot "Saved\ActiveReloadClockCheck_Host.log" },
    @{ Src = $ClientLog; Dst = Join-Path $ProjectRoot "Saved\ActiveReloadClockCheck_Client.log" }
)) {
    if (Test-Path $Pair.Src) {
        Copy-Item $Pair.Src $Pair.Dst -Force
        $Saved += $Pair.Dst
    }
}

$Ok = $Problems.Count -eq 0
$Summary = @(
    "Focused two-player active reload clock test",
    "client lag: $LagMs ms; host lag: $HostLagMs ms; client loss: $LossPct percent; host loss: $HostLossPct percent",
    "host result: $HostResult; client result: $ClientResult; expectation: $(if ($Ok) { 'PASS' } else { 'FAIL' })",
    "checked: one-way delay active, server ruling uses server elapsed only and ignores a misleading 1.000 s report and a boundary report just inside the old 0.60 s shift, server ignores a second press, client bar matches replicated remaining time and is cancelled by the reliable server reload end, and a deterministic held late ruling proves the client late-ruling branch without random packet loss",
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
