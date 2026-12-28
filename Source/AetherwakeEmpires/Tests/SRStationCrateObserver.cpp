#include "Tests/SRStationCrateObserver.h"

#include "AetherwakeEmpires.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerController.h"
#include "HAL/PlatformMisc.h"
#include "InputCoreTypes.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Player/SRMarineCharacter.h"
#include "Station/SRLootCrate.h"
#include "Tests/SRNetTestSwitch.h"
#include "Tests/SRStationCrateTest.h"
#include "Tests/SRTestInput.h"
#include "Weapons/SRWeaponCatalog.h"
#include "Weapons/SRWeaponInventoryComponent.h"

ASRStationCrateObserver::ASRStationCrateObserver()
{
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.TickInterval = 0.0f;
}

void ASRStationCrateObserver::ApplyClientNetSettings()
{
	if (bClientNetApplied)
	{
		return;
	}
	APlayerController* PC = FindLocalController();
	if (!PC)
	{
		return;
	}
	bClientNetApplied = true;
	int32 LagMs = 0;
	if (FParse::Value(FCommandLine::Get(), TEXT("SRLag="), LagMs) && LagMs > 0)
	{
		const FString Reply = PC->ConsoleCommand(FString::Printf(TEXT("Net PktLag=%d"), LagMs));
		PC->ConsoleCommand(FString::Printf(TEXT("Net PktLagVariance=%d"), FMath::Max(1, LagMs / 4)));
		UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[StationCrateObserve] client latency %d ms: %s"),
			LagMs, *Reply.TrimStartAndEnd());
	}
	int32 LossPct = 0;
	if (FParse::Value(FCommandLine::Get(), TEXT("SRLoss="), LossPct) && LossPct > 0)
	{
		PC->ConsoleCommand(FString::Printf(TEXT("Net PktLoss=%d"), LossPct));
		UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[StationCrateObserve] client packet loss %d percent"), LossPct);
	}
}

APlayerController* ASRStationCrateObserver::FindLocalController() const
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

ASRMarineCharacter* ASRStationCrateObserver::FindLocalMarine() const
{
	APlayerController* PC = FindLocalController();
	return PC ? Cast<ASRMarineCharacter>(PC->GetPawn()) : nullptr;
}

ASRStationCrateTest* ASRStationCrateObserver::FindTestActor() const
{
	UWorld* World = GetWorld();
	if (!World)
	{
		return nullptr;
	}
	for (TActorIterator<ASRStationCrateTest> It(World); It; ++It)
	{
		return *It;
	}
	return nullptr;
}

ASRLootCrate* ASRStationCrateObserver::FindCrateByLabel(const FString& Label) const
{
	UWorld* World = GetWorld();
	if (!World || Label.IsEmpty())
	{
		return nullptr;
	}
	for (TActorIterator<ASRLootCrate> It(World); It; ++It)
	{
		if (It->GetCrateLabel() == Label)
		{
			return *It;
		}
	}
	return nullptr;
}

void ASRStationCrateObserver::Check(bool bCondition, const FString& Step, const FString& Detail)
{
	++Checks;
	const FString Line = FString::Printf(TEXT("%s  %-46s %s"), bCondition ? TEXT("PASS") : TEXT("FAIL"), *Step, *Detail);
	Results.Add(Line);
	if (bCondition)
	{
		UE_LOG(LogAetherwakeEmpires, Log, TEXT("[StationCrateObserve] %s"), *Line);
	}
	else
	{
		++Failures;
		UE_LOG(LogAetherwakeEmpires, Error, TEXT("[StationCrateObserve] %s"), *Line);
	}
}

void ASRStationCrateObserver::TapKey(const FKey& Key)
{
	if (bKeyDown)
	{
		ReleasePendingKey();
	}
	APlayerController* PC = FindLocalController();
	if (!PC || !Key.IsValid())
	{
		return;
	}
	SRTestInput::SendKey(PC, Key, true);
	DownKey = Key;
	bKeyDown = true;
	KeyDownTime = TotalTime;
	bActionSent = true;
	UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[StationCrateObserve] case %d sends key %s at %.2f s."),
		ActiveCase, *Key.GetFName().ToString(), TotalTime);
}

void ASRStationCrateObserver::ReleasePendingKey()
{
	if (!bKeyDown)
	{
		return;
	}
	if (APlayerController* PC = FindLocalController())
	{
		SRTestInput::SendKey(PC, DownKey, false);
	}
	bKeyDown = false;
}

void ASRStationCrateObserver::TickPendingKey()
{
	if (bKeyDown && TotalTime >= KeyDownTime + 0.08f)
	{
		ReleasePendingKey();
	}
}

void ASRStationCrateObserver::ApplyMoveCommand(const FVector& MoveLocation)
{
	if (!Marine || MoveLocation.IsNearlyZero())
	{
		return;
	}
	if (UCharacterMovementComponent* Movement = Marine->GetCharacterMovement())
	{
		Movement->StopMovementImmediately();
	}
	Marine->SetActorLocation(MoveLocation, false, nullptr, ETeleportType::TeleportPhysics);
	Marine->RefreshStationInteraction();
}

void ASRStationCrateObserver::FailTimeout(const FString& Step, const FString& Detail, int32 CommandSeq)
{
	Check(false, Step, FString::Printf(TEXT("timeout: %s"), *Detail));
	bCaseChecked = true;
	++CompletedCases;
	if (Marine && CommandSeq > 0)
	{
		Marine->Server_ConfirmCustomizationStep(CommandSeq);
	}
}

void ASRStationCrateObserver::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	if (bFinished)
	{
		return;
	}

	ApplyClientNetSettings();
	TotalTime += DeltaSeconds;
	StageTime += DeltaSeconds;
	TickPendingKey();

	if (TotalTime > 150.0f)
	{
		Check(false, TEXT("station generated-crate client test completes"), TEXT("timeout after 150 s"));
		Finish();
		return;
	}

	if (!Marine)
	{
		Marine = FindLocalMarine();
	}
	if (!TestActor)
	{
		TestActor = FindTestActor();
	}
	if (!Marine || !TestActor)
	{
		return;
	}

	if (bCaseChecked && CompletedCases >= TestActor->GetTotalCases() && TestActor->GetTotalCases() > 0
		&& TestActor->AreAllCasesDone())
	{
		Finish();
		return;
	}

	if (TestActor->GetCommandSeq() != LastCommandSeq && TestActor->GetCommandedCase() != 0)
	{
		LastCommandSeq = TestActor->GetCommandSeq();
		ActiveCase = TestActor->GetCommandedCase();
		CommandSeqAtCase = LastCommandSeq;
		StageTime = 0.0f;
		NextRepositionTime = 0.0f;
		bActionSent = false;
		bPrepared = false;
		bCaseChecked = false;
		TargetCrate = nullptr;
		OwnedBefore = 0;
		WeaponId = NAME_None;
		bWasOwnedBefore = false;
		if (TestActor->GetCommandMoveSeq() != LastMoveSeq)
		{
			LastMoveSeq = TestActor->GetCommandMoveSeq();
			ApplyMoveCommand(TestActor->GetCommandMoveLocation());
		}
		if (bKeyDown)
		{
			ReleasePendingKey();
		}
		UE_LOG(LogAetherwakeEmpires, Warning,
			TEXT("[StationCrateObserve] command seq %d: case %d crate='%s' at %.2f s."),
			LastCommandSeq, ActiveCase, *TestActor->GetCommandCrateLabel(), TotalTime);
	}

	if (ActiveCase < 1 || ActiveCase > TestActor->GetTotalCases() || bCaseChecked)
	{
		return;
	}

	const FString Label = TestActor->GetCommandCrateLabel();
	USRWeaponInventoryComponent* Inventory = Marine->GetWeaponInventory();
	ASRLootCrate* Crate = FindCrateByLabel(Label);
	const FSRWeaponDefinition* WeaponDef = Crate ? SRWeaponCatalog::FindWeapon(Crate->GetContainedWeaponId()) : nullptr;
	const FString WeaponName = WeaponDef ? WeaponDef->DisplayName : TEXT("none");
	const FString Step = FString::Printf(TEXT("Case %d client: %s"), ActiveCase, Label.IsEmpty() ? TEXT("crate") : *Label);

	if (!bActionSent)
	{
		if (Crate && WeaponDef && Inventory && !bPrepared)
		{
			WeaponId = Crate->GetContainedWeaponId();
			OwnedBefore = Inventory->GetOwnedWeaponIds().Num();
			bWasOwnedBefore = Inventory->OwnsWeapon(WeaponId);
			if (ActiveCase == 1 && OwnedInitially == 0)
			{
				OwnedInitially = OwnedBefore;
			}
			bPrepared = true;
			UE_LOG(LogAetherwakeEmpires, Warning,
				TEXT("[StationCrateObserve] case %d crate '%s' holds %s (owned before=%d, new=%d)."),
				ActiveCase, *Label, *WeaponName, OwnedBefore, bWasOwnedBefore ? 0 : 1);
		}
		if (!Crate || !WeaponDef)
		{
			if (TestActor->GetCommandMoveLocation() != FVector::ZeroVector && TotalTime >= NextRepositionTime)
			{
				ApplyMoveCommand(TestActor->GetCommandMoveLocation());
				NextRepositionTime = TotalTime + 0.25f;
			}
			if (StageTime > 30.0f)
			{
				FailTimeout(Step, FString::Printf(TEXT("generated crate '%s' not found on client copy"), *Label), CommandSeqAtCase);
			}
			return;
		}
		if (!Marine->IsInputContextReady())
		{
			// The command can arrive before the client pawn has its input bindings ready.
			if (TestActor->GetCommandMoveLocation() != FVector::ZeroVector && TotalTime >= NextRepositionTime)
			{
				ApplyMoveCommand(TestActor->GetCommandMoveLocation());
				NextRepositionTime = TotalTime + 0.25f;
			}
			if (StageTime > 30.0f)
			{
				FailTimeout(Step, TEXT("client input context not ready"), CommandSeqAtCase);
			}
			return;
		}
		Marine->RefreshStationInteraction();
		if (Marine->FindNearbyLootCrate() == Crate && bPrepared)
		{
			TargetCrate = Crate;
			TapKey(EKeys::E);
		}
		else
		{
			if (TestActor->GetCommandMoveLocation() != FVector::ZeroVector && TotalTime >= NextRepositionTime)
			{
				ApplyMoveCommand(TestActor->GetCommandMoveLocation());
				NextRepositionTime = TotalTime + 0.25f;
			}
			if (StageTime > 30.0f)
			{
				FailTimeout(Step, FString::Printf(TEXT("crate '%s' not in range: nearby='%s' loc=%s"),
					*Label, Marine->FindNearbyLootCrate() ? *Marine->FindNearbyLootCrate()->GetCrateLabel() : TEXT("none"),
					*Marine->GetActorLocation().ToCompactString()), CommandSeqAtCase);
			}
		}
		return;
	}

	if (bKeyDown)
	{
		if (StageTime > 30.0f)
		{
			FailTimeout(Step, TEXT("key still down"), CommandSeqAtCase);
		}
		return;
	}

	ASRLootCrate* Target = TargetCrate.IsValid() ? TargetCrate.Get() : Crate;
	if (!Target || !Target->IsOpened() || !Inventory || !WeaponDef)
	{
		if (StageTime > 30.0f)
		{
			FailTimeout(Step, FString::Printf(TEXT("crate not opened: opened=%d nearby='%s' owned=%d notice='%s'"),
				Target && Target->IsOpened() ? 1 : 0,
				Marine->FindNearbyLootCrate() ? *Marine->FindNearbyLootCrate()->GetCrateLabel() : TEXT("none"),
				Inventory ? Inventory->GetOwnedWeaponIds().Num() : 0, *Marine->GetStationNotice()), CommandSeqAtCase);
		}
		return;
	}

	const int32 OwnedAfter = Inventory->GetOwnedWeaponIds().Num();
	const int32 ExpectedOwned = OwnedBefore + (bWasOwnedBefore ? 0 : 1);
	const bool bOwns = Inventory->OwnsWeapon(WeaponId);
	const bool bCountOk = OwnedAfter == ExpectedOwned;
	const FString Notice = Marine->GetStationNotice();
	const bool bNoticeOk = Notice.Contains(WeaponName)
		&& (bWasOwnedBefore ? Notice.Contains(TEXT("(OWNED, +15 ALLOY)")) : Notice.StartsWith(TEXT("FOUND WEAPON:")));
	const bool bOk = bOwns && bCountOk && bNoticeOk;
	const FString Detail = FString::Printf(
		TEXT("crate='%s' weapon='%s' %s owned %d -> %d opened=%d notice='%s'"),
		*Target->GetCrateLabel(), *WeaponName, bWasOwnedBefore ? TEXT("(duplicate)") : TEXT("(NEW)"),
		OwnedBefore, OwnedAfter, Target->IsOpened() ? 1 : 0, *Notice);
	if (!bOk)
	{
		if (StageTime > 30.0f)
		{
			Check(false, Step, FString::Printf(TEXT("timeout: %s owns=%d countOk=%d noticeOk=%d"),
				*Detail, bOwns ? 1 : 0, bCountOk ? 1 : 0, bNoticeOk ? 1 : 0));
			bCaseChecked = true;
			++CompletedCases;
			Marine->Server_ConfirmCustomizationStep(CommandSeqAtCase);
		}
		return;
	}

	Check(true, Step, Detail);
	if (!bWasOwnedBefore && !NewWeapons.Contains(WeaponName))
	{
		NewWeapons.Add(WeaponName);
	}
	if (!bFinalChecked && ActiveCase == TestActor->GetTotalCases())
	{
		bFinalChecked = true;
		int32 OpenedCount = 0;
		for (TActorIterator<ASRLootCrate> It(GetWorld()); It; ++It)
		{
			if (It->IsOpened())
			{
				++OpenedCount;
			}
		}
		const bool bFinalOk = OpenedCount == TestActor->GetTotalCases() && NewWeapons.Num() == 2
			&& OwnedAfter == OwnedInitially + NewWeapons.Num();
		Check(bFinalOk, TEXT("all generated crates searched on client copy"),
			FString::Printf(TEXT("opened=%d/%d owned %d -> %d new weapons: %s"), OpenedCount,
				TestActor->GetTotalCases(), OwnedInitially, OwnedAfter, *FString::Join(NewWeapons, TEXT(", "))));
		UE_LOG(LogAetherwakeEmpires, Warning,
			TEXT("[StationCrateObserve] UNLOCKS: %s; owned %d -> %d"),
			*FString::Join(NewWeapons, TEXT(", ")), OwnedInitially, OwnedAfter);
	}
	bCaseChecked = true;
	++CompletedCases;
	Marine->Server_ConfirmCustomizationStep(CommandSeqAtCase);
	UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[StationCrateObserve] case %d acknowledged at %.2f s."),
		ActiveCase, TotalTime);
}

void ASRStationCrateObserver::Finish()
{
	if (bFinished)
	{
		return;
	}
	bFinished = true;
	ReleasePendingKey();
	const FString Summary = FString::Printf(TEXT("RESULT: %s (%d checks, %d failed)"),
		Failures == 0 ? TEXT("PASS") : TEXT("FAIL"), Checks, Failures);
	Results.Add(Summary);
	UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[StationCrateObserve] %s"), *Summary);

	TArray<FString> Lines;
	Lines.Add(SRBuildMarker());
	Lines.Append(Results);
	const FString Path = FPaths::ProjectSavedDir() / TEXT("StationCrateSyncClientReport.txt");
	FFileHelper::SaveStringToFile(FString::Join(Lines, TEXT("\n")) + TEXT("\n"), *Path);
	UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[StationCrateObserve] report written to %s"), *Path);
	FPlatformMisc::RequestExit(false);
}
