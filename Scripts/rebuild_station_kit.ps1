# Rebuild the station kit modules: five native 500 cm corridor/junction/airlock pieces,
# four native 500 cm room panels (floor, ceiling, wall, door frame), and the
# 800 x 800 x 400 cm cargo bay and empty reactor room shell.
# 1. Regenerate Saved/AssetGen/station_kit/<id>.glb at the grid dimensions.
# 2. Reimport those GLBs with their new textures, Nanite and collision.
#
# Use -Only to target chosen modules, for example:
#   Scripts/rebuild_station_kit.ps1 -Only station_junction_cross,station_airlock
# Names can be module ids, short names (junction_cross) or asset names
# (SM_Env_Station_JunctionCross). Without -Only, all modules are rebuilt.
param(
    [string[]]$Only = @()
)
$ProjectRoot = Split-Path -Parent $PSScriptRoot
$Commandlet = "C:\Program Files\Epic Games\UE_5.8\Engine\Binaries\Win64\UnrealEditor-Cmd.exe"
$Python = "C:\Program Files\Epic Games\UE_5.8\Engine\Binaries\ThirdParty\Python3\Win64\python.exe"
$Project = Join-Path $ProjectRoot "AetherwakeEmpires.uproject"
$Generator = Join-Path $ProjectRoot "Scripts\Python\rebuild_station_kit_geometry.py"
$Importer = Join-Path $ProjectRoot "Scripts\Python\import_assets.py"
$Logs = Join-Path $ProjectRoot "Saved\Logs"
$Log = Join-Path $Logs "RebuildStationKit.log"
$RunLog = Join-Path $ProjectRoot "Saved\RebuildStationKitRun.txt"

New-Item -ItemType Directory -Force -Path $Logs | Out-Null

$AllModules = @(
    @("station_corridor_straight", "SM_Env_Station_CorridorStraight"),
    @("station_corridor_corner", "SM_Env_Station_CorridorCorner"),
    @("station_junction_t", "SM_Env_Station_JunctionT"),
    @("station_junction_cross", "SM_Env_Station_JunctionCross"),
    @("station_airlock", "SM_Env_Station_Airlock"),
    @("station_airlock_door", "SM_Env_Station_AirlockDoor"),
    @("station_floor_panel", "SM_Env_Station_FloorPanel"),
    @("station_ceiling_panel", "SM_Env_Station_CeilingPanel"),
    @("station_wall_bulkhead", "SM_Env_Station_WallBulkhead"),
    @("station_wall_door_frame", "SM_Env_Station_WallDoorFrame"),
    @("station_cargo_bay", "SM_Env_Station_CargoBay"),
    @("station_reactor_room_shell", "SM_Env_Station_ReactorRoomShell")
)

# Map every accepted name form to the module id.
$NameToId = @{}
foreach ($Module in $AllModules) {
    $Id = $Module[0]
    $AssetName = $Module[1]
    $NameToId[$Id] = $Id
    $NameToId[$AssetName] = $Id
    $NameToId[$AssetName.ToLower()] = $Id
    if ($Id.StartsWith("station_")) {
        $NameToId[$Id.Substring(8)] = $Id
    }
}

$SelectedIds = New-Object System.Collections.Generic.List[string]
$Requested = @()
foreach ($Item in $Only) {
    if ($null -ne $Item) {
        $Requested += ($Item -split "[,\s]+" | Where-Object { $_ -ne "" })
    }
}
foreach ($Name in $Requested) {
    $Key = $Name.Trim()
    if (-not $NameToId.ContainsKey($Key)) {
        Write-Host ("unknown station kit module: " + $Key)
        Write-Host ("valid modules: " + (($AllModules | ForEach-Object { $_[0] }) -join ", "))
        exit 1
    }
    $Id = $NameToId[$Key]
    if (-not $SelectedIds.Contains($Id)) {
        $SelectedIds.Add($Id)
    }
}
if ($SelectedIds.Count -eq 0) {
    foreach ($Module in $AllModules) {
        $SelectedIds.Add($Module[0])
    }
    Write-Host ("rebuilding all " + $SelectedIds.Count + " station kit modules")
} else {
    Write-Host ("rebuilding " + $SelectedIds.Count + " station kit module(s): " + ($SelectedIds -join ", "))
}

$Modules = @($AllModules | Where-Object { $SelectedIds.Contains($_[0]) })
$Only = ($SelectedIds -join ",")

& $Python $Generator "--only" $Only
if ($LASTEXITCODE -ne 0) {
    Write-Host "geometry generation failed"
    exit $LASTEXITCODE
}

$AssetRoot = Join-Path $ProjectRoot "Content\Environment\StationKit"
$TextureRoot = Join-Path $AssetRoot "Textures"
$MaterialRoot = Join-Path $ProjectRoot "Content\Materials"

# Remove the selected old assets before Unreal starts. Deleting them inside the
# commandlet can fail with locked package files and leave stale registry entries.
foreach ($Module in $Modules) {
    $Nested = Join-Path $AssetRoot $Module[0]
    if (Test-Path -LiteralPath $Nested) {
        Remove-Item -LiteralPath $Nested -Recurse -Force
    }
    $MeshBase = Join-Path $AssetRoot $Module[1]
    foreach ($Ext in @(".uasset", ".uexp", ".ubulk")) {
        if (Test-Path -LiteralPath ($MeshBase + $Ext)) {
            Remove-Item -LiteralPath ($MeshBase + $Ext) -Force
        }
    }
    if (Test-Path -LiteralPath $TextureRoot) {
        Get-ChildItem -LiteralPath $TextureRoot -Filter ("T_" + $Module[1] + "_*") -File |
            Remove-Item -Force
    }
    $MaterialBase = Join-Path $MaterialRoot ("MI_" + $Module[1])
    foreach ($Ext in @(".uasset", ".uexp", ".ubulk")) {
        if (Test-Path -LiteralPath ($MaterialBase + $Ext)) {
            Remove-Item -LiteralPath ($MaterialBase + $Ext) -Force
        }
    }
}
Remove-Item -LiteralPath $Log -Force -ErrorAction SilentlyContinue

& $Commandlet $Project -run=pythonscript -script="$Importer --replace --only $Only" -unattended -nopause -nosplash -nullrhi -log -abslog="$Log" *> $RunLog
$Code = $LASTEXITCODE
Write-Host "import exit code: $Code"
$Pass = $false
if (Test-Path $Log) {
    Select-String -Path $Log -Pattern "\[SR-Import\]" | ForEach-Object { $_.Line }
    $Pass = [bool](Select-String -Path $Log -Pattern "\[SR-Import\] result: PASS" -Quiet)
}
if ($Code -ne 0 -or -not $Pass) {
    Write-Host "station kit rebuild FAILED"
    exit 1
}
exit 0
