#include "Weapons/SRProjectile.h"

#include "Components/SphereComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/ActorChannel.h"
#include "Engine/NetConnection.h"
#include "Engine/NetDriver.h"
#include "Engine/StaticMesh.h"
#include "EngineUtils.h"
#include "GameFramework/ProjectileMovementComponent.h"
#include "Kismet/GameplayStatics.h"
#include "Player/SRMarineCharacter.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"
#include "Misc/CommandLine.h"
#include "AetherwakeEmpires.h"
#include "UObject/ConstructorHelpers.h"
#include "Weapons/SRImpactEffect.h"
#include "Weapons/SRWeaponBase.h"

ASRProjectile::ASRProjectile()
{
	PrimaryActorTick.bCanEverTick = false;
	bReplicates = true;
	SetReplicateMovement(true);

	Collision = CreateDefaultSubobject<USphereComponent>(TEXT("Collision"));
	SetRootComponent(Collision);
	Collision->InitSphereRadius(10.0f);
	Collision->SetCollisionEnabled(ECollisionEnabled::QueryAndPhysics);
	Collision->SetCollisionObjectType(ECC_WorldDynamic);
	Collision->SetCollisionResponseToAllChannels(ECR_Block);
	Collision->SetGenerateOverlapEvents(false);
	Collision->SetNotifyRigidBodyCollision(true);
	Collision->OnComponentHit.AddDynamic(this, &ASRProjectile::OnHit);

	ProjectileMesh = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("ProjectileMesh"));
	ProjectileMesh->SetupAttachment(Collision);
	ProjectileMesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	ProjectileMesh->SetGenerateOverlapEvents(false);
	ProjectileMesh->SetCastShadow(false);

	static ConstructorHelpers::FObjectFinder<UStaticMesh> SphereMesh(TEXT("/Engine/BasicShapes/Sphere.Sphere"));
	if (SphereMesh.Succeeded())
	{
		ProjectileMesh->SetStaticMesh(SphereMesh.Object);
	}

	static ConstructorHelpers::FObjectFinder<UMaterialInterface> BasicMaterial(TEXT("/Engine/BasicShapes/BasicShapeMaterial.BasicShapeMaterial"));
	if (BasicMaterial.Succeeded())
	{
		ProjectileMesh->SetMaterial(0, BasicMaterial.Object);
	}

	// A 100 cm sphere becomes a 16 cm bolt.
	ProjectileMesh->SetRelativeScale3D(FVector(0.16f));

	Movement = CreateDefaultSubobject<UProjectileMovementComponent>(TEXT("Movement"));
	Movement->UpdatedComponent = Collision;
	Movement->ProjectileGravityScale = 0.0f;
	Movement->bRotationFollowsVelocity = true;
	Movement->bShouldBounce = false;
	// Sweep every move so a fast bolt cannot skip through a thin wall or cover panel.
	Movement->bSweepCollision = true;
}

void ASRProjectile::BeginPlay()
{
	Super::BeginPlay();

	if (ProjectileMesh)
	{
		ProjectileMesh->SetRelativeScale3D(FVector(GetBoltScale()));
	}
	if (UMaterialInterface* Base = ProjectileMesh ? ProjectileMesh->GetMaterial(0) : nullptr)
	{
		if (UMaterialInstanceDynamic* Material = UMaterialInstanceDynamic::Create(Base, this))
		{
			Material->SetVectorParameterValue(TEXT("Color"), GetBoltColor());
			ProjectileMesh->SetMaterial(0, Material);
		}
	}
}

FLinearColor ASRProjectile::GetBoltColor() const
{
	return FLinearColor(1.0f, 0.55f, 0.1f);
}

float ASRProjectile::GetBoltScale() const
{
	// A 100 cm sphere becomes a 16 cm bolt.
	return 0.16f;
}

void ASRProjectile::InitProjectile(const FVector& Direction, float InSpeed, float InDamage, float InRange,
	ASRWeaponBase* InWeapon, AController* InInstigatorController, APawn* InShooter)
{
	Damage = InDamage;
	LaunchSpeed = InSpeed;
	Weapon = InWeapon;
	InstigatorController = InInstigatorController;

	if (Collision)
	{
		if (InShooter)
		{
			Collision->IgnoreActorWhenMoving(InShooter, true);
		}
		if (InWeapon)
		{
			Collision->IgnoreActorWhenMoving(InWeapon, true);
		}
		// Impact sparks and flashes never block a bolt, including ones already in the level.
		if (UWorld* World = GetWorld())
		{
			// Never let one bolt block or hit another bolt.
			for (TActorIterator<ASRProjectile> It(World); It; ++It)
			{
				Collision->IgnoreActorWhenMoving(*It, true);
			}
			for (TActorIterator<ASRImpactEffect> It(World); It; ++It)
			{
				Collision->IgnoreActorWhenMoving(*It, true);
			}
		}
	}

	if (Movement)
	{
		Movement->InitialSpeed = InSpeed;
		Movement->MaxSpeed = InSpeed;
		Movement->Velocity = Direction * InSpeed;
	}

	SetLifeSpan(FMath::Max(0.1f, InRange / FMath::Max(InSpeed, 1.0f)));
}

float ASRProjectile::GetBoltSpeed() const
{
	if (LaunchSpeed > 0.0f)
	{
		return LaunchSpeed;
	}
	if (!Movement)
	{
		return 0.0f;
	}
	const float VelocitySpeed = static_cast<float>(Movement->Velocity.Size());
	return VelocitySpeed > 0.0f ? VelocitySpeed : Movement->InitialSpeed;
}

void ASRProjectile::OnHit(UPrimitiveComponent* HitComponent, AActor* OtherActor, UPrimitiveComponent* OtherComp,
	FVector NormalImpulse, const FHitResult& Hit)
{
	if (!HasAuthority() || bHitHandled)
	{
		return;
	}
	// An impact effect must never take a hit, even if one is spawned while the bolt flies.
	if (OtherActor && OtherActor->IsA<ASRImpactEffect>())
	{
		if (Collision)
		{
			Collision->IgnoreActorWhenMoving(OtherActor, true);
		}
		if (Movement && Collision)
		{
			const float Speed = FMath::Max(Movement->InitialSpeed, 1.0f);
			Movement->SetUpdatedComponent(Collision);
			Movement->Velocity = GetActorForwardVector() * Speed;
			Movement->Activate(true);
		}
		return;
	}
	bHitHandled = true;

	const FVector Direction = Movement ? Movement->Velocity.GetSafeNormal() : GetActorForwardVector();
	if (Movement)
	{
		Movement->StopMovementImmediately();
	}

	// A shot can land after its owner switched weapons and destroyed the firing weapon.
	// Damage still applies, and the Marine channel can show the impact without that weapon.
	ASRWeaponBase* LiveWeapon = Weapon.Get();
	if (!IsValid(LiveWeapon))
	{
		LiveWeapon = nullptr;
	}
	if (OtherActor && OtherActor != GetOwner() && Damage > 0.0f)
	{
		UGameplayStatics::ApplyPointDamage(
			OtherActor,
			Damage,
			Direction,
			Hit,
			InstigatorController.Get(),
			LiveWeapon,
			UDamageType::StaticClass());
	}

	{
		static const bool bLogImpactNet = FParse::Param(FCommandLine::Get(), TEXT("SRNetProjectileTest"))
			|| FParse::Param(FCommandLine::Get(), TEXT("SRNetProjectileObserver"));
		ASRMarineCharacter* ImpactMarine = Cast<ASRMarineCharacter>(GetOwner());
		if (!ImpactMarine && LiveWeapon)
		{
			ImpactMarine = Cast<ASRMarineCharacter>(LiveWeapon->GetOwner());
		}
		if (!ImpactMarine)
		{
			ImpactMarine = Cast<ASRMarineCharacter>(GetInstigator());
		}
		if (bLogImpactNet)
		{
			UE_LOG(LogAetherwakeEmpires, Warning,
				TEXT("[SRImpactNet] server hit calls multicast: projectile=%s weapon=%s weaponOwner=%s marine=%s netMode=%d auth=%d hitActor=%s countBefore=%d spawnBefore=%d t=%.3f"),
				*GetName(), LiveWeapon ? *LiveWeapon->GetName() : (Weapon ? TEXT("destroyed") : TEXT("none")),
				LiveWeapon && LiveWeapon->GetOwner() ? *LiveWeapon->GetOwner()->GetName() : TEXT("none"),
				ImpactMarine ? *ImpactMarine->GetName() : TEXT("none"),
				static_cast<int32>(GetWorld()->GetNetMode()), HasAuthority() ? 1 : 0, *GetNameSafe(OtherActor),
				LiveWeapon ? LiveWeapon->GetProjectileImpactCount() : -1, LiveWeapon ? LiveWeapon->GetProjectileImpactSpawnCount() : -1, GetWorld()->GetTimeSeconds());
		}
		// Normal impacts travel through the firing Marine's actor channel. The Marine actor
		// persists across weapon switches, while the weapon actor can close or be replaced.
		// Keep the weapon multicast as a fallback for non-Marine projectile owners.
		auto SendProjectileImpact = [this, ImpactMarine, LiveWeapon, &Hit]()
		{
			if (ImpactMarine)
			{
				const FVector TracerStart = LiveWeapon ? LiveWeapon->GetMuzzleLocation() : ImpactMarine->GetPawnViewLocation();
				ImpactMarine->MulticastProjectileImpact(LiveWeapon, TracerStart, Hit.ImpactPoint, Hit.ImpactNormal);
			}
			else if (LiveWeapon)
			{
				LiveWeapon->MulticastProjectileImpact(Hit.ImpactPoint, Hit.ImpactNormal);
			}
			else if (UWorld* World = GetWorld())
			{
				ASRImpactEffect::SpawnProjectileImpactVisuals(World, this, GetActorLocation(), Hit.ImpactPoint, Hit.ImpactNormal);
			}
		};
		static const bool bMarineChannelImpactTest = FParse::Param(FCommandLine::Get(), TEXT("SRMarineChannelImpactTest"));
		if (bMarineChannelImpactTest && HasAuthority())
		{
			if (ASRMarineCharacter* OwnerMarine = ImpactMarine; LiveWeapon && OwnerMarine && !OwnerMarine->IsLocallyControlled())
			{
				int32 ClosedChannels = 0;
				AActor* SavedOwner = OwnerMarine->GetOwner();
				APawn* SavedInstigator = OwnerMarine->GetInstigator();
				const bool bSavedOnlyRelevantToOwner = OwnerMarine->bOnlyRelevantToOwner;
				OwnerMarine->SetNetDormancy(DORM_DormantAll);
				if (UNetDriver* NetDriver = GetWorld()->GetNetDriver())
				{
					for (UNetConnection* Connection : NetDriver->ClientConnections)
					{
						if (Connection)
						{
							if (UActorChannel* MarineChannel = Connection->FindActorChannelRef(OwnerMarine))
							{
								MarineChannel->Close(EChannelCloseReason::Dormancy);
								++ClosedChannels;
							}
						}
					}
				}
				OwnerMarine->SetOwner(nullptr);
				OwnerMarine->SetInstigator(nullptr);
				OwnerMarine->bOnlyRelevantToOwner = true;
				OwnerMarine->SetImpactTestNetIrrelevant(true);
				if (bLogImpactNet)
				{
					UE_LOG(LogAetherwakeEmpires, Warning,
						TEXT("[SRImpactNet] marine channel impact test: marine=%s weapon=%s closed=%d alwaysRelevant=%d onlyRelevantToOwner=%d owner=%s instigator=%s t=%.3f"),
						*OwnerMarine->GetName(), *LiveWeapon->GetName(), ClosedChannels, OwnerMarine->bAlwaysRelevant ? 1 : 0,
						OwnerMarine->bOnlyRelevantToOwner ? 1 : 0,
						OwnerMarine->GetOwner() ? *OwnerMarine->GetOwner()->GetName() : TEXT("none"),
						OwnerMarine->GetInstigator() ? *OwnerMarine->GetInstigator()->GetName() : TEXT("none"), GetWorld()->GetTimeSeconds());
				}
				SendProjectileImpact();
				OwnerMarine->SetImpactTestNetIrrelevant(false);
				OwnerMarine->SetOwner(SavedOwner);
				OwnerMarine->SetInstigator(SavedInstigator);
				OwnerMarine->bOnlyRelevantToOwner = bSavedOnlyRelevantToOwner;
				OwnerMarine->SetNetDormancy(DORM_Awake);
				OwnerMarine->ForceNetUpdate();
				if (bLogImpactNet)
				{
					UE_LOG(LogAetherwakeEmpires, Warning, 						TEXT("[SRImpactNet] marine channel impact test restored: marine=%s weapon=%s t=%.3f"),
						*OwnerMarine->GetName(), *LiveWeapon->GetName(), GetWorld()->GetTimeSeconds());
				}
			}
			else
			{
				SendProjectileImpact();
			}
		}
		else if (LiveWeapon && FParse::Param(FCommandLine::Get(), TEXT("SRWeaponChannelImpactTest")) && HasAuthority())
		{
			if (ASRMarineCharacter* OwnerMarine = ImpactMarine; OwnerMarine && !OwnerMarine->IsLocallyControlled())
			{
				int32 ClosedChannels = 0;
				APawn* SavedInstigator = LiveWeapon->GetInstigator();
				LiveWeapon->SetNetDormancy(DORM_DormantAll);
				if (UNetDriver* NetDriver = GetWorld()->GetNetDriver())
				{
					for (UNetConnection* Connection : NetDriver->ClientConnections)
					{
						if (Connection)
						{
							if (UActorChannel* WeaponChannel = Connection->FindActorChannelRef(LiveWeapon))
							{
								WeaponChannel->Close(EChannelCloseReason::Dormancy);
								++ClosedChannels;
							}
						}
					}
				}
				LiveWeapon->SetOwner(nullptr);
				LiveWeapon->SetInstigator(nullptr);
				LiveWeapon->bOnlyRelevantToOwner = true;
				if (bLogImpactNet)
				{
					UE_LOG(LogAetherwakeEmpires, Warning,
						TEXT("[SRImpactNet] weapon channel impact test: weapon=%s closed=%d alwaysRelevant=%d onlyRelevantToOwner=%d owner=%s instigator=%s t=%.3f"),
						*LiveWeapon->GetName(), ClosedChannels, LiveWeapon->bAlwaysRelevant ? 1 : 0, LiveWeapon->bOnlyRelevantToOwner ? 1 : 0,
						LiveWeapon->GetOwner() ? *LiveWeapon->GetOwner()->GetName() : TEXT("none"),
						LiveWeapon->GetInstigator() ? *LiveWeapon->GetInstigator()->GetName() : TEXT("none"), GetWorld()->GetTimeSeconds());
				}
				SendProjectileImpact();
				LiveWeapon->SetOwner(OwnerMarine);
				LiveWeapon->SetInstigator(SavedInstigator);
				LiveWeapon->bOnlyRelevantToOwner = false;
				LiveWeapon->SetNetDormancy(DORM_Awake);
				LiveWeapon->ForceNetUpdate();
				if (bLogImpactNet)
				{
					UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[SRImpactNet] weapon channel impact test restored: weapon=%s t=%.3f"),
						*LiveWeapon->GetName(), GetWorld()->GetTimeSeconds());
				}
			}
			else
			{
				SendProjectileImpact();
			}
		}
		else
		{
			SendProjectileImpact();
		}
		if (bLogImpactNet)
		{
			UE_LOG(LogAetherwakeEmpires, Warning,
				TEXT("[SRImpactNet] server hit multicast returned: projectile=%s weapon=%s countAfter=%d spawnAfter=%d t=%.3f"),
				*GetName(), LiveWeapon ? *LiveWeapon->GetName() : (Weapon ? TEXT("destroyed") : TEXT("none")),
				LiveWeapon ? LiveWeapon->GetProjectileImpactCount() : -1, LiveWeapon ? LiveWeapon->GetProjectileImpactSpawnCount() : -1, GetWorld()->GetTimeSeconds());
		}
	}

	OnProjectileHit.Broadcast(this, OtherActor, Hit.ImpactPoint);
	// Network test sessions can hold the spent bolt actor briefly so its replicated spawn
	// reaches the client even when host-to-client packets are lost. The actor is inert and
	// hidden on the server, and normal play leaves this flag off.
	static float TestBoltHoldSeconds = 0.0f;
	static bool bTestBoltHoldParsed = false;
	if (!bTestBoltHoldParsed)
	{
		bTestBoltHoldParsed = true;
		FParse::Value(FCommandLine::Get(), TEXT("SRBoltActorHold="), TestBoltHoldSeconds);
	}
	if (TestBoltHoldSeconds > 0.0f)
	{
		if (Collision)
		{
			Collision->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		}
		if (ProjectileMesh)
		{
			ProjectileMesh->SetVisibility(false);
		}
		SetActorTickEnabled(false);
		SetLifeSpan(TestBoltHoldSeconds);
		return;
	}
	Destroy();
}
