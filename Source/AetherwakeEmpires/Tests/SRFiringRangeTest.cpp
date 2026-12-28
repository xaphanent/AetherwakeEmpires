#include "Tests/SRFiringRangeTest.h"

#include "Cover/SRCoverComponent.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Game/SRShootTarget.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerController.h"
#include "InputCoreTypes.h"
#include "Kismet/GameplayStatics.h"
#include "Weapons/SRFireCameraShake.h"
#include "Kismet/KismetSystemLibrary.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Player/SRMarineCharacter.h"
#include "AetherwakeEmpires.h"
#include "Tests/SRTestInput.h"
#include "Weapons/SRWeaponBase.h"

ASRFiringRangeTest::ASRFiringRangeTest()
{
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.TickInterval = 0.0f;
}

void ASRFiringRangeTest::BeginPlay()
{
	Super::BeginPlay();
	UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[FiringRange] %.0f s range started."), RangeSeconds);
}

void ASRFiringRangeTest::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);

	if (bFinished)
	{
		return;
	}

	// Finish the last row on the next tick: the kick runs after the shot is reported, so its
	// values are only ready here.
	if (bRowPending)
	{
		CompletePendingRow();
	}

	UWorld* World = GetWorld();
	if (!World)
	{
		return;
	}

	if (!Marine || !Weapon.IsValid())
	{
		WaitTime += DeltaSeconds;
		if (WaitTime > 10.0f)
		{
			Finish();
			return;
		}
		SetUp();
		return;
	}

	if (StartTime < 0.0f)
	{
		StartTime = World->GetTimeSeconds() + 0.5f;
		NextPhaseTime = StartTime;
		return;
	}

	const float Now = World->GetTimeSeconds();
	if (Now - StartTime >= RangeSeconds)
	{
		Finish();
		return;
	}

	if (Now >= NextPhaseTime)
	{
		APlayerController* PC = Cast<APlayerController>(Marine->GetController());
		if (bFiring)
		{
			SRTestInput::SendKey(PC, EKeys::LeftMouseButton, false);
			bFiring = false;
			// The aim ends with the burst, so no shot reads a stale aim state. It is a real right
			// mouse release, so the aim state comes from the game's own binding and not a hook.
			if (bAimKeyDown)
			{
				SRTestInput::SendKey(PC, EKeys::RightMouseButton, false);
				bAimKeyDown = false;
			}
			NextPhaseTime = Now + PauseSeconds;
		}
		else
		{
			// Put the aim back on the target, so each burst starts from the same point.
			FaceTarget();
			// Two bursts aim down sights (the fifth and sixth), so the CSV holds 20 aimed rows
			// for the lower aimed shake, not just one 10-shot burst. A right mouse press through
			// the same key call the other harnesses use drives it: no direct test hook writes
			// the aim state.
			if (Bursts == 4 || Bursts == 5)
			{
				SRTestInput::SendKey(PC, EKeys::RightMouseButton, true);
				bAimKeyDown = true;
			}
			++Bursts;
			SRTestInput::SendKey(PC, EKeys::LeftMouseButton, true);
			bFiring = true;
			NextPhaseTime = Now + BurstSeconds;
		}
	}
}

void ASRFiringRangeTest::SetUp()
{
	UWorld* World = GetWorld();
	if (!World)
	{
		return;
	}

	if (!Marine)
	{
		Marine = Cast<ASRMarineCharacter>(UGameplayStatics::GetPlayerCharacter(this, 0));
	}
	if (!Marine)
	{
		return;
	}

	if (!Weapon.IsValid())
	{
		Weapon = Marine->GetEquippedWeapon();
		if (!Weapon.IsValid())
		{
			return;
		}
		Weapon->OnShotResolved.AddUObject(this, &ASRFiringRangeTest::HandleShot);
	}

	if (USRCoverComponent* Cover = Marine->GetCoverComponent())
	{
		Cover->ExitCover();
	}
	if (UCharacterMovementComponent* Move = Marine->GetCharacterMovement())
	{
		Move->StopMovementImmediately();
		Move->SetMovementMode(MOVE_Walking);
	}

	// A clear lane 12 m east of the middle board on the west wall.
	Marine->SetActorLocation(FVector(-700.0f, 0.0f, 100.0f), false, nullptr, ETeleportType::TeleportPhysics);
	Marine->SetActorRotation(FRotator(0.0f, 180.0f, 0.0f));

	// Pick the board closest to Y=0, the same rule the two-player projectile test uses.
	float BestY = 100000.0f;
	for (TActorIterator<ASRShootTarget> It(World); It; ++It)
	{
		const float AbsY = FMath::Abs(It->GetActorLocation().Y);
		if (AbsY < BestY)
		{
			BestY = AbsY;
			Target = *It;
		}
	}

	if (Target)
	{
		Target->SetMaxHealthAndStopRocks(1000000.0f);
	}
	else
	{
		UE_LOG(LogAetherwakeEmpires, Error, TEXT("[FiringRange] no target on the west wall."));
	}

	FaceTarget();
}

void ASRFiringRangeTest::FaceTarget()
{
	if (!Marine)
	{
		return;
	}

	APlayerController* PC = Cast<APlayerController>(Marine->GetController());
	if (!PC)
	{
		return;
	}

	const FVector AimPoint = Target ? Target->GetActorLocation() + FVector(0.0f, 0.0f, 96.0f) : FVector(-1900.0f, 0.0f, 96.0f);
	const FRotator Aim = (AimPoint - Marine->GetCameraLocation()).Rotation();
	PC->SetControlRotation(FRotator(Aim.Pitch, Aim.Yaw, 0.0f));
}

void ASRFiringRangeTest::HandleShot(float TimeSeconds, float AimPitch, float Spread, bool bHit, const FHitResult& Hit)
{
	if (bFinished)
	{
		return;
	}

	++Shots;
	if (Shots == 1)
	{
		FirstPitch = AimPitch;
		FirstSpread = Spread;
	}
	LastPitch = AimPitch;
	SpreadSum += Spread;
	SpreadMax = FMath::Max(SpreadMax, Spread);

	FVector Point = Hit.TraceEnd;
	FString ActorName = TEXT("miss");
	if (bHit)
	{
		++Hits;
		Point = Hit.ImpactPoint;
		if (const AActor* HitActor = Hit.GetActor())
		{
			ActorName = HitActor->GetName();
		}
	}

	// The kick runs after this report, so keep the row open and read the shake next tick.
	const int32 AimState = (Marine && Marine->IsAiming()) ? 1 : 0;
	const bool bHitBoard = bHit && Target && Hit.GetActor() == Target;
	bPendingAimed = AimState == 1;
	PendingRow = FString::Printf(TEXT("%.3f,%d,%d,%.2f,%.2f,%d,%.1f,%.1f,%.1f,%s,%d"),
		TimeSeconds, Shots, AimState, AimPitch, Spread, bHit ? 1 : 0, Point.X, Point.Y, Point.Z, *ActorName,
		bHitBoard ? 1 : 0);
	bRowPending = true;
}

float ASRFiringRangeTest::ShotShakeLength()
{
	return GetDefault<USRFireCameraShake>()->OscillationDuration;
}

void ASRFiringRangeTest::CompletePendingRow()
{
	const float ShotShakeScale = Marine ? Marine->GetLastFireShakeScale() : 0.0f;
	// 1 when the shot's shake reached the camera manager, 0 when it did not: a scale above
	// zero alone does not prove the shake played.
	const int32 ShakePlayed = (Marine && Marine->WasLastFireShakePlayed()) ? 1 : 0;
	ShakePlayedShots += ShakePlayed;
	ShakeScaleMin = bShakeSeen ? FMath::Min(ShakeScaleMin, ShotShakeScale) : ShotShakeScale;
	ShakeScaleMax = bShakeSeen ? FMath::Max(ShakeScaleMax, ShotShakeScale) : ShotShakeScale;
	bShakeSeen = true;
	if (bPendingAimed)
	{
		++AimedShots;
		AimedShakeMin = bAimedShakeSeen ? FMath::Min(AimedShakeMin, ShotShakeScale) : ShotShakeScale;
		AimedShakeMax = bAimedShakeSeen ? FMath::Max(AimedShakeMax, ShotShakeScale) : ShotShakeScale;
		bAimedShakeSeen = true;
	}
	// Only the scale varies per shot. The shake length is a class constant, so the report
	// holds it once and the CSV does not repeat it on every row.
	Rows.Add(PendingRow + FString::Printf(TEXT(",%.2f,%d"), ShotShakeScale, ShakePlayed));
	PendingRow.Reset();
	bRowPending = false;
}

void ASRFiringRangeTest::Finish()
{
	if (bFinished)
	{
		return;
	}
	bFinished = true;

	if (Marine)
	{
		if (APlayerController* PC = Cast<APlayerController>(Marine->GetController()))
		{
			SRTestInput::SendKey(PC, EKeys::LeftMouseButton, false);
			if (bAimKeyDown)
			{
				SRTestInput::SendKey(PC, EKeys::RightMouseButton, false);
				bAimKeyDown = false;
			}
		}
	}
	if (Weapon.IsValid())
	{
		Weapon->OnShotResolved.RemoveAll(this);
	}

	const FString CsvPath = FPaths::ProjectSavedDir() / TEXT("FiringRange.csv");
	const FString Header = TEXT("time,shot,aim,aim_pitch,spread,hit,hit_x,hit_y,hit_z,hit_actor,hit_board,shake_scale,shake_played");
	FFileHelper::SaveStringToFile(Header + TEXT("\n") + FString::Join(Rows, TEXT("\n")) + TEXT("\n"), *CsvPath);

	const float MeanSpread = Shots > 0 ? SpreadSum / Shots : 0.0f;
	const float HitRate = Shots > 0 ? 100.0f * static_cast<float>(Hits) / static_cast<float>(Shots) : 0.0f;

	TArray<FString> Report;
	Report.Add(FString::Printf(TEXT("FIRING RANGE: %d shots, %d hits (%.0f%%) in %.0f s"), Shots, Hits, HitRate, RangeSeconds));
	Report.Add(FString::Printf(TEXT("spread: first %.2f, mean %.2f, max %.2f deg"), FirstSpread, MeanSpread, SpreadMax));
	Report.Add(FString::Printf(TEXT("aim pitch: first %.2f, last %.2f deg"), FirstPitch, LastPitch));
	Report.Add(FString::Printf(TEXT("shake: scale %.2f to %.2f, %.2f s over %d shots, played on %d of %d"),
		ShakeScaleMin, ShakeScaleMax, ShotShakeLength(), Shots, ShakePlayedShots, Shots));
	if (AimedShots > 0)
	{
		Report.Add(FString::Printf(TEXT("aimed: %d shots, shake scale %.2f to %.2f"),
			AimedShots, AimedShakeMin, AimedShakeMax));
	}
	else
	{
		Report.Add(TEXT("aimed: 0 shots, shake scale none (the aim key did not reach the game)"));
	}
	Report.Add(FString::Printf(TEXT("csv columns (13): %s"), *Header));
	Report.Add(FString::Printf(TEXT("shots: %s"), *CsvPath));

	const FString ReportPath = FPaths::ProjectSavedDir() / TEXT("FiringRangeReport.txt");
	FFileHelper::SaveStringToFile(FString::Join(Report, TEXT("\n")) + TEXT("\n"), *ReportPath);

	for (const FString& Line : Report)
	{
		UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[FiringRange] %s"), *Line);
	}

	if (APlayerController* PC = UGameplayStatics::GetPlayerController(this, 0))
	{
		UKismetSystemLibrary::QuitGame(this, PC, EQuitPreference::Quit, false);
	}
	else
	{
		FPlatformMisc::RequestExit(false);
	}
}
