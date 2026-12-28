#include "Tests/SRNetActiveReloadTest.h"

#include "AetherwakeEmpires.h"
#include "Cover/SRCoverComponent.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Game/SRShootTarget.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerController.h"
#include "HAL/PlatformMisc.h"
#include "Kismet/KismetSystemLibrary.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Net/UnrealNetwork.h"
#include "Game/SRPlayerState.h"
#include "Player/SRMarineCharacter.h"
#include "SRTunables.h"
#include "Tests/SRNetTestSwitch.h"
#include "Tests/SRTestWeapons.h"
#include "Weapons/SRWeaponBase.h"

ASRNetActiveReloadTest::ASRNetActiveReloadTest()
{
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.TickInterval = 0.0f;
	bReplicates = true;
	bAlwaysRelevant = true;
}

void ASRNetActiveReloadTest::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);
	DOREPLIFETIME(ASRNetActiveReloadTest, CommandSeq);
	DOREPLIFETIME(ASRNetActiveReloadTest, CommandedCase);
	DOREPLIFETIME(ASRNetActiveReloadTest, bAllCasesDone);
}

void ASRNetActiveReloadTest::BeginPlay()
{
	Super::BeginPlay();
	Results.Reset();
	bFocusedClockTest = FParse::Param(FCommandLine::Get(), TEXT("SRActiveReloadClockTest"));
	bLateRulingTest = FParse::Param(FCommandLine::Get(), TEXT("SRActiveReloadLateRulingTest"));
	UE_LOG(LogAetherwakeEmpires, Warning,
		TEXT("[ActiveReloadHost] %s starting, waiting for the client."),
		bFocusedClockTest ? TEXT("focused active reload clock test") : TEXT("active reload test"));
}

APlayerController* ASRNetActiveReloadTest::FindLocalController() const
{
	UWorld* World = GetWorld();
	if (!World)
	{
		return nullptr;
	}
	for (FConstPlayerControllerIterator It = World->GetPlayerControllerIterator(); It; ++It)
	{
		APlayerController* PC = It->Get();
		if (PC && PC->IsLocalController() && PC->GetLocalPlayer() != nullptr)
		{
			return PC;
		}
	}
	return nullptr;
}

ASRMarineCharacter* ASRNetActiveReloadTest::FindHostMarine() const
{
	APlayerController* LocalPC = FindLocalController();
	return LocalPC ? Cast<ASRMarineCharacter>(LocalPC->GetPawn()) : nullptr;
}

ASRMarineCharacter* ASRNetActiveReloadTest::FindOtherMarine() const
{
	UWorld* World = GetWorld();
	if (!World)
	{
		return nullptr;
	}
	ASRMarineCharacter* Host = FindHostMarine();
	for (TActorIterator<ASRMarineCharacter> It(World); It; ++It)
	{
		if (*It != Host && It->GetController())
		{
			return *It;
		}
	}
	return nullptr;
}

void ASRNetActiveReloadTest::ApplyHostNetSettings()
{
	if (bHostNetApplied)
	{
		return;
	}
	APlayerController* HostPC = FindLocalController();
	if (!HostPC)
	{
		return;
	}
	bHostNetApplied = true;
	int32 HostLoss = 0;
	if (FParse::Value(FCommandLine::Get(), TEXT("SRHostLoss="), HostLoss) && HostLoss > 0)
	{
		HostPC->ConsoleCommand(FString::Printf(TEXT("Net PktLoss=%d"), HostLoss));
		UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[ActiveReloadHost] host link packet loss %d percent"), HostLoss);
	}
	int32 HostLag = 0;
	if (FParse::Value(FCommandLine::Get(), TEXT("SRHostLag="), HostLag) && HostLag > 0)
	{
		const FString LagReply = HostPC->ConsoleCommand(FString::Printf(TEXT("Net PktLag=%d"), HostLag));
		HostPC->ConsoleCommand(FString::Printf(TEXT("Net PktLagVariance=%d"), FMath::Max(1, HostLag / 4)));
		UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[ActiveReloadHost] host link latency %d ms: %s"),
			HostLag, *LagReply.TrimStartAndEnd());
	}
}

FRotator ASRNetActiveReloadTest::AimAtTarget() const
{
	if (!Target || !ClientMarine || !ClientWeapon.IsValid())
	{
		return FRotator::ZeroRotator;
	}
	const FVector Eye = ClientMarine->GetPawnViewLocation();
	const FVector Centre = Target->GetComponentsBoundingBox(true).GetCenter();
	return (Centre - Eye).Rotation();
}

void ASRNetActiveReloadTest::FireOneRoundAtTarget()
{
	ASRWeaponBase* Weapon = ClientWeapon.Get();
	if (!Weapon || !Target)
	{
		return;
	}
	const FRotator Aim = AimAtTarget();
	Weapon->StartFire(&Aim, false);
	Weapon->StopFire();
	Weapon->ForceNetUpdate();
}

FString ASRNetActiveReloadTest::CaseLabel() const
{
	switch (CaseIndex)
	{
	case 1: return TEXT("early");
	case 2: return TEXT("late");
	case 3: return TEXT("perfect");
	default: return TEXT("none");
	}
}

void ASRNetActiveReloadTest::LogLine(const FString& Line)
{
	Results.Add(Line);
	UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[ActiveReloadHost] %s"), *Line);
}

void ASRNetActiveReloadTest::Check(bool bCondition, const FString& Step, const FString& Detail)
{
	++Checks;
	const FString Line = FString::Printf(TEXT("%s  %-46s %s"), bCondition ? TEXT("PASS") : TEXT("FAIL"), *Step, *Detail);
	Results.Add(Line);
	if (bCondition)
	{
		UE_LOG(LogAetherwakeEmpires, Log, TEXT("[ActiveReloadHost] %s"), *Line);
	}
	else
	{
		++Failures;
		UE_LOG(LogAetherwakeEmpires, Error, TEXT("[ActiveReloadHost] %s"), *Line);
	}
}

void ASRNetActiveReloadTest::AdvanceToNextCase()
{
	bCaseOutcomeChecked = false;
	if (CaseIndex < 3)
	{
		++CaseIndex;
		Stage = EStage::PrepareAmmo;
		StageTime = 0.0f;
		return;
	}
	bAllCasesDone = true;
	ForceNetUpdate();
	Stage = EStage::WaitDone;
	StageTime = 0.0f;
	UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[ActiveReloadHost] all cases done, holding for the client report."));
}

void ASRNetActiveReloadTest::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	if (bFinished || HasAuthority() == false)
	{
		return;
	}

	TotalTime += DeltaSeconds;
	StageTime += DeltaSeconds;
	ApplyHostNetSettings();

	if (TotalTime > 120.0f)
	{
		Check(false, TEXT("active reload test completes"), TEXT("timeout after 120 s"));
		Finish();
		return;
	}

	if (!ClientMarine)
	{
		ClientMarine = FindOtherMarine();
		if (!ClientMarine)
		{
			if (TotalTime > 30.0f)
			{
				Check(false, TEXT("client joined"), TEXT("no second player after 30 s"));
				Finish();
			}
			return;
		}
	}

	if (!bClientPrepared)
	{
		USRCoverComponent* Cover = ClientMarine->GetCoverComponent();
		if (Cover)
		{
			Cover->ExitCover();
		}
		if (UCharacterMovementComponent* Move = ClientMarine->GetCharacterMovement())
		{
			Move->StopMovementImmediately();
			Move->SetMovementMode(MOVE_Walking);
		}
		if (ASRMarineCharacter* HostPawn = FindHostMarine())
		{
			HostPawn->SetActorLocation(FVector(200.0f, 600.0f, 98.0f), false, nullptr, ETeleportType::TeleportPhysics);
		}
		ClientMarine->SetActorLocation(FVector(-700.0f, 0.0f, 100.0f), false, nullptr, ETeleportType::TeleportPhysics);
		ClientMarine->SetActorRotation(FRotator(0.0f, 180.0f, 0.0f));
		if (AController* AimController = ClientMarine->GetController())
		{
			AimController->SetControlRotation(FRotator(0.0f, 180.0f, 0.0f));
		}

		UWorld* World = GetWorld();
		if (World)
		{
			float BestY = 100000.0f;
			for (TActorIterator<ASRShootTarget> It(World); It; ++It)
			{
				const float AbsY = FMath::Abs(It->GetActorLocation().Y);
				if (AbsY < BestY)
				{
					BestY = AbsY;
					Target = *It;
				}
			}
		}
		if (Target)
		{
			Target->MaxHealth = 1000.0f;
			Target->RockAngleDegrees = 0.0f;
			Target->Respawn();
			Target->StopHitReaction();
		}
		ClientWeapon = ClientMarine->GetEquippedWeapon();
		if (ASRWeaponBase* Weapon = ClientWeapon.Get())
		{
			SRSetTestSpreadEnabled(Weapon, false);
		}
		UE_LOG(LogAetherwakeEmpires, Warning,
			TEXT("[ActiveReloadHost] prepared client at %s, target %s, client weapon %s"),
			*ClientMarine->GetActorLocation().ToCompactString(),
			Target ? *Target->GetActorNameOrLabel() : TEXT("none"),
			ClientWeapon.IsValid() ? *ClientWeapon->GetName() : TEXT("none"));
		bClientPrepared = true;
		SetupDelay = 0.0f;
		Stage = EStage::PrepareAmmo;
		StageTime = 0.0f;
		return;
	}

	// Give the client observer time to apply its link settings and see the prepared pawn.
	if (Stage == EStage::PrepareAmmo && SetupDelay < 1.0f)
	{
		SetupDelay += DeltaSeconds;
		return;
	}

	ASRWeaponBase* Weapon = ClientMarine->GetEquippedWeapon();
	if (!Weapon)
	{
		return;
	}
	if (ClientWeapon.Get() != Weapon)
	{
		ClientWeapon = Weapon;
		SRSetTestSpreadEnabled(Weapon, false);
	}

	if (bFocusedClockTest)
	{
		TickFocusedClock(DeltaSeconds, Weapon);
		return;
	}
	if (bLateRulingTest)
	{
		TickLateRuling(DeltaSeconds, Weapon);
		return;
	}

	const USRTunables& Settings = USRTunables::Get();
	const float BaseReload = FMath::Max(0.15f, Weapon->GetStats().ReloadTime);
	const float PerfectTotal = BaseReload * Settings.ActiveReloadPerfectReloadScale;
	const float MissTotal = BaseReload + Settings.ActiveReloadMissPenalty;
	const float BaseDamage = Weapon->GetStats().Damage;
	const float PerfectDamage = BaseDamage * Settings.ActiveReloadPerfectDamageBonus;
	const int32 Magazine = Weapon->GetMagazineSize();

	switch (Stage)
	{
	case EStage::PrepareAmmo:
	{
		if (!Target)
		{
			Check(false, TEXT("target board exists"), TEXT("no board found"));
			Finish();
			return;
		}
		if (CaseIndex == 0)
		{
			CaseIndex = 1;
		}
		if (Weapon->IsReloading() || Weapon->GetActiveReloadPhase() != ESRActiveReloadPhase::Idle)
		{
			return;
		}
		if (Weapon->GetCurrentAmmo() >= Magazine)
		{
			FireOneRoundAtTarget();
		}
		++CommandSeq;
		CommandedCase = CaseIndex;
		ForceNetUpdate();
		UE_LOG(LogAetherwakeEmpires, Warning,
			TEXT("[ActiveReloadHost] case %d (%s) command seq %d: server ammo %d, base reload %.3f s, perfect total %.3f s, miss total %.3f s"),
			CaseIndex, *CaseLabel(), CommandSeq, Weapon->GetCurrentAmmo(), BaseReload, PerfectTotal, MissTotal);
		Stage = EStage::WaitReloadStart;
		StageTime = 0.0f;
		return;
	}
	case EStage::WaitReloadStart:
	{
		if (Weapon->IsReloading())
		{
			ReloadStartTime = TotalTime;
			Stage = EStage::WaitOutcome;
			StageTime = 0.0f;
			UE_LOG(LogAetherwakeEmpires, Warning,
				TEXT("[ActiveReloadHost] case %d (%s) server reload started at %.3f s"),
				CaseIndex, *CaseLabel(), ReloadStartTime);
		}
		else if (StageTime > 15.0f)
		{
			Check(false, *FString::Printf(TEXT("%s press starts a server reload"), *CaseLabel()),
				TEXT("server reload did not start within 15 s"));
			Finish();
		}
		return;
	}
	case EStage::WaitOutcome:
	{
		const ESRActiveReloadResult Outcome = Weapon->GetActiveReloadOutcome();
		if (Outcome != ESRActiveReloadResult::None && !bCaseOutcomeChecked)
		{
			bCaseOutcomeChecked = true;
			OutcomeElapsed = TotalTime - ReloadStartTime;
			const float TotalDuration = Weapon->GetActiveReloadDuration();
			const float Remaining = Weapon->GetActiveReloadRemaining();
			const float Multiplier = Weapon->GetDamageMultiplier();
			const float Tolerance = Weapon->GetActiveReloadLatencyTolerance();
			const float OpenTime = BaseReload * FMath::Clamp(Settings.ActiveReloadWindowOpen, 0.05f, 0.95f);
			const bool bPerfectCase = CaseIndex == 3;
			const ESRActiveReloadResult ExpectedOutcome = bPerfectCase ? ESRActiveReloadResult::Perfect : ESRActiveReloadResult::Miss;
			const float ExpectedTotal = bPerfectCase ? PerfectTotal : MissTotal;
			const float ExpectedMultiplier = bPerfectCase ? Settings.ActiveReloadPerfectDamageBonus : 1.0f;

			UE_LOG(LogAetherwakeEmpires, Warning,
				TEXT("[ActiveReloadHost] case %d (%s) outcome=%s total=%.3f remaining=%.3f elapsed=%.3f window=[%.3f, %.3f] tolerance=%.3f multiplier=%.3f"),
				CaseIndex, *CaseLabel(), Outcome == ESRActiveReloadResult::Perfect ? TEXT("Perfect") : TEXT("Miss"),
				TotalDuration, Remaining, OutcomeElapsed, OpenTime, OpenTime + Settings.ActiveReloadWindowWidth, Tolerance, Multiplier);

			if (bPerfectCase)
			{
				Check(Outcome == ExpectedOutcome, TEXT("perfect press gets perfect ruling"),
					FString::Printf(TEXT("outcome %s, server elapsed %.3f s, total %.3f s, remaining %.3f s, multiplier %.2f"),
						Outcome == ESRActiveReloadResult::Perfect ? TEXT("Perfect") : TEXT("Miss"),
						OutcomeElapsed, TotalDuration, Remaining, Multiplier));
				Check(FMath::Abs(TotalDuration - ExpectedTotal) <= 0.002f && FMath::Abs(Multiplier - ExpectedMultiplier) <= 0.001f,
					TEXT("perfect ruling sets short reload and damage bonus"),
					FString::Printf(TEXT("total %.3f s (expected %.3f s), damage multiplier %.2f (expected %.2f)"),
						TotalDuration, ExpectedTotal, Multiplier, ExpectedMultiplier));
			}
			else
			{
				Check(Outcome == ExpectedOutcome, *FString::Printf(TEXT("%s press gets miss penalty"), *CaseLabel()),
					FString::Printf(TEXT("outcome %s, server elapsed %.3f s, window [%.3f, %.3f] s, total %.3f s, multiplier %.2f"),
						Outcome == ESRActiveReloadResult::Perfect ? TEXT("Perfect") : TEXT("Miss"),
						OutcomeElapsed, OpenTime, OpenTime + Settings.ActiveReloadWindowWidth, TotalDuration, Multiplier));
				Check(FMath::Abs(TotalDuration - ExpectedTotal) <= 0.002f && FMath::Abs(Multiplier - ExpectedMultiplier) <= 0.001f,
					*FString::Printf(TEXT("%s press sets miss reload time on server"), *CaseLabel()),
					FString::Printf(TEXT("total %.3f s (expected %.3f s = base %.3f + penalty %.3f), damage multiplier %.2f"),
						TotalDuration, ExpectedTotal, BaseReload, Settings.ActiveReloadMissPenalty, Multiplier));
			}
			Stage = EStage::WaitReloadEnd;
			StageTime = 0.0f;
		}
		else if (Outcome == ESRActiveReloadResult::None && !Weapon->IsReloading())
		{
			Check(false, *FString::Printf(TEXT("%s press gets a server ruling"), *CaseLabel()),
				FString::Printf(TEXT("reliable press arrived after the base reload ended: reload lasted %.3f s, outcome None"),
					TotalTime - ReloadStartTime));
			Finish();
			return;
		}
		else if (StageTime > 15.0f)
		{
			Check(false, *FString::Printf(TEXT("%s press gets a server ruling"), *CaseLabel()),
				TEXT("no server active reload ruling within 15 s"));
			Finish();
		}
		return;
	}
	case EStage::WaitReloadEnd:
	{
		if (!Weapon->IsReloading())
		{
			ActualReloadDuration = TotalTime - ReloadStartTime;
			const int32 AmmoNow = Weapon->GetCurrentAmmo();
			const bool bPerfectCase = CaseIndex == 3;
			UE_LOG(LogAetherwakeEmpires, Warning,
				TEXT("[ActiveReloadHost] case %d (%s) server reload end: actual %.3f s, ammo %d / %d, multiplier %.2f"),
				CaseIndex, *CaseLabel(), ActualReloadDuration, AmmoNow, Magazine, Weapon->GetDamageMultiplier());
			if (bPerfectCase)
			{
				PerfectReloadActual = ActualReloadDuration;
				// A press RPC can arrive late under packet loss. The server must still finish
				// before the base reload time, and well before a miss reload.
				const bool bShortened = ActualReloadDuration < BaseReload - 0.05f;
				Check(bShortened, TEXT("perfect press shortens the server reload"),
					FString::Printf(TEXT("actual %.3f s, perfect total %.3f s, base %.3f s, miss %.3f s, limit %.3f s"),
						ActualReloadDuration, PerfectTotal, BaseReload, MissTotal, BaseReload - 0.05f));
				Check(EarlyReloadActual > 0.0f && LateReloadActual > 0.0f
					&& PerfectReloadActual < EarlyReloadActual - 0.2f
					&& PerfectReloadActual < LateReloadActual - 0.2f,
					TEXT("perfect reload is shorter than both miss reloads"),
					FString::Printf(TEXT("early %.3f s, late %.3f s, perfect %.3f s"),
						EarlyReloadActual, LateReloadActual, PerfectReloadActual));
				Stage = EStage::CheckDamage;
				StageTime = 0.0f;
			}
			else
			{
				if (CaseIndex == 1)
				{
					EarlyReloadActual = ActualReloadDuration;
				}
				else
				{
					LateReloadActual = ActualReloadDuration;
				}
				const bool bMissDuration = ActualReloadDuration >= MissTotal - 0.12f
					&& ActualReloadDuration <= MissTotal + 0.15f;
				Check(bMissDuration, *FString::Printf(TEXT("%s press reload lasts miss duration on server"), *CaseLabel()),
					FString::Printf(TEXT("actual %.3f s, expected %.3f s (base %.3f + penalty %.3f), margin %.2f s"),
						ActualReloadDuration, MissTotal, BaseReload, Settings.ActiveReloadMissPenalty, 0.15f));
				Check(AmmoNow == Magazine, *FString::Printf(TEXT("%s press reload refills the magazine"), *CaseLabel()),
					FString::Printf(TEXT("ammo %d / %d"), AmmoNow, Magazine));
				Stage = EStage::WaitNextCase;
				StageTime = 0.0f;
			}
		}
		else if (StageTime > 15.0f)
		{
			Check(false, *FString::Printf(TEXT("%s reload finishes on server"), *CaseLabel()),
				TEXT("server reload did not finish within 15 s"));
			Finish();
		}
		return;
	}
	case EStage::CheckDamage:
	{
		if (!Target || !Weapon)
		{
			Check(false, TEXT("perfect reload damage bonus applies to the next shot"), TEXT("target or weapon missing"));
			Finish();
			return;
		}
		const float MultiplierBefore = Weapon->GetDamageMultiplier();
		const float HealthBefore = Target->GetHealth();
		const int32 AmmoBefore = Weapon->GetCurrentAmmo();
		FireOneRoundAtTarget();
		const float HealthAfter = Target->GetHealth();
		const float DamageDealt = HealthBefore - HealthAfter;
		const float MultiplierAfter = Weapon->GetDamageMultiplier();
		const int32 AmmoAfter = Weapon->GetCurrentAmmo();
		const bool bBonus = FMath::Abs(DamageDealt - PerfectDamage) <= 0.05f
			&& FMath::Abs(MultiplierBefore - Settings.ActiveReloadPerfectDamageBonus) <= 0.001f
			&& FMath::Abs(MultiplierAfter - 1.0f) <= 0.001f
			&& AmmoAfter == AmmoBefore - 1;
		Check(bBonus, TEXT("perfect reload damage bonus applies to the next shot"),
			FString::Printf(TEXT("health %.1f to %.1f, damage dealt %.2f, expected %.2f (%.2f x %.2f), multiplier before %.2f after %.2f, ammo %d to %d"),
				HealthBefore, HealthAfter, DamageDealt, PerfectDamage, BaseDamage, Settings.ActiveReloadPerfectDamageBonus,
				MultiplierBefore, MultiplierAfter, AmmoBefore, AmmoAfter));
		AdvanceToNextCase();
		return;
	}
	case EStage::WaitNextCase:
	{
		if (StageTime >= 0.8f)
		{
			AdvanceToNextCase();
		}
		return;
	}
	case EStage::WaitDone:
	{
		if (StageTime >= 8.0f)
		{
			Finish();
		}
		return;
	}
	default:
		return;
	}
}

void ASRNetActiveReloadTest::TickFocusedClock(float DeltaSeconds, ASRWeaponBase* Weapon)
{
	if (!Weapon)
	{
		return;
	}
	FocusStageTime += DeltaSeconds;

	const USRTunables& Settings = USRTunables::Get();
	const float BaseReload = FMath::Max(0.15f, Weapon->GetStats().ReloadTime);
	const float PerfectTotal = BaseReload * Settings.ActiveReloadPerfectReloadScale;
	const float MissTotal = BaseReload + Settings.ActiveReloadMissPenalty;
	const float OpenTime = BaseReload * FMath::Clamp(Settings.ActiveReloadWindowOpen, 0.05f, 0.95f);
	const float WindowWidth = FMath::Max(0.03f, Settings.ActiveReloadWindowWidth);
	const int32 Magazine = Weapon->GetMagazineSize();

	switch (FocusStage)
	{
	case EFocusStage::PrepareAmmo:
	{
		if (!Target)
		{
			Check(false, TEXT("target board exists"), TEXT("no board found"));
			Finish();
			return;
		}
		float ReadyPingMs = 0.0f;
		if (const ASRPlayerState* PlayerState = Cast<ASRPlayerState>(ClientMarine ? ClientMarine->GetPlayerState() : nullptr))
		{
			ReadyPingMs = PlayerState->GetPingInMilliseconds();
		}
		if (ReadyPingMs < 50.0f)
		{
			if (FocusStageTime > 15.0f)
			{
				Check(false, TEXT("focused link has one-way delay"),
					FString::Printf(TEXT("round-trip ping %.0f ms after 15 s"), ReadyPingMs));
				Finish();
			}
			return;
		}
		if (Weapon->IsReloading() || Weapon->GetActiveReloadPhase() != ESRActiveReloadPhase::Idle)
		{
			return;
		}
		if (Weapon->GetCurrentAmmo() >= Magazine)
		{
			FireOneRoundAtTarget();
		}
		++CommandSeq;
		CommandedCase = FocusCase == 0 ? 10 : (FocusCase == 1 ? 11 : 12);
		bFocusBoundaryInjected = false;
		FocusBoundaryReported = 0.0f;
		FocusLateSeqBaseline = Weapon->GetActiveReloadOutcomeSeq();
		Weapon->SetHoldActiveReloadOutcomeForTest(FocusCase == 2);
		ForceNetUpdate();
		const TCHAR* FocusCaseName = FocusCase == 0 ? TEXT("early misleading")
			: (FocusCase == 1 ? TEXT("boundary misleading") : TEXT("late ruling"));
		UE_LOG(LogAetherwakeEmpires, Warning,
			TEXT("[ActiveReloadHost] focused clock case %s command seq %d: server ammo %d, base reload %.3f s, perfect total %.3f s, miss total %.3f s"),
			FocusCaseName, CommandSeq, Weapon->GetCurrentAmmo(), BaseReload, PerfectTotal, MissTotal);
		FocusStage = EFocusStage::WaitReloadStart;
		FocusStageTime = 0.0f;
		return;
	}
	case EFocusStage::WaitReloadStart:
	{
		if (Weapon->IsReloading())
		{
			FocusReloadStartTime = TotalTime;
			FocusStage = EFocusStage::WaitOutcome;
			FocusStageTime = 0.0f;
			UE_LOG(LogAetherwakeEmpires, Warning,
				TEXT("[ActiveReloadHost] focused server reload started at %.3f s"), FocusReloadStartTime);
		}
		else if (FocusStageTime > 15.0f)
		{
			Check(false, TEXT("focused press starts a server reload"), TEXT("server reload did not start within 15 s"));
			Finish();
		}
		return;
	}
	case EFocusStage::WaitOutcome:
	{
		if (FocusCase == 1 && !bFocusBoundaryInjected && Weapon->IsReloading()
			&& Weapon->GetActiveReloadOutcome() == ESRActiveReloadResult::None)
		{
			const float ServerElapsedNow = TotalTime - FocusReloadStartTime;
			if (ServerElapsedNow >= 0.36f)
			{
				// Boundary report just inside the old 0.60 s shift: the reported time is in
				// the perfect window, while the server clock is still before the window.
				FocusBoundaryReported = ServerElapsedNow + 0.59f;
				bFocusBoundaryInjected = true;
				UE_LOG(LogAetherwakeEmpires, Warning,
					TEXT("[ActiveReloadHost] focused boundary misleading report %.3f s sent at server %.3f s (shift 0.590 s, just inside 0.600 s)"),
					FocusBoundaryReported, ServerElapsedNow);
				Weapon->ApplyActiveReloadElapsed(FocusBoundaryReported);
			}
		}
		const ESRActiveReloadResult Outcome = Weapon->GetActiveReloadOutcome();
		if (Outcome != ESRActiveReloadResult::None)
		{
			FocusOutcomeElapsed = TotalTime - FocusReloadStartTime;
			const float TotalDuration = Weapon->GetActiveReloadDuration();
			const float Remaining = Weapon->GetActiveReloadRemaining();
			const float Multiplier = Weapon->GetDamageMultiplier();
			const float Tolerance = Weapon->GetActiveReloadLatencyTolerance();
			float PingMs = 0.0f;
			if (const ASRPlayerState* PlayerState = ClientMarine ? Cast<ASRPlayerState>(ClientMarine->GetPlayerState()) : nullptr)
			{
				PingMs = PlayerState->GetPingInMilliseconds();
			}
			FocusOutcomeSeqBeforeSecond = Weapon->GetActiveReloadOutcomeSeq();
			FocusDurationBeforeSecond = TotalDuration;
			FocusMultiplierBeforeSecond = Multiplier;
			FocusOutcomeBeforeSecond = Outcome;

			if (FocusCase == 2)
			{
				Check(PingMs >= 50.0f, TEXT("focused late ruling link has one-way delay"),
					FString::Printf(TEXT("round-trip ping %.0f ms, server elapsed %.3f s"), PingMs, FocusOutcomeElapsed));
				const bool bPerfectServerClock = Outcome == ESRActiveReloadResult::Perfect
					&& FocusOutcomeElapsed >= OpenTime - Tolerance
					&& FocusOutcomeElapsed <= OpenTime + WindowWidth + Tolerance;
				Check(bPerfectServerClock, TEXT("focused clock late ruling uses the server clock"),
					FString::Printf(TEXT("outcome %s, server elapsed %.3f s, window [%.3f, %.3f] s +/- %.3f s"),
						Outcome == ESRActiveReloadResult::Perfect ? TEXT("Perfect") : TEXT("Miss"),
						FocusOutcomeElapsed, OpenTime, OpenTime + WindowWidth, Tolerance));
				const bool bHeld = Weapon->GetActiveReloadOutcomeSeq() == FocusLateSeqBaseline && Weapon->IsReloading();
				Check(bHeld, TEXT("focused clock late ruling holds the ruling during the reload"),
					FString::Printf(TEXT("outcome %s, outcome seq %d (baseline %d), server reload still active %d, %.3f s after the server reload start"),
						Outcome == ESRActiveReloadResult::Perfect ? TEXT("Perfect") : TEXT("Miss"),
						Weapon->GetActiveReloadOutcomeSeq(), FocusLateSeqBaseline, Weapon->IsReloading() ? 1 : 0, FocusOutcomeElapsed));
			}
			else if (FocusCase == 0)
			{
				Check(PingMs >= 50.0f, TEXT("focused link has one-way delay"),
					FString::Printf(TEXT("round-trip ping %.0f ms, server elapsed %.3f s"), PingMs, FocusOutcomeElapsed));
				const bool bServerClockRuling = Outcome == ESRActiveReloadResult::Miss
					&& FocusOutcomeElapsed < OpenTime - Tolerance;
				Check(bServerClockRuling, TEXT("focused server ruling uses server elapsed, not misleading report"),
					FString::Printf(TEXT("outcome %s, server elapsed %.3f s, window [%.3f, %.3f] s +/- %.3f s, client reported 1.000 s (would be Perfect)"),
						Outcome == ESRActiveReloadResult::Perfect ? TEXT("Perfect") : TEXT("Miss"),
						FocusOutcomeElapsed, OpenTime, OpenTime + WindowWidth, Tolerance));
			}
			else
			{
				Check(PingMs >= 50.0f, TEXT("focused boundary link has one-way delay"),
					FString::Printf(TEXT("round-trip ping %.0f ms, server elapsed %.3f s"), PingMs, FocusOutcomeElapsed));
				const bool bReportWouldBePerfect = FocusBoundaryReported >= OpenTime - Tolerance
					&& FocusBoundaryReported <= OpenTime + WindowWidth + Tolerance;
				Check(bReportWouldBePerfect, TEXT("focused boundary report would be Perfect if trusted"),
					FString::Printf(TEXT("reported %.3f s, perfect window [%.3f, %.3f] s +/- %.3f s"),
						FocusBoundaryReported, OpenTime - Tolerance, OpenTime + WindowWidth + Tolerance, Tolerance));
				const float Shift = FMath::Abs(FocusBoundaryReported - FocusOutcomeElapsed);
				Check(Shift <= 0.60f && Shift >= 0.55f, TEXT("focused boundary report sits just inside the 0.60 s shift"),
					FString::Printf(TEXT("reported %.3f s, server elapsed %.3f s, shift %.3f s (limit 0.600 s)"),
						FocusBoundaryReported, FocusOutcomeElapsed, Shift));
				const bool bStillMiss = Outcome == ESRActiveReloadResult::Miss
					&& FocusOutcomeElapsed < OpenTime - Tolerance;
				Check(bStillMiss, TEXT("focused boundary misleading report does not flip Miss to Perfect"),
					FString::Printf(TEXT("outcome %s, server elapsed %.3f s (Miss before %.3f s), reported %.3f s (would be Perfect)"),
						Outcome == ESRActiveReloadResult::Perfect ? TEXT("Perfect") : TEXT("Miss"),
						FocusOutcomeElapsed, OpenTime - Tolerance, FocusBoundaryReported));
			}
			if (FocusCase == 2)
			{
				Check(Outcome == ESRActiveReloadResult::Perfect
						&& FMath::Abs(TotalDuration - PerfectTotal) <= 0.002f
						&& FMath::Abs(Multiplier - Settings.ActiveReloadPerfectDamageBonus) <= 0.001f,
					TEXT("focused clock late ruling sets perfect reload on server"),
					FString::Printf(TEXT("outcome %s, total %.3f s (expected %.3f s), remaining %.3f s, multiplier %.2f (expected %.2f)"),
						Outcome == ESRActiveReloadResult::Perfect ? TEXT("Perfect") : TEXT("Miss"),
						TotalDuration, PerfectTotal, Remaining, Multiplier, Settings.ActiveReloadPerfectDamageBonus));
			}
			else
			{
				Check(Outcome == ESRActiveReloadResult::Miss
						&& FMath::Abs(TotalDuration - MissTotal) <= 0.002f
						&& FMath::Abs(Multiplier - 1.0f) <= 0.001f,
					TEXT("focused ruling sets miss reload time on server"),
					FString::Printf(TEXT("outcome %s, total %.3f s (expected %.3f s), remaining %.3f s, multiplier %.2f (expected 1.00)"),
						Outcome == ESRActiveReloadResult::Perfect ? TEXT("Perfect") : TEXT("Miss"),
						TotalDuration, MissTotal, Remaining, Multiplier));
			}
			UE_LOG(LogAetherwakeEmpires, Warning,
				TEXT("[ActiveReloadHost] focused outcome=%s total=%.3f remaining=%.3f elapsed=%.3f reported=%.3f ping=%.0f tolerance=%.3f"),
				Outcome == ESRActiveReloadResult::Perfect ? TEXT("Perfect") : TEXT("Miss"),
				TotalDuration, Remaining, FocusOutcomeElapsed, FocusCase == 0 ? 1.0f : (FocusCase == 1 ? FocusBoundaryReported : 0.0f), PingMs, Tolerance);
			FocusStage = FocusCase == 0 ? EFocusStage::WaitSecondPress : EFocusStage::WaitReloadEnd;
			FocusStageTime = 0.0f;
		}
		else if (Outcome == ESRActiveReloadResult::None && !Weapon->IsReloading())
		{
			Check(false, TEXT("focused press gets a server ruling"),
				FString::Printf(TEXT("reliable press arrived after the base reload ended: reload lasted %.3f s, outcome None"),
					TotalTime - FocusReloadStartTime));
			Finish();
			return;
		}
		else if (FocusStageTime > 15.0f)
		{
			Check(false, TEXT("focused press gets a server ruling"), TEXT("no server active reload ruling within 15 s"));
			Finish();
		}
		return;
	}
	case EFocusStage::WaitSecondPress:
	{
		if (FocusStageTime >= 1.0f)
		{
			const ESRActiveReloadResult OutcomeNow = Weapon->GetActiveReloadOutcome();
			const int32 SeqNow = Weapon->GetActiveReloadOutcomeSeq();
			const float DurationNow = Weapon->GetActiveReloadDuration();
			const float MultiplierNow = Weapon->GetDamageMultiplier();
			const bool bIgnored = OutcomeNow == FocusOutcomeBeforeSecond
				&& SeqNow == FocusOutcomeSeqBeforeSecond
				&& FMath::Abs(DurationNow - FocusDurationBeforeSecond) <= 0.0005f
				&& FMath::Abs(MultiplierNow - FocusMultiplierBeforeSecond) <= 0.0005f;
			Check(bIgnored, TEXT("second press is ignored by the server"),
				FString::Printf(TEXT("outcome seq %d to %d, outcome %s to %s, duration %.3f to %.3f s, multiplier %.2f to %.2f, second report 0.990 s"),
					FocusOutcomeSeqBeforeSecond, SeqNow,
					FocusOutcomeBeforeSecond == ESRActiveReloadResult::Perfect ? TEXT("Perfect") : TEXT("Miss"),
					OutcomeNow == ESRActiveReloadResult::Perfect ? TEXT("Perfect") : TEXT("Miss"),
					FocusDurationBeforeSecond, DurationNow, FocusMultiplierBeforeSecond, MultiplierNow));
			FocusStage = EFocusStage::WaitReloadEnd;
			FocusStageTime = 0.0f;
		}
		return;
	}
	case EFocusStage::WaitReloadEnd:
	{
		if (!Weapon->IsReloading())
		{
			const float ReloadDurationNow = TotalTime - FocusReloadStartTime;
			const int32 AmmoNow = Weapon->GetCurrentAmmo();
			FocusReloadEndTime = TotalTime;
			if (FocusCase == 2)
			{
				const bool bPerfectDuration = ReloadDurationNow < BaseReload - 0.05f
					&& ReloadDurationNow >= PerfectTotal - 0.15f
					&& ReloadDurationNow <= PerfectTotal + 0.15f;
				Check(bPerfectDuration, TEXT("focused clock late ruling shortens the server reload"),
					FString::Printf(TEXT("actual %.3f s, perfect total %.3f s, base %.3f s"),
						ReloadDurationNow, PerfectTotal, BaseReload));
			}
			else
			{
				const bool bMissDuration = ReloadDurationNow >= MissTotal - 0.12f
					&& ReloadDurationNow <= MissTotal + 0.15f;
				Check(bMissDuration, TEXT("focused reload lasts miss duration on server"),
					FString::Printf(TEXT("actual %.3f s, expected %.3f s (base %.3f + penalty %.3f), margin %.2f s"),
						ReloadDurationNow, MissTotal, BaseReload, Settings.ActiveReloadMissPenalty, 0.15f));
			}
			Check(AmmoNow == Magazine, TEXT("focused reload refills the magazine"),
				FString::Printf(TEXT("ammo %d / %d"), AmmoNow, Magazine));
			UE_LOG(LogAetherwakeEmpires, Warning,
				TEXT("[ActiveReloadHost] focused server reload end: actual %.3f s, ammo %d / %d, multiplier %.2f"),
				ReloadDurationNow, AmmoNow, Magazine, Weapon->GetDamageMultiplier());
			if (FocusCase == 2)
			{
				const int32 SeqAtEnd = Weapon->GetActiveReloadOutcomeSeq();
				Check(SeqAtEnd == FocusLateSeqBaseline && !Weapon->IsReloading(),
					TEXT("focused clock late ruling is still held at the reload end"),
					FString::Printf(TEXT("outcome seq %d (baseline %d), reloading %d, actual %.3f s"),
						SeqAtEnd, FocusLateSeqBaseline, Weapon->IsReloading() ? 1 : 0, ReloadDurationNow));
			}
			if (FocusCase == 0)
			{
				FocusCase = 1;
				bFocusBoundaryInjected = false;
				FocusBoundaryReported = 0.0f;
				FocusStage = EFocusStage::PrepareAmmo;
				FocusStageTime = 0.0f;
				UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[ActiveReloadHost] starting focused boundary misleading report case"));
			}
			else if (FocusCase == 1)
			{
				FocusCase = 2;
				FocusStage = EFocusStage::PrepareAmmo;
				FocusStageTime = 0.0f;
				UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[ActiveReloadHost] starting focused clock late ruling case"));
			}
			else
			{
				FocusStage = EFocusStage::WaitPublishDelay;
				FocusStageTime = 0.0f;
			}
		}
		else if (FocusStageTime > 15.0f)
		{
			Check(false, TEXT("focused reload finishes on server"), TEXT("server reload did not finish within 15 s"));
			Finish();
		}
		return;
	}
	case EFocusStage::WaitPublishDelay:
	{
		if (FocusStageTime < 0.30f)
		{
			return;
		}
		const int32 AckSeq = ClientMarine ? ClientMarine->GetClientReloadEndAckSeq() : -1;
		const int32 ServerReloadSeq = Weapon->GetReloadSeq();
		const bool bClientSawEnd = AckSeq >= ServerReloadSeq;
		if (!bClientSawEnd && FocusStageTime <= 10.0f)
		{
			return;
		}
		const bool bPublished = Weapon->PublishHeldActiveReloadOutcome();
		const int32 SeqNow = Weapon->GetActiveReloadOutcomeSeq();
		const float DelayAfterEnd = TotalTime - FocusReloadEndTime;
		Weapon->SetHoldActiveReloadOutcomeForTest(false);
		UE_LOG(LogAetherwakeEmpires, Warning,
			TEXT("[ActiveReloadHost] focused clock late ruling published=%d outcome seq %d at %.3f s, %.3f s after the server reload end, reloading %d, client reload end ack seq %d (server reload seq %d)"),
			bPublished ? 1 : 0, SeqNow, TotalTime, DelayAfterEnd, Weapon->IsReloading() ? 1 : 0, AckSeq, ServerReloadSeq);
		Check(bPublished && !Weapon->IsReloading() && SeqNow == FocusLateSeqBaseline + 1 && bClientSawEnd,
			TEXT("focused server delivers the clock late ruling after the reload end"),
			FString::Printf(TEXT("published %d, outcome seq %d (expected %d), %.3f s after the server reload end, reloading %d, client reload end ack seq %d (server reload seq %d)"),
				bPublished ? 1 : 0, SeqNow, FocusLateSeqBaseline + 1, DelayAfterEnd, Weapon->IsReloading() ? 1 : 0, AckSeq, ServerReloadSeq));
		bAllCasesDone = true;
		ForceNetUpdate();
		FocusStage = EFocusStage::WaitDone;
		FocusStageTime = 0.0f;
		return;
	}
	case EFocusStage::WaitDone:
	{
		if (FocusStageTime >= 8.0f)
		{
			Finish();
		}
		return;
	}
	default:
		return;
	}
}

void ASRNetActiveReloadTest::TickLateRuling(float DeltaSeconds, ASRWeaponBase* Weapon)
{
	if (!Weapon)
	{
		return;
	}
	LateRulingStageTime += DeltaSeconds;

	const USRTunables& Settings = USRTunables::Get();
	const float BaseReload = FMath::Max(0.15f, Weapon->GetStats().ReloadTime);
	const float PerfectTotal = BaseReload * Settings.ActiveReloadPerfectReloadScale;
	const int32 Magazine = Weapon->GetMagazineSize();

	switch (LateRulingStage)
	{
	case ELateRulingStage::PrepareAmmo:
	{
		if (!Target)
		{
			Check(false, TEXT("target board exists"), TEXT("no board found"));
			Finish();
			return;
		}
		if (Weapon->IsReloading() || Weapon->GetActiveReloadPhase() != ESRActiveReloadPhase::Idle)
		{
			return;
		}
		if (Weapon->GetCurrentAmmo() >= Magazine)
		{
			FireOneRoundAtTarget();
		}
		LateRulingSeqBaseline = Weapon->GetActiveReloadOutcomeSeq();
		++CommandSeq;
		CommandedCase = 3;
		ForceNetUpdate();
		UE_LOG(LogAetherwakeEmpires, Warning,
			TEXT("[ActiveReloadHost] focused late ruling command seq %d: server ammo %d, base reload %.3f s, perfect total %.3f s, outcome baseline seq %d"),
			CommandSeq, Weapon->GetCurrentAmmo(), BaseReload, PerfectTotal, LateRulingSeqBaseline);
		LateRulingStage = ELateRulingStage::WaitReloadStart;
		LateRulingStageTime = 0.0f;
		return;
	}
	case ELateRulingStage::WaitReloadStart:
	{
		if (Weapon->IsReloading())
		{
			LateRulingStartTime = TotalTime;
			LateRulingStage = ELateRulingStage::WaitOutcome;
			LateRulingStageTime = 0.0f;
			UE_LOG(LogAetherwakeEmpires, Warning,
				TEXT("[ActiveReloadHost] focused late ruling server reload started at %.3f s"), LateRulingStartTime);
		}
		else if (LateRulingStageTime > 15.0f)
		{
			Check(false, TEXT("focused late ruling press starts a server reload"),
				TEXT("server reload did not start within 15 s"));
			Finish();
		}
		return;
	}
	case ELateRulingStage::WaitOutcome:
	{
		const ESRActiveReloadResult Outcome = Weapon->GetActiveReloadOutcome();
		if (Outcome != ESRActiveReloadResult::None)
		{
			const float TotalDuration = Weapon->GetActiveReloadDuration();
			const float Multiplier = Weapon->GetDamageMultiplier();
			const int32 SeqNow = Weapon->GetActiveReloadOutcomeSeq();
			UE_LOG(LogAetherwakeEmpires, Warning,
				TEXT("[ActiveReloadHost] focused late ruling outcome=%s total=%.3f elapsed=%.3f multiplier=%.2f outcome seq %d (baseline %d)"),
				Outcome == ESRActiveReloadResult::Perfect ? TEXT("Perfect") : TEXT("Miss"),
				TotalDuration, TotalTime - LateRulingStartTime, Multiplier, SeqNow, LateRulingSeqBaseline);
			Check(Outcome == ESRActiveReloadResult::Perfect
					&& FMath::Abs(TotalDuration - PerfectTotal) <= 0.002f
					&& FMath::Abs(Multiplier - Settings.ActiveReloadPerfectDamageBonus) <= 0.001f,
				TEXT("focused late ruling sets perfect reload on server"),
				FString::Printf(TEXT("outcome %s, total %.3f s (expected %.3f s), multiplier %.2f (expected %.2f)"),
					Outcome == ESRActiveReloadResult::Perfect ? TEXT("Perfect") : TEXT("Miss"),
					TotalDuration, PerfectTotal, Multiplier, Settings.ActiveReloadPerfectDamageBonus));
			Check(SeqNow == LateRulingSeqBaseline, TEXT("focused server holds the ruling during the reload"),
				FString::Printf(TEXT("outcome seq %d, baseline %d, server reload still active %d"),
					SeqNow, LateRulingSeqBaseline, Weapon->IsReloading() ? 1 : 0));
			LateRulingStage = ELateRulingStage::WaitReloadEnd;
			LateRulingStageTime = 0.0f;
		}
		else if (!Weapon->IsReloading())
		{
			Check(false, TEXT("focused late ruling press gets a server ruling"),
				TEXT("server reload ended before an active reload ruling"));
			Finish();
			return;
		}
		else if (LateRulingStageTime > 15.0f)
		{
			Check(false, TEXT("focused late ruling press gets a server ruling"),
				TEXT("no server active reload ruling within 15 s"));
			Finish();
		}
		return;
	}
	case ELateRulingStage::WaitReloadEnd:
	{
		if (!Weapon->IsReloading())
		{
			LateRulingEndTime = TotalTime;
			const float ActualReload = LateRulingEndTime - LateRulingStartTime;
			const int32 AmmoNow = Weapon->GetCurrentAmmo();
			const int32 SeqNow = Weapon->GetActiveReloadOutcomeSeq();
			UE_LOG(LogAetherwakeEmpires, Warning,
				TEXT("[ActiveReloadHost] focused late ruling server reload end: actual %.3f s, ammo %d / %d, outcome seq %d (baseline %d)"),
				ActualReload, AmmoNow, Magazine, SeqNow, LateRulingSeqBaseline);
			Check(ActualReload < BaseReload - 0.05f, TEXT("focused late ruling reload ends before the base reload time"),
				FString::Printf(TEXT("actual %.3f s, perfect total %.3f s, base %.3f s"), ActualReload, PerfectTotal, BaseReload));
			Check(AmmoNow == Magazine, TEXT("focused late ruling reload refills the magazine"),
				FString::Printf(TEXT("ammo %d / %d"), AmmoNow, Magazine));
			Check(SeqNow == LateRulingSeqBaseline, TEXT("focused server ruling is still held at the reload end"),
				FString::Printf(TEXT("outcome seq %d, baseline %d, reloading %d"),
					SeqNow, LateRulingSeqBaseline, Weapon->IsReloading() ? 1 : 0));
			LateRulingStage = ELateRulingStage::WaitPublishDelay;
			LateRulingStageTime = 0.0f;
		}
		else if (LateRulingStageTime > 15.0f)
		{
			Check(false, TEXT("focused late ruling reload finishes on server"),
				TEXT("server reload did not finish within 15 s"));
			Finish();
		}
		return;
	}
	case ELateRulingStage::WaitPublishDelay:
	{
		if (LateRulingStageTime < 0.30f)
		{
			return;
		}
		const bool bPublished = Weapon->PublishHeldActiveReloadOutcome();
		const int32 SeqNow = Weapon->GetActiveReloadOutcomeSeq();
		const float DelayAfterEnd = TotalTime - LateRulingEndTime;
		UE_LOG(LogAetherwakeEmpires, Warning,
			TEXT("[ActiveReloadHost] focused late ruling published=%d outcome seq %d at %.3f s, %.3f s after the server reload end, reloading %d"),
			bPublished ? 1 : 0, SeqNow, TotalTime, DelayAfterEnd, Weapon->IsReloading() ? 1 : 0);
		Check(bPublished && !Weapon->IsReloading() && SeqNow == LateRulingSeqBaseline + 1,
			TEXT("focused server delivers the ruling after the reload end"),
			FString::Printf(TEXT("published %d, outcome seq %d (expected %d), %.3f s after the server reload end, reloading %d"),
				bPublished ? 1 : 0, SeqNow, LateRulingSeqBaseline + 1, DelayAfterEnd, Weapon->IsReloading() ? 1 : 0));
		LateRulingStage = ELateRulingStage::WaitDone;
		LateRulingStageTime = 0.0f;
		return;
	}
	case ELateRulingStage::WaitDone:
	{
		if (!bAllCasesDone && LateRulingStageTime >= 1.0f)
		{
			bAllCasesDone = true;
			ForceNetUpdate();
		}
		if (LateRulingStageTime >= 8.0f)
		{
			Finish();
		}
		return;
	}
	default:
		return;
	}
}

void ASRNetActiveReloadTest::Finish()
{
	if (bFinished)
	{
		return;
	}
	bFinished = true;
	const FString Summary = FString::Printf(TEXT("RESULT: %s (%d checks, %d failed)"),
		Failures == 0 ? TEXT("PASS") : TEXT("FAIL"), Checks, Failures);
	Results.Add(Summary);
	UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[ActiveReloadHost] %s"), *Summary);

	TArray<FString> Lines;
	Lines.Add(SRBuildMarker());
	Lines.Append(Results);
	const TCHAR* ReportName = bLateRulingTest ? TEXT("ActiveReloadLateRulingHostReport.txt")
		: (bFocusedClockTest ? TEXT("ActiveReloadClockHostReport.txt") : TEXT("NetActiveReloadHostReport.txt"));
	const FString Path = FPaths::ProjectSavedDir() / ReportName;
	FFileHelper::SaveStringToFile(FString::Join(Lines, TEXT("\n")) + TEXT("\n"), *Path);
	UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[ActiveReloadHost] report written to %s"), *Path);

	if (APlayerController* PC = FindLocalController())
	{
		UKismetSystemLibrary::QuitGame(this, PC, EQuitPreference::Quit, false);
	}
	else
	{
		FPlatformMisc::RequestExit(false);
	}
}
