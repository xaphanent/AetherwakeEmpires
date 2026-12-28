#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "SRStationAudioComponent.generated.h"

class USoundWaveProcedural;

/** Procedural station sound events. No external audio assets are required. */
UENUM(BlueprintType)
enum class ESRStationSoundEvent : uint8
{
	AirlockDoorOpen UMETA(DisplayName = "Airlock Door Open"),
	AirlockDoorClose UMETA(DisplayName = "Airlock Door Close")
};

/**
 * Generates short PCM waveforms for station cues and plays them as 2D sounds.
 * Counters record every triggered event so the headless harness can verify sound hooks.
 */
UCLASS(ClassGroup = (Station), meta = (BlueprintSpawnableComponent))
class AETHERWAKEEMPIRES_API USRStationAudioComponent : public UActorComponent
{
	GENERATED_BODY()

public:
	USRStationAudioComponent();

	void PlayEvent(ESRStationSoundEvent Event);

	UFUNCTION(BlueprintPure, Category = "Audio")
	int32 GetAirlockDoorOpenCount() const { return AirlockDoorOpenCount; }
	UFUNCTION(BlueprintPure, Category = "Audio")
	int32 GetAirlockDoorCloseCount() const { return AirlockDoorCloseCount; }
	UFUNCTION(BlueprintPure, Category = "Audio")
	int32 GetTotalEventCount() const;
	int32 GetLastGeneratedSampleCount() const { return LastGeneratedSampleCount; }
	FString GetLastEventName() const { return LastEventName; }

private:
	UPROPERTY(Transient)
	TArray<TObjectPtr<USoundWaveProcedural>> ActiveWaves;

	int32 AirlockDoorOpenCount = 0;
	int32 AirlockDoorCloseCount = 0;
	int32 LastGeneratedSampleCount = 0;
	FString LastEventName;
};
