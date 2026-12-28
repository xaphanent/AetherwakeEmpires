#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "SRRockCaptureTest.generated.h"

class APlayerController;
class ASRMarineCharacter;
class ASRShootTarget;

/**
 * Target rock capture.
 *
 * Stands off to the side of the middle board, fires one short burst with real LMB input and
 * saves a frame while the board leans back, so the hit reaction can be seen. It also checks
 * that the pivot rotation changed.
 *
 * Start the game with -SRRockCapture and the renderer on. Writes Saved/RockCapture.png and
 * Saved/RockCaptureReport.txt, then quits.
 */
UCLASS()
class AETHERWAKEEMPIRES_API ASRRockCaptureTest : public AActor
{
	GENERATED_BODY()

public:
	ASRRockCaptureTest();

	virtual void Tick(float DeltaSeconds) override;

protected:
	void Check(bool bCondition, const FString& Step, const FString& Detail);
	void Finish();
	void SetKey(const FKey& Key, bool bDown);
	APlayerController* GetPC() const;

	UPROPERTY()
	TObjectPtr<ASRShootTarget> Target;

	TWeakObjectPtr<ASRMarineCharacter> Marine;

	TArray<FString> Results;
	int32 Checks = 0;
	int32 Failures = 0;
	float TotalTime = 0.0f;
	float PhaseTime = 0.0f;
	int32 CapturePhase = 0;
	float MaxPitchSeen = 0.0f;
	int32 AmmoBefore = 0;
	bool bFiring = false;
	bool bShotRequested = false;
	bool bFallShotRequested = false;
	bool bFinished = false;
};
