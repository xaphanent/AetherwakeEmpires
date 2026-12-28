#include "Station/SRLootCrate.h"

#include "Components/PointLightComponent.h"
#include "Components/SceneComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"
#include "Net/UnrealNetwork.h"
#include "Player/SRMarineCharacter.h"
#include "UObject/ConstructorHelpers.h"
#include "Weapons/SRWeaponCatalog.h"
#include "Weapons/SRWeaponInventoryComponent.h"

ASRLootCrate::ASRLootCrate()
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

	// A waist-high crate on the floor with a bright loot strip and a lid that opens on search.
	BodyMesh = MakePart(TEXT("BodyMesh"), FVector(0.0f, 0.0f, 34.0f), FVector(0.94f, 0.68f, 0.56f));
	LidMesh = MakePart(TEXT("LidMesh"), FVector(0.0f, 0.0f, 67.0f), FVector(1.00f, 0.74f, 0.10f));
	StripMesh = MakePart(TEXT("StripMesh"), FVector(0.0f, 0.0f, 61.0f), FVector(0.60f, 0.71f, 0.05f));

	CrateLight = CreateDefaultSubobject<UPointLightComponent>(TEXT("CrateLight"));
	CrateLight->SetupAttachment(SceneRoot);
	CrateLight->SetRelativeLocation(FVector(0.0f, 0.0f, 115.0f));
	CrateLight->SetIntensity(1500.0f);
	CrateLight->SetAttenuationRadius(480.0f);
	CrateLight->SetLightColor(FLinearColor(1.0f, 0.70f, 0.22f));
	CrateLight->SetCastShadows(false);
}

void ASRLootCrate::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);
	DOREPLIFETIME(ASRLootCrate, bOpened);
	DOREPLIFETIME(ASRLootCrate, ContainedWeaponId);
	DOREPLIFETIME(ASRLootCrate, ContainedPartIds);
	DOREPLIFETIME(ASRLootCrate, CrateLabel);
}

void ASRLootCrate::BeginPlay()
{
	Super::BeginPlay();
	ApplyColors();
	ApplyOpenedVisual();
}

void ASRLootCrate::InitCrate(int32 InSeed, int32 InIndex, const FString& InLabel)
{
	CrateSeed = InSeed;
	CrateIndex = InIndex;
	CrateLabel = InLabel;

	const TArray<FSRWeaponDefinition>& Weapons = SRWeaponCatalog::GetWeapons();
	if (Weapons.Num() > 0)
	{
		const int32 WeaponIndex = FMath::Abs(InSeed * 7 + InIndex * 5 + InIndex * InIndex) % Weapons.Num();
		ContainedWeaponId = Weapons[WeaponIndex].WeaponId;
	}

	// Pick two different parts so every crate can feed two different mod slots.
	const TArray<FSRPartDefinition>& Parts = SRWeaponCatalog::GetParts();
	if (Parts.Num() > 0)
	{
		FRandomStream Stream(InSeed * 7919 + InIndex * 131 + 17);
		const int32 First = Stream.RandRange(0, Parts.Num() - 1);
		int32 Second = First;
		if (Parts.Num() > 1)
		{
			Second = (First + Stream.RandRange(1, Parts.Num() - 1)) % Parts.Num();
		}
		ContainedPartIds.Add(Parts[First].PartId);
		if (Second != First)
		{
			ContainedPartIds.Add(Parts[Second].PartId);
		}
	}
}

bool ASRLootCrate::CanSearch(const ASRMarineCharacter* Marine) const
{
	if (bOpened || !Marine || !Marine->IsAlive())
	{
		return false;
	}
	return FVector::DistSquared(Marine->GetActorLocation(), GetActorLocation())
		<= FMath::Square(InteractRadiusCm + 40.0f);
}

bool ASRLootCrate::Search(ASRMarineCharacter* Marine)
{
	if (!HasAuthority() || bOpened || !Marine || !Marine->IsAlive())
	{
		return false;
	}
	USRWeaponInventoryComponent* Inventory = Marine->GetWeaponInventory();
	if (!Inventory)
	{
		return false;
	}
	if (Inventory->GetPartCount() + ContainedPartIds.Num() > Inventory->GetMaxParts())
	{
		Marine->SetStationNotice(TEXT("PARTS INVENTORY FULL - CRATE NOT SEARCHED"), 4.0f);
		return false;
	}

	TArray<FString> PartNames;
	for (const FName& PartId : ContainedPartIds)
	{
		FSRPartInstance Part;
		Part.PartId = PartId;
		if (Inventory->AddPart(Part))
		{
			if (const FSRPartDefinition* Def = SRWeaponCatalog::FindPart(PartId))
			{
				PartNames.Add(Def->DisplayName);
			}
		}
	}

	const FSRWeaponDefinition* WeaponDef = SRWeaponCatalog::FindWeapon(ContainedWeaponId);
	FString Message;
	if (WeaponDef)
	{
		// A new weapon unlocks in the armory list. A duplicate weapon is stripped
		// for Salvage Alloy instead.
		const bool bNewWeapon = !Inventory->OwnsWeapon(ContainedWeaponId);
		Inventory->AddOwnedWeapon(ContainedWeaponId);
		if (bNewWeapon)
		{
			Message = FString::Printf(TEXT("FOUND WEAPON: %s  |  PARTS: %s"),
				*WeaponDef->DisplayName, *FString::Join(PartNames, TEXT(", ")));
		}
		else
		{
			const int32 Salvage = 15;
			Inventory->AddAlloy(Salvage);
			Message = FString::Printf(TEXT("FOUND WEAPON: %s (OWNED, +%d ALLOY)  |  PARTS: %s"),
				*WeaponDef->DisplayName, Salvage, *FString::Join(PartNames, TEXT(", ")));
		}
	}
	else
	{
		Message = FString::Printf(TEXT("FOUND PARTS: %s"), *FString::Join(PartNames, TEXT(", ")));
	}

	bOpened = true;
	ApplyOpenedVisual();
	Marine->SetStationNotice(Message, 5.0f);
	return true;
}

void ASRLootCrate::ApplyColors()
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
	Tint(BodyMesh, FLinearColor(0.20f, 0.25f, 0.16f));   // dark olive crate
	Tint(LidMesh, FLinearColor(0.30f, 0.34f, 0.20f));    // lighter lid
	Tint(StripMesh, FLinearColor(1.0f, 0.74f, 0.18f));   // bright amber loot strip
}

void ASRLootCrate::ApplyOpenedVisual()
{
	if (bOpened)
	{
		if (LidMesh)
		{
			LidMesh->SetRelativeLocation(FVector(0.0f, 42.0f, 72.0f));
			LidMesh->SetRelativeRotation(FRotator(0.0f, 0.0f, 58.0f));
		}
		if (StripMesh)
		{
			StripMesh->SetVisibility(false);
		}
		if (CrateLight)
		{
			CrateLight->SetIntensity(0.0f);
		}
	}
}

void ASRLootCrate::OnRep_Opened()
{
	ApplyOpenedVisual();
}
