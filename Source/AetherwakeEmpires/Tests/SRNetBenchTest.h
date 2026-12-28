#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "SRTypes.h"
#include "SRNetBenchTest.generated.h"

class APlayerController;
class ASRLootCrate;
class ASRMarineCharacter;
class ASRWeaponBench;

/**
 * Host half of the two-player weapon bench flow and crate search network test.
 *
 * Start a listen server on L_Station with -SRNetBenchTest and join it with
 * -SRNetBenchObserver. The host teleports the client Marine to two station crates and
 * the weapon bench, then commands 14 cases. The client sends real E, B, 1-6, Z, V, F,
 * U and G keys. Both copies check replicated loose parts, fitted parts, alloy, opened
 * crates and bench panel notices.
 * Writes Saved/NetBenchHostReport.txt.
 */
UCLASS()
class AETHERWAKEEMPIRES_API ASRNetBenchTest : public AActor
{
	GENERATED_BODY()

public:
	ASRNetBenchTest();

	virtual void BeginPlay() override;
	virtual void Tick(float DeltaSeconds) override;
	virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;

	int32 GetCommandSeq() const { return CommandSeq; }
	int32 GetCommandedCase() const { return CommandedCase; }
	const FString& GetCommandCrateLabel() const { return CommandCrateLabel; }
	int32 GetCommandSlot() const { return CommandSlot; }
	int32 GetCommandMoveSeq() const { return CommandMoveSeq; }
	const FVector& GetCommandMoveLocation() const { return CommandMoveLocation; }
	bool AreAllCasesDone() const { return bAllCasesDone; }

protected:
	void ApplyHostNetSettings();
	void Check(bool bCondition, const FString& Step, const FString& Detail);
	bool CollectFixtures();
	void PlaceClientNear(const AActor* Target, float DistanceCm);
	void StartCase(int32 NewCase);
	void Finish();
	APlayerController* FindLocalController() const;
	ASRMarineCharacter* FindHostMarine() const;
	ASRMarineCharacter* FindOtherMarine() const;

	UPROPERTY()
	TObjectPtr<ASRMarineCharacter> ClientMarine;

	UPROPERTY()
	TObjectPtr<ASRWeaponBench> Bench;

	UPROPERTY()
	TArray<TObjectPtr<ASRLootCrate>> Crates;

	UPROPERTY(Replicated)
	int32 CommandSeq = 0;

	UPROPERTY(Replicated)
	int32 CommandedCase = 0;

	UPROPERTY(Replicated)
	FString CommandCrateLabel;

	UPROPERTY(Replicated)
	int32 CommandSlot = 0;

	UPROPERTY(Replicated)
	int32 CommandMoveSeq = 0;

	UPROPERTY(Replicated)
	FVector CommandMoveLocation = FVector::ZeroVector;

	UPROPERTY(Replicated)
	bool bAllCasesDone = false;

	TArray<FString> Results;
	int32 ActiveCase = 0;
	int32 Checks = 0;
	int32 Failures = 0;
	int32 SearchableCrateCount = 0;
	float TotalTime = 0.0f;
	float StageTime = 0.0f;
	float DoneTime = 0.0f;
	bool bStarted = false;
	bool bFixturesSpawned = false;
	bool bHostNetApplied = false;
	bool bWaitingDone = false;
	bool bFinished = false;

	int32 SwapSlotIndex = 0;
	int32 LooseBeforeSwap = 0;
	bool bHadFittedBeforeSwap = false;
	TArray<int32> LooseSerialsBeforeSwap;
	int32 SerialAfterFirst = 0;
	int32 SerialAfterSecond = 0;
	FName FirstFittedPartId;
	int32 FittedSerialBeforeUpgrade = 0;
	int32 FittedLevelBeforeUpgrade = 0;
	int32 AlloyBeforeFittedUpgrade = 0;
	int32 FittedUpgradeCost = 0;
	TArray<FSRPartInstance> LooseSnapshotBeforeUpgradeLoose;
	int32 AlloyBeforeLooseUpgrade = 0;
	TArray<FSRPartInstance> LooseSnapshotBeforeScrap;
	int32 AlloyBeforeScrap = 0;
};
