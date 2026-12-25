# Live co-op check for the airlock blast door on L_Station where the client player walks.
# Host runs L_Station?listen and keeps its own Marine in the Bridge away from the door. The client
# player walks from its Bridge start point to the blast door and checks that its own copy of the
# door opens and plays the open cue, then walks away and checks the door closes and plays the close
# cue. The host also checks its own cues and publishes its observed door state and cue counts; the
# client report compares its own state and cue counts against the host values. Saves:
#   Saved/StationDoorWalkHostReport.txt, Saved/StationDoorWalkClientReport.txt,
#   Saved/StationDoorWalkCheck.txt and the two logs.
param(
    [int]$ClientStartDelayMs = 14000
)
$ErrorActionPreference = "Stop"
$ProjectRoot = Split-Path -Parent $PSScriptRoot
$Cmd = "C:\Program Files\Epic Games\UE_5.8\Engine\Binaries\Win64\UnrealEditor-Cmd.exe"
$Project = Join-Path $ProjectRoot "AetherwakeEmpires.uproject"
$Saved = Join-Path $ProjectRoot "Saved"
$HostLog = Join-Path $Saved "StationDoorWalkHost.log"
$ClientLog = Join-Path $Saved "StationDoorWalkClient.log"
$HostReport = Join-Path $Saved "StationDoorWalkHostReport.txt"
$ClientReport = Join-Path $Saved "StationDoorWalkClientReport.txt"
$SummaryPath = Join-Path $Saved "StationDoorWalkCheck.txt"

foreach ($Path in @($HostLog, $ClientLog, $HostReport, $ClientReport, $SummaryPath)) {
    Remove-Item $Path -ErrorAction SilentlyContinue
}

$HostArgs = @(
    "`"$Project`"", "`"/Game/Maps/L_Station?listen`"", "-game", "-nullrhi", "-SRStationDoorWalkTest",
    "-port=7777", "-log", "-abslog=`"$HostLog`""
)
# Cap the headless client frame rate: without the renderer it runs about 2000 frames a
# second, which fills the engine's 96 saved-move limit and floods the log with
# "CreateSavedMove: Hit limit of 96 saved moves" warnings.
$ClientArgs = @(
    "`"$Project`"", "127.0.0.1:7777", "-game", "-nullrhi", "-ExecCmds=`"t.MaxFPS 30`"", "-SRStationDoorWalkObserver",
    "-log", "-abslog=`"$ClientLog`""
)

$HostProc = Start-Process -FilePath $Cmd -PassThru -ArgumentList $HostArgs
Start-Sleep -Milliseconds $ClientStartDelayMs
$ClientProc = Start-Process -FilePath $Cmd -PassThru -ArgumentList $ClientArgs

$Deadline = (Get-Date).AddSeconds(220)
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
        "client starts in the Bridge with the airlock door closed",
        "host opens the airlock door while the client walks to it",
        "host plays the airlock open cue",
        "host closes the airlock door when the client walks away",
        "host plays the airlock close cue")),
    @("client", $ClientText, @(
        "client Marine starts in the Bridge with the blast door closed",
        "client Marine walks up to the airlock blast door",
        "client copy opens the blast door and raises the slab",
        "client plays the airlock open cue",
        "client door and open cue match the host",
        "client Marine walks away from the blast door",
        "client copy closes the blast door when the Marine leaves",
        "client plays the airlock close cue",
        "client door and close cue match the host"))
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
