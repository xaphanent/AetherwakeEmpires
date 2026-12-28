#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "InputCoreTypes.h"
#include "SRNetCoverObserver.generated.h"

class ACameraActor;
class ASRCoverActor;
class ASRMarineCharacter;
class ASRWeaponBase;
class USRCoverComponent;

/** Tracks the vault animation on one client copy for its one vault in the test. */
struct FSRClientVaultAnimationState
{
	bool bVaultSeen = false;
	bool bVaultActive = false;
	bool bAnimationSeen = false;
	bool bAnimationActive = false;
	bool bSettled = false;
	int32 PlayCountBefore = -1;
	int32 FinalPlayCount = -1;
	float VaultStartTime = -1.0f;
	float ArcEndTime = -1.0f;
	float AnimationStartTime = -1.0f;
	float StoppedTime = -1.0f;
	bool bFinalPlaying = false;
	FString ClipName;
	FString AssetName;
};

/**
 * Client half of the two-player cover replication check.
 *
 * A real client starts with -SRNetObserver and connects to a listen server that runs
 * -SRNetCoverTest. This actor lives in the client world only. It watches the other
 * player's Marine (the replicated copy, not a local pawn) and reports what it sees:
 * the cover snap, the vault state, and the cover-to-cover arrival.
 *
 * Writes Saved/NetObserveReport.txt and quits the client.
 */
UCLASS()
class AETHERWAKEEMPIRES_API ASRNetCoverObserver : public AActor
{
	GENERATED_BODY()

public:
	ASRNetCoverObserver();

	virtual void BeginPlay() override;
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;
	virtual void Tick(float DeltaSeconds) override;

protected:
	void Check(bool bCondition, const FString& Step, const FString& Detail);
	void Finish();
	void WriteReport() const;
	/** True when the local pawn can give Input_Evade a fast ground slide direction. */
	bool IsLocalSlideReady(const ASRMarineCharacter* Local) const;
	/** Record a missed client slide and move on to the vault phase. */
	void FailLocalSlide(ASRMarineCharacter* Local, const TCHAR* Reason);
	/** Sample the vault animation and arc state on one client copy every tick. */
	void SampleVaultAnimation(ASRMarineCharacter* Copy, bool bVaulting, float Now, FSRClientVaultAnimationState& State);
	/** -SRNetCoverCapture: frame the remote Marine's vault and save the post-vault idle frame. */
	void UpdateRemoteVaultCapture(float Now);
	void RequestRemoteVaultFrame(const TCHAR* FileName, bool& bDone);
	/** Test only: write stale replicated cover fields on the owner and run its rep notify. */
	bool ApplyStaleNoneCoverState(USRCoverComponent* Cover);
	/** Test only: inject a stale cover None and a stale server correction during the slide. */
	bool InjectStaleCoverExitCorrection(ASRMarineCharacter* Local);
	/** Test only: inject only the stale cover None; the stale correction comes over the network. */
	bool InjectStaleExitCoverNone(ASRMarineCharacter* Local);
	ASRMarineCharacter* FindRemoteMarine() const;
	ASRMarineCharacter* FindLocalMarine() const;
	ASRCoverActor* FindCoverByLabel(const FString& Fragment) const;
	/** Largest test vault cover this Marine can clear: Vault_C, or Low_A for the Heavy preset. */
	ASRCoverActor* ResolveVaultCover() const;
	/** Real key input for this client's own pawn, through its PlayerController. */
	void SetLocalKey(const FKey& Key, bool bDown);
	/** Test hook: send a start key now, or stall/delay it for the focused latency cases. */
	void PressStartKey(const FKey& Key);
	/** Face the cover and press W + Space to enter or vault it. */
	void FaceCoverAndEnter(const ASRCoverActor* Cover);
	/** Ground-dash case: spawn this client's copy of the ramp and step on its dash line. */
	void SpawnGroundProps(const FVector& Lane);
	bool bGroundPropsSpawned = false;
	bool bClientBoardSpawned = false;
	FString CurrentCoverName(const ASRMarineCharacter* Marine) const;

	bool bFinished = false;
	/** Optional -SRLag / -SRLoss / -SRStall / -SRSlideStall, to run this client with a slow link or a slow frame. */
	bool bLagApplied = false;
	bool bLossApplied = false;
	int32 AppliedLagMs = 0;
	bool bStallApplied = false;
	bool bSlideStallApplied = false;
	/** Focused start-latency hooks: observer hitch or a real delay across slide, vault and dash starts. */
	int32 ObserverStartStallMs = 0;
	int32 ObserverStartDelayMs = 0;
	int32 StartHookCount = 0;
	bool bStartKeyPending = false;
	FKey PendingStartKey;
	float PendingStartQueueElapsed = 0.0f;
	int32 PendingStartTicksLeft = 0;
	float Elapsed = 0.0f;
	float NoPawnTime = 0.0f;

	TArray<FString> Results;
	TArray<FString> SeenCovers;
	int32 Checks = 0;
	int32 Failures = 0;

	bool bSawVaulting = false;
	bool bSawDashArrival = false;
	/** Tall wall cover (Cover_Wall_D): the snap, the cover crouch and the stand-back as replicated. */
	bool bSawTallWall = false;
	int32 TallWallSamples = 0;
	bool bTallWallCrouchedAll = true;
	float TallWallFaceDistance = 0.0f;
	float TallWallExpectedDistance = 0.0f;
	float TallWallFaceErrorMax = 0.0f;
	/** The replicated copy left the tall wall, and its cover crouch was off after leaving. */
	bool bSawTallWallLeave = false;
	bool bTallWallCrouchDropped = false;
	/** The replicated copy dashed out of the tall wall and landed in Cover_C2C_G. */
	bool bSawTallWallDash = false;
	bool bSawTallWallDashArrival = false;
	/** Tall-wall case (-SRTallCover): Cover_Wall_D is the snap cover; only the tall-wall checks run. */
	bool bTallCoverMode = false;
	/** Wall-snap case (-SRWallSnap): this client snaps onto Cover_Wall_D instead of Cover_High_B. */
	bool bWallSnapMode = false;
	/** The tall-wall checks, shared by the normal case and the tall-wall case. */
	void CheckTallWall(const FString& SeenList);
	FVector FirstSnapLocation = FVector::ZeroVector;
	FVector LastLocation = FVector::ZeroVector;
	bool bHaveFirstSnap = false;

	/** Dash path sampling: the same bounds and step rules as the vault. */
	bool bDashSampling = false;
	bool bDashLeftBounds = false;
	bool bDashJumped = false;
	int32 DashSamples = 0;
	/** Largest step while the dash is running, and the step of the final snap to the slot. */
			float MaxDashTravelStep = 0.0f;
		float MaxDashTravelStepGap = 0.0f;
		float MaxDashTravelStepLimit = 60.0f;
		float DashSnapStep = 0.0f;

	FVector DashStartSample = FVector::ZeroVector;
	FVector DashEndSample = FVector::ZeroVector;
			double LastDashSampleTime = -1.0;
		float LastDashSampleFrameDelta = 0.0f;

	/** A large step held until the next sample shows whether it is the arrival snap. */
	bool bHasPendingDashJump = false;
			float PendingDashJumpStep = 0.0f;
		float PendingDashJumpGap = 0.0f;
		float PendingDashJumpLimit = 60.0f;
		FVector PendingDashJumpFrom = FVector::ZeroVector;

	/** Vault animation on the other player's copy and on this client's own copy. */
	FSRClientVaultAnimationState RemoteVaultAnim;
	FSRClientVaultAnimationState LocalVaultAnim;

	/** -SRNetCoverCapture: optional frames of the other player's Marine after its vault. */
	bool bRemoteVaultCapture = false;
	bool bRemoteVaultCaptureDone = false;
	bool bShotRemoteVaultIdle = false;
	TWeakObjectPtr<ACameraActor> RemoteVaultCaptureCamera;

	/** Vault path sampling: the client checks every frame, not only the first vault frame. */
	bool bVaultSampling = false;
	bool bVaultLeftBounds = false;
	bool bVaultJumped = false;
	bool bHavePreviousLocation = false;
	int32 VaultSamples = 0;
	float MaxVaultStep = 0.0f;
	float MaxVaultStepGap = 0.0f;
	float MaxVaultStepLimit = 100.0f;
	double LastVaultSampleTime = -1.0;
	float LastVaultSampleFrameDelta = 0.0f;
	FVector PreviousTickLocation = FVector::ZeroVector;
	FVector VaultStartSample = FVector::ZeroVector;
	FVector VaultEndSample = FVector::ZeroVector;

	/** Slide, firing and death of the other player's copy. */
	bool bSawSlide = false;
	bool bRemoteSlideStartCaptured = false;
	bool bRemoteSlideEndCaptured = false;
	FVector SlideStartLocation = FVector::ZeroVector;
	FVector SlideEndLocation = FVector::ZeroVector;
	bool bHaveRemoteAmmo = false;
	int32 LastRemoteAmmo = 0;
	bool bSawHostFire = false;
	bool bSawHostDeath = false;
	float DeathSeenTime = 0.0f;
	bool bHostAmmoChecked = false;
	int32 HostAmmoAtDeath = 0;
	bool bHostAmmoDroppedAfterDeath = false;

	/** This client fires its own rifle, to prove the reliable firing RPC crosses the link. */
	bool bOwnFireDone = false;
	int32 OwnFirePhase = 0;
	float OwnFireTime = 0.0f;
	int32 OwnAmmoBefore = 0;
	int32 OwnAmmoAtRelease = 0;
	bool bOwnFireDropped = false;
	int32 OwnAmmoAfterFire = 0;
	bool bOwnPitchRose = false;
	bool bOwnKickPerShot = false;
	float OwnPitchBefore = 0.0f;
	float OwnPitchAfter = 0.0f;
	/** Pitch since the press, sampled every frame of this client's own burst. */
	TArray<float> OwnKickPitches;
	/** Wall time and frame delta of each sample in `OwnKickPitches`, so a slow frame is not read as a wrong kick. */
	TArray<double> OwnKickWallTimes;
	TArray<float> OwnKickFrameDeltas;
	float OwnFirePressTime = 0.0f;
	float OwnFireReleaseTime = 0.0f;
	double OwnFirePressWallTime = 0.0;
	double OwnFireReleaseWallTime = 0.0;
	float OwnFirePressFrameDelta = 0.0f;
	/** Steps of the curve that are not a whole per-shot kick, with their size and gap. */
	FString OwnKickBadSteps;
	/** Kicks seen in the same window as the final pitch. */
	int32 OwnKickShots = 0;
	/** Longest gap between kick samples, and the most shots the allowance lets it hide. */
	float OwnKickMaxGap = 0.0f;
	int32 OwnKickMaxGapShots = 0;
	float OwnLastPitch = 0.0f;
	bool bOwnFireStopped = false;
	bool bOwnFireKeyDown = false;

	/** This client slides and vaults its own pawn with real keys, and checks the local result. */
	int32 ClientMovePhase = 0;
	/** Time of the last phase change, used for the wait logs. */
	float ClientMoveTime = 0.0f;
	float SnapConfirmStartTime = -1.0f;
	bool bSawLocalVaulting = false;
	int32 PredictedSlot = INDEX_NONE;
	int32 CorrectedSlot = INDEX_NONE;
	float ClientSlotSide = 0.0f;
	bool bClientSlotCorrected = false;
	float OwnSlideDistance = 0.0f;
	FVector OwnSlideStart = FVector::ZeroVector;
	FVector OwnSlideTarget = FVector::ZeroVector;
	bool bOwnSlideTargetCaptured = false;
	/** Local end positions, compared with the server's reflected copy. */
	FVector OwnSlideEndLocal = FVector::ZeroVector;
	FVector OwnSlideObservedEndLocal = FVector::ZeroVector;
	bool bOwnSlideObservedEndCaptured = false;
	FVector OwnSlideMidLocal = FVector::ZeroVector;
	float OwnSlideStartWorldTime = -1.0f;
	float OwnSlideEndWorldTime = -1.0f;
	TArray<FVector> OwnSlidePath;
	bool bLocalSlideActive = false;
	bool bOwnSlideEndSeen = false;
	bool bOwnSlideEndCaptured = false;
	bool bOwnSlideMidSeen = false;
	bool bPostSlideWalkActive = false;
	float PostSlideWalkStart = -1.0f;
	FString OwnSlideFailureDetail;
	float SlideAgreementDistance = -1.0f;
	/** Slide length each side ran, printed with the agreement check. */
	float SlideAgreementLocalDistance = -1.0f;
	float SlideAgreementServerDistance = -1.0f;
	float VaultAgreementDistance = -1.0f;
	bool bOwnVaultDone = false;
	bool bOwnVaultSeen = false;
	float VaultKeyTime = -1.0f;
	float VaultAttemptTime = -1.0f;
	float OwnVaultLatency = -1.0f;

	/** The client's own vault arc, sampled every tick from the local pawn. */
	int32 OwnVaultSamples = 0;
	int32 OwnVaultJumpSamples = 0;
	float OwnVaultMaxStep = 0.0f;
	float OwnVaultMaxStepGap = 0.0f;
	float OwnVaultMaxStepLimit = 100.0f;
	double OwnVaultLastSampleTime = -1.0;
	float OwnVaultLastSampleFrameDelta = 0.0f;
	FVector OwnVaultFirstLocation = FVector::ZeroVector;
	FVector OwnVaultLastLocation = FVector::ZeroVector;
	float CoverExitStartTime = -1.0f;
	float SlideApproachStartTime = -1.0f;
	float SlidePressStartTime = -1.0f;
	float SlideKeyTime = -1.0f;
	float SlideKeyLatencyTime = -1.0f;
	float SlidePrimeTime = -1.0f;
	bool bSlideRetryKeyUp = false;
	bool bSlideShiftPending = false;
	/** Hold Space across frames so the press is not lost with a same-tick release. */
	float SpaceKeyUpTime = -1.0f;
	float SpaceReleaseTime = -1.0f;
	float OwnSlideLatency = -1.0f;
	float OwnVaultOffset = 0.0f;
	FVector OwnVaultLanding = FVector::ZeroVector;

	/** This client dashes its own pawn from cover to cover, on the owner path. */
	bool bSawOwnDash = false;
	bool bOwnDashAtOnce = false;
	/** Time of the Shift press and of the first local CoverToCover state after it. */
	float OwnShiftTime = -1.0f;
	float OwnShiftWorldTime = -1.0f;
	float OwnDashLandingWorldTime = -1.0f;
	float OwnCoverEntryWorldTime = -1.0f;
			float OwnDashSeenTime = -1.0f;
		double OwnDashLastSampleTime = -1.0;
		float OwnDashLastSampleFrameDelta = 0.0f;
		bool bHaveLocalPreviousTick = false;
		FVector LocalPreviousTickLocation = FVector::ZeroVector;
		double LocalPreviousTickTime = -1.0;
		float LocalPreviousTickFrameDelta = 0.0f;

	bool bOwnDashArrived = false;
	bool bOwnDashDone = false;
	bool bOwnDashSpotReported = false;
	float OwnDashDistance = 0.0f;
	/** The client's own dash, sampled every tick to catch a jump. */
	int32 OwnDashSamples = 0;
	float OwnDashMaxStep = 0.0f;
	/** Where and in which frame the largest dash step happened. */
	FVector OwnDashMaxStepLocation = FVector::ZeroVector;
	FVector OwnDashMaxStepFrom = FVector::ZeroVector;
	float OwnDashMaxStepFrame = 0.0f;
	/** Time since the previous sample for the largest step, and that sample's limit. */
	float OwnDashMaxStepGap = 0.0f;
	float OwnDashMaxStepLimit = 60.0f;
	int32 OwnDashMaxStepSample = 0;
	int32 OwnDashJumpSamples = 0;
	FVector OwnDashFirstLocation = FVector::ZeroVector;
	FVector OwnDashLastLocation = FVector::ZeroVector;
	FVector OwnDashStart = FVector::ZeroVector;
	FVector OwnDashLanding = FVector::ZeroVector;

	/** Nearest board on the dash line, for the blocked-dash case. Invalid on a clear lane. */
	TWeakObjectPtr<class ASRShootTarget> OwnBlockBoard;
	float OwnBlockMinGap = -1.0f;
	float OwnBlockFinalGap = -1.0f;

	/** The client snaps to a cover with every slot taken and must drop that prediction. */
	int32 ClientRejectPhase = 0;
	float ClientRejectTime = 0.0f;
	float ClientRejectStartTime = -1.0f;
	bool bClientRejectAtStand = false;
	bool bClientRejectTimedOut = false;
	bool bClientRejectTried = false;
	bool bClientRejectPredicted = false;
	bool bClientRejectNotInCover = false;
	bool bClientRejectDone = false;
	bool bClientRejectChecked = false;
	FString ClientRejectDetail;

	/** This client snaps itself into cover and checks the result before the server replies. */
	bool bClientSnapChecked = false;
	bool bClientSnapSeen = false;
	int32 ClientSnapPhase = 0;
	float ClientSnapTime = 0.0f;
	float ClientSnapDistance = 0.0f;

	/** -SRSnapSlideRace: stale None during the snap plus a delayed server sprint update at slide start. */
	bool bSnapSlideRaceMode = false;
	bool bRaceSprintScheduled = false;
	bool bRaceSprintObserved = false;
	bool bRaceSprintDropped = false;
	bool bRaceSprintKeptAtSlideKey = false;
	float RaceSprintKeySpeed = 0.0f;
	float RaceServerUpdateSeenTime = -1.0f;
	float RaceSlideKeyTime = -1.0f;
	bool bRaceUpdateDuringSlideStart = false;
	/** -SRStaleSnap: deterministic stale None check during the client's own snap wait. */
	bool bStaleSnapMode = false;
	bool bStaleSnapStarted = false;
	bool bStaleSnapWaitingBefore = false;
	bool bStaleSnapApplied = false;
	bool bStaleSnapStillWaiting = false;
	bool bStaleSnapKept = false;
	bool bStaleSnapReleased = false;
	bool bStaleSnapDone = false;
	bool bStaleSnapTimedOut = false;
	/** -SRStaleExitCorrection: stale cover None plus stale server correction around cover exit. */
	bool bStaleExitCorrectionMode = false;
	/** -SRStaleExitCorrectionNet: stale cover None locally, stale correction sent by the server over the link. */
	bool bStaleExitCorrectionNetMode = false;
	bool bStaleExitInjected = false;
	bool bStaleExitCoverNoneApplied = false;
	bool bStaleExitIgnoreHeld = false;
	float bStaleExitMoveBackCm = 0.0f;
	float StaleSnapTime = 0.0f;
	float StaleSnapReleaseTime = 0.0f;
	int32 StaleSnapSlot = INDEX_NONE;
	FVector StaleSnapLocation = FVector::ZeroVector;
	FString StaleSnapWaitingDetail;
	FString StaleSnapAliveDetail;
};
