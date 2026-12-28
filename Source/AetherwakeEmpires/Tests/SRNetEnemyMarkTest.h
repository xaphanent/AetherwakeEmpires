#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "SRNetEnemyMarkTest.generated.h"

class ASRMarineCharacter;
class ASRCoverActor;
class ASRStationGenerator;
class ASRStationImpactTestEnemy;
class ASRWeaponBase;
struct FHitResult;

/**
 * Host half of the two-player enemy gunshot mark check on L_Station.
 *
 * The client observer calls Server_ClientReady after its replicated station is ready. The host
 * then aims a real enemy at a player Marine behind a station wall, lets the enemy fire one shot
 * through its normal shooting path, checks the host mark, and publishes the expected wall hit
 * point so the client can compare its own mark. Writes Saved/NetEnemyMarkHostReport.txt and stays
 * up until the run script stops it.
 */
UCLASS()
class AETHERWAKEEMPIRES_API ASRNetEnemyMarkTest : public AActor
{
	GENERATED_BODY()

public:
	ASRNetEnemyMarkTest();

	virtual void Tick(float DeltaSeconds) override;
	virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;

	int32 GetShotSeq() const { return ShotSeq; }
	FVector GetExpectedHitPoint() const { return ExpectedHitPoint; }
	FVector GetExpectedHitNormal() const { return ExpectedHitNormal; }
	FVector GetExpectedPlayerHitPoint() const { return ExpectedPlayerHitPoint; }
	FVector GetExpectedPlayerHitNormal() const { return ExpectedPlayerHitNormal; }
	FVector GetExpectedCoverHitPoint() const { return ExpectedCoverHitPoint; }
	FVector GetExpectedCoverHitNormal() const { return ExpectedCoverHitNormal; }
	FVector GetExpectedClientHitPoint() const { return ExpectedClientHitPoint; }
	FVector GetExpectedClientHitNormal() const { return ExpectedClientHitNormal; }

protected:
	void Check(bool bCondition, const FString& Step, const FString& Detail);
	void LogStep(const FString& Step, const FString& Detail);
	void Finish();
	APlayerController* FindLocalController() const;
	APlayerController* FindRemoteController() const;
	bool FindStationWall(const FVector& Eye, FHitResult& OutHit) const;
	bool TraceLine(const FVector& Start, const FVector& End, const AActor* IgnoreA, ECollisionChannel Channel, FHitResult& OutHit) const;
	ASRStationImpactTestEnemy* SpawnEnemyAt(const FVector& Location);
	void PublishShot();

	UPROPERTY()
	TObjectPtr<ASRMarineCharacter> HostMarine;

	UPROPERTY()
	TObjectPtr<ASRMarineCharacter> ClientMarine;

	UPROPERTY()
	TObjectPtr<ASRStationImpactTestEnemy> Enemy;

	UPROPERTY()
	TObjectPtr<ASRWeaponBase> PlayerWeapon;

	UPROPERTY()
	TObjectPtr<ASRCoverActor> Cover;

	UPROPERTY(Replicated)
	int32 ShotSeq = 0;

	UPROPERTY(Replicated)
	FVector ExpectedHitPoint = FVector::ZeroVector;

	UPROPERTY(Replicated)
	FVector ExpectedHitNormal = FVector::ZeroVector;

	UPROPERTY(Replicated)
	FVector ExpectedPlayerHitPoint = FVector::ZeroVector;

	UPROPERTY(Replicated)
	FVector ExpectedPlayerHitNormal = FVector::ZeroVector;

	UPROPERTY(Replicated)
	FVector ExpectedCoverHitPoint = FVector::ZeroVector;

	UPROPERTY(Replicated)
	FVector ExpectedCoverHitNormal = FVector::ZeroVector;

	UPROPERTY(Replicated)
	FVector ExpectedClientHitPoint = FVector::ZeroVector;

	UPROPERTY(Replicated)
	FVector ExpectedClientHitNormal = FVector::ZeroVector;

	TArray<FString> Results;
	float TotalTime = 0.0f;
	float StateTime = 0.0f;
	int32 State = 0;
	int32 Checks = 0;
	int32 Failures = 0;
	bool bPlayersLogged = false;
	bool bHostLagApplied = false;
	bool bHostLossApplied = false;
	bool bFinished = false;
	bool bSetupOk = false;
	int32 ShotsBefore = 0;
	int32 MarksBefore = 0;
	int32 PlayerMarksBefore = 0;
	int32 PlayerAmmoBefore = 0;
	int32 CoverShotsBefore = 0;
	int32 CoverMarksBefore = 0;
	int32 ClientShotsBefore = 0;
	int32 ClientMarksBefore = 0;
	float HealthBefore = 0.0f;
	float PlayerHealthBefore = 0.0f;
	float CoverHealthBefore = 0.0f;
	float ClientHealthBefore = 0.0f;
	TWeakObjectPtr<AActor> WallActor;
	FVector StartLocation = FVector::ZeroVector;
	FVector EnemyLocation = FVector::ZeroVector;
	FVector WallPoint = FVector::ZeroVector;
	FVector WallNormal = FVector::ZeroVector;
	FString WallComponent;
};

UCLASS()
class AETHERWAKEEMPIRES_API ASRNetEnemyMarkObserver : public AActor
{
	GENERATED_BODY()

public:
	ASRNetEnemyMarkObserver();

	virtual void Tick(float DeltaSeconds) override;

protected:
	void Check(bool bCondition, const FString& Step, const FString& Detail);
	void LogStep(const FString& Step, const FString& Detail);
	void Finish();

	UPROPERTY()
	TObjectPtr<ASRNetEnemyMarkTest> HostTest;

	TArray<FString> Results;
	float TotalTime = 0.0f;
	float ReadyWaitTime = 0.0f;
	int32 Checks = 0;
	int32 Failures = 0;
	int32 BaselineMarks = 0;
	int32 ExpectedShotSeq = 0;
	FVector ExpectedHitPoint = FVector::ZeroVector;
	FVector ExpectedHitNormal = FVector::ZeroVector;
	FVector ExpectedPlayerHitPoint = FVector::ZeroVector;
	FVector ExpectedPlayerHitNormal = FVector::ZeroVector;
	FVector ExpectedCoverHitPoint = FVector::ZeroVector;
	FVector ExpectedCoverHitNormal = FVector::ZeroVector;
	FVector ExpectedClientHitPoint = FVector::ZeroVector;
	FVector ExpectedClientHitNormal = FVector::ZeroVector;
	bool bSentReady = false;
	bool bLagApplied = false;
	bool bLossApplied = false;
	bool bFinished = false;
};
