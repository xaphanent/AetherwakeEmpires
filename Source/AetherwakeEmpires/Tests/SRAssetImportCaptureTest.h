#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "SRAssetImportCaptureTest.generated.h"

class ACameraActor;
class APlayerController;

/**
 * Asset import test map capture.
 *
 * Starts with -SRAssetImportCapture on L_AssetImportTest with the renderer on.
 * Walks fixed cameras over the rescaled and rebuilt asset rows, requests one
 * screenshot per view in Saved/AssetImportShots, and writes an audit report
 * with bounds, material slots, collision hull counts, and top-trace heights.
 */
UCLASS()
class AETHERWAKEEMPIRES_API ASRAssetImportCaptureTest : public AActor
{
	GENERATED_BODY()

public:
	ASRAssetImportCaptureTest();

	virtual void Tick(float DeltaSeconds) override;

private:
	struct FShot
	{
		FString Name;
		FVector Focus = FVector::ZeroVector;
		FVector Offset = FVector::ZeroVector;
		float Fov = 50.0f;
		bool bCollisionOverlay = false;
		FString RowPrefix;
	};

	void BuildShots();
	void AuditActors();
	void WriteAuditReport();
	void SetupCamera(const FVector& Focus, const FVector& Offset, float Fov);
	void Finish();
	APlayerController* GetPC() const;
	void AddRowShot(const FString& Name, const TArray<FString>& Labels, bool bCollisionOverlay,
		const FString& RowPrefix = FString());
	void AddActorShot(const FString& Name, const FString& Label);
	void AddRowCollisionShot(const FString& Name, const TArray<FString>& Labels,
		const FString& RowPrefix = FString());
	void SetRowIsolation(const FString& RowPrefix);
	void HideEditorIcons();

	TArray<FShot> Shots;
	UPROPERTY()
	TObjectPtr<ACameraActor> CaptureCamera;

	TMap<FString, TWeakObjectPtr<AActor>> ActorsByLabel;

	int32 ShotIndex = 0;
	int32 ShotPhase = 0;
	float PhaseTime = 0.0f;
	float TotalTime = 0.0f;
	float ShotRequestTime = 0.0f;
	bool bCollisionOn = false;
	bool bSetupDone = false;
	bool bFinished = false;
	int32 AuditFailures = 0;
	TArray<FString> AuditReport;
	/** Planned Row_<name>s overview shot names, one per actor row. */
	TArray<FString> RowOverviewShots;
	/** Row overview PNG names missing from the plan or from disk after capture. */
	TArray<FString> MissingRowShots;
};
