"""Reimport only the shared enemy animation clips onto the saved enemy skeleton."""
import json
import sys
from pathlib import Path

import unreal

sys.path.insert(0, str(Path(__file__).resolve().parent))
import import_enemy_assets as E  # noqa: E402


def main():
    library = unreal.EditorAssetLibrary
    state = json.loads(E.ANIM_STATE.read_text(encoding="utf-8"))
    action_keys = [a["key"] for a in state.get("actions", [])]
    if not action_keys:
        E.warn("no action keys in %s" % E.ANIM_STATE)
        return 1
    skeleton = library.load_asset(E.SHARED_SKELETON_PATH)
    if skeleton is None or not isinstance(skeleton, unreal.Skeleton):
        E.warn("shared enemy skeleton missing: %s" % E.SHARED_SKELETON_PATH)
        return 1
    if library.does_directory_exist(E.ANIM_FOLDER):
        for package, _name, _cls in E.list_assets(E.ANIM_FOLDER):
            library.delete_asset(package)
        library.delete_directory(E.ANIM_FOLDER)
    library.make_directory(E.ANIM_FOLDER)
    if not E.import_animation_clips(skeleton, action_keys):
        return 1
    E.log("reimported %d enemy animation clips on %s" % (
        len(action_keys), E.SHARED_SKELETON_PATH))
    return 0


if __name__ == "__main__":
    result = 1
    try:
        result = main()
    except Exception as error:  # noqa: BLE001
        E.warn("enemy animation reimport failed: %s" % error)
        result = 1
    E.REPORT_PATH.parent.mkdir(parents=True, exist_ok=True)
    E.REPORT_PATH.write_text("\n".join(E.LINES) + "\n", encoding="utf-8")
    unreal.log("[SR-EnemyImport] report written to " + str(E.REPORT_PATH))
    raise SystemExit(result)
