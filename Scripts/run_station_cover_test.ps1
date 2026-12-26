# Live in-game check that L_Station cover pieces are enterable cover and that standing high
# cover works: the Marine walks with the real W key into the Bridge high-cover piece and
# presses the real cover key (Space).
# Runs L_Station windowed, then watches in cover while the Marine leans out past the edge
# with RMB + D, fires with LMB, and slides back to the middle (two cycles), and saves
# Saved/StationCover_Watch_*.png frames across the watch.
# Writes Saved/StationCover_WallCover.png and Saved/StationCoverReport.txt.
param([switch]$Headless)
$ProjectRoot = Split-Path -Parent $PSScriptRoot
$Cmd = "C:\Program Files\Epic Games\UE_5.8\Engine\Binaries\Win64\UnrealEditor-Cmd.exe"
$Project = Join-Path $ProjectRoot "AetherwakeEmpires.uproject"
$Log = Join-Path $ProjectRoot "Saved\Logs\StationCoverTest.log"
$Report = Join-Path $ProjectRoot "Saved\StationCoverReport.txt"
$Shot = Join-Path $ProjectRoot "Saved\StationCover_WallCover.png"
Remove-Item $Report -ErrorAction SilentlyContinue
Remove-Item $Shot -ErrorAction SilentlyContinue
Remove-Item (Join-Path $ProjectRoot "Saved\StationCover_Watch_*.png") -ErrorAction SilentlyContinue
$RenderArgs = if ($Headless) { @("-nullrhi") } else { @("-windowed", "-ResX=1280", "-ResY=720") }
$ExtraArgs = if ($Headless) { @("-SRCoverHeadless") } else { @() }
$Args = @("`"$Project`"", "`"/Game/Maps/L_Station`"", "-game") + $RenderArgs + $ExtraArgs + @(
    "-SRStationCoverTest", "-log", "-abslog=`"$Log`""
)
& $Cmd @Args
Write-Host "run exit: $LASTEXITCODE"
if (Test-Path $Report) { Get-Content $Report } else { Write-Host "no report written; see $Log" }
if (Test-Path $Shot) { Write-Host "frame saved: $Shot" } elseif (-not $Headless) { Write-Host "frame missing: $Shot" }
Write-Host ("watch frames: " + (Get-ChildItem (Join-Path $ProjectRoot "Saved\StationCover_Watch_*.png") -ErrorAction SilentlyContinue).Count)
