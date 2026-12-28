# Station walk check: the Marine walks from the Bridge to the Hangar, then walks the
# Medical-Bridge corridor door to door and fires two bolts down it: one at the closed
# blast door, then one through the open door toward the Medical room. Starts a headless
# game, then prints the report.
$ProjectRoot = Split-Path -Parent $PSScriptRoot
$Cmd = "C:\Program Files\Epic Games\UE_5.8\Engine\Binaries\Win64\UnrealEditor-Cmd.exe"
$Project = Join-Path $ProjectRoot "AetherwakeEmpires.uproject"
$Logs = Join-Path $ProjectRoot "Saved\Logs"
$Log = Join-Path $Logs "StationWalk.log"
$Report = Join-Path $ProjectRoot "Saved\StationWalkReport.txt"

New-Item -ItemType Directory -Force -Path $Logs | Out-Null
Remove-Item $Report -ErrorAction SilentlyContinue

$Process = Start-Process -FilePath $Cmd -PassThru -ArgumentList @(
    "`"$Project`"", "`"/Game/Maps/L_Station`"", "-game", "-nullrhi", "-SRStationWalkTest", "-SRProjectileWeapon",
    "-log", "-abslog=`"$Log`""
)

if (-not $Process.WaitForExit(120000)) {
    Stop-Process -Id $Process.Id -Force
}

Write-Host ""
if (Test-Path $Report) { Get-Content $Report } else { Write-Host "no report" }
