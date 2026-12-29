"""Build the shared /Game/Materials/M_BulletImpact material for pooled bullet marks.

The mark mesh is a flat engine Plane. This unlit translucent material draws a
small irregular bullet crater, a broken chipped-paint ring, an uneven translucent
scorch halo and a few fine hairline cracks. Alpha fades out at the halo edge so
the square plane never shows and the hit surface stays visible through the scorch.

Run headless:
  UnrealEditor-Cmd.exe <project>.uproject -run=pythonscript -script="Scripts/Python/build_bullet_impact_material.py"
"""

import unreal

MATERIAL_DIR = "/Game/Materials"
MATERIAL_NAME = "M_BulletImpact"
MATERIAL_PATH = MATERIAL_DIR + "/" + MATERIAL_NAME

# UV space is 0..1 on the engine Plane. p is centered at 0. The crater sits near r=0.06,
# the broken paint-chip ring ends near r=0.22, and the uneven scorch halo fades near r=0.36.
PATTERN_OPACITY = """
float2 p = UV * 2.0 - 1.0;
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
float crackWave = abs(sin(a * 2.0 + 0.9 + 0.55 * sin(a * 4.0 + rr * 9.0)));
float crack = pow(crackWave, 160.0) * smoothstep(holeR, holeR + 0.025, rr) * (1.0 - smoothstep(0.16, 0.30, rr));
float crackMask = crack * smoothstep(0.45, 0.72, cloudB);
return saturate(max(max(hole, chip * 0.68), max(halo, crackMask * 0.35)));
"""

PATTERN_COLOR = """
float2 p = UV * 2.0 - 1.0;
float r = length(p);
float a = atan2(p.y, p.x);
float grain = frac(sin(dot(p, float2(12.9898, 78.233))) * 43758.5453);
float grain2 = frac(sin(dot(p, float2(39.346, 11.135))) * 24634.6345);
float cloudA = 0.5 + 0.5 * sin(p.x * 17.3 + p.y * 9.7 + sin(p.x * 7.1 - p.y * 11.3) * 1.7);
float cloudB = 0.5 + 0.5 * sin(p.x * -8.3 + p.y * 21.1 + 0.6 * sin(p.y * 13.7 + p.x * 5.9));
float wob = 1.0 + 0.09 * sin(a * 3.0 + 0.7) + 0.05 * sin(a * 5.0 - 1.1) + 0.025 * sin(a * 9.0 + 2.0);
float rr = r / wob;
float holeR = 0.058 + 0.006 * sin(a * 3.0 + 0.4) + 0.004 * sin(a * 5.0 - 1.2) + 0.006 * (grain - 0.5);
float hole = 1.0 - smoothstep(holeR - 0.010, holeR + 0.012, rr);
float chipBand = smoothstep(holeR - 0.002, holeR + 0.015, rr) * (1.0 - smoothstep(0.12, 0.225, rr));
float chipField = cloudA * 0.54 + cloudB * 0.46 + 0.16 * sin(a * 2.0 + 0.8) + 0.12 * sin(a * 3.0 - 0.6);
float chip = chipBand * smoothstep(0.52, 0.78, chipField);
float lightSide = 0.5 + 0.5 * sin(a + 2.4);
float3 holeCol = float3(0.008, 0.007, 0.006);
float3 sootCol = lerp(float3(0.095, 0.080, 0.065), float3(0.030, 0.025, 0.021), smoothstep(0.09, 0.36, rr))
    * (0.78 + 0.32 * cloudA + 0.20 * (grain2 - 0.5));
float3 chipCol = lerp(float3(0.16, 0.15, 0.13), float3(0.32, 0.30, 0.27), cloudA)
    * (0.75 + 0.32 * lightSide) * (0.90 + 0.20 * grain);
float crackWave = abs(sin(a * 2.0 + 0.9 + 0.55 * sin(a * 4.0 + rr * 9.0)));
float crack = pow(crackWave, 160.0) * smoothstep(holeR, holeR + 0.025, rr) * (1.0 - smoothstep(0.16, 0.30, rr));
float crackMask = crack * smoothstep(0.45, 0.72, cloudB);
float3 col = lerp(sootCol, chipCol, saturate(chip));
col = lerp(col, holeCol, hole);
col = lerp(col, holeCol, saturate(crackMask * 0.32));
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
