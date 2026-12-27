"""Import the rigged Marine and real vault animation from Meshy into Unreal.

Input comes from Scripts/generate_vault_animation.ps1 in Saved/AssetGen/vault_animation.
- Animation GLB (contains the rigged mesh, UE5 Mannequin skeleton, and Vault_with_Rifle
  clip) is imported through Interchange.
- Mesh -> /Game/Characters/Marine/SK_Chr_Marine_Light
- Skeleton -> /Game/Characters/Marine/SK_Chr_Marine_Skeleton
- Animation -> /Game/Animations/AS_Vault
- /Game/Animations/AM_Vault is rebuilt as a montage on that skeleton, replacing the
  engine cube timing placeholder.

Run headless:
  UnrealEditor-Cmd.exe <project>.uproject -run=pythonscript -script="Scripts/Python/import_vault_assets.py"
"""

import os
import shutil
import subprocess
from pathlib import Path

import unreal

PROJECT_ROOT = Path(__file__).resolve().parents[2]
SOURCE_ROOT = PROJECT_ROOT / "Saved" / "AssetGen" / "vault_animation"
RAW_ANIM_GLB = SOURCE_ROOT / "marine_armor_light_Vault_with_Rifle.glb"
GRIP_ANIM_GLB = SOURCE_ROOT / "marine_armor_light_Vault_with_Rifle_Grip.glb"
NORM_ANIM_GLB = SOURCE_ROOT / "marine_armor_light_Vault_with_Rifle_Grip_Shared.glb"
GRIP_SCRIPT = PROJECT_ROOT / "Scripts" / "Python" / "close_hands_on_weapon.js"
NORM_SCRIPT = PROJECT_ROOT / "Scripts" / "Python" / "normalize_shared_skeleton.js"
GROUND_SCRIPT = PROJECT_ROOT / "Scripts" / "Python" / "ground_animations.js"
REPORT_PATH = PROJECT_ROOT / "Saved" / "AssetImports" / "vault_animation_import.txt"

IMPORT_FOLDER = "/Game/Characters/Marine/_VaultImport"
MESH_PATH = "/Game/Characters/Marine/SK_Chr_Marine_Light"
SKELETON_PATH = "/Game/Characters/Marine/SK_Chr_Marine_Skeleton"
PHYSICS_PATH = "/Game/Characters/Marine/SK_Chr_Marine_Light_PhysicsAsset"
ANIM_FOLDER = "/Game/Animations"
SEQUENCE_PATH = "/Game/Animations/AS_Vault"
MONTAGE_PATH = "/Game/Animations/AM_Vault"
MARINE_MATERIAL_PATH = "/Game/Materials/M_SR_MarineArmor"

LINES = []


def log(message):
    line = "[SR-VaultImport] " + message
    LINES.append(line)
    unreal.log(line)


def warn(message):
    line = "[SR-VaultImport] WARNING: " + message
    LINES.append(line)
    unreal.log_warning(line)


def try_set(obj, name, value):
    try:
        obj.set_editor_property(name, value)
        return True
    except Exception as error:  # noqa: BLE001
        warn("could not set %s: %s" % (name, error))
        return False


def asset_class(data):
    try:
        return str(data.asset_class_path.asset_name)
    except Exception:  # noqa: BLE001
        return str(data.asset_class)


def package_path(data):
    try:
        return str(data.package_name)
    except Exception:  # noqa: BLE001
        return ""


def list_assets(folder):
    library = unreal.EditorAssetLibrary
    if not library.does_directory_exist(folder):
        return []
    result = []
    for item in library.list_assets(folder, recursive=True, include_folder=False):
        data = library.find_asset_data(item)
        result.append((package_path(data), str(data.asset_name), asset_class(data)))
    return result


FINAL_PATHS = (MONTAGE_PATH, SEQUENCE_PATH, MESH_PATH, SKELETON_PATH, PHYSICS_PATH)


def collect_garbage():
    # Deleted packages stay pending until GC. Purge them before the import, rename, and
    # montage steps reuse the same package paths.
    unreal.SystemLibrary.collect_garbage()


def remove_asset(path):
    library = unreal.EditorAssetLibrary
    folder, name = path.rsplit("/", 1)
    retired = folder + "/_Retired_" + name
    # Clear a retired copy left by an interrupted run.
    if library.does_asset_exist(retired) and not library.delete_asset(retired):
        warn("could not delete retired asset %s" % retired)
        return False
    if not library.does_asset_exist(path):
        return True
    # Some loaded animation assets refuse a direct delete. Move the old asset aside
    # first so its package path is free, then delete the retired copy.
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


def import_glb(source, folder, name):
    task = unreal.AssetImportTask()
    task.set_editor_property("filename", str(source))
    task.set_editor_property("destination_path", folder)
    task.set_editor_property("destination_name", name)
    task.set_editor_property("replace_existing", True)
    task.set_editor_property("replace_existing_settings", True)
    task.set_editor_property("automated", True)
    task.set_editor_property("save", True)
    unreal.AssetToolsHelpers.get_asset_tools().import_asset_tasks([task])
    return list_assets(folder)


def find_js_runtime():
    for name in ("node", "bun"):
        path = shutil.which(name)
        if path:
            return [path]
    for candidate in (os.environ.get("FREEBUFF_BUN"), r"C:\Program Files\nodejs\node.exe"):
        if candidate and Path(candidate).is_file():
            return [candidate]
    return None


def build_grip_clip():
    if not GRIP_SCRIPT.is_file():
        warn("missing finger grip script: %s" % GRIP_SCRIPT)
        return None
    runtime = find_js_runtime()
    if not runtime:
        warn("no JavaScript runtime found for %s" % GRIP_SCRIPT)
        return None
    result = subprocess.run(
        runtime + [str(GRIP_SCRIPT), str(RAW_ANIM_GLB), str(GRIP_ANIM_GLB)],
        cwd=str(PROJECT_ROOT), capture_output=True, text=True)
    for line in (result.stdout or "").splitlines():
        log("finger grip: " + line)
    if result.returncode != 0 or not GRIP_ANIM_GLB.is_file():
        warn("finger grip build failed (%d): %s" % (
            result.returncode, (result.stderr or result.stdout or "").strip()))
        return None
    if not NORM_SCRIPT.is_file():
        warn("missing skeleton normalizer: %s" % NORM_SCRIPT)
        return None
    result = subprocess.run(
        runtime + [str(NORM_SCRIPT), str(GRIP_ANIM_GLB), str(NORM_ANIM_GLB)],
        cwd=str(PROJECT_ROOT), capture_output=True, text=True)
    for line in (result.stdout or "").splitlines():
        log("skeleton: " + line)
    if result.returncode != 0 or not NORM_ANIM_GLB.is_file():
        warn("skeleton normalization failed (%d): %s" % (
            result.returncode, (result.stderr or result.stdout or "").strip()))
        return None
    if not GROUND_SCRIPT.is_file():
        warn("missing feet grounding script: %s" % GROUND_SCRIPT)
        return None
    ground_tmp = NORM_ANIM_GLB.with_name(NORM_ANIM_GLB.stem + ".ground.tmp.glb")
    if ground_tmp.exists():
        ground_tmp.unlink()
    result = subprocess.run(
        runtime + [str(GROUND_SCRIPT), str(NORM_ANIM_GLB), str(ground_tmp)],
        cwd=str(PROJECT_ROOT), capture_output=True, text=True)
    for line in (result.stdout or "").splitlines():
        log("feet grounding: " + line)
    if result.returncode != 0 or not ground_tmp.is_file() or ground_tmp.stat().st_size == 0:
        if ground_tmp.exists():
            ground_tmp.unlink()
        warn("feet grounding failed (%d): %s" % (
            result.returncode, (result.stderr or result.stdout or "").strip()))
        return None
    os.replace(ground_tmp, NORM_ANIM_GLB)
    log("grounded vault feet: %s" % NORM_ANIM_GLB.name)
    return NORM_ANIM_GLB


def main():
    library = unreal.EditorAssetLibrary
    if not RAW_ANIM_GLB.is_file():
        warn("missing animation GLB: %s" % RAW_ANIM_GLB)
        return 1
    anim_glb = build_grip_clip()
    if anim_glb is None:
        return 1

    # Remove the old assets and any leftover import folder, then collect garbage so
    # their package paths are free before the new assets use them.
    ok = True
    for old_path in FINAL_PATHS:
        if not remove_asset(old_path):
            ok = False
    if library.does_directory_exist(IMPORT_FOLDER):
        if not library.delete_directory(IMPORT_FOLDER):
            warn("could not delete old import folder %s" % IMPORT_FOLDER)
            ok = False
        else:
            log("removed old import folder %s" % IMPORT_FOLDER)
    collect_garbage()
    if not ok:
        return 1
    still_present = [path for path in FINAL_PATHS if library.does_asset_exist(path)]
    if still_present:
        warn("old assets are still present after cleanup: %s" % ", ".join(still_present))
        return 1

    mesh_source = None
    skeleton_source = None
    sequence_source = None
    physics_source = None
    for package, name, cls in import_glb(anim_glb, IMPORT_FOLDER, "SK_Chr_Marine_Light"):
        log("imported: %s (%s)" % (package, cls))
        if cls == "SkeletalMesh" and mesh_source is None:
            mesh_source = package
        elif cls == "Skeleton" and skeleton_source is None:
            skeleton_source = package
        elif cls == "AnimSequence" and sequence_source is None:
            sequence_source = package
        elif cls == "PhysicsAsset" and physics_source is None:
            physics_source = package

    if not mesh_source or not skeleton_source or not sequence_source:
        warn("GLB import did not create mesh/skeleton/animation: mesh=%s skeleton=%s anim=%s" % (
            mesh_source, skeleton_source, sequence_source))
        return 1

    # Load the imported objects before moving them. The mesh holds a direct reference to
    # its skeleton: if the skeleton is renamed while the mesh is unloaded, the mesh loses
    # that reference after the rewrite and cannot play any animation.
    mesh = library.load_asset(mesh_source)
    skeleton = library.load_asset(skeleton_source)
    sequence = library.load_asset(sequence_source)
    physics_asset = library.load_asset(physics_source) if physics_source else None
    if mesh is None or skeleton is None or sequence is None:
        warn("could not load imported assets: mesh=%s skeleton=%s sequence=%s" % (mesh, skeleton, sequence))
        return 1

    # Move the dependencies first and the mesh last. Each move saves the asset, and the
    # mesh must be saved while its skeleton and physics references already use the final
    # paths. Otherwise the saved mesh has a missing skeleton and cannot play animation.
    if not library.rename_asset(skeleton_source, SKELETON_PATH):
        warn("could not move skeleton %s to %s" % (skeleton_source, SKELETON_PATH))
        return 1
    if physics_asset and physics_source:
        if not library.rename_asset(physics_source, PHYSICS_PATH):
            warn("could not move physics asset %s to %s" % (physics_source, PHYSICS_PATH))
            physics_asset = None
    if not library.rename_asset(sequence_source, SEQUENCE_PATH):
        warn("could not move animation %s to %s" % (sequence_source, SEQUENCE_PATH))
        return 1
    if not library.rename_asset(mesh_source, MESH_PATH):
        warn("could not move mesh %s to %s" % (mesh_source, MESH_PATH))
        return 1
    log("moved mesh to %s, skeleton to %s, animation to %s, physics to %s" % (
        MESH_PATH, SKELETON_PATH, SEQUENCE_PATH, PHYSICS_PATH if physics_asset else "none"))

    if physics_asset and try_set(mesh, "physics_asset", physics_asset):
        log("assigned physics asset %s" % PHYSICS_PATH)
    # The vault clip carries the real forward and upward motion on the root bone.
    # Enable it so the capsule path can follow the animation root motion.
    try_set(sequence, "enable_root_motion", True)
    try_set(sequence, "force_root_lock", False)
    try_set(sequence, "root_motion_root_lock", unreal.RootMotionRootLock.REF_POSE)
    log("root motion enabled on %s" % SEQUENCE_PATH)
    try:
        log("mesh skeleton %s" % mesh.get_editor_property("skeleton").get_path_name())
    except Exception as error:  # noqa: BLE001
        warn("could not read mesh skeleton: %s" % error)

    # Use the shared Marine armor material so the mesh is not pink.
    material = library.load_asset(MARINE_MATERIAL_PATH) if library.does_asset_exist(MARINE_MATERIAL_PATH) else None
    if material is None:
        warn("missing Marine material: %s" % MARINE_MATERIAL_PATH)
    else:
        try:
            slots = mesh.get_editor_property("materials")
            new_slots = []
            for slot in slots:
                new_slot = unreal.SkeletalMaterial()
                new_slot.set_editor_property(
                    "material_slot_name", slot.get_editor_property("material_slot_name"))
                new_slot.set_editor_property("material_interface", material)
                try:
                    new_slot.set_editor_property(
                        "uv_channel_data", slot.get_editor_property("uv_channel_data"))
                except Exception:  # noqa: BLE001
                    pass
                new_slots.append(new_slot)
            mesh.set_editor_property("materials", new_slots)
            assigned = mesh.get_editor_property("materials")
            if len(assigned) != len(new_slots) or any(
                    slot.get_editor_property("material_interface") != material for slot in assigned):
                warn("material assignment did not stick")
                return 1
            log("assigned %s to %d material slot(s)" % (MARINE_MATERIAL_PATH, len(assigned)))
        except Exception as error:  # noqa: BLE001
            warn("could not assign material: %s" % error)
            return 1

    library.save_asset(MESH_PATH, only_if_is_dirty=False)
    library.save_loaded_asset(skeleton)
    library.save_loaded_asset(sequence)

    try:
        bounds = mesh.get_bounds()
        extent = bounds.box_extent
        origin = bounds.origin
        log("mesh bounds %.1f x %.1f x %.1f cm, origin (%.1f, %.1f, %.1f)" % (
            extent.x * 2.0, extent.y * 2.0, extent.z * 2.0, origin.x, origin.y, origin.z))
    except Exception as error:  # noqa: BLE001
        warn("could not read mesh bounds: %s" % error)

    try:
        sequence_skeleton = sequence.get_editor_property("skeleton")
        log("sequence length %.3f s, skeleton %s" % (
            sequence.get_play_length(), sequence_skeleton.get_path_name() if sequence_skeleton else "None"))
    except Exception as error:  # noqa: BLE001
        warn("could not read sequence details: %s" % error)

    log("skeleton %s loaded" % skeleton.get_path_name())

    # Build the real vault montage on the Marine skeleton.
    factory = unreal.AnimMontageFactory()
    factory.set_editor_property("target_skeleton", skeleton)
    factory.set_editor_property("source_animation", sequence)
    montage = unreal.AssetToolsHelpers.get_asset_tools().create_asset(
        MONTAGE_PATH.rsplit("/", 1)[1], ANIM_FOLDER, unreal.AnimMontage, factory)
    if montage is None:
        warn("could not create montage %s" % MONTAGE_PATH)
        return 1
    library.save_loaded_asset(montage)
    log("montage %s created with length %.3f s" % (montage.get_path_name(), montage.get_play_length()))

    if library.does_directory_exist(IMPORT_FOLDER):
        if not library.delete_directory(IMPORT_FOLDER):
            warn("could not delete import folder %s" % IMPORT_FOLDER)
            return 1
    collect_garbage()

    missing = [path for path in FINAL_PATHS if not library.does_asset_exist(path)]
    if missing:
        warn("final assets are missing: %s" % ", ".join(missing))
        return 1
    log("verified final assets: %s" % ", ".join(FINAL_PATHS))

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
    unreal.log("[SR-VaultImport] report written to " + str(REPORT_PATH))
    raise SystemExit(result)
