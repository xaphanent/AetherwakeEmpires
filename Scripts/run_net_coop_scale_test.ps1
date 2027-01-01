# Co-op join and leave scaling check on L_CoverTest. One host starts alone, spawns one
# Trooper, a live normal Contact wave and a live boss wave. Three clients join, check the
# replicated normal-wave count and health, 2-player enemy health, boss phase, enemy count
# and dead enemies, acknowledge, and leave one after another. Then two clients join the
# same live boss wave together, and the host and both clients check the 3-player boss
# state, enemy count, health and dead enemies.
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
$JointClient1Log = Join-Path $Logs "NetCoopScaleClient4.log"
$JointClient2Log = Join-Path $Logs "NetCoopScaleClient5.log"
$JointClient1Report = Join-Path $ProjectRoot "Saved\NetCoopScaleClient4Report.txt"
$JointClient2Report = Join-Path $ProjectRoot "Saved\NetCoopScaleClient5Report.txt"

New-Item -ItemType Directory -Force -Path $Logs | Out-Null
foreach ($Path in @($HostLog, $ClientLog, $JointClient1Log, $JointClient2Log, $HostReport, $ClientReport, $JointClient1Report, $JointClient2Report) + $ClientCopies) {
    Remove-Item $Path -ErrorAction SilentlyContinue
}

$RenderArgs = if ($Windowed) { @("-windowed", "-ResX=1280", "-ResY=720", "-nosplash") } else { @("-nullrhi") }
$HostArgs = @(
    "`"$Project`"", "`"/Game/Maps/L_CoverTest?listen`"", "-game",
    "-SRNetCoopScaleTest", "-port=7777", "-log", "-abslog=`"$HostLog`""
) + $RenderArgs
if ($HostLagMs -gt 0) { $HostArgs += "-SRHostLag=$HostLagMs" }
if ($HostLossPct -gt 0) { $HostArgs += "-SRHostLoss=$HostLossPct" }
function New-ClientArgs([int]$ClientId, [string]$ClientLog) {
    $Args = @(
        "`"$Project`"", "127.0.0.1:7777", "-game",
        "-ExecCmds=`"t.MaxFPS 30`"", "-SRNetCoopScaleObserver"
    )
    if ($ClientId -gt 0) { $Args += "-SRNetCoopScaleClientId=$ClientId" }
    $Args += @("-log", "-abslog=`"$ClientLog`"") + $RenderArgs
    if ($LagMs -gt 0) { $Args += "-SRLag=$LagMs" }
    if ($LossPct -gt 0) { $Args += "-SRLoss=$LossPct" }
    return $Args
}

$HostProc = Start-Process -FilePath $Cmd -PassThru -ArgumentList $HostArgs
Start-Sleep -Milliseconds $ClientStartDelayMs
$ClientProcs = @()
for ($Index = 1; $Index -le 3; $Index++) {
    Remove-Item $ClientReport -ErrorAction SilentlyContinue
    $ClientProc = Start-Process -FilePath $Cmd -PassThru -ArgumentList (New-ClientArgs 0 $ClientLog)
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

# Two clients join the same live boss wave together for the 3-player check.
$JointClient1Proc = Start-Process -FilePath $Cmd -PassThru -ArgumentList (New-ClientArgs 4 $JointClient1Log)
$JointClient2Proc = Start-Process -FilePath $Cmd -PassThru -ArgumentList (New-ClientArgs 5 $JointClient2Log)
$ClientProcs += @($JointClient1Proc, $JointClient2Proc)

$Deadline = (Get-Date).AddSeconds(160)
while ((Get-Date) -lt $Deadline) {
    Start-Sleep -Milliseconds 500
    if ((Test-Path $HostReport) -and (Test-Path $JointClient1Report) -and (Test-Path $JointClient2Report) -and $JointClient1Proc.HasExited -and $JointClient2Proc.HasExited) {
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
Write-Host "===== joint client 1 report (client 4) ====="
if (Test-Path $JointClient1Report) { Get-Content $JointClient1Report } else { Write-Host "no joint client 1 report" }
Write-Host "===== joint client 2 report (client 5) ====="
if (Test-Path $JointClient2Report) { Get-Content $JointClient2Report } else { Write-Host "no joint client 2 report" }
Write-Host ""

$AllReports = @($HostReport) + $ClientCopies + @($JointClient1Report, $JointClient2Report)
foreach ($Report in $AllReports) {
    if (-not (Test-Path $Report)) { exit 1 }
    if ((Get-Content $Report -Raw) -notmatch "RESULT: PASS") { exit 1 }
}
exit 0
