#include "Station/SRStationLayout.h"

namespace SRStation
{
	const TCHAR* RoleName(ERoomRole Role)
	{
		switch (Role)
		{
		case ERoomRole::Bridge: return TEXT("Bridge");
		case ERoomRole::Engineering: return TEXT("Engineering");
		case ERoomRole::Medical: return TEXT("Medical");
		case ERoomRole::Hangar: return TEXT("Hangar");
		case ERoomRole::Barracks: return TEXT("Barracks");
		case ERoomRole::Cargo: return TEXT("Cargo");
		case ERoomRole::Armory: return TEXT("Armory");
		case ERoomRole::Galley: return TEXT("Galley");
		case ERoomRole::Reactor: return TEXT("Reactor");
		}
		return TEXT("Room");
	}

	bool IsGuaranteedRole(ERoomRole Role)
	{
		return Role == ERoomRole::Bridge || Role == ERoomRole::Engineering
			|| Role == ERoomRole::Medical || Role == ERoomRole::Hangar;
	}

	namespace
	{
		FGridRect MakeRect(int32 X0, int32 Y0, int32 X1, int32 Y1)
		{
			FGridRect Rect;
			Rect.Min = FIntPoint(X0, Y0);
			Rect.Max = FIntPoint(X1, Y1);
			return Rect;
		}

		int32 AddRoom(FLayout& Layout, ERoomRole Role, const FGridRect& Cells, bool bGuaranteed)
		{
			FRoom& Room = Layout.Rooms.AddDefaulted_GetRef();
			Room.Role = Role;
			Room.Cells = Cells;
			Room.bGuaranteed = bGuaranteed;
			return Layout.Rooms.Num() - 1;
		}

		/** Put a door on the room wall that faces the corridor, when the corridor ends next to it. */
		void AddDoor(FLayout& Layout, int32 RoomIndex, const FGridRect& Corridor)
		{
			FRoom& Room = Layout.Rooms[RoomIndex];
			FGridRect Door;
			if (Corridor.Min.X > Room.Cells.Max.X)
			{
				Door = MakeRect(Room.Cells.Max.X, Corridor.Min.Y, Room.Cells.Max.X, Corridor.Max.Y);
			}
			else if (Corridor.Max.X < Room.Cells.Min.X)
			{
				Door = MakeRect(Room.Cells.Min.X, Corridor.Min.Y, Room.Cells.Min.X, Corridor.Max.Y);
			}
			else if (Corridor.Min.Y > Room.Cells.Max.Y)
			{
				Door = MakeRect(Corridor.Min.X, Room.Cells.Max.Y, Corridor.Max.X, Room.Cells.Max.Y);
			}
			else if (Corridor.Max.Y < Room.Cells.Min.Y)
			{
				Door = MakeRect(Corridor.Min.X, Room.Cells.Min.Y, Corridor.Max.X, Room.Cells.Min.Y);
			}
			else
			{
				return;
			}
			Room.Doors.Add(Door);
		}

		void AddDoorCell(FLayout& Layout, int32 RoomIndex, int32 X, int32 Y)
		{
			Layout.Rooms[RoomIndex].Doors.Add(MakeRect(X, Y, X, Y));
		}

		void AddCorridor(FLayout& Layout, const FGridRect& Cells, int32 RoomA, int32 RoomB)
		{
			FCorridor& Corridor = Layout.Corridors.AddDefaulted_GetRef();
			Corridor.Cells = Cells;
			Corridor.RoomA = RoomA;
			Corridor.RoomB = RoomB;
			AddDoor(Layout, RoomA, Cells);
			AddDoor(Layout, RoomB, Cells);
		}

		bool CorridorClearOverlaps(const FCorridor& Corridor, const FGridRect& Clear)
		{
			if (Corridor.CellList.Num() == 0)
			{
				return Clear.Overlaps(Corridor.Cells);
			}
			for (const FIntPoint& Cell : Corridor.CellList)
			{
				if (Clear.Overlaps(CellRect(Cell)))
				{
					return true;
				}
			}
			return false;
		}

		FGridRect Grown(const FGridRect& Rect, int32 Cells)
		{
			FGridRect Out = Rect;
			Out.Min -= FIntPoint(Cells, Cells);
			Out.Max += FIntPoint(Cells, Cells);
			return Out;
		}

		bool InsideGrid(const FGridRect& Rect)
		{
			return Rect.Min.X >= 1 && Rect.Min.Y >= 1
				&& Rect.Max.X <= GridCells - 2 && Rect.Max.Y <= GridCells - 2;
		}

		/** A room needs one clear cell around it, so two rooms never share a wall by accident. */
		bool RoomFits(const FLayout& Layout, const FGridRect& Rect)
		{
			if (!InsideGrid(Rect))
			{
				return false;
			}
			const FGridRect Clear = Grown(Rect, 1);
			for (const FRoom& Room : Layout.Rooms)
			{
				if (Clear.Overlaps(Room.Cells))
				{
					return false;
				}
			}
			for (const FCorridor& Corridor : Layout.Corridors)
			{
				if (CorridorClearOverlaps(Corridor, Clear))
				{
					return false;
				}
			}
			return true;
		}

		/** A corridor may touch its own room, but nothing else may sit beside it. */
		bool CorridorFits(const FLayout& Layout, const FGridRect& Rect, int32 AllowRoom)
		{
			if (!InsideGrid(Rect))
			{
				return false;
			}
			const FGridRect Clear = Grown(Rect, 1);
			for (int32 Index = 0; Index < Layout.Rooms.Num(); ++Index)
			{
				if (Index != AllowRoom && Clear.Overlaps(Layout.Rooms[Index].Cells))
				{
					return false;
				}
			}
			for (const FCorridor& Corridor : Layout.Corridors)
			{
				if (CorridorClearOverlaps(Corridor, Clear))
				{
					return false;
				}
			}
			return true;
		}

		FIntPoint AddCell(const FIntPoint& A, const FIntPoint& B)
		{
			return FIntPoint(A.X + B.X, A.Y + B.Y);
		}

		/** Cell block a room would occupy if its door cell is Near and it extends away along ExtendDir. */
		FGridRect RoomAtDoor(const FIntPoint& Near, const FIntPoint& ExtendDir, int32 Depth, int32 Width)
		{
			FGridRect Rect;
			if (ExtendDir.X != 0)
			{
				const int32 FarX = Near.X + ExtendDir.X * (Depth - 1);
				Rect.Min.X = FMath::Min(Near.X, FarX);
				Rect.Max.X = FMath::Max(Near.X, FarX);
				Rect.Min.Y = Near.Y - Width / 2;
				Rect.Max.Y = Rect.Min.Y + Width - 1;
			}
			else
			{
				const int32 FarY = Near.Y + ExtendDir.Y * (Depth - 1);
				Rect.Min.Y = FMath::Min(Near.Y, FarY);
				Rect.Max.Y = FMath::Max(Near.Y, FarY);
				Rect.Min.X = Near.X - Width / 2;
				Rect.Max.X = Rect.Min.X + Width - 1;
			}
			return Rect;
		}

		bool CellInsideGrid(const FIntPoint& Cell)
		{
			return Cell.X >= 1 && Cell.Y >= 1 && Cell.X <= GridCells - 2 && Cell.Y <= GridCells - 2;
		}

		bool CellInRect(const FGridRect& Rect, const FIntPoint& Cell)
		{
			return Cell.X >= Rect.Min.X && Cell.X <= Rect.Max.X && Cell.Y >= Rect.Min.Y && Cell.Y <= Rect.Max.Y;
		}

		FGridRect CellsBounds(const TArray<FIntPoint>& Cells)
		{
			FGridRect Rect;
			Rect.Min = Cells[0];
			Rect.Max = Cells[0];
			for (const FIntPoint& Cell : Cells)
			{
				Rect.Min.X = FMath::Min(Rect.Min.X, Cell.X);
				Rect.Min.Y = FMath::Min(Rect.Min.Y, Cell.Y);
				Rect.Max.X = FMath::Max(Rect.Max.X, Cell.X);
				Rect.Max.Y = FMath::Max(Rect.Max.Y, Cell.Y);
			}
			return Rect;
		}

		bool RoomClearOfLayout(const FLayout& Layout, const FGridRect& Rect)
		{
			if (!InsideGrid(Rect))
			{
				return false;
			}
			const FGridRect Clear = Grown(Rect, 1);
			for (const FRoom& Room : Layout.Rooms)
			{
				if (Clear.Overlaps(Room.Cells))
				{
					return false;
				}
			}
			for (const FCorridor& Corridor : Layout.Corridors)
			{
				if (CorridorClearOverlaps(Corridor, Clear))
				{
					return false;
				}
			}
			return true;
		}

		/**
		 * A bent T corridor may touch only the door cells of the rooms it joins. Against every
		 * other fixed room it keeps the same grown-by-one clearance as a straight corridor.
		 */
		bool CorridorPathClear(const FLayout& Layout, const TArray<FIntPoint>& Cells, int32 SourceRoom,
			const FIntPoint& SourceDoor, const FGridRect& RoomB, const FIntPoint& DoorB,
			const FGridRect& RoomC, const FIntPoint& DoorC)
		{
			TSet<FIntPoint> PathSet;
			for (const FIntPoint& Cell : Cells)
			{
				if (!CellInsideGrid(Cell))
				{
					return false;
				}
				if (PathSet.Contains(Cell))
				{
					return false;
				}
				PathSet.Add(Cell);
			}

			const FIntPoint Deltas[4] = { FIntPoint(1, 0), FIntPoint(-1, 0), FIntPoint(0, 1), FIntPoint(0, -1) };
			for (const FIntPoint& Cell : Cells)
			{
				const FGridRect CellClear = Grown(CellRect(Cell), 1);
				for (int32 RoomIndex = 0; RoomIndex < Layout.Rooms.Num(); ++RoomIndex)
				{
					const FGridRect& RoomCells = Layout.Rooms[RoomIndex].Cells;
					if (CellInRect(RoomCells, Cell))
					{
						return false;
					}
					if (RoomIndex == SourceRoom)
					{
						for (const FIntPoint& Delta : Deltas)
						{
							const FIntPoint Neighbor = AddCell(Cell, Delta);
							if (CellInRect(RoomCells, Neighbor) && Neighbor != SourceDoor)
							{
								return false;
							}
						}
					}
					else if (CellClear.Overlaps(RoomCells))
					{
						return false;
					}
				}
				for (const FCorridor& Corridor : Layout.Corridors)
				{
					TArray<FIntPoint> OtherCells;
					CorridorCells(Corridor, OtherCells);
					for (const FIntPoint& Other : OtherCells)
					{
						if (FMath::Abs(Other.X - Cell.X) <= 1 && FMath::Abs(Other.Y - Cell.Y) <= 1)
						{
							return false;
						}
					}
				}
				if (CellInRect(RoomB, Cell) || CellInRect(RoomC, Cell))
				{
					return false;
				}
				for (const FIntPoint& Delta : Deltas)
				{
					const FIntPoint Neighbor = AddCell(Cell, Delta);
					if (CellInRect(RoomB, Neighbor) && Neighbor != DoorB)
					{
						return false;
					}
					if (CellInRect(RoomC, Neighbor) && Neighbor != DoorC)
					{
						return false;
					}
				}
			}
			return true;
		}

		struct FTExtraPlacement
		{
			int32 SourceIndex = INDEX_NONE;
			FIntPoint Door = FIntPoint::ZeroValue;
			TArray<FIntPoint> Cells;
			FGridRect RoomB;
			FIntPoint DoorB = FIntPoint::ZeroValue;
			FGridRect RoomC;
			FIntPoint DoorC = FIntPoint::ZeroValue;
		};

		/**
		 * Place two optional rooms through one bent T corridor. The stem leaves the fixed Bridge
		 * south wall and runs four cells down to the open space below the fixed rooms. All
		 * placements there are found by a fixed enumeration, so every seed gets a valid bent T
		 * without random attempts or a straight-corridor fallback.
		 */
		void PlaceTExtraPair(FLayout& Layout, FRandomStream& Stream, ERoomRole RoleB, ERoomRole RoleC)
		{
			const int32 SourceIndex = Layout.FindRoom(ERoomRole::Bridge);
			checkf(Layout.Rooms.IsValidIndex(SourceIndex), TEXT("bent T placement needs the fixed Bridge room"));
			if (!Layout.Rooms.IsValidIndex(SourceIndex))
			{
				return;
			}
			const FRoom& Source = Layout.Rooms[SourceIndex];
			const FIntPoint Dir(0, -1);
			const FIntPoint Perp(-Dir.Y, Dir.X);
			const int32 StemLen = 4;

			TArray<FTExtraPlacement> Candidates;
			for (int32 DoorX = Source.Cells.Min.X + 1; DoorX <= Source.Cells.Max.X - 1; ++DoorX)
			{
				const FIntPoint Door(DoorX, Source.Cells.Min.Y);
				bool bDoorTaken = false;
				for (const FGridRect& ExistingDoor : Source.Doors)
				{
					if (CellInRect(ExistingDoor, Door))
					{
						bDoorTaken = true;
						break;
					}
				}
				if (bDoorTaken)
				{
					continue;
				}
				for (int32 Side = 0; Side < 2; ++Side)
				{
					const FIntPoint LeftDir = Side == 0 ? Perp : FIntPoint(-Perp.X, -Perp.Y);
					const FIntPoint RightDir(-LeftDir.X, -LeftDir.Y);
					for (int32 LeftLen = 2; LeftLen <= 3; ++LeftLen)
					{
						for (int32 BendLen = 1; BendLen <= 2; ++BendLen)
						{
							for (int32 DepthB = 4; DepthB <= 6; ++DepthB)
							{
								for (int32 WidthB = 4; WidthB <= 6; ++WidthB)
								{
									for (int32 DepthC = 4; DepthC <= 6; ++DepthC)
									{
										for (int32 WidthC = 4; WidthC <= 6; ++WidthC)
										{
											TArray<FIntPoint> Cells;
											Cells.Reserve(StemLen + LeftLen + BendLen + 1);
											for (int32 Step = 1; Step <= StemLen; ++Step)
											{
												Cells.Add(AddCell(Door, FIntPoint(Dir.X * Step, Dir.Y * Step)));
											}
											const FIntPoint Junction = Cells.Last();
											for (int32 Step = 1; Step <= LeftLen; ++Step)
											{
												Cells.Add(AddCell(Junction, FIntPoint(LeftDir.X * Step, LeftDir.Y * Step)));
											}
											const FIntPoint Corner = AddCell(Junction, RightDir);
											Cells.Add(Corner);
											FIntPoint BendEnd = Corner;
											for (int32 Step = 1; Step <= BendLen; ++Step)
											{
												BendEnd = AddCell(Corner, FIntPoint(Dir.X * Step, Dir.Y * Step));
												Cells.Add(BendEnd);
											}

											const FIntPoint LeftEnd = AddCell(Junction, FIntPoint(LeftDir.X * LeftLen, LeftDir.Y * LeftLen));
											const FIntPoint DoorB = AddCell(LeftEnd, LeftDir);
											const FIntPoint DoorC = AddCell(BendEnd, Dir);
											const FGridRect RoomB = RoomAtDoor(DoorB, LeftDir, DepthB, WidthB);
											const FGridRect RoomC = RoomAtDoor(DoorC, Dir, DepthC, WidthC);
											if (!RoomClearOfLayout(Layout, RoomB) || !RoomClearOfLayout(Layout, RoomC))
											{
												continue;
											}
											if (Grown(RoomB, 1).Overlaps(RoomC) || Grown(RoomC, 1).Overlaps(RoomB))
											{
												continue;
											}
											if (!CorridorPathClear(Layout, Cells, SourceIndex, Door, RoomB, DoorB, RoomC, DoorC))
											{
												continue;
											}
											FTExtraPlacement& Candidate = Candidates.AddDefaulted_GetRef();
											Candidate.SourceIndex = SourceIndex;
											Candidate.Door = Door;
											Candidate.Cells = MoveTemp(Cells);
											Candidate.RoomB = RoomB;
											Candidate.DoorB = DoorB;
											Candidate.RoomC = RoomC;
											Candidate.DoorC = DoorC;
										}
									}
								}
							}
						}
					}
				}
			}
			checkf(Candidates.Num() > 0, TEXT("fixed station skeleton must hold a bent T corridor placement"));
			if (Candidates.Num() == 0)
			{
				return;
			}
			const FTExtraPlacement& Chosen = Candidates[Stream.RandRange(0, Candidates.Num() - 1)];

			const int32 NewB = AddRoom(Layout, RoleB, Chosen.RoomB, false);
			const int32 NewC = AddRoom(Layout, RoleC, Chosen.RoomC, false);
			FCorridor& Corridor = Layout.Corridors.AddDefaulted_GetRef();
			Corridor.Cells = CellsBounds(Chosen.Cells);
			Corridor.RoomA = Chosen.SourceIndex;
			Corridor.RoomB = NewB;
			Corridor.RoomC = NewC;
			Corridor.CellList = Chosen.Cells;
			AddDoorCell(Layout, Chosen.SourceIndex, Chosen.Door.X, Chosen.Door.Y);
			AddDoorCell(Layout, NewB, Chosen.DoorB.X, Chosen.DoorB.Y);
			AddDoorCell(Layout, NewC, Chosen.DoorC.X, Chosen.DoorC.Y);
		}

		/** Add two short arms off a straight corridor cell, making a four-way cross junction. */
		bool TryAddCrossSpur(FLayout& Layout)
		{
			auto CellAvailable = [&Layout](const FIntPoint& Cell, const FIntPoint& Junction) -> bool
			{
				if (!CellInsideGrid(Cell))
				{
					return false;
				}
				const FGridRect CellBox = CellRect(Cell);
				const FGridRect Clear = Grown(CellBox, 1);
				for (const FRoom& Room : Layout.Rooms)
				{
					if (Clear.Overlaps(Room.Cells))
					{
						return false;
					}
					for (const FGridRect& Door : Room.Doors)
					{
						if (Clear.Overlaps(Door))
						{
							return false;
						}
					}
				}
				for (const FCorridor& Corridor : Layout.Corridors)
				{
					TArray<FIntPoint> Cells;
					CorridorCells(Corridor, Cells);
					for (const FIntPoint& Other : Cells)
					{
						if (Other == Junction)
						{
							continue;
						}
						// Only a direct neighbour would open another edge into the arm cell.
						const int32 Distance = FMath::Abs(Other.X - Cell.X) + FMath::Abs(Other.Y - Cell.Y);
						if (Other == Cell || Distance <= 1)
						{
							return false;
						}
					}
				}
				return true;
			};

			TSet<FIntPoint> CorridorCellsAll;
			TSet<FIntPoint> DoorCells;
			for (const FCorridor& Corridor : Layout.Corridors)
			{
				TArray<FIntPoint> Cells;
				SRStation::CorridorCells(Corridor, Cells);
				CorridorCellsAll.Append(Cells);
			}
			for (const FRoom& Room : Layout.Rooms)
			{
				for (const FGridRect& Door : Room.Doors)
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
			auto IsOpen = [&CorridorCellsAll, &DoorCells](const FIntPoint& Cell, const FIntPoint& Delta)
			{
				const FIntPoint Neighbor = Cell + Delta;
				return CorridorCellsAll.Contains(Neighbor) || DoorCells.Contains(Neighbor);
			};

			for (int32 CorridorIndex = 0; CorridorIndex < Layout.Corridors.Num(); ++CorridorIndex)
			{
				TArray<FIntPoint> Cells;
				CorridorCells(Layout.Corridors[CorridorIndex], Cells);
				for (const FIntPoint& Cell : Cells)
				{
					const bool bOpenX = IsOpen(Cell, FIntPoint(1, 0)) && IsOpen(Cell, FIntPoint(-1, 0));
					const bool bOpenY = IsOpen(Cell, FIntPoint(0, 1)) && IsOpen(Cell, FIntPoint(0, -1));
					const bool bSideX = IsOpen(Cell, FIntPoint(1, 0)) || IsOpen(Cell, FIntPoint(-1, 0));
					const bool bSideY = IsOpen(Cell, FIntPoint(0, 1)) || IsOpen(Cell, FIntPoint(0, -1));
					const bool bStraight = (bOpenX && !bSideY) || (bOpenY && !bSideX);
					if (!bStraight || Layout.Corridors[CorridorIndex].AirlockCells.Contains(Cell))
					{
						continue;
					}
					const FIntPoint ArmA = bOpenX ? Cell + FIntPoint(0, 1) : Cell + FIntPoint(1, 0);
					const FIntPoint ArmB = bOpenX ? Cell + FIntPoint(0, -1) : Cell + FIntPoint(-1, 0);
					if (!CellAvailable(ArmA, Cell) || !CellAvailable(ArmB, Cell))
					{
						continue;
					}
					FCorridor& Corridor = Layout.Corridors[CorridorIndex];
					if (Corridor.CellList.Num() == 0)
					{
						Corridor.CellList = Cells;
					}
					Corridor.CellList.Add(ArmA);
					Corridor.CellList.Add(ArmB);
					Corridor.Cells = CellsBounds(Corridor.CellList);
					return true;
				}
			}
			return false;
		}

		/**
		 * Put an airlock on the middle cell of a straight room-to-room corridor, so it
		 * sits on a live path the Marine can walk through. The Bridge-Medical corridor
		 * is preferred; other straight corridors are fallbacks.
		 */
		bool PlaceLiveAirlockCell(FLayout& Layout)
		{
			const int32 Bridge = Layout.FindRoom(ERoomRole::Bridge);
			const int32 Medical = Layout.FindRoom(ERoomRole::Medical);
			TArray<int32> Order;
			for (int32 Index = 0; Index < Layout.Corridors.Num(); ++Index)
			{
				const FCorridor& Corridor = Layout.Corridors[Index];
				const bool bBridgeMedical = (Corridor.RoomA == Bridge && Corridor.RoomB == Medical)
					|| (Corridor.RoomA == Medical && Corridor.RoomB == Bridge);
				if (bBridgeMedical)
				{
					Order.Insert(Index, 0);
				}
				else
				{
					Order.Add(Index);
				}
			}
			for (const int32 Index : Order)
			{
				FCorridor& Corridor = Layout.Corridors[Index];
				if (Corridor.CellList.Num() > 0)
				{
					continue;
				}
				const bool bAlongX = Corridor.Cells.Min.Y == Corridor.Cells.Max.Y;
				const bool bAlongY = Corridor.Cells.Min.X == Corridor.Cells.Max.X;
				if (!bAlongX && !bAlongY)
				{
					continue;
				}
				if (bAlongX)
				{
					if (Corridor.Cells.Max.X - Corridor.Cells.Min.X < 2)
					{
						continue;
					}
					Corridor.AirlockCells.Add(FIntPoint((Corridor.Cells.Min.X + Corridor.Cells.Max.X) / 2, Corridor.Cells.Min.Y));
				}
				else
				{
					if (Corridor.Cells.Max.Y - Corridor.Cells.Min.Y < 2)
					{
						continue;
					}
					Corridor.AirlockCells.Add(FIntPoint(Corridor.Cells.Min.X, (Corridor.Cells.Min.Y + Corridor.Cells.Max.Y) / 2));
				}
				return true;
			}
			return false;
		}

		/** Hang one random room off an existing room with a corridor. Returns false when no space is free. */
		bool TryPlaceExtra(FLayout& Layout, FRandomStream& Stream, ERoomRole Role)
		{
			const int32 Width = Stream.RandRange(4, 6);
			const int32 Height = Stream.RandRange(4, 6);

			for (int32 Attempt = 0; Attempt < 24; ++Attempt)
			{
				const int32 SourceIndex = Stream.RandRange(0, Layout.Rooms.Num() - 1);
				const FGridRect Source = Layout.Rooms[SourceIndex].Cells;
				const int32 Side = Stream.RandRange(0, 3);
				const int32 AlongY = Stream.RandRange(Source.Min.Y, Source.Max.Y);
				const int32 AlongX = Stream.RandRange(Source.Min.X, Source.Max.X);

				FGridRect Corridor;
				FGridRect Room;
				if (Side == 0)
				{
					Corridor = MakeRect(Source.Max.X + 1, AlongY, Source.Max.X + 3, AlongY);
					Room = MakeRect(Corridor.Max.X + 1, AlongY - Height / 2,
						Corridor.Max.X + Width, AlongY - Height / 2 + Height - 1);
				}
				else if (Side == 1)
				{
					Corridor = MakeRect(Source.Min.X - 3, AlongY, Source.Min.X - 1, AlongY);
					Room = MakeRect(Corridor.Min.X - Width, AlongY - Height / 2,
						Corridor.Min.X - 1, AlongY - Height / 2 + Height - 1);
				}
				else if (Side == 2)
				{
					Corridor = MakeRect(AlongX, Source.Max.Y + 1, AlongX, Source.Max.Y + 3);
					Room = MakeRect(AlongX - Width / 2, Corridor.Max.Y + 1,
						AlongX - Width / 2 + Width - 1, Corridor.Max.Y + Height);
				}
				else
				{
					Corridor = MakeRect(AlongX, Source.Min.Y - 3, AlongX, Source.Min.Y - 1);
					Room = MakeRect(AlongX - Width / 2, Corridor.Min.Y - Height,
						AlongX - Width / 2 + Width - 1, Corridor.Min.Y - 1);
				}

				if (!RoomFits(Layout, Room) || !CorridorFits(Layout, Corridor, SourceIndex))
				{
					continue;
				}

				const int32 NewIndex = AddRoom(Layout, Role, Room, false);
				AddCorridor(Layout, Corridor, SourceIndex, NewIndex);
				return true;
			}
			return false;
		}

		void PlaceCover(FLayout& Layout, FRandomStream& Stream)
		{
			struct FCandidate
			{
				FVector Center = FVector::ZeroVector;
				FVector Extent = FVector::ZeroVector;
			};

			for (int32 RoomIndex = 0; RoomIndex < Layout.Rooms.Num(); ++RoomIndex)
			{
				const FRoom& Room = Layout.Rooms[RoomIndex];
				const FVector Min = WorldMin(Room.Cells);
				const FVector Max = WorldMax(Room.Cells);
				const float HalfDepth = 40.0f;
				const float HalfWidth = 60.0f;
				const float HalfHeight = 55.0f;

				// One high-cover piece in every station: a 150 cm medium wall across the middle of
				// the Bridge, a short walk ahead of the PlayerStart. It is placed before the random
				// low pieces, which keep clear of it through their overlap check. It is a medium
				// wall, so the Marine stands in the raised hold with the weapon over the rim;
				// fire stays blocked without a lean.
				if (Room.Role == ERoomRole::Bridge)
				{
					const float HighHalfHeight = 75.0f;
					const FVector HighCentre((Min.X + Max.X) * 0.5f, (Min.Y + Max.Y) * 0.5f + HighCoverAheadOfStartCm, HighHalfHeight);
					const FVector HighExtent(HalfWidth * 2.0f, HalfDepth, HighHalfHeight);
					const FBox HighBox(HighCentre - HighExtent, HighCentre + HighExtent);
					bool bHighClear = HighBox.Min.X >= Min.X && HighBox.Max.X <= Max.X
						&& HighBox.Min.Y >= Min.Y && HighBox.Max.Y <= Max.Y;
					for (const FGridRect& Door : Room.Doors)
					{
						if (HighBox.Intersect(DoorBox(Door).ExpandBy(DoorClearanceCm + WallThicknessCm)))
						{
							bHighClear = false;
							break;
						}
					}
					for (const FCoverPiece& Other : Layout.Cover)
					{
						if (Other.Room == RoomIndex
							&& HighBox.ExpandBy(20.0f).Intersect(FBox(Other.Center - Other.Extent, Other.Center + Other.Extent)))
						{
							bHighClear = false;
							break;
						}
					}
					if (bHighClear)
					{
						FCoverPiece& High = Layout.Cover.AddDefaulted_GetRef();
						High.Room = RoomIndex;
						High.Center = HighCentre;
						High.Extent = HighExtent;
					}
				}

				TArray<FCandidate> Candidates;
				for (float X = Min.X + 350.0f; X <= Max.X - 350.0f; X += 250.0f)
				{
					Candidates.Add({ FVector(X, Min.Y + DoorClearanceCm + HalfDepth, HalfHeight),
						FVector(HalfWidth, HalfDepth, HalfHeight) });
					Candidates.Add({ FVector(X, Max.Y - DoorClearanceCm - HalfDepth, HalfHeight),
						FVector(HalfWidth, HalfDepth, HalfHeight) });
				}
				for (float Y = Min.Y + 350.0f; Y <= Max.Y - 350.0f; Y += 250.0f)
				{
					Candidates.Add({ FVector(Min.X + DoorClearanceCm + HalfDepth, Y, HalfHeight),
						FVector(HalfDepth, HalfWidth, HalfHeight) });
					Candidates.Add({ FVector(Max.X - DoorClearanceCm - HalfDepth, Y, HalfHeight),
						FVector(HalfDepth, HalfWidth, HalfHeight) });
				}
				if (Candidates.Num() == 0)
				{
					continue;
				}

				const int32 Area = (Room.Cells.Max.X - Room.Cells.Min.X + 1)
					* (Room.Cells.Max.Y - Room.Cells.Min.Y + 1) * 100;
				const int32 Desired = FMath::Clamp(Area / 600, 1, 6);

				TArray<int32> Used;
				for (int32 Placed = 0; Placed < Desired; ++Placed)
				{
					for (int32 Attempt = 0; Attempt < 40; ++Attempt)
					{
						const int32 Pick = Stream.RandRange(0, Candidates.Num() - 1);
						if (Used.Contains(Pick))
						{
							continue;
						}

						const FCandidate& Candidate = Candidates[Pick];
						const FBox Cover(Candidate.Center - Candidate.Extent, Candidate.Center + Candidate.Extent);

						bool bClear = true;
						for (const FGridRect& Door : Room.Doors)
						{
							if (Cover.Intersect(DoorBox(Door).ExpandBy(DoorClearanceCm + WallThicknessCm)))
							{
								bClear = false;
								break;
							}
						}
						for (const FCoverPiece& Other : Layout.Cover)
						{
							if (Other.Room != RoomIndex)
							{
								continue;
							}
							const FBox OtherBox(Other.Center - Other.Extent, Other.Center + Other.Extent);
							if (Cover.ExpandBy(20.0f).Intersect(OtherBox))
							{
								bClear = false;
								break;
							}
						}
						if (!bClear)
						{
							continue;
						}

						Used.Add(Pick);
						FCoverPiece& Piece = Layout.Cover.AddDefaulted_GetRef();
						Piece.Room = RoomIndex;
						Piece.Center = Candidate.Center;
						Piece.Extent = Candidate.Extent;
						break;
					}
				}
			}
		}
	}

	FLayout GenerateLayout(int32 Seed)
	{
		FLayout Layout;
		Layout.Seed = Seed;
		FRandomStream Stream(Seed);

		// Fixed skeleton, so no seed can lose a required room or move it into another one. The
		// bridge sits in the middle and the three other required rooms hang off it through
		// straight fixed corridors.
		const int32 Bridge = AddRoom(Layout, ERoomRole::Bridge, MakeRect(14, 14, 21, 21), true);
		const int32 Medical = AddRoom(Layout, ERoomRole::Medical, MakeRect(2, 15, 8, 18), true);
		const int32 Engineering = AddRoom(Layout, ERoomRole::Engineering, MakeRect(24, 15, 30, 18), true);
		const int32 Hangar = AddRoom(Layout, ERoomRole::Hangar, MakeRect(15, 24, 20, 32), true);
		AddCorridor(Layout, MakeRect(9, 16, 13, 16), Bridge, Medical);
		AddCorridor(Layout, MakeRect(22, 17, 23, 17), Bridge, Engineering);
		AddCorridor(Layout, MakeRect(17, 22, 17, 23), Bridge, Hangar);

		// Optional rooms, so two seeds differ. The first two share a bent T corridor, so
		// every seed still holds a corner and a T junction without changing the fixed rooms
		// or bending the fixed corridors. More optional rooms use straight corridors.
		TArray<ERoomRole> Extras = { ERoomRole::Barracks, ERoomRole::Cargo, ERoomRole::Armory,
			ERoomRole::Galley, ERoomRole::Reactor };
		for (int32 Index = Extras.Num() - 1; Index > 0; --Index)
		{
			Extras.Swap(Index, Stream.RandRange(0, Index));
		}
		const int32 Wanted = Stream.RandRange(2, 4);
		int32 Placed = 0;
		if (Extras.Num() >= 2)
		{
			PlaceTExtraPair(Layout, Stream, Extras[0], Extras[1]);
			Placed = 2;
		}
		for (int32 Index = 2; Index < Extras.Num(); ++Index)
		{
			if (Placed >= Wanted)
			{
				break;
			}
			if (TryPlaceExtra(Layout, Stream, Extras[Index]))
			{
				++Placed;
			}
		}

		// Every seed needs a live cargo bay. If the optional rooms did not pick Cargo,
		// turn the last optional room into Cargo; its cells, doors and cover stay the same.
		if (Layout.FindRoom(ERoomRole::Cargo) == INDEX_NONE)
		{
			for (int32 Index = Layout.Rooms.Num() - 1; Index >= 0; --Index)
			{
				if (!Layout.Rooms[Index].bGuaranteed)
				{
					Layout.Rooms[Index].Role = ERoomRole::Cargo;
					break;
				}
			}
		}

		PlaceLiveAirlockCell(Layout);
		TryAddCrossSpur(Layout);
		PlaceCover(Layout, Stream);
		return Layout;
	}

	void CheckLayout(const FLayout& Layout, TArray<FViolation>& OutViolations)
	{
		auto Add = [&OutViolations, &Layout](const TCHAR* Kind, const FString& Text)
		{
			FViolation& Violation = OutViolations.AddDefaulted_GetRef();
			Violation.Kind = Kind;
			Violation.Text = FString::Printf(TEXT("seed %d: %s"), Layout.Seed, *Text);
		};

		// Nav: the four required rooms must be there, once each.
		for (ERoomRole Role : { ERoomRole::Bridge, ERoomRole::Engineering, ERoomRole::Medical, ERoomRole::Hangar })
		{
			if (Layout.FindRoom(Role) == INDEX_NONE)
			{
				Add(TEXT("nav"), FString::Printf(TEXT("%s is missing"), RoleName(Role)));
			}
		}

		// Nav: rooms must not overlap, and two rooms must not share a wall without a door.
		for (int32 A = 0; A < Layout.Rooms.Num(); ++A)
		{
			for (int32 B = A + 1; B < Layout.Rooms.Num(); ++B)
			{
				if (Layout.Rooms[A].Cells.Overlaps(Layout.Rooms[B].Cells))
				{
					Add(TEXT("nav"), FString::Printf(TEXT("%s and %s overlap"),
						RoleName(Layout.Rooms[A].Role), RoleName(Layout.Rooms[B].Role)));
				}
				else if (Layout.Rooms[A].Cells.Touches(Layout.Rooms[B].Cells))
				{
					bool bJoined = false;
					for (const FCorridor& Corridor : Layout.Corridors)
					{
						if ((Corridor.RoomA == A && Corridor.RoomB == B)
							|| (Corridor.RoomA == B && Corridor.RoomB == A))
						{
							bJoined = true;
							break;
						}
					}
					if (!bJoined)
					{
						Add(TEXT("nav"), FString::Printf(TEXT("%s and %s share a sealed wall"),
							RoleName(Layout.Rooms[A].Role), RoleName(Layout.Rooms[B].Role)));
					}
				}
			}
		}

		// Nav: a corridor must join two rooms (and an optional third for a T) and must
		// not run through a room it does not join.
		for (const FCorridor& Corridor : Layout.Corridors)
		{
			const bool bBadRoomC = Corridor.RoomC != INDEX_NONE
				&& (!Layout.Rooms.IsValidIndex(Corridor.RoomC) || Corridor.RoomC == Corridor.RoomA || Corridor.RoomC == Corridor.RoomB);
			if (Corridor.RoomA == INDEX_NONE || Corridor.RoomB == INDEX_NONE || Corridor.RoomA == Corridor.RoomB
				|| !Layout.Rooms.IsValidIndex(Corridor.RoomA) || !Layout.Rooms.IsValidIndex(Corridor.RoomB) || bBadRoomC)
			{
				Add(TEXT("nav"), TEXT("a corridor does not join two rooms"));
				continue;
			}
			TArray<FIntPoint> Cells;
			CorridorCells(Corridor, Cells);
			for (int32 Index = 0; Index < Layout.Rooms.Num(); ++Index)
			{
				if (CorridorJoinsRoom(Corridor, Index))
				{
					continue;
				}
				for (const FIntPoint& Cell : Cells)
				{
					if (CellRect(Cell).Overlaps(Layout.Rooms[Index].Cells))
					{
						Add(TEXT("nav"), FString::Printf(TEXT("a corridor runs through %s"),
							RoleName(Layout.Rooms[Index].Role)));
						break;
					}
				}
			}
		}

		// Nav: every door must be at least half a cell wide, so a Marine can pass.
		for (const FRoom& Room : Layout.Rooms)
		{
			for (const FGridRect& Door : Room.Doors)
			{
				const int32 Width = Door.Max.X - Door.Min.X + 1;
				const int32 Depth = Door.Max.Y - Door.Min.Y + 1;
				// The opening must be at least 200 cm across, so a Marine fits through it.
				if (static_cast<float>(FMath::Max(Width, Depth)) * CellCm < 200.0f)
				{
					Add(TEXT("nav"), FString::Printf(TEXT("%s holds a door narrower than 200 cm"), RoleName(Room.Role)));
				}
			}
			if (Room.Doors.Num() == 0 && Layout.Rooms.Num() > 1)
			{
				Add(TEXT("nav"), FString::Printf(TEXT("%s has no door"), RoleName(Room.Role)));
			}
		}

		// Nav: from the bridge, every room must be reachable through corridors.
		const int32 Start = Layout.FindRoom(ERoomRole::Bridge);
		if (Start != INDEX_NONE)
		{
			TArray<bool> Reached;
			Reached.Init(false, Layout.Rooms.Num());
			Reached[Start] = true;
			bool bGrew = true;
			while (bGrew)
			{
				bGrew = false;
				for (const FCorridor& Corridor : Layout.Corridors)
				{
					if (!Layout.Rooms.IsValidIndex(Corridor.RoomA) || !Layout.Rooms.IsValidIndex(Corridor.RoomB))
					{
						continue;
					}
					int32 Members[3] = { Corridor.RoomA, Corridor.RoomB, Corridor.RoomC };
					for (int32 MemberIndex = 0; MemberIndex < 3; ++MemberIndex)
					{
						const int32 Member = Members[MemberIndex];
						if (!Layout.Rooms.IsValidIndex(Member))
						{
							continue;
						}
						for (int32 OtherIndex = MemberIndex + 1; OtherIndex < 3; ++OtherIndex)
						{
							const int32 Other = Members[OtherIndex];
							if (Layout.Rooms.IsValidIndex(Other) && Reached[Member] != Reached[Other])
							{
								Reached[Member] = true;
								Reached[Other] = true;
								bGrew = true;
							}
						}
					}
				}
			}
			for (int32 Index = 0; Index < Layout.Rooms.Num(); ++Index)
			{
				if (!Reached[Index])
				{
					Add(TEXT("nav"), FString::Printf(TEXT("%s is not reachable from the bridge"),
						RoleName(Layout.Rooms[Index].Role)));
				}
			}
		}

		// Cover: each piece must sit inside its room, keep clear of doors, and not overlap another
		// piece. Every room needs at least one piece.
		TArray<int32> CoverPerRoom;
		CoverPerRoom.Init(0, Layout.Rooms.Num());
		for (int32 Index = 0; Index < Layout.Cover.Num(); ++Index)
		{
			const FCoverPiece& Piece = Layout.Cover[Index];
			if (!Layout.Rooms.IsValidIndex(Piece.Room))
			{
				Add(TEXT("cover"), TEXT("a cover piece belongs to no room"));
				continue;
			}
			++CoverPerRoom[Piece.Room];
			const FRoom& Room = Layout.Rooms[Piece.Room];
			const FVector RoomMin = WorldMin(Room.Cells);
			const FVector RoomMax = WorldMax(Room.Cells);
			const FBox Box(Piece.Center - Piece.Extent, Piece.Center + Piece.Extent);
			if (Box.Min.X < RoomMin.X || Box.Min.Y < RoomMin.Y || Box.Min.Z < 0.0f
				|| Box.Max.X > RoomMax.X || Box.Max.Y > RoomMax.Y)
			{
				Add(TEXT("cover"), FString::Printf(TEXT("a cover piece in %s leaves the room"),
					RoleName(Room.Role)));
			}
			for (const FGridRect& Door : Room.Doors)
			{
				if (Box.Intersect(DoorBox(Door).ExpandBy(DoorClearanceCm + WallThicknessCm)))
				{
					Add(TEXT("cover"), FString::Printf(TEXT("a cover piece in %s blocks a door"),
						RoleName(Room.Role)));
				}
			}
			for (int32 Other = Index + 1; Other < Layout.Cover.Num(); ++Other)
			{
				const FCoverPiece& PieceB = Layout.Cover[Other];
				const FBox BoxB(PieceB.Center - PieceB.Extent, PieceB.Center + PieceB.Extent);
				if (Box.ExpandBy(20.0f).Intersect(BoxB))
				{
					Add(TEXT("cover"), TEXT("two cover pieces overlap"));
				}
			}
		}
		for (int32 RoomIndex = 0; RoomIndex < Layout.Rooms.Num(); ++RoomIndex)
		{
			if (CoverPerRoom[RoomIndex] == 0)
			{
				Add(TEXT("cover"), FString::Printf(TEXT("%s holds no cover"),
					RoleName(Layout.Rooms[RoomIndex].Role)));
			}
		}
	}

	void DescribeLayout(const FLayout& Layout, TArray<FString>& OutLines)
	{
		OutLines.Add(FString::Printf(TEXT("seed %d: %d rooms, %d corridors, %d cover pieces"),
			Layout.Seed, Layout.Rooms.Num(), Layout.Corridors.Num(), Layout.Cover.Num()));
		for (const FRoom& Room : Layout.Rooms)
		{
			OutLines.Add(FString::Printf(TEXT("  %-11s grid (%d,%d)-(%d,%d), doors %d"),
				RoleName(Room.Role), Room.Cells.Min.X, Room.Cells.Min.Y,
				Room.Cells.Max.X, Room.Cells.Max.Y, Room.Doors.Num()));
		}
		OutLines.Add(FString::Printf(TEXT("  cover pieces: %d"), Layout.Cover.Num()));
	}

	void CheckCorridorParts(const FLayout& Layout, const TArray<FPart>& Parts, TArray<FViolation>& OutViolations,
		int32* OutPartsChecked)
	{
		auto Add = [&OutViolations, &Layout](const TCHAR* Kind, const FString& Text)
		{
			FViolation& Violation = OutViolations.AddDefaulted_GetRef();
			Violation.Kind = Kind;
			Violation.Text = FString::Printf(TEXT("seed %d: %s"), Layout.Seed, *Text);
		};

		auto HasPart = [&Parts](const FBox& Expected, bool bWall)
		{
			for (const FPart& Part : Parts)
			{
				if (Part.bWall == bWall && Part.Box.Equals(Expected, 1.0f))
				{
					return true;
				}
			}
			return false;
		};

		const float HalfThickness = WallThicknessCm * 0.5f;
		int32 ShellPartsChecked = 0;
		for (int32 CorridorIndex = 0; CorridorIndex < Layout.Corridors.Num(); ++CorridorIndex)
		{
			const FCorridor& Corridor = Layout.Corridors[CorridorIndex];
			const FVector Min = WorldMin(Corridor.Cells);
			const FVector Max = WorldMax(Corridor.Cells);
			const FString Where = FString::Printf(TEXT("corridor %d from cell (%d,%d) to (%d,%d)"),
				CorridorIndex, Corridor.Cells.Min.X, Corridor.Cells.Min.Y,
				Corridor.Cells.Max.X, Corridor.Cells.Max.Y);

			if (Corridor.CellList.Num() > 0)
			{
				const float CellHalf = CellCm * 0.5f;
				auto CellHas = [&Corridor](const FIntPoint& Cell)
				{
					return Corridor.CellList.Contains(Cell);
				};
				for (const FIntPoint& Cell : Corridor.CellList)
				{
					const FGridRect CellBox = CellRect(Cell);
					const FVector CellMin = WorldMin(CellBox);
					const FVector CellMax = WorldMax(CellBox);
					const FVector CellCenter = (CellMin + CellMax) * 0.5f;
					const FBox Floor(CellMin - FVector(0.0f, 0.0f, WallThicknessCm), CellMax);
					++ShellPartsChecked;
					if (!HasPart(Floor, false))
					{
						Add(TEXT("corridor"), FString::Printf(TEXT("%s has no floor"), *Where));
					}
					const FBox Ceiling(CellMin + FVector(0.0f, 0.0f, RoomHeightCm), CellMax + FVector(0.0f, 0.0f, RoomHeightCm + WallThicknessCm));
					++ShellPartsChecked;
					if (!HasPart(Ceiling, false))
					{
						Add(TEXT("corridor"), FString::Printf(TEXT("%s has no ceiling"), *Where));
					}
					struct FEdge { FIntPoint Delta; FVector Center; FVector Extent; };
					const FEdge Edges[4] = {
						{ FIntPoint(0, 1), FVector(CellCenter.X, CellMax.Y, CellHalf), FVector(CellHalf, HalfThickness, CellHalf) },
						{ FIntPoint(1, 0), FVector(CellMax.X, CellCenter.Y, CellHalf), FVector(HalfThickness, CellHalf, CellHalf) },
						{ FIntPoint(0, -1), FVector(CellCenter.X, CellMin.Y, CellHalf), FVector(CellHalf, HalfThickness, CellHalf) },
						{ FIntPoint(-1, 0), FVector(CellMin.X, CellCenter.Y, CellHalf), FVector(HalfThickness, CellHalf, CellHalf) }
					};
					for (const FEdge& Edge : Edges)
					{
						const FIntPoint Neighbor = Cell + Edge.Delta;
						if (CellHas(Neighbor) || IsLayoutDoorCell(Layout.Rooms, Neighbor)
							|| IsLayoutRoomCell(Layout.Rooms, Neighbor))
						{
							// An open corridor edge has no wall. A closed edge against a room
							// uses the room wall cube, so no duplicate slab is needed.
							continue;
						}
						++ShellPartsChecked;
						if (!HasPart(FBox(Edge.Center - Edge.Extent, Edge.Center + Edge.Extent), true))
						{
							Add(TEXT("corridor"), FString::Printf(TEXT("%s has no side wall at a closed cell edge"), *Where));
						}
					}
				}
				continue;
			}

			const FBox FloorBox(FVector(Min.X, Min.Y, -WallThicknessCm), FVector(Max.X, Max.Y, 0.0f));
			++ShellPartsChecked;
			if (!HasPart(FloorBox, false))
			{
				Add(TEXT("corridor"), FString::Printf(TEXT("%s has no floor"), *Where));
			}

			const FBox CeilingBox(FVector(Min.X, Min.Y, RoomHeightCm), FVector(Max.X, Max.Y, RoomHeightCm + WallThicknessCm));
			++ShellPartsChecked;
			if (!HasPart(CeilingBox, false))
			{
				Add(TEXT("corridor"), FString::Printf(TEXT("%s has no ceiling"), *Where));
			}

			const bool bAlongX = (Max.X - Min.X) >= (Max.Y - Min.Y);
			if (bAlongX)
			{
				const FBox SideA(FVector(Min.X, Min.Y - HalfThickness, 0.0f),
					FVector(Max.X, Min.Y + HalfThickness, RoomHeightCm));
				const FBox SideB(FVector(Min.X, Max.Y - HalfThickness, 0.0f),
					FVector(Max.X, Max.Y + HalfThickness, RoomHeightCm));
				++ShellPartsChecked;
				if (!HasPart(SideA, true))
				{
					Add(TEXT("corridor"), FString::Printf(TEXT("%s has no side wall at Min Y"), *Where));
				}
				++ShellPartsChecked;
				if (!HasPart(SideB, true))
				{
					Add(TEXT("corridor"), FString::Printf(TEXT("%s has no side wall at Max Y"), *Where));
				}
			}
			else
			{
				const FBox SideA(FVector(Min.X - HalfThickness, Min.Y, 0.0f),
					FVector(Min.X + HalfThickness, Max.Y, RoomHeightCm));
				const FBox SideB(FVector(Max.X - HalfThickness, Min.Y, 0.0f),
					FVector(Max.X + HalfThickness, Max.Y, RoomHeightCm));
				++ShellPartsChecked;
				if (!HasPart(SideA, true))
				{
					Add(TEXT("corridor"), FString::Printf(TEXT("%s has no side wall at Min X"), *Where));
				}
				++ShellPartsChecked;
				if (!HasPart(SideB, true))
				{
					Add(TEXT("corridor"), FString::Printf(TEXT("%s has no side wall at Max X"), *Where));
				}
			}
		}
		if (OutPartsChecked)
		{
			*OutPartsChecked = ShellPartsChecked;
		}
	}

	void CheckRoomWalls(const FLayout& Layout, const TArray<FPart>& Parts, TArray<FViolation>& OutViolations,
		FRoomWallAudit* OutAudit)
	{
		auto Add = [&OutViolations, &Layout](const TCHAR* Kind, const FString& Text)
		{
			FViolation& Violation = OutViolations.AddDefaulted_GetRef();
			Violation.Kind = Kind;
			Violation.Text = FString::Printf(TEXT("seed %d: %s"), Layout.Seed, *Text);
		};
		auto Merge = [](TArray<FVector2D> Intervals)
		{
			Intervals.Sort([](const FVector2D& A, const FVector2D& B) { return A.X < B.X; });
			TArray<FVector2D> Out;
			for (const FVector2D& Interval : Intervals)
			{
				if (Out.Num() > 0 && Interval.X <= Out.Last().Y + 1.0f)
				{
					Out.Last().Y = FMath::Max(Out.Last().Y, Interval.Y);
				}
				else
				{
					Out.Add(Interval);
				}
			}
			return Out;
		};

		const float HalfOpening = DoorOpeningWidthCm * 0.5f;
		FRoomWallAudit Audit;
		for (const FRoom& Room : Layout.Rooms)
		{
			const FVector Min = WorldMin(Room.Cells);
			const FVector Max = WorldMax(Room.Cells);
			const TCHAR* Role = RoleName(Room.Role);
			// Walls 0 and 1 run along Y at the Min X and Max X planes; walls 2 and 3 run
			// along X at the Min Y and Max Y planes.
			struct FWallSide
			{
				const TCHAR* Name;
				bool bVertical;
				float Plane;
				float AlongStart;
				float AlongEnd;
			};
			const FWallSide Sides[4] = {
				{ TEXT("Min X"), true, static_cast<float>(Min.X), static_cast<float>(Min.Y), static_cast<float>(Max.Y) },
				{ TEXT("Max X"), true, static_cast<float>(Max.X), static_cast<float>(Min.Y), static_cast<float>(Max.Y) },
				{ TEXT("Min Y"), false, static_cast<float>(Min.Y), static_cast<float>(Min.X), static_cast<float>(Max.X) },
				{ TEXT("Max Y"), false, static_cast<float>(Max.Y), static_cast<float>(Min.X), static_cast<float>(Max.X) }
			};
			for (int32 SideIndex = 0; SideIndex < 4; ++SideIndex)
			{
				const FWallSide& Side = Sides[SideIndex];
				++Audit.Walls;

				// Door gaps on this wall: the centred opening of each door that sits on it.
				TArray<FVector2D> Gaps;
				for (const FGridRect& Door : Room.Doors)
				{
					const bool bVerticalDoor = DoorIsOnVerticalWall(Door, Room.Cells);
					const int32 DoorSide = bVerticalDoor
						? (Door.Min.X == Room.Cells.Min.X ? 0 : 1)
						: (Door.Min.Y == Room.Cells.Min.Y ? 2 : 3);
					if (DoorSide != SideIndex)
					{
						continue;
					}
					const float DoorCenter = bVerticalDoor
						? (CellToWorld(Door.Min.Y) + CellToWorld(Door.Max.Y + 1)) * 0.5f
						: (CellToWorld(Door.Min.X) + CellToWorld(Door.Max.X + 1)) * 0.5f;
					Gaps.Add(FVector2D(FMath::Max(Side.AlongStart, DoorCenter - HalfOpening),
						FMath::Min(Side.AlongEnd, DoorCenter + HalfOpening)));
				}
				Gaps = Merge(Gaps);
				// A wall side with no door on it must be closed along its whole length.
				const bool bDoorless = Gaps.Num() == 0;
				bool bSideHasGap = false;

				// Full-height wall parts on this wall line. Door headers start at the 450 cm
				// clear height, so they do not count as wall and do not close a door.
				TArray<FVector2D> Spans;
				for (const FPart& Part : Parts)
				{
					if (!Part.bWall || Part.Box.Min.Z > 1.0f || Part.Box.Max.Z < RoomHeightCm - 1.0f)
					{
						continue;
					}
					const float PartPlane = Side.bVertical
						? static_cast<float>((Part.Box.Min.X + Part.Box.Max.X) * 0.5)
						: static_cast<float>((Part.Box.Min.Y + Part.Box.Max.Y) * 0.5);
					const float Thickness = Side.bVertical
						? static_cast<float>(Part.Box.Max.X - Part.Box.Min.X)
						: static_cast<float>(Part.Box.Max.Y - Part.Box.Min.Y);
					if (FMath::Abs(PartPlane - Side.Plane) > 1.0f || FMath::Abs(Thickness - WallThicknessCm) > 2.0f)
					{
						continue;
					}
					const float From = FMath::Max(Side.AlongStart,
						static_cast<float>(Side.bVertical ? Part.Box.Min.Y : Part.Box.Min.X));
					const float To = FMath::Min(Side.AlongEnd,
						static_cast<float>(Side.bVertical ? Part.Box.Max.Y : Part.Box.Max.X));
					if (To > From + 1.0f)
					{
						Spans.Add(FVector2D(From, To));
					}
				}
				Spans = Merge(Spans);

				// A door opening must stay open: no full-height wall inside it.
				for (const FVector2D& Gap : Gaps)
				{
					for (const FVector2D& Span : Spans)
					{
						if (FMath::Min(Span.Y, Gap.Y) - FMath::Max(Span.X, Gap.X) > 1.0f)
						{
							Add(TEXT("wall"), FString::Printf(TEXT("%s %s wall is closed over a door opening at %.0f..%.0f"),
								Role, Side.Name, Gap.X, Gap.Y));
							break;
						}
					}
				}

				// Every stretch of wall that holds no door must be covered by wall parts.
				TArray<FVector2D> ClosedStretches;
				float GapCursor = Side.AlongStart;
				for (const FVector2D& Gap : Gaps)
				{
					if (Gap.X > GapCursor + 1.0f)
					{
						ClosedStretches.Add(FVector2D(GapCursor, Gap.X));
					}
					GapCursor = FMath::Max(GapCursor, Gap.Y);
				}
				if (Side.AlongEnd > GapCursor + 1.0f)
				{
					ClosedStretches.Add(FVector2D(GapCursor, Side.AlongEnd));
				}
				for (const FVector2D& Stretch : ClosedStretches)
				{
					float Cursor = Stretch.X;
					for (const FVector2D& Span : Spans)
					{
						if (Span.Y <= Cursor + 1.0f)
						{
							continue;
						}
						if (Span.X >= Stretch.Y - 1.0f)
						{
							break;
						}
						if (Span.X > Cursor + 1.0f)
						{
							bSideHasGap = true;
							Add(TEXT("wall"), FString::Printf(TEXT("%s %s wall has a gap from %.0f to %.0f"),
								Role, Side.Name, Cursor, FMath::Min(Span.X, Stretch.Y)));
						}
						Cursor = FMath::Max(Cursor, Span.Y);
						if (Cursor >= Stretch.Y - 1.0f)
						{
							break;
						}
					}
					if (Stretch.Y > Cursor + 1.0f)
					{
						bSideHasGap = true;
						Add(TEXT("wall"), FString::Printf(TEXT("%s %s wall has a gap from %.0f to %.0f"),
							Role, Side.Name, Cursor, Stretch.Y));
					}
				}
				if (bDoorless)
				{
					++Audit.DoorlessWalls;
					if (bSideHasGap)
					{
						++Audit.DoorlessGaps;
						if (Audit.FirstDoorlessGap.IsEmpty())
						{
							Audit.FirstDoorlessGap = FString::Printf(TEXT("%s %s wall"), Role, Side.Name);
						}
					}
				}
			}
		}
		if (OutAudit)
		{
			*OutAudit = Audit;
		}
	}

	void CheckParts(const FLayout& Layout, const TArray<FPart>& Parts, TArray<FViolation>& OutViolations)
	{
		auto Add = [&OutViolations, &Layout](const TCHAR* Kind, const FString& Text)
		{
			FViolation& Violation = OutViolations.AddDefaulted_GetRef();
			Violation.Kind = Kind;
			Violation.Text = FString::Printf(TEXT("seed %d: %s"), Layout.Seed, *Text);
		};

		if (Parts.Num() == 0)
		{
			Add(TEXT("nav"), TEXT("the kit built no parts"));
			return;
		}

		for (const FRoom& Room : Layout.Rooms)
		{
			for (const FGridRect& Door : Room.Doors)
			{
				// Shrink by 1 cm, so a wall that ends exactly at the opening edge is not a block.
				const FBox Opening = DoorClearBox(Door, Room.Cells).ExpandBy(-1.0f);
				for (const FPart& Part : Parts)
				{
					if (Part.bWall && Part.Box.Intersect(Opening))
					{
						Add(TEXT("nav"), FString::Printf(TEXT("a wall blocks the door of %s"),
							RoleName(Room.Role)));
					}
				}
			}
		}

		int32 CoverParts = 0;
		for (const FPart& Part : Parts)
		{
			if (Part.bCover)
			{
				++CoverParts;
			}
		}
		if (CoverParts != Layout.Cover.Num())
		{
			Add(TEXT("cover"), FString::Printf(TEXT("the kit built %d cover parts for %d pieces"),
				CoverParts, Layout.Cover.Num()));
		}

		CheckCorridorParts(Layout, Parts, OutViolations);
		CheckRoomWalls(Layout, Parts, OutViolations);
	}
}
