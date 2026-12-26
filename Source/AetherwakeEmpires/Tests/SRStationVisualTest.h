#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "SRStationVisualTest.generated.h"

class ACameraActor;
class APlayerController;
class ASRStationGenerator;
class UWorld;

/** One fixed station view: camera and look-at point in station layout space. */
struct FSRStationViewShot
{
	FString Name;
	FVector LocalCamera = FVector::ZeroVector;
	FVector LocalTarget = FVector::ZeroVector;
	float Fov = 80.0f;
};

/**
 * Same-spot station screenshots shared by the host test and the client observer. BuildViewShots
 * gives the same views on both sides from the replicated seed. Each side places a camera at each
 * view of the derelict station, hides the pawns so only the station renders, and saves one PNG
 * per view as Saved/<FilePrefix><ViewName>.png.
 */
class FSRStationViewCapture
{
public:
	static TArray<FSRStationViewShot> BuildViewShots(int32 Seed);
	/** Start the capture. Returns false when the process has no renderer or no viewport. */
	bool Start(UWorld* InWorld, APlayerController* InPC, const FTransform& InStationTransform, const FString& InFilePrefix);
	/** Advance the capture. Returns true while it is still active. */
	bool Tick(float DeltaSeconds);
	bool IsActive() const { return bActive; }
	int32 GetShotCount() const { return Shots.Num(); }
	int32 GetSavedCount() const { return SavedFiles.Num(); }
	const TArray<FString>& GetSavedFiles() const { return SavedFiles; }
	const TArray<FString>& GetFailedShots() const { return FailedShots; }
	void Stop();

private:
	TWeakObjectPtr<UWorld> World;
	TWeakObjectPtr<APlayerController> PC;
	TWeakObjectPtr<ACameraActor> Camera;
	TArray<FSRStationViewShot> Shots;
	FTransform StationTransform;
	FString FilePrefix;
	TArray<FString> SavedFiles;
	TArray<FString> FailedShots;
	int32 ShotIndex = 0;
	float PhaseTime = 0.0f;
	float RequestTime = 0.0f;
	bool bRequested = false;
	bool bActive = false;
	bool bHudWasShown = false;
};

/**
 * Host half of the live station visual co-op check on L_Station.
 *
 * The map holds the derelict station (seed 100). Once the client is in, the host also spawns a
 * corporate station at the same seed so the alien damage pass is covered. The host takes the
 * visual signature of both stations (counts and a position hash) and replicates the text to the
 * client, which compares it with its own rebuilt visual passes. The host also replicates the
 * derelict station lamp layout (world positions, radii, colours, base intensities and the
 * flicker lamp indices) and a window of its 7 flicker lamp brightness samples taken every 0.2 s
 * over 8 s, so the client can check that the replicated lights render at the host places and
 * that its flicker lamps follow the host pattern. Writes Saved/StationVisualSyncHostReport.txt.
 */
UCLASS()
class AETHERWAKEEMPIRES_API ASRStationVisualTest : public AActor
{
	GENERATED_BODY()

public:
	ASRStationVisualTest();

	virtual void BeginPlay() override;
	virtual void Tick(float DeltaSeconds) override;
	virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;

	const FString& GetDerelictSignature() const { return DerelictSignature; }
	const FString& GetCorporateSignature() const { return CorporateSignature; }
	const TArray<FVector>& GetDerelictLightLocations() const { return DerelictLightLocations; }
	const TArray<float>& GetDerelictLightRadii() const { return DerelictLightRadii; }
	const TArray<float>& GetDerelictLightBaseIntensities() const { return DerelictLightBaseIntensities; }
	const TArray<FLinearColor>& GetDerelictLightColors() const { return DerelictLightColors; }
	const TArray<int32>& GetDerelictFlickerIndices() const { return DerelictFlickerIndices; }
	/** Server world times of the host flicker samples. */
	const TArray<float>& GetFlickerSampleTimes() const { return FlickerSampleTimes; }
	/** Flicker lamp brightness divided by the lamp base intensity, one row per sample. */
	const TArray<float>& GetFlickerSampleScales() const { return FlickerSampleScales; }

	static constexpr int32 ExpectedFlickerLampCount = 7;
	static constexpr float LightSampleIntervalSeconds = 0.2f;
	static constexpr int32 LightSampleCount = 41;
	static constexpr float LightSampleStartDelaySeconds = 3.0f;

protected:
	void Check(bool bCondition, const FString& Step, const FString& Detail);
	void ApplyHostNetSettings();
	void Finish();
	APlayerController* FindLocalController() const;
	APlayerController* FindRemoteController() const;
	ASRStationGenerator* FindMapGenerator() const;

	UPROPERTY()
	TObjectPtr<ASRStationGenerator> CorporateGenerator;

	UPROPERTY()
	TObjectPtr<ASRStationGenerator> DerelictGenerator;

	UPROPERTY(Replicated)
	FString DerelictSignature;

	UPROPERTY(Replicated)
	FString CorporateSignature;

	UPROPERTY(Replicated)
	TArray<FVector> DerelictLightLocations;

	UPROPERTY(Replicated)
	TArray<float> DerelictLightRadii;

	UPROPERTY(Replicated)
	TArray<float> DerelictLightBaseIntensities;

	UPROPERTY(Replicated)
	TArray<FLinearColor> DerelictLightColors;

	UPROPERTY(Replicated)
	TArray<int32> DerelictFlickerIndices;

	UPROPERTY(Replicated)
	TArray<float> FlickerSampleTimes;

	UPROPERTY(Replicated)
	TArray<float> FlickerSampleScales;

	TArray<float> FlickerBaseIntensities;
	TArray<float> FlickerScaleMin;
	TArray<float> FlickerScaleMax;
	TArray<FString> Results;
	float TotalTime = 0.0f;
	float SendTime = 0.0f;
	float NextSampleTime = 0.0f;
	float SamplesSentTime = 0.0f;
	int32 SampleCount = 0;
	int32 Checks = 0;
	int32 Failures = 0;
	bool bSent = false;
	bool bSamplesSent = false;
	bool bFinished = false;
	FSRStationViewCapture ViewCapture;
	bool bViewCaptureStarted = false;
	bool bViewCaptureAvail = false;
	bool bViewCaptureDone = false;
	bool bHostNetApplied = false;
};
