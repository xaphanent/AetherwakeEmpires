#include "Tests/SRWeaponSystemTest.h"

#include "AI/SRDifficulty.h"
#include "AI/SREnemyCharacter.h"
#include "AetherwakeEmpires.h"
#include "Engine/DamageEvents.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Game/SRShootTarget.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerController.h"
#include "InputCoreTypes.h"
#include "Kismet/GameplayStatics.h"
#include "Kismet/KismetSystemLibrary.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Player/SRMarineCharacter.h"
#include "Tests/SRHeavyPistolClearance.h"
#include "Tests/SRTestInput.h"
#include "Weapons/SRWeaponAnimComponent.h"
#include "Weapons/SRWeaponAudioComponent.h"
#include "Weapons/SRWeaponBase.h"
#include "Weapons/SRWeaponCatalog.h"
#include "Weapons/SRWeaponInventoryComponent.h"

namespace
{
	struct FPistolIdleArmorTier
	{
		const TCHAR* OutfitId;
		const TCHAR* Label;
		const TCHAR* MeshToken;
	};

	const FPistolIdleArmorTier GPistolIdleArmorTiers[] = {
		{ TEXT("marine_armor_light"), TEXT("Light"), TEXT("SK_Chr_Marine_Light") },
		{ TEXT("marine_armor_medium"), TEXT("Medium"), TEXT("SK_Chr_Marine_Medium") },
		{ TEXT("marine_armor_heavy"), TEXT("Heavy"), TEXT("SK_Chr_Marine_Heavy") },
	};
}

ASRWeaponSystemTest::ASRWeaponSystemTest()
{
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.TickInterval = 0.0f;
}

APlayerController* ASRWeaponSystemTest::GetPC() const
{
	return UGameplayStatics::GetPlayerController(this, 0);
}

float ASRWeaponSystemTest::LowestTargetHealth() const
{
	float Lowest = -1.0f;
	if (const UWorld* World = GetWorld())
	{
		for (TActorIterator<ASRShootTarget> It(const_cast<UWorld*>(World)); It; ++It)
		{
			const float Health = It->GetHealth();
			Lowest = Lowest < 0.0f ? Health : FMath::Min(Lowest, Health);
		}
	}
	return Lowest;
}

void ASRWeaponSystemTest::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	if (bFinished)
	{
		return;
	}
	TotalTime += DeltaSeconds;
	PhaseTime += DeltaSeconds;
	if (TotalTime > 30.0f)
	{
		Check(false, TEXT("weapon system test timeout"), TEXT("checks did not finish in 30 s"));
		Finish();
		return;
	}

	if (!Marine.IsValid())
	{
		Marine = Cast<ASRMarineCharacter>(UGameplayStatics::GetPlayerCharacter(this, 0));
		if (!Marine.IsValid() || !Marine->GetEquippedWeapon() || !Marine->GetWeaponInventory())
		{
			return;
		}
	}

	switch (Phase)
	{
	case EPhase::WaitForPawn:
	{
		RunStaticChecks();
		if (bFinished)
		{
			break;
		}

		APlayerController* PC = GetPC();
		if (PC)
		{
			PC->SetControlRotation(FRotator(-3.0f, 180.0f, 0.0f));
		}
		if (UCharacterMovementComponent* Move = Marine->GetCharacterMovement())
		{
			Move->StopMovementImmediately();
			Move->SetMovementMode(MOVE_Walking);
		}
		Marine->SetActorLocation(FVector(-800.0f, 0.0f, 100.0f), false);
		Marine->SetActorRotation(FRotator(0.0f, 180.0f, 0.0f));

		Check(Marine->EquipWeaponById(TEXT("tactical_auto_shotgun")), TEXT("equip auto shotgun for firing test"),
			TEXT("catalog weapon spawn"));
		TestWeapon = Marine->GetEquippedWeapon();
		if (!TestWeapon.IsValid())
		{
			Finish();
			break;
		}
		TestWeapon->SetEquippedParts(TArray<FSRPartInstance>());
		ShotResolvedCount = 0;
		TestWeapon->OnShotResolved.AddLambda([this](float, float, float, bool, const FHitResult&)
		{
			++ShotResolvedCount;
		});
		FireCountBefore = TestWeapon->GetWeaponAudio() ? TestWeapon->GetWeaponAudio()->GetFireCount() : 0;
		TargetHealthBeforeShotgun = LowestTargetHealth();
		const FRotator Aim(-3.0f, 180.0f, 0.0f);
		TestWeapon->StartFire(&Aim, true);
		BeginPhase(EPhase::ShotgunFire, 0.12f);
		break;
	}

	case EPhase::ShotgunFire:
	{
		if (PhaseTime < PhaseDuration)
		{
			break;
		}
		if (TestWeapon.IsValid())
		{
			TestWeapon->StopFire();
			const int32 Fired = TestWeapon->GetMagazineSize() - TestWeapon->GetCurrentAmmo();
			const int32 NewFireSounds = (TestWeapon->GetWeaponAudio() ? TestWeapon->GetWeaponAudio()->GetFireCount() : 0) - FireCountBefore;
			const float TargetAfter = LowestTargetHealth();
			Check(Fired == 1, TEXT("shotgun trigger consumes one shell"), FString::Printf(TEXT("fired %d shell(s)"), Fired));
			Check(ShotResolvedCount == 8, TEXT("shotgun fires 8 pellets per shell"),
				FString::Printf(TEXT("%d pellet traces resolved"), ShotResolvedCount));
			Check(NewFireSounds == 1, TEXT("shotgun fire plays one sound event"),
				FString::Printf(TEXT("%d fire sounds"), NewFireSounds));
			Check(TargetHealthBeforeShotgun < 0.0f || TargetAfter < TargetHealthBeforeShotgun,
				TEXT("shotgun pellets damage a target board"),
				FString::Printf(TEXT("board health %.0f -> %.0f"), TargetHealthBeforeShotgun, TargetAfter));
			Check(TestWeapon->GetWeaponAnim() && TestWeapon->GetWeaponAnim()->GetPoseUpdateCount() > 0,
				TEXT("held weapon animation component ticks"),
				TestWeapon->GetWeaponAnim() ? FString::Printf(TEXT("%d pose updates, pose %s"),
					TestWeapon->GetWeaponAnim()->GetPoseUpdateCount(), *TestWeapon->GetWeaponAnim()->GetCurrentPoseName()) : TEXT("missing"));
		}

		Check(Marine->EquipWeaponById(TEXT("service_mag_pistol")), TEXT("equip semi-auto pistol for trigger test"),
			TEXT("catalog weapon spawn"));
		TestWeapon = Marine->GetEquippedWeapon();
		if (!TestWeapon.IsValid())
		{
			Finish();
			break;
		}
		TestWeapon->SetEquippedParts(TArray<FSRPartInstance>());
		ShotResolvedCount = 0;
		TestWeapon->OnShotResolved.AddLambda([this](float, float, float, bool, const FHitResult&)
		{
			++ShotResolvedCount;
		});
		FireCountBefore = TestWeapon->GetWeaponAudio() ? TestWeapon->GetWeaponAudio()->GetFireCount() : 0;
		const FRotator Aim(-3.0f, 180.0f, 0.0f);
		TestWeapon->StartFire(&Aim, true);
		BeginPhase(EPhase::PistolFire, 0.42f);
		break;
	}

	case EPhase::PistolFire:
	{
		if (PhaseTime < PhaseDuration)
		{
			break;
		}
		if (TestWeapon.IsValid())
		{
			TestWeapon->StopFire();
			const int32 Fired = TestWeapon->GetMagazineSize() - TestWeapon->GetCurrentAmmo();
			const int32 NewFireSounds = (TestWeapon->GetWeaponAudio() ? TestWeapon->GetWeaponAudio()->GetFireCount() : 0) - FireCountBefore;
			Check(Fired == 1, TEXT("semi-auto trigger fires one round when held"),
				FString::Printf(TEXT("fired %d round(s) over %.2f s"), Fired, PhaseDuration));
			Check(ShotResolvedCount == 1, TEXT("semi-auto resolves one shot"),
				FString::Printf(TEXT("%d shot traces"), ShotResolvedCount));
			Check(NewFireSounds == 1, TEXT("pistol fire sound hooked once"),
				FString::Printf(TEXT("%d fire sounds"), NewFireSounds));

			ReloadStartBefore = TestWeapon->GetWeaponAudio() ? TestWeapon->GetWeaponAudio()->GetReloadStartCount() : 0;
			ReloadEndBefore = TestWeapon->GetWeaponAudio() ? TestWeapon->GetWeaponAudio()->GetReloadEndCount() : 0;
			bSawReloadingPose = false;
			TestWeapon->StartReloadAuthority(0.18f);
			BeginPhase(EPhase::ReloadWait, 0.34f);
		}
		else
		{
			Finish();
		}
		break;
	}

	case EPhase::ReloadWait:
	{
		if (TestWeapon.IsValid() && TestWeapon->IsReloading()
			&& TestWeapon->GetWeaponAnim()
			&& TestWeapon->GetWeaponAnim()->GetCurrentPose() == ESRWeaponHeldPose::Reloading)
		{
			bSawReloadingPose = true;
		}
		if (PhaseTime < PhaseDuration)
		{
			break;
		}
		if (TestWeapon.IsValid())
		{
			const int32 NewStarts = (TestWeapon->GetWeaponAudio() ? TestWeapon->GetWeaponAudio()->GetReloadStartCount() : 0) - ReloadStartBefore;
			const int32 NewEnds = (TestWeapon->GetWeaponAudio() ? TestWeapon->GetWeaponAudio()->GetReloadEndCount() : 0) - ReloadEndBefore;
			Check(TestWeapon->GetCurrentAmmo() == TestWeapon->GetMagazineSize(), TEXT("reload refills the magazine"),
				FString::Printf(TEXT("%d / %d"), TestWeapon->GetCurrentAmmo(), TestWeapon->GetMagazineSize()));
			Check(NewStarts == 1 && NewEnds == 1, TEXT("reload start and end sound events fire"),
				FString::Printf(TEXT("%d start, %d end"), NewStarts, NewEnds));
			Check(TestWeapon->GetWeaponAudio() && TestWeapon->GetWeaponAudio()->GetLastGeneratedSampleCount() > 0,
				TEXT("procedural audio generated PCM samples"),
				TestWeapon->GetWeaponAudio() ? FString::Printf(TEXT("%d samples, last %s"),
					TestWeapon->GetWeaponAudio()->GetLastGeneratedSampleCount(),
					*TestWeapon->GetWeaponAudio()->GetLastEventName()) : TEXT("missing audio"));
			Check(bSawReloadingPose, TEXT("held weapon enters the reloading pose"), TEXT("observed during reload"));
		}
		if (USkeletalMeshComponent* CharacterMesh = Marine->GetMesh())
		{
			CharacterMesh->VisibilityBasedAnimTickOption = EVisibilityBasedAnimTickOption::AlwaysTickPoseAndRefreshBones;
			CharacterMesh->bEnableUpdateRateOptimizations = false;
		}
		PistolTierIndex = 0;
		Marine->ApplyLoadoutOutfit(FName(GPistolIdleArmorTiers[PistolTierIndex].OutfitId));
		Marine->EquipWeaponById(TEXT("service_mag_pistol"));
		BeginPhase(EPhase::PistolIdle, 1.0f);
		break;
	}

	case EPhase::PistolIdle:
	{
		if (PhaseTime < PhaseDuration)
		{
			break;
		}
		const FPistolIdleArmorTier& Tier = GPistolIdleArmorTiers[PistolTierIndex];
		const ASRWeaponBase* Weapon = Marine->GetEquippedWeapon();
		USkeletalMeshComponent* Mesh = Marine->GetMesh();
		const USkeletalMesh* MeshAsset = Mesh ? Mesh->GetSkeletalMeshAsset() : nullptr;
		const SRHeavyPistolGap::FClearance Clearance = SRHeavyPistolGap::Measure(Weapon, Mesh, Marine.Get());
		USRWeaponAnimComponent* Anim = Weapon ? Weapon->GetWeaponAnim() : nullptr;
		const bool bTierMesh = MeshAsset && MeshAsset->GetName().Contains(Tier.MeshToken);
		const bool bIdle = Anim && Anim->GetCurrentPose() == ESRWeaponHeldPose::Idle;
		const FString PoseDetail = FString::Printf(TEXT("mesh=%s pose=%s "),
			MeshAsset ? *MeshAsset->GetName() : TEXT("none"),
			Anim ? *Anim->GetCurrentPoseName() : TEXT("none"));
		Check(bTierMesh && bIdle && SRHeavyPistolGap::bPistolClearanceOk(Clearance),
			FString::Printf(TEXT("%s pistol right hand and pistol clear the chest armor at idle"), Tier.Label),
			PoseDetail + SRHeavyPistolGap::ClearanceDetail(Clearance));
		Check(bTierMesh && bIdle && SRHeavyPistolGap::bPistolBoxOverlapOk(Clearance),
			FString::Printf(TEXT("%s pistol idle weapon box does not overlap chest or shoulder armor"), Tier.Label),
			PoseDetail + SRHeavyPistolGap::BoxOverlapDetail(Clearance));
		Check(bTierMesh && bIdle && SRHeavyPistolGap::bHandBoxOverlapOk(Clearance),
			FString::Printf(TEXT("%s pistol idle right hand stays clear of chest and shoulder armor"), Tier.Label),
			PoseDetail + SRHeavyPistolGap::HandBoxOverlapDetail(Clearance));
		if (PistolTierIndex + 1 < static_cast<int32>(UE_ARRAY_COUNT(GPistolIdleArmorTiers)))
		{
			++PistolTierIndex;
			Marine->ApplyLoadoutOutfit(FName(GPistolIdleArmorTiers[PistolTierIndex].OutfitId));
			Marine->EquipWeaponById(TEXT("service_mag_pistol"));
			BeginPhase(EPhase::PistolIdle, 1.0f);
		}
		else
		{
			Finish();
		}
		break;
	}

	case EPhase::Finished:
	default:
		break;
	}
}

void ASRWeaponSystemTest::RunStaticChecks()
{
	USRWeaponInventoryComponent* Inventory = Marine->GetWeaponInventory();
	UWorld* World = GetWorld();

	// ----- Catalog coverage -----
	const TArray<FSRWeaponDefinition>& Weapons = SRWeaponCatalog::GetWeapons();
	const TArray<FSRPartDefinition>& Parts = SRWeaponCatalog::GetParts();
	Check(Weapons.Num() == 12, TEXT("catalog has 12 weapons"), FString::Printf(TEXT("%d weapons"), Weapons.Num()));
	Check(Parts.Num() == 18, TEXT("catalog has 18 modular parts"), FString::Printf(TEXT("%d parts"), Parts.Num()));

	// ----- Inventory starter kit -----
	const TArray<FName> StarterWeapons = {
		TEXT("viper_compact"),
		TEXT("service_mag_pistol"),
		TEXT("crusher_magnum"),
		TEXT("standard_assault_rifle"),
		TEXT("breach_shotgun")
	};
	bool bStarterOwned = Inventory && Inventory->GetOwnedWeaponIds().Num() == StarterWeapons.Num();
	if (Inventory)
	{
		for (const FName& WeaponId : StarterWeapons)
		{
			bStarterOwned &= Inventory->OwnsWeapon(WeaponId);
		}
	}
	Check(bStarterOwned, TEXT("inventory starts with 5 unlocked weapons"),
		Inventory ? FString::Printf(TEXT("%d owned"), Inventory->GetOwnedWeaponIds().Num()) : TEXT("no inventory"));
	Check(Inventory && Inventory->GetPartCount() >= 6 && Inventory->GetAlloy() >= 30,
		TEXT("starter kit grants parts and alloy"),
		Inventory ? FString::Printf(TEXT("%d parts, %d alloy"), Inventory->GetPartCount(), Inventory->GetAlloy()) : TEXT("no inventory"));
	if (!Inventory)
	{
		return;
	}
	// Catalog coverage, firing and animation checks need every weapon equippable.
	// Unlock the rest here so they do not depend on the smaller starter loadout.
	for (const FSRWeaponDefinition& Def : Weapons)
	{
		if (!Inventory->OwnsWeapon(Def.WeaponId))
		{
			Inventory->AddOwnedWeapon(Def.WeaponId);
		}
	}

	int32 SlotCounts[SRWeaponCatalog::NumModSlots] = {0};
	bool bAllPartsUseful = Parts.Num() > 0;
	for (const FSRPartDefinition& Part : Parts)
	{
		const int32 SlotIdx = SRWeaponCatalog::SlotIndex(Part.Slot);
		if (SlotIdx >= 0 && SlotIdx < SRWeaponCatalog::NumModSlots)
		{
			++SlotCounts[SlotIdx];
		}
		const FSRPartModifiers& M = Part.Modifiers;
		const bool bHasEffect = !FMath::IsNearlyZero(M.DamagePercent) || !FMath::IsNearlyZero(M.RangePercent)
			|| !FMath::IsNearlyZero(M.AccuracyPercent) || !FMath::IsNearlyZero(M.RecoilControlPercent)
			|| !FMath::IsNearlyZero(M.AdsSpeedPercent) || !FMath::IsNearlyZero(M.MagazinePercent)
			|| !FMath::IsNearlyZero(M.ReloadSpeedPercent) || !FMath::IsNearlyZero(M.FireRatePercent)
			|| !FMath::IsNearlyZero(M.NoiseMeters) || !FMath::IsNearlyZero(M.ArmorPenetrationPercent)
			|| !FMath::IsNearlyZero(M.ConsecutiveBonusChance);
		bAllPartsUseful &= bHasEffect;
	}
	bool bThreePerSlot = true;
	for (int32 i = 0; i < SRWeaponCatalog::NumModSlots; ++i)
	{
		bThreePerSlot &= SlotCounts[i] == 3;
	}
	Check(bThreePerSlot, TEXT("every mod slot has 3 part variants"),
		FString::Printf(TEXT("counts %d/%d/%d/%d/%d/%d"), SlotCounts[0], SlotCounts[1], SlotCounts[2], SlotCounts[3], SlotCounts[4], SlotCounts[5]));
	Check(bAllPartsUseful, TEXT("every part changes at least one real stat"), TEXT("checked all modifiers"));

	struct FWeaponExpected
	{
		const TCHAR* Id;
		float Damage;
		float Rpm;
		int32 Mag;
		float Accuracy;
		float NoiseMeters;
		float Reload;
		int32 Pellets;
		bool bAutomatic;
	};
	const FWeaponExpected Expected[] = {
		{TEXT("viper_compact"), 18.0f, 720.0f, 20, 0.85f, 25.0f, 1.2f, 1, false},
		{TEXT("service_mag_pistol"), 28.0f, 480.0f, 15, 0.90f, 35.0f, 1.4f, 1, false},
		{TEXT("crusher_magnum"), 55.0f, 180.0f, 8, 0.88f, 50.0f, 2.1f, 1, false},
		{TEXT("scout_carbine"), 22.0f, 850.0f, 40, 0.78f, 40.0f, 1.8f, 1, true},
		{TEXT("standard_assault_rifle"), 32.0f, 600.0f, 30, 0.82f, 55.0f, 2.2f, 1, true},
		{TEXT("heavy_assault_cannon"), 65.0f, 280.0f, 20, 0.75f, 75.0f, 3.0f, 1, true},
		{TEXT("tactical_auto_shotgun"), 12.0f, 280.0f, 8, 0.65f, 45.0f, 2.5f, 8, true},
		{TEXT("breach_shotgun"), 18.0f, 120.0f, 6, 0.60f, 60.0f, 3.2f, 8, false},
		{TEXT("devastator_shotgun"), 28.0f, 60.0f, 4, 0.55f, 85.0f, 4.0f, 8, false},
		{TEXT("marksman_carbine"), 45.0f, 360.0f, 15, 0.95f, 50.0f, 2.0f, 1, false},
		{TEXT("bolt_action_sniper"), 85.0f, 60.0f, 8, 0.98f, 70.0f, 2.8f, 1, false},
		{TEXT("anti_materiel_rifle"), 150.0f, 30.0f, 5, 0.96f, 100.0f, 4.5f, 1, false}
	};
	int32 BaseMatchCount = 0;
	for (const FWeaponExpected& E : Expected)
	{
		const FSRWeaponDefinition* Def = SRWeaponCatalog::FindWeapon(E.Id);
		if (!Def)
		{
			continue;
		}
		const FSRWeaponStats S = SRWeaponCatalog::MakeBaseStats(*Def);
		if (FMath::IsNearlyEqual(Def->Damage, E.Damage) && FMath::IsNearlyEqual(Def->RoundsPerMinute, E.Rpm)
			&& Def->MagazineSize == E.Mag && FMath::IsNearlyEqual(Def->Accuracy, E.Accuracy)
			&& FMath::IsNearlyEqual(Def->NoiseMeters, E.NoiseMeters) && FMath::IsNearlyEqual(Def->ReloadTime, E.Reload)
			&& Def->Pellets == E.Pellets && Def->bAutomatic == E.bAutomatic
			&& FMath::IsNearlyEqual(S.Damage, E.Damage) && S.MagazineSize == E.Mag
			&& FMath::IsNearlyEqual(S.Range, Def->RangeCm) && S.SpreadDegrees > 0.05f)
		{
			++BaseMatchCount;
		}
	}
	Check(BaseMatchCount == 12, TEXT("all 12 weapon base stat rows match the design"),
		FString::Printf(TEXT("%d / 12 rows matched"), BaseMatchCount));

	// ----- Armor handling penalty -----
	const FSRHandlingPenalty SameTier = SRWeaponCatalog::GetHandlingPenalty(ESRArmorTier::Medium, ESRArmorTier::Medium);
	const FSRHandlingPenalty OneAbove = SRWeaponCatalog::GetHandlingPenalty(ESRArmorTier::Light, ESRArmorTier::Medium);
	const FSRHandlingPenalty TwoAbove = SRWeaponCatalog::GetHandlingPenalty(ESRArmorTier::Light, ESRArmorTier::Heavy);
	Check(SameTier.TierSteps == 0 && FMath::IsNearlyEqual(SameTier.AdsTimeMultiplier, 1.0f)
		&& FMath::IsNearlyEqual(SameTier.RecoilMultiplier, 1.0f) && FMath::IsNearlyEqual(SameTier.AimMoveSpeedScale, 1.0f),
		TEXT("same-tier weapon has no handling penalty"), TEXT("1.0 ADS, recoil and aim move"));
	Check(OneAbove.TierSteps == 1 && FMath::IsNearlyEqual(OneAbove.AdsTimeMultiplier, 1.4f)
		&& FMath::IsNearlyEqual(OneAbove.RecoilMultiplier, 1.35f) && FMath::IsNearlyEqual(OneAbove.AimMoveSpeedScale, 0.8f),
		TEXT("one tier above: ADS +40%, recoil +35%, aim move -20%"),
		FString::Printf(TEXT("ADS x%.2f, recoil x%.2f, aim move x%.2f, spread x%.2f"),
			OneAbove.AdsTimeMultiplier, OneAbove.RecoilMultiplier, OneAbove.AimMoveSpeedScale, OneAbove.SpreadMultiplier));
	Check(TwoAbove.TierSteps == 2 && FMath::IsNearlyEqual(TwoAbove.AdsTimeMultiplier, 1.9f)
		&& FMath::IsNearlyEqual(TwoAbove.AimMoveSpeedScale, 0.5f) && TwoAbove.SpreadMultiplier >= 2.0f,
		TEXT("two tiers above: ADS +90% and severe sway"),
		FString::Printf(TEXT("ADS x%.2f, spread x%.2f, aim move x%.2f"),
			TwoAbove.AdsTimeMultiplier, TwoAbove.SpreadMultiplier, TwoAbove.AimMoveSpeedScale));

	Check(Marine->EquipWeaponById(TEXT("heavy_assault_cannon")), TEXT("equip heavy cannon on medium armor"),
		TEXT("cross-class handling check"));
	if (ASRWeaponBase* Heavy = Marine->GetEquippedWeapon())
	{
		const FSRHandlingPenalty Penalty = Heavy->GetHandlingPenalty();
		const bool bScaled = Penalty.TierSteps == 1
			&& FMath::IsNearlyEqual(Heavy->GetAdsSpeedScale(), Heavy->GetStats().AdsSpeedScale / 1.4f, 0.001f)
			&& FMath::IsNearlyEqual(Heavy->GetRecoilMultiplier(), Heavy->GetStats().RecoilScale * 1.35f, 0.001f)
			&& FMath::IsNearlyEqual(Heavy->GetAimMoveSpeedScale(), 0.8f, 0.001f);
		Check(bScaled, TEXT("equipped catalog weapon applies armor handling penalty"),
			FString::Printf(TEXT("tier steps %d, ADS scale %.3f, recoil x%.2f, aim move x%.2f"),
				Penalty.TierSteps, Heavy->GetAdsSpeedScale(), Heavy->GetRecoilMultiplier(), Heavy->GetAimMoveSpeedScale()));
	}

	// Rarity scrap and upgrade tables.
	Check(SRWeaponCatalog::GetScrapYield(ESRPartRarity::Common) == 5
		&& SRWeaponCatalog::GetScrapYield(ESRPartRarity::Uncommon) == 12
		&& SRWeaponCatalog::GetScrapYield(ESRPartRarity::Rare) == 25
		&& SRWeaponCatalog::GetScrapYield(ESRPartRarity::Epic) == 50
		&& SRWeaponCatalog::GetScrapYield(ESRPartRarity::Legendary) == 100,
		TEXT("rarity scrap yields are 5/12/25/50/100"), TEXT("checked all five rarities"));
	Check(SRWeaponCatalog::GetUpgradeCost(1) == 20 && SRWeaponCatalog::GetUpgradeCost(2) == 40
		&& SRWeaponCatalog::GetUpgradeCost(3) == 70 && SRWeaponCatalog::GetUpgradeCost(4) == 110
		&& SRWeaponCatalog::GetUpgradeCost(5) == 160,
		TEXT("upgrade costs are 20/40/70/110/160"), TEXT("checked all five levels"));

	auto AddAndFindSerial = [Inventory](const TCHAR* PartId) -> int32
	{
		FSRPartInstance Part;
		Part.PartId = FName(PartId);
		if (!Inventory->AddPart(Part))
		{
			return 0;
		}
		for (int32 i = Inventory->GetParts().Num() - 1; i >= 0; --i)
		{
			if (Inventory->GetParts()[i].PartId == FName(PartId))
			{
				return Inventory->GetParts()[i].Serial;
			}
		}
		return 0;
	};
	auto UnequipAll = [Inventory](ASRWeaponBase* Weapon)
	{
		if (!Weapon)
		{
			return;
		}
		for (int32 SlotIdx = 0; SlotIdx < SRWeaponCatalog::NumModSlots; ++SlotIdx)
		{
			Inventory->UnequipPart(Weapon, SRWeaponCatalog::SlotFromIndex(SlotIdx));
		}
	};

	// Scrapping a loose Common part adds 5 alloy.
	{
		const int32 Serial = AddAndFindSerial(TEXT("barrel_short_tactical"));
		const int32 AlloyBefore = Inventory->GetAlloy();
		const int32 Yield = Inventory->ScrapPart(Serial, Marine->GetEquippedWeapon() ? Marine->GetEquippedWeapon()->GetWeaponAudio() : nullptr);
		Check(Serial != 0 && Yield == 5 && Inventory->GetAlloy() == AlloyBefore + 5 && !Inventory->FindPart(Serial),
			TEXT("scrap Common part removes it and adds 5 alloy"),
			FString::Printf(TEXT("yield %d, alloy %d -> %d"), Yield, AlloyBefore, Inventory->GetAlloy()));
	}

	// Inventory capacity cap.
	{
		USRWeaponInventoryComponent* Temp = NewObject<USRWeaponInventoryComponent>(this);
		int32 Added = 0;
		for (int32 i = 0; i < 60; ++i)
		{
			FSRPartInstance Part;
			Part.PartId = TEXT("mag_extended");
			if (Temp->AddPart(Part))
			{
				++Added;
			}
		}
		Check(Added == 50 && Temp->GetPartCount() == 50, TEXT("inventory stops at 50 parts"),
			FString::Printf(TEXT("added %d of 60"), Added));
	}

	// ----- Modular part effects on the Standard Assault Rifle -----
	Check(Marine->EquipWeaponById(TEXT("standard_assault_rifle")), TEXT("equip standard assault rifle"), TEXT("mod test platform"));
	ASRWeaponBase* Rifle = Marine->GetEquippedWeapon();
	if (!Rifle)
	{
		return;
	}
	UnequipAll(Rifle);
	Rifle->SetEquippedParts(TArray<FSRPartInstance>());
	const FSRWeaponStats Base = Rifle->GetStats();
	Check(FMath::IsNearlyEqual(Base.Damage, 32.0f) && Base.MagazineSize == 30 && FMath::IsNearlyEqual(Base.NoiseMeters, 55.0f)
		&& FMath::IsNearlyEqual(Base.RoundsPerMinute, 600.0f),
		TEXT("unmodified assault rifle uses its design stats"),
		FString::Printf(TEXT("damage %.1f, mag %d, noise %.0f m, rpm %.0f"), Base.Damage, Base.MagazineSize, Base.NoiseMeters, Base.RoundsPerMinute));

	// Rare barrel: +12% damage, +18% range, -8% ADS, +5% recoil, +10 m noise.
	{
		const int32 Serial = AddAndFindSerial(TEXT("barrel_long_marksman"));
		const int32 PartAudioBefore = Rifle->GetWeaponAudio() ? Rifle->GetWeaponAudio()->GetPartEquipCount() : 0;
		const bool bEquipped = Inventory->EquipPart(Serial, Rifle);
		const FSRWeaponStats S = Rifle->GetStats();
		const bool bStats = FMath::IsNearlyEqual(S.Damage, Base.Damage * 1.12f, 0.01f)
			&& FMath::IsNearlyEqual(S.Range, Base.Range * 1.18f, 1.0f)
			&& FMath::IsNearlyEqual(S.NoiseMeters, Base.NoiseMeters + 10.0f, 0.01f)
			&& FMath::IsNearlyEqual(S.AdsSpeedScale, 1.0f / 0.92f, 0.005f)
			&& FMath::IsNearlyEqual(S.RecoilScale, 1.0f / 0.95f, 0.005f);
		const int32 PartAudioAfter = Rifle->GetWeaponAudio() ? Rifle->GetWeaponAudio()->GetPartEquipCount() : 0;
		Check(bEquipped && bStats && Rifle->GetVisibleAttachmentCount() == 1 && PartAudioAfter == PartAudioBefore + 1,
			TEXT("Rare barrel changes damage/range/noise/ADS/recoil and shows visual"),
			FString::Printf(TEXT("dmg %.2f, range %.0f, noise %.1f, ads x%.3f, recoil x%.3f, visible %d"),
				S.Damage, S.Range, S.NoiseMeters, S.AdsSpeedScale, S.RecoilScale, Rifle->GetVisibleAttachmentCount()));
		Inventory->UnequipPart(Rifle, ESRWeaponModSlot::Barrel);
	}
	// Optic improves spread.
	{
		const int32 Serial = AddAndFindSerial(TEXT("optic_compact_reddot"));
		const bool bEquipped = Inventory->EquipPart(Serial, Rifle);
		const FSRWeaponStats S = Rifle->GetStats();
		Check(bEquipped && S.SpreadDegrees < Base.SpreadDegrees - 0.05f && S.Accuracy > Base.Accuracy,
			TEXT("optic tightens the shot spread"), FString::Printf(TEXT("spread %.3f -> %.3f"), Base.SpreadDegrees, S.SpreadDegrees));
		Inventory->UnequipPart(Rifle, ESRWeaponModSlot::Optic);
	}
	// Extended magazine raises capacity and slows reload.
	{
		const int32 Serial = AddAndFindSerial(TEXT("mag_extended"));
		const bool bEquipped = Inventory->EquipPart(Serial, Rifle);
		const FSRWeaponStats S = Rifle->GetStats();
		Check(bEquipped && S.MagazineSize > Base.MagazineSize && S.ReloadTime > Base.ReloadTime,
			TEXT("extended magazine raises capacity with a reload tradeoff"),
			FString::Printf(TEXT("mag %d -> %d, reload %.2f -> %.2f s"), Base.MagazineSize, S.MagazineSize, Base.ReloadTime, S.ReloadTime));
		Inventory->UnequipPart(Rifle, ESRWeaponModSlot::Magazine);
	}
	// Stock grip reduces recoil and speeds up ADS.
	{
		const int32 Serial = AddAndFindSerial(TEXT("stock_light_foregrip"));
		const bool bEquipped = Inventory->EquipPart(Serial, Rifle);
		const FSRWeaponStats S = Rifle->GetStats();
		Check(bEquipped && S.RecoilScale < Base.RecoilScale && S.AdsSpeedScale < Base.AdsSpeedScale,
			TEXT("foregrip lowers recoil and speeds up ADS"),
			FString::Printf(TEXT("recoil x%.3f, ads x%.3f"), S.RecoilScale, S.AdsSpeedScale));
		Inventory->UnequipPart(Rifle, ESRWeaponModSlot::StockGrip);
	}
	// Suppressor drops noise radius and costs damage.
	{
		const int32 Serial = AddAndFindSerial(TEXT("muzzle_suppressor"));
		const bool bEquipped = Inventory->EquipPart(Serial, Rifle);
		const FSRWeaponStats S = Rifle->GetStats();
		Check(bEquipped && FMath::IsNearlyEqual(S.NoiseMeters, Base.NoiseMeters - 18.0f, 0.01f)
			&& Rifle->GetNoiseRadiusCm() < 4000.0f && S.Damage < Base.Damage,
			TEXT("suppressor cuts noise radius below 40 m"),
			FString::Printf(TEXT("noise %.0f m -> %.0f m (%.0f cm), damage %.1f -> %.1f, radius %.2f cm"),
				Base.NoiseMeters, S.NoiseMeters, S.NoiseMeters * 100.0f, Base.Damage, S.Damage, Rifle->GetNoiseRadiusCm()));
		Inventory->UnequipPart(Rifle, ESRWeaponModSlot::Muzzle);
	}
	// Receiver improves fire rate, damage and reload speed.
	{
		const int32 Serial = AddAndFindSerial(TEXT("core_tuned"));
		const bool bEquipped = Inventory->EquipPart(Serial, Rifle);
		const FSRWeaponStats S = Rifle->GetStats();
		Check(bEquipped && S.RoundsPerMinute > Base.RoundsPerMinute && S.Damage > Base.Damage && S.ReloadTime < Base.ReloadTime,
			TEXT("tuned receiver raises fire rate and damage"),
			FString::Printf(TEXT("rpm %.0f -> %.0f, dmg %.1f -> %.1f, reload %.2f -> %.2f s"),
				Base.RoundsPerMinute, S.RoundsPerMinute, Base.Damage, S.Damage, Base.ReloadTime, S.ReloadTime));
		Inventory->UnequipPart(Rifle, ESRWeaponModSlot::ReceiverCore);
	}
	// Muzzle extends barrel tip visually and muzzle location.
	{
		const float ShortMuzzle = Rifle->GetMuzzleLocation().X - Rifle->GetActorLocation().X;
		const FSRPartInstance BarrelPart = []()
		{
			FSRPartInstance P;
			P.PartId = TEXT("barrel_long_marksman");
			return P;
		}();
		const FSRPartInstance MuzzlePart = []()
		{
			FSRPartInstance P;
			P.PartId = TEXT("muzzle_breacher");
			return P;
		}();
		Rifle->EquipPart(BarrelPart);
		Rifle->EquipPart(MuzzlePart);
		const float LongMuzzle = FVector::DotProduct(Rifle->GetMuzzleLocation() - Rifle->GetActorLocation(), Rifle->GetActorForwardVector());
		Check(LongMuzzle > ShortMuzzle + 10.0f && Rifle->GetVisibleAttachmentCount() == 2,
			TEXT("barrel and muzzle parts extend the visible barrel tip"),
			FString::Printf(TEXT("muzzle offset %.1f -> %.1f cm, visible %d"), ShortMuzzle, LongMuzzle, Rifle->GetVisibleAttachmentCount()));
		Rifle->SetEquippedParts(TArray<FSRPartInstance>());
	}

	// Upgrade an equipped part through all five levels and check costs and stat gain.
	{
		const int32 Serial = AddAndFindSerial(TEXT("barrel_long_marksman"));
		Inventory->AddAlloy(500);
		Inventory->EquipPart(Serial, Rifle);
		const float DamageBeforeUpgrade = Rifle->GetStats().Damage;
		const int32 AlloyBefore = Inventory->GetAlloy();
		bool bAllUpgrades = true;
		bool bEveryLevelRaisesDamage = true;
		float PreviousDamage = DamageBeforeUpgrade;
		for (int32 Level = 1; Level <= SRWeaponCatalog::MaxUpgradeLevel; ++Level)
		{
			bAllUpgrades &= Inventory->UpgradeEquippedPart(Rifle, ESRWeaponModSlot::Barrel);
			const float NewDamage = Rifle->GetStats().Damage;
			bEveryLevelRaisesDamage &= NewDamage > PreviousDamage + 0.05f;
			PreviousDamage = NewDamage;
		}
		const int32 Spent = AlloyBefore - Inventory->GetAlloy();
		const FSRPartInstance* Upgraded = Rifle->GetEquippedPart(ESRWeaponModSlot::Barrel);
		const bool bMaxed = Inventory->UpgradeEquippedPart(Rifle, ESRWeaponModSlot::Barrel) == false;
		Check(bAllUpgrades && bEveryLevelRaisesDamage && Spent == 400 && bMaxed && Upgraded && Upgraded->UpgradeLevel == 5
			&& Rifle->GetStats().Damage > DamageBeforeUpgrade + 0.5f,
			TEXT("five upgrade levels cost 400 alloy and raise damage each level"),
			FString::Printf(TEXT("spent %d, level %d, damage %.2f -> %.2f"), Spent,
				Upgraded ? Upgraded->UpgradeLevel : -1, DamageBeforeUpgrade, Rifle->GetStats().Damage));
		Inventory->UnequipPart(Rifle, ESRWeaponModSlot::Barrel);
	}

	// Build persistence across a weapon switch.
	{
		const int32 BarrelSerial = AddAndFindSerial(TEXT("barrel_long_marksman"));
		const int32 OpticSerial = AddAndFindSerial(TEXT("optic_compact_reddot"));
		Inventory->EquipPart(BarrelSerial, Rifle);
		Inventory->EquipPart(OpticSerial, Rifle);
		const FName SavedBarrel = Rifle->GetEquippedPart(ESRWeaponModSlot::Barrel) ? Rifle->GetEquippedPart(ESRWeaponModSlot::Barrel)->PartId : NAME_None;
		const FName SavedOptic = Rifle->GetEquippedPart(ESRWeaponModSlot::Optic) ? Rifle->GetEquippedPart(ESRWeaponModSlot::Optic)->PartId : NAME_None;
		const float SavedDamage = Rifle->GetStats().Damage;

		Marine->EquipWeaponById(TEXT("viper_compact"));
		ASRWeaponBase* Viper = Marine->GetEquippedWeapon();
		const bool bViperClean = Viper && Viper->GetEquippedPartCount() == 0;
		Marine->EquipWeaponById(TEXT("standard_assault_rifle"));
		ASRWeaponBase* RifleAgain = Marine->GetEquippedWeapon();
		const bool bRestored = RifleAgain && RifleAgain->GetEquippedPartCount() == 2
			&& RifleAgain->GetEquippedPart(ESRWeaponModSlot::Barrel)
			&& RifleAgain->GetEquippedPart(ESRWeaponModSlot::Barrel)->PartId == SavedBarrel
			&& RifleAgain->GetEquippedPart(ESRWeaponModSlot::Optic)
			&& RifleAgain->GetEquippedPart(ESRWeaponModSlot::Optic)->PartId == SavedOptic
			&& FMath::IsNearlyEqual(RifleAgain->GetStats().Damage, SavedDamage, 0.01f);
		Check(bViperClean && bRestored, TEXT("weapon builds persist across weapon switches"),
			FString::Printf(TEXT("viper parts %d, assault restored parts %d, damage %.2f"),
				Viper ? Viper->GetEquippedPartCount() : -1, RifleAgain ? RifleAgain->GetEquippedPartCount() : -1,
				RifleAgain ? RifleAgain->GetStats().Damage : -1.0f));
		if (RifleAgain)
		{
			UnequipAll(RifleAgain);
		}
	}

	// Armor penetration changes real enemy damage.
	{
		const int32 BreacherSerial = AddAndFindSerial(TEXT("muzzle_breacher"));
		Inventory->EquipPart(BreacherSerial, Rifle);
		const float AP = Rifle->GetArmorPenetrationPercent();
		ESRDifficultyMode ChosenMode = ESRDifficultyMode::Hard;
		bool bFoundArmor = false;
		for (int32 ModeIdx = 0; ModeIdx < 4 && !bFoundArmor; ++ModeIdx)
		{
			FActorSpawnParameters Params;
			Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
			ASREnemyCharacter* Probe = World ? World->SpawnActor<ASREnemyCharacter>(ASREnemyCharacter::StaticClass(),
				FVector(0.0f, 6000.0f, 300.0f), FRotator::ZeroRotator, Params) : nullptr;
			if (!Probe)
			{
				break;
			}
			Probe->ApplyDifficultyMode(static_cast<ESRDifficultyMode>(ModeIdx));
			if (Probe->GetArmorDamageResistance() > 0.05f)
			{
				ChosenMode = static_cast<ESRDifficultyMode>(ModeIdx);
				bFoundArmor = true;
			}
			Probe->Destroy();
		}
		if (bFoundArmor && World)
		{
			FActorSpawnParameters Params;
			Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
			ASREnemyCharacter* NoPierce = World->SpawnActor<ASREnemyCharacter>(ASREnemyCharacter::StaticClass(),
				FVector(0.0f, 6000.0f, 300.0f), FRotator::ZeroRotator, Params);
			ASREnemyCharacter* WithPierce = World->SpawnActor<ASREnemyCharacter>(ASREnemyCharacter::StaticClass(),
				FVector(100.0f, 6000.0f, 300.0f), FRotator::ZeroRotator, Params);
			if (NoPierce && WithPierce)
			{
				NoPierce->ApplyDifficultyMode(ChosenMode);
				WithPierce->ApplyDifficultyMode(ChosenMode);
				const float Res = NoPierce->GetArmorDamageResistance();
				const float H0A = NoPierce->GetHealth();
				const float H0B = WithPierce->GetHealth();
				FDamageEvent Event;
				NoPierce->TakeDamage(10.0f, Event, nullptr, nullptr);
				WithPierce->TakeDamage(10.0f, Event, nullptr, Rifle);
				const float DropPlain = H0A - NoPierce->GetHealth();
				const float DropAP = H0B - WithPierce->GetHealth();
				const float ExpectedGain = 10.0f * Res * AP;
				Check(AP > 0.14f && DropAP > DropPlain + 0.002f && FMath::IsNearlyEqual(DropAP - DropPlain, ExpectedGain, 0.05f),
					TEXT("Epic muzzle armor penetration raises damage through enemy armor"),
					FString::Printf(TEXT("AP %.2f, resistance %.2f, drop %.3f vs %.3f (gain %.3f, expected %.3f)"),
						AP, Res, DropPlain, DropAP, DropAP - DropPlain, ExpectedGain));
			}
			if (NoPierce) { NoPierce->Destroy(); }
			if (WithPierce) { WithPierce->Destroy(); }
		}
		else
		{
			Check(false, TEXT("armor penetration enemy test"), TEXT("no difficulty profile had armor resistance above 5%"));
		}
		Inventory->UnequipPart(Rifle, ESRWeaponModSlot::Muzzle);
	}
	UnequipAll(Rifle);

	// ----- Animation pose coverage for every weapon -----
	int32 AnimPassed = 0;
	FString AnimFailedIds;
	for (const FSRWeaponDefinition& Def : Weapons)
	{
		if (!Marine->EquipWeaponById(Def.WeaponId))
		{
			AnimFailedIds += Def.WeaponId.ToString() + TEXT("(equip) ");
			continue;
		}
		ASRWeaponBase* Weapon = Marine->GetEquippedWeapon();
		USRWeaponAnimComponent* Anim = Weapon ? Weapon->GetWeaponAnim() : nullptr;
		const FSRWeaponAnimProfile Profile = SRWeaponCatalog::GetAnimProfile(Def.Family, Def.WeaponClass);
		FVector LocRun, LocCrouch;
		FRotator RotRun, RotCrouch;
		USRWeaponAnimComponent::SamplePose(Profile, ESRWeaponHeldPose::LocomotionRun, 0.37f, 1.0f, 0.2f, 0.0f, 0.0f, false, LocRun, RotRun);
		USRWeaponAnimComponent::SamplePose(Profile, ESRWeaponHeldPose::CoverCrouching, 0.37f, 0.0f, 0.2f, 0.0f, 0.0f, true, LocCrouch, RotCrouch);
		const FString RunName = SRWeaponCatalog::GetPoseName(ESRWeaponHeldPose::LocomotionRun, Def.Family);
		const FString CrouchName = SRWeaponCatalog::GetPoseName(ESRWeaponHeldPose::CoverCrouching, Def.Family);
		const bool bLocomotion = !LocRun.IsNearlyZero(0.05f) || !RotRun.IsNearlyZero(0.05f);
		const bool bCrouching = !LocCrouch.IsNearlyZero(0.05f) || !RotCrouch.IsNearlyZero(0.05f);
		const bool bNames = RunName.Contains(TEXT("Locomotion_Run")) && CrouchName.Contains(TEXT("Cover_Crouching"));
		const bool bHeld = Weapon && Weapon->IsCatalogWeapon() && Weapon->GetCatalogWeaponId() == Def.WeaponId
			&& Anim && Profile.BobAmplitudeCm > 0.0f && Weapon->GetVisibleAttachmentCount() == Weapon->GetEquippedPartCount();
		if (bLocomotion && bCrouching && bNames && bHeld)
		{
			++AnimPassed;
		}
		else
		{
			AnimFailedIds += Def.WeaponId.ToString() + TEXT(" ");
		}
	}
	Check(AnimPassed == 12, TEXT("all 12 weapons have locomotion and low-ready cover poses"),
		AnimFailedIds.IsEmpty() ? TEXT("12 / 12 pose sets sampled") : FString::Printf(TEXT("%d / 12 passed; failed: %s"), AnimPassed, *AnimFailedIds));

	// Equip assault rifle again before the firing phases for any leftover state.
	Marine->EquipWeaponById(TEXT("standard_assault_rifle"));
}

void ASRWeaponSystemTest::BeginPhase(EPhase NewPhase, float Duration)
{
	Phase = NewPhase;
	PhaseTime = 0.0f;
	PhaseDuration = Duration;
}

void ASRWeaponSystemTest::Check(bool bCondition, const FString& Step, const FString& Detail)
{
	++Checks;
	const FString Line = FString::Printf(TEXT("%s  %-58s %s"), bCondition ? TEXT("PASS") : TEXT("FAIL"), *Step, *Detail);
	Results.Add(Line);
	if (bCondition)
	{
		UE_LOG(LogAetherwakeEmpires, Log, TEXT("[WeaponSystemTest] %s"), *Line);
	}
	else
	{
		++Failures;
		UE_LOG(LogAetherwakeEmpires, Error, TEXT("[WeaponSystemTest] %s"), *Line);
	}
}

void ASRWeaponSystemTest::Finish()
{
	if (bFinished)
	{
		return;
	}
	bFinished = true;

	if (APlayerController* PC = GetPC())
	{
		SRTestInput::SendKey(PC, EKeys::LeftMouseButton, false);
	}

	const FString Summary = FString::Printf(TEXT("RESULT: %s (%d checks, %d failed)"),
		Failures == 0 ? TEXT("PASS") : TEXT("FAIL"), Checks, Failures);
	Results.Add(Summary);
	UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[WeaponSystemTest] %s"), *Summary);

	const FString Path = FPaths::ProjectSavedDir() / TEXT("WeaponSystemReport.txt");
	FFileHelper::SaveStringToFile(FString::Join(Results, TEXT("\n")) + TEXT("\n"), *Path);

	if (APlayerController* PC = GetPC())
	{
		UKismetSystemLibrary::QuitGame(this, PC, EQuitPreference::Quit, false);
	}
}
