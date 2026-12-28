# Live co-op check for the generated station crates on L_Station.
# Host runs L_Station?listen; the client player copy searches each crate that the station
# generator spawns and checks its owned weapon list. Saves:
#   Saved/StationCrateSyncHostReport.txt, Saved/StationCrateSyncClientReport.txt,
#   Saved/StationCrateCheck.txt and the two logs.
param(
    [int]$ClientStartDelayMs = 14000,
    [int]$LagMs = 0,
    [int]$HostLagMs = 0,
    [int]$LossPct = 0,
    [int]$HostLossPct = 0
)
$ErrorActionPreference = "Stop"
$ProjectRoot = Split-Path -Parent $PSScriptRoot
$Cmd = "C:\Program Files\Epic Games\UE_5.8\Engine\Binaries\Win64\UnrealEditor-Cmd.exe"
$Project = Join-Path $ProjectRoot "AetherwakeEmpires.uproject"
$Saved = Join-Path $ProjectRoot "Saved"
$HostLog = Join-Path $Saved "StationCrateSyncHost.log"
$ClientLog = Join-Path $Saved "StationCrateSyncClient.log"
$HostReport = Join-Path $Saved "StationCrateSyncHostReport.txt"
$ClientReport = Join-Path $Saved "StationCrateSyncClientReport.txt"
$SummaryPath = Join-Path $Saved "StationCrateCheck.txt"

foreach ($Path in @($HostLog, $ClientLog, $HostReport, $ClientReport, $SummaryPath)) {
    Remove-Item $Path -ErrorAction SilentlyContinue
}

$HostArgs = @(
    "`"$Project`"", "`"/Game/Maps/L_Station?listen`"", "-game", "-nullrhi", "-SRStationCrateTest",
    "-port=7777", "-log", "-abslog=`"$HostLog`""
)
# Cap the headless client frame rate: without the renderer it runs about 2000 frames a
# second, which fills the engine's 96 saved-move limit and floods the log with
# "CreateSavedMove: Hit limit of 96 saved moves" warnings.
$ClientArgs = @(
    "`"$Project`"", "127.0.0.1:7777", "-game", "-nullrhi", "-ExecCmds=`"t.MaxFPS 30`"", "-SRStationCrateObserver",
    "-log", "-abslog=`"$ClientLog`""
)

if ($HostLagMs -gt 0) { $HostArgs += "-SRHostLag=$HostLagMs" }
if ($HostLossPct -gt 0) { $HostArgs += "-SRHostLoss=$HostLossPct" }
if ($LagMs -gt 0) { $ClientArgs += "-SRLag=$LagMs" }
if ($LossPct -gt 0) { $ClientArgs += "-SRLoss=$LossPct" }
Write-Host "client latency: $LagMs ms; host latency: $HostLagMs ms; client loss: $LossPct percent; host loss: $HostLossPct percent"

$Started = Get-Date
$HostProc = Start-Process -FilePath $Cmd -PassThru -ArgumentList $HostArgs
Start-Sleep -Milliseconds $ClientStartDelayMs
$ClientProc = Start-Process -FilePath $Cmd -PassThru -ArgumentList $ClientArgs

$Deadline = (Get-Date).AddSeconds(160)
while ((Get-Date) -lt $Deadline) {
    Start-Sleep -Milliseconds 500
    if ($HostProc.HasExited -and $ClientProc.HasExited) {
        break
    }
}
foreach ($Process in @($HostProc, $ClientProc)) {
    if (-not $Process.HasExited) {
        try { Stop-Process -Id $Process.Id -Force -ErrorAction SilentlyContinue } catch {}
    }
}

$HostText = if (Test-Path $HostReport) { Get-Content $HostReport -Raw } else { "" }
$ClientText = if (Test-Path $ClientReport) { Get-Content $ClientReport -Raw } else { "" }
$HostLogText = if (Test-Path $HostLog) { Get-Content $HostLog -Raw } else { "" }
$ClientLogText = if (Test-Path $ClientLog) { Get-Content $ClientLog -Raw } else { "" }

Write-Host ""
Write-Host "===== host report ====="
if ($HostText) { Write-Host $HostText } else { Write-Host "no host report" }
Write-Host "===== client report ====="
if ($ClientText) { Write-Host $ClientText } else { Write-Host "no client report" }

$Problems = New-Object System.Collections.Generic.List[string]
$Weapons = @("Bolt-Action Sniper", "Tactical Auto Shotgun")
foreach ($Pair in @(@("host", $HostText), @("client", $ClientText))) {
    $Side = $Pair[0]
    $Text = [string]$Pair[1]
    if (-not $Text) { $Problems.Add("$Side report missing"); continue }
    if ($Text -notmatch "RESULT: PASS \(7 checks, 0 failed\)") { $Problems.Add("$Side result is not PASS (7 checks, 0 failed)") }
    foreach ($Weapon in $Weapons) {
        if ($Text -notmatch [regex]::Escape($Weapon)) { $Problems.Add("$Side report does not name $Weapon") }
    }
    if ($Text -notmatch "owned 5 -> 7") { $Problems.Add("$Side report does not show owned 5 -> 7") }
}
if ($HostLogText -notmatch "\[Station\] built seed 100 .* \d+ parts") { $Problems.Add("host log has no station build line") }
if ($ClientLogText -notmatch "\[Station\] client rebuilt \d+ collision parts from replicated geometry \(seed 100,") {
    $Problems.Add("client log has no replicated station rebuild line")
}
if ($HostLagMs -gt 0 -and $HostLogText -notmatch ("\[StationCrateHost\] host link latency " + $HostLagMs + " ms:")) {
    $Problems.Add("host log did not show host latency $HostLagMs ms")
}
if ($HostLossPct -gt 0 -and $HostLogText -notmatch ("\[StationCrateHost\] host link packet loss " + $HostLossPct + " percent")) {
    $Problems.Add("host log did not show host packet loss $HostLossPct percent")
}
if ($LagMs -gt 0 -and $ClientLogText -notmatch ("\[StationCrateObserve\] client latency " + $LagMs + " ms:")) {
    $Problems.Add("client log did not show client latency $LagMs ms")
}
if ($LossPct -gt 0 -and $ClientLogText -notmatch ("\[StationCrateObserve\] client packet loss " + $LossPct + " percent")) {
    $Problems.Add("client log did not show client packet loss $LossPct percent")
}

$HostResult = if ($HostText -match "RESULT: [^\r\n]+") { $Matches[0] } else { "missing" }
$ClientResult = if ($ClientText -match "RESULT: [^\r\n]+") { $Matches[0] } else { "missing" }
$Summary = @(
    "Link: client lag $LagMs ms; host lag $HostLagMs ms; client loss $LossPct percent; host loss $HostLossPct percent",
    "Host: $HostResult",
    "Client: $ClientResult",
    "Expectation: $(if ($Problems.Count -eq 0) { 'PASS' } else { 'FAIL' })",
    "Problems: $(if ($Problems.Count -eq 0) { 'none' } else { $Problems -join '; ' })"
) -join "`n"
Write-Host ""
Write-Host $Summary
Set-Content -Path $SummaryPath -Value $Summary
if ($Problems.Count -gt 0) { exit 1 }
exit 0
