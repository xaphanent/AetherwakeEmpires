#include "Tests/SRNetBenchObserver.h"

#include "AetherwakeEmpires.h"
#include "Engine/World.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "EngineUtils.h"
#include "GameFramework/PlayerController.h"
#include "HAL/PlatformMisc.h"
#include "InputCoreTypes.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Player/SRMarineCharacter.h"
#include "Station/SRLootCrate.h"
#include "Station/SRWeaponBench.h"
#include "Tests/SRNetBenchTest.h"
#include "Tests/SRNetBenchTestCommon.h"
#include "Tests/SRNetTestSwitch.h"
#include "Tests/SRTestInput.h"
#include "Weapons/SRWeaponBase.h"
#include "Weapons/SRWeaponCatalog.h"
#include "Weapons/SRWeaponInventoryComponent.h"

ASRNetBenchObserver::ASRNetBenchObserver()
{
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.TickInterval = 0.0f;
}

APlayerController* ASRNetBenchObserver::FindLocalController() const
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

ASRMarineCharacter* ASRNetBenchObserver::FindLocalMarine() const
{
	APlayerController* PC = FindLocalController();
	return PC ? Cast<ASRMarineCharacter>(PC->GetPawn()) : nullptr;
}

ASRNetBenchTest* ASRNetBenchObserver::FindTestActor() const
{
	UWorld* World = GetWorld();
	if (!World)
	{
		return nullptr;
	}
	for (TActorIterator<ASRNetBenchTest> It(World); It; ++It)
	{
		return *It;
	}
	return nullptr;
}

void ASRNetBenchObserver::ApplyClientNetSettings()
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
		UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[BenchNetObserve] client latency %d ms: %s"),
			LagMs, *Reply.TrimStartAndEnd());
	}
	int32 LossPct = 0;
	if (FParse::Value(FCommandLine::Get(), TEXT("SRLoss="), LossPct) && LossPct > 0)
	{
		PC->ConsoleCommand(FString::Printf(TEXT("Net PktLoss=%d"), LossPct));
		UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[BenchNetObserve] client packet loss %d percent"), LossPct);
	}
}

void ASRNetBenchObserver::Check(bool bCondition, const FString& Step, const FString& Detail)
{
	++Checks;
	const FString Line = FString::Printf(TEXT("%s  %-58s %s"), bCondition ? TEXT("PASS") : TEXT("FAIL"), *Step, *Detail);
	Results.Add(Line);
	if (bCondition)
	{
		UE_LOG(LogAetherwakeEmpires, Log, TEXT("[BenchNetObserve] %s"), *Line);
	}
	else
	{
		++Failures;
		UE_LOG(LogAetherwakeEmpires, Error, TEXT("[BenchNetObserve] %s"), *Line);
	}
}

void ASRNetBenchObserver::TapKey(const FKey& Key)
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
	UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[BenchNetObserve] case %d sends key %s at %.2f s."),
		ActiveCase, *Key.GetFName().ToString(), TotalTime);
}

void ASRNetBenchObserver::ReleasePendingKey()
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

void ASRNetBenchObserver::TickPendingKey()
{
	if (bKeyDown && TotalTime >= KeyDownTime + 0.08f)
	{
		ReleasePendingKey();
	}
}

void ASRNetBenchObserver::Tick(float DeltaSeconds)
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

	if (TotalTime > 240.0f)
	{
		Check(false, TEXT("client bench and crate network test completes"), TEXT("timeout after 240 s"));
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

	if (bCaseChecked && CompletedCases >= SRNetBenchTest::NumCases && TestActor->AreAllCasesDone())
	{
		Finish();
		return;
	}

	if (TestActor->GetCommandSeq() != LastCommandSeq && TestActor->GetCommandedCase() != 0)
	{
		LastCommandSeq = TestActor->GetCommandSeq();
		ActiveCase = TestActor->GetCommandedCase();
		StageTime = 0.0f;
		bActionSent = false;
		bPrepared = false;
		bCaseChecked = false;
		TargetCrate = nullptr;
		CommandSlot = TestActor->GetCommandSlot();
		SwapSlotIndex = CommandSlot;
		if (TestActor->GetCommandMoveSeq() != LastMoveSeq)
		{
			LastMoveSeq = TestActor->GetCommandMoveSeq();
			const FVector MoveLocation = TestActor->GetCommandMoveLocation();
			if (!MoveLocation.IsNearlyZero() && Marine)
			{
				if (UCharacterMovementComponent* Movement = Marine->GetCharacterMovement())
				{
					Movement->StopMovementImmediately();
				}
				Marine->SetActorLocation(MoveLocation, false, nullptr, ETeleportType::TeleportPhysics);
				Marine->RefreshStationInteraction();
			}
		}
		if (bKeyDown)
		{
			ReleasePendingKey();
		}
		UE_LOG(LogAetherwakeEmpires, Warning,
			TEXT("[BenchNetObserve] command seq %d: case %d (%s) slot=%d crate='%s' at %.2f s."),
			LastCommandSeq, ActiveCase, *SRNetBenchTest::GetCaseTitle(ActiveCase),
			CommandSlot, *TestActor->GetCommandCrateLabel(), TotalTime);
	}

	if (ActiveCase < 1 || ActiveCase > SRNetBenchTest::NumCases || bCaseChecked)
	{
		return;
	}

	const FString Step = FString::Printf(TEXT("Case %d client: %s"), ActiveCase, *SRNetBenchTest::GetCaseTitle(ActiveCase));
	USRWeaponInventoryComponent* Inventory = Marine->GetWeaponInventory();
	ASRWeaponBase* Weapon = Marine->GetEquippedWeapon();
	const int32 SlotIndex = FMath::Clamp(CommandSlot, 0, SRWeaponCatalog::NumModSlots - 1);
	const ESRWeaponModSlot Slot = SRWeaponCatalog::SlotFromIndex(SlotIndex);

	auto Pass = [this, &Step](const FString& Detail)
	{
		Check(true, Step, Detail);
		bCaseChecked = true;
		++CompletedCases;
		Marine->Server_ConfirmCustomizationStep(TestActor->GetCommandSeq());
		UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[BenchNetObserve] case %d acknowledged at %.2f s."),
			ActiveCase, TotalTime);
	};
	auto FailTimeout = [this, &Step](const FString& Detail)
	{
		Check(false, Step, FString::Printf(TEXT("timeout: %s"), *Detail));
		bCaseChecked = true;
		++CompletedCases;
		Marine->Server_ConfirmCustomizationStep(TestActor->GetCommandSeq());
	};

	switch (ActiveCase)
	{
	case SRNetBenchTest::InitialState:
	{
		FString StarterDetail;
		const bool bStarterOk = SRNetBenchTest::VerifyStarterInventory(Marine, StarterDetail);
		int32 Opened = 0;
		const int32 Searchable = SRNetBenchTest::CountSearchableCrates(Marine->GetWorld(), &Opened);
		const bool bBenchOk = SRNetBenchTest::HasWeaponBench(Marine->GetWorld());
		const bool bWeaponOk = Marine->GetEquippedWeapon() != nullptr;
		if (bStarterOk && bBenchOk && bWeaponOk && Searchable >= 2 && Opened == 0)
		{
			Pass(FString::Printf(TEXT("bench=1 crates=2 searchableCrates=%d openedCrates=%d | fixturesOk=1 %s"),
				Searchable, Opened, *StarterDetail));
		}
		else if (StageTime > 35.0f)
		{
			FailTimeout(FString::Printf(TEXT("benchOk=%d weaponOk=%d searchableCrates=%d openedCrates=%d %s"),
				bBenchOk ? 1 : 0, bWeaponOk ? 1 : 0, Searchable, Opened, *StarterDetail));
		}
		return;
	}
	case SRNetBenchTest::SearchCrate1:
	case SRNetBenchTest::SearchCrate2:
	{
		const FString Label = TestActor->GetCommandCrateLabel();
		ASRLootCrate* Crate = SRNetBenchTest::FindCrateByLabel(Marine->GetWorld(), Label);
		if (!bActionSent)
		{
			Marine->RefreshStationInteraction();
			if (Crate && Marine->FindNearbyLootCrate() == Crate)
			{
				TargetCrate = Crate;
				TapKey(EKeys::E);
			}
			else if (StageTime > 35.0f)
			{
				FailTimeout(FString::Printf(TEXT("crate '%s' not in range: nearby='%s'"), *Label,
					Marine->FindNearbyLootCrate() ? *Marine->FindNearbyLootCrate()->GetCrateLabel() : TEXT("none")));
			}
			return;
		}
		if (bKeyDown)
		{
			if (StageTime > 35.0f) FailTimeout(TEXT("key still down"));
			return;
		}
		ASRLootCrate* Target = TargetCrate.IsValid() ? TargetCrate.Get() : Crate;
		SRNetBenchTest::FCrateCheck Expected;
		Expected.CrateLabel = Label;
		const bool bFirstCrate = ActiveCase == SRNetBenchTest::SearchCrate1;
		const int32 CrateNumber = bFirstCrate ? 1 : 2;
		Expected.ExpectedParts = SRNetBenchTest::StarterParts + SRNetBenchTest::CratePartCount * CrateNumber;
		Expected.ExpectedAlloy = bFirstCrate ? SRNetBenchTest::StarterAlloy + SRNetBenchTest::Crate1AlloyGain : SRNetBenchTest::AlloyAfterCrates;
		Expected.ExpectedOwnedWeapons = bFirstCrate ? SRNetBenchTest::StarterOwnedWeapons : SRNetBenchTest::OwnedAfterCrates;
		Expected.ExpectedOpenedCrates = CrateNumber;
		Expected.ExpectedNotice = SRNetBenchTest::ExpectedCrateNotice(Target, !bFirstCrate);
		FString Detail;
		if (SRNetBenchTest::VerifyCrateSearch(Marine, Expected, Detail))
		{
			Pass(Detail);
		}
		else if (StageTime > 35.0f)
		{
			FailTimeout(Detail);
		}
		return;
	}
	case SRNetBenchTest::OpenBench:
	{
		if (!bActionSent)
		{
			Marine->RefreshStationInteraction();
			if (Marine->IsWeaponBenchOpen() == false && Marine->FindNearbyWeaponBench() != nullptr)
			{
				TapKey(EKeys::B);
			}
			else if (Marine->FindNearbyWeaponBench() == nullptr && StageTime > 35.0f)
			{
				FailTimeout(TEXT("weapon bench not in range"));
			}
			return;
		}
		if (bKeyDown) return;
		SRNetBenchTest::FBenchCheck Expected;
		Expected.ExpectedParts = SRNetBenchTest::StarterParts + SRNetBenchTest::CratePartCount * 2;
		Expected.ExpectedAlloy = SRNetBenchTest::AlloyAfterCrates;
		Expected.ExpectedWeaponId = TEXT("standard_assault_rifle");
		Expected.ExpectedNotice = SRNetBenchTest::OpenBenchNotice();
		FString StateDetail;
		const bool bStateOk = SRNetBenchTest::VerifyBenchState(Marine, Expected, StateDetail);
		const bool bPanelOpen = Marine->IsWeaponBenchOpen();
		const FString Detail = FString::Printf(TEXT("panelOpen=%d | %s"), bPanelOpen ? 1 : 0, *StateDetail);
		if (bStateOk && bPanelOpen)
		{
			Pass(Detail);
		}
		else if (StageTime > 35.0f)
		{
			FailTimeout(Detail);
		}
		return;
	}
	case SRNetBenchTest::SelectSlot:
	{
		if (!bActionSent)
		{
			Marine->RefreshStationInteraction();
			if (Marine->IsWeaponBenchOpen() && Marine->FindNearbyWeaponBench() != nullptr)
			{
				static const FKey SlotKeys[] = { EKeys::One, EKeys::Two, EKeys::Three, EKeys::Four, EKeys::Five, EKeys::Six };
				TapKey(SlotKeys[FMath::Clamp(CommandSlot, 0, 5)]);
			}
			else if (StageTime > 35.0f)
			{
				FailTimeout(TEXT("bench panel not open or out of range"));
			}
			return;
		}
		if (bKeyDown) return;
		FString NoticeDetail;
		const bool bNoticeOk = SRNetBenchTest::VerifyNotice(Marine, SRNetBenchTest::SlotNotice(CommandSlot), NoticeDetail);
		const bool bSlotOk = Marine->GetBenchSelectedSlot() == CommandSlot;
		const FString Detail = FString::Printf(TEXT("selectedSlot=%d slotOk=%d | %s sig=%s"),
			Marine->GetBenchSelectedSlot(), bSlotOk ? 1 : 0, *NoticeDetail, *SRNetBenchTest::StateSignature(Marine));
		if (bSlotOk && bNoticeOk)
		{
			Pass(Detail);
		}
		else if (StageTime > 35.0f)
		{
			FailTimeout(Detail);
		}
		return;
	}
	case SRNetBenchTest::SwapIn:
	{
		if (!bActionSent)
		{
			Marine->RefreshStationInteraction();
			if (!Marine->IsWeaponBenchOpen() || !Marine->FindNearbyWeaponBench() || !Inventory || !Weapon)
			{
				if (StageTime > 35.0f) FailTimeout(TEXT("bench panel not open or out of range"));
				return;
			}
			if (!bPrepared)
			{
				bPrepared = true;
				LooseBeforeSwap = Inventory->GetPartCount();
				LooseSerialsBeforeSwap = SRNetBenchTest::LooseSerials(Inventory);
				bHadFittedBeforeSwap = Weapon->GetEquippedPart(Slot) != nullptr;
			}
			TapKey(EKeys::E);
			return;
		}
		if (bKeyDown) return;
		const FSRPartInstance* Fitted = Weapon ? Weapon->GetEquippedPart(Slot) : nullptr;
		if (!Fitted)
		{
			if (StageTime > 35.0f) FailTimeout(TEXT("no fitted part replicated yet"));
			return;
		}
		const bool bFromLoose = LooseSerialsBeforeSwap.Contains(Fitted->Serial);
		SRNetBenchTest::FBenchCheck Expected;
		Expected.ExpectedParts = LooseBeforeSwap - (bHadFittedBeforeSwap ? 0 : 1);
		Expected.ExpectedAlloy = SRNetBenchTest::AlloyAfterCrates;
		Expected.ExpectedWeaponId = TEXT("standard_assault_rifle");
		Expected.FittedSlot = SlotIndex;
		Expected.ExpectedFittedSerial = Fitted->Serial;
		Expected.ExpectedFittedLevel = Fitted->UpgradeLevel;
		Expected.ExpectedNotice = SRNetBenchTest::SwapNotice(Fitted, SlotIndex);
		FString StateDetail;
		const bool bStateOk = SRNetBenchTest::VerifyBenchState(Marine, Expected, StateDetail);
		const FString Detail = FString::Printf(TEXT("looseBefore=%d hadFittedBefore=%d fromLoose=%d | %s"),
			LooseBeforeSwap, bHadFittedBeforeSwap ? 1 : 0, bFromLoose ? 1 : 0, *StateDetail);
		if (bStateOk && bFromLoose)
		{
			SerialAfterFirst = Fitted->Serial;
			FirstFittedPartId = Fitted->PartId;
			Pass(Detail);
		}
		else if (StageTime > 35.0f)
		{
			FailTimeout(Detail);
		}
		return;
	}
	case SRNetBenchTest::SwapNext:
	{
		if (!bActionSent)
		{
			Marine->RefreshStationInteraction();
			if (Marine->IsWeaponBenchOpen() && Marine->FindNearbyWeaponBench() != nullptr)
			{
				TapKey(EKeys::E);
			}
			else if (StageTime > 35.0f)
			{
				FailTimeout(TEXT("bench panel not open or out of range"));
			}
			return;
		}
		if (bKeyDown) return;
		const FSRPartInstance* Fitted = Weapon ? Weapon->GetEquippedPart(Slot) : nullptr;
		if (!Fitted)
		{
			if (StageTime > 35.0f) FailTimeout(TEXT("no next fitted part replicated yet"));
			return;
		}
		const bool bChanged = SerialAfterFirst != 0 && Fitted->Serial != SerialAfterFirst;
		SRNetBenchTest::FBenchCheck Expected;
		Expected.ExpectedParts = LooseBeforeSwap - (bHadFittedBeforeSwap ? 0 : 1);
		Expected.ExpectedAlloy = SRNetBenchTest::AlloyAfterCrates;
		Expected.ExpectedWeaponId = TEXT("standard_assault_rifle");
		Expected.FittedSlot = SlotIndex;
		Expected.ExpectedFittedSerial = Fitted->Serial;
		Expected.ExpectedFittedLevel = Fitted->UpgradeLevel;
		Expected.ExpectedNotice = SRNetBenchTest::SwapNotice(Fitted, SlotIndex);
		FString StateDetail;
		const bool bStateOk = SRNetBenchTest::VerifyBenchState(Marine, Expected, StateDetail);
		const FString Detail = FString::Printf(TEXT("fittedSerial=%d -> %d changed=%d | %s"),
			SerialAfterFirst, Fitted->Serial, bChanged ? 1 : 0, *StateDetail);
		if (bStateOk && bChanged)
		{
			SerialAfterSecond = Fitted->Serial;
			Pass(Detail);
		}
		else if (StageTime > 35.0f)
		{
			FailTimeout(Detail);
		}
		return;
	}
	case SRNetBenchTest::SwapPrev:
	{
		if (!bActionSent)
		{
			Marine->RefreshStationInteraction();
			if (Marine->IsWeaponBenchOpen() && Marine->FindNearbyWeaponBench() != nullptr)
			{
				TapKey(EKeys::Z);
			}
			else if (StageTime > 35.0f)
			{
				FailTimeout(TEXT("bench panel not open or out of range"));
			}
			return;
		}
		if (bKeyDown) return;
		const FSRPartInstance* Fitted = Weapon ? Weapon->GetEquippedPart(Slot) : nullptr;
		if (!Fitted)
		{
			if (StageTime > 35.0f) FailTimeout(TEXT("no previous fitted part replicated yet"));
			return;
		}
		const bool bReturned = SerialAfterSecond != 0 && FirstFittedPartId != NAME_None
			&& Fitted->Serial != SerialAfterSecond && Fitted->PartId == FirstFittedPartId;
		SRNetBenchTest::FBenchCheck Expected;
		Expected.ExpectedParts = LooseBeforeSwap - (bHadFittedBeforeSwap ? 0 : 1);
		Expected.ExpectedAlloy = SRNetBenchTest::AlloyAfterCrates;
		Expected.ExpectedWeaponId = TEXT("standard_assault_rifle");
		Expected.FittedSlot = SlotIndex;
		Expected.ExpectedFittedSerial = Fitted->Serial;
		Expected.ExpectedFittedLevel = Fitted->UpgradeLevel;
		Expected.ExpectedNotice = SRNetBenchTest::SwapNotice(Fitted, SlotIndex);
		FString StateDetail;
		const bool bStateOk = SRNetBenchTest::VerifyBenchState(Marine, Expected, StateDetail);
		const FString Detail = FString::Printf(TEXT("fittedSerial=%d -> %d expectedPart=%s | %s"),
			SerialAfterSecond, Fitted->Serial, *FirstFittedPartId.ToString(), *StateDetail);
		if (bStateOk && bReturned)
		{
			SerialAfterFirst = Fitted->Serial;
			Pass(Detail);
		}
		else if (StageTime > 35.0f)
		{
			FailTimeout(Detail);
		}
		return;
	}
	case SRNetBenchTest::UpgradeFitted:
	{
		if (!bActionSent)
		{
			Marine->RefreshStationInteraction();
			if (!Marine->IsWeaponBenchOpen() || !Marine->FindNearbyWeaponBench() || !Inventory || !Weapon)
			{
				if (StageTime > 35.0f) FailTimeout(TEXT("bench panel not open or out of range"));
				return;
			}
			if (!bPrepared)
			{
				bPrepared = true;
				if (const FSRPartInstance* Fitted = Weapon->GetEquippedPart(Slot))
				{
					FittedSerialBeforeUpgrade = Fitted->Serial;
					FittedLevelBeforeUpgrade = Fitted->UpgradeLevel;
					FittedUpgradeCost = SRWeaponCatalog::GetUpgradeCost(
						FMath::Clamp(Fitted->UpgradeLevel, 0, SRWeaponCatalog::MaxUpgradeLevel - 1) + 1);
				}
				AlloyBeforeFittedUpgrade = Inventory->GetAlloy();
			}
			TapKey(EKeys::V);
			return;
		}
		if (bKeyDown) return;
		const FSRPartInstance* Fitted = Weapon ? Weapon->GetEquippedPart(Slot) : nullptr;
		if (!Fitted)
		{
			if (StageTime > 35.0f) FailTimeout(TEXT("no upgraded fitted part replicated yet"));
			return;
		}
		const bool bLevelOk = Fitted->Serial == FittedSerialBeforeUpgrade
			&& Fitted->UpgradeLevel == FittedLevelBeforeUpgrade + 1;
		SRNetBenchTest::FBenchCheck Expected;
		Expected.ExpectedParts = LooseBeforeSwap - (bHadFittedBeforeSwap ? 0 : 1);
		Expected.ExpectedAlloy = AlloyBeforeFittedUpgrade - FittedUpgradeCost;
		Expected.ExpectedWeaponId = TEXT("standard_assault_rifle");
		Expected.FittedSlot = SlotIndex;
		Expected.ExpectedFittedSerial = FittedSerialBeforeUpgrade;
		Expected.ExpectedFittedLevel = FittedLevelBeforeUpgrade + 1;
		Expected.ExpectedNotice = SRNetBenchTest::UpgradeFittedNotice(Fitted, FittedUpgradeCost);
		FString StateDetail;
		const bool bStateOk = SRNetBenchTest::VerifyBenchState(Marine, Expected, StateDetail);
		const FString Detail = FString::Printf(TEXT("level=%d -> %d alloy=%d -> %d cost=%d | %s"),
			FittedLevelBeforeUpgrade, Fitted->UpgradeLevel, AlloyBeforeFittedUpgrade,
			Inventory ? Inventory->GetAlloy() : -1, FittedUpgradeCost, *StateDetail);
		if (bStateOk && bLevelOk)
		{
			Pass(Detail);
		}
		else if (StageTime > 35.0f)
		{
			FailTimeout(Detail);
		}
		return;
	}
	case SRNetBenchTest::SelectLoose:
	{
		if (!bActionSent)
		{
			Marine->RefreshStationInteraction();
			if (Marine->IsWeaponBenchOpen() && Marine->FindNearbyWeaponBench() != nullptr)
			{
				TapKey(EKeys::F);
			}
			else if (StageTime > 35.0f)
			{
				FailTimeout(TEXT("bench panel not open or out of range"));
			}
			return;
		}
		if (bKeyDown) return;
		const int32 Serial = Marine->GetBenchSelectedLooseSerial();
		const FSRPartInstance* Part = Inventory ? Inventory->FindPart(Serial) : nullptr;
		if (Part)
		{
			FString NoticeDetail;
			const bool bNoticeOk = SRNetBenchTest::VerifyNotice(Marine, SRNetBenchTest::LoosePartNotice(*Part), NoticeDetail);
			const FString Detail = FString::Printf(TEXT("selectedLoose=%d part=%s level=%d | %s sig=%s"),
				Serial, *Part->PartId.ToString(), Part->UpgradeLevel, *NoticeDetail, *SRNetBenchTest::StateSignature(Marine));
			if (bNoticeOk)
			{
				LooseSerialToUpgrade = Serial;
				LooseLevelBeforeUpgrade = Part->UpgradeLevel;
				Pass(Detail);
				return;
			}
		}
		if (StageTime > 35.0f)
		{
			FailTimeout(FString::Printf(TEXT("no selected loose part with notice: serial=%d notice='%s'"),
				Serial, *Marine->GetStationNotice()));
		}
		return;
	}
	case SRNetBenchTest::UpgradeLoose:
	{
		if (!bActionSent)
		{
			Marine->RefreshStationInteraction();
			if (!Marine->IsWeaponBenchOpen() || !Marine->FindNearbyWeaponBench() || !Inventory)
			{
				if (StageTime > 35.0f) FailTimeout(TEXT("bench panel not open or out of range"));
				return;
			}
			if (!bPrepared)
			{
				bPrepared = true;
				LooseSnapshotBeforeUpgradeLoose = Inventory->GetParts();
				LooserUpgradeAlloyBefore = Inventory->GetAlloy();
			}
			TapKey(EKeys::U);
			return;
		}
		if (bKeyDown) return;
		FSRPartInstance UpgradedPart;
		int32 UpgradedCount = 0;
		bool bSameSerials = Inventory && Inventory->GetPartCount() == LooseSnapshotBeforeUpgradeLoose.Num();
		if (Inventory)
		{
			for (const FSRPartInstance& Current : Inventory->GetParts())
			{
				const FSRPartInstance* Before = nullptr;
				for (const FSRPartInstance& Old : LooseSnapshotBeforeUpgradeLoose)
				{
					if (Old.Serial == Current.Serial)
					{
						Before = &Old;
						break;
					}
				}
				if (!Before)
				{
					bSameSerials = false;
					continue;
				}
				if (Current.UpgradeLevel != Before->UpgradeLevel)
				{
					++UpgradedCount;
					UpgradedPart = Current;
				}
			}
		}
		if (UpgradedCount != 1 || UpgradedPart.Serial <= 0)
		{
			if (StageTime > 35.0f)
			{
				FailTimeout(FString::Printf(TEXT("waiting for one loose upgrade: count=%d parts=%d alloy=%d notice='%s'"),
					UpgradedCount, Inventory ? Inventory->GetPartCount() : -1,
					Inventory ? Inventory->GetAlloy() : -1, *Marine->GetStationNotice()));
			}
			return;
		}
		const int32 Cost = SRWeaponCatalog::GetUpgradeCost(
			FMath::Clamp(UpgradedPart.UpgradeLevel - 1, 0, SRWeaponCatalog::MaxUpgradeLevel - 1) + 1);
		const int32 ExpectedAlloy = LooserUpgradeAlloyBefore - Cost;
		const bool bSelectedUpgraded = UpgradedPart.Serial == LooseSerialToUpgrade;
		SRNetBenchTest::FBenchCheck Expected;
		Expected.ExpectedParts = LooseSnapshotBeforeUpgradeLoose.Num();
		Expected.ExpectedAlloy = ExpectedAlloy;
		Expected.ExpectedWeaponId = TEXT("standard_assault_rifle");
		Expected.FittedSlot = SlotIndex;
		Expected.ExpectedFittedSerial = SerialAfterFirst;
		Expected.ExpectedFittedLevel = FittedLevelBeforeUpgrade + 1;
		Expected.ExpectedNotice = SRNetBenchTest::UpgradeLooseNotice(&UpgradedPart, Cost);
		FString StateDetail;
		const bool bStateOk = SRNetBenchTest::VerifyBenchState(Marine, Expected, StateDetail);
		const FString Detail = FString::Printf(
			TEXT("upgradedSerial=%d selectedSerial=%d selectedUpgraded=%d level=%d->%d alloy=%d->%d cost=%d sameSerials=%d | %s"),
			UpgradedPart.Serial, LooseSerialToUpgrade, bSelectedUpgraded ? 1 : 0,
			UpgradedPart.UpgradeLevel - 1, UpgradedPart.UpgradeLevel, LooserUpgradeAlloyBefore,
			Inventory ? Inventory->GetAlloy() : -1, Cost, bSameSerials ? 1 : 0, *StateDetail);
		if (bStateOk && bSameSerials && bSelectedUpgraded)
		{
			Pass(Detail);
		}
		else if (StageTime > 35.0f)
		{
			FailTimeout(Detail);
		}
		return;
	}
	case SRNetBenchTest::SelectScrap:
	{
		if (!bActionSent)
		{
			Marine->RefreshStationInteraction();
			if (Marine->IsWeaponBenchOpen() && Marine->FindNearbyWeaponBench() != nullptr)
			{
				TapKey(EKeys::F);
			}
			else if (StageTime > 35.0f)
			{
				FailTimeout(TEXT("bench panel not open or out of range"));
			}
			return;
		}
		if (bKeyDown) return;
		const int32 Serial = Marine->GetBenchSelectedLooseSerial();
		const FSRPartInstance* Part = Inventory ? Inventory->FindPart(Serial) : nullptr;
		if (Part && Serial != LooseSerialToUpgrade)
		{
			FString NoticeDetail;
			const bool bNoticeOk = SRNetBenchTest::VerifyNotice(Marine, SRNetBenchTest::LoosePartNotice(*Part), NoticeDetail);
			const FString Detail = FString::Printf(TEXT("scrapSerial=%d previousSerial=%d part=%s level=%d | %s sig=%s"),
				Serial, LooseSerialToUpgrade, *Part->PartId.ToString(), Part->UpgradeLevel,
				*NoticeDetail, *SRNetBenchTest::StateSignature(Marine));
			if (bNoticeOk)
			{
				LooseSerialToScrap = Serial;
				const FSRPartDefinition* Def = SRWeaponCatalog::FindPart(Part->PartId);
				LooseScrapYield = Def ? SRWeaponCatalog::GetScrapYield(Def->Rarity) : 0;
				Pass(Detail);
				return;
			}
		}
		if (StageTime > 35.0f)
		{
			FailTimeout(FString::Printf(TEXT("no second loose part selected: serial=%d previous=%d notice='%s'"),
				Serial, LooseSerialToUpgrade, *Marine->GetStationNotice()));
		}
		return;
	}
	case SRNetBenchTest::ScrapLoose:
	{
		if (!bActionSent)
		{
			Marine->RefreshStationInteraction();
			if (!Marine->IsWeaponBenchOpen() || !Marine->FindNearbyWeaponBench() || !Inventory)
			{
				if (StageTime > 35.0f) FailTimeout(TEXT("bench panel not open or out of range"));
				return;
			}
			if (!bPrepared)
			{
				bPrepared = true;
				LooseSnapshotBeforeScrap = Inventory->GetParts();
				AlloyBeforeScrap = Inventory->GetAlloy();
			}
			TapKey(EKeys::G);
			return;
		}
		if (bKeyDown) return;
		FSRPartInstance Removed;
		int32 RemovedCount = 0;
		bool bOtherChangesOk = Inventory && Inventory->GetPartCount() == LooseSnapshotBeforeScrap.Num() - 1;
		if (Inventory)
		{
			for (const FSRPartInstance& Old : LooseSnapshotBeforeScrap)
			{
				const FSRPartInstance* Current = Inventory->FindPart(Old.Serial);
				if (!Current)
				{
					Removed = Old;
					++RemovedCount;
				}
				else if (Current->UpgradeLevel != Old.UpgradeLevel || Current->PartId != Old.PartId)
				{
					bOtherChangesOk = false;
				}
			}
			for (const FSRPartInstance& Current : Inventory->GetParts())
			{
				bool bFoundInSnapshot = false;
				for (const FSRPartInstance& Old : LooseSnapshotBeforeScrap)
				{
					if (Old.Serial == Current.Serial)
					{
						bFoundInSnapshot = true;
						break;
					}
				}
				if (!bFoundInSnapshot)
				{
					bOtherChangesOk = false;
				}
			}
		}
		if (RemovedCount != 1)
		{
			if (StageTime > 35.0f)
			{
				FailTimeout(FString::Printf(TEXT("waiting for one scrap: removed=%d parts=%d alloy=%d notice='%s'"),
					RemovedCount, Inventory ? Inventory->GetPartCount() : -1,
					Inventory ? Inventory->GetAlloy() : -1, *Marine->GetStationNotice()));
			}
			return;
		}
		const FSRPartDefinition* Def = SRWeaponCatalog::FindPart(Removed.PartId);
		const int32 Yield = Def ? SRWeaponCatalog::GetScrapYield(Def->Rarity) : 0;
		const int32 ExpectedAlloy = AlloyBeforeScrap + Yield;
		const bool bSelectedScrapped = Removed.Serial == LooseSerialToScrap && Yield == LooseScrapYield;
		SRNetBenchTest::FBenchCheck Expected;
		Expected.ExpectedParts = LooseSnapshotBeforeScrap.Num() - 1;
		Expected.ExpectedAlloy = ExpectedAlloy;
		Expected.ExpectedWeaponId = TEXT("standard_assault_rifle");
		Expected.FittedSlot = SlotIndex;
		Expected.ExpectedFittedSerial = SerialAfterFirst;
		Expected.ExpectedFittedLevel = FittedLevelBeforeUpgrade + 1;
		Expected.ExpectedNotice = SRNetBenchTest::ScrapNotice(Removed, Yield);
		FString StateDetail;
		const bool bStateOk = SRNetBenchTest::VerifyBenchState(Marine, Expected, StateDetail);
		const FString Detail = FString::Printf(
			TEXT("removedSerial=%d selectedSerial=%d selectedScrapped=%d part=%s yield=%d alloy=%d->%d otherOk=%d | %s"),
			Removed.Serial, LooseSerialToScrap, bSelectedScrapped ? 1 : 0, *Removed.PartId.ToString(),
			Yield, AlloyBeforeScrap, Inventory ? Inventory->GetAlloy() : -1, bOtherChangesOk ? 1 : 0, *StateDetail);
		if (bStateOk && bOtherChangesOk && bSelectedScrapped && Yield > 0)
		{
			Pass(Detail);
		}
		else if (StageTime > 35.0f)
		{
			FailTimeout(Detail);
		}
		return;
	}
	case SRNetBenchTest::CloseBench:
	{
		if (!bActionSent)
		{
			if (Marine->IsWeaponBenchOpen())
			{
				TapKey(EKeys::B);
			}
			else if (StageTime > 35.0f)
			{
				FailTimeout(TEXT("bench panel was not open for close"));
			}
			return;
		}
		if (bKeyDown) return;
		FString NoticeDetail;
		const bool bNoticeOk = SRNetBenchTest::VerifyNotice(Marine, SRNetBenchTest::ClosedBenchNotice(), NoticeDetail);
		const bool bPanelClosed = !Marine->IsWeaponBenchOpen();
		const FString Detail = FString::Printf(TEXT("panelOpen=%d | %s sig=%s"),
			Marine->IsWeaponBenchOpen() ? 1 : 0, *NoticeDetail, *SRNetBenchTest::StateSignature(Marine));
		if (bPanelClosed && bNoticeOk)
		{
			Pass(Detail);
		}
		else if (StageTime > 35.0f)
		{
			FailTimeout(Detail);
		}
		return;
	}
	default:
		return;
	}
}

void ASRNetBenchObserver::Finish()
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
	UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[BenchNetObserve] %s"), *Summary);

	TArray<FString> Lines;
	Lines.Add(SRBuildMarker());
	Lines.Append(Results);
	const FString Path = FPaths::ProjectSavedDir() / TEXT("NetBenchClientReport.txt");
	FFileHelper::SaveStringToFile(FString::Join(Lines, TEXT("\n")) + TEXT("\n"), *Path);
	UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[BenchNetObserve] report written to %s"), *Path);

	// Exit directly so a host shutdown cannot cancel a client quit timer through map travel.
	FPlatformMisc::RequestExit(false);
}
