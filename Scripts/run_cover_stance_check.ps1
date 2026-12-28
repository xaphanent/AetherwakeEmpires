# Live cover-stance check on the cover test map (L_CoverTest).
# Runs the game windowed with the real Marine pawn, the real player camera and real keys:
# walks in and takes Cover_High_F (150 cm medium cover, raised hold, fire blocked), Cover_High_B
# (160 cm tall cover, fire blocked), then Cover_Wall_D (220 cm wall, fire blocked), waits,
# aims (RMB), and leaves at each cover.
# Saves frames from the player view: Saved/CoverStance_*.png. Report: Saved/CoverStanceReport.txt.
$ProjectRoot = Split-Path -Parent $PSScriptRoot
$Cmd = "C:\Program Files\Epic Games\UE_5.8\Engine\Binaries\Win64\UnrealEditor-Cmd.exe"
$Project = Join-Path $ProjectRoot "AetherwakeEmpires.uproject"
$Log = Join-Path $ProjectRoot "Saved\Logs\CoverStance.log"
$Report = Join-Path $ProjectRoot "Saved\CoverStanceReport.txt"

Remove-Item $Report -ErrorAction SilentlyContinue
Get-ChildItem (Join-Path $ProjectRoot "Saved") -Filter "CoverStance_*.png" -ErrorAction SilentlyContinue | Remove-Item -ErrorAction SilentlyContinue

& $Cmd "`"$Project`"" "`"/Game/Maps/L_CoverTest`"" -game -windowed -ResX=1600 -ResY=900 -SRCoverStanceCheck -log "-abslog=`"$Log`""

Write-Host ""
if (Test-Path $Report) { Get-Content $Report } else { Write-Host "no report" }
$frames = Get-ChildItem (Join-Path $ProjectRoot "Saved") -Filter "CoverStance_*.png" -ErrorAction SilentlyContinue
Write-Host ""
Write-Host ("frames saved: {0}" -f $frames.Count)
