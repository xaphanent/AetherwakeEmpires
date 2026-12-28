#include "Tests/SRImpactSurfaceCheck.h"

#include "AetherwakeEmpires.h"
#include "Components/StaticMeshComponent.h"
#include "Cover/SRCoverActor.h"
#include "Cover/SRCoverComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerController.h"
#include "HAL/PlatformMisc.h"
#include "Kismet/GameplayStatics.h"
#include "Kismet/KismetSystemLibrary.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Player/SRMarineCharacter.h"
#include "Tests/SRTestWeapons.h"
#include "Weapons/SRImpactEffect.h"
#include "Weapons/SRProjectile.h"
#include "Weapons/SRWeaponBase.h"

namespace
{
	constexpr float ShotDistanceCm = 350.0f;
	constexpr float TargetHalfWidthCm = 100.0f;
	constexpr float WallThicknessCm = 20.0f;
	constexpr float WallHeightCm = 200.0f;
	constexpr float CoverHeightCm = 110.0f;
	constexpr float CoverHalfWidthCm = 100.0f;
	constexpr float CoverDepthCm = 40.0f;
	constexpr float MaxBulletMarkDistanceCm = 3.0f;
}

ASRImpactSurfaceCheck::ASRImpactSurfaceCheck()
{
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.TickInterval = 0.0f;
}

void ASRImpactSurfaceCheck::BeginPhase(EPhase NewPhase, float Duration)
{
	Phase = NewPhase;
	PhaseTime = 0.0f;
	PhaseDuration = Duration;
}

void ASRImpactSurfaceCheck::LogStep(const FString& Step, const FString& Detail)
{
	const FString Line = FString::Printf(TEXT("STEP  %5.2fs  %-24s %s"), TotalTime, *Step, *Detail);
	Results.Add(Line);
	UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[ImpactSurfaceCheck] %s"), *Line);
}

void ASRImpactSurfaceCheck::Check(bool bCondition, const FString& Step, const FString& Detail)
{
	++Checks;
	if (!bCondition)
	{
		++Failures;
	}
	const FString Line = FString::Printf(TEXT("%s  %-58s %s"), bCondition ? TEXT("PASS") : TEXT("FAIL"), *Step, *Detail);
	Results.Add(Line);
	if (bCondition)
	{
		UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[ImpactSurfaceCheck] %s"), *Line);
	}
	else
	{
		UE_LOG(LogAetherwakeEmpires, Error, TEXT("[ImpactSurfaceCheck] %s"), *Line);
	}
}

void ASRImpactSurfaceCheck::BeginWorld()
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
		Check(false, TEXT("Marine, controller and world are ready"), TEXT("missing Pawn, PlayerController or World"));
		Finish();
		return;
	}

	Cases = {
		{ TEXT("hitscan"), TEXT("wall"), true, ESurface::Wall },
		{ TEXT("projectile"), TEXT("wall"), false, ESurface::Wall },
		{ TEXT("hitscan"), TEXT("cover"), true, ESurface::Cover },
		{ TEXT("projectile"), TEXT("cover"), false, ESurface::Cover }
	};

	if (UCharacterMovementComponent* Move = LocalMarine->GetCharacterMovement())
	{
		Move->StopMovementImmediately();
		Move->SetMovementMode(MOVE_None);
	}
	if (USRCoverComponent* CoverComp = LocalMarine->GetCoverComponent())
	{
		CoverComp->ExitCover();
	}
	// High in open air on the cover test map, away from every placed prop and cover piece.
	LocalMarine->SetActorLocation(FVector(-1400.0f, -1300.0f, 800.0f), false, nullptr, ETeleportType::TeleportPhysics);
	LocalMarine->SetActorRotation(FRotator::ZeroRotator);
	LocalPC->SetControlRotation(FRotator::ZeroRotator);

	FActorSpawnParameters Params;
	Params.Owner = LocalMarine;
	Params.Instigator = LocalMarine;
	Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;

	HitscanWeapon = World->SpawnActor<ASRWeaponBase>(ASRTestRifle::StaticClass(), LocalMarine->GetActorTransform(), Params);
	ProjectileWeapon = World->SpawnActor<ASRWeaponBase>(ASRTestProjectileWeapon::StaticClass(), LocalMarine->GetActorTransform(), Params);
	if (HitscanWeapon)
	{
		SRSetTestSpreadEnabled(HitscanWeapon, false);
		HitscanWeapon->SetEquippedBy(LocalMarine);
	}
	if (ProjectileWeapon)
	{
		SRSetTestSpreadEnabled(ProjectileWeapon, false);
		ProjectileWeapon->SetEquippedBy(LocalMarine);
	}

	const bool bWeaponsOk = HitscanWeapon && ProjectileWeapon
		&& HitscanWeapon->GetStats().bHitscan && !ProjectileWeapon->GetStats().bHitscan
		&& HitscanWeapon->GetCurrentAmmo() > 0 && ProjectileWeapon->GetCurrentAmmo() > 0;
	Check(bWeaponsOk, TEXT("hitscan and projectile test weapons are loaded"),
		FString::Printf(TEXT("hitscan=%s (%d ammo, hitscan=%d) projectile=%s (%d ammo, hitscan=%d) eye=%s"),
			HitscanWeapon ? *HitscanWeapon->GetName() : TEXT("none"),
			HitscanWeapon ? HitscanWeapon->GetCurrentAmmo() : 0,
			HitscanWeapon && HitscanWeapon->GetStats().bHitscan ? 1 : 0,
			ProjectileWeapon ? *ProjectileWeapon->GetName() : TEXT("none"),
			ProjectileWeapon ? ProjectileWeapon->GetCurrentAmmo() : 0,
			ProjectileWeapon && ProjectileWeapon->GetStats().bHitscan ? 1 : 0,
			*LocalMarine->GetPawnViewLocation().ToCompactString()));
	if (!bWeaponsOk)
	{
		Finish();
		return;
	}

	CaseIndex = 0;
	BeginPhase(EPhase::NextCase, 0.10f);
}

void ASRImpactSurfaceCheck::CleanupTarget()
{
	if (CaseProjectile.IsValid())
	{
		CaseProjectile->Destroy();
	}
	CaseProjectile = nullptr;
	if (TargetActor)
	{
		TargetActor->Destroy();
		TargetActor = nullptr;
	}
}

void ASRImpactSurfaceCheck::CollectMarks()
{
	const ASRBulletMarkPool* Pool = ASRBulletMarkPool::Find(GetWorld());
	MarkCountBefore = Pool ? Pool->GetLiveMarkCount() : 0;
}

void ASRImpactSurfaceCheck::SetupCase()
{
	CleanupTarget();

	ASRMarineCharacter* LocalMarine = Marine.Get();
	APlayerController* LocalPC = PC.Get();
	UWorld* World = GetWorld();
	if (!LocalMarine || !LocalPC || !World || !Cases.IsValidIndex(CaseIndex))
	{
		Check(false, TEXT("the impact test case can be set up"), TEXT("missing Marine, controller, world or case"));
		Finish();
		return;
	}

	Case = Cases[CaseIndex];
	Eye = LocalMarine->GetPawnViewLocation();
	Forward = FVector(1.0f, 0.0f, 0.0f);
	FrontPoint = Eye + Forward * ShotDistanceCm;
	FrontX = FrontPoint.X;

	FActorSpawnParameters Params;
	Params.Owner = this;
	Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;

	if (Case.Surface == ESurface::Wall)
	{
		UStaticMesh* CubeMesh = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
		AActor* Wall = CubeMesh
			? World->SpawnActor<AActor>(AActor::StaticClass(), FTransform(FrontPoint + Forward * (WallThicknessCm * 0.5f)), Params)
			: nullptr;
		if (Wall)
		{
			UStaticMeshComponent* WallMesh = NewObject<UStaticMeshComponent>(Wall, TEXT("ImpactCheckWallMesh"));
			WallMesh->SetMobility(EComponentMobility::Movable);
			WallMesh->SetStaticMesh(CubeMesh);
			WallMesh->SetCollisionProfileName(TEXT("BlockAll"));
			WallMesh->SetCollisionEnabled(ECollisionEnabled::QueryAndPhysics);
			WallMesh->SetGenerateOverlapEvents(false);
			Wall->SetRootComponent(WallMesh);
			WallMesh->RegisterComponent();
			WallMesh->SetWorldLocation(FrontPoint + Forward * (WallThicknessCm * 0.5f));
			WallMesh->SetWorldScale3D(FVector(WallThicknessCm / 100.0f, TargetHalfWidthCm * 2.0f / 100.0f, WallHeightCm / 100.0f));
			TargetActor = Wall;
		}
	}
	else
	{
		const FVector CoverLocation = FrontPoint + FVector(CoverDepthCm * 0.5f, 0.0f, -CoverHeightCm * 0.5f);
		const FRotator CoverRotation(0.0f, 180.0f, 0.0f);
		ASRCoverActor* Cover = World->SpawnActor<ASRCoverActor>(
			ASRCoverActor::StaticClass(), FTransform(CoverRotation, CoverLocation), Params);
		if (Cover)
		{
			Cover->CoverHeight = CoverHeightCm;
			Cover->CoverHalfWidth = CoverHalfWidthCm;
			Cover->CoverDepth = CoverDepthCm;
			Cover->RebuildCoverMesh();
			Cover->SetActorLocationAndRotation(CoverLocation, CoverRotation);
			TargetActor = Cover;
		}
	}

	const FString Base = FString::Printf(TEXT("%s at %s"), Case.Mode, Case.SurfaceName);
	if (!TargetActor)
	{
		Check(false, Base + TEXT(" target spawns"), TEXT("the wall or cover actor could not spawn"));
		++CaseIndex;
		BeginPhase(EPhase::NextCase, 0.10f);
		return;
	}
	TargetActor->Tags.Add(FName(TEXT("ImpactCheckTarget")));

	CaseAim = (FrontPoint - Eye).Rotation();
	CaseAim.Roll = 0.0f;
	LocalPC->SetControlRotation(CaseAim);

	FCollisionQueryParams PreflightParams(SCENE_QUERY_STAT(SRImpactSurfacePreflight), true, LocalMarine);
	PreflightParams.AddIgnoredActor(HitscanWeapon);
	PreflightParams.AddIgnoredActor(ProjectileWeapon);
	FHitResult PreflightHit;
	const bool bPreflightHit = World->LineTraceSingleByChannel(
		PreflightHit, Eye, Eye + Forward * (ShotDistanceCm + 100.0f), ECC_Visibility, PreflightParams);
	LogStep(TEXT("setup case"), FString::Printf(
		TEXT("case=%d/%d %s at %s target=%s frontX=%.1f eye=%s preHit=%s preX=%.1f"),
		CaseIndex + 1, Cases.Num(), Case.Mode, Case.SurfaceName,
		*TargetActor->GetName(), FrontX, *Eye.ToCompactString(),
		bPreflightHit && PreflightHit.GetActor() ? *PreflightHit.GetActor()->GetName() : TEXT("none"),
		bPreflightHit ? static_cast<float>(PreflightHit.ImpactPoint.X) : -9999.0f));

	bShotHit = false;
	ShotHitActor = nullptr;
	ShotHitComponent.Reset();
	ShotHitPoint = FVector::ZeroVector;
	ShotHitNormal = FVector::ZeroVector;
	ShotAmmoBefore = 0;
	ShotAmmoAfter = 0;

	BoltsSpawned = 0;
	BoltSpawnPoint = FVector::ZeroVector;
	bProjectileHit = false;
	ProjectileHitActor = nullptr;
	ProjectileHitPoint = FVector::ZeroVector;
	ProjectileAmmoBefore = 0;
	ProjectileAmmoAfter = 0;
	CaseProjectile = nullptr;

	CollectMarks();

	if (Case.bHitscan)
	{
		FireHitscan();
		BeginPhase(EPhase::HitscanSettle, 0.12f);
	}
	else
	{
		FireProjectile();
		BeginPhase(EPhase::ProjectileWait, 0.0f);
	}
}

void ASRImpactSurfaceCheck::FireHitscan()
{
	ASRWeaponBase* Weapon = HitscanWeapon;
	if (!Weapon)
	{
		return;
	}
	ShotAmmoBefore = Weapon->GetCurrentAmmo();
	ShotHandle = Weapon->OnShotResolved.AddUObject(this, &ASRImpactSurfaceCheck::OnShotResolved);
	Weapon->StartFire(&CaseAim, true);
	Weapon->StopFire();
	if (ShotHandle.IsValid())
	{
		Weapon->OnShotResolved.Remove(ShotHandle);
		ShotHandle.Reset();
	}
	ShotAmmoAfter = Weapon->GetCurrentAmmo();
}

void ASRImpactSurfaceCheck::FireProjectile()
{
	ASRWeaponBase* Weapon = ProjectileWeapon;
	if (!Weapon)
	{
		return;
	}
	ProjectileAmmoBefore = Weapon->GetCurrentAmmo();
	SpawnHandle = Weapon->OnProjectileSpawned.AddUObject(this, &ASRImpactSurfaceCheck::OnProjectileSpawned);
	Weapon->StartFire(&CaseAim, true);
	Weapon->StopFire();
	if (SpawnHandle.IsValid())
	{
		Weapon->OnProjectileSpawned.Remove(SpawnHandle);
		SpawnHandle.Reset();
	}
	ProjectileAmmoAfter = Weapon->GetCurrentAmmo();
}

void ASRImpactSurfaceCheck::OnShotResolved(float TimeSeconds, float AimPitch, float Spread, bool bHit, const FHitResult& Hit)
{
	bShotHit = bHit;
	if (bHit)
	{
		ShotHitActor = Hit.GetActor();
		ShotHitPoint = Hit.ImpactPoint;
		ShotHitNormal = Hit.ImpactNormal;
		ShotHitComponent = Hit.GetComponent() ? Hit.GetComponent()->GetName() : TEXT("none");
	}
	else
	{
		ShotHitActor = nullptr;
		ShotHitComponent.Reset();
	}
}

void ASRImpactSurfaceCheck::OnProjectileSpawned(ASRProjectile* Projectile)
{
	++BoltsSpawned;
	CaseProjectile = Projectile;
	BoltSpawnPoint = Projectile ? Projectile->GetActorLocation() : FVector::ZeroVector;
	if (Projectile)
	{
		Projectile->OnProjectileHit.AddUObject(this, &ASRImpactSurfaceCheck::OnProjectileHit);
	}
}

void ASRImpactSurfaceCheck::OnProjectileHit(ASRProjectile* Projectile, AActor* HitActor, const FVector& HitPoint)
{
	bProjectileHit = true;
	ProjectileHitActor = HitActor;
	ProjectileHitPoint = HitPoint;
}

int32 ASRImpactSurfaceCheck::CountNewMarksNear(const FVector& HitPoint, FVector& OutNearest, float& OutDistance) const
{
	OutNearest = FVector::ZeroVector;
	OutDistance = TNumericLimits<float>::Max();
	const ASRBulletMarkPool* Pool = ASRBulletMarkPool::Find(GetWorld());
	if (!Pool)
	{
		return 0;
	}
	TArray<FVector> Locations;
	Pool->GetLiveMarkLocations(Locations);
	for (const FVector& Location : Locations)
	{
		const float Dist = FVector::Dist(Location, HitPoint);
		if (Dist < OutDistance)
		{
			OutDistance = Dist;
			OutNearest = Location;
		}
	}
	return Pool->GetLiveMarkCount() - MarkCountBefore;
}

void ASRImpactSurfaceCheck::EvaluateCase()
{
	if (!Cases.IsValidIndex(CaseIndex))
	{
		return;
	}
	const FCase& Current = Cases[CaseIndex];
	const bool bHitscan = Current.bHitscan;
	const FString Base = FString::Printf(TEXT("%s at %s"), Current.Mode, Current.SurfaceName);
	UWorld* World = GetWorld();

	const bool bFired = bHitscan
		? (ShotAmmoBefore - ShotAmmoAfter == 1)
		: (ProjectileAmmoBefore - ProjectileAmmoAfter == 1 && BoltsSpawned == 1);
	Check(bFired, Base + TEXT(" fires one round"),
		bHitscan
			? FString::Printf(TEXT("weapon=%s ammo=%d/%d resolvedHits=%d"), *GetNameSafe(HitscanWeapon), ShotAmmoBefore, ShotAmmoAfter, bShotHit ? 1 : 0)
			: FString::Printf(TEXT("weapon=%s ammo=%d/%d boltsSpawned=%d"), *GetNameSafe(ProjectileWeapon), ProjectileAmmoBefore, ProjectileAmmoAfter, BoltsSpawned));

	AActor* HitActor = bHitscan ? ShotHitActor.Get() : ProjectileHitActor.Get();
	const bool bHitRecorded = bHitscan ? bShotHit : bProjectileHit;
	const FVector HitPoint = bHitscan ? ShotHitPoint : ProjectileHitPoint;
	const bool bHitTarget = bHitRecorded && HitActor && HitActor == TargetActor.Get();
	Check(bHitTarget, Base + TEXT(" hits the target surface"),
		bHitscan
			? FString::Printf(TEXT("hit=%d actor=%s expected=%s component=%s point=%s normal=%s offsetX=%.2f"),
				bShotHit ? 1 : 0, *GetNameSafe(HitActor), *GetNameSafe(TargetActor), *ShotHitComponent,
				*ShotHitPoint.ToCompactString(), *ShotHitNormal.ToCompactString(),
				bShotHit ? static_cast<float>(ShotHitPoint.X - FrontX) : -9999.0f)
			: FString::Printf(TEXT("hit=%d actor=%s expected=%s point=%s offsetX=%.2f boltStart=%s"),
				bProjectileHit ? 1 : 0, *GetNameSafe(HitActor), *GetNameSafe(TargetActor),
				*ProjectileHitPoint.ToCompactString(),
				bProjectileHit ? static_cast<float>(ProjectileHitPoint.X - FrontX) : -9999.0f,
				*BoltSpawnPoint.ToCompactString()));

	int32 LiveProjectiles = 0;
	float MaxProjectileX = -100000.0f;
	if (World)
	{
		for (TActorIterator<ASRProjectile> It(World); It; ++It)
		{
			++LiveProjectiles;
			MaxProjectileX = FMath::Max(MaxProjectileX, static_cast<float>(It->GetActorLocation().X));
		}
	}
	const float SurfaceOffset = bHitRecorded ? static_cast<float>(HitPoint.X - FrontX) : -9999.0f;
	const float MinSurfaceOffset = bHitscan ? -1.0f : -12.5f;
	const float MaxSurfaceOffset = bHitscan ? 0.75f : 2.0f;
	const float NormalDot = bHitscan ? static_cast<float>(FVector::DotProduct(ShotHitNormal, -Forward)) : 1.0f;
	const bool bBoltStopped = bHitscan || (!CaseProjectile.IsValid() && LiveProjectiles == 0 && MaxProjectileX <= FrontX + 2.0f);
	const bool bStopOk = bHitTarget && SurfaceOffset >= MinSurfaceOffset && SurfaceOffset <= MaxSurfaceOffset
		&& NormalDot >= 0.9f && bBoltStopped;
	Check(bStopOk, Base + TEXT(" stops on the surface without passing through"),
		FString::Printf(TEXT("frontX=%.1f offsetX=%.2f normalDot=%.2f boltAlive=%d liveBolts=%d maxBoltX=%.1f"),
			FrontX, SurfaceOffset, NormalDot,
			(!bHitscan && CaseProjectile.IsValid()) ? 1 : 0, LiveProjectiles,
			LiveProjectiles > 0 ? MaxProjectileX : FrontX));

	FVector NearestMark = FVector::ZeroVector;
	float MarkDistance = -1.0f;
	const int32 NewMarks = CountNewMarksNear(HitPoint, NearestMark, MarkDistance);
	const bool bMarkOk = bHitTarget && NewMarks >= 1
		&& MarkDistance >= 0.0f && MarkDistance <= MaxBulletMarkDistanceCm;
	const ASRBulletMarkPool* MarkPool = ASRBulletMarkPool::Find(World);
	Check(bMarkOk, Base + TEXT(" spawns a bullet mark on the hit"),
		FString::Printf(TEXT("newMarks=%d nearest=%s distance=%.2fcm poolMarks=%d/%d impact=%s"),
			NewMarks, *NearestMark.ToCompactString(), MarkDistance,
			MarkPool ? MarkPool->GetLiveMarkCount() : 0, ASRBulletMarkPool::MaxMarks,
			*HitPoint.ToCompactString()));

	LogStep(Base + TEXT(" result"), FString::Printf(
		TEXT("fired=%d hit=%d stop=%d mark=%d surfaceX=%.1f hitX=%.1f"),
		bFired ? 1 : 0, bHitTarget ? 1 : 0, bStopOk ? 1 : 0, bMarkOk ? 1 : 0,
		FrontX, bHitRecorded ? static_cast<float>(HitPoint.X) : -9999.0f));

	CleanupTarget();
	++CaseIndex;
	BeginPhase(EPhase::NextCase, 0.12f);
}

void ASRImpactSurfaceCheck::Tick(float DeltaSeconds)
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
		Check(false, TEXT("impact surface check finishes in time"), TEXT("the check sequence did not finish in 30 s"));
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

	switch (Phase)
	{
	case EPhase::WaitForWorld:
	{
		if (!Marine.IsValid() || !PC.IsValid())
		{
			if (PhaseTime > 15.0f)
			{
				Check(false, TEXT("Marine and controller are ready"), TEXT("no player Marine or PlayerController"));
				Finish();
			}
			break;
		}
		if (PhaseTime < 0.10f)
		{
			break;
		}
		BeginWorld();
		break;
	}

	case EPhase::NextCase:
	{
		if (PhaseTime < PhaseDuration)
		{
			break;
		}
		if (!bWorldStarted)
		{
			break;
		}
		if (CaseIndex >= Cases.Num())
		{
			Finish();
			break;
		}
		SetupCase();
		break;
	}

	case EPhase::HitscanSettle:
	{
		if (PhaseTime >= PhaseDuration)
		{
			EvaluateCase();
		}
		break;
	}

	case EPhase::ProjectileWait:
	{
		if (bProjectileHit)
		{
			BeginPhase(EPhase::ProjectileSettle, 0.12f);
			break;
		}
		if (PhaseTime > 4.0f)
		{
			LogStep(TEXT("projectile timeout"), FString::Printf(
				TEXT("case=%d/%d %s at %s boltsSpawned=%d boltAlive=%d"),
				CaseIndex + 1, Cases.Num(), Case.Mode, Case.SurfaceName, BoltsSpawned,
				CaseProjectile.IsValid() ? 1 : 0));
			EvaluateCase();
		}
		break;
	}

	case EPhase::ProjectileSettle:
	{
		if (PhaseTime >= PhaseDuration)
		{
			EvaluateCase();
		}
		break;
	}

	case EPhase::Finished:
	default:
		break;
	}
}

void ASRImpactSurfaceCheck::Finish()
{
	if (bFinished)
	{
		return;
	}
	bFinished = true;
	CleanupTarget();

	const FString Summary = FString::Printf(TEXT("RESULT: %s (%d checks, %d failed)"),
		Failures == 0 ? TEXT("PASS") : TEXT("FAIL"), Checks, Failures);
	Results.Add(Summary);
	if (Failures == 0)
	{
		UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[ImpactSurfaceCheck] %s"), *Summary);
	}
	else
	{
		UE_LOG(LogAetherwakeEmpires, Error, TEXT("[ImpactSurfaceCheck] %s"), *Summary);
	}

	const FString Path = FPaths::ProjectSavedDir() / TEXT("ImpactSurfaceReport.txt");
	FFileHelper::SaveStringToFile(FString::Join(Results, TEXT("\n")) + TEXT("\n"), *Path);
	UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[ImpactSurfaceCheck] report written to %s"), *Path);

	if (APlayerController* LocalPC = PC.IsValid() ? PC.Get() : UGameplayStatics::GetPlayerController(this, 0))
	{
		UKismetSystemLibrary::QuitGame(this, LocalPC, EQuitPreference::Quit, false);
	}
	else
	{
		FPlatformMisc::RequestExit(false);
	}
}
