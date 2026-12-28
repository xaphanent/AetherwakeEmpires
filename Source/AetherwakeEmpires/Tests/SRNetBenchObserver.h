#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "Weapons/SRWeaponInventoryComponent.h"
#include "SRNetBenchObserver.generated.h"

class APlayerController;
class ASRLootCrate;
class ASRMarineCharacter;
class ASRNetBenchTest;

/**
 * Client half of the two-player weapon bench flow and crate search network test.
 *
 * When the host commands a case, this observer sends real E, B, 1-6, Z, V, F, U and G
 * keys to its local Marine. It checks its local loose parts, fitted parts, alloy, opened
 * crates and bench panel notices before acknowledging the step.
 * Writes Saved/NetBenchClientReport.txt.
 */
UCLASS()
class AETHERWAKEEMPIRES_API ASRNetBenchObserver : public AActor
{
	GENERATED_BODY()

public:
	ASRNetBenchObserver();

	virtual void Tick(float DeltaSeconds) override;

protected:
	void ApplyClientNetSettings();
	void Check(bool bCondition, const FString& Step, const FString& Detail);
	void TapKey(const FKey& Key);
	void ReleasePendingKey();
	void TickPendingKey();
	void Finish();
	APlayerController* FindLocalController() const;
	ASRMarineCharacter* FindLocalMarine() const;
	ASRNetBenchTest* FindTestActor() const;

	UPROPERTY()
	TObjectPtr<ASRMarineCharacter> Marine;

	UPROPERTY()
	TObjectPtr<ASRNetBenchTest> TestActor;

	TArray<FString> Results;
	int32 LastCommandSeq = 0;
	int32 LastMoveSeq = 0;
	int32 ActiveCase = 0;
	int32 CompletedCases = 0;
	int32 Checks = 0;
	int32 Failures = 0;
	int32 CommandSlot = 0;
	int32 SwapSlotIndex = 0;
	int32 LooseBeforeSwap = 0;
	int32 SerialAfterFirst = 0;
	int32 SerialAfterSecond = 0;
	FName FirstFittedPartId;
	int32 FittedSerialBeforeUpgrade = 0;
	int32 FittedLevelBeforeUpgrade = 0;
	int32 AlloyBeforeFittedUpgrade = 0;
	int32 FittedUpgradeCost = 0;
	int32 LooseSerialToUpgrade = 0;
	int32 LooseLevelBeforeUpgrade = 0;
	int32 LooserUpgradeAlloyBefore = 0;
	int32 LooseSerialToScrap = 0;
	int32 LooseScrapYield = 0;
	int32 AlloyBeforeScrap = 0;
	bool bHadFittedBeforeSwap = false;
	bool bActionSent = false;
	bool bPrepared = false;
	bool bKeyDown = false;
	bool bCaseChecked = false;
	bool bClientNetApplied = false;
	bool bFinished = false;
	float TotalTime = 0.0f;
	float StageTime = 0.0f;
	float KeyDownTime = 0.0f;
	FKey DownKey;
	TArray<int32> LooseSerialsBeforeSwap;
	TArray<FSRPartInstance> LooseSnapshotBeforeUpgradeLoose;
	TArray<FSRPartInstance> LooseSnapshotBeforeScrap;
	TWeakObjectPtr<ASRLootCrate> TargetCrate;
};
