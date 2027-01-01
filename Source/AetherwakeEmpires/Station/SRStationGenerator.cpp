#include "Station/SRStationGenerator.h"

#include "Components/StaticMeshComponent.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/MeshComponent.h"
#include "Components/BoxComponent.h"
#include "Components/PointLightComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/PointLight.h"
#include "Components/PointLightComponent.h"
#include "GameFramework/GameStateBase.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "Materials/MaterialInterface.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "NavMesh/NavMeshBoundsVolume.h"
#include "NavMesh/RecastNavMesh.h"
#include "NavigationSystem.h"
#include "Station/SRStationLayout.h"
#include "Sector/SRSectorState.h"
#include "Game/SRBatteryPickup.h"
#include "Station/SRLootCrate.h"
#include "Station/SRStationObjective.h"
#include "Station/SRWeaponBench.h"
#include "Game/SRGameMode.h"
#include "Station/SRStationAudioComponent.h"
#include "Cover/SRCoverActor.h"
#include "AetherwakeEmpires.h"
#include "Net/UnrealNetwork.h"
#include "UObject/ConstructorHelpers.h"

namespace
{
	// Reactor fit from the ReactorFit scan (Saved/ReactorFitScanReport.txt): Biome_Reactor
	// inside the empty 800 x 800 x 400 reactor room shell. The best fit is uniform scale 1.00
	// at offset (+40, -40, 0) cm from the shell centre: 8 cm under the wall top and 217 cm to
	// the nearest shell wall. At that scale the reactor bounds are 246.4 x 286.0 x 392.0 cm.
	constexpr float ReactorRoomScale = 1.00f;
	constexpr float ReactorRoomOffsetX = 40.0f;
	constexpr float ReactorRoomOffsetY = -40.0f;
	constexpr float ReactorRoomOffsetZ = 0.0f;
	constexpr float ReactorHalfSizeX = 123.2f;
	constexpr float ReactorHalfSizeY = 143.0f;

	/** Clear floor spot for the weapon bench or a loot crate in a room. The pick is added to Taken. */
	FVector PickRoomFixtureSpot(const SRStation::FLayout& Layout, int32 RoomIndex, TArray<FVector>& Taken)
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
	}

	/** Pick a clear floor spot for the room objective, away from cover, doors and fixtures. */
	FVector PickStationObjectiveSpot(const SRStation::FLayout& Layout, int32 RoomIndex, TArray<FVector>& Taken)
	{
		const SRStation::FRoom& Room = Layout.Rooms[RoomIndex];
		const FVector Min = SRStation::WorldMin(Room.Cells);
		const FVector Max = SRStation::WorldMax(Room.Cells);
		const FVector Center((Min.X + Max.X) * 0.5f, (Min.Y + Max.Y) * 0.5f, 0.0f);
		static const float Fractions[] = { 0.50f, 0.28f, 0.72f, 0.16f, 0.84f };
		for (const float FY : Fractions)
		{
			for (const float FX : Fractions)
			{
				const FVector Spot(
					FMath::Lerp(Min.X + 180.0f, Max.X - 180.0f, FX),
					FMath::Lerp(Min.Y + 180.0f, Max.Y - 180.0f, FY),
					0.0f);
				if (Room.Role == SRStation::ERoomRole::Cargo || Room.Role == SRStation::ERoomRole::Reactor)
				{
					// Keep clear of the cargo bay shell and reactor model in the room centre.
					if (FMath::Abs(Spot.X - Center.X) < 520.0f && FMath::Abs(Spot.Y - Center.Y) < 520.0f)
					{
						continue;
					}
				}
				bool bClear = true;
				for (const SRStation::FCoverPiece& Piece : Layout.Cover)
				{
					if (Piece.Room != RoomIndex)
					{
						continue;
					}
					if (FMath::Abs(Spot.X - Piece.Center.X) < Piece.Extent.X + 150.0f
						&& FMath::Abs(Spot.Y - Piece.Center.Y) < Piece.Extent.Y + 150.0f)
					{
						bClear = false;
						break;
					}
				}
				for (int32 DoorIndex = 0; bClear && DoorIndex < Room.Doors.Num(); ++DoorIndex)
				{
					const SRStation::FGridRect& Door = Room.Doors[DoorIndex];
					const FVector DoorMin = SRStation::WorldMin(Door);
					const FVector DoorMax = SRStation::WorldMax(Door);
					const FVector DoorCenter((DoorMin.X + DoorMax.X) * 0.5f, (DoorMin.Y + DoorMax.Y) * 0.5f, 0.0f);
					if (FVector::DistSquared2D(Spot, DoorCenter) < FMath::Square(220.0f))
					{
						bClear = false;
					}
				}
				for (int32 Other = 0; bClear && Other < Taken.Num(); ++Other)
				{
					if (FVector::DistSquared2D(Spot, Taken[Other]) < FMath::Square(210.0f))
					{
						bClear = false;
					}
				}
				if (bClear)
				{
					Taken.Add(Spot);
					return Spot;
				}
			}
		}
		const FVector Fallback(
			FMath::Clamp(Center.X - 240.0f, Min.X + 150.0f, Max.X - 150.0f),
			FMath::Clamp(Center.Y, Min.Y + 150.0f, Max.Y - 150.0f), 0.0f);
		Taken.Add(Fallback);
		return Fallback;
	}

	/** Room that gets the weapon bench: Armory, else Barracks, else Cargo, else Bridge, else room 0. */
	int32 PickBenchRoom(const SRStation::FLayout& Layout)
	{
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
		return BenchRoom;
	}

	/**
	 * Floor spots taken by room batteries, the weapon bench and one loot crate per room, in the
	 * order the host spawns them. The station props pass keeps clear of these spots, so the host
	 * and the client visual rebuild must build the same list from the layout.
	 */
	struct FStationFixtureSpots
	{
		TArray<FVector> Taken;
		int32 BenchRoom = INDEX_NONE;
		FVector BenchSpot = FVector::ZeroVector;
		TArray<FVector> CrateSpots;
		TArray<FVector> ObjectiveSpots;
	};

	FStationFixtureSpots BuildStationFixtureSpots(const SRStation::FLayout& Layout)
	{
		FStationFixtureSpots Spots;
		Spots.Taken.Reserve(Layout.Rooms.Num() * 2 + 1);
		for (const SRStation::FRoom& Room : Layout.Rooms)
		{
			const FVector Min = SRStation::WorldMin(Room.Cells);
			const FVector Max = SRStation::WorldMax(Room.Cells);
			Spots.Taken.Add(FVector((Min.X + Max.X) * 0.5f + 200.0f, (Min.Y + Max.Y) * 0.5f + 150.0f, 40.0f));
		}
		Spots.BenchRoom = PickBenchRoom(Layout);
		if (Layout.Rooms.IsValidIndex(Spots.BenchRoom))
		{
			Spots.BenchSpot = PickRoomFixtureSpot(Layout, Spots.BenchRoom, Spots.Taken);
		}
		for (int32 RoomIndex = 0; RoomIndex < Layout.Rooms.Num(); ++RoomIndex)
		{
			Spots.CrateSpots.Add(PickRoomFixtureSpot(Layout, RoomIndex, Spots.Taken));
		}
		// Reserve one objective spot per room on both host and client, so the prop pass stays
		// deterministic even when objectives only spawn for an active sector mission.
		for (int32 RoomIndex = 0; RoomIndex < Layout.Rooms.Num(); ++RoomIndex)
		{
			Spots.ObjectiveSpots.Add(PickStationObjectiveSpot(Layout, RoomIndex, Spots.Taken));
		}
		return Spots;
	}
}

ASRStationGenerator::ASRStationGenerator()
{
	PrimaryActorTick.bCanEverTick = true;
	bReplicates = true;
	bAlwaysRelevant = true;

	Root = CreateDefaultSubobject<USceneComponent>(TEXT("Root"));
	RootComponent = Root;

	StationAudio = CreateDefaultSubobject<USRStationAudioComponent>(TEXT("StationAudio"));

	static ConstructorHelpers::FObjectFinder<UStaticMesh> Cube(TEXT("/Engine/BasicShapes/Cube.Cube"));
	if (Cube.Succeeded())
	{
		CubeMesh = Cube.Object;
	}
	// Station kit, biome and prop meshes are soft references only. Setting a soft path does not
	// load the asset, so the class default object does not load or lock those packages when the
	// editor starts. LoadStationMeshes loads them on demand when a station is built or rebuilt.
	SoftCorridorStraight = FSoftObjectPath(TEXT("/Game/Environment/StationKit/SM_Env_Station_CorridorStraight.SM_Env_Station_CorridorStraight"));
	SoftCorridorCorner = FSoftObjectPath(TEXT("/Game/Environment/StationKit/SM_Env_Station_CorridorCorner.SM_Env_Station_CorridorCorner"));
	SoftJunctionT = FSoftObjectPath(TEXT("/Game/Environment/StationKit/SM_Env_Station_JunctionT.SM_Env_Station_JunctionT"));
	SoftJunctionCross = FSoftObjectPath(TEXT("/Game/Environment/StationKit/SM_Env_Station_JunctionCross.SM_Env_Station_JunctionCross"));
	SoftAirlock = FSoftObjectPath(TEXT("/Game/Environment/StationKit/SM_Env_Station_Airlock.SM_Env_Station_Airlock"));
	SoftAirlockDoor = FSoftObjectPath(TEXT("/Game/Environment/StationKit/SM_Env_Station_AirlockDoor.SM_Env_Station_AirlockDoor"));
	SoftCargoBay = FSoftObjectPath(TEXT("/Game/Environment/StationKit/SM_Env_Station_CargoBay.SM_Env_Station_CargoBay"));
	SoftReactor = FSoftObjectPath(TEXT("/Game/Environment/StationBiomes/SM_Env_Biome_Reactor.SM_Env_Biome_Reactor"));
	SoftFloorPanel = FSoftObjectPath(TEXT("/Game/Environment/StationKit/SM_Env_Station_FloorPanel.SM_Env_Station_FloorPanel"));
	SoftCeilingPanel = FSoftObjectPath(TEXT("/Game/Environment/StationKit/SM_Env_Station_CeilingPanel.SM_Env_Station_CeilingPanel"));
	SoftWallBulkhead = FSoftObjectPath(TEXT("/Game/Environment/StationKit/SM_Env_Station_WallBulkhead.SM_Env_Station_WallBulkhead"));
	SoftWallDoorFrame = FSoftObjectPath(TEXT("/Game/Environment/StationKit/SM_Env_Station_WallDoorFrame.SM_Env_Station_WallDoorFrame"));
	SoftPropLocker = FSoftObjectPath(TEXT("/Game/Environment/Props/SM_Env_Prop_Locker.SM_Env_Prop_Locker"));
	SoftPropCrate = FSoftObjectPath(TEXT("/Game/Environment/Props/SM_Env_Prop_Crate.SM_Env_Prop_Crate"));
	SoftPropCargoContainer = FSoftObjectPath(TEXT("/Game/Environment/Props/SM_Env_Prop_CargoContainer.SM_Env_Prop_CargoContainer"));
	SoftPropTerminal = FSoftObjectPath(TEXT("/Game/Environment/Props/SM_Env_Prop_Terminal.SM_Env_Prop_Terminal"));
	SoftPropConsoleDesk = FSoftObjectPath(TEXT("/Game/Environment/Props/SM_Env_Prop_ConsoleDesk.SM_Env_Prop_ConsoleDesk"));
	SoftPropTable = FSoftObjectPath(TEXT("/Game/Environment/Props/SM_Env_Prop_Table.SM_Env_Prop_Table"));
	SoftPropChair = FSoftObjectPath(TEXT("/Game/Environment/Props/SM_Env_Prop_Chair.SM_Env_Prop_Chair"));
	SoftPropWorkbench = FSoftObjectPath(TEXT("/Game/Environment/Props/SM_Env_Prop_Workbench.SM_Env_Prop_Workbench"));
	SoftPropShelf = FSoftObjectPath(TEXT("/Game/Environment/Props/SM_Env_Prop_Shelf.SM_Env_Prop_Shelf"));
	SoftPropBunk = FSoftObjectPath(TEXT("/Game/Environment/Props/SM_Env_Prop_Bunk.SM_Env_Prop_Bunk"));
	SoftPropMedCabinet = FSoftObjectPath(TEXT("/Game/Environment/Props/SM_Env_Prop_MedCabinet.SM_Env_Prop_MedCabinet"));
	SoftPropGalleyCounter = FSoftObjectPath(TEXT("/Game/Environment/Props/SM_Env_Prop_GalleyCounter.SM_Env_Prop_GalleyCounter"));
	SoftPropServerRack = FSoftObjectPath(TEXT("/Game/Environment/Props/SM_Env_Prop_ServerRack.SM_Env_Prop_ServerRack"));
	SoftPropBarrel = FSoftObjectPath(TEXT("/Game/Environment/Props/SM_Env_Prop_Barrel.SM_Env_Prop_Barrel"));
	SoftPropAmmoCrate = FSoftObjectPath(TEXT("/Game/Environment/Props/SM_Env_Prop_AmmoCrate.SM_Env_Prop_AmmoCrate"));
	SoftPropMedkit = FSoftObjectPath(TEXT("/Game/Environment/Props/SM_Env_Prop_Medkit.SM_Env_Prop_Medkit"));
	SoftPropFloorLamp = FSoftObjectPath(TEXT("/Game/Environment/Props/SM_Env_Prop_FloorLamp.SM_Env_Prop_FloorLamp"));
	SoftPropPipeBundle = FSoftObjectPath(TEXT("/Game/Environment/Props/SM_Env_Prop_PipeBundle.SM_Env_Prop_PipeBundle"));
	SoftPropWallTerminal = FSoftObjectPath(TEXT("/Game/Environment/Props/SM_Env_Prop_WallTerminal.SM_Env_Prop_WallTerminal"));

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
	static ConstructorHelpers::FObjectFinder<UMaterialInterface> GritBase(
		TEXT("/Game/Materials/M_SR_Surface.M_SR_Surface"));
	if (GritBase.Succeeded())
	{
		GritBaseMaterial = GritBase.Object;
	}
}

void ASRStationGenerator::LoadStationMeshes()
{
	// Resolve the soft references on demand. A mesh is loaded once; the hard mesh member then
	// keeps it for the build code.
	auto Resolve = [](TObjectPtr<UStaticMesh>& Mesh, const TSoftObjectPtr<UStaticMesh>& Soft)
	{
		if (!Mesh)
		{
			Mesh = Soft.LoadSynchronous();
		}
	};
	Resolve(VisualCorridorMesh, SoftCorridorStraight);
	Resolve(VisualCornerMesh, SoftCorridorCorner);
	Resolve(VisualTeeMesh, SoftJunctionT);
	Resolve(VisualCrossMesh, SoftJunctionCross);
	Resolve(VisualAirlockMesh, SoftAirlock);
	Resolve(VisualAirlockDoorMesh, SoftAirlockDoor);
	Resolve(VisualCargoBayMesh, SoftCargoBay);
	Resolve(VisualReactorMesh, SoftReactor);
	Resolve(VisualFloorPanelMesh, SoftFloorPanel);
	Resolve(VisualCeilingPanelMesh, SoftCeilingPanel);
	Resolve(VisualWallPanelMesh, SoftWallBulkhead);
	Resolve(VisualDoorFrameMesh, SoftWallDoorFrame);
	Resolve(PropLockerMesh, SoftPropLocker);
	Resolve(PropCrateMesh, SoftPropCrate);
	Resolve(PropCargoContainerMesh, SoftPropCargoContainer);
	Resolve(PropTerminalMesh, SoftPropTerminal);
	Resolve(PropConsoleDeskMesh, SoftPropConsoleDesk);
	Resolve(PropTableMesh, SoftPropTable);
	Resolve(PropChairMesh, SoftPropChair);
	Resolve(PropWorkbenchMesh, SoftPropWorkbench);
	Resolve(PropShelfMesh, SoftPropShelf);
	Resolve(PropBunkMesh, SoftPropBunk);
	Resolve(PropMedCabinetMesh, SoftPropMedCabinet);
	Resolve(PropGalleyCounterMesh, SoftPropGalleyCounter);
	Resolve(PropServerRackMesh, SoftPropServerRack);
	Resolve(PropBarrelMesh, SoftPropBarrel);
	Resolve(PropAmmoCrateMesh, SoftPropAmmoCrate);
	Resolve(PropMedkitMesh, SoftPropMedkit);
	Resolve(PropFloorLampMesh, SoftPropFloorLamp);
	Resolve(PropPipeBundleMesh, SoftPropPipeBundle);
	Resolve(PropWallTerminalMesh, SoftPropWallTerminal);
}

void ASRStationGenerator::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);
	DOREPLIFETIME(ASRStationGenerator, GeometrySnapshot);
	DOREPLIFETIME(ASRStationGenerator, AirlockDoorAlphas);
}

void ASRStationGenerator::BeginPlay()
{
	Super::BeginPlay();
	LoadStationMeshes();

	if (bBuildOnBeginPlay && HasAuthority())
	{
		if (SRSector::IsMissionMap(GetWorld()))
		{
			const FSRSectorRuntimeState& SectorState = FSRSectorRuntimeState::Get();
			if (SectorState.QuestStatus == ESRSectorQuestStatus::Active)
			{
				if (const FSRSectorStationDefinition* Station = SRSector::FindStation(SectorState.ActiveStationId))
				{
					Seed = Station->Seed;
					bCorporate = Station->bCorporate;
				}
			}
		}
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

void ASRStationGenerator::OnRep_AirlockDoorAlphas()
{
	for (int32 Index = 0; Index < AirlockDoors.Num(); ++Index)
	{
		if (AirlockDoors[Index] && AirlockDoorClosedLocations.IsValidIndex(Index)
			&& AirlockDoorAlphas.IsValidIndex(Index))
		{
			ApplyAirlockDoorPose(AirlockDoors[Index], AirlockDoorClosedLocations[Index], AirlockDoorAlphas[Index]);
		}
	}
}

void ASRStationGenerator::MulticastPlayAirlockDoorCue_Implementation(ESRStationSoundEvent Event)
{
	if (StationAudio)
	{
		StationAudio->PlayEvent(Event);
	}
}

void ASRStationGenerator::RebuildPartsFromGeometrySnapshot()
{
	LoadStationMeshes();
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
	bCorporate = GeometrySnapshot.bCorporate;
	RebuildLightsFromGeometrySnapshot();
	RebuildVisualPassesFromSeed();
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
		else
		{
			// Derelict collision boxes show through the kit at the floor and at door
			// openings. A part with no material falls back to the engine grid material,
			// which reads as a clean surface under the coloured lamps, so give every
			// derelict part the rusty grime material for its role.
			const int32 SurfaceIndex = SnapshotPart.bCover ? 3
				: (SnapshotPart.bWall ? 2 : (SnapshotPart.Center.Z < 0.0f ? 0 : 1));
			if (UMaterialInstanceDynamic* RustySurface = GetDerelictSurfaceTint(SurfaceIndex))
			{
				Part->SetMaterial(0, RustySurface);
			}
			Part->ComponentTags.Add(TEXT("RustySurface"));
			static const FName RustyTags[] = {
				FName(TEXT("RustyFloor")), FName(TEXT("RustyCeiling")),
				FName(TEXT("RustyWall")), FName(TEXT("RustyCover"))
			};
			Part->ComponentTags.Add(RustyTags[SurfaceIndex]);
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
	// Rebuild the blast doors at their replicated closed positions and pose them from the
	// replicated open fraction. The host keeps the door state and all audio cues.
	const TArray<float> CurrentAlphas = AirlockDoorAlphas;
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
	for (const FSRStationAirlockDoorSnapshot& SnapshotDoor : GeometrySnapshot.AirlockDoors)
	{
		if (UStaticMeshComponent* Door = SpawnAirlockDoor(SnapshotDoor.BaseLocation, SnapshotDoor.Yaw, false))
		{
			const int32 DoorIndex = AirlockDoors.Num();
			const float Alpha = CurrentAlphas.IsValidIndex(DoorIndex) ? CurrentAlphas[DoorIndex] : 0.0f;
			AirlockDoors.Add(Door);
			AirlockDoorClosedLocations.Add(SnapshotDoor.BaseLocation);
			AirlockDoorAlphas.Add(Alpha);
			ApplyAirlockDoorPose(Door, SnapshotDoor.BaseLocation, Alpha);
		}
	}
	UE_LOG(LogAetherwakeEmpires, Warning,
		TEXT("[Station] client rebuilt %d collision parts from replicated geometry (seed %d, %d rooms, %d corridors), %d blast doors."),
		Parts.Num(), BuiltSeed, RoomCount, CorridorCount, AirlockDoors.Num());
}

void ASRStationGenerator::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	UpdateAirlockDoors(DeltaSeconds);
	if (bCorporate || FlickerLights.Num() == 0 || !GetWorld())
	{
		return;
	}
	// Flicker on the synced server clock on both copies. On the host the server world time equals
	// the local world time; on a client the game state carries the server time, so the rebuilt
	// station shows the same flicker as the host at the same server time.
	float Time = GetWorld()->GetTimeSeconds();
	if (const AGameStateBase* GameState = GetWorld()->GetGameState<AGameStateBase>())
	{
		Time = static_cast<float>(GameState->GetServerWorldTimeSeconds());
	}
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
	for (UStaticMeshComponent* VisualPart : VisualReactorMeshes)
	{
		if (VisualPart)
		{
			VisualPart->DestroyComponent();
		}
	}
	VisualReactorMeshes.Reset();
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
	for (UStaticMeshComponent* BloodPart : BloodSplats)
	{
		if (BloodPart)
		{
			BloodPart->DestroyComponent();
		}
	}
	BloodSplats.Reset();
	for (UStaticMeshComponent* GrimePart : GrimeMeshes)
	{
		if (GrimePart)
		{
			GrimePart->DestroyComponent();
		}
	}
	GrimeMeshes.Reset();
	for (UStaticMeshComponent* PropPart : StationPropMeshes)
	{
		if (PropPart)
		{
			PropPart->DestroyComponent();
		}
	}
	StationPropMeshes.Reset();
	SurfaceTintMaterials.Reset();
	DamageTintMaterials.Reset();
	DerelictSurfaceTintMaterials.Reset();
	GrimeTintMaterials.Reset();
	BloodTintMaterials.Reset();
	GrimeKitMaterials.Reset();
	GrimeKitSources.Reset();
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
	for (ASRStationObjective* Objective : StationObjectives)
	{
		if (Objective)
		{
			Objective->Destroy();
		}
	}
	StationObjectives.Reset();
	for (ASRCoverActor* CoverActor : CoverActors)
	{
		if (CoverActor)
		{
			CoverActor->Destroy();
		}
	}
	CoverActors.Reset();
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
	else
	{
		// Derelict collision boxes show through the kit at the floor and at door
		// openings. Give every derelict part the rusty grime material for its role
		// instead of the engine grid material.
		const int32 SurfaceIndex = bCover ? 3 : (bWall ? 2 : (Center.Z < 0.0f ? 0 : 1));
		if (UMaterialInstanceDynamic* RustySurface = GetDerelictSurfaceTint(SurfaceIndex))
		{
			Part->SetMaterial(0, RustySurface);
		}
		Part->ComponentTags.Add(TEXT("RustySurface"));
		static const FName RustyTags[] = {
			FName(TEXT("RustyFloor")), FName(TEXT("RustyCeiling")),
			FName(TEXT("RustyWall")), FName(TEXT("RustyCover"))
		};
		Part->ComponentTags.Add(RustyTags[SurfaceIndex]);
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
		else
		{
			ApplyDerelictKitSurface(VisualPart, 3, FName(TEXT("GrimeCorridorKit")));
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
		// Only the host makes the live blast door. A client makes its live doors from the
		// replicated door snapshot, so the visual pass must not add a second door there.
		if (Mesh == VisualAirlockMesh && VisualAirlockDoorMesh && HasAuthority())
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
	else
	{
		ApplyDerelictKitSurface(Door, 3, FName(TEXT("GrimeCorridorKit")));
	}
	if (bReview)
	{
		Door->SetCollisionProfileName(TEXT("NoCollision"));
		Door->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	}
	else
	{
		// The live blast door blocks pawns, projectiles and aim traces while closed.
		// Its collision turns off when it is fully raised.
		Door->SetCollisionEnabled(ECollisionEnabled::QueryAndPhysics);
		Door->SetCollisionObjectType(ECC_WorldStatic);
		Door->SetCollisionResponseToAllChannels(ECR_Ignore);
		Door->SetCollisionResponseToChannel(ECC_Pawn, ECR_Block);
		Door->SetCollisionResponseToChannel(ECC_WorldDynamic, ECR_Block);
		Door->SetCollisionResponseToChannel(ECC_Visibility, ECR_Block);
	}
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
	if (Door->ComponentTags.Contains(FName(TEXT("AirlockBlastDoor"))))
	{
		const bool bOpen = Alpha >= 0.99f;
		const bool bHasCollision = Door->GetCollisionEnabled() != ECollisionEnabled::NoCollision;
		if (bOpen && bHasCollision)
		{
			Door->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		}
		else if (!bOpen && !bHasCollision)
		{
			Door->SetCollisionResponseToAllChannels(ECR_Ignore);
			Door->SetCollisionResponseToChannel(ECC_Pawn, ECR_Block);
			Door->SetCollisionResponseToChannel(ECC_WorldDynamic, ECR_Block);
			Door->SetCollisionResponseToChannel(ECC_Visibility, ECR_Block);
			Door->SetCollisionEnabled(ECollisionEnabled::QueryAndPhysics);
		}
	}
	Door->SetWorldLocation(BaseLocation + FVector(0.0f, 0.0f, AirlockDoorSlideCm * Alpha));
}

float ASRStationGenerator::GetAirlockDoorOpenAlpha(int32 Index) const
{
	return AirlockDoorAlphas.IsValidIndex(Index) ? AirlockDoorAlphas[Index] : 0.0f;
}

void ASRStationGenerator::UpdateAirlockDoors(float DeltaSeconds)
{
	if (AirlockDoors.Num() == 0 || !HasAuthority())
	{
		return;
	}
	UWorld* World = GetWorld();
	if (!World)
	{
		return;
	}
	// Check every player pawn, not only the first one: the host's local Marine and each
	// co-op client's Marine copy on the server can open a door.
	TArray<APawn*, TInlineAllocator<4>> Pawns;
	for (FConstPlayerControllerIterator It = World->GetPlayerControllerIterator(); It; ++It)
	{
		const APlayerController* PC = It->Get();
		if (APawn* Pawn = PC ? PC->GetPawn() : nullptr)
		{
			Pawns.Add(Pawn);
		}
	}
	const float Step = AirlockDoorSpeedAlpha * DeltaSeconds;
	for (int32 Index = 0; Index < AirlockDoors.Num(); ++Index)
	{
		UStaticMeshComponent* Door = AirlockDoors[Index];
		if (!Door || !AirlockDoorClosedLocations.IsValidIndex(Index) || !AirlockDoorAlphas.IsValidIndex(Index))
		{
			continue;
		}
		const FVector& Base = AirlockDoorClosedLocations[Index];
		bool bNear = false;
		for (const APawn* Pawn : Pawns)
		{
			if (Pawn && FVector::Dist2D(Pawn->GetActorLocation(), Base) <= AirlockDoorOpenDistanceCm)
			{
				bNear = true;
				break;
			}
		}
		const float Target = bNear ? 1.0f : 0.0f;
		float& Alpha = AirlockDoorAlphas[Index];
		if (Target > 0.5f && Alpha <= 0.0f)
		{
			MulticastPlayAirlockDoorCue(ESRStationSoundEvent::AirlockDoorOpen);
		}
		else if (Target < 0.5f && Alpha >= 1.0f)
		{
			MulticastPlayAirlockDoorCue(ESRStationSoundEvent::AirlockDoorClose);
		}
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
		else
		{
			ApplyDerelictKitSurface(ReviewPart, 2, FName(TEXT("GrimeKitReview")));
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
	// Floor panels are drawn in corporate rooms only. On a derelict deck the flat collision floor
	// is the visible floor, so the 500 cm floor tiles are left out and no tile grid shows.
	const bool bDrawFloorPanels = bCorporate;
	if (!VisualCeilingPanelMesh || !VisualWallPanelMesh || !VisualDoorFrameMesh
		|| (bDrawFloorPanels && !VisualFloorPanelMesh))
	{
		UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[Station] room visual panels are missing; visual room pass skipped."));
		return;
	}

	// One instanced component per panel mesh keeps the room shell at four visual
	// components instead of one component for every 500 cm tile.
	auto CreatePanelGroup = [this](UStaticMesh* Mesh, const FName& PanelTag, int32 SurfaceRole) -> UInstancedStaticMeshComponent*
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
		else
		{
			ApplyDerelictKitSurface(Group, SurfaceRole, FName(TEXT("GrimeRoomKit")));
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

	UInstancedStaticMeshComponent* FloorPanels = bDrawFloorPanels
		? CreatePanelGroup(VisualFloorPanelMesh.Get(), FName(TEXT("RoomPanelFloor")), 0)
		: nullptr;
	UInstancedStaticMeshComponent* CeilingPanels = CreatePanelGroup(
		VisualCeilingPanelMesh.Get(), FName(TEXT("RoomPanelCeiling")), 1);
	UInstancedStaticMeshComponent* WallPanels = CreatePanelGroup(
		VisualWallPanelMesh.Get(), FName(TEXT("RoomPanelWall")), 2);
	UInstancedStaticMeshComponent* DoorPanels = CreatePanelGroup(
		VisualDoorFrameMesh.Get(), FName(TEXT("RoomPanelDoorFrame")), 2);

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
		else
		{
			ApplyDerelictKitSurface(CargoPart, 4, FName(TEXT("GrimeCargoBayKit")));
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

void ASRStationGenerator::AddVisualReactorPass(const SRStation::FLayout& Layout)
{
	if (!bVisualReactorPass)
	{
		return;
	}
	if (!VisualReactorMesh)
	{
		UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[Station] reactor mesh is missing; reactor pass skipped."));
		return;
	}
	for (const SRStation::FRoom& Room : Layout.Rooms)
	{
		if (Room.Role != SRStation::ERoomRole::Reactor)
		{
			continue;
		}
		const float MinX = SRStation::CellToWorld(Room.Cells.Min.X);
		const float MaxX = SRStation::CellToWorld(Room.Cells.Max.X + 1);
		const float MinY = SRStation::CellToWorld(Room.Cells.Min.Y);
		const float MaxY = SRStation::CellToWorld(Room.Cells.Max.Y + 1);
		const FVector Center((MinX + MaxX) * 0.5f, (MinY + MaxY) * 0.5f, 0.0f);
		const FVector Spot =
			Center + FVector(ReactorRoomOffsetX, ReactorRoomOffsetY, ReactorRoomOffsetZ);

		UStaticMeshComponent* ReactorPart = NewObject<UStaticMeshComponent>(this);
		if (!ReactorPart)
		{
			continue;
		}
		ReactorPart->SetupAttachment(Root);
		ReactorPart->SetStaticMesh(VisualReactorMesh);
		ReactorPart->SetCollisionProfileName(TEXT("BlockAll"));
		ReactorPart->SetCollisionEnabled(ECollisionEnabled::QueryAndPhysics);
		ReactorPart->SetGenerateOverlapEvents(false);
		ReactorPart->SetCanEverAffectNavigation(true);
		ReactorPart->ComponentTags.Add(FName(TEXT("VisualReactor")));
		ReactorPart->RegisterComponent();
		ReactorPart->SetWorldLocationAndRotation(
			GetActorTransform().TransformPosition(Spot),
			GetActorRotation());
		ReactorPart->SetWorldScale3D(FVector(ReactorRoomScale));
		VisualReactorMeshes.Add(ReactorPart);
	}
}

FString ASRStationGenerator::GetVisualSignature() const
{
	const FTransform ToActor = GetActorTransform().Inverse();
	uint32 Hash = 2166136261u;
	auto MixLocation = [&Hash, &ToActor](const FVector& WorldLocation)
	{
		const FVector Local = ToActor.TransformPosition(WorldLocation);
		// Round to whole centimetres so tiny floating point noise cannot change the hash.
		const int32 X = FMath::RoundToInt(Local.X);
		const int32 Y = FMath::RoundToInt(Local.Y);
		const int32 Z = FMath::RoundToInt(Local.Z);
		uint32 Value = static_cast<uint32>(X) * 73856093u;
		Value ^= static_cast<uint32>(Y) * 19349663u;
		Value ^= static_cast<uint32>(Z) * 83492791u;
		Hash = (Hash ^ Value) * 16777619u;
	};
	int32 CorridorParts = 0;
	int32 RoomInstances = 0;
	int32 CargoParts = 0;
	int32 ReactorParts = 0;
	int32 DamageParts = 0;
	for (const UStaticMeshComponent* Part : VisualCorridorMeshes)
	{
		if (Part)
		{
			++CorridorParts;
			MixLocation(Part->GetComponentLocation());
		}
	}
	for (const UInstancedStaticMeshComponent* Group : VisualRoomMeshes)
	{
		if (!Group)
		{
			continue;
		}
		const int32 InstanceCount = Group->GetInstanceCount();
		for (int32 Index = 0; Index < InstanceCount; ++Index)
		{
			FTransform Instance;
			if (Group->GetInstanceTransform(Index, Instance, true))
			{
				++RoomInstances;
				MixLocation(Instance.GetLocation());
			}
		}
	}
	for (const UStaticMeshComponent* Part : VisualCargoBayMeshes)
	{
		if (Part)
		{
			++CargoParts;
			MixLocation(Part->GetComponentLocation());
		}
	}
	for (const UStaticMeshComponent* Part : VisualReactorMeshes)
	{
		if (Part)
		{
			++ReactorParts;
			MixLocation(Part->GetComponentLocation());
		}
	}
	for (const UStaticMeshComponent* Part : DamageMeshes)
	{
		if (Part)
		{
			++DamageParts;
			MixLocation(Part->GetComponentLocation());
		}
	}
	int32 PropParts = 0;
	int32 BloodParts = 0;
	int32 GrimeParts = 0;
	for (const UStaticMeshComponent* Part : StationPropMeshes)
	{
		if (Part)
		{
			++PropParts;
			MixLocation(Part->GetComponentLocation());
		}
	}
	for (const UStaticMeshComponent* Part : BloodSplats)
	{
		if (Part)
		{
			++BloodParts;
			MixLocation(Part->GetComponentLocation());
		}
	}
	for (const UStaticMeshComponent* Part : GrimeMeshes)
	{
		if (Part)
		{
			++GrimeParts;
			MixLocation(Part->GetComponentLocation());
		}
	}
	return FString::Printf(TEXT("corridor=%d room=%d cargo=%d reactor=%d damage=%d props=%d blood=%d grime=%d hash=%08X"),
		CorridorParts, RoomInstances, CargoParts, ReactorParts, DamageParts, PropParts, BloodParts, GrimeParts, Hash);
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

UMaterialInstanceDynamic* ASRStationGenerator::GetDerelictSurfaceTint(int32 Index)
{
	// Derelict surfaces are bare steel with rust spots, not solid rust: the steel colour
	// carries the surface and the rust noise lays patches over it (RustStrength 0.38).
	// The floor tint matches the room floor panels (GetGrimeKitMaterial role 0). The
	// collision floor top shows through the seams between the floor panels; a brighter
	// seam read as light tile grout lines that made the whole floor look like clean
	// tiles, so the seam is the same dark dirty steel as the panels.
	// The room wall collision boxes stand 1 cm in front of the 18 cm wall panels, so
	// their face is the visible room wall. The wall row matches the wall and door-frame
	// panels (GetGrimeKitMaterial role 2): warm dirty steel, matte, rust over most of
	// the surface, so the room walls read dirty and not pale steel.
	static const FLinearColor SurfaceColors[] = {
		FLinearColor(0.06f, 0.057f, 0.055f),  // dark dirty steel floor
		FLinearColor(0.36f, 0.38f, 0.41f),  // steel ceiling
		FLinearColor(0.13f, 0.115f, 0.095f), // dirty rusty wall
		FLinearColor(0.34f, 0.36f, 0.38f)   // steel cover
	};
	// The floor row follows the floor panels. The wall row follows the wall panels.
	// The ceiling keeps less rust and the brushed steel look. The cover row (index 3)
	// keeps its checked 0.38 rust value (SRStationCoverRecord.h
	// MatchesStationCoverTint). Rust is a plain dull brown with no self-glow and no
	// atlas detail.
	static const float SurfaceRustStrength[] = { 0.42f, 0.26f, 0.62f, 0.38f };
	static const float SurfaceWearStrength[] = { 0.70f, 0.45f, 0.62f, 1.0f };
	static const float SurfaceMetallic[] = { 0.20f, 0.72f, 0.22f, 0.65f };
	static const float SurfaceRoughness[] = { 0.78f, 0.50f, 0.78f, 0.55f };
	if (Index < 0 || Index >= UE_ARRAY_COUNT(SurfaceColors))
	{
		return nullptr;
	}
	if (!DerelictSurfaceTintMaterials.IsValidIndex(Index))
	{
		DerelictSurfaceTintMaterials.SetNumZeroed(UE_ARRAY_COUNT(SurfaceColors));
	}
	if (!DerelictSurfaceTintMaterials[Index])
	{
		// Ceiling, wall and cover are brushed steel (metallic 0.65, roughness 0.55); the
		// floor is matte (metallic 0.20, roughness 0.78), darker and with more rust so
		// the lamps above do not turn it into bright orange tiles.
		DerelictSurfaceTintMaterials[Index] = CreateGritMaterial(SurfaceColors[Index], 0.0f,
			SurfaceRustStrength[Index], SurfaceWearStrength[Index], SurfaceRoughness[Index], SurfaceMetallic[Index]);
		if (!DerelictSurfaceTintMaterials[Index] && TintBaseMaterial)
		{
			DerelictSurfaceTintMaterials[Index] = UMaterialInstanceDynamic::Create(TintBaseMaterial, this);
			if (DerelictSurfaceTintMaterials[Index])
			{
				DerelictSurfaceTintMaterials[Index]->SetVectorParameterValue(TEXT("Color"), SurfaceColors[Index]);
			}
		}
	}
	return DerelictSurfaceTintMaterials[Index];
}

UMaterialInstanceDynamic* ASRStationGenerator::GetGrimeTint(int32 Index)
{
	static const FLinearColor GrimeColors[] = {
		FLinearColor(0.62f, 0.24f, 0.045f), // rust orange-brown
		FLinearColor(0.34f, 0.11f, 0.025f), // dark rust
		FLinearColor(0.12f, 0.085f, 0.045f), // dark grime
		FLinearColor(0.035f, 0.028f, 0.02f), // oil stain
		FLinearColor(0.50f, 0.42f, 0.30f)   // pale dust
	};
	if (Index < 0 || Index >= UE_ARRAY_COUNT(GrimeColors))
	{
		return nullptr;
	}
	if (!GrimeTintMaterials.IsValidIndex(Index))
	{
		GrimeTintMaterials.SetNumZeroed(UE_ARRAY_COUNT(GrimeColors));
	}
	if (!GrimeTintMaterials[Index])
	{
		GrimeTintMaterials[Index] = CreateGritMaterial(GrimeColors[Index], 0.0f, 0.95f, 1.0f, 1.0f, 0.0f);
		if (!GrimeTintMaterials[Index] && TintBaseMaterial)
		{
			GrimeTintMaterials[Index] = UMaterialInstanceDynamic::Create(TintBaseMaterial, this);
			if (GrimeTintMaterials[Index])
			{
				GrimeTintMaterials[Index]->SetVectorParameterValue(TEXT("Color"), GrimeColors[Index]);
			}
		}
	}
	return GrimeTintMaterials[Index];
}

UMaterialInstanceDynamic* ASRStationGenerator::CreateGritMaterial(const FLinearColor& BaseColor, float TextureStrength,
	float RustStrength, float WearStrength, float Roughness, float Metallic, UMaterialInterface* SourceMaterial)
{
	// Derive the surface from the source material when one is given, so the kit
	// atlas texture and its slot setup carry into the grime material.
	UMaterialInterface* BaseMaterial = SourceMaterial ? SourceMaterial : GritBaseMaterial.Get();
	if (!BaseMaterial)
	{
		return nullptr;
	}
	UMaterialInstanceDynamic* Mid = UMaterialInstanceDynamic::Create(BaseMaterial, this);
	if (!Mid)
	{
		return nullptr;
	}
	// M_SR_Surface blends the kit atlas over PrimaryColor (BaseColorMapStrength),
	// then breaks the surface into world-space rust blotches of a plain dull brown
	// (RustStrength) and sparse pitted grime speckle (WearStrength). The rust has
	// no self-glow and no atlas detail; only the station lamps light it.
	Mid->SetVectorParameterValue(TEXT("PrimaryColor"), BaseColor);
	Mid->SetScalarParameterValue(TEXT("BaseColorMapStrength"), TextureStrength);
	Mid->SetScalarParameterValue(TEXT("Roughness"), Roughness);
	Mid->SetScalarParameterValue(TEXT("Metallic"), Metallic);
	Mid->SetVectorParameterValue(TEXT("RustColor"), FLinearColor(0.32f, 0.17f, 0.10f));
	Mid->SetScalarParameterValue(TEXT("RustStrength"), RustStrength);
	Mid->SetScalarParameterValue(TEXT("WearStrength"), WearStrength);
	return Mid;
}

UMaterialInstanceDynamic* ASRStationGenerator::GetBloodTint(int32 Index)
{
	static const FLinearColor BloodColors[] = {
		FLinearColor(0.36f, 0.015f, 0.02f), // fresh crimson
		FLinearColor(0.15f, 0.008f, 0.012f), // dried dark blood
		FLinearColor(0.52f, 0.03f, 0.03f)   // bright wet blood
	};
	if (Index < 0 || Index >= UE_ARRAY_COUNT(BloodColors) || !TintBaseMaterial)
	{
		return nullptr;
	}
	if (!BloodTintMaterials.IsValidIndex(Index))
	{
		BloodTintMaterials.SetNumZeroed(UE_ARRAY_COUNT(BloodColors));
	}
	if (!BloodTintMaterials[Index])
	{
		BloodTintMaterials[Index] = UMaterialInstanceDynamic::Create(TintBaseMaterial, this);
		if (BloodTintMaterials[Index])
		{
			BloodTintMaterials[Index]->SetVectorParameterValue(TEXT("Color"), BloodColors[Index]);
		}
	}
	return BloodTintMaterials[Index];
}

UMaterialInstanceDynamic* ASRStationGenerator::GetGrimeKitMaterial(UMaterialInterface* Source, int32 SurfaceRole)
{
	if (!Source)
	{
		return nullptr;
	}
	const FName Key(*FString::Printf(TEXT("%s_%d"), *Source->GetPathName(), SurfaceRole));
	for (int32 Index = 0; Index < GrimeKitSources.Num(); ++Index)
	{
		if (GrimeKitSources[Index] == Key && GrimeKitMaterials.IsValidIndex(Index) && GrimeKitMaterials[Index])
		{
			return GrimeKitMaterials[Index];
		}
	}
	// The grime material is derived from the kit material itself, so M_SR_Surface
	// blends the real kit atlas over PrimaryColor by BaseColorMapStrength. The rust
	// is a plain dull brown with no atlas detail. The base colour is bare steel and
	// the rust noise lays dull brown rust spots over it (RustStrength 0.38 covers
	// about a quarter of the surface, not the whole wall). The rust has no
	// self-glow, so the spots read only where the station lamps light them. The
	// floor base atlas mix is 0 so the clean checker tile pattern never shows. The
	// steel base is dark: a bright albedo washes the walls out to lemon-yellow or
	// pink under the yellow, red and violet lamps, and the low atlas mix keeps the
	// clean atlas art from lifting it back up. The corridor kit sits directly under
	// its own lamp, so its steel and atlas mix are darker than the room panels. The
	// room floor faces the lamps directly and shows large tiles, so it has a dark
	// dirty steel base and a matte finish with more rust so it reads as rusty dirt
	// instead of bright tiles.
	// The corridor and Bridge view frames of 12-25 showed the walls covered almost everywhere with
	// rust mottling and dark wear pits, so the steel never read: rust strength came down from
	// 0.38 and the wear pits from 1.0, the steel base came up a little, and the steel is a touch
	// more metallic and smoother so the lamps leave a metal sheen on the bare panels.
	// The 12-25 lighting capture then showed the corridor kit (role 3) and the room shells and
	// cargo bay (role 4) as pale green with dark speckles under their lamps: the metallic steel
	// caught the green lamp while only a quarter of the surface was rust, so the rust read as
	// dark spots on pale metal. Those two roles now use a warm dirty steel base with no clean
	// atlas mix, matte (metallic 0.22, roughness 0.78), with rust over most of the surface
	// (0.62 and 0.60) and shallow wear (0.62 and 0.60), so they read rusty and dirty like the
	// floor. Corporate stations do not use this material; their kit keeps the clean surface.
	// The 12-25 lighting capture then showed the room wall and door-frame panels (role 2) as
	// pale posts and a pale back wall in the corridor and Cargo views. Those panels now join
	// the matte rusty group: warm dirty steel base, no atlas mix, rust over most of the
	// surface, shallow wear, matte finish, like the corridor kit and the room shells. The
	// ceiling panels (role 1) keep the brushed steel look.
	static const FLinearColor KitColors[] = {
		FLinearColor(0.06f, 0.057f, 0.055f),  // dark dirty steel floor panels
		FLinearColor(0.18f, 0.19f, 0.21f),  // steel ceiling panels
		FLinearColor(0.13f, 0.115f, 0.095f), // dirty rusty wall and door-frame panels
		FLinearColor(0.11f, 0.09f, 0.07f),  // dirty rusty steel corridor kit
		FLinearColor(0.14f, 0.115f, 0.09f)  // dirty rusty room shells and cargo bay
	};
	static const float KitTextureStrength[] = { 0.0f, 0.12f, 0.0f, 0.0f, 0.0f };
	// The room floor takes the most direct light from the lamps, so it gets a dark
	// matte dirty steel base and more rust than the other roles, which keep the
	// brushed steel look. Rust spots and wear pits cover part of the walls so the
	// bare steel shows between them. The wall panels, corridor kit and room shells
	// and cargo bay sit in the same matte rusty group as the floor.
	static const float KitRustStrength[] = { 0.42f, 0.26f, 0.62f, 0.62f, 0.60f };
	static const float KitWearStrength[] = { 0.70f, 0.45f, 0.62f, 0.62f, 0.60f };
	static const float KitMetallic[] = { 0.20f, 0.72f, 0.22f, 0.22f, 0.22f };
	static const float KitRoughness[] = { 0.78f, 0.50f, 0.78f, 0.78f, 0.78f };
	const int32 RoleIndex = FMath::Clamp(SurfaceRole, 0, 4);
	// Steel brushed metal: moderately metallic and not mirror smooth, so the coloured
	// lamps light the steel and the rust spots stay matte patches on top of it.
	UMaterialInstanceDynamic* Mid = CreateGritMaterial(KitColors[RoleIndex], KitTextureStrength[RoleIndex],
		KitRustStrength[RoleIndex], KitWearStrength[RoleIndex], KitRoughness[RoleIndex], KitMetallic[RoleIndex], Source);
	if (!Mid)
	{
		return nullptr;
	}
	GrimeKitSources.Add(Key);
	GrimeKitMaterials.Add(Mid);
	return Mid;
}

void ASRStationGenerator::ApplyDerelictKitSurface(UMeshComponent* Comp, int32 SurfaceRole, const FName& KitTag)
{
	if (!Comp || bCorporate)
	{
		return;
	}
	static const FName RoleTags[] = {
		FName(TEXT("GrimeFloor")), FName(TEXT("GrimeCeiling")), FName(TEXT("GrimeWall")),
		FName(TEXT("GrimeCorridor")), FName(TEXT("GrimeShell"))
	};
	// An instanced component that is not registered yet reports no material
	// slots, so take the slot count from the mesh as well. Every slot gets the
	// grime material, including any clean tile or trim slot, so no clean atlas
	// pattern shows through the kit.
	int32 MaterialCount = Comp->GetNumMaterials();
	if (const UStaticMeshComponent* MeshComp = Cast<UStaticMeshComponent>(Comp))
	{
		if (const UStaticMesh* Mesh = MeshComp->GetStaticMesh())
		{
			MaterialCount = FMath::Max(MaterialCount, Mesh->GetStaticMaterials().Num());
		}
	}
	MaterialCount = FMath::Max(1, MaterialCount);
	for (int32 Slot = 0; Slot < MaterialCount; ++Slot)
	{
		UMaterialInterface* Source = Comp->GetMaterial(Slot);
		if (UMaterialInstanceDynamic* Grime = GetGrimeKitMaterial(Source, SurfaceRole))
		{
			Comp->SetMaterial(Slot, Grime);
		}
	}
	Comp->ComponentTags.Add(TEXT("GrimeSurface"));
	Comp->ComponentTags.Add(KitTag);
	Comp->ComponentTags.Add(RoleTags[FMath::Clamp(SurfaceRole, 0, 4)]);
}

UStaticMeshComponent* ASRStationGenerator::AddBloodBlob(const FVector& Center, const FVector& Scale, float Yaw, int32 ColorIndex, const FName& Tag)
{
	if (!SphereMesh)
	{
		return nullptr;
	}
	UStaticMeshComponent* Blob = NewObject<UStaticMeshComponent>(this);
	if (!Blob)
	{
		return nullptr;
	}
	Blob->SetupAttachment(Root);
	Blob->SetStaticMesh(SphereMesh);
	Blob->SetCollisionProfileName(TEXT("NoCollision"));
	Blob->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	Blob->SetGenerateOverlapEvents(false);
	Blob->SetCanEverAffectNavigation(false);
	Blob->SetCastShadow(false);
	if (UMaterialInstanceDynamic* Material = GetBloodTint(ColorIndex))
	{
		Blob->SetMaterial(0, Material);
	}
	Blob->ComponentTags.Add(TEXT("BloodSplat"));
	Blob->ComponentTags.Add(Tag);
	Blob->RegisterComponent();
	Blob->SetWorldLocationAndRotation(
		GetActorTransform().TransformPosition(Center),
		GetActorRotation() + FRotator(0.0f, Yaw, 0.0f));
	Blob->SetWorldScale3D(Scale);
	BloodSplats.Add(Blob);
	return Blob;
}

void ASRStationGenerator::AddBloodStreak(const FVector& Center, bool bWallNormalX, float Length, float Width, int32 ColorIndex)
{
	if (!CubeMesh)
	{
		return;
	}
	UStaticMeshComponent* Streak = NewObject<UStaticMeshComponent>(this);
	if (!Streak)
	{
		return;
	}
	Streak->SetupAttachment(Root);
	Streak->SetStaticMesh(CubeMesh);
	Streak->SetCollisionProfileName(TEXT("NoCollision"));
	Streak->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	Streak->SetGenerateOverlapEvents(false);
	Streak->SetCanEverAffectNavigation(false);
	Streak->SetCastShadow(false);
	if (UMaterialInstanceDynamic* Material = GetBloodTint(ColorIndex))
	{
		Streak->SetMaterial(0, Material);
	}
	Streak->ComponentTags.Add(TEXT("BloodSplat"));
	Streak->ComponentTags.Add(TEXT("BloodDrip"));
	Streak->RegisterComponent();
	Streak->SetWorldLocationAndRotation(GetActorTransform().TransformPosition(Center), GetActorRotation());
	Streak->SetWorldScale3D(bWallNormalX
		? FVector(2.0f / 100.0f, Width / 100.0f, Length / 100.0f)
		: FVector(Width / 100.0f, 2.0f / 100.0f, Length / 100.0f));
	BloodSplats.Add(Streak);
}

UStaticMeshComponent* ASRStationGenerator::AddGrimeBlob(const FVector& Center, const FVector& Scale, float Yaw, int32 ColorIndex, const FName& Tag)
{
	if (!SphereMesh)
	{
		return nullptr;
	}
	UStaticMeshComponent* Blob = NewObject<UStaticMeshComponent>(this);
	if (!Blob)
	{
		return nullptr;
	}
	Blob->SetupAttachment(Root);
	Blob->SetStaticMesh(SphereMesh);
	Blob->SetCollisionProfileName(TEXT("NoCollision"));
	Blob->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	Blob->SetGenerateOverlapEvents(false);
	Blob->SetCanEverAffectNavigation(false);
	Blob->SetCastShadow(false);
	if (UMaterialInstanceDynamic* Material = GetGrimeTint(ColorIndex))
	{
		Blob->SetMaterial(0, Material);
	}
	Blob->ComponentTags.Add(TEXT("GrimeDecal"));
	Blob->ComponentTags.Add(Tag);
	Blob->RegisterComponent();
	Blob->SetWorldLocationAndRotation(
		GetActorTransform().TransformPosition(Center),
		GetActorRotation() + FRotator(0.0f, Yaw, 0.0f));
	Blob->SetWorldScale3D(Scale);
	GrimeMeshes.Add(Blob);
	return Blob;
}

void ASRStationGenerator::AddGrimeStreak(const FVector& Center, bool bWallNormalX, float Length, float Width, int32 ColorIndex)
{
	if (!CubeMesh)
	{
		return;
	}
	UStaticMeshComponent* Streak = NewObject<UStaticMeshComponent>(this);
	if (!Streak)
	{
		return;
	}
	Streak->SetupAttachment(Root);
	Streak->SetStaticMesh(CubeMesh);
	Streak->SetCollisionProfileName(TEXT("NoCollision"));
	Streak->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	Streak->SetGenerateOverlapEvents(false);
	Streak->SetCanEverAffectNavigation(false);
	Streak->SetCastShadow(false);
	if (UMaterialInstanceDynamic* Material = GetGrimeTint(ColorIndex))
	{
		Streak->SetMaterial(0, Material);
	}
	Streak->ComponentTags.Add(TEXT("GrimeDecal"));
	Streak->ComponentTags.Add(TEXT("GrimeStreak"));
	Streak->RegisterComponent();
	Streak->SetWorldLocationAndRotation(GetActorTransform().TransformPosition(Center), GetActorRotation());
	Streak->SetWorldScale3D(bWallNormalX
		? FVector(2.2f / 100.0f, Width / 100.0f, Length / 100.0f)
		: FVector(Width / 100.0f, 2.2f / 100.0f, Length / 100.0f));
	GrimeMeshes.Add(Streak);
}

void ASRStationGenerator::AddBloodSplatsPass(const SRStation::FLayout& Layout)
{
	if (!SphereMesh || !CubeMesh)
	{
		return;
	}
	FRandomStream Stream(Layout.Seed * 7919 + 5151);
	const float HalfDoor = SRStation::DoorOpeningWidthCm * 0.5f;
	auto AddWallSplat = [this, &Stream](const FVector& WallFace, const FVector& Normal, float Size)
	{
		const bool bWallNormalX = FMath::Abs(Normal.X) > 0.5f;
		const FVector Tangent(-Normal.Y, Normal.X, 0.0f);
		const float Height = Size * Stream.FRandRange(0.85f, 1.45f);
		const float Yaw = Stream.FRandRange(-18.0f, 18.0f);
		const FVector Body = WallFace + Normal * 0.8f;
		AddBloodBlob(Body, bWallNormalX
			? FVector(0.045f, Size / 100.0f, Height / 100.0f)
			: FVector(Size / 100.0f, 0.045f, Height / 100.0f), Yaw, 0, FName(TEXT("BloodOnWall")));
		AddBloodBlob(Body + FVector(0.0f, 0.0f, Stream.FRandRange(-Height * 0.18f, Height * 0.18f)) + Normal * 0.8f,
			bWallNormalX ? FVector(0.06f, Size * 0.52f / 100.0f, Height * 0.52f / 100.0f)
			: FVector(Size * 0.52f / 100.0f, 0.06f, Height * 0.52f / 100.0f), Yaw, 1, FName(TEXT("BloodOnWall")));
		const int32 Droplets = Stream.RandRange(3, 5);
		for (int32 Drop = 0; Drop < Droplets; ++Drop)
		{
			const float Along = Stream.FRandRange(-Size * 0.8f, Size * 0.8f);
			const float Up = Stream.FRandRange(-Height * 0.7f, Height * 0.7f);
			const float DropSize = Stream.FRandRange(5.0f, 14.0f);
			const FVector Center = WallFace + Normal * 1.0f + Tangent * Along + FVector(0.0f, 0.0f, Up);
			AddBloodBlob(Center, bWallNormalX
				? FVector(0.035f, DropSize / 100.0f, DropSize * 1.15f / 100.0f)
				: FVector(DropSize / 100.0f, 0.035f, DropSize * 1.15f / 100.0f), Yaw, 2, FName(TEXT("BloodDroplet")));
		}
		const int32 Drips = Stream.RandRange(1, 3);
		for (int32 Drip = 0; Drip < Drips; ++Drip)
		{
			const float Along = Stream.FRandRange(-Size * 35.0f, Size * 35.0f) / 100.0f;
			const float Length = Stream.FRandRange(22.0f, 70.0f);
			const float Width = Stream.FRandRange(3.0f, 6.0f);
			const float CenterZ = WallFace.Z - Height * 0.42f - Length * 0.5f + 3.0f;
			if (CenterZ - Length * 0.5f < 8.0f)
			{
				continue;
			}
			const FVector Center = WallFace + Normal * 1.2f + Tangent * Along + FVector(0.0f, 0.0f, CenterZ - WallFace.Z);
			AddBloodStreak(Center, bWallNormalX, Length, Width, 1);
		}
		const float PoolSize = Stream.FRandRange(45.0f, 85.0f);
		const FVector PoolCenter = FVector(WallFace.X, WallFace.Y, 0.7f) + Normal * (PoolSize * 0.42f);
		AddBloodBlob(PoolCenter, FVector(PoolSize / 100.0f, PoolSize * 0.72f / 100.0f, 0.014f),
			Stream.FRandRange(0.0f, 360.0f), 1, FName(TEXT("BloodFloor")));
	};

	for (const SRStation::FRoom& Room : Layout.Rooms)
	{
		const FVector Min = SRStation::WorldMin(Room.Cells);
		const FVector Max = SRStation::WorldMax(Room.Cells);
		// Cargo rooms are lined with the 800 cm cargo bay shell, so their visible wall
		// face sits further inside the room than the collision wall line.
		const float WallOffset = Room.Role == SRStation::ERoomRole::Cargo ? FMath::Max(0.0f, (FMath::Min(Max.X - Min.X, Max.Y - Min.Y) - 800.0f) * 0.5f + 12.0f) : 10.0f;
		auto BlockedByDoor = [&Room, HalfDoor](int32 Side, float Along, float Margin)
		{
			for (const SRStation::FGridRect& Door : Room.Doors)
			{
				if (Side < 2)
				{
					if (!SRStation::DoorIsOnVerticalWall(Door, Room.Cells)) continue;
					if ((Side == 0 && Door.Min.X != Room.Cells.Min.X) || (Side == 1 && Door.Min.X != Room.Cells.Max.X)) continue;
					const float Center = (SRStation::CellToWorld(Door.Min.Y) + SRStation::CellToWorld(Door.Max.Y + 1)) * 0.5f;
					if (FMath::Abs(Along - Center) <= HalfDoor + Margin) return true;
				}
				else
				{
					if (SRStation::DoorIsOnVerticalWall(Door, Room.Cells)) continue;
					if ((Side == 2 && Door.Min.Y != Room.Cells.Min.Y) || (Side == 3 && Door.Min.Y != Room.Cells.Max.Y)) continue;
					const float Center = (SRStation::CellToWorld(Door.Min.X) + SRStation::CellToWorld(Door.Max.X + 1)) * 0.5f;
					if (FMath::Abs(Along - Center) <= HalfDoor + Margin) return true;
				}
			}
			return false;
		};
		const int32 Splats = 2 + Stream.RandRange(0, 1);
		for (int32 Splat = 0; Splat < Splats; ++Splat)
		{
			const int32 Side = Stream.RandRange(0, 3);
			const float Z = Stream.FRandRange(95.0f, 185.0f);
			for (int32 Try = 0; Try < 5; ++Try)
			{
				const float Along = Side < 2
					? Stream.FRandRange(Min.Y + 150.0f, Max.Y - 150.0f)
					: Stream.FRandRange(Min.X + 150.0f, Max.X - 150.0f);
				if (BlockedByDoor(Side, Along, 90.0f)) continue;
				FVector WallFace;
				FVector Normal;
				switch (Side)
				{
				case 0: WallFace = FVector(Min.X + WallOffset, Along, Z); Normal = FVector(1.0f, 0.0f, 0.0f); break;
				case 1: WallFace = FVector(Max.X - WallOffset, Along, Z); Normal = FVector(-1.0f, 0.0f, 0.0f); break;
				case 2: WallFace = FVector(Along, Min.Y + WallOffset, Z); Normal = FVector(0.0f, 1.0f, 0.0f); break;
				default: WallFace = FVector(Along, Max.Y - WallOffset, Z); Normal = FVector(0.0f, -1.0f, 0.0f); break;
				}
				AddWallSplat(WallFace, Normal, Stream.FRandRange(42.0f, 78.0f));
				break;
			}
		}
	}

	for (const SRStation::FCorridor& Corridor : Layout.Corridors)
	{
		if (Corridor.CellList.Num() > 0)
		{
			const TSet<FIntPoint> CellSet(Corridor.CellList);
			const TSet<FIntPoint> AirlockSet(Corridor.AirlockCells);
			static const FIntPoint Deltas[] = { FIntPoint(0, 1), FIntPoint(1, 0), FIntPoint(0, -1), FIntPoint(-1, 0) };
			for (const FIntPoint& Cell : Corridor.CellList)
			{
				if (AirlockSet.Contains(Cell)) continue;
				const FVector Min = SRStation::WorldMin(SRStation::CellRect(Cell));
				const FVector Max = SRStation::WorldMax(SRStation::CellRect(Cell));
				const float CenterX = (Min.X + Max.X) * 0.5f;
				const float CenterY = (Min.Y + Max.Y) * 0.5f;
				for (int32 Step = 0; Step < 4; ++Step)
				{
					const FIntPoint Delta = Deltas[(Stream.RandRange(0, 3) + Step) % 4];
					const FIntPoint Neighbor = Cell + Delta;
					if (CellSet.Contains(Neighbor) || SRStation::IsLayoutDoorCell(Layout.Rooms, Neighbor)
						|| SRStation::IsLayoutRoomCell(Layout.Rooms, Neighbor))
					{
						continue;
					}
					const float Z = Stream.FRandRange(100.0f, 175.0f);
					FVector WallFace;
					FVector Normal;
					if (Delta.X > 0) { WallFace = FVector(Max.X - 10.0f, CenterY, Z); Normal = FVector(-1.0f, 0.0f, 0.0f); }
					else if (Delta.X < 0) { WallFace = FVector(Min.X + 10.0f, CenterY, Z); Normal = FVector(1.0f, 0.0f, 0.0f); }
					else if (Delta.Y > 0) { WallFace = FVector(CenterX, Max.Y - 10.0f, Z); Normal = FVector(0.0f, -1.0f, 0.0f); }
					else { WallFace = FVector(CenterX, Min.Y + 10.0f, Z); Normal = FVector(0.0f, 1.0f, 0.0f); }
					AddWallSplat(WallFace, Normal, Stream.FRandRange(34.0f, 58.0f));
					break;
				}
			}
			continue;
		}
		if (Corridor.AirlockCells.Num() > 0)
		{
			continue;
		}
		const FVector Min = SRStation::WorldMin(Corridor.Cells);
		const FVector Max = SRStation::WorldMax(Corridor.Cells);
		const bool bAlongX = (Max.X - Min.X) >= (Max.Y - Min.Y);
		const float Z = Stream.FRandRange(100.0f, 175.0f);
		const bool bPlusSide = Stream.RandRange(0, 1) != 0;
		FVector WallFace;
		FVector Normal;
		if (bAlongX)
		{
			const float Along = Stream.FRandRange(Min.X + 180.0f, Max.X - 180.0f);
			if (bPlusSide) { WallFace = FVector(Along, Max.Y - 10.0f, Z); Normal = FVector(0.0f, -1.0f, 0.0f); }
			else { WallFace = FVector(Along, Min.Y + 10.0f, Z); Normal = FVector(0.0f, 1.0f, 0.0f); }
		}
		else
		{
			const float Along = Stream.FRandRange(Min.Y + 180.0f, Max.Y - 180.0f);
			if (bPlusSide) { WallFace = FVector(Max.X - 10.0f, Along, Z); Normal = FVector(-1.0f, 0.0f, 0.0f); }
			else { WallFace = FVector(Min.X + 10.0f, Along, Z); Normal = FVector(1.0f, 0.0f, 0.0f); }
		}
		AddWallSplat(WallFace, Normal, Stream.FRandRange(36.0f, 60.0f));
	}
}

void ASRStationGenerator::AddGrimePass(const SRStation::FLayout& Layout)
{
	if (bCorporate || !SphereMesh || !CubeMesh)
	{
		return;
	}
	FRandomStream Stream(Layout.Seed * 7919 + 8181);
	const float HalfDoor = SRStation::DoorOpeningWidthCm * 0.5f;
	auto AddWallGrime = [this, &Stream](const FVector& WallFace, const FVector& Normal)
	{
		const bool bWallNormalX = FMath::Abs(Normal.X) > 0.5f;
		const FVector Tangent(-Normal.Y, Normal.X, 0.0f);
		const float Width = Stream.FRandRange(90.0f, 210.0f);
		const float Height = Stream.FRandRange(70.0f, 170.0f);
		const int32 ColorIndex = Stream.RandRange(0, 2) == 0 ? 0 : (Stream.RandRange(0, 1) == 0 ? 2 : 3);
		AddGrimeBlob(WallFace + Normal * 0.6f, bWallNormalX
			? FVector(0.035f, Width / 100.0f, Height / 100.0f)
			: FVector(Width / 100.0f, 0.035f, Height / 100.0f), Stream.FRandRange(-25.0f, 25.0f), ColorIndex, FName(TEXT("RustStain")));
		AddGrimeBlob(WallFace + Normal * 1.0f + FVector(0.0f, 0.0f, Stream.FRandRange(-Height * 0.2f, Height * 0.2f)),
			bWallNormalX ? FVector(0.05f, Width * 0.48f / 100.0f, Height * 0.48f / 100.0f)
			: FVector(Width * 0.48f / 100.0f, 0.05f, Height * 0.48f / 100.0f), Stream.FRandRange(-25.0f, 25.0f),
			ColorIndex == 0 ? 1 : 0, FName(TEXT("RustStain")));
		const int32 Streaks = Stream.RandRange(2, 3);
		for (int32 Streak = 0; Streak < Streaks; ++Streak)
		{
			const float Along = Stream.FRandRange(-Width * 0.36f, Width * 0.36f);
			const float Length = Stream.FRandRange(35.0f, 110.0f);
			const float CenterZ = WallFace.Z - Height * 0.40f - Length * 0.5f + 4.0f;
			if (CenterZ - Length * 0.5f < 10.0f) continue;
			AddGrimeStreak(WallFace + Normal * 1.2f + Tangent * Along + FVector(0.0f, 0.0f, CenterZ - WallFace.Z),
				bWallNormalX, Length, Stream.FRandRange(4.0f, 9.0f), 1);
		}
	};
	auto AddFloorGrime = [this, &Stream](const FVector& Center, float Size)
	{
		AddGrimeBlob(FVector(Center.X, Center.Y, 0.7f),
			FVector(Size / 100.0f, Size * Stream.FRandRange(0.6f, 0.85f) / 100.0f, 0.014f),
			Stream.FRandRange(0.0f, 360.0f), Stream.RandRange(2, 3), FName(TEXT("GrimeFloorPatch")));
	};

	for (const SRStation::FRoom& Room : Layout.Rooms)
	{
		const FVector Min = SRStation::WorldMin(Room.Cells);
		const FVector Max = SRStation::WorldMax(Room.Cells);
		// Cargo rooms are lined with the 800 cm cargo bay shell, so their visible wall
		// face sits further inside the room than the collision wall line.
		const float WallOffset = Room.Role == SRStation::ERoomRole::Cargo ? FMath::Max(0.0f, (FMath::Min(Max.X - Min.X, Max.Y - Min.Y) - 800.0f) * 0.5f + 12.0f) : 10.0f;
		auto BlockedByDoor = [&Room, HalfDoor](int32 Side, float Along, float Margin)
		{
			for (const SRStation::FGridRect& Door : Room.Doors)
			{
				if (Side < 2)
				{
					if (!SRStation::DoorIsOnVerticalWall(Door, Room.Cells)) continue;
					if ((Side == 0 && Door.Min.X != Room.Cells.Min.X) || (Side == 1 && Door.Min.X != Room.Cells.Max.X)) continue;
					const float Center = (SRStation::CellToWorld(Door.Min.Y) + SRStation::CellToWorld(Door.Max.Y + 1)) * 0.5f;
					if (FMath::Abs(Along - Center) <= HalfDoor + Margin) return true;
				}
				else
				{
					if (SRStation::DoorIsOnVerticalWall(Door, Room.Cells)) continue;
					if ((Side == 2 && Door.Min.Y != Room.Cells.Min.Y) || (Side == 3 && Door.Min.Y != Room.Cells.Max.Y)) continue;
					const float Center = (SRStation::CellToWorld(Door.Min.X) + SRStation::CellToWorld(Door.Max.X + 1)) * 0.5f;
					if (FMath::Abs(Along - Center) <= HalfDoor + Margin) return true;
				}
			}
			return false;
		};
		const int32 Stains = 2 + Stream.RandRange(0, 1);
		for (int32 Stain = 0; Stain < Stains; ++Stain)
		{
			const int32 Side = Stream.RandRange(0, 3);
			const float Z = Stream.FRandRange(90.0f, 230.0f);
			for (int32 Try = 0; Try < 5; ++Try)
			{
				const float Along = Side < 2
					? Stream.FRandRange(Min.Y + 140.0f, Max.Y - 140.0f)
					: Stream.FRandRange(Min.X + 140.0f, Max.X - 140.0f);
				if (BlockedByDoor(Side, Along, 80.0f)) continue;
				if (Side == 0) AddWallGrime(FVector(Min.X + WallOffset, Along, Z), FVector(1.0f, 0.0f, 0.0f));
				else if (Side == 1) AddWallGrime(FVector(Max.X - WallOffset, Along, Z), FVector(-1.0f, 0.0f, 0.0f));
				else if (Side == 2) AddWallGrime(FVector(Along, Min.Y + WallOffset, Z), FVector(0.0f, 1.0f, 0.0f));
				else AddWallGrime(FVector(Along, Max.Y - WallOffset, Z), FVector(0.0f, -1.0f, 0.0f));
				break;
			}
		}
		const int32 Patches = 2 + Stream.RandRange(0, 1);
		for (int32 Patch = 0; Patch < Patches; ++Patch)
		{
			AddFloorGrime(FVector(Stream.FRandRange(Min.X + 240.0f, Max.X - 240.0f),
				Stream.FRandRange(Min.Y + 240.0f, Max.Y - 240.0f), 0.0f), Stream.FRandRange(110.0f, 230.0f));
		}
	}

	for (const SRStation::FCorridor& Corridor : Layout.Corridors)
	{
		if (Corridor.CellList.Num() > 0)
		{
			const TSet<FIntPoint> CellSet(Corridor.CellList);
			static const FIntPoint Deltas[] = { FIntPoint(0, 1), FIntPoint(1, 0), FIntPoint(0, -1), FIntPoint(-1, 0) };
			for (const FIntPoint& Cell : Corridor.CellList)
			{
				const FVector Min = SRStation::WorldMin(SRStation::CellRect(Cell));
				const FVector Max = SRStation::WorldMax(SRStation::CellRect(Cell));
				const float CenterX = (Min.X + Max.X) * 0.5f;
				const float CenterY = (Min.Y + Max.Y) * 0.5f;
				AddFloorGrime(FVector(CenterX + Stream.FRandRange(-90.0f, 90.0f), CenterY + Stream.FRandRange(-90.0f, 90.0f), 0.0f),
					Stream.FRandRange(70.0f, 130.0f));
				for (int32 Step = 0; Step < 4; ++Step)
				{
					const FIntPoint Delta = Deltas[(Stream.RandRange(0, 3) + Step) % 4];
					const FIntPoint Neighbor = Cell + Delta;
					if (CellSet.Contains(Neighbor) || SRStation::IsLayoutDoorCell(Layout.Rooms, Neighbor)
						|| SRStation::IsLayoutRoomCell(Layout.Rooms, Neighbor))
					{
						continue;
					}
					const float Z = Stream.FRandRange(100.0f, 200.0f);
					if (Delta.X > 0) AddWallGrime(FVector(Max.X - 10.0f, CenterY, Z), FVector(-1.0f, 0.0f, 0.0f));
					else if (Delta.X < 0) AddWallGrime(FVector(Min.X + 10.0f, CenterY, Z), FVector(1.0f, 0.0f, 0.0f));
					else if (Delta.Y > 0) AddWallGrime(FVector(CenterX, Max.Y - 10.0f, Z), FVector(0.0f, -1.0f, 0.0f));
					else AddWallGrime(FVector(CenterX, Min.Y + 10.0f, Z), FVector(0.0f, 1.0f, 0.0f));
					break;
				}
			}
			continue;
		}
		const FVector Min = SRStation::WorldMin(Corridor.Cells);
		const FVector Max = SRStation::WorldMax(Corridor.Cells);
		const bool bAlongX = (Max.X - Min.X) >= (Max.Y - Min.Y);
		const bool bPlusSide = Stream.RandRange(0, 1) != 0;
		const float Z = Stream.FRandRange(100.0f, 200.0f);
		if (bAlongX)
		{
			const float Along = Stream.FRandRange(Min.X + 180.0f, Max.X - 180.0f);
			AddWallGrime(bPlusSide ? FVector(Along, Max.Y - 10.0f, Z) : FVector(Along, Min.Y + 10.0f, Z),
				FVector(0.0f, bPlusSide ? -1.0f : 1.0f, 0.0f));
			AddFloorGrime(FVector(Stream.FRandRange(Min.X + 160.0f, Max.X - 160.0f),
				Stream.FRandRange(Min.Y + 80.0f, Max.Y - 80.0f), 0.0f), Stream.FRandRange(90.0f, 160.0f));
		}
		else
		{
			const float Along = Stream.FRandRange(Min.Y + 180.0f, Max.Y - 180.0f);
			AddWallGrime(bPlusSide ? FVector(Max.X - 10.0f, Along, Z) : FVector(Min.X + 10.0f, Along, Z),
				FVector(bPlusSide ? -1.0f : 1.0f, 0.0f, 0.0f));
			AddFloorGrime(FVector(Stream.FRandRange(Min.X + 80.0f, Max.X - 80.0f),
				Stream.FRandRange(Min.Y + 160.0f, Max.Y - 160.0f), 0.0f), Stream.FRandRange(90.0f, 160.0f));
		}
	}
}

UStaticMesh* ASRStationGenerator::GetStationPropMesh(EStationProp Prop) const
{
	switch (Prop)
	{
	case EStationProp::Locker: return PropLockerMesh;
	case EStationProp::Crate: return PropCrateMesh;
	case EStationProp::CargoContainer: return PropCargoContainerMesh;
	case EStationProp::Terminal: return PropTerminalMesh;
	case EStationProp::ConsoleDesk: return PropConsoleDeskMesh;
	case EStationProp::Table: return PropTableMesh;
	case EStationProp::Chair: return PropChairMesh;
	case EStationProp::Workbench: return PropWorkbenchMesh;
	case EStationProp::Shelf: return PropShelfMesh;
	case EStationProp::Bunk: return PropBunkMesh;
	case EStationProp::MedCabinet: return PropMedCabinetMesh;
	case EStationProp::GalleyCounter: return PropGalleyCounterMesh;
	case EStationProp::ServerRack: return PropServerRackMesh;
	case EStationProp::Barrel: return PropBarrelMesh;
	case EStationProp::AmmoCrate: return PropAmmoCrateMesh;
	case EStationProp::Medkit: return PropMedkitMesh;
	case EStationProp::FloorLamp: return PropFloorLampMesh;
	case EStationProp::PipeBundle: return PropPipeBundleMesh;
	case EStationProp::WallTerminal: return PropWallTerminalMesh;
	default: return nullptr;
	}
}

const TCHAR* ASRStationGenerator::StationPropName(EStationProp Prop)
{
	switch (Prop)
	{
	case EStationProp::Locker: return TEXT("Locker");
	case EStationProp::Crate: return TEXT("Crate");
	case EStationProp::CargoContainer: return TEXT("CargoContainer");
	case EStationProp::Terminal: return TEXT("Terminal");
	case EStationProp::ConsoleDesk: return TEXT("ConsoleDesk");
	case EStationProp::Table: return TEXT("Table");
	case EStationProp::Chair: return TEXT("Chair");
	case EStationProp::Workbench: return TEXT("Workbench");
	case EStationProp::Shelf: return TEXT("Shelf");
	case EStationProp::Bunk: return TEXT("Bunk");
	case EStationProp::MedCabinet: return TEXT("MedCabinet");
	case EStationProp::GalleyCounter: return TEXT("GalleyCounter");
	case EStationProp::ServerRack: return TEXT("ServerRack");
	case EStationProp::Barrel: return TEXT("Barrel");
	case EStationProp::AmmoCrate: return TEXT("AmmoCrate");
	case EStationProp::Medkit: return TEXT("Medkit");
	case EStationProp::FloorLamp: return TEXT("FloorLamp");
	case EStationProp::PipeBundle: return TEXT("PipeBundle");
	case EStationProp::WallTerminal: return TEXT("WallTerminal");
	default: return TEXT("Prop");
	}
}

FVector ASRStationGenerator::StationPropSize(EStationProp Prop)
{
	// X = depth (front to back), Y = width along the wall, Z = height, in cm.
	switch (Prop)
	{
	case EStationProp::Locker: return FVector(50.0f, 60.0f, 196.0f);
	case EStationProp::Crate: return FVector(62.0f, 90.0f, 66.0f);
	case EStationProp::CargoContainer: return FVector(104.0f, 161.0f, 105.0f);
	case EStationProp::Terminal: return FVector(58.0f, 64.0f, 150.0f);
	case EStationProp::ConsoleDesk: return FVector(74.0f, 180.0f, 152.0f);
	case EStationProp::Table: return FVector(81.0f, 160.0f, 78.0f);
	case EStationProp::Chair: return FVector(51.0f, 56.0f, 95.0f);
	case EStationProp::Workbench: return FVector(82.0f, 180.0f, 144.0f);
	case EStationProp::Shelf: return FVector(49.0f, 120.0f, 186.0f);
	case EStationProp::Bunk: return FVector(97.0f, 210.0f, 186.0f);
	case EStationProp::MedCabinet: return FVector(43.0f, 80.0f, 163.0f);
	case EStationProp::GalleyCounter: return FVector(68.0f, 180.0f, 172.0f);
	case EStationProp::ServerRack: return FVector(58.0f, 69.0f, 190.0f);
	case EStationProp::Barrel: return FVector(46.0f, 46.0f, 75.0f);
	case EStationProp::AmmoCrate: return FVector(44.0f, 75.0f, 49.0f);
	case EStationProp::Medkit: return FVector(37.0f, 75.0f, 61.0f);
	case EStationProp::FloorLamp: return FVector(37.0f, 48.0f, 76.0f);
	case EStationProp::PipeBundle: return FVector(11.0f, 75.0f, 22.0f);
	case EStationProp::WallTerminal: return FVector(31.0f, 28.0f, 75.0f);
	default: return FVector(60.0f, 60.0f, 80.0f);
	}
}

UStaticMeshComponent* ASRStationGenerator::SpawnStationProp(UStaticMesh* Mesh, const FVector& LocalLocation, float Yaw, const FName& PropTag)
{
	if (!Mesh)
	{
		return nullptr;
	}
	UStaticMeshComponent* Prop = NewObject<UStaticMeshComponent>(this);
	if (!Prop)
	{
		return nullptr;
	}
	Prop->SetupAttachment(Root);
	Prop->SetStaticMesh(Mesh);
	Prop->SetCollisionProfileName(TEXT("NoCollision"));
	Prop->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	Prop->SetGenerateOverlapEvents(false);
	Prop->SetCanEverAffectNavigation(false);
	Prop->ComponentTags.Add(TEXT("StationProp"));
	Prop->ComponentTags.Add(PropTag);
	Prop->RegisterComponent();
	Prop->SetWorldLocationAndRotation(
		GetActorTransform().TransformPosition(LocalLocation),
		GetActorRotation() + FRotator(0.0f, Yaw, 0.0f));
	Prop->SetWorldScale3D(FVector(1.0f));
	StationPropMeshes.Add(Prop);
	return Prop;
}

void ASRStationGenerator::PlaceRoomProps(const SRStation::FLayout& Layout, int32 RoomIndex, TArray<FVector>& PropSpots, const TArray<FVector>& Taken)
{
	if (!Layout.Rooms.IsValidIndex(RoomIndex))
	{
		return;
	}
	const SRStation::FRoom& Room = Layout.Rooms[RoomIndex];
	const FVector Min = SRStation::WorldMin(Room.Cells);
	const FVector Max = SRStation::WorldMax(Room.Cells);
	const float HalfDoor = SRStation::DoorOpeningWidthCm * 0.5f;
	// Room wall bulkheads are 18 cm thick and centred on the room boundary, so the
	// inner wall face is 9 cm inside the boundary. Wall props keep their back face at
	// boundary + 12 cm, a 3 cm gap to the wall, in every room role. In a Cargo room
	// the 800 cm bay shell sits in the middle of the room, so the wall props stand on
	// the outer room walls and stay clear of the shell.
	const float WallInset = 10.0f;
	const float RoomCenterX = (Min.X + Max.X) * 0.5f;
	const float RoomCenterY = (Min.Y + Max.Y) * 0.5f;
	FRandomStream Stream(Layout.Seed * 7919 + 131 + RoomIndex * 37);

	auto MakePropTag = [](EStationProp Prop)
	{
		return FName(*FString::Printf(TEXT("StationProp_%s"), StationPropName(Prop)));
	};
	auto IsDoorGap = [&Room, HalfDoor](int32 Side, float Along, float Margin)
	{
		for (const SRStation::FGridRect& Door : Room.Doors)
		{
			if (Side < 2)
			{
				if (!SRStation::DoorIsOnVerticalWall(Door, Room.Cells)) continue;
				if ((Side == 0 && Door.Min.X != Room.Cells.Min.X) || (Side == 1 && Door.Min.X != Room.Cells.Max.X)) continue;
				const float Center = (SRStation::CellToWorld(Door.Min.Y) + SRStation::CellToWorld(Door.Max.Y + 1)) * 0.5f;
				if (FMath::Abs(Along - Center) <= HalfDoor + Margin) return true;
			}
			else
			{
				if (SRStation::DoorIsOnVerticalWall(Door, Room.Cells)) continue;
				if ((Side == 2 && Door.Min.Y != Room.Cells.Min.Y) || (Side == 3 && Door.Min.Y != Room.Cells.Max.Y)) continue;
				const float Center = (SRStation::CellToWorld(Door.Min.X) + SRStation::CellToWorld(Door.Max.X + 1)) * 0.5f;
				if (FMath::Abs(Along - Center) <= HalfDoor + Margin) return true;
			}
		}
		return false;
	};
	auto FloorSpotClear = [&](float X, float Y, float Radius)
	{
		for (const SRStation::FCoverPiece& Piece : Layout.Cover)
		{
			if (Piece.Room != RoomIndex) continue;
			if (FMath::Abs(X - Piece.Center.X) < Piece.Extent.X + Radius + 45.0f
				&& FMath::Abs(Y - Piece.Center.Y) < Piece.Extent.Y + Radius + 45.0f)
			{
				return false;
			}
		}
		for (const FVector& Point : Taken)
		{
			if (FVector::DistSquared2D(FVector(X, Y, 0.0f), Point) < FMath::Square(Radius + 120.0f)) return false;
		}
		for (const FVector& Spot : PropSpots)
		{
			if (FVector2D::Distance(FVector2D(X, Y), FVector2D(Spot.X, Spot.Y)) < Radius + Spot.Z + 20.0f) return false;
		}
		// Keep floor props out of the door openings and the floor space in front of them.
		for (const SRStation::FGridRect& Door : Room.Doors)
		{
			const FVector DMin = SRStation::WorldMin(Door);
			const FVector DMax = SRStation::WorldMax(Door);
			const float NearX = FMath::Clamp(X, static_cast<float>(DMin.X) - 35.0f, static_cast<float>(DMax.X) + 35.0f);
			const float NearY = FMath::Clamp(Y, static_cast<float>(DMin.Y) - 35.0f, static_cast<float>(DMax.Y) + 35.0f);
			if (FVector2D::Distance(FVector2D(X, Y), FVector2D(NearX, NearY)) < Radius) return false;
		}
		if (Room.Role == SRStation::ERoomRole::Cargo)
		{
			// The 800 cm cargo bay shell sits in the room centre. Floor props stay in the
			// ring around it, clear of the shell walls.
			if (FMath::Abs(X - RoomCenterX) < 400.0f + 25.0f + Radius
				&& FMath::Abs(Y - RoomCenterY) < 400.0f + 25.0f + Radius) return false;
		}
		if (Room.Role == SRStation::ERoomRole::Reactor)
		{
			// The reactor stands in the room centre at the scanned fit offset. Floor props stay
			// clear of its footprint.
			if (FMath::Abs(X - (RoomCenterX + ReactorRoomOffsetX)) < ReactorHalfSizeX + 15.0f + Radius
				&& FMath::Abs(Y - (RoomCenterY + ReactorRoomOffsetY)) < ReactorHalfSizeY + 15.0f + Radius) return false;
		}
		return true;
	};
	auto TryFloorProp = [&](EStationProp Prop, FVector* OutSpot, FVector2D Near, float NearRadius) -> bool
	{
		const FVector Size = StationPropSize(Prop);
		const float Radius = FMath::Max(Size.X, Size.Y) * 0.5f;
		for (int32 Attempt = 0; Attempt < 18; ++Attempt)
		{
			float X;
			float Y;
			if (NearRadius > 0.0f && Attempt < 6)
			{
				const float Angle = Stream.FRandRange(0.0f, 360.0f) * PI / 180.0f;
				X = Near.X + FMath::Cos(Angle) * NearRadius;
				Y = Near.Y + FMath::Sin(Angle) * NearRadius;
			}
			else
			{
				X = Stream.FRandRange(Min.X + 130.0f + Radius, Max.X - 130.0f - Radius);
				Y = Stream.FRandRange(Min.Y + 130.0f + Radius, Max.Y - 130.0f - Radius);
			}
			if (X < Min.X + 110.0f + Radius || X > Max.X - 110.0f - Radius
				|| Y < Min.Y + 110.0f + Radius || Y > Max.Y - 110.0f - Radius)
			{
				continue;
			}
			if (FVector2D::Distance(FVector2D(X, Y), FVector2D(RoomCenterX, RoomCenterY)) < 190.0f) continue;
			if (!FloorSpotClear(X, Y, Radius)) continue;
			// Tables keep their long axis on Y (yaw 0 or 180) so the two chairs placed
			// later sit on the long sides and face the table.
			const float Yaw = Prop == EStationProp::Table
				? static_cast<float>(Stream.RandRange(0, 1) * 180)
				: static_cast<float>(Stream.RandRange(0, 3) * 90);
			if (SpawnStationProp(GetStationPropMesh(Prop), FVector(X, Y, 0.0f), Yaw, MakePropTag(Prop)))
			{
				PropSpots.Add(FVector(X, Y, Radius + 25.0f));
				if (OutSpot) *OutSpot = FVector(X, Y, 0.0f);
				return true;
			}
		}
		return false;
	};
	auto TryWallProp = [&](EStationProp Prop)
	{
		const FVector Size = StationPropSize(Prop);
		const float HalfD = Size.X * 0.5f;
		const float HalfW = Size.Y * 0.5f;
		const float MountZ = Prop == EStationProp::WallTerminal ? 108.0f : 0.0f;
		const int32 FirstSide = Stream.RandRange(0, 3);
		for (int32 Attempt = 0; Attempt < 4; ++Attempt)
		{
			const int32 Side = (FirstSide + Attempt) % 4;
			const bool bVerticalWall = Side < 2;
			const float AlongMin = (bVerticalWall ? Min.Y : Min.X) + 120.0f + HalfW;
			const float AlongMax = (bVerticalWall ? Max.Y : Max.X) - 120.0f - HalfW;
			if (AlongMax < AlongMin) continue;
			const int32 Slots = FMath::Max(1, FMath::FloorToInt((AlongMax - AlongMin) / (Size.Y + 90.0f)) + 1);
			const int32 StartSlot = Stream.RandRange(0, Slots - 1);
			for (int32 Step = 0; Step < Slots; ++Step)
			{
				const int32 Slot = (StartSlot + Step) % Slots;
				const float Along = Slots == 1 ? (AlongMin + AlongMax) * 0.5f
					: FMath::Lerp(AlongMin, AlongMax, static_cast<float>(Slot) / static_cast<float>(Slots - 1));
				if (IsDoorGap(Side, Along, HalfW + 55.0f)) continue;
				FVector Spot;
				float Yaw = 0.0f;
				switch (Side)
				{
				case 0: Spot = FVector(Min.X + WallInset + HalfD + 2.0f, Along, MountZ); Yaw = 0.0f; break;
				case 1: Spot = FVector(Max.X - WallInset - HalfD - 2.0f, Along, MountZ); Yaw = 180.0f; break;
				case 2: Spot = FVector(Along, Min.Y + WallInset + HalfD + 2.0f, MountZ); Yaw = 90.0f; break;
				default: Spot = FVector(Along, Max.Y - WallInset - HalfD - 2.0f, MountZ); Yaw = 270.0f; break;
				}
				bool bClear = true;
				const float ExtX = bVerticalWall ? HalfD : HalfW;
				const float ExtY = bVerticalWall ? HalfW : HalfD;
				for (const SRStation::FCoverPiece& Piece : Layout.Cover)
				{
					if (Piece.Room != RoomIndex) continue;
					if (FMath::Abs(Spot.X - Piece.Center.X) < Piece.Extent.X + ExtX + 35.0f
						&& FMath::Abs(Spot.Y - Piece.Center.Y) < Piece.Extent.Y + ExtY + 35.0f)
					{
						bClear = false;
						break;
					}
				}
				const float Radius = FMath::Max(HalfD, HalfW) + 25.0f;
				for (int32 Index = 0; bClear && Index < Taken.Num(); ++Index)
				{
					if (FVector::DistSquared2D(FVector(Spot.X, Spot.Y, 0.0f), Taken[Index]) < FMath::Square(Radius + 110.0f)) bClear = false;
				}
				for (int32 Index = 0; bClear && Index < PropSpots.Num(); ++Index)
				{
					if (FVector2D::Distance(FVector2D(Spot.X, Spot.Y), FVector2D(PropSpots[Index].X, PropSpots[Index].Y)) < Radius + PropSpots[Index].Z + 20.0f) bClear = false;
				}
				if (bClear && Room.Role == SRStation::ERoomRole::Cargo)
				{
					// Keep wall props clear of the 800 cm cargo bay shell in the room centre.
					if (FMath::Abs(Spot.X - RoomCenterX) < 400.0f + ExtX + 15.0f
						&& FMath::Abs(Spot.Y - RoomCenterY) < 400.0f + ExtY + 15.0f) bClear = false;
				}
				if (!bClear) continue;
				if (SpawnStationProp(GetStationPropMesh(Prop), Spot, Yaw, MakePropTag(Prop)))
				{
					PropSpots.Add(FVector(Spot.X, Spot.Y, Radius));
					return;
				}
			}
		}
	};

	struct FPropNeed
	{
		EStationProp Prop;
		int32 Count;
	};
	TArray<FPropNeed> WallNeeds;
	TArray<FPropNeed> FloorNeeds;
	switch (Room.Role)
	{
	case SRStation::ERoomRole::Bridge:
		WallNeeds = { {EStationProp::ConsoleDesk, 1}, {EStationProp::Terminal, 2}, {EStationProp::ServerRack, 1}, {EStationProp::Locker, 1}, {EStationProp::WallTerminal, 1} };
		// The table seats two chairs on its long sides below.
		FloorNeeds = { {EStationProp::Table, 1}, {EStationProp::Crate, 1} };
		break;
	case SRStation::ERoomRole::Engineering:
		WallNeeds = { {EStationProp::Workbench, 1}, {EStationProp::ServerRack, 1}, {EStationProp::Terminal, 1}, {EStationProp::Shelf, 1}, {EStationProp::Locker, 1}, {EStationProp::WallTerminal, 1} };
		FloorNeeds = { {EStationProp::Crate, 2}, {EStationProp::Barrel, 1} };
		break;
	case SRStation::ERoomRole::Medical:
		WallNeeds = { {EStationProp::MedCabinet, 2}, {EStationProp::Terminal, 1}, {EStationProp::Shelf, 1}, {EStationProp::Locker, 1}, {EStationProp::WallTerminal, 1} };
		FloorNeeds = { {EStationProp::Table, 1}, {EStationProp::Medkit, 1}, {EStationProp::Crate, 1} };
		break;
	case SRStation::ERoomRole::Hangar:
		WallNeeds = { {EStationProp::Locker, 1}, {EStationProp::Workbench, 1}, {EStationProp::Shelf, 1}, {EStationProp::Terminal, 1} };
		FloorNeeds = { {EStationProp::CargoContainer, 1}, {EStationProp::Crate, 2}, {EStationProp::Barrel, 2}, {EStationProp::FloorLamp, 1}, {EStationProp::PipeBundle, 1} };
		break;
	case SRStation::ERoomRole::Barracks:
		WallNeeds = { {EStationProp::Bunk, 2}, {EStationProp::Locker, 2}, {EStationProp::Shelf, 1}, {EStationProp::Terminal, 1} };
		FloorNeeds = { {EStationProp::Table, 1}, {EStationProp::Crate, 1} };
		break;
	case SRStation::ERoomRole::Cargo:
		WallNeeds = { {EStationProp::Shelf, 1}, {EStationProp::Locker, 1}, {EStationProp::Terminal, 1} };
		FloorNeeds = { {EStationProp::CargoContainer, 2}, {EStationProp::Crate, 2}, {EStationProp::Barrel, 2}, {EStationProp::AmmoCrate, 1} };
		break;
	case SRStation::ERoomRole::Armory:
		WallNeeds = { {EStationProp::Locker, 2}, {EStationProp::Workbench, 1}, {EStationProp::Terminal, 1}, {EStationProp::Shelf, 1} };
		FloorNeeds = { {EStationProp::Crate, 2}, {EStationProp::AmmoCrate, 2}, {EStationProp::Table, 1} };
		break;
	case SRStation::ERoomRole::Galley:
		WallNeeds = { {EStationProp::GalleyCounter, 1}, {EStationProp::Shelf, 1}, {EStationProp::Locker, 1}, {EStationProp::Terminal, 1} };
		FloorNeeds = { {EStationProp::Table, 2}, {EStationProp::Crate, 1} };
		break;
	case SRStation::ERoomRole::Reactor:
		WallNeeds = { {EStationProp::ServerRack, 2}, {EStationProp::ConsoleDesk, 1}, {EStationProp::Terminal, 1}, {EStationProp::Locker, 1}, {EStationProp::WallTerminal, 1} };
		FloorNeeds = { {EStationProp::Crate, 1}, {EStationProp::Barrel, 1}, {EStationProp::PipeBundle, 1}, {EStationProp::FloorLamp, 1} };
		break;
	default:
		break;
	}

	for (const FPropNeed& Need : WallNeeds)
	{
		for (int32 Index = 0; Index < Need.Count; ++Index)
		{
			TryWallProp(Need.Prop);
		}
	}
	for (const FPropNeed& Need : FloorNeeds)
	{
		for (int32 Index = 0; Index < Need.Count; ++Index)
		{
			FVector Placed = FVector::ZeroVector;
			if (Need.Prop == EStationProp::Table && TryFloorProp(Need.Prop, &Placed, FVector2D::ZeroVector, 0.0f))
			{
				// Seat chairs on the two long sides of the table, facing it. Set the table
				// spot aside first so its spacing check does not reject the chairs that
				// belong at the table edge; put it back after the chairs are placed.
				const FVector TableSpot = PropSpots.Pop();
				// Seat chairs on the two long sides of the table, facing it.
				const float ChairRadius = FMath::Max(StationPropSize(EStationProp::Chair).X, StationPropSize(EStationProp::Chair).Y) * 0.5f;
				const float Offset = StationPropSize(EStationProp::Table).Y * 0.5f + ChairRadius + 14.0f;
				for (int32 Side = 0; Side < 2; ++Side)
				{
					const float X = Placed.X;
					const float Y = Placed.Y + (Side == 0 ? Offset : -Offset);
					if (X < Min.X + 110.0f + ChairRadius || X > Max.X - 110.0f - ChairRadius
						|| Y < Min.Y + 110.0f + ChairRadius || Y > Max.Y - 110.0f - ChairRadius)
					{
						continue;
					}
					if (!FloorSpotClear(X, Y, ChairRadius)) continue;
					const float Yaw = Side == 0 ? 270.0f : 90.0f;
					if (SpawnStationProp(GetStationPropMesh(EStationProp::Chair), FVector(X, Y, 0.0f), Yaw, MakePropTag(EStationProp::Chair)))
					{
						PropSpots.Add(FVector(X, Y, ChairRadius + 25.0f));
					}
				}
				PropSpots.Add(TableSpot);
				continue;
			}
			TryFloorProp(Need.Prop, nullptr, FVector2D::ZeroVector, 0.0f);
		}
	}
}

void ASRStationGenerator::AddStationPropsPass(const SRStation::FLayout& Layout, const TArray<FVector>& Taken)
{
	if (!SphereMesh)
	{
		return;
	}
	TArray<FVector> PropSpots;
	for (int32 RoomIndex = 0; RoomIndex < Layout.Rooms.Num(); ++RoomIndex)
	{
		PlaceRoomProps(Layout, RoomIndex, PropSpots, Taken);
	}

	FRandomStream Stream(Layout.Seed * 7919 + 313);
	static const EStationProp CorridorProps[] = {
		EStationProp::Crate, EStationProp::Barrel, EStationProp::PipeBundle, EStationProp::FloorLamp
	};
	auto TryCorridorProp = [&](const FVector& Min, const FVector& Max, bool bAlongX, bool bPlusSide, float Along)
	{
		const EStationProp Prop = CorridorProps[Stream.RandRange(0, 3)];
		const UStaticMesh* MeshCheck = GetStationPropMesh(Prop);
		if (!MeshCheck)
		{
			return;
		}
		const FVector Size = StationPropSize(Prop);
		const float HalfD = Size.X * 0.5f;
		const float HalfW = Size.Y * 0.5f;
		FVector Spot;
		float Yaw = 0.0f;
		// Corridor kit side walls are 15 cm thick (block half 250 cm minus 15 cm shell),
		// so the inner wall face is 15 cm from the cell edge. Keep a 2 cm gap.
		const float Inset = 17.0f + HalfD;
		if (bAlongX)
		{
			Spot = bPlusSide ? FVector(Along, Max.Y - Inset, 0.0f) : FVector(Along, Min.Y + Inset, 0.0f);
			Yaw = bPlusSide ? 270.0f : 90.0f;
		}
		else
		{
			Spot = bPlusSide ? FVector(Max.X - Inset, Along, 0.0f) : FVector(Min.X + Inset, Along, 0.0f);
			Yaw = bPlusSide ? 180.0f : 0.0f;
		}
		const float Radius = FMath::Max(HalfD, HalfW) + 25.0f;
		for (const FVector& SpotTaken : Taken)
		{
			if (FVector::DistSquared2D(Spot, SpotTaken) < FMath::Square(Radius + 120.0f)) return;
		}
		for (const FVector& Other : PropSpots)
		{
			if (FVector2D::Distance(FVector2D(Spot.X, Spot.Y), FVector2D(Other.X, Other.Y)) < Radius + Other.Z + 20.0f) return;
		}
		if (SpawnStationProp(GetStationPropMesh(Prop), Spot, Yaw,
			FName(*FString::Printf(TEXT("StationProp_%s"), StationPropName(Prop)))))
		{
			PropSpots.Add(FVector(Spot.X, Spot.Y, Radius));
		}
	};

	for (const SRStation::FCorridor& Corridor : Layout.Corridors)
	{
		if (Corridor.CellList.Num() > 0)
		{
			if (Corridor.CellList.Num() < 2) continue;
			const TSet<FIntPoint> CellSet(Corridor.CellList);
			const FIntPoint Cell = Corridor.CellList[Corridor.CellList.Num() / 2];
			const FVector Min = SRStation::WorldMin(SRStation::CellRect(Cell));
			const FVector Max = SRStation::WorldMax(SRStation::CellRect(Cell));
			static const FIntPoint Deltas[] = { FIntPoint(0, 1), FIntPoint(1, 0), FIntPoint(0, -1), FIntPoint(-1, 0) };
			for (int32 Step = 0; Step < 4; ++Step)
			{
				const FIntPoint Delta = Deltas[(Stream.RandRange(0, 3) + Step) % 4];
				const FIntPoint Neighbor = Cell + Delta;
				if (CellSet.Contains(Neighbor) || SRStation::IsLayoutDoorCell(Layout.Rooms, Neighbor)
					|| SRStation::IsLayoutRoomCell(Layout.Rooms, Neighbor))
				{
					continue;
				}
				const bool bAlongX = Delta.X != 0;
				const bool bPlusSide = Delta.X > 0 || Delta.Y > 0;
				TryCorridorProp(Min, Max, bAlongX, bPlusSide, bAlongX ? (Min.X + Max.X) * 0.5f : (Min.Y + Max.Y) * 0.5f);
				break;
			}
			continue;
		}
		if (Corridor.AirlockCells.Num() > 0) continue;
		const FVector Min = SRStation::WorldMin(Corridor.Cells);
		const FVector Max = SRStation::WorldMax(Corridor.Cells);
		const bool bAlongX = (Max.X - Min.X) >= (Max.Y - Min.Y);
		const float Length = bAlongX ? (Max.X - Min.X) : (Max.Y - Min.Y);
		if (Length < 1400.0f) continue;
		const bool bPlusSide = Stream.RandRange(0, 1) != 0;
		for (int32 SpotIndex = 0; SpotIndex < 2; ++SpotIndex)
		{
			const float Along = bAlongX
				? FMath::Lerp(Min.X + 160.0f, Max.X - 160.0f, SpotIndex == 0 ? 0.3f : 0.7f)
				: FMath::Lerp(Min.Y + 160.0f, Max.Y - 160.0f, SpotIndex == 0 ? 0.3f : 0.7f);
			TryCorridorProp(Min, Max, bAlongX, bPlusSide, Along);
		}
	}
}

UPointLightComponent* ASRStationGenerator::SpawnStationLight(const FVector& Center, float Intensity, float Radius,
	const FLinearColor& Color, bool bFlicker)
{
	UPointLightComponent* Light = NewObject<UPointLightComponent>(this);
	if (!Light)
	{
		return nullptr;
	}
	Light->SetMobility(EComponentMobility::Movable);
	Light->SetupAttachment(Root);
	Light->RegisterComponent();
	Light->SetWorldLocation(GetActorTransform().TransformPosition(Center));
	Light->SetIntensity(Intensity);
	Light->SetAttenuationRadius(Radius);
	Light->SetLightColor(Color);
	Light->SetCastShadows(false);
	Lights.Add(Light);
	if (bFlicker)
	{
		// The flicker pattern depends only on the light number and the seed, so the host and
		// every client that rebuilds the same snapshot get the same pattern.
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
	return Light;
}

void ASRStationGenerator::AddLight(const FVector& Center, float Intensity, float Radius, const FLinearColor& Color)
{
	const int32 LightNumber = Lights.Num() + 1;
	const bool bFlicker = !bCorporate && ((LightNumber + FMath::Abs(BuiltSeed)) % 5 == 0);
	SpawnStationLight(Center, Intensity, Radius, Color, bFlicker);
}

void ASRStationGenerator::RebuildLightsFromGeometrySnapshot()
{
	for (UPointLightComponent* Light : Lights)
	{
		if (Light)
		{
			Light->DestroyComponent();
		}
	}
	Lights.Reset();
	FlickerLights.Reset();
	Lights.Reserve(GeometrySnapshot.StationLights.Num());
	for (const FSRStationLightSnapshot& SnapshotLight : GeometrySnapshot.StationLights)
	{
		SpawnStationLight(SnapshotLight.Center, SnapshotLight.Intensity, SnapshotLight.Radius, SnapshotLight.Color,
			SnapshotLight.bFlicker && !bCorporate);
	}
	UE_LOG(LogAetherwakeEmpires, Warning,
		TEXT("[Station] client rebuilt %d lights from replicated geometry (%d flicker)."),
		Lights.Num(), FlickerLights.Num());
}

void ASRStationGenerator::ClearVisualPasses()
{
	for (UStaticMeshComponent* VisualPart : VisualCorridorMeshes)
	{
		if (VisualPart)
		{
			VisualPart->DestroyComponent();
		}
	}
	VisualCorridorMeshes.Reset();
	for (UInstancedStaticMeshComponent* VisualPart : VisualRoomMeshes)
	{
		if (VisualPart)
		{
			VisualPart->DestroyComponent();
		}
	}
	VisualRoomMeshes.Reset();
	for (UStaticMeshComponent* VisualPart : VisualCargoBayMeshes)
	{
		if (VisualPart)
		{
			VisualPart->DestroyComponent();
		}
	}
	VisualCargoBayMeshes.Reset();
	for (UStaticMeshComponent* DamagePart : DamageMeshes)
	{
		if (DamagePart)
		{
			DamagePart->DestroyComponent();
		}
	}
	DamageMeshes.Reset();
	for (UStaticMeshComponent* PropPart : StationPropMeshes)
	{
		if (PropPart)
		{
			PropPart->DestroyComponent();
		}
	}
	StationPropMeshes.Reset();
	for (UStaticMeshComponent* BloodPart : BloodSplats)
	{
		if (BloodPart)
		{
			BloodPart->DestroyComponent();
		}
	}
	BloodSplats.Reset();
	for (UStaticMeshComponent* GrimePart : GrimeMeshes)
	{
		if (GrimePart)
		{
			GrimePart->DestroyComponent();
		}
	}
	GrimeMeshes.Reset();
	GrimeTintMaterials.Reset();
	BloodTintMaterials.Reset();
	GrimeKitMaterials.Reset();
	GrimeKitSources.Reset();
}

void ASRStationGenerator::RebuildVisualPassesFromSeed()
{
	// A client does not get the parts, only the seed. Every visual pass is deterministic from
	// the layout and the generator settings, so the client rebuilds the layout from the
	// replicated seed and runs the same visual passes as the host: station props, blood splats,
	// grime, alien damage, corridor kit, room panels, cargo bay shells and reactors. The props pass keeps
	// clear of the room battery, weapon bench and loot crate spots, so the client builds the same
	// spot list from the layout first. The live blast doors are not made here: they come from
	// GeometrySnapshot.AirlockDoors.
	ClearVisualPasses();
	const SRStation::FLayout Layout = SRStation::GenerateLayout(GeometrySnapshot.Seed);
	const FStationFixtureSpots FixtureSpots = BuildStationFixtureSpots(Layout);
	AddStationPropsPass(Layout, FixtureSpots.Taken);
	AddBloodSplatsPass(Layout);
	AddGrimePass(Layout);
	AddAlienDamagePass(Layout);
	AddVisualCorridorPass(Layout);
	AddVisualRoomPass(Layout);
	AddVisualCargoBayPass(Layout);
	AddVisualReactorPass(Layout);
	UE_LOG(LogAetherwakeEmpires, Warning,
		TEXT("[Station] client rebuilt visual passes from seed %d: %d corridor kit parts, %d room panel instances, %d cargo bay shells, %d reactors, %d alien damage meshes, %d station props, %d blood splat meshes, %d grime meshes."),
		GeometrySnapshot.Seed, VisualCorridorMeshes.Num(), GetVisualRoomInstanceCount(), VisualCargoBayMeshes.Num(), VisualReactorMeshes.Num(), DamageMeshes.Num(),
		StationPropMeshes.Num(), BloodSplats.Num(), GrimeMeshes.Num());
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

TArray<float> ASRStationGenerator::GetLightBaseIntensities() const
{
	TArray<float> Intensities;
	Intensities.Reserve(Lights.Num());
	for (const UPointLightComponent* Light : Lights)
	{
		if (!Light || !Light->IsRegistered())
		{
			continue;
		}
		float Base = Light->Intensity;
		for (const FFlickerLight& Flicker : FlickerLights)
		{
			if (Flicker.Light == Light)
			{
				Base = Flicker.BaseIntensity;
				break;
			}
		}
		Intensities.Add(Base);
	}
	return Intensities;
}

TArray<float> ASRStationGenerator::GetLightRadii() const
{
	TArray<float> Radii;
	Radii.Reserve(Lights.Num());
	for (const UPointLightComponent* Light : Lights)
	{
		if (Light && Light->IsRegistered())
		{
			Radii.Add(Light->AttenuationRadius);
		}
	}
	return Radii;
}

TArray<int32> ASRStationGenerator::GetFlickerLightIndices() const
{
	TArray<int32> Indices;
	Indices.Reserve(FlickerLights.Num());
	for (const FFlickerLight& Flicker : FlickerLights)
	{
		int32 Index = INDEX_NONE;
		for (int32 LightIndex = 0; LightIndex < Lights.Num(); ++LightIndex)
		{
			if (Lights[LightIndex] == Flicker.Light)
			{
				Index = LightIndex;
				break;
			}
		}
		Indices.Add(Index);
	}
	return Indices;
}

TArray<float> ASRStationGenerator::GetFlickerLightIntensities() const
{
	TArray<float> Intensities;
	Intensities.Reserve(FlickerLights.Num());
	for (const FFlickerLight& Flicker : FlickerLights)
	{
		Intensities.Add(Flicker.Light && Flicker.Light->IsRegistered() ? Flicker.Light->Intensity : 0.0f);
	}
	return Intensities;
}

TArray<float> ASRStationGenerator::GetFlickerLightBaseIntensities() const
{
	TArray<float> Intensities;
	Intensities.Reserve(FlickerLights.Num());
	for (const FFlickerLight& Flicker : FlickerLights)
	{
		Intensities.Add(Flicker.BaseIntensity);
	}
	return Intensities;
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

int32 ASRStationGenerator::GetStationObjectiveCount() const
{
	int32 Count = 0;
	for (const ASRStationObjective* Objective : StationObjectives)
	{
		if (IsValid(Objective))
		{
			++Count;
		}
	}
	return Count;
}

int32 ASRStationGenerator::GetCompletedStationObjectiveCount() const
{
	int32 Count = 0;
	for (const ASRStationObjective* Objective : StationObjectives)
	{
		if (IsValid(Objective) && Objective->IsCompleted())
		{
			++Count;
		}
	}
	return Count;
}

TArray<FVector> ASRStationGenerator::GetStationObjectiveWorldLocations() const
{
	TArray<FVector> Locations;
	for (const ASRStationObjective* Objective : StationObjectives)
	{
		if (IsValid(Objective))
		{
			Locations.Add(Objective->GetActorLocation());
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

void ASRStationGenerator::SpawnStationObjective(const FVector& LocalLocation, const SRStation::FRoom& Room, int32 RoomIndex)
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
	if (ASRStationObjective* Objective = World->SpawnActor<ASRStationObjective>(
		ASRStationObjective::StaticClass(), SpawnTransform, SpawnParams))
	{
		Objective->InitObjective(Room.Role, RoomIndex);
		StationObjectives.Add(Objective);
	}
}

void ASRStationGenerator::ApplyStationCoverLook(ASRCoverActor* Cover, bool bCorporateLook)
{
	if (!Cover || !Cover->CoverMesh)
	{
		return;
	}
	Cover->CoverMesh->ComponentTags.AddUnique(TEXT("StationCover"));
	// Same surface tint the cover boxes used to carry.
	if (bCorporateLook)
	{
		if (UMaterialInstanceDynamic* Tint = GetSurfaceTint(3))
		{
			Cover->CoverMesh->SetMaterial(0, Tint);
		}
		Cover->CoverMesh->ComponentTags.AddUnique(TEXT("CorporateSurface"));
		Cover->CoverMesh->ComponentTags.AddUnique(TEXT("CorporateCover"));
	}
	else
	{
		if (UMaterialInstanceDynamic* RustyCover = GetDerelictSurfaceTint(3))
		{
			Cover->CoverMesh->SetMaterial(0, RustyCover);
		}
		Cover->CoverMesh->ComponentTags.AddUnique(TEXT("RustySurface"));
		Cover->CoverMesh->ComponentTags.AddUnique(TEXT("RustyCover"));
	}
}

void ASRStationGenerator::SpawnStationCover(const SRStation::FLayout& Layout, int32 PieceIndex)
{
	UWorld* World = GetWorld();
	if (!World || !Layout.Cover.IsValidIndex(PieceIndex))
	{
		return;
	}
	const SRStation::FCoverPiece& Piece = Layout.Cover[PieceIndex];
	if (!Layout.Rooms.IsValidIndex(Piece.Room))
	{
		return;
	}

	// The cover face normal (+X of the actor) points to the room centre, so the Marine can
	// take the piece from the open floor side: pieces near the Min Y wall face +Y, and so on.
	const SRStation::FRoom& Room = Layout.Rooms[Piece.Room];
	const FVector RoomMin = SRStation::WorldMin(Room.Cells);
	const FVector RoomMax = SRStation::WorldMax(Room.Cells);
	const FVector ToCentre((RoomMin.X + RoomMax.X) * 0.5f - Piece.Center.X,
		(RoomMin.Y + RoomMax.Y) * 0.5f - Piece.Center.Y, 0.0f);
	float Yaw = 0.0f;
	if (Piece.Extent.X > Piece.Extent.Y)
	{
		Yaw = ToCentre.Y >= 0.0f ? 90.0f : 270.0f;
	}
	else if (Piece.Extent.Y > Piece.Extent.X)
	{
		Yaw = ToCentre.X >= 0.0f ? 0.0f : 180.0f;
	}
	else
	{
		Yaw = FMath::Abs(ToCentre.X) >= FMath::Abs(ToCentre.Y)
			? (ToCentre.X >= 0.0f ? 0.0f : 180.0f)
			: (ToCentre.Y >= 0.0f ? 90.0f : 270.0f);
	}

	const FVector LocalLocation(Piece.Center.X, Piece.Center.Y, 0.0f);
	const FTransform SpawnTransform(GetActorRotation() + FRotator(0.0f, Yaw, 0.0f),
		GetActorTransform().TransformPosition(LocalLocation));
	FActorSpawnParameters SpawnParams;
	SpawnParams.Owner = this;
	SpawnParams.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	ASRCoverActor* Cover = World->SpawnActor<ASRCoverActor>(ASRCoverActor::StaticClass(), SpawnTransform, SpawnParams);
	if (!Cover)
	{
		return;
	}
	Cover->CoverHeight = Piece.Extent.Z * 2.0f;
	Cover->CoverHalfWidth = FMath::Max(Piece.Extent.X, Piece.Extent.Y);
	Cover->CoverDepth = FMath::Min(Piece.Extent.X, Piece.Extent.Y) * 2.0f;
	Cover->RebuildCoverMesh();
	// The look travels to clients on the cover actor, so the client copy gets the same tint
	// material and tags and not the engine default material.
	Cover->StationCoverLook = bCorporate ? ASRCoverActor::StationLookCorporate : ASRCoverActor::StationLookDerelict;
	ApplyStationCoverLook(Cover, bCorporate);
	CoverActors.Add(Cover);

	// The kit audit counts one cover part per piece; the actor above is that part now.
	SRStation::FPart& Record = BuiltParts.AddDefaulted_GetRef();
	Record.Box = FBox(Piece.Center - Piece.Extent, Piece.Center + Piece.Extent);
	Record.bCover = true;
}

void ASRStationGenerator::BuildLayout(const SRStation::FLayout& Layout)
{
	LoadStationMeshes();
	ClearParts();
	BuiltSeed = Layout.Seed;
	LayoutSeedForCrates = Layout.Seed;
	RoomCount = Layout.Rooms.Num();
	CorridorCount = Layout.Corridors.Num();

	const float HalfHeight = SRStation::RoomHeightCm * 0.5f;

	// Derelict stations use small pools of dim, muted, low-saturation colored light with dark gaps
	// between them, so the bright orange and green wash does not cover the rust and steel.
	// Corporate stations use normal bright white power and leave the rooms clean.
	static const FLinearColor CreepyPalette[] = {
		FLinearColor(0.88f, 0.42f, 0.38f),
		FLinearColor(0.52f, 0.78f, 0.44f),
		FLinearColor(0.90f, 0.76f, 0.50f),
		FLinearColor(0.66f, 0.46f, 0.74f)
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
	// Derelict pools are lower again (corridor 2500, was 3500 then 7000; room 3500, was 4000 then
	// 8000) so the rust reads as rusty metal and not as a blown-out orange or green ceiling.
	// Corporate power is unchanged.
	const float CorridorIntensity = bCorporate ? 8000.0f : 2500.0f;
	const float CorridorRadius = bCorporate ? 2000.0f : 1100.0f;
	const float RoomIntensity = bCorporate ? 6000.0f : 3500.0f;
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

		// Door gaps for each wall, as world intervals along that wall. A gap belongs only
		// to the wall the door is on, so the opposite wall stays closed.
		TArray<FVector2D> GapsMinX;
		TArray<FVector2D> GapsMaxX;
		TArray<FVector2D> GapsMinY;
		TArray<FVector2D> GapsMaxY;
		const float HalfDoorOpening = SRStation::DoorOpeningWidthCm * 0.5f;
		const float HalfThickness = SRStation::WallThicknessCm * 0.5f;
		const float HeaderHeight = FMath::Max(0.0f, SRStation::RoomHeightCm - SRStation::DoorOpeningHeightCm);
		for (const SRStation::FGridRect& Door : Room.Doors)
		{
			const float StartX = SRStation::CellToWorld(Door.Min.X);
			const float EndX = SRStation::CellToWorld(Door.Max.X + 1);
			const float StartY = SRStation::CellToWorld(Door.Min.Y);
			const float EndY = SRStation::CellToWorld(Door.Max.Y + 1);
			const float HeaderZ = SRStation::DoorOpeningHeightCm + HeaderHeight * 0.5f;
			const float HeaderHalfZ = HeaderHeight * 0.5f;
			if (SRStation::DoorIsOnVerticalWall(Door, Room.Cells))
			{
				const float CenterY = (StartY + EndY) * 0.5f;
				const bool bMinXWall = Door.Min.X == Room.Cells.Min.X;
				(bMinXWall ? GapsMinX : GapsMaxX).Add(FVector2D(CenterY - HalfDoorOpening, CenterY + HalfDoorOpening));
				if (HeaderHeight > 0.0f)
				{
					AddBox(FVector(bMinXWall ? Min.X : Max.X, CenterY, HeaderZ),
						FVector(HalfThickness, HalfDoorOpening, HeaderHalfZ), true, false);
				}
			}
			else
			{
				const float CenterX = (StartX + EndX) * 0.5f;
				const bool bMinYWall = Door.Min.Y == Room.Cells.Min.Y;
				(bMinYWall ? GapsMinY : GapsMaxY).Add(FVector2D(CenterX - HalfDoorOpening, CenterX + HalfDoorOpening));
				if (HeaderHeight > 0.0f)
				{
					AddBox(FVector(CenterX, bMinYWall ? Min.Y : Max.Y, HeaderZ),
						FVector(HalfDoorOpening, HalfThickness, HeaderHalfZ), true, false);
				}
			}
		}

		// A wall is a run of boxes that stops at each door gap. FixedCoord is the wall line on
		// the other axis, so a piece is a thin slab across that line.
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

		BuildWall(Min.X, Max.X, GapsMinY, Min.Y, true);
		BuildWall(Min.X, Max.X, GapsMaxY, Max.Y, true);
		BuildWall(Min.Y, Max.Y, GapsMinX, Min.X, false);
		BuildWall(Min.Y, Max.Y, GapsMaxX, Max.X, false);
	}

	// Cover pieces are live ASRCoverActor actors, so the Marine can snap to them in cover.
	for (int32 PieceIndex = 0; PieceIndex < Layout.Cover.Num(); ++PieceIndex)
	{
		SpawnStationCover(Layout, PieceIndex);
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
	// The client visual rebuild builds the same spot list from the layout for the props pass.
	FStationFixtureSpots FixtureSpots = BuildStationFixtureSpots(Layout);
	if (Layout.Rooms.IsValidIndex(FixtureSpots.BenchRoom))
	{
		SpawnWeaponBench(FixtureSpots.BenchSpot);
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
		SpawnLootCrate(FixtureSpots.CrateSpots[RoomIndex], LootCrates.Num(), Label);
	}

	// An active sector mission places one room-type objective in every generated room.
	if (SRSector::IsMissionMap(GetWorld()) && FSRSectorRuntimeState::Get().QuestStatus == ESRSectorQuestStatus::Active)
	{
		for (int32 RoomIndex = 0; RoomIndex < Layout.Rooms.Num(); ++RoomIndex)
		{
			if (FixtureSpots.ObjectiveSpots.IsValidIndex(RoomIndex))
			{
				SpawnStationObjective(FixtureSpots.ObjectiveSpots[RoomIndex], Layout.Rooms[RoomIndex], RoomIndex);
			}
		}
		if (StationObjectives.Num() > 0)
		{
			if (ASRGameMode* GameMode = Cast<ASRGameMode>(GetWorld()->GetAuthGameMode()))
			{
				GameMode->RegisterStationObjectives(StationObjectives.Num());
			}
		}
	}

	AddStationPropsPass(Layout, FixtureSpots.Taken);
	AddBloodSplatsPass(Layout);
	AddGrimePass(Layout);
	AddAlienDamagePass(Layout);
	AddVisualCorridorPass(Layout);
	AddKitReviewPass();
	AddVisualRoomPass(Layout);
	AddVisualCargoBayPass(Layout);
	AddVisualReactorPass(Layout);

	// Clients do not build the layout themselves. Send the collision geometry so the floor,
	// walls, ceilings and cover exist on every copy and a client cannot fall through the map.
	GeometrySnapshot.Seed = BuiltSeed;
	GeometrySnapshot.Rooms = RoomCount;
	GeometrySnapshot.Corridors = CorridorCount;
	GeometrySnapshot.bCorporate = bCorporate;
	GeometrySnapshot.Parts.Reset(BuiltParts.Num());
	for (const SRStation::FPart& Record : BuiltParts)
	{
		// Cover actors replicate on their own and carry their own blocking mesh, so sending a
		// cover box too would put a second copy of the cover collision on every client.
		if (Record.bCover)
		{
			continue;
		}
		FSRStationPartSnapshot& SnapshotPart = GeometrySnapshot.Parts.AddDefaulted_GetRef();
		SnapshotPart.Center = (Record.Box.Min + Record.Box.Max) * 0.5f;
		SnapshotPart.Extent = (Record.Box.Max - Record.Box.Min) * 0.5f;
		SnapshotPart.bWall = Record.bWall;
		SnapshotPart.bCover = Record.bCover;
	}
	GeometrySnapshot.AirlockDoors.Reset(AirlockDoors.Num());
	for (int32 Index = 0; Index < AirlockDoors.Num(); ++Index)
	{
		if (!AirlockDoors[Index] || !AirlockDoorClosedLocations.IsValidIndex(Index))
		{
			continue;
		}
		FSRStationAirlockDoorSnapshot& SnapshotDoor = GeometrySnapshot.AirlockDoors.AddDefaulted_GetRef();
		SnapshotDoor.BaseLocation = AirlockDoorClosedLocations[Index];
		SnapshotDoor.Yaw = AirlockDoors[Index]->GetComponentRotation().Yaw;
	}
	// Send the point lights so clients make their own light parts and run the same flicker.
	GeometrySnapshot.StationLights.Reset(Lights.Num());
	const FTransform ToActor = GetActorTransform().Inverse();
	for (UPointLightComponent* Light : Lights)
	{
		if (!Light)
		{
			continue;
		}
		float BaseIntensity = Light->Intensity;
		bool bFlicker = false;
		for (const FFlickerLight& Flicker : FlickerLights)
		{
			if (Flicker.Light == Light)
			{
				BaseIntensity = Flicker.BaseIntensity;
				bFlicker = true;
				break;
			}
		}
		FSRStationLightSnapshot& SnapshotLight = GeometrySnapshot.StationLights.AddDefaulted_GetRef();
		SnapshotLight.Center = ToActor.TransformPosition(Light->GetComponentLocation());
		SnapshotLight.Intensity = BaseIntensity;
		SnapshotLight.Radius = Light->AttenuationRadius;
		SnapshotLight.Color = Light->GetLightColor();
		SnapshotLight.bFlicker = bFlicker;
	}
	ForceNetUpdate();
}
