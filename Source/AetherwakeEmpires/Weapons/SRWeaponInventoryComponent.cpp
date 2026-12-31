#include "Weapons/SRWeaponInventoryComponent.h"

#include "Net/UnrealNetwork.h"
#include "Player/SRMarineProfile.h"
#include "Player/SRMetaProgression.h"
#include "Weapons/SRWeaponAudioComponent.h"
#include "Weapons/SRWeaponBase.h"
#include "Weapons/SRWeaponCatalog.h"

USRWeaponInventoryComponent::USRWeaponInventoryComponent()
{
	PrimaryComponentTick.bCanEverTick = false;
	SetIsReplicatedByDefault(true);
}

void USRWeaponInventoryComponent::BeginPlay()
{
	Super::BeginPlay();
	if (GetOwnerRole() == ROLE_Authority)
	{
		for (FSRPartInstance& Part : Parts)
		{
			if (Part.Serial >= NextSerial)
			{
				NextSerial = Part.Serial + 1;
			}
		}
		GrantStarterKit();
	}
}

void USRWeaponInventoryComponent::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);
	DOREPLIFETIME(USRWeaponInventoryComponent, Parts);
	DOREPLIFETIME(USRWeaponInventoryComponent, Alloy);
	DOREPLIFETIME(USRWeaponInventoryComponent, OwnedWeaponIds);
	DOREPLIFETIME(USRWeaponInventoryComponent, Builds);
}

void USRWeaponInventoryComponent::GrantStarterKit()
{
	if (bStarterGranted || GetOwnerRole() != ROLE_Authority)
	{
		return;
	}
	bStarterGranted = true;

	// The starter loadout owns one weapon per role (light/medium/heavy pistol, rifle, shotgun).
	// Station crates and the Quartermaster unlock the other catalog weapons. Saved Quartermaster
	// weapon unlocks are restored here so the pre-deploy screen can equip them.
	OwnedWeaponIds.Reset();
	for (const FName& WeaponId : SRMetaProgression::GetStarterWeaponIds())
	{
		if (SRWeaponCatalog::FindWeapon(WeaponId))
		{
			OwnedWeaponIds.AddUnique(WeaponId);
		}
	}
	for (const FName& UnlockId : FSRMarineProfileStore::Get().GetProfile().Unlocks)
	{
		FName WeaponId;
		if (SRMetaProgression::ParseWeaponUnlockId(UnlockId, WeaponId) && SRWeaponCatalog::FindWeapon(WeaponId))
		{
			OwnedWeaponIds.AddUnique(WeaponId);
		}
	}

	Alloy = FMath::Max(Alloy, 30);

	const FName StarterParts[] = {
		TEXT("barrel_long_marksman"),
		TEXT("optic_compact_reddot"),
		TEXT("mag_extended"),
		TEXT("stock_light_foregrip"),
		TEXT("muzzle_suppressor"),
		TEXT("core_tuned")
	};
	for (const FName& PartId : StarterParts)
	{
		FSRPartInstance Part;
		Part.PartId = PartId;
		AddPart(Part);
	}
}

bool USRWeaponInventoryComponent::AddPart(FSRPartInstance Part)
{
	if (!SRWeaponCatalog::FindPart(Part.PartId))
	{
		return false;
	}
	if (Parts.Num() >= MaxParts)
	{
		return false;
	}
	if (Part.Serial <= 0 || FindPart(Part.Serial))
	{
		Part.Serial = NextSerial;
		while (FindPart(NextSerial))
		{
			++NextSerial;
		}
		Part.Serial = NextSerial++;
	}
	else if (Part.Serial >= NextSerial)
	{
		NextSerial = Part.Serial + 1;
	}
	Part.UpgradeLevel = FMath::Clamp(Part.UpgradeLevel, 0, SRWeaponCatalog::MaxUpgradeLevel);
	Parts.Add(Part);
	return true;
}

bool USRWeaponInventoryComponent::RemovePart(int32 Serial)
{
	for (int32 i = 0; i < Parts.Num(); ++i)
	{
		if (Parts[i].Serial == Serial)
		{
			Parts.RemoveAtSwap(i);
			return true;
		}
	}
	return false;
}

const FSRPartInstance* USRWeaponInventoryComponent::FindPart(int32 Serial) const
{
	for (const FSRPartInstance& Part : Parts)
	{
		if (Part.Serial == Serial)
		{
			return &Part;
		}
	}
	return nullptr;
}

void USRWeaponInventoryComponent::AddAlloy(int32 Amount)
{
	Alloy = FMath::Max(0, Alloy + Amount);
}

int32 USRWeaponInventoryComponent::ScrapPart(int32 Serial, USRWeaponAudioComponent* AudioForEvent)
{
	const FSRPartInstance* Found = FindPart(Serial);
	if (!Found)
	{
		return 0;
	}
	const FSRPartDefinition* PartDef = SRWeaponCatalog::FindPart(Found->PartId);
	if (!PartDef)
	{
		return 0;
	}
	const int32 Yield = SRWeaponCatalog::GetScrapYield(PartDef->Rarity);
	RemovePart(Serial);
	AddAlloy(Yield);
	if (AudioForEvent)
	{
		AudioForEvent->PlayEvent(ESRWeaponSoundEvent::PartScrap, ESRWeaponFamily::Rifle, ESRArmorTier::Medium);
	}
	return Yield;
}

bool USRWeaponInventoryComponent::UpgradePart(int32 Serial)
{
	FSRPartInstance* Part = nullptr;
	for (FSRPartInstance& Candidate : Parts)
	{
		if (Candidate.Serial == Serial)
		{
			Part = &Candidate;
			break;
		}
	}
	if (!Part || Part->UpgradeLevel >= SRWeaponCatalog::MaxUpgradeLevel)
	{
		return false;
	}
	const int32 Cost = SRWeaponCatalog::GetUpgradeCost(Part->UpgradeLevel + 1);
	if (Cost <= 0 || Alloy < Cost)
	{
		return false;
	}
	Alloy -= Cost;
	++Part->UpgradeLevel;
	return true;
}

bool USRWeaponInventoryComponent::UpgradeEquippedPart(ASRWeaponBase* Weapon, ESRWeaponModSlot Slot)
{
	if (!Weapon)
	{
		return false;
	}
	const FSRPartInstance* Current = Weapon->GetEquippedPart(Slot);
	if (!Current || Current->UpgradeLevel >= SRWeaponCatalog::MaxUpgradeLevel)
	{
		return false;
	}
	const int32 Cost = SRWeaponCatalog::GetUpgradeCost(Current->UpgradeLevel + 1);
	if (Cost <= 0 || Alloy < Cost)
	{
		return false;
	}
	FSRPartInstance Upgraded = *Current;
	++Upgraded.UpgradeLevel;
	Alloy -= Cost;
	Weapon->EquipPart(Upgraded);
	SaveBuildForWeapon(Weapon);
	return true;
}

bool USRWeaponInventoryComponent::EquipPart(int32 Serial, ASRWeaponBase* Weapon)
{
	if (!Weapon)
	{
		return false;
	}
	int32 PartIndex = INDEX_NONE;
	for (int32 i = 0; i < Parts.Num(); ++i)
	{
		if (Parts[i].Serial == Serial)
		{
			PartIndex = i;
			break;
		}
	}
	if (PartIndex == INDEX_NONE)
	{
		return false;
	}
	const FSRPartInstance NewPart = Parts[PartIndex];
	const FSRPartDefinition* PartDef = SRWeaponCatalog::FindPart(NewPart.PartId);
	if (!PartDef)
	{
		return false;
	}
	Parts.RemoveAtSwap(PartIndex);

	FSRPartInstance Replaced;
	if (Weapon->EquipPart(NewPart, &Replaced) && Replaced.IsValid())
	{
		// The slot has room now because the new part left the inventory.
		Parts.Add(Replaced);
	}
	SaveBuildForWeapon(Weapon);
	return true;
}

bool USRWeaponInventoryComponent::UnequipPart(ASRWeaponBase* Weapon, ESRWeaponModSlot Slot)
{
	if (!Weapon || Parts.Num() >= MaxParts)
	{
		return false;
	}
	FSRPartInstance Removed;
	if (!Weapon->UnequipPart(Slot, &Removed))
	{
		return false;
	}
	Parts.Add(Removed);
	SaveBuildForWeapon(Weapon);
	return true;
}

bool USRWeaponInventoryComponent::CyclePartForSlot(ASRWeaponBase* Weapon, ESRWeaponModSlot Slot, int32 Direction)
{
	if (!Weapon)
	{
		return false;
	}
	const int32 SlotIdx = SRWeaponCatalog::SlotIndex(Slot);
	int32 CurrentOrder = -1;
	if (const FSRPartInstance* Current = Weapon->GetEquippedPart(Slot))
	{
		const TArray<FSRPartDefinition>& AllParts = SRWeaponCatalog::GetParts();
		for (int32 i = 0; i < AllParts.Num(); ++i)
		{
			if (AllParts[i].PartId == Current->PartId)
			{
				CurrentOrder = i;
				break;
			}
		}
	}

	const TArray<FSRPartDefinition>& AllParts = SRWeaponCatalog::GetParts();
	int32 BestIndex = INDEX_NONE;
	int32 BestSerial = 0;
	const int32 Step = Direction < 0 ? -1 : 1;
	for (int32 Offset = 1; Offset <= AllParts.Num(); ++Offset)
	{
		const int32 Order = ((CurrentOrder + Step * Offset) % AllParts.Num() + AllParts.Num()) % AllParts.Num();
		const FSRPartDefinition& CandidateDef = AllParts[Order];
		if (SRWeaponCatalog::SlotIndex(CandidateDef.Slot) != SlotIdx)
		{
			continue;
		}
		for (const FSRPartInstance& Owned : Parts)
		{
			if (Owned.PartId == CandidateDef.PartId)
			{
				BestIndex = Order;
				BestSerial = Owned.Serial;
				break;
			}
		}
		if (BestIndex != INDEX_NONE)
		{
			break;
		}
	}
	if (BestIndex == INDEX_NONE)
	{
		return false;
	}
	return EquipPart(BestSerial, Weapon);
}

FSRWeaponBuild USRWeaponInventoryComponent::GetBuildForWeapon(FName WeaponId) const
{
	FSRWeaponBuild Build;
	for (const FSRWeaponBuildEntry& Entry : Builds)
	{
		if (Entry.WeaponId == WeaponId)
		{
			Build = Entry.Build;
			break;
		}
	}
	SRWeaponCatalog::NormalizeBuild(Build);
	return Build;
}

void USRWeaponInventoryComponent::SaveBuildForWeapon(ASRWeaponBase* Weapon)
{
	if (!Weapon || !Weapon->IsCatalogWeapon())
	{
		return;
	}
	FSRWeaponBuild Build;
	Build.Slots = Weapon->GetEquippedParts();
	SRWeaponCatalog::NormalizeBuild(Build);
	for (FSRWeaponBuildEntry& Entry : Builds)
	{
		if (Entry.WeaponId == Weapon->GetCatalogWeaponId())
		{
			Entry.Build = Build;
			return;
		}
	}
	FSRWeaponBuildEntry NewEntry;
	NewEntry.WeaponId = Weapon->GetCatalogWeaponId();
	NewEntry.Build = Build;
	Builds.Add(NewEntry);
}

bool USRWeaponInventoryComponent::OwnsWeapon(FName WeaponId) const
{
	return OwnedWeaponIds.Contains(WeaponId);
}

void USRWeaponInventoryComponent::AddOwnedWeapon(FName WeaponId)
{
	if (SRWeaponCatalog::FindWeapon(WeaponId))
	{
		OwnedWeaponIds.AddUnique(WeaponId);
	}
}
