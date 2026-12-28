#pragma once

#include "CoreMinimal.h"
#include "UObject/Object.h"
#include "SRCustomizationRuntime.generated.h"

class UMaterialInterface;
class UMeshComponent;

/** Where a Marine color palette comes from. Unlocks and store ownership stay separate. */
UENUM(BlueprintType)
enum class ESRPaletteSource : uint8
{
	InGame UMETA(DisplayName = "In-Game Unlock"),
	Iap UMETA(DisplayName = "Store Purchase")
};

/** One Marine color palette from Scripts/marine_customization_manifest.json. */
USTRUCT(BlueprintType)
struct FSRCustomizationPalette
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Customization")
	FName Id = NAME_None;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Customization")
	FString DisplayName;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Customization")
	ESRPaletteSource Source = ESRPaletteSource::InGame;

	/** Manifest unlock text, for example "Rank 4" or "Store: Vanguard Pack". */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Customization")
	FString Unlock;

	/** Store bundle that sells this IAP palette. None for in-game palettes. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Customization")
	FName BundleId = NAME_None;

	/** Store price for IAP palettes. Zero for in-game palettes. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Customization")
	float PriceUsd = 0.0f;

	/** Full object path of the existing MI_MarineColor_<Id> material instance. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Customization")
	FString MaterialPath;
};

/** One purchasable IAP store bundle from the customization manifest. */
USTRUCT(BlueprintType)
struct FSRCustomizationStoreBundle
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Customization")
	FName Id = NAME_None;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Customization")
	FString DisplayName;

	/** Included IAP palette IDs. A bundle purchase grants ownership of every ID here. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Customization")
	TArray<FName> PaletteIds;

	/** Store price in USD. Zero when the bundle is invalid. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Customization")
	float PriceUsd = 0.0f;
};

/** One Marine outfit from the customization manifest. Any palette can be applied to it. */
USTRUCT(BlueprintType)
struct FSRCustomizationOutfit
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Customization")
	FName Id = NAME_None;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Customization")
	FString DisplayName;

	/** Full object path of the rigged skeletal mesh for this outfit. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Customization")
	FString MeshPath;
};

/** Player-owned customization state. In-game unlocks and IAP ownership are separate lists. */
USTRUCT(BlueprintType)
struct FSRCustomizationProfile
{
	GENERATED_BODY()

	/** Palette IDs earned through progression, room clears or challenges. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Customization")
	TArray<FName> InGameUnlocks;

	/** Palette IDs owned from store purchases. This never unlocks an in-game palette. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Customization")
	TArray<FName> IapOwnership;
};

/**
 * Runtime access to the Marine color palette manifest and its material instances.
 * The manifest is the catalog source; the material instances stay the shared assets.
 */
UCLASS()
class AETHERWAKEEMPIRES_API USRCustomizationLibrary : public UObject
{
	GENERATED_BODY()

public:
	/** Load the manifest catalog once. Returns an empty catalog if the file is missing or invalid. */
	static const TArray<FSRCustomizationPalette>& GetPalettes();
	static const TArray<FSRCustomizationOutfit>& GetOutfits();
	/** Purchase list for the store UI, in manifest order. */
	static const TArray<FSRCustomizationStoreBundle>& GetStoreBundles();
	static const FString& GetMasterMaterialPath();
	static const FString& GetPaletteDirectory();
	static const FString& GetPalettePrefix();
	static FName GetStarterPaletteId();

	/** Force a fresh manifest read on the next catalog access. */
	static void ReloadCatalog();

	static const FSRCustomizationPalette* FindPalette(FName PaletteId);
	static const FSRCustomizationOutfit* FindOutfit(FName OutfitId);
	/** Rigged mesh path from the outfit catalog, or an empty string if the outfit has no mesh. */
	static FString GetOutfitMeshPath(FName OutfitId);
	static const FSRCustomizationStoreBundle* FindStoreBundle(FName BundleId);
	static const FSRCustomizationStoreBundle* FindStoreBundleForPalette(FName PaletteId);

	/** True only for an in-game palette that is starter or explicitly granted in game. */
	static bool IsUnlockedInGame(const FSRCustomizationProfile& Profile, FName PaletteId);

	/** True only for an IAP palette that is present in IapOwnership. */
	static bool IsOwnedByIap(const FSRCustomizationProfile& Profile, FName PaletteId);

	/** True when the palette can be selected under its own source rules. */
	static bool IsPaletteUnlocked(const FSRCustomizationProfile& Profile, FName PaletteId);

	/** Adds an in-game source palette to InGameUnlocks. Returns false for an IAP palette. */
	static bool GrantInGameUnlock(FSRCustomizationProfile& Profile, FName PaletteId);

	/** Adds an IAP source palette to IapOwnership. Returns false for an in-game palette. */
	static bool GrantIapOwnership(FSRCustomizationProfile& Profile, FName PaletteId);

	/** True only when every palette in the bundle is owned through IAP. */
	static bool IsBundleOwnedByIap(const FSRCustomizationProfile& Profile, FName BundleId);

	/** Grants every IAP palette in a store bundle. Returns false for an unknown or invalid bundle. */
	static bool GrantIapBundleOwnership(FSRCustomizationProfile& Profile, FName BundleId);

	/** True when this outfit and palette both exist in the manifest. */
	static bool CanApplyPalette(FName OutfitId, FName PaletteId);

	/** Load the palette material instance from its manifest path. */
	static UMaterialInterface* LoadPaletteMaterial(FName PaletteId);

	/**
	 * Apply a palette material instance to every material slot of an outfit mesh.
	 * The outfit must exist in the manifest; each outfit accepts every palette.
	 */
	static UMaterialInterface* ApplyPaletteToMesh(UMeshComponent* Mesh, FName OutfitId, FName PaletteId);
};
