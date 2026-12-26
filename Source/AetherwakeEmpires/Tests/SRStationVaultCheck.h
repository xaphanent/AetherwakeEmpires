#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "InputCoreTypes.h"
#include "SRStationVaultCheck.generated.h"

class ACameraActor;
class ASRCoverActor;
class ASRMarineCharacter;
class ASRStationGenerator;
class UPointLightComponent;

/**
 * Short live check of the vault on the station in normal play.
 *
 * Start with -SRStationVaultCheck on /Game/Maps/L_Station in windowed mode. The harness uses
 * the normal player pawn, the normal station and the normal keys: W to walk to a Bridge
 * low-cover piece, Space to enter cover, Space again to vault over it. It saves wide and
 * close frames of the hands while the vault clip AS_Vault plays (Saved/StationVault_*.png),
 * checks the finger bend of both hands on every vault tick, and writes
 * Saved/StationVaultReport.txt.
 */
UCLASS()
class AETHERWAKEEMPIRES_API ASRStationVaultCheck : public AActor
{
	GENERATED_BODY()

public:
	/** Frames saved while the vault clip plays: wide Start, Early, Mid, Late and close hand frames EarlyClose, MidClose. */
	static constexpr int32 VaultShotCount = 6;

	ASRStationVaultCheck();

	virtual void Tick(float DeltaSeconds) override;

protected:
	enum class EPhase : uint8
	{
		WaitForWorld,
		IdleSettle,
		WalkToStand,
		WalkToFace,
		PressCover,
		CoverSettle,
		PressVault,
		VaultFlight,
		LandingSettle,
		Finished
	};

	APlayerController* GetPC() const;
	void BeginPhase(EPhase NewPhase, float Duration);
	void SetKey(const FKey& Key, bool bDown);
	void TapKey(const FKey& Key);
	void ReleasePendingKey();
	void ReleaseAllInput();
	bool PickBridgeLowCover();
	FVector HandLocation(const FName& Bone) const;
	UPointLightComponent* EnsureCaptureLight();
	FVector WideCameraPosition() const;
	void PlaceCaptureCamera(const FVector& Focus, const FVector& WantPos, float MinDist, float Fov, float LightRadius);
	void PlaceWideCamera();
	void PlaceCloseupCamera(bool bInFlight);
	bool IsFrameReady() const;
	bool RequestVaultFrame(int32 FrameIndex, bool bCloseup);
	void TickPendingFrame();
	FString VaultDetail() const;
	void CheckVault();
	void Check(bool bCondition, const FString& Step, const FString& Detail);
	void LogStep(const FString& Step, const FString& Detail);
	FString ShotPath(const FString& FileName) const;
	void Finish();

	EPhase Phase = EPhase::WaitForWorld;
	float PhaseTime = 0.0f;
	float PhaseDuration = 0.0f;
	float TotalTime = 0.0f;
	bool bFinished = false;
	bool bWorldLogged = false;
	bool bPhaseActed = false;

	TArray<FString> Results;
	int32 Checks = 0;
	int32 Failures = 0;

	TWeakObjectPtr<ASRMarineCharacter> Marine;
	TWeakObjectPtr<ASRStationGenerator> Generator;
	TWeakObjectPtr<ASRCoverActor> LowCover;
	FString PickNote;

	UPROPERTY()
	TObjectPtr<ACameraActor> CaptureCamera;

	UPROPERTY()
	TObjectPtr<UPointLightComponent> CaptureLight;

	TArray<FKey> DownKeys;
	FKey PendingReleaseKey;
	float PendingReleaseTime = 0.0f;

	// Walk to the cover.
	FVector SpawnLocation = FVector::ZeroVector;
	FVector StandPoint = FVector::ZeroVector;
	float BridgeMinX = 0.0f;
	float BridgeMaxX = 0.0f;
	float BridgeMinY = 0.0f;
	float BridgeMaxY = 0.0f;
	float SpawnYaw = 0.0f;
	float WalkStandDist = 0.0f;
	float WalkTravel = 0.0f;
	float WalkGap = 0.0f;
	bool bStandReached = false;
	bool bWalkReached = false;
	bool bInCoverSeen = false;
	int32 SettleFrames = 0;

	// Vault clip and hand closure.
	int32 PlayCountBefore = 0;
	bool bVaultStateSeen = false;
	bool bVaultActive = false;
	bool bPlayedDuringVaultArc = false;
	bool bVaultEnded = false;
	float VaultArcStartTime = -1.0f;
	float VaultArcEndTime = -1.0f;
	float LastVaultTickTime = -1.0f;
	float MaxVaultTickGap = 0.0f;
	float LastVaultPlayingTime = -1.0f;
	float VaultStoppedTime = -1.0f;
	FString VaultClipName;
	FString VaultAssetName;
	int32 VaultTicks = 0;
	// Smallest finger bend (degrees, thumb..pinky) seen on any vault tick. A closed finger
	// bends well past 80 degrees; see the station hand check.
	float VaultMinRightBend[5] = { 180.0f, 180.0f, 180.0f, 180.0f, 180.0f };
	float VaultMinLeftBend[5] = { 180.0f, 180.0f, 180.0f, 180.0f, 180.0f };
	float IdleRightBend[5] = {};
	float IdleLeftBend[5] = {};
	float LandingRightBend[5] = {};
	float LandingLeftBend[5] = {};
	float LandingGapPastCover = 0.0f;
	bool bLandingSampled = false;

	// Frames requested from the frame table in SRStationVaultCheck.cpp.
	bool bShotRequested[VaultShotCount] = { false, false, false, false, false, false };
	bool bShotSaved[VaultShotCount] = { false, false, false, false, false, false };
	int32 VaultFramesSaved = 0;
	// One throwaway screenshot before the vault warms up the screenshot path.
	bool bWarmupRequested = false;
	bool bWarmupDone = false;
	bool bLandingRequested = false;
	bool bLandingSaved = false;
	// Index into the frame table while a frame is pending.
	int32 PendingShot = INDEX_NONE;
	FString PendingDetail;
	float PendingTime = 0.0f;
	bool bPendingFrame = false;
	// True while a close hand frame is pending: the camera follows the hands every tick
	// until the frame is written.
	bool bPendingCloseup = false;
	float LastSavedTime = -1.0f;
};
