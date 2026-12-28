#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "SRFiringRangeTest.generated.h"

class ASRMarineCharacter;
class ASRShootTarget;
class ASRWeaponBase;

/**
 * 30-second firing range. The Marine fires the rifle at one static target with real key
 * input, and every shot is logged with aim pitch, spread and the hit point, so recoil,
 * spread and the aim kick can be tuned from data.
 *
 * Start the game with -SRFiringRange. The harness writes Saved/FiringRange.csv and
 * Saved/FiringRangeReport.txt, then quits the game.
 */
UCLASS()
class AETHERWAKEEMPIRES_API ASRFiringRangeTest : public AActor
{
	GENERATED_BODY()

public:
	ASRFiringRangeTest();

	virtual void BeginPlay() override;
	virtual void Tick(float DeltaSeconds) override;

protected:
	void SetUp();
	void FaceTarget();
	void HandleShot(float TimeSeconds, float AimPitch, float Spread, bool bHit, const FHitResult& Hit);
	void CompletePendingRow();
	void Finish();

	UPROPERTY()
	TObjectPtr<ASRMarineCharacter> Marine;

	UPROPERTY()
	TObjectPtr<ASRShootTarget> Target;

	TWeakObjectPtr<ASRWeaponBase> Weapon;

	TArray<FString> Rows;
	/** Row waiting for the kick values, which are set after the shot is reported. */
	FString PendingRow;
	bool bRowPending = false;
	float StartTime = -1.0f;
	float NextPhaseTime = 0.0f;
	float WaitTime = 0.0f;
	bool bFiring = false;
	/** Bursts fired so far, to choose the aimed one. */
	int32 Bursts = 0;
	/** True while the right mouse button is held down by the harness. */
	bool bAimKeyDown = false;
	bool bFinished = false;

	int32 Shots = 0;
	int32 Hits = 0;
	float FirstSpread = 0.0f;
	float SpreadSum = 0.0f;
	float SpreadMax = 0.0f;
	float FirstPitch = 0.0f;
	float LastPitch = 0.0f;

	/** Shake scale range for the report. Length comes from the shake class. */
	bool bShakeSeen = false;
	float ShakeScaleMin = 0.0f;
	float ShakeScaleMax = 0.0f;
	/** Shots whose shake reached the camera manager. */
	int32 ShakePlayedShots = 0;

	/** True while the row being completed was fired aimed down sights. */
	bool bPendingAimed = false;
	/** Aimed shots and their shake scale range, printed in the report. */
	int32 AimedShots = 0;
	bool bAimedShakeSeen = false;
	float AimedShakeMin = 0.0f;
	float AimedShakeMax = 0.0f;

	/** Length of the shake class, which no shot can change. */
	static float ShotShakeLength();

	static constexpr float RangeSeconds = 30.0f;
	static constexpr float BurstSeconds = 1.0f;
	static constexpr float PauseSeconds = 1.0f;
};
