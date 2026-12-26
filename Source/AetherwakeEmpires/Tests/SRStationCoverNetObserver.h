#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "InputCoreTypes.h"
#include "SRStationCoverNetObserver.generated.h"

class ASRCoverActor;
class ASRMarineCharacter;
class ASRStationCoverNetTest;
class ASRStationGenerator;

/**
 * Client half of the live station cover co-op check on L_Station.
 *
 * The client compares its copy of every station cover piece with the host record: count, place,
 * facing, size, mesh scale, tint material and cover tags. It then walks its local Marine to the
 * Bridge high cover with the real W key and presses Space, and checks that the client player is
 * in that cover after the server confirms. Writes Saved/StationCoverSyncClientReport.txt.
 */
UCLASS()
class AETHERWAKEEMPIRES_API ASRStationCoverNetObserver : public AActor
{
	GENERATED_BODY()

public:
	ASRStationCoverNetObserver();

	virtual void Tick(float DeltaSeconds) override;

protected:
	enum class EPhase : uint8
	{
		WaitHost,
		WalkToCover,
		PressCover,
		EnterSettle,
		Finished
	};

	void RunCompare();
	void FinishEnter();
	void SetLocalKey(const FKey& Key, bool bDown);
	void Check(bool bCondition, const FString& Step, const FString& Detail);
	void LogStep(const FString& Step, const FString& Detail);
	void Finish();

	UPROPERTY()
	TObjectPtr<ASRStationCoverNetTest> HostTest;

	UPROPERTY()
	TObjectPtr<ASRStationGenerator> Generator;

	UPROPERTY()
	TObjectPtr<ASRStationGenerator> CorporateGenerator;

	UPROPERTY()
	TObjectPtr<ASRCoverActor> BridgeCover;

	UPROPERTY()
	TObjectPtr<ASRMarineCharacter> LocalMarine;

	TArray<FString> Results;
	TSet<FKey> DownKeys;
	FKey PendingReleaseKey;
	float PendingReleaseTime = -1.0f;
	EPhase Phase = EPhase::WaitHost;
	float TotalTime = 0.0f;
	float PhaseTime = 0.0f;
	float SignatureWaitTime = 0.0f;
	float EnterTime = -1.0f;
	FVector SpawnLocation = FVector::ZeroVector;
	float WalkGap = 0.0f;
	float WalkTravel = 0.0f;
	int32 Checks = 0;
	int32 Failures = 0;
	bool bHostWalkStarted = false;
	bool bWalkReached = false;
	bool bCoverPressed = false;
	bool bFinished = false;
};
