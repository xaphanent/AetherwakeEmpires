#include "Station/SRStationGenerator.h"

#include "Components/StaticMeshComponent.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/BoxComponent.h"
#include "Components/PointLightComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/PointLight.h"
#include "Components/PointLightComponent.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "Materials/MaterialInterface.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "NavMesh/NavMeshBoundsVolume.h"
#include "NavMesh/RecastNavMesh.h"
#include "NavigationSystem.h"
#include "Station/SRStationLayout.h"
#include "Game/SRBatteryPickup.h"
#include "Station/SRLootCrate.h"
#include "Station/SRWeaponBench.h"
#include "AetherwakeEmpires.h"
#include "Net/UnrealNetwork.h"
#include "UObject/ConstructorHelpers.h"

ASRStationGenerator::ASRStationGenerator()
{
	PrimaryActorTick.bCanEverTick = true;
	bReplicates = true;
	bAlwaysRelevant = true;

	Root = CreateDefaultSubobject<USceneComponent>(TEXT("Root"));
	RootComponent = Root;

	static ConstructorHelpers::FObjectFinder<UStaticMesh> Cube(TEXT("/Engine/BasicShapes/Cube.Cube"));
	if (Cube.Succeeded())
	{
		CubeMesh = Cube.Object;
	}
	static ConstructorHelpers::FObjectFinder<UStaticMesh> StraightCorridor(
		TEXT("/Game/Environment/StationKit/SM_Env_Station_CorridorStraight.SM_Env_Station_CorridorStraight"));
	if (StraightCorridor.Succeeded())
	{
		VisualCorridorMesh = StraightCorridor.Object;
	}
	static ConstructorHelpers::FObjectFinder<UStaticMesh> CornerCorridor(
		TEXT("/Game/Environment/StationKit/SM_Env_Station_CorridorCorner.SM_Env_Station_CorridorCorner"));
	if (CornerCorridor.Succeeded())
	{
		VisualCornerMesh = CornerCorridor.Object;
	}
	static ConstructorHelpers::FObjectFinder<UStaticMesh> TeeCorridor(
		TEXT("/Game/Environment/StationKit/SM_Env_Station_JunctionT.SM_Env_Station_JunctionT"));
	if (TeeCorridor.Succeeded())
	{
		VisualTeeMesh = TeeCorridor.Object;
	}
	static ConstructorHelpers::FObjectFinder<UStaticMesh> CrossCorridor(
		TEXT("/Game/Environment/StationKit/SM_Env_Station_JunctionCross.SM_Env_Station_JunctionCross"));
	if (CrossCorridor.Succeeded())
	{
		VisualCrossMesh = CrossCorridor.Object;
	}
	static ConstructorHelpers::FObjectFinder<UStaticMesh> AirlockCorridor(
		TEXT("/Game/Environment/StationKit/SM_Env_Station_Airlock.SM_Env_Station_Airlock"));
	if (AirlockCorridor.Succeeded())
	{
		VisualAirlockMesh = AirlockCorridor.Object;
	}
	static ConstructorHelpers::FObjectFinder<UStaticMesh> AirlockDoor(
		TEXT("/Game/Environment/StationKit/SM_Env_Station_AirlockDoor.SM_Env_Station_AirlockDoor"));
	if (AirlockDoor.Succeeded())
	{
		VisualAirlockDoorMesh = AirlockDoor.Object;
	}
	static ConstructorHelpers::FObjectFinder<UStaticMesh> CargoBay(
		TEXT("/Game/Environment/StationKit/SM_Env_Station_CargoBay.SM_Env_Station_CargoBay"));
	if (CargoBay.Succeeded())
	{
		VisualCargoBayMesh = CargoBay.Object;
	}
	static ConstructorHelpers::FObjectFinder<UStaticMesh> FloorPanel(
		TEXT("/Game/Environment/StationKit/SM_Env_Station_FloorPanel.SM_Env_Station_FloorPanel"));
	if (FloorPanel.Succeeded())
	{
		VisualFloorPanelMesh = FloorPanel.Object;
	}
	static ConstructorHelpers::FObjectFinder<UStaticMesh> CeilingPanel(
		TEXT("/Game/Environment/StationKit/SM_Env_Station_CeilingPanel.SM_Env_Station_CeilingPanel"));
	if (CeilingPanel.Succeeded())
	{
		VisualCeilingPanelMesh = CeilingPanel.Object;
	}
	static ConstructorHelpers::FObjectFinder<UStaticMesh> WallPanel(
		TEXT("/Game/Environment/StationKit/SM_Env_Station_WallBulkhead.SM_Env_Station_WallBulkhead"));
	if (WallPanel.Succeeded())
	{
		VisualWallPanelMesh = WallPanel.Object;
	}
	static ConstructorHelpers::FObjectFinder<UStaticMesh> DoorFrame(
		TEXT("/Game/Environment/StationKit/SM_Env_Station_WallDoorFrame.SM_Env_Station_WallDoorFrame"));
	if (DoorFrame.Succeeded())
	{
		VisualDoorFrameMesh = DoorFrame.Object;
	}
	static ConstructorHelpers::FObjectFinder<UStaticMesh> Sphere(TEXT("/Engine/BasicShapes/Sphere.Sphere"));
	if (Sphere.Succeeded())
	{
		SphereMesh = Sphere.Object;
	}
	static ConstructorHelpers::FObjectFinder<UMaterialInterface> TintBase(
		TEXT("/Engine/BasicShapes/BasicShapeMaterial.BasicShapeMaterial"));
	if (TintBase.Succeeded())
	{
		TintBaseMaterial = TintBase.Object;
	}
}

void ASRStationGenerator::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);
	DOREPLIFETIME(ASRStationGenerator, GeometrySnapshot);
}

void ASRStationGenerator::BeginPlay()
{
	Super::BeginPlay();

	if (bBuildOnBeginPlay && HasAuthority())
	{
		BuildLayout(SRStation::GenerateLayout(Seed));
		UE_LOG(LogAetherwakeEmpires, Log, TEXT("[Station] built seed %d (%s): %d rooms, %d corridors, %d parts, %d lights, %d battery pickups, %d weapon benches, %d loot crates"),
			BuiltSeed, bCorporate ? TEXT("corporate") : TEXT("derelict"), RoomCount, CorridorCount,
			BuiltParts.Num(), Lights.Num(), GetBatteryPickupCount(), GetWeaponBenchCount(), GetLootCrateCount());
	}
	else if (!HasAuthority() && GeometrySnapshot.Parts.Num() > 0 && Parts.Num() == 0)
	{
		RebuildPartsFromGeometrySnapshot();
	}
}

void ASRStationGenerator::OnRep_GeometrySnapshot()
{
	if (!HasAuthority())
	{
		RebuildPartsFromGeometrySnapshot();
	}
}

void ASRStationGenerator::RebuildPartsFromGeometrySnapshot()
{
	for (UStaticMeshComponent* Part : Parts)
	{
		if (Part)
		{
			Part->DestroyComponent();
		}
	}
	Parts.Reset();
	BuiltParts.Reset();
	BuiltSeed = GeometrySnapshot.Seed;
	RoomCount = GeometrySnapshot.Rooms;
	CorridorCount = GeometrySnapshot.Corridors;
	if (!CubeMesh)
	{
		return;
	}
	Parts.Reserve(GeometrySnapshot.Parts.Num());
	BuiltParts.Reserve(GeometrySnapshot.Parts.Num());
	for (int32 Index = 0; Index < GeometrySnapshot.Parts.Num(); ++Index)
	{
		const FSRStationPartSnapshot& SnapshotPart = GeometrySnapshot.Parts[Index];
		if (SnapshotPart.Extent.GetMin() <= 0.0f)
		{
			continue;
		}
		const FName PartName(*FString::Printf(TEXT("StationPart_%d"), Index));
		UStaticMeshComponent* Part = NewObject<UStaticMeshComponent>(this, PartName);
		if (!Part)
		{
			continue;
		}
		Part->SetNetAddressable();
		Part->SetupAttachment(Root);
		Part->SetStaticMesh(CubeMesh);
		if (GeometrySnapshot.bCorporate)
		{
			const int32 SurfaceIndex = SnapshotPart.bCover ? 3
				: (SnapshotPart.bWall ? 2 : (SnapshotPart.Center.Z < 0.0f ? 0 : 1));
			if (UMaterialInstanceDynamic* SurfaceTint = GetSurfaceTint(SurfaceIndex))
			{
				Part->SetMaterial(0, SurfaceTint);
			}
			Part->ComponentTags.Add(TEXT("CorporateSurface"));
			static const FName SurfaceTags[] = {
				FName(TEXT("CorporateFloor")), FName(TEXT("CorporateCeiling")),
				FName(TEXT("CorporateWall")), FName(TEXT("CorporateCover"))
			};
			Part->ComponentTags.Add(SurfaceTags[SurfaceIndex]);
		}
		Part->RegisterComponent();
		Part->SetWorldLocation(GetActorTransform().TransformPosition(SnapshotPart.Center));
		Part->SetWorldScale3D(SnapshotPart.Extent * 2.0f / 100.0f);
		Part->SetCollisionProfileName(TEXT("BlockAll"));
		Parts.Add(Part);

		SRStation::FPart& Record = BuiltParts.AddDefaulted_GetRef();
		Record.Box = FBox(SnapshotPart.Center - SnapshotPart.Extent, SnapshotPart.Center + SnapshotPart.Extent);
		Record.bWall = SnapshotPart.bWall;
		Record.bCover = SnapshotPart.bCover;
	}
	UE_LOG(LogAetherwakeEmpires, Warning,
		TEXT("[Station] client rebuilt %d collision parts from replicated geometry (seed %d, %d rooms, %d corridors)."),
		Parts.Num(), BuiltSeed, RoomCount, CorridorCount);
}

void ASRStationGenerator::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	UpdateAirlockDoors(DeltaSeconds);
	if (bCorporate || FlickerLights.Num() == 0 || !GetWorld())
	{
		return;
	}
	const float Time = GetWorld()->GetTimeSeconds();
	for (FFlickerLight& Flicker : FlickerLights)
	{
		if (!Flicker.Light || !Flicker.Light->IsRegistered())
		{
			continue;
		}
		// Mostly steady with a slow, soft dip and a faint high-frequency shimmer.
		const float Slow = 0.5f + 0.5f * FMath::Sin(Time * Flicker.Speed + Flicker.Phase);
		const float Dip = FMath::Pow(Slow, 4.0f) * Flicker.DipAmount;
		const float Shimmer = (0.5f + 0.5f * FMath::Sin(Time * Flicker.Speed * 9.0f + Flicker.ShimmerPhase))
			* 0.015f * Slow;
		const float Scale = FMath::Clamp(1.0f - Dip - Shimmer, 0.86f, 1.0f);
		Flicker.Light->SetIntensity(Flicker.BaseIntensity * Scale);
	}
}

void ASRStationGenerator::ClearParts()
{
	for (UStaticMeshComponent* Part : Parts)
	{
		if (Part)
		{
			Part->DestroyComponent();
		}
	}
	Parts.Reset();
	for (UStaticMeshComponent* VisualPart : VisualCorridorMeshes)
	{
		if (VisualPart)
		{
			VisualPart->DestroyComponent();
		}
	}
	VisualCorridorMeshes.Reset();
	for (UStaticMeshComponent* ReviewPart : KitReviewMeshes)
	{
		if (ReviewPart)
		{
			ReviewPart->DestroyComponent();
		}
	}
	KitReviewMeshes.Reset();
	for (APointLight* ReviewLight : KitReviewLights)
	{
		if (ReviewLight)
		{
			ReviewLight->Destroy();
		}
	}
	KitReviewLights.Reset();
	for (UStaticMeshComponent* DoorPart : AirlockDoors)
	{
		if (DoorPart)
		{
			DoorPart->DestroyComponent();
		}
	}
	AirlockDoors.Reset();
	AirlockDoorClosedLocations.Reset();
	AirlockDoorAlphas.Reset();
	bAirlockDoorsForcedOpen = false;
	for (UStaticMeshComponent* DoorPart : KitReviewDoorMeshes)
	{
		if (DoorPart)
		{
			DoorPart->DestroyComponent();
		}
	}
	KitReviewDoorMeshes.Reset();
	for (UStaticMeshComponent* VisualPart : VisualCargoBayMeshes)
	{
		if (VisualPart)
		{
			VisualPart->DestroyComponent();
		}
	}
	VisualCargoBayMeshes.Reset();
	for (UStaticMeshComponent* VisualPart : VisualRoomMeshes)
	{
		if (VisualPart)
		{
			VisualPart->DestroyComponent();
		}
	}
	VisualRoomMeshes.Reset();
	for (UStaticMeshComponent* DamagePart : DamageMeshes)
	{
		if (DamagePart)
		{
			DamagePart->DestroyComponent();
		}
	}
	DamageMeshes.Reset();
	SurfaceTintMaterials.Reset();
	DamageTintMaterials.Reset();
	for (UPointLightComponent* Light : Lights)
	{
		if (Light)
		{
			Light->DestroyComponent();
		}
	}
	Lights.Reset();
	FlickerLights.Reset();
	for (ASRBatteryPickup* Pickup : BatteryPickups)
	{
		if (Pickup)
		{
			Pickup->Destroy();
		}
	}
	BatteryPickups.Reset();
	for (ASRWeaponBench* Bench : WeaponBenches)
	{
		if (Bench)
		{
			Bench->Destroy();
		}
	}
	WeaponBenches.Reset();
	for (ASRLootCrate* Crate : LootCrates)
	{
		if (Crate)
		{
			Crate->Destroy();
		}
	}
	LootCrates.Reset();
	BuiltParts.Reset();
	if (NavBoundsVolume)
	{
		NavBoundsVolume->Destroy();
		NavBoundsVolume = nullptr;
		NavBoundsBox = nullptr;
	}
}

ANavMeshBoundsVolume* ASRStationGenerator::AddNavMeshBounds(const SRStation::FLayout& Layout)
{
	UWorld* World = GetWorld();
	if (!World)
	{
		return nullptr;
	}

	int32 MinX = MAX_int32;
	int32 MinY = MAX_int32;
	int32 MaxX = MIN_int32;
	int32 MaxY = MIN_int32;
	auto Grow = [&MinX, &MinY, &MaxX, &MaxY](const SRStation::FGridRect& Rect)
	{
		MinX = FMath::Min(MinX, Rect.Min.X);
		MinY = FMath::Min(MinY, Rect.Min.Y);
		MaxX = FMath::Max(MaxX, Rect.Max.X);
		MaxY = FMath::Max(MaxY, Rect.Max.Y);
	};
	for (const SRStation::FRoom& Room : Layout.Rooms)
	{
		Grow(Room.Cells);
	}
	for (const SRStation::FCorridor& Corridor : Layout.Corridors)
	{
		Grow(Corridor.Cells);
	}
	if (MinX > MaxX || MinY > MaxY)
	{
		return nullptr;
	}

	const FVector LocalMin(SRStation::CellToWorld(MinX), SRStation::CellToWorld(MinY), -50.0f);
	const FVector LocalMax(SRStation::CellToWorld(MaxX + 1), SRStation::CellToWorld(MaxY + 1), SRStation::RoomHeightCm + 50.0f);
	const FTransform Xf = GetActorTransform();
	FVector Min(TNumericLimits<float>::Max());
	FVector Max(-TNumericLimits<float>::Max());
	for (int32 Corner = 0; Corner < 8; ++Corner)
	{
		const FVector Point((Corner & 1) ? LocalMax.X : LocalMin.X,
			(Corner & 2) ? LocalMax.Y : LocalMin.Y, (Corner & 4) ? LocalMax.Z : LocalMin.Z);
		const FVector CornerWorld = Xf.TransformPosition(Point);
		Min = FVector::Min(Min, CornerWorld);
		Max = FVector::Max(Max, CornerWorld);
	}
	const FVector Center = (Min + Max) * 0.5f;
	const FVector Extent = (Max - Min) * 0.5f;

	if (NavBoundsVolume)
	{
		NavBoundsVolume->Destroy();
		NavBoundsVolume = nullptr;
		NavBoundsBox = nullptr;
	}

	const FTransform VolumeTransform(Center);
	ANavMeshBoundsVolume* Volume = World->SpawnActorDeferred<ANavMeshBoundsVolume>(
		ANavMeshBoundsVolume::StaticClass(), VolumeTransform, nullptr, nullptr,
		ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
	if (!Volume)
	{
		return nullptr;
	}

	// The volume's brush has no brush model at runtime, so an attached box gives it the
	// station bounds that the navigation system reads from the actor's components. Add and
	// register the box before the deferred spawn finishes, so the volume registers its real
	// bounds once instead of empty bounds first.
	UBoxComponent* Box = NewObject<UBoxComponent>(Volume, TEXT("NavBoundsBox"));
	if (!Box)
	{
		Volume->Destroy();
		return nullptr;
	}
	Box->SetMobility(EComponentMobility::Static);
	if (Volume->GetRootComponent())
	{
		Box->SetupAttachment(Volume->GetRootComponent());
	}
	Box->SetBoxExtent(Extent, false);
	Box->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	Box->RegisterComponent();
	Volume->FinishSpawning(VolumeTransform);
	NavBoundsVolume = Volume;
	NavBoundsBox = Box;

	if (UNavigationSystemV1* NavSys = UNavigationSystemV1::GetCurrent(World))
	{
		NavSys->OnNavigationBoundsUpdated(Volume);
		// The update is queued until the navigation system ticks. Apply it now, so the next
		// Build has the real bounds and does not construct a navmesh of size 0 first.
		NavSys->Tick(0.0f);
	}
	return Volume;
}

bool ASRStationGenerator::BuildNavMesh()
{
	UWorld* World = GetWorld();
	if (!World)
	{
		return false;
	}
	UNavigationSystemV1* NavSys = UNavigationSystemV1::GetCurrent(World);
	if (!NavSys)
	{
		return false;
	}
	NavSys->Build();

	const ANavigationData* NavData = NavSys->GetDefaultNavDataInstance(FNavigationSystem::DontCreate);
	const ARecastNavMesh* Recast = Cast<ARecastNavMesh>(NavData);
	const bool bHasNavMesh = Recast != nullptr && Recast->GetNavMeshTilesCount() > 0
		&& Recast->GetNavMeshBounds().GetSize().GetMax() > 0.0f;
	if (!bHasNavMesh)
	{
		UE_LOG(LogAetherwakeEmpires, Error, TEXT("[Station] navmesh build produced no navmesh for seed %d."), BuiltSeed);
	}
	return bHasNavMesh;
}

void ASRStationGenerator::AddBox(const FVector& Center, const FVector& Extent, bool bWall, bool bCover)
{
	if (!CubeMesh || Extent.GetMin() <= 0.0f)
	{
		return;
	}

	const FName PartName(*FString::Printf(TEXT("StationPart_%d"), Parts.Num()));
	UStaticMeshComponent* Part = NewObject<UStaticMeshComponent>(this, PartName);
	Part->SetNetAddressable();
	Part->SetupAttachment(Root);
	Part->SetStaticMesh(CubeMesh);
	if (bCorporate)
	{
		const int32 SurfaceIndex = bCover ? 3 : (bWall ? 2 : (Center.Z < 0.0f ? 0 : 1));
		if (UMaterialInstanceDynamic* SurfaceTint = GetSurfaceTint(SurfaceIndex))
		{
			Part->SetMaterial(0, SurfaceTint);
		}
		Part->ComponentTags.Add(TEXT("CorporateSurface"));
		static const FName SurfaceTags[] = {
			FName(TEXT("CorporateFloor")), FName(TEXT("CorporateCeiling")),
			FName(TEXT("CorporateWall")), FName(TEXT("CorporateCover"))
		};
		Part->ComponentTags.Add(SurfaceTags[SurfaceIndex]);
	}
	Part->RegisterComponent();
	Part->SetWorldLocation(GetActorTransform().TransformPosition(Center));
	Part->SetWorldScale3D(Extent * 2.0f / 100.0f);
	Part->SetCollisionProfileName(TEXT("BlockAll"));
	Parts.Add(Part);

	SRStation::FPart& Record = BuiltParts.AddDefaulted_GetRef();
	Record.Box = FBox(Center - Extent, Center + Extent);
	Record.bWall = bWall;
	Record.bCover = bCover;
}

void ASRStationGenerator::AddVisualCorridorPass(const SRStation::FLayout& Layout)
{
	if (!bVisualCorridorPass)
	{
		return;
	}
	if (!VisualCorridorMesh)
	{
		UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[Station] corridor visual meshes are missing; visual pass skipped."));
		return;
	}

	// Opening bits use world grid directions. The rebuilt kit meshes are imported with
	// these opening directions at yaw 0:
	//   straight: -Y / +Y         (turned 90 degrees for an X corridor)
	//   corner:   -X / +Y
	//   T:        -X / +Y / -Y
	//   cross:    all four sides
	constexpr int32 OpenPlusY = 1;
	constexpr int32 OpenPlusX = 2;
	constexpr int32 OpenMinusY = 4;
	constexpr int32 OpenMinusX = 8;
	TSet<FIntPoint> CorridorCellSet;
	TSet<FIntPoint> DoorCellSet;
	TSet<FIntPoint> AirlockCellSet;
	for (const SRStation::FCorridor& Corridor : Layout.Corridors)
	{
		TArray<FIntPoint> Cells;
		SRStation::CorridorCells(Corridor, Cells);
		for (const FIntPoint& Cell : Cells)
		{
			CorridorCellSet.Add(Cell);
		}
		for (const FIntPoint& Cell : Corridor.AirlockCells)
		{
			AirlockCellSet.Add(Cell);
		}
	}
	for (const SRStation::FRoom& Room : Layout.Rooms)
	{
		for (const SRStation::FGridRect& Door : Room.Doors)
		{
			for (int32 Y = Door.Min.Y; Y <= Door.Max.Y; ++Y)
			{
				for (int32 X = Door.Min.X; X <= Door.Max.X; ++X)
				{
					DoorCellSet.Add(FIntPoint(X, Y));
				}
			}
		}
	}
	auto IsOpen = [&CorridorCellSet, &DoorCellSet](const FIntPoint& Cell, const FIntPoint& Delta)
	{
		const FIntPoint Neighbor = Cell + Delta;
		return CorridorCellSet.Contains(Neighbor) || DoorCellSet.Contains(Neighbor);
	};

	constexpr float VisualScale = 1.0f;
	// The native 500 cm kit floor shell is 15 cm thick. Drop the visual mesh by
	// that thickness so its floor top sits at Z=0, flush with the collision floor.
	constexpr float VisualFloorOffsetZ = -15.0f * VisualScale;
	auto AddKitCell = [this, &CorridorCellSet, &DoorCellSet, &AirlockCellSet, IsOpen](const FIntPoint& Cell)
	{
		int32 Mask = 0;
		Mask |= IsOpen(Cell, FIntPoint(0, 1)) ? OpenPlusY : 0;
		Mask |= IsOpen(Cell, FIntPoint(1, 0)) ? OpenPlusX : 0;
		Mask |= IsOpen(Cell, FIntPoint(0, -1)) ? OpenMinusY : 0;
		Mask |= IsOpen(Cell, FIntPoint(-1, 0)) ? OpenMinusX : 0;

		const int32 Count = FMath::CountBits(static_cast<uint32>(Mask));
		UStaticMesh* Mesh = VisualCorridorMesh;
		float Yaw = 0.0f;
		if (AirlockCellSet.Contains(Cell) && VisualAirlockMesh)
		{
			Mesh = VisualAirlockMesh;
			// Airlock opens along local +/-Y. Turn it 90 degrees for an X arm.
			Yaw = (Mask & (OpenPlusX | OpenMinusX)) ? 90.0f : 0.0f;
		}
		else if (Count == 4 && VisualCrossMesh)
		{
			Mesh = VisualCrossMesh;
			Yaw = 0.0f;
		}
		else if (Count == 3 && VisualTeeMesh)
		{
			Mesh = VisualTeeMesh;
			// Default T opens -X, +Y, -Y (missing +X).
			if (Mask == (OpenMinusX | OpenPlusY | OpenMinusY)) { Yaw = 0.0f; }
			else if (Mask == (OpenMinusX | OpenMinusY | OpenPlusX)) { Yaw = 90.0f; }
			else if (Mask == (OpenPlusX | OpenMinusY | OpenPlusY)) { Yaw = 180.0f; }
			else { Yaw = 270.0f; }
		}
		else if (Count == 2 && (Mask & (Mask - 1)) != 0 && VisualCornerMesh
			&& Mask != (OpenPlusY | OpenMinusY) && Mask != (OpenPlusX | OpenMinusX))
		{
			Mesh = VisualCornerMesh;
			// Default corner opens -X and +Y.
			if (Mask == (OpenMinusX | OpenPlusY)) { Yaw = 0.0f; }
			else if (Mask == (OpenMinusX | OpenMinusY)) { Yaw = 90.0f; }
			else if (Mask == (OpenPlusX | OpenMinusY)) { Yaw = 180.0f; }
			else { Yaw = 270.0f; }
		}
		else
		{
			// Straight opens along local +/-Y. Turn it 90 degrees for +/-X.
			Yaw = (Mask == (OpenPlusX | OpenMinusX)) ? 90.0f : 0.0f;
		}

		const FVector Min = SRStation::WorldMin(SRStation::CellRect(Cell));
		const FVector Max = SRStation::WorldMax(SRStation::CellRect(Cell));
		const FVector Center((Min.X + Max.X) * 0.5f, (Min.Y + Max.Y) * 0.5f, VisualFloorOffsetZ);

		UStaticMeshComponent* VisualPart = NewObject<UStaticMeshComponent>(this);
		if (!VisualPart)
		{
			return;
		}
		VisualPart->SetupAttachment(Root);
		VisualPart->SetStaticMesh(Mesh ? Mesh : VisualCorridorMesh.Get());
		if (bCorporate)
		{
			// Use the same clean corporate wall surface as the room shell, on every kit
			// material slot, so no blue industrial kit texture shows through.
			if (UMaterialInstanceDynamic* CleanSurface = GetSurfaceTint(2))
			{
				const int32 MaterialCount = FMath::Max(1, VisualPart->GetNumMaterials());
				for (int32 Slot = 0; Slot < MaterialCount; ++Slot)
				{
					VisualPart->SetMaterial(Slot, CleanSurface);
				}
			}
			VisualPart->ComponentTags.Add(TEXT("CorporateSurface"));
			VisualPart->ComponentTags.Add(TEXT("CorporateCorridorKit"));
		}
		VisualPart->SetCollisionProfileName(TEXT("NoCollision"));
		VisualPart->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		VisualPart->SetGenerateOverlapEvents(false);
		VisualPart->SetCanEverAffectNavigation(false);
		VisualPart->ComponentTags.Add(FName(TEXT("VisualCorridorKit")));
		VisualPart->ComponentTags.Add(FName(*FString::Printf(TEXT("OpeningMask_%d"), Mask)));
		VisualPart->RegisterComponent();
		VisualPart->SetWorldLocationAndRotation(
			GetActorTransform().TransformPosition(Center),
			GetActorRotation() + FRotator(0.0f, Yaw, 0.0f));
		VisualPart->SetWorldScale3D(FVector(VisualScale));
		VisualCorridorMeshes.Add(VisualPart);
		if (Mesh == VisualAirlockMesh && VisualAirlockDoorMesh)
		{
			const FVector DoorBase = GetActorTransform().TransformPosition(
				FVector(Center.X, Center.Y, AirlockDoorFloorOffsetCm));
			if (UStaticMeshComponent* Door = SpawnAirlockDoor(DoorBase, GetActorRotation().Yaw + Yaw, false))
			{
				AirlockDoors.Add(Door);
				AirlockDoorClosedLocations.Add(DoorBase);
				AirlockDoorAlphas.Add(0.0f);
			}
		}
	};

	for (const SRStation::FCorridor& Corridor : Layout.Corridors)
	{
		TArray<FIntPoint> Cells;
		SRStation::CorridorCells(Corridor, Cells);
		for (const FIntPoint& Cell : Cells)
		{
			AddKitCell(Cell);
		}
	}
}

UStaticMeshComponent* ASRStationGenerator::SpawnAirlockDoor(const FVector& WorldBaseLocation, float WorldYaw, bool bReview)
{
	if (!VisualAirlockDoorMesh)
	{
		return nullptr;
	}
	UStaticMeshComponent* Door = NewObject<UStaticMeshComponent>(this);
	if (!Door)
	{
		return nullptr;
	}
	Door->SetupAttachment(Root);
	Door->SetStaticMesh(VisualAirlockDoorMesh);
	if (bCorporate)
	{
		if (UMaterialInstanceDynamic* CleanSurface = GetSurfaceTint(2))
		{
			const int32 MaterialCount = FMath::Max(1, Door->GetNumMaterials());
			for (int32 Slot = 0; Slot < MaterialCount; ++Slot)
			{
				Door->SetMaterial(Slot, CleanSurface);
			}
		}
		Door->ComponentTags.Add(TEXT("CorporateSurface"));
		Door->ComponentTags.Add(TEXT("CorporateCorridorKit"));
	}
	Door->SetCollisionProfileName(TEXT("NoCollision"));
	Door->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	Door->SetGenerateOverlapEvents(false);
	Door->SetCanEverAffectNavigation(false);
	Door->ComponentTags.Add(FName(TEXT("VisualAirlockDoor")));
	Door->ComponentTags.Add(FName(bReview ? TEXT("KitReviewAirlockDoor") : TEXT("AirlockBlastDoor")));
	Door->RegisterComponent();
	Door->SetWorldLocationAndRotation(WorldBaseLocation, FRotator(0.0f, WorldYaw, 0.0f));
	Door->SetWorldScale3D(FVector(1.0f));
	if (bReview)
	{
		KitReviewDoorMeshes.Add(Door);
	}
	return Door;
}

void ASRStationGenerator::ApplyAirlockDoorPose(UStaticMeshComponent* Door, const FVector& BaseLocation, float Alpha)
{
	if (!Door || !Door->IsRegistered())
	{
		return;
	}
	Door->SetWorldLocation(BaseLocation + FVector(0.0f, 0.0f, AirlockDoorSlideCm * Alpha));
}

float ASRStationGenerator::GetAirlockDoorOpenAlpha(int32 Index) const
{
	return AirlockDoorAlphas.IsValidIndex(Index) ? AirlockDoorAlphas[Index] : 0.0f;
}

void ASRStationGenerator::SetAirlockDoorsOpen(bool bOpen, bool bInstant)
{
	bAirlockDoorsForcedOpen = bOpen;
	if (bInstant)
	{
		const float Alpha = bOpen ? 1.0f : 0.0f;
		for (int32 Index = 0; Index < AirlockDoors.Num(); ++Index)
		{
			if (AirlockDoorAlphas.IsValidIndex(Index))
			{
				AirlockDoorAlphas[Index] = Alpha;
			}
			if (AirlockDoorClosedLocations.IsValidIndex(Index))
			{
				ApplyAirlockDoorPose(AirlockDoors[Index], AirlockDoorClosedLocations[Index], Alpha);
			}
		}
	}
}

void ASRStationGenerator::UpdateAirlockDoors(float DeltaSeconds)
{
	if (AirlockDoors.Num() == 0)
	{
		return;
	}
	APawn* Pawn = nullptr;
	if (UWorld* World = GetWorld())
	{
		if (APlayerController* PC = World->GetFirstPlayerController())
		{
			Pawn = PC->GetPawn();
		}
	}
	const FVector PawnLocation = Pawn ? Pawn->GetActorLocation() : FVector(1.0e9f, 1.0e9f, 1.0e9f);
	const float Step = AirlockDoorSpeedAlpha * DeltaSeconds;
	for (int32 Index = 0; Index < AirlockDoors.Num(); ++Index)
	{
		UStaticMeshComponent* Door = AirlockDoors[Index];
		if (!Door || !AirlockDoorClosedLocations.IsValidIndex(Index) || !AirlockDoorAlphas.IsValidIndex(Index))
		{
			continue;
		}
		const FVector& Base = AirlockDoorClosedLocations[Index];
		const bool bNear = bAirlockDoorsForcedOpen
			|| (Pawn && FVector::Dist2D(PawnLocation, Base) <= AirlockDoorOpenDistanceCm);
		const float Target = bNear ? 1.0f : 0.0f;
		float& Alpha = AirlockDoorAlphas[Index];
		if (Alpha < Target)
		{
			Alpha = FMath::Min(Target, Alpha + Step);
		}
		else if (Alpha > Target)
		{
			Alpha = FMath::Max(Target, Alpha - Step);
		}
		ApplyAirlockDoorPose(Door, Base, Alpha);
	}
}

void ASRStationGenerator::AddKitReviewPass()
{
	if (!bVisualKitReviewPass)
	{
		return;
	}
	if (!VisualCorridorMesh || !VisualCrossMesh || !VisualAirlockMesh)
	{
		UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[Station] kit review meshes are missing; review pass skipped."));
		return;
	}

	struct FReviewCell
	{
		float DX = 0.0f;
		float DY = 0.0f;
		float Yaw = 0.0f;
		UStaticMesh* Mesh = nullptr;
		const TCHAR* RoleTag = TEXT("");
	};
	const FReviewCell Cells[] = {
		{ 0.0f, 0.0f, 0.0f, VisualCrossMesh.Get(), TEXT("KitReviewCross") },
		{ -500.0f, 0.0f, 90.0f, VisualCorridorMesh.Get(), TEXT("KitReviewStraight") },
		{ 500.0f, 0.0f, 90.0f, VisualCorridorMesh.Get(), TEXT("KitReviewStraight") },
		{ 0.0f, -500.0f, 0.0f, VisualCorridorMesh.Get(), TEXT("KitReviewStraight") },
		{ 0.0f, 500.0f, 0.0f, VisualAirlockMesh.Get(), TEXT("KitReviewAirlock") },
		{ 0.0f, 1000.0f, 0.0f, VisualCorridorMesh.Get(), TEXT("KitReviewStraight") }
	};
	for (const FReviewCell& Cell : Cells)
	{
		const FVector Center(Cell.DX, KitReviewCenterY + Cell.DY, -15.0f);
		UStaticMeshComponent* ReviewPart = NewObject<UStaticMeshComponent>(this);
		if (!ReviewPart)
		{
			continue;
		}
		ReviewPart->SetupAttachment(Root);
		ReviewPart->SetStaticMesh(Cell.Mesh);
		if (bCorporate)
		{
			if (UMaterialInstanceDynamic* CleanSurface = GetSurfaceTint(2))
			{
				const int32 MaterialCount = FMath::Max(1, ReviewPart->GetNumMaterials());
				for (int32 Slot = 0; Slot < MaterialCount; ++Slot)
				{
					ReviewPart->SetMaterial(Slot, CleanSurface);
				}
			}
			ReviewPart->ComponentTags.Add(TEXT("CorporateSurface"));
			ReviewPart->ComponentTags.Add(TEXT("CorporateKitReview"));
		}
		ReviewPart->SetCollisionProfileName(TEXT("NoCollision"));
		ReviewPart->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		ReviewPart->SetGenerateOverlapEvents(false);
		ReviewPart->SetCanEverAffectNavigation(false);
		ReviewPart->ComponentTags.Add(FName(TEXT("KitReview")));
		ReviewPart->ComponentTags.Add(FName(Cell.RoleTag));
		ReviewPart->RegisterComponent();
		ReviewPart->SetWorldLocationAndRotation(
			GetActorTransform().TransformPosition(Center),
			GetActorRotation() + FRotator(0.0f, Cell.Yaw, 0.0f));
		ReviewPart->SetWorldScale3D(FVector(1.0f));
		KitReviewMeshes.Add(ReviewPart);
		if (Cell.Mesh == VisualAirlockMesh.Get() && VisualAirlockDoorMesh)
		{
			const FVector DoorBase = GetActorTransform().TransformPosition(
				FVector(Cell.DX, KitReviewCenterY + Cell.DY, AirlockDoorFloorOffsetCm));
			SpawnAirlockDoor(DoorBase, GetActorRotation().Yaw + Cell.Yaw, true);
		}
	}

	if (UWorld* World = GetWorld())
	{
		const FVector LightOffsets[] = {
			FVector(0.0f, -500.0f, 430.0f), FVector(0.0f, 0.0f, 430.0f),
			FVector(0.0f, 500.0f, 430.0f), FVector(0.0f, 1000.0f, 430.0f),
			FVector(-500.0f, 0.0f, 430.0f), FVector(500.0f, 0.0f, 430.0f)
		};
		for (const FVector& Offset : LightOffsets)
		{
			const FVector WorldPos = GetActorTransform().TransformPosition(
				FVector(Offset.X, KitReviewCenterY + Offset.Y, Offset.Z));
			FActorSpawnParameters SpawnParams;
			SpawnParams.Owner = this;
			SpawnParams.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
			APointLight* LightActor = World->SpawnActor<APointLight>(APointLight::StaticClass(),
				FTransform(FRotator::ZeroRotator, WorldPos), SpawnParams);
			if (UPointLightComponent* LightComp = LightActor
				? Cast<UPointLightComponent>(LightActor->GetLightComponent()) : nullptr)
			{
				LightComp->SetMobility(EComponentMobility::Movable);
				LightComp->SetIntensity(5500.0f);
				LightComp->SetAttenuationRadius(1500.0f);
				LightComp->SetLightColor(FLinearColor(0.93f, 0.96f, 1.0f));
				LightComp->SetCastShadows(false);
			}
			if (LightActor)
			{
				KitReviewLights.Add(LightActor);
			}
		}
	}
}

void ASRStationGenerator::AddVisualRoomPass(const SRStation::FLayout& Layout)
{
	if (!bVisualRoomPass)
	{
		return;
	}
	if (!VisualFloorPanelMesh || !VisualCeilingPanelMesh || !VisualWallPanelMesh || !VisualDoorFrameMesh)
	{
		UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[Station] room visual panels are missing; visual room pass skipped."));
		return;
	}

	// One instanced component per panel mesh keeps the room shell at four visual
	// components instead of one component for every 500 cm tile.
	auto CreatePanelGroup = [this](UStaticMesh* Mesh, const FName& PanelTag) -> UInstancedStaticMeshComponent*
	{
		if (!Mesh)
		{
			return nullptr;
		}
		UInstancedStaticMeshComponent* Group = NewObject<UInstancedStaticMeshComponent>(this);
		if (!Group)
		{
			return nullptr;
		}
		Group->SetupAttachment(Root);
		Group->SetStaticMesh(Mesh);
		if (bCorporate)
		{
			if (UMaterialInstanceDynamic* CleanSurface = GetSurfaceTint(2))
			{
				const int32 MaterialCount = FMath::Max(1, Group->GetNumMaterials());
				for (int32 Slot = 0; Slot < MaterialCount; ++Slot)
				{
					Group->SetMaterial(Slot, CleanSurface);
				}
			}
			Group->ComponentTags.Add(TEXT("CorporateSurface"));
			Group->ComponentTags.Add(TEXT("CorporateRoomKit"));
		}
		Group->SetCollisionProfileName(TEXT("NoCollision"));
		Group->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		Group->SetGenerateOverlapEvents(false);
		Group->SetCanEverAffectNavigation(false);
		Group->ComponentTags.Add(FName(TEXT("VisualRoomKit")));
		Group->ComponentTags.Add(PanelTag);
		Group->RegisterComponent();
		VisualRoomMeshes.Add(Group);
		return Group;
	};

	UInstancedStaticMeshComponent* FloorPanels = CreatePanelGroup(
		VisualFloorPanelMesh.Get(), FName(TEXT("RoomPanelFloor")));
	UInstancedStaticMeshComponent* CeilingPanels = CreatePanelGroup(
		VisualCeilingPanelMesh.Get(), FName(TEXT("RoomPanelCeiling")));
	UInstancedStaticMeshComponent* WallPanels = CreatePanelGroup(
		VisualWallPanelMesh.Get(), FName(TEXT("RoomPanelWall")));
	UInstancedStaticMeshComponent* DoorPanels = CreatePanelGroup(
		VisualDoorFrameMesh.Get(), FName(TEXT("RoomPanelDoorFrame")));

	auto AddPanel = [](UInstancedStaticMeshComponent* Group, const FVector& LocalLocation, float Yaw)
	{
		if (Group)
		{
			Group->AddInstance(FTransform(FRotator(0.0f, Yaw, 0.0f), LocalLocation, FVector(1.0f)));
		}
	};

	for (const SRStation::FRoom& Room : Layout.Rooms)
	{
		auto HasDoorOnXWall = [&Room](int32 WallX, int32 CellY)
		{
			for (const SRStation::FGridRect& Door : Room.Doors)
			{
				if (Door.Min.X == WallX && Door.Max.X == WallX && Door.Min.Y <= CellY && CellY <= Door.Max.Y)
				{
					return true;
				}
			}
			return false;
		};
		auto HasDoorOnYWall = [&Room](int32 WallY, int32 CellX)
		{
			for (const SRStation::FGridRect& Door : Room.Doors)
			{
				if (Door.Min.Y == WallY && Door.Max.Y == WallY && Door.Min.X <= CellX && CellX <= Door.Max.X)
				{
					return true;
				}
			}
			return false;
		};

		const float MinX = SRStation::CellToWorld(Room.Cells.Min.X);
		const float MaxX = SRStation::CellToWorld(Room.Cells.Max.X + 1);
		const float MinY = SRStation::CellToWorld(Room.Cells.Min.Y);
		const float MaxY = SRStation::CellToWorld(Room.Cells.Max.Y + 1);
		const float HalfCell = SRStation::CellCm * 0.5f;

		// One 500 cm floor and one ceiling tile per room cell.
		for (int32 Y = Room.Cells.Min.Y; Y <= Room.Cells.Max.Y; ++Y)
		{
			for (int32 X = Room.Cells.Min.X; X <= Room.Cells.Max.X; ++X)
			{
				const float CenterX = SRStation::CellToWorld(X) + HalfCell;
				const float CenterY = SRStation::CellToWorld(Y) + HalfCell;
				AddPanel(FloorPanels, FVector(CenterX, CenterY, -15.0f), 0.0f);
				AddPanel(CeilingPanels, FVector(CenterX, CenterY, 470.0f), 0.0f);
			}
		}

		// One 500 cm wall panel per wall cell, or a door-frame panel at each door.
		for (int32 Y = Room.Cells.Min.Y; Y <= Room.Cells.Max.Y; ++Y)
		{
			const float CenterY = SRStation::CellToWorld(Y) + HalfCell;
			const bool bDoorMinX = HasDoorOnXWall(Room.Cells.Min.X, Y);
			const bool bDoorMaxX = HasDoorOnXWall(Room.Cells.Max.X, Y);
			AddPanel(bDoorMinX ? DoorPanels : WallPanels, FVector(MinX, CenterY, 0.0f), 0.0f);
			AddPanel(bDoorMaxX ? DoorPanels : WallPanels, FVector(MaxX, CenterY, 0.0f), 0.0f);
		}
		for (int32 X = Room.Cells.Min.X; X <= Room.Cells.Max.X; ++X)
		{
			const float CenterX = SRStation::CellToWorld(X) + HalfCell;
			const bool bDoorMinY = HasDoorOnYWall(Room.Cells.Min.Y, X);
			const bool bDoorMaxY = HasDoorOnYWall(Room.Cells.Max.Y, X);
			AddPanel(bDoorMinY ? DoorPanels : WallPanels, FVector(CenterX, MinY, 0.0f), 90.0f);
			AddPanel(bDoorMaxY ? DoorPanels : WallPanels, FVector(CenterX, MaxY, 0.0f), 90.0f);
		}
	}
}

void ASRStationGenerator::AddVisualCargoBayPass(const SRStation::FLayout& Layout)
{
	if (!bVisualCargoBayPass)
	{
		return;
	}
	if (!VisualCargoBayMesh)
	{
		UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[Station] cargo bay mesh is missing; cargo bay pass skipped."));
		return;
	}

	// The 800 x 800 x 400 cm shell has a 15 cm floor, the same as the corridor kit.
	// Drop it by that thickness so its floor top sits at Z=0.
	constexpr float CargoBayFloorOffsetZ = -15.0f;
	for (const SRStation::FRoom& Room : Layout.Rooms)
	{
		if (Room.Role != SRStation::ERoomRole::Cargo)
		{
			continue;
		}
		const float MinX = SRStation::CellToWorld(Room.Cells.Min.X);
		const float MaxX = SRStation::CellToWorld(Room.Cells.Max.X + 1);
		const float MinY = SRStation::CellToWorld(Room.Cells.Min.Y);
		const float MaxY = SRStation::CellToWorld(Room.Cells.Max.Y + 1);
		const FVector Center((MinX + MaxX) * 0.5f, (MinY + MaxY) * 0.5f, CargoBayFloorOffsetZ);

		UStaticMeshComponent* CargoPart = NewObject<UStaticMeshComponent>(this);
		if (!CargoPart)
		{
			continue;
		}
		CargoPart->SetupAttachment(Root);
		CargoPart->SetStaticMesh(VisualCargoBayMesh);
		if (bCorporate)
		{
			if (UMaterialInstanceDynamic* CleanSurface = GetSurfaceTint(2))
			{
				const int32 MaterialCount = FMath::Max(1, CargoPart->GetNumMaterials());
				for (int32 Slot = 0; Slot < MaterialCount; ++Slot)
				{
					CargoPart->SetMaterial(Slot, CleanSurface);
				}
			}
			CargoPart->ComponentTags.Add(TEXT("CorporateSurface"));
			CargoPart->ComponentTags.Add(TEXT("CorporateCargoBayKit"));
		}
		CargoPart->SetCollisionProfileName(TEXT("BlockAll"));
		CargoPart->SetCollisionEnabled(ECollisionEnabled::QueryAndPhysics);
		CargoPart->SetGenerateOverlapEvents(false);
		CargoPart->SetCanEverAffectNavigation(true);
		CargoPart->ComponentTags.Add(FName(TEXT("VisualCargoBayKit")));
		CargoPart->ComponentTags.Add(FName(TEXT("CargoBayKit")));
		CargoPart->RegisterComponent();
		CargoPart->SetWorldLocationAndRotation(
			GetActorTransform().TransformPosition(Center),
			GetActorRotation());
		CargoPart->SetWorldScale3D(FVector(1.0f));
		VisualCargoBayMeshes.Add(CargoPart);
	}
}

int32 ASRStationGenerator::GetVisualRoomInstanceCount() const
{
	int32 Count = 0;
	for (const UInstancedStaticMeshComponent* Panel : VisualRoomMeshes)
	{
		if (Panel)
		{
			Count += Panel->GetInstanceCount();
		}
	}
	return Count;
}

UMaterialInstanceDynamic* ASRStationGenerator::GetSurfaceTint(int32 Index)
{
	static const FLinearColor SurfaceColors[] = {
		FLinearColor(0.46f, 0.54f, 0.62f), // clean cool blue-grey floor
		FLinearColor(0.82f, 0.86f, 0.90f), // soft white ceiling
		FLinearColor(0.66f, 0.74f, 0.82f), // clean pale blue-white wall
		FLinearColor(0.38f, 0.46f, 0.54f)  // clean slate cover
	};
	if (Index < 0 || Index >= UE_ARRAY_COUNT(SurfaceColors) || !TintBaseMaterial)
	{
		return nullptr;
	}
	if (!SurfaceTintMaterials.IsValidIndex(Index))
	{
		SurfaceTintMaterials.SetNumZeroed(UE_ARRAY_COUNT(SurfaceColors));
	}
	if (!SurfaceTintMaterials[Index])
	{
		SurfaceTintMaterials[Index] = UMaterialInstanceDynamic::Create(TintBaseMaterial, this);
		if (SurfaceTintMaterials[Index])
		{
			SurfaceTintMaterials[Index]->SetVectorParameterValue(TEXT("Color"), SurfaceColors[Index]);
		}
	}
	return SurfaceTintMaterials[Index];
}

UMaterialInstanceDynamic* ASRStationGenerator::GetDamageTint(int32 Index)
{
	static const FLinearColor DamageColors[] = {
		FLinearColor(0.12f, 0.36f, 0.08f), // alien slime green
		FLinearColor(0.03f, 0.08f, 0.03f), // deep green-black growth
		FLinearColor(0.32f, 0.03f, 0.06f)  // dark red-black claw and ichor marks
	};
	if (Index < 0 || Index >= UE_ARRAY_COUNT(DamageColors) || !TintBaseMaterial)
	{
		return nullptr;
	}
	if (!DamageTintMaterials.IsValidIndex(Index))
	{
		DamageTintMaterials.SetNumZeroed(UE_ARRAY_COUNT(DamageColors));
	}
	if (!DamageTintMaterials[Index])
	{
		DamageTintMaterials[Index] = UMaterialInstanceDynamic::Create(TintBaseMaterial, this);
		if (DamageTintMaterials[Index])
		{
			DamageTintMaterials[Index]->SetVectorParameterValue(TEXT("Color"), DamageColors[Index]);
		}
	}
	return DamageTintMaterials[Index];
}

void ASRStationGenerator::AddAlienBlob(const FVector& Center, const FVector& Scale, float Yaw, int32 ColorIndex, const FName& Tag)
{
	if (!SphereMesh)
	{
		return;
	}
	UStaticMeshComponent* Blob = NewObject<UStaticMeshComponent>(this);
	if (!Blob)
	{
		return;
	}
	Blob->SetupAttachment(Root);
	Blob->SetStaticMesh(SphereMesh);
	Blob->SetCollisionProfileName(TEXT("NoCollision"));
	Blob->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	Blob->SetGenerateOverlapEvents(false);
	Blob->SetCanEverAffectNavigation(false);
	Blob->SetCastShadow(false);
	if (UMaterialInstanceDynamic* Material = GetDamageTint(ColorIndex))
	{
		Blob->SetMaterial(0, Material);
	}
	Blob->ComponentTags.Add(TEXT("AlienDamage"));
	Blob->ComponentTags.Add(Tag);
	Blob->RegisterComponent();
	Blob->SetWorldLocationAndRotation(
		GetActorTransform().TransformPosition(Center),
		GetActorRotation() + FRotator(0.0f, Yaw, 0.0f));
	Blob->SetWorldScale3D(Scale);
	DamageMeshes.Add(Blob);
}

void ASRStationGenerator::AddAlienSlash(const FVector& Center, float Yaw, float Length, float Width)
{
	if (!CubeMesh)
	{
		return;
	}
	UStaticMeshComponent* Slash = NewObject<UStaticMeshComponent>(this);
	if (!Slash)
	{
		return;
	}
	Slash->SetupAttachment(Root);
	Slash->SetStaticMesh(CubeMesh);
	Slash->SetCollisionProfileName(TEXT("NoCollision"));
	Slash->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	Slash->SetGenerateOverlapEvents(false);
	Slash->SetCanEverAffectNavigation(false);
	Slash->SetCastShadow(false);
	if (UMaterialInstanceDynamic* Material = GetDamageTint(2))
	{
		Slash->SetMaterial(0, Material);
	}
	Slash->ComponentTags.Add(TEXT("AlienDamage"));
	Slash->ComponentTags.Add(TEXT("AlienClaw"));
	Slash->RegisterComponent();
	Slash->SetWorldLocationAndRotation(
		GetActorTransform().TransformPosition(Center),
		GetActorRotation() + FRotator(0.0f, Yaw, 0.0f));
	Slash->SetWorldScale3D(FVector(Length / 100.0f, Width / 100.0f, 2.2f / 100.0f));
	DamageMeshes.Add(Slash);
}

void ASRStationGenerator::AddAlienDamagePass(const SRStation::FLayout& Layout)
{
	if (!bCorporate || !SphereMesh)
	{
		return;
	}
	FRandomStream Stream(Layout.Seed * 7919 + 4242);
	auto RandomRange = [&Stream](float Low, float High)
	{
		return Stream.FRandRange(Low, High);
	};
	auto AddFloorGrowth = [this, &RandomRange](float X, float Y, float FloorZ, float MinSize, float MaxSize)
	{
		const float Yaw = RandomRange(0.0f, 360.0f);
		const float Size = RandomRange(MinSize, MaxSize);
		// Dark creeping halo, green body and a raised dark nodule.
		AddAlienBlob(FVector(X, Y, FloorZ + 2.5f),
			FVector(Size * 1.35f / 100.0f, Size * RandomRange(0.72f, 0.95f) / 100.0f, 0.07f),
			Yaw, 1, TEXT("AlienSlime"));
		AddAlienBlob(FVector(X, Y, FloorZ + 4.0f),
			FVector(Size / 100.0f, Size * RandomRange(0.55f, 0.8f) / 100.0f, 0.12f),
			Yaw, 0, TEXT("AlienSlime"));
		AddAlienBlob(FVector(X + RandomRange(-36.0f, 36.0f), Y + RandomRange(-36.0f, 36.0f), FloorZ + 9.0f),
			FVector(Size * 0.34f / 100.0f, Size * 0.26f / 100.0f, 0.14f),
			Yaw, 1, TEXT("AlienSlime"));
	};
	auto AddWallGrowth = [this, &RandomRange](const FVector& Center, bool bWallNormalX, float MinWidth, float MaxWidth, float MinHeight, float MaxHeight)
	{
		const float Width = RandomRange(MinWidth, MaxWidth);
		const float Height = RandomRange(MinHeight, MaxHeight);
		AddAlienBlob(Center, bWallNormalX ? FVector(0.12f, Width / 100.0f, Height / 100.0f)
			: FVector(Width / 100.0f, 0.12f, Height / 100.0f), 0.0f, 0, TEXT("AlienSlime"));
		AddAlienBlob(Center + FVector(0.0f, 0.0f, RandomRange(-Height * 0.15f, Height * 0.15f)),
			bWallNormalX ? FVector(0.18f, Width * 0.45f / 100.0f, Height * 0.45f / 100.0f)
			: FVector(Width * 0.45f / 100.0f, 0.18f, Height * 0.45f / 100.0f), 0.0f, 1, TEXT("AlienSlime"));
	};
	auto AddCeilingGrowth = [this, &RandomRange](float X, float Y, float CeilingZ, float MinSize, float MaxSize)
	{
		const float Yaw = RandomRange(0.0f, 360.0f);
		const float Size = RandomRange(MinSize, MaxSize);
		AddAlienBlob(FVector(X, Y, CeilingZ + 1.0f),
			FVector(Size * 1.25f / 100.0f, Size * 0.85f / 100.0f, 0.08f), Yaw, 1, TEXT("AlienSlime"));
		AddAlienBlob(FVector(X, Y, CeilingZ),
			FVector(Size / 100.0f, Size * RandomRange(0.55f, 0.8f) / 100.0f, 0.11f), Yaw, 0, TEXT("AlienSlime"));
		AddAlienBlob(FVector(X + RandomRange(-30.0f, 30.0f), Y + RandomRange(-30.0f, 30.0f), CeilingZ - 2.0f),
			FVector(Size * 0.32f / 100.0f, Size * 0.25f / 100.0f, 0.14f), Yaw, 1, TEXT("AlienSlime"));
	};
	auto AddClawMarks = [this, &RandomRange](float X, float Y, float FloorZ, float MinLength, float MaxLength, int32 SlashCount, float Spacing, float MinWidth, float MaxWidth)
	{
		const float Yaw = RandomRange(0.0f, 360.0f);
		const FVector Right = FRotator(0.0f, Yaw, 0.0f).RotateVector(FVector(0.0f, 1.0f, 0.0f));
		for (int32 Slash = 0; Slash < SlashCount; ++Slash)
		{
			const float Offset = (Slash - (SlashCount - 1) * 0.5f) * Spacing;
			AddAlienSlash(FVector(X, Y, FloorZ + 1.3f) + Right * Offset,
				Yaw + (Slash - (SlashCount - 1) * 0.5f) * 5.0f + RandomRange(-4.0f, 4.0f),
				RandomRange(MinLength, MaxLength), RandomRange(MinWidth, MaxWidth));
		}
	};

	for (const SRStation::FRoom& Room : Layout.Rooms)
	{
		const FVector Min = SRStation::WorldMin(Room.Cells);
		const FVector Max = SRStation::WorldMax(Room.Cells);

		// Three large floor growth patches and claw drag marks in the clean room.
		AddFloorGrowth(RandomRange(Min.X + 260.0f, Max.X - 260.0f), RandomRange(Min.Y + 260.0f, Max.Y - 260.0f), 0.0f, 240.0f, 360.0f);
		AddFloorGrowth(RandomRange(Min.X + 220.0f, Max.X - 220.0f), RandomRange(Min.Y + 220.0f, Max.Y - 220.0f), 0.0f, 170.0f, 250.0f);
		AddFloorGrowth(RandomRange(Min.X + 200.0f, Max.X - 200.0f), RandomRange(Min.Y + 200.0f, Max.Y - 200.0f), 0.0f, 130.0f, 200.0f);
		AddClawMarks(RandomRange(Min.X + 260.0f, Max.X - 260.0f), RandomRange(Min.Y + 260.0f, Max.Y - 260.0f), 0.0f, 160.0f, 240.0f, 4, 24.0f, 8.0f, 12.0f);

		// Growths on two different walls and two ceiling patches.
		for (int32 Growth = 0; Growth < 2; ++Growth)
		{
			const int32 Side = (Stream.RandRange(0, 3) + Growth * 2 + 1) % 4;
			const float WallZ = RandomRange(150.0f, 340.0f);
			if (Side == 0)
			{
				AddWallGrowth(FVector(Min.X + 13.0f, RandomRange(Min.Y + 160.0f, Max.Y - 160.0f), WallZ), true, 190.0f, 310.0f, 140.0f, 230.0f);
			}
			else if (Side == 1)
			{
				AddWallGrowth(FVector(Max.X - 13.0f, RandomRange(Min.Y + 160.0f, Max.Y - 160.0f), WallZ), true, 190.0f, 310.0f, 140.0f, 230.0f);
			}
			else if (Side == 2)
			{
				AddWallGrowth(FVector(RandomRange(Min.X + 160.0f, Max.X - 160.0f), Min.Y + 13.0f, WallZ), false, 190.0f, 310.0f, 140.0f, 230.0f);
			}
			else
			{
				AddWallGrowth(FVector(RandomRange(Min.X + 160.0f, Max.X - 160.0f), Max.Y - 13.0f, WallZ), false, 190.0f, 310.0f, 140.0f, 230.0f);
			}
			AddCeilingGrowth(RandomRange(Min.X + 220.0f, Max.X - 220.0f), RandomRange(Min.Y + 220.0f, Max.Y - 220.0f), SRStation::RoomHeightCm - 30.0f, 190.0f, 300.0f);
		}
	}

	for (const SRStation::FCorridor& Corridor : Layout.Corridors)
	{
		// The visual kit is shifted down 15 cm: its walking surface is at Z=0 and its
		// visible ceiling bottom is at Z=470 cm.
		const float CorridorFloorTop = 0.0f;
		const float CorridorCeilingBottom = 470.0f;
		if (Corridor.CellList.Num() > 0)
		{
			for (const FIntPoint& Cell : Corridor.CellList)
			{
				const FVector Min = SRStation::WorldMin(SRStation::CellRect(Cell));
				const FVector Max = SRStation::WorldMax(SRStation::CellRect(Cell));
				const float CenterX = (Min.X + Max.X) * 0.5f;
				const float CenterY = (Min.Y + Max.Y) * 0.5f;
				AddFloorGrowth(CenterX + RandomRange(-80.0f, 80.0f), CenterY + RandomRange(-80.0f, 80.0f), CorridorFloorTop, 110.0f, 170.0f);
				const int32 Side = Stream.RandRange(0, 3);
				const float WallZ = RandomRange(170.0f, 330.0f);
				if (Side == 0)
				{
					AddWallGrowth(FVector(Min.X + 12.0f, CenterY, WallZ), true, 110.0f, 170.0f, 100.0f, 150.0f);
				}
				else if (Side == 1)
				{
					AddWallGrowth(FVector(Max.X - 12.0f, CenterY, WallZ), true, 110.0f, 170.0f, 100.0f, 150.0f);
				}
				else if (Side == 2)
				{
					AddWallGrowth(FVector(CenterX, Min.Y + 12.0f, WallZ), false, 110.0f, 170.0f, 100.0f, 150.0f);
				}
				else
				{
					AddWallGrowth(FVector(CenterX, Max.Y - 12.0f, WallZ), false, 110.0f, 170.0f, 100.0f, 150.0f);
				}
				AddCeilingGrowth(CenterX + RandomRange(-70.0f, 70.0f), CenterY + RandomRange(-70.0f, 70.0f), CorridorCeilingBottom, 110.0f, 170.0f);
				AddClawMarks(CenterX + RandomRange(-50.0f, 50.0f), CenterY + RandomRange(-50.0f, 50.0f), CorridorFloorTop, 60.0f, 95.0f, 3, 12.0f, 4.0f, 7.0f);
			}
			continue;
		}
		const FVector Min = SRStation::WorldMin(Corridor.Cells);
		const FVector Max = SRStation::WorldMax(Corridor.Cells);
		const bool bAlongX = (Max.X - Min.X) >= (Max.Y - Min.Y);
		const float CenterX = (Min.X + Max.X) * 0.5f;
		const float CenterY = (Min.Y + Max.Y) * 0.5f;
		if (bAlongX)
		{
			AddFloorGrowth(RandomRange(Min.X + 130.0f, Max.X - 130.0f), CenterY + RandomRange(-80.0f, 80.0f), CorridorFloorTop, 150.0f, 230.0f);
			const float WallY = Stream.RandRange(0, 1) == 0 ? Min.Y + 12.0f : Max.Y - 12.0f;
			AddWallGrowth(FVector(RandomRange(Min.X + 130.0f, Max.X - 130.0f), WallY, RandomRange(170.0f, 330.0f)), false, 150.0f, 230.0f, 120.0f, 180.0f);
			AddCeilingGrowth(RandomRange(Min.X + 130.0f, Max.X - 130.0f), CenterY + RandomRange(-70.0f, 70.0f), CorridorCeilingBottom, 150.0f, 220.0f);
			AddClawMarks(RandomRange(Min.X + 130.0f, Max.X - 130.0f), CenterY + RandomRange(-70.0f, 70.0f), CorridorFloorTop, 75.0f, 120.0f, 3, 15.0f, 5.0f, 8.0f);
		}
		else
		{
			AddFloorGrowth(CenterX + RandomRange(-80.0f, 80.0f), RandomRange(Min.Y + 130.0f, Max.Y - 130.0f), CorridorFloorTop, 150.0f, 230.0f);
			const float WallX = Stream.RandRange(0, 1) == 0 ? Min.X + 12.0f : Max.X - 12.0f;
			AddWallGrowth(FVector(WallX, RandomRange(Min.Y + 130.0f, Max.Y - 130.0f), RandomRange(170.0f, 330.0f)), true, 150.0f, 230.0f, 120.0f, 180.0f);
			AddCeilingGrowth(CenterX + RandomRange(-70.0f, 70.0f), RandomRange(Min.Y + 130.0f, Max.Y - 130.0f), CorridorCeilingBottom, 150.0f, 220.0f);
			AddClawMarks(CenterX + RandomRange(-70.0f, 70.0f), RandomRange(Min.Y + 130.0f, Max.Y - 130.0f), CorridorFloorTop, 75.0f, 120.0f, 3, 15.0f, 5.0f, 8.0f);
		}
	}
}

void ASRStationGenerator::AddLight(const FVector& Center, float Intensity, float Radius, const FLinearColor& Color)
{
	UPointLightComponent* Light = NewObject<UPointLightComponent>(this);
	Light->SetMobility(EComponentMobility::Movable);
	Light->SetupAttachment(Root);
	Light->RegisterComponent();
	Light->SetWorldLocation(GetActorTransform().TransformPosition(Center));
	Light->SetIntensity(Intensity);
	Light->SetAttenuationRadius(Radius);
	Light->SetLightColor(Color);
	Light->SetCastShadows(false);
	Lights.Add(Light);
	if (!bCorporate && Lights.Num() > 0 && ((Lights.Num() + FMath::Abs(BuiltSeed)) % 5 == 0))
	{
		const int32 LightNumber = Lights.Num();
		FFlickerLight Flicker;
		Flicker.Light = Light;
		Flicker.BaseIntensity = Intensity;
		Flicker.Phase = FMath::Fmod(static_cast<float>(LightNumber) * 1.7f
			+ static_cast<float>(FMath::Abs(BuiltSeed) % 13) * 0.37f, 6.28318f);
		Flicker.Speed = 1.0f + static_cast<float>(LightNumber % 4) * 0.25f;
		Flicker.ShimmerPhase = Flicker.Phase * 2.3f;
		FlickerLights.Add(Flicker);
	}
}

TArray<FVector> ASRStationGenerator::GetLightWorldLocations() const
{
	TArray<FVector> Locations;
	Locations.Reserve(Lights.Num());
	for (const UPointLightComponent* Light : Lights)
	{
		if (Light && Light->IsRegistered())
		{
			Locations.Add(Light->GetComponentLocation());
		}
	}
	return Locations;
}

TArray<FLinearColor> ASRStationGenerator::GetLightColors() const
{
	TArray<FLinearColor> Colors;
	Colors.Reserve(Lights.Num());
	for (const UPointLightComponent* Light : Lights)
	{
		if (Light && Light->IsRegistered())
		{
			Colors.Add(Light->GetLightColor());
		}
	}
	return Colors;
}

int32 ASRStationGenerator::GetBatteryPickupCount() const
{
	int32 Count = 0;
	for (const ASRBatteryPickup* Pickup : BatteryPickups)
	{
		if (IsValid(Pickup))
		{
			++Count;
		}
	}
	return Count;
}

TArray<FVector> ASRStationGenerator::GetBatteryPickupWorldLocations() const
{
	TArray<FVector> Locations;
	for (const ASRBatteryPickup* Pickup : BatteryPickups)
	{
		if (IsValid(Pickup))
		{
			Locations.Add(Pickup->GetActorLocation());
		}
	}
	return Locations;
}

void ASRStationGenerator::SpawnBatteryPickup(const FVector& LocalLocation)
{
	UWorld* World = GetWorld();
	if (!World)
	{
		return;
	}
	FActorSpawnParameters SpawnParams;
	SpawnParams.Owner = this;
	SpawnParams.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	const FTransform SpawnTransform(FRotator::ZeroRotator, GetActorTransform().TransformPosition(LocalLocation));
	if (ASRBatteryPickup* Pickup = World->SpawnActor<ASRBatteryPickup>(ASRBatteryPickup::StaticClass(), SpawnTransform, SpawnParams))
	{
		BatteryPickups.Add(Pickup);
	}
}

int32 ASRStationGenerator::GetWeaponBenchCount() const
{
	int32 Count = 0;
	for (const ASRWeaponBench* Bench : WeaponBenches)
	{
		if (IsValid(Bench))
		{
			++Count;
		}
	}
	return Count;
}

TArray<FVector> ASRStationGenerator::GetWeaponBenchWorldLocations() const
{
	TArray<FVector> Locations;
	for (const ASRWeaponBench* Bench : WeaponBenches)
	{
		if (IsValid(Bench))
		{
			Locations.Add(Bench->GetActorLocation());
		}
	}
	return Locations;
}

int32 ASRStationGenerator::GetLootCrateCount() const
{
	int32 Count = 0;
	for (const ASRLootCrate* Crate : LootCrates)
	{
		if (IsValid(Crate))
		{
			++Count;
		}
	}
	return Count;
}

TArray<FVector> ASRStationGenerator::GetLootCrateWorldLocations() const
{
	TArray<FVector> Locations;
	for (const ASRLootCrate* Crate : LootCrates)
	{
		if (IsValid(Crate))
		{
			Locations.Add(Crate->GetActorLocation());
		}
	}
	return Locations;
}

void ASRStationGenerator::SpawnWeaponBench(const FVector& LocalLocation)
{
	UWorld* World = GetWorld();
	if (!World)
	{
		return;
	}
	FActorSpawnParameters SpawnParams;
	SpawnParams.Owner = this;
	SpawnParams.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	const FTransform SpawnTransform(FRotator::ZeroRotator, GetActorTransform().TransformPosition(LocalLocation));
	if (ASRWeaponBench* Bench = World->SpawnActor<ASRWeaponBench>(ASRWeaponBench::StaticClass(), SpawnTransform, SpawnParams))
	{
		WeaponBenches.Add(Bench);
	}
}

void ASRStationGenerator::SpawnLootCrate(const FVector& LocalLocation, int32 CrateIndex, const FString& Label)
{
	UWorld* World = GetWorld();
	if (!World)
	{
		return;
	}
	FActorSpawnParameters SpawnParams;
	SpawnParams.Owner = this;
	SpawnParams.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	const FTransform SpawnTransform(FRotator::ZeroRotator, GetActorTransform().TransformPosition(LocalLocation));
	if (ASRLootCrate* Crate = World->SpawnActor<ASRLootCrate>(ASRLootCrate::StaticClass(), SpawnTransform, SpawnParams))
	{
		Crate->InitCrate(LayoutSeedForCrates, CrateIndex, Label);
		LootCrates.Add(Crate);
	}
}

void ASRStationGenerator::BuildLayout(const SRStation::FLayout& Layout)
{
	ClearParts();
	BuiltSeed = Layout.Seed;
	LayoutSeedForCrates = Layout.Seed;
	RoomCount = Layout.Rooms.Num();
	CorridorCount = Layout.Corridors.Num();

	const float HalfHeight = SRStation::RoomHeightCm * 0.5f;

	// Derelict stations use small pools of sickly colored light with dark gaps between them.
	// Corporate stations use normal bright white power and leave the rooms clean.
	static const FLinearColor CreepyPalette[] = {
		FLinearColor(1.0f, 0.08f, 0.05f),
		FLinearColor(0.32f, 0.95f, 0.18f),
		FLinearColor(1.0f, 0.68f, 0.10f),
		FLinearColor(0.52f, 0.18f, 0.72f)
	};
	const FLinearColor CorporateColor(0.94f, 0.97f, 1.0f);
	const int32 PaletteOffset = FMath::Abs(Layout.Seed) % UE_ARRAY_COUNT(CreepyPalette);
	int32 PaletteIndex = 0;
	auto NextLightColor = [this, &CorporateColor, PaletteOffset, &PaletteIndex]()
	{
		if (bCorporate)
		{
			return CorporateColor;
		}
		const FLinearColor Color = CreepyPalette[(PaletteOffset + PaletteIndex) % UE_ARRAY_COUNT(CreepyPalette)];
		++PaletteIndex;
		return Color;
	};
	// Clean white surfaces reflect much more light than the dark blockout. These values
	// keep normal bright white power and wide coverage without clipping the room surfaces.
	const float CorridorIntensity = bCorporate ? 8000.0f : 7000.0f;
	const float CorridorRadius = bCorporate ? 2000.0f : 1100.0f;
	const float RoomIntensity = bCorporate ? 6000.0f : 14000.0f;
	const float RoomRadius = bCorporate ? 2600.0f : 1300.0f;

	auto AddAreaLights = [this](const FVector& Min, const FVector& Max, float Intensity, float Radius, float Spacing, const FLinearColor& Color)
	{
		const float SizeX = Max.X - Min.X;
		const float SizeY = Max.Y - Min.Y;
		if (SizeX <= 0.0f || SizeY <= 0.0f)
		{
			return;
		}
		const int32 CountX = FMath::Max(1, FMath::CeilToInt(SizeX / Spacing));
		const int32 CountY = FMath::Max(1, FMath::CeilToInt(SizeY / Spacing));
		for (int32 X = 0; X < CountX; ++X)
		{
			for (int32 Y = 0; Y < CountY; ++Y)
			{
				const float PX = Min.X + (X + 0.5f) * SizeX / CountX;
				const float PY = Min.Y + (Y + 0.5f) * SizeY / CountY;
				AddLight(FVector(PX, PY, SRStation::RoomHeightCm - 40.0f), Intensity, Radius, Color);
			}
		}
	};

	// Corridor floor, ceiling, side walls and closed ends. An end stays open only when a
	// room door lines up with the corridor, so the openings are the room doors and nothing else.
	for (const SRStation::FCorridor& Corridor : Layout.Corridors)
	{
		const float HalfThickness = SRStation::WallThicknessCm * 0.5f;
		if (Corridor.CellList.Num() > 0)
		{
			// Bent or branching corridor: one floor and ceiling per cell, with a wall on
			// every edge that has no corridor cell or room door on the other side.
			TSet<FIntPoint> CellSet(Corridor.CellList);
			const float CellHalf = SRStation::CellCm * 0.5f;
			const FLinearColor CorridorColor = NextLightColor();
			for (const FIntPoint& Cell : Corridor.CellList)
			{
				const SRStation::FGridRect CellBox = SRStation::CellRect(Cell);
				const FVector CellMin = SRStation::WorldMin(CellBox);
				const FVector CellMax = SRStation::WorldMax(CellBox);
				const FVector CellCenter = (CellMin + CellMax) * 0.5f;
				AddBox(FVector(CellCenter.X, CellCenter.Y, -10.0f), FVector(CellHalf, CellHalf, 10.0f), false, false);
				AddBox(FVector(CellCenter.X, CellCenter.Y, SRStation::RoomHeightCm + 10.0f),
					FVector(CellHalf, CellHalf, 10.0f), false, false);
				AddLight(FVector(CellCenter.X, CellCenter.Y, SRStation::RoomHeightCm - 40.0f),
					CorridorIntensity, CorridorRadius, CorridorColor);
				struct FEdge { FIntPoint Delta; FVector Center; FVector Extent; };
				const FEdge Edges[4] = {
					{ FIntPoint(0, 1), FVector(CellCenter.X, CellMax.Y, HalfHeight), FVector(CellHalf, HalfThickness, HalfHeight) },
					{ FIntPoint(1, 0), FVector(CellMax.X, CellCenter.Y, HalfHeight), FVector(HalfThickness, CellHalf, HalfHeight) },
					{ FIntPoint(0, -1), FVector(CellCenter.X, CellMin.Y, HalfHeight), FVector(CellHalf, HalfThickness, HalfHeight) },
					{ FIntPoint(-1, 0), FVector(CellMin.X, CellCenter.Y, HalfHeight), FVector(HalfThickness, CellHalf, HalfHeight) }
				};
				for (const FEdge& Edge : Edges)
				{
					const FIntPoint Neighbor = Cell + Edge.Delta;
					if (!CellSet.Contains(Neighbor) && !SRStation::IsLayoutDoorCell(Layout.Rooms, Neighbor)
						&& !SRStation::IsLayoutRoomCell(Layout.Rooms, Neighbor))
					{
						AddBox(Edge.Center, Edge.Extent, true, false);
					}
				}
			}
			continue;
		}
		const FVector Min = SRStation::WorldMin(Corridor.Cells);
		const FVector Max = SRStation::WorldMax(Corridor.Cells);
		const float CenterX = (Min.X + Max.X) * 0.5f;
		const float CenterY = (Min.Y + Max.Y) * 0.5f;
		const float HalfX = (Max.X - Min.X) * 0.5f;
		const float HalfY = (Max.Y - Min.Y) * 0.5f;

		AddBox(FVector(CenterX, CenterY, -10.0f), FVector(HalfX, HalfY, 10.0f), false, false);
		AddBox(FVector(CenterX, CenterY, SRStation::RoomHeightCm + 10.0f),
			FVector(HalfX, HalfY, 10.0f), false, false);
		AddAreaLights(Min, Max, CorridorIntensity, CorridorRadius, 2000.0f, NextLightColor());

		const bool bAlongX = (Max.X - Min.X) >= (Max.Y - Min.Y);
		if (bAlongX)
		{
			AddBox(FVector(CenterX, Min.Y, HalfHeight), FVector(HalfX, HalfThickness, HalfHeight), true, false);
			AddBox(FVector(CenterX, Max.Y, HalfHeight), FVector(HalfX, HalfThickness, HalfHeight), true, false);

			auto HasDoorAtX = [&Layout, &Corridor](int32 DoorX)
			{
				for (const SRStation::FRoom& Room : Layout.Rooms)
				{
					for (const SRStation::FGridRect& Door : Room.Doors)
					{
						if (Door.Min.X == DoorX && Door.Max.X == DoorX
							&& Door.Min.Y == Corridor.Cells.Min.Y && Door.Max.Y == Corridor.Cells.Max.Y)
						{
							return true;
						}
					}
				}
				return false;
			};
			if (!HasDoorAtX(Corridor.Cells.Min.X - 1))
			{
				AddBox(FVector(Min.X, CenterY, HalfHeight), FVector(HalfThickness, HalfY, HalfHeight), true, false);
			}
			if (!HasDoorAtX(Corridor.Cells.Max.X + 1))
			{
				AddBox(FVector(Max.X, CenterY, HalfHeight), FVector(HalfThickness, HalfY, HalfHeight), true, false);
			}
		}
		else
		{
			AddBox(FVector(Min.X, CenterY, HalfHeight), FVector(HalfThickness, HalfY, HalfHeight), true, false);
			AddBox(FVector(Max.X, CenterY, HalfHeight), FVector(HalfThickness, HalfY, HalfHeight), true, false);

			auto HasDoorAtY = [&Layout, &Corridor](int32 DoorY)
			{
				for (const SRStation::FRoom& Room : Layout.Rooms)
				{
					for (const SRStation::FGridRect& Door : Room.Doors)
					{
						if (Door.Min.Y == DoorY && Door.Max.Y == DoorY
							&& Door.Min.X == Corridor.Cells.Min.X && Door.Max.X == Corridor.Cells.Max.X)
						{
							return true;
						}
					}
				}
				return false;
			};
			if (!HasDoorAtY(Corridor.Cells.Min.Y - 1))
			{
				AddBox(FVector(CenterX, Min.Y, HalfHeight), FVector(HalfX, HalfThickness, HalfHeight), true, false);
			}
			if (!HasDoorAtY(Corridor.Cells.Max.Y + 1))
			{
				AddBox(FVector(CenterX, Max.Y, HalfHeight), FVector(HalfX, HalfThickness, HalfHeight), true, false);
			}
		}
	}

	for (const SRStation::FRoom& Room : Layout.Rooms)
	{
		const FVector Min = SRStation::WorldMin(Room.Cells);
		const FVector Max = SRStation::WorldMax(Room.Cells);
		const float HalfX = (Max.X - Min.X) * 0.5f;
		const float HalfY = (Max.Y - Min.Y) * 0.5f;
		const FVector Middle((Min.X + Max.X) * 0.5f, (Min.Y + Max.Y) * 0.5f, 0.0f);

		// Floor and ceiling.
		AddBox(FVector(Middle.X, Middle.Y, -10.0f), FVector(HalfX, HalfY, 10.0f), false, false);
		AddBox(FVector(Middle.X, Middle.Y, SRStation::RoomHeightCm + 10.0f), FVector(HalfX, HalfY, 10.0f), false, false);
		AddAreaLights(Min, Max, RoomIntensity, RoomRadius, 2000.0f, NextLightColor());

		// Door gaps per wall, as world intervals along the wall.
		TArray<FVector2D> GapsX;
		TArray<FVector2D> GapsY;
		const float HalfDoorOpening = SRStation::DoorOpeningWidthCm * 0.5f;
		for (const SRStation::FGridRect& Door : Room.Doors)
		{
			const float StartX = SRStation::CellToWorld(Door.Min.X);
			const float EndX = SRStation::CellToWorld(Door.Max.X + 1);
			const float StartY = SRStation::CellToWorld(Door.Min.Y);
			const float EndY = SRStation::CellToWorld(Door.Max.Y + 1);
			if (SRStation::DoorIsOnVerticalWall(Door, Room.Cells))
			{
				const float CenterY = (StartY + EndY) * 0.5f;
				GapsY.Add(FVector2D(CenterY - HalfDoorOpening, CenterY + HalfDoorOpening));
			}
			else
			{
				const float CenterX = (StartX + EndX) * 0.5f;
				GapsX.Add(FVector2D(CenterX - HalfDoorOpening, CenterX + HalfDoorOpening));
			}
		}

		// A wall is a run of boxes that stops at each door gap. FixedCoord is the wall line on
		// the other axis, so a piece is a thin slab across that line.
		const float HalfThickness = SRStation::WallThicknessCm * 0.5f;
		auto BuildWall = [this, HalfHeight, HalfThickness](float AlongStart, float AlongEnd,
			const TArray<FVector2D>& Gaps, float FixedCoord, bool bAlongX)
		{
			auto EmitRun = [this, HalfHeight, HalfThickness, FixedCoord, bAlongX](float From, float To)
			{
				const float Length = To - From;
				if (Length <= 1.0f)
				{
					return;
				}
				const float Middle = From + Length * 0.5f;
				const FVector Center = bAlongX ? FVector(Middle, FixedCoord, HalfHeight)
					: FVector(FixedCoord, Middle, HalfHeight);
				const FVector Extent = bAlongX ? FVector(Length * 0.5f, HalfThickness, HalfHeight)
					: FVector(HalfThickness, Length * 0.5f, HalfHeight);
				AddBox(Center, Extent, true, false);
			};

			TArray<FVector2D> Sorted = Gaps;
			Sorted.Sort([](const FVector2D& A, const FVector2D& B) { return A.X < B.X; });
			float Cursor = AlongStart;
			for (const FVector2D& Gap : Sorted)
			{
				EmitRun(Cursor, FMath::Min(Gap.X, AlongEnd));
				Cursor = FMath::Max(Cursor, Gap.Y);
			}
			EmitRun(Cursor, AlongEnd);
		};

		BuildWall(Min.X, Max.X, GapsX, Min.Y, true);
		BuildWall(Min.X, Max.X, GapsX, Max.Y, true);
		BuildWall(Min.Y, Max.Y, GapsY, Min.X, false);
		BuildWall(Min.Y, Max.Y, GapsY, Max.X, false);
	}

	for (const SRStation::FCoverPiece& Piece : Layout.Cover)
	{
		AddBox(Piece.Center, Piece.Extent, false, true);
	}

	// Spare flashlight batteries sit in the middle of each room and corridor, clear of cover.
	for (const SRStation::FRoom& Room : Layout.Rooms)
	{
		const FVector Min = SRStation::WorldMin(Room.Cells);
		const FVector Max = SRStation::WorldMax(Room.Cells);
		SpawnBatteryPickup(FVector((Min.X + Max.X) * 0.5f + 200.0f, (Min.Y + Max.Y) * 0.5f + 150.0f, 40.0f));
	}
	for (const SRStation::FCorridor& Corridor : Layout.Corridors)
	{
		if (Corridor.CellList.Num() > 0)
		{
			const FVector Min = SRStation::WorldMin(SRStation::CellRect(Corridor.CellList[0]));
			const FVector Max = SRStation::WorldMax(SRStation::CellRect(Corridor.CellList[0]));
			SpawnBatteryPickup(FVector((Min.X + Max.X) * 0.5f, (Min.Y + Max.Y) * 0.5f, 40.0f));
			continue;
		}
		const FVector Min = SRStation::WorldMin(Corridor.Cells);
		const FVector Max = SRStation::WorldMax(Corridor.Cells);
		SpawnBatteryPickup(FVector((Min.X + Max.X) * 0.5f, (Min.Y + Max.Y) * 0.5f, 40.0f));
	}

	// Weapon bench and loot crates stand in clear floor spots away from cover and batteries.
	TArray<FVector> Taken;
	for (const SRStation::FRoom& Room : Layout.Rooms)
	{
		const FVector Min = SRStation::WorldMin(Room.Cells);
		const FVector Max = SRStation::WorldMax(Room.Cells);
		Taken.Add(FVector((Min.X + Max.X) * 0.5f + 200.0f, (Min.Y + Max.Y) * 0.5f + 150.0f, 40.0f));
	}
	auto PickFixtureSpot = [&Layout, &Taken](int32 RoomIndex) -> FVector
	{
		const SRStation::FRoom& Room = Layout.Rooms[RoomIndex];
		const FVector Min = SRStation::WorldMin(Room.Cells);
		const FVector Max = SRStation::WorldMax(Room.Cells);
		const FVector Center((Min.X + Max.X) * 0.5f, (Min.Y + Max.Y) * 0.5f, 0.0f);
		static const FVector Offsets[] = {
			FVector(0.0f, -360.0f, 0.0f), FVector(-360.0f, 0.0f, 0.0f),
			FVector(360.0f, 0.0f, 0.0f), FVector(0.0f, 360.0f, 0.0f),
			FVector(-320.0f, -320.0f, 0.0f), FVector(320.0f, -320.0f, 0.0f),
			FVector(-320.0f, 320.0f, 0.0f), FVector(320.0f, 320.0f, 0.0f)
		};
		for (const FVector& Offset : Offsets)
		{
			const FVector Spot = Center + Offset;
			if (Spot.X < Min.X + 220.0f || Spot.X > Max.X - 220.0f
				|| Spot.Y < Min.Y + 220.0f || Spot.Y > Max.Y - 220.0f)
			{
				continue;
			}
			bool bClear = true;
			for (const SRStation::FCoverPiece& Piece : Layout.Cover)
			{
				if (Piece.Room != RoomIndex)
				{
					continue;
				}
				if (FMath::Abs(Spot.X - Piece.Center.X) < Piece.Extent.X + 170.0f
					&& FMath::Abs(Spot.Y - Piece.Center.Y) < Piece.Extent.Y + 170.0f)
				{
					bClear = false;
					break;
				}
			}
			for (const FVector& Point : Taken)
			{
				if (FVector::DistSquared2D(Spot, Point) < FMath::Square(220.0f))
				{
					bClear = false;
					break;
				}
			}
			if (bClear)
			{
				Taken.Add(Spot);
				return Spot;
			}
		}
		const FVector Fallback = Center + FVector(-350.0f, 0.0f, 0.0f);
		Taken.Add(Fallback);
		return Fallback;
	};

	int32 BenchRoom = Layout.FindRoom(SRStation::ERoomRole::Armory);
	if (BenchRoom == INDEX_NONE)
	{
		BenchRoom = Layout.FindRoom(SRStation::ERoomRole::Barracks);
	}
	if (BenchRoom == INDEX_NONE)
	{
		BenchRoom = Layout.FindRoom(SRStation::ERoomRole::Cargo);
	}
	if (BenchRoom == INDEX_NONE)
	{
		BenchRoom = Layout.FindRoom(SRStation::ERoomRole::Bridge);
	}
	if (BenchRoom == INDEX_NONE && Layout.Rooms.Num() > 0)
	{
		BenchRoom = 0;
	}
	if (Layout.Rooms.IsValidIndex(BenchRoom))
	{
		SpawnWeaponBench(PickFixtureSpot(BenchRoom));
	}
	for (int32 RoomIndex = 0; RoomIndex < Layout.Rooms.Num(); ++RoomIndex)
	{
		const SRStation::ERoomRole RoomRole = Layout.Rooms[RoomIndex].Role;
		const TCHAR* Suffix = TEXT("Supply Crate");
		switch (RoomRole)
		{
		case SRStation::ERoomRole::Armory: Suffix = TEXT("Weapon Locker"); break;
		case SRStation::ERoomRole::Barracks: Suffix = TEXT("Locker"); break;
		case SRStation::ERoomRole::Cargo: Suffix = TEXT("Supply Crate"); break;
		case SRStation::ERoomRole::Medical: Suffix = TEXT("Medical Crate"); break;
		case SRStation::ERoomRole::Engineering: Suffix = TEXT("Tool Crate"); break;
		default: break;
		}
		const FString Label = FString::Printf(TEXT("%s %s"), SRStation::RoleName(RoomRole), Suffix);
		SpawnLootCrate(PickFixtureSpot(RoomIndex), LootCrates.Num(), Label);
	}

	AddAlienDamagePass(Layout);
	AddVisualCorridorPass(Layout);
	AddKitReviewPass();
	AddVisualRoomPass(Layout);
	AddVisualCargoBayPass(Layout);

	// Clients do not build the layout themselves. Send the collision geometry so the floor,
	// walls, ceilings and cover exist on every copy and a client cannot fall through the map.
	GeometrySnapshot.Seed = BuiltSeed;
	GeometrySnapshot.Rooms = RoomCount;
	GeometrySnapshot.Corridors = CorridorCount;
	GeometrySnapshot.bCorporate = bCorporate;
	GeometrySnapshot.Parts.Reset(BuiltParts.Num());
	for (const SRStation::FPart& Record : BuiltParts)
	{
		FSRStationPartSnapshot& SnapshotPart = GeometrySnapshot.Parts.AddDefaulted_GetRef();
		SnapshotPart.Center = (Record.Box.Min + Record.Box.Max) * 0.5f;
		SnapshotPart.Extent = (Record.Box.Max - Record.Box.Min) * 0.5f;
		SnapshotPart.bWall = Record.bWall;
		SnapshotPart.bCover = Record.bCover;
	}
	ForceNetUpdate();
}
