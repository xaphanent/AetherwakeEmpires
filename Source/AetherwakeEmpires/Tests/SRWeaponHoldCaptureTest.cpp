#include "Tests/SRWeaponHoldCaptureTest.h"

#include "Animation/SRArmIK.h"
#include "Tests/SRHeavyPistolClearance.h"
#include "Tests/SRTestInput.h"
#include "Tests/SRWeaponHandContact.h"
#include "Tests/SRWeaponTorsoGap.h"

#include "Camera/CameraActor.h"
#include "Camera/CameraComponent.h"
#include "AI/SREnemyCharacter.h"
#include "AI/SRUtilityBrainComponent.h"
#include "Animation/AnimInstance.h"
#include "Animation/AnimMontage.h"
#include "Animation/AnimSequence.h"
#include "Animation/Skeleton.h"
#include "Components/CapsuleComponent.h"
#include "Components/SceneComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Dom/JsonObject.h"
#include "Engine/SkeletalMesh.h"
#include "Cover/SRCoverActor.h"
#include "Cover/SRCoverComponent.h"
#include "Cover/SRCoverTypes.h"
#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/Controller.h"
#include "GameFramework/HUD.h"
#include "GameFramework/PlayerController.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformMisc.h"
#include "InputCoreTypes.h"
#include "Kismet/GameplayStatics.h"
#include "Kismet/KismetSystemLibrary.h"
#include "Materials/MaterialInstance.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"
#include "Materials/Material.h"
#include "Engine/Texture.h"
#include "Misc/App.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Player/SRMarineCharacter.h"
#include "Rendering/SkeletalMeshLODRenderData.h"
#include "Rendering/SkeletalMeshRenderData.h"
#include "Rendering/SkinWeightVertexBuffer.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Game/SRShootTarget.h"
#include "SRTunables.h"
#include "Weapons/SRWeaponAnimComponent.h"
#include "Weapons/SRWeaponMountHelper.h"
#include "Weapons/SRWeaponBase.h"
#include "Weapons/SRWeaponInventoryComponent.h"
#include "Weapons/SRRifle.h"
#include "AetherwakeEmpires.h"
#include "UnrealClient.h"

static constexpr int32 MaxTallLeanAttempts = 2;
static constexpr float TallLeanAttemptTime = 0.8f;
static constexpr float TallLeanRetryPause = 0.12f;
// Reference holds (Pistol, Shotgun and Sniper) need extra time after Idle or Sprint activates
// so both arm chains finish blending before the frame is taken and the hold is measured. Cap
// the wait so a missing pose cannot stall the capture.
static constexpr float ReferenceHoldSettleSeconds = 0.30f;
static constexpr float ReferenceHoldSettleMaxSeconds = 1.0f;
// Bound the idle settle and idle check gates for every family: a real idle hold failure must
// reach the checks and fail rather than wait for the run timeout.
static constexpr float IdleHoldFallbackSeconds = 1.0f;
// Fresh ticks plus this much time with the pose active before the idle and sprint checks sample
// the reference holds, so a slow frame cannot measure an arm blend on its first tick.
static constexpr float ReferenceCheckSettleSeconds = 0.12f;

ASRWeaponHoldCaptureTest::ASRWeaponHoldCaptureTest()
{
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.TickInterval = 0.0f;
}

void ASRWeaponHoldCaptureTest::BeginPlay()
{
	Super::BeginPlay();
	Results.Reset();
	// Headless mode (-SRWeaponHoldHeadless, or no renderer at all): the checks run without
	// screenshots. Screenshot requests never finish with the null RHI, so they are skipped.
	bHeadless = FParse::Param(FCommandLine::Get(), TEXT("SRWeaponHoldHeadless")) || !FApp::CanEverRender();
	bForceLeanRetry = FParse::Param(FCommandLine::Get(), TEXT("SRWeaponHoldForceLeanRetry"));
	bForcePostTapDrop = FParse::Param(FCommandLine::Get(), TEXT("SRWeaponHoldForcePostTapDrop"));
	UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[WeaponHoldCapture] starting live held-weapon pose capture%s%s%s."),
		bHeadless ? TEXT(" (headless, screenshots skipped)") : TEXT(""),
		bForceLeanRetry ? TEXT(" (forced first tall-cover lean drop for retry check)") : TEXT(""),
		bForcePostTapDrop ? TEXT(" (forced tall-cover lean drop after the trigger tap for post-tap retry check)") : TEXT(""));
}

void ASRWeaponHoldCaptureTest::BeginPhase(EPhase NewPhase, float Duration, bool bResetBodyPose)
{
	Phase = NewPhase;
	PhaseTime = 0.0f;
	PhaseDuration = Duration;
	bPhaseActed = false;
	bShotRequested = false;
	if (bResetBodyPose)
	{
		bBodyPoseSampled = false;
		BodyPoseStart = FVector::ZeroVector;
	}
}

const ASRWeaponBase* ASRWeaponHoldCaptureTest::GetWeapon() const
{
	return Marine.IsValid() ? Marine->GetEquippedWeapon() : nullptr;
}

const USRWeaponAnimComponent* ASRWeaponHoldCaptureTest::GetWeaponAnim() const
{
	const ASRWeaponBase* Current = GetWeapon();
	return Current ? Current->GetWeaponAnim() : nullptr;
}

void ASRWeaponHoldCaptureTest::SetupCamera(const FVector& Focus, const FVector& Offset, float Fov)
{
	UWorld* World = GetWorld();
	if (!World)
	{
		return;
	}
	const FVector CameraPos = Focus + Offset;
	if (!CaptureCamera)
	{
		FActorSpawnParameters Params;
		Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
		CaptureCamera = World->SpawnActor<ACameraActor>(ACameraActor::StaticClass(),
			FTransform((Focus - CameraPos).Rotation(), CameraPos), Params);
		if (CaptureCamera)
		{
			CaptureCamera->GetCameraComponent()->SetFieldOfView(Fov);
			if (APlayerController* PC = GetPC())
			{
				PC->SetViewTarget(CaptureCamera);
			}
		}
		return;
	}
	CaptureCamera->SetActorLocationAndRotation(CameraPos, (Focus - CameraPos).Rotation());
	CaptureCamera->GetCameraComponent()->SetFieldOfView(Fov);
	if (APlayerController* PC = GetPC())
	{
		PC->SetViewTarget(CaptureCamera);
	}
}

bool ASRWeaponHoldCaptureTest::UsesCoverCamera() const
{
	return Phase == EPhase::HighApproach || Phase == EPhase::HighSettle || Phase == EPhase::HighShotWait
		|| Phase == EPhase::ExitHighWait || Phase == EPhase::LowApproach || Phase == EPhase::LowSettle
		|| Phase == EPhase::LowShotWait || Phase == EPhase::ExitLowWait
		|| Phase == EPhase::TallApproach || Phase == EPhase::TallSettle || Phase == EPhase::TallShotWait
		|| Phase == EPhase::TallLeanOut || Phase == EPhase::TallLeanRetry || Phase == EPhase::TallLeanShotWait || Phase == EPhase::ExitTallWait;
}

void ASRWeaponHoldCaptureTest::UpdateCamera()
{
	if (!Marine.IsValid())
	{
		return;
	}
	const bool bHeavy = ArmorTag == TEXT("Heavy");
	// Front view of the idle hold, so the across-body angle of the weapon reads clearly.
	if (Phase == EPhase::IdleFrontShotWait)
	{
		const FVector Forward = Marine->GetActorForwardVector().GetSafeNormal2D();
		const FVector Focus = Marine->GetActorLocation() + FVector(0.0f, 0.0f, -4.0f);
		// Heavy armor is taller and wider: pull the camera back so the full helmet and the
		// held weapon stay in the frame. The Heavy pistol holds across the chest plate, so
		// offset the front camera slightly toward the weapon-hand side to show the right hand
		// and pistol from the front without going around to the side.
		const bool bHeavyPistol = bHeavy && FamilyName == TEXT("Pistol");
		const FVector Right = Marine->GetActorRightVector().GetSafeNormal2D();
		const float FrontDistance = bHeavy && !bHeavyPistol ? 450.0f : 350.0f;
		const float SideOffset = bHeavyPistol ? 200.0f : 0.0f;
		SetupCamera(Focus, Forward * FrontDistance + Right * SideOffset + FVector(0.0f, 0.0f, 48.0f), 55.0f);
		return;
	}
	// Right-side view of the idle hold, from the weapon-hand side, so the hands on the
	// weapon and the gap between the weapon and the torso read clearly.
	if (Phase == EPhase::IdleSideShotWait)
	{
		const FVector Forward = Marine->GetActorForwardVector().GetSafeNormal2D();
		const FVector Right = Marine->GetActorRightVector().GetSafeNormal2D();
		const FVector Focus = Marine->GetActorLocation() + FVector(0.0f, 0.0f, -4.0f);
		SetupCamera(Focus, Right * 430.0f + Forward * 120.0f + FVector(0.0f, 0.0f, 48.0f), 55.0f);
		return;
	}
	// Look at the right side of the Marine, where the weapon mounts. In cover the camera
	// stays just west of the cover face so the cover does not hide the held weapon.
	const bool bRimCameraPhase = Phase == EPhase::HighApproach || Phase == EPhase::HighSettle
		|| Phase == EPhase::HighShotWait || Phase == EPhase::ExitHighWait
		|| Phase == EPhase::TallApproach || Phase == EPhase::TallSettle
		|| Phase == EPhase::TallShotWait || Phase == EPhase::TallLeanOut || Phase == EPhase::TallLeanRetry
		|| Phase == EPhase::TallLeanShotWait || Phase == EPhase::ExitTallWait;
	const FVector Focus = Marine->GetActorLocation() + FVector(0.0f, 0.0f, bRimCameraPhase ? 14.0f : -4.0f);
	// Keep the wall camera near the rim height. From higher up the low-ready weapon projects
	// onto the cover top and reads as crossing it; near the rim the gap shows. Low cover looks
	// down from higher up so the crouched body is visible. Pull the Heavy idle camera back so
	// the full Heavy helmet stays in the frame.
	const bool bHeavyIdle = bHeavy && Phase == EPhase::IdleShotWait;
	const FVector Offset = bRimCameraPhase ? FVector(20.0f, 340.0f, 85.0f)
		: (UsesCoverCamera() ? FVector(20.0f, 340.0f, 140.0f)
			: (bHeavyIdle ? FVector(220.0f, 370.0f, 56.0f) : FVector(180.0f, 300.0f, 48.0f)));
	SetupCamera(Focus, Offset, bRimCameraPhase ? 60.0f : 55.0f);
}

FString ASRWeaponHoldCaptureTest::ShotPath(const FString& FileName) const
{
	return FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / FileName);
}

void ASRWeaponHoldCaptureTest::RequestShot(const FString& FileName)
{
	if (bShotRequested)
	{
		return;
	}
	bShotRequested = true;
	ShotFile = FileName;
	ShotRequestTime = TotalTime;
	if (bHeadless)
	{
		// No renderer: skip the screenshot request so the wait phases complete at once.
		bShotHasViewport = false;
		return;
	}
	bShotHasViewport = GEngine && GEngine->GameViewport;
	if (!bShotHasViewport)
	{
		return;
	}
	const FString Path = ShotPath(FileName);
	// Remove a frame left by an earlier run so the wait below only accepts the file of this request.
	IFileManager::Get().Delete(*Path, false, true, true);
	FScreenshotRequest::RequestScreenshot(Path, false, false);
	UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[WeaponHoldCapture] frame requested at %.2f s to %s"),
		TotalTime, *Path);
}

bool ASRWeaponHoldCaptureTest::ShotFileOnDisk(const FString& FileName) const
{
	// A frame counts only when the PNG is fully written: the file can exist while it is still empty.
	return IFileManager::Get().FileSize(*ShotPath(FileName)) > 0;
}

bool ASRWeaponHoldCaptureTest::ShotFinished() const
{
	if (!bShotRequested)
	{
		return false;
	}
	if (bHeadless)
	{
		return true;
	}
	if (bShotHasViewport && FScreenshotRequest::IsScreenshotRequested())
	{
		return false;
	}
	if (!bShotHasViewport || ShotFileOnDisk(ShotFile))
	{
		return true;
	}
	// FScreenshotRequest::IsScreenshotRequested() clears when the engine takes the frame, but the
	// PNG file lands after that. In the sprint checks the check ran first and read frame=no while
	// the PNG was written a moment later. Wait for the complete PNG file, with a cap so a missing
	// file still reports frame=no instead of stalling the capture.
	constexpr float ScreenshotFileWaitSeconds = 3.0f;
	return TotalTime - ShotRequestTime >= ScreenshotFileWaitSeconds;
}

FVector ASRWeaponHoldCaptureTest::BodyBoneSignature() const
{
	FVector Sum = FVector::ZeroVector;
	const ASRMarineCharacter* Current = Marine.Get();
	const USkeletalMeshComponent* Mesh = Current ? Current->GetMesh() : nullptr;
	if (!Mesh)
	{
		return Sum;
	}
	static const FName BoneNames[] = {
		FName(TEXT("hand_r")), FName(TEXT("lowerarm_r")), FName(TEXT("hand_l")),
		FName(TEXT("thigh_r")), FName(TEXT("foot_r")), FName(TEXT("thigh_l")), FName(TEXT("foot_l"))
	};
	for (const FName& Bone : BoneNames)
	{
		if (Mesh->GetBoneIndex(Bone) != INDEX_NONE)
		{
			Sum += Mesh->GetBoneLocation(Bone, EBoneSpaces::ComponentSpace);
		}
	}
	return Sum;
}

FString ASRWeaponHoldCaptureTest::BodyAnimationDetail(const FString& ExpectedState) const
{
	if (!Marine.IsValid())
	{
		return TEXT("body=no-marine");
	}
	const USkeletalMeshComponent* Mesh = Marine->GetMesh();
	const USkeletalMesh* SkinnedMesh = Mesh ? Mesh->GetSkeletalMeshAsset() : nullptr;
	const UAnimMontage* Montage = Marine->GetActiveBodyAnimationMontage();
	const UAnimSequence* Sequence = Montage ? Cast<UAnimSequence>(Montage->GetFirstAnimReference()) : nullptr;
	const FString ExpectedMontage = FString::Printf(TEXT("AM_%s_%s"), *ExpectedState, *FamilyName);
	return FString::Printf(
		TEXT("bodyState=%s bodyMontage=%s expected=%s bodyFamily=%s playing=%d pos=%.2f/%.2f rate=%.2f changes=%d seq=%s skeletonMatch=%d"),
		*Marine->GetBodyAnimationStateName(), *Marine->GetActiveBodyAnimationName(),
		*ExpectedMontage, *Marine->GetBodyAnimationFamilyName(),
		Marine->IsBodyAnimationPlaying() ? 1 : 0, Marine->GetBodyAnimationPosition(),
		Marine->GetBodyAnimationLength(), Marine->GetBodyAnimationPlayRate(),
		Marine->GetBodyAnimationChangeCount(), Sequence ? *Sequence->GetName() : TEXT("none"),
		(Montage && SkinnedMesh && Montage->GetSkeleton() == SkinnedMesh->GetSkeleton()) ? 1 : 0);
}

bool ASRWeaponHoldCaptureTest::IsBodyStateActive(const FString& ExpectedState) const
{
	if (!Marine.IsValid())
	{
		return false;
	}
	const USkeletalMeshComponent* Mesh = Marine->GetMesh();
	const USkeletalMesh* SkinnedMesh = Mesh ? Mesh->GetSkeletalMeshAsset() : nullptr;
	const USkeleton* MeshSkeleton = SkinnedMesh ? SkinnedMesh->GetSkeleton() : nullptr;
	const UAnimMontage* Montage = Marine->GetActiveBodyAnimationMontage();
	const UAnimSequence* Sequence = Montage ? Cast<UAnimSequence>(Montage->GetFirstAnimReference()) : nullptr;
	const FString ExpectedMontage = FString::Printf(TEXT("AM_%s_%s"), *ExpectedState, *FamilyName);
	return MeshSkeleton && Montage && Sequence
		&& Marine->GetActiveBodyAnimationName() == ExpectedMontage
		&& Marine->GetBodyAnimationStateName() == ExpectedState
		&& Marine->GetBodyAnimationFamilyName() == FamilyName
		&& Montage->GetSkeleton() == MeshSkeleton
		&& Sequence->GetSkeleton() == MeshSkeleton
		&& Montage->SlotAnimTracks.Num() > 0
		&& Montage->GetPlayLength() > 0.05f
		&& Sequence->GetPlayLength() > 0.05f
		&& Marine->IsBodyAnimationPlaying()
		&& Marine->GetBodyAnimationPlayRate() > 0.1f;
}

static int32 CountFingerBones(const USkeletalMesh* Mesh)
{
	if (!Mesh)
	{
		return 0;
	}
	const FReferenceSkeleton& RefSkeleton = Mesh->GetRefSkeleton();
	static const TCHAR* FingerNames[] = { TEXT("thumb"), TEXT("index"), TEXT("middle"), TEXT("ring"), TEXT("pinky") };
	static const TCHAR* SideNames[] = { TEXT("l"), TEXT("r") };
	int32 Count = 0;
	for (const TCHAR* Side : SideNames)
	{
		for (const TCHAR* Finger : FingerNames)
		{
			for (int32 Segment = 1; Segment <= 3; ++Segment)
			{
				const FName BoneName(*FString::Printf(TEXT("%s_0%d_%s"), Finger, Segment, Side));
				if (RefSkeleton.FindBoneIndex(BoneName) != INDEX_NONE)
				{
					++Count;
				}
			}
		}
	}
	return Count;
}

// A finger bone counts as weighted when its summed skin weight is at least half a vertex.
static constexpr float MinWeightedFingerBoneWeight = 0.5f;

// The 30 shared finger bones in a fixed order: thumb, index, middle, ring and pinky, three
// bones each, left hand then right hand. Every rig in the shared enemy skeleton has all 30;
// a rig whose source mesh has no geometry for a digit gets unweighted placeholder bones from
// normalize_shared_skeleton.js.
static void GetSharedFingerBoneNames(TArray<FString>& OutNames)
{
	static const TCHAR* FingerNames[] = { TEXT("thumb"), TEXT("index"), TEXT("middle"), TEXT("ring"), TEXT("pinky") };
	static const TCHAR* SideNames[] = { TEXT("l"), TEXT("r") };
	OutNames.Reset(30);
	for (const TCHAR* Side : SideNames)
	{
		for (const TCHAR* Finger : FingerNames)
		{
			for (int32 Segment = 1; Segment <= 3; ++Segment)
			{
				OutNames.Add(FString::Printf(TEXT("%s_0%d_%s"), Finger, Segment, Side));
			}
		}
	}
}

// Sums the skin weight of each shared finger bone on the imported mesh (same order as
// GetSharedFingerBoneNames). Weight bone indices address the owning render section's BoneMap
// (see GetTypedSkinnedVertexPosition in SkinnedMeshComponent.cpp), and BoneMap maps them to
// the mesh reference skeleton. A placeholder bone has no weight at all.
static void SumSharedFingerBoneWeights(const USkeletalMesh* Mesh, TArray<float>& OutWeights)
{
	TArray<FString> FingerNames;
	GetSharedFingerBoneNames(FingerNames);
	OutWeights.Init(0.0f, FingerNames.Num());
	if (!Mesh)
	{
		return;
	}
	const FReferenceSkeleton& RefSkeleton = Mesh->GetRefSkeleton();
	TArray<float> BoneWeight;
	BoneWeight.Init(0.0f, RefSkeleton.GetNum());
	const FSkeletalMeshRenderData* RenderData = Mesh->GetResourceForRendering();
	const FSkeletalMeshLODRenderData* LOD = (RenderData && RenderData->LODRenderData.Num() > 0)
		? &RenderData->LODRenderData[0] : nullptr;
	const FSkinWeightVertexBuffer* Weights = LOD ? LOD->GetSkinWeightVertexBuffer() : nullptr;
	if (Weights)
	{
		const int32 MaxInfluences = Weights->GetMaxBoneInfluences();
		const uint32 NumVertices = Weights->GetNumVertices();
		for (const FSkelMeshRenderSection& Section : LOD->RenderSections)
		{
			const uint32 FirstVertex = static_cast<uint32>(Section.GetVertexBufferIndex());
			const uint32 LastVertex = FMath::Min<uint32>(FirstVertex + Section.NumVertices, NumVertices);
			for (uint32 VertexIndex = FirstVertex; VertexIndex < LastVertex; ++VertexIndex)
			{
				for (int32 Influence = 0; Influence < MaxInfluences; ++Influence)
				{
					const uint16 Weight = Weights->GetBoneWeight(VertexIndex, Influence);
					if (Weight == 0)
					{
						continue;
					}
					const uint32 LocalBone = Weights->GetBoneIndex(VertexIndex, Influence);
					if (!Section.BoneMap.IsValidIndex(LocalBone))
					{
						continue;
					}
					const int32 RefBone = Section.BoneMap[LocalBone];
					if (BoneWeight.IsValidIndex(RefBone))
					{
						BoneWeight[RefBone] += static_cast<float>(Weight) / 65535.0f;
					}
				}
			}
		}
	}
	for (int32 Index = 0; Index < FingerNames.Num(); ++Index)
	{
		const int32 BoneIndex = RefSkeleton.FindBoneIndex(FName(*FingerNames[Index]));
		if (RefSkeleton.IsValidIndex(BoneIndex))
		{
			OutWeights[Index] = BoneWeight[BoneIndex];
		}
	}
}

bool ASRWeaponHoldCaptureTest::CheckAllBodyMontageAssets(FString& OutDetail) const
{
	const USkeletalMeshComponent* Mesh = Marine.IsValid() ? Marine->GetMesh() : nullptr;
	const USkeletalMesh* SkinnedMesh = Mesh ? Mesh->GetSkeletalMeshAsset() : nullptr;
	const USkeleton* MeshSkeleton = SkinnedMesh ? SkinnedMesh->GetSkeleton() : nullptr;
	const int32 MarineFingerBones = CountFingerBones(SkinnedMesh);
	const TCHAR* States[] = { TEXT("Idle"), TEXT("Walk"), TEXT("Run"), TEXT("Sprint"), TEXT("CoverCrouching") };
	const TCHAR* Families[] = { TEXT("Rifle"), TEXT("Shotgun"), TEXT("Sniper"), TEXT("Pistol") };
	int32 Loaded = 0;
	FString Missing;
	for (const TCHAR* State : States)
	{
		for (const TCHAR* Family : Families)
		{
			const FString MontageName = FString::Printf(TEXT("AM_%s_%s"), State, Family);
			const FString Path = FString::Printf(TEXT("/Game/Animations/Marine/%s.%s"), *MontageName, *MontageName);
			const UAnimMontage* Montage = LoadObject<UAnimMontage>(nullptr, *Path);
			const UAnimSequence* Sequence = Montage ? Cast<UAnimSequence>(Montage->GetFirstAnimReference()) : nullptr;
			if (MeshSkeleton && Montage && Sequence && Montage->GetSkeleton() == MeshSkeleton
				&& Montage->SlotAnimTracks.Num() > 0 && Montage->GetPlayLength() > 0.05f
				&& Sequence->GetPlayLength() > 0.05f)
			{
				++Loaded;
			}
			else
			{
				Missing += MontageName + TEXT(" ");
			}
		}
	}
	OutDetail = FString::Printf(TEXT("loaded=%d/20 skeleton=%s fingerBones=%d/30 missing=[%s]"), Loaded,
		MeshSkeleton ? *MeshSkeleton->GetName() : TEXT("none"), MarineFingerBones, *Missing.TrimEnd());
	return Loaded == 20 && MarineFingerBones == 30 && Missing.IsEmpty();
}

bool ASRWeaponHoldCaptureTest::CheckAllWeaponModels(FString& OutDetail) const
{
	const TArray<FSRWeaponDefinition>& Weapons = SRWeaponCatalog::GetWeapons();
	int32 Loaded = 0;
	int32 LongAxisOk = 0;
	FString Missing;
	for (const FSRWeaponDefinition& Def : Weapons)
	{
		const FString Path = SRWeaponCatalog::GetWeaponMeshPath(Def.WeaponId);
		const UStaticMesh* Mesh = LoadObject<UStaticMesh>(nullptr, *Path);
		if (!Mesh)
		{
			Missing += Def.WeaponId.ToString() + TEXT(" ");
			continue;
		}
		++Loaded;
		const FVector Extent = Mesh->GetBounds().BoxExtent;
		if (Extent.X >= Extent.Y && Extent.X >= Extent.Z)
		{
			++LongAxisOk;
		}
	}
	OutDetail = FString::Printf(TEXT("loaded=%d/12 barrelAxisX=%d/12 missing=[%s]"),
		Loaded, LongAxisOk, *Missing.TrimEnd());
	return Loaded == Weapons.Num() && LongAxisOk == Weapons.Num();
}

struct FEnemyRigMaterialPair
{
	const TCHAR* RigName;
	const TCHAR* StaticMeshPath;
};

static const FEnemyRigMaterialPair GEnemyRigMaterialPairs[] = {
	{ TEXT("SK_Chr_AlienRobot_Trooper"), TEXT("/Game/Characters/AlienRobots/SM_Chr_AlienRobot_Trooper.SM_Chr_AlienRobot_Trooper") },
	{ TEXT("SK_Chr_AlienRobot_Marksman"), TEXT("/Game/Characters/AlienRobots/SM_Chr_AlienRobot_Marksman.SM_Chr_AlienRobot_Marksman") },
	{ TEXT("SK_Chr_AlienRobot_Heavy"), TEXT("/Game/Characters/AlienRobots/SM_Chr_AlienRobot_Heavy.SM_Chr_AlienRobot_Heavy") },
	{ TEXT("SK_Chr_AlienRobot_Miniboss"), TEXT("/Game/Characters/AlienRobots/SM_Chr_AlienRobot_MiniBoss.SM_Chr_AlienRobot_MiniBoss") },
	{ TEXT("SK_Chr_AlienRobot_Boss"), TEXT("/Game/Characters/AlienRobots/SM_Chr_AlienRobot_Boss.SM_Chr_AlienRobot_Boss") },
	{ TEXT("SK_Chr_Pirate_Raider"), TEXT("/Game/Characters/PirateEnemies/SM_Chr_Pirate_Raider.SM_Chr_Pirate_Raider") },
	{ TEXT("SK_Chr_Pirate_Gunner"), TEXT("/Game/Characters/PirateEnemies/SM_Chr_Pirate_Gunner.SM_Chr_Pirate_Gunner") },
	{ TEXT("SK_Chr_Pirate_Brute"), TEXT("/Game/Characters/PirateEnemies/SM_Chr_Pirate_Brute.SM_Chr_Pirate_Brute") },
	{ TEXT("SK_Chr_Pirate_Captain"), TEXT("/Game/Characters/PirateEnemies/SM_Chr_Pirate_Captain.SM_Chr_Pirate_Captain") }
};

static const TCHAR* FindEnemyStaticMeshPath(const FString& RigName)
{
	for (const FEnemyRigMaterialPair& Pair : GEnemyRigMaterialPairs)
	{
		if (RigName == Pair.RigName)
		{
			return Pair.StaticMeshPath;
		}
	}
	return nullptr;
}

static UStaticMesh* LoadEnemyStaticMeshForRig(const FString& RigName)
{
	const TCHAR* Path = FindEnemyStaticMeshPath(RigName);
	return Path ? LoadObject<UStaticMesh>(nullptr, Path) : nullptr;
}

// Every enemy rig is a Meshy remesh with its own UV atlas, and the rig GLB carries the
// atlas texture baked for those UVs (T_<RigName>_BaseColor, material MI_<RigName>). The
// static mesh texture does not fit the remesh UVs. The MiniBoss bake comes from its
// 60k remesh atlas, copied onto the rig UVs, so it matches the other rigs.
static bool RigUsesBakedTexture(const FString& RigName)
{
	return true;
}

static FString RigMaterialPath(const FString& RigName)
{
	return FString(TEXT("/Game/Characters/EnemyRigs/Materials/MI_")) + RigName + TEXT(".MI_") + RigName;
}

static FString RigBaseColorPath(const FString& RigName)
{
	return FString(TEXT("/Game/Characters/EnemyRigs/Textures/T_")) + RigName + TEXT("_BaseColor.T_") + RigName + TEXT("_BaseColor");
}

struct FEnemyMaterialInfo
{
	const UMaterial* Master = nullptr;
	UTexture* BaseColor = nullptr;
	float Strength = -1.0f;
	bool bInstance = false;
	bool bSurfaceMaster = false;
	bool bSkeletal = false;
	FString MaterialName;
	FString MaterialPath;
	FString BaseColorName;
	FString BaseColorPath;
};

static FEnemyMaterialInfo ReadEnemyMaterialInfo(UMaterialInterface* Material)
{
	FEnemyMaterialInfo Info;
	if (!Material)
	{
		return Info;
	}
	Info.MaterialName = Material->GetName();
	Info.MaterialPath = Material->GetPathName();
	Info.Master = Material->GetBaseMaterial();
	Info.bSurfaceMaster = Info.Master && Info.Master->GetName() == FString(TEXT("M_SR_Surface"));
	Info.bSkeletal = Info.Master && Info.Master->bUsedWithSkeletalMesh;
	if (UMaterialInstance* Instance = Cast<UMaterialInstance>(Material))
	{
		Info.bInstance = true;
		for (const FTextureParameterValue& Param : Instance->TextureParameterValues)
		{
			if (Param.ParameterInfo.Name == FName(TEXT("BaseColorMap")))
			{
				Info.BaseColor = Param.ParameterValue;
				break;
			}
		}
		for (const FScalarParameterValue& Param : Instance->ScalarParameterValues)
		{
			if (Param.ParameterInfo.Name == FName(TEXT("BaseColorMapStrength")))
			{
				Info.Strength = Param.ParameterValue;
				break;
			}
		}
	}
	if (Info.BaseColor)
	{
		Info.BaseColorName = Info.BaseColor->GetName();
		Info.BaseColorPath = Info.BaseColor->GetPathName();
	}
	return Info;
}

// Real finger bones of each enemy rig's source model, recorded once from the source rigs
// (the skin joints of each rig task GLB). The shared skeleton adds the missing shared finger
// bones as unweighted placeholders when the imports are normalized; those placeholders are
// not in these lists. The audit uses these recorded lists, so it does not read the generated
// rig GLBs or state files under Saved/.
// - Five-digit rigs record all 30 finger bones: thumb, index, middle, ring and pinky, three
//   bones each, left hand and right hand.
// - The Boss has 4-digit hands (thumb, index, middle, ring): 24 bones, no pinky bones.
// - The Heavy arms end in gun arms: no finger bones.
static const TCHAR* const GSourceFingerBonesFiveDigits = TEXT(
	"thumb_01_l thumb_02_l thumb_03_l index_01_l index_02_l index_03_l middle_01_l middle_02_l middle_03_l "
	"ring_01_l ring_02_l ring_03_l pinky_01_l pinky_02_l pinky_03_l "
	"thumb_01_r thumb_02_r thumb_03_r index_01_r index_02_r index_03_r middle_01_r middle_02_r middle_03_r "
	"ring_01_r ring_02_r ring_03_r pinky_01_r pinky_02_r pinky_03_r");
static const TCHAR* const GSourceFingerBonesFourDigits = TEXT(
	"thumb_01_l thumb_02_l thumb_03_l index_01_l index_02_l index_03_l middle_01_l middle_02_l middle_03_l "
	"ring_01_l ring_02_l ring_03_l "
	"thumb_01_r thumb_02_r thumb_03_r index_01_r index_02_r index_03_r middle_01_r middle_02_r middle_03_r "
	"ring_01_r ring_02_r ring_03_r");
static const TCHAR* const GSourceFingerBonesNone = TEXT("");

struct FEnemyRigSourceFingerRecord
{
	const TCHAR* RigName;
	const TCHAR* StateId;
	const TCHAR* SourceFingerBones;
};

static const FEnemyRigSourceFingerRecord GEnemyRigSourceFingerRecords[] = {
	{ TEXT("SK_Chr_AlienRobot_Trooper"), TEXT("alien_robot_trooper"), GSourceFingerBonesFiveDigits },
	{ TEXT("SK_Chr_AlienRobot_Marksman"), TEXT("alien_robot_marksman"), GSourceFingerBonesFiveDigits },
	{ TEXT("SK_Chr_AlienRobot_Heavy"), TEXT("alien_robot_heavy"), GSourceFingerBonesNone },
	{ TEXT("SK_Chr_AlienRobot_Miniboss"), TEXT("alien_robot_miniboss"), GSourceFingerBonesFiveDigits },
	{ TEXT("SK_Chr_AlienRobot_Boss"), TEXT("alien_robot_boss"), GSourceFingerBonesFourDigits },
	{ TEXT("SK_Chr_Pirate_Raider"), TEXT("pirate_raider"), GSourceFingerBonesFiveDigits },
	{ TEXT("SK_Chr_Pirate_Gunner"), TEXT("pirate_gunner"), GSourceFingerBonesFiveDigits },
	{ TEXT("SK_Chr_Pirate_Brute"), TEXT("pirate_brute"), GSourceFingerBonesFiveDigits },
	{ TEXT("SK_Chr_Pirate_Captain"), TEXT("pirate_captain"), GSourceFingerBonesFiveDigits }
};

// Returns the recorded source finger bone list of one enemy rig (space separated), or
// nullptr when the rig has no record.
static const FEnemyRigSourceFingerRecord* FindEnemyRigSourceFingerRecord(const FString& RigName)
{
	for (const FEnemyRigSourceFingerRecord& Record : GEnemyRigSourceFingerRecords)
	{
		if (RigName == Record.RigName)
		{
			return &Record;
		}
	}
	return nullptr;
}

// Reads the rig state file under Saved/AssetGen/enemy_rigs and returns its includeFingers
// flag. Returns false when the state file is missing or unreadable, so a no-finger rig
// cannot be accepted without a readable state that says includeFingers is false.
static bool ReadEnemyRigIncludeFingers(const FString& StateId, bool& bOutIncludeFingers)
{
	bOutIncludeFingers = false;
	const FString Path = FPaths::ProjectSavedDir() / TEXT("AssetGen/enemy_rigs") /
		FString::Printf(TEXT("%s_state.json"), *StateId);
	FString JsonText;
	if (!FFileHelper::LoadFileToString(JsonText, *Path))
	{
		return false;
	}
	if (JsonText.Len() > 0 && JsonText[0] == 0xFEFF)
	{
		JsonText.RemoveAt(0);
	}
	TSharedPtr<FJsonObject> Root;
	if (!FJsonSerializer::Deserialize(TJsonReaderFactory<TCHAR>::Create(JsonText), Root) || !Root.IsValid())
	{
		return false;
	}
	const TSharedPtr<FJsonObject>* RigObject = nullptr;
	if (!Root->TryGetObjectField(TEXT("rig"), RigObject) || !RigObject || !RigObject->IsValid())
	{
		return false;
	}
	bOutIncludeFingers = (*RigObject)->HasTypedField<EJson::Boolean>(TEXT("includeFingers")) &&
		(*RigObject)->GetBoolField(TEXT("includeFingers"));
	return true;
}

// Finger weight audit rule. Each rig is checked against its recorded list of real source
// finger bones (GEnemyRigSourceFingerRecords). The shared enemy skeleton has 30 finger bones;
// normalize_shared_skeleton.js adds the bones a source rig lacks as unweighted placeholders,
// and those placeholders are not in the recorded list, so they need no weight.
// - A rig must weight every recorded source finger bone. Five-digit rigs record 30 bones and
//   need 30/30. The Boss records 24 bones (4-digit hands, no pinky bones) and needs 24/24;
//   its 6 pinky placeholders are skipped.
// - No placeholder finger bone may carry weight on any rig, including the Boss pinky
//   placeholders. Any placeholder bone at or over the limit is a problem.
// - The Heavy records no finger bones (gun arms). Its recorded list is empty, so it passes as
//   a no-finger rig only when its rig state says includeFingers is false and no shared finger
//   bone carries weight (all finger weights stay under the limit). A state with
//   includeFingers true, a missing or unreadable state, or any weighted finger bone is a
//   problem. When it is a clean no-finger rig, the audit lists it as a known exception and
//   leaves it out of the finger tally. The check passes when every rig is either fully
//   weighted or a clean no-finger rig and no problems remain.
FString ASRWeaponHoldCaptureTest::CheckEnemyFingerWeights(bool& bOutOk) const
{
	bOutOk = false;
	TArray<FString> FingerNames;
	GetSharedFingerBoneNames(FingerNames);
	const int32 RigTotal = UE_ARRAY_COUNT(GEnemyRigMaterialPairs);
	int32 RigsWithWeightedFingers = 0;
	int32 KnownExceptions = 0;
	FString Recorded;
	FString Exceptions;
	FString Problems;
	for (const FEnemyRigMaterialPair& Pair : GEnemyRigMaterialPairs)
	{
		const FString RigName(Pair.RigName);
		const FEnemyRigSourceFingerRecord* SourceRecord = FindEnemyRigSourceFingerRecord(RigName);
		if (!SourceRecord)
		{
			Recorded += FString::Printf(TEXT("%s=no-recorded-source-fingers "), *RigName);
			Problems += FString::Printf(TEXT("%s=no-recorded-source-fingers "), *RigName);
			continue;
		}
		FString SourceList(SourceRecord->SourceFingerBones);
		TArray<FString> SourceBoneList;
		SourceList.ParseIntoArray(SourceBoneList, TEXT(" "), true);
		TSet<FString> SourceBones;
		for (const FString& SourceBone : SourceBoneList)
		{
			SourceBones.Add(SourceBone);
		}
		const FString MeshPath = FString::Printf(TEXT("/Game/Characters/EnemyRigs/%s.%s"), *RigName, *RigName);
		const USkeletalMesh* Mesh = LoadObject<USkeletalMesh>(nullptr, *MeshPath);
		if (!Mesh)
		{
			Recorded += FString::Printf(TEXT("%s=mesh-missing "), *RigName);
			Problems += FString::Printf(TEXT("%s=mesh-missing "), *RigName);
			continue;
		}
		TArray<float> BoneWeights;
		SumSharedFingerBoneWeights(Mesh, BoneWeights);
		int32 SourceFingers = 0;
		int32 WeightedSourceFingers = 0;
		FString UnweightedSource;
		for (int32 Index = 0; Index < FingerNames.Num(); ++Index)
		{
			if (!SourceBones.Contains(FingerNames[Index]))
			{
				continue;
			}
			++SourceFingers;
			if (BoneWeights[Index] >= MinWeightedFingerBoneWeight)
			{
				++WeightedSourceFingers;
			}
			else
			{
				UnweightedSource += FingerNames[Index] + TEXT(" ");
			}
		}
		const int32 PlaceholderCount = FingerNames.Num() - SourceFingers;
		FString Shape;
		if (SourceFingers == 0)
		{
			Shape = TEXT("gun arms, no finger geometry");
		}
		else if (PlaceholderCount == 0)
		{
			Shape = TEXT("5 digits");
		}
		else
		{
			Shape = FString::Printf(TEXT("4-digit hands, %d pinky placeholders skipped"), PlaceholderCount);
		}
		Recorded += FString::Printf(TEXT("%s=%d/%d(%s) "), *RigName, WeightedSourceFingers, SourceFingers, *Shape);
		if (SourceFingers == 0)
		{
			// The recorded source rig has no finger bones (gun arms): every shared finger bone
			// is a placeholder on this rig. It passes as a no-finger rig only when its rig
			// state does not ask for fingers and no placeholder finger bone carries weight
			// (summed over the mesh vertices at the same limit as the Python import gate).
			// A clean no-finger rig is a known exception and is not counted as a weighted rig
			// in the finger tally.
			FString WeightedPlaceholders;
			for (int32 Index = 0; Index < FingerNames.Num(); ++Index)
			{
				if (BoneWeights[Index] >= MinWeightedFingerBoneWeight)
				{
					WeightedPlaceholders += FString::Printf(TEXT("%s(%.2f) "), *FingerNames[Index], BoneWeights[Index]);
				}
			}
			bool bIncludeFingers = false;
			const bool bHasState = ReadEnemyRigIncludeFingers(SourceRecord->StateId, bIncludeFingers);
			if (!bHasState)
			{
				Problems += FString::Printf(TEXT("%s=rig state missing or unreadable (cannot confirm includeFingers is false) "), *RigName);
			}
			else if (bIncludeFingers)
			{
				Problems += FString::Printf(TEXT("%s=rig state includeFingers is true but the source records no finger bones "), *RigName);
			}
			if (!WeightedPlaceholders.IsEmpty())
			{
				Problems += FString::Printf(TEXT("%s=gun-arm rig carries weight on placeholder finger bones [%s] "),
					*RigName, *WeightedPlaceholders.TrimEnd());
			}
			if (bHasState && !bIncludeFingers && WeightedPlaceholders.IsEmpty())
			{
				Exceptions += FString::Printf(TEXT("%s=%d/%d(%s) "), *RigName, WeightedSourceFingers, SourceFingers, *Shape);
				++KnownExceptions;
			}
		}
		else
		{
			FString WeightedPlaceholders;
			for (int32 Index = 0; Index < FingerNames.Num(); ++Index)
			{
				if (!SourceBones.Contains(FingerNames[Index]) && BoneWeights[Index] >= MinWeightedFingerBoneWeight)
				{
					WeightedPlaceholders += FingerNames[Index] + TEXT(" ");
				}
			}
			if (!UnweightedSource.IsEmpty())
			{
				Problems += FString::Printf(TEXT("%s=%d/%d source finger bones weighted, unweighted [%s] "),
					*RigName, WeightedSourceFingers, SourceFingers, *UnweightedSource.TrimEnd());
			}
			if (!WeightedPlaceholders.IsEmpty())
			{
				Problems += FString::Printf(TEXT("%s carries weight on placeholder finger bones [%s] "),
					*RigName, *WeightedPlaceholders.TrimEnd());
			}
			if (UnweightedSource.IsEmpty() && WeightedPlaceholders.IsEmpty())
			{
				++RigsWithWeightedFingers;
			}
		}
	}
	bOutOk = RigsWithWeightedFingers + KnownExceptions == RigTotal && Problems.IsEmpty();
	return FString::Printf(TEXT("fingers=%d/%d exceptions=[%s] weights=[%s] problems=[%s]"), RigsWithWeightedFingers,
		RigTotal, *Exceptions.TrimEnd(), *Recorded.TrimEnd(), *Problems.TrimEnd());
}

bool ASRWeaponHoldCaptureTest::CheckAllEnemyAssets(FString& OutDetail) const
{
	const USkeleton* Shared = LoadObject<USkeleton>(nullptr,
		TEXT("/Game/Characters/EnemyRigs/SK_Chr_Enemy_Skeleton.SK_Chr_Enemy_Skeleton"));
	const TCHAR* Clips[] = {
		TEXT("Idle"), TEXT("Combat_Stance"), TEXT("Crouch_and_Step_Back"),
		TEXT("Cautious_Crouch_Walk_Backward_inplace"), TEXT("Cautious_Crouch_Walk_Forward_inplace"),
		TEXT("Rifle_Charge_inplace"), TEXT("Walk_Fight_Forward_inplace"), TEXT("Walk_Forward_While_Shooting_inplace")
	};
	int32 RigsOk = 0;
	int32 ClipsOk = 0;
	int32 MaterialSlots = 0;
	int32 MaterialsOk = 0;
	int32 StaticRefsOk = 0;
	FString Missing;
	FString MaterialProblems;
	for (const FEnemyRigMaterialPair& Pair : GEnemyRigMaterialPairs)
	{
		const FString RigName(Pair.RigName);
		const FString Path = FString::Printf(TEXT("/Game/Characters/EnemyRigs/%s.%s"), *RigName, *RigName);
		USkeletalMesh* Mesh = LoadObject<USkeletalMesh>(nullptr, *Path);
		if (Shared && Mesh && Mesh->GetSkeleton() == Shared)
		{
			++RigsOk;
		}
		else
		{
			Missing += RigName + TEXT(" ");
		}
		UStaticMesh* StaticMesh = LoadEnemyStaticMeshForRig(RigName);
		UMaterialInterface* StaticMaterial = StaticMesh ? StaticMesh->GetMaterial(0) : nullptr;
		if (StaticMaterial)
		{
			++StaticRefsOk;
		}
		else
		{
			MaterialProblems += FString::Printf(TEXT("%s(staticMaterial=missing) "), *RigName);
		}
		if (Mesh)
		{
			const TArray<FSkeletalMaterial>& Slots = Mesh->GetMaterials();
			MaterialSlots += Slots.Num();
			if (Slots.Num() == 0)
			{
				MaterialProblems += FString::Printf(TEXT("%s(slots=0) "), *RigName);
			}
			for (int32 SlotIndex = 0; SlotIndex < Slots.Num(); ++SlotIndex)
			{
				bool bSlotOk = false;
				const FString SlotDetail = EnemyMaterialAudit(Slots[SlotIndex].MaterialInterface, RigName, StaticMaterial, bSlotOk);
				if (bSlotOk)
				{
					++MaterialsOk;
				}
				else
				{
					MaterialProblems += FString::Printf(TEXT("%s[%d]:%s "), *RigName, SlotIndex, *SlotDetail);
				}
			}
		}
	}
	for (const TCHAR* Clip : Clips)
	{
		const FString Path = FString::Printf(TEXT("/Game/Animations/Enemies/AS_%s.AS_%s"), Clip, Clip);
		const UAnimSequence* Sequence = LoadObject<UAnimSequence>(nullptr, *Path);
		if (Shared && Sequence && Sequence->GetSkeleton() == Shared && Sequence->GetPlayLength() > 0.05f)
		{
			++ClipsOk;
		}
		else
		{
			Missing += FString(Clip) + TEXT(" ");
		}
	}
	OutDetail = FString::Printf(TEXT("rigs=%d/9 materials=%d/%d staticRefs=%d/9 clips=%d/8 skeleton=%s missing=[%s] materialProblems=[%s]"),
		RigsOk, MaterialsOk, MaterialSlots, StaticRefsOk, ClipsOk, Shared ? *Shared->GetName() : TEXT("none"),
		*Missing.TrimEnd(), *MaterialProblems.TrimEnd());
	return Shared && RigsOk == 9 && StaticRefsOk == 9 && ClipsOk == 8
		&& MaterialsOk >= 9 && MaterialsOk == MaterialSlots && Missing.IsEmpty();
}

FString ASRWeaponHoldCaptureTest::FallbackGunmetalDetail(const ASRWeaponBase* InWeapon, bool& bOutGunmetalOk) const
{
	bOutGunmetalOk = false;
	if (!InWeapon)
	{
		return TEXT("weapon=missing");
	}
	UStaticMeshComponent* Body = nullptr;
	TArray<UStaticMeshComponent*> Meshes;
	InWeapon->GetComponents(Meshes);
	for (UStaticMeshComponent* Comp : Meshes)
	{
		if (Comp && Comp->GetName().Contains(TEXT("WeaponMesh")))
		{
			Body = Comp;
			break;
		}
	}
	UStaticMesh* Mesh = Body ? Body->GetStaticMesh() : nullptr;
	UMaterialInstanceDynamic* MID = Body ? Cast<UMaterialInstanceDynamic>(Body->GetMaterial(0)) : nullptr;
	const FLinearColor Color = MID ? MID->K2_GetVectorParameterValue(FName(TEXT("Color"))) : FLinearColor::Black;
	const bool bCube = Mesh && Mesh->GetName() == FString(TEXT("Cube"));
	const bool bGunmetal = Color.R >= 0.09f && Color.R <= 0.21f && Color.G >= 0.09f && Color.G <= 0.21f
		&& Color.B >= 0.09f && Color.B <= 0.23f;
	bOutGunmetalOk = !InWeapon->IsUsingRealWeaponMesh() && bCube && MID && bGunmetal;
	return FString::Printf(TEXT("fallback=%d body=%s mesh=%s material=%s color=(%.3f, %.3f, %.3f) gunmetal=%d"),
		InWeapon->IsUsingRealWeaponMesh() ? 0 : 1, Body ? *Body->GetName() : TEXT("none"),
		Mesh ? *Mesh->GetName() : TEXT("none"), MID ? *MID->GetName() : TEXT("none"),
		Color.R, Color.G, Color.B, bGunmetal ? 1 : 0);
}

FString ASRWeaponHoldCaptureTest::EnemyMaterialAudit(UMaterialInterface* Material, const FString& RigName, UMaterialInterface* ReferenceMaterial, bool& bOutOk) const
{
	bOutOk = false;
	if (!Material)
	{
		return TEXT("material=none");
	}
	const FEnemyMaterialInfo RigInfo = ReadEnemyMaterialInfo(Material);
	const FEnemyMaterialInfo RefInfo = ReadEnemyMaterialInfo(ReferenceMaterial);
	FString ExpectedMaterial = TEXT("none");
	FString ExpectedBaseColor = TEXT("none");
	bool bMaterialMatch = false;
	bool bBaseColorMatch = false;
	if (RigUsesBakedTexture(RigName))
	{
		ExpectedMaterial = FString(TEXT("MI_")) + RigName;
		ExpectedBaseColor = FString(TEXT("T_")) + RigName + TEXT("_BaseColor");
		bMaterialMatch = RigInfo.MaterialPath == RigMaterialPath(RigName);
		bBaseColorMatch = RigInfo.BaseColor && RigInfo.BaseColorPath == RigBaseColorPath(RigName);
	}
	else
	{
		const bool bReferenceOk = ReferenceMaterial && RefInfo.bInstance && RefInfo.bSurfaceMaster && RefInfo.BaseColor != nullptr;
		ExpectedMaterial = ReferenceMaterial ? RefInfo.MaterialName : FString(TEXT("none"));
		ExpectedBaseColor = ReferenceMaterial ? RefInfo.BaseColorName : FString(TEXT("none"));
		bMaterialMatch = bReferenceOk && RigInfo.MaterialPath == RefInfo.MaterialPath;
		bBaseColorMatch = bReferenceOk && RigInfo.BaseColor && RigInfo.BaseColorPath == RefInfo.BaseColorPath;
	}
	const bool bOk = RigInfo.bInstance && RigInfo.bSurfaceMaster && RigInfo.bSkeletal && RigInfo.Strength >= 0.99f
		&& bMaterialMatch && bBaseColorMatch;
	bOutOk = bOk;
	return FString::Printf(TEXT("material=%s expectedMaterial=%s materialMatch=%d baseColor=%s expectedBaseColor=%s baseColorMatch=%d master=%s skeletal=%d strength=%.2f"),
		*RigInfo.MaterialName, *ExpectedMaterial, bMaterialMatch ? 1 : 0, *RigInfo.BaseColorName, *ExpectedBaseColor,
		bBaseColorMatch ? 1 : 0, RigInfo.Master ? *RigInfo.Master->GetName() : TEXT("none"), RigInfo.bSkeletal ? 1 : 0, RigInfo.Strength);
}

FString ASRWeaponHoldCaptureTest::EnemyMeshMaterialAudit(const USkeletalMeshComponent* Mesh, bool& bOutOk) const
{
	bOutOk = false;
	if (!Mesh)
	{
		return TEXT("mesh=missing");
	}
	const USkeletalMesh* RigMesh = Mesh->GetSkeletalMeshAsset();
	const FString RigName = RigMesh ? RigMesh->GetName() : FString();
	UStaticMesh* StaticMesh = RigName.IsEmpty() ? nullptr : LoadEnemyStaticMeshForRig(RigName);
	UMaterialInterface* StaticMaterial = StaticMesh ? StaticMesh->GetMaterial(0) : nullptr;
	const int32 NumSlots = Mesh->GetNumMaterials();
	int32 SlotsOk = 0;
	FString Problems;
	if (!StaticMesh)
	{
		Problems += FString::Printf(TEXT("staticMesh=missing(%s) "), *RigName);
	}
	else if (!StaticMaterial)
	{
		Problems += FString::Printf(TEXT("staticMaterial=missing(%s) "), *RigName);
	}
	for (int32 SlotIndex = 0; SlotIndex < NumSlots; ++SlotIndex)
	{
		bool bSlotOk = false;
		const FString SlotDetail = EnemyMaterialAudit(Mesh->GetMaterial(SlotIndex), RigName, StaticMaterial, bSlotOk);
		if (bSlotOk)
		{
			++SlotsOk;
		}
		else
		{
			Problems += FString::Printf(TEXT("slot%d:%s "), SlotIndex, *SlotDetail);
		}
	}
	bOutOk = NumSlots > 0 && SlotsOk == NumSlots && Problems.IsEmpty();
	return FString::Printf(TEXT("rig=%s staticMesh=%s staticMaterial=%s slots=%d/%d problems=[%s]"),
		*RigName, StaticMesh ? *StaticMesh->GetName() : TEXT("none"),
		StaticMaterial ? *StaticMaterial->GetName() : TEXT("none"), SlotsOk, NumSlots, *Problems.TrimEnd());
}

FVector ASRWeaponHoldCaptureTest::EnemyBoneSignature(const ASREnemyCharacter* Enemy) const
{
	FVector Sum = FVector::ZeroVector;
	const USkeletalMeshComponent* Mesh = Enemy ? Enemy->GetEnemySkeletalMesh() : nullptr;
	if (!Mesh)
	{
		return Sum;
	}
	static const FName BoneNames[] = {
		FName(TEXT("hand_r")), FName(TEXT("lowerarm_r")), FName(TEXT("thigh_r")), FName(TEXT("foot_r")), FName(TEXT("thigh_l"))
	};
	for (const FName& Bone : BoneNames)
	{
		if (Mesh->GetBoneIndex(Bone) != INDEX_NONE)
		{
			Sum += Mesh->GetBoneLocation(Bone, EBoneSpaces::ComponentSpace);
		}
	}
	return Sum;
}

static FBox GetVisibleWeaponBounds(const ASRWeaponBase* Weapon);

FString ASRWeaponHoldCaptureTest::EnemyHoldDetail(const ASREnemyCharacter* Enemy) const
{
	if (!Enemy)
	{
		return TEXT("enemy=missing");
	}
	const USkeletalMeshComponent* Mesh = Enemy->GetEnemySkeletalMesh();
	const ASRWeaponBase* EnemyWeapon = Enemy->GetEnemyWeapon();
	float Gap = -1.0f;
	FString EqMesh = TEXT("none");
	if (EnemyWeapon && Mesh && Mesh->GetBoneIndex(EnemyWeapon->GetWeaponMountBone()) != INDEX_NONE)
	{
		Gap = FVector::Dist(EnemyWeapon->GetWeaponGripLocation(), Mesh->GetSocketLocation(EnemyWeapon->GetWeaponMountBone()));
		EqMesh = EnemyWeapon->GetRootComponent() && EnemyWeapon->GetRootComponent()->GetAttachParent()
			? EnemyWeapon->GetRootComponent()->GetAttachParent()->GetName() : TEXT("none");
	}
	FString RealMesh = TEXT("none");
	if (EnemyWeapon)
	{
		TArray<UStaticMeshComponent*> Meshes;
		EnemyWeapon->GetComponents(Meshes);
		for (const UStaticMeshComponent* Comp : Meshes)
		{
			if (Comp && Comp->GetName().Contains(TEXT("WeaponMesh")) && Comp->GetStaticMesh())
			{
				RealMesh = Comp->GetStaticMesh()->GetName();
			}
		}
	}
	FString HandLocalDetail = TEXT("hands=none");
	if (Mesh && Mesh->GetBoneIndex(FName(TEXT("hand_r"))) != INDEX_NONE)
	{
		const FTransform ActorTransform = Enemy->GetActorTransform();
		const FVector RightLocal = ActorTransform.InverseTransformPosition(Mesh->GetSocketLocation(FName(TEXT("hand_r"))));
		const FVector LeftLocal = Mesh->GetBoneIndex(FName(TEXT("hand_l"))) != INDEX_NONE
			? ActorTransform.InverseTransformPosition(Mesh->GetSocketLocation(FName(TEXT("hand_l")))) : FVector::ZeroVector;
		const FVector HandDirWorld = Mesh->GetBoneIndex(FName(TEXT("hand_l"))) != INDEX_NONE
			? Mesh->GetSocketLocation(FName(TEXT("hand_l"))) - Mesh->GetSocketLocation(FName(TEXT("hand_r"))) : FVector::ZeroVector;
		const FVector HandDirLocal = ActorTransform.InverseTransformVectorNoScale(HandDirWorld);
		const float WpnDot = EnemyWeapon ? FVector::DotProduct(EnemyWeapon->GetActorForwardVector(), Enemy->GetActorForwardVector()) : 0.0f;
		HandLocalDetail = FString::Printf(TEXT("rightLocal=(%.1f,%.1f,%.1f) leftLocal=(%.1f,%.1f,%.1f) actorYaw=%.0f meshYaw=%.0f handYawW=%.0f handYawL=%.0f wpnDot=%.2f"),
			RightLocal.X, RightLocal.Y, RightLocal.Z, LeftLocal.X, LeftLocal.Y, LeftLocal.Z,
			Enemy->GetActorRotation().Yaw, Mesh->GetComponentRotation().Yaw,
			HandDirWorld.Rotation().Yaw, HandDirLocal.Rotation().Yaw, WpnDot);
		auto ArmBoneLocal = [&](const TCHAR* BoneName) -> FString
		{
			const FName Bone(BoneName);
			if (Mesh->GetBoneIndex(Bone) == INDEX_NONE)
			{
				return TEXT("none");
			}
			const FVector Local = ActorTransform.InverseTransformPosition(Mesh->GetSocketLocation(Bone));
			return FString::Printf(TEXT("(%.0f,%.0f,%.0f)"), Local.X, Local.Y, Local.Z);
		};
		HandLocalDetail += FString::Printf(TEXT(" armR=up%s lo%s armL=up%s lo%s"),
			*ArmBoneLocal(TEXT("upperarm_r")), *ArmBoneLocal(TEXT("lowerarm_r")),
			*ArmBoneLocal(TEXT("upperarm_l")), *ArmBoneLocal(TEXT("lowerarm_l")));
		if (EnemyWeapon)
		{
			const FBox WeaponBox = GetVisibleWeaponBounds(EnemyWeapon);
			const FVector MuzzleLocal = ActorTransform.InverseTransformPosition(EnemyWeapon->GetMuzzleLocation());
			const FVector GripLocal = ActorTransform.InverseTransformPosition(EnemyWeapon->GetWeaponGripLocation());
			if (WeaponBox.IsValid)
			{
				const FVector CenterLocal = ActorTransform.InverseTransformPosition(WeaponBox.GetCenter());
				HandLocalDetail += FString::Printf(TEXT(" wpnCenter=(%.0f,%.0f,%.0f) wpnSize=(%.0f,%.0f,%.0f) gripLocal=(%.0f,%.0f,%.0f) muzzleLocal=(%.0f,%.0f,%.0f)"),
					CenterLocal.X, CenterLocal.Y, CenterLocal.Z,
					WeaponBox.GetSize().X, WeaponBox.GetSize().Y, WeaponBox.GetSize().Z,
					GripLocal.X, GripLocal.Y, GripLocal.Z, MuzzleLocal.X, MuzzleLocal.Y, MuzzleLocal.Z);
			}
		}
	}
	return FString::Printf(TEXT("archetype=%d rig=%d anim=%s state=%s playing=%d pos=%.2f changes=%d weapon=%s heldInHand=%d bone=%s parent=%s gap=%.2f poseUpdates=%d %s"),
		static_cast<int32>(Enemy->GetEnemyArchetype()), Enemy->HasRiggedEnemyMesh() ? 1 : 0,
		*Enemy->GetEnemyAnimationName(), *Enemy->GetEnemyAnimationStateName(),
		Enemy->IsEnemyAnimationPlaying() ? 1 : 0, Enemy->GetEnemyAnimationPosition(),
		Enemy->GetEnemyAnimationChangeCount(), *RealMesh,
		(EnemyWeapon && EnemyWeapon->IsUsingRealWeaponMesh() && EnemyWeapon->IsWeaponHeldInHand()) ? 1 : 0,
		EnemyWeapon ? *EnemyWeapon->GetWeaponMountBone().ToString() : TEXT("none"), *EqMesh, Gap,
		EnemyWeapon && EnemyWeapon->GetWeaponAnim() ? EnemyWeapon->GetWeaponAnim()->GetPoseUpdateCount() : 0,
		*HandLocalDetail);
}

FString ASRWeaponHoldCaptureTest::SamplePoseDetail(const FString& Label) const
{
	const ASRMarineCharacter* CurrentMarine = Marine.Get();
	const ASRWeaponBase* CurrentWeapon = GetWeapon();
	const USRWeaponAnimComponent* Anim = GetWeaponAnim();
	if (!CurrentMarine || !CurrentWeapon || !Anim)
	{
		return FString::Printf(TEXT("%s: missing marine/weapon/anim"), *Label);
	}
	const FString PoseName = Anim->GetCurrentPoseName();
	return FString::Printf(
		TEXT("%s: pose=%s name=%s speed=%.0f offset=(%.1f, %.1f, %.1f) rot=(%.1f, %.1f, %.1f) updates=%d changes=%d"),
		*Label, *UEnum::GetValueAsString(Anim->GetCurrentPose()), *PoseName,
		CurrentMarine->GetVelocity().Size2D(),
		Anim->GetLastAppliedLocationOffset().X, Anim->GetLastAppliedLocationOffset().Y, Anim->GetLastAppliedLocationOffset().Z,
		Anim->GetLastAppliedRotationOffset().Pitch, Anim->GetLastAppliedRotationOffset().Yaw, Anim->GetLastAppliedRotationOffset().Roll,
		Anim->GetPoseUpdateCount(), Anim->GetPoseChangeCount());
}

static FVector GetLeftPalmLocal(const ASRWeaponBase* Weapon, const USkeletalMeshComponent* HolderMesh)
{
	if (!Weapon || !HolderMesh || HolderMesh->GetBoneIndex(FName(TEXT("hand_l"))) == INDEX_NONE)
	{
		return FVector(1000.0f, 0.0f, 0.0f);
	}
	const FVector Wrist = HolderMesh->GetSocketLocation(FName(TEXT("hand_l")));
	// Rigged hands expose knuckle bones; their midpoint tracks the palm center and does
	// not move with finger curl. Fall back to the wrist direction for unrigged hands.
	FVector KnuckleSum = FVector::ZeroVector;
	int32 KnuckleCount = 0;
	for (const TCHAR* Knuckle : { TEXT("index_01_l"), TEXT("middle_01_l"), TEXT("ring_01_l"), TEXT("pinky_01_l") })
	{
		const FName KnuckleBone(Knuckle);
		if (HolderMesh->GetBoneIndex(KnuckleBone) != INDEX_NONE)
		{
			KnuckleSum += HolderMesh->GetSocketLocation(KnuckleBone);
			++KnuckleCount;
		}
	}
	FVector PalmWorld = KnuckleCount > 0
		? KnuckleSum / static_cast<float>(KnuckleCount)
		: Wrist + HolderMesh->GetBoneQuaternion(FName(TEXT("hand_l"))).GetForwardVector() * 8.0f;
	if (KnuckleCount > 0)
	{
		// Sit slightly behind the knuckle line, inside the palm.
		PalmWorld = Wrist + (PalmWorld - Wrist) * 0.80f;
	}
	return Weapon->GetActorTransform().InverseTransformPosition(PalmWorld);
}

static float LeftPalmAxisGap(const ASRWeaponBase* Weapon, const USkeletalMeshComponent* HolderMesh)
{
	const FVector Local = GetLeftPalmLocal(Weapon, HolderMesh);
	return FVector2D(Local.Y, Local.Z).Size();
}

// Measures the hold-override arm hold (Boss, Miniboss): the upper-arm and forearm lengths
// and how far each wrist sits from its hold target. The hold targets use the same actor-space
// offsets as USREnemySkeletalMeshComponent::ApplyHoldOverrideToPose, measured from the shoulder
// midpoint. A miss above zero means the target was out of reach and the arm clamped.
static FHoldReach MeasureHoldReach(const ASREnemyCharacter* Enemy)
{
	FHoldReach M;
	const USkeletalMeshComponent* Mesh = Enemy ? Enemy->GetEnemySkeletalMesh() : nullptr;
	if (!Enemy || !Mesh)
	{
		return M;
	}
	const FSRWeaponHoldOverride Hold = SRWeaponMountHelper::GetEnemyHoldOverride(Enemy->GetEnemyArchetype());
	if (!Hold.bValid)
	{
		return M;
	}
	const FName ShoulderR(TEXT("upperarm_r")), ElbowR(TEXT("lowerarm_r")), WristR(TEXT("hand_r"));
	const FName ShoulderL(TEXT("upperarm_l")), ElbowL(TEXT("lowerarm_l")), WristL(TEXT("hand_l"));
	for (const FName& Bone : { ShoulderR, ElbowR, WristR, ShoulderL, ElbowL, WristL })
	{
		if (Mesh->GetBoneIndex(Bone) == INDEX_NONE)
		{
			return M;
		}
	}
	const FVector SR = Mesh->GetBoneLocation(ShoulderR, EBoneSpaces::WorldSpace);
	const FVector ER = Mesh->GetBoneLocation(ElbowR, EBoneSpaces::WorldSpace);
	const FVector WR = Mesh->GetBoneLocation(WristR, EBoneSpaces::WorldSpace);
	const FVector SL = Mesh->GetBoneLocation(ShoulderL, EBoneSpaces::WorldSpace);
	const FVector EL = Mesh->GetBoneLocation(ElbowL, EBoneSpaces::WorldSpace);
	const FVector WL = Mesh->GetBoneLocation(WristL, EBoneSpaces::WorldSpace);
	const FTransform ActorTransform = Enemy->GetActorTransform();
	const FVector Forward = ActorTransform.GetUnitAxis(EAxis::X);
	const FVector Right = ActorTransform.GetUnitAxis(EAxis::Y);
	const FVector Up = ActorTransform.GetUnitAxis(EAxis::Z);
	const FVector Mid = (SR + SL) * 0.5f;
	auto HoldTarget = [&](const FVector& Offset)
	{
		return Mid + Forward * Offset.X + Right * Offset.Y + Up * Offset.Z;
	};
	auto BEndDeg = [](const FVector& Shoulder, const FVector& Wrist, const FVector& Elbow)
	{
		const FVector A = (Shoulder - Elbow).GetSafeNormal();
		const FVector B = (Wrist - Elbow).GetSafeNormal();
		return 180.0f - FMath::RadiansToDegrees(FMath::Acos(FMath::Clamp(FVector::DotProduct(A, B), -1.0f, 1.0f)));
	};
	M.UpperR = FVector::Dist(SR, ER);
	M.ForeR = FVector::Dist(ER, WR);
	M.UpperL = FVector::Dist(SL, EL);
	M.ForeL = FVector::Dist(EL, WL);
	// Use the same reach and elbow-limit clamp as the runtime arm IK: a target beyond reach
	// or outside the elbow limits is expected at the clamped point, not at the raw offset.
	const FVector RightTarget = SRArmIK::ClampWristTarget(
		SR, HoldTarget(Hold.RightHandOffset), M.UpperR, M.ForeR);
	const FVector LeftTarget = SRArmIK::ClampWristTarget(
		SL, HoldTarget(Hold.LeftHandOffset), M.UpperL, M.ForeL);
	M.RightMiss = FVector::Dist(WR, RightTarget);
	M.LeftMiss = FVector::Dist(WL, LeftTarget);
	M.ElbowBendR = BEndDeg(SR, WR, ER);
	M.ElbowBendL = BEndDeg(SL, WL, EL);
	M.bValid = true;
	return M;
}

static FString HoldReachDetail(const FHoldReach& Reach, const FHoldReach& Ref)
{
	return FString::Printf(TEXT("armR=%.1f+%.1f armL=%.1f+%.1f (ref %.1f+%.1f %.1f+%.1f) missR=%.2f missL=%.2f bendR=%.0f bendL=%.0f"),
		Reach.UpperR, Reach.ForeR, Reach.UpperL, Reach.ForeL,
		Ref.UpperR, Ref.ForeR, Ref.UpperL, Ref.ForeL,
		Reach.RightMiss, Reach.LeftMiss, Reach.ElbowBendR, Reach.ElbowBendL);
}

void ASRWeaponHoldCaptureTest::CheckArmStructure(const USkeletalMeshComponent* Mesh, const FString& Label, const FString& Where)
{
	const SRArmIK::FPose Pose = SRArmIK::Measure(Mesh);
	auto ArmText = [](const TCHAR* Side, const SRArmIK::FArmPose& Arm)
	{
		return FString::Printf(TEXT("%s[elbow=%.1f wrist=%.1f shoulder=%.1f upper=%.1f fore=%.1f]"),
			Side, Arm.ElbowBendDeg, Arm.WristBendDeg, Arm.ShoulderSwingDeg,
			Arm.UpperLen, Arm.ForeLen);
	};
	auto ArmOk = [](const SRArmIK::FArmPose& Arm)
	{
		if (!Arm.bValid)
		{
			return false;
		}
		// IK turns the bones rigidly around the joints, so the segment lengths stay fixed.
		const bool bLengthsOk = Arm.UpperLen > 5.0f && Arm.ForeLen > 5.0f;
		const bool bElbowOk = Arm.ElbowBendDeg >= SRArmIK::MinElbowBendDeg - 1.0f
			&& Arm.ElbowBendDeg <= SRArmIK::MaxElbowBendDeg + 1.0f;
		const bool bWristOk = Arm.WristBendDeg <= SRArmIK::MaxWristBendDeg + 1.5f;
		const bool bShoulderOk = Arm.ShoulderSwingDeg <= SRArmIK::MaxShoulderSwingDeg + 1.5f;
		return bLengthsOk && bElbowOk && bWristOk && bShoulderOk;
	};
	Check(Pose.bValid && ArmOk(Pose.Right) && ArmOk(Pose.Left),
		FString::Printf(TEXT("%s arm IK keeps joint limits and arm structure in the %s"), *Label, *Where),
		ArmText(TEXT("R"), Pose.Right) + TEXT(" ") + ArmText(TEXT("L"), Pose.Left));
}

static FTransform RefBoneComponentSpace(const FReferenceSkeleton& Ref, int32 BoneIndex)
{
	TArray<FTransform> Chain;
	for (int32 Index = BoneIndex; Index != INDEX_NONE; Index = Ref.GetParentIndex(Index))
	{
		Chain.Add(Ref.GetRefBonePose()[Index]);
	}
	FTransform Result = FTransform::Identity;
	for (int32 Index = Chain.Num() - 1; Index >= 0; --Index)
	{
		Result = Result * Chain[Index];
	}
	return Result;
}

// Ratio of the animated wrist-to-middle-fingertip distance to the rest distance.
// About 0.5 is a closed grip; an open hand stays near 1.0.
static float FingerCurlRatio(const USkeletalMeshComponent* Mesh, const TCHAR* Side)
{
	const USkeletalMesh* SkinnedMesh = Mesh ? Mesh->GetSkeletalMeshAsset() : nullptr;
	const FName WristBone(*FString::Printf(TEXT("hand_%s"), Side));
	const FName TipBone(*FString::Printf(TEXT("middle_03_%s"), Side));
	if (!Mesh || !SkinnedMesh || Mesh->GetBoneIndex(WristBone) == INDEX_NONE
		|| Mesh->GetBoneIndex(TipBone) == INDEX_NONE)
	{
		return 10.0f;
	}
	const FReferenceSkeleton& Ref = SkinnedMesh->GetRefSkeleton();
	const int32 WristIndex = Ref.FindBoneIndex(WristBone);
	const int32 TipIndex = Ref.FindBoneIndex(TipBone);
	if (WristIndex == INDEX_NONE || TipIndex == INDEX_NONE)
	{
		return 10.0f;
	}
	const float RestDist = FVector::Dist(RefBoneComponentSpace(Ref, TipIndex).GetLocation(),
		RefBoneComponentSpace(Ref, WristIndex).GetLocation());
	if (RestDist < KINDA_SMALL_NUMBER)
	{
		return 10.0f;
	}
	const FTransform ToComponent = Mesh->GetComponentTransform().Inverse();
	const FVector Wrist = ToComponent.TransformPosition(Mesh->GetSocketLocation(WristBone));
	const FVector Tip = ToComponent.TransformPosition(Mesh->GetSocketLocation(TipBone));
	return FVector::Dist(Tip, Wrist) / RestDist;
}

static FBox GetVisibleWeaponBounds(const ASRWeaponBase* Weapon)
{
	FBox Bounds(ForceInit);
	if (!Weapon)
	{
		return Bounds;
	}
	TArray<UStaticMeshComponent*> Meshes;
	Weapon->GetComponents(Meshes);
	for (const UStaticMeshComponent* Mesh : Meshes)
	{
		if (Mesh && Mesh->IsVisible() && Mesh->GetStaticMesh())
		{
			Bounds += Mesh->Bounds.GetBox();
		}
	}
	return Bounds;
}

// ---- Reference holds for the weapon carry (from the design references) ----
// Pistol: extended two-handed hold, both hands on the grip and both arms stretched forward.
// Shotgun: both hands on the weapon, carried crosswise across the chest.
// Sniper: both hands on the weapon, carried low across the body with the muzzle toward the deck.
// Rifle keeps the shared two-hand shoulder-line hold and has no entry here.
struct FReferenceHoldMeasure
{
	bool bValid = false;
	float LeftPalmGap = 1000.0f;      // left palm to the visible weapon box, cm
	float LeftCurl = 10.0f;
	float RightCurl = 10.0f;
	float CenterAboveChest = 0.0f;    // weapon centre height minus chest bone height, cm
	float CenterAheadOfChest = 0.0f;  // weapon centre ahead of the chest along the facing, cm
	float ForwardDot = 1.0f;          // weapon forward dot holder forward: 1 ahead, 0 across the body
	float MuzzleDown = 0.0f;          // weapon forward Z in the world: negative points to the deck
	float ElbowBendR = 180.0f;        // right elbow bend: 0 is a straight arm, 180 is folded
	float ElbowBendL = 180.0f;        // left elbow bend: 0 is a straight arm, 180 is folded
};

// Returns the reference-hold label of one family, or nullptr when it has no reference hold
// (Rifle keeps the shared two-hand shoulder-line hold).
static const TCHAR* ReferenceHoldLabel(ESRWeaponFamily Family)
{
	switch (Family)
	{
	case ESRWeaponFamily::Pistol: return TEXT("extended two-handed grip");
	case ESRWeaponFamily::Shotgun: return TEXT("two-handed across the chest");
	case ESRWeaponFamily::Sniper: return TEXT("low across the body");
	default: return nullptr;
	}
}

static bool HasReferenceHold(ESRWeaponFamily Family)
{
	return ReferenceHoldLabel(Family) != nullptr;
}

static float ReferenceElbowBendDeg(const USkeletalMeshComponent* Mesh, const TCHAR* Side)
{
	const FName Shoulder(*FString::Printf(TEXT("upperarm_%s"), Side));
	const FName Elbow(*FString::Printf(TEXT("lowerarm_%s"), Side));
	const FName Wrist(*FString::Printf(TEXT("hand_%s"), Side));
	if (!Mesh || Mesh->GetBoneIndex(Shoulder) == INDEX_NONE
		|| Mesh->GetBoneIndex(Elbow) == INDEX_NONE || Mesh->GetBoneIndex(Wrist) == INDEX_NONE)
	{
		return 180.0f;
	}
	const FVector S = Mesh->GetBoneLocation(Shoulder, EBoneSpaces::WorldSpace);
	const FVector E = Mesh->GetBoneLocation(Elbow, EBoneSpaces::WorldSpace);
	const FVector W = Mesh->GetBoneLocation(Wrist, EBoneSpaces::WorldSpace);
	const FVector A = (S - E).GetSafeNormal();
	const FVector B = (W - E).GetSafeNormal();
	return 180.0f - FMath::RadiansToDegrees(FMath::Acos(FMath::Clamp(FVector::DotProduct(A, B), -1.0f, 1.0f)));
}

static FReferenceHoldMeasure MeasureReferenceHold(const ASRWeaponBase* Weapon, const USkeletalMeshComponent* Mesh, const AActor* Holder)
{
	FReferenceHoldMeasure M;
	const FBox Bounds = GetVisibleWeaponBounds(Weapon);
	if (!Weapon || !Mesh || !Holder || !Bounds.IsValid || Mesh->GetBoneIndex(FName(TEXT("spine_03"))) == INDEX_NONE)
	{
		return M;
	}
	const FVector Center = Bounds.GetCenter();
	const FVector Chest = Mesh->GetSocketLocation(FName(TEXT("spine_03")));
	const FVector WeaponForward = Weapon->GetActorForwardVector().GetSafeNormal();
	FVector Facing = Holder->GetActorForwardVector().GetSafeNormal();
	Facing.Z = 0.0f;
	Facing.Normalize();
	const FVector LeftPalmWorld = Weapon->GetActorTransform().TransformPosition(GetLeftPalmLocal(Weapon, Mesh));
	const FVector Closest(FMath::Clamp(LeftPalmWorld.X, Bounds.Min.X, Bounds.Max.X),
		FMath::Clamp(LeftPalmWorld.Y, Bounds.Min.Y, Bounds.Max.Y),
		FMath::Clamp(LeftPalmWorld.Z, Bounds.Min.Z, Bounds.Max.Z));
	M.LeftPalmGap = static_cast<float>(FVector::Dist(LeftPalmWorld, Closest));
	M.LeftCurl = FingerCurlRatio(Mesh, TEXT("l"));
	M.RightCurl = FingerCurlRatio(Mesh, TEXT("r"));
	M.CenterAboveChest = static_cast<float>(Center.Z - Chest.Z);
	M.CenterAheadOfChest = static_cast<float>(FVector::DotProduct(Center - Chest, Facing));
	M.ForwardDot = static_cast<float>(FVector::DotProduct(WeaponForward, Facing));
	M.MuzzleDown = static_cast<float>(WeaponForward.Z);
	M.ElbowBendR = ReferenceElbowBendDeg(Mesh, TEXT("r"));
	M.ElbowBendL = ReferenceElbowBendDeg(Mesh, TEXT("l"));
	M.bValid = true;
	return M;
}

static bool ReferenceHoldOk(ESRWeaponFamily Family, const FReferenceHoldMeasure& M)
{
	if (!M.bValid)
	{
		return false;
	}
	const bool bTwoHands = M.LeftPalmGap <= 6.0f && M.LeftCurl < 0.75f && M.RightCurl < 0.75f;
	switch (Family)
	{
	case ESRWeaponFamily::Pistol:
		// Extended two-hand hold: both hands on the grip, both arms stretched forward at
		// shoulder height, and the pistol aimed forward.
		return bTwoHands && M.ForwardDot > 0.90f
			&& M.ElbowBendR <= 60.0f && M.ElbowBendL <= 60.0f
			&& M.CenterAboveChest <= 12.0f && M.CenterAboveChest >= -22.0f
			&& M.CenterAheadOfChest >= 25.0f && M.CenterAheadOfChest <= 70.0f;
	case ESRWeaponFamily::Shotgun:
		// Both hands on the weapon, carried across the chest.
		return bTwoHands && FMath::Abs(M.ForwardDot) <= 0.5f
			&& FMath::Abs(M.CenterAboveChest) <= 15.0f
			&& M.CenterAheadOfChest >= 5.0f && M.CenterAheadOfChest <= 45.0f;
	case ESRWeaponFamily::Sniper:
		// Both hands on the weapon, carried low across the body with the muzzle down.
		return bTwoHands && M.CenterAboveChest <= -15.0f
			&& FMath::Abs(M.ForwardDot) <= 0.7f && M.MuzzleDown <= -0.15f;
	default:
		return false;
	}
}

static FString ReferenceHoldDetail(ESRWeaponFamily Family, const FReferenceHoldMeasure& M)
{
	return FString::Printf(TEXT("ref=%s valid=%d leftPalmGap=%.1f leftCurl=%.2f rightCurl=%.2f centerAboveChest=%.1f aheadOfChest=%.1f forwardDot=%.2f muzzleDown=%.2f elbowR=%.0f elbowL=%.0f"),
		ReferenceHoldLabel(Family), M.bValid ? 1 : 0, M.LeftPalmGap, M.LeftCurl, M.RightCurl,
		M.CenterAboveChest, M.CenterAheadOfChest, M.ForwardDot, M.MuzzleDown, M.ElbowBendR, M.ElbowBendL);
}

// Gap between the visible weapon box and the cover mesh box: zero when they touch or overlap.
static float WeaponSlabGap(const ASRWeaponBase* Weapon, const ASRCoverActor* Cover)
{
	if (!Weapon || !Cover || !Cover->CoverMesh)
	{
		return -1000.0f;
	}
	const FBox A = GetVisibleWeaponBounds(Weapon);
	const FBox B = Cover->CoverMesh->Bounds.GetBox();
	if (!A.IsValid || !B.IsValid)
	{
		return -1000.0f;
	}
	const float DX = FMath::Max(0.0f, FMath::Max(static_cast<float>(B.Min.X - A.Max.X), static_cast<float>(A.Min.X - B.Max.X)));
	const float DY = FMath::Max(0.0f, FMath::Max(static_cast<float>(B.Min.Y - A.Max.Y), static_cast<float>(A.Min.Y - B.Max.Y)));
	const float DZ = FMath::Max(0.0f, FMath::Max(static_cast<float>(B.Min.Z - A.Max.Z), static_cast<float>(A.Min.Z - B.Max.Z)));
	return static_cast<float>(FVector(DX, DY, DZ).Size());
}

// Gap from the weapon's nearest point to the cover face plane along the cover normal.
// Positive: the weapon stays on the Marine side of the face. Negative: the weapon is past the face.
static float WeaponFaceClearance(const ASRWeaponBase* Weapon, const ASRCoverActor* Cover)
{
	if (!Weapon || !Cover)
	{
		return -1000.0f;
	}
	const FBox Bounds = GetVisibleWeaponBounds(Weapon);
	if (!Bounds.IsValid)
	{
		return -1000.0f;
	}
	const FVector Normal = Cover->GetCoverNormal();
	const FVector FaceCentre = Cover->GetCoverOrigin() + Normal * (Cover->CoverDepth * 0.5f);
	float MinClearance = TNumericLimits<float>::Max();
	for (int32 Corner = 0; Corner < 8; ++Corner)
	{
		const FVector Point(
			(Corner & 1) ? Bounds.Max.X : Bounds.Min.X,
			(Corner & 2) ? Bounds.Max.Y : Bounds.Min.Y,
			(Corner & 4) ? Bounds.Max.Z : Bounds.Min.Z);
		MinClearance = FMath::Min(MinClearance, FVector::DotProduct(Point - FaceCentre, Normal));
	}
	return MinClearance;
}

FString ASRWeaponHoldCaptureTest::WeaponMountDetail(const ASRWeaponBase* InWeapon, const USRWeaponAnimComponent* Anim) const
{
	if (!InWeapon || !Anim || !Marine.IsValid())
	{
		return TEXT("mount=missing");
	}
	const FVector Relative = InWeapon->GetRootComponent() ? InWeapon->GetRootComponent()->GetRelativeLocation() : FVector::ZeroVector;
	const FVector ExpectedOffset = InWeapon->GetMountLocation() + Anim->GetLastAppliedLocationOffset();
	FString HandDetail = TEXT("capsule");
	if (InWeapon->IsWeaponHeldInHand() && InWeapon->GetHolderMesh())
	{
		const USkeletalMeshComponent* HolderMesh = InWeapon->GetHolderMesh();
		const FName Bone = InWeapon->GetWeaponMountBone();
		const float Gap = HolderMesh->GetBoneIndex(Bone) != INDEX_NONE
			? FVector::Dist(InWeapon->GetWeaponGripLocation(), HolderMesh->GetSocketLocation(Bone)) : -1.0f;
		HandDetail = FString::Printf(TEXT("handBone=%s gripGap=%.2f"), *Bone.ToString(), Gap);
		const FTransform ActorTransform = Marine->GetActorTransform();
		const FVector RightLocal = ActorTransform.InverseTransformPosition(HolderMesh->GetSocketLocation(FName(TEXT("hand_r"))));
		const FVector LeftLocal = HolderMesh->GetBoneIndex(FName(TEXT("hand_l"))) != INDEX_NONE
			? ActorTransform.InverseTransformPosition(HolderMesh->GetSocketLocation(FName(TEXT("hand_l")))) : FVector::ZeroVector;
		const FVector HandDir = HolderMesh->GetBoneIndex(FName(TEXT("hand_l"))) != INDEX_NONE
			? HolderMesh->GetSocketLocation(FName(TEXT("hand_l"))) - HolderMesh->GetSocketLocation(FName(TEXT("hand_r"))) : FVector::ZeroVector;
		const float WpnDot = FVector::DotProduct(InWeapon->GetActorForwardVector(), Marine->GetActorForwardVector());
		const float HandDot = HandDir.SizeSquared() > 1.0f
			? FVector::DotProduct(HandDir.GetSafeNormal(), InWeapon->GetActorForwardVector()) : -1.0f;
		const FVector LeftPalm = GetLeftPalmLocal(InWeapon, HolderMesh);
		HandDetail += FString::Printf(TEXT(" rightLocal=(%.1f,%.1f,%.1f) leftLocal=(%.1f,%.1f,%.1f) palmLocal=(%.1f,%.1f,%.1f) palmGap=%.2f wpnDot=%.2f handDot=%.2f"),
			RightLocal.X, RightLocal.Y, RightLocal.Z, LeftLocal.X, LeftLocal.Y, LeftLocal.Z,
			LeftPalm.X, LeftPalm.Y, LeftPalm.Z, LeftPalmAxisGap(InWeapon, HolderMesh), WpnDot, HandDot);
	}
	TArray<UStaticMeshComponent*> Meshes;
	InWeapon->GetComponents(Meshes);
	int32 VisibleMeshes = 0;
	const FBox VisibleBounds = GetVisibleWeaponBounds(InWeapon);
	FVector BodyScale = FVector::ZeroVector;
	FString BodyMeshName = TEXT("none");
	for (const UStaticMeshComponent* Mesh : Meshes)
	{
		if (Mesh && Mesh->IsVisible() && Mesh->GetStaticMesh())
	{
			++VisibleMeshes;
			const FString MeshName = Mesh->GetName();
			if (MeshName.Contains(TEXT("WeaponMesh")) || BodyMeshName == TEXT("none"))
			{
				BodyMeshName = MeshName;
				BodyScale = Mesh->GetComponentScale();
			}
		}
	}
	const FVector Size = VisibleBounds.IsValid ? VisibleBounds.GetSize() : FVector::ZeroVector;
	const FVector World = InWeapon->GetActorLocation();
	const FVector ExpectedWorld = Marine->GetActorTransform().TransformPositionNoScale(ExpectedOffset);
	FString MaterialDetail = TEXT("none");
	for (const UStaticMeshComponent* Mesh : Meshes)
	{
		if (Mesh && Mesh->IsVisible() && Mesh->GetStaticMesh() && Mesh->GetMaterial(0))
		{
			const UMaterialInterface* Mat = Mesh->GetMaterial(0);
			FLinearColor Tint = FLinearColor::White;
			if (const UMaterialInstanceDynamic* Dyn = Cast<UMaterialInstanceDynamic>(Mat))
			{
				Dyn->GetVectorParameterValue(FMaterialParameterInfo(TEXT("Color")), Tint);
			}
			MaterialDetail = FString::Printf(TEXT("%s tint=(%.2f, %.2f, %.2f)"), *Mat->GetName(), Tint.R, Tint.G, Tint.B);
			break;
		}
	}
	return FString::Printf(
		TEXT("rel=(%.1f, %.1f, %.1f) expected=(%.1f, %.1f, %.1f) world=(%.1f, %.1f, %.1f) visibleMeshes=%d body=%s scale=(%.2f, %.2f, %.2f) bounds=(%.0f, %.0f, %.0f) material=%s attachment=%s %s"),
		Relative.X, Relative.Y, Relative.Z, ExpectedOffset.X, ExpectedOffset.Y, ExpectedOffset.Z,
		World.X, World.Y, World.Z,
		VisibleMeshes, *BodyMeshName, BodyScale.X, BodyScale.Y, BodyScale.Z, Size.X, Size.Y, Size.Z, *MaterialDetail,
		InWeapon->GetRootComponent() && InWeapon->GetRootComponent()->GetAttachParent()
			? *InWeapon->GetRootComponent()->GetAttachParent()->GetName() : TEXT("none"), *HandDetail);
}

void ASRWeaponHoldCaptureTest::SetKey(const FKey& Key, bool bDown)
{
	if (!Key.IsValid() || bDown == DownKeys.Contains(Key))
	{
		return;
	}
	APlayerController* PC = GetPC();
	if (!PC)
	{
		return;
	}
	SRTestInput::SendKey(PC, Key, bDown);
	if (bDown)
	{
		DownKeys.Add(Key);
	}
	else
	{
		DownKeys.Remove(Key);
	}
}

void ASRWeaponHoldCaptureTest::TapKey(const FKey& Key)
{
	SetKey(Key, true);
	if (DownKeys.Contains(Key))
	{
		TapKeys.AddUnique(Key);
	}
}

void ASRWeaponHoldCaptureTest::HoldMove(const FKey& Key)
{
	if (MoveKey == Key)
	{
		return;
	}
	if (MoveKey.IsValid())
	{
		SetKey(MoveKey, false);
	}
	MoveKey = Key;
	if (Key.IsValid())
	{
		SetKey(Key, true);
	}
}

void ASRWeaponHoldCaptureTest::ReleaseAllInput()
{
	HoldMove(FKey());
	for (const FKey& Key : DownKeys)
	{
		if (APlayerController* PC = GetPC())
		{
			SRTestInput::SendKey(PC, Key, false);
		}
	}
	DownKeys.Reset();
	TapKeys.Reset();
}

void ASRWeaponHoldCaptureTest::ProcessTapReleases()
{
	if (TapKeys.Num() == 0)
	{
		return;
	}
	TArray<FKey> ToRelease = MoveTemp(TapKeys);
	TapKeys.Reset();
	for (const FKey& Key : ToRelease)
	{
		SetKey(Key, false);
	}
}

APlayerController* ASRWeaponHoldCaptureTest::GetPC() const
{
	return Marine.IsValid() ? Cast<APlayerController>(Marine->GetController()) : nullptr;
}

void ASRWeaponHoldCaptureTest::SetHandCloseupHudHidden(bool bHide)
{
	APlayerController* PC = GetPC();
	AHUD* Hud = PC ? PC->GetHUD() : nullptr;
	if (bHide)
	{
		if (Hud && !bHandCloseupHudHidden)
		{
			bHandCloseupHudWasShown = Hud->bShowHUD != 0;
			bHandCloseupHudHidden = true;
		}
		if (Hud && bHandCloseupHudHidden)
		{
			Hud->bShowHUD = false;
		}
		return;
	}
	if (bHandCloseupHudHidden && Hud)
	{
		Hud->bShowHUD = bHandCloseupHudWasShown;
	}
	bHandCloseupHudHidden = false;
}

ASRCoverActor* ASRWeaponHoldCaptureTest::FindCoverByLabel(const FString& Fragment) const
{
	UWorld* World = GetWorld();
	if (!World)
	{
		return nullptr;
	}
	for (TActorIterator<ASRCoverActor> It(World); It; ++It)
	{
		if (It->GetActorNameOrLabel().Contains(Fragment))
		{
			return *It;
		}
	}
	return nullptr;
}

void ASRWeaponHoldCaptureTest::PrepareMarineAt(const FVector& Location, float YawDegrees)
{
	if (!Marine.IsValid())
	{
		return;
	}
	ReleaseAllInput();
	if (USRCoverComponent* Cover = Marine->GetCoverComponent())
	{
		Cover->ExitCover();
	}
	if (UCharacterMovementComponent* Move = Marine->GetCharacterMovement())
	{
		Move->StopMovementImmediately();
		Move->SetMovementMode(MOVE_Walking);
	}
	Marine->SetActorLocation(Location, false, nullptr, ETeleportType::TeleportPhysics);
	Marine->SetActorRotation(FRotator(0.0f, YawDegrees, 0.0f));
	if (AController* Controller = Marine->GetController())
	{
		Controller->SetControlRotation(FRotator(0.0f, YawDegrees, 0.0f));
	}
}

void ASRWeaponHoldCaptureTest::StartWeaponCase()
{
	const FWeaponCase& Case = Cases[CaseIndex];
	FamilyName = Case.FamilyName;
	USRWeaponInventoryComponent* Inventory = Marine->GetWeaponInventory();
	if (Inventory && !Inventory->OwnsWeapon(Case.WeaponId))
	{
		Inventory->AddOwnedWeapon(Case.WeaponId);
	}
	const bool bEquipped = Marine->EquipWeaponById(Case.WeaponId);
	Weapon = Marine->GetEquippedWeapon();
	// Open south lane with no cover between the Marine and the capture camera.
	PrepareMarineAt(FVector(-1400.0f, -1300.0f, 100.0f), 0.0f);
	LogStep(TEXT("equip"), FString::Printf(TEXT("case=%d/%d family=%s weapon=%s equipped=%d actor=%s"),
		CaseIndex + 1, Cases.Num(), *FamilyName, *Case.WeaponId.ToString(), bEquipped ? 1 : 0,
		Weapon.IsValid() ? *Weapon->GetName() : TEXT("none")));
	bWalkBodySeen = false;
	bRunBodySeen = false;
	bSprintBodySeen = false;
	LocomotionMinAimDot = 1.0f;
	LocomotionMaxAbsPitch = 0.0f;
	SprintMinAimDot = 1.0f;
	SprintMaxAbsPitch = 0.0f;
	bLocomotionAimSampled = false;
	bSprintAimSampled = false;
	WalkSupportGap = 0.0f;
	WalkFingerCurl = 0.0f;
	WalkRightFingerCurl = 0.0f;
	RunSupportGap = 0.0f;
	RunFingerCurl = 0.0f;
	RunRightFingerCurl = 0.0f;
	WalkLeftOffMin = 1000.0f;
	RunLeftOffMin = 1000.0f;
	LocomotionRunStateTime = 0.0f;
	LocomotionRunTicks = 0;
	LocomotionWalkStateTime = 0.0f;
	LocomotionWalkTicks = 0;
	bWalkHandSampled = false;
	bRunHandSampled = false;
	bWalkArmChecked = false;
	IdleHoldTicks = 0;
	IdleHoldStateTime = 0.0f;
	SprintHoldTicks = 0;
	SprintHoldStateTime = 0.0f;
	IdleCheckTicks = 0;
	IdleCheckStateTime = 0.0f;
	SprintCheckTicks = 0;
	SprintCheckStateTime = 0.0f;
	BeginPhase(EPhase::IdleSettle, 0.65f);
}

void ASRWeaponHoldCaptureTest::StartHighCover()
{
	// Long guns test the 150 cm medium wall (raised hold, fire blocked without a lean). The
	// pistol is too short for the raised hold, so it tests the 160 cm tall wall and must stay
	// under the rim.
	const ESRWeaponFamily HighFamily = Cases.IsValidIndex(CaseIndex) ? Cases[CaseIndex].Family : ESRWeaponFamily::Rifle;
	HighCover = FindCoverByLabel(HighFamily == ESRWeaponFamily::Pistol ? TEXT("High_B") : TEXT("High_F"));
	if (!HighCover.IsValid() || !Marine.IsValid())
	{
		Check(false, FString::Printf(TEXT("%s standing cover aim loop clears cover in the right hand"), *FamilyName),
			TEXT("high cover missing"));
		Finish();
		return;
	}
	USRCoverComponent* Cover = Marine->GetCoverComponent();
	const FVector Normal = HighCover->GetCoverNormal();
	const FVector Stand = HighCover->GetCoverOrigin() + Normal * 150.0f;
	PrepareMarineAt(FVector(Stand.X, Stand.Y, 100.0f), (-Normal).Rotation().Yaw);
	StandingPoseChanges = GetWeaponAnim() ? GetWeaponAnim()->GetPoseChangeCount() : 0;
	StandingTopZ.Reset();
	StandingCenterZ.Reset();
	StandingHandGap.Reset();
	StandingPalmGap.Reset();
	StandingLeftCurl.Reset();
	StandingRightCurl.Reset();
	StandingAimDot.Reset();
	StandingAimPitch.Reset();
	HighClearance.Reset();
	HighSlabGap.Reset();
	HoldMove(EKeys::W);
	LogStep(TEXT("approach high cover"), FString::Printf(TEXT("family=%s cover=%s"),
		*FamilyName, *HighCover->GetActorNameOrLabel()));
	BeginPhase(EPhase::HighApproach, 0.5f);
}

void ASRWeaponHoldCaptureTest::StartLowCover()
{
	if (!LowCover.IsValid() || !Marine.IsValid())
	{
		Check(false, TEXT("Crouching cover pose displays and transitions"), TEXT("low cover missing"));
		Finish();
		return;
	}
	const FVector Normal = LowCover->GetCoverNormal();
	const FVector Stand = LowCover->GetCoverOrigin() + Normal * 150.0f;
	PrepareMarineAt(FVector(Stand.X, Stand.Y, 100.0f), (-Normal).Rotation().Yaw);
	CrouchingPoseChanges = GetWeaponAnim() ? GetWeaponAnim()->GetPoseChangeCount() : 0;
	HoldMove(EKeys::W);
	LogStep(TEXT("approach low cover"), FString::Printf(TEXT("family=%s cover=%s"),
		*FamilyName, *LowCover->GetActorNameOrLabel()));
	BeginPhase(EPhase::LowApproach, 0.5f);
}

void ASRWeaponHoldCaptureTest::StartTallCover()
{
	if (!WallCover.IsValid() || !Marine.IsValid())
	{
		Check(false, FString::Printf(TEXT("%s tall cover wall keeps the weapon behind the face in the low-ready hold"), *FamilyName),
			TEXT("tall wall cover missing"));
		Finish();
		return;
	}
	const FVector Normal = WallCover->GetCoverNormal();
	const FVector Stand = WallCover->GetCoverOrigin() + Normal * 150.0f;
	PrepareMarineAt(FVector(Stand.X, Stand.Y, 100.0f), (-Normal).Rotation().Yaw);
	TallPoseChanges = GetWeaponAnim() ? GetWeaponAnim()->GetPoseChangeCount() : 0;
	TallClearance.Reset();
	TallTopZ.Reset();
	TallHandGap.Reset();
	TallPalmGap.Reset();
	TallLeftCurl.Reset();
	TallRightCurl.Reset();
	HoldMove(EKeys::W);
	LogStep(TEXT("approach tall cover"), FString::Printf(TEXT("family=%s cover=%s height=%.0f"), *FamilyName,
		*WallCover->GetActorNameOrLabel(), WallCover->CoverHeight));
	BeginPhase(EPhase::TallApproach, 0.5f);
}

// Headless mode has no renderer, so skeletal meshes are never "recently rendered" and their
// animation and bone transforms stop ticking. Force the pose refresh on every mesh.
static void ForceHeadlessSkeletalTick(UWorld* World)
{
	if (!World)
	{
		return;
	}
	for (TActorIterator<AActor> ActorIt(World); ActorIt; ++ActorIt)
	{
		TInlineComponentArray<USkeletalMeshComponent*> Meshes;
		ActorIt->GetComponents(Meshes);
		for (USkeletalMeshComponent* Mesh : Meshes)
		{
			Mesh->VisibilityBasedAnimTickOption = EVisibilityBasedAnimTickOption::AlwaysTickPoseAndRefreshBones;
			Mesh->bEnableUpdateRateOptimizations = false;
		}
	}
}

void ASRWeaponHoldCaptureTest::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	if (bFinished)
	{
		return;
	}

	if (bHeadless)
	{
		ForceHeadlessSkeletalTick(GetWorld());
	}
	ProcessTapReleases();
	TotalTime += DeltaSeconds;
	PhaseTime += DeltaSeconds;

				const bool bClipMode = FParse::Param(FCommandLine::Get(), TEXT("SRWeaponClipCapture"));
	if (TotalTime > (bClipMode ? 240.0f : 100.0f))
	{
		if (bClipMode)
		{
			FinishClipShowcase();
		}
		else
		{
			Check(false, TEXT("weapon hold capture complete"), TEXT("timed out after 100 s"));
			Finish();
		}
		return;
	}

	if (!Marine.IsValid())
	{
		Marine = Cast<ASRMarineCharacter>(UGameplayStatics::GetPlayerCharacter(this, 0));
		if (!Marine.IsValid())
		{
			return;
		}
		if (bClipMode)
		{
			bClipShowcase = true;
			return;
		}
		HighCover = FindCoverByLabel(TEXT("High_F"));
		LowCover = FindCoverByLabel(TEXT("Low_A"));
		WallCover = FindCoverByLabel(TEXT("Cover_Wall_D"));
		Cases = {
			{ TEXT("service_mag_pistol"), TEXT("Pistol"), ESRWeaponFamily::Pistol },
			{ TEXT("standard_assault_rifle"), TEXT("Rifle"), ESRWeaponFamily::Rifle },
			{ TEXT("breach_shotgun"), TEXT("Shotgun"), ESRWeaponFamily::Shotgun },
			{ TEXT("bolt_action_sniper"), TEXT("Sniper"), ESRWeaponFamily::Sniper }
		};
		if (!HighCover.IsValid() || !LowCover.IsValid() || !WallCover.IsValid() || Cases.IsEmpty())
		{
			Check(false, TEXT("weapon hold capture setup"), FString::Printf(TEXT("high=%s low=%s wall=%s cases=%d"),
				HighCover.IsValid() ? TEXT("yes") : TEXT("no"), LowCover.IsValid() ? TEXT("yes") : TEXT("no"),
				WallCover.IsValid() ? TEXT("yes") : TEXT("no"), Cases.Num()));
			Finish();
			return;
		}
		Check(true, TEXT("weapon hold capture setup"), FString::Printf(TEXT("high=%s low=%s wall=%s families=%d"),
			*HighCover->GetActorNameOrLabel(), *LowCover->GetActorNameOrLabel(), *WallCover->GetActorNameOrLabel(), Cases.Num()));
		// The armor tier comes from the preset on the command line (-SRLoadoutPreset). Tag each
		// hold frame and the report with it so Light, Medium and Heavy runs do not overlap.
		const ESRArmorTier CaptureTier = Marine->GetArmorTier();
		const TCHAR* CaptureTierName = CaptureTier == ESRArmorTier::Light ? TEXT("Light")
			: (CaptureTier == ESRArmorTier::Heavy ? TEXT("Heavy") : TEXT("Medium"));
		ArmorTag = CaptureTierName;
		const USkeletalMesh* MarineMesh = (Marine->GetMesh() && Marine->GetMesh()->GetSkeletalMeshAsset())
			? Marine->GetMesh()->GetSkeletalMeshAsset() : nullptr;
		const FString MarineMeshName = MarineMesh ? MarineMesh->GetName() : TEXT("none");
		const FString ExpectedArmorMesh = FString::Printf(TEXT("SK_Chr_Marine_%s"), CaptureTierName);
		Check(MarineMeshName == ExpectedArmorMesh, TEXT("Marine armor mesh matches the capture tier"),
			FString::Printf(TEXT("tier=%s mesh=%s expected=%s"), CaptureTierName, *MarineMeshName, *ExpectedArmorMesh));
		FString BodyAssetDetail;
		const bool bBodyAssetsOk = CheckAllBodyMontageAssets(BodyAssetDetail);
		Check(bBodyAssetsOk, TEXT("all family body montages load on the Marine skeleton"), BodyAssetDetail);
		FString WeaponModelDetail;
		const bool bWeaponModelsOk = CheckAllWeaponModels(WeaponModelDetail);
		Check(bWeaponModelsOk, TEXT("all 12 Meshy weapon models load on the barrel axis"), WeaponModelDetail);
		FString EnemyAssetDetail;
		const bool bEnemyAssetsOk = CheckAllEnemyAssets(EnemyAssetDetail);
		Check(bEnemyAssetsOk, TEXT("all rigged enemies and shared clips load"), EnemyAssetDetail);
		bool bFingerWeightsOk = false;
		const FString FingerWeightDetail = CheckEnemyFingerWeights(bFingerWeightsOk);
		Check(bFingerWeightsOk, TEXT("enemy rig finger skin weights match the source rigs"), FingerWeightDetail);
		StartWeaponCase();
		return;
	}

	if (bClipShowcase)
	{
		TickClipShowcase(DeltaSeconds);
		return;
	}

	if (Phase == EPhase::IdleSettle || Phase == EPhase::IdleShotWait || Phase == EPhase::IdleFrontShotWait
		|| Phase == EPhase::IdleSideShotWait
		|| Phase == EPhase::LocomotionMove || Phase == EPhase::LocomotionShotWait || Phase == EPhase::SprintMove
		|| Phase == EPhase::SprintShotWait || UsesCoverCamera())
	{
		UpdateCamera();
	}

	const USRWeaponAnimComponent* Anim = GetWeaponAnim();
	const ASRWeaponBase* CurrentWeapon = GetWeapon();
	USRCoverComponent* Cover = Marine->GetCoverComponent();
	const FWeaponCase& Case = Cases.IsValidIndex(CaseIndex) ? Cases[CaseIndex] : Cases[0];

	// Track the Walk and Run states before the aim and hand samples, so both use the same
	// tick count and elapsed-time settle window.
	const bool bLocomotionPhase = Phase == EPhase::LocomotionMove || Phase == EPhase::LocomotionShotWait;
	bool bLocomotionWalkTick = false;
	bool bLocomotionRunTick = false;
	if (bLocomotionPhase && Marine.IsValid())
	{
		const FString LocomotionState = Marine->GetBodyAnimationStateName();
		bLocomotionWalkTick = LocomotionState == TEXT("Walk");
		bLocomotionRunTick = LocomotionState == TEXT("Run");
		LocomotionWalkTicks = bLocomotionWalkTick ? LocomotionWalkTicks + 1 : 0;
		LocomotionRunTicks = bLocomotionRunTick ? LocomotionRunTicks + 1 : 0;
		LocomotionWalkStateTime = LocomotionWalkTicks > 1 ? LocomotionWalkStateTime + DeltaSeconds : 0.0f;
		LocomotionRunStateTime = LocomotionRunTicks > 1 ? LocomotionRunStateTime + DeltaSeconds : 0.0f;
	}
	const bool bWalkSettled = LocomotionWalkTicks > 2 && LocomotionWalkStateTime >= 0.12f;
	const bool bRunSettled = LocomotionRunTicks >= 2 && LocomotionRunStateTime >= 0.12f;

	// Idle and Sprint reference holds wait for the same settled window as Walk and Run:
	// fresh ticks plus 0.12 s once the target pose is active. Reference-hold families wait
	// longer so the arm pose finishes blending before the frame and check run.
	const bool bReferenceHoldFamily = HasReferenceHold(Case.Family);
	const float HoldSettleSeconds = bReferenceHoldFamily ? ReferenceHoldSettleSeconds : 0.12f;
	const bool bIdleHoldTick = Phase == EPhase::IdleSettle && CurrentWeapon && Anim && Marine.IsValid()
		&& Anim->GetCurrentPose() == ESRWeaponHeldPose::Idle && IsBodyStateActive(TEXT("Idle"));
	IdleHoldTicks = bIdleHoldTick ? IdleHoldTicks + 1 : 0;
	IdleHoldStateTime = IdleHoldTicks > 1 ? IdleHoldStateTime + DeltaSeconds : 0.0f;
	const bool bIdleHoldSettled = IdleHoldTicks > 2 && IdleHoldStateTime >= HoldSettleSeconds;
	const bool bSprintHoldTick = Phase == EPhase::SprintMove && CurrentWeapon && Anim && Marine.IsValid()
		&& Anim->GetCurrentPose() == ESRWeaponHeldPose::LocomotionSprint && IsBodyStateActive(TEXT("Sprint"));
	SprintHoldTicks = bSprintHoldTick ? SprintHoldTicks + 1 : 0;
	SprintHoldStateTime = SprintHoldTicks > 1 ? SprintHoldStateTime + DeltaSeconds : 0.0f;
	const bool bSprintHoldSettled = SprintHoldTicks > 2 && SprintHoldStateTime >= HoldSettleSeconds;

	// A second short gate inside the idle and sprint wait phases keeps slow frames from
	// sampling an arm blend: the check needs fresh ticks and elapsed time with the pose active.
	const bool bIdleCheckTick = (Phase == EPhase::IdleShotWait || Phase == EPhase::IdleFrontShotWait
		|| Phase == EPhase::IdleSideShotWait) && CurrentWeapon && Anim && Marine.IsValid()
		&& Anim->GetCurrentPose() == ESRWeaponHeldPose::Idle && IsBodyStateActive(TEXT("Idle"));
	IdleCheckTicks = bIdleCheckTick ? IdleCheckTicks + 1 : 0;
	IdleCheckStateTime = IdleCheckTicks > 1 ? IdleCheckStateTime + DeltaSeconds : 0.0f;
	const bool bIdleCheckSettled = IdleCheckTicks > 2 && IdleCheckStateTime >= ReferenceCheckSettleSeconds;
	const bool bSprintCheckTick = Phase == EPhase::SprintShotWait && CurrentWeapon && Anim && Marine.IsValid()
		&& Anim->GetCurrentPose() == ESRWeaponHeldPose::LocomotionSprint && IsBodyStateActive(TEXT("Sprint"));
	SprintCheckTicks = bSprintCheckTick ? SprintCheckTicks + 1 : 0;
	SprintCheckStateTime = SprintCheckTicks > 1 ? SprintCheckStateTime + DeltaSeconds : 0.0f;
	const bool bSprintCheckSettled = SprintCheckTicks > 2 && SprintCheckStateTime >= ReferenceCheckSettleSeconds;
	const bool bReferenceSettleTimedOut = bReferenceHoldFamily
		&& PhaseTime >= ReferenceHoldSettleMaxSeconds;
	const bool bIdleGateFallback = (Phase == EPhase::IdleSettle || Phase == EPhase::IdleShotWait
		|| Phase == EPhase::IdleFrontShotWait || Phase == EPhase::IdleSideShotWait)
		&& PhaseTime >= IdleHoldFallbackSeconds;

	if (CurrentWeapon && Anim)
	{
		const ESRWeaponHeldPose Pose = Anim->GetCurrentPose();
		// Sample the Run aim only after the Run pose has settled, on the same tick and time
		// window as the Run hand sample. The first Run frames still show the walk pose.
		const bool bRunAim = Pose == ESRWeaponHeldPose::LocomotionRun && bRunSettled && bLocomotionPhase;
		const bool bSprintAim = Pose == ESRWeaponHeldPose::LocomotionSprint
			&& (Phase == EPhase::SprintMove || Phase == EPhase::SprintShotWait);
		if (bRunAim || bSprintAim)
		{
			const FVector WeaponForward = CurrentWeapon->GetActorForwardVector().GetSafeNormal();
			const float AimDot = FVector::DotProduct(WeaponForward, Marine->GetActorForwardVector().GetSafeNormal());
			const FVector WeaponLocal = Marine->GetActorTransform().InverseTransformVectorNoScale(WeaponForward);
			const float AbsPitch = FMath::Abs(WeaponLocal.Rotation().Pitch);
			if (bRunAim)
			{
				LocomotionMinAimDot = FMath::Min(LocomotionMinAimDot, AimDot);
				LocomotionMaxAbsPitch = FMath::Max(LocomotionMaxAbsPitch, AbsPitch);
				bLocomotionAimSampled = true;
			}
			else
			{
				SprintMinAimDot = FMath::Min(SprintMinAimDot, AimDot);
				SprintMaxAbsPitch = FMath::Max(SprintMaxAbsPitch, AbsPitch);
				bSprintAimSampled = true;
			}
		}
	}

	// Sample the high-wall medium cover loop through the settle. Medium cover within the raised
	// limit uses the raised standing hold: the weapon stays level and its top must clear the rim
	// by the rim clearance rule. The pistol is too short for the raised hold and keeps the
	// low-ready crouch: its top must stay the rim clearance under the rim.
	const bool bPistolHold = Case.Family == ESRWeaponFamily::Pistol;
	if (Phase == EPhase::HighSettle && PhaseTime >= 0.05f && CurrentWeapon && Anim && Marine.IsValid()
		&& Anim->GetCurrentPose() == (bPistolHold ? ESRWeaponHeldPose::CoverCrouching : ESRWeaponHeldPose::CoverStanding)
		&& IsBodyStateActive(bPistolHold ? TEXT("CoverCrouching") : TEXT("CoverStanding")) && HighCover.IsValid())
	{
		const FBox LoopBounds = GetVisibleWeaponBounds(CurrentWeapon);
		const USkeletalMeshComponent* LoopMesh = Marine->GetMesh();
		if (LoopBounds.IsValid && LoopMesh)
		{
			HighClearance.Add(WeaponFaceClearance(CurrentWeapon, HighCover.Get()));
			StandingTopZ.Add(LoopBounds.Max.Z);
			StandingCenterZ.Add(LoopBounds.GetCenter().Z);
			StandingHandGap.Add(FVector::Dist(CurrentWeapon->GetWeaponGripLocation(), LoopMesh->GetSocketLocation(TEXT("hand_r"))));
			StandingPalmGap.Add(LeftPalmAxisGap(CurrentWeapon, LoopMesh));
			StandingLeftCurl.Add(FingerCurlRatio(LoopMesh, TEXT("l")));
			StandingRightCurl.Add(FingerCurlRatio(LoopMesh, TEXT("r")));
			HighSlabGap.Add(WeaponSlabGap(CurrentWeapon, HighCover.Get()));
		}
	}

	// Sample the tall-wall cover loop: the low-ready weapon must stay behind the wall face
	// and below the rim while the body holds the crouch clip.
	if ((Phase == EPhase::TallSettle || Phase == EPhase::TallShotWait) && PhaseTime >= 0.05f && CurrentWeapon && Anim && Marine.IsValid()
		&& Anim->GetCurrentPose() == ESRWeaponHeldPose::CoverCrouching
		&& IsBodyStateActive(TEXT("CoverCrouching")) && WallCover.IsValid())
	{
		const FBox LoopBounds = GetVisibleWeaponBounds(CurrentWeapon);
		const USkeletalMeshComponent* LoopMesh = Marine->GetMesh();
		if (LoopBounds.IsValid && LoopMesh)
		{
			TallClearance.Add(WeaponFaceClearance(CurrentWeapon, WallCover.Get()));
			TallTopZ.Add(LoopBounds.Max.Z);
			TallHandGap.Add(FVector::Dist(CurrentWeapon->GetWeaponGripLocation(), LoopMesh->GetSocketLocation(TEXT("hand_r"))));
			TallPalmGap.Add(LeftPalmAxisGap(CurrentWeapon, LoopMesh));
			TallLeftCurl.Add(FingerCurlRatio(LoopMesh, TEXT("l")));
			TallRightCurl.Add(FingerCurlRatio(LoopMesh, TEXT("r")));
		}
	}

	if (Phase == EPhase::IdleSettle || Phase == EPhase::LocomotionMove || Phase == EPhase::SprintMove
		|| Phase == EPhase::SprintShotWait || Phase == EPhase::HighSettle || Phase == EPhase::LowSettle
		|| Phase == EPhase::TallSettle)
	{
		if (!bBodyPoseSampled && PhaseTime >= 0.04f)
		{
			BodyPoseStart = BodyBoneSignature();
			bBodyPoseSampled = true;
		}
	}
	if (Phase == EPhase::LocomotionMove || Phase == EPhase::SprintMove || Phase == EPhase::SprintShotWait)
	{
		const FString BodyState = Marine->GetBodyAnimationStateName();
		if (BodyState == TEXT("Walk")) bWalkBodySeen = true;
		if (BodyState == TEXT("Run")) bRunBodySeen = true;
		if (BodyState == TEXT("Sprint")) bSprintBodySeen = true;
	}
	if (bLocomotionPhase && CurrentWeapon && Marine.IsValid())
	{
		const USkeletalMeshComponent* HoldMesh = Marine->GetMesh();
		// Walk and Run samples skip the transition ticks and wait 0.12 s after the first
		// settled tick. Aim stays held while Walk starts, then releases so the body can
		// reach Run. The Run hold waits out the blend from the two-hand walk clip.
		if (HoldMesh && (bWalkSettled || (bLocomotionRunTick && bRunSettled)))
		{
			const float Gap = LeftPalmAxisGap(CurrentWeapon, HoldMesh);
			const float Curl = FingerCurlRatio(HoldMesh, TEXT("l"));
			const float RightCurl = FingerCurlRatio(HoldMesh, TEXT("r"));
			const float LeftOffGap = MeasureReferenceHold(CurrentWeapon, HoldMesh, Marine.Get()).LeftPalmGap;
			if (bWalkSettled)
			{
				WalkSupportGap = bWalkHandSampled ? FMath::Max(WalkSupportGap, Gap) : Gap;
				WalkFingerCurl = bWalkHandSampled ? FMath::Max(WalkFingerCurl, Curl) : Curl;
				WalkRightFingerCurl = bWalkHandSampled ? FMath::Max(WalkRightFingerCurl, RightCurl) : RightCurl;
				WalkLeftOffMin = bWalkHandSampled ? FMath::Min(WalkLeftOffMin, LeftOffGap) : LeftOffGap;
				bWalkHandSampled = true;
				if (!bWalkArmChecked)
				{
					bWalkArmChecked = true;
					CheckArmStructure(HoldMesh, FamilyName, TEXT("walk view"));
				}
			}
			else
			{
				RunSupportGap = bRunHandSampled ? FMath::Max(RunSupportGap, Gap) : Gap;
				RunFingerCurl = bRunHandSampled ? FMath::Max(RunFingerCurl, Curl) : Curl;
				RunRightFingerCurl = bRunHandSampled ? FMath::Max(RunRightFingerCurl, RightCurl) : RightCurl;
				RunLeftOffMin = bRunHandSampled ? FMath::Min(RunLeftOffMin, LeftOffGap) : LeftOffGap;
				bRunHandSampled = true;
			}
		}
	}

	switch (Phase)
	{
	case EPhase::IdleSettle:
	{
		if (PhaseTime < PhaseDuration || (!bIdleHoldSettled && !bIdleGateFallback))
		{
			break;
		}
		// Save the standing hold frame before the idle checks move the Marine.
		// BeginPhase clears the shot request, so start the phase before the request.
		BeginPhase(EPhase::IdleShotWait, 0.25f, false);
		// Set the idle camera before the request: the engine takes the frame this tick.
		UpdateCamera();
		RequestShot(FString::Printf(TEXT("WeaponHold_%s_%s_Idle.png"), *ArmorTag, *FamilyName));
		break;
	}

	case EPhase::IdleSideShotWait:
	case EPhase::IdleFrontShotWait:
	case EPhase::IdleShotWait:
	{
		if (!ShotFinished() || PhaseTime < 0.12f || (!bIdleCheckSettled && !bIdleGateFallback))
		{
			break;
		}
		if (Phase == EPhase::IdleShotWait && HasReferenceHold(Case.Family))
		{
			// Pistol, Shotgun and Sniper: a second frame straight from the front shows the
			// across-body angle of the idle hold.
			BeginPhase(EPhase::IdleFrontShotWait, 0.25f, false);
			// Set the front camera before the request: the engine takes the frame this tick.
			UpdateCamera();
			RequestShot(FString::Printf(TEXT("WeaponHold_%s_%s_IdleFront.png"), *ArmorTag, *FamilyName));
			break;
		}
		if (Phase == EPhase::IdleFrontShotWait && HasReferenceHold(Case.Family))
		{
			// Pistol, Shotgun and Sniper: a third frame from the weapon-hand side shows hand
			// contact and the gap between the weapon and the torso.
			BeginPhase(EPhase::IdleSideShotWait, 0.25f, false);
			UpdateCamera();
			RequestShot(FString::Printf(TEXT("WeaponHold_%s_%s_IdleSide.png"), *ArmorTag, *FamilyName));
			break;
		}
		const ESRWeaponHeldPose Expected = ESRWeaponHeldPose::Idle;
		const FString ExpectedName = SRWeaponCatalog::GetPoseName(Expected, Case.Family);
		bIdlePoseOk = CurrentWeapon && Anim && Anim->GetCurrentPose() == Expected
			&& Anim->GetCurrentPoseName() == ExpectedName;
		const bool bIdleBodyOk = IsBodyStateActive(TEXT("Idle"));
		const float IdlePoseDelta = bBodyPoseSampled ? FVector::Dist(BodyPoseStart, BodyBoneSignature()) : 0.0f;
		Check(bIdlePoseOk, FString::Printf(TEXT("%s idle hold pose is active"), *FamilyName),
			FString::Printf(TEXT("pose=%s expected=%s body=%s idleHoldTicks=%d idleHoldTime=%.3f idleCheckTicks=%d idleCheckTime=%.3f"),
				Anim ? *Anim->GetCurrentPoseName() : TEXT("none"), *ExpectedName, *BodyAnimationDetail(TEXT("Idle")),
				IdleHoldTicks, IdleHoldStateTime, IdleCheckTicks, IdleCheckStateTime));
		Check(bIdleBodyOk && IdlePoseDelta > 0.01f,
			FString::Printf(TEXT("%s idle body animation plays"), *FamilyName),
			FString::Printf(TEXT("boneDelta=%.3f %s"), IdlePoseDelta, *BodyAnimationDetail(TEXT("Idle"))));
		const FString IdleMount = WeaponMountDetail(CurrentWeapon, Anim);
		const USkeletalMeshComponent* IdleMesh = Marine->GetMesh();
		const FVector IdleHandDir = IdleMesh && IdleMesh->GetBoneIndex(FName(TEXT("hand_l"))) != INDEX_NONE
			? IdleMesh->GetSocketLocation(FName(TEXT("hand_l"))) - IdleMesh->GetSocketLocation(FName(TEXT("hand_r"))) : FVector::ZeroVector;
		// Long guns rest the left hand under the barrel ahead of the right hand. The pistol
		// wraps both hands together at the grip: the left wrist sits just ahead of, below
		// and to the left of the right wrist, with the closed fingers around the right hand.
		const FVector IdleHandLocal = Marine->GetActorTransform().InverseTransformVectorNoScale(IdleHandDir);
		const float IdleHandSep = IdleHandDir.Size();
		const bool bIdleHandsOk = CurrentWeapon && (Case.Family == ESRWeaponFamily::Pistol
			? (IdleHandSep > 1.0f && IdleHandSep < 6.0f
				&& IdleHandLocal.X > 0.5f && IdleHandLocal.Y < -0.2f && IdleHandLocal.Z < -0.2f)
			: (IdleHandDir.SizeSquared() > 36.0f
				&& FVector::DotProduct(IdleHandDir.GetSafeNormal(), CurrentWeapon->GetActorForwardVector()) > 0.85f));
		const bool bIdleAlignOk = bIdleHandsOk
			&& FVector::DotProduct(CurrentWeapon->GetActorForwardVector(), Marine->GetActorForwardVector()) > 0.90f;
		const float IdlePalmGap = LeftPalmAxisGap(CurrentWeapon, IdleMesh);
		const float IdleFingerCurl = FingerCurlRatio(IdleMesh, TEXT("l"));
		const float IdleRightFingerCurl = FingerCurlRatio(IdleMesh, TEXT("r"));
		const FVector IdleBounds = GetVisibleWeaponBounds(CurrentWeapon).GetSize();
		// A pistol is hand-sized: its visible body length must match the catalog length
		// (the Light service pistol is 23.5 cm, half of the first pass 47 cm body).
		const FSRWeaponDefinition* IdleWeaponDef = CurrentWeapon ? SRWeaponCatalog::FindWeapon(CurrentWeapon->GetCatalogWeaponId()) : nullptr;
		const float IdleCatalogLength = IdleWeaponDef ? IdleWeaponDef->LengthCm : 0.0f;
		const bool bPistolSizeOk = Case.Family != ESRWeaponFamily::Pistol
			|| (IdleCatalogLength > 0.0f && FMath::IsNearlyEqual(IdleBounds.X, IdleCatalogLength, 1.0f));
		// Pistol, Shotgun and Sniper follow their reference hold instead of the shared two-hand
		// shoulder-line rule: the reference hold check below covers the left hand and the weapon
		// direction, so the right-hand check keeps only the right hand grip and the pistol size.
		const bool bReferenceHold = HasReferenceHold(Case.Family);
		const FString IdleFrame = FString::Printf(TEXT("WeaponHold_%s_%s_Idle.png"), *ArmorTag, *FamilyName);
		const bool bIdleFrame = bHeadless || ShotFileOnDisk(IdleFrame);
		const bool bIdleHandOk = CurrentWeapon && CurrentWeapon->IsUsingRealWeaponMesh()
			&& CurrentWeapon->IsWeaponHeldInHand() && CurrentWeapon->GetWeaponMountBone() == FName(TEXT("hand_r"))
			&& CurrentWeapon->GetRootComponent() && CurrentWeapon->GetRootComponent()->GetAttachParent() == Marine->GetMesh()
			&& CurrentWeapon->GetRootComponent()->GetAttachSocketName() == FName(TEXT("hand_r"))
			&& CurrentWeapon->IsUsingHandMount()
			&& FVector::Dist(CurrentWeapon->GetWeaponGripLocation(), Marine->GetMesh()->GetSocketLocation(TEXT("hand_r"))) < 8.0f
			&& IdleRightFingerCurl < 0.75f && bPistolSizeOk
			&& (bReferenceHold || (IdlePalmGap < 4.5f && IdleFingerCurl < 0.75f));
		Check(bIdleHandOk && (bReferenceHold || bIdleAlignOk), FString::Printf(TEXT("%s Meshy weapon sits on the animated right hand"), *FamilyName),
			IdleMount + FString::Printf(TEXT(" palmGap=%.2f leftCurl=%.2f rightCurl=%.2f handSep=%.2f handLocal=(%.1f,%.1f,%.1f) sizeOk=%d"), IdlePalmGap, IdleFingerCurl, IdleRightFingerCurl, IdleHandSep, IdleHandLocal.X, IdleHandLocal.Y, IdleHandLocal.Z, bPistolSizeOk ? 1 : 0));
		if (bReferenceHold)
		{
			const FReferenceHoldMeasure IdleRef = MeasureReferenceHold(CurrentWeapon, IdleMesh, Marine.Get());
			Check(ReferenceHoldOk(Case.Family, IdleRef),
				FString::Printf(TEXT("%s idle hold matches the reference hold: %s"), *FamilyName, ReferenceHoldLabel(Case.Family)),
				ReferenceHoldDetail(Case.Family, IdleRef) + TEXT(" ") + IdleMount);
		}
		if (Case.Family == ESRWeaponFamily::Pistol)
		{
			const SRHeavyPistolGap::FClearance Clearance = SRHeavyPistolGap::Measure(CurrentWeapon, Marine->GetMesh(), Marine.Get());
			Check(SRHeavyPistolGap::bPistolClearanceOk(Clearance),
				FString::Printf(TEXT("%s pistol right hand and pistol clear the chest armor at idle"), *ArmorTag),
				SRHeavyPistolGap::ClearanceDetail(Clearance));
			Check(SRHeavyPistolGap::bPistolBoxOverlapOk(Clearance),
				FString::Printf(TEXT("%s pistol idle weapon box does not overlap chest or shoulder armor"), *ArmorTag),
				SRHeavyPistolGap::BoxOverlapDetail(Clearance));
			Check(SRHeavyPistolGap::bHandBoxOverlapOk(Clearance),
				FString::Printf(TEXT("%s pistol idle right hand stays clear of chest and shoulder armor"), *ArmorTag),
				SRHeavyPistolGap::HandBoxOverlapDetail(Clearance));
		}
		CheckArmStructure(IdleMesh, FamilyName, TEXT("idle view"));
		Check(bIdleFrame, FString::Printf(TEXT("%s idle hold frame saved"), *FamilyName), IdleFrame);
		if (bReferenceHold)
		{
			const FString IdleFrontFrame = FString::Printf(TEXT("WeaponHold_%s_%s_IdleFront.png"), *ArmorTag, *FamilyName);
			Check(bHeadless || ShotFileOnDisk(IdleFrontFrame),
				FString::Printf(TEXT("%s idle front view frame saved"), *FamilyName), IdleFrontFrame);
		}
		IdleOffset = Anim ? Anim->GetLastAppliedLocationOffset() : FVector::ZeroVector;
		LogStep(TEXT("idle settled"), SamplePoseDetail(TEXT("idle")) + TEXT(" ") + IdleMount);
		LocomotionStart = Marine->GetActorLocation();
		LocomotionPoseChanges = Anim ? Anim->GetPoseChangeCount() : 0;
		// Hold aim through the start of movement: aimed movement keeps the Walk body state
		// and the walk weapon pose active for the whole start, instead of the brief Walk
		// step during un-aimed acceleration. LocomotionMove releases aim to reach Run.
		SetKey(EKeys::RightMouseButton, true);
		bLocomotionAimReleased = false;
		BeginPhase(EPhase::LocomotionMove, 0.75f);
		break;
	}

	case EPhase::LocomotionMove:
	{
		if (!bPhaseActed && PhaseTime >= 0.03f)
		{
			bPhaseActed = true;
			HoldMove(EKeys::W);
		}
		if (Anim)
		{
			if (PhaseTime >= 0.20f && LocomotionOffsetA.IsNearlyZero())
			{
				LocomotionOffsetA = Anim->GetLastAppliedLocationOffset();
			}
			if (PhaseTime >= 0.42f)
			{
				LocomotionOffsetB = Anim->GetLastAppliedLocationOffset();
			}
		}
		if (bPhaseActed && !bLocomotionAimReleased
			&& (bWalkHandSampled || PhaseTime >= 0.90f))
		{
			bLocomotionAimReleased = true;
			SetKey(EKeys::RightMouseButton, false);
		}
		if (PhaseTime >= PhaseDuration && ((bRunHandSampled && bLocomotionAimSampled) || PhaseTime >= 2.5f))
		{
			BeginPhase(EPhase::LocomotionShotWait, 0.25f, false);
			RequestShot(FString::Printf(TEXT("WeaponHold_%s_%s_Locomotion.png"), *ArmorTag, *FamilyName));
		}
		break;
	}

	case EPhase::LocomotionShotWait:
	{
		if (!ShotFinished() || PhaseTime < 0.12f)
		{
			break;
		}
		const float Moved = FVector::Dist2D(Marine->GetActorLocation(), LocomotionStart);
		const FString ExpectedName = SRWeaponCatalog::GetPoseName(ESRWeaponHeldPose::LocomotionRun, Case.Family);
		const TArray<FString> Extra = { SamplePoseDetail(TEXT("locomotion")), WeaponMountDetail(CurrentWeapon, Anim) };
		const bool bPoseOk = CurrentWeapon && Anim
			&& Anim->GetCurrentPose() == ESRWeaponHeldPose::LocomotionRun
			&& Anim->GetCurrentPoseName() == ExpectedName
			&& Anim->GetPoseChangeCount() > LocomotionPoseChanges
			&& Anim->GetPoseUpdateCount() > 0;
		const bool bHandHeld = CurrentWeapon && CurrentWeapon->IsWeaponHeldInHand()
			&& CurrentWeapon->GetRootComponent() && CurrentWeapon->GetRootComponent()->GetAttachParent() == Marine->GetMesh()
			&& CurrentWeapon->GetRootComponent()->GetAttachSocketName() == FName(TEXT("hand_r"))
			&& CurrentWeapon->GetWeaponMountBone() == FName(TEXT("hand_r"))
			&& FVector::Dist(CurrentWeapon->GetWeaponGripLocation(), Marine->GetMesh()->GetSocketLocation(TEXT("hand_r"))) < 8.0f;
		const bool bVisibleMount = bHandHeld && CurrentWeapon && Anim
			&& CurrentWeapon->GetRootComponent() && CurrentWeapon->GetRootComponent()->GetAttachParent()
			&& (bHandHeld || FVector::Dist(CurrentWeapon->GetRootComponent()->GetRelativeLocation(),
				CurrentWeapon->GetMountLocation() + Anim->GetLastAppliedLocationOffset()) < 1.0f);
		const bool bBob = !LocomotionOffsetA.Equals(LocomotionOffsetB, 0.01f);
		const bool bFrame = bHeadless || IFileManager::Get().FileExists(*ShotPath(ShotFile));
		const bool bRunBodyOk = IsBodyStateActive(TEXT("Run"));
		const float RunPoseDelta = bBodyPoseSampled ? FVector::Dist(BodyPoseStart, BodyBoneSignature()) : 0.0f;
		const bool bRunAimOk = bLocomotionAimSampled && LocomotionMinAimDot > 0.995f && LocomotionMaxAbsPitch < 3.0f;
		const FString BodyDetail = FString::Printf(TEXT("walkSeen=%d runSeen=%d boneDelta=%.3f %s"),
			bWalkBodySeen ? 1 : 0, bRunBodySeen ? 1 : 0, RunPoseDelta, *BodyAnimationDetail(TEXT("Run")));
		Check(bPoseOk && bVisibleMount && bBob && Moved > 25.0f && bFrame
				&& bWalkBodySeen && bRunBodyOk && RunPoseDelta > 0.01f && bRunAimOk,
			FString::Printf(TEXT("%s locomotion pose displays and the weapon bobs"), *FamilyName),
			FString::Printf(TEXT("moved=%.0f cm bob=(%.2f vs %.2f) frame=%s aimDotMin=%.3f aimPitchMax=%.1f %s %s | %s"),
				Moved, (LocomotionOffsetA - LocomotionOffsetB).Size(), LocomotionOffsetB.Z,
				bFrame ? TEXT("yes") : TEXT("no"), LocomotionMinAimDot, LocomotionMaxAbsPitch,
				*BodyDetail, *FString::Join(Extra, TEXT(" ")), *ShotFile));
		if (Case.Family == ESRWeaponFamily::Pistol)
		{
			// Pistol holds: every clip keeps both hands on the grip with both arms extended
			// (Pistol_Idle, Pistol_Run/Sprint, Pistol_Walk, Pistol_Backpedal, cover).
			// The left palm sits on the pistol box in the wrap (gap 0 cm); the long-gun palm axis
			// gap does not apply to a pistol held at the grip.
			const bool bWalkTwoHand = bWalkHandSampled && WalkLeftOffMin < 8.0f && WalkFingerCurl < 0.75f;
			const bool bRunTwoHand = bRunHandSampled && RunLeftOffMin < 8.0f && RunFingerCurl < 0.75f;
			Check(bWalkTwoHand && bRunTwoHand,
				TEXT("Pistol walk and run keep both hands on the grip with extended arms"),
				FString::Printf(TEXT("walkLeftGap=%.2f walkCurl=%.2f runLeftGap=%.2f runCurl=%.2f"),
					WalkLeftOffMin, WalkFingerCurl, RunLeftOffMin, RunFingerCurl));
		}
		else
		{
			const bool bWalkSupportOk = bWalkHandSampled && WalkSupportGap < 4.5f && WalkFingerCurl < 0.75f;
			const bool bRunSupportOk = bRunHandSampled && RunSupportGap < 4.5f && RunFingerCurl < 0.75f;
			Check(bWalkSupportOk && bRunSupportOk,
				FString::Printf(TEXT("%s walk and run keep the closed left support hand near the weapon"), *FamilyName),
				FString::Printf(TEXT("walkGap=%.2f walkCurl=%.2f runGap=%.2f runCurl=%.2f"),
					WalkSupportGap, WalkFingerCurl, RunSupportGap, RunFingerCurl));
		}
		const bool bWalkRightOk = bWalkHandSampled && WalkRightFingerCurl < 0.75f;
		const bool bRunRightOk = bRunHandSampled && RunRightFingerCurl < 0.75f;
		Check(bWalkRightOk && bRunRightOk,
			FString::Printf(TEXT("%s walk and run keep the closed right trigger hand on the grip"), *FamilyName),
			FString::Printf(TEXT("walkRightCurl=%.2f runRightCurl=%.2f"), WalkRightFingerCurl, RunRightFingerCurl));
		CheckArmStructure(Marine->GetMesh(), FamilyName, TEXT("run view"));
		HoldMove(FKey());
		LogStep(TEXT("locomotion captured"), FString::Printf(TEXT("family=%s action changes %d -> %d"),
			*FamilyName, LocomotionPoseChanges, Anim ? Anim->GetPoseChangeCount() : -1));
		bSprintBodySeen = false;
		BeginPhase(EPhase::SprintMove, 0.26f);
		break;
	}

	case EPhase::SprintMove:
	{
		if (!bPhaseActed && PhaseTime >= 0.03f)
		{
			bPhaseActed = true;
			SetKey(EKeys::LeftShift, true);
			HoldMove(EKeys::W);
			LogStep(TEXT("hold sprint"), FString::Printf(TEXT("family=%s keys=LeftShift+W"), *FamilyName));
		}
		// Take the sprint frame once the sprint pose shows, then finish the checks in the
		// shot wait while the sprint keys stay held.
		const bool bSprintPoseShown = Anim && Anim->GetCurrentPose() == ESRWeaponHeldPose::LocomotionSprint;
		if (PhaseTime >= PhaseDuration && ((bSprintPoseShown && bSprintHoldSettled) || bReferenceSettleTimedOut || PhaseTime >= 1.0f))
		{
			BeginPhase(EPhase::SprintShotWait, 0.25f, false);
			RequestShot(FString::Printf(TEXT("WeaponHold_%s_%s_Sprint.png"), *ArmorTag, *FamilyName));
		}
		break;
	}

	case EPhase::SprintShotWait:
	{
		// Wait for the screenshot request to finish and for the sprint PNG to be fully on disk.
		if (!ShotFinished() || PhaseTime < 0.08f || (!bSprintCheckSettled && !bReferenceSettleTimedOut))
		{
			break;
		}
		const bool bSprintBodyOk = IsBodyStateActive(TEXT("Sprint"));
		const float SprintPoseDelta = bBodyPoseSampled ? FVector::Dist(BodyPoseStart, BodyBoneSignature()) : 0.0f;
		const FString SprintDetail = BodyAnimationDetail(TEXT("Sprint"));
		const bool bSprintFrame = bHeadless || ShotFileOnDisk(ShotFile);
		SetKey(EKeys::LeftShift, false);
		HoldMove(FKey());
		Check(bSprintBodySeen && bSprintBodyOk && SprintPoseDelta > 0.01f && bSprintFrame,
			FString::Printf(TEXT("%s sprint body animation plays"), *FamilyName),
			FString::Printf(TEXT("sprintSeen=%d boneDelta=%.3f frame=%s %s | %s"), bSprintBodySeen ? 1 : 0,
				SprintPoseDelta, bSprintFrame ? TEXT("yes") : TEXT("no"), *SprintDetail, *ShotFile));
		const bool bSprintHandOk = CurrentWeapon && CurrentWeapon->IsUsingRealWeaponMesh()
			&& CurrentWeapon->IsWeaponHeldInHand() && CurrentWeapon->GetWeaponMountBone() == FName(TEXT("hand_r"))
			&& CurrentWeapon->GetRootComponent() && CurrentWeapon->GetRootComponent()->GetAttachParent() == Marine->GetMesh()
			&& CurrentWeapon->GetRootComponent()->GetAttachSocketName() == FName(TEXT("hand_r"))
			&& FVector::Dist(CurrentWeapon->GetWeaponGripLocation(), Marine->GetMesh()->GetSocketLocation(TEXT("hand_r"))) < 8.0f;
		if (HasReferenceHold(Case.Family))
		{
			const FReferenceHoldMeasure SprintRef = MeasureReferenceHold(CurrentWeapon, Marine->GetMesh(), Marine.Get());
			Check(bSprintHandOk && ReferenceHoldOk(Case.Family, SprintRef),
				FString::Printf(TEXT("%s sprint keeps the reference hold: %s"), *FamilyName, ReferenceHoldLabel(Case.Family)),
				FString::Printf(TEXT("handHeld=%d %s %s"),
					bSprintHandOk ? 1 : 0, *ReferenceHoldDetail(Case.Family, SprintRef),
					*WeaponMountDetail(CurrentWeapon, Anim)));
		}
		else
		{
			const bool bSprintAimOk = bSprintAimSampled && SprintMinAimDot > 0.995f && SprintMaxAbsPitch < 3.0f;
			Check(bSprintAimOk && bSprintHandOk,
				FString::Printf(TEXT("%s sprint keeps the weapon aimed forward in the hand"), *FamilyName),
				FString::Printf(TEXT("aimDotMin=%.3f aimPitchMax=%.1f handHeld=%d %s"),
					SprintMinAimDot, SprintMaxAbsPitch, bSprintHandOk ? 1 : 0,
					*WeaponMountDetail(CurrentWeapon, Anim)));
		}
		CheckArmStructure(Marine->GetMesh(), FamilyName, TEXT("sprint view"));
		LogStep(TEXT("sprint captured"), FString::Printf(TEXT("family=%s frame=%s"), *FamilyName, bSprintFrame ? TEXT("yes") : TEXT("no")));
		StartHighCover();
		break;
	}

	case EPhase::HighApproach:
	{
		if (!bPhaseActed && PhaseTime >= 0.15f)
		{
			bPhaseActed = true;
			LogStep(TEXT("press cover high"), FString::Printf(TEXT("family=%s keys=Space"), *FamilyName));
			TapKey(EKeys::SpaceBar);
		}
		if (PhaseTime >= PhaseDuration)
		{
			HoldMove(FKey());
			const bool bEntered = Cover && HighCover.IsValid() && Cover->IsInCover()
				&& Cover->GetCurrentCover() == HighCover.Get();
			LogStep(TEXT("high cover entry"), FString::Printf(TEXT("entered=%d state=%d inCover=%d coverCrouching=%d pose=%s"),
				bEntered ? 1 : 0, Cover ? static_cast<int32>(Cover->GetCoverState()) : -1,
				Marine->IsInCover() ? 1 : 0, Marine->IsCrouchingForCover() ? 1 : 0,
				Anim ? *Anim->GetCurrentPoseName() : TEXT("none")));
			if (!bEntered)
			{
				Check(false, Case.Family == ESRWeaponFamily::Pistol
					? FString::Printf(TEXT("%s high wall keeps the weapon under the rim in the low-ready hold"), *FamilyName)
					: FString::Printf(TEXT("%s medium wall stands in the raised hold and blocks fire over the rim"), *FamilyName),
					TEXT("did not enter high cover"));
				Finish();
				return;
			}
			BeginPhase(EPhase::HighSettle, 1.25f);
		}
		break;
	}

	case EPhase::HighSettle:
	{
		if (PhaseTime < PhaseDuration)
		{
			break;
		}
		// Real trigger key at high cover: gunfire over the top is never allowed, even in the
		// raised standing hold, so the shot must stay blocked without a lean.
		HighTapAmmoBefore = CurrentWeapon ? CurrentWeapon->GetCurrentAmmo() : 0;
		LogStep(TEXT("fire high cover"), FString::Printf(TEXT("family=%s keys=LMB blocked=%d ammo=%d %s"),
			*FamilyName, Marine->IsTallCoverFiringBlocked() ? 1 : 0, HighTapAmmoBefore,
			*SamplePoseDetail(bPistolHold ? TEXT("lowReady") : TEXT("raised"))));
		TapKey(EKeys::LeftMouseButton);
		BeginPhase(EPhase::HighShotWait, 0.40f, false);
		RequestShot(FString::Printf(TEXT("WeaponHold_%s_%s_HighCover.png"), *ArmorTag, *FamilyName));
		break;
	}

	case EPhase::HighShotWait:
	{
		if (!ShotFinished() || PhaseTime < 0.30f)
		{
			break;
		}
		const ESRWeaponHeldPose HeldPose = bPistolHold ? ESRWeaponHeldPose::CoverCrouching : ESRWeaponHeldPose::CoverStanding;
		const TCHAR* HeldState = bPistolHold ? TEXT("CoverCrouching") : TEXT("CoverStanding");
		const FString ExpectedName = SRWeaponCatalog::GetPoseName(HeldPose, Case.Family);
		const TArray<FString> Extra = { SamplePoseDetail(TEXT("high")), WeaponMountDetail(CurrentWeapon, Anim) };
		const bool bPoseOk = CurrentWeapon && Anim
			&& Anim->GetCurrentPose() == HeldPose
			&& Anim->GetCurrentPoseName() == ExpectedName
			&& Anim->GetPoseChangeCount() > StandingPoseChanges;
		const bool bCoverState = Marine->IsInCover() && HighCover.IsValid()
			&& Cover && Cover->GetCurrentCover() == HighCover.Get()
			&& Cover->GetCoverType() == ESRCoverType::High
			&& (bPistolHold ? (Marine->IsCrouchingForCover() && !Marine->IsRaisedCoverStanding())
				: (!Marine->IsCrouchingForCover() && Marine->IsRaisedCoverStanding()));
		const float CoverTop = HighCover.IsValid() ? HighCover->CoverHeight : 0.0f;
		const float RimTopZ = HighCover.IsValid() ? static_cast<float>(HighCover->GetCoverOrigin().Z) + CoverTop : 0.0f;
		const float FaceGap = WeaponFaceClearance(CurrentWeapon, HighCover.Get());
		const FBox HighBounds = GetVisibleWeaponBounds(CurrentWeapon);
		const float HighCenterZ = HighBounds.IsValid ? HighBounds.GetCenter().Z : -1000.0f;
		// Medium cover within the raised limit: the Marine stands in the raised hold and the top of
		// the weapon box clears the rim by the rim clearance rule on every sampled frame. The
		// weapon stays clear of the cover mesh, and the trigger stays blocked over the rim without
		// a lean. The pistol keeps the low-ready crouch under the rim, also blocked.
		const USRTunables& RimTune = USRTunables::Get();
		const float MinTopZ = StandingTopZ.bValid ? StandingTopZ.Min : -1000.0f;
		const float MaxTopZ = StandingTopZ.bValid ? StandingTopZ.Max : 1000.0f;
		const float RimClear = StandingTopZ.bValid ? MinTopZ - RimTopZ : -1000.0f;
		const float UnderRimClear = StandingTopZ.bValid ? RimTopZ - MaxTopZ : -1000.0f;
		const bool bSlabClear = HighSlabGap.bValid && HighSlabGap.Min >= 1.0f;
		const bool bRimRuleOk = bPistolHold
			? (StandingTopZ.bValid && HighClearance.bValid && HighClearance.Min >= 5.0f
				&& FSRCoverMath::HasRimClearance(RimTopZ, MaxTopZ, RimTune.TallCoverRimClearance))
			: (StandingTopZ.bValid && FSRCoverMath::HasRimClearance(MinTopZ, RimTopZ, RimTune.TallCoverRimClearance));
		const bool bClearanceOk = bSlabClear && bRimRuleOk;
		const float HighGripGap = (CurrentWeapon && Marine->GetMesh()
			&& CurrentWeapon->IsWeaponHeldInHand() && Marine->GetMesh()->GetBoneIndex(CurrentWeapon->GetWeaponMountBone()) != INDEX_NONE)
			? FVector::Dist(CurrentWeapon->GetWeaponGripLocation(), Marine->GetMesh()->GetSocketLocation(CurrentWeapon->GetWeaponMountBone())) : 1000.0f;
		const bool bRightHandMount = CurrentWeapon && CurrentWeapon->IsUsingRealWeaponMesh()
			&& CurrentWeapon->IsWeaponHeldInHand() && CurrentWeapon->GetWeaponMountBone() == FName(TEXT("hand_r"))
			&& CurrentWeapon->GetRootComponent() && CurrentWeapon->GetRootComponent()->GetAttachParent() == Marine->GetMesh()
			&& CurrentWeapon->GetRootComponent()->GetAttachSocketName() == FName(TEXT("hand_r"));
		const float HighPalmNow = LeftPalmAxisGap(CurrentWeapon, Marine->GetMesh());
		// The pistol wraps its left hand around the grip: its mirrored palm is not measured here.
		const bool bHighPalmOk = bPistolHold
			|| (HighPalmNow < 4.5f && StandingPalmGap.Max < 4.5f && StandingLeftCurl.Max < 0.75f);
		const bool bHighWeaponOk = bRightHandMount && HighGripGap < 8.0f && StandingHandGap.Max < 8.0f
			&& bHighPalmOk && StandingRightCurl.Max < 0.75f;
		const int32 HighAmmoNow = CurrentWeapon ? CurrentWeapon->GetCurrentAmmo() : -1;
		const bool bHighFireOk = Marine->IsTallCoverFiringBlocked() && CurrentWeapon && HighAmmoNow == HighTapAmmoBefore;
		const bool bFrame = bHeadless || IFileManager::Get().FileExists(*ShotPath(ShotFile));
		const bool bHighBodyOk = IsBodyStateActive(HeldState);
		const float HighPoseDelta = bBodyPoseSampled ? FVector::Dist(BodyPoseStart, BodyBoneSignature()) : 0.0f;
		Check(bPoseOk && bCoverState && bClearanceOk && bHighWeaponOk && bHighFireOk && bFrame
			&& bHighBodyOk && HighPoseDelta > 0.01f,
			bPistolHold
				? FString::Printf(TEXT("%s high wall keeps the weapon under the rim in the low-ready hold"), *FamilyName)
				: FString::Printf(TEXT("%s medium wall stands in the raised hold and blocks fire over the rim"), *FamilyName),
			FString::Printf(TEXT("frame=%s cover=%s height=%.0f rimZ=%.1f raised=%d lowReady=%d pose=%s holdOk=%d rimClear=%.1f (minTopZ=%.1f) underRim=%.1f (maxTopZ=%.1f rimNeed=%.1f) slabGap=%.1f faceGap=%.1f bounds=(centerZ=%.1f topZ=%.1f) rightHand=%d handGap=%.2f/%.2f palmGap=%.2f/%.2f curl=%.2f/%.2f fireBlocked=%d ammo=%d/%d boneDelta=%.3f %s %s | %s"),
				bFrame ? TEXT("yes") : TEXT("no"), HighCover.IsValid() ? *HighCover->GetActorNameOrLabel() : TEXT("none"), CoverTop, RimTopZ,
				Marine->IsRaisedCoverStanding() ? 1 : 0, Marine->IsCrouchingForCover() ? 1 : 0, Anim ? *Anim->GetCurrentPoseName() : TEXT("none"),
				bClearanceOk ? 1 : 0, RimClear, MinTopZ, UnderRimClear, MaxTopZ, RimTune.TallCoverRimClearance,
				HighSlabGap.bValid ? HighSlabGap.Min : -1.0f, FaceGap, HighCenterZ,
				HighBounds.IsValid ? static_cast<float>(HighBounds.Max.Z) : -1000.0f,
				bRightHandMount ? 1 : 0, HighGripGap, StandingHandGap.Max, HighPalmNow, StandingPalmGap.Max,
				StandingLeftCurl.Max, StandingRightCurl.Max, Marine->IsTallCoverFiringBlocked() ? 1 : 0,
				HighAmmoNow, HighTapAmmoBefore, HighPoseDelta,
				*BodyAnimationDetail(HeldState), *FString::Join(Extra, TEXT(" ")), *ShotFile));
		CheckArmStructure(Marine->GetMesh(), FamilyName, bPistolHold ? TEXT("high cover low-ready view") : TEXT("high cover raised view"));
		StandingOffset = Anim ? Anim->GetLastAppliedLocationOffset() : FVector::ZeroVector;
		StandingRotation = Anim ? Anim->GetLastAppliedRotationOffset() : FRotator::ZeroRotator;
		if (Cover)
		{
			Cover->ExitCover();
		}
		BeginPhase(EPhase::ExitHighWait, 0.22f);
		break;
	}

	case EPhase::ExitHighWait:
	{
		if (PhaseTime < PhaseDuration)
		{
			break;
		}
		const FString ExpectedName = SRWeaponCatalog::GetPoseName(ESRWeaponHeldPose::Idle, Case.Family);
		const bool bExited = !Marine->IsInCover() && !Marine->IsCrouchingForCover() && !Marine->IsRaisedCoverStanding()
			&& Anim && Anim->GetCurrentPose() == ESRWeaponHeldPose::Idle
			&& Anim->GetCurrentPoseName() == ExpectedName;
		LogStep(TEXT("left high cover"), FString::Printf(TEXT("returnedToIdle=%d %s"),
			bExited ? 1 : 0, *SamplePoseDetail(TEXT("after high"))));
		StartLowCover();
		break;
	}

	case EPhase::LowApproach:
	{
		if (!bPhaseActed && PhaseTime >= 0.15f)
		{
			bPhaseActed = true;
			LogStep(TEXT("press cover low"), FString::Printf(TEXT("family=%s keys=Space"), *FamilyName));
			TapKey(EKeys::SpaceBar);
		}
		if (PhaseTime >= PhaseDuration)
		{
			HoldMove(FKey());
			const bool bEntered = Cover && LowCover.IsValid() && Cover->IsInCover()
				&& Cover->GetCurrentCover() == LowCover.Get();
			LogStep(TEXT("low cover entry"), FString::Printf(TEXT("entered=%d state=%d inCover=%d coverCrouching=%d pose=%s"),
				bEntered ? 1 : 0, Cover ? static_cast<int32>(Cover->GetCoverState()) : -1,
				Marine->IsInCover() ? 1 : 0, Marine->IsCrouchingForCover() ? 1 : 0,
				Anim ? *Anim->GetCurrentPoseName() : TEXT("none")));
			if (!bEntered)
			{
				Check(false, FString::Printf(TEXT("%s crouching cover pose displays and transitions"), *FamilyName),
					TEXT("did not enter low cover"));
				Finish();
				return;
			}
			BeginPhase(EPhase::LowSettle, 0.25f);
		}
		break;
	}

	case EPhase::LowSettle:
	{
		if (PhaseTime < PhaseDuration)
		{
			break;
		}
		BeginPhase(EPhase::LowShotWait, 0.25f, false);
		RequestShot(FString::Printf(TEXT("WeaponHold_%s_%s_CoverCrouching.png"), *ArmorTag, *FamilyName));
		break;
	}

	case EPhase::LowShotWait:
	{
		if (!ShotFinished() || PhaseTime < 0.12f)
		{
			break;
		}
		const FString ExpectedName = SRWeaponCatalog::GetPoseName(ESRWeaponHeldPose::CoverCrouching, Case.Family);
		const TArray<FString> Extra = { SamplePoseDetail(TEXT("crouching")), WeaponMountDetail(CurrentWeapon, Anim) };
		const bool bPoseOk = CurrentWeapon && Anim
			&& Anim->GetCurrentPose() == ESRWeaponHeldPose::CoverCrouching
			&& Anim->GetCurrentPoseName() == ExpectedName
			&& Anim->GetPoseChangeCount() > CrouchingPoseChanges;
		const bool bCoverState = Marine->IsInCover() && Marine->IsCrouchingForCover()
			&& LowCover.IsValid() && Cover && Cover->GetCurrentCover() == LowCover.Get();
		// The low-ready hold dips the weapon below the idle line.
		const bool bDistinct = Anim && Anim->GetLastAppliedLocationOffset().Z < IdleOffset.Z - 3.0f;
		const bool bFrame = bHeadless || IFileManager::Get().FileExists(*ShotPath(ShotFile));
		const bool bCrouchBodyOk = IsBodyStateActive(TEXT("CoverCrouching"));
		const float CrouchPoseDelta = bBodyPoseSampled ? FVector::Dist(BodyPoseStart, BodyBoneSignature()) : 0.0f;
		const float CrouchPalmGap = LeftPalmAxisGap(CurrentWeapon, Marine->GetMesh());
		const bool bCrouchPalmOk = Case.Family == ESRWeaponFamily::Pistol || CrouchPalmGap < 4.5f;
		Check(bPoseOk && bCoverState && bDistinct && bFrame && bCrouchBodyOk && CrouchPoseDelta > 0.01f && bCrouchPalmOk,
			FString::Printf(TEXT("%s crouching cover pose displays and transitions"), *FamilyName),
			FString::Printf(TEXT("frame=%s palmGap=%.2f boneDelta=%.3f %s %s | %s"), bFrame ? TEXT("yes") : TEXT("no"),
				CrouchPalmGap, CrouchPoseDelta, *BodyAnimationDetail(TEXT("CoverCrouching")),
				*FString::Join(Extra, TEXT(" ")), *ShotFile));
		CheckArmStructure(Marine->GetMesh(), FamilyName, TEXT("crouching cover view"));
		if (Cover)
		{
			Cover->ExitCover();
		}
		BeginPhase(EPhase::ExitLowWait, 0.22f);
		break;
	}

	case EPhase::ExitLowWait:
	{
		if (PhaseTime < PhaseDuration)
		{
			break;
		}
		const FString ExpectedName = SRWeaponCatalog::GetPoseName(ESRWeaponHeldPose::Idle, Case.Family);
		const bool bExited = !Marine->IsInCover() && !Marine->IsCrouchingForCover()
			&& Anim && Anim->GetCurrentPose() == ESRWeaponHeldPose::Idle
			&& Anim->GetCurrentPoseName() == ExpectedName;
		LogStep(TEXT("left low cover"), FString::Printf(TEXT("returnedToIdle=%d %s"),
			bExited ? 1 : 0, *SamplePoseDetail(TEXT("after low"))));
		StartTallCover();
		break;
	}

	case EPhase::TallApproach:
	{
		if (!bPhaseActed && PhaseTime >= 0.15f)
		{
			bPhaseActed = true;
			LogStep(TEXT("press cover tall"), FString::Printf(TEXT("family=%s keys=Space"), *FamilyName));
			TapKey(EKeys::SpaceBar);
		}
		if (PhaseTime >= PhaseDuration)
		{
			HoldMove(FKey());
			const bool bEntered = Cover && WallCover.IsValid() && Cover->IsInCover()
				&& Cover->GetCurrentCover() == WallCover.Get();
			LogStep(TEXT("tall cover entry"), FString::Printf(TEXT("entered=%d state=%d inCover=%d coverCrouching=%d pose=%s"),
				bEntered ? 1 : 0, Cover ? static_cast<int32>(Cover->GetCoverState()) : -1,
				Marine->IsInCover() ? 1 : 0, Marine->IsCrouchingForCover() ? 1 : 0,
				Anim ? *Anim->GetCurrentPoseName() : TEXT("none")));
			if (!bEntered)
			{
				Check(false, FString::Printf(TEXT("%s tall cover wall keeps the weapon behind the face in the low-ready hold"), *FamilyName),
					TEXT("did not enter tall wall cover"));
				Finish();
				return;
			}
			BeginPhase(EPhase::TallSettle, 1.25f);
		}
		break;
	}

	case EPhase::TallSettle:
	{
		if (PhaseTime < PhaseDuration)
		{
			break;
		}
		BeginPhase(EPhase::TallShotWait, 0.25f, false);
		RequestShot(FString::Printf(TEXT("WeaponHold_%s_%s_TallCover.png"), *ArmorTag, *FamilyName));
		break;
	}

	case EPhase::TallShotWait:
	{
		if (!ShotFinished() || PhaseTime < 0.12f)
		{
			break;
		}
		const FString ExpectedName = SRWeaponCatalog::GetPoseName(ESRWeaponHeldPose::CoverCrouching, Case.Family);
		const TArray<FString> Extra = { SamplePoseDetail(TEXT("tall")), WeaponMountDetail(CurrentWeapon, Anim) };
		const bool bPoseOk = CurrentWeapon && Anim
			&& Anim->GetCurrentPose() == ESRWeaponHeldPose::CoverCrouching
			&& Anim->GetCurrentPoseName() == ExpectedName
			&& Anim->GetPoseChangeCount() > TallPoseChanges;
		const bool bCoverState = Marine->IsInCover() && WallCover.IsValid() && Cover && Cover->GetCurrentCover() == WallCover.Get()
			&& Cover->GetCoverType() == ESRCoverType::High && Marine->IsCrouchingForCover();
		const float CoverTop = WallCover.IsValid() ? WallCover->CoverHeight : 0.0f;
		const float FaceGap = WeaponFaceClearance(CurrentWeapon, WallCover.Get());
		const FBox TallBounds = GetVisibleWeaponBounds(CurrentWeapon);
		const float TallCenterZ = TallBounds.IsValid ? TallBounds.GetCenter().Z : -1000.0f;
		// The low-ready weapon stays fully behind the wall face through the loop and below the rim.
		const bool bClearsFace = TallClearance.bValid && TallClearance.Min >= 5.0f && TallTopZ.Max < CoverTop - 5.0f;
		const float TallGripGap = (CurrentWeapon && Marine->GetMesh()
			&& CurrentWeapon->IsWeaponHeldInHand() && Marine->GetMesh()->GetBoneIndex(CurrentWeapon->GetWeaponMountBone()) != INDEX_NONE)
			? FVector::Dist(CurrentWeapon->GetWeaponGripLocation(), Marine->GetMesh()->GetSocketLocation(CurrentWeapon->GetWeaponMountBone())) : 1000.0f;
		const bool bRightHandMount = CurrentWeapon && CurrentWeapon->IsUsingRealWeaponMesh()
			&& CurrentWeapon->IsWeaponHeldInHand() && CurrentWeapon->GetWeaponMountBone() == FName(TEXT("hand_r"))
			&& CurrentWeapon->GetRootComponent() && CurrentWeapon->GetRootComponent()->GetAttachParent() == Marine->GetMesh()
			&& CurrentWeapon->GetRootComponent()->GetAttachSocketName() == FName(TEXT("hand_r"));
		const float TallPalmNow = LeftPalmAxisGap(CurrentWeapon, Marine->GetMesh());
		const bool bTallPalmOk = Case.Family == ESRWeaponFamily::Pistol
			|| (TallPalmNow < 4.5f && TallPalmGap.Max < 4.5f && TallLeftCurl.Max < 0.75f);
		const bool bTallWeaponOk = bRightHandMount && TallGripGap < 8.0f && TallHandGap.Max < 8.0f
			&& bTallPalmOk && TallRightCurl.Max < 0.75f;
		const int32 TallAmmoBefore = CurrentWeapon ? CurrentWeapon->GetCurrentAmmo() : 0;
		if (CurrentWeapon)
		{
			ASRWeaponBase* MutableWeapon = const_cast<ASRWeaponBase*>(CurrentWeapon);
			MutableWeapon->StartFire();
			MutableWeapon->StopFire();
		}
		const bool bTallCoverBlocksFire = Marine->IsTallCoverFiringBlocked()
			&& CurrentWeapon && CurrentWeapon->GetCurrentAmmo() == TallAmmoBefore;
		const bool bFrame = bHeadless || IFileManager::Get().FileExists(*ShotPath(ShotFile));
		const bool bTallBodyOk = IsBodyStateActive(TEXT("CoverCrouching"));
		const float TallPoseDelta = bBodyPoseSampled ? FVector::Dist(BodyPoseStart, BodyBoneSignature()) : 0.0f;
		Check(bPoseOk && bCoverState && bClearsFace && bTallWeaponOk && bTallCoverBlocksFire && bFrame && bTallBodyOk && TallPoseDelta > 0.01f,
			FString::Printf(TEXT("%s tall cover wall keeps the weapon behind the face in the low-ready hold"), *FamilyName),
			FString::Printf(TEXT("frame=%s cover=%s height=%.0f lowReady=%d pose=%s clears=%d minClear=%.1f faceGap=%.1f bounds=(topZ=%.1f centerZ=%.1f) rightHand=%d handGap=%.2f/%.2f palmGap=%.2f/%.2f curl=%.2f/%.2f fireBlocked=%d ammo=%d/%d boneDelta=%.3f %s %s | %s"),
				bFrame ? TEXT("yes") : TEXT("no"), WallCover.IsValid() ? *WallCover->GetActorNameOrLabel() : TEXT("none"), CoverTop,
				Marine->IsCrouchingForCover() ? 1 : 0, Anim ? *Anim->GetCurrentPoseName() : TEXT("none"), bClearsFace ? 1 : 0,
				TallClearance.Min, FaceGap, TallTopZ.Max, TallCenterZ, bRightHandMount ? 1 : 0, TallGripGap, TallHandGap.Max,
				TallPalmNow, TallPalmGap.Max, TallLeftCurl.Max, TallRightCurl.Max, bTallCoverBlocksFire ? 1 : 0,
				CurrentWeapon ? CurrentWeapon->GetCurrentAmmo() : -1, TallAmmoBefore, TallPoseDelta,
				*BodyAnimationDetail(TEXT("CoverCrouching")), *FString::Join(Extra, TEXT(" ")), *ShotFile));
		CheckArmStructure(Marine->GetMesh(), FamilyName, TEXT("tall cover view"));
		// Lean out past the wall edge with the real keys a player uses: aim (RMB) and strafe
		// right (D). The shot is blocked at rest above; the next phases check it fires here.
		TallLeanAmmoBefore = CurrentWeapon ? CurrentWeapon->GetCurrentAmmo() : 0;
		TallLeanAttempts = 1;
		bForcedLeanDropThisCase = false;
		bForcedPostTapDropThisCase = false;
		bPostTapTapSent = false;
		SetKey(EKeys::RightMouseButton, true);
		HoldMove(EKeys::D);
		LogStep(TEXT("lean out tall cover"), FString::Printf(TEXT("family=%s keys=RMB+D attempt=%d/%d"),
			*FamilyName, TallLeanAttempts, MaxTallLeanAttempts));
		BeginPhase(EPhase::TallLeanOut, TallLeanAttemptTime, false);
		break;
	}

	case EPhase::TallLeanOut:
	{
		if (bForceLeanRetry && TallLeanAttempts == 1 && !bForcedLeanDropThisCase)
		{
			bForcedLeanDropThisCase = true;
			SetKey(EKeys::RightMouseButton, false);
			HoldMove(FKey());
			LogStep(TEXT("forced lean drop"), FString::Printf(TEXT("family=%s attempt=%d/%d action=release RMB+D to force the first tall-cover lean attempt to fail"),
				*FamilyName, TallLeanAttempts, MaxTallLeanAttempts));
			break;
		}
		if (PhaseTime < PhaseDuration)
		{
			break;
		}
		const float Lean = Cover ? Cover->GetLeanAmount() : 0.0f;
		const bool bAiming = Marine->IsAiming();
		const bool bLeaningOut = bAiming && FMath::Abs(Lean) >= 0.6f;
		if (!bLeaningOut && TallLeanAttempts < MaxTallLeanAttempts)
		{
			++TallLeanAttempts;
			LogStep(TEXT("lean out tall cover retry"), FString::Printf(
				TEXT("family=%s attempt=%d/%d aim=%d lean=%.2f blocked=%d action=release RMB+D, wait, press RMB+D again"),
				*FamilyName, TallLeanAttempts, MaxTallLeanAttempts, bAiming ? 1 : 0, Lean,
				Marine->IsTallCoverFiringBlocked() ? 1 : 0));
			SetKey(EKeys::RightMouseButton, false);
			HoldMove(FKey());
			BeginPhase(EPhase::TallLeanRetry, TallLeanRetryPause, false);
			break;
		}
		LogStep(TEXT("lean out tall cover held"), FString::Printf(TEXT("family=%s aim=%d lean=%.2f blocked=%d attempt=%d/%d  %s"),
			*FamilyName, bAiming ? 1 : 0, Lean, Marine->IsTallCoverFiringBlocked() ? 1 : 0,
			TallLeanAttempts, MaxTallLeanAttempts, *SamplePoseDetail(TEXT("leaning"))));
		// Fire with the real trigger key while the lean keys stay held.
		if (bForcePostTapDrop && TallLeanAttempts == 1 && !bForcedPostTapDropThisCase)
		{
			bForcedPostTapDropThisCase = true;
			// Drop aim and lean right at the trigger tap so the tap cannot fire; the
			// post-tap retry must lean out again and fire.
			SetKey(EKeys::RightMouseButton, false);
			HoldMove(FKey());
			LogStep(TEXT("forced post-tap drop"), FString::Printf(TEXT("family=%s attempt=%d/%d action=release RMB+D at the trigger tap to drop the lean"),
				*FamilyName, TallLeanAttempts, MaxTallLeanAttempts));
			BeginPhase(EPhase::TallLeanShotWait, 0.35f, false);
			break;
		}
		TapKey(EKeys::LeftMouseButton);
		BeginPhase(EPhase::TallLeanShotWait, 0.35f, false);
		break;
	}

	case EPhase::TallLeanRetry:
	{
		if (PhaseTime < PhaseDuration)
		{
			break;
		}
		SetKey(EKeys::RightMouseButton, true);
		HoldMove(EKeys::D);
		LogStep(TEXT("lean out tall cover retry keys"), FString::Printf(TEXT("family=%s keys=RMB+D attempt=%d/%d"),
			*FamilyName, TallLeanAttempts, MaxTallLeanAttempts));
		BeginPhase(EPhase::TallLeanOut, TallLeanAttemptTime, false);
		break;
	}

	case EPhase::TallLeanShotWait:
	{
		if (bForcePostTapDrop && bForcedPostTapDropThisCase && !bPostTapTapSent
			&& FMath::Abs(Cover ? Cover->GetLeanAmount() : 0.0f) < 0.6f)
		{
			// Send the real trigger tap once the forced drop has removed the lean; the
			// tall cover blocks it, so the post-tap retry has to lean out again.
			bPostTapTapSent = true;
			TapKey(EKeys::LeftMouseButton);
			LogStep(TEXT("post-tap trigger tap"), FString::Printf(TEXT("family=%s aim=%d lean=%.2f blocked=%d action=tap LMB after the forced aim drop"),
				*FamilyName, Marine->IsAiming() ? 1 : 0, Cover ? Cover->GetLeanAmount() : 0.0f,
				Marine->IsTallCoverFiringBlocked() ? 1 : 0));
		}
		if (PhaseTime < PhaseDuration)
		{
			break;
		}
		const float Lean = Cover ? Cover->GetLeanAmount() : 0.0f;
		const int32 AmmoNow = CurrentWeapon ? CurrentWeapon->GetCurrentAmmo() : -1;
		const bool bAiming = Marine->IsAiming();
		const bool bLeaningOut = bAiming && FMath::Abs(Lean) >= 0.6f;
		const bool bFireAllowed = !Marine->IsTallCoverFiringBlocked();
		const bool bStillInTallCover = Marine->IsInCover() && WallCover.IsValid() && Cover
			&& Cover->GetCurrentCover() == WallCover.Get() && Cover->GetCoverType() == ESRCoverType::High
			&& Marine->IsCrouchingForCover();
		const bool bFired = CurrentWeapon && AmmoNow == TallLeanAmmoBefore - 1;
		if (bStillInTallCover && !bLeaningOut && !bFired && TallLeanAttempts < MaxTallLeanAttempts)
		{
			++TallLeanAttempts;
			LogStep(TEXT("lean out tall cover retry after tap"), FString::Printf(
				TEXT("family=%s attempt=%d/%d aim=%d lean=%.2f blocked=%d ammo=%d/%d action=release RMB+D, wait, press RMB+D again"),
				*FamilyName, TallLeanAttempts, MaxTallLeanAttempts, bAiming ? 1 : 0, Lean,
				bFireAllowed ? 0 : 1, AmmoNow, TallLeanAmmoBefore));
			SetKey(EKeys::RightMouseButton, false);
			HoldMove(FKey());
			BeginPhase(EPhase::TallLeanRetry, TallLeanRetryPause, false);
			break;
		}
		LogStep(TEXT("lean out tall cover fire"), FString::Printf(
			TEXT("family=%s aim=%d lean=%.2f blocked=%d ammo=%d/%d  %s"),
			*FamilyName, bAiming ? 1 : 0, Lean, bFireAllowed ? 0 : 1, AmmoNow, TallLeanAmmoBefore,
			*SamplePoseDetail(TEXT("fired"))));
		Check(bStillInTallCover && bLeaningOut && bFireAllowed && bFired,
			FString::Printf(TEXT("%s leaning out of tall cover past the edge allows fire"), *FamilyName),
			FString::Printf(TEXT("aim=%d lean=%.2f blocked=%d ammo=%d/%d pose=%s cover=%s | %s"),
				bAiming ? 1 : 0, Lean, bFireAllowed ? 0 : 1, AmmoNow, TallLeanAmmoBefore,
				Anim ? *Anim->GetCurrentPoseName() : TEXT("none"),
				WallCover.IsValid() ? *WallCover->GetActorNameOrLabel() : TEXT("none"),
				*WeaponMountDetail(CurrentWeapon, Anim)));
		if (bForceLeanRetry)
		{
			const bool bRetryOk = bForcedLeanDropThisCase && TallLeanAttempts == MaxTallLeanAttempts;
			Check(bRetryOk && bStillInTallCover && bLeaningOut && bFireAllowed && bFired,
				FString::Printf(TEXT("%s tall cover lean retry recovers after a forced lean drop"), *FamilyName),
				FString::Printf(TEXT("forced=%d attempts=%d/%d aim=%d lean=%.2f blocked=%d fired=%d ammo=%d/%d"),
					bForcedLeanDropThisCase ? 1 : 0, TallLeanAttempts, MaxTallLeanAttempts,
					bAiming ? 1 : 0, Lean, bFireAllowed ? 0 : 1, bFired ? 1 : 0, AmmoNow, TallLeanAmmoBefore));
		}
		if (bForcePostTapDrop)
		{
			const bool bRetryOk = bForcedPostTapDropThisCase && TallLeanAttempts == MaxTallLeanAttempts;
			Check(bRetryOk && bStillInTallCover && bLeaningOut && bFireAllowed && bFired,
				FString::Printf(TEXT("%s tall cover lean retry after tap recovers after a forced aim drop"), *FamilyName),
				FString::Printf(TEXT("forced=%d attempts=%d/%d aim=%d lean=%.2f blocked=%d fired=%d ammo=%d/%d"),
					bForcedPostTapDropThisCase ? 1 : 0, TallLeanAttempts, MaxTallLeanAttempts,
					bAiming ? 1 : 0, Lean, bFireAllowed ? 0 : 1, bFired ? 1 : 0, AmmoNow, TallLeanAmmoBefore));
		}
		SetKey(EKeys::RightMouseButton, false);
		HoldMove(FKey());
		if (Cover)
		{
			Cover->ExitCover();
		}
		BeginPhase(EPhase::ExitTallWait, 0.22f, false);
		break;
	}

	case EPhase::ExitTallWait:
	{
		if (PhaseTime < PhaseDuration)
		{
			break;
		}
		const FString ExpectedName = SRWeaponCatalog::GetPoseName(ESRWeaponHeldPose::Idle, Case.Family);
		const bool bExited = !Marine->IsInCover() && !Marine->IsCrouchingForCover()
			&& Anim && Anim->GetCurrentPose() == ESRWeaponHeldPose::Idle
			&& Anim->GetCurrentPoseName() == ExpectedName;
		LogStep(TEXT("left tall cover"), FString::Printf(TEXT("returnedToIdle=%d %s"),
			bExited ? 1 : 0, *SamplePoseDetail(TEXT("after tall"))));
		++CaseIndex;
		if (CaseIndex < Cases.Num())
		{
			StartWeaponCase();
		}
		else
		{
			BeginPhase(EPhase::FallbackLight, 0.55f);
		}
		break;
	}

	case EPhase::FallbackLight:
	{
		if (!bFallbackWeaponSpawned && PhaseTime >= 0.02f)
		{
			bFallbackWeaponSpawned = true;
			if (UWorld* World = GetWorld())
			{
				ReleaseAllInput();
				if (Marine.IsValid())
				{
					PrepareMarineAt(FVector(-1700.0f, -1600.0f, 100.0f), 180.0f);
				}
				FActorSpawnParameters SpawnParams;
				SpawnParams.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
				FallbackWeapon = World->SpawnActor<ASRRifle>(ASRRifle::StaticClass(),
					FVector(-1200.0f, 400.0f, 110.0f), FRotator(-8.0f, 65.0f, 18.0f), SpawnParams);
				SetupCamera(FVector(-1200.0f, 400.0f, 108.0f), FVector(-165.0f, -45.0f, 35.0f), 55.0f);
			}
		}
		if (PhaseTime >= 0.20f && !bShotRequested)
		{
			RequestShot(TEXT("WeaponFallback_NormalLight.png"));
		}
		if (PhaseTime >= PhaseDuration && (!bShotRequested || ShotFinished()))
		{
			bool bGunmetalOk = false;
			const FString Detail = FallbackGunmetalDetail(FallbackWeapon.Get(), bGunmetalOk);
			const bool bFrame = bHeadless || IFileManager::Get().FileExists(*ShotPath(TEXT("WeaponFallback_NormalLight.png")));
			Check(bGunmetalOk && bFrame, TEXT("fallback blockout weapon shows gunmetal tint in normal light"),
				FString::Printf(TEXT("frame=%s %s | WeaponFallback_NormalLight.png"), bFrame ? TEXT("yes") : TEXT("no"), *Detail));
			BeginPhase(EPhase::FallbackCover, 0.55f);
		}
		break;
	}

	case EPhase::FallbackCover:
	{
		if (!bPhaseActed && PhaseTime >= 0.02f)
		{
			bPhaseActed = true;
			if (ASRWeaponBase* FW = FallbackWeapon.Get())
			{
				ASRCoverActor* WhiteCover = FindCoverByLabel(TEXT("Cover_Wall_D"));
				if (!WhiteCover)
				{
					WhiteCover = HighCover.Get();
				}
				if (WhiteCover)
				{
					const FVector Normal = WhiteCover->GetCoverNormal();
					// Use the white wall cover away from the high-cover key lamp so the
					// gunmetal tint is judged under normal room light, not a hot spot.
					const FVector Focus = WhiteCover->GetCoverOrigin() + Normal * 65.0f + FVector(0.0f, 0.0f, 110.0f);
					FW->SetActorLocationAndRotation(Focus, FRotator(0.0f, -60.0f, 0.0f), false, nullptr, ETeleportType::TeleportPhysics);
					SetupCamera(Focus, Normal * 260.0f + FVector(0.0f, 0.0f, -25.0f), 55.0f);
				}
			}
		}
		if (PhaseTime >= 0.25f && !bShotRequested)
		{
			RequestShot(TEXT("WeaponFallback_WhiteCover.png"));
		}
		if (PhaseTime >= PhaseDuration && (!bShotRequested || ShotFinished()))
		{
			bool bGunmetalOk = false;
			const FString Detail = FallbackGunmetalDetail(FallbackWeapon.Get(), bGunmetalOk);
			const bool bFrame = bHeadless || IFileManager::Get().FileExists(*ShotPath(TEXT("WeaponFallback_WhiteCover.png")));
			Check(bGunmetalOk && bFrame, TEXT("fallback blockout weapon gunmetal tint reads against white cover"),
				FString::Printf(TEXT("frame=%s %s | WeaponFallback_WhiteCover.png"), bFrame ? TEXT("yes") : TEXT("no"), *Detail));
			bEnemiesSpawned = false;
			bEnemyBoneSampled = false;
			BeginPhase(EPhase::EnemyCheck, 1.35f);
		}
		break;
	}

	case EPhase::EnemyCheck:
	{
		if (!bEnemiesSpawned && PhaseTime >= 0.02f)
		{
			bEnemiesSpawned = true;
			if (UWorld* World = GetWorld())
			{
				ReleaseAllInput();
				PrepareMarineAt(FVector(-1400.0f, -1300.0f, 100.0f), 180.0f);
				const FVector Base = Marine->GetActorLocation();
				// Back row: tallest rigs. Front row: the remaining five rigged bodies.
				struct FRiggedEnemyCase
				{
					ESREnemyArchetype Archetype;
					const TCHAR* Label;
					float Lateral;
					float Depth;
				};
				const FRiggedEnemyCase EnemyCases[] = {
					{ ESREnemyArchetype::AlienBoss, TEXT("Alien Robot Boss"), -430.0f, -120.0f },
					{ ESREnemyArchetype::AlienHeavy, TEXT("Alien Robot Heavy"), -145.0f, -120.0f },
					{ ESREnemyArchetype::AlienMiniBoss, TEXT("Alien Robot Miniboss"), 145.0f, -120.0f },
					{ ESREnemyArchetype::PirateBrute, TEXT("Space Pirate Brute"), 430.0f, -120.0f },
					{ ESREnemyArchetype::AlienTrooper, TEXT("Alien Robot Trooper"), -470.0f, 120.0f },
					{ ESREnemyArchetype::AlienMarksman, TEXT("Alien Robot Marksman"), -235.0f, 120.0f },
					{ ESREnemyArchetype::PirateGunner, TEXT("Space Pirate Gunner"), 0.0f, 120.0f },
					{ ESREnemyArchetype::PirateCaptain, TEXT("Space Pirate Captain"), 235.0f, 120.0f },
					{ ESREnemyArchetype::PirateRaider, TEXT("Space Pirate Raider"), 470.0f, 120.0f }
				};
				const FVector Focus = Base + FVector(140.0f, 0.0f, 95.0f);
				const FVector RightDir(0.778f, -0.628f, 0.0f);
				const FVector TowardCamera(0.628f, 0.778f, 0.0f);
				FActorSpawnParameters SpawnParams;
				SpawnParams.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
				RiggedEnemies.Reset();
				RiggedEnemyLabels.Reset();
				for (const FRiggedEnemyCase& EnemyCase : EnemyCases)
				{
					const FVector SpawnLocation = FVector(Focus.X, Focus.Y, Base.Z)
						+ RightDir * EnemyCase.Lateral + TowardCamera * EnemyCase.Depth;
					ASREnemyCharacter* Spawned = World->SpawnActor<ASREnemyCharacter>(ASREnemyCharacter::StaticClass(),
						SpawnLocation, FRotator(0.0f, 52.0f, 0.0f), SpawnParams);
					if (Spawned)
					{
						Spawned->SetEnemyArchetype(EnemyCase.Archetype);
						// Enemy shots target hostile rigs in the line-up. Keep every capture rig
						// alive so none is defeated and plays AS_Idle before its hand closeups.
						Spawned->SetCanBeDamaged(false);
					}
					RiggedEnemies.Add(Spawned);
					RiggedEnemyLabels.Add(EnemyCase.Label);
				}
				for (const TWeakObjectPtr<ASREnemyCharacter>& EnemyPtr : RiggedEnemies)
				{
					ASREnemyCharacter* Rigged = EnemyPtr.Get();
					if (Rigged && Rigged->GetCapsuleComponent())
					{
						Rigged->GetCapsuleComponent()->SetCollisionResponseToChannel(ECC_Pawn, ECR_Ignore);
					}
				}
									RiggedEnemyBoneStarts.Init(FVector::ZeroVector, RiggedEnemies.Num());
					EnemyTowardCamera = TowardCamera;
					EnemyLineupFocus = Focus;
					EnemyCloseupIndex = 0;
					EnemyHandCloseupIndex = 0;
					// Keep the Marine on the open camera side so the enemies face the camera line.
					PrepareMarineAt(FVector(Focus.X + TowardCamera.X * 1800.0f, Focus.Y + TowardCamera.Y * 1800.0f, Base.Z), 180.0f);
					// Enemy shots trace on ECC_Pawn. Ignore that channel on the Marine and the nine
					// rigs during the enemy checks so they cannot hurt the Marine or each other and
					// fall out of Combat_Stance into reload/idle while the closeups are taken.
					if (Marine.IsValid() && Marine->GetCapsuleComponent())
					{
						Marine->GetCapsuleComponent()->SetCollisionResponseToChannel(ECC_Pawn, ECR_Ignore);
						bMarinePawnTraceIgnored = true;
					}
					SetupCamera(Focus, TowardCamera * 1200.0f + FVector(0.0f, 0.0f, 230.0f), 55.0f);
			}
		}
		if (PhaseTime >= 0.38f && !bEnemyBoneSampled && RiggedEnemies.Num() > 0)
		{
			bEnemyBoneSampled = true;
			for (int32 EnemyIndex = 0; EnemyIndex < RiggedEnemies.Num(); ++EnemyIndex)
			{
				RiggedEnemyBoneStarts[EnemyIndex] = EnemyBoneSignature(RiggedEnemies[EnemyIndex].Get());
			}
		}
		if (PhaseTime >= 0.85f && !bShotRequested)
		{
			// The enemies turn to face the Marine, so frame the line-up from their side.
			FVector AverageForward = FVector::ZeroVector;
			for (const TWeakObjectPtr<ASREnemyCharacter>& EnemyPtr : RiggedEnemies)
			{
				if (EnemyPtr.IsValid())
				{
					AverageForward += EnemyPtr->GetActorForwardVector();
				}
			}
			if (!AverageForward.Normalize())
			{
				AverageForward = EnemyTowardCamera;
			}
			SetupCamera(EnemyLineupFocus, AverageForward * 1200.0f + FVector(0.0f, 0.0f, 230.0f), 55.0f);
			RequestShot(TEXT("EnemyHold_AlienRobot_Pirate.png"));
		}
		if (PhaseTime >= 0.92f && !bPhaseActed && (!bShotRequested || ShotFinished()))
		{
			bPhaseActed = true;
			const bool bFrame = bHeadless || IFileManager::Get().FileExists(*ShotPath(TEXT("EnemyHold_AlienRobot_Pirate.png")));
			for (int32 EnemyIndex = 0; EnemyIndex < RiggedEnemies.Num(); ++EnemyIndex)
			{
				const ASREnemyCharacter* E = RiggedEnemies[EnemyIndex].Get();
				const FString Label = RiggedEnemyLabels.IsValidIndex(EnemyIndex)
					? RiggedEnemyLabels[EnemyIndex] : FString::Printf(TEXT("Enemy %d"), EnemyIndex + 1);
				const FVector BoneStart = RiggedEnemyBoneStarts.IsValidIndex(EnemyIndex)
					? RiggedEnemyBoneStarts[EnemyIndex] : FVector::ZeroVector;
				const float BoneDelta = E ? FVector::Dist(BoneStart, EnemyBoneSignature(E)) : 0.0f;
				const bool bAnimOk = E && E->HasRiggedEnemyMesh() && E->IsEnemyAnimationPlaying()
					&& !E->GetEnemyAnimationName().IsEmpty() && E->GetEnemyAnimationPosition() > 0.03f && BoneDelta > 0.01f;
				const FString Detail = EnemyHoldDetail(E) + FString::Printf(TEXT(" boneDelta=%.2f frame=%s"), BoneDelta, bFrame ? TEXT("yes") : TEXT("no"));
				Check(bAnimOk && bFrame, FString::Printf(TEXT("%s rigged animation plays"), *Label), Detail);
				const USkeletalMeshComponent* Mesh = E ? E->GetEnemySkeletalMesh() : nullptr;
				CheckArmStructure(Mesh, Label, TEXT("hold view"));
				bool bTexturedMaterial = false;
				const FString MaterialDetail = EnemyMeshMaterialAudit(Mesh, bTexturedMaterial);
				Check(bTexturedMaterial, FString::Printf(TEXT("%s material and BaseColorMap match its rig mesh"), *Label),
					MaterialDetail + TEXT(" | ") + Detail);
				if (!Label.Contains(TEXT("Heavy")))
				{
					const float EnemyCurlL = FingerCurlRatio(Mesh, TEXT("l"));
					const float EnemyCurlR = FingerCurlRatio(Mesh, TEXT("r"));
					Check(EnemyCurlL < 0.75f && EnemyCurlR < 0.75f,
						FString::Printf(TEXT("%s fingers close around the weapon grip"), *Label),
						FString::Printf(TEXT("leftCurl=%.2f rightCurl=%.2f | %s"), EnemyCurlL, EnemyCurlR, *Detail));
				}
				if (Label == TEXT("Alien Robot Trooper") || Label == TEXT("Space Pirate Raider")
					|| Label == TEXT("Alien Robot Heavy") || Label == TEXT("Alien Robot Miniboss")
					|| Label == TEXT("Alien Robot Boss"))
				{
					const ASRWeaponBase* EW = E ? E->GetEnemyWeapon() : nullptr;
					const float Gap = (EW && Mesh && Mesh->GetBoneIndex(EW->GetWeaponMountBone()) != INDEX_NONE)
						? FVector::Dist(EW->GetWeaponGripLocation(), Mesh->GetSocketLocation(EW->GetWeaponMountBone())) : 1000.0f;
					const FVector EnemyHandDir = Mesh && Mesh->GetBoneIndex(FName(TEXT("hand_l"))) != INDEX_NONE
						? Mesh->GetSocketLocation(FName(TEXT("hand_l"))) - Mesh->GetSocketLocation(FName(TEXT("hand_r"))) : FVector::ZeroVector;
					const bool bHoldAlignOk = EW && EnemyHandDir.SizeSquared() > 36.0f
						&& FVector::DotProduct(EnemyHandDir.GetSafeNormal(), EW->GetActorForwardVector()) > 0.85f
						&& FVector::DotProduct(EW->GetActorForwardVector(), E->GetActorForwardVector()) > 0.90f;
					const bool bHoldOk = EW && EW->IsUsingRealWeaponMesh() && EW->IsWeaponHeldInHand()
						&& EW->GetWeaponMountBone() == FName(TEXT("hand_r"))
						&& EW->GetRootComponent() && EW->GetRootComponent()->GetAttachParent() == Mesh
						&& EW->GetRootComponent()->GetAttachSocketName() == FName(TEXT("hand_r"))
						&& EW->GetWeaponAnim() && EW->GetWeaponAnim()->GetPoseUpdateCount() > 0
						&& Gap < 8.0f && bHoldAlignOk;
					Check(bHoldOk, FString::Printf(TEXT("%s holds a Meshy weapon in the right hand"), *Label), Detail);
					if (Label == TEXT("Alien Robot Boss") || Label == TEXT("Alien Robot Miniboss"))
					{
						CheckBulkyWeaponHold(E, Label, TEXT("in the hold pose"), FString());
					}
				}
			}
		}
		if (PhaseTime >= PhaseDuration)
		{
			BeginPhase(EPhase::EnemyHandCloseups, 1.4f, false);
		}
		break;
	}

	case EPhase::EnemyCloseups:
	{
		static const TCHAR* CloseupLabels[] = {
			TEXT("Alien Robot Trooper"), TEXT("Alien Robot Marksman"), TEXT("Alien Robot Heavy"),
			TEXT("Alien Robot Miniboss"), TEXT("Alien Robot Boss"),
			TEXT("Space Pirate Raider"), TEXT("Space Pirate Gunner"), TEXT("Space Pirate Brute"),
			TEXT("Space Pirate Captain")
		};
		static const TCHAR* CloseupFiles[] = {
			TEXT("EnemyHold_AlienRobot_Trooper.png"), TEXT("EnemyHold_AlienRobot_Marksman.png"),
			TEXT("EnemyHold_AlienRobot_Heavy.png"), TEXT("EnemyHold_AlienRobot_MiniBoss.png"),
			TEXT("EnemyHold_AlienRobot_Boss.png"), TEXT("EnemyHold_Pirate_Raider.png"),
			TEXT("EnemyHold_Pirate_Gunner.png"), TEXT("EnemyHold_Pirate_Brute.png"),
			TEXT("EnemyHold_Pirate_Captain.png")
		};
		static const TCHAR* CloseupSideFiles[] = {
			TEXT("EnemyHold_AlienRobot_Trooper_Side.png"), TEXT("EnemyHold_AlienRobot_Marksman_Side.png"),
			TEXT("EnemyHold_AlienRobot_Heavy_Side.png"), TEXT("EnemyHold_AlienRobot_MiniBoss_Side.png"),
			TEXT("EnemyHold_AlienRobot_Boss_Side.png"), TEXT("EnemyHold_Pirate_Raider_Side.png"),
			TEXT("EnemyHold_Pirate_Gunner_Side.png"), TEXT("EnemyHold_Pirate_Brute_Side.png"),
			TEXT("EnemyHold_Pirate_Captain_Side.png")
		};
		static_assert(UE_ARRAY_COUNT(CloseupFiles) == UE_ARRAY_COUNT(CloseupLabels), "One closeup file per rig");
		static_assert(UE_ARRAY_COUNT(CloseupSideFiles) == UE_ARRAY_COUNT(CloseupLabels), "One side closeup file per rig");
		const int32 CloseupCount = UE_ARRAY_COUNT(CloseupLabels);
		// Two frames per rig: a three-quarter front view and a right-side view from the
		// weapon-hand side, where bulky shoulder armor does not hide the hands.
		const int32 ViewCount = 2;
		if (EnemyCloseupIndex >= CloseupCount * ViewCount)
		{
			Finish();
			break;
		}
		const int32 RigIndex = EnemyCloseupIndex / ViewCount;
		const int32 ViewIndex = EnemyCloseupIndex % ViewCount;
		const TCHAR* CurrentFile = ViewIndex == 0 ? CloseupFiles[RigIndex] : CloseupSideFiles[RigIndex];
		if (!bPhaseActed)
		{
			bPhaseActed = true;
			const int32 EnemyIndex = RiggedEnemyLabels.IndexOfByKey(FString(CloseupLabels[RigIndex]));
			const ASREnemyCharacter* Target = (EnemyIndex != INDEX_NONE && RiggedEnemies.IsValidIndex(EnemyIndex))
				? RiggedEnemies[EnemyIndex].Get() : nullptr;
			if (!Target)
			{
				EnemyCloseupIndex += ViewCount;
				bPhaseActed = false;
				break;
			}
			// Isolate the target so other enemies in the line-up do not block the camera.
			for (int32 OtherIndex = 0; OtherIndex < RiggedEnemies.Num(); ++OtherIndex)
			{
				if (ASREnemyCharacter* Other = RiggedEnemies[OtherIndex].Get())
				{
					const bool bHideOther = OtherIndex != EnemyIndex;
					Other->SetActorHiddenInGame(bHideOther);
					// The weapon is a separate actor attached to the hand, so hiding the body
					// alone leaves the weapon floating in the frame.
					if (ASRWeaponBase* OtherWeapon = Other->GetEnemyWeapon())
					{
						OtherWeapon->SetActorHiddenInGame(bHideOther);
					}
				}
			}
			const USkeletalMeshComponent* TargetMesh = Target->GetEnemySkeletalMesh();
			FVector Focus = Target->GetActorLocation() + FVector(0.0f, 0.0f, 115.0f);
			if (TargetMesh && TargetMesh->GetBoneIndex(FName(TEXT("hand_r"))) != INDEX_NONE)
			{
				const FVector RightHand = TargetMesh->GetSocketLocation(FName(TEXT("hand_r")));
				const FVector LeftHand = TargetMesh->GetBoneIndex(FName(TEXT("hand_l"))) != INDEX_NONE
					? TargetMesh->GetSocketLocation(FName(TEXT("hand_l"))) : RightHand;
				Focus = (RightHand + LeftHand) * 0.5f;
			}
			const FVector TargetForward = Target->GetActorForwardVector();
			const FVector TargetSide = Target->GetActorRightVector();
			// Big rigs need a wider shot: scale the camera distance with the rig bounds so
			// the whole body, hands and weapon stay in frame instead of filling it with armor.
			const float RigRadius = TargetMesh ? FMath::Max(100.0f, static_cast<float>(TargetMesh->Bounds.SphereRadius)) : 110.0f;
			const float FrameDist = FMath::Max(260.0f, RigRadius * 3.0f);
			const FVector Offset = ViewIndex == 0
				? TargetForward * FrameDist + TargetSide * (FrameDist * 0.24f) + FVector(0.0f, 0.0f, FrameDist * 0.13f)
				: TargetSide * (FrameDist * 0.92f) + TargetForward * (FrameDist * 0.22f) + FVector(0.0f, 0.0f, FrameDist * 0.10f);
			SetupCamera(Focus, Offset, 40.0f);
			LogStep(TEXT("enemy closeup"), FString::Printf(TEXT("rig=%s view=%s radius=%.0f dist=%.0f"),
				CloseupLabels[RigIndex], ViewIndex == 0 ? TEXT("front") : TEXT("side"), RigRadius, FrameDist));
		}
		if (PhaseTime >= 0.08f && !bShotRequested)
		{
			bShotRequested = false;
			RequestShot(CurrentFile);
		}
		else if (bShotRequested && ShotFinished())
		{
			const bool bFrame = bHeadless || IFileManager::Get().FileExists(*ShotPath(CurrentFile));
			Check(bFrame, FString::Printf(TEXT("%s %s closeup frame saved"), CloseupLabels[RigIndex], ViewIndex == 0 ? TEXT("front") : TEXT("side")), CurrentFile);
			++EnemyCloseupIndex;
			BeginPhase(EPhase::EnemyCloseups, 1.4f, false);
		}
		break;
	}

	case EPhase::EnemyHandCloseups:
	{
		// Tight closeups of the Boss and Miniboss hands on the weapon in the live
		// AS_Combat_Stance pose: a front three-quarter view and a weapon-side view.
		// All rigs stay visible so the target keeps its target and the live combat stance.
		static const TCHAR* HandLabels[] = { TEXT("Alien Robot Boss"), TEXT("Alien Robot Miniboss") };
		static const TCHAR* HandFiles[][2] = {
			{ TEXT("EnemyHands_AlienRobot_Boss_Front.png"), TEXT("EnemyHands_AlienRobot_Boss_Side.png") },
			{ TEXT("EnemyHands_AlienRobot_MiniBoss_Front.png"), TEXT("EnemyHands_AlienRobot_MiniBoss_Side.png") }
		};
		static const TCHAR* ViewNames[] = { TEXT("front"), TEXT("side") };
		const int32 HandRigCount = UE_ARRAY_COUNT(HandLabels);
		const int32 HandViewCount = 2;
		static_assert(UE_ARRAY_COUNT(HandFiles) == HandRigCount, "One hand closeup file pair per rig");
		if (EnemyHandCloseupIndex >= HandRigCount * HandViewCount)
		{
			SetHandCloseupHudHidden(false);
			BeginPhase(EPhase::EnemyCloseups, 1.4f, false);
			break;
		}
		const int32 RigIndex = EnemyHandCloseupIndex / HandViewCount;
		const int32 ViewIndex = EnemyHandCloseupIndex % HandViewCount;
		const TCHAR* CurrentFile = HandFiles[RigIndex][ViewIndex];
		const int32 EnemyIndex = RiggedEnemyLabels.IndexOfByKey(FString(HandLabels[RigIndex]));
		ASREnemyCharacter* Target = (EnemyIndex != INDEX_NONE && RiggedEnemies.IsValidIndex(EnemyIndex))
			? RiggedEnemies[EnemyIndex].Get() : nullptr;
		if (!bPhaseActed)
		{
			bPhaseActed = true;
			SetHandCloseupHudHidden(true);
			if (!Target)
			{
				Check(false, FString::Printf(TEXT("%s hand %s closeup shows AS_Combat_Stance fingers closed on the weapon"),
					HandLabels[RigIndex], ViewNames[ViewIndex]), TEXT("target enemy not found"));
				++EnemyHandCloseupIndex;
				bPhaseActed = false;
				break;
			}
			const USkeletalMeshComponent* TargetMesh = Target->GetEnemySkeletalMesh();
			const ASRWeaponBase* TargetWeapon = Target->GetEnemyWeapon();
			FVector Focus = Target->GetActorLocation() + FVector(0.0f, 0.0f, 110.0f);
			float HandSpan = 16.0f;
			// Centre on the curled finger segments of both hands (the grip sits inside the fists),
			// not on the wrist bones behind the palms, so the hands stay in the middle of the frame.
			auto GripCentre = [TargetMesh](const TCHAR* Side) -> FVector
			{
				const FVector Wrist = TargetMesh && TargetMesh->GetBoneIndex(FName(*FString::Printf(TEXT("hand_%s"), Side))) != INDEX_NONE
					? TargetMesh->GetSocketLocation(FName(*FString::Printf(TEXT("hand_%s"), Side))) : FVector::ZeroVector;
				FVector Sum = FVector::ZeroVector;
				int32 Count = 0;
				for (const TCHAR* Finger : { TEXT("thumb"), TEXT("index"), TEXT("middle"), TEXT("ring") })
				{
					const FName Bone(*FString::Printf(TEXT("%s_02_%s"), Finger, Side));
					if (TargetMesh && TargetMesh->GetBoneIndex(Bone) != INDEX_NONE)
					{
						Sum += TargetMesh->GetSocketLocation(Bone);
						++Count;
					}
				}
				return Count > 0 ? Sum / static_cast<float>(Count) : Wrist;
			};
			if (TargetMesh && TargetMesh->GetBoneIndex(FName(TEXT("hand_r"))) != INDEX_NONE)
			{
				const FVector RightGrip = GripCentre(TEXT("r"));
				const FVector LeftGrip = TargetMesh->GetBoneIndex(FName(TEXT("hand_l"))) != INDEX_NONE ? GripCentre(TEXT("l")) : RightGrip;
				// Weight the focus toward the right-hand trigger grip so bulky rigs put the
				// grip closer to the centre and the left shoulder/arm armor toward the edge.
				Focus = FMath::Lerp(RightGrip, LeftGrip, 0.35f);
				HandSpan = FMath::Max(8.0f, static_cast<float>(FVector::Dist(RightGrip, LeftGrip)));
			}
			const FVector TargetForward = Target->GetActorForwardVector();
			const FVector TargetSide = Target->GetActorRightVector();
			// Frame the grip from the weapon's right side so the stock and the rig's own chest and
			// arm armor do not sit between the camera and the hands. Bulky rigs need a wider
			// distance so the camera stays outside the shoulder and forearm plates.
			const float RigRadius = TargetMesh ? FMath::Max(100.0f, static_cast<float>(TargetMesh->Bounds.SphereRadius)) : 110.0f;
			const float HandDist = FMath::Clamp(FMath::Max(HandSpan * 9.0f, RigRadius * 1.80f), 240.0f, 360.0f);
			// A right-side quarter view keeps the weapon in profile, and the longer, narrower lens
			// keeps the near shoulder and forearm armor from crowding the hand and grip.
			const FVector Offset = ViewIndex == 0
				? TargetSide * (HandDist * 0.82f) + TargetForward * (HandDist * 0.42f) + FVector(0.0f, 0.0f, HandDist * 0.06f)
				: TargetSide * (HandDist * 0.97f) + TargetForward * (HandDist * 0.10f) - FVector(0.0f, 0.0f, HandDist * 0.06f);
			SetupCamera(Focus, Offset, 13.0f);
			FString BoneDetail;
			if (TargetMesh)
			{
				for (const TCHAR* BoneName : { TEXT("hand_r"), TEXT("hand_l"), TEXT("index_03_r"), TEXT("middle_03_r"), TEXT("thumb_03_r"), TEXT("middle_03_l") })
				{
					const FName Bone(BoneName);
					if (TargetMesh->GetBoneIndex(Bone) != INDEX_NONE)
					{
						const FVector Rel = TargetMesh->GetSocketLocation(Bone) - Focus;
						BoneDetail += FString::Printf(TEXT(" %s=(%.0f,%.0f,%.0f)"), BoneName, Rel.X, Rel.Y, Rel.Z);
					}
				}
			}
			if (TargetWeapon)
			{
				const FBox WeaponBox = GetVisibleWeaponBounds(TargetWeapon);
				if (WeaponBox.IsValid)
				{
					const FVector Rel = WeaponBox.GetCenter() - Focus;
					BoneDetail += FString::Printf(TEXT(" weaponCenterFromFocus=(%.0f,%.0f,%.0f) weaponSize=(%.0f,%.0f,%.0f)"),
						Rel.X, Rel.Y, Rel.Z, WeaponBox.GetSize().X, WeaponBox.GetSize().Y, WeaponBox.GetSize().Z);
				}
			}
			LogStep(TEXT("enemy hand closeup"), FString::Printf(TEXT("rig=%s view=%s handSpan=%.1f dist=%.0f cam=(%.0f,%.0f,%.0f)%s"),
				HandLabels[RigIndex], ViewNames[ViewIndex], HandSpan, HandDist, Focus.X + Offset.X, Focus.Y + Offset.Y, Focus.Z + Offset.Z, *BoneDetail));
		}
		if (PhaseTime >= 0.08f && !bShotRequested)
		{
			bShotRequested = false;
			RequestShot(CurrentFile);
		}
		else if (bShotRequested && ShotFinished())
		{
			const bool bFrame = bHeadless || IFileManager::Get().FileExists(*ShotPath(CurrentFile));
			const USkeletalMeshComponent* TargetMesh = Target ? Target->GetEnemySkeletalMesh() : nullptr;
			const FString AnimName = Target ? Target->GetEnemyAnimationName() : TEXT("none");
			const FString AnimState = Target ? Target->GetEnemyAnimationStateName() : TEXT("none");
			const bool bCombatStance = Target && AnimName == TEXT("AS_Combat_Stance") && AnimState == TEXT("Combat")
				&& Target->IsEnemyAnimationPlaying();
			const float LeftCurl = FingerCurlRatio(TargetMesh, TEXT("l"));
			const float RightCurl = FingerCurlRatio(TargetMesh, TEXT("r"));
			const bool bClosed = LeftCurl < 0.75f && RightCurl < 0.75f;
			Check(bFrame && bCombatStance && bClosed,
				FString::Printf(TEXT("%s hand %s closeup shows AS_Combat_Stance fingers closed on the weapon"), HandLabels[RigIndex], ViewNames[ViewIndex]),
				FString::Printf(TEXT("frame=%s anim=%s state=%s pos=%.2f playing=%d leftCurl=%.2f rightCurl=%.2f | %s"),
					bFrame ? TEXT("yes") : TEXT("no"), *AnimName, *AnimState,
					Target ? Target->GetEnemyAnimationPosition() : 0.0f,
					(Target && Target->IsEnemyAnimationPlaying()) ? 1 : 0, LeftCurl, RightCurl, CurrentFile));
			++EnemyHandCloseupIndex;
			BeginPhase(EPhase::EnemyHandCloseups, 1.4f, false);
		}
		break;
	}

	case EPhase::WaitForPawn:
	case EPhase::Finished:
	default:
		break;
	}
}

void ASRWeaponHoldCaptureTest::Check(bool bCondition, const FString& Step, const FString& Detail)
{
	++Checks;
	const FString Line = FString::Printf(TEXT("%s  %-58s %s"), bCondition ? TEXT("PASS") : TEXT("FAIL"), *Step, *Detail);
	Results.Add(Line);
	if (bCondition)
	{
		UE_LOG(LogAetherwakeEmpires, Log, TEXT("[WeaponHoldCapture] %s"), *Line);
	}
	else
	{
		++Failures;
		UE_LOG(LogAetherwakeEmpires, Error, TEXT("[WeaponHoldCapture] %s"), *Line);
	}
}

void ASRWeaponHoldCaptureTest::LogStep(const FString& Step, const FString& Detail)
{
	const FString Line = FString::Printf(TEXT("STEP  %5.2fs  %-26s %s"), TotalTime, *Step, *Detail);
	Results.Add(Line);
	UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[WeaponHoldCapture] %s"), *Line);
}

void ASRWeaponHoldCaptureTest::CheckBulkyWeaponHold(const ASREnemyCharacter* Enemy, const FString& Label, const FString& Where, const FString& Suffix)
{
	const SRWeaponTorsoGap::FWeaponTorsoGap TorsoGap = SRWeaponTorsoGap::Measure(Enemy);
	Check(SRWeaponTorsoGap::bClear(TorsoGap.Torso),
		FString::Printf(TEXT("%s weapon rear stays clear of the torso %s"), *Label, *Where),
		SRWeaponTorsoGap::Text(TorsoGap) + Suffix);
	Check(SRWeaponTorsoGap::bClear(TorsoGap.ShoulderArm),
		FString::Printf(TEXT("%s weapon rear stays clear of the shoulder and arm armor %s"), *Label, *Where),
		SRWeaponTorsoGap::TextShoulderArm(TorsoGap) + Suffix);
	const SRWeaponHandContact::FContact HandContact = SRWeaponHandContact::Measure(Enemy);
	Check(SRWeaponHandContact::bContact(HandContact),
		FString::Printf(TEXT("%s hands stay in contact with the stock %s"), *Label, *Where),
		SRWeaponHandContact::Text(HandContact) + Suffix);
}

void ASRWeaponHoldCaptureTest::TickClipShowcase(float DeltaSeconds)
{
	// Freeze each remaining shared clip on the Marine (Rifle and Pistol), on two enemies
	// with the shared hold and on the two hold-override rigs (Boss, Miniboss) in their walk,
	// run, cover and reload clips. Save a close frame and check that both hands still hold
	// the weapon.
	static const TCHAR* ClipKeys[] = {
		TEXT("Walk_Backward_with_Gun_inplace"),
		TEXT("Walk_Fight_Forward_inplace"),
		TEXT("Cautious_Crouch_Walk_Backward_inplace"),
		TEXT("Cautious_Crouch_Walk_Forward_inplace"),
		TEXT("Crouch_Walk_Left_with_Gun_inplace"),
		TEXT("Crouch_and_Step_Back"),
		TEXT("Walk_Forward_While_Shooting_inplace"),
		TEXT("Rifle_Charge_inplace")
	};
	static const float ClipTimes[] = { 0.45f, 0.75f, 0.55f, 0.50f, 0.55f, 1.10f, 1.40f, 0.22f };
	// The clips the enemy walk, run, cover and reload states play. The hold-override rigs keep
	// the same hand targets in every clip, so these show whether the hold stays clean.
	static const TCHAR* HoldClipKeys[] = {
		TEXT("Walk_Fight_Forward_inplace"),
		TEXT("Walk_Forward_While_Shooting_inplace"),
		TEXT("Rifle_Charge_inplace"),
		TEXT("Crouch_and_Step_Back"),
		TEXT("Cautious_Crouch_Walk_Backward_inplace")
	};
	static const float HoldClipTimes[] = { 0.75f, 1.40f, 0.22f, 1.10f, 0.55f };
	static const TCHAR* GroupNames[] = { TEXT("MarineRifle"), TEXT("MarinePistol"), TEXT("EnemyTrooper"), TEXT("EnemyRaider"),
		TEXT("EnemyBoss"), TEXT("EnemyMiniBoss") };
	static const int32 GroupCounts[] = { 8, 6, 8, 8, 5, 5 };
	const int32 GroupCount = UE_ARRAY_COUNT(GroupCounts);
	int32 ShotTotal = 0;
	for (const int32 Count : GroupCounts)
	{
		ShotTotal += Count;
	}
	auto GroupEnemy = [this](int32 Group) -> ASREnemyCharacter*
	{
		return Group >= 2 && Group < 2 + UE_ARRAY_COUNT(ClipEnemies) ? ClipEnemies[Group - 2].Get() : nullptr;
	};

	if (!bClipShowcaseSetup)
	{
		bClipShowcaseSetup = true;
		ReleaseAllInput();
		if (USRWeaponInventoryComponent* Inventory = Marine->GetWeaponInventory())
		{
			if (!Inventory->OwnsWeapon(FName(TEXT("standard_assault_rifle"))))
			{
				Inventory->AddOwnedWeapon(FName(TEXT("standard_assault_rifle")));
			}
			if (!Inventory->OwnsWeapon(FName(TEXT("service_mag_pistol"))))
			{
				Inventory->AddOwnedWeapon(FName(TEXT("service_mag_pistol")));
			}
		}
		Marine->EquipWeaponById(FName(TEXT("standard_assault_rifle")));
		PrepareMarineAt(FVector(-1400.0f, -1300.0f, 100.0f), 0.0f);
		if (UWorld* World = GetWorld())
		{
			// Place the two showcase enemies in the open lineup area, away from the Marine,
			// and release their AI controllers so they stand still while the clips play.
			const FVector Base = Marine->GetActorLocation();
			const FVector Focus = Base + FVector(140.0f, 0.0f, 0.0f);
			const FVector RightDir(0.778f, -0.628f, 0.0f);
			const FVector TowardCamera(0.628f, 0.778f, 0.0f);
			FActorSpawnParameters SpawnParams;
			SpawnParams.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
			auto SpawnShowcaseEnemy = [&](ESREnemyArchetype Archetype, float Lateral, float Depth) -> ASREnemyCharacter*
			{
				const FVector SpawnLocation = Focus + RightDir * Lateral + TowardCamera * Depth;
				ASREnemyCharacter* Enemy = World->SpawnActor<ASREnemyCharacter>(ASREnemyCharacter::StaticClass(),
					SpawnLocation, FRotator(0.0f, 52.0f, 0.0f), SpawnParams);
				if (!Enemy)
				{
					return nullptr;
				}
				Enemy->SetEnemyArchetype(Archetype);
				Enemy->AddTickPrerequisiteActor(Marine.Get());
				if (AController* EnemyController = Enemy->GetController())
				{
					EnemyController->UnPossess();
				}
				if (UCharacterMovementComponent* MoveComp = Enemy->GetCharacterMovement())
				{
					MoveComp->StopMovementImmediately();
					MoveComp->DisableMovement();
				}
				Enemy->SetActorLocationAndRotation(SpawnLocation, FRotator(0.0f, 52.0f, 0.0f), false, nullptr, ETeleportType::TeleportPhysics);
				return Enemy;
			};
			ClipEnemies[0] = SpawnShowcaseEnemy(ESREnemyArchetype::AlienTrooper, -60.0f, 100.0f);
			ClipEnemies[1] = SpawnShowcaseEnemy(ESREnemyArchetype::PirateRaider, 60.0f, 100.0f);
			ClipEnemies[2] = SpawnShowcaseEnemy(ESREnemyArchetype::AlienBoss, -380.0f, 40.0f);
			ClipEnemies[3] = SpawnShowcaseEnemy(ESREnemyArchetype::AlienMiniBoss, 380.0f, 40.0f);
			for (int32 Index = 0; Index < UE_ARRAY_COUNT(ClipEnemies); ++Index)
			{
				if (ClipEnemies[Index].IsValid())
				{
					ClipEnemyStarts[Index] = ClipEnemies[Index]->GetActorLocation();
				}
			}
			PrepareMarineAt(FVector(Focus.X + TowardCamera.X * 1800.0f, Focus.Y + TowardCamera.Y * 1800.0f, Base.Z), 180.0f);
		}
		// This actor must tick after the characters so the frozen clip pose is the last write.
		AddTickPrerequisiteActor(Marine.Get());
		for (const TWeakObjectPtr<ASREnemyCharacter>& Enemy : ClipEnemies)
		{
			if (Enemy.IsValid())
			{
				AddTickPrerequisiteActor(Enemy.Get());
			}
		}
		PhaseTime = 0.0f;
		return;
	}

	if (!bClipRefMeasured)
	{
		// Reference: freeze the enemy's live combat idle clip (the stance shown in the enemy
		// captures) and measure its support-hand gap, so the clips can be compared with it.
		if (PhaseTime < 0.4f)
		{
			return;
		}
		if (!ClipRefSequence)
		{
			ClipRefSequence = LoadObject<UAnimSequence>(nullptr, TEXT("/Game/Animations/Enemies/AS_Combat_Stance.AS_Combat_Stance"));
		}
		if (!ClipRefSequence)
		{
			bClipRefMeasured = true;
			return;
		}
		for (const TWeakObjectPtr<ASREnemyCharacter>& Enemy : ClipEnemies)
		{
			if (USkeletalMeshComponent* EnemyMesh = Enemy.IsValid() ? Enemy->GetEnemySkeletalMesh() : nullptr)
			{
				EnemyMesh->SetAnimationMode(EAnimationMode::AnimationSingleNode);
				EnemyMesh->PlayAnimation(ClipRefSequence, true);
				EnemyMesh->SetPlayRate(0.0f);
				EnemyMesh->SetPosition(0.5f, false);
				EnemyMesh->TickAnimation(0.0f, false);
				EnemyMesh->RefreshBoneTransforms();
			}
		}
		ClipShotElapsed += DeltaSeconds;
		if (ClipShotElapsed >= 0.2f)
		{
			auto RefGap = [](const ASREnemyCharacter* Enemy)
			{
				return (Enemy && Enemy->GetEnemyWeapon() && Enemy->GetEnemySkeletalMesh())
					? LeftPalmAxisGap(Enemy->GetEnemyWeapon(), Enemy->GetEnemySkeletalMesh()) : 1000.0f;
			};
			for (int32 Index = 0; Index < UE_ARRAY_COUNT(ClipEnemies); ++Index)
			{
				ClipEnemyRefGaps[Index] = RefGap(ClipEnemies[Index].Get());
			}
			ClipBossRef = MeasureHoldReach(ClipEnemies[2].Get());
			ClipMiniBossRef = MeasureHoldReach(ClipEnemies[3].Get());
			bClipRefMeasured = true;
			LogStep(TEXT("combat idle reference"), FString::Printf(TEXT("trooperPalmGap=%.2f raiderPalmGap=%.2f bossPalmGap=%.2f miniBossPalmGap=%.2f"),
				ClipEnemyRefGaps[0], ClipEnemyRefGaps[1], ClipEnemyRefGaps[2], ClipEnemyRefGaps[3]));
			LogStep(TEXT("boss hold reference"), HoldReachDetail(ClipBossRef, ClipBossRef));
			LogStep(TEXT("miniboss hold reference"), HoldReachDetail(ClipMiniBossRef, ClipMiniBossRef));
		}
		return;
	}

	if (ClipShotIndex >= ShotTotal)
	{
		TickClipFiring(DeltaSeconds);
		return;
	}

	if (!bClipShotEntered)
	{
		if (PhaseTime < 0.4f)
		{
			return;
		}
		int32 Group = 0;
		int32 Local = ClipShotIndex;
		while (Group < GroupCount - 1 && Local >= GroupCounts[Group])
		{
			Local -= GroupCounts[Group];
			++Group;
		}
		const bool bHoldRig = Group >= 4;
		const TCHAR* ClipKey = bHoldRig ? HoldClipKeys[Local] : ClipKeys[Local];
		USkeletalMeshComponent* SubjectMesh = nullptr;
		FString SequenceFolder = TEXT("/Game/Animations/Marine");
		if (Group <= 1)
		{
			const FName WeaponId(Group == 0 ? TEXT("standard_assault_rifle") : TEXT("service_mag_pistol"));
			const ASRWeaponBase* Equipped = Marine->GetEquippedWeapon();
			if (!Equipped || Equipped->GetCatalogWeaponId() != WeaponId)
			{
				Marine->EquipWeaponById(WeaponId);
				PhaseTime = 0.0f;
				return;
			}
			SubjectMesh = Marine->GetMesh();
		}
		else
		{
			ASREnemyCharacter* EnemyActor = GroupEnemy(Group);
			SubjectMesh = EnemyActor ? EnemyActor->GetEnemySkeletalMesh() : nullptr;
			SequenceFolder = TEXT("/Game/Animations/Enemies");
		}
		const FString SequencePath = FString::Printf(TEXT("%s/AS_%s.AS_%s"), *SequenceFolder, ClipKey, ClipKey);
		ClipSequence = LoadObject<UAnimSequence>(nullptr, *SequencePath);
		if (!SubjectMesh || !ClipSequence)
		{
			Check(false, FString::Printf(TEXT("%s %s clip loads"), GroupNames[Group], ClipKey),
				FString::Printf(TEXT("mesh=%d sequence=%d path=%s"), SubjectMesh ? 1 : 0, ClipSequence ? 1 : 0, *SequencePath));
			++ClipShotIndex;
			return;
		}
		ClipShotGroup = Group;
		ClipShotLocal = Local;
		ClipShotTime = bHoldRig ? HoldClipTimes[Local] : ClipTimes[Local];
		ClipShotLabel = FString::Printf(TEXT("WeaponClip_%s_%s"), GroupNames[Group], ClipKey);
		bClipShotEntered = true;
		bShotRequested = false;
		ClipShotElapsed = 0.0f;
	}

	USkeletalMeshComponent* SubjectMesh = nullptr;
	const AActor* SubjectActor = nullptr;
	if (ClipShotGroup <= 1)
	{
		SubjectMesh = Marine->GetMesh();
		SubjectActor = Marine.Get();
	}
	else if (ASREnemyCharacter* EnemyActor = GroupEnemy(ClipShotGroup))
	{
		SubjectMesh = EnemyActor->GetEnemySkeletalMesh();
		SubjectActor = EnemyActor;
	}
	if (!SubjectMesh || !SubjectActor || !ClipSequence)
	{
		FinishClipShowcase();
		return;
	}

	// Re-assert the clip and its frozen time after the character ticked. Pause the
	// playback and refresh the pose so the sample does not move with the frame rate.
	SubjectMesh->SetAnimationMode(EAnimationMode::AnimationSingleNode);
	SubjectMesh->PlayAnimation(ClipSequence, true);
	SubjectMesh->SetPlayRate(0.0f);
	if (UAnimInstance* AnimInstance = SubjectMesh->GetAnimInstance())
	{
		AnimInstance->SetRootMotionMode(ERootMotionMode::IgnoreRootMotion);
	}
	SubjectMesh->SetPosition(ClipShotTime, false);
	SubjectMesh->TickAnimation(0.0f, false);
	SubjectMesh->RefreshBoneTransforms();

	const bool bHandsPresent = SubjectMesh->GetBoneIndex(FName(TEXT("hand_r"))) != INDEX_NONE
		&& SubjectMesh->GetBoneIndex(FName(TEXT("hand_l"))) != INDEX_NONE;
	const FVector RightHand = bHandsPresent ? SubjectMesh->GetSocketLocation(FName(TEXT("hand_r"))) : SubjectActor->GetActorLocation();
	const FVector LeftHand = bHandsPresent ? SubjectMesh->GetSocketLocation(FName(TEXT("hand_l"))) : RightHand;
	const FVector Focus = (RightHand + LeftHand) * 0.5f;
	SetupCamera(Focus, SubjectActor->GetActorForwardVector() * 230.0f + SubjectActor->GetActorRightVector() * 55.0f + FVector(0.0f, 0.0f, 30.0f), 40.0f);

	ClipShotElapsed += DeltaSeconds;
	const ASRWeaponBase* ShotWeapon = nullptr;
	if (ClipShotGroup <= 1)
	{
		ShotWeapon = Marine->GetEquippedWeapon();
	}
	else if (const ASREnemyCharacter* EnemyActor = GroupEnemy(ClipShotGroup))
	{
		ShotWeapon = EnemyActor->GetEnemyWeapon();
	}
	if (!bShotRequested && ClipShotElapsed >= 0.25f)
	{
		RequestShot(ClipShotLabel + TEXT(".png"));
		return;
	}
	if (bShotRequested && ShotFinished() && ClipShotElapsed >= 0.25f)
	{
		const float PalmGap = (ShotWeapon && SubjectMesh) ? LeftPalmAxisGap(ShotWeapon, SubjectMesh) : 1000.0f;
		const float RightGap = (ShotWeapon && bHandsPresent)
			? FVector::Dist(ShotWeapon->GetWeaponGripLocation(), RightHand) : 1000.0f;
		const float LeftCurl = FingerCurlRatio(SubjectMesh, TEXT("l"));
		const float RightCurl = FingerCurlRatio(SubjectMesh, TEXT("r"));
		const FVector HandDir = LeftHand - RightHand;
		const float HandDot = (ShotWeapon && HandDir.SizeSquared() > 1.0f)
			? FVector::DotProduct(HandDir.GetSafeNormal(), ShotWeapon->GetActorForwardVector()) : -1.0f;
		const float WeaponDot = ShotWeapon
			? FVector::DotProduct(ShotWeapon->GetActorForwardVector(), SubjectActor->GetActorForwardVector()) : -1.0f;
		// Aim details: the barrel line along the facing (wpnDot), its pitch and its upright roll.
		const float WeaponPitchDeg = ShotWeapon
			? FMath::RadiansToDegrees(FMath::Asin(FMath::Clamp(static_cast<float>(ShotWeapon->GetActorForwardVector().Z), -1.0f, 1.0f))) : 90.0f;
		const float WeaponUpDot = ShotWeapon
			? static_cast<float>(FVector::DotProduct(ShotWeapon->GetActorUpVector(), FVector::UpVector)) : -1.0f;
		const TCHAR* ShotClipKey = ClipShotGroup >= 4 ? HoldClipKeys[ClipShotLocal] : ClipKeys[ClipShotLocal];
		const bool bHoldRig = ClipShotGroup >= 4;
		const FString FileName = ClipShotLabel + TEXT(".png");
		const bool bFrame = bHeadless || IFileManager::Get().FileExists(*ShotPath(FileName));
		const float Moved = ClipShotGroup >= 2 ? FVector::Dist(SubjectActor->GetActorLocation(), ClipEnemyStarts[ClipShotGroup - 2]) : 0.0f;
		const bool bStill = Moved < 1.0f;
		// The Marine clips must match the idle hold limit (4.5 cm). Enemy clips are compared
		// with the enemy's live combat idle hold: they must not sit worse than that stance + 1 cm.
		const float RefGap = ClipShotGroup >= 2 ? ClipEnemyRefGaps[ClipShotGroup - 2] : 0.0f;
		const float PalmLimit = (ClipShotGroup >= 2 && RefGap > 0.0f && RefGap < 100.0f) ? RefGap + 1.0f : 4.5f;
		const bool bHoldOk = ShotWeapon && ShotWeapon->IsWeaponHeldInHand() && RightGap < 8.0f
			&& PalmGap < PalmLimit && LeftCurl < 0.75f && RightCurl < 0.75f && bStill && bFrame;
		Check(bHoldOk, FString::Printf(TEXT("%s two-hand hold on %s"), GroupNames[ClipShotGroup], ShotClipKey),
			FString::Printf(TEXT("palmGap=%.2f palmLimit=%.2f rightGap=%.2f leftCurl=%.2f rightCurl=%.2f handDot=%.2f wpnDot=%.2f pitch=%.1f upDot=%.2f moved=%.2f frame=%s | %s"),
				PalmGap, PalmLimit, RightGap, LeftCurl, RightCurl, HandDot, WeaponDot, WeaponPitchDeg, WeaponUpDot,
				Moved, bFrame ? TEXT("yes") : TEXT("no"), *FileName));
		if (ClipShotGroup >= 2 && !bHoldRig)
		{
			// Trooper and Raider are hand-line rigs: the barrel follows the hand line and stays
			// close to the enemy facing, the same rule the Combat_Stance hold check uses.
			const bool bAimOk = ShotWeapon && HandDot > 0.95f && WeaponDot > 0.90f;
			Check(bAimOk, FString::Printf(TEXT("%s keeps the hand-line aim on %s"), GroupNames[ClipShotGroup], ShotClipKey),
				FString::Printf(TEXT("handDot=%.2f wpnDot=%.2f pitch=%.1f deg upDot=%.2f | %s"), HandDot, WeaponDot, WeaponPitchDeg, WeaponUpDot, *FileName));
		}
		if (bHoldRig)
		{
			// The hold-override rigs point the barrel along their facing, level and upright;
			// the hand line does not steer the barrel, so handDot is printed only.
			const bool bAimOk = ShotWeapon && WeaponDot > 0.95f
				&& FMath::Abs(WeaponPitchDeg) < 3.0f && WeaponUpDot > 0.95f;
			Check(bAimOk, FString::Printf(TEXT("%s keeps the facing aim on %s"), GroupNames[ClipShotGroup], ShotClipKey),
				FString::Printf(TEXT("handDot=%.2f wpnDot=%.2f pitch=%.1f deg upDot=%.2f | %s"), HandDot, WeaponDot, WeaponPitchDeg, WeaponUpDot, *FileName));
			// No arm stretch: the upper arm and forearm keep the Combat_Stance lengths.
			const ASREnemyCharacter* EnemySubject = Cast<ASREnemyCharacter>(SubjectActor);
			const FHoldReach Reach = MeasureHoldReach(EnemySubject);
			const FHoldReach& Ref = ClipShotGroup == 4 ? ClipBossRef : ClipMiniBossRef;
			const float LengthTolerance = 0.5f;
			const float MissLimit = 1.5f;
			const bool bLengthOk = Reach.bValid && Ref.bValid
				&& FMath::Abs(Reach.UpperR - Ref.UpperR) < LengthTolerance && FMath::Abs(Reach.ForeR - Ref.ForeR) < LengthTolerance
				&& FMath::Abs(Reach.UpperL - Ref.UpperL) < LengthTolerance && FMath::Abs(Reach.ForeL - Ref.ForeL) < LengthTolerance;
			Check(bLengthOk, FString::Printf(TEXT("%s keeps arm length on %s"), GroupNames[ClipShotGroup], ShotClipKey),
				HoldReachDetail(Reach, Ref) + FString::Printf(TEXT(" | %s"), *FileName));
			// Both wrists reach their hold targets: the elbows keep a bend and the solve never
			// clamps a straight arm short of the target.
			const bool bReachOk = Reach.bValid && Reach.RightMiss < MissLimit && Reach.LeftMiss < MissLimit
				&& Reach.ElbowBendR >= SRArmIK::MinElbowBendDeg - 1.0f && Reach.ElbowBendR <= SRArmIK::MaxElbowBendDeg + 1.0f
				&& Reach.ElbowBendL >= SRArmIK::MinElbowBendDeg - 1.0f && Reach.ElbowBendL <= SRArmIK::MaxElbowBendDeg + 1.0f;
			Check(bReachOk, FString::Printf(TEXT("%s reaches both hold points on %s"), GroupNames[ClipShotGroup], ShotClipKey),
				HoldReachDetail(Reach, Ref) + FString::Printf(TEXT(" missLimit=%.1f | %s"), MissLimit, *FileName));
			// The front clip camera hides the contact point, so measure the hold directly.
			CheckBulkyWeaponHold(EnemySubject, GroupNames[ClipShotGroup], FString::Printf(TEXT("on %s"), ShotClipKey),
				FString::Printf(TEXT(" | %s"), *FileName));
		}
		CheckArmStructure(SubjectMesh, GroupNames[ClipShotGroup], FString::Printf(TEXT("clip %s"), ShotClipKey));
		bClipShotEntered = false;
		bShotRequested = false;
		ClipSequence = nullptr;
		++ClipShotIndex;
		PhaseTime = 0.4f;
	}
}

void ASRWeaponHoldCaptureTest::TickClipFiring(float DeltaSeconds)
{
	// After the clips, the Boss and the Miniboss each shoot a target board 5 m ahead, so
	// their shots still land with the weapon held further forward.
	static const TCHAR* FireLabels[] = { TEXT("Alien Robot Boss"), TEXT("Alien Robot MiniBoss") };
	const int32 FireCount = UE_ARRAY_COUNT(FireLabels);
	if (ClipFireIndex >= FireCount)
	{
		FinishClipShowcase();
		return;
	}
	const TCHAR* Label = FireLabels[ClipFireIndex];
	ASREnemyCharacter* Enemy = ClipEnemies[ClipFireIndex + 2].Get();
	USkeletalMeshComponent* EnemyMesh = Enemy ? Enemy->GetEnemySkeletalMesh() : nullptr;
	ASRWeaponBase* EnemyWeapon = Enemy ? Enemy->GetEnemyWeapon() : nullptr;
	if (!Enemy || !EnemyMesh || !EnemyWeapon)
	{
		Check(false, FString::Printf(TEXT("%s fires at a target with the forward weapon"), Label), TEXT("enemy, mesh or weapon missing"));
		bClipFireArmed = false;
		++ClipFireIndex;
		return;
	}
	if (!bClipFireArmed)
	{
		UWorld* World = GetWorld();
		if (!World)
		{
			FinishClipShowcase();
			return;
		}
		// Stop forcing the clip: the enemy plays its own combat pose and fires when its brain
		// picks the attack action on the target board.
		EnemyMesh->Stop();
		const FVector FloorAhead = Enemy->GetActorLocation() + Enemy->GetActorForwardVector().GetSafeNormal2D() * 500.0f;
		FActorSpawnParameters SpawnParams;
		SpawnParams.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
		ClipFireTarget = World->SpawnActor<ASRShootTarget>(ASRShootTarget::StaticClass(),
			FVector(FloorAhead.X, FloorAhead.Y, 0.0f), FRotator::ZeroRotator, SpawnParams);
		if (!ClipFireTarget.IsValid())
		{
			Check(false, FString::Printf(TEXT("%s fires at a target with the forward weapon"), Label), TEXT("target board spawn failed"));
			++ClipFireIndex;
			return;
		}
		ClipFireTarget->SetMaxHealthAndStopRocks(500.0f);
		Enemy->BaseAimErrorDegrees = 0.0f;
		Enemy->ApplyDifficultyMode(Enemy->GetAppliedDifficulty());
		Enemy->CurrentAmmo = Enemy->MagazineSize;
		Enemy->bReloading = false;
		if (USRUtilityBrainComponent* Brain = Enemy->GetUtilityBrain())
		{
			Brain->bAutoEvaluate = false;
			Brain->bAutoFindPlayerMarines = false;
			// UpdateUtilityContext runs on the enemy tick, before this actor resets the ammo;
			// set the ammo input here so the reload decision cannot win on the stale value.
			Brain->Context.SelfAmmo = 1.0f;
			Brain->TargetActors.Reset();
			Brain->TargetSamples.Reset();
			Brain->TargetActors.Add(ClipFireTarget.Get());
		}
		ClipFireShotsBefore = Enemy->GetShotsFired();
		ClipFireAmmoBefore = Enemy->GetCurrentAmmo();
		ClipFireTargetHealthBefore = ClipFireTarget->GetHealth();
		ClipFireTime = 0.0f;
		bClipFireArmed = true;
		Enemy->EvaluateDecisionNow();
		return;
	}
	ClipFireTime += DeltaSeconds;
	const bool bFired = Enemy->GetShotsFired() > ClipFireShotsBefore && Enemy->GetCurrentAmmo() < ClipFireAmmoBefore
		&& ClipFireTarget.IsValid() && ClipFireTarget->GetHealth() < ClipFireTargetHealthBefore - 0.5f;
	if (!bFired && ClipFireTime <= 4.0f)
	{
		return;
	}
	const FVector MuzzleLocal = Enemy->GetActorTransform().InverseTransformPosition(EnemyWeapon->GetMuzzleLocation());
	const float WeaponDot = FVector::DotProduct(EnemyWeapon->GetActorForwardVector(), Enemy->GetActorForwardVector());
	Check(bFired, FString::Printf(TEXT("%s fires at a target with the forward weapon"), Label),
		FString::Printf(TEXT("action=%s shots=%d ammo=%d / %d targetHealth=%.0f to %.0f muzzleAhead=%.0f cm wpnDot=%.2f after=%.2f s"),
			*Enemy->CurrentActionId.ToString(), Enemy->GetShotsFired(), Enemy->GetCurrentAmmo(), Enemy->GetMagazineSize(),
			ClipFireTargetHealthBefore, ClipFireTarget.IsValid() ? ClipFireTarget->GetHealth() : -1.0f,
			MuzzleLocal.X, WeaponDot, ClipFireTime));
	if (ClipFireTarget.IsValid())
	{
		ClipFireTarget->Destroy();
	}
	ClipFireTarget = nullptr;
	bClipFireArmed = false;
	++ClipFireIndex;
}

void ASRWeaponHoldCaptureTest::FinishClipShowcase()
{
	if (bFinished)
	{
		return;
	}
	bFinished = true;
	const FString Summary = FString::Printf(TEXT("RESULT: %s (%d checks, %d failed)"),
		Failures == 0 ? TEXT("PASS") : TEXT("FAIL"), Checks, Failures);
	Results.Add(Summary);
	UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[WeaponClipCapture] %s"), *Summary);
	const FString ReportPath = FPaths::ProjectSavedDir() / TEXT("WeaponClipCaptureReport.txt");
	FFileHelper::SaveStringToFile(FString::Join(Results, TEXT("\n")) + TEXT("\n"), *ReportPath);
	UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[WeaponClipCapture] report written to %s"), *ReportPath);
	if (APlayerController* PC = UGameplayStatics::GetPlayerController(this, 0))
	{
		UKismetSystemLibrary::QuitGame(this, PC, EQuitPreference::Quit, false);
	}
	else
	{
		FPlatformMisc::RequestExit(false);
	}
}

void ASRWeaponHoldCaptureTest::Finish()
{
	if (bFinished)
	{
		return;
	}
	bFinished = true;
	ReleaseAllInput();
	SetHandCloseupHudHidden(false);
	if (bMarinePawnTraceIgnored && Marine.IsValid() && Marine->GetCapsuleComponent())
	{
		Marine->GetCapsuleComponent()->SetCollisionResponseToChannel(ECC_Pawn, ECR_Block);
		bMarinePawnTraceIgnored = false;
	}
	const FString Summary = FString::Printf(TEXT("RESULT: %s (%d checks, %d failed)"),
		Failures == 0 ? TEXT("PASS") : TEXT("FAIL"), Checks, Failures);
	Results.Add(Summary);
	if (Failures == 0)
	{
		UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[WeaponHoldCapture] %s"), *Summary);
	}
	else
	{
		UE_LOG(LogAetherwakeEmpires, Error, TEXT("[WeaponHoldCapture] %s"), *Summary);
	}
	const FString ReportPath = FPaths::ProjectSavedDir() / FString::Printf(TEXT("WeaponHoldCapture_%sReport.txt"), *ArmorTag);
	FFileHelper::SaveStringToFile(FString::Join(Results, TEXT("\n")) + TEXT("\n"), *ReportPath);
	UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[WeaponHoldCapture] report written to %s"), *ReportPath);
	if (APlayerController* PC = UGameplayStatics::GetPlayerController(this, 0))
	{
		UKismetSystemLibrary::QuitGame(this, PC, EQuitPreference::Quit, false);
	}
	else
	{
		FPlatformMisc::RequestExit(false);
	}
}
