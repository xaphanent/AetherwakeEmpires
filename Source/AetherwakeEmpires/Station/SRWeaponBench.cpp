#include "Station/SRWeaponBench.h"

#include "Components/PointLightComponent.h"
#include "Components/SceneComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"
#include "UObject/ConstructorHelpers.h"

ASRWeaponBench::ASRWeaponBench()
{
	PrimaryActorTick.bCanEverTick = false;
	bReplicates = true;

	SceneRoot = CreateDefaultSubobject<USceneComponent>(TEXT("SceneRoot"));
	RootComponent = SceneRoot;

	UStaticMesh* Cube = nullptr;
	static ConstructorHelpers::FObjectFinder<UStaticMesh> CubeFinder(TEXT("/Engine/BasicShapes/Cube.Cube"));
	if (CubeFinder.Succeeded())
	{
		Cube = CubeFinder.Object;
	}

	auto MakePart = [this, Cube](const TCHAR* Name, const FVector& Location, const FVector& Scale)
	{
		UStaticMeshComponent* Part = CreateDefaultSubobject<UStaticMeshComponent>(Name);
		Part->SetupAttachment(SceneRoot);
		if (Cube)
		{
			Part->SetStaticMesh(Cube);
		}
		Part->SetRelativeLocation(Location);
		Part->SetRelativeScale3D(Scale);
		Part->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		Part->SetGenerateOverlapEvents(false);
		Part->SetCanEverAffectNavigation(false);
		return Part;
	};

	// A heavy worktable with a backboard, a small terminal screen and a part rack on top.
	BaseMesh = MakePart(TEXT("BaseMesh"), FVector(0.0f, 0.0f, 42.0f), FVector(1.25f, 0.62f, 0.84f));
	WorktopMesh = MakePart(TEXT("WorktopMesh"), FVector(0.0f, 0.0f, 90.0f), FVector(1.90f, 0.86f, 0.10f));
	BackboardMesh = MakePart(TEXT("BackboardMesh"), FVector(0.0f, 0.36f, 128.0f), FVector(1.65f, 0.09f, 0.66f));
	ScreenMesh = MakePart(TEXT("ScreenMesh"), FVector(-0.48f, 0.30f, 130.0f), FVector(0.46f, 0.05f, 0.30f));
	RackMesh = MakePart(TEXT("RackMesh"), FVector(0.36f, 0.28f, 118.0f), FVector(0.62f, 0.08f, 0.34f));

	BenchLight = CreateDefaultSubobject<UPointLightComponent>(TEXT("BenchLight"));
	BenchLight->SetupAttachment(SceneRoot);
	BenchLight->SetRelativeLocation(FVector(-0.35f, -0.45f, 150.0f));
	BenchLight->SetIntensity(2200.0f);
	BenchLight->SetAttenuationRadius(650.0f);
	BenchLight->SetLightColor(FLinearColor(1.0f, 0.72f, 0.28f));
	BenchLight->SetCastShadows(false);
}

void ASRWeaponBench::BeginPlay()
{
	Super::BeginPlay();
	ApplyBenchColors();
}

void ASRWeaponBench::ApplyBenchColors()
{
	UMaterialInterface* BaseMaterial = LoadObject<UMaterialInterface>(nullptr,
		TEXT("/Engine/BasicShapes/BasicShapeMaterial.BasicShapeMaterial"));
	if (!BaseMaterial)
	{
		return;
	}
	auto Tint = [this, BaseMaterial](UStaticMeshComponent* Mesh, const FLinearColor& Color)
	{
		if (!Mesh)
		{
			return;
		}
		UMaterialInstanceDynamic* Material = UMaterialInstanceDynamic::Create(BaseMaterial, this);
		if (!Material)
		{
			return;
		}
		Material->SetVectorParameterValue(TEXT("Color"), Color);
		Mesh->SetMaterial(0, Material);
		ColorMaterials.Add(Material);
	};
	Tint(BaseMesh, FLinearColor(0.12f, 0.14f, 0.17f));       // dark steel base
	Tint(WorktopMesh, FLinearColor(0.42f, 0.34f, 0.20f));    // worn amber worktop
	Tint(BackboardMesh, FLinearColor(0.16f, 0.20f, 0.24f));  // steel backboard
	Tint(ScreenMesh, FLinearColor(0.10f, 0.85f, 0.95f));     // cyan bench screen
	Tint(RackMesh, FLinearColor(0.85f, 0.55f, 0.12f));       // amber part rack
}
