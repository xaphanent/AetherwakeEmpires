param([switch]$Enemies)

# Station hand check: windowed normal play on L_Station. The real player pawn holds the
# default rifle, turns toward the room, walks with W and aims with RMB. The harness saves
# frames from the normal play camera and close views of both hands, then writes
# Saved/StationHandReport.txt and Saved/StationHand_Live_*.png.
# With -Enemies the harness instead presses the spawn-enemy key (T) ten times (run with
# -StationHandEnemies=10), saves a front and a side closeup of each spawned enemy's hands
# and weapon, measures the Boss and Miniboss weapon rear gap to the torso, and writes
# Saved/StationEnemyHandReport.txt and Saved/StationEnemyHand_*.png.
$ProjectRoot = Split-Path -Parent $PSScriptRoot
$Cmd = "C:\Program Files\Epic Games\UE_5.8\Engine\Binaries\Win64\UnrealEditor-Cmd.exe"
$Project = Join-Path $ProjectRoot "AetherwakeEmpires.uproject"
$Logs = Join-Path $ProjectRoot "Saved\Logs"
$Saved = Join-Path $ProjectRoot "Saved"

New-Item -ItemType Directory -Force -Path $Logs | Out-Null
if ($Enemies) {
    $Log = Join-Path $Logs "StationEnemyHandCheck.log"
    $Report = Join-Path $Saved "StationEnemyHandReport.txt"
    $FramePattern = "StationEnemyHand_*.png"
    $HarnessArgs = @("-SRStationHandCheck", "-StationHandEnemies=10")
} else {
    $Log = Join-Path $Logs "StationHandCheck.log"
    $Report = Join-Path $Saved "StationHandReport.txt"
    $FramePattern = "StationHand_Live_*.png"
    $HarnessArgs = @("-SRStationHandCheck")
}
Remove-Item $Report -ErrorAction SilentlyContinue
Remove-Item (Join-Path $Saved $FramePattern) -ErrorAction SilentlyContinue

& $Cmd "`"$Project`"" "`"/Game/Maps/L_Station`"" -game -windowed -ResX=1600 -ResY=900 @HarnessArgs -log "`"-abslog=`"$Log`""

Write-Host ""
if (Test-Path $Report) { Get-Content $Report } else { Write-Host "no report" }
Write-Host ("frames: " + (Get-ChildItem (Join-Path $Saved $FramePattern) -ErrorAction SilentlyContinue).Count)
