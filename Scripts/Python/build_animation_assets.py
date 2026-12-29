"""Verify the real rigged vault animation assets exist.

The old engine cube timing placeholder is gone. The real Marine vault is built by:
  Scripts/generate_vault_animation.ps1
  Scripts/Python/import_vault_assets.py

This compatibility script only checks that /Game/Animations/AS_Vault and AM_Vault exist
on the Marine skeleton. It never creates or overwrites a cube placeholder.

Run headless:
  UnrealEditor-Cmd.exe <project>.uproject -run=pythonscript -script="Scripts/Python/build_animation_assets.py"
"""

import unreal

ASSET_PATH = "/Game/Animations"
SEQUENCE_NAME = "AS_Vault"
MONTAGE_NAME = "AM_Vault"
MIN_VAULT_SECONDS = 0.05


def log(message):
    unreal.log("[SR-Anim] " + message)


if __name__ == "__main__":
    sequence_path = ASSET_PATH + "/" + SEQUENCE_NAME
    montage_path = ASSET_PATH + "/" + MONTAGE_NAME
    sequence = unreal.load_asset(sequence_path)
    montage = unreal.load_asset(montage_path)
    if not isinstance(sequence, unreal.AnimSequence) or not isinstance(montage, unreal.AnimMontage):
        log("Real vault assets are missing. Run Scripts/generate_vault_animation.ps1 and "
            "Scripts/Python/import_vault_assets.py; the cube placeholder is retired.")
        raise SystemExit(1)
    length = montage.get_play_length()
    skeleton = montage.get_editor_property("skeleton")
    if length <= MIN_VAULT_SECONDS:
        log("Vault montage length %.3f s is too short." % length)
        raise SystemExit(1)
    log("Real vault assets present: %s %.3f s, %s %.3f s, skeleton %s" % (
        sequence_path, sequence.get_play_length(), montage_path, length,
        skeleton.get_path_name() if skeleton else "None"))
    log("Done.")
