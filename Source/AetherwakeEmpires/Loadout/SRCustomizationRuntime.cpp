#include "Loadout/SRCustomizationRuntime.h"

#include "Components/MeshComponent.h"
#include "Dom/JsonObject.h"
#include "Materials/MaterialInterface.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "AetherwakeEmpires.h"

namespace
{
	struct FSRCustomizationCatalog
	{
		bool bLoaded = false;
		TArray<FSRCustomizationPalette> Palettes;
		TArray<FSRCustomizationOutfit> Outfits;
		TArray<FSRCustomizationStoreBundle> StoreBundles;
		FString MasterMaterialPath;
		FString PaletteDirectory;
		FString PalettePrefix;
		FName StarterPaletteId = NAME_None;
	};

	FSRCustomizationCatalog& GetCatalog()
	{
		static FSRCustomizationCatalog Catalog;
		if (!Catalog.bLoaded)
		{
			Catalog.bLoaded = true;
			Catalog.Palettes.Reset();
			Catalog.Outfits.Reset();
			Catalog.StoreBundles.Reset();
			Catalog.StarterPaletteId = NAME_None;

			const FString ManifestPath = FPaths::ProjectDir() / TEXT("Scripts/marine_customization_manifest.json");
			FString ManifestText;
			if (!FFileHelper::LoadFileToString(ManifestText, *ManifestPath))
			{
				UE_LOG(LogAetherwakeEmpires, Error,
					TEXT("Customization manifest not found: %s. Palette selection is unavailable."), *ManifestPath);
				return Catalog;
			}

			TSharedPtr<FJsonObject> Root;
			const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(ManifestText);
			if (!FJsonSerializer::Deserialize(Reader, Root) || !Root.IsValid())
			{
				UE_LOG(LogAetherwakeEmpires, Error,
					TEXT("Customization manifest could not be parsed: %s."), *ManifestPath);
				return Catalog;
			}

			const TSharedPtr<FJsonObject>* Defaults = nullptr;
			if (Root->TryGetObjectField(TEXT("defaults"), Defaults) && Defaults && Defaults->IsValid())
			{
				(*Defaults)->TryGetStringField(TEXT("master_material"), Catalog.MasterMaterialPath);
				(*Defaults)->TryGetStringField(TEXT("destination"), Catalog.PaletteDirectory);
				(*Defaults)->TryGetStringField(TEXT("prefix"), Catalog.PalettePrefix);
			}
			if (Catalog.PaletteDirectory.IsEmpty())
			{
				Catalog.PaletteDirectory = TEXT("/Game/Materials/Customization");
			}
			if (Catalog.PalettePrefix.IsEmpty())
			{
				Catalog.PalettePrefix = TEXT("MI_MarineColor_");
			}

			const TArray<TSharedPtr<FJsonValue>>* OutfitValues = nullptr;
			if (Root->TryGetArrayField(TEXT("outfits"), OutfitValues) && OutfitValues)
			{
				for (const TSharedPtr<FJsonValue>& Value : *OutfitValues)
				{
					const TSharedPtr<FJsonObject> Object = Value.IsValid() ? Value->AsObject() : nullptr;
					if (!Object.IsValid())
					{
						continue;
					}
					FSRCustomizationOutfit Outfit;
					FString IdText;
					if (!Object->TryGetStringField(TEXT("id"), IdText) || IdText.IsEmpty())
					{
						continue;
					}
					Outfit.Id = FName(*IdText);
					Object->TryGetStringField(TEXT("name"), Outfit.DisplayName);
					Object->TryGetStringField(TEXT("mesh"), Outfit.MeshPath);
					if (Outfit.MeshPath.IsEmpty())
					{
						Object->TryGetStringField(TEXT("mesh_path"), Outfit.MeshPath);
					}
					Catalog.Outfits.Add(Outfit);
				}
			}

			const TArray<TSharedPtr<FJsonValue>>* PaletteValues = nullptr;
			if (Root->TryGetArrayField(TEXT("palettes"), PaletteValues) && PaletteValues)
			{
				for (const TSharedPtr<FJsonValue>& Value : *PaletteValues)
				{
					const TSharedPtr<FJsonObject> Object = Value.IsValid() ? Value->AsObject() : nullptr;
					if (!Object.IsValid())
					{
						continue;
					}
					FSRCustomizationPalette Palette;
					FString IdText;
					if (!Object->TryGetStringField(TEXT("id"), IdText) || IdText.IsEmpty())
					{
						continue;
					}
					Palette.Id = FName(*IdText);
					Object->TryGetStringField(TEXT("display_name"), Palette.DisplayName);
					FString SourceText;
					Object->TryGetStringField(TEXT("source"), SourceText);
					Palette.Source = SourceText.Equals(TEXT("iap"), ESearchCase::IgnoreCase)
						? ESRPaletteSource::Iap : ESRPaletteSource::InGame;
					Object->TryGetStringField(TEXT("unlock"), Palette.Unlock);
					FString BundleIdText;
					if (Object->TryGetStringField(TEXT("bundle_id"), BundleIdText) && !BundleIdText.IsEmpty())
					{
						Palette.BundleId = FName(*BundleIdText);
					}
					Object->TryGetNumberField(TEXT("price_usd"), Palette.PriceUsd);
					const FString AssetName = Catalog.PalettePrefix + IdText;
					Palette.MaterialPath = FString::Printf(TEXT("%s/%s.%s"),
						*Catalog.PaletteDirectory, *AssetName, *AssetName);
					if (Catalog.Palettes.ContainsByPredicate([&Palette](const FSRCustomizationPalette& Existing)
						{ return Existing.Id == Palette.Id; }))
					{
						continue;
					}
					Catalog.Palettes.Add(Palette);
				}
			}

			const TArray<TSharedPtr<FJsonValue>>* BundleValues = nullptr;
			if (Root->TryGetArrayField(TEXT("store_bundles"), BundleValues) && BundleValues)
			{
				for (const TSharedPtr<FJsonValue>& Value : *BundleValues)
				{
					const TSharedPtr<FJsonObject> Object = Value.IsValid() ? Value->AsObject() : nullptr;
					if (!Object.IsValid())
					{
						continue;
					}
					FSRCustomizationStoreBundle Bundle;
					FString IdText;
					if (!Object->TryGetStringField(TEXT("id"), IdText) || IdText.IsEmpty())
					{
						continue;
					}
					Bundle.Id = FName(*IdText);
					if (Catalog.StoreBundles.ContainsByPredicate([&Bundle](const FSRCustomizationStoreBundle& Existing)
						{ return Existing.Id == Bundle.Id; }))
					{
						UE_LOG(LogAetherwakeEmpires, Warning, TEXT("Duplicate store bundle %s was skipped."), *IdText);
						continue;
					}
					Object->TryGetStringField(TEXT("display_name"), Bundle.DisplayName);
					Object->TryGetNumberField(TEXT("price_usd"), Bundle.PriceUsd);

					const TArray<TSharedPtr<FJsonValue>>* PaletteIdValues = nullptr;
					if (Object->TryGetArrayField(TEXT("palette_ids"), PaletteIdValues) && PaletteIdValues)
					{
						for (const TSharedPtr<FJsonValue>& PaletteIdValue : *PaletteIdValues)
						{
							FString PaletteIdText;
							if (!PaletteIdValue.IsValid() || !PaletteIdValue->TryGetString(PaletteIdText) || PaletteIdText.IsEmpty())
							{
								continue;
							}
							const FName PaletteId(*PaletteIdText);
							const bool bKnownPalette = Catalog.Palettes.ContainsByPredicate(
								[PaletteId](const FSRCustomizationPalette& Palette) { return Palette.Id == PaletteId; });
							if (!bKnownPalette)
							{
								UE_LOG(LogAetherwakeEmpires, Warning,
									TEXT("Store bundle %s names unknown palette %s."), *IdText, *PaletteIdText);
								continue;
							}
							Bundle.PaletteIds.AddUnique(PaletteId);
						}
					}
					if (Bundle.DisplayName.IsEmpty() || Bundle.PriceUsd <= 0.0f || Bundle.PaletteIds.Num() == 0)
					{
						UE_LOG(LogAetherwakeEmpires, Warning, TEXT("Store bundle %s is incomplete and was skipped."), *IdText);
						continue;
					}
					Catalog.StoreBundles.Add(Bundle);
				}
			}

			for (const FSRCustomizationPalette& Palette : Catalog.Palettes)
			{
				if (Palette.Source == ESRPaletteSource::InGame
					&& Palette.Unlock.Equals(TEXT("Starter"), ESearchCase::IgnoreCase))
				{
					Catalog.StarterPaletteId = Palette.Id;
					break;
				}
			}
			if (Catalog.StarterPaletteId.IsNone() && Catalog.Palettes.Num() > 0)
			{
				Catalog.StarterPaletteId = Catalog.Palettes[0].Id;
			}

			UE_LOG(LogAetherwakeEmpires, Log,
				TEXT("Customization catalog loaded: %d outfits, %d palettes (starter %s), %d store bundles from %s."),
				Catalog.Outfits.Num(), Catalog.Palettes.Num(), *Catalog.StarterPaletteId.ToString(),
				Catalog.StoreBundles.Num(), *ManifestPath);
		}
		return Catalog;
	}
}

void USRCustomizationLibrary::ReloadCatalog()
{
	FSRCustomizationCatalog& Catalog = GetCatalog();
	Catalog.bLoaded = false;
}

const TArray<FSRCustomizationPalette>& USRCustomizationLibrary::GetPalettes()
{
	return GetCatalog().Palettes;
}

const TArray<FSRCustomizationOutfit>& USRCustomizationLibrary::GetOutfits()
{
	return GetCatalog().Outfits;
}

const TArray<FSRCustomizationStoreBundle>& USRCustomizationLibrary::GetStoreBundles()
{
	return GetCatalog().StoreBundles;
}

const FString& USRCustomizationLibrary::GetMasterMaterialPath()
{
	return GetCatalog().MasterMaterialPath;
}

const FString& USRCustomizationLibrary::GetPaletteDirectory()
{
	return GetCatalog().PaletteDirectory;
}

const FString& USRCustomizationLibrary::GetPalettePrefix()
{
	return GetCatalog().PalettePrefix;
}

FName USRCustomizationLibrary::GetStarterPaletteId()
{
	return GetCatalog().StarterPaletteId;
}

const FSRCustomizationPalette* USRCustomizationLibrary::FindPalette(FName PaletteId)
{
	return GetCatalog().Palettes.FindByPredicate([PaletteId](const FSRCustomizationPalette& Palette)
		{ return Palette.Id == PaletteId; });
}

const FSRCustomizationOutfit* USRCustomizationLibrary::FindOutfit(FName OutfitId)
{
	return GetCatalog().Outfits.FindByPredicate([OutfitId](const FSRCustomizationOutfit& Outfit)
		{ return Outfit.Id == OutfitId; });
}

FString USRCustomizationLibrary::GetOutfitMeshPath(FName OutfitId)
{
	const FSRCustomizationOutfit* Outfit = FindOutfit(OutfitId);
	return Outfit ? Outfit->MeshPath : FString();
}

const FSRCustomizationStoreBundle* USRCustomizationLibrary::FindStoreBundle(FName BundleId)
{
	return GetCatalog().StoreBundles.FindByPredicate([BundleId](const FSRCustomizationStoreBundle& Bundle)
		{ return Bundle.Id == BundleId; });
}

const FSRCustomizationStoreBundle* USRCustomizationLibrary::FindStoreBundleForPalette(FName PaletteId)
{
	return GetCatalog().StoreBundles.FindByPredicate([PaletteId](const FSRCustomizationStoreBundle& Bundle)
		{ return Bundle.PaletteIds.Contains(PaletteId); });
}

bool USRCustomizationLibrary::IsUnlockedInGame(const FSRCustomizationProfile& Profile, FName PaletteId)
{
	const FSRCustomizationPalette* Palette = FindPalette(PaletteId);
	if (!Palette || Palette->Source != ESRPaletteSource::InGame)
	{
		return false;
	}
	if (Palette->Unlock.Equals(TEXT("Starter"), ESearchCase::IgnoreCase))
	{
		return true;
	}
	return Profile.InGameUnlocks.Contains(PaletteId);
}

bool USRCustomizationLibrary::IsOwnedByIap(const FSRCustomizationProfile& Profile, FName PaletteId)
{
	const FSRCustomizationPalette* Palette = FindPalette(PaletteId);
	if (!Palette || Palette->Source != ESRPaletteSource::Iap)
	{
		return false;
	}
	return Profile.IapOwnership.Contains(PaletteId);
}

bool USRCustomizationLibrary::IsPaletteUnlocked(const FSRCustomizationProfile& Profile, FName PaletteId)
{
	const FSRCustomizationPalette* Palette = FindPalette(PaletteId);
	if (!Palette)
	{
		return false;
	}
	return Palette->Source == ESRPaletteSource::Iap
		? IsOwnedByIap(Profile, PaletteId)
		: IsUnlockedInGame(Profile, PaletteId);
}

bool USRCustomizationLibrary::GrantInGameUnlock(FSRCustomizationProfile& Profile, FName PaletteId)
{
	const FSRCustomizationPalette* Palette = FindPalette(PaletteId);
	if (!Palette || Palette->Source != ESRPaletteSource::InGame)
	{
		return false;
	}
	Profile.InGameUnlocks.AddUnique(PaletteId);
	return true;
}

bool USRCustomizationLibrary::GrantIapOwnership(FSRCustomizationProfile& Profile, FName PaletteId)
{
	const FSRCustomizationPalette* Palette = FindPalette(PaletteId);
	if (!Palette || Palette->Source != ESRPaletteSource::Iap)
	{
		return false;
	}
	Profile.IapOwnership.AddUnique(PaletteId);
	return true;
}

bool USRCustomizationLibrary::IsBundleOwnedByIap(const FSRCustomizationProfile& Profile, FName BundleId)
{
	const FSRCustomizationStoreBundle* Bundle = FindStoreBundle(BundleId);
	if (!Bundle || Bundle->PaletteIds.Num() == 0)
	{
		return false;
	}
	for (const FName PaletteId : Bundle->PaletteIds)
	{
		if (!IsOwnedByIap(Profile, PaletteId))
		{
			return false;
		}
	}
	return true;
}

bool USRCustomizationLibrary::GrantIapBundleOwnership(FSRCustomizationProfile& Profile, FName BundleId)
{
	const FSRCustomizationStoreBundle* Bundle = FindStoreBundle(BundleId);
	if (!Bundle || Bundle->PaletteIds.Num() == 0)
	{
		return false;
	}
	// Check every palette before changing the profile, so an invalid bundle cannot
	// grant partial ownership or unlock an in-game palette.
	for (const FName PaletteId : Bundle->PaletteIds)
	{
		const FSRCustomizationPalette* Palette = FindPalette(PaletteId);
		if (!Palette || Palette->Source != ESRPaletteSource::Iap)
		{
			UE_LOG(LogAetherwakeEmpires, Warning,
				TEXT("Store bundle %s rejected: palette %s is not an IAP palette."),
				*BundleId.ToString(), *PaletteId.ToString());
			return false;
		}
	}
	for (const FName PaletteId : Bundle->PaletteIds)
	{
		Profile.IapOwnership.AddUnique(PaletteId);
	}
	return true;
}

bool USRCustomizationLibrary::CanApplyPalette(FName OutfitId, FName PaletteId)
{
	return FindOutfit(OutfitId) != nullptr && FindPalette(PaletteId) != nullptr;
}

UMaterialInterface* USRCustomizationLibrary::LoadPaletteMaterial(FName PaletteId)
{
	const FSRCustomizationPalette* Palette = FindPalette(PaletteId);
	if (!Palette)
	{
		UE_LOG(LogAetherwakeEmpires, Warning, TEXT("Palette %s is not in the customization manifest."), *PaletteId.ToString());
		return nullptr;
	}
	UMaterialInterface* Material = LoadObject<UMaterialInterface>(nullptr, *Palette->MaterialPath);
	if (!Material)
	{
		UE_LOG(LogAetherwakeEmpires, Warning, TEXT("Palette material missing: %s."), *Palette->MaterialPath);
	}
	return Material;
}

UMaterialInterface* USRCustomizationLibrary::ApplyPaletteToMesh(UMeshComponent* Mesh, FName OutfitId, FName PaletteId)
{
	if (!Mesh || !CanApplyPalette(OutfitId, PaletteId))
	{
		return nullptr;
	}
	UMaterialInterface* Material = LoadPaletteMaterial(PaletteId);
	if (!Material)
	{
		return nullptr;
	}
	const int32 SlotCount = FMath::Max(1, Mesh->GetNumMaterials());
	for (int32 SlotIndex = 0; SlotIndex < SlotCount; ++SlotIndex)
	{
		Mesh->SetMaterial(SlotIndex, Material);
	}
	return Material;
}
