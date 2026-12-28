#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "SRTypes.h"
#include "SRNetWeaponTest.generated.h"

class APlayerController;
class ASRMarineCharacter;

/**
 * Host half of the two-player catalog weapon, part and inventory replication test.
 *
 * Start a listen server with -SRNetWeaponTest and join it with -SRNetWeaponObserver.
 * The host commands 34 cases. The client switches catalog weapons with real E and Z keys,
 * sends part cycle keys, and checks its local weapon, loose inventory and saved builds after
 * each case. Cases 13 and 14 are stress steps: case 13 sends one clean burst, and case 14
 * sends overlapping weapon and part keys while the case 13 acknowledgement is in flight.
 * The host checks the server copy and the client acknowledgement.
 * Writes Saved/NetWeaponHostReport.txt.
 */
UCLASS()
class AETHERWAKEEMPIRES_API ASRNetWeaponTest : public AActor
{
	GENERATED_BODY()

public:
	ASRNetWeaponTest();

	virtual void BeginPlay() override;
	virtual void Tick(float DeltaSeconds) override;
	virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;

	int32 GetCommandSeq() const { return CommandSeq; }
	int32 GetCommandedCase() const { return CommandedCase; }
	bool AreAllCasesDone() const { return bAllCasesDone; }
	/** True once the host got the client final done acknowledgement; replicated to the client so it can exit. */
	bool IsDoneAckConfirmed() const { return bDoneAckConfirmed; }

protected:
	void ApplyHostNetSettings();
	void Check(bool bCondition, const FString& Step, const FString& Detail);
	void StartCase(int32 NewCase);
	void Finish();
	APlayerController* FindLocalController() const;
	ASRMarineCharacter* FindHostMarine() const;
	ASRMarineCharacter* FindOtherMarine() const;

	UPROPERTY()
	TObjectPtr<ASRMarineCharacter> ClientMarine;

	/** Replicated command to the client observer: run case CommandedCase when the seq changes. */
	UPROPERTY(Replicated)
	int32 CommandSeq = 0;

	UPROPERTY(Replicated)
	int32 CommandedCase = 0;

	UPROPERTY(Replicated)
	bool bAllCasesDone = false;

	UPROPERTY(Replicated)
	bool bDoneAckConfirmed = false;

	TArray<FString> Results;
	TArray<FSRPartInstance> ViperPartsBeforeSwitch;
	FString StressStateDetail;
	int32 ActiveCase = 0;
	float TotalTime = 0.0f;
	float StageTime = 0.0f;
	float DoneTime = 0.0f;
	float DoneAckSeenTime = 0.0f;
	bool bDoneAckSeen = false;
	/** -SRLaneHold=<s>: keep each moving body case live for this long before its check, so the runway turn points trigger. */
	float LaneHoldSeconds = 0.0f;
	int32 Checks = 0;
	int32 Failures = 0;
	bool bStarted = false;
	bool bHostNetApplied = false;
	bool bStressStateLatched = false;
	bool bWaitingDone = false;
	bool bFinished = false;
};
