#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "SRWeaponSystemTest.generated.h"

class ASRMarineCharacter;
class ASRWeaponBase;

/**
 * Headless checks for the integrated weapon system:
 * - twelve catalog weapons and six modular slots
 * - armor cross-class penalties
 * - part stats, upgrades, scrap yields and inventory limits
 * - actual firing (shotgun pellets, semi-auto trigger, reload)
 * - fire/reload/part audio counters and generated PCM
 * - holding poses for locomotion and low-ready cover on every weapon
 * - enemy armor penetration through a fitted muzzle part
 *
 * Start with -SRWeaponSystemTest on L_CoverTest. Writes Saved/WeaponSystemReport.txt.
 */
UCLASS()
class AETHERWAKEEMPIRES_API ASRWeaponSystemTest : public AActor
{
	GENERATED_BODY()

public:
	ASRWeaponSystemTest();

	virtual void Tick(float DeltaSeconds) override;

protected:
	enum class EPhase : uint8
	{
		WaitForPawn,
		ShotgunFire,
		PistolFire,
		ReloadWait,
		PistolIdle,
		Finished
	};

	void RunStaticChecks();
	void BeginPhase(EPhase NewPhase, float Duration);
	void Check(bool bCondition, const FString& Step, const FString& Detail);
	void Finish();
	APlayerController* GetPC() const;
	float LowestTargetHealth() const;

	EPhase Phase = EPhase::WaitForPawn;
	float PhaseTime = 0.0f;
	float PhaseDuration = 0.0f;
	float TotalTime = 0.0f;
	bool bFinished = false;

	TArray<FString> Results;
	int32 Checks = 0;
	int32 Failures = 0;

	TWeakObjectPtr<ASRMarineCharacter> Marine;
	TWeakObjectPtr<ASRWeaponBase> TestWeapon;

	int32 ShotResolvedCount = 0;
	int32 FireCountBefore = 0;
	int32 ReloadStartBefore = 0;
	int32 ReloadEndBefore = 0;
	int32 PistolTierIndex = 0;
	float TargetHealthBeforeShotgun = -1.0f;
	bool bSawReloadingPose = false;
};
