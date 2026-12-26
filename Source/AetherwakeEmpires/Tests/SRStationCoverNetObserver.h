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
 * facing, size, mesh scale, tint material and cover tags. It does the same per-piece comparison
 * for the host's corporate station copy (including the corporate cover tint and tags), so both
 * station kinds are checked on the client. It then walks
 * its local Marine to the Bridge high cover with the real W key and presses Space, and checks that
 * the client player is in that cover after the server confirms. The Bridge wall (150 cm tall cover)
 * uses the raised standing cover hold: on every sampled frame in the cover the Marine must stand in
 * the raised hold (raised standing body, Cover_Standing weapon pose, not crouching) and stand back
 * from the face by the tall stand-back gap; the hold must drop after the leave. Next it leaves the
 * high cover with Space, walks to a Bridge low-cover piece with the real W key, presses Space, and
 * checks that the client player is in that low cover in the low-ready crouch pose (body animation
 * and weapon pose). Last it moves to the corporate station at the place the host sends, walks to a
 * corporate station low-cover piece with the real W key, presses Space, and checks the same
 * low-ready crouch pose there. Writes Saved/StationCoverSyncClientReport.txt.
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
		LeaveHighCover,
		WalkToLowStand,
		WalkToLowFace,
		PressLowCover,
		EnterLowSettle,
		CorpWaitMove,
		CorpPlace,
		Finished
	};

	void RunCompare();
	void FinishEnter();
	void FinishLowEnter();
	void FinishCorporateLowEnter();
	void BeginCorporateLowWalk();
	void FailCorporateLowChecks(const FString& Detail);
	bool PickLowCover(ASRStationGenerator* Gen, const FVector& From, const FString& Label);
	bool PickBridgeLowCover();
	bool IsLowReadyCoverBody() const;
	bool IsRaisedCoverBody() const;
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
	TObjectPtr<ASRCoverActor> LowCover;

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
	bool bPhaseActed = false;
	bool bFinished = false;

	// Bridge low-cover walk: pick, walk to the stand point, walk to the face, press Space.
	// The same fields carry the corporate station low-cover walk after the Bridge checks.
	bool bCorporateLowTarget = false;
	FVector CorpArrival = FVector::ZeroVector;
	FString PickNote;
	FVector LowStandStart = FVector::ZeroVector;
	FVector LowStandPoint = FVector::ZeroVector;
	float LowBridgeMinX = 0.0f;
	float LowBridgeMaxX = 0.0f;
	float LowBridgeMinY = 0.0f;
	float LowBridgeMaxY = 0.0f;
	float LowWalkStandDist = 0.0f;
	float LowWalkTravel = 0.0f;
	float LowWalkGap = 0.0f;
	bool bLowStandReached = false;
	bool bLowWalkReached = false;

	// Low-cover settle samples: in the low cover, crouched, low-ready crouch body and weapon pose.
	int32 LowSettleFrames = 0;
	bool bLowSettleOk = true;
	FString FirstLowSettleIssue;

	// Bridge high-cover (150 cm tall wall) settle samples: raised standing cover hold, raised
	// standing body and weapon pose, and the tall stand-back face gap on every sampled frame.
	int32 HighSettleFrames = 0;
	bool bHighSettleOk = true;
	FString FirstHighSettleIssue;
	float HighFaceDistance = 0.0f;
	float HighExpectedDistance = 0.0f;
	float HighFaceErrorMax = 0.0f;
	bool bHighLeftSeen = false;
	bool bHighStanceDropped = false;
};
