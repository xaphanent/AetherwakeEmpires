#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "Station/SRStationTypes.h"
#include "SRStationSeedCheck.generated.h"

class ASRStationGenerator;

/**
 * Station seed check. It builds the room graph for 100 seeds, checks cover and nav on every
 * seed, then builds one kit and checks the parts it made. Start the game with -SRStationSeeds.
 * The harness writes Saved/StationSeedReport.txt and quits the game.
 *
 * What a violation means here: nav covers room overlap, a sealed shared wall, a corridor that
 * runs through a room, a room with no door, a door narrower than 200 cm, a room the bridge cannot
 * reach, a wall that blocks a door in the built kit, and a room wall that is open where no door
 * sits or closed across a door opening. Cover covers a piece outside its room, a
 * piece within 120 cm of a door, two pieces that overlap, and a room with no cover. These are
 * layout and geometry rules; no navmesh is built.
 */
UCLASS()
class AETHERWAKEEMPIRES_API ASRStationSeedCheck : public AActor
{
	GENERATED_BODY()

public:
	ASRStationSeedCheck();

	virtual void BeginPlay() override;
	virtual void Tick(float DeltaSeconds) override;

protected:
	void Run();
	void Check(bool bCondition, const FString& Step, const FString& Detail);
	void Finish();

	UPROPERTY()
	TObjectPtr<ASRStationGenerator> Generator;

	TArray<FString> Results;
	int32 Checks = 0;
	int32 Failures = 0;
	bool bRan = false;
	bool bFinished = false;
	float StartTime = -1.0f;

	/** Seeds to run, from 1. */
	static constexpr int32 SeedCount = 100;
	static constexpr int32 SeedFirst = 1;
	static constexpr float StartDelaySeconds = 0.3f;
};
