#include "Tests/SRNetCoopScaleTest.h"

#include "AI/SRAlienWaveSpawner.h"
#include "AI/SRDifficulty.h"
#include "AI/SRUtilityBrainComponent.h"
#include "AetherwakeEmpires.h"
#include "Engine/DamageEvents.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Game/SRGameMode.h"
#include "GameFramework/PlayerController.h"
#include "Kismet/GameplayStatics.h"
#include "Kismet/KismetSystemLibrary.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Net/UnrealNetwork.h"
#include "Player/SRMarineCharacter.h"
#include "Tests/SRNetTestSwitch.h"

namespace
{
	constexpr float CoopScaleHostTimeoutSeconds = 180.0f;
	constexpr float CoopScaleClientTimeoutSeconds = 40.0f;
	constexpr float CoopScaleStageAckTimeoutSeconds = 8.0f;
	constexpr float CoopScaleJoinSettleSeconds = 0.75f;
	constexpr float CoopScaleLeaveSettleSeconds = 0.5f;
	constexpr float CoopScaleClientWaitSeconds = 5.0f;
	constexpr float CoopScaleDamageFraction = 0.40f;
	constexpr int32 CoopScaleClientCycles = 3;

	float ExpectedEnemyHealth(const ASREnemyCharacter* Enemy, int32 Players)
	{
		if (!Enemy)
		{
			return -1.0f;
		}
		const USRDifficultySettings& Settings = USRDifficultySettings::Get();
		const FSRDifficultyProfile Difficulty = Settings.GetProfile(Enemy->GetAppliedDifficulty());
		const FSREnemyArchetypeProfile Archetype = ASREnemyCharacter::GetArchetypeProfile(Enemy->GetEnemyArchetype());
		const FSRCoopScalingProfile Coop = Settings.GetCoopScaling(Players);
		return FMath::Max(1.0f, FMath::RoundToFloat(Archetype.Health * FMath::Max(0.1f, Difficulty.EnemyHealthMultiplier) * Coop.HealthMultiplier));
	}
}

ASRNetCoopScaleTest::ASRNetCoopScaleTest()
{
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.TickInterval = 0.0f;
	bReplicates = true;
	bAlwaysRelevant = true;
	SetReplicates(true);
}

void ASRNetCoopScaleTest::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);
	DOREPLIFETIME(ASRNetCoopScaleTest, TargetEnemy);
	DOREPLIFETIME(ASRNetCoopScaleTest, DeadEnemy);
	DOREPLIFETIME(ASRNetCoopScaleTest, BossEnemy);
	DOREPLIFETIME(ASRNetCoopScaleTest, DeadEscort);
	DOREPLIFETIME(ASRNetCoopScaleTest, BossEncounter);
	DOREPLIFETIME(ASRNetCoopScaleTest, NormalEncounter);
	DOREPLIFETIME(ASRNetCoopScaleTest, NormalEnemy);
	DOREPLIFETIME(ASRNetCoopScaleTest, NormalWaveEnemies);
	DOREPLIFETIME(ASRNetCoopScaleTest, PublishedNormalDuoMaxHealth);
	DOREPLIFETIME(ASRNetCoopScaleTest, PublishedNormalFraction);
	DOREPLIFETIME(ASRNetCoopScaleTest, PublishedNormalWaveLiving);
	DOREPLIFETIME(ASRNetCoopScaleTest, PublishedNormalScaledCount);
	DOREPLIFETIME(ASRNetCoopScaleTest, PublishedBossPhase);
	DOREPLIFETIME(ASRNetCoopScaleTest, PublishedBossDuoMaxHealth);
	DOREPLIFETIME(ASRNetCoopScaleTest, PublishedBossFraction);
	DOREPLIFETIME(ASRNetCoopScaleTest, PublishedDeadEscortDuoMax);
	DOREPLIFETIME(ASRNetCoopScaleTest, PublishedBossWaveLiving);
	DOREPLIFETIME(ASRNetCoopScaleTest, PublishedBossScaledCount);
	DOREPLIFETIME(ASRNetCoopScaleTest, PublishedStage);
	DOREPLIFETIME(ASRNetCoopScaleTest, PublishedSoloMaxHealth);
	DOREPLIFETIME(ASRNetCoopScaleTest, PublishedDuoMaxHealth);
	DOREPLIFETIME(ASRNetCoopScaleTest, PublishedBaselineFraction);
}

void ASRNetCoopScaleTest::LogStep(const FString& Step, const FString& Detail)
{
	const FString Line = FString::Printf(TEXT("STEP  %5.2fs  %-24s %s"), TotalTime, *Step, *Detail);
	Results.Add(Line);
	UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[NetCoopScaleHost] %s"), *Line);
}

void ASRNetCoopScaleTest::Check(bool bCondition, const FString& Step, const FString& Detail)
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
		UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[NetCoopScaleHost] %s"), *Line);
	}
	else
	{
		UE_LOG(LogAetherwakeEmpires, Error, TEXT("[NetCoopScaleHost] %s"), *Line);
	}
}

void ASRNetCoopScaleTest::WriteReport()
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
	UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[NetCoopScaleHost] %s"), *Summary);
	const FString Path = FPaths::ProjectSavedDir() / TEXT("NetCoopScaleHostReport.txt");
	FFileHelper::SaveStringToFile(FString::Join(Lines, TEXT("\n")) + TEXT("\n"), *Path);
}

APlayerController* ASRNetCoopScaleTest::FindLocalController() const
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

APlayerController* ASRNetCoopScaleTest::FindRemoteController() const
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

float ASRNetCoopScaleTest::ExpectedHealth(const ASREnemyCharacter* Enemy, int32 Players) const
{
	return ExpectedEnemyHealth(Enemy, Players);
}

float ASRNetCoopScaleTest::ExpectedDamage(const ASREnemyCharacter* Enemy, int32 Players) const
{
	if (!Enemy)
	{
		return -1.0f;
	}
	const USRDifficultySettings& Settings = USRDifficultySettings::Get();
	const FSRDifficultyProfile Difficulty = Settings.GetProfile(Enemy->GetAppliedDifficulty());
	const FSREnemyArchetypeProfile Archetype = ASREnemyCharacter::GetArchetypeProfile(Enemy->GetEnemyArchetype());
	const FSRCoopScalingProfile Coop = Settings.GetCoopScaling(Players);
	const FSRBossPhaseProfile BossProfile = ASREnemyCharacter::GetBossPhaseProfile(Enemy->GetEnemyArchetype(), Enemy->GetBossPhase());
	return FMath::Max(0.0f, Archetype.Damage * Difficulty.EnemyDamageMultiplier * Coop.DamageMultiplier
		* FMath::Max(0.0f, BossProfile.DamageMultiplier));
}

void ASRNetCoopScaleTest::HoldEnemyStill(ASREnemyCharacter* Enemy) const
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

void ASRNetCoopScaleTest::ServerStageAcked_Implementation(int32 Stage)
{
	if (Stage <= ClientAckStage)
	{
		return;
	}
	ClientAckStage = Stage;
	LogStep(TEXT("client stage ack"), FString::Printf(TEXT("stage %d"), Stage));
}

void ASRNetCoopScaleTest::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	TotalTime += DeltaSeconds;
	StateTime += DeltaSeconds;
	if (bReportWritten)
	{
		return;
	}
	if (TotalTime > CoopScaleHostTimeoutSeconds)
	{
		Check(false, TEXT("host co-op join and leave check finishes in time"),
			FString::Printf(TEXT("timeout after %.1fs state=%d"), TotalTime, State));
		WriteReport();
		return;
	}

	UWorld* World = GetWorld();
	ASRGameMode* GameMode = World ? Cast<ASRGameMode>(World->GetAuthGameMode()) : nullptr;
	if (!GameMode)
	{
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
	switch (State)
	{
	case 0: // Spawn one Trooper and damage it while only the host is connected.
	{
		APlayerController* LocalPC = FindLocalController();
		HostMarine = LocalPC ? Cast<ASRMarineCharacter>(LocalPC->GetPawn()) : nullptr;
		if (!HostMarine)
		{
			break;
		}
		const int32 Players = GameMode->CountConnectedPlayers();
		APlayerController* RemotePC = FindRemoteController();
		if (Players != 1 || RemotePC)
		{
			Check(false, TEXT("host starts the join check as the only player"),
				FString::Printf(TEXT("players=%d remote=%s"), Players, RemotePC ? *RemotePC->GetName() : TEXT("none")));
			WriteReport();
			return;
		}
		TargetEnemy = GameMode->SpawnEnemyOfArchetypeNear(HostMarine, ESREnemyArchetype::AlienTrooper, 0.0f, 30.0f);
		if (!TargetEnemy)
		{
			Check(false, TEXT("host spawns a Trooper for the co-op scaling check"), TEXT("spawn failed"));
			WriteReport();
			return;
		}
		HoldEnemyStill(TargetEnemy);
		const float ArmorFactor = FMath::Max(0.05f, 1.0f - TargetEnemy->GetArmorDamageResistance());
		TargetEnemy->TakeDamage((TargetEnemy->GetMaxHealth() * CoopScaleDamageFraction) / ArmorFactor,
			FDamageEvent(), nullptr, nullptr);
		DeadEnemy = GameMode->SpawnEnemyOfArchetypeNear(HostMarine, ESREnemyArchetype::AlienTrooper, 90.0f, 30.0f);
		if (DeadEnemy)
		{
			// Dead enemies hide and stop replicating to new clients; keep this test copy visible to replication.
			DeadEnemy->bAlwaysRelevant = true;
			HoldEnemyStill(DeadEnemy);
			const float DeadArmorFactor = FMath::Max(0.05f, 1.0f - DeadEnemy->GetArmorDamageResistance());
			DeadEnemy->TakeDamage((DeadEnemy->GetMaxHealth() + 1000.0f) / DeadArmorFactor,
				FDamageEvent(), nullptr, nullptr);
		}
		// Start a real normal wave that stays active through every client join: damage one
		// wave enemy and kill another so late joiners must see the reduced living count.
		FActorSpawnParameters NormalSpawnParams;
		NormalSpawnParams.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
		NormalEncounter = World->SpawnActor<ASRAlienWaveSpawner>(ASRAlienWaveSpawner::StaticClass(),
			HostMarine->GetActorLocation(), FRotator::ZeroRotator, NormalSpawnParams);
		if (NormalEncounter)
		{
			NormalEncounter->InterWaveDelay = 0.0f;
			NormalEncounter->FirstAttackDelay = 30.0f;
			NormalEncounter->StartEncounter(HostMarine);
			NormalWaveEnemies.Reset();
			for (TActorIterator<ASREnemyCharacter> It(World); It; ++It)
			{
				if (IsValid(*It) && It->IsAlive() && It->GetEncounterSpawner() == NormalEncounter)
				{
					It->bAlwaysRelevant = true;
					HoldEnemyStill(*It);
					NormalWaveEnemies.Add(*It);
				}
			}
			if (NormalWaveEnemies.Num() >= 2)
			{
				NormalEnemy = NormalWaveEnemies[0];
				const float NormalArmor = FMath::Max(0.05f, 1.0f - NormalEnemy->GetArmorDamageResistance());
				NormalEnemy->TakeDamage((NormalEnemy->GetMaxHealth() * CoopScaleDamageFraction) / NormalArmor,
					FDamageEvent(), nullptr, nullptr);
				ASREnemyCharacter* DeadNormal = NormalWaveEnemies.Last();
				if (DeadNormal != NormalEnemy)
				{
					DeadNormal->bAlwaysRelevant = true;
					HoldEnemyStill(DeadNormal);
					DeadNormal->TakeDamage(DeadNormal->GetMaxHealth() * 20.0f + 1000.0f,
						FDamageEvent(), nullptr, nullptr);
				}
				NormalEncounter->Tick(0.0f);
			}
		}
		// Start a real wave encounter and clear waves 1 and 2 so the boss wave is live
		// while only the host is connected. Damage the boss to Phase2 so it deploys
		// Drone adds, and kill one escort so the joining client must see it dead.
		FActorSpawnParameters EncounterSpawnParams;
		EncounterSpawnParams.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
		BossEncounter = World->SpawnActor<ASRAlienWaveSpawner>(ASRAlienWaveSpawner::StaticClass(),
			HostMarine->GetActorLocation(), FRotator::ZeroRotator, EncounterSpawnParams);
		if (BossEncounter)
		{
			BossEncounter->InterWaveDelay = 0.0f;
			BossEncounter->FirstAttackDelay = 30.0f;
			BossEncounter->StartEncounter(HostMarine);
			auto KillEncounterWave = [this, World]()
			{
				for (TActorIterator<ASREnemyCharacter> It(World); It; ++It)
				{
					if (IsValid(*It) && It->IsAlive() && It->GetEncounterSpawner() == BossEncounter)
					{
						It->TakeDamage(It->GetMaxHealth() * 20.0f + 1000.0f, FDamageEvent(), nullptr, nullptr);
					}
				}
			};
			KillEncounterWave();
			BossEncounter->Tick(0.0f);
			KillEncounterWave();
			BossEncounter->Tick(0.0f);
			ASREnemyCharacter* FoundBoss = nullptr;
			TArray<ASREnemyCharacter*> BossEscorts;
			for (TActorIterator<ASREnemyCharacter> It(World); It; ++It)
			{
				if (IsValid(*It) && It->IsAlive() && It->GetEncounterSpawner() == BossEncounter)
				{
					if (It->GetEnemyArchetype() == ESREnemyArchetype::AlienBoss)
					{
						FoundBoss = *It;
					}
					else
					{
						BossEscorts.Add(*It);
					}
				}
			}
			if (FoundBoss && BossEscorts.Num() >= 2)
			{
				BossEnemy = FoundBoss;
				HoldEnemyStill(BossEnemy);
				const float BossArmor = FMath::Max(0.05f, 1.0f - BossEnemy->GetArmorDamageResistance());
				BossEnemy->TakeDamage((BossEnemy->GetMaxHealth() * 0.44f) / BossArmor,
					FDamageEvent(), nullptr, nullptr);
				ASREnemyCharacter* WoundedEscort = BossEscorts[0];
				HoldEnemyStill(WoundedEscort);
				const float EscortArmor = FMath::Max(0.05f, 1.0f - WoundedEscort->GetArmorDamageResistance());
				WoundedEscort->TakeDamage((WoundedEscort->GetMaxHealth() * 0.40f) / EscortArmor,
					FDamageEvent(), nullptr, nullptr);
				DeadEscort = BossEscorts[1];
				DeadEscort->bAlwaysRelevant = true;
				HoldEnemyStill(DeadEscort);
				DeadEscort->TakeDamage(DeadEscort->GetMaxHealth() * 20.0f + 1000.0f,
					FDamageEvent(), nullptr, nullptr);
				BossEncounter->Tick(0.0f);
				// Keep every boss-wave actor relevant and still so the late-joining client receives it
				// and the host Marine survives until the client connects.
				for (TActorIterator<ASREnemyCharacter> It(World); It; ++It)
				{
					if (IsValid(*It) && It->GetEncounterSpawner() == BossEncounter)
					{
						It->bAlwaysRelevant = true;
						HoldEnemyStill(*It);
					}
				}
			}
		}
		LogStep(TEXT("solo enemies spawned"), FString::Printf(TEXT("enemy=%s maxHealth=%.0f health=%.0f damage=%.1f dead=%s normal=%s normalLiving=%d boss=%s bossPhase=%s escortDead=%s"),
			*TargetEnemy->GetName(), TargetEnemy->GetMaxHealth(), TargetEnemy->GetHealth(), TargetEnemy->GetAttackDamage(),
			DeadEnemy ? *DeadEnemy->GetName() : TEXT("none"), NormalEnemy ? *NormalEnemy->GetName() : TEXT("none"),
			NormalEncounter ? NormalEncounter->GetRemainingEnemies() : 0,
			BossEnemy ? *BossEnemy->GetName() : TEXT("none"),
			BossEnemy ? *UEnum::GetValueAsString(BossEnemy->GetBossPhase()) : TEXT("none"),
			DeadEscort ? *DeadEscort->GetName() : TEXT("none")));
		State = 1;
		StateTime = 0.0f;
		break;
	}
	case 1: // Record the solo health, damage and health fraction.
	{
		if (!TargetEnemy || StateTime < 0.25f)
		{
			break;
		}
		const int32 Players = GameMode->CountConnectedPlayers();
		const float ExpectedSoloMax = ExpectedHealth(TargetEnemy, 1);
		const float ExpectedSoloDamage = ExpectedDamage(TargetEnemy, 1);
		BaselineFraction = TargetEnemy->GetMaxHealth() > 0.0f
			? FMath::Clamp(TargetEnemy->GetHealth() / TargetEnemy->GetMaxHealth(), 0.0f, 1.0f) : 0.0f;
		const bool bHealthOk = Players == 1 && TargetEnemy->GetAppliedCoopPlayers() == 1
			&& FMath::IsNearlyEqual(TargetEnemy->GetMaxHealth(), ExpectedSoloMax, 0.01f)
			&& FMath::IsNearlyEqual(BaselineFraction, 1.0f - CoopScaleDamageFraction, 0.02f);
		const bool bDamageOk = FMath::IsNearlyEqual(TargetEnemy->GetAttackDamage(), ExpectedSoloDamage, 0.01f);
		const float ExpectedDeadMax = DeadEnemy ? ExpectedHealth(DeadEnemy, 1) : 0.0f;
		const bool bDeadOk = DeadEnemy && !DeadEnemy->IsAlive() && DeadEnemy->GetHealth() <= 0.0f
			&& FMath::IsNearlyEqual(DeadEnemy->GetMaxHealth(), ExpectedDeadMax, 0.01f)
			&& DeadEnemy->GetAppliedCoopPlayers() == 1;
		Check(bHealthOk, TEXT("host solo enemy has 1-player health and a 60 percent health fraction"),
			FString::Printf(TEXT("players=%d coop=%d maxHealth=%.0f expected=%.0f fraction=%.3f"),
				Players, TargetEnemy->GetAppliedCoopPlayers(), TargetEnemy->GetMaxHealth(), ExpectedSoloMax, BaselineFraction));
		Check(bDamageOk, TEXT("host solo enemy has 1-player damage"),
			FString::Printf(TEXT("damage=%.2f expected=%.2f"), TargetEnemy->GetAttackDamage(), ExpectedSoloDamage));
		Check(bDeadOk, TEXT("host dead enemy starts dead with 1-player max health"),
			FString::Printf(TEXT("alive=%d health=%.1f maxHealth=%.0f expected=%.0f coop=%d"),
				DeadEnemy && DeadEnemy->IsAlive() ? 1 : 0, DeadEnemy ? DeadEnemy->GetHealth() : -1.0f,
				DeadEnemy ? DeadEnemy->GetMaxHealth() : 0.0f, ExpectedDeadMax, DeadEnemy ? DeadEnemy->GetAppliedCoopPlayers() : 0));
		const float ExpectedNormalSoloMax = NormalEnemy ? ExpectedHealth(NormalEnemy, 1) : 0.0f;
		NormalBaselineFraction = NormalEnemy && NormalEnemy->GetMaxHealth() > 0.0f
			? FMath::Clamp(NormalEnemy->GetHealth() / NormalEnemy->GetMaxHealth(), 0.0f, 1.0f) : 0.0f;
		NormalWaveLivingSolo = NormalEncounter ? NormalEncounter->GetRemainingEnemies() : 0;
		const int32 NormalWaveScaledSolo = NormalEncounter ? NormalEncounter->GetScaledWaveEnemyCount(0) : 0;
		const bool bNormalSoloOk = NormalEnemy && NormalEnemy->IsAlive()
			&& NormalEnemy->GetAppliedCoopPlayers() == 1
			&& FMath::IsNearlyEqual(NormalEnemy->GetMaxHealth(), ExpectedNormalSoloMax, 0.01f)
			&& FMath::IsNearlyEqual(NormalBaselineFraction, 1.0f - CoopScaleDamageFraction, 0.02f)
			&& NormalEncounter && NormalEncounter->IsEncounterActive()
			&& NormalEncounter->GetEncounterState() == ESRAlienEncounterState::InWave
			&& NormalEncounter->GetCurrentWaveNumber() == 1
			&& NormalWaveLivingSolo > 0 && NormalWaveLivingSolo < NormalWaveScaledSolo;
		Check(bNormalSoloOk, TEXT("host solo normal wave is active with 1-player count and health"),
			FString::Printf(TEXT("enemy=%s state=%s coop=%d maxHealth=%.0f expected=%.0f fraction=%.3f living=%d scaled=%d base=5"),
				NormalEnemy ? *NormalEnemy->GetName() : TEXT("none"),
				NormalEncounter ? *UEnum::GetValueAsString(NormalEncounter->GetEncounterState()) : TEXT("none"),
				NormalEnemy ? NormalEnemy->GetAppliedCoopPlayers() : 0, NormalEnemy ? NormalEnemy->GetMaxHealth() : 0.0f,
				ExpectedNormalSoloMax, NormalBaselineFraction, NormalWaveLivingSolo, NormalWaveScaledSolo));
		const float ExpectedBossSoloMax = BossEnemy ? ExpectedHealth(BossEnemy, 1) : 0.0f;
		BossBaselineFraction = BossEnemy && BossEnemy->GetMaxHealth() > 0.0f
			? FMath::Clamp(BossEnemy->GetHealth() / BossEnemy->GetMaxHealth(), 0.0f, 1.0f) : 0.0f;
		const bool bBossSoloOk = BossEnemy && BossEnemy->IsAlive()
			&& BossEnemy->GetBossPhase() == ESRBossPhase::Phase2
			&& BossEnemy->GetAppliedCoopPlayers() == 1
			&& FMath::IsNearlyEqual(BossEnemy->GetMaxHealth(), ExpectedBossSoloMax, 0.01f)
			&& FMath::IsNearlyEqual(BossBaselineFraction, 0.56f, 0.02f);
		const float ExpectedDeadEscortSoloMax = DeadEscort ? ExpectedHealth(DeadEscort, 1) : 0.0f;
		const bool bDeadEscortSoloOk = DeadEscort && !DeadEscort->IsAlive() && DeadEscort->GetHealth() <= 0.0f
			&& DeadEscort->GetAppliedCoopPlayers() == 1
			&& FMath::IsNearlyEqual(DeadEscort->GetMaxHealth(), ExpectedDeadEscortSoloMax, 0.01f);
		Check(bBossSoloOk, TEXT("host boss wave is in Phase2 with 1-player health"),
			FString::Printf(TEXT("boss=%s alive=%d phase=%s coop=%d maxHealth=%.0f expected=%.0f fraction=%.3f"),
				BossEnemy ? *BossEnemy->GetName() : TEXT("none"), BossEnemy && BossEnemy->IsAlive() ? 1 : 0,
				BossEnemy ? *UEnum::GetValueAsString(BossEnemy->GetBossPhase()) : TEXT("none"),
				BossEnemy ? BossEnemy->GetAppliedCoopPlayers() : 0,
				BossEnemy ? BossEnemy->GetMaxHealth() : 0.0f, ExpectedBossSoloMax, BossBaselineFraction));
		Check(bDeadEscortSoloOk, TEXT("host boss wave has a dead 1-player escort"),
			FString::Printf(TEXT("escort=%s alive=%d health=%.1f maxHealth=%.0f expected=%.0f coop=%d"),
				DeadEscort ? *DeadEscort->GetName() : TEXT("none"), DeadEscort && DeadEscort->IsAlive() ? 1 : 0,
				DeadEscort ? DeadEscort->GetHealth() : -1.0f, DeadEscort ? DeadEscort->GetMaxHealth() : 0.0f,
				ExpectedDeadEscortSoloMax, DeadEscort ? DeadEscort->GetAppliedCoopPlayers() : 0));
		PublishedSoloMaxHealth = ExpectedSoloMax;
		PublishedBaselineFraction = BaselineFraction;
		PublishedBossPhase = BossEnemy ? BossEnemy->GetBossPhase() : ESRBossPhase::None;
		PublishedBossFraction = BossBaselineFraction;
		State = 2;
		StateTime = 0.0f;
		break;
	}
	case 2: // Wait for the client to join, then check the 2-player health and damage.
	{
		if (!TargetEnemy)
		{
			break;
		}
		APlayerController* RemotePC = FindRemoteController();
		if (!RemotePC)
		{
			break;
		}
		if (GetOwner() != RemotePC)
		{
			SetOwner(RemotePC);
			ForceNetUpdate();
		}
		if (StateTime < CoopScaleJoinSettleSeconds)
		{
			break;
		}
		const int32 Players = GameMode->CountConnectedPlayers();
		const float ExpectedDuoMax = ExpectedHealth(TargetEnemy, 2);
		const float ExpectedDuoDamage = ExpectedDamage(TargetEnemy, 2);
		const float Fraction = TargetEnemy->GetMaxHealth() > 0.0f
			? FMath::Clamp(TargetEnemy->GetHealth() / TargetEnemy->GetMaxHealth(), 0.0f, 1.0f) : 0.0f;
		const bool bHealthOk = Players == 2 && TargetEnemy->GetAppliedCoopPlayers() == 2
			&& FMath::IsNearlyEqual(TargetEnemy->GetMaxHealth(), ExpectedDuoMax, 0.01f)
			&& TargetEnemy->GetMaxHealth() > PublishedSoloMaxHealth + 0.5f
			&& FMath::IsNearlyEqual(Fraction, BaselineFraction, 0.01f);
		const bool bDamageOk = ExpectedDuoDamage > ExpectedDamage(TargetEnemy, 1)
			&& FMath::IsNearlyEqual(TargetEnemy->GetAttackDamage(), ExpectedDuoDamage, 0.01f);
		const float ExpectedDeadDuoMax = DeadEnemy ? ExpectedHealth(DeadEnemy, 2) : 0.0f;
		const bool bDeadOk = DeadEnemy && !DeadEnemy->IsAlive() && DeadEnemy->GetHealth() <= 0.0f
			&& DeadEnemy->GetAppliedCoopPlayers() == 2
			&& FMath::IsNearlyEqual(DeadEnemy->GetMaxHealth(), ExpectedDeadDuoMax, 0.01f);
		Check(bHealthOk, TEXT("PostLogin raises enemy health and keeps its fraction"),
			FString::Printf(TEXT("players=%d coop=%d maxHealth %.0f -> %.0f (expected %.0f) fraction %.3f -> %.3f health=%.1f"),
				Players, TargetEnemy->GetAppliedCoopPlayers(), PublishedSoloMaxHealth, TargetEnemy->GetMaxHealth(),
				ExpectedDuoMax, BaselineFraction, Fraction, TargetEnemy->GetHealth()));
		Check(bDamageOk, TEXT("PostLogin raises enemy damage"),
			FString::Printf(TEXT("damage %.2f -> %.2f (expected %.2f)"),
				ExpectedDamage(TargetEnemy, 1), TargetEnemy->GetAttackDamage(), ExpectedDuoDamage));
		Check(bDeadOk, TEXT("dead enemy stays dead when PostLogin refreshes enemy stats"),
			FString::Printf(TEXT("alive=%d health=%.1f maxHealth=%.0f expected=%.0f coop=%d"),
				DeadEnemy && DeadEnemy->IsAlive() ? 1 : 0, DeadEnemy ? DeadEnemy->GetHealth() : -1.0f,
				DeadEnemy ? DeadEnemy->GetMaxHealth() : 0.0f, ExpectedDeadDuoMax, DeadEnemy ? DeadEnemy->GetAppliedCoopPlayers() : 0));
		const float ExpectedNormalDuoMax = NormalEnemy ? ExpectedHealth(NormalEnemy, 2) : 0.0f;
		const float NormalDuoFraction = NormalEnemy && NormalEnemy->GetMaxHealth() > 0.0f
			? FMath::Clamp(NormalEnemy->GetHealth() / NormalEnemy->GetMaxHealth(), 0.0f, 1.0f) : 0.0f;
		const int32 NormalWaveLiving = NormalEncounter ? NormalEncounter->GetRemainingEnemies() : 0;
		const int32 NormalScaledCount = NormalEncounter ? NormalEncounter->GetScaledWaveEnemyCount(0) : 0;
		const int32 ExpectedNormalScaledCount = USRDifficultySettings::Get().GetCoopEnemyCount(5, 2);
		const bool bNormalDuoOk = NormalEnemy && NormalEnemy->IsAlive()
			&& NormalEnemy->GetAppliedCoopPlayers() == 2
			&& ExpectedNormalDuoMax > ExpectedHealth(NormalEnemy, 1)
			&& FMath::IsNearlyEqual(NormalEnemy->GetMaxHealth(), ExpectedNormalDuoMax, 0.01f)
			&& FMath::IsNearlyEqual(NormalDuoFraction, NormalBaselineFraction, 0.01f)
			&& NormalEncounter && NormalEncounter->IsEncounterActive()
			&& NormalEncounter->GetEncounterState() == ESRAlienEncounterState::InWave
			&& NormalEncounter->GetCurrentWaveNumber() == 1
			&& NormalWaveLiving == NormalWaveLivingSolo && NormalWaveLiving > 0
			&& NormalScaledCount == ExpectedNormalScaledCount && NormalScaledCount > NormalWaveLiving;
		Check(bNormalDuoOk, TEXT("PostLogin raises normal-wave enemy health and keeps its fraction and count"),
			FString::Printf(TEXT("enemy maxHealth %.0f -> %.0f (expected %.0f) fraction %.3f -> %.3f state=%s living=%d scaled=%d expectedScaled=%d"),
				ExpectedHealth(NormalEnemy, 1), NormalEnemy ? NormalEnemy->GetMaxHealth() : 0.0f, ExpectedNormalDuoMax,
				NormalBaselineFraction, NormalDuoFraction,
				NormalEncounter ? *UEnum::GetValueAsString(NormalEncounter->GetEncounterState()) : TEXT("none"),
				NormalWaveLiving, NormalScaledCount, ExpectedNormalScaledCount));
		const int32 BossWaveLiving = BossEncounter ? BossEncounter->GetRemainingEnemies() : 0;
		const int32 BossWaveBaseCount = 5;
		const int32 BossWaveScaledCount = BossEncounter
			? BossEncounter->GetScaledWaveEnemyCount(FMath::Max(0, BossEncounter->GetCurrentWaveNumber() - 1)) : 0;
		const int32 ExpectedBossWaveScaledCount = USRDifficultySettings::Get().GetCoopEnemyCount(BossWaveBaseCount, 2);
		Check(BossWaveScaledCount == ExpectedBossWaveScaledCount && BossWaveScaledCount > BossWaveLiving,
			TEXT("host 2-player boss wave scaled count is 8 and above the living count"),
			FString::Printf(TEXT("scaled=%d expected=%d living=%d base=%d"),
				BossWaveScaledCount, ExpectedBossWaveScaledCount, BossWaveLiving, BossWaveBaseCount));
		const float ExpectedBossDuoMax = BossEnemy ? ExpectedHealth(BossEnemy, 2) : 0.0f;
		const float BossDuoFraction = BossEnemy && BossEnemy->GetMaxHealth() > 0.0f
			? BossEnemy->GetHealth() / BossEnemy->GetMaxHealth() : 0.0f;
		const bool bBossDuoOk = BossEnemy && BossEnemy->IsAlive()
			&& BossEnemy->GetBossPhase() == PublishedBossPhase && BossEnemy->GetBossPhase() == ESRBossPhase::Phase2
			&& BossEnemy->GetAppliedCoopPlayers() == 2
			&& ExpectedBossDuoMax > ExpectedHealth(BossEnemy, 1)
			&& FMath::IsNearlyEqual(BossEnemy->GetMaxHealth(), ExpectedBossDuoMax, 0.01f)
			&& FMath::IsNearlyEqual(BossDuoFraction, BossBaselineFraction, 0.01f);
		const float ExpectedDeadEscortDuoMax = DeadEscort ? ExpectedHealth(DeadEscort, 2) : 0.0f;
		const bool bDeadEscortDuoOk = DeadEscort && !DeadEscort->IsAlive() && DeadEscort->GetHealth() <= 0.0f
			&& DeadEscort->GetAppliedCoopPlayers() == 2
			&& FMath::IsNearlyEqual(DeadEscort->GetMaxHealth(), ExpectedDeadEscortDuoMax, 0.01f);
		Check(bBossDuoOk, TEXT("PostLogin raises boss health, keeps Phase2 and its fraction"),
			FString::Printf(TEXT("boss phase=%s coop=%d maxHealth %.0f -> %.0f (expected %.0f) fraction %.3f -> %.3f living=%d"),
				BossEnemy ? *UEnum::GetValueAsString(BossEnemy->GetBossPhase()) : TEXT("none"),
				BossEnemy ? BossEnemy->GetAppliedCoopPlayers() : 0,
				BossEnemy ? ExpectedHealth(BossEnemy, 1) : 0.0f, BossEnemy ? BossEnemy->GetMaxHealth() : 0.0f,
				ExpectedBossDuoMax, BossBaselineFraction, BossDuoFraction, BossWaveLiving));
		Check(bDeadEscortDuoOk, TEXT("PostLogin keeps the dead boss-wave escort dead with 2-player max health"),
			FString::Printf(TEXT("escort alive=%d health=%.1f maxHealth %.0f -> %.0f (expected %.0f) coop=%d"),
				DeadEscort && DeadEscort->IsAlive() ? 1 : 0, DeadEscort ? DeadEscort->GetHealth() : -1.0f,
				DeadEscort ? ExpectedHealth(DeadEscort, 1) : 0.0f, DeadEscort ? DeadEscort->GetMaxHealth() : 0.0f,
				ExpectedDeadEscortDuoMax, DeadEscort ? DeadEscort->GetAppliedCoopPlayers() : 0));
		if (CompletedCycles > 0)
		{
			// A client that joins after an earlier client left is a reconnect to the same boss fight.
			const bool bReconnectOk = Players == 2 && bHealthOk && bBossDuoOk && bDeadEscortDuoOk
				&& BossEnemy && BossEnemy->IsAlive()
				&& BossEnemy->GetBossPhase() == PublishedBossPhase
				&& BossEnemy->GetBossPhase() == ESRBossPhase::Phase2
				&& BossEnemy->GetAppliedCoopPlayers() == 2
				&& FMath::IsNearlyEqual(BossEnemy->GetMaxHealth(), ExpectedBossDuoMax, 0.01f)
				&& FMath::IsNearlyEqual(BossEnemy->GetHealth() / FMath::Max(1.0f, BossEnemy->GetMaxHealth()), BossBaselineFraction, 0.01f)
				&& BossEncounter && BossEncounter->GetRemainingEnemies() == PublishedBossWaveLiving
				&& BossWaveLiving > 0
				&& DeadEscort && !DeadEscort->IsAlive() && DeadEscort->GetHealth() <= 0.0f;
			Check(bReconnectOk,
				TEXT("reconnecting client during a boss fight keeps boss, count, health and dead escort"),
				FString::Printf(TEXT("players=%d phase=%s bossHealth=%.0f expected=%.0f living=%d expected=%d deadAlive=%d deadHealth=%.1f"),
					Players, BossEnemy ? *UEnum::GetValueAsString(BossEnemy->GetBossPhase()) : TEXT("none"),
					BossEnemy ? BossEnemy->GetMaxHealth() : 0.0f, ExpectedBossDuoMax,
					BossWaveLiving, PublishedBossWaveLiving,
					DeadEscort && DeadEscort->IsAlive() ? 1 : 0, DeadEscort ? DeadEscort->GetHealth() : -1.0f));
			const bool bNormalReconnectOk = bNormalDuoOk && NormalEncounter
				&& NormalEncounter->GetRemainingEnemies() == NormalWaveLivingSolo
				&& NormalEnemy && NormalEnemy->IsAlive()
				&& FMath::IsNearlyEqual(NormalEnemy->GetMaxHealth(), ExpectedNormalDuoMax, 0.01f)
				&& FMath::IsNearlyEqual(NormalEnemy->GetHealth() / FMath::Max(1.0f, NormalEnemy->GetMaxHealth()), NormalBaselineFraction, 0.01f);
			Check(bNormalReconnectOk,
				TEXT("reconnecting client during a normal wave keeps count, state and 2-player health"),
				FString::Printf(TEXT("players=%d state=%s living=%d expected=%d enemyHealth=%.0f expected=%.0f fraction=%.3f expected=%.3f"),
					Players, NormalEncounter ? *UEnum::GetValueAsString(NormalEncounter->GetEncounterState()) : TEXT("none"),
					NormalEncounter ? NormalEncounter->GetRemainingEnemies() : -1, NormalWaveLivingSolo,
					NormalEnemy ? NormalEnemy->GetMaxHealth() : 0.0f, ExpectedNormalDuoMax,
					NormalDuoFraction, NormalBaselineFraction));
		}
		PublishedNormalDuoMaxHealth = ExpectedNormalDuoMax;
		PublishedNormalFraction = NormalBaselineFraction;
		PublishedNormalWaveLiving = NormalWaveLiving;
		PublishedNormalScaledCount = NormalScaledCount;
		PublishedBossDuoMaxHealth = ExpectedBossDuoMax;
		PublishedDeadEscortDuoMax = ExpectedDeadEscortDuoMax;
		PublishedBossWaveLiving = BossWaveLiving;
		PublishedBossScaledCount = BossWaveScaledCount;
		PublishedDuoMaxHealth = ExpectedDuoMax;
		PublishedStage = 1;
		State = 3;
		StateTime = 0.0f;
		ForceNetUpdate();
		LogStep(TEXT("client joined"), FString::Printf(TEXT("players=%d maxHealth=%.0f damage=%.2f"),
			Players, TargetEnemy->GetMaxHealth(), TargetEnemy->GetAttackDamage()));
		break;
	}
	case 3: // Wait for the client to check its replicated copy, then ask it to leave.
	{
		if (ClientAckStage < 1 && StateTime <= CoopScaleStageAckTimeoutSeconds)
		{
			break;
		}
		Check(ClientAckStage >= 1, TEXT("client observes 2-player enemy and normal-wave scaling on its copy"),
			FString::Printf(TEXT("ack=%d waited=%.2fs"), ClientAckStage, StateTime));
		PublishedStage = 2;
		State = 4;
		StateTime = 0.0f;
		ForceNetUpdate();
		LogStep(TEXT("client exit requested"), TEXT("stage 2 published"));
		break;
	}
	case 4: // Wait for the client controller to disconnect.
	{
		if (FindRemoteController() || GameMode->CountConnectedPlayers() != 1)
		{
			break;
		}
		State = 5;
		StateTime = 0.0f;
		LogStep(TEXT("client left"), FString::Printf(TEXT("players=%d"), GameMode->CountConnectedPlayers()));
		break;
	}
	case 5: // Check that health and damage returned to solo values.
	{
		if (!TargetEnemy || StateTime < CoopScaleLeaveSettleSeconds)
		{
			break;
		}
		const int32 Players = GameMode->CountConnectedPlayers();
		const float ExpectedSoloMax = ExpectedHealth(TargetEnemy, 1);
		const float ExpectedSoloDamage = ExpectedDamage(TargetEnemy, 1);
		const float Fraction = TargetEnemy->GetMaxHealth() > 0.0f
			? FMath::Clamp(TargetEnemy->GetHealth() / TargetEnemy->GetMaxHealth(), 0.0f, 1.0f) : 0.0f;
		const bool bHealthOk = Players == 1 && TargetEnemy->GetAppliedCoopPlayers() == 1
			&& FMath::IsNearlyEqual(TargetEnemy->GetMaxHealth(), ExpectedSoloMax, 0.01f)
			&& TargetEnemy->GetMaxHealth() < PublishedDuoMaxHealth - 0.5f
			&& FMath::IsNearlyEqual(Fraction, BaselineFraction, 0.01f);
		const bool bDamageOk = FMath::IsNearlyEqual(TargetEnemy->GetAttackDamage(), ExpectedSoloDamage, 0.01f);
		const float ExpectedDeadSoloMax = DeadEnemy ? ExpectedHealth(DeadEnemy, 1) : 0.0f;
		const bool bDeadOk = DeadEnemy && !DeadEnemy->IsAlive() && DeadEnemy->GetHealth() <= 0.0f
			&& DeadEnemy->GetAppliedCoopPlayers() == 1
			&& FMath::IsNearlyEqual(DeadEnemy->GetMaxHealth(), ExpectedDeadSoloMax, 0.01f);
		Check(bHealthOk, TEXT("Logout returns enemy health and keeps its fraction"),
			FString::Printf(TEXT("players=%d coop=%d maxHealth %.0f -> %.0f (expected %.0f) fraction %.3f -> %.3f health=%.1f"),
				Players, TargetEnemy->GetAppliedCoopPlayers(), PublishedDuoMaxHealth, TargetEnemy->GetMaxHealth(),
				ExpectedSoloMax, BaselineFraction, Fraction, TargetEnemy->GetHealth()));
		Check(bDamageOk, TEXT("Logout returns enemy damage"),
			FString::Printf(TEXT("damage %.2f -> %.2f (expected %.2f)"),
				ExpectedDamage(TargetEnemy, 2), TargetEnemy->GetAttackDamage(), ExpectedSoloDamage));
		Check(bDeadOk, TEXT("dead enemy stays dead when Logout refreshes enemy stats"),
			FString::Printf(TEXT("alive=%d health=%.1f maxHealth=%.0f expected=%.0f coop=%d"),
				DeadEnemy && DeadEnemy->IsAlive() ? 1 : 0, DeadEnemy ? DeadEnemy->GetHealth() : -1.0f,
				DeadEnemy ? DeadEnemy->GetMaxHealth() : 0.0f, ExpectedDeadSoloMax, DeadEnemy ? DeadEnemy->GetAppliedCoopPlayers() : 0));
		const float ExpectedNormalSoloAfter = NormalEnemy ? ExpectedHealth(NormalEnemy, 1) : 0.0f;
		const float NormalFractionAfter = NormalEnemy && NormalEnemy->GetMaxHealth() > 0.0f
			? FMath::Clamp(NormalEnemy->GetHealth() / NormalEnemy->GetMaxHealth(), 0.0f, 1.0f) : 0.0f;
		const int32 NormalLivingAfter = NormalEncounter ? NormalEncounter->GetRemainingEnemies() : -1;
		const int32 NormalScaledSoloAfter = NormalEncounter ? NormalEncounter->GetScaledWaveEnemyCount(0) : 0;
		const bool bNormalSoloAfterOk = NormalEnemy && NormalEnemy->IsAlive()
			&& NormalEnemy->GetAppliedCoopPlayers() == 1
			&& FMath::IsNearlyEqual(NormalEnemy->GetMaxHealth(), ExpectedNormalSoloAfter, 0.01f)
			&& NormalEnemy->GetMaxHealth() < PublishedNormalDuoMaxHealth - 0.5f
			&& FMath::IsNearlyEqual(NormalFractionAfter, NormalBaselineFraction, 0.01f)
			&& NormalEncounter && NormalEncounter->IsEncounterActive()
			&& NormalEncounter->GetEncounterState() == ESRAlienEncounterState::InWave
			&& NormalLivingAfter == PublishedNormalWaveLiving && NormalLivingAfter > 0
			&& NormalScaledSoloAfter == USRDifficultySettings::Get().GetCoopEnemyCount(5, 1)
			&& NormalScaledSoloAfter < PublishedNormalScaledCount;
		Check(bNormalSoloAfterOk, TEXT("Logout returns normal-wave health and keeps the active wave count"),
			FString::Printf(TEXT("state=%s maxHealth=%.0f expected=%.0f fraction=%.3f living=%d expected=%d scaled=%d duoScaled=%d"),
				NormalEncounter ? *UEnum::GetValueAsString(NormalEncounter->GetEncounterState()) : TEXT("none"),
				NormalEnemy ? NormalEnemy->GetMaxHealth() : 0.0f, ExpectedNormalSoloAfter, NormalFractionAfter,
				NormalLivingAfter, PublishedNormalWaveLiving, NormalScaledSoloAfter, PublishedNormalScaledCount));
		++CompletedCycles;
		if (CompletedCycles >= CoopScaleClientCycles)
		{
			State = 6;
			StateTime = 0.0f;
			WriteReport();
		}
		else
		{
			PublishedStage = 0;
			ClientAckStage = 0;
			State = 2;
			StateTime = 0.0f;
			ForceNetUpdate();
			LogStep(TEXT("next client window"), FString::Printf(TEXT("client %d of %d"),
				CompletedCycles + 1, CoopScaleClientCycles));
		}
		break;
	}
	default:
		break;
	}
}

ASRNetCoopScaleObserver::ASRNetCoopScaleObserver()
{
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.TickInterval = 0.0f;
}

void ASRNetCoopScaleObserver::LogStep(const FString& Step, const FString& Detail)
{
	const FString Line = FString::Printf(TEXT("STEP  %5.2fs  %-24s %s"), TotalTime, *Step, *Detail);
	Results.Add(Line);
	UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[NetCoopScaleObserve] %s"), *Line);
}

void ASRNetCoopScaleObserver::Check(bool bCondition, const FString& Step, const FString& Detail)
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
		UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[NetCoopScaleObserve] %s"), *Line);
	}
	else
	{
		UE_LOG(LogAetherwakeEmpires, Error, TEXT("[NetCoopScaleObserve] %s"), *Line);
	}
}

void ASRNetCoopScaleObserver::Finish()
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
	UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[NetCoopScaleObserve] %s"), *Summary);
	const FString Path = FPaths::ProjectSavedDir() / TEXT("NetCoopScaleClientReport.txt");
	FFileHelper::SaveStringToFile(FString::Join(Lines, TEXT("\n")) + TEXT("\n"), *Path);
	if (APlayerController* PC = UGameplayStatics::GetPlayerController(this, 0))
	{
		UKismetSystemLibrary::QuitGame(this, PC, EQuitPreference::Quit, false);
	}
}

float ASRNetCoopScaleObserver::ExpectedHealth(const ASREnemyCharacter* Enemy, int32 Players) const
{
	return ExpectedEnemyHealth(Enemy, Players);
}

void ASRNetCoopScaleObserver::AckStage(int32 Stage)
{
	AckedStage = Stage;
	WaitTime = 0.0f;
	if (HostTest)
	{
		HostTest->ServerStageAcked(Stage);
	}
	LogStep(TEXT("stage acked"), FString::Printf(TEXT("stage %d"), Stage));
}

void ASRNetCoopScaleObserver::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	if (bFinished)
	{
		return;
	}
	TotalTime += DeltaSeconds;

	if (!HostTest)
	{
		for (TActorIterator<ASRNetCoopScaleTest> It(GetWorld()); It; ++It)
		{
			HostTest = *It;
			break;
		}
	}
	if (!HostTest)
	{
		if (TotalTime > CoopScaleClientTimeoutSeconds)
		{
			Check(false, TEXT("client sees the replicated co-op scaling test actor"), TEXT("timeout"));
			Finish();
		}
		return;
	}
	if (!bSimulatedLinkApplied)
	{
		if (APlayerController* LocalPC = UGameplayStatics::GetPlayerController(this, 0))
		{
			if (LocalPC->GetNetConnection())
			{
				bSimulatedLinkApplied = true;
				SRApplySimulatedLink(LocalPC, TEXT("SRLoss="), TEXT("SRLag="), TEXT("client link"),
					[this](const FString& Step, const FString& Detail) { LogStep(Step, Detail); });
			}
		}
	}

	if (TotalTime > CoopScaleClientTimeoutSeconds)
	{
		Check(false, TEXT("client co-op scaling check finishes in time"),
			FString::Printf(TEXT("timeout after %.1fs acked=%d"), TotalTime, AckedStage));
		Finish();
		return;
	}

	const int32 HostStage = HostTest->GetPublishedStage();
	if (HostStage >= 2 && AckedStage >= 1)
	{
		Check(true, TEXT("client leaves when the host requests it"), TEXT("disconnecting to test leave scaling"));
		Finish();
		return;
	}
	if (HostStage >= 1 && AckedStage < 1)
	{
		WaitTime += DeltaSeconds;
		ASREnemyCharacter* Enemy = HostTest->GetTargetEnemy();
		ASREnemyCharacter* DeadEnemy = HostTest->GetDeadEnemy();
		const float DuoMax = HostTest->GetPublishedDuoMaxHealth();
		const float BaselineFraction = HostTest->GetPublishedBaselineFraction();
		const float DuoHealth = DuoMax * BaselineFraction;
		const float EnemyMax = Enemy ? Enemy->GetMaxHealth() : 0.0f;
		const float EnemyHealth = Enemy ? Enemy->GetHealth() : 0.0f;
		const float EnemyFraction = EnemyMax > 0.0f ? EnemyHealth / EnemyMax : 0.0f;
		const bool bDeadReady = DeadEnemy && !DeadEnemy->IsAlive() && DeadEnemy->GetHealth() <= 0.0f
			&& FMath::IsNearlyEqual(DeadEnemy->GetMaxHealth(), DuoMax, 0.01f);
		ASREnemyCharacter* Boss = HostTest->GetBossEnemy();
		ASREnemyCharacter* DeadEscort = HostTest->GetDeadEscort();
		ASRAlienWaveSpawner* Wave = HostTest->GetBossEncounter();
		const ESRBossPhase BossPhase = HostTest->GetPublishedBossPhase();
		const float BossDuoMax = HostTest->GetPublishedBossDuoMaxHealth();
		const float BossFraction = HostTest->GetPublishedBossFraction();
		const float DeadEscortDuoMax = HostTest->GetPublishedDeadEscortDuoMax();
		const int32 BossWaveLiving = HostTest->GetPublishedBossWaveLiving();
		const int32 BossScaledCount = HostTest->GetPublishedBossScaledCount();
		const int32 ExpectedBossScaledCount = USRDifficultySettings::Get().GetCoopEnemyCount(5, 2);
		ASRAlienWaveSpawner* NormalWave = HostTest->GetNormalEncounter();
		ASREnemyCharacter* NormalEnemy = HostTest->GetNormalEnemy();
		const float NormalDuoMax = HostTest->GetPublishedNormalDuoMaxHealth();
		const float NormalFraction = HostTest->GetPublishedNormalFraction();
		const int32 NormalWaveLiving = HostTest->GetPublishedNormalWaveLiving();
		const int32 NormalScaledCount = HostTest->GetPublishedNormalScaledCount();
		const int32 ExpectedNormalScaledCount = USRDifficultySettings::Get().GetCoopEnemyCount(5, 2);
		const TArray<TObjectPtr<ASREnemyCharacter>>& NormalCopies = HostTest->GetNormalWaveEnemies();
		TSet<ASREnemyCharacter*> NormalCopySet;
		int32 ClientNormalWaveLiving = 0;
		int32 NormalHealthMismatches = 0;
		for (const TObjectPtr<ASREnemyCharacter>& Entry : NormalCopies)
		{
			ASREnemyCharacter* Copy = Entry;
			if (!IsValid(Copy) || !Copy->IsAlive())
			{
				continue;
			}
			NormalCopySet.Add(Copy);
			++ClientNormalWaveLiving;
			if (!FMath::IsNearlyEqual(Copy->GetMaxHealth(), ExpectedHealth(Copy, 2), 0.01f))
			{
				++NormalHealthMismatches;
			}
		}
		int32 ClientBossWaveLiving = 0;
		for (TActorIterator<ASREnemyCharacter> It(GetWorld()); It; ++It)
		{
			if (IsValid(*It) && It->IsAlive() && *It != Enemy && !NormalCopySet.Contains(*It))
			{
				++ClientBossWaveLiving;
			}
		}
		const float NormalNowMax = NormalEnemy ? NormalEnemy->GetMaxHealth() : 0.0f;
		const float NormalNowFraction = NormalEnemy && NormalNowMax > 0.0f
			? NormalEnemy->GetHealth() / NormalNowMax : 0.0f;
		const bool bNormalHealthReady = NormalEnemy && NormalEnemy->IsAlive()
			&& FMath::IsNearlyEqual(NormalNowMax, NormalDuoMax, 0.01f)
			&& FMath::IsNearlyEqual(NormalNowFraction, NormalFraction, 0.01f)
			&& NormalCopies.Num() >= NormalWaveLiving && NormalHealthMismatches == 0;
		const bool bNormalCountReady = NormalWave && NormalWave->IsEncounterActive()
			&& NormalWave->GetEncounterState() == ESRAlienEncounterState::InWave
			&& NormalWave->GetRemainingEnemies() == NormalWaveLiving
			&& ClientNormalWaveLiving == NormalWaveLiving && NormalWaveLiving > 0
			&& NormalScaledCount == ExpectedNormalScaledCount && NormalScaledCount > ClientNormalWaveLiving;
		const bool bNormalReady = bNormalHealthReady && bNormalCountReady;
		const float BossNowMax = Boss ? Boss->GetMaxHealth() : 0.0f;
		const float BossNowFraction = Boss && BossNowMax > 0.0f ? Boss->GetHealth() / BossNowMax : 0.0f;
		const bool bBossReady = Boss && Boss->IsAlive() && Boss->GetBossPhase() == BossPhase
			&& FMath::IsNearlyEqual(BossNowMax, BossDuoMax, 0.01f)
			&& FMath::IsNearlyEqual(BossNowFraction, BossFraction, 0.01f)
			&& DeadEscort && !DeadEscort->IsAlive() && DeadEscort->GetHealth() <= 0.0f
			&& FMath::IsNearlyEqual(DeadEscort->GetMaxHealth(), DeadEscortDuoMax, 0.01f)
			&& Wave && Wave->GetRemainingEnemies() == BossWaveLiving
			&& ClientBossWaveLiving == BossWaveLiving && BossWaveLiving > 0
			&& BossScaledCount == ExpectedBossScaledCount && BossScaledCount > ClientBossWaveLiving;
		const bool bReady = Enemy && FMath::IsNearlyEqual(EnemyMax, DuoMax, 0.01f)
			&& FMath::IsNearlyEqual(EnemyHealth, DuoHealth, 0.5f) && bDeadReady && bBossReady && bNormalReady;
		if (!bReady && WaitTime < CoopScaleClientWaitSeconds)
		{
			return;
		}
		Check(Enemy && FMath::IsNearlyEqual(EnemyMax, DuoMax, 0.01f)
			&& FMath::IsNearlyEqual(EnemyHealth, DuoHealth, 0.5f),
			TEXT("client sees the enemy with 2-player health after it joins"),
			FString::Printf(TEXT("enemy=%s maxHealth=%.0f expected=%.0f health=%.1f expected=%.1f soloMax=%.0f"),
				Enemy ? *Enemy->GetName() : TEXT("none"), EnemyMax, DuoMax, EnemyHealth, DuoHealth,
				HostTest->GetPublishedSoloMaxHealth()));
		Check(Enemy && FMath::IsNearlyEqual(EnemyFraction, BaselineFraction, 0.01f),
			TEXT("client sees the same health fraction after the join"),
			FString::Printf(TEXT("fraction=%.3f expected=%.3f"), EnemyFraction, BaselineFraction));
		Check(bDeadReady, TEXT("client sees the dead enemy stay dead after the join"),
			FString::Printf(TEXT("dead=%s alive=%d health=%.1f maxHealth=%.0f expected=%.0f"),
				DeadEnemy ? *DeadEnemy->GetName() : TEXT("none"), DeadEnemy && DeadEnemy->IsAlive() ? 1 : 0,
				DeadEnemy ? DeadEnemy->GetHealth() : -1.0f, DeadEnemy ? DeadEnemy->GetMaxHealth() : 0.0f, DuoMax));
		Check(bNormalHealthReady,
			TEXT("joining client sees the normal-wave enemy with 2-player health and kept fraction"),
			FString::Printf(TEXT("enemy=%s alive=%d maxHealth=%.0f expected=%.0f fraction=%.3f expected=%.3f copies=%d mismatches=%d"),
				NormalEnemy ? *NormalEnemy->GetName() : TEXT("none"), NormalEnemy && NormalEnemy->IsAlive() ? 1 : 0,
				NormalNowMax, NormalDuoMax, NormalNowFraction, NormalFraction, NormalCopies.Num(), NormalHealthMismatches));
		Check(bNormalCountReady,
			TEXT("joining client sees the normal-wave count and 2-player scaled count"),
			FString::Printf(TEXT("state=%s living=%d expected=%d remaining=%d scaled=%d expectedScaled=%d"),
				NormalWave ? *UEnum::GetValueAsString(NormalWave->GetEncounterState()) : TEXT("none"),
				ClientNormalWaveLiving, NormalWaveLiving, NormalWave ? NormalWave->GetRemainingEnemies() : -1,
				NormalScaledCount, ExpectedNormalScaledCount));
		Check(Boss && Boss->IsAlive() && Boss->GetBossPhase() == BossPhase && BossPhase == ESRBossPhase::Phase2
			&& FMath::IsNearlyEqual(BossNowMax, BossDuoMax, 0.01f)
			&& FMath::IsNearlyEqual(BossNowFraction, BossFraction, 0.01f),
			TEXT("joining client sees the boss in Phase2 with 2-player health"),
			FString::Printf(TEXT("boss=%s alive=%d phase=%s maxHealth=%.0f expected=%.0f fraction=%.3f expected=%.3f"),
				Boss ? *Boss->GetName() : TEXT("none"), Boss && Boss->IsAlive() ? 1 : 0,
				Boss ? *UEnum::GetValueAsString(Boss->GetBossPhase()) : TEXT("none"),
				BossNowMax, BossDuoMax, BossNowFraction, BossFraction));
		Check(Wave && ClientBossWaveLiving == BossWaveLiving && Wave->GetRemainingEnemies() == BossWaveLiving
			&& BossWaveLiving > 0,
			TEXT("joining client sees the boss wave enemy count"),
			FString::Printf(TEXT("living=%d expected=%d remaining=%d"),
				ClientBossWaveLiving, BossWaveLiving, Wave ? Wave->GetRemainingEnemies() : -1));
		Check(BossScaledCount == ExpectedBossScaledCount && BossScaledCount > ClientBossWaveLiving,
			TEXT("joining client sees the 2-player scaled boss wave count"),
			FString::Printf(TEXT("scaled=%d expected=%d living=%d"),
				BossScaledCount, ExpectedBossScaledCount, ClientBossWaveLiving));
		Check(DeadEscort && !DeadEscort->IsAlive() && DeadEscort->GetHealth() <= 0.0f
			&& FMath::IsNearlyEqual(DeadEscort->GetMaxHealth(), DeadEscortDuoMax, 0.01f),
			TEXT("joining client sees the dead boss-wave escort stay dead"),
			FString::Printf(TEXT("escort=%s alive=%d health=%.1f maxHealth=%.0f expected=%.0f"),
				DeadEscort ? *DeadEscort->GetName() : TEXT("none"), DeadEscort && DeadEscort->IsAlive() ? 1 : 0,
				DeadEscort ? DeadEscort->GetHealth() : -1.0f, DeadEscort ? DeadEscort->GetMaxHealth() : 0.0f,
				DeadEscortDuoMax));
		const bool bJoinBossWaveOk = Enemy && FMath::IsNearlyEqual(EnemyMax, DuoMax, 0.01f)
			&& FMath::IsNearlyEqual(EnemyHealth, DuoHealth, 0.5f) && bDeadReady && bNormalReady
			&& Boss && Boss->IsAlive() && Boss->GetBossPhase() == BossPhase && BossPhase == ESRBossPhase::Phase2
			&& FMath::IsNearlyEqual(BossNowMax, BossDuoMax, 0.01f)
			&& FMath::IsNearlyEqual(BossNowFraction, BossFraction, 0.01f)
			&& Wave && ClientBossWaveLiving == BossWaveLiving && Wave->GetRemainingEnemies() == BossWaveLiving
			&& BossWaveLiving > 0 && BossScaledCount == ExpectedBossScaledCount && BossScaledCount > ClientBossWaveLiving
			&& DeadEscort && !DeadEscort->IsAlive() && DeadEscort->GetHealth() <= 0.0f
			&& FMath::IsNearlyEqual(DeadEscort->GetMaxHealth(), DeadEscortDuoMax, 0.01f);
		Check(bJoinBossWaveOk,
			TEXT("joining or reconnecting client sees enemy count, boss phase, health and dead enemies"),
			FString::Printf(TEXT("living=%d expected=%d scaled=%d bossPhase=%s bossHealth=%.0f expected=%.0f deadAlive=%d deadHealth=%.1f"),
				ClientBossWaveLiving, BossWaveLiving, BossScaledCount,
				Boss ? *UEnum::GetValueAsString(Boss->GetBossPhase()) : TEXT("none"),
				BossNowMax, BossDuoMax, DeadEscort && DeadEscort->IsAlive() ? 1 : 0,
				DeadEscort ? DeadEscort->GetHealth() : -1.0f));
		AckStage(1);
	}
}
