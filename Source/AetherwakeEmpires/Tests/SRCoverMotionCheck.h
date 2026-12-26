#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "InputCoreTypes.h"
#include "Tests/SRTestHarness.h"
#include "SRCoverMotionCheck.generated.h"

class ACameraActor;
class ASREnemyCharacter;
class ASRMarineCharacter;
class UAnimSequence;
class UPointLightComponent;

/**
 * Short live hand-motion check on the cover test map (L_CoverTest).
 *
 * Start with -SRCoverMotionCheck on /Game/Maps/L_CoverTest in windowed mode. The harness uses
 * the normal player pawn and the normal keys: S to backpedal, right mouse button + W for the
 * aimed run (aiming slows the walk to 280 cm/s, still the Run state), C + W for the crouch
 * walk, T to spawn enemies. It saves a burst of frames
 * through each motion (Saved/CoverMotion_*.png) and writes Saved/CoverMotionReport.txt.
 *
 * Each moving step also measures the foot slide from the live foot bone frames: the planted
 * foot's backward travel against the body over its stance gives the clip stride speed, and the
 * walk-clip steps (crouch-walk and aimed walk) must match the ground speed within 25 cm/s on
 * every family; the cover-family Backpedal steps use the same limit. The aimed forward step
 * (RMB+W) must play the two-hand walk clip, not the upright run clip.
 *
 * Add -SRMotionWeapon=<Rifle|Shotgun|Sniper|Pistol> to run the steps on another weapon family:
 * that weapon is added to the inventory and equipped before the first step, and the body
 * family must follow it. Without it the map's default rifle is used.
 *
 * The enemy section first watches the spawned enemies in normal play and records the clips
 * their AI plays, then plays the enemy backpedal and crouch-walk clips in real time on one
 * spawned enemy, because the enemy AI does not select those clips.
 *
 * The reload clip is driven, not left to the AI decision: one second into the watch the
 * harness sets the watched enemy magazine to 0 and calls the public StartReload(). The
 * reload state and the clip choice stay the real enemy code.
 */
UCLASS()
class AETHERWAKEEMPIRES_API ASRCoverMotionCheck : public AActor
{
	GENERATED_BODY()

public:
	ASRCoverMotionCheck();

	virtual void Tick(float DeltaSeconds) override;

private:
	enum class EPhase : uint8
	{
		WaitForWorld,
		MarineStep,
		EnemySpawn,
		EnemyWatch,
		EnemyClips,
		Finished
	};

	struct FMoveStep
	{
		const TCHAR* Name;
		bool bAim;
		int32 MoveDir; // +1 = W (forward), -1 = S (backward), 0 = no move key
		bool bToggleCrouch;
		float Hold;
		int32 Shots;
	};

	// Live foot frame of a moving step: both foot bones in world space, the floor height
	// under the Marine and the body clip that plays.
	struct FFootSlideFrame
	{
		float Time = 0.0f;
		FVector Body = FVector::ZeroVector;
		FVector FootL = FVector::ZeroVector;
		FVector FootR = FVector::ZeroVector;
		bool bFootLOk = false;
		bool bFootROk = false;
		float Speed = 0.0f;
		float Rate = 0.0f;
		float Length = 0.0f;
		float Position = 0.0f;
		bool bCrouched = false;
		bool bAiming = false;
		FString State;
		FString Montage;
	};

	APlayerController* GetPC() const;
	void SetKey(const FKey& Key, bool bDown);
	void ReleaseAllInput();
	void TickMarineStep(float DeltaSeconds, APlayerController* PC);
	void TickEnemySpawn(float DeltaSeconds, APlayerController* PC);
	void TickEnemyWatch(float DeltaSeconds);
	void TickEnemyClips(float DeltaSeconds);
	void PlaceFollowCamera(const AActor* Subject, float SideDist, float ForwardDist, float UpDist, float FocusUp, float Fov);
	void TickShotCheck(const TCHAR* StepLabel);
	FString MarineDetail() const;
	FString EnemyDetail(const ASREnemyCharacter* Enemy) const;
	void RecordMarineSample();
	void SampleFootSlide();
	void EvaluateFootSlide(const FMoveStep& Step);
	void RecordEnemySample(const ASREnemyCharacter* Enemy, bool bClipPhase);
	void SelectEnemies();
	void LogStep(const FString& Step, const FString& Detail);
	void Check(bool bCondition, const FString& Step, const FString& Detail);
	void Finish();

	UPROPERTY()
	TObjectPtr<ACameraActor> CaptureCamera;

	UPROPERTY()
	TObjectPtr<UAnimSequence> ClipSequence;

	UPROPERTY()
	TObjectPtr<UPointLightComponent> CaptureLight;

	TWeakObjectPtr<ASRMarineCharacter> Marine;
	TArray<FKey> DownKeys;

	EPhase Phase = EPhase::WaitForWorld;
	float TotalTime = 0.0f;
	float PhaseTime = 0.0f;
	bool bFinished = false;
	bool bWorldLogged = false;
	/** The start line and the normal-play check run after the weapon family is in place. */
	bool bMotionStartLogged = false;
	/** Weapon family for the motion steps, from -SRMotionWeapon=<Rifle|Shotgun|Sniper|Pistol>. */
	FString MotionWeaponFamily;
	int32 Checks = 0;
	int32 Failures = 0;
	TArray<FString> Results;

	// Marine motion steps.
	int32 StepIndex = 0;
	float StepTime = 0.0f;
	float PreStepTime = 0.0f;
	bool bStepStarted = false;
	bool bStepReleased = false;
	int32 ShotCount = 0;
	float NextShotTime = 0.0f;
	bool bCKeyDown = false;
	float CReleaseTime = 0.0f;
	int32 StepShotOkStart = 0;
	int32 ShotOk = 0;
	int32 ShotBad = 0;
	float StepMinGap = 0.0f;
	float StepMaxGap = 0.0f;
	float StepMaxRWpn = 0.0f;
	float StepMaxLWpn = 0.0f;
	float StepMinLWpn = 1000.0f;
	float StepMaxRCurl = 0.0f;
	float StepMaxLCurl = 0.0f;
	float StepMaxLBoreCm = 0.0f;
	float StepMinLAlongPct = 1000.0f;
	float StepMaxLAlongPct = -1000.0f;
	FString StepStates;
	FString StepMontages;
	float AllMinGap = 1000.0f;
	float AllMaxGap = 0.0f;
	float AllMaxRWpn = 0.0f;
	float AllMaxLWpn = 0.0f;
	float AllMaxRCurl = 0.0f;
	float AllMaxLCurl = 0.0f;
	float AllMaxLBoreCm = 0.0f;
	float AllMinLAlongPct = 1000.0f;
	float AllMaxLAlongPct = -1000.0f;
	FString AllStates;
	// Pistol samples split by carry rule: the walk/backpedal steps wrap both hands,
	// while the upright run keeps the left hand off the pistol.
	int32 PistolWrapFrames = 0;
	float PistolWrapMinGap = 1000.0f;
	float PistolWrapMaxGap = 0.0f;
	float PistolWrapMaxRWpn = 0.0f;
	float PistolWrapMaxLWpn = 0.0f;
	float PistolWrapMaxRCurl = 0.0f;
	float PistolWrapMaxLCurl = 0.0f;
	int32 PistolRunFrames = 0;
	float PistolRunMinLWpn = 1000.0f;
	float PistolRunMaxRWpn = 0.0f;
	float PistolRunMaxRCurl = 0.0f;
	float PistolRunMaxLCurl = 0.0f;

	// Foot slide samples of a moving step: planted foot world speed against the floor.
	TArray<FFootSlideFrame> SlideFrames;
	float StepStartTime = 0.0f;

	// Frame request and the exposure values saved from the capture camera.
	SRTestHarness::FShot Shot;
	SRTestHarness::FExposure Exposure;

	// Enemy spawn (real T key).
	int32 SpawnPresses = 5;
	int32 EnemyPressCount = 0;
	bool bTKeyDown = false;
	float TReleaseTime = 0.0f;
	float TNextPressTime = 0.0f;

	// Enemy watch in normal play.
	TArray<TWeakObjectPtr<ASREnemyCharacter>> Enemies;
	TArray<FString> LastClips;
	TArray<FString> ClipsSeen;
	TArray<float> MaxSpeeds;
	int32 EnemySubject = 0;
	float EnemyNextShotTime = 0.0f;
	float WatchDuration = 9.0f;
	int32 WatchShotCount = 0;
	// Reload clip drive: one magazine empty and one StartReload() call in the watch.
	bool bReloadDriveTried = false;
	bool bReloadDriven = false;
	float ReloadDriveTime = 1.0f;

	// Direct real-time clip playback on one spawned enemy.
	bool bClipsSetup = false;
	int32 ClipSubjectIndex = -1;
	int32 ClipIndex = 0;
	int32 ClipShotCount = 0;
	float ClipTime = 0.0f;
	float ClipNextShotTime = 0.0f;
	bool bClipStarted = false;
	float ClipMinGap = 0.0f;
	float ClipMaxGap = 0.0f;
	float ClipMaxRWpn = 0.0f;
	float ClipMaxLWpn = 0.0f;
	float ClipMaxRCurl = 0.0f;
	float ClipMaxLCurl = 0.0f;
	float ClipMaxLBoreCm = 0.0f;
	float ClipMinLAlongPct = 1000.0f;
	float ClipMaxLAlongPct = -1000.0f;
};
