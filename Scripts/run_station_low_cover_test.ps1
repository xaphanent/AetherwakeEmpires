# Live in-game check that the Marine walks to a Bridge low-cover piece on L_Station with the
# real W key, enters the low cover with the real cover key (Space) and holds the low-ready
# crouch pose. Runs the game windowed on L_Station and saves frames of the crouch behind the
# low cover (Saved/StationLowCover_Play.png, _Side.png, _Back.png), then prints
# Saved/StationLowCoverReport.txt. Pass -Headless to run without the renderer (no frames).
param([switch]$Headless)
$ProjectRoot = Split-Path -Parent $PSScriptRoot
$Cmd = "C:\Program Files\Epic Games\UE_5.8\Engine\Binaries\Win64\UnrealEditor-Cmd.exe"
$Project = Join-Path $ProjectRoot "AetherwakeEmpires.uproject"
$Logs = Join-Path $ProjectRoot "Saved\Logs"
$Log = Join-Path $Logs "StationLowCover.log"
$Report = Join-Path $ProjectRoot "Saved\StationLowCoverReport.txt"

New-Item -ItemType Directory -Force -Path $Logs | Out-Null
Remove-Item $Report -ErrorAction SilentlyContinue
Remove-Item (Join-Path $ProjectRoot "Saved\StationLowCover_*.png") -ErrorAction SilentlyContinue

$RenderArgs = if ($Headless) { @("-nullrhi") } else { @("-windowed", "-ResX=1280", "-ResY=720") }
$Process = Start-Process -FilePath $Cmd -PassThru -ArgumentList (@(
    "`"$Project`"", "`"/Game/Maps/L_Station`"", "-game") + $RenderArgs + @(
    "-SRStationLowCoverTest", "-log", "-abslog=`"$Log`""
))

if (-not $Process.WaitForExit(90000)) {
    Stop-Process -Id $Process.Id -Force
}

Write-Host ""
$Text = if (Test-Path $Report) { Get-Content $Report -Raw } else { "" }
if ($Text) { Write-Host $Text } else { Write-Host "no report written; see $Log" }
Write-Host ("frames: " + (Get-ChildItem (Join-Path $ProjectRoot "Saved\StationLowCover_*.png") -ErrorAction SilentlyContinue).Count)
if (-not $Text -or $Text -notmatch "RESULT: PASS \(\d+ checks, 0 failed\)") {
    Write-Host "Expectation: FAIL"
    exit 1
}
Write-Host "Expectation: PASS"
exit 0
