# Real Rigged Vault Animation Plan

Status: built. The blockout timing placeholder is gone: a rigged Marine skeletal mesh plays the
real `AM_Vault` montage through a single-node animation instance, and the capsule vault path
follows the fitted `AS_Vault` pelvis root motion. The old scripted arc remains only as a
fallback when no rigged mesh or valid root motion is present.

## Goal

The cover vault uses a real rigged character animation on the Marine mesh, not a cube-skeleton
timing asset. The real root motion drives the vault path shape, fitted to the cover landing
point, and a clearance guard keeps the capsule bottom above the cover top while it overlaps the
cover. The animation plays on the server, the owning client, and remote copies.

## Assets

| Asset | Path | Purpose |
|---|---|---|
| Marine skeletal mesh (Light) | `/Game/Characters/Marine/SK_Chr_Marine_Light` | Rigged 1.85 m Marine body, UE5 Mannequin bone names |
| Marine skeletal mesh (Medium) | `/Game/Characters/Marine/SK_Chr_Marine_Medium` | Rigged 1.85 m Line Marine body on the shared Marine skeleton |
| Marine skeletal mesh (Heavy) | `/Game/Characters/Marine/SK_Chr_Marine_Heavy` | Rigged 1.85 m Siege Breaker body on the shared Marine skeleton |
| Marine skeleton | `/Game/Characters/Marine/SK_Chr_Marine_Skeleton` | Shared skeleton for all Marine meshes and clips |
| Marine physics asset | `/Game/Characters/Marine/SK_Chr_Marine_<Tier>_PhysicsAsset` | Kept with each imported mesh |
| Vault sequence | `/Game/Animations/AS_Vault` | Real 0.800 s `Vault_with_Rifle` clip at 30 fps |
| Vault montage | `/Game/Animations/AM_Vault` | Real montage on the Marine skeleton, 0.800 s |

The mesh uses the shared `/Game/Materials/M_SR_MarineArmor` material. The skeleton has the
Meshy `ue5_mannequin` bone names, so all three Marine armor tiers use the same skeleton and
vault clip.

## Build pipeline

1. `Scripts/generate_vault_animation.ps1` remeshes `marine_armor_light` to 120,000 triangles
   (5 credits), rigs it with `ue5_mannequin` at 1.85 m (5 credits), and applies animation 425
   `Vault_with_Rifle` at 30 fps (3 credits). State is saved in
   `Saved/AssetGen/vault_animation/state.json`, so reruns resume.
2. `Scripts/Python/import_vault_assets.py` imports the animation GLB through Interchange,
   moves the mesh, skeleton, physics asset, and sequence to the paths above, assigns the
   Marine armor material, and rebuilds `AM_Vault` on the Marine skeleton. It is rerunnable in
   one commandlet run: it retires and deletes the old assets, runs garbage collection to free
   their package paths, and verifies all five final assets exist. Two consecutive runs pass
   with exit code 0 and leave only the five final assets.
3. `Scripts/generate_marine_armor_rigs.ps1` remeshes the Medium and Heavy armor models to
   120,000 triangles and rigs each with `ue5_mannequin` at 1.85 m. State is saved in
   `Saved/AssetGen/marine_armor_rigs/<armor>_state.json`.
4. `Scripts/Python/import_marine_armor_rigs.py` imports those rigged GLBs directly onto the
   shared `SK_Chr_Marine_Skeleton`, assigns `M_SR_MarineArmor`, and saves
   `SK_Chr_Marine_Medium` / `SK_Chr_Marine_Heavy` with their physics assets. Its report is
   `Saved/AssetImports/marine_armor_rig_import.txt`. The script is rerunnable.
5. The light import report is `Saved/AssetImports/vault_animation_import.txt`.
6. `ASRMarineCharacter` and `USRCoverComponent` load the Marine mesh, `AM_Vault`, and
   `AS_Vault` at `BeginPlay` instead of in their constructors, so their class defaults hold no
   content packages that block asset replacement. `ResolveMarineMesh` selects the rigged mesh
   for the Marine's armor tier, so Light, Medium, and Heavy all play the same `AM_Vault` clip.

## Runtime contract

- `ASRMarineCharacter` assigns the rigged mesh for its armor tier (`SK_Chr_Marine_Light`,
  `SK_Chr_Marine_Medium`, or `SK_Chr_Marine_Heavy`) to `ACharacter::GetMesh()`. All three
  meshes use `SK_Chr_Marine_Skeleton`. Each mesh stands on the capsule bottom (Z -96 cm) and
  yaws -90 degrees to face +X. The old cylinder `BodyMesh` stays as a hidden fallback.
- The mesh uses `AnimationSingleNode` mode, which creates a `UAnimSingleNodeInstance` as its
  animation instance. `PlayVaultAnimation` starts `AM_Vault` when its skeleton is valid and sets
  its play rate to `clip length / arc duration`. It clears the montage's early blend-out
  (`BlendOutTriggerTime = 0`, blend-out time 0) so the clip plays through the whole vault arc
  and reports stopped only at the arc end. It sets `ERootMotionMode::IgnoreRootMotion`, so the
  mesh root stays on the capsule; the cover component applies the root motion itself.
- `USRCoverComponent::TryVault` reads `VaultMoveDuration` from the real `AM_Vault` play
  length (0.800 s). It samples the `pelvis` root track of `AS_Vault` through `GetBoneTransform`
  (the imported compressed track map is not root-first, so `ExtractRootMotionFromTrackRange`
  returns the reference pose), rotates and scales the horizontal root motion to the landing
  point, and finds the root-path range where the capsule overlaps the cover footprint. It plays
  the montage on the acting copy and, on the server, sends `Multicast_PlayVaultAnimation` to
  every copy. The owner keeps its predicted play; the multicast does not restart a clip that is
  already playing.
- `UpdateVaultMove` shapes normalized vault time with a double smooth step, follows the fitted
  root motion path, and adds a smooth vertical lift so the capsule bottom stays at or above cover
  top + capsule half-height + `VaultClearance` (10 cm) across the cover overlap range. It stops
  the clip and snaps to the landing point when the 0.800 s vault ends. `StopVaultAnimation`
  clears the single-node clip after stopping it, so the mesh returns to the neutral standing
  pose instead of holding the last vault frame. Remote copies do the same in `Tick` when their
  clip ends. The scripted three-phase arc runs only when no rigged mesh or valid root motion is
  available.
- When a full locomotion Animation Blueprint is added, its slot node replaces the single-node
  playback and plays `AM_Vault` directly. Keep the clip in place and keep the same asset names.

## Checks

- `Scripts/run_cover_selftest.ps1` checks that the Marine has the skeletal mesh and that the
  vault plays the real `AM_Vault` animation on the root motion path, in addition to clearance,
  crossing, slot release, and re-entry guards. Latest run: **42 of 42 PASS** (vault animation
  plays 1 at rate 1.00 for 0.800 s on `SK_Chr_Marine_Medium`, the mesh and vault montage share
  `SK_Chr_Marine_Skeleton`, root motion path, lowest capsule bottom 10.0 cm above the crate top
  over 546 samples, landed 115.0 cm past the face).
- `-SRVaultCapture` with `-SRCoverSelfTest` saves a side-view sequence of the vault and idle:
  `Saved/VaultBefore.png`, `VaultStart.png`, `VaultEarly.png`, `VaultMid.png`, `VaultLate.png`,
  `VaultLanding.png` and `VaultIdle.png`. Visual check: mesh faces the vault direction, 1.85 m
  scale against the 110 cm crate, feet on the floor before and after, clean vault pose flow,
  and neutral standing pose at landing and idle.
- `Scripts/run_net_cover_test.ps1` checks the server and client vault path and landing. On
  both client copies (the other player's copy and the client's own copy) it also checks the
  vault animation: the played clip is `AS_Vault` (started through `AM_Vault`), the play count
  goes from 0 to 1 for the one vault, the clip plays during the arc, and it stops at the arc
  end and stays stopped after a settle window.
- Latest full two-player run (`Saved/CoverVaultAnimAllFourRun.txt`, all four cases, no loss):
  - Normal dash: server **22/22 PASS**, client **43/43 PASS**.
  - Blocker dropped mid-dash: server **24/24 PASS**, client **46/46 PASS**.
  - Ramp and step on the dash line: server **24/24 PASS**, client **44/44 PASS**.
  - Blocker on the client's side only: server **23/23 PASS**, client **46/46 PASS**.
  - In all four cases both client copies played `AS_Vault` via `AM_Vault` with play count
    0 to 1 for the 0.80 s arc and stopped 0.03 to 0.06 s after the arc end, with no playback
    after the settle window.
  - Every case logged `AM_Vault root motion path` with cover overlap range `0.05..0.95`, the
    host vault path sampled at 32.1 to 35.5 cm max step, the client's own vault arc at 23.8 to
    88.6 cm max step (limit 100 cm), and the landing agreed within 0.1 cm against the
    25 cm limit.
- `Docs/ProductionPlan.md` records the asset paths and timing.
