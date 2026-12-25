#include "Tests/SRStationSeedCheck.h"

#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "HAL/PlatformMisc.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "AetherwakeEmpires.h"
#include "NavigationData.h"
#include "NavigationPath.h"
#include "NavigationSystem.h"
#include "NavMesh/NavMeshBoundsVolume.h"
#include "NavMesh/RecastNavMesh.h"
#include "Station/SRStationGenerator.h"
#include "Station/SRStationLayout.h"

namespace
{
	constexpr int32 CorridorOpenPlusY = 1;
	constexpr int32 CorridorOpenPlusX = 2;
	constexpr int32 CorridorOpenMinusY = 4;
	constexpr int32 CorridorOpenMinusX = 8;

	/** Module placement counts for the six rebuilt playable station kit meshes. */
	struct FKitModulePresence
	{
		int32 Straight = 0;
		int32 Corner = 0;
		int32 Tee = 0;
		int32 Cross = 0;
		int32 Airlock = 0;
		int32 CargoBay = 0;
	};

	/** Count the kit modules a layout places, using the same rules as the visual corridor pass. */
	void CountKitModulePresence(const SRStation::FLayout& Layout, FKitModulePresence& Out)
	{
		Out = FKitModulePresence();
		TSet<FIntPoint> CorridorCells;
		for (const SRStation::FCorridor& Corridor : Layout.Corridors)
		{
			TArray<FIntPoint> Cells;
			SRStation::CorridorCells(Corridor, Cells);
			for (const FIntPoint& Cell : Cells)
			{
				CorridorCells.Add(Cell);
			}
			for (const FIntPoint& Cell : Corridor.AirlockCells)
			{
				if (CorridorCells.Contains(Cell))
				{
					++Out.Airlock;
				}
			}
		}
		TSet<FIntPoint> DoorCells;
		for (const SRStation::FRoom& Room : Layout.Rooms)
		{
			if (Room.Role == SRStation::ERoomRole::Cargo)
			{
				++Out.CargoBay;
			}
			for (const SRStation::FGridRect& Door : Room.Doors)
			{
				for (int32 Y = Door.Min.Y; Y <= Door.Max.Y; ++Y)
				{
					for (int32 X = Door.Min.X; X <= Door.Max.X; ++X)
					{
						DoorCells.Add(FIntPoint(X, Y));
					}
				}
			}
		}
		for (const FIntPoint& Cell : CorridorCells)
		{
			auto IsOpen = [&CorridorCells, &DoorCells, &Cell](const FIntPoint& Delta)
			{
				const FIntPoint Neighbor = Cell + Delta;
				return CorridorCells.Contains(Neighbor) || DoorCells.Contains(Neighbor);
			};
			int32 Openings = 0;
			Openings |= IsOpen(FIntPoint(0, 1)) ? CorridorOpenPlusY : 0;
			Openings |= IsOpen(FIntPoint(1, 0)) ? CorridorOpenPlusX : 0;
			Openings |= IsOpen(FIntPoint(0, -1)) ? CorridorOpenMinusY : 0;
			Openings |= IsOpen(FIntPoint(-1, 0)) ? CorridorOpenMinusX : 0;
			const int32 Count = FMath::CountBits(static_cast<uint32>(Openings));
			if (Count == 4)
			{
				++Out.Cross;
			}
			else if (Count == 3)
			{
				++Out.Tee;
			}
			else if (Count == 2 && Openings != (CorridorOpenPlusY | CorridorOpenMinusY)
				&& Openings != (CorridorOpenPlusX | CorridorOpenMinusX))
			{
				++Out.Corner;
			}
			else
			{
				++Out.Straight;
			}
		}
	}

	/** Count corridor cells that form a corner (two side openings) or a T junction (three openings). */
	void CountCorridorCellShapes(const SRStation::FLayout& Layout, int32& OutCornerCells, int32& OutTCells)
	{
		OutCornerCells = 0;
		OutTCells = 0;
		TSet<FIntPoint> CorridorCells;
		for (const SRStation::FCorridor& Corridor : Layout.Corridors)
		{
			TArray<FIntPoint> Cells;
			SRStation::CorridorCells(Corridor, Cells);
			for (const FIntPoint& Cell : Cells)
			{
				CorridorCells.Add(Cell);
			}
		}
		TSet<FIntPoint> DoorCells;
		for (const SRStation::FRoom& Room : Layout.Rooms)
		{
			for (const SRStation::FGridRect& Door : Room.Doors)
			{
				for (int32 Y = Door.Min.Y; Y <= Door.Max.Y; ++Y)
				{
					for (int32 X = Door.Min.X; X <= Door.Max.X; ++X)
					{
						DoorCells.Add(FIntPoint(X, Y));
					}
				}
			}
		}
		for (const FIntPoint& Cell : CorridorCells)
		{
			auto IsOpen = [&CorridorCells, &DoorCells, &Cell](const FIntPoint& Delta)
			{
				const FIntPoint Neighbor = Cell + Delta;
				return CorridorCells.Contains(Neighbor) || DoorCells.Contains(Neighbor);
			};
			int32 Openings = 0;
			Openings |= IsOpen(FIntPoint(0, 1)) ? CorridorOpenPlusY : 0;
			Openings |= IsOpen(FIntPoint(1, 0)) ? CorridorOpenPlusX : 0;
			Openings |= IsOpen(FIntPoint(0, -1)) ? CorridorOpenMinusY : 0;
			Openings |= IsOpen(FIntPoint(-1, 0)) ? CorridorOpenMinusX : 0;
			const int32 Count = FMath::CountBits(static_cast<uint32>(Openings));
			if (Count == 3)
			{
				++OutTCells;
			}
			else if (Count == 2 && Openings != (CorridorOpenPlusY | CorridorOpenMinusY)
				&& Openings != (CorridorOpenPlusX | CorridorOpenMinusX))
			{
				++OutCornerCells;
			}
		}
	}

	/** Result of the CargoBay mesh placement audit for one layout. */
	struct FCargoPlacementAudit
	{
		int32 Rooms = 0;
		int32 OptionalRooms = 0;
		int32 Problems = 0;
		float MaxCenterErrorCm = 0.0f;
		FString FirstProblem;
	};

	/**
	 * Every Cargo room, including optional rooms converted to Cargo after placement, must
	 * have one live CargoBay mesh at the centre of its room cells. A destroyed or
	 * unregistered component counts as a bad placement, not as a mesh at its last spot.
	 */
	void AuditCargoBayPlacement(const SRStation::FLayout& Layout, const ASRStationGenerator* Generator,
		FCargoPlacementAudit& Out)
	{
		Out = FCargoPlacementAudit();
		if (!Generator)
		{
			return;
		}
		TArray<FVector> ExpectedCargoCenters;
		for (const SRStation::FRoom& Room : Layout.Rooms)
		{
			if (Room.Role != SRStation::ERoomRole::Cargo)
			{
				continue;
			}
			++Out.Rooms;
			if (!Room.bGuaranteed)
			{
				++Out.OptionalRooms;
			}
			const float MinX = SRStation::CellToWorld(Room.Cells.Min.X);
			const float MaxX = SRStation::CellToWorld(Room.Cells.Max.X + 1);
			const float MinY = SRStation::CellToWorld(Room.Cells.Min.Y);
			const float MaxY = SRStation::CellToWorld(Room.Cells.Max.Y + 1);
			ExpectedCargoCenters.Add(FVector((MinX + MaxX) * 0.5f, (MinY + MaxY) * 0.5f, -15.0f));
		}
		if (ExpectedCargoCenters.Num() == 0)
		{
			return;
		}
		const TArray<TObjectPtr<UStaticMeshComponent>>& CargoMeshes = Generator->GetVisualCargoBayMeshes();
		TArray<bool> MatchedCargoCenters;
		MatchedCargoCenters.Init(false, ExpectedCargoCenters.Num());
		const FTransform GeneratorTransform = Generator->GetActorTransform();
		for (const UStaticMeshComponent* Comp : CargoMeshes)
		{
			const bool bLive = Comp && Comp->IsRegistered() && !Comp->IsBeingDestroyed();
			const FString MeshName = Comp && Comp->GetStaticMesh()
				? Comp->GetStaticMesh()->GetName() : FString(TEXT("None"));
			const FVector Local = Comp
				? GeneratorTransform.InverseTransformPosition(Comp->GetComponentLocation()) : FVector::ZeroVector;
			int32 MatchIndex = INDEX_NONE;
			float BestError = TNumericLimits<float>::Max();
			for (int32 Candidate = 0; Candidate < ExpectedCargoCenters.Num(); ++Candidate)
			{
				if (MatchedCargoCenters[Candidate])
				{
					continue;
				}
				const FVector Delta = Local - ExpectedCargoCenters[Candidate];
				const float Error = FVector2D(Delta.X, Delta.Y).Size();
				if (Error < BestError)
				{
					BestError = Error;
					MatchIndex = Candidate;
				}
			}
			const bool bCenterOk = bLive && MatchIndex != INDEX_NONE && BestError <= 1.0f;
			const bool bHeightOk = bLive && MatchIndex != INDEX_NONE
				&& FMath::Abs(Local.Z - ExpectedCargoCenters[MatchIndex].Z) <= 1.0f;
			const bool bMeshOk = bLive && MeshName == TEXT("SM_Env_Station_CargoBay");
			if (bCenterOk)
			{
				MatchedCargoCenters[MatchIndex] = true;
				Out.MaxCenterErrorCm = FMath::Max(Out.MaxCenterErrorCm, BestError);
			}
			if (!bLive || !bCenterOk || !bHeightOk || !bMeshOk)
			{
				++Out.Problems;
				if (Out.FirstProblem.IsEmpty())
				{
					const FVector Expected = MatchIndex != INDEX_NONE
						? ExpectedCargoCenters[MatchIndex] : FVector(-99999.0f);
					Out.FirstProblem = FString::Printf(
						TEXT("seed %d: cargo mesh %s at (%.1f,%.1f,%.1f), expected (%.1f,%.1f,%.1f), error %.2f%s"),
						Layout.Seed, *MeshName, Local.X, Local.Y, Local.Z, Expected.X, Expected.Y, Expected.Z, BestError,
						bLive ? TEXT("") : TEXT(", not registered"));
				}
			}
		}
		for (int32 Candidate = 0; Candidate < ExpectedCargoCenters.Num(); ++Candidate)
		{
			if (!MatchedCargoCenters[Candidate])
			{
				++Out.Problems;
				if (Out.FirstProblem.IsEmpty())
				{
					Out.FirstProblem = FString::Printf(
						TEXT("seed %d: no cargo mesh at room centre (%.1f,%.1f,%.1f)"), Layout.Seed,
						ExpectedCargoCenters[Candidate].X, ExpectedCargoCenters[Candidate].Y,
						ExpectedCargoCenters[Candidate].Z);
				}
			}
		}
	}

	/** Result of the station prop placement audit: walls, doorways and the cargo bay shell. */
	struct FPropPlacementAudit
	{
		int32 Props = 0;
		int32 RoomProps = 0;
		int32 CorridorProps = 0;
		int32 WallClips = 0;
		int32 DoorBlocks = 0;
		int32 CargoShellTouches = 0;
		int32 Unplaced = 0;
		FString FirstProblem;
	};

	/**
	 * Prop placement rules for one layout. Every prop must stay inside its room or corridor
	 * walls, clear of the room doorways and clear of the 800 cm cargo bay shell in a Cargo
	 * room. Room walls are 18 cm thick and centred on the room boundary, so the inner face
	 * is 9 cm inside it. Corridor walls are 15 cm thick, so the inner face is 15 cm inside
	 * the cell edge. A doorway zone is the 336 cm opening, 200 cm deep into the room.
	 */
	void AuditPropPlacement(const SRStation::FLayout& Layout, const ASRStationGenerator* Generator,
		FPropPlacementAudit& Out)
	{
		Out = FPropPlacementAudit();
		if (!Generator)
		{
			return;
		}
		const float WallInsetCm = 9.0f;
		const float CorridorInsetCm = 15.0f;
		const float DoorZoneDepthCm = 200.0f;
		const float HalfDoorCm = SRStation::DoorOpeningWidthCm * 0.5f;
		const float CargoHalfCm = 400.0f;
		const float ToleranceCm = 0.5f;
		const FTransform ToLocal = Generator->GetActorTransform().Inverse();
		auto Note = [&Out, &Layout](const TCHAR* Kind, const UStaticMeshComponent* Comp, const FBox& Box)
		{
			if (!Out.FirstProblem.IsEmpty())
			{
				return;
			}
			const FString MeshName = Comp && Comp->GetStaticMesh()
				? Comp->GetStaticMesh()->GetName() : FString(TEXT("None"));
			const FVector Center = Box.GetCenter();
			Out.FirstProblem = FString::Printf(
				TEXT("seed %d: %s %s centre (%.1f,%.1f), box x %.1f..%.1f y %.1f..%.1f"),
				Layout.Seed, Kind, *MeshName, Center.X, Center.Y,
				Box.Min.X, Box.Max.X, Box.Min.Y, Box.Max.Y);
		};
		for (const UStaticMeshComponent* Comp : Generator->GetStationPropMeshes())
		{
			if (!Comp || !Comp->IsRegistered() || Comp->IsBeingDestroyed())
			{
				continue;
			}
			const UStaticMesh* Mesh = Comp->GetStaticMesh();
			if (!Mesh)
			{
				continue;
			}
			++Out.Props;
			const FBox Box = Mesh->GetBoundingBox().TransformBy(Comp->GetComponentTransform()).TransformBy(ToLocal);
			const FVector Center = Box.GetCenter();
			int32 RoomIndex = INDEX_NONE;
			for (int32 Index = 0; Index < Layout.Rooms.Num(); ++Index)
			{
				const FVector Min = SRStation::WorldMin(Layout.Rooms[Index].Cells);
				const FVector Max = SRStation::WorldMax(Layout.Rooms[Index].Cells);
				if (Center.X >= Min.X && Center.X <= Max.X && Center.Y >= Min.Y && Center.Y <= Max.Y)
				{
					RoomIndex = Index;
					break;
				}
			}
			if (RoomIndex != INDEX_NONE)
			{
				const SRStation::FRoom& Room = Layout.Rooms[RoomIndex];
				const FVector Min = SRStation::WorldMin(Room.Cells);
				const FVector Max = SRStation::WorldMax(Room.Cells);
				++Out.RoomProps;
				if (Box.Min.X < Min.X + WallInsetCm - ToleranceCm || Box.Max.X > Max.X - WallInsetCm + ToleranceCm
					|| Box.Min.Y < Min.Y + WallInsetCm - ToleranceCm || Box.Max.Y > Max.Y - WallInsetCm + ToleranceCm)
				{
					++Out.WallClips;
					Note(TEXT("wall clip"), Comp, Box);
				}
				for (const SRStation::FGridRect& Door : Room.Doors)
				{
					const FVector DMin = SRStation::WorldMin(Door);
					const FVector DMax = SRStation::WorldMax(Door);
					FBox2D Zone;
					if (SRStation::DoorIsOnVerticalWall(Door, Room.Cells))
					{
						const float Along = (DMin.Y + DMax.Y) * 0.5f;
						const bool bMinWall = Door.Min.X == Room.Cells.Min.X;
						const float Near = bMinWall ? Min.X - WallInsetCm : Max.X - DoorZoneDepthCm;
						const float Far = bMinWall ? Min.X + DoorZoneDepthCm : Max.X + WallInsetCm;
						Zone = FBox2D(FVector2D(Near, Along - HalfDoorCm), FVector2D(Far, Along + HalfDoorCm));
					}
					else
					{
						const float Along = (DMin.X + DMax.X) * 0.5f;
						const bool bMinWall = Door.Min.Y == Room.Cells.Min.Y;
						const float Near = bMinWall ? Min.Y - WallInsetCm : Max.Y - DoorZoneDepthCm;
						const float Far = bMinWall ? Min.Y + DoorZoneDepthCm : Max.Y + WallInsetCm;
						Zone = FBox2D(FVector2D(Along - HalfDoorCm, Near), FVector2D(Along + HalfDoorCm, Far));
					}
					if (Box.Min.X < Zone.Max.X - ToleranceCm && Box.Max.X > Zone.Min.X + ToleranceCm
						&& Box.Min.Y < Zone.Max.Y - ToleranceCm && Box.Max.Y > Zone.Min.Y + ToleranceCm)
					{
						++Out.DoorBlocks;
						Note(TEXT("door block"), Comp, Box);
					}
				}
				if (Room.Role == SRStation::ERoomRole::Cargo)
				{
					const float CenterX = (Min.X + Max.X) * 0.5f;
					const float CenterY = (Min.Y + Max.Y) * 0.5f;
					if (Box.Min.X < CenterX + CargoHalfCm && Box.Max.X > CenterX - CargoHalfCm
						&& Box.Min.Y < CenterY + CargoHalfCm && Box.Max.Y > CenterY - CargoHalfCm)
					{
						++Out.CargoShellTouches;
						Note(TEXT("cargo bay shell touch"), Comp, Box);
					}
				}
				continue;
			}
			// Not in a room: the prop must sit inside a corridor, clear of its walls. A straight
			// corridor has one continuous side wall across its cells, so its wall bounds are the
			// corridor extents; a bent corridor cell keeps the prop inside that cell.
			bool bCorridorCell = false;
			bool bCorridorInside = false;
			for (const SRStation::FCorridor& Corridor : Layout.Corridors)
			{
				if (Corridor.CellList.Num() == 0)
				{
					const FVector CMin = SRStation::WorldMin(Corridor.Cells);
					const FVector CMax = SRStation::WorldMax(Corridor.Cells);
					if (Center.X < CMin.X || Center.X > CMax.X || Center.Y < CMin.Y || Center.Y > CMax.Y)
					{
						continue;
					}
					bCorridorCell = true;
					bCorridorInside = Box.Min.X >= CMin.X + CorridorInsetCm - ToleranceCm
						&& Box.Max.X <= CMax.X - CorridorInsetCm + ToleranceCm
						&& Box.Min.Y >= CMin.Y + CorridorInsetCm - ToleranceCm
						&& Box.Max.Y <= CMax.Y - CorridorInsetCm + ToleranceCm;
					break;
				}
				TArray<FIntPoint> Cells;
				SRStation::CorridorCells(Corridor, Cells);
				for (const FIntPoint& Cell : Cells)
				{
					const float CellMinX = SRStation::CellToWorld(Cell.X);
					const float CellMaxX = SRStation::CellToWorld(Cell.X + 1);
					const float CellMinY = SRStation::CellToWorld(Cell.Y);
					const float CellMaxY = SRStation::CellToWorld(Cell.Y + 1);
					if (Center.X < CellMinX || Center.X > CellMaxX || Center.Y < CellMinY || Center.Y > CellMaxY)
					{
						continue;
					}
					bCorridorCell = true;
					bCorridorInside = Box.Min.X >= CellMinX + CorridorInsetCm - ToleranceCm
						&& Box.Max.X <= CellMaxX - CorridorInsetCm + ToleranceCm
						&& Box.Min.Y >= CellMinY + CorridorInsetCm - ToleranceCm
						&& Box.Max.Y <= CellMaxY - CorridorInsetCm + ToleranceCm;
					break;
				}
				if (bCorridorCell)
				{
					break;
				}
			}
			if (bCorridorCell)
			{
				++Out.CorridorProps;
				if (!bCorridorInside)
				{
					++Out.WallClips;
					Note(TEXT("corridor wall clip"), Comp, Box);
				}
			}
			else
			{
								++Out.Unplaced;
				Note(TEXT("prop outside rooms and corridors"), Comp, Box);
			}
		}
	}
}

ASRStationSeedCheck::ASRStationSeedCheck()
{
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.TickInterval = 0.0f;
}

void ASRStationSeedCheck::BeginPlay()
{
	Super::BeginPlay();

	FActorSpawnParameters SpawnParams;
	SpawnParams.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	Generator = GetWorld()->SpawnActor<ASRStationGenerator>(ASRStationGenerator::StaticClass(),
		FTransform(FRotator::ZeroRotator, FVector(0.0f, 0.0f, 0.0f)), SpawnParams);
}

void ASRStationSeedCheck::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);

	if (bFinished)
	{
		return;
	}
	if (StartTime < 0.0f)
	{
		StartTime = GetWorld()->GetTimeSeconds();
		return;
	}
	if (!bRan && GetWorld()->GetTimeSeconds() - StartTime >= StartDelaySeconds)
	{
		Run();
		Finish();
	}
}

void ASRStationSeedCheck::Run()
{
	bRan = true;

	int32 LayoutsMade = 0;
	int32 RoomsMin = MAX_int32;
	int32 RoomsMax = 0;
	int32 CoverMin = MAX_int32;
	int32 CoverMax = 0;
	int64 RoomsTotal = 0;
	int64 CoverTotal = 0;
	int32 NavCount = 0;
	int32 CoverCount = 0;
	int32 CorridorProblems = 0;
	int32 CorridorsChecked = 0;
	int32 CorridorPartsChecked = 0;
	int32 RoomWallProblems = 0;
	int32 RoomWallsChecked = 0;
	FString FirstRoomWallProblem;
	int32 DoorlessWallProblems = 0;
	int32 DoorlessWallsChecked = 0;
	FString FirstDoorlessWallGap;
	int32 SeedsWithBothRooms = 0;
	int32 SeedsWithBentT = 0;
	int32 CornerCellsTotal = 0;
	int32 TCellsTotal = 0;
	int32 CornerCellsMin = MAX_int32;
	int32 CornerCellsMax = 0;
	int32 TCellsMin = MAX_int32;
	int32 TCellsMax = 0;
	int32 SeedsWithoutCorner = 0;
	int32 SeedsWithoutT = 0;
	int32 ModuleSeeds[6] = { 0, 0, 0, 0, 0, 0 };
	TArray<int32> SeedsMissingCross;
	TArray<int32> SeedsMissingAirlock;
	TArray<int32> SeedsMissingCargoBay;
	int32 CargoRoomSeeds = 0;
	int32 CargoRoomsChecked = 0;
	int32 OptionalCargoRooms = 0;
	int32 CargoBayProblems = 0;
	float MaxCargoCenterErrorCm = 0.0f;
	FString FirstCargoBayProblem;
	int32 RoleCounts[4] = { 0, 0, 0, 0 };
	const SRStation::ERoomRole Required[4] = { SRStation::ERoomRole::Bridge, SRStation::ERoomRole::Engineering,
		SRStation::ERoomRole::Medical, SRStation::ERoomRole::Hangar };
	int32 PropChecks = 0;
	int32 PropRoomsChecked = 0;
	int32 PropCorridorsChecked = 0;
	int32 PropWallClips = 0;
	int32 PropDoorBlocks = 0;
	int32 PropCargoShellTouches = 0;
	int32 PropUnplaced = 0;
	FString FirstPropProblem;
	int32 RoleSeeds[9] = {};
	int32 RoleRooms[9] = {};
	TArray<int32> RoleSeedLists[9];
	TArray<FString> FirstProblems;

	SRStation::FLayout LastLayout;
	for (int32 Seed = SeedFirst; Seed < SeedFirst + SeedCount; ++Seed)
	{
		const SRStation::FLayout Layout = SRStation::GenerateLayout(Seed);
		LastLayout = Layout;

		bool bRolePresent[9] = {};
		for (const SRStation::FRoom& Room : Layout.Rooms)
		{
			const int32 RoleIndex = static_cast<int32>(Room.Role);
			if (RoleIndex >= 0 && RoleIndex < UE_ARRAY_COUNT(RoleSeeds))
			{
				bRolePresent[RoleIndex] = true;
				++RoleRooms[RoleIndex];
			}
		}
		for (int32 RoleIndex = 0; RoleIndex < UE_ARRAY_COUNT(RoleSeeds); ++RoleIndex)
		{
			if (bRolePresent[RoleIndex])
			{
				++RoleSeeds[RoleIndex];
				RoleSeedLists[RoleIndex].Add(Seed);
			}
		}

		TArray<SRStation::FViolation> Problems;
		SRStation::CheckLayout(Layout, Problems);
		for (const SRStation::FViolation& Problem : Problems)
		{
			if (Problem.Kind == TEXT("nav"))
			{
				++NavCount;
			}
			else
			{
				++CoverCount;
			}
			if (FirstProblems.Num() < 8)
			{
				FirstProblems.Add(Problem.Text);
			}
		}

		if (Layout.Rooms.Num() > 0)
		{
			++LayoutsMade;
		}
		if (Generator)
		{
			Generator->BuildLayout(Layout);
			TArray<SRStation::FViolation> PartProblems;
			int32 LayoutCorridorPartsChecked = 0;
			SRStation::CheckCorridorParts(Layout, Generator->GetBuiltParts(), PartProblems, &LayoutCorridorPartsChecked);
			CorridorsChecked += Layout.Corridors.Num();
			CorridorPartsChecked += LayoutCorridorPartsChecked;
			SRStation::FRoomWallAudit WallAudit;
			SRStation::CheckRoomWalls(Layout, Generator->GetBuiltParts(), PartProblems, &WallAudit);
			RoomWallsChecked += WallAudit.Walls;
			DoorlessWallsChecked += WallAudit.DoorlessWalls;
			DoorlessWallProblems += WallAudit.DoorlessGaps;
			if (FirstDoorlessWallGap.IsEmpty() && !WallAudit.FirstDoorlessGap.IsEmpty())
			{
				FirstDoorlessWallGap = FString::Printf(TEXT("seed %d: %s"), Layout.Seed, *WallAudit.FirstDoorlessGap);
			}
			for (const SRStation::FViolation& Problem : PartProblems)
			{
				if (Problem.Kind == TEXT("corridor"))
				{
					++CorridorProblems;
				}
				if (Problem.Kind == TEXT("wall"))
				{
					++RoomWallProblems;
					if (FirstRoomWallProblem.IsEmpty())
					{
						FirstRoomWallProblem = Problem.Text;
					}
				}
				if (FirstProblems.Num() < 8)
				{
					FirstProblems.Add(Problem.Text);
				}
			}

			// Every Cargo room, including optional rooms converted to Cargo after placement,
			// must have one live CargoBay mesh at the centre of its room cells.
			FCargoPlacementAudit CargoAudit;
			AuditCargoBayPlacement(Layout, Generator, CargoAudit);
			if (CargoAudit.Rooms > 0)
			{
				++CargoRoomSeeds;
			}
			CargoRoomsChecked += CargoAudit.Rooms;
			OptionalCargoRooms += CargoAudit.OptionalRooms;
			CargoBayProblems += CargoAudit.Problems;
			MaxCargoCenterErrorCm = FMath::Max(MaxCargoCenterErrorCm, CargoAudit.MaxCenterErrorCm);
			if (FirstCargoBayProblem.IsEmpty())
			{
				FirstCargoBayProblem = CargoAudit.FirstProblem;
			}

			// Every placed prop stays inside its walls, clear of doorways and clear of the
			// cargo bay shell.
			FPropPlacementAudit PropAudit;
			AuditPropPlacement(Layout, Generator, PropAudit);
			PropChecks += PropAudit.Props;
			PropRoomsChecked += PropAudit.RoomProps;
			PropCorridorsChecked += PropAudit.CorridorProps;
			PropWallClips += PropAudit.WallClips;
			PropDoorBlocks += PropAudit.DoorBlocks;
			PropCargoShellTouches += PropAudit.CargoShellTouches;
			PropUnplaced += PropAudit.Unplaced;
			if (FirstPropProblem.IsEmpty())
			{
				FirstPropProblem = PropAudit.FirstProblem;
			}
		}
		RoomsMin = FMath::Min(RoomsMin, Layout.Rooms.Num());
		RoomsMax = FMath::Max(RoomsMax, Layout.Rooms.Num());
		CoverMin = FMath::Min(CoverMin, Layout.Cover.Num());
		CoverMax = FMath::Max(CoverMax, Layout.Cover.Num());
		RoomsTotal += Layout.Rooms.Num();
		CoverTotal += Layout.Cover.Num();

		bool bHasAll = true;
		for (int32 RoleIndex = 0; RoleIndex < 4; ++RoleIndex)
		{
			if (Layout.FindRoom(Required[RoleIndex]) != INDEX_NONE)
			{
				++RoleCounts[RoleIndex];
			}
			else
			{
				bHasAll = false;
			}
		}
		if (bHasAll)
		{
			++SeedsWithBothRooms;
		}
		bool bHasBentT = false;
		for (const SRStation::FCorridor& Corridor : Layout.Corridors)
		{
			if (Corridor.RoomC != INDEX_NONE && Corridor.CellList.Num() > 0)
			{
				bHasBentT = true;
				break;
			}
		}
		if (bHasBentT)
		{
			++SeedsWithBentT;
		}
		int32 CornerCells = 0;
		int32 TCells = 0;
		CountCorridorCellShapes(Layout, CornerCells, TCells);
		CornerCellsTotal += CornerCells;
		TCellsTotal += TCells;
		CornerCellsMin = FMath::Min(CornerCellsMin, CornerCells);
		CornerCellsMax = FMath::Max(CornerCellsMax, CornerCells);
		TCellsMin = FMath::Min(TCellsMin, TCells);
		TCellsMax = FMath::Max(TCellsMax, TCells);
		if (CornerCells == 0)
		{
			++SeedsWithoutCorner;
		}
		if (TCells == 0)
		{
			++SeedsWithoutT;
		}
		FKitModulePresence Modules;
		CountKitModulePresence(Layout, Modules);
		ModuleSeeds[0] += Modules.Straight > 0 ? 1 : 0;
		ModuleSeeds[1] += Modules.Corner > 0 ? 1 : 0;
		ModuleSeeds[2] += Modules.Tee > 0 ? 1 : 0;
		ModuleSeeds[3] += Modules.Cross > 0 ? 1 : 0;
		ModuleSeeds[4] += Modules.Airlock > 0 ? 1 : 0;
		ModuleSeeds[5] += Modules.CargoBay > 0 ? 1 : 0;
		if (Modules.Cross == 0) { SeedsMissingCross.Add(Seed); }
		if (Modules.Airlock == 0) { SeedsMissingAirlock.Add(Seed); }
		if (Modules.CargoBay == 0) { SeedsMissingCargoBay.Add(Seed); }
	}

	// Build one kit, so the checks see the parts and not only the layout numbers.
	int32 PartsBuilt = 0;
	int32 WallParts = 0;
	int32 CoverParts = 0;
	int32 RoomCount = 0;
	int32 CorridorCount = 0;
	int32 DoorBlocks = 0;
	int32 DoorGapCount = 0;
	int32 BadDoorGaps = 0;
	float MaxDoorGapErrorCm = 0.0f;
	FString FirstDoorGapProblem;
	int32 DoorHeaderCount = 0;
	int32 BadDoorHeaders = 0;
	float MaxDoorHeaderErrorCm = 0.0f;
	FString FirstDoorHeaderProblem;
	if (Generator)
	{
		Generator->BuildLayout(LastLayout);
		const TArray<SRStation::FPart>& Parts = Generator->GetBuiltParts();
		PartsBuilt = Parts.Num();
		RoomCount = Generator->GetRoomCount();
		CorridorCount = Generator->GetCorridorCount();
		for (const SRStation::FPart& Part : Parts)
		{
			if (Part.bWall)
			{
				++WallParts;
			}
			else if (Part.bCover)
			{
				++CoverParts;
			}
		}

		// Measure the wall cube gap at every seed 100 doorway. A later wall gap must stop
		// at centre - 168 cm and centre + 168 cm, with no wall cube inside the clear opening.
		const float ExpectedHalf = SRStation::DoorOpeningWidthCm * 0.5f;
		for (const SRStation::FRoom& Room : LastLayout.Rooms)
		{
			const FVector RoomMin = SRStation::WorldMin(Room.Cells);
			const FVector RoomMax = SRStation::WorldMax(Room.Cells);
			for (const SRStation::FGridRect& Door : Room.Doors)
			{
				++DoorGapCount;
				const bool bVerticalWall = SRStation::DoorIsOnVerticalWall(Door, Room.Cells);
				float WallPlane = 0.0f;
				float DoorCenter = 0.0f;
				float DoorAlongMin = 0.0f;
				float DoorAlongMax = 0.0f;
				if (bVerticalWall)
				{
					WallPlane = Door.Min.X == Room.Cells.Min.X ? RoomMin.X : RoomMax.X;
					DoorAlongMin = SRStation::CellToWorld(Door.Min.Y);
					DoorAlongMax = SRStation::CellToWorld(Door.Max.Y + 1);
					DoorCenter = (DoorAlongMin + DoorAlongMax) * 0.5f;
				}
				else
				{
					WallPlane = Door.Min.Y == Room.Cells.Min.Y ? RoomMin.Y : RoomMax.Y;
					DoorAlongMin = SRStation::CellToWorld(Door.Min.X);
					DoorAlongMax = SRStation::CellToWorld(Door.Max.X + 1);
					DoorCenter = (DoorAlongMin + DoorAlongMax) * 0.5f;
				}
				const FBox ClearOpening = SRStation::DoorClearBox(Door, Room.Cells).ExpandBy(-1.0f);
				float LeftStop = -1000000.0f;
				float RightStop = 1000000.0f;
				bool bWallInsideOpening = false;
				for (const SRStation::FPart& Part : Parts)
				{
					if (!Part.bWall)
					{
						continue;
					}
					if (bVerticalWall)
					{
						if (FMath::Abs((Part.Box.Min.X + Part.Box.Max.X) * 0.5f - WallPlane) > 1.0f
							|| FMath::Abs((Part.Box.Max.X - Part.Box.Min.X) - SRStation::WallThicknessCm) > 2.0f
							|| Part.Box.Max.Y <= DoorAlongMin + 1.0f || Part.Box.Min.Y >= DoorAlongMax - 1.0f)
						{
							continue;
						}
						if (Part.Box.Intersect(ClearOpening))
						{
							bWallInsideOpening = true;
						}
						if (Part.Box.Max.Y <= DoorCenter + 1.0f)
						{
							LeftStop = FMath::Max(LeftStop, static_cast<float>(Part.Box.Max.Y));
						}
						if (Part.Box.Min.Y >= DoorCenter - 1.0f)
						{
							RightStop = FMath::Min(RightStop, static_cast<float>(Part.Box.Min.Y));
						}
					}
					else
					{
						if (FMath::Abs((Part.Box.Min.Y + Part.Box.Max.Y) * 0.5f - WallPlane) > 1.0f
							|| FMath::Abs((Part.Box.Max.Y - Part.Box.Min.Y) - SRStation::WallThicknessCm) > 2.0f
							|| Part.Box.Max.X <= DoorAlongMin + 1.0f || Part.Box.Min.X >= DoorAlongMax - 1.0f)
						{
							continue;
						}
						if (Part.Box.Intersect(ClearOpening))
						{
							bWallInsideOpening = true;
						}
						if (Part.Box.Max.X <= DoorCenter + 1.0f)
						{
							LeftStop = FMath::Max(LeftStop, static_cast<float>(Part.Box.Max.X));
						}
						if (Part.Box.Min.X >= DoorCenter - 1.0f)
						{
							RightStop = FMath::Min(RightStop, static_cast<float>(Part.Box.Min.X));
						}
					}
				}
				const bool bFoundStops = LeftStop > -999999.0f && RightStop < 999999.0f;
				const float GapError = bFoundStops
					? FMath::Max(FMath::Abs(LeftStop - (DoorCenter - ExpectedHalf)),
						FMath::Abs(RightStop - (DoorCenter + ExpectedHalf))) : 0.0f;
				if (bFoundStops)
				{
					MaxDoorGapErrorCm = FMath::Max(MaxDoorGapErrorCm, GapError);
				}
				if (!bFoundStops || bWallInsideOpening || GapError > 1.0f)
				{
					++BadDoorGaps;
					if (FirstDoorGapProblem.IsEmpty())
					{
						FirstDoorGapProblem = FString::Printf(TEXT("%s doorway at (%.0f,%.0f): stops %.1f/%.1f, want %.1f/%.1f, wall inside %d"),
							SRStation::RoleName(Room.Role), DoorCenter, WallPlane, LeftStop, RightStop,
							DoorCenter - ExpectedHalf, DoorCenter + ExpectedHalf, bWallInsideOpening ? 1 : 0);
					}
				}

				// Measure the header cube above the same doorway. It must span the 336 cm
				// opening and start at the 450 cm clear height.
				++DoorHeaderCount;
				bool bFoundHeader = false;
				float HeaderBottom = 1000000.0f;
				float HeaderTop = -1000000.0f;
				float HeaderAlongMin = 1000000.0f;
				float HeaderAlongMax = -1000000.0f;
				for (const SRStation::FPart& Part : Parts)
				{
					if (!Part.bWall || Part.Box.Min.Z <= 1.0f)
					{
						continue;
					}
					if (bVerticalWall)
					{
						if (FMath::Abs((Part.Box.Min.X + Part.Box.Max.X) * 0.5f - WallPlane) > 1.0f
							|| FMath::Abs((Part.Box.Max.X - Part.Box.Min.X) - SRStation::WallThicknessCm) > 2.0f
							|| Part.Box.Max.Y < DoorCenter + 1.0f || Part.Box.Min.Y > DoorCenter - 1.0f)
						{
							continue;
						}
						HeaderAlongMin = FMath::Min(HeaderAlongMin, static_cast<float>(Part.Box.Min.Y));
						HeaderAlongMax = FMath::Max(HeaderAlongMax, static_cast<float>(Part.Box.Max.Y));
					}
					else
					{
						if (FMath::Abs((Part.Box.Min.Y + Part.Box.Max.Y) * 0.5f - WallPlane) > 1.0f
							|| FMath::Abs((Part.Box.Max.Y - Part.Box.Min.Y) - SRStation::WallThicknessCm) > 2.0f
							|| Part.Box.Max.X < DoorCenter + 1.0f || Part.Box.Min.X > DoorCenter - 1.0f)
						{
							continue;
						}
						HeaderAlongMin = FMath::Min(HeaderAlongMin, static_cast<float>(Part.Box.Min.X));
						HeaderAlongMax = FMath::Max(HeaderAlongMax, static_cast<float>(Part.Box.Max.X));
					}
					bFoundHeader = true;
					HeaderBottom = FMath::Min(HeaderBottom, static_cast<float>(Part.Box.Min.Z));
					HeaderTop = FMath::Max(HeaderTop, static_cast<float>(Part.Box.Max.Z));
				}
				float HeaderError = 1000000.0f;
				if (bFoundHeader)
				{
					HeaderError = FMath::Max(FMath::Abs(HeaderBottom - SRStation::DoorOpeningHeightCm),
						FMath::Abs(HeaderTop - SRStation::RoomHeightCm));
					HeaderError = FMath::Max(HeaderError, FMath::Abs(HeaderAlongMin - (DoorCenter - ExpectedHalf)));
					HeaderError = FMath::Max(HeaderError, FMath::Abs(HeaderAlongMax - (DoorCenter + ExpectedHalf)));
					MaxDoorHeaderErrorCm = FMath::Max(MaxDoorHeaderErrorCm, HeaderError);
				}
				if (!bFoundHeader || HeaderError > 1.0f)
				{
					++BadDoorHeaders;
					if (FirstDoorHeaderProblem.IsEmpty())
					{
						FirstDoorHeaderProblem = FString::Printf(
							TEXT("%s doorway at (%.0f,%.0f): header bottom %.1f top %.1f, span %.1f..%.1f, want bottom %.1f top %.1f span %.1f..%.1f"),
							SRStation::RoleName(Room.Role), DoorCenter, WallPlane, HeaderBottom, HeaderTop,
							HeaderAlongMin, HeaderAlongMax, SRStation::DoorOpeningHeightCm, SRStation::RoomHeightCm,
							DoorCenter - ExpectedHalf, DoorCenter + ExpectedHalf);
					}
				}
			}
		}

		TArray<SRStation::FViolation> PartProblems;
		SRStation::CheckParts(LastLayout, Parts, PartProblems);
		for (const SRStation::FViolation& Problem : PartProblems)
		{
			if (Problem.Kind == TEXT("nav"))
			{
				++DoorBlocks;
			}
			if (FirstProblems.Num() < 8)
			{
				FirstProblems.Add(Problem.Text);
			}
		}
	}

	// Self-test: feed CheckLayout and CheckParts a deliberately broken layout, so the
	// 100-seed clean result is backed by checks that are known to fail when a rule breaks.
	{
		auto MakeRoom = [](SRStation::ERoomRole RoomRole, int32 X0, int32 Y0, int32 X1, int32 Y1)
		{
			SRStation::FRoom Room;
			Room.Role = RoomRole;
			Room.Cells.Min = FIntPoint(X0, Y0);
			Room.Cells.Max = FIntPoint(X1, Y1);
			Room.bGuaranteed = true;
			return Room;
		};
		auto AddDoor = [](SRStation::FRoom& Room, int32 X, int32 Y)
		{
			SRStation::FGridRect Door;
			Door.Min = FIntPoint(X, Y);
			Door.Max = FIntPoint(X, Y);
			Room.Doors.Add(Door);
		};
		auto HasFinding = [](const TArray<SRStation::FViolation>& Findings, const TCHAR* Needle, FString& OutText)
		{
			for (const SRStation::FViolation& Finding : Findings)
			{
				if (Finding.Text.Contains(Needle))
				{
					OutText = Finding.Text;
					return true;
				}
			}
			OutText = Findings.Num() > 0
				? FString::Printf(TEXT("not reported; %d findings, first: %s"), Findings.Num(), *Findings[0].Text)
				: FString(TEXT("not reported; no findings"));
			return false;
		};

		SRStation::FLayout Bad;
		Bad.Seed = 9001;
		SRStation::FRoom Bridge = MakeRoom(SRStation::ERoomRole::Bridge, 0, 0, 2, 2);
		SRStation::FRoom Engineering = MakeRoom(SRStation::ERoomRole::Engineering, 2, 2, 4, 4);
		SRStation::FRoom Medical = MakeRoom(SRStation::ERoomRole::Medical, 6, 2, 8, 4);
		SRStation::FRoom Hangar = MakeRoom(SRStation::ERoomRole::Hangar, 10, 2, 12, 4);
		AddDoor(Bridge, 2, 1);
		AddDoor(Engineering, 4, 3);
		AddDoor(Medical, 8, 3);
		AddDoor(Hangar, 12, 3);
		Bad.Rooms.Add(Bridge);
		Bad.Rooms.Add(Engineering);
		Bad.Rooms.Add(Medical);
		Bad.Rooms.Add(Hangar);

		// A corridor joining Bridge and Engineering that runs through Medical.
		SRStation::FCorridor Through;
		Through.Cells.Min = FIntPoint(5, 2);
		Through.Cells.Max = FIntPoint(9, 3);
		Through.RoomA = 0;
		Through.RoomB = 1;
		Bad.Corridors.Add(Through);

		// A Y-axis corridor layout, for the Min X and Max X side wall checks.
		SRStation::FLayout BadY = Bad;
		BadY.Seed = 9002;
		BadY.Corridors.Reset();
		SRStation::FCorridor ThroughY;
		ThroughY.Cells.Min = FIntPoint(5, 0);
		ThroughY.Cells.Max = FIntPoint(5, 4);
		ThroughY.RoomA = 0;
		ThroughY.RoomB = 1;
		BadY.Corridors.Add(ThroughY);

		// A cover box centred on Medical's door opening at cell (8, 3).
		SRStation::FCoverPiece AcrossDoor;
		AcrossDoor.Room = 2;
		AcrossDoor.Center = FVector(
			(SRStation::CellToWorld(8) + SRStation::CellToWorld(9)) * 0.5f,
			(SRStation::CellToWorld(3) + SRStation::CellToWorld(4)) * 0.5f, 55.0f);
		AcrossDoor.Extent = FVector(60.0f, 40.0f, 55.0f);
		Bad.Cover.Add(AcrossDoor);

		TArray<SRStation::FViolation> BadLayoutFindings;
		SRStation::CheckLayout(Bad, BadLayoutFindings);
		FString Hit;
		const bool bOverlap = HasFinding(BadLayoutFindings, TEXT("Bridge and Engineering overlap"), Hit);
		Check(bOverlap, TEXT("self-test: CheckLayout reports a room overlap"), Hit);
		const bool bCorridor = HasFinding(BadLayoutFindings, TEXT("a corridor runs through Medical"), Hit);
		Check(bCorridor, TEXT("self-test: CheckLayout reports a corridor through a room"), Hit);
		const bool bCoverDoor = HasFinding(BadLayoutFindings, TEXT("a cover piece in Medical blocks a door"), Hit);
		Check(bCoverDoor, TEXT("self-test: CheckLayout reports a cover box across a door"), Hit);

		// CheckParts needs built parts plus a door that a wall crosses, so the part check
		// also shows it can fail. The wall box spans Medical's door opening.
		if (Generator)
		{
			Generator->BuildLayout(Bad);
			TArray<SRStation::FPart> BadParts = Generator->GetBuiltParts();
			SRStation::FPart DoorWall;
			DoorWall.Box = SRStation::DoorBox(Medical.Doors[0]).ExpandBy(10.0f);
			DoorWall.bWall = true;
			BadParts.Add(DoorWall);
			TArray<SRStation::FViolation> BadPartFindings;
			SRStation::CheckParts(Bad, BadParts, BadPartFindings);
			const bool bWallDoor = HasFinding(BadPartFindings, TEXT("a wall blocks the door of Medical"), Hit);
			Check(bWallDoor, TEXT("self-test: CheckParts reports a wall across a vertical door"), Hit);

			// A second bad-wall case crosses a horizontal doorway, so both wall
			// orientations are covered by the check.
			SRStation::FLayout BadHorizontal = Bad;
			BadHorizontal.Seed = 9003;
			AddDoor(BadHorizontal.Rooms[0], 1, 0);
			Generator->BuildLayout(BadHorizontal);
			TArray<SRStation::FPart> HorizontalParts = Generator->GetBuiltParts();
			SRStation::FPart HorizontalDoorWall;
			HorizontalDoorWall.Box = SRStation::DoorBox(BadHorizontal.Rooms[0].Doors.Last()).ExpandBy(10.0f);
			HorizontalDoorWall.bWall = true;
			HorizontalParts.Add(HorizontalDoorWall);
			TArray<SRStation::FViolation> HorizontalFindings;
			SRStation::CheckParts(BadHorizontal, HorizontalParts, HorizontalFindings);
			const bool bHorizontalWallDoor = HasFinding(HorizontalFindings, TEXT("a wall blocks the door of Bridge"), Hit);
			Check(bHorizontalWallDoor, TEXT("self-test: CheckParts reports a wall across a horizontal door"), Hit);

			Generator->BuildLayout(Bad);
			TArray<SRStation::FPart> MissingFloorParts = Generator->GetBuiltParts();
			const FVector CorridorMin = SRStation::WorldMin(Through.Cells);
			const FVector CorridorMax = SRStation::WorldMax(Through.Cells);
			const FBox CorridorFloor(FVector(CorridorMin.X, CorridorMin.Y, -SRStation::WallThicknessCm),
				FVector(CorridorMax.X, CorridorMax.Y, 0.0f));
			const bool bRemovedFloor = MissingFloorParts.RemoveAll([&CorridorFloor](const SRStation::FPart& Part)
			{
				return !Part.bWall && !Part.bCover && Part.Box.Equals(CorridorFloor, 1.0f);
			}) > 0;
			TArray<SRStation::FViolation> MissingFloorFindings;
			SRStation::CheckParts(Bad, MissingFloorParts, MissingFloorFindings);
			const bool bMissingFloor = HasFinding(MissingFloorFindings, TEXT("has no floor"), Hit);
			Check(bRemovedFloor && bMissingFloor,
				TEXT("self-test: CheckParts reports a corridor with no floor"), Hit);

			const FBox CorridorCeiling(FVector(CorridorMin.X, CorridorMin.Y, SRStation::RoomHeightCm),
				FVector(CorridorMax.X, CorridorMax.Y, SRStation::RoomHeightCm + SRStation::WallThicknessCm));
			Generator->BuildLayout(Bad);
			TArray<SRStation::FPart> MissingCeilingParts = Generator->GetBuiltParts();
			const bool bRemovedCeiling = MissingCeilingParts.RemoveAll([&CorridorCeiling](const SRStation::FPart& Part)
			{
				return !Part.bWall && !Part.bCover && Part.Box.Equals(CorridorCeiling, 1.0f);
			}) > 0;
			TArray<SRStation::FViolation> MissingCeilingFindings;
			SRStation::CheckParts(Bad, MissingCeilingParts, MissingCeilingFindings);
			const bool bMissingCeiling = HasFinding(MissingCeilingFindings, TEXT("has no ceiling"), Hit);
			Check(bRemovedCeiling && bMissingCeiling,
				TEXT("self-test: CheckParts reports a corridor with no ceiling"), Hit);

			const float HalfThickness = SRStation::WallThicknessCm * 0.5f;
			const FBox CorridorSideA(FVector(CorridorMin.X, CorridorMin.Y - HalfThickness, 0.0f),
				FVector(CorridorMax.X, CorridorMin.Y + HalfThickness, SRStation::RoomHeightCm));
			const FBox CorridorSideB(FVector(CorridorMin.X, CorridorMax.Y - HalfThickness, 0.0f),
				FVector(CorridorMax.X, CorridorMax.Y + HalfThickness, SRStation::RoomHeightCm));

			Generator->BuildLayout(Bad);
			TArray<SRStation::FPart> MissingFirstSideParts = Generator->GetBuiltParts();
			const bool bRemovedFirstSide = MissingFirstSideParts.RemoveAll([&CorridorSideA](const SRStation::FPart& Part)
			{
				return Part.bWall && Part.Box.Equals(CorridorSideA, 1.0f);
			}) > 0;
			TArray<SRStation::FViolation> MissingFirstSideFindings;
			SRStation::CheckParts(Bad, MissingFirstSideParts, MissingFirstSideFindings);
			const bool bMissingFirstSide = HasFinding(MissingFirstSideFindings, TEXT("has no side wall at Min Y"), Hit);
			Check(bRemovedFirstSide && bMissingFirstSide,
				TEXT("self-test: CheckParts reports a corridor with no first side wall"), Hit);

			Generator->BuildLayout(Bad);
			TArray<SRStation::FPart> MissingSecondSideParts = Generator->GetBuiltParts();
			const bool bRemovedSecondSide = MissingSecondSideParts.RemoveAll([&CorridorSideB](const SRStation::FPart& Part)
			{
				return Part.bWall && Part.Box.Equals(CorridorSideB, 1.0f);
			}) > 0;
			TArray<SRStation::FViolation> MissingSecondSideFindings;
			SRStation::CheckParts(Bad, MissingSecondSideParts, MissingSecondSideFindings);
			const bool bMissingSecondSide = HasFinding(MissingSecondSideFindings, TEXT("has no side wall at Max Y"), Hit);
			Check(bRemovedSecondSide && bMissingSecondSide,
				TEXT("self-test: CheckParts reports a corridor with no second side wall"), Hit);

			const FVector CorridorYMin = SRStation::WorldMin(ThroughY.Cells);
			const FVector CorridorYMax = SRStation::WorldMax(ThroughY.Cells);
			const FBox CorridorSideMinX(FVector(CorridorYMin.X - HalfThickness, CorridorYMin.Y, 0.0f),
				FVector(CorridorYMin.X + HalfThickness, CorridorYMax.Y, SRStation::RoomHeightCm));
			const FBox CorridorSideMaxX(FVector(CorridorYMax.X - HalfThickness, CorridorYMin.Y, 0.0f),
				FVector(CorridorYMax.X + HalfThickness, CorridorYMax.Y, SRStation::RoomHeightCm));

			Generator->BuildLayout(BadY);
			TArray<SRStation::FPart> MissingMinXParts = Generator->GetBuiltParts();
			const bool bRemovedMinX = MissingMinXParts.RemoveAll([&CorridorSideMinX](const SRStation::FPart& Part)
			{
				return Part.bWall && Part.Box.Equals(CorridorSideMinX, 1.0f);
			}) > 0;
			TArray<SRStation::FViolation> MissingMinXFindings;
			SRStation::CheckParts(BadY, MissingMinXParts, MissingMinXFindings);
			const bool bMissingMinX = HasFinding(MissingMinXFindings, TEXT("has no side wall at Min X"), Hit);
			FString OtherHit;
			const bool bAlsoMissingMaxX = HasFinding(MissingMinXFindings, TEXT("has no side wall at Max X"), OtherHit);
			Check(bRemovedMinX && bMissingMinX && !bAlsoMissingMaxX,
				TEXT("self-test: CheckParts reports a Y corridor with no Min X side wall"),
				!bRemovedMinX ? FString(TEXT("Min X side wall part not found to remove"))
					: (bMissingMinX ? (bAlsoMissingMaxX ? FString::Printf(TEXT("%s; Max X also reported"), *Hit) : Hit) : Hit));

			Generator->BuildLayout(BadY);
			TArray<SRStation::FPart> MissingMaxXParts = Generator->GetBuiltParts();
			const bool bRemovedMaxX = MissingMaxXParts.RemoveAll([&CorridorSideMaxX](const SRStation::FPart& Part)
			{
				return Part.bWall && Part.Box.Equals(CorridorSideMaxX, 1.0f);
			}) > 0;
			TArray<SRStation::FViolation> MissingMaxXFindings;
			SRStation::CheckParts(BadY, MissingMaxXParts, MissingMaxXFindings);
			const bool bMissingMaxX = HasFinding(MissingMaxXFindings, TEXT("has no side wall at Max X"), Hit);
			const bool bAlsoMissingMinX = HasFinding(MissingMaxXFindings, TEXT("has no side wall at Min X"), OtherHit);
			Check(bRemovedMaxX && bMissingMaxX && !bAlsoMissingMinX,
				TEXT("self-test: CheckParts reports a Y corridor with no Max X side wall"),
				!bRemovedMaxX ? FString(TEXT("Max X side wall part not found to remove"))
					: (bMissingMaxX ? (bAlsoMissingMinX ? FString::Printf(TEXT("%s; Min X also reported"), *Hit) : Hit) : Hit));

			// A missing wall part on the wall opposite the door is a hole where no door
			// sits. Medical has its only door on the Max X wall, so take away its Min X wall.
			Generator->BuildLayout(Bad);
			TArray<SRStation::FPart> GapParts = Generator->GetBuiltParts();
			const FVector MedicalMin = SRStation::WorldMin(Medical.Cells);
			const FVector MedicalMax = SRStation::WorldMax(Medical.Cells);
			TArray<SRStation::FViolation> CleanWallFindings;
			SRStation::FRoomWallAudit CleanWallAudit;
			SRStation::CheckRoomWalls(Bad, GapParts, CleanWallFindings, &CleanWallAudit);
			Check(CleanWallAudit.DoorlessWalls > 0 && CleanWallAudit.DoorlessGaps == 0,
				TEXT("self-test: doorless room walls are closed end to end on the clean kit"),
				FString::Printf(TEXT("%d doorless walls, %d open"), CleanWallAudit.DoorlessWalls, CleanWallAudit.DoorlessGaps));
			const bool bRemovedWall = GapParts.RemoveAll([&MedicalMin, &MedicalMax](const SRStation::FPart& Part)
			{
				return Part.bWall && FMath::Abs((Part.Box.Min.X + Part.Box.Max.X) * 0.5 - MedicalMin.X) <= 1.0
					&& FMath::Abs((Part.Box.Max.X - Part.Box.Min.X) - SRStation::WallThicknessCm) <= 2.0
					&& Part.Box.Min.Y >= MedicalMin.Y - 1.0 && Part.Box.Max.Y <= MedicalMax.Y + 1.0
					&& Part.Box.Min.Z <= 1.0 && Part.Box.Max.Z >= SRStation::RoomHeightCm - 1.0;
			}) > 0;
			TArray<SRStation::FViolation> GapFindings;
			SRStation::FRoomWallAudit GapAudit;
			SRStation::CheckRoomWalls(Bad, GapParts, GapFindings, &GapAudit);
			const bool bGapReported = HasFinding(GapFindings, TEXT("Medical Min X wall has a gap"), Hit);
			FString OtherWallHit;
			const bool bDoorGapReported = HasFinding(GapFindings, TEXT("Medical Max X wall has a gap"), OtherWallHit);
			Check(bRemovedWall && bGapReported && !bDoorGapReported && GapAudit.DoorlessGaps == 1,
				TEXT("self-test: CheckRoomWalls reports a gap on the wall opposite a door"),
				!bRemovedWall ? FString(TEXT("Medical Min X wall part not found to remove"))
					: (bGapReported ? (bDoorGapReported ? FString::Printf(TEXT("%s; door wall also reported"), *Hit)
						: (GapAudit.DoorlessGaps == 1 ? Hit : FString::Printf(TEXT("%s; doorless audit reports %d gaps, want 1"), *Hit, GapAudit.DoorlessGaps))) : Hit));

			// A full-height wall part that fills a door opening closes the door.
			Generator->BuildLayout(Bad);
			TArray<SRStation::FPart> SealedParts = Generator->GetBuiltParts();
			const SRStation::FGridRect Door = Medical.Doors[0];
			const float DoorCenterY = (SRStation::CellToWorld(Door.Min.Y) + SRStation::CellToWorld(Door.Max.Y + 1)) * 0.5f;
			const float HalfOpening = SRStation::DoorOpeningWidthCm * 0.5f;
			SRStation::FPart SealedDoor;
			SealedDoor.bWall = true;
			SealedDoor.Box = FBox(FVector(MedicalMax.X - SRStation::WallThicknessCm * 0.5f, DoorCenterY - HalfOpening, 0.0f),
				FVector(MedicalMax.X + SRStation::WallThicknessCm * 0.5f, DoorCenterY + HalfOpening, SRStation::RoomHeightCm));
			SealedParts.Add(SealedDoor);
			TArray<SRStation::FViolation> SealedFindings;
			SRStation::CheckRoomWalls(Bad, SealedParts, SealedFindings);
			const bool bSealedReported = HasFinding(SealedFindings, TEXT("Medical Max X wall is closed over a door opening"), Hit);
			Check(bSealedReported, TEXT("self-test: CheckRoomWalls reports a wall over a door opening"), Hit);
		}
		else
		{
			Check(false, TEXT("self-test: CheckParts reports a wall across a vertical door"), TEXT("no station generator"));
			Check(false, TEXT("self-test: CheckParts reports a wall across a horizontal door"), TEXT("no station generator"));
		}
	}

	// Self-test: move one CargoBay mesh off its room centre, then remove it, so the clean
	// 100-seed placement result is backed by an audit that is known to fail when the mesh
	// is not where it belongs. The kit is rebuilt with seed 100 at the end.
	if (Generator)
	{
		Generator->BuildLayout(LastLayout);
		FCargoPlacementAudit CleanAudit;
		AuditCargoBayPlacement(LastLayout, Generator, CleanAudit);
		Check(CleanAudit.Rooms > 0 && CleanAudit.Problems == 0,
			TEXT("self-test: CargoBay placement audit passes on the seed 100 kit"),
			FString::Printf(TEXT("seed %d: %d Cargo rooms (%d optional), %d bad placements, max centre error %.2f cm"),
				LastLayout.Seed, CleanAudit.Rooms, CleanAudit.OptionalRooms, CleanAudit.Problems, CleanAudit.MaxCenterErrorCm));
		const TArray<TObjectPtr<UStaticMeshComponent>>& CargoMeshes = Generator->GetVisualCargoBayMeshes();
		UStaticMeshComponent* CargoMesh = CargoMeshes.Num() > 0 ? CargoMeshes[0].Get() : nullptr;
		if (CargoMesh)
		{
			const FVector Original = CargoMesh->GetComponentLocation();
			CargoMesh->SetWorldLocation(Original + FVector(150.0f, 0.0f, 0.0f));
			FCargoPlacementAudit MovedAudit;
			AuditCargoBayPlacement(LastLayout, Generator, MovedAudit);
			const bool bMovedReported = MovedAudit.Problems > 0
				&& MovedAudit.FirstProblem.Contains(TEXT("cargo mesh"))
				&& MovedAudit.FirstProblem.Contains(TEXT("error 150"));
			Check(bMovedReported, TEXT("self-test: CargoBay placement audit fails on a moved mesh"),
				FString::Printf(TEXT("%d bad placements after moving one mesh 150 cm%s%s"),
					MovedAudit.Problems, MovedAudit.FirstProblem.IsEmpty() ? TEXT("") : TEXT(", first: "), *MovedAudit.FirstProblem));
			CargoMesh->SetWorldLocation(Original);
			FCargoPlacementAudit RestoredAudit;
			AuditCargoBayPlacement(LastLayout, Generator, RestoredAudit);
			Check(RestoredAudit.Problems == 0, TEXT("self-test: CargoBay placement audit passes after the mesh is put back"),
				FString::Printf(TEXT("%d bad placements after restoring the mesh"), RestoredAudit.Problems));
			CargoMesh->DestroyComponent();
			FCargoPlacementAudit RemovedAudit;
			AuditCargoBayPlacement(LastLayout, Generator, RemovedAudit);
			const bool bRemovedReported = RemovedAudit.Problems > 0
				&& (RemovedAudit.FirstProblem.Contains(TEXT("cargo mesh"))
					|| RemovedAudit.FirstProblem.Contains(TEXT("no cargo mesh at room centre")));
			Check(bRemovedReported, TEXT("self-test: CargoBay placement audit fails on a removed mesh"),
				FString::Printf(TEXT("%d bad placements after removing one mesh%s%s"),
					RemovedAudit.Problems, RemovedAudit.FirstProblem.IsEmpty() ? TEXT("") : TEXT(", first: "), *RemovedAudit.FirstProblem));
		}
		else
		{
			Check(false, TEXT("self-test: CargoBay placement audit fails on a moved mesh"), TEXT("no CargoBay mesh in the seed 100 kit"));
			Check(false, TEXT("self-test: CargoBay placement audit fails on a removed mesh"), TEXT("no CargoBay mesh in the seed 100 kit"));
		}
		Generator->BuildLayout(LastLayout);
	}
	else
	{
		Check(false, TEXT("self-test: CargoBay placement audit fails on a moved mesh"), TEXT("no station generator"));
		Check(false, TEXT("self-test: CargoBay placement audit fails on a removed mesh"), TEXT("no station generator"));
	}

	// Navmesh on the built kit for one seed (100): bounds around the kit, one synchronous
	// build, then a real path query from the Bridge to every room.
	bool bNavBoundsPlaced = false;
	bool bNavBuilt = false;
	TArray<FString> NavPathLines;
	{
		// Build this copy of the station high above the cover-test map, so the navmesh bounds
		// contain only the station and not the map geometry it would otherwise overlap.
		const float NavZ = 30000.0f;
		if (Generator)
		{
			Generator->SetActorLocation(FVector(0.0f, 0.0f, NavZ));
			Generator->BuildLayout(LastLayout);
			bNavBoundsPlaced = Generator->AddNavMeshBounds(LastLayout) != nullptr;
			bNavBuilt = bNavBoundsPlaced && Generator->BuildNavMesh();
		}
		UNavigationSystemV1* NavSys = UNavigationSystemV1::GetCurrent(GetWorld());
		ANavigationData* NavData = (NavSys && bNavBuilt)
			? NavSys->GetDefaultNavDataInstance(FNavigationSystem::DontCreate) : nullptr;
		FString NavDetail = FString::Printf(TEXT("bounds volume %s, build %s, nav data %s"),
			bNavBoundsPlaced ? TEXT("placed") : TEXT("missing"),
			bNavBuilt ? TEXT("done") : TEXT("failed"),
			NavData ? *NavData->GetClass()->GetName() : TEXT("none"));
		if (NavSys)
		{
			NavDetail += FString::Printf(TEXT(", %d registered bounds"), NavSys->GetNavigationBounds().Num());
		}
		if (const ARecastNavMesh* Recast = Cast<ARecastNavMesh>(NavData))
		{
			NavDetail += FString::Printf(TEXT(", %d tiles, navmesh %s"), Recast->GetNavMeshTilesCount(),
				*Recast->GetNavMeshBounds().ToCompactString());
		}
		Check(bNavBoundsPlaced && bNavBuilt && NavData != nullptr,
			TEXT("navmesh bounds and build for seed 100"), NavDetail);

		const int32 BridgeIndex = LastLayout.FindRoom(SRStation::ERoomRole::Bridge);
		auto RoomPoint = [NavZ](const SRStation::FRoom& Room)
		{
			const FVector Min = SRStation::WorldMin(Room.Cells);
			const FVector Max = SRStation::WorldMax(Room.Cells);
			return FVector((Min.X + Max.X) * 0.5f, (Min.Y + Max.Y) * 0.5f, NavZ + 50.0f);
		};
		bool bStartOnNav = false;
		FVector StartLoc = FVector::ZeroVector;
		if (NavSys && NavData && LastLayout.Rooms.IsValidIndex(BridgeIndex))
		{
			FNavLocation StartNav;
			bStartOnNav = NavSys->ProjectPointToNavigation(RoomPoint(LastLayout.Rooms[BridgeIndex]), StartNav,
				FVector(250.0f, 250.0f, 250.0f), NavData);
			if (bStartOnNav)
			{
				StartLoc = StartNav.Location;
			}
		}

		for (int32 RoomIndex = 0; RoomIndex < LastLayout.Rooms.Num(); ++RoomIndex)
		{
			const SRStation::FRoom& Room = LastLayout.Rooms[RoomIndex];
			const TCHAR* RoomName = SRStation::RoleName(Room.Role);
			bool bReached = false;
			FString Detail;
			if (RoomIndex == BridgeIndex)
			{
				bReached = bStartOnNav;
				Detail = bReached ? FString(TEXT("start room, on the navmesh")) : FString(TEXT("start room centre is not on the navmesh"));
			}
			else if (!bStartOnNav || !NavSys || !NavData)
			{
				Detail = TEXT("no navmesh start point");
			}
			else
			{
				FNavLocation EndNav;
				if (!NavSys->ProjectPointToNavigation(RoomPoint(Room), EndNav,
					FVector(250.0f, 250.0f, 250.0f), NavData))
				{
					Detail = TEXT("room centre is not on the navmesh");
				}
				else
				{
					const FPathFindingQuery Query(this, *NavData, StartLoc, EndNav.Location);
					const FPathFindingResult Result = NavSys->FindPathSync(Query);
					const int32 Points = Result.Path.IsValid() ? Result.Path->GetPathPoints().Num() : 0;
					const float LengthCm = Result.Path.IsValid() ? static_cast<float>(Result.Path->GetLength()) : 0.0f;
					const float EndGap = Points > 0 ? static_cast<float>(FVector::Dist(
						Result.Path->GetPathPoints().Last().Location, EndNav.Location)) : -1.0f;
					bReached = Result.IsSuccessful() && Result.Path.IsValid() && Points > 1 && EndGap <= 150.0f;
					Detail = FString::Printf(TEXT("%s, %d points, %.0f cm, last point %.0f cm from room centre"),
						bReached ? TEXT("reachable") : TEXT("not reachable"), Points, LengthCm, EndGap);
				}
			}
			NavPathLines.Add(FString::Printf(TEXT("%s: %s"), RoomName, *Detail));
			Check(bReached, FString::Printf(TEXT("nav path from Bridge to %s"), RoomName), Detail);
		}
	}

	const float SeedCountF = static_cast<float>(SeedCount);
	const float MeanRooms = static_cast<float>(RoomsTotal) / SeedCountF;
	const float MeanCover = static_cast<float>(CoverTotal) / SeedCountF;

	Check(LayoutsMade == SeedCount, TEXT("every seed makes a layout"),
		FString::Printf(TEXT("%d of %d seeds"), LayoutsMade, SeedCount));
	Check(SeedsWithBothRooms == SeedCount, TEXT("every seed holds the four required rooms"),
		FString::Printf(TEXT("%d of %d seeds hold Bridge, Engineering, Medical and Hangar"),
			SeedsWithBothRooms, SeedCount));
	Check(SeedsWithBentT == SeedCount, TEXT("every seed holds a bent T corridor"),
		FString::Printf(TEXT("%d of %d seeds hold a three-room bent T corridor"),
			SeedsWithBentT, SeedCount));
	Check(SeedsWithoutCorner == 0 && SeedsWithoutT == 0, TEXT("every seed holds a corner and a T corridor cell"),
		FString::Printf(TEXT("%d corner cells (min %d, max %d), %d T cells (min %d, max %d); %d seeds lack a corner, %d lack a T"),
			CornerCellsTotal, CornerCellsMin, CornerCellsMax, TCellsTotal, TCellsMin, TCellsMax,
			SeedsWithoutCorner, SeedsWithoutT));
	Check(NavCount == 0, TEXT("no nav violation over 100 seeds"),
		NavCount == 0 ? TEXT("0 findings") : FString::Printf(TEXT("%d findings"), NavCount));
	Check(CoverCount == 0, TEXT("no cover violation over 100 seeds"),
		CoverCount == 0 ? TEXT("0 findings") : FString::Printf(TEXT("%d findings"), CoverCount));
	Check(CorridorProblems == 0, TEXT("every corridor has its floor, ceiling and closed side walls"),
		FString::Printf(TEXT("%d corridors, %d shell parts checked over %d seeds, %d missing"),
			CorridorsChecked, CorridorPartsChecked, SeedCount, CorridorProblems));
	Check(RoomWallsChecked > 0 && RoomWallProblems == 0,
		TEXT("every room wall is closed except at its doors"),
		FString::Printf(TEXT("%d room walls checked over %d seeds, %d gaps or closed doors%s%s"),
			RoomWallsChecked, SeedCount, RoomWallProblems,
			FirstRoomWallProblem.IsEmpty() ? TEXT("") : TEXT(", first: "), *FirstRoomWallProblem));
	Check(DoorlessWallsChecked > 0 && DoorlessWallProblems == 0,
		TEXT("every room wall without a door is closed end to end"),
		FString::Printf(TEXT("%d doorless room walls checked over %d seeds, %d open%s%s"),
			DoorlessWallsChecked, SeedCount, DoorlessWallProblems,
			FirstDoorlessWallGap.IsEmpty() ? TEXT("") : TEXT(", first: "), *FirstDoorlessWallGap));
	Check(PartsBuilt > 0 && CoverParts == LastLayout.Cover.Num(),
		TEXT("the kit builds a part for every cover piece"),
		FString::Printf(TEXT("%d parts, %d walls, %d cover pieces of %d"),
			PartsBuilt, WallParts, CoverParts, LastLayout.Cover.Num()));
	Check(DoorBlocks == 0, TEXT("no wall blocks a door in the built kit"),
		FString::Printf(TEXT("%d room doors, %d blocks"), LastLayout.Rooms.Num(), DoorBlocks));
	Check(DoorGapCount > 0 && BadDoorGaps == 0,
		TEXT("seed 100 doorway wall gaps are centred and 336 cm wide"),
		FString::Printf(TEXT("%d doorways, max stop error %.2f cm, %d bad%s%s"),
			DoorGapCount, MaxDoorGapErrorCm, BadDoorGaps,
			FirstDoorGapProblem.IsEmpty() ? TEXT("") : TEXT(", first: "), *FirstDoorGapProblem));
	Check(DoorHeaderCount > 0 && BadDoorHeaders == 0,
		TEXT("seed 100 doorway headers sit at 450 cm clear height"),
		FString::Printf(TEXT("%d doorways, max header error %.2f cm, %d bad%s%s"),
			DoorHeaderCount, MaxDoorHeaderErrorCm, BadDoorHeaders,
			FirstDoorHeaderProblem.IsEmpty() ? TEXT("") : TEXT(", first: "), *FirstDoorHeaderProblem));
	auto MissingSeedsText = [](const TArray<int32>& MissingSeeds)
	{
		if (MissingSeeds.Num() == 0)
		{
			return FString(TEXT("none"));
		}
		TArray<FString> Parts;
		for (int32 Index = 0; Index < MissingSeeds.Num() && Index < 8; ++Index)
		{
			Parts.Add(FString::FromInt(MissingSeeds[Index]));
		}
		FString Text = FString::Join(Parts, TEXT(","));
		if (MissingSeeds.Num() > 8)
		{
			Text += FString::Printf(TEXT("... (%d seeds)"), MissingSeeds.Num());
		}
		return Text;
	};
	Check(ModuleSeeds[3] == SeedCount && ModuleSeeds[4] == SeedCount && ModuleSeeds[5] == SeedCount,
		TEXT("every seed places cross, airlock and cargo bay kit modules"),
		FString::Printf(TEXT("straight %d/%d, corner %d/%d, T %d/%d, cross %d/%d, airlock %d/%d, cargo bay %d/%d; missing cross: %s; missing airlock: %s; missing cargo bay: %s"),
			ModuleSeeds[0], SeedCount, ModuleSeeds[1], SeedCount, ModuleSeeds[2], SeedCount,
			ModuleSeeds[3], SeedCount, ModuleSeeds[4], SeedCount, ModuleSeeds[5], SeedCount,
			*MissingSeedsText(SeedsMissingCross), *MissingSeedsText(SeedsMissingAirlock), *MissingSeedsText(SeedsMissingCargoBay)));
	Check(CargoRoomsChecked > 0 && CargoBayProblems == 0,
		TEXT("every Cargo room places the CargoBay mesh at its room centre"),
		FString::Printf(TEXT("%d seeds, %d Cargo rooms (%d optional), %d bad placements, max centre error %.2f cm%s%s"),
			CargoRoomSeeds, CargoRoomsChecked, OptionalCargoRooms, CargoBayProblems, MaxCargoCenterErrorCm,
			FirstCargoBayProblem.IsEmpty() ? TEXT("") : TEXT(", first: "), *FirstCargoBayProblem));

	TArray<FString> Report;
	Report.Add(FString::Printf(TEXT("STATION SEED CHECK: %d seeds (%d to %d)"),
		SeedCount, SeedFirst, SeedFirst + SeedCount - 1));
	Report.Add(FString::Printf(TEXT("guaranteed rooms: Bridge %d, Engineering %d, Medical %d, Hangar %d of %d seeds"),
		RoleCounts[0], RoleCounts[1], RoleCounts[2], RoleCounts[3], SeedCount));
	Report.Add(FString::Printf(TEXT("bent T corridors: %d of %d seeds"), SeedsWithBentT, SeedCount));
	Report.Add(FString::Printf(TEXT("corridor cell shapes over %d seeds: corner %d (min %d, max %d), T %d (min %d, max %d); seeds lacking corner %d, T %d"),
		SeedCount, CornerCellsTotal, CornerCellsMin, CornerCellsMax, TCellsTotal, TCellsMin, TCellsMax,
		SeedsWithoutCorner, SeedsWithoutT));
	Report.Add(FString::Printf(TEXT("rebuilt station kit module audit over %d seeds: straight %d, corner %d, T %d, cross %d, airlock %d, cargo bay %d"),
		SeedCount, ModuleSeeds[0], ModuleSeeds[1], ModuleSeeds[2], ModuleSeeds[3], ModuleSeeds[4], ModuleSeeds[5]));
	Report.Add(FString::Printf(TEXT("seeds missing kit modules: cross %d (%s), airlock %d (%s), cargo bay %d (%s)"),
		SeedsMissingCross.Num(), *MissingSeedsText(SeedsMissingCross),
		SeedsMissingAirlock.Num(), *MissingSeedsText(SeedsMissingAirlock),
		SeedsMissingCargoBay.Num(), *MissingSeedsText(SeedsMissingCargoBay)));
	Report.Add(FString::Printf(TEXT("cargo bay mesh placement: %d seeds, %d Cargo rooms (%d optional), %d bad placements, max centre error %.2f cm"),
		CargoRoomSeeds, CargoRoomsChecked, OptionalCargoRooms, CargoBayProblems, MaxCargoCenterErrorCm));
	Report.Add(FString::Printf(TEXT("rooms per seed: min %d, max %d, mean %.2f"), RoomsMin, RoomsMax, MeanRooms));
	Report.Add(FString::Printf(TEXT("cover pieces per seed: min %d, max %d, mean %.2f"), CoverMin, CoverMax, MeanCover));
	Report.Add(FString::Printf(TEXT("violations: nav %d, cover %d, corridor %d over %d seeds"),
		NavCount, CoverCount, CorridorProblems, SeedCount));
	Report.Add(FString::Printf(TEXT("navmesh paths from Bridge on seed %d (bounds %s, build %s):"), LastLayout.Seed,
		bNavBoundsPlaced ? TEXT("placed") : TEXT("missing"), bNavBuilt ? TEXT("done") : TEXT("failed")));
	for (const FString& PathLine : NavPathLines)
	{
		Report.Add(FString::Printf(TEXT("  %s"), *PathLine));
	}
	Report.Add(FString::Printf(TEXT("built kit for seed %d: %d rooms, %d corridors, %d parts (%d walls, %d cover, %d floor and ceiling)"),
		LastLayout.Seed, RoomCount, CorridorCount, PartsBuilt, WallParts, CoverParts, PartsBuilt - WallParts - CoverParts));
	Report.Add(FString::Printf(TEXT("corridor shell checks: %d corridors (%d floor, ceiling and closed side wall parts; cell-based corridors checked per cell) over %d seeds, %d missing"),
		CorridorsChecked, CorridorPartsChecked, SeedCount, CorridorProblems));
	Report.Add(FString::Printf(TEXT("layout dump for seed %d:"), LastLayout.Seed));
	SRStation::DescribeLayout(LastLayout, Report);
	if (FirstProblems.Num() > 0)
	{
		Report.Add(TEXT("first findings:"));
		for (const FString& Problem : FirstProblems)
		{
			Report.Add(FString::Printf(TEXT("  %s"), *Problem));
		}
	}
	auto RoleSeedsText = [&RoleSeedLists](int32 RoleIndex)
	{
		TArray<FString> Parts;
		for (int32 Index = 0; Index < RoleSeedLists[RoleIndex].Num() && Index < 8; ++Index)
		{
			Parts.Add(FString::FromInt(RoleSeedLists[RoleIndex][Index]));
		}
		FString Text = Parts.Num() > 0 ? FString::Join(Parts, TEXT(",")) : FString(TEXT("none"));
		if (RoleSeedLists[RoleIndex].Num() > 8)
		{
			Text += TEXT(",...");
		}
		return Text;
	};
	const int32 BarracksRole = static_cast<int32>(SRStation::ERoomRole::Barracks);
	const int32 ArmoryRole = static_cast<int32>(SRStation::ERoomRole::Armory);
	const int32 GalleyRole = static_cast<int32>(SRStation::ERoomRole::Galley);
	const int32 ReactorRole = static_cast<int32>(SRStation::ERoomRole::Reactor);
	Check(RoleSeeds[BarracksRole] > 0 && RoleSeeds[ArmoryRole] > 0 && RoleSeeds[GalleyRole] > 0,
		TEXT("the seed set holds Barracks, Armory and Galley rooms"),
		FString::Printf(TEXT("Barracks %d seeds (%s), Armory %d seeds (%s), Galley %d seeds (%s)"),
			RoleSeeds[BarracksRole], *RoleSeedsText(BarracksRole),
			RoleSeeds[ArmoryRole], *RoleSeedsText(ArmoryRole),
			RoleSeeds[GalleyRole], *RoleSeedsText(GalleyRole)));
	Check(PropChecks > 0 && PropWallClips == 0 && PropDoorBlocks == 0 && PropCargoShellTouches == 0 && PropUnplaced == 0,
		TEXT("no prop clips a wall, blocks a door or touches the cargo bay shell"),
		FString::Printf(TEXT("%d props (%d room, %d corridor) over %d seeds: %d wall clips, %d door blocks, %d cargo bay shell touches, %d unplaced%s%s"),
			PropChecks, PropRoomsChecked, PropCorridorsChecked, SeedCount, PropWallClips, PropDoorBlocks,
			PropCargoShellTouches, PropUnplaced,
			FirstPropProblem.IsEmpty() ? TEXT("") : TEXT(", first: "), *FirstPropProblem));
	Report.Add(FString::Printf(TEXT("prop placement over %d seeds: %d props (%d room, %d corridor), %d wall clips, %d door blocks, %d cargo bay shell touches, %d unplaced"),
		SeedCount, PropChecks, PropRoomsChecked, PropCorridorsChecked, PropWallClips, PropDoorBlocks,
		PropCargoShellTouches, PropUnplaced));
	Report.Add(FString::Printf(TEXT("optional room roles over %d seeds: Barracks %d seeds / %d rooms (%s); Armory %d seeds / %d rooms (%s); Galley %d seeds / %d rooms (%s); Reactor %d seeds / %d rooms (%s)"),
		SeedCount, RoleSeeds[BarracksRole], RoleRooms[BarracksRole], *RoleSeedsText(BarracksRole),
		RoleSeeds[ArmoryRole], RoleRooms[ArmoryRole], *RoleSeedsText(ArmoryRole),
		RoleSeeds[GalleyRole], RoleRooms[GalleyRole], *RoleSeedsText(GalleyRole),
		RoleSeeds[ReactorRole], RoleRooms[ReactorRole], *RoleSeedsText(ReactorRole)));
	Report.Append(Results);
	Report.Add(FString::Printf(TEXT("RESULT: %s (%d checks, %d failed)"),
		Failures == 0 ? TEXT("PASS") : TEXT("FAIL"), Checks, Failures));

	const FString ReportPath = FPaths::ProjectSavedDir() / TEXT("StationSeedReport.txt");
	FFileHelper::SaveStringToFile(FString::Join(Report, TEXT("\n")) + TEXT("\n"), *ReportPath);

	for (const FString& Line : Report)
	{
		UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[StationSeeds] %s"), *Line);
	}
	UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[StationSeeds] report: %s"), *ReportPath);
}

void ASRStationSeedCheck::Check(bool bCondition, const FString& Step, const FString& Detail)
{
	++Checks;
	const FString Line = FString::Printf(TEXT("%s  %-46s %s"), bCondition ? TEXT("PASS") : TEXT("FAIL"), *Step, *Detail);
	Results.Add(Line);
	if (bCondition)
	{
		UE_LOG(LogAetherwakeEmpires, Log, TEXT("[StationSeeds] %s"), *Line);
	}
	else
	{
		++Failures;
		UE_LOG(LogAetherwakeEmpires, Error, TEXT("[StationSeeds] %s"), *Line);
	}
}

void ASRStationSeedCheck::Finish()
{
	if (bFinished)
	{
		return;
	}
	bFinished = true;

	const FString Summary = FString::Printf(TEXT("RESULT: %s (%d checks, %d failed)"),
		Failures == 0 ? TEXT("PASS") : TEXT("FAIL"), Checks, Failures);
	UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[StationSeeds] %s"), *Summary);

	FPlatformMisc::RequestExit(false);
}
