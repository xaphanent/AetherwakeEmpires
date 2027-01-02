#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "SRAcidPoolTimingTest.generated.h"

class ASRMarineCharacter;
class ASREnemyCharacter;
class ASceneCapture2D;
class UTextureRenderTarget2D;

/**
 * Live Acid Pool marker timing check on /Game/Maps/L_Station with -SRAcidPoolTimingTest.
 * It closes the pre-deploy screen, waits for the marker prewarm, spawns a real MiniBoss,
 * waits for the AI to choose Acid Pool, checks the warning time, HUD cue, floor marker
 * through the warning, camera-view marker pixels, and the impact result.
 * Add -SRAcidPoolTimingCapture to save windowed frames of the warning.
 * Writes Saved/AcidPoolTimingReport.txt.
 */
UCLASS()
class AETHERWAKEEMPIRES_API ASRAcidPoolTimingTest : public AActor
{
	GENERATED_BODY()

public:
	ASRAcidPoolTimingTest();

	virtual void BeginPlay() override;
	virtual void Tick(float DeltaSeconds) override;

protected:
	void Check(bool bCondition, const FString& Step, const FString& Detail);
	void Finish();
	void RequestShot(const FString& FileName, const FString& Label, float Remaining);
	bool EnsureRenderProbe();
	void ProbeMarkerRender(float Remaining);
	void UpdateRenderProbeView();
	bool ReadRenderProbeGreenPixels(int32& OutGreenPixels);
	ASREnemyCharacter* FindLiveMiniBoss() const;
	ASRMarineCharacter* FindLiveMarine() const;

	static int32 RunStage;
	static int32 Checks;
	static int32 Failures;
	static bool bFinished;
	static TArray<FString> Results;

	float StageStartTime = -1.0f;
	float WarningStartTime = -1.0f;
	float InitialRemaining = 0.0f;
	float WarningHealth = 0.0f;
	float FirstRenderedRemaining = -1.0f;
	int32 BaselineGreenPixels = 0;
	int32 PeakGreenPixels = 0;
	bool bRenderProbeFailed = false;
	bool bCapture = false;
	bool bScreenshotWarmRequested = false;
	bool bScreenshotWarmed = false;
	bool bSawEarly = false;
	bool bSawMid = false;
	bool bSawLate = false;
	bool bMarkerMissing = false;
	bool bHudMissing = false;
	bool bRequestedMidShot = false;
	TArray<FString> CapturedFiles;

	UPROPERTY(Transient)
	TObjectPtr<ASceneCapture2D> RenderProbe;

	UPROPERTY(Transient)
	TObjectPtr<UTextureRenderTarget2D> RenderTarget;
};
