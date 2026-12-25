#include "Tests/SRCoverMotionCheck.h"

#include "Tests/SRTestInput.h"
#include "Tests/SRTestMarineCharacter.h"

#include "AI/SREnemyCharacter.h"
#include "AetherwakeEmpires.h"
#include "Animation/AnimMontage.h"
#include "Animation/AnimSequence.h"
#include "Camera/CameraActor.h"
#include "Camera/CameraComponent.h"
#include "Components/PointLightComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/GameViewportClient.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/Controller.h"
#include "GameFramework/PlayerController.h"
#include "HAL/FileManager.h"
#include "Kismet/GameplayStatics.h"
#include "Kismet/KismetSystemLibrary.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Player/SRMarineCharacter.h"
#include "Weapons/SRWeaponAnimComponent.h"
#include "Weapons/SRWeaponBase.h"
#include "UnrealClient.h"

namespace
{
	FTransform SRCoverRefBoneComponentSpace(const FReferenceSkeleton& Ref, int32 BoneIndex)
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

	// Same measure as the weapon hold capture: wrist-to-middle-fingertip distance divided by
	// the rest distance. About 0.5 is a closed grip; an open hand stays near 1.0.
	float SRCoverFingerCurl(const USkeletalMeshComponent* Mesh, const TCHAR* Side)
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
		const float RestDist = FVector::Dist(SRCoverRefBoneComponentSpace(Ref, TipIndex).GetLocation(),
			SRCoverRefBoneComponentSpace(Ref, WristIndex).GetLocation());
		if (RestDist < KINDA_SMALL_NUMBER)
		{
			return 10.0f;
		}
		const FTransform ToComponent = Mesh->GetComponentTransform().Inverse();
		const FVector Wrist = ToComponent.TransformPosition(Mesh->GetBoneLocation(WristBone, EBoneSpaces::WorldSpace));
		const FVector Tip = ToComponent.TransformPosition(Mesh->GetBoneLocation(TipBone, EBoneSpaces::WorldSpace));
		return FVector::Dist(Tip, Wrist) / RestDist;
	}

	FBox SRCoverWeaponBounds(const ASRWeaponBase* Weapon)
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

	// Distance from a hand bone to the weapon box; 0 when the hand is inside the box.
	float SRCoverHandToWeapon(const USkeletalMeshComponent* Mesh, const TCHAR* Bone, const FBox& Bounds)
	{
		const FName BoneName(Bone);
		if (!Mesh || !Bounds.IsValid || Mesh->GetBoneIndex(BoneName) == INDEX_NONE)
		{
			return -1.0f;
		}
		const FVector Point = Mesh->GetBoneLocation(BoneName, EBoneSpaces::WorldSpace);
		const FVector Closest(FMath::Clamp(Point.X, Bounds.Min.X, Bounds.Max.X),
			FMath::Clamp(Point.Y, Bounds.Min.Y, Bounds.Max.Y), FMath::Clamp(Point.Z, Bounds.Min.Z, Bounds.Max.Z));
		return static_cast<float>(FVector::Dist(Point, Closest));
	}

	// A support hand on the fore-end sits near the bore line and in front of the trigger
	// hand. The weapon box test alone also accepts a hand that only sits inside the long
	// box, for example a hand held at the chest while the rifle body runs past it.
	// The bore line runs through the weapon centre along the weapon forward axis; the
	// muzzle sits three cm past the half length (see ASRWeaponBase::GetMuzzleLocation).
	struct FSRCoverSupportHand
	{
		float BoreCm = 1000.0f;    // Distance from the hand bone to the bore line.
		float AlongPct = -1.0f;    // Position along the bore line: 0 at the rear end, 1 at the muzzle.
	};

	FSRCoverSupportHand SRCoverSupportHandMeasure(const ASRWeaponBase* Weapon, const USkeletalMeshComponent* Mesh, const TCHAR* Bone)
	{
		FSRCoverSupportHand Result;
		const FName BoneName(Bone);
		if (!Weapon || !Mesh || Mesh->GetBoneIndex(BoneName) == INDEX_NONE)
		{
			return Result;
		}
		const FVector Centre = Weapon->GetActorLocation();
		const FVector Forward = Weapon->GetActorForwardVector().GetSafeNormal();
		const float HalfLength = static_cast<float>(FVector::Dist(Centre, Weapon->GetMuzzleLocation())) - 3.0f;
		if (HalfLength < 5.0f || Forward.IsNearlyZero())
		{
			return Result;
		}
		const FVector Offset = Mesh->GetBoneLocation(BoneName, EBoneSpaces::WorldSpace) - Centre;
		const float Along = static_cast<float>(FVector::DotProduct(Offset, Forward));
		Result.BoreCm = static_cast<float>((Offset - Forward * Along).Size());
		Result.AlongPct = (Along + HalfLength) / (HalfLength * 2.0f);
		return Result;
	}

	// Limits for a real support hand on the fore-end: near the bore line, and in the
	// forward part of the weapon ahead of the trigger hand (rifle grip sits at 0.31). The
	// upper limit lets the wrist sit at the front tip: the palm wraps the end from there.
	constexpr float CoverSupportMaxBoreCm = 8.0f;
	constexpr float CoverSupportMinAlongPct = 0.38f;
	constexpr float CoverSupportMaxAlongPct = 1.10f;

	FVector SRCoverHandMid(const USkeletalMeshComponent* Mesh, const AActor* Fallback)
	{
		FVector Result = Fallback ? Fallback->GetActorLocation() + FVector(0.0f, 0.0f, 115.0f) : FVector::ZeroVector;
		if (Mesh && Mesh->GetBoneIndex(FName(TEXT("hand_r"))) != INDEX_NONE)
		{
			const FVector HandR = Mesh->GetBoneLocation(FName(TEXT("hand_r")), EBoneSpaces::WorldSpace);
			const FVector HandL = Mesh->GetBoneIndex(FName(TEXT("hand_l"))) != INDEX_NONE
				? Mesh->GetBoneLocation(FName(TEXT("hand_l")), EBoneSpaces::WorldSpace) : HandR;
			Result = (HandR + HandL) * 0.5f;
		}
		return Result;
	}
}

ASRCoverMotionCheck::ASRCoverMotionCheck()
{
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.TickInterval = 0.0f;
}

APlayerController* ASRCoverMotionCheck::GetPC() const
{
	return Marine.IsValid() ? Cast<APlayerController>(Marine->GetController()) : nullptr;
}

void ASRCoverMotionCheck::SetKey(const FKey& Key, bool bDown)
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

void ASRCoverMotionCheck::ReleaseAllInput()
{
	for (const FKey& Key : DownKeys)
	{
		if (APlayerController* PC = GetPC())
		{
			SRTestInput::SendKey(PC, Key, false);
		}
	}
	DownKeys.Reset();
}

FString ASRCoverMotionCheck::ShotPath(const FString& FileName) const
{
	return FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / FileName);
}

void ASRCoverMotionCheck::RequestShot(const FString& FileName, const FString& Detail)
{
	bShotRequested = true;
	ShotFile = FileName;
	PendingDetail = Detail;
	ShotRequestTime = TotalTime;
	if (!GEngine || !GEngine->GameViewport)
	{
		return;
	}
	FScreenshotRequest::RequestScreenshot(ShotPath(FileName), false, false);
	UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[CoverMotion] frame requested at %.2f s to %s"), TotalTime, *ShotPath(FileName));
}

bool ASRCoverMotionCheck::ShotFinished() const
{
	return bShotRequested && !FScreenshotRequest::IsScreenshotRequested();
}

bool ASRCoverMotionCheck::TickShotCheck(const TCHAR* StepLabel)
{
	if (!bShotRequested || !ShotFinished())
	{
		return false;
	}
	// The PNG lands a moment after the request clears. Wait up to 2 s for a written file so a
	// slow write never reads as a missing frame.
	const bool bFile = IFileManager::Get().FileSize(*ShotPath(ShotFile)) > 0;
	if (!bFile && TotalTime - ShotRequestTime < 2.0f)
	{
		return false;
	}
	bShotRequested = false;
	if (bFile) { ++ShotOk; } else { ++ShotBad; }
	Check(bFile, FString::Printf(TEXT("frame saved %s %s"), StepLabel, *ShotFile), PendingDetail);
	return true;
}

UPointLightComponent* ASRCoverMotionCheck::EnsureCaptureLight()
{
	if (!CaptureLight)
	{
		CaptureLight = NewObject<UPointLightComponent>(this, TEXT("CoverMotionCaptureLight"));
		CaptureLight->SetMobility(EComponentMobility::Movable);
		CaptureLight->SetIntensityUnits(ELightUnits::Candelas);
		CaptureLight->SetAttenuationRadius(1800.0f);
		CaptureLight->SetSourceRadius(12.0f);
		CaptureLight->SetCastShadows(false);
		CaptureLight->RegisterComponent();
	}
	return CaptureLight;
}

void ASRCoverMotionCheck::PlaceFollowCamera(const AActor* Subject, float SideDist, float ForwardDist, float UpDist, float FocusUp, float Fov)
{
	APlayerController* PC = GetPC();
	if (!Subject || !PC)
	{
		return;
	}
	if (!CaptureCamera)
	{
		FActorSpawnParameters Params;
		Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
		CaptureCamera = GetWorld()->SpawnActor<ACameraActor>(ACameraActor::StaticClass(),
			Subject->GetActorTransform(), Params);
	}
	if (!CaptureCamera)
	{
		return;
	}
	const FVector Forward = Subject->GetActorForwardVector();
	const FVector Right = Subject->GetActorRightVector();
	const FVector Focus = Subject->GetActorLocation() + FVector(0.0f, 0.0f, FocusUp);
	const FVector CamPos = Focus + Right * SideDist + Forward * ForwardDist + FVector(0.0f, 0.0f, UpDist - FocusUp);
	CaptureCamera->SetActorLocationAndRotation(CamPos, (Focus - CamPos).Rotation());
	UCameraComponent* Cam = CaptureCamera->GetCameraComponent();
	Cam->SetFieldOfView(Fov);
	// Capture light and fixed exposure, so the motion frames stay readable in the dim parts
	// of the test room (about 120 lux on the subject).
	FPostProcessSettings& PostProcess = Cam->PostProcessSettings;
	PostProcess.bOverride_AutoExposureMinBrightness = true;
	PostProcess.bOverride_AutoExposureMaxBrightness = true;
	PostProcess.AutoExposureMinBrightness = 6.3f;
	PostProcess.AutoExposureMaxBrightness = 6.3f;
	Cam->PostProcessBlendWeight = 1.0f;
	if (UPointLightComponent* Light = EnsureCaptureLight())
	{
		const float Dist = FVector::Dist(CamPos, Focus);
		Light->SetWorldLocation(CamPos + FVector(0.0f, 0.0f, 25.0f));
		Light->SetIntensity(0.012f * Dist * Dist);
	}
	PC->SetViewTarget(CaptureCamera);
}

FString ASRCoverMotionCheck::MarineDetail() const
{
	if (!Marine.IsValid())
	{
		return TEXT("marine=missing");
	}
	const USkeletalMeshComponent* Mesh = Marine->GetMesh();
	const ASRWeaponBase* Weapon = Marine->GetEquippedWeapon();
	const USRWeaponAnimComponent* Anim = Weapon ? Weapon->GetWeaponAnim() : nullptr;
	const FVector Velocity = Marine->GetVelocity();
	const FVector Forward = Marine->GetActorForwardVector();
	const float BackSpeed = static_cast<float>(-(Velocity | Forward));
	const FVector HandR = (Mesh && Mesh->GetBoneIndex(FName(TEXT("hand_r"))) != INDEX_NONE)
		? Mesh->GetBoneLocation(FName(TEXT("hand_r")), EBoneSpaces::WorldSpace) : FVector::ZeroVector;
	const FVector HandL = (Mesh && Mesh->GetBoneIndex(FName(TEXT("hand_l"))) != INDEX_NONE)
		? Mesh->GetBoneLocation(FName(TEXT("hand_l")), EBoneSpaces::WorldSpace) : HandR;
	const FBox Bounds = SRCoverWeaponBounds(Weapon);
	const float HandGap = static_cast<float>(FVector::Dist(HandR, HandL));
	const float RWpn = SRCoverHandToWeapon(Mesh, TEXT("hand_r"), Bounds);
				const float LWpn = SRCoverHandToWeapon(Mesh, TEXT("hand_l"), Bounds);
			const FSRCoverSupportHand LSupport = SRCoverSupportHandMeasure(Weapon, Mesh, TEXT("hand_l"));
			const FVector Location = Marine->GetActorLocation();
		return FString::Printf(
			TEXT("t=%.2f pos=(%.0f,%.0f) state=%s montage=%s clip=%.2f/%.2f speed=%.0f back=%.0f pose=%s aiming=%d crouched=%d handGap=%.1f rCurl=%.2f lCurl=%.2f rWpn=%.1f lWpn=%.1f lBore=%.1f lAlong=%.2f"),
			TotalTime, Location.X, Location.Y, *Marine->GetBodyAnimationStateName(), *Marine->GetActiveBodyAnimationName(),
			Marine->GetBodyAnimationPosition(), Marine->GetBodyAnimationLength(), static_cast<float>(Velocity.Size2D()), BackSpeed,
			Anim ? *Anim->GetCurrentPoseName() : TEXT("none"), Marine->IsAiming() ? 1 : 0, Marine->bIsCrouched ? 1 : 0,
			HandGap, SRCoverFingerCurl(Mesh, TEXT("r")), SRCoverFingerCurl(Mesh, TEXT("l")), RWpn, LWpn, LSupport.BoreCm, LSupport.AlongPct);
}

FString ASRCoverMotionCheck::EnemyDetail(const ASREnemyCharacter* Enemy) const
{
	if (!Enemy)
	{
		return TEXT("enemy=missing");
	}
	const USkeletalMeshComponent* Mesh = Enemy->GetEnemySkeletalMesh();
	const ASRWeaponBase* EnemyWeapon = Enemy->GetEnemyWeapon();
	const USkeletalMesh* Skinned = Mesh ? Mesh->GetSkeletalMeshAsset() : nullptr;
	const FVector Velocity = Enemy->GetVelocity();
	const FVector Forward = Enemy->GetActorForwardVector();
	const FVector HandR = (Mesh && Mesh->GetBoneIndex(FName(TEXT("hand_r"))) != INDEX_NONE)
		? Mesh->GetBoneLocation(FName(TEXT("hand_r")), EBoneSpaces::WorldSpace) : Enemy->GetActorLocation();
	const FVector HandL = (Mesh && Mesh->GetBoneIndex(FName(TEXT("hand_l"))) != INDEX_NONE)
		? Mesh->GetBoneLocation(FName(TEXT("hand_l")), EBoneSpaces::WorldSpace) : HandR;
	const FBox Bounds = SRCoverWeaponBounds(EnemyWeapon);
	return FString::Printf(
		TEXT("%s archetype=%d mesh=%s clip=%s state=%s animPos=%.2f speed=%.0f back=%.0f handGap=%.1f rCurl=%.2f lCurl=%.2f rWpn=%.1f lWpn=%.1f"),
		*Enemy->GetName(), static_cast<int32>(Enemy->GetEnemyArchetype()), Skinned ? *Skinned->GetName() : TEXT("none"),
		*Enemy->GetEnemyAnimationName(), *Enemy->GetEnemyAnimationStateName(), Enemy->GetEnemyAnimationPosition(),
		static_cast<float>(Velocity.Size2D()), static_cast<float>(-(Velocity | Forward)),
		static_cast<float>(FVector::Dist(HandR, HandL)), SRCoverFingerCurl(Mesh, TEXT("r")), SRCoverFingerCurl(Mesh, TEXT("l")),
		SRCoverHandToWeapon(Mesh, TEXT("hand_r"), Bounds), SRCoverHandToWeapon(Mesh, TEXT("hand_l"), Bounds));
}

void ASRCoverMotionCheck::LogStep(const FString& Step, const FString& Detail)
{
	const FString Line = FString::Printf(TEXT("STEP  %5.2fs  %-22s %s"), TotalTime, *Step, *Detail);
	Results.Add(Line);
	UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[CoverMotion] %s"), *Line);
}

void ASRCoverMotionCheck::Check(bool bCondition, const FString& Step, const FString& Detail)
{
	++Checks;
	if (!bCondition)
	{
		++Failures;
	}
	const FString Line = FString::Printf(TEXT("%s  %-44s %s"), bCondition ? TEXT("PASS") : TEXT("FAIL"), *Step, *Detail);
	Results.Add(Line);
	if (bCondition)
	{
		UE_LOG(LogAetherwakeEmpires, Log, TEXT("[CoverMotion] %s"), *Line);
	}
	else
	{
		UE_LOG(LogAetherwakeEmpires, Error, TEXT("[CoverMotion] %s"), *Line);
	}
}

void ASRCoverMotionCheck::RecordMarineSample()
{
	const USkeletalMeshComponent* Mesh = Marine.IsValid() ? Marine->GetMesh() : nullptr;
	const ASRWeaponBase* Weapon = Marine.IsValid() ? Marine->GetEquippedWeapon() : nullptr;
	const FBox Bounds = SRCoverWeaponBounds(Weapon);
	const FVector HandR = (Mesh && Mesh->GetBoneIndex(FName(TEXT("hand_r"))) != INDEX_NONE)
		? Mesh->GetBoneLocation(FName(TEXT("hand_r")), EBoneSpaces::WorldSpace) : FVector::ZeroVector;
	const FVector HandL = (Mesh && Mesh->GetBoneIndex(FName(TEXT("hand_l"))) != INDEX_NONE)
		? Mesh->GetBoneLocation(FName(TEXT("hand_l")), EBoneSpaces::WorldSpace) : HandR;
	const float HandGap = static_cast<float>(FVector::Dist(HandR, HandL));
	const float RWpn = SRCoverHandToWeapon(Mesh, TEXT("hand_r"), Bounds);
	const float LWpn = SRCoverHandToWeapon(Mesh, TEXT("hand_l"), Bounds);
	const FSRCoverSupportHand LSupport = SRCoverSupportHandMeasure(Weapon, Mesh, TEXT("hand_l"));
	const float RCurl = SRCoverFingerCurl(Mesh, TEXT("r"));
	const float LCurl = SRCoverFingerCurl(Mesh, TEXT("l"));
	StepMinGap = FMath::Min(StepMinGap, HandGap);
	StepMaxGap = FMath::Max(StepMaxGap, HandGap);
	StepMaxRWpn = FMath::Max(StepMaxRWpn, RWpn);
	StepMaxLWpn = FMath::Max(StepMaxLWpn, LWpn);
	StepMaxRCurl = FMath::Max(StepMaxRCurl, RCurl);
	StepMaxLCurl = FMath::Max(StepMaxLCurl, LCurl);
	StepMaxLBoreCm = FMath::Max(StepMaxLBoreCm, LSupport.BoreCm);
	StepMinLAlongPct = FMath::Min(StepMinLAlongPct, LSupport.AlongPct);
	StepMaxLAlongPct = FMath::Max(StepMaxLAlongPct, LSupport.AlongPct);
	AllMinGap = FMath::Min(AllMinGap, HandGap);
	AllMaxGap = FMath::Max(AllMaxGap, HandGap);
	AllMaxRWpn = FMath::Max(AllMaxRWpn, RWpn);
	AllMaxLWpn = FMath::Max(AllMaxLWpn, LWpn);
	AllMaxRCurl = FMath::Max(AllMaxRCurl, RCurl);
	AllMaxLCurl = FMath::Max(AllMaxLCurl, LCurl);
	AllMaxLBoreCm = FMath::Max(AllMaxLBoreCm, LSupport.BoreCm);
	AllMinLAlongPct = FMath::Min(AllMinLAlongPct, LSupport.AlongPct);
	AllMaxLAlongPct = FMath::Max(AllMaxLAlongPct, LSupport.AlongPct);
	if (Marine.IsValid())
	{
		const FString State = Marine->GetBodyAnimationStateName();
		if (!StepStates.Contains(State))
		{
			StepStates += (StepStates.IsEmpty() ? TEXT("") : TEXT(",")) + State;
		}
		if (!AllStates.Contains(State))
		{
			AllStates += (AllStates.IsEmpty() ? TEXT("") : TEXT(",")) + State;
		}
		const FString Montage = Marine->GetActiveBodyAnimationName();
		if (!StepMontages.Contains(Montage))
		{
			StepMontages += (StepMontages.IsEmpty() ? TEXT("") : TEXT(",")) + Montage;
		}
	}
}

void ASRCoverMotionCheck::RecordEnemySample(const ASREnemyCharacter* Enemy, bool bClipPhase)
{
	if (!Enemy || !bClipPhase)
	{
		return;
	}
	const USkeletalMeshComponent* Mesh = Enemy->GetEnemySkeletalMesh();
	const FBox Bounds = SRCoverWeaponBounds(Enemy->GetEnemyWeapon());
	const FVector HandR = (Mesh && Mesh->GetBoneIndex(FName(TEXT("hand_r"))) != INDEX_NONE)
		? Mesh->GetBoneLocation(FName(TEXT("hand_r")), EBoneSpaces::WorldSpace) : Enemy->GetActorLocation();
	const FVector HandL = (Mesh && Mesh->GetBoneIndex(FName(TEXT("hand_l"))) != INDEX_NONE)
		? Mesh->GetBoneLocation(FName(TEXT("hand_l")), EBoneSpaces::WorldSpace) : HandR;
	const float HandGap = static_cast<float>(FVector::Dist(HandR, HandL));
	ClipMinGap = FMath::Min(ClipMinGap, HandGap);
	ClipMaxGap = FMath::Max(ClipMaxGap, HandGap);
	ClipMaxRWpn = FMath::Max(ClipMaxRWpn, SRCoverHandToWeapon(Mesh, TEXT("hand_r"), Bounds));
	ClipMaxLWpn = FMath::Max(ClipMaxLWpn, SRCoverHandToWeapon(Mesh, TEXT("hand_l"), Bounds));
	ClipMaxRCurl = FMath::Max(ClipMaxRCurl, SRCoverFingerCurl(Mesh, TEXT("r")));
	ClipMaxLCurl = FMath::Max(ClipMaxLCurl, SRCoverFingerCurl(Mesh, TEXT("l")));
}

void ASRCoverMotionCheck::SelectEnemies()
{
	Enemies.Reset();
	if (!GetWorld())
	{
		return;
	}
	for (TActorIterator<ASREnemyCharacter> It(GetWorld()); It; ++It)
	{
		Enemies.Add(*It);
	}
	Enemies.Sort([](const TWeakObjectPtr<ASREnemyCharacter>& A, const TWeakObjectPtr<ASREnemyCharacter>& B)
	{
		return A.IsValid() && B.IsValid()
			&& static_cast<int32>(A->GetEnemyArchetype()) < static_cast<int32>(B->GetEnemyArchetype());
	});
}

void ASRCoverMotionCheck::TickMarineStep(float DeltaSeconds, APlayerController* PC)
{
	static const FMoveStep Steps[] = {
		{ TEXT("Backpedal"), false, -1, false, 1.7f, 4 },
		{ TEXT("WalkFight"), true, 1, false, 1.7f, 4 },
		{ TEXT("CrouchWalk"), false, 1, true, 1.7f, 4 },
		{ TEXT("CrouchWalkAim"), true, 1, false, 1.7f, 4 },
		{ TEXT("StandUp"), false, 0, true, 1.0f, 0 },
	};
	const int32 StepCount = UE_ARRAY_COUNT(Steps);
	if (StepIndex >= StepCount)
	{
		ReleaseAllInput();
		Check(!Marine->bIsCrouched, TEXT("Marine stands up after the crouch walk"),
			FString::Printf(TEXT("crouched=%d state=%s"), Marine->bIsCrouched ? 1 : 0, *Marine->GetBodyAnimationStateName()));
		// The upper hand gap limit is gone on purpose: 21 cm fitted the former 16 cm hold only.
		// A support hand on the fore-end of this 65 cm test rifle sits about 36 cm from the
		// trigger hand. The bore line and fore-end limits now decide where the left hand is.
		Check(AllMinGap >= 11.0f && AllMaxRWpn <= 8.0f && AllMaxLWpn <= 8.0f
			&& AllMaxRCurl <= 0.75f && AllMaxLCurl <= 0.75f
			&& AllMaxLBoreCm <= CoverSupportMaxBoreCm && AllMinLAlongPct >= CoverSupportMinAlongPct
			&& AllMaxLAlongPct <= CoverSupportMaxAlongPct,
			TEXT("Marine two-hand hold stays on the rifle across all motions"),
			FString::Printf(TEXT("states=%s handGap=%.1f..%.1f cm maxRWpn=%.1f cm maxLWpn=%.1f cm maxRCurl=%.2f maxLCurl=%.2f maxLBore=%.1f cm lAlong=%.2f..%.2f L"),
				*AllStates, AllMinGap, AllMaxGap, AllMaxRWpn, AllMaxLWpn, AllMaxRCurl, AllMaxLCurl,
				AllMaxLBoreCm, AllMinLAlongPct, AllMaxLAlongPct));
		Phase = EPhase::EnemySpawn;
		PhaseTime = 0.0f;
		return;
	}
	const FMoveStep& Step = Steps[StepIndex];
	// The crouch steps sit lower, so the follow camera looks at the lower body centre there.
	const bool bLowView = StepIndex >= 2 && StepIndex <= 4;
	const float ViewUp = bLowView ? 66.0f : 30.0f;
	const float CamUp = ViewUp + 22.0f;
	if (!bStepStarted)
	{
		PreStepTime += DeltaSeconds;
		if (PreStepTime < (StepIndex == 0 ? 0.8f : 0.45f))
		{
			if (Marine.IsValid())
			{
				PlaceFollowCamera(Marine.Get(), 330.0f, 110.0f, CamUp, ViewUp, 48.0f);
			}
			return;
		}
		PreStepTime = 0.0f;
		bStepStarted = true;
		bStepReleased = false;
		StepTime = 0.0f;
		ShotCount = 0;
		NextShotTime = 0.32f;
		StepShotOkStart = ShotOk;
		StepMinGap = 1000.0f;
		StepMaxGap = 0.0f;
		StepMaxRWpn = 0.0f;
		StepMaxLWpn = 0.0f;
		StepMaxRCurl = 0.0f;
		StepMaxLCurl = 0.0f;
		StepMaxLBoreCm = 0.0f;
		StepMinLAlongPct = 1000.0f;
		StepMaxLAlongPct = -1000.0f;
		StepStates.Reset();
		StepMontages.Reset();
		if (Step.bAim)
		{
			SetKey(EKeys::RightMouseButton, true);
		}
		if (Step.MoveDir > 0)
		{
			SetKey(EKeys::W, true);
		}
		else if (Step.MoveDir < 0)
		{
			SetKey(EKeys::S, true);
		}
		if (Step.bToggleCrouch)
		{
			SetKey(EKeys::C, true);
			bCKeyDown = true;
			CReleaseTime = TotalTime + 0.06f;
		}
		LogStep(TEXT("step start"), FString::Printf(TEXT("%s keys=%s%s%s"), Step.Name,
			Step.bAim ? TEXT("RMB ") : TEXT(""), Step.MoveDir > 0 ? TEXT("W") : (Step.MoveDir < 0 ? TEXT("S") : TEXT("-")),
			Step.bToggleCrouch ? TEXT(" C") : TEXT("")));
	}
	StepTime += DeltaSeconds;
	if (bCKeyDown && TotalTime >= CReleaseTime)
	{
		SetKey(EKeys::C, false);
		bCKeyDown = false;
	}
	if (Marine.IsValid())
	{
		PlaceFollowCamera(Marine.Get(), 330.0f, 110.0f, CamUp, ViewUp, 48.0f);
	}
	if (!bStepReleased && StepTime >= Step.Hold)
	{
		if (Step.MoveDir > 0)
		{
			SetKey(EKeys::W, false);
		}
		else if (Step.MoveDir < 0)
		{
			SetKey(EKeys::S, false);
		}
		if (Step.bAim)
		{
			SetKey(EKeys::RightMouseButton, false);
		}
		bStepReleased = true;
	}
	if (!bShotRequested && ShotCount < Step.Shots && StepTime >= NextShotTime && !bStepReleased)
	{
		const FString File = FString::Printf(TEXT("CoverMotion_%s_%02d.png"), Step.Name, ShotCount + 1);
		RecordMarineSample();
		RequestShot(File, MarineDetail());
		NextShotTime = StepTime + 0.33f;
		++ShotCount;
	}
	if (bShotRequested)
	{
		TickShotCheck(TEXT("marine step"));
	}
	if (bStepReleased && !bShotRequested)
	{
		const int32 StepFrames = ShotOk - StepShotOkStart;
		const FString Detail = FString::Printf(
			TEXT("frames=%d/%d state=%s montage=%s handGap=%.1f..%.1f cm maxRWpn=%.1f cm maxLWpn=%.1f cm maxRCurl=%.2f maxLCurl=%.2f maxLBore=%.1f cm lAlong=%.2f..%.2f L"),
			StepFrames, Step.Shots, *StepStates, *StepMontages, StepMinGap, StepMaxGap, StepMaxRWpn, StepMaxLWpn, StepMaxRCurl, StepMaxLCurl,
			StepMaxLBoreCm, StepMinLAlongPct, StepMaxLAlongPct);
		LogStep(TEXT("step result"), FString::Printf(TEXT("%s %s"), Step.Name, *Detail));
		if (Step.Shots > 0)
		{
			Check(StepFrames == Step.Shots, FString::Printf(TEXT("%s motion frames saved"), Step.Name), Detail);
			Check(StepMinGap >= 11.0f && StepMaxRWpn <= 8.0f && StepMaxLWpn <= 8.0f
				&& StepMaxRCurl <= 0.75f && StepMaxLCurl <= 0.75f
				&& StepMaxLBoreCm <= CoverSupportMaxBoreCm && StepMinLAlongPct >= CoverSupportMinAlongPct
				&& StepMaxLAlongPct <= CoverSupportMaxAlongPct,
				FString::Printf(TEXT("two-hand hold stays on the rifle in %s"), Step.Name), Detail);
		}
		++StepIndex;
		bStepStarted = false;
		StepTime = 0.0f;
	}
}

void ASRCoverMotionCheck::TickEnemySpawn(float DeltaSeconds, APlayerController* PC)
{
	if (Marine.IsValid())
	{
		PlaceFollowCamera(Marine.Get(), 330.0f, 110.0f, 52.0f, 30.0f, 48.0f);
	}
	if (PhaseTime < 0.3f)
	{
		return;
	}
	if (bTKeyDown && TotalTime >= TReleaseTime)
	{
		SetKey(EKeys::T, false);
		bTKeyDown = false;
		TNextPressTime = TotalTime + 0.07f;
	}
	if (!bTKeyDown && EnemyPressCount < SpawnPresses && TotalTime >= TNextPressTime)
	{
		SetKey(EKeys::T, true);
		bTKeyDown = true;
		TReleaseTime = TotalTime + 0.03f;
		++EnemyPressCount;
		LogStep(TEXT("spawn key"), FString::Printf(TEXT("T press %d/%d"), EnemyPressCount, SpawnPresses));
	}
	if (EnemyPressCount >= SpawnPresses && !bTKeyDown)
	{
		SelectEnemies();
		LastClips.Init(FString(), Enemies.Num());
		MaxSpeeds.Init(0.0f, Enemies.Num());
		ClipsSeen.Reset();
		EnemySubject = 0;
		WatchShotCount = 0;
		EnemyNextShotTime = 0.45f;
		Phase = EPhase::EnemyWatch;
		PhaseTime = 0.0f;
		Check(Enemies.Num() == SpawnPresses, TEXT("T key spawns the enemies in normal play"),
			FString::Printf(TEXT("spawned=%d presses=%d"), Enemies.Num(), SpawnPresses));
		for (const TWeakObjectPtr<ASREnemyCharacter>& EnemyPtr : Enemies)
		{
			if (const ASREnemyCharacter* Enemy = EnemyPtr.Get())
			{
				LogStep(TEXT("enemy start"), EnemyDetail(Enemy));
			}
		}
	}
}

void ASRCoverMotionCheck::TickEnemyWatch(float DeltaSeconds)
{
	for (int32 Index = 0; Index < Enemies.Num(); ++Index)
	{
		ASREnemyCharacter* Enemy = Enemies[Index].Get();
		if (!Enemy)
		{
			continue;
		}
		const FString Clip = Enemy->GetEnemyAnimationName();
		if (LastClips.IsValidIndex(Index) && LastClips[Index] != Clip)
		{
			LastClips[Index] = Clip;
			ClipsSeen.AddUnique(FString::Printf(TEXT("%s:%s"), *Enemy->GetName(), *Clip));
			LogStep(TEXT("enemy clip"), FString::Printf(TEXT("%s clip=%s state=%s speed=%.0f archetype=%d"), *Enemy->GetName(),
				*Clip, *Enemy->GetEnemyAnimationStateName(), static_cast<float>(Enemy->GetVelocity().Size2D()),
				static_cast<int32>(Enemy->GetEnemyArchetype())));
		}
		if (MaxSpeeds.IsValidIndex(Index))
		{
			MaxSpeeds[Index] = FMath::Max(MaxSpeeds[Index], static_cast<float>(Enemy->GetVelocity().Size2D()));
		}
	}
	// Follow the enemy that moves fastest in this frame; keep the last subject when all stand.
	int32 Fastest = INDEX_NONE;
	float FastestSpeed = 25.0f;
	for (int32 Index = 0; Index < Enemies.Num(); ++Index)
	{
		const ASREnemyCharacter* Enemy = Enemies[Index].Get();
		const float Speed = Enemy ? static_cast<float>(Enemy->GetVelocity().Size2D()) : 0.0f;
		if (Speed > FastestSpeed)
		{
			FastestSpeed = Speed;
			Fastest = Index;
		}
	}
	if (Fastest != INDEX_NONE)
	{
		EnemySubject = Fastest;
	}
	ASREnemyCharacter* Subject = Enemies.IsValidIndex(EnemySubject) ? Enemies[EnemySubject].Get() : nullptr;
	if (Subject)
	{
		PlaceFollowCamera(Subject, 380.0f, 80.0f, 60.0f, 30.0f, 46.0f);
	}
	else if (Marine.IsValid())
	{
		PlaceFollowCamera(Marine.Get(), 330.0f, 110.0f, 52.0f, 30.0f, 48.0f);
	}
	if (!bShotRequested && WatchShotCount < 18 && PhaseTime >= EnemyNextShotTime)
	{
		const FString File = FString::Printf(TEXT("CoverMotion_Enemy_%02d.png"), WatchShotCount + 1);
		RequestShot(File, EnemyDetail(Subject));
		EnemyNextShotTime = PhaseTime + 0.36f;
		++WatchShotCount;
	}
	if (bShotRequested)
	{
		TickShotCheck(TEXT("enemy watch"));
	}
	if (PhaseTime >= WatchDuration && !bShotRequested)
	{
		for (int32 Index = 0; Index < Enemies.Num(); ++Index)
		{
			const ASREnemyCharacter* Enemy = Enemies[Index].Get();
			if (!Enemy)
			{
				continue;
			}
			FString Clips;
			const FString Prefix = FString::Printf(TEXT("%s:"), *Enemy->GetName());
			for (const FString& Entry : ClipsSeen)
			{
				if (Entry.StartsWith(Prefix))
				{
					Clips += (Clips.IsEmpty() ? TEXT("") : TEXT(",")) + Entry.RightChop(Prefix.Len());
				}
			}
			LogStep(TEXT("enemy watch end"), FString::Printf(TEXT("%s archetype=%d clipsPlayed=%s maxSpeed=%.0f"), *Enemy->GetName(),
				static_cast<int32>(Enemy->GetEnemyArchetype()), Clips.IsEmpty() ? TEXT("none") : *Clips,
				MaxSpeeds.IsValidIndex(Index) ? MaxSpeeds[Index] : 0.0f));
		}
		bool bWalkFightClip = false;
		bool bReloadCrouchClip = false;
		for (const FString& Entry : ClipsSeen)
		{
			if (Entry.Contains(TEXT("Walk_Forward_While_Shooting_inplace")) || Entry.Contains(TEXT("Walk_Fight_Forward_inplace")))
			{
				bWalkFightClip = true;
			}
			if (Entry.Contains(TEXT("Cautious_Crouch_Walk_Backward_inplace")))
			{
				bReloadCrouchClip = true;
			}
		}
		LogStep(TEXT("enemy watch"), FString::Printf(TEXT("liveAIClipWalkingFight=%d liveAIClipReloadCrouchWalkBackward=%d clipsSeen=%d saved=%d Watch=%.1fs"),
			bWalkFightClip ? 1 : 0, bReloadCrouchClip ? 1 : 0, ClipsSeen.Num(), ShotOk, WatchDuration));
		Check(bReloadCrouchClip, TEXT("enemy AI plays the crouch-walk backward clip during reload"),
			FString::Printf(TEXT("clipsSeen=%d saved=%d Watch=%.1fs"), ClipsSeen.Num(), ShotOk, WatchDuration));
		Phase = EPhase::EnemyClips;
		PhaseTime = 0.0f;
	}
}
void ASRCoverMotionCheck::TickEnemyClips(float DeltaSeconds)
{
	// Clip playback is staged on the spawned enemy in the clear lane at x=-800, facing east.
	static const TCHAR* ClipKeys[] = {
		TEXT("Walk_Backward_with_Gun_inplace"),
		TEXT("Walk_Forward_While_Shooting_inplace"),
		TEXT("Cautious_Crouch_Walk_Forward_inplace"),
		TEXT("Cautious_Crouch_Walk_Backward_inplace")
	};
	static const TCHAR* ClipLabels[] = {
		TEXT("Backpedal"),
		TEXT("WalkingFight"),
		TEXT("CrouchWalkForward"),
		TEXT("CrouchWalkBackward")
	};
	const int32 ClipCount = UE_ARRAY_COUNT(ClipKeys);
	if (!bClipsSetup)
	{
		bClipsSetup = true;
		int32 Pick = INDEX_NONE;
		for (int32 Index = 0; Index < Enemies.Num(); ++Index)
		{
			const ASREnemyCharacter* Enemy = Enemies[Index].Get();
			const USkeletalMeshComponent* Mesh = Enemy ? Enemy->GetEnemySkeletalMesh() : nullptr;
			if (Mesh && Mesh->GetBoneIndex(FName(TEXT("hand_r"))) != INDEX_NONE
				&& Mesh->GetBoneIndex(FName(TEXT("middle_03_r"))) != INDEX_NONE)
			{
				if (Pick == INDEX_NONE)
				{
					Pick = Index;
				}
				if (Enemy->GetEnemyArchetype() == ESREnemyArchetype::AlienTrooper)
				{
					Pick = Index;
					break;
				}
			}
		}
		ClipSubjectIndex = Pick;
		if (Pick == INDEX_NONE)
		{
			Check(false, TEXT("rigged enemy available for the clip playback"), TEXT("no spawned enemy has finger bones"));
			Finish();
			return;
		}
		for (int32 Index = 0; Index < Enemies.Num(); ++Index)
		{
			ASREnemyCharacter* Enemy = Enemies[Index].Get();
			if (!Enemy)
			{
				continue;
			}
			const bool bHide = Index != Pick;
			Enemy->SetActorHiddenInGame(bHide);
			if (ASRWeaponBase* EnemyWeapon = Enemy->GetEnemyWeapon())
			{
				EnemyWeapon->SetActorHiddenInGame(bHide);
			}
			if (UCharacterMovementComponent* Move = Enemy->GetCharacterMovement())
			{
				Move->StopMovementImmediately();
				Move->DisableMovement();
			}
			if (!bHide)
			{
				Enemy->SetActorTickEnabled(false);
			}
		}
		// Stage the clip playback on the clear lane at x=-800, facing east, so the cover
		// blocks the enemy walked to do not sit in front of the clip camera.
		Enemies[Pick]->SetActorLocationAndRotation(FVector(-800.0f, 0.0f, 98.0f), FRotator(0.0f, 0.0f, 0.0f),
			false, nullptr, ETeleportType::TeleportPhysics);
		LogStep(TEXT("clip playback"), FString::Printf(TEXT("subject=%s moved to (-800,0,98) yaw 0 %s"), *Enemies[Pick]->GetName(), *EnemyDetail(Enemies[Pick].Get())));
		ClipIndex = 0;
		ClipTime = 0.0f;
		bClipStarted = false;
		ClipShotCount = 0;
		bShotRequested = false;
		PhaseTime = 0.0f;
		return;
	}
	ASREnemyCharacter* Subject = Enemies.IsValidIndex(ClipSubjectIndex) ? Enemies[ClipSubjectIndex].Get() : nullptr;
	USkeletalMeshComponent* Mesh = Subject ? Subject->GetEnemySkeletalMesh() : nullptr;
	if (!Subject || !Mesh)
	{
		Finish();
		return;
	}
	if (ClipIndex >= ClipCount)
	{
		Check(ShotOk > 0 && ShotBad == 0, TEXT("all cover motion frames saved"), FString::Printf(TEXT("saved=%d failed=%d"), ShotOk, ShotBad));
		Finish();
		return;
	}
	const float RigRadius = FMath::Max(100.0f, static_cast<float>(Mesh->Bounds.SphereRadius));
	const float SideDist = FMath::Max(300.0f, RigRadius * 2.6f);
	ClipTime += DeltaSeconds;
	if (!bClipStarted)
	{
		bClipStarted = true;
		ClipShotCount = 0;
		ClipNextShotTime = 0.30f;
		bShotRequested = false;
		ClipMinGap = 1000.0f;
		ClipMaxGap = 0.0f;
		ClipMaxRWpn = 0.0f;
		ClipMaxLWpn = 0.0f;
		ClipMaxRCurl = 0.0f;
		ClipMaxLCurl = 0.0f;
		const FString Path = FString::Printf(TEXT("/Game/Animations/Enemies/AS_%s.AS_%s"), ClipKeys[ClipIndex], ClipKeys[ClipIndex]);
		ClipSequence = LoadObject<UAnimSequence>(nullptr, *Path);
		if (!ClipSequence)
		{
			Check(false, FString::Printf(TEXT("enemy clip %s loads"), ClipKeys[ClipIndex]), Path);
			++ClipIndex;
			bClipStarted = false;
			ClipTime = 0.0f;
			return;
		}
		Mesh->SetAnimationMode(EAnimationMode::AnimationSingleNode);
		Mesh->PlayAnimation(ClipSequence, true);
		if (UAnimInstance* AnimInstance = Mesh->GetAnimInstance())
		{
			AnimInstance->SetRootMotionMode(ERootMotionMode::IgnoreRootMotion);
		}
		Mesh->SetPlayRate(1.0f);
		LogStep(TEXT("clip start"), FString::Printf(TEXT("%s %s length=%.2f"), ClipLabels[ClipIndex], *Path, ClipSequence->GetPlayLength()));
		PlaceFollowCamera(Subject, SideDist, FMath::Max(90.0f, RigRadius * 0.6f), 60.0f, 30.0f, 44.0f);
		return;
	}
	PlaceFollowCamera(Subject, SideDist, FMath::Max(90.0f, RigRadius * 0.6f), 60.0f, 30.0f, 44.0f);
	if (!bShotRequested && ClipShotCount < 3 && ClipTime >= ClipNextShotTime && ClipTime < 1.2f)
	{
		RecordEnemySample(Subject, true);
		const FString File = FString::Printf(TEXT("CoverMotion_EnemyClip_%s_%02d.png"), ClipLabels[ClipIndex], ClipShotCount + 1);
		const FString Detail = FString::Printf(TEXT("%s clipPos=%.2f %s"), ClipLabels[ClipIndex], Mesh->GetPosition(), *EnemyDetail(Subject));
		RequestShot(File, Detail);
		ClipNextShotTime = ClipTime + 0.28f;
		++ClipShotCount;
	}
	if (bShotRequested)
	{
		TickShotCheck(TEXT("enemy clip"));
	}
	if (ClipTime >= 1.15f && !bShotRequested)
	{
		const FString Detail = FString::Printf(TEXT("%s enemy=%s handGap=%.1f..%.1f cm maxRWpn=%.1f cm maxLWpn=%.1f cm maxRCurl=%.2f maxLCurl=%.2f"),
			ClipLabels[ClipIndex], *Subject->GetName(), ClipMinGap, ClipMaxGap, ClipMaxRWpn, ClipMaxLWpn, ClipMaxRCurl, ClipMaxLCurl);
		LogStep(TEXT("clip result"), Detail);
		Check(ClipMinGap >= 11.0f && ClipMaxGap <= 21.0f && ClipMaxRWpn <= 8.0f && ClipMaxLWpn <= 8.0f
			&& ClipMaxRCurl <= 0.75f && ClipMaxLCurl <= 0.75f,
			FString::Printf(TEXT("two-hand hold stays on the weapon in enemy clip %s"), ClipLabels[ClipIndex]), Detail);
		++ClipIndex;
		bClipStarted = false;
		ClipTime = 0.0f;
	}
}

void ASRCoverMotionCheck::Finish()
{
	bFinished = true;
	ReleaseAllInput();
	const FString Summary = FString::Printf(TEXT("RESULT: %s (%d checks, %d failed)"), Failures == 0 ? TEXT("PASS") : TEXT("FAIL"), Checks, Failures);
	Results.Add(Summary);
	UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[CoverMotion] %s"), *Summary);
	const FString ReportPath = FPaths::ProjectSavedDir() / TEXT("CoverMotionReport.txt");
	FFileHelper::SaveStringToFile(FString::Join(Results, TEXT("\n")) + TEXT("\n"), *ReportPath);
	UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[CoverMotion] report written to %s"), *ReportPath);
	if (APlayerController* PC = GetPC())
	{
		UKismetSystemLibrary::QuitGame(this, PC, EQuitPreference::Quit, false);
	}
}

void ASRCoverMotionCheck::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	if (bFinished)
	{
		return;
	}
	TotalTime += DeltaSeconds;
	PhaseTime += DeltaSeconds;
	if (TotalTime > 150.0f)
	{
		Check(false, TEXT("cover motion check timeout"), FString::Printf(TEXT("the sequence did not finish in 150 s (phase %d)"), static_cast<int32>(Phase)));
		Finish();
		return;
	}
	if (!Marine.IsValid())
	{
		Marine = Cast<ASRMarineCharacter>(UGameplayStatics::GetPlayerCharacter(this, 0));
	}
	APlayerController* PC = GetPC();
	ASRWeaponBase* Weapon = Marine.IsValid() ? Marine->GetEquippedWeapon() : nullptr;
	if (!Marine.IsValid() || !PC || !Weapon)
	{
		if (Phase == EPhase::WaitForWorld && TotalTime > 20.0f)
		{
			Check(false, TEXT("Marine, weapon and controller ready"),
				FString::Printf(TEXT("marine=%d controller=%d weapon=%d"), Marine.IsValid() ? 1 : 0, PC ? 1 : 0, Weapon ? 1 : 0));
			Finish();
		}
		return;
	}
	switch (Phase)
	{
	case EPhase::WaitForWorld:
	case EPhase::MarineStep:
	{
		if (Phase == EPhase::WaitForWorld && !bWorldLogged)
		{
			bWorldLogged = true;
			Phase = EPhase::MarineStep;
			const FVector Location = Marine->GetActorLocation();
			Check(!Marine->IsA<ASRTestMarineCharacter>(), TEXT("Marine runs in normal play on the cover test map"),
				FString::Printf(TEXT("pawn=%s weapon=%s pos=(%.0f,%.0f,%.0f)"), *Marine->GetName(), *Weapon->GetName(), Location.X, Location.Y, Location.Z));
			PC->SetControlRotation(FRotator(0.0f, 90.0f, 0.0f));
			LogStep(TEXT("start"), TEXT("face north (yaw 90) along the open lane at x=-800; keys: S backpedal, RMB+W walking fight, C+W crouch walk, T spawn enemies"));
		}
		TickMarineStep(DeltaSeconds, PC);
		break;
	}
	case EPhase::EnemySpawn:
		TickEnemySpawn(DeltaSeconds, PC);
		break;
	case EPhase::EnemyWatch:
		TickEnemyWatch(DeltaSeconds);
		break;
	case EPhase::EnemyClips:
		TickEnemyClips(DeltaSeconds);
		break;
	default:
		break;
	}
}
