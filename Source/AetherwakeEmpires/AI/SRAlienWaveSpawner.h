#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "AI/SREnemyCharacter.h"
#include "SRAlienWaveSpawner.generated.h"

class ASRMarineCharacter;

/** Current step of a Robot Alien encounter. */
UENUM(BlueprintType)
enum class ESRAlienEncounterState : uint8
{
	Inactive,
	WaitingForWave,
	InWave,
	Cleared,
	Defeated
};

/** One wave of Robot Alien enemies. The Boss wave adds one boss and scales the rest as escorts. */
USTRUCT(BlueprintType)
struct FSRAlienWave
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Encounter")
	FString WaveName;

	/** Enemy count before co-op scaling. Includes the boss on a boss wave. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Encounter", meta = (ClampMin = "1"))
	int32 BaseEnemyCount = 1;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Encounter")
	bool bBossWave = false;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Encounter")
	ESREnemyArchetype BossArchetype = ESREnemyArchetype::AlienBoss;

	/** Archetypes for the non-boss enemies, cycled in order. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Encounter")
	TArray<ESREnemyArchetype> EnemyArchetypes;
};

/**
 * Robot Alien encounter and wave spawner. It spawns a fixed set of Robot Alien waves near the
 * living Marines, scales every wave with the co-op enemy count scaling, and ends with an
 * AlienBoss wave. The host runs the spawner; clients receive the state and boss health.
 */
UCLASS()
class AETHERWAKEEMPIRES_API ASRAlienWaveSpawner : public AActor
{
	GENERATED_BODY()

public:
	ASRAlienWaveSpawner();

	virtual void Tick(float DeltaSeconds) override;
	virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Encounter")
	TArray<FSRAlienWave> Waves;

	/** Delay between a cleared wave and the next wave. Zero starts the next wave at once. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Encounter", meta = (ClampMin = "0.0"))
	float InterWaveDelay = 2.5f;

	/** Seconds a newly spawned wave enemy holds fire. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Encounter", meta = (ClampMin = "0.0"))
	float FirstAttackDelay = 0.75f;

	/** Starts wave 1 now. Returns false when an encounter is already active. */
	UFUNCTION(BlueprintCallable, Category = "Encounter")
	bool StartEncounter(ASRMarineCharacter* Starter = nullptr);

	UFUNCTION(BlueprintPure, Category = "Encounter")
	bool IsEncounterActive() const;

	UFUNCTION(BlueprintPure, Category = "Encounter")
	bool IsBossWave() const;

	UFUNCTION(BlueprintPure, Category = "Encounter")
	bool IsBossActive() const;

	/** True when all Marines died during an active wave. */
	UFUNCTION(BlueprintPure, Category = "Encounter")
	bool IsEncounterDefeated() const { return EncounterState == ESRAlienEncounterState::Defeated; }

	UFUNCTION(BlueprintPure, Category = "Encounter")
	ESRAlienEncounterState GetEncounterState() const { return EncounterState; }

	UFUNCTION(BlueprintPure, Category = "Encounter")
	int32 GetCurrentWaveIndex() const { return CurrentWaveIndex; }

	/** One-based wave number, or zero when the encounter is not active. */
	UFUNCTION(BlueprintPure, Category = "Encounter")
	int32 GetCurrentWaveNumber() const { return IsEncounterActive() ? CurrentWaveIndex + 1 : 0; }

	UFUNCTION(BlueprintPure, Category = "Encounter")
	int32 GetWaveCount() const { return Waves.Num(); }

	UFUNCTION(BlueprintPure, Category = "Encounter")
	FString GetCurrentWaveName() const;

	UFUNCTION(BlueprintPure, Category = "Encounter")
	int32 GetRemainingEnemies() const { return RemainingEnemies; }

	UFUNCTION(BlueprintPure, Category = "Encounter")
	int32 GetTotalWaves() const { return TotalWaves; }

	UFUNCTION(BlueprintPure, Category = "Encounter")
	float GetBossHealthFraction() const { return BossHealthFraction; }

	/** Scaled enemy count for one wave and player count. */
	UFUNCTION(BlueprintPure, Category = "Encounter")
	int32 GetWaveEnemyCountForPlayers(int32 WaveIndex, int32 PlayerCount) const;

	/** Scaled enemy count for one wave using the live player count or the test override. */
	int32 GetScaledWaveEnemyCount(int32 WaveIndex) const;

	/** Test hook: force the player count used for wave scaling. Zero uses live players. */
	void SetPlayerCountOverrideForTest(int32 PlayerCount) { PlayerCountOverrideForTest = FMath::Max(0, PlayerCount); }

	/** Test hook: treat every Marine as dead so the defeat state can be checked in one world. */
	void SetNoLivingMarinesForTest(bool bNoLiving) { bNoLivingMarinesForTest = bNoLiving; }

	/** Default Robot Alien waves: Contact, Escort and Boss. */
	static TArray<FSRAlienWave> MakeDefaultWaves();

protected:
	void BuildDefaultWavesIfEmpty();
	void BeginWave(int32 WaveIndex);
	void RefreshWaveStatus(float Now);
	int32 CountEncounterEnemies() const;
	int32 GetScalingPlayerCount() const;
	TArray<ASRMarineCharacter*> GetLivingMarines(ASRMarineCharacter* Fallback) const;
	ASREnemyCharacter* FindEncounterBoss() const;
	bool HasLivingMarines() const;

	UFUNCTION()
	void OnRep_EncounterState();

	UPROPERTY(ReplicatedUsing = OnRep_EncounterState)
	ESRAlienEncounterState EncounterState = ESRAlienEncounterState::Inactive;

	UPROPERTY(Replicated)
	int32 CurrentWaveIndex = INDEX_NONE;

	UPROPERTY(Replicated)
	int32 TotalWaves = 0;

	UPROPERTY(Replicated)
	int32 RemainingEnemies = 0;

	UPROPERTY(Replicated)
	float BossHealthFraction = 0.0f;

	float NextWaveTime = 0.0f;
	TWeakObjectPtr<ASREnemyCharacter> BossEnemy;
	TWeakObjectPtr<ASRMarineCharacter> StarterMarine;
	int32 PlayerCountOverrideForTest = 0;
	bool bNoLivingMarinesForTest = false;
};
