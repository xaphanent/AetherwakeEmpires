#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "Tests/SRStationVisualTest.h"
#include "SRStationVisualObserver.generated.h"

class ASRStationGenerator;
class ASRStationVisualTest;
class UWorld;

/**
 * Client half of the live station visual co-op check on L_Station.
 *
 * The client copy rebuilds the corridor kit, room panels, cargo bay shells, reactors, alien damage, station
 * props, blood splats and grime from the replicated seed. It compares its own visual signature
 * (counts and a position hash) with the host signature sent by the host test actor, for the
 * derelict map station and for a corporate station the host spawns at the same seed. It also
 * checks the replicated station lamps: the
 * rebuilt point lights must sit at the host lamp positions and keep the host radius, colour and
 * base brightness, and the 7 flicker lamps must change brightness over time and match the host
 * brightness samples at the same server time. In a windowed client it saves a station frame.
 * Writes Saved/StationVisualSyncClientReport.txt.
 */
UCLASS()
class AETHERWAKEEMPIRES_API ASRStationVisualObserver : public AActor
{
	GENERATED_BODY()

public:
	ASRStationVisualObserver();

	virtual void Tick(float DeltaSeconds) override;

protected:
	/** One recorded brightness sample: sync server time and each flicker lamp divided by its base. */
	struct FFlickerSample
	{
		float Time = 0.0f;
		TArray<float> Scales;
	};

	static int32 CountFromSignature(const FString& Signature, const TCHAR* Key);
	void ApplyClientNetSettings();
	void CheckGenerator(const FString& Label, ASRStationGenerator* Generator, const FString& HostSignature);
	void RecordFlickerSample(const UWorld* World);
	void RunLightChecks(UWorld* World);
	void Check(bool bCondition, const FString& Step, const FString& Detail);
	void Finish();

	UPROPERTY()
	TObjectPtr<ASRStationVisualTest> HostTest;

	UPROPERTY()
	TObjectPtr<ASRStationGenerator> DerelictGenerator;

	UPROPERTY()
	TObjectPtr<ASRStationGenerator> CorporateGenerator;

	TArray<FFlickerSample> FlickerHistory;
	TArray<FString> Results;
	float TotalTime = 0.0f;
	float ShotRequestTime = 0.0f;
	/** Synced server clock estimate stability: last offset value and how long it has held steady. */
	float ClockOffsetReference = 0.0f;
	float ClockStableTime = 0.0f;
	bool bClockOffsetSeen = false;
	int32 Checks = 0;
	int32 Failures = 0;
	bool bVisualChecksDone = false;
	bool bShotRequested = false;
	bool bLightChecksDone = false;
	bool bWaitingLogged = false;
	bool bFinished = false;
	FSRStationViewCapture ViewCapture;
	bool bViewCaptureStarted = false;
	bool bViewCaptureDone = false;
	bool bClientNetApplied = false;
};
