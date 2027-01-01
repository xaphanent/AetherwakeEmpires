#pragma once

#include "CoreMinimal.h"
#include "GameFramework/GameStateBase.h"
#include "Sector/SRSectorState.h"
#include "SRSectorGameState.generated.h"

/** Replicated sector selection and quest state for the HUD on every client. */
UCLASS()
class AETHERWAKEEMPIRES_API ASRSectorGameState : public AGameStateBase
{
	GENERATED_BODY()

public:
	ASRSectorGameState();

	virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;

	UFUNCTION(BlueprintPure, Category = "Sector")
	int32 GetSelectedStationIndex() const { return SelectedStationIndex; }

	UFUNCTION(BlueprintPure, Category = "Sector")
	ESRSectorQuestStatus GetQuestStatus() const { return QuestStatus; }

	UFUNCTION(BlueprintPure, Category = "Sector")
	FName GetActiveStationId() const { return ActiveStationId; }

	UFUNCTION(BlueprintPure, Category = "Sector")
	const FString& GetLastMissionSummary() const { return LastMissionSummary; }

	UFUNCTION(BlueprintPure, Category = "Objective")
	int32 GetObjectivesTotal() const { return ObjectivesTotal; }

	UFUNCTION(BlueprintPure, Category = "Objective")
	int32 GetObjectivesCompleted() const { return ObjectivesCompleted; }

	/** Server only: copies the authoritative sector state to this replicated actor. */
	void ApplySectorState(int32 InSelectedStationIndex, ESRSectorQuestStatus InQuestStatus,
		FName InActiveStationId, const FString& InLastMissionSummary, int32 InObjectivesTotal,
		int32 InObjectivesCompleted);

protected:
	UPROPERTY(Replicated, BlueprintReadOnly, Category = "Sector")
	int32 SelectedStationIndex = 0;

	UPROPERTY(Replicated, BlueprintReadOnly, Category = "Sector")
	ESRSectorQuestStatus QuestStatus = ESRSectorQuestStatus::NotStarted;

	UPROPERTY(Replicated, BlueprintReadOnly, Category = "Sector")
	FName ActiveStationId = NAME_None;

	UPROPERTY(Replicated, BlueprintReadOnly, Category = "Sector")
	FString LastMissionSummary;

	UPROPERTY(Replicated, BlueprintReadOnly, Category = "Objective")
	int32 ObjectivesTotal = 0;

	UPROPERTY(Replicated, BlueprintReadOnly, Category = "Objective")
	int32 ObjectivesCompleted = 0;
};
