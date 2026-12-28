#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "SRImpactSurfaceCheck.generated.h"

class APlayerController;
class ASRMarineCharacter;
class ASRProjectile;
class ASRWeaponBase;
struct FHitResult;

/**
 * Focused check that a hitscan shot and a projectile both stop on a wall surface and on a
 * cover surface without passing through, and that each hit spawns a bullet mark.
 *
 * Start with -SRImpactSurfaceCheck on /Game/Maps/L_CoverTest (headless or windowed). The
 * harness puts a test Marine in open air, spawns its own wall block and cover piece in front,
 * fires one hitscan shot and one projectile at each with the real weapon fire path, and writes
 * Saved/ImpactSurfaceReport.txt.
 */
UCLASS()
class AETHERWAKEEMPIRES_API ASRImpactSurfaceCheck : public AActor
{
	GENERATED_BODY()

public:
	ASRImpactSurfaceCheck();

	virtual void Tick(float DeltaSeconds) override;

private:
	enum class EPhase : uint8
	{
		WaitForWorld,
		NextCase,
		HitscanSettle,
		ProjectileWait,
		ProjectileSettle,
		Finished
	};

	enum class ESurface : uint8
	{
		Wall,
		Cover
	};

	struct FCase
	{
		const TCHAR* Mode;
		const TCHAR* SurfaceName;
		bool bHitscan;
		ESurface Surface;
	};

	void BeginWorld();
	void BeginPhase(EPhase NewPhase, float Duration);
	void SetupCase();
	void FireHitscan();
	void FireProjectile();
	void EvaluateCase();
	void CleanupTarget();
	void Finish();
	void Check(bool bCondition, const FString& Step, const FString& Detail);
	void LogStep(const FString& Step, const FString& Detail);
	void CollectMarks();
	int32 CountNewMarksNear(const FVector& HitPoint, FVector& OutNearest, float& OutDistance) const;

	void OnShotResolved(float TimeSeconds, float AimPitch, float Spread, bool bHit, const FHitResult& Hit);
	void OnProjectileSpawned(ASRProjectile* Projectile);
	void OnProjectileHit(ASRProjectile* Projectile, AActor* HitActor, const FVector& HitPoint);

	UPROPERTY()
	TObjectPtr<AActor> TargetActor;

	UPROPERTY()
	TObjectPtr<ASRWeaponBase> HitscanWeapon;

	UPROPERTY()
	TObjectPtr<ASRWeaponBase> ProjectileWeapon;

	TWeakObjectPtr<ASRMarineCharacter> Marine;
	TWeakObjectPtr<APlayerController> PC;
	TWeakObjectPtr<ASRProjectile> CaseProjectile;

	int32 MarkCountBefore = 0;
	FDelegateHandle ShotHandle;
	FDelegateHandle SpawnHandle;

	TArray<FCase> Cases;
	FCase Case = { TEXT("hitscan"), TEXT("wall"), true, ESurface::Wall };
	EPhase Phase = EPhase::WaitForWorld;
	int32 CaseIndex = 0;
	float TotalTime = 0.0f;
	float PhaseTime = 0.0f;
	float PhaseDuration = 0.0f;
	bool bFinished = false;
	bool bWorldStarted = false;

	FVector Eye = FVector::ZeroVector;
	FVector Forward = FVector(1.0f, 0.0f, 0.0f);
	FVector FrontPoint = FVector::ZeroVector;
	float FrontX = 0.0f;
	FRotator CaseAim = FRotator::ZeroRotator;

	bool bShotHit = false;
	TWeakObjectPtr<AActor> ShotHitActor;
	FString ShotHitComponent;
	FVector ShotHitPoint = FVector::ZeroVector;
	FVector ShotHitNormal = FVector::ZeroVector;
	int32 ShotAmmoBefore = 0;
	int32 ShotAmmoAfter = 0;

	int32 BoltsSpawned = 0;
	FVector BoltSpawnPoint = FVector::ZeroVector;
	bool bProjectileHit = false;
	TWeakObjectPtr<AActor> ProjectileHitActor;
	FVector ProjectileHitPoint = FVector::ZeroVector;
	int32 ProjectileAmmoBefore = 0;
	int32 ProjectileAmmoAfter = 0;

	int32 Checks = 0;
	int32 Failures = 0;
	TArray<FString> Results;
};
