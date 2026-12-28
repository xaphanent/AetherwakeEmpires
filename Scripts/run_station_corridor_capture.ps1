# Windowed in-game capture of the visual-only straight corridor pass on L_Station.
# Takes views down chosen station corridors and close views of module seams, then
# writes Saved/StationCorridorShots/StationCorridorReport.txt.
$ProjectRoot = Split-Path -Parent $PSScriptRoot
$Cmd = "C:\Program Files\Epic Games\UE_5.8\Engine\Binaries\Win64\UnrealEditor-Cmd.exe"
$Project = Join-Path $ProjectRoot "AetherwakeEmpires.uproject"
$Log = Join-Path $ProjectRoot "Saved\Logs\StationCorridorCapture.log"
$Shots = Join-Path $ProjectRoot "Saved\StationCorridorShots"

if (Test-Path $Shots) {
    Remove-Item (Join-Path $Shots "*.png") -ErrorAction SilentlyContinue
    Remove-Item (Join-Path $Shots "StationCorridorReport.txt") -ErrorAction SilentlyContinue
} else {
    New-Item -ItemType Directory -Path $Shots | Out-Null
}

& $Cmd "`"$Project`"" "`"/Game/Maps/L_Station`"" -game -windowed -ResX=1600 -ResY=900 -SRStationCorridorCapture -log "`"-abslog=`"$Log`""

Write-Host ""
if (Test-Path $Log) { Write-Host "log: $Log" } else { Write-Host "no log" }
if (Test-Path $Shots) {
    Write-Host ("frames: " + (Get-ChildItem (Join-Path $Shots "*.png") -ErrorAction SilentlyContinue).Count)
} else {
    Write-Host "no shots"
}
if (Test-Path (Join-Path $Shots "StationCorridorReport.txt")) {
    Get-Content (Join-Path $Shots "StationCorridorReport.txt")
}
