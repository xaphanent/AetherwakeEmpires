#pragma once

#include "CoreMinimal.h"
#include "AI/SREnemyCharacter.h"
#include "GameFramework/Actor.h"
#include "SRStationImpactCheck.generated.h"

class ACameraActor;
class APawn;
class ASRCoverActor;
class ASRMarineCharacter;
class ASRProjectile;
class ASRShootTarget;
class ASRStationGenerator;
class ASRWeaponBase;
class UPointLightComponent;
struct FHitResult;

/** Test-only enemy that can be aimed at a chosen target without the utility brain. */
UCLASS()
class AETHERWAKEEMPIRES_API ASRStationImpactTestEnemy : public ASREnemyCharacter
{
	GENERATED_BODY()

public:
	void ForceAttackTarget(AActor* Target);
	void AllowOneShotNow();
};

/**
 * Focused live check on L_Station. The harness uses the generated station geometry and its
 * real cover actors, then fires player bolts (projectile weapon), player hitscan shots and
 * real enemy shots at one station wall and one station cover piece. For every shot it checks
 * that the shot stops on the surface, that a gunshot mark appears at the hit, that a
 * second shot at the same spot still hits the surface past the existing mark, and that
 * player hitscan and bolt shots do not damage a target placed behind the surface. Writes
 * Saved/StationImpactReport.txt. Add -SRImpactMarkCapture in a windowed run to move a camera
 * close to the player and enemy wall and cover marks, save Saved/StationImpactMark.png,
 * Saved/StationImpactMarkCover.png, Saved/StationImpactMarkEnemyWall.png and
 * Saved/StationImpactMarkEnemyCover.png, and check that all four frames exist.
 *
 * Start with -SRStationImpactCheck on /Game/Maps/L_Station (headless or windowed).
 */
UCLASS()
class AETHERWAKEEMPIRES_API ASRStationImpactCheck : public AActor
{
	GENERATED_BODY()

public:
	ASRStationImpactCheck();

	virtual void Tick(float DeltaSeconds) override;

private:
	enum class EPhase : uint8
	{
		WaitForWorld,
		NextCase,
		FirstWait,
		FirstSettle,
		SecondWait,
		SecondSettle,
		MarkCaptureWait,
		Finished
	};

	struct FCase
	{
		const TCHAR* Shooter;
		const TCHAR* Surface;
		bool bEnemy;
		bool bCover;
		bool bProjectile;
	};

	void BeginWorld();
	void SetupCase();
	void StartShot();
	void EvaluateShot(bool bFirst);
	void BeginSecondShot();
	void BeginMarkCapture();
	void CleanupEnemy();
	void CleanupTarget();
	void Finish();
	void BeginPhase(EPhase NewPhase, float Duration);
	void LogStep(const FString& Step, const FString& Detail);
	void Check(bool bCondition, const FString& Step, const FString& Detail);

	bool FindStationWall(const FVector& Eye, FHitResult& OutHit) const;
	ASRStationImpactTestEnemy* SpawnEnemyAt(const FVector& Location);
	ASRShootTarget* SpawnTargetBehind(const FVector& SurfacePoint, const FVector& ShotDir);
	bool TraceLine(const FVector& Start, const FVector& End, const AActor* IgnoreA, const AActor* IgnoreB,
		ECollisionChannel Channel, FHitResult& OutHit) const;

	void OnShotResolved(float TimeSeconds, float AimPitch, float Spread, bool bHit, const FHitResult& Hit);
	void OnProjectileSpawned(ASRProjectile* Projectile);
	void OnProjectileHit(ASRProjectile* Projectile, AActor* HitActor, const FVector& HitPoint);

	TWeakObjectPtr<ASRMarineCharacter> Marine;
	TWeakObjectPtr<APlayerController> PC;
	TWeakObjectPtr<ASRStationGenerator> Generator;
	TWeakObjectPtr<ASRCoverActor> Cover;
	TWeakObjectPtr<AActor> WallActor;

	UPROPERTY()
	TObjectPtr<ASRWeaponBase> TestWeapon;

	UPROPERTY()
	TObjectPtr<ASRWeaponBase> ProjectileWeapon;

	UPROPERTY()
	TObjectPtr<ASRStationImpactTestEnemy> Enemy;

	UPROPERTY()
	TObjectPtr<ASRShootTarget> BehindTarget;

	UPROPERTY()
	TObjectPtr<ACameraActor> CaptureCamera;

	UPROPERTY()
	TObjectPtr<UPointLightComponent> CaptureLight;

	TWeakObjectPtr<AActor> ExpectedActor;
	FString ExpectedComponent;
	FVector StartLocation = FVector::ZeroVector;
	FVector WallPoint = FVector::ZeroVector;
	FVector WallNormal = FVector::ZeroVector;
	FString WallComponent;
	FVector AimPoint = FVector::ZeroVector;
	FVector ExpectedHitPoint = FVector::ZeroVector;
	bool bSetupOk = false;

	TArray<FCase> Cases;
	FCase Current = { TEXT("player bolt"), TEXT("wall"), false, false, true };
	EPhase Phase = EPhase::WaitForWorld;
	float PhaseTime = 0.0f;
	float PhaseDuration = 0.0f;
	float TotalTime = 0.0f;
	int32 CaseIndex = 0;
	bool bFinished = false;
	bool bWorldStarted = false;
	bool bCaptureMark = false;
	bool bMarkCaptureRequested = false;
	int32 MarksCaptured = 0;
	FString MarkCaptureFile;
	float MarkCaptureRequestTime = 0.0f;

	// Per-shot bookkeeping.
	int32 MarkCountBefore = 0;
	int32 ShotsBefore = 0;
	int32 AmmoBefore = 0;
	int32 AmmoAfter = 0;
	float MarineHealthBefore = 0.0f;
	float TargetHealthBefore = 0.0f;
	bool bShotHit = false;
	TWeakObjectPtr<AActor> ShotHitActor;
	FVector ShotHitPoint = FVector::ZeroVector;
	FVector ShotHitNormal = FVector::ZeroVector;
	FString ShotHitComponent;
	FDelegateHandle ShotHandle;
	FDelegateHandle SpawnHandle;
	TWeakObjectPtr<ASRProjectile> ShotProjectile;
	int32 BoltsSpawned = 0;
	bool bProjectileHit = false;
	TWeakObjectPtr<AActor> ProjectileHitActor;
	FVector ProjectileHitPoint = FVector::ZeroVector;
	int32 ProjectileAmmoBefore = 0;
	int32 ProjectileAmmoAfter = 0;

	int32 Checks = 0;
	int32 Failures = 0;
	TArray<FString> Results;
};
