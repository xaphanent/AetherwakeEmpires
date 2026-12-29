# Asset Import Plan (Meshy GLB/FBX to Unreal)

Status: built. All 77 manifest assets are imported, and
`/Game/Maps/L_AssetImportTest` is tracked. Most source files come from
`Scripts/generate_assets.ps1` and `Scripts/asset_manifest.json`; station kit and
furniture prop source geometry comes from
`Scripts/Python/rebuild_station_kit_geometry.py` and
`Scripts/Python/build_station_props_geometry.py`. The import script is
`Scripts/Python/import_assets.py`.

## 1. Source rules

- Keep the downloaded source files in `Saved/AssetGen/<category>/<id>.glb`,
  `.fbx`, and `.png`. Do not copy them into `Content`.
- Import the **GLB first**. It carries the PBR textures in one file.
- Use the FBX only when the GLB fails import or has bad scale, UVs, or material
  slots. Do not keep two imported test meshes for one manifest ID.
- The manifest has no skeleton, so `import_assets.py` imports the character rows as
  static meshes for the test map. Rigged gameplay meshes live under
  `/Game/Characters/Marine/` and `/Game/Characters/EnemyRigs/` and share the Marine
  and enemy skeletons.
- All imports stay under `/Game/...` in `Content/`.

## 2. Folder layout and names

```
Content/
  Characters/
    MarineArmor/
      SM_Chr_Marine_Light.uasset
      SM_Chr_Marine_Medium.uasset
      SM_Chr_Marine_Heavy.uasset
      Textures/
    AlienRobots/
      SM_Chr_AlienRobot_Drone.uasset
      ...Trooper, Heavy, Marksman, MiniBoss, Boss
      Textures/
    PirateEnemies/
      SM_Chr_Pirate_Raider.uasset
      ...Gunner, Brute, Captain
      Textures/
    Marine/
      SK_Chr_Marine_Light.uasset
      SK_Chr_Marine_Medium.uasset
      SK_Chr_Marine_Heavy.uasset
      SK_Chr_Marine_<Tier>_PhysicsAsset.uasset
      SK_Chr_Marine_Skeleton.uasset
    EnemyRigs/
      SK_Chr_AlienRobot_<Name>.uasset
      SK_Chr_Pirate_<Name>.uasset
      SK_Chr_Enemy_Skeleton.uasset
      Materials/
        MI_SK_Chr_<Name>.uasset
      Textures/
        T_SK_Chr_<Name>_BaseColor.uasset
  Environment/
    StationBiomes/     SM_Env_Biome_<Name>
    StationKit/        SM_Env_Station_<Name>
    Planets/           SM_Env_Planet_<Name>
    Cover/             SM_Env_Cover_<Name>
    Props/             SM_Env_Prop_<Name>
  Weapons/
    SM_Wpn_<Name>.uasset
    Textures/
  Materials/
    M_SR_Surface.uasset          master material for environment, enemies, and weapons
    M_SR_MarineArmor.uasset      shared master material for all Space Marine outfits
    M_BulletImpact.uasset        bullet impact surface material
    MI_<AssetName>.uasset        one instance per manifest asset in Content/Materials/
    Customization/
      MI_MarineColor_<Name>.uasset  color palettes for every Marine outfit (in-game and IAP)
  Maps/
    L_CoverTest.umap             cover and co-op test map
    L_Station.umap               station map
    L_AssetImportTest.umap       asset test map
```

Naming rules:
- `SM_Chr_` for static character meshes on the asset test map.
- `SK_Chr_` for rigged skeletal meshes and their physics assets.
- `SM_Env_` for biomes, station kit, planets, cover, and props.
- `SM_Env_Station_<Name>` for modular station kit meshes.
- `SM_Env_Planet_<Name>` for complete planet spheres.
- `SM_Wpn_<Name>` for weapon models.
- `T_<AssetName>_BaseColor`, `_Normal`, `_Roughness`, `_Metallic` for textures.
- Use PascalCase names. Keep the manifest ID in the import log or asset metadata
  so every asset maps back to `asset_manifest.json`.

## 3. Import settings

- Import with no auto-generated LODs for the first pass. Add LODs after the look
  and collision pass.
- GLB scale: start with Uniform Scale **100** and check against a 100 cm cube.
  Meshy GLB files are usually in metres. FBX starts at **1**, unless its own
  bounds show another unit. Fix units at import, then apply scale so every mesh
  asset has scale 1.0.
- Pivot: bottom centre, on the floor. `origin_at: bottom` is already in the
  manifest. Correct any asset whose pivot sits at the centre. Weapon meshes use
  a centred pivot instead.
- Facing: characters and enemies face **+X** in Unreal, and weapon barrels point
  along **+X**. Fix rotation at import or apply a fixed yaw correction, and record
  it in the import log.
- Keep one material slot where possible. Replace Meshy-generated materials with
  `MI_<AssetName>` that uses `M_SR_Surface`, or `M_SR_MarineArmor` for every
  `marine_armor` outfit. Color palettes are material instances on `M_SR_MarineArmor`;
  see `Docs/MarineCustomizationPlan.md` and `Scripts/marine_customization_manifest.json`.
- Texture import: BaseColor is sRGB. Normal uses Normal compression. Roughness
  and Metallic are linear. Keep 2K for heroes, bosses, biomes, station kit, and
  planets; drop small props to 1K after visual check.
- Enable Nanite only for static environment meshes (biomes, station kit,
  planets, cover, props). Leave characters and small transparent parts off
  Nanite.

### Target size bands

| Group | Target size in Unreal |
|---|---|
| Marine armor | 175 to 195 cm tall, feet at Z=0 |
| Alien robot drone | about 100 cm tall |
| Alien robot trooper / marksman | 180 to 210 cm tall |
| Alien robot heavy / mini-boss / boss | 250 to 400 cm tall |
| Pirates | 180 to 220 cm tall, brute at the tall end |
| Low cover | 100 to 110 cm tall, 150 to 250 cm wide |
| High cover | 150 to 165 cm tall, 150 to 250 cm wide |
| Station biome set piece | 85 to 400 cm footprint, 240 to 400 cm tall (fits the 500 cm station room) |
| Station kit grid panel (floor, ceiling, wall, door frame) | 500 x 500 cm footprint; wall height 500 cm; thickness 15 to 30 cm |
| Station kit corridor, junction, or airlock | 500 x 500 cm outer section, 500 cm long; align to the 500 cm grid |
| Station kit room shell | 800 x 800 cm footprint, 400 cm tall (cargo bay, reactor room, and reactor room shell keep this size) |
| Planet body | 2,000 to 10,000 cm diameter; use one uniform scale for all axes |
| Props | 30 to 120 cm in the largest axis |

Check each mesh in the test map with the 100 cm cube and the 185 cm Marine
preview. If a mesh needs non-uniform scale, fix the source in a DCC tool first.

## 4. Collision setup

| Group | Collision | Notes |
|---|---|---|
| Marine / enemy meshes | No collision on the mesh | The pawn capsule owns collision. Set preview actors to NoCollision. |
| Weapons | No collision on the mesh | Weapon socket and trace code own hits; do not block the player capsule. |
| Low and high cover | Simple box or 1 to 2 convex pieces | Collision top must match the visual top. Cover snap and vault traces use simple collision. |
| Station biome pieces | Auto convex, 4 to 8 hulls | Use simple collision, not complex-as-simple. Keep walkable floor faces flat. |
| Station kit grid panels (floor, ceiling, wall) | Simple box, 1 hull per panel | Match the panel faces and grid cell. Floor tops are walkable; keep seams tight. |
| Station kit corridors, junctions, airlocks, room shells | Simple convex, 4 to 12 hulls | One hull per floor, wall, and ceiling section. Keep corridor and door openings clear. Use flat walkable floors, not complex-as-simple. |
| Planets | No collision | Set planets to NoCollision. Add a separate collision proxy only if a planet becomes walkable later. |
| Large props (barrel, crate) | Simple box or capsule | Block movement and shots. |
| Small dressing props | Simple box if they block; otherwise NoCollision | Medkit, wall terminal, and floor lamp can be non-blocking at first. |

After collision is built, run line traces and a walk test against each asset in
`L_AssetImportTest`. For cover, check that the low and high heights match the
gameplay cover targets (low about 105 cm, high about 160 cm). For station kit
pieces, walk a corridor chain and check that door openings are clear. For planets,
check that movement and shot traces pass through them.

## 5. Test map: `/Game/Maps/L_AssetImportTest`

The map is built from `Scripts/Python/build_asset_import_test_map.py` so it can be rebuilt and checked.
Use a neutral floor plane with a 1 m grid and a clear sky light.

Layout:
1. **Scale row**: a 100 cm cube and a 185 cm Marine capsule at the start.
2. **Marine row**: three armor tiers at 200 cm spacing, facing +X.
3. **Enemy rows**: six alien robots and four pirates at 250 cm spacing.
4. **Cover row**: low and high cover pieces at 300 cm spacing, each with a
   simple line-of-sight marker behind it.
5. **Biome row**: station biome pieces at 600 cm spacing.
6. **Station kit row**: one floor panel, ceiling panel, wall bulkhead, wall door
   frame, straight corridor, corner, T-junction, cross junction, airlock, cargo bay,
   reactor room, and reactor room shell. The panels and five corridor pieces sit on
   500 cm grid snap points; the corridor pieces form one connected chain. The room
   pieces keep their 800 x 800 x 400 cm size.
7. **Planet row**: five planets on tall display pads, spaced at twice the
   largest planet diameter. Check that each sphere is closed and has no seam.
8. **Prop row**: six props at 150 cm spacing.
9. Put a PlayerStart at the origin, one directional light, one sky light,
   exponential height fog, row fill lights, and a `RowExposure` post-process
   volume. Keep the floor flat.

## 6. Import order and checks

The manifest is fully imported. Use this order for a clean reimport:

1. Import the three Marine armor meshes first.
2. Import one cover piece and one prop to prove scale, material, and collision.
3. Import the remaining enemies, biomes, cover, and props in manifest order.
4. Import the station kit. Check one floor, wall and corridor piece on the 500 cm
   grid before importing the rest.
5. Import the weapons. Check that each mesh has a centred pivot and points its
   barrel along +X.
6. Import the planets last, after the material and texture setup is stable.
7. Run these checks after every batch:
   - Every manifest ID has one imported mesh and one material instance. Rigged
     gameplay meshes add the separate `SK_` assets under `Marine/` and `EnemyRigs/`.
   - Non-weapon bounds match the target size band, and their pivots are bottom
     centre. Weapon meshes have centred pivots.
   - The mesh faces +X (weapon barrels point along +X); no missing or pink materials.
   - Collision type matches the table.
   - `L_AssetImportTest` opens and shows its character, cover, biome, station kit,
     planet, and six prop rows on the grid. Weapons are not on the test map; their
     meshes and materials are under `Content/Weapons/` and `Content/Materials/`.
   - Run `Scripts/run_asset_import_capture.ps1`; it saves fixed screenshots and
     `Saved/AssetImportShots/AssetAuditReport.txt`. The import script writes
     `Saved/AssetImports/import_log.txt`.

The asset test map is separate from the gameplay maps (`L_CoverTest` and
`L_Station`). Re-run `Scripts/Python/build_asset_import_test_map.py` and
`Scripts/run_asset_import_capture.ps1` after future asset reimports.
