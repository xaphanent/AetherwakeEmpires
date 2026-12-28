#include "Weapons/SRTracer.h"

#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"
#include "SRTunables.h"
#include "UObject/ConstructorHelpers.h"

ASRTracer::ASRTracer()
{
	PrimaryActorTick.bCanEverTick = false;
	bReplicates = false;

	TracerMesh = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("TracerMesh"));
	SetRootComponent(TracerMesh);
	TracerMesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	TracerMesh->SetGenerateOverlapEvents(false);
	TracerMesh->SetCastShadow(false);

	static ConstructorHelpers::FObjectFinder<UStaticMesh> CylinderMesh(TEXT("/Engine/BasicShapes/Cylinder.Cylinder"));
	if (CylinderMesh.Succeeded())
	{
		TracerMesh->SetStaticMesh(CylinderMesh.Object);
	}
}

void ASRTracer::InitTracer(const FVector& Start, const FVector& End)
{
	const FVector Delta = End - Start;
	const float Length = Delta.Size();
	if (Length < 1.0f)
	{
		Destroy();
		return;
	}

	TracerStart = Start;
	TracerEnd = End;
	SetActorLocation((Start + End) * 0.5f);
	SetActorRotation(FRotationMatrix::MakeFromZ(Delta).Rotator());

	// The engine cylinder is 100 cm tall and 100 cm wide.
	TracerMesh->SetWorldScale3D(FVector(0.02f, 0.02f, Length / 100.0f));

	if (UMaterialInterface* BaseMaterial = LoadObject<UMaterialInterface>(nullptr, TEXT("/Engine/BasicShapes/BasicShapeMaterial.BasicShapeMaterial")))
	{
		if (UMaterialInstanceDynamic* Material = UMaterialInstanceDynamic::Create(BaseMaterial, this))
		{
			Material->SetVectorParameterValue(TEXT("Color"), FLinearColor(1.0f, 0.8f, 0.35f));
			TracerMesh->SetMaterial(0, Material);
		}
	}

	SetLifeSpan(FMath::Max(0.02f, USRTunables::Get().TracerLifeSeconds));
}
