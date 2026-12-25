"""Import Meshy assets listed in Scripts/asset_manifest.json into Unreal.

Source files stay in Saved/AssetGen/<category>/<id>.glb, .fbx and .png.
GLB is preferred. FBX is used only when GLB is missing or its import fails.
All assets are imported under /Game. The import log is written to
Saved/AssetImports/import_log.txt.

Run with the Unreal Python commandlet, for example:
  UnrealEditor-Cmd.exe <project>.uproject -run=pythonscript -script="Scripts/Python/import_assets.py --dry-run"
  UnrealEditor-Cmd.exe <project>.uproject -run=pythonscript -script="Scripts/Python/import_assets.py"

Dry-run mode only checks the source files in Saved/AssetGen and prints the import
plan. It does not create or change any Unreal asset.
"""

import ctypes
import datetime
import json
import os
import shutil
import stat
import sys
import time
import uuid
from pathlib import Path

import unreal

PROJECT_ROOT = Path(__file__).resolve().parents[2]
MANIFEST_PATH = PROJECT_ROOT / "Scripts" / "asset_manifest.json"
SOURCE_ROOT = PROJECT_ROOT / "Saved" / "AssetGen"
LOG_PATH = PROJECT_ROOT / "Saved" / "AssetImports" / "import_log.txt"
REPLACE_BACKUP_ROOT = PROJECT_ROOT / "Saved" / "AssetImports" / "replace_backup"

MASTER_MATERIAL_PATH = "/Game/Materials/M_SR_Surface"
MARINE_MASTER_MATERIAL_PATH = "/Game/Materials/M_SR_MarineArmor"
MATERIAL_DESTINATION = "/Game/Materials"

# Category -> Unreal folder, name prefix, and manifest-id prefix to remove.
CATEGORY_RULES = {
    "marine_armor": ("/Game/Characters/MarineArmor", "SM_Chr_Marine_", "marine_armor_"),
    "alien_robots": ("/Game/Characters/AlienRobots", "SM_Chr_AlienRobot_", "alien_robot_"),
    "pirate_enemies": ("/Game/Characters/PirateEnemies", "SM_Chr_Pirate_", "pirate_"),
    "station_biomes": ("/Game/Environment/StationBiomes", "SM_Env_Biome_", "biome_"),
    "cover": ("/Game/Environment/Cover", "SM_Env_Cover_", "cover_"),
    "props": ("/Game/Environment/Props", "SM_Env_Prop_", "prop_"),
    "station_kit": ("/Game/Environment/StationKit", "SM_Env_Station_", "station_"),
    "planets": ("/Game/Environment/Planets", "SM_Env_Planet_", "planet_"),
    "weapons": ("/Game/Weapons", "SM_Wpn_", ""),
}

SPECIAL_NAME_PARTS = {
    "miniboss": "MiniBoss",
}

ENVIRONMENT_CATEGORIES = {"station_biomes", "cover", "props", "station_kit", "planets"}
NO_COLLISION_CATEGORIES = {"marine_armor", "alien_robots", "pirate_enemies", "weapons"}
SMALL_PROPS = {"prop_medkit", "prop_wall_terminal", "prop_floor_lamp"}
# Furniture built by build_station_props_geometry.py: full-size lockers, benches, bunks and
# consoles are taller and wider than the small hand props.
STATION_FURNITURE_PROPS = {
    "prop_locker",
    "prop_crate",
    "prop_cargo_container",
    "prop_terminal",
    "prop_console_desk",
    "prop_table",
    "prop_chair",
    "prop_workbench",
    "prop_shelf",
    "prop_bunk",
    "prop_med_cabinet",
    "prop_galley_counter",
    "prop_server_rack",
}
# These station kit modules are rebuilt by rebuild_station_kit_geometry.py.
# Only their rebuilt GLB is valid; never fall back to an old Meshy FBX.
GLB_ONLY_ASSET_IDS = {
    "station_corridor_straight",
    "station_corridor_corner",
    "station_junction_t",
    "station_junction_cross",
    "station_airlock",
    "station_airlock_door",
    "station_floor_panel",
    "station_ceiling_panel",
    "station_wall_bulkhead",
    "station_wall_door_frame",
    "station_cargo_bay",
    "station_reactor_room_shell",
}

# Interchange converts a metre GLB to centimetres (a 1 m cube becomes 100 cm).
# Do not apply scale 100 again, or the model becomes 10 m. FBX stays at 1.0.
FBX_UNIFORM_SCALE = 1.0

# Meshy GLB front is glTF +Z. Interchange maps +Z to Unreal +Y, so -90 yaw
# turns it to +X. FBX uses the normal scene conversion.
FACING_YAW_BY_SOURCE = {"GLB": -90.0, "FBX": 0.0}
PIVOT_TOLERANCE_CM = 0.5
# Leave a 4 cm wall margin on each side of the 400 cm station room grid.
STATION_BIOME_MAX_CM = 392.0

# Plan texture names. The role also sets sRGB and compression.
# Keep source resolution (usually 2K) for the first pass. Drop small prop
# textures to 1K only after the visual check in the test map.
TEXTURE_ROLE_TOKENS = (
    ("BaseColor", ("basecolor", "base_color", "albedo", "diffuse")),
    ("Normal", ("normal", "nrm")),
    ("Roughness", ("roughness", "rough")),
    ("Metallic", ("metallic", "metalness")),
)

LOG_LINES = []


def log(message):
    line = "[SR-Import] " + message
    LOG_LINES.append(line)
    unreal.log(line)


def warn(message):
    line = "[SR-Import] WARNING: " + message
    LOG_LINES.append(line)
    unreal.log_warning(line)


def pascal_case(text):
    parts = []
    for raw in text.replace("-", "_").split("_"):
        if not raw:
            continue
        parts.append(SPECIAL_NAME_PARTS.get(raw.lower(), raw[:1].upper() + raw[1:]))
    return "".join(parts)


def asset_name_for(asset):
    category = asset.get("category", "")
    asset_id = asset.get("id", "")
    if category not in CATEGORY_RULES:
        raise ValueError("unknown category '%s' for asset '%s'" % (category, asset_id))
    _folder, prefix, id_prefix = CATEGORY_RULES[category]
    short_id = asset_id[len(id_prefix):] if asset_id.startswith(id_prefix) else asset_id
    return prefix + pascal_case(short_id)


def asset_plan_for(asset):
    category = asset.get("category", "")
    asset_id = asset.get("id", "")
    folder, _prefix, _id_prefix = CATEGORY_RULES[category]
    name = asset_name_for(asset)
    source_dir = SOURCE_ROOT / category
    glb = source_dir / (asset_id + ".glb")
    fbx = source_dir / (asset_id + ".fbx")
    thumbnail = source_dir / (asset_id + ".png")
    return {
        "id": asset_id,
        "category": category,
        "folder": folder,
        "asset_name": name,
        "asset_path": folder + "/" + name,
        "material_name": "MI_" + name,
        "material_path": MATERIAL_DESTINATION + "/MI_" + name,
        "source_dir": source_dir,
        "glb": glb,
        "fbx": fbx,
        "thumbnail": thumbnail,
        "nanite": category in ENVIRONMENT_CATEGORIES,
        "collision": play_collision_rule(asset_id, category),
    }


def play_collision_rule(asset_id, category):
    if category in NO_COLLISION_CATEGORIES:
        return "none"
    if category == "cover":
        return "box"
    if category == "station_biomes":
        return "convex"
    if category == "props":
        return "none" if asset_id in SMALL_PROPS else "box"
    if category == "planets":
        return "none"
    if category == "station_kit":
        if asset_id in ("station_floor_panel", "station_ceiling_panel", "station_wall_bulkhead", "station_wall_door_frame", "station_airlock_door"):
            return "box"
        return "convex"
    return "box"


def existing_file(path):
    return path.is_file() and path.stat().st_size > 0


def usable_fbx(plan):
    return plan["id"] not in GLB_ONLY_ASSET_IDS and existing_file(plan["fbx"])


ASSET_SIDECAR_SUFFIXES = (".uasset", ".uexp", ".ubulk", ".uptnl")


def package_disk_folder(package_folder):
    prefix = "/Game/"
    if not package_folder.startswith(prefix):
        return None
    return PROJECT_ROOT / "Content" / package_folder[len(prefix):]


def asset_disk_files(package_path):
    folder, separator, name = package_path.rpartition("/")
    base_dir = package_disk_folder(folder) if separator else None
    if base_dir is None or not name:
        return []
    return [base_dir / (name + suffix) for suffix in ASSET_SIDECAR_SUFFIXES
            if (base_dir / (name + suffix)).is_file()]


def touch_registry_folders(folders, label):
    """Set each folder timestamp to now so the asset registry scans the folder again.

    A cached asset registry keeps its cached file list for a folder whose timestamp
    still matches the cache. Windows can report the old folder timestamp for a
    short time after files are deleted or restored, so a forced rescan would read
    the cached list: deleted packages stay registered and restored ones stay
    unknown. Writing the folder time makes the next scan read the folder from disk.
    """
    touched = 0
    for folder in folders:
        disk_dir = package_disk_folder(folder)
        if disk_dir is None or not disk_dir.is_dir():
            continue
        try:
            os.utime(disk_dir, None)
            touched += 1
        except OSError as error:  # noqa: BLE001
            warn("%s: could not update the folder timestamp of %s: %s" % (label, disk_dir, error))
    return touched


def texture_variant_packages(plan):
    """Every old texture package for this asset, including suffixed variants."""
    library = unreal.EditorAssetLibrary
    texture_folder = plan["folder"] + "/Textures"
    prefix = "T_" + plan["asset_name"] + "_"
    packages = set()
    try:
        if library.does_directory_exist(texture_folder):
            for item in library.list_assets(texture_folder, recursive=False, include_folder=False):
                data = library.find_asset_data(item)
                if str(data.asset_name).startswith(prefix):
                    packages.add(str(data.package_name))
    except Exception as error:  # noqa: BLE001
        warn("%s: could not list old textures in %s: %s" % (plan["id"], texture_folder, error))
    disk_dir = package_disk_folder(texture_folder)
    if disk_dir is not None and disk_dir.is_dir():
        for file_path in disk_dir.glob(prefix + "*.uasset"):
            packages.add(texture_folder + "/" + file_path.stem)
    return sorted(packages)


REFERENCER_SWITCH = "Editor.UseLegacyGetReferencersForDeletion"
DELETE_ACCESS = 0x00010000
SHARE_ALL = 0x00000007
OPEN_EXISTING = 3
FILE_ATTRIBUTE_NORMAL = 0x80
INVALID_HANDLE_VALUE = ctypes.c_void_p(-1).value
ERROR_FILE_NOT_FOUND = 2
ERROR_PATH_NOT_FOUND = 3
ERROR_SHARING_VIOLATION = 32
RM_ERROR_MORE_DATA = 234
WINDOWS_LOCK_API = None


def keep_modern_reference_check():
    """Keep the modern referencer check on while old assets are deleted.

    The station generator class defaults load the station kit and prop meshes at
    startup. The legacy referencer check keeps those packages alive after delete,
    so Windows reports the package file as in use (WinError 32). Set the switch
    from the console before the first delete: the editor falls back to the legacy
    check on some assets, and a console setting has a higher priority than that
    fallback, so the switch stays off. Return the value the editor uses now.
    """
    try:
        unreal.SystemLibrary.execute_console_command(None, REFERENCER_SWITCH + " 0")
    except Exception as error:  # noqa: BLE001
        warn("could not keep the modern referencer check on: %s" % error)
    try:
        return int(unreal.SystemLibrary.get_console_variable_int_value(REFERENCER_SWITCH))
    except Exception:  # noqa: BLE001
        return 0


def set_referencer_switch(legacy):
    """Choose the referencer check the editor uses while it deletes a package.

    legacy=False keeps the modern check (0): it unloads packages that the editor
    loaded at startup (station kit and props), so Windows can remove their files.
    legacy=True uses the old check (1): it fully removes a package that was not
    loaded, including its asset registry entry. With the modern check such a
    package can stay in the registry after delete when the registry cache is on.
    """
    try:
        unreal.SystemLibrary.execute_console_command(
            None, "%s %d" % (REFERENCER_SWITCH, 1 if legacy else 0))
    except Exception as error:  # noqa: BLE001
        warn("could not set %s: %s" % (REFERENCER_SWITCH, error))


def windows_lock_api():
    """Load the Win32 calls that test file locks and name the locking processes."""
    global WINDOWS_LOCK_API
    if WINDOWS_LOCK_API is not None:
        return WINDOWS_LOCK_API
    from ctypes import wintypes

    class Ftime(ctypes.Structure):
        _fields_ = [("dwLowDateTime", wintypes.DWORD), ("dwHighDateTime", wintypes.DWORD)]

    class UniqueProcess(ctypes.Structure):
        _fields_ = [("dwProcessId", wintypes.DWORD), ("ProcessStartTime", Ftime)]

    class ProcessInfo(ctypes.Structure):
        _fields_ = [
            ("Process", UniqueProcess),
            ("strAppName", wintypes.WCHAR * 256),
            ("strServiceShortName", wintypes.WCHAR * 64),
            ("ApplicationType", ctypes.c_int),
            ("AppStatus", wintypes.ULONG),
            ("TSSessionId", wintypes.DWORD),
            ("bRestartable", wintypes.BOOL),
        ]

    kernel32 = ctypes.WinDLL("kernel32", use_last_error=True)
    kernel32.CreateFileW.argtypes = [wintypes.LPCWSTR, wintypes.DWORD, wintypes.DWORD,
                                     ctypes.c_void_p, wintypes.DWORD, wintypes.DWORD,
                                     ctypes.c_void_p]
    kernel32.CreateFileW.restype = ctypes.c_void_p
    kernel32.CloseHandle.argtypes = [ctypes.c_void_p]
    kernel32.CloseHandle.restype = wintypes.BOOL
    rm = ctypes.WinDLL("rstrtmgr", use_last_error=True)
    rm.RmStartSession.argtypes = [ctypes.POINTER(wintypes.DWORD), wintypes.DWORD, ctypes.c_void_p]
    rm.RmStartSession.restype = wintypes.DWORD
    rm.RmEndSession.argtypes = [wintypes.DWORD]
    rm.RmEndSession.restype = wintypes.DWORD
    rm.RmRegisterResources.argtypes = [wintypes.DWORD, wintypes.UINT,
                                       ctypes.POINTER(wintypes.LPCWSTR), wintypes.UINT,
                                       ctypes.c_void_p, wintypes.UINT, ctypes.c_void_p]
    rm.RmRegisterResources.restype = wintypes.DWORD
    rm.RmGetList.argtypes = [wintypes.DWORD, ctypes.POINTER(wintypes.UINT),
                             ctypes.POINTER(wintypes.UINT), ctypes.POINTER(ProcessInfo),
                             ctypes.POINTER(wintypes.DWORD)]
    rm.RmGetList.restype = wintypes.DWORD
    WINDOWS_LOCK_API = {"kernel32": kernel32, "rm": rm, "info": ProcessInfo}
    return WINDOWS_LOCK_API


def file_locking_processes(path):
    """Return [(process id, app name)] for every process that holds path open, or None."""
    try:
        api = windows_lock_api()
    except Exception:  # noqa: BLE001
        return None
    from ctypes import wintypes
    rm = api["rm"]
    session = wintypes.DWORD(0)
    key = ctypes.create_unicode_buffer(uuid.uuid4().hex)
    if rm.RmStartSession(ctypes.byref(session), 0, ctypes.cast(key, ctypes.c_void_p)) != 0:
        return None
    try:
        names = (wintypes.LPCWSTR * 1)(str(path))
        if rm.RmRegisterResources(session, 1, names, 0, None, 0, None) != 0:
            return None
        needed = wintypes.UINT(0)
        count = wintypes.UINT(0)
        reasons = wintypes.DWORD(0)
        result = rm.RmGetList(session, ctypes.byref(needed), ctypes.byref(count), None,
                              ctypes.byref(reasons))
        if result == 0:
            return []
        if result != RM_ERROR_MORE_DATA:
            return None
        infos = (api["info"] * needed.value)()
        count = wintypes.UINT(needed.value)
        result = rm.RmGetList(session, ctypes.byref(needed), ctypes.byref(count), infos,
                              ctypes.byref(reasons))
        if result != 0:
            return None
        return [(int(infos[index].Process.dwProcessId), str(infos[index].strAppName))
                for index in range(count.value)]
    finally:
        rm.RmEndSession(session)


def check_file_removable(file_path, own_pid, loaded_in_editor):
    """Return "ok", "editor" or a problem text for one old asset file.

    "ok" means Windows lets the file be removed now. "editor" means this editor
    holds the file open as a loaded package, and the cleanup unloads that package
    before it removes the file. Any other text blocks the cleanup.
    """
    if os.name != "nt":
        return "ok"
    try:
        attributes = os.stat(file_path).st_file_attributes
    except OSError:
        return "ok"
    if attributes & stat.FILE_ATTRIBUTE_READONLY:
        return "file is read-only"
    try:
        api = windows_lock_api()
    except Exception as error:  # noqa: BLE001
        return "editor" if loaded_in_editor else "cannot test the file lock: %s" % error
    handle = api["kernel32"].CreateFileW(str(file_path), DELETE_ACCESS, SHARE_ALL, None,
                                         OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, None)
    if handle is not None and handle != INVALID_HANDLE_VALUE:
        api["kernel32"].CloseHandle(handle)
        return "ok"
    error = ctypes.get_last_error()
    if error in (ERROR_FILE_NOT_FOUND, ERROR_PATH_NOT_FOUND):
        return "ok"
    if error != ERROR_SHARING_VIOLATION:
        return "cannot open the file for delete (WinError %d)" % error
    lockers = file_locking_processes(file_path)
    if lockers is None:
        return "editor" if loaded_in_editor else "file is in use (WinError 32)"
    others = sorted({pid for pid, _name in lockers if pid != own_pid})
    if others:
        names = sorted({name for pid, name in lockers if pid in others and name})
        suffix = (": " + ", ".join(names)) if names else ""
        return "in use by another process (PID %s%s)" % (", ".join(str(pid) for pid in others), suffix)
    if loaded_in_editor or lockers:
        return "editor"
    return "file is in use (WinError 32)"


def cleanup_file_targets(plan):
    """Old disk files that the replace cleanup removes for one plan, with a loaded flag."""
    targets = []
    nested = package_disk_folder(plan["folder"] + "/" + plan["id"])
    if nested is not None and nested.is_dir():
        targets.extend((path, False) for path in sorted(nested.rglob("*")) if path.is_file())
    for package in [plan["asset_path"]] + list(texture_variant_packages(plan)):
        object_name = package.rpartition("/")[2]
        loaded = False
        if object_name:
            try:
                loaded = unreal.find_object(None, package + "." + object_name) is not None
            except Exception:  # noqa: BLE001
                loaded = False
        targets.extend((path, loaded) for path in asset_disk_files(package))
    return targets


def preflight_replace_cleanup(plans, errors):
    """Verify every old asset file can be removed before the cleanup deletes anything."""
    own_pid = os.getpid()
    checked = 0
    removable = 0
    held = 0
    blocked = 0
    for plan in plans:
        label = plan["id"]
        seen = set()
        for file_path, loaded in cleanup_file_targets(plan):
            if file_path in seen:
                continue
            seen.add(file_path)
            checked += 1
            outcome = check_file_removable(file_path, own_pid, loaded)
            if outcome == "ok":
                removable += 1
            elif outcome == "editor":
                held += 1
            else:
                blocked += 1
                errors.append("%s: cannot clean %s: %s" % (label, file_path.name, outcome))
    log("replace preflight: %d old file(s) for %d asset(s): %d removable now, "
        "%d held open by this editor (unloaded by the delete step), %d blocked" % (
            checked, len(plans), removable, held, blocked))
    return blocked == 0


def backup_replace_cleanup(plans, errors):
    """Keep every old file the cleanup can delete, so a failed cleanup can be undone.

    Each file gets a hard link in the backup folder, or a copy when a link is not
    possible. Nothing is deleted here. Returns [(original path, backup path)].
    """
    entries = []
    if REPLACE_BACKUP_ROOT.exists():
        try:
            shutil.rmtree(REPLACE_BACKUP_ROOT)
        except OSError as error:  # noqa: BLE001
            errors.append("replace: could not clear the backup folder %s: %s" % (REPLACE_BACKUP_ROOT, error))
            return entries
    seen = set()
    linked = 0
    copied = 0
    for plan in plans:
        label = plan["id"]
        for file_path, _loaded in cleanup_file_targets(plan):
            if file_path in seen:
                continue
            seen.add(file_path)
            try:
                backup_path = REPLACE_BACKUP_ROOT / file_path.relative_to(PROJECT_ROOT)
            except ValueError:
                continue
            try:
                backup_path.parent.mkdir(parents=True, exist_ok=True)
                try:
                    os.link(file_path, backup_path)
                    linked += 1
                except OSError:
                    shutil.copy2(file_path, backup_path)
                    copied += 1
                entries.append((file_path, backup_path))
            except OSError as error:  # noqa: BLE001
                errors.append("%s: cannot back up %s before delete: %s" % (label, file_path.name, error))
    log("replace backup: kept %d old file(s) for rollback (%d hard link(s), %d copy(ies)) in %s" % (
        len(entries), linked, copied, REPLACE_BACKUP_ROOT))
    return entries


def rollback_replace_cleanup(entries, plans, errors):
    """Put back every old file after a failed cleanup so no asset stays deleted."""
    restored = 0
    for original, backup in entries:
        if not backup.exists() or original.exists():
            continue
        try:
            original.parent.mkdir(parents=True, exist_ok=True)
            try:
                os.link(backup, original)
            except OSError:
                shutil.copy2(backup, original)
            restored += 1
        except OSError as error:  # noqa: BLE001
            errors.append("rollback: could not restore %s: %s" % (original, error))
    folders = set()
    for plan in plans:
        folders.add(plan["folder"])
        folders.add(plan["folder"] + "/Textures")
    touch_registry_folders(sorted(folders), "rollback")
    try:
        registry = unreal.AssetRegistryHelpers.get_asset_registry()
        registry.scan_paths_synchronous(sorted(folders), True, True)
        log("replace rollback: rescanned asset registry for %s" % ", ".join(sorted(folders)))
    except Exception as error:  # noqa: BLE001
        errors.append("rollback: asset registry rescan failed: %s" % error)
    log("replace rollback: restored %d old file(s)" % restored)
    return restored


def discard_replace_backup(label):
    """Remove the rollback copies after a passed cleanup or a finished rollback."""
    if not REPLACE_BACKUP_ROOT.exists():
        return
    try:
        shutil.rmtree(REPLACE_BACKUP_ROOT)
    except OSError as error:  # noqa: BLE001
        warn("%s: could not remove backup folder %s: %s" % (label, REPLACE_BACKUP_ROOT, error))


def recover_interrupted_replace(errors):
    """Put back old files left in the backup folder by an aborted earlier cleanup.

    A run that stops between deletes (crash, kill, power cut) leaves the backup
    folder behind and some old files already gone. Restore every missing file and
    rescan the asset registry before this run starts its own cleanup.
    """
    if not REPLACE_BACKUP_ROOT.is_dir():
        return 0
    restored = 0
    folders = set()
    for backup in sorted(REPLACE_BACKUP_ROOT.rglob("*")):
        if not backup.is_file():
            continue
        original = PROJECT_ROOT / backup.relative_to(REPLACE_BACKUP_ROOT)
        if original.exists():
            continue
        try:
            original.parent.mkdir(parents=True, exist_ok=True)
            try:
                os.link(backup, original)
            except OSError:
                shutil.copy2(backup, original)
            restored += 1
            relative = original.relative_to(PROJECT_ROOT).as_posix()
            if relative.startswith("Content/"):
                folders.add("/Game/" + relative[len("Content/"):].rpartition("/")[0])
        except OSError as error:  # noqa: BLE001
            errors.append("replace recovery: could not restore %s: %s" % (original, error))
    if folders:
        touch_registry_folders(sorted(folders), "recovery")
        try:
            registry = unreal.AssetRegistryHelpers.get_asset_registry()
            registry.scan_paths_synchronous(sorted(folders), True, True)
            log("replace recovery: rescanned asset registry for %s" % ", ".join(sorted(folders)))
        except Exception as error:  # noqa: BLE001
            errors.append("replace recovery: asset registry rescan failed: %s" % error)
    log("replace recovery: restored %d missing old file(s) from the backup of an interrupted cleanup" % restored)
    return restored


def plan_owns_disk_file(plan, path):
    """True when path is an old disk file of this plan (mesh, texture variant or nested folder)."""
    nested_dir = package_disk_folder(plan["folder"] + "/" + plan["id"])
    if nested_dir is not None and nested_dir in path.parents:
        return True
    mesh_dir = package_disk_folder(plan["folder"])
    if mesh_dir is not None and path.parent == mesh_dir and path.name.startswith(plan["asset_name"] + "."):
        return True
    texture_dir = package_disk_folder(plan["folder"] + "/Textures")
    if (texture_dir is not None and path.parent == texture_dir
            and path.name.startswith("T_" + plan["asset_name"] + "_")):
        return True
    return False


def restore_failed_replace(failed_plans, entries, errors):
    """Put the old files back for replace plans whose new import did not complete.

    The replace cleanup deleted every old file. For each failed plan, remove the
    partial new files, then restore the old files from the backup. The content
    folder keeps one complete version of every asset.
    """
    library = unreal.EditorAssetLibrary
    for plan in failed_plans:
        asset_path = plan["asset_path"]
        if library.does_asset_exist(asset_path) or asset_disk_files(asset_path):
            strict_delete_asset(asset_path, errors, plan["id"])
        texture_folder = plan["folder"] + "/Textures"
        prefix = "T_" + plan["asset_name"] + "_"
        disk_dir = package_disk_folder(texture_folder)
        if disk_dir is not None and disk_dir.is_dir():
            for file_path in sorted(disk_dir.glob(prefix + "*.uasset")):
                package = texture_folder + "/" + file_path.stem
                if library.does_asset_exist(package) or asset_disk_files(package):
                    strict_delete_asset(package, errors, plan["id"])
    restored = 0
    folders = set()
    for original, backup in entries:
        if original.exists() or not backup.exists():
            continue
        if not any(plan_owns_disk_file(plan, original) for plan in failed_plans):
            continue
        try:
            original.parent.mkdir(parents=True, exist_ok=True)
            try:
                os.link(backup, original)
            except OSError:
                shutil.copy2(backup, original)
            restored += 1
            relative = original.relative_to(PROJECT_ROOT).as_posix()
            if relative.startswith("Content/"):
                folders.add("/Game/" + relative[len("Content/"):].rpartition("/")[0])
        except OSError as error:  # noqa: BLE001
            errors.append("replace restore: could not restore %s: %s" % (original, error))
    if folders:
        touch_registry_folders(sorted(folders), "restore")
        try:
            registry = unreal.AssetRegistryHelpers.get_asset_registry()
            registry.scan_paths_synchronous(sorted(folders), True, True)
            log("replace restore: rescanned asset registry for %s" % ", ".join(sorted(folders)))
        except Exception as error:  # noqa: BLE001
            errors.append("replace restore: asset registry rescan failed: %s" % error)
    log("replace restore: restored %d old file(s) for %d failed asset(s)" % (restored, len(failed_plans)))
    return restored


def strict_delete_asset(package_path, errors, label, defer_registry=False):
    """Delete one asset, remove leftover files, and verify nothing remains."""
    library = unreal.EditorAssetLibrary
    existed = False
    try:
        existed = library.does_asset_exist(package_path)
    except Exception as error:  # noqa: BLE001
        errors.append("%s: could not check asset %s: %s" % (label, package_path, error))
        return False
    files = asset_disk_files(package_path)
    # For an existing package, load it and use delete_loaded_asset so the file,
    # registry entry and loaded object are removed together. If files were already
    # removed (station kit rebuild), skip loading and clean up directly.
    loaded = None
    if files or existed:
        object_name = package_path.rpartition("/")[2]
        if object_name:
            try:
                loaded = unreal.find_object(None, package_path + "." + object_name)
            except Exception as error:  # noqa: BLE001
                errors.append("%s: could not check loaded asset %s: %s" % (label, package_path, error))
        if loaded is None and files:
            try:
                loaded = library.load_asset(package_path)
            except Exception as error:  # noqa: BLE001
                errors.append("%s: could not load asset for delete %s: %s" % (label, package_path, error))
        if loaded is not None:
            try:
                if library.delete_loaded_asset(loaded):
                    log("%s: deleted loaded asset %s" % (label, package_path))
                else:
                    errors.append("%s: could not delete loaded asset %s" % (label, package_path))
            except Exception as error:  # noqa: BLE001
                errors.append("%s: could not delete loaded asset %s: %s" % (label, package_path, error))
    # Remove any remaining package files directly. This keeps the station kit
    # rebuild path safe when files were pre-deleted or cannot be loaded.
    for file_path in files:
        last_error = None
        for _attempt in range(50):
            try:
                file_path.unlink()
                last_error = None
                break
            except FileNotFoundError:
                last_error = None
                break
            except OSError as error:
                last_error = error
                if getattr(error, "winerror", None) != 32 and not isinstance(error, PermissionError):
                    break
                time.sleep(0.1)
        if last_error is not None:
            errors.append("%s: could not remove %s: %s" % (label, file_path, last_error))
    remaining = asset_disk_files(package_path)
    if remaining:
        errors.append("%s: delete did not remove file(s): %s" % (
            label, ", ".join(str(path) for path in remaining)))
        return False
    if defer_registry:
        return existed or bool(files)
    try:
        still_existed = library.does_asset_exist(package_path)
    except Exception as error:  # noqa: BLE001
        errors.append("%s: could not check registry entry %s: %s" % (label, package_path, error))
        return False
    if still_existed:
        ensure_unregistered([package_path], errors, label)
    return existed or bool(files)


def ensure_unregistered(packages, errors, label):
    """Clear stale registry entries after files are gone; fail if any remain."""
    if not packages:
        return
    library = unreal.EditorAssetLibrary
    try:
        stale = [package for package in packages if library.does_asset_exist(package)]
    except Exception as error:  # noqa: BLE001
        errors.append("%s: could not check asset registry: %s" % (label, error))
        return
    if not stale:
        return
    folders = sorted({package.rpartition("/")[0] for package in stale})
    touch_registry_folders(folders, label)
    try:
        registry = unreal.AssetRegistryHelpers.get_asset_registry()
        registry.scan_paths_synchronous(folders, True, True)
        log("%s: rescanned asset registry for %s" % (label, ", ".join(folders)))
    except Exception as error:  # noqa: BLE001
        warn("%s: asset registry rescan failed: %s" % (label, error))
    try:
        still_stale = [package for package in stale if library.does_asset_exist(package)]
    except Exception as error:  # noqa: BLE001
        errors.append("%s: could not confirm asset removal: %s" % (label, error))
        return
    # A forced rescan can still keep a loaded object. Delete it before checking again.
    for package in still_stale:
        object_name = package.rpartition("/")[2]
        loaded = None
        if object_name:
            try:
                loaded = unreal.find_object(None, package + "." + object_name)
            except Exception as error:  # noqa: BLE001
                errors.append("%s: could not check loaded asset %s: %s" % (label, package, error))
                continue
        if loaded is not None:
            try:
                if library.delete_loaded_asset(loaded):
                    log("%s: cleared loaded asset registry entry %s" % (label, package))
                else:
                    errors.append("%s: could not clear loaded asset %s" % (label, package))
            except Exception as error:  # noqa: BLE001
                errors.append("%s: could not clear loaded asset %s: %s" % (label, package, error))
    try:
        still_stale = [package for package in stale if library.does_asset_exist(package)]
    except Exception as error:  # noqa: BLE001
        errors.append("%s: could not confirm asset removal: %s" % (label, error))
        return
    ghost_entries = []
    for package in still_stale:
        if asset_disk_files(package):
            errors.append("%s: asset still registered after delete: %s" % (label, package))
        else:
            ghost_entries.append(package)
    if ghost_entries:
        # The cached asset registry can list a deleted package again when its folder
        # cache is behind. With no loaded object and no file on disk, the entry is
        # only a stale name: the import writes the new package at the same path.
        warn("%s: registry still lists %d deleted package(s) with no file on disk: %s" % (
            label, len(ghost_entries), ", ".join(ghost_entries)))


def strict_delete_directory(package_folder, errors, label):
    """Delete one old import folder and verify the folder is gone from disk."""
    library = unreal.EditorAssetLibrary
    disk_dir = package_disk_folder(package_folder)
    existed = False
    try:
        existed = library.does_directory_exist(package_folder)
        if existed:
            library.delete_directory(package_folder)
    except Exception as error:  # noqa: BLE001
        errors.append("%s: delete_directory failed for %s: %s" % (label, package_folder, error))
        return False
    if disk_dir is not None and disk_dir.exists():
        log("%s: files remained after delete_directory for %s; removing folder directly" % (
            label, package_folder))
        try:
            shutil.rmtree(disk_dir)
        except OSError as error:
            errors.append("%s: could not remove folder %s: %s" % (label, disk_dir, error))
    if disk_dir is not None and disk_dir.exists():
        errors.append("%s: delete did not remove folder: %s" % (label, disk_dir))
        return False
    return existed


def load_manifest():
    with MANIFEST_PATH.open("r", encoding="utf-8") as handle:
        manifest = json.load(handle)
    assets = manifest.get("assets", [])
    if not isinstance(assets, list) or not assets:
        raise ValueError("asset manifest has no assets")
    return assets


def ordered_plans(plans):
    """Marine armors first, then one cover and one prop, then manifest order."""
    ordered = []
    seen = set()

    def add(plan):
        if plan is not None and plan["id"] not in seen:
            seen.add(plan["id"])
            ordered.append(plan)

    for plan in plans:
        if plan["category"] == "marine_armor":
            add(plan)
    for category in ("cover", "props"):
        for plan in plans:
            if plan["category"] == category:
                add(plan)
                break
    for plan in plans:
        add(plan)
    return ordered


def command_line_tokens():
    tokens = list(sys.argv[1:])
    try:
        command_line = unreal.SystemLibrary.get_command_line()
    except Exception:  # noqa: BLE001
        command_line = ""
    for token in command_line.replace("\"", " ").split():
        if token not in tokens:
            tokens.append(token)
    return tokens


def command_line_option(name):
    tokens = command_line_tokens()
    prefix = name + "="
    for index, token in enumerate(tokens):
        if token == name and index + 1 < len(tokens):
            return tokens[index + 1]
        if token.startswith(prefix):
            return token[len(prefix):]
    return ""


def command_line_has_flag(name):
    return name in command_line_tokens()


def command_line_has_dry_run():
    for argument in sys.argv[1:]:
        if argument.lower() in ("--dry-run", "-dryrun", "--dryrun", "dry-run"):
            return True
    try:
        command_line = unreal.SystemLibrary.get_command_line()
    except Exception:  # noqa: BLE001
        command_line = ""
    for token in command_line.split():
        if token.lower() in ("--dry-run", "-dryrun", "--dryrun"):
            return True
    return False


def try_set_property(obj, name, value):
    try:
        obj.set_editor_property(name, value)
        return True
    except Exception as error:  # noqa: BLE001
        warn("could not set %s on %s: %s" % (name, obj, error))
        return False


def import_task_for(plan, source_path):
    task = unreal.AssetImportTask()
    task.set_editor_property("filename", str(source_path))
    task.set_editor_property("destination_path", plan["folder"])
    task.set_editor_property("destination_name", plan["asset_name"])
    task.set_editor_property("replace_existing", True)
    task.set_editor_property("replace_existing_settings", True)
    task.set_editor_property("automated", True)
    task.set_editor_property("save", True)

    if source_path.suffix.lower() == ".fbx":
        options_class = getattr(unreal, "FbxImportUI", None)
        if options_class is not None:
            options = options_class()
            try_set_property(options, "import_mesh", True)
            try_set_property(options, "import_as_skeletal", False)
            try_set_property(options, "import_materials", False)
            try_set_property(options, "import_textures", False)
            try_set_property(options, "automated_import_should_detect_type", False)
            try_set_property(options, "auto_compute_lod_distances", False)
            try_set_property(options, "lod_number", 0)
            try_set_property(options, "minimum_lod_number", 0)
            fbx_type = getattr(unreal, "FBXImportType", None)
            if fbx_type is not None and hasattr(fbx_type, "FBXIT_STATIC_MESH"):
                try_set_property(options, "mesh_type_to_import", fbx_type.FBXIT_STATIC_MESH)
            data = None
            try:
                data = options.get_editor_property("static_mesh_import_data")
            except Exception:  # noqa: BLE001
                data = None
            if data is not None:
                try_set_property(data, "combine_meshes", True)
                try_set_property(data, "auto_generate_collision", False)
                try_set_property(data, "generate_lightmap_u_vs", True)
                try_set_property(data, "import_uniform_scale", FBX_UNIFORM_SCALE)
                try_set_property(data, "import_mesh_lods", False)
                try_set_property(data, "build_nanite", False)
            try_set_property(task, "options", options)
    return task


def imported_asset_exists(plan):
    # A stale registry entry without a file on disk is not an imported asset.
    return bool(asset_disk_files(plan["asset_path"])) and unreal.EditorAssetLibrary.does_asset_exist(plan["asset_path"])


def asset_class_name(data):
    try:
        return str(data.asset_class_path.asset_name)
    except Exception:  # noqa: BLE001
        return str(data.asset_class)


def texture_role(asset_name):
    lower = asset_name.lower()
    for role, tokens in TEXTURE_ROLE_TOKENS:
        if any(token in lower for token in tokens):
            return role
    return None


def configure_texture(plan, texture_path, role):
    texture = unreal.EditorAssetLibrary.load_asset(texture_path)
    if texture is None:
        return
    if role is None:
        warn("%s: unknown texture role for %s; kept default settings" % (plan["asset_name"], texture_path))
        return
    try:
        texture.set_editor_property("srgb", role == "BaseColor")
        compression = getattr(unreal.TextureCompressionSettings, "TC_DEFAULT", None)
        if role == "Normal":
            compression = getattr(unreal.TextureCompressionSettings, "TC_NORMALMAP", None)
        elif role in ("Roughness", "Metallic"):
            compression = getattr(unreal.TextureCompressionSettings, "TC_MASKS", None)
        if compression is not None:
            texture.set_editor_property("compression_settings", compression)
        unreal.EditorAssetLibrary.save_loaded_asset(texture)
        log("%s: texture %s configured (%s, srgb=%s)" % (
            plan["asset_name"], texture_path, role, role == "BaseColor"))
    except Exception as error:  # noqa: BLE001
        warn("%s: texture settings failed for %s: %s" % (plan["asset_name"], texture_path, error))


def adopt_imported_textures(plan, nested_root):
    """Move GLB textures to <category>/Textures with plan names and settings."""
    library = unreal.EditorAssetLibrary
    adopted = {}
    if not library.does_directory_exist(nested_root):
        return adopted
    texture_folder = plan["folder"] + "/Textures"
    entries = []
    for item in library.list_assets(nested_root, recursive=True, include_folder=False):
        data = library.find_asset_data(item)
        if asset_class_name(data) != "Texture2D":
            continue
        entries.append((str(data.package_name), str(data.asset_name)))
    roles = [texture_role(original) for _package, original in entries]
    # Meshy single-texture GLBs name their only texture "...Texture0" with no
    # role token. Treat that one texture as BaseColor.
    if len(entries) == 1 and roles[0] is None:
        roles[0] = "BaseColor"
        log("%s: single generic texture treated as BaseColor" % plan["id"])
    for (package, original), role in zip(entries, roles):
        suffix = role or pascal_case(original)
        base_name = "T_%s_%s" % (plan["asset_name"], suffix)
        destination = texture_folder + "/" + base_name
        if role:
            # A known role must keep its canonical name. A re-import replaces
            # the old texture instead of creating a _2 duplicate.
            if library.does_asset_exist(destination) or asset_disk_files(destination):
                errors = []
                strict_delete_asset(destination, errors, plan["id"])
                for error in errors:
                    warn(error)
                if not errors:
                    log("%s: removed existing texture %s for replacement" % (
                        plan["id"], destination))
        else:
            index = 2
            while library.does_asset_exist(destination):
                destination = texture_folder + "/%s_%d" % (base_name, index)
                index += 1
        if not library.rename_asset(package, destination):
            warn("%s: could not move texture %s to %s" % (plan["asset_name"], package, destination))
            continue
        log("%s: moved texture %s -> %s" % (plan["id"], package, destination))
        configure_texture(plan, destination, role)
        if role:
            adopted[role] = destination
    plan["textures"] = adopted
    return adopted


def adopt_imported_mesh(plan):
    """Move an asset imported into a nested folder to the planned asset path."""
    if imported_asset_exists(plan):
        return True
    library = unreal.EditorAssetLibrary
    if not library.does_directory_exist(plan["folder"]):
        return False
    candidate = None
    for item in library.list_assets(plan["folder"], recursive=True, include_folder=False):
        data = library.find_asset_data(item)
        if str(data.asset_name) != plan["asset_name"]:
            continue
        package = str(data.package_name)
        if package == plan["asset_path"]:
            # A cached registry can still list the deleted old package at the planned
            # path. It is not an imported asset, so look on for the new one.
            continue
        if not asset_disk_files(package):
            continue
        if asset_class_name(data) in ("StaticMesh", ""):
            candidate = package
            break
    if not candidate:
        return False
    prefix = plan["folder"] + "/"
    nested_root = None
    if candidate.startswith(prefix):
        nested_root = plan["folder"] + "/" + candidate[len(prefix):].split("/", 1)[0]
        if nested_root == candidate or nested_root == plan["asset_path"]:
            nested_root = None
    if not library.rename_asset(candidate, plan["asset_path"]):
        return False
    log("%s: moved %s -> %s" % (plan["id"], candidate, plan["asset_path"]))
    if nested_root is not None:
        adopt_imported_textures(plan, nested_root)
        if library.does_directory_exist(nested_root):
            library.delete_directory(nested_root)
    return imported_asset_exists(plan)


def save_static_mesh(mesh):
    if mesh is None:
        return
    try:
        # Force the save: a collision change made without PostEditChange does not
        # always mark the package dirty.
        unreal.EditorAssetLibrary.save_loaded_asset(mesh, False)
    except TypeError:
        try:
            unreal.EditorAssetLibrary.save_loaded_asset(mesh)
        except Exception as error:  # noqa: BLE001
            warn("could not save mesh %s: %s" % (mesh, error))
    except Exception as error:  # noqa: BLE001
        warn("could not save mesh %s: %s" % (mesh, error))


def apply_nanite(plan, mesh):
    if mesh is None:
        return
    try:
        settings = mesh.get_editor_property("nanite_settings")
        # Setting the same value still calls PostEditChange and rebuilds the mesh.
        if bool(settings.get_editor_property("enabled")) == bool(plan["nanite"]):
            return
        settings.set_editor_property("enabled", bool(plan["nanite"]))
        mesh.set_editor_property("nanite_settings", settings)
    except Exception as error:  # noqa: BLE001
        warn("%s: Nanite setup skipped: %s" % (plan["asset_name"], error))


def static_mesh_subsystem():
    subsystem = unreal.get_editor_subsystem(unreal.StaticMeshEditorSubsystem)
    if subsystem is None:
        # The editor subsystem is not created in some commandlet runs. Its class
        # default object exposes the same stateless collision helpers.
        default_object = getattr(unreal.StaticMeshEditorSubsystem, "get_default_object", None)
        if default_object is not None:
            subsystem = default_object()
        else:
            subsystem = unreal.new_object(unreal.StaticMeshEditorSubsystem)
    return subsystem


def set_section_collision(plan, mesh, subsystem, enabled):
    changed = 0
    try:
        for lod_index in range(mesh.get_num_lods()):
            for section_index in range(mesh.get_num_sections(lod_index)):
                # enable_section_collision always calls PostEditChange, so only
                # call it on a section whose collision state must change.
                if bool(subsystem.is_section_collision_enabled(mesh, lod_index, section_index)) == bool(enabled):
                    continue
                subsystem.enable_section_collision(mesh, enabled, lod_index, section_index)
                changed += 1
    except Exception as error:  # noqa: BLE001
        warn("%s: section collision update failed: %s" % (plan["asset_name"], error))
    return changed


def set_collision_trace_flag(plan, mesh, flag_name):
    flag = getattr(unreal, "CollisionTraceFlag", None)
    flag = getattr(flag, flag_name, None) if flag is not None else None
    if flag is None:
        warn("%s: CollisionTraceFlag.%s is missing" % (plan["asset_name"], flag_name))
        return False
    try:
        body = mesh.get_editor_property("body_setup")
        if body is None:
            warn("%s: body setup is missing; could not set %s" % (plan["asset_name"], flag_name))
            return False
        body.set_editor_property("collision_trace_flag", flag)
        return True
    except Exception as error:  # noqa: BLE001
        warn("%s: could not set %s: %s" % (plan["asset_name"], flag_name, error))
        return False


def disable_complex_collision(plan, mesh, subsystem):
    sections = set_section_collision(plan, mesh, subsystem, False)
    set_collision_trace_flag(plan, mesh, "CTF_USE_SIMPLE_AS_COMPLEX")
    log("%s: collision disabled on %d mesh sections" % (plan["asset_name"], sections))


def collision_matches_plan(plan, mesh):
    """Return True when the mesh collision state already matches the plan rule."""
    try:
        rule = plan["collision"]
        if rule not in ("none", "box"):
            # Convex hull shape cannot be checked from Python, so regenerate it.
            return False
        subsystem = static_mesh_subsystem()
        body = mesh.get_editor_property("body_setup")
        if body is None:
            return False
        simple = subsystem.get_simple_collision_count(mesh)
        convex = subsystem.get_convex_collision_count(mesh)
        simple_flag = getattr(unreal.CollisionTraceFlag, "CTF_USE_SIMPLE_AS_COMPLEX", None)
        flag = body.get_editor_property("collision_trace_flag")
        if flag != simple_flag:
            return False
        if rule == "none":
            if simple != 0 or convex != 0:
                return False
            for lod_index in range(mesh.get_num_lods()):
                for section_index in range(mesh.get_num_sections(lod_index)):
                    if subsystem.is_section_collision_enabled(mesh, lod_index, section_index):
                        return False
            return True
        if simple != 1 or convex != 0:
            return False
        agg = body.get_editor_property("agg_geom")
        boxes = agg.get_editor_property("box_elems") if agg is not None else []
        if len(boxes) != 1:
            return False
        box = boxes[0]
        center = box.get_editor_property("center")
        bounds = mesh.get_bounds()
        origin = bounds.origin
        extent = bounds.box_extent
        values = (center.x, center.y, center.z,
                  box.get_editor_property("x"), box.get_editor_property("y"), box.get_editor_property("z"))
        expected = (origin.x, origin.y, origin.z, extent.x * 2.0, extent.y * 2.0, extent.z * 2.0)
        return not bounds_changed(values, expected, 0.5)
    except Exception as error:  # noqa: BLE001
        warn("%s: collision state check failed: %s" % (plan["asset_name"], error))
        return False


def apply_collision(plan, mesh):
    """Apply the plan collision rule. Return True when the collision changed."""
    if mesh is None:
        return False
    changed = False
    if collision_matches_plan(plan, mesh):
        log("%s: collision already matches %s rule" % (plan["asset_name"], plan["collision"]))
    else:
        changed = True
        rule = plan["collision"]
        try:
            subsystem = static_mesh_subsystem()
            # Use the *WithNotification helpers with bApplyChanges=False. The default
            # bApplyChanges=True calls UStaticMesh::PostEditChange(), which rebuilds
            # the mesh and recalculates the stored bounds from the Nanite build data,
            # bringing back the old inflated bounds. Collision only changes the body
            # setup, and the helpers already invalidate and refresh it.
            subsystem.remove_collisions_with_notification(mesh, False)
            if rule == "none":
                disable_complex_collision(plan, mesh, subsystem)
            elif rule == "convex":
                if not subsystem.set_convex_decomposition_collisions_with_notification(mesh, 8, 16, 100000, False):
                    warn("%s: convex collision generation returned false" % plan["asset_name"])
            else:
                shape_type = getattr(unreal, "ScriptCollisionShapeType", None)
                if shape_type is None or not hasattr(shape_type, "BOX"):
                    warn("%s: collision setup skipped: ScriptCollisionShapeType is missing" % plan["asset_name"])
                else:
                    # A box hull covers the full mesh bounds. Use it for complex queries too,
                    # so sloped or recessed visual tops cannot lower the collision top trace.
                    set_collision_trace_flag(plan, mesh, "CTF_USE_SIMPLE_AS_COMPLEX")
                    count = subsystem.add_simple_collisions_with_notification(mesh, shape_type.BOX, False)
                    if count < 0:
                        warn("%s: simple box collision failed" % plan["asset_name"])
                    else:
                        log("%s: box collision uses simple hull top for all traces" % plan["asset_name"])
        except Exception as error:  # noqa: BLE001
            warn("%s: collision setup failed: %s" % (plan["asset_name"], error))
    return changed


def enforce_single_lod(plan, mesh):
    if mesh is None:
        return
    try:
        count = mesh.get_num_lods()
        if count > 1:
            if static_mesh_subsystem().remove_lods(mesh):
                log("%s: removed auto LODs (%d -> 1)" % (plan["asset_name"], count))
                save_static_mesh(mesh)
            else:
                warn("%s: could not remove auto LODs" % plan["asset_name"])
    except Exception as error:  # noqa: BLE001
        warn("%s: LOD check failed: %s" % (plan["asset_name"], error))


def correct_mesh_transform(plan, mesh, source_label):
    """Bake pivot to bottom centre and source facing yaw into the mesh."""
    if mesh is None:
        return
    try:
        options = unreal.GeometryScriptCopyMeshFromAssetOptions()
        read_lod = unreal.GeometryScriptMeshReadLOD()
        read_lod.set_editor_property("lod_index", 0)
        result = unreal.GeometryScript_AssetUtils.copy_mesh_from_static_mesh(
            mesh, unreal.DynamicMesh(), options, read_lod
        )
        dynamic_mesh = result[0] if isinstance(result, (tuple, list)) else result
        box = unreal.GeometryScript_MeshQueries.get_mesh_bounding_box(dynamic_mesh)
        low = box.get_editor_property("min")
        high = box.get_editor_property("max")
        shift = unreal.Vector(-(low.x + high.x) * 0.5, -(low.y + high.y) * 0.5, -low.z)
        changed = False
        if (abs(shift.x) > PIVOT_TOLERANCE_CM or abs(shift.y) > PIVOT_TOLERANCE_CM
                or abs(shift.z) > PIVOT_TOLERANCE_CM):
            unreal.GeometryScript_MeshTransforms.translate_mesh(dynamic_mesh, shift)
            log("%s: pivot moved to bottom centre (dx=%.1f dy=%.1f dz=%.1f cm)" % (
                plan["asset_name"], shift.x, shift.y, shift.z))
            changed = True
        yaw = FACING_YAW_BY_SOURCE.get(source_label, 0.0)
        if abs(yaw) > 0.01:
            rotation = unreal.Rotator()
            rotation.set_editor_property("pitch", 0.0)
            rotation.set_editor_property("yaw", yaw)
            rotation.set_editor_property("roll", 0.0)
            unreal.GeometryScript_MeshTransforms.rotate_mesh(
                dynamic_mesh, rotation, unreal.Vector(0.0, 0.0, 0.0)
            )
            log("%s: applied %.1f deg yaw facing correction (%s)" % (plan["asset_name"], yaw, source_label))
            changed = True
        if changed:
            to_asset = unreal.GeometryScriptCopyMeshToAssetOptions()
            to_asset.set_editor_property("replace_materials", False)
            write_lod = unreal.GeometryScriptMeshWriteLOD()
            write_lod.set_editor_property("lod_index", 0)
            unreal.GeometryScript_AssetUtils.copy_mesh_to_static_mesh(
                dynamic_mesh, mesh, to_asset, write_lod, True
            )
            save_static_mesh(mesh)
    except Exception as error:  # noqa: BLE001
        warn("%s: pivot/facing correction failed: %s" % (plan["asset_name"], error))


def orient_weapon_mesh(plan, mesh):
    """Center a generated weapon and rotate its longest axis onto +X (barrel axis)."""
    if mesh is None:
        return
    try:
        options = unreal.GeometryScriptCopyMeshFromAssetOptions()
        read_lod = unreal.GeometryScriptMeshReadLOD()
        read_lod.set_editor_property("lod_index", 0)
        result = unreal.GeometryScript_AssetUtils.copy_mesh_from_static_mesh(
            mesh, unreal.DynamicMesh(), options, read_lod
        )
        dynamic_mesh = result[0] if isinstance(result, (tuple, list)) else result
        box = unreal.GeometryScript_MeshQueries.get_mesh_bounding_box(dynamic_mesh)
        low = box.get_editor_property("min")
        high = box.get_editor_property("max")
        size = (high.x - low.x, high.y - low.y, high.z - low.z)
        longest = 0
        if size[1] > size[longest]:
            longest = 1
        if size[2] > size[longest]:
            longest = 2
        if longest == 1:
            rot = unreal.Rotator()
            rot.set_editor_property("yaw", -90.0)
            unreal.GeometryScript_MeshTransforms.rotate_mesh(dynamic_mesh, rot, unreal.Vector(0.0, 0.0, 0.0))
        elif longest == 2:
            rot = unreal.Rotator()
            rot.set_editor_property("pitch", 90.0)
            unreal.GeometryScript_MeshTransforms.rotate_mesh(dynamic_mesh, rot, unreal.Vector(0.0, 0.0, 0.0))
        box = unreal.GeometryScript_MeshQueries.get_mesh_bounding_box(dynamic_mesh)
        low = box.get_editor_property("min")
        high = box.get_editor_property("max")
        center = unreal.Vector((low.x + high.x) * 0.5, (low.y + high.y) * 0.5, (low.z + high.z) * 0.5)
        unreal.GeometryScript_MeshTransforms.translate_mesh(dynamic_mesh, unreal.Vector(-center.x, -center.y, -center.z))
        to_asset = unreal.GeometryScriptCopyMeshToAssetOptions()
        to_asset.set_editor_property("replace_materials", False)
        write_lod = unreal.GeometryScriptMeshWriteLOD()
        write_lod.set_editor_property("lod_index", 0)
        unreal.GeometryScript_AssetUtils.copy_mesh_to_static_mesh(
            dynamic_mesh, mesh, to_asset, write_lod, True
        )
        save_static_mesh(mesh)
        log("%s: weapon oriented longest axis %d -> +X and centered" % (plan["asset_name"], longest))
    except Exception as error:  # noqa: BLE001
        warn("%s: weapon orientation failed: %s" % (plan["asset_name"], error))


def target_size_ranges(category, asset_id):
    if category == "marine_armor":
        return {"height": (175.0, 195.0)}
    if asset_id == "alien_robot_drone":
        return {"height": (80.0, 120.0)}
    if asset_id in ("alien_robot_trooper", "alien_robot_marksman"):
        return {"height": (180.0, 210.0)}
    if asset_id in ("alien_robot_heavy", "alien_robot_miniboss", "alien_robot_boss"):
        return {"height": (250.0, 400.0)}
    if category == "pirate_enemies":
        return {"height": (180.0, 220.0)}
    if category == "cover":
        height = (100.0, 110.0) if asset_id.startswith("cover_low") else (150.0, 165.0)
        return {"height": height, "width": (150.0, 250.0)}
    if category == "station_biomes":
        # Every biome set piece stands inside one 400 cm room grid cell with a
        # 4 cm wall margin on each side. All three axes must stay within 392 cm.
        return {"footprint": (200.0, STATION_BIOME_MAX_CM), "height": (200.0, STATION_BIOME_MAX_CM)}
    if category == "props":
        if asset_id in STATION_FURNITURE_PROPS:
            return {"largest": (30.0, 230.0)}
        return {"largest": (30.0, 120.0)}
    if category == "station_kit":
        if asset_id in ("station_cargo_bay", "station_reactor_room", "station_reactor_room_shell"):
            return {"footprint": (600.0, 1000.0), "height": (300.0, 500.0)}
        if asset_id in ("station_floor_panel", "station_ceiling_panel"):
            return {"footprint": (300.0, 500.0), "height": (5.0, 60.0)}
        return {"footprint": (300.0, 500.0), "height": (300.0, 500.0)}
    if category == "planets":
        return {"largest": (2000.0, 10000.0)}
    return {}


def station_kit_target_dimensions(asset_id):
    """Exact plan dimensions for the 500/800 cm station kit grids."""
    if asset_id == "station_floor_panel":
        return (500.0, 500.0, 15.0)
    if asset_id == "station_ceiling_panel":
        return (500.0, 500.0, 30.0)
    if asset_id in ("station_wall_bulkhead", "station_wall_door_frame"):
        return (18.0, 500.0, 500.0)
    if asset_id == "station_airlock_door":
        return (420.0, 22.5, 427.5)
    if asset_id in (
        "station_corridor_straight", "station_corridor_corner",
        "station_junction_t", "station_junction_cross", "station_airlock",
    ):
        return (500.0, 500.0, 500.0)
    if asset_id in ("station_cargo_bay", "station_reactor_room", "station_reactor_room_shell"):
        return (800.0, 800.0, 400.0)
    return None


def size_values(size):
    return {
        "height": size[2],
        "width": max(size[0], size[1]),
        "footprint": max(size[0], size[1]),
        "largest": max(size),
    }


def size_in_band(plan, size):
    values = size_values(size)
    for label, (low, high) in target_size_ranges(plan["category"], plan["id"]).items():
        value = values[label]
        if value < low or value > high:
            return False
    return True


def desired_scale(plan, size):
    """Return per-axis scale factors that put the mesh in its plan size range."""
    x, y, z = size
    if min(x, y, z) <= 0.0:
        return (1.0, 1.0, 1.0)
    if plan["category"] == "station_kit":
        target = station_kit_target_dimensions(plan["id"])
        if target is not None:
            return (target[0] / x, target[1] / y, target[2] / z)
    if plan["category"] == "station_biomes":
        # Fit every station biome inside the 400 cm room grid with a 4 cm wall
        # margin on each side. Use one uniform scale to keep true proportions.
        largest = max(x, y, z)
        if largest > 0.0:
            scale = STATION_BIOME_MAX_CM / largest
            return (scale, scale, scale)
        return (1.0, 1.0, 1.0)
    if size_in_band(plan, size):
        return (1.0, 1.0, 1.0)
    ranges = target_size_ranges(plan["category"], plan["id"])
    if plan["category"] == "cover" and "height" in ranges and "width" in ranges:
        height_factor = sum(ranges["height"]) * 0.5 / z
        width_low, width_high = ranges["width"]
        if width_low <= max(x, y) * height_factor <= width_high:
            return (height_factor, height_factor, height_factor)
        width_factor = sum(ranges["width"]) * 0.5 / max(x, y)
        return (width_factor, width_factor, height_factor)
    if len(ranges) == 1:
        label, (low, high) = next(iter(ranges.items()))
        value = size_values(size)[label]
        factor = ((low + high) * 0.5) / value
        return (factor, factor, factor)
    return (1.0, 1.0, 1.0)


def fit_mesh_to_plan(plan, mesh, save=True):
    """Rebuild mesh geometry at plan size. Return True when the mesh changed."""
    if mesh is None:
        return False
    try:
        bounds = mesh.get_bounds()
        extent = bounds.box_extent
        size = (extent.x * 2.0, extent.y * 2.0, extent.z * 2.0)
        scales = desired_scale(plan, size)
        needs_scale = any(abs(value - 1.0) > 0.002 for value in scales)
        is_weapon = plan["category"] == "weapons"
        if is_weapon:
            # Weapons use a centred mesh pivot, not a floor pivot.
            needs_pivot = (abs(bounds.origin.x) > 0.01 or abs(bounds.origin.y) > 0.01
                           or abs(bounds.origin.z) > 0.01)
        else:
            min_z = bounds.origin.z - extent.z
            needs_pivot = (abs(min_z) > 0.01 or abs(bounds.origin.x) > 0.01
                           or abs(bounds.origin.y) > 0.01)
        if not needs_scale and not needs_pivot:
            return False
        options = unreal.GeometryScriptCopyMeshFromAssetOptions()
        read_lod = unreal.GeometryScriptMeshReadLOD()
        read_lod.set_editor_property("lod_index", 0)
        result = unreal.GeometryScript_AssetUtils.copy_mesh_from_static_mesh(
            mesh, unreal.DynamicMesh(), options, read_lod
        )
        dynamic_mesh = result[0] if isinstance(result, (tuple, list)) else result
        if needs_scale:
            box = unreal.GeometryScript_MeshQueries.get_mesh_bounding_box(dynamic_mesh)
            low = box.get_editor_property("min")
            high = box.get_editor_property("max")
            if is_weapon:
                origin = unreal.Vector((low.x + high.x) * 0.5, (low.y + high.y) * 0.5,
                                       (low.z + high.z) * 0.5)
            else:
                origin = unreal.Vector((low.x + high.x) * 0.5, (low.y + high.y) * 0.5, low.z)
            unreal.GeometryScript_MeshTransforms.scale_mesh(
                dynamic_mesh, unreal.Vector(scales[0], scales[1], scales[2]), origin
            )
        box = unreal.GeometryScript_MeshQueries.get_mesh_bounding_box(dynamic_mesh)
        low = box.get_editor_property("min")
        high = box.get_editor_property("max")
        if is_weapon:
            shift = unreal.Vector(-(low.x + high.x) * 0.5, -(low.y + high.y) * 0.5,
                                  -(low.z + high.z) * 0.5)
        else:
            shift = unreal.Vector(-(low.x + high.x) * 0.5, -(low.y + high.y) * 0.5, -low.z)
        if abs(shift.x) > 0.01 or abs(shift.y) > 0.01 or abs(shift.z) > 0.01:
            unreal.GeometryScript_MeshTransforms.translate_mesh(dynamic_mesh, shift)
        to_asset = unreal.GeometryScriptCopyMeshToAssetOptions()
        to_asset.set_editor_property("replace_materials", False)
        write_lod = unreal.GeometryScriptMeshWriteLOD()
        write_lod.set_editor_property("lod_index", 0)
        unreal.GeometryScript_AssetUtils.copy_mesh_to_static_mesh(
            dynamic_mesh, mesh, to_asset, write_lod, True
        )
        if save:
            save_static_mesh(mesh)
        if needs_scale:
            log("%s: rebuilt mesh with scale (%.3f, %.3f, %.3f)" % (
                plan["asset_name"], scales[0], scales[1], scales[2]))
        elif is_weapon:
            log("%s: pivot moved to mesh centre, size unchanged (dx=%.1f dy=%.1f dz=%.1f cm)" % (
                plan["asset_name"], shift.x, shift.y, shift.z))
        else:
            log("%s: pivot moved to bottom centre, size unchanged (dx=%.1f dy=%.1f dz=%.1f cm)" % (
                plan["asset_name"], shift.x, shift.y, shift.z))
        if plan["category"] == "station_biomes":
            horizontal = max(abs(scales[0]), abs(scales[1]))
            if horizontal > 0.0:
                log("%s: vertical/horizontal scale ratio %.2fx (proportions kept when 1.00)" % (
                    plan["asset_name"], abs(scales[2]) / horizontal))
        if plan["category"] == "station_biomes":
            fitted = unreal.GeometryScript_MeshQueries.get_mesh_bounding_box(dynamic_mesh)
            flo = fitted.get_editor_property("min")
            fhi = fitted.get_editor_property("max")
            fx, fy, fz = fhi.x - flo.x, fhi.y - flo.y, fhi.z - flo.z
            footprint = max(fx, fy)
            log("%s: 400 cm room fit bounds %.1f x %.1f x %.1f cm, height/footprint %.3fx" % (
                plan["asset_name"], fx, fy, fz, fz / max(1.0, footprint)))
        return True
    except Exception as error:  # noqa: BLE001
        warn("%s: size fit failed: %s" % (plan["asset_name"], error))
        return False


def bounds_snapshot(mesh):
    bounds = mesh.get_bounds()
    origin = bounds.origin
    extent = bounds.box_extent
    return (origin.x, origin.y, origin.z,
            extent.x * 2.0, extent.y * 2.0, extent.z * 2.0)


def bounds_changed(before, after, tolerance=0.1):
    return any(abs(first - second) > tolerance for first, second in zip(before, after))


def bounds_centered(snapshot, tolerance=1.0):
    return all(abs(value) <= tolerance for value in snapshot[:3])


BOUNDS_TOLERANCE_CM = 0.1


def geometry_bounds(mesh):
    """Return LOD0 vertex bounds (origin, extent, size) in cm, not the cached asset bounds."""
    options = unreal.GeometryScriptCopyMeshFromAssetOptions()
    read_lod = unreal.GeometryScriptMeshReadLOD()
    read_lod.set_editor_property("lod_index", 0)
    result = unreal.GeometryScript_AssetUtils.copy_mesh_from_static_mesh(
        mesh, unreal.DynamicMesh(), options, read_lod
    )
    dynamic_mesh = result[0] if isinstance(result, (tuple, list)) else result
    box = unreal.GeometryScript_MeshQueries.get_mesh_bounding_box(dynamic_mesh)
    low = box.get_editor_property("min")
    high = box.get_editor_property("max")
    origin = ((low.x + high.x) * 0.5, (low.y + high.y) * 0.5, (low.z + high.z) * 0.5)
    extent = ((high.x - low.x) * 0.5, (high.y - low.y) * 0.5, (high.z - low.z) * 0.5)
    size = (high.x - low.x, high.y - low.y, high.z - low.z)
    return origin, extent, size


def rebuild_mesh_from_lod0(mesh):
    """Write the LOD0 geometry back to the mesh so Unreal recalculates its stored bounds."""
    if mesh is None:
        return False
    try:
        options = unreal.GeometryScriptCopyMeshFromAssetOptions()
        read_lod = unreal.GeometryScriptMeshReadLOD()
        read_lod.set_editor_property("lod_index", 0)
        result = unreal.GeometryScript_AssetUtils.copy_mesh_from_static_mesh(
            mesh, unreal.DynamicMesh(), options, read_lod
        )
        dynamic_mesh = result[0] if isinstance(result, (tuple, list)) else result
        to_asset = unreal.GeometryScriptCopyMeshToAssetOptions()
        to_asset.set_editor_property("replace_materials", False)
        write_lod = unreal.GeometryScriptMeshWriteLOD()
        write_lod.set_editor_property("lod_index", 0)
        unreal.GeometryScript_AssetUtils.copy_mesh_to_static_mesh(
            dynamic_mesh, mesh, to_asset, write_lod, True
        )
        return True
    except Exception as error:  # noqa: BLE001
        warn("mesh rebuild failed: %s" % error)
        return False


def refresh_mesh_bounds(plan, mesh):
    """Rebuild a mesh whose stored bounds do not match its LOD0 geometry.

    A mesh saved with stale, inflated stored bounds keeps them, and the size
    audit reads those stored bounds. Rebuild the mesh when the stored bounds
    differ from the vertices. Return True when they match afterwards.
    """
    if mesh is None:
        return False
    try:
        origin, extent, size = geometry_bounds(mesh)
        geometry = (origin[0], origin[1], origin[2], size[0], size[1], size[2])
        stored = bounds_snapshot(mesh)
        if not bounds_changed(stored, geometry, BOUNDS_TOLERANCE_CM):
            return True
        stored_min_z = stored[2] - stored[5] * 0.5
        geometry_min_z = origin[2] - extent[2]
        warn("%s: stored bounds %.1f x %.1f x %.1f cm, min_z %.1f cm differ from geometry "
             "%.1f x %.1f x %.1f cm, min_z %.1f cm; rebuilding mesh" % (
                 plan["asset_name"], stored[3], stored[4], stored[5], stored_min_z,
                 size[0], size[1], size[2], geometry_min_z))
        if not rebuild_mesh_from_lod0(mesh):
            warn("%s: stored bounds not refreshed: mesh rebuild failed" % plan["asset_name"])
            return False
        stored = bounds_snapshot(mesh)
        if bounds_changed(stored, geometry, BOUNDS_TOLERANCE_CM):
            warn("%s: stored bounds still %.1f x %.1f x %.1f cm after rebuild, geometry "
                 "%.1f x %.1f x %.1f cm" % (
                     plan["asset_name"], stored[3], stored[4], stored[5], size[0], size[1], size[2]))
            return False
        log("%s: stored bounds rebuilt from geometry: %.1f x %.1f x %.1f cm, min_z %.1f cm" % (
            plan["asset_name"], stored[3], stored[4], stored[5], stored[2] - stored[5] * 0.5))
        return True
    except Exception as error:  # noqa: BLE001
        warn("%s: stored bounds refresh failed: %s" % (plan["asset_name"], error))
        return False


def verify_scale_for_plan(plan, mesh):
    if mesh is None:
        return False
    try:
        origin, extent, size = geometry_bounds(mesh)
        min_z = origin[2] - extent[2]
        values = size_values(size)
        ok = True
        cached = bounds_snapshot(mesh)
        geometry = (origin[0], origin[1], origin[2], size[0], size[1], size[2])
        if bounds_changed(cached, geometry, BOUNDS_TOLERANCE_CM):
            cached_min_z = cached[2] - cached[5] * 0.5
            warn("%s: cached bounds %.1f x %.1f x %.1f cm, min_z %.1f cm differ from geometry "
                 "%.1f x %.1f x %.1f cm, min_z %.1f cm" % (
                     plan["asset_name"], cached[3], cached[4], cached[5], cached_min_z,
                     size[0], size[1], size[2], min_z))
            ok = False
        for label, (low, high) in target_size_ranges(plan["category"], plan["id"]).items():
            value = values[label]
            if value < low or value > high:
                warn("%s: %s %.1f cm is outside plan range %.0f to %.0f cm" % (
                    plan["asset_name"], label, value, low, high))
                ok = False
        if plan["category"] == "station_kit":
            target = station_kit_target_dimensions(plan["id"])
            if target is not None:
                for axis, got, want in zip(("x", "y", "z"), size, target):
                    if abs(got - want) > 2.0:
                        warn("%s: station kit %s %.1f cm, target %.1f cm" % (
                            plan["asset_name"], axis, got, want))
                        ok = False
        if plan["category"] == "weapons":
            if (abs(origin[0]) > 1.0 or abs(origin[1]) > 1.0
                    or abs(origin[2]) > 1.0):
                warn("%s: weapon pivot is not centred (origin %.1f %.1f %.1f cm)" % (
                    plan["asset_name"], origin[0], origin[1], origin[2]))
                ok = False
        elif abs(min_z) > 1.0:
            warn("%s: pivot is not on the floor (min_z %.1f cm)" % (plan["asset_name"], min_z))
            ok = False
        try:
            nanite_enabled = bool(mesh.get_editor_property("nanite_settings").get_editor_property("enabled"))
            if nanite_enabled != bool(plan["nanite"]):
                warn("%s: Nanite enabled is %s, expected %s" % (
                    plan["asset_name"], nanite_enabled, bool(plan["nanite"])))
                ok = False
        except Exception as error:  # noqa: BLE001
            warn("%s: Nanite check failed: %s" % (plan["asset_name"], error))
            ok = False
        log("%s: size check %.1f x %.1f x %.1f cm, min_z %.1f cm" % (
            plan["asset_name"], size[0], size[1], size[2], min_z))
        return ok
    except Exception as error:  # noqa: BLE001
        warn("%s: size check failed: %s" % (plan["asset_name"], error))
        return False


def check_scale(plan, mesh):
    """Log bounds and flag units that miss the plan target size bands."""
    if mesh is None:
        return
    try:
        bounds = mesh.get_bounds()
        extent = bounds.box_extent
        size = (extent.x * 2.0, extent.y * 2.0, extent.z * 2.0)
        min_z = bounds.origin.z - extent.z
        log("%s: bounds %.1f x %.1f x %.1f cm, min_z %.1f cm" % (
            plan["asset_name"], size[0], size[1], size[2], min_z))
        values = {
            "height": size[2],
            "width": max(size[0], size[1]),
            "footprint": max(size[0], size[1]),
            "largest": max(size),
        }
        for label, (low, high) in target_size_ranges(plan["category"], plan["id"]).items():
            value = values[label]
            if value < low or value > high:
                warn("%s: %s %.1f cm is outside plan range %.0f to %.0f cm" % (
                    plan["asset_name"], label, value, low, high))
        if plan["category"] != "weapons" and abs(min_z) > 1.0:
            warn("%s: pivot is not on the floor (min_z %.1f cm)" % (plan["asset_name"], min_z))
    except Exception as error:  # noqa: BLE001
        warn("%s: scale check failed: %s" % (plan["asset_name"], error))


def ensure_material_instance(plan, mesh):
    """Create MI_<AssetName> from the category master and use it on the imported mesh."""
    master_path = MARINE_MASTER_MATERIAL_PATH if plan["category"] == "marine_armor" else MASTER_MATERIAL_PATH
    master = unreal.EditorAssetLibrary.load_asset(master_path) if unreal.EditorAssetLibrary.does_asset_exist(master_path) else None
    if master is None:
        warn("%s: master material %s is missing; material instance skipped" % (plan["asset_name"], master_path))
        return None
    try:
        mi = None
        if unreal.EditorAssetLibrary.does_asset_exist(plan["material_path"]):
            mi = unreal.EditorAssetLibrary.load_asset(plan["material_path"])
        else:
            factory_class = getattr(unreal, "MaterialInstanceConstantFactoryNew", None)
            asset_tools = unreal.AssetToolsHelpers.get_asset_tools()
            if factory_class is None:
                warn("%s: MaterialInstanceConstantFactoryNew is missing" % plan["asset_name"])
                return None
            mi = asset_tools.create_asset(
                plan["material_name"],
                MATERIAL_DESTINATION,
                getattr(unreal, "MaterialInstanceConstant", None),
                factory_class(),
            )
        if mi is None:
            warn("%s: could not create material instance" % plan["asset_name"])
            return None
        editing = getattr(unreal, "MaterialEditingLibrary", None)
        if editing is not None and hasattr(editing, "set_material_instance_parent"):
            editing.set_material_instance_parent(mi, master)
        textures = plan.get("textures") or {}
        base_color_path = textures.get("BaseColor")
        if base_color_path and editing is not None:
            base_texture = unreal.EditorAssetLibrary.load_asset(base_color_path)
            if base_texture is None:
                warn("%s: BaseColor texture missing at %s" % (plan["asset_name"], base_color_path))
            else:
                try:
                    try:
                        editing.set_material_instance_texture_parameter_value(mi, "BaseColorMap", base_texture)
                    except Exception:  # noqa: BLE001
                        editing.set_material_instance_texture_parameter_value(mi, "BaseColorMap", base_texture, True)
                    try:
                        editing.set_material_instance_scalar_parameter_value(mi, "BaseColorMapStrength", 1.0)
                    except Exception:  # noqa: BLE001
                        editing.set_material_instance_scalar_parameter_value(mi, "BaseColorMapStrength", 1.0, True)
                    if hasattr(editing, "update_material_instance"):
                        editing.update_material_instance(mi)
                    log("%s: wired BaseColor texture %s -> %s" % (
                        plan["asset_name"], base_color_path, plan["material_name"]))
                except Exception as error:  # noqa: BLE001
                    warn("%s: could not set BaseColor texture on %s: %s" % (
                        plan["asset_name"], plan["material_name"], error))
        if mesh is not None:
            try:
                materials = mesh.get_editor_property("static_materials")
                for index in range(len(materials)):
                    mesh.set_material(index, mi)
                save_static_mesh(mesh)
            except Exception as error:  # noqa: BLE001
                warn("%s: could not assign material instance to mesh: %s" % (plan["asset_name"], error))
        unreal.EditorAssetLibrary.save_loaded_asset(mi)
        return mi
    except Exception as error:  # noqa: BLE001
        warn("%s: material instance setup failed: %s" % (plan["asset_name"], error))
        return None


def import_one(plan):
    glb_ok = existing_file(plan["glb"])
    fbx_ok = usable_fbx(plan)
    if not glb_ok and not fbx_ok:
        warn("%s: no source mesh in %s (missing %s.glb and %s.fbx); skipped" % (
            plan["id"], plan["source_dir"], plan["id"], plan["id"]))
        return "missing"

    candidates = []
    if glb_ok:
        candidates.append(("GLB", plan["glb"]))
    if fbx_ok:
        candidates.append(("FBX", plan["fbx"]))

    tools = unreal.AssetToolsHelpers.get_asset_tools()
    result = "failed"
    for label, source in candidates:
        try:
            task = import_task_for(plan, source)
            log("%s: importing %s from %s -> %s" % (plan["id"], label, source, plan["asset_path"]))
            tools.import_asset_tasks([task])
            if adopt_imported_mesh(plan):
                result = label
                log("%s: imported %s as %s" % (plan["id"], label, plan["asset_path"]))
                break
            warn("%s: %s import produced no asset at %s" % (plan["id"], label, plan["asset_path"]))
        except Exception as error:  # noqa: BLE001
            warn("%s: %s import failed: %s" % (plan["id"], label, error))

    if result == "failed":
        return result

    mesh = unreal.EditorAssetLibrary.load_asset(plan["asset_path"])
    if plan["category"] == "weapons":
        orient_weapon_mesh(plan, mesh)
    else:
        correct_mesh_transform(plan, mesh, result)
        fit_mesh_to_plan(plan, mesh)
    enforce_single_lod(plan, mesh)
    apply_nanite(plan, mesh)
    apply_collision(plan, mesh)
    ensure_material_instance(plan, mesh)
    check_scale(plan, mesh)
    save_static_mesh(mesh)
    return result


def write_log(dry_run):
    LOG_PATH.parent.mkdir(parents=True, exist_ok=True)
    stamp = datetime.datetime.now(datetime.timezone.utc).strftime("%Y-%m-%dT%H:%M:%SZ")
    mode = "DRY RUN" if dry_run else "IMPORT"
    lines = [
        "Asset import log",
        "mode: " + mode,
        "time: " + stamp,
        "manifest: " + str(MANIFEST_PATH),
        "source root: " + str(SOURCE_ROOT),
        "",
    ]
    lines.extend(LOG_LINES)
    LOG_PATH.write_text("\n".join(lines) + "\n", encoding="utf-8")


def plan_texture_entries(plan):
    """Return (package, suffix) pairs for textures named for this plan."""
    library = unreal.EditorAssetLibrary
    folder = plan["folder"] + "/Textures"
    prefix = "T_" + plan["asset_name"] + "_"
    entries = []
    if not library.does_directory_exist(folder):
        return entries
    for item in library.list_assets(folder, recursive=False, include_folder=False):
        data = library.find_asset_data(item)
        if asset_class_name(data) != "Texture2D":
            continue
        original = str(data.asset_name)
        if original.startswith(prefix):
            entries.append((str(data.package_name), original[len(prefix):]))
    return entries


def repair_texture_for_plan(plan):
    library = unreal.EditorAssetLibrary
    entries = plan_texture_entries(plan)
    if not entries:
        warn("%s: no texture found for repair" % plan["asset_name"])
        return False
    roles = [texture_role(suffix) for _package, suffix in entries]
    if len(entries) == 1 and roles[0] is None:
        roles[0] = "BaseColor"
    adopted = {}
    for (package, suffix), role in zip(entries, roles):
        if role is None:
            warn("%s: unknown texture role for %s; kept default settings" % (plan["asset_name"], package))
            continue
        destination = plan["folder"] + "/Textures/T_%s_%s" % (plan["asset_name"], role)
        if package != destination:
            if library.does_asset_exist(destination):
                warn("%s: texture %s already exists; kept %s" % (plan["asset_name"], destination, package))
                destination = package
            elif not library.rename_asset(package, destination):
                warn("%s: could not rename texture %s" % (plan["asset_name"], package))
                destination = package
            else:
                log("%s: renamed texture %s -> %s" % (plan["id"], package, destination))
        configure_texture(plan, destination, role)
        adopted[role] = destination
    plan["textures"] = adopted
    if "BaseColor" not in adopted:
        warn("%s: no BaseColor texture available to wire" % plan["asset_name"])
        return False
    mesh = library.load_asset(plan["asset_path"]) if imported_asset_exists(plan) else None
    if mesh is None:
        warn("%s: mesh missing for texture wiring" % plan["asset_name"])
        return False
    mi = ensure_material_instance(plan, mesh)
    save_static_mesh(mesh)
    return mi is not None


def verify_texture_for_plan(plan):
    library = unreal.EditorAssetLibrary
    expected_path = plan["folder"] + "/Textures/T_%s_BaseColor" % plan["asset_name"]
    texture = library.load_asset(expected_path) if library.does_asset_exist(expected_path) else None
    if texture is None:
        warn("%s: BaseColor texture missing at %s" % (plan["asset_name"], expected_path))
        return False
    ok = True
    srgb = bool(texture.get_editor_property("srgb"))
    compression = texture.get_editor_property("compression_settings")
    expected_compression = getattr(unreal.TextureCompressionSettings, "TC_DEFAULT", None)
    if not srgb:
        warn("%s: BaseColor texture sRGB is false" % plan["asset_name"])
        ok = False
    if expected_compression is not None and compression != expected_compression:
        warn("%s: BaseColor texture compression is %s, expected TC_DEFAULT" % (plan["asset_name"], compression))
        ok = False
    mi = library.load_asset(plan["material_path"]) if library.does_asset_exist(plan["material_path"]) else None
    if mi is None:
        warn("%s: material instance missing at %s" % (plan["asset_name"], plan["material_path"]))
        return False
    editing = unreal.MaterialEditingLibrary
    try:
        wired = editing.get_material_instance_texture_parameter_value(mi, "BaseColorMap")
        strength = float(editing.get_material_instance_scalar_parameter_value(mi, "BaseColorMapStrength"))
    except Exception as error:  # noqa: BLE001
        warn("%s: could not read material instance texture parameters: %s" % (plan["asset_name"], error))
        return False
    if wired is None or wired.get_path_name() != texture.get_path_name():
        warn("%s: MI BaseColorMap is %s, expected %s" % (plan["asset_name"], wired, expected_path))
        ok = False
    if abs(strength - 1.0) > 0.001:
        warn("%s: MI BaseColorMapStrength is %.3f, expected 1.0" % (plan["asset_name"], strength))
        ok = False
    mesh = library.load_asset(plan["asset_path"]) if imported_asset_exists(plan) else None
    if mesh is None:
        warn("%s: mesh missing for texture check" % plan["asset_name"])
        return False
    try:
        if mesh.get_material(0).get_path_name() != mi.get_path_name():
            warn("%s: mesh material slot 0 does not use %s" % (plan["asset_name"], plan["material_name"]))
            ok = False
    except Exception as error:  # noqa: BLE001
        warn("%s: mesh material check failed: %s" % (plan["asset_name"], error))
        ok = False
    log("%s: texture check srgb=%s compression=%s BaseColorMap=%s strength=%.2f" % (
        plan["asset_name"], srgb, compression, wired.get_name() if wired is not None else "None", strength))
    return ok


def verify_collision(plan, mesh):
    try:
        subsystem = static_mesh_subsystem()
        convex = subsystem.get_convex_collision_count(mesh)
        simple = subsystem.get_simple_collision_count(mesh)
    except Exception as error:  # noqa: BLE001
        warn("%s: collision check failed: %s" % (plan["asset_name"], error))
        return False
    rule = plan["collision"]
    sections_with_collision = 0
    trace_flag = None
    for lod_index in range(mesh.get_num_lods()):
        for section_index in range(mesh.get_num_sections(lod_index)):
            if subsystem.is_section_collision_enabled(mesh, lod_index, section_index):
                sections_with_collision += 1
    try:
        body = mesh.get_editor_property("body_setup")
        trace_flag = body.get_editor_property("collision_trace_flag") if body is not None else None
    except Exception as error:  # noqa: BLE001
        warn("%s: could not read collision trace flag: %s" % (plan["asset_name"], error))
    box_top = None
    visual_top = None
    if rule == "box":
        try:
            bounds = mesh.get_bounds()
            visual_top = bounds.origin.z + bounds.box_extent.z
            agg = body.get_editor_property("agg_geom") if body is not None else None
            boxes = agg.get_editor_property("box_elems") if agg is not None else []
            if boxes:
                box_top = max(
                    item.get_editor_property("center").z + item.get_editor_property("z") * 0.5
                    for item in boxes
                )
        except Exception as error:  # noqa: BLE001
            warn("%s: could not read box collision top: %s" % (plan["asset_name"], error))
    detail = ""
    if box_top is not None and visual_top is not None:
        detail = " box_top=%.2f visual_top=%.2f" % (box_top, visual_top)
    log("%s: collision check rule=%s convex=%d simple=%d section_collision=%d trace=%s%s" % (
        plan["asset_name"], rule, convex, simple, sections_with_collision, trace_flag, detail))
    if rule == "box":
        if simple < 1:
            warn("%s: collision check failed: expected box, simple=%d" % (plan["asset_name"], simple))
            return False
        simple_as_complex = getattr(unreal.CollisionTraceFlag, "CTF_USE_SIMPLE_AS_COMPLEX", None)
        if simple_as_complex is None or trace_flag != simple_as_complex:
            warn("%s: collision check failed: expected simple hull for all traces, trace=%s" % (
                plan["asset_name"], trace_flag))
            return False
        if box_top is None or visual_top is None or abs(box_top - visual_top) > 1.0:
            warn("%s: collision check failed: box top %s does not match visual top %s" % (
                plan["asset_name"], box_top, visual_top))
            return False
    if rule == "convex" and convex < 1:
        warn("%s: collision check failed: expected convex, convex=%d" % (plan["asset_name"], convex))
        return False
    if rule == "none":
        if simple > 0 or convex > 0:
            warn("%s: collision check failed: expected none, simple=%d convex=%d" % (
                plan["asset_name"], simple, convex))
            return False
        simple_as_complex = getattr(unreal.CollisionTraceFlag, "CTF_USE_SIMPLE_AS_COMPLEX", None)
        if sections_with_collision > 0:
            warn("%s: collision check failed: expected no section collision, section_collision=%d" % (
                plan["asset_name"], sections_with_collision))
            return False
        if simple_as_complex is None or trace_flag != simple_as_complex:
            warn("%s: collision check failed: expected complex collision off, trace=%s" % (
                plan["asset_name"], trace_flag))
            return False
    return True


def main():
    dry_run = command_line_has_dry_run()
    collision_only = command_line_has_flag("--collision-only")
    verify_only = command_line_has_flag("--verify-collision")
    fix_textures_only = command_line_has_flag("--fix-textures")
    verify_textures_only = command_line_has_flag("--verify-textures")
    fix_scale_only = command_line_has_flag("--fix-scale")
    verify_scale_only = command_line_has_flag("--verify-scale")
    replace_existing = command_line_has_flag("--replace")
    only_ids = [item.strip() for item in command_line_option("--only").split(",") if item.strip()]
    category_filter = command_line_option("--category").strip()
    log("mode: " + ("DRY RUN" if dry_run else "IMPORT"))
    try:
        manifest_assets = load_manifest()
        plans = ordered_plans([asset_plan_for(asset) for asset in manifest_assets])
        if category_filter:
            plans = [plan for plan in plans if plan["category"] == category_filter]
        if only_ids:
            plans = [plan for plan in plans if plan["id"] in only_ids]
        if not plans:
            raise ValueError("no assets match the selected filter")
    except Exception as error:  # noqa: BLE001
        message = "manifest or planning error: %s" % error
        LOG_LINES.append("[SR-Import] ERROR: " + message)
        unreal.log_error("[SR-Import] ERROR: " + message)
        log("result: FAILED")
        write_log(dry_run)
        return 1

    replace_backup_entries = []
    replace_cleaned = False
    if not dry_run:
        recovery_errors = []
        recover_interrupted_replace(recovery_errors)
        if recovery_errors:
            for message in recovery_errors:
                error_line = "[SR-Import] ERROR: " + message
                LOG_LINES.append(error_line)
                unreal.log_error(error_line)
            log("replace recovery failed; old files kept in %s" % REPLACE_BACKUP_ROOT)
            log("result: FAIL")
            log("cleanup errors: %d" % len(recovery_errors))
            write_log(dry_run)
            log("import log written to " + str(LOG_PATH))
            return 1

    if replace_existing and not dry_run and not (collision_only or verify_only or fix_textures_only
                                                or verify_textures_only or fix_scale_only or verify_scale_only):
        library = unreal.EditorAssetLibrary
        cleanup_errors = []
        referencer_switch = keep_modern_reference_check()
        if referencer_switch != 0:
            cleanup_errors.append("replace: editor keeps old packages loaded (%s=%d)" % (
                REFERENCER_SWITCH, referencer_switch))
        preflight_replace_cleanup(plans, cleanup_errors)
        preflight_failed = bool(cleanup_errors)
        backup_entries = []
        if not preflight_failed:
            backup_entries = backup_replace_cleanup(plans, cleanup_errors)
            preflight_failed = bool(cleanup_errors)
        registry_packages = []
        if not preflight_failed:
            try:
                for plan in plans:
                    nested = plan["folder"] + "/" + plan["id"]
                    if strict_delete_directory(nested, cleanup_errors, plan["id"]):
                        log("%s: removed old import folder %s" % (plan["id"], nested))
                    # Packages loaded at startup (station kit, props) need the modern
                    # referencer check to unload. For a package that is not loaded the
                    # legacy check is correct: it clears the registry entry as well.
                    plan_loaded = any(loaded for _path, loaded in cleanup_file_targets(plan))
                    set_referencer_switch(not plan_loaded)
                    # Delete the mesh first: loading it can pull its material instance
                    # and re-register an old texture that was already deleted.
                    registry_packages.append(plan["asset_path"])
                    if library.does_asset_exist(plan["asset_path"]) or asset_disk_files(plan["asset_path"]):
                        if strict_delete_asset(plan["asset_path"], cleanup_errors, plan["id"], defer_registry=True):
                            log("%s: removed old mesh %s" % (plan["id"], plan["asset_path"]))
                    old_textures = texture_variant_packages(plan)
                    registry_packages.extend(old_textures)
                    for old_texture in old_textures:
                        if strict_delete_asset(old_texture, cleanup_errors, plan["id"], defer_registry=True):
                            log("%s: removed old texture %s" % (plan["id"], old_texture))
                # Rescan only after every old file is gone. An earlier scan can open the
                # remaining package files and make their later deletion fail with WinError 32.
                ensure_unregistered(sorted(set(registry_packages)), cleanup_errors, "replace")
            except Exception as error:  # noqa: BLE001
                cleanup_errors.append("replace: cleanup stopped with an error: %s" % error)
            finally:
                set_referencer_switch(False)
        rollback_errors = []
        if cleanup_errors and not preflight_failed:
            rollback_replace_cleanup(backup_entries, plans, rollback_errors)
        if cleanup_errors:
            for message in cleanup_errors + rollback_errors:
                error_line = "[SR-Import] ERROR: " + message
                LOG_LINES.append(error_line)
                unreal.log_error(error_line)
            if preflight_failed:
                discard_replace_backup("replace")
                log("replace preflight failed: no old asset was deleted")
            elif rollback_errors:
                log("replace cleanup failed and the rollback has errors; old files kept in %s" % REPLACE_BACKUP_ROOT)
            else:
                discard_replace_backup("replace")
                log("replace cleanup failed: all old files were put back; no asset is deleted")
            log("result: FAIL")
            log("cleanup errors: %d" % len(cleanup_errors + rollback_errors))
            write_log(dry_run)
            log("import log written to " + str(LOG_PATH))
            return 1
        replace_backup_entries = backup_entries
        replace_cleaned = True

    if verify_only:
        checked = 0
        failed = []
        for plan in plans:
            if not imported_asset_exists(plan):
                failed.append(plan["id"])
                continue
            mesh = unreal.EditorAssetLibrary.load_asset(plan["asset_path"])
            if mesh is None:
                failed.append(plan["id"])
                continue
            checked += 1
            if not verify_collision(plan, mesh):
                failed.append(plan["id"])
        log("result: %s" % ("PASS" if not failed else "FAIL"))
        log("collision check: %d assets, failed: %d%s" % (
            checked, len(failed), (" (" + ", ".join(failed) + ")") if failed else ""))
        write_log(dry_run)
        log("import log written to " + str(LOG_PATH))
        return 0 if not failed else 1

    if fix_textures_only:
        repaired = 0
        failed = []
        for plan in plans:
            if not imported_asset_exists(plan):
                failed.append(plan["id"])
                continue
            if repair_texture_for_plan(plan):
                repaired += 1
            else:
                failed.append(plan["id"])
        log("result: %s" % ("PASS" if not failed else "FAIL"))
        log("texture repair: %d assets, failed: %d%s" % (
            repaired, len(failed), (" (" + ", ".join(failed) + ")") if failed else ""))
        write_log(dry_run)
        log("import log written to " + str(LOG_PATH))
        return 0 if not failed else 1

    if verify_textures_only:
        checked = 0
        failed = []
        for plan in plans:
            if not imported_asset_exists(plan):
                failed.append(plan["id"])
                continue
            checked += 1
            if not verify_texture_for_plan(plan):
                failed.append(plan["id"])
        log("result: %s" % ("PASS" if not failed else "FAIL"))
        log("texture check: %d assets, failed: %d%s" % (
            checked, len(failed), (" (" + ", ".join(failed) + ")") if failed else ""))
        write_log(dry_run)
        log("import log written to " + str(LOG_PATH))
        return 0 if not failed else 1

    if verify_scale_only:
        checked = 0
        failed = []
        for plan in plans:
            if not imported_asset_exists(plan):
                failed.append(plan["id"])
                continue
            mesh = unreal.EditorAssetLibrary.load_asset(plan["asset_path"])
            checked += 1
            if not verify_scale_for_plan(plan, mesh):
                failed.append(plan["id"])
        log("result: %s" % ("PASS" if not failed else "FAIL"))
        log("size check: %d assets, failed: %d%s" % (
            checked, len(failed), (" (" + ", ".join(failed) + ")") if failed else ""))
        write_log(dry_run)
        log("import log written to " + str(LOG_PATH))
        return 0 if not failed else 1

    if fix_scale_only:
        changed = 0
        unchanged = 0
        failed = []
        weapons_checked = 0
        weapons_moved = []
        for plan in plans:
            if not imported_asset_exists(plan):
                failed.append(plan["id"])
                continue
            mesh = unreal.EditorAssetLibrary.load_asset(plan["asset_path"])
            if mesh is None:
                failed.append(plan["id"])
                continue
            is_weapon = plan["category"] == "weapons"
            weapon_before = bounds_snapshot(mesh) if is_weapon else None
            if is_weapon:
                weapons_checked += 1
            if not fit_mesh_to_plan(plan, mesh, save=False):
                unchanged += 1
            else:
                apply_nanite(plan, mesh)
                apply_collision(plan, mesh)
                skip_save = False
                if weapon_before is not None:
                    weapon_after = bounds_snapshot(mesh)
                    if bounds_changed(weapon_before, weapon_after):
                        if bounds_centered(weapon_before):
                            warn("%s: --fix-scale changed centered weapon bounds "
                                 "(origin %.2f %.2f %.2f -> %.2f %.2f %.2f, "
                                 "size %.2f %.2f %.2f -> %.2f %.2f %.2f)" % (
                                     plan["asset_name"],
                                     *weapon_before[:3], *weapon_after[:3],
                                     *weapon_before[3:], *weapon_after[3:]))
                            weapons_moved.append(plan["id"])
                            if plan["id"] not in failed:
                                failed.append(plan["id"])
                            log("%s: mesh not saved" % plan["asset_name"])
                            skip_save = True
                        else:
                            log("%s: recentered off-center weapon "
                                "(origin %.2f %.2f %.2f -> %.2f %.2f %.2f, "
                                "size %.2f %.2f %.2f -> %.2f %.2f %.2f)" % (
                                    plan["asset_name"],
                                    *weapon_before[:3], *weapon_after[:3],
                                    *weapon_before[3:], *weapon_after[3:]))
                if skip_save:
                    continue
                save_static_mesh(mesh)
                changed += 1
            if not verify_scale_for_plan(plan, mesh):
                if plan["id"] not in failed:
                    failed.append(plan["id"])
        log("result: %s" % ("PASS" if not failed else "FAIL"))
        log("size fit: %d changed, %d unchanged, failed: %d%s" % (
            changed, unchanged, len(failed), (" (" + ", ".join(failed) + ")") if failed else ""))
        log("weapon bounds check: %d checked, %d moved, failed: %d%s" % (
            weapons_checked, len(weapons_moved), len(weapons_moved),
            (" (" + ", ".join(weapons_moved) + ")") if weapons_moved else ""))
        write_log(dry_run)
        log("import log written to " + str(LOG_PATH))
        return 0 if not failed else 1

    if collision_only:
        repaired = 0
        failed = []
        for plan in plans:
            if not imported_asset_exists(plan):
                failed.append(plan["id"])
                continue
            mesh = unreal.EditorAssetLibrary.load_asset(plan["asset_path"])
            changed = apply_collision(plan, mesh)
            # An old collision pass could leave stored bounds larger than the LOD0
            # geometry, so a collision repair rebuilds the bounds when they differ.
            stored_before = bounds_snapshot(mesh)
            bounds_ok = refresh_mesh_bounds(plan, mesh)
            if bounds_changed(stored_before, bounds_snapshot(mesh)):
                changed = True
            if changed:
                save_static_mesh(mesh)
            if not bounds_ok:
                if plan["id"] not in failed:
                    failed.append(plan["id"])
                continue
            repaired += 1
            log("%s: collision repair %s (%s)" % (
                plan["id"], "applied" if changed else "already in place", plan["collision"]))
        summary = [
            "result: %s" % ("PASS" if not failed else "FAIL"),
            "collision repair: %d assets, failed: %d%s" % (
                repaired, len(failed), (" (" + ", ".join(failed) + ")") if failed else ""),
        ]
        for line in summary:
            log(line)
        write_log(dry_run)
        log("import log written to " + str(LOG_PATH))
        return 0 if not failed else 1

    counts = {"glb": 0, "fbx": 0, "png": 0, "missing": 0, "imported_glb": 0, "imported_fbx": 0, "failed": 0}
    outcomes = {}
    import_error = None
    try:
        for plan in plans:
            glb_ok = existing_file(plan["glb"])
            fbx_ok = usable_fbx(plan)
            png_ok = existing_file(plan["thumbnail"])
            counts["glb"] += int(glb_ok)
            counts["fbx"] += int(fbx_ok)
            counts["png"] += int(png_ok)

            source = "GLB" if glb_ok else ("FBX fallback" if fbx_ok else "MISSING")
            if dry_run:
                if not glb_ok and not fbx_ok:
                    counts["missing"] += 1
                log("DRY-RUN %s [%s]: source=%s glb=%s fbx=%s png=%s -> %s (collision=%s, nanite=%s)" % (
                    plan["id"], plan["category"], source,
                    "yes" if glb_ok else "no", "yes" if fbx_ok else "no", "yes" if png_ok else "no",
                    plan["asset_path"], plan["collision"], "yes" if plan["nanite"] else "no"))
                continue

            outcome = import_one(plan)
            outcomes[plan["id"]] = outcome
            if outcome == "missing":
                counts["missing"] += 1
            elif outcome == "GLB":
                counts["imported_glb"] += 1
            elif outcome == "FBX":
                counts["imported_fbx"] += 1
            else:
                counts["failed"] += 1
    except Exception as error:  # noqa: BLE001
        import_error = error
    if import_error is not None:
        error_line = "[SR-Import] ERROR: import stopped with an error: %s" % import_error
        LOG_LINES.append(error_line)
        unreal.log_error(error_line)
        for plan in plans:
            if plan["id"] not in outcomes:
                outcomes[plan["id"]] = "failed"
                counts["failed"] += 1

    if dry_run:
        summary = [
            "result: DRY RUN complete; no assets changed",
            "assets: %d, glb present: %d, fbx present: %d, png present: %d, missing meshes: %d" % (
                len(plans), counts["glb"], counts["fbx"], counts["png"], counts["missing"]),
        ]
        for line in summary:
            log(line)
        write_log(dry_run)
        log("dry-run log written to " + str(LOG_PATH))
        return 0

    if replace_cleaned:
        failed_plans = [plan for plan in plans if outcomes.get(plan["id"]) not in ("GLB", "FBX")]
        if failed_plans:
            restore_errors = []
            restore_failed_replace(failed_plans, replace_backup_entries, restore_errors)
            for message in restore_errors:
                error_line = "[SR-Import] ERROR: " + message
                LOG_LINES.append(error_line)
                unreal.log_error(error_line)
            if restore_errors:
                log("replace import failed: old files for %d asset(s) kept in %s" % (
                    len(failed_plans), REPLACE_BACKUP_ROOT))
            else:
                discard_replace_backup("replace")
                log("replace import failed: old files put back for %d asset(s); every asset stays complete" % len(failed_plans))
        else:
            discard_replace_backup("replace")

    summary = [
        "result: %s" % ("PASS" if counts["failed"] == 0 else "FAIL"),
        "assets: %d, imported glb: %d, imported fbx: %d, missing: %d, failed: %d" % (
            len(plans), counts["imported_glb"], counts["imported_fbx"], counts["missing"], counts["failed"]),
    ]
    for line in summary:
        log(line)
    write_log(dry_run)
    log("import log written to " + str(LOG_PATH))
    return 0 if counts["failed"] == 0 else 1


if __name__ == "__main__":
    sys.exit(main())
