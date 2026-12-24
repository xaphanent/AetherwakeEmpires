#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "SRStationAirlockObserver.generated.h"

class ASRStationGenerator;

/**
 * Client half of the live airlock blast door co-op check on L_Station.
 *
 * The client copy only watches the replicated door state from the host and checks the door pose
 * and pawn collision on its own copy: closed and blocking first, raised and passable after the
 * host opens it for the client Marine, then lowered and blocking again after it closes.
 * Writes Saved/StationAirlockSyncClientReport.txt.
 */
UCLASS()
class AETHERWAKEEMPIRES_API ASRStationAirlockObserver : public AActor
{
	GENERATED_BODY()

public:
	ASRStationAirlockObserver();

	virtual void Tick(float DeltaSeconds) override;

protected:
	enum class EPhase : uint8
	{
		WaitDoor,
		WaitOpen,
		WaitClose,
		Done
	};

	void Check(bool bCondition, const FString& Step, const FString& Detail);
	bool ProbePawnBlocked(const FVector& Base) const;
	/** Apply -SRLag / -SRLoss from the command line to the client link. */
	void ApplyClientNetSettings();
	void Finish();

	UPROPERTY()
	TObjectPtr<ASRStationGenerator> Generator;

	TArray<FString> Results;
	FVector DoorBase = FVector::ZeroVector;
	float TotalTime = 0.0f;
	float PhaseTime = 0.0f;
	int32 Checks = 0;
	int32 Failures = 0;
	EPhase Phase = EPhase::WaitDoor;
	bool bClientNetApplied = false;
	bool bFinished = false;
};
