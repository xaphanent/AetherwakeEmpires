# Two-player join and leave co-op scaling check on L_CoverTest. One host runs three
# clients through the same normal wave and boss fight, one after another. The host starts
# alone, spawns one Trooper, a live normal Contact wave and a live boss wave, then each
# client joins, checks the replicated normal-wave count and health, 2-player enemy health,
# boss phase, enemy count and dead enemies, acknowledges, and leaves. The host checks that
# health and damage rise to 2-player values and return to solo values each time, and checks
# that a late-joining or reconnecting client keeps the normal wave and boss state, counts,
# health and dead enemies.
# -Windowed runs both game processes in a real 1280x720 window; without it both run with -nullrhi.
# -LagMs adds simulated latency to the clients' network packets, in milliseconds.
# -HostLagMs adds simulated latency to the host's network packets, in milliseconds.
# -LossPct sets packet loss percent on the clients' outgoing links (client to host).
# -HostLossPct sets packet loss percent on the host's outgoing link (host to client).
param(
    [int]$ClientStartDelayMs = 9000,
    [int]$LagMs = 0,
    [int]$HostLagMs = 0,
    [int]$LossPct = 0,
    [int]$HostLossPct = 0,
    [switch]$Windowed
)
$ProjectRoot = Split-Path -Parent $PSScriptRoot
$Cmd = "C:\Program Files\Epic Games\UE_5.8\Engine\Binaries\Win64\UnrealEditor-Cmd.exe"
$Project = Join-Path $ProjectRoot "AetherwakeEmpires.uproject"
$Logs = Join-Path $ProjectRoot "Saved\Logs"
$HostLog = Join-Path $Logs "NetCoopScaleHost.log"
$ClientLog = Join-Path $Logs "NetCoopScaleClient.log"
$HostReport = Join-Path $ProjectRoot "Saved\NetCoopScaleHostReport.txt"
$ClientReport = Join-Path $ProjectRoot "Saved\NetCoopScaleClientReport.txt"
$ClientCopies = @(1..3 | ForEach-Object { Join-Path $ProjectRoot "Saved\NetCoopScaleClient${_}Report.txt" })

New-Item -ItemType Directory -Force -Path $Logs | Out-Null
foreach ($Path in @($HostLog, $ClientLog, $HostReport, $ClientReport) + $ClientCopies) {
    Remove-Item $Path -ErrorAction SilentlyContinue
}

$RenderArgs = if ($Windowed) { @("-windowed", "-ResX=1280", "-ResY=720", "-nosplash") } else { @("-nullrhi") }
$HostArgs = @(
    "`"$Project`"", "`"/Game/Maps/L_CoverTest?listen`"", "-game",
    "-SRNetCoopScaleTest", "-port=7777", "-log", "-abslog=`"$HostLog`""
) + $RenderArgs
if ($HostLagMs -gt 0) { $HostArgs += "-SRHostLag=$HostLagMs" }
if ($HostLossPct -gt 0) { $HostArgs += "-SRHostLoss=$HostLossPct" }
$ClientArgs = @(
    "`"$Project`"", "127.0.0.1:7777", "-game",
    "-ExecCmds=`"t.MaxFPS 30`"", "-SRNetCoopScaleObserver", "-log", "-abslog=`"$ClientLog`""
) + $RenderArgs
if ($LagMs -gt 0) { $ClientArgs += "-SRLag=$LagMs" }
if ($LossPct -gt 0) { $ClientArgs += "-SRLoss=$LossPct" }

$HostProc = Start-Process -FilePath $Cmd -PassThru -ArgumentList $HostArgs
Start-Sleep -Milliseconds $ClientStartDelayMs
$ClientProcs = @()
for ($Index = 1; $Index -le 3; $Index++) {
    Remove-Item $ClientReport -ErrorAction SilentlyContinue
    $ClientProc = Start-Process -FilePath $Cmd -PassThru -ArgumentList $ClientArgs
    $ClientProcs += $ClientProc
    $ClientDeadline = (Get-Date).AddSeconds(70)
    while ((Get-Date) -lt $ClientDeadline) {
        Start-Sleep -Milliseconds 500
        if ($ClientProc.HasExited -and (Test-Path $ClientReport)) { break }
        if ($HostProc.HasExited) { break }
    }
    if (-not $ClientProc.HasExited) {
        try { Stop-Process -Id $ClientProc.Id -Force -ErrorAction SilentlyContinue } catch {}
    }
    if (Test-Path $ClientReport) {
        Copy-Item -Path $ClientReport -Destination $ClientCopies[$Index - 1] -Force
    }
    Start-Sleep -Milliseconds 2000
}

$Deadline = (Get-Date).AddSeconds(160)
while ((Get-Date) -lt $Deadline) {
    Start-Sleep -Milliseconds 500
    if (Test-Path $HostReport) {
        break
    }
    if ($HostProc.HasExited) {
        break
    }
}
foreach ($Process in @($HostProc) + $ClientProcs) {
    if (-not $Process.HasExited) {
        try { Stop-Process -Id $Process.Id -Force -ErrorAction SilentlyContinue } catch {}
    }
}

Write-Host ""
Write-Host "===== host report ====="
if (Test-Path $HostReport) { Get-Content $HostReport } else { Write-Host "no host report" }
for ($Index = 1; $Index -le 3; $Index++) {
    Write-Host "===== client $Index report ====="
    if (Test-Path $ClientCopies[$Index - 1]) { Get-Content $ClientCopies[$Index - 1] } else { Write-Host "no client $Index report" }
}
Write-Host ""

if (-not (Test-Path $HostReport)) { exit 1 }
if ((Get-Content $HostReport -Raw) -notmatch "RESULT: PASS") { exit 1 }
foreach ($Copy in $ClientCopies) {
    if (-not (Test-Path $Copy)) { exit 1 }
    if ((Get-Content $Copy -Raw) -notmatch "RESULT: PASS") { exit 1 }
}
exit 0
