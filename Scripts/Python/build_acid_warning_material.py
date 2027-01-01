"""Build the /Game/Materials/M_SR_AcidWarning ground marker material.

The Acid Pool marker is a flat cylinder on the floor. This unlit translucent
material keeps the marker green in bright room light and lets the floor stay
visible through it. The Color vector parameter supplies the RGB tint, and its
alpha channel supplies opacity (0.75).

Run headless:
  UnrealEditor-Cmd.exe <project>.uproject -run=pythonscript -script="Scripts/Python/build_acid_warning_material.py"
"""

import unreal

MATERIAL_DIR = "/Game/Materials"
MATERIAL_NAME = "M_SR_AcidWarning"
MATERIAL_PATH = MATERIAL_DIR + "/" + MATERIAL_NAME


def main():
    library = unreal.EditorAssetLibrary
    if library.does_asset_exist(MATERIAL_PATH):
        library.delete_asset(MATERIAL_PATH)
    mat = unreal.AssetToolsHelpers.get_asset_tools().create_asset(
        MATERIAL_NAME, MATERIAL_DIR, unreal.Material, unreal.MaterialFactoryNew())
    if mat is None:
        raise RuntimeError("could not create material " + MATERIAL_PATH)

    mat.set_editor_property("blend_mode", unreal.BlendMode.BLEND_TRANSLUCENT)
    mat.set_editor_property("shading_model", unreal.MaterialShadingModel.MSM_UNLIT)
    mat.set_editor_property("used_with_static_mesh", True)

    mel = unreal.MaterialEditingLibrary
    color = mel.create_material_expression(mat, unreal.MaterialExpressionVectorParameter, -300, -40)
    color.set_editor_property("parameter_name", "Color")
    color.set_editor_property("default_value", unreal.LinearColor(0.02, 0.50, 0.02, 0.75))

    mel.connect_material_property(color, "", unreal.MaterialProperty.MP_EMISSIVE_COLOR)
    mel.connect_material_property(color, "A", unreal.MaterialProperty.MP_OPACITY)
    mel.recompile_material(mat)
    library.save_loaded_asset(mat)
    unreal.log("[SR-AcidWarning] material ready: " + MATERIAL_PATH)


if __name__ == "__main__":
    main()
