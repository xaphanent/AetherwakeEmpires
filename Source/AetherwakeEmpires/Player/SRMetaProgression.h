#pragma once

#include "CoreMinimal.h"

struct FSRMarineProfile;

/** One node in the persistent Marine skill tree. Every rank costs one skill point. */
struct FSRMarineSkillDefinition
{
	FName Id;
	FString DisplayName;
	FString Description;
	int32 MaxRank = 3;
	FName PrerequisiteId = NAME_None;
	int32 PrerequisiteRank = 1;
};

/** One Quartermaster item bought with credits and saved to the Marine profile. */
struct FSRQuartermasterItem
{
	FName Id;
	FString DisplayName;
	/** "WEAPON" or "PALETTE". */
	FString Kind;
	FName TargetId;
	int32 Cost = 0;
	FName UnlockId;
};

namespace SRMetaProgression
{
	/** Four skill nodes: two roots and two advanced nodes. */
	const TArray<FSRMarineSkillDefinition>& GetSkills();
	const FSRMarineSkillDefinition* FindSkill(FName SkillId);

	/** Starter catalog weapons always owned by every Marine. */
	const TArray<FName>& GetStarterWeaponIds();
	bool IsStarterWeapon(FName WeaponId);

	/** Quartermaster stock: catalog weapons outside the starter kit and in-game palettes. */
	const TArray<FSRQuartermasterItem>& GetQuartermasterItems();
	const FSRQuartermasterItem* FindQuartermasterItem(FName ItemId);

	FName MakeWeaponUnlockId(FName WeaponId);
	FName MakePaletteUnlockId(FName PaletteId);
	FName MakeIapPaletteUnlockId(FName PaletteId);
	bool ParseWeaponUnlockId(FName UnlockId, FName& OutWeaponId);
	bool ParsePaletteUnlockId(FName UnlockId, FName& OutPaletteId);
	bool ParseIapPaletteUnlockId(FName UnlockId, FName& OutPaletteId);

	int32 GetSkillRank(const FSRMarineProfile& Profile, FName SkillId);
	bool CanPurchaseSkill(const FSRMarineProfile& Profile, FName SkillId, FString* OutError = nullptr);
	/** Mutates the profile only. The caller saves through the profile store. */
	bool PurchaseSkill(FSRMarineProfile& Profile, FName SkillId);

	bool OwnsQuartermasterItem(const FSRMarineProfile& Profile, FName ItemId);
	bool CanPurchaseQuartermasterItem(const FSRMarineProfile& Profile, FName ItemId, FString* OutError = nullptr);
	/** Mutates the profile only. The caller saves through the profile store. */
	bool PurchaseQuartermasterItem(FSRMarineProfile& Profile, FName ItemId);

	float GetMaxHealthBonus(int32 Rank);
	float GetMoveSpeedMultiplier(int32 Rank);
	float GetDamageMultiplier(int32 Rank);
	float GetCurrencyMultiplier(int32 Rank);
}
