#include "Tests/SRCoverMotionCheck.h"

#include "Tests/SRTestInput.h"
#include "Tests/SRTestMarineCharacter.h"

#include "AI/SREnemyCharacter.h"
#include "AetherwakeEmpires.h"
#include "Animation/AnimMontage.h"
#include "Animation/AnimSequence.h"
#include "Camera/CameraActor.h"
#include "Camera/CameraComponent.h"
#include "Components/CapsuleComponent.h"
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
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Player/SRMarineCharacter.h"
#include "SRTypes.h"
#include "Weapons/SRWeaponAnimComponent.h"
#include "Weapons/SRWeaponBase.h"
#include "Weapons/SRWeaponCatalog.h"
#include "Weapons/SRWeaponInventoryComponent.h"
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
	SRTestHarness::SetKey(GetPC(), DownKeys, Key, bDown);
}

void ASRCoverMotionCheck::ReleaseAllInput()
{
	SRTestHarness::ReleaseKeys(GetPC(), DownKeys);
}

void ASRCoverMotionCheck::TickShotCheck(const TCHAR* StepLabel)
{
	bool bFile = false;
	if (!SRTestHarness::PollShot(Shot, TotalTime, bFile))
	{
		return;
	}
	if (bFile) { ++ShotOk; } else { ++ShotBad; }
	Check(bFile, FString::Printf(TEXT("frame saved %s %s"), StepLabel, *Shot.File), Shot.Detail);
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
	SRTestHarness::ApplyExposure(Cam, Exposure);
	SRTestHarness::UpdateCaptureLight(this, CaptureLight, CamPos, Focus, 25.0f);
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
	const FBox Bounds = SRTestHarness::WeaponBounds(Weapon);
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
	const FBox Bounds = SRTestHarness::WeaponBounds(EnemyWeapon);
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
	const FBox Bounds = SRTestHarness::WeaponBounds(Weapon);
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
	StepMinLWpn = FMath::Min(StepMinLWpn, LWpn);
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
		const bool bPistolMotion = Marine->GetBodyAnimationFamilyName().Equals(TEXT("Pistol"), ESearchCase::IgnoreCase);
		if (bPistolMotion && State == TEXT("Run"))
		{
			++PistolRunFrames;
			PistolRunMinLWpn = FMath::Min(PistolRunMinLWpn, LWpn);
			PistolRunMaxRWpn = FMath::Max(PistolRunMaxRWpn, RWpn);
			PistolRunMaxRCurl = FMath::Max(PistolRunMaxRCurl, RCurl);
			PistolRunMaxLCurl = FMath::Max(PistolRunMaxLCurl, LCurl);
		}
		else if (bPistolMotion)
		{
			++PistolWrapFrames;
			PistolWrapMinGap = FMath::Min(PistolWrapMinGap, HandGap);
			PistolWrapMaxGap = FMath::Max(PistolWrapMaxGap, HandGap);
			PistolWrapMaxRWpn = FMath::Max(PistolWrapMaxRWpn, RWpn);
			PistolWrapMaxLWpn = FMath::Max(PistolWrapMaxLWpn, LWpn);
			PistolWrapMaxRCurl = FMath::Max(PistolWrapMaxRCurl, RCurl);
			PistolWrapMaxLCurl = FMath::Max(PistolWrapMaxLCurl, LCurl);
		}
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

void ASRCoverMotionCheck::SampleFootSlide()
{
	const USkeletalMeshComponent* Mesh = Marine.IsValid() ? Marine->GetMesh() : nullptr;
	const UCapsuleComponent* Capsule = Marine.IsValid() ? Marine->GetCapsuleComponent() : nullptr;
	if (!Mesh || !Capsule)
	{
		return;
	}
	FFootSlideFrame Frame;
	Frame.Time = TotalTime;
	Frame.Body = Marine->GetActorLocation();
	Frame.Speed = static_cast<float>(Marine->GetVelocity().Size2D());
	Frame.Rate = Marine->GetBodyAnimationPlayRate();
	Frame.Length = Marine->GetBodyAnimationLength();
	Frame.Position = Marine->GetBodyAnimationPosition();
	Frame.bCrouched = Marine->bIsCrouched;
	Frame.bAiming = Marine->IsAiming();
	Frame.State = Marine->GetBodyAnimationStateName();
	Frame.Montage = Marine->GetActiveBodyAnimationName();
	const FName FootL(TEXT("foot_l"));
	const FName FootR(TEXT("foot_r"));
	Frame.bFootLOk = Mesh->GetBoneIndex(FootL) != INDEX_NONE;
	Frame.bFootROk = Mesh->GetBoneIndex(FootR) != INDEX_NONE;
	if (Frame.bFootLOk)
	{
		Frame.FootL = Mesh->GetBoneLocation(FootL, EBoneSpaces::WorldSpace);
	}
	if (Frame.bFootROk)
	{
		Frame.FootR = Mesh->GetBoneLocation(FootR, EBoneSpaces::WorldSpace);
	}
	SlideFrames.Add(MoveTemp(Frame));
}

void ASRCoverMotionCheck::EvaluateFootSlide(const FMoveStep& Step)
{
	// Foot slide from the live frames. The steady window starts 0.45 s into the step so the
	// start ramp is out. Every recorded frame pair gives the move of each foot bone against
	// the body along the move direction (Rel) and against the clip position (Pos). When the
	// foot moves back against the body it is in the stance (planted) part of the stride:
	// its backward travel against the body, the clip position it spans, its world travel and
	// the wall time are summed. The clip stride speed is the total backward travel over the
	// clip time it spans at the current play rate. The foot slide is the total world travel
	// of the foot over the wall time of the same stance pairs: a planted foot must stay
	// still on the ground. Frame hitches show as large pairs and do not upset the sums.
	const float SteadyStart = StepStartTime + 0.45f;
	const FVector MoveDir = Marine.IsValid()
		? Marine->GetActorForwardVector() * (Step.MoveDir < 0 ? -1.0f : 1.0f) : FVector::ForwardVector;
	float GroundSum = 0.0f;
	int32 GroundCount = 0;
	float StanceTravel = 0.0f;
	float StanceClipAdvance = 0.0f;
	float StanceWorld = 0.0f;
	float StanceWallTime = 0.0f;
	int32 StancePairs = 0;
	float ClipAdvance = 0.0f;
	float ClipAdvanceTime = 0.0f;
	int32 CrouchWalkFrames = 0;
	int32 AimedWalkFrames = 0;
	int32 BackpedalFrames = 0;
	int32 RunFrames = 0;
	FString LastState;
	FString LastMontage;
	float LastRate = 0.0f;
	float LastLength = 0.0f;
	for (const FFootSlideFrame& Frame : SlideFrames)
	{
		if (Frame.Time < SteadyStart)
		{
			continue;
		}
		GroundSum += Frame.Speed;
		++GroundCount;
		LastState = Frame.State;
		LastMontage = Frame.Montage;
		LastRate = Frame.Rate;
		LastLength = Frame.Length;
		if (Frame.State == TEXT("Walk") && Frame.bCrouched)
		{
			++CrouchWalkFrames;
		}
		if (Frame.State == TEXT("Walk") && !Frame.bCrouched && Frame.bAiming)
		{
			++AimedWalkFrames;
		}
		if (Frame.State == TEXT("Backpedal"))
		{
			++BackpedalFrames;
		}
		if (Frame.State == TEXT("Run"))
		{
			++RunFrames;
		}
	}
	const bool bCrouchWalk = GroundCount > 0 && CrouchWalkFrames * 10 >= GroundCount * 9;
	const bool bAimedWalk = GroundCount > 0 && AimedWalkFrames * 10 >= GroundCount * 9;
	const bool bBackpedal = GroundCount > 0 && BackpedalFrames * 10 >= GroundCount * 9;
	const bool bRun = GroundCount > 0 && RunFrames * 10 >= GroundCount * 9;
	for (int32 Index = 1; Index < SlideFrames.Num(); ++Index)
	{
		const FFootSlideFrame& Prev = SlideFrames[Index - 1];
		const FFootSlideFrame& Curr = SlideFrames[Index];
		if (Prev.Time < SteadyStart || Curr.Length <= 0.05f || Curr.Montage != Prev.Montage)
		{
			continue;
		}
		const float Dt = Curr.Time - Prev.Time;
		if (Dt <= KINDA_SMALL_NUMBER || Dt > 0.40f)
		{
			continue;
		}
		float Advance = Curr.Position - Prev.Position;
		if (Advance < -0.5f * Curr.Length)
		{
			Advance += Curr.Length;
		}
		else if (Advance > 0.5f * Curr.Length)
		{
			Advance -= Curr.Length;
		}
		if (Advance <= 0.001f)
		{
			continue;
		}
		ClipAdvance += Advance;
		ClipAdvanceTime += Dt;
		for (int32 Side = 0; Side < 2; ++Side)
		{
			const bool bPrevOk = Side == 0 ? Prev.bFootLOk : Prev.bFootROk;
			const bool bCurrOk = Side == 0 ? Curr.bFootLOk : Curr.bFootROk;
			if (!bPrevOk || !bCurrOk)
			{
				continue;
			}
			const FVector FootPrev = Side == 0 ? Prev.FootL : Prev.FootR;
			const FVector FootCurr = Side == 0 ? Curr.FootL : Curr.FootR;
			const float RelPrev = static_cast<float>(FVector::DotProduct(FootPrev - Prev.Body, MoveDir));
			const float RelCurr = static_cast<float>(FVector::DotProduct(FootCurr - Curr.Body, MoveDir));
			const float BackTravel = RelPrev - RelCurr;
			if (BackTravel <= 0.02f)
			{
				// Swing: the foot moves forward against the body.
				continue;
			}
			const FVector Delta = FootCurr - FootPrev;
			StanceTravel += BackTravel;
			StanceClipAdvance += Advance;
			StanceWorld += static_cast<float>(FVector(Delta.X, Delta.Y, 0.0f).Size());
			StanceWallTime += Dt;
			++StancePairs;
		}
	}
	const float EffectiveRate = ClipAdvanceTime > 0.0f ? ClipAdvance / ClipAdvanceTime : 0.0f;
	const float GroundSpeed = GroundCount > 0 ? GroundSum / GroundCount : 0.0f;
	// Clip time of the counted stance advance: Advance is in clip seconds, so the clip time
	// the stance spans is Advance / rate wall seconds.
	const float StanceClipTime = EffectiveRate > 0.05f ? StanceClipAdvance / EffectiveRate : 0.0f;
	const float StrideSpeed = StanceClipTime > 0.0f ? StanceTravel / StanceClipTime : 0.0f;
	const float SlideMean = StanceWallTime > 0.0f ? StanceWorld / StanceWallTime : -1.0f;
	// Foot slide: the stance stride speed against the ground speed. A planted foot stays on the
	// ground over the stance when the clip stride speed matches the ground speed; the net slide
	// is ground speed minus clip stride speed. 25 cm/s (10 percent of the 250 cm/s crouch walk)
	// leaves room for the run-to-run noise of the live measure. The world speed of the planted
	// foot (SlideMean) is logged too; a matched stride still shows 30 to 60 cm/s there because
	// the clip foot speeds up and slows down inside one stance.
	const float NetSlide = StrideSpeed > 0.0f ? FMath::Abs(GroundSpeed - StrideSpeed) : 1000.0f;
	const float NetSlideLimit = 25.0f;
	const FString Detail = FString::Printf(
		TEXT("ground=%.0f cm/s clipStride=%.0f cm/s netSlide=%.0f cm/s (limit %.0f) plantedFootWorldSpeed=%.0f cm/s (stance travel=%.0f cm over %.2f s, %d pairs, %d frames) state=%s montage=%s rate=%.2f clipRate=%.2f len=%.2f"),
		GroundSpeed, StrideSpeed, NetSlide, NetSlideLimit, SlideMean, StanceTravel, StanceClipTime, StancePairs, GroundCount,
		*LastState, *LastMontage, LastRate, EffectiveRate, LastLength);
	LogStep(TEXT("foot slide"), FString::Printf(TEXT("%s %s"), Step.Name, *Detail));
	// The Walk rate scaling uses WalkClipStride, measured on AM_Walk_Rifle at the 0.9 rate.
	// Shotgun, Sniper and Pistol play their own CoverShooter walk clips with tuned strides, so
	// the walk-clip limit check runs on every family. The Rifle Backpedal clip is still only
	// logged; the cover-family Backpedal clips are checked against the same limit.
	const bool bRifleFamily = MotionWeaponFamily.IsEmpty() || MotionWeaponFamily.Equals(TEXT("Rifle"), ESearchCase::IgnoreCase);
	if (bCrouchWalk || bAimedWalk)
	{
		const FString SlideStep = bCrouchWalk
			? FString::Printf(TEXT("crouch-walk planted foot does not slide in %s"), Step.Name)
			: FString::Printf(TEXT("aimed walk planted foot does not slide in %s"), Step.Name);
		Check(GroundSpeed >= 30.0f && StancePairs >= 20 && StrideSpeed > 0.0f && NetSlide <= NetSlideLimit, SlideStep, Detail);
	}
	if (bBackpedal && !bRifleFamily)
	{
		Check(GroundSpeed >= 30.0f && StancePairs >= 20 && StrideSpeed > 0.0f && NetSlide <= NetSlideLimit,
			FString::Printf(TEXT("backpedal planted foot does not slide in %s"), Step.Name), Detail);
	}
	if (bRun && !bRifleFamily)
	{
		Check(GroundSpeed >= 30.0f && StancePairs >= 20 && StrideSpeed > 0.0f && NetSlide <= NetSlideLimit,
			FString::Printf(TEXT("upright run planted foot does not slide in %s"), Step.Name), Detail);
	}
	if (Step.bAim && Step.MoveDir > 0 && !bCrouchWalk)
	{
		// Aimed forward movement uses the two-hand walk clip, not the upright run clip. Over the
		// 240 cm/s run threshold (Rifle 280 cm/s) that needs the aimed walk rule in
		// UpdateBodyAnimation; below it (families with a lower aim speed scale) Walk is the
		// normal state.
		Check(bAimedWalk && RunFrames == 0,
			FString::Printf(TEXT("aimed forward walk plays the two-hand walk clip in %s"), Step.Name),
			FString::Printf(TEXT("ground=%.0f cm/s (run threshold 240) state=%s montage=%s rate=%.2f clipRate=%.2f walkFrames=%d runFrames=%d frames=%d"),
				GroundSpeed, *LastState, *LastMontage, LastRate, EffectiveRate, AimedWalkFrames, RunFrames, GroundCount));
	}
}


void ASRCoverMotionCheck::RecordEnemySample(const ASREnemyCharacter* Enemy, bool bClipPhase)
{
	if (!Enemy || !bClipPhase)
	{
		return;
	}
	const USkeletalMeshComponent* Mesh = Enemy->GetEnemySkeletalMesh();
	const FBox Bounds = SRTestHarness::WeaponBounds(Enemy->GetEnemyWeapon());
	const FVector HandR = (Mesh && Mesh->GetBoneIndex(FName(TEXT("hand_r"))) != INDEX_NONE)
		? Mesh->GetBoneLocation(FName(TEXT("hand_r")), EBoneSpaces::WorldSpace) : Enemy->GetActorLocation();
	const FVector HandL = (Mesh && Mesh->GetBoneIndex(FName(TEXT("hand_l"))) != INDEX_NONE)
		? Mesh->GetBoneLocation(FName(TEXT("hand_l")), EBoneSpaces::WorldSpace) : HandR;
	const float HandGap = static_cast<float>(FVector::Dist(HandR, HandL));
	const FSRCoverSupportHand LSupport = SRCoverSupportHandMeasure(Enemy->GetEnemyWeapon(), Mesh, TEXT("hand_l"));
	ClipMinGap = FMath::Min(ClipMinGap, HandGap);
	ClipMaxGap = FMath::Max(ClipMaxGap, HandGap);
	ClipMaxRWpn = FMath::Max(ClipMaxRWpn, SRCoverHandToWeapon(Mesh, TEXT("hand_r"), Bounds));
	ClipMaxLWpn = FMath::Max(ClipMaxLWpn, SRCoverHandToWeapon(Mesh, TEXT("hand_l"), Bounds));
	ClipMaxRCurl = FMath::Max(ClipMaxRCurl, SRCoverFingerCurl(Mesh, TEXT("r")));
	ClipMaxLCurl = FMath::Max(ClipMaxLCurl, SRCoverFingerCurl(Mesh, TEXT("l")));
	ClipMaxLBoreCm = FMath::Max(ClipMaxLBoreCm, LSupport.BoreCm);
	ClipMinLAlongPct = FMath::Min(ClipMinLAlongPct, LSupport.AlongPct);
	ClipMaxLAlongPct = FMath::Max(ClipMaxLAlongPct, LSupport.AlongPct);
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
	// The AimRun step holds the right mouse button and W. Aiming scales the 430 cm/s walk
	// speed by AimSpeedScale 0.65 to 280 cm/s, above the 240 cm/s run threshold. Aimed
	// forward movement is a walking fight step: it plays the two-hand walk clip (AM_Walk_Rifle,
	// state Walk) with the rate scaled to the 280 cm/s ground speed, not the upright run clip.
	// The crouched walk with aim (CrouchWalkAim) is the walking fight at crouch speed with aim
	// (162 cm/s), also the two-hand walk clip.
	static const FMoveStep Steps[] = {
		{ TEXT("Backpedal"), false, -1, false, 1.7f, 4 },
		{ TEXT("AimRun"), true, 1, false, 1.7f, 4 },
		{ TEXT("CrouchWalk"), false, 1, true, 1.7f, 4 },
		{ TEXT("CrouchWalkAim"), true, 1, false, 1.7f, 4 },
		{ TEXT("StandUp"), false, 0, true, 1.0f, 0 },
		// Upright forward run (W only, not aimed, standing): State Run, AM_Run_<Family>.
		{ TEXT("RunFwd"), false, 1, false, 1.7f, 4 },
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
		// The pistol wraps both hands together at the grip on the walk and backpedal steps
		// (Pistol_Walk, Pistol_Backpedal, Pistol_CoverCrouching), while the upright run keeps
		// the one-handed carry with the left hand off the pistol (Pistol_Run), as the hold
		// capture expects. The fore-end and bore-line limits do not apply to the pistol.
		const bool bPistolFamily = Marine->GetBodyAnimationFamilyName().Equals(TEXT("Pistol"), ESearchCase::IgnoreCase);
		const bool bPistolWrapOk = PistolWrapFrames > 0 && PistolWrapMinGap >= 1.0f && PistolWrapMaxGap <= 14.0f
			&& PistolWrapMaxRWpn <= 8.0f && PistolWrapMaxLWpn <= 8.0f
			&& PistolWrapMaxRCurl <= 0.75f && PistolWrapMaxLCurl <= 0.75f;
		const bool bPistolRunOk = PistolRunFrames > 0 && PistolRunMinLWpn >= 8.0f
			&& PistolRunMaxRWpn <= 8.0f && PistolRunMaxRCurl <= 0.75f && PistolRunMaxLCurl <= 0.75f;
		const bool bAllHoldOk = bPistolFamily
			? (bPistolWrapOk && bPistolRunOk)
			: (AllMinGap >= 11.0f && AllMaxRWpn <= 8.0f && AllMaxLWpn <= 8.0f
				&& AllMaxRCurl <= 0.75f && AllMaxLCurl <= 0.75f
				&& AllMaxLBoreCm <= CoverSupportMaxBoreCm && AllMinLAlongPct >= CoverSupportMinAlongPct
				&& AllMaxLAlongPct <= CoverSupportMaxAlongPct);
		Check(bAllHoldOk,
			bPistolFamily
				? FString(TEXT("Pistol walk keeps both hands on the pistol and the run keeps the left hand off the weapon"))
				: FString(TEXT("Marine two-hand hold stays on the weapon across all motions")),
			bPistolFamily
				? FString::Printf(TEXT("family=%s states=%s wrapFrames=%d wrapGap=%.1f..%.1f cm wrapMaxRWpn=%.1f wrapMaxLWpn=%.1f wrapCurl=%.2f/%.2f runFrames=%d runMinLWpn=%.1f cm runMaxRWpn=%.1f runCurl=%.2f/%.2f"),
					*Marine->GetBodyAnimationFamilyName(), *AllStates, PistolWrapFrames, PistolWrapMinGap, PistolWrapMaxGap,
					PistolWrapMaxRWpn, PistolWrapMaxLWpn, PistolWrapMaxRCurl, PistolWrapMaxLCurl,
					PistolRunFrames, PistolRunMinLWpn, PistolRunMaxRWpn, PistolRunMaxRCurl, PistolRunMaxLCurl)
				: FString::Printf(TEXT("family=%s states=%s handGap=%.1f..%.1f cm maxRWpn=%.1f cm maxLWpn=%.1f cm maxRCurl=%.2f maxLCurl=%.2f maxLBore=%.1f cm lAlong=%.2f..%.2f L"),
					*Marine->GetBodyAnimationFamilyName(), *AllStates, AllMinGap, AllMaxGap, AllMaxRWpn, AllMaxLWpn, AllMaxRCurl, AllMaxLCurl,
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
		StepMinLWpn = 1000.0f;
		StepMaxRCurl = 0.0f;
		StepMaxLCurl = 0.0f;
		StepMaxLBoreCm = 0.0f;
		StepMinLAlongPct = 1000.0f;
		StepMaxLAlongPct = -1000.0f;
		StepStates.Reset();
		StepMontages.Reset();
		StepStartTime = TotalTime;
		SlideFrames.Reset();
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
	if (bStepStarted && !bStepReleased && Step.MoveDir != 0)
	{
		// Live foot frames of the moving window for the foot slide measure.
		SampleFootSlide();
	}
	if (!Shot.bRequested && ShotCount < Step.Shots && StepTime >= NextShotTime && !bStepReleased)
	{
		const FString File = FString::Printf(TEXT("CoverMotion_%s_%02d.png"), Step.Name, ShotCount + 1);
		RecordMarineSample();
		SRTestHarness::RequestShot(Shot, TotalTime, File, MarineDetail());
		NextShotTime = StepTime + 0.33f;
		++ShotCount;
	}
	if (Shot.bRequested)
	{
		TickShotCheck(TEXT("marine step"));
	}
	if (bStepReleased && !Shot.bRequested)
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
			// Long guns: left hand on the fore-end, bore line and fore-end limits. Pistol: the
			// two-hand wrap at the grip on walk/backpedal steps, and the one-handed carry with
			// the left hand off the pistol on the upright run (as the hold capture expects).
			const bool bPistolFamily = Marine->GetBodyAnimationFamilyName().Equals(TEXT("Pistol"), ESearchCase::IgnoreCase);
			const bool bPistolRun = bPistolFamily && StepStates.Contains(TEXT("Run"));
			const bool bStepHoldOk = bPistolRun
				? (StepMinLWpn >= 8.0f && StepMaxRWpn <= 8.0f
					&& StepMaxRCurl <= 0.75f && StepMaxLCurl <= 0.75f)
				: bPistolFamily
				? (StepMinGap >= 1.0f && StepMaxGap <= 14.0f && StepMaxRWpn <= 8.0f && StepMaxLWpn <= 8.0f
					&& StepMaxRCurl <= 0.75f && StepMaxLCurl <= 0.75f)
				: (StepMinGap >= 11.0f && StepMaxRWpn <= 8.0f && StepMaxLWpn <= 8.0f
					&& StepMaxRCurl <= 0.75f && StepMaxLCurl <= 0.75f
					&& StepMaxLBoreCm <= CoverSupportMaxBoreCm && StepMinLAlongPct >= CoverSupportMinAlongPct
					&& StepMaxLAlongPct <= CoverSupportMaxAlongPct);
			Check(bStepHoldOk,
				bPistolRun
					? FString::Printf(TEXT("Pistol run keeps the left hand off the weapon in %s"), Step.Name)
					: FString::Printf(TEXT("two-hand hold stays on the weapon in %s"), Step.Name),
				Detail);
		}
		if (Step.MoveDir != 0)
		{
			EvaluateFootSlide(Step);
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
		bReloadDriveTried = false;
		bReloadDriven = false;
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
	// The AI decides by itself when to reload, so the reload clip can be missed inside the
	// watch. One second in, empty the watched enemy magazine and call the public
	// StartReload() once. The reload state and the clip choice stay the real enemy code.
	if (!bReloadDriveTried && PhaseTime >= ReloadDriveTime)
	{
		bReloadDriveTried = true;
		int32 LoaderIndex = INDEX_NONE;
		for (int32 Index = 0; Index < Enemies.Num(); ++Index)
		{
			const ASREnemyCharacter* Candidate = Enemies[Index].Get();
			if (!Candidate || !Candidate->IsAlive() || Candidate->IsReloading())
			{
				continue;
			}
			if (LoaderIndex == INDEX_NONE)
			{
				LoaderIndex = Index;
			}
			if (Index == EnemySubject)
			{
				LoaderIndex = Index;
				break;
			}
		}
		if (LoaderIndex != INDEX_NONE)
		{
			ASREnemyCharacter* Loader = Enemies[LoaderIndex].Get();
			Loader->CurrentAmmo = 0;
			Loader->StartReload();
			bReloadDriven = Loader->IsReloading();
			LogStep(TEXT("reload drive"), FString::Printf(TEXT("%s ammo=0/%d reloading=%d reloadTime=%.1fs"),
				*Loader->GetName(), Loader->GetMagazineSize(), bReloadDriven ? 1 : 0, static_cast<float>(Loader->ReloadTime)));
		}
	}
	if (!Shot.bRequested && WatchShotCount < 18 && PhaseTime >= EnemyNextShotTime)
	{
		const FString File = FString::Printf(TEXT("CoverMotion_Enemy_%02d.png"), WatchShotCount + 1);
		SRTestHarness::RequestShot(Shot, TotalTime, File, EnemyDetail(Subject));
		EnemyNextShotTime = PhaseTime + 0.36f;
		++WatchShotCount;
	}
	if (Shot.bRequested)
	{
		TickShotCheck(TEXT("enemy watch"));
	}
	if (PhaseTime >= WatchDuration && !Shot.bRequested)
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
		LogStep(TEXT("enemy watch"), FString::Printf(TEXT("liveAIClipWalkingFight=%d liveAIClipReloadCrouchWalkBackward=%d reloadDriven=%d clipsSeen=%d saved=%d Watch=%.1fs"),
			bWalkFightClip ? 1 : 0, bReloadCrouchClip ? 1 : 0, bReloadDriven ? 1 : 0, ClipsSeen.Num(), ShotOk, WatchDuration));
		Check(bReloadCrouchClip, TEXT("enemy plays the crouch-walk backward clip during reload"),
			FString::Printf(TEXT("clipsSeen=%d saved=%d Watch=%.1fs reloadDriven=%d"), ClipsSeen.Num(), ShotOk, WatchDuration, bReloadDriven ? 1 : 0));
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
	Shot.bRequested = false;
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
	Shot.bRequested = false;
		ClipMinGap = 1000.0f;
		ClipMaxGap = 0.0f;
		ClipMaxRWpn = 0.0f;
		ClipMaxLWpn = 0.0f;
		ClipMaxRCurl = 0.0f;
		ClipMaxLCurl = 0.0f;
		ClipMaxLBoreCm = 0.0f;
		ClipMinLAlongPct = 1000.0f;
		ClipMaxLAlongPct = -1000.0f;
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
	if (!Shot.bRequested && ClipShotCount < 3 && ClipTime >= ClipNextShotTime && ClipTime < 1.2f)
	{
		RecordEnemySample(Subject, true);
		const FString File = FString::Printf(TEXT("CoverMotion_EnemyClip_%s_%02d.png"), ClipLabels[ClipIndex], ClipShotCount + 1);
		const FString Detail = FString::Printf(TEXT("%s clipPos=%.2f %s"), ClipLabels[ClipIndex], Mesh->GetPosition(), *EnemyDetail(Subject));
		SRTestHarness::RequestShot(Shot, TotalTime, File, Detail);
		ClipNextShotTime = ClipTime + 0.28f;
		++ClipShotCount;
	}
	if (Shot.bRequested)
	{
		TickShotCheck(TEXT("enemy clip"));
	}
	if (ClipTime >= 1.15f && !Shot.bRequested)
	{
		const FString Detail = FString::Printf(TEXT("%s enemy=%s handGap=%.1f..%.1f cm maxRWpn=%.1f cm maxLWpn=%.1f cm maxRCurl=%.2f maxLCurl=%.2f maxLBore=%.1f cm lAlong=%.2f..%.2f L"),
			ClipLabels[ClipIndex], *Subject->GetName(), ClipMinGap, ClipMaxGap, ClipMaxRWpn, ClipMaxLWpn, ClipMaxRCurl, ClipMaxLCurl,
			ClipMaxLBoreCm, ClipMinLAlongPct, ClipMaxLAlongPct);
		LogStep(TEXT("clip result"), Detail);
		// Same long-gun hold rule as the Marine steps: the old weapon box test alone (hands
		// apart and inside the weapon box) also accepted a left hand off the rifle line. The
		// upper hand gap cap is gone as on the Marine steps: the bore line and the fore-end
		// span decide where the left hand is.
		const bool bClipHoldOk = ClipMinGap >= 11.0f && ClipMaxRWpn <= 8.0f && ClipMaxLWpn <= 8.0f
			&& ClipMaxRCurl <= 0.75f && ClipMaxLCurl <= 0.75f
			&& ClipMaxLBoreCm <= CoverSupportMaxBoreCm && ClipMinLAlongPct >= CoverSupportMinAlongPct
			&& ClipMaxLAlongPct <= CoverSupportMaxAlongPct;
		Check(bClipHoldOk,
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
	if (CaptureCamera)
	{
		SRTestHarness::RestoreExposure(CaptureCamera->GetCameraComponent(), Exposure);
	}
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
			// Optional weapon family for the motion steps: -SRMotionWeapon=<Rifle|Shotgun|Sniper|Pistol>.
			// The map starts with the rifle. Any other family is added to the inventory and
			// equipped here, so the Backpedal, Walk and aim steps run on that family's clips
			// (AM_<State>_<Family>) and holds.
			FString WantedFamily;
			if (FParse::Value(FCommandLine::Get(), TEXT("SRMotionWeapon="), WantedFamily))
			{
				WantedFamily.TrimStartAndEndInline();
			}
			if (!WantedFamily.IsEmpty())
			{
				FName WantedWeaponId = NAME_None;
				for (const FSRWeaponDefinition& Def : SRWeaponCatalog::GetWeapons())
				{
					if (SRWeaponCatalog::GetFamilyName(Def.Family).Equals(WantedFamily, ESearchCase::IgnoreCase))
					{
						WantedWeaponId = Def.WeaponId;
						break;
					}
				}
				USRWeaponInventoryComponent* Inventory = Marine->GetWeaponInventory();
				if (!WantedWeaponId.IsNone() && Inventory && !Inventory->OwnsWeapon(WantedWeaponId))
				{
					Inventory->AddOwnedWeapon(WantedWeaponId);
				}
				const bool bEquipped = !WantedWeaponId.IsNone() && Inventory && Marine->EquipWeaponById(WantedWeaponId);
				Weapon = Marine->GetEquippedWeapon();
				MotionWeaponFamily = WantedFamily;
				LogStep(TEXT("weapon"), FString::Printf(TEXT("wanted family=%s weapon=%s equipped=%d actor=%s"),
					*WantedFamily, *WantedWeaponId.ToString(), bEquipped ? 1 : 0, Weapon ? *Weapon->GetName() : TEXT("none")));
				if (!bEquipped)
				{
					Check(false, TEXT("motion weapon family equips"), FString::Printf(TEXT("wanted=%s weapon=%s inventory=%d"),
						*WantedFamily, *WantedWeaponId.ToString(), Inventory ? 1 : 0));
					Finish();
					return;
				}
			}
		}
		if (Phase == EPhase::WaitForWorld && !bMotionStartLogged)
		{
			// The body clip family follows the equipped weapon on the next animation update.
			if (!MotionWeaponFamily.IsEmpty() && !Marine->GetBodyAnimationFamilyName().Equals(MotionWeaponFamily, ESearchCase::IgnoreCase))
			{
				return;
			}
			bMotionStartLogged = true;
			Phase = EPhase::MarineStep;
			const FVector Location = Marine->GetActorLocation();
			Check(!Marine->IsA<ASRTestMarineCharacter>(), TEXT("Marine runs in normal play on the cover test map"),
				FString::Printf(TEXT("pawn=%s weapon=%s family=%s pos=(%.0f,%.0f,%.0f)"), *Marine->GetName(), *Weapon->GetName(),
					*Marine->GetBodyAnimationFamilyName(), Location.X, Location.Y, Location.Z));
			if (!MotionWeaponFamily.IsEmpty())
			{
				Check(Marine->GetBodyAnimationFamilyName().Equals(MotionWeaponFamily, ESearchCase::IgnoreCase),
					TEXT("motion weapon family is the body animation family"),
					FString::Printf(TEXT("wanted=%s bodyFamily=%s weapon=%s"), *MotionWeaponFamily,
						*Marine->GetBodyAnimationFamilyName(), Weapon ? *Weapon->GetName() : TEXT("none")));
			}
			PC->SetControlRotation(FRotator(0.0f, 90.0f, 0.0f));
			LogStep(TEXT("start"), FString::Printf(TEXT("family=%s face north (yaw 90) along the open lane at x=-800; keys: S backpedal, RMB+W aimed run, C+W crouch walk, W run, T spawn enemies"),
				*Marine->GetBodyAnimationFamilyName()));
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
