"""Build the /Game/Maps/L_AssetImportTest map for Aetherwake Empires.

Run headless:
  UnrealEditor-Cmd.exe <project>.uproject -run=pythonscript -script="Scripts/Python/build_asset_import_test_map.py"

The map has a flat 1 m grid floor, a scale row, one row per asset group, a
line-of-sight marker behind each cover piece, one directional light, one sky
light, one exponential height fog, and a PlayerStart at the origin.

The map can be rebuilt at any time. Imported mesh assets are read from their
planned /Game paths. A missing mesh gets a labelled TargetPoint marker and a
warning in the log, so the row layout is still visible before import.
"""

import unreal

MAP_PATH = "/Game/Maps/L_AssetImportTest"
FLOOR_SIZE_CM = (66000.0, 24000.0)
FLOOR_CENTER = (30000.0, 8000.0, 0.0)

CUBE_MESH = "/Engine/BasicShapes/Cube.Cube"
CYLINDER_MESH = "/Engine/BasicShapes/Cylinder.Cylinder"
PLANE_MESH = "/Engine/BasicShapes/Plane.Plane"
GRID_MATERIAL = "/Engine/EngineMaterials/WorldGridMaterial.WorldGridMaterial"

ROW_START_X = 200.0
SCALE_ROW_Y = 0.0
MARINE_ROW_Y = 600.0
ALIEN_ROW_Y = 1200.0
PIRATE_ROW_Y = 1800.0
COVER_ROW_Y = 2400.0
BIOME_ROW_Y = 3000.0
PROP_ROW_Y = 3600.0
STATION_KIT_ROW_Y = 4800.0
PLANET_ROW_Y = 34000.0
PLANET_ROW_X_OFFSET = 100000.0
PLANET_PAD_HEIGHT_CM = 400.0
PLANET_PAD_RADIUS_SCALE = 80.0

MARINE_ASSETS = [
    ("marine_armor_light", "SM_Chr_Marine_Light", "Marine_Light"),
    ("marine_armor_medium", "SM_Chr_Marine_Medium", "Marine_Medium"),
    ("marine_armor_heavy", "SM_Chr_Marine_Heavy", "Marine_Heavy"),
]

ALIEN_ROBOT_ASSETS = [
    ("alien_robot_drone", "SM_Chr_AlienRobot_Drone", "AlienRobot_Drone"),
    ("alien_robot_trooper", "SM_Chr_AlienRobot_Trooper", "AlienRobot_Trooper"),
    ("alien_robot_heavy", "SM_Chr_AlienRobot_Heavy", "AlienRobot_Heavy"),
    ("alien_robot_marksman", "SM_Chr_AlienRobot_Marksman", "AlienRobot_Marksman"),
    ("alien_robot_miniboss", "SM_Chr_AlienRobot_MiniBoss", "AlienRobot_MiniBoss"),
    ("alien_robot_boss", "SM_Chr_AlienRobot_Boss", "AlienRobot_Boss"),
]

PIRATE_ASSETS = [
    ("pirate_raider", "SM_Chr_Pirate_Raider", "Pirate_Raider"),
    ("pirate_gunner", "SM_Chr_Pirate_Gunner", "Pirate_Gunner"),
    ("pirate_brute", "SM_Chr_Pirate_Brute", "Pirate_Brute"),
    ("pirate_captain", "SM_Chr_Pirate_Captain", "Pirate_Captain"),
]

COVER_ASSETS = [
    ("cover_low_crate", "SM_Env_Cover_LowCrate", "Cover_Low_Crate"),
    ("cover_low_barricade", "SM_Env_Cover_LowBarricade", "Cover_Low_Barricade"),
    ("cover_low_console", "SM_Env_Cover_LowConsole", "Cover_Low_Console"),
    ("cover_high_bulkhead", "SM_Env_Cover_HighBulkhead", "Cover_High_Bulkhead"),
    ("cover_high_pillar", "SM_Env_Cover_HighPillar", "Cover_High_Pillar"),
    ("cover_high_cargo_stack", "SM_Env_Cover_HighCargoStack", "Cover_High_CargoStack"),
]

BIOME_ASSETS = [
    ("biome_bridge", "SM_Env_Biome_Bridge", "Biome_Bridge"),
    ("biome_engineering", "SM_Env_Biome_Engineering", "Biome_Engineering"),
    ("biome_medical", "SM_Env_Biome_Medical", "Biome_Medical"),
    ("biome_hangar", "SM_Env_Biome_Hangar", "Biome_Hangar"),
    ("biome_barracks", "SM_Env_Biome_Barracks", "Biome_Barracks"),
    ("biome_cargo", "SM_Env_Biome_Cargo", "Biome_Cargo"),
    ("biome_armory", "SM_Env_Biome_Armory", "Biome_Armory"),
    ("biome_galley", "SM_Env_Biome_Galley", "Biome_Galley"),
    ("biome_reactor", "SM_Env_Biome_Reactor", "Biome_Reactor"),
]

PROP_ASSETS = [
    ("prop_barrel", "SM_Env_Prop_Barrel", "Prop_Barrel"),
    ("prop_ammo_crate", "SM_Env_Prop_AmmoCrate", "Prop_AmmoCrate"),
    ("prop_medkit", "SM_Env_Prop_Medkit", "Prop_Medkit"),
    ("prop_wall_terminal", "SM_Env_Prop_WallTerminal", "Prop_WallTerminal"),
    ("prop_pipe_bundle", "SM_Env_Prop_PipeBundle", "Prop_PipeBundle"),
    ("prop_floor_lamp", "SM_Env_Prop_FloorLamp", "Prop_FloorLamp"),
]

NON_BLOCKING_PROP_IDS = {"prop_medkit", "prop_wall_terminal", "prop_floor_lamp"}

# Station kit pieces use their grid snap points: panels and the five
# corridor/junction/airlock pieces on the 500 cm grid, the room shells in place.
# The corridor pieces form one connected chain: straight -> corner -> T-junction -> cross -> airlock.
# Imported at yaw 0: straight and airlock open along Y, corner opens -X/+Y,
# T opens -X/+Y/-Y, and cross opens on all four sides. The straight is turned
# 90 degrees so its opening meets the corner -X arm. The T is turned 180 degrees
# so its side arm opens +X away from the straight.
STATION_KIT_ASSETS = [
    ("station_floor_panel", "SM_Env_Station_FloorPanel", "Station_FloorPanel", (1000.0, 5000.0, 0.0), 0.0),
    ("station_ceiling_panel", "SM_Env_Station_CeilingPanel", "Station_CeilingPanel", (1500.0, 5000.0, 0.0), 0.0),
    ("station_wall_bulkhead", "SM_Env_Station_WallBulkhead", "Station_WallBulkhead", (2000.0, 5000.0, 0.0), 0.0),
    ("station_wall_door_frame", "SM_Env_Station_WallDoorFrame", "Station_WallDoorFrame", (2500.0, 5000.0, 0.0), 0.0),
    ("station_corridor_straight", "SM_Env_Station_CorridorStraight", "Station_CorridorStraight", (3500.0, 5000.0, 0.0), 90.0),
    ("station_corridor_corner", "SM_Env_Station_CorridorCorner", "Station_CorridorCorner", (4000.0, 5000.0, 0.0), 0.0),
    ("station_junction_t", "SM_Env_Station_JunctionT", "Station_JunctionT", (4000.0, 5500.0, 0.0), 180.0),
    ("station_junction_cross", "SM_Env_Station_JunctionCross", "Station_JunctionCross", (4000.0, 6000.0, 0.0), 0.0),
    ("station_airlock", "SM_Env_Station_Airlock", "Station_Airlock", (4000.0, 6500.0, 0.0), 0.0),
    ("station_cargo_bay", "SM_Env_Station_CargoBay", "Station_CargoBay", (5200.0, 5200.0, 0.0), 0.0),
    ("station_reactor_room", "SM_Env_Station_ReactorRoom", "Station_ReactorRoom", (6400.0, 5200.0, 0.0), 0.0),
    ("station_reactor_room_shell", "SM_Env_Station_ReactorRoomShell", "Station_ReactorRoomShell", (7600.0, 5200.0, 0.0), 0.0),
]

PLANET_ASSETS = [
    ("planet_rocky_desert", "SM_Env_Planet_RockyDesert", "Planet_RockyDesert"),
    ("planet_ice_world", "SM_Env_Planet_IceWorld", "Planet_IceWorld"),
    ("planet_volcanic", "SM_Env_Planet_Volcanic", "Planet_Volcanic"),
    ("planet_gas_giant", "SM_Env_Planet_GasGiant", "Planet_GasGiant"),
    ("planet_ocean", "SM_Env_Planet_Ocean", "Planet_Ocean"),
]

CATEGORY_FOLDERS = {
    "marine_armor": "/Game/Characters/MarineArmor",
    "alien_robots": "/Game/Characters/AlienRobots",
    "pirate_enemies": "/Game/Characters/PirateEnemies",
    "station_biomes": "/Game/Environment/StationBiomes",
    "cover": "/Game/Environment/Cover",
    "props": "/Game/Environment/Props",
    "station_kit": "/Game/Environment/StationKit",
    "planets": "/Game/Environment/Planets",
}

_actor_subsystem = None
_level_subsystem = None
_missing_assets = []


def log(message):
    unreal.log("[SR-AssetImportMap] " + str(message))


def log_warning(message):
    unreal.log_warning("[SR-AssetImportMap] WARNING: " + str(message))


def actor_subsystem():
    global _actor_subsystem
    if _actor_subsystem is None:
        _actor_subsystem = unreal.get_editor_subsystem(unreal.EditorActorSubsystem)
    return _actor_subsystem


def level_subsystem():
    global _level_subsystem
    if _level_subsystem is None:
        _level_subsystem = unreal.get_editor_subsystem(unreal.LevelEditorSubsystem)
    return _level_subsystem


def open_or_create_level():
    les = level_subsystem()
    if unreal.EditorAssetLibrary.does_asset_exist(MAP_PATH):
        if hasattr(les, "load_level"):
            les.load_level(MAP_PATH)
        log("Loaded " + MAP_PATH)
        return True
    if hasattr(les, "new_level") and les.new_level(MAP_PATH):
        log("Created " + MAP_PATH)
        return True
    log("Could not create " + MAP_PATH)
    return False


def clear_actors():
    actors = list(actor_subsystem().get_all_level_actors())
    for actor in actors:
        actor_subsystem().destroy_actor(actor)
    log("Cleared %d existing actors" % len(actors))


def spawn(actor_class, location, rotation=(0.0, 0.0, 0.0), label=None):
    # rotation is (pitch, yaw, roll) in degrees, the order Unreal prints rotators in.
    # Unreal's positional Rotator order is (roll, pitch, yaw), so name the fields to keep
    # the yaw in the yaw slot. A yaw passed as the second value lands in pitch and tilts
    # the actor.
    actor = actor_subsystem().spawn_actor_from_class(
        actor_class,
        unreal.Vector(location[0], location[1], location[2]),
        unreal.Rotator(pitch=rotation[0], yaw=rotation[1], roll=rotation[2]),
    )
    if actor is None:
        log_warning("Failed to spawn " + str(actor_class))
        return None
    if label:
        actor.set_actor_label(label)
    return actor


def spawn_mesh(mesh_path, location, label, yaw=0.0, scale=(1.0, 1.0, 1.0), collision=True):
    """Spawn a static mesh actor at a planned asset path or a missing-asset marker."""
    if not unreal.EditorAssetLibrary.does_asset_exist(mesh_path):
        _missing_assets.append(mesh_path)
        log_warning("%s: missing mesh %s; placed marker" % (label, mesh_path))
        return spawn(unreal.TargetPoint, location, (0.0, yaw, 0.0), "Missing_" + label)
    mesh = unreal.load_asset(mesh_path)
    if mesh is None:
        _missing_assets.append(mesh_path)
        log_warning("%s: could not load %s; placed marker" % (label, mesh_path))
        return spawn(unreal.TargetPoint, location, (0.0, yaw, 0.0), "Missing_" + label)
    actor = spawn(unreal.StaticMeshActor, location, (0.0, yaw, 0.0), label)
    if actor is None:
        return None
    component = actor.static_mesh_component
    component.set_mobility(unreal.ComponentMobility.MOVABLE)
    component.set_editor_property("static_mesh", mesh)
    actor.set_actor_scale3d(unreal.Vector(scale[0], scale[1], scale[2]))
    component.set_mobility(unreal.ComponentMobility.STATIC)
    if not collision:
        component.set_collision_enabled(unreal.CollisionEnabled.NO_COLLISION)
        try:
            component.set_collision_profile_name("NoCollision")
        except Exception as error:  # noqa: BLE001
            log_warning("NoCollision profile failed on %s: %s" % (label, error))
    return actor


def add_floor():
    floor = spawn_mesh(
        PLANE_MESH,
        FLOOR_CENTER,
        "Floor_Grid",
        scale=(FLOOR_SIZE_CM[0] / 100.0, FLOOR_SIZE_CM[1] / 100.0, 1.0),
    )
    if floor is None:
        return
    component = floor.static_mesh_component
    if unreal.EditorAssetLibrary.does_asset_exist(GRID_MATERIAL):
        grid_material = unreal.load_asset(GRID_MATERIAL)
        if grid_material is not None:
            component.set_material(0, grid_material)
    else:
        log_warning("Grid material is missing: " + GRID_MATERIAL)


def add_scale_row():
    # Unit cube is 100 cm. Cylinder is a capsule proxy: 50 cm wide, 185 cm tall.
    spawn_mesh(CUBE_MESH, (ROW_START_X, SCALE_ROW_Y - 130.0, 50.0), "Scale_100cm_Cube")
    spawn_mesh(
        CYLINDER_MESH,
        (ROW_START_X, SCALE_ROW_Y + 130.0, 92.5),
        "Scale_Marine_Capsule_185cm",
        scale=(0.5, 0.5, 1.85),
        collision=False,
    )


def add_asset_row(assets, folder, row_y, spacing, collision=True):
    for index, (_asset_id, asset_name, label) in enumerate(assets):
        location = (ROW_START_X + spacing * index, row_y, 0.0)
        spawn_mesh(folder + "/" + asset_name, location, label, collision=collision)


def add_prop_row():
    for index, (asset_id, asset_name, label) in enumerate(PROP_ASSETS):
        location = (ROW_START_X + 150.0 * index, PROP_ROW_Y, 0.0)
        spawn_mesh(
            CATEGORY_FOLDERS["props"] + "/" + asset_name,
            location,
            label,
            collision=asset_id not in NON_BLOCKING_PROP_IDS,
        )


def add_cover_row():
    for index, (_asset_id, asset_name, label) in enumerate(COVER_ASSETS):
        x = ROW_START_X + 300.0 * index
        spawn_mesh(CATEGORY_FOLDERS["cover"] + "/" + asset_name, (x, COVER_ROW_Y, 0.0), label)
        # Behind the cover face (-X side), at chest height, for line-of-sight traces.
        spawn(
            unreal.TargetPoint,
            (x - 140.0, COVER_ROW_Y, 110.0),
            label="LOS_" + label,
        )


def add_station_kit_row():
    for _asset_id, asset_name, label, location, yaw in STATION_KIT_ASSETS:
        spawn_mesh(
            CATEGORY_FOLDERS["station_kit"] + "/" + asset_name,
            location,
            label,
            yaw=yaw,
        )


def add_planet_row():
    spacing = 12000.0
    pad_scale = (PLANET_PAD_RADIUS_SCALE, PLANET_PAD_RADIUS_SCALE, PLANET_PAD_HEIGHT_CM / 100.0)
    for index, (_asset_id, asset_name, label) in enumerate(PLANET_ASSETS):
        x = ROW_START_X + PLANET_ROW_X_OFFSET + spacing * index + 5800.0
        spawn_mesh(
            CYLINDER_MESH,
            (x, PLANET_ROW_Y, PLANET_PAD_HEIGHT_CM * 0.5),
            "Pad_" + label,
            scale=pad_scale,
            collision=False,
        )
        spawn_mesh(
            CATEGORY_FOLDERS["planets"] + "/" + asset_name,
            (x, PLANET_ROW_Y, PLANET_PAD_HEIGHT_CM),
            label,
            collision=False,
        )


def light_component(actor, component_class):
    if actor is None:
        return None
    try:
        return actor.get_component_by_class(component_class)
    except Exception as error:  # noqa: BLE001
        log_warning("No component %s on %s: %s" % (component_class, actor.get_actor_label(), error))
        return None


def add_row_post_process():
    """Fix the exposure range so far row views do not clip to white."""
    volume = spawn(unreal.PostProcessVolume, (0.0, 0.0, 0.0), label="RowExposure")
    if volume is None:
        return
    try:
        volume.set_editor_property("unbound", True)
        settings = volume.get_editor_property("settings")
        overrides = {
            "auto_exposure_bias": -0.6,
            "auto_exposure_min_brightness": 0.03,
            "auto_exposure_max_brightness": 24.0,
            "auto_exposure_speed_up": 20.0,
            "auto_exposure_speed_down": 20.0,
            "bloom_intensity": 0.08,
        }
        for name, value in overrides.items():
            settings.set_editor_property("override_" + name, True)
            settings.set_editor_property(name, value)
        volume.set_editor_property("settings", settings)
        log("Row exposure post process set: bias -0.6, brightness 0.03..24, fast adapt, low bloom")
    except Exception as error:  # noqa: BLE001
        log_warning("Row post process setup failed: " + str(error))


def add_lighting():
    sun = spawn(unreal.DirectionalLight, (0.0, 0.0, 800.0), (-48.0, 35.0, 0.0), "Sun")
    sun_component = light_component(sun, unreal.DirectionalLightComponent)
    if sun_component is not None:
        try:
            sun_component.set_mobility(unreal.ComponentMobility.MOVABLE)
            sun_component.set_intensity(5.0)
        except Exception as error:  # noqa: BLE001
            log_warning("Directional light setup failed: " + str(error))

    skylight = spawn(unreal.SkyLight, (0.0, 0.0, 400.0), label="SkyLight")
    sky_component = light_component(skylight, unreal.SkyLightComponent)
    if sky_component is not None:
        try:
            sky_component.set_mobility(unreal.ComponentMobility.MOVABLE)
            sky_component.set_intensity(1.5)
        except Exception as error:  # noqa: BLE001
            log_warning("Sky light setup failed: " + str(error))

    # Soft high lamps fill the rows without blowing out roofs or making floor
    # hotspots. Each lamp keeps the old floor illuminance at its new height.
    lamp_bases = [
        (800.0, 600.0, 500.0), (2400.0, 600.0, 500.0),
        (900.0, 1200.0, 500.0), (2100.0, 1200.0, 500.0),
        (900.0, 1800.0, 500.0), (2100.0, 1800.0, 500.0),
        (600.0, 2400.0, 500.0), (1400.0, 2400.0, 500.0),
        (1200.0, 3000.0, 700.0), (3000.0, 3000.0, 700.0), (4800.0, 3000.0, 700.0),
        (400.0, 3600.0, 450.0), (1000.0, 3600.0, 450.0),
        (1000.0, 5000.0, 550.0), (2250.0, 5000.0, 550.0), (3500.0, 5000.0, 700.0), (4000.0, 5750.0, 700.0),
        (4000.0, 6500.0, 700.0), (5200.0, 5200.0, 850.0), (6400.0, 5200.0, 850.0),
    ]
    lamp_height = 1400.0
    for index, (x, y, old_height) in enumerate(lamp_bases):
        lamp = spawn(unreal.PointLight, (x, y, lamp_height), label="RowLamp_%02d" % index)
        lamp_component = light_component(lamp, unreal.PointLightComponent)
        if lamp_component is not None:
            try:
                lamp_component.set_mobility(unreal.ComponentMobility.MOVABLE)
                lamp_component.set_intensity(1800.0 * (lamp_height / old_height) ** 2)
                lamp_component.set_editor_property("attenuation_radius", 5500.0)
            except Exception as error:  # noqa: BLE001
                log_warning("Row light setup failed: " + str(error))

    for index, (_asset_id, _asset_name, label) in enumerate(PLANET_ASSETS):
        x = ROW_START_X + PLANET_ROW_X_OFFSET + 12000.0 * index + 5800.0
        lamp = spawn(unreal.PointLight, (x + 3000.0, PLANET_ROW_Y - 4000.0, 5900.0), label="PlanetLamp_%02d" % index)
        lamp_component = light_component(lamp, unreal.PointLightComponent)
        if lamp_component is not None:
            try:
                lamp_component.set_mobility(unreal.ComponentMobility.MOVABLE)
                lamp_component.set_intensity(180000.0)
                lamp_component.set_editor_property("attenuation_radius", 22000.0)
            except Exception as error:  # noqa: BLE001
                log_warning("Planet light setup failed: " + str(error))

    fog = spawn(unreal.ExponentialHeightFog, (0.0, 0.0, 0.0), label="HeightFog")
    fog_component = light_component(fog, unreal.ExponentialHeightFogComponent)
    if fog_component is not None:
        try:
            fog_component.set_mobility(unreal.ComponentMobility.MOVABLE)
            fog_component.set_editor_property("fog_density", 0.0002)
            fog_component.set_editor_property("fog_height_falloff", 0.2)
            fog_component.set_editor_property("start_distance", 1000.0)
        except Exception as error:  # noqa: BLE001
            log_warning("Height fog setup failed: " + str(error))

    add_row_post_process()


def save_level():
    world = unreal.EditorLevelLibrary.get_editor_world()
    if unreal.EditorLoadingAndSavingUtils.save_map(world, MAP_PATH):
        log("Saved " + MAP_PATH)
        return True
    les = level_subsystem()
    if hasattr(les, "save_current_level") and les.save_current_level():
        log("Saved via LevelEditorSubsystem")
        return True
    log_warning("Save failed")
    return False


def build():
    if not open_or_create_level():
        return False
    clear_actors()
    _missing_assets.clear()

    add_floor()
    add_scale_row()
    add_asset_row(MARINE_ASSETS, CATEGORY_FOLDERS["marine_armor"], MARINE_ROW_Y, 200.0, collision=False)
    add_asset_row(ALIEN_ROBOT_ASSETS, CATEGORY_FOLDERS["alien_robots"], ALIEN_ROW_Y, 250.0, collision=False)
    add_asset_row(PIRATE_ASSETS, CATEGORY_FOLDERS["pirate_enemies"], PIRATE_ROW_Y, 250.0, collision=False)
    add_cover_row()
    add_asset_row(BIOME_ASSETS, CATEGORY_FOLDERS["station_biomes"], BIOME_ROW_Y, 600.0)
    add_prop_row()
    add_station_kit_row()
    add_planet_row()
    add_lighting()

    # PlayerStart at the origin, facing +X.
    spawn(unreal.PlayerStart, (0.0, 0.0, 0.0), (0.0, 0.0, 0.0), "PlayerStart")

    log("Rows built: scale, marine, alien robots, pirates, cover, biomes, props, station kit, planets")
    log("Missing mesh assets: %d" % len(_missing_assets))
    return save_level()


if __name__ == "__main__":
    build()
