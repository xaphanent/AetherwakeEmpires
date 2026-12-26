#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "SRStationCoverTest.generated.h"

class ACameraActor;
class ASRCoverActor;
class ASRMarineCharacter;
class ASRStationGenerator;
class ASRWeaponBase;
class USRCoverComponent;
class USRWeaponAnimComponent;
class UPointLightComponent;

/**
 * Live in-game check that station cover pieces are enterable cover on L_Station.
 *
 * Start with -SRStationCoverTest on L_Station. The harness waits for the generated station,
 * checks that every cover piece is a live ASRCoverActor with cover slots and that at least
 * one is high cover, then plays the approach with the real keys: the Marine walks forward
 * from the Bridge PlayerStart with W, stops at the high-cover piece and presses the cover
 * key (Space). The Bridge piece is a 150 cm wall: it checks that the Marine holds the low-ready
 * crouch behind it (crouched for cover, crouch cover body animation, weapon behind the face
 * and under the rim, firing blocked until the Marine leans out; a wall is never fired over
 * the top). It then holds a watch loop in cover: the Marine leans out past the right side edge
 * with the real aim and strafe keys (RMB + D), fires with the trigger key (LMB), and slides
 * back to the middle, twice. Every frame samples the weapon box against the cover slab (top
 * and center against the wall rim, separation from the slab, loop position, aim sway, lean)
 * and frames are saved across the loop from a side camera and the normal play camera. Writes
 * Saved/StationCoverReport.txt, Saved/StationCover_WallCover.png and Saved/StationCover_Watch_*.png.
 */
UCLASS()
class AETHERWAKEEMPIRES_API ASRStationCoverTest : public AActor
{
	GENERATED_BODY()

public:
	ASRStationCoverTest();

	virtual void Tick(float DeltaSeconds) override;

protected:
	enum class EPhase : uint8
	{
		WaitForWorld,
		IdleSettle,
		WalkToCover,
		PressCover,
		CoverSettle,
		ShotWait,
		Watch,
		Finished
	};

	void BeginPhase(EPhase NewPhase, float Duration);
	void SetKey(const FKey& Key, bool bDown);
	void TapKey(const FKey& Key);
	void ReleasePendingKey();
	void ReleaseAllInput();
	void InspectStationCovers();
	void CheckStandingHighCover(const USRCoverComponent* CoverComp, const ASRWeaponBase* Weapon, const USRWeaponAnimComponent* Anim);
	bool IsStandingCoverBody() const;
	void RequestShot(const FString& FileName);
	bool ShotFinished() const;
	void StartWatch();
	void TickWatch(APlayerController* PC, const USRCoverComponent* CoverComp, const ASRCoverActor* High,
		const ASRWeaponBase* Weapon, const USRWeaponAnimComponent* Anim);
	void SetupWatchCamera(APlayerController* PC, bool bPlayCamera);
	void FinishWatch();
	FString ShotPath(const FString& FileName) const;
	APlayerController* GetPC() const;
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
	bool bCoverPressed = false;
	bool bHeadless = false;

	TArray<FString> Results;
	int32 Checks = 0;
	int32 Failures = 0;

	TWeakObjectPtr<ASRMarineCharacter> Marine;
	TWeakObjectPtr<ASRStationGenerator> Generator;
	TWeakObjectPtr<ASRCoverActor> HighCover;

	FVector SpawnLocation = FVector::ZeroVector;
	float SpawnYaw = 0.0f;
	float WalkTravel = 0.0f;
	float WalkGap = 0.0f;
	bool bWalkReached = false;

	// Wall cover samples: the low-ready weapon must stay under the rim through the settle.
	float SampledTopMin = TNumericLimits<float>::Max();
	float SampledTopMax = -TNumericLimits<float>::Max();
	float SampledCenterMin = TNumericLimits<float>::Max();
	int32 SampledFrames = 0;

	TArray<FKey> DownKeys;
	FKey PendingReleaseKey;
	float PendingReleaseTime = 0.0f;

	bool bShotRequested = false;
	bool bShotDone = false;
	FString ShotFile;

	// Watch phase: the low-ready crouch hold behind the wall, then two lean-out cycles past
	// the side edge with aim + strafe and fire, then back to the middle.
	UPROPERTY()
	TObjectPtr<ACameraActor> CaptureCamera;
	UPROPERTY()
	TObjectPtr<UPointLightComponent> CaptureLight;
	float WatchTopMin = 0.0f;
	float WatchTopMax = 0.0f;
	float WatchCenterMin = 0.0f;
	float WatchCenterMax = 0.0f;
	float WatchPitchMin = 0.0f;
	float WatchPitchMax = 0.0f;
	float WatchYawMin = 0.0f;
	float WatchYawMax = 0.0f;
	float WatchMaxStepTop = 0.0f;
	float WatchWrapStepMax = 0.0f;
	float WatchRestMaxStepTop = 0.0f;
	float WatchRestWrapStepMax = 0.0f;
	float WatchRestTopMin = 0.0f;
	float WatchRestTopMax = 0.0f;
	float WatchPrevTop = 0.0f;
	float WatchPrevPos = 0.0f;
	int32 WatchTopDir = 0;
	int32 WatchTopTurns = 0;
	int32 WatchRestTopDir = 0;
	int32 WatchRestTopTurns = 0;
	int32 WatchLoopWraps = 0;
	int32 WatchRestWraps = 0;
	int32 WatchSamples = 0;
	int32 WatchRestSamples = 0;
	int32 WatchShotsTaken = 0;
	int32 WatchShotsFailed = 0;
	bool bWatchStateOk = true;
	bool bWatchPrevRest = false;
	bool bWatchShotPending = false;
	float WatchShotStart = 0.0f;
	FString WatchShotFile;

	// Lean-out and fire watch samples: weapon clearance from the cover slab and lean values.
	int32 WatchEventIndex = 0;
	bool bWatchRestTapDone = false;
	int32 WatchRestAmmoBefore = 0;
	int32 WatchRestAmmoAfter = 0;
	bool bWatchRestBlockedBefore = false;
	float WatchRestLean = 0.0f;
	float WatchLeanMax = 0.0f;
	float WatchOffsetMax = 0.0f;
	int32 WatchLeanFrames = 0;
	int32 WatchLeanOpenFrames = 0;
	int32 WatchClearFrames = 0;
	int32 WatchOverlapFrames = 0;
	float WatchClearMin = 0.0f;
	float WatchLeanClearMin = 0.0f;
	float WatchRimClearMin = 0.0f;
	float WatchBeyondEdgeMax = 0.0f;
	int32 WatchFireAmmoBefore[2] = { 0, 0 };
	int32 WatchFireAmmoAfter[2] = { 0, 0 };
	float WatchFireLean[2] = { 0.0f, 0.0f };
	float WatchFireLeanEnd[2] = { 0.0f, 0.0f };
	float WatchFireOffset[2] = { 0.0f, 0.0f };
	bool WatchFireAllowed[2] = { false, false };
	bool WatchFireAllowedEnd[2] = { false, false };
	bool WatchFireInCover[2] = { false, false };
	bool WatchFirePose[2] = { false, false };
	float WatchFinalLean = 1.0f;
	bool bWatchFinalBlocked = false;
	bool bWatchFinalInCover = false;
};
