#pragma once

#include "CoreMinimal.h"
#include "AI/SREnemyCharacter.h"
#include "GameFramework/Actor.h"
#include "SRNetBossTest.generated.h"

class APlayerController;
class ASRAlienWaveSpawner;
class ASRMarineCharacter;

/**
 * Host half of the two-player boss and co-op scaling check on L_CoverTest.
 *
 * With two real players connected, the host checks that the first encounter wave scales to
 * eight enemies with 2-player health, then spawns a real AlienBoss and checks Phase2 and
 * Phase3 transitions, ability locks, Shockwave warning, DeployDrones, safe Drone add spots,
 * 2-player boss and add health, and that boss death clears its adds. Each stage is published
 * and the client observer checks its replicated copy before the next stage starts.
 * Writes Saved/NetBossHostReport.txt.
 */
UCLASS()
class AETHERWAKEEMPIRES_API ASRNetBossTest : public AActor
{
	GENERATED_BODY()

public:
	ASRNetBossTest();

	virtual void Tick(float DeltaSeconds) override;
	virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;

	UFUNCTION(Server, Reliable)
	void ServerClientReady();
	bool HasClientReady() const { return bClientReady; }

	UFUNCTION(Server, Reliable)
	void ServerStageAcked(int32 Stage);

	int32 GetPublishedStage() const { return PublishedStage; }
	int32 GetPublishedWaveEnemyCount() const { return PublishedWaveEnemyCount; }
	float GetPublishedTrooperMaxHealth() const { return PublishedTrooperMaxHealth; }
	float GetPublishedDroneMaxHealth() const { return PublishedDroneMaxHealth; }
	float GetPublishedBossMaxHealth() const { return PublishedBossMaxHealth; }

protected:
	void Check(bool bCondition, const FString& Step, const FString& Detail);
	void LogStep(const FString& Step, const FString& Detail);
	void WriteReport();
	APlayerController* FindLocalController() const;
	APlayerController* FindRemoteController() const;
	float ExpectedScaledHealth(const ASREnemyCharacter* Enemy) const;
	void HoldEnemyStill(ASREnemyCharacter* Enemy) const;
	void HoldLivingDronesStill() const;
	int32 CountLivingDrones() const;
	int32 CountSafeDrones(int32& OutTotal, int32& OutOverlap, int32& OutPath, int32& OutScaled) const;

	UPROPERTY()
	TObjectPtr<ASRMarineCharacter> HostMarine;

	UPROPERTY()
	TObjectPtr<ASRMarineCharacter> ClientMarine;

	UPROPERTY()
	TObjectPtr<ASRAlienWaveSpawner> Spawner;

	UPROPERTY()
	TObjectPtr<ASREnemyCharacter> Boss;

	UPROPERTY(Replicated)
	bool bClientReady = false;

	UPROPERTY(Replicated)
	int32 PublishedStage = 0;

	UPROPERTY(Replicated)
	int32 PublishedWaveEnemyCount = 0;

	UPROPERTY(Replicated)
	float PublishedTrooperMaxHealth = 0.0f;

	UPROPERTY(Replicated)
	float PublishedDroneMaxHealth = 0.0f;

	UPROPERTY(Replicated)
	float PublishedBossMaxHealth = 0.0f;

	int32 ClientAckStage = 0;
	TArray<FString> Results;
	float TotalTime = 0.0f;
	float StateTime = 0.0f;
	int32 State = 0;
	int32 Checks = 0;
	int32 Failures = 0;
	bool bReportWritten = false;
	bool bLoggedPlayers = false;
	bool bWaveSpawned = false;
	bool bBossSpawned = false;
	bool bDeployDone = false;
	bool bPhase2Triggered = false;
	bool bShockwaveStarted = false;
	bool bPhase3Triggered = false;
	bool bDeathTriggered = false;
};

/**
 * Client half of the boss and co-op scaling check. It watches the replicated encounter wave,
 * boss phase, Shockwave warning, Drone adds and boss death, compares health against the
 * host-published 2-player values, and acknowledges each stage so the host can continue.
 * Writes Saved/NetBossClientReport.txt and exits the client process.
 */
UCLASS()
class AETHERWAKEEMPIRES_API ASRNetBossObserver : public AActor
{
	GENERATED_BODY()

public:
	ASRNetBossObserver();

	virtual void Tick(float DeltaSeconds) override;

protected:
	void Check(bool bCondition, const FString& Step, const FString& Detail);
	void LogStep(const FString& Step, const FString& Detail);
	void Finish();
	void AckStage(int32 Stage);
	ASREnemyCharacter* FindBoss();
	bool DroneAddsMatch(int32 ExpectedCount, int32& OutAlive, int32& OutScaled, int32& OutTotal) const;

	UPROPERTY()
	TObjectPtr<ASRNetBossTest> HostTest;

	UPROPERTY()
	TObjectPtr<ASREnemyCharacter> Boss;

	TArray<FString> Results;
	float TotalTime = 0.0f;
	float ReadyWaitTime = 0.0f;
	float ReadySendRetryTime = 0.0f;
	float PendingTime = 0.0f;
	float FinalWaitTime = 0.0f;
	int32 AckedStage = 0;
	int32 PendingStage = 0;
	int32 Checks = 0;
	int32 Failures = 0;
	bool bSentReady = false;
	bool bFinished = false;
	bool bFinalWait = false;
};
