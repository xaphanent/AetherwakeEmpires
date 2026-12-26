#include "Tests/SRStationLowCoverTest.h"

#include "AetherwakeEmpires.h"
#include "Animation/AnimMontage.h"
#include "Animation/AnimSequence.h"
#include "Camera/CameraActor.h"
#include "Camera/CameraComponent.h"
#include "Components/CapsuleComponent.h"
#include "Components/PointLightComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Cover/SRCoverActor.h"
#include "Cover/SRCoverComponent.h"
#include "Cover/SRCoverTypes.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/World.h"
#include "EngineUtils.h"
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
#include "Station/SRStationLayout.h"
#include "Station/SRStationTypes.h"
#include "Tests/SRNetTestSwitch.h"
#include "Tests/SRTestInput.h"
#include "UnrealClient.h"
#include "Weapons/SRWeaponAnimComponent.h"
#include "Weapons/SRWeaponBase.h"

namespace
{
	// The walk stops this far from the low-cover face. The cover probe reaches 130 cm ahead of
	// the Marine, so a stop at 112 cm is inside probe range and still leaves the snap room.
	constexpr float StationLowCoverStopGapCm = 112.0f;
	constexpr float StationLowCoverStandToleranceCm = 20.0f;
	constexpr float StationLowCoverWalkSeconds = 6.0f;
	constexpr float StationLowCoverFaceWalkSeconds = 2.5f;
	constexpr int32 StationLowCoverShotCount = 3;
	const TCHAR* const StationLowCoverShotNames[StationLowCoverShotCount] = {
		TEXT("StationLowCover_Play.png"), TEXT("StationLowCover_Side.png"), TEXT("StationLowCover_Back.png") };

	FBox StationLowCoverWeaponBounds(const ASRWeaponBase* Weapon)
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

ASRStationLowCoverTest::ASRStationLowCoverTest()
{
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.TickInterval = 0.0f;
}

APlayerController* ASRStationLowCoverTest::GetPC() const
{
	return Marine.IsValid() ? Cast<APlayerController>(Marine->GetController()) : nullptr;
}

void ASRStationLowCoverTest::BeginPhase(EPhase NewPhase, float Duration)
{
	Phase = NewPhase;
	PhaseTime = 0.0f;
	PhaseDuration = Duration;
	bPhaseActed = false;
}

void ASRStationLowCoverTest::SetKey(const FKey& Key, bool bDown)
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

void ASRStationLowCoverTest::TapKey(const FKey& Key)
{
	SetKey(Key, true);
	if (DownKeys.Contains(Key))
	{
		PendingReleaseKey = Key;
		PendingReleaseTime = (GetWorld() ? GetWorld()->GetTimeSeconds() : 0.0f) + 0.08f;
	}
}

void ASRStationLowCoverTest::ReleasePendingKey()
{
	if (PendingReleaseKey.IsValid())
	{
		SetKey(PendingReleaseKey, false);
		PendingReleaseKey = FKey();
	}
}

void ASRStationLowCoverTest::ReleaseAllInput()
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

void ASRStationLowCoverTest::Check(bool bCondition, const FString& Step, const FString& Detail)
{
	++Checks;
	const FString Line = FString::Printf(TEXT("%s  %-58s %s"), bCondition ? TEXT("PASS") : TEXT("FAIL"), *Step, *Detail);
	Results.Add(Line);
	if (bCondition)
	{
		UE_LOG(LogAetherwakeEmpires, Log, TEXT("[StationLowCoverTest] %s"), *Line);
	}
	else
	{
		++Failures;
		UE_LOG(LogAetherwakeEmpires, Error, TEXT("[StationLowCoverTest] %s"), *Line);
	}
}

void ASRStationLowCoverTest::LogStep(const FString& Step, const FString& Detail)
{
	const FString Line = FString::Printf(TEXT("STEP  %5.2fs  %-26s %s"), TotalTime, *Step, *Detail);
	Results.Add(Line);
	UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[StationLowCoverTest] %s"), *Line);
}

bool ASRStationLowCoverTest::PickBridgeLowCover()
{
	ASRStationGenerator* Gen = Generator.Get();
	UWorld* World = GetWorld();
	ASRMarineCharacter* M = Marine.Get();
	if (!Gen || !World || !M)
	{
		PickNote = TEXT("no generator, world or Marine");
		return false;
	}
	const SRStation::FLayout Layout = SRStation::GenerateLayout(Gen->GetBuiltSeed());
	const int32 BridgeIndex = Layout.FindRoom(SRStation::ERoomRole::Bridge);
	if (!Layout.Rooms.IsValidIndex(BridgeIndex))
	{
		PickNote = TEXT("no Bridge room in the layout");
		return false;
	}
	const SRStation::FRoom& Bridge = Layout.Rooms[BridgeIndex];
	const FVector LocalMin = SRStation::WorldMin(Bridge.Cells);
	const FVector LocalMax = SRStation::WorldMax(Bridge.Cells);
	const FTransform Xf = Gen->GetActorTransform();
	const FVector CornerA = Xf.TransformPosition(LocalMin);
	const FVector CornerB = Xf.TransformPosition(LocalMax);
	const float MinX = FMath::Min(CornerA.X, CornerB.X);
	const float MaxX = FMath::Max(CornerA.X, CornerB.X);
	const float MinY = FMath::Min(CornerA.Y, CornerB.Y);
	const float MaxY = FMath::Max(CornerA.Y, CornerB.Y);
	BridgeMinX = MinX;
	BridgeMaxX = MaxX;
	BridgeMinY = MinY;
	BridgeMaxY = MaxY;

	TArray<ASRCoverActor*> Candidates;
	for (ASRCoverActor* Cover : Gen->GetCoverActors())
	{
		if (!IsValid(Cover) || Cover->GetCoverType() != ESRCoverType::Low)
		{
			continue;
		}
		const FVector Origin = Cover->GetActorLocation();
		if (Origin.X < MinX || Origin.X > MaxX || Origin.Y < MinY || Origin.Y > MaxY)
		{
			continue;
		}
		Candidates.Add(Cover);
	}
	Candidates.Sort([this](const ASRCoverActor& A, const ASRCoverActor& B)
	{
		return FVector::DistSquared2D(A.GetActorLocation(), SpawnLocation) < FVector::DistSquared2D(B.GetActorLocation(), SpawnLocation);
	});
	UE_LOG(LogAetherwakeEmpires, Warning,
		TEXT("[StationLowCoverTest] Bridge room rect x %.0f..%.0f y %.0f..%.0f, %d low-cover pieces in the Bridge."),
		MinX, MaxX, MinY, MaxY, Candidates.Num());
	if (Candidates.Num() == 0)
	{
		PickNote = TEXT("no low-cover piece inside the Bridge room");
		return false;
	}

	const UCapsuleComponent* Capsule = M->GetCapsuleComponent();
	const float Radius = Capsule ? Capsule->GetScaledCapsuleRadius() : 45.0f;
	const float HalfHeight = Capsule ? Capsule->GetScaledCapsuleHalfHeight() : 96.0f;
	FCollisionQueryParams Params(SCENE_QUERY_STAT(SRStationLowCoverPath), false, M);
	auto MakeStand = [this](const ASRCoverActor* Cover)
	{
		const FVector FaceCentre = Cover->GetCoverOrigin() + Cover->GetCoverNormal() * Cover->CoverDepth * 0.5f;
		const FVector Stand = FaceCentre + Cover->GetCoverNormal() * StationLowCoverStopGapCm;
		return FVector(Stand.X, Stand.Y, SpawnLocation.Z);
	};
	// First choice: the nearest Bridge low-cover piece with an open straight floor path from
	// the PlayerStart to a stand point in front of its face.
	for (ASRCoverActor* Cover : Candidates)
	{
		const FVector Stand = MakeStand(Cover);
		FHitResult Hit;
		const bool bBlocked = World->SweepSingleByChannel(Hit, SpawnLocation, Stand, FQuat::Identity, ECC_Pawn,
			FCollisionShape::MakeCapsule(Radius, HalfHeight), Params);
		if (bBlocked)
		{
			UE_LOG(LogAetherwakeEmpires, Warning,
				TEXT("[StationLowCoverTest] path to %s at (%.0f,%.0f) is blocked by %s at (%.0f,%.0f)."),
				*Cover->GetName(), Cover->GetActorLocation().X, Cover->GetActorLocation().Y,
				Hit.GetActor() ? *Hit.GetActor()->GetName() : TEXT("none"), Hit.ImpactPoint.X, Hit.ImpactPoint.Y);
			continue;
		}
		LowCover = Cover;
		StandPoint = Stand;
		PickNote = FString::Printf(TEXT("first clear straight path of %d Bridge low-cover pieces"), Candidates.Num());
		return true;
	}
	// Fallback: nearest piece, walked with steering even if the straight sweep is not clear.
	LowCover = Candidates[0];
	StandPoint = MakeStand(Candidates[0]);
	PickNote = FString::Printf(TEXT("no clear straight path; using nearest of %d Bridge low-cover pieces"), Candidates.Num());
	return true;
}

FString ASRStationLowCoverTest::ShotPath(const FString& FileName) const
{
	return FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / FileName);
}

void ASRStationLowCoverTest::SetupCaptureCamera(APlayerController* PC, int32 ShotIndex)
{
	if (!PC || !Marine.IsValid() || !LowCover.IsValid())
	{
		return;
	}
	if (!CaptureCamera)
	{
		FActorSpawnParameters Params;
		Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
		CaptureCamera = GetWorld()->SpawnActor<ACameraActor>(ACameraActor::StaticClass(), Marine->GetActorTransform(), Params);
	}
	if (!CaptureCamera)
	{
		return;
	}
	// Focus on the low-ready rifle in the hands.
	FVector Focus = Marine->GetActorLocation() + FVector(0.0f, 0.0f, 22.0f);
	const FBox WeaponBounds = StationLowCoverWeaponBounds(Marine->GetEquippedWeapon());
	if (WeaponBounds.IsValid)
	{
		Focus = WeaponBounds.GetCenter();
	}
	FVector CamPos;
	float Fov = 42.0f;
	float LightScale = 0.0007f;
	// The warm Play capture color keeps the rusty room wall and cover true to color.
	FLinearColor LightColor = FLinearColor(1.0f, 0.8f, 0.62f);
	if (ShotIndex == 0)
	{
		// Play-style third-person view: like the normal play camera behind the Marine's right
		// shoulder, but raised and closer so the crouch, the low cover and the lit floor fill
		// the frame instead of the room wall behind the Marine.
		const FVector Anchor = Marine->GetActorLocation() + FVector(0.0f, 0.0f, 30.0f);
		CamPos = Anchor - Marine->GetActorForwardVector() * 190.0f
			+ Marine->GetActorRightVector() * 70.0f + FVector(0.0f, 0.0f, 90.0f);
		const FVector CoverTop = LowCover->GetCoverOrigin() + FVector(0.0f, 0.0f, LowCover->CoverHeight);
		Focus = FMath::Lerp(Focus, CoverTop, 0.25f);
		Fov = 75.0f;
		// Softer warm light than the close views: the room wall stands just past the low cover
		// and must keep its rusty color instead of washing out to pale grey.
		LightScale = 0.00006f;
		// Pull the camera in front of the room wall behind the Marine.
		const float WantDist = FVector::Dist(Focus, CamPos);
		if (WantDist < KINDA_SMALL_NUMBER)
		{
			return;
		}
		const FVector CamDir = (CamPos - Focus) / WantDist;
		const float MinDist = 45.0f;
		float CamDist = WantDist;
		FCollisionQueryParams QueryParams(SCENE_QUERY_STAT(SRStationLowCoverCam), false, Marine.Get());
		if (const ASRWeaponBase* Weapon = Marine->GetEquippedWeapon())
		{
			QueryParams.AddIgnoredActor(Weapon);
		}
		QueryParams.AddIgnoredActor(LowCover.Get());
		FHitResult Hit;
		if (GetWorld()->LineTraceSingleByChannel(Hit, Focus + CamDir * MinDist, CamPos, ECC_Visibility, QueryParams))
		{
			CamDist = FMath::Clamp(FVector::Dist(Focus, Hit.Location) * 0.85f, MinDist, WantDist);
		}
		CamPos = Focus + CamDir * CamDist;
	}
	else if (ShotIndex == 1)
	{
		// Side view from the Marine's right: the crouch behind the low-cover piece and the
		// low-ready rifle in profile. The light is lower than the rear view so the close
		// cover face and armor keep their detail.
		CamPos = Focus + Marine->GetActorRightVector() * 200.0f - Marine->GetActorForwardVector() * 45.0f + FVector(0.0f, 0.0f, 62.0f);
		LightScale = 0.00004f;
	}
	else
	{
		// Three-quarter rear view from the room side, up and to the Marine's left: the Marine
		// crouched behind the low-cover piece with the low-ready rifle. (The low cover can stand
		// near the room wall, so a camera on the far side of the cover would sit inside the wall.)
		CamPos = Focus - Marine->GetActorForwardVector() * 235.0f - Marine->GetActorRightVector() * 150.0f + FVector(0.0f, 0.0f, 150.0f);
	}
	CaptureCamera->SetActorLocationAndRotation(CamPos, (Focus - CamPos).Rotation());
	CaptureCamera->GetCameraComponent()->SetFieldOfView(Fov);
	if (!CaptureLight)
	{
		CaptureLight = NewObject<UPointLightComponent>(this, TEXT("StationLowCoverCaptureLight"));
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
		CaptureLight->SetLightColor(LightColor);
		CaptureLight->SetIntensity(LightScale * Dist * Dist);
		CaptureLight->SetVisibility(true);
	}
	PC->SetViewTarget(CaptureCamera);
}

bool ASRStationLowCoverTest::IsLowReadyCoverBody() const
{
	const ASRMarineCharacter* M = Marine.Get();
	if (!M)
	{
		return false;
	}
	const USkeletalMeshComponent* Mesh = M->GetMesh();
	const USkeletalMesh* SkinnedMesh = Mesh ? Mesh->GetSkeletalMeshAsset() : nullptr;
	const UAnimMontage* Montage = M->GetActiveBodyAnimationMontage();
	const UAnimSequence* Sequence = Montage ? Cast<UAnimSequence>(Montage->GetFirstAnimReference()) : nullptr;
	const USkeleton* MeshSkeleton = SkinnedMesh ? SkinnedMesh->GetSkeleton() : nullptr;
	return MeshSkeleton && Montage && Sequence && Montage->GetSkeleton() == MeshSkeleton
		&& M->IsBodyAnimationPlaying() && M->GetBodyAnimationStateName() == TEXT("CoverCrouching")
		&& M->GetActiveBodyAnimationName().Contains(TEXT("CoverCrouching"));
}

void ASRStationLowCoverTest::CheckLowCover()
{
	ASRMarineCharacter* M = Marine.Get();
	ASRCoverActor* Cover = LowCover.Get();
	const USRTunables& Settings = USRTunables::Get();
	const USRCoverComponent* CoverComp = M ? M->GetCoverComponent() : nullptr;
	const ASRWeaponBase* Weapon = M ? M->GetEquippedWeapon() : nullptr;
	const USRWeaponAnimComponent* Anim = Weapon ? Weapon->GetWeaponAnim() : nullptr;

	if (Cover)
	{
		const FVector Origin = Cover->GetCoverOrigin();
		const FVector Normal = Cover->GetCoverNormal();
		const float Dist2D = FVector::Dist2D(Origin, SpawnLocation);
		const float FaceToStart = FVector::DotProduct(Normal, (SpawnLocation - Origin).GetSafeNormal2D());
		const bool bInBridge = Origin.X >= BridgeMinX && Origin.X <= BridgeMaxX && Origin.Y >= BridgeMinY && Origin.Y <= BridgeMaxY;
		const bool bLowOk = Cover->GetCoverType() == ESRCoverType::Low && Cover->CoverHeight > 0.0f
			&& Cover->CoverHeight <= Settings.LowCoverMaxHeight && bInBridge && Dist2D > 150.0f && FaceToStart > 0.9f;
		Check(bLowOk, TEXT("Bridge low-cover piece is low cover in the Bridge facing the room"),
			FString::Printf(TEXT("cover=%s pos=(%.0f,%.0f,%.0f) yaw=%.0f type=%d height=%.0f halfWidth=%.0f depth=%.0f distance=%.0f cm faceToStart=%.2f bridgeRect=(%.0f..%.0f, %.0f..%.0f) pick=[%s]"),
				*Cover->GetName(), Origin.X, Origin.Y, Origin.Z, Cover->GetActorRotation().Yaw,
				static_cast<int32>(Cover->GetCoverType()), Cover->CoverHeight, Cover->CoverHalfWidth, Cover->CoverDepth,
				Dist2D, FaceToStart, BridgeMinX, BridgeMaxX, BridgeMinY, BridgeMaxY, *PickNote));
	}
	else
	{
		Check(false, TEXT("Bridge low-cover piece is low cover in the Bridge facing the room"),
			FString::Printf(TEXT("no low-cover piece found: %s"), *PickNote));
	}

	const bool bWalkOk = bStandReached && bWalkReached && WalkTravel > 150.0f && WalkGap <= StationLowCoverStopGapCm + 0.5f;
	Check(bWalkOk, TEXT("Marine walks to the Bridge low-cover piece with the real W key"),
		FString::Printf(TEXT("walked=%.0f cm stand=%.0f cm (reached=%d) stopped %.0f cm from the cover face (reached=%d)"),
			WalkTravel, WalkStandDist, bStandReached ? 1 : 0, WalkGap, bWalkReached ? 1 : 0));

	const bool bInLow = CoverComp && Cover && CoverComp->IsInCover() && CoverComp->GetCurrentCover() == Cover
		&& Cover->GetCoverType() == ESRCoverType::Low && M->IsCrouchingForCover() && !M->IsRaisedCoverStanding();
	Check(bInLow, TEXT("Space enters the low-cover piece on the station"),
		FString::Printf(TEXT("inCover=%d state=%d cover=%s type=%d height=%.0f slot=%d crouching=%d loc=(%.0f,%.0f)"),
			CoverComp && CoverComp->IsInCover() ? 1 : 0,
			CoverComp ? static_cast<int32>(CoverComp->GetCoverState()) : -1,
			Cover ? *Cover->GetName() : TEXT("none"),
			Cover ? static_cast<int32>(Cover->GetCoverType()) : -1,
			Cover ? Cover->CoverHeight : 0.0f,
			CoverComp ? CoverComp->GetCurrentSlot().Index : -1,
			M && M->IsCrouchingForCover() ? 1 : 0,
			M ? M->GetActorLocation().X : 0.0f, M ? M->GetActorLocation().Y : 0.0f));

	Check(SettleFrames > 0 && bSettleBody && IsLowReadyCoverBody(),
		TEXT("low cover plays the low-ready crouch body pose"),
		FString::Printf(TEXT("frames=%d bodyState=%s montage=%s playing=%d pos=%.2f/%.2f okAll=%d%s"),
			SettleFrames, M ? *M->GetBodyAnimationStateName() : TEXT("none"),
			M ? *M->GetActiveBodyAnimationName() : TEXT("none"),
			M && M->IsBodyAnimationPlaying() ? 1 : 0,
			M ? M->GetBodyAnimationPosition() : 0.0f, M ? M->GetBodyAnimationLength() : 0.0f,
			bSettleBody ? 1 : 0,
			FirstSettleIssue.IsEmpty() ? TEXT("") : *FString::Printf(TEXT("; first issue: %s"), *FirstSettleIssue)));

	const bool bInHand = Weapon && Weapon->IsWeaponHeldInHand();
	const bool bAttachedToMount = Weapon && Weapon->GetRootComponent() && M && M->GetMesh()
		&& Weapon->GetRootComponent()->GetAttachParent() == M->GetMesh()
		&& Weapon->GetRootComponent()->GetAttachSocketName() == Weapon->GetWeaponMountBone();
	const float HandGap = (bInHand && M && M->GetMesh() && M->GetMesh()->GetBoneIndex(Weapon->GetWeaponMountBone()) != INDEX_NONE)
		? FVector::Dist(Weapon->GetWeaponGripLocation(), M->GetMesh()->GetSocketLocation(Weapon->GetWeaponMountBone())) : 1000.0f;
	const bool bPose = Anim && Anim->GetCurrentPose() == ESRWeaponHeldPose::CoverCrouching;
	Check(SettleFrames > 0 && bSettleWeapon && bPose && bInHand && bAttachedToMount && HandGap < 8.0f,
		TEXT("low cover holds the low-ready rifle pose in the right hand"),
		FString::Printf(TEXT("frames=%d pose=%s inHand=%d mount=%s attachedToHand=%d handGap=%.2f okAll=%d"),
			SettleFrames, Anim ? *Anim->GetCurrentPoseName() : TEXT("none"), bInHand ? 1 : 0,
			Weapon ? *Weapon->GetWeaponMountBone().ToString() : TEXT("none"), bAttachedToMount ? 1 : 0, HandGap,
			bSettleWeapon ? 1 : 0));
}

void ASRStationLowCoverTest::Finish()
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
		UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[StationLowCoverTest] %s"), *Summary);
	}
	else
	{
		UE_LOG(LogAetherwakeEmpires, Error, TEXT("[StationLowCoverTest] %s"), *Summary);
	}
	TArray<FString> Lines;
	Lines.Add(SRBuildMarker());
	Lines.Append(Results);
	const FString ReportPath = FPaths::ProjectSavedDir() / TEXT("StationLowCoverReport.txt");
	FFileHelper::SaveStringToFile(FString::Join(Lines, TEXT("\n")) + TEXT("\n"), *ReportPath);
	UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[StationLowCoverTest] report written to %s"), *ReportPath);
	if (APlayerController* PC = GetPC())
	{
		UKismetSystemLibrary::QuitGame(this, PC, EQuitPreference::Quit, false);
	}
}

void ASRStationLowCoverTest::Tick(float DeltaSeconds)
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

	if (TotalTime > 45.0f)
	{
		Check(false, TEXT("station low-cover check completes"), TEXT("timeout after 45 s"));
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
				Check(false, TEXT("Bridge low-cover piece is low cover in the Bridge facing the room"), TEXT("the station generator spawned no cover actors"));
				Finish();
			}
			break;
		}
		if (!bWorldChecked)
		{
			bWorldChecked = true;
			SpawnLocation = Marine->GetActorLocation();
			SpawnYaw = PC->GetControlRotation().Yaw;
			const bool bPicked = PickBridgeLowCover();
			LogStep(TEXT("spawn"), FString::Printf(TEXT("PlayerStart=(%.1f, %.1f, %.1f) yaw=%.1f lowCover=%s stand=(%.0f,%.0f)"),
				SpawnLocation.X, SpawnLocation.Y, SpawnLocation.Z, SpawnYaw,
				LowCover.IsValid() ? *LowCover->GetName() : TEXT("none"), StandPoint.X, StandPoint.Y));
			if (!bPicked)
			{
				CheckLowCover();
				Finish();
				break;
			}
			BeginPhase(EPhase::IdleSettle, 0.4f);
		}
		break;
	}

	case EPhase::IdleSettle:
	{
		if (PhaseTime >= PhaseDuration)
		{
			BeginPhase(EPhase::WalkToStand, StationLowCoverWalkSeconds);
		}
		break;
	}

	case EPhase::WalkToStand:
	{
		if (!LowCover.IsValid())
		{
			Finish();
			break;
		}
		if (!bPhaseActed)
		{
			bPhaseActed = true;
			// Real W key: the Marine walks toward the stand point in front of the low-cover
			// face, steering with the control rotation.
			SetKey(EKeys::W, true);
		}
		const FVector Now = Marine->GetActorLocation();
		const FVector ToStand = (StandPoint - Now).GetSafeNormal2D();
		if (!ToStand.IsNearlyZero())
		{
			PC->SetControlRotation(FRotator(0.0f, ToStand.Rotation().Yaw, 0.0f));
		}
		WalkStandDist = FVector::Dist2D(Now, StandPoint);
		if (WalkStandDist <= StationLowCoverStandToleranceCm || PhaseTime >= PhaseDuration)
		{
			SetKey(EKeys::W, false);
			bStandReached = WalkStandDist <= StationLowCoverStandToleranceCm;
			WalkTravel = FVector::Dist2D(Now, SpawnLocation);
			LogStep(TEXT("walk to stand point"), FString::Printf(TEXT("walked=%.0f cm stand left=%.0f cm reached=%d"),
				WalkTravel, WalkStandDist, bStandReached ? 1 : 0));
			BeginPhase(EPhase::WalkToFace, StationLowCoverFaceWalkSeconds);
		}
		break;
	}

	case EPhase::WalkToFace:
	{
		if (!LowCover.IsValid())
		{
			Finish();
			break;
		}
		if (!bPhaseActed)
		{
			bPhaseActed = true;
			PC->SetControlRotation(FRotator(0.0f, (-LowCover->GetCoverNormal()).Rotation().Yaw, 0.0f));
			SetKey(EKeys::W, true);
		}
		const FVector FaceCentre = LowCover->GetCoverOrigin() + LowCover->GetCoverNormal() * LowCover->CoverDepth * 0.5f;
		const float FaceGap = FVector::DotProduct(Marine->GetActorLocation() - FaceCentre, LowCover->GetCoverNormal());
		if (FaceGap <= StationLowCoverStopGapCm || PhaseTime >= PhaseDuration)
		{
			SetKey(EKeys::W, false);
			WalkGap = FaceGap;
			WalkTravel = FVector::Dist2D(Marine->GetActorLocation(), SpawnLocation);
			bWalkReached = FaceGap <= StationLowCoverStopGapCm + 0.5f;
			LogStep(TEXT("walk to face"), FString::Printf(TEXT("walked=%.0f cm gap=%.0f cm reached=%d"),
				WalkTravel, WalkGap, bWalkReached ? 1 : 0));
			BeginPhase(EPhase::PressCover, 1.0f);
		}
		break;
	}

	case EPhase::PressCover:
	{
		if (!LowCover.IsValid())
		{
			Finish();
			break;
		}
		if (!bPhaseActed && PhaseTime >= 0.10f)
		{
			bPhaseActed = true;
			PC->SetControlRotation(FRotator(0.0f, (-LowCover->GetCoverNormal()).Rotation().Yaw, 0.0f));
			LogStep(TEXT("press cover"), FString::Printf(TEXT("keys=Space gap=%.0f cm"), WalkGap));
			TapKey(EKeys::SpaceBar);
		}
		if (PhaseTime >= PhaseDuration)
		{
			SettleFrames = 0;
			bSettleInCover = true;
			bSettleBody = true;
			bSettleWeapon = true;
			FirstSettleIssue.Reset();
			BeginPhase(EPhase::CoverSettle, 1.25f);
		}
		break;
	}

	case EPhase::CoverSettle:
	{
		const ASRCoverActor* Cover = LowCover.Get();
		const bool bIn = CoverComp && Cover && CoverComp->IsInCover() && CoverComp->GetCurrentCover() == Cover;
		const bool bCrouch = Marine->IsCrouchingForCover() && !Marine->IsRaisedCoverStanding();
		const bool bBody = IsLowReadyCoverBody();
		const bool bPose = Anim && Anim->GetCurrentPose() == ESRWeaponHeldPose::CoverCrouching;
		const bool bInHand = Weapon && Weapon->IsWeaponHeldInHand() && Weapon->GetRootComponent() && Marine->GetMesh()
			&& Weapon->GetRootComponent()->GetAttachParent() == Marine->GetMesh()
			&& Weapon->GetRootComponent()->GetAttachSocketName() == Weapon->GetWeaponMountBone();
		++SettleFrames;
		bSettleInCover = bSettleInCover && bIn && bCrouch;
		bSettleBody = bSettleBody && bBody;
		bSettleWeapon = bSettleWeapon && bPose && bInHand;
		if ((!bIn || !bCrouch || !bBody || !bPose || !bInHand) && FirstSettleIssue.IsEmpty())
		{
			FirstSettleIssue = FString::Printf(TEXT("t=%.2fs inCover=%d crouching=%d body=%d pose=%s inHand=%d"),
				PhaseTime, bIn ? 1 : 0, bCrouch ? 1 : 0, bBody ? 1 : 0,
				Anim ? *Anim->GetCurrentPoseName() : TEXT("none"), bInHand ? 1 : 0);
		}
		if (PhaseTime >= PhaseDuration)
		{
			if (GEngine && GEngine->GameViewport && GetPC())
			{
				// Hold the settled crouch: save pose frames from the play camera, the side and
				// the front of the low-cover piece before the report.
				Phase = EPhase::Capture;
				PhaseTime = 0.0f;
				CaptureIndex = 0;
				CapturedFrames = 0;
				bCaptureSetup = false;
				bShotRequested = false;
			}
			else
			{
				CheckLowCover();
				Finish();
			}
		}
		break;
	}

	case EPhase::Capture:
	{
		APlayerController* CapturePC = GetPC();
		if (!CapturePC || !Marine.IsValid() || !LowCover.IsValid())
		{
			CheckLowCover();
			Finish();
			break;
		}
		if (CaptureIndex >= StationLowCoverShotCount)
		{
			CapturePC->SetViewTarget(Marine.Get());
			if (CaptureLight)
			{
				CaptureLight->SetVisibility(false);
			}
			Check(CapturedFrames == StationLowCoverShotCount, TEXT("low cover pose frames were saved"),
				FString::Printf(TEXT("saved=%d/%d StationLowCover_Play/Side/Back.png"), CapturedFrames, StationLowCoverShotCount));
			CheckLowCover();
			Finish();
			break;
		}
		const FString ShotFile = ShotPath(StationLowCoverShotNames[CaptureIndex]);
		if (!bCaptureSetup)
		{
			bCaptureSetup = true;
			bShotRequested = false;
			CaptureSetupTime = TotalTime;
			SetupCaptureCamera(CapturePC, CaptureIndex);
			break;
		}
		if (!bShotRequested && TotalTime - CaptureSetupTime >= 0.35f)
		{
			bShotRequested = true;
			ShotRequestTime = TotalTime;
			if (!FScreenshotRequest::IsScreenshotRequested())
			{
				FScreenshotRequest::RequestScreenshot(ShotFile, false, false);
				UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[StationLowCoverTest] frame requested to %s"), *ShotFile);
			}
			break;
		}
		if (bShotRequested)
		{
			// A PNG lands a moment after the request clears, and the file can exist while it is
			// still empty. Count it only when it is on disk with a size, with a 3 s cap.
			const float SinceShot = TotalTime - ShotRequestTime;
			const bool bOnDisk = IFileManager::Get().FileExists(*ShotFile) && IFileManager::Get().FileSize(*ShotFile) > 0;
			const bool bDone = !FScreenshotRequest::IsScreenshotRequested() && bOnDisk && SinceShot >= 0.6f;
			if (bDone || SinceShot >= 3.0f)
			{
				CapturedFrames += bOnDisk ? 1 : 0;
				LogStep(TEXT("low cover frame"), FString::Printf(TEXT("file=%s bytes=%lld saved=%d/%d"),
					StationLowCoverShotNames[CaptureIndex], IFileManager::Get().FileSize(*ShotFile), CapturedFrames, StationLowCoverShotCount));
				++CaptureIndex;
				bCaptureSetup = false;
			}
		}
		break;
	}

	case EPhase::Finished:
	default:
		break;
	}
}
