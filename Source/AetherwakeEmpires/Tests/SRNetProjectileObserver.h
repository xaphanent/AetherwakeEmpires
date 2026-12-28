#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "Tests/SRNetTestState.h"
#include "SRNetProjectileObserver.generated.h"

class ASRMarineCharacter;
class ASRShootTarget;
class ASRWeaponBase;

/**
 * Client half of the two-player projectile check.
 *
 * The host (which runs -SRNetProjectileTest) puts this pawn in front of a board. This actor
 * aims at the board and fires the projectile weapon with real key input, then checks that
 * its own ammo drops and that it sees a bolt. Writes Saved/NetProjectileObserveReport.txt.
 */
UCLASS()
class AETHERWAKEEMPIRES_API ASRNetProjectileObserver : public AActor
{
	GENERATED_BODY()

public:
	ASRNetProjectileObserver();

	virtual void Tick(float DeltaSeconds) override;

protected:
	void Check(bool bCondition, const FString& Step, const FString& Detail);
	void Finish();
	FTimerHandle FinishTimer;
	/** Pick the local player's controller and pawn by role, not by player index. */
	class APlayerController* FindLocalController() const;
	ASRMarineCharacter* FindLocalMarine() const;

	UPROPERTY()
	TObjectPtr<ASRMarineCharacter> Marine;

	TWeakObjectPtr<ASRWeaponBase> Weapon;
	TWeakObjectPtr<ASRShootTarget> Target;

	TArray<FString> Results;
	float TotalTime = 0.0f;
	float ArrivedTime = -1.0f;
	float FireTime = -1.0f;
	float LastFirePressTime = -1.0f;
	/** Client fire action count before the first press, to tell whether that press started it. */
	int32 ClientFireSeqBeforePress = 0;
	/** True after a retry released the button and before it presses again. */
	bool bFireRetryReleaseSent = false;
	bool bFireRetryLogged = false;
	/** Input setup and first press diagnostics, logged once per state change. */
	bool bLoggedInputContextWait = false;
	bool bLoggedInputContextReady = false;
	bool bLoggedFireSeqStarted = false;
	int32 ClientFirePressAttempts = 0;
	int32 AmmoBefore = 0;
	int32 AmmoAfter = 0;
	float TargetHealthBefore = -1.0f;
	float LowestTargetHealthSeen = -1.0f;
	bool bSawImpact = false;
	/** Set when an owned ASRImpactEffect actor was present on a client tick. */
	bool bSawImpactActor = false;
	/** Set when the client multicast spawned the effect, even if its actor ended before a scan. */
	bool bSawImpactEffectSpawned = false;
	/** Weapon LastHitTime, replicated impact count and local spawn count at the first press. */
	float WeaponLastHitTimeBefore = -1000.0f;
	int32 WeaponImpactCountBefore = 0;
	int32 WeaponImpactSpawnCountBefore = 0;
	/** Impact watch diagnostics: identify the client weapon and record each state change. */
	bool bLoggedImpactWatchStart = false;
	bool bLoggedWeaponMismatch = false;
	bool bLoggedMissImpactWaitStart = false;
	bool bLoggedMissImpactWaitEnd = false;
	int32 LastLoggedImpactCount = -1;
	int32 LastLoggedImpactSpawnCount = -1;
	float LastLoggedImpactHitTime = -10000.0f;
	bool bHealthSampled = false;
	/** The client's own bolts killed the board, and it fell flat on this copy. */
	bool bTargetDied = false;
	bool bSawFall = false;
	float HealthAtDeath = -1.0f;
	float LowestPitchSeen = 0.0f;
	/** The white hit flash from the reliable multicast. */
	int32 FlashCount = 0;
	bool bWasFlashing = false;
	float FlashStartTime = 0.0f;
	float LongestFlash = 0.0f;
	/** Down events seen here: the first is the client's kill, the second the server's. */
	int32 TargetDowns = 0;
	/** Start time for the bounded wait for host shot updates before the main checks. */
	float HostUpdateWaitStart = -1.0f;
	/** Largest host shot rock angle seen after the respawn. */
	float HostShotRockPitch = 0.0f;
	bool bWasDown = false;
	bool bSawServerKill = false;
	bool bSawStandUp = false;
	float ServerKillFallPitch = 0.0f;
	float RespawnRisePitch = -90.0f;

	/** Time on this client when the respawn first showed alive, and the rise seen after it. */
	double ServerRiseStartTime = -1.0;
	float RiseSeenSeconds = 0.0f;
	int32 Checks = 0;
	int32 Failures = 0;
	bool bFired = false;
	bool bReleased = false;
	bool bAmmoDropped = false;
	/** Time the client released the burst, so the ammo replication wait is bounded. */
	float BurstReleaseTime = -1.0f;
	/** Set when the client never saw the server's final ammo count before the wait ended. */
	bool bAmmoReplicationTimedOut = false;
	/** The client's reported ammo readings were sent to the host for its bolt summary. */
	bool bAmmoReported = false;
	/** The client's death health was sent to the host for the kill-check line. */
	bool bKillReported = false;
	/** The client reported that the board came back up after its own kill. */
	bool bOwnRespawnReported = false;

	/** Missing-shot variant: two single-round presses, the second aimed off the board. */
	bool bMissOne = false;
	/** Negative variant: both presses aimed off the board, so nothing hits it. */
	bool bMissAll = false;
	/** Set by -ExactAim / -NoSpread: turn spread off and run the exact-aim checks. */
	bool bExactAim = false;
	/** Set by -RapidRePress: short rifle burst, rapid release, quick re-press and second burst. */
	bool bRapidRePress = false;
	/** Negative self-test: aim the rifle off the board to exercise the miss failure detail. */
	bool bForceRifleMiss = false;
	bool bRifleRepressed = false;
	bool bMissChecked = false;
	int32 MissStage = 0;
	float MissTime = 0.0f;
	/** Time of the first miss-mode press, to bound retries when it does not start the fire action. */
	float MissFirstPressTime = -1.0f;
	/** Single-shot variant: one round, fired after the server confirms the aim it holds. */
	bool bSingleShot = false;
	bool bSingleShotChecked = false;
	int32 SingleStage = 0;
	float SingleTime = 0.0f;
	int32 SingleAmmoBefore = -1;
	int32 SingleAmmoAfter = -1;
	float SingleHealthBefore = -1.0f;
	float SingleHealthAfter = -1.0f;
	/** Switch-to-weapon regression: the old weapon is gone when the bolt lands. */
	bool bSwitchAfterShot = false;
	bool bSwitchAfterShotChecked = false;
	TWeakObjectPtr<ASRWeaponBase> SingleFiredWeapon;
	bool bSingleSwitchSeen = false;
	bool bSingleImpactAfterSwitch = false;
	float SinglePressTime = -1.0f;
	float SingleSwitchTime = -1.0f;
	float SingleImpactTime = -1.0f;
	int32 SingleFallbackSpawnBefore = 0;
	int32 SingleWeaponSpawnBefore = 0;
	void TickSingleShot();
	bool bSawOwnBurstBolt = false;
	/** Total reliable hit count at the press, subtracted to count this burst's hits. */
	int32 OwnBurstHitBaseline = 0;
	/** Board hits from this copy's own burst, frozen from the first down until respawn. */
	int32 OwnBurstBoardHits = 0;
	bool bFinished = false;

	/** After the main checks: press Q, then fire the rifle over the connection. */
	bool bLagApplied = false;
	int32 AppliedLagMs = 0;
	bool bMainChecksDone = false;
	int32 SwitchStage = 0;
	float SwitchTime = 0.0f;
	bool bSwitchEquipped = false;
	/** Set when this copy sees the host's RifleBoardReady handshake state. */
	bool bSawRifleBoardReady = false;
	/** Rifle stage regression probe: this copy is made dead at 100 health after the handshake. */
	bool bClientDeadProbeStarted = false;
	bool bClientDeadProbeDone = false;
	bool bClientDeadProbeHandshakeSeen = false;
	bool bClientDeadProbeBroken = false;
	bool bClientStartedWhileDead100 = false;
	bool bClientPressedOnlyWhenAlive100 = false;
	float bClientDeadProbeStart = 0.0f;
	float bClientDeadProbeHealth = -1.0f;
	float bClientDeadProbeHeldSeconds = 0.0f;
	/** Client-recorded board health before the first rifle shot. */
	float RifleBaselineHealth = -1.0f;
	/** Rifle stage start time and last board health logged on this client. */
	float RifleStageStartTime = 0.0f;
	float LastLoggedRifleHealth = -1.0f;
	ESRNetProjectileTestState LastLoggedTestState = ESRNetProjectileTestState::Idle;
	bool bLoggedTestState = false;
	int32 RifleAmmoBefore = 0;
	int32 RifleAmmoAfter = 0;
	int32 RifleAttempts = 0;
	bool bRifleBurstPressed = false;
	float RiflePressAimPitch = 0.0f;
	float RiflePressAimYaw = 0.0f;
	float RiflePressTime = -1.0f;
	float RifleReleaseTime = -1.0f;
	float RifleHealthWaitLogged = -1.0f;
	bool bLoggedRifleHitDelay = false;
	int32 RifleSettleAmmo = -1;
	float RifleSettleHealth = -1.0f;
	float RifleSettleStart = -1.0f;
	bool bRifleDoneReported = false;

};
