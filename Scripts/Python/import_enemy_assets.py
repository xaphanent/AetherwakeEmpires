"""Import rigged Alien Robot and Space Pirate meshes and the shared enemy animation set.

Inputs:
- Saved/AssetGen/enemy_rigs/alien_robot_trooper_rigged.glb (skeleton source)
- Saved/AssetGen/enemy_rigs/<id>_state.json for every successful rig
- Saved/AssetGen/enemy_animations/enemy_animations.glb + state.json

Outputs:
- /Game/Characters/EnemyRigs/SK_Chr_Enemy_Skeleton (shared skeleton)
- /Game/Characters/EnemyRigs/SK_Chr_AlienRobot_* and SK_Chr_Pirate_* (skeletal meshes)
- /Game/Animations/Enemies/AS_<clip> for every clip in the enemy animation state

The skeleton comes from a rig GLB (same as the Marine armor pipeline), every mesh is
imported onto that skeleton, and the animation clips are imported onto the same skeleton.
Every rig is a Meshy remesh with its own UV atlas, so each rig mesh uses its own baked
texture from the rig GLB (T_<MeshName>_BaseColor and MI_<MeshName>), not the static mesh
texture. A rig GLB without a baked texture keeps the static mesh material.

The import runs in two stages across two editor processes, so start it through the
wrapper, which reruns itself in this file if the old enemy clips already exist:
  Scripts/import_enemy_assets.ps1
To run the script by hand, run the same UnrealEditor-Cmd command twice.
  UnrealEditor-Cmd.exe <project>.uproject -run=pythonscript -script="Scripts/Python/import_enemy_assets.py"
"""

import json
import os
import shutil
import struct
import subprocess
from pathlib import Path

import unreal

PROJECT_ROOT = Path(__file__).resolve().parents[2]
RIG_ROOT = PROJECT_ROOT / "Saved" / "AssetGen" / "enemy_rigs"
ANIM_ROOT = PROJECT_ROOT / "Saved" / "AssetGen" / "enemy_animations"
RAW_ANIM_GLB = ANIM_ROOT / "enemy_animations.glb"
HOLD_GLB = ANIM_ROOT / "enemy_animations_holds.glb"
ANIM_GLB = ANIM_ROOT / "enemy_animations_grip.glb"
NORM_ANIM_GLB = ANIM_ROOT / "enemy_animations_shared.glb"
HOLD_SCRIPT = PROJECT_ROOT / "Scripts" / "Python" / "edit_weapon_holds.js"
GRIP_SCRIPT = PROJECT_ROOT / "Scripts" / "Python" / "close_hands_on_weapon.js"
NORM_SCRIPT = PROJECT_ROOT / "Scripts" / "Python" / "normalize_shared_skeleton.js"
GROUND_SCRIPT = PROJECT_ROOT / "Scripts" / "Python" / "ground_animations.js"
ANIM_STATE = ANIM_ROOT / "state.json"
REPORT_PATH = PROJECT_ROOT / "Saved" / "AssetImports" / "enemy_asset_import.txt"
STAGE_MARKER = PROJECT_ROOT / "Saved" / "AssetImports" / "enemy_rigs_stage.ready"

RIG_FOLDER = "/Game/Characters/EnemyRigs"
SHARED_SKELETON_PATH = RIG_FOLDER + "/SK_Chr_Enemy_Skeleton"
ANIM_FOLDER = "/Game/Animations/Enemies"
IMPORT_FOLDER = "/Game/Characters/EnemyRigs/_EnemyImport"
ANIM_IMPORT_FOLDER = "/Game/Characters/EnemyRigs/_EnemyAnimImport"
RIG_TEXTURE_FOLDER = RIG_FOLDER + "/Textures"
RIG_MATERIAL_FOLDER = RIG_FOLDER + "/Materials"
MASTER_MATERIAL_PATH = "/Game/Materials/M_SR_Surface"
TROOPER_ID = "alien_robot_trooper"

LINES = []


def log(message):
    line = "[SR-EnemyImport] " + message
    LINES.append(line)
    unreal.log(line)


def warn(message):
    line = "[SR-EnemyImport] WARNING: " + message
    LINES.append(line)
    unreal.log_warning(line)


def pascal_case(text):
    return "".join(part[:1].upper() + part[1:] for part in text.split("_") if part)


def enemy_mesh_name(asset_id):
    if asset_id.startswith("alien_robot_"):
        return "SK_Chr_AlienRobot_" + pascal_case(asset_id[len("alien_robot_"):])
    if asset_id.startswith("pirate_"):
        return "SK_Chr_Pirate_" + pascal_case(asset_id[len("pirate_"):])
    return "SK_Chr_Enemy_" + pascal_case(asset_id)


def enemy_static_mesh_path(asset_id):
    if asset_id.startswith("alien_robot_"):
        name = "SM_Chr_AlienRobot_" + pascal_case(asset_id[len("alien_robot_"):])
        return "/Game/Characters/AlienRobots/" + name + "." + name
    if asset_id.startswith("pirate_"):
        name = "SM_Chr_Pirate_" + pascal_case(asset_id[len("pirate_"):])
        return "/Game/Characters/PirateEnemies/" + name + "." + name
    return ""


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
    return True


def clear_asset_folder(folder):
    """Delete every asset in a content folder, then the folder itself.

    EditorAssetLibrary.delete_directory loads every asset in the folder first and fails
    when one old asset cannot be loaded, so a leftover clip from an earlier import could
    block a rerun. Delete the assets one at a time instead and fall back to retiring an
    asset by rename when a direct delete fails.
    """
    library = unreal.EditorAssetLibrary
    if not library.does_directory_exist(folder):
        return True
    for package, _name, _cls in list_assets(folder):
        if not library.does_asset_exist(package):
            continue
        if library.delete_asset(package):
            continue
        if remove_asset(package):
            continue
        warn("could not delete old asset %s" % package)
        return False
    collect_garbage()
    if library.does_directory_exist(folder):
        if not library.delete_directory(folder) and list_assets(folder):
            warn("could not delete old folder %s" % folder)
            return False
    return True


def try_set(obj, name, value):
    try:
        obj.set_editor_property(name, value)
        return True
    except Exception as error:  # noqa: BLE001
        warn("could not set %s on %s: %s" % (
            name, obj.get_name() if hasattr(obj, "get_name") else obj, error))
        return False


def match_key(asset_name, keys):
    name = asset_name.lower()
    for key in sorted(keys, key=len, reverse=True):
        if name == key.lower() or name.endswith("_" + key.lower()) or key.lower() in name:
            return key
    return None


def import_glb_task(source, folder, name):
    task = unreal.AssetImportTask()
    task.set_editor_property("filename", str(source))
    task.set_editor_property("destination_path", folder)
    task.set_editor_property("destination_name", name)
    task.set_editor_property("replace_existing", True)
    task.set_editor_property("replace_existing_settings", True)
    task.set_editor_property("automated", True)
    task.set_editor_property("save", True)
    unreal.AssetToolsHelpers.get_asset_tools().import_asset_tasks([task])


# Recorded real finger bones of each enemy rig's source model, as the digits that have bones
# on both hands. The same recorded lists drive the in-engine audit
# (GEnemyRigSourceFingerRecords in SRWeaponHoldCaptureTest.cpp), so a bad rig fails this
# import before the in-engine audit runs.
# - Five-digit rigs: thumb, index, middle, ring and pinky, three bones per digit per hand (30).
# - Boss: 4-digit hands, thumb, index, middle and ring, no pinky bones (24).
# - Heavy: gun arms, no finger bones. It is accepted as a known exception (0/0).
SHARED_FINGER_BONES = tuple(
    "%s_%02d_%s" % (finger, segment, side)
    for side in ("l", "r")
    for finger in ("thumb", "index", "middle", "ring", "pinky")
    for segment in (1, 2, 3)
)
FINGER_WEIGHT_TOTAL = len(SHARED_FINGER_BONES)
FIVE_DIGITS = ("thumb", "index", "middle", "ring", "pinky")
FOUR_DIGITS = ("thumb", "index", "middle", "ring")
NO_DIGITS = ()
SOURCE_FINGER_DIGITS = {
    "alien_robot_trooper": FIVE_DIGITS,
    "alien_robot_marksman": FIVE_DIGITS,
    "alien_robot_heavy": NO_DIGITS,       # gun arms: accepted exception, no finger bones
    "alien_robot_miniboss": FIVE_DIGITS,
    "alien_robot_boss": FOUR_DIGITS,      # 4-digit hands: no pinky bones
    "pirate_raider": FIVE_DIGITS,
    "pirate_gunner": FIVE_DIGITS,
    "pirate_brute": FIVE_DIGITS,
    "pirate_captain": FIVE_DIGITS,
}
MIN_WEIGHTED_FINGER_BONE_WEIGHT = 0.5
GLB_COMPONENT_FORMATS = {
    5120: ("b", 1), 5121: ("B", 1), 5122: ("h", 2), 5123: ("H", 2), 5125: ("I", 4), 5126: ("f", 4),
}
GLB_NORMALIZED_SCALE = {5120: 127.0, 5121: 255.0, 5122: 32767.0, 5123: 65535.0}
GLB_TYPE_COUNTS = {"SCALAR": 1, "VEC2": 2, "VEC3": 3, "VEC4": 4}


def read_glb_chunks(path):
    """Return (json document, binary chunk) of a GLB file, or (None, b"") when unreadable."""
    try:
        data = Path(path).read_bytes()
    except OSError:
        return None, b""
    if data[:4] != b"glTF":
        return None, b""
    offset = 12
    doc = None
    binary = b""
    while offset + 8 <= len(data):
        length = struct.unpack_from("<I", data, offset)[0]
        kind = data[offset + 4:offset + 8]
        chunk = data[offset + 8:offset + 8 + length]
        if kind == b"JSON":
            doc = json.loads(chunk.decode("utf-8"))
        elif kind == b"BIN\x00":
            binary = chunk
        offset += 8 + length
    return doc, binary


def read_glb_accessor(doc, binary, accessor_index):
    """Return the rows of one VEC accessor as tuples of numbers."""
    accessor = doc["accessors"][accessor_index]
    count = GLB_TYPE_COUNTS[accessor["type"]]
    fmt, size = GLB_COMPONENT_FORMATS[accessor["componentType"]]
    view = doc["bufferViews"][accessor["bufferView"]]
    stride = view.get("byteStride") or size * count
    start = view.get("byteOffset", 0) + accessor.get("byteOffset", 0)
    unpack = struct.Struct("<" + fmt * count).unpack_from
    return [unpack(binary, start + row * stride) for row in range(accessor["count"])]


def source_finger_bones(asset_id):
    """Return the recorded source finger bone names of one rig, in shared skeleton order."""
    digits = SOURCE_FINGER_DIGITS.get(asset_id, NO_DIGITS)
    return ["%s_%02d_%s" % (finger, segment, side)
            for side in ("l", "r") for finger in digits for segment in (1, 2, 3)]


def enemy_weighted_finger_bones(rig_glb):
    """Return the set of shared finger bones that carry weight on one normalized rig GLB.

    A finger bone counts when the sum of its skin weights over all vertices is at least 0.5,
    the same rule as the in-engine audit. Finger bones that normalize_shared_skeleton.js
    added as placeholders hold no weight. Returns None when the GLB has no skinned mesh.
    """
    doc, binary = read_glb_chunks(rig_glb)
    if doc is None:
        return None
    nodes = doc.get("nodes") or []
    skins = doc.get("skins") or []
    meshes = doc.get("meshes") or []
    if not skins or not meshes:
        return None
    mesh_skin = {}
    for node in nodes:
        mesh_index = node.get("mesh")
        if mesh_index is not None and "skin" in node:
            mesh_skin.setdefault(mesh_index, node["skin"])
    weight_sum = dict.fromkeys(SHARED_FINGER_BONES, 0.0)
    skinned = False
    for mesh_index, mesh in enumerate(meshes):
        skin = skins[mesh_skin.get(mesh_index, 0)]
        joint_names = [nodes[joint].get("name", "") for joint in skin.get("joints", [])]
        for primitive in mesh.get("primitives") or []:
            attributes = primitive.get("attributes") or {}
            if "JOINTS_0" not in attributes or "WEIGHTS_0" not in attributes:
                continue
            skinned = True
            weight_accessor = doc["accessors"][attributes["WEIGHTS_0"]]
            scale = GLB_NORMALIZED_SCALE.get(weight_accessor.get("componentType"), 1.0) \
                if weight_accessor.get("normalized") else 1.0
            joint_rows = read_glb_accessor(doc, binary, attributes["JOINTS_0"])
            weight_rows = read_glb_accessor(doc, binary, attributes["WEIGHTS_0"])
            for joint_row, weight_row in zip(joint_rows, weight_rows):
                for joint, weight in zip(joint_row, weight_row):
                    if weight <= 0.0 or joint >= len(joint_names):
                        continue
                    name = joint_names[joint]
                    if name in weight_sum:
                        weight_sum[name] += weight * scale
    if not skinned:
        return None
    return {name for name, value in weight_sum.items() if value >= MIN_WEIGHTED_FINGER_BONE_WEIGHT}


def check_enemy_finger_weights(rig_glbs, include_fingers=None):
    """Check every normalized rig GLB against the recorded source finger bones.

    Returns (ok, detail, problems). A rig passes when every recorded source finger bone of
    its model carries weight (Boss 24/24, the five-digit rigs 30/30) and no placeholder
    finger bone (for example the Boss pinky placeholders) carries weight. The Heavy records
    no finger bones (gun arms): it is accepted as a known exception (0/0) only when its rig
    state does not ask for fingers (includeFingers false) and no finger bone carries weight.
    include_fingers maps asset ids to the rig state includeFingers flag. detail uses the
    same fields and counts as the in-engine audit.
    """
    include_fingers = include_fingers or {}
    recorded = []
    exceptions = []
    problems = []
    weighted_rigs = 0
    accepted = 0
    rig_total = len(rig_glbs)
    for asset_id in sorted(rig_glbs.keys()):
        if asset_id not in SOURCE_FINGER_DIGITS:
            problems.append("%s=no recorded source finger bones" % asset_id)
            recorded.append("%s=?/?" % asset_id)
            continue
        source_bones = source_finger_bones(asset_id)
        weighted = enemy_weighted_finger_bones(rig_glbs[asset_id])
        if weighted is None:
            problems.append("%s=rig GLB has no skinned mesh with finger weights" % asset_id)
            recorded.append("%s=missing" % asset_id)
            continue
        source = len(source_bones)
        unweighted = [bone for bone in source_bones if bone not in weighted]
        weighted_count = source - len(unweighted)
        placeholders = FINGER_WEIGHT_TOTAL - source
        placeholder_bones = [bone for bone in SHARED_FINGER_BONES if bone not in source_bones]
        weighted_placeholders = [bone for bone in placeholder_bones if bone in weighted]
        wants_fingers = include_fingers.get(asset_id) is True
        if source == 0:
            shape = "gun arms, no finger geometry"
        elif placeholders == 0:
            shape = "5 digits"
        else:
            shape = "4-digit hands, %d pinky placeholders skipped" % placeholders
        recorded.append("%s=%d/%d(%s)" % (asset_id, weighted_count, source, shape))
        if source == 0:
            if wants_fingers:
                problems.append("%s=rig state includeFingers is true but the source records no finger bones" % asset_id)
            if weighted:
                problems.append("%s=gun-arm rig carries weight on placeholder finger bones [%s]" % (
                    asset_id, " ".join(bone for bone in placeholder_bones if bone in weighted)))
            if not wants_fingers and not weighted:
                exceptions.append("%s=0/0(%s)" % (asset_id, shape))
                accepted += 1
        else:
            if unweighted:
                problems.append("%s=%d/%d source finger bones weighted, unweighted [%s]" % (
                    asset_id, weighted_count, source, " ".join(unweighted)))
            if weighted_placeholders:
                problems.append("%s carries weight on placeholder finger bones [%s]" % (
                    asset_id, " ".join(weighted_placeholders)))
            if not unweighted and not weighted_placeholders:
                weighted_rigs += 1
                accepted += 1
    ok = accepted == rig_total and not problems
    detail = "fingers=%d/%d exceptions=[%s] weights=[%s] problems=[%s]" % (
        weighted_rigs, rig_total, " ".join(exceptions), " ".join(recorded), "; ".join(problems))
    return ok, detail, problems


def static_material_for(asset_id):
    library = unreal.EditorAssetLibrary
    path = enemy_static_mesh_path(asset_id)
    if not path or not library.does_asset_exist(path):
        return None
    static_mesh = library.load_asset(path)
    if static_mesh is None:
        return None
    try:
        return static_mesh.get_material(0)
    except Exception as error:  # noqa: BLE001
        warn("could not read static material for %s: %s" % (asset_id, error))
        return None


def assign_static_material(asset_id, mesh, mesh_path):
    material = static_material_for(asset_id)
    if material is None:
        warn("%s: existing static material not found; keeping imported material" % asset_id)
        return True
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
            warn("%s: material assignment did not stick on %s" % (asset_id, mesh_path))
            return False
        log("%s: assigned %s to %d material slot(s)" % (asset_id, material.get_name(), len(assigned)))
    except Exception as error:  # noqa: BLE001
        warn("%s: material assignment failed: %s" % (asset_id, error))
        return False
    return True


def rig_base_color(rig_glb):
    """Return (image bytes, file extension) of the rig GLB base color texture, or None.

    Every enemy rig is built on a Meshy remesh, which keeps the shape but lays out a
    new UV atlas. Meshy bakes the original paint into that atlas and the rig GLB
    carries it as the base color image. The static mesh texture does not fit the
    remesh UVs, so the rig must use this baked image.
    """
    doc, binary = read_glb_chunks(rig_glb)
    if doc is None or not binary:
        return None
    materials = doc.get("materials") or []
    if not materials:
        return None
    texture_ref = (materials[0].get("pbrMetallicRoughness") or {}).get("baseColorTexture")
    if not texture_ref:
        return None
    try:
        texture = doc["textures"][texture_ref["index"]]
        image = doc["images"][texture["source"]]
        view = doc["bufferViews"][image["bufferView"]]
    except (KeyError, IndexError, TypeError):
        return None
    start = view.get("byteOffset", 0)
    blob = binary[start:start + view["byteLength"]]
    if not blob:
        return None
    extension = ".png" if image.get("mimeType") == "image/png" else ".jpg"
    return blob, extension


def assign_rig_material(asset_id, mesh, mesh_path, rig_glb):
    """Use the rig's own baked texture on the rig mesh.

    The rig mesh uses the remesh UV atlas, so its material is MI_<MeshName> with the
    atlas texture T_<MeshName>_BaseColor taken from the rig GLB. A rig GLB without a
    baked base color keeps the static mesh material.
    """
    library = unreal.EditorAssetLibrary
    baked = rig_base_color(rig_glb)
    if baked is None:
        warn("%s: rig GLB has no baked base color texture (%s); using the static material" % (
            asset_id, Path(rig_glb).name))
        return assign_static_material(asset_id, mesh, mesh_path)
    blob, extension = baked
    mesh_name = enemy_mesh_name(asset_id)
    texture_name = "T_" + mesh_name + "_BaseColor"
    texture_path = RIG_TEXTURE_FOLDER + "/" + texture_name
    material_name = "MI_" + mesh_name
    material_path = RIG_MATERIAL_FOLDER + "/" + material_name

    source = RIG_ROOT / (asset_id + "_basecolor" + extension)
    if not source.is_file() or source.read_bytes() != blob:
        source.write_bytes(blob)
    task = unreal.AssetImportTask()
    task.set_editor_property("filename", str(source))
    task.set_editor_property("destination_path", RIG_TEXTURE_FOLDER)
    task.set_editor_property("destination_name", texture_name)
    task.set_editor_property("replace_existing", True)
    task.set_editor_property("replace_existing_settings", True)
    task.set_editor_property("automated", True)
    task.set_editor_property("save", True)
    unreal.AssetToolsHelpers.get_asset_tools().import_asset_tasks([task])
    texture = library.load_asset(texture_path)
    if texture is None:
        warn("%s: baked texture import failed (%s); using the static material" % (asset_id, source))
        return assign_static_material(asset_id, mesh, mesh_path)
    try:
        texture.set_editor_property("srgb", True)
        compression = getattr(unreal.TextureCompressionSettings, "TC_DEFAULT", None)
        if compression is not None:
            texture.set_editor_property("compression_settings", compression)
        library.save_loaded_asset(texture)
        log("%s: rig texture %s (srgb=True)" % (asset_id, texture_path))
    except Exception as error:  # noqa: BLE001
        warn("%s: texture settings failed for %s: %s" % (asset_id, texture_path, error))

    master = library.load_asset(MASTER_MATERIAL_PATH) if library.does_asset_exist(MASTER_MATERIAL_PATH) else None
    if master is None:
        warn("%s: master material %s is missing; using the static material" % (asset_id, MASTER_MATERIAL_PATH))
        return assign_static_material(asset_id, mesh, mesh_path)
    editing = getattr(unreal, "MaterialEditingLibrary", None)
    factory_class = getattr(unreal, "MaterialInstanceConstantFactoryNew", None)
    if editing is None or factory_class is None:
        warn("%s: material instance tools are missing; using the static material" % asset_id)
        return assign_static_material(asset_id, mesh, mesh_path)
    try:
        mi = library.load_asset(material_path) if library.does_asset_exist(material_path) else None
        if mi is None:
            mi = unreal.AssetToolsHelpers.get_asset_tools().create_asset(
                material_name, RIG_MATERIAL_FOLDER, unreal.MaterialInstanceConstant, factory_class())
        if mi is None:
            warn("%s: could not create material instance %s" % (asset_id, material_path))
            return assign_static_material(asset_id, mesh, mesh_path)
        if hasattr(editing, "set_material_instance_parent"):
            editing.set_material_instance_parent(mi, master)
        try:
            editing.set_material_instance_texture_parameter_value(mi, "BaseColorMap", texture)
        except Exception:  # noqa: BLE001
            editing.set_material_instance_texture_parameter_value(mi, "BaseColorMap", texture, True)
        try:
            editing.set_material_instance_scalar_parameter_value(mi, "BaseColorMapStrength", 1.0)
        except Exception:  # noqa: BLE001
            editing.set_material_instance_scalar_parameter_value(mi, "BaseColorMapStrength", 1.0, True)
        if hasattr(editing, "update_material_instance"):
            editing.update_material_instance(mi)
        library.save_loaded_asset(mi)
        log("%s: wired rig texture %s -> %s" % (asset_id, texture_path, material_path))
    except Exception as error:  # noqa: BLE001
        warn("%s: rig material setup failed: %s; using the static material" % (asset_id, error))
        return assign_static_material(asset_id, mesh, mesh_path)

    try:
        slots = mesh.get_editor_property("materials")
        new_slots = []
        for slot in slots:
            new_slot = unreal.SkeletalMaterial()
            new_slot.set_editor_property(
                "material_slot_name", slot.get_editor_property("material_slot_name"))
            new_slot.set_editor_property("material_interface", mi)
            try:
                new_slot.set_editor_property(
                    "uv_channel_data", slot.get_editor_property("uv_channel_data"))
            except Exception:  # noqa: BLE001
                pass
            new_slots.append(new_slot)
        mesh.set_editor_property("materials", new_slots)
        assigned = mesh.get_editor_property("materials")
        if len(assigned) != len(new_slots) or any(
                slot.get_editor_property("material_interface") != mi for slot in assigned):
            warn("%s: rig material assignment did not stick on %s" % (asset_id, mesh_path))
            return False
        log("%s: assigned %s with %s to %d material slot(s)" % (
            asset_id, material_name, texture_name, len(assigned)))
    except Exception as error:  # noqa: BLE001
        warn("%s: rig material assignment failed: %s" % (asset_id, error))
        return False
    return True


def import_trooper_and_skeleton(source):
    """Import the trooper rig GLB and move its skeleton, physics and mesh to final paths."""
    library = unreal.EditorAssetLibrary
    mesh_path = RIG_FOLDER + "/" + enemy_mesh_name(TROOPER_ID)
    physics_path = mesh_path + "_PhysicsAsset"
    for old_path in (mesh_path, physics_path, SHARED_SKELETON_PATH):
        if not remove_asset(old_path):
            return False
    if not clear_asset_folder(IMPORT_FOLDER):
        return False
    collect_garbage()
    if not source.is_file():
        warn("trooper rigged GLB missing: %s" % source)
        return False

    import_glb_task(source, IMPORT_FOLDER, "TrooperImport")
    imported = list_assets(IMPORT_FOLDER)
    mesh_source = None
    skeleton_source = None
    physics_source = None
    for package, _name, cls in imported:
        if cls == "SkeletalMesh" and mesh_source is None:
            mesh_source = package
        elif cls == "Skeleton" and skeleton_source is None:
            skeleton_source = package
        elif cls == "PhysicsAsset" and physics_source is None:
            physics_source = package
    if not mesh_source or not skeleton_source:
        warn("trooper rig import missing mesh/skeleton: mesh=%s skeleton=%s" % (
            mesh_source, skeleton_source))
        return False

    mesh = library.load_asset(mesh_source)
    skeleton = library.load_asset(skeleton_source)
    physics = library.load_asset(physics_source) if physics_source else None
    if mesh is None or skeleton is None:
        warn("could not load imported trooper mesh/skeleton")
        return False
    if not library.rename_asset(skeleton_source, SHARED_SKELETON_PATH):
        warn("could not move skeleton to %s" % SHARED_SKELETON_PATH)
        return False
    if physics:
        if not library.rename_asset(physics_source, physics_path):
            warn("could not move trooper physics to %s" % physics_path)
            return False
        try_set(mesh, "physics_asset", physics)
    if not library.rename_asset(mesh_source, mesh_path):
        warn("could not move trooper mesh to %s" % mesh_path)
        return False
    if not assign_rig_material(TROOPER_ID, mesh, mesh_path, source):
        return False
    library.save_asset(mesh_path, only_if_is_dirty=False)
    library.save_loaded_asset(skeleton)
    if physics:
        library.save_loaded_asset(physics)
    try:
        log("trooper mesh skeleton reference %s (loaded skeleton class %s)" % (
            mesh.get_editor_property("skeleton").get_path_name(),
            skeleton.get_class().get_name()))
    except Exception as error:  # noqa: BLE001
        warn("could not read trooper skeleton reference: %s" % error)
    if library.does_directory_exist(IMPORT_FOLDER):
        library.delete_directory(IMPORT_FOLDER)
    collect_garbage()
    if not library.does_asset_exist(mesh_path) or not library.does_asset_exist(SHARED_SKELETON_PATH):
        warn("trooper mesh or skeleton missing after import")
        return False
    log("skeleton %s" % SHARED_SKELETON_PATH)
    log("trooper rig ready at %s" % mesh_path)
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


def normalize_glb(source, suffix="_shared"):
    if not source.is_file():
        warn("missing GLB for normalization: %s" % source)
        return None
    if not NORM_SCRIPT.is_file():
        warn("missing skeleton normalizer: %s" % NORM_SCRIPT)
        return None
    runtime = find_js_runtime()
    if not runtime:
        warn("no JavaScript runtime found for %s" % NORM_SCRIPT)
        return None
    output = source.with_name(source.stem + suffix + ".glb")
    result = subprocess.run(
        runtime + [str(NORM_SCRIPT), str(source), str(output)],
        cwd=str(PROJECT_ROOT), capture_output=True, text=True)
    for line in (result.stdout or "").splitlines():
        log("skeleton " + source.name + ": " + line)
    if result.returncode != 0 or not output.is_file():
        warn("skeleton normalization failed for %s (%d): %s" % (
            source.name, result.returncode, (result.stderr or result.stdout or "").strip()))
        return None
    return output


def ground_glb(glb_path):
    """Shift pelvis height so feet touch the floor in every enemy clip."""
    if not glb_path.is_file():
        warn("missing GLB for feet grounding: %s" % glb_path)
        return False
    if not GROUND_SCRIPT.is_file():
        warn("missing feet grounding script: %s" % GROUND_SCRIPT)
        return False
    runtime = find_js_runtime()
    if not runtime:
        warn("no JavaScript runtime found for %s" % GROUND_SCRIPT)
        return False
    temp = glb_path.with_name(glb_path.stem + ".ground.tmp.glb")
    if temp.exists():
        temp.unlink()
    result = subprocess.run(
        runtime + [str(GROUND_SCRIPT), str(glb_path), str(temp)],
        cwd=str(PROJECT_ROOT), capture_output=True, text=True)
    for line in (result.stdout or "").splitlines():
        log("feet grounding: " + line)
    for line in (result.stderr or "").splitlines():
        if line.strip():
            log("feet grounding error: " + line)
    if result.returncode != 0 or not temp.is_file() or temp.stat().st_size == 0:
        if temp.exists():
            temp.unlink()
        warn("feet grounding failed for %s (%d): %s" % (
            glb_path.name, result.returncode, (result.stderr or result.stdout or "").strip()))
        return False
    temp.replace(glb_path)
    log("feet grounding passed: %s" % glb_path.name)
    return True


def check_shared_level_holds(glb_path):
    """Read-only level-hold guard on the final shared enemy GLB."""
    if not HOLD_SCRIPT.is_file():
        warn("missing weapon hold script: %s" % HOLD_SCRIPT)
        return False
    runtime = find_js_runtime()
    if not runtime:
        warn("no JavaScript runtime found for %s" % HOLD_SCRIPT)
        return False
    result = subprocess.run(
        runtime + [str(HOLD_SCRIPT), str(glb_path), "--check"],
        cwd=str(PROJECT_ROOT), capture_output=True, text=True)
    for line in (result.stdout or "").splitlines():
        log("level hold guard: " + line)
    for line in (result.stderr or "").splitlines():
        if line.strip():
            log("level hold guard error: " + line)
    if result.returncode != 0:
        warn("shared level hold guard failed for %s (%d): %s" % (
            glb_path.name, result.returncode, (result.stderr or result.stdout or "").strip()))
        return False
    log("shared level hold guard passed: %s" % glb_path)
    return True


def build_grip_clips():
    """Bake a closed weapon grip onto both hands for every enemy clip."""
    if not RAW_ANIM_GLB.is_file():
        warn("missing enemy animation GLB: %s" % RAW_ANIM_GLB)
        return False
    if not GRIP_SCRIPT.is_file():
        warn("missing finger grip script: %s" % GRIP_SCRIPT)
        return False
    runtime = find_js_runtime()
    if not runtime:
        warn("no JavaScript runtime found for %s" % GRIP_SCRIPT)
        return False
    if not HOLD_SCRIPT.is_file():
        warn("missing weapon hold script: %s" % HOLD_SCRIPT)
        return False
    result = subprocess.run(
        runtime + [str(HOLD_SCRIPT), str(RAW_ANIM_GLB), str(HOLD_GLB)],
        cwd=str(PROJECT_ROOT), capture_output=True, text=True)
    for line in (result.stdout or "").splitlines():
        log("weapon hold: " + line)
    if result.returncode != 0 or not HOLD_GLB.is_file():
        warn("weapon hold build failed (%d): %s" % (
            result.returncode, (result.stderr or result.stdout or "").strip()))
        return False
    log("built weapon hold clips: %s" % HOLD_GLB)
    result = subprocess.run(
        runtime + [str(GRIP_SCRIPT), str(HOLD_GLB), str(ANIM_GLB)],
        cwd=str(PROJECT_ROOT), capture_output=True, text=True)
    for line in (result.stdout or "").splitlines():
        log("finger grip: " + line)
    if result.returncode != 0 or not ANIM_GLB.is_file():
        warn("finger grip build failed (%d): %s" % (
            result.returncode, (result.stderr or result.stdout or "").strip()))
        return False
    log("built finger grip clips: %s" % ANIM_GLB)
    return True


def import_animation_clips(shared_skeleton, action_keys):
    """Import the shared enemy clips onto the rig-derived skeleton (animation-only)."""
    library = unreal.EditorAssetLibrary
    if not build_grip_clips():
        return False
    if not clear_asset_folder(ANIM_IMPORT_FOLDER):
        return False
    collect_garbage()

    pipeline = unreal.InterchangeGenericAssetsPipeline()
    skeletal = pipeline.get_editor_property("common_skeletal_meshes_and_animations_properties")
    if not try_set(skeletal, "skeleton", shared_skeleton):
        return False
    skeletal.set_editor_property("try_auto_select_skeleton", False)
    skeletal.set_editor_property("import_only_animations", True)
    log("animation pipeline skeleton %s" % skeletal.get_editor_property("skeleton").get_path_name())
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
    normalized_anim = normalize_glb(ANIM_GLB, "_shared")
    if normalized_anim is None or not normalized_anim.is_file():
        return False
    if not ground_glb(normalized_anim):
        return False
    if not check_shared_level_holds(normalized_anim):
        return False
    source_data = unreal.InterchangeManager.create_source_data(str(normalized_anim))
    manager = unreal.InterchangeManager.get_interchange_manager_scripted()
    if not manager.import_asset(ANIM_IMPORT_FOLDER, source_data, params):
        warn("enemy animation import returned no assets")
        return False

    imported = list_assets(ANIM_IMPORT_FOLDER)
    sequence_entries = [(package, name) for package, name, cls in imported if cls == "AnimSequence"]
    if not sequence_entries:
        warn("enemy animation GLB created no AnimSequence assets")
        return False
    sequences = {}
    used = set()
    for key in action_keys:
        found = None
        for package, name in sequence_entries:
            if package in used:
                continue
            if match_key(name, [key]) == key:
                found = (package, name)
                break
        if found is None:
            key_parts = key.lower().replace("_inplace", "")
            for package, name in sequence_entries:
                if package in used:
                    continue
                if key_parts in name.lower() or name.lower() in key.lower():
                    found = (package, name)
                    break
        if found is None:
            warn("no imported enemy clip matched %s; imported=%s" % (
                key, ", ".join(name for _, name in sequence_entries)))
            return False
        used.add(found[0])
        sequences[key] = library.load_asset(found[0])
        log("matched clip %s -> %s" % (key, found[0]))

    for key in action_keys:
        sequence = sequences[key]
        try_set(sequence, "enable_root_motion", False)
        try_set(sequence, "force_root_lock", True)
        try_set(sequence, "root_motion_root_lock", unreal.RootMotionRootLock.REF_POSE)
        dest = ANIM_FOLDER + "/AS_" + key
        if library.does_asset_exist(dest) and not remove_asset(dest):
            warn("could not remove old clip %s" % dest)
            return False
        if not library.rename_asset(sequence.get_path_name(), dest):
            warn("could not move clip %s to %s" % (sequence.get_path_name(), dest))
            return False
        moved = library.load_asset(dest)
        if moved is None or moved.get_play_length() <= 0.05:
            warn("moved clip %s is invalid" % dest)
            return False
        sequence_skeleton = moved.get_editor_property("skeleton")
        if sequence_skeleton is None or sequence_skeleton.get_path_name().split(".")[0] != SHARED_SKELETON_PATH:
            warn("clip %s is not on shared skeleton" % dest)
            return False
        library.save_loaded_asset(moved)
        log("clip %s: %.3f s on %s" % (dest, moved.get_play_length(), SHARED_SKELETON_PATH))
    clear_asset_folder(ANIM_IMPORT_FOLDER)
    collect_garbage()
    return True


def import_rigged_mesh_with_shared_skeleton(asset_id, source, shared_skeleton):
    library = unreal.EditorAssetLibrary
    import_folder = "/Game/Characters/EnemyRigs/_EnemyRigImport_" + pascal_case(asset_id)
    mesh_name = enemy_mesh_name(asset_id)
    mesh_path = RIG_FOLDER + "/" + mesh_name
    physics_path = mesh_path + "_PhysicsAsset"

    for old_path in (mesh_path, physics_path):
        if not remove_asset(old_path):
            return False
    if not clear_asset_folder(import_folder):
        return False
    collect_garbage()

    if not source.is_file():
        warn("%s: rigged GLB missing: %s" % (asset_id, source))
        return False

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
        warn("%s: Interchange returned no assets" % asset_id)
        return False

    mesh_source = None
    physics_source = None
    for package, _name, cls in list_assets(import_folder):
        if cls == "SkeletalMesh" and mesh_source is None:
            mesh_source = package
        elif cls == "PhysicsAsset" and physics_source is None:
            physics_source = package
    if not mesh_source:
        warn("%s: import did not create a SkeletalMesh" % asset_id)
        return False

    mesh = library.load_asset(mesh_source)
    physics = library.load_asset(physics_source) if physics_source else None
    if mesh is None:
        warn("%s: could not load %s" % (asset_id, mesh_source))
        return False
    if physics:
        if not library.rename_asset(physics_source, physics_path):
            warn("%s: could not move physics to %s" % (asset_id, physics_path))
            return False
        try_set(mesh, "physics_asset", physics)
    if not library.rename_asset(mesh_source, mesh_path):
        warn("%s: could not move mesh to %s" % (asset_id, mesh_path))
        return False
    if not assign_rig_material(asset_id, mesh, mesh_path, source):
        return False
    mesh_skeleton = mesh.get_editor_property("skeleton")
    skeleton_path = mesh_skeleton.get_path_name().split(".")[0] if mesh_skeleton else "None"
    if skeleton_path != SHARED_SKELETON_PATH:
        warn("%s: mesh uses skeleton %s, expected %s" % (asset_id, skeleton_path, SHARED_SKELETON_PATH))
        return False
    library.save_asset(mesh_path, only_if_is_dirty=False)
    if physics:
        library.save_loaded_asset(physics)
    if library.does_directory_exist(import_folder):
        library.delete_directory(import_folder)
    collect_garbage()
    if not library.does_asset_exist(mesh_path):
        warn("%s: final mesh missing: %s" % (asset_id, mesh_path))
        return False
    log("%s: rigged mesh ready at %s (skeleton %s)" % (asset_id, mesh_path, skeleton_path))
    return True


def main():
    library = unreal.EditorAssetLibrary
    if not ANIM_STATE.is_file():
        warn("missing enemy animation state: %s" % ANIM_STATE)
        return 1
    state = json.loads(ANIM_STATE.read_text(encoding="utf-8"))
    action_keys = [a["key"] for a in state.get("actions", [])]
    if not action_keys:
        warn("no action keys in %s" % ANIM_STATE)
        return 1

    rig_states = {}
    rig_include_fingers = {}
    for path in sorted(RIG_ROOT.glob("*_state.json")):
        data = json.loads(path.read_text(encoding="utf-8-sig"))
        rig = data.get("rig") or {}
        if rig.get("status") == "SUCCEEDED" and rig.get("glb"):
            rig_states[data["id"]] = Path(rig["glb"])
            rig_include_fingers[data["id"]] = rig.get("includeFingers") is True
    if TROOPER_ID not in rig_states:
        warn("trooper rig state is missing or not successful under %s" % RIG_ROOT)
        return 1

    # Normalize every rig onto the identical 52-bone shared skeleton before import so
    # Unreal can merge all meshes and clips onto the trooper-derived skeleton.
    shared_rigs = {}
    for asset_id, rig_path in rig_states.items():
        normalized = normalize_glb(rig_path, "_shared")
        if normalized is None:
            warn("could not normalize rig for %s: %s" % (asset_id, rig_path))
            return 1
        shared_rigs[asset_id] = normalized
    rig_states = shared_rigs

    # The in-engine audit checks the same finger weights on the imported meshes. Stop the
    # import first when a normalized rig GLB does not carry the expected finger weights.
    finger_ok, finger_detail, finger_problems = check_enemy_finger_weights(rig_states, rig_include_fingers)
    if not finger_ok:
        warn("enemy finger weight check failed: %s (problems: %s)" % (
            finger_detail, "; ".join(finger_problems)))
        return 1
    log("enemy finger weights ok: %s" % finger_detail)

    imported_ids = list(rig_states.keys())

    # The animation-only Interchange import needs the shared skeleton to be loadable from
    # disk. A skeleton that was just imported and renamed in this process fails that soft
    # load, so the wrapper runs this script twice: first to build the rigs, then in a
    # fresh process to import the clips onto the saved skeleton.
    if STAGE_MARKER.is_file():
        STAGE_MARKER.unlink()
        shared_skeleton = library.load_asset(SHARED_SKELETON_PATH)
        if shared_skeleton is None or not isinstance(shared_skeleton, unreal.Skeleton):
            warn("shared enemy skeleton missing or wrong class: %s (%s)" % (
                SHARED_SKELETON_PATH, shared_skeleton.get_class().get_name() if shared_skeleton else "None"))
            return 1
        for asset_id in sorted(rig_states.keys()):
            if asset_id == TROOPER_ID:
                continue
            if not import_rigged_mesh_with_shared_skeleton(asset_id, rig_states[asset_id], shared_skeleton):
                return 1
        if not clear_asset_folder(ANIM_FOLDER):
            warn("could not delete old animation folder %s" % ANIM_FOLDER)
            return 1
        collect_garbage()
        library.make_directory(ANIM_FOLDER)
        log("stage 2: shared skeleton class %s path %s" % (
            shared_skeleton.get_class().get_name(), shared_skeleton.get_path_name()))
        if not import_animation_clips(shared_skeleton, action_keys):
            return 1
    else:
        if STAGE_MARKER.is_file():
            STAGE_MARKER.unlink()
        # Remove clips before replacing the shared skeleton; clips left from a previous
        # import reference the old skeleton package and can fail to load during cleanup.
        if not clear_asset_folder(ANIM_FOLDER):
            warn("could not delete old animation folder %s" % ANIM_FOLDER)
            return 1
        collect_garbage()
        if not import_trooper_and_skeleton(rig_states[TROOPER_ID]):
            return 1
        shared_skeleton = library.load_asset(SHARED_SKELETON_PATH)
        if shared_skeleton is None or not isinstance(shared_skeleton, unreal.Skeleton):
            warn("shared enemy skeleton missing after trooper import")
            return 1
        STAGE_MARKER.parent.mkdir(parents=True, exist_ok=True)
        STAGE_MARKER.write_text("rigs ready\n", encoding="utf-8")
        log("stage 1 complete: trooper skeleton + mesh ready")
        log("result: STAGE1_PASS")
        return 0

    missing = []
    for asset_id in imported_ids:
        mesh_path = RIG_FOLDER + "/" + enemy_mesh_name(asset_id)
        if not library.does_asset_exist(mesh_path):
            missing.append(mesh_path)
    if library.does_directory_exist(ANIM_FOLDER):
        for key in action_keys:
            path = ANIM_FOLDER + "/AS_" + key
            if not library.does_asset_exist(path):
                missing.append(path)
    else:
        for key in action_keys:
            missing.append(ANIM_FOLDER + "/AS_" + key)
    if missing:
        warn("final assets missing: %s" % ", ".join(missing))
        return 1
    log("imported %d rigged enemies and %d shared clips" % (len(imported_ids), len(action_keys)))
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
    unreal.log("[SR-EnemyImport] report written to " + str(REPORT_PATH))
    raise SystemExit(result)
