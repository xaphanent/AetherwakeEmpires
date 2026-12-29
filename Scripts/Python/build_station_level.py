"""Create the playable station map for Aetherwake Empires.

Run headless:
  UnrealEditor-Cmd.exe <project>.uproject -run=pythonscript -script="Scripts/Python/build_station_level.py"

The map holds one station generator actor (seed 100, built at BeginPlay) and one PlayerStart in
the Bridge room of that seed. The station generator builds its rooms, corridors, doors, cover,
floors, walls and ceilings into the empty level when the game starts.
"""

import unreal

MAP_PATH = "/Game/Maps/L_Station"
STATION_SEED = 100
# Derelict stations use creepy low light. Set True for a clean corporate station with normal power.
STATION_CORPORATE = False
# Bridge cells (14,14)-(21,21) in seed 100: world centre (-1000, -1000), floor top at Z 0.
PLAYER_START = (-1000.0, -1000.0, 110.0)
PLAYER_YAW = 90.0

_actor_subsystem = None
_level_subsystem = None


def log(message):
    unreal.log("[SR-StationLevel] " + message)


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
    # the PlayerStart, which points the third-person camera boom straight down.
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

    generator_class = getattr(unreal, "SRStationGenerator", None)
    if generator_class is None:
        log("SRStationGenerator is not available. Compile the AetherwakeEmpires module first.")
        return False
    generator = spawn(generator_class, (0.0, 0.0, 0.0), label="StationGenerator")
    if generator is None:
        return False
    generator.set_editor_property("Seed", STATION_SEED)
    generator.set_editor_property("bBuildOnBeginPlay", True)
    generator.set_editor_property("bCorporate", STATION_CORPORATE)
    # Staged kit review chain (cross junction and airlock) beside the station for visual checks.
    generator.set_editor_property("bVisualKitReviewPass", True)
    # Place the cargo bay shell in Cargo rooms as part of the playable station.
    generator.set_editor_property("bVisualCargoBayPass", True)

    start = spawn(unreal.PlayerStart, PLAYER_START, (0.0, PLAYER_YAW, 0.0), "PlayerStart")
    if start is None:
        return False

    saved = save_level()
    write_report(generator, start)
    return saved


def write_report(generator, start):
    report_path = unreal.Paths.project_saved_dir() + "StationLevelReport.txt"
    actors = list(actor_subsystem().get_all_level_actors())
    lines = [
        "Level: " + MAP_PATH,
        "Station generator: seed %d, build on begin play %s, corporate %s, kit review %s, cargo bay %s" % (
            generator.get_editor_property("Seed"),
            generator.get_editor_property("bBuildOnBeginPlay"),
            generator.get_editor_property("bCorporate"),
            generator.get_editor_property("bVisualKitReviewPass"),
            generator.get_editor_property("bVisualCargoBayPass"),
        ),
        "Playable station kit: corridor straight, corner, T junction, cross junction, airlock, cargo bay",
        "PlayerStart: " + str(start.get_actor_location()),
        "PlayerStart rotation: pitch %.1f yaw %.1f roll %.1f" % (
            start.get_actor_rotation().pitch, start.get_actor_rotation().yaw, start.get_actor_rotation().roll
        ),
        "Actor count: %d" % len(actors),
        "",
    ]
    for actor in actors:
        lines.append("%-22s %s" % (actor.get_actor_label(), actor.get_actor_location()))
    with open(report_path, "w", encoding="utf-8") as handle:
        handle.write("\n".join(lines))
    log("Report written to " + report_path)


if __name__ == "__main__":
    build()
