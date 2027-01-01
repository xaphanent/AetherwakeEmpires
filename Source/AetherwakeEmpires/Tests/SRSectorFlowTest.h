#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "SRSectorFlowTest.generated.h"

class ASRGameMode;
class ASRMarineCharacter;
class ASRPlayerController;
class ASREnemyCharacter;

/**
 * Headless M6 sector flow check started on /Game/Maps/L_Sector with -SRSectorFlowTest.
 * It checks the sector map and station select, deploys to the corporate station, checks the
 * active quest and corporate station build, completes the mission, checks the return to
 * the sector map with the quest marked complete, and then runs a live MiniBoss fight on
 * L_Sector to check the Acid Pool HUD warning, floor marker and impact damage.
 */
UCLASS()
class AETHERWAKEEMPIRES_API ASRSectorFlowTest : public AActor
{
	GENERATED_BODY()

public:
	ASRSectorFlowTest();

	virtual void BeginPlay() override;
	virtual void Tick(float DeltaSeconds) override;

protected:
	void Check(bool bCondition, const FString& Step, const FString& Detail);
	void Finish();

	static int32 RunStage;
	static int32 Checks;
	static int32 Failures;
	static bool bFinished;
	static TArray<FString> Results;
	static bool bHadProfileFile;
	static FString ProfileBackup;
	static FString ProfilePath;

	void BackupProfile();
	void RestoreProfile();
	ASREnemyCharacter* FindLiveMiniBoss() const;
	ASRMarineCharacter* FindLiveMarine() const;

	float StageStartTime = -1.0f;
	float AcidWarningHealth = 0.0f;
};
