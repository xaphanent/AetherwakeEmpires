#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "Weapons/SRWeaponInventoryComponent.h"
#include "SRNetWeaponObserver.generated.h"

class APlayerController;
class ASRMarineCharacter;
class ASRNetWeaponTest;

/**
 * Client half of the catalog weapon, part and inventory replication test.
 *
 * When the host commands a case, this observer sends real weapon switch keys (E, Z) or
 * part cycle keys (1-6). Case 13 sends one clean key burst; case 14 sends an overlapping
 * key burst immediately after the case 13 acknowledgement while that acknowledgement is
 * still in flight. It then checks its local equipped weapon, attachment count, loose part
 * inventory, saved builds and stats before acknowledging the step.
 * Writes Saved/NetWeaponClientReport.txt.
 */
UCLASS()
class AETHERWAKEEMPIRES_API ASRNetWeaponObserver : public AActor
{
	GENERATED_BODY()

public:
	ASRNetWeaponObserver();

	virtual void Tick(float DeltaSeconds) override;

protected:
	void ApplyClientNetSettings();
	void Check(bool bCondition, const FString& Step, const FString& Detail);
	void TickStressBurst();
	void BeginOverlapStressBurst();
	void TickOverlapStressBurst();
	void ApplyAnimInput();
	void UpdateAnimHeading();
	void TickAnimCRelease();
	void ResetAnimRunway();
	void Finish();
	void TickDoneAck();
	APlayerController* FindLocalController() const;
	ASRMarineCharacter* FindLocalMarine() const;
	ASRNetWeaponTest* FindTestActor() const;
	static FKey KeyForCase(int32 Case);

	UPROPERTY()
	TObjectPtr<ASRMarineCharacter> Marine;

	UPROPERTY()
	TObjectPtr<ASRNetWeaponTest> TestActor;

	TArray<FString> Results;
	TArray<FSRPartInstance> SlotsBeforeSwap;
	int32 LastCommandSeq = 0;
	int32 ActiveCase = 0;
	int32 CompletedCases = 0;
	int32 Checks = 0;
	int32 Failures = 0;
	float TotalTime = 0.0f;
	float StageTime = 0.0f;
	float KeyDownTime = 0.0f;
	bool bActionSent = false;
	bool bKeyDown = false;
	bool bCaseChecked = false;
	bool bClientNetApplied = false;
	bool bStressKeyDown = false;
	bool bStressKeysSent = false;
	bool bOverlapAckSent = false;
	bool bOverlapCommandSeen = false;
	bool bOverlapKeysActive = false;
	bool bOverlapKeysSent = false;
	int32 OverlapKeyIndex = 0;
	int32 OverlapKeysBeforeCommand = 0;
	float OverlapNextPressTime = 0.0f;
	TArray<FKey> OverlapHeldKeys;
	TArray<float> OverlapReleaseTimes;
	bool bAnimActionStarted = false;
	bool bAnimWDown = false;
	bool bAnimShiftDown = false;
	bool bAnimAimDown = false;
	bool bAnimHeadingWest = false;
	bool bAnimCDown = false;
	float AnimCReleaseTime = 0.0f;
	float AnimNextCrouchTapTime = 0.0f;
	float AnimSteadySince = -1.0f;
	float AnimNextNotReadyLogTime = 0.0f;
	FString AnimLoggedState;
	int32 StressKeyIndex = 0;
	FKey StressKeyDownKey;
	float StressKeyDownTime = 0.0f;
	float StressNextPressTime = 0.0f;
	bool bFinished = false;
	float DoneAckStartTime = 0.0f;
	float NextDoneAckTime = 0.0f;
	FTimerHandle FinishTimer;
};
