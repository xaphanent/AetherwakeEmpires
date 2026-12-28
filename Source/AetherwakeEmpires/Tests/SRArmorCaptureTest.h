#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "SRArmorCaptureTest.generated.h"

class ACameraActor;
class APlayerController;
class ASRCoverActor;
class ASRMarineCharacter;

/**
 * Armor visual capture.
 *
 * Starts with -SRArmorCapture and -SRLoadoutPreset=<id or index> on L_CoverTest.
 * Saves full-body front and side frames on the open floor, then enters and vaults the
 * largest cover the preset can vault, saving start, early, mid, late, landing and idle
 * frames. Frame names start with Armor_<Tier>_. Writes Saved/ArmorCapture_<Tier>Report.txt.
 */
UCLASS()
class AETHERWAKEEMPIRES_API ASRArmorCaptureTest : public AActor
{
	GENERATED_BODY()

public:
	ASRArmorCaptureTest();

	virtual void BeginPlay() override;
	virtual void Tick(float DeltaSeconds) override;

protected:
	enum class EPhase : uint8
	{
		WaitForPawn,
		StandingSettle,
		StandingFront,
		StandingSide,
		VaultCamera,
		ApproachVault,
		EnterCover,
		VaultFlight,
		VaultSettle,
		Finished
	};

	void BeginPhase(EPhase NewPhase, float Duration);
	void SetKey(const FKey& Key, bool bDown);
	void HoldMove(const FKey& Key);
	void TapKey(const FKey& Key);
	void ProcessTapReleases();
	void ReleaseAllInput();
	void PrepareMarineAt(const FVector& Location, float YawDegrees);
	APlayerController* GetPC() const;
	ASRCoverActor* FindCoverByLabel(const FString& Fragment) const;
	void SetupCamera(const FVector& Focus, const FVector& Offset, float Fov);
	void RequestFrame(const FString& FileName, bool& bDone);
	void Check(bool bCondition, const FString& Step, const FString& Detail);
	void LogStep(const FString& Step, const FString& Detail);
	void CheckVaultAnimation();
	void Finish();

	TWeakObjectPtr<ASRMarineCharacter> Marine;
	TWeakObjectPtr<ASRCoverActor> VaultCover;

	UPROPERTY()
	TObjectPtr<ACameraActor> CaptureCamera;

	TArray<FString> Results;
	TArray<FKey> DownKeys;
	TArray<FKey> TapKeys;
	FKey MoveKey;

	FString TierName;
	FString CaptureTag;
	FString PaletteOverride;
	FString ShotPrefix;
	bool bHeadless = false;

	bool bShotFront = false;
	bool bShotSide = false;
	bool bShotVaultStart = false;
	bool bShotVaultEarly = false;
	bool bShotVaultMid = false;
	bool bShotVaultLate = false;
	bool bShotVaultLanding = false;
	bool bShotVaultIdle = false;

	int32 PlayCountBefore = -1;
	int32 FinalVaultPlayCount = -1;
	FString VaultClipName;
	FString VaultAssetName;
	bool bVaultStateSeen = false;
	bool bVaultActive = false;
	bool bPlayedDuringVaultArc = false;
	bool bVaultSettled = false;
	bool bFinalVaultPlaying = false;
	float AnimArcStartTime = -1.0f;
	float AnimArcEndTime = -1.0f;
	float LastVaultPlayingTime = -1.0f;
	float VaultStoppedTime = -1.0f;

	EPhase Phase = EPhase::WaitForPawn;
	float PhaseTime = 0.0f;
	float PhaseDuration = 0.0f;
	float TotalTime = 0.0f;
	bool bPhaseActed = false;
	bool bVaultStarted = false;
	float VaultStartTime = 0.0f;
	float VaultEndTime = -1.0f;
	int32 Checks = 0;
	int32 Failures = 0;
	bool bFinished = false;
};
