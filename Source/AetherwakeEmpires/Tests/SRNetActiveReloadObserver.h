#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "SRNetActiveReloadObserver.generated.h"

class APlayerController;
class ASRMarineCharacter;
class ASRNetActiveReloadTest;
class ASRWeaponBase;
class USRActiveReloadComponent;

/**
 * Client half of the focused two-player active reload check.
 *
 * When the host commands a case, this observer sends real R key input through the
 * PlayerController: an early press, a late press, or a press as the local window opens.
 * It checks that the client reload bar uses the server ruling, total time and remaining
 * time. Writes Saved/NetActiveReloadClientReport.txt.
 */
UCLASS()
class AETHERWAKEEMPIRES_API ASRNetActiveReloadObserver : public AActor
{
	GENERATED_BODY()

public:
	ASRNetActiveReloadObserver();

	virtual void Tick(float DeltaSeconds) override;

protected:
	enum class ECaseStage : uint8
	{
		None,
		WaitAmmo,
		WaitLocalReload,
		Timing,
		WaitOutcome,
		WaitReloadEnd
	};

	void Check(bool bCondition, const FString& Step, const FString& Detail);
	void Finish();
	void ApplyClientNetSettings();
	void StartCase(int32 NewCase);
	void CompleteCase();
	void TapReload();
	APlayerController* FindLocalController() const;
	ASRMarineCharacter* FindLocalMarine() const;
	ASRNetActiveReloadTest* FindTestActor() const;
	FString CaseLabel() const;

	UPROPERTY()
	TObjectPtr<ASRMarineCharacter> Marine;

	UPROPERTY()
	TObjectPtr<ASRNetActiveReloadTest> TestActor;

	TWeakObjectPtr<ASRWeaponBase> Weapon;
	TArray<FString> Results;
	float TotalTime = 0.0f;
	float StageTime = 0.0f;
	bool bNetSettingsApplied = false;
	bool bKeyDown = false;
	float KeyUpTime = 0.0f;
	int32 LastCommandSeq = 0;
	int32 ActiveCase = 0;
	int32 PendingCase = 0;
	ECaseStage CaseStage = ECaseStage::None;
	int32 CompletedCases = 0;
	int32 OutcomeBaselineSeq = 0;
	int32 ReloadEndBaseline = 0;
	float LocalPressElapsed = -1.0f;
	bool bLocalPredictedPerfect = false;
	bool bSawWindowOpen = false;
	bool bFocusedClockTest = false;
	bool bFocusedLateRulingTest = false;
	bool bLateEndAckSent = false;
	float FocusFakeRetryUntil = -1.0f;
	FTimerHandle FinishTimer;
	float OutcomeTime = -1.0f;
	float LocalBarRemainingAtOutcome = 0.0f;
	float LocalReloadDuration = 0.0f;
	float ServerDurationAtOutcome = 0.0f;
	float ServerRemainingAtOutcome = 0.0f;
	float LocalProgressAtOutcome = 0.0f;
	int32 Checks = 0;
	int32 Failures = 0;
	bool bFinished = false;
};
