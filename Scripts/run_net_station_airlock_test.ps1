# Live co-op check for the airlock blast doors on L_Station.
# Host runs L_Station?listen; the host harness keeps its own Marine away from the door, puts the
# client Marine next to the door and checks that the door opens for the client pawn, then closes
# again when the client Marine leaves. The client observer checks the replicated door pose and
# pawn collision on its own copy. Saves:
#   Saved/StationAirlockSyncHostReport.txt, Saved/StationAirlockSyncClientReport.txt,
#   Saved/StationAirlockCheck.txt and the two logs.
param(
    [int]$ClientStartDelayMs = 12000,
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
$HostLog = Join-Path $Saved "StationAirlockHost.log"
$ClientLog = Join-Path $Saved "StationAirlockClient.log"
$HostReport = Join-Path $Saved "StationAirlockSyncHostReport.txt"
$ClientReport = Join-Path $Saved "StationAirlockSyncClientReport.txt"
$SummaryPath = Join-Path $Saved "StationAirlockCheck.txt"

foreach ($Path in @($HostLog, $ClientLog, $HostReport, $ClientReport, $SummaryPath)) {
    Remove-Item $Path -ErrorAction SilentlyContinue
}

$HostArgs = @(
    "`"$Project`"", "`"/Game/Maps/L_Station?listen`"", "-game", "-nullrhi", "-SRStationAirlockTest",
    "-port=7777", "-log", "-abslog=`"$HostLog`""
)
# Cap the headless client frame rate: without the renderer it runs about 2000 frames a
# second, which fills the engine's 96 saved-move limit and floods the log with
# "CreateSavedMove: Hit limit of 96 saved moves" warnings.
$ClientArgs = @(
    "`"$Project`"", "127.0.0.1:7777", "-game", "-nullrhi", "-ExecCmds=`"t.MaxFPS 30`"", "-SRStationAirlockObserver",
    "-log", "-abslog=`"$ClientLog`""
)
# The host harness reads -SRHostLag / -SRHostLoss and the client observer reads -SRLag / -SRLoss.
if ($HostLossPct -gt 0) { $HostArgs += "-SRHostLoss=$HostLossPct" }
if ($HostLagMs -gt 0) { $HostArgs += "-SRHostLag=$HostLagMs" }
if ($LossPct -gt 0) { $ClientArgs += "-SRLoss=$LossPct" }
if ($LagMs -gt 0) { $ClientArgs += "-SRLag=$LagMs" }

Write-Host "client latency: $LagMs ms; host latency: $HostLagMs ms; client loss: $LossPct percent; host loss: $HostLossPct percent"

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
$Expected = @(
    @("host", $HostText, @(
        "airlock door stays closed while the client Marine is away",
        "host opens the airlock door for the client Marine",
        "host closes the airlock door when the client Marine leaves")),
    @("client", $ClientText, @(
        "client has the replicated airlock blast door",
        "closed blast door blocks pawns on the client copy",
        "client door is raised and no longer blocks pawns",
        "client door lowers and blocks pawns again"))
)
foreach ($Entry in $Expected) {
    $Side = $Entry[0]
    $Text = [string]$Entry[1]
    if (-not $Text) { $Problems.Add("$Side report missing"); continue }
    if ($Text -notmatch "RESULT: PASS \(\d+ checks, 0 failed\)") { $Problems.Add("$Side result is not PASS") }
    foreach ($Step in $Entry[2]) {
        if ($Text -notmatch ("PASS\s+" + [regex]::Escape($Step))) { $Problems.Add("$Side report has no PASS for '$Step'") }
    }
}
if ($HostLogText -notmatch "\[Station\] built seed 100 .* \d+ parts") { $Problems.Add("host log has no station build line") }
if ($ClientLogText -notmatch "\[Station\] client rebuilt \d+ collision parts from replicated geometry \(seed 100,") {
    $Problems.Add("client log has no replicated station rebuild line")
}
if ($HostLagMs -gt 0 -and $HostLogText -notmatch ("\[StationAirlockHost\] host link latency " + $HostLagMs + " ms:")) {
    $Problems.Add("host log did not show host latency $HostLagMs ms")
}
if ($HostLossPct -gt 0 -and $HostLogText -notmatch ("\[StationAirlockHost\] host link packet loss " + $HostLossPct + " percent")) {
    $Problems.Add("host log did not show host packet loss $HostLossPct percent")
}
if ($LagMs -gt 0 -and $ClientLogText -notmatch ("\[StationAirlockObserve\] client latency " + $LagMs + " ms:")) {
    $Problems.Add("client log did not show client latency $LagMs ms")
}
if ($LossPct -gt 0 -and $ClientLogText -notmatch ("\[StationAirlockObserve\] client packet loss " + $LossPct + " percent")) {
    $Problems.Add("client log did not show client packet loss $LossPct percent")
}

$HostResult = if ($HostText -match "RESULT: [^\r\n]+") { $Matches[0] } else { "missing" }
$ClientResult = if ($ClientText -match "RESULT: [^\r\n]+") { $Matches[0] } else { "missing" }
$Summary = @(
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
