"""Build the /Game/Materials/M_SR_AcidWarning ground marker material.

The Acid Pool warning marker is a flat cylinder on the floor. This unlit translucent
material keeps a clear green color in bright room light and lets the floor and actors
stay visible through the marker. The Color parameter carries the RGB tint.

Run headless:
  UnrealEditor-Cmd.exe <project>.uproject -run=pythonscript -script="Scripts/Python/build_acid_warning_material.py"
"""

import unreal

MATERIAL_DIR = "/Game/Materials"
MATERIAL_NAME = "M_SR_AcidWarning"
MATERIAL_PATH = MATERIAL_DIR + "/" + MATERIAL_NAME


def log(message):
    unreal.log("[SR-AcidWarning] " + message)


def main():
    library = unreal.EditorAssetLibrary
    tools = unreal.AssetToolsHelpers.get_asset_tools()
    if library.does_asset_exist(MATERIAL_PATH):
        library.delete_asset(MATERIAL_PATH)
    mat = tools.create_asset(MATERIAL_NAME, MATERIAL_DIR, unreal.Material, unreal.MaterialFactoryNew())
    if mat is None:
        raise RuntimeError("could not create material " + MATERIAL_PATH)

    mat.set_editor_property("blend_mode", unreal.BlendMode.BLEND_TRANSLUCENT)
    mat.set_editor_property("shading_model", unreal.MaterialShadingModel.MSM_UNLIT)
    mat.set_editor_property("used_with_static_mesh", True)

    mel = unreal.MaterialEditingLibrary
    color = mel.create_material_expression(mat, unreal.MaterialExpressionVectorParameter, -400, 0)
    color.set_editor_property("parameter_name", "Color")
    color.set_editor_property("default_value", unreal.LinearColor(0.06, 0.75, 0.08, 1.0))

    rgb = mel.create_material_expression(mat, unreal.MaterialExpressionComponentMask, -150, -60)
    rgb.set_editor_property("r", True)
    rgb.set_editor_property("g", True)
    rgb.set_editor_property("b", True)
    rgb.set_editor_property("a", False)
    if not mel.connect_material_expressions(color, "", rgb, ""):
        raise RuntimeError("could not connect color RGB")

    alpha = mel.create_material_expression(mat, unreal.MaterialExpressionConstant, -150, 80)
    alpha.set_editor_property("r", 0.75)

    mel.connect_material_property(rgb, "", unreal.MaterialProperty.MP_EMISSIVE_COLOR)
    mel.connect_material_property(alpha, "", unreal.MaterialProperty.MP_OPACITY)

    mel.recompile_material(mat)
    library.save_loaded_asset(mat)
    log("material ready: " + MATERIAL_PATH)


if __name__ == "__main__":
    main()
