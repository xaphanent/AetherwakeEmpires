#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "Station/SRStationTypes.h"
#include "SRStationDoorWalkObserver.generated.h"

class APlayerController;
class ASRMarineCharacter;
class ASRStationDoorWalkTest;
class ASRStationGenerator;

/**
 * Client half of the live co-op airlock door walk check on L_Station.
 *
 * The client player copy walks on its own from its Bridge start point to the airlock blast door.
 * It checks that the client copy of the door opens and plays the open cue, then walks away and
 * checks that the client copy closes and plays the close cue. Writes
 * Saved/StationDoorWalkClientReport.txt.
 */
UCLASS()
class AETHERWAKEEMPIRES_API ASRStationDoorWalkObserver : public AActor
{
	GENERATED_BODY()

public:
	ASRStationDoorWalkObserver();

	virtual void Tick(float DeltaSeconds) override;

protected:
	enum class EPhase : uint8
	{
		WaitReady,
		WalkToDoor,
		WaitOpen,
		WaitOpenCue,
		WalkAway,
		WaitClose,
		WaitCloseCue,
		Done
	};

	void Check(bool bCondition, const FString& Step, const FString& Detail);
	APlayerController* FindLocalController() const;
	ASRMarineCharacter* FindLocalMarine() const;
	ASRStationGenerator* FindGenerator() const;
	ASRStationDoorWalkTest* FindHostTest() const;
	bool IsFreeSegment(const FVector& From, const FVector& To) const;
	bool BuildWalkPath(const FVector& TargetPoint);
	void SteerAlongPath(float& WalkedCm);
	void CheckHostMatch(bool bOpen, const FString& Step);
	void Finish();

	UPROPERTY()
	TObjectPtr<ASRMarineCharacter> Marine;

	UPROPERTY()
	TObjectPtr<ASRStationGenerator> Generator;

	UPROPERTY()
	TObjectPtr<ASRStationDoorWalkTest> HostTest;

	SRStation::FLayout Layout;
	TArray<FVector> PathPoints;
	TArray<FString> Results;
	FVector DoorCentre = FVector::ZeroVector;
	FVector AwayPoint = FVector::ZeroVector;
	FVector LastPosition = FVector::ZeroVector;
	float DoorClosedZ = 0.0f;
	float TotalTime = 0.0f;
	float PhaseTime = 0.0f;
	float WalkedToDoorCm = 0.0f;
	float WalkedAwayCm = 0.0f;
	float BridgeSign = 1.0f;
	int32 PathIndex = 0;
	int32 DoorWaypointCount = 0;
	int32 OpenCuesAtStart = 0;
	int32 CloseCuesAtStart = 0;
	int32 Checks = 0;
	int32 Failures = 0;
	bool bFinished = false;
	EPhase Phase = EPhase::WaitReady;
};
