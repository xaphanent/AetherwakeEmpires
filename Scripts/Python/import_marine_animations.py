"""Import real Marine locomotion and cover clips and build looping montages.

Input comes from Scripts/generate_marine_animations.ps1 in Saved/AssetGen/marine_animations.
The GLB holds ten real clips on the existing Marine rig:
  Idle, Combat_Stance, Crouch_and_Step_Back, Cautious_Crouch_Walk_Backward_inplace,
  Cautious_Crouch_Walk_Forward_inplace, Crouch_Walk_Left_with_Gun_inplace,
  Rifle_Charge_inplace, Walk_Backward_with_Gun_inplace, Walk_Fight_Forward_inplace,
  Walk_Forward_While_Shooting_inplace.

Before any import, this script runs Scripts/build_marine_animations.ps1. That step
rebuilds the weapon-hold, closed-grip, shared-skeleton and Kubold rifle GLBs.

For each clip this script creates:
  /Game/Animations/Marine/AS_<clip>
For each weapon family and body state this script creates a montage:
  /Game/Animations/Marine/AM_<State>_<Family>
The game plays these montages in single-node mode and picks the family variant from
the equipped weapon. The existing procedural weapon mount stays as a supplement.

The Rifle family plays the retargeted Kubold clips in kubold_rifle.glb (built by
retarget_kubold_rifle.js inside build_marine_animations.ps1): Idle, Walk, Run, Sprint
and CoverCrouching (CoverLo_AimR). Low cover and tall walls the raised hold cannot clear use
the low-ready crouch hold (CoverCrouching). Tall cover up to TallCoverAimMaxHeight uses the
raised standing hold (CoverStanding): the Marine stands at the wall and aims over the rim.
Shotgun, Sniper and Pistol use the CoverShooter walk clips (Walk) and backward-run clips
(Backpedal) from cover_shooter.glb (retarget_cover_shooter.js inside build_marine_animations.ps1).
The other states keep the Meshy / hand-edited clips.

Run headless:
  UnrealEditor-Cmd.exe <project>.uproject -run=pythonscript -script="Scripts/Python/import_marine_animations.py"
"""

import json
import shutil
import subprocess
from pathlib import Path

import unreal

PROJECT_ROOT = Path(__file__).resolve().parents[2]
RAW_GLB = PROJECT_ROOT / "Saved" / "AssetGen" / "marine_animations" / "marine_animations.glb"
SHARED_GLB = PROJECT_ROOT / "Saved" / "AssetGen" / "marine_animations" / "marine_animations_shared.glb"
BUILD_SCRIPT = PROJECT_ROOT / "Scripts" / "build_marine_animations.ps1"
STATE_PATH = PROJECT_ROOT / "Saved" / "AssetGen" / "marine_animations" / "state.json"
MANIFEST_PATH = PROJECT_ROOT / "Saved" / "AssetGen" / "marine_animations" / "montage_manifest.json"
REPORT_PATH = PROJECT_ROOT / "Saved" / "AssetImports" / "marine_animation_import.txt"

IMPORT_FOLDER = "/Game/Animations/_MarineAnimImport"
ANIM_FOLDER = "/Game/Animations/Marine"
SHARED_SKELETON_PATH = "/Game/Characters/Marine/SK_Chr_Marine_Skeleton"

FAMILIES = ("Rifle", "Shotgun", "Sniper", "Pistol")
STATES = ("Idle", "Walk", "Run", "Backpedal", "Sprint", "CoverCrouching", "CoverStanding")

# (state, family) -> (source clip key, play rate)
PLAN = {
    ("Idle", "Rifle"): ("Kubold_Rifle_Idle", 1.0),
    # Shotgun and Sniper idle and sprint follow their reference holds (across the chest,
    # low across the body) from the extra hold clips built by edit_weapon_holds.js.
    ("Idle", "Shotgun"): ("Shotgun_Idle", 1.0),
    ("Idle", "Sniper"): ("Sniper_Idle", 0.9),
    ("Idle", "Pistol"): ("Pistol_Idle", 1.0),
    ("Walk", "Rifle"): ("Kubold_Rifle_WalkFwdLoop", 0.9),
    # Shotgun, Sniper and Pistol walk with the CoverShooter walk clips (see COVER_GLB),
    # whose natural strides fit the crouch/aim walk rate rule much better than the old
    # slow Meshy walk clips. Walk rates are tuned from the live cover motion check.
    ("Walk", "Shotgun"): ("Cover_Rifle_WalkForward", 0.93),
    ("Walk", "Sniper"): ("Cover_Rifle_WalkForward", 0.93),
    ("Walk", "Pistol"): ("Cover_Pistol_WalkForward", 1.15),
    ("Run", "Rifle"): ("Kubold_Rifle_RunFwdLoop", 1.2),
    ("Run", "Shotgun"): ("Rifle_Charge_inplace", 1.06),
    ("Run", "Sniper"): ("Rifle_Charge_inplace", 0.9),
    ("Run", "Pistol"): ("Pistol_Run", 1.1),
    # Backpedal: fast backward movement. The rifle uses the retargeted Kubold backward run
    # loop. The old Meshy backward walk clips moved the planted foot at about 160 cm/s
    # against a 430 cm/s backward run; the CoverShooter backward run clips are a real
    # backward run. Rates tuned from the live cover motion check (stride against 430 cm/s).
    ("Backpedal", "Rifle"): ("Kubold_Rifle_RunBwdLoop", 1.2),
    ("Backpedal", "Shotgun"): ("Cover_Rifle_RunBackward", 1.83),
    ("Backpedal", "Sniper"): ("Cover_Rifle_RunBackward", 1.83),
    ("Backpedal", "Pistol"): ("Cover_Pistol_RunBackward", 1.75),
    ("Sprint", "Rifle"): ("Kubold_Rifle_SprintLoop", 1.67),
    ("Sprint", "Shotgun"): ("Shotgun_Sprint", 1.24),
    ("Sprint", "Sniper"): ("Sniper_Sprint", 1.05),
    ("Sprint", "Pistol"): ("Pistol_Run", 1.28),
    ("CoverCrouching", "Rifle"): ("Kubold_CoverLo_AimR", 1.0),
    ("CoverCrouching", "Shotgun"): ("Crouch_and_Step_Back", 0.65),
    ("CoverCrouching", "Sniper"): ("Sniper_CoverCrouching", 0.65),
    ("CoverCrouching", "Pistol"): ("Pistol_CoverCrouching", 0.8),
    # Raised standing hold at tall cover: the Marine stands at the wall and aims over the rim.
    ("CoverStanding", "Rifle"): ("Kubold_CoverStanding", 1.0),
    ("CoverStanding", "Shotgun"): ("Shotgun_CoverStanding", 1.0),
    ("CoverStanding", "Sniper"): ("Sniper_CoverStanding", 1.0),
    ("CoverStanding", "Pistol"): ("Pistol_CoverStanding", 1.0),
}

# Extra clips live outside the shared edit GLB. One GLB can hold several clips; each key
# picks its clip by name from the GLB it lists.
PISTOL_GLB = PROJECT_ROOT / "Saved" / "AssetGen" / "marine_animations" / "marine_animations_pistol.glb"
KUBOLD_GLB = PROJECT_ROOT / "Saved" / "AssetGen" / "marine_animations" / "kubold_rifle.glb"
COVER_GLB = PROJECT_ROOT / "Saved" / "AssetGen" / "marine_animations" / "cover_shooter.glb"
EXTRA_CLIPS = {
    "Pistol_Idle": PISTOL_GLB,
    "Pistol_Walk": PISTOL_GLB,
    "Pistol_Backpedal": PISTOL_GLB,
    "Pistol_Run": PISTOL_GLB,
    "Pistol_CoverCrouching": PISTOL_GLB,
    "Pistol_CoverStanding": PISTOL_GLB,
    # Shotgun and Sniper reference holds, built into the same extra GLB as the pistol clips.
    "Shotgun_Idle": PISTOL_GLB,
    "Shotgun_Sprint": PISTOL_GLB,
    "Sniper_Idle": PISTOL_GLB,
    "Sniper_Sprint": PISTOL_GLB,
    "Shotgun_CoverStanding": PISTOL_GLB,
    "Sniper_CoverStanding": PISTOL_GLB,
    "Sniper_CoverCrouching": PISTOL_GLB,
    # Kubold rifle set, retargeted onto the shared skeleton (Scripts/Python/retarget_kubold_rifle.js).
    "Kubold_Rifle_Idle": KUBOLD_GLB,
    "Kubold_Rifle_WalkFwdLoop": KUBOLD_GLB,
    "Kubold_Rifle_RunFwdLoop": KUBOLD_GLB,
    "Kubold_Rifle_RunBwdLoop": KUBOLD_GLB,
    "Kubold_Rifle_SprintLoop": KUBOLD_GLB,
    "Kubold_CoverLo_AimR": KUBOLD_GLB,
    "Kubold_CoverStanding": KUBOLD_GLB,
    # CoverShooter Unity clips retargeted onto the shared skeleton (retarget_cover_shooter.js).
    "Cover_Rifle_WalkForward": COVER_GLB,
    "Cover_Rifle_RunBackward": COVER_GLB,
    "Cover_Pistol_WalkForward": COVER_GLB,
    "Cover_Pistol_RunBackward": COVER_GLB,
}

LINES = []


def log(message):
    line = "[SR-MarineAnimImport] " + message
    LINES.append(line)
    unreal.log(line)


def warn(message):
    line = "[SR-MarineAnimImport] WARNING: " + message
    LINES.append(line)
    unreal.log_warning(line)


def collect_garbage():
    unreal.SystemLibrary.collect_garbage()


def list_assets(folder):
    library = unreal.EditorAssetLibrary
    if not library.does_directory_exist(folder):
        return []
    result = []
    for item in library.list_assets(folder, recursive=True, include_folder=False):
        data = library.find_asset_data(item)
        try:
            package = str(data.package_name)
        except Exception:  # noqa: BLE001
            package = str(item)
        try:
            cls = str(data.asset_class_path.asset_name)
        except Exception:  # noqa: BLE001
            cls = str(data.asset_class)
        result.append((package, str(data.asset_name), cls))
    return result


def try_set(obj, name, value):
    try:
        obj.set_editor_property(name, value)
        return True
    except Exception as error:  # noqa: BLE001
        warn("could not set %s on %s: %s" % (name, obj.get_name(), error))
        return False


def import_glb(source, folder, skeleton):
    pipeline = unreal.InterchangeGenericAssetsPipeline()
    skeletal = pipeline.get_editor_property("common_skeletal_meshes_and_animations_properties")
    skeletal.set_editor_property("skeleton", skeleton)
    skeletal.set_editor_property("try_auto_select_skeleton", False)
    skeletal.set_editor_property("import_only_animations", True)
    mesh_pipeline = pipeline.get_editor_property("mesh_pipeline")
    mesh_pipeline.set_editor_property("import_skeletal_meshes", False)
    mesh_pipeline.set_editor_property("import_static_meshes", False)
    anim_pipeline = pipeline.get_editor_property("animation_pipeline")
    anim_pipeline.set_editor_property("import_animations", True)
    anim_pipeline.set_editor_property("import_bone_tracks", True)
    params = unreal.ImportAssetParameters()
    params.set_editor_property("is_automated", True)
    params.set_editor_property("replace_existing", True)
    params.get_editor_property("override_pipelines").append(
        unreal.SoftObjectPath(pipeline.get_path_name()))
    source_data = unreal.InterchangeManager.create_source_data(str(source))
    manager = unreal.InterchangeManager.get_interchange_manager_scripted()
    result = manager.import_asset(folder, source_data, params)
    if not result:
        warn("Interchange import returned no assets for %s" % source)
        return False
    return True


def match_key(asset_name, keys):
    name = asset_name.lower()
    for key in sorted(keys, key=len, reverse=True):
        if name == key.lower() or name.endswith("_" + key.lower()) or key.lower() in name:
            return key
    return None


def build_edited_clips():
    if not BUILD_SCRIPT.is_file():
        warn("missing animation build script: %s" % BUILD_SCRIPT)
        return False
    powershell = shutil.which("powershell.exe") or shutil.which("pwsh")
    if not powershell:
        warn("PowerShell was not found for %s" % BUILD_SCRIPT)
        return False
    result = subprocess.run(
        [powershell, "-NoProfile", "-ExecutionPolicy", "Bypass", "-File", str(BUILD_SCRIPT)],
        cwd=str(PROJECT_ROOT), capture_output=True, text=True)
    for line in (result.stdout or "").splitlines():
        log("build: " + line)
    for line in (result.stderr or "").splitlines():
        if line.strip():
            log("build error: " + line)
    if result.returncode != 0:
        warn("animation build failed (%d): %s" % (
            result.returncode, (result.stderr or result.stdout or "").strip()))
        return False
    for path in [SHARED_GLB] + list(EXTRA_CLIPS.values()):
        if not path.is_file() or path.stat().st_size == 0:
            warn("animation build did not write %s" % path)
            return False
    log("built edited animation GLBs before import")
    return True


def main():
    library = unreal.EditorAssetLibrary
    if not RAW_GLB.is_file():
        warn("missing animation GLB: %s" % RAW_GLB)
        return 1
    if not STATE_PATH.is_file():
        warn("missing animation state: %s" % STATE_PATH)
        return 1
    state = json.loads(STATE_PATH.read_text(encoding="utf-8"))
    action_keys = [a["key"] for a in state.get("actions", [])]
    if not action_keys:
        warn("no action keys in %s" % STATE_PATH)
        return 1

    skeleton = library.load_asset(SHARED_SKELETON_PATH)
    if skeleton is None or not isinstance(skeleton, unreal.Skeleton):
        warn("missing shared Marine skeleton %s" % SHARED_SKELETON_PATH)
        return 1

    if not build_edited_clips():
        return 1

    for folder in (IMPORT_FOLDER, ANIM_FOLDER):
        if library.does_directory_exist(folder):
            if not library.delete_directory(folder):
                warn("could not delete old folder %s" % folder)
                return 1
            log("removed old folder %s" % folder)
    collect_garbage()

    if not import_glb(SHARED_GLB, IMPORT_FOLDER, skeleton):
        return 1

    imported = list_assets(IMPORT_FOLDER)
    for package, name, cls in imported:
        log("imported: %s (%s)" % (package, cls))
    imported_sequences = [(package, name) for package, name, cls in imported if cls == "AnimSequence"]
    if not imported_sequences:
        warn("GLB import created no AnimSequence assets")
        return 1

    # Name -> final sequence asset.
    sequences = {}
    used = set()
    for key in action_keys:
        found = None
        for package, name in imported_sequences:
            if package in used:
                continue
            if match_key(name, [key]) == key:
                found = (package, name)
                break
        if found is None:
            # Fall back to a loose name match (handles importer suffixes).
            key_parts = key.lower().replace("_inplace", "")
            for package, name in imported_sequences:
                if package in used:
                    continue
                if key_parts in name.lower() or name.lower() in key.lower():
                    found = (package, name)
                    break
        if found is None:
            warn("no imported clip matched action key %s; imported=%s" % (
                key, ", ".join(name for _, name in imported_sequences)))
            return 1
        package, name = found
        used.add(package)
        sequences[key] = library.load_asset(package)
        log("matched %s -> %s (%s)" % (key, package, name))
    if len(sequences) != len(action_keys):
        warn("matched %d clips, expected %d" % (len(sequences), len(action_keys)))
        return 1

    library.make_directory(ANIM_FOLDER)
    final_sequences = {}
    for key in action_keys:
        seq = sequences[key]
        # All clips drive in-place body motion; the character movement component moves
        # the capsule. Lock the root so no clip drags the mesh out of the capsule.
        try_set(seq, "enable_root_motion", False)
        try_set(seq, "force_root_lock", True)
        try_set(seq, "root_motion_root_lock", unreal.RootMotionRootLock.REF_POSE)
        dest = ANIM_FOLDER + "/AS_" + key
        if not library.rename_asset(seq.get_path_name(), dest):
            warn("could not move %s to %s" % (seq.get_path_name(), dest))
            return 1
        moved = library.load_asset(dest)
        if moved is None:
            warn("could not load moved sequence %s" % dest)
            return 1
        library.save_loaded_asset(moved)
        length = moved.get_play_length()
        if length <= 0.05:
            warn("clip %s is too short: %.3f s" % (dest, length))
            return 1
        final_sequences[key] = moved
        log("sequence %s: %.3f s" % (dest, length))

    extra_imports = {}
    extra_folders = []
    for key, extra_path in EXTRA_CLIPS.items():
        if not extra_path.is_file():
            warn("missing extra animation GLB for %s: %s" % (key, extra_path))
            return 1
        if extra_path not in extra_imports:
            extra_folder = IMPORT_FOLDER + "_" + extra_path.stem
            if library.does_directory_exist(extra_folder):
                library.delete_directory(extra_folder)
            if not import_glb(extra_path, extra_folder, skeleton):
                return 1
            extra_folders.append(extra_folder)
            extra_imports[extra_path] = [(package, name) for package, name, cls in list_assets(extra_folder)
                                         if cls == "AnimSequence"]
            log("extra GLB %s created %d sequences" % (extra_path.name, len(extra_imports[extra_path])))
        candidates = extra_imports[extra_path]
        if not candidates:
            warn("extra animation GLB created no AnimSequence: %s" % extra_path)
            return 1
        picked = None
        for candidate in candidates:
            if match_key(candidate[1], [key]) == key:
                picked = candidate
                break
        if picked is None and len(candidates) == 1:
            picked = candidates[0]
        if picked is None:
            warn("no sequence in %s matches %s; imported=%s" % (
                extra_path.name, key, ", ".join(name for _package, name in candidates)))
            return 1
        candidates.remove(picked)
        seq = library.load_asset(picked[0])
        if seq is None:
            warn("could not load extra sequence %s from %s" % (picked[0], extra_path))
            return 1
        try_set(seq, "enable_root_motion", False)
        if extra_path == KUBOLD_GLB:
            # The Kubold clips keep the authored pelvis (root bone) rotation and bob: the
            # bladed rifle stance, the crouch lean and the stride lean. Do not lock the root
            # bone to the reference pose. The retarget removed the forward drift, so the
            # capsule still drives the travel and the clips stay in place.
            try_set(seq, "force_root_lock", False)
        else:
            try_set(seq, "force_root_lock", True)
            try_set(seq, "root_motion_root_lock", unreal.RootMotionRootLock.REF_POSE)
        dest = ANIM_FOLDER + "/AS_" + key
        if not library.rename_asset(seq.get_path_name(), dest):
            warn("could not move extra clip %s to %s" % (seq.get_path_name(), dest))
            return 1
        moved = library.load_asset(dest)
        length = moved.get_play_length() if moved else 0.0
        if moved is None or length <= 0.05:
            warn("extra clip %s is invalid: %.3f s" % (dest, length))
            return 1
        if moved.get_skeleton() != skeleton:
            warn("extra clip %s is not on the Marine skeleton" % dest)
            return 1
        library.save_loaded_asset(moved)
        final_sequences[key] = moved
        log("extra sequence %s: %.3f s <- %s (%s)" % (dest, length, extra_path.name, picked[1]))
    for extra_folder in extra_folders:
        if library.does_directory_exist(extra_folder):
            library.delete_directory(extra_folder)

    manifest = {"source_glb": str(SHARED_GLB), "states": {}, "families": list(FAMILIES)}
    montage_count = 0
    for state_name in STATES:
        manifest["states"][state_name] = {}
        for family in FAMILIES:
            key, rate = PLAN[(state_name, family)]
            source_seq = final_sequences[key]
            montage_name = "AM_%s_%s" % (state_name, family)
            montage_path = ANIM_FOLDER + "/" + montage_name
            factory = unreal.AnimMontageFactory()
            factory.set_editor_property("target_skeleton", skeleton)
            factory.set_editor_property("source_animation", source_seq)
            montage = unreal.AssetToolsHelpers.get_asset_tools().create_asset(
                montage_name, ANIM_FOLDER, unreal.AnimMontage, factory)
            if montage is None:
                warn("could not create montage %s" % montage_path)
                return 1
            library.save_loaded_asset(montage)
            play_length = montage.get_play_length()
            montage_skeleton = montage.get_skeleton()
            if play_length <= 0.05 or montage_skeleton != skeleton:
                warn("montage %s is invalid: length %.3f skeleton %s" % (
                    montage_path, play_length,
                    montage_skeleton.get_path_name() if montage_skeleton else "None"))
                return 1
            manifest["states"][state_name][family] = {
                "montage": montage_path,
                "sequence": ANIM_FOLDER + "/AS_" + key,
                "rate": rate,
                "length": play_length,
            }
            montage_count += 1
            log("montage %s <- AS_%s (%.3f s, rate %.2f)" % (
                montage_path, key, play_length, rate))

    if library.does_directory_exist(IMPORT_FOLDER):
        if not library.delete_directory(IMPORT_FOLDER):
            warn("could not delete import folder %s" % IMPORT_FOLDER)
            return 1
    collect_garbage()

    MANIFEST_PATH.parent.mkdir(parents=True, exist_ok=True)
    MANIFEST_PATH.write_text(json.dumps(manifest, indent=2), encoding="utf-8")

    missing = []
    for key in action_keys:
        if not library.does_asset_exist(ANIM_FOLDER + "/AS_" + key):
            missing.append(ANIM_FOLDER + "/AS_" + key)
    for key in EXTRA_CLIPS:
        if not library.does_asset_exist(ANIM_FOLDER + "/AS_" + key):
            missing.append(ANIM_FOLDER + "/AS_" + key)
    for state_name in STATES:
        for family in FAMILIES:
            path = ANIM_FOLDER + "/AM_%s_%s" % (state_name, family)
            if not library.does_asset_exist(path):
                missing.append(path)
    if missing:
        warn("final assets are missing: %s" % ", ".join(missing))
        return 1
    log("created %d sequences and %d montages on %s" % (
        len(action_keys) + len(EXTRA_CLIPS), montage_count, SHARED_SKELETON_PATH))
    log("result: PASS")
    return 0


if __name__ == "__main__":
    result = 1
    try:
        result = main()
    except Exception as error:  # noqa: BLE001
        warn("import failed: %s" % error)
        result = 1
    REPORT_PATH.parent.mkdir(parents=True, exist_ok=True)
    REPORT_PATH.write_text("\n".join(LINES) + "\n", encoding="utf-8")
    unreal.log("[SR-MarineAnimImport] report written to " + str(REPORT_PATH))
    raise SystemExit(result)
