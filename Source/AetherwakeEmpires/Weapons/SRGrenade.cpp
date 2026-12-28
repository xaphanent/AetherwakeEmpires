#include "Weapons/SRGrenade.h"

#include "AI/SREnemyCharacter.h"
#include "Components/SphereComponent.h"
#include "Components/StaticMeshComponent.h"
#include "DrawDebugHelpers.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/ProjectileMovementComponent.h"
#include "Kismet/GameplayStatics.h"
#include "Net/UnrealNetwork.h"
#include "Player/SRMarineCharacter.h"
#include "SRTunables.h"
#include "AetherwakeEmpires.h"
#include "TimerManager.h"
#include "UObject/ConstructorHelpers.h"
#include "Weapons/SRSmokeVolume.h"

ASRGrenade::ASRGrenade()
{
	PrimaryActorTick.bCanEverTick = false;
	bReplicates = true;

	CollisionComponent = CreateDefaultSubobject<USphereComponent>(TEXT("Collision"));
	CollisionComponent->InitSphereRadius(10.0f);
	CollisionComponent->SetCollisionProfileName(TEXT("BlockAllDynamic"));
	CollisionComponent->SetCollisionResponseToChannel(ECC_Pawn, ECR_Ignore);
	CollisionComponent->SetCollisionResponseToChannel(ECC_Camera, ECR_Ignore);
	CollisionComponent->SetGenerateOverlapEvents(false);
	SetRootComponent(CollisionComponent);

	GrenadeMesh = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("GrenadeMesh"));
	GrenadeMesh->SetupAttachment(CollisionComponent);
	GrenadeMesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	GrenadeMesh->SetRelativeScale3D(FVector(0.16f));

	static ConstructorHelpers::FObjectFinder<UStaticMesh> SphereMesh(TEXT("/Engine/BasicShapes/Sphere.Sphere"));
	if (SphereMesh.Succeeded())
	{
		GrenadeMesh->SetStaticMesh(SphereMesh.Object);
	}

	Projectile = CreateDefaultSubobject<UProjectileMovementComponent>(TEXT("Projectile"));
	Projectile->InitialSpeed = 0.0f;
	Projectile->MaxSpeed = 4000.0f;
	Projectile->ProjectileGravityScale = 1.6f;
	Projectile->bShouldBounce = true;
	Projectile->Bounciness = 0.3f;
	Projectile->Friction = 0.6f;
	Projectile->bRotationFollowsVelocity = false;
}

void ASRGrenade::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);
	DOREPLIFETIME(ASRGrenade, Type);
}

void ASRGrenade::InitGrenade(ESRGrenadeType InType, float FuseSeconds, AController* InInstigatorController)
{
	Type = InType;
	GrenadeInstigatorController = InInstigatorController;

	if (UWorld* World = GetWorld())
	{
		World->GetTimerManager().SetTimer(FuseTimer, this, &ASRGrenade::Explode, FMath::Max(0.2f, FuseSeconds), false);
	}
}

void ASRGrenade::LaunchGrenade(const FVector& Velocity)
{
	if (Projectile)
	{
		Projectile->Velocity = Velocity;
		Projectile->Activate(true);
	}
}

void ASRGrenade::Explode()
{
	if (!HasAuthority())
	{
		return;
	}

	const USRTunables& Settings = USRTunables::Get();

	switch (Type)
	{
	case ESRGrenadeType::Frag:
		ExplodeFrag();
		break;
	case ESRGrenadeType::Flashbang:
		ExplodeFlash();
		break;
	case ESRGrenadeType::Smoke:
		ExplodeSmoke();
		break;
	default:
		break;
	}

	if (UWorld* World = GetWorld())
	{
		ASREnemyCharacter::ReportNoise(World, GetActorLocation(), Settings.GrenadeNoiseRadius, this);
	}

#if !UE_BUILD_SHIPPING
	if (UWorld* World = GetWorld())
	{
		DrawDebugSphere(World, GetActorLocation(), Settings.GrenadeRadius * 0.5f, 16, FColor::Red, false, 0.6f, 0, 1.0f);
	}
#endif

	Destroy();
}

void ASRGrenade::ExplodeFrag()
{
	const USRTunables& Settings = USRTunables::Get();
	AController* InstigatorController = GrenadeInstigatorController.Get();

	UGameplayStatics::ApplyRadialDamage(
		this,
		Settings.GrenadeDamage,
		GetActorLocation(),
		Settings.GrenadeRadius,
		UDamageType::StaticClass(),
		TArray<AActor*>(),
		this,
		InstigatorController,
		true);

	UE_LOG(LogAetherwakeEmpires, Log, TEXT("Frag grenade exploded at %s"), *GetActorLocation().ToCompactString());
}

void ASRGrenade::ExplodeFlash()
{
	UWorld* World = GetWorld();
	if (!World)
	{
		return;
	}

	const USRTunables& Settings = USRTunables::Get();
	const float Radius = Settings.GrenadeRadius * 1.5f;

	for (TActorIterator<ASRMarineCharacter> It(World); It; ++It)
	{
		ASRMarineCharacter* Marine = *It;
		if (!Marine)
		{
			continue;
		}

		const float Distance = FVector::Dist(Marine->GetActorLocation(), GetActorLocation());
		if (Distance > Radius)
		{
			continue;
		}

		// Closer targets get blinded longer.
		const float Falloff = 1.0f - FMath::Clamp(Distance / Radius, 0.0f, 1.0f);
		Marine->ApplyFlashbang(1.5f + 2.0f * Falloff);
	}
}

void ASRGrenade::ExplodeSmoke()
{
	UWorld* World = GetWorld();
	if (!World)
	{
		return;
	}

	const USRTunables& Settings = USRTunables::Get();
	FActorSpawnParameters SpawnParams;
	SpawnParams.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;

	ASRSmokeVolume* Smoke = World->SpawnActor<ASRSmokeVolume>(ASRSmokeVolume::StaticClass(), GetActorLocation(), FRotator::ZeroRotator, SpawnParams);
	if (Smoke)
	{
		Smoke->InitVolume(Settings.SmokeVisionRadius, 14.0f);
	}
}
