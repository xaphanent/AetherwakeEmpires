#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "InputCoreTypes.h"
#include "SRCoverMotionCheck.generated.h"

class ACameraActor;
class ASREnemyCharacter;
class ASRMarineCharacter;
class UAnimSequence;
class UPointLightComponent;

/**
 * Short live hand-motion check on the cover test map (L_CoverTest).
 *
 * Start with -SRCoverMotionCheck on /Game/Maps/L_CoverTest in windowed mode. The harness uses
 * the normal player pawn and the normal keys: S to backpedal, right mouse button + WASD for
 * the walking fight, C + W for the crouch walk, T to spawn enemies. It saves a burst of frames
 * through each motion (Saved/CoverMotion_*.png) and writes Saved/CoverMotionReport.txt.
 *
 * The enemy section first watches the spawned enemies in normal play and records the clips
 * their AI plays, then plays the enemy backpedal and crouch-walk clips in real time on one
 * spawned enemy, because the enemy AI does not select those clips.
 */
UCLASS()
class AETHERWAKEEMPIRES_API ASRCoverMotionCheck : public AActor
{
	GENERATED_BODY()

public:
	ASRCoverMotionCheck();

	virtual void Tick(float DeltaSeconds) override;

private:
	enum class EPhase : uint8
	{
		WaitForWorld,
		MarineStep,
		EnemySpawn,
		EnemyWatch,
		EnemyClips,
		Finished
	};

	struct FMoveStep
	{
		const TCHAR* Name;
		bool bAim;
		int32 MoveDir; // +1 = W (forward), -1 = S (backward), 0 = no move key
		bool bToggleCrouch;
		float Hold;
		int32 Shots;
	};

	APlayerController* GetPC() const;
	void SetKey(const FKey& Key, bool bDown);
	void ReleaseAllInput();
	void TickMarineStep(float DeltaSeconds, APlayerController* PC);
	void TickEnemySpawn(float DeltaSeconds, APlayerController* PC);
	void TickEnemyWatch(float DeltaSeconds);
	void TickEnemyClips(float DeltaSeconds);
	void PlaceFollowCamera(const AActor* Subject, float SideDist, float ForwardDist, float UpDist, float FocusUp, float Fov);
	UPointLightComponent* EnsureCaptureLight();
	void RequestShot(const FString& FileName, const FString& Detail);
	bool TickShotCheck(const TCHAR* StepLabel);
	bool ShotFinished() const;
	FString ShotPath(const FString& FileName) const;
	FString MarineDetail() const;
	FString EnemyDetail(const ASREnemyCharacter* Enemy) const;
	void RecordMarineSample();
	void RecordEnemySample(const ASREnemyCharacter* Enemy, bool bClipPhase);
	void SelectEnemies();
	void LogStep(const FString& Step, const FString& Detail);
	void Check(bool bCondition, const FString& Step, const FString& Detail);
	void Finish();

	UPROPERTY()
	TObjectPtr<ACameraActor> CaptureCamera;

	UPROPERTY()
	TObjectPtr<UAnimSequence> ClipSequence;

	UPROPERTY()
	TObjectPtr<UPointLightComponent> CaptureLight;

	TWeakObjectPtr<ASRMarineCharacter> Marine;
	TArray<FKey> DownKeys;

	EPhase Phase = EPhase::WaitForWorld;
	float TotalTime = 0.0f;
	float PhaseTime = 0.0f;
	bool bFinished = false;
	bool bWorldLogged = false;
	int32 Checks = 0;
	int32 Failures = 0;
	TArray<FString> Results;

	// Marine motion steps.
	int32 StepIndex = 0;
	float StepTime = 0.0f;
	float PreStepTime = 0.0f;
	bool bStepStarted = false;
	bool bStepReleased = false;
	int32 ShotCount = 0;
	float NextShotTime = 0.0f;
	bool bCKeyDown = false;
	float CReleaseTime = 0.0f;
	int32 StepShotOkStart = 0;
	int32 ShotOk = 0;
	int32 ShotBad = 0;
	float StepMinGap = 0.0f;
	float StepMaxGap = 0.0f;
	float StepMaxRWpn = 0.0f;
	float StepMaxLWpn = 0.0f;
	float StepMaxRCurl = 0.0f;
	float StepMaxLCurl = 0.0f;
	float StepMaxLBoreCm = 0.0f;
	float StepMinLAlongPct = 1000.0f;
	float StepMaxLAlongPct = -1000.0f;
	FString StepStates;
	FString StepMontages;
	float AllMinGap = 1000.0f;
	float AllMaxGap = 0.0f;
	float AllMaxRWpn = 0.0f;
	float AllMaxLWpn = 0.0f;
	float AllMaxRCurl = 0.0f;
	float AllMaxLCurl = 0.0f;
	float AllMaxLBoreCm = 0.0f;
	float AllMinLAlongPct = 1000.0f;
	float AllMaxLAlongPct = -1000.0f;
	FString AllStates;

	// Shot state.
	bool bShotRequested = false;
	FString ShotFile;
	FString PendingDetail;
	float ShotRequestTime = 0.0f;

	// Enemy spawn (real T key).
	int32 SpawnPresses = 5;
	int32 EnemyPressCount = 0;
	bool bTKeyDown = false;
	float TReleaseTime = 0.0f;
	float TNextPressTime = 0.0f;

	// Enemy watch in normal play.
	TArray<TWeakObjectPtr<ASREnemyCharacter>> Enemies;
	TArray<FString> LastClips;
	TArray<FString> ClipsSeen;
	TArray<float> MaxSpeeds;
	int32 EnemySubject = 0;
	float EnemyNextShotTime = 0.0f;
	float WatchDuration = 9.0f;
	int32 WatchShotCount = 0;

	// Direct real-time clip playback on one spawned enemy.
	bool bClipsSetup = false;
	int32 ClipSubjectIndex = -1;
	int32 ClipIndex = 0;
	int32 ClipShotCount = 0;
	float ClipTime = 0.0f;
	float ClipNextShotTime = 0.0f;
	bool bClipStarted = false;
	float ClipMinGap = 0.0f;
	float ClipMaxGap = 0.0f;
	float ClipMaxRWpn = 0.0f;
	float ClipMaxLWpn = 0.0f;
	float ClipMaxRCurl = 0.0f;
	float ClipMaxLCurl = 0.0f;
};
