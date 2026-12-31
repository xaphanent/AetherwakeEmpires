#pragma once

#include "CoreMinimal.h"

/**
 * Persistent Marine profile saved to Saved/MarineProfile.txt. One versioned record holds
 * unlocks, loadout choice, XP, rank, skill points, and currency. Every change saves at once,
 * and the game mode loads it at startup.
 */
struct FSRMarineProfile
{
	static constexpr int32 CurrentVersion = 1;

	int32 Version = CurrentVersion;
	TArray<FName> Unlocks;
	int32 LoadoutPreset = 1;
	FName OutfitId;
	FName PaletteId;
	FName WeaponId;
	int32 Experience = 0;
	int32 Rank = 1;
	int32 SkillPoints = 0;
	int32 Currency = 0;
	/** Purchased skill ranks by skill id. Missing entries mean rank zero. */
	TMap<FName, int32> SkillRanks;

	/** Rank for a given XP total, using the same curve as ASRPlayerState::RecomputeLevel. */
	static int32 ComputeRankForExperience(int32 InExperience);
	/** Total XP needed to reach a rank. Rank 1 needs zero. */
	static int32 GetTotalExperienceForRank(int32 Rank);
	bool IsValid() const;
};

class FSRMarineProfileStore
{
public:
	static FSRMarineProfileStore& Get();

	const FSRMarineProfile& GetProfile();
	FString GetSavePath() const;

	/** Adds an unlock id. Saves on change. Returns true when the profile changed. */
	bool GrantUnlock(FName UnlockId);
	bool HasUnlock(FName UnlockId);
	/** Sets the loadout preset, outfit, palette and optional weapon ids. Saves on change. */
	bool SetLoadout(int32 PresetIndex, FName InOutfitId, FName InPaletteId, FName InWeaponId = NAME_None);
	/** Adds XP, raises rank by the XP curve, and grants one skill point per new rank. Saves on change. */
	bool AddExperience(int32 Amount);
	bool AddSkillPoints(int32 Amount);
	bool SpendSkillPoint();
	/** Spends one skill point on a skill tree node after validating the prerequisite and rank cap. Saves on change. */
	bool PurchaseSkill(FName SkillId);
	bool AddCurrency(int32 Amount);
	bool SpendCurrency(int32 Amount);
	/** Spends credits and adds a Quartermaster unlock id in one save. */
	bool PurchaseUnlock(FName UnlockId, int32 Cost);

	void ResetForTest(bool bDeleteSaveFile = true);
	void ReloadForTest();
	void SaveForTest();

private:
	void EnsureLoaded();
	void LoadFromDisk();
	void SaveToDisk() const;
	bool SaveIfChanged(const FSRMarineProfile& Before);

	FSRMarineProfile Profile;
	bool bLoaded = false;
};
