"""Build the shared /Game/Materials/M_BulletImpact material for pooled bullet marks.

The mark mesh is a flat engine Plane. This lit translucent material fills the
plane with an irregular bullet crater, a broken chipped-paint ring and a soft
scorch halo. It uses the same lighting as the hit surface, so the mark stays dark
in dim light instead of glowing. Alpha fades to zero at the edge so the square
plane never shows and the hit surface stays visible through the scorch.

Run headless:
  UnrealEditor-Cmd.exe <project>.uproject -run=pythonscript -script="Scripts/Python/build_bullet_impact_material.py"
"""

import unreal

MATERIAL_DIR = "/Game/Materials"
MATERIAL_NAME = "M_BulletImpact"
MATERIAL_PATH = MATERIAL_DIR + "/" + MATERIAL_NAME
PATTERN_SCALE = 0.48

# UV space is 0..1 on the engine Plane. p is centered at 0. The pattern fills the
# plane: the crater sits near r=0.06, the paint-chip ring ends near r=0.22, and the
# scorch halo fades out before the plane edge.
PATTERN = f"""
float2 p = (UV * 2.0 - 1.0) * {PATTERN_SCALE};
float r = length(p);
float a = atan2(p.y, p.x);
float grain = frac(sin(dot(p, float2(12.9898, 78.233))) * 43758.5453);
float cloudA = 0.5 + 0.5 * sin(p.x * 17.3 + p.y * 9.7 + sin(p.x * 7.1 - p.y * 11.3) * 1.7);
float cloudB = 0.5 + 0.5 * sin(p.x * -8.3 + p.y * 21.1 + 0.6 * sin(p.y * 13.7 + p.x * 5.9));
float wob = 1.0 + 0.09 * sin(a * 3.0 + 0.7) + 0.05 * sin(a * 5.0 - 1.1) + 0.025 * sin(a * 9.0 + 2.0);
float rr = r / wob;
float holeR = 0.058 + 0.006 * sin(a * 3.0 + 0.4) + 0.004 * sin(a * 5.0 - 1.2) + 0.006 * (grain - 0.5);
float hole = 1.0 - smoothstep(holeR - 0.010, holeR + 0.012, rr);
float chipBand = smoothstep(holeR - 0.002, holeR + 0.015, rr) * (1.0 - smoothstep(0.12, 0.225, rr));
float chipField = cloudA * 0.54 + cloudB * 0.46 + 0.16 * sin(a * 2.0 + 0.8) + 0.12 * sin(a * 3.0 - 0.6);
float chip = chipBand * smoothstep(0.52, 0.78, chipField);
float haloR = 0.34 + 0.045 * sin(a * 2.0 + 0.6) + 0.025 * sin(a * 5.0 - 0.4);
float haloShape = (1.0 - smoothstep(0.04, haloR, rr)) * lerp(0.42, 0.95, cloudA) * (0.75 + 0.25 * grain);
float halo = haloShape * 0.36;
float lightSide = 0.5 + 0.5 * sin(a + 2.4);
float3 holeCol = float3(0.008, 0.007, 0.006);
float3 sootCol = lerp(float3(0.095, 0.080, 0.065), float3(0.030, 0.025, 0.021), smoothstep(0.09, 0.36, rr))
    * (0.78 + 0.32 * cloudA + 0.20 * (grain - 0.5));
float3 chipCol = lerp(float3(0.16, 0.15, 0.13), float3(0.32, 0.30, 0.27), cloudA)
    * (0.75 + 0.32 * lightSide) * (0.90 + 0.20 * grain);
float3 col = lerp(sootCol, chipCol, saturate(chip));
col = lerp(col, holeCol, hole);
return float4(col, saturate(max(max(hole, chip * 0.68), halo)));
"""


def log(message):
    unreal.log("[SR-BulletImpact] " + message)


def main():
    library = unreal.EditorAssetLibrary
    tools = unreal.AssetToolsHelpers.get_asset_tools()
    if library.does_asset_exist(MATERIAL_PATH):
        library.delete_asset(MATERIAL_PATH)
    mat = tools.create_asset(MATERIAL_NAME, MATERIAL_DIR, unreal.Material, unreal.MaterialFactoryNew())
    if mat is None:
        raise RuntimeError("could not create material " + MATERIAL_PATH)

    mat.set_editor_property("blend_mode", unreal.BlendMode.BLEND_TRANSLUCENT)
    mat.set_editor_property("shading_model", unreal.MaterialShadingModel.MSM_DEFAULT_LIT)
    mat.set_editor_property("used_with_static_mesh", True)
    mat.set_editor_property("used_with_instanced_static_meshes", True)

    mel = unreal.MaterialEditingLibrary
    uv = mel.create_material_expression(mat, unreal.MaterialExpressionTextureCoordinate, -900, 0)
    uv.set_editor_property("coordinate_index", 0)

    pattern = mel.create_material_expression(mat, unreal.MaterialExpressionCustom, -600, 0)
    pattern.set_editor_property("code", PATTERN)
    pattern.set_editor_property("output_type", unreal.CustomMaterialOutputType.CMOT_FLOAT4)
    pattern.set_editor_property("description", "BulletImpactPattern")
    custom_input = unreal.CustomInput()
    custom_input.set_editor_property("input_name", "UV")
    pattern.set_editor_property("inputs", [custom_input])
    if not mel.connect_material_expressions(uv, "", pattern, "UV"):
        raise RuntimeError("could not connect UV to the bullet impact pattern")

    def component_mask(x, y, r, g, b, a):
        mask = mel.create_material_expression(mat, unreal.MaterialExpressionComponentMask, x, y)
        mask.set_editor_property("r", r)
        mask.set_editor_property("g", g)
        mask.set_editor_property("b", b)
        mask.set_editor_property("a", a)
        if not mel.connect_material_expressions(pattern, "", mask, ""):
            raise RuntimeError("could not connect the bullet impact pattern")
        return mask

    color = component_mask(-300, -80, True, True, True, False)
    opacity = component_mask(-300, 90, False, False, False, True)
    mel.connect_material_property(color, "", unreal.MaterialProperty.MP_BASE_COLOR)
    mel.connect_material_property(opacity, "", unreal.MaterialProperty.MP_OPACITY)

    mel.recompile_material(mat)
    library.save_loaded_asset(mat)
    log("material ready: " + MATERIAL_PATH)


if __name__ == "__main__":
    main()
