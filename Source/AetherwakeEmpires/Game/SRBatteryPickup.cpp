#include "Game/SRBatteryPickup.h"

#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Player/SRMarineCharacter.h"
#include "AetherwakeEmpires.h"
#include "UObject/ConstructorHelpers.h"

ASRBatteryPickup::ASRBatteryPickup()
{
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.TickInterval = 0.1f;
	bReplicates = true;

	PickupMesh = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("PickupMesh"));
	RootComponent = PickupMesh;
	PickupMesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	PickupMesh->SetGenerateOverlapEvents(false);
	PickupMesh->SetCanEverAffectNavigation(false);
	PickupMesh->SetRelativeScale3D(FVector(0.18f, 0.18f, 0.30f));

	static ConstructorHelpers::FObjectFinder<UStaticMesh> CylinderMesh(TEXT("/Engine/BasicShapes/Cylinder.Cylinder"));
	if (CylinderMesh.Succeeded())
	{
		PickupMesh->SetStaticMesh(CylinderMesh.Object);
	}
}

void ASRBatteryPickup::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);

	if (!HasAuthority())
	{
		return;
	}

	UWorld* World = GetWorld();
	if (!World)
	{
		return;
	}

	for (TActorIterator<ASRMarineCharacter> It(World); It; ++It)
	{
		ASRMarineCharacter* Marine = *It;
		if (!Marine || !Marine->IsAlive())
		{
			continue;
		}
		if (FVector::DistSquared(Marine->GetActorLocation(), GetActorLocation()) > FMath::Square(PickupRadiusCm))
		{
			continue;
		}
		if (Marine->GrantSpareBattery())
		{
			UE_LOG(LogAetherwakeEmpires, Log, TEXT("[Flashlight] %s picked up a spare battery at %s (spares %d)."),
				*Marine->GetName(), *GetActorLocation().ToCompactString(), Marine->GetSpareBatteryCount());
			Destroy();
			return;
		}
	}
}
