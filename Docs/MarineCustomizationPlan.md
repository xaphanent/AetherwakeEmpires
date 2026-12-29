# Marine Customization and M3 Art Plan

## Scope

- M3 art batch: all 13 `station_kit` modules and 5 `planets` in `Scripts/asset_manifest.json` are imported and tracked. The station generator core is done.
- One shared armor shader, `M_SR_MarineArmor`, for all Space Marine outfits:
  `Light Recon`, `Line Marine`, and `Siege Breaker`.
- 49 Marine color palettes as material instances: 25 unlockable in game and 24 IAP store palettes.
- The default `StandardIssue` palette is matte OD green and grey with a battle-worn grunge overlay.
  Earnable and purchased palettes replace it when selected.

## Armor shader

`M_SR_MarineArmor` exposes these parameters:

- `PrimaryColor`: main forward-facing armor color. It blends into the secondary color over
  curved and side panels with a Fresnel mask.
- `SecondaryColor`: edge, side-panel, and panel-shadow color.
- `AccentColor`: rim glow color. Emission uses a narrow Fresnel rim mask and a 0.55 scale so
  the glow does not wash out the base color, metallic, or roughness.
- `WearStrength`: procedural battle-worn grunge amount that darkens mottled patches.
  The starter `StandardIssue` palette uses `0.85`; other palettes default to `0`.
- `Metallic`, `Roughness`, `EmissiveStrength`: surface response.

The master material enables the `SkeletalMesh`, `StaticMesh`, and `InstancedStaticMeshes`
usage flags. Without the `SkeletalMesh` flag, Unreal replaces the palette with the default
gray material at runtime.

Every outfit mesh uses `M_SR_MarineArmor` as its base material, and the imported outfit material
instances (`MI_SM_Chr_Marine_Light`, `MI_SM_Chr_Marine_Medium`, and `MI_SM_Chr_Marine_Heavy`)
are rebuilt on that master under `/Game/Materials/`. A palette is a `MI_MarineColor_<Name>`
material instance under `/Game/Materials/Customization`. All palettes apply to each outfit, so a
color choice does not need a new mesh or a new shader compile.

- In-game palettes use progression unlocks: starter, rank, room-clear, and challenge rewards.
- IAP palettes use explicit `store_bundles` records: unique bundle ID, display name, USD price,
  and the included `palette_ids`. Each premium palette has one bundle and a matching `bundle_id`.
  The 24 bundles use the existing pack names and prices (`$4.99` to `$7.99`). The bundle list is
  the purchase list for the store UI.

Catalog: `Scripts/marine_customization_manifest.json`.
Asset builder: `Scripts/build_customization_assets.ps1`.
Report: `Saved/MaterialAssets/customization_report.txt`.
Shared material instances: `/Game/Materials/Customization/MI_MarineColor_*`.

## Runtime contract

- `USRCustomizationLibrary` reads the existing manifest once at runtime. It exposes the three
  outfits (`marine_armor_light`, `marine_armor_medium`, `marine_armor_heavy`), all 49
  palettes (25 in-game, 24 IAP), and the 24 `FSRCustomizationStoreBundle` purchase entries,
  and builds each material path as `<destination>/<prefix><id>.<prefix><id>` for the existing
  material instances.
- `GetStoreBundles()` returns the ordered purchase list for the store UI. Each
  `FSRCustomizationStoreBundle` has `Id`, `DisplayName`, `PaletteIds`, and `PriceUsd`.
  `FindStoreBundle` looks up a bundle by ID, and `FindStoreBundleForPalette` returns the
  bundle for a premium palette. In-game palettes have no bundle.
- `FSRCustomizationProfile` keeps two separate lists: `InGameUnlocks` for progression and
  challenge rewards, and `IapOwnership` for store purchases. The starter palette `StandardIssue`
  is always unlocked in game; `AzureVanguard` is a Rank 2 in-game reward. `GrantInGameUnlock` accepts only an in-game palette;
  `GrantIapOwnership` accepts only an IAP palette. An IAP purchase never unlocks an in-game
  palette, and an in-game unlock never grants IAP ownership.
- `ASRPlayerState` owns the player's profile. Server methods `GrantInGamePaletteUnlock`,
  `GrantIapPaletteOwnership`, and `GrantIapBundlePurchase` change only their own list, and the
  profile replicates to clients. `IsPaletteUnlocked` checks the source of the palette before
  checking the matching list. `IsStoreBundleOwned` and `IsBundleOwnedByIap` report when every
  palette in a bundle is owned through IAP. `GrantIapBundleOwnership` validates every included
  palette before changing the profile, so it cannot grant partial ownership or an in-game unlock.
- `FSRLoadoutPreset` has `OutfitId` and `PaletteId`. The config presets and built-in presets map
  Light, Medium and Heavy armor to the matching outfit and the starter palette.
  `ASRMarineCharacter::ApplyLoadout` selects the outfit and palette, checks ownership against
  the player's profile, applies the palette material instance to every slot of the Marine mesh,
  and replicates the selected outfit and palette to every copy. `ApplyLoadoutPalette` checks
  the same rules on the server; `Server_SetLoadoutPalette` is the owner request.
  `USRCustomizationLibrary::ApplyPaletteToMesh` accepts every outfit and palette pair and applies
  the matching `MI_MarineColor_<Id>` instance.
- All three rigged skeletal meshes are imported: Light (`SK_Chr_Marine_Light`), Medium
  (`SK_Chr_Marine_Medium`), and Heavy (`SK_Chr_Marine_Heavy`). All three bind to
  `SK_Chr_Marine_Skeleton` and use the same `M_SR_MarineArmor` master material, so every outfit
  accepts every palette and shares the `AM_Vault` vault animation. Each outfit in the manifest
  names its rigged mesh path. `ResolveMarineMesh` selects the mesh by `OutfitId`, and
  `ApplyLoadoutOutfit` / `Server_SetLoadoutOutfit` switch outfits at runtime. A mesh swap
  reapplies the selected palette material to every slot.
- `SR.Customization.*` automation tests cover catalog loading, the 24 store bundles and prices,
  bundle purchase ownership, separate unlock/IAP state, all outfit-to-palette material
  applications, and the material parent. `SR.Loadout.CustomizationFields`
  checks the preset outfit and palette fields. The in-game cover self-test also checks the live
  Marine palette application and the separate unlock/IAP lists.

## Graphics and performance budget

- Meshy: `meshy-7.5`, `meshy-7` texturing, 2K textures for heroes, station kit, biomes, planets,
  and cover. Small props can drop to 1K after visual review.
- One material slot per mesh where possible. Reuse material instances; do not make unique shaders
  for each color.
- Nanite only for static environment meshes. Characters and small transparent parts stay off Nanite.
- One LOD for the first pass. Import no auto-LODs; add LODs only after the size and collision pass.
- Keep the target frame budget: 16.6 ms at 1440p with TSR at 67%, Lumen software ray tracing,
  capped virtual shadow maps, 2500 to 3500 draw calls, and 40 dynamic lights.
- Keep characters and props on simple collision or no collision as listed in `Docs/AssetImportPlan.md`.
