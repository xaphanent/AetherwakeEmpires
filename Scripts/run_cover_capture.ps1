# Windowed cover self-test with slide frames.
# Runs the cover self-test with the renderer on and saves four frames of the slide along the
# cover face: Saved/SlideStart.png at the D press, Saved/SlidePeak.png when the slide reaches its
# farthest point, Saved/SlideBrake.png when the slowing rate drops under half the peak rate, and
# Saved/SlideStop.png when the slide stop is detected at rest. It also saves three ease-out
# frames: Saved/SlideEaseStart.png at the slow-down start, Saved/SlideEaseMid.png about halfway
# through the coast, and Saved/SlideEaseRest.png at rest.
$ProjectRoot = Split-Path -Parent $PSScriptRoot
$Cmd = "C:\Program Files\Epic Games\UE_5.8\Engine\Binaries\Win64\UnrealEditor-Cmd.exe"
$Project = Join-Path $ProjectRoot "AetherwakeEmpires.uproject"
$Log = Join-Path $ProjectRoot "Saved\Logs\CoverCapture.log"
$Report = Join-Path $ProjectRoot "Saved\SelfTestReport.txt"
$Shots = @("SlideStart.png", "SlidePeak.png", "SlideBrake.png", "SlideStop.png", "SlideEaseStart.png", "SlideEaseMid.png", "SlideEaseRest.png") | ForEach-Object { Join-Path $ProjectRoot "Saved\$_" }

Remove-Item $Report -ErrorAction SilentlyContinue
foreach ($Shot in $Shots) {
    Remove-Item $Shot -ErrorAction SilentlyContinue
}

& $Cmd "`"$Project`"" "`"/Game/Maps/L_CoverTest`"" -game -windowed -ResX=1280 -ResY=720 -SRCoverSelfTest -SRCoverCapture -log "-abslog=`"$Log`""

Write-Host ""
if (Test-Path $Report) { Get-Content $Report } else { Write-Host "no report" }
Write-Host ""
foreach ($Shot in $Shots) {
    if (Test-Path $Shot) { Write-Host "frame saved: $Shot" } else { Write-Host "frame missing: $Shot" }
}
