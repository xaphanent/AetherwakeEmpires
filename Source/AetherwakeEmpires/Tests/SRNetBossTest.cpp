#include "Tests/SRNetBossTest.h"

#include "AI/SRAlienWaveSpawner.h"
#include "AI/SRDifficulty.h"
#include "AI/SRUtilityBrainComponent.h"
#include "AetherwakeEmpires.h"
#include "Components/CapsuleComponent.h"
#include "Engine/DamageEvents.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Game/SRGameMode.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "Kismet/GameplayStatics.h"
#include "Kismet/KismetSystemLibrary.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Net/UnrealNetwork.h"
#include "Player/SRMarineCharacter.h"
#include "Tests/SRNetTestSwitch.h"

namespace
{
	constexpr float NetBossHostTimeoutSeconds = 180.0f;
	constexpr float NetBossClientTimeoutSeconds = 150.0f;
	constexpr float NetBossClientReadyTimeoutSeconds = 60.0f;
	constexpr float NetBossStageAckTimeoutSeconds = 8.0f;
	constexpr float NetBossCleanupDelaySeconds = 0.75f;
	constexpr float NetBossShockwaveWarningSeconds = 8.0f;
	constexpr int32 NetBossWaveOneBaseCount = 5;
	constexpr int32 NetBossMaxClients = 2;
}

ASRNetBossClientRelay::ASRNetBossClientRelay()
{
	PrimaryActorTick.bCanEverTick = false;
	bReplicates = true;
	bAlwaysRelevant = false;
	bOnlyRelevantToOwner = true;
	SetReplicates(true);
}

void ASRNetBossClientRelay::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);
	DOREPLIFETIME(ASRNetBossClientRelay, ClientSlot);
}

void ASRNetBossClientRelay::Init(ASRNetBossTest* InHostTest, int32 InClientSlot)
{
	HostTest = InHostTest;
	ClientSlot = InClientSlot;
}

void ASRNetBossClientRelay::ServerClientReady_Implementation()
{
	if (HostTest)
	{
		HostTest->ServerClientReady(ClientSlot);
	}
}

void ASRNetBossClientRelay::ServerStageAcked_Implementation(int32 Stage)
{
	if (HostTest)
	{
		HostTest->ServerStageAcked(Stage, ClientSlot);
	}
}

ASRNetBossTest::ASRNetBossTest()
{
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.TickInterval = 0.0f;
	bReplicates = true;
	bAlwaysRelevant = true;
	SetReplicates(true);
	RequiredClientCount = FParse::Param(FCommandLine::Get(), TEXT("SRNetBossTwoClientTest")) ? 2 : 1;
}

void ASRNetBossTest::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);
	DOREPLIFETIME(ASRNetBossTest, ClientReadyMask);
	DOREPLIFETIME(ASRNetBossTest, PublishedStage);
	DOREPLIFETIME(ASRNetBossTest, PublishedWaveEnemyCount);
	DOREPLIFETIME(ASRNetBossTest, PublishedPlayerCount);
	DOREPLIFETIME(ASRNetBossTest, PublishedTrooperMaxHealth);
	DOREPLIFETIME(ASRNetBossTest, PublishedDroneMaxHealth);
	DOREPLIFETIME(ASRNetBossTest, PublishedBossMaxHealth);
}

void ASRNetBossTest::LogStep(const FString& Step, const FString& Detail)
{
	const FString Line = FString::Printf(TEXT("STEP  %5.2fs  %-24s %s"), TotalTime, *Step, *Detail);
	Results.Add(Line);
	UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[NetBossHost] %s"), *Line);
}

void ASRNetBossTest::Check(bool bCondition, const FString& Step, const FString& Detail)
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
		UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[NetBossHost] %s"), *Line);
	}
	else
	{
		UE_LOG(LogAetherwakeEmpires, Error, TEXT("[NetBossHost] %s"), *Line);
	}
}

void ASRNetBossTest::WriteReport()
{
	if (bReportWritten)
	{
		return;
	}
	bReportWritten = true;
	TArray<FString> Lines;
	Lines.Add(SRBuildMarker());
	Lines.Append(Results);
	const FString Summary = FString::Printf(TEXT("RESULT: %s (%d checks, %d failed)"),
		Failures == 0 ? TEXT("PASS") : TEXT("FAIL"), Checks, Failures);
	Lines.Add(Summary);
	UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[NetBossHost] %s"), *Summary);
	const FString Path = FPaths::ProjectSavedDir() / TEXT("NetBossHostReport.txt");
	FFileHelper::SaveStringToFile(FString::Join(Lines, TEXT("\n")) + TEXT("\n"), *Path);
}

APlayerController* ASRNetBossTest::FindLocalController() const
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

int32 ASRNetBossTest::GetExpectedWaveOneCount() const
{
	return USRDifficultySettings::Get().GetCoopEnemyCount(NetBossWaveOneBaseCount, GetExpectedPlayerCount());
}

bool ASRNetBossTest::HasClientReady(int32 ClientIndex) const
{
	return ClientIndex >= 0 && ClientIndex < NetBossMaxClients && (ClientReadyMask & (1 << ClientIndex)) != 0;
}

void ASRNetBossTest::EnsureClientRelays()
{
	UWorld* World = GetWorld();
	if (!World || !HasAuthority())
	{
		return;
	}
	for (FConstPlayerControllerIterator It = World->GetPlayerControllerIterator(); It; ++It)
	{
		APlayerController* PC = It->Get();
		if (!PC || PC->IsLocalController())
		{
			continue;
		}
		bool bHasRelay = false;
		for (const ASRNetBossClientRelay* Relay : ClientRelays)
		{
			if (IsValid(Relay) && Relay->GetOwner() == PC)
			{
				bHasRelay = true;
				break;
			}
		}
		if (bHasRelay || ClientRelays.Num() >= RequiredClientCount)
		{
			continue;
		}
		FActorSpawnParameters SpawnParams;
		SpawnParams.Owner = PC;
		SpawnParams.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
		ASRNetBossClientRelay* Relay = World->SpawnActor<ASRNetBossClientRelay>(
			ASRNetBossClientRelay::StaticClass(), FTransform::Identity, SpawnParams);
		if (Relay)
		{
			Relay->Init(this, ClientRelays.Num());
			Relay->ForceNetUpdate();
			ClientRelays.Add(Relay);
		}
	}
}

bool ASRNetBossTest::AreAllClientsReady() const
{
	return (ClientReadyMask & ((1 << RequiredClientCount) - 1)) == ((1 << RequiredClientCount) - 1);
}

bool ASRNetBossTest::AllClientsAcked(int32 Stage) const
{
	for (int32 ClientIndex = 0; ClientIndex < RequiredClientCount; ++ClientIndex)
	{
		if (ClientAckStages[ClientIndex] < Stage)
		{
			return false;
		}
	}
	return RequiredClientCount > 0;
}

FString ASRNetBossTest::AckSummary() const
{
	TArray<FString> Parts;
	for (int32 ClientIndex = 0; ClientIndex < RequiredClientCount; ++ClientIndex)
	{
		Parts.Add(FString::FromInt(ClientAckStages[ClientIndex]));
	}
	return FString::Join(Parts, TEXT("/"));
}

float ASRNetBossTest::ExpectedScaledHealth(const ASREnemyCharacter* Enemy) const
{
	if (!Enemy)
	{
		return -1.0f;
	}
	const USRDifficultySettings& Settings = USRDifficultySettings::Get();
	const FSRDifficultyProfile Difficulty = Settings.GetProfile(Enemy->GetAppliedDifficulty());
	const FSRCoopScalingProfile Coop = Settings.GetCoopScaling(GetExpectedPlayerCount());
	const FSREnemyArchetypeProfile Archetype = ASREnemyCharacter::GetArchetypeProfile(Enemy->GetEnemyArchetype());
	return FMath::Max(1.0f, FMath::RoundToFloat(Archetype.Health * FMath::Max(0.1f, Difficulty.EnemyHealthMultiplier) * Coop.HealthMultiplier));
}

void ASRNetBossTest::HoldEnemyStill(ASREnemyCharacter* Enemy) const
{
	if (!Enemy)
	{
		return;
	}
	Enemy->DelayAttack(30.0f);
	Enemy->SetCombatTarget(nullptr);
	if (USRUtilityBrainComponent* Brain = Enemy->GetUtilityBrain())
	{
		Brain->bAutoEvaluate = false;
		Brain->bAutoFindPlayerMarines = false;
		Brain->SetComponentTickEnabled(false);
	}
}

void ASRNetBossTest::HoldLivingDronesStill() const
{
	if (UWorld* World = GetWorld())
	{
		for (TActorIterator<ASREnemyCharacter> It(World); It; ++It)
		{
			if (IsValid(*It) && It->GetEnemyArchetype() == ESREnemyArchetype::AlienDrone && It->IsAlive())
			{
				HoldEnemyStill(*It);
			}
		}
	}
}

int32 ASRNetBossTest::CountLivingDrones() const
{
	int32 Count = 0;
	if (UWorld* World = GetWorld())
	{
		for (TActorIterator<ASREnemyCharacter> It(World); It; ++It)
		{
			if (IsValid(*It) && It->GetEnemyArchetype() == ESREnemyArchetype::AlienDrone && It->IsAlive())
			{
				++Count;
			}
		}
	}
	return Count;
}

int32 ASRNetBossTest::CountSafeDrones(int32& OutTotal, int32& OutOverlap, int32& OutPath, int32& OutScaled) const
{
	OutTotal = 0;
	OutOverlap = 0;
	OutPath = 0;
	OutScaled = 0;
	UWorld* World = GetWorld();
	if (!World || !Boss)
	{
		return 0;
	}
	int32 Safe = 0;
	for (TActorIterator<ASREnemyCharacter> It(World); It; ++It)
	{
		ASREnemyCharacter* Add = *It;
		if (!IsValid(Add) || Add == Boss || Add->GetEnemyArchetype() != ESREnemyArchetype::AlienDrone || !Add->IsAlive())
		{
			continue;
		}
		++OutTotal;
		if (Add->GetAppliedCoopPlayers() == GetExpectedPlayerCount()
			&& FMath::IsNearlyEqual(Add->GetMaxHealth(), ExpectedScaledHealth(Add), 0.01f))
		{
			++OutScaled;
		}
		FCollisionQueryParams AddParams(SCENE_QUERY_STAT(SRNetBossAddSafe), false, Boss);
		for (TActorIterator<APawn> PawnIt(World); PawnIt; ++PawnIt)
		{
			AddParams.AddIgnoredActor(*PawnIt);
		}
		const UCapsuleComponent* AddCapsule = Add->GetCapsuleComponent();
		const float AddRadius = AddCapsule ? AddCapsule->GetScaledCapsuleRadius() : 42.0f;
		const float AddHalfHeight = AddCapsule ? AddCapsule->GetScaledCapsuleHalfHeight() : 96.0f;
		const bool bOverlapBlocked = World->OverlapBlockingTestByChannel(Add->GetActorLocation(),
			FQuat::Identity, ECC_Visibility, FCollisionShape::MakeCapsule(AddRadius, AddHalfHeight), AddParams);
		FHitResult PathHit;
		const bool bPathBlocked = World->LineTraceSingleByChannel(PathHit,
			Boss->GetActorLocation() + FVector(0.0f, 0.0f, 35.0f),
			Add->GetActorLocation() + FVector(0.0f, 0.0f, 35.0f), ECC_Visibility, AddParams);
		const float AddDistance = static_cast<float>(FVector::Dist2D(Add->GetActorLocation(), Boss->GetActorLocation()));
		if (!bOverlapBlocked && !bPathBlocked && AddDistance >= 150.0f)
		{
			++Safe;
		}
		if (bOverlapBlocked)
		{
			++OutOverlap;
		}
		if (bPathBlocked)
		{
			++OutPath;
		}
	}
	return Safe;
}

void ASRNetBossTest::ServerClientReady_Implementation(int32 ClientIndex)
{
	if (ClientIndex < 0 || ClientIndex >= RequiredClientCount || HasClientReady(ClientIndex))
	{
		return;
	}
	ClientReadyMask |= (1 << ClientIndex);
	ForceNetUpdate();
	LogStep(TEXT("client ready received"), FString::Printf(TEXT("client %d observer is ready"), ClientIndex + 1));
}

void ASRNetBossTest::ServerStageAcked_Implementation(int32 Stage, int32 ClientIndex)
{
	if (ClientIndex < 0 || ClientIndex >= RequiredClientCount || Stage <= ClientAckStages[ClientIndex])
	{
		return;
	}
	ClientAckStages[ClientIndex] = Stage;
	LogStep(TEXT("client stage ack"), FString::Printf(TEXT("client %d stage %d"), ClientIndex + 1, Stage));
}

void ASRNetBossTest::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	TotalTime += DeltaSeconds;
	StateTime += DeltaSeconds;
	if (bReportWritten)
	{
		return;
	}
	if (TotalTime > NetBossHostTimeoutSeconds)
	{
		Check(false, TEXT("host boss net check finishes in time"), FString::Printf(TEXT("timeout after %.1fs stage=%d"), TotalTime, State));
		WriteReport();
		return;
	}
	if (!bSimulatedLinkApplied)
	{
		if (APlayerController* LocalPC = FindLocalController())
		{
			bSimulatedLinkApplied = true;
			SRApplySimulatedLink(LocalPC, TEXT("SRHostLoss="), TEXT("SRHostLag="), TEXT("host link"),
				[this](const FString& Step, const FString& Detail) { LogStep(Step, Detail); });
		}
	}

	UWorld* World = GetWorld();
	ASRGameMode* GameMode = World ? Cast<ASRGameMode>(World->GetAuthGameMode()) : nullptr;
	switch (State)
	{
	case 0: // Wait for all player pawns and the ready signal from every client.
	{
		APlayerController* LocalPC = FindLocalController();
		TArray<ASRMarineCharacter*> RemoteMarines;
		if (World)
		{
			for (FConstPlayerControllerIterator It = World->GetPlayerControllerIterator(); It; ++It)
			{
				APlayerController* PC = It->Get();
				if (!PC || PC->IsLocalController())
				{
					continue;
				}
				ASRMarineCharacter* Marine = Cast<ASRMarineCharacter>(PC->GetPawn());
				if (IsValid(Marine) && Marine->IsAlive())
				{
					RemoteMarines.Add(Marine);
				}
			}
		}
		EnsureClientRelays();
		HostMarine = LocalPC ? Cast<ASRMarineCharacter>(LocalPC->GetPawn()) : nullptr;
		if (!HostMarine || RemoteMarines.Num() < RequiredClientCount || !AreAllClientsReady())
		{
			break;
		}
		if (!bLoggedPlayers)
		{
			bLoggedPlayers = true;
			LogStep(TEXT("players ready"), FString::Printf(TEXT("players=%d hostMarine=%s remoteMarines=%d"),
				GetExpectedPlayerCount(), *HostMarine->GetName(), RemoteMarines.Num()));
		}
		State = 1;
		StateTime = 0.0f;
		break;
	}
	case 1: // Spawn the first encounter wave with two players connected.
	{
		if (!GameMode || !HostMarine)
		{
			break;
		}
		if (!bWaveSpawned)
		{
			Spawner = GameMode->StartAlienEncounter(HostMarine);
			if (!Spawner)
			{
				Check(false, TEXT("host starts the Robot Alien encounter"), TEXT("no encounter spawner"));
				WriteReport();
				return;
			}
			const int32 ExpectedWaveCount = GetExpectedWaveOneCount();
			const int32 GameModeScaled = GameMode->GetScaledEnemyCount(NetBossWaveOneBaseCount);
			const int32 SpawnerScaled = Spawner->GetScaledWaveEnemyCount(0);
			int32 WaveCount = 0;
			int32 ScaledCount = 0;
			float TrooperMax = 0.0f;
			float DroneMax = 0.0f;
			for (TActorIterator<ASREnemyCharacter> It(World); It; ++It)
			{
				ASREnemyCharacter* Enemy = *It;
				if (!IsValid(Enemy) || !Enemy->IsAlive() || Enemy->GetEncounterSpawner() != Spawner)
				{
					continue;
				}
				++WaveCount;
				const float Expected = ExpectedScaledHealth(Enemy);
				if (Enemy->GetAppliedCoopPlayers() == GetExpectedPlayerCount() && FMath::IsNearlyEqual(Enemy->GetMaxHealth(), Expected, 0.01f))
				{
					++ScaledCount;
				}
				if (Enemy->GetEnemyArchetype() == ESREnemyArchetype::AlienTrooper)
				{
					TrooperMax = Expected;
				}
				else if (Enemy->GetEnemyArchetype() == ESREnemyArchetype::AlienDrone)
				{
					DroneMax = Expected;
				}
			}
			const bool bWaveStateOk = Spawner->GetEncounterState() == ESRAlienEncounterState::InWave
				&& Spawner->GetCurrentWaveNumber() == 1 && Spawner->GetTotalWaves() == 3;
			const bool bCountOk = bWaveStateOk && GameModeScaled == ExpectedWaveCount && SpawnerScaled == ExpectedWaveCount
				&& WaveCount == ExpectedWaveCount && Spawner->GetRemainingEnemies() == ExpectedWaveCount;
			Check(bCountOk, FString::Printf(TEXT("host %d-player co-op scaling gives wave 1 %d enemies"), GetExpectedPlayerCount(), ExpectedWaveCount),
				FString::Printf(TEXT("state=%s wave=%d/3 base 5, expected=%d, gameMode=%d, spawner=%d, spawned=%d, remaining=%d"),
					*UEnum::GetValueAsString(Spawner->GetEncounterState()), Spawner->GetCurrentWaveNumber(),
					ExpectedWaveCount, GameModeScaled, SpawnerScaled, WaveCount, Spawner->GetRemainingEnemies()));
			Check(WaveCount > 0 && ScaledCount == WaveCount && TrooperMax > 0.0f && DroneMax > 0.0f,
				FString::Printf(TEXT("host wave enemies use %d-player co-op health"), GetExpectedPlayerCount()),
				FString::Printf(TEXT("scaled=%d/%d trooperMax=%.0f droneMax=%.0f"), ScaledCount, WaveCount, TrooperMax, DroneMax));
			PublishedWaveEnemyCount = WaveCount;
			PublishedPlayerCount = GetExpectedPlayerCount();
			PublishedTrooperMaxHealth = TrooperMax;
			PublishedDroneMaxHealth = DroneMax;
			PublishedStage = 1;
			bWaveSpawned = true;
			StateTime = 0.0f;
			ForceNetUpdate();
			LogStep(TEXT("wave 1 spawned"), FString::Printf(TEXT("count=%d scaled=%d"), WaveCount, ScaledCount));
			break;
		}
		if (!AllClientsAcked(1) && StateTime <= NetBossStageAckTimeoutSeconds)
		{
			break;
		}
		Check(AllClientsAcked(1), FString::Printf(TEXT("clients observe the %d-player scaled encounter wave"), GetExpectedPlayerCount()),
			FString::Printf(TEXT("acks=%s waited=%.2fs"), *AckSummary(), StateTime));
		// Remove the wave before the boss stage so the Drone count is only boss adds.
		int32 Removed = 0;
		for (TActorIterator<ASREnemyCharacter> It(World); It; ++It)
		{
			if (IsValid(*It) && It->GetEncounterSpawner() == Spawner)
			{
				It->Destroy();
				++Removed;
			}
		}
		if (Spawner)
		{
			Spawner->Destroy();
			Spawner = nullptr;
		}
		LogStep(TEXT("wave 1 cleaned up"), FString::Printf(TEXT("removed=%d"), Removed));
		State = 2;
		StateTime = 0.0f;
		break;
	}
	case 2: // Spawn the boss, check Phase1 scaling and ability locks, then wait for the client.
	{
		if (!GameMode || !HostMarine)
		{
			break;
		}
		if (!bBossSpawned)
		{
			if (StateTime < NetBossCleanupDelaySeconds)
			{
				break;
			}
			Boss = GameMode->SpawnEnemyOfArchetypeNear(HostMarine, ESREnemyArchetype::AlienBoss, 0.0f, 30.0f);
			if (!Boss)
			{
				Check(false, TEXT("host spawns a real AlienBoss"), TEXT("spawn failed near the host Marine"));
				WriteReport();
				return;
			}
			HoldEnemyStill(Boss);
			const float ExpectedBossMax = ExpectedScaledHealth(Boss);
			PublishedBossMaxHealth = ExpectedBossMax;
			const bool bPhase1Ok = Boss->GetEnemyArchetype() == ESREnemyArchetype::AlienBoss
				&& Boss->GetBossPhase() == ESRBossPhase::Phase1
				&& Boss->GetAppliedCoopPlayers() == GetExpectedPlayerCount()
				&& FMath::IsNearlyEqual(Boss->GetMaxHealth(), ExpectedBossMax, 0.01f);
			Check(bPhase1Ok, FString::Printf(TEXT("host boss spawns in Phase1 with %d-player co-op health"), GetExpectedPlayerCount()),
				FString::Printf(TEXT("archetype=%d phase=%s players=%d maxHealth=%.0f expected=%.0f"),
					static_cast<int32>(Boss->GetEnemyArchetype()), *UEnum::GetValueAsString(Boss->GetBossPhase()),
					Boss->GetAppliedCoopPlayers(), Boss->GetMaxHealth(), ExpectedBossMax));
			const bool bShockwaveP1 = Boss->TryUseBossAbility(ESRBossAbility::Shockwave, true);
			const bool bDeployP1 = Boss->TryUseBossAbility(ESRBossAbility::DeployDrones, true);
			const bool bVolleyP1 = Boss->TryUseBossAbility(ESRBossAbility::Volley, true);
			const int32 VolleyRemainingP1 = Boss->GetBossVolleyShotsRemaining();
			Check(!bShockwaveP1 && !bDeployP1 && bVolleyP1 && VolleyRemainingP1 == 3,
				TEXT("host boss Phase1 allows a three-shot Volley and blocks Shockwave and DeployDrones"),
				FString::Printf(TEXT("shockwave=%d deploy=%d volley=%d remaining=%d"),
					bShockwaveP1 ? 1 : 0, bDeployP1 ? 1 : 0, bVolleyP1 ? 1 : 0, VolleyRemainingP1));
			PublishedStage = 2;
			bBossSpawned = true;
			StateTime = 0.0f;
			ForceNetUpdate();
			LogStep(TEXT("boss spawned"), FString::Printf(TEXT("boss=%s at=%s maxHealth=%.0f"),
				*Boss->GetName(), *Boss->GetActorLocation().ToCompactString(), Boss->GetMaxHealth()));
			break;
		}
		if (!AllClientsAcked(2) && StateTime <= NetBossStageAckTimeoutSeconds)
		{
			break;
		}
		Check(AllClientsAcked(2), FString::Printf(TEXT("clients observe the %d-player scaled boss in Phase1"), GetExpectedPlayerCount()),
			FString::Printf(TEXT("acks=%s waited=%.2fs"), *AckSummary(), StateTime));
		State = 3;
		StateTime = 0.0f;
		break;
	}
	case 3: // Phase2: health transition, add spawn, safety and scaling.
	{
		if (!Boss)
		{
			break;
		}
		if (!bPhase2Triggered)
		{
			bPhase2Triggered = true;
			const float ArmorFactor = FMath::Max(0.05f, 1.0f - Boss->GetArmorDamageResistance());
			Boss->TakeDamage((Boss->GetMaxHealth() * 0.40f) / ArmorFactor, FDamageEvent(), nullptr, nullptr);
			HoldLivingDronesStill();
			const bool bPhase2 = Boss->GetBossPhase() == ESRBossPhase::Phase2;
			const int32 AddsAfterP2 = CountLivingDrones();
			int32 Total = 0;
			int32 Overlap = 0;
			int32 Path = 0;
			int32 Scaled = 0;
			const int32 Safe = CountSafeDrones(Total, Overlap, Path, Scaled);
			Check(bPhase2 && Boss->GetBossPhaseTransitionCount() == 1 && AddsAfterP2 == 2
				&& Total == AddsAfterP2 && Safe == AddsAfterP2 && Scaled == AddsAfterP2,
				FString::Printf(TEXT("host boss Phase2 spawns two safe Drone adds with %d-player health"), GetExpectedPlayerCount()),
				FString::Printf(TEXT("phase=%s transitions=%d adds=%d safe=%d/%d scaled=%d/%d overlap=%d path=%d"),
					*UEnum::GetValueAsString(Boss->GetBossPhase()), Boss->GetBossPhaseTransitionCount(),
					AddsAfterP2, Safe, Total, Scaled, Total, Overlap, Path));
			PublishedStage = 3;
			StateTime = 0.0f;
			ForceNetUpdate();
			LogStep(TEXT("boss Phase2"), FString::Printf(TEXT("phase=%s adds=%d safe=%d scaled=%d"),
				*UEnum::GetValueAsString(Boss->GetBossPhase()), AddsAfterP2, Safe, Scaled));
			break;
		}
		if (!AllClientsAcked(3) && StateTime <= NetBossStageAckTimeoutSeconds)
		{
			break;
		}
		Check(AllClientsAcked(3), TEXT("clients observe boss Phase2 and its two Drone adds"),
			FString::Printf(TEXT("acks=%s waited=%.2fs"), *AckSummary(), StateTime));
		State = 4;
		StateTime = 0.0f;
		break;
	}
	case 4: // Shockwave warning cue, then resolve it after the client sees the cue.
	{
		if (!Boss)
		{
			break;
		}
		if (!bShockwaveStarted)
		{
			bShockwaveStarted = true;
			Boss->BossShockwaveWarningTime = NetBossShockwaveWarningSeconds;
			const bool bUsed = Boss->TryUseBossAbility(ESRBossAbility::Shockwave, true);
			const bool bWarning = Boss->IsBossShockwaveWarningActive() && Boss->GetBossShockwaveWarningRemaining() > 0.0f
				&& Boss->GetActiveBossAbility() == ESRBossAbility::Shockwave;
			Check(bUsed && bWarning, TEXT("host boss Shockwave starts with a warning cue before damage"),
				FString::Printf(TEXT("used=%d warning=%d for %.2fs remaining=%.2fs"),
					bUsed ? 1 : 0, bWarning ? 1 : 0, Boss->GetBossShockwaveWarningTime(), Boss->GetBossShockwaveWarningRemaining()));
			PublishedStage = 4;
			StateTime = 0.0f;
			ForceNetUpdate();
			LogStep(TEXT("shockwave warning"), FString::Printf(TEXT("remaining=%.2fs"), Boss->GetBossShockwaveWarningRemaining()));
			break;
		}
		if (!AllClientsAcked(4) && StateTime <= NetBossStageAckTimeoutSeconds)
		{
			break;
		}
		Check(AllClientsAcked(4) && Boss->IsBossShockwaveWarningActive(),
			TEXT("clients observe the Shockwave warning cue before impact"),
			FString::Printf(TEXT("acks=%s active=%d remaining=%.2fs waited=%.2fs"),
				*AckSummary(), Boss->IsBossShockwaveWarningActive() ? 1 : 0, Boss->GetBossShockwaveWarningRemaining(), StateTime));
		const bool bResolved = Boss->CompleteBossShockwaveWarning();
		Check(bResolved && !Boss->IsBossShockwaveWarningActive() && Boss->GetActiveBossAbility() == ESRBossAbility::None,
			TEXT("host Shockwave warning resolves when it is completed"),
			FString::Printf(TEXT("resolved=%d active=%d ability=%s"),
				bResolved ? 1 : 0, Boss->IsBossShockwaveWarningActive() ? 1 : 0, *UEnum::GetValueAsString(Boss->GetActiveBossAbility())));
		State = 5;
		StateTime = 0.0f;
		break;
	}
	case 5: // DeployDrones in Phase2 adds two more safe, scaled Drones.
	{
		if (!Boss)
		{
			break;
		}
		if (!bDeployDone)
		{
			const int32 AddsBefore = CountLivingDrones();
			const bool bDeploy = Boss->TryUseBossAbility(ESRBossAbility::DeployDrones, true);
			HoldLivingDronesStill();
			const int32 AddsAfter = CountLivingDrones();
			int32 Total = 0;
			int32 Overlap = 0;
			int32 Path = 0;
			int32 Scaled = 0;
			const int32 Safe = CountSafeDrones(Total, Overlap, Path, Scaled);
			Check(bDeploy && AddsAfter == AddsBefore + 2 && Total == AddsAfter && Safe == AddsAfter && Scaled == AddsAfter,
				TEXT("host Phase2 DeployDrones adds two more safe Drone adds"),
				FString::Printf(TEXT("deploy=%d adds %d->%d safe=%d/%d scaled=%d/%d overlap=%d path=%d summoned=%d"),
					bDeploy ? 1 : 0, AddsBefore, AddsAfter, Safe, Total, Scaled, Total, Overlap, Path, Boss->GetBossSummonedCount()));
			PublishedStage = 5;
			bDeployDone = true;
			StateTime = 0.0f;
			ForceNetUpdate();
			LogStep(TEXT("deploy drones"), FString::Printf(TEXT("adds=%d safe=%d scaled=%d"), AddsAfter, Safe, Scaled));
			break;
		}
		if (!AllClientsAcked(5) && StateTime <= NetBossStageAckTimeoutSeconds)
		{
			break;
		}
		Check(AllClientsAcked(5), TEXT("clients observe the Shockwave end and four Drone adds"),
			FString::Printf(TEXT("acks=%s waited=%.2fs"), *AckSummary(), StateTime));
		State = 6;
		StateTime = 0.0f;
		break;
	}
	case 6: // Phase3: three more adds, 7 total, four-shot Volley, all add spots safe.
	{
		if (!Boss)
		{
			break;
		}
		if (!bPhase3Triggered)
		{
			bPhase3Triggered = true;
			const int32 AddsBeforeP3 = CountLivingDrones();
			const float ArmorFactor = FMath::Max(0.05f, 1.0f - Boss->GetArmorDamageResistance());
			Boss->TakeDamage((Boss->GetMaxHealth() * 0.35f) / ArmorFactor, FDamageEvent(), nullptr, nullptr);
			HoldLivingDronesStill();
			const bool bPhase3 = Boss->GetBossPhase() == ESRBossPhase::Phase3;
			const int32 AddsAfterP3 = CountLivingDrones();
			int32 Total = 0;
			int32 Overlap = 0;
			int32 Path = 0;
			int32 Scaled = 0;
			const int32 Safe = CountSafeDrones(Total, Overlap, Path, Scaled);
			const bool bVolley = Boss->TryUseBossAbility(ESRBossAbility::Volley, true);
			const int32 VolleyRemaining = Boss->GetBossVolleyShotsRemaining();
			Check(bPhase3 && Boss->GetBossPhaseTransitionCount() == 2 && AddsAfterP3 == AddsBeforeP3 + 3
				&& AddsAfterP3 == 7 && Total == AddsAfterP3 && Safe == AddsAfterP3 && Scaled == AddsAfterP3
				&& bVolley && VolleyRemaining == 4,
				TEXT("host boss Phase3 raises Volley to four shots and spawns three safe Drone adds"),
				FString::Printf(TEXT("phase=%s transitions=%d volley=%d remaining=%d adds %d->%d safe=%d/%d scaled=%d/%d overlap=%d path=%d summoned=%d"),
					*UEnum::GetValueAsString(Boss->GetBossPhase()), Boss->GetBossPhaseTransitionCount(),
					bVolley ? 1 : 0, VolleyRemaining, AddsBeforeP3, AddsAfterP3, Safe, Total, Scaled, Total,
					Overlap, Path, Boss->GetBossSummonedCount()));
			PublishedStage = 6;
			StateTime = 0.0f;
			ForceNetUpdate();
			LogStep(TEXT("boss Phase3"), FString::Printf(TEXT("phase=%s adds=%d safe=%d volleyRemaining=%d"),
				*UEnum::GetValueAsString(Boss->GetBossPhase()), AddsAfterP3, Safe, VolleyRemaining));
			break;
		}
		if (!AllClientsAcked(6) && StateTime <= NetBossStageAckTimeoutSeconds)
		{
			break;
		}
		Check(AllClientsAcked(6), TEXT("clients observe boss Phase3 and its seven Drone adds"),
			FString::Printf(TEXT("acks=%s waited=%.2fs"), *AckSummary(), StateTime));
		State = 7;
		StateTime = 0.0f;
		break;
	}
	case 7: // Boss death clears every summoned Drone add.
	{
		if (!Boss)
		{
			break;
		}
		if (!bDeathTriggered)
		{
			bDeathTriggered = true;
			const float ArmorFactor = FMath::Max(0.05f, 1.0f - Boss->GetArmorDamageResistance());
			const int32 AddsBeforeDeath = CountLivingDrones();
			Boss->TakeDamage((Boss->GetMaxHealth() + 1000.0f) / ArmorFactor, FDamageEvent(), nullptr, nullptr);
			const int32 AddsAfterDeath = CountLivingDrones();
			Check(!Boss->IsAlive() && Boss->GetBossPhase() == ESRBossPhase::None && AddsBeforeDeath == 7 && AddsAfterDeath == 0,
				TEXT("host boss death clears its seven Drone adds"),
				FString::Printf(TEXT("bossAlive=%d phase=%s adds %d->%d"),
					Boss->IsAlive() ? 1 : 0, *UEnum::GetValueAsString(Boss->GetBossPhase()), AddsBeforeDeath, AddsAfterDeath));
			PublishedStage = 7;
			StateTime = 0.0f;
			ForceNetUpdate();
			LogStep(TEXT("boss killed"), FString::Printf(TEXT("addsAlive=%d"), AddsAfterDeath));
			break;
		}
		if (!AllClientsAcked(7) && StateTime <= NetBossStageAckTimeoutSeconds)
		{
			break;
		}
		Check(AllClientsAcked(7), TEXT("clients observe boss death and cleared Drone adds"),
			FString::Printf(TEXT("acks=%s waited=%.2fs"), *AckSummary(), StateTime));
		PublishedStage = 8;
		State = 8;
		StateTime = 0.0f;
		ForceNetUpdate();
		break;
	}
	case 8: // Give clients time to see the final acknowledgement and finish their reports.
	{
		if (StateTime >= 1.0f)
		{
			WriteReport();
		}
		break;
	}
	default:
		break;
	}
}

ASRNetBossObserver::ASRNetBossObserver()
{
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.TickInterval = 0.0f;
	FParse::Value(FCommandLine::Get(), TEXT("SRNetBossClientId="), ClientId);
	ClientId = FMath::Max(0, ClientId);
	ClientSlot = 0;
}

void ASRNetBossObserver::LogStep(const FString& Step, const FString& Detail)
{
	const FString Line = FString::Printf(TEXT("STEP  %5.2fs  %-24s %s"), TotalTime, *Step, *Detail);
	Results.Add(Line);
	UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[NetBossObserve] %s"), *Line);
}

void ASRNetBossObserver::Check(bool bCondition, const FString& Step, const FString& Detail)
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
		UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[NetBossObserve] %s"), *Line);
	}
	else
	{
		UE_LOG(LogAetherwakeEmpires, Error, TEXT("[NetBossObserve] %s"), *Line);
	}
}

void ASRNetBossObserver::Finish()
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
	UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[NetBossObserve] %s"), *Summary);
	const FString ReportName = ClientId > 0
		? FString::Printf(TEXT("NetBossClient%dReport.txt"), ClientId)
		: FString(TEXT("NetBossClientReport.txt"));
	const FString Path = FPaths::ProjectSavedDir() / ReportName;
	FFileHelper::SaveStringToFile(FString::Join(Lines, TEXT("\n")) + TEXT("\n"), *Path);
	if (APlayerController* PC = UGameplayStatics::GetPlayerController(this, 0))
	{
		UKismetSystemLibrary::QuitGame(this, PC, EQuitPreference::Quit, false);
	}
}

void ASRNetBossObserver::AckStage(int32 Stage)
{
	AckedStage = Stage;
	PendingStage = 0;
	PendingTime = 0.0f;
	if (Relay)
	{
		Relay->ServerStageAcked(Stage);
	}
	LogStep(TEXT("stage acked"), FString::Printf(TEXT("client %d stage %d"), ClientId > 0 ? ClientId : ClientSlot + 1, Stage));
}

ASREnemyCharacter* ASRNetBossObserver::FindBoss()
{
	if (UWorld* World = GetWorld())
	{
		for (TActorIterator<ASREnemyCharacter> It(World); It; ++It)
		{
			if (IsValid(*It) && It->GetEnemyArchetype() == ESREnemyArchetype::AlienBoss)
			{
				Boss = *It;
				return Boss;
			}
		}
	}
	return nullptr;
}

bool ASRNetBossObserver::DroneAddsMatch(int32 ExpectedCount, int32& OutAlive, int32& OutScaled, int32& OutTotal) const
{
	OutAlive = 0;
	OutScaled = 0;
	OutTotal = 0;
	const float ExpectedHealth = HostTest ? HostTest->GetPublishedDroneMaxHealth() : -1.0f;
	if (UWorld* World = GetWorld())
	{
		for (TActorIterator<ASREnemyCharacter> It(World); It; ++It)
		{
			const ASREnemyCharacter* Add = *It;
			if (!IsValid(Add) || Add->GetEnemyArchetype() != ESREnemyArchetype::AlienDrone)
			{
				continue;
			}
			++OutTotal;
			if (!Add->IsAlive())
			{
				continue;
			}
			++OutAlive;
			if (ExpectedHealth > 0.0f && FMath::IsNearlyEqual(Add->GetMaxHealth(), ExpectedHealth, 0.01f))
			{
				++OutScaled;
			}
		}
	}
	return OutAlive == ExpectedCount && OutScaled == OutAlive;
}

void ASRNetBossObserver::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	if (bFinished)
	{
		return;
	}
	TotalTime += DeltaSeconds;

	if (!HostTest)
	{
		for (TActorIterator<ASRNetBossTest> It(GetWorld()); It; ++It)
		{
			HostTest = *It;
			break;
		}
	}
	if (!HostTest)
	{
		if (TotalTime > NetBossClientTimeoutSeconds)
		{
			Check(false, TEXT("client sees the replicated host boss test actor"), TEXT("timeout"));
			Finish();
		}
		return;
	}

	APlayerController* LocalPC = UGameplayStatics::GetPlayerController(this, 0);
	if (!LocalPC || !LocalPC->GetNetConnection())
	{
		if (TotalTime > NetBossClientReadyTimeoutSeconds)
		{
			Check(false, TEXT("client is connected before the boss test starts"), TEXT("no local controller or net connection"));
			Finish();
		}
		return;
	}
	if (!bSimulatedLinkApplied)
	{
		bSimulatedLinkApplied = true;
		SRApplySimulatedLink(LocalPC, TEXT("SRLoss="), TEXT("SRLag="), TEXT("client link"),
			[this](const FString& Step, const FString& Detail) { LogStep(Step, Detail); });
	}
	if (!Relay)
	{
		for (TActorIterator<ASRNetBossClientRelay> It(GetWorld()); It; ++It)
		{
			if (It->GetOwner() == LocalPC)
			{
				Relay = *It;
				ClientSlot = Relay->GetClientSlot();
				break;
			}
		}
		if (!Relay)
		{
			if (TotalTime > NetBossClientReadyTimeoutSeconds)
			{
				Check(false, TEXT("client receives its relay actor"), TEXT("no owned relay actor"));
				Finish();
			}
			return;
		}
	}

	if (!bSentReady)
	{
		bSentReady = true;
		LogStep(TEXT("client ready"), FString::Printf(TEXT("controller=%s hostTest=%s clientId=%d slot=%d"),
			*LocalPC->GetName(), *HostTest->GetName(), ClientId, ClientSlot));
		return;
	}

	if (!HostTest->HasClientReady(ClientSlot))
	{
		ReadySendRetryTime -= DeltaSeconds;
		if (ReadySendRetryTime <= 0.0f)
		{
			ReadySendRetryTime = 0.5f;
			Relay->ServerClientReady();
			LogStep(TEXT("client ready sent"), TEXT("waiting for host confirmation"));
		}
		return;
	}

	if (TotalTime > NetBossClientTimeoutSeconds)
	{
		Check(false, TEXT("client boss net check finishes in time"), FString::Printf(TEXT("timeout after %.1fs stage=%d"), TotalTime, AckedStage));
		Finish();
		return;
	}

	const int32 HostStage = HostTest->GetPublishedStage();
	if (HostStage > AckedStage && HostStage <= 7)
	{
		if (PendingStage != HostStage)
		{
			PendingStage = HostStage;
			PendingTime = 0.0f;
			LogStep(TEXT("stage seen"), FString::Printf(TEXT("stage %d"), HostStage));
		}
		else
		{
			PendingTime += DeltaSeconds;
		}

		switch (PendingStage)
		{
		case 1: // Scaled first encounter wave.
		{
			const int32 PlayerCount = HostTest->GetPublishedPlayerCount();
			const int32 ExpectedCount = HostTest->GetPublishedWaveEnemyCount();
			const float TrooperMax = HostTest->GetPublishedTrooperMaxHealth();
			const float DroneMax = HostTest->GetPublishedDroneMaxHealth();
			int32 Count = 0;
			int32 Scaled = 0;
			if (UWorld* World = GetWorld())
			{
				for (TActorIterator<ASREnemyCharacter> It(World); It; ++It)
				{
					const ASREnemyCharacter* Enemy = *It;
					if (!IsValid(Enemy) || !Enemy->IsAlive())
					{
						continue;
					}
					++Count;
					const ESREnemyArchetype Archetype = Enemy->GetEnemyArchetype();
					const float Expected = Archetype == ESREnemyArchetype::AlienTrooper ? TrooperMax
						: (Archetype == ESREnemyArchetype::AlienDrone ? DroneMax : -1.0f);
					if (Expected > 0.0f && FMath::IsNearlyEqual(Enemy->GetMaxHealth(), Expected, 0.01f))
					{
						++Scaled;
					}
				}
			}
			const ASRAlienWaveSpawner* Spawner = nullptr;
			if (UWorld* World = GetWorld())
			{
				for (TActorIterator<ASRAlienWaveSpawner> It(World); It; ++It)
				{
					Spawner = *It;
					break;
				}
			}
			const bool bCountOk = PlayerCount > 0
				&& ExpectedCount == USRDifficultySettings::Get().GetCoopEnemyCount(NetBossWaveOneBaseCount, PlayerCount)
				&& Count == ExpectedCount;
			const bool bScaledOk = Count > 0 && Scaled == Count;
			const bool bStateOk = Spawner && Spawner->GetEncounterState() == ESRAlienEncounterState::InWave
				&& Spawner->GetCurrentWaveNumber() == 1 && Spawner->GetTotalWaves() == 3
				&& Spawner->GetRemainingEnemies() == ExpectedCount;
			if (!(bCountOk && bScaledOk && bStateOk) && PendingTime < NetBossStageAckTimeoutSeconds)
			{
				break;
			}
			Check(bCountOk, FString::Printf(TEXT("client sees the %d-player scaled wave enemy count"), PlayerCount),
				FString::Printf(TEXT("count=%d expected=%d"), Count, ExpectedCount));
			Check(bScaledOk, FString::Printf(TEXT("client sees %d-player scaled health on wave enemies"), PlayerCount),
				FString::Printf(TEXT("scaled=%d/%d trooperMax=%.0f droneMax=%.0f"), Scaled, Count, TrooperMax, DroneMax));
			Check(bStateOk, TEXT("client sees the replicated encounter wave state"),
				FString::Printf(TEXT("seen=%d state=%s wave=%d/%d remaining=%d expected=%d"),
					Spawner ? 1 : 0, Spawner ? *UEnum::GetValueAsString(Spawner->GetEncounterState()) : TEXT("none"),
					Spawner ? Spawner->GetCurrentWaveNumber() : 0, Spawner ? Spawner->GetTotalWaves() : 0,
					Spawner ? Spawner->GetRemainingEnemies() : 0, ExpectedCount));
			AckStage(1);
			break;
		}
		case 2: // AlienBoss arrives in Phase1 with two-player health.
		{
			Boss = FindBoss();
			const float ExpectedBossMax = HostTest->GetPublishedBossMaxHealth();
			const bool bReady = Boss && Boss->IsAlive() && Boss->GetEnemyArchetype() == ESREnemyArchetype::AlienBoss
				&& Boss->GetBossPhase() == ESRBossPhase::Phase1
				&& FMath::IsNearlyEqual(Boss->GetMaxHealth(), ExpectedBossMax, 0.01f);
			if (!bReady && PendingTime < NetBossStageAckTimeoutSeconds)
			{
				break;
			}
			Check(bReady, FString::Printf(TEXT("client sees the %d-player scaled AlienBoss in Phase1"), HostTest->GetPublishedPlayerCount()),
				FString::Printf(TEXT("seen=%d alive=%d phase=%s maxHealth=%.0f expected=%.0f"),
					Boss ? 1 : 0, Boss && Boss->IsAlive() ? 1 : 0,
					Boss ? *UEnum::GetValueAsString(Boss->GetBossPhase()) : TEXT("none"),
					Boss ? Boss->GetMaxHealth() : 0.0f, ExpectedBossMax));
			AckStage(2);
			break;
		}
		case 3: // Phase2 and two Drone adds.
		{
			Boss = FindBoss();
			int32 Alive = 0;
			int32 Scaled = 0;
			int32 Total = 0;
			const bool bDrones = DroneAddsMatch(2, Alive, Scaled, Total);
			const bool bPhaseOk = Boss && Boss->GetBossPhase() == ESRBossPhase::Phase2;
			if (!(bPhaseOk && bDrones) && PendingTime < NetBossStageAckTimeoutSeconds)
			{
				break;
			}
			Check(bPhaseOk, TEXT("client sees the boss change to Phase2"),
				FString::Printf(TEXT("phase=%s"), Boss ? *UEnum::GetValueAsString(Boss->GetBossPhase()) : TEXT("none")));
			Check(bDrones, FString::Printf(TEXT("client sees the two Phase2 Drone adds with %d-player health"), HostTest->GetPublishedPlayerCount()),
				FString::Printf(TEXT("alive=%d scaled=%d/%d total=%d droneMax=%.0f"),
					Alive, Scaled, Alive, Total, HostTest->GetPublishedDroneMaxHealth()));
			AckStage(3);
			break;
		}
		case 4: // Replicated Shockwave warning cue.
		{
			Boss = FindBoss();
			const bool bWarning = Boss && Boss->IsBossShockwaveWarningActive() && Boss->GetBossShockwaveWarningRemaining() > 0.0f;
			if (!bWarning && PendingTime < 5.0f)
			{
				break;
			}
			Check(bWarning, TEXT("client sees the boss Shockwave warning cue"),
				FString::Printf(TEXT("seen=%d active=%d remaining=%.2fs"),
					Boss ? 1 : 0, Boss && Boss->IsBossShockwaveWarningActive() ? 1 : 0,
					Boss ? Boss->GetBossShockwaveWarningRemaining() : 0.0f));
			AckStage(4);
			break;
		}
		case 5: // Warning ended and DeployDrones adds.
		{
			Boss = FindBoss();
			int32 Alive = 0;
			int32 Scaled = 0;
			int32 Total = 0;
			const bool bDrones = DroneAddsMatch(4, Alive, Scaled, Total);
			const bool bWarningEnded = Boss && !Boss->IsBossShockwaveWarningActive();
			if (!(bWarningEnded && bDrones) && PendingTime < NetBossStageAckTimeoutSeconds)
			{
				break;
			}
			Check(bWarningEnded, TEXT("client sees the Shockwave warning end after the host resolves it"),
				FString::Printf(TEXT("active=%d remaining=%.2fs"),
					Boss && Boss->IsBossShockwaveWarningActive() ? 1 : 0,
					Boss ? Boss->GetBossShockwaveWarningRemaining() : 0.0f));
			Check(bDrones, TEXT("client sees the Phase2 DeployDrones adds replicated"),
				FString::Printf(TEXT("alive=%d scaled=%d/%d total=%d droneMax=%.0f"),
					Alive, Scaled, Alive, Total, HostTest->GetPublishedDroneMaxHealth()));
			AckStage(5);
			break;
		}
		case 6: // Phase3 and seven living Drone adds.
		{
			Boss = FindBoss();
			int32 Alive = 0;
			int32 Scaled = 0;
			int32 Total = 0;
			const bool bDrones = DroneAddsMatch(7, Alive, Scaled, Total);
			const bool bPhaseOk = Boss && Boss->GetBossPhase() == ESRBossPhase::Phase3;
			if (!(bPhaseOk && bDrones) && PendingTime < NetBossStageAckTimeoutSeconds)
			{
				break;
			}
			Check(bPhaseOk, TEXT("client sees the boss change to Phase3"),
				FString::Printf(TEXT("phase=%s"), Boss ? *UEnum::GetValueAsString(Boss->GetBossPhase()) : TEXT("none")));
			Check(bDrones, TEXT("client sees seven living Drone adds in Phase3"),
				FString::Printf(TEXT("alive=%d scaled=%d/%d total=%d droneMax=%.0f"),
					Alive, Scaled, Alive, Total, HostTest->GetPublishedDroneMaxHealth()));
			AckStage(6);
			break;
		}
		case 7: // Boss death and zero living Drone adds.
		{
			Boss = FindBoss();
			int32 Alive = 0;
			int32 Scaled = 0;
			int32 Total = 0;
			const bool bDrones = DroneAddsMatch(0, Alive, Scaled, Total);
			const bool bDead = Boss && !Boss->IsAlive() && Boss->GetHealth() <= 0.01f
				&& Boss->GetBossPhase() == ESRBossPhase::None;
			if (!(bDead && bDrones) && PendingTime < NetBossStageAckTimeoutSeconds)
			{
				break;
			}
			Check(bDead, TEXT("client sees the boss die and leave Phase None"),
				FString::Printf(TEXT("alive=%d health=%.1f phase=%s"),
					Boss && Boss->IsAlive() ? 1 : 0, Boss ? Boss->GetHealth() : -1.0f,
					Boss ? *UEnum::GetValueAsString(Boss->GetBossPhase()) : TEXT("none")));
			Check(bDrones, TEXT("client sees all Drone adds defeated when the boss dies"),
				FString::Printf(TEXT("alive=%d totalAdds=%d"), Alive, Total));
			AckStage(7);
			bFinalWait = true;
			FinalWaitTime = 0.0f;
			break;
		}
		default:
			break;
		}
	}

	if (bFinalWait)
	{
		FinalWaitTime += DeltaSeconds;
		if (HostTest->GetPublishedStage() >= 8 || FinalWaitTime >= 10.0f)
		{
			Finish();
		}
	}
}
