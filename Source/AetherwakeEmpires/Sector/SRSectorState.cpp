#include "Sector/SRSectorState.h"

#include "Engine/World.h"

FSRSectorRuntimeState& FSRSectorRuntimeState::Get()
{
	static FSRSectorRuntimeState State;
	return State;
}

void FSRSectorRuntimeState::ResetForTest()
{
	SelectedStationIndex = 0;
	QuestStatus = ESRSectorQuestStatus::NotStarted;
	ActiveStationId = NAME_None;
	LastMissionSummary.Reset();
	ObjectivesTotal = 0;
	ObjectivesCompleted = 0;
}

namespace
{
	const TCHAR* const SectorMapShortName = TEXT("L_Sector");
	const TCHAR* const MissionMapShortName = TEXT("L_Station");

	bool MapNameMatches(const UWorld* World, const TCHAR* ShortName)
	{
		if (!World)
		{
			return false;
		}
		const FString MapName = UWorld::RemovePIEPrefix(World->GetMapName());
		return MapName.Equals(ShortName, ESearchCase::IgnoreCase);
	}
}

namespace SRSector
{
	const TArray<FSRSectorStationDefinition>& GetStations()
	{
		static const TArray<FSRSectorStationDefinition> Stations = {
			{
				TEXT("relay_derelict"),
				TEXT("Relay Station K-7"),
				TEXT("Derelict relay with a Robot Alien signal."),
				TEXT("/Game/Maps/L_Station"),
				100,
				false
			},
			{
				TEXT("relay_corporate"),
				TEXT("Relay Station K-9"),
				TEXT("Corporate relay with high-value salvage."),
				TEXT("/Game/Maps/L_Station"),
				100,
				true
			}
		};
		return Stations;
	}

	const FSRSectorStationDefinition* GetStation(int32 Index)
	{
		const TArray<FSRSectorStationDefinition>& Stations = GetStations();
		return Stations.IsValidIndex(Index) ? &Stations[Index] : nullptr;
	}

	const FSRSectorStationDefinition* FindStation(FName Id)
	{
		for (const FSRSectorStationDefinition& Station : GetStations())
		{
			if (Station.Id == Id)
			{
				return &Station;
			}
		}
		return nullptr;
	}

	const FString& GetQuestTitle()
	{
		static const FString Title = TEXT("Clear the Relay Station");
		return Title;
	}

	const FString& GetQuestDescription()
	{
		static const FString Description = TEXT("Complete each station room objective, then clear the Robot Alien encounter.");
		return Description;
	}

	const TCHAR* GetQuestStatusLabel(ESRSectorQuestStatus Status)
	{
		switch (Status)
		{
		case ESRSectorQuestStatus::Active:
			return TEXT("ACTIVE");
		case ESRSectorQuestStatus::Completed:
			return TEXT("COMPLETE");
		default:
			return TEXT("NOT STARTED");
		}
	}

	bool IsSectorMap(const UWorld* World)
	{
		return MapNameMatches(World, SectorMapShortName);
	}

	bool IsMissionMap(const UWorld* World)
	{
		return MapNameMatches(World, MissionMapShortName);
	}

	FName GetSectorMapName()
	{
		return FName(TEXT("/Game/Maps/L_Sector"));
	}
}
