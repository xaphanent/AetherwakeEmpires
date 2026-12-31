#include "AI/SRAlienWaveSpawner.h"

#include "AI/SRDifficulty.h"
#include "AetherwakeEmpires.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Game/SRGameMode.h"
#include "GameFramework/PlayerController.h"
#include "Net/UnrealNetwork.h"
#include "Player/SRMarineCharacter.h"

namespace
{
	ASRMarineCharacter* GetControlledLivingMarine(APlayerController* PC)
	{
		if (!IsValid(PC))
		{
			return nullptr;
		}
		ASRMarineCharacter* Marine = Cast<ASRMarineCharacter>(PC->GetPawn());
		return IsValid(Marine) && Marine->IsAlive() ? Marine : nullptr;
	}
}

ASRAlienWaveSpawner::ASRAlienWaveSpawner()
{
	PrimaryActorTick.bCanEverTick = true;
	bReplicates = true;
	bAlwaysRelevant = true;
	Waves = MakeDefaultWaves();
}

void ASRAlienWaveSpawner::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);
	DOREPLIFETIME(ASRAlienWaveSpawner, EncounterState);
	DOREPLIFETIME(ASRAlienWaveSpawner, CurrentWaveIndex);
	DOREPLIFETIME(ASRAlienWaveSpawner, TotalWaves);
	DOREPLIFETIME(ASRAlienWaveSpawner, RemainingEnemies);
	DOREPLIFETIME(ASRAlienWaveSpawner, BossHealthFraction);
}

TArray<FSRAlienWave> ASRAlienWaveSpawner::MakeDefaultWaves()
{
	TArray<FSRAlienWave> Result;

	FSRAlienWave Contact;
	Contact.WaveName = TEXT("Contact");
	Contact.BaseEnemyCount = 5;
	Contact.EnemyArchetypes = {
		ESREnemyArchetype::AlienTrooper, ESREnemyArchetype::AlienDrone, ESREnemyArchetype::AlienTrooper,
		ESREnemyArchetype::AlienDrone, ESREnemyArchetype::AlienTrooper
	};
	Result.Add(Contact);

	FSRAlienWave Escort;
	Escort.WaveName = TEXT("Escort");
	Escort.BaseEnemyCount = 7;
	Escort.EnemyArchetypes = {
		ESREnemyArchetype::AlienMarksman, ESREnemyArchetype::AlienTrooper, ESREnemyArchetype::AlienDrone,
		ESREnemyArchetype::AlienHeavy, ESREnemyArchetype::AlienTrooper, ESREnemyArchetype::AlienDrone,
		ESREnemyArchetype::AlienMarksman
	};
	Result.Add(Escort);

	// Five base enemies: the AlienBoss plus four escorts. Scaling adds escorts only.
	FSRAlienWave Boss;
	Boss.WaveName = TEXT("Boss");
	Boss.BaseEnemyCount = 5;
	Boss.bBossWave = true;
	Boss.BossArchetype = ESREnemyArchetype::AlienBoss;
	Boss.EnemyArchetypes = {
		ESREnemyArchetype::AlienTrooper, ESREnemyArchetype::AlienDrone, ESREnemyArchetype::AlienMarksman,
		ESREnemyArchetype::AlienHeavy
	};
	Result.Add(Boss);
	return Result;
}

void ASRAlienWaveSpawner::BuildDefaultWavesIfEmpty()
{
	if (Waves.Num() == 0)
	{
		Waves = MakeDefaultWaves();
	}
	TotalWaves = Waves.Num();
}

void ASRAlienWaveSpawner::OnRep_EncounterState()
{
	UE_LOG(LogAetherwakeEmpires, Log, TEXT("[AlienEncounter] %s replicated state %s wave %d / %d."),
		*GetName(), *UEnum::GetValueAsString(EncounterState), CurrentWaveIndex + 1, TotalWaves);
}

bool ASRAlienWaveSpawner::IsEncounterActive() const
{
	return EncounterState == ESRAlienEncounterState::InWave || EncounterState == ESRAlienEncounterState::WaitingForWave;
}

bool ASRAlienWaveSpawner::IsBossWave() const
{
	return Waves.IsValidIndex(CurrentWaveIndex) && Waves[CurrentWaveIndex].bBossWave;
}

bool ASRAlienWaveSpawner::IsBossActive() const
{
	return EncounterState == ESRAlienEncounterState::InWave && IsBossWave() && FindEncounterBoss() != nullptr;
}

FString ASRAlienWaveSpawner::GetCurrentWaveName() const
{
	return Waves.IsValidIndex(CurrentWaveIndex) ? Waves[CurrentWaveIndex].WaveName : FString();
}

int32 ASRAlienWaveSpawner::GetWaveEnemyCountForPlayers(int32 WaveIndex, int32 PlayerCount) const
{
	if (!Waves.IsValidIndex(WaveIndex))
	{
		return 0;
	}
	return USRDifficultySettings::Get().GetCoopEnemyCount(Waves[WaveIndex].BaseEnemyCount, PlayerCount);
}

int32 ASRAlienWaveSpawner::GetScaledWaveEnemyCount(int32 WaveIndex) const
{
	if (!Waves.IsValidIndex(WaveIndex))
	{
		return 0;
	}
	return GetWaveEnemyCountForPlayers(WaveIndex, GetScalingPlayerCount());
}

int32 ASRAlienWaveSpawner::GetScalingPlayerCount() const
{
	if (PlayerCountOverrideForTest > 0)
	{
		const int32 MaxPlayers = FMath::Max(1, USRDifficultySettings::Get().CoopMaxPlayers);
		return FMath::Clamp(PlayerCountOverrideForTest, 1, MaxPlayers);
	}
	if (const UWorld* World = GetWorld())
	{
		if (const ASRGameMode* GameMode = Cast<ASRGameMode>(World->GetAuthGameMode()))
		{
			return GameMode->CountConnectedPlayers();
		}
	}
	return 1;
}

TArray<ASRMarineCharacter*> ASRAlienWaveSpawner::GetLivingMarines(ASRMarineCharacter* Fallback) const
{
	TArray<ASRMarineCharacter*> Marines;
	if (const UWorld* World = GetWorld())
	{
		for (FConstPlayerControllerIterator It = World->GetPlayerControllerIterator(); It; ++It)
		{
			if (ASRMarineCharacter* Marine = GetControlledLivingMarine(It->Get()))
			{
				Marines.Add(Marine);
			}
		}
	}
	if (Marines.Num() == 0 && IsValid(Fallback))
	{
		APlayerController* FallbackPC = Cast<APlayerController>(Fallback->GetController());
		if (GetControlledLivingMarine(FallbackPC) == Fallback)
		{
			Marines.Add(Fallback);
		}
	}
	return Marines;
}

ASREnemyCharacter* ASRAlienWaveSpawner::FindEncounterBoss() const
{
	if (ASREnemyCharacter* Boss = BossEnemy.Get(); IsValid(Boss) && Boss->IsAlive())
	{
		return Boss;
	}
	return nullptr;
}

bool ASRAlienWaveSpawner::HasLivingMarines() const
{
	if (bNoLivingMarinesForTest)
	{
		return false;
	}
	if (const UWorld* World = GetWorld())
	{
		for (FConstPlayerControllerIterator It = World->GetPlayerControllerIterator(); It; ++It)
		{
			if (GetControlledLivingMarine(It->Get()))
			{
				return true;
			}
		}
	}
	return false;
}

int32 ASRAlienWaveSpawner::CountEncounterEnemies() const
{
	int32 Count = 0;
	if (const UWorld* World = GetWorld())
	{
		for (TActorIterator<ASREnemyCharacter> It(World); It; ++It)
		{
			if (IsValid(*It) && It->IsAlive() && It->GetEncounterSpawner() == this)
			{
				++Count;
			}
		}
	}
	return Count;
}

bool ASRAlienWaveSpawner::StartEncounter(ASRMarineCharacter* Starter)
{
	UWorld* World = GetWorld();
	if (!World || !HasAuthority())
	{
		return false;
	}
	if (IsEncounterActive())
	{
		return false;
	}
	BuildDefaultWavesIfEmpty();
	if (Waves.Num() == 0)
	{
		return false;
	}

	StarterMarine = Starter;
	BossEnemy = nullptr;
	BossHealthFraction = 0.0f;
	RemainingEnemies = 0;
	CurrentWaveIndex = 0;
	NextWaveTime = World->GetTimeSeconds();
	EncounterState = ESRAlienEncounterState::WaitingForWave;
	BeginWave(0);
	ForceNetUpdate();
	return EncounterState == ESRAlienEncounterState::InWave;
}

void ASRAlienWaveSpawner::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	if (!HasAuthority() || EncounterState == ESRAlienEncounterState::Inactive
		|| EncounterState == ESRAlienEncounterState::Cleared || EncounterState == ESRAlienEncounterState::Defeated)
	{
		return;
	}
	const UWorld* World = GetWorld();
	const float Now = World ? World->GetTimeSeconds() : 0.0f;
	if (!HasLivingMarines())
	{
		EncounterState = ESRAlienEncounterState::Defeated;
		ForceNetUpdate();
		UE_LOG(LogAetherwakeEmpires, Log,
			TEXT("[AlienEncounter] encounter defeated in wave %d: all Marines are down."), CurrentWaveIndex + 1);
		return;
	}
	if (EncounterState == ESRAlienEncounterState::InWave)
	{
		RefreshWaveStatus(Now);
	}
	if (EncounterState == ESRAlienEncounterState::WaitingForWave && Now >= NextWaveTime)
	{
		BeginWave(CurrentWaveIndex);
	}
}

void ASRAlienWaveSpawner::RefreshWaveStatus(float Now)
{
	const int32 Living = CountEncounterEnemies();
	if (Living != RemainingEnemies)
	{
		RemainingEnemies = Living;
		ForceNetUpdate();
	}

	if (ASREnemyCharacter* Boss = FindEncounterBoss())
	{
		const float Fraction = Boss->GetMaxHealth() > 0.0f
			? FMath::Clamp(Boss->GetHealth() / Boss->GetMaxHealth(), 0.0f, 1.0f) : 0.0f;
		if (!FMath::IsNearlyEqual(Fraction, BossHealthFraction, 0.001f))
		{
			BossHealthFraction = Fraction;
			ForceNetUpdate();
		}
	}
	else if (BossHealthFraction != 0.0f && IsBossWave())
	{
		BossHealthFraction = 0.0f;
		ForceNetUpdate();
	}

	if (RemainingEnemies > 0)
	{
		return;
	}

	const int32 CompletedWave = CurrentWaveIndex;
	if (CurrentWaveIndex + 1 < Waves.Num())
	{
		CurrentWaveIndex = CompletedWave + 1;
		EncounterState = ESRAlienEncounterState::WaitingForWave;
		NextWaveTime = Now + FMath::Max(0.0f, InterWaveDelay);
		ForceNetUpdate();
		UE_LOG(LogAetherwakeEmpires, Log, TEXT("[AlienEncounter] wave %d cleared; wave %d starts in %.1f s."),
			CompletedWave + 1, CurrentWaveIndex + 1, FMath::Max(0.0f, InterWaveDelay));
	}
	else
	{
		EncounterState = ESRAlienEncounterState::Cleared;
		RemainingEnemies = 0;
		BossHealthFraction = 0.0f;
		ForceNetUpdate();
		UE_LOG(LogAetherwakeEmpires, Log, TEXT("[AlienEncounter] encounter cleared after %d waves."), Waves.Num());
		if (UWorld* AuthWorld = GetWorld())
		{
			if (ASRGameMode* GameMode = Cast<ASRGameMode>(AuthWorld->GetAuthGameMode()))
			{
				GameMode->NotifyAlienEncounterCleared(this);
			}
		}
	}
}

void ASRAlienWaveSpawner::BeginWave(int32 WaveIndex)
{
	UWorld* World = GetWorld();
	if (!World || !HasAuthority() || !Waves.IsValidIndex(WaveIndex))
	{
		return;
	}
	ASRGameMode* GameMode = Cast<ASRGameMode>(World->GetAuthGameMode());
	const TArray<ASRMarineCharacter*> Marines = GetLivingMarines(StarterMarine.Get());
	if (!GameMode || Marines.Num() == 0)
	{
		EncounterState = ESRAlienEncounterState::WaitingForWave;
		NextWaveTime = World->GetTimeSeconds() + 1.0f;
		UE_LOG(LogAetherwakeEmpires, Log, TEXT("[AlienEncounter] wave %d waits for a living Marine and the game mode."), WaveIndex + 1);
		return;
	}

	const FSRAlienWave& Wave = Waves[WaveIndex];
	const int32 DesiredCount = GetScaledWaveEnemyCount(WaveIndex);
	if (DesiredCount <= 0)
	{
		EncounterState = ESRAlienEncounterState::Cleared;
		return;
	}

	TArray<ESREnemyArchetype> Pool = Wave.EnemyArchetypes;
	if (Pool.Num() == 0)
	{
		Pool.Add(Wave.bBossWave ? ESREnemyArchetype::AlienDrone : ESREnemyArchetype::AlienTrooper);
	}

	const int32 BossCount = Wave.bBossWave ? 1 : 0;
	const int32 EscortCount = FMath::Max(0, DesiredCount - BossCount);
	int32 Spawned = 0;
	int32 Slot = 0;
	auto SpawnOne = [this, GameMode, &Marines, &Spawned, &Slot](ESREnemyArchetype Archetype) -> ASREnemyCharacter*
	{
		ASRMarineCharacter* Marine = Marines[Slot % Marines.Num()];
		// Spread spawns around each Marine so a wave does not stack in one spot.
		const float YawOffset = (Slot % 6) * 60.0f - 150.0f;
		++Slot;
		ASREnemyCharacter* Enemy = GameMode->SpawnEnemyOfArchetypeNear(
			Marine, Archetype, YawOffset, FMath::Max(0.0f, FirstAttackDelay));
		if (Enemy)
		{
			Enemy->SetEncounterSpawner(this);
			++Spawned;
		}
		return Enemy;
	};

	BossEnemy = nullptr;
	if (Wave.bBossWave)
	{
		if (ASREnemyCharacter* Boss = SpawnOne(Wave.BossArchetype))
		{
			BossEnemy = Boss;
		}
	}
	for (int32 Index = 0; Index < EscortCount; ++Index)
	{
		SpawnOne(Pool[Index % Pool.Num()]);
	}

	if (Spawned == 0)
	{
		EncounterState = ESRAlienEncounterState::WaitingForWave;
		NextWaveTime = World->GetTimeSeconds() + 1.0f;
		UE_LOG(LogAetherwakeEmpires, Log, TEXT("[AlienEncounter] wave %d could not spawn; retrying."), WaveIndex + 1);
		return;
	}

	EncounterState = ESRAlienEncounterState::InWave;
	RemainingEnemies = Spawned;
	BossHealthFraction = Wave.bBossWave ? 1.0f : 0.0f;
	ForceNetUpdate();
	UE_LOG(LogAetherwakeEmpires, Log,
		TEXT("[AlienEncounter] wave %d/%d (%s) spawned %d enemies (%d boss, %d scaled base) for %d player(s)."),
		WaveIndex + 1, Waves.Num(), *Wave.WaveName, Spawned, BossCount, DesiredCount, GetScalingPlayerCount());
}
