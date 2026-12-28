#pragma once

#include "CoreMinimal.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Player/SRMarineCharacter.h"
#include "Station/SRLootCrate.h"
#include "Station/SRWeaponBench.h"
#include "Weapons/SRWeaponBase.h"
#include "Weapons/SRWeaponCatalog.h"
#include "Weapons/SRWeaponInventoryComponent.h"

/**
 * Shared expectations and state verifiers for the two-player weapon bench and loot crate
 * network test. The host checks its server copy of the client Marine; the client checks
 * its local copy. Both compare the same notices, loose parts, fitted parts, alloy and
 * opened crate state.
 */
namespace SRNetBenchTest
{
	inline constexpr int32 NumCases = 14;
	inline constexpr int32 StarterOwnedWeapons = 5;
	inline constexpr int32 OwnedAfterCrates = 6;
	inline constexpr int32 ExpectedHostChecks = 10;
	inline constexpr int32 ExpectedClientChecks = 14;
	inline constexpr int32 StarterParts = 6;
	inline constexpr int32 StarterAlloy = 30;
	inline constexpr int32 CratePartCount = 2;
	inline constexpr int32 Crate1AlloyGain = 15;
	inline constexpr int32 AlloyAfterCrates = StarterAlloy + Crate1AlloyGain;

	enum ECase : int32
	{
		InitialState = 1,
		SearchCrate1 = 2,
		SearchCrate2 = 3,
		OpenBench = 4,
		SelectSlot = 5,
		SwapIn = 6,
		SwapNext = 7,
		SwapPrev = 8,
		UpgradeFitted = 9,
		SelectLoose = 10,
		UpgradeLoose = 11,
		SelectScrap = 12,
		ScrapLoose = 13,
		CloseBench = 14
	};

	inline bool IsServerCheckedCase(int32 Case)
	{
		switch (Case)
		{
		case InitialState:
		case SearchCrate1:
		case SearchCrate2:
		case OpenBench:
		case SwapIn:
		case SwapNext:
		case SwapPrev:
		case UpgradeFitted:
		case UpgradeLoose:
		case ScrapLoose:
			return true;
		default:
			return false;
		}
	}

	inline FString GetCaseTitle(int32 Case)
	{
		switch (Case)
		{
		case InitialState: return TEXT("starter kit, crates and bench replicate to both copies");
		case SearchCrate1: return TEXT("E searches crate 1 and grants parts, alloy and notice");
		case SearchCrate2: return TEXT("E searches crate 2, unlocks a weapon and grants parts and notice");
		case OpenBench: return TEXT("B opens the bench panel on the standard rifle");
		case SelectSlot: return TEXT("1-6 selects a bench weapon slot");
		case SwapIn: return TEXT("E swaps a loose part into the selected bench slot");
		case SwapNext: return TEXT("E again swaps to the next loose part");
		case SwapPrev: return TEXT("Z swaps back to the previous loose part");
		case UpgradeFitted: return TEXT("V upgrades the fitted part and spends alloy");
		case SelectLoose: return TEXT("F selects a loose part for bench actions");
		case UpgradeLoose: return TEXT("U upgrades the selected loose part and spends alloy");
		case SelectScrap: return TEXT("F advances to another loose part for scrapping");
		case ScrapLoose: return TEXT("G scraps the selected loose part for alloy");
		case CloseBench: return TEXT("B closes the bench panel");
		default: return TEXT("unknown bench case");
		}
	}

	inline FString OpenBenchNotice()
	{
		return TEXT("WEAPON BENCH OPEN  |  1-6 SLOT  E/Z SWAP  V UPGRADE FITTED  F LOOSE  U UPGRADE LOOSE  G SCRAP");
	}

	inline FString ClosedBenchNotice()
	{
		return TEXT("WEAPON BENCH CLOSED");
	}

	inline FString SlotNotice(int32 SlotIndex)
	{
		const ESRWeaponModSlot Slot = SRWeaponCatalog::SlotFromIndex(FMath::Clamp(SlotIndex, 0, SRWeaponCatalog::NumModSlots - 1));
		return FString::Printf(TEXT("BENCH SLOT %d: %s"), SlotIndex + 1, *SRWeaponCatalog::GetSlotName(Slot));
	}

	inline FString PartDisplayName(const FName PartId)
	{
		const FSRPartDefinition* Def = SRWeaponCatalog::FindPart(PartId);
		return Def ? Def->DisplayName : PartId.ToString();
	}

	inline FString LoosePartNotice(const FSRPartInstance& Part)
	{
		return FString::Printf(TEXT("LOOSE PART: %s LV%d"), *PartDisplayName(Part.PartId), Part.UpgradeLevel);
	}

	inline FString ExpectedCrateNotice(const ASRLootCrate* Crate, bool bNewWeapon)
	{
		const FSRWeaponDefinition* WeaponDef = Crate ? SRWeaponCatalog::FindWeapon(Crate->GetContainedWeaponId()) : nullptr;
		TArray<FString> PartNames;
		if (Crate)
		{
			for (const FName& PartId : Crate->GetContainedPartIds())
			{
				if (const FSRPartDefinition* Def = SRWeaponCatalog::FindPart(PartId))
				{
					PartNames.Add(Def->DisplayName);
				}
			}
		}
		const FString PartsText = FString::Join(PartNames, TEXT(", "));
		if (bNewWeapon)
		{
			return FString::Printf(TEXT("FOUND WEAPON: %s  |  PARTS: %s"),
				WeaponDef ? *WeaponDef->DisplayName : TEXT("none"), *PartsText);
		}
		return FString::Printf(TEXT("FOUND WEAPON: %s (OWNED, +%d ALLOY)  |  PARTS: %s"),
			WeaponDef ? *WeaponDef->DisplayName : TEXT("none"), Crate1AlloyGain, *PartsText);
	}

	inline FString SwapNotice(const FSRPartInstance* Fitted, int32 SlotIndex)
	{
		const ESRWeaponModSlot Slot = SRWeaponCatalog::SlotFromIndex(FMath::Clamp(SlotIndex, 0, SRWeaponCatalog::NumModSlots - 1));
		return FString::Printf(TEXT("SWAPPED %s: %s LV%d"),
			*SRWeaponCatalog::GetSlotName(Slot),
			Fitted ? *PartDisplayName(Fitted->PartId) : TEXT("none"),
			Fitted ? Fitted->UpgradeLevel : 0);
	}

	inline FString UpgradeFittedNotice(const FSRPartInstance* Fitted, int32 Cost)
	{
		return FString::Printf(TEXT("UPGRADED %s TO LV%d (-%d ALLOY)"),
			Fitted ? *PartDisplayName(Fitted->PartId) : TEXT("none"),
			Fitted ? Fitted->UpgradeLevel : 0, Cost);
	}

	inline FString UpgradeLooseNotice(const FSRPartInstance* Part, int32 Cost)
	{
		return FString::Printf(TEXT("UPGRADED LOOSE %s TO LV%d (-%d ALLOY)"),
			Part ? *PartDisplayName(Part->PartId) : TEXT("none"),
			Part ? Part->UpgradeLevel : 0, Cost);
	}

	inline FString ScrapNotice(const FSRPartInstance& Part, int32 Yield)
	{
		const FSRPartDefinition* Def = SRWeaponCatalog::FindPart(Part.PartId);
		const FString Rarity = Def ? SRWeaponCatalog::GetRarityName(Def->Rarity) : FString();
		return FString::Printf(TEXT("SCRAPPED %s %s (+%d ALLOY)"), *Rarity, *PartDisplayName(Part.PartId), Yield);
	}

	inline FString PartsSignature(const TArray<FSRPartInstance>& Parts)
	{
		TArray<FSRPartInstance> Sorted = Parts;
		Sorted.Sort([](const FSRPartInstance& A, const FSRPartInstance& B)
		{
			if (A.PartId != B.PartId)
			{
				return A.PartId.LexicalLess(B.PartId);
			}
			return A.Serial < B.Serial;
		});
		TArray<FString> Entries;
		for (const FSRPartInstance& Part : Sorted)
		{
			Entries.Add(FString::Printf(TEXT("%s#%d@L%d"), *Part.PartId.ToString(), Part.Serial, Part.UpgradeLevel));
		}
		return FString::Join(Entries, TEXT(","));
	}

	inline FString FittedSignature(const ASRWeaponBase* Weapon)
	{
		if (!Weapon)
		{
			return TEXT("none");
		}
		if (!Weapon->IsCatalogWeapon())
		{
			return TEXT("noncatalog");
		}
		TArray<FString> Entries;
		for (int32 i = 0; i < SRWeaponCatalog::NumModSlots; ++i)
		{
			const FSRPartInstance* Part = Weapon->GetEquippedPart(SRWeaponCatalog::SlotFromIndex(i));
			Entries.Add(Part
				? FString::Printf(TEXT("%s#%d@L%d"), *Part->PartId.ToString(), Part->Serial, Part->UpgradeLevel)
				: FString(TEXT("-")));
		}
		return FString::Printf(TEXT("%s:[%s]"), *Weapon->GetCatalogWeaponId().ToString(), *FString::Join(Entries, TEXT(",")));
	}

	inline int32 CountOpenedCrates(UWorld* World)
	{
		int32 Count = 0;
		if (World)
		{
			for (TActorIterator<ASRLootCrate> It(World); It; ++It)
			{
				if (It->IsOpened())
				{
					++Count;
				}
			}
		}
		return Count;
	}

	inline ASRLootCrate* FindCrateByLabel(UWorld* World, const FString& Label)
	{
		if (World && !Label.IsEmpty())
		{
			for (TActorIterator<ASRLootCrate> It(World); It; ++It)
			{
				if (It->GetCrateLabel() == Label)
				{
					return *It;
				}
			}
		}
		return nullptr;
	}

	inline bool HasWeaponBench(UWorld* World)
	{
		if (World)
		{
			for (TActorIterator<ASRWeaponBench> It(World); It; ++It)
			{
				return true;
			}
		}
		return false;
	}

	inline int32 CountSearchableCrates(UWorld* World, int32* OutOpened = nullptr)
	{
		int32 Count = 0;
		int32 Opened = 0;
		if (World)
		{
			for (TActorIterator<ASRLootCrate> It(World); It; ++It)
			{
				if (It->IsOpened())
				{
					++Opened;
				}
				const FSRWeaponDefinition* WeaponDef = SRWeaponCatalog::FindWeapon(It->GetContainedWeaponId());
				bool bPartsOk = It->GetContainedPartIds().Num() == CratePartCount;
				for (const FName& PartId : It->GetContainedPartIds())
				{
					bPartsOk &= SRWeaponCatalog::FindPart(PartId) != nullptr;
				}
				if (WeaponDef && bPartsOk && !It->IsOpened())
				{
					++Count;
				}
			}
		}
		if (OutOpened)
		{
			*OutOpened = Opened;
		}
		return Count;
	}

	inline FString StateSignature(const ASRMarineCharacter* Marine)
	{
		const USRWeaponInventoryComponent* Inventory = Marine ? Marine->GetWeaponInventory() : nullptr;
		if (!Inventory)
		{
			return TEXT("none");
		}
		TArray<FString> OpenLabels;
		if (UWorld* World = Marine->GetWorld())
		{
			for (TActorIterator<ASRLootCrate> It(World); It; ++It)
			{
				if (It->IsOpened())
				{
					OpenLabels.Add(It->GetCrateLabel().Replace(TEXT(" "), TEXT("_")));
				}
			}
		}
		OpenLabels.Sort();
		return FString::Printf(TEXT("parts=[%s];alloy=%d;owned=%d;weapon=%s;opened=%d;[%s]"),
			*PartsSignature(Inventory->GetParts()), Inventory->GetAlloy(), Inventory->GetOwnedWeaponIds().Num(),
			*FittedSignature(Marine ? Marine->GetEquippedWeapon() : nullptr), OpenLabels.Num(),
			*FString::Join(OpenLabels, TEXT("|")));
	}

	inline bool VerifyStarterInventory(const ASRMarineCharacter* Marine, FString& OutDetail)
	{
		const USRWeaponInventoryComponent* Inventory = Marine ? Marine->GetWeaponInventory() : nullptr;
		const bool bOk = Inventory && Inventory->GetPartCount() == StarterParts && Inventory->GetAlloy() == StarterAlloy
			&& Inventory->GetOwnedWeaponIds().Num() == StarterOwnedWeapons;
		OutDetail = FString::Printf(TEXT("parts=%d alloy=%d owned=%d | starterOk=%d sig=%s"),
			Inventory ? Inventory->GetPartCount() : -1, Inventory ? Inventory->GetAlloy() : -1,
			Inventory ? Inventory->GetOwnedWeaponIds().Num() : -1, bOk ? 1 : 0, *StateSignature(Marine));
		return bOk;
	}

	inline bool VerifyNotice(const ASRMarineCharacter* Marine, const FString& ExpectedNotice, FString& OutDetail)
	{
		const bool bOk = Marine && Marine->GetStationNotice() == ExpectedNotice && Marine->GetStationNoticeRemaining() > 0.0f;
		OutDetail = FString::Printf(TEXT("notice='%s' expectedNotice='%s' noticeLeft=%.1f | noticeOk=%d"),
			Marine ? *Marine->GetStationNotice() : TEXT(""), *ExpectedNotice,
			Marine ? Marine->GetStationNoticeRemaining() : 0.0f, bOk ? 1 : 0);
		return bOk;
	}

	struct FCrateCheck
	{
		FString CrateLabel;
		int32 ExpectedParts = StarterParts;
		int32 ExpectedAlloy = StarterAlloy;
		int32 ExpectedOwnedWeapons = StarterOwnedWeapons;
		int32 ExpectedOpenedCrates = 0;
		FString ExpectedNotice;
	};

	inline bool VerifyCrateSearch(const ASRMarineCharacter* Marine, const FCrateCheck& Expected, FString& OutDetail)
	{
		UWorld* World = Marine ? Marine->GetWorld() : nullptr;
		const USRWeaponInventoryComponent* Inventory = Marine ? Marine->GetWeaponInventory() : nullptr;
		const ASRLootCrate* Crate = FindCrateByLabel(World, Expected.CrateLabel);
		const int32 OpenedCrates = CountOpenedCrates(World);
		const bool bCrateOk = Crate && Crate->IsOpened();
		const bool bPartsOk = Inventory && Inventory->GetPartCount() == Expected.ExpectedParts;
		const bool bAlloyOk = Inventory && Inventory->GetAlloy() == Expected.ExpectedAlloy;
		const bool bOwnedOk = Inventory && Inventory->GetOwnedWeaponIds().Num() == Expected.ExpectedOwnedWeapons;
		const bool bOpenedOk = OpenedCrates == Expected.ExpectedOpenedCrates;
		const bool bNoticeOk = Marine && Marine->GetStationNotice() == Expected.ExpectedNotice
			&& Marine->GetStationNoticeRemaining() > 0.0f;
		OutDetail = FString::Printf(
			TEXT("crate='%s' opened=%d openedCrates=%d parts=%d allLoose=%d alloy=%d owned=%d notice='%s' noticeLeft=%.1f | crateOk=%d partsOk=%d alloyOk=%d ownedOk=%d openedOk=%d noticeOk=%d sig=%s"),
			*Expected.CrateLabel, Crate && Crate->IsOpened() ? 1 : 0, OpenedCrates,
			Inventory ? Inventory->GetPartCount() : -1, Inventory ? Inventory->GetPartCount() : -1,
			Inventory ? Inventory->GetAlloy() : -1, Inventory ? Inventory->GetOwnedWeaponIds().Num() : -1,
			Marine ? *Marine->GetStationNotice() : TEXT(""), Marine ? Marine->GetStationNoticeRemaining() : 0.0f,
			bCrateOk ? 1 : 0, bPartsOk ? 1 : 0, bAlloyOk ? 1 : 0, bOwnedOk ? 1 : 0, bOpenedOk ? 1 : 0,
			bNoticeOk ? 1 : 0, *StateSignature(Marine));
		return bCrateOk && bPartsOk && bAlloyOk && bOwnedOk && bOpenedOk && bNoticeOk;
	}

	struct FBenchCheck
	{
		int32 ExpectedParts = -1;
		int32 ExpectedAlloy = -1;
		FString ExpectedWeaponId;
		int32 FittedSlot = 0;
		int32 ExpectedFittedSerial = -1;
		int32 ExpectedFittedLevel = -1;
		FString ExpectedNotice;
		bool bRequireNotice = true;
	};

	inline bool VerifyBenchState(const ASRMarineCharacter* Marine, const FBenchCheck& Expected, FString& OutDetail)
	{
		const USRWeaponInventoryComponent* Inventory = Marine ? Marine->GetWeaponInventory() : nullptr;
		const ASRWeaponBase* Weapon = Marine ? Marine->GetEquippedWeapon() : nullptr;
		const ESRWeaponModSlot Slot = SRWeaponCatalog::SlotFromIndex(FMath::Clamp(Expected.FittedSlot, 0, SRWeaponCatalog::NumModSlots - 1));
		const FSRPartInstance* Fitted = Weapon ? Weapon->GetEquippedPart(Slot) : nullptr;
		const FString WeaponId = Weapon && Weapon->IsCatalogWeapon() ? Weapon->GetCatalogWeaponId().ToString() : FString();
		const bool bPartsOk = Inventory && (Expected.ExpectedParts < 0 || Inventory->GetPartCount() == Expected.ExpectedParts);
		const bool bAlloyOk = Inventory && (Expected.ExpectedAlloy < 0 || Inventory->GetAlloy() == Expected.ExpectedAlloy);
		const bool bWeaponOk = Expected.ExpectedWeaponId.IsEmpty() || WeaponId == Expected.ExpectedWeaponId;
		bool bFittedOk = true;
		if (Expected.ExpectedFittedSerial == 0)
		{
			bFittedOk = Fitted == nullptr;
		}
		else if (Expected.ExpectedFittedSerial > 0)
		{
			bFittedOk = Fitted && Fitted->Serial == Expected.ExpectedFittedSerial;
		}
		if (bFittedOk && Expected.ExpectedFittedLevel >= 0)
		{
			bFittedOk = Fitted && Fitted->UpgradeLevel == Expected.ExpectedFittedLevel;
		}
		const bool bNoticeOk = !Expected.bRequireNotice
			|| (Marine && Marine->GetStationNotice() == Expected.ExpectedNotice && Marine->GetStationNoticeRemaining() > 0.0f);
		const FString FittedText = Fitted
			? FString::Printf(TEXT("%s#%d@L%d"), *Fitted->PartId.ToString(), Fitted->Serial, Fitted->UpgradeLevel)
			: FString(TEXT("-"));
		OutDetail = FString::Printf(
			TEXT("weapon=%s slot=%s fitted=%s loose=%d alloy=%d notice='%s' noticeLeft=%.1f | partsOk=%d alloyOk=%d weaponOk=%d fittedOk=%d noticeOk=%d sig=%s"),
			WeaponId.IsEmpty() ? TEXT("none") : *WeaponId, *SRWeaponCatalog::GetSlotName(Slot), *FittedText,
			Inventory ? Inventory->GetPartCount() : -1, Inventory ? Inventory->GetAlloy() : -1,
			Marine ? *Marine->GetStationNotice() : TEXT(""), Marine ? Marine->GetStationNoticeRemaining() : 0.0f,
			bPartsOk ? 1 : 0, bAlloyOk ? 1 : 0, bWeaponOk ? 1 : 0, bFittedOk ? 1 : 0, bNoticeOk ? 1 : 0,
			*StateSignature(Marine));
		return bPartsOk && bAlloyOk && bWeaponOk && bFittedOk && bNoticeOk;
	}

	inline TArray<int32> LooseSerials(const USRWeaponInventoryComponent* Inventory)
	{
		TArray<int32> Serials;
		if (Inventory)
		{
			for (const FSRPartInstance& Part : Inventory->GetParts())
			{
				Serials.Add(Part.Serial);
			}
		}
		return Serials;
	}

	inline int32 FindLooseCountForSlot(const USRWeaponInventoryComponent* Inventory, int32 SlotIndex)
	{
		int32 Count = 0;
		if (Inventory)
		{
			for (const FSRPartInstance& Part : Inventory->GetParts())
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

	inline int32 PickSwapSlot(const USRWeaponInventoryComponent* Inventory)
	{
		int32 BestSlot = 0;
		int32 BestCount = -1;
		for (int32 SlotIndex = 0; SlotIndex < SRWeaponCatalog::NumModSlots; ++SlotIndex)
		{
			const int32 Count = FindLooseCountForSlot(Inventory, SlotIndex);
			if (Count > BestCount)
			{
				BestCount = Count;
				BestSlot = SlotIndex;
			}
		}
		return BestSlot;
	}
}
