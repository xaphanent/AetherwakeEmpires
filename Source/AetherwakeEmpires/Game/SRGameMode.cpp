#include "Game/SRGameMode.h"

#include "Game/SRHUD.h"
#include "Game/SRPlayerController.h"
#include "Game/SRShootTarget.h"
#include "Game/SRPlayerState.h"
#include "AI/SRAlienWaveSpawner.h"
#include "AI/SRDifficulty.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/PlayerController.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Player/SRMarineCharacter.h"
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
	RefreshEnemyCoopScaling();
}

void ASRGameMode::Logout(AController* Exiting)
{
	Super::Logout(Exiting);
	RefreshEnemyCoopScaling(Exiting);
}

int32 ASRGameMode::CountConnectedPlayers(const AController* IgnoredController) const
{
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
	const FVector Forward = FRotator(0.0f, BaseYaw, 0.0f).Vector().GetSafeNormal2D();
	FVector SpawnLocation = Start + Forward * 350.0f;

	// Find a nearby spot with a clear path and a clear sight line to the Marine, so a
	// spawned enemy can see and fight the Marine instead of spawning behind cover.
	static const float YawOffsets[] = { 0.0f, 30.0f, -30.0f, 60.0f, -60.0f, 90.0f, -90.0f, 180.0f };
	static const float Distances[] = { 350.0f, 500.0f };
	bool bFoundClearSpot = false;
	for (const float Distance : Distances)
	{
		for (const float YawOffset : YawOffsets)
		{
			const FVector Direction = FRotator(0.0f, BaseYaw + YawOffset, 0.0f).Vector().GetSafeNormal2D();
			FVector Candidate = Start + Direction * Distance;
			Candidate.Z = Start.Z;

			FHitResult Hit;
			FCollisionQueryParams PathParams(SCENE_QUERY_STAT(SRSpawnEnemyTrace), false, NearMarine);
			if (World->LineTraceSingleByChannel(Hit, Start + FVector(0.0f, 0.0f, 35.0f),
				Candidate + FVector(0.0f, 0.0f, 35.0f), ECC_Visibility, PathParams))
			{
				continue;
			}
			if (World->LineTraceSingleByChannel(Hit, Candidate + FVector(0.0f, 0.0f, 50.0f),
				Start + FVector(0.0f, 0.0f, 50.0f), ECC_Visibility, PathParams))
			{
				continue;
			}
			SpawnLocation = Candidate;
			bFoundClearSpot = true;
			break;
		}
		if (bFoundClearSpot)
		{
			break;
		}
	}

	if (!bFoundClearSpot)
	{
		// Pull the spot back to the first blocker so the enemy does not spawn inside geometry.
		FHitResult Hit;
		FCollisionQueryParams Params(SCENE_QUERY_STAT(SRSpawnEnemyTrace), false, NearMarine);
		if (Forward.SizeSquared() > 0.0f
			&& World->LineTraceSingleByChannel(Hit, Start + FVector(0.0f, 0.0f, 35.0f), SpawnLocation + FVector(0.0f, 0.0f, 35.0f), ECC_Visibility, Params))
		{
			SpawnLocation = Hit.ImpactPoint - Forward * 90.0f;
		}
		SpawnLocation.Z = Start.Z;
	}

	OutLocation = SpawnLocation;
	return true;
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

void ASRGameMode::BeginPlay()
{
	Super::BeginPlay();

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
