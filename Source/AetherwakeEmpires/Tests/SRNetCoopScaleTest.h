#pragma once

#include "CoreMinimal.h"
#include "AI/SREnemyCharacter.h"
#include "GameFramework/Actor.h"
#include "SRNetCoopScaleTest.generated.h"

class APlayerController;
class ASRAlienWaveSpawner;
class ASRMarineCharacter;

/**
 * Host half of the two-player join and leave co-op scaling check on L_CoverTest.
 *
 * The host starts alone, spawns one AlienTrooper, damages it to about 60% health and
 * records its solo health and damage. When the client joins, the host checks that health
 * and damage rise to 2-player values and keep the health fraction. After the client
 * acknowledges the replicated 2-player health, the host asks it to leave and checks that
 * health and damage return to solo values. Writes Saved/NetCoopScaleHostReport.txt.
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

protected:
	void Check(bool bCondition, const FString& Step, const FString& Detail);
	void LogStep(const FString& Step, const FString& Detail);
	void WriteReport();
	APlayerController* FindLocalController() const;
	APlayerController* FindRemoteController() const;
	float ExpectedHealth(const ASREnemyCharacter* Enemy, int32 Players) const;
	float ExpectedDamage(const ASREnemyCharacter* Enemy, int32 Players) const;
	void HoldEnemyStill(ASREnemyCharacter* Enemy) const;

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
 * Writes Saved/NetCoopScaleClientReport.txt and exits the client process.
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

	TArray<FString> Results;
	float TotalTime = 0.0f;
	float WaitTime = 0.0f;
	int32 AckedStage = 0;
	int32 Checks = 0;
	int32 Failures = 0;
	bool bFinished = false;
	bool bSimulatedLinkApplied = false;
};
