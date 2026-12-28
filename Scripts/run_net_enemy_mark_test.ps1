# Focused two-player check on L_Station: the host fires real enemy shots at station wall and
# cover targets, plus a host player shot, and the co-op client must receive the matching
# gunshot marks.
# -LagMs adds simulated latency to the client's network packets, in milliseconds.
# -HostLagMs adds simulated latency to the host's network packets, in milliseconds.
# -LossPct sets packet loss percent on the client's outgoing link (client to host).
# -HostLossPct sets packet loss percent on the host's outgoing link (host to client).
# -CaptureTracer runs both games in a window and saves host and client screenshots of the enemy
# wall tracer to Saved/NetEnemyMarkHostTracer.png and Saved/NetEnemyMarkClientTracer.png.
param(
    [int]$ClientStartDelayMs = 12000,
    [int]$LagMs = 0,
    [int]$HostLagMs = 0,
    [int]$LossPct = 0,
    [int]$HostLossPct = 0,
    [switch]$CaptureTracer
)
$ProjectRoot = Split-Path -Parent $PSScriptRoot
$Cmd = "C:\Program Files\Epic Games\UE_5.8\Engine\Binaries\Win64\UnrealEditor-Cmd.exe"
$Project = Join-Path $ProjectRoot "AetherwakeEmpires.uproject"
$Logs = Join-Path $ProjectRoot "Saved\Logs"
$HostLog = Join-Path $Logs "NetEnemyMarkHost.log"
$ClientLog = Join-Path $Logs "NetEnemyMarkClient.log"
$HostReport = Join-Path $ProjectRoot "Saved\NetEnemyMarkHostReport.txt"
$ClientReport = Join-Path $ProjectRoot "Saved\NetEnemyMarkClientReport.txt"
$TracerFrame = Join-Path $ProjectRoot "Saved\NetEnemyMarkClientTracer.png"
$HostTracerFrame = Join-Path $ProjectRoot "Saved\NetEnemyMarkHostTracer.png"
$RenderHostArgs = if ($CaptureTracer) { @("-windowed", "-ResX=1280", "-ResY=720", "-SRNetEnemyMarkCapture") } else { @("-nullrhi") }
$RenderClientArgs = if ($CaptureTracer) { @("-windowed", "-ResX=1280", "-ResY=720", "-SRNetEnemyMarkCapture") } else { @("-nullrhi") }
if ($CaptureTracer -and $ClientStartDelayMs -eq 12000) { $ClientStartDelayMs = 25000 }

New-Item -ItemType Directory -Force -Path $Logs | Out-Null
foreach ($Path in @($HostLog, $ClientLog, $HostReport, $ClientReport)) {
    Remove-Item $Path -ErrorAction SilentlyContinue
}
if ($CaptureTracer) {
    foreach ($Path in @($TracerFrame, $HostTracerFrame)) {
        Remove-Item $Path -ErrorAction SilentlyContinue
    }
}

$HostArgs = @(
    "`"$Project`"", "`"/Game/Maps/L_Station?listen`"", "-game"
) + $RenderHostArgs + @(
    "-SRNetEnemyMarkTest", "-port=7777", "-log", "-abslog=`"$HostLog`""
)
if ($HostLagMs -gt 0) { $HostArgs += "-SRHostLag=$HostLagMs" }
if ($HostLossPct -gt 0) { $HostArgs += "-SRHostLoss=$HostLossPct" }
$ClientArgs = @(
    "`"$Project`"", "127.0.0.1:7777", "-game"
) + $RenderClientArgs + @(
    "-ExecCmds=`"t.MaxFPS 30`"", "-SRNetEnemyMarkObserver", "-log", "-abslog=`"$ClientLog`""
)
if ($LagMs -gt 0) { $ClientArgs += "-SRLag=$LagMs" }
if ($LossPct -gt 0) { $ClientArgs += "-SRLoss=$LossPct" }

$HostProc = Start-Process -FilePath $Cmd -PassThru -ArgumentList $HostArgs
Start-Sleep -Milliseconds $ClientStartDelayMs
$ClientProc = Start-Process -FilePath $Cmd -PassThru -ArgumentList $ClientArgs

$Deadline = (Get-Date).AddSeconds($(if ($CaptureTracer) { 180 } else { 130 }))
while ((Get-Date) -lt $Deadline) {
    Start-Sleep -Milliseconds 500
    if ($ClientProc.HasExited -and (Test-Path $HostReport) -and (Test-Path $ClientReport)) {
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

Write-Host ""
Write-Host "===== host report ====="
if (Test-Path $HostReport) { Get-Content $HostReport } else { Write-Host "no host report" }
Write-Host "===== client report ====="
if (Test-Path $ClientReport) { Get-Content $ClientReport } else { Write-Host "no client report" }
if ($CaptureTracer) {
    foreach ($Frame in @($HostTracerFrame, $TracerFrame)) {
        if (Test-Path $Frame) { Write-Host "frame saved: $Frame" } else { Write-Host "frame missing: $Frame" }
    }
}
Write-Host ""

if (-not (Test-Path $HostReport) -or -not (Test-Path $ClientReport)) { exit 1 }
if ((Get-Content $HostReport -Raw) -notmatch "RESULT: PASS") { exit 1 }
if ((Get-Content $ClientReport -Raw) -notmatch "RESULT: PASS") { exit 1 }
if ($CaptureTracer -and (-not (Test-Path $TracerFrame) -or -not (Test-Path $HostTracerFrame))) { exit 1 }
exit 0
