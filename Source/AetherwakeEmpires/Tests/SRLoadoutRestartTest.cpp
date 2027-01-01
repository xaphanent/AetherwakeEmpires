#include "Tests/SRLoadoutRestartTest.h"

#include "AetherwakeEmpires.h"
#include "Game/SRPlayerController.h"
#include "GameFramework/PlayerController.h"
#include "HAL/PlatformMisc.h"
#include "Loadout/SRCustomizationRuntime.h"
#include "Loadout/SRLoadoutDataAsset.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Player/SRMarineCharacter.h"
#include "Player/SRMarineProfile.h"
#include "Player/SRMetaProgression.h"
#include "SRTunables.h"
#include "Weapons/SRWeaponBase.h"
#include "Weapons/SRWeaponInventoryComponent.h"

namespace
{
	const TCHAR* const SavedOutfitId = TEXT("marine_armor_heavy");
	const TCHAR* const SavedPaletteId = TEXT("AzureVanguard");
	const TCHAR* const SavedWeaponId = TEXT("scout_carbine");
	const TCHAR* const DefaultWeaponId = TEXT("standard_assault_rifle");

	int32 FindHeavyPresetIndex()
	{
		for (int32 Index = 0; Index < USRTunables::GetPresetCount(); ++Index)
		{
			if (USRTunables::GetPreset(Index).ArmorTier == ESRArmorTier::Heavy)
			{
				return Index;
			}
		}
		return INDEX_NONE;
	}
}

ASRLoadoutRestartTest::ASRLoadoutRestartTest()
{
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.TickInterval = 0.0f;
}

void ASRLoadoutRestartTest::BeginPlay()
{
	Super::BeginPlay();
	bPrepareMode = FParse::Param(FCommandLine::Get(), TEXT("SRLoadoutRestartPrepare"));
	bCheckMode = FParse::Param(FCommandLine::Get(), TEXT("SRLoadoutRestartCheck"));
	ReportFileName = bPrepareMode ? TEXT("LoadoutRestartPrepareReport.txt") : TEXT("LoadoutRestartReport.txt");
}

void ASRLoadoutRestartTest::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	if (bFinished)
	{
		return;
	}
	Elapsed += DeltaSeconds;
	if (bPrepareMode)
	{
		if (Elapsed >= 0.25f)
		{
			RunPrepare();
		}
		return;
	}
	if (!bCheckMode || Elapsed < 0.25f)
	{
		return;
	}
	UWorld* World = GetWorld();
	APlayerController* PC = World ? World->GetFirstPlayerController() : nullptr;
	ASRPlayerController* SRPC = Cast<ASRPlayerController>(PC);
	ASRMarineCharacter* Marine = PC ? Cast<ASRMarineCharacter>(PC->GetPawn()) : nullptr;
	if (SRPC && Marine && SRPC->IsLoadoutScreenOpen())
	{
		RunChecks(SRPC, Marine);
		return;
	}
	if (Elapsed > 15.0f)
	{
		Check(false, TEXT("pre-deploy screen opens after restart"),
			FString::Printf(TEXT("pc=%s marine=%s loadoutOpen=%d after %.1f s"),
				PC ? *PC->GetName() : TEXT("none"), Marine ? *Marine->GetName() : TEXT("none"),
				SRPC && SRPC->IsLoadoutScreenOpen() ? 1 : 0, Elapsed));
		Finish();
	}
}

void ASRLoadoutRestartTest::RunPrepare()
{
	FSRMarineProfileStore& Store = FSRMarineProfileStore::Get();
	Store.ResetForTest(true);
	const int32 PresetCount = USRTunables::GetPresetCount();
	const int32 DefaultPreset = FMath::Clamp(USRTunables::Get().DefaultLoadoutPreset, 0, FMath::Max(0, PresetCount - 1));
	const int32 SavedPreset = FindHeavyPresetIndex();
	const bool bCurrency = Store.AddCurrency(200);
	const FSRQuartermasterItem* PaletteItem = SRMetaProgression::FindQuartermasterItem(TEXT("AzureVanguard"));
	const FSRQuartermasterItem* WeaponItem = SRMetaProgression::FindQuartermasterItem(TEXT("scout_carbine"));
	const bool bPaletteUnlocked = PaletteItem && Store.PurchaseUnlock(PaletteItem->UnlockId, PaletteItem->Cost);
	const bool bWeaponUnlocked = WeaponItem && Store.PurchaseUnlock(WeaponItem->UnlockId, WeaponItem->Cost);
	const bool bLoadoutSaved = SavedPreset != INDEX_NONE && SavedPreset != DefaultPreset
		&& Store.SetLoadout(SavedPreset, SavedOutfitId, SavedPaletteId, SavedWeaponId);
	Store.ReloadForTest();
	const FSRMarineProfile& Saved = Store.GetProfile();
	const bool bPersisted = bCurrency && bPaletteUnlocked && bWeaponUnlocked && bLoadoutSaved
		&& FPaths::FileExists(Store.GetSavePath())
		&& Saved.LoadoutPreset == SavedPreset
		&& Saved.OutfitId == FName(SavedOutfitId)
		&& Saved.PaletteId == FName(SavedPaletteId)
		&& Saved.WeaponId == FName(SavedWeaponId)
		&& Saved.Unlocks.Contains(SRMetaProgression::MakePaletteUnlockId(SavedPaletteId))
		&& Saved.Unlocks.Contains(SRMetaProgression::MakeWeaponUnlockId(SavedWeaponId));
	Check(bPersisted, TEXT("restart test saves a non-default Marine loadout"),
		FString::Printf(TEXT("preset=%d defaultPreset=%d outfit=%s palette=%s weapon=%s currency=%d file=%d"),
			Saved.LoadoutPreset, DefaultPreset, *Saved.OutfitId.ToString(), *Saved.PaletteId.ToString(),
			*Saved.WeaponId.ToString(), Saved.Currency, FPaths::FileExists(Store.GetSavePath()) ? 1 : 0));
	UE_LOG(LogAetherwakeEmpires, Warning,
		TEXT("[LoadoutRestart] prepare preset=%d outfit=%s palette=%s weapon=%s saved=%d"),
		Saved.LoadoutPreset, *Saved.OutfitId.ToString(), *Saved.PaletteId.ToString(), *Saved.WeaponId.ToString(), bPersisted ? 1 : 0);
	Finish();
}

void ASRLoadoutRestartTest::RunChecks(APlayerController* PC, ASRMarineCharacter* Marine)
{
	ASRPlayerController* SRPC = Cast<ASRPlayerController>(PC);
	const int32 PresetCount = USRTunables::GetPresetCount();
	const int32 DefaultPreset = FMath::Clamp(USRTunables::Get().DefaultLoadoutPreset, 0, FMath::Max(0, PresetCount - 1));
	const int32 SavedPreset = FindHeavyPresetIndex();
	const FName SavedOutfit(SavedOutfitId);
	const FName SavedPalette(SavedPaletteId);
	const FName SavedWeapon(SavedWeaponId);
	const FSRLoadoutPreset& DefaultLoadout = USRTunables::GetPreset(DefaultPreset);
	const FName DefaultOutfit = USRLoadoutDataAsset::GetOutfitId(DefaultLoadout.ArmorTier);
	FName DefaultPalette = USRCustomizationLibrary::GetStarterPaletteId();
	if (DefaultPalette.IsNone())
	{
		DefaultPalette = TEXT("StandardIssue");
	}
	const FName DefaultWeapon(DefaultWeaponId);

	const FSRMarineProfile& SavedProfile = FSRMarineProfileStore::Get().GetProfile();
	const ASRWeaponBase* Weapon = Marine ? Marine->GetEquippedWeapon() : nullptr;
	const USRWeaponInventoryComponent* Inventory = Marine ? Marine->GetWeaponInventory() : nullptr;
	const FName EquippedWeaponId = Weapon && Weapon->IsCatalogWeapon() ? Weapon->GetCatalogWeaponId() : NAME_None;

	Check(SRPC && SRPC->IsLoadoutScreenOpen(), TEXT("pre-deploy screen opens after restart"),
		FString::Printf(TEXT("map=%s pc=%s loadoutOpen=%d"), *UWorld::RemovePIEPrefix(GetWorld()->GetMapName()),
			PC ? *PC->GetName() : TEXT("none"), SRPC && SRPC->IsLoadoutScreenOpen() ? 1 : 0));

	const bool bProfileSaved = SavedProfile.LoadoutPreset == SavedPreset
		&& SavedProfile.OutfitId == SavedOutfit
		&& SavedProfile.PaletteId == SavedPalette
		&& SavedProfile.WeaponId == SavedWeapon;
	const bool bMarineRestored = SavedPreset != INDEX_NONE && bProfileSaved
		&& Marine && Marine->GetArmorTier() == ESRArmorTier::Heavy
		&& Marine->GetLoadoutOutfitId() == SavedOutfit
		&& Marine->GetLoadoutPaletteId() == SavedPalette
		&& EquippedWeaponId == SavedWeapon
		&& Inventory && Inventory->OwnsWeapon(SavedWeapon);
	Check(bMarineRestored, TEXT("Marine restores saved loadout after restart"),
		FString::Printf(TEXT("armor=%d outfit=%s palette=%s weapon=%s owned=%d savedPreset=%d savedWeapon=%s"),
			Marine ? static_cast<int32>(Marine->GetArmorTier()) : -1,
			Marine ? *Marine->GetLoadoutOutfitId().ToString() : TEXT("none"),
			Marine ? *Marine->GetLoadoutPaletteId().ToString() : TEXT("none"),
			*EquippedWeaponId.ToString(), Inventory && Inventory->OwnsWeapon(SavedWeapon) ? 1 : 0,
			SavedProfile.LoadoutPreset, *SavedProfile.WeaponId.ToString()));

	const bool bPendingSaved = SRPC
		&& SRPC->GetPendingLoadoutPreset() == SavedPreset
		&& SRPC->GetPendingLoadoutOutfit() == SavedOutfit
		&& SRPC->GetPendingLoadoutPalette() == SavedPalette
		&& SRPC->GetPendingLoadoutWeapon() == SavedWeapon;
	Check(bPendingSaved, TEXT("pre-deploy screen starts from saved loadout"),
		FString::Printf(TEXT("preset=%d expectedPreset=%d outfit=%s expectedOutfit=%s palette=%s expectedPalette=%s weapon=%s expectedWeapon=%s"),
			SRPC ? SRPC->GetPendingLoadoutPreset() : -1, SavedPreset,
			SRPC ? *SRPC->GetPendingLoadoutOutfit().ToString() : TEXT("none"), *SavedOutfit.ToString(),
			SRPC ? *SRPC->GetPendingLoadoutPalette().ToString() : TEXT("none"), *SavedPalette.ToString(),
			SRPC ? *SRPC->GetPendingLoadoutWeapon().ToString() : TEXT("none"), *SavedWeapon.ToString()));

	const bool bPendingIsNotDefault = SRPC
		&& SavedPreset != DefaultPreset && SavedOutfit != DefaultOutfit
		&& SavedPalette != DefaultPalette && SavedWeapon != DefaultWeapon
		&& SRPC->GetPendingLoadoutPreset() != DefaultPreset
		&& SRPC->GetPendingLoadoutOutfit() != DefaultOutfit
		&& SRPC->GetPendingLoadoutPalette() != DefaultPalette
		&& SRPC->GetPendingLoadoutWeapon() != DefaultWeapon;
	Check(bPendingIsNotDefault, TEXT("pre-deploy screen is not reset to default loadout"),
		FString::Printf(TEXT("default preset=%d outfit=%s palette=%s weapon=%s; saved preset=%d outfit=%s palette=%s weapon=%s"),
			DefaultPreset, *DefaultOutfit.ToString(), *DefaultPalette.ToString(), *DefaultWeapon.ToString(),
			SavedPreset, *SavedOutfit.ToString(), *SavedPalette.ToString(), *SavedWeapon.ToString()));
	Finish();
}

void ASRLoadoutRestartTest::Check(bool bCondition, const FString& Step, const FString& Detail)
{
	if (bCondition)
	{
		++Checks;
		Results.Add(FString::Printf(TEXT("PASS: %s (%s)"), *Step, *Detail));
		UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[LoadoutRestart] PASS: %s (%s)"), *Step, *Detail);
	}
	else
	{
		++Failures;
		Results.Add(FString::Printf(TEXT("FAIL: %s (%s)"), *Step, *Detail));
		UE_LOG(LogAetherwakeEmpires, Error, TEXT("[LoadoutRestart] FAIL: %s (%s)"), *Step, *Detail);
	}
}

void ASRLoadoutRestartTest::Finish()
{
	if (bFinished)
	{
		return;
	}
	bFinished = true;
	Results.Add(TEXT(""));
	Results.Add(FString::Printf(TEXT("RESULT: %s (%d checks, %d failed)"),
		Failures == 0 ? TEXT("PASS") : TEXT("FAIL"), Checks, Failures));
	const FString ReportPath = FPaths::ProjectSavedDir() / ReportFileName;
	FFileHelper::SaveStringArrayToFile(Results, *ReportPath);
	UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[LoadoutRestart] RESULT: %s (%d checks, %d failed)"),
		Failures == 0 ? TEXT("PASS") : TEXT("FAIL"), Checks, Failures);
	FPlatformMisc::RequestExit(false);
}
