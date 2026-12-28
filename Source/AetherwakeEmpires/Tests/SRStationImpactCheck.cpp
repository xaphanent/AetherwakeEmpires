#include "Tests/SRStationImpactCheck.h"

#include "AI/SRUtilityBrainComponent.h"
#include "AetherwakeEmpires.h"
#include "Camera/CameraActor.h"
#include "Camera/CameraComponent.h"
#include "Components/CapsuleComponent.h"
#include "Components/PointLightComponent.h"
#include "Components/PrimitiveComponent.h"
#include "Cover/SRCoverActor.h"
#include "Cover/SRCoverComponent.h"
#include "Cover/SRCoverTypes.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Game/SRShootTarget.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerController.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformMisc.h"
#include "Kismet/GameplayStatics.h"
#include "Kismet/KismetSystemLibrary.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Player/SRMarineCharacter.h"
#include "Station/SRStationGenerator.h"
#include "Tests/SRTestWeapons.h"
#include "UnrealClient.h"
#include "Weapons/SRImpactEffect.h"
#include "Weapons/SRProjectile.h"
#include "Weapons/SRWeaponBase.h"

namespace
{
	constexpr float MaxBulletMarkDistanceCm = 3.0f;
	constexpr float MaxSurfacePointOffsetCm = 5.0f;
	constexpr float TargetBehindOffsetCm = 70.0f;
	constexpr float TargetBodyHalfHeightCm = 70.0f;
}

void ASRStationImpactTestEnemy::ForceAttackTarget(AActor* Target)
{
	CurrentTargetActor = Target;
	CurrentActionId = FName(TEXT("attack"));
	NextShotTime = 0.0f;
}

void ASRStationImpactTestEnemy::AllowOneShotNow()
{
	bReloading = false;
	if (CurrentAmmo <= 0)
	{
		CurrentAmmo = MagazineSize;
	}
	NextShotTime = 0.0f;
}

ASRStationImpactCheck::ASRStationImpactCheck()
{
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.TickInterval = 0.0f;
	bCaptureMark = FParse::Param(FCommandLine::Get(), TEXT("SRImpactMarkCapture"));
}

void ASRStationImpactCheck::BeginPhase(EPhase NewPhase, float Duration)
{
	Phase = NewPhase;
	PhaseTime = 0.0f;
	PhaseDuration = Duration;
}

void ASRStationImpactCheck::LogStep(const FString& Step, const FString& Detail)
{
	const FString Line = FString::Printf(TEXT("STEP  %5.2fs  %-25s %s"), TotalTime, *Step, *Detail);
	Results.Add(Line);
	UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[StationImpactCheck] %s"), *Line);
}

void ASRStationImpactCheck::Check(bool bCondition, const FString& Step, const FString& Detail)
{
	++Checks;
	if (!bCondition)
	{
		++Failures;
	}
	const FString Line = FString::Printf(TEXT("%s  %-66s %s"), bCondition ? TEXT("PASS") : TEXT("FAIL"), *Step, *Detail);
	Results.Add(Line);
	if (bCondition)
	{
		UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[StationImpactCheck] %s"), *Line);
	}
	else
	{
		UE_LOG(LogAetherwakeEmpires, Error, TEXT("[StationImpactCheck] %s"), *Line);
	}
}

int32 ASRStationImpactCheck::GetMarkCount() const
{
	const ASRBulletMarkPool* Pool = ASRBulletMarkPool::Find(GetWorld());
	return Pool ? Pool->GetLiveMarkCount() : 0;
}

bool ASRStationImpactCheck::IsMarkPoolCollisionFree() const
{
	const ASRBulletMarkPool* Pool = ASRBulletMarkPool::Find(GetWorld());
	if (!Pool)
	{
		return false;
	}
	if (Pool->GetActorEnableCollision())
	{
		return false;
	}
	TArray<UPrimitiveComponent*> Primitives;
	Pool->GetComponents(Primitives);
	for (const UPrimitiveComponent* Primitive : Primitives)
	{
		if (Primitive && Primitive->GetCollisionEnabled() != ECollisionEnabled::NoCollision)
		{
			return false;
		}
	}
	return Primitives.Num() > 0;
}

bool ASRStationImpactCheck::TraceLine(const FVector& Start, const FVector& End, const AActor* IgnoreA, const AActor* IgnoreB,
	ECollisionChannel Channel, FHitResult& OutHit) const
{
	UWorld* World = GetWorld();
	if (!World)
	{
		return false;
	}
	FCollisionQueryParams Params(SCENE_QUERY_STAT(SRStationImpactTrace), true, IgnoreA);
	if (IgnoreB)
	{
		Params.AddIgnoredActor(IgnoreB);
	}
	if (TestWeapon)
	{
		Params.AddIgnoredActor(TestWeapon);
	}
	if (ProjectileWeapon)
	{
		Params.AddIgnoredActor(ProjectileWeapon);
	}
	return World->LineTraceSingleByChannel(OutHit, Start, End, Channel, Params);
}

bool ASRStationImpactCheck::FindStationWall(const FVector& Eye, FHitResult& OutHit) const
{
	UWorld* World = GetWorld();
	if (!World)
	{
		return false;
	}
	bool bFound = false;
	float BestDistSq = TNumericLimits<float>::Max();
	FHitResult BestHit;
	for (int32 Index = 0; Index < 24; ++Index)
	{
		const float Yaw = Index * 15.0f;
		const FVector Direction = FRotator(0.0f, Yaw, 0.0f).Vector();
		FHitResult Hit;
		FCollisionQueryParams Params(SCENE_QUERY_STAT(SRStationImpactWallSearch), true, Marine.Get());
		if (TestWeapon)
		{
			Params.AddIgnoredActor(TestWeapon);
		}
		if (ProjectileWeapon)
		{
			Params.AddIgnoredActor(ProjectileWeapon);
		}
		if (!World->LineTraceSingleByChannel(Hit, Eye, Eye + Direction * 4000.0f, ECC_Visibility, Params))
		{
			continue;
		}
		UPrimitiveComponent* Component = Hit.GetComponent();
		AActor* Actor = Hit.GetActor();
		if (!Component || !Actor || Actor->IsA<APawn>() || Actor->IsA<ASRCoverActor>())
		{
			continue;
		}
		const bool bWallTag = Component->ComponentTags.Contains(FName(TEXT("CorporateWall")))
			|| Component->ComponentTags.Contains(FName(TEXT("RustyWall")));
		if (!bWallTag)
		{
			continue;
		}
		const float DistSq = FVector::DistSquared(Eye, Hit.ImpactPoint);
		if (DistSq < BestDistSq)
		{
			BestDistSq = DistSq;
			BestHit = Hit;
			bFound = true;
		}
	}
	if (bFound)
	{
		OutHit = BestHit;
	}
	return bFound;
}

ASRStationImpactTestEnemy* ASRStationImpactCheck::SpawnEnemyAt(const FVector& Location)
{
	UWorld* World = GetWorld();
	if (!World)
	{
		return nullptr;
	}
	FActorSpawnParameters Params;
	Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	ASRStationImpactTestEnemy* NewEnemy = World->SpawnActor<ASRStationImpactTestEnemy>(
		ASRStationImpactTestEnemy::StaticClass(), Location, FRotator::ZeroRotator, Params);
	if (!NewEnemy)
	{
		return nullptr;
	}
	NewEnemy->SetEnemyArchetype(ESREnemyArchetype::AlienTrooper);
	NewEnemy->BaseAimErrorDegrees = 0.0f;
	NewEnemy->ApplyDifficultyMode(NewEnemy->GetAppliedDifficulty());
	NewEnemy->AimErrorDegrees = 0.0f;
	NewEnemy->FireInterval = 5.0f;
	NewEnemy->CurrentAmmo = NewEnemy->MagazineSize;
	NewEnemy->bReloading = false;
	if (USRUtilityBrainComponent* Brain = NewEnemy->GetUtilityBrain())
	{
		Brain->bAutoEvaluate = false;
		Brain->SetComponentTickEnabled(false);
	}
	if (UCharacterMovementComponent* Move = NewEnemy->GetCharacterMovement())
	{
		Move->StopMovementImmediately();
		Move->DisableMovement();
	}
	return NewEnemy;
}

void ASRStationImpactCheck::CleanupEnemy()
{
	if (IsValid(Enemy))
	{
		Enemy->Destroy();
	}
	Enemy = nullptr;
}

void ASRStationImpactCheck::CleanupTarget()
{
	if (IsValid(BehindTarget))
	{
		BehindTarget->Destroy();
	}
	BehindTarget = nullptr;
}

ASRShootTarget* ASRStationImpactCheck::SpawnTargetBehind(const FVector& SurfacePoint, const FVector& ShotDir)
{
	UWorld* World = GetWorld();
	if (!World)
	{
		return nullptr;
	}
	const FVector Direction = ShotDir.GetSafeNormal();
	const FVector Center = SurfacePoint + Direction * TargetBehindOffsetCm;
	const FVector SpawnLocation = Center - FVector(0.0f, 0.0f, TargetBodyHalfHeightCm);
	FActorSpawnParameters Params;
	Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	ASRShootTarget* Target = World->SpawnActor<ASRShootTarget>(ASRShootTarget::StaticClass(), SpawnLocation,
		FRotator::ZeroRotator, Params);
	if (Target)
	{
		Target->SetMaxHealthAndStopRocks(500.0f);
	}
	return Target;
}

void ASRStationImpactCheck::BeginMarkCapture()
{
	UWorld* World = GetWorld();
	APlayerController* LocalPC = PC.Get();
	if (!World || !LocalPC || !Marine.IsValid() || !GEngine || !GEngine->GameViewport)
	{
		MarksCaptured = 4;
		LogStep(TEXT("mark capture"), TEXT("skipped: no windowed game viewport"));
		BeginSecondShot();
		return;
	}

	const FVector Hit = ExpectedHitPoint;
	const FVector Normal = Current.bCover && Cover.IsValid() ? Cover->GetCoverNormal().GetSafeNormal() : WallNormal.GetSafeNormal();
	const FVector Right = FVector::CrossProduct(FVector::UpVector, Normal).GetSafeNormal();
	const FVector CamPos = Hit + Normal * 95.0f + Right * 18.0f + FVector(0.0f, 0.0f, 14.0f);
	const FRotator CamRot = (Hit - CamPos).Rotation();
	if (!CaptureCamera)
	{
		FActorSpawnParameters Params;
		Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
		CaptureCamera = World->SpawnActor<ACameraActor>(ACameraActor::StaticClass(), CamPos, CamRot, Params);
	}
	if (CaptureCamera)
	{
		CaptureCamera->SetActorLocationAndRotation(CamPos, CamRot);
		if (UCameraComponent* CameraComp = CaptureCamera->GetCameraComponent())
		{
			CameraComp->SetFieldOfView(42.0f);
			CameraComp->PostProcessSettings.bOverride_AutoExposureMinBrightness = true;
			CameraComp->PostProcessSettings.bOverride_AutoExposureMaxBrightness = true;
			CameraComp->PostProcessSettings.AutoExposureMinBrightness = 6.3f;
			CameraComp->PostProcessSettings.AutoExposureMaxBrightness = 6.3f;
			CameraComp->PostProcessBlendWeight = 1.0f;
		}
	}
	if (!CaptureLight)
	{
		CaptureLight = NewObject<UPointLightComponent>(this, TEXT("ImpactMarkCaptureLight"));
		CaptureLight->SetMobility(EComponentMobility::Movable);
		CaptureLight->SetIntensityUnits(ELightUnits::Candelas);
		CaptureLight->SetAttenuationRadius(600.0f);
		CaptureLight->SetSourceRadius(12.0f);
		CaptureLight->SetCastShadows(false);
		CaptureLight->RegisterComponent();
	}
	if (CaptureLight)
	{
		const float Dist = static_cast<float>(FVector::Dist(CamPos, Hit));
		CaptureLight->SetWorldLocation(CamPos + FVector(0.0f, 0.0f, 8.0f));
		CaptureLight->SetIntensity(0.0007f * Dist * Dist);
		CaptureLight->SetVisibility(true);
	}
	if (CaptureCamera)
	{
		LocalPC->SetViewTarget(CaptureCamera);
	}
	MarkCaptureFile = Current.bEnemy
		? (Current.bCover ? TEXT("StationImpactMarkEnemyCover.png") : TEXT("StationImpactMarkEnemyWall.png"))
		: (Current.bCover ? TEXT("StationImpactMarkCover.png") : TEXT("StationImpactMark.png"));
	bMarkCaptureRequested = false;
	LogStep(TEXT("mark capture"), FString::Printf(TEXT("camera=%s looking at mark=%s normal=%s file=%s"),
		*CamPos.ToCompactString(), *Hit.ToCompactString(), *Normal.ToCompactString(), *MarkCaptureFile));
	BeginPhase(EPhase::MarkCaptureWait, 0.0f);
}

void ASRStationImpactCheck::BeginWorld()
{
	if (bWorldStarted)
	{
		return;
	}
	bWorldStarted = true;

	ASRMarineCharacter* LocalMarine = Marine.Get();
	APlayerController* LocalPC = PC.Get();
	UWorld* World = GetWorld();
	if (!LocalMarine || !LocalPC || !World)
	{
		Check(false, TEXT("Marine, controller and world are ready"), TEXT("missing Marine, PlayerController or World"));
		Finish();
		return;
	}

	StartLocation = LocalMarine->GetActorLocation();
	if (UCharacterMovementComponent* Move = LocalMarine->GetCharacterMovement())
	{
		Move->StopMovementImmediately();
		Move->SetMovementMode(MOVE_None);
	}
	if (USRCoverComponent* CoverComp = LocalMarine->GetCoverComponent())
	{
		CoverComp->ExitCover();
	}

	// Find the nearest high-cover piece to the Bridge PlayerStart, as the station cover check does.
	float BestCoverDistSq = TNumericLimits<float>::Max();
	for (ASRCoverActor* Candidate : Generator->GetCoverActors())
	{
		if (!IsValid(Candidate) || Candidate->GetCoverType() != ESRCoverType::High)
		{
			continue;
		}
		const float DistSq = FVector::DistSquared2D(Candidate->GetCoverOrigin(), StartLocation);
		if (DistSq < BestCoverDistSq)
		{
			BestCoverDistSq = DistSq;
			Cover = Candidate;
		}
	}

	const FVector Eye = LocalMarine->GetPawnViewLocation();
	FHitResult WallHit;
	const bool bWallFound = FindStationWall(Eye, WallHit);
	if (bWallFound)
	{
		WallActor = WallHit.GetActor();
		WallPoint = WallHit.ImpactPoint;
		WallNormal = WallHit.ImpactNormal.GetSafeNormal();
		WallComponent = WallHit.GetComponent() ? WallHit.GetComponent()->GetName() : TEXT("none");
	}

	FActorSpawnParameters Params;
	Params.Owner = LocalMarine;
	Params.Instigator = LocalMarine;
	Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	TestWeapon = World->SpawnActor<ASRWeaponBase>(ASRTestRifle::StaticClass(), LocalMarine->GetActorTransform(), Params);
	if (TestWeapon)
	{
		SRSetTestSpreadEnabled(TestWeapon, false);
		TestWeapon->SetEquippedBy(LocalMarine);
	}
	ProjectileWeapon = World->SpawnActor<ASRWeaponBase>(ASRTestProjectileWeapon::StaticClass(), LocalMarine->GetActorTransform(), Params);
	if (ProjectileWeapon)
	{
		SRSetTestSpreadEnabled(ProjectileWeapon, false);
		ProjectileWeapon->SetEquippedBy(LocalMarine);
	}

	const bool bReady = LocalMarine && LocalPC && TestWeapon && TestWeapon->GetStats().bHitscan
		&& TestWeapon->GetCurrentAmmo() > 0 && ProjectileWeapon && !ProjectileWeapon->GetStats().bHitscan
		&& ProjectileWeapon->GetCurrentAmmo() > 0 && Cover.IsValid() && bWallFound;
	Check(bReady, TEXT("station wall, cover, player rifle and bolt weapon are ready"),
		FString::Printf(TEXT("wall=%s component=%s point=%s normal=%s cover=%s height=%.0f spawn=%s rifle=%s(%d) boltWeapon=%s(%d) eye=%s"),
			bWallFound ? *GetNameSafe(WallActor.Get()) : TEXT("none"), bWallFound ? *WallComponent : TEXT("none"),
			bWallFound ? *WallPoint.ToCompactString() : TEXT("none"),
			bWallFound ? *WallNormal.ToCompactString() : TEXT("none"),
			Cover.IsValid() ? *Cover->GetName() : TEXT("none"), Cover.IsValid() ? Cover->CoverHeight : 0.0f,
			*StartLocation.ToCompactString(), TestWeapon ? *TestWeapon->GetName() : TEXT("none"),
			TestWeapon ? TestWeapon->GetCurrentAmmo() : 0,
			ProjectileWeapon ? *ProjectileWeapon->GetName() : TEXT("none"),
			ProjectileWeapon ? ProjectileWeapon->GetCurrentAmmo() : 0, *Eye.ToCompactString()));
	if (!bReady)
	{
		Finish();
		return;
	}

	Cases = {
		{ TEXT("player bolt"), TEXT("wall"), false, false, true },
		{ TEXT("player bolt"), TEXT("cover"), false, true, true },
		{ TEXT("player hitscan"), TEXT("wall"), false, false, false },
		{ TEXT("player hitscan"), TEXT("cover"), false, true, false },
		{ TEXT("enemy"), TEXT("wall"), true, false, false },
		{ TEXT("enemy"), TEXT("cover"), true, true, false }
	};
	CaseIndex = 0;
	BeginPhase(EPhase::NextCase, 0.12f);
}

void ASRStationImpactCheck::SetupCase()
{
	CleanupEnemy();
	CleanupTarget();
	ExpectedActor = nullptr;
	ExpectedComponent.Reset();
	bSetupOk = false;
	ShotHitActor = nullptr;
	bShotHit = false;
	ShotProjectile = nullptr;
	bProjectileHit = false;
	ProjectileHitActor = nullptr;
	ProjectileHitPoint = FVector::ZeroVector;
	BoltsSpawned = 0;

	if (!Cases.IsValidIndex(CaseIndex))
	{
		Finish();
		return;
	}
	Current = Cases[CaseIndex];
	ASRMarineCharacter* LocalMarine = Marine.Get();
	APlayerController* LocalPC = PC.Get();
	UWorld* World = GetWorld();
	if (!LocalMarine || !LocalPC || !World)
	{
		Check(false, TEXT("station impact case can be set up"), TEXT("missing Marine, controller or World"));
		Finish();
		return;
	}

	const FString Base = FString::Printf(TEXT("%s %s"), Current.Shooter, Current.Surface);
	ASRCoverActor* TargetCover = Cover.Get();
	if (Current.bCover && !TargetCover)
	{
		Check(false, Base + TEXT(" setup"), TEXT("no station cover actor"));
		Finish();
		return;
	}
	if (!Current.bCover && !WallActor.IsValid())
	{
		Check(false, Base + TEXT(" setup"), TEXT("no station wall found"));
		Finish();
		return;
	}

	if (!Current.bEnemy)
	{
		// Player shots: place the Marine in the Bridge room and aim at a real station surface.
		if (Current.bCover)
		{
			const FVector Origin = TargetCover->GetCoverOrigin();
			const FVector Normal = TargetCover->GetCoverNormal();
			const FVector FaceCenter = Origin + Normal * (TargetCover->CoverDepth * 0.5f)
				+ FVector(0.0f, 0.0f, FMath::Clamp(TargetCover->CoverHeight * 0.6f, 60.0f, 120.0f));
			const FVector Positions[2] = {
				StartLocation,
				FVector(FaceCenter.X, FaceCenter.Y, StartLocation.Z) + Normal * 240.0f
			};
			for (const FVector& Position : Positions)
			{
				LocalMarine->SetActorLocation(Position, false, nullptr, ETeleportType::TeleportPhysics);
				const FVector Eye = LocalMarine->GetPawnViewLocation();
				const FVector ToFace = (FaceCenter - Eye).GetSafeNormal();
				FHitResult Hit;
				if (TraceLine(Eye, FaceCenter + ToFace * 100.0f, LocalMarine, TestWeapon, ECC_Visibility, Hit)
					&& Hit.GetActor() == TargetCover)
				{
					AimPoint = Hit.ImpactPoint;
					ExpectedHitPoint = Hit.ImpactPoint;
					ExpectedActor = TargetCover;
					ExpectedComponent = Hit.GetComponent() ? Hit.GetComponent()->GetName() : TEXT("none");
					bSetupOk = true;
					break;
				}
			}
		}
		else
		{
			LocalMarine->SetActorLocation(StartLocation, false, nullptr, ETeleportType::TeleportPhysics);
			const FVector Eye = LocalMarine->GetPawnViewLocation();
			const FVector ToWall = (WallPoint - Eye).GetSafeNormal();
			FHitResult Hit;
			if (TraceLine(Eye, WallPoint + ToWall * 100.0f, LocalMarine, TestWeapon, ECC_Visibility, Hit))
			{
				AimPoint = Hit.ImpactPoint;
				ExpectedHitPoint = Hit.ImpactPoint;
				ExpectedActor = Hit.GetActor();
				ExpectedComponent = Hit.GetComponent() ? Hit.GetComponent()->GetName() : TEXT("none");
				bSetupOk = Hit.GetActor() == WallActor.Get();
			}
		}

		if (bSetupOk)
		{
			FRotator Aim = (AimPoint - LocalMarine->GetPawnViewLocation()).Rotation();
			Aim.Roll = 0.0f;
			LocalPC->SetControlRotation(Aim);
		}
		Check(bSetupOk, Base + TEXT(" player aim meets the station surface"),
			FString::Printf(TEXT("marine=%s aim=%s expected=%s component=%s surfacePoint=%s"),
				*LocalMarine->GetActorLocation().ToCompactString(), *AimPoint.ToCompactString(),
				*GetNameSafe(ExpectedActor.Get()), *ExpectedComponent, *ExpectedHitPoint.ToCompactString()));
		if (bSetupOk)
		{
			const FVector Eye = LocalMarine->GetPawnViewLocation();
			const FVector ShotDir = (ExpectedHitPoint - Eye).GetSafeNormal();
			BehindTarget = SpawnTargetBehind(ExpectedHitPoint, ShotDir);
			FHitResult BehindHit;
			const bool bTargetBehind = BehindTarget
				&& TraceLine(Eye, ExpectedHitPoint + ShotDir * TargetBehindOffsetCm, LocalMarine, nullptr,
					ECC_Visibility, BehindHit)
				&& BehindHit.GetActor() == ExpectedActor.Get();
			Check(bTargetBehind, Base + TEXT(" target sits behind the station surface"),
				FString::Printf(TEXT("target=%s health=%.1f targetCenter=%s surface=%s traceActor=%s tracePoint=%s"),
					*GetNameSafe(BehindTarget.Get()), BehindTarget ? BehindTarget->GetHealth() : -1.0f,
					*(BehindTarget ? BehindTarget->GetActorLocation() + FVector(0.0f, 0.0f, TargetBodyHalfHeightCm) : FVector::ZeroVector).ToCompactString(), *GetNameSafe(ExpectedActor.Get()),
					*GetNameSafe(BehindHit.GetActor()), *BehindHit.ImpactPoint.ToCompactString()));
		}
	}
	else
	{
		// Enemy shots: force one enemy to aim at the player Marine from the station side.
		FVector EnemyLocation = FVector::ZeroVector;
		FVector MarineLocation = FVector::ZeroVector;
		if (Current.bCover)
		{
			const FVector Origin = TargetCover->GetCoverOrigin();
			const FVector Normal = TargetCover->GetCoverNormal();
			MarineLocation = FVector(Origin.X, Origin.Y, StartLocation.Z) - Normal * (TargetCover->CoverDepth * 0.5f + 90.0f);
			EnemyLocation = FVector(Origin.X, Origin.Y, StartLocation.Z) + Normal * (TargetCover->CoverDepth * 0.5f + 260.0f);
			LocalMarine->SetActorLocation(MarineLocation, false, nullptr, ETeleportType::TeleportPhysics);
			const FVector MarineTarget = LocalMarine->GetCapsuleComponent()
				? LocalMarine->GetCapsuleComponent()->GetComponentLocation() : LocalMarine->GetActorLocation();
			FHitResult ExpectedHit;
			const FVector VirtualEye = EnemyLocation + FVector(0.0f, 0.0f, 50.0f);
			if (TraceLine(VirtualEye, MarineTarget, LocalMarine, nullptr, ECC_Pawn, ExpectedHit)
				&& ExpectedHit.GetActor() == TargetCover)
			{
				Enemy = SpawnEnemyAt(EnemyLocation);
				if (Enemy)
				{
					const FVector Eye = Enemy->GetActorLocation() + FVector(0.0f, 0.0f, 50.0f);
					FHitResult ActualHit;
					if (TraceLine(Eye, MarineTarget, Enemy, nullptr, ECC_Pawn, ActualHit)
						&& ActualHit.GetActor() == TargetCover)
					{
						ExpectedHitPoint = ActualHit.ImpactPoint;
						ExpectedActor = ActualHit.GetActor();
						ExpectedComponent = ActualHit.GetComponent() ? ActualHit.GetComponent()->GetName() : TEXT("none");
						bSetupOk = true;
					}
					Enemy->ForceAttackTarget(LocalMarine);
				}
			}
		}
		else
		{
			LocalMarine->SetActorLocation(FVector(WallPoint.X, WallPoint.Y, StartLocation.Z) - WallNormal * 100.0f,
				false, nullptr, ETeleportType::TeleportPhysics);
			const FVector MarineTarget = LocalMarine->GetCapsuleComponent()
				? LocalMarine->GetCapsuleComponent()->GetComponentLocation() : LocalMarine->GetActorLocation();
			const float Distances[] = { 160.0f, 110.0f, 240.0f, 320.0f };
			for (const float Distance : Distances)
			{
				const FVector Candidate = FVector(WallPoint.X, WallPoint.Y, StartLocation.Z) + WallNormal * Distance;
				const FVector VirtualEye = Candidate + FVector(0.0f, 0.0f, 50.0f);
				FHitResult ExpectedHit;
				if (!TraceLine(VirtualEye, MarineTarget, LocalMarine, nullptr, ECC_Pawn, ExpectedHit)
					|| ExpectedHit.GetActor() != WallActor.Get())
				{
					continue;
				}
				EnemyLocation = Candidate;
				bSetupOk = true;
				break;
			}
			if (bSetupOk)
			{
				Enemy = SpawnEnemyAt(EnemyLocation);
				if (Enemy)
				{
					const FVector Eye = Enemy->GetActorLocation() + FVector(0.0f, 0.0f, 50.0f);
					FHitResult ActualHit;
					if (TraceLine(Eye, MarineTarget, Enemy, nullptr, ECC_Pawn, ActualHit)
						&& ActualHit.GetActor() == WallActor.Get())
					{
						ExpectedHitPoint = ActualHit.ImpactPoint;
						ExpectedActor = ActualHit.GetActor();
						ExpectedComponent = ActualHit.GetComponent() ? ActualHit.GetComponent()->GetName() : TEXT("none");
						bSetupOk = true;
					}
					else
					{
						bSetupOk = false;
					}
					Enemy->ForceAttackTarget(LocalMarine);
				}
				else
				{
					bSetupOk = false;
				}
			}
		}

		Check(bSetupOk, Base + TEXT(" enemy line of fire meets the station surface"),
			FString::Printf(TEXT("enemy=%s marine=%s expected=%s component=%s surfacePoint=%s enemyLocation=%s"),
				Enemy ? *Enemy->GetName() : TEXT("none"), *LocalMarine->GetActorLocation().ToCompactString(),
				*GetNameSafe(ExpectedActor.Get()), *ExpectedComponent, *ExpectedHitPoint.ToCompactString(),
				Enemy ? *Enemy->GetActorLocation().ToCompactString() : TEXT("none")));
		if (!bSetupOk)
		{
			CleanupEnemy();
			++CaseIndex;
			BeginPhase(EPhase::NextCase, 0.12f);
			return;
		}
	}

	StartShot();
	if (Current.bEnemy || Current.bProjectile)
	{
		BeginPhase(EPhase::FirstWait, 0.0f);
	}
	else
	{
		BeginPhase(EPhase::FirstSettle, 0.12f);
	}
}

void ASRStationImpactCheck::StartShot()
{
	const ASRBulletMarkPool* Pool = ASRBulletMarkPool::Find(GetWorld());
	MarkCountBefore = Pool ? Pool->GetLiveMarkCount() : 0;
	ShotHitActor = nullptr;
	ShotHitPoint = FVector::ZeroVector;
	ShotHitNormal = FVector::ZeroVector;
	ShotHitComponent.Reset();
	bShotHit = false;
	ShotProjectile = nullptr;
	bProjectileHit = false;
	ProjectileHitActor = nullptr;
	ProjectileHitPoint = FVector::ZeroVector;
	BoltsSpawned = 0;
	ProjectileAmmoBefore = 0;
	ProjectileAmmoAfter = 0;
	TargetHealthBefore = BehindTarget ? BehindTarget->GetHealth() : -1.0f;

	if (Current.bEnemy)
	{
		MarineHealthBefore = Marine.IsValid() ? Marine->GetHealth() : 0.0f;
		ShotsBefore = Enemy ? Enemy->GetShotsFired() : 0;
		if (Enemy)
		{
			Enemy->AllowOneShotNow();
		}
		return;
	}

	ASRMarineCharacter* LocalMarine = Marine.Get();
	APlayerController* LocalPC = PC.Get();
	if (!LocalMarine || !LocalPC)
	{
		return;
	}

	if (Current.bProjectile)
	{
		ASRWeaponBase* Weapon = ProjectileWeapon;
		if (!Weapon)
		{
			return;
		}
		FRotator Aim = (AimPoint - LocalMarine->GetPawnViewLocation()).Rotation();
		Aim.Roll = 0.0f;
		LocalPC->SetControlRotation(Aim);
		ProjectileAmmoBefore = Weapon->GetCurrentAmmo();
		SpawnHandle = Weapon->OnProjectileSpawned.AddUObject(this, &ASRStationImpactCheck::OnProjectileSpawned);
		Weapon->StartFire(&Aim, true);
		Weapon->StopFire();
		if (SpawnHandle.IsValid())
		{
			Weapon->OnProjectileSpawned.Remove(SpawnHandle);
			SpawnHandle.Reset();
		}
		ProjectileAmmoAfter = Weapon->GetCurrentAmmo();
		return;
	}

	ASRWeaponBase* Weapon = TestWeapon;
	AmmoBefore = 0;
	AmmoAfter = 0;
	if (!Weapon)
	{
		return;
	}
	FRotator Aim = (AimPoint - LocalMarine->GetPawnViewLocation()).Rotation();
	Aim.Roll = 0.0f;
	LocalPC->SetControlRotation(Aim);
	AmmoBefore = Weapon->GetCurrentAmmo();
	ShotHandle = Weapon->OnShotResolved.AddUObject(this, &ASRStationImpactCheck::OnShotResolved);
	Weapon->StartFire(&Aim, true);
	Weapon->StopFire();
	if (ShotHandle.IsValid())
	{
		Weapon->OnShotResolved.Remove(ShotHandle);
		ShotHandle.Reset();
	}
	AmmoAfter = Weapon->GetCurrentAmmo();
}

void ASRStationImpactCheck::OnShotResolved(float TimeSeconds, float AimPitch, float Spread, bool bHit, const FHitResult& Hit)
{
	bShotHit = bHit;
	if (bHit)
	{
		ShotHitActor = Hit.GetActor();
		ShotHitPoint = Hit.ImpactPoint;
		ShotHitNormal = Hit.ImpactNormal;
		ShotHitComponent = Hit.GetComponent() ? Hit.GetComponent()->GetName() : TEXT("none");
	}
}

void ASRStationImpactCheck::OnProjectileSpawned(ASRProjectile* Projectile)
{
	++BoltsSpawned;
	ShotProjectile = Projectile;
	if (Projectile)
	{
		Projectile->OnProjectileHit.AddUObject(this, &ASRStationImpactCheck::OnProjectileHit);
	}
}

void ASRStationImpactCheck::OnProjectileHit(ASRProjectile* Projectile, AActor* HitActor, const FVector& HitPoint)
{
	bProjectileHit = true;
	ProjectileHitActor = HitActor;
	ProjectileHitPoint = HitPoint;
}

void ASRStationImpactCheck::BeginSecondShot()
{
	StartShot();
	if (Current.bEnemy || Current.bProjectile)
	{
		BeginPhase(EPhase::SecondWait, 0.0f);
	}
	else
	{
		BeginPhase(EPhase::SecondSettle, 0.12f);
	}
}

void ASRStationImpactCheck::EvaluateShot(bool bFirst)
{
	const FString Label = FString::Printf(TEXT("%s %s shot %d"), Current.Shooter, Current.Surface, bFirst ? 1 : 2);
	const bool bFired = Current.bEnemy
		? (Enemy && Enemy->GetShotsFired() == ShotsBefore + 1)
		: Current.bProjectile
			? (ProjectileAmmoBefore - ProjectileAmmoAfter == 1 && BoltsSpawned == 1)
			: (AmmoBefore - AmmoAfter == 1);
	FString FireDetail;
	if (Current.bEnemy)
	{
		FireDetail = FString::Printf(TEXT("enemy=%s shots=%d before=%d ammo=%d/%d"), Enemy ? *Enemy->GetName() : TEXT("none"),
			Enemy ? Enemy->GetShotsFired() : -1, ShotsBefore, Enemy ? Enemy->GetCurrentAmmo() : -1,
			Enemy ? Enemy->GetMagazineSize() : -1);
	}
	else if (Current.bProjectile)
	{
		FireDetail = FString::Printf(TEXT("weapon=%s ammo=%d/%d boltsSpawned=%d projectileHit=%d"),
			*GetNameSafe(ProjectileWeapon), ProjectileAmmoBefore, ProjectileAmmoAfter, BoltsSpawned,
			bProjectileHit ? 1 : 0);
	}
	else
	{
		FireDetail = FString::Printf(TEXT("weapon=%s ammo=%d/%d resolvedHit=%d"), *GetNameSafe(TestWeapon), AmmoBefore, AmmoAfter,
			bShotHit ? 1 : 0);
	}
	Check(bFired, Label + TEXT(" fires one round"), FireDetail);

	bool bHitSurface = false;
	FString HitDetail;
	if (Current.bEnemy)
	{
		const float HealthAfter = Marine.IsValid() ? Marine->GetHealth() : -1.0f;
		bHitSurface = bSetupOk && bFired && FMath::IsNearlyEqual(HealthAfter, MarineHealthBefore, 0.01f);
		HitDetail = FString::Printf(TEXT("targetHealth=%.1f/%.1f expected=%s component=%s surfacePoint=%s"),
			MarineHealthBefore, HealthAfter, *GetNameSafe(ExpectedActor.Get()), *ExpectedComponent,
			*ExpectedHitPoint.ToCompactString());
	}
	else if (Current.bProjectile)
	{
		int32 LiveBolts = 0;
		if (UWorld* World = GetWorld())
		{
			for (TActorIterator<ASRProjectile> It(World); It; ++It)
			{
				if (IsValid(*It))
				{
					++LiveBolts;
				}
			}
		}
		const bool bSameSurface = bProjectileHit && ProjectileHitActor.Get() == ExpectedActor.Get()
			&& FVector::Dist(ProjectileHitPoint, ExpectedHitPoint) <= MaxSurfacePointOffsetCm;
		const bool bBoltStopped = !IsValid(ShotProjectile.Get()) && LiveBolts == 0;
		bHitSurface = bSetupOk && bFired && bSameSurface && bBoltStopped;
		HitDetail = FString::Printf(TEXT("hit=%d actor=%s expected=%s point=%s expectedPoint=%s boltsSpawned=%d boltAlive=%d liveBolts=%d"),
			bProjectileHit ? 1 : 0, *GetNameSafe(ProjectileHitActor.Get()), *GetNameSafe(ExpectedActor.Get()),
			*ProjectileHitPoint.ToCompactString(), *ExpectedHitPoint.ToCompactString(), BoltsSpawned,
			IsValid(ShotProjectile.Get()) ? 1 : 0, LiveBolts);
	}
	else
	{
		const bool bSameSurface = ShotHitActor.Get() == ExpectedActor.Get()
			&& ShotHitComponent == ExpectedComponent
			&& FVector::Dist(ShotHitPoint, ExpectedHitPoint) <= MaxSurfacePointOffsetCm;
		bHitSurface = bSetupOk && bShotHit && bSameSurface;
		HitDetail = FString::Printf(TEXT("hit=%d actor=%s expected=%s component=%s expectedComponent=%s point=%s expectedPoint=%s normal=%s"),
			bShotHit ? 1 : 0, *GetNameSafe(ShotHitActor.Get()), *GetNameSafe(ExpectedActor.Get()),
			*ShotHitComponent, *ExpectedComponent, *ShotHitPoint.ToCompactString(),
			*ExpectedHitPoint.ToCompactString(), *ShotHitNormal.ToCompactString());
	}
	Check(bHitSurface, Label + TEXT(" stops on the station surface"), HitDetail);

	const ASRBulletMarkPool* Pool = ASRBulletMarkPool::Find(GetWorld());
	const int32 MarkCountAfter = Pool ? Pool->GetLiveMarkCount() : 0;
	FVector NewestMark = FVector::ZeroVector;
	const bool bHasNewest = Pool && Pool->GetNewestMarkLocation(NewestMark);
	const float MarkDistance = bHasNewest ? FVector::Dist(NewestMark, ExpectedHitPoint) : -1.0f;
	const bool bMarkOk = bSetupOk && bHitSurface && (MarkCountAfter - MarkCountBefore) == 1
		&& bHasNewest && MarkDistance <= MaxBulletMarkDistanceCm;
	const FString MarkLabel = bFirst
		? Label + TEXT(" leaves a gunshot mark on the hit surface")
		: Label + TEXT(" hits the surface past the existing mark");
	Check(bMarkOk, MarkLabel,
		FString::Printf(TEXT("newMarks=%d newest=%s distance=%.2fcm pool=%d/%d collisionFree=%d"),
			MarkCountAfter - MarkCountBefore, *NewestMark.ToCompactString(), MarkDistance,
			MarkCountAfter, ASRBulletMarkPool::MaxMarks, IsMarkPoolCollisionFree() ? 1 : 0));

	bool bTargetOk = true;
	if (!Current.bEnemy)
	{
		const float TargetHealthAfter = BehindTarget ? BehindTarget->GetHealth() : -1.0f;
		const bool bTargetAlive = BehindTarget && BehindTarget->IsAlive();
		bTargetOk = BehindTarget && bTargetAlive
			&& FMath::IsNearlyEqual(TargetHealthAfter, TargetHealthBefore, 0.01f);
		Check(bTargetOk, Label + TEXT(" does not damage the target behind the surface"),
			FString::Printf(TEXT("target=%s health=%.1f/%.1f alive=%d targetCenter=%s"),
				*GetNameSafe(BehindTarget.Get()), TargetHealthBefore, TargetHealthAfter, bTargetAlive ? 1 : 0,
				*(BehindTarget ? BehindTarget->GetActorLocation() + FVector(0.0f, 0.0f, TargetBodyHalfHeightCm) : FVector::ZeroVector).ToCompactString()));
	}

	LogStep(Label + TEXT(" result"), FString::Printf(TEXT("fired=%d stop=%d mark=%d target=%d hits=%d"),
		bFired ? 1 : 0, bHitSurface ? 1 : 0, bMarkOk ? 1 : 0, bTargetOk ? 1 : 0, MarkCountAfter));
}

void ASRStationImpactCheck::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	if (bFinished)
	{
		return;
	}
	TotalTime += DeltaSeconds;
	PhaseTime += DeltaSeconds;
	if (TotalTime > 40.0f)
	{
		Check(false, TEXT("station impact check finishes in time"), TEXT("the check sequence did not finish in 40 s"));
		Finish();
		return;
	}

	if (!Marine.IsValid())
	{
		Marine = Cast<ASRMarineCharacter>(UGameplayStatics::GetPlayerCharacter(this, 0));
		if (Marine.IsValid() && !PC.IsValid())
		{
			PC = Cast<APlayerController>(Marine->GetController());
		}
	}
	if (!PC.IsValid() && Marine.IsValid())
	{
		PC = Cast<APlayerController>(Marine->GetController());
	}
	if (!Generator.IsValid() && GetWorld())
	{
		for (TActorIterator<ASRStationGenerator> It(GetWorld()); It; ++It)
		{
			Generator = *It;
			break;
		}
	}

	switch (Phase)
	{
	case EPhase::WaitForWorld:
	{
		if (!Marine.IsValid() || !PC.IsValid() || !Generator.IsValid())
		{
			if (PhaseTime > 15.0f)
			{
				Check(false, TEXT("station and Marine are ready"), TEXT("no Marine, PlayerController or station generator"));
				Finish();
			}
			break;
		}
		if (Generator->GetCoverActors().Num() == 0 || Generator->GetBuiltParts().Num() == 0)
		{
			if (PhaseTime > 15.0f)
			{
				Check(false, TEXT("station geometry is generated"), TEXT("the station generator spawned no cover actors or parts"));
				Finish();
			}
			break;
		}
		if (PhaseTime >= 0.25f)
		{
			BeginWorld();
		}
		break;
	}

	case EPhase::NextCase:
	{
		if (PhaseTime >= PhaseDuration)
		{
			if (CaseIndex >= Cases.Num())
			{
				Finish();
				break;
			}
			SetupCase();
		}
		break;
	}

	case EPhase::FirstWait:
	{
		const bool bShotSeen = (Current.bEnemy && Enemy && Enemy->GetShotsFired() == ShotsBefore + 1)
			|| (Current.bProjectile && bProjectileHit);
		if (bShotSeen)
		{
			BeginPhase(EPhase::FirstSettle, Current.bProjectile ? 0.12f : 0.10f);
			break;
		}
		if (PhaseTime > (Current.bProjectile ? 4.0f : 2.5f))
		{
			EvaluateShot(true);
			BeginSecondShot();
		}
		break;
	}

	case EPhase::FirstSettle:
	{
		if (PhaseTime >= PhaseDuration)
		{
			EvaluateShot(true);
			const bool bCaptureCase = (!Current.bEnemy && Current.bProjectile && CaseIndex < 2)
				|| (Current.bEnemy && (CaseIndex == 4 || CaseIndex == 5));
			if (bCaptureMark && MarksCaptured < 4 && bCaptureCase)
			{
				BeginMarkCapture();
				break;
			}
			BeginSecondShot();
		}
		break;
	}

	case EPhase::SecondWait:
	{
		const bool bShotSeen = (Current.bEnemy && Enemy && Enemy->GetShotsFired() == ShotsBefore + 1)
			|| (Current.bProjectile && bProjectileHit);
		if (bShotSeen)
		{
			BeginPhase(EPhase::SecondSettle, Current.bProjectile ? 0.12f : 0.10f);
			break;
		}
		if (PhaseTime > (Current.bProjectile ? 4.0f : 2.5f))
		{
			EvaluateShot(false);
			CleanupEnemy();
			++CaseIndex;
			BeginPhase(EPhase::NextCase, 0.12f);
		}
		break;
	}

	case EPhase::SecondSettle:
	{
		if (PhaseTime >= PhaseDuration)
		{
			EvaluateShot(false);
			CleanupEnemy();
			++CaseIndex;
			BeginPhase(EPhase::NextCase, 0.12f);
		}
		break;
	}

	case EPhase::MarkCaptureWait:
	{
		const FString FullPath = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / MarkCaptureFile);
		if (!bMarkCaptureRequested)
		{
			if (PhaseTime >= 0.5f && CaptureCamera)
			{
				IFileManager::Get().Delete(*FullPath, false, true, true);
				MarkCaptureRequestTime = TotalTime;
				bMarkCaptureRequested = true;
				FScreenshotRequest::RequestScreenshot(FullPath, false, false);
			}
			else if (PhaseTime > 4.0f)
			{
				Check(false, TEXT("mark screenshot saved from the in-game camera"), TEXT("camera was not ready"));
				++MarksCaptured;
				BeginSecondShot();
			}
			break;
		}
		const int64 Bytes = IFileManager::Get().FileSize(*FullPath);
		const bool bRequestDone = !FScreenshotRequest::IsScreenshotRequested();
		if ((bRequestDone && Bytes > 0 && TotalTime - MarkCaptureRequestTime >= 0.25f)
			|| TotalTime - MarkCaptureRequestTime > 4.0f)
		{
			Check(bRequestDone && Bytes > 0, TEXT("mark screenshot saved from the in-game camera"),
				FString::Printf(TEXT("file=%s bytes=%lld requested=%.2fs camera=%s mark=%s"),
					*FullPath, Bytes, TotalTime - MarkCaptureRequestTime,
					CaptureCamera ? *CaptureCamera->GetActorLocation().ToCompactString() : TEXT("none"),
					*ExpectedHitPoint.ToCompactString()));
			if (CaptureLight)
			{
				CaptureLight->SetVisibility(false);
			}
			if (APlayerController* LocalPC = PC.Get())
			{
				if (Marine.IsValid())
				{
					LocalPC->SetViewTarget(Marine.Get());
				}
			}
			++MarksCaptured;
			bMarkCaptureRequested = false;
			BeginSecondShot();
		}
		break;
	}

	case EPhase::Finished:
	default:
		break;
	}
}

void ASRStationImpactCheck::Finish()
{
	if (bFinished)
	{
		return;
	}
	bFinished = true;
	CleanupEnemy();
	CleanupTarget();

	const FString Summary = FString::Printf(TEXT("RESULT: %s (%d checks, %d failed)"),
		Failures == 0 ? TEXT("PASS") : TEXT("FAIL"), Checks, Failures);
	Results.Add(Summary);
	if (Failures == 0)
	{
		UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[StationImpactCheck] %s"), *Summary);
	}
	else
	{
		UE_LOG(LogAetherwakeEmpires, Error, TEXT("[StationImpactCheck] %s"), *Summary);
	}

	const FString Path = FPaths::ProjectSavedDir() / TEXT("StationImpactReport.txt");
	FFileHelper::SaveStringToFile(FString::Join(Results, TEXT("\n")) + TEXT("\n"), *Path);
	UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[StationImpactCheck] report written to %s"), *Path);

	if (APlayerController* LocalPC = PC.IsValid() ? PC.Get() : UGameplayStatics::GetPlayerController(this, 0))
	{
		UKismetSystemLibrary::QuitGame(this, LocalPC, EQuitPreference::Quit, false);
	}
	else
	{
		FPlatformMisc::RequestExit(false);
	}
}
