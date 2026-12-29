#pragma once

#include "CoreMinimal.h"
#include "SRTypes.h"

/** Static design data for one of the twelve weapons in the weapon system document. */
struct FSRWeaponDefinition
{
	FName WeaponId;
	FString DisplayName;
	ESRWeaponFamily Family = ESRWeaponFamily::Rifle;
	ESRArmorTier WeaponClass = ESRArmorTier::Medium;
	float Damage = 22.0f;
	float RoundsPerMinute = 600.0f;
	int32 MagazineSize = 30;
	float Accuracy = 0.82f;
	float NoiseMeters = 55.0f;
	float ReloadTime = 2.2f;
	int32 Pellets = 1;
	float RangeCm = 12000.0f;
	bool bAutomatic = true;
	float LengthCm = 88.0f;
	// Height of the visible barrel axis above the Meshy mesh centre, in cm.
	float MuzzleHeightCm = 0.0f;
	// Distance from the body centre to the trigger grip on the Meshy weapon body, as a
	// fraction of LengthCm. The right hand grips the weapon at this point.
	float GripBehindCenterFraction = 0.10f;
	FLinearColor BodyColor = FLinearColor(0.20f, 0.22f, 0.25f);
	float SoundPitch = 1.0f;
};

/** Static design data for one modular part. */
struct FSRPartDefinition
{
	FName PartId;
	FString DisplayName;
	ESRWeaponModSlot Slot = ESRWeaponModSlot::Barrel;
	ESRPartRarity Rarity = ESRPartRarity::Common;
	FSRPartModifiers Modifiers;
	FLinearColor AccentColor = FLinearColor(0.55f, 0.58f, 0.62f);
};

/** Cross-class armor handling penalty. */
struct FSRHandlingPenalty
{
	int32 TierSteps = 0;
	float AdsTimeMultiplier = 1.0f;
	float RecoilMultiplier = 1.0f;
	float AimMoveSpeedScale = 1.0f;
	float SpreadMultiplier = 1.0f;
};

/** Per-weapon-family procedural holding animation profile. */
struct FSRWeaponAnimProfile
{
	float BobAmplitudeCm = 0.8f;
	float BobFrequency = 8.5f;
	float GripRollDegrees = 2.0f;
	float CoverTiltDegrees = 10.0f;
	float ReloadDipCm = 9.0f;
	float SwayScale = 1.0f;
	float HandlingWeight = 1.0f;
};

namespace SRWeaponCatalog
{
	constexpr int32 NumModSlots = 6;
	constexpr int32 MaxUpgradeLevel = 5;

	const TArray<FSRWeaponDefinition>& GetWeapons();
	const TArray<FSRPartDefinition>& GetParts();
	const FSRWeaponDefinition* FindWeapon(const FName& WeaponId);
	const FSRPartDefinition* FindPart(const FName& PartId);

	int32 SlotIndex(ESRWeaponModSlot Slot);
	ESRWeaponModSlot SlotFromIndex(int32 Index);
	FString GetSlotName(ESRWeaponModSlot Slot);
	FString GetRarityName(ESRPartRarity Rarity);
	FString GetFamilyName(ESRWeaponFamily Family);
	FLinearColor GetRarityColor(ESRPartRarity Rarity);

	/** Convert design data to the runtime stat block before parts are added. */
	FSRWeaponStats MakeBaseStats(const FSRWeaponDefinition& Definition);

	/** Add upgrade levels to a part's modifiers. Every level makes the part a little better. */
	FSRPartModifiers GetEffectiveModifiers(const FSRPartDefinition& Definition, int32 UpgradeLevel);

	/** Ensure a build has exactly six slots, index equals ESRWeaponModSlot. */
	void NormalizeBuild(FSRWeaponBuild& Build);

	/** Apply all valid parts to a base weapon stat block. */
	FSRWeaponStats BuildStats(const FSRWeaponStats& BaseStats, const TArray<FSRPartInstance>& Slots);

	FSRHandlingPenalty GetHandlingPenalty(ESRArmorTier HolderArmor, ESRArmorTier WeaponClass);

	int32 GetScrapYield(ESRPartRarity Rarity);
	int32 GetUpgradeCost(int32 NextLevel);

	FSRWeaponAnimProfile GetAnimProfile(ESRWeaponFamily Family, ESRArmorTier WeaponClass);
	FString GetPoseName(ESRWeaponHeldPose Pose, ESRWeaponFamily Family);

	/** Unreal asset path for the Meshy-generated static mesh of a catalog weapon. */
	FString GetWeaponMeshPath(const FName& WeaponId);
}
