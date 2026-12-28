#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "Weapons/SRWeaponCatalog.h"
#include "SRWeaponHoldCaptureTest.generated.h"

class ACameraActor;
class APlayerController;
class ASRCoverActor;
class ASREnemyCharacter;
class ASRMarineCharacter;
class ASRWeaponBase;
class USRWeaponAnimComponent;
class UAnimSequence;
class ASRShootTarget;
class UMaterialInterface;
class USkeletalMeshComponent;

/** Min/max tracker for one value sampled across a pose loop. Invalid until the first Add. */
struct FSampleRange
{
	float Min = 0.0f;
	float Max = 0.0f;
	bool bValid = false;

	void Reset()
	{
		Min = 0.0f;
		Max = 0.0f;
		bValid = false;
	}

	void Add(float Value)
	{
		Min = bValid ? FMath::Min(Min, Value) : Value;
		Max = bValid ? FMath::Max(Max, Value) : Value;
		bValid = true;
	}
};

/**
 * Arm lengths and hold-target reach of a hold-override rig (Boss, Miniboss) in one pose.
 * Misses are the wrist-to-hold-target distances; a nonzero miss means the two-bone solve
 * clamped the arm because the target was out of reach.
 */
struct FHoldReach
{
	float UpperR = 0.0f;
	float ForeR = 0.0f;
	float UpperL = 0.0f;
	float ForeL = 0.0f;
	float RightMiss = 1000.0f;
	float LeftMiss = 1000.0f;
	float ElbowBendR = 0.0f;
	float ElbowBendL = 0.0f;
	bool bValid = false;
};

/**
 * Live held-weapon pose capture for the four weapon families on the Marine armor tier that
 * the command line preset selects (Light, Medium or Heavy). Starts with -SRWeaponHoldCapture
 * on L_CoverTest. Moves the Marine on the open floor (walk, run, sprint), enters the medium
 * wall Cover_High_F and low cover (low-ready crouch) and the tall wall Cover_Wall_D (low-ready
 * crouch stand-back), leans out of the tall wall with real aim and strafe input to check that the shot
 * fires past the edge, and saves six frames per family tagged with the tier:
 * Saved/WeaponHold_<Tier>_<Family>_Idle.png, _Locomotion.png, _Sprint.png, _HighCover.png,
 * _CoverCrouching.png and _TallCover.png, plus _IdleFront.png and _IdleSide.png for the
 * Pistol, Shotgun and Sniper. The standing hold of the Pistol, Shotgun and Sniper
 * families is checked against its reference hold (pistol extended two-handed with arms forward, shotgun
 * two-handed across the chest, sniper low across the body); the Rifle keeps the shared
 * two-hand shoulder-line hold. Then saves one line-up frame and two closeup frames
 * (front and right side) per enemy rig: Saved/EnemyHold_AlienRobot_Pirate.png,
 * Saved/EnemyHold_<Rig>.png and Saved/EnemyHold_<Rig>_Side.png. Before the closeups it
 * saves tight hand closeups of the Boss and Miniboss during AS_Combat_Stance:
 * Saved/EnemyHands_AlienRobot_Boss_Front.png, _Side.png and the MiniBoss pair.
 * Writes Saved/WeaponHoldCapture_<Tier>Report.txt.
 */
UCLASS()
class AETHERWAKEEMPIRES_API ASRWeaponHoldCaptureTest : public AActor
{
	GENERATED_BODY()

public:
	ASRWeaponHoldCaptureTest();

	virtual void BeginPlay() override;
	virtual void Tick(float DeltaSeconds) override;

protected:
	enum class EPhase : uint8
	{
		WaitForPawn,
		IdleSettle,
		IdleShotWait,
		IdleFrontShotWait,
		IdleSideShotWait,
		LocomotionMove,
		LocomotionShotWait,
		SprintMove,
		SprintShotWait,
		HighApproach,
		HighSettle,
		HighShotWait,
		ExitHighWait,
		LowApproach,
		LowSettle,
		LowShotWait,
		ExitLowWait,
		TallApproach,
		TallSettle,
		TallShotWait,
		TallLeanOut,
		TallLeanRetry,
		TallLeanShotWait,
		ExitTallWait,
		FallbackLight,
		FallbackCover,
		EnemyCheck,
		EnemyCloseups,
		EnemyHandCloseups,
		Finished
	};

	struct FWeaponCase
	{
		FName WeaponId;
		FString FamilyName;
		ESRWeaponFamily Family = ESRWeaponFamily::Rifle;
	};

	void BeginPhase(EPhase NewPhase, float Duration, bool bResetBodyPose = true);
	void StartWeaponCase();
	void StartHighCover();
	void StartLowCover();
	void StartTallCover();
	void SetKey(const FKey& Key, bool bDown);
	void TapKey(const FKey& Key);
	void HoldMove(const FKey& Key);
	void ReleaseAllInput();
	void ProcessTapReleases();
	void PrepareMarineAt(const FVector& Location, float YawDegrees);
	APlayerController* GetPC() const;
	/** Hide the canvas HUD and crosshair for the hand closeup frames; restore on exit. */
	void SetHandCloseupHudHidden(bool bHide);
	ASRCoverActor* FindCoverByLabel(const FString& Fragment) const;
	void SetupCamera(const FVector& Focus, const FVector& Offset, float Fov);
	void UpdateCamera();
	/** True while the Marine stands in high cover, low cover or at the tall wall. */
	bool UsesCoverCamera() const;
	FString SamplePoseDetail(const FString& Label) const;
	FString WeaponMountDetail(const ASRWeaponBase* Weapon, const USRWeaponAnimComponent* Anim) const;
	FString BodyAnimationDetail(const FString& ExpectedState) const;
	bool IsBodyStateActive(const FString& ExpectedState) const;
	bool CheckAllBodyMontageAssets(FString& OutDetail) const;
	bool CheckAllWeaponModels(FString& OutDetail) const;
	bool CheckAllEnemyAssets(FString& OutDetail) const;
	FString CheckEnemyFingerWeights(bool& bOutOk) const;
	FVector BodyBoneSignature() const;
	FVector EnemyBoneSignature(const ASREnemyCharacter* Enemy) const;
	FString FallbackGunmetalDetail(const ASRWeaponBase* Weapon, bool& bOutGunmetalOk) const;
	FString EnemyMaterialAudit(UMaterialInterface* Material, const FString& RigName, UMaterialInterface* ReferenceMaterial, bool& bOutOk) const;
	FString EnemyMeshMaterialAudit(const USkeletalMeshComponent* Mesh, bool& bOutOk) const;
	FString EnemyHoldDetail(const ASREnemyCharacter* Enemy) const;
	const ASRWeaponBase* GetWeapon() const;
	const USRWeaponAnimComponent* GetWeaponAnim() const;
	void RequestShot(const FString& FileName);
	bool ShotFinished() const;
	FString ShotPath(const FString& FileName) const;
	bool ShotFileOnDisk(const FString& FileName) const;
	void Check(bool bCondition, const FString& Step, const FString& Detail);
	void LogStep(const FString& Step, const FString& Detail);
	void Finish();
	void CheckBulkyWeaponHold(const ASREnemyCharacter* Enemy, const FString& Label, const FString& Where, const FString& Suffix);
	void CheckArmStructure(const USkeletalMeshComponent* Mesh, const FString& Label, const FString& Where);
	void TickClipShowcase(float DeltaSeconds);
	void TickClipFiring(float DeltaSeconds);
	void FinishClipShowcase();

	TWeakObjectPtr<ASRMarineCharacter> Marine;
	TWeakObjectPtr<ASRWeaponBase> Weapon;
	TWeakObjectPtr<ASRWeaponBase> FallbackWeapon;
	bool bFallbackWeaponSpawned = false;
	TWeakObjectPtr<ASRCoverActor> HighCover;
	TWeakObjectPtr<ASRCoverActor> LowCover;
	TWeakObjectPtr<ASRCoverActor> WallCover;
	TArray<TWeakObjectPtr<ASREnemyCharacter>> RiggedEnemies;
	TArray<FString> RiggedEnemyLabels;

	UPROPERTY()
	TObjectPtr<ACameraActor> CaptureCamera;

	TArray<FWeaponCase> Cases;
	TArray<FString> Results;
	TArray<FKey> DownKeys;
	/** Armor tier of the running preset: Light, Medium or Heavy. Tags hold frames and the report. */
	FString ArmorTag = TEXT("Medium");
	TArray<FKey> TapKeys;
	FKey MoveKey;
	int32 CaseIndex = 0;

	EPhase Phase = EPhase::WaitForPawn;
	float PhaseTime = 0.0f;
	float PhaseDuration = 0.0f;
	float TotalTime = 0.0f;
	bool bPhaseActed = false;
	int32 Checks = 0;
	int32 Failures = 0;
	bool bFinished = false;

	FString FamilyName;
	FString ShotFile;
	float ShotRequestTime = 0.0f;
	bool bShotHasViewport = false;
	bool bShotRequested = false;
	/** True with -SRWeaponHoldHeadless (no renderer): screenshots are skipped and frame checks pass. */
	bool bHeadless = false;
	FVector LocomotionOffsetA = FVector::ZeroVector;
	FVector LocomotionOffsetB = FVector::ZeroVector;
	FVector LocomotionStart = FVector::ZeroVector;
	int32 LocomotionPoseChanges = 0;
	int32 StandingPoseChanges = 0;
	int32 CrouchingPoseChanges = 0;
	FVector IdleOffset = FVector::ZeroVector;
	float LocomotionMinAimDot = 1.0f;
	float LocomotionMaxAbsPitch = 0.0f;
	float WalkSupportGap = 0.0f;
	float WalkFingerCurl = 0.0f;
	float WalkRightFingerCurl = 0.0f;
	float RunSupportGap = 0.0f;
	float RunFingerCurl = 0.0f;
	float RunRightFingerCurl = 0.0f;
	/** Smallest left-palm distance to the weapon box during walk and run (pistol extended two-hand check). */
	float WalkLeftOffMin = 1000.0f;
	float RunLeftOffMin = 1000.0f;
	/** Time the locomotion step has held the Run body state (run hold samples wait 0.12 s). */
	float LocomotionRunStateTime = 0.0f;
	/** Run ticks since the Run body state began: the first tick starts the 0.12 s hold. */
	int32 LocomotionRunTicks = 0;
	/** Time the locomotion step has held the Walk body state (walk samples wait 0.12 s). */
	float LocomotionWalkStateTime = 0.0f;
	/** Walk ticks since the Walk body state began: the first two ticks are not sampled. */
	int32 LocomotionWalkTicks = 0;
	/** Set after aim is released to end the stable aimed walk hold. */
	bool bLocomotionAimReleased = false;
	bool bWalkHandSampled = false;
	bool bRunHandSampled = false;
	bool bWalkArmChecked = false;
	/** Fresh ticks and time with the idle pose active before the idle hold is sampled. */
	int32 IdleHoldTicks = 0;
	float IdleHoldStateTime = 0.0f;
	/** Fresh ticks and time with the sprint pose active before the sprint hold is sampled. */
	int32 SprintHoldTicks = 0;
	float SprintHoldStateTime = 0.0f;
	/** Fresh ticks and time in the idle wait phases before the idle checks sample the hold. */
	int32 IdleCheckTicks = 0;
	float IdleCheckStateTime = 0.0f;
	/** Fresh ticks and time in the sprint wait phase before the sprint checks sample the hold. */
	int32 SprintCheckTicks = 0;
	float SprintCheckStateTime = 0.0f;
	float SprintMinAimDot = 1.0f;
	float SprintMaxAbsPitch = 0.0f;
	bool bLocomotionAimSampled = false;
	bool bSprintAimSampled = false;
	FSampleRange StandingTopZ;
	FSampleRange StandingCenterZ;
	FSampleRange StandingHandGap;
	FSampleRange StandingPalmGap;
	FSampleRange StandingLeftCurl;
	FSampleRange StandingRightCurl;
	FSampleRange StandingAimDot;
	FSampleRange StandingAimPitch;
	FSampleRange HighClearance;
	FSampleRange HighSlabGap;
	int32 HighTapAmmoBefore = 0;
	FVector StandingOffset = FVector::ZeroVector;
	FRotator StandingRotation = FRotator::ZeroRotator;
	int32 TallPoseChanges = 0;
	FSampleRange TallClearance;
	FSampleRange TallTopZ;
	FSampleRange TallHandGap;
	FSampleRange TallPalmGap;
	FSampleRange TallLeftCurl;
	FSampleRange TallRightCurl;
	int32 TallLeanAmmoBefore = 0;
	int32 TallLeanAttempts = 0;
	bool bForceLeanRetry = false;
	bool bForcedLeanDropThisCase = false;
	bool bForcePostTapDrop = false;
	bool bForcedPostTapDropThisCase = false;
	bool bPostTapTapSent = false;
	bool bIdlePoseOk = false;
	bool bWalkBodySeen = false;
	bool bRunBodySeen = false;
	bool bSprintBodySeen = false;
	bool bBodyPoseSampled = false;
	FVector BodyPoseStart = FVector::ZeroVector;
	bool bEnemiesSpawned = false;
	bool bEnemyBoneSampled = false;
	bool bMarinePawnTraceIgnored = false;
	int32 EnemyCloseupIndex = 0;
	int32 EnemyHandCloseupIndex = 0;
	bool bHandCloseupHudWasShown = false;
	bool bHandCloseupHudHidden = false;
	FVector EnemyTowardCamera = FVector::ZeroVector;
	FVector EnemyLineupFocus = FVector::ZeroVector;
	TArray<FVector> RiggedEnemyBoneStarts;

	// Optional clip showcase (-SRWeaponClipCapture): freezes each remaining shared weapon
	// clip on the Marine and on two enemies, and the walk, run, cover and reload clips on the
	// Boss and Miniboss hold-override rigs, saves a close frame and checks the two-hand hold.
	// It then has the Boss and Miniboss fire at a target board.
	bool bClipShowcase = false;
	bool bClipShowcaseSetup = false;
	bool bClipShotEntered = false;
	int32 ClipShotIndex = 0;
	int32 ClipShotGroup = 0;
	int32 ClipShotLocal = 0;
	float ClipShotTime = 0.0f;
	float ClipShotElapsed = 0.0f;
	FString ClipShotLabel;
	UPROPERTY()
	TObjectPtr<UAnimSequence> ClipSequence;
	// Showcase enemies in clip group order 2 to 5: Trooper, Raider, Boss, Miniboss.
	TWeakObjectPtr<ASREnemyCharacter> ClipEnemies[4];
	FVector ClipEnemyStarts[4] = { FVector::ZeroVector, FVector::ZeroVector, FVector::ZeroVector, FVector::ZeroVector };
	UPROPERTY()
	TObjectPtr<UAnimSequence> ClipRefSequence;
	bool bClipRefMeasured = false;
	float ClipEnemyRefGaps[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
	FHoldReach ClipBossRef;
	FHoldReach ClipMiniBossRef;
	// Firing check after the clips: the Boss and the Miniboss each shoot a target board.
	int32 ClipFireIndex = 0;
	bool bClipFireArmed = false;
	float ClipFireTime = 0.0f;
	int32 ClipFireShotsBefore = 0;
	int32 ClipFireAmmoBefore = 0;
	float ClipFireTargetHealthBefore = 0.0f;
	TWeakObjectPtr<ASRShootTarget> ClipFireTarget;
};
