# Live co-op check for the station cover pieces on L_Station.
# Host runs L_Station?listen (derelict map station, seed 100) and spawns a corporate station at the
# same seed beside it. It records every station cover piece the generators spawn (place, facing,
# size, mesh scale, tint material and tags), checks the derelict pieces carry the rusty cover tint
# and the corporate pieces carry the corporate cover tint (CorporateSurface / CorporateCover),
# sends both records to the client and steps the host Marine aside from the shared PlayerStart. The
# client compares its copies of the derelict and the corporate cover pieces with the host records
# in the same way (count, place and facing, size, mesh, tint material and tags) and checks the
# corporate covers carry the corporate cover tint. It then walks its player to the
# Bridge high cover with the real W key and presses Space, leaves it with Space, walks to a Bridge
# low-cover piece with the real W key, presses Space and checks the low-ready crouch pose. The
# Bridge wall (150 cm tall cover) uses the raised standing cover hold: the client checks the hold
# and the tall stand-back gap on every sampled frame in the cover and the hold drop after the
# leave, and the host checks the same hold and stand-back on its copy of the client pawn. The
# host then moves the client player to the corporate station (300 m from the map station) and the
# client walks to a corporate station low-cover piece with the real W key, presses Space and
# checks the low-ready crouch pose there, and the host confirms it on its copy of the client
# pawn. Saves:
#   Saved/StationCoverSyncHostReport.txt, Saved/StationCoverSyncClientReport.txt,
#   Saved/StationCoverCheck.txt and the two logs.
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
$HostLog = Join-Path $Saved "StationCoverHost.log"
$ClientLog = Join-Path $Saved "StationCoverClient.log"
$HostReport = Join-Path $Saved "StationCoverSyncHostReport.txt"
$ClientReport = Join-Path $Saved "StationCoverSyncClientReport.txt"
$SummaryPath = Join-Path $Saved "StationCoverCheck.txt"

foreach ($Path in @($HostLog, $ClientLog, $HostReport, $ClientReport, $SummaryPath)) {
    Remove-Item $Path -ErrorAction SilentlyContinue
}

$HostArgs = @(
    "`"$Project`"", "`"/Game/Maps/L_Station?listen`"", "-game", "-nullrhi", "-SRStationCoverNetTest",
    "-port=7777", "-log", "-abslog=`"$HostLog`""
)
# Cap the headless client frame rate: without the renderer it runs about 2000 frames a
# second, which fills the engine's 96 saved-move limit and floods the log with
# "CreateSavedMove: Hit limit of 96 saved moves" warnings.
$ClientArgs = @(
    "`"$Project`"", "127.0.0.1:7777", "-game", "-nullrhi", "-ExecCmds=`"t.MaxFPS 30`"", "-SRStationCoverNetObserver",
    "-log", "-abslog=`"$ClientLog`""
)

if ($HostLagMs -gt 0) { $HostArgs += "-SRHostLag=$HostLagMs" }
if ($HostLossPct -gt 0) { $HostArgs += "-SRHostLoss=$HostLossPct" }
if ($LagMs -gt 0) { $ClientArgs += "-SRLag=$LagMs" }
if ($LossPct -gt 0) { $ClientArgs += "-SRLoss=$LossPct" }
Write-Host "client latency: $LagMs ms; host latency: $HostLagMs ms; client loss: $LossPct percent; host loss: $HostLossPct percent"

$HostProc = Start-Process -FilePath $Cmd -PassThru -ArgumentList $HostArgs
Start-Sleep -Milliseconds $ClientStartDelayMs
$ClientProc = Start-Process -FilePath $Cmd -PassThru -ArgumentList $ClientArgs

$Deadline = (Get-Date).AddSeconds(160)
# The host harness stays up until the client is done: wait for the client to exit (it exits on its
# own after it writes the report) and for the host report, then stop the host process.
while ((Get-Date) -lt $Deadline) {
    Start-Sleep -Milliseconds 500
    if ($ClientProc.HasExited -and (Test-Path $HostReport)) {
        break
    }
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
$HostSteps = @(
    "host station cover count is positive and every piece is a live cover actor",
    "host station cover pieces carry the station cover tint",
    "host corporate station cover pieces carry the corporate cover tint",
    "host Bridge high cover stands ahead of the PlayerStart",
    "host Marine steps aside so the client can walk to the Bridge high cover",
    "host sees the client player enter the Bridge high cover",
    "host sees the client hold the raised standing cover hold at the Bridge wall",
    "host sees the client stand back from the Bridge wall",
    "host sees the client leave the Bridge wall and drop the raised standing hold",
    "host sees the client player enter the Bridge low cover in the low-ready crouch",
    "host sees the client player enter the corporate station low cover in the low-ready crouch")
$ClientSteps = @(
    "client station cover actor count matches the host",
    "client sees every station cover piece at the host place",
    "client cover pieces have the host cover size",
    "client cover meshes show the host size",
    "client cover pieces match the host tint material",
    "client cover pieces match the host cover tags",
    "client station cover signature equals the host",
    "client corporate station cover count matches the host",
    "client sees every corporate station cover piece at the host place",
    "client corporate cover pieces have the host cover size",
    "client corporate cover meshes show the host size",
    "client corporate cover pieces match the host tint material",
    "client corporate cover pieces match the host cover tags",
    "client corporate cover pieces carry the corporate cover tint",
    "client corporate station cover signature equals the host",
    "client Bridge high cover matches the host piece",
    "client player walks to the Bridge high cover with the real W key",
    "Space enters the Bridge high cover on the client",
    "client Bridge high cover holds the raised standing hold",
    "client stands back from the Bridge wall",
    "client Bridge low cover matches the host piece",
    "client player walks to the Bridge low cover with the real W key",
    "Space enters the Bridge low cover on the client",
    "client low cover plays the low-ready crouch pose",
    "client leaves the Bridge wall and drops the raised standing hold",
    "client corporate low cover matches the host piece",
    "client player walks to the corporate low cover with the real W key",
    "Space enters the corporate low cover on the client",
    "client corporate low cover plays the low-ready crouch pose")
foreach ($Pair in @(@("host", $HostText, $HostSteps), @("client", $ClientText, $ClientSteps))) {
    $Side = $Pair[0]
    $Text = [string]$Pair[1]
    if (-not $Text) { $Problems.Add("$Side report missing"); continue }
    if ($Text -notmatch "RESULT: PASS \(\d+ checks, 0 failed\)") { $Problems.Add("$Side result is not PASS") }
    foreach ($Step in $Pair[2]) {
        if ($Text -notmatch ("PASS\s+" + [regex]::Escape($Step))) { $Problems.Add("$Side report has no PASS for '$Step'") }
    }
}
if ($HostLogText -notmatch "\[Station\] built seed 100") { $Problems.Add("host log has no station build line") }
if ($HostLogText -notmatch "\[StationCoverHost\] corporate station at \(0,30000\): [1-9]\d* cover pieces, [1-9]\d* carry the corporate cover tint\.") {
    $Problems.Add("host log has no corporate station cover build line")
}
if ($ClientLogText -notmatch "\[Station\] client rebuilt \d+ collision parts from replicated geometry \(seed 100,") {
    $Problems.Add("client log has no replicated station rebuild line")
}
if ([regex]::Matches($ClientLogText, "\[Station\] client rebuilt \d+ collision parts from replicated geometry \(seed 100,").Count -lt 2) {
    $Problems.Add("client log has no replicated corporate station rebuild line")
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
