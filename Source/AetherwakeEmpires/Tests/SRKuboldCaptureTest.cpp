#include "Tests/SRKuboldCaptureTest.h"

#include "Animation/AnimSequence.h"
#include "Camera/CameraActor.h"
#include "Camera/CameraComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Dom/JsonObject.h"
#include "Engine/SkeletalMesh.h"
#include "Animation/Skeleton.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformMisc.h"
#include "Kismet/GameplayStatics.h"
#include "Kismet/KismetSystemLibrary.h"
#include "Misc/FileHelper.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "ReferenceSkeleton.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "UnrealClient.h"
#include "AetherwakeEmpires.h"

namespace
{
	const int32 KuboldSampleCount = 6;
	const TCHAR* ViewNames[] = { TEXT("Front"), TEXT("FrontLeft"), TEXT("RightSide"), TEXT("BackRight") };
	const int32 ViewCount = 4;
}

ASRKuboldCaptureTest::ASRKuboldCaptureTest()
{
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.TickInterval = 0.0f;

	SkelComp = CreateDefaultSubobject<USkeletalMeshComponent>(TEXT("KuboldSkel"));
	RootComponent = SkelComp;
	SkelComp->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	SkelComp->SetGenerateOverlapEvents(false);
	SkelComp->VisibilityBasedAnimTickOption = EVisibilityBasedAnimTickOption::AlwaysTickPoseAndRefreshBones;

	RifleComp = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("KuboldRifle"));
	RifleComp->SetupAttachment(SkelComp);
	RifleComp->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	RifleComp->SetGenerateOverlapEvents(false);
}

void ASRKuboldCaptureTest::LogLine(const FString& Line)
{
	Lines.Add(Line);
	UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[KuboldCapture] %s"), *Line);
}

bool ASRKuboldCaptureTest::Init()
{
	UWorld* World = GetWorld();
	APlayerController* PC = World ? World->GetFirstPlayerController() : nullptr;
	if (!PC)
	{
		return false;
	}
	if (!GEngine || !GEngine->GameViewport)
	{
		return false;
	}

	const FString ManifestPath = FPaths::ProjectSavedDir() / TEXT("KuboldTest/kubold_test_manifest.json");
	FString JsonText;
	if (!FFileHelper::LoadFileToString(JsonText, *ManifestPath))
	{
		LogLine(FString::Printf(TEXT("FAIL could not read %s"), *ManifestPath));
		Finish();
		return false;
	}
	TSharedPtr<FJsonObject> Root;
	if (!FJsonSerializer::Deserialize(TJsonReaderFactory<TCHAR>::Create(JsonText), Root) || !Root.IsValid())
	{
		LogLine(TEXT("FAIL could not parse the manifest"));
		Finish();
		return false;
	}

	const FString MeshPath = Root->GetStringField(TEXT("mesh"));
	const FString SkeletonPath = Root->GetStringField(TEXT("skeleton"));
	CharacterHeight = Root->HasField(TEXT("mesh_height_cm")) ? static_cast<float>(Root->GetNumberField(TEXT("mesh_height_cm"))) : 0.0f;
	USkeletalMesh* Mesh = LoadObject<USkeletalMesh>(nullptr, *(MeshPath + TEXT(".") + FPackageName::GetShortName(MeshPath)));
	if (!Mesh)
	{
		LogLine(FString::Printf(TEXT("FAIL could not load Kubold mesh %s"), *MeshPath));
		Finish();
		return false;
	}
	const bool bMeters = CharacterHeight > 0.1f && CharacterHeight < 25.0f;
	const float MeshScale = (bMeters ? 100.0f : 1.0f) * ((CharacterHeight > 0.1f && !bMeters) ? (185.0f / FMath::Max(CharacterHeight, 1.0f)) : 1.0f);
	LogLine(FString::Printf(TEXT("mesh %s (bounds height %.1f) scale %.3f -> character %.0f cm"), *MeshPath, CharacterHeight, MeshScale, CharacterHeight * MeshScale));

	SkelComp->SetSkeletalMesh(Mesh);
	SetActorScale3D(FVector(MeshScale));

	// Standing spot: near where the player pawn starts. Hide the pawn and its attachments.
	FVector Origin = FVector::ZeroVector;
	if (APawn* Pawn = PC->GetPawn())
	{
		Origin = Pawn->GetActorLocation();
		Pawn->SetActorHiddenInGame(true);
		TArray<AActor*> Attached;
		Pawn->GetAttachedActors(Attached);
		for (AActor* Child : Attached)
		{
			if (Child)
			{
				Child->SetActorHiddenInGame(true);
			}
		}
	}
	// Find an open floor spot near the pawn: a floor hit and no wall within 5.6 m at body and
	// camera height in 8 directions. The cover test map has blocks near the spawn point.
	{
		UWorld* W = GetWorld();
		const float RefZ = Origin.Z;
		auto Probe = [W, RefZ](float X, float Y, float& OutFloorZ) -> bool
		{
			FCollisionQueryParams Q(SCENE_QUERY_STAT(KuboldSpot), false);
			FHitResult FloorHit;
			if (!W->LineTraceSingleByChannel(FloorHit, FVector(X, Y, RefZ + 150.0f), FVector(X, Y, RefZ - 400.0f), ECC_Visibility, Q))
			{
				return false;
			}
			OutFloorZ = static_cast<float>(FloorHit.ImpactPoint.Z);
			if (OutFloorZ < RefZ - 150.0f || OutFloorZ > RefZ + 50.0f)
			{
				return false;
			}
			for (int32 A = 0; A < 8; ++A)
			{
				const float Angle = A * PI / 4.0f;
				const FVector Dir(FMath::Cos(Angle), FMath::Sin(Angle), 0.0f);
				for (int32 Level = 0; Level < 4; ++Level)
				{
					const float H = Level == 0 ? 35.0f : Level == 1 ? 100.0f : Level == 2 ? 165.0f : 225.0f;
					FHitResult Hit;
					const FVector From(X, Y, OutFloorZ + H);
					if (W->LineTraceSingleByChannel(Hit, From, From + Dir * 560.0f, ECC_Visibility, Q))
					{
						return false;
					}
				}
			}
			return true;
		};
		bool bFound = false;
		const float Radii[] = { 0.0f, 200.0f, 350.0f, 500.0f, 650.0f, 800.0f, 950.0f, 1100.0f };
		for (float Radius : Radii)
		{
			const int32 Steps = Radius <= 0.0f ? 1 : 16;
			for (int32 Step = 0; Step < Steps && !bFound; ++Step)
			{
				const float Angle = Step * 2.0f * PI / 16.0f;
				const float X = Origin.X + FMath::Cos(Angle) * Radius;
				const float Y = Origin.Y + FMath::Sin(Angle) * Radius;
				float FloorZ = 0.0f;
				if (Probe(X, Y, FloorZ))
				{
					Origin = FVector(X, Y, FloorZ + 92.0f);
					bFound = true;
					LogLine(FString::Printf(TEXT("open spot found %.0f cm from the spawn point at (%.0f, %.0f), floor Z %.1f"), Radius, X, Y, FloorZ));
				}
			}
			if (bFound)
			{
				break;
			}
		}
		if (!bFound)
		{
			LogLine(TEXT("no open spot found; using the spawn point"));
		}
	}
	// Facing from the reference pose: left = LeftHand - RightHand, forward = up x left.
	Forward = FVector::ForwardVector;
	{
		const FReferenceSkeleton& Ref = Mesh->GetRefSkeleton();
		const TArray<FTransform>& Pose = Ref.GetRefBonePose();
		auto GlobalOf = [&Ref, &Pose](int32 Index) -> FVector
		{
			FTransform T = Pose[Index];
			for (int32 Parent = Ref.GetParentIndex(Index); Parent != INDEX_NONE; Parent = Ref.GetParentIndex(Parent))
			{
				T = T * Pose[Parent];
			}
			return T.GetLocation();
		};
		const int32 LeftIndex = Ref.FindBoneIndex(FName(TEXT("LeftHand")));
		const int32 RightIndex = Ref.FindBoneIndex(FName(TEXT("RightHand")));
		if (LeftIndex != INDEX_NONE && RightIndex != INDEX_NONE)
		{
			FVector Side = GlobalOf(LeftIndex) - GlobalOf(RightIndex);
			Side.Z = 0.0f;
			if (!Side.Normalize())
			{
				Side = FVector::LeftVector;
			}
			Forward = FVector::CrossProduct(FVector::UpVector, Side).GetSafeNormal();
		}
	}
	Right = FVector::CrossProduct(FVector::UpVector, Forward).GetSafeNormal();
	LogLine(FString::Printf(TEXT("facing estimated from the reference pose: forward=(%.2f,%.2f,%.2f)"), Forward.X, Forward.Y, Forward.Z));
	SetActorRotation(FRotator::ZeroRotator);

	// Stand the character on the floor the pawn stands on (pawn capsule half height 92).
	const float FloorZ = Origin.Z - 92.0f;
	const FBoxSphereBounds LocalBounds = Mesh->GetBounds();
	const float FootOffset = (LocalBounds.BoxExtent.Z - LocalBounds.Origin.Z) * MeshScale;
	const FVector ActorLocation = Origin + FVector(0.0f, 0.0f, FloorZ + FootOffset - Origin.Z);
	SetActorLocation(ActorLocation);
	// The camera target follows the Hips bone; the floor is fixed.
	FloorLocation = FVector(Origin.X, Origin.Y, FloorZ);

	// Kubold rifle placeholder on the right prop bone.
	const TSharedPtr<FJsonObject>* RifleObject = nullptr;
	if (Root->TryGetObjectField(TEXT("rifle"), RifleObject) && RifleObject && (*RifleObject)->HasField(TEXT("path")))
	{
		const FString RiflePath = (*RifleObject)->GetStringField(TEXT("path"));
		UStaticMesh* RifleMesh = RiflePath.IsEmpty() ? nullptr
			: LoadObject<UStaticMesh>(nullptr, *(RiflePath + TEXT(".") + FPackageName::GetShortName(RiflePath)));
		// A re-skinned mesh has only the 52 main Kubold bones, so fall back to RightHand.
		const FName RifleBone = Mesh->GetRefSkeleton().FindBoneIndex(FName(TEXT("RightHandProp"))) != INDEX_NONE
			? FName(TEXT("RightHandProp")) : FName(TEXT("RightHand"));
		const bool bHasPropBone = Mesh->GetRefSkeleton().FindBoneIndex(RifleBone) != INDEX_NONE;
		if (RifleMesh && bHasPropBone)
		{
			RifleComp->SetStaticMesh(RifleMesh);
			RifleComp->AttachToComponent(SkelComp, FAttachmentTransformRules::KeepRelativeTransform, RifleBone);
			const float RifleScale = (*RifleObject)->HasField(TEXT("scale")) ? static_cast<float>((*RifleObject)->GetNumberField(TEXT("scale"))) : 1.0f;
			FVector RelLoc = FVector::ZeroVector;
			FRotator RelRot = FRotator::ZeroRotator;
			const TArray<TSharedPtr<FJsonValue>>* LocArray = nullptr;
			if ((*RifleObject)->TryGetArrayField(TEXT("rel_loc"), LocArray) && LocArray && LocArray->Num() == 3)
			{
				RelLoc = FVector((*LocArray)[0]->AsNumber(), (*LocArray)[1]->AsNumber(), (*LocArray)[2]->AsNumber());
			}
			const TArray<TSharedPtr<FJsonValue>>* RotArray = nullptr;
			if ((*RifleObject)->TryGetArrayField(TEXT("rel_rot"), RotArray) && RotArray && RotArray->Num() == 3)
			{
				RelRot = FRotator((*RotArray)[0]->AsNumber(), (*RotArray)[1]->AsNumber(), (*RotArray)[2]->AsNumber());
			}
			RifleComp->SetRelativeTransform(FTransform(RelRot, RelLoc, FVector(RifleScale)));
			const bool bLocked = (*RifleObject)->HasField(TEXT("rel_rot_locked")) && (*RifleObject)->GetBoolField(TEXT("rel_rot_locked"));
			LogLine(FString::Printf(TEXT("rifle %s on bone %s rel_loc=(%.1f,%.1f,%.1f) rel_rot=(%.1f,%.1f,%.1f) scale=%.3f locked=%d"),
				*RiflePath, *RifleBone.ToString(), RelLoc.X, RelLoc.Y, RelLoc.Z, RelRot.Pitch, RelRot.Yaw, RelRot.Roll, RifleScale, bLocked ? 1 : 0));
			RifleAutoAlign = !bLocked;
		}
		else
		{
			RifleComp->SetVisibility(false);
			LogLine(FString::Printf(TEXT("rifle not attached (mesh=%s, RightHandProp bone=%d)"), RifleMesh ? TEXT("yes") : TEXT("no"), bHasPropBone ? 1 : 0));
		}
	}
	else
	{
		RifleComp->SetVisibility(false);
		LogLine(TEXT("no rifle entry in the manifest"));
	}

	// Clips.
	const TArray<TSharedPtr<FJsonValue>>* ClipArray = nullptr;
	if (!Root->TryGetArrayField(TEXT("clips"), ClipArray) || !ClipArray)
	{
		LogLine(TEXT("FAIL manifest has no clips"));
		Finish();
		return false;
	}
	for (const TSharedPtr<FJsonValue>& Value : *ClipArray)
	{
		const TSharedPtr<FJsonObject> ClipObject = Value->AsObject();
		if (!ClipObject.IsValid())
		{
			continue;
		}
		FClip Clip;
		Clip.Name = ClipObject->GetStringField(TEXT("name"));
		Clip.Path = ClipObject->GetStringField(TEXT("path"));
		Clip.Duration = static_cast<float>(ClipObject->GetNumberField(TEXT("duration")));
		Clip.bLoop = ClipObject->HasField(TEXT("loop")) && ClipObject->GetBoolField(TEXT("loop"));
		UAnimSequence* Seq = LoadObject<UAnimSequence>(nullptr, *(Clip.Path + TEXT(".") + FPackageName::GetShortName(Clip.Path)));
		if (!Seq)
		{
			LogLine(FString::Printf(TEXT("FAIL could not load clip %s"), *Clip.Path));
			Finish();
			return false;
		}
		const float Length = static_cast<float>(Seq->GetPlayLength());
		if (Length > 0.05f)
		{
			Clip.Duration = Length;
		}
		Sequences.Add(Seq);
		Clips.Add(Clip);
		LogLine(FString::Printf(TEXT("clip %s: %s, %.3f s, %s, %d bones-track skeleton %s"), *Clip.Name, *Clip.Path, Clip.Duration,
			Clip.bLoop ? TEXT("loop") : TEXT("hold"), Seq->GetSkeleton() ? 1 : 0,
			Seq->GetSkeleton() ? *Seq->GetSkeleton()->GetPathName() : TEXT("none")));
	}
	// Align the rifle mesh: its length axis (+Y) along the right-hand to left-hand line of the
	// first clip at t=0 (the Kubold idle hold), up axis world up. The relative transform is
	// against the RightHandProp bone, so every other frame follows the bone.
	if (RifleAutoAlign && RifleComp->GetStaticMesh() && Sequences.Num() > 0)
	{
		SkelComp->PlayAnimation(Sequences[0], Clips[0].bLoop);
		SkelComp->SetPlayRate(0.0f);
		SkelComp->SetPosition(0.0f, false);
		SkelComp->TickAnimation(0.0f, false);
		SkelComp->RefreshBoneTransforms();
		const FName AlignBone = SkelComp->GetBoneIndex(FName(TEXT("RightHandProp"))) != INDEX_NONE ? FName(TEXT("RightHandProp")) : FName(TEXT("RightHand"));
		const FTransform Prop = SkelComp->GetSocketTransform(AlignBone, RTS_World);
		const FVector HandR = SkelComp->GetSocketLocation(FName(TEXT("RightHand")));
		const FVector HandL = SkelComp->GetSocketLocation(FName(TEXT("LeftHand")));
		const FVector Barrel = (HandL - HandR).GetSafeNormal();
		const FVector Side = FVector::CrossProduct(Barrel, FVector::UpVector).GetSafeNormal();
		const FQuat Desired = FRotationMatrix::MakeFromXY(Side, Barrel).ToQuat();
		const FQuat Relative = Prop.GetRotation().GetNormalized().Inverse() * Desired;
		RifleComp->SetRelativeRotation(Relative);
		const FRotator RelativeRot = Relative.Rotator();
		LogLine(FString::Printf(TEXT("rifle auto-align: barrel=(%.2f,%.2f,%.2f) hands %.1f cm apart, rel_rot=(%.1f,%.1f,%.1f)"),
			Barrel.X, Barrel.Y, Barrel.Z, FVector::Dist(HandR, HandL), RelativeRot.Pitch, RelativeRot.Yaw, RelativeRot.Roll));
	}
	LogLine(FString::Printf(TEXT("skeleton %s"), *SkeletonPath));

	// Shot list: clip x view x sample.
	ShotDir = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / TEXT("KuboldTest/Shots"));
	IFileManager::Get().MakeDirectory(*ShotDir, true);
	for (int32 ClipIndex = 0; ClipIndex < Clips.Num(); ++ClipIndex)
	{
		const FClip& Clip = Clips[ClipIndex];
		for (int32 Sample = 0; Sample < KuboldSampleCount; ++Sample)
		{
			const float U = Clip.bLoop ? static_cast<float>(Sample) / KuboldSampleCount : static_cast<float>(Sample) / (KuboldSampleCount - 1);
			for (int32 View = 0; View < ViewCount; ++View)
			{
				FShot Shot;
				Shot.Clip = ClipIndex;
				Shot.Time = Clip.Duration * U;
				Shot.View = View;
				Shot.File = ShotDir / FString::Printf(TEXT("%s_%s_%02d.png"), *Clip.Name, ViewNames[View], Sample);
				Shots.Add(Shot);
			}
		}
	}
	LogLine(FString::Printf(TEXT("shot list: %d clips, %d views, %d samples -> %d frames in %s"), Clips.Num(), ViewCount, KuboldSampleCount, Shots.Num(), *ShotDir));
	// Each frame takes about 0.3 s (pose, settle, capture). Give the list room plus a fixed margin.
	TimeoutSeconds = 120.0f + Shots.Num() * 0.9f;

	// Camera.
	FActorSpawnParameters CameraParams;
	CameraParams.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	Camera = World->SpawnActor<ACameraActor>(ACameraActor::StaticClass(), FTransform::Identity, CameraParams);
	if (Camera)
	{
		Camera->GetCameraComponent()->SetFieldOfView(50.0f);
		Camera->GetCameraComponent()->bConstrainAspectRatio = false;
		PC->SetViewTarget(Camera);
	}
	SkelComp->SetAnimationMode(EAnimationMode::AnimationSingleNode);
	return true;
}

void ASRKuboldCaptureTest::ApplyShot(int32 InShotIndex)
{
	const FShot& Shot = Shots[InShotIndex];
	UAnimSequence* Seq = Sequences.IsValidIndex(Shot.Clip) ? Sequences[Shot.Clip].Get() : nullptr;
	if (!Seq)
	{
		return;
	}
	const FClip& Clip = Clips[Shot.Clip];
	SkelComp->PlayAnimation(Seq, Clip.bLoop);
	SkelComp->SetPlayRate(0.0f);
	SkelComp->SetPosition(Shot.Time, false);
	SkelComp->TickAnimation(0.0f, false);
	SkelComp->RefreshBoneTransforms();
	PlaceCamera(Shot.View);
}

void ASRKuboldCaptureTest::PlaceCamera(int32 ViewIndex)
{
	if (!Camera)
	{
		return;
	}
	const FVector Hips = SkelComp->GetSocketLocation(FName(TEXT("Hips")));
	const FVector Center = Hips.IsNearlyZero() ? GetActorLocation() + FVector(0.0f, 0.0f, 50.0f) : Hips + FVector(0.0f, 0.0f, 22.0f);
	FVector Offset;
	// Distances for a 50 degree horizontal FOV at 16:9: a 185 cm character fills about 80 percent of the frame height.
	switch (ViewIndex)
	{
	case 0: Offset = Forward * 480.0f + FVector::UpVector * 60.0f; break;
	case 1: Offset = Forward * 370.0f - Right * 330.0f + FVector::UpVector * 105.0f; break;
	case 2: Offset = Forward * 45.0f + Right * 500.0f + FVector::UpVector * 50.0f; break;
	default: Offset = -Forward * 400.0f + Right * 320.0f + FVector::UpVector * 125.0f; break;
	}
	const FVector CameraLocation = Center + Offset;
	Camera->SetActorLocationAndRotation(CameraLocation, (Center - CameraLocation).Rotation());
}

void ASRKuboldCaptureTest::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	if (bFinished)
	{
		return;
	}
	TotalTime += DeltaSeconds;
	if (TotalTime > TimeoutSeconds)
	{
		LogLine(FString::Printf(TEXT("FAIL timed out after %.0f s"), TimeoutSeconds));
		Finish();
		return;
	}
	if (!bInitialized)
	{
		bInitialized = Init();
		WaitTime = 0.6f;
		return;
	}
	if (WaitTime > 0.0f)
	{
		WaitTime -= DeltaSeconds;
		return;
	}
	if (!bRequestPending)
	{
		if (ShotIndex >= Shots.Num())
		{
			Finish();
			return;
		}
		ApplyShot(ShotIndex);
		bRequestPending = true;
		WaitTime = 0.14f;
		return;
	}
	// Pose has settled: request the frame for the current shot.
	const FShot& Shot = Shots[ShotIndex];
	const FClip& Clip = Clips[Shot.Clip];
	const FVector Hips = SkelComp->GetSocketLocation(FName(TEXT("Hips")));
	const FVector HandR = SkelComp->GetSocketLocation(FName(TEXT("RightHand")));
	FScreenshotRequest::RequestScreenshot(Shot.File, false, false);
	LogLine(FString::Printf(TEXT("frame %s t=%.3f s (%s) view=%s hips=(%.1f,%.1f,%.1f) handR=(%.1f,%.1f,%.1f)"),
		*FPaths::GetCleanFilename(Shot.File), Shot.Time, *Clip.Name, ViewNames[Shot.View],
		Hips.X, Hips.Y, Hips.Z, HandR.X, HandR.Y, HandR.Z));
	bRequestPending = false;
	++ShotIndex;
	WaitTime = 0.14f;
}

void ASRKuboldCaptureTest::Finish()
{
	if (bFinished)
	{
		return;
	}
	bFinished = true;
	const int32 Requested = ShotIndex < Shots.Num() ? ShotIndex : Shots.Num();
	LogLine(FString::Printf(TEXT("RESULT: %d of %d frames processed"), Requested, Shots.Num()));
	const FString Path = FPaths::ProjectSavedDir() / TEXT("KuboldTest/kubold_capture_report.txt");
	FFileHelper::SaveStringToFile(FString::Join(Lines, TEXT("\n")) + TEXT("\n"), *Path);

	if (APlayerController* PC = UGameplayStatics::GetPlayerController(this, 0))
	{
		UKismetSystemLibrary::QuitGame(this, PC, EQuitPreference::Quit, false);
	}
	else
	{
		FPlatformMisc::RequestExit(false);
	}
}
