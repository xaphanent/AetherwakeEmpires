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

	/** Small readable dump of one seed: room role, grid rectangle and door count, plus cover count. */
	void DescribeLayout(const FLayout& Layout, TArray<FString>& OutLines);
}
