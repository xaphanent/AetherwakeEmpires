"""Create and verify the default Utility Intelligence profile and Decision Making Preview assets.

Run headless:
  UnrealEditor-Cmd.exe <project>.uproject -run=pythonscript -script="Scripts/Python/build_utility_assets.py"

Open /Game/AI/UT_DecisionPreview in the editor and edit Preview Context or Preview Targets.
The Details panel shows the selected decision and every ranked score without entering Play Mode.
"""

from pathlib import Path

import unreal

AI_DIR = "/Game/AI"
PROFILE_NAME = "UT_DefaultProfile"
PREVIEW_NAME = "UT_DecisionPreview"
PROJECT_ROOT = Path(__file__).resolve().parents[2]
REPORT_PATH = PROJECT_ROOT / "Saved" / "UtilityAssetsReport.txt"


def create_or_load(name, asset_class):
    path = AI_DIR + "/" + name
    if unreal.EditorAssetLibrary.does_asset_exist(path):
        return unreal.EditorAssetLibrary.load_asset(path)
    tools = unreal.AssetToolsHelpers.get_asset_tools()
    factory = unreal.DataAssetFactory()
    factory.set_editor_property("DataAssetClass", asset_class)
    asset = tools.create_asset(name, AI_DIR, asset_class, factory)
    if asset is None:
        raise RuntimeError("could not create " + path)
    return asset


def main():
    if getattr(unreal, "SRUtilityProfile", None) is None or getattr(unreal, "SRUtilityPreviewAsset", None) is None:
        raise RuntimeError("Utility Intelligence classes are not available. Build the editor module first.")

    profile = create_or_load(PROFILE_NAME, unreal.SRUtilityProfile)
    preview = create_or_load(PREVIEW_NAME, unreal.SRUtilityPreviewAsset)
    # Sync the saved decisions with the C++ defaults so tuning changes reach the asset.
    default_profile = unreal.get_default_object(unreal.SRUtilityProfile)
    if default_profile is not None:
        profile.set_editor_property("Decisions", default_profile.get_editor_property("Decisions"))
    preview.set_editor_property("Profile", profile)
    if hasattr(preview, "refresh_preview"):
        preview.refresh_preview()

    unreal.EditorAssetLibrary.save_loaded_asset(profile)
    unreal.EditorAssetLibrary.save_loaded_asset(preview)

    decisions = profile.get_editor_property("Decisions")
    targets = preview.get_editor_property("PreviewTargets")
    result = preview.get_editor_property("PreviewResult")
    rows = result.get_editor_property("Rows")
    lines = [
        "Utility Intelligence assets",
        "profile: %s/%s" % (AI_DIR, PROFILE_NAME),
        "profile decisions: %d" % len(decisions),
        "preview: %s/%s" % (AI_DIR, PREVIEW_NAME),
        "preview targets: %d" % len(targets),
        "preview summary: %s" % result.get_editor_property("Summary"),
        "preview rows: %d" % len(rows),
        "preview refresh callable: %s" % hasattr(preview, "refresh_preview"),
        "",
    ]
    REPORT_PATH.parent.mkdir(parents=True, exist_ok=True)
    REPORT_PATH.write_text("\n".join(lines), encoding="utf-8")
    unreal.log_warning("[SR-UtilityIntelligence] wrote " + str(REPORT_PATH))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
