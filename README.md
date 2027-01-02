# Aetherwake Empires

Run the commands below in PowerShell from the project root.

## Clean checkout checks

The checks need the project `Content/` folder on disk. This includes the tracked maps (`/Game/Maps/L_Sector`, `/Game/Maps/L_CoverTest` and `/Game/Maps/L_Station`), character meshes and materials, and station, environment, and weapon assets. The environment kit, cover, planet, station biome, and ReactorRoom assets are tracked, including their `Content/Materials/MI_SM_Env_*` materials. Some content prerequisites stay untracked in Git:

- `Content/AI/`
- the untracked Drone mesh and texture under `Content/Characters/AlienRobots/`, plus `Content/Materials/MI_SM_Chr_AlienRobot_Drone.uasset`
- `Content/Characters/MarineArmor/`
- `Content/KuboldTest/`
- `Content/Maps/L_AssetImportTest.umap`

A clean Git checkout without those assets cannot run the checks that use them. Copy the full `Content/` folder from the main project, or import the missing assets, before you build and run those checks.

The small runtime files that the checks need are tracked in Git: `Config/DefaultEngine.ini`, `Config/DefaultGame.ini`, `Config/DefaultInput.ini`, `Config/DefaultEditor.ini`, `Scripts/marine_customization_manifest.json`, `Scripts/asset_manifest.json`, and the `Scripts/run_*.ps1` scripts. Keep these files in the checkout.

### Impact, cover stance, and station cover checks

These three checks need no untracked runtime config or Content file.

- **Runtime config:** no untracked file is required. Keep the tracked `Config/DefaultEngine.ini`, `Config/DefaultGame.ini`, `Config/DefaultInput.ini`, `Config/DefaultEditor.ini`, `Scripts/marine_customization_manifest.json`, and `Scripts/asset_manifest.json`.
- **Content:** no untracked file is required. Keep the tracked maps `Content/Maps/L_Sector.umap`, `Content/Maps/L_Station.umap` and `Content/Maps/L_CoverTest.umap`, the tracked station kit, prop, and `SM_Env_Biome_Reactor` assets, the tracked Marine meshes, materials, and animations, `Content/Materials/M_BulletImpact.uasset`, and the tracked AlienTrooper enemy assets.

The untracked assets listed above are not needed by these three checks.

## GitHub Actions clean-checkout workflow

`.github/workflows/verify-clean-checkout.yml` runs the clean-checkout script on every push to `master` and by manual `workflow_dispatch`. The job runs on a self-hosted Windows runner with the `self-hosted` and `windows` labels.

The runner needs:

- Windows with PowerShell and Git, including Git worktree support and the Git LFS command line tool installed and on `PATH`. The workflow checkout uses `actions/checkout@v4` with `lfs: true`, so it installs LFS hooks locally and fetches the tracked LFS assets for that job.
- Unreal Engine 5.8 installed at `C:\Program Files\Epic Games\UE_5.8`, with the project's tracked `Content/` and `Config/` files available after checkout.
- C++ compiler toolchain and Windows SDK: Visual Studio with the Desktop development with C++ workload, the MSVC compiler, and a Windows 10/11 SDK. The job builds `AetherwakeEmpiresEditor Win64 Development` with UnrealBuildTool, so the runner must have this toolchain installed and discoverable.
- Enough free disk space for the checkout, editor build, and temporary worktree, plus write access to the Windows temp folder.
- Network access to GitHub so `actions/checkout@v4` and `actions/upload-artifact@v4` can work.

The workflow uses the default single-commit checkout and enables Git LFS (`lfs: true`) so the tracked large assets are fetched before the build. A passing run exits 0. A failed run keeps the `ae-verify-*\logs` folder and uploads it as the `clean-checkout-logs` artifact. The job timeout is 90 minutes; a normal run takes about 9 minutes.

The boss and co-op network runners accept `-LagMs`, `-HostLagMs`, `-LossPct`, and `-HostLossPct` for simulated latency and packet loss tests.

## M5 Marine progression and loadout

The saved Marine profile is `Saved/MarineProfile.txt`. It stores the loadout choice, unlocks, XP, rank, skill points, purchased skill ranks, and credits. The pre-deploy screen opens when a mission starts, after the Marine restores its saved loadout. Keys: `J` armor, `L` palette, `N` outfit, `M` weapon, `P` confirm, `F1`/`F2` skill select/buy, `F3`/`F4` Quartermaster select/buy, `H` open or close.

Missions grant XP and credits on a Robot Alien encounter clear. New ranks grant one skill point. The skill tree has Vitality (`+25` maximum hull per rank), Conditioning (`+5%` move speed, needs Vitality 1), Firepower (`+8%` weapon damage), and Scavenger (`+15%` mission credits, needs Firepower 1). The Quartermaster sells non-starter catalog weapons and non-starter in-game palettes for credits. IAP palettes are not sold for credits. Purchases and loadout changes save at once and return on the next Marine spawn.

`Scripts/run_utility_selftest.ps1` checks the profile, loadout, skill tree, Quartermaster, and save/load behavior. Latest run: **PASS (114 checks, 0 failed)**.

`Scripts/run_loadout_restart_test.ps1` saves a non-default Marine loadout, starts a fresh mission session on `L_Station`, and checks that the pre-deploy screen opens with the saved armor, outfit, palette, and weapon instead of the default loadout. It runs in clean-checkout verification.

## Sector map (M6 start)

The default game map is `/Game/Maps/L_Sector`. It is a minimal sector hub with two selectable stations. Press `Left` / `Right` to select a station, `Enter` to deploy, and `H` to open or close the pre-deploy loadout. The HUD shows one quest, `Clear the Relay Station`. Each generated station room holds one objective tied to its room type: Bridge command uplink, Engineering power, Medical supplies, Hangar airlock, Barracks lockers, Cargo manifest, Armory cache, Galley stores, or Reactor stabilization. Walk to its beacon and press `E` to complete it. The mission needs all room objectives and a cleared Robot Alien encounter, then returns to `L_Sector` after 1.5 s. Both station choices open `L_Station`; K-7 uses the derelict station style and K-9 uses the corporate style.

Rebuild the sector map asset:

```powershell
.\Scripts\build_sector_level.ps1
```

Run the headless sector flow check:

```powershell
.\Scripts\run_sector_flow_test.ps1
```

The check also starts a live MiniBoss fight on the returned `L_Sector` map and verifies the Acid Pool HUD warning, the floor danger marker, and the impact damage.

Run the `L_Station` Acid Pool marker timing check:

```powershell
.\Scripts\run_acid_pool_timing_test.ps1
```

It starts a real MiniBoss on `L_Station`, closes the pre-deploy screen, and waits for the marker prewarm. It checks the default 1.1 s Acid Pool warning, the HUD cue, the floor marker at the warning start and through the warning, and that green marker pixels render in a camera-view probe by 0.95 s remaining. It also checks that the impact damages the Marine and clears the marker. The runner starts a window at 2560x1080 by default; use `-ResX` and `-ResY` to change the window size. It writes `Saved/AcidPoolTimingReport.txt` and the warning frames `Saved/AcidStationTiming_01_Start.png` and `Saved/AcidStationTiming_02_Mid.png`. Clean-checkout verification runs this check.

Run the two-player co-op sector flow check:

```powershell
.\Scripts\run_net_sector_flow_test.ps1
```

It starts a listen host on `L_Sector` and one real client. Both travel to `L_Station`, complete the mission, and return to `L_Sector`. It writes `Saved/NetSectorFlowHostReport.txt` and `Saved/NetSectorFlowClientReport.txt`. Clean-checkout verification runs this check.

## Station map

The station map is `/Game/Maps/L_Station`. The map holds one station generator and one PlayerStart.

At BeginPlay, the generator builds seed 100 into the empty map. It creates rooms, corridors, doors, cover, floors, walls, ceilings, and ceiling point lights. The PlayerStart is in the Bridge at `V(X=-1000, Y=-1000, Z=110)`.

Play the station map in a window:

```powershell
.\Scripts\run_editor.ps1 -Map "/Game/Maps/L_Station"
```

Open the Unreal editor on `/Game/Maps/L_Station` from PowerShell, Command Prompt, or an Explorer double-click:

```powershell
.\Scripts\run_unreal.ps1 editor
.\Scripts\run_unreal.cmd editor
```

Play the map from PowerShell:

```powershell
.\Scripts\run_unreal.ps1 game
```

From Command Prompt:

```powershell
.\Scripts\run_unreal.cmd game
```

From Git Bash, start Unreal with `Scripts/run_unreal.sh`:

```bash
Scripts/run_unreal.sh game     # play /Game/Maps/L_Station
Scripts/run_unreal.sh editor   # open the editor on /Game/Maps/L_Station
```

Do not type a `/Game/...` map on a Git Bash command line directly. Git Bash changes it into a Windows path
under its own folder, and Unreal then reports that the map could not be found. Use one of the launchers
above, or disable that rewrite with `MSYS2_ARG_CONV_EXCL='*'` before the Unreal command.

Rebuild the map asset after a seed or start change:

```powershell
& "C:\Program Files\Epic Games\UE_5.8\Engine\Binaries\Win64\UnrealEditor-Cmd.exe" .\AetherwakeEmpires.uproject -run=pythonscript -script="Scripts/Python/build_station_level.py"
```

## Station walk test

`Scripts/run_station_walk_test.ps1` runs the station walk check on `L_Station`. It checks that the Marine starts in the Bridge with a level control rotation and the third-person camera at arm's length, walks to the Hangar, walks the Medical-Bridge corridor from door to door, and fires one projectile bolt down the corridor. It writes `Saved/StationWalkReport.txt`.

Run the check:

```powershell
.\Scripts\run_station_walk_test.ps1
```

## Station seed check

`Scripts/run_station_seeds.ps1` checks 100 station seeds (1 to 100). It checks that every seed has the Bridge, Engineering, Medical and Hangar rooms. It also checks the room layouts, cover, corridors, corridor walls and navigation paths. It builds the seed 100 station kit and checks that no wall blocks a door. It writes `Saved/StationSeedReport.txt`.

Run the check:

```powershell
.\Scripts\run_station_seeds.ps1
```

## Projectile self-test

`Scripts/run_projectile_selftest.ps1` runs the projectile self-test and writes `Saved/ProjectileTestReport.txt`.

Run the recoil yaw wrap mode:

```powershell
.\Scripts\run_projectile_selftest.ps1 -RecoilWrap
```

The `-RecoilWrap` switch adds `-SRRecoilWrapTest` and writes `Saved/RecoilWrapTestReport.txt` instead. This mode checks that `AddRecoil` wraps yaw when it crosses 0 degrees: 359 + 1.5 gives 0.50 raw, -1 - 1.5 gives -2.50 raw, and -1 + 1.5 gives 0.50 raw. Each check also checks that pitch adds 0.5 degrees. The mode then fires one real round with the control yaw near 359 and checks that the yaw stays wrapped near 0 instead of holding 359.5.

The saved report is PASS (4 checks, 0 failed). The fired shot uses 1 round, moves yaw from 359.00 to -0.94, and has a kick delta of 0.06 degrees against a 0.22 degree limit.

## Projectile aim check

The two-player projectile harness checks bolt launch and flight against the player's aim and the weapon spread cone. Each bolt must spawn within 5 cm of the eye line. The bolt starts and flies on the eye line. The recoil yaw wrap repro test also checks that its old and fixed shots spawn within 0.5 cm of the eye line. The check records the spawn offset from the eye line, the flight error at the aim point, and the aim deviation. In exact-aim mode, bolt 1 also has its own named check.

Run the default 250 ms two-player burst with shot logging:

```powershell
.\Scripts\run_net_projectile_test.ps1 -LagMs 250 -ShotLog
```

This runs the normal burst, the one-miss case, and the all-miss case in the default spread mode. The all-miss case is a **negative case**: the bolts must miss the board on purpose. Its checks expect no impact, flash, rock or health loss. No check expects a failure, and all checks pass: normal burst **host 25 of 25** and **client 20 of 20**; one-miss **host 19 of 19** and **client 12 of 12**; all-miss **host 19 of 19** and **client 12 of 12**. A failure in this case is a real regression. Add `-SkipMissOne -SkipMissAll` to run only the normal burst. The host report is `Saved/NetProjectileTestReport.txt`, and the client report is `Saved/NetProjectileObserveReport.txt`.

Run the 150 ms lossy exact-aim suite:

```powershell
.\Scripts\run_net_projectile_test.ps1 -LagMs 150 -LossPct 30 -HostLossPct 30 -ExactAim
```

At 150 ms client lag and 30% packet loss on both links, all three cases pass with `mode: spread off, exact-aim checks`: normal burst **host 31 of 31** and **client 20 of 20**; one-miss **host 25 of 25** and **client 12 of 12**; all-miss **host 24 of 24** and **client 12 of 12**. The one-miss run fired two client rounds, hit the board once and left the board at 45 health. The all-miss run fired three client rounds and left the board at 100 health. Exact-aim mode adds the exact-aim-only host checks and requires every bolt to follow the eye line and the press aim.

Run the forced rifle-miss negative self-test:

```powershell
.\Scripts\run_net_projectile_test.ps1 -RifleMiss
```

`-RifleMiss` runs only the normal burst with the client rifle aimed off the board by +30.0 degrees pitch and +20.0 degrees yaw. Both copies must fail only their rifle board damage check: host `rifle fire lowers board health on the server` and client `rifle fire lowers board health on the client`. The host detail must show `board health 100 to 100, alive yes`, `miss cause: forced off-board rifle aim`, and `board hits 0`. The client detail must start with `SHOT MISSED: forced off-board aim offset P=+30.0 Y=+20.0 deg;` and must include `board health stayed 100, alive yes`, `pitch 0.0`, `1 burst(s)`, the press aim versus the board aim, and the rifle ammo drop. The reports end in `RESULT: FAIL`, but the runner returns exit code `0` only when these are the only failures and the client detail matches. Any other failure, or missing client detail, returns `1`.

Run the focused rifle-miss regression:

```powershell
.\Scripts\run_net_projectile_riflemiss_regression.ps1 -LagMs 250
```

This script runs only `-RifleMiss`. It also checks that the host detail shows zero board hits, that the client log shows one rifle burst press and no second press or re-press, and that the forced-miss detail passes. It writes `Saved/NetProjectileRifleMissRegression.txt`. In the latest 250 ms run, exit code was `0`, host was `FAIL (25 checks, 1 failed)`, client was `FAIL (20 checks, 1 failed)`, and the summary row read `Exit 0`, `Host FAIL`, `Client FAIL`, `ShotMissedDetail PASS`, `BurstPresses 1`, `NoRetry PASS`. The client detail read `SHOT MISSED: forced off-board aim offset P=+30.0 Y=+20.0 deg; board health stayed 100, alive yes, pitch 0.0, 1 burst(s), no damage seen 0.87 s after release (1.07 s after press); rifle ammo 30 to 28; press aim P=25.13 Y=200.00 vs board aim P=-4.87 Y=180.00; client eye V(X=-700.00, Z=162.15); board V(X=-1900.00)`.

The normal burst passes **host 25 of 25** and **client 20 of 20** checks in the default spread mode, and **host 31 of 31** and **client 20 of 20** in exact-aim mode. The host checks cover the server's round count, bolts, impacts, board health, hit flash, rock, respawn, the host shot, the board dead-at-100 wait, the switch and the rifle. Exact-aim mode adds six host checks for the press-aim copy, the live host-shot aim and the eye-line launch and flight limits. The client checks cover its own burst, the host shot updates, the switch, the rifle and the board dead-at-100 wait.

The weapon always uses its real spread, bloom and recoil, and `GetSpreadDegrees` always reports the real spread value. By default the projectile harness uses the normal spread and spread-aware checks, and the reports show `mode: normal game spread, spread-aware checks`. Each bolt must spawn on the eye line and stay inside the weapon's spread cone. Pass `-ExactAim` (or `-NoSpread`) to turn spread off for the exact-aim checks, and the reports show `mode: spread off, exact-aim checks`.

The server freezes a remote client's press aim for every round of a burst. A release sends stop fire and clears the frozen aim. A new press starts a new burst with its own press aim. The host shot uses the live control aim.

## Projectile tests GitHub check

The `projectile-tests` GitHub check must be set as a required status check in branch protection before it can block merging.

## Utility Intelligence

Utility Intelligence scores every decision for every target, keeps the best target for each decision, and runs the highest scoring decision. It is not machine learning; it uses readable weights and curves.

- `USRUtilityProfile` holds the decisions and considerations. `/Game/AI/UT_DefaultProfile` is the default combat set: attack, finish target, take cover, flank, suppress, retreat, reload, advance, investigate noise, and hold position.
- Hearing: `ASREnemyCharacter::ReportNoise` sends a noise to every living enemy within the noise radius and its hearing range. Gunshots use `GunshotNoiseRadius` and grenade explosions use `GrenadeNoiseRadius`; both are tunables under AI Hearing. A heard noise sets `Context.HeardNoise` to 1 and the enemy picks the `investigate` decision, walks to the noise location, and clears the noise when it arrives within 120 cm or after 15 s. Hearing range follows the difficulty awareness multiplier.
- `USRUtilityBrainComponent` evaluates the profile and broadcasts the selected decision. `ASREnemyCharacter` owns this component and applies the selected action. Override `ExecuteUtilityDecision` in a Blueprint or subclass to play animations, shoot, or move.
- `USRUtilityPreviewAsset` is the Decision Making Preview. Open `/Game/AI/UT_DecisionPreview` in the editor, edit `Preview Context` or `Preview Targets`, and the Details panel updates the selected decision and ranked scores without Play Mode. Click `Refresh Preview` to run it again.
- Difficulty modes are `Easy`, `Medium`, `Hard`, and `Nightmare`. Each mode raises enemy health, armor, damage, accuracy, movement speed, and awareness range, and shortens the decision interval so the brain reacts faster. Edit values in Project Settings > Game > Utility Intelligence Difficulty or `Config/DefaultGame.ini`. Select a mode at runtime with `-SRDifficulty=Nightmare` (`East` is accepted as an alias for `Easy`).
- Advance and Suppress range rule: long range is always relative to awareness, not a fixed distance. `TargetDistance` is the target distance divided by `Context.MaxRange`, so a full-health enemy selects Advance above 57.1% of its awareness range and Suppress below it. With 4000 cm base awareness the crossover is 2286 cm in Medium, 1829 cm in Easy (3200 cm awareness), 2857 cm in Hard (5000 cm awareness), and 3429 cm in Nightmare (6000 cm awareness). A fixed 3000 cm target is long range in Easy, Medium, and Hard (Advance wins), but half of awareness in Nightmare (Suppress wins); Advance wins in Nightmare only beyond 3429 cm.

Run the self-test:

```powershell
.\Scripts\run_utility_selftest.ps1
```

In normal play, press `T` to spawn an enemy in front of the Marine and `Y` to cycle the enemy difficulty mode through Easy, Medium, Hard, and Nightmare. The HUD shows the active difficulty at the top right. New enemies spawn with the active mode, and changing the mode applies it to every existing enemy.

The report is `Saved/UtilityIntelligenceTestReport.txt`. The self-test also checks hearing: an out-of-range noise is ignored, in-range noise is heard and recorded, the brain selects Investigate, the enemy walks to the noise, clears the investigation on arrival, and returns to normal decisions. It also checks that a live enemy auto-selects Advance against a full-health Marine at long range, that fixed 3000 cm selects Advance in Easy, Medium, and Hard but Suppress in Nightmare, and that Advance, Take Cover, and Investigate route around live level cover. The self-test also covers saved boss memory, distinct MiniBoss and Boss attacks, safe spawns for every wave type, and co-op scaling. Latest run: **PASS (114 checks, 0 failed)**, Advance moved the enemy from 3100 cm to 2952 cm in 0.50 s. Rebuild the preview assets after changing their defaults:

```powershell
& "C:\Program Files\Epic Games\UE_5.8\Engine\Binaries\Win64\UnrealEditor-Cmd.exe" .\AetherwakeEmpires.uproject -run=pythonscript -script="Scripts/Python/build_utility_assets.py"
```
