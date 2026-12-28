#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "SRMarineTestComponent.generated.h"

class ASRMarineCharacter;
class ASRWeaponBase;

/** How the server copy chose its slide start point. */
enum class ESRSlideStartPath : uint8
{
	IgnoredReported,
	ReportedAtOwnStart,
	SweptToReported,
	SweepBlockedFallback
};

inline const TCHAR* SRSlideStartPathName(ESRSlideStartPath Path)
{
	switch (Path)
	{
	case ESRSlideStartPath::ReportedAtOwnStart: return TEXT("reported start already at own position");
	case ESRSlideStartPath::SweptToReported: return TEXT("swept to reported start");
	case ESRSlideStartPath::SweepBlockedFallback: return TEXT("reported start sweep blocked, kept own start");
	default: return TEXT("ignored reported start, kept own start");
	}
}

/**
 * Test-only state for the two-player checks.
 *
 * It lives on the test Marine pawn. Shipped gameplay classes create no test
 * component and hold no test-only API.
 */
UCLASS()
class AETHERWAKEEMPIRES_API USRMarineTestComponent : public UActorComponent
{
	GENERATED_BODY()

public:
	USRMarineTestComponent();

	virtual void BeginPlay() override;
	virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;
	virtual void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction) override;

	// ------------------------------------------------------------ slide poses
	void ClearLocalSlideEnd();
	/** Test-only replicated capture of the slide start and end poses. */
	void CaptureTestSlideStart(const FVector& Position);
	void CaptureTestSlideEnd(const FVector& Position);
	void RecordLocalSlideStart();
	void RecordServerSlideStartTime();
	void RecordTestLocalVaultStart();
	void RecordTestLocalDashStart();
	float GetTestStartLatencyTime() const { return TestStartLatencyTime; }
	float GetTestLocalSlideStartLatencyTime() const { return LocalSlideStartLatencyTime; }
	float GetTestLocalVaultStartLatencyTime() const { return LocalVaultStartLatencyTime; }
	float GetTestLocalDashStartLatencyTime() const { return LocalDashStartLatencyTime; }
	float GetTestLocalSlideTime() const;
	bool HasTestCapturedSlideStart() const { return bTestCapturedSlideStartSet; }
	bool HasTestCapturedSlideEnd() const { return bTestCapturedSlideEndSet; }
	FVector GetTestCapturedSlideStart() const { return TestCapturedSlideStart; }
	FVector GetTestCapturedSlideEnd() const { return TestCapturedSlideEnd; }
	void ClearClientSlideCorrections();
	void RecordClientSlideCorrection(float PullbackCm);
	int32 GetClientSlideCorrectionsApplied() const { return ClientSlideCorrectionsApplied; }
	float GetClientSlideMaxPullback() const { return ClientSlideMaxPullback; }
	void RecordClientNetworkCorrection(float TimeStamp, FVector NewLocation, bool bIgnoreHeld, bool bCoverExitHoldActive);
	int32 GetTestClientNetworkCorrectionsSeen() const { return ClientNetworkSlideCorrections; }
	bool HasTestClientNetworkStaleCorrection() const { return bTestClientNetworkCorrectionStaleSeen; }
	bool WasTestClientNetworkCorrectionIgnoreHeld() const { return bTestClientNetworkCorrectionIgnoreHeld; }
	bool WasTestClientNetworkCorrectionHoldActive() const { return bTestClientNetworkCorrectionHoldActive; }
	float GetTestClientNetworkCorrectionSlideTime() const { return TestClientNetworkCorrectionSlideTime; }
	float GetTestClientNetworkCorrectionRequestedPullbackCm() const { return TestClientNetworkCorrectionRequestedPullbackCm; }
	void RecordSlideEnd(const FVector& ObservedPosition);
	void SetTestServerSlideStart(const FVector& Position, float DelayMs, uint8 StartPath, float ReportedGapCm);
	void RecordServerSlideStart(const FVector& Position, int32 RequestSeq, uint8 StartPath, float ReportedGapCm);
	/** Test-only: capture the owner's slide request send time and send it to the server. */
	void ReportSlideStartRequestSent(int32 RequestSeq);
	void RecordServerSlideEnd(bool bBlockedByWall, float ShortCm, bool bReachedTarget);
	void SetTestServerSlideTarget(const FVector& Position);
	void SetTestServerSlideMid(const FVector& Position);
	void SetTestServerVaultLanding(const FVector& Position);
	void SetTestServerDashLanding(const FVector& Position);
	void SetTestDashWatching(bool bNew);
	void RecordServerFiring(bool bNewFiring);
	void ResetTestFiringState();
	void ResetTestClientRifleAmmo();
	void ResetTestDashPlacement();
	/** True only in a network test session when the reported slide start is valid. */
	bool UseReportedSlideStart(const FVector& StartLocation, const FVector& ServerStart) const;
	/** Test only: hold the next remote client's cover enter result until released. */
	bool HoldEnterCoverResultForStaleTest(const FVector& Approach);
	/** Test only: ask the server to finish the held cover enter. */
	void ReleaseHeldEnterCoverResult();
	/** Test only: schedule a late false server sprint value during the slide start. */
	void ScheduleDelayedSprintRaceUpdate();
	/** Test only: true when the server sent the delayed sprint update to this client. */
	bool HasTestDelayedSprintRaceSeen() const { return bTestDelayedSprintRaceSeen; }

	bool HasTestServerSlidePose() const;
	bool HasTestServerSlideObservedPose() const;
	bool HasTestLocalSlideEnd() const { return bTestLocalSlideEndSet; }
	bool HasTestLocalSlideObservedEnd() const { return bTestLocalSlideObservedEndSet; }
	bool HasTestServerSlideMidPose() const;
	bool HasTestServerSlideStart() const;
	bool HasTestServerSlideTarget() const;
	bool HasTestServerSlideStarted() const;
	bool IsTestDashWatching() const;
	FVector GetTestServerSlideStart() const;
	uint8 GetTestServerSlideStartPath() const;
	float GetTestServerSlideStartReportGapCm() const;
	/** Focused sweep-block regression data, recorded on the server copy at its slide start. */
	void SetTestServerSlideSweepGuard(const FVector& OwnStart, const FVector& BlockerCentre, bool bBlockerSpawned, bool bOwnStartClear);
	bool HasTestServerSlideSweepGuard() const { return bTestServerSlideSweepGuardSet; }
	FVector GetTestServerSlideOwnStart() const { return TestServerSlideOwnStart; }
	FVector GetTestServerSlideBlockerCentre() const { return TestServerSlideBlockerCentre; }
	bool DidTestServerSlideSpawnBlocker() const { return bTestServerSlideBlockerSpawned; }
	bool IsTestServerSlideOwnStartClear() const { return bTestServerSlideOwnStartClear; }
	bool IsTestServerSlideEndBlocked() const;
	float GetTestServerSlideEndShortCm() const;
	bool DidTestServerSlideReachTarget() const;
	float GetTestSlideStartDelayMs() const;
	FVector GetTestLocalSlideEnd() const { return TestLocalSlideEnd; }
	FVector GetTestLocalSlideObservedEnd() const { return TestLocalSlideObservedEnd; }
	FVector GetTestServerSlideMidPose() const;
	float GetTestServerSlideTime() const;
	bool HasTestServerVaultPose() const;
	bool HasTestServerDashPose() const;
	FVector GetTestServerSlideEnd() const;
	FVector GetTestServerSlideObservedEnd() const;
	FVector GetTestServerSlideTarget() const;
	FVector GetTestServerVaultLanding() const;
	FVector GetTestServerDashLanding() const;
	float GetTestLocalDashPlacementTime() const { return TestLocalDashPlacementTime; }
	int32 GetTestDashLastPlacementAttempt() const { return TestDashLastPlacementAttempt; }
	bool WasTestClientDashPlacementAcked() const { return bTestClientDashPlacementAcked; }
	bool WasTestClientDashSpotReady() const { return bTestClientDashSpotReady; }
	bool DidTestClientMissFirstPlacement() const { return bTestClientMissedFirstPlacement; }
	FVector GetTestClientDashStop() const { return TestClientDashStop; }
	bool HasTestClientPressAimForShot(int32 ShotIndex) const { return TestClientPressAims.Contains(ShotIndex); }
	float GetTestClientPressAimPitchForShot(int32 ShotIndex) const
	{
		const FVector2D* Aim = TestClientPressAims.Find(ShotIndex);
		return Aim ? static_cast<float>(Aim->X) : 0.0f;
	}
	float GetTestClientPressAimYawForShot(int32 ShotIndex) const
	{
		const FVector2D* Aim = TestClientPressAims.Find(ShotIndex);
		return Aim ? static_cast<float>(Aim->Y) : 0.0f;
	}
	int32 GetTestClientRifleAmmoBefore() const { return TestClientRifleAmmoBefore; }
	int32 GetTestClientRifleAmmoAfter() const { return TestClientRifleAmmoAfter; }
	bool HasTestClientRifleAmmoReported() const { return TestClientRifleAmmoAfter >= 0; }
	int32 GetTestClientAmmoBefore() const { return TestClientAmmoBefore; }
	int32 GetTestClientAmmoAfter() const { return TestClientAmmoAfter; }
	bool HasTestFiringStopped() const { return bTestFiringStopped; }
	int32 GetTestFireStartCount() const { return TestFireStartCount; }
	bool HasTestClientKillSeen() const { return bTestClientKillSeenReported; }
	float GetTestClientKillSeenHealth() const { return TestClientKillSeenHealth; }
	bool HasTestClientFirstRespawnSeen() const { return bTestClientFirstRespawnSeenReported; }
	bool HasTestClientMissChecksDone() const { return bTestClientMissChecksDone; }
	bool HasTestClientRifleDone() const { return bTestClientRifleDone; }
	bool HasTestClientRifleRepressed() const { return bTestClientRifleRepressed; }
	bool HasTestSingleShotAmmoSeen() const { return bTestSingleShotAmmoSeen; }

	// ---------------------------------------------------- placement/report RPCs
	UFUNCTION(Client, Reliable)
	void Client_TestDashPlacement(FVector Location, float YawDegrees, int32 Attempt);

	UFUNCTION(Server, Reliable)
	void Server_TestDashPlacementAck(int32 Attempt, FVector LandedLocation);

	UFUNCTION(Server, Reliable)
	void Server_TestDashReady(int32 Attempt);

	UFUNCTION(Server, Reliable)
	void Server_TestDashStop(FVector StopPoint);

	UFUNCTION(Server, Reliable)
	void Server_TestClientPressAim(int32 ShotIndex, float Pitch, float Yaw);

	UFUNCTION(Server, Reliable)
	void Server_TestClientRifleAmmo(int32 Before, int32 After);

	UFUNCTION(Server, Reliable)
	void Server_TestClientAmmo(int32 Before, int32 After);

	UFUNCTION(Client, Reliable)
	void Client_TestSingleShotAmmoSeen();

	UFUNCTION(Server, Reliable)
	void Server_TestClientKillSeen(float InHealthAtDeath);

	UFUNCTION(Server, Reliable)
	void Server_TestClientFirstRespawnSeen();

	UFUNCTION(Server, Reliable)
	void Server_TestClientMissChecksDone();

	UFUNCTION(Server, Reliable)
	void Server_TestClientRifleDone();

	UFUNCTION(Server, Reliable)
	void Server_TestClientRifleRepressed();

	UFUNCTION(Server, Reliable)
	void Server_TestSlideStartRequestSent(int32 RequestSeq, int64 SentUtcTicks);

	UFUNCTION(Server, Reliable)
	void Server_TestReleaseHeldEnterCover();

	UFUNCTION(Server, Reliable)
	void Server_TestScheduleDelayedSprintRace(float DelaySeconds);

	UFUNCTION(Client, Reliable)
	void Client_TestDelayedSprintRaceSeen();

private:
	UPROPERTY(Replicated)
	FVector TestCapturedSlideStart = FVector::ZeroVector;
	UPROPERTY(Replicated)
	bool bTestCapturedSlideStartSet = false;
	UPROPERTY(Replicated)
	FVector TestCapturedSlideEnd = FVector::ZeroVector;
	UPROPERTY(Replicated)
	bool bTestCapturedSlideEndSet = false;
	FVector TestLocalSlideEnd = FVector::ZeroVector;
	bool bTestLocalSlideEndSet = false;
	FVector TestLocalSlideObservedEnd = FVector::ZeroVector;
	bool bTestLocalSlideObservedEndSet = false;
	int32 ClientSlideCorrectionsApplied = 0;
	float ClientSlideMaxPullback = 0.0f;
	int32 ClientNetworkSlideCorrections = 0;
	bool bTestClientNetworkCorrectionStaleSeen = false;
	bool bTestClientNetworkCorrectionIgnoreHeld = false;
	bool bTestClientNetworkCorrectionHoldActive = false;
	float TestClientNetworkCorrectionSlideTime = -1.0f;
	float TestClientNetworkCorrectionRequestedPullbackCm = 0.0f;
	int32 TestDashLastPlacementAttempt = 0;
	bool bTestClientDashPlacementAcked = false;
	bool bTestClientDashSpotReady = false;
	bool bTestClientMissedFirstPlacement = false;
	float TestLocalDashPlacementTime = -1.0f;
	FVector TestClientDashStop = FVector::ZeroVector;
	int32 TestClientAmmoBefore = -1;
	int32 TestClientAmmoAfter = -1;
	int32 TestClientRifleAmmoBefore = -1;
	int32 TestClientRifleAmmoAfter = -1;
	bool bTestFiringStopped = false;
	bool bTestWasFiring = false;
	ASRWeaponBase* TestLastObservedWeapon = nullptr;
	int32 TestLastObservedAmmo = -1;
	int32 TestFireStartCount = 0;
	TMap<int32, FVector2D> TestClientPressAims;
	bool bTestClientKillSeenReported = false;
	float TestClientKillSeenHealth = -1.0f;
	bool bTestClientFirstRespawnSeenReported = false;
	bool bTestClientMissChecksDone = false;
	bool bTestClientRifleDone = false;
	bool bTestClientRifleRepressed = false;
	bool bTestSingleShotAmmoSeen = false;
	bool bDashTestActive = false;
	bool bTestEnterCoverHoldUsed = false;
	bool bTestHeldEnterCoverResult = false;
	FVector HeldEnterCoverApproach = FVector::ZeroVector;
	bool bTestDelayedSprintRacePending = false;
	float TestDelayedSprintRaceTime = 0.0f;
	bool bTestDelayedSprintRaceSeen = false;
	TMap<int32, int64> SlideStartSentUtcTicksBySeq;
	/** Capped test-start latency clock, advanced every frame, and local entry times. */
	float TestStartLatencyTime = 0.0f;
	float LocalSlideStartLatencyTime = -1.0f;
	float LocalVaultStartLatencyTime = -1.0f;
	float LocalDashStartLatencyTime = -1.0f;
	/** Exact slide start and end world timestamps, one pair per copy. */
	double ServerSlideStartTimestamp = -1.0;
	double ServerSlideEndTimestamp = -1.0;
	double LocalSlideStartTimestamp = -1.0;
	double LocalSlideEndTimestamp = -1.0;
	FVector TestServerSlideOwnStart = FVector::ZeroVector;
	FVector TestServerSlideBlockerCentre = FVector::ZeroVector;
	bool bTestServerSlideSweepGuardSet = false;
	bool bTestServerSlideBlockerSpawned = false;
	bool bTestServerSlideOwnStartClear = false;

	ASRMarineCharacter* GetMarine() const;
};
