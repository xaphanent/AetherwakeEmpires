#include "Tests/SRSectorFlowTest.h"

#include "AetherwakeEmpires.h"
#include "AI/SRAlienWaveSpawner.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Game/SRGameMode.h"
#include "Game/SRPlayerController.h"
#include "Game/SRSectorGameState.h"
#include "HAL/PlatformMisc.h"
#include "HAL/FileManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Player/SRMarineCharacter.h"
#include "Player/SRMarineProfile.h"
#include "Sector/SRSectorState.h"
#include "Station/SRStationGenerator.h"
#include "Station/SRStationLayout.h"
#include "Station/SRStationObjective.h"

int32 ASRSectorFlowTest::RunStage = 0;
int32 ASRSectorFlowTest::Checks = 0;
int32 ASRSectorFlowTest::Failures = 0;
bool ASRSectorFlowTest::bFinished = false;
TArray<FString> ASRSectorFlowTest::Results;
bool ASRSectorFlowTest::bHadProfileFile = false;
FString ASRSectorFlowTest::ProfileBackup;
FString ASRSectorFlowTest::ProfilePath;

ASRSectorFlowTest::ASRSectorFlowTest()
{
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.TickInterval = 0.0f;
}

void ASRSectorFlowTest::BeginPlay()
{
	Super::BeginPlay();
	StageStartTime = GetWorld() ? GetWorld()->GetTimeSeconds() : 0.0f;
}

void ASRSectorFlowTest::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	if (bFinished || !GetWorld())
	{
		return;
	}
	const float Now = GetWorld()->GetTimeSeconds();
	if (StageStartTime < 0.0f)
	{
		StageStartTime = Now;
		return;
	}

	const FString MapName = UWorld::RemovePIEPrefix(GetWorld()->GetMapName());
	if (RunStage == 0)
	{
		if (Now - StageStartTime < 0.5f)
		{
			return;
		}
		FSRSectorRuntimeState::Get().ResetForTest();
		ASRGameMode* GameMode = Cast<ASRGameMode>(GetWorld()->GetAuthGameMode());
		ASRPlayerController* PC = Cast<ASRPlayerController>(GetWorld()->GetFirstPlayerController());

		Check(MapName == TEXT("L_Sector"), TEXT("sector map starts on L_Sector"), MapName);
		Check(GameMode && GameMode->IsSectorMap(), TEXT("game mode recognises the sector map"),
			FString::Printf(TEXT("gameMode=%s"), GameMode ? *GameMode->GetName() : TEXT("none")));
		Check(SRSector::GetStations().Num() >= 2, TEXT("sector map offers station select"),
			FString::Printf(TEXT("stations=%d"), SRSector::GetStations().Num()));
		Check(PC && !PC->IsLoadoutScreenOpen(), TEXT("sector map shows the station select instead of the loadout screen"),
			FString::Printf(TEXT("pc=%s loadoutOpen=%d"), PC ? *PC->GetName() : TEXT("none"),
				PC && PC->IsLoadoutScreenOpen() ? 1 : 0));
		if (Failures > 0 || !PC)
		{
			Finish();
			return;
		}

		const int32 FirstIndex = PC->GetSectorSelectedStationIndex();
		Check(FirstIndex == 0, TEXT("sector map selects the first station by default"), FString::Printf(TEXT("index=%d"), FirstIndex));
		PC->CycleSectorStation(1);
		const int32 NextIndex = PC->GetSectorSelectedStationIndex();
		Check(NextIndex == 1, TEXT("station select moves to the corporate station"), FString::Printf(TEXT("index=%d"), NextIndex));
		if (Failures > 0)
		{
			Finish();
			return;
		}

		RunStage = 1;
		UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[SectorFlow] deploy request for station index %d on %s"), NextIndex, *MapName);
		PC->DeployToSelectedStation();
		return;
	}

	if (RunStage == 1)
	{
		if (Now - StageStartTime > 20.0f)
		{
			Check(false, TEXT("deploy opens the station mission map"), MapName);
			Finish();
			return;
		}
		if (MapName != TEXT("L_Station") || Now - StageStartTime < 0.8f)
		{
			return;
		}
		ASRGameMode* GameMode = Cast<ASRGameMode>(GetWorld()->GetAuthGameMode());
		const FSRSectorRuntimeState& State = FSRSectorRuntimeState::Get();
		Check(MapName == TEXT("L_Station"), TEXT("station deploy opens the mission map"), MapName);
		Check(GameMode && GameMode->IsMissionMap(), TEXT("game mode recognises the mission map"),
			FString::Printf(TEXT("gameMode=%s"), GameMode ? *GameMode->GetName() : TEXT("none")));
		Check(GameMode && GameMode->IsSectorMissionActive(), TEXT("sector quest is active on the mission map"),
			FString::Printf(TEXT("status=%s"), SRSector::GetQuestStatusLabel(State.QuestStatus)));
		Check(State.SelectedStationIndex == 1 && State.ActiveStationId == TEXT("relay_corporate"),
			TEXT("mission keeps the selected corporate station"), FString::Printf(TEXT("index=%d station=%s"),
				State.SelectedStationIndex, *State.ActiveStationId.ToString()));

		ASRStationGenerator* Generator = nullptr;
		for (TActorIterator<ASRStationGenerator> It(GetWorld()); It; ++It)
		{
			Generator = *It;
			break;
		}
		Check(Generator && Generator->GetBuiltSeed() == 100 && Generator->IsCorporate(),
			TEXT("selected station style applies to the mission station"),
			FString::Printf(TEXT("generator=%s seed=%d corporate=%d"), Generator ? *Generator->GetName() : TEXT("none"),
				Generator ? Generator->GetBuiltSeed() : 0, Generator && Generator->IsCorporate() ? 1 : 0));
		if (Failures > 0 || !GameMode || !Generator)
		{
			Finish();
			return;
		}

		const SRStation::FLayout Layout = SRStation::GenerateLayout(Generator->GetBuiltSeed());
		const TArray<TObjectPtr<ASRStationObjective>>& Objectives = Generator->GetStationObjectives();
		Check(Objectives.Num() == Layout.Rooms.Num() && Objectives.Num() >= 4,
			TEXT("generated layout creates one objective for every station room"),
			FString::Printf(TEXT("objectives=%d layoutRooms=%d generatorRooms=%d"),
				Objectives.Num(), Layout.Rooms.Num(), Generator->GetRoomCount()));
		Check(GameMode->GetStationObjectiveTotal() == Objectives.Num() && GameMode->GetStationObjectiveCompletedCount() == 0,
			TEXT("mission objective state starts at zero progress"),
			FString::Printf(TEXT("total=%d completed=%d"), GameMode->GetStationObjectiveTotal(),
				GameMode->GetStationObjectiveCompletedCount()));

		TSet<FString> SeenRoles;
		bool bAllInsideRooms = true;
		bool bAllTiedToRole = true;
		for (const ASRStationObjective* Objective : Objectives)
		{
			if (!Objective || !Layout.Rooms.IsValidIndex(Objective->GetRoomIndex()))
			{
				bAllInsideRooms = false;
				continue;
			}
			const SRStation::FRoom& Room = Layout.Rooms[Objective->GetRoomIndex()];
			const FVector Min = SRStation::WorldMin(Room.Cells);
			const FVector Max = SRStation::WorldMax(Room.Cells);
			const FVector Loc = Objective->GetActorLocation();
			const FString RoomName(Room.Role == Objective->GetRoomRole() ? SRStation::RoleName(Room.Role) : TEXT(""));
			if (Loc.X < Min.X || Loc.X > Max.X || Loc.Y < Min.Y || Loc.Y > Max.Y)
			{
				bAllInsideRooms = false;
			}
			if (Room.Role != Objective->GetRoomRole() || Objective->GetRoomName() != RoomName
				|| Objective->GetObjectiveTitle().IsEmpty() || Objective->GetPromptText().IsEmpty())
			{
				bAllTiedToRole = false;
			}
			SeenRoles.Add(Objective->GetRoomName());
		}
		Check(bAllInsideRooms && SeenRoles.Num() == Layout.Rooms.Num(),
			TEXT("each objective sits inside its generated room and covers every room type"),
			FString::Printf(TEXT("inside=%d uniqueRoles=%d rooms=%d"), bAllInsideRooms ? 1 : 0, SeenRoles.Num(), Layout.Rooms.Num()));
		Check(bAllTiedToRole, TEXT("each room objective has text tied to its room role"),
			FString::Printf(TEXT("roles=%s"), *FString::Join(SeenRoles.Array(), TEXT(","))));

		// One objective per role definition must be unique and non-empty.
		TSet<FName> ObjectiveIds;
		bool bAllDefinitionsValid = true;
		for (int32 RoleIndex = 0; RoleIndex < 9; ++RoleIndex)
		{
			const FStationObjectiveDefinition Definition = SRStation::GetStationObjectiveForRole(static_cast<SRStation::ERoomRole>(RoleIndex));
			if (Definition.Id.IsNone() || !Definition.Title || !Definition.Prompt || Definition.Title[0] == 0
				|| ObjectiveIds.Contains(Definition.Id))
			{
				bAllDefinitionsValid = false;
			}
			ObjectiveIds.Add(Definition.Id);
		}
		Check(bAllDefinitionsValid && ObjectiveIds.Num() == 9,
			TEXT("all nine room roles have one unique objective definition"),
			FString::Printf(TEXT("definitions=%d valid=%d"), ObjectiveIds.Num(), bAllDefinitionsValid ? 1 : 0));
		if (Failures > 0)
		{
			Finish();
			return;
		}

		ASRMarineCharacter* Marine = Cast<ASRMarineCharacter>(GetWorld()->GetFirstPlayerController() ? GetWorld()->GetFirstPlayerController()->GetPawn() : nullptr);
		bool bCompletedAll = Marine != nullptr;
		for (int32 Index = 0; bCompletedAll && Index < Objectives.Num(); ++Index)
		{
			ASRStationObjective* Objective = Objectives[Index];
			Marine->SetActorLocation(Objective->GetActorLocation() + FVector(0.0f, 0.0f, 100.0f));
			Marine->RefreshStationInteraction();
			if (Index == 0)
			{
				// First interaction uses the server request path, like a real E press.
				Marine->Server_InteractStationObjective_Implementation();
			}
			else
			{
				Objective->Complete(Marine);
			}
			if (!Objective->IsCompleted() || GameMode->GetStationObjectiveCompletedCount() != Index + 1)
			{
				bCompletedAll = false;
			}
		}
		Check(bCompletedAll && GameMode->AreStationObjectivesComplete()
			&& GameMode->GetStationObjectiveCompletedCount() == Objectives.Num(),
			TEXT("interacting with every room objective completes the station objective list"),
			FString::Printf(TEXT("completed=%d/%d all=%d"), GameMode->GetStationObjectiveCompletedCount(),
				GameMode->GetStationObjectiveTotal(), GameMode->AreStationObjectivesComplete() ? 1 : 0));
		Check(State.QuestStatus == ESRSectorQuestStatus::Active,
			TEXT("station objectives alone do not finish the mission before the encounter clears"),
			SRSector::GetQuestStatusLabel(State.QuestStatus));
		if (Failures > 0)
		{
			Finish();
			return;
		}

		// Complete the encounter through the normal mission clear path.
		BackupProfile();
		FActorSpawnParameters SpawnParams;
		SpawnParams.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
		ASRAlienWaveSpawner* Encounter = GetWorld()->SpawnActor<ASRAlienWaveSpawner>(
			ASRAlienWaveSpawner::StaticClass(), FVector::ZeroVector, FRotator::ZeroRotator, SpawnParams);
		if (Encounter)
		{
			GameMode->NotifyAlienEncounterCleared(Encounter);
			Encounter->Destroy();
		}
		Check(State.QuestStatus == ESRSectorQuestStatus::Completed
			&& State.LastMissionSummary.Contains(TEXT("Objectives")),
			TEXT("cleared encounter plus completed room objectives finishes the mission"),
			FString::Printf(TEXT("status=%s summary=%s"), SRSector::GetQuestStatusLabel(State.QuestStatus), *State.LastMissionSummary));
		RunStage = 2;
		UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[SectorFlow] mission complete; waiting for return to sector map"));
		return;
	}

	if (RunStage == 2)
	{
		if (Now - StageStartTime > 20.0f)
		{
			Check(false, TEXT("mission returns to the sector map"), MapName);
			Finish();
			return;
		}
		if (MapName != TEXT("L_Sector") || Now - StageStartTime < 0.5f)
		{
			return;
		}
		ASRGameMode* GameMode = Cast<ASRGameMode>(GetWorld()->GetAuthGameMode());
		ASRSectorGameState* SectorState = GetWorld()->GetGameState<ASRSectorGameState>();
		ASRPlayerController* PC = Cast<ASRPlayerController>(GetWorld()->GetFirstPlayerController());
		const FSRSectorRuntimeState& State = FSRSectorRuntimeState::Get();
		Check(MapName == TEXT("L_Sector") && GameMode && GameMode->IsSectorMap(),
			TEXT("mission returns to the sector map"), MapName);
		Check(SectorState && SectorState->GetQuestStatus() == ESRSectorQuestStatus::Completed,
			TEXT("replicated sector quest shows complete after return"),
			FString::Printf(TEXT("gameState=%s status=%s"), SectorState ? *SectorState->GetName() : TEXT("none"),
				SectorState ? SRSector::GetQuestStatusLabel(SectorState->GetQuestStatus()) : TEXT("none")));
		Check(State.QuestStatus == ESRSectorQuestStatus::Completed,
			TEXT("persistent sector quest is complete after return"),
			SRSector::GetQuestStatusLabel(State.QuestStatus));
		Check(PC && PC->GetSectorSelectedStationIndex() == 1 && !PC->IsLoadoutScreenOpen(),
			TEXT("sector map returns with the selected station and without the loadout screen"),
			FString::Printf(TEXT("pc=%s index=%d loadoutOpen=%d"), PC ? *PC->GetName() : TEXT("none"),
				PC ? PC->GetSectorSelectedStationIndex() : -1, PC && PC->IsLoadoutScreenOpen() ? 1 : 0));
		Check(SectorState && SectorState->GetObjectivesTotal() > 0
			&& SectorState->GetObjectivesCompleted() == SectorState->GetObjectivesTotal(),
			TEXT("replicated mission objective progress is complete on return"),
			FString::Printf(TEXT("completed=%d/%d"), SectorState ? SectorState->GetObjectivesCompleted() : -1,
				SectorState ? SectorState->GetObjectivesTotal() : -1));
		RestoreProfile();
		Finish();
	}
}

void ASRSectorFlowTest::Check(bool bCondition, const FString& Step, const FString& Detail)
{
	if (bCondition)
	{
		++Checks;
		Results.Add(FString::Printf(TEXT("PASS: %s (%s)"), *Step, *Detail));
		UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[SectorFlow] PASS: %s (%s)"), *Step, *Detail);
	}
	else
	{
		++Failures;
		Results.Add(FString::Printf(TEXT("FAIL: %s (%s)"), *Step, *Detail));
		UE_LOG(LogAetherwakeEmpires, Error, TEXT("[SectorFlow] FAIL: %s (%s)"), *Step, *Detail);
	}
}

void ASRSectorFlowTest::BackupProfile()
{
	ProfilePath = FPaths::ProjectSavedDir() / TEXT("MarineProfile.txt");
	bHadProfileFile = FFileHelper::LoadFileToString(ProfileBackup, *ProfilePath);
	if (!bHadProfileFile)
	{
		ProfileBackup.Reset();
	}
}

void ASRSectorFlowTest::RestoreProfile()
{
	if (ProfilePath.IsEmpty())
	{
		return;
	}
	if (bHadProfileFile)
	{
		FFileHelper::SaveStringToFile(ProfileBackup, *ProfilePath);
	}
	else
	{
		IFileManager::Get().Delete(*ProfilePath, false, true, true);
	}
	FSRMarineProfileStore::Get().ReloadForTest();
	ProfilePath.Reset();
}

void ASRSectorFlowTest::Finish()
{
	if (bFinished)
	{
		return;
	}
	bFinished = true;
	RestoreProfile();
	TArray<FString> Lines = Results;
	Lines.Add(TEXT(""));
	Lines.Add(FString::Printf(TEXT("RESULT: %s (%d checks, %d failed)"),
		Failures == 0 ? TEXT("PASS") : TEXT("FAIL"), Checks, Failures));
	FFileHelper::SaveStringArrayToFile(Lines, *(FPaths::ProjectSavedDir() / TEXT("SectorFlowReport.txt")));
	UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[SectorFlow] RESULT: %s (%d checks, %d failed)"),
		Failures == 0 ? TEXT("PASS") : TEXT("FAIL"), Checks, Failures);
	FPlatformMisc::RequestExit(false);
}
