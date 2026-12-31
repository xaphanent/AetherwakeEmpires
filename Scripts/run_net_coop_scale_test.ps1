# Two-player join and leave co-op scaling check on L_CoverTest. The host starts alone,
# spawns one Trooper and records solo health and damage. When the client joins, the host
# checks that health and damage rise to 2-player values and keep the health fraction; the
# client checks the replicated 2-player health, acknowledges it, then leaves. The host
# then checks that health and damage return to solo values.
# -Windowed runs both game processes in a real 1280x720 window; without it both run with -nullrhi.
param(
    [int]$ClientStartDelayMs = 9000,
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

New-Item -ItemType Directory -Force -Path $Logs | Out-Null
foreach ($Path in @($HostLog, $ClientLog, $HostReport, $ClientReport)) {
    Remove-Item $Path -ErrorAction SilentlyContinue
}

$RenderArgs = if ($Windowed) { @("-windowed", "-ResX=1280", "-ResY=720", "-nosplash") } else { @("-nullrhi") }
$HostArgs = @(
    "`"$Project`"", "`"/Game/Maps/L_CoverTest?listen`"", "-game",
    "-SRNetCoopScaleTest", "-port=7777", "-log", "-abslog=`"$HostLog`""
) + $RenderArgs
$ClientArgs = @(
    "`"$Project`"", "127.0.0.1:7777", "-game",
    "-ExecCmds=`"t.MaxFPS 30`"", "-SRNetCoopScaleObserver", "-log", "-abslog=`"$ClientLog`""
) + $RenderArgs

$HostProc = Start-Process -FilePath $Cmd -PassThru -ArgumentList $HostArgs
Start-Sleep -Milliseconds $ClientStartDelayMs
$ClientProc = Start-Process -FilePath $Cmd -PassThru -ArgumentList $ClientArgs

$Deadline = (Get-Date).AddSeconds(130)
while ((Get-Date) -lt $Deadline) {
    Start-Sleep -Milliseconds 500
    if ((Test-Path $HostReport) -and (Test-Path $ClientReport)) {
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
Write-Host ""

if (-not (Test-Path $HostReport) -or -not (Test-Path $ClientReport)) { exit 1 }
if ((Get-Content $HostReport -Raw) -notmatch "RESULT: PASS") { exit 1 }
if ((Get-Content $ClientReport -Raw) -notmatch "RESULT: PASS") { exit 1 }
exit 0
