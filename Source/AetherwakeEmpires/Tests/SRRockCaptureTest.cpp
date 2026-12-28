#include "Tests/SRRockCaptureTest.h"

#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Game/SRShootTarget.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "Components/SkeletalMeshComponent.h"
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
#include "UnrealClient.h"
#include "Weapons/SRWeaponBase.h"

ASRRockCaptureTest::ASRRockCaptureTest()
{
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.TickInterval = 0.0f;
}

void ASRRockCaptureTest::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);

	if (bFinished)
	{
		return;
	}

	TotalTime += DeltaSeconds;
	PhaseTime += DeltaSeconds;

	if (TotalTime > 20.0f)
	{
		Check(false, TEXT("rock capture finished"), TEXT("timed out after 20 s"));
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
	ASRWeaponBase* Weapon = Marine->GetEquippedWeapon();
	if (!PC || !Weapon)
	{
		return;
	}

	if (!Target)
	{
		if (UWorld* World = GetWorld())
		{
			// Pick the board closest to Y=0, the same rule the two-player projectile test uses.
			float BestY = 100000.0f;
			int32 BoardCount = 0;
			for (TActorIterator<ASRShootTarget> It(World); It; ++It)
			{
				++BoardCount;
				const float AbsY = FMath::Abs(It->GetActorLocation().Y);
				if (AbsY < BestY)
				{
					BestY = AbsY;
					Target = *It;
				}
			}
			// Name the board and its Y, so the report itself shows the pick rule was applied.
			if (Target)
			{
				Check(true, TEXT("target picked by the closest-to-Y=0 rule"),
					FString::Printf(TEXT("board %s (actor %s) at Y %.1f, %.1f cm from Y=0, of %d boards in the map"),
						*Target->GetActorNameOrLabel(), *Target->GetName(), Target->GetActorLocation().Y,
						BestY, BoardCount));
			}
		}
		if (!Target)
		{
			Check(false, TEXT("target picked by the closest-to-Y=0 rule"), TEXT("no middle board in the map"));
			Finish();
			return;
		}

		// Stand 5 m south-west of the middle board, so the lean is seen from the side.
		if (UCharacterMovementComponent* Move = Marine->GetCharacterMovement())
		{
			Move->StopMovementImmediately();
			Move->SetMovementMode(MOVE_Walking);
		}
		// Stand 5 m south-west of the middle board, so the lean is seen from the side.
		// Hide the own body and weapon: the capture needs a clear view of the board.
		if (USkeletalMeshComponent* BodyMesh = Marine->GetMesh())
		{
			BodyMesh->SetVisibility(false, true);
		}
		if (ASRWeaponBase* HeldWeapon = Marine->GetEquippedWeapon())
		{
			HeldWeapon->SetActorHiddenInGame(true);
		}

		const FVector Stand(-1500.0f, 300.0f, 100.0f);
		Marine->SetActorLocation(Stand, false);
		CapturePhase = 1;
		PhaseTime = 0.0f;
		return;
	}

	if (CapturePhase == 1)
	{
		// The camera follows the pawn one tick later, so aim after the teleport settles.
		if (PhaseTime > 0.25f)
		{
			// Aim from the pawn, not the camera: the camera lags behind the turn, and it sits
			// on the same line once the pawn faces the board.
			const FVector AimPoint = Target->GetActorLocation() + FVector(0.0f, 0.0f, 70.0f);
			const FVector Eye = Marine->GetActorLocation() + FVector(0.0f, 0.0f, 60.0f);
			const FRotator Aim = (AimPoint - Eye).Rotation();
			Marine->SetActorRotation(FRotator(0.0f, Aim.Yaw, 0.0f));
			PC->SetControlRotation(FRotator(Aim.Pitch, Aim.Yaw, 0.0f));
			CapturePhase = 2;
			PhaseTime = 0.0f;
		}
		return;
	}

	if (CapturePhase == 2)
	{
		if (PhaseTime > 0.25f)
		{
			AmmoBefore = Weapon->GetCurrentAmmo();
			bFiring = true;
			SetKey(EKeys::LeftMouseButton, true);
			CapturePhase = 3;
			PhaseTime = 0.0f;
		}
		return;
	}

	MaxPitchSeen = FMath::Max(MaxPitchSeen, FMath::Abs(Target->GetPivotPitch()));

	if (!bShotRequested && MaxPitchSeen > 6.0f && GEngine && GEngine->GameViewport)
	{
		bShotRequested = true;
		const FString ShotPath = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / TEXT("RockCapture.png"));
		FScreenshotRequest::RequestScreenshot(ShotPath, false, false);
		UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[RockCapture] frame requested at %.1f deg to %s"), MaxPitchSeen, *ShotPath);
	}

	// A second frame once the body is on the floor, so the kill is on record too.
	if (!bFallShotRequested && !Target->IsAlive() && MaxPitchSeen > 70.0f && GEngine && GEngine->GameViewport)
	{
		bFallShotRequested = true;
		const FString ShotPath = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / TEXT("FallCapture.png"));
		FScreenshotRequest::RequestScreenshot(ShotPath, false, false);
		UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[RockCapture] fall frame requested at %.1f deg to %s"), MaxPitchSeen, *ShotPath);
	}

	if (PhaseTime > 1.2f && bFiring)
	{
		SetKey(EKeys::LeftMouseButton, false);
		const int32 Fired = AmmoBefore - Weapon->GetCurrentAmmo();
		Check(Fired > 0, TEXT("rifle fires with real input"), FString::Printf(TEXT("fired %d rounds"), Fired));
		Check(Target->GetHealth() < 100.0f || !Target->IsAlive(), TEXT("shots reach the board"),
			FString::Printf(TEXT("board health %.0f"), Target->GetHealth()));
		Check(MaxPitchSeen > 3.0f, TEXT("hit rocks the target on its pivot"),
			FString::Printf(TEXT("pivot pitch reached %.1f deg"), MaxPitchSeen));
		Check(bShotRequested, TEXT("frame saved during the rock"),
			bShotRequested ? TEXT("screenshot requested while the board leaned") : TEXT("no screenshot request"));
		Check(bFallShotRequested, TEXT("frame saved while the board is down"),
			bFallShotRequested ? TEXT("screenshot requested after the fall") : TEXT("no fall screenshot request"));
		Finish();
	}
}

void ASRRockCaptureTest::SetKey(const FKey& Key, bool bDown)
{
	if (APlayerController* PC = GetPC())
	{
		SRTestInput::SendKey(PC, Key, bDown);
	}
}

void ASRRockCaptureTest::Check(bool bCondition, const FString& Step, const FString& Detail)
{
	++Checks;
	const FString Line = FString::Printf(TEXT("%s  %-42s %s"), bCondition ? TEXT("PASS") : TEXT("FAIL"), *Step, *Detail);
	Results.Add(Line);
	if (bCondition)
	{
		UE_LOG(LogAetherwakeEmpires, Log, TEXT("[RockCapture] %s"), *Line);
	}
	else
	{
		++Failures;
		UE_LOG(LogAetherwakeEmpires, Error, TEXT("[RockCapture] %s"), *Line);
	}
}

void ASRRockCaptureTest::Finish()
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
	UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[RockCapture] %s"), *Summary);

	const FString Path = FPaths::ProjectSavedDir() / TEXT("RockCaptureReport.txt");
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

APlayerController* ASRRockCaptureTest::GetPC() const
{
	if (!Marine.IsValid())
	{
		return nullptr;
	}
	return Cast<APlayerController>(Marine->GetController());
}
