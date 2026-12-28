"""Build the shared /Game/Materials/M_BulletImpact material for pooled bullet marks.

The mark mesh is a flat engine Plane. This unlit translucent material draws a
small dark bullet hole, a broken pale chipped rim, a light soot smudge and a few
short hairline cracks. Alpha fades out at the smudge edge so the square plane
never shows and the soot lets the hit surface show through.

Run headless:
  UnrealEditor-Cmd.exe <project>.uproject -run=pythonscript -script="Scripts/Python/build_bullet_impact_material.py"
"""

import unreal

MATERIAL_DIR = "/Game/Materials"
MATERIAL_NAME = "M_BulletImpact"
MATERIAL_PATH = MATERIAL_DIR + "/" + MATERIAL_NAME

# UV space is 0..1 on the engine Plane. p is centered at 0. The hole is near r=0.13, the
# chipped rim ends near r=0.34, and the soft soot smudge fades out near r=0.6.
PATTERN_OPACITY = """
float2 p = UV * 2.0 - 1.0;
float r = length(p);
float a = atan2(p.y, p.x);
float wob = 0.045 * sin(a * 3.0 + 0.6) + 0.028 * sin(a * 6.0 + 1.9) + 0.018 * sin(a * 11.0 + 0.4);
float rr = r / (1.0 + wob);
float holeR = 0.125 + 0.022 * sin(a * 4.0 + 0.7) + 0.012 * sin(a * 7.0 + 2.1);
float hole = 1.0 - smoothstep(holeR - 0.02, holeR + 0.02, rr);
float rimBand = smoothstep(holeR, holeR + 0.035, rr) * (1.0 - smoothstep(0.24, 0.34, rr));
float rimBreak = smoothstep(0.24, 0.62, 0.5 + 0.5 * sin(a * 4.0 + 1.1 * sin(a * 3.0 + 0.4)) + 0.35 * sin(a * 11.0 - rr * 18.0));
float rim = rimBand * rimBreak;
float sootR = 0.60 + 0.055 * sin(a * 2.0 + 0.8) + 0.03 * sin(a * 5.0 + 1.7) + 0.018 * sin(a * 9.0 + 0.3);
float cloud = 0.5 + 0.5 * sin(a * 4.0 + 1.3 * sin(a * 2.0) + rr * 10.0);
float soot = (1.0 - smoothstep(0.14, sootR, rr)) * lerp(0.55, 1.0, cloud);
float crack = pow(abs(sin(a * 5.0 + 0.55 * sin(a * 3.0) + 0.35 * (rr - 0.15))), 46.0);
float crackMask = crack * smoothstep(holeR, holeR + 0.04, rr) * (1.0 - smoothstep(0.22, 0.46, rr));
float flake = step(0.93, frac(sin(dot(p, float2(12.9898, 78.233))) * 43758.5453))
    * smoothstep(0.18, 0.24, rr) * (1.0 - smoothstep(0.32, 0.55, rr));
return saturate(max(max(hole, rim * 0.9), max(soot * 0.68, max(crackMask * 0.70, flake * 0.5))));
"""

PATTERN_COLOR = """
float2 p = UV * 2.0 - 1.0;
float r = length(p);
float a = atan2(p.y, p.x);
float wob = 0.045 * sin(a * 3.0 + 0.6) + 0.028 * sin(a * 6.0 + 1.9) + 0.018 * sin(a * 11.0 + 0.4);
float rr = r / (1.0 + wob);
float grain = frac(sin(dot(p, float2(12.9898, 78.233))) * 43758.5453);
float blotch = 0.5 + 0.5 * sin(a * 3.0 + rr * 10.0) * sin(rr * 17.0 - a * 2.0);
float rrNoise = frac(sin(dot(p, float2(39.346, 11.135))) * 24634.6345);
float holeR = 0.125 + 0.022 * sin(a * 4.0 + 0.7) + 0.012 * sin(a * 7.0 + 2.1);
float hole = 1.0 - smoothstep(holeR - 0.02, holeR + 0.02, rr);
float rimBand = smoothstep(holeR, holeR + 0.035, rr) * (1.0 - smoothstep(0.24, 0.34, rr));
float rimBreak = smoothstep(0.24, 0.62, 0.5 + 0.5 * sin(a * 4.0 + 1.1 * sin(a * 3.0 + 0.4)) + 0.35 * sin(a * 11.0 - rr * 18.0));
float rim = rimBand * rimBreak;
float lightSide = 0.5 + 0.5 * sin(a + 2.4);
float3 holeCol = float3(0.004, 0.0035, 0.003);
float3 sootCol = lerp(float3(0.075, 0.060, 0.048), float3(0.030, 0.025, 0.021), smoothstep(0.16, 0.62, rr))
    * (0.82 + 0.28 * blotch + 0.18 * (rrNoise - 0.5));
float3 rimCol = float3(0.36, 0.33, 0.29) * (0.58 + 0.52 * lightSide) * (0.82 + 0.30 * grain);
float crack = pow(abs(sin(a * 5.0 + 0.55 * sin(a * 3.0) + 0.35 * (rr - 0.15))), 46.0);
float crackMask = crack * smoothstep(holeR, holeR + 0.04, rr) * (1.0 - smoothstep(0.22, 0.46, rr));
float3 col = lerp(sootCol, rimCol, saturate(rim));
col = lerp(col, holeCol, hole);
col = lerp(col, holeCol, crackMask * 0.60);
return col;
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
    mat.set_editor_property("shading_model", unreal.MaterialShadingModel.MSM_UNLIT)
    mat.set_editor_property("used_with_static_mesh", True)
    mat.set_editor_property("used_with_instanced_static_meshes", True)

    mel = unreal.MaterialEditingLibrary
    uv = mel.create_material_expression(mat, unreal.MaterialExpressionTextureCoordinate, -900, 0)
    uv.set_editor_property("coordinate_index", 0)

    def custom_node(code, output_type, description, x, y):
        node = mel.create_material_expression(mat, unreal.MaterialExpressionCustom, x, y)
        node.set_editor_property("code", code)
        node.set_editor_property("output_type", output_type)
        node.set_editor_property("description", description)
        custom_input = unreal.CustomInput()
        custom_input.set_editor_property("input_name", "UV")
        node.set_editor_property("inputs", [custom_input])
        if not mel.connect_material_expressions(uv, "", node, "UV"):
            raise RuntimeError("could not connect UV to " + description)
        return node

    color = custom_node(PATTERN_COLOR, unreal.CustomMaterialOutputType.CMOT_FLOAT3, "BulletImpactColor", -500, -120)
    opacity = custom_node(PATTERN_OPACITY, unreal.CustomMaterialOutputType.CMOT_FLOAT1, "BulletImpactOpacity", -500, 200)
    mel.connect_material_property(color, "", unreal.MaterialProperty.MP_EMISSIVE_COLOR)
    mel.connect_material_property(opacity, "", unreal.MaterialProperty.MP_OPACITY)

    mel.recompile_material(mat)
    library.save_loaded_asset(mat)
    log("material ready: " + MATERIAL_PATH)


if __name__ == "__main__":
    main()
