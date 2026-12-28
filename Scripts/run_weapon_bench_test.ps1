# Live in-game check for the station weapon bench and loot crate flow.
# Runs L_Station windowed and saves:
#   Saved/WeaponBench_CratePrompt.png, WeaponBench_CrateSearched.png,
#   Saved/WeaponBench_Panel.png, WeaponBench_Result.png
# and Saved/WeaponBenchReport.txt.
param([switch]$Headless)
$ProjectRoot = Split-Path -Parent $PSScriptRoot
$Cmd = "C:\Program Files\Epic Games\UE_5.8\Engine\Binaries\Win64\UnrealEditor-Cmd.exe"
$Project = Join-Path $ProjectRoot "AetherwakeEmpires.uproject"
$Log = Join-Path $ProjectRoot "Saved\Logs\WeaponBenchTest.log"
$Report = Join-Path $ProjectRoot "Saved\WeaponBenchReport.txt"
$Shots = @("WeaponBench_CratePrompt.png", "WeaponBench_CrateSearched.png", "WeaponBench_Panel.png", "WeaponBench_Result.png")
Remove-Item $Report -ErrorAction SilentlyContinue
foreach ($Shot in $Shots) { Remove-Item (Join-Path $ProjectRoot "Saved\$Shot") -ErrorAction SilentlyContinue }
$RenderArgs = if ($Headless) { @("-nullrhi") } else { @("-windowed", "-ResX=1280", "-ResY=720") }
$Args = @("`"$Project`"", "`"/Game/Maps/L_Station`"", "-game") + $RenderArgs + @(
    "-SRWeaponBenchTest", "-log", "-abslog=`"$Log`""
)
& $Cmd @Args
Write-Host "run exit: $LASTEXITCODE"
if (Test-Path $Report) { Get-Content $Report } else { Write-Host "no report written; see $Log" }
foreach ($Shot in $Shots) {
    $File = Join-Path $ProjectRoot "Saved\$Shot"
    if (Test-Path $File) { Write-Host "frame saved: $File" } elseif (-not $Headless) { Write-Host "frame missing: $File" }
}
