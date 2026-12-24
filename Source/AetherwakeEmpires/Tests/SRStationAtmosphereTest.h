#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "Station/SRStationTypes.h"
#include "SRStationAtmosphereTest.generated.h"

class ASRMarineCharacter;
class ASRStationGenerator;
class APlayerController;

/**
 * Checks station atmosphere and the helmet flashlight on /Game/Maps/L_Station:
 * - derelict lights use the creepy red, green, yellow and violet palette in dim pools,
 * - corporate lights use normal white power,
 * - each room and corridor holds a spare battery pickup,
 * - the F key turns the helmet spotlight on and off,
 * - the battery drains, dies, and a spare from a station pickup restores it.
 * Writes Saved/StationAtmosphereReport.txt and exits the game.
 */
UCLASS()
class AETHERWAKEEMPIRES_API ASRStationAtmosphereTest : public AActor
{
	GENERATED_BODY()

public:
	ASRStationAtmosphereTest();

	virtual void BeginPlay() override;
	virtual void Tick(float DeltaSeconds) override;

protected:
	void Setup();
	void RunChecksAndFinish();
	void Check(bool bCondition, const FString& Step, const FString& Detail);
	void SendFlashlightKey(bool bDown);

	UPROPERTY()
	TObjectPtr<ASRStationGenerator> Generator;

	UPROPERTY()
	TObjectPtr<ASRStationGenerator> CorporateGenerator;

	UPROPERTY()
	TObjectPtr<ASRMarineCharacter> Marine;

	UPROPERTY()
	TObjectPtr<APlayerController> PC;

	SRStation::FLayout Layout;
	TArray<FString> Results;
	int32 Checks = 0;
	int32 Failures = 0;
	int32 Phase = 0;
	bool bFinished = false;
	float StartTime = -1.0f;
	float StateStartTime = -1.0f;
	float ChargeAtOn = 0.0f;
	float ChargeAfterOneSecond = 0.0f;
	float BatteryLife = 0.0f;
	float DerelictLightSumMin = TNumericLimits<float>::Max();
	float DerelictLightSumMax = 0.0f;
	float CorporateLightSumMin = TNumericLimits<float>::Max();
	float CorporateLightSumMax = 0.0f;
	int32 SpareBeforePickup = 0;
	int32 PickupsBefore = 0;
	FString FailureDetail;
};
