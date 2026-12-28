#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "SRKuboldCaptureTest.generated.h"

class ACameraActor;
class UAnimSequence;
class USkeletalMeshComponent;
class UStaticMeshComponent;

/**
 * Kubold Unity-skeleton screenshot capture. TEST ONLY.
 *
 * Plays each clip listed in Saved/KuboldTest/kubold_test_manifest.json on the Kubold demo
 * character mesh (Kubold Unity skeleton, /Game/KuboldTest) with the Kubold rifle
 * placeholder on its prop bone, and saves 6 frames per clip from 4 camera views to
 * Saved/KuboldTest/Shots/<clip>_<view>_<sample>.png (24 frames per clip). The time limit
 * grows with the shot list, so a full pack of clips still finishes.
 * The camera follows the Hips bone, so root motion inside a clip stays in frame.
 * Writes Saved/KuboldTest/kubold_capture_report.txt, then quits.
 *
 * Start the game with -SRKuboldCapture and the renderer on (Scripts/run_kubold_capture.ps1).
 * Nothing in the game uses these assets or this harness.
 */
UCLASS()
class AETHERWAKEEMPIRES_API ASRKuboldCaptureTest : public AActor
{
	GENERATED_BODY()

public:
	ASRKuboldCaptureTest();

	virtual void Tick(float DeltaSeconds) override;

protected:
	struct FClip
	{
		FString Name;
		FString Path;
		float Duration = 1.0f;
		bool bLoop = false;
	};

	struct FShot
	{
		int32 Clip = 0;
		float Time = 0.0f;
		int32 View = 0;
		FString File;
	};

	bool Init();
	void ApplyShot(int32 ShotIndex);
	void PlaceCamera(int32 ViewIndex);
	void Finish();
	void LogLine(const FString& Line);

	UPROPERTY()
	TObjectPtr<USkeletalMeshComponent> SkelComp;

	UPROPERTY()
	TObjectPtr<UStaticMeshComponent> RifleComp;

	UPROPERTY()
	TObjectPtr<ACameraActor> Camera;

	UPROPERTY()
	TArray<TObjectPtr<UAnimSequence>> Sequences;

	TArray<FClip> Clips;
	TArray<FShot> Shots;
	TArray<FString> Lines;
	FString ShotDir;
	FVector Forward = FVector::ForwardVector;
	FVector Right = FVector::RightVector;
	FVector FloorLocation = FVector::ZeroVector;
	float CharacterHeight = 185.0f;
	int32 ShotIndex = 0;
	float WaitTime = 0.0f;
	float TotalTime = 0.0f;
	float TimeoutSeconds = 300.0f;
	bool bInitialized = false;
	bool bRequestPending = false;
	bool bFinished = false;
	bool RifleAutoAlign = false;
};
