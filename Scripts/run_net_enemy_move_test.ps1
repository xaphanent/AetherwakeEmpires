# Focused two-player check on L_CoverTest: the host spawns a real moving AI enemy (utility brain
# and character movement, not a stationary test enemy), and the client compares its replicated
# position and animation while it moves. The host then damages and kills the enemy, and the
# client checks the health drop, hit flash, zero health and hidden body and weapon.
# -LagMs adds simulated latency to the client's network packets, in milliseconds.
# -HostLagMs adds simulated latency to the host's network packets, in milliseconds.
# -LossPct sets packet loss percent on the client's outgoing link (client to host).
# -HostLossPct sets packet loss percent on the host's outgoing link (host to client).
param(
    [int]$ClientStartDelayMs = 12000,
    [int]$LagMs = 0,
    [int]$HostLagMs = 0,
    [int]$LossPct = 0,
    [int]$HostLossPct = 0
)
$ProjectRoot = Split-Path -Parent $PSScriptRoot
$Cmd = "C:\Program Files\Epic Games\UE_5.8\Engine\Binaries\Win64\UnrealEditor-Cmd.exe"
$Project = Join-Path $ProjectRoot "AetherwakeEmpires.uproject"
$Logs = Join-Path $ProjectRoot "Saved\Logs"
$HostLog = Join-Path $Logs "NetEnemyMoveHost.log"
$ClientLog = Join-Path $Logs "NetEnemyMoveClient.log"
$HostReport = Join-Path $ProjectRoot "Saved\NetEnemyMoveHostReport.txt"
$ClientReport = Join-Path $ProjectRoot "Saved\NetEnemyMoveClientReport.txt"

New-Item -ItemType Directory -Force -Path $Logs | Out-Null
foreach ($Path in @($HostLog, $ClientLog, $HostReport, $ClientReport)) {
    Remove-Item $Path -ErrorAction SilentlyContinue
}

$HostArgs = @(
    "`"$Project`"", "`"/Game/Maps/L_CoverTest?listen`"", "-game", "-nullrhi",
    "-SRNetEnemyMoveTest", "-port=7777", "-log", "-abslog=`"$HostLog`""
)
if ($HostLagMs -gt 0) { $HostArgs += "-SRHostLag=$HostLagMs" }
if ($HostLossPct -gt 0) { $HostArgs += "-SRHostLoss=$HostLossPct" }
$ClientArgs = @(
    "`"$Project`"", "127.0.0.1:7777", "-game", "-nullrhi",
    "-ExecCmds=`"t.MaxFPS 30`"", "-SRNetEnemyMoveObserver", "-log", "-abslog=`"$ClientLog`""
)
if ($LagMs -gt 0) { $ClientArgs += "-SRLag=$LagMs" }
if ($LossPct -gt 0) { $ClientArgs += "-SRLoss=$LossPct" }

$HostProc = Start-Process -FilePath $Cmd -PassThru -ArgumentList $HostArgs
Start-Sleep -Milliseconds $ClientStartDelayMs
$ClientProc = Start-Process -FilePath $Cmd -PassThru -ArgumentList $ClientArgs

$Deadline = (Get-Date).AddSeconds(130)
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
Write-Host ""

if (-not (Test-Path $HostReport) -or -not (Test-Path $ClientReport)) { exit 1 }
if ((Get-Content $HostReport -Raw) -notmatch "RESULT: PASS") { exit 1 }
if ((Get-Content $ClientReport -Raw) -notmatch "RESULT: PASS") { exit 1 }
exit 0
