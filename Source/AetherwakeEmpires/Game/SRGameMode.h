#pragma once

#include "CoreMinimal.h"
#include "GameFramework/GameModeBase.h"
#include "AI/SREnemyCharacter.h"
#include "SRGameMode.generated.h"

class ASRAlienWaveSpawner;
class ASRMarineCharacter;

/**
 * Station run rules for one deployment. M1 uses the defaults; the extract / boss
 * flow is added with the station generator.
 */
UCLASS()
class AETHERWAKEEMPIRES_API ASRGameMode : public AGameModeBase
{
	GENERATED_BODY()

public:
	ASRGameMode();

	/** Spawns one enemy in front of the Marine, pulling the spot back from walls. */
	UFUNCTION(BlueprintCallable, Category = "Enemy")
	ASREnemyCharacter* SpawnEnemyNear(ASRMarineCharacter* NearMarine);

	/** Spawns one enemy of the given archetype near the Marine, with an optional yaw offset. */
	UFUNCTION(BlueprintCallable, Category = "Enemy")
	ASREnemyCharacter* SpawnEnemyOfArchetypeNear(ASRMarineCharacter* NearMarine, ESREnemyArchetype Archetype,
		float YawOffsetDegrees = 0.0f, float AttackDelay = 0.0f);

	/** Finds the world's Robot Alien encounter spawner, if one exists. */
	UFUNCTION(BlueprintPure, Category = "Encounter")
	ASRAlienWaveSpawner* FindAlienEncounter() const;

	/** Starts a Robot Alien wave encounter, creating the spawner when needed. */
	UFUNCTION(BlueprintCallable, Category = "Encounter")
	ASRAlienWaveSpawner* StartAlienEncounter(ASRMarineCharacter* Starter);

	/** Called by the encounter spawner when the final wave clears. Grants the M5 progress reward. */
	UFUNCTION(BlueprintCallable, Category = "Encounter")
	void NotifyAlienEncounterCleared(ASRAlienWaveSpawner* Encounter);

	// ------------------------------------------------------------------- sector
	UFUNCTION(BlueprintPure, Category = "Sector")
	bool IsSectorMap() const;

	UFUNCTION(BlueprintPure, Category = "Sector")
	bool IsMissionMap() const;

	UFUNCTION(BlueprintPure, Category = "Sector")
	bool IsSectorMissionActive() const;

	/** Server only: selects a station, starts the quest and opens its mission map. */
	UFUNCTION(BlueprintCallable, Category = "Sector")
	void RequestStationDeploy(int32 StationIndex);

	/** Server only: records the generated station objective total for this mission. */
	UFUNCTION(BlueprintCallable, Category = "Sector")
	void RegisterStationObjectives(int32 Total);

	/** Called by a completed station objective. Updates progress and tries to finish the mission. */
	UFUNCTION(BlueprintCallable, Category = "Sector")
	void NotifyStationObjectiveCompleted();

	UFUNCTION(BlueprintPure, Category = "Sector")
	int32 GetStationObjectiveTotal() const;

	UFUNCTION(BlueprintPure, Category = "Sector")
	int32 GetStationObjectiveCompletedCount() const;

	UFUNCTION(BlueprintPure, Category = "Sector")
	bool AreStationObjectivesComplete() const;

	/** Server only: marks the active sector quest complete and returns to the sector map. */
	UFUNCTION(BlueprintCallable, Category = "Sector")
	void CompleteSectorMission();

	/** Server only: opens the sector map. */
	UFUNCTION(BlueprintCallable, Category = "Sector")
	void ReturnToSectorMap();

	/** True after an encounter clears until the next map load. */
	UFUNCTION(BlueprintPure, Category = "Mission")
	bool HasMissionResult() const { return bHasMissionResult; }

	UFUNCTION(BlueprintPure, Category = "Mission")
	int32 GetLastMissionRewardExperience() const { return LastMissionRewardExperience; }

	UFUNCTION(BlueprintPure, Category = "Mission")
	int32 GetLastMissionRewardCurrency() const { return LastMissionRewardCurrency; }

	UFUNCTION(BlueprintPure, Category = "Mission")
	int32 GetClearedEncounterCount() const { return ClearedEncounterCount; }

	UFUNCTION(BlueprintPure, Category = "Mission")
	const FString& GetLastMissionResult() const { return LastMissionResult; }

	/** Scales a base enemy count for the number of connected players. */
	UFUNCTION(BlueprintPure, Category = "Enemy")
	int32 GetScaledEnemyCount(int32 BaseCount) const;

	/** Counts connected player controllers, optionally ignoring one that is logging out. */
	int32 CountConnectedPlayers(const AController* IgnoredController = nullptr) const;

	/** Applies the co-op multipliers for the current player count to every enemy. */
	void RefreshEnemyCoopScaling(AController* IgnoredController = nullptr);

	/** Forces a player count for tests that cannot add real player controllers. */
	void SetPlayerCountOverrideForTest(int32 PlayerCount) { PlayerCountOverrideForTest = FMath::Max(0, PlayerCount); }

protected:
	/** Cycles alien robot and pirate archetypes so each spawn shows a different rig. */
	int32 EnemySpawnSerial = 0;

	/** Test-only player count override; 0 uses the real connected player controllers. */
	int32 PlayerCountOverrideForTest = 0;

	/** Mission result from the last cleared encounter, for the M5 meta loop. */
	bool bHasMissionResult = false;
	int32 LastMissionRewardExperience = 0;
	int32 LastMissionRewardCurrency = 0;
	int32 ClearedEncounterCount = 0;
	FString LastMissionResult;
	/** Encounters already rewarded, so repeated ticks cannot grant twice. */
	TSet<TWeakObjectPtr<ASRAlienWaveSpawner>> RewardedEncounters;

	virtual void BeginPlay() override;
	virtual void PreLogin(const FString& Options, const FString& Address, const FUniqueNetIdRepl& UniqueId, FString& ErrorMessage) override;
	virtual void PostLogin(APlayerController* NewPlayer) override;
	virtual void Logout(AController* Exiting) override;

	/** Finds a clear spawn spot near the Marine, using the yaw offset around its aim. */
	bool FindEnemySpawnLocationNear(const ASRMarineCharacter* NearMarine, float BaseYawOffsetDegrees, FVector& OutLocation) const;

	/** Copies the server sector state to the replicated game state. */
	void SyncSectorGameState();

	/** Completes the sector mission only when encounter and all station objectives are done. */
	bool TryCompleteSectorMission();

	FTimerHandle SectorReturnTimerHandle;
	bool bSectorEncounterCleared = false;
};
