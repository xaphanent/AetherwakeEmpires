#pragma once

#include "CoreMinimal.h"
#include "SRBossMemory.generated.h"

enum class ESREnemyArchetype : uint8;

/** Player tactic that defeated a boss most often. */
UENUM(BlueprintType)
enum class ESRBossFightTactic : uint8
{
	None,
	CloseAssault,
	RangedFire,
	CoverFire
};

/** Learned history for one boss archetype across fights. */
struct FSRBossFightMemory
{
	int32 Defeats = 0;
	int32 LastPlayerCount = 1;
	float TotalFightSeconds = 0.0f;
	float TotalKillDistance = 0.0f;
	float TotalDamage = 0.0f;
	float CloseDamage = 0.0f;
	float FarDamage = 0.0f;
	float CoverDamage = 0.0f;
	ESRBossFightTactic LastTactic = ESRBossFightTactic::None;

	float GetAverageFightSeconds() const;
	float GetAverageKillDistance() const;
	float GetCloseThreatFraction() const;
	float GetFarThreatFraction() const;
	float GetCoverThreatFraction() const;
	ESRBossFightTactic GetDominantTactic() const;
};

/** Process-wide boss memory, saved to Saved/BossMemory.txt so later fights remember. */
class FSRBossMemoryStore
{
public:
	static FSRBossMemoryStore& Get();

	FSRBossFightMemory GetMemory(ESREnemyArchetype Archetype);
	FSRBossFightMemory RecordDefeat(ESREnemyArchetype Archetype, int32 PlayerCount, float FightSeconds,
		float KillDistance, float TotalDamage, float CloseDamage, float FarDamage, float CoverDamage);
	FString GetSavePath() const;
	void ResetForTest(bool bDeleteSaveFile = true);
	void ReloadForTest();

private:
	void EnsureLoaded();
	void LoadFromDisk();
	void SaveToDisk() const;

	TMap<uint8, FSRBossFightMemory> Memories;
	bool bLoaded = false;
};
