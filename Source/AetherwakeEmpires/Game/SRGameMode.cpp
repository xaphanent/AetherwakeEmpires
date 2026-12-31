#include "Game/SRGameMode.h"

#include "Game/SRHUD.h"
#include "Game/SRPlayerController.h"
#include "Game/SRShootTarget.h"
#include "Game/SRPlayerState.h"
#include "AI/SRAlienWaveSpawner.h"
#include "AI/SRDifficulty.h"
#include "Components/CapsuleComponent.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/PlayerController.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Player/SRMarineCharacter.h"
#include "Player/SRMarineProfile.h"
#include "Player/SRMetaProgression.h"
#include "SRTunables.h"
#include "AetherwakeEmpires.h"
#include "Station/SRStationGenerator.h"
#include "Station/SRStationLayout.h"

ASRGameMode::ASRGameMode()
{
	DefaultPawnClass = ASRMarineCharacter::StaticClass();
	PlayerControllerClass = ASRPlayerController::StaticClass();
	PlayerStateClass = ASRPlayerState::StaticClass();
	HUDClass = ASRHUD::StaticClass();
	bReplicates = true;
}

void ASRGameMode::PreLogin(const FString& Options, const FString& Address, const FUniqueNetIdRepl& UniqueId, FString& ErrorMessage)
{
	// The projectile test measures one client's burst against one board, and the active reload
	// test runs one client's reload cases. A stray second client would corrupt either run.
	const bool bProjectileTestHost = FParse::Param(FCommandLine::Get(), TEXT("SRNetProjectileTest"));
	const bool bActiveReloadTestHost = FParse::Param(FCommandLine::Get(), TEXT("SRNetActiveReloadTest"));
	if (bProjectileTestHost || bActiveReloadTestHost)
	{
		UWorld* World = GetWorld();
		int32 RemotePlayers = 0;
		if (World)
		{
			for (FConstPlayerControllerIterator It = World->GetPlayerControllerIterator(); It; ++It)
			{
				const APlayerController* PC = It->Get();
				if (PC && PC->GetLocalPlayer() == nullptr)
				{
					++RemotePlayers;
				}
			}
		}
		if (RemotePlayers >= 1)
		{
			ErrorMessage = bProjectileTestHost
				? TEXT("The projectile test host accepts only one client.")
				: TEXT("The active reload test host accepts only one client.");
			UE_LOG(LogAetherwakeEmpires, Warning,
				TEXT("[NetTest] rejected extra client connection from %s: %s"), *Address, *ErrorMessage);
			return;
		}
	}
	Super::PreLogin(Options, Address, UniqueId, ErrorMessage);
}

void ASRGameMode::PostLogin(APlayerController* NewPlayer)
{
	Super::PostLogin(NewPlayer);
	if (NewPlayer)
	{
		if (ASRPlayerState* MarinePlayerState = NewPlayer->GetPlayerState<ASRPlayerState>())
		{
			MarinePlayerState->ApplyProfileProgress(FSRMarineProfileStore::Get().GetProfile());
		}
	}
	RefreshEnemyCoopScaling();
}

void ASRGameMode::Logout(AController* Exiting)
{
	Super::Logout(Exiting);
	RefreshEnemyCoopScaling(Exiting);
}

int32 ASRGameMode::CountConnectedPlayers(const AController* IgnoredController) const
{
	if (PlayerCountOverrideForTest > 0)
	{
		const int32 MaxPlayers = FMath::Max(1, USRDifficultySettings::Get().CoopMaxPlayers);
		return FMath::Clamp(PlayerCountOverrideForTest, 1, MaxPlayers);
	}
	int32 Players = 0;
	if (const UWorld* World = GetWorld())
	{
		for (FConstPlayerControllerIterator It = World->GetPlayerControllerIterator(); It; ++It)
		{
			const APlayerController* PC = It->Get();
			if (IsValid(PC) && PC != IgnoredController)
			{
				++Players;
			}
		}
	}
	return FMath::Max(1, Players);
}

int32 ASRGameMode::GetScaledEnemyCount(int32 BaseCount) const
{
	return USRDifficultySettings::Get().GetCoopEnemyCount(BaseCount, CountConnectedPlayers());
}

void ASRGameMode::RefreshEnemyCoopScaling(AController* IgnoredController)
{
	UWorld* World = GetWorld();
	if (!World)
	{
		return;
	}
	const int32 Players = CountConnectedPlayers(IgnoredController);
	for (TActorIterator<ASREnemyCharacter> It(World); It; ++It)
	{
		if (IsValid(*It))
		{
			It->ApplyCoopScaling(Players);
		}
	}
}

bool ASRGameMode::FindEnemySpawnLocationNear(const ASRMarineCharacter* NearMarine, float BaseYawOffsetDegrees, FVector& OutLocation) const
{
	UWorld* World = GetWorld();
	if (!World || !NearMarine)
	{
		return false;
	}

	const FVector Start = NearMarine->GetActorLocation();
	const float BaseYaw = NearMarine->GetControlRotation().Yaw + BaseYawOffsetDegrees;
	// Use the same safe-spot check as boss Drone adds: a clear path, a clear sight line
	// to the Marine, the same floor level, no wall or cover overlap, no nearby pawn,
	// and space from other living enemies.
	static const float Distances[] = { 350.0f, 500.0f };
	const UCapsuleComponent* EnemyCapsule = GetDefault<ASREnemyCharacter>()->GetCapsuleComponent();
	const float EnemyRadius = EnemyCapsule ? EnemyCapsule->GetScaledCapsuleRadius() : 42.0f;
	const float EnemyHalfHeight = EnemyCapsule ? EnemyCapsule->GetScaledCapsuleHalfHeight() : 96.0f;
	return ASREnemyCharacter::FindSafeSpawnSpotNear(World, Start, BaseYaw, MakeArrayView(Distances),
		EnemyRadius, EnemyHalfHeight, NearMarine, OutLocation);
}

ASREnemyCharacter* ASRGameMode::SpawnEnemyNear(ASRMarineCharacter* NearMarine)
{
	if (!GetWorld() || !NearMarine)
	{
		return nullptr;
	}
	const int32 ArchetypeCount = static_cast<int32>(ESREnemyArchetype::Count);
	const ESREnemyArchetype NewArchetype = static_cast<ESREnemyArchetype>(
		ArchetypeCount > 0 ? (EnemySpawnSerial++ % ArchetypeCount) : 0);
	return SpawnEnemyOfArchetypeNear(NearMarine, NewArchetype);
}

ASREnemyCharacter* ASRGameMode::SpawnEnemyOfArchetypeNear(ASRMarineCharacter* NearMarine, ESREnemyArchetype Archetype,
	float YawOffsetDegrees, float AttackDelay)
{
	UWorld* World = GetWorld();
	if (!World || !NearMarine)
	{
		return nullptr;
	}

	FVector SpawnLocation = FVector::ZeroVector;
	if (!FindEnemySpawnLocationNear(NearMarine, YawOffsetDegrees, SpawnLocation))
	{
		return nullptr;
	}
	const FVector Start = NearMarine->GetActorLocation();

	FActorSpawnParameters SpawnParams;
	SpawnParams.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AdjustIfPossibleButAlwaysSpawn;
	ASREnemyCharacter* Enemy = World->SpawnActor<ASREnemyCharacter>(
		ASREnemyCharacter::StaticClass(), SpawnLocation, FRotator(0.0f, (Start - SpawnLocation).Rotation().Yaw, 0.0f), SpawnParams);
	if (Enemy)
	{
		Enemy->SetEnemyArchetype(Archetype);
		Enemy->ApplyCoopScaling(CountConnectedPlayers());
		if (AttackDelay > 0.0f)
		{
			Enemy->DelayAttack(AttackDelay);
		}
		UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[EnemySpawn] spawned %s archetype %d at %s near %s (distance %.0f cm)"),
			*Enemy->GetName(), static_cast<int32>(Archetype), *Enemy->GetActorLocation().ToCompactString(), *NearMarine->GetName(),
			FVector::Dist(Enemy->GetActorLocation(), Start));
	}
	return Enemy;
}

ASRAlienWaveSpawner* ASRGameMode::FindAlienEncounter() const
{
	UWorld* World = GetWorld();
	if (!World)
	{
		return nullptr;
	}
	for (TActorIterator<ASRAlienWaveSpawner> It(World); It; ++It)
	{
		if (IsValid(*It))
		{
			return *It;
		}
	}
	return nullptr;
}

ASRAlienWaveSpawner* ASRGameMode::StartAlienEncounter(ASRMarineCharacter* Starter)
{
	UWorld* World = GetWorld();
	if (!World || !HasAuthority())
	{
		return nullptr;
	}
	if (ASRAlienWaveSpawner* Existing = FindAlienEncounter())
	{
		if (!Existing->IsEncounterActive())
		{
			Existing->StartEncounter(Starter);
		}
		return Existing;
	}

	const FVector SpawnLocation = Starter ? Starter->GetActorLocation() : FVector::ZeroVector;
	FActorSpawnParameters SpawnParams;
	SpawnParams.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	ASRAlienWaveSpawner* Spawner = World->SpawnActor<ASRAlienWaveSpawner>(
		ASRAlienWaveSpawner::StaticClass(), SpawnLocation, FRotator::ZeroRotator, SpawnParams);
	if (Spawner)
	{
		Spawner->StartEncounter(Starter);
	}
	return Spawner;
}

void ASRGameMode::NotifyAlienEncounterCleared(ASRAlienWaveSpawner* Encounter)
{
	if (!HasAuthority() || !Encounter || RewardedEncounters.Contains(Encounter))
	{
		return;
	}
	RewardedEncounters.Add(Encounter);

	const USRTunables& Settings = USRTunables::Get();
	FSRMarineProfileStore& ProfileStore = FSRMarineProfileStore::Get();
	const int32 RewardExperience = FMath::Max(0, Settings.EncounterClearExperience);
	const int32 ScavengerRank = SRMetaProgression::GetSkillRank(ProfileStore.GetProfile(), TEXT("scavenger"));
	const int32 RewardCurrency = FMath::RoundToInt(
		FMath::Max(0, Settings.EncounterClearCurrency) * SRMetaProgression::GetCurrencyMultiplier(ScavengerRank));
	LastMissionRewardExperience = RewardExperience;
	LastMissionRewardCurrency = RewardCurrency;
	ClearedEncounterCount += 1;
	bHasMissionResult = true;
	LastMissionResult = FString::Printf(TEXT("Robot Alien encounter cleared: +%d XP, +%d credits"),
		RewardExperience, RewardCurrency);

	int32 RewardedPlayers = 0;
	if (UWorld* World = GetWorld())
	{
		for (FConstPlayerControllerIterator It = World->GetPlayerControllerIterator(); It; ++It)
		{
			APlayerController* PC = It->Get();
			if (!IsValid(PC))
			{
				continue;
			}
			if (ASRPlayerState* MarinePlayerState = PC->GetPlayerState<ASRPlayerState>())
			{
				MarinePlayerState->AddExperience(RewardExperience);
				MarinePlayerState->AddCurrency(RewardCurrency);
				++RewardedPlayers;
			}
			if (ASRMarineCharacter* Marine = Cast<ASRMarineCharacter>(PC->GetPawn()))
			{
				Marine->SetStationNotice(FString::Printf(TEXT("MISSION COMPLETE: +%d XP  +%d CREDITS"),
					RewardExperience, RewardCurrency), 6.0f);
			}
		}
	}

	ProfileStore.AddExperience(RewardExperience);
	ProfileStore.AddCurrency(RewardCurrency);
	const FSRMarineProfile& Profile = ProfileStore.GetProfile();
	UE_LOG(LogAetherwakeEmpires, Log,
		TEXT("[Mission] %s cleared: +%d XP, +%d credits to %d Marine(s); profile xp=%d rank=%d skillPoints=%d currency=%d"),
		*Encounter->GetName(), RewardExperience, RewardCurrency, RewardedPlayers,
		Profile.Experience, Profile.Rank, Profile.SkillPoints, Profile.Currency);
}

void ASRGameMode::BeginPlay()
{
	Super::BeginPlay();

	// Load the saved Marine profile at startup so unlocks, loadout, XP, rank, skill points,
	// and currency are ready before the first Marine spawns.
	const FSRMarineProfile& MarineProfile = FSRMarineProfileStore::Get().GetProfile();
	UE_LOG(LogAetherwakeEmpires, Log, TEXT("[MarineProfile] loaded version %d: experience=%d rank=%d skillPoints=%d currency=%d unlocks=%d"),
		MarineProfile.Version, MarineProfile.Experience, MarineProfile.Rank, MarineProfile.SkillPoints,
		MarineProfile.Currency, MarineProfile.Unlocks.Num());

	// Station preview: build one station in the level. -SRStationBuild -SRStationSeed=7
	if (FParse::Param(FCommandLine::Get(), TEXT("SRStationBuild")) && HasAuthority())
	{
		int32 Seed = 1;
		FParse::Value(FCommandLine::Get(), TEXT("SRStationSeed="), Seed);
		FActorSpawnParameters SpawnParams;
		SpawnParams.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
		if (ASRStationGenerator* Station = GetWorld()->SpawnActor<ASRStationGenerator>(
			ASRStationGenerator::StaticClass(), FTransform(FVector(0.0f, 0.0f, 0.0f)), SpawnParams))
		{
			FString StyleName;
			if (FParse::Value(FCommandLine::Get(), TEXT("SRStationStyle="), StyleName))
			{
				Station->bCorporate = StyleName.Equals(TEXT("Corporate"), ESearchCase::IgnoreCase);
			}
			else if (FParse::Param(FCommandLine::Get(), TEXT("SRStationCorporate")))
			{
				Station->bCorporate = true;
			}
			const SRStation::FLayout Layout = SRStation::GenerateLayout(Seed);
			Station->BuildLayout(Layout);
			UE_LOG(LogAetherwakeEmpires, Warning, TEXT("Station built for seed %d (%s): %d rooms, %d parts."),
				Seed, Station->bCorporate ? TEXT("corporate") : TEXT("derelict"),
				Station->GetRoomCount(), Station->GetBuiltParts().Num());
			TArray<FString> Dump;
			SRStation::DescribeLayout(Layout, Dump);
			for (const FString& Line : Dump)
			{
				UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[Station] %s"), *Line);
			}
		}
	}

	// Simple shooting range on the west wall: five bright boards, no art assets.
	if (HasAuthority())
	{
		static const float TargetY[] = { -1000.0f, -500.0f, 0.0f, 500.0f, 1000.0f };
		FActorSpawnParameters SpawnParams;
		SpawnParams.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
		int32 Spawned = 0;
		for (const float Y : TargetY)
		{
			const FTransform Spot(FRotator::ZeroRotator, FVector(-1900.0f, Y, 0.0f));
			if (GetWorld() && GetWorld()->SpawnActor<ASRShootTarget>(ASRShootTarget::StaticClass(), Spot, SpawnParams))
			{
				++Spawned;
			}
		}
		UE_LOG(LogAetherwakeEmpires, Warning, TEXT("Spawned %d shoot targets on the west wall."), Spawned);
	}
}
