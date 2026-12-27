"""Rebuild the vault clip with the two-hand rifle hold and hand closure and reimport only the clip.

Steps:
1. Run Scripts/Python/edit_weapon_holds.js --vault on the raw vault GLB so both arms
   carry the rifle across the chest, Scripts/Python/close_hands_on_weapon.js on the hold
   GLB and Scripts/Python/normalize_shared_skeleton.js on the closed-hand GLB.
2. Import the animation from the shared-skeleton GLB onto the existing
   /Game/Characters/Marine/SK_Chr_Marine_Skeleton (animation only, no mesh, no skeleton).
3. Replace /Game/Animations/AS_Vault (root motion on) and rebuild /Game/Animations/AM_Vault
   on the same skeleton.

The Marine Light mesh, the shared skeleton, the physics asset, the material and every
other animation asset are left unchanged.

Run headless:
  UnrealEditor-Cmd.exe <project>.uproject -run=pythonscript -script="Scripts/Python/reimport_vault_animation.py"
"""

import os
import shutil
import subprocess
from pathlib import Path

import unreal

PROJECT_ROOT = Path(__file__).resolve().parents[2]
SOURCE_ROOT = PROJECT_ROOT / "Saved" / "AssetGen" / "vault_animation"
RAW_ANIM_GLB = SOURCE_ROOT / "marine_armor_light_Vault_with_Rifle.glb"
HOLD_ANIM_GLB = SOURCE_ROOT / "marine_armor_light_Vault_with_Rifle_Hold.glb"
GRIP_ANIM_GLB = SOURCE_ROOT / "marine_armor_light_Vault_with_Rifle_Grip.glb"
NORM_ANIM_GLB = SOURCE_ROOT / "marine_armor_light_Vault_with_Rifle_Grip_Shared.glb"
HOLD_SCRIPT = PROJECT_ROOT / "Scripts" / "Python" / "edit_weapon_holds.js"
GRIP_SCRIPT = PROJECT_ROOT / "Scripts" / "Python" / "close_hands_on_weapon.js"
NORM_SCRIPT = PROJECT_ROOT / "Scripts" / "Python" / "normalize_shared_skeleton.js"
GROUND_SCRIPT = PROJECT_ROOT / "Scripts" / "Python" / "ground_animations.js"
REPORT_PATH = PROJECT_ROOT / "Saved" / "AssetImports" / "vault_animation_reimport.txt"

IMPORT_FOLDER = "/Game/Animations/_VaultAnimImport"
ANIM_FOLDER = "/Game/Animations"
SEQUENCE_PATH = "/Game/Animations/AS_Vault"
MONTAGE_PATH = "/Game/Animations/AM_Vault"
SKELETON_PATH = "/Game/Characters/Marine/SK_Chr_Marine_Skeleton"
KEEP_PATHS = (
    "/Game/Characters/Marine/SK_Chr_Marine_Light",
    "/Game/Characters/Marine/SK_Chr_Marine_Light_PhysicsAsset",
    "/Game/Characters/Marine/SK_Chr_Marine_Medium",
    "/Game/Characters/Marine/SK_Chr_Marine_Heavy",
    "/Game/Characters/Marine/SK_Chr_Marine_Skeleton",
)
CLIP_KEY = "Vault_with_Rifle"
MIN_SECONDS = 0.5

LINES = []


def log(message):
    line = "[SR-VaultAnimImport] " + message
    LINES.append(line)
    unreal.log(line)


def warn(message):
    line = "[SR-VaultAnimImport] WARNING: " + message
    LINES.append(line)
    unreal.log_warning(line)


def try_set(obj, name, value):
    try:
        obj.set_editor_property(name, value)
        return True
    except Exception as error:  # noqa: BLE001
        warn("could not set %s: %s" % (name, error))
        return False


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


def find_js_runtime():
    for name in ("node", "bun"):
        path = shutil.which(name)
        if path:
            return [path]
    for candidate in (os.environ.get("FREEBUFF_BUN"), r"C:\Program Files\nodejs\node.exe"):
        if candidate and Path(candidate).is_file():
            return [candidate]
    return None


def run_js(runtime, label, script, source, dest, extra=None):
    if not script.is_file():
        warn("missing script: %s" % script)
        return False
    if dest.exists():
        dest.unlink()
    result = subprocess.run(
        runtime + [str(script), str(source), str(dest)] + list(extra or []),
        cwd=str(PROJECT_ROOT), capture_output=True, text=True)
    for line in (result.stdout or "").splitlines():
        log("%s: %s" % (label, line))
    if result.returncode != 0 or not dest.is_file() or dest.stat().st_size == 0:
        warn("%s failed (%d): %s" % (
            label, result.returncode, (result.stderr or result.stdout or "").strip()))
        return False
    return True


def build_closed_clip():
    runtime = find_js_runtime()
    if not runtime:
        warn("no JavaScript runtime found")
        return False
    if not run_js(runtime, "vault rifle hold", HOLD_SCRIPT, RAW_ANIM_GLB, HOLD_ANIM_GLB, ["--vault"]):
        return False
    if not run_js(runtime, "hand closure", GRIP_SCRIPT, HOLD_ANIM_GLB, GRIP_ANIM_GLB):
        return False
    if not run_js(runtime, "shared skeleton", NORM_SCRIPT, GRIP_ANIM_GLB, NORM_ANIM_GLB):
        return False
    ground_tmp = NORM_ANIM_GLB.with_name(NORM_ANIM_GLB.stem + ".ground.tmp.glb")
    if not run_js(runtime, "vault feet grounding", GROUND_SCRIPT, NORM_ANIM_GLB, ground_tmp):
        return False
    os.replace(ground_tmp, NORM_ANIM_GLB)
    log("rebuilt %s, %s and %s (feet grounded)" % (
        HOLD_ANIM_GLB.name, GRIP_ANIM_GLB.name, NORM_ANIM_GLB.name))
    return True


def import_animation(source, folder, skeleton):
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


def remove_asset(path):
    library = unreal.EditorAssetLibrary
    folder, name = path.rsplit("/", 1)
    retired = folder + "/_Retired_" + name
    if library.does_asset_exist(retired) and not library.delete_asset(retired):
        warn("could not delete retired asset %s" % retired)
        return False
    if not library.does_asset_exist(path):
        return True
    try:
        if not library.rename_asset(path, retired):
            warn("could not retire old asset %s" % path)
            return False
        if not library.delete_asset(retired):
            warn("could not delete retired asset %s" % retired)
            return False
    except Exception as error:  # noqa: BLE001
        warn("could not remove old asset %s: %s" % (path, error))
        return False
    log("removed old asset %s" % path)
    return True


def main():
    library = unreal.EditorAssetLibrary
    if not RAW_ANIM_GLB.is_file():
        warn("missing vault animation GLB: %s" % RAW_ANIM_GLB)
        return 1
    skeleton = library.load_asset(SKELETON_PATH)
    if skeleton is None or not isinstance(skeleton, unreal.Skeleton):
        warn("missing shared Marine skeleton %s" % SKELETON_PATH)
        return 1
    missing_keep = [path for path in KEEP_PATHS if not library.does_asset_exist(path)]
    if missing_keep:
        warn("required Marine assets are missing: %s" % ", ".join(missing_keep))
        return 1
    keep_sizes = {}
    for path in KEEP_PATHS:
        file_path = PROJECT_ROOT / "Content" / (path.replace("/Game/", "") + ".uasset")
        keep_sizes[path] = file_path.stat().st_size if file_path.is_file() else -1

    if not build_closed_clip():
        return 1

    if library.does_directory_exist(IMPORT_FOLDER):
        if not library.delete_directory(IMPORT_FOLDER):
            warn("could not delete old import folder %s" % IMPORT_FOLDER)
            return 1
    if not import_animation(NORM_ANIM_GLB, IMPORT_FOLDER, skeleton):
        return 1
    imported = list_assets(IMPORT_FOLDER)
    for package, name, cls in imported:
        log("imported: %s (%s)" % (package, cls))
    sequences = [(package, name) for package, name, cls in imported if cls == "AnimSequence"]
    if not sequences:
        warn("GLB import created no AnimSequence asset")
        return 1
    picked = None
    for package, name in sequences:
        if CLIP_KEY.lower() in name.lower():
            picked = (package, name)
            break
    if picked is None and len(sequences) == 1:
        picked = sequences[0]
    if picked is None:
        warn("no imported sequence matches %s; imported=%s" % (
            CLIP_KEY, ", ".join(name for _, name in sequences)))
        return 1
    sequence = library.load_asset(picked[0])
    if sequence is None or not isinstance(sequence, unreal.AnimSequence):
        warn("could not load imported sequence %s" % picked[0])
        return 1

    # Imported clips can bind themselves to a new skeleton. Keep the shared Marine
    # skeleton and fail before replacing anything if the binding is different.
    if sequence.get_skeleton() != skeleton:
        bound = sequence.get_skeleton()
        warn("imported clip is not on %s: %s" % (
            SKELETON_PATH, bound.get_path_name() if bound else "None"))
        return 1

    if not remove_asset(MONTAGE_PATH):
        return 1
    if not remove_asset(SEQUENCE_PATH):
        return 1
    collect_garbage()
    still_present = [path for path in (MONTAGE_PATH, SEQUENCE_PATH) if library.does_asset_exist(path)]
    if still_present:
        warn("old vault assets are still present: %s" % ", ".join(still_present))
        return 1

    if not library.rename_asset(sequence.get_path_name(), SEQUENCE_PATH):
        warn("could not move %s to %s" % (sequence.get_path_name(), SEQUENCE_PATH))
        return 1
    sequence = library.load_asset(SEQUENCE_PATH)
    if sequence is None:
        warn("could not load moved sequence %s" % SEQUENCE_PATH)
        return 1
    # The vault clip carries the real forward and upward motion on the root bone.
    try_set(sequence, "enable_root_motion", True)
    try_set(sequence, "force_root_lock", False)
    try_set(sequence, "root_motion_root_lock", unreal.RootMotionRootLock.REF_POSE)
    library.save_loaded_asset(sequence)

    length = sequence.get_play_length()
    sequence_skeleton = sequence.get_editor_property("skeleton")
    root_motion = sequence.get_editor_property("enable_root_motion")
    log("sequence %s: %.3f s, root motion %s, skeleton %s" % (
        SEQUENCE_PATH, length, root_motion,
        sequence_skeleton.get_path_name() if sequence_skeleton else "None"))
    if length <= MIN_SECONDS:
        warn("vault clip is too short: %.3f s" % length)
        return 1
    if sequence_skeleton != skeleton:
        warn("vault clip is not on %s" % SKELETON_PATH)
        return 1
    if not root_motion:
        warn("root motion is not enabled on %s" % SEQUENCE_PATH)
        return 1

    factory = unreal.AnimMontageFactory()
    factory.set_editor_property("target_skeleton", skeleton)
    factory.set_editor_property("source_animation", sequence)
    montage = unreal.AssetToolsHelpers.get_asset_tools().create_asset(
        MONTAGE_PATH.rsplit("/", 1)[1], ANIM_FOLDER, unreal.AnimMontage, factory)
    if montage is None:
        warn("could not create montage %s" % MONTAGE_PATH)
        return 1
    library.save_loaded_asset(montage)
    montage_skeleton = montage.get_editor_property("skeleton")
    log("montage %s: %.3f s, skeleton %s" % (
        MONTAGE_PATH, montage.get_play_length(),
        montage_skeleton.get_path_name() if montage_skeleton else "None"))
    if montage.get_play_length() <= MIN_SECONDS or montage_skeleton != skeleton:
        warn("montage %s is invalid" % MONTAGE_PATH)
        return 1

    if library.does_directory_exist(IMPORT_FOLDER):
        if not library.delete_directory(IMPORT_FOLDER):
            warn("could not delete import folder %s" % IMPORT_FOLDER)
            return 1
    collect_garbage()

    missing = [path for path in (SEQUENCE_PATH, MONTAGE_PATH) + KEEP_PATHS
               if not library.does_asset_exist(path)]
    if missing:
        warn("final assets are missing: %s" % ", ".join(missing))
        return 1
    changed = []
    for path in KEEP_PATHS:
        file_path = PROJECT_ROOT / "Content" / (path.replace("/Game/", "") + ".uasset")
        size = file_path.stat().st_size if file_path.is_file() else -1
        if size != keep_sizes[path]:
            changed.append(path)
    if changed:
        warn("untouched Marine assets changed size: %s" % ", ".join(changed))
        return 1
    log("kept mesh, skeleton and physics assets unchanged: %s" % ", ".join(KEEP_PATHS))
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
    unreal.log("[SR-VaultAnimImport] report written to " + str(REPORT_PATH))
    raise SystemExit(result)
