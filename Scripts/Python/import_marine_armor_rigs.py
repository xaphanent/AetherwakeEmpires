"""Import the rigged Medium and Heavy Marine armor meshes onto the shared Marine skeleton.

Input comes from Scripts/generate_marine_armor_rigs.ps1 in Saved/AssetGen/marine_armor_rigs:
- marine_armor_medium_rigged_ue5_mannequin.glb -> /Game/Characters/Marine/SK_Chr_Marine_Medium
- marine_armor_heavy_rigged_ue5_mannequin.glb  -> /Game/Characters/Marine/SK_Chr_Marine_Heavy

Both meshes bind to the shared /Game/Characters/Marine/SK_Chr_Marine_Skeleton so they use the
same vault clip (AS_Vault / AM_Vault) as the Light Marine. Each mesh gets the shared
M_SR_MarineArmor material and its own physics asset.

Run headless after Scripts/Python/import_vault_assets.py:
  UnrealEditor-Cmd.exe <project>.uproject -run=pythonscript -script="Scripts/Python/import_marine_armor_rigs.py"
"""

import os
import shutil
import subprocess
from pathlib import Path

import unreal

PROJECT_ROOT = Path(__file__).resolve().parents[2]
SOURCE_ROOT = PROJECT_ROOT / "Saved" / "AssetGen" / "marine_armor_rigs"
REPORT_PATH = PROJECT_ROOT / "Saved" / "AssetImports" / "marine_armor_rig_import.txt"

NORM_SCRIPT = PROJECT_ROOT / "Scripts" / "Python" / "normalize_shared_skeleton.js"
SKELETON_PATH = "/Game/Characters/Marine/SK_Chr_Marine_Skeleton"
MARINE_MATERIAL_PATH = "/Game/Materials/M_SR_MarineArmor"
VAULT_SEQUENCE_PATH = "/Game/Animations/AS_Vault"
VAULT_MONTAGE_PATH = "/Game/Animations/AM_Vault"

ARMORS = (
    {
        "id": "medium",
        "source": SOURCE_ROOT / "marine_armor_medium_rigged_ue5_mannequin.glb",
        "import_folder": "/Game/Characters/Marine/_ArmorImport_Medium",
        "mesh_path": "/Game/Characters/Marine/SK_Chr_Marine_Medium",
        "physics_path": "/Game/Characters/Marine/SK_Chr_Marine_Medium_PhysicsAsset",
    },
    {
        "id": "heavy",
        "source": SOURCE_ROOT / "marine_armor_heavy_rigged_ue5_mannequin.glb",
        "import_folder": "/Game/Characters/Marine/_ArmorImport_Heavy",
        "mesh_path": "/Game/Characters/Marine/SK_Chr_Marine_Heavy",
        "physics_path": "/Game/Characters/Marine/SK_Chr_Marine_Heavy_PhysicsAsset",
    },
)

LINES = []


def log(message):
    line = "[SR-ArmorRigImport] " + message
    LINES.append(line)
    unreal.log(line)


def warn(message):
    line = "[SR-ArmorRigImport] WARNING: " + message
    LINES.append(line)
    unreal.log_warning(line)


def collect_garbage():
    # Deleted packages stay pending until GC. Purge them before reusing package paths.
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
    # Some loaded assets refuse a direct delete. Move the old asset aside first so
    # its package path is free, then delete the retired copy.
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


def find_js_runtime():
    for name in ("node", "bun"):
        path = shutil.which(name)
        if path:
            return [path]
    for candidate in (os.environ.get("FREEBUFF_BUN"), r"C:\Program Files\nodejs\node.exe"):
        if candidate and Path(candidate).is_file():
            return [candidate]
    return None


def normalized_source(spec):
    source = spec["source"]
    if not source.is_file():
        warn("missing rigged armor GLB for %s: %s" % (spec["id"], source))
        return None
    if not NORM_SCRIPT.is_file():
        warn("missing skeleton normalizer: %s" % NORM_SCRIPT)
        return None
    runtime = find_js_runtime()
    if not runtime:
        warn("no JavaScript runtime found for %s" % NORM_SCRIPT)
        return None
    output = source.with_name(source.stem + "_shared.glb")
    result = subprocess.run(
        runtime + [str(NORM_SCRIPT), str(source), str(output)],
        cwd=str(PROJECT_ROOT), capture_output=True, text=True)
    for line in (result.stdout or "").splitlines():
        log("skeleton %s: %s" % (spec["id"], line))
    if result.returncode != 0 or not output.is_file():
        warn("skeleton normalization failed for %s (%d): %s" % (
            spec["id"], result.returncode, (result.stderr or result.stdout or "").strip()))
        return None
    return output


def import_rigged_mesh(spec, shared_skeleton):
    library = unreal.EditorAssetLibrary
    import_folder = spec["import_folder"]
    source = normalized_source(spec)
    if source is None:
        return None

    pipeline = unreal.InterchangeGenericAssetsPipeline()
    skeletal = pipeline.get_editor_property("common_skeletal_meshes_and_animations_properties")
    skeletal.set_editor_property("skeleton", shared_skeleton)
    skeletal.set_editor_property("try_auto_select_skeleton", False)
    mesh_pipeline = pipeline.get_editor_property("mesh_pipeline")
    mesh_pipeline.set_editor_property("import_skeletal_meshes", True)
    mesh_pipeline.set_editor_property("import_static_meshes", False)

    params = unreal.ImportAssetParameters()
    params.set_editor_property("is_automated", True)
    params.set_editor_property("replace_existing", True)
    params.get_editor_property("override_pipelines").append(
        unreal.SoftObjectPath(pipeline.get_path_name()))
    source_data = unreal.InterchangeManager.create_source_data(str(source))
    manager = unreal.InterchangeManager.get_interchange_manager_scripted()
    result = manager.import_asset(import_folder, source_data, params)
    if not result:
        warn("Interchange import returned no assets for %s" % source)
        return None

    mesh_source = None
    physics_source = None
    for package, name, cls in list_assets(import_folder):
        log("imported %s: %s (%s)" % (spec["id"], package, cls))
        if cls == "SkeletalMesh" and mesh_source is None:
            mesh_source = package
        elif cls == "PhysicsAsset" and physics_source is None:
            physics_source = package
    if not mesh_source:
        warn("GLB import did not create a SkeletalMesh for %s" % spec["id"])
        return None
    return mesh_source, physics_source


def import_armor(spec, shared_skeleton, material):
    library = unreal.EditorAssetLibrary
    import_folder = spec["import_folder"]
    mesh_path = spec["mesh_path"]
    physics_path = spec["physics_path"]

    ok = True
    for old_path in (mesh_path, physics_path):
        if not remove_asset(old_path):
            ok = False
    if library.does_directory_exist(import_folder):
        if not library.delete_directory(import_folder):
            warn("could not delete old import folder %s" % import_folder)
            ok = False
        else:
            log("removed old import folder %s" % import_folder)
    collect_garbage()
    if not ok:
        return False
    still_present = [path for path in (mesh_path, physics_path) if library.does_asset_exist(path)]
    if still_present:
        warn("old %s assets are still present after cleanup: %s" % (
            spec["id"], ", ".join(still_present)))
        return False

    imported = import_rigged_mesh(spec, shared_skeleton)
    if not imported:
        return False
    mesh_source, physics_source = imported

    # Load the imported objects before moving them so bone and physics references
    # follow the rename to the final paths.
    mesh = library.load_asset(mesh_source)
    physics_asset = library.load_asset(physics_source) if physics_source else None
    if mesh is None:
        warn("could not load imported mesh %s" % mesh_source)
        return False

    if physics_asset:
        if not library.rename_asset(physics_source, physics_path):
            warn("could not move physics asset %s to %s" % (physics_source, physics_path))
            return False
    if not library.rename_asset(mesh_source, mesh_path):
        warn("could not move mesh %s to %s" % (mesh_source, mesh_path))
        return False

    if physics_asset:
        try:
            mesh.set_editor_property("physics_asset", physics_asset)
        except Exception as error:  # noqa: BLE001
            warn("could not assign physics asset on %s: %s" % (mesh_path, error))

    if material is not None:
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
                warn("material assignment did not stick on %s" % mesh_path)
                return False
            log("assigned %s to %d material slot(s) on %s" % (
                MARINE_MATERIAL_PATH, len(assigned), mesh_path))
        except Exception as error:  # noqa: BLE001
            warn("could not assign material on %s: %s" % (mesh_path, error))
            return False
    else:
        warn("missing Marine material: %s" % MARINE_MATERIAL_PATH)
        return False

    mesh_skeleton = mesh.get_editor_property("skeleton")
    skeleton_path = mesh_skeleton.get_path_name().split(".")[0] if mesh_skeleton else "None"
    if skeleton_path != SKELETON_PATH:
        warn("%s uses skeleton %s, expected %s" % (mesh_path, skeleton_path, SKELETON_PATH))
        return False
    log("%s skeleton %s" % (mesh_path, mesh_skeleton.get_path_name()))

    try:
        bounds = mesh.get_bounds()
        extent = bounds.box_extent
        log("%s bounds %.1f x %.1f x %.1f cm" % (
            mesh_path, extent.x * 2.0, extent.y * 2.0, extent.z * 2.0))
    except Exception as error:  # noqa: BLE001
        warn("could not read bounds on %s: %s" % (mesh_path, error))

    library.save_asset(mesh_path, only_if_is_dirty=False)
    if physics_asset:
        library.save_loaded_asset(physics_asset)

    if library.does_directory_exist(import_folder):
        if not library.delete_directory(import_folder):
            warn("could not delete import folder %s" % import_folder)
            return False
    collect_garbage()

    for path in (mesh_path, physics_path):
        if not library.does_asset_exist(path):
            warn("final asset missing after %s import: %s" % (spec["id"], path))
            return False
    if library.does_directory_exist(import_folder):
        warn("import folder still exists after %s import: %s" % (spec["id"], import_folder))
        return False
    log("verified %s: %s, %s" % (spec["id"], mesh_path, physics_path))
    return True


def main():
    library = unreal.EditorAssetLibrary
    shared_skeleton = library.load_asset(SKELETON_PATH) if library.does_asset_exist(SKELETON_PATH) else None
    if shared_skeleton is None:
        warn("missing shared Marine skeleton: %s; run import_vault_assets.py first" % SKELETON_PATH)
        return 1
    log("shared skeleton %s" % shared_skeleton.get_path_name())

    material = library.load_asset(MARINE_MATERIAL_PATH) if library.does_asset_exist(MARINE_MATERIAL_PATH) else None

    sequence = library.load_asset(VAULT_SEQUENCE_PATH) if library.does_asset_exist(VAULT_SEQUENCE_PATH) else None
    if sequence is None:
        warn("missing vault sequence: %s; run import_vault_assets.py first" % VAULT_SEQUENCE_PATH)
        return 1
    sequence_skeleton = sequence.get_editor_property("skeleton")
    if sequence_skeleton is None or sequence_skeleton.get_path_name().split(".")[0] != SKELETON_PATH:
        warn("vault sequence %s is not on %s" % (VAULT_SEQUENCE_PATH, SKELETON_PATH))
        return 1
    log("vault sequence %s uses %s (%.3f s)" % (
        VAULT_SEQUENCE_PATH, sequence_skeleton.get_path_name(), sequence.get_play_length()))
    montage = library.load_asset(VAULT_MONTAGE_PATH) if library.does_asset_exist(VAULT_MONTAGE_PATH) else None
    if montage is None:
        warn("missing vault montage: %s; run import_vault_assets.py first" % VAULT_MONTAGE_PATH)
        return 1

    for spec in ARMORS:
        if not import_armor(spec, shared_skeleton, material):
            return 1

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
    unreal.log("[SR-ArmorRigImport] report written to " + str(REPORT_PATH))
    raise SystemExit(result)
