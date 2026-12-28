#include "Tests/SRProjectileSelfTest.h"

#include "Tests/SRTestInput.h"

#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Game/SRShootTarget.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerController.h"
#include "HAL/PlatformMisc.h"
#include "Kismet/GameplayStatics.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Kismet/KismetSystemLibrary.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Player/SRMarineCharacter.h"
#include "SRTunables.h"
#include "AetherwakeEmpires.h"
#include "UnrealClient.h"
#include "Weapons/SRProjectile.h"
#include "Weapons/SRWeaponBase.h"

ASRProjectileSelfTest::ASRProjectileSelfTest()
{
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.TickInterval = 0.0f;
}

void ASRProjectileSelfTest::BeginPlay()
{
	Super::BeginPlay();

	Results.Reset();
	bReproMode = FParse::Param(FCommandLine::Get(), TEXT("SRFirstBoltRepro"));
	bRecoilWrapMode = FParse::Param(FCommandLine::Get(), TEXT("SRRecoilWrapTest"));
	bCaptureMode = FParse::Param(FCommandLine::Get(), TEXT("SRProjectileCapture"));
	bCaptureADS = bCaptureMode && FParse::Param(FCommandLine::Get(), TEXT("SRProjectileCaptureADS"));
	UE_LOG(LogAetherwakeEmpires, Warning, TEXT("SR projectile self-test starting%s."),
		bRecoilWrapMode ? TEXT(" (recoil yaw wrap)") : (bReproMode ? TEXT(" (first-bolt reproduction)") : (bCaptureMode ? TEXT(" (capture)") : TEXT(" (real key input)"))));
}

void ASRProjectileSelfTest::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);

	if (bFinished)
	{
		return;
	}

	TotalTime += DeltaSeconds;
	PhaseTime += DeltaSeconds;

	if (TotalTime > 15.0f)
	{
		Check(false, TEXT("self-test timeout"), TEXT("the sequence did not complete in 15 s"));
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
	}

	if (!Weapon.IsValid())
	{
		Weapon = Marine->GetEquippedWeapon();
		if (!Weapon.IsValid())
		{
			return;
		}
	}

	APlayerController* PC = GetPC();
	if (!PC)
	{
		return;
	}

	if (bRecoilWrapMode)
	{
		TickRecoilWrap();
		return;
	}

	if (bReproMode)
	{
		TickFirstBoltRepro(DeltaSeconds);
		return;
	}

	if (Phase == EPhase::Fire || Phase == EPhase::Settle)
	{
		for (TActorIterator<ASRProjectile> It(GetWorld()); It; ++It)
		{
			bSawProjectile = true;
			if (bCaptureMode && !bCaptureRequested && GEngine && GEngine->GameViewport)
			{
				CaptureBoltDistance = FVector::Dist(It->GetActorLocation(), Marine->GetPawnViewLocation());
				if (CaptureBoltDistance >= 680.0f && CaptureBoltDistance <= 780.0f)
				{
					const FString ShotPath = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / TEXT("ProjectileCapture.png"));
					FScreenshotRequest::RequestScreenshot(ShotPath, false, false);
					bCaptureRequested = true;
					UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[ProjectileCapture] frame requested with bolt %.1f cm from eye to %s"),
						CaptureBoltDistance, *ShotPath);
				}
			}
		}
	}

	switch (Phase)
	{
	case EPhase::WaitForPawn:
	{
		ReleaseAllInput();

		Marine->SetActorLocation(FVector(bCaptureMode ? -1000.0f : -1200.0f, 0.0f, 100.0f), false);
		Marine->SetActorRotation(FRotator::ZeroRotator);
		PC->SetControlRotation(FRotator(bCaptureMode ? 1.0f : -3.0f, 180.0f, 0.0f));
		if (bCaptureADS)
		{
			SetKeyDown(EKeys::RightMouseButton, true);
		}

		AmmoAtStart = Weapon->GetCurrentAmmo();
		LogStep(TEXT("aim west"), FString::Printf(TEXT("ammo=%d, facing the target boards"), AmmoAtStart));
		BeginPhase(EPhase::Aim, 0.6f);
		break;
	}

	case EPhase::Aim:
	{
		if (PhaseTime < PhaseDuration)
		{
			break;
		}

		PitchAtStart = PC->GetControlRotation().Pitch;
		SetKeyDown(EKeys::LeftMouseButton, true);
		LogStep(TEXT("fire"), TEXT("keys=LMB"));
		BeginPhase(EPhase::Fire, 1.0f);
		break;
	}

	case EPhase::Fire:
	{
		if (PhaseTime < PhaseDuration)
		{
			break;
		}

		SetKeyDown(EKeys::LeftMouseButton, false);
		Fired = AmmoAtStart - Weapon->GetCurrentAmmo();
		LogStep(TEXT("release"), FString::Printf(TEXT("shots=%d, waiting for the bolts"), Fired));
		BeginPhase(EPhase::Settle, 0.6f);
		break;
	}

	case EPhase::Settle:
	{
		if (PhaseTime < PhaseDuration)
		{
			break;
		}

		int32 Down = 0;
		for (TActorIterator<ASRShootTarget> It(GetWorld()); It; ++It)
		{
			Down += It->IsAlive() ? 0 : 1;
		}

		const float PitchGain = FRotator::NormalizeAxis(PC->GetControlRotation().Pitch - PitchAtStart);
		LogStep(TEXT("result"), FString::Printf(TEXT("shots=%d pitch=+%.2f deg projectile=%s targets_down=%d"),
			Fired, PitchGain, bSawProjectile ? TEXT("yes") : TEXT("no"), Down));

		Check(Fired >= 2, TEXT("projectile weapon fires"),
			FString::Printf(TEXT("fired %d rounds in 1.0 s"), Fired));
		Check(bSawProjectile, TEXT("projectile spawns"),
			bSawProjectile ? TEXT("a bolt actor was in the world") : TEXT("no bolt actor found"));
		if (!bCaptureMode)
		{
			Check(Down >= 1, TEXT("projectile drops a target"),
				FString::Printf(TEXT("%d targets down after %d rounds"), Down, Fired));
		}
		Check(PitchGain >= 0.5f, TEXT("projectile weapon returns the kick"),
			FString::Printf(TEXT("aim pitch rose %.2f deg"), PitchGain));
		if (bCaptureMode)
		{
			Check(bCaptureRequested, TEXT("frame saved with a bolt in flight"),
				bCaptureRequested ? FString::Printf(TEXT("screenshot requested with bolt %.1f cm from the eye"), CaptureBoltDistance)
					: TEXT("no screenshot request"));
		}

		BeginPhase(EPhase::Finished, 0.0f);
		Finish();
		break;
	}

	case EPhase::Finished:
	default:
		break;
	}
}

void ASRProjectileSelfTest::OnReproProjectileSpawned(ASRProjectile* Projectile)
{
	if (!Projectile)
	{
		return;
	}
	++ReproBoltCount;
	ReproBoltSpawn = Projectile->GetActorLocation();
	ReproBoltDirection = Projectile->GetVelocity().GetSafeNormal();
	ReproHitActor.Reset();
	Projectile->OnProjectileHit.AddUObject(this, &ASRProjectileSelfTest::OnReproProjectileHit);
}

void ASRProjectileSelfTest::OnReproProjectileHit(ASRProjectile* Projectile, AActor* HitActor, const FVector& HitPoint)
{
	ReproHitActor = HitActor ? HitActor->GetName() : TEXT("none");
	ReproHitPoint = HitPoint;
}

void ASRProjectileSelfTest::TickRecoilWrap()
{
	APlayerController* PC = GetPC();
	if (!PC || !Marine.IsValid() || !Weapon.IsValid())
	{
		return;
	}

	ReleaseAllInput();
	if (UCharacterMovementComponent* Move = Marine->GetCharacterMovement())
	{
		Move->StopMovementImmediately();
		Move->SetMovementMode(MOVE_None);
	}

	auto CheckExplicitWrap = [this, PC](const TCHAR* Step, float StartYaw, float YawAdd, float ExpectedYaw)
	{
		const float StartPitch = -3.0f;
		const float PitchAdd = 0.5f;
		PC->SetControlRotation(FRotator(StartPitch, StartYaw, 0.0f));
		Marine->AddRecoil(PitchAdd, YawAdd);
		const FRotator After = PC->GetControlRotation();
		const float ExpectedPitch = StartPitch + PitchAdd;
		const bool bPitchOk = FMath::Abs(After.Pitch - ExpectedPitch) <= 0.05f;
		const bool bYawAngleOk = FMath::Abs(FMath::FindDeltaAngleDegrees(After.Yaw, ExpectedYaw)) <= 0.05f;
		const bool bYawRawOk = FMath::Abs(After.Yaw - ExpectedYaw) <= 0.05f;
		Check(bPitchOk && bYawAngleOk && bYawRawOk, Step,
			FString::Printf(TEXT("yaw %.2f + %.2f gives %.2f (raw), expected %.2f (raw); pitch %.2f to %.2f, expected %.2f"),
				StartYaw, YawAdd, After.Yaw, ExpectedYaw, StartPitch, After.Pitch, ExpectedPitch));
	};

	CheckExplicitWrap(TEXT("AddRecoil wraps yaw near 359 to 0.50 deg"), 359.0f, 1.5f, 0.5f);
	CheckExplicitWrap(TEXT("AddRecoil keeps yaw near -1 at -2.50 deg"), -1.0f, -1.5f, -2.5f);
	CheckExplicitWrap(TEXT("AddRecoil crosses from -1 to 0.50 deg"), -1.0f, 1.5f, 0.5f);

	// Fire one real round with the control yaw just below 360, then check the returned
	// yaw stays wrapped near 0/-1 instead of holding an unwrapped value like 359.5.
	const float StartYaw = 359.0f;
	PC->SetControlRotation(FRotator(-3.0f, StartYaw, 0.0f));
	const int32 AmmoBefore = Weapon->GetCurrentAmmo();
	Weapon->StartFire();
	Weapon->StopFire();
	const FRotator After = PC->GetControlRotation();
	const USRTunables& Settings = USRTunables::Get();
	const float Scale = Marine->IsAiming() ? Settings.AimRecoilScale : 1.0f;
	const float MaxYaw = Settings.RecoilYawDegrees * Scale;
	const float DeltaYaw = FMath::FindDeltaAngleDegrees(StartYaw, After.Yaw);
	const float ExpectedWrappedYaw = FRotator::NormalizeAxis(StartYaw + DeltaYaw);
	const bool bShotFired = Weapon->GetCurrentAmmo() == AmmoBefore - 1;
	const bool bYawInRange = FMath::Abs(DeltaYaw) <= MaxYaw + 0.1f;
	const bool bYawWrapped = FMath::Abs(After.Yaw - ExpectedWrappedYaw) <= 0.1f;
	Check(bShotFired && bYawInRange && bYawWrapped, TEXT("fired shot near yaw 359 keeps yaw wrapped"),
		FString::Printf(TEXT("ammo %d to %d, yaw %.2f to %.2f (raw), kick delta %.2f deg (limit %.2f), expected wrapped %.2f"),
			AmmoBefore, Weapon->GetCurrentAmmo(), StartYaw, After.Yaw, DeltaYaw, MaxYaw, ExpectedWrappedYaw));

	Finish();
}

void ASRProjectileSelfTest::TickFirstBoltRepro(float DeltaSeconds)
{
	ReproTime += DeltaSeconds;
	APlayerController* PC = GetPC();
	if (!PC || !Marine.IsValid() || !Weapon.IsValid())
	{
		return;
	}

	if (!bReproBound)
	{
		Weapon->OnProjectileSpawned.AddUObject(this, &ASRProjectileSelfTest::OnReproProjectileSpawned);
		bReproBound = true;
	}

	switch (ReproPhase)
	{
	case EReproPhase::Setup:
	{
		ReleaseAllInput();
		if (UCharacterMovementComponent* Move = Marine->GetCharacterMovement())
		{
			Move->StopMovementImmediately();
			Move->SetMovementMode(MOVE_None);
		}
		Marine->SetActorLocation(FVector(-1200.0f, 0.0f, 147.0f), false, nullptr, ETeleportType::TeleportPhysics);
		Marine->SetActorRotation(FRotator(0.0f, 180.0f, 0.0f));
		PC->SetControlRotation(FRotator(80.0f, 180.0f, 0.0f));
		Weapon->StopFire();
		ReproHealthBefore = 0.0f;
		const FVector EyeSetup = Marine->GetPawnViewLocation();
		LogStep(TEXT("repro setup"), FString::Printf(TEXT("pawn Z=147, expected bolt spawn at eye view location %s"),
			*EyeSetup.ToCompactString()));
		ReproPhase = EReproPhase::Baseline;
		ReproTime = 0.0f;
		break;
	}

	case EReproPhase::Baseline:
	{
		if (ReproTime < 0.15f)
		{
			break;
		}

		ReproTarget = nullptr;
		float BestY = TNumericLimits<float>::Max();
		for (TActorIterator<ASRShootTarget> It(GetWorld()); It; ++It)
		{
			const float AbsY = FMath::Abs(It->GetActorLocation().Y);
			if (AbsY < BestY)
			{
				BestY = AbsY;
				ReproTarget = *It;
			}
		}

		ReproPressAim = FRotator(0.0f, 180.0f, 0.0f);
		if (ReproTarget.IsValid())
		{
			ReproPressAim = (ReproTarget->GetActorLocation() + FVector(0.0f, 0.0f, 60.0f)
				- Marine->GetPawnViewLocation()).Rotation();
			ReproPressAim.Roll = 0.0f;
			ReproHealthBefore = ReproTarget->GetHealth();
		}
		const float WrappedPitch = ReproPressAim.Pitch < 0.0f ? ReproPressAim.Pitch + 360.0f : ReproPressAim.Pitch;

		// Old Server_SetFiring clamped the raw 0..360 wire pitch before wrapping it.
		const FRotator OldHeld(FMath::Clamp(WrappedPitch, -80.0f, 80.0f), ReproPressAim.Yaw, 0.0f);
		PC->SetControlRotation(OldHeld);
		const FVector EyeAtRepro = Marine->GetPawnViewLocation();
		LogStep(TEXT("wrapped press aim"), FString::Printf(TEXT("press P=%.2f wraps to P=%.2f, old server-held P=%.2f, expected bolt spawn at eye %s"),
			ReproPressAim.Pitch, WrappedPitch, OldHeld.Pitch, *EyeAtRepro.ToCompactString()));

		ReproBoltCount = 0;
		Weapon->StartFire();
		Weapon->StopFire();
		LogStep(TEXT("old source"), FString::Printf(TEXT("old server-held P=%.2f: bolt from %s towards %s"),
			OldHeld.Pitch, *ReproBoltSpawn.ToCompactString(), *ReproBoltDirection.ToCompactString()));
		const bool bOldSpawnAtEye = FVector::Dist(ReproBoltSpawn, EyeAtRepro) < 0.5f;
		Check(ReproBoltCount == 1 && bOldSpawnAtEye && ReproBoltDirection.Z > 0.9f,
			TEXT("old source fires up from-held aim"),
			FString::Printf(TEXT("bolt from %s (spawn Z %.1f, eye Z %.1f, %s) towards %s (count %d)"),
				*ReproBoltSpawn.ToCompactString(), ReproBoltSpawn.Z, EyeAtRepro.Z,
				bOldSpawnAtEye ? TEXT("on eye line") : TEXT("off eye line"),
				*ReproBoltDirection.ToCompactString(), ReproBoltCount));

		// Let the old bolt clear the eye line before the fixed shot spawns there.
		ReproPhase = EReproPhase::WaitClear;
		ReproTime = 0.0f;
		break;
	}

	case EReproPhase::WaitClear:
	{
		if (ReproTime < 0.15f)
		{
			break;
		}

		// Send the wrapped 355.13 deg pitch used by the network press. The fixed path
		// decodes the wrapped wire angle before it sets the server aim and fires.
		const float WrappedPitch = 355.13f;
		ReproBoltCount = 0;
		ReproHitActor.Reset();
					Marine->Server_SetFiring(true, FRotator(WrappedPitch, 180.0f, 0.0f), 0, 0.0f);
		Weapon->StopFire();
		const FRotator HeldFixed = Marine->GetControlRotation();
		LogStep(TEXT("fixed shot"), FString::Printf(TEXT("raw wire P=%.2f Y=%.2f, server-held P=%.2f Y=%.2f"),
			WrappedPitch, ReproPressAim.Yaw, FRotator::NormalizeAxis(HeldFixed.Pitch),
			FRotator::NormalizeAxis(HeldFixed.Yaw)));
		LogStep(TEXT("fixed source"), FString::Printf(TEXT("Server_SetFiring and StartFire: bolt from %s towards %s"),
			*ReproBoltSpawn.ToCompactString(), *ReproBoltDirection.ToCompactString()));
		const FVector EyeNow = Marine->GetPawnViewLocation();
		const bool bFixedSpawnAtEye = FVector::Dist(ReproBoltSpawn, EyeNow) < 0.5f;
		Check(ReproBoltCount == 1 && bFixedSpawnAtEye && ReproBoltDirection.Z < 0.5f,
			TEXT("fixed source stops the up-going bolt"),
			FString::Printf(TEXT("bolt from %s (spawn Z %.1f, eye Z %.1f, %s) towards %s, server-held P=%.2f (count %d)"),
				*ReproBoltSpawn.ToCompactString(), ReproBoltSpawn.Z, EyeNow.Z,
				bFixedSpawnAtEye ? TEXT("on eye line") : TEXT("off eye line"),
				*ReproBoltDirection.ToCompactString(), FRotator::NormalizeAxis(HeldFixed.Pitch), ReproBoltCount));

		ReproPhase = EReproPhase::WaitForHit;
		ReproTime = 0.0f;
		break;
	}

	case EReproPhase::WaitForHit:
	{
		if (ReproTime < 0.5f)
		{
			break;
		}

		LogStep(TEXT("fixed hit"), FString::Printf(TEXT("hit %s at %s, board health now %.0f"),
			ReproHitActor.IsEmpty() ? TEXT("nothing") : *ReproHitActor, *ReproHitPoint.ToCompactString(),
			ReproTarget.IsValid() ? ReproTarget->GetHealth() : -1.0f));
		if (ReproTarget.IsValid())
		{
			const float HealthAfter = ReproTarget->GetHealth();
			LogStep(TEXT("board health"), FString::Printf(TEXT("%.0f to %.0f"), ReproHealthBefore, HealthAfter));
			const bool bFirstBoltHitBoard = ReproBoltCount == 1
				&& ReproHitActor == ReproTarget->GetName();
			Check(bFirstBoltHitBoard, TEXT("Server_SetFiring wrapped 355.13 sends the first bolt to the board"),
				FString::Printf(TEXT("%d bolts, first bolt hit %s at %s (board %s)"),
					ReproBoltCount, ReproHitActor.IsEmpty() ? TEXT("nothing") : *ReproHitActor,
					*ReproHitPoint.ToCompactString(), *ReproTarget->GetName()));
			Check(HealthAfter < ReproHealthBefore, TEXT("fixed bolt hits the board"),
				FString::Printf(TEXT("board health %.0f to %.0f"), ReproHealthBefore, HealthAfter));
		}
		else
		{
			Check(false, TEXT("fixed bolt hits the board"), TEXT("no shoot target found in the map"));
		}

		ReproPhase = EReproPhase::Done;
		Finish();
		break;
	}

	case EReproPhase::Done:
	default:
		break;
	}
}

void ASRProjectileSelfTest::BeginPhase(EPhase NewPhase, float Duration)
{
	Phase = NewPhase;
	PhaseTime = 0.0f;
	PhaseDuration = Duration;
}

void ASRProjectileSelfTest::Check(bool bCondition, const FString& Step, const FString& Detail)
{
	++Checks;

	const FString Line = FString::Printf(TEXT("%s  %-42s %s"), bCondition ? TEXT("PASS") : TEXT("FAIL"), *Step, *Detail);
	Results.Add(Line);

	if (bCondition)
	{
		UE_LOG(LogAetherwakeEmpires, Log, TEXT("[ProjectileTest] %s"), *Line);
	}
	else
	{
		++Failures;
		UE_LOG(LogAetherwakeEmpires, Error, TEXT("[ProjectileTest] %s"), *Line);
	}
}

void ASRProjectileSelfTest::LogStep(const FString& Step, const FString& Detail)
{
	const FString Line = FString::Printf(TEXT("STEP  %5.2fs  %-26s %s"), TotalTime, *Step, *Detail);
	Results.Add(Line);
	UE_LOG(LogAetherwakeEmpires, Log, TEXT("[ProjectileTest] %s"), *Line);
}

void ASRProjectileSelfTest::Finish()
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
		UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[ProjectileTest] %s"), *Summary);
	}
	else
	{
		UE_LOG(LogAetherwakeEmpires, Error, TEXT("[ProjectileTest] %s"), *Summary);
	}

	WriteReport();

	if (APlayerController* PC = UGameplayStatics::GetPlayerController(this, 0))
	{
		UKismetSystemLibrary::QuitGame(this, PC, EQuitPreference::Quit, false);
	}
	else
	{
		FPlatformMisc::RequestExit(false);
	}
}

void ASRProjectileSelfTest::WriteReport() const
{
	const FString Path = FPaths::ProjectSavedDir() / (bRecoilWrapMode ? TEXT("RecoilWrapTestReport.txt")
		: (bReproMode ? TEXT("FirstBoltReproReport.txt") : TEXT("ProjectileTestReport.txt")));
	FFileHelper::SaveStringToFile(FString::Join(Results, TEXT("\n")) + TEXT("\n"), *Path);
	UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[ProjectileTest] report written to %s"), *Path);
}

APlayerController* ASRProjectileSelfTest::GetPC() const
{
	if (!Marine.IsValid())
	{
		return nullptr;
	}
	return Cast<APlayerController>(Marine->GetController());
}

void ASRProjectileSelfTest::SetKeyDown(const FKey& Key, bool bDown)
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

void ASRProjectileSelfTest::ReleaseAllInput()
{
	TArray<FKey> ToRelease = DownKeys;
	for (const FKey& Key : ToRelease)
	{
		SetKeyDown(Key, false);
	}
	DownKeys.Reset();
}
