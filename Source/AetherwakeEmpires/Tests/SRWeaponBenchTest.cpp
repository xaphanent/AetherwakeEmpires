#include "Tests/SRWeaponBenchTest.h"

#include "Tests/SRTestInput.h"

#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerController.h"
#include "HAL/PlatformMisc.h"
#include "InputCoreTypes.h"
#include "Kismet/GameplayStatics.h"
#include "Kismet/KismetSystemLibrary.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Player/SRMarineCharacter.h"
#include "Station/SRLootCrate.h"
#include "Station/SRStationGenerator.h"
#include "Station/SRWeaponBench.h"
#include "UnrealClient.h"
#include "Weapons/SRWeaponAudioComponent.h"
#include "Weapons/SRWeaponBase.h"
#include "Weapons/SRWeaponCatalog.h"
#include "Weapons/SRWeaponInventoryComponent.h"
#include "AetherwakeEmpires.h"

ASRWeaponBenchTest::ASRWeaponBenchTest()
{
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.TickInterval = 0.0f;
}

APlayerController* ASRWeaponBenchTest::GetPC() const
{
	return UGameplayStatics::GetPlayerController(this, 0);
}

void ASRWeaponBenchTest::BeginPhase(EPhase NewPhase, float Duration)
{
	Phase = NewPhase;
	PhaseTime = 0.0f;
	PhaseDuration = Duration;
}

void ASRWeaponBenchTest::SetPhase(EPhase NewPhase, float Duration)
{
	BeginPhase(NewPhase, Duration);
}

void ASRWeaponBenchTest::TapKey(const FKey& Key)
{
	if (!PendingReleaseKey.IsValid())
	{
		ReleasePendingKey();
	}
	APlayerController* PC = GetPC();
	if (!PC)
	{
		return;
	}
	SRTestInput::SendKey(PC, Key, true);
	PendingReleaseKey = Key;
	PendingReleaseTime = (GetWorld() ? GetWorld()->GetTimeSeconds() : 0.0f) + 0.08f;
}

void ASRWeaponBenchTest::ReleasePendingKey()
{
	if (PendingReleaseKey.IsValid())
	{
		if (APlayerController* PC = GetPC())
		{
			SRTestInput::SendKey(PC, PendingReleaseKey, false);
		}
		PendingReleaseKey = FKey();
	}
}

void ASRWeaponBenchTest::PlaceMarineNear(const AActor* Target, float DistanceCm)
{
	APlayerController* PC = GetPC();
	if (!Target || !Marine.IsValid())
	{
		return;
	}
	const FVector TargetLoc = Target->GetActorLocation();
	FVector Desired = TargetLoc + FVector(0.0f, DistanceCm, 100.0f);
	Desired.Z = 100.0f;
	const float Yaw = (TargetLoc - Desired).Rotation().Yaw;
	if (UCharacterMovementComponent* Move = Marine->GetCharacterMovement())
	{
		Move->StopMovementImmediately();
	}
	Marine->SetActorLocation(Desired, false, nullptr, ETeleportType::TeleportPhysics);
	Marine->SetActorRotation(FRotator(0.0f, Yaw, 0.0f));
	if (PC)
	{
		PC->SetControlRotation(FRotator(-12.0f, Yaw, 0.0f));
	}
	Marine->RefreshStationInteraction();
}

FString ASRWeaponBenchTest::ShotPath(const FString& FileName) const
{
	return FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / FileName);
}

void ASRWeaponBenchTest::RequestShot(const FString& FileName)
{
	bShotRequested = true;
	bShotDone = false;
	ShotFile = FileName;
	if (!GEngine || !GEngine->GameViewport)
	{
		bShotDone = true;
		return;
	}
	FScreenshotRequest::RequestScreenshot(ShotPath(FileName), false, false);
	UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[WeaponBenchTest] frame requested to %s"), *ShotPath(FileName));
}

bool ASRWeaponBenchTest::ShotFinished() const
{
	return bShotRequested && (bShotDone || !FScreenshotRequest::IsScreenshotRequested());
}

int32 ASRWeaponBenchTest::CountLooseForSlot(int32 SlotIndex) const
{
	int32 Count = 0;
	if (Marine.IsValid() && Marine->GetWeaponInventory())
	{
		for (const FSRPartInstance& Part : Marine->GetWeaponInventory()->GetParts())
		{
			if (const FSRPartDefinition* Def = SRWeaponCatalog::FindPart(Part.PartId))
			{
				if (SRWeaponCatalog::SlotIndex(Def->Slot) == SlotIndex)
				{
					++Count;
				}
			}
		}
	}
	return Count;
}

void ASRWeaponBenchTest::Check(bool bCondition, const FString& Step, const FString& Detail)
{
	++Checks;
	if (!bCondition)
	{
		++Failures;
	}
	Results.Add(FString::Printf(TEXT("%s  %s  |  %s"), bCondition ? TEXT("PASS") : TEXT("FAIL"), *Step, *Detail));
	UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[WeaponBenchTest] %s  %s  |  %s"),
		bCondition ? TEXT("PASS") : TEXT("FAIL"), *Step, *Detail);
}

void ASRWeaponBenchTest::Finish()
{
	if (bFinished)
	{
		return;
	}
	bFinished = true;
	ReleasePendingKey();
	const FString Summary = FString::Printf(TEXT("WEAPON BENCH CHECK: %s (%d checks, %d failed)"),
		Failures == 0 ? TEXT("PASS") : TEXT("FAIL"), Checks, Failures);
	Results.Add(Summary);
	UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[WeaponBenchTest] %s"), *Summary);
	const FString Path = FPaths::ProjectSavedDir() / TEXT("WeaponBenchReport.txt");
	FFileHelper::SaveStringToFile(FString::Join(Results, TEXT("\n")) + TEXT("\n"), *Path);
	if (APlayerController* PC = GetPC())
	{
		UKismetSystemLibrary::QuitGame(this, PC, EQuitPreference::Quit, false);
	}
}

void ASRWeaponBenchTest::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	if (bFinished)
	{
		return;
	}
	TotalTime += DeltaSeconds;
	PhaseTime += DeltaSeconds;

	if (PendingReleaseKey.IsValid() && GetWorld() && GetWorld()->GetTimeSeconds() >= PendingReleaseTime)
	{
		ReleasePendingKey();
	}

	if (TotalTime > 45.0f)
	{
		Check(false, TEXT("bench test timeout"), TEXT("the check sequence did not finish in 45 s"));
		Finish();
		return;
	}

	if (!Marine.IsValid())
	{
		Marine = Cast<ASRMarineCharacter>(UGameplayStatics::GetPlayerCharacter(this, 0));
	}
	if (!Marine.IsValid() || !Marine->GetEquippedWeapon() || !Marine->GetWeaponInventory())
	{
		if (PhaseTime > 12.0f)
		{
			Check(false, TEXT("Marine pawn ready"), TEXT("no Marine with weapon and inventory"));
			Finish();
		}
		return;
	}

	if (!Generator.IsValid())
	{
		for (TActorIterator<ASRStationGenerator> It(GetWorld()); It; ++It)
		{
			Generator = *It;
			break;
		}
	}
	if (!Bench.IsValid())
	{
		for (TActorIterator<ASRWeaponBench> It(GetWorld()); It; ++It)
		{
			Bench = *It;
			break;
		}
	}
	if (!Crate.IsValid())
	{
		for (TActorIterator<ASRLootCrate> It(GetWorld()); It; ++It)
		{
			Crate = *It;
			break;
		}
	}

	USRWeaponInventoryComponent* Inventory = Marine->GetWeaponInventory();
	ASRWeaponBase* Weapon = Marine->GetEquippedWeapon();
	APlayerController* PC = GetPC();

	switch (Phase)
	{
	case EPhase::WaitForWorld:
	{
		if (!Generator.IsValid() || Generator->GetBuiltParts().Num() == 0 || !Bench.IsValid() || !Crate.IsValid() || !PC)
		{
			if (PhaseTime > 15.0f)
			{
				Check(false, TEXT("station fixtures exist"), TEXT("station generator, weapon bench or loot crate missing"));
				Finish();
			}
			break;
		}
		if (!bWorldChecked)
		{
			bWorldChecked = true;
			InitialParts = Inventory->GetPartCount();
			InitialAlloy = Inventory->GetAlloy();
			int32 CratesWithLoot = 0;
			int32 CratesTotal = 0;
			for (TActorIterator<ASRLootCrate> It(GetWorld()); It; ++It)
			{
				++CratesTotal;
				const FSRWeaponDefinition* WeaponDef = SRWeaponCatalog::FindWeapon(It->GetContainedWeaponId());
				bool bPartsOk = It->GetContainedPartIds().Num() == 2;
				for (const FName& PartId : It->GetContainedPartIds())
				{
					bPartsOk &= SRWeaponCatalog::FindPart(PartId) != nullptr;
				}
				if (WeaponDef && bPartsOk && !It->IsOpened())
				{
					++CratesWithLoot;
				}
			}
			Check(Generator->GetWeaponBenchCount() == 1, TEXT("station has one weapon bench"),
				FString::Printf(TEXT("seed %d, %d benches, %d rooms"), Generator->GetBuiltSeed(),
					Generator->GetWeaponBenchCount(), Generator->GetRoomCount()));
			Check(CratesTotal >= Generator->GetRoomCount() && CratesWithLoot == CratesTotal,
				TEXT("station has searchable loot crates with parts and a weapon"),
				FString::Printf(TEXT("%d crates with loot across %d rooms"), CratesWithLoot, Generator->GetRoomCount()));
			Check(InitialParts >= 6 && InitialAlloy >= 30, TEXT("starter kit before searching"),
				FString::Printf(TEXT("%d loose parts, %d alloy, %d owned weapons"), InitialParts, InitialAlloy,
					Inventory->GetOwnedWeaponIds().Num()));
		}
		if (PhaseTime >= 0.4f)
		{
			PlaceMarineNear(Crate.Get(), 170.0f);
			BeginPhase(EPhase::PlaceAtCrate, 0.55f);
		}
		break;
	}
	case EPhase::PlaceAtCrate:
	{
		if (PhaseTime < PhaseDuration)
		{
			break;
		}
		Marine->RefreshStationInteraction();
		Check(Marine->GetNearbyLootCrate() == Crate.Get(), TEXT("crate is in search range"),
			FString::Printf(TEXT("crate '%s' at %s"), *Crate->GetCrateLabel(), *Crate->GetActorLocation().ToCompactString()));
		RequestShot(TEXT("WeaponBench_CratePrompt.png"));
		BeginPhase(EPhase::ShotCratePrompt, 0.25f);
		break;
	}
	case EPhase::ShotCratePrompt:
	{
		if (!ShotFinished() || PhaseTime < 0.2f)
		{
			break;
		}
		TapKey(EKeys::E);
		BeginPhase(EPhase::SearchCrate, 0.3f);
		break;
	}
	case EPhase::SearchCrate:
	{
		if (PhaseTime < PhaseDuration)
		{
			break;
		}
		const FSRWeaponDefinition* WeaponDef = SRWeaponCatalog::FindWeapon(Crate->GetContainedWeaponId());
		const int32 AddedParts = Inventory->GetPartCount() - InitialParts;
		const int32 AddedAlloy = Inventory->GetAlloy() - InitialAlloy;
		Check(Crate->IsOpened(), TEXT("E searches the nearby crate"),
			FString::Printf(TEXT("opened=%d, notice='%s'"), Crate->IsOpened() ? 1 : 0, *Marine->GetStationNotice()));
		Check(AddedParts == Crate->GetContainedPartIds().Num(), TEXT("crate grants its contained parts"),
			FString::Printf(TEXT("%d parts added, %d contained"), AddedParts, Crate->GetContainedPartIds().Num()));
		const FString FoundWeaponName = WeaponDef ? WeaponDef->DisplayName : FString();
		Check(WeaponDef != nullptr && AddedAlloy == 15 && Marine->GetStationNotice().Contains(TEXT("FOUND WEAPON")),
			TEXT("crate grants a weapon (duplicate converts to +15 alloy)"),
			FString::Printf(TEXT("weapon %s, alloy +%d, notice='%s'"),
				WeaponDef ? *WeaponDef->DisplayName : TEXT("none"), AddedAlloy, *Marine->GetStationNotice()));
		Check(!FoundWeaponName.IsEmpty() && Marine->GetStationNotice().Contains(FoundWeaponName)
			&& Marine->GetStationNotice().Contains(TEXT("PARTS:")),
			TEXT("crate notice names the found weapon and parts"), Marine->GetStationNotice());

		const FSRPartDefinition* FirstPart = SRWeaponCatalog::FindPart(Crate->GetContainedPartIds()[0]);
		SwapSlotIndex = FirstPart ? SRWeaponCatalog::SlotIndex(FirstPart->Slot) : 0;

		RequestShot(TEXT("WeaponBench_CrateSearched.png"));
		BeginPhase(EPhase::ShotCrateSearched, 0.25f);
		break;
	}
	case EPhase::ShotCrateSearched:
	{
		if (!ShotFinished() || PhaseTime < 0.2f)
		{
			break;
		}
		PlaceMarineNear(Bench.Get(), 190.0f);
		BeginPhase(EPhase::PlaceAtBench, 0.55f);
		break;
	}
	case EPhase::PlaceAtBench:
	{
		if (PhaseTime < PhaseDuration)
		{
			break;
		}
		Marine->RefreshStationInteraction();
		Check(Marine->GetNearbyWeaponBench() == Bench.Get(), TEXT("weapon bench is in interact range"),
			FString::Printf(TEXT("bench at %s"), *Bench->GetActorLocation().ToCompactString()));
		TapKey(EKeys::B);
		BeginPhase(EPhase::OpenBench, 0.3f);
		break;
	}
	case EPhase::OpenBench:
	{
		if (PhaseTime < PhaseDuration)
		{
			break;
		}
		Check(Marine->IsWeaponBenchOpen(), TEXT("B opens the weapon bench panel"),
			FString::Printf(TEXT("open=%d, selected slot %d, notice='%s'"), Marine->IsWeaponBenchOpen() ? 1 : 0,
				Marine->GetBenchSelectedSlot(), *Marine->GetStationNotice()));
		Check(Weapon->IsCatalogWeapon() && Weapon->GetCatalogWeaponId() == FName(TEXT("standard_assault_rifle")),
			TEXT("bench opens on the owned catalog rifle with a saved six-slot build"),
			FString::Printf(TEXT("weapon=%s catalogId=%s"), *Weapon->GetName(), *Weapon->GetCatalogWeaponId().ToString()));
		RequestShot(TEXT("WeaponBench_Panel.png"));
		BeginPhase(EPhase::ShotBenchPanel, 0.25f);
		break;
	}
	case EPhase::ShotBenchPanel:
	{
		if (!ShotFinished() || PhaseTime < 0.2f)
		{
			break;
		}
		static const FKey SlotKeys[] = { EKeys::One, EKeys::Two, EKeys::Three, EKeys::Four, EKeys::Five, EKeys::Six };
		TapKey(SlotKeys[FMath::Clamp(SwapSlotIndex, 0, 5)]);
		BeginPhase(EPhase::SelectSlot, 0.25f);
		break;
	}
	case EPhase::SelectSlot:
	{
		if (PhaseTime < PhaseDuration)
		{
			break;
		}
		Check(Marine->GetBenchSelectedSlot() == SwapSlotIndex, TEXT("1-6 selects a bench weapon slot"),
			FString::Printf(TEXT("key %d selected slot %d (%s), %d loose parts match"), SwapSlotIndex + 1,
				Marine->GetBenchSelectedSlot(),
				*SRWeaponCatalog::GetSlotName(SRWeaponCatalog::SlotFromIndex(SwapSlotIndex)),
				CountLooseForSlot(SwapSlotIndex)));
		const ESRWeaponModSlot Slot = SRWeaponCatalog::SlotFromIndex(SwapSlotIndex);
		LooseBeforeSwap = Inventory->GetPartCount();
		bHadFittedBeforeSwap = Weapon->GetEquippedPart(Slot) != nullptr;
		TapKey(EKeys::E);
		BeginPhase(EPhase::SwapEquip, 0.25f);
		break;
	}
	case EPhase::SwapEquip:
	{
		if (PhaseTime < PhaseDuration)
		{
			break;
		}
		const ESRWeaponModSlot Slot = SRWeaponCatalog::SlotFromIndex(SwapSlotIndex);
		const FSRPartInstance* Fitted = Weapon->GetEquippedPart(Slot);
		LooseAfterFirst = Inventory->GetPartCount();
		SerialAfterFirst = Fitted ? Fitted->Serial : 0;
		Check(Fitted != nullptr && LooseAfterFirst == LooseBeforeSwap - (bHadFittedBeforeSwap ? 0 : 1),
			TEXT("E swaps a loose part into the selected slot"),
			FString::Printf(TEXT("fitted serial %d (%s LV%d), loose %d -> %d, notice='%s'"), SerialAfterFirst,
				Fitted && SRWeaponCatalog::FindPart(Fitted->PartId)
					? *SRWeaponCatalog::FindPart(Fitted->PartId)->DisplayName : TEXT("none"),
				Fitted ? Fitted->UpgradeLevel : -1, LooseBeforeSwap, LooseAfterFirst, *Marine->GetStationNotice()));
		Check(CountLooseForSlot(SwapSlotIndex) >= 1, TEXT("a second loose part is ready for the next swap"),
			FString::Printf(TEXT("%d loose parts for slot %d"), CountLooseForSlot(SwapSlotIndex), SwapSlotIndex + 1));
		TapKey(EKeys::E);
		BeginPhase(EPhase::SwapNext, 0.25f);
		break;
	}
	case EPhase::SwapNext:
	{
		if (PhaseTime < PhaseDuration)
		{
			break;
		}
		const ESRWeaponModSlot Slot = SRWeaponCatalog::SlotFromIndex(SwapSlotIndex);
		const FSRPartInstance* Fitted = Weapon->GetEquippedPart(Slot);
		SerialAfterSecond = Fitted ? Fitted->Serial : 0;
		Check(Fitted != nullptr && SerialAfterSecond != SerialAfterFirst && SerialAfterFirst != 0
			&& Inventory->GetPartCount() == LooseAfterFirst,
			TEXT("E again swaps the fitted part for the next loose part"),
			FString::Printf(TEXT("fitted serial %d -> %d, loose %d, notice='%s'"), SerialAfterFirst,
				SerialAfterSecond, Inventory->GetPartCount(), *Marine->GetStationNotice()));
		TapKey(EKeys::Z);
		BeginPhase(EPhase::SwapPrev, 0.25f);
		break;
	}
	case EPhase::SwapPrev:
	{
		if (PhaseTime < PhaseDuration)
		{
			break;
		}
		const ESRWeaponModSlot Slot = SRWeaponCatalog::SlotFromIndex(SwapSlotIndex);
		const FSRPartInstance* Fitted = Weapon->GetEquippedPart(Slot);
		FittedSerialBeforeUpgrade = Fitted ? Fitted->Serial : 0;
		FittedLevelBeforeUpgrade = Fitted ? Fitted->UpgradeLevel : -1;
		Check(Fitted != nullptr && FittedSerialBeforeUpgrade != 0 && FittedSerialBeforeUpgrade != SerialAfterSecond
			&& Inventory->GetPartCount() == LooseAfterFirst,
			TEXT("Z swaps back to the previous loose part"),
			FString::Printf(TEXT("fitted serial %d -> %d, loose %d, notice='%s'"), SerialAfterSecond,
				FittedSerialBeforeUpgrade, Inventory->GetPartCount(), *Marine->GetStationNotice()));
		AlloyBeforeFittedUpgrade = Inventory->GetAlloy();
		FittedUpgradeCost = SRWeaponCatalog::GetUpgradeCost(FMath::Clamp(FittedLevelBeforeUpgrade, 0, 4) + 1);
		TapKey(EKeys::V);
		BeginPhase(EPhase::UpgradeFitted, 0.25f);
		break;
	}
	case EPhase::UpgradeFitted:
	{
		if (PhaseTime < PhaseDuration)
		{
			break;
		}
		const ESRWeaponModSlot Slot = SRWeaponCatalog::SlotFromIndex(SwapSlotIndex);
		const FSRPartInstance* Fitted = Weapon->GetEquippedPart(Slot);
		Check(Fitted != nullptr && Fitted->Serial == FittedSerialBeforeUpgrade
			&& Fitted->UpgradeLevel == FittedLevelBeforeUpgrade + 1
			&& Inventory->GetAlloy() == AlloyBeforeFittedUpgrade - FittedUpgradeCost
			&& Marine->GetStationNotice().Contains(TEXT("UPGRADED")),
			TEXT("V upgrades the fitted part and spends alloy"),
			FString::Printf(TEXT("level %d -> %d, alloy %d -> %d (cost %d), notice='%s'"),
				FittedLevelBeforeUpgrade, Fitted ? Fitted->UpgradeLevel : -1,
				AlloyBeforeFittedUpgrade, Inventory->GetAlloy(), FittedUpgradeCost, *Marine->GetStationNotice()));
		TapKey(EKeys::F);
		BeginPhase(EPhase::SelectLoose, 0.25f);
		break;
	}
	case EPhase::SelectLoose:
	{
		if (PhaseTime < PhaseDuration)
		{
			break;
		}
		const FSRPartInstance* Loose = Inventory->FindPart(Marine->GetBenchSelectedLooseSerial());
		LooseSerialToUpgrade = Loose ? Loose->Serial : 0;
		LooseLevelBeforeUpgrade = Loose ? Loose->UpgradeLevel : -1;
		AlloyBeforeLooseUpgrade = Inventory->GetAlloy();
		LooseUpgradeCost = Loose ? SRWeaponCatalog::GetUpgradeCost(FMath::Clamp(Loose->UpgradeLevel, 0, 4) + 1) : 0;
		Check(Loose != nullptr && Inventory->GetAlloy() >= LooseUpgradeCost,
			TEXT("F selects a loose part for bench actions"),
			FString::Printf(TEXT("selected serial %d, level %d, alloy %d, next cost %d"),
				LooseSerialToUpgrade, LooseLevelBeforeUpgrade, AlloyBeforeLooseUpgrade, LooseUpgradeCost));
		TapKey(EKeys::U);
		BeginPhase(EPhase::UpgradeLoose, 0.25f);
		break;
	}
	case EPhase::UpgradeLoose:
	{
		if (PhaseTime < PhaseDuration)
		{
			break;
		}
		const FSRPartInstance* Loose = Inventory->FindPart(LooseSerialToUpgrade);
		Check(Loose != nullptr && Loose->UpgradeLevel == LooseLevelBeforeUpgrade + 1
			&& Inventory->GetAlloy() == AlloyBeforeLooseUpgrade - LooseUpgradeCost
			&& Marine->GetStationNotice().Contains(TEXT("UPGRADED LOOSE")),
			TEXT("U upgrades the selected loose part and spends alloy"),
			FString::Printf(TEXT("serial %d level %d -> %d, alloy %d -> %d (cost %d), notice='%s'"),
				LooseSerialToUpgrade, LooseLevelBeforeUpgrade, Loose ? Loose->UpgradeLevel : -1,
				AlloyBeforeLooseUpgrade, Inventory->GetAlloy(), LooseUpgradeCost, *Marine->GetStationNotice()));
		TapKey(EKeys::F);
		BeginPhase(EPhase::SelectLooseForScrap, 0.25f);
		break;
	}
	case EPhase::SelectLooseForScrap:
	{
		if (PhaseTime < PhaseDuration)
		{
			break;
		}
		const FSRPartInstance* Loose = Inventory->FindPart(Marine->GetBenchSelectedLooseSerial());
		LooseSerialToScrap = Loose ? Loose->Serial : 0;
		const FSRPartDefinition* Def = Loose ? SRWeaponCatalog::FindPart(Loose->PartId) : nullptr;
		LooseScrapYield = Def ? SRWeaponCatalog::GetScrapYield(Def->Rarity) : 0;
		AlloyBeforeScrap = Inventory->GetAlloy();
		LooseCountBeforeScrap = Inventory->GetPartCount();
		ScrapAudioBefore = Weapon->GetWeaponAudio() ? Weapon->GetWeaponAudio()->GetPartScrapCount() : 0;
		Check(Loose != nullptr && LooseSerialToScrap != LooseSerialToUpgrade,
			TEXT("F advances to another loose part for scrapping"),
			FString::Printf(TEXT("scrap serial %d (%s, yield %d), alloy %d, loose %d"),
				LooseSerialToScrap, Def ? *Def->DisplayName : TEXT("none"), LooseScrapYield,
				AlloyBeforeScrap, LooseCountBeforeScrap));
		TapKey(EKeys::G);
		BeginPhase(EPhase::ScrapLoose, 0.25f);
		break;
	}
	case EPhase::ScrapLoose:
	{
		if (PhaseTime < PhaseDuration)
		{
			break;
		}
		const int32 ScrapAudioAfter = Weapon->GetWeaponAudio() ? Weapon->GetWeaponAudio()->GetPartScrapCount() : 0;
		Check(!Inventory->FindPart(LooseSerialToScrap) && Inventory->GetPartCount() == LooseCountBeforeScrap - 1
			&& Inventory->GetAlloy() == AlloyBeforeScrap + LooseScrapYield
			&& Marine->GetStationNotice().Contains(TEXT("SCRAPPED"))
			&& ScrapAudioAfter == ScrapAudioBefore + 1,
			TEXT("G scraps the selected loose part for alloy and plays the scrap event"),
			FString::Printf(TEXT("serial %d removed, alloy %d -> %d (+%d), loose %d -> %d, audio %d -> %d, notice='%s'"),
				LooseSerialToScrap, AlloyBeforeScrap, Inventory->GetAlloy(), LooseScrapYield,
				LooseCountBeforeScrap, Inventory->GetPartCount(), ScrapAudioBefore, ScrapAudioAfter,
				*Marine->GetStationNotice()));
		RequestShot(TEXT("WeaponBench_Result.png"));
		BeginPhase(EPhase::ShotBenchResult, 0.25f);
		break;
	}
	case EPhase::ShotBenchResult:
	{
		if (!ShotFinished() || PhaseTime < 0.2f)
		{
			break;
		}
		TapKey(EKeys::B);
		BeginPhase(EPhase::CloseBench, 0.25f);
		break;
	}
	case EPhase::CloseBench:
	{
		if (PhaseTime < PhaseDuration)
		{
			break;
		}
		Check(!Marine->IsWeaponBenchOpen(), TEXT("B closes the weapon bench panel"),
			FString::Printf(TEXT("open=%d, notice='%s'"), Marine->IsWeaponBenchOpen() ? 1 : 0, *Marine->GetStationNotice()));
		Finish();
		break;
	}
	default:
		break;
	}
}
