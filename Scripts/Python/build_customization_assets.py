"""Build the shared Marine armor shader and color customization assets.

M_SR_MarineArmor is one master material for every Space Marine outfit. It exposes
PrimaryColor, SecondaryColor, AccentColor, Metallic, Roughness and EmissiveStrength.
Every outfit mesh uses this master, and any palette in Scripts/marine_customization_manifest.json
can be applied as a material instance without a new shader. The catalog has in-game
unlockable palettes and IAP store palettes.

Both masters also expose BaseColorMap and BaseColorMapStrength so imported
single-texture assets can use their own base color texture.

Also creates a simple M_SR_Surface master for non-character assets.

Run headless:
  UnrealEditor-Cmd.exe <project>.uproject -run=pythonscript -script="Scripts/Python/build_customization_assets.py"
"""

import json
from pathlib import Path

import unreal

PROJECT_ROOT = Path(__file__).resolve().parents[2]
MANIFEST_PATH = PROJECT_ROOT / "Scripts" / "marine_customization_manifest.json"
REPORT_PATH = PROJECT_ROOT / "Saved" / "MaterialAssets" / "customization_report.txt"
MATERIAL_DIR = "/Game/Materials"
CUSTOM_DIR = "/Game/Materials/Customization"
OUTFIT_INSTANCE_NAMES = ("MI_SM_Chr_Marine_Light", "MI_SM_Chr_Marine_Medium", "MI_SM_Chr_Marine_Heavy")

LOG_LINES = []


def log(message):
    line = "[SR-Materials] " + message
    LOG_LINES.append(line)
    unreal.log(line)


def warn(message):
    line = "[SR-Materials] WARNING: " + message
    LOG_LINES.append(line)
    unreal.log_warning(line)


def srgb_channel_to_linear(value):
    value = value / 255.0
    if value <= 0.04045:
        return value / 12.92
    return ((value + 0.055) / 1.055) ** 2.4


def hex_to_linear(hex_text):
    text = str(hex_text).strip().lstrip("#")
    if len(text) != 6:
        raise ValueError("bad color '%s'; expected #RRGGBB" % hex_text)
    r = srgb_channel_to_linear(int(text[0:2], 16))
    g = srgb_channel_to_linear(int(text[2:4], 16))
    b = srgb_channel_to_linear(int(text[4:6], 16))
    return unreal.LinearColor(r, g, b, 1.0)


def create_or_load_asset(name, folder, asset_class, factory):
    path = folder + "/" + name
    if unreal.EditorAssetLibrary.does_asset_exist(path):
        return unreal.EditorAssetLibrary.load_asset(path)
    tools = unreal.AssetToolsHelpers.get_asset_tools()
    return tools.create_asset(name, folder, asset_class, factory)


def rebuild_master_material(name, marine):
    path = MATERIAL_DIR + "/" + name
    if unreal.EditorAssetLibrary.does_asset_exist(path):
        unreal.EditorAssetLibrary.delete_asset(path)
    tools = unreal.AssetToolsHelpers.get_asset_tools()
    mat = tools.create_asset(name, MATERIAL_DIR, unreal.Material, unreal.MaterialFactoryNew())
    if mat is None:
        raise RuntimeError("could not create master material " + path)
    mel = unreal.MaterialEditingLibrary

    def vec(param_name, value, x, y):
        node = mel.create_material_expression(mat, unreal.MaterialExpressionVectorParameter, x, y)
        node.set_editor_property("parameter_name", param_name)
        node.set_editor_property("default_value", value)
        return node

    def scalar(param_name, value, x, y):
        node = mel.create_material_expression(mat, unreal.MaterialExpressionScalarParameter, x, y)
        node.set_editor_property("parameter_name", param_name)
        node.set_editor_property("default_value", value)
        return node

    def fresnel_node(exponent, x, y):
        node = mel.create_material_expression(mat, unreal.MaterialExpressionFresnel, x, y)
        node.set_editor_property("exponent", float(exponent))
        node.set_editor_property("base_reflect_fraction", 0.0)
        return node

    primary = vec("PrimaryColor", unreal.LinearColor(0.05, 0.25, 0.65, 1.0), -1100, -300)
    metallic = scalar("Metallic", 0.65, -1100, 180)
    roughness = scalar("Roughness", 0.35, -1100, 300)
    mel.connect_material_property(metallic, "", unreal.MaterialProperty.MP_METALLIC)
    mel.connect_material_property(roughness, "", unreal.MaterialProperty.MP_ROUGHNESS)

    base_color_map = mel.create_material_expression(mat, unreal.MaterialExpressionTextureSampleParameter2D, -1100, -640)
    base_color_map.set_editor_property("parameter_name", "BaseColorMap")
    default_texture = unreal.EditorAssetLibrary.load_asset("/Engine/EngineResources/DefaultTexture")
    if default_texture is not None:
        base_color_map.set_editor_property("texture", default_texture)
    base_color_map_strength = scalar("BaseColorMapStrength", 0.0, -1100, -780)

    if marine:
        secondary = vec("SecondaryColor", unreal.LinearColor(0.02, 0.03, 0.05, 1.0), -1100, -140)
        accent = vec("AccentColor", unreal.LinearColor(0.2, 0.75, 1.0, 1.0), -1100, 420)
        emissive_strength = scalar("EmissiveStrength", 1.2, -1100, 560)

        # Primary covers the forward-facing armor, secondary blends in over curved and
        # side panels, and accent glow is limited to a narrow rim so the base armor
        # color, metallic and roughness stay readable under the emission.
        secondary_fresnel = fresnel_node(2.0, -1100, -470)
        base_lerp = mel.create_material_expression(mat, unreal.MaterialExpressionLinearInterpolate, -650, -220)
        mel.connect_material_expressions(primary, "", base_lerp, "A")
        mel.connect_material_expressions(secondary, "", base_lerp, "B")
        mel.connect_material_expressions(secondary_fresnel, "", base_lerp, "Alpha")
        base_final = mel.create_material_expression(mat, unreal.MaterialExpressionLinearInterpolate, -350, -220)
        mel.connect_material_expressions(base_lerp, "", base_final, "A")
        mel.connect_material_expressions(base_color_map, "RGB", base_final, "B")
        mel.connect_material_expressions(base_color_map_strength, "", base_final, "Alpha")

        # Battle-worn grunge: procedural noise darkens mottled patches across the
        # armor. It needs no texture stream, UV layout, or extra material instance.
        wear_noise = mel.create_material_expression(mat, unreal.MaterialExpressionNoise, -1450, -1000)
        for prop_name, prop_value in (("scale", 0.05), ("quality", 1), ("output_min", 0.0), ("output_max", 1.0),
                                      ("levels", 3), ("level_scale", 2.0), ("turbulence", True)):
            try:
                wear_noise.set_editor_property(prop_name, prop_value)
            except Exception as error:  # noqa: BLE001
                warn("noise property %s failed: %s" % (prop_name, error))
        wear_strength = scalar("WearStrength", 0.0, -1450, -1180)
        wear_amount = mel.create_material_expression(mat, unreal.MaterialExpressionMultiply, -1050, -1000)
        mel.connect_material_expressions(wear_noise, "", wear_amount, "A")
        mel.connect_material_expressions(wear_strength, "", wear_amount, "B")
        wear_dark = mel.create_material_expression(mat, unreal.MaterialExpressionMultiply, -700, -500)
        mel.connect_material_expressions(base_final, "", wear_dark, "A")
        wear_dark_level = mel.create_material_expression(mat, unreal.MaterialExpressionConstant, -900, -500)
        wear_dark_level.set_editor_property("r", 0.30)
        mel.connect_material_expressions(wear_dark_level, "", wear_dark, "B")
        wear_final = mel.create_material_expression(mat, unreal.MaterialExpressionLinearInterpolate, -250, -220)
        mel.connect_material_expressions(base_final, "", wear_final, "A")
        mel.connect_material_expressions(wear_dark, "", wear_final, "B")
        mel.connect_material_expressions(wear_amount, "", wear_final, "Alpha")
        mel.connect_material_property(wear_final, "", unreal.MaterialProperty.MP_BASE_COLOR)

        accent_fresnel = fresnel_node(4.0, -1100, 740)
        emissive_mul = mel.create_material_expression(mat, unreal.MaterialExpressionMultiply, -780, 470)
        mel.connect_material_expressions(accent, "", emissive_mul, "A")
        mel.connect_material_expressions(emissive_strength, "", emissive_mul, "B")
        accent_masked = mel.create_material_expression(mat, unreal.MaterialExpressionMultiply, -540, 470)
        mel.connect_material_expressions(emissive_mul, "", accent_masked, "A")
        mel.connect_material_expressions(accent_fresnel, "", accent_masked, "B")
        emissive_scale = mel.create_material_expression(mat, unreal.MaterialExpressionConstant, -540, 660)
        emissive_scale.set_editor_property("r", 0.55)
        emissive_final = mel.create_material_expression(mat, unreal.MaterialExpressionMultiply, -300, 470)
        mel.connect_material_expressions(accent_masked, "", emissive_final, "A")
        mel.connect_material_expressions(emissive_scale, "", emissive_final, "B")
        mel.connect_material_property(emissive_final, "", unreal.MaterialProperty.MP_EMISSIVE_COLOR)
    else:
        base_final = mel.create_material_expression(mat, unreal.MaterialExpressionLinearInterpolate, -350, -220)
        mel.connect_material_expressions(primary, "", base_final, "A")
        mel.connect_material_expressions(base_color_map, "RGB", base_final, "B")
        mel.connect_material_expressions(base_color_map_strength, "", base_final, "Alpha")

        # Derelict surfaces and stains: the rust colour is textured with the kit
        # atlas so the panel seams and embossed plates stay readable inside the
        # rust, then laid over the base as world-space rust blotches. The rust
        # noise keeps the blotches patchy so the lamp colour still shows on the
        # bare base between them, the wear noise squares into sparse dark pits
        # instead of darkening the whole wall, and a low warm rust glow keeps the
        # orange hue without washing out the station lamps. RustStrength,
        # WearStrength and RustEmissive all default to 0 so clean assets
        # (weapons, corporate parts) keep the plain base.
        rust_color = vec("RustColor", unreal.LinearColor(0.40, 0.09, 0.02, 1.0), -1100, -1000)
        rust_strength = scalar("RustStrength", 0.0, -1100, -1120)
        wear_strength = scalar("WearStrength", 0.0, -1100, -1260)
        rust_emissive = scalar("RustEmissive", 0.0, -700, 760)

        # Kit atlas detail: dark seams and panels stay darker and bright panels
        # and hazard stripes stay brighter, so the rust sits on the panel artwork.
        atlas_boost = mel.create_material_expression(mat, unreal.MaterialExpressionMultiply, -1300, -900)
        atlas_boost_level = mel.create_material_expression(mat, unreal.MaterialExpressionConstant, -1450, -760)
        atlas_boost_level.set_editor_property("r", 2.6)
        mel.connect_material_expressions(base_color_map, "RGB", atlas_boost, "A")
        mel.connect_material_expressions(atlas_boost_level, "", atlas_boost, "B")
        atlas_clamped = mel.create_material_expression(mat, unreal.MaterialExpressionSaturate, -1120, -900)
        mel.connect_material_expressions(atlas_boost, "", atlas_clamped, "")
        detail_low = mel.create_material_expression(mat, unreal.MaterialExpressionConstant3Vector, -1120, -1040)
        detail_low.set_editor_property("constant", unreal.LinearColor(0.50, 0.50, 0.50, 1.0))
        detail_high = mel.create_material_expression(mat, unreal.MaterialExpressionConstant3Vector, -1120, -960)
        detail_high.set_editor_property("constant", unreal.LinearColor(1.30, 1.30, 1.30, 1.0))
        atlas_detail = mel.create_material_expression(mat, unreal.MaterialExpressionLinearInterpolate, -900, -980)
        mel.connect_material_expressions(detail_low, "", atlas_detail, "A")
        mel.connect_material_expressions(detail_high, "", atlas_detail, "B")
        mel.connect_material_expressions(atlas_clamped, "", atlas_detail, "Alpha")
        # RustDetailStrength scales the atlas artwork inside the rust. Clean
        # panel art such as the tile checker floor can show through too much,
        # so a floor uses 0 and gets plain mottled rust instead.
        detail_strength = scalar("RustDetailStrength", 1.0, -1050, -1120)
        detail_plain = mel.create_material_expression(mat, unreal.MaterialExpressionConstant3Vector, -1120, -1120)
        detail_plain.set_editor_property("constant", unreal.LinearColor(1.0, 1.0, 1.0, 1.0))
        atlas_detail_mix = mel.create_material_expression(mat, unreal.MaterialExpressionLinearInterpolate, -980, -1040)
        mel.connect_material_expressions(detail_plain, "", atlas_detail_mix, "A")
        mel.connect_material_expressions(atlas_detail, "", atlas_detail_mix, "B")
        mel.connect_material_expressions(detail_strength, "", atlas_detail_mix, "Alpha")
        rust_textured = mel.create_material_expression(mat, unreal.MaterialExpressionMultiply, -760, -1000)
        mel.connect_material_expressions(rust_color, "", rust_textured, "A")
        mel.connect_material_expressions(atlas_detail_mix, "", rust_textured, "B")

        # Rust bloom: a second, smaller noise breaks the rust into bright orange
        # bloom patches and dark brown areas, so the surface reads as mottled
        # rust and dirt instead of one flat colour. Both the base colour and the
        # glow use the bloomed rust, so dark areas stay dark under any lamp.
        rust_bloom_noise = mel.create_material_expression(mat, unreal.MaterialExpressionNoise, -1850, -900)
        for prop_name, prop_value in (("scale", 0.024), ("quality", 1), ("output_min", 0.0), ("output_max", 1.0),
                                      ("levels", 3), ("level_scale", 2.0), ("turbulence", True)):
            try:
                rust_bloom_noise.set_editor_property(prop_name, prop_value)
            except Exception as error:  # noqa: BLE001
                warn("noise property %s failed: %s" % (prop_name, error))
        bloom_low = mel.create_material_expression(mat, unreal.MaterialExpressionConstant, -1700, -820)
        bloom_low.set_editor_property("r", 0.22)
        bloom_high = mel.create_material_expression(mat, unreal.MaterialExpressionConstant, -1700, -740)
        bloom_high.set_editor_property("r", 0.62)
        rust_bloom = mel.create_material_expression(mat, unreal.MaterialExpressionLinearInterpolate, -1550, -800)
        mel.connect_material_expressions(bloom_low, "", rust_bloom, "A")
        mel.connect_material_expressions(bloom_high, "", rust_bloom, "B")
        mel.connect_material_expressions(rust_bloom_noise, "", rust_bloom, "Alpha")
        rust_bloomed = mel.create_material_expression(mat, unreal.MaterialExpressionMultiply, -640, -1000)
        mel.connect_material_expressions(rust_textured, "", rust_bloomed, "A")
        mel.connect_material_expressions(rust_bloom, "", rust_bloomed, "B")

        rust_noise = mel.create_material_expression(mat, unreal.MaterialExpressionNoise, -1450, -1000)
        for prop_name, prop_value in (("scale", 0.008), ("quality", 1), ("output_min", 0.45), ("output_max", 1.0),
                                      ("levels", 3), ("level_scale", 2.0), ("turbulence", True)):
            try:
                rust_noise.set_editor_property(prop_name, prop_value)
            except Exception as error:  # noqa: BLE001
                warn("noise property %s failed: %s" % (prop_name, error))
        rust_amount = mel.create_material_expression(mat, unreal.MaterialExpressionMultiply, -1050, -1000)
        mel.connect_material_expressions(rust_noise, "", rust_amount, "A")
        mel.connect_material_expressions(rust_strength, "", rust_amount, "B")
        rust_lerp = mel.create_material_expression(mat, unreal.MaterialExpressionLinearInterpolate, -650, -320)
        mel.connect_material_expressions(base_final, "", rust_lerp, "A")
        mel.connect_material_expressions(rust_bloomed, "", rust_lerp, "B")
        mel.connect_material_expressions(rust_amount, "", rust_lerp, "Alpha")

        wear_noise = mel.create_material_expression(mat, unreal.MaterialExpressionNoise, -1450, -1400)
        for prop_name, prop_value in (("scale", 0.05), ("quality", 1), ("output_min", 0.0), ("output_max", 1.0),
                                      ("levels", 3), ("level_scale", 2.0), ("turbulence", True)):
            try:
                wear_noise.set_editor_property(prop_name, prop_value)
            except Exception as error:  # noqa: BLE001
                warn("noise property %s failed: %s" % (prop_name, error))
        # Bias and gain the wear noise so only the high patches become dark pits;
        # the rest of the rust keeps its colour instead of darkening everywhere.
        wear_bias = mel.create_material_expression(mat, unreal.MaterialExpressionSubtract, -1300, -1400)
        wear_bias_level = mel.create_material_expression(mat, unreal.MaterialExpressionConstant, -1450, -1280)
        wear_bias_level.set_editor_property("r", 0.86)
        mel.connect_material_expressions(wear_noise, "", wear_bias, "A")
        mel.connect_material_expressions(wear_bias_level, "", wear_bias, "B")
        wear_gain = mel.create_material_expression(mat, unreal.MaterialExpressionMultiply, -1150, -1400)
        wear_gain_level = mel.create_material_expression(mat, unreal.MaterialExpressionConstant, -1300, -1280)
        wear_gain_level.set_editor_property("r", 3.0)
        mel.connect_material_expressions(wear_bias, "", wear_gain, "A")
        mel.connect_material_expressions(wear_gain_level, "", wear_gain, "B")
        wear_clamped = mel.create_material_expression(mat, unreal.MaterialExpressionSaturate, -1000, -1400)
        mel.connect_material_expressions(wear_gain, "", wear_clamped, "")
        wear_amount = mel.create_material_expression(mat, unreal.MaterialExpressionMultiply, -850, -1400)
        mel.connect_material_expressions(wear_clamped, "", wear_amount, "A")
        mel.connect_material_expressions(wear_strength, "", wear_amount, "B")
        wear_dark = mel.create_material_expression(mat, unreal.MaterialExpressionMultiply, -700, -560)
        mel.connect_material_expressions(rust_lerp, "", wear_dark, "A")
        wear_dark_level = mel.create_material_expression(mat, unreal.MaterialExpressionConstant, -900, -560)
        wear_dark_level.set_editor_property("r", 0.28)
        mel.connect_material_expressions(wear_dark_level, "", wear_dark, "B")
        wear_final = mel.create_material_expression(mat, unreal.MaterialExpressionLinearInterpolate, -250, -320)
        mel.connect_material_expressions(rust_lerp, "", wear_final, "A")
        mel.connect_material_expressions(wear_dark, "", wear_final, "B")
        mel.connect_material_expressions(wear_amount, "", wear_final, "Alpha")
        mel.connect_material_property(wear_final, "", unreal.MaterialProperty.MP_BASE_COLOR)

        rust_glow = mel.create_material_expression(mat, unreal.MaterialExpressionMultiply, -900, 700)
        mel.connect_material_expressions(rust_bloomed, "", rust_glow, "A")
        mel.connect_material_expressions(rust_emissive, "", rust_glow, "B")
        rust_glow_masked = mel.create_material_expression(mat, unreal.MaterialExpressionMultiply, -700, 700)
        mel.connect_material_expressions(rust_glow, "", rust_glow_masked, "A")
        mel.connect_material_expressions(rust_amount, "", rust_glow_masked, "B")
        glow_full = mel.create_material_expression(mat, unreal.MaterialExpressionConstant, -900, 900)
        glow_full.set_editor_property("r", 1.0)
        glow_pit = mel.create_material_expression(mat, unreal.MaterialExpressionConstant, -900, 980)
        glow_pit.set_editor_property("r", 0.45)
        glow_damp = mel.create_material_expression(mat, unreal.MaterialExpressionLinearInterpolate, -700, 900)
        mel.connect_material_expressions(glow_full, "", glow_damp, "A")
        mel.connect_material_expressions(glow_pit, "", glow_damp, "B")
        mel.connect_material_expressions(wear_amount, "", glow_damp, "Alpha")
        emissive_final = mel.create_material_expression(mat, unreal.MaterialExpressionMultiply, -450, 760)
        mel.connect_material_expressions(rust_glow_masked, "", emissive_final, "A")
        mel.connect_material_expressions(glow_damp, "", emissive_final, "B")
        mel.connect_material_property(emissive_final, "", unreal.MaterialProperty.MP_EMISSIVE_COLOR)

    # Both masters are used on skeletal, static and instanced static meshes. Rigged
    # enemies and weapons share M_SR_Surface, and without the skeletal-mesh usage flag
    # the renderer substitutes the default white material at runtime and drops the
    # painted texture. The room floor, ceiling, wall and door panels are instanced
    # static mesh components; the instanced render path replaces any material without
    # the instanced-static usage flag with the engine default checker material, so the
    # room panels showed the default checker tiles instead of the grime material.
    for usage_name in ("MATUSAGE_SKELETAL_MESH", "MATUSAGE_STATIC_MESH", "MATUSAGE_INSTANCED_STATIC_MESHES"):
        usage = getattr(unreal.MaterialUsage, usage_name, None)
        if usage is None:
            warn("material usage enum missing: " + usage_name)
            continue
        mel.set_base_material_usage(mat, usage, True)
    mat.set_editor_property("used_with_skeletal_mesh", True)
    mat.set_editor_property("used_with_static_mesh", True)
    mat.set_editor_property("used_with_instanced_static_meshes", True)

    mel.recompile_material(mat)
    unreal.EditorAssetLibrary.save_loaded_asset(mat)
    log("master material usage: SkeletalMesh=%s StaticMesh=%s InstancedStaticMeshes=%s" % (
        mel.has_material_usage(mat, unreal.MaterialUsage.MATUSAGE_SKELETAL_MESH),
        mel.has_material_usage(mat, unreal.MaterialUsage.MATUSAGE_STATIC_MESH),
        mel.has_material_usage(mat, getattr(unreal.MaterialUsage, "MATUSAGE_INSTANCED_STATIC_MESHES", None))))
    log("master material ready: " + path)
    return mat


def snapshot_outfit_instances():
    """Keep imported outfit material parameters across the master rebuild."""
    mel = unreal.MaterialEditingLibrary
    state = []
    for name in OUTFIT_INSTANCE_NAMES:
        path = MATERIAL_DIR + "/" + name
        if not unreal.EditorAssetLibrary.does_asset_exist(path):
            continue
        mi = unreal.EditorAssetLibrary.load_asset(path)
        if mi is None:
            continue
        texture = None
        strength = 1.0
        try:
            texture = mel.get_material_instance_texture_parameter_value(mi, "BaseColorMap")
        except Exception:
            pass
        try:
            strength = float(mel.get_material_instance_scalar_parameter_value(mi, "BaseColorMapStrength"))
        except Exception:
            pass
        state.append((path, texture, strength))
    return state


def restore_outfit_instances(master, state):
    mel = unreal.MaterialEditingLibrary
    for path, texture, strength in state:
        mi = unreal.EditorAssetLibrary.load_asset(path) if unreal.EditorAssetLibrary.does_asset_exist(path) else None
        if mi is None:
            warn("outfit material instance missing after master rebuild: " + path)
            continue
        mel.set_material_instance_parent(mi, master)
        if texture is not None:
            set_instance_texture(mel, mi, "BaseColorMap", texture)
        set_instance_scalar(mel, mi, "BaseColorMapStrength", strength)
        try:
            mel.update_material_instance(mi)
        except Exception:
            pass
        unreal.EditorAssetLibrary.save_loaded_asset(mi)
        log("outfit material instance kept texture: " + path)


def set_instance_texture(mel, mi, name, value):
    try:
        mel.set_material_instance_texture_parameter_value(mi, name, value)
    except Exception:
        mel.set_material_instance_texture_parameter_value(mi, name, value, True)


def set_instance_vector(mel, mi, name, value):
    try:
        mel.set_material_instance_vector_parameter_value(mi, name, value)
    except Exception:
        mel.set_material_instance_vector_parameter_value(mi, name, value, True)


def set_instance_scalar(mel, mi, name, value):
    try:
        mel.set_material_instance_scalar_parameter_value(mi, name, float(value))
    except Exception:
        mel.set_material_instance_scalar_parameter_value(mi, name, float(value), True)


def build_palette_instance(tools, master, defaults, palette):
    name = defaults["prefix"] + palette["id"]
    folder = defaults["destination"]
    path = folder + "/" + name
    created = not unreal.EditorAssetLibrary.does_asset_exist(path)
    if created:
        mi = tools.create_asset(name, folder, unreal.MaterialInstanceConstant, unreal.MaterialInstanceConstantFactoryNew())
    else:
        mi = unreal.EditorAssetLibrary.load_asset(path)
    if mi is None:
        raise RuntimeError("could not create material instance " + path)
    mel = unreal.MaterialEditingLibrary
    mel.set_material_instance_parent(mi, master)
    set_instance_vector(mel, mi, "PrimaryColor", hex_to_linear(palette["primary"]))
    set_instance_vector(mel, mi, "SecondaryColor", hex_to_linear(palette["secondary"]))
    set_instance_vector(mel, mi, "AccentColor", hex_to_linear(palette["accent"]))
    set_instance_scalar(mel, mi, "Metallic", palette.get("metallic", 0.65))
    set_instance_scalar(mel, mi, "Roughness", palette.get("roughness", 0.35))
    set_instance_scalar(mel, mi, "EmissiveStrength", palette.get("emissive_strength", 1.2))
    wear_strength = float(palette.get("wear_strength", 0.0))
    set_instance_scalar(mel, mi, "WearStrength", wear_strength)
    set_instance_scalar(mel, mi, "BaseColorMapStrength", 0.0)
    default_texture = unreal.EditorAssetLibrary.load_asset("/Engine/EngineResources/DefaultTexture")
    if default_texture is not None:
        set_instance_texture(mel, mi, "BaseColorMap", default_texture)
    if wear_strength > 0.0:
        log("palette %s uses battle wear at %.2f" % (palette["id"], wear_strength))
    try:
        mel.update_material_instance(mi)
    except Exception:
        pass
    try:
        unreal.EditorAssetLibrary.set_metadata_tag(mi, "SR.CustomizationSource", palette["source"])
        unreal.EditorAssetLibrary.set_metadata_tag(mi, "SR.CustomizationUnlock", palette.get("unlock", ""))
    except Exception:
        pass
    unreal.EditorAssetLibrary.save_loaded_asset(mi)
    return path


def load_manifest():
    with MANIFEST_PATH.open("r", encoding="utf-8") as handle:
        manifest = json.load(handle)
    palettes = manifest.get("palettes", [])
    if not palettes:
        raise ValueError("customization manifest has no palettes")
    seen = set()
    for palette in palettes:
        palette_id = palette.get("id", "")
        if not palette_id or palette_id in seen:
            raise ValueError("bad or duplicate palette id '%s'" % palette_id)
        seen.add(palette_id)
        if palette.get("source") not in ("in_game", "iap"):
            raise ValueError("palette '%s' has bad source '%s'" % (palette_id, palette.get("source")))
        for key in ("primary", "secondary", "accent"):
            hex_to_linear(palette.get(key, ""))
    return manifest


def main():
    manifest = load_manifest()
    defaults = manifest["defaults"]
    palettes = manifest["palettes"]
    in_game = [p for p in palettes if p["source"] == "in_game"]
    iap = [p for p in palettes if p["source"] == "iap"]
    log("manifest: %d palettes (%d in-game, %d IAP), %d outfits" % (
        len(palettes), len(in_game), len(iap), len(manifest.get("outfits", []))))
    tools = unreal.AssetToolsHelpers.get_asset_tools()
    outfit_state = snapshot_outfit_instances()
    marine_master = rebuild_master_material("M_SR_MarineArmor", True)
    restore_outfit_instances(marine_master, outfit_state)
    rebuild_master_material("M_SR_Surface", False)
    for palette in palettes:
        build_palette_instance(tools, marine_master, defaults, palette)
        log("palette: %s (%s)" % (palette["id"], palette["source"]))
    REPORT_PATH.parent.mkdir(parents=True, exist_ok=True)
    lines = [
        "Marine armor customization material report",
        "manifest: " + str(MANIFEST_PATH),
        "master: " + defaults["master_material"],
        "palettes: %d (in_game %d, iap %d)" % (len(palettes), len(in_game), len(iap)),
        "outfits: " + ", ".join(o["id"] for o in manifest.get("outfits", [])),
        "",
    ] + LOG_LINES
    REPORT_PATH.write_text("\n".join(lines) + "\n", encoding="utf-8")
    log("report written to " + str(REPORT_PATH))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
