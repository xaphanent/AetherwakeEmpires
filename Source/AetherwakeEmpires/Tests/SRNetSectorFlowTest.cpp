#include "Tests/SRNetSectorFlowTest.h"

#include "AetherwakeEmpires.h"
#include "AI/SRAlienWaveSpawner.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Game/SRGameMode.h"
#include "Game/SRPlayerController.h"
#include "Game/SRSectorGameState.h"
#include "GameFramework/PlayerController.h"
#include "HAL/PlatformMisc.h"
#include "Kismet/GameplayStatics.h"
#include "Kismet/KismetSystemLibrary.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Net/UnrealNetwork.h"
#include "Player/SRMarineCharacter.h"
#include "Sector/SRSectorState.h"
#include "Station/SRStationGenerator.h"
#include "Station/SRStationObjective.h"
#include "Tests/SRNetTestSwitch.h"

namespace
{
	constexpr float NetSectorHostMapTimeoutSeconds = 40.0f;
	constexpr float NetSectorHostStageAckTimeoutSeconds = 15.0f;
	constexpr float NetSectorClientMapTimeoutSeconds = 50.0f;
	constexpr float NetSectorStationReadyDelaySeconds = 0.8f;
	constexpr float NetSectorClientExitDelaySeconds = 1.0f;
	constexpr float NetSectorHostExitDelaySeconds = 4.0f;

	FString CurrentMapName(const UWorld* World)
	{
		return World ? UWorld::RemovePIEPrefix(World->GetMapName()) : FString(TEXT("none"));
	}
}

int32 ASRNetSectorFlowTest::HostStage = 0;
int32 ASRNetSectorFlowTest::Checks = 0;
int32 ASRNetSectorFlowTest::Failures = 0;
TArray<FString> ASRNetSectorFlowTest::Results;
bool ASRNetSectorFlowTest::bFinished = false;
bool ASRNetSectorFlowTest::bExitRequested = false;

ASRNetSectorFlowClientRelay::ASRNetSectorFlowClientRelay()
{
	PrimaryActorTick.bCanEverTick = false;
	bReplicates = true;
	bAlwaysRelevant = false;
	bOnlyRelevantToOwner = true;
	SetReplicates(true);
}

void ASRNetSectorFlowClientRelay::Init(ASRNetSectorFlowTest* InHostTest)
{
	HostTest = InHostTest;
}

void ASRNetSectorFlowClientRelay::ServerClientReady_Implementation()
{
	if (HostTest)
	{
		HostTest->HandleClientReady(0);
	}
}

void ASRNetSectorFlowClientRelay::ServerStageAcked_Implementation(int32 Stage)
{
	if (HostTest)
	{
		HostTest->HandleStageAcked(Stage);
	}
}

ASRNetSectorFlowTest::ASRNetSectorFlowTest()
{
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.TickInterval = 0.0f;
	bReplicates = true;
	bAlwaysRelevant = true;
	SetReplicates(true);
}

void ASRNetSectorFlowTest::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);
	DOREPLIFETIME(ASRNetSectorFlowTest, ClientReadyMask);
	DOREPLIFETIME(ASRNetSectorFlowTest, PublishedStage);
	DOREPLIFETIME(ASRNetSectorFlowTest, PublishedPlayerCount);
	DOREPLIFETIME(ASRNetSectorFlowTest, ClientObjectiveId);
}

void ASRNetSectorFlowTest::LogStep(const FString& Step, const FString& Detail)
{
	const FString Line = FString::Printf(TEXT("STEP  %-24s %s"), *Step, *Detail);
	Results.Add(Line);
	UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[NetSectorHost] %s"), *Line);
}

void ASRNetSectorFlowTest::Check(bool bCondition, const FString& Step, const FString& Detail)
{
	++Checks;
	if (!bCondition)
	{
		++Failures;
	}
	const FString Line = FString::Printf(TEXT("%s  %-64s %s"), bCondition ? TEXT("PASS") : TEXT("FAIL"), *Step, *Detail);
	Results.Add(Line);
	if (bCondition)
	{
		UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[NetSectorHost] %s"), *Line);
	}
	else
	{
		UE_LOG(LogAetherwakeEmpires, Error, TEXT("[NetSectorHost] %s"), *Line);
	}
}

void ASRNetSectorFlowTest::WriteReport()
{
	TArray<FString> Lines;
	Lines.Add(SRBuildMarker());
	Lines.Append(Results);
	const FString Summary = FString::Printf(TEXT("RESULT: %s (%d checks, %d failed)"),
		Failures == 0 ? TEXT("PASS") : TEXT("FAIL"), Checks, Failures);
	Lines.Add(Summary);
	UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[NetSectorHost] %s"), *Summary);
	const FString Path = FPaths::ProjectSavedDir() / TEXT("NetSectorFlowHostReport.txt");
	FFileHelper::SaveStringToFile(FString::Join(Lines, TEXT("\n")) + TEXT("\n"), *Path);
}

void ASRNetSectorFlowTest::Finish(float ExitDelaySeconds)
{
	if (bFinished)
	{
		return;
	}
	bFinished = true;
	ExitDelay = FMath::Max(0.0f, ExitDelaySeconds);
	WriteReport();
}

APlayerController* ASRNetSectorFlowTest::FindLocalController() const
{
	UWorld* World = GetWorld();
	if (!World)
	{
		return nullptr;
	}
	for (FConstPlayerControllerIterator It = World->GetPlayerControllerIterator(); It; ++It)
	{
		APlayerController* PC = It->Get();
		if (PC && PC->IsLocalController())
		{
			return PC;
		}
	}
	return nullptr;
}

APlayerController* ASRNetSectorFlowTest::FindRemoteController() const
{
	UWorld* World = GetWorld();
	if (!World)
	{
		return nullptr;
	}
	for (FConstPlayerControllerIterator It = World->GetPlayerControllerIterator(); It; ++It)
	{
		APlayerController* PC = It->Get();
		if (PC && !PC->IsLocalController())
		{
			return PC;
		}
	}
	return nullptr;
}

ASRNetSectorFlowClientRelay* ASRNetSectorFlowTest::FindOwnedRelay(APlayerController* RelayOwner) const
{
	if (!RelayOwner || !GetWorld())
	{
		return nullptr;
	}
	for (TActorIterator<ASRNetSectorFlowClientRelay> It(GetWorld()); It; ++It)
	{
		if (IsValid(*It) && It->GetOwner() == RelayOwner)
		{
			return *It;
		}
	}
	return nullptr;
}

void ASRNetSectorFlowTest::EnsureClientRelay()
{
	UWorld* World = GetWorld();
	if (!World || !HasAuthority())
	{
		return;
	}
	if (ClientRelay && IsValid(ClientRelay))
	{
		return;
	}
	APlayerController* RemotePC = FindRemoteController();
	if (!RemotePC)
	{
		return;
	}
	ClientRelay = FindOwnedRelay(RemotePC);
	if (ClientRelay)
	{
		return;
	}
	FActorSpawnParameters SpawnParams;
	SpawnParams.Owner = RemotePC;
	SpawnParams.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	ClientRelay = World->SpawnActor<ASRNetSectorFlowClientRelay>(
		ASRNetSectorFlowClientRelay::StaticClass(), FTransform::Identity, SpawnParams);
	if (ClientRelay)
	{
		ClientRelay->Init(this);
		ClientRelay->ForceNetUpdate();
		LogStep(TEXT("relay spawned"), FString::Printf(TEXT("owner=%s"), *RemotePC->GetName()));
	}
}

int32 ASRNetSectorFlowTest::CountPlayers() const
{
	int32 Count = 0;
	if (const UWorld* World = GetWorld())
	{
		for (FConstPlayerControllerIterator It = World->GetPlayerControllerIterator(); It; ++It)
		{
			if (IsValid(It->Get()))
			{
				++Count;
			}
		}
	}
	return Count;
}

void ASRNetSectorFlowTest::PublishStage(int32 Stage)
{
	PublishedStage = Stage;
	PublishedPlayerCount = CountPlayers();
	ForceNetUpdate();
	LogStep(TEXT("stage published"), FString::Printf(TEXT("stage %d players %d"), Stage, PublishedPlayerCount));
}

bool ASRNetSectorFlowTest::HasClientReady(int32 ClientIndex) const
{
	return ClientIndex == 0 && (ClientReadyMask & 1) != 0;
}

void ASRNetSectorFlowTest::HandleClientReady(int32 ClientIndex)
{
	if (ClientIndex != 0)
	{
		return;
	}
	if (!bClientReadyOnMap)
	{
		bClientReadyOnMap = true;
		ClientReadyMask |= 1;
		ForceNetUpdate();
		LogStep(TEXT("client ready"), FString::Printf(TEXT("map=%s"), *CurrentMapName(GetWorld())));
	}
}

void ASRNetSectorFlowTest::HandleStageAcked(int32 Stage)
{
	ClientAckedStage = FMath::Max(ClientAckedStage, Stage);
	if (ClientAckedStage == Stage)
	{
		LogStep(TEXT("stage acked"), FString::Printf(TEXT("stage %d"), Stage));
	}
}

void ASRNetSectorFlowTest::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	if (bExitRequested)
	{
		return;
	}
	if (bFinished)
	{
		ExitDelay -= DeltaSeconds;
		if (ExitDelay <= 0.0f)
		{
			bExitRequested = true;
			UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[NetSectorHost] exiting process"));
			FPlatformMisc::RequestExit(false);
		}
		return;
	}

	UWorld* World = GetWorld();
	if (!World)
	{
		return;
	}
	MapTime += DeltaSeconds;
	EnsureClientRelay();
	const FString MapName = CurrentMapName(World);

	if (HostStage == 0)
	{
		if (MapTime > NetSectorHostMapTimeoutSeconds)
		{
			Check(false, TEXT("host sector flow starts with two players on L_Sector"),
				FString::Printf(TEXT("timeout map=%s ready=%d players=%d"), *MapName, bClientReadyOnMap ? 1 : 0, CountPlayers()));
			Finish();
			return;
		}
		if (!bClientReadyOnMap || CountPlayers() != 2)
		{
			return;
		}
		if (!bChecksDone)
		{
			bChecksDone = true;
			FSRSectorRuntimeState::Get().ResetForTest();
			ASRGameMode* GameMode = Cast<ASRGameMode>(World->GetAuthGameMode());
			ASRPlayerController* PC = Cast<ASRPlayerController>(FindLocalController());
			Check(MapName == TEXT("L_Sector"), TEXT("host sector flow starts on L_Sector"), MapName);
			Check(GameMode && GameMode->IsSectorMap(), TEXT("host game mode recognises the sector map"),
				FString::Printf(TEXT("gameMode=%s"), GameMode ? *GameMode->GetName() : TEXT("none")));
			Check(CountPlayers() == 2, TEXT("two players are connected on L_Sector"),
				FString::Printf(TEXT("players=%d"), CountPlayers()));
			Check(PC && !PC->IsLoadoutScreenOpen() && PC->GetSectorSelectedStationIndex() == 0,
				TEXT("host starts station select without the loadout screen on L_Sector"),
				FString::Printf(TEXT("pc=%s index=%d loadoutOpen=%d"), PC ? *PC->GetName() : TEXT("none"),
					PC ? PC->GetSectorSelectedStationIndex() : -1, PC && PC->IsLoadoutScreenOpen() ? 1 : 0));
			if (PC)
			{
				PC->CycleSectorStation(1);
				Check(PC->GetSectorSelectedStationIndex() == 1,
					TEXT("host moves station select to the corporate station"),
					FString::Printf(TEXT("index=%d"), PC->GetSectorSelectedStationIndex()));
			}
			if (Failures > 0 || !PC)
			{
				Finish();
				return;
			}
			StageWaitTime = 0.0f;
			PublishStage(1);
			return;
		}
		if (ClientAckedStage < 1)
		{
			StageWaitTime += DeltaSeconds;
			if (StageWaitTime > NetSectorHostStageAckTimeoutSeconds)
			{
				Check(false, TEXT("client acknowledges the initial sector map before deploy"),
					FString::Printf(TEXT("acked=%d timeout=%.1fs"), ClientAckedStage, StageWaitTime));
				Finish();
			}
			return;
		}
		ASRPlayerController* PC = Cast<ASRPlayerController>(FindLocalController());
		if (!PC)
		{
			Check(false, TEXT("host controller exists before deploy"), TEXT("missing"));
			Finish();
			return;
		}
		HostStage = 1;
		LogStep(TEXT("deploy request"), FString::Printf(TEXT("station index 1 from %s"), *MapName));
		PC->DeployToSelectedStation();
		return;
	}

	if (HostStage == 1)
	{
		if (MapTime > NetSectorHostMapTimeoutSeconds)
		{
			Check(false, TEXT("deploy opens L_Station for both players"),
				FString::Printf(TEXT("timeout map=%s ready=%d players=%d"), *MapName, bClientReadyOnMap ? 1 : 0, CountPlayers()));
			Finish();
			return;
		}
		if (MapTime < NetSectorStationReadyDelaySeconds || !bClientReadyOnMap || CountPlayers() != 2)
		{
			return;
		}
		ASRGameMode* GameMode = Cast<ASRGameMode>(World->GetAuthGameMode());
		ASRSectorGameState* SectorState = World->GetGameState<ASRSectorGameState>();
		ASRPlayerController* PC = Cast<ASRPlayerController>(FindLocalController());
		ASRStationGenerator* Generator = nullptr;
		for (TActorIterator<ASRStationGenerator> It(World); It; ++It)
		{
			Generator = *It;
			break;
		}
		if (!SectorState || SectorState->GetObjectivesTotal() <= 0)
		{
			return;
		}
		const FSRSectorRuntimeState& State = FSRSectorRuntimeState::Get();
		if (!bChecksDone)
		{
			bChecksDone = true;
			Check(MapName == TEXT("L_Station"), TEXT("station deploy opens L_Station for the host"), MapName);
			Check(GameMode && GameMode->IsMissionMap(), TEXT("host game mode recognises the mission map"),
				FString::Printf(TEXT("gameMode=%s"), GameMode ? *GameMode->GetName() : TEXT("none")));
			Check(CountPlayers() == 2, TEXT("both players are connected on L_Station after travel"),
				FString::Printf(TEXT("players=%d"), CountPlayers()));
			Check(State.QuestStatus == ESRSectorQuestStatus::Active,
				TEXT("host persistent sector quest is active on L_Station"),
				SRSector::GetQuestStatusLabel(State.QuestStatus));
			Check(State.SelectedStationIndex == 1 && State.ActiveStationId == TEXT("relay_corporate"),
				TEXT("host mission keeps the selected corporate station"), FString::Printf(TEXT("index=%d station=%s"),
					State.SelectedStationIndex, *State.ActiveStationId.ToString()));
			Check(SectorState && SectorState->GetQuestStatus() == ESRSectorQuestStatus::Active
				&& SectorState->GetSelectedStationIndex() == 1 && SectorState->GetObjectivesTotal() > 0
				&& SectorState->GetObjectivesCompleted() == 0,
				TEXT("host replicated game state shows the active mission on L_Station"),
				FString::Printf(TEXT("status=%s index=%d objectives=%d/%d"),
					SectorState ? SRSector::GetQuestStatusLabel(SectorState->GetQuestStatus()) : TEXT("none"),
					SectorState ? SectorState->GetSelectedStationIndex() : -1,
					SectorState ? SectorState->GetObjectivesCompleted() : -1,
					SectorState ? SectorState->GetObjectivesTotal() : -1));
			Check(Generator && Generator->GetBuiltSeed() == 100 && Generator->IsCorporate()
				&& Generator->GetStationObjectives().Num() >= 4,
				TEXT("generated station uses the corporate style and seed 100"),
				FString::Printf(TEXT("generator=%s seed=%d corporate=%d objectives=%d"),
					Generator ? *Generator->GetName() : TEXT("none"),
					Generator ? Generator->GetBuiltSeed() : 0, Generator && Generator->IsCorporate() ? 1 : 0,
					Generator ? Generator->GetStationObjectives().Num() : 0));
			Check(PC && PC->GetSectorSelectedStationIndex() == 1,
				TEXT("host controller keeps the selected station on L_Station"),
				FString::Printf(TEXT("pc=%s index=%d"), PC ? *PC->GetName() : TEXT("none"),
					PC ? PC->GetSectorSelectedStationIndex() : -1));
			if (Failures > 0 || !GameMode || !PC || !Generator)
			{
				Finish();
				return;
			}
			StageWaitTime = 0.0f;
			PublishStage(2);
			return;
		}
		if (ClientAckedStage < 2)
		{
			StageWaitTime += DeltaSeconds;
			if (StageWaitTime > NetSectorHostStageAckTimeoutSeconds)
			{
				Check(false, TEXT("client acknowledges the station mission before completion"),
					FString::Printf(TEXT("acked=%d timeout=%.1fs"), ClientAckedStage, StageWaitTime));
				Finish();
			}
			return;
		}

		const TArray<TObjectPtr<ASRStationObjective>>& Objectives = Generator->GetStationObjectives();
		ASRMarineCharacter* Marine = PC ? Cast<ASRMarineCharacter>(PC->GetPawn()) : nullptr;
		if (ClientObjectiveStep == 0)
		{
			ClientObjective = Objectives.IsValidIndex(0) ? Objectives[0] : nullptr;
			ClientObjectiveId = ClientObjective ? ClientObjective->GetObjectiveId() : NAME_None;
			APlayerController* RemotePC = FindRemoteController();
			ASRMarineCharacter* ClientMarine = RemotePC ? Cast<ASRMarineCharacter>(RemotePC->GetPawn()) : nullptr;
			if (ClientObjective && ClientMarine)
			{
				ClientMarine->SetActorLocation(ClientObjective->GetActorLocation() + FVector(0.0f, 0.0f, 100.0f),
					false, nullptr, ETeleportType::TeleportPhysics);
				ClientMarine->RefreshStationInteraction();
			}
			Check(ClientObjective && ClientMarine != nullptr,
				TEXT("host places the client Marine near a room objective"),
				FString::Printf(TEXT("objective=%s clientMarine=%s"), *ClientObjectiveId.ToString(),
					ClientMarine ? *ClientMarine->GetName() : TEXT("none")));
			if (Failures > 0)
			{
				Finish();
				return;
			}
			StageWaitTime = 0.0f;
			ClientObjectiveStep = 1;
			PublishStage(3);
			return;
		}
		if (ClientObjectiveStep == 1)
		{
			if (ClientAckedStage < 3)
			{
				StageWaitTime += DeltaSeconds;
				if (StageWaitTime > NetSectorHostStageAckTimeoutSeconds)
				{
					Check(false, TEXT("client completes one room objective and acknowledges it"),
						FString::Printf(TEXT("acked=%d timeout=%.1fs"), ClientAckedStage, StageWaitTime));
					Finish();
				}
				return;
			}
			const int32 CompletedCount = GameMode ? GameMode->GetStationObjectiveCompletedCount() : -1;
			const int32 ReplicatedCompleted = SectorState ? SectorState->GetObjectivesCompleted() : -1;
			Check(ClientObjective && ClientObjective->IsCompleted() && CompletedCount == 1 && ReplicatedCompleted == 1,
				TEXT("client completes a room objective and host sees completion"),
				FString::Printf(TEXT("objective=%s completed=%d count=%d replicated=%d"), *ClientObjectiveId.ToString(),
					ClientObjective && ClientObjective->IsCompleted() ? 1 : 0, CompletedCount, ReplicatedCompleted));
			if (Failures > 0)
			{
				Finish();
				return;
			}
			ClientObjectiveStep = 2;
		}

		int32 ExpectedCompleted = ClientObjectiveStep == 2 && ClientObjective && ClientObjective->IsCompleted()
			? GameMode->GetStationObjectiveCompletedCount() : 0;
		bool bCompletedAll = Marine != nullptr && ExpectedCompleted == 1;
		for (int32 Index = 0; bCompletedAll && Index < Objectives.Num(); ++Index)
		{
			ASRStationObjective* Objective = Objectives[Index];
			if (!Objective || Objective == ClientObjective)
			{
				continue;
			}
			Marine->SetActorLocation(Objective->GetActorLocation() + FVector(0.0f, 0.0f, 100.0f));
			Marine->RefreshStationInteraction();
			Marine->Server_InteractStationObjective_Implementation();
			++ExpectedCompleted;
			if (!Objective->IsCompleted() || GameMode->GetStationObjectiveCompletedCount() != ExpectedCompleted)
			{
				bCompletedAll = false;
			}
		}
		Check(bCompletedAll && GameMode->AreStationObjectivesComplete(),
			TEXT("host completes every generated station room objective for the mission"),
			FString::Printf(TEXT("completed=%d/%d all=%d"), GameMode->GetStationObjectiveCompletedCount(),
				GameMode->GetStationObjectiveTotal(), GameMode->AreStationObjectivesComplete() ? 1 : 0));
		if (Failures == 0)
		{
			FActorSpawnParameters SpawnParams;
			SpawnParams.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
			ASRAlienWaveSpawner* Encounter = World->SpawnActor<ASRAlienWaveSpawner>(
				ASRAlienWaveSpawner::StaticClass(), FVector::ZeroVector, FRotator::ZeroRotator, SpawnParams);
			if (Encounter)
			{
				GameMode->NotifyAlienEncounterCleared(Encounter);
				Encounter->Destroy();
			}
		}
		Check(State.QuestStatus == ESRSectorQuestStatus::Completed
			&& SectorState->GetQuestStatus() == ESRSectorQuestStatus::Completed
			&& SectorState->GetObjectivesCompleted() == SectorState->GetObjectivesTotal()
			&& State.LastMissionSummary.Contains(TEXT("Objectives")),
			TEXT("host mission completes with objectives before return travel"),
			FString::Printf(TEXT("status=%s replicated=%s objectives=%d/%d summary=%s"),
				SRSector::GetQuestStatusLabel(State.QuestStatus),
				SRSector::GetQuestStatusLabel(SectorState->GetQuestStatus()),
				SectorState->GetObjectivesCompleted(), SectorState->GetObjectivesTotal(),
				*State.LastMissionSummary));
		if (Failures > 0)
		{
			Finish();
			return;
		}
		HostStage = 2;
		LogStep(TEXT("mission complete"), TEXT("waiting for return travel to L_Sector"));
		return;
	}

	if (HostStage == 2)
	{
		if (MapTime > NetSectorHostMapTimeoutSeconds)
		{
			Check(false, TEXT("mission returns both players to L_Sector"),
				FString::Printf(TEXT("timeout map=%s ready=%d players=%d"), *MapName, bClientReadyOnMap ? 1 : 0, CountPlayers()));
			Finish();
			return;
		}
		if (MapTime < NetSectorStationReadyDelaySeconds || !bClientReadyOnMap || CountPlayers() != 2)
		{
			return;
		}
		ASRGameMode* GameMode = Cast<ASRGameMode>(World->GetAuthGameMode());
		ASRSectorGameState* SectorState = World->GetGameState<ASRSectorGameState>();
		ASRPlayerController* PC = Cast<ASRPlayerController>(FindLocalController());
		if (!SectorState)
		{
			return;
		}
		const FSRSectorRuntimeState& State = FSRSectorRuntimeState::Get();
		if (!bChecksDone)
		{
			bChecksDone = true;
			Check(MapName == TEXT("L_Sector") && GameMode && GameMode->IsSectorMap(),
				TEXT("mission returns the host to L_Sector"),
				FString::Printf(TEXT("map=%s gameMode=%s"), *MapName, GameMode ? *GameMode->GetName() : TEXT("none")));
			Check(CountPlayers() == 2, TEXT("both players are connected on L_Sector after return travel"),
				FString::Printf(TEXT("players=%d"), CountPlayers()));
			Check(State.QuestStatus == ESRSectorQuestStatus::Completed,
				TEXT("host persistent sector quest is complete after return"),
				SRSector::GetQuestStatusLabel(State.QuestStatus));
			Check(SectorState->GetQuestStatus() == ESRSectorQuestStatus::Completed
				&& SectorState->GetSelectedStationIndex() == 1
				&& SectorState->GetObjectivesTotal() > 0
				&& SectorState->GetObjectivesCompleted() == SectorState->GetObjectivesTotal()
				&& SectorState->GetLastMissionSummary().Contains(TEXT("Objectives")),
				TEXT("host replicated game state shows the completed mission on return"),
				FString::Printf(TEXT("status=%s index=%d objectives=%d/%d summary=%s"),
					SRSector::GetQuestStatusLabel(SectorState->GetQuestStatus()),
					SectorState->GetSelectedStationIndex(), SectorState->GetObjectivesCompleted(),
					SectorState->GetObjectivesTotal(), *SectorState->GetLastMissionSummary()));
			Check(PC && PC->GetSectorSelectedStationIndex() == 1 && !PC->IsLoadoutScreenOpen()
				&& Cast<ASRMarineCharacter>(PC->GetPawn()) != nullptr,
				TEXT("host controller returns to sector select with the corporate station and no loadout screen"),
				FString::Printf(TEXT("pc=%s index=%d loadoutOpen=%d pawn=%s"), PC ? *PC->GetName() : TEXT("none"),
					PC ? PC->GetSectorSelectedStationIndex() : -1, PC && PC->IsLoadoutScreenOpen() ? 1 : 0,
					PC && PC->GetPawn() ? *PC->GetPawn()->GetName() : TEXT("none")));
			if (Failures > 0)
			{
				Finish();
				return;
			}
			StageWaitTime = 0.0f;
			PublishStage(4);
			return;
		}
		if (ClientAckedStage < 4)
		{
			StageWaitTime += DeltaSeconds;
			if (StageWaitTime > NetSectorHostStageAckTimeoutSeconds)
			{
				Check(false, TEXT("client acknowledges the returned L_Sector state"),
					FString::Printf(TEXT("acked=%d timeout=%.1fs"), ClientAckedStage, StageWaitTime));
				Finish();
				return;
			}
			return;
		}
		Finish(NetSectorHostExitDelaySeconds);
	}
}

int32 ASRNetSectorFlowObserver::ClientStage = 0;
int32 ASRNetSectorFlowObserver::Checks = 0;
int32 ASRNetSectorFlowObserver::Failures = 0;
TArray<FString> ASRNetSectorFlowObserver::Results;
bool ASRNetSectorFlowObserver::bFinished = false;

ASRNetSectorFlowObserver::ASRNetSectorFlowObserver()
{
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.TickInterval = 0.0f;
}

void ASRNetSectorFlowObserver::LogStep(const FString& Step, const FString& Detail)
{
	const FString Line = FString::Printf(TEXT("STEP  %-24s %s"), *Step, *Detail);
	Results.Add(Line);
	UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[NetSectorObserve] %s"), *Line);
}

void ASRNetSectorFlowObserver::Check(bool bCondition, const FString& Step, const FString& Detail)
{
	++Checks;
	if (!bCondition)
	{
		++Failures;
	}
	const FString Line = FString::Printf(TEXT("%s  %-64s %s"), bCondition ? TEXT("PASS") : TEXT("FAIL"), *Step, *Detail);
	Results.Add(Line);
	if (bCondition)
	{
		UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[NetSectorObserve] %s"), *Line);
	}
	else
	{
		UE_LOG(LogAetherwakeEmpires, Error, TEXT("[NetSectorObserve] %s"), *Line);
	}
}

void ASRNetSectorFlowObserver::Finish()
{
	if (bFinished)
	{
		return;
	}
	bFinished = true;
	TArray<FString> Lines;
	Lines.Add(SRBuildMarker());
	Lines.Append(Results);
	const FString Summary = FString::Printf(TEXT("RESULT: %s (%d checks, %d failed)"),
		Failures == 0 ? TEXT("PASS") : TEXT("FAIL"), Checks, Failures);
	Lines.Add(Summary);
	UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[NetSectorObserve] %s"), *Summary);
	const FString Path = FPaths::ProjectSavedDir() / TEXT("NetSectorFlowClientReport.txt");
	FFileHelper::SaveStringToFile(FString::Join(Lines, TEXT("\n")) + TEXT("\n"), *Path);
	if (APlayerController* PC = UGameplayStatics::GetPlayerController(this, 0))
	{
		UKismetSystemLibrary::QuitGame(this, PC, EQuitPreference::Quit, false);
	}
	else
	{
		FPlatformMisc::RequestExit(false);
	}
}

void ASRNetSectorFlowObserver::AckStage(int32 Stage)
{
	if (Relay)
	{
		Relay->ServerStageAcked(Stage);
	}
	LogStep(TEXT("stage acked"), FString::Printf(TEXT("stage %d"), Stage));
}

APlayerController* ASRNetSectorFlowObserver::FindLocalController() const
{
	UWorld* World = GetWorld();
	if (!World)
	{
		return nullptr;
	}
	for (FConstPlayerControllerIterator It = World->GetPlayerControllerIterator(); It; ++It)
	{
		APlayerController* PC = It->Get();
		if (PC && PC->IsLocalController())
		{
			return PC;
		}
	}
	return nullptr;
}

void ASRNetSectorFlowObserver::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	if (bFinished)
	{
		return;
	}
	if (ExitDelay >= 0.0f)
	{
		ExitDelay -= DeltaSeconds;
		if (ExitDelay <= 0.0f)
		{
			Finish();
		}
		return;
	}
	UWorld* World = GetWorld();
	if (!World)
	{
		return;
	}
	MapTime += DeltaSeconds;
	if (MapTime > NetSectorClientMapTimeoutSeconds)
	{
		Check(false, TEXT("client sector flow map completes in time"),
			FString::Printf(TEXT("timeout map=%s stage=%d"), *CurrentMapName(World), ClientStage));
		Finish();
		return;
	}

	if (!HostTest)
	{
		for (TActorIterator<ASRNetSectorFlowTest> It(World); It; ++It)
		{
			HostTest = *It;
			break;
		}
		if (!HostTest)
		{
			return;
		}
	}
	APlayerController* LocalPC = FindLocalController();
	if (!LocalPC || !LocalPC->GetNetConnection() || !LocalPC->GetPawn())
	{
		return;
	}
	if (!Relay)
	{
		for (TActorIterator<ASRNetSectorFlowClientRelay> It(World); It; ++It)
		{
			if (It->GetOwner() == LocalPC)
			{
				Relay = *It;
				break;
			}
		}
		if (!Relay)
		{
			return;
		}
	}
	if (!bSentReady)
	{
		bSentReady = true;
		Relay->ServerClientReady();
		LogStep(TEXT("client ready sent"), FString::Printf(TEXT("map=%s controller=%s"), *CurrentMapName(World), *LocalPC->GetName()));
		return;
	}
	if (!HostTest->HasClientReady(0))
	{
		ReadyRetryTime -= DeltaSeconds;
		if (ReadyRetryTime <= 0.0f)
		{
			ReadyRetryTime = 0.5f;
			Relay->ServerClientReady();
		}
		return;
	}

	const FString MapName = CurrentMapName(World);
	const int32 Published = HostTest->GetPublishedStage();
	if (Published < ClientStage + 1)
	{
		return;
	}

	ASRSectorGameState* SectorState = World->GetGameState<ASRSectorGameState>();
	ASRPlayerController* PC = Cast<ASRPlayerController>(LocalPC);

	if (ClientStage == 0)
	{
		Check(MapName == TEXT("L_Sector"), TEXT("client starts on L_Sector after joining"), MapName);
		Check(PC && LocalPC->GetPawn() != nullptr, TEXT("client keeps a local controller and pawn on L_Sector"),
			FString::Printf(TEXT("pc=%s pawn=%s"), LocalPC ? *LocalPC->GetName() : TEXT("none"),
				LocalPC->GetPawn() ? *LocalPC->GetPawn()->GetName() : TEXT("none")));
		Check(PC && !PC->IsLoadoutScreenOpen(), TEXT("client shows sector station select without the loadout screen"),
			FString::Printf(TEXT("loadoutOpen=%d"), PC && PC->IsLoadoutScreenOpen() ? 1 : 0));
		Check(SectorState && SectorState->GetQuestStatus() == ESRSectorQuestStatus::NotStarted
			&& SectorState->GetSelectedStationIndex() == 0,
			TEXT("client sees the initial replicated sector quest and selection"),
			FString::Printf(TEXT("gameState=%s status=%s index=%d"),
				SectorState ? *SectorState->GetName() : TEXT("none"),
				SectorState ? SRSector::GetQuestStatusLabel(SectorState->GetQuestStatus()) : TEXT("none"),
				SectorState ? SectorState->GetSelectedStationIndex() : -1));
		Check(PC && PC->GetSectorSelectedStationIndex() == 0,
			TEXT("client controller starts on the default station selection"),
			FString::Printf(TEXT("index=%d"), PC ? PC->GetSectorSelectedStationIndex() : -1));
		ClientStage = 1;
		AckStage(1);
		return;
	}

	if (ClientStage == 1)
	{
		int32 ObjectiveActors = 0;
		TSet<FName> ObjectiveIds;
		bool bObjectiveActorsValid = true;
		for (TActorIterator<ASRStationObjective> It(World); It; ++It)
		{
			const ASRStationObjective* Objective = *It;
			if (!IsValid(Objective))
			{
				continue;
			}
			++ObjectiveActors;
			ObjectiveIds.Add(Objective->GetObjectiveId());
			if (Objective->IsCompleted() || Objective->GetObjectiveId().IsNone()
				|| Objective->GetObjectiveTitle().IsEmpty() || Objective->GetPromptText().IsEmpty()
				|| Objective->GetRoomName().IsEmpty() || Objective->GetRoomIndex() < 0)
			{
				bObjectiveActorsValid = false;
			}
		}
		const int32 ExpectedObjectives = SectorState ? SectorState->GetObjectivesTotal() : 0;
		if ((ObjectiveActors != ExpectedObjectives || ObjectiveIds.Num() != ObjectiveActors || !bObjectiveActorsValid)
			&& MapTime < NetSectorClientMapTimeoutSeconds - 5.0f)
		{
			return;
		}
		Check(MapName == TEXT("L_Station"), TEXT("client arrives on L_Station after deploy travel"), MapName);
		Check(PC && LocalPC->GetPawn() != nullptr, TEXT("client keeps a local controller and pawn on L_Station"),
			FString::Printf(TEXT("pc=%s pawn=%s"), LocalPC ? *LocalPC->GetName() : TEXT("none"),
				LocalPC->GetPawn() ? *LocalPC->GetPawn()->GetName() : TEXT("none")));
		Check(SectorState && SectorState->GetQuestStatus() == ESRSectorQuestStatus::Active
			&& SectorState->GetSelectedStationIndex() == 1,
			TEXT("client sees the active mission selected corporate station on L_Station"),
			FString::Printf(TEXT("gameState=%s status=%s index=%d"),
				SectorState ? *SectorState->GetName() : TEXT("none"),
				SectorState ? SRSector::GetQuestStatusLabel(SectorState->GetQuestStatus()) : TEXT("none"),
				SectorState ? SectorState->GetSelectedStationIndex() : -1));
		Check(SectorState && SectorState->GetObjectivesTotal() > 0
			&& SectorState->GetObjectivesCompleted() == 0,
			TEXT("client sees the replicated station objective total on L_Station"),
			FString::Printf(TEXT("objectives=%d/%d"), SectorState ? SectorState->GetObjectivesCompleted() : -1,
				SectorState ? SectorState->GetObjectivesTotal() : -1));
		Check(ExpectedObjectives > 0 && ObjectiveActors == ExpectedObjectives
			&& ObjectiveIds.Num() == ObjectiveActors && bObjectiveActorsValid,
			TEXT("client sees every replicated station objective actor on L_Station"),
			FString::Printf(TEXT("actors=%d expected=%d uniqueIds=%d valid=%d"), ObjectiveActors,
				ExpectedObjectives, ObjectiveIds.Num(), bObjectiveActorsValid ? 1 : 0));
		Check(PC && PC->GetSectorSelectedStationIndex() == 1,
			TEXT("client controller keeps the corporate station on L_Station"),
			FString::Printf(TEXT("index=%d"), PC ? PC->GetSectorSelectedStationIndex() : -1));
		ClientStage = 2;
		AckStage(2);
		return;
	}

	if (ClientStage == 2)
	{
		const FName TargetObjectiveId = HostTest->GetClientObjectiveId();
		ASRStationObjective* Objective = nullptr;
		for (TActorIterator<ASRStationObjective> It(World); It; ++It)
		{
			if (IsValid(*It) && It->GetObjectiveId() == TargetObjectiveId)
			{
				Objective = *It;
				break;
			}
		}
		ASRMarineCharacter* Marine = Cast<ASRMarineCharacter>(LocalPC->GetPawn());
		if (!Objective || !Marine)
		{
			return;
		}
		if (!bClientObjectiveSent)
		{
			Marine->RefreshStationInteraction();
			Marine->Server_InteractStationObjective();
			bClientObjectiveSent = true;
			LogStep(TEXT("client objective request"),
				FString::Printf(TEXT("objective=%s pawn=%s"), *TargetObjectiveId.ToString(), *Marine->GetName()));
			return;
		}
		const int32 Completed = SectorState ? SectorState->GetObjectivesCompleted() : -1;
		const int32 Total = SectorState ? SectorState->GetObjectivesTotal() : -1;
		if ((!Objective->IsCompleted() || Completed != 1) && MapTime < NetSectorClientMapTimeoutSeconds - 5.0f)
		{
			return;
		}
		Check(MapName == TEXT("L_Station") && Objective->IsCompleted() && Completed == 1,
			TEXT("client completes a room objective and sees its completion"),
			FString::Printf(TEXT("map=%s objective=%s completed=%d count=%d/%d"), *MapName,
				*TargetObjectiveId.ToString(), Objective->IsCompleted() ? 1 : 0, Completed, Total));
		ClientStage = 3;
		AckStage(3);
		return;
	}

	Check(MapName == TEXT("L_Sector"), TEXT("client returns to L_Sector after mission travel"), MapName);
	Check(PC && LocalPC->GetPawn() != nullptr, TEXT("client keeps a local controller and pawn after returning"),
		FString::Printf(TEXT("pc=%s pawn=%s"), LocalPC ? *LocalPC->GetName() : TEXT("none"),
			LocalPC->GetPawn() ? *LocalPC->GetPawn()->GetName() : TEXT("none")));
	Check(SectorState && SectorState->GetQuestStatus() == ESRSectorQuestStatus::Completed
		&& SectorState->GetSelectedStationIndex() == 1
		&& SectorState->GetObjectivesTotal() > 0
		&& SectorState->GetObjectivesCompleted() == SectorState->GetObjectivesTotal()
		&& SectorState->GetLastMissionSummary().Contains(TEXT("Objectives")),
		TEXT("client sees the completed mission and objectives on return"),
		FString::Printf(TEXT("status=%s index=%d objectives=%d/%d summary=%s"),
			SectorState ? SRSector::GetQuestStatusLabel(SectorState->GetQuestStatus()) : TEXT("none"),
			SectorState ? SectorState->GetSelectedStationIndex() : -1,
			SectorState ? SectorState->GetObjectivesCompleted() : -1,
			SectorState ? SectorState->GetObjectivesTotal() : -1,
			SectorState ? *SectorState->GetLastMissionSummary() : TEXT("")));
	Check(PC && PC->GetSectorSelectedStationIndex() == 1 && !PC->IsLoadoutScreenOpen(),
		TEXT("client controller returns to sector select with the corporate station and no loadout screen"),
		FString::Printf(TEXT("index=%d loadoutOpen=%d"), PC ? PC->GetSectorSelectedStationIndex() : -1,
			PC && PC->IsLoadoutScreenOpen() ? 1 : 0));
	ClientStage = 4;
	AckStage(4);
	if (Failures > 0)
	{
		Finish();
		return;
	}
	ExitDelay = NetSectorClientExitDelaySeconds;
}
