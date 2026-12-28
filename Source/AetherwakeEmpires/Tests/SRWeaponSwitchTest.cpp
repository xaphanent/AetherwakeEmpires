#include "Tests/SRWeaponSwitchTest.h"

#include "Engine/World.h"
#include "EngineUtils.h"
#include "Game/SRShootTarget.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerController.h"
#include "HAL/PlatformMisc.h"
#include "InputCoreTypes.h"
#include "Kismet/GameplayStatics.h"
#include "Kismet/KismetSystemLibrary.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Player/SRMarineCharacter.h"
#include "AetherwakeEmpires.h"
#include "Tests/SRTestInput.h"
#include "Weapons/SRPlasmaWeapon.h"
#include "Weapons/SRProjectile.h"
#include "Weapons/SRProjectileWeapon.h"
#include "Weapons/SRRifle.h"
#include "Weapons/SRWeaponBase.h"

ASRWeaponSwitchTest::ASRWeaponSwitchTest()
{
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.TickInterval = 0.0f;
}

void ASRWeaponSwitchTest::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);

	if (bFinished)
	{
		return;
	}

	TotalTime += DeltaSeconds;
	PhaseTime += DeltaSeconds;

	if (TotalTime > 30.0f)
	{
		Check(false, TEXT("switch test timeout"), TEXT("the sequence did not complete in 30 s"));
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

	APlayerController* PC = GetPC();
	if (!PC)
	{
		return;
	}

	switch (Phase)
	{
	case EPhase::WaitForPawn:
	{
		if (!Marine->GetEquippedWeapon())
		{
			return;
		}
		Weapon = Marine->GetEquippedWeapon();

		if (UCharacterMovementComponent* Move = Marine->GetCharacterMovement())
		{
			Move->StopMovementImmediately();
			Move->SetMovementMode(MOVE_Walking);
		}
		Marine->SetActorLocation(FVector(-800.0f, 0.0f, 100.0f), false);
		Marine->SetActorRotation(FRotator(0.0f, 180.0f, 0.0f));
		PC->SetControlRotation(FRotator(-5.0f, 180.0f, 0.0f));

		// With -SRPlasmaWeapon the blockout starts on the plasma family instead of the rifle.
		// One Q press must wrap it back to the rifle, not skip to another family.
		if (Weapon->IsA<ASRPlasmaWeapon>())
		{
			Check(true, TEXT("blockout starts with the plasma weapon"),
				*Weapon->GetClass()->GetName());
			TapKey(EKeys::Q);
			BeginPhase(EPhase::WrapToRifle, 0.5f);
			break;
		}

		Check(Weapon->IsA<ASRRifle>(), TEXT("blockout starts with the rifle"),
			*Weapon->GetClass()->GetName());

		AmmoAtBurstStart = Weapon->GetCurrentAmmo();
		TargetHealthAtBurstStart = LowestTargetHealth();
		LowestTargetHealthSeen = TargetHealthAtBurstStart;
		SetKey(EKeys::LeftMouseButton, true);
		BeginPhase(EPhase::RifleFire, 0.8f);
		break;
	}

	case EPhase::WrapToRifle:
	{
		if (PhaseTime < PhaseDuration)
		{
			break;
		}

		ASRWeaponBase* Now = Marine->GetEquippedWeapon();
		Check(Now && Now->IsA<ASRRifle>(), TEXT("Q wraps the plasma weapon back to the rifle"),
			Now ? FString::Printf(TEXT("plasma + Q gave %s"), *Now->GetClass()->GetName())
				: TEXT("no weapon after plasma + Q"));
		Finish();
		break;
	}

	case EPhase::RifleFire:
	{
		LowestTargetHealthSeen = FMath::Min(LowestTargetHealthSeen, LowestTargetHealth());
		if (PhaseTime < PhaseDuration)
		{
			break;
		}

		SetKey(EKeys::LeftMouseButton, false);
		const int32 Fired = AmmoAtBurstStart - Weapon->GetCurrentAmmo();
		Check(Fired > 0, TEXT("rifle fires with real input"),
			FString::Printf(TEXT("fired %d rounds in %.1f s"), Fired, PhaseDuration));
		Check(LowestTargetHealthSeen < TargetHealthAtBurstStart, TEXT("rifle damages a board"),
			FString::Printf(TEXT("lowest board health %.0f to %.0f"), TargetHealthAtBurstStart, LowestTargetHealthSeen));

		TapKey(EKeys::Q);
		BeginPhase(EPhase::SwitchToBolt, 0.5f);
		break;
	}

	case EPhase::SwitchToBolt:
	{
		if (PhaseTime < PhaseDuration)
		{
			break;
		}

		ASRWeaponBase* Now = Marine->GetEquippedWeapon();
		Check(Now && Now->IsA<ASRProjectileWeapon>(), TEXT("Q switches to the projectile weapon"),
			Now ? *Now->GetClass()->GetName() : TEXT("no weapon"));
		if (!Now)
		{
			Finish();
			break;
		}

		Weapon = Now;
		PC->SetControlRotation(FRotator(-5.0f, 180.0f, 0.0f));
		AmmoAtBurstStart = Now->GetCurrentAmmo();
		bSawBolt = false;
		SetKey(EKeys::LeftMouseButton, true);
		BeginPhase(EPhase::BoltFire, 0.8f);
		break;
	}

	case EPhase::BoltFire:
	{
		if (UWorld* World = GetWorld())
		{
			for (TActorIterator<ASRProjectile> It(World); It; ++It)
			{
				bSawBolt = true;
			}
		}

		if (PhaseTime < PhaseDuration)
		{
			break;
		}

		SetKey(EKeys::LeftMouseButton, false);
		const int32 Fired = AmmoAtBurstStart - Weapon->GetCurrentAmmo();
		Check(Fired > 0, TEXT("projectile weapon fires with real input"),
			FString::Printf(TEXT("fired %d bolts in %.1f s"), Fired, PhaseDuration));
		Check(bSawBolt, TEXT("projectile weapon spawns bolts"),
			bSawBolt ? TEXT("a bolt actor was in the world") : TEXT("no bolt actor found"));

		TapKey(EKeys::Q);
		BeginPhase(EPhase::SwitchToPlasma, 0.5f);
		break;
	}

	case EPhase::SwitchToPlasma:
	{
		if (PhaseTime < PhaseDuration)
		{
			break;
		}

		ASRWeaponBase* Now = Marine->GetEquippedWeapon();
		Check(Now && Now->IsA<ASRPlasmaWeapon>(), TEXT("Q switches to the plasma weapon"),
			Now ? FString::Printf(TEXT("%s, %d rounds"), *Now->GetClass()->GetName(), Now->GetMagazineSize())
				: TEXT("no weapon"));
		if (!Now)
		{
			Finish();
			break;
		}

		Weapon = Now;
		PC->SetControlRotation(FRotator(-5.0f, 180.0f, 0.0f));
		AmmoAtBurstStart = Now->GetCurrentAmmo();
		bSawBolt = false;
		SetKey(EKeys::LeftMouseButton, true);
		BeginPhase(EPhase::PlasmaFire, 0.8f);
		break;
	}

	case EPhase::PlasmaFire:
	{
		if (UWorld* World = GetWorld())
		{
			for (TActorIterator<ASRProjectile> It(World); It; ++It)
			{
				bSawBolt = true;
			}
		}

		if (PhaseTime < PhaseDuration)
		{
			break;
		}

		SetKey(EKeys::LeftMouseButton, false);
		const int32 Fired = AmmoAtBurstStart - Weapon->GetCurrentAmmo();
		Check(Fired > 0, TEXT("plasma weapon fires with real input"),
			FString::Printf(TEXT("fired %d bolts in %.1f s"), Fired, PhaseDuration));
		Check(bSawBolt, TEXT("plasma weapon spawns bolts"),
			bSawBolt ? TEXT("a bolt actor was in the world") : TEXT("no bolt actor found"));

		TapKey(EKeys::Q);
		BeginPhase(EPhase::SwitchToRifle, 0.5f);
		break;
	}

	case EPhase::SwitchToRifle:
	{
		if (PhaseTime < PhaseDuration)
		{
			break;
		}

		ASRWeaponBase* Now = Marine->GetEquippedWeapon();
		Check(Now && Now->IsA<ASRRifle>(), TEXT("Q switches back to the rifle"),
			Now ? *Now->GetClass()->GetName() : TEXT("no weapon"));
		if (!Now)
		{
			Finish();
			break;
		}

		Weapon = Now;
		PC->SetControlRotation(FRotator(-5.0f, 180.0f, 0.0f));
		AmmoAtBurstStart = Now->GetCurrentAmmo();
		SetKey(EKeys::LeftMouseButton, true);
		BeginPhase(EPhase::RifleFire2, 0.6f);
		break;
	}

	case EPhase::RifleFire2:
	{
		if (PhaseTime < PhaseDuration)
		{
			break;
		}

		SetKey(EKeys::LeftMouseButton, false);
		const int32 Fired = AmmoAtBurstStart - Weapon->GetCurrentAmmo();
		Check(Fired > 0, TEXT("rifle fires after the switch back"),
			FString::Printf(TEXT("fired %d rounds in %.1f s"), Fired, PhaseDuration));
		Finish();
		break;
	}

	case EPhase::Finished:
	default:
		break;
	}
}

void ASRWeaponSwitchTest::BeginPhase(EPhase NewPhase, float Duration)
{
	Phase = NewPhase;
	PhaseTime = 0.0f;
	PhaseDuration = Duration;
}

void ASRWeaponSwitchTest::SetKey(const FKey& Key, bool bDown)
{
	if (APlayerController* PC = GetPC())
	{
		SRTestInput::SendKey(PC, Key, bDown);
	}
}

void ASRWeaponSwitchTest::TapKey(const FKey& Key)
{
	SetKey(Key, true);
	SetKey(Key, false);
}

float ASRWeaponSwitchTest::LowestTargetHealth() const
{
	float Lowest = -1.0f;
	if (const UWorld* World = GetWorld())
	{
		for (TActorIterator<ASRShootTarget> It(const_cast<UWorld*>(World)); It; ++It)
		{
			const float Health = It->GetHealth();
			Lowest = Lowest < 0.0f ? Health : FMath::Min(Lowest, Health);
		}
	}
	return Lowest;
}

void ASRWeaponSwitchTest::Check(bool bCondition, const FString& Step, const FString& Detail)
{
	++Checks;
	const FString Line = FString::Printf(TEXT("%s  %-42s %s"), bCondition ? TEXT("PASS") : TEXT("FAIL"), *Step, *Detail);
	Results.Add(Line);
	if (bCondition)
	{
		UE_LOG(LogAetherwakeEmpires, Log, TEXT("[SwitchTest] %s"), *Line);
	}
	else
	{
		++Failures;
		UE_LOG(LogAetherwakeEmpires, Error, TEXT("[SwitchTest] %s"), *Line);
	}
}

void ASRWeaponSwitchTest::Finish()
{
	if (bFinished)
	{
		return;
	}
	bFinished = true;

	SetKey(EKeys::LeftMouseButton, false);

	const FString Summary = FString::Printf(TEXT("RESULT: %s (%d checks, %d failed)"),
		Failures == 0 ? TEXT("PASS") : TEXT("FAIL"), Checks, Failures);
	Results.Add(Summary);
	UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[SwitchTest] %s"), *Summary);

	const FString Path = FPaths::ProjectSavedDir() / TEXT("WeaponSwitchReport.txt");
	FFileHelper::SaveStringToFile(FString::Join(Results, TEXT("\n")) + TEXT("\n"), *Path);

	if (APlayerController* PC = UGameplayStatics::GetPlayerController(this, 0))
	{
		UKismetSystemLibrary::QuitGame(this, PC, EQuitPreference::Quit, false);
	}
	else
	{
		FPlatformMisc::RequestExit(false);
	}
}

APlayerController* ASRWeaponSwitchTest::GetPC() const
{
	if (!Marine.IsValid())
	{
		return nullptr;
	}
	return Cast<APlayerController>(Marine->GetController());
}
