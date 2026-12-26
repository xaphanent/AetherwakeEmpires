#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "SRStationLowCoverTest.generated.h"

class ACameraActor;
class ASRCoverActor;
class ASRMarineCharacter;
class ASRStationGenerator;
class UPointLightComponent;

/**
 * Live in-game check that the Marine walks to a Bridge low-cover piece on L_Station with the
 * real keys and enters the low cover in the low-ready crouch pose.
 *
 * Start with -SRStationLowCoverTest on L_Station. The harness waits for the generated station,
 * picks the Bridge low-cover piece nearest the Bridge PlayerStart that has a clear straight
 * floor path, then walks the Marine to its face with the real W key (steering with the control
 * rotation), presses the real cover key (Space) and checks that the Marine is in that low-cover
 * piece, crouched for cover, holds the low-ready crouch body animation and the low-ready weapon
 * pose in the right hand. In a windowed run it also saves frames of the crouch behind the low
 * cover: Saved/StationLowCover_Play.png (play-style third-person view), _Side.png (side view)
 * and _Back.png (three-quarter rear view from the room side). Writes Saved/StationLowCoverReport.txt.
 */
UCLASS()
class AETHERWAKEEMPIRES_API ASRStationLowCoverTest : public AActor
{
	GENERATED_BODY()

public:
	ASRStationLowCoverTest();

	virtual void Tick(float DeltaSeconds) override;

protected:
	enum class EPhase : uint8
	{
		WaitForWorld,
		IdleSettle,
		WalkToStand,
		WalkToFace,
		PressCover,
		CoverSettle,
		Capture,
		Finished
	};

	void BeginPhase(EPhase NewPhase, float Duration);
	void SetKey(const FKey& Key, bool bDown);
	void TapKey(const FKey& Key);
	void ReleasePendingKey();
	void ReleaseAllInput();
	APlayerController* GetPC() const;
	bool PickBridgeLowCover();
	bool IsLowReadyCoverBody() const;
	void SetupCaptureCamera(APlayerController* PC, int32 ShotIndex);
	FString ShotPath(const FString& FileName) const;
	void CheckLowCover();
	void Check(bool bCondition, const FString& Step, const FString& Detail);
	void LogStep(const FString& Step, const FString& Detail);
	void Finish();

	EPhase Phase = EPhase::WaitForWorld;
	float PhaseTime = 0.0f;
	float PhaseDuration = 0.0f;
	float TotalTime = 0.0f;
	bool bFinished = false;
	bool bWorldChecked = false;
	bool bPhaseActed = false;

	TArray<FString> Results;
	int32 Checks = 0;
	int32 Failures = 0;

	TWeakObjectPtr<ASRMarineCharacter> Marine;
	TWeakObjectPtr<ASRStationGenerator> Generator;
	TWeakObjectPtr<ASRCoverActor> LowCover;
	FString PickNote;

	FVector SpawnLocation = FVector::ZeroVector;
	FVector StandPoint = FVector::ZeroVector;
	float BridgeMinX = 0.0f;
	float BridgeMaxX = 0.0f;
	float BridgeMinY = 0.0f;
	float BridgeMaxY = 0.0f;
	float SpawnYaw = 0.0f;
	float WalkStandDist = 0.0f;
	float WalkTravel = 0.0f;
	float WalkGap = 0.0f;
	bool bStandReached = false;
	bool bWalkReached = false;

	// Low-cover settle samples: the low-ready crouch and rifle hold must hold every frame.
	int32 SettleFrames = 0;
	bool bSettleInCover = true;
	bool bSettleBody = true;
	bool bSettleWeapon = true;
	FString FirstSettleIssue;

	TArray<FKey> DownKeys;
	FKey PendingReleaseKey;
	float PendingReleaseTime = 0.0f;

	// Pose frames saved after the settle: play camera, side view and rear three-quarter view.
	UPROPERTY()
	TObjectPtr<ACameraActor> CaptureCamera;
	UPROPERTY()
	TObjectPtr<UPointLightComponent> CaptureLight;
	int32 CaptureIndex = 0;
	int32 CapturedFrames = 0;
	bool bCaptureSetup = false;
	bool bShotRequested = false;
	float CaptureSetupTime = 0.0f;
	float ShotRequestTime = 0.0f;
};
