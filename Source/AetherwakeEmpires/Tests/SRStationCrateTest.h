#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "SRStationCrateTest.generated.h"

class ASRLootCrate;
class ASRMarineCharacter;

/**
 * Host half of the live station generated-crate unlock check on L_Station.
 *
 * The client observer places its player near each crate spawned by the station generator,
 * presses E, and checks the owned weapon list on the player copy. The host checks the same
 * crates and inventory on its server copy. Writes Saved/StationCrateSyncHostReport.txt.
 */
UCLASS()
class AETHERWAKEEMPIRES_API ASRStationCrateTest : public AActor
{
	GENERATED_BODY()

public:
	ASRStationCrateTest();

	virtual void BeginPlay() override;
	virtual void Tick(float DeltaSeconds) override;
	virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;

	int32 GetCommandSeq() const { return CommandSeq; }
	int32 GetCommandedCase() const { return CommandedCase; }
	const FString& GetCommandCrateLabel() const { return CommandCrateLabel; }
	int32 GetCommandMoveSeq() const { return CommandMoveSeq; }
	const FVector& GetCommandMoveLocation() const { return CommandMoveLocation; }
	int32 GetTotalCases() const { return TotalCases; }
	bool AreAllCasesDone() const { return bAllCasesDone; }

protected:
	void ApplyHostNetSettings();
	void Check(bool bCondition, const FString& Step, const FString& Detail);
	bool CollectCrates();
	void PlaceClientNear(const AActor* Target, float DistanceCm);
	void StartCase(int32 Index);
	void Finish();
	APlayerController* FindLocalController() const;
	ASRMarineCharacter* FindHostMarine() const;
	ASRMarineCharacter* FindOtherMarine() const;

	UPROPERTY()
	TObjectPtr<ASRMarineCharacter> ClientMarine;

	UPROPERTY()
	TArray<TObjectPtr<ASRLootCrate>> Crates;

	UPROPERTY(Replicated)
	int32 CommandSeq = 0;

	UPROPERTY(Replicated)
	int32 CommandedCase = 0;

	UPROPERTY(Replicated)
	FString CommandCrateLabel;

	UPROPERTY(Replicated)
	int32 CommandMoveSeq = 0;

	UPROPERTY(Replicated)
	FVector CommandMoveLocation = FVector::ZeroVector;

	UPROPERTY(Replicated)
	int32 TotalCases = 0;

	UPROPERTY(Replicated)
	bool bAllCasesDone = false;

	TArray<FString> Results;
	TArray<FString> NewWeapons;
	float TotalTime = 0.0f;
	float StageTime = 0.0f;
	float DoneTime = 0.0f;
	int32 ActiveIndex = 0;
	int32 Checks = 0;
	int32 Failures = 0;
	int32 InitialOwned = 0;
	int32 OwnedBeforeCase = 0;
	bool bWasOwnedBefore = false;
	bool bStarted = false;
	bool bHostNetApplied = false;
	bool bWaitingDone = false;
	bool bFinished = false;
};
