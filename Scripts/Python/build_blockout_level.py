"""Build the M1 blockout cover test level for Aetherwake Empires.

Run headless:
  UnrealEditor-Cmd.exe <project>.uproject -run=pythonscript -script="Scripts/Python/build_blockout_level.py"

The level is generated from numbers, so it survives a re-run and stays consistent.
Layout is designed to test: low cover, high cover, vaultable crates, cover-to-cover
distance, an open lane, and a non-vaultable wall.
"""

import unreal

MAP_PATH = "/Game/Maps/L_CoverTest"
CUBE = "/Engine/BasicShapes/Cube.Cube"

_actor_subsystem = None
_level_subsystem = None


def log(message):
    unreal.log("[SR-Blockout] " + message)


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


def reset_current_level():
    """Delete every actor so a re-run rebuilds the same level instead of stacking copies."""
    actors = list(actor_subsystem().get_all_level_actors())
    for actor in actors:
        actor_subsystem().destroy_actor(actor)
    log("Cleared %d existing actors" % len(actors))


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
        log("Failed to spawn " + str(actor_class))
        return None
    if label:
        actor.set_actor_label(label)
    return actor


def spawn_block(location, size_cm, label=None):
    """Axis aligned blockout box. size_cm is full width in X, Y, Z."""
    actor = spawn(unreal.StaticMeshActor, location, label=label)
    if actor is None:
        return None

    component = actor.static_mesh_component
    component.set_mobility(unreal.ComponentMobility.MOVABLE)
    component.set_editor_property("static_mesh", unreal.load_asset(CUBE))
    actor.set_actor_scale3d(unreal.Vector(size_cm[0] / 100.0, size_cm[1] / 100.0, size_cm[2] / 100.0))
    component.set_mobility(unreal.ComponentMobility.STATIC)
    return actor


def spawn_cover(location, yaw, height, half_width, label):
    cover_class = getattr(unreal, "SRCoverActor", None)
    if cover_class is None:
        log("SRCoverActor is not available. Compile the AetherwakeEmpires module first.")
        return None

    actor = spawn(cover_class, location, (0.0, yaw, 0.0), label=label)
    if actor is None:
        return None

    actor.set_editor_property("CoverHeight", float(height))
    actor.set_editor_property("CoverHalfWidth", float(half_width))
    actor.set_editor_property("CoverDepth", 60.0)
    actor.rebuild_cover_mesh()
    return actor


def light_component(actor, component_class):
    """Python component accessor names differ per light class, so look the component up."""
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


def add_lights():
    sun = spawn(unreal.DirectionalLight, (0.0, 0.0, 800.0), (-48.0, 35.0, 0.0), "Sun")
    set_light(light_component(sun, unreal.DirectionalLightComponent), 5.0)

    for index, location in enumerate([(0.0, 0.0, 500.0), (600.0, 600.0, 400.0), (-600.0, -600.0, 400.0)]):
        lamp = spawn(unreal.PointLight, location, label="StationLamp_%d" % index)
        set_light(light_component(lamp, unreal.PointLightComponent), 12000.0, 1800.0)

    skylight = spawn(unreal.SkyLight, (0.0, 0.0, 400.0), label="FillLight")
    set_light(light_component(skylight, unreal.SkyLightComponent), 1.0)


def build():
    reset_current_level()

    # Floor and perimeter walls: 40 m x 40 m room, 4 m high.
    spawn_block((0.0, 0.0, -10.0), (4000.0, 4000.0, 20.0), "Floor")
    spawn_block((2000.0, 0.0, 200.0), (40.0, 4000.0, 400.0), "Wall_East")
    spawn_block((-2000.0, 0.0, 200.0), (40.0, 4000.0, 400.0), "Wall_West")
    spawn_block((0.0, 2000.0, 200.0), (4000.0, 40.0, 400.0), "Wall_North")
    spawn_block((0.0, -2000.0, 200.0), (4000.0, 40.0, 400.0), "Wall_South")

    # Cover pieces. Yaw 180 = the face looks down -X, towards the PlayerStart.
    spawn_cover((0.0, 0.0, 0.0), 180.0, 95.0, 200.0, "Cover_Low_A")
    spawn_cover((600.0, 0.0, 0.0), 180.0, 160.0, 250.0, "Cover_High_B")
    spawn_cover((0.0, 700.0, 0.0), 180.0, 110.0, 150.0, "Cover_Vault_C")
    spawn_cover((0.0, -700.0, 0.0), 180.0, 220.0, 250.0, "Cover_Wall_D")
    spawn_cover((-600.0, 250.0, 0.0), 90.0, 105.0, 180.0, "Cover_Low_E")
    spawn_cover((1100.0, 700.0, 0.0), 180.0, 150.0, 200.0, "Cover_High_F")
    # 6 m west of Cover_Low_A, facing east so a Marine in cover A can dash to it
    # without crossing a mesh. The self-test uses this pair for cover-to-cover.
    spawn_cover((-600.0, 0.0, 0.0), 0.0, 160.0, 250.0, "Cover_C2C_G")

    # A raised firing step: vault up, fight from height.
    spawn_block((1200.0, -600.0, 25.0), (600.0, 600.0, 50.0), "FiringStep")

    # Loot and objective markers come with the station generator. This is geometry only.

    add_lights()
    spawn(unreal.PlayerStart, (-800.0, 0.0, 120.0), (0.0, 0.0, 0.0), "PlayerStart")

    saved = save_level()
    write_report()
    return saved


def write_report():
    """Plain text report so the build can be checked without opening the editor."""
    report_path = unreal.Paths.project_saved_dir() + "BlockoutReport.txt"
    actors = list(actor_subsystem().get_all_level_actors())
    lines = ["Level: " + MAP_PATH, "Actor count: %d" % len(actors), ""]

    for actor in actors:
        label = actor.get_actor_label()
        location = actor.get_actor_location()
        line = "%-22s %s" % (label, location)
        if isinstance(actor, getattr(unreal, "SRCoverActor", ())):
            line += "  height=%.0f halfwidth=%.0f slots=%d" % (
                actor.get_editor_property("CoverHeight"),
                actor.get_editor_property("CoverHalfWidth"),
                len(actor.get_slots()),
            )
        lines.append(line)

    with open(report_path, "w", encoding="utf-8") as handle:
        handle.write("\n".join(lines))
    log("Report written to " + report_path)


if __name__ == "__main__":
    build()
