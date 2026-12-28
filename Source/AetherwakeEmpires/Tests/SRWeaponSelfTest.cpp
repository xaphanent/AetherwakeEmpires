#include "Tests/SRWeaponSelfTest.h"

#include "Tests/SRTestInput.h"

#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerInput.h"
#include "HAL/PlatformMisc.h"
#include "Kismet/GameplayStatics.h"
#include "Kismet/KismetSystemLibrary.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Player/SRMarineCharacter.h"
#include "SRTunables.h"
#include "AetherwakeEmpires.h"
#include "Game/SRShootTarget.h"
#include "Weapons/SRImpactEffect.h"
#include "Weapons/SRTracer.h"
#include "Weapons/SRWeaponBase.h"

ASRWeaponSelfTest::ASRWeaponSelfTest()
{
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.TickInterval = 0.0f;
}

void ASRWeaponSelfTest::BeginPlay()
{
	Super::BeginPlay();

	Results.Reset();
	UE_LOG(LogAetherwakeEmpires, Warning, TEXT("SR weapon self-test starting (real key input)."));
}

void ASRWeaponSelfTest::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);

	if (bFinished)
	{
		return;
	}

	TotalTime += DeltaSeconds;
	PhaseTime += DeltaSeconds;

	if (TotalTime > 25.0f)
	{
		Check(false, TEXT("self-test timeout"), TEXT("the sequence did not complete in 25 s"));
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
			if (PhaseTime > 5.0f)
			{
				Check(false, TEXT("weapon"), TEXT("the Marine has no equipped weapon"));
				Finish();
			}
			return;
		}
	}

	APlayerController* PC = GetPC();
	if (!PC)
	{
		if (PhaseTime > 5.0f)
		{
			Check(false, TEXT("player controller"), TEXT("the Marine has no local player controller to send keys to"));
			Finish();
		}
		return;
	}

	if (Phase == EPhase::HipFire || Phase == EPhase::AimFire)
	{
		MaxSpreadDuringBurst = FMath::Max(MaxSpreadDuringBurst, Weapon->GetSpreadDegrees());

		if (UWorld* World = GetWorld())
		{
			for (TActorIterator<ASRTracer> It(World); It; ++It)
			{
				bSawTracer = true;
			}
			for (TActorIterator<ASRImpactEffect> It(World); It; ++It)
			{
				bSawImpact = true;
			}
		}
	}

	const USRTunables& Settings = USRTunables::Get();

	switch (Phase)
	{
	case EPhase::WaitForPawn:
	{
		ReleaseAllInput();
		if (UCharacterMovementComponent* Move = Marine->GetCharacterMovement())
		{
			Move->StopMovementImmediately();
			Move->SetMovementMode(MOVE_Walking);
		}

		Marine->SetActorLocation(FVector(-800.0f, 0.0f, 100.0f), false);
		Marine->SetActorRotation(FRotator::ZeroRotator);
		PC->SetControlRotation(FRotator::ZeroRotator);

		AmmoAtBurstStart = Weapon->GetCurrentAmmo();
		PitchAtBurstStart = PC->GetControlRotation().Pitch;
		MaxSpreadDuringBurst = 0.0f;
		bSawTracer = false;
		bSawImpact = false;

		LogStep(TEXT("hip fire"), FString::Printf(TEXT("keys=LMB  ammo=%d spread=%.2f deg facing east"),
			AmmoAtBurstStart, Weapon->GetSpreadDegrees()));
		SetKeyDown(EKeys::LeftMouseButton, true);
		BeginPhase(EPhase::HipFire, 1.0f);
		break;
	}

	case EPhase::HipFire:
	{
		if (PhaseTime < PhaseDuration)
		{
			break;
		}

		SetKeyDown(EKeys::LeftMouseButton, false);

		const int32 Fired = AmmoAtBurstStart - Weapon->GetCurrentAmmo();
		const float PitchGain = FRotator::NormalizeAxis(PC->GetControlRotation().Pitch - PitchAtBurstStart);
		LogStep(TEXT("hip fire result"), FString::Printf(TEXT("shots=%d pitch=+%.2f deg max_spread=%.2f deg tracer=%s impact=%s"),
			Fired, PitchGain, MaxSpreadDuringBurst, bSawTracer ? TEXT("yes") : TEXT("no"), bSawImpact ? TEXT("yes") : TEXT("no")));

		Check(Fired >= 8, TEXT("real input: LMB fires the rifle"), FString::Printf(TEXT("fired %d rounds in 1.0 s"), Fired));
		Check(PitchGain >= 1.0f, TEXT("recoil moves the aim up"), FString::Printf(TEXT("aim pitch rose %.2f deg"), PitchGain));
		Check(MaxSpreadDuringBurst > Settings.RifleSpreadDegrees + 0.3f, TEXT("spread grows with sustained fire"),
			FString::Printf(TEXT("spread reached %.2f deg from %.2f deg"), MaxSpreadDuringBurst, Settings.RifleSpreadDegrees));
		Check(bSawTracer, TEXT("tracer spawned"), bSawTracer ? TEXT("a tracer actor was in the world") : TEXT("no tracer actor found"));
		Check(bSawImpact, TEXT("impact flash spawned"), bSawImpact ? TEXT("an impact actor was in the world") : TEXT("no impact actor found"));
		Check(Weapon->GetLastHitTime() > 0.0f, TEXT("shots hit the room"),
			FString::Printf(TEXT("last hit at %.2f s"), Weapon->GetLastHitTime()));

		BeginPhase(EPhase::Settle, 1.6f);
		break;
	}

	case EPhase::Settle:
	{
		if (PhaseTime < PhaseDuration)
		{
			break;
		}

		BeginPhase(EPhase::Aim, 0.6f);
		SetKeyDown(EKeys::RightMouseButton, true);
		LogStep(TEXT("aim down sights"), FString::Printf(TEXT("keys=RMB  spread=%.2f deg"), Weapon->GetSpreadDegrees()));
		break;
	}

	case EPhase::Aim:
	{
		if (PhaseTime < PhaseDuration)
		{
			break;
		}

		const float Fov = Marine->GetCameraFov();
		const float AimSpread = Weapon->GetSpreadDegrees();
		LogStep(TEXT("aim result"), FString::Printf(TEXT("aim=%s fov=%.1f spread=%.2f deg"),
			Marine->IsAiming() ? TEXT("on") : TEXT("off"), Fov, AimSpread));

		Check(Marine->IsAiming(), TEXT("real input: RMB aims"),
			FString::Printf(TEXT("bIsAiming=%s after the RMB press"), Marine->IsAiming() ? TEXT("true") : TEXT("false")));
		Check(FMath::Abs(Fov - Settings.AimFov) < 4.0f, TEXT("ADS narrows the field of view"),
			FString::Printf(TEXT("fov=%.1f, aim fov=%.1f"), Fov, Settings.AimFov));
		Check(AimSpread <= Settings.RifleAimSpreadDegrees + 0.15f, TEXT("aim shrinks the spread"),
			FString::Printf(TEXT("spread=%.2f deg, aim spread=%.2f deg"), AimSpread, Settings.RifleAimSpreadDegrees));

		// Pull back to level, as a player would after the recoil climb, so the aimed
		// burst still hits the far wall.
		PC->SetControlRotation(FRotator::ZeroRotator);

		AmmoAtBurstStart = Weapon->GetCurrentAmmo();
		MaxSpreadDuringBurst = 0.0f;
		bSawTracer = false;
		bSawImpact = false;
		LogStep(TEXT("aimed fire"), FString::Printf(TEXT("keys=LMB+RMB  ammo=%d, aim pulled back to level"), AmmoAtBurstStart));
		SetKeyDown(EKeys::LeftMouseButton, true);
		BeginPhase(EPhase::AimFire, 0.8f);
		break;
	}

	case EPhase::AimFire:
	{
		if (PhaseTime < PhaseDuration)
		{
			break;
		}

		SetKeyDown(EKeys::LeftMouseButton, false);
		const int32 Fired = AmmoAtBurstStart - Weapon->GetCurrentAmmo();
		LogStep(TEXT("aimed fire result"), FString::Printf(TEXT("shots=%d max_spread=%.2f deg tracer=%s impact=%s"),
			Fired, MaxSpreadDuringBurst, bSawTracer ? TEXT("yes") : TEXT("no"), bSawImpact ? TEXT("yes") : TEXT("no")));

		Check(Fired >= 6, TEXT("aimed fire also shoots"), FString::Printf(TEXT("fired %d rounds in 0.8 s"), Fired));
		Check(bSawTracer, TEXT("aimed fire shows tracers"), bSawTracer ? TEXT("tracers seen") : TEXT("no tracer actor found"));
		Check(bSawImpact, TEXT("aimed fire shows impacts"), bSawImpact ? TEXT("impacts seen") : TEXT("no impact actor found"));

		SetKeyDown(EKeys::RightMouseButton, false);
		BeginPhase(EPhase::Recover, 1.5f);
		break;
	}

	case EPhase::Recover:
	{
		if (PhaseTime < PhaseDuration)
		{
			break;
		}

		const float RecoveredSpread = Weapon->GetSpreadDegrees();
		const float Fov = Marine->GetCameraFov();
		LogStep(TEXT("recover result"), FString::Printf(TEXT("aim=%s fov=%.1f spread=%.2f deg"),
			Marine->IsAiming() ? TEXT("on") : TEXT("off"), Fov, RecoveredSpread));

		Check(!Marine->IsAiming(), TEXT("release ends aim"),
			FString::Printf(TEXT("bIsAiming=%s after the RMB release"), Marine->IsAiming() ? TEXT("true") : TEXT("false")));
		Check(RecoveredSpread <= Settings.RifleSpreadDegrees + 0.25f, TEXT("spread recovers after firing"),
			FString::Printf(TEXT("spread=%.2f deg, hip spread=%.2f deg"), RecoveredSpread, Settings.RifleSpreadDegrees));
		Check(Fov >= Settings.BaseFov - 4.0f, TEXT("field of view returns"),
			FString::Printf(TEXT("fov=%.1f, base fov=%.1f"), Fov, Settings.BaseFov));

		// Step west of cover G, then turn west to the target boards and put a burst into one.
		Marine->SetActorLocation(FVector(-1200.0f, 0.0f, 100.0f), false);
		// Aim at the body centre. The top edge is too close to the spread cone, and a
		// rocked board moves the edge, so a top-edge burst can miss the kill hit.
		PC->SetControlRotation(FRotator(-7.0f, 180.0f, 0.0f));
		CaptureTargetBaselines();
		BeginPhase(EPhase::TargetAim, 0.5f);
		break;
	}

	case EPhase::TargetAim:
	{
		if (PhaseTime < PhaseDuration)
		{
			break;
		}

		AmmoAtBurstStart = Weapon->GetCurrentAmmo();
		LogStep(TEXT("target fire"), FString::Printf(TEXT("keys=LMB  ammo=%d, firing west at the boards"), AmmoAtBurstStart));
		SetKeyDown(EKeys::LeftMouseButton, true);
		BeginPhase(EPhase::TargetFire, 1.0f);
		break;
	}

	case EPhase::TargetFire:
	{
		if (UWorld* World = GetWorld())
		{
			for (TActorIterator<ASRShootTarget> It(World); It; ++It)
			{
				const FLinearColor Color = It->GetCurrentColor();
				const int32* FlashBase = TargetFlashBaseline.Find(*It);
				const int32 FlashBaseline = FlashBase ? *FlashBase : 0;
				const int32 FlashShownNow = It->GetWhiteHitFlashShownCount();
				if ((It->IsFlashing() && Color.R > 0.99f && Color.G > 0.99f && Color.B > 0.99f)
					|| FlashShownNow > FlashBaseline)
				{
					bSawTargetFlash = true;
				}
				// Read the target's latched actual pivot pitch. A skipped frame does not count
				// a curve peak that the pivot never reached, and a peak from before the burst
				// cannot satisfy this burst.
				const float* RockBase = TargetRockBaseline.Find(*It);
				const float RockBaseline = RockBase ? *RockBase : 0.0f;
				const float RockPeakNow = It->GetHitReactPeakPitch();
				if (RockPeakNow > RockBaseline)
				{
					MaxPivotPitchSeen = FMath::Max(MaxPivotPitchSeen, RockPeakNow);
				}
				if (It->IsAlive())
				{
					MaxPivotPitchSeen = FMath::Max(MaxPivotPitchSeen, FMath::Abs(It->GetPivotPitch()));
				}
				else
				{
					MaxFallPitchSeen = FMath::Max(MaxFallPitchSeen, FMath::Abs(It->GetPivotPitch()));
				}
			}
		}

		if (PhaseTime < PhaseDuration)
		{
			break;
		}

		SetKeyDown(EKeys::LeftMouseButton, false);
		const int32 Fired = AmmoAtBurstStart - Weapon->GetCurrentAmmo();
		int32 Down = 0;
		if (UWorld* World = GetWorld())
		{
			for (TActorIterator<ASRShootTarget> It(World); It; ++It)
			{
				if (!It->IsAlive())
				{
					++Down;
					DroppedTarget = *It;
				}
			}
		}
		LogStep(TEXT("target fire result"), FString::Printf(TEXT("shots=%d targets_down=%d flash=%s"),
			Fired, Down, bSawTargetFlash ? TEXT("yes") : TEXT("no")));
		Check(Fired > 0 && Down > 0, TEXT("targets take rifle damage"),
			FString::Printf(TEXT("%d targets down after %d rounds"), Down, Fired));
		Check(bSawTargetFlash, TEXT("hit flashes the target white"),
			bSawTargetFlash ? TEXT("white flash seen on a target") : TEXT("no white flash seen"));
		Check(MaxPivotPitchSeen > 3.0f, TEXT("hit rocks the target on its pivot"),
			FString::Printf(TEXT("pivot pitch reached %.1f deg"), MaxPivotPitchSeen));
		Check(MaxFallPitchSeen > 45.0f, TEXT("downed target falls over"),
			FString::Printf(TEXT("pivot pitch reached %.1f deg while down"), MaxFallPitchSeen));
		Check(DroppedTarget.IsValid(), TEXT("a target drops"),
			DroppedTarget.IsValid() ? *DroppedTarget->GetName() : TEXT("no target dropped"));

		BeginPhase(EPhase::TargetWait, 2.6f);
		break;
	}

	case EPhase::TargetWait:
	{
		if (PhaseTime < PhaseDuration)
		{
			break;
		}

		Check(DroppedTarget.IsValid() && DroppedTarget->IsAlive(), TEXT("dropped target returns"),
			DroppedTarget.IsValid() ? FString::Printf(TEXT("%s alive %.1f s after it dropped"), *DroppedTarget->GetName(), PhaseTime)
				: TEXT("no target to check"));
		Check(DroppedTarget.IsValid() && DroppedTarget->IsAlive() && FMath::Abs(DroppedTarget->GetPivotPitch()) < 5.0f,
			TEXT("target stands back up"),
			DroppedTarget.IsValid() ? FString::Printf(TEXT("pivot %.1f deg after the respawn"), DroppedTarget->GetPivotPitch())
				: TEXT("no target to check"));

		BeginPhase(EPhase::Finished, 0.0f);
		Finish();
		break;
	}

	case EPhase::Finished:
	default:
		break;
	}
}

void ASRWeaponSelfTest::BeginPhase(EPhase NewPhase, float Duration)
{
	Phase = NewPhase;
	PhaseTime = 0.0f;
	PhaseDuration = Duration;
}

void ASRWeaponSelfTest::Check(bool bCondition, const FString& Step, const FString& Detail)
{
	++Checks;

	const FString Line = FString::Printf(TEXT("%s  %-42s %s"), bCondition ? TEXT("PASS") : TEXT("FAIL"), *Step, *Detail);
	Results.Add(Line);

	if (bCondition)
	{
		UE_LOG(LogAetherwakeEmpires, Log, TEXT("[WeaponTest] %s"), *Line);
	}
	else
	{
		++Failures;
		UE_LOG(LogAetherwakeEmpires, Error, TEXT("[WeaponTest] %s"), *Line);
	}
}

void ASRWeaponSelfTest::LogStep(const FString& Step, const FString& Detail)
{
	const FString Line = FString::Printf(TEXT("STEP  %5.2fs  %-26s %s"), TotalTime, *Step, *Detail);
	Results.Add(Line);
	UE_LOG(LogAetherwakeEmpires, Log, TEXT("[WeaponTest] %s"), *Line);
}

void ASRWeaponSelfTest::Finish()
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
		UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[WeaponTest] %s"), *Summary);
	}
	else
	{
		UE_LOG(LogAetherwakeEmpires, Error, TEXT("[WeaponTest] %s"), *Summary);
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

void ASRWeaponSelfTest::CaptureTargetBaselines()
{
	TargetFlashBaseline.Reset();
	TargetRockBaseline.Reset();
	if (UWorld* World = GetWorld())
	{
		for (TActorIterator<ASRShootTarget> It(World); It; ++It)
		{
			TargetFlashBaseline.Add(*It, It->GetWhiteHitFlashShownCount());
			TargetRockBaseline.Add(*It, It->GetHitReactPeakPitch());
		}
	}
}

void ASRWeaponSelfTest::WriteReport() const
{
	const FString Path = FPaths::ProjectSavedDir() / TEXT("WeaponTestReport.txt");
	FFileHelper::SaveStringToFile(FString::Join(Results, TEXT("\n")) + TEXT("\n"), *Path);
	UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[WeaponTest] report written to %s"), *Path);
}

APlayerController* ASRWeaponSelfTest::GetPC() const
{
	if (!Marine.IsValid())
	{
		return nullptr;
	}
	return Cast<APlayerController>(Marine->GetController());
}

void ASRWeaponSelfTest::SetKeyDown(const FKey& Key, bool bDown)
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

void ASRWeaponSelfTest::ReleaseAllInput()
{
	TArray<FKey> ToRelease = DownKeys;
	for (const FKey& Key : ToRelease)
	{
		SetKeyDown(Key, false);
	}
	DownKeys.Reset();
}
