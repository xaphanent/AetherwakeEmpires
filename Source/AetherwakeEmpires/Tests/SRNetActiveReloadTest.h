#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "SRTypes.h"
#include "SRNetActiveReloadTest.generated.h"

class APlayerController;
class ASRMarineCharacter;
class ASRShootTarget;
class ASRWeaponBase;

/**
 * Host half of the focused two-player active reload check.
 *
 * Start a listen server with -SRNetActiveReloadTest and join it with
 * -SRNetActiveReloadObserver. The host runs three reload cases with real reload input
 * from the client: an early press, a late press and a perfect press. It checks the server
 * ruling, the server reload time, and the damage bonus on the shot after a perfect reload.
 * Writes Saved/NetActiveReloadHostReport.txt.
 */
UCLASS()
class AETHERWAKEEMPIRES_API ASRNetActiveReloadTest : public AActor
{
	GENERATED_BODY()

public:
	ASRNetActiveReloadTest();

	virtual void BeginPlay() override;
	virtual void Tick(float DeltaSeconds) override;
	virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;

	int32 GetCommandSeq() const { return CommandSeq; }
	int32 GetCommandedCase() const { return CommandedCase; }
	bool AreAllCasesDone() const { return bAllCasesDone; }

protected:
	enum class EStage : uint8
	{
		WaitClient,
		PrepareAmmo,
		WaitReloadStart,
		WaitOutcome,
		WaitReloadEnd,
		WaitNextCase,
		CheckDamage,
		WaitDone
	};

	enum class EFocusStage : uint8
	{
		PrepareAmmo,
		WaitReloadStart,
		WaitOutcome,
		WaitSecondPress,
		WaitReloadEnd,
		WaitPublishDelay,
		WaitDone
	};

	void Check(bool bCondition, const FString& Step, const FString& Detail);
	void Finish();
	void LogLine(const FString& Line);
	APlayerController* FindLocalController() const;
	ASRMarineCharacter* FindHostMarine() const;
	ASRMarineCharacter* FindOtherMarine() const;
	void ApplyHostNetSettings();
	FRotator AimAtTarget() const;
	void FireOneRoundAtTarget();
	void AdvanceToNextCase();
	void TickFocusedClock(float DeltaSeconds, ASRWeaponBase* Weapon);
	void TickLateRuling(float DeltaSeconds, ASRWeaponBase* Weapon);
	FString CaseLabel() const;

	UPROPERTY()
	TObjectPtr<ASRMarineCharacter> ClientMarine;

	UPROPERTY()
	TObjectPtr<ASRShootTarget> Target;

	/** Replicated command to the client observer: run case CommandedCase when the seq changes. */
	UPROPERTY(Replicated)
	int32 CommandSeq = 0;

	UPROPERTY(Replicated)
	int32 CommandedCase = 0;

	UPROPERTY(Replicated)
	bool bAllCasesDone = false;

	TArray<FString> Results;
	EStage Stage = EStage::WaitClient;
	int32 CaseIndex = 0;
	float TotalTime = 0.0f;
	float StageTime = 0.0f;
	float SetupDelay = 0.0f;
	bool bHostNetApplied = false;
	bool bClientPrepared = false;

	TWeakObjectPtr<ASRWeaponBase> ClientWeapon;
	float ReloadStartTime = 0.0f;
	float OutcomeElapsed = 0.0f;
	float ActualReloadDuration = 0.0f;
	float PerfectReloadActual = -1.0f;
	float EarlyReloadActual = -1.0f;
	float LateReloadActual = -1.0f;
	bool bCaseOutcomeChecked = false;
	bool bFocusedClockTest = false;
	bool bLateRulingTest = false;
	enum class ELateRulingStage : uint8
	{
		PrepareAmmo,
		WaitReloadStart,
		WaitOutcome,
		WaitReloadEnd,
		WaitPublishDelay,
		WaitDone
	};
	ELateRulingStage LateRulingStage = ELateRulingStage::PrepareAmmo;
	float LateRulingStageTime = 0.0f;
	float LateRulingStartTime = 0.0f;
	float LateRulingEndTime = 0.0f;
	int32 LateRulingSeqBaseline = 0;
	EFocusStage FocusStage = EFocusStage::PrepareAmmo;
	int32 FocusCase = 0;
	bool bFocusBoundaryInjected = false;
	float FocusBoundaryReported = 0.0f;
	int32 FocusLateSeqBaseline = 0;
	float FocusReloadEndTime = 0.0f;
	float FocusStageTime = 0.0f;
	float FocusReloadStartTime = 0.0f;
	float FocusOutcomeElapsed = 0.0f;
	float FocusDurationBeforeSecond = 0.0f;
	float FocusMultiplierBeforeSecond = 1.0f;
	int32 FocusOutcomeSeqBeforeSecond = 0;
	ESRActiveReloadResult FocusOutcomeBeforeSecond = ESRActiveReloadResult::None;
	int32 Checks = 0;
	int32 Failures = 0;
	bool bFinished = false;
};
