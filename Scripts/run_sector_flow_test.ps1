# M6 sector flow check: starts on L_Sector, selects the corporate station, deploys,
# checks the active quest and corporate station, completes the mission and checks the
# return to L_Sector. Starts a headless game and prints the report.
$ProjectRoot = Split-Path -Parent $PSScriptRoot
$Cmd = "C:\Program Files\Epic Games\UE_5.8\Engine\Binaries\Win64\UnrealEditor-Cmd.exe"
$Project = Join-Path $ProjectRoot "AetherwakeEmpires.uproject"
$Logs = Join-Path $ProjectRoot "Saved\Logs"
$Log = Join-Path $Logs "SectorFlowTest.log"
$Report = Join-Path $ProjectRoot "Saved\SectorFlowReport.txt"

New-Item -ItemType Directory -Force -Path $Logs | Out-Null
Remove-Item $Report -ErrorAction SilentlyContinue

$Process = Start-Process -FilePath $Cmd -PassThru -ArgumentList @(
    "`"$Project`"", "`"/Game/Maps/L_Sector`"", "-game", "-nullrhi", "-SRSectorFlowTest",
    "-unattended", "-nopause", "-nosplash", "-log", "-abslog=`"$Log`""
)

if (-not $Process.WaitForExit(120000)) {
    Stop-Process -Id $Process.Id -Force
}

Write-Host ""
if (Test-Path $Report) { Get-Content $Report } else { Write-Host "no report" }
if (-not (Test-Path $Report) -or -not (Select-String -Path $Report -Pattern 'RESULT:\s*PASS' -Quiet)) {
    exit 1
}
exit 0
