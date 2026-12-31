#pragma once

#include "CoreMinimal.h"
#include "Engine/DeveloperSettings.h"
#include "SRTypes.h"
#include "SRTunables.generated.h"

/**
 * Every feel and balance value of the vertical slice.
 * Edit in Project Settings > Game > Aetherwake Empires, or directly in Config/DefaultGame.ini.
 */
UCLASS(Config = Game, DefaultConfig, meta = (DisplayName = "Aetherwake Empires"))
class AETHERWAKEEMPIRES_API USRTunables : public UDeveloperSettings
{
	GENERATED_BODY()

public:
	USRTunables();

	static const USRTunables& Get();

	// ---------------------------------------------------------------- Movement
	UPROPERTY(Config, EditAnywhere, Category = "Movement")
	float WalkSpeed = 430.0f;

	UPROPERTY(Config, EditAnywhere, Category = "Movement")
	float SprintSpeed = 720.0f;

	UPROPERTY(Config, EditAnywhere, Category = "Movement")
	float CrouchSpeed = 250.0f;

	// Stride speed of the upright walk clip (AM_Walk_<Family>) at its fixed Walk play rate, in
	// cm/s. AM_Walk_Rifle measures about 150 cm/s at the 0.9 rate in the live cover motion check
	// (planted foot bone travel against the body over the stance). Crouched walking and aimed
	// walking play that clip, so they scale the Walk rate by the walking ground speed over this
	// stride speed; plain upright walking keeps the fixed rate.
	UPROPERTY(Config, EditAnywhere, Category = "Movement")
	float WalkClipStride = 150.0f;

	/** Fixed-rate Heavy body animation multiplier. Scaled walk rates already slow with Heavy speed. */
	UPROPERTY(Config, EditAnywhere, Category = "Movement")
	float HeavyAnimationRateScale = 0.88f;

	UPROPERTY(Config, EditAnywhere, Category = "Movement")
	float RoadieRunFovPenalty = 7.0f;

	UPROPERTY(Config, EditAnywhere, Category = "Movement")
	float SlideSpeed = 980.0f;

	UPROPERTY(Config, EditAnywhere, Category = "Movement")
	float SlideDuration = 0.45f;

	UPROPERTY(Config, EditAnywhere, Category = "Movement")
	float SlideBrakingFriction = 0.6f;

	UPROPERTY(Config, EditAnywhere, Category = "Movement")
	float SlideCooldown = 0.35f;

	UPROPERTY(Config, EditAnywhere, Category = "Movement")
	float RollImpulse = 650.0f;

	UPROPERTY(Config, EditAnywhere, Category = "Movement")
	float RollUpImpulse = 150.0f;

	UPROPERTY(Config, EditAnywhere, Category = "Movement")
	float RollCooldown = 0.7f;

	// ------------------------------------------------------------------- Cover
	UPROPERTY(Config, EditAnywhere, Category = "Cover")
	float CoverProbeDistance = 130.0f;

	UPROPERTY(Config, EditAnywhere, Category = "Cover")
	float CoverProbeHeight = 55.0f;

	UPROPERTY(Config, EditAnywhere, Category = "Cover")
	float CoverSearchRadius = 260.0f;

	UPROPERTY(Config, EditAnywhere, Category = "Cover")
	float LowCoverMaxHeight = 115.0f;

	UPROPERTY(Config, EditAnywhere, Category = "Cover")
	float HighCoverMaxHeight = 225.0f;

	/** Extra stand-back distance from a wall so the low-ready weapon stays behind the face. */
	UPROPERTY(Config, EditAnywhere, Category = "Cover")
	float TallCoverStandBack = 60.0f;

	/** Medium cover up to this height uses the raised standing hold: the Marine stands at the
	 *  wall and holds the weapon over the rim. High cover blocks fire over the top in every
	 *  stance, so the trigger opens only after a lean past the side edge; taller walls keep
	 *  the low-ready crouch behind the face and also block fire. */
	UPROPERTY(Config, EditAnywhere, Category = "Cover")
	float TallCoverAimMaxHeight = 150.0f;

	/** Rim clearance rule for the raised standing hold: the top of the weapon box must sit at
	 *  least this far above the cover rim. The live stance check and the hold capture share it. */
	UPROPERTY(Config, EditAnywhere, Category = "Cover")
	float TallCoverRimClearance = 12.0f;

	UPROPERTY(Config, EditAnywhere, Category = "Cover")
	float VaultMaxHeight = 130.0f;

	/** Time the scripted vault takes from lift-off to landing. */
	UPROPERTY(Config, EditAnywhere, Category = "Cover")
	float VaultDuration = 0.55f;

	/** Extra gap between the capsule bottom and the cover top during a vault. */
	UPROPERTY(Config, EditAnywhere, Category = "Cover")
	float VaultClearance = 10.0f;

	UPROPERTY(Config, EditAnywhere, Category = "Cover")
	float CoverSnapOffset = 10.0f;

	UPROPERTY(Config, EditAnywhere, Category = "Cover")
	float CoverSlotSpacing = 120.0f;

	UPROPERTY(Config, EditAnywhere, Category = "Cover")
	float LeanCameraOffset = 48.0f;

	UPROPERTY(Config, EditAnywhere, Category = "Cover")
	float LeanSpeed = 9.0f;

	UPROPERTY(Config, EditAnywhere, Category = "Cover")
	float CoverSlideSpeed = 180.0f;

	/** How fast the slide speeds up and slows down, in cm/s per second. Lower is softer. */
	UPROPERTY(Config, EditAnywhere, Category = "Cover")
	float CoverSlideAccel = 600.0f;

	UPROPERTY(Config, EditAnywhere, Category = "Cover")
	float CoverToCoverRange = 700.0f;

	/** Speed of the scripted cover-to-cover dash. */
	UPROPERTY(Config, EditAnywhere, Category = "Cover")
	float CoverToCoverSpeed = 430.0f;

	/** Cover normal must point within this cone of the approach direction to be usable. */
	UPROPERTY(Config, EditAnywhere, Category = "Cover")
	float CoverMaxApproachAngle = 70.0f;

	// ------------------------------------------------------------------ Weapon
	UPROPERTY(Config, EditAnywhere, Category = "Weapon")
	float RifleDamage = 22.0f;

	UPROPERTY(Config, EditAnywhere, Category = "Weapon")
	float RifleRoundsPerMinute = 600.0f;

	UPROPERTY(Config, EditAnywhere, Category = "Weapon")
	int32 RifleMagazineSize = 30;

	UPROPERTY(Config, EditAnywhere, Category = "Weapon")
	float RifleReloadTime = 2.1f;

	UPROPERTY(Config, EditAnywhere, Category = "Weapon")
	float RifleSpreadDegrees = 1.4f;

	UPROPERTY(Config, EditAnywhere, Category = "Weapon")
	float RifleRange = 12000.0f;

	/** Spread in degrees while aiming down sights. */
	UPROPERTY(Config, EditAnywhere, Category = "Weapon")
	float RifleAimSpreadDegrees = 0.35f;

	/** Extra spread added by each shot, in degrees. */
	UPROPERTY(Config, EditAnywhere, Category = "Weapon")
	float SpreadBloomPerShot = 0.22f;

	/** Highest extra spread from bloom, in degrees. */
	UPROPERTY(Config, EditAnywhere, Category = "Weapon")
	float SpreadBloomMax = 2.0f;

	/** Bloom removed per second after the firing stops, in degrees. */
	UPROPERTY(Config, EditAnywhere, Category = "Weapon")
	float SpreadBloomRecovery = 0.9f;

	/** Upward aim kick per shot, in degrees. */
	UPROPERTY(Config, EditAnywhere, Category = "Weapon")
	float RecoilPitchDegrees = 0.5f;

	/** Largest horizontal aim kick per shot, in degrees. */
	UPROPERTY(Config, EditAnywhere, Category = "Weapon")
	float RecoilYawDegrees = 0.22f;

	/** Recoil and shake multiplier while aiming down sights. */
	UPROPERTY(Config, EditAnywhere, Category = "Weapon")
	float AimRecoilScale = 0.55f;

	/** Camera shake strength per shot. */
	UPROPERTY(Config, EditAnywhere, Category = "Weapon")
	float FireShakeScale = 0.6f;

	// ------------------------------------------------------------ Plasma family
	UPROPERTY(Config, EditAnywhere, Category = "Weapon")
	float PlasmaDamage = 90.0f;

	UPROPERTY(Config, EditAnywhere, Category = "Weapon")
	float PlasmaRoundsPerMinute = 120.0f;

	UPROPERTY(Config, EditAnywhere, Category = "Weapon")
	int32 PlasmaMagazineSize = 4;

	UPROPERTY(Config, EditAnywhere, Category = "Weapon")
	float PlasmaReloadTime = 2.2f;

	UPROPERTY(Config, EditAnywhere, Category = "Weapon")
	float PlasmaSpreadDegrees = 1.0f;

	/** A slower bolt than the first family, so the flight is visible. */
	UPROPERTY(Config, EditAnywhere, Category = "Weapon")
	float PlasmaProjectileSpeed = 3200.0f;

	/** Seconds a tracer stays visible. */
	UPROPERTY(Config, EditAnywhere, Category = "Weapon")
	float TracerLifeSeconds = 0.06f;

	/** Seconds an impact flash stays visible. */
	UPROPERTY(Config, EditAnywhere, Category = "Weapon")
	float ImpactLifeSeconds = 0.12f;

	/** Brightness of the impact flash light. */
	UPROPERTY(Config, EditAnywhere, Category = "Weapon")
	float ImpactLightIntensity = 6000.0f;

	/** Seconds the hit marker stays on the HUD. */
	UPROPERTY(Config, EditAnywhere, Category = "Weapon")
	float HitMarkerSeconds = 0.12f;

	/** Fraction of the reload time at which the perfect window opens. */
	UPROPERTY(Config, EditAnywhere, Category = "Weapon")
	float ActiveReloadWindowOpen = 0.45f;

	/** Width of the perfect window in seconds. */
	UPROPERTY(Config, EditAnywhere, Category = "Weapon")
	float ActiveReloadWindowWidth = 0.12f;

	UPROPERTY(Config, EditAnywhere, Category = "Weapon")
	float ActiveReloadPerfectReloadScale = 0.55f;

	UPROPERTY(Config, EditAnywhere, Category = "Weapon")
	float ActiveReloadPerfectDamageBonus = 1.25f;

	/** Extra reload time when the active reload is missed. */
	UPROPERTY(Config, EditAnywhere, Category = "Weapon")
	float ActiveReloadMissPenalty = 0.4f;

	// -------------------------------------------------- Projectile weapon family
	/** Flight speed of a projectile bolt, in cm per second. */
	UPROPERTY(Config, EditAnywhere, Category = "Weapon")
	float ProjectileSpeed = 6500.0f;

	UPROPERTY(Config, EditAnywhere, Category = "Weapon")
	float ProjectileDamage = 55.0f;

	UPROPERTY(Config, EditAnywhere, Category = "Weapon")
	float ProjectileRoundsPerMinute = 240.0f;

	UPROPERTY(Config, EditAnywhere, Category = "Weapon")
	int32 ProjectileMagazineSize = 16;

	UPROPERTY(Config, EditAnywhere, Category = "Weapon")
	float ProjectileReloadTime = 2.4f;

	UPROPERTY(Config, EditAnywhere, Category = "Weapon")
	float ProjectileSpreadDegrees = 1.8f;

	// ---------------------------------------------------------------- Grenades
	UPROPERTY(Config, EditAnywhere, Category = "Grenades")
	float GrenadeFuse = 2.2f;

	UPROPERTY(Config, EditAnywhere, Category = "Grenades")
	float GrenadeRadius = 320.0f;

	UPROPERTY(Config, EditAnywhere, Category = "Grenades")
	float GrenadeDamage = 90.0f;

	UPROPERTY(Config, EditAnywhere, Category = "Grenades")
	float GrenadeThrowSpeed = 1500.0f;

	UPROPERTY(Config, EditAnywhere, Category = "Grenades")
	float SmokeVisionRadius = 300.0f;

	// --------------------------------------------------------------- AI Hearing
	/** World radius in centimeters that a gunshot noise can reach. */
	UPROPERTY(Config, EditAnywhere, Category = "AI")
	float GunshotNoiseRadius = 3000.0f;

	/** World radius in centimeters that a grenade explosion noise can reach. */
	UPROPERTY(Config, EditAnywhere, Category = "AI")
	float GrenadeNoiseRadius = 5000.0f;

	// ------------------------------------------------------------------ Player
	UPROPERTY(Config, EditAnywhere, Category = "Player")
	float MaxHealth = 200.0f;

	/** Index into LoadoutPresets used when the map starts without a pre-deploy choice. */
	UPROPERTY(Config, EditAnywhere, Category = "Player")
	int32 DefaultLoadoutPreset = 1;

	// --------------------------------------------------------------- Progression
	/** XP granted to each connected Marine when a Robot Alien encounter clears. */
	UPROPERTY(Config, EditAnywhere, Category = "Progression")
	int32 EncounterClearExperience = 150;

	/** Currency granted to each connected Marine when a Robot Alien encounter clears. */
	UPROPERTY(Config, EditAnywhere, Category = "Progression")
	int32 EncounterClearCurrency = 60;

	/** Camera shake scale on each Heavy armor footstep while moving. Zero turns it off. */
	UPROPERTY(Config, EditAnywhere, Category = "Player")
	float HeavyFootstepShakeScale = 2.5f;

	UPROPERTY(Config, EditAnywhere, Category = "Player")
	float CameraArmLength = 240.0f;

	UPROPERTY(Config, EditAnywhere, Category = "Player")
	float CameraHeightOffset = 60.0f;

	/** Shoulder camera side offset for the normal third-person view, in cm. */
	UPROPERTY(Config, EditAnywhere, Category = "Player")
	float CameraSideOffset = 90.0f;

	UPROPERTY(Config, EditAnywhere, Category = "Player")
	float BaseFov = 90.0f;

	/** Field of view while aiming down sights. */
	UPROPERTY(Config, EditAnywhere, Category = "Player")
	float AimFov = 65.0f;

	/** Camera boom length while aiming. */
	UPROPERTY(Config, EditAnywhere, Category = "Player")
	float AimCameraArmLength = 150.0f;

	/** Camera side offset while aiming, in cm. */
	UPROPERTY(Config, EditAnywhere, Category = "Player")
	float AimCameraSideOffset = 80.0f;

	/** Interpolation speed for the aim camera and field of view. */
	UPROPERTY(Config, EditAnywhere, Category = "Player")
	float AimInterpSpeed = 12.0f;

	/** Walk speed multiplier while aiming. */
	UPROPERTY(Config, EditAnywhere, Category = "Player")
	float AimSpeedScale = 0.65f;

	// ---------------------------------------------------------------- Flashlight
	/** Brightness of the helmet flashlight cone. */
	UPROPERTY(Config, EditAnywhere, Category = "Flashlight")
	float FlashlightIntensity = 90000.0f;

	/** Reach of the helmet flashlight cone, in cm. */
	UPROPERTY(Config, EditAnywhere, Category = "Flashlight")
	float FlashlightRangeCm = 2400.0f;

	/** Narrow bright core of the flashlight cone, in degrees. */
	UPROPERTY(Config, EditAnywhere, Category = "Flashlight")
	float FlashlightInnerConeDegrees = 12.0f;

	/** Outer edge of the flashlight cone, in degrees. */
	UPROPERTY(Config, EditAnywhere, Category = "Flashlight")
	float FlashlightOuterConeDegrees = 30.0f;

	/** Seconds one battery lasts while the flashlight is on. */
	UPROPERTY(Config, EditAnywhere, Category = "Flashlight")
	float FlashlightBatteryLifeSeconds = 90.0f;

	/** Most spare batteries a Marine can carry. */
	UPROPERTY(Config, EditAnywhere, Category = "Flashlight")
	int32 FlashlightMaxSpareBatteries = 4;

	// ------------------------------------------------------------------ Loadout
	UPROPERTY(Config, EditAnywhere, Category = "Loadout")
	TArray<FSRLoadoutPreset> LoadoutPresets;

	/** Config-safe preset lookup with a built-in fallback so the game always starts. */
	static FSRLoadoutPreset GetPreset(int32 Index);

	/** Built-in presets used when the config array is empty. */
	static const TArray<FSRLoadoutPreset>& GetBuiltInPresets();

	UFUNCTION(BlueprintPure, Category = "Loadout")
	static int32 GetPresetCount();
};
