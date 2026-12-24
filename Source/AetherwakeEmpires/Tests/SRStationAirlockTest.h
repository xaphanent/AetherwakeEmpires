#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "SRStationAirlockTest.generated.h"

class ASRMarineCharacter;
class ASRStationGenerator;

/**
 * Host half of the live airlock blast door co-op check on L_Station.
 *
 * The host keeps its own Marine far from the airlock door, places the client Marine near the
 * door, and checks that the door opens for the client pawn, then closes again when it leaves.
 * The client observer checks the replicated pose and pawn collision on its copy.
 * Writes Saved/StationAirlockSyncHostReport.txt.
 */
UCLASS()
class AETHERWAKEEMPIRES_API ASRStationAirlockTest : public AActor
{
	GENERATED_BODY()

public:
	ASRStationAirlockTest();

	virtual void BeginPlay() override;
	virtual void Tick(float DeltaSeconds) override;

protected:
	enum class EPhase : uint8
	{
		WaitForPlayers,
		Settle,
		WaitOpen,
		HoldOpen,
		WaitClose,
		Done
	};

	void Check(bool bCondition, const FString& Step, const FString& Detail);
	void Finish();
	APlayerController* FindLocalController() const;
	ASRMarineCharacter* FindHostMarine() const;
	ASRMarineCharacter* FindOtherMarine() const;
	ASRStationGenerator* FindGenerator() const;
	FVector DoorBaseLocation() const;
	bool FindFreeStandPoint(const FVector& Base, float DistanceCm, FVector& OutPoint) const;
	void PlaceMarine(ASRMarineCharacter* Marine, const FVector& Point);
	/** Apply -SRHostLag / -SRHostLoss from the command line to the host link. */
	void ApplyHostNetSettings();

	UPROPERTY()
	TObjectPtr<ASRMarineCharacter> HostMarine;

	UPROPERTY()
	TObjectPtr<ASRMarineCharacter> ClientMarine;

	UPROPERTY()
	TObjectPtr<ASRStationGenerator> Generator;

	TArray<FString> Results;
	FVector ClientStartLocation = FVector::ZeroVector;
	FVector StandPoint = FVector::ZeroVector;
	float TotalTime = 0.0f;
	float PhaseTime = 0.0f;
	int32 Checks = 0;
	int32 Failures = 0;
	EPhase Phase = EPhase::WaitForPlayers;
	bool bMovedClientClear = false;
	bool bHostNetApplied = false;
	bool bFinished = false;
};
