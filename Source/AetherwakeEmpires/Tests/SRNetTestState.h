#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "SRNetTestState.generated.h"

class ASRShootTarget;

/** Named state shared by the incident projectile test processes. */
UENUM()
enum class ESRNetProjectileTestState : uint8
{
	Idle,
	/** The fresh 100-health board is ready for the client's rifle. */
	RifleBoardReady
};

inline const TCHAR* SRNetProjectileTestStateName(ESRNetProjectileTestState State)
{
	switch (State)
	{
	case ESRNetProjectileTestState::RifleBoardReady: return TEXT("RifleBoardReady");
	default: return TEXT("Idle");
	}
}

/**
 * Replicated state for the two-player network tests. It is spawned only while a test session
 * runs, so game classes carry no replicated test fields and normal play never spawns it.
 */
UCLASS()
class AETHERWAKEEMPIRES_API ASRNetTestState : public AActor
{
	GENERATED_BODY()

public:
	ASRNetTestState();

	virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;

	static ASRNetTestState* Find(const UWorld* World);
	static ASRNetTestState* GetOrSpawn(UWorld* World);

	void SetTestTarget(ASRShootTarget* NewTarget);

	// ------------------------------------------------------- target test state
	void SetTestState(ESRNetProjectileTestState NewState);
	void SetHostShotHitCount(int32 NewCount);
	void RecordTargetHit(float NewHealth);
	/** Publish a target health reset through the same ordered hit path. */
	void RecordTargetReset(float NewHealth);
#if WITH_EDITORONLY_DATA
	int32 GetHostShotHitCount() const { return HostShotHitCount; }
	int32 GetTotalHitCount() const { return TotalHitCount; }
#else
	int32 GetHostShotHitCount() const { return 0; }
	int32 GetTotalHitCount() const { return 0; }
#endif

	void SetClientBurstFinalAmmo(int32 NewAmmo);
	void SetClientRifleFinalAmmo(int32 NewAmmo);


	// ------------------------------------------------------- cover test poses
	void SetServerSlideStart(const FVector& Position, float DelayMs, uint8 StartPath, float ReportedGapCm);
	void SetServerSlideEnd(const FVector& Position);
	void SetServerSlideObservedEnd(const FVector& Position);
	void SetServerSlideEndDiagnostics(bool bBlockedByWall, float ShortCm, bool bReachedTarget);
	void SetServerSlideTarget(const FVector& Position);
	void SetServerSlideMid(const FVector& Position);
	void SetServerSlideTime(float Duration);
	void SetServerVaultLanding(const FVector& Position);
	void SetServerDashLanding(const FVector& Position);
	void SetDashWatching(bool bNew);

#if WITH_EDITORONLY_DATA
	ESRNetProjectileTestState GetTestState() const { return TestState; }
	int32 GetClientBurstFinalAmmo() const { return ClientBurstFinalAmmo; }
	int32 GetClientRifleFinalAmmo() const { return ClientRifleFinalAmmo; }

	bool HasServerSlidePose() const { return bSlidePoseSent; }
	bool HasServerSlideObservedPose() const { return bSlideObservedPoseSent; }
	bool HasServerSlideStart() const { return bSlideStartPoseSent; }
	bool HasServerSlideTarget() const { return bSlideTargetSent; }
	bool HasServerSlideMid() const { return bSlideMidPoseSent; }
	bool HasServerSlideStarted() const { return bServerSlideStarted; }
	uint8 GetServerSlideStartPath() const { return ServerSlideStartPath; }
	float GetServerSlideStartReportGapCm() const { return ServerSlideStartReportGapCm; }
	bool IsServerSlideEndBlocked() const { return bServerSlideEndBlocked; }
	float GetServerSlideEndShortCm() const { return ServerSlideEndShortCm; }
	bool DidServerSlideReachTarget() const { return bServerSlideEndReachedTarget; }
	bool HasServerVaultPose() const { return bVaultPoseSent; }
	bool HasServerDashPose() const { return bDashPoseSent; }
	bool IsDashWatching() const { return bDashWatching; }
	FVector GetServerSlideStart() const { return ServerSlideStart; }
	float GetSlideStartDelayMs() const { return SlideStartDelayMs; }
	FVector GetServerSlideMid() const { return ServerSlideMidPose; }
	float GetServerSlideTime() const { return ServerSlideTime; }
	FVector GetServerSlideEnd() const { return ServerSlideEnd; }
	FVector GetServerSlideObservedEnd() const { return ServerSlideObservedEnd; }
	FVector GetServerSlideTarget() const { return ServerSlideTarget; }
	FVector GetServerVaultLanding() const { return ServerVaultLanding; }
	FVector GetServerDashLanding() const { return ServerDashLanding; }
#else
	ESRNetProjectileTestState GetTestState() const { return ESRNetProjectileTestState::Idle; }
	int32 GetClientBurstFinalAmmo() const { return -1; }
	int32 GetClientRifleFinalAmmo() const { return -1; }
	bool HasServerSlidePose() const { return false; }
	bool HasServerSlideObservedPose() const { return false; }
	bool HasServerSlideStart() const { return false; }
	bool HasServerSlideTarget() const { return false; }
	bool HasServerSlideMid() const { return false; }
	bool HasServerSlideStarted() const { return false; }
	uint8 GetServerSlideStartPath() const { return 0; }
	float GetServerSlideStartReportGapCm() const { return -1.0f; }
	bool IsServerSlideEndBlocked() const { return false; }
	float GetServerSlideEndShortCm() const { return -1.0f; }
	bool DidServerSlideReachTarget() const { return false; }
	bool HasServerVaultPose() const { return false; }
	bool HasServerDashPose() const { return false; }
	bool IsDashWatching() const { return false; }
	FVector GetServerSlideStart() const { return FVector::ZeroVector; }
	float GetSlideStartDelayMs() const { return -1.0f; }
	FVector GetServerSlideMid() const { return FVector::ZeroVector; }
	float GetServerSlideTime() const { return -1.0f; }
	FVector GetServerSlideEnd() const { return FVector::ZeroVector; }
	FVector GetServerSlideObservedEnd() const { return FVector::ZeroVector; }
	FVector GetServerSlideTarget() const { return FVector::ZeroVector; }
	FVector GetServerVaultLanding() const { return FVector::ZeroVector; }
	FVector GetServerDashLanding() const { return FVector::ZeroVector; }
#endif

protected:
#if WITH_EDITORONLY_DATA
	UFUNCTION(NetMulticast, Reliable)
	void MulticastTestState(ESRNetProjectileTestState NewState);

	UFUNCTION(NetMulticast, Reliable)
	void MulticastClientBurstFinalAmmo(int32 NewAmmo);

	UFUNCTION(NetMulticast, Reliable)
	void MulticastClientRifleFinalAmmo(int32 NewAmmo);

	UFUNCTION(NetMulticast, Reliable)
	void MulticastHostShotHitCount(int32 NewCount);

	// Reliable hit events for the editor network tests: a lost health update must not hide a hit.
	// Each hit carries the total count and a monotonic sequence for ordering.
	UFUNCTION(NetMulticast, Reliable)
	void MulticastTargetHitCount(int32 NewCount, float NewHealth, int32 StateSequence);

	UPROPERTY(Replicated)
	TObjectPtr<ASRShootTarget> TestTarget;

	ESRNetProjectileTestState TestState = ESRNetProjectileTestState::Idle;
	// Delivered by reliable multicast in SetHostShotHitCount, not a property update.
	int32 HostShotHitCount = 0;
	int32 TotalHitCount = 0;
	int32 HitStateSequence = 0;
	int32 LastHitStateSequence = 0;
	// Delivered by reliable multicast in SetClientBurstFinalAmmo, not a second property update.
	int32 ClientBurstFinalAmmo = -1;
	// Delivered by reliable multicast in SetClientRifleFinalAmmo.
	int32 ClientRifleFinalAmmo = -1;

	UPROPERTY(Replicated)
	FVector ServerSlideEnd = FVector::ZeroVector;
	UPROPERTY(Replicated)
	FVector ServerSlideObservedEnd = FVector::ZeroVector;
	UPROPERTY(Replicated)
	bool bSlideObservedPoseSent = false;
	UPROPERTY(Replicated)
	FVector ServerSlideTarget = FVector::ZeroVector;
	UPROPERTY(Replicated)
	bool bSlideTargetSent = false;
	UPROPERTY(Replicated)
	FVector ServerSlideMidPose = FVector::ZeroVector;
	UPROPERTY(Replicated)
	float ServerSlideTime = -1.0f;
	UPROPERTY(Replicated)
	FVector ServerSlideStart = FVector::ZeroVector;
	UPROPERTY(Replicated)
	float SlideStartDelayMs = -1.0f;
	UPROPERTY(Replicated)
	uint8 ServerSlideStartPath = 0;
	UPROPERTY(Replicated)
	float ServerSlideStartReportGapCm = -1.0f;
	UPROPERTY(Replicated)
	bool bServerSlideEndBlocked = false;
	UPROPERTY(Replicated)
	float ServerSlideEndShortCm = -1.0f;
	UPROPERTY(Replicated)
	bool bServerSlideEndReachedTarget = false;
	UPROPERTY(Replicated)
	bool bSlidePoseSent = false;
	UPROPERTY(Replicated)
	bool bSlideStartPoseSent = false;
	UPROPERTY(Replicated)
	bool bSlideMidPoseSent = false;
	UPROPERTY(Replicated)
	bool bServerSlideStarted = false;
	UPROPERTY(Replicated)
	bool bDashWatching = false;
	UPROPERTY(Replicated)
	FVector ServerVaultLanding = FVector::ZeroVector;
	UPROPERTY(Replicated)
	FVector ServerDashLanding = FVector::ZeroVector;
	UPROPERTY(Replicated)
	bool bVaultPoseSent = false;
	UPROPERTY(Replicated)
	bool bDashPoseSent = false;
#endif

};
