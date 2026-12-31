#include "Tests/SRNetCoopScaleTest.h"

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
	constexpr float CoopScaleHostTimeoutSeconds = 90.0f;
	constexpr float CoopScaleClientTimeoutSeconds = 40.0f;
	constexpr float CoopScaleStageAckTimeoutSeconds = 8.0f;
	constexpr float CoopScaleJoinSettleSeconds = 0.75f;
	constexpr float CoopScaleLeaveSettleSeconds = 0.5f;
	constexpr float CoopScaleClientWaitSeconds = 5.0f;
	constexpr float CoopScaleDamageFraction = 0.40f;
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
		LogStep(TEXT("solo enemies spawned"), FString::Printf(TEXT("enemy=%s maxHealth=%.0f health=%.0f damage=%.1f dead=%s"),
			*TargetEnemy->GetName(), TargetEnemy->GetMaxHealth(), TargetEnemy->GetHealth(), TargetEnemy->GetAttackDamage(),
			DeadEnemy ? *DeadEnemy->GetName() : TEXT("none")));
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
		PublishedSoloMaxHealth = ExpectedSoloMax;
		PublishedBaselineFraction = BaselineFraction;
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
		Check(ClientAckStage >= 1, TEXT("client observes the 2-player enemy health on its copy"),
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
		State = 6;
		StateTime = 0.0f;
		WriteReport();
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

	if (TotalTime > CoopScaleClientTimeoutSeconds)
	{
		Check(false, TEXT("client co-op scaling check finishes in time"),
			FString::Printf(TEXT("timeout after %.1fs acked=%d"), TotalTime, AckedStage));
		Finish();
		return;
	}

	const int32 HostStage = HostTest->GetPublishedStage();
	if (HostStage >= 2)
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
		const bool bReady = Enemy && FMath::IsNearlyEqual(EnemyMax, DuoMax, 0.01f)
			&& FMath::IsNearlyEqual(EnemyHealth, DuoHealth, 0.5f) && bDeadReady;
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
		AckStage(1);
	}
}
