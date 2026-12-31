# Focused three-player Robot Alien encounter and boss check on L_CoverTest: one host with two
# clients. The host starts the encounter and checks the replicated wave state and 3-player
# scaling, then spawns a real AlienBoss and checks Phase1/Phase2/Phase3 transitions, ability
# locks, Shockwave warning, DeployDrones, safe Drone add spots, scaled boss/add health, and
# add clearing on boss death. Both clients check the same replicated state at each stage and
# acknowledge it to the host before the next stage starts.
# -Windowed runs all three game processes in a real 1280x720 window; without it they run with -nullrhi.
# -LagMs adds simulated latency to the clients' network packets, in milliseconds.
# -HostLagMs adds simulated latency to the host's network packets, in milliseconds.
# -LossPct sets packet loss percent on the clients' outgoing links (client to host).
# -HostLossPct sets packet loss percent on the host's outgoing link (host to client).
param(
    [int]$ClientStartDelayMs = 12000,
    [int]$SecondClientDelayMs = 4000,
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
$HostLog = Join-Path $Logs "NetBossTwoClientHost.log"
$Client1Log = Join-Path $Logs "NetBossTwoClient1.log"
$Client2Log = Join-Path $Logs "NetBossTwoClient2.log"
$HostReport = Join-Path $ProjectRoot "Saved\NetBossHostReport.txt"
$Client1Report = Join-Path $ProjectRoot "Saved\NetBossClient1Report.txt"
$Client2Report = Join-Path $ProjectRoot "Saved\NetBossClient2Report.txt"

New-Item -ItemType Directory -Force -Path $Logs | Out-Null
foreach ($Path in @($HostLog, $Client1Log, $Client2Log, $HostReport, $Client1Report, $Client2Report)) {
    Remove-Item $Path -ErrorAction SilentlyContinue
}

$RenderArgs = if ($Windowed) { @("-windowed", "-ResX=1280", "-ResY=720", "-nosplash") } else { @("-nullrhi") }
$HostArgs = @(
    "`"$Project`"", "`"/Game/Maps/L_CoverTest?listen`"", "-game",
    "-SRNetBossTest", "-SRNetBossTwoClientTest", "-port=7777", "-log", "-abslog=`"$HostLog`""
) + $RenderArgs
if ($HostLagMs -gt 0) { $HostArgs += "-SRHostLag=$HostLagMs" }
if ($HostLossPct -gt 0) { $HostArgs += "-SRHostLoss=$HostLossPct" }

function New-ClientArgs([int]$ClientId, [string]$ClientLog) {
    $Args = @(
        "`"$Project`"", "127.0.0.1:7777", "-game",
        "-ExecCmds=`"t.MaxFPS 30`"", "-SRNetBossObserver", "-SRNetBossClientId=$ClientId",
        "-log", "-abslog=`"$ClientLog`""
    ) + $RenderArgs
    if ($LagMs -gt 0) { $Args += "-SRLag=$LagMs" }
    if ($LossPct -gt 0) { $Args += "-SRLoss=$LossPct" }
    return $Args
}

$HostProc = Start-Process -FilePath $Cmd -PassThru -ArgumentList $HostArgs
Start-Sleep -Milliseconds $ClientStartDelayMs
$Client1Proc = Start-Process -FilePath $Cmd -PassThru -ArgumentList (New-ClientArgs 1 $Client1Log)
Start-Sleep -Milliseconds $SecondClientDelayMs
$Client2Proc = Start-Process -FilePath $Cmd -PassThru -ArgumentList (New-ClientArgs 2 $Client2Log)

$Deadline = (Get-Date).AddSeconds(200)
while ((Get-Date) -lt $Deadline) {
    Start-Sleep -Milliseconds 500
    if ($Client1Proc.HasExited -and $Client2Proc.HasExited -and (Test-Path $HostReport) -and (Test-Path $Client1Report) -and (Test-Path $Client2Report)) {
        break
    }
    if ($HostProc.HasExited -and $Client1Proc.HasExited -and $Client2Proc.HasExited) {
        break
    }
}
foreach ($Process in @($HostProc, $Client1Proc, $Client2Proc)) {
    if (-not $Process.HasExited) {
        try { Stop-Process -Id $Process.Id -Force -ErrorAction SilentlyContinue } catch {}
    }
}

Write-Host ""
Write-Host "===== host report ====="
if (Test-Path $HostReport) { Get-Content $HostReport } else { Write-Host "no host report" }
Write-Host "===== client 1 report ====="
if (Test-Path $Client1Report) { Get-Content $Client1Report } else { Write-Host "no client 1 report" }
Write-Host "===== client 2 report ====="
if (Test-Path $Client2Report) { Get-Content $Client2Report } else { Write-Host "no client 2 report" }
Write-Host ""

foreach ($Report in @($HostReport, $Client1Report, $Client2Report)) {
    if (-not (Test-Path $Report)) { exit 1 }
    if ((Get-Content $Report -Raw) -notmatch "RESULT: PASS") { exit 1 }
}
exit 0
