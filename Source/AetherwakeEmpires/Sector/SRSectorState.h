#pragma once

#include "CoreMinimal.h"
#include "SRSectorState.generated.h"

class UWorld;

/** Quest state shown on the sector map and carried across map travel. */
UENUM(BlueprintType)
enum class ESRSectorQuestStatus : uint8
{
	NotStarted,
	Active,
	Completed
};

/** One selectable station destination on the sector map. */
struct FSRSectorStationDefinition
{
	FName Id;
	FString DisplayName;
	FString Summary;
	FName MapName;
	int32 Seed = 100;
	bool bCorporate = false;
};

/**
 * Server-owned sector state for the current process. It survives map travel from the sector
 * map to a station mission and back. Clients read the replicated ASRSectorGameState copy.
 */
struct FSRSectorRuntimeState
{
	static FSRSectorRuntimeState& Get();

	int32 SelectedStationIndex = 0;
	ESRSectorQuestStatus QuestStatus = ESRSectorQuestStatus::NotStarted;
	FName ActiveStationId;
	FString LastMissionSummary;
	int32 ObjectivesTotal = 0;
	int32 ObjectivesCompleted = 0;

	void ResetForTest();
};

namespace SRSector
{
	const TArray<FSRSectorStationDefinition>& GetStations();
	const FSRSectorStationDefinition* GetStation(int32 Index);
	const FSRSectorStationDefinition* FindStation(FName Id);

	const FString& GetQuestTitle();
	const FString& GetQuestDescription();
	const TCHAR* GetQuestStatusLabel(ESRSectorQuestStatus Status);

	bool IsSectorMap(const UWorld* World);
	bool IsMissionMap(const UWorld* World);
	FName GetSectorMapName();
}
