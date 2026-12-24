# Station seed check: 100 seeds of room graph and kit, cover and nav violations.
# Starts a headless game, then prints the report.
$ProjectRoot = Split-Path -Parent $PSScriptRoot
$Cmd = "C:\Program Files\Epic Games\UE_5.8\Engine\Binaries\Win64\UnrealEditor-Cmd.exe"
$Project = Join-Path $ProjectRoot "AetherwakeEmpires.uproject"
$Logs = Join-Path $ProjectRoot "Saved\Logs"
$Log = Join-Path $Logs "StationSeeds.log"
$Report = Join-Path $ProjectRoot "Saved\StationSeedReport.txt"

New-Item -ItemType Directory -Force -Path $Logs | Out-Null
Remove-Item $Report -ErrorAction SilentlyContinue

$Process = Start-Process -FilePath $Cmd -PassThru -ArgumentList @(
    "`"$Project`"", "`"/Game/Maps/L_CoverTest`"", "-game", "-nullrhi", "-SRStationSeeds",
    "-log", "-abslog=`"$Log`""
)

if (-not $Process.WaitForExit(90000)) {
    Stop-Process -Id $Process.Id -Force
}

Write-Host ""
if (Test-Path $Report) { Get-Content $Report } else { Write-Host "no report" }
