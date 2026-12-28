# Windowed capture of the asset import test map.
# Opens L_AssetImportTest, takes fixed screenshots of the rescaled and rebuilt
# asset rows, and writes Saved/AssetImportShots/AssetAuditReport.txt.
$ProjectRoot = Split-Path -Parent $PSScriptRoot
$Cmd = "C:\Program Files\Epic Games\UE_5.8\Engine\Binaries\Win64\UnrealEditor-Cmd.exe"
$Project = Join-Path $ProjectRoot "AetherwakeEmpires.uproject"
$Log = Join-Path $ProjectRoot "Saved\Logs\AssetImportCapture.log"
$Shots = Join-Path $ProjectRoot "Saved\AssetImportShots"

if (Test-Path $Shots) {
    Remove-Item (Join-Path $Shots "*.png") -ErrorAction SilentlyContinue
    Remove-Item (Join-Path $Shots "AssetAuditReport.txt") -ErrorAction SilentlyContinue
} else {
    New-Item -ItemType Directory -Path $Shots | Out-Null
}

& $Cmd "`"$Project`"" "`"/Game/Maps/L_AssetImportTest`"" -game -windowed -ResX=1600 -ResY=900 -SRAssetImportCapture -log "`"-abslog=`"$Log`""

Write-Host ""
if (Test-Path $Log) { Write-Host "log: $Log" } else { Write-Host "no log" }
if (Test-Path $Shots) {
    Write-Host ("frames: " + (Get-ChildItem (Join-Path $Shots "*.png") -ErrorAction SilentlyContinue).Count)
} else {
    Write-Host "no shots"
}
