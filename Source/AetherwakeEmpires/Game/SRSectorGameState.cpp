#include "Game/SRSectorGameState.h"

#include "Net/UnrealNetwork.h"

ASRSectorGameState::ASRSectorGameState()
{
	bReplicates = true;
}

void ASRSectorGameState::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);

	DOREPLIFETIME(ASRSectorGameState, SelectedStationIndex);
	DOREPLIFETIME(ASRSectorGameState, QuestStatus);
	DOREPLIFETIME(ASRSectorGameState, LastMissionSummary);
	DOREPLIFETIME(ASRSectorGameState, ObjectivesTotal);
	DOREPLIFETIME(ASRSectorGameState, ObjectivesCompleted);
}

void ASRSectorGameState::ApplySectorState(int32 InSelectedStationIndex, ESRSectorQuestStatus InQuestStatus,
	const FString& InLastMissionSummary, int32 InObjectivesTotal, int32 InObjectivesCompleted)
{
	if (!HasAuthority())
	{
		return;
	}
	SelectedStationIndex = FMath::Max(0, InSelectedStationIndex);
	QuestStatus = InQuestStatus;
	LastMissionSummary = InLastMissionSummary;
	ObjectivesTotal = FMath::Max(0, InObjectivesTotal);
	ObjectivesCompleted = FMath::Clamp(InObjectivesCompleted, 0, FMath::Max(0, InObjectivesTotal));
	ForceNetUpdate();
}
