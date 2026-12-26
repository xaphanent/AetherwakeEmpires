#include "Tests/SRStationVaultCheck.h"

#include "Tests/SRNetTestSwitch.h"
#include "Tests/SRTestInput.h"
#include "Tests/SRTestMarineCharacter.h"

#include "AetherwakeEmpires.h"
#include "Camera/CameraActor.h"
#include "Camera/CameraComponent.h"
#include "Components/CapsuleComponent.h"
#include "Components/PointLightComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Cover/SRCoverActor.h"
#include "Cover/SRCoverComponent.h"
#include "Cover/SRCoverTypes.h"
#include "Engine/GameViewportClient.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/PlayerController.h"
#include "HAL/FileManager.h"
#include "Kismet/GameplayStatics.h"
#include "Kismet/KismetSystemLibrary.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Player/SRMarineCharacter.h"
#include "Station/SRStationGenerator.h"
#include "Station/SRStationLayout.h"
#include "SRTunables.h"
#include "Station/SRStationTypes.h"
#include "UnrealClient.h"
#include "Weapons/SRWeaponBase.h"

namespace
{
	// The walk stops this far from the cover face, the same point the low-cover check uses:
	// inside the 130 cm cover probe range and with snap room left.
	constexpr float StationVaultStopGapCm = 112.0f;
	constexpr float StationVaultStandToleranceCm = 20.0f;
	constexpr float StationVaultWalkSeconds = 6.0f;
	constexpr float StationVaultFaceWalkSeconds = 2.5f;
	// A closed finger bends at its middle joint (between the second and third phalanx
	// segments) by at least this many degrees. A straight or spread finger stays near
	// 0-20 degrees; the closed grip in the vault clip measures 95-106 degrees on the four
	// fingers that wrap the rifle (see the station hand check).
	constexpr float StationVaultFingerClosedBendDeg = 80.0f;

	// Frames requested by the check: six while the vault clip plays (wide Start, Early,
	// Mid, Late and close hand frames EarlyClose, MidClose), then the landing frame. The
	// times are the earliest vault times for the shots. A shot goes in one tick after the
	// last frame is saved, where the tick delta is a normal frame (see IsFrameReady), so
	// the six frames land at about 0.05, 0.25, 0.36, 0.48, 0.59 and 0.71 s into the clip.
	struct FVaultFrame
	{
		float Time;
		const TCHAR* File;
		const TCHAR* Label;
		bool bClose;
	};
	constexpr int32 StationVaultLandingFrame = ASRStationVaultCheck::VaultShotCount;
	const FVaultFrame StationVaultFrames[StationVaultLandingFrame + 1] = {
		{ 0.05f, TEXT("StationVault_Start.png"), TEXT("Start"), false },
		{ 0.22f, TEXT("StationVault_Early.png"), TEXT("Early"), false },
		{ 0.30f, TEXT("StationVault_EarlyClose.png"), TEXT("EarlyClose"), true },
		{ 0.40f, TEXT("StationVault_Mid.png"), TEXT("Mid"), false },
		{ 0.50f, TEXT("StationVault_MidClose.png"), TEXT("MidClose"), true },
		{ 0.58f, TEXT("StationVault_Late.png"), TEXT("Late"), false },
		{ -1.0f, TEXT("StationVault_Landing.png"), TEXT("Landing"), false }
	};

	FString VaultStateName(ESRCoverState State)
	{
		switch (State)
		{
		case ESRCoverState::None: return TEXT("None");
		case ESRCoverState::Entering: return TEXT("Entering");
		case ESRCoverState::InCover: return TEXT("InCover");
		case ESRCoverState::Vaulting: return TEXT("Vaulting");
		case ESRCoverState::CoverToCover: return TEXT("CoverToCover");
		default: return TEXT("Unknown");
		}
	}

	const TCHAR* const SRVaultFingerBones[5] = { TEXT("thumb"), TEXT("index"), TEXT("middle"), TEXT("ring"), TEXT("pinky") };

	// Measures every finger from bone positions: the angle in degrees between the second
	// and third phalanx segment (joint 02). It does not use a rest-pose length, so it reads
	// the same on any skeleton. A missing bone stays at zero bend, which fails the check.
	void SRVaultMeasureGrip(const USkeletalMeshComponent* Mesh, const TCHAR* Side, float OutBend[5])
	{
		for (int32 Finger = 0; Finger < 5; ++Finger)
		{
			OutBend[Finger] = 0.0f;
		}
		if (!Mesh)
		{
			return;
		}
		const FTransform ToComponent = Mesh->GetComponentTransform().Inverse();
		auto ComponentPos = [Mesh, &ToComponent](const FName& Bone)
		{
			return ToComponent.TransformPosition(Mesh->GetBoneLocation(Bone, EBoneSpaces::WorldSpace));
		};
		for (int32 Finger = 0; Finger < 5; ++Finger)
		{
			const FName BaseBone(*FString::Printf(TEXT("%s_01_%s"), SRVaultFingerBones[Finger], Side));
			const FName MidBone(*FString::Printf(TEXT("%s_02_%s"), SRVaultFingerBones[Finger], Side));
			const FName TipBone(*FString::Printf(TEXT("%s_03_%s"), SRVaultFingerBones[Finger], Side));
			if (Mesh->GetBoneIndex(BaseBone) == INDEX_NONE || Mesh->GetBoneIndex(MidBone) == INDEX_NONE
				|| Mesh->GetBoneIndex(TipBone) == INDEX_NONE)
			{
				continue;
			}
			const FVector Base = ComponentPos(BaseBone);
			const FVector Mid = ComponentPos(MidBone);
			const FVector Tip = ComponentPos(TipBone);
			FVector Upper = Mid - Base;
			FVector Lower = Tip - Mid;
			if (!Upper.Normalize() || !Lower.Normalize())
			{
				continue;
			}
			OutBend[Finger] = FMath::RadiansToDegrees(FMath::Acos(FMath::Clamp(FVector::DotProduct(Upper, Lower), -1.0f, 1.0f)));
		}
	}

	FString SRVaultBendText(const float Bend[5])
	{
		FString Text;
		const TCHAR* const Labels[5] = { TEXT("t"), TEXT("i"), TEXT("m"), TEXT("r"), TEXT("p") };
		for (int32 Finger = 0; Finger < 5; ++Finger)
		{
			Text += FString::Printf(TEXT("%s%s=%.0f"), Finger ? TEXT(" ") : TEXT(""), Labels[Finger], Bend[Finger]);
		}
		return Text;
	}

	// Smallest bend of the four fingers that wrap the rifle (index, middle, ring, pinky).
	// The thumb lies along the side of the grip and is printed but not part of the limit.
	float SRVaultGripBend(const float Bend[5])
	{
		return FMath::Min(FMath::Min(Bend[1], Bend[2]), FMath::Min(Bend[3], Bend[4]));
	}
}

ASRStationVaultCheck::ASRStationVaultCheck()
{
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.TickInterval = 0.0f;
}

APlayerController* ASRStationVaultCheck::GetPC() const
{
	return Marine.IsValid() ? Cast<APlayerController>(Marine->GetController()) : nullptr;
}

void ASRStationVaultCheck::BeginPhase(EPhase NewPhase, float Duration)
{
	Phase = NewPhase;
	PhaseTime = 0.0f;
	PhaseDuration = Duration;
	bPhaseActed = false;
}

void ASRStationVaultCheck::SetKey(const FKey& Key, bool bDown)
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

void ASRStationVaultCheck::TapKey(const FKey& Key)
{
	SetKey(Key, true);
	if (DownKeys.Contains(Key))
	{
		PendingReleaseKey = Key;
		PendingReleaseTime = (GetWorld() ? GetWorld()->GetTimeSeconds() : 0.0f) + 0.08f;
	}
}

void ASRStationVaultCheck::ReleasePendingKey()
{
	if (PendingReleaseKey.IsValid())
	{
		SetKey(PendingReleaseKey, false);
		PendingReleaseKey = FKey();
	}
}

void ASRStationVaultCheck::ReleaseAllInput()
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

void ASRStationVaultCheck::Check(bool bCondition, const FString& Step, const FString& Detail)
{
	++Checks;
	const FString Line = FString::Printf(TEXT("%s  %-58s %s"), bCondition ? TEXT("PASS") : TEXT("FAIL"), *Step, *Detail);
	Results.Add(Line);
	if (bCondition)
	{
		UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[StationVaultCheck] %s"), *Line);
	}
	else
	{
		++Failures;
		UE_LOG(LogAetherwakeEmpires, Error, TEXT("[StationVaultCheck] %s"), *Line);
	}
}

void ASRStationVaultCheck::LogStep(const FString& Step, const FString& Detail)
{
	const FString Line = FString::Printf(TEXT("STEP  %5.2fs  %-26s %s"), TotalTime, *Step, *Detail);
	Results.Add(Line);
	UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[StationVaultCheck] %s"), *Line);
}

FString ASRStationVaultCheck::ShotPath(const FString& FileName) const
{
	return FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / FileName);
}

FVector ASRStationVaultCheck::HandLocation(const FName& Bone) const
{
	const USkeletalMeshComponent* Mesh = Marine.IsValid() ? Marine->GetMesh() : nullptr;
	if (!Mesh || Mesh->GetBoneIndex(Bone) == INDEX_NONE)
	{
		return Marine.IsValid() ? Marine->GetActorLocation() : FVector::ZeroVector;
	}
	return Mesh->GetBoneLocation(Bone, EBoneSpaces::WorldSpace);
}

bool ASRStationVaultCheck::PickBridgeLowCover()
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

	const float VaultLimit = M->GetVaultHeightLimit();
	TArray<ASRCoverActor*> Candidates;
	for (ASRCoverActor* Cover : Gen->GetCoverActors())
	{
		if (!IsValid(Cover) || Cover->GetCoverType() != ESRCoverType::Low
			|| !FSRCoverMath::IsVaultable(Cover->CoverHeight, VaultLimit))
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
	if (Candidates.Num() == 0)
	{
		PickNote = FString::Printf(TEXT("no low-cover piece in the Bridge is vaultable within %.0f cm"), VaultLimit);
		return false;
	}

	const UCapsuleComponent* Capsule = M->GetCapsuleComponent();
	const float Radius = Capsule ? Capsule->GetScaledCapsuleRadius() : 45.0f;
	const float HalfHeight = Capsule ? Capsule->GetScaledCapsuleHalfHeight() : 96.0f;
	FCollisionQueryParams Params(SCENE_QUERY_STAT(SRStationVaultPath), false, M);
	auto MakeStand = [this](const ASRCoverActor* Cover)
	{
		const FVector FaceCentre = Cover->GetCoverOrigin() + Cover->GetCoverNormal() * Cover->CoverDepth * 0.5f;
		const FVector Stand = FaceCentre + Cover->GetCoverNormal() * StationVaultStopGapCm;
		return FVector(Stand.X, Stand.Y, SpawnLocation.Z);
	};
	// The vault lands on the far side of the piece and the hand camera sits to the right of
	// the landing spot, so pick the nearest piece with an open straight path from the
	// PlayerStart and open floor on the far side, away from the room walls and other cover.
	const float SnapOffset = USRTunables::Get().CoverSnapOffset;
	auto RoomContains = [this](const FVector& P, float Margin)
	{
		return P.X >= BridgeMinX + Margin && P.X <= BridgeMaxX - Margin
			&& P.Y >= BridgeMinY + Margin && P.Y <= BridgeMaxY - Margin;
	};
	auto MakeLand = [&](const ASRCoverActor* Cover)
	{
		const FVector FarFace = Cover->GetCoverOrigin() - Cover->GetCoverNormal() * Cover->CoverDepth * 0.5f;
		const FVector Land = FarFace - Cover->GetCoverNormal() * (Radius + SnapOffset + 20.0f);
		return FVector(Land.X, Land.Y, SpawnLocation.Z);
	};
	for (ASRCoverActor* Cover : Candidates)
	{
		const FVector Stand = MakeStand(Cover);
		const FVector Land = MakeLand(Cover);
		const FVector Forward = -Cover->GetCoverNormal();
		const float LandYaw = Forward.Rotation().Yaw;
		const FVector LandRight(FMath::Cos(FMath::DegreesToRadians(LandYaw + 90.0f)), FMath::Sin(FMath::DegreesToRadians(LandYaw + 90.0f)), 0.0f);
		const FVector CamSpot = Land + LandRight * 95.0f;
		const bool bRoomOk = RoomContains(Land, 60.0f) && RoomContains(CamSpot, 30.0f);
		FHitResult Hit;
		const bool bPathOk = !World->SweepSingleByChannel(Hit, SpawnLocation, Stand, FQuat::Identity, ECC_Pawn,
			FCollisionShape::MakeCapsule(Radius, HalfHeight), Params);
		const bool bLandOk = !World->OverlapBlockingTestByChannel(Land, FQuat::Identity, ECC_Pawn,
			FCollisionShape::MakeCapsule(Radius, HalfHeight), Params);
		if (!bRoomOk || !bPathOk || !bLandOk)
		{
			continue;
		}
		LowCover = Cover;
		StandPoint = Stand;
		PickNote = FString::Printf(TEXT("first of %d Bridge low-cover pieces with a clear straight path and open floor on the far side"), Candidates.Num());
		return true;
	}
	LowCover = Candidates[0];
	StandPoint = MakeStand(Candidates[0]);
	PickNote = FString::Printf(TEXT("no clear straight path; using nearest of %d Bridge low-cover pieces"), Candidates.Num());
	return true;
}

UPointLightComponent* ASRStationVaultCheck::EnsureCaptureLight()
{
	if (!CaptureLight)
	{
		CaptureLight = NewObject<UPointLightComponent>(this, TEXT("StationVaultCaptureLight"));
		CaptureLight->SetMobility(EComponentMobility::Movable);
		CaptureLight->SetIntensityUnits(ELightUnits::Candelas);
		CaptureLight->SetAttenuationRadius(1500.0f);
		CaptureLight->SetSourceRadius(12.0f);
		CaptureLight->SetCastShadows(false);
		CaptureLight->RegisterComponent();
	}
	return CaptureLight;
}

FVector ASRStationVaultCheck::WideCameraPosition() const
{
	const FVector O = LowCover->GetCoverOrigin();
	const FVector N = LowCover->GetCoverNormal();
	const FVector Up = FVector::UpVector;
	return O + FVector::CrossProduct(N, Up) * 215.0f - N * 40.0f + Up * 200.0f;
}

void ASRStationVaultCheck::PlaceCaptureCamera(const FVector& Focus, const FVector& WantPos, float MinDist, float Fov, float LightRadius)
{
	UWorld* World = GetWorld();
	if (!World || !Marine.IsValid())
	{
		return;
	}
	if (!CaptureCamera)
	{
		FActorSpawnParameters Params;
		Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
		CaptureCamera = World->SpawnActor<ACameraActor>(ACameraActor::StaticClass(), Marine->GetActorTransform(), Params);
		if (APlayerController* PC = GetPC())
		{
			PC->SetViewTarget(CaptureCamera);
		}
	}
	const float WantDist = FVector::Dist(Focus, WantPos);
	if (!CaptureCamera || WantDist < KINDA_SMALL_NUMBER)
	{
		return;
	}
	// Pull the camera in front of any wall or cover between the focus and the wanted spot.
	const FVector CamDir = (WantPos - Focus) / WantDist;
	float CamDist = WantDist;
	FCollisionQueryParams Params(SCENE_QUERY_STAT(SRStationVaultCam), false, Marine.Get());
	if (const ASRWeaponBase* Weapon = Marine->GetEquippedWeapon())
	{
		Params.AddIgnoredActor(Weapon);
	}
	if (LowCover.IsValid())
	{
		Params.AddIgnoredActor(LowCover.Get());
	}
	FHitResult Hit;
	if (World->LineTraceSingleByChannel(Hit, Focus + CamDir * MinDist, WantPos, ECC_Visibility, Params))
	{
		CamDist = FMath::Clamp(FVector::Dist(Focus, Hit.Location) * 0.85f, MinDist, WantDist);
	}
	const FVector CamPos = Focus + CamDir * CamDist;
	CaptureCamera->SetActorLocationAndRotation(CamPos, (Focus - CamPos).Rotation());
	CaptureCamera->GetCameraComponent()->SetFieldOfView(Fov);
	if (UPointLightComponent* Light = EnsureCaptureLight())
	{
		Light->SetWorldLocation(CamPos + FVector(0.0f, 0.0f, 6.0f));
		Light->SetAttenuationRadius(LightRadius);
		Light->SetIntensity(0.0007f * CamDist * CamDist);
		Light->SetVisibility(true);
	}
}

void ASRStationVaultCheck::PlaceWideCamera()
{
	if (!LowCover.IsValid())
	{
		return;
	}
	// One static camera on the right of the cover that holds the whole hand path of the
	// vault: the hands over the cover top, the hands in the air and the hands at the landing.
	const FVector O = LowCover->GetCoverOrigin();
	const FVector N = LowCover->GetCoverNormal();
	const FVector Focus = O - N * 30.0f + FVector::UpVector * 195.0f;
	PlaceCaptureCamera(Focus, WideCameraPosition(), 110.0f, 80.0f, 700.0f);
}

void ASRStationVaultCheck::PlaceCloseupCamera(bool bInFlight)
{
	if (!LowCover.IsValid())
	{
		return;
	}
	// Close view of the hands on the rifle: the camera sits on the wide camera's line of
	// sight, 95 to 105 cm from the hand midpoint, so the cover and the room walls beside
	// the vault path stay out of the way. The focus follows the hands. In flight the hands
	// move up to 0.6 m in the 0.1 s a screenshot takes, so the camera follows them every
	// tick until the frame is written and uses a slightly wider lens.
	const FVector Focus = (HandLocation(TEXT("hand_r")) + HandLocation(TEXT("hand_l"))) * 0.5f;
	const float WantDist = bInFlight ? 105.0f : 95.0f;
	const FVector CamPos = Focus + (WideCameraPosition() - Focus).GetSafeNormal() * WantDist;
	PlaceCaptureCamera(Focus, CamPos, 35.0f, bInFlight ? 46.0f : 34.0f, 600.0f);
}

bool ASRStationVaultCheck::IsFrameReady() const
{
	// A screenshot stalls the game thread for about 0.1 s, and that stall lands on the
	// tick after the frame is written. Request a frame only on a tick with a normal frame
	// time, so the captured pose matches the hands the camera is aimed at.
	return !bPendingFrame && !FScreenshotRequest::IsScreenshotRequested()
		&& (LastSavedTime < 0.0f || TotalTime - LastSavedTime >= 0.01f);
}

bool ASRStationVaultCheck::RequestVaultFrame(int32 FrameIndex, bool bCloseup)
{
	if (!IsFrameReady() || !GEngine || !GEngine->GameViewport || !Marine.IsValid())
	{
		return false;
	}
	const FVaultFrame& Frame = StationVaultFrames[FrameIndex];
	const FString Path = ShotPath(Frame.File);
	IFileManager::Get().Delete(*Path, false, true, true);
	FScreenshotRequest::RequestScreenshot(Path, false, false);
	const ASRMarineCharacter* M = Marine.Get();
	const USRCoverComponent* CoverComp = M->GetCoverComponent();
	const float VaultElapsed = VaultArcStartTime >= 0.0f ? TotalTime - VaultArcStartTime : -1.0f;
	const FVector FocusDbg = (HandLocation(TEXT("hand_r")) + HandLocation(TEXT("hand_l"))) * 0.5f;
	const FVector CamDbg = CaptureCamera ? CaptureCamera->GetActorLocation() : FVector::ZeroVector;
	PendingShot = FrameIndex;
	bPendingFrame = true;
	bPendingCloseup = bCloseup;
	PendingTime = TotalTime;
	PendingDetail = FString::Printf(
		TEXT("%s vault=%.2fs state=%s clip=%s asset=%s pos=%.2fs rate=%.2f handGap=%.1f cm actor=(%.0f,%.0f,%.0f)yaw%.0f focus=(%.0f,%.0f,%.0f) cam=(%.0f,%.0f,%.0f)"),
		Frame.Label, VaultElapsed,
		CoverComp ? *VaultStateName(CoverComp->GetCoverState()) : TEXT("none"),
		*M->GetVaultAnimationClipName(), *M->GetVaultAnimationAssetName(),
		M->GetMesh() ? M->GetMesh()->GetPosition() : 0.0f, M->GetVaultAnimationPlayRate(),
		FVector::Dist(HandLocation(TEXT("hand_r")), HandLocation(TEXT("hand_l"))),
		M->GetActorLocation().X, M->GetActorLocation().Y, M->GetActorLocation().Z, M->GetActorRotation().Yaw,
		FocusDbg.X, FocusDbg.Y, FocusDbg.Z, CamDbg.X, CamDbg.Y, CamDbg.Z);
	LogStep(TEXT("sample"), FString::Printf(TEXT("%s %s"), Frame.File, *PendingDetail));
	return true;
}

void ASRStationVaultCheck::TickPendingFrame()
{
	if (!bPendingFrame)
	{
		return;
	}
	const float Waited = TotalTime - PendingTime;
	const TCHAR* const File = StationVaultFrames[PendingShot].File;
	const bool bRequestDone = !FScreenshotRequest::IsScreenshotRequested();
	const bool bExists = IFileManager::Get().FileExists(*ShotPath(File));
	if (!(bRequestDone && Waited >= 0.05f) && Waited <= 0.8f)
	{
		return;
	}
	Check(bExists, FString::Printf(TEXT("frame saved %s"), File), PendingDetail);
	bPendingFrame = false;
	bPendingCloseup = false;
	if (!bExists)
	{
		return;
	}
	LastSavedTime = TotalTime;
	if (PendingShot == StationVaultLandingFrame)
	{
		bLandingSaved = true;
		return;
	}
	bShotSaved[PendingShot] = true;
	++VaultFramesSaved;
}

FString ASRStationVaultCheck::VaultDetail() const
{
	const ASRMarineCharacter* M = Marine.Get();
	const USRCoverComponent* CoverComp = M ? M->GetCoverComponent() : nullptr;
	const float ArcSeen = (VaultArcEndTime >= 0.0f && VaultArcStartTime >= 0.0f) ? VaultArcEndTime - VaultArcStartTime : -1.0f;
	const float Played = (LastVaultPlayingTime >= 0.0f && VaultArcStartTime >= 0.0f) ? LastVaultPlayingTime - VaultArcStartTime : -1.0f;
	const float ArcEndGap = (VaultArcEndTime >= 0.0f && LastVaultPlayingTime >= 0.0f) ? VaultArcEndTime - LastVaultPlayingTime : -1.0f;
	const float StopDelay = (VaultStoppedTime >= 0.0f && VaultArcEndTime >= 0.0f) ? VaultStoppedTime - VaultArcEndTime : -1.0f;
	return FString::Printf(
		TEXT("clip=%s via=%s playCount=%d->%d rate=%.2f played=%.2fs arcSeen=%.2fs stopDelay=%.2fs arcEndGap=%.2fs arcEndGapLimit=%.2fs tickGap=%.2fs state=%s landedPastCover=%.0f cm ticks=%d minBend r[%s] l[%s]"),
		VaultClipName.IsEmpty() ? TEXT("none") : *VaultClipName,
		VaultAssetName.IsEmpty() ? TEXT("none") : *VaultAssetName,
		PlayCountBefore, M ? M->GetVaultAnimationPlayCount() : -1, M ? M->GetVaultAnimationPlayRate() : 0.0f,
		Played, ArcSeen, StopDelay, ArcEndGap, 0.25f + MaxVaultTickGap, MaxVaultTickGap,
		CoverComp ? *VaultStateName(CoverComp->GetCoverState()) : TEXT("none"),
		LandingGapPastCover, VaultTicks,
		*SRVaultBendText(VaultMinRightBend), *SRVaultBendText(VaultMinLeftBend));
}

void ASRStationVaultCheck::CheckVault()
{
	if (!Marine.IsValid())
	{
		return;
	}
	const ASRMarineCharacter* M = Marine.Get();
	const USRCoverComponent* CoverComp = M->GetCoverComponent();
	const int32 FinalPlayCount = M->GetVaultAnimationPlayCount();
	const bool bPlayingAfter = M->IsVaultAnimationPlaying();
	const float ArcSeen = (VaultArcEndTime >= 0.0f && VaultArcStartTime >= 0.0f) ? VaultArcEndTime - VaultArcStartTime : -1.0f;
	const float ArcEndGap = (VaultArcEndTime >= 0.0f && LastVaultPlayingTime >= 0.0f) ? VaultArcEndTime - LastVaultPlayingTime : -1.0f;
	const float StopDelay = (VaultStoppedTime >= 0.0f && VaultArcEndTime >= 0.0f) ? VaultStoppedTime - VaultArcEndTime : -1.0f;
	const FString Detail = VaultDetail();
	LogStep(TEXT("vault summary"), Detail);

	Check(bVaultStateSeen && PlayCountBefore >= 0 && FinalPlayCount == PlayCountBefore + 1
			&& bPlayedDuringVaultArc && VaultClipName == TEXT("AS_Vault"),
		TEXT("vault plays AS_Vault once for the vault"), Detail);
	// The clip stop is seen on a tick, so the measured gap carries one tick interval of
	// sampling error: each screenshot stalls the game thread by about 0.1 s.
	Check(bVaultEnded && VaultArcEndTime >= 0.0f && !bPlayingAfter
			&& ArcSeen > 0.6f && ArcSeen < 1.15f
			&& ArcEndGap >= -0.05f && ArcEndGap <= 0.25f + MaxVaultTickGap
			&& StopDelay >= -0.25f && StopDelay <= 0.15f,
		TEXT("vault clip plays for its length and stops at the landing"), Detail);
	Check(bLandingSampled && LandingGapPastCover > 0.0f && !M->IsCrouchingForCover()
			&& (!CoverComp || CoverComp->GetCoverState() != ESRCoverState::Vaulting),
		TEXT("vault carries the Marine past the cover"), Detail);

	Check(VaultTicks > 0 && SRVaultGripBend(VaultMinRightBend) >= StationVaultFingerClosedBendDeg,
		TEXT("right trigger hand fingers stay closed in the live vault clip"),
		FString::Printf(TEXT("min finger bend %s limit>=%.0f deg ticks=%d handGap=%.1f cm"),
			*SRVaultBendText(VaultMinRightBend), StationVaultFingerClosedBendDeg, VaultTicks,
			FVector::Dist(HandLocation(TEXT("hand_r")), HandLocation(TEXT("hand_l")))));
	Check(VaultTicks > 0 && SRVaultGripBend(VaultMinLeftBend) >= StationVaultFingerClosedBendDeg,
		TEXT("left support hand fingers stay closed in the live vault clip"),
		FString::Printf(TEXT("min finger bend %s limit>=%.0f deg ticks=%d"),
			*SRVaultBendText(VaultMinLeftBend), StationVaultFingerClosedBendDeg, VaultTicks));

	Check(VaultFramesSaved == VaultShotCount,
		TEXT("frames of the hands saved during the vault"),
		FString::Printf(TEXT("saved=%d/%d start=%d early=%d earlyClose=%d mid=%d midClose=%d late=%d"), VaultFramesSaved, VaultShotCount,
			bShotSaved[0] ? 1 : 0, bShotSaved[1] ? 1 : 0, bShotSaved[2] ? 1 : 0, bShotSaved[3] ? 1 : 0,
			bShotSaved[4] ? 1 : 0, bShotSaved[5] ? 1 : 0));
	Check(bLandingSaved && !bPlayingAfter, TEXT("landing frame saved after the vault"),
		FString::Printf(TEXT("landingFrame=%d playingAfter=%d idleBend r[%s] l[%s] landingBend r[%s] l[%s]"),
			bLandingSaved ? 1 : 0, bPlayingAfter ? 1 : 0, *SRVaultBendText(IdleRightBend), *SRVaultBendText(IdleLeftBend),
			*SRVaultBendText(LandingRightBend), *SRVaultBendText(LandingLeftBend)));
}

void ASRStationVaultCheck::Finish()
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
		UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[StationVaultCheck] %s"), *Summary);
	}
	else
	{
		UE_LOG(LogAetherwakeEmpires, Error, TEXT("[StationVaultCheck] %s"), *Summary);
	}
	TArray<FString> Lines;
	Lines.Add(SRBuildMarker());
	Lines.Append(Results);
	const FString ReportPath = FPaths::ProjectSavedDir() / TEXT("StationVaultReport.txt");
	FFileHelper::SaveStringToFile(FString::Join(Lines, TEXT("\n")) + TEXT("\n"), *ReportPath);
	UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[StationVaultCheck] report written to %s"), *ReportPath);
	if (APlayerController* PC = GetPC())
	{
		UKismetSystemLibrary::QuitGame(this, PC, EQuitPreference::Quit, false);
	}
}

void ASRStationVaultCheck::Tick(float DeltaSeconds)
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

	if (TotalTime > 60.0f)
	{
		Check(false, TEXT("station vault check completes"), FString::Printf(TEXT("timeout after 60 s at phase %d"), static_cast<int32>(Phase)));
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
	const USkeletalMeshComponent* Mesh = Marine->GetMesh();

	// Track the vault clip and the hand closure from the vault key press to the landing.
	if (Phase == EPhase::PressVault || Phase == EPhase::VaultFlight || Phase == EPhase::LandingSettle)
	{
		const int32 SampledPlayCount = Marine->GetVaultAnimationPlayCount();
		const bool bSampledPlaying = Marine->IsVaultAnimationPlaying();
		const bool bSampledVaulting = CoverComp && CoverComp->GetCoverState() == ESRCoverState::Vaulting;
		if (SampledPlayCount > 0 && VaultAssetName.IsEmpty())
		{
			VaultAssetName = Marine->GetVaultAnimationAssetName();
			VaultClipName = Marine->GetVaultAnimationClipName();
		}
		if (bSampledVaulting)
		{
			bVaultStateSeen = true;
			if (!bVaultActive)
			{
				bVaultActive = true;
				VaultArcStartTime = TotalTime;
			}
			if (LastVaultTickTime >= 0.0f)
			{
				// Each screenshot stalls the game thread for about a tenth of a second, so the
				// tick spacing during the vault is the resolution of the timing measurements.
				MaxVaultTickGap = FMath::Max(MaxVaultTickGap, TotalTime - LastVaultTickTime);
			}
			LastVaultTickTime = TotalTime;
			if (bSampledPlaying)
			{
				bPlayedDuringVaultArc = true;
				LastVaultPlayingTime = TotalTime;
				// Finger bend of both hands on every tick while the vault clip plays, so the
				// check covers the whole clip and not only the frame instants. Ticks after the
				// clip has played its last frame do not show the clip pose and stay out.
				float RightBend[5], LeftBend[5];
				SRVaultMeasureGrip(Mesh, TEXT("r"), RightBend);
				SRVaultMeasureGrip(Mesh, TEXT("l"), LeftBend);
				for (int32 Finger = 0; Finger < 5; ++Finger)
				{
					VaultMinRightBend[Finger] = FMath::Min(VaultMinRightBend[Finger], RightBend[Finger]);
					VaultMinLeftBend[Finger] = FMath::Min(VaultMinLeftBend[Finger], LeftBend[Finger]);
				}
				++VaultTicks;
			}
		}
		else if (bVaultActive)
		{
			bVaultActive = false;
			VaultArcEndTime = TotalTime;
		}
		if (bPlayedDuringVaultArc && !bSampledPlaying && VaultStoppedTime < 0.0f)
		{
			VaultStoppedTime = TotalTime;
		}
		if (bVaultStateSeen && !bVaultActive)
		{
			bVaultEnded = true;
		}
	}
	// A pending close hand frame keeps its camera on the hands until the frame is written.
	if (bPendingFrame && bPendingCloseup && bVaultActive)
	{
		PlaceCloseupCamera(true);
	}
	TickPendingFrame();

	switch (Phase)
	{
	case EPhase::WaitForWorld:
	{
		if (Generator->GetCoverActors().Num() == 0 || Generator->GetBuiltParts().Num() == 0)
		{
			if (PhaseTime > 15.0f)
			{
				Check(false, TEXT("Bridge low-cover piece is vaultable for this loadout"), TEXT("the station generator spawned no cover actors"));
				Finish();
			}
			break;
		}
		if (!bWorldLogged)
		{
			bWorldLogged = true;
			SpawnLocation = Marine->GetActorLocation();
			SpawnYaw = PC->GetControlRotation().Yaw;
			Check(!Marine->IsA<ASRTestMarineCharacter>(), TEXT("Marine runs in normal play on the station"),
				FString::Printf(TEXT("pawn=%s parts=%d weapon=%s"), *Marine->GetName(), Generator->GetBuiltParts().Num(),
					Marine->GetEquippedWeapon() ? *Marine->GetEquippedWeapon()->GetName() : TEXT("none")));
			// Turn the helmet flashlight on with the normal key, as a player does on the dark
			// station, so the frames show the hands and the rifle in light.
			if (!Marine->IsFlashlightOn())
			{
				Marine->ToggleFlashlight();
			}
			SRVaultMeasureGrip(Mesh, TEXT("r"), IdleRightBend);
			SRVaultMeasureGrip(Mesh, TEXT("l"), IdleLeftBend);
			PlayCountBefore = Marine->GetVaultAnimationPlayCount();
			const bool bPicked = PickBridgeLowCover();
			LogStep(TEXT("spawn"), FString::Printf(TEXT("PlayerStart=(%.1f, %.1f, %.1f) yaw=%.1f flashlight=%d lowCover=%s stand=(%.0f,%.0f)"),
				SpawnLocation.X, SpawnLocation.Y, SpawnLocation.Z, SpawnYaw, Marine->IsFlashlightOn() ? 1 : 0,
				LowCover.IsValid() ? *LowCover->GetName() : TEXT("none"), StandPoint.X, StandPoint.Y));
			const ASRCoverActor* Cover = LowCover.Get();
			const bool bVaultable = bPicked && Cover && FSRCoverMath::IsVaultable(Cover->CoverHeight, Marine->GetVaultHeightLimit())
				&& Cover->GetCoverType() == ESRCoverType::Low;
			Check(bVaultable, TEXT("Bridge low-cover piece is vaultable for this loadout"),
				FString::Printf(TEXT("cover=%s pos=(%.0f,%.0f,%.0f) yaw=%.0f type=%d height=%.0f limit=%.0f cm bridgeRect=(%.0f..%.0f, %.0f..%.0f) pick=[%s]"),
					Cover ? *Cover->GetName() : TEXT("none"), Cover ? Cover->GetActorLocation().X : 0.0f,
					Cover ? Cover->GetActorLocation().Y : 0.0f, Cover ? Cover->GetActorLocation().Z : 0.0f,
					Cover ? Cover->GetActorRotation().Yaw : 0.0f,
					Cover ? static_cast<int32>(Cover->GetCoverType()) : -1, Cover ? Cover->CoverHeight : 0.0f,
					Marine->GetVaultHeightLimit(), BridgeMinX, BridgeMaxX, BridgeMinY, BridgeMaxY, *PickNote));
			if (!bVaultable)
			{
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
			BeginPhase(EPhase::WalkToStand, StationVaultWalkSeconds);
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
			// Real W key: the Marine walks toward the stand point in front of the cover face,
			// steering with the control rotation.
			SetKey(EKeys::W, true);
		}
		const FVector Now = Marine->GetActorLocation();
		const FVector ToStand = (StandPoint - Now).GetSafeNormal2D();
		if (!ToStand.IsNearlyZero())
		{
			PC->SetControlRotation(FRotator(0.0f, ToStand.Rotation().Yaw, 0.0f));
		}
		WalkStandDist = FVector::Dist2D(Now, StandPoint);
		if (WalkStandDist <= StationVaultStandToleranceCm || PhaseTime >= PhaseDuration)
		{
			SetKey(EKeys::W, false);
			bStandReached = WalkStandDist <= StationVaultStandToleranceCm;
			WalkTravel = FVector::Dist2D(Now, SpawnLocation);
			BeginPhase(EPhase::WalkToFace, StationVaultFaceWalkSeconds);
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
		if (FaceGap <= StationVaultStopGapCm || PhaseTime >= PhaseDuration)
		{
			SetKey(EKeys::W, false);
			WalkGap = FaceGap;
			WalkTravel = FVector::Dist2D(Marine->GetActorLocation(), SpawnLocation);
			bWalkReached = FaceGap <= StationVaultStopGapCm + 0.5f;
			LogStep(TEXT("walk to face"), FString::Printf(TEXT("walked=%.0f cm stand=%.0f cm gap=%.0f cm reached=%d"),
				WalkTravel, WalkStandDist, WalkGap, bWalkReached ? 1 : 0));
			Check(bStandReached && bWalkReached && WalkTravel > 150.0f,
				TEXT("Marine walks to the cover with the real W key"),
				FString::Printf(TEXT("walked=%.0f cm stand=%.0f cm (reached=%d) stopped %.0f cm from the cover face (reached=%d)"),
					WalkTravel, WalkStandDist, bStandReached ? 1 : 0, WalkGap, bWalkReached ? 1 : 0));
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
			BeginPhase(EPhase::CoverSettle, 1.25f);
		}
		break;
	}

	case EPhase::CoverSettle:
	{
		const ASRCoverActor* Cover = LowCover.Get();
		const bool bIn = CoverComp && Cover && CoverComp->IsInCover() && CoverComp->GetCurrentCover() == Cover;
		if (bIn && !bInCoverSeen)
		{
			bInCoverSeen = true;
			LogStep(TEXT("in cover"), FString::Printf(TEXT("cover=%s state=%s crouching=%d loc=(%.0f,%.0f)"),
				*Cover->GetName(), *VaultStateName(CoverComp->GetCoverState()),
				Marine->IsCrouchingForCover() ? 1 : 0, Marine->GetActorLocation().X, Marine->GetActorLocation().Y));
		}
		if (bIn)
		{
			++SettleFrames;
			if (PhaseTime > 0.35f && !bPendingFrame)
			{
				// Frame the hands before the vault key goes in, so the camera is ready for the
				// first vault frame.
				PlaceWideCamera();
				// One throwaway screenshot here warms up the screenshot path, so the first
				// vault frame does not lose a quarter second to the first-capture setup.
				if (!bWarmupRequested && !FScreenshotRequest::IsScreenshotRequested())
				{
					bWarmupRequested = true;
					FScreenshotRequest::RequestScreenshot(ShotPath(TEXT("StationVault_Warmup.png")), false, false);
				}
			}
			if (bWarmupRequested && !bWarmupDone && !FScreenshotRequest::IsScreenshotRequested())
			{
				bWarmupDone = true;
				IFileManager::Get().Delete(*ShotPath(TEXT("StationVault_Warmup.png")), false, true, true);
				LogStep(TEXT("warmup frame"), TEXT("screenshot path ready"));
			}
		}
		if (PhaseTime >= PhaseDuration)
		{
			Check(bInCoverSeen && SettleFrames > 0 && bIn,
				TEXT("Space enters the low-cover piece on the station"),
				FString::Printf(TEXT("inCover=%d state=%s cover=%s type=%d height=%.0f crouching=%d settleFrames=%d"),
					CoverComp && CoverComp->IsInCover() ? 1 : 0,
					CoverComp ? *VaultStateName(CoverComp->GetCoverState()) : TEXT("none"),
					Cover ? *Cover->GetName() : TEXT("none"),
					Cover ? static_cast<int32>(Cover->GetCoverType()) : -1, Cover ? Cover->CoverHeight : 0.0f,
					Marine->IsCrouchingForCover() ? 1 : 0, SettleFrames));
			if (!bIn || !CoverComp)
			{
				Finish();
				break;
			}
			BeginPhase(EPhase::PressVault, 1.2f);
		}
		break;
	}

	case EPhase::PressVault:
	{
		if (!bPhaseActed && PhaseTime >= 0.10f && (bWarmupDone || !bWarmupRequested))
		{
			bPhaseActed = true;
			PC->SetControlRotation(FRotator(0.0f, (-LowCover->GetCoverNormal()).Rotation().Yaw, 0.0f));
			LogStep(TEXT("press vault"), FString::Printf(TEXT("keys=Space (in cover) state=%s"), CoverComp ? *VaultStateName(CoverComp->GetCoverState()) : TEXT("none")));
			TapKey(EKeys::SpaceBar);
		}
		if (bVaultStateSeen && VaultArcStartTime >= 0.0f)
		{
			LogStep(TEXT("vault started"), FString::Printf(TEXT("play count=%d rate=%.2f clip=%s asset=%s"),
				Marine->GetVaultAnimationPlayCount(), Marine->GetVaultAnimationPlayRate(),
				*Marine->GetVaultAnimationClipName(), *Marine->GetVaultAnimationAssetName()));
			BeginPhase(EPhase::VaultFlight, 2.2f);
		}
		else if (PhaseTime >= PhaseDuration)
		{
			LogStep(TEXT("vault not started"), FString::Printf(TEXT("state=%s inCover=%d"), CoverComp ? *VaultStateName(CoverComp->GetCoverState()) : TEXT("none"),
				CoverComp && CoverComp->IsInCover() ? 1 : 0));
			CheckVault();
			Finish();
		}
		break;
	}

	case EPhase::VaultFlight:
	{
		const float VaultElapsed = VaultArcStartTime >= 0.0f ? TotalTime - VaultArcStartTime : 0.0f;
		if (bVaultActive && IsFrameReady())
		{
			// One shot at a time, in table order. The close hand frames follow the frame
			// before them, so the hands are large in the early and mid vault too.
			for (int32 Index = 0; Index < VaultShotCount; ++Index)
			{
				if (bShotRequested[Index] || VaultElapsed < StationVaultFrames[Index].Time)
				{
					continue;
				}
				const bool bClose = StationVaultFrames[Index].bClose;
				if (bClose)
				{
					PlaceCloseupCamera(true);
				}
				else
				{
					PlaceWideCamera();
				}
				bShotRequested[Index] = RequestVaultFrame(Index, bClose);
				break;
			}
		}
		const bool bArcOver = bVaultEnded && VaultArcEndTime >= 0.0f;
		if (bArcOver && PhaseTime > 0.2f)
		{
			LogStep(TEXT("vault ended"), FString::Printf(TEXT("state=%s after %.2f s, frames=%d/%d"),
				CoverComp ? *VaultStateName(CoverComp->GetCoverState()) : TEXT("none"),
				VaultArcEndTime - VaultArcStartTime, VaultFramesSaved, VaultShotCount));
			BeginPhase(EPhase::LandingSettle, 1.2f);
		}
		else if (PhaseTime >= PhaseDuration)
		{
			CheckVault();
			Finish();
		}
		break;
	}

	case EPhase::LandingSettle:
	{
		const float SinceEnd = VaultArcEndTime >= 0.0f ? TotalTime - VaultArcEndTime : -1.0f;
		if (!bLandingSampled && SinceEnd >= 0.25f)
		{
			bLandingSampled = true;
			SRVaultMeasureGrip(Mesh, TEXT("r"), LandingRightBend);
			SRVaultMeasureGrip(Mesh, TEXT("l"), LandingLeftBend);
			if (const ASRCoverActor* Cover = LowCover.Get())
			{
				const FVector FarFaceCentre = Cover->GetCoverOrigin() - Cover->GetCoverNormal() * Cover->CoverDepth * 0.5f;
				LandingGapPastCover = FVector::DotProduct(Marine->GetActorLocation() - FarFaceCentre, -Cover->GetCoverNormal());
			}
		}
		if (!bLandingRequested && SinceEnd >= 0.25f && IsFrameReady())
		{
			PlaceCloseupCamera(false);
			bLandingRequested = RequestVaultFrame(StationVaultLandingFrame, false);
		}
		const bool bDone = bLandingSaved && LastSavedTime >= 0.0f && TotalTime - LastSavedTime >= 0.30f;
		if (bDone || PhaseTime >= PhaseDuration)
		{
			CheckVault();
			Finish();
		}
		break;
	}

	case EPhase::Finished:
	default:
		break;
	}
}
