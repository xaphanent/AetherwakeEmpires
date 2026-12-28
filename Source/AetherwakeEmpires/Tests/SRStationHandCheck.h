#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "InputCoreTypes.h"
#include "SRStationHandCheck.generated.h"

class ACameraActor;
class ASREnemyCharacter;
class ASRMarineCharacter;
class ASRStationGenerator;
class UPointLightComponent;

/**
 * Short live check of the Marine weapon grip on the station in normal play.
 *
 * Start with -SRStationHandCheck on /Game/Maps/L_Station in windowed mode. The harness uses
 * the normal player pawn, the normal station and the normal keys (W to walk, right mouse
 * button to aim, left mouse button to fire). It saves frames from the normal play camera and
 * from close cameras on the right hand, to show the trigger hand and both hands on the weapon
 * during normal play, and frames of the grip while the rifle fires.
 * Writes Saved/StationHandReport.txt and Saved/StationHand_Live_*.png.
 *
 * With -SRStationHandCheck -StationHandEnemies=10 (Scripts/run_station_hand_check.ps1
 * -Enemies) it instead presses the normal spawn-enemy key (T) ten times and takes a
 * front-right and a right-side closeup of each spawned enemy's hands and weapon:
 * Saved/StationEnemyHand_<Rig>_{Front,Side}.png, and writes Saved/StationEnemyHandReport.txt.
 * For the Boss and Miniboss it also measures the gap between the visible weapon rear and
 * the skinned torso surface and fails the check when the weapon rear sits inside the torso.
 */
UCLASS()
class AETHERWAKEEMPIRES_API ASRStationHandCheck : public AActor
{
	GENERATED_BODY()

public:
	ASRStationHandCheck();

	virtual void Tick(float DeltaSeconds) override;

private:
	enum class ECam : uint8
	{
		Play,
		Side,
		FrontRight,
		TriggerFront,
		SupportFront
	};

	struct FShotRow
	{
		const TCHAR* File;
		bool bAim;
		bool bWalk;
		bool bFire;
		ECam Cam;
		float Settle;
	};

	enum class EPhase : uint8
	{
		WaitForWorld,
		ApplyMode,
		Settle,
		ShotWait,
		Finished
	};

	APlayerController* GetPC() const;
	void SetKey(const FKey& Key, bool bDown);
	void ReleaseAllInput();
	void ApplyMode(const FShotRow& Shot);
	void PlaceCamera(const FShotRow& Shot);
	UPointLightComponent* EnsureCaptureLight();
	FVector HandLocation(const FName& Bone) const;
	void RequestShot(const FString& FileName);
	bool ShotFinished() const;
	FString ShotPath(const FString& FileName) const;
	FString SampleDetail(const FShotRow& Shot) const;
	void SampleHandFingers(bool bFiring);
	void LogStep(const FString& Step, const FString& Detail);
	void Check(bool bCondition, const FString& Step, const FString& Detail);
	void TickEnemyPass(APlayerController* PC);
	void PlaceEnemyCamera(ASREnemyCharacter* Enemy, int32 ViewIndex);
	FString EnemyHandDetail(const ASREnemyCharacter* Enemy) const;
	void Finish();

	UPROPERTY()
	TObjectPtr<ACameraActor> CaptureCamera;

	UPROPERTY()
	TObjectPtr<UPointLightComponent> CaptureLight;

	TWeakObjectPtr<ASRMarineCharacter> Marine;
	TWeakObjectPtr<ASRStationGenerator> Generator;

	TArray<FKey> DownKeys;
	FString ShotFile;
	EPhase Phase = EPhase::WaitForWorld;
	int32 ShotIndex = 0;
	float PhaseTime = 0.0f;
	float TotalTime = 0.0f;
	float ShotRequestTime = 0.0f;
	bool bShotRequested = false;
	bool bPhaseActed = false;
	bool bWorldLogged = false;
	bool bFinished = false;
	bool bAimSeen = false;
	bool bWalkSeen = false;
	FVector WalkStart = FVector::ZeroVector;
	float WalkDistance = 0.0f;
	// Per-finger joint bend in degrees (the angle between the two outer phalanx segments)
	// for thumb, index, middle, ring and pinky. Hand index 0 = right, 1 = left. Each entry
	// is the smallest value seen in the sampled frames; the four fingers that wrap the
	// rifle are index, middle, ring and pinky (1..4).
	float MinFingerBend[2][5] = {
		{180.0f, 180.0f, 180.0f, 180.0f, 180.0f},
		{180.0f, 180.0f, 180.0f, 180.0f, 180.0f}};
	float FireMinFingerBend[2][5] = {
		{180.0f, 180.0f, 180.0f, 180.0f, 180.0f},
		{180.0f, 180.0f, 180.0f, 180.0f, 180.0f}};
	bool bHandMeasureLogged = false;
	// Firing rows: the normal fire key (left mouse button) is held, and the hands are sampled
	// on every tick while the rifle fires. Ammo is read from the equipped weapon.
	int32 AmmoBeforeFire = 0;
	int32 FiredAtSample = 0;
	bool bSampleFiring = false;
	int32 FireRowCount = 0;
	int32 FireFramesFiring = 0;
	int32 FireCurlSamples = 0;
	int32 FireRoundsFired = 0;
	int32 Checks = 0;
	int32 Failures = 0;
	TArray<FString> Results;

	// Enemy pass: real T key presses spawn the station enemies, then closeups of the hands.
	bool bConfigRead = false;
	bool bEnemyPass = false;
	int32 SpawnPresses = 10;
	int32 EnemyState = 0;
	int32 EnemyPressCount = 0;
	bool bEnemyKeyDown = false;
	float EnemyKeyReleaseTime = 0.0f;
	float EnemyNextPressTime = 0.0f;
	float EnemyLastPressTime = 0.0f;
	float EnemySpawnHealth = 0.0f;
	FVector EnemyStartLocation = FVector::ZeroVector;
	bool bNearCoverStarted = false;
	FString NearCoverName;
	float NearCoverHeight = 0.0f;
	float NearCoverDistance = 0.0f;
	float NearCoverFromStart = 0.0f;
	float NearCoverHealth = 0.0f;
	bool bNearCoverSpawnChecked = false;
	TArray<uint8> NearCoverFired;
	int32 NearCoverFiredCount = 0;
	float NearCoverFirstShotDelay = 0.0f;
	float NearCoverLastShotDelay = 0.0f;
	float NearCoverFirstDamageDelay = 0.0f;
	// Killed/refill check: kill part of the near-cover burst, then press T.
	bool bRefillStarted = false;
	int32 RefillKillWanted = 0;
	int32 RefillPressTarget = 0;
	int32 RefillPressCount = 0;
	bool bRefillKeyDown = false;
	float RefillKeyReleaseTime = 0.0f;
	float RefillNextPressTime = 0.0f;
	float RefillLastPressTime = 0.0f;
	bool bRefillSpawnChecked = false;
	int32 RefillKilled = 0;
	int32 RefillNewSpawned = 0;
	int32 RefillLivingCount = 0;
	int32 RefillSurvivorCount = 0;
	TArray<TWeakObjectPtr<ASREnemyCharacter>> RefillSurvivors;
	TArray<TWeakObjectPtr<ASREnemyCharacter>> RefillEnemies;
	TArray<int32> RefillShotsAtCheck;
	TArray<uint8> RefillFired;
	int32 RefillFiredCount = 0;
	int32 RefillSurvivorFired = 0;
	int32 RefillNewFired = 0;
	float RefillFirstShotDelay = 0.0f;
	float RefillLastShotDelay = 0.0f;
	TArray<uint8> EnemyFired;
	int32 EnemyFiredCount = 0;
	float EnemyFirstShotDelay = 0.0f;
	float EnemyLastShotDelay = 0.0f;
	float EnemyFirstDamageDelay = 0.0f;
	TArray<int32> EnemyShotsAtExtraPress;
	int32 EnemyCountAtExtraPress = 0;
	int32 EnemyExtraSpawned = 0;
	int32 EnemyResumedShotsAfterExtra = 0;
	float EnemyResumedDelayAfterExtra = 0.0f;
	int32 EnemyExtraPressCount = 0;
	bool bExtraTPressStarted = false;
	bool bExtraTKeyDown = false;
	bool bExtraSpawnChecked = false;
	float ExtraTReleaseTime = 0.0f;
	float ExtraTNextPressTime = 0.0f;
	float ExtraTPressTime = 0.0f;
	TArray<TWeakObjectPtr<ASREnemyCharacter>> ExtraEnemies;
	float EnemySettleTimer = 0.0f;
	int32 EnemyIndex = 0;
	int32 EnemyView = 0;
	int32 EnemyFrames = 0;
	int32 EnemyFrameFailures = 0;
	bool bEnemyShotPending = false;
	bool bEnemyPoseFrozen = false;
	float EnemyShotStart = 0.0f;
	FString EnemyShotFile;
	TArray<TWeakObjectPtr<ASREnemyCharacter>> Enemies;
};
