# Import the enemy rigs and shared enemy animation set from Meshy output.
# The importer runs in two stages: the first pass builds the shared skeleton and rigged
# meshes, and a fresh Unreal process imports the animation clips onto that skeleton.
# Safe to rerun: existing rigs and enemy clips are removed and rebuilt.
$ErrorActionPreference = "Stop"
$ProjectRoot = Split-Path -Parent $PSScriptRoot
$Editor = "C:\Program Files\Epic Games\UE_5.8\Engine\Binaries\Win64\UnrealEditor-Cmd.exe"
$Project = Join-Path $ProjectRoot "AetherwakeEmpires.uproject"
$Script = Join-Path $ProjectRoot "Scripts\Python\import_enemy_assets.py"
$Report = Join-Path $ProjectRoot "Saved\AssetImports\enemy_asset_import.txt"
$RunLog = Join-Path $ProjectRoot "Saved\EnemyAssetImportRun.log"

if (Test-Path $RunLog) { Remove-Item $RunLog -Force }
for ($Pass = 1; $Pass -le 2; $Pass++) {
    & $Editor $Project "-run=pythonscript" "-script=$Script" -unattended -nosplash -nopause -stdout *>> $RunLog
    $Text = ""
    if (Test-Path $Report) { $Text = Get-Content $Report -Raw }
    if ($Text -match "result: PASS") {
        Write-Host "Enemy rigs and animation clips imported. See $Report"
        exit 0
    }
    if ($Pass -eq 1 -and $Text -match "result: STAGE1_PASS") {
        Write-Host "Enemy rigs imported. Importing animation clips..."
        continue
    }
    if ($Pass -eq 1) {
        Write-Host "Enemy rig import failed on pass 1. See $Report"
    } else {
        Write-Host "Enemy animation import failed on pass 2. See $Report"
    }
    exit 1
}
