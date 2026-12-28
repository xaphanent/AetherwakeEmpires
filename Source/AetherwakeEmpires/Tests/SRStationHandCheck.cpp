#include "Tests/SRStationHandCheck.h"

#include "Tests/SRTestInput.h"
#include "Tests/SRTestMarineCharacter.h"
#include "Tests/SRWeaponTorsoGap.h"
#include "Tests/SRWeaponHandContact.h"

#include "AI/SREnemyCharacter.h"
#include "AetherwakeEmpires.h"
#include "Animation/AnimMontage.h"
#include "Camera/CameraActor.h"
#include "Camera/CameraComponent.h"
#include "Components/PointLightComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Cover/SRCoverActor.h"
#include "Engine/DamageEvents.h"
#include "Engine/GameViewportClient.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/Controller.h"
#include "GameFramework/PlayerController.h"
#include "HAL/FileManager.h"
#include "Kismet/GameplayStatics.h"
#include "Kismet/KismetSystemLibrary.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Player/SRMarineCharacter.h"
#include "Rendering/SkeletalMeshLODRenderData.h"
#include "Rendering/SkeletalMeshRenderData.h"
#include "Rendering/SkinWeightVertexBuffer.h"
#include "Station/SRStationGenerator.h"
#include "Weapons/SRWeaponAnimComponent.h"
#include "Weapons/SRWeaponBase.h"
#include "UnrealClient.h"

namespace
{
	FTransform SRHandRefBoneComponentSpace(const FReferenceSkeleton& Ref, int32 BoneIndex)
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

	// Finger names in the order used by the per-finger arrays: thumb, index, middle, ring,
	// pinky.
	const TCHAR* const SRFingerBones[5] = { TEXT("thumb"), TEXT("index"), TEXT("middle"), TEXT("ring"), TEXT("pinky") };
	// A closed finger bends at its middle joint (between the second and third phalanx
	// segments) by at least this many degrees. A straight or spread finger stays near
	// 0-20 degrees; the closed grip in the Meshy clips measures 95-106 degrees on the four
	// fingers that wrap the weapon.
	const float SRFingerClosedBendDeg = 80.0f;

	struct FSRFingerGrip
	{
		// Angle in degrees between the second and third phalanx segment of each finger.
		float Bend[5] = {};
		// Wrist-to-fingertip length in the current pose and in the reference pose, in cm, and
		// their ratio. The ratio was the old single-finger "curl" value: it divides by a
		// rest-pose length, so it is printed for reference only and not used for a check.
		float DistCm[5] = {};
		float RestCm[5] = {};
		float Curl[5] = {};
	};

	// Measures every finger from bone positions. A missing bone stays at zero bend, which
	// fails the grip check.
	void SRHandMeasureGrip(const USkeletalMeshComponent* Mesh, const TCHAR* Side, FSRFingerGrip& Out)
	{
		Out = FSRFingerGrip();
		const USkeletalMesh* SkinnedMesh = Mesh ? Mesh->GetSkeletalMeshAsset() : nullptr;
		const FName WristBone(*FString::Printf(TEXT("hand_%s"), Side));
		if (!Mesh || !SkinnedMesh || Mesh->GetBoneIndex(WristBone) == INDEX_NONE)
		{
			return;
		}
		const FTransform ToComponent = Mesh->GetComponentTransform().Inverse();
		auto ComponentPos = [Mesh, &ToComponent](const FName& Bone)
		{
			return ToComponent.TransformPosition(Mesh->GetBoneLocation(Bone, EBoneSpaces::WorldSpace));
		};
		const FVector Wrist = ComponentPos(WristBone);
		const FReferenceSkeleton& Ref = SkinnedMesh->GetRefSkeleton();
		const int32 WristRefIndex = Ref.FindBoneIndex(WristBone);
		const FVector WristRest = WristRefIndex != INDEX_NONE
			? SRHandRefBoneComponentSpace(Ref, WristRefIndex).GetLocation() : Wrist;
		for (int32 Finger = 0; Finger < 5; ++Finger)
		{
			const FName BaseBone(*FString::Printf(TEXT("%s_01_%s"), SRFingerBones[Finger], Side));
			const FName MidBone(*FString::Printf(TEXT("%s_02_%s"), SRFingerBones[Finger], Side));
			const FName TipBone(*FString::Printf(TEXT("%s_03_%s"), SRFingerBones[Finger], Side));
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
			Out.Bend[Finger] = FMath::RadiansToDegrees(FMath::Acos(FMath::Clamp(FVector::DotProduct(Upper, Lower), -1.0f, 1.0f)));
			Out.DistCm[Finger] = FVector::Dist(Tip, Wrist);
			const int32 TipRefIndex = Ref.FindBoneIndex(TipBone);
			if (WristRefIndex != INDEX_NONE && TipRefIndex != INDEX_NONE)
			{
				Out.RestCm[Finger] = FVector::Dist(SRHandRefBoneComponentSpace(Ref, TipRefIndex).GetLocation(), WristRest);
				Out.Curl[Finger] = Out.RestCm[Finger] > KINDA_SMALL_NUMBER ? Out.DistCm[Finger] / Out.RestCm[Finger] : 10.0f;
			}
		}
	}

	FString SRFingerBendText(const float Bend[5])
	{
		FString Text;
		const TCHAR* const Labels[5] = { TEXT("t"), TEXT("i"), TEXT("m"), TEXT("r"), TEXT("p") };
		for (int32 Finger = 0; Finger < 5; ++Finger)
		{
			Text += FString::Printf(TEXT("%s%s=%.0f"), Finger ? TEXT(" ") : TEXT(""), Labels[Finger], Bend[Finger]);
		}
		return Text;
	}

	FString SRFingerMeasureText(const FSRFingerGrip& Grip)
	{
		FString Text;
		const TCHAR* const Labels[5] = { TEXT("t"), TEXT("i"), TEXT("m"), TEXT("r"), TEXT("p") };
		for (int32 Finger = 0; Finger < 5; ++Finger)
		{
			Text += FString::Printf(TEXT("%s%s %.1f cm tip-wrist, %.1f cm rest, ratio %.2f"),
				Finger ? TEXT("; ") : TEXT(""), Labels[Finger], Grip.DistCm[Finger], Grip.RestCm[Finger], Grip.Curl[Finger]);
		}
		return Text;
	}

	// Smallest bend of the four fingers that wrap the rifle (index, middle, ring, pinky).
	// The thumb lies along the side of the grip and its tip-to-wrist distance does not
	// shrink when it folds, so it is printed but not part of the pass limit.
	float SRHandGripBend(const float Bend[5])
	{
		return FMath::Min(FMath::Min(Bend[1], Bend[2]), FMath::Min(Bend[3], Bend[4]));
	}

	FBox SRHandCheckWeaponBounds(const ASRWeaponBase* Weapon)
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

ASRStationHandCheck::ASRStationHandCheck()
{
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.TickInterval = 0.0f;
}

APlayerController* ASRStationHandCheck::GetPC() const
{
	return Marine.IsValid() ? Cast<APlayerController>(Marine->GetController()) : nullptr;
}

void ASRStationHandCheck::SetKey(const FKey& Key, bool bDown)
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

void ASRStationHandCheck::ReleaseAllInput()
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

FVector ASRStationHandCheck::HandLocation(const FName& Bone) const
{
	const USkeletalMeshComponent* Mesh = Marine.IsValid() ? Marine->GetMesh() : nullptr;
	if (!Mesh || Mesh->GetBoneIndex(Bone) == INDEX_NONE)
	{
		return Marine.IsValid() ? Marine->GetActorLocation() : FVector::ZeroVector;
	}
	return Mesh->GetBoneLocation(Bone, EBoneSpaces::WorldSpace);
}

FString ASRStationHandCheck::ShotPath(const FString& FileName) const
{
	return FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / FileName);
}

void ASRStationHandCheck::LogStep(const FString& Step, const FString& Detail)
{
	const FString Line = FString::Printf(TEXT("STEP  %-34s %s"), *Step, *Detail);
	Results.Add(Line);
	UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[StationHandCheck] %s"), *Line);
}

void ASRStationHandCheck::Check(bool bCondition, const FString& Step, const FString& Detail)
{
	++Checks;
	if (!bCondition)
	{
		++Failures;
	}
	const FString Line = FString::Printf(TEXT("%s  %-46s %s"), bCondition ? TEXT("PASS") : TEXT("FAIL"), *Step, *Detail);
	Results.Add(Line);
	if (bCondition)
	{
		UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[StationHandCheck] %s"), *Line);
	}
	else
	{
		UE_LOG(LogAetherwakeEmpires, Error, TEXT("[StationHandCheck] %s"), *Line);
	}
}

void ASRStationHandCheck::ApplyMode(const FShotRow& Shot)
{
	APlayerController* PC = GetPC();
	if (!PC || !Marine.IsValid())
	{
		return;
	}
	ReleaseAllInput();
	SetKey(EKeys::RightMouseButton, Shot.bAim);
	SetKey(EKeys::W, Shot.bWalk);
	if (Shot.bFire)
	{
		const ASRWeaponBase* Weapon = Marine->GetEquippedWeapon();
		AmmoBeforeFire = Weapon ? Weapon->GetCurrentAmmo() : 0;
		bSampleFiring = false;
		FiredAtSample = 0;
	}
	SetKey(EKeys::LeftMouseButton, Shot.bFire);
	if (Shot.bWalk)
	{
		WalkStart = Marine->GetActorLocation();
		WalkDistance = 0.0f;
	}
	if (Shot.Cam == ECam::Play)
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
	PlaceCamera(Shot);
	if (CaptureCamera)
	{
		PC->SetViewTarget(CaptureCamera);
	}
}

UPointLightComponent* ASRStationHandCheck::EnsureCaptureLight()
{
	if (!CaptureLight)
	{
		CaptureLight = NewObject<UPointLightComponent>(this, TEXT("EnemyHandCaptureLight"));
		CaptureLight->SetMobility(EComponentMobility::Movable);
		CaptureLight->SetIntensityUnits(ELightUnits::Candelas);
		CaptureLight->SetAttenuationRadius(1500.0f);
		CaptureLight->SetSourceRadius(12.0f);
		CaptureLight->SetCastShadows(false);
		CaptureLight->RegisterComponent();
	}
	return CaptureLight;
}

void ASRStationHandCheck::PlaceCamera(const FShotRow& Shot)
{
	if (Shot.Cam == ECam::Play || !CaptureCamera || !Marine.IsValid())
	{
		return;
	}
	const FVector Forward = Marine->GetActorForwardVector();
	const FVector Right = Marine->GetActorRightVector();
	const FVector Up = Marine->GetActorUpVector();
	const FVector HandR = HandLocation(TEXT("hand_r"));
	FVector CamPos;
	FVector Target;
	float Fov = 42.0f;
	const FVector HandL = HandLocation(TEXT("hand_l"));
	if (Shot.Cam == ECam::TriggerFront)
	{
		// Right trigger hand from the right side, level with the box: the camera looks at the
		// back of the hand and the fingers that wrap around the rear of the rifle body. It sits
		// a little ahead of the hand so the shoulder and upper-arm armor behind the hand do not
		// sit between the camera and the hand.
		Target = HandR + Forward * 2.0f - Up * 2.0f;
		CamPos = HandR + Right * 84.0f + Forward * 34.0f + Up * 20.0f;
		Fov = 30.0f;
	}
	else if (Shot.Cam == ECam::SupportFront)
	{
		// Left support hand from the front-left.
		Target = HandL;
		CamPos = HandL + Forward * 48.0f - Right * 34.0f + Up * 10.0f;
		Fov = 28.0f;
	}
	else
	{
		// Upper body, rifle and both hands from the side or from the right-front.
		const FBox Bounds = SRHandCheckWeaponBounds(Marine->GetEquippedWeapon());
		const FVector Center = Bounds.IsValid ? Bounds.GetCenter() : HandR + Forward * 20.0f;
		Target = Center + Up * 8.0f;
		if (Shot.Cam == ECam::Side)
		{
			CamPos = Target + Right * 150.0f + Forward * 25.0f + Up * 30.0f;
		}
		else
		{
			CamPos = Target + Forward * 140.0f + Right * 70.0f + Up * 25.0f;
		}
		Fov = 38.0f;
	}
	CaptureCamera->SetActorLocationAndRotation(CamPos, (Target - CamPos).Rotation());
	CaptureCamera->GetCameraComponent()->SetFieldOfView(Fov);
	// Capture light for the hand closeups only (a camera flash stands in for a key light
	// on the side of the rifle that the helmet lamp does not reach).
	const bool bHandCloseup = Shot.Cam == ECam::TriggerFront || Shot.Cam == ECam::SupportFront;
	if (UPointLightComponent* Light = EnsureCaptureLight())
	{
		if (bHandCloseup)
		{
			const float Dist = FMath::Max(30.0f, static_cast<float>(FVector::Dist(CamPos, Target)));
			Light->SetWorldLocation(CamPos + FVector(0.0f, 0.0f, 6.0f));
			Light->SetAttenuationRadius(400.0f);
			Light->SetIntensity(0.0006f * Dist * Dist);
			Light->SetVisibility(true);
		}
		else
		{
			Light->SetVisibility(false);
		}
	}
}

void ASRStationHandCheck::RequestShot(const FString& FileName)
{
	bShotRequested = true;
	ShotFile = FileName;
	ShotRequestTime = TotalTime;
	if (!GEngine || !GEngine->GameViewport)
	{
		return;
	}
	FScreenshotRequest::RequestScreenshot(ShotPath(FileName), false, false);
	UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[StationHandCheck] frame requested at %.2f s to %s"),
		TotalTime, *ShotPath(FileName));
}

bool ASRStationHandCheck::ShotFinished() const
{
	return bShotRequested && !FScreenshotRequest::IsScreenshotRequested();
}

FString ASRStationHandCheck::SampleDetail(const FShotRow& Shot) const
{
	const ASRWeaponBase* Weapon = Marine.IsValid() ? Marine->GetEquippedWeapon() : nullptr;
	const USRWeaponAnimComponent* Anim = Weapon ? Weapon->GetWeaponAnim() : nullptr;
	const UAnimMontage* Montage = Marine.IsValid() ? Marine->GetActiveBodyAnimationMontage() : nullptr;
	const FVector HandR = HandLocation(TEXT("hand_r"));
	const FVector HandL = HandLocation(TEXT("hand_l"));
	const float HandGap = FVector::Dist(HandR, HandL);
	FSRFingerGrip RightGrip, LeftGrip;
	SRHandMeasureGrip(Marine.IsValid() ? Marine->GetMesh() : nullptr, TEXT("r"), RightGrip);
	SRHandMeasureGrip(Marine.IsValid() ? Marine->GetMesh() : nullptr, TEXT("l"), LeftGrip);
	const TCHAR* CamName = TEXT("play camera");
	switch (Shot.Cam)
	{
	case ECam::Play: CamName = TEXT("play camera"); break;
	case ECam::Side: CamName = TEXT("side view"); break;
	case ECam::FrontRight: CamName = TEXT("front-right view"); break;
	case ECam::TriggerFront: CamName = TEXT("trigger hand right-rear view"); break;
	case ECam::SupportFront: CamName = TEXT("support hand front-left view"); break;
	default: break;
	}
	return FString::Printf(
		TEXT("camera=\"%s\" pose=%s montage=%s family=%s aiming=%d firing=%d weapon=%s ammo=%d/%d fired=%d handGap=%.1f cm rBend[%s] lBend[%s] moved=%.0f cm"),
		CamName,
		Anim ? *Anim->GetCurrentPoseName() : TEXT("none"),
		Montage ? *Montage->GetName() : TEXT("none"),
		Marine.IsValid() ? *Marine->GetBodyAnimationFamilyName() : TEXT("none"),
		Marine.IsValid() && Marine->IsAiming() ? 1 : 0,
		Weapon && Weapon->IsFiring() ? 1 : 0,
		Weapon ? *Weapon->GetName() : TEXT("none"),
		Weapon ? Weapon->GetCurrentAmmo() : 0,
		Weapon ? Weapon->GetMagazineSize() : 0,
		Shot.bFire ? FMath::Max(0, AmmoBeforeFire - (Weapon ? Weapon->GetCurrentAmmo() : 0)) : 0,
		HandGap,
		*SRFingerBendText(RightGrip.Bend),
		*SRFingerBendText(LeftGrip.Bend),
		Shot.bWalk ? FVector::Dist2D(Marine->GetActorLocation(), WalkStart) : 0.0f);
}

void ASRStationHandCheck::SampleHandFingers(bool bFiring)
{
	const USkeletalMeshComponent* Mesh = Marine.IsValid() ? Marine->GetMesh() : nullptr;
	if (!Mesh)
	{
		return;
	}
	FSRFingerGrip RightGrip, LeftGrip;
	SRHandMeasureGrip(Mesh, TEXT("r"), RightGrip);
	SRHandMeasureGrip(Mesh, TEXT("l"), LeftGrip);
	if (!bHandMeasureLogged)
	{
		bHandMeasureLogged = true;
		LogStep(TEXT("finger measure"), FString::Printf(TEXT("right: %s | left: %s"), *SRFingerMeasureText(RightGrip), *SRFingerMeasureText(LeftGrip)));
	}
	for (int32 Finger = 0; Finger < 5; ++Finger)
	{
		MinFingerBend[0][Finger] = FMath::Min(MinFingerBend[0][Finger], RightGrip.Bend[Finger]);
		MinFingerBend[1][Finger] = FMath::Min(MinFingerBend[1][Finger], LeftGrip.Bend[Finger]);
		if (bFiring)
		{
			FireMinFingerBend[0][Finger] = FMath::Min(FireMinFingerBend[0][Finger], RightGrip.Bend[Finger]);
			FireMinFingerBend[1][Finger] = FMath::Min(FireMinFingerBend[1][Finger], LeftGrip.Bend[Finger]);
		}
	}
}

FString ASRStationHandCheck::EnemyHandDetail(const ASREnemyCharacter* Enemy) const
{
	if (!Enemy)
	{
		return TEXT("enemy=missing");
	}
	const USkeletalMeshComponent* Mesh = Enemy->GetEnemySkeletalMesh();
	const ASRWeaponBase* EnemyWeapon = Enemy->GetEnemyWeapon();
	const USkeletalMesh* Skinned = Mesh ? Mesh->GetSkeletalMeshAsset() : nullptr;
	const FVector HandR = (Mesh && Mesh->GetBoneIndex(FName(TEXT("hand_r"))) != INDEX_NONE)
		? Mesh->GetBoneLocation(FName(TEXT("hand_r")), EBoneSpaces::WorldSpace) : Enemy->GetActorLocation();
	const FVector HandL = (Mesh && Mesh->GetBoneIndex(FName(TEXT("hand_l"))) != INDEX_NONE)
		? Mesh->GetBoneLocation(FName(TEXT("hand_l")), EBoneSpaces::WorldSpace) : HandR;
	const float Radius = Mesh ? static_cast<float>(Mesh->Bounds.SphereRadius) : 0.0f;
	FSRFingerGrip RightGrip, LeftGrip;
	SRHandMeasureGrip(Mesh, TEXT("r"), RightGrip);
	SRHandMeasureGrip(Mesh, TEXT("l"), LeftGrip);
	return FString::Printf(TEXT("archetype=%d mesh=%s weapon=%s handGap=%.1f cm rBend[%s] lBend[%s] radius=%.0f"),
		static_cast<int32>(Enemy->GetEnemyArchetype()), Skinned ? *Skinned->GetName() : TEXT("none"),
		EnemyWeapon ? *EnemyWeapon->GetName() : TEXT("none"), FVector::Dist(HandR, HandL),
		*SRFingerBendText(RightGrip.Bend), *SRFingerBendText(LeftGrip.Bend), Radius);
}

void ASRStationHandCheck::PlaceEnemyCamera(ASREnemyCharacter* Enemy, int32 ViewIndex)
{
	if (!Enemy || !Marine.IsValid())
	{
		return;
	}
	APlayerController* PC = GetPC();
	if (!CaptureCamera)
	{
		FActorSpawnParameters Params;
		Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
		CaptureCamera = GetWorld()->SpawnActor<ACameraActor>(ACameraActor::StaticClass(),
			Enemy->GetActorTransform(), Params);
	}
	if (!CaptureCamera || !PC)
	{
		return;
	}
	const USkeletalMeshComponent* Mesh = Enemy->GetEnemySkeletalMesh();
	FVector Focus = Enemy->GetActorLocation() + FVector(0.0f, 0.0f, 115.0f);
	if (Mesh && Mesh->GetBoneIndex(FName(TEXT("hand_r"))) != INDEX_NONE)
	{
		const FVector HandR = Mesh->GetBoneLocation(FName(TEXT("hand_r")), EBoneSpaces::WorldSpace);
		const FVector HandL = Mesh->GetBoneIndex(FName(TEXT("hand_l"))) != INDEX_NONE
			? Mesh->GetBoneLocation(FName(TEXT("hand_l")), EBoneSpaces::WorldSpace) : HandR;
		Focus = (HandR + HandL) * 0.5f;
	}
	const FVector Forward = Enemy->GetActorForwardVector();
	const FVector Side = Enemy->GetActorRightVector();
	const float RigRadius = Mesh ? FMath::Max(100.0f, static_cast<float>(Mesh->Bounds.SphereRadius)) : 110.0f;
	EnsureCaptureLight();
	// Front-right three-quarter view (whole upper body), then a closer right-side view
	// from the weapon-hand side, where bulky shoulder armor does not hide the hands.
	const float Dist = ViewIndex == 0 ? FMath::Max(230.0f, RigRadius * 2.0f) : FMath::Max(150.0f, RigRadius * 1.35f);
	const FVector Offset = ViewIndex == 0
		? Forward * Dist + Side * (Dist * 0.24f) + FVector(0.0f, 0.0f, Dist * 0.13f)
		: Side * (Dist * 0.92f) + Forward * (Dist * 0.22f) + FVector(0.0f, 0.0f, Dist * 0.10f);
	const FVector CamPos = Focus + Offset;
	CaptureCamera->SetActorLocationAndRotation(CamPos, (Focus - CamPos).Rotation());
	UCameraComponent* Cam = CaptureCamera->GetCameraComponent();
	Cam->SetFieldOfView(ViewIndex == 0 ? 40.0f : 36.0f);
	// Fixed exposure for the closeup, matched to the camera light below so the dark
	// station and the eye adaptation do not wash out the frame.
	FPostProcessSettings& PostProcess = Cam->PostProcessSettings;
	PostProcess.bOverride_AutoExposureMinBrightness = true;
	PostProcess.bOverride_AutoExposureMaxBrightness = true;
	PostProcess.AutoExposureMinBrightness = 6.3f;
	PostProcess.AutoExposureMaxBrightness = 6.3f;
	Cam->PostProcessBlendWeight = 1.0f;
	// A flash-style light on the camera keeps the closeup lit like a camera flash.
	if (CaptureLight)
	{
		CaptureLight->SetWorldLocation(CamPos + FVector(0.0f, 0.0f, 28.0f));
		// Keep the light on the subject about the same at any camera distance (about 120 lux).
		CaptureLight->SetIntensity(0.012f * Dist * Dist);
	}
	PC->SetViewTarget(CaptureCamera);
}

void ASRStationHandCheck::TickEnemyPass(APlayerController* PC)
{
	static const TCHAR* const ArchetypeLabels[] = {
		TEXT("AlienRobot_Trooper"), TEXT("Pirate_Raider"), TEXT("AlienRobot_Marksman"), TEXT("Pirate_Gunner"),
		TEXT("AlienRobot_Drone"), TEXT("Pirate_Brute"), TEXT("AlienRobot_Heavy"), TEXT("Pirate_Captain"),
		TEXT("AlienRobot_MiniBoss"), TEXT("AlienRobot_Boss")
	};
	const int32 LabelCount = UE_ARRAY_COUNT(ArchetypeLabels);
	switch (EnemyState)
	{
	case 0:
	{
		// The Marine stays damageable while the ten T keys are pressed back to back. Each
		// T-spawned enemy waits 2.5 s before its first shot (spawn burst hold in normal play),
		// so the full set spawns and the Boss appears before any enemy fires.
		if (bEnemyKeyDown && TotalTime >= EnemyKeyReleaseTime)
		{
			SRTestInput::SendKey(PC, EKeys::T, false);
			bEnemyKeyDown = false;
			EnemyNextPressTime = TotalTime + 0.07f;
		}
		// A new press needs the release handled in an earlier tick, or the input action
		// does not see a new Started event.
		if (!bEnemyKeyDown && EnemyPressCount < SpawnPresses && PhaseTime >= 0.2f && TotalTime >= EnemyNextPressTime)
		{
			SRTestInput::SendKey(PC, EKeys::T, true);
			bEnemyKeyDown = true;
			EnemyKeyReleaseTime = TotalTime + 0.03f;
			EnemyLastPressTime = TotalTime;
			++EnemyPressCount;
			LogStep(TEXT("spawn key"), FString::Printf(TEXT("T press %d/%d"), EnemyPressCount, SpawnPresses));
		}
		if (EnemyPressCount >= SpawnPresses && !bEnemyKeyDown)
		{
			EnemyState = 1;
			PhaseTime = 0.0f;
		}
		break;
	}
	case 1:
{
		// Short settle for the last spawn; the Marine is still damageable during the check.
		if (PhaseTime < 0.5f)
		{
			break;
		}
		Enemies.Reset();
		TArray<int32> ArchetypeCounts;
		ArchetypeCounts.Init(0, LabelCount);
		for (TActorIterator<ASREnemyCharacter> It(GetWorld()); It; ++It)
		{
			Enemies.Add(*It);
			const int32 Archetype = static_cast<int32>(It->GetEnemyArchetype());
			if (Archetype >= 0 && Archetype < LabelCount)
			{
				++ArchetypeCounts[Archetype];
			}
		}
		Enemies.Sort([](const TWeakObjectPtr<ASREnemyCharacter>& A, const TWeakObjectPtr<ASREnemyCharacter>& B)
		{
			return A.IsValid() && B.IsValid()
				&& static_cast<int32>(A->GetEnemyArchetype()) < static_cast<int32>(B->GetEnemyArchetype());
		});
		int32 DistinctArchetypes = 0;
		for (const int32 Count : ArchetypeCounts)
		{
			DistinctArchetypes += Count > 0 ? 1 : 0;
		}
		const int32 ExpectedArchetypes = FMath::Min(SpawnPresses, LabelCount);
		const bool bBossSpawned = SpawnPresses < LabelCount
			|| ArchetypeCounts[static_cast<int32>(ESREnemyArchetype::AlienBoss)] > 0;
		const bool bMarineAlive = Marine.IsValid() && Marine->IsAlive();
		Check(Enemies.Num() == SpawnPresses && DistinctArchetypes == ExpectedArchetypes && bBossSpawned && bMarineAlive,
			TEXT("T key spawns the station enemies in normal play"),
			FString::Printf(TEXT("spawned=%d presses=%d archetypes=%d/%d boss=%d marineAlive=%d marineHealth=%.0f"),
				Enemies.Num(), SpawnPresses, DistinctArchetypes, ExpectedArchetypes,
				ArchetypeCounts[static_cast<int32>(ESREnemyArchetype::AlienBoss)],
				bMarineAlive ? 1 : 0, Marine.IsValid() ? Marine->GetHealth() : 0.0f));
		EnemySpawnHealth = Marine.IsValid() ? Marine->GetHealth() : 0.0f;
		const float SpawnMaxHealth = Marine.IsValid() ? Marine->GetMaxHealth() : 0.0f;
		Check(SpawnMaxHealth > 0.0f && EnemySpawnHealth >= SpawnMaxHealth - 0.01f,
			TEXT("Marine is at full health when the spawn check runs"),
			FString::Printf(TEXT("spawnHealth=%.0f maxHealth=%.0f"), EnemySpawnHealth, SpawnMaxHealth));
		for (const TWeakObjectPtr<ASREnemyCharacter>& EnemyPtr : Enemies)
		{
			if (const ASREnemyCharacter* Enemy = EnemyPtr.Get())
			{
				LogStep(TEXT("enemy"), FString::Printf(TEXT("%s %s"), *Enemy->GetName(), *EnemyHandDetail(Enemy)));
			}
		}
		EnemyIndex = 0;
		EnemyView = 0;
		EnemySettleTimer = 0.0f;
		bEnemyShotPending = false;
		bEnemyPoseFrozen = false;
		// Keep the Marine and the spawned enemies damageable until the 2.5 s first-shot
		// delay has passed, so the check proves the enemies still deal normal damage.
		EnemyFired.Init(0, Enemies.Num());
		EnemyFiredCount = 0;
		EnemyFirstShotDelay = 0.0f;
		EnemyLastShotDelay = 0.0f;
		EnemyFirstDamageDelay = 0.0f;
		EnemyState = Enemies.Num() > 0 ? 4 : 3;
		PhaseTime = 0.0f;
		break;
	}
	case 4:
	{
		const float Health = Marine.IsValid() ? Marine->GetHealth() : 0.0f;
		const float Delay = TotalTime - EnemyLastPressTime;
		const bool bMarineAlive = Marine.IsValid() && Marine->IsAlive();
		const bool bDamageSeen = Health < EnemySpawnHealth;
		if (bDamageSeen && EnemyFirstDamageDelay <= 0.0f)
		{
			EnemyFirstDamageDelay = Delay;
		}
		for (int32 FiredIndex = 0; FiredIndex < Enemies.Num(); ++FiredIndex)
		{
			const ASREnemyCharacter* Enemy = Enemies[FiredIndex].Get();
			if (Enemy && Enemy->GetShotsFired() > 0 && EnemyFired.IsValidIndex(FiredIndex) && EnemyFired[FiredIndex] == 0)
			{
				EnemyFired[FiredIndex] = 1;
				++EnemyFiredCount;
				if (EnemyFirstShotDelay <= 0.0f)
				{
					EnemyFirstShotDelay = Delay;
				}
				EnemyLastShotDelay = Delay;
				const int32 Archetype = static_cast<int32>(Enemy->GetEnemyArchetype());
				const TCHAR* Label = (Archetype >= 0 && Archetype < LabelCount) ? ArchetypeLabels[Archetype] : TEXT("Enemy");
				LogStep(TEXT("enemy shot"), FString::Printf(TEXT("%s %s firstShot=%.2f s shots=%d"),
					*Enemy->GetName(), Label, Delay, Enemy->GetShotsFired()));
			}
		}
		const bool bAllFired = Enemies.Num() > 0 && EnemyFiredCount == Enemies.Num();
		if (bAllFired || !bMarineAlive || Delay >= 5.0f)
		{
			const float Damage = bDamageSeen ? EnemySpawnHealth - Health : 0.0f;
			const float DamageDelay = EnemyFirstDamageDelay > 0.0f ? EnemyFirstDamageDelay : Delay;
			Check(bDamageSeen && bMarineAlive && DamageDelay >= 2.45f,
				TEXT("T-key spawned enemies deal damage after the 2.5 s first-shot delay"),
				FString::Printf(TEXT("delay=%.2f s spawnHealth=%.0f health=%.0f damage=%.0f marineAlive=%d"),
					DamageDelay, EnemySpawnHealth, Health, Damage, bMarineAlive ? 1 : 0));
			Check(Enemies.Num() == SpawnPresses && bAllFired && EnemyFirstShotDelay >= 2.45f,
				TEXT("every T-spawned enemy fires after the 2.5 s first-shot delay"),
				FString::Printf(TEXT("fired=%d/%d firstShot=%.2f s lastShot=%.2f s"),
					EnemyFiredCount, Enemies.Num(), EnemyFirstShotDelay, EnemyLastShotDelay));
			// Normal hit damage: enemy shot damage cut by the Marine's armor resistance.
			// All T-spawned enemies share the same difficulty attack damage.
			const float Resist = Marine.IsValid()
				? FMath::Clamp(Marine->GetLoadoutDamageResistance(), 0.0f, 0.95f) : 0.0f;
			const ASREnemyCharacter* SampleEnemy = nullptr;
			for (const TWeakObjectPtr<ASREnemyCharacter>& EnemyPtr : Enemies)
			{
				SampleEnemy = EnemyPtr.Get();
				if (SampleEnemy)
				{
					break;
				}
			}
			const float NormalHit = SampleEnemy
				? FMath::Max(0.0f, SampleEnemy->GetAttackDamage()) * (1.0f - Resist) : 0.0f;
			Check(bMarineAlive && NormalHit > 0.0f && Damage + 0.01f >= NormalHit,
				TEXT("Marine takes normal enemy hit damage after the delay"),
				FString::Printf(TEXT("damage=%.0f smallestHit=%.0f hitsAtLeast=%.1f armorResist=%.2f marineAlive=%d"),
					Damage, NormalHit, NormalHit > 0.0f ? Damage / NormalHit : 0.0f, Resist, bMarineAlive ? 1 : 0));
			EnemyShotsAtExtraPress.Reset();
			ExtraEnemies.Reset();
			EnemyCountAtExtraPress = Enemies.Num();
			EnemyExtraSpawned = 0;
			EnemyResumedShotsAfterExtra = 0;
			EnemyResumedDelayAfterExtra = 0.0f;
			EnemyExtraPressCount = 0;
			bExtraTPressStarted = false;
			bExtraTKeyDown = false;
			bExtraSpawnChecked = false;
			ExtraTReleaseTime = 0.0f;
			ExtraTNextPressTime = 0.0f;
			ExtraTPressTime = 0.0f;
			EnemyState = 5;
			PhaseTime = 0.0f;
		}
		break;
	}
	case 5:
	{
		// Repeated T presses after the full burst show the cap and hold rule: they add
		// no extra enemies and do not extend the first-shot hold of the ten enemies.
		constexpr int32 ExtraPresses = 3;
		if (!bExtraTPressStarted)
		{
			bExtraTPressStarted = true;
			for (const TWeakObjectPtr<ASREnemyCharacter>& EnemyPtr : Enemies)
			{
				const ASREnemyCharacter* Enemy = EnemyPtr.Get();
				EnemyShotsAtExtraPress.Add(Enemy ? Enemy->GetShotsFired() : 0);
			}
			LogStep(TEXT("spawn key"), FString::Printf(TEXT("%d extra T presses after %d-enemy burst"), ExtraPresses, EnemyCountAtExtraPress));
		}
		if (bExtraTKeyDown && TotalTime >= ExtraTReleaseTime)
		{
			SRTestInput::SendKey(PC, EKeys::T, false);
			bExtraTKeyDown = false;
			ExtraTNextPressTime = TotalTime + 0.07f;
		}
		if (!bExtraTKeyDown && EnemyExtraPressCount < ExtraPresses && TotalTime >= ExtraTNextPressTime)
		{
			SRTestInput::SendKey(PC, EKeys::T, true);
			bExtraTKeyDown = true;
			ExtraTReleaseTime = TotalTime + 0.03f;
			ExtraTPressTime = TotalTime;
			++EnemyExtraPressCount;
			LogStep(TEXT("spawn key"), FString::Printf(TEXT("extra T press %d/%d after burst"), EnemyExtraPressCount, ExtraPresses));
		}
		const float ExtraDelay = ExtraTPressTime > 0.0f ? TotalTime - ExtraTPressTime : 0.0f;
		if (!bExtraSpawnChecked && EnemyExtraPressCount == ExtraPresses && !bExtraTKeyDown && ExtraDelay >= 0.25f)
		{
			bExtraSpawnChecked = true;
			int32 WorldEnemyCount = 0;
			ExtraEnemies.Reset();
			for (TActorIterator<ASREnemyCharacter> It(GetWorld()); It; ++It)
			{
				++WorldEnemyCount;
				bool bWasInBurst = false;
				for (const TWeakObjectPtr<ASREnemyCharacter>& Entry : Enemies)
				{
					if (Entry.Get() == *It)
					{
						bWasInBurst = true;
						break;
					}
				}
				if (!bWasInBurst)
				{
					ExtraEnemies.Add(*It);
				}
			}
			EnemyExtraSpawned = FMath::Max(0, WorldEnemyCount - EnemyCountAtExtraPress);
			Check(EnemyCountAtExtraPress == SpawnPresses && EnemyExtraPressCount == ExtraPresses
				&& EnemyExtraSpawned == 0 && ExtraEnemies.Num() == 0,
				TEXT("repeated T presses after the full burst add no extra enemies"),
				FString::Printf(TEXT("spawned=%d->%d extra=%d presses=%d cap=%d"),
					EnemyCountAtExtraPress, WorldEnemyCount, EnemyExtraSpawned, EnemyExtraPressCount, SpawnPresses));
		}
		for (int32 ExtraIndex = 0; ExtraIndex < Enemies.Num(); ++ExtraIndex)
		{
			const ASREnemyCharacter* Enemy = Enemies[ExtraIndex].Get();
			if (Enemy && EnemyShotsAtExtraPress.IsValidIndex(ExtraIndex)
				&& Enemy->GetShotsFired() > EnemyShotsAtExtraPress[ExtraIndex])
			{
				if (EnemyResumedShotsAfterExtra == 0)
				{
					EnemyResumedDelayAfterExtra = ExtraDelay;
				}
				++EnemyResumedShotsAfterExtra;
				EnemyShotsAtExtraPress[ExtraIndex] = Enemy->GetShotsFired();
			}
		}
		const bool bExtraPressesDone = EnemyExtraPressCount == ExtraPresses && !bExtraTKeyDown;
		if (bExtraPressesDone && bExtraSpawnChecked
			&& (EnemyResumedShotsAfterExtra > 0 || ExtraDelay >= 2.45f))
		{
			Check(EnemyCountAtExtraPress == SpawnPresses && EnemyResumedShotsAfterExtra > 0
				&& EnemyResumedDelayAfterExtra < 2.45f,
				TEXT("repeated T presses after the full burst do not extend the enemy hold"),
				FString::Printf(TEXT("resumed=%d/%d firstShotAfterPress=%.2f s holdLimit=2.45 s"),
					EnemyResumedShotsAfterExtra, EnemyCountAtExtraPress, EnemyResumedDelayAfterExtra));
			// Capture aid starts after the hold check: the Marine stays damageable and
			// only the spawned enemies hold their fire while the hand frames are taken.
			for (const TWeakObjectPtr<ASREnemyCharacter>& EnemyPtr : Enemies)
			{
				if (ASREnemyCharacter* Enemy = EnemyPtr.Get())
				{
					Enemy->DelayAttack(60.0f);
				}
			}
			for (const TWeakObjectPtr<ASREnemyCharacter>& ExtraPtr : ExtraEnemies)
			{
				if (ASREnemyCharacter* Extra = ExtraPtr.Get())
				{
					Extra->DelayAttack(60.0f);
					Extra->SetActorHiddenInGame(true);
					if (ASRWeaponBase* ExtraWeapon = Extra->GetEnemyWeapon())
					{
						ExtraWeapon->SetActorHiddenInGame(true);
					}
				}
			}
			EnemyState = 2;
			PhaseTime = 0.0f;
		}
		break;
	}
	case 2:
	{
		if (EnemyIndex >= Enemies.Num())
		{
			EnemyState = 3;
			break;
		}
		ASREnemyCharacter* Enemy = Enemies[EnemyIndex].Get();
		if (!Enemy)
		{
			++EnemyIndex;
			EnemyView = 0;
			bEnemyShotPending = false;
			EnemySettleTimer = 0.0f;
			break;
		}
		// Capture aid: hide the other spawned enemies so they do not stand between the
		// camera and the target's hands. The target itself is not changed.
		for (int32 OtherIndex = 0; OtherIndex < Enemies.Num(); ++OtherIndex)
		{
			if (ASREnemyCharacter* Other = Enemies[OtherIndex].Get())
			{
				const bool bHideOther = OtherIndex != EnemyIndex;
				Other->SetActorHiddenInGame(bHideOther);
				if (ASRWeaponBase* OtherWeapon = Other->GetEnemyWeapon())
				{
					OtherWeapon->SetActorHiddenInGame(bHideOther);
				}
			}
		}
		PlaceEnemyCamera(Enemy, EnemyView);
		if (bEnemyShotPending)
		{
			const bool bDone = ShotFinished();
			if (bDone || PhaseTime - EnemyShotStart > 2.0f)
			{
				bEnemyShotPending = false;
				if (bDone && IFileManager::Get().FileExists(*ShotPath(EnemyShotFile)))
				{
					++EnemyFrames;
					Check(true, FString::Printf(TEXT("hand frame saved %s"), *EnemyShotFile), EnemyHandDetail(Enemy));
				}
				else
				{
					++EnemyFrameFailures;
					Check(false, FString::Printf(TEXT("hand frame saved %s"), *EnemyShotFile), TEXT("screenshot request did not finish"));
				}
				++EnemyView;
				if (EnemyView >= 2)
				{
					if (bEnemyPoseFrozen)
					{
						Enemy->ReleaseCaptureHold();
						Enemy->SetActorTickEnabled(true);
						bEnemyPoseFrozen = false;
					}
					EnemyView = 0;
					++EnemyIndex;
				}
				EnemySettleTimer = 0.0f;
				PhaseTime = 0.0f;
			}
			break;
		}
		EnemySettleTimer += GetWorld()->GetDeltaSeconds();
		if (EnemySettleTimer < 0.35f)
		{
			break;
		}
		const int32 Archetype = static_cast<int32>(Enemy->GetEnemyArchetype());
		const TCHAR* Label = (Archetype >= 0 && Archetype < LabelCount) ? ArchetypeLabels[Archetype] : TEXT("Enemy");
		// The Boss and Miniboss hold-override rigs: hold AS_Combat_Stance at a fixed pose
		// before measuring and taking their frames, so the clearance result cannot depend on
		// the live AI animation state or frame at capture time.
		if (Enemy->GetEnemyArchetype() == ESREnemyArchetype::AlienBoss || Enemy->GetEnemyArchetype() == ESREnemyArchetype::AlienMiniBoss)
		{
			if (!bEnemyPoseFrozen)
			{
				bEnemyPoseFrozen = true;
				Enemy->SetActorTickEnabled(false);
				if (!Enemy->HoldCombatStanceForCapture(0.5f))
				{
					if (USkeletalMeshComponent* Mesh = Enemy->GetEnemySkeletalMesh())
					{
						Mesh->SetPlayRate(0.0f);
						Mesh->SetPosition(0.5f, false);
						Mesh->TickAnimation(0.0f, false);
						Mesh->RefreshBoneTransforms();
					}
				}
			}
			const SRWeaponTorsoGap::FWeaponTorsoGap TorsoGap = SRWeaponTorsoGap::Measure(Enemy);
			Check(SRWeaponTorsoGap::bClear(TorsoGap.Torso),
				FString::Printf(TEXT("%s weapon rear stays clear of the torso (%s view)"), Label, EnemyView == 0 ? TEXT("front") : TEXT("side")),
				SRWeaponTorsoGap::Text(TorsoGap));
			Check(SRWeaponTorsoGap::bClear(TorsoGap.ShoulderArm),
				FString::Printf(TEXT("%s weapon rear stays clear of the shoulder and arm armor (%s view)"), Label, EnemyView == 0 ? TEXT("front") : TEXT("side")),
				SRWeaponTorsoGap::TextShoulderArm(TorsoGap));
			const SRWeaponHandContact::FContact HandContact = SRWeaponHandContact::Measure(Enemy);
			Check(SRWeaponHandContact::bContact(HandContact),
				FString::Printf(TEXT("%s hands stay in contact with the stock (%s view)"), Label, EnemyView == 0 ? TEXT("front") : TEXT("side")),
				SRWeaponHandContact::Text(HandContact));
			LogStep(TEXT("torso gap"), FString::Printf(TEXT("%s view=%s %s %s"), Label, EnemyView == 0 ? TEXT("front-right") : TEXT("right side"), *SRWeaponTorsoGap::Text(TorsoGap), *SRWeaponTorsoGap::TextShoulderArm(TorsoGap)));
		}
		EnemyShotFile = FString::Printf(TEXT("StationEnemyHand_%s_%s.png"), Label, EnemyView == 0 ? TEXT("Front") : TEXT("Side"));
		bEnemyShotPending = true;
		EnemyShotStart = PhaseTime;
		RequestShot(EnemyShotFile);
		LogStep(TEXT("enemy sample"), FString::Printf(TEXT("%s view=%s %s"), *EnemyShotFile,
			EnemyView == 0 ? TEXT("front-right") : TEXT("right side"), *EnemyHandDetail(Enemy)));
		break;
	}
	case 6:
	{
		// Second ten-press burst outside the open start lane, beside a station cover piece
		// at a room wall. The old burst is removed first so the count is clean.
		if (!bNearCoverStarted)
		{
			bNearCoverStarted = true;
			ASRCoverActor* BestCover = nullptr;
			float BestDistSq = -1.0f;
			if (Generator.IsValid())
			{
				for (ASRCoverActor* Cover : Generator->GetCoverActors())
				{
					if (!IsValid(Cover) || Cover->CoverHeight > 115.0f)
					{
						continue;
					}
					const float DistSq = FVector::DistSquared2D(Cover->GetCoverOrigin(), EnemyStartLocation);
					if (DistSq > BestDistSq)
					{
						BestDistSq = DistSq;
						BestCover = Cover;
					}
				}
				if (!BestCover)
				{
					for (ASRCoverActor* Cover : Generator->GetCoverActors())
					{
						if (IsValid(Cover))
						{
							BestCover = Cover;
							break;
						}
					}
				}
			}
			NearCoverName.Reset();
			NearCoverHeight = 0.0f;
			NearCoverDistance = 0.0f;
			NearCoverFromStart = 0.0f;
			NearCoverHealth = Marine.IsValid() ? Marine->GetHealth() : 0.0f;
			if (Marine.IsValid())
			{
				// Restore full health so the burst hits cannot kill the Marine before all
				// ten enemies fire and the delayed damage check can run.
				Marine->SetHealthForTest(Marine->GetMaxHealth());
				NearCoverHealth = Marine->GetHealth();
			}
			if (BestCover && Marine.IsValid())
			{
				const FVector Origin = BestCover->GetCoverOrigin();
				const FVector Normal = BestCover->GetCoverNormal().GetSafeNormal2D();
				const float CoverHalfDepth = BestCover->CoverDepth * 0.5f;
				FVector Spot = Origin + Normal * (CoverHalfDepth + 90.0f);
				Spot.Z = Origin.Z + BestCover->BodyCentreHeight + 1.0f;
				const FRotator FaceCover(0.0f, (-Normal).Rotation().Yaw, 0.0f);
				Marine->SetActorLocationAndRotation(Spot, FaceCover, false, nullptr, ETeleportType::TeleportPhysics);
				if (APlayerController* CoverPC = GetPC())
				{
					CoverPC->SetControlRotation(FaceCover);
				}
				NearCoverName = BestCover->GetActorNameOrLabel();
				NearCoverHeight = BestCover->CoverHeight;
				NearCoverDistance = 90.0f;
				NearCoverFromStart = FVector::Dist2D(Spot, EnemyStartLocation);
				NearCoverHealth = Marine->GetHealth();
			}
			const bool bNearCover = BestCover && NearCoverDistance > 0.0f && NearCoverDistance <= 150.0f
				&& NearCoverFromStart > 500.0f;
			Check(bNearCover, TEXT("near-cover spawn check runs beside station cover and walls"),
				FString::Printf(TEXT("cover=%s height=%.0f coverGap=%.0f fromStart=%.0f location=(%.0f, %.0f, %.0f)"),
					NearCoverName.IsEmpty() ? TEXT("none") : *NearCoverName, NearCoverHeight, NearCoverDistance, NearCoverFromStart,
					Marine.IsValid() ? Marine->GetActorLocation().X : 0.0f, Marine.IsValid() ? Marine->GetActorLocation().Y : 0.0f,
					Marine.IsValid() ? Marine->GetActorLocation().Z : 0.0f));
			LogStep(TEXT("near cover"), FString::Printf(TEXT("cover=%s height=%.0f gap=%.0f fromStart=%.0f facing cover"),
				NearCoverName.IsEmpty() ? TEXT("none") : *NearCoverName, NearCoverHeight, NearCoverDistance, NearCoverFromStart));
			EnemyPressCount = 0;
			bEnemyKeyDown = false;
			EnemyKeyReleaseTime = 0.0f;
			EnemyNextPressTime = 0.0f;
			EnemyLastPressTime = 0.0f;
			bNearCoverSpawnChecked = false;
			NearCoverFired.Reset();
			NearCoverFiredCount = 0;
			NearCoverFirstShotDelay = 0.0f;
			NearCoverLastShotDelay = 0.0f;
			NearCoverFirstDamageDelay = 0.0f;
			PhaseTime = 0.0f;
			break;
		}
		if (bEnemyKeyDown && TotalTime >= EnemyKeyReleaseTime)
		{
			SRTestInput::SendKey(PC, EKeys::T, false);
			bEnemyKeyDown = false;
			EnemyNextPressTime = TotalTime + 0.07f;
		}
		if (!bEnemyKeyDown && EnemyPressCount < SpawnPresses && PhaseTime >= 0.2f && TotalTime >= EnemyNextPressTime)
		{
			SRTestInput::SendKey(PC, EKeys::T, true);
			bEnemyKeyDown = true;
			EnemyKeyReleaseTime = TotalTime + 0.03f;
			EnemyLastPressTime = TotalTime;
			++EnemyPressCount;
			LogStep(TEXT("near cover key"), FString::Printf(TEXT("T press %d/%d near cover"), EnemyPressCount, SpawnPresses));
		}
		if (EnemyPressCount >= SpawnPresses && !bEnemyKeyDown)
		{
			EnemyState = 7;
			PhaseTime = 0.0f;
		}
		break;
	}
	case 7:
	{
		if (PhaseTime < 0.5f)
		{
			break;
		}
		if (!bNearCoverSpawnChecked)
		{
			bNearCoverSpawnChecked = true;
			Enemies.Reset();
			TArray<int32> ArchetypeCounts;
			ArchetypeCounts.Init(0, LabelCount);
			for (TActorIterator<ASREnemyCharacter> It(GetWorld()); It; ++It)
			{
				Enemies.Add(*It);
				const int32 Archetype = static_cast<int32>(It->GetEnemyArchetype());
				if (Archetype >= 0 && Archetype < LabelCount)
				{
					++ArchetypeCounts[Archetype];
				}
			}
			Enemies.Sort([](const TWeakObjectPtr<ASREnemyCharacter>& A, const TWeakObjectPtr<ASREnemyCharacter>& B)
			{
				return A.IsValid() && B.IsValid()
					&& static_cast<int32>(A->GetEnemyArchetype()) < static_cast<int32>(B->GetEnemyArchetype());
			});
			int32 DistinctArchetypes = 0;
			for (const int32 Count : ArchetypeCounts)
			{
				DistinctArchetypes += Count > 0 ? 1 : 0;
			}
			const int32 ExpectedArchetypes = FMath::Min(SpawnPresses, LabelCount);
			const int32 BossCount = ArchetypeCounts[static_cast<int32>(ESREnemyArchetype::AlienBoss)];
			const bool bBossSpawned = SpawnPresses < LabelCount || BossCount > 0;
			const float Health = Marine.IsValid() ? Marine->GetHealth() : 0.0f;
			const bool bMarineAlive = Marine.IsValid() && Marine->IsAlive();
			Check(Enemies.Num() == SpawnPresses && DistinctArchetypes == ExpectedArchetypes && bBossSpawned,
				TEXT("ten T presses spawn the burst and Boss near cover"),
				FString::Printf(TEXT("spawned=%d presses=%d archetypes=%d/%d boss=%d cover=%s height=%.0f coverGap=%.0f fromStart=%.0f"),
					Enemies.Num(), SpawnPresses, DistinctArchetypes, ExpectedArchetypes, BossCount,
					NearCoverName.IsEmpty() ? TEXT("none") : *NearCoverName, NearCoverHeight, NearCoverDistance, NearCoverFromStart));
			Check(bMarineAlive && Health >= NearCoverHealth - 0.01f,
				TEXT("Marine stays alive and undamaged during the near-cover burst"),
				FString::Printf(TEXT("health=%.0f spawnHealth=%.0f marineAlive=%d"),
					Health, NearCoverHealth, bMarineAlive ? 1 : 0));
			int32 BurstFired = 0;
			for (const TWeakObjectPtr<ASREnemyCharacter>& EnemyPtr : Enemies)
			{
				const ASREnemyCharacter* Enemy = EnemyPtr.Get();
				if (Enemy && Enemy->GetShotsFired() > 0)
				{
					++BurstFired;
				}
			}
			Check(Enemies.Num() == SpawnPresses && BurstFired == 0,
				TEXT("ten near-cover T-spawned enemies hold fire during the burst"),
				FString::Printf(TEXT("enemies=%d firedDuringBurst=%d burstTime=%.2f s"),
					Enemies.Num(), BurstFired, TotalTime - EnemyLastPressTime));
			NearCoverFired.Init(0, Enemies.Num());
			NearCoverFiredCount = 0;
			NearCoverFirstShotDelay = 0.0f;
			NearCoverLastShotDelay = 0.0f;
		}
		const float Delay = TotalTime - EnemyLastPressTime;
		const float NearHealth = Marine.IsValid() ? Marine->GetHealth() : 0.0f;
		const bool bNearDamaged = NearHealth < NearCoverHealth;
		if (bNearDamaged && NearCoverFirstDamageDelay <= 0.0f)
		{
			NearCoverFirstDamageDelay = Delay;
		}
		for (int32 FiredIndex = 0; FiredIndex < Enemies.Num(); ++FiredIndex)
		{
			const ASREnemyCharacter* Enemy = Enemies[FiredIndex].Get();
			if (Enemy && Enemy->GetShotsFired() > 0 && NearCoverFired.IsValidIndex(FiredIndex) && NearCoverFired[FiredIndex] == 0)
			{
				NearCoverFired[FiredIndex] = 1;
				++NearCoverFiredCount;
				if (NearCoverFirstShotDelay <= 0.0f)
				{
					NearCoverFirstShotDelay = Delay;
				}
				NearCoverLastShotDelay = Delay;
				const int32 Archetype = static_cast<int32>(Enemy->GetEnemyArchetype());
				const TCHAR* Label = (Archetype >= 0 && Archetype < LabelCount) ? ArchetypeLabels[Archetype] : TEXT("Enemy");
				LogStep(TEXT("near cover shot"), FString::Printf(TEXT("%s %s firstShot=%.2f s shots=%d"),
					*Enemy->GetName(), Label, Delay, Enemy->GetShotsFired()));
			}
		}
		const bool bAllFired = Enemies.Num() > 0 && NearCoverFiredCount == Enemies.Num();
		const bool bMarineAlive = Marine.IsValid() && Marine->IsAlive();
		if (bAllFired || !bMarineAlive || Delay >= 5.0f)
		{
			Check(Enemies.Num() == SpawnPresses && bAllFired && NearCoverFirstShotDelay >= 2.45f,
				TEXT("every near-cover T-spawned enemy fires after the 2.5 s first-shot delay"),
				FString::Printf(TEXT("fired=%d/%d firstShot=%.2f s lastShot=%.2f s marineAlive=%d"),
					NearCoverFiredCount, Enemies.Num(), NearCoverFirstShotDelay, NearCoverLastShotDelay,
					bMarineAlive ? 1 : 0));
			const float Damage = bNearDamaged ? NearCoverHealth - NearHealth : 0.0f;
			const float DamageDelay = NearCoverFirstDamageDelay > 0.0f ? NearCoverFirstDamageDelay : Delay;
			Check(bNearDamaged && bMarineAlive && DamageDelay >= 2.45f,
				TEXT("near-cover burst damages the Marine after the 2.5 s first-shot delay"),
				FString::Printf(TEXT("delay=%.2f s spawnHealth=%.0f health=%.0f damage=%.0f marineAlive=%d"),
					DamageDelay, NearCoverHealth, NearHealth, Damage, bMarineAlive ? 1 : 0));
			if (bMarineAlive && bAllFired)
			{
				EnemyState = 8;
				PhaseTime = 0.0f;
			}
			else
			{
				Finish();
			}
		}
		break;
	}
	case 8:
	{
		// T presses after some near-cover burst enemies are killed: show whether the
		// burst cap refills with new enemies and how the 2.5 s first-shot hold applies
		// to the survivors and the new spawns.
		if (!bRefillStarted && PhaseTime < 0.2f)
		{
			break;
		}
		if (!bRefillStarted)
		{
			bRefillStarted = true;
			if (Marine.IsValid())
			{
				Marine->SetHealthForTest(Marine->GetMaxHealth());
			}
			RefillSurvivors.Reset();
			RefillKilled = 0;
			RefillKillWanted = FMath::Min(3, Enemies.Num());
			RefillPressTarget = RefillKillWanted;
			for (int32 Index = 0; Index < Enemies.Num(); ++Index)
			{
				ASREnemyCharacter* Enemy = Enemies[Index].Get();
				if (!Enemy)
				{
					continue;
				}
				if (Index < RefillKillWanted)
				{
					Enemy->TakeDamage(Enemy->GetMaxHealth() * 10.0f, FDamageEvent(), nullptr, nullptr);
					if (!Enemy->IsAlive())
					{
						++RefillKilled;
					}
				}
				else if (Enemy->IsAlive())
				{
					RefillSurvivors.Add(Enemy);
				}
			}
			LogStep(TEXT("kill burst"), FString::Printf(TEXT("killed=%d/%d survivors=%d of %d near-cover enemies"),
				RefillKilled, RefillKillWanted, RefillSurvivors.Num(), Enemies.Num()));
			RefillPressCount = 0;
			bRefillKeyDown = false;
			RefillKeyReleaseTime = 0.0f;
			RefillNextPressTime = 0.0f;
			RefillLastPressTime = 0.0f;
			bRefillSpawnChecked = false;
			RefillNewSpawned = 0;
			RefillLivingCount = 0;
			RefillShotsAtCheck.Reset();
			RefillFired.Reset();
			RefillSurvivorCount = RefillSurvivors.Num();
			RefillFiredCount = 0;
			RefillSurvivorFired = 0;
			RefillNewFired = 0;
			RefillFirstShotDelay = 0.0f;
			RefillLastShotDelay = 0.0f;
		}
		if (bRefillKeyDown && TotalTime >= RefillKeyReleaseTime)
		{
			SRTestInput::SendKey(PC, EKeys::T, false);
			bRefillKeyDown = false;
			RefillNextPressTime = TotalTime + 0.07f;
		}
		if (!bRefillKeyDown && RefillPressCount < RefillPressTarget && TotalTime >= RefillNextPressTime)
		{
			SRTestInput::SendKey(PC, EKeys::T, true);
			bRefillKeyDown = true;
			RefillKeyReleaseTime = TotalTime + 0.03f;
			RefillLastPressTime = TotalTime;
			++RefillPressCount;
			LogStep(TEXT("refill key"), FString::Printf(TEXT("T press %d/%d after %d kills"),
				RefillPressCount, RefillPressTarget, RefillKilled));
		}
		if (!bRefillSpawnChecked)
		{
			const bool bPressesDone = RefillPressCount == RefillPressTarget && !bRefillKeyDown;
			const float AfterPress = RefillLastPressTime > 0.0f ? TotalTime - RefillLastPressTime : 0.0f;
			if (!bPressesDone || AfterPress < 0.25f)
			{
				break;
			}
			bRefillSpawnChecked = true;
			RefillLivingCount = 0;
			RefillNewSpawned = 0;
			RefillEnemies.Reset();
			for (TActorIterator<ASREnemyCharacter> It(GetWorld()); It; ++It)
			{
				if (!It->IsAlive())
				{
					continue;
				}
				++RefillLivingCount;
				bool bWasNearCover = false;
				for (const TWeakObjectPtr<ASREnemyCharacter>& OldPtr : Enemies)
				{
					if (OldPtr.Get() == *It)
					{
						bWasNearCover = true;
						break;
					}
				}
				if (!bWasNearCover)
				{
					++RefillNewSpawned;
					LogStep(TEXT("refill enemy"), FString::Printf(TEXT("%s new spawn after %d kills"),
						*It->GetName(), RefillKilled));
				}
				RefillEnemies.Add(*It);
			}
			RefillEnemies.Sort([](const TWeakObjectPtr<ASREnemyCharacter>& A, const TWeakObjectPtr<ASREnemyCharacter>& B)
			{
				return A.IsValid() && B.IsValid()
					&& static_cast<int32>(A->GetEnemyArchetype()) < static_cast<int32>(B->GetEnemyArchetype());
			});
			for (const TWeakObjectPtr<ASREnemyCharacter>& EnemyPtr : RefillEnemies)
			{
				const ASREnemyCharacter* Enemy = EnemyPtr.Get();
				RefillShotsAtCheck.Add(Enemy ? Enemy->GetShotsFired() : 0);
			}
			RefillFired.Init(0, RefillEnemies.Num());
			Check(RefillKilled == RefillKillWanted && RefillLivingCount == Enemies.Num()
				&& RefillNewSpawned == RefillKilled && RefillPressCount == RefillPressTarget,
				TEXT("T presses after killed burst enemies refill the burst up to the cap"),
				FString::Printf(TEXT("killed=%d survivors=%d presses=%d new=%d living=%d cap=%d"),
					RefillKilled, RefillSurvivorCount, RefillPressCount, RefillNewSpawned, RefillLivingCount, SpawnPresses));
			break;
		}
		const float Delay = TotalTime - RefillLastPressTime;
		for (int32 FiredIndex = 0; FiredIndex < RefillEnemies.Num(); ++FiredIndex)
		{
			const ASREnemyCharacter* Enemy = RefillEnemies[FiredIndex].Get();
			if (!Enemy || !RefillFired.IsValidIndex(FiredIndex) || RefillFired[FiredIndex] != 0
				|| !RefillShotsAtCheck.IsValidIndex(FiredIndex)
				|| Enemy->GetShotsFired() <= RefillShotsAtCheck[FiredIndex])
			{
				continue;
			}
			RefillFired[FiredIndex] = 1;
			++RefillFiredCount;
			bool bSurvivor = false;
			for (const TWeakObjectPtr<ASREnemyCharacter>& SurvivorPtr : RefillSurvivors)
			{
				if (SurvivorPtr.Get() == Enemy)
				{
					bSurvivor = true;
					break;
				}
			}
			if (bSurvivor)
			{
				++RefillSurvivorFired;
			}
			else
			{
				++RefillNewFired;
			}
			if (RefillFirstShotDelay <= 0.0f)
			{
				RefillFirstShotDelay = Delay;
			}
			RefillLastShotDelay = Delay;
			LogStep(TEXT("refill shot"), FString::Printf(TEXT("%s %s firstShot=%.2f s shots=%d"),
				*Enemy->GetName(), bSurvivor ? TEXT("survivor") : TEXT("new"), Delay, Enemy->GetShotsFired()));
		}
		const bool bAllFired = RefillEnemies.Num() > 0 && RefillFiredCount == RefillEnemies.Num();
		const bool bMarineAlive = Marine.IsValid() && Marine->IsAlive();
		if (bAllFired || !bMarineAlive || Delay >= 5.0f)
		{
			Check(RefillLivingCount == Enemies.Num() && bAllFired
				&& RefillSurvivorFired == RefillSurvivorCount && RefillNewFired == RefillNewSpawned
				&& RefillFirstShotDelay >= 2.45f && bMarineAlive,
				TEXT("the 2.5 s hold applies to survivors and new enemies after refill"),
				FString::Printf(TEXT("survivors=%d/%d new=%d/%d firstShot=%.2f s lastShot=%.2f s holdLimit=2.45 s marineAlive=%d"),
					RefillSurvivorFired, RefillSurvivorCount, RefillNewFired, RefillNewSpawned,
					RefillFirstShotDelay, RefillLastShotDelay, bMarineAlive ? 1 : 0));
			Finish();
		}
		break;
	}
	default:
	{
		for (const TWeakObjectPtr<ASREnemyCharacter>& EnemyPtr : Enemies)
		{
			if (ASREnemyCharacter* Restored = EnemyPtr.Get())
			{
				Restored->SetActorHiddenInGame(false);
				if (ASRWeaponBase* RestoredWeapon = Restored->GetEnemyWeapon())
				{
					RestoredWeapon->SetActorHiddenInGame(false);
				}
			}
		}
		Check(Enemies.Num() > 0 && EnemyFrames == Enemies.Num() * 2 && EnemyFrameFailures == 0,
			TEXT("hand frames saved for every spawned enemy"),
			FString::Printf(TEXT("saved=%d/%d failed=%d StationEnemyHand_*.png"), EnemyFrames, Enemies.Num() * 2, EnemyFrameFailures));
		UWorld* World = GetWorld();
		auto DestroyOldEnemy = [World](ASREnemyCharacter* Old)
		{
			if (!World || !IsValid(Old))
			{
				return;
			}
			if (ASRWeaponBase* OldWeapon = Old->GetEnemyWeapon())
			{
				OldWeapon->SetActorHiddenInGame(false);
				if (OldWeapon->GetOwner() == Old)
				{
					World->DestroyActor(OldWeapon);
				}
			}
			World->DestroyActor(Old);
		};
		for (const TWeakObjectPtr<ASREnemyCharacter>& EnemyPtr : Enemies)
		{
			DestroyOldEnemy(EnemyPtr.Get());
		}
		for (const TWeakObjectPtr<ASREnemyCharacter>& ExtraPtr : ExtraEnemies)
		{
			DestroyOldEnemy(ExtraPtr.Get());
		}
		Enemies.Reset();
		ExtraEnemies.Reset();
		bNearCoverStarted = false;
		EnemyState = 6;
		PhaseTime = 0.0f;
		break;
	}
	}
}

void ASRStationHandCheck::Finish()
{
	bFinished = true;
	ReleaseAllInput();
	const FString Summary = FString::Printf(TEXT("RESULT: %s (%d checks, %d failed)"),
		Failures == 0 ? TEXT("PASS") : TEXT("FAIL"), Checks, Failures);
	Results.Add(Summary);
	UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[StationHandCheck] %s"), *Summary);
	const FString ReportPath = FPaths::ProjectSavedDir() / (bEnemyPass ? TEXT("StationEnemyHandReport.txt") : TEXT("StationHandReport.txt"));
	FFileHelper::SaveStringToFile(FString::Join(Results, TEXT("\n")) + TEXT("\n"), *ReportPath);
	UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[StationHandCheck] report written to %s"), *ReportPath);
	if (APlayerController* PC = GetPC())
	{
		UKismetSystemLibrary::QuitGame(this, PC, EQuitPreference::Quit, false);
	}
}

void ASRStationHandCheck::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	if (bFinished)
	{
		return;
	}
	TotalTime += DeltaSeconds;
	PhaseTime += DeltaSeconds;

	if (!bConfigRead)
	{
		bConfigRead = true;
		int32 Presses = 10;
		const bool bPressesGiven = FParse::Value(FCommandLine::Get(), TEXT("StationHandEnemies="), Presses);
		bEnemyPass = bPressesGiven || FParse::Param(FCommandLine::Get(), TEXT("StationHandEnemies"));
		SpawnPresses = FMath::Clamp(Presses, 1, 10);
	}
	const float TimeoutSeconds = bEnemyPass ? 120.0f : 45.0f;
	if (TotalTime > TimeoutSeconds)
	{
		Check(false, TEXT("station hand check timeout"), FString::Printf(TEXT("the check sequence did not finish in %.0f s"), TimeoutSeconds));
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
	ASRWeaponBase* Weapon = Marine.IsValid() ? Marine->GetEquippedWeapon() : nullptr;
	if (!Marine.IsValid() || !Generator.IsValid() || !PC || !Weapon)
	{
		if (Phase == EPhase::WaitForWorld && PhaseTime > 20.0f)
		{
			Check(false, TEXT("station, Marine and weapon ready"),
				FString::Printf(TEXT("marine=%d station=%d controller=%d weapon=%d"), Marine.IsValid() ? 1 : 0,
					Generator.IsValid() ? 1 : 0, PC ? 1 : 0, Weapon ? 1 : 0));
			Finish();
		}
		return;
	}

	if (bEnemyPass)
	{
		if (Generator->GetBuiltParts().Num() == 0)
		{
			return;
		}
		if (!bWorldLogged)
		{
			bWorldLogged = true;
			Check(!Marine->IsA<ASRTestMarineCharacter>(), TEXT("Marine runs in normal play on the station"),
				FString::Printf(TEXT("pawn=%s weapon=%s"), *Marine->GetName(), *Weapon->GetName()));
			if (!Marine->IsFlashlightOn())
			{
				Marine->ToggleFlashlight();
			}
			PC->SetControlRotation(FRotator(0.0f, 0.0f, 0.0f));
			EnemyStartLocation = Marine->GetActorLocation();
			LogStep(TEXT("spawn"), FString::Printf(TEXT("location=(%.0f, %.0f, %.0f) flashlight=%d spawnKeys=%d"),
				Marine->GetActorLocation().X, Marine->GetActorLocation().Y, Marine->GetActorLocation().Z,
				Marine->IsFlashlightOn() ? 1 : 0, SpawnPresses));
		}
		TickEnemyPass(PC);
		return;
	}

	// Short sequence for normal play on the station: idle, aim, fire with the left mouse
	// button, then move with W. Each row names the frame, the input state, the camera and the
	// settle time before the frame.
	static const FShotRow ShotRows[] = {
		{ TEXT("StationHand_Live_Idle_Play.png"), false, false, false, ECam::Play, 1.0f },
		{ TEXT("StationHand_Live_Idle_Side.png"), false, false, false, ECam::Side, 0.5f },
		{ TEXT("StationHand_Live_Idle_FrontRight.png"), false, false, false, ECam::FrontRight, 0.4f },
		{ TEXT("StationHand_Live_Idle_TriggerHand.png"), false, false, false, ECam::TriggerFront, 0.4f },
		{ TEXT("StationHand_Live_Idle_SupportHand.png"), false, false, false, ECam::SupportFront, 0.4f },
		{ TEXT("StationHand_Live_Aim_Play.png"), true, false, false, ECam::Play, 0.9f },
		{ TEXT("StationHand_Live_Aim_Side.png"), true, false, false, ECam::Side, 0.5f },
		{ TEXT("StationHand_Live_Aim_TriggerHand.png"), true, false, false, ECam::TriggerFront, 0.5f },
		// Firing rows: the left mouse button is held down, so the rifle fires its automatic loop
		// while the frame is requested. The fire key stays down until the frame is on disk.
		{ TEXT("StationHand_Live_Fire_Side.png"), false, false, true, ECam::Side, 0.45f },
		{ TEXT("StationHand_Live_Fire_TriggerHand.png"), false, false, true, ECam::TriggerFront, 0.45f },
		{ TEXT("StationHand_Live_AimFire_TriggerHand.png"), true, false, true, ECam::TriggerFront, 0.5f },
		{ TEXT("StationHand_Live_Move_Play.png"), false, true, false, ECam::Play, 0.7f },
		{ TEXT("StationHand_Live_Move_Side.png"), false, true, false, ECam::Side, 0.5f },
	};
	const int32 ShotCount = UE_ARRAY_COUNT(ShotRows);

	// While a firing row holds the fire key, sample the hands on every tick, so the curl check
	// covers the whole burst and not only the frame instants.
	if (ShotIndex < ShotCount && ShotRows[ShotIndex].bFire && DownKeys.Contains(EKeys::LeftMouseButton))
	{
		if (Weapon->IsFiring())
		{
			if (Marine->GetMesh())
			{
				SampleHandFingers(true);
				++FireCurlSamples;
			}
		}
		// Keep a few rounds in the magazine, so the fire hold cannot empty it and start an
		// automatic reload that would change the pose of the next rows.
		if (Weapon->GetCurrentAmmo() <= 3)
		{
			SetKey(EKeys::LeftMouseButton, false);
		}
	}

	switch (Phase)
	{
	case EPhase::WaitForWorld:
	{
		if (Generator->GetBuiltParts().Num() == 0)
		{
			if (PhaseTime > 20.0f)
			{
				Check(false, TEXT("station is built on L_Station"), TEXT("the station generator built no parts"));
				Finish();
			}
			break;
		}
		if (!bWorldLogged)
		{
			bWorldLogged = true;
			Check(!Marine->IsA<ASRTestMarineCharacter>(), TEXT("Marine runs in normal play on the station"),
				FString::Printf(TEXT("pawn=%s parts=%d weapon=%s"), *Marine->GetName(), Generator->GetBuiltParts().Num(), *Weapon->GetName()));
			// Turn the helmet flashlight on with the normal key, as a player does on the
			// dark station, so the frames show the hands and the rifle in light.
			if (!Marine->IsFlashlightOn())
			{
				Marine->ToggleFlashlight();
			}
			const FBox WeaponBounds = SRHandCheckWeaponBounds(Weapon);
			const FVector WeaponSize = WeaponBounds.IsValid ? WeaponBounds.GetSize() : FVector::ZeroVector;
			LogStep(TEXT("spawn"), FString::Printf(TEXT("location=(%.0f, %.0f, %.0f) yaw=%.0f flashlight=%d weaponSize=%.0fx%.0fx%.0f cm"),
				Marine->GetActorLocation().X, Marine->GetActorLocation().Y, Marine->GetActorLocation().Z,
				0.0f, Marine->IsFlashlightOn() ? 1 : 0,
				WeaponSize.X, WeaponSize.Y, WeaponSize.Z));
			// Turn the Marine toward the open room with the mouse-look path, so the cover
			// piece in front of the PlayerStart does not block the close views.
			PC->SetControlRotation(FRotator(0.0f, 0.0f, 0.0f));
			ShotIndex = 0;
			Phase = EPhase::ApplyMode;
			PhaseTime = 0.0f;
			bPhaseActed = false;
		}
		break;
	}

	case EPhase::ApplyMode:
	{
		const FShotRow& Shot = ShotRows[ShotIndex];
		if (!bPhaseActed)
		{
			bPhaseActed = true;
			ApplyMode(Shot);
		}
		if (Shot.Cam != ECam::Play)
		{
			PlaceCamera(Shot);
		}
		if (PhaseTime >= Shot.Settle)
		{
			bShotRequested = false;
			RequestShot(Shot.File);
			LogStep(TEXT("sample"), FString::Printf(TEXT("%s %s"), Shot.File, *SampleDetail(Shot)));
			SampleHandFingers(false);
			if (Shot.bFire)
			{
				++FireRowCount;
				bSampleFiring = Weapon->IsFiring();
				FiredAtSample = FMath::Max(0, AmmoBeforeFire - Weapon->GetCurrentAmmo());
				FireRoundsFired += FiredAtSample;
			}
			if (Shot.bAim && Marine->IsAiming())
			{
				bAimSeen = true;
			}
			if (Shot.bWalk)
			{
				WalkDistance = FVector::Dist2D(Marine->GetActorLocation(), WalkStart);
				if (WalkDistance > 20.0f)
				{
					bWalkSeen = true;
				}
			}
			Phase = EPhase::ShotWait;
			PhaseTime = 0.0f;
		}
		break;
	}

	case EPhase::ShotWait:
	{
		const FShotRow& Shot = ShotRows[ShotIndex];
		if (Shot.Cam != ECam::Play)
		{
			PlaceCamera(Shot);
		}
		const bool bDone = PhaseTime >= 0.10f && ShotFinished();
		if (bDone || PhaseTime >= 3.0f)
		{
			const bool bFrame = IFileManager::Get().FileExists(*ShotPath(ShotFile));
			Check(bFrame, FString::Printf(TEXT("frame saved %s"), Shot.File), SampleDetail(Shot));
			if (Shot.bFire)
			{
				const bool bFrameFiring = bFrame && bSampleFiring && FiredAtSample > 0;
				if (bFrameFiring)
				{
					++FireFramesFiring;
				}
				Check(bFrameFiring, FString::Printf(TEXT("firing frame %s"), Shot.File),
					FString::Printf(TEXT("firingAtSample=%d roundsBeforeFrame=%d ammoNow=%d/%d"), bSampleFiring ? 1 : 0,
						FiredAtSample, Weapon->GetCurrentAmmo(), Weapon->GetMagazineSize()));
			}
			++ShotIndex;
			PhaseTime = 0.0f;
			bPhaseActed = false;
			if (ShotIndex >= ShotCount)
			{
				Check(bAimSeen, TEXT("aim pose shows in normal play"), FString::Printf(TEXT("moved=%.0f cm"), WalkDistance));
				Check(bWalkSeen, TEXT("Marine moves in normal play while the frame is taken"), FString::Printf(TEXT("moved=%.0f cm"), WalkDistance));
				Check(SRHandGripBend(MinFingerBend[0]) >= SRFingerClosedBendDeg, TEXT("right trigger hand fingers stay closed in normal play"),
					FString::Printf(TEXT("min finger bend %s limit>=%.0f deg"), *SRFingerBendText(MinFingerBend[0]), SRFingerClosedBendDeg));
				Check(SRHandGripBend(MinFingerBend[1]) >= SRFingerClosedBendDeg, TEXT("left support hand fingers stay closed in normal play"),
					FString::Printf(TEXT("min finger bend %s limit>=%.0f deg"), *SRFingerBendText(MinFingerBend[1]), SRFingerClosedBendDeg));
				Check(FireRowCount > 0 && FireRoundsFired > 0 && FireFramesFiring == FireRowCount,
					TEXT("firing frames saved with the normal fire key"),
					FString::Printf(TEXT("frames=%d/%d roundsAtSample=%d fireTicks=%d"), FireFramesFiring, FireRowCount, FireRoundsFired, FireCurlSamples));
				Check(FireCurlSamples > 0 && SRHandGripBend(FireMinFingerBend[0]) >= SRFingerClosedBendDeg, TEXT("right trigger hand fingers stay closed while firing"),
					FString::Printf(TEXT("min finger bend %s limit>=%.0f deg ticks=%d"), *SRFingerBendText(FireMinFingerBend[0]), SRFingerClosedBendDeg, FireCurlSamples));
				Check(FireCurlSamples > 0 && SRHandGripBend(FireMinFingerBend[1]) >= SRFingerClosedBendDeg, TEXT("left support hand fingers stay closed while firing"),
					FString::Printf(TEXT("min finger bend %s limit>=%.0f deg ticks=%d"), *SRFingerBendText(FireMinFingerBend[1]), SRFingerClosedBendDeg, FireCurlSamples));
				Finish();
			}
			else
			{
				Phase = EPhase::ApplyMode;
			}
		}
		break;
	}

	case EPhase::Finished:
	default:
		break;
	}
}
