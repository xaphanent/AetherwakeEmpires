# Live held-weapon pose capture for the Pistol, Rifle, Shotgun and Sniper families,
# run once per Marine armor tier, plus a line-up frame and one closeup frame of each
# of the nine enemy rigs. Saves, per tier:
#   Saved/WeaponHold_<Tier>_<Family>_Idle.png, _Locomotion.png, _Sprint.png, _HighCover.png,
#   _CoverCrouching.png, _TallCover.png, plus _IdleFront.png and _IdleSide.png (front and
#   right-side views of the idle hold) for Pistol, Shotgun and Sniper.
# The standing and sprint holds of Pistol (Weaver two-handed grip at chest height), Shotgun
# (two-handed across the chest) and Sniper (low across the body) are checked against
# their reference holds; the Rifle keeps the shared two-hand shoulder-line hold.
#   Saved/WeaponHoldCapture_<Tier>Report.txt
# and Saved/EnemyHold_AlienRobot_Pirate.png plus two frames per enemy rig: a three-quarter
# front view EnemyHold_<Rig>.png and a right-side view EnemyHold_<Rig>_Side.png, plus tight
# hand closeups of the Boss and Miniboss during AS_Combat_Stance:
# Saved/EnemyHands_AlienRobot_Boss_Front.png, _Side.png and the MiniBoss pair (the same
# enemy frames are written again by each tier run).
# Light uses preset light_recon, Medium uses line_marine and Heavy uses siege_breaker.
# Use -Tiers to limit the presets, for example -Tiers Medium,Heavy. Add -Headless to run the
# same checks with no window and no screenshot requests. Add -ForceLeanRetry to drop RMB+D
# on each family's first tall-cover lean attempt and check that the retry recovers.
# Add -ForcePostTapDrop to drop RMB+D right after the trigger tap and check that the
# post-tap lean retry recovers and fires.
param(
    [string]$Tiers = "Light,Medium,Heavy",
    [switch]$Headless,
    [switch]$ForceLeanRetry,
    [switch]$ForcePostTapDrop
)
$ProjectRoot = Split-Path -Parent $PSScriptRoot
$Cmd = "C:\Program Files\Epic Games\UE_5.8\Engine\Binaries\Win64\UnrealEditor-Cmd.exe"
$Project = Join-Path $ProjectRoot "AetherwakeEmpires.uproject"
$Map = "/Game/Maps/L_CoverTest"
$Presets = @(
    @{ Id = "light_recon"; Tier = "Light" },
    @{ Id = "line_marine"; Tier = "Medium" },
    @{ Id = "siege_breaker"; Tier = "Heavy" }
)
$Families = @("Pistol", "Rifle", "Shotgun", "Sniper")
$Shots = @("Idle", "Locomotion", "Sprint", "HighCover", "CoverCrouching", "TallCover")
$IdleViewFamilies = @("Pistol", "Shotgun", "Sniper")
$EnemyRigs = @("AlienRobot_Trooper", "AlienRobot_Marksman", "AlienRobot_Heavy", "AlienRobot_MiniBoss",
    "AlienRobot_Boss", "Pirate_Raider", "Pirate_Gunner", "Pirate_Brute", "Pirate_Captain")
$EnemyFrames = @("EnemyHold_AlienRobot_Pirate.png")
foreach ($Rig in $EnemyRigs) {
    $EnemyFrames += "EnemyHold_${Rig}.png"
    $EnemyFrames += "EnemyHold_${Rig}_Side.png"
}
foreach ($HandRig in @("AlienRobot_Boss", "AlienRobot_MiniBoss")) {
    $EnemyFrames += "EnemyHands_${HandRig}_Front.png"
    $EnemyFrames += "EnemyHands_${HandRig}_Side.png"
}
$WantedTiers = @($Tiers.Split(',') | ForEach-Object { $_.Trim() } | Where-Object { $_ -ne "" })
$RenderArgs = if ($Headless) { @("-nullrhi") } else { @("-windowed", "-ResX=1280", "-ResY=720") }
$AllOk = $true

foreach ($Preset in $Presets) {
    $Tier = $Preset.Tier
    if ($WantedTiers -notcontains $Tier) { continue }
    $Log = Join-Path $ProjectRoot "Saved\Logs\WeaponHoldCapture_$Tier.log"
    $Report = Join-Path $ProjectRoot "Saved\WeaponHoldCapture_${Tier}Report.txt"
    Remove-Item $Report -ErrorAction SilentlyContinue
    if (-not $Headless) {
        foreach ($Family in $Families) {
            foreach ($Shot in $Shots) {
                Remove-Item (Join-Path $ProjectRoot "Saved\WeaponHold_${Tier}_${Family}_${Shot}.png") -ErrorAction SilentlyContinue
            }
        }
        foreach ($Family in $IdleViewFamilies) {
            Remove-Item (Join-Path $ProjectRoot "Saved\WeaponHold_${Tier}_${Family}_IdleFront.png") -ErrorAction SilentlyContinue
            Remove-Item (Join-Path $ProjectRoot "Saved\WeaponHold_${Tier}_${Family}_IdleSide.png") -ErrorAction SilentlyContinue
        }
        foreach ($Frame in $EnemyFrames) {
            Remove-Item (Join-Path $ProjectRoot "Saved\$Frame") -ErrorAction SilentlyContinue
        }
    }

    Write-Host "=== Weapon hold capture: $Tier ($($Preset.Id)) $(if ($Headless) { '[headless]' } else { '[windowed screenshots]' }) ==="
    $CaptureArgs = @(
        "`"$Project`"", "`"$Map`"", "-game"
    ) + $RenderArgs + @(
        "-SRWeaponHoldCapture", "-SRLoadoutPreset=$($Preset.Id)", "-log", "-abslog=`"$Log`""
    )
    if ($Headless) {
        $CaptureArgs += "-SRWeaponHoldHeadless"
    }
    if ($ForceLeanRetry) {
        $CaptureArgs += "-SRWeaponHoldForceLeanRetry"
    }
    if ($ForcePostTapDrop) {
        $CaptureArgs += "-SRWeaponHoldForcePostTapDrop"
    }
    & $Cmd @CaptureArgs
    $RunExit = $LASTEXITCODE
    Write-Host "run exit: $RunExit"
    if ($RunExit -ne 0) { $AllOk = $false }
    if (Test-Path $Report) {
        Get-Content $Report
        if (-not ((Get-Content $Report -Raw) -match "RESULT: PASS")) { $AllOk = $false }
    } else {
        Write-Host "no report written for $Tier"
        $AllOk = $false
    }
    if ($Headless) {
        Write-Host "headless mode: screenshots skipped"
    } else {
        foreach ($Family in $Families) {
            foreach ($Shot in $Shots) {
                $File = Join-Path $ProjectRoot "Saved\WeaponHold_${Tier}_${Family}_${Shot}.png"
                if (Test-Path $File) { Write-Host "frame saved: $File" } else { Write-Host "frame missing: $File" }
            }
        }
        foreach ($Family in $IdleViewFamilies) {
            $File = Join-Path $ProjectRoot "Saved\WeaponHold_${Tier}_${Family}_IdleFront.png"
            if (Test-Path $File) { Write-Host "frame saved: $File" } else { Write-Host "frame missing: $File" }
            $File = Join-Path $ProjectRoot "Saved\WeaponHold_${Tier}_${Family}_IdleSide.png"
            if (Test-Path $File) { Write-Host "frame saved: $File" } else { Write-Host "frame missing: $File" }
        }
        if ($Tier -eq $WantedTiers[0]) {
            foreach ($Frame in $EnemyFrames) {
                $File = Join-Path $ProjectRoot "Saved\$Frame"
                if (Test-Path $File) { Write-Host "frame saved: $File" } else { Write-Host "frame missing: $File" }
            }
        }
    }
    Write-Host ""
}
if (-not $AllOk) { exit 1 }
exit 0
