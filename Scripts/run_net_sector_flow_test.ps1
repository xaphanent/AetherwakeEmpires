# Two-player sector flow check: the listen host starts on L_Sector?listen, checks the sector
# station select, deploys to L_Station for both players, checks the active corporate mission
# and generated station, completes the room objectives and encounter, then checks the return
# to L_Sector for both players. The client checks the replicated state on L_Sector, L_Station
# and the returned L_Sector, and acknowledges each stage to the host.
# Writes Saved/NetSectorFlowHostReport.txt, Saved/NetSectorFlowClientReport.txt and logs.
param(
    [int]$ClientStartDelayMs = 12000
)
$ProjectRoot = Split-Path -Parent $PSScriptRoot
$Cmd = "C:\Program Files\Epic Games\UE_5.8\Engine\Binaries\Win64\UnrealEditor-Cmd.exe"
$Project = Join-Path $ProjectRoot "AetherwakeEmpires.uproject"
$Logs = Join-Path $ProjectRoot "Saved\Logs"
$HostLog = Join-Path $Logs "NetSectorFlowHost.log"
$ClientLog = Join-Path $Logs "NetSectorFlowClient.log"
$HostReport = Join-Path $ProjectRoot "Saved\NetSectorFlowHostReport.txt"
$ClientReport = Join-Path $ProjectRoot "Saved\NetSectorFlowClientReport.txt"

New-Item -ItemType Directory -Force -Path $Logs | Out-Null
foreach ($Path in @($HostLog, $ClientLog, $HostReport, $ClientReport)) {
    Remove-Item $Path -ErrorAction SilentlyContinue
}

$HostArgs = @(
    "`"$Project`"", "`"/Game/Maps/L_Sector?listen`"", "-game", "-nullrhi",
    "-SRNetSectorFlowTest", "-port=7777", "-unattended", "-nopause", "-nosplash",
    "-log", "-abslog=`"$HostLog`""
)
$ClientArgs = @(
    "`"$Project`"", "127.0.0.1:7777", "-game", "-nullrhi",
    "-ExecCmds=`"t.MaxFPS 30`"", "-SRNetSectorFlowObserver", "-unattended", "-nopause", "-nosplash",
    "-log", "-abslog=`"$ClientLog`""
)

$HostProc = Start-Process -FilePath $Cmd -PassThru -ArgumentList $HostArgs
Start-Sleep -Milliseconds $ClientStartDelayMs
$ClientProc = Start-Process -FilePath $Cmd -PassThru -ArgumentList $ClientArgs

$Deadline = (Get-Date).AddSeconds(160)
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
