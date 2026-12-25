#pragma once

#include "CoreMinimal.h"
#include "Station/SRStationTypes.h"

/**
 * Station graph layout. One seed gives one station: four guaranteed rooms in a fixed skeleton,
 * a few random rooms hung off them, corridors with door openings, and cover placed against the
 * room walls.
 */
namespace SRStation
{
	/** Build the layout for a seed. The same seed always gives the same station. */
	FLayout GenerateLayout(int32 Seed);

	/** Check one layout. Found problems go into OutViolations; an empty array means a clean seed. */
	void CheckLayout(const FLayout& Layout, TArray<FViolation>& OutViolations);

	/** Check the parts a kit built from a layout. Same rule: an empty array means clean. */
	void CheckParts(const FLayout& Layout, const TArray<FPart>& Parts, TArray<FViolation>& OutViolations);

	/** Check that every corridor has its floor, ceiling and side walls. */
	void CheckCorridorParts(const FLayout& Layout, const TArray<FPart>& Parts, TArray<FViolation>& OutViolations,
		int32* OutPartsChecked = nullptr);

	/** Counts from CheckRoomWalls. DoorlessWalls counts room wall sides that hold no door. */
	struct FRoomWallAudit
	{
		int32 Walls = 0;
		int32 DoorlessWalls = 0;
		int32 DoorlessGaps = 0;
		FString FirstDoorlessGap;
	};

	/**
	 * Check that every room wall is closed except at its doors: each wall side is covered
	 * by full-height wall parts between door openings, a wall side without a door is closed
	 * from end to end, and every door opening stays open.
	 */
	void CheckRoomWalls(const FLayout& Layout, const TArray<FPart>& Parts, TArray<FViolation>& OutViolations,
		FRoomWallAudit* OutAudit = nullptr);

	/** Small readable dump of one seed: room role, grid rectangle and door count, plus cover count. */
	void DescribeLayout(const FLayout& Layout, TArray<FString>& OutLines);
}
