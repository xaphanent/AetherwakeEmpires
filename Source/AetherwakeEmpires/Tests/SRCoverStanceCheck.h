#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "InputCoreTypes.h"
#include "Tests/SRTestHarness.h"
#include "SRCoverStanceCheck.generated.h"

class ASRCoverActor;
class ASRMarineCharacter;
class UCameraComponent;
class UPointLightComponent;

/**
 * Short live cover-stance check on the cover test map (L_CoverTest).
 *
 * Start with -SRCoverStanceCheck on /Game/Maps/L_CoverTest in windowed mode. The harness uses
 * the normal player pawn, the normal player camera and the normal keys: it stages the Marine
 * on the floor in front of Cover_High_F, Cover_High_B and Cover_Wall_D, walks in with W,
 * presses Space to take cover, waits, aims (RMB), and leaves with Space. At each cover it logs
 * and checks the stance, the cover label the HUD rule gives, the gap between the weapon and
 * the cover mesh, and the player camera (inside the cover, blocked line to the Marine,
 * distance, FOV). Cover_High_F (150 cm) is medium cover: the Marine stands in the raised
 * standing hold and the weapon top clears the rim by TallCoverRimClearance (12 cm) on every
 * frame, but fire stays blocked over high cover without a lean. Cover_High_B (160 cm) and
 * Cover_Wall_D (220 cm) are tall cover: they keep the low-ready crouch behind the face, fire
 * blocked.
 * Frames come from the real player view: Saved/CoverStance_*.png. Report:
 * Saved/CoverStanceReport.txt.
 *
 * Capture aid only: a small point light near the camera and a fixed exposure on the player
 * camera, so the dim test room stays readable. The camera position, rotation and FOV are the
 * normal player camera values and are not changed.
 */
UCLASS()
class AETHERWAKEEMPIRES_API ASRCoverStanceCheck : public AActor
{
	GENERATED_BODY()

public:
	ASRCoverStanceCheck();

	virtual void Tick(float DeltaSeconds) override;

private:
	enum class EStep : uint8
	{
		Stage,
		Approach,
		EnterWait,
		Settle,
		Aim,
		Exit
	};

	/** Running ranges and flags over one sampling window (settle or aim). */
	struct FSample
	{
		void Reset();
		float MinWpnGap = 1000.0f;
		float MaxWpnGap = 0.0f;
		bool bWpnSampled = false;
		bool bWpnOverlap = false;
		float MinFace = 1000.0f;
		float MaxFace = -1000.0f;
		float MinTop = 1000.0f;
		float MaxTop = -1000.0f;
		float MinBoxTopClear = 1000.0f;
		float MinBoxCenterClear = 1000.0f;
		float MinHandGap = 1000.0f;
		float MaxHandGap = 0.0f;
		float MinCamDist = 1000.0f;
		float MaxCamDist = 0.0f;
		float MinCamClear = 1000.0f;
		float MaxCamClear = 0.0f;
		float MinCamHeight = 1000.0f;
		float MaxCamHeight = -1000.0f;
		float MinFov = 1000.0f;
		float MaxFov = 0.0f;
		float MinCamLookCos = 1.0f;
		bool bCamInside = false;
		bool bCamBlocked = false;
		bool bCamWrongSide = false;
		bool bCoverCrouching = false;
		bool bCoverStanding = false;
		bool bAiming = false;
		bool bBlockedFire = false;
		bool bLeaning = false;
		FString States;
		FString Montages;
		FString Poses;
		FString Labels;
		int32 Count = 0;
	};

	APlayerController* GetPC() const;
	void SetKey(const FKey& Key, bool bDown);
	void ReleaseAllInput();
	ASRCoverActor* FindCover(const TCHAR* LabelFragment) const;
	ASRCoverActor* CurrentCoverActor() const;
	FString HudLabel() const;
	FString StanceDetail(ASRCoverActor* Cover) const;
	void Sample(ASRCoverActor* Cover, FSample& Out);
	void StartCover();
	void NextCover();
	void Evaluate(const TCHAR* WindowName, ASRCoverActor* Cover, const FSample& S);
	void LogStep(const FString& Label, const FString& Detail);
	void Check(bool bCondition, const FString& Label, const FString& Detail);
	void Finish();

	UPROPERTY()
	TObjectPtr<UPointLightComponent> CaptureLight;

	TWeakObjectPtr<ASRMarineCharacter> Marine;
	TWeakObjectPtr<ASRCoverActor> Covers[3];
	TWeakObjectPtr<UCameraComponent> PlayerCamera;
	TArray<FKey> DownKeys;

	EStep Step = EStep::Stage;
	float TotalTime = 0.0f;
	float StepTime = 0.0f;
	int32 CoverIndex = 0;
	bool bFinished = false;
	bool bWorldLogged = false;
	int32 Checks = 0;
	int32 Failures = 0;
	TArray<FString> Results;

	// Key taps inside a step.
	bool bSpaceDown = false;
	float SpaceReleaseTime = 0.0f;
	bool bExitTapDone = false;

	// Sampling and frames.
	FSample SettleSamples;
	FSample AimSamples;
	int32 ShotCount = 0;
	float NextShotTime = 0.0f;
	SRTestHarness::FShot Shot;

	// Exposure values saved from the player camera.
	SRTestHarness::FExposure Exposure;
};
