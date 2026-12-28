#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "Station/SRStationTypes.h"
#include "SRStationCorridorCaptureTest.generated.h"

class ACameraActor;
class ASRStationGenerator;
class ASRMarineCharacter;
class APlayerController;

/**
 * In-game capture for the station corridor visual pass.
 * Starts with -SRStationCorridorCapture on L_Station. Waits for the station
 * generator, audits the visual-only corridor meshes, then takes views along
 * the corridor and close views of module seams.
 */
UCLASS()
class AETHERWAKEEMPIRES_API ASRStationCorridorCaptureTest : public AActor
{
	GENERATED_BODY()

public:
	ASRStationCorridorCaptureTest();

	virtual void Tick(float DeltaSeconds) override;

private:
	struct FShot
	{
		FString Name;
		FVector CameraPos = FVector::ZeroVector;
		FVector Target = FVector::ZeroVector;
		float Fov = 75.0f;
		int32 Style = -1;
		int32 Flashlight = -1;
		bool bPlaceMarine = false;
		FVector MarineLocation = FVector::ZeroVector;
		float MarineYaw = 0.0f;
		bool bOpenAirlockByProximity = false;
		bool bHideAlienDamage = false;
	};

	void AuditVisualPass(ASRStationGenerator* Generator, const SRStation::FLayout& Layout);
	int32 AuditKitReview(ASRStationGenerator* Station, TArray<FString>& Report);
	int32 AuditAirlockDoors(ASRStationGenerator* Station, const SRStation::FLayout& Layout, TArray<FString>& Report);
	int32 AuditVisualCargoBays(ASRStationGenerator* Station, const SRStation::FLayout& Layout, TArray<FString>& Report);
	int32 AuditPlacedKitModules(ASRStationGenerator* Station, const SRStation::FLayout& Layout, TArray<FString>& Report);
	int32 AuditRebuiltKitMaterials(TArray<FString>& Report);
	void BuildShots(const SRStation::FLayout& Layout);
	void BuildLightingShots(const SRStation::FLayout& Layout);
	void AddCorridorShots(const FString& Prefix, const SRStation::FCorridor& Corridor);
	void ApplyShotState(const FShot& Shot);
	void SetupCamera(const FShot& Shot);
	void Finish();
	APlayerController* GetPC() const;

	TArray<FShot> Shots;
	UPROPERTY()
	TObjectPtr<ACameraActor> CaptureCamera;

	TWeakObjectPtr<ASRStationGenerator> Generator;
	TWeakObjectPtr<ASRMarineCharacter> Marine;
	bool bRestoreMarineAfterAirlockShot = false;
	FVector SavedMarineLocation = FVector::ZeroVector;
	float SavedMarineYaw = 0.0f;
	int32 CurrentStyle = -1;
	int32 ShotIndex = 0;
	int32 ShotPhase = 0;
	float PhaseTime = 0.0f;
	float TotalTime = 0.0f;
	float ShotRequestTime = 0.0f;
	bool bSetupDone = false;
	bool bFinished = false;
	int32 AuditFailures = 0;
};
