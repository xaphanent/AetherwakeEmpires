#include "Station/SRStationObjective.h"

#include "AetherwakeEmpires.h"
#include "Components/PointLightComponent.h"
#include "Components/SceneComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "Game/SRGameMode.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"
#include "Net/UnrealNetwork.h"
#include "Player/SRMarineCharacter.h"
#include "UObject/ConstructorHelpers.h"

namespace SRStation
{
	FStationObjectiveDefinition GetStationObjectiveForRole(ERoomRole Role)
	{
		switch (Role)
		{
		case ERoomRole::Bridge:
			return { TEXT("Bridge_CommandUplink"), TEXT("Restore the command uplink"), TEXT("RESTORE COMMAND UPLINK") };
		case ERoomRole::Engineering:
			return { TEXT("Engineering_Power"), TEXT("Restore station power"), TEXT("RESTORE STATION POWER") };
		case ERoomRole::Medical:
			return { TEXT("Medical_Supplies"), TEXT("Recover medical supplies"), TEXT("RECOVER MEDICAL SUPPLIES") };
		case ERoomRole::Hangar:
			return { TEXT("Hangar_Airlock"), TEXT("Unlock the hangar airlock"), TEXT("UNLOCK HANGAR AIRLOCK") };
		case ERoomRole::Barracks:
			return { TEXT("Barracks_Lockers"), TEXT("Search the barracks lockers"), TEXT("SEARCH BARRACKS LOCKERS") };
		case ERoomRole::Cargo:
			return { TEXT("Cargo_Manifest"), TEXT("Recover the cargo manifest"), TEXT("RECOVER CARGO MANIFEST") };
		case ERoomRole::Armory:
			return { TEXT("Armory_Cache"), TEXT("Secure the armory cache"), TEXT("SECURE ARMORY CACHE") };
		case ERoomRole::Galley:
			return { TEXT("Galley_Stores"), TEXT("Search the galley stores"), TEXT("SEARCH GALLEY STORES") };
		case ERoomRole::Reactor:
			return { TEXT("Reactor_Stabilize"), TEXT("Stabilize the reactor"), TEXT("STABILIZE THE REACTOR") };
		}
		return { TEXT("Room_Objective"), TEXT("Complete the room objective"), TEXT("COMPLETE ROOM OBJECTIVE") };
	}
}

ASRStationObjective::ASRStationObjective()
{
	PrimaryActorTick.bCanEverTick = false;
	bReplicates = true;
	bAlwaysRelevant = true;

	SceneRoot = CreateDefaultSubobject<USceneComponent>(TEXT("SceneRoot"));
	RootComponent = SceneRoot;

	UStaticMesh* Cube = nullptr;
	static ConstructorHelpers::FObjectFinder<UStaticMesh> CubeFinder(TEXT("/Engine/BasicShapes/Cube.Cube"));
	if (CubeFinder.Succeeded())
	{
		Cube = CubeFinder.Object;
	}
	UStaticMesh* Sphere = nullptr;
	static ConstructorHelpers::FObjectFinder<UStaticMesh> SphereFinder(TEXT("/Engine/BasicShapes/Sphere.Sphere"));
	if (SphereFinder.Succeeded())
	{
		Sphere = SphereFinder.Object;
	}

	auto MakePart = [this](const TCHAR* Name, UStaticMesh* Mesh, const FVector& Location, const FVector& Scale)
	{
		UStaticMeshComponent* Part = CreateDefaultSubobject<UStaticMeshComponent>(Name);
		Part->SetupAttachment(SceneRoot);
		if (Mesh)
		{
			Part->SetStaticMesh(Mesh);
		}
		Part->SetRelativeLocation(Location);
		Part->SetRelativeScale3D(Scale);
		Part->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		Part->SetGenerateOverlapEvents(false);
		Part->SetCanEverAffectNavigation(false);
		return Part;
	};

	// A small floor console with a glowing beacon so the objective is easy to find in a room.
	BaseMesh = MakePart(TEXT("BaseMesh"), Cube, FVector(0.0f, 0.0f, 9.0f), FVector(0.62f, 0.62f, 0.18f));
	ColumnMesh = MakePart(TEXT("ColumnMesh"), Cube, FVector(0.0f, 0.0f, 43.0f), FVector(0.18f, 0.18f, 0.52f));
	BeaconMesh = MakePart(TEXT("BeaconMesh"), Sphere, FVector(0.0f, 0.0f, 92.0f), FVector(0.30f, 0.30f, 0.30f));

	BeaconLight = CreateDefaultSubobject<UPointLightComponent>(TEXT("BeaconLight"));
	BeaconLight->SetupAttachment(SceneRoot);
	BeaconLight->SetRelativeLocation(FVector(0.0f, 0.0f, 120.0f));
	BeaconLight->SetIntensity(4200.0f);
	BeaconLight->SetAttenuationRadius(750.0f);
	BeaconLight->SetLightColor(FLinearColor(1.0f, 0.55f, 0.16f));
	BeaconLight->SetCastShadows(false);
}

void ASRStationObjective::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);

	DOREPLIFETIME(ASRStationObjective, ObjectiveId);
	DOREPLIFETIME(ASRStationObjective, ObjectiveTitle);
	DOREPLIFETIME(ASRStationObjective, PromptText);
	DOREPLIFETIME(ASRStationObjective, RoomName);
	DOREPLIFETIME(ASRStationObjective, RoomRoleValue);
	DOREPLIFETIME(ASRStationObjective, RoomIndex);
	DOREPLIFETIME(ASRStationObjective, bCompleted);
}

void ASRStationObjective::BeginPlay()
{
	Super::BeginPlay();

	if (BeaconMesh)
	{
		if (UMaterialInterface* BaseMaterial = LoadObject<UMaterialInterface>(nullptr,
			TEXT("/Engine/BasicShapes/BasicShapeMaterial.BasicShapeMaterial")))
		{
			BeaconMaterial = UMaterialInstanceDynamic::Create(BaseMaterial, this);
			if (BeaconMaterial)
			{
				BeaconMesh->SetMaterial(0, BeaconMaterial);
			}
		}
	}
	ApplyObjectiveVisual();
}

void ASRStationObjective::InitObjective(SRStation::ERoomRole InRole, int32 InRoomIndex)
{
	const FStationObjectiveDefinition Definition = SRStation::GetStationObjectiveForRole(InRole);
	ObjectiveId = Definition.Id;
	ObjectiveTitle = Definition.Title;
	PromptText = Definition.Prompt;
	RoomName = SRStation::RoleName(InRole);
	RoomRoleValue = static_cast<uint8>(InRole);
	RoomIndex = InRoomIndex;
	bCompleted = false;
	ApplyObjectiveVisual();
	ForceNetUpdate();
}

bool ASRStationObjective::CanInteract(const ASRMarineCharacter* Marine) const
{
	if (bCompleted || !Marine || !Marine->IsAlive())
	{
		return false;
	}
	return FVector::DistSquared(Marine->GetActorLocation(), GetActorLocation())
		<= FMath::Square(InteractRadiusCm + 40.0f);
}

bool ASRStationObjective::Complete(ASRMarineCharacter* Marine)
{
	if (!HasAuthority() || bCompleted || !Marine || !Marine->IsAlive())
	{
		return false;
	}
	if (!CanInteract(Marine))
	{
		return false;
	}

	bCompleted = true;
	ApplyObjectiveVisual();
	Marine->SetStationNotice(FString::Printf(TEXT("OBJECTIVE COMPLETE: %s"), *ObjectiveTitle.ToUpper()), 4.5f);

	if (UWorld* World = GetWorld())
	{
		if (ASRGameMode* GameMode = Cast<ASRGameMode>(World->GetAuthGameMode()))
		{
			GameMode->NotifyStationObjectiveCompleted();
		}
	}
	ForceNetUpdate();
	UE_LOG(LogAetherwakeEmpires, Log, TEXT("[StationObjective] %s completed by %s in %s"),
		*ObjectiveId.ToString(), *Marine->GetName(), *RoomName);
	return true;
}

void ASRStationObjective::OnRep_Completed()
{
	ApplyObjectiveVisual();
}

void ASRStationObjective::ApplyObjectiveVisual()
{
	const FLinearColor Colour = bCompleted
		? FLinearColor(0.22f, 0.95f, 0.42f)
		: FLinearColor(1.0f, 0.55f, 0.16f);
	if (BeaconMaterial)
	{
		BeaconMaterial->SetVectorParameterValue(TEXT("Color"), Colour);
	}
	if (BeaconLight)
	{
		BeaconLight->SetLightColor(Colour);
		BeaconLight->SetIntensity(bCompleted ? 1100.0f : 4200.0f);
	}
	if (BeaconMesh)
	{
		BeaconMesh->SetRelativeScale3D(bCompleted ? FVector(0.22f, 0.22f, 0.22f) : FVector(0.30f, 0.30f, 0.30f));
	}
}
