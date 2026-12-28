#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "SRStationCrateObserver.generated.h"

class APlayerController;
class ASRMarineCharacter;
class ASRStationCrateTest;
class ASRLootCrate;

/**
 * Client half of the live station generated-crate unlock check on L_Station.
 *
 * The client player copy moves to each generated crate, presses E, and checks the owned
 * weapon list and notice on the local player copy. Writes Saved/StationCrateSyncClientReport.txt.
 */
UCLASS()
class AETHERWAKEEMPIRES_API ASRStationCrateObserver : public AActor
{
	GENERATED_BODY()

public:
	ASRStationCrateObserver();

	virtual void Tick(float DeltaSeconds) override;

protected:
	void ApplyClientNetSettings();
	APlayerController* FindLocalController() const;
	ASRMarineCharacter* FindLocalMarine() const;
	ASRStationCrateTest* FindTestActor() const;
	ASRLootCrate* FindCrateByLabel(const FString& Label) const;
	void Check(bool bCondition, const FString& Step, const FString& Detail);
	void TapKey(const FKey& Key);
	void ReleasePendingKey();
	void TickPendingKey();
	void ApplyMoveCommand(const FVector& MoveLocation);
	void FailTimeout(const FString& Step, const FString& Detail, int32 CommandSeq);
	void Finish();

	UPROPERTY()
	TObjectPtr<ASRMarineCharacter> Marine;

	UPROPERTY()
	TObjectPtr<ASRStationCrateTest> TestActor;

	UPROPERTY()
	TWeakObjectPtr<ASRLootCrate> TargetCrate;

	TArray<FString> Results;
	TArray<FString> NewWeapons;
	float TotalTime = 0.0f;
	float StageTime = 0.0f;
	float KeyDownTime = 0.0f;
	float NextRepositionTime = 0.0f;
	int32 LastCommandSeq = 0;
	int32 LastMoveSeq = 0;
	int32 ActiveCase = 0;
	int32 CompletedCases = 0;
	int32 Checks = 0;
	int32 Failures = 0;
	int32 OwnedInitially = 0;
	int32 OwnedBefore = 0;
	int32 CommandSeqAtCase = 0;
	FName WeaponId = NAME_None;
	bool bWasOwnedBefore = false;
	bool bPrepared = false;
	bool bActionSent = false;
	bool bCaseChecked = false;
	bool bFinalChecked = false;
	bool bKeyDown = false;
	bool bClientNetApplied = false;
	bool bFinished = false;
	FKey DownKey;
};
