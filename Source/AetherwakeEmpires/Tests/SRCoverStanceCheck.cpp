#include "Tests/SRCoverStanceCheck.h"

#include "Tests/SRTestInput.h"
#include "Tests/SRTestMarineCharacter.h"

#include "AetherwakeEmpires.h"
#include "Camera/CameraComponent.h"
#include "Components/PointLightComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Cover/SRCoverActor.h"
#include "Cover/SRCoverComponent.h"
#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/Controller.h"
#include "GameFramework/PlayerController.h"
#include "Game/SRHUD.h"
#include "HAL/FileManager.h"
#include "Kismet/GameplayStatics.h"
#include "Kismet/KismetSystemLibrary.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Player/SRMarineCharacter.h"
#include "SRTunables.h"
#include "Weapons/SRWeaponAnimComponent.h"
#include "Weapons/SRWeaponBase.h"
#include "UnrealClient.h"

namespace
{
	const TCHAR* const CoverTags[2] = { TEXT("HighB"), TEXT("WallD") };
	const TCHAR* const CoverLabels[2] = { TEXT("Cover_High_B"), TEXT("Cover_Wall_D") };

	FBox SRCSWeaponBounds(const ASRWeaponBase* Weapon)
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

	float SRCSHandGap(const USkeletalMeshComponent* Mesh)
	{
		if (!Mesh || Mesh->GetBoneIndex(FName(TEXT("hand_r"))) == INDEX_NONE || Mesh->GetBoneIndex(FName(TEXT("hand_l"))) == INDEX_NONE)
		{
			return 0.0f;
		}
		const FVector R = Mesh->GetBoneLocation(FName(TEXT("hand_r")), EBoneSpaces::WorldSpace);
		const FVector L = Mesh->GetBoneLocation(FName(TEXT("hand_l")), EBoneSpaces::WorldSpace);
		return static_cast<float>(FVector::Dist(R, L));
	}

	// Gap between two boxes: zero when they overlap or touch, positive otherwise.
	float SRCSBoxGap(const FBox& A, const FBox& B, bool& bOutOverlap)
	{
		const float DX = FMath::Max(0.0f, FMath::Max(static_cast<float>(B.Min.X - A.Max.X), static_cast<float>(A.Min.X - B.Max.X)));
		const float DY = FMath::Max(0.0f, FMath::Max(static_cast<float>(B.Min.Y - A.Max.Y), static_cast<float>(A.Min.Y - B.Max.Y)));
		const float DZ = FMath::Max(0.0f, FMath::Max(static_cast<float>(B.Min.Z - A.Max.Z), static_cast<float>(A.Min.Z - B.Max.Z)));
		bOutOverlap = B.Min.X < A.Max.X && A.Min.X < B.Max.X && B.Min.Y < A.Max.Y && A.Min.Y < B.Max.Y
			&& B.Min.Z < A.Max.Z && A.Min.Z < B.Max.Z;
		return static_cast<float>(FVector(DX, DY, DZ).Size());
	}

	FVector SRCSClosestOnBox(const FVector& P, const FBox& B)
	{
		return FVector(FMath::Clamp(P.X, B.Min.X, B.Max.X), FMath::Clamp(P.Y, B.Min.Y, B.Max.Y), FMath::Clamp(P.Z, B.Min.Z, B.Max.Z));
	}

	// True when the segment Start..End passes through the box.
	bool SRCSSegmentHitsBox(const FVector& Start, const FVector& End, const FBox& Box)
	{
		const FVector Dir = End - Start;
		float TMin = 0.0f;
		float TMax = 1.0f;
		for (int32 Axis = 0; Axis < 3; ++Axis)
		{
			const float S = Start[Axis];
			const float D = Dir[Axis];
			const float Lo = Box.Min[Axis];
			const float Hi = Box.Max[Axis];
			if (FMath::Abs(D) < 1e-4f)
			{
				if (S < Lo || S > Hi)
				{
					return false;
				}
				continue;
			}
			float T1 = (Lo - S) / D;
			float T2 = (Hi - S) / D;
			if (T1 > T2)
			{
				Swap(T1, T2);
			}
			TMin = FMath::Max(TMin, T1);
			TMax = FMath::Min(TMax, T2);
			if (TMin > TMax)
			{
				return false;
			}
		}
		return TMax >= 0.0f && TMin <= 1.0f;
	}

	void SRCSAddUnique(FString& List, const FString& Value)
	{
		if (!List.Contains(Value))
		{
			List += (List.IsEmpty() ? TEXT("") : TEXT(",")) + Value;
		}
	}
}

void ASRCoverStanceCheck::FSample::Reset()
{
	*this = FSample();
}

ASRCoverStanceCheck::ASRCoverStanceCheck()
{
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.TickInterval = 0.0f;
}

APlayerController* ASRCoverStanceCheck::GetPC() const
{
	return Marine.IsValid() ? Cast<APlayerController>(Marine->GetController()) : nullptr;
}

void ASRCoverStanceCheck::SetKey(const FKey& Key, bool bDown)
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

void ASRCoverStanceCheck::ReleaseAllInput()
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

ASRCoverActor* ASRCoverStanceCheck::FindCover(const TCHAR* LabelFragment) const
{
	if (!GetWorld())
	{
		return nullptr;
	}
	for (TActorIterator<ASRCoverActor> It(GetWorld()); It; ++It)
	{
		if (It->GetActorNameOrLabel().Contains(LabelFragment))
		{
			return *It;
		}
	}
	return nullptr;
}

ASRCoverActor* ASRCoverStanceCheck::CurrentCoverActor() const
{
	const USRCoverComponent* CoverComp = Marine.IsValid() ? Marine->GetCoverComponent() : nullptr;
	return CoverComp ? CoverComp->GetCurrentCover() : nullptr;
}

// The centre-top cover label the real player HUD drew on its last frame.
FString ASRCoverStanceCheck::HudLabel() const
{
	const APlayerController* PC = GetPC();
	const ASRHUD* HUD = PC ? Cast<ASRHUD>(PC->GetHUD()) : nullptr;
	const FString& Drawn = HUD ? HUD->GetDrawnCoverLabel() : FString();
	return Drawn.IsEmpty() ? FString(TEXT("none")) : Drawn;
}

void ASRCoverStanceCheck::PlaceCaptureLight()
{
	if (!Marine.IsValid())
	{
		return;
	}
	if (!CaptureLight)
	{
		CaptureLight = NewObject<UPointLightComponent>(this, TEXT("CoverStanceCaptureLight"));
		CaptureLight->SetMobility(EComponentMobility::Movable);
		CaptureLight->SetIntensityUnits(ELightUnits::Candelas);
		CaptureLight->SetAttenuationRadius(1800.0f);
		CaptureLight->SetSourceRadius(12.0f);
		CaptureLight->SetCastShadows(false);
		CaptureLight->RegisterComponent();
	}
	const FVector CamPos = Marine->GetCameraLocation();
	const FVector Focus = Marine->GetActorLocation() + FVector(0.0f, 0.0f, 60.0f);
	const float Dist = FVector::Dist(CamPos, Focus);
	CaptureLight->SetWorldLocation(CamPos + FVector(0.0f, 0.0f, 20.0f));
	CaptureLight->SetIntensity(0.012f * Dist * Dist);
}

void ASRCoverStanceCheck::ApplyCaptureExposure(bool bEnable)
{
	UCameraComponent* Cam = PlayerCamera.Get();
	if (!Cam)
	{
		return;
	}
	FPostProcessSettings& PostProcess = Cam->PostProcessSettings;
	if (bEnable)
	{
		if (!bExposureSaved)
		{
			bExposureSaved = true;
			bSavedMinOverride = PostProcess.bOverride_AutoExposureMinBrightness;
			bSavedMaxOverride = PostProcess.bOverride_AutoExposureMaxBrightness;
			SavedMinBrightness = PostProcess.AutoExposureMinBrightness;
			SavedMaxBrightness = PostProcess.AutoExposureMaxBrightness;
		}
		PostProcess.bOverride_AutoExposureMinBrightness = true;
		PostProcess.bOverride_AutoExposureMaxBrightness = true;
		PostProcess.AutoExposureMinBrightness = 6.3f;
		PostProcess.AutoExposureMaxBrightness = 6.3f;
		Cam->PostProcessBlendWeight = 1.0f;
	}
	else if (bExposureSaved)
	{
		PostProcess.bOverride_AutoExposureMinBrightness = bSavedMinOverride;
		PostProcess.bOverride_AutoExposureMaxBrightness = bSavedMaxOverride;
		PostProcess.AutoExposureMinBrightness = SavedMinBrightness;
		PostProcess.AutoExposureMaxBrightness = SavedMaxBrightness;
	}
}

FString ASRCoverStanceCheck::StanceDetail(ASRCoverActor* Cover) const
{
	if (!Marine.IsValid())
	{
		return TEXT("marine=missing");
	}
	const USRCoverComponent* CoverComp = Marine->GetCoverComponent();
	const ASRWeaponBase* Weapon = Marine->GetEquippedWeapon();
	const USRWeaponAnimComponent* Anim = Weapon ? Weapon->GetWeaponAnim() : nullptr;
	const FVector Loc = Marine->GetActorLocation();
	const FVector Cam = Marine->GetCameraLocation();
	const float CamDist = static_cast<float>(FVector::Dist(Cam, Loc + FVector(0.0f, 0.0f, 60.0f)));
	const float HandGap = SRCSHandGap(Marine->GetMesh());
	FString Text = FString::Printf(
		TEXT("cover=%s height=%.0f type=%d inCover=%d coverState=%d stance=%s montage=%s pose=%s aim=%d crouch=%d coverCrouch=%d lean=%.2f fireBlocked=%d label=\"%s\" handGap=%.1f cam=(%.0f,%.0f,%.0f) camDist=%.0f camFov=%.1f"),
		Cover ? *Cover->GetActorNameOrLabel() : TEXT("none"), Cover ? Cover->CoverHeight : 0.0f,
		Cover ? static_cast<int32>(Cover->GetCoverType()) : -1,
		Marine->IsInCover() ? 1 : 0, CoverComp ? static_cast<int32>(CoverComp->GetCoverState()) : -1,
		*Marine->GetBodyAnimationStateName(), *Marine->GetActiveBodyAnimationName(),
		Anim ? *Anim->GetCurrentPoseName() : TEXT("none"), Marine->IsAiming() ? 1 : 0, Marine->bIsCrouched ? 1 : 0,
		Marine->IsCrouchingForCover() ? 1 : 0, CoverComp ? CoverComp->GetLeanAmount() : 0.0f,
		Marine->IsTallCoverFiringBlocked() ? 1 : 0, *HudLabel(), HandGap, Cam.X, Cam.Y, Cam.Z, CamDist, Marine->GetCameraFov());
	return Text;
}

void ASRCoverStanceCheck::Sample(ASRCoverActor* Cover, FSample& Out)
{
	if (!Marine.IsValid() || !Cover)
	{
		return;
	}
	const ASRWeaponBase* Weapon = Marine->GetEquippedWeapon();
	const FBox WpnBox = SRCSWeaponBounds(Weapon);
	const FBox CoverBox = Cover->CoverMesh ? Cover->CoverMesh->Bounds.GetBox() : FBox(ForceInit);
	const FVector Normal = Cover->GetCoverNormal();
	const FVector Origin = Cover->GetCoverOrigin();
	const FVector FaceCentre = Origin + Normal * (Cover->CoverDepth * 0.5f);
	const float CoverTopZ = static_cast<float>(Origin.Z) + Cover->CoverHeight;
	bool bOverlap = false;
	const float Gap = (WpnBox.IsValid && CoverBox.IsValid) ? SRCSBoxGap(WpnBox, CoverBox, bOverlap) : -1.0f;
	Out.bWpnOverlap |= bOverlap;
	Out.MinWpnGap = FMath::Min(Out.MinWpnGap, Gap);
	Out.MaxWpnGap = FMath::Max(Out.MaxWpnGap, Gap);
	float MinFace = 1000.0f;
	if (WpnBox.IsValid)
	{
		for (int32 Corner = 0; Corner < 8; ++Corner)
		{
			const FVector Point((Corner & 1) ? WpnBox.Max.X : WpnBox.Min.X, (Corner & 2) ? WpnBox.Max.Y : WpnBox.Min.Y,
				(Corner & 4) ? WpnBox.Max.Z : WpnBox.Min.Z);
			MinFace = FMath::Min(MinFace, static_cast<float>(FVector::DotProduct(Point - FaceCentre, Normal)));
		}
		const float TopClear = static_cast<float>(WpnBox.Min.Z) - CoverTopZ;
		Out.MinTop = FMath::Min(Out.MinTop, TopClear);
		Out.MaxTop = FMath::Max(Out.MaxTop, TopClear);
		Out.MinBoxTopClear = FMath::Min(Out.MinBoxTopClear, static_cast<float>(WpnBox.Max.Z) - CoverTopZ);
		Out.MinBoxCenterClear = FMath::Min(Out.MinBoxCenterClear, static_cast<float>(WpnBox.GetCenter().Z) - CoverTopZ);
	}
	Out.MinFace = FMath::Min(Out.MinFace, MinFace);
	Out.MaxFace = FMath::Max(Out.MaxFace, MinFace);
	Out.MinHandGap = FMath::Min(Out.MinHandGap, SRCSHandGap(Marine->GetMesh()));
	Out.MaxHandGap = FMath::Max(Out.MaxHandGap, SRCSHandGap(Marine->GetMesh()));

	// Player camera.
	const FVector Cam = Marine->GetCameraLocation();
	const FRotator CamRot = Marine->GetCameraRotation();
	const FVector Head = Marine->GetMesh() && Marine->GetMesh()->GetBoneIndex(FName(TEXT("head"))) != INDEX_NONE
		? Marine->GetMesh()->GetBoneLocation(FName(TEXT("head")), EBoneSpaces::WorldSpace)
		: Marine->GetActorLocation() + FVector(0.0f, 0.0f, 70.0f);
	const float CamDist = static_cast<float>(FVector::Dist(Cam, Marine->GetActorLocation() + FVector(0.0f, 0.0f, 60.0f)));
	const float CamClear = CoverBox.IsValid ? static_cast<float>(FVector::Dist(Cam, SRCSClosestOnBox(Cam, CoverBox))) : -1.0f;
	const float CamSide = static_cast<float>(FVector::DotProduct(Cam - FaceCentre, Normal));
	Out.MinCamDist = FMath::Min(Out.MinCamDist, CamDist);
	Out.MaxCamDist = FMath::Max(Out.MaxCamDist, CamDist);
	Out.MinCamClear = FMath::Min(Out.MinCamClear, CamClear);
	Out.MaxCamClear = FMath::Max(Out.MaxCamClear, CamClear);
	Out.MinCamHeight = FMath::Min(Out.MinCamHeight, static_cast<float>(Cam.Z));
	Out.MaxCamHeight = FMath::Max(Out.MaxCamHeight, static_cast<float>(Cam.Z));
	Out.MinFov = FMath::Min(Out.MinFov, Marine->GetCameraFov());
	Out.MaxFov = FMath::Max(Out.MaxFov, Marine->GetCameraFov());
	Out.bCamInside |= CoverBox.IsValid && CoverBox.ExpandBy(-2.0f).IsInsideOrOn(Cam);
	Out.bCamWrongSide |= CamSide <= 0.0f;
	Out.bCamBlocked |= CoverBox.IsValid && SRCSSegmentHitsBox(Cam, Head, CoverBox.ExpandBy(-2.0f));
	const FVector ToHead = (Head - Cam).GetSafeNormal();
	Out.MinCamLookCos = FMath::Min(Out.MinCamLookCos, static_cast<float>(FVector::DotProduct(CamRot.Vector(), ToHead)));

	Out.bCoverCrouching |= Marine->IsCrouchingForCover();
	Out.bCoverStanding |= !Marine->IsCrouchingForCover();
	Out.bAiming |= Marine->IsAiming();
	Out.bBlockedFire |= Marine->IsTallCoverFiringBlocked();
	const USRCoverComponent* CoverComp = Marine->GetCoverComponent();
	Out.bLeaning |= CoverComp && FMath::Abs(CoverComp->GetLeanAmount()) >= 0.6f;
	SRCSAddUnique(Out.States, Marine->GetBodyAnimationStateName());
	SRCSAddUnique(Out.Montages, Marine->GetActiveBodyAnimationName());
	SRCSAddUnique(Out.Poses, Weapon && Weapon->GetWeaponAnim() ? Weapon->GetWeaponAnim()->GetCurrentPoseName() : FString(TEXT("none")));
	SRCSAddUnique(Out.Labels, HudLabel());
	++Out.Count;
}

void ASRCoverStanceCheck::LogStep(const FString& Label, const FString& Detail)
{
	const FString Line = FString::Printf(TEXT("STEP  %5.2fs  %-22s %s"), TotalTime, *Label, *Detail);
	Results.Add(Line);
	UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[CoverStance] %s"), *Line);
}

void ASRCoverStanceCheck::Check(bool bCondition, const FString& Label, const FString& Detail)
{
	++Checks;
	if (!bCondition)
	{
		++Failures;
	}
	const FString Line = FString::Printf(TEXT("%s  %-46s %s"), bCondition ? TEXT("PASS") : TEXT("FAIL"), *Label, *Detail);
	Results.Add(Line);
	if (bCondition)
	{
		UE_LOG(LogAetherwakeEmpires, Log, TEXT("[CoverStance] %s"), *Line);
	}
	else
	{
		UE_LOG(LogAetherwakeEmpires, Error, TEXT("[CoverStance] %s"), *Line);
	}
}

void ASRCoverStanceCheck::RequestShot(const FString& FileName, const FString& Detail)
{
	bShotRequested = true;
	ShotRequestTime = TotalTime;
	ShotFile = FileName;
	PendingDetail = Detail;
	if (!GEngine || !GEngine->GameViewport)
	{
		return;
	}
	FScreenshotRequest::RequestScreenshot(FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / FileName), false, false);
	UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[CoverStance] frame requested at %.2f s to %s"), TotalTime, *FileName);
}

void ASRCoverStanceCheck::TickShot()
{
	if (!bShotRequested || FScreenshotRequest::IsScreenshotRequested())
	{
		return;
	}
	// The PNG lands a moment after the request clears. Wait up to 2 s for a written file so a
	// slow write never reads as a missing frame.
	const bool bFile = IFileManager::Get().FileSize(*FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / ShotFile)) > 0;
	if (!bFile && TotalTime - ShotRequestTime < 2.0f)
	{
		return;
	}
	bShotRequested = false;
	Check(bFile, FString::Printf(TEXT("frame saved %s"), *ShotFile), PendingDetail);
}

void ASRCoverStanceCheck::StartCover()
{
	ReleaseAllInput();
	ASRCoverActor* Cover = Covers[CoverIndex].Get();
	APlayerController* PC = GetPC();
	if (!Cover || !Marine.IsValid() || !PC)
	{
		Check(false, TEXT("cover found for the stance check"), FString::Printf(TEXT("index=%d marine=%d"), CoverIndex, Marine.IsValid() ? 1 : 0));
		NextCover();
		return;
	}
	// Stage the Marine on the floor 150 cm in front of the cover face, looking at it. From
	// here the approach, the cover key, the aim key and the exit key are real presses.
	const FVector Normal = Cover->GetCoverNormal();
	const FVector Stand = Cover->GetCoverOrigin() + Normal * 150.0f;
	const float Yaw = static_cast<float>((-Normal).Rotation().Yaw);
	Marine->SetActorLocationAndRotation(FVector(Stand.X, Stand.Y, 100.0f), FRotator(0.0f, Yaw, 0.0f), false, nullptr, ETeleportType::TeleportPhysics);
	if (UCharacterMovementComponent* Move = Marine->GetCharacterMovement())
	{
		Move->StopMovementImmediately();
		Move->SetMovementMode(MOVE_Walking);
	}
	PC->SetControlRotation(FRotator(0.0f, Yaw, 0.0f));
	SettleSamples.Reset();
	AimSamples.Reset();
	ShotCount = 0;
	bShotRequested = false;
	bSpaceDown = false;
	bExitTapDone = false;
	Step = EStep::Stage;
	StepTime = 0.0f;
	LogStep(TEXT("stage"), FString::Printf(TEXT("%s height=%.0f type=%d at (%.0f,%.0f,100) yaw %.0f, facing the cover; keys next: W + Space, then RMB, then Space to leave"),
		*Cover->GetActorNameOrLabel(), Cover->CoverHeight, static_cast<int32>(Cover->GetCoverType()), Stand.X, Stand.Y, Yaw));
}

void ASRCoverStanceCheck::NextCover()
{
	++CoverIndex;
	if (CoverIndex >= 2)
	{
		Finish();
		return;
	}
	StartCover();
}

void ASRCoverStanceCheck::Evaluate(const TCHAR* WindowName, ASRCoverActor* Cover, const FSample& S)
{
	const USRTunables& Settings = USRTunables::Get();
	const FString Tag = CoverTags[CoverIndex];
	const bool bSettle = FCString::Stricmp(WindowName, TEXT("settle")) == 0;
	const bool bAny = S.Count > 0;
	const float CoverTopZ = static_cast<float>(Cover->GetCoverOrigin().Z) + Cover->CoverHeight;
	const FString Detail = FString::Printf(
		TEXT("%s %s height=%.0f frames=%d stance=(covering=%d standing=%d states=%s montage=%s pose=%s aim=%d fireBlocked=%d lean=%d) label=\"%s\" weapon=(gap=%.1f..%.1f overlap=%d faceClear=%.1f..%.1f boxBottomVsRim=%.1f..%.1f boxMinTopVsRim=%.1f boxMinCenterVsRim=%.1f) handGap=%.1f..%.1f cam=(dist=%.0f..%.0f height=%.0f..%.0f clear=%.0f..%.0f fov=%.0f..%.0f inside=%d blocked=%d wrongSide=%d lookCos=%.2f)"),
		*Tag, WindowName, Cover->CoverHeight, S.Count, S.bCoverCrouching ? 1 : 0, S.bCoverStanding ? 1 : 0, *S.States, *S.Montages, *S.Poses,
		S.bAiming ? 1 : 0, S.bBlockedFire ? 1 : 0, S.bLeaning ? 1 : 0, *S.Labels, S.MinWpnGap, S.MaxWpnGap, S.bWpnOverlap ? 1 : 0,
		S.MinFace, S.MaxFace, S.MinTop, S.MaxTop, S.MinBoxTopClear, S.MinBoxCenterClear, S.MinHandGap, S.MaxHandGap, S.MinCamDist, S.MaxCamDist, S.MinCamHeight, S.MaxCamHeight,
		S.MinCamClear, S.MaxCamClear, S.MinFov, S.MaxFov, S.bCamInside ? 1 : 0, S.bCamBlocked ? 1 : 0, S.bCamWrongSide ? 1 : 0, S.MinCamLookCos);
	LogStep(TEXT("result"), Detail);

	const FString Prefix = FString::Printf(TEXT("%s %s"), *Tag, WindowName);
	// Stance: every cover piece, low cover or wall, is the low-ready crouch.
	Check(bAny && S.bCoverCrouching && !S.bCoverStanding && S.States == TEXT("CoverCrouching"),
		FString::Printf(TEXT("%s stance is the low-ready cover crouch"), *Prefix), Detail);
	// Cover label matches the stance.
	Check(S.Labels == TEXT("LOW COVER"),
		FString::Printf(TEXT("%s HUD cover label matches the stance"), *Prefix), Detail);
	// Two-hand hold at the weapon (reference only). The low-ready crouch clip holds the rifle
	// across the body, so the hands sit about 34 cm apart; the band catches a lost hand.
	Check(S.MinHandGap >= 11.0f && S.MaxHandGap <= 40.0f, FString::Printf(TEXT("%s hands stay on the rifle"), *Prefix), Detail);
	// Weapon stays clear of the cover mesh.
	// Clear of the cover mesh: no frame overlaps the cover box and every frame keeps at least
	// 1 cm between the rifle box and the cover mesh.
	const bool bClear = bAny && !S.bWpnOverlap && S.MinWpnGap >= 1.0f;
	Check(bClear, FString::Printf(TEXT("%s rifle box stays clear of the cover mesh (no overlap)"), *Prefix), Detail);
	// Wall: the low-ready weapon stays at least 5 cm behind the face plane and its top
	// at least 5 cm under the rim. No frame aims or fires over the top.
	Check(bAny && S.MinFace >= 5.0f && S.MaxTop <= -5.0f,
		FString::Printf(TEXT("%s rifle stays behind and below the wall"), *Prefix), Detail);
	// Player camera.
	const float ArmLo = bSettle ? Settings.CameraArmLength - 60.0f : Settings.AimCameraArmLength - 50.0f;
	const float ArmHi = bSettle ? Settings.CameraArmLength + 40.0f : Settings.AimCameraArmLength + 40.0f;
	const bool bFovOk = bSettle ? (S.MinFov >= Settings.BaseFov - 3.0f) : (S.MaxFov <= Settings.AimFov + 3.0f);
	const bool bCamOk = bAny && !S.bCamInside && !S.bCamBlocked && !S.bCamWrongSide && S.MinCamClear >= 25.0f
		&& S.MinCamDist >= ArmLo && S.MaxCamDist <= ArmHi && bFovOk && S.MinCamLookCos >= 0.85f;
	Check(bCamOk, FString::Printf(TEXT("%s player camera is clear of the cover and sees the Marine"), *Prefix), Detail);
	if (bSettle)
	{
		Check(!S.bAiming && S.bBlockedFire, FString::Printf(TEXT("%s rest state: aim off, fire blocked in cover"), *Prefix), Detail);
	}
	else
	{
		Check(S.bAiming && S.bBlockedFire && !S.bLeaning, FString::Printf(TEXT("%s aim key held in cover: lean stays 0, fire blocked"), *Prefix), Detail);
	}
}

void ASRCoverStanceCheck::Finish()
{
	bFinished = true;
	ReleaseAllInput();
	ApplyCaptureExposure(false);
	const FString Summary = FString::Printf(TEXT("RESULT: %s (%d checks, %d failed)"), Failures == 0 ? TEXT("PASS") : TEXT("FAIL"), Checks, Failures);
	Results.Add(Summary);
	UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[CoverStance] %s"), *Summary);
	const FString ReportPath = FPaths::ProjectSavedDir() / TEXT("CoverStanceReport.txt");
	FFileHelper::SaveStringToFile(FString::Join(Results, TEXT("\n")) + TEXT("\n"), *ReportPath);
	UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[CoverStance] report written to %s"), *ReportPath);
	if (APlayerController* PC = GetPC())
	{
		UKismetSystemLibrary::QuitGame(this, PC, EQuitPreference::Quit, false);
	}
}

void ASRCoverStanceCheck::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	if (bFinished)
	{
		return;
	}
	TotalTime += DeltaSeconds;
	StepTime += DeltaSeconds;
	if (TotalTime > 60.0f)
	{
		Check(false, TEXT("cover stance check timeout"), FString::Printf(TEXT("the sequence did not finish in 60 s (step %d cover %d)"), static_cast<int32>(Step), CoverIndex));
		Finish();
		return;
	}
	if (!Marine.IsValid())
	{
		Marine = Cast<ASRMarineCharacter>(UGameplayStatics::GetPlayerCharacter(this, 0));
	}
	APlayerController* PC = GetPC();
	if (!Marine.IsValid() || !PC || !Marine->GetEquippedWeapon())
	{
		if (TotalTime > 20.0f)
		{
			Check(false, TEXT("Marine, weapon and controller ready"), FString::Printf(TEXT("marine=%d controller=%d weapon=%d"), Marine.IsValid() ? 1 : 0, PC ? 1 : 0, Marine.IsValid() && Marine->GetEquippedWeapon() ? 1 : 0));
			Finish();
		}
		return;
	}
	if (!PlayerCamera.IsValid())
	{
		PlayerCamera = Marine->FindComponentByClass<UCameraComponent>();
	}
	if (!bWorldLogged)
	{
		bWorldLogged = true;
		Check(!Marine->IsA<ASRTestMarineCharacter>(), TEXT("Marine runs in normal play on the cover test map"),
			FString::Printf(TEXT("pawn=%s weapon=%s cam=%s fov=%.0f"), *Marine->GetName(), *Marine->GetEquippedWeapon()->GetName(),
				*Marine->GetCameraLocation().ToCompactString(), Marine->GetCameraFov()));
		Covers[0] = FindCover(CoverLabels[0]);
		Covers[1] = FindCover(CoverLabels[1]);
		for (int32 Index = 0; Index < 2; ++Index)
		{
			const ASRCoverActor* Cover = Covers[Index].Get();
			Check(Cover != nullptr, FString::Printf(TEXT("%s exists on the map"), CoverLabels[Index]),
				Cover ? FString::Printf(TEXT("origin=(%.0f,%.0f,%.0f) height=%.0f halfWidth=%.0f depth=%.0f type=%d normal=(%.0f,%.0f)"), Cover->GetCoverOrigin().X,
					Cover->GetCoverOrigin().Y, Cover->GetCoverOrigin().Z, Cover->CoverHeight, Cover->CoverHalfWidth, Cover->CoverDepth,
					static_cast<int32>(Cover->GetCoverType()), Cover->GetCoverNormal().X, Cover->GetCoverNormal().Y) : TEXT("missing"));
		}
		if (!Covers[0].IsValid() || !Covers[1].IsValid())
		{
			Finish();
			return;
		}
		ApplyCaptureExposure(true);
		StartCover();
	}
	ASRCoverActor* Cover = Covers[CoverIndex].Get();
	if (!Cover)
	{
		NextCover();
		return;
	}
	PlaceCaptureLight();
	TickShot();
	if (bSpaceDown && TotalTime >= SpaceReleaseTime)
	{
		SetKey(EKeys::SpaceBar, false);
		bSpaceDown = false;
	}
	if (bShotRequested)
	{
		return;
	}

	switch (Step)
	{
	case EStep::Stage:
		if (StepTime >= 0.45f)
		{
			Step = EStep::Approach;
			StepTime = 0.0f;
			SetKey(EKeys::W, true);
			LogStep(TEXT("approach"), FString::Printf(TEXT("%s keys=W then Space at 0.20 s"), CoverTags[CoverIndex]));
		}
		break;
	case EStep::Approach:
		if (!bSpaceDown && StepTime >= 0.20f && StepTime < 0.60f)
		{
			SetKey(EKeys::SpaceBar, true);
			bSpaceDown = true;
			SpaceReleaseTime = TotalTime + 0.07f;
			LogStep(TEXT("press cover"), FString::Printf(TEXT("%s keys=Space (W held) stance now: %s"), CoverTags[CoverIndex], *StanceDetail(Cover)));
		}
		if (StepTime >= 0.70f)
		{
			SetKey(EKeys::W, false);
			Step = EStep::EnterWait;
			StepTime = 0.0f;
		}
		break;
	case EStep::EnterWait:
		if (Marine->IsInCover() && CurrentCoverActor() == Cover)
		{
			LogStep(TEXT("in cover"), FString::Printf(TEXT("%s at %.2f s after the Space press: %s"), CoverTags[CoverIndex], StepTime, *StanceDetail(Cover)));
			SettleSamples.Reset();
			Step = EStep::Settle;
			StepTime = 0.0f;
			ShotCount = 0;
			NextShotTime = 0.45f;
		}
		else if (StepTime >= 2.5f)
		{
			Check(false, FString::Printf(TEXT("%s enters cover with W and Space"), CoverTags[CoverIndex]), StanceDetail(Cover));
			ReleaseAllInput();
			NextCover();
		}
		break;
	case EStep::Settle:
	{
		Sample(Cover, SettleSamples);
		if (!bShotRequested && ShotCount < 2 && StepTime >= NextShotTime)
		{
			RequestShot(FString::Printf(TEXT("CoverStance_%s_Settle_%02d.png"), CoverTags[CoverIndex], ShotCount + 1), StanceDetail(Cover));
			NextShotTime = StepTime + 0.55f;
			++ShotCount;
			break;
		}
		if (StepTime >= 2.2f)
		{
			Evaluate(TEXT("settle"), Cover, SettleSamples);
			SettleSamples.Reset();
			AimSamples.Reset();
			SetKey(EKeys::RightMouseButton, true);
			LogStep(TEXT("aim key"), FString::Printf(TEXT("%s keys=RMB"), CoverTags[CoverIndex]));
			Step = EStep::Aim;
			StepTime = 0.0f;
			ShotCount = 0;
			NextShotTime = 1.0f;
		}
		break;
	}
	case EStep::Aim:
	{
		// Skip the camera blend after the aim key, so the checks read the settled aim camera
		// (shorter arm, tighter FOV), not the frames on the way there.
		if (StepTime >= 0.6f)
		{
			Sample(Cover, AimSamples);
		}
		if (!bShotRequested && ShotCount < 1 && StepTime >= NextShotTime)
		{
			RequestShot(FString::Printf(TEXT("CoverStance_%s_Aim.png"), CoverTags[CoverIndex]), StanceDetail(Cover));
			++ShotCount;
			break;
		}
		if (StepTime >= 1.6f)
		{
			Evaluate(TEXT("aim"), Cover, AimSamples);
			AimSamples.Reset();
			SetKey(EKeys::RightMouseButton, false);
			Step = EStep::Exit;
			StepTime = 0.0f;
			bExitTapDone = false;
		}
		break;
	}
	case EStep::Exit:
		if (!bExitTapDone && StepTime >= 0.10f)
		{
			SetKey(EKeys::SpaceBar, true);
			bSpaceDown = true;
			SpaceReleaseTime = TotalTime + 0.07f;
			bExitTapDone = true;
			LogStep(TEXT("leave cover"), FString::Printf(TEXT("%s keys=Space"), CoverTags[CoverIndex]));
		}
		if (StepTime >= 1.0f)
		{
			const bool bLeft = !Marine->IsInCover() && !Marine->IsCrouchingForCover();
			Check(bLeft, FString::Printf(TEXT("%s leaves cover with Space and drops the cover stance"), CoverTags[CoverIndex]), StanceDetail(Cover));
			NextCover();
		}
		break;
	default:
		break;
	}
}
