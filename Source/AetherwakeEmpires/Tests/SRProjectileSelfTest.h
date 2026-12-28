#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "InputCoreTypes.h"
#include "SRProjectileSelfTest.generated.h"

class APlayerController;
class ASRMarineCharacter;
class ASRProjectile;
class ASRShootTarget;
class ASRWeaponBase;

/**
 * Debug harness for the projectile family. It equips the projectile weapon (start the game
 * with -SRProjectileWeapon), aims at the target boards and fires with real key input.
 * It checks the shot, the bolt, the damage and the aim kick, writes
 * Saved/ProjectileTestReport.txt, and quits.
 */
UCLASS()
class AETHERWAKEEMPIRES_API ASRProjectileSelfTest : public AActor
{
	GENERATED_BODY()

public:
	ASRProjectileSelfTest();

	virtual void BeginPlay() override;
	virtual void Tick(float DeltaSeconds) override;

protected:
	enum class EPhase : uint8
	{
		WaitForPawn,
		Aim,
		Fire,
		Settle,
		Finished
	};

	enum class EReproPhase : uint8
	{
		Setup,
		Baseline,
		WaitClear,
		WaitForHit,
		Done
	};

	void BeginPhase(EPhase NewPhase, float Duration);
	void Check(bool bCondition, const FString& Step, const FString& Detail);
	void LogStep(const FString& Step, const FString& Detail);
	void Finish();
	void WriteReport() const;

	void SetKeyDown(const FKey& Key, bool bDown);
	void ReleaseAllInput();
	APlayerController* GetPC() const;

	void TickFirstBoltRepro(float DeltaSeconds);
	void TickRecoilWrap();
	void OnReproProjectileSpawned(ASRProjectile* Projectile);
	void OnReproProjectileHit(ASRProjectile* Projectile, AActor* HitActor, const FVector& HitPoint);

	EPhase Phase = EPhase::WaitForPawn;
	float PhaseTime = 0.0f;
	float PhaseDuration = 0.0f;
	float TotalTime = 0.0f;
	bool bFinished = false;

	TArray<FString> Results;
	int32 Checks = 0;
	int32 Failures = 0;

	TWeakObjectPtr<ASRMarineCharacter> Marine;
	TWeakObjectPtr<ASRWeaponBase> Weapon;

	TArray<FKey> DownKeys;

	int32 AmmoAtStart = 0;
	int32 Fired = 0;
	float PitchAtStart = 0.0f;
	bool bSawProjectile = false;

	bool bReproMode = false;
	bool bRecoilWrapMode = false;
	bool bCaptureMode = false;
	bool bCaptureADS = false;
	bool bCaptureRequested = false;
	float CaptureBoltDistance = 0.0f;
	bool bReproBound = false;
	EReproPhase ReproPhase = EReproPhase::Setup;
	float ReproTime = 0.0f;
	FVector ReproBoltSpawn = FVector::ZeroVector;
	FVector ReproBoltDirection = FVector::ZeroVector;
	int32 ReproBoltCount = 0;
	FString ReproHitActor;
	FVector ReproHitPoint = FVector::ZeroVector;
	TWeakObjectPtr<ASRShootTarget> ReproTarget;
	FRotator ReproPressAim = FRotator::ZeroRotator;
	float ReproHealthBefore = 0.0f;
};
