#pragma once

#include "CoreMinimal.h"
#include "AI/SREnemyCharacter.h"
#include "GameFramework/Actor.h"
#include "SRNetEnemyMoveTest.generated.h"

class APlayerController;
class ASRMarineCharacter;

/**
 * Host half of the two-player moving-enemy check on L_CoverTest.
 *
 * The host spawns a real ASREnemyCharacter through the normal game spawn path, lets its
 * utility brain and character movement drive it, checks replicated damage and death, and
 * publishes its position, velocity, health, animation state and death state so the client
 * can compare its copy. Writes Saved/NetEnemyMoveHostReport.txt and stays up until the run
 * script stops it.
 */
UCLASS()
class AETHERWAKEEMPIRES_API ASRNetEnemyMoveTest : public AActor
{
	GENERATED_BODY()

public:
	ASRNetEnemyMoveTest();

	virtual void Tick(float DeltaSeconds) override;
	virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;

	UFUNCTION(Server, Reliable)
	void ServerClientReady();
	bool HasClientReady() const { return bClientReady; }

	UFUNCTION(Server, Reliable)
	void ServerDamageObserved();
	bool HasClientObservedDamage() const { return bClientDamageObserved; }

	bool HasPublishedEnemy() const { return bEnemyPublished; }
	FVector GetPublishedEnemyLocation() const { return PublishedEnemyLocation; }
	FString GetPublishedEnemyClip() const { return PublishedEnemyClip; }
	FString GetPublishedEnemyState() const { return PublishedEnemyState; }
	float GetPublishedEnemySpeed() const { return PublishedEnemySpeed; }
	ESREnemyArchetype GetPublishedEnemyArchetype() const { return PublishedEnemyArchetype; }
	FString GetPublishedEnemyWeaponMountBone() const { return PublishedEnemyWeaponMountBone; }
	bool IsPublishedEnemyWeaponHeldInHand() const { return bPublishedEnemyWeaponHeldInHand; }
	bool IsPublishedEnemyWeaponRealMesh() const { return bPublishedEnemyWeaponRealMesh; }
	bool HasPublishedDamage() const { return bDamagePublished; }
	float GetPublishedEnemyHealth() const { return PublishedEnemyHealth; }
	bool HasPublishedDeath() const { return bDeathPublished; }

protected:
	void Check(bool bCondition, const FString& Step, const FString& Detail);
	void LogStep(const FString& Step, const FString& Detail);
	void WriteReport();
	APlayerController* FindLocalController() const;
	APlayerController* FindRemoteController() const;

	UPROPERTY()
	TObjectPtr<ASRMarineCharacter> HostMarine;

	UPROPERTY()
	TObjectPtr<ASRMarineCharacter> ClientMarine;

	UPROPERTY()
	TObjectPtr<ASREnemyCharacter> Enemy;

	UPROPERTY(Replicated)
	bool bClientReady = false;

	UPROPERTY(Replicated)
	bool bEnemyPublished = false;

	UPROPERTY(Replicated)
	FVector PublishedEnemyLocation = FVector::ZeroVector;

	UPROPERTY(Replicated)
	FString PublishedEnemyClip;

	UPROPERTY(Replicated)
	FString PublishedEnemyState;

	UPROPERTY(Replicated)
	float PublishedEnemySpeed = 0.0f;

	UPROPERTY(Replicated)
	ESREnemyArchetype PublishedEnemyArchetype = ESREnemyArchetype::AlienTrooper;

	UPROPERTY(Replicated)
	FString PublishedEnemyWeaponMountBone;

	UPROPERTY(Replicated)
	bool bPublishedEnemyWeaponHeldInHand = false;

	UPROPERTY(Replicated)
	bool bPublishedEnemyWeaponRealMesh = false;

	UPROPERTY(Replicated)
	bool bDamagePublished = false;

	UPROPERTY(Replicated)
	float PublishedEnemyHealth = 0.0f;

	UPROPERTY(Replicated)
	bool bDeathPublished = false;

	bool bClientDamageObserved = false;
	TArray<FString> Results;
	float TotalTime = 0.0f;
	float StateTime = 0.0f;
	int32 State = 0;
	int32 Checks = 0;
	int32 Failures = 0;
	bool bReportWritten = false;
	bool bEnemyHasBrain = false;
	bool bSawLocomotion = false;
	bool bLoggedPlayers = false;
	bool bSpawnKeyPressed = false;
	bool bSpawnKeyDown = false;
	float SpawnKeyReleaseTime = 0.0f;
	FString LocomotionClip;
	FString LocomotionState;
	FString LastClip;
	FVector StartLocation = FVector::ZeroVector;
	float MaxSpeed = 0.0f;
	float MaxMoved = 0.0f;
};

/**
 * Client half of the moving-enemy check. It finds the replicated real enemy and compares its
 * replicated movement and animation with the host-published state while the enemy moves.
 * Writes Saved/NetEnemyMoveClientReport.txt and exits the client process.
 */
UCLASS()
class AETHERWAKEEMPIRES_API ASRNetEnemyMoveObserver : public AActor
{
	GENERATED_BODY()

public:
	ASRNetEnemyMoveObserver();

	virtual void Tick(float DeltaSeconds) override;

protected:
	void Check(bool bCondition, const FString& Step, const FString& Detail);
	void LogStep(const FString& Step, const FString& Detail);
	void Finish();

	UPROPERTY()
	TObjectPtr<ASRNetEnemyMoveTest> HostTest;

	UPROPERTY()
	TObjectPtr<ASREnemyCharacter> Enemy;

	TArray<FString> Results;
	float TotalTime = 0.0f;
	float ReadyWaitTime = 0.0f;
	float ReadySendRetryTime = 0.0f;
	float EnemySeenTime = 0.0f;
	float MovingStartTime = 0.0f;
	int32 Checks = 0;
	int32 Failures = 0;
	bool bSentReady = false;
	bool bFinished = false;
	bool bEnemySeen = false;
	bool bHaveInitialLocation = false;
	bool bHaveAnimPosition = false;
	bool bAnimPositionAdvanced = false;
	bool bMovingWindowStarted = false;
	bool bMoveChecksRecorded = false;
	bool bDeathCheckRecorded = false;
	bool bSawHealthDrop = false;
	bool bSawDamageFlash = false;
	bool bSawAliveVisibleAfterDamage = false;
	bool bSentDamageObserved = false;
	float ClientHealthAfterDamage = -1.0f;
	float HostHealthAfterDamage = -1.0f;
	float DeathWaitTime = 0.0f;
	FVector InitialLocation = FVector::ZeroVector;
	float LastAnimPosition = 0.0f;
	float MaxHostSpeed = 0.0f;
	float MaxClientSpeed = 0.0f;
	float MaxClientMoved = 0.0f;
	int32 MovingSamples = 0;
	int32 AnimationPlayingSamples = 0;
	int32 ClipMatches = 0;
	int32 ClipMismatches = 0;
	int32 StateMatches = 0;
	int32 StateMismatches = 0;
	int32 LocomotionClipMatches = 0;
	int32 CurrentClipMismatchRun = 0;
	int32 MaxClipMismatchRun = 0;
	int32 CurrentStateMismatchRun = 0;
	int32 MaxStateMismatchRun = 0;
	float MaxSyncError = 0.0f;
	double SumSyncError = 0.0;
	int32 WeaponHoldSamples = 0;
	bool bEveryHoldSampleAttached = true;
	bool bEveryHoldSampleHandMount = true;
	bool bEveryHoldSampleRealVisible = true;
	bool bEveryHoldSampleHostMatch = true;
	float MinHandGap = 1000.0f;
	float MaxRightHandToWeaponCm = 0.0f;
	float MaxLeftHandToWeaponCm = 0.0f;
	float MaxSupportBoreCm = 0.0f;
	float MinSupportAlong = 1000.0f;
	float MaxSupportAlong = -1000.0f;
	FString LastHoldDetail;
	FString LastClipMismatch;
};
