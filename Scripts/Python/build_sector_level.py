"""Create the minimal M6 sector map for Aetherwake Empires.

Run headless:
  UnrealEditor-Cmd.exe <project>.uproject -run=pythonscript -script="Scripts/Python/build_sector_level.py"

The map is a simple hub room with a PlayerStart. The station select and quest HUD are drawn
by C++ on /Game/Maps/L_Sector; this level supplies the playable floor, walls and lighting.
"""

import unreal

MAP_PATH = "/Game/Maps/L_Sector"
CUBE = "/Engine/BasicShapes/Cube.Cube"

_actor_subsystem = None
_level_subsystem = None


def log(message):
    unreal.log("[SR-SectorLevel] " + message)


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
    actor = actor_subsystem().spawn_actor_from_class(
        actor_class,
        unreal.Vector(location[0], location[1], location[2]),
        unreal.Rotator(pitch=rotation[0], yaw=rotation[1], roll=rotation[2]),
    )
    if actor is None:
        log("Failed to spawn " + str(actor_class))
        return None
    if label:
        actor.set_actor_label(label)
    return actor


def spawn_block(location, size_cm, label=None):
    actor = spawn(unreal.StaticMeshActor, location, label=label)
    if actor is None:
        return None
    component = actor.static_mesh_component
    component.set_mobility(unreal.ComponentMobility.MOVABLE)
    component.set_editor_property("static_mesh", unreal.load_asset(CUBE))
    actor.set_actor_scale3d(unreal.Vector(size_cm[0] / 100.0, size_cm[1] / 100.0, size_cm[2] / 100.0))
    component.set_mobility(unreal.ComponentMobility.STATIC)
    return actor


def light_component(actor, component_class):
    if actor is None:
        return None
    try:
        return actor.get_component_by_class(component_class)
    except Exception as error:  # noqa: BLE001
        log("No component %s on %s: %s" % (component_class, actor.get_actor_label(), error))
        return None


def set_light(component, intensity, attenuation=None):
    if component is None:
        return
    try:
        component.set_mobility(unreal.ComponentMobility.MOVABLE)
        component.set_intensity(intensity)
        if attenuation is not None:
            component.set_editor_property("attenuation_radius", attenuation)
    except Exception as error:  # noqa: BLE001
        log("Light setup failed: " + str(error))


def save_level():
    world = unreal.EditorLevelLibrary.get_editor_world()
    if unreal.EditorLoadingAndSavingUtils.save_map(world, MAP_PATH):
        log("Saved " + MAP_PATH)
        return True
    les = level_subsystem()
    if hasattr(les, "save_current_level") and les.save_current_level():
        log("Saved via LevelEditorSubsystem")
        return True
    log("Save failed")
    return False


def build():
    if not open_or_create_level():
        return False
    clear_actors()

    # 24 m x 24 m hub room, 4 m high.
    spawn_block((0.0, 0.0, -10.0), (2400.0, 2400.0, 20.0), "SectorFloor")
    spawn_block((1200.0, 0.0, 200.0), (40.0, 2400.0, 400.0), "SectorWall_East")
    spawn_block((-1200.0, 0.0, 200.0), (40.0, 2400.0, 400.0), "SectorWall_West")
    spawn_block((0.0, 1200.0, 200.0), (2400.0, 40.0, 400.0), "SectorWall_North")
    spawn_block((0.0, -1200.0, 200.0), (2400.0, 40.0, 400.0), "SectorWall_South")

    # Two simple station markers show the selectable destinations in the hub.
    spawn_block((-420.0, 420.0, 80.0), (240.0, 240.0, 160.0), "StationMarker_Derelict")
    spawn_block((420.0, 420.0, 80.0), (240.0, 240.0, 160.0), "StationMarker_Corporate")

    for index, location in enumerate([(0.0, 0.0, 520.0), (-600.0, 0.0, 380.0), (600.0, 0.0, 380.0)]):
        lamp = spawn(unreal.PointLight, location, label="SectorLamp_%d" % index)
        set_light(light_component(lamp, unreal.PointLightComponent), 9000.0, 1600.0)

    skylight = spawn(unreal.SkyLight, (0.0, 0.0, 420.0), label="SectorFillLight")
    set_light(light_component(skylight, unreal.SkyLightComponent), 1.2)

    start = spawn(unreal.PlayerStart, (0.0, -760.0, 110.0), (0.0, 90.0, 0.0), "PlayerStart")
    if start is None:
        return False

    saved = save_level()
    write_report(start)
    return saved


def write_report(start):
    report_path = unreal.Paths.project_saved_dir() + "SectorLevelReport.txt"
    actors = list(actor_subsystem().get_all_level_actors())
    lines = [
        "Level: " + MAP_PATH,
        "PlayerStart: " + str(start.get_actor_location()),
        "PlayerStart rotation: pitch %.1f yaw %.1f roll %.1f" % (
            start.get_actor_rotation().pitch, start.get_actor_rotation().yaw, start.get_actor_rotation().roll
        ),
        "Actor count: %d" % len(actors),
        "",
    ]
    for actor in actors:
        lines.append("%-28s %s" % (actor.get_actor_label(), actor.get_actor_location()))
    with open(report_path, "w", encoding="utf-8") as handle:
        handle.write("\n".join(lines))
    log("Report written to " + report_path)


if __name__ == "__main__":
    if not build():
        raise RuntimeError("Sector level build failed")
