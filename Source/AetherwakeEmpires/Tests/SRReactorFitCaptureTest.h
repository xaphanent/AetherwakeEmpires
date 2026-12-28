#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "SRReactorFitCaptureTest.generated.h"

class ACameraActor;
class APlayerController;
class AStaticMeshActor;
class UStaticMeshComponent;

/**
 * Placement check and capture for Biome_Reactor inside the empty Station_ReactorRoomShell
 * (800 x 800 x 400).
 *
 * Start with -SRReactorFitCapture on L_AssetImportTest with the renderer on.
 * The harness spawns both imported meshes in a clear part of the map, measures
 * bounds, room overlap, wall and ceiling clearance, and light clearance, then
 * takes outside and inside screenshots in Saved/ReactorFitShots.
 */
UCLASS()
class AETHERWAKEEMPIRES_API ASRReactorFitCaptureTest : public AActor
{
	GENERATED_BODY()

public:
	ASRReactorFitCaptureTest();

	virtual void Tick(float DeltaSeconds) override;

private:
	struct FShot
	{
		FString Name;
		FVector Position = FVector::ZeroVector;
		FVector Target = FVector::ZeroVector;
		float Fov = 90.0f;
		bool bHideRoom = false;
	};

	void SetupScene();
	void RunMeasurements();
	void RunScan();
	bool EvaluatePlacement(const FVector& Offset, float Scale, float& OutMinMargin, float& OutWallMargin,
		float& OutCeilMargin, float& OutOuterMargin, float& OutLightMargin, FString& OutFail);
	void BuildShots();
	void SetupCamera(const FShot& Shot);
	void Finish();
	APlayerController* GetPC() const;
	UStaticMeshComponent* GetRoomComponent() const;
	UStaticMeshComponent* GetReactorComponent() const;
	bool TraceRoom(const FVector& Start, const FVector& End, FHitResult& OutHit) const;
	void Check(bool bCondition, const FString& Step, const FString& Detail);

	UPROPERTY()
	TObjectPtr<AStaticMeshActor> RoomActor;

	UPROPERTY()
	TObjectPtr<AStaticMeshActor> ReactorActor;

	UPROPERTY()
	TArray<TObjectPtr<AActor>> LightActors;

	UPROPERTY()
	TObjectPtr<ACameraActor> CaptureCamera;

	FVector BaseLocation = FVector(50000.0, 15000.0, 0.0);
	float ReactorScale = 1.0f;
	FVector ReactorOffset = FVector::ZeroVector;
	TArray<FVector> LightPositions;

	TArray<FShot> Shots;
	TArray<FString> Results;
	int32 ShotIndex = 0;
	int32 ShotPhase = 0;
	int32 Checks = 0;
	int32 Failures = 0;
	float PhaseTime = 0.0f;
	float TotalTime = 0.0f;
	float ShotRequestTime = 0.0f;
	bool bSetupDone = false;
	bool bFinished = false;
	bool bRoomOnly = false;
	bool bScan = false;
};
