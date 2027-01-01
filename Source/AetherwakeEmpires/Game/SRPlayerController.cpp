#include "Game/SRPlayerController.h"

#include "Game/SRPlayerState.h"
#include "Game/SRGameMode.h"
#include "Game/SRSectorGameState.h"
#include "Sector/SRSectorState.h"
#include "Engine/World.h"
#include "Loadout/SRCustomizationRuntime.h"
#include "Loadout/SRLoadoutDataAsset.h"
#include "Player/SRMarineCharacter.h"
#include "Player/SRMarineProfile.h"
#include "Player/SRMetaProgression.h"
#include "SRTunables.h"
#include "Weapons/SRWeaponBase.h"
#include "Weapons/SRWeaponCatalog.h"
#include "Weapons/SRWeaponInventoryComponent.h"

ASRPlayerController::ASRPlayerController()
{
	bShowMouseCursor = false;
	bEnableClickEvents = false;
	bEnableMouseOverEvents = false;
}

void ASRPlayerController::BeginPlay()
{
	Super::BeginPlay();

	SetInputMode(FInputModeGameOnly());
	bShowMouseCursor = false;

	// The sector map is the hub. Its station select screen stays visible; the loadout
	// screen stays available with H. Mission maps open the pre-deploy loadout as before.
	if (SRSector::IsSectorMap(GetWorld()))
	{
		bSectorSelectionTouched = false;
		return;
	}
	// The Marine applies its saved loadout in its own BeginPlay. Wait for that so the
	// initial screen starts from the restored armor, outfit, palette and weapon.
	bPendingInitialLoadoutOpen = true;
}

void ASRPlayerController::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	if (!bPendingInitialLoadoutOpen)
	{
		return;
	}
	if (const ASRMarineCharacter* Marine = Cast<ASRMarineCharacter>(GetPawn()))
	{
		if (Marine->HasActorBegunPlay())
		{
			bPendingInitialLoadoutOpen = false;
			OpenLoadoutScreen();
		}
	}
}

void ASRPlayerController::Server_StopMarineFiring_Implementation(int32 FireSeq, float HoldSeconds)
{
	if (ASRMarineCharacter* Marine = Cast<ASRMarineCharacter>(GetPawn()))
	{
		Marine->StopRemoteFiringFromController(FireSeq, HoldSeconds);
	}
}

bool ASRPlayerController::IsOnSectorMap() const
{
	return SRSector::IsSectorMap(GetWorld());
}

int32 ASRPlayerController::GetSectorSelectedStationIndex() const
{
	const int32 StationCount = SRSector::GetStations().Num();
	if (StationCount <= 0)
	{
		return 0;
	}
	if (!bSectorSelectionTouched && GetWorld())
	{
		if (const ASRSectorGameState* SectorState = GetWorld()->GetGameState<ASRSectorGameState>())
		{
			return FMath::Clamp(SectorState->GetSelectedStationIndex(), 0, StationCount - 1);
		}
	}
	return FMath::Clamp(SectorSelectedStationIndex, 0, StationCount - 1);
}

void ASRPlayerController::CycleSectorStation(int32 Direction)
{
	if (!IsOnSectorMap())
	{
		return;
	}
	const int32 StationCount = SRSector::GetStations().Num();
	if (StationCount <= 0)
	{
		return;
	}
	const int32 Step = Direction >= 0 ? 1 : -1;
	SectorSelectedStationIndex = (GetSectorSelectedStationIndex() + Step + StationCount) % StationCount;
	bSectorSelectionTouched = true;
}

void ASRPlayerController::DeployToSelectedStation()
{
	if (!IsOnSectorMap())
	{
		return;
	}
	if (bLoadoutScreenOpen)
	{
		CloseLoadoutScreen();
	}
	const int32 StationIndex = GetSectorSelectedStationIndex();
	if (HasAuthority())
	{
		if (ASRGameMode* GameMode = Cast<ASRGameMode>(GetWorld() ? GetWorld()->GetAuthGameMode() : nullptr))
		{
			GameMode->RequestStationDeploy(StationIndex);
		}
	}
	else
	{
		Server_RequestDeployToStation(StationIndex);
	}
}

void ASRPlayerController::Server_RequestDeployToStation_Implementation(int32 StationIndex)
{
	if (ASRGameMode* GameMode = Cast<ASRGameMode>(GetWorld() ? GetWorld()->GetAuthGameMode() : nullptr))
	{
		GameMode->RequestStationDeploy(StationIndex);
	}
}

void ASRPlayerController::RefreshPendingFromMarine()
{
	const ASRMarineCharacter* Marine = Cast<ASRMarineCharacter>(GetPawn());
	const int32 PresetCount = USRTunables::GetPresetCount();
	PendingLoadoutPreset = FMath::Clamp(USRTunables::Get().DefaultLoadoutPreset, 0, FMath::Max(0, PresetCount - 1));
	FName PresetOutfit = USRLoadoutDataAsset::GetOutfitId(USRTunables::GetPreset(PendingLoadoutPreset).ArmorTier);
	FName StarterPalette = USRCustomizationLibrary::GetStarterPaletteId();
	if (StarterPalette.IsNone())
	{
		StarterPalette = TEXT("StandardIssue");
	}
	PendingLoadoutOutfit = PresetOutfit;
	PendingLoadoutPalette = StarterPalette;
	PendingLoadoutWeapon = TEXT("standard_assault_rifle");

	if (!Marine)
	{
		return;
	}

	for (int32 Index = 0; Index < PresetCount; ++Index)
	{
		const FSRLoadoutPreset& Preset = USRTunables::GetPreset(Index);
		if (Preset.ArmorTier == Marine->GetArmorTier())
		{
			PendingLoadoutPreset = Index;
			break;
		}
	}
	if (!Marine->GetLoadoutOutfitId().IsNone())
	{
		PendingLoadoutOutfit = Marine->GetLoadoutOutfitId();
	}
	if (!Marine->GetLoadoutPaletteId().IsNone())
	{
		PendingLoadoutPalette = Marine->GetLoadoutPaletteId();
	}
	if (const ASRWeaponBase* Weapon = Marine->GetEquippedWeapon())
	{
		if (Weapon->IsCatalogWeapon())
		{
			PendingLoadoutWeapon = Weapon->GetCatalogWeaponId();
		}
	}
}

void ASRPlayerController::OpenLoadoutScreen()
{
	RefreshPendingFromMarine();
	bLoadoutScreenOpen = true;
}

void ASRPlayerController::CloseLoadoutScreen()
{
	bLoadoutScreenOpen = false;
}

void ASRPlayerController::CycleLoadoutPreset(int32 Direction)
{
	const int32 PresetCount = USRTunables::GetPresetCount();
	if (PresetCount <= 0)
	{
		return;
	}
	const int32 Step = Direction >= 0 ? 1 : -1;
	PendingLoadoutPreset = (FMath::Clamp(PendingLoadoutPreset, 0, PresetCount - 1) + Step + PresetCount) % PresetCount;
	const FSRLoadoutPreset& Preset = USRTunables::GetPreset(PendingLoadoutPreset);
	PendingLoadoutOutfit = Preset.OutfitId.IsNone()
		? USRLoadoutDataAsset::GetOutfitId(Preset.ArmorTier) : Preset.OutfitId;
}

TArray<FName> ASRPlayerController::GetSelectablePaletteIds() const
{
	TArray<FName> Selectable;
	const ASRPlayerState* MarinePlayerState = GetPlayerState<ASRPlayerState>();
	const FSRMarineProfile& LocalProfile = FSRMarineProfileStore::Get().GetProfile();
	for (const FSRCustomizationPalette& Palette : USRCustomizationLibrary::GetPalettes())
	{
		const FName UnlockId = SRMetaProgression::MakePaletteUnlockId(Palette.Id);
		const bool bUnlocked = MarinePlayerState
			? (MarinePlayerState->IsPaletteUnlocked(Palette.Id) || MarinePlayerState->HasPersistentUnlock(UnlockId))
			: (Palette.Id == USRCustomizationLibrary::GetStarterPaletteId() || LocalProfile.Unlocks.Contains(UnlockId));
		if (bUnlocked)
		{
			Selectable.Add(Palette.Id);
		}
	}
	return Selectable;
}

void ASRPlayerController::CycleLoadoutPalette(int32 Direction)
{
	const TArray<FName> Selectable = GetSelectablePaletteIds();
	if (Selectable.Num() == 0)
	{
		return;
	}
	int32 CurrentIndex = Selectable.IndexOfByKey(PendingLoadoutPalette);
	if (CurrentIndex == INDEX_NONE)
	{
		CurrentIndex = Direction >= 0 ? -1 : 0;
	}
	const int32 Step = Direction >= 0 ? 1 : -1;
	PendingLoadoutPalette = Selectable[(CurrentIndex + Step + Selectable.Num()) % Selectable.Num()];
}

void ASRPlayerController::CycleLoadoutOutfit(int32 Direction)
{
	const TArray<FSRCustomizationOutfit>& Outfits = USRCustomizationLibrary::GetOutfits();
	if (Outfits.Num() == 0)
	{
		return;
	}
	int32 CurrentIndex = Outfits.IndexOfByPredicate([this](const FSRCustomizationOutfit& Outfit)
		{ return Outfit.Id == PendingLoadoutOutfit; });
	if (CurrentIndex == INDEX_NONE)
	{
		CurrentIndex = Direction >= 0 ? -1 : 0;
	}
	const int32 Step = Direction >= 0 ? 1 : -1;
	PendingLoadoutOutfit = Outfits[(CurrentIndex + Step + Outfits.Num()) % Outfits.Num()].Id;
}

TArray<FName> ASRPlayerController::GetSelectableWeaponIds() const
{
	TArray<FName> Selectable;
	const ASRMarineCharacter* Marine = Cast<ASRMarineCharacter>(GetPawn());
	const USRWeaponInventoryComponent* Inventory = Marine ? Marine->GetWeaponInventory() : nullptr;
	if (Inventory && Inventory->GetOwnedWeaponIds().Num() > 0)
	{
		for (const FName& WeaponId : Inventory->GetOwnedWeaponIds())
		{
			if (SRWeaponCatalog::FindWeapon(WeaponId))
			{
				Selectable.Add(WeaponId);
			}
		}
	}
	if (Selectable.Num() == 0)
	{
		for (const FSRWeaponDefinition& Definition : SRWeaponCatalog::GetWeapons())
		{
			Selectable.Add(Definition.WeaponId);
		}
	}
	return Selectable;
}

void ASRPlayerController::CycleLoadoutWeapon(int32 Direction)
{
	const TArray<FName> Selectable = GetSelectableWeaponIds();
	if (Selectable.Num() == 0)
	{
		return;
	}
	int32 CurrentIndex = Selectable.IndexOfByKey(PendingLoadoutWeapon);
	if (CurrentIndex == INDEX_NONE)
	{
		CurrentIndex = Direction >= 0 ? -1 : 0;
	}
	const int32 Step = Direction >= 0 ? 1 : -1;
	PendingLoadoutWeapon = Selectable[(CurrentIndex + Step + Selectable.Num()) % Selectable.Num()];
}

void ASRPlayerController::ConfirmLoadout()
{
	if (ASRMarineCharacter* Marine = Cast<ASRMarineCharacter>(GetPawn()))
	{
		Marine->Server_RequestDeployLoadout(PendingLoadoutPreset, PendingLoadoutOutfit, PendingLoadoutPalette, PendingLoadoutWeapon);
		CloseLoadoutScreen();
	}
}

void ASRPlayerController::CycleSkill(int32 Direction)
{
	const int32 SkillCount = SRMetaProgression::GetSkills().Num();
	if (SkillCount <= 0)
	{
		return;
	}
	const int32 Step = Direction >= 0 ? 1 : -1;
	SelectedSkillIndex = (FMath::Clamp(SelectedSkillIndex, 0, SkillCount - 1) + Step + SkillCount) % SkillCount;
}

void ASRPlayerController::BuySelectedSkill()
{
	const TArray<FSRMarineSkillDefinition>& Skills = SRMetaProgression::GetSkills();
	if (SelectedSkillIndex < 0 || SelectedSkillIndex >= Skills.Num())
	{
		return;
	}
	if (ASRMarineCharacter* Marine = Cast<ASRMarineCharacter>(GetPawn()))
	{
		Marine->Server_RequestBuySkill(Skills[SelectedSkillIndex].Id);
	}
}

void ASRPlayerController::CycleQuartermasterItem(int32 Direction)
{
	const int32 ItemCount = SRMetaProgression::GetQuartermasterItems().Num();
	if (ItemCount <= 0)
	{
		return;
	}
	const int32 Step = Direction >= 0 ? 1 : -1;
	SelectedQuartermasterIndex = (FMath::Clamp(SelectedQuartermasterIndex, 0, ItemCount - 1) + Step + ItemCount) % ItemCount;
}

void ASRPlayerController::BuySelectedQuartermasterItem()
{
	const TArray<FSRQuartermasterItem>& Items = SRMetaProgression::GetQuartermasterItems();
	if (SelectedQuartermasterIndex < 0 || SelectedQuartermasterIndex >= Items.Num())
	{
		return;
	}
	if (ASRMarineCharacter* Marine = Cast<ASRMarineCharacter>(GetPawn()))
	{
		Marine->Server_RequestBuyQuartermasterItem(Items[SelectedQuartermasterIndex].Id);
	}
}

FName ASRPlayerController::GetSelectedQuartermasterItemId() const
{
	const TArray<FSRQuartermasterItem>& Items = SRMetaProgression::GetQuartermasterItems();
	if (SelectedQuartermasterIndex < 0 || SelectedQuartermasterIndex >= Items.Num())
	{
		return NAME_None;
	}
	return Items[SelectedQuartermasterIndex].Id;
}

int32 ASRPlayerController::GetProgressionExperience() const
{
	if (const ASRPlayerState* MarinePlayerState = GetPlayerState<ASRPlayerState>())
	{
		return MarinePlayerState->GetExperience();
	}
	return FSRMarineProfileStore::Get().GetProfile().Experience;
}

int32 ASRPlayerController::GetProgressionRank() const
{
	if (const ASRPlayerState* MarinePlayerState = GetPlayerState<ASRPlayerState>())
	{
		return MarinePlayerState->GetMarineLevel();
	}
	return FSRMarineProfileStore::Get().GetProfile().Rank;
}

int32 ASRPlayerController::GetProgressionSkillPoints() const
{
	if (const ASRPlayerState* MarinePlayerState = GetPlayerState<ASRPlayerState>())
	{
		return MarinePlayerState->GetSkillPoints();
	}
	return FSRMarineProfileStore::Get().GetProfile().SkillPoints;
}

int32 ASRPlayerController::GetProgressionCurrency() const
{
	if (const ASRPlayerState* MarinePlayerState = GetPlayerState<ASRPlayerState>())
	{
		return MarinePlayerState->GetCurrency();
	}
	return FSRMarineProfileStore::Get().GetProfile().Currency;
}

int32 ASRPlayerController::GetPlayerSkillRank(FName SkillId) const
{
	if (const ASRPlayerState* MarinePlayerState = GetPlayerState<ASRPlayerState>())
	{
		return MarinePlayerState->GetSkillRank(SkillId);
	}
	return SRMetaProgression::GetSkillRank(FSRMarineProfileStore::Get().GetProfile(), SkillId);
}

bool ASRPlayerController::IsQuartermasterItemOwned(FName ItemId) const
{
	const FSRQuartermasterItem* Item = SRMetaProgression::FindQuartermasterItem(ItemId);
	if (!Item)
	{
		return false;
	}
	if (const ASRPlayerState* MarinePlayerState = GetPlayerState<ASRPlayerState>())
	{
		if (MarinePlayerState->HasPersistentUnlock(Item->UnlockId))
		{
			return true;
		}
	}
	return FSRMarineProfileStore::Get().HasUnlock(Item->UnlockId);
}
