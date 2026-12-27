#pragma once

#include "CoreMinimal.h"
#include "SRTypes.generated.h"

/** Combat sides. Different factions are hostile to each other. */
UENUM(BlueprintType)
enum class ESRFaction : uint8
{
	Marines UMETA(DisplayName = "Marines"),
	Pirates UMETA(DisplayName = "Pirates"),
	Aliens UMETA(DisplayName = "Aliens")
};

/** True when two factions can fight each other. */
FORCEINLINE bool SRFactionsAreHostile(ESRFaction A, ESRFaction B)
{
	return A != B;
}

/** Armor tiers chosen before every deploy. They change speed, protection and vault height. */
UENUM(BlueprintType)
enum class ESRArmorTier : uint8
{
	Light UMETA(DisplayName = "Light Armor"),
	Medium UMETA(DisplayName = "Medium Armor"),
	Heavy UMETA(DisplayName = "Heavy Armor")
};

/** Height class of a piece of cover. */
UENUM(BlueprintType)
enum class ESRCoverType : uint8
{
	None UMETA(DisplayName = "No Cover"),
	Low UMETA(DisplayName = "Low Cover"),
	High UMETA(DisplayName = "High Cover")
};

/** Where the Marine is in the cover state machine. */
UENUM(BlueprintType)
enum class ESRCoverState : uint8
{
	None UMETA(DisplayName = "Free"),
	Entering UMETA(DisplayName = "Entering Cover"),
	InCover UMETA(DisplayName = "In Cover"),
	Vaulting UMETA(DisplayName = "Vaulting"),
	CoverToCover UMETA(DisplayName = "Cover To Cover")
};

/** Grenade kinds. Smoke blocks vision but gives no physical cover. */
UENUM(BlueprintType)
enum class ESRGrenadeType : uint8
{
	Frag UMETA(DisplayName = "Frag"),
	Flashbang UMETA(DisplayName = "Flashbang"),
	Smoke UMETA(DisplayName = "Smoke")
};

/** Phases of the active reload timing game. */
UENUM(BlueprintType)
enum class ESRActiveReloadPhase : uint8
{
	Idle UMETA(DisplayName = "Idle"),
	Reloading UMETA(DisplayName = "Reloading"),
	WindowOpen UMETA(DisplayName = "Perfect Window Open"),
	Finished UMETA(DisplayName = "Finished")
};

/** Result of pressing reload again during an active reload. */
UENUM(BlueprintType)
enum class ESRActiveReloadResult : uint8
{
	None UMETA(DisplayName = "Ignored"),
	Perfect UMETA(DisplayName = "Perfect"),
	Miss UMETA(DisplayName = "Miss")
};

/** One armor profile. */
USTRUCT(BlueprintType)
struct FSRArmorProfile
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Armor")
	ESRArmorTier Tier = ESRArmorTier::Medium;

	/** Multiplier on walk, sprint and crouch speed. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Armor")
	float SpeedScale = 1.0f;

	/** 0 = no protection, 1 = ignore all damage. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Armor")
	float DamageResistance = 0.0f;

	/** Multiplier on the vault height limit. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Armor")
	float VaultHeightScale = 1.0f;
};

/** A pre-deploy loadout. Chosen before every deploy in the sector map. */
USTRUCT(BlueprintType)
struct FSRLoadoutPreset
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Loadout")
	FName PresetId = NAME_None;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Loadout")
	FString DisplayName;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Loadout")
	ESRArmorTier ArmorTier = ESRArmorTier::Medium;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Loadout")
	float SpeedScale = 1.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Loadout")
	float DamageResistance = 0.2f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Loadout")
	float VaultHeightScale = 1.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Loadout")
	int32 GrenadeCount = 3;

	/** Outfit ID from Scripts/marine_customization_manifest.json, for example marine_armor_light. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Customization")
	FName OutfitId = NAME_None;

	/** Default palette ID for this preset. Empty means the starter palette. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Customization")
	FName PaletteId = NAME_None;
};

/** Weapon family, used for handling animations and sound profiles. */
UENUM(BlueprintType)
enum class ESRWeaponFamily : uint8
{
	Pistol UMETA(DisplayName = "Pistol"),
	Rifle UMETA(DisplayName = "Rifle"),
	Shotgun UMETA(DisplayName = "Shotgun"),
	Sniper UMETA(DisplayName = "Sniper")
};

/** The six modular weapon part slots. */
UENUM(BlueprintType)
enum class ESRWeaponModSlot : uint8
{
	Barrel UMETA(DisplayName = "Barrel"),
	Optic UMETA(DisplayName = "Optic"),
	Magazine UMETA(DisplayName = "Magazine"),
	StockGrip UMETA(DisplayName = "Stock / Grip"),
	Muzzle UMETA(DisplayName = "Muzzle"),
	ReceiverCore UMETA(DisplayName = "Receiver / Core"),
	Count UMETA(DisplayName = "Slot Count")
};

/** Part rarity. Rarity sets scrap value and mod strength. */
UENUM(BlueprintType)
enum class ESRPartRarity : uint8
{
	Common UMETA(DisplayName = "Common"),
	Uncommon UMETA(DisplayName = "Uncommon"),
	Rare UMETA(DisplayName = "Rare"),
	Epic UMETA(DisplayName = "Epic"),
	Legendary UMETA(DisplayName = "Legendary")
};

/** Poses driven while a weapon is held. */
UENUM(BlueprintType)
enum class ESRWeaponHeldPose : uint8
{
	Idle UMETA(DisplayName = "Idle"),
	LocomotionWalk UMETA(DisplayName = "Walk"),
	LocomotionRun UMETA(DisplayName = "Run"),
	LocomotionSprint UMETA(DisplayName = "Sprint"),
	CoverCrouching UMETA(DisplayName = "Cover Crouching"),
	CoverStanding UMETA(DisplayName = "Cover Standing"),
	Reloading UMETA(DisplayName = "Reloading"),
	Aiming UMETA(DisplayName = "Aiming")
};

/** Data for one weapon family. */
USTRUCT(BlueprintType)
struct FSRWeaponStats
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Weapon")
	FName WeaponId = TEXT("rifle_standard");

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Weapon")
	float Damage = 22.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Weapon")
	float RoundsPerMinute = 600.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Weapon")
	int32 MagazineSize = 30;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Weapon")
	float ReloadTime = 2.1f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Weapon")
	float SpreadDegrees = 1.4f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Weapon")
	float Range = 12000.0f;

	/** True = instant trace. False = spawned projectile (added with the next weapon family). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Weapon")
	bool bHitscan = true;

	/** Base accuracy 0..1 from the weapon design document. Spread is derived from it. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Weapon")
	float Accuracy = 0.82f;

	/** Noise radius in meters. AI inside this radius can hear the shot. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Weapon")
	float NoiseMeters = 30.0f;

	/** Number of pellets or projectiles fired per trigger pull. Shotguns use 8. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Weapon")
	int32 Pellets = 1;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Weapon")
	ESRArmorTier WeaponClass = ESRArmorTier::Medium;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Weapon")
	ESRWeaponFamily WeaponFamily = ESRWeaponFamily::Rifle;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Weapon")
	bool bAutomatic = true;

	/** Fraction of enemy armor resistance ignored by this weapon. 0.15 = 15%. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Weapon")
	float ArmorPenetrationPercent = 0.0f;

	/** Chance that a consecutive hit deals bonus damage. Granted by a Legendary receiver. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Weapon")
	float ConsecutiveBonusChance = 0.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Weapon")
	float ConsecutiveBonusMultiplier = 1.25f;

	/** Multiplier on recoil from parts. Lower is more stable. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Weapon")
	float RecoilScale = 1.0f;

	/** Multiplier on aim-down-sights time from parts. Lower is faster. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Weapon")
	float AdsSpeedScale = 1.0f;
};

/** Stat changes from one weapon part. Positive values are always better for the player. */
USTRUCT(BlueprintType)
struct FSRPartModifiers
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Mods")
	float DamagePercent = 0.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Mods")
	float RangePercent = 0.0f;

	/** Positive tightens the spread cone. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Mods")
	float AccuracyPercent = 0.0f;

	/** Positive reduces recoil. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Mods")
	float RecoilControlPercent = 0.0f;

	/** Positive speeds up aim-down-sights. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Mods")
	float AdsSpeedPercent = 0.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Mods")
	float MagazinePercent = 0.0f;

	/** Positive speeds up reload. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Mods")
	float ReloadSpeedPercent = 0.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Mods")
	float FireRatePercent = 0.0f;

	/** Adds meters of AI hearing radius. Negative values make the weapon quieter. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Mods")
	float NoiseMeters = 0.0f;

	/** Fraction of enemy armor resistance ignored. 0.15 = 15%. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Mods")
	float ArmorPenetrationPercent = 0.0f;

	/** Chance for bonus damage on consecutive hits. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Mods")
	float ConsecutiveBonusChance = 0.0f;
};

/** One owned or equipped part instance. */
USTRUCT(BlueprintType)
struct FSRPartInstance
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Mods")
	int32 Serial = 0;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Mods")
	FName PartId = NAME_None;

	/** Upgrade level, 0..5. Each level adds a small improvement to the part. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Mods")
	int32 UpgradeLevel = 0;

	bool IsValid() const { return !PartId.IsNone(); }
};

/** The six equipped slots of one weapon. Index matches ESRWeaponModSlot. */
USTRUCT(BlueprintType)
struct FSRWeaponBuild
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Mods")
	TArray<FSRPartInstance> Slots;
};
