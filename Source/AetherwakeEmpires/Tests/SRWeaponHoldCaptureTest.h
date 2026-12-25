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
 * Live held-weapon pose capture for the four weapon families on the Marine armor tier that
 * the command line preset selects (Light, Medium or Heavy). Starts with -SRWeaponHoldCapture
 * on L_CoverTest. Moves the Marine on the open floor (walk, run, sprint), enters high cover
 * (standing pose), low cover (crouching pose) and the tall wall Cover_Wall_D (low-ready crouch
 * stand-back), leans out of the tall wall with real aim and strafe input to check that the shot
 * fires past the edge, and saves five frames per family tagged with the tier:
 * Saved/WeaponHold_<Tier>_<Family>_Locomotion.png, _Sprint.png, _CoverStanding.png,
 * _CoverCrouching.png and _TallCover.png. Then saves one line-up frame and two closeup frames
 * (front and right side) per enemy rig: Saved/EnemyHold_AlienRobot_Pirate.png,
 * Saved/EnemyHold_<Rig>.png and Saved/EnemyHold_<Rig>_Side.png.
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
		TallLeanShotWait,
		ExitTallWait,
		FallbackLight,
		FallbackCover,
		EnemyCheck,
		EnemyCloseups,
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
	void Check(bool bCondition, const FString& Step, const FString& Detail);
	void LogStep(const FString& Step, const FString& Detail);
	void Finish();
	void TickClipShowcase(float DeltaSeconds);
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
	bool bShotRequested = false;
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
	bool bWalkHandSampled = false;
	bool bRunHandSampled = false;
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
	bool bIdlePoseOk = false;
	bool bWalkBodySeen = false;
	bool bRunBodySeen = false;
	bool bSprintBodySeen = false;
	bool bBodyPoseSampled = false;
	FVector BodyPoseStart = FVector::ZeroVector;
	bool bEnemiesSpawned = false;
	bool bEnemyBoneSampled = false;
	int32 EnemyCloseupIndex = 0;
	FVector EnemyTowardCamera = FVector::ZeroVector;
	FVector EnemyLineupFocus = FVector::ZeroVector;
	TArray<FVector> RiggedEnemyBoneStarts;

	// Optional clip showcase (-SRWeaponClipCapture): freezes each remaining shared weapon
	// clip on the Marine and on two enemies, saves a close frame and checks the two-hand hold.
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
	TWeakObjectPtr<ASREnemyCharacter> ClipEnemyTrooper;
	TWeakObjectPtr<ASREnemyCharacter> ClipEnemyRaider;
	FVector ClipTrooperStart = FVector::ZeroVector;
	FVector ClipRaiderStart = FVector::ZeroVector;
	UPROPERTY()
	TObjectPtr<UAnimSequence> ClipRefSequence;
	bool bClipRefMeasured = false;
	float ClipTrooperRefGap = 0.0f;
	float ClipRaiderRefGap = 0.0f;
};
