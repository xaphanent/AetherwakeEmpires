#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "InputCoreTypes.h"
#include "SRNetCoverTest.generated.h"

class APlayerController;
class APawn;
class ASRCoverActor;
class ASRMarineCharacter;

/**
 * Server half of the two-player cover replication check.
 *
 * Start a listen server with -SRNetCoverTest and join it with a real client that runs
 * -SRNetObserver (Scripts/run_net_cover_test.ps1 does both). This actor waits for the
 * second player, then drives the host Marine into cover, over a vault and through a
 * cover-to-cover dash. The client reports what its replicated copy did.
 *
 * The server writes Saved/NetCoverTestReport.txt; the client writes Saved/NetObserveReport.txt.
 */
UCLASS()
class AETHERWAKEEMPIRES_API ASRNetCoverTest : public AActor
{
	GENERATED_BODY()

public:
	ASRNetCoverTest();

	virtual void BeginPlay() override;
	virtual void Tick(float DeltaSeconds) override;

protected:
	enum class EStep : uint8
	{
		WaitForPlayers,
		Snap,
		VaultEnter,
		VaultFlight,
		DashPrepare,
		DashWait,
		ClientSnap,
		ClientSlideWait,
		ClientVaultPrepare,
		ClientVaultWait,
		ClientDashPrepare,
		ClientDashWait,
		ClientRejectPrepare,
		ClientRejectWait,
		SlidePrepare,
		SlideWait,
		TallSnapPrepare,
		TallWallWait,
		TallLeave,
		TallDashSnap,
		TallDashWait,
		TallDashLeave,
		FireStart,
		DeathStart,
		DeathWait,
		Hold,
		Finished
	};

	void BeginStep(EStep NewStep, float Duration);
	void Check(bool bCondition, const FString& Step, const FString& Detail);
	void Finish();
	void WriteReport() const;

	ASRMarineCharacter* GetMarine() const;
	ASRMarineCharacter* FindOtherMarine() const;
	/** Record the first snap and slide states seen on the server copy, before step logic. */
	void RecordClientFirstStates(ASRMarineCharacter* Client);
	/** Sample the client pawn's slide on the server copy, outside the character class. */
	void SampleClientSlide(ASRMarineCharacter* Client);
	ASRCoverActor* FindCoverByLabel(const FString& Fragment) const;
	/** Server only. Puts a non-replicated pawn in every free slot, so the client cannot know. */
	void FillAllSlots(ASRCoverActor* Cover);
	void PrepareMarineAt(const FVector& Location, float YawDegrees);
	void PrepareOtherMarineAt(const FVector& Location, float YawDegrees, int32 DashAttempt = 0);
	/** The client spot has been sent for this dash step. */
	bool bClientPlacedOnce = false;
	/** Dash placement tries in ClientDashPrepare, including re-applies. */
	int32 ClientDashPlacementCount = 0;
	float ClientDashLastPlaceTime = -1.0f;
	bool bClientDashPlacementLogged = false;
	void FaceDirection(const FVector& Direction);
	/** Test only: send a real movement correction from before the cover exit over the network. */
	void SendStaleExitNetCorrection(ASRMarineCharacter* Client);

	// Real key input: every press goes through the PlayerController and Enhanced Input,
	// the same path a keyboard uses. No debug handlers.
	APlayerController* GetPC() const;
	void SetKeyDown(const FKey& Key, bool bDown);
	void TapKey(const FKey& Key);
	void HoldMove(const FKey& Key);
	void ReleaseAllInput();
	void ProcessTapReleases();

	FString CurrentCoverName() const;
	float DistanceOutsideFace(const ASRCoverActor* Cover) const;

	int32 CountPlayers() const;

	EStep Step = EStep::WaitForPlayers;
	float StepTime = 0.0f;
	/** StepTime of the last action or state transition, for condition timeouts. */
	float StepTransitionTime = 0.0f;
	float StepDuration = 0.0f;
	void MarkStepTransition() { StepTransitionTime = StepTime; }
	bool StepWaitTimedOut(float Timeout) const { return StepTime - StepTransitionTime >= Timeout; }
	bool StepWaitTimedOut() const { return StepWaitTimedOut(StepDuration); }
	float TotalTime = 0.0f;
	bool bFinished = false;
	bool bStepActed = false;
	bool bHostLagApplied = false;
	bool bHostLossApplied = false;

	TArray<FString> Results;
	int32 Checks = 0;
	int32 Failures = 0;

	TWeakObjectPtr<ASRMarineCharacter> Marine;
	/** The client's pawn, seen from the server. */
	TWeakObjectPtr<ASRMarineCharacter> OtherMarine;
	TWeakObjectPtr<ASRCoverActor> LowCover;
	TWeakObjectPtr<ASRCoverActor> VaultCover;
	TWeakObjectPtr<ASRCoverActor> DashCover;
	/** Tall wall on L_CoverTest: the snap, crouch and stand-back over the link. */
	TWeakObjectPtr<ASRCoverActor> TallCover;
	/** Tall-wall dash: the host dashes from Cover_Wall_D to Cover_C2C_G. */
	bool bSawTallDash = false;
	FVector TallDashStartLocation = FVector::ZeroVector;
	int32 TallDashStartSlot = INDEX_NONE;

	FVector SlideStartLocation = FVector::ZeroVector;
	float SlidePeakSpeed = 0.0f;
	int32 AmmoBeforeFire = 0;
	int32 AmmoAfterDeath = 0;
	bool bSlideStartedChecked = false;
	bool bSlideChecksDone = false;
	/** Stop after the slide: distance and time from the end of the burst. */
	float SlideStopStartStep = -1.0f;
	FVector SlideStopStartLocation = FVector::ZeroVector;
	FVector SlideStopEndLocation = FVector::ZeroVector;
	float SlideStopSeconds = -1.0f;
	float SlideStopDistance = -1.0f;
	float SlideEndSpeed = 0.0f;
	bool bSlideStopRecorded = false;
	bool bDeathAmmoRecorded = false;

	/** A server-only pawn holds the slot the client predicts, so the server must pick another. */
	TWeakObjectPtr<APawn> SlotBlocker;
	int32 BlockedSlotIndex = INDEX_NONE;

	/** The cover with every slot taken, for the refused snap. */
	TWeakObjectPtr<ASRCoverActor> RejectCover;
	TArray<TWeakObjectPtr<APawn>> RejectBlockers;
	int32 RejectSlotCount = 0;
	int32 RejectBlockerCount = 0;

	/** The client's own slide and vault, seen on the server's copy of the client pawn. */
	bool bSawClientSlide = false;
	bool bClientSlideCheckLogged = false;
	bool bServerSlideActive = false;
	bool bServerSlideMotionStarted = false;
	bool bServerSlideFinalized = false;
	FVector ServerSlideStartPosition = FVector::ZeroVector;
	TArray<FVector> ServerSlideSamples;
	FVector ClientSlideStartLocation = FVector::ZeroVector;
	FVector ClientSlideDirection = FVector::ZeroVector;
			float ClientSlideEndStepTime = -1.0f;
		bool bClientPostSlideStartCaptured = false;
		FVector ClientPostSlideStartLocation = FVector::ZeroVector;
		FVector ClientPostSlideEndLocation = FVector::ZeroVector;

	float ClientPostSlideDistance = -1.0f;
	bool bSawClientVault = false;

	FVector ClientVaultEndLocation = FVector::ZeroVector;

	/** The client's own owner-side dash, seen on the server's copy. */
	bool bSawClientDash = false;
	/** The client's snap into its snap cover, captured on the first tick the copy is in cover. */
	bool bSawOtherSnap = false;
	int32 OtherSnapSlot = INDEX_NONE;
	FVector OtherSnapLocation = FVector::ZeroVector;
	/** The client copy on the snap cover: cover crouch, and distance from the face at the snap. */
	bool bOtherSnapCoverCrouch = false;
	float OtherSnapFaceDistance = 0.0f;
	float OtherSnapExpectedFace = 0.0f;

	/** Blocked-dash case (-SRBlockDash): a board enters the client's lane after the dash starts. */
	bool bBlockDashMode = false;
	/** Ground-dash case (-SRGroundDash): a gentle ramp and a step enter the lane after the dash starts. */
	bool bGroundDashMode = false;
	/** Client-blocker case (-SRClientBlock): the blocker exists on the client only, never on this copy. */
	bool bClientBlockMode = false;
	/** Tall-wall case (-SRTallCover): Cover_Wall_D is the snap cover; the run stops after the tall leave check. */
	bool bTallCoverMode = false;
	/** Wall-snap case (-SRWallSnap): the client snaps onto Cover_Wall_D instead of Cover_High_B. */
	bool bWallSnapMode = false;
	/** The cover the client is told to snap onto: High_B, or Wall_D in the wall-snap case. */
	FString ClientSnapLabel = TEXT("High_B");
	/** Focused real-link stale cover-exit correction (-SRStaleExitCorrectionNet). */
	bool bStaleExitNetMode = false;
	bool bStaleExitNetSent = false;
	float StaleExitNetServerSlideTime = -1.0f;
	/** Focused sweep-block regression (-SRSweepBlockedStart). */
	bool bSweepBlockedStartMode = false;
	bool bSweepBlockedStartChecked = false;
	/** Negative test: offset the server slide midpoint to prove the progress limit fails. */
	bool bSlideDriftMode = false;
	UPROPERTY()
	TObjectPtr<class ASRShootTarget> BlockBoard = nullptr;
	float BlockMinGap = -1.0f;
	/** Ramp and step of the ground-dash case, and what the server copy did over them. */
	UPROPERTY()
	TObjectPtr<class AStaticMeshActor> RampProp = nullptr;
	UPROPERTY()
	TObjectPtr<class AStaticMeshActor> StepProp = nullptr;
	float RampStartX = 0.0f;
	float RampEndX = 0.0f;
	float StepFaceX = 0.0f;
	float GroundDashMaxX = -1.0e9f;
	float GroundDashZMin = 1.0e9f;
	float GroundDashZMax = -1.0e9f;
	/** Cover state of the server copy, recorded only on the ticks where it changes. */
	TArray<FString> DashCoverFrames;
	/** Ticks the client dash wait has run, so the report still gives the full count. */
	int32 DashCoverFrameCount = 0;
	/** Last recorded state, so a tick that repeats it builds no string and adds no entry. */
	bool bHasDashCoverState = false;
	uint8 LastDashCoverStateCode = 0;
	TWeakObjectPtr<const AActor> LastDashCoverActor;
	int32 LastDashCoverSlot = INDEX_NONE;
	FVector ClientDashLanding = FVector::ZeroVector;

	/** Keys held right now, so a phase change cannot leave one down. */
	TArray<FKey> DownKeys;
	/** Keys to release on the next tick (one-frame taps). */
	TArray<FKey> TapKeys;
	FKey MoveKey;
};
