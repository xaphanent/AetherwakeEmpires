#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "InputCoreTypes.h"
#include "SRWeaponSwitchTest.generated.h"

class APlayerController;
class ASRMarineCharacter;
class ASRWeaponBase;

/**
 * Blockout weapon switch check.
 *
 * Starts on the rifle, fires with real LMB input, presses Q to take the projectile weapon,
 * fires that, presses Q to take the plasma weapon, presses Q again to take the rifle back and
 * fires again. Each burst must drop the ammo, the rifle must damage a board and the bolt must
 * exist as an actor.
 *
 * Start the game with -SRWeaponSwitchTest (without -SRProjectileWeapon). Writes
 * Saved/WeaponSwitchReport.txt and quits the game.
 */
UCLASS()
class AETHERWAKEEMPIRES_API ASRWeaponSwitchTest : public AActor
{
	GENERATED_BODY()

public:
	ASRWeaponSwitchTest();

	virtual void Tick(float DeltaSeconds) override;

protected:
	enum class EPhase : uint8
	{
		WaitForPawn,
		WrapToRifle,
		RifleFire,
		SwitchToBolt,
		BoltFire,
		SwitchToPlasma,
		PlasmaFire,
		SwitchToRifle,
		RifleFire2,
		Finished
	};

	void BeginPhase(EPhase NewPhase, float Duration);
	void Check(bool bCondition, const FString& Step, const FString& Detail);
	void Finish();
	void SetKey(const FKey& Key, bool bDown);
	void TapKey(const FKey& Key);
	float LowestTargetHealth() const;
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

	int32 AmmoAtBurstStart = 0;
	float TargetHealthAtBurstStart = -1.0f;
	float LowestTargetHealthSeen = -1.0f;
	bool bSawBolt = false;
};
