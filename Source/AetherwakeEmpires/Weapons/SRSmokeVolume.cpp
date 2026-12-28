#include "Weapons/SRSmokeVolume.h"

#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "Net/UnrealNetwork.h"
#include "TimerManager.h"
#include "UObject/ConstructorHelpers.h"

ASRSmokeVolume::ASRSmokeVolume()
{
	PrimaryActorTick.bCanEverTick = false;
	bReplicates = true;

	VolumeMesh = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("SmokeMesh"));
	SetRootComponent(VolumeMesh);
	VolumeMesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	VolumeMesh->SetGenerateOverlapEvents(false);
	VolumeMesh->SetCastShadow(false);

	static ConstructorHelpers::FObjectFinder<UStaticMesh> SphereMesh(TEXT("/Engine/BasicShapes/Sphere.Sphere"));
	if (SphereMesh.Succeeded())
	{
		VolumeMesh->SetStaticMesh(SphereMesh.Object);
	}
}

void ASRSmokeVolume::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);
	DOREPLIFETIME(ASRSmokeVolume, Radius);
}

void ASRSmokeVolume::ApplyRadius()
{
	// Engine sphere is 100 cm across, so scale = radius / 50.
	const float Scale = Radius / 50.0f;
	VolumeMesh->SetRelativeScale3D(FVector(Scale, Scale, Scale * 0.75f));
}

void ASRSmokeVolume::OnRep_Radius()
{
	ApplyRadius();
}

void ASRSmokeVolume::InitVolume(float InRadius, float LifeSeconds)
{
	Radius = FMath::Max(50.0f, InRadius);
	ApplyRadius();

	if (UWorld* World = GetWorld())
	{
		World->GetTimerManager().SetTimer(LifeTimer, this, &ASRSmokeVolume::Expire, FMath::Max(1.0f, LifeSeconds), false);
	}
}

void ASRSmokeVolume::Expire()
{
	Destroy();
}
