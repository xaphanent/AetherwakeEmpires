#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "SRNetCustomizationObserver.generated.h"

class APlayerController;
class ASRMarineCharacter;
class ASRNetCustomizationTest;

/**
 * Client half of the two-player runtime outfit check.
 *
 * When the host commands a step, this observer requests a palette change and then an
 * outfit change on its local Marine. It checks that the client copy switches to the
 * manifest mesh and keeps the selected palette material on every slot.
 * Writes Saved/NetCustomizationClientReport.txt.
 */
UCLASS()
class AETHERWAKEEMPIRES_API ASRNetCustomizationObserver : public AActor
{
	GENERATED_BODY()

public:
	ASRNetCustomizationObserver();

	virtual void Tick(float DeltaSeconds) override;

protected:
	void Check(bool bCondition, const FString& Step, const FString& Detail);
	void Finish();
	APlayerController* FindLocalController() const;
	ASRMarineCharacter* FindLocalMarine() const;
	ASRNetCustomizationTest* FindTestActor() const;

	UPROPERTY()
	TObjectPtr<ASRMarineCharacter> Marine;

	UPROPERTY()
	TObjectPtr<ASRNetCustomizationTest> TestActor;

	TArray<FString> Results;
	int32 LastCommandSeq = 0;
	int32 ActiveCase = 0;
	int32 CompletedCases = 0;
	bool bStepRequested = false;
	bool bStepChecked = false;
	FString PreviousMesh;
	float TotalTime = 0.0f;
	float StageTime = 0.0f;
	int32 Checks = 0;
	int32 Failures = 0;
	bool bFinished = false;
	FTimerHandle FinishTimer;
};
