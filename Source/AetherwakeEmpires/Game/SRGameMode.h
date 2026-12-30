#pragma once

#include "CoreMinimal.h"
#include "GameFramework/GameModeBase.h"
#include "SRGameMode.generated.h"

class ASRMarineCharacter;
class ASREnemyCharacter;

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

	/** Scales a base enemy count for the number of connected players. */
	UFUNCTION(BlueprintPure, Category = "Enemy")
	int32 GetScaledEnemyCount(int32 BaseCount) const;

protected:
	/** Cycles alien robot and pirate archetypes so each spawn shows a different rig. */
	int32 EnemySpawnSerial = 0;

	virtual void BeginPlay() override;
	virtual void PreLogin(const FString& Options, const FString& Address, const FUniqueNetIdRepl& UniqueId, FString& ErrorMessage) override;
	virtual void PostLogin(APlayerController* NewPlayer) override;
	virtual void Logout(AController* Exiting) override;

	/** Applies the co-op multipliers for the current player count to every enemy. */
	void RefreshEnemyCoopScaling(AController* IgnoredController = nullptr);
	int32 CountConnectedPlayers(const AController* IgnoredController = nullptr) const;
};
