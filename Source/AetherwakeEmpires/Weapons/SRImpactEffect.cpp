#include "Weapons/SRImpactEffect.h"

#include "Components/InstancedStaticMeshComponent.h"
#include "Components/PointLightComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/Pawn.h"
#include "MaterialShared.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"
#include "Misc/App.h"
#include "RHI.h"
#include "SRTunables.h"
#include "Weapons/SRProjectile.h"
#include "Weapons/SRTracer.h"

ASRBulletMarkPool::ASRBulletMarkPool()
{
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.TickInterval = 0.25f;
	bReplicates = false;

	MarkMesh = CreateDefaultSubobject<UInstancedStaticMeshComponent>(TEXT("BulletMarkMesh"));
	SetRootComponent(MarkMesh);
	MarkMesh->SetMobility(EComponentMobility::Movable);
	MarkMesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	MarkMesh->SetCollisionResponseToAllChannels(ECR_Ignore);
	MarkMesh->SetGenerateOverlapEvents(false);
	MarkMesh->SetCastShadow(false);
	MarkMesh->bReceivesDecals = false;
	MarkMesh->SetCanEverAffectNavigation(false);
	MarkMesh->ComponentTags.Add(FName(TEXT("BulletMark")));

	SlotTransforms.SetNum(MaxMarks);
	SlotTimes.Init(0.0, MaxMarks);
	SlotLive.Init(0, MaxMarks);
	SlotMarkSizes.Init(0.0f, MaxMarks);
}

void ASRBulletMarkPool::BeginPlay()
{
	Super::BeginPlay();
	SetActorEnableCollision(false);
	SetActorTickEnabled(false);
	if (!MarkMesh)
	{
		return;
	}

	ImpactMaterial = LoadObject<UMaterialInterface>(nullptr, TEXT("/Game/Materials/M_BulletImpact.M_BulletImpact"));
	ImpactPlaneMesh = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Plane.Plane"));
	if (ImpactMaterial && ImpactPlaneMesh)
	{
		ImpactMaterial->EnsureIsComplete();
		if (IsImpactMaterialReady())
		{
			ApplyImpactMaterial();
			return;
		}
		// The shader map is still compiling (for example on a cold shader cache). Keep the
		// safe fallback until it is complete so an uncompiled material never draws a checkerboard.
		bWaitingForImpactMaterial = true;
	}

	// Without a ready M_BulletImpact, use a small dark sphere so a raw plane or an
	// incomplete material is never drawn.
	UStaticMesh* SphereMesh = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Sphere.Sphere"));
	UMaterialInterface* BaseMaterial = LoadObject<UMaterialInterface>(nullptr, TEXT("/Engine/BasicShapes/BasicShapeMaterial.BasicShapeMaterial"));
	if (!SphereMesh || !BaseMaterial)
	{
		return;
	}
	MarkMesh->SetStaticMesh(SphereMesh);
	MarkMesh->SetMaterial(0, BaseMaterial);
	BaseMaterial->EnsureIsComplete();
	if (UMaterialInstanceDynamic* Fallback = UMaterialInstanceDynamic::Create(BaseMaterial, this))
	{
		Fallback->SetVectorParameterValue(TEXT("Color"), FLinearColor(0.02f, 0.018f, 0.015f));
		MarkMesh->SetMaterial(0, Fallback);
	}
	bUsingFallbackMark = true;
	bCanDrawMarks = true;
	if (bWaitingForImpactMaterial)
	{
		SetActorTickEnabled(true);
	}
}

bool ASRBulletMarkPool::IsImpactMaterialReady() const
{
	if (!ImpactMaterial)
	{
		return false;
	}
	if (!FApp::CanEverRender())
	{
		return true;
	}
	const UWorld* World = GetWorld();
	if (!World)
	{
		return false;
	}
	const EShaderPlatform ShaderPlatform = GetFeatureLevelShaderPlatform(World->GetFeatureLevel());
	const FMaterialResource* Resource = ImpactMaterial->GetMaterialResource(ShaderPlatform);
	return Resource && Resource->GetGameThreadShaderMap() != nullptr && Resource->IsGameThreadShaderMapComplete();
}

void ASRBulletMarkPool::ApplyImpactMaterial()
{
	if (!MarkMesh || !ImpactMaterial || !ImpactPlaneMesh)
	{
		return;
	}
	bWaitingForImpactMaterial = false;
	const bool bWasFallback = bUsingFallbackMark;
	MarkMesh->SetStaticMesh(ImpactPlaneMesh);
	MarkMesh->SetMaterial(0, ImpactMaterial);
	bUsingFallbackMark = false;
	bCanDrawMarks = true;

	// Move any marks placed on the safe fallback onto the flat plane at their full mark size.
	if (bWasFallback)
	{
		for (int32 Index = 0; Index < InstanceCount; ++Index)
		{
			if (!SlotLive[Index])
			{
				continue;
			}
			const float MarkSize = SlotMarkSizes.IsValidIndex(Index) ? SlotMarkSizes[Index] : 0.065f;
			FTransform PlaneTransform = SlotTransforms[Index];
			PlaneTransform.SetScale3D(FVector(MarkSize, MarkSize, 1.0f));
			SlotTransforms[Index] = PlaneTransform;
			MarkMesh->UpdateInstanceTransform(Index, PlaneTransform, true, true, true);
		}
	}

	if (LiveCount <= 0)
	{
		SetActorTickEnabled(false);
	}
}

void ASRBulletMarkPool::RefreshImpactMaterial()
{
	if (!bWaitingForImpactMaterial)
	{
		return;
	}
	if (IsImpactMaterialReady())
	{
		ApplyImpactMaterial();
	}
}

ASRBulletMarkPool* ASRBulletMarkPool::Find(const UWorld* World)
{
	if (!World)
	{
		return nullptr;
	}
	for (TActorIterator<ASRBulletMarkPool> It(const_cast<UWorld*>(World)); It; ++It)
	{
		if (IsValid(*It))
		{
			return *It;
		}
	}
	return nullptr;
}

ASRBulletMarkPool* ASRBulletMarkPool::FindOrCreate(UWorld* World)
{
	if (!World)
	{
		return nullptr;
	}
	if (ASRBulletMarkPool* Existing = Find(World))
	{
		return Existing;
	}
	FActorSpawnParameters SpawnParams;
	SpawnParams.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	ASRBulletMarkPool* Pool = World->SpawnActor<ASRBulletMarkPool>(
		ASRBulletMarkPool::StaticClass(), FTransform::Identity, SpawnParams);
	if (Pool)
	{
		Pool->Tags.Add(FName(TEXT("BulletMarkPool")));
	}
	return Pool;
}

void ASRBulletMarkPool::HideSlot(int32 Slot)
{
	if (!SlotLive.IsValidIndex(Slot) || !SlotLive[Slot])
	{
		return;
	}
	if (MarkMesh)
	{
		// Keep the instance count fixed; a hidden slot is a zero-scale transform and is reused later.
		FTransform Hidden = SlotTransforms[Slot];
		Hidden.SetScale3D(FVector(0.0001f));
		MarkMesh->UpdateInstanceTransform(Slot, Hidden, true, true, true);
	}
	SlotLive[Slot] = 0;
	--LiveCount;
}

void ASRBulletMarkPool::ExpireMarks()
{
	const UWorld* World = GetWorld();
	if (!World || LiveCount <= 0)
	{
		return;
	}
	const double Now = World->GetTimeSeconds();
	for (int32 Index = 0; Index < InstanceCount; ++Index)
	{
		if (SlotLive[Index] && Now - SlotTimes[Index] >= MarkLifeSeconds)
		{
			HideSlot(Index);
		}
	}
	if (LiveCount <= 0 && !bWaitingForImpactMaterial)
	{
		SetActorTickEnabled(false);
	}
}

void ASRBulletMarkPool::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	RefreshImpactMaterial();
	ExpireMarks();
	if (LiveCount <= 0 && !bWaitingForImpactMaterial)
	{
		SetActorTickEnabled(false);
	}
}

bool ASRBulletMarkPool::AddBulletMark(const FVector& ImpactLocation, const FVector& ImpactNormal)
{
	if (!MarkMesh || !bCanDrawMarks || MaxMarks <= 0)
	{
		return false;
	}
	const FVector Normal = ImpactNormal.GetSafeNormal();
	if (Normal.IsNearlyZero())
	{
		return false;
	}
	RefreshImpactMaterial();
	ExpireMarks();

	// The plane mesh faces +Z. A 6-7.5 cm plane holds a small bullet hole and tight soot smudge.
	// Turn it to the surface normal and spin it so repeated hits do not look identical.
	const float MarkSize = FMath::FRandRange(0.06f, 0.075f);
	const float Spin = FMath::FRandRange(0.0f, 2.0f * PI);
	const FQuat Orientation = FQuat::FindBetweenNormals(FVector::UpVector, Normal) * FQuat(FVector::UpVector, Spin);
	const FVector MarkScale = bUsingFallbackMark
		? FVector(0.02f, 0.02f, 0.005f)
		: FVector(MarkSize, MarkSize, 1.0f);
	const FTransform MarkTransform(Orientation, ImpactLocation + Normal * 0.3f, MarkScale);
	int32 Slot = INDEX_NONE;
	for (int32 Index = 0; Index < InstanceCount; ++Index)
	{
		if (!SlotLive[Index])
		{
			Slot = Index;
			break;
		}
	}
	if (Slot == INDEX_NONE && InstanceCount < MaxMarks)
	{
		const int32 NewInstance = MarkMesh->AddInstance(MarkTransform, true);
		if (NewInstance == INDEX_NONE || NewInstance >= MaxMarks)
		{
			return false;
		}
		Slot = NewInstance;
		InstanceCount = FMath::Max(InstanceCount, Slot + 1);
	}
	else if (Slot == INDEX_NONE)
	{
		// Pool is full: overwrite the oldest live mark.
		double OldestTime = TNumericLimits<double>::Max();
		for (int32 Index = 0; Index < InstanceCount; ++Index)
		{
			if (SlotLive[Index] && SlotTimes[Index] < OldestTime)
			{
				OldestTime = SlotTimes[Index];
				Slot = Index;
			}
		}
		if (Slot == INDEX_NONE)
		{
			return false;
		}
		MarkMesh->UpdateInstanceTransform(Slot, MarkTransform, true, true, true);
	}
	else
	{
		MarkMesh->UpdateInstanceTransform(Slot, MarkTransform, true, true, true);
	}

	SlotTransforms[Slot] = MarkTransform;
	SlotMarkSizes[Slot] = MarkSize;
	SlotTimes[Slot] = GetWorld() ? GetWorld()->GetTimeSeconds() : 0.0;
	if (!SlotLive[Slot])
	{
		SlotLive[Slot] = 1;
		++LiveCount;
	}
	SetActorTickEnabled(true);
	return true;
}

void ASRBulletMarkPool::GetLiveMarkLocations(TArray<FVector>& OutLocations) const
{
	OutLocations.Reset();
	for (int32 Index = 0; Index < InstanceCount; ++Index)
	{
		if (SlotLive[Index])
		{
			OutLocations.Add(SlotTransforms[Index].GetLocation());
		}
	}
}

bool ASRBulletMarkPool::GetNewestMarkLocation(FVector& OutLocation) const
{
	int32 Newest = INDEX_NONE;
	double NewestTime = -TNumericLimits<double>::Max();
	for (int32 Index = 0; Index < InstanceCount; ++Index)
	{
		if (SlotLive[Index] && SlotTimes[Index] > NewestTime)
		{
			NewestTime = SlotTimes[Index];
			Newest = Index;
		}
	}
	if (Newest == INDEX_NONE)
	{
		return false;
	}
	OutLocation = SlotTransforms[Newest].GetLocation();
	return true;
}

ASRImpactEffect::ASRImpactEffect()
{
	PrimaryActorTick.bCanEverTick = false;
	// Each machine spawns this local effect from the weapon's reliable impact multicast.
	// It is not a replicated actor, so its short life cannot block network actor replication.
	bReplicates = false;

	SparkMesh = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("SparkMesh"));
	SetRootComponent(SparkMesh);
	SparkMesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	SparkMesh->SetGenerateOverlapEvents(false);
	SparkMesh->SetCastShadow(false);

	static ConstructorHelpers::FObjectFinder<UStaticMesh> SphereMesh(TEXT("/Engine/BasicShapes/Sphere.Sphere"));
	if (SphereMesh.Succeeded())
	{
		SparkMesh->SetStaticMesh(SphereMesh.Object);
	}

	FlashLight = CreateDefaultSubobject<UPointLightComponent>(TEXT("FlashLight"));
	FlashLight->SetupAttachment(SparkMesh);
	FlashLight->SetMobility(EComponentMobility::Movable);
	FlashLight->SetCastShadows(false);
	FlashLight->SetLightColor(FLinearColor(1.0f, 0.55f, 0.2f));
	FlashLight->SetAttenuationRadius(250.0f);
}

void ASRImpactEffect::InitImpact(const FVector& Location, const FVector& Normal)
{
	// A spark must never block a bolt; keep the whole actor out of collision.
	SetActorEnableCollision(false);
	SetActorLocation(Location + Normal.GetSafeNormal() * 3.0f);
	SparkMesh->SetWorldScale3D(FVector(FMath::FRandRange(0.05f, 0.09f)));

	const USRTunables& Settings = USRTunables::Get();

	if (FlashLight)
	{
		FlashLight->SetIntensity(Settings.ImpactLightIntensity);
	}

	if (UMaterialInterface* BaseMaterial = LoadObject<UMaterialInterface>(nullptr, TEXT("/Engine/BasicShapes/BasicShapeMaterial.BasicShapeMaterial")))
	{
		if (UMaterialInstanceDynamic* Material = UMaterialInstanceDynamic::Create(BaseMaterial, this))
		{
			Material->SetVectorParameterValue(TEXT("Color"), FLinearColor(1.0f, 0.55f, 0.15f));
			SparkMesh->SetMaterial(0, Material);
		}
	}

	SetLifeSpan(FMath::Max(0.05f, Settings.ImpactLifeSeconds));
	SpawnBulletMark(GetWorld(), Location, Normal);
}

void ASRImpactEffect::SpawnBulletMark(UWorld* World, const FVector& ImpactLocation, const FVector& ImpactNormal)
{
	if (!World || World->GetNetMode() == NM_DedicatedServer)
	{
		return;
	}
	const FVector Normal = ImpactNormal.GetSafeNormal();
	if (Normal.IsNearlyZero())
	{
		return;
	}

	// Check the surface at the impact point so a hit on a character is not marked as a wall hit.
	// Ignore bolts and short-lived effects: they can still overlap the impact point when the mark spawns.
	FCollisionQueryParams Params(SCENE_QUERY_STAT(SRImpactMarkTrace), false);
	for (TActorIterator<ASRProjectile> It(World); It; ++It)
	{
		Params.AddIgnoredActor(*It);
	}
	for (TActorIterator<ASRImpactEffect> It(World); It; ++It)
	{
		Params.AddIgnoredActor(*It);
	}
	FHitResult SurfaceHit;
	if (!World->LineTraceSingleByChannel(SurfaceHit, ImpactLocation + Normal * 6.0f, ImpactLocation - Normal * 2.0f, ECC_Visibility, Params))
	{
		return;
	}
	AActor* SurfaceActor = SurfaceHit.GetActor();
	if (!SurfaceActor || SurfaceActor->IsA<APawn>())
	{
		return;
	}

	if (ASRBulletMarkPool* Pool = ASRBulletMarkPool::FindOrCreate(World))
	{
		Pool->AddBulletMark(SurfaceHit.ImpactPoint, Normal);
	}
}

ASRImpactEffect* ASRImpactEffect::SpawnProjectileImpactVisuals(UWorld* World, AActor* EffectOwner,
	const FVector& TracerStart, const FVector& ImpactLocation, const FVector& ImpactNormal)
{
	if (!World || World->GetNetMode() == NM_DedicatedServer)
	{
		return nullptr;
	}
	FActorSpawnParameters SpawnParams;
	SpawnParams.Owner = EffectOwner;
	SpawnParams.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	if (ASRTracer* Tracer = World->SpawnActor<ASRTracer>(ASRTracer::StaticClass(), FTransform::Identity, SpawnParams))
	{
		Tracer->InitTracer(TracerStart, ImpactLocation);
	}
	ASRImpactEffect* Effect = World->SpawnActor<ASRImpactEffect>(ASRImpactEffect::StaticClass(), FTransform::Identity, SpawnParams);
	if (Effect)
	{
		Effect->InitImpact(ImpactLocation, ImpactNormal);
	}
	return Effect;
}
