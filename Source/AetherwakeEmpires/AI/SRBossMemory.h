#pragma once

#include "CoreMinimal.h"
#include "SRBossMemory.generated.h"

enum class ESREnemyArchetype : uint8;
class APlayerState;
class ASRMarineCharacter;

/** Player tactic that defeated a boss most often. */
UENUM(BlueprintType)
enum class ESRBossFightTactic : uint8
{
	None,
	CloseAssault,
	RangedFire,
	CoverFire
};

/** Learned history for one boss archetype and one player across fights. */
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

	/** Stable per-player key from the online unique id, else player state id and name, with the pawn name as fallback. */
	static FString GetPlayerId(const ASRMarineCharacter* Marine);
	/** Player state key used for boss memory. Duplicate display names stay separate by player id. */
	static FString GetPlayerId(const APlayerState* PlayerState, const FString& FallbackName);
	/** Old display-name key, used to find records saved before the player-key change. */
	static FString GetLegacyPlayerId(const ASRMarineCharacter* Marine);
	static FString GetLegacyPlayerId(const APlayerState* PlayerState, const FString& FallbackName);

	FSRBossFightMemory GetMemory(ESREnemyArchetype Archetype, const FString& PlayerId,
		const FString& LegacyPlayerId = FString());
	FSRBossFightMemory RecordDefeat(ESREnemyArchetype Archetype, const FString& PlayerId, int32 PlayerCount,
		float FightSeconds, float KillDistance, float TotalDamage, float CloseDamage, float FarDamage, float CoverDamage,
		const FString& LegacyPlayerId = FString());
	TArray<FString> GetPlayerIds(ESREnemyArchetype Archetype);
	FString GetSavePath() const;
	void ResetForTest(bool bDeleteSaveFile = true);
	void ReloadForTest();

private:
	void EnsureLoaded();
	void LoadFromDisk();
	void SaveToDisk() const;

	TMap<uint8, TMap<FString, FSRBossFightMemory>> Memories;
	bool bLoaded = false;
};
