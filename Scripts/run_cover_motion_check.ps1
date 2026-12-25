# Live hand-motion check on the cover test map (L_CoverTest).
# Runs the game windowed with the real Marine pawn and real keys through backpedal, walking
# fight and crouch-walk moves, spawns enemies with T, and saves frame bursts through each
# motion: Saved/CoverMotion_*.png. Report: Saved/CoverMotionReport.txt.
$ProjectRoot = Split-Path -Parent $PSScriptRoot
$Cmd = "C:\Program Files\Epic Games\UE_5.8\Engine\Binaries\Win64\UnrealEditor-Cmd.exe"
$Project = Join-Path $ProjectRoot "AetherwakeEmpires.uproject"
$Log = Join-Path $ProjectRoot "Saved\Logs\CoverMotion.log"
$Report = Join-Path $ProjectRoot "Saved\CoverMotionReport.txt"

Remove-Item $Report -ErrorAction SilentlyContinue
Get-ChildItem (Join-Path $ProjectRoot "Saved") -Filter "CoverMotion_*.png" -ErrorAction SilentlyContinue | Remove-Item -ErrorAction SilentlyContinue

& $Cmd "`"$Project`"" "`"/Game/Maps/L_CoverTest`"" -game -windowed -ResX=1600 -ResY=900 -SRCoverMotionCheck -log "-abslog=`"$Log`""

Write-Host ""
if (Test-Path $Report) { Get-Content $Report } else { Write-Host "no report" }
$frames = Get-ChildItem (Join-Path $ProjectRoot "Saved") -Filter "CoverMotion_*.png" -ErrorAction SilentlyContinue
Write-Host ""
Write-Host ("frames saved: {0}" -f $frames.Count)
