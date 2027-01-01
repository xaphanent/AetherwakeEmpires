#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "InputCoreTypes.h"
#include "SRCoverSelfTest.generated.h"

class ACameraActor;
class APlayerController;
class APawn;
class ASRCoverActor;
class ASRMarineCharacter;

/**
 * Debug harness for the cover pillar. It plays the cover loop in the blockout map with real
 * key input: every press goes through the PlayerController and Enhanced Input, the same path
 * a keyboard uses. It checks the world, not maths, and logs every step.
 *
 * Start the game with -SRCoverSelfTest. The harness writes Saved/SelfTestReport.txt,
 * logs each PASS / FAIL and each step, and quits the game.
 */
UCLASS()
class AETHERWAKEEMPIRES_API ASRCoverSelfTest : public AActor
{
	GENERATED_BODY()

public:
	ASRCoverSelfTest();

	virtual void BeginPlay() override;
	virtual void Tick(float DeltaSeconds) override;

protected:
	enum class EPhase : uint8
	{
		WaitForPawn,
		EnterCover,
		SlideStartWait,
		SlideAlongCover,
		Lean,
		SlideLeftCheck,
		ExitCover,
		VaultPrepare,
		VaultFlight,
		CoverToCoverPrepare,
		BlockedDash,
		OccupiedDashWait,
		ClearDashPrepare,
		CoverToCoverTravel,
		Finished
	};

	void BeginPhase(EPhase NewPhase, float Duration);
	void Check(bool bCondition, const FString& Step, const FString& Detail);
	void LogStep(const FString& Step, const FString& Detail);
	void Finish();
	void WriteReport() const;

	bool ResolveTargets();
	void PrepareMarineAt(const FVector& Location, float YawDegrees);

	/** Occupy one slot with a test pawn, so a co-op partner is simulated. */
	void OccupySlot(ASRCoverActor* Cover, int32 SlotIndex);
	/** Fill every slot except the one the coming dash will pick, so the dash can start. */
	void OccupyAllButOneSlot(ASRCoverActor* Cover, const FVector& Direction);
	/** Fill every slot that is still free. */
	void OccupyRemainingSlots(ASRCoverActor* Cover);
	void ReleaseOccupants();

	// ---------------------------------------------------------------- real input
	/** Send one key event through the PlayerController, the same path a keyboard uses. */
	void SetKeyDown(const FKey& Key, bool bDown);
	/** Press now and release on the next tick, like a key tap. */
	void TapKey(const FKey& Key);
	/** Hold one movement key (W, A, S or D) and release the other movement keys. */
	void HoldMove(const FKey& Key);
	void ReleaseAllInput();
	void ProcessTapReleases();
	APlayerController* GetPC() const;

	FString DescribeState() const;
	ASRCoverActor* FindCoverByLabel(const FString& Fragment) const;
	FVector FaceCentre(const ASRCoverActor* Cover) const;
	float DistanceOutsideFace(const ASRCoverActor* Cover) const;

	/** -SRCoverCapture saves three frames of the slide: start, peak and stop. */
	bool bCaptureFrames = false;
	/** -SRVaultCapture saves full-body frames of the vault and the idle after it. */
	bool bVaultCaptureFrames = false;
	bool bShotVaultBefore = false;
	bool bShotVaultStart = false;
	bool bShotVaultEarly = false;
	bool bShotVaultMid = false;
	bool bShotVaultLate = false;
	bool bShotVaultLanding = false;
	bool bShotVaultIdle = false;
	TWeakObjectPtr<ACameraActor> VaultCaptureCamera;
	void SetupVaultCaptureCamera();
	void RequestVaultFrame(const TCHAR* FileName, bool& bDone) const;
	bool bShotSlideStart = false;
	bool bShotSlidePeak = false;
	bool bShotSlideBrake = false;
	bool bShotSlideStop = false;
	bool bShotSlideEaseStart = false;
	bool bShotSlideEaseMid = false;
	bool bShotSlideEaseRest = false;
	/** Guards the curve so a run writes it once. */
	bool bSlideCurveWritten = false;
	/** Largest distance the pawn moved along the face during the slide. */
	float SlidePeakDelta = 0.0f;
	void RequestSlideFrame(const TCHAR* FileName, bool& bDone) const;
	/** Writes the slide offset samples to the run log as a curve, one line every 0.02 s. */
	void WriteSlideCurve();
	/** Finds the slow-down start from the sampled curve, without a smoothing window. */
	void FindSlideBrakeStart();
	/** Adds the slide distance and brake numbers to the report and saves SlideBrake.csv. */
	void WriteSlideBrake();

	EPhase Phase = EPhase::WaitForPawn;
	float PhaseTime = 0.0f;
	float PhaseDuration = 0.0f;
	float TotalTime = 0.0f;
	bool bFinished = false;

	TArray<FString> Results;
	int32 Checks = 0;
	int32 Failures = 0;

	TWeakObjectPtr<ASRMarineCharacter> Marine;
	TWeakObjectPtr<ASRCoverActor> LowCover;
	TWeakObjectPtr<ASRCoverActor> VaultCover;
	TWeakObjectPtr<ASRCoverActor> DashTarget;

	float SlideStartOffset = 0.0f;
	FVector SlideStartLocation = FVector::ZeroVector;
	/** +1 when the slide moves along increasing CoverOffset, -1 when it decreases. */
	float SlideTravelSign = 1.0f;
	/** Slide offset samples (absolute time, cm along the face) for the brake numbers. */
	TArray<float> SlideSampleTimes;
	TArray<float> SlideSampleOffsets;
	/** Per-tick slide rate, in cm/s, for the curve written to the run log. */
	TArray<float> SlideSampleRates;
	bool bSlideSampled = false;
	/** Watch for the stop after the slide phase, while D is still held. */
	bool bSlideBrakeWatch = false;
	bool bSlideStopMeasured = false;
	/** Time the slide reached rest, so the camera can settle before the lean check. */
	float SlideRestTime = -1.0f;
	float SlideDistance = 0.0f;
	float SlideEndSpeed = 0.0f;
	float SlideEndOffset = 0.0f;
	float SlideEndTime = 0.0f;
	float SlideStopDistance = 0.0f;
	float SlideStopSeconds = 0.0f;
	/** Last tick where the offset really moved: the end speed and the stop start from it. */
	float LastMoveTime = -1.0f;
	float LastMoveOffset = 0.0f;
	float LastMoveRate = 0.0f;
	/** Fastest real slide rate of this slide, so the brake frame can use half of it. */
	float SlidePeakRate = 0.0f;
	/** Last moving frame at the end of the slide phase, kept as a fallback stop reference. */
	float EndRefTime = -1.0f;
	float EndRefOffset = 0.0f;
	/** Cruise speed over the last 0.03 s of samples, to find where the ease-out starts. */
	float SpeedOverWindow(float Now, float OffsetNow, float Window) const;
	float SlideCruiseSpeed = 0.0f;
	/** Tick where the smoothed speed first drops under the cruise speed: the brake starts here. */
	float BrakeRefTime = -1.0f;
	float BrakeRefOffset = 0.0f;
	bool bSlowing = false;
	float SlideLastOffset = 0.0f;
	float SlideLastTime = 0.0f;
	float SlideSteadySince = -1.0f;
	FVector LeanStartCamera = FVector::ZeroVector;
	int32 VaultSlot = INDEX_NONE;
	/** Lowest gap between the capsule bottom and the crate top while the vault overlaps the crate. */
	float VaultLowestClearance = 0.0f;
	int32 VaultClearanceSamples = 0;

	/** Test pawns that hold cover slots for the occupied-slot arrival case. */
	TArray<TWeakObjectPtr<APawn>> Occupants;

	/** Keys held right now, so a phase change cannot leave one down. */
	TArray<FKey> DownKeys;
	/** Keys to release on the next tick (one-frame taps). */
	TArray<FKey> TapKeys;
	FKey MoveKey;

	/** Where the Marine stood when W went down, to prove the key reached the game. */
	FVector InputProbeStart = FVector::ZeroVector;

	/** Input presses fire once per phase, like a key tap. Held every tick they would repeat. */
	bool bPhaseActed = false;
	bool bLeanCameraRecorded = false;
	bool bLeanInputRestored = false;
	bool bDashStartChecked = false;
	bool bOccupiedDashChecked = false;
	bool bVaultReentryPressed = false;
	bool bVaultReentryChecked = false;
	bool bVaultRunningAtPress = false;
};
