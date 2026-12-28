#include "Tests/SRNetBenchTest.h"

#include "AetherwakeEmpires.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerController.h"
#include "HAL/PlatformMisc.h"
#include "Kismet/KismetSystemLibrary.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Net/UnrealNetwork.h"
#include "Player/SRMarineCharacter.h"
#include "Station/SRLootCrate.h"
#include "Station/SRWeaponBench.h"
#include "Tests/SRNetBenchTestCommon.h"
#include "Tests/SRNetTestSwitch.h"
#include "Weapons/SRWeaponBase.h"
#include "Weapons/SRWeaponCatalog.h"
#include "Weapons/SRWeaponInventoryComponent.h"

ASRNetBenchTest::ASRNetBenchTest()
{
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.TickInterval = 0.0f;
	bReplicates = true;
	bAlwaysRelevant = true;
}

void ASRNetBenchTest::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);
	DOREPLIFETIME(ASRNetBenchTest, CommandSeq);
	DOREPLIFETIME(ASRNetBenchTest, CommandedCase);
	DOREPLIFETIME(ASRNetBenchTest, CommandCrateLabel);
	DOREPLIFETIME(ASRNetBenchTest, CommandSlot);
	DOREPLIFETIME(ASRNetBenchTest, CommandMoveSeq);
	DOREPLIFETIME(ASRNetBenchTest, CommandMoveLocation);
	DOREPLIFETIME(ASRNetBenchTest, bAllCasesDone);
}

void ASRNetBenchTest::BeginPlay()
{
	Super::BeginPlay();
	Results.Reset();
	UE_LOG(LogAetherwakeEmpires, Warning,
		TEXT("[BenchNetHost] weapon bench and crate search net test starting, waiting for the client."));
}

APlayerController* ASRNetBenchTest::FindLocalController() const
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

ASRMarineCharacter* ASRNetBenchTest::FindHostMarine() const
{
	APlayerController* PC = FindLocalController();
	return PC ? Cast<ASRMarineCharacter>(PC->GetPawn()) : nullptr;
}

ASRMarineCharacter* ASRNetBenchTest::FindOtherMarine() const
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

void ASRNetBenchTest::ApplyHostNetSettings()
{
	if (bHostNetApplied)
	{
		return;
	}
	APlayerController* PC = FindLocalController();
	if (!PC)
	{
		return;
	}
	bHostNetApplied = true;
	int32 HostLoss = 0;
	if (FParse::Value(FCommandLine::Get(), TEXT("SRHostLoss="), HostLoss) && HostLoss > 0)
	{
		PC->ConsoleCommand(FString::Printf(TEXT("Net PktLoss=%d"), HostLoss));
		UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[BenchNetHost] host link packet loss %d percent"), HostLoss);
	}
	int32 HostLag = 0;
	if (FParse::Value(FCommandLine::Get(), TEXT("SRHostLag="), HostLag) && HostLag > 0)
	{
		const FString Reply = PC->ConsoleCommand(FString::Printf(TEXT("Net PktLag=%d"), HostLag));
		PC->ConsoleCommand(FString::Printf(TEXT("Net PktLagVariance=%d"), FMath::Max(1, HostLag / 4)));
		UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[BenchNetHost] host link latency %d ms: %s"),
			HostLag, *Reply.TrimStartAndEnd());
	}
}

void ASRNetBenchTest::Check(bool bCondition, const FString& Step, const FString& Detail)
{
	++Checks;
	const FString Line = FString::Printf(TEXT("%s  %-58s %s"), bCondition ? TEXT("PASS") : TEXT("FAIL"), *Step, *Detail);
	Results.Add(Line);
	if (bCondition)
	{
		UE_LOG(LogAetherwakeEmpires, Log, TEXT("[BenchNetHost] %s"), *Line);
	}
	else
	{
		++Failures;
		UE_LOG(LogAetherwakeEmpires, Error, TEXT("[BenchNetHost] %s"), *Line);
	}
}

bool ASRNetBenchTest::CollectFixtures()
{
	UWorld* World = GetWorld();
	if (!World)
	{
		return false;
	}
	if (!bFixturesSpawned)
	{
		bFixturesSpawned = true;
		FActorSpawnParameters Params;
		Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
		Bench = World->SpawnActor<ASRWeaponBench>(ASRWeaponBench::StaticClass(),
			FVector(400.0f, -1400.0f, 0.0f), FRotator::ZeroRotator, Params);
		ASRLootCrate* Crate0 = World->SpawnActor<ASRLootCrate>(ASRLootCrate::StaticClass(),
			FVector(-1500.0f, -1300.0f, 0.0f), FRotator::ZeroRotator, Params);
		ASRLootCrate* Crate1 = World->SpawnActor<ASRLootCrate>(ASRLootCrate::StaticClass(),
			FVector(-1500.0f, -600.0f, 0.0f), FRotator::ZeroRotator, Params);
		if (Crate0)
		{
			Crate0->InitCrate(100, 0, TEXT("Net Bench Supply Crate A"));
			Crates.Add(Crate0);
		}
		if (Crate1)
		{
			Crate1->InitCrate(100, 1, TEXT("Net Bench Supply Crate B"));
			Crates.Add(Crate1);
		}
		SearchableCrateCount = Crates.Num();
	}
	if (!Bench || Crates.Num() < 2)
	{
		return false;
	}
	for (const ASRLootCrate* Crate : Crates)
	{
		if (!Crate || !SRWeaponCatalog::FindWeapon(Crate->GetContainedWeaponId())
			|| Crate->GetContainedPartIds().Num() != SRNetBenchTest::CratePartCount)
		{
			return false;
		}
		for (const FName& PartId : Crate->GetContainedPartIds())
		{
			if (!SRWeaponCatalog::FindPart(PartId))
			{
				return false;
			}
		}
	}
	return true;
}

void ASRNetBenchTest::PlaceClientNear(const AActor* Target, float DistanceCm)
{
	if (!Target || !ClientMarine)
	{
		return;
	}
	const FVector TargetLoc = Target->GetActorLocation();
	FVector Desired = TargetLoc + FVector(0.0f, DistanceCm, 0.0f);
	Desired.Z = 100.0f;
	// On L_Station the generator places its own crates and bench in the rooms. Pick the spot
	// on the interaction circle that is farthest from any other crate or bench, so the target
	// fixture is the nearest one for the client's E and B key checks.
	const bool bPlaceNearCrate = Target->IsA<ASRLootCrate>();
	const bool bPlaceNearBench = Target->IsA<ASRWeaponBench>();
	if (UWorld* World = GetWorld())
	{
		if (bPlaceNearCrate || bPlaceNearBench)
		{
			float BestClearanceSq = -1.0f;
			FVector BestDesired = Desired;
			for (int32 Angle = 0; Angle < 360; Angle += 15)
			{
				const FVector Direction = FRotator(0.0f, 90.0f + static_cast<float>(Angle), 0.0f).Vector();
				FVector Candidate = TargetLoc + Direction * DistanceCm;
				Candidate.Z = 100.0f;
				float NearestOtherSq = TNumericLimits<float>::Max();
				if (bPlaceNearCrate)
				{
					for (TActorIterator<ASRLootCrate> It(World); It; ++It)
					{
						if (*It != Target)
						{
							NearestOtherSq = FMath::Min(NearestOtherSq,
								FVector::DistSquared2D(Candidate, It->GetActorLocation()));
						}
					}
				}
				else
				{
					for (TActorIterator<ASRWeaponBench> It(World); It; ++It)
					{
						if (*It != Target)
						{
							NearestOtherSq = FMath::Min(NearestOtherSq,
								FVector::DistSquared2D(Candidate, It->GetActorLocation()));
						}
					}
				}
				if (NearestOtherSq > BestClearanceSq)
				{
					BestClearanceSq = NearestOtherSq;
					BestDesired = Candidate;
				}
			}
			Desired = BestDesired;
		}
	}
	const float Yaw = (TargetLoc - Desired).Rotation().Yaw;
	if (UCharacterMovementComponent* Move = ClientMarine->GetCharacterMovement())
	{
		Move->StopMovementImmediately();
	}
	ClientMarine->SetActorLocation(Desired, false, nullptr, ETeleportType::TeleportPhysics);
	ClientMarine->SetActorRotation(FRotator(0.0f, Yaw, 0.0f));
	ClientMarine->RefreshStationInteraction();
}

void ASRNetBenchTest::StartCase(int32 NewCase)
{
	ActiveCase = NewCase;
	StageTime = 0.0f;
	CommandedCase = NewCase;

	USRWeaponInventoryComponent* Inventory = ClientMarine ? ClientMarine->GetWeaponInventory() : nullptr;
	ASRWeaponBase* Weapon = ClientMarine ? ClientMarine->GetEquippedWeapon() : nullptr;
	const ESRWeaponModSlot Slot = SRWeaponCatalog::SlotFromIndex(FMath::Clamp(SwapSlotIndex, 0, SRWeaponCatalog::NumModSlots - 1));

	switch (NewCase)
	{
	case SRNetBenchTest::SearchCrate1:
		if (Crates.IsValidIndex(0))
		{
			CommandCrateLabel = Crates[0]->GetCrateLabel();
			PlaceClientNear(Crates[0], 170.0f);
			CommandMoveLocation = ClientMarine ? ClientMarine->GetActorLocation() : FVector::ZeroVector;
			++CommandMoveSeq;
		}
		break;
	case SRNetBenchTest::SearchCrate2:
		if (Crates.IsValidIndex(1))
		{
			CommandCrateLabel = Crates[1]->GetCrateLabel();
			PlaceClientNear(Crates[1], 170.0f);
			CommandMoveLocation = ClientMarine ? ClientMarine->GetActorLocation() : FVector::ZeroVector;
			++CommandMoveSeq;
		}
		break;
	case SRNetBenchTest::OpenBench:
		PlaceClientNear(Bench, 190.0f);
		CommandMoveLocation = ClientMarine ? ClientMarine->GetActorLocation() : FVector::ZeroVector;
		++CommandMoveSeq;
		break;
	case SRNetBenchTest::SelectSlot:
		SwapSlotIndex = SRNetBenchTest::PickSwapSlot(Inventory);
		CommandSlot = SwapSlotIndex;
		break;
	case SRNetBenchTest::SwapIn:
		LooseBeforeSwap = Inventory ? Inventory->GetPartCount() : 0;
		LooseSerialsBeforeSwap = SRNetBenchTest::LooseSerials(Inventory);
		bHadFittedBeforeSwap = Weapon && Weapon->GetEquippedPart(Slot) != nullptr;
		break;
	case SRNetBenchTest::SwapNext:
		break;
	case SRNetBenchTest::SwapPrev:
		break;
	case SRNetBenchTest::UpgradeFitted:
		if (Weapon)
		{
			if (const FSRPartInstance* Fitted = Weapon->GetEquippedPart(Slot))
			{
				FittedSerialBeforeUpgrade = Fitted->Serial;
				FittedLevelBeforeUpgrade = Fitted->UpgradeLevel;
				FittedUpgradeCost = SRWeaponCatalog::GetUpgradeCost(FMath::Clamp(Fitted->UpgradeLevel, 0, SRWeaponCatalog::MaxUpgradeLevel - 1) + 1);
			}
		}
		AlloyBeforeFittedUpgrade = Inventory ? Inventory->GetAlloy() : 0;
		break;
	case SRNetBenchTest::SelectLoose:
		break;
	case SRNetBenchTest::UpgradeLoose:
		LooseSnapshotBeforeUpgradeLoose = Inventory ? Inventory->GetParts() : TArray<FSRPartInstance>();
		AlloyBeforeLooseUpgrade = Inventory ? Inventory->GetAlloy() : 0;
		break;
	case SRNetBenchTest::SelectScrap:
		break;
	case SRNetBenchTest::ScrapLoose:
		LooseSnapshotBeforeScrap = Inventory ? Inventory->GetParts() : TArray<FSRPartInstance>();
		AlloyBeforeScrap = Inventory ? Inventory->GetAlloy() : 0;
		break;
	default:
		break;
	}

	++CommandSeq;
	ForceNetUpdate();
	UE_LOG(LogAetherwakeEmpires, Warning,
		TEXT("[BenchNetHost] command seq %d: case %d (%s) slot=%d crate='%s' at %.2f s"),
		CommandSeq, CommandedCase, *SRNetBenchTest::GetCaseTitle(ActiveCase), CommandSlot, *CommandCrateLabel, TotalTime);
}

void ASRNetBenchTest::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	if (bFinished || !HasAuthority())
	{
		return;
	}

	ApplyHostNetSettings();
	TotalTime += DeltaSeconds;

	if (TotalTime > 240.0f)
	{
		Check(false, TEXT("bench and crate network test completes"), TEXT("timeout after 240 s"));
		bAllCasesDone = true;
		ForceNetUpdate();
		Finish();
		return;
	}

	if (!ClientMarine)
	{
		ClientMarine = FindOtherMarine();
	}
	if (!ClientMarine)
	{
		return;
	}

	if (bWaitingDone)
	{
		DoneTime += DeltaSeconds;
		if (DoneTime >= 3.0f)
		{
			Finish();
		}
		return;
	}

	if (!bStarted)
	{
		USRWeaponInventoryComponent* Inventory = ClientMarine->GetWeaponInventory();
		if (!ClientMarine->GetController() || !Inventory || !ClientMarine->GetEquippedWeapon()
			|| Inventory->GetOwnedWeaponIds().Num() < SRNetBenchTest::StarterOwnedWeapons)
		{
			return;
		}
		if (!CollectFixtures())
		{
			return;
		}
		bStarted = true;
		StartCase(SRNetBenchTest::InitialState);
		return;
	}

	if (ActiveCase < 1 || ActiveCase > SRNetBenchTest::NumCases)
	{
		return;
	}

	StageTime += DeltaSeconds;
	const FString Step = FString::Printf(TEXT("Case %d server: %s"), ActiveCase, *SRNetBenchTest::GetCaseTitle(ActiveCase));
	const int32 AckSeq = ClientMarine->GetClientCustomizationAckSeq();
	USRWeaponInventoryComponent* Inventory = ClientMarine->GetWeaponInventory();
	ASRWeaponBase* Weapon = ClientMarine->GetEquippedWeapon();
	const int32 SlotIndex = FMath::Clamp(SwapSlotIndex, 0, SRWeaponCatalog::NumModSlots - 1);
	const ESRWeaponModSlot Slot = SRWeaponCatalog::SlotFromIndex(SlotIndex);

	const bool bHasServerCheck = SRNetBenchTest::IsServerCheckedCase(ActiveCase);
	bool bServerReady = true;
	FString Detail;

	switch (ActiveCase)
	{
	case SRNetBenchTest::InitialState:
	{
		FString StarterDetail;
		const bool bStarterOk = SRNetBenchTest::VerifyStarterInventory(ClientMarine, StarterDetail);
		const int32 Opened = SRNetBenchTest::CountOpenedCrates(ClientMarine->GetWorld());
		const bool bFixturesOk = Bench && Crates.Num() == 2
			&& !Crates[0]->IsOpened() && !Crates[1]->IsOpened() && Opened == 0;
		Detail = FString::Printf(TEXT("bench=1 crates=%d searchableCrates=%d openedCrates=%d | fixturesOk=%d %s"),
			Crates.Num(), SearchableCrateCount, Opened, bFixturesOk ? 1 : 0, *StarterDetail);
		bServerReady = bStarterOk && bFixturesOk;
		break;
	}
	case SRNetBenchTest::SearchCrate1:
	case SRNetBenchTest::SearchCrate2:
	{
		const int32 CrateIndex = ActiveCase == SRNetBenchTest::SearchCrate1 ? 0 : 1;
		const int32 CrateNumber = CrateIndex + 1;
		const bool bFirstCrate = ActiveCase == SRNetBenchTest::SearchCrate1;
		if (Crates.IsValidIndex(CrateIndex))
		{
			SRNetBenchTest::FCrateCheck Expected;
			Expected.CrateLabel = Crates[CrateIndex]->GetCrateLabel();
			Expected.ExpectedParts = SRNetBenchTest::StarterParts + SRNetBenchTest::CratePartCount * CrateNumber;
			Expected.ExpectedAlloy = bFirstCrate ? SRNetBenchTest::StarterAlloy + SRNetBenchTest::Crate1AlloyGain : SRNetBenchTest::AlloyAfterCrates;
			Expected.ExpectedOwnedWeapons = bFirstCrate ? SRNetBenchTest::StarterOwnedWeapons : SRNetBenchTest::OwnedAfterCrates;
			Expected.ExpectedOpenedCrates = CrateNumber;
			Expected.ExpectedNotice = SRNetBenchTest::ExpectedCrateNotice(Crates[CrateIndex], !bFirstCrate);
			bServerReady = SRNetBenchTest::VerifyCrateSearch(ClientMarine, Expected, Detail);
		}
		else
		{
			Detail = TEXT("crate fixture missing");
			bServerReady = false;
		}
		break;
	}
	case SRNetBenchTest::OpenBench:
	{
		SRNetBenchTest::FBenchCheck Expected;
		Expected.ExpectedParts = SRNetBenchTest::StarterParts + SRNetBenchTest::CratePartCount * 2;
		Expected.ExpectedAlloy = SRNetBenchTest::AlloyAfterCrates;
		Expected.ExpectedWeaponId = TEXT("standard_assault_rifle");
		Expected.ExpectedNotice = SRNetBenchTest::OpenBenchNotice();
		bServerReady = SRNetBenchTest::VerifyBenchState(ClientMarine, Expected, Detail);
		break;
	}
	case SRNetBenchTest::SwapIn:
	{
		const FSRPartInstance* Fitted = Weapon ? Weapon->GetEquippedPart(Slot) : nullptr;
		if (!Fitted)
		{
			Detail = TEXT("waiting for the fitted part to replicate");
			bServerReady = false;
			break;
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
		const bool bStateOk = SRNetBenchTest::VerifyBenchState(ClientMarine, Expected, StateDetail);
		Detail = FString::Printf(TEXT("looseBefore=%d hadFittedBefore=%d fromLoose=%d | %s"),
			LooseBeforeSwap, bHadFittedBeforeSwap ? 1 : 0, bFromLoose ? 1 : 0, *StateDetail);
		bServerReady = bStateOk && bFromLoose;
		if (bServerReady)
		{
			SerialAfterFirst = Fitted->Serial;
			FirstFittedPartId = Fitted->PartId;
		}
		break;
	}
	case SRNetBenchTest::SwapNext:
	{
		const FSRPartInstance* Fitted = Weapon ? Weapon->GetEquippedPart(Slot) : nullptr;
		if (!Fitted)
		{
			Detail = TEXT("waiting for the next fitted part to replicate");
			bServerReady = false;
			break;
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
		const bool bStateOk = SRNetBenchTest::VerifyBenchState(ClientMarine, Expected, StateDetail);
		Detail = FString::Printf(TEXT("fittedSerial=%d -> %d changed=%d | %s"),
			SerialAfterFirst, Fitted->Serial, bChanged ? 1 : 0, *StateDetail);
		bServerReady = bStateOk && bChanged;
		if (bServerReady)
		{
			SerialAfterSecond = Fitted->Serial;
		}
		break;
	}
	case SRNetBenchTest::SwapPrev:
	{
		const FSRPartInstance* Fitted = Weapon ? Weapon->GetEquippedPart(Slot) : nullptr;
		if (!Fitted)
		{
			Detail = TEXT("waiting for the previous fitted part to replicate");
			bServerReady = false;
			break;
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
		const bool bStateOk = SRNetBenchTest::VerifyBenchState(ClientMarine, Expected, StateDetail);
		Detail = FString::Printf(TEXT("fittedSerial=%d -> %d expectedPart=%s | %s"),
			SerialAfterSecond, Fitted->Serial, *FirstFittedPartId.ToString(), *StateDetail);
		bServerReady = bStateOk && bReturned;
		if (bServerReady)
		{
			SerialAfterFirst = Fitted->Serial;
		}
		break;
	}
	case SRNetBenchTest::UpgradeFitted:
	{
		const FSRPartInstance* Fitted = Weapon ? Weapon->GetEquippedPart(Slot) : nullptr;
		if (!Fitted)
		{
			Detail = TEXT("waiting for the upgraded fitted part to replicate");
			bServerReady = false;
			break;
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
		const bool bStateOk = SRNetBenchTest::VerifyBenchState(ClientMarine, Expected, StateDetail);
		Detail = FString::Printf(TEXT("level=%d -> %d alloy=%d -> %d cost=%d | %s"),
			FittedLevelBeforeUpgrade, Fitted->UpgradeLevel, AlloyBeforeFittedUpgrade,
			Inventory ? Inventory->GetAlloy() : -1, FittedUpgradeCost, *StateDetail);
		bServerReady = bStateOk && bLevelOk;
		break;
	}
	case SRNetBenchTest::UpgradeLoose:
	{
		if (!Inventory)
		{
			Detail = TEXT("inventory missing");
			bServerReady = false;
			break;
		}
		const FSRPartInstance* UpgradedPart = nullptr;
		int32 UpgradedCount = 0;
		bool bSameSerials = Inventory->GetPartCount() == LooseSnapshotBeforeUpgradeLoose.Num();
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
				UpgradedPart = &Current;
			}
		}
		if (UpgradedCount != 1 || !UpgradedPart)
		{
			Detail = FString::Printf(TEXT("waiting for one loose part upgrade: count=%d parts=%d alloy=%d notice='%s'"),
				UpgradedCount, Inventory->GetPartCount(), Inventory->GetAlloy(), *ClientMarine->GetStationNotice());
			bServerReady = false;
			break;
		}
		const int32 Cost = SRWeaponCatalog::GetUpgradeCost(FMath::Clamp(UpgradedPart->UpgradeLevel - 1, 0, SRWeaponCatalog::MaxUpgradeLevel - 1) + 1);
		const int32 ExpectedAlloy = AlloyBeforeLooseUpgrade - Cost;
		SRNetBenchTest::FBenchCheck Expected;
		Expected.ExpectedParts = LooseSnapshotBeforeUpgradeLoose.Num();
		Expected.ExpectedAlloy = ExpectedAlloy;
		Expected.ExpectedWeaponId = TEXT("standard_assault_rifle");
		Expected.FittedSlot = SlotIndex;
		Expected.ExpectedFittedSerial = SerialAfterFirst;
		Expected.ExpectedFittedLevel = FittedLevelBeforeUpgrade + 1;
		Expected.ExpectedNotice = SRNetBenchTest::UpgradeLooseNotice(UpgradedPart, Cost);
		FString StateDetail;
		const bool bStateOk = SRNetBenchTest::VerifyBenchState(ClientMarine, Expected, StateDetail);
		Detail = FString::Printf(TEXT("upgradedSerial=%d level=%d->%d alloy=%d->%d cost=%d sameSerials=%d | %s"),
			UpgradedPart->Serial, UpgradedPart->UpgradeLevel - 1, UpgradedPart->UpgradeLevel,
			AlloyBeforeLooseUpgrade, Inventory->GetAlloy(), Cost, bSameSerials ? 1 : 0, *StateDetail);
		bServerReady = bStateOk && bSameSerials;
		break;
	}
	case SRNetBenchTest::ScrapLoose:
	{
		if (!Inventory)
		{
			Detail = TEXT("inventory missing");
			bServerReady = false;
			break;
		}
		FSRPartInstance Removed;
		int32 RemovedCount = 0;
		bool bOtherChangesOk = Inventory->GetPartCount() == LooseSnapshotBeforeScrap.Num() - 1;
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
		if (RemovedCount != 1)
		{
			Detail = FString::Printf(TEXT("waiting for one loose part scrap: removed=%d parts=%d alloy=%d notice='%s'"),
				RemovedCount, Inventory->GetPartCount(), Inventory->GetAlloy(), *ClientMarine->GetStationNotice());
			bServerReady = false;
			break;
		}
		const FSRPartDefinition* Def = SRWeaponCatalog::FindPart(Removed.PartId);
		const int32 Yield = Def ? SRWeaponCatalog::GetScrapYield(Def->Rarity) : 0;
		const int32 ExpectedAlloy = AlloyBeforeScrap + Yield;
		SRNetBenchTest::FBenchCheck Expected;
		Expected.ExpectedParts = LooseSnapshotBeforeScrap.Num() - 1;
		Expected.ExpectedAlloy = ExpectedAlloy;
		Expected.ExpectedWeaponId = TEXT("standard_assault_rifle");
		Expected.FittedSlot = SlotIndex;
		Expected.ExpectedFittedSerial = SerialAfterFirst;
		Expected.ExpectedFittedLevel = FittedLevelBeforeUpgrade + 1;
		Expected.ExpectedNotice = SRNetBenchTest::ScrapNotice(Removed, Yield);
		FString StateDetail;
		const bool bStateOk = SRNetBenchTest::VerifyBenchState(ClientMarine, Expected, StateDetail);
		Detail = FString::Printf(TEXT("removedSerial=%d part=%s yield=%d alloy=%d->%d otherOk=%d | %s"),
			Removed.Serial, *Removed.PartId.ToString(), Yield, AlloyBeforeScrap, Inventory->GetAlloy(),
			bOtherChangesOk ? 1 : 0, *StateDetail);
		bServerReady = bStateOk && bOtherChangesOk && Yield > 0;
		break;
	}
	default:
		bServerReady = true;
		break;
	}

	if (!bServerReady || AckSeq < CommandSeq)
	{
		if (StageTime > 35.0f)
		{
			Check(false, Step, FString::Printf(TEXT("timeout: serverReady=%d ack seq %d (command seq %d) %s"),
				bServerReady ? 1 : 0, AckSeq, CommandSeq, *Detail));
			bAllCasesDone = true;
			ForceNetUpdate();
			Finish();
		}
		return;
	}

	if (bHasServerCheck)
	{
		Check(true, Step, Detail);
	}

	if (ActiveCase >= SRNetBenchTest::NumCases)
	{
		bAllCasesDone = true;
		ForceNetUpdate();
		bWaitingDone = true;
		DoneTime = 0.0f;
		UE_LOG(LogAetherwakeEmpires, Warning,
			TEXT("[BenchNetHost] all %d cases done at %.2f s, final sig=%s"),
			SRNetBenchTest::NumCases, TotalTime, *SRNetBenchTest::StateSignature(ClientMarine));
		return;
	}

	StartCase(ActiveCase + 1);
}

void ASRNetBenchTest::Finish()
{
	if (bFinished)
	{
		return;
	}
	bFinished = true;
	const FString Summary = FString::Printf(TEXT("RESULT: %s (%d checks, %d failed)"),
		Failures == 0 ? TEXT("PASS") : TEXT("FAIL"), Checks, Failures);
	Results.Add(Summary);
	UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[BenchNetHost] %s"), *Summary);

	TArray<FString> Lines;
	Lines.Add(SRBuildMarker());
	Lines.Append(Results);
	const FString Path = FPaths::ProjectSavedDir() / TEXT("NetBenchHostReport.txt");
	FFileHelper::SaveStringToFile(FString::Join(Lines, TEXT("\n")) + TEXT("\n"), *Path);
	UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[BenchNetHost] report written to %s"), *Path);

	if (APlayerController* PC = FindLocalController())
	{
		UKismetSystemLibrary::QuitGame(this, PC, EQuitPreference::Quit, false);
	}
	else
	{
		FPlatformMisc::RequestExit(false);
	}
}
