#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "SRNetSectorFlowTest.generated.h"

class ASRNetSectorFlowTest;
class ASRStationObjective;

/** Per-client relay owned by one player controller, so the client can call server RPCs. */
UCLASS()
class AETHERWAKEEMPIRES_API ASRNetSectorFlowClientRelay : public AActor
{
	GENERATED_BODY()

public:
	ASRNetSectorFlowClientRelay();

	void Init(ASRNetSectorFlowTest* InHostTest);

	UFUNCTION(Server, Reliable)
	void ServerClientReady();

	UFUNCTION(Server, Reliable)
	void ServerStageAcked(int32 Stage);

protected:
	UPROPERTY()
	TObjectPtr<ASRNetSectorFlowTest> HostTest;
};

/**
 * Host half of the two-player sector flow check.
 *
 * The host starts on L_Sector?listen with -SRNetSectorFlowTest. With one real client it checks
 * the sector map, selects the corporate station, deploys to L_Station for both players, checks
 * the active mission and generated station, places the client near one room objective so the
 * client completes it, checks that both sides see its completion, completes the remaining
 * objectives and the encounter, then checks the return to L_Sector for both players. Each map
 * gets a fresh harness actor, while the result state is static so checks from every map land in
 * one report. Each stage is published and the client checks its replicated copy before it
 * acknowledges.
 * Writes Saved/NetSectorFlowHostReport.txt.
 */
UCLASS()
class AETHERWAKEEMPIRES_API ASRNetSectorFlowTest : public AActor
{
	GENERATED_BODY()

public:
	ASRNetSectorFlowTest();

	virtual void Tick(float DeltaSeconds) override;
	virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;

	void HandleClientReady(int32 ClientIndex);
	void HandleStageAcked(int32 Stage);

	int32 GetPublishedStage() const { return PublishedStage; }
	FName GetClientObjectiveId() const { return ClientObjectiveId; }
	bool HasClientReady(int32 ClientIndex) const;
	int32 GetPublishedPlayerCount() const { return PublishedPlayerCount; }

protected:
	void Check(bool bCondition, const FString& Step, const FString& Detail);
	void LogStep(const FString& Step, const FString& Detail);
	void WriteReport();
	void Finish(float ExitDelaySeconds = 1.0f);
	APlayerController* FindLocalController() const;
	APlayerController* FindRemoteController() const;
	ASRNetSectorFlowClientRelay* FindOwnedRelay(APlayerController* RelayOwner) const;
	void EnsureClientRelay();
	void PublishStage(int32 Stage);
	int32 CountPlayers() const;

	UPROPERTY()
	TObjectPtr<ASRNetSectorFlowClientRelay> ClientRelay;

	UPROPERTY(Replicated)
	int32 ClientReadyMask = 0;

	UPROPERTY(Replicated)
	int32 PublishedStage = 0;

	UPROPERTY(Replicated)
	int32 PublishedPlayerCount = 0;

	UPROPERTY(Replicated)
	FName ClientObjectiveId;

	UPROPERTY()
	TObjectPtr<ASRStationObjective> ClientObjective;

	static int32 HostStage;
	static int32 Checks;
	static int32 Failures;
	static TArray<FString> Results;
	static bool bFinished;
	static bool bExitRequested;

	bool bClientReadyOnMap = false;
	int32 ClientAckedStage = 0;
	float MapTime = 0.0f;
	float StageWaitTime = 0.0f;
	float ExitDelay = 0.0f;
	bool bChecksDone = false;
	int32 ClientObjectiveStep = 0;
};

/**
 * Client half of the two-player sector flow check. It runs on a real client that joins the
 * listen host with -SRNetSectorFlowObserver. It checks the sector map, travels with the host
 * to L_Station, checks the replicated active mission and objectives, completes one room
 * objective and sees its replicated completion, travels back to L_Sector, checks the completed
 * mission, and acknowledges each stage to the host.
 * Writes Saved/NetSectorFlowClientReport.txt and exits the client process.
 */
UCLASS()
class AETHERWAKEEMPIRES_API ASRNetSectorFlowObserver : public AActor
{
	GENERATED_BODY()

public:
	ASRNetSectorFlowObserver();

	virtual void Tick(float DeltaSeconds) override;

protected:
	void Check(bool bCondition, const FString& Step, const FString& Detail);
	void LogStep(const FString& Step, const FString& Detail);
	void Finish();
	void AckStage(int32 Stage);
	APlayerController* FindLocalController() const;

	UPROPERTY()
	TObjectPtr<ASRNetSectorFlowTest> HostTest;

	UPROPERTY()
	TObjectPtr<ASRNetSectorFlowClientRelay> Relay;

	static int32 ClientStage;
	static int32 Checks;
	static int32 Failures;
	static TArray<FString> Results;
	static bool bFinished;

	float MapTime = 0.0f;
	float ReadyRetryTime = 0.0f;
	float ExitDelay = -1.0f;
	bool bSentReady = false;
	bool bClientObjectiveSent = false;
};
