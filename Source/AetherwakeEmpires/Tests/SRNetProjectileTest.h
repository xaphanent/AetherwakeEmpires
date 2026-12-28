#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "SRNetProjectileTest.generated.h"

class ASRImpactEffect;
class ASRMarineCharacter;
class ASRProjectile;
class ASRShootTarget;
class ASRWeaponBase;

/**
 * Host half of the two-player projectile check.
 *
 * Start a listen server with -SRNetProjectileTest and join it with -SRNetProjectileObserver.
 * Both must equip the projectile weapon (-SRProjectileWeapon). The host puts the client in
 * front of a board and checks that the client's bolt, its impact and the damage reach it, and
 * that the client's bolts drop the board.
 *
 * Writes Saved/NetProjectileTestReport.txt and quits the game.
 */
UCLASS()
class AETHERWAKEEMPIRES_API ASRNetProjectileTest : public AActor
{
	GENERATED_BODY()

public:
	ASRNetProjectileTest();

	virtual void BeginPlay() override;
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;
	virtual void Tick(float DeltaSeconds) override;

	/** Records a client bolt the moment it spawns, so the count cannot fall behind the rounds. */
	void OnBoltSpawned(ASRProjectile* Projectile);
	void OnRifleShotResolved(float TimeSeconds, float AimPitch, float Spread, bool bHit, const FHitResult& Hit);

	/** Records the real blocker of a client bolt, so an old impact spark is never read as a hit. */
	void OnBoltHit(ASRProjectile* Projectile, AActor* HitActor, const FVector& HitLocation);

	/** Logs the host shot bolt and its hit, and tracks whether it is still in flight. */
	void OnHostShotBoltSpawned(ASRProjectile* Projectile);
	void OnHostShotBoltHit(ASRProjectile* Projectile, AActor* HitActor, const FVector& HitLocation);

protected:
	void Check(bool bCondition, const FString& Step, const FString& Detail);
	void Finish();
	/** Log the client burst's server ammo before and after next to the bolts it spawned. */
	void LogClientBurst(int32 AmmoBefore, int32 AmmoAfter, int32 BoltsSpawned);
	void CheckPressAimGuard();
	/** Pick controllers and pawns by role: the local controller owns the host pawn. */
	class APlayerController* FindLocalController() const;
	ASRMarineCharacter* FindHostMarine() const;
	ASRMarineCharacter* FindOtherMarine() const;

	UPROPERTY()
	TObjectPtr<ASRMarineCharacter> Other;

	UPROPERTY()
	TObjectPtr<ASRShootTarget> Target;

	TArray<FString> Results;

	/** The client's impacts seen on the server, so a failed drop can be explained. */
	TSet<TWeakObjectPtr<ASRImpactEffect>> ClientImpacts;

	/** Handle of the bolt-spawn subscription on the client's weapon, and the weapon it is on. */
	FDelegateHandle SpawnHandle;
	TWeakObjectPtr<ASRWeaponBase> BoundWeapon;
	/** The client's projectile weapon at burst start, so a later rifle switch cannot change its ammo. */
	TWeakObjectPtr<ASRWeaponBase> ClientBurstWeapon;

	/** Server copy of the client's control rotation when its first bolt spawned. */
	bool bClientServerPressAimKnown = false;
	FRotator ClientServerPressAim = FRotator::ZeroRotator;

	/** One bolt's spawn aim measurement. */
	struct FAimSample
	{
		float SpawnOffsetCm = 0.0f;
		float AimDeviationDeg = 0.0f;
		float SpreadDegrees = 0.0f;
	};
	TArray<FAimSample> AimSamples;
	void RecordAimSample(ASRProjectile* Projectile);

	/** One client bolt on the server: its shot time, its line, and how it ended. */
	struct FBoltTrace
	{
		TWeakObjectPtr<AActor> Actor;
		float SpawnTime = 0.0f;
		FVector SpawnLocation = FVector::ZeroVector;
		FVector Direction = FVector::ZeroVector;
		float LastTime = 0.0f;
		FVector LastLocation = FVector::ZeroVector;
		bool bGone = false;
		bool bHit = false;
		TWeakObjectPtr<AActor> HitActorPtr;
		FString HitActor;
		/** Spread cone at this shot, so a spread run can check the launch stayed inside it. */
		float SpreadDegrees = 0.0f;
		/** Where the bolt met something, and the board's pivot pitch at that moment. */
		FVector HitLocation = FVector::ZeroVector;
		float HitBoardPitch = 0.0f;
		/** Board pivot pitch when a bolt with no hit ended. */
		float EndBoardPitch = 0.0f;
		/** Angle in degrees between the client's press aim and the server's copy at this bolt. */
		float PressAimGapDeg = -1.0f;
		/** Set once the bolt's end is written to the log, so a shot is logged one time. */
		bool bLogged = false;
		/** Set once the bolt's mid-flight position is written to the log. */
		bool bFlightLogged = false;
	};
	TArray<FBoltTrace> BoltTraces;

	/** One line per client bolt, added to the report so a missing shot is easy to see. */
	TArray<FString> BoltLines;
	/** The client's weapon ammo on the server at the start and the end of its burst. */
	int32 ClientAmmoBefore = -1;
	int32 ClientAmmoAfter = -1;
	/** Server ammo watch, so the client waits for the final value before it reports. */
	int32 PublishedClientFinalAmmo = -1;
	bool bClientBurstFinalAmmoSet = false;

	float TotalTime = 0.0f;
	float StepTime = 0.0f;
	int32 Phase = 0;
	int32 Checks = 0;
	int32 Failures = 0;
	int32 ImpactsBaseline = 0;
	float HealthBefore = -1.0f;
	float HealthAfter = 0.0f;
	bool bSawWhiteFlash = false;
	FLinearColor SeenFlashColor = FLinearColor::Black;
	bool bRespawnChecked = false;
	int32 FlashCount = 0;
	bool bWasFlashing = false;
	float FlashStartTime = 0.0f;
	float LongestFlash = 0.0f;

	/** Largest pivot angle while the board was still alive: the hit rock. */
	float MaxRockPitch = 0.0f;
	/** Diagnostics: the last health value written to the log, so one change makes one line. */
	float LastLoggedHealth = -1000.0f;

	/** Set once the host's packet loss setting was sent, so it happens one time. */
	bool bHostLossApplied = false;
	/** Next time the host resends the target's ordered death and respawn history. */
	float NextAliveStateResendTime = 0.0f;
	/** Single-shot variant: one confirmed round, then the press-aim guard and quit. */
	bool bSingleShot = false;
	/** Board box taken while the board stands, so a hit on it still counts after it falls. */
	FBox BoardBox = FBox(ForceInit);
	/** Miss variant: one client bolt misses, so the board stays up at its starting health minus one round's damage. */
	bool bMissOne = false;
	/** Negative variant: both client bolts miss, so the board stays at its starting health. */
	bool bMissAll = false;
	/** Rocking-miss variant: the first hit keeps the board rocking when the second bolt ends with no hit. */
	bool bRockingMiss = false;
	/** Negative variant: the missed bolt is still flying when the miss phase ends. */
	bool bFlyingMiss = false;
	/** Set by -ExactAim / -NoSpread: turn spread off and run the exact-aim checks. */
	bool bExactAim = false;
	/** Set by -RapidRePress: the rifle releases and re-presses quickly under loss. */
	bool bRapidRePress = false;
	/** Negative self-test: the client rifle aims off the board. */
	bool bForceRifleMiss = false;
	float SingleSeenTime = -1.0f;
	float SingleAmmoSeenTime = -1.0f;
	/** Switch the client's weapon after its single bolt spawns, before that bolt hits. */
	bool bSwitchAfterShot = false;
	bool bSwitchedAfterShot = false;
	float SingleBoltSpawnTime = -1.0f;

	/** Host shot test on a clean 100-health board with a test health floor, so the hit flashes and the board stays up. */
	bool bHostShotSetup = false;
	bool bHostShotFired = false;
	bool bHostShotReleased = false;
	int32 HostShotAmmoBeforeAll = -1;
	int32 HostShotRoundsFired = 0;
	int32 HostShotTotalRoundsFired = 0;
	int32 HostShotAimSets = 0;
	FRotator HostShotFirstControlAim = FRotator::ZeroRotator;
	float HostShotFirstAimDeviationDeg = -1.0f;
	float HostShotFirstSpreadDegrees = 0.0f;
	float HostShotRockPitch = 0.0f;
	int32 HostShotBoltsSpawned = 0;
	int32 HostShotAttempts = 0;
	int32 HostShotBoardHits = 0;
	int32 HostShotImpacts = 0;
	float NormalRockSeconds = 0.22f;
	FDelegateHandle HostShotSpawnHandle;
	TWeakObjectPtr<ASRWeaponBase> HostShotBoundWeapon;
	TArray<TWeakObjectPtr<ASRProjectile>> HostShotBolts;

	/** The server's own rifle actor and its ammo before the client fires it. */
	TWeakObjectPtr<ASRWeaponBase> ServerRifleWeapon;
	FDelegateHandle ServerRifleShotHandle;
	int32 ServerRifleAmmoBefore = -1;
	/** Set once the board was reset for the rifle stage. */
	bool bRifleBoardReset = false;
	/** True only when the board was alive at 100 health before the first rifle shot. */
	bool bRifleBoardAlive100BeforeFire = false;
	/** Set once RifleBoardReady is sent to the client, so the rifle phase may wait for reports. */
	bool bRifleReadySent = false;
	/** Rifle stage regression probe: the board is made dead at 100 health before the handshake. */
	bool bRifleDeadProbeStarted = false;
	bool bRifleDeadProbeDone = false;
	bool bRifleHostWaitedDead100 = false;
	float bRifleDeadProbeHealth = -1.0f;
	/** Set once the stopped rifle's final ammo is published to the client. */
	bool bRifleFinalAmmoPublished = false;
	int32 PublishedClientRifleAmmo = -1;
	int32 RifleShotsResolved = 0;
	int32 RifleBoardHits = 0;
	int32 RifleOtherHits = 0;
	int32 RifleShotsAfterRepress = 0;
	FString RifleLastShot;

	/** Lowest pivot pitch on the server's copy while the client's kill holds it down. */
	float ClientKillFallPitch = 0.0f;

	bool bSawBolt = false;
	bool bSawImpact = false;
	bool bDamaged = false;
	bool bTargetDied = false;
	/** Set once the server's board death is written to the log. */
	bool bLoggedClientKill = false;
	/** Server's board-down moment for the kill-check line. */
	float BoardDownTime = -1.0f;
	float BoardDownHealth = 0.0f;
	bool bFinished = false;
};
