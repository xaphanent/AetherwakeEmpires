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

	/** Scales a base enemy count for the number of connected players. */
	UFUNCTION(BlueprintPure, Category = "Enemy")
	int32 GetScaledEnemyCount(int32 BaseCount) const;

	/** Counts connected player controllers, optionally ignoring one that is logging out. */
	int32 CountConnectedPlayers(const AController* IgnoredController = nullptr) const;

protected:
	/** Cycles alien robot and pirate archetypes so each spawn shows a different rig. */
	int32 EnemySpawnSerial = 0;

	virtual void BeginPlay() override;
	virtual void PreLogin(const FString& Options, const FString& Address, const FUniqueNetIdRepl& UniqueId, FString& ErrorMessage) override;
	virtual void PostLogin(APlayerController* NewPlayer) override;
	virtual void Logout(AController* Exiting) override;

	/** Applies the co-op multipliers for the current player count to every enemy. */
	void RefreshEnemyCoopScaling(AController* IgnoredController = nullptr);

	/** Finds a clear spawn spot near the Marine, using the yaw offset around its aim. */
	bool FindEnemySpawnLocationNear(const ASRMarineCharacter* NearMarine, float BaseYawOffsetDegrees, FVector& OutLocation) const;
};
