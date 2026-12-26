#include "Tests/SRStationCoverTest.h"

#include "Tests/SRTestInput.h"

#include "AetherwakeEmpires.h"
#include "Animation/AnimMontage.h"
#include "Camera/CameraActor.h"
#include "Camera/CameraComponent.h"
#include "Animation/AnimSequence.h"
#include "Components/CapsuleComponent.h"
#include "Components/PointLightComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Cover/SRCoverActor.h"
#include "Cover/SRCoverComponent.h"
#include "Cover/SRCoverTypes.h"
#include "Engine/GameViewportClient.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/Controller.h"
#include "GameFramework/PlayerController.h"
#include "HAL/FileManager.h"
#include "InputCoreTypes.h"
#include "Kismet/GameplayStatics.h"
#include "Kismet/KismetSystemLibrary.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Player/SRMarineCharacter.h"
#include "SRTunables.h"
#include "Station/SRStationGenerator.h"
#include "Weapons/SRWeaponAnimComponent.h"
#include "Weapons/SRWeaponBase.h"
#include "UnrealClient.h"

namespace
{
	// The walk stops this far from the cover face. The cover probe reaches 130 cm ahead of
	// the Marine, so a stop at 112 cm is inside probe range and still leaves the snap room.
	constexpr float StationCoverWalkStopGapCm = 112.0f;

	// Watch: the raised standing hold behind the wall, then two lean-out cycles past the side
	// edge with aim + strafe and fire, and back to the middle. Each frame is taken from the
	// side camera or from the normal play camera.
	constexpr float StationCoverWatchSeconds = 9.0f;
	constexpr int32 StationCoverWatchShotCount = 8;
	const float StationCoverWatchShotTimes[StationCoverWatchShotCount] = { 0.20f, 1.30f, 2.35f, 2.90f, 4.15f, 5.55f, 6.45f, 8.30f };
	const bool StationCoverWatchShotPlayCam[StationCoverWatchShotCount] = { false, false, false, true, false, false, true, false };

	// Lean-out and fire timeline for one watch cycle: lean out (RMB + D), fire (LMB), lean back
	// (release RMB + D, hold A), stop at the middle.
	// Cycle times: { lean out, fire down, fire up, lean back, back stop }.
	const float StationCoverWatchCycleTimes[2][5] = {
		{ 0.60f, 2.15f, 2.80f, 3.20f, 4.45f },
		{ 4.80f, 6.30f, 6.95f, 7.35f, 8.55f }
	};

	struct FCoverWeaponClear
	{
		bool bValid = false;
		bool bOverlap = false;
		// Gap to the cover slab on each cover axis; all three zero means the boxes overlap.
		float GapRight = 0.0f;
		float GapNormal = 0.0f;
		float GapTop = 0.0f;
		float Separation = 0.0f;
		float BeyondEdge = 0.0f;
	};

	// Separation between the weapon box and the cover slab in the cover frame: along the
	// cover right vector, the face normal and up. BeyondEdge is how far the weapon reaches
	// past the side edge.
	FCoverWeaponClear MeasureCoverClearance(const ASRCoverActor* Cover, const FBox& WeaponBounds)
	{
		FCoverWeaponClear Out;
		if (!Cover || !WeaponBounds.IsValid)
		{
			return Out;
		}
		const FVector Origin = Cover->GetCoverOrigin();
		const FVector Normal = Cover->GetCoverNormal();
		const FVector Right = Cover->GetCoverRight();
		const float HalfWidth = Cover->CoverHalfWidth;
		const float HalfDepth = Cover->CoverDepth * 0.5f;
		const float Height = Cover->CoverHeight;
		float UMin = TNumericLimits<float>::Max();
		float UMax = -TNumericLimits<float>::Max();
		float VMin = TNumericLimits<float>::Max();
		float VMax = -TNumericLimits<float>::Max();
		float WMin = TNumericLimits<float>::Max();
		float WMax = -TNumericLimits<float>::Max();
		for (int32 Corner = 0; Corner < 8; ++Corner)
		{
			const FVector P((Corner & 1) ? WeaponBounds.Max.X : WeaponBounds.Min.X,
				(Corner & 2) ? WeaponBounds.Max.Y : WeaponBounds.Min.Y,
				(Corner & 4) ? WeaponBounds.Max.Z : WeaponBounds.Min.Z);
			const FVector Local = P - Origin;
			const float U = FVector::DotProduct(Local, Right);
			const float V = FVector::DotProduct(Local, Normal);
			const float W = Local.Z;
			UMin = FMath::Min(UMin, U);
			UMax = FMath::Max(UMax, U);
			VMin = FMath::Min(VMin, V);
			VMax = FMath::Max(VMax, V);
			WMin = FMath::Min(WMin, W);
			WMax = FMath::Max(WMax, W);
		}
		Out.GapRight = FMath::Max3(-HalfWidth - UMax, UMin - HalfWidth, 0.0f);
		Out.GapNormal = FMath::Max3(-HalfDepth - VMax, VMin - HalfDepth, 0.0f);
		Out.GapTop = FMath::Max3(-WMax, WMin - Height, 0.0f);
		Out.bOverlap = Out.GapRight <= 0.0f && Out.GapNormal <= 0.0f && Out.GapTop <= 0.0f;
		Out.Separation = FMath::Sqrt(Out.GapRight * Out.GapRight + Out.GapNormal * Out.GapNormal + Out.GapTop * Out.GapTop);
		Out.BeyondEdge = UMax - HalfWidth;
		Out.bValid = true;
		return Out;
	}

	FBox StationCoverWeaponBounds(const ASRWeaponBase* Weapon)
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
}

ASRStationCoverTest::ASRStationCoverTest()
{
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.TickInterval = 0.0f;
}

APlayerController* ASRStationCoverTest::GetPC() const
{
	return Marine.IsValid() ? Cast<APlayerController>(Marine->GetController()) : nullptr;
}

void ASRStationCoverTest::BeginPhase(EPhase NewPhase, float Duration)
{
	Phase = NewPhase;
	PhaseTime = 0.0f;
	PhaseDuration = Duration;
	bPhaseActed = false;
}

void ASRStationCoverTest::SetKey(const FKey& Key, bool bDown)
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

void ASRStationCoverTest::TapKey(const FKey& Key)
{
	SetKey(Key, true);
	if (DownKeys.Contains(Key))
	{
		PendingReleaseKey = Key;
		PendingReleaseTime = (GetWorld() ? GetWorld()->GetTimeSeconds() : 0.0f) + 0.08f;
	}
}

void ASRStationCoverTest::ReleasePendingKey()
{
	if (PendingReleaseKey.IsValid())
	{
		SetKey(PendingReleaseKey, false);
		PendingReleaseKey = FKey();
	}
}

void ASRStationCoverTest::ReleaseAllInput()
{
	PendingReleaseKey = FKey();
	TArray<FKey> Held = DownKeys;
	DownKeys.Reset();
	if (APlayerController* PC = GetPC())
	{
		for (const FKey& Key : Held)
		{
			SRTestInput::SendKey(PC, Key, false);
		}
	}
}

FString ASRStationCoverTest::ShotPath(const FString& FileName) const
{
	return FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / FileName);
}

void ASRStationCoverTest::RequestShot(const FString& FileName)
{
	bShotRequested = true;
	bShotDone = false;
	ShotFile = FileName;
	if (!GEngine || !GEngine->GameViewport)
	{
		bShotDone = true;
		return;
	}
	FScreenshotRequest::RequestScreenshot(ShotPath(FileName), false, false);
	UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[StationCoverTest] frame requested to %s"), *ShotPath(FileName));
}

bool ASRStationCoverTest::ShotFinished() const
{
	return bShotRequested && (bShotDone || !FScreenshotRequest::IsScreenshotRequested());
}

void ASRStationCoverTest::Check(bool bCondition, const FString& Step, const FString& Detail)
{
	++Checks;
	const FString Line = FString::Printf(TEXT("%s  %-58s %s"), bCondition ? TEXT("PASS") : TEXT("FAIL"), *Step, *Detail);
	Results.Add(Line);
	if (bCondition)
	{
		UE_LOG(LogAetherwakeEmpires, Log, TEXT("[StationCoverTest] %s"), *Line);
	}
	else
	{
		++Failures;
		UE_LOG(LogAetherwakeEmpires, Error, TEXT("[StationCoverTest] %s"), *Line);
	}
}

void ASRStationCoverTest::LogStep(const FString& Step, const FString& Detail)
{
	const FString Line = FString::Printf(TEXT("STEP  %5.2fs  %-26s %s"), TotalTime, *Step, *Detail);
	Results.Add(Line);
	UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[StationCoverTest] %s"), *Line);
}

void ASRStationCoverTest::InspectStationCovers()
{
	const TArray<TObjectPtr<ASRCoverActor>>& Covers = Generator->GetCoverActors();
	int32 CoverRecords = 0;
	for (const SRStation::FPart& Part : Generator->GetBuiltParts())
	{
		if (Part.bCover)
		{
			++CoverRecords;
		}
	}

	const USRTunables& Settings = USRTunables::Get();
	int32 Valid = 0;
	int32 Registered = 0;
	int32 WithSlots = 0;
	int32 High = 0;
	int32 Low = 0;
	int32 None = 0;
	float NearestHighDistSq = TNumericLimits<float>::Max();
	for (ASRCoverActor* Cover : Covers)
	{
		if (!IsValid(Cover))
		{
			continue;
		}
		++Valid;
		const bool bMeshLive = Cover->GetRootComponent() && Cover->GetRootComponent()->IsRegistered()
			&& Cover->CoverMesh && Cover->CoverMesh->IsRegistered() && !Cover->CoverMesh->IsBeingDestroyed();
		Registered += bMeshLive ? 1 : 0;
		WithSlots += Cover->GetSlotCount() > 0 ? 1 : 0;
		const ESRCoverType Type = Cover->GetCoverType();
		if (Type == ESRCoverType::High)
		{
			++High;
			const float DistSq = FVector::DistSquared2D(Cover->GetCoverOrigin(), SpawnLocation);
			if (DistSq < NearestHighDistSq)
			{
				NearestHighDistSq = DistSq;
				HighCover = Cover;
			}
		}
		else if (Type == ESRCoverType::Low)
		{
			++Low;
		}
		else
		{
			++None;
		}
	}
	Check(Valid > 0 && Valid == Covers.Num() && Valid == CoverRecords && Registered == Valid && WithSlots == Valid && None == 0,
		TEXT("station cover pieces are enterable ASRCoverActor actors"),
		FString::Printf(TEXT("coverActors=%d pieces=%d high=%d low=%d none=%d liveMesh=%d withSlots=%d"),
			Valid, CoverRecords, High, Low, None, Registered, WithSlots));

	const ASRCoverActor* HighCoverActor = HighCover.Get();
	if (HighCoverActor)
	{
		const FVector Origin = HighCoverActor->GetCoverOrigin();
		const FVector Normal = HighCoverActor->GetCoverNormal();
		const FVector ToCover = (Origin - SpawnLocation).GetSafeNormal2D();
		const FVector Facing = FRotator(0.0f, SpawnYaw, 0.0f).Vector();
		const float ToSpawnDot = FVector::DotProduct(Normal, (SpawnLocation - Origin).GetSafeNormal2D());
		const float FacingDot = FVector::DotProduct(Facing, ToCover);
		const float Dist2D = FVector::Dist2D(Origin, SpawnLocation);
		const bool bWallHigh = HighCoverActor->CoverHeight > Settings.LowCoverMaxHeight
			&& HighCoverActor->CoverHeight <= Settings.HighCoverMaxHeight;
		Check(bWallHigh && Dist2D > 150.0f && Dist2D < 900.0f && ToSpawnDot > 0.95f && FacingDot > 0.9f,
			TEXT("high-cover piece faces the Bridge PlayerStart ahead of spawn"),
			FString::Printf(TEXT("cover=%s type=%d height=%.0f halfWidth=%.0f depth=%.0f distance=%.0f cm faceToSpawn=%.2f facing=%.2f"),
				*HighCoverActor->GetName(), static_cast<int32>(HighCoverActor->GetCoverType()), HighCoverActor->CoverHeight,
				HighCoverActor->CoverHalfWidth, HighCoverActor->CoverDepth, Dist2D, ToSpawnDot, FacingDot));
	}
	else
	{
		Check(false, TEXT("high-cover piece faces the Bridge PlayerStart ahead of spawn"), TEXT("no high cover actor in the station"));
	}
}

bool ASRStationCoverTest::IsStandingCoverBody() const
{
	if (!Marine.IsValid())
	{
		return false;
	}
	const USkeletalMeshComponent* Mesh = Marine->GetMesh();
	const USkeletalMesh* SkinnedMesh = Mesh ? Mesh->GetSkeletalMeshAsset() : nullptr;
	const UAnimMontage* Montage = Marine->GetActiveBodyAnimationMontage();
	const UAnimSequence* Sequence = Montage ? Cast<UAnimSequence>(Montage->GetFirstAnimReference()) : nullptr;
	const USkeleton* MeshSkeleton = SkinnedMesh ? SkinnedMesh->GetSkeleton() : nullptr;
	return MeshSkeleton && Montage && Sequence && Montage->GetSkeleton() == MeshSkeleton
		&& Marine->IsBodyAnimationPlaying() && Marine->GetBodyAnimationStateName() == TEXT("CoverStanding")
		&& Marine->GetActiveBodyAnimationName().Contains(TEXT("CoverStanding"));
}

void ASRStationCoverTest::CheckStandingHighCover(const USRCoverComponent* CoverComp, const ASRWeaponBase* Weapon, const USRWeaponAnimComponent* Anim)
{
	const ASRCoverActor* High = HighCover.Get();
	Check(bWalkReached && WalkTravel > 150.0f, TEXT("Marine walks to the high-cover piece with the real W key"),
		FString::Printf(TEXT("walked=%.0f cm stopped %.0f cm from the cover face"), WalkTravel, WalkGap));

	const bool bRaised = Marine->IsRaisedCoverStanding() && !Marine->IsCrouchingForCover();
	const bool bInHigh = CoverComp && High && CoverComp->IsInCover() && CoverComp->GetCurrentCover() == High
		&& High->GetCoverType() == ESRCoverType::High && bRaised;
	Check(bInHigh, TEXT("Space enters the wall cover on the station piece"),
		FString::Printf(TEXT("inCover=%d state=%d cover=%s type=%d height=%.0f crouching=%d raised=%d"),
			CoverComp && CoverComp->IsInCover() ? 1 : 0, CoverComp ? static_cast<int32>(CoverComp->GetCoverState()) : -1,
			High ? *High->GetName() : TEXT("none"), High ? static_cast<int32>(High->GetCoverType()) : -1,
			High ? High->CoverHeight : 0.0f, Marine->IsCrouchingForCover() ? 1 : 0,
			Marine->IsRaisedCoverStanding() ? 1 : 0));

	Check(IsStandingCoverBody(), TEXT("wall cover plays the raised standing body animation"),
		FString::Printf(TEXT("bodyState=%s montage=%s playing=%d pos=%.2f/%.2f"),
			*Marine->GetBodyAnimationStateName(), *Marine->GetActiveBodyAnimationName(),
			Marine->IsBodyAnimationPlaying() ? 1 : 0, Marine->GetBodyAnimationPosition(), Marine->GetBodyAnimationLength()));

	const USRTunables& Settings = USRTunables::Get();
	const float CoverTop = High ? High->GetCoverOrigin().Z + High->CoverHeight : 0.0f;
	const FBox Bounds = StationCoverWeaponBounds(Weapon);
	// Samples run through the settle: the raised standing weapon keeps the rim clearance
	// rule on every frame.
	const bool bOverRim = SampledFrames > 0
		&& FSRCoverMath::HasRimClearance(SampledTopMin, CoverTop, Settings.TallCoverRimClearance);
	const bool bInHand = Weapon && Weapon->IsWeaponHeldInHand();
	const bool bAttachedToMount = Weapon && Weapon->GetRootComponent() && Marine->GetMesh()
		&& Weapon->GetRootComponent()->GetAttachParent() == Marine->GetMesh()
		&& Weapon->GetRootComponent()->GetAttachSocketName() == Weapon->GetWeaponMountBone();
	const float HandGap = (bInHand && Marine->GetMesh() && Marine->GetMesh()->GetBoneIndex(Weapon->GetWeaponMountBone()) != INDEX_NONE)
		? FVector::Dist(Weapon->GetWeaponGripLocation(), Marine->GetMesh()->GetSocketLocation(Weapon->GetWeaponMountBone())) : 1000.0f;
	// Normal play on L_Station uses the default rifle, so the hand mount is what matters here.
	const bool bRightHand = bInHand && bAttachedToMount && HandGap < 8.0f;
	const bool bPose = Anim && Anim->GetCurrentPose() == ESRWeaponHeldPose::CoverStanding;
	Check(bOverRim && bRightHand && bPose, TEXT("wall cover keeps the weapon over the rim in the right hand"),
		FString::Printf(TEXT("coverTop=%.0f samples=%d loopMax=(top=%.1f centerMin=%.1f) headroom=%.1f now=(top=%.1f center=%.1f) realMesh=%d inHand=%d mount=%s attachedToHand=%d handGap=%.2f pose=%s"),
			CoverTop, SampledFrames, SampledFrames > 0 ? SampledTopMax : -1.0f, SampledFrames > 0 ? SampledCenterMin : -1.0f,
			SampledFrames > 0 ? SampledTopMax - CoverTop : -1.0f, Bounds.IsValid ? Bounds.Max.Z : -1.0f,
			Bounds.IsValid ? Bounds.GetCenter().Z : -1.0f, Weapon && Weapon->IsUsingRealWeaponMesh() ? 1 : 0, bInHand ? 1 : 0,
			Weapon ? *Weapon->GetWeaponMountBone().ToString() : TEXT("none"), bAttachedToMount ? 1 : 0, HandGap,
			Anim ? *Anim->GetCurrentPoseName() : TEXT("none")));
	Check(!Marine->IsTallCoverFiringBlocked(), TEXT("wall cover opens fire over the rim before the Marine leans out"),
		FString::Printf(TEXT("fireBlocked=%d lean=%.2f"), Marine->IsTallCoverFiringBlocked() ? 1 : 0,
			CoverComp ? CoverComp->GetLeanAmount() : 0.0f));
}

void ASRStationCoverTest::StartWatch()
{
	BeginPhase(EPhase::Watch, StationCoverWatchSeconds);
	WatchTopMin = TNumericLimits<float>::Max();
	WatchTopMax = -TNumericLimits<float>::Max();
	WatchCenterMin = TNumericLimits<float>::Max();
	WatchCenterMax = -TNumericLimits<float>::Max();
	WatchPitchMin = TNumericLimits<float>::Max();
	WatchPitchMax = -TNumericLimits<float>::Max();
	WatchYawMin = TNumericLimits<float>::Max();
	WatchYawMax = -TNumericLimits<float>::Max();
	WatchMaxStepTop = 0.0f;
	WatchWrapStepMax = 0.0f;
	WatchRestMaxStepTop = 0.0f;
	WatchRestWrapStepMax = 0.0f;
	WatchRestTopMin = TNumericLimits<float>::Max();
	WatchRestTopMax = -TNumericLimits<float>::Max();
	WatchPrevTop = 0.0f;
	WatchPrevPos = 0.0f;
	WatchTopDir = 0;
	WatchTopTurns = 0;
	WatchRestTopDir = 0;
	WatchRestTopTurns = 0;
	WatchLoopWraps = 0;
	WatchRestWraps = 0;
	WatchSamples = 0;
	WatchRestSamples = 0;
	WatchShotsTaken = 0;
	WatchShotsFailed = 0;
	bWatchStateOk = true;
	bWatchPrevRest = false;
	bWatchShotPending = false;
	WatchShotStart = 0.0f;
	WatchShotFile.Reset();
	WatchEventIndex = 0;
	bWatchRestTapDone = false;
	WatchRestAmmoBefore = 0;
	WatchRestAmmoAfter = 0;
	bWatchRestBlockedBefore = false;
	WatchRestLean = 0.0f;
	WatchLeanMax = 0.0f;
	WatchOffsetMax = 0.0f;
	WatchLeanFrames = 0;
	WatchLeanOpenFrames = 0;
	WatchClearFrames = 0;
	WatchOverlapFrames = 0;
	WatchClearMin = TNumericLimits<float>::Max();
	WatchLeanClearMin = TNumericLimits<float>::Max();

	WatchBeyondEdgeMax = -TNumericLimits<float>::Max();
	for (int32 Cycle = 0; Cycle < 2; ++Cycle)
	{
		WatchFireAmmoBefore[Cycle] = 0;
		WatchFireAmmoAfter[Cycle] = 0;
		WatchFireLean[Cycle] = 0.0f;
		WatchFireLeanEnd[Cycle] = 0.0f;
		WatchFireOffset[Cycle] = 0.0f;
		WatchFireAllowed[Cycle] = false;
		WatchFireAllowedEnd[Cycle] = false;
		WatchFireInCover[Cycle] = false;
		WatchFirePose[Cycle] = false;
	}
	WatchFinalLean = 1.0f;
	bWatchFinalBlocked = false;
	bWatchFinalInCover = false;
	LogStep(TEXT("watch lean-out loop"), FString::Printf(TEXT("seconds=%.1f shots=%d cycles=2 keys=RMB+D then LMB"), StationCoverWatchSeconds, StationCoverWatchShotCount));
}

void ASRStationCoverTest::SetupWatchCamera(APlayerController* PC, bool bPlayCamera)
{
	if (!PC || !Marine.IsValid())
	{
		return;
	}
	if (bPlayCamera)
	{
		// Back to the normal play camera on the Marine.
		PC->SetViewTarget(Marine.Get());
		return;
	}
	if (!CaptureCamera)
	{
		FActorSpawnParameters Params;
		Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
		CaptureCamera = GetWorld()->SpawnActor<ACameraActor>(ACameraActor::StaticClass(),
			Marine->GetActorTransform(), Params);
	}
	if (!CaptureCamera)
	{
		return;
	}
	// Side view of the weapon, the hands and the cover rim, from the Marine's right (the open
	// side of the Bridge high-cover piece). The Focus follows the weapon in the raised
	// standing hold, so the rifle and the wall edge stay in the frame through the lean and fire.
	FVector Focus = Marine->GetActorLocation() + FVector(0.0f, 0.0f, 22.0f);
	const FBox WatchBounds = StationCoverWeaponBounds(Marine->GetEquippedWeapon());
	if (WatchBounds.IsValid)
	{
		Focus = WatchBounds.GetCenter();
	}
	const FVector CamPos = Focus + Marine->GetActorRightVector() * 195.0f
		- Marine->GetActorForwardVector() * 45.0f + FVector(0.0f, 0.0f, 62.0f);
	CaptureCamera->SetActorLocationAndRotation(CamPos, (Focus - CamPos).Rotation());
	CaptureCamera->GetCameraComponent()->SetFieldOfView(42.0f);
	if (!CaptureLight)
	{
		CaptureLight = NewObject<UPointLightComponent>(this, TEXT("StationCoverWatchLight"));
		CaptureLight->SetMobility(EComponentMobility::Movable);
		CaptureLight->SetIntensityUnits(ELightUnits::Candelas);
		CaptureLight->SetAttenuationRadius(600.0f);
		CaptureLight->SetSourceRadius(12.0f);
		CaptureLight->SetCastShadows(false);
		CaptureLight->RegisterComponent();
	}
	if (CaptureLight)
	{
		const float Dist = FVector::Dist(Focus, CamPos);
		CaptureLight->SetWorldLocation(CamPos + FVector(0.0f, 0.0f, 6.0f));
		CaptureLight->SetIntensity(0.0007f * Dist * Dist);
		CaptureLight->SetVisibility(true);
	}
	PC->SetViewTarget(CaptureCamera);
}

void ASRStationCoverTest::TickWatch(APlayerController* PC, const USRCoverComponent* CoverComp,
	const ASRCoverActor* High, const ASRWeaponBase* Weapon, const USRWeaponAnimComponent* Anim)
{
	if (!PC || !High || !Marine.IsValid() || !Weapon || !Anim)
	{
		return;
	}
	const float CoverTop = High->GetCoverOrigin().Z + High->CoverHeight;
	const FBox Bounds = StationCoverWeaponBounds(Weapon);
	if (!Bounds.IsValid)
	{
		return;
	}
	const float Top = Bounds.Max.Z;
	const float Center = Bounds.GetCenter().Z;
	const float Pos = Marine->GetBodyAnimationPosition();
	const float Len = Marine->GetBodyAnimationLength();
	const FRotator AimRotation = Weapon->GetActorRotation();
	const float T = PhaseTime;
	const float Lean = CoverComp ? CoverComp->GetLeanAmount() : 0.0f;
	const float Offset = CoverComp ? CoverComp->GetCoverOffset() : 0.0f;
	const float Ammo = Weapon ? static_cast<float>(Weapon->GetCurrentAmmo()) : -1.0f;

	// Timeline events: rest fire tap, then two cycles of lean out past the side edge
	// (aim + strafe), fire, and back to the middle.
	if (WatchEventIndex == 0 && T >= 0.25f)
	{
		bWatchRestTapDone = true;
		WatchRestAmmoBefore = Weapon->GetCurrentAmmo();
		bWatchRestBlockedBefore = Marine->IsTallCoverFiringBlocked();
		WatchRestLean = Lean;
		LogStep(TEXT("rest fire tap"), FString::Printf(TEXT("t=%.2fs keys=LMB blocked=%d ammo=%d lean=%.2f offset=%.0f"),
			T, bWatchRestBlockedBefore ? 1 : 0, WatchRestAmmoBefore, WatchRestLean, Offset));
		TapKey(EKeys::LeftMouseButton);
		++WatchEventIndex;
	}
	while (WatchEventIndex >= 1 && WatchEventIndex <= 10)
	{
		const int32 Cycle = (WatchEventIndex - 1) / 5;
		const int32 Step = (WatchEventIndex - 1) % 5;
		if (T < StationCoverWatchCycleTimes[Cycle][Step])
		{
			break;
		}
		if (Step == 0)
		{
			if (Cycle == 0)
			{
				WatchRestAmmoAfter = Weapon->GetCurrentAmmo();
			}
			SetKey(EKeys::RightMouseButton, true);
			SetKey(EKeys::D, true);
			LogStep(TEXT("lean out past the edge"), FString::Printf(TEXT("t=%.2fs cycle=%d keys=RMB+D offset=%.0f lean=%.2f"),
				T, Cycle + 1, Offset, Lean));
		}
		else if (Step == 1)
		{
			WatchFireAmmoBefore[Cycle] = Weapon->GetCurrentAmmo();
			WatchFireLean[Cycle] = Lean;
			WatchFireOffset[Cycle] = Offset;
			WatchFireAllowed[Cycle] = !Marine->IsTallCoverFiringBlocked();
			SetKey(EKeys::LeftMouseButton, true);
			LogStep(TEXT("lean out fire"), FString::Printf(TEXT("t=%.2fs cycle=%d keys=LMB aim=%d lean=%.2f offset=%.0f blocked=%d ammo=%d"),
				T, Cycle + 1, Marine->IsAiming() ? 1 : 0, WatchFireLean[Cycle], WatchFireOffset[Cycle],
				WatchFireAllowed[Cycle] ? 0 : 1, WatchFireAmmoBefore[Cycle]));
		}
		else if (Step == 2)
		{
			SetKey(EKeys::LeftMouseButton, false);
			WatchFireAmmoAfter[Cycle] = Weapon->GetCurrentAmmo();
			WatchFireLeanEnd[Cycle] = Lean;
			WatchFireAllowedEnd[Cycle] = !Marine->IsTallCoverFiringBlocked();
			WatchFireInCover[Cycle] = Marine->IsInCover() && CoverComp && CoverComp->GetCurrentCover() == High
				&& Marine->IsRaisedCoverStanding() && !Marine->IsCrouchingForCover();
			WatchFirePose[Cycle] = Anim->GetCurrentPose() == ESRWeaponHeldPose::CoverStanding;
			LogStep(TEXT("lean out fire done"), FString::Printf(TEXT("t=%.2fs cycle=%d shots=%d lean=%.2f blocked=%d inCover=%d pose=%s"),
				T, Cycle + 1, WatchFireAmmoBefore[Cycle] - WatchFireAmmoAfter[Cycle], WatchFireLeanEnd[Cycle],
				WatchFireAllowedEnd[Cycle] ? 0 : 1, WatchFireInCover[Cycle] ? 1 : 0, *Anim->GetCurrentPoseName()));
		}
		else if (Step == 3)
		{
			SetKey(EKeys::LeftMouseButton, false);
			SetKey(EKeys::RightMouseButton, false);
			SetKey(EKeys::D, false);
			SetKey(EKeys::A, true);
			LogStep(TEXT("lean back to the middle"), FString::Printf(TEXT("t=%.2fs cycle=%d keys=A offset=%.0f lean=%.2f"),
				T, Cycle + 1, Offset, Lean));
		}
		else
		{
			SetKey(EKeys::A, false);
			LogStep(TEXT("back at the middle"), FString::Printf(TEXT("t=%.2fs cycle=%d offset=%.0f lean=%.2f blocked=%d"),
				T, Cycle + 1, Offset, Lean, Marine->IsTallCoverFiringBlocked() ? 1 : 0));
		}
		++WatchEventIndex;
	}

	const FCoverWeaponClear Clear = MeasureCoverClearance(High, Bounds);
	const bool bRest = FMath::Abs(Lean) < 0.02f && !Marine->IsAiming();
	if (WatchSamples == 0)
	{
		WatchPitchMin = WatchPitchMax = AimRotation.Pitch;
		WatchYawMin = WatchYawMax = AimRotation.Yaw;
	}
	else
	{
		const float Step = Top - WatchPrevTop;
		WatchMaxStepTop = FMath::Max(WatchMaxStepTop, FMath::Abs(Step));
		if (FMath::Abs(Step) > 0.02f)
		{
			const int32 Sign = Step > 0.0f ? 1 : -1;
			if (WatchTopDir != 0 && Sign != WatchTopDir)
			{
				++WatchTopTurns;
			}
			WatchTopDir = Sign;
		}
		if (WatchPrevPos > Len * 0.6f && Pos < Len * 0.4f)
		{
			// The loop wrapped from the end of the clip to the start.
			++WatchLoopWraps;
			WatchWrapStepMax = FMath::Max(WatchWrapStepMax, FMath::Abs(Step));
		}
	}
	// Loop continuity is measured at rest: the lean and the aim move the weapon on purpose.
	if (bRest)
	{
		++WatchRestSamples;
		if (WatchSamples == 0 || !bWatchPrevRest)
		{
			WatchRestTopMin = Top;
			WatchRestTopMax = Top;
			WatchRestTopDir = 0;
		}
		else
		{
			const float RestStep = Top - WatchPrevTop;
			WatchRestMaxStepTop = FMath::Max(WatchRestMaxStepTop, FMath::Abs(RestStep));
			if (FMath::Abs(RestStep) > 0.01f)
			{
				const int32 Sign = RestStep > 0.0f ? 1 : -1;
				if (WatchRestTopDir != 0 && Sign != WatchRestTopDir)
				{
					++WatchRestTopTurns;
				}
				WatchRestTopDir = Sign;
			}
			if (WatchPrevPos > Len * 0.6f && Pos < Len * 0.4f)
			{
				++WatchRestWraps;
				WatchRestWrapStepMax = FMath::Max(WatchRestWrapStepMax, FMath::Abs(RestStep));
			}
		}
		WatchRestTopMin = FMath::Min(WatchRestTopMin, Top);
		WatchRestTopMax = FMath::Max(WatchRestTopMax, Top);
	}
	bWatchPrevRest = bRest;
	WatchPrevTop = Top;
	WatchPrevPos = Pos;
	WatchTopMin = FMath::Min(WatchTopMin, Top);
	WatchTopMax = FMath::Max(WatchTopMax, Top);
	WatchCenterMin = FMath::Min(WatchCenterMin, Center);
	WatchCenterMax = FMath::Max(WatchCenterMax, Center);
	WatchPitchMin = FMath::Min(WatchPitchMin, AimRotation.Pitch);
	WatchPitchMax = FMath::Max(WatchPitchMax, AimRotation.Pitch);
	WatchYawMin = FMath::Min(WatchYawMin, AimRotation.Yaw);
	WatchYawMax = FMath::Max(WatchYawMax, AimRotation.Yaw);

	// Lean, fire and cover clearance samples: the weapon box must stay clear of the cover slab.
	WatchLeanMax = FMath::Max(WatchLeanMax, FMath::Abs(Lean));
	WatchOffsetMax = FMath::Max(WatchOffsetMax, FMath::Abs(Offset));
	const bool bLeaning = FMath::Abs(Lean) >= 0.6f;
	if (bLeaning)
	{
		++WatchLeanFrames;
		if (!Marine->IsTallCoverFiringBlocked())
		{
			++WatchLeanOpenFrames;
		}
	}
	if (Clear.bValid)
	{
		++WatchClearFrames;
		WatchOverlapFrames += Clear.bOverlap ? 1 : 0;
		WatchClearMin = FMath::Min(WatchClearMin, Clear.Separation);
		if (bLeaning)
		{
			WatchLeanClearMin = FMath::Min(WatchLeanClearMin, Clear.Separation);
		}
		WatchBeyondEdgeMax = FMath::Max(WatchBeyondEdgeMax, Clear.BeyondEdge);
	}

	const float HandGap = (Marine->GetMesh() && Marine->GetMesh()->GetBoneIndex(Weapon->GetWeaponMountBone()) != INDEX_NONE)
		? FVector::Dist(Weapon->GetWeaponGripLocation(), Marine->GetMesh()->GetSocketLocation(Weapon->GetWeaponMountBone())) : 1000.0f;
	const bool bSampleOk = IsStandingCoverBody() && Anim->GetCurrentPose() == ESRWeaponHeldPose::CoverStanding
		&& CoverComp && CoverComp->IsInCover() && Marine->IsRaisedCoverStanding() && !Marine->IsCrouchingForCover() && HandGap < 8.0f;
	bWatchStateOk = bWatchStateOk && bSampleOk;
	++WatchSamples;

	if (bWatchShotPending)
	{
		if (ShotFinished())
		{
			bWatchShotPending = false;
			if (IFileManager::Get().FileExists(*ShotPath(WatchShotFile)))
			{
				++WatchShotsTaken;
			}
			else
			{
				++WatchShotsFailed;
				Check(false, FString::Printf(TEXT("watch frame saved %s"), *WatchShotFile), TEXT("file missing after the screenshot request"));
			}
		}
		else if (PhaseTime - WatchShotStart > 2.0f)
		{
			bWatchShotPending = false;
			++WatchShotsFailed;
			Check(false, FString::Printf(TEXT("watch frame saved %s"), *WatchShotFile), TEXT("screenshot request did not finish in 2 s"));
		}
	}
	if (!bWatchShotPending)
	{
		const int32 NextShot = WatchShotsTaken + WatchShotsFailed;
		if (NextShot < StationCoverWatchShotCount && PhaseTime >= StationCoverWatchShotTimes[NextShot])
		{
			const bool bPlayCamera = StationCoverWatchShotPlayCam[NextShot];
			SetupWatchCamera(PC, bPlayCamera);
			WatchShotFile = FString::Printf(TEXT("StationCover_Watch_%02d_%s.png"), NextShot + 1,
				bPlayCamera ? TEXT("Play") : TEXT("Side"));
			bWatchShotPending = true;
			WatchShotStart = PhaseTime;
			RequestShot(WatchShotFile);
			LogStep(TEXT("watch sample"), FString::Printf(TEXT("t=%.2fs %s top=%.1f center=%.1f clearTop=%.1f lean=%.2f offset=%.0f aiming=%d blocked=%d rimClear=%.1f slabSep=%.1f beyondEdge=%.1f bodyPos=%.2f/%.2f pose=%s"),
				PhaseTime, *WatchShotFile, Top, Center, Top - CoverTop, Lean, Offset, Marine->IsAiming() ? 1 : 0,
				Marine->IsTallCoverFiringBlocked() ? 1 : 0, Top - CoverTop,
				Clear.bValid ? Clear.Separation : -1.0f, Clear.bValid ? Clear.BeyondEdge : -1.0f, Pos, Len,
				*Anim->GetCurrentPoseName()));
		}
	}
	if (PhaseTime >= PhaseDuration)
	{
		FinishWatch();
	}
}

void ASRStationCoverTest::FinishWatch()
{
	const USRTunables& Settings = USRTunables::Get();
	const ASRCoverActor* High = HighCover.Get();
	const USRCoverComponent* CoverComp = Marine.IsValid() ? Marine->GetCoverComponent() : nullptr;
	const float CoverTop = High ? High->GetCoverOrigin().Z + High->CoverHeight : 0.0f;
	const float TopRange = WatchTopMax - WatchTopMin;
	const float CenterRange = WatchCenterMax - WatchCenterMin;
	const float Radius = (Marine.IsValid() && Marine->GetCapsuleComponent()) ? Marine->GetCapsuleComponent()->GetScaledCapsuleRadius() : 0.0f;
	const float MaxOffset = High ? FMath::Max(0.0f, High->CoverHalfWidth - Radius * 0.5f) : 0.0f;
	WatchFinalLean = CoverComp ? FMath::Abs(CoverComp->GetLeanAmount()) : 1.0f;
	bWatchFinalBlocked = Marine.IsValid() && Marine->IsTallCoverFiringBlocked();
	bWatchFinalInCover = Marine.IsValid() && High && CoverComp && CoverComp->IsInCover() && CoverComp->GetCurrentCover() == High;
	const float FinalOffset = CoverComp ? CoverComp->GetCoverOffset() : 0.0f;
	const int32 FireShots[2] = { WatchFireAmmoBefore[0] - WatchFireAmmoAfter[0], WatchFireAmmoBefore[1] - WatchFireAmmoAfter[1] };

	Check(WatchSamples > 0 && FSRCoverMath::HasRimClearance(WatchTopMin, CoverTop, Settings.TallCoverRimClearance),
		TEXT("weapon keeps the raised rim clearance through the watch loop"),
		FString::Printf(TEXT("coverTop=%.0f frames=%d topMin=%.1f topMax=%.1f centerMin=%.1f centerMax=%.1f headroom=(top %.1f..%.1f center %.1f..%.1f)"),
			CoverTop, WatchSamples, WatchTopMin, WatchTopMax, WatchCenterMin, WatchCenterMax,
			WatchTopMax - CoverTop, WatchTopMin - CoverTop, WatchCenterMax - CoverTop, WatchCenterMin - CoverTop));
	Check(WatchSamples > 10 && TopRange >= 0.10f && WatchTopTurns >= 2,
		TEXT("standing cover loop moves with the breathing standing clip"),
		FString::Printf(TEXT("topRange=%.2f cm centerRange=%.2f cm topTurns=%d samples=%d aimPitch=%.2f..%.2f aimYaw=%.2f..%.2f"),
			TopRange, CenterRange, WatchTopTurns, WatchSamples,
			WatchPitchMin, WatchPitchMax, WatchYawMin, WatchYawMax));
	Check(WatchLoopWraps >= 1 && WatchRestWraps >= 1 && WatchRestWrapStepMax <= 1.0f && WatchRestMaxStepTop <= 1.0f,
		TEXT("standing cover loop repeats without a jump at the loop point"),
		FString::Printf(TEXT("wraps=%d restWraps=%d restWrapStep=%.2f cm restMaxStep=%.2f cm restRange=%.2f cm restSamples=%d samples=%d"),
			WatchLoopWraps, WatchRestWraps, WatchRestWrapStepMax, WatchRestMaxStepTop,
			WatchRestTopMax - WatchRestTopMin, WatchRestSamples, WatchSamples));
	Check(bWatchStateOk, TEXT("wall cover holds the raised standing hold through the watch loop"),
		FString::Printf(TEXT("samples=%d bodyState=%s montage=%s pose=%s"), WatchSamples,
			*Marine->GetBodyAnimationStateName(), *Marine->GetActiveBodyAnimationName(), TEXT("CoverStanding")));
	// The weapon must stay clear of the cover slab (face, side edges and rim) on every frame:
	// no box overlap and at least 5 cm of air between the rifle box and the cover box.
	const bool bClearOk = WatchClearFrames > 0 && WatchOverlapFrames == 0 && WatchClearMin >= 5.0f
		&& WatchLeanFrames > 0 && WatchLeanClearMin >= 5.0f;
	Check(bClearOk, TEXT("weapon stays clear of the cover rim through the lean and fire"),
		FString::Printf(TEXT("frames=%d overlap=%d minSep=%.1f cm leanSep=%.1f cm rimClearMin=%.1f cm beyondEdgeMax=%.1f cm cover=(top=%.0f w=%.0f d=%.0f) leanFrames=%d leanMax=%.2f offsetMax=%.0f/%.0f"),
			WatchClearFrames, WatchOverlapFrames, WatchClearFrames > 0 ? WatchClearMin : -1.0f,
			WatchLeanFrames > 0 ? WatchLeanClearMin : -1.0f,
			WatchSamples > 0 ? WatchTopMin - CoverTop : -1.0f, WatchClearFrames > 0 ? WatchBeyondEdgeMax : -99.0f,
			CoverTop, High ? High->CoverHalfWidth * 2.0f : 0.0f, High ? High->CoverDepth : 0.0f,
			WatchLeanFrames, WatchLeanMax, WatchOffsetMax, MaxOffset));
	// The raised standing hold fires over the rim at rest without a lean; leaning out past the
	// edge keeps fire open. Both cycles must reach the edge, fire, and stay in the raised
	// standing pose.
	const bool bRestOk = bWatchRestTapDone && !bWatchRestBlockedBefore
		&& WatchRestAmmoAfter == WatchRestAmmoBefore - 1 && WatchRestLean < 0.05f
		&& WatchLeanFrames > 0 && WatchLeanOpenFrames > 0 && WatchFinalLean < 0.05f && !bWatchFinalBlocked && bWatchFinalInCover;
	Check(bRestOk, TEXT("rest fires one round over the rim without a lean"),
		FString::Printf(TEXT("restBlocked=%d restAmmo=%d/%d restLean=%.2f leanFrames=%d openFrames=%d finalLean=%.2f finalBlocked=%d finalInCover=%d finalOffset=%.0f"),
			bWatchRestBlockedBefore ? 1 : 0, WatchRestAmmoBefore, WatchRestAmmoAfter, WatchRestLean,
			WatchLeanFrames, WatchLeanOpenFrames, WatchFinalLean, bWatchFinalBlocked ? 1 : 0, bWatchFinalInCover ? 1 : 0, FinalOffset));
	bool bCycleOk[2] = { false, false };
	for (int32 Cycle = 0; Cycle < 2; ++Cycle)
	{
		bCycleOk[Cycle] = WatchFireAllowed[Cycle] && WatchFireAllowedEnd[Cycle]
			&& WatchFireLean[Cycle] >= 0.6f && WatchFireLeanEnd[Cycle] >= 0.6f
			&& FireShots[Cycle] >= 1 && WatchFireInCover[Cycle] && WatchFirePose[Cycle]
			&& FMath::Abs(WatchFireOffset[Cycle]) >= MaxOffset - 15.0f;
	}
	Check(bCycleOk[0] && bCycleOk[1], TEXT("lean out past the edge opens fire for both cycles"),
		FString::Printf(TEXT("c1(lean=%.2f..%.2f offset=%.0f allowed=%d..%d shots=%d/%d pose=%d) c2(lean=%.2f..%.2f offset=%.0f allowed=%d..%d shots=%d/%d pose=%d) edge=%.0f"),
			WatchFireLean[0], WatchFireLeanEnd[0], WatchFireOffset[0], WatchFireAllowed[0] ? 1 : 0, WatchFireAllowedEnd[0] ? 1 : 0,
			FireShots[0], WatchFireAmmoBefore[0], WatchFirePose[0] ? 1 : 0,
			WatchFireLean[1], WatchFireLeanEnd[1], WatchFireOffset[1], WatchFireAllowed[1] ? 1 : 0, WatchFireAllowedEnd[1] ? 1 : 0,
			FireShots[1], WatchFireAmmoBefore[1], WatchFirePose[1] ? 1 : 0, MaxOffset));
	Check(WatchShotsTaken == StationCoverWatchShotCount && WatchShotsFailed == 0,
		TEXT("aim loop frames saved across the loop"),
		FString::Printf(TEXT("saved=%d/%d failed=%d StationCover_Watch_*.png"), WatchShotsTaken, StationCoverWatchShotCount, WatchShotsFailed));
	Finish();
}

void ASRStationCoverTest::Finish()
{
	if (bFinished)
	{
		return;
	}
	bFinished = true;
	ReleaseAllInput();
	const FString Summary = FString::Printf(TEXT("RESULT: %s (%d checks, %d failed)"),
		Failures == 0 ? TEXT("PASS") : TEXT("FAIL"), Checks, Failures);
	Results.Add(Summary);
	if (Failures == 0)
	{
		UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[StationCoverTest] %s"), *Summary);
	}
	else
	{
		UE_LOG(LogAetherwakeEmpires, Error, TEXT("[StationCoverTest] %s"), *Summary);
	}
	const FString ReportPath = FPaths::ProjectSavedDir() / TEXT("StationCoverReport.txt");
	FFileHelper::SaveStringToFile(FString::Join(Results, TEXT("\n")) + TEXT("\n"), *ReportPath);
	UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[StationCoverTest] report written to %s"), *ReportPath);
	if (APlayerController* PC = GetPC())
	{
		UKismetSystemLibrary::QuitGame(this, PC, EQuitPreference::Quit, false);
	}
}

void ASRStationCoverTest::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	if (bFinished)
	{
		return;
	}
	TotalTime += DeltaSeconds;
	PhaseTime += DeltaSeconds;

	if (PendingReleaseKey.IsValid() && GetWorld() && GetWorld()->GetTimeSeconds() >= PendingReleaseTime)
	{
		ReleasePendingKey();
	}

	if (TotalTime > 50.0f)
	{
		Check(false, TEXT("station cover check timeout"), TEXT("the check sequence did not finish in 50 s"));
		Finish();
		return;
	}

	if (!Marine.IsValid())
	{
		Marine = Cast<ASRMarineCharacter>(UGameplayStatics::GetPlayerCharacter(this, 0));
	}
	if (!Generator.IsValid() && GetWorld())
	{
		for (TActorIterator<ASRStationGenerator> It(GetWorld()); It; ++It)
		{
			Generator = *It;
			break;
		}
	}
	APlayerController* PC = GetPC();
	if (!Marine.IsValid() || !Generator.IsValid() || !PC)
	{
		if (Phase == EPhase::WaitForWorld && PhaseTime > 15.0f)
		{
			Check(false, TEXT("station and Marine ready"), TEXT("no Marine, PlayerController or station generator"));
			Finish();
		}
		return;
	}

	USRCoverComponent* CoverComp = Marine->GetCoverComponent();
	const ASRWeaponBase* Weapon = Marine->GetEquippedWeapon();
	const USRWeaponAnimComponent* Anim = Weapon ? Weapon->GetWeaponAnim() : nullptr;

	switch (Phase)
	{
	case EPhase::WaitForWorld:
	{
		if (Generator->GetCoverActors().Num() == 0 || Generator->GetBuiltParts().Num() == 0)
		{
			if (PhaseTime > 15.0f)
			{
				Check(false, TEXT("station cover pieces are enterable ASRCoverActor actors"), TEXT("the station generator spawned no cover actors"));
				Finish();
			}
			break;
		}
		if (!bWorldChecked)
		{
			bWorldChecked = true;
			SpawnLocation = Marine->GetActorLocation();
			SpawnYaw = PC->GetControlRotation().Yaw;
			InspectStationCovers();
			LogStep(TEXT("spawn"), FString::Printf(TEXT("PlayerStart=(%.1f, %.1f, %.1f) yaw=%.1f highCover=%s"),
				SpawnLocation.X, SpawnLocation.Y, SpawnLocation.Z, SpawnYaw, HighCover.IsValid() ? *HighCover->GetName() : TEXT("none")));
			BeginPhase(EPhase::IdleSettle, 0.4f);
		}
		break;
	}

	case EPhase::IdleSettle:
	{
		if (PhaseTime >= PhaseDuration)
		{
			BeginPhase(EPhase::WalkToCover, 4.0f);
		}
		break;
	}

	case EPhase::WalkToCover:
	{
		if (!bPhaseActed)
		{
			bPhaseActed = true;
			SetKey(EKeys::W, true);
		}
		const ASRCoverActor* High = HighCover.Get();
		const float FaceGap = High ? FVector::DotProduct(
			Marine->GetActorLocation() - (High->GetCoverOrigin() + High->GetCoverNormal() * High->CoverDepth * 0.5f),
			High->GetCoverNormal()) : 1000.0f;
		if (FaceGap <= StationCoverWalkStopGapCm || PhaseTime >= PhaseDuration)
		{
			SetKey(EKeys::W, false);
			WalkGap = FaceGap;
			WalkTravel = FVector::Dist2D(Marine->GetActorLocation(), SpawnLocation);
			bWalkReached = FaceGap <= StationCoverWalkStopGapCm;
			LogStep(TEXT("walk to high cover"), FString::Printf(TEXT("walked=%.0f cm gap=%.0f cm reached=%d"), WalkTravel, WalkGap, bWalkReached ? 1 : 0));
			BeginPhase(EPhase::PressCover, 0.9f);
		}
		break;
	}

	case EPhase::PressCover:
	{
		if (!bCoverPressed && PhaseTime >= 0.10f)
		{
			bCoverPressed = true;
			LogStep(TEXT("press cover"), FString::Printf(TEXT("keys=Space gap=%.0f cm"), WalkGap));
			TapKey(EKeys::SpaceBar);
		}
		if (PhaseTime >= PhaseDuration)
		{
			BeginPhase(EPhase::CoverSettle, 1.25f);
		}
		break;
	}

	case EPhase::CoverSettle:
	{
		const FBox SettleBounds = StationCoverWeaponBounds(Weapon);
		if (SettleBounds.IsValid && Anim && Anim->GetCurrentPose() == ESRWeaponHeldPose::CoverStanding
			&& CoverComp && CoverComp->IsInCover())
		{
			SampledTopMin = FMath::Min(SampledTopMin, SettleBounds.Max.Z);
			SampledTopMax = FMath::Max(SampledTopMax, SettleBounds.Max.Z);
			SampledCenterMin = FMath::Min(SampledCenterMin, SettleBounds.GetCenter().Z);
			++SampledFrames;
		}
		if (PhaseTime >= PhaseDuration)
		{
			CheckStandingHighCover(CoverComp, Weapon, Anim);
			if (bHeadless)
			{
				Finish();
			}
			else
			{
				RequestShot(TEXT("StationCover_WallCover.png"));
				BeginPhase(EPhase::ShotWait, 3.0f);
			}
		}
		break;
	}

	case EPhase::ShotWait:
	{
		if (PhaseTime >= 0.10f && ShotFinished())
		{
			const bool bFrame = IFileManager::Get().FileExists(*ShotPath(ShotFile));
			Check(bFrame, TEXT("wall cover frame was saved"), ShotFile);
			StartWatch();
		}
		else if (PhaseTime >= PhaseDuration)
		{
			Check(false, TEXT("wall cover frame was saved"), TEXT("screenshot request did not finish"));
			StartWatch();
		}
		break;
	}

	case EPhase::Watch:
	{
		TickWatch(PC, CoverComp, HighCover.Get(), Weapon, Anim);
		break;
	}

	case EPhase::Finished:
	default:
		break;
	}
}
