# Target rock capture.
# Fires at the middle board from the side with the renderer on, and saves a frame while the
# board leans back from the hit. The frame goes to Saved/RockCapture.png.
$ProjectRoot = Split-Path -Parent $PSScriptRoot
$Cmd = "C:\Program Files\Epic Games\UE_5.8\Engine\Binaries\Win64\UnrealEditor-Cmd.exe"
$Project = Join-Path $ProjectRoot "AetherwakeEmpires.uproject"
$Log = Join-Path $ProjectRoot "Saved\Logs\RockCapture.log"
$Report = Join-Path $ProjectRoot "Saved\RockCaptureReport.txt"
$Shot = Join-Path $ProjectRoot "Saved\RockCapture.png"

Remove-Item $Shot -ErrorAction SilentlyContinue
Remove-Item $Report -ErrorAction SilentlyContinue

& $Cmd "`"$Project`"" "`"/Game/Maps/L_CoverTest`"" -game -windowed -ResX=1280 -ResY=720 -SRRockCapture -log "-abslog=`"$Log`""

Write-Host ""
if (Test-Path $Report) { Get-Content $Report } else { Write-Host "no report" }
Write-Host ""
if (Test-Path $Shot) { Write-Host "frame saved to $Shot" } else { Write-Host "no frame saved" }
