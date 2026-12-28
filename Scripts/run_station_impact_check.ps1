# Focused live check on L_Station that player bolts, player hitscan shots and enemy shots stop
# on station walls and cover, leave gunshot marks on the hit surfaces, do not let older marks
# block later shots, and do not damage targets behind the surfaces.
# Runs headless in the game and prints the report. Add -CaptureMark to run windowed, move a
# camera close to the player and enemy wall and cover marks and save Saved/StationImpactMark.png,
# Saved/StationImpactMarkCover.png, Saved/StationImpactMarkEnemyWall.png and
# Saved/StationImpactMarkEnemyCover.png.
param([switch]$CaptureMark)
$ProjectRoot = Split-Path -Parent $PSScriptRoot
$Cmd = "C:\Program Files\Epic Games\UE_5.8\Engine\Binaries\Win64\UnrealEditor-Cmd.exe"
$Project = Join-Path $ProjectRoot "AetherwakeEmpires.uproject"
$Logs = Join-Path $ProjectRoot "Saved\Logs"
$Log = Join-Path $Logs "StationImpactCheck.log"
$Report = Join-Path $ProjectRoot "Saved\StationImpactReport.txt"
$MarkFrame = Join-Path $ProjectRoot "Saved\StationImpactMark.png"
$CoverMarkFrame = Join-Path $ProjectRoot "Saved\StationImpactMarkCover.png"
$EnemyWallMarkFrame = Join-Path $ProjectRoot "Saved\StationImpactMarkEnemyWall.png"
$EnemyCoverMarkFrame = Join-Path $ProjectRoot "Saved\StationImpactMarkEnemyCover.png"
$RenderArgs = if ($CaptureMark) { @("-windowed", "-ResX=1280", "-ResY=720", "-SRImpactMarkCapture") } else { @("-nullrhi") }

New-Item -ItemType Directory -Force -Path $Logs | Out-Null
Remove-Item $Report -ErrorAction SilentlyContinue
if ($CaptureMark) {
    Remove-Item $MarkFrame -ErrorAction SilentlyContinue
    Remove-Item $CoverMarkFrame -ErrorAction SilentlyContinue
    Remove-Item $EnemyWallMarkFrame -ErrorAction SilentlyContinue
    Remove-Item $EnemyCoverMarkFrame -ErrorAction SilentlyContinue
}

$RunArgs = @("`"$Project`"", "`"/Game/Maps/L_Station`"", "-game") + $RenderArgs + @(
    "-SRStationImpactCheck", "-log", "-abslog=`"$Log`""
)
$Process = Start-Process -FilePath $Cmd -PassThru -ArgumentList $RunArgs

if (-not $Process.WaitForExit(120000)) {
    Stop-Process -Id $Process.Id -Force
}

Write-Host ""
if (Test-Path $Report) { Get-Content $Report } else { Write-Host "no report written; see $Log" }
Write-Host ""
if ($CaptureMark) {
    foreach ($Frame in @($MarkFrame, $CoverMarkFrame, $EnemyWallMarkFrame, $EnemyCoverMarkFrame)) {
        if (Test-Path $Frame) { Write-Host "frame saved: $Frame" } else { Write-Host "frame missing: $Frame" }
    }
}

if (-not (Test-Path $Report)) { exit 1 }
if ((Get-Content $Report -Raw) -notmatch "RESULT: PASS") { exit 1 }
if ($CaptureMark) {
    foreach ($Frame in @($MarkFrame, $CoverMarkFrame, $EnemyWallMarkFrame, $EnemyCoverMarkFrame)) {
        if (-not (Test-Path $Frame)) { exit 1 }
    }
}
exit 0
