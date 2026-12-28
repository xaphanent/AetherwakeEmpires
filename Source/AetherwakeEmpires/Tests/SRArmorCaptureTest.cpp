#include "Tests/SRArmorCaptureTest.h"

#include "Tests/SRTestInput.h"

#include "Camera/CameraActor.h"
#include "Camera/CameraComponent.h"
#include "Components/CapsuleComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Cover/SRCoverActor.h"
#include "Cover/SRCoverComponent.h"
#include "Cover/SRCoverTypes.h"
#include "Engine/GameViewportClient.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "Game/SRPlayerState.h"
#include "GameFramework/PlayerController.h"
#include "HAL/PlatformMisc.h"
#include "InputCoreTypes.h"
#include "Kismet/GameplayStatics.h"
#include "Kismet/KismetSystemLibrary.h"
#include "Loadout/SRCustomizationRuntime.h"
#include "Materials/MaterialInterface.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Player/SRMarineCharacter.h"
#include "AetherwakeEmpires.h"
#include "UnrealClient.h"

namespace
{
	FString VaultStateName(ESRCoverState State)
	{
		switch (State)
		{
		case ESRCoverState::None:
			return TEXT("None");
		case ESRCoverState::Entering:
			return TEXT("Entering");
		case ESRCoverState::InCover:
			return TEXT("InCover");
		case ESRCoverState::Vaulting:
			return TEXT("Vaulting");
		case ESRCoverState::CoverToCover:
			return TEXT("CoverToCover");
		default:
			return TEXT("Unknown");
		}
	}
}

ASRArmorCaptureTest::ASRArmorCaptureTest()
{
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.TickInterval = 0.0f;
}

void ASRArmorCaptureTest::BeginPlay()
{
	Super::BeginPlay();
	Results.Reset();
	FParse::Value(FCommandLine::Get(), TEXT("SRArmorPalette="), PaletteOverride);
	bHeadless = FParse::Param(FCommandLine::Get(), TEXT("SRArmorHeadless"));
	UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[ArmorCapture] starting armor capture (palette override '%s', headless %s)."),
		*PaletteOverride, bHeadless ? TEXT("yes") : TEXT("no"));
}

void ASRArmorCaptureTest::BeginPhase(EPhase NewPhase, float Duration)
{
	Phase = NewPhase;
	PhaseTime = 0.0f;
	PhaseDuration = Duration;
	bPhaseActed = false;
}

void ASRArmorCaptureTest::SetupCamera(const FVector& Focus, const FVector& Offset, float Fov)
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

void ASRArmorCaptureTest::RequestFrame(const FString& FileName, bool& bDone)
{
	if (bDone)
	{
		return;
	}
	if (bHeadless)
	{
		// Headless mode still steps through the capture phases and runs the vault checks,
		// but no frames are requested because there is no rendered viewport.
		bDone = true;
		return;
	}
	if (!GEngine || !GEngine->GameViewport || FScreenshotRequest::IsScreenshotRequested())
	{
		return;
	}
	bDone = true;
	const FString ShotPath = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / FileName);
	FScreenshotRequest::RequestScreenshot(ShotPath, false, false);
	UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[ArmorCapture] frame requested at %.2f s to %s"), TotalTime, *ShotPath);
}

void ASRArmorCaptureTest::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);

	if (bFinished)
	{
		return;
	}

	ProcessTapReleases();
	TotalTime += DeltaSeconds;
	PhaseTime += DeltaSeconds;

	if (TotalTime > 35.0f)
	{
		Check(false, TEXT("armor capture complete"), TEXT("timed out after 35 s"));
		Finish();
		return;
	}

	if (!Marine.IsValid())
	{
		Marine = Cast<ASRMarineCharacter>(UGameplayStatics::GetPlayerCharacter(this, 0));
		if (!Marine.IsValid())
		{
			return;
		}

		if (!PaletteOverride.IsEmpty())
		{
			const FName PaletteId(*PaletteOverride);
			const FSRCustomizationPalette* Palette = USRCustomizationLibrary::FindPalette(PaletteId);
			ASRPlayerState* PlayerState = Cast<ASRPlayerState>(Marine->GetPlayerState());
			if (!Palette)
			{
				Check(false, TEXT("armor capture palette exists"),
					FString::Printf(TEXT("palette=%s is not in the customization manifest"), *PaletteOverride));
				Finish();
				return;
			}
			if (PlayerState && !PlayerState->IsPaletteUnlocked(PaletteId))
			{
				if (Palette->Source == ESRPaletteSource::InGame)
				{
					PlayerState->GrantInGamePaletteUnlock(PaletteId);
				}
				else
				{
					PlayerState->GrantIapPaletteOwnership(PaletteId);
				}
			}
			Marine->ApplyLoadoutPalette(PaletteId);
		}

		USkeletalMeshComponent* MeshComp = Marine->GetMesh();
		const USkeletalMesh* Mesh = MeshComp ? MeshComp->GetSkeletalMeshAsset() : nullptr;
		const ESRArmorTier Tier = Marine->GetArmorTier();
		switch (Tier)
		{
		case ESRArmorTier::Light:
			TierName = TEXT("Light");
			break;
		case ESRArmorTier::Heavy:
			TierName = TEXT("Heavy");
			break;
		case ESRArmorTier::Medium:
		default:
			TierName = TEXT("Medium");
			break;
		}
		CaptureTag = PaletteOverride.IsEmpty() ? TierName : FString::Printf(TEXT("%s_%s"), *TierName, *PaletteOverride);
		ShotPrefix = FString::Printf(TEXT("Armor_%s_"), *CaptureTag);
		PlayCountBefore = Marine->GetVaultAnimationPlayCount();

		const FString ExpectedMesh = Tier == ESRArmorTier::Light ? TEXT("SK_Chr_Marine_Light")
			: (Tier == ESRArmorTier::Heavy ? TEXT("SK_Chr_Marine_Heavy") : TEXT("SK_Chr_Marine_Medium"));
		Check(Mesh && Mesh->GetName() == ExpectedMesh, TEXT("armor mesh matches the preset tier"),
			FString::Printf(TEXT("tier=%s mesh=%s outfit=%s palette=%s vault limit=%.1f cm material=%s"),
				*TierName, Mesh ? *Mesh->GetName() : TEXT("none"),
				*Marine->GetLoadoutOutfitId().ToString(), *Marine->GetLoadoutPaletteId().ToString(),
				Marine->GetVaultHeightLimit(),
				MeshComp && MeshComp->GetMaterial(0) ? *MeshComp->GetMaterial(0)->GetName() : TEXT("none")));
		Check(Mesh != nullptr && Mesh->GetSkeleton() != nullptr, TEXT("armor mesh has its shared skeleton"),
			FString::Printf(TEXT("skeleton=%s"), Mesh && Mesh->GetSkeleton() ? *Mesh->GetSkeleton()->GetName() : TEXT("none")));
		if (!PaletteOverride.IsEmpty())
		{
			const FName PaletteId(*PaletteOverride);
			const UMaterialInterface* PaletteMaterial = USRCustomizationLibrary::LoadPaletteMaterial(PaletteId);
			const FString ExpectedMaterial = PaletteMaterial ? PaletteMaterial->GetName() : FString();
			const FString ActualMaterial = MeshComp && MeshComp->GetMaterial(0) ? MeshComp->GetMaterial(0)->GetName() : FString(TEXT("none"));
			const bool bPaletteApplied = Marine->GetLoadoutPaletteId() == PaletteId
				&& !ExpectedMaterial.IsEmpty() && ActualMaterial == ExpectedMaterial;
			Check(bPaletteApplied, TEXT("armor capture uses the selected palette material"),
				FString::Printf(TEXT("palette=%s material=%s expected=%s mesh=%s"),
					*PaletteOverride, *ActualMaterial, *ExpectedMaterial, Mesh ? *Mesh->GetName() : TEXT("none")));
		}

		ASRCoverActor* VaultC = FindCoverByLabel(TEXT("Vault_C"));
		ASRCoverActor* LowA = FindCoverByLabel(TEXT("Low_A"));
		if (VaultC && FSRCoverMath::IsVaultable(VaultC->CoverHeight, Marine->GetVaultHeightLimit()))
		{
			VaultCover = VaultC;
		}
		else
		{
			VaultCover = LowA;
		}
		Check(VaultCover.IsValid() && FSRCoverMath::IsVaultable(VaultCover->CoverHeight, Marine->GetVaultHeightLimit()),
			TEXT("vault cover is vaultable for this preset"),
			FString::Printf(TEXT("cover=%s height=%.0f cm limit=%.1f cm"),
				VaultCover.IsValid() ? *VaultCover->GetActorNameOrLabel() : TEXT("none"),
				VaultCover.IsValid() ? VaultCover->CoverHeight : 0.0f, Marine->GetVaultHeightLimit()));
		if (!VaultCover.IsValid())
		{
			Finish();
			return;
		}

		// Open floor, clear of every cover piece and the close station lamps. Facing +X.
		const FVector OpenFloor(-1400.0f, -1400.0f, 100.0f);
		PrepareMarineAt(OpenFloor, 0.0f);
		if (MeshComp)
		{
			const FBoxSphereBounds Bounds = MeshComp->Bounds;
			UE_LOG(LogAetherwakeEmpires, Warning,
				TEXT("[ArmorCapture] tier=%s mesh=%s bounds origin=(%.1f, %.1f, %.1f) extent=(%.1f, %.1f, %.1f) actor=(%.1f, %.1f, %.1f)"),
				*TierName, Mesh ? *Mesh->GetName() : TEXT("none"),
				Bounds.Origin.X, Bounds.Origin.Y, Bounds.Origin.Z,
				Bounds.BoxExtent.X, Bounds.BoxExtent.Y, Bounds.BoxExtent.Z,
				OpenFloor.X, OpenFloor.Y, OpenFloor.Z);
		}
		BeginPhase(EPhase::StandingSettle, 0.75f);
		return;
	}

	USRCoverComponent* Cover = Marine->GetCoverComponent();
	if (!Cover)
	{
		Check(false, TEXT("cover component"), TEXT("the Marine has no cover component"));
		Finish();
		return;
	}

	// Track the vault clip through the arc: play count, the clip actually playing while
	// the cover state is Vaulting, and the frame it stops relative to the arc end.
	{
		const int32 SampledPlayCount = Marine->GetVaultAnimationPlayCount();
		const bool bSampledPlaying = Marine->IsVaultAnimationPlaying();
		const bool bSampledVaulting = Cover->GetCoverState() == ESRCoverState::Vaulting;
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
				AnimArcStartTime = TotalTime;
			}
			if (bSampledPlaying)
			{
				bPlayedDuringVaultArc = true;
				LastVaultPlayingTime = TotalTime;
			}
		}
		else if (bVaultActive)
		{
			bVaultActive = false;
			AnimArcEndTime = TotalTime;
		}
		if (bPlayedDuringVaultArc && !bSampledPlaying && VaultStoppedTime < 0.0f)
		{
			VaultStoppedTime = TotalTime;
		}
		if (bVaultStateSeen && !bVaultActive)
		{
			FinalVaultPlayCount = SampledPlayCount;
			bFinalVaultPlaying = bSampledPlaying;
			bVaultSettled = AnimArcEndTime >= 0.0f && TotalTime - AnimArcEndTime >= 0.15f;
		}
	}

	switch (Phase)
	{
	case EPhase::StandingSettle:
	{
		if (PhaseTime < PhaseDuration)
		{
			break;
		}
		const FVector ActorLocation = Marine->GetActorLocation();
		const float CapsuleBottom = ActorLocation.Z - Marine->GetCapsuleComponent()->GetScaledCapsuleHalfHeight();
		LogStep(TEXT("standing settled"), FString::Printf(TEXT("actor=(%.1f, %.1f, %.1f) capsule_bottom_z=%.1f"), ActorLocation.X, ActorLocation.Y, ActorLocation.Z, CapsuleBottom));
		// ActorLocation is the capsule centre about 96 cm above the floor. The body centre
		// is near the capsule bottom, so aim a few cm below the capsule centre.
		const FVector Focus = ActorLocation + FVector(0.0f, 0.0f, -4.0f);
		SetupCamera(Focus, FVector(360.0f, 0.0f, 20.0f), 58.0f);
		BeginPhase(EPhase::StandingFront, 0.20f);
		break;
	}

	case EPhase::StandingFront:
	{
		if (PhaseTime < PhaseDuration)
		{
			break;
		}
		RequestFrame(ShotPrefix + TEXT("Front.png"), bShotFront);
		bPhaseActed = true;
		if (bShotFront && !FScreenshotRequest::IsScreenshotRequested())
		{
			const FVector Focus = Marine->GetActorLocation() + FVector(0.0f, 0.0f, -4.0f);
			SetupCamera(Focus, FVector(0.0f, 360.0f, 20.0f), 58.0f);
			BeginPhase(EPhase::StandingSide, 0.20f);
		}
		break;
	}

	case EPhase::StandingSide:
	{
		if (PhaseTime < PhaseDuration)
		{
			break;
		}
		RequestFrame(ShotPrefix + TEXT("Side.png"), bShotSide);
		if (bShotSide && !FScreenshotRequest::IsScreenshotRequested())
		{
			const ASRCoverActor* Vault = VaultCover.Get();
			const FVector Focus = Vault->GetCoverOrigin() + FVector(0.0f, 0.0f, 185.0f);
			const FVector Offset = Vault->GetCoverRight() * 500.0f + Vault->GetCoverNormal() * 40.0f + FVector(0.0f, 0.0f, 240.0f);
			SetupCamera(Focus, Offset, 55.0f);
			BeginPhase(EPhase::VaultCamera, 0.25f);
		}
		break;
	}

	case EPhase::VaultCamera:
	{
		if (PhaseTime < PhaseDuration)
		{
			break;
		}
		const ASRCoverActor* Vault = VaultCover.Get();
		const FVector Stand = Vault->GetCoverOrigin() + Vault->GetCoverNormal() * 150.0f;
		PrepareMarineAt(FVector(Stand.X, Stand.Y, 100.0f), (-Vault->GetCoverNormal()).Rotation().Yaw);
		HoldMove(EKeys::W);
		LogStep(TEXT("approach vault cover"), FString::Printf(TEXT("cover=%s height=%.0f cm keys=W"), *Vault->GetActorNameOrLabel(), Vault->CoverHeight));
		BeginPhase(EPhase::EnterCover, 0.55f);
		break;
	}

	case EPhase::EnterCover:
	{
		if (!bPhaseActed && PhaseTime > 0.15f)
		{
			bPhaseActed = true;
			TapKey(EKeys::SpaceBar);
		}
		if (PhaseTime < PhaseDuration)
		{
			break;
		}
		const bool bInCover = Cover->IsInCover() && Cover->GetCurrentCover() == VaultCover.Get();
		Check(bInCover, TEXT("enter cover on the vault cover"),
			FString::Printf(TEXT("state=%s cover=%s"),
				*VaultStateName(Cover->GetCoverState()),
				Cover->GetCurrentCover() ? *Cover->GetCurrentCover()->GetActorNameOrLabel() : TEXT("none")));
		HoldMove(FKey());
		if (!bInCover)
		{
			Finish();
			return;
		}
		LogStep(TEXT("press vault"), FString::Printf(TEXT("keys=Space (in cover) %s"), *VaultStateName(Cover->GetCoverState())));
		TapKey(EKeys::SpaceBar);
		bVaultStarted = false;
		VaultEndTime = -1.0f;
		BeginPhase(EPhase::VaultFlight, 2.2f);
		break;
	}

	case EPhase::VaultFlight:
	{
		const ESRCoverState State = Cover->GetCoverState();
		if (!bVaultStarted && State == ESRCoverState::Vaulting)
		{
			bVaultStarted = true;
			VaultStartTime = TotalTime;
			LogStep(TEXT("vault started"), FString::Printf(TEXT("play count=%d rate=%.2f"), Marine->GetVaultAnimationPlayCount(), Marine->GetVaultAnimationPlayRate()));
		}
		const float VaultElapsed = bVaultStarted ? TotalTime - VaultStartTime : 0.0f;
		if (bVaultStarted)
		{
			if (!bShotVaultStart && VaultElapsed > 0.04f)
			{
				RequestFrame(ShotPrefix + TEXT("VaultStart.png"), bShotVaultStart);
			}
			else if (!bShotVaultEarly && VaultElapsed > 0.18f)
			{
				RequestFrame(ShotPrefix + TEXT("VaultEarly.png"), bShotVaultEarly);
			}
			else if (!bShotVaultMid && VaultElapsed > 0.36f)
			{
				RequestFrame(ShotPrefix + TEXT("VaultMid.png"), bShotVaultMid);
			}
			else if (!bShotVaultLate && VaultElapsed > 0.55f)
			{
				RequestFrame(ShotPrefix + TEXT("VaultLate.png"), bShotVaultLate);
			}

			if (VaultEndTime < 0.0f && State != ESRCoverState::Vaulting && VaultElapsed > 0.1f)
			{
				VaultEndTime = TotalTime;
				LogStep(TEXT("vault ended"), FString::Printf(TEXT("after %.2f s state=%s"), VaultEndTime - VaultStartTime, *VaultStateName(State)));
				// The Marine lands past the cover and faces away from the vault camera, so the
				// landing and idle frames move to the front-right of the Marine: the rifle held
				// across the chest and both hands stay in view.
				const FRotator Yaw(0.0f, Marine->GetActorRotation().Yaw, 0.0f);
				const FRotationMatrix YawMatrix(Yaw);
				const FVector Ahead = YawMatrix.GetScaledAxis(EAxis::X);
				const FVector Right = YawMatrix.GetScaledAxis(EAxis::Y);
				const FVector Focus = Marine->GetActorLocation() + FVector(0.0f, 0.0f, 24.0f);
				SetupCamera(Focus, Ahead * 240.0f + Right * 95.0f + FVector(0.0f, 0.0f, 22.0f), 48.0f);
				LogStep(TEXT("vault camera"), FString::Printf(TEXT("landing and idle frames: front-right of the Marine, focus=(%.1f, %.1f, %.1f) yaw=%.0f"),
					Focus.X, Focus.Y, Focus.Z, Yaw.Yaw));
			}
			if (VaultEndTime >= 0.0f)
			{
				const float SinceEnd = TotalTime - VaultEndTime;
				if (!bShotVaultLanding && bShotVaultLate && SinceEnd > 0.10f)
				{
					RequestFrame(ShotPrefix + TEXT("VaultLanding.png"), bShotVaultLanding);
				}
				else if (!bShotVaultIdle && bShotVaultLanding && SinceEnd > 0.65f)
				{
					RequestFrame(ShotPrefix + TEXT("VaultIdle.png"), bShotVaultIdle);
				}
			}
		}

		const bool bVaultFinished = VaultEndTime >= 0.0f && PhaseTime >= PhaseDuration;
		if (bShotVaultIdle && !FScreenshotRequest::IsScreenshotRequested())
		{
			// Keep the capture camera and the idle pose alive for a short settle before
			// quitting, so the last screenshot is written from this view.
			BeginPhase(EPhase::VaultSettle, 0.30f);
		}
		else if (bVaultFinished)
		{
			CheckVaultAnimation();
			Finish();
		}
		break;
	}

	case EPhase::VaultSettle:
	{
		if (PhaseTime < PhaseDuration)
		{
			break;
		}
		CheckVaultAnimation();
		Finish();
		break;
	}

	case EPhase::WaitForPawn:
	case EPhase::Finished:
	default:
		break;
	}
}

void ASRArmorCaptureTest::SetKey(const FKey& Key, bool bDown)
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

void ASRArmorCaptureTest::TapKey(const FKey& Key)
{
	SetKey(Key, true);
	if (DownKeys.Contains(Key))
	{
		TapKeys.AddUnique(Key);
	}
}

void ASRArmorCaptureTest::HoldMove(const FKey& Key)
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

void ASRArmorCaptureTest::ReleaseAllInput()
{
	TArray<FKey> ToRelease = DownKeys;
	TapKeys.Reset();
	MoveKey = FKey();
	for (const FKey& Key : ToRelease)
	{
		SetKey(Key, false);
	}
}

void ASRArmorCaptureTest::ProcessTapReleases()
{
	TArray<FKey> ToRelease = MoveTemp(TapKeys);
	TapKeys.Reset();
	for (const FKey& Key : ToRelease)
	{
		SetKey(Key, false);
	}
}

void ASRArmorCaptureTest::PrepareMarineAt(const FVector& Location, float YawDegrees)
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
	Marine->SetActorLocation(Location, false);
	Marine->SetActorRotation(FRotator(0.0f, YawDegrees, 0.0f));
	if (AController* Controller = Marine->GetController())
	{
		Controller->SetControlRotation(FRotator(0.0f, YawDegrees, 0.0f));
	}
}

APlayerController* ASRArmorCaptureTest::GetPC() const
{
	return Marine.IsValid() ? Cast<APlayerController>(Marine->GetController()) : nullptr;
}

ASRCoverActor* ASRArmorCaptureTest::FindCoverByLabel(const FString& Fragment) const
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

void ASRArmorCaptureTest::CheckVaultAnimation()
{
	if (!Marine.IsValid())
	{
		return;
	}
	const USRCoverComponent* Cover = Marine->GetCoverComponent();
	const int32 FinalPlayCount = Marine->GetVaultAnimationPlayCount();
	const bool bPlaying = Marine->IsVaultAnimationPlaying();
	LogStep(TEXT("vault final"), FString::Printf(TEXT("actor=(%.1f, %.1f, %.1f) state=%s playing=%s play_count=%d"),
		Marine->GetActorLocation().X, Marine->GetActorLocation().Y, Marine->GetActorLocation().Z,
		Cover ? *VaultStateName(Cover->GetCoverState()) : TEXT("none"),
		bPlaying ? TEXT("yes") : TEXT("no"), FinalPlayCount));

	const float ArcSeen = (AnimArcEndTime >= 0.0f && AnimArcStartTime >= 0.0f)
		? AnimArcEndTime - AnimArcStartTime : -1.0f;
	const float Played = (LastVaultPlayingTime >= 0.0f && AnimArcStartTime >= 0.0f)
		? LastVaultPlayingTime - AnimArcStartTime : -1.0f;
	const float ArcEndGap = (AnimArcEndTime >= 0.0f && LastVaultPlayingTime >= 0.0f)
		? AnimArcEndTime - LastVaultPlayingTime : -1.0f;
	const float StopDelay = (VaultStoppedTime >= 0.0f && AnimArcEndTime >= 0.0f)
		? VaultStoppedTime - AnimArcEndTime : -1.0f;
	const FString Clip = VaultClipName.IsEmpty() ? FString(TEXT("no vault clip")) : VaultClipName;
	const FString Asset = VaultAssetName.IsEmpty() || VaultAssetName == VaultClipName
		? FString() : FString::Printf(TEXT(" via %s"), *VaultAssetName);
	const FString Detail = FString::Printf(
		TEXT("%s on %s%s, play count %d -> %d for one vault, played %.2f s, arc seen %.2f s, stopped %.2f s vs arc end, idle frame %s, playing after settle: %s"),
		*Clip, *CaptureTag, *Asset, PlayCountBefore, FinalPlayCount, Played, ArcSeen, StopDelay,
		bShotVaultIdle ? TEXT("yes") : TEXT("no"), bPlaying ? TEXT("yes") : TEXT("no"));

	Check(bVaultStateSeen && PlayCountBefore >= 0 && FinalPlayCount == PlayCountBefore + 1
			&& bPlayedDuringVaultArc && VaultClipName == TEXT("AS_Vault"),
		TEXT("vault plays AS_Vault once for the vault"), Detail);
	Check(bVaultStateSeen && bPlayedDuringVaultArc && bVaultSettled && !bPlaying
			&& ArcSeen > 0.6f && ArcSeen < 1.0f
			&& ArcEndGap >= -0.05f && ArcEndGap <= 0.15f
			&& StopDelay >= -0.05f && StopDelay <= 0.15f,
		TEXT("vault stops AS_Vault with the arc"), Detail);
	Check(VaultEndTime >= 0.0f && (!Cover || Cover->GetCoverState() != ESRCoverState::Vaulting), TEXT("vault completes"),
		FString::Printf(TEXT("state=%s ended=%s"), Cover ? *VaultStateName(Cover->GetCoverState()) : TEXT("none"),
			VaultEndTime >= 0.0f ? TEXT("yes") : TEXT("no")));
	Check(bShotVaultIdle && !bPlaying, TEXT("vault returns to idle"),
		FString::Printf(TEXT("idle frame=%s still playing=%s"),
			bShotVaultIdle ? TEXT("yes") : TEXT("no"), bPlaying ? TEXT("yes") : TEXT("no")));
}

void ASRArmorCaptureTest::Check(bool bCondition, const FString& Step, const FString& Detail)
{
	++Checks;
	const FString Line = FString::Printf(TEXT("%s  %-42s %s"), bCondition ? TEXT("PASS") : TEXT("FAIL"), *Step, *Detail);
	Results.Add(Line);
	if (bCondition)
	{
		UE_LOG(LogAetherwakeEmpires, Log, TEXT("[ArmorCapture] %s"), *Line);
	}
	else
	{
		++Failures;
		UE_LOG(LogAetherwakeEmpires, Error, TEXT("[ArmorCapture] %s"), *Line);
	}
}

void ASRArmorCaptureTest::LogStep(const FString& Step, const FString& Detail)
{
	const FString Line = FString::Printf(TEXT("STEP  %5.2fs  %-26s %s"), TotalTime, *Step, *Detail);
	Results.Add(Line);
	UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[ArmorCapture] %s"), *Line);
}

void ASRArmorCaptureTest::Finish()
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
	UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[ArmorCapture] %s"), *Summary);
	const FString ReportPath = FPaths::ProjectSavedDir() / FString::Printf(TEXT("ArmorCapture_%sReport.txt"), *CaptureTag);
	FFileHelper::SaveStringToFile(FString::Join(Results, TEXT("\n")) + TEXT("\n"), *ReportPath);
	UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[ArmorCapture] report written to %s"), *ReportPath);
	if (APlayerController* PC = UGameplayStatics::GetPlayerController(this, 0))
	{
		UKismetSystemLibrary::QuitGame(this, PC, EQuitPreference::Quit, false);
	}
	else
	{
		FPlatformMisc::RequestExit(false);
	}
}
