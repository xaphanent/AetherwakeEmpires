#pragma once

#include "CoreMinimal.h"

/**
 * Station generation v1 data. Two things live here: the room graph (rooms, doors, corridors,
 * cover) and the parts the modular kit builds from it. Everything is plain code, so a seed
 * run needs no assets and no level.
 */
namespace SRStation
{
	/** One floor grid cell. A corridor is one cell wide, so a passage is 5 m. */
	constexpr float CellCm = 500.0f;
	constexpr float WallThicknessCm = 20.0f;
	constexpr float RoomHeightCm = 500.0f;
	/** The station grid is 40 cells across, so a station spans 200 m at most. */
	constexpr int32 GridCells = 40;
	/** Cover keeps this distance from a door opening, in cm. */
	constexpr float DoorClearanceCm = 120.0f;
	/** The Bridge high-cover piece stands this far ahead of the room centre (the PlayerStart) on +Y. */
	constexpr float HighCoverAheadOfStartCm = 520.0f;

	enum class ERoomRole : uint8
	{
		Bridge,
		Engineering,
		Medical,
		Hangar,
		Barracks,
		Cargo,
		Armory,
		Galley,
		Reactor
	};

	const TCHAR* RoleName(ERoomRole Role);
	/** The four rooms every seed must hold. */
	bool IsGuaranteedRole(ERoomRole Role);

	/** Inclusive cell rectangle on the station grid. */
	struct FGridRect
	{
		FIntPoint Min = FIntPoint::ZeroValue;
		FIntPoint Max = FIntPoint::ZeroValue;

		bool IsValid() const { return Max.X >= Min.X && Max.Y >= Min.Y; }
		bool Overlaps(const FGridRect& Other) const
		{
			return Min.X <= Other.Max.X && Other.Min.X <= Max.X
				&& Min.Y <= Other.Max.Y && Other.Min.Y <= Max.Y;
		}
		/** True when the two rectangles share a wall line and nothing lies between them. */
		bool Touches(const FGridRect& Other) const
		{
			if (Overlaps(Other))
			{
				return false;
			}
			const bool bXRowsOverlap = Min.Y <= Other.Max.Y && Other.Min.Y <= Max.Y;
			const bool bYRowsOverlap = Min.X <= Other.Max.X && Other.Min.X <= Max.X;
			if (bXRowsOverlap && (Max.X + 1 == Other.Min.X || Other.Max.X + 1 == Min.X))
			{
				return true;
			}
			if (bYRowsOverlap && (Max.Y + 1 == Other.Min.Y || Other.Max.Y + 1 == Min.Y))
			{
				return true;
			}
			return false;
		}
	};

	inline float CellToWorld(const int32 Cell)
	{
		return (static_cast<float>(Cell) - GridCells * 0.5f) * CellCm;
	}

	inline FVector WorldMin(const FGridRect& Rect)
	{
		return FVector(CellToWorld(Rect.Min.X), CellToWorld(Rect.Min.Y), 0.0f);
	}

	inline FVector WorldMax(const FGridRect& Rect)
	{
		return FVector(CellToWorld(Rect.Max.X + 1), CellToWorld(Rect.Max.Y + 1), 0.0f);
	}

	constexpr float DoorOpeningWidthCm = 336.0f;
	constexpr float DoorOpeningHeightCm = 450.0f;

	/**
	 * World box of a door opening: the strip cells at full room height, with no extra thickness.
	 * A wall that ends at the opening edge therefore only touches this box, and the checks shrink
	 * it by 1 cm so that a touching wall is not read as a block. Keep this full cell box for the
	 * cover clearance rule.
	 */
	inline FBox DoorBox(const FGridRect& Door)
	{
		const FVector Min = WorldMin(Door);
		const FVector Max = WorldMax(Door);
		return FBox(FVector(Min.X, Min.Y, 0.0f), FVector(Max.X, Max.Y, RoomHeightCm));
	}

	/** True when a door lies on the room's Min X or Max X wall (so the gap runs along Y). */
	inline bool DoorIsOnVerticalWall(const FGridRect& Door, const FGridRect& RoomCells)
	{
		return Door.Min.X == Door.Max.X
			&& (Door.Min.X == RoomCells.Min.X || Door.Min.X == RoomCells.Max.X);
	}

	/**
	 * World box of the clear door opening: the door cell strip, narrowed to the centred
	 * 336 cm wide visible frame opening and capped at the 450 cm clear height. The
	 * thickness axis keeps the full cell depth.
	 */
	inline FBox DoorClearBox(const FGridRect& Door, bool bVerticalWall)
	{
		const FVector Min = WorldMin(Door);
		const FVector Max = WorldMax(Door);
		FVector ClearMin(Min.X, Min.Y, 0.0f);
		FVector ClearMax(Max.X, Max.Y, DoorOpeningHeightCm);
		const float HalfOpening = DoorOpeningWidthCm * 0.5f;
		if (bVerticalWall)
		{
			const float CenterY = (Min.Y + Max.Y) * 0.5f;
			ClearMin.Y = CenterY - HalfOpening;
			ClearMax.Y = CenterY + HalfOpening;
		}
		else
		{
			const float CenterX = (Min.X + Max.X) * 0.5f;
			ClearMin.X = CenterX - HalfOpening;
			ClearMax.X = CenterX + HalfOpening;
		}
		return FBox(ClearMin, ClearMax);
	}

	/** Clear door opening with the wall side taken from the room cells. */
	inline FBox DoorClearBox(const FGridRect& Door, const FGridRect& RoomCells)
	{
		return DoorClearBox(Door, DoorIsOnVerticalWall(Door, RoomCells));
	}

	/** Clear door opening from the door cell shape alone; prefer the room-aware overload for 1x1 doors. */
	inline FBox DoorClearBox(const FGridRect& Door)
	{
		if (Door.Min.X == Door.Max.X && Door.Min.Y != Door.Max.Y)
		{
			return DoorClearBox(Door, true);
		}
		return DoorClearBox(Door, false);
	}

	struct FRoom
	{
		ERoomRole Role = ERoomRole::Bridge;
		FGridRect Cells;
		bool bGuaranteed = false;
		/** Door openings on this room's walls, one cell thick on the wall line. */
		TArray<FGridRect> Doors;
	};

	struct FCorridor
	{
		/** Bounding rectangle for a straight corridor, or the bounds of CellList for a bent one. */
		FGridRect Cells;
		int32 RoomA = INDEX_NONE;
		int32 RoomB = INDEX_NONE;
		/** Optional third room for a T junction. */
		int32 RoomC = INDEX_NONE;
		/**
		 * Occupied cells for a bent or branching corridor. Empty means Cells is the full
		 * run. A cell list lets one corridor hold corners and a T junction while the
		 * shell cubes and visual kit follow the same opening edges.
		 */
		TArray<FIntPoint> CellList;
		/** Live corridor cells that show the airlock frame and an openable blast door. */
		TArray<FIntPoint> AirlockCells;
	};

	inline FGridRect CellRect(const FIntPoint& Cell)
	{
		FGridRect Rect;
		Rect.Min = Cell;
		Rect.Max = Cell;
		return Rect;
	}

	/** All cells a corridor occupies. Straight corridors expand their Cells rectangle. */
	inline void CorridorCells(const FCorridor& Corridor, TArray<FIntPoint>& OutCells)
	{
		if (Corridor.CellList.Num() > 0)
		{
			OutCells = Corridor.CellList;
			return;
		}
		for (int32 Y = Corridor.Cells.Min.Y; Y <= Corridor.Cells.Max.Y; ++Y)
		{
			for (int32 X = Corridor.Cells.Min.X; X <= Corridor.Cells.Max.X; ++X)
			{
				OutCells.Add(FIntPoint(X, Y));
			}
		}
	}

	inline bool CorridorJoinsRoom(const FCorridor& Corridor, int32 RoomIndex)
	{
		return Corridor.RoomA == RoomIndex || Corridor.RoomB == RoomIndex || Corridor.RoomC == RoomIndex;
	}

	inline bool IsDoorCell(const FRoom& Room, const FIntPoint& Cell)
	{
		for (const FGridRect& Door : Room.Doors)
		{
			if (Cell.X >= Door.Min.X && Cell.X <= Door.Max.X && Cell.Y >= Door.Min.Y && Cell.Y <= Door.Max.Y)
			{
				return true;
			}
		}
		return false;
	}

	inline bool IsLayoutDoorCell(const TArray<FRoom>& Rooms, const FIntPoint& Cell)
	{
		for (const FRoom& Room : Rooms)
		{
			if (IsDoorCell(Room, Cell))
			{
				return true;
			}
		}
		return false;
	}

	inline bool IsLayoutRoomCell(const TArray<FRoom>& Rooms, const FIntPoint& Cell)
	{
		for (const FRoom& Room : Rooms)
		{
			if (Cell.X >= Room.Cells.Min.X && Cell.X <= Room.Cells.Max.X
				&& Cell.Y >= Room.Cells.Min.Y && Cell.Y <= Room.Cells.Max.Y)
			{
				return true;
			}
		}
		return false;
	}

	struct FCoverPiece
	{
		int32 Room = INDEX_NONE;
		FVector Center = FVector::ZeroVector;
		FVector Extent = FVector(60.0f, 40.0f, 55.0f);
	};

	struct FLayout
	{
		int32 Seed = 0;
		TArray<FRoom> Rooms;
		TArray<FCorridor> Corridors;
		TArray<FCoverPiece> Cover;

		int32 FindRoom(ERoomRole Role) const
		{
			for (int32 Index = 0; Index < Rooms.Num(); ++Index)
			{
				if (Rooms[Index].Role == Role)
				{
					return Index;
				}
			}
			return INDEX_NONE;
		}
	};

	/** One part the kit built: a floor, wall, ceiling or cover box in world space. */
	struct FPart
	{
		FBox Box = FBox(ForceInit);
		bool bWall = false;
		bool bCover = false;
	};

	/** One finding from the layout checks. Kind reads "nav" or "cover". */
	struct FViolation
	{
		FString Kind;
		FString Text;
	};
}
