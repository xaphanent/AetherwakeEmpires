# Kubold Unity-skeleton screenshot capture (test only).
#
# Runs the game on L_CoverTest with -SRKuboldCapture. The harness plays each clip of
# Saved/KuboldTest/kubold_test_manifest.json on the Kubold character mesh (Kubold Unity
# skeleton) with the Kubold rifle placeholder and saves 6 frames per clip from 4 camera
# views to Saved/KuboldTest/Shots/<clip>_<view>_<sample>.png (24 frames per clip).
# Writes Saved/KuboldTest/kubold_capture_report.txt.
$ProjectRoot = Split-Path -Parent $PSScriptRoot
$Cmd = "C:\Program Files\Epic Games\UE_5.8\Engine\Binaries\Win64\UnrealEditor-Cmd.exe"
$Project = Join-Path $ProjectRoot "AetherwakeEmpires.uproject"
$Map = "/Game/Maps/L_CoverTest"
$Log = Join-Path $ProjectRoot "Saved\Logs\KuboldCapture.log"
$Shots = Join-Path $ProjectRoot "Saved\KuboldTest\Shots"
if (Test-Path $Shots) {
    Remove-Item (Join-Path $Shots "*.png") -ErrorAction SilentlyContinue
}
& $Cmd "`"$Project`"" "`"$Map`"" -game -windowed -ResX=1280 -ResY=720 -SRKuboldCapture -log "-abslog=`"$Log`""
Write-Host "run exit: $LASTEXITCODE"
$Count = 0
if (Test-Path $Shots) { $Count = @(Get-ChildItem $Shots -Filter "*.png").Count }
Write-Host "frames saved: $Count in $Shots"
$Report = Join-Path $ProjectRoot "Saved\KuboldTest\kubold_capture_report.txt"
if (Test-Path $Report) { Get-Content $Report }
