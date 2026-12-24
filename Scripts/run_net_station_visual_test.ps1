# Live co-op check that the client rebuilds the station visuals the same as the host on L_Station.
# Host runs L_Station?listen (derelict map station, seed 100) and spawns a corporate station at the
# same seed. It sends the visual signature of both (corridor kit parts, room panel instances, cargo
# bay shells, reactors, alien damage meshes, station props, blood splat meshes, grime meshes and a
# position hash) to the client, which compares it with its own visual passes rebuilt from the replicated
# seed. It also sends the derelict lamp layout
# (37 lights: world positions, radii, colours, base intensities and the 7 flicker lamp indices) and
# 41 samples of its 7 flicker lamp brightness taken every 0.2 s over 8 s. The client, in a windowed
# game view by default (use -NullRHI for the old headless run), checks that its rebuilt lights sit
# at the host lamp positions and keep the host radius, colour and brightness, that its 7 flicker
# lamps change brightness over time and match the host samples at the same server time, and saves
# one station frame: Saved/StationLightsNetClient.png. With the renderer on (the default for both
# host and client; -NullRHI gives the old headless host), the host and the client also place a
# camera at the same five station views (Bridge room, longest X corridor, Cargo bay, airlock
# blast door, reactor room) and save one PNG per view: Saved/StationViewHost_<View>.png and
# Saved/StationViewClient_<View>.png. The pawns are hidden for these frames. Saves:
#   Saved/StationVisualSyncHostReport.txt, Saved/StationVisualSyncClientReport.txt,
#   Saved/StationVisualCheck.txt and the two logs.
param(
    [int]$ClientStartDelayMs = 12000,
    [int]$LagMs = 0,
    [int]$HostLagMs = 0,
    [int]$LossPct = 0,
    [int]$HostLossPct = 0,
    [switch]$NullRHI
)
$ErrorActionPreference = "Stop"
$ProjectRoot = Split-Path -Parent $PSScriptRoot
$Cmd = "C:\Program Files\Epic Games\UE_5.8\Engine\Binaries\Win64\UnrealEditor-Cmd.exe"
$Project = Join-Path $ProjectRoot "AetherwakeEmpires.uproject"
$Saved = Join-Path $ProjectRoot "Saved"
$HostLog = Join-Path $Saved "StationVisualHost.log"
$ClientLog = Join-Path $Saved "StationVisualClient.log"
$HostReport = Join-Path $Saved "StationVisualSyncHostReport.txt"
$ClientReport = Join-Path $Saved "StationVisualSyncClientReport.txt"
$SummaryPath = Join-Path $Saved "StationVisualCheck.txt"
$LightFrame = Join-Path $Saved "StationLightsNetClient.png"
$ViewNames = @("Bridge", "CorridorX", "CargoBay", "AirlockDoor", "Reactor")
$HostViewFiles = $ViewNames | ForEach-Object { Join-Path $Saved "StationViewHost_$_.png" }
$ClientViewFiles = $ViewNames | ForEach-Object { Join-Path $Saved "StationViewClient_$_.png" }

foreach ($Path in @($HostLog, $ClientLog, $HostReport, $ClientReport, $SummaryPath, $LightFrame) + $HostViewFiles + $ClientViewFiles) {
    Remove-Item $Path -ErrorAction SilentlyContinue
}

$HostRenderArgs = if ($NullRHI) { @("-nullrhi") } else { @("-windowed", "-ResX=1280", "-ResY=720") }
$HostArgs = @(
    "`"$Project`"", "`"/Game/Maps/L_Station?listen`"", "-game"
) + $HostRenderArgs + @(
    "-SRStationVisualTest", "-port=7777", "-log", "-abslog=`"$HostLog`""
)
# Cap the headless client frame rate: without the renderer it runs about 2000 frames a
# second, which fills the engine's 96 saved-move limit and floods the log with
# "CreateSavedMove: Hit limit of 96 saved moves" warnings.
$ClientRenderArgs = if ($NullRHI) { @("-nullrhi", "-ExecCmds=`"t.MaxFPS 30`"") } else { @("-windowed", "-ResX=1280", "-ResY=720") }
$ClientArgs = @(
    "`"$Project`"", "127.0.0.1:7777", "-game"
) + $ClientRenderArgs + @(
    "-SRStationVisualObserver", "-log", "-abslog=`"$ClientLog`""
)

# The host harness reads -SRHostLag / -SRHostLoss and the client observer reads -SRLag / -SRLoss.
if ($HostLossPct -gt 0) { $HostArgs += "-SRHostLoss=$HostLossPct" }
if ($HostLagMs -gt 0) { $HostArgs += "-SRHostLag=$HostLagMs" }
if ($LossPct -gt 0) { $ClientArgs += "-SRLoss=$LossPct" }
if ($LagMs -gt 0) { $ClientArgs += "-SRLag=$LagMs" }

Write-Host "host view: $(if ($NullRHI) { 'headless (-nullrhi)' } else { 'windowed 1280x720' }); client view: $(if ($NullRHI) { 'headless (-nullrhi)' } else { 'windowed 1280x720' }); client latency: $LagMs ms; host latency: $HostLagMs ms; client loss: $LossPct percent; host loss: $HostLossPct percent"

$HostProc = Start-Process -FilePath $Cmd -PassThru -ArgumentList $HostArgs
Start-Sleep -Milliseconds $ClientStartDelayMs
$ClientProc = Start-Process -FilePath $Cmd -PassThru -ArgumentList $ClientArgs

$Deadline = (Get-Date).AddSeconds(180)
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
    "host derelict station has corridor, room and cargo visuals and no alien damage",
    "host corporate station has corridor, room, cargo and alien damage visuals",
    "host stations place the reactor at the scan fit",
    "host derelict station has props, blood splats and grime",
    "host corporate station has props and blood splats and no grime",
    "host derelict station lines up 7 flicker lamps",
    "host 7 flicker lamps change brightness over time")
if (-not $NullRHI) {
    $HostSteps += "host view frames saved"
}
$ClientSteps = @()
foreach ($Label in @("derelict", "corporate")) {
    foreach ($What in @("corridor kit parts", "room panel instances", "cargo bay shells", "reactor meshes", "alien damage meshes", "station props", "blood splat meshes", "grime meshes")) {
        $ClientSteps += "client $Label $What match the host"
    }
    $ClientSteps += "client $Label station visual signature equals the host"
}
$ClientSteps += @(
    "client derelict station rebuilds the host light count",
    "client replicated lights sit at the host lamp positions",
    "client replicated lights keep the host radius, colour and brightness",
    "client replicated lights are visible for rendering",
    "client station light frame saved",
    "client derelict station rebuilds the 7 host flicker lamps",
    "client 7 flicker lamps change brightness over time",
    "client 7 flicker lamps match the host at the same server time")
if (-not $NullRHI) {
    $ClientSteps += "client runs a windowed view with the station rendered"
    $ClientSteps += "client view frames saved"
}
foreach ($Pair in @(@("host", $HostText, $HostSteps), @("client", $ClientText, $ClientSteps))) {
    $Side = $Pair[0]
    $Text = [string]$Pair[1]
    if (-not $Text) { $Problems.Add("$Side report missing"); continue }
    if ($Text -notmatch "RESULT: PASS \(\d+ checks, 0 failed\)") { $Problems.Add("$Side result is not PASS") }
    foreach ($Step in $Pair[2]) {
        if ($Text -notmatch ("PASS\s+" + [regex]::Escape($Step))) { $Problems.Add("$Side report has no PASS for '$Step'") }
    }
}
if ($ClientLogText -notmatch "\[Station\] client rebuilt visual passes from seed 100: \d+ corridor kit parts, \d+ room panel instances, \d+ cargo bay shells, 1 reactors, 0 alien damage meshes, [1-9]\d* station props, [1-9]\d* blood splat meshes, [1-9]\d* grime meshes\.") {
    $Problems.Add("client log has no derelict visual rebuild line")
}
if ($ClientLogText -notmatch "\[Station\] client rebuilt visual passes from seed 100: \d+ corridor kit parts, \d+ room panel instances, \d+ cargo bay shells, 1 reactors, [1-9]\d* alien damage meshes, [1-9]\d* station props, [1-9]\d* blood splat meshes, 0 grime meshes\.") {
    $Problems.Add("client log has no corporate visual rebuild line")
}
if ($ClientLogText -notmatch "\[Station\] client rebuilt \d+ lights from replicated geometry \(7 flicker\)\.") {
    $Problems.Add("client log has no 7 flicker lamp light rebuild line")
}
# Confirm the lag and loss flags reached the game and were applied to the two links.
if ($HostLossPct -gt 0 -and $HostLogText -notmatch ("\[StationVisualHost\] host link packet loss " + $HostLossPct + " percent")) {
    $Problems.Add("host log did not show host packet loss $HostLossPct percent")
}
if ($HostLagMs -gt 0 -and $HostLogText -notmatch ("\[StationVisualHost\] host link latency " + $HostLagMs + " ms")) {
    $Problems.Add("host log did not show host latency $HostLagMs ms")
}
if ($LossPct -gt 0 -and $ClientLogText -notmatch ("\[StationVisualObserve\] client packet loss " + $LossPct + " percent")) {
    $Problems.Add("client log did not show client packet loss $LossPct percent")
}
if ($LagMs -gt 0 -and $ClientLogText -notmatch ("\[StationVisualObserve\] client latency " + $LagMs + " ms")) {
    $Problems.Add("client log did not show client latency $LagMs ms")
}
if (-not $NullRHI) {
    if (-not (Test-Path $LightFrame) -or ((Get-Item $LightFrame).Length -le 0)) {
        $Problems.Add("client station light frame missing: $LightFrame")
    }
    foreach ($Path in $HostViewFiles) {
        if (-not (Test-Path $Path) -or ((Get-Item $Path).Length -le 0)) { $Problems.Add("host station view frame missing: $Path") }
    }
    foreach ($Path in $ClientViewFiles) {
        if (-not (Test-Path $Path) -or ((Get-Item $Path).Length -le 0)) { $Problems.Add("client station view frame missing: $Path") }
    }
}

$HostResult = if ($HostText -match "RESULT: [^\r\n]+") { $Matches[0] } else { "missing" }
$ClientResult = if ($ClientText -match "RESULT: [^\r\n]+") { $Matches[0] } else { "missing" }
$Summary = @(
    "Host: $HostResult",
    "Client: $ClientResult",
    "Client light frame: $(if (Test-Path $LightFrame) { $LightFrame } else { 'missing' })",
    "Host view frames: $(($HostViewFiles | Where-Object { (Test-Path $_) -and ((Get-Item $_).Length -gt 0) }) -join ', ')",
    "Client view frames: $(($ClientViewFiles | Where-Object { (Test-Path $_) -and ((Get-Item $_).Length -gt 0) }) -join ', ')",
    "Expectation: $(if ($Problems.Count -eq 0) { 'PASS' } else { 'FAIL' })",
    "Problems: $(if ($Problems.Count -eq 0) { 'none' } else { $Problems -join '; ' })"
) -join "`n"
Write-Host ""
Write-Host $Summary
Set-Content -Path $SummaryPath -Value $Summary
if ($Problems.Count -gt 0) { exit 1 }
exit 0
