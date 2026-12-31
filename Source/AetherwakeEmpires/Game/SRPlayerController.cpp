#include "Game/SRPlayerController.h"

#include "Game/SRPlayerState.h"
#include "Loadout/SRCustomizationRuntime.h"
#include "Loadout/SRLoadoutDataAsset.h"
#include "Player/SRMarineCharacter.h"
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

	// The loadout screen opens before the deploy and closes on confirm.
	OpenLoadoutScreen();
}

void ASRPlayerController::Server_StopMarineFiring_Implementation(int32 FireSeq, float HoldSeconds)
{
	if (ASRMarineCharacter* Marine = Cast<ASRMarineCharacter>(GetPawn()))
	{
		Marine->StopRemoteFiringFromController(FireSeq, HoldSeconds);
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
	for (const FSRCustomizationPalette& Palette : USRCustomizationLibrary::GetPalettes())
	{
		const bool bUnlocked = MarinePlayerState
			? MarinePlayerState->IsPaletteUnlocked(Palette.Id)
			: Palette.Id == USRCustomizationLibrary::GetStarterPaletteId();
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
