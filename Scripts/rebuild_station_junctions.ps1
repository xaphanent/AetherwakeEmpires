# Rebuild and reimport only the corridor corner, T junction, cross junction and airlock meshes.
# It reuses rebuild_station_kit.ps1, which regenerates their GLBs, removes the old module
# files before Unreal starts so locked package files cannot block the import, then runs the
# importer with --replace for these four modules only.
#
# Usage:
#   .\Scripts\rebuild_station_junctions.ps1
#
# This script rebuilds station_corridor_corner, station_junction_t, station_junction_cross
# and station_airlock. It does not rebuild the airlock door mesh.
#
# To rebuild the airlock door mesh separately, call rebuild_station_kit.ps1 with -Only:
#   .\Scripts\rebuild_station_kit.ps1 -Only station_airlock_door
#
# You can also use the short name or the asset name:
#   .\Scripts\rebuild_station_kit.ps1 -Only airlock_door
#   .\Scripts\rebuild_station_kit.ps1 -Only SM_Env_Station_AirlockDoor
$Rebuild = Join-Path $PSScriptRoot "rebuild_station_kit.ps1"
$Only = "station_corridor_corner,station_junction_t,station_junction_cross,station_airlock"

& $Rebuild -Only $Only
exit $LASTEXITCODE
