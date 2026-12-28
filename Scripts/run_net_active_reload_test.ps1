# Focused two-player active reload check.
# The host runs three reload cases with real R key input from the client at 150 ms lag and
# packet loss: an early press, a late press and a perfect press.
# Checks:
#  - early and late presses get the miss penalty on the server,
#  - a perfect press shortens the server reload,
#  - the damage bonus applies to the next shot,
#  - the client reload bar matches the server total, remaining and progress,
#  - the client reload bar is cancelled by the reliable server reload end.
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
$HostLog = Join-Path $Logs "NetActiveReloadHost.log"
$ClientLog = Join-Path $Logs "NetActiveReloadClient.log"
$HostReport = Join-Path $ProjectRoot "Saved\NetActiveReloadHostReport.txt"
$ClientReport = Join-Path $ProjectRoot "Saved\NetActiveReloadClientReport.txt"
$SummaryPath = Join-Path $ProjectRoot "Saved\NetActiveReloadCheck.txt"

if (-not (Test-Path $UBT) -or -not (Test-Path $Project)) {
    Write-Host "Build tool or project not found. The active reload test did not start."
    exit 1
}

Write-Host "Building AetherwakeEmpiresEditor Win64 Development before the active reload test"
& $UBT AetherwakeEmpiresEditor Win64 Development -project="$Project" -waitmutex -NoHotReload -NoHotReloadFromIDE
if ($LASTEXITCODE -ne 0) {
    Write-Host "Editor build failed (exit $LASTEXITCODE). The active reload test did not start."
    exit $LASTEXITCODE
}

New-Item -ItemType Directory -Force -Path $Logs | Out-Null
Remove-Item $HostReport, $ClientReport, $HostLog, $ClientLog -ErrorAction SilentlyContinue

$ServerArgs = @(
    "`"$Project`"", "`"/Game/Maps/L_CoverTest?listen`"", "-game", "-nullrhi", "-SRNetActiveReloadTest",
    "-port=7777", "-log", "-abslog=`"$HostLog`""
)
if ($HostLossPct -gt 0) { $ServerArgs += "-SRHostLoss=$HostLossPct" }
if ($HostLagMs -gt 0) { $ServerArgs += "-SRHostLag=$HostLagMs" }

$ClientArgs = @(
    "`"$Project`"", "127.0.0.1:7777", "-game", "-nullrhi", "-SRNetActiveReloadObserver",
    "-log", "-abslog=`"$ClientLog`""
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
if (-not (Has-Line $HostLines '^RESULT:\s*PASS \(13 checks, 0 failed\)')) { $Problems += "host report was not PASS (13 checks, 0 failed)" }
if (-not (Has-Line $ClientLines '^RESULT:\s*PASS \(6 checks, 0 failed\)')) { $Problems += "client report was not PASS (6 checks, 0 failed)" }

$RequiredHost = @(
    '^PASS\s+early press gets miss penalty\s+outcome Miss, server elapsed .*total 2\.500 s, multiplier 1\.00',
    '^PASS\s+early press sets miss reload time on server\s+total 2\.500 s \(expected 2\.500 s = base 2\.100 \+ penalty 0\.400\), damage multiplier 1\.00',
    '^PASS\s+early press reload lasts miss duration on server\s+actual 2\.\d+ s, expected 2\.500 s',
    '^PASS\s+early press reload refills the magazine\s+ammo 30 / 30',
    '^PASS\s+late press gets miss penalty\s+outcome Miss, server elapsed .*total 2\.500 s, multiplier 1\.00',
    '^PASS\s+late press sets miss reload time on server\s+total 2\.500 s \(expected 2\.500 s = base 2\.100 \+ penalty 0\.400\), damage multiplier 1\.00',
    '^PASS\s+late press reload lasts miss duration on server\s+actual 2\.\d+ s, expected 2\.500 s',
    '^PASS\s+late press reload refills the magazine\s+ammo 30 / 30',
    '^PASS\s+perfect press gets perfect ruling\s+outcome Perfect, server elapsed .*total 1\.155 s, remaining .*multiplier 1\.25',
    '^PASS\s+perfect ruling sets short reload and damage bonus\s+total 1\.155 s \(expected 1\.155 s\), damage multiplier 1\.25 \(expected 1\.25\)',
    '^PASS\s+perfect press shortens the server reload\s+actual \d+\.\d+ s, perfect total 1\.155 s, base 2\.100 s, miss 2\.500 s',
    '^PASS\s+perfect reload is shorter than both miss reloads\s+early 2\.\d+ s, late 2\.\d+ s, perfect \d+\.\d+ s',
    '^PASS\s+perfect reload damage bonus applies to the next shot\s+health .*damage dealt 27\.5\d*, expected 27\.50 \(22\.00 x 1\.25\), multiplier before 1\.25 after 1\.00, ammo 30 to 29'
)
$RequiredClient = @(
    '^PASS\s+client reload bar matches server after early press\s+(?:outcome Miss \(expected Miss\), server total 2\.500 s, client bar duration 2\.500 s \(limit diff 0\.010\), server remaining .*client bar remaining .*\(limit diff 0\.050\), server progress .*client progress .*\(limit diff 0\.080\).*|late ruling outcome Miss \(expected Miss\), server total 2\.500 s, server remaining 0\.000 s, local bar cancelled at server end \(phase 0, bar remaining 0\.000 s, reloading 0\), local press \d+\.\d+ s, predicted .*)',
    '^PASS\s+client reload bar ends with the server reload after early press\s+server remaining \d+\.\d+ s, client bar remaining \d+\.\d+ s \(gap \d+\.\d+ s, limit 0\.050 s\), local bar cancelled by reliable reload end \(phase 0, end remaining 0\.000 s, reloading 0, end receipts [1-9]\d*\), local bar ended \d+\.\d+ s after outcome',
    '^PASS\s+client reload bar matches server after late press\s+(?:outcome Miss \(expected Miss\), server total 2\.500 s, client bar duration 2\.500 s \(limit diff 0\.010\), server remaining .*client bar remaining .*\(limit diff 0\.050\), server progress .*client progress .*\(limit diff 0\.080\).*|late ruling outcome Miss \(expected Miss\), server total 2\.500 s, server remaining 0\.000 s, local bar cancelled at server end \(phase 0, bar remaining 0\.000 s, reloading 0\), local press \d+\.\d+ s, predicted .*)',
    '^PASS\s+client reload bar ends with the server reload after late press\s+server remaining \d+\.\d+ s, client bar remaining \d+\.\d+ s \(gap \d+\.\d+ s, limit 0\.050 s\), local bar cancelled by reliable reload end \(phase 0, end remaining 0\.000 s, reloading 0, end receipts [1-9]\d*\), local bar ended \d+\.\d+ s after outcome',
    '^PASS\s+client reload bar matches server after perfect press\s+(?:outcome Perfect \(expected Perfect\), server total 1\.155 s, client bar duration 1\.155 s \(limit diff 0\.010\), server remaining .*client bar remaining .*\(limit diff 0\.050\), server progress .*client progress .*\(limit diff 0\.080\).*|late ruling outcome Perfect \(expected Perfect\), server total 1\.155 s, server remaining 0\.000 s, local bar cancelled at server end \(phase 0, bar remaining 0\.000 s, reloading 0\), local press \d+\.\d+ s, predicted .*)',
    '^PASS\s+client reload bar ends with the server reload after perfect press\s+server remaining \d+\.\d+ s, client bar remaining \d+\.\d+ s \(gap \d+\.\d+ s, limit 0\.050 s\), local bar cancelled by reliable reload end \(phase 0, end remaining 0\.000 s, reloading 0, end receipts [1-9]\d*\), local bar ended \d+\.\d+ s after outcome'
)

foreach ($Pattern in $RequiredHost) {
    if (-not (Has-Line $HostLines $Pattern)) { $Problems += "missing host check: $Pattern" }
}
foreach ($Pattern in $RequiredClient) {
    if (-not (Has-Line $ClientLines $Pattern)) { $Problems += "missing client check: $Pattern" }
}

if ($HostLossPct -gt 0 -and -not (Has-Line $HostLogLines ("\[ActiveReloadHost\] host link packet loss " + $HostLossPct + " percent"))) {
    $Problems += "host log did not show host packet loss $HostLossPct percent"
}
if ($HostLagMs -gt 0 -and -not (Has-Line $HostLogLines ("\[ActiveReloadHost\] host link latency " + $HostLagMs + " ms:"))) {
    $Problems += "host log did not show host latency $HostLagMs ms"
}
if ($LagMs -gt 0 -and -not (Has-Line $ClientLogLines ("\[ActiveReloadObserve\] client latency " + $LagMs + " ms:"))) {
    $Problems += "client log did not show client latency $LagMs ms"
}
if ($LossPct -gt 0 -and -not (Has-Line $ClientLogLines ("\[ActiveReloadObserve\] client packet loss " + $LossPct + " percent"))) {
    $Problems += "client log did not show client packet loss $LossPct percent"
}

Write-Host ""
Write-Host "=== host report ==="
if ($HostLines.Count -gt 0) { $HostLines | Write-Host } else { Write-Host "no host report" }
Write-Host ""
Write-Host "=== client report ==="
if ($ClientLines.Count -gt 0) { $ClientLines | Write-Host } else { Write-Host "no client report" }

$Saved = @()
foreach ($Pair in @(
    @{ Src = $HostReport; Dst = Join-Path $ProjectRoot "Saved\NetActiveReloadCheck_HostReport.txt" },
    @{ Src = $ClientReport; Dst = Join-Path $ProjectRoot "Saved\NetActiveReloadCheck_ClientReport.txt" },
    @{ Src = $HostLog; Dst = Join-Path $ProjectRoot "Saved\NetActiveReloadCheck_Host.log" },
    @{ Src = $ClientLog; Dst = Join-Path $ProjectRoot "Saved\NetActiveReloadCheck_Client.log" }
)) {
    if (Test-Path $Pair.Src) {
        Copy-Item $Pair.Src $Pair.Dst -Force
        $Saved += $Pair.Dst
    }
}

$Ok = $Problems.Count -eq 0
$Summary = @(
    "Focused two-player active reload test",
    "client lag: $LagMs ms; host lag: $HostLagMs ms; client loss: $LossPct percent; host loss: $HostLossPct percent",
    "host result: $HostResult; client result: $ClientResult; expectation: $(if ($Ok) { 'PASS' } else { 'FAIL' })",
    "checked: early/late miss penalty, perfect shortens server reload, perfect damage bonus, client bar matches server duration/remaining/progress, client bar cancelled by reliable server reload end",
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
Write-Host $Summary -join "`n"
Write-Host "summary written to $SummaryPath"
if (-not $Ok) { exit 1 }
Write-Host "script exit status: 0"
exit 0
