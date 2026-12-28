# Windowed in-game capture of station lighting: derelict and corporate styles,
# static room/corridor views, and the helmet flashlight cone off/on.
# Saves frames under Saved/StationLightingShots/.
$ProjectRoot = Split-Path -Parent $PSScriptRoot
$Cmd = "C:\Program Files\Epic Games\UE_5.8\Engine\Binaries\Win64\UnrealEditor-Cmd.exe"
$Project = Join-Path $ProjectRoot "AetherwakeEmpires.uproject"
$Log = Join-Path $ProjectRoot "Saved\Logs\StationLightingCapture.log"
$Shots = Join-Path $ProjectRoot "Saved\StationLightingShots"

if (Test-Path $Shots) {
    Remove-Item (Join-Path $Shots "*.png") -ErrorAction SilentlyContinue
} else {
    New-Item -ItemType Directory -Path $Shots | Out-Null
}

& $Cmd "`"$Project`"" "`"/Game/Maps/L_Station`"" -game -windowed -ResX=1600 -ResY=900 -SRStationLightingCapture -log "`"-abslog=`"$Log`""

Write-Host ""
if (Test-Path $Log) { Write-Host "log: $Log" } else { Write-Host "no log" }
if (Test-Path $Shots) {
    Write-Host ("frames: " + (Get-ChildItem (Join-Path $Shots "*.png") -ErrorAction SilentlyContinue).Count)
} else {
    Write-Host "no shots"
}
