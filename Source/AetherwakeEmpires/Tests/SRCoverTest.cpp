#include "Components/SkeletalMeshComponent.h"
#include "Cover/SRCoverTypes.h"
#include "Engine/SkeletalMesh.h"
#include "Loadout/SRCustomizationRuntime.h"
#include "Loadout/SRLoadoutDataAsset.h"
#include "Materials/Material.h"
#include "Materials/MaterialInstanceConstant.h"
#include "Materials/MaterialInterface.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "SRTunables.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace
{
	bool IsSimpleNumber(const FString& Text)
	{
		if (Text.IsEmpty())
		{
			return false;
		}

		for (const TCHAR Character : Text)
		{
			if ((Character < TEXT('0') || Character > TEXT('9'))
				&& Character != TEXT('-') && Character != TEXT('+') && Character != TEXT('.')
				&& Character != TEXT('e') && Character != TEXT('E'))
			{
				return false;
			}
		}

		return true;
	}
}

/**
 * Locks the cover math down. These are the rules the cover system, the station
 * generator and (later) the enemy AI all share, so a regression here breaks the game.
 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSRCoverHeightTest, "SR.Cover.HeightClassification",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FSRCoverHeightTest::RunTest(const FString& Parameters)
{
	const float LowMax = 115.0f;
	const float HighMax = 225.0f;

	TestEqual(TEXT("Floor is not cover"), FSRCoverMath::ClassifyHeight(0.0f, LowMax, HighMax), ESRCoverType::None);
	TestEqual(TEXT("90 cm crate is low cover"), FSRCoverMath::ClassifyHeight(90.0f, LowMax, HighMax), ESRCoverType::Low);
	TestEqual(TEXT("115 cm is still low cover"), FSRCoverMath::ClassifyHeight(LowMax, LowMax, HighMax), ESRCoverType::Low);
	TestEqual(TEXT("116 cm is high cover"), FSRCoverMath::ClassifyHeight(116.0f, LowMax, HighMax), ESRCoverType::High);
	TestEqual(TEXT("225 cm is high cover"), FSRCoverMath::ClassifyHeight(HighMax, LowMax, HighMax), ESRCoverType::High);
	TestEqual(TEXT("Above the high limit is not cover"), FSRCoverMath::ClassifyHeight(260.0f, LowMax, HighMax), ESRCoverType::None);

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSRCoverSlotTest, "SR.Cover.SlotLayout",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FSRCoverSlotTest::RunTest(const FString& Parameters)
{
	const FVector Origin(100.0f, 200.0f, 0.0f);
	const FVector Normal(1.0f, 0.0f, 0.0f);
	const FVector Right(0.0f, 1.0f, 0.0f);
	const float HalfWidth = 200.0f;
	const float Spacing = 120.0f;
	const float BodyCentre = 96.0f;

	const TArray<FSRCoverSlot> Slots = FSRCoverMath::BuildSlots(Origin, Normal, Right, 110.0f, HalfWidth, Spacing, BodyCentre);

	TestEqual(TEXT("Slot count for 400 cm of cover at 120 cm spacing"), Slots.Num(), 3);

	if (Slots.Num() == 3)
	{
		TestTrue(TEXT("Middle slot sits on the cover centre line"), FMath::IsNearlyEqual(Slots[1].WorldLocation.Y, Origin.Y, 0.5f));
		TestTrue(TEXT("Slots sit at the Marine body centre height"), FMath::IsNearlyEqual(Slots[1].WorldLocation.Z, BodyCentre, 0.5f));
		TestTrue(TEXT("First slot is an edge slot"), Slots[0].bIsEdge);
		TestFalse(TEXT("Middle slot is not an edge slot"), Slots[1].bIsEdge);
		TestTrue(TEXT("Last slot is an edge slot"), Slots[2].bIsEdge);

		// Face offset 30, capsule radius 45, snap clearance 10 => 85 cm in front of the slot plane.
		const FVector Snap = FSRCoverMath::SnapLocation(Slots[1].WorldLocation, Normal, 30.0f, 45.0f, 10.0f);
		TestTrue(TEXT("Snap stands the Marine in front of the face, on the normal side"),
			FMath::IsNearlyEqual(Snap.X, Slots[1].WorldLocation.X + 85.0f, 0.5f));
		TestTrue(TEXT("Snap moves away from the cover along the normal"),
			FVector::DotProduct(Snap - Slots[1].WorldLocation, Normal) > 0.0f);
		TestTrue(TEXT("Snap keeps the slot height"), FMath::IsNearlyEqual(Snap.Z, Slots[1].WorldLocation.Z, 0.5f));

		const FRotator Facing = FSRCoverMath::FacingRotation(Normal);
		TestTrue(TEXT("Marine faces the cover"), FMath::Abs(FMath::FindDeltaAngleDegrees(Facing.Yaw, 180.0f)) < 1.0f);
	}

	// Approach rules: the cover normal must point at the Marine.
	TestTrue(TEXT("Head-on approach is valid"), FSRCoverMath::IsApproachValid(FVector(1.0f, 0.0f, 0.0f), FVector(-1.0f, 0.0f, 0.0f), 70.0f));
	TestFalse(TEXT("Approach from the back is rejected"), FSRCoverMath::IsApproachValid(FVector(1.0f, 0.0f, 0.0f), FVector(1.0f, 0.0f, 0.0f), 70.0f));

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSRVaultTest, "SR.Cover.VaultLimits",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FSRVaultTest::RunTest(const FString& Parameters)
{
	// Same arithmetic the Marine uses: base vault height times the loadout scale.
	const USRTunables& Settings = USRTunables::Get();
	const float BaseVaultHeight = Settings.VaultMaxHeight;
	const float MediumLimit = BaseVaultHeight * USRTunables::GetPreset(1).VaultHeightScale;
	const float LightLimit = BaseVaultHeight * USRTunables::GetPreset(0).VaultHeightScale;
	const float HeavyLimit = BaseVaultHeight * USRTunables::GetPreset(2).VaultHeightScale;

	TestTrue(TEXT("Medium armor can vault a 110 cm crate"), FSRCoverMath::IsVaultable(110.0f, MediumLimit));
	TestTrue(TEXT("Light armor can vault a 120 cm crate"), FSRCoverMath::IsVaultable(120.0f, LightLimit));
	TestFalse(TEXT("Heavy armor cannot vault a 120 cm crate"), FSRCoverMath::IsVaultable(120.0f, HeavyLimit));
	TestFalse(TEXT("Nothing vaults a 200 cm wall"), FSRCoverMath::IsVaultable(200.0f, LightLimit));
	TestFalse(TEXT("The floor is not a vault"), FSRCoverMath::IsVaultable(0.0f, MediumLimit));

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSRLoadoutMathTest, "SR.Loadout.ArmorMath",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FSRLoadoutMathTest::RunTest(const FString& Parameters)
{
	const FSRArmorProfile Light = USRLoadoutDataAsset::GetArmorProfile(ESRArmorTier::Light);
	const FSRArmorProfile Medium = USRLoadoutDataAsset::GetArmorProfile(ESRArmorTier::Medium);
	const FSRArmorProfile Heavy = USRLoadoutDataAsset::GetArmorProfile(ESRArmorTier::Heavy);

	TestTrue(TEXT("Light armor is faster than medium"), Light.SpeedScale > Medium.SpeedScale);
	TestTrue(TEXT("Heavy armor is slower than medium"), Heavy.SpeedScale < Medium.SpeedScale);
	TestTrue(TEXT("Heavy armor protects more than light"), Heavy.DamageResistance > Light.DamageResistance);
	TestTrue(TEXT("Light armor vaults higher than heavy"), Light.VaultHeightScale > Heavy.VaultHeightScale);

	// The ini presets and the tier table must agree, because the Marine reads the presets
	// and a future loadout UI reads the tier table.
	const FSRLoadoutPreset LightPreset = USRTunables::GetPreset(0);
	const FSRLoadoutPreset HeavyPreset = USRTunables::GetPreset(2);
	TestTrue(TEXT("Light preset speed matches the light tier"), FMath::IsNearlyEqual(LightPreset.SpeedScale, Light.SpeedScale, 0.01f));
	TestTrue(TEXT("Heavy preset speed matches the heavy tier"), FMath::IsNearlyEqual(HeavyPreset.SpeedScale, Heavy.SpeedScale, 0.01f));
	TestTrue(TEXT("Heavy preset vault scale matches the heavy tier"), FMath::IsNearlyEqual(HeavyPreset.VaultHeightScale, Heavy.VaultHeightScale, 0.01f));

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSRTunablesTest, "SR.Tunables.LoadoutPresets",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FSRTunablesTest::RunTest(const FString& Parameters)
{
	const int32 Count = USRTunables::GetPresetCount();
	TestTrue(TEXT("At least three loadout presets exist"), Count >= 3);

	const FSRLoadoutPreset Light = USRTunables::GetPreset(0);
	const FSRLoadoutPreset Heavy = USRTunables::GetPreset(Count - 1);
	TestTrue(TEXT("The first preset is light armor"), Light.ArmorTier == ESRArmorTier::Light);
	TestTrue(TEXT("The last preset is heavy armor"), Heavy.ArmorTier == ESRArmorTier::Heavy);
	TestTrue(TEXT("Light preset carries more grenades than zero"), Light.GrenadeCount > 0);

	// Out of range lookups clamp instead of crashing.
	const FSRLoadoutPreset Clamped = USRTunables::GetPreset(9999);
	TestTrue(TEXT("Out of range preset index clamps"), Clamped.ArmorTier == Heavy.ArmorTier);

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSRCustomizationCatalogTest, "SR.Customization.Catalog",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FSRCustomizationCatalogTest::RunTest(const FString& Parameters)
{
	USRCustomizationLibrary::ReloadCatalog();
	const TArray<FSRCustomizationPalette>& Palettes = USRCustomizationLibrary::GetPalettes();
	const TArray<FSRCustomizationOutfit>& Outfits = USRCustomizationLibrary::GetOutfits();
	const TArray<FSRCustomizationStoreBundle>& Bundles = USRCustomizationLibrary::GetStoreBundles();

	TestEqual(TEXT("Manifest lists three Marine outfits"), Outfits.Num(), 3);
	TestEqual(TEXT("Manifest lists forty-nine color palettes"), Palettes.Num(), 49);
	TestEqual(TEXT("Starter palette is Standard Issue"), USRCustomizationLibrary::GetStarterPaletteId(), FName(TEXT("StandardIssue")));
	TestTrue(TEXT("Manifest keeps the shared master material path"),
		USRCustomizationLibrary::GetMasterMaterialPath().Contains(TEXT("/Game/Materials/M_SR_MarineArmor")));
	TestEqual(TEXT("Palette directory is the existing material instance folder"),
		USRCustomizationLibrary::GetPaletteDirectory(), FString(TEXT("/Game/Materials/Customization")));

	UMaterial* MasterMaterial = LoadObject<UMaterial>(nullptr, TEXT("/Game/Materials/M_SR_MarineArmor.M_SR_MarineArmor"));
	if (!TestNotNull(TEXT("Shared Marine armor master material loads"), MasterMaterial))
	{
		return false;
	}

	int32 InGameCount = 0;
	int32 IapCount = 0;
	int32 MaterialCount = 0;
	for (const FSRCustomizationPalette& Palette : Palettes)
	{
		if (Palette.Source == ESRPaletteSource::Iap)
		{
			++IapCount;
			TestTrue(FString::Printf(TEXT("%s IAP palette has a price"), *Palette.Id.ToString()), Palette.PriceUsd > 0.0f);
			TestTrue(FString::Printf(TEXT("%s IAP palette names a store pack"), *Palette.Id.ToString()),
				Palette.Unlock.StartsWith(TEXT("Store:")));
			TestFalse(FString::Printf(TEXT("%s IAP palette names a store bundle"), *Palette.Id.ToString()), Palette.BundleId.IsNone());
			const FSRCustomizationStoreBundle* Bundle = USRCustomizationLibrary::FindStoreBundleForPalette(Palette.Id);
			if (TestNotNull(FString::Printf(TEXT("%s IAP palette is in a store bundle"), *Palette.Id.ToString()), Bundle))
			{
				TestEqual(FString::Printf(TEXT("%s bundle id matches its store bundle"), *Palette.Id.ToString()),
					Palette.BundleId, Bundle->Id);
				TestTrue(FString::Printf(TEXT("%s store pack text matches its bundle"), *Palette.Id.ToString()),
					Palette.Unlock.Contains(Bundle->DisplayName));
				TestTrue(FString::Printf(TEXT("%s palette price matches its bundle price"), *Palette.Id.ToString()),
					FMath::IsNearlyEqual(Palette.PriceUsd, Bundle->PriceUsd, 0.001f));
			}
		}
		else
		{
			++InGameCount;
			TestFalse(FString::Printf(TEXT("%s in-game palette has no IAP price"), *Palette.Id.ToString()),
				Palette.PriceUsd > 0.0f);
			TestTrue(FString::Printf(TEXT("%s in-game palette has no store bundle"), *Palette.Id.ToString()),
				Palette.BundleId.IsNone());
			TestNull(FString::Printf(TEXT("%s in-game palette is not in the store list"), *Palette.Id.ToString()),
				USRCustomizationLibrary::FindStoreBundleForPalette(Palette.Id));
		}

		const FString ExpectedAsset = USRCustomizationLibrary::GetPalettePrefix() + Palette.Id.ToString();
		TestTrue(FString::Printf(TEXT("%s material path uses MI_MarineColor_<Id>"), *Palette.Id.ToString()),
			Palette.MaterialPath.EndsWith(ExpectedAsset + TEXT(".") + ExpectedAsset));
		UMaterialInterface* Material = USRCustomizationLibrary::LoadPaletteMaterial(Palette.Id);
		if (TestNotNull(FString::Printf(TEXT("%s material instance loads"), *Palette.Id.ToString()), Material))
		{
			++MaterialCount;
			const UMaterialInstanceConstant* Instance = Cast<UMaterialInstanceConstant>(Material);
			TestTrue(FString::Printf(TEXT("%s uses the shared Marine armor shader"), *Palette.Id.ToString()),
				Instance != nullptr && Instance->Parent == MasterMaterial);
		}
	}
	TestEqual(TEXT("Manifest has twenty-five in-game palettes"), InGameCount, 25);
	TestEqual(TEXT("Manifest has twenty-four IAP palettes"), IapCount, 24);
	TestEqual(TEXT("Every palette material instance is present"), MaterialCount, 49);
	TestEqual(TEXT("Manifest lists twenty-four store bundles"), Bundles.Num(), 24);

	TMap<FName, FName> BundledPalettes;
	for (const FSRCustomizationStoreBundle& Bundle : Bundles)
	{
		TestFalse(FString::Printf(TEXT("%s store bundle has an id"), *Bundle.DisplayName), Bundle.Id.IsNone());
		TestFalse(FString::Printf(TEXT("%s store bundle has a display name"), *Bundle.Id.ToString()), Bundle.DisplayName.IsEmpty());
		TestTrue(FString::Printf(TEXT("%s store bundle has a price"), *Bundle.Id.ToString()), Bundle.PriceUsd > 0.0f);
		TestTrue(FString::Printf(TEXT("%s store bundle includes a palette"), *Bundle.Id.ToString()), Bundle.PaletteIds.Num() > 0);
		const FSRCustomizationStoreBundle* Found = USRCustomizationLibrary::FindStoreBundle(Bundle.Id);
		TestTrue(FString::Printf(TEXT("%s store bundle can be found by id"), *Bundle.Id.ToString()),
			Found != nullptr && Found->Id == Bundle.Id);
		for (const FName PaletteId : Bundle.PaletteIds)
		{
			const FSRCustomizationPalette* Palette = USRCustomizationLibrary::FindPalette(PaletteId);
			if (TestNotNull(FString::Printf(TEXT("%s store bundle palette %s exists"), *Bundle.Id.ToString(), *PaletteId.ToString()), Palette))
			{
				TestEqual(FString::Printf(TEXT("%s store bundle palette %s is IAP"), *Bundle.Id.ToString(), *PaletteId.ToString()),
					Palette->Source, ESRPaletteSource::Iap);
			}
			TestFalse(FString::Printf(TEXT("%s palette %s appears in one store bundle"), *Bundle.Id.ToString(), *PaletteId.ToString()),
				BundledPalettes.Contains(PaletteId));
			BundledPalettes.Add(PaletteId, Bundle.Id);
		}
	}
	TestEqual(TEXT("Every premium palette is in one store bundle"), BundledPalettes.Num(), 24);
	TestNull(TEXT("Unknown store bundle lookup is empty"), USRCustomizationLibrary::FindStoreBundle(TEXT("not_a_bundle")));

	TestTrue(TEXT("Light outfit is in the catalog"), USRCustomizationLibrary::FindOutfit(TEXT("marine_armor_light")) != nullptr);
	TestTrue(TEXT("Medium outfit is in the catalog"), USRCustomizationLibrary::FindOutfit(TEXT("marine_armor_medium")) != nullptr);
	TestTrue(TEXT("Heavy outfit is in the catalog"), USRCustomizationLibrary::FindOutfit(TEXT("marine_armor_heavy")) != nullptr);

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSRCustomizationStoreBundlesTest, "SR.Customization.StoreBundles",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FSRCustomizationStoreBundlesTest::RunTest(const FString& Parameters)
{
	USRCustomizationLibrary::ReloadCatalog();
	const TArray<FSRCustomizationStoreBundle>& Bundles = USRCustomizationLibrary::GetStoreBundles();
	if (!TestEqual(TEXT("Store purchase list has twenty-four bundles"), Bundles.Num(), 24))
	{
		return false;
	}

	TSet<FName> CoveredPalettes;
	float LowestPrice = 1000.0f;
	float HighestPrice = 0.0f;
	for (const FSRCustomizationStoreBundle& Bundle : Bundles)
	{
		TestFalse(FString::Printf(TEXT("%s store bundle has an id"), *Bundle.DisplayName), Bundle.Id.IsNone());
		TestFalse(FString::Printf(TEXT("%s store bundle has a display name"), *Bundle.Id.ToString()), Bundle.DisplayName.IsEmpty());
		TestTrue(FString::Printf(TEXT("%s store bundle has a positive price"), *Bundle.Id.ToString()), Bundle.PriceUsd > 0.0f);
		TestTrue(FString::Printf(TEXT("%s store bundle includes a palette"), *Bundle.Id.ToString()), Bundle.PaletteIds.Num() > 0);
		LowestPrice = FMath::Min(LowestPrice, Bundle.PriceUsd);
		HighestPrice = FMath::Max(HighestPrice, Bundle.PriceUsd);
		const FSRCustomizationStoreBundle* Found = USRCustomizationLibrary::FindStoreBundle(Bundle.Id);
		TestTrue(FString::Printf(TEXT("%s can be looked up by id"), *Bundle.Id.ToString()),
			Found != nullptr && Found->Id == Bundle.Id);
		for (const FName PaletteId : Bundle.PaletteIds)
		{
			const FSRCustomizationPalette* Palette = USRCustomizationLibrary::FindPalette(PaletteId);
			if (!TestNotNull(FString::Printf(TEXT("%s palette %s exists"), *Bundle.Id.ToString(), *PaletteId.ToString()), Palette))
			{
				continue;
			}
			TestTrue(FString::Printf(TEXT("%s palette %s is an IAP palette"), *Bundle.Id.ToString(), *PaletteId.ToString()),
				Palette->Source == ESRPaletteSource::Iap);
			TestEqual(FString::Printf(TEXT("%s palette %s links back to the bundle"), *Bundle.Id.ToString(), *PaletteId.ToString()),
				Palette->BundleId, Bundle.Id);
			TestFalse(FString::Printf(TEXT("%s palette %s is not in two bundles"), *Bundle.Id.ToString(), *PaletteId.ToString()),
				CoveredPalettes.Contains(PaletteId));
			CoveredPalettes.Add(PaletteId);
		}
	}
	TestEqual(TEXT("Store purchase list covers all twenty-four premium palettes"), CoveredPalettes.Num(), 24);
	TestTrue(TEXT("Store purchase list keeps the premium price range"),
		FMath::IsNearlyEqual(LowestPrice, 4.99f, 0.001f) && FMath::IsNearlyEqual(HighestPrice, 7.99f, 0.001f));
	TestNull(TEXT("Unknown store bundle lookup is empty"), USRCustomizationLibrary::FindStoreBundle(TEXT("not_a_bundle")));
	TestNull(TEXT("In-game palette has no store bundle"), USRCustomizationLibrary::FindStoreBundleForPalette(TEXT("AzureVanguard")));

	const FSRCustomizationStoreBundle* Vanguard = USRCustomizationLibrary::FindStoreBundle(TEXT("vanguard_pack"));
	if (!TestNotNull(TEXT("Vanguard Pack is in the purchase list"), Vanguard))
	{
		return false;
	}

	FSRCustomizationProfile Profile;
	TestFalse(TEXT("Store bundle starts unowned"), USRCustomizationLibrary::IsBundleOwnedByIap(Profile, Vanguard->Id));
	TestFalse(TEXT("Unknown store bundle cannot be purchased"),
		USRCustomizationLibrary::GrantIapBundleOwnership(Profile, TEXT("not_a_bundle")));
	TestEqual(TEXT("Failed bundle purchase changes nothing"), Profile.IapOwnership.Num(), 0);
	TestTrue(TEXT("Store bundle purchase grants every included palette"),
		USRCustomizationLibrary::GrantIapBundleOwnership(Profile, Vanguard->Id));
	TestTrue(TEXT("Purchased store bundle reports owned"),
		USRCustomizationLibrary::IsBundleOwnedByIap(Profile, Vanguard->Id));
	for (const FName PaletteId : Vanguard->PaletteIds)
	{
		TestTrue(FString::Printf(TEXT("Bundle purchase owns %s"), *PaletteId.ToString()),
			USRCustomizationLibrary::IsOwnedByIap(Profile, PaletteId));
		TestTrue(FString::Printf(TEXT("Bundle palette %s is selectable"), *PaletteId.ToString()),
			USRCustomizationLibrary::IsPaletteUnlocked(Profile, PaletteId));
	}
	TestEqual(TEXT("Store bundle purchase creates no in-game unlocks"), Profile.InGameUnlocks.Num(), 0);
	TestTrue(TEXT("Repeat store bundle purchase is harmless"),
		USRCustomizationLibrary::GrantIapBundleOwnership(Profile, Vanguard->Id));

	for (const FSRCustomizationStoreBundle& Bundle : Bundles)
	{
		if (Bundle.Id != Vanguard->Id)
		{
			TestTrue(FString::Printf(TEXT("Store bundle %s can be purchased"), *Bundle.Id.ToString()),
				USRCustomizationLibrary::GrantIapBundleOwnership(Profile, Bundle.Id));
		}
	}
	TestEqual(TEXT("Purchasing every bundle owns twenty-four premium palettes"), Profile.IapOwnership.Num(), 24);
	TestEqual(TEXT("Purchasing every bundle keeps in-game unlocks empty"), Profile.InGameUnlocks.Num(), 0);
	for (const FSRCustomizationStoreBundle& Bundle : Bundles)
	{
		TestTrue(FString::Printf(TEXT("Store bundle %s is owned after purchase"), *Bundle.Id.ToString()),
			USRCustomizationLibrary::IsBundleOwnedByIap(Profile, Bundle.Id));
	}

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSRCustomizationOwnershipTest, "SR.Customization.OwnershipSeparation",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FSRCustomizationOwnershipTest::RunTest(const FString& Parameters)
{
	const FSRCustomizationPalette* Starter = USRCustomizationLibrary::FindPalette(TEXT("StandardIssue"));
	const FSRCustomizationPalette* InGame = USRCustomizationLibrary::FindPalette(TEXT("EmberGuard"));
	const FSRCustomizationPalette* Iap = USRCustomizationLibrary::FindPalette(TEXT("ObsidianPrime"));
	if (!TestNotNull(TEXT("Starter palette exists in the manifest"), Starter)
		|| !TestNotNull(TEXT("In-game palette exists in the manifest"), InGame)
		|| !TestNotNull(TEXT("IAP palette exists in the manifest"), Iap))
	{
		return false;
	}

	FSRCustomizationProfile Profile;
	TestTrue(TEXT("Starter palette is unlocked in game by default"),
		USRCustomizationLibrary::IsUnlockedInGame(Profile, Starter->Id));
	TestTrue(TEXT("Starter palette is usable without an IAP purchase"),
		USRCustomizationLibrary::IsPaletteUnlocked(Profile, Starter->Id));
	TestFalse(TEXT("Rank palette starts locked in game"),
		USRCustomizationLibrary::IsUnlockedInGame(Profile, InGame->Id));
	TestFalse(TEXT("IAP palette starts locked without purchase"),
		USRCustomizationLibrary::IsOwnedByIap(Profile, Iap->Id));

	TestFalse(TEXT("An IAP ownership grant cannot unlock an in-game palette"),
		USRCustomizationLibrary::GrantIapOwnership(Profile, InGame->Id));
	TestFalse(TEXT("An in-game unlock cannot grant IAP ownership"),
		USRCustomizationLibrary::GrantInGameUnlock(Profile, Iap->Id));
	TestEqual(TEXT("Failed cross grants do not touch in-game unlocks"), Profile.InGameUnlocks.Num(), 0);
	TestEqual(TEXT("Failed cross grants do not touch IAP ownership"), Profile.IapOwnership.Num(), 0);

	TestTrue(TEXT("In-game unlock accepts an in-game palette"),
		USRCustomizationLibrary::GrantInGameUnlock(Profile, InGame->Id));
	TestTrue(TEXT("Granted in-game palette is usable"),
		USRCustomizationLibrary::IsPaletteUnlocked(Profile, InGame->Id));
	TestEqual(TEXT("In-game grant is stored in the in-game list only"), Profile.InGameUnlocks.Num(), 1);
	TestEqual(TEXT("In-game grant does not create IAP ownership"), Profile.IapOwnership.Num(), 0);
	TestFalse(TEXT("An in-game palette is not IAP-owned"),
		USRCustomizationLibrary::IsOwnedByIap(Profile, InGame->Id));

	TestTrue(TEXT("IAP ownership accepts an IAP palette"),
		USRCustomizationLibrary::GrantIapOwnership(Profile, Iap->Id));
	TestTrue(TEXT("Owned IAP palette is usable"),
		USRCustomizationLibrary::IsPaletteUnlocked(Profile, Iap->Id));
	TestEqual(TEXT("IAP grant is stored in the IAP list only"), Profile.IapOwnership.Num(), 1);
	TestEqual(TEXT("IAP grant does not add an in-game unlock"), Profile.InGameUnlocks.Num(), 1);
	TestFalse(TEXT("An IAP palette is not an in-game unlock"),
		USRCustomizationLibrary::IsUnlockedInGame(Profile, Iap->Id));

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSRCustomizationApplyTest, "SR.Customization.ApplyAllOutfitsAndPalettes",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FSRCustomizationApplyTest::RunTest(const FString& Parameters)
{
	USkeletalMeshComponent* Mesh = NewObject<USkeletalMeshComponent>(GetTransientPackage(), TEXT("SRCustomizationTestMesh"));
	USkeletalMesh* MarineMesh = LoadObject<USkeletalMesh>(nullptr, TEXT("/Game/Characters/Marine/SK_Chr_Marine_Light.SK_Chr_Marine_Light"));
	if (!TestNotNull(TEXT("Rigged Marine skeletal mesh loads"), MarineMesh))
	{
		return false;
	}
	USkeletalMesh* MediumMesh = LoadObject<USkeletalMesh>(nullptr, TEXT("/Game/Characters/Marine/SK_Chr_Marine_Medium.SK_Chr_Marine_Medium"));
	USkeletalMesh* HeavyMesh = LoadObject<USkeletalMesh>(nullptr, TEXT("/Game/Characters/Marine/SK_Chr_Marine_Heavy.SK_Chr_Marine_Heavy"));
	if (!TestNotNull(TEXT("Medium Marine skeletal mesh loads"), MediumMesh)
		|| !TestNotNull(TEXT("Heavy Marine skeletal mesh loads"), HeavyMesh))
	{
		return false;
	}
	USkeleton* SharedSkeleton = MarineMesh->GetSkeleton();
	if (!TestNotNull(TEXT("Light Marine mesh has the Marine skeleton"), SharedSkeleton))
	{
		return false;
	}
	TestTrue(TEXT("Medium Marine mesh shares the Marine skeleton"),
		MediumMesh->GetSkeleton() == SharedSkeleton);
	TestTrue(TEXT("Heavy Marine mesh shares the Marine skeleton"),
		HeavyMesh->GetSkeleton() == SharedSkeleton);
	Mesh->SetSkeletalMesh(MarineMesh);

	const TArray<FSRCustomizationPalette>& Palettes = USRCustomizationLibrary::GetPalettes();
	const TArray<FSRCustomizationOutfit>& Outfits = USRCustomizationLibrary::GetOutfits();
	int32 AppliedCount = 0;
	for (const FSRCustomizationOutfit& Outfit : Outfits)
	{
		for (const FSRCustomizationPalette& Palette : Palettes)
		{
			if (!TestTrue(FString::Printf(TEXT("%s can use %s"), *Outfit.Id.ToString(), *Palette.Id.ToString()),
				USRCustomizationLibrary::CanApplyPalette(Outfit.Id, Palette.Id)))
			{
				continue;
			}
			UMaterialInterface* Applied = USRCustomizationLibrary::ApplyPaletteToMesh(Mesh, Outfit.Id, Palette.Id);
			if (!TestNotNull(FString::Printf(TEXT("%s applies %s"), *Outfit.Id.ToString(), *Palette.Id.ToString()), Applied))
			{
				continue;
			}
			const FString ExpectedName = USRCustomizationLibrary::GetPalettePrefix() + Palette.Id.ToString();
			TestEqual(FString::Printf(TEXT("%s uses the %s material"), *Outfit.Id.ToString(), *Palette.Id.ToString()),
				Applied->GetName(), ExpectedName);
			TestTrue(FString::Printf(TEXT("%s slot 0 shows %s"), *Outfit.Id.ToString(), *Palette.Id.ToString()),
				Mesh->GetMaterial(0) == Applied);
			++AppliedCount;
		}
	}
	TestEqual(TEXT("Every outfit and palette pair applies a material"), AppliedCount, Outfits.Num() * Palettes.Num());
	TestNull(TEXT("Unknown outfit is rejected"),
		USRCustomizationLibrary::ApplyPaletteToMesh(Mesh, TEXT("not_an_outfit"), TEXT("StandardIssue")));
	TestNull(TEXT("Unknown palette is rejected"),
		USRCustomizationLibrary::ApplyPaletteToMesh(Mesh, TEXT("marine_armor_light"), TEXT("not_a_palette")));

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSRLoadoutCustomizationTest, "SR.Loadout.CustomizationFields",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FSRLoadoutCustomizationTest::RunTest(const FString& Parameters)
{
	TestEqual(TEXT("Light armor maps to the Light Recon outfit"),
		USRLoadoutDataAsset::GetOutfitId(ESRArmorTier::Light), FName(TEXT("marine_armor_light")));
	TestEqual(TEXT("Medium armor maps to the Line Marine outfit"),
		USRLoadoutDataAsset::GetOutfitId(ESRArmorTier::Medium), FName(TEXT("marine_armor_medium")));
	TestEqual(TEXT("Heavy armor maps to the Siege Breaker outfit"),
		USRLoadoutDataAsset::GetOutfitId(ESRArmorTier::Heavy), FName(TEXT("marine_armor_heavy")));
	TestEqual(TEXT("Light armor uses the Light rigged mesh"),
		USRLoadoutDataAsset::GetMeshPath(ESRArmorTier::Light), FString(TEXT("/Game/Characters/Marine/SK_Chr_Marine_Light.SK_Chr_Marine_Light")));
	TestEqual(TEXT("Medium armor uses the Medium rigged mesh"),
		USRLoadoutDataAsset::GetMeshPath(ESRArmorTier::Medium), FString(TEXT("/Game/Characters/Marine/SK_Chr_Marine_Medium.SK_Chr_Marine_Medium")));
	TestEqual(TEXT("Heavy armor uses the Heavy rigged mesh"),
		USRLoadoutDataAsset::GetMeshPath(ESRArmorTier::Heavy), FString(TEXT("/Game/Characters/Marine/SK_Chr_Marine_Heavy.SK_Chr_Marine_Heavy")));
	TestEqual(TEXT("Light outfit selects the Light rigged mesh"),
		USRCustomizationLibrary::GetOutfitMeshPath(TEXT("marine_armor_light")), FString(TEXT("/Game/Characters/Marine/SK_Chr_Marine_Light.SK_Chr_Marine_Light")));
	TestEqual(TEXT("Medium outfit selects the Medium rigged mesh"),
		USRCustomizationLibrary::GetOutfitMeshPath(TEXT("marine_armor_medium")), FString(TEXT("/Game/Characters/Marine/SK_Chr_Marine_Medium.SK_Chr_Marine_Medium")));
	TestEqual(TEXT("Heavy outfit selects the Heavy rigged mesh"),
		USRCustomizationLibrary::GetOutfitMeshPath(TEXT("marine_armor_heavy")), FString(TEXT("/Game/Characters/Marine/SK_Chr_Marine_Heavy.SK_Chr_Marine_Heavy")));
	TestTrue(TEXT("Unknown outfit has no mesh"),
		USRCustomizationLibrary::GetOutfitMeshPath(TEXT("not_an_outfit")).IsEmpty());

	const int32 Count = USRTunables::GetPresetCount();
	for (int32 Index = 0; Index < Count; ++Index)
	{
		const FSRLoadoutPreset Preset = USRTunables::GetPreset(Index);
		TestEqual(FString::Printf(TEXT("Preset %d carries its outfit"), Index),
			Preset.OutfitId, USRLoadoutDataAsset::GetOutfitId(Preset.ArmorTier));
		TestTrue(FString::Printf(TEXT("Preset %d outfit is in the manifest"), Index),
			USRCustomizationLibrary::FindOutfit(Preset.OutfitId) != nullptr);
		TestEqual(FString::Printf(TEXT("Preset %d uses the starter palette"), Index),
			Preset.PaletteId, USRCustomizationLibrary::GetStarterPaletteId());
		TestTrue(FString::Printf(TEXT("Preset %d palette is in the manifest"), Index),
			USRCustomizationLibrary::FindPalette(Preset.PaletteId) != nullptr);
	}

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSRTunablesDefaultsMatchConfigTest, "SR.Tunables.DefaultsMatchConfig",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FSRTunablesDefaultsMatchConfigTest::RunTest(const FString& Parameters)
{
	FString HeaderText;
	if (!FFileHelper::LoadFileToString(HeaderText, *(FPaths::ProjectDir() / TEXT("Source/AetherwakeEmpires/SRTunables.h"))))
	{
		AddError(TEXT("Could not read Source/AetherwakeEmpires/SRTunables.h"));
		return false;
	}

	FString IniText;
	if (!FFileHelper::LoadFileToString(IniText, *(FPaths::ProjectDir() / TEXT("Config/DefaultGame.ini"))))
	{
		AddError(TEXT("Could not read Config/DefaultGame.ini"));
		return false;
	}

	const FString SectionName = TEXT("[/Script/AetherwakeEmpires.SRTunables]");
	TMap<FString, FString> IniValues;
	bool bInSection = false;
	TArray<FString> IniLines;
	IniText.ParseIntoArrayLines(IniLines);
	for (const FString& RawLine : IniLines)
	{
		const FString Line = RawLine.TrimStartAndEnd();
		if (Line.StartsWith(TEXT("[")))
		{
			bInSection = Line.Equals(SectionName, ESearchCase::IgnoreCase);
			continue;
		}
		if (!bInSection || Line.IsEmpty() || Line.StartsWith(TEXT(";")) || Line.StartsWith(TEXT("#")))
		{
			continue;
		}
		if (Line.StartsWith(TEXT("+")) || Line.StartsWith(TEXT("-")) || Line.StartsWith(TEXT(".")))
		{
			continue; // Array entries, such as +LoadoutPresets, are not scalar tunables.
		}

		int32 EqualsIndex = INDEX_NONE;
		if (Line.FindChar(TEXT('='), EqualsIndex))
		{
			IniValues.Add(Line.Left(EqualsIndex).TrimStartAndEnd(), Line.Mid(EqualsIndex + 1).TrimStartAndEnd());
		}
	}

	int32 CheckedCount = 0;
	int32 MismatchCount = 0;
	TArray<FString> HeaderLines;
	HeaderText.ParseIntoArrayLines(HeaderLines);
	for (const FString& RawLine : HeaderLines)
	{
		const FString Line = RawLine.TrimStartAndEnd();
		if (!Line.StartsWith(TEXT("float ")) && !Line.StartsWith(TEXT("int32 ")))
		{
			continue;
		}

		int32 EqualsIndex = INDEX_NONE;
		if (!Line.FindChar(TEXT('='), EqualsIndex))
		{
			continue;
		}

		const FString Left = Line.Left(EqualsIndex).TrimStartAndEnd();
		int32 SpaceIndex = INDEX_NONE;
		if (!Left.FindChar(TEXT(' '), SpaceIndex))
		{
			continue;
		}
		const FString Name = Left.Mid(SpaceIndex + 1).TrimStartAndEnd();

		FString ValueText = Line.Mid(EqualsIndex + 1).TrimStartAndEnd();
		ValueText.RemoveFromEnd(TEXT(";"));
		ValueText.TrimStartAndEndInline();
		if (ValueText.EndsWith(TEXT("f")))
		{
			ValueText.LeftChopInline(1);
		}

		if (Name.IsEmpty() || !IsSimpleNumber(ValueText))
		{
			AddError(FString::Printf(TEXT("Could not parse the default for %s in SRTunables.h: %s"), *Name, *Line));
			++MismatchCount;
			continue;
		}

		++CheckedCount;
		const FString* IniValueText = IniValues.Find(Name);
		if (!IniValueText)
		{
			AddError(FString::Printf(TEXT("%s: SRTunables.h default %s has no entry under %s in Config/DefaultGame.ini"),
				*Name, *ValueText, *SectionName));
			++MismatchCount;
			continue;
		}
		if (!IsSimpleNumber(*IniValueText))
		{
			AddError(FString::Printf(TEXT("%s: Config/DefaultGame.ini value is not a number: %s"), *Name, **IniValueText));
			++MismatchCount;
			continue;
		}

		const double HeaderValue = FCString::Atod(*ValueText);
		const double IniValue = FCString::Atod(**IniValueText);
		if (!FMath::IsNearlyEqual(HeaderValue, IniValue, 1e-6))
		{
			AddError(FString::Printf(TEXT("%s: SRTunables.h default %s differs from Config/DefaultGame.ini value %s"),
				*Name, *ValueText, **IniValueText));
			++MismatchCount;
		}
	}

	AddInfo(FString::Printf(TEXT("SRTunables defaults checked: %d scalar defaults, %d mismatches"), CheckedCount, MismatchCount));
	return MismatchCount == 0;
}

#endif // WITH_DEV_AUTOMATION_TESTS
