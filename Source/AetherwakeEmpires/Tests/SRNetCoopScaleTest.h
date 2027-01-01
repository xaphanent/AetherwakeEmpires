#pragma once

#include "CoreMinimal.h"
#include "AI/SREnemyCharacter.h"
#include "GameFramework/Actor.h"
#include "SRNetCoopScaleTest.generated.h"

class APlayerController;
class ASRAlienWaveSpawner;
class ASRMarineCharacter;
class ASRNetCoopScaleTest;

/** Per-client relay owned by one player controller, so each client can call server RPCs. */
UCLASS()
class AETHERWAKEEMPIRES_API ASRNetCoopScaleClientRelay : public AActor
{
	GENERATED_BODY()

public:
	ASRNetCoopScaleClientRelay();
	virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;

	void Init(ASRNetCoopScaleTest* InHostTest, int32 InClientSlot);

	UFUNCTION(Server, Reliable)
	void ServerClientReady();

	UFUNCTION(Server, Reliable)
	void ServerStageAcked(int32 Stage);

	int32 GetClientSlot() const { return ClientSlot; }

protected:
	UPROPERTY()
	TObjectPtr<ASRNetCoopScaleTest> HostTest;

	UPROPERTY(Replicated)
	int32 ClientSlot = 0;
};

/**
 * Host half of the join and leave co-op scaling check on L_CoverTest.
 *
 * The host starts alone, spawns one AlienTrooper, damages it to about 60% health and
 * records its solo health and damage. A client joins, the host checks that health and
 * damage rise to 2-player values and keep the health fraction, then the client leaves and
 * the host checks that health and damage return to solo values. This single-client cycle
 * runs three times. Then two clients join the same live boss wave together: the host
 * checks the 3-player boss state, enemy count, health and dead enemies, and each client
 * checks the same replicated values before both acknowledge. Writes
 * Saved/NetCoopScaleHostReport.txt.
 */
UCLASS()
class AETHERWAKEEMPIRES_API ASRNetCoopScaleTest : public AActor
{
	GENERATED_BODY()

public:
	ASRNetCoopScaleTest();

	virtual void Tick(float DeltaSeconds) override;
	virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;

	UFUNCTION(Server, Reliable)
	void ServerStageAcked(int32 Stage);

	void HandleJointClientReady(int32 ClientIndex);
	void HandleJointStageAcked(int32 Stage, int32 ClientIndex);

	int32 GetPublishedStage() const { return PublishedStage; }
	float GetPublishedSoloMaxHealth() const { return PublishedSoloMaxHealth; }
	float GetPublishedDuoMaxHealth() const { return PublishedDuoMaxHealth; }
	float GetPublishedBaselineFraction() const { return PublishedBaselineFraction; }
	ASREnemyCharacter* GetTargetEnemy() const { return TargetEnemy; }
	ASREnemyCharacter* GetDeadEnemy() const { return DeadEnemy; }
	ASREnemyCharacter* GetBossEnemy() const { return BossEnemy; }
	ASREnemyCharacter* GetDeadEscort() const { return DeadEscort; }
	ASRAlienWaveSpawner* GetBossEncounter() const { return BossEncounter; }
	ASRAlienWaveSpawner* GetNormalEncounter() const { return NormalEncounter; }
	ASREnemyCharacter* GetNormalEnemy() const { return NormalEnemy; }
	float GetPublishedNormalDuoMaxHealth() const { return PublishedNormalDuoMaxHealth; }
	float GetPublishedNormalFraction() const { return PublishedNormalFraction; }
	const TArray<TObjectPtr<ASREnemyCharacter>>& GetNormalWaveEnemies() const { return NormalWaveEnemies; }
	int32 GetPublishedNormalWaveLiving() const { return PublishedNormalWaveLiving; }
	int32 GetPublishedNormalScaledCount() const { return PublishedNormalScaledCount; }
	ESRBossPhase GetPublishedBossPhase() const { return PublishedBossPhase; }
	float GetPublishedBossDuoMaxHealth() const { return PublishedBossDuoMaxHealth; }
	float GetPublishedBossFraction() const { return PublishedBossFraction; }
	float GetPublishedDeadEscortDuoMax() const { return PublishedDeadEscortDuoMax; }
	int32 GetPublishedBossWaveLiving() const { return PublishedBossWaveLiving; }
	int32 GetPublishedBossScaledCount() const { return PublishedBossScaledCount; }
	float GetPublishedTripleTargetMaxHealth() const { return PublishedTripleTargetMaxHealth; }
	float GetPublishedTripleDeadEnemyMax() const { return PublishedTripleDeadEnemyMax; }
	float GetPublishedTripleNormalMaxHealth() const { return PublishedTripleNormalMaxHealth; }
	int32 GetPublishedTripleNormalWaveLiving() const { return PublishedTripleNormalWaveLiving; }
	int32 GetPublishedTripleNormalScaledCount() const { return PublishedTripleNormalScaledCount; }
	float GetPublishedTripleBossMaxHealth() const { return PublishedTripleBossMaxHealth; }
	float GetPublishedTripleBossFraction() const { return PublishedTripleBossFraction; }
	float GetPublishedTripleDeadEscortMax() const { return PublishedTripleDeadEscortMax; }
	int32 GetPublishedTripleBossWaveLiving() const { return PublishedTripleBossWaveLiving; }
	int32 GetPublishedTripleBossScaledCount() const { return PublishedTripleBossScaledCount; }

protected:
	void Check(bool bCondition, const FString& Step, const FString& Detail);
	void LogStep(const FString& Step, const FString& Detail);
	void WriteReport();
	APlayerController* FindLocalController() const;
	APlayerController* FindRemoteController() const;
	float ExpectedHealth(const ASREnemyCharacter* Enemy, int32 Players) const;
	float ExpectedDamage(const ASREnemyCharacter* Enemy, int32 Players) const;
	void HoldEnemyStill(ASREnemyCharacter* Enemy) const;
	void EnsureJointClientRelays();
	bool AreJointClientsReady() const;
	bool AreJointClientsAcked(int32 Stage) const;
	FString JointAckSummary() const;

	UPROPERTY()
	TObjectPtr<ASRMarineCharacter> HostMarine;

	UPROPERTY(Replicated)
	TObjectPtr<ASREnemyCharacter> TargetEnemy;

	UPROPERTY(Replicated)
	TObjectPtr<ASREnemyCharacter> DeadEnemy;

	UPROPERTY(Replicated)
	TObjectPtr<ASREnemyCharacter> BossEnemy;

	UPROPERTY(Replicated)
	TObjectPtr<ASREnemyCharacter> DeadEscort;

	UPROPERTY(Replicated)
	TObjectPtr<ASRAlienWaveSpawner> BossEncounter;

	UPROPERTY(Replicated)
	TObjectPtr<ASRAlienWaveSpawner> NormalEncounter;

	UPROPERTY(Replicated)
	TObjectPtr<ASREnemyCharacter> NormalEnemy;

	UPROPERTY(Replicated)
	TArray<TObjectPtr<ASREnemyCharacter>> NormalWaveEnemies;

	UPROPERTY(Replicated)
	float PublishedNormalDuoMaxHealth = 0.0f;

	UPROPERTY(Replicated)
	float PublishedNormalFraction = 0.0f;

	UPROPERTY(Replicated)
	int32 PublishedNormalWaveLiving = 0;

	UPROPERTY(Replicated)
	int32 PublishedNormalScaledCount = 0;

	UPROPERTY(Replicated)
	ESRBossPhase PublishedBossPhase = ESRBossPhase::None;

	UPROPERTY(Replicated)
	float PublishedBossDuoMaxHealth = 0.0f;

	UPROPERTY(Replicated)
	float PublishedBossFraction = 0.0f;

	UPROPERTY(Replicated)
	float PublishedDeadEscortDuoMax = 0.0f;

	UPROPERTY(Replicated)
	int32 PublishedBossWaveLiving = 0;

	UPROPERTY(Replicated)
	int32 PublishedBossScaledCount = 0;

	UPROPERTY(Replicated)
	float PublishedTripleTargetMaxHealth = 0.0f;

	UPROPERTY(Replicated)
	float PublishedTripleDeadEnemyMax = 0.0f;

	UPROPERTY(Replicated)
	float PublishedTripleNormalMaxHealth = 0.0f;

	UPROPERTY(Replicated)
	int32 PublishedTripleNormalWaveLiving = 0;

	UPROPERTY(Replicated)
	int32 PublishedTripleNormalScaledCount = 0;

	UPROPERTY(Replicated)
	float PublishedTripleBossMaxHealth = 0.0f;

	UPROPERTY(Replicated)
	float PublishedTripleBossFraction = 0.0f;

	UPROPERTY(Replicated)
	float PublishedTripleDeadEscortMax = 0.0f;

	UPROPERTY(Replicated)
	int32 PublishedTripleBossWaveLiving = 0;

	UPROPERTY(Replicated)
	int32 PublishedTripleBossScaledCount = 0;

	UPROPERTY()
	TArray<TObjectPtr<ASRNetCoopScaleClientRelay>> JointClientRelays;

	int32 JointClientReadyMask = 0;
	int32 JointClientAckStages[2] = {0, 0};

	UPROPERTY(Replicated)
	int32 PublishedStage = 0;

	UPROPERTY(Replicated)
	float PublishedSoloMaxHealth = 0.0f;

	UPROPERTY(Replicated)
	float PublishedDuoMaxHealth = 0.0f;

	UPROPERTY(Replicated)
	float PublishedBaselineFraction = 0.0f;

	int32 ClientAckStage = 0;
	TArray<FString> Results;
	float TotalTime = 0.0f;
	float StateTime = 0.0f;
	float BaselineFraction = 0.0f;
	float NormalBaselineFraction = 0.0f;
	int32 NormalWaveLivingSolo = 0;
	float BossBaselineFraction = 0.0f;
	int32 CompletedCycles = 0;
	int32 State = 0;
	int32 Checks = 0;
	int32 Failures = 0;
	bool bReportWritten = false;
	bool bSimulatedLinkApplied = false;
};

/**
 * Client half of the join and leave co-op scaling check. It watches the replicated enemy
 * after it connects, checks the 2-player max health and health fraction published by the
 * host, acknowledges that stage, then leaves when the host publishes the exit stage.
 * In the final phase two clients join the same live boss wave together and each checks the
 * 3-player boss state, enemy count, health and dead enemies published by the host.
 * Writes Saved/NetCoopScaleClientReport.txt (or Saved/NetCoopScaleClientNReport.txt with
 * -SRNetCoopScaleClientId=N) and exits the client process.
 */
UCLASS()
class AETHERWAKEEMPIRES_API ASRNetCoopScaleObserver : public AActor
{
	GENERATED_BODY()

public:
	ASRNetCoopScaleObserver();

	virtual void Tick(float DeltaSeconds) override;

protected:
	void Check(bool bCondition, const FString& Step, const FString& Detail);
	void LogStep(const FString& Step, const FString& Detail);
	void Finish();
	void AckStage(int32 Stage);
	float ExpectedHealth(const ASREnemyCharacter* Enemy, int32 Players) const;

	UPROPERTY()
	TObjectPtr<ASRNetCoopScaleTest> HostTest;

	UPROPERTY()
	TObjectPtr<ASRNetCoopScaleClientRelay> Relay;

	TArray<FString> Results;
	float TotalTime = 0.0f;
	float WaitTime = 0.0f;
	float JointWaitTime = 0.0f;
	float ReadySendRetryTime = 0.0f;
	int32 ClientId = 0;
	int32 ClientSlot = 0;
	int32 AckedStage = 0;
	int32 Checks = 0;
	int32 Failures = 0;
	bool bSentReady = false;
	bool bFinished = false;
	bool bSimulatedLinkApplied = false;
};
