#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "InputCoreTypes.h"
#include "SRWeaponSelfTest.generated.h"

class APlayerController;
class ASRMarineCharacter;
class ASRShootTarget;
class ASRWeaponBase;

/**
 * Debug harness for weapon feel. It stands the Marine in the blockout room and fires the
 * rifle with real key input: hip fire, settle, aim down sights, aimed fire, recover.
 * It checks recoil, spread, bloom recovery, ADS field of view, tracers and impacts.
 *
 * Start the game with -SRWeaponSelfTest. The harness writes Saved/WeaponTestReport.txt,
 * logs each step, and quits the game.
 */
UCLASS()
class AETHERWAKEEMPIRES_API ASRWeaponSelfTest : public AActor
{
	GENERATED_BODY()

public:
	ASRWeaponSelfTest();

	virtual void BeginPlay() override;
	virtual void Tick(float DeltaSeconds) override;

protected:
	enum class EPhase : uint8
	{
		WaitForPawn,
		HipFire,
		Settle,
		Aim,
		AimFire,
		Recover,
		TargetAim,
		TargetFire,
		TargetWait,
		Finished
	};

	void BeginPhase(EPhase NewPhase, float Duration);
	void Check(bool bCondition, const FString& Step, const FString& Detail);
	void LogStep(const FString& Step, const FString& Detail);
	void Finish();
	void WriteReport() const;
	void CaptureTargetBaselines();

	void SetKeyDown(const FKey& Key, bool bDown);
	void ReleaseAllInput();
	APlayerController* GetPC() const;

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

	int32 AmmoAtBurstStart = 0;
	float PitchAtBurstStart = 0.0f;
	float MaxSpreadDuringBurst = 0.0f;
	bool bSawTracer = false;
	bool bSawImpact = false;
	bool bSawTargetFlash = false;
	TMap<TWeakObjectPtr<ASRShootTarget>, int32> TargetFlashBaseline;
	TMap<TWeakObjectPtr<ASRShootTarget>, float> TargetRockBaseline;
	float MaxPivotPitchSeen = 0.0f;
	float MaxFallPitchSeen = 0.0f;
	TWeakObjectPtr<ASRShootTarget> DroppedTarget;
};
