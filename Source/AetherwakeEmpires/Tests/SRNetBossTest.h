#pragma once

#include "CoreMinimal.h"
#include "AI/SREnemyCharacter.h"
#include "GameFramework/Actor.h"
#include "SRNetBossTest.generated.h"

class APlayerController;
class ASRAlienWaveSpawner;
class ASRMarineCharacter;
class ASRNetBossTest;

/** Per-client relay owned by one player controller, so each client can call server RPCs. */
UCLASS()
class AETHERWAKEEMPIRES_API ASRNetBossClientRelay : public AActor
{
	GENERATED_BODY()

public:
	ASRNetBossClientRelay();
	virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;

	void Init(ASRNetBossTest* InHostTest, int32 InClientSlot);

	UFUNCTION(Server, Reliable)
	void ServerClientReady();

	UFUNCTION(Server, Reliable)
	void ServerStageAcked(int32 Stage);

	int32 GetClientSlot() const { return ClientSlot; }

protected:
	UPROPERTY()
	TObjectPtr<ASRNetBossTest> HostTest;

	UPROPERTY(Replicated)
	int32 ClientSlot = 0;
};

/**
 * Host half of the boss and co-op scaling check on L_CoverTest.
 *
 * Runs with one real client (two players), or with -SRNetBossTwoClientTest for two real
 * clients (three players). The host checks that the first encounter wave scales with the
 * connected player count, then spawns a real AlienBoss and checks Phase2 and Phase3
 * transitions, ability locks, Shockwave warning, DeployDrones, safe Drone add spots, scaled
 * boss and add health, and that boss death clears its adds. Each stage is published and every
 * client observer checks its replicated copy before the next stage starts.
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
	void ServerClientReady(int32 ClientIndex);
	bool HasClientReady(int32 ClientIndex) const;

	UFUNCTION(Server, Reliable)
	void ServerStageAcked(int32 Stage, int32 ClientIndex);

	int32 GetPublishedStage() const { return PublishedStage; }
	int32 GetPublishedWaveEnemyCount() const { return PublishedWaveEnemyCount; }
	int32 GetPublishedPlayerCount() const { return PublishedPlayerCount; }
	float GetPublishedTrooperMaxHealth() const { return PublishedTrooperMaxHealth; }
	float GetPublishedDroneMaxHealth() const { return PublishedDroneMaxHealth; }
	float GetPublishedBossMaxHealth() const { return PublishedBossMaxHealth; }

protected:
	void Check(bool bCondition, const FString& Step, const FString& Detail);
	void LogStep(const FString& Step, const FString& Detail);
	void WriteReport();
	APlayerController* FindLocalController() const;
	int32 GetRequiredClientCount() const { return RequiredClientCount; }
	int32 GetExpectedPlayerCount() const { return RequiredClientCount + 1; }
	int32 GetExpectedWaveOneCount() const;
	void EnsureClientRelays();
	bool AreAllClientsReady() const;
	bool AllClientsAcked(int32 Stage) const;
	FString AckSummary() const;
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

	UPROPERTY()
	TArray<TObjectPtr<ASRNetBossClientRelay>> ClientRelays;

	UPROPERTY(Replicated)
	int32 ClientReadyMask = 0;

	UPROPERTY(Replicated)
	int32 PublishedStage = 0;

	UPROPERTY(Replicated)
	int32 PublishedWaveEnemyCount = 0;

	UPROPERTY(Replicated)
	int32 PublishedPlayerCount = 0;

	UPROPERTY(Replicated)
	float PublishedTrooperMaxHealth = 0.0f;

	UPROPERTY(Replicated)
	float PublishedDroneMaxHealth = 0.0f;

	UPROPERTY(Replicated)
	float PublishedBossMaxHealth = 0.0f;

	int32 ClientAckStages[2] = {0, 0};
	int32 RequiredClientCount = 1;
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
 * host-published scaled values, and acknowledges each stage so the host can continue.
 * Writes Saved/NetBossClientReport.txt (or Saved/NetBossClientNReport.txt with -SRNetBossClientId=N)
 * and exits the client process.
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
	TObjectPtr<ASRNetBossClientRelay> Relay;

	UPROPERTY()
	TObjectPtr<ASREnemyCharacter> Boss;

	TArray<FString> Results;
	float TotalTime = 0.0f;
	float ReadySendRetryTime = 0.0f;
	float PendingTime = 0.0f;
	float FinalWaitTime = 0.0f;
	int32 ClientId = 0;
	int32 ClientSlot = 0;
	int32 AckedStage = 0;
	int32 PendingStage = 0;
	int32 Checks = 0;
	int32 Failures = 0;
	bool bSentReady = false;
	bool bFinished = false;
	bool bFinalWait = false;
};
