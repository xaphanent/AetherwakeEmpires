#pragma once

#include "CoreMinimal.h"
#include "Animation/AnimMontage.h"
#include "Animation/AnimSequence.h"
#include "Components/CapsuleComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/SkeletalMesh.h"
#include "Weapons/SRWeaponBase.h"
#include "Weapons/SRWeaponCatalog.h"
#include "Weapons/SRWeaponInventoryComponent.h"
#include "Player/SRMarineCharacter.h"

/**
 * Shared expectations for the two-player catalog weapon, part and inventory test.
 * Cases 1..12 run in order. Case 1 checks the replicated starter kit. Cases 2..5 and 11..12
 * switch catalog weapons. Cases 6..10 equip and cycle parts. The viper build in every case
 * is the saved build used for loose-part accounting. Case 13 is the clean stress step: the
 * client sends a burst of weapon and part keys back to back, then both copies must settle
 * on the same final weapon, saved builds and loose inventory. Case 14 is the overlap stress
 * step: the client sends weapon and part keys while its case 13 acknowledgement is still in
 * flight, then both copies must converge again. Cases 15..34 check the looping body montage
 * on the host copy and the client copy: Idle, Run, Sprint, Walk and Crouch (CoverCrouching)
 * for the Pistol, Rifle, Shotgun and Sniper weapon families.
 */
namespace SRNetWeaponTest
{
	inline constexpr int32 NumCases = 34;
	inline constexpr int32 StressCase = 13;
	inline constexpr int32 OverlapStressCase = 14;
	inline constexpr int32 FirstAnimCase = 15;
	/** Final client acknowledgement, sent after the client report is written; above all case command seqs. */
	inline constexpr int32 DoneAckSeq = 1000000;
	/** Host wait for the client final done acknowledgement; the host fails the test after this. */
	inline constexpr float DoneAckTimeoutSeconds = 20.0f;
	inline constexpr int32 NumAnimFamilies = 4;
	inline constexpr int32 NumAnimStates = 5;
	inline constexpr int32 NumSlots = SRWeaponCatalog::NumModSlots;
	inline constexpr int32 StarterWeaponCount = 5;

	inline const TArray<FName>& StarterWeapons()
	{
		static const TArray<FName> Weapons = {
			TEXT("viper_compact"),
			TEXT("service_mag_pistol"),
			TEXT("crusher_magnum"),
			TEXT("standard_assault_rifle"),
			TEXT("breach_shotgun")
		};
		return Weapons;
	}

	struct FAnimExpectation
	{
		int32 Case = 0;
		FName WeaponId;
		FString Family;
		FString State;
	};

	inline bool IsAnimationCase(int32 Case)
	{
		return Case >= FirstAnimCase && Case <= FirstAnimCase + NumAnimFamilies * NumAnimStates - 1;
	}

	inline FAnimExpectation GetAnimExpectation(int32 Case)
	{
		static const TCHAR* Families[NumAnimFamilies] = { TEXT("Pistol"), TEXT("Rifle"), TEXT("Shotgun"), TEXT("Sniper") };
		static const TCHAR* Weapons[NumAnimFamilies] = {
			TEXT("service_mag_pistol"), TEXT("standard_assault_rifle"), TEXT("breach_shotgun"), TEXT("bolt_action_sniper")
		};
		static const TCHAR* States[NumAnimStates] = { TEXT("Idle"), TEXT("Run"), TEXT("Sprint"), TEXT("Walk"), TEXT("CoverCrouching") };
		FAnimExpectation E;
		E.Case = Case;
		const int32 Offset = FMath::Clamp(Case - FirstAnimCase, 0, NumAnimFamilies * NumAnimStates - 1);
		const int32 FamilyIndex = Offset / NumAnimStates;
		E.Family = Families[FamilyIndex];
		E.WeaponId = FName(Weapons[FamilyIndex]);
		E.State = States[Offset % NumAnimStates];
		return E;
	}

	struct FExpectation
	{
		int32 Case = 0;
		FString Title;
		FName WeaponId;
		TArray<FName> ViperSlots;
		bool bExtrasAdded = false;
	};

	inline const TArray<FName>& StarterParts()
	{
		static const TArray<FName> Parts = {
			TEXT("barrel_long_marksman"),
			TEXT("optic_compact_reddot"),
			TEXT("mag_extended"),
			TEXT("stock_light_foregrip"),
			TEXT("muzzle_suppressor"),
			TEXT("core_tuned")
		};
		return Parts;
	}

	inline const TArray<FName>& ExtraParts()
	{
		static const TArray<FName> Parts = {
			TEXT("barrel_heavy_siege"),
			TEXT("optic_long_scope")
		};
		return Parts;
	}

	inline FExpectation GetExpectation(int32 Case)
	{
		FExpectation E;
		E.Case = Case;
		E.ViperSlots.Init(NAME_None, NumSlots);
		if (IsAnimationCase(Case))
		{
			const FAnimExpectation Anim = GetAnimExpectation(Case);
			E.Title = FString::Printf(TEXT("body montage plays %s / %s for both copies"), *Anim.State, *Anim.Family);
			E.WeaponId = Anim.WeaponId;
			return E;
		}
		const int32 Barrel = SRWeaponCatalog::SlotIndex(ESRWeaponModSlot::Barrel);
		const int32 Optic = SRWeaponCatalog::SlotIndex(ESRWeaponModSlot::Optic);
		switch (Case)
		{
		case 1:
			E.Title = TEXT("client inventory starts with the replicated starter kit");
			break;
		case 2:
			E.Title = TEXT("next weapon key switches the client to viper_compact");
			E.WeaponId = TEXT("viper_compact");
			break;
		case 3:
			E.Title = TEXT("next weapon key switches the client to service_mag_pistol");
			E.WeaponId = TEXT("service_mag_pistol");
			break;
		case 4:
			E.Title = TEXT("previous weapon key switches the client back to viper_compact");
			E.WeaponId = TEXT("viper_compact");
			break;
		case 5:
			E.Title = TEXT("previous weapon key wraps the client to breach_shotgun");
			E.WeaponId = TEXT("breach_shotgun");
			break;
		case 6:
			E.Title = TEXT("server switch and part equip update the client optic and inventory");
			E.WeaponId = TEXT("viper_compact");
			E.ViperSlots[Optic] = TEXT("optic_long_scope");
			E.bExtrasAdded = true;
			break;
		case 7:
			E.Title = TEXT("optic slot key cycles to optic_compact_reddot");
			E.WeaponId = TEXT("viper_compact");
			E.ViperSlots[Optic] = TEXT("optic_compact_reddot");
			E.bExtrasAdded = true;
			break;
		case 8:
			E.Title = TEXT("barrel slot key equips barrel_long_marksman");
			E.WeaponId = TEXT("viper_compact");
			E.ViperSlots[Barrel] = TEXT("barrel_long_marksman");
			E.ViperSlots[Optic] = TEXT("optic_compact_reddot");
			E.bExtrasAdded = true;
			break;
		case 9:
			E.Title = TEXT("barrel slot key cycles to barrel_heavy_siege");
			E.WeaponId = TEXT("viper_compact");
			E.ViperSlots[Barrel] = TEXT("barrel_heavy_siege");
			E.ViperSlots[Optic] = TEXT("optic_compact_reddot");
			E.bExtrasAdded = true;
			break;
		case 10:
			E.Title = TEXT("barrel slot key wraps back to barrel_long_marksman");
			E.WeaponId = TEXT("viper_compact");
			E.ViperSlots[Barrel] = TEXT("barrel_long_marksman");
			E.ViperSlots[Optic] = TEXT("optic_compact_reddot");
			E.bExtrasAdded = true;
			break;
		case 11:
			E.Title = TEXT("switching away keeps the saved viper build");
			E.WeaponId = TEXT("service_mag_pistol");
			E.ViperSlots[Barrel] = TEXT("barrel_long_marksman");
			E.ViperSlots[Optic] = TEXT("optic_compact_reddot");
			E.bExtrasAdded = true;
			break;
		case 12:
			E.Title = TEXT("switching back restores the saved viper build");
			E.WeaponId = TEXT("viper_compact");
			E.ViperSlots[Barrel] = TEXT("barrel_long_marksman");
			E.ViperSlots[Optic] = TEXT("optic_compact_reddot");
			E.bExtrasAdded = true;
			break;
		case 13:
			E.Title = TEXT("stress weapon and part key burst settles both copies");
			E.WeaponId = TEXT("service_mag_pistol");
			E.ViperSlots[Barrel] = TEXT("barrel_long_marksman");
			E.ViperSlots[Optic] = TEXT("optic_compact_reddot");
			E.bExtrasAdded = true;
			break;
		case 14:
			E.Title = TEXT("overlapping weapon and part keys during prior ack settle both copies");
			E.WeaponId = TEXT("viper_compact");
			E.ViperSlots[Barrel] = TEXT("barrel_long_marksman");
			E.ViperSlots[Optic] = TEXT("optic_compact_reddot");
			E.bExtrasAdded = true;
			break;
		default:
			break;
		}
		return E;
	}

	inline TArray<FName> ExpectedCurrentSlots(const FExpectation& E)
	{
		if (E.WeaponId == FName(TEXT("viper_compact")))
		{
			return E.ViperSlots;
		}
		return TArray<FName>();
	}

	inline TArray<FName> BuildSlotIds(const TArray<FSRPartInstance>& Slots)
	{
		TArray<FName> Ids;
		Ids.SetNum(NumSlots);
		for (int32 i = 0; i < NumSlots; ++i)
		{
			Ids[i] = Slots.IsValidIndex(i) ? Slots[i].PartId : NAME_None;
		}
		return Ids;
	}

	inline TArray<FSRPartInstance> MakeSlots(const TArray<FName>& Ids, const TArray<FSRPartInstance>* SerialSource = nullptr)
	{
		TArray<FSRPartInstance> Slots;
		Slots.SetNum(NumSlots);
		for (int32 i = 0; i < NumSlots; ++i)
		{
			const FName Id = Ids.IsValidIndex(i) ? Ids[i] : NAME_None;
			if (!Id.IsNone())
			{
				Slots[i].PartId = Id;
				Slots[i].Serial = SerialSource && SerialSource->IsValidIndex(i) && (*SerialSource)[i].PartId == Id
					? (*SerialSource)[i].Serial : 1;
				Slots[i].UpgradeLevel = SerialSource && SerialSource->IsValidIndex(i) ? (*SerialSource)[i].UpgradeLevel : 0;
			}
		}
		return Slots;
	}

	inline bool SlotsMatchIds(const TArray<FSRPartInstance>& Actual, const TArray<FName>& Expected, FString& OutDetail)
	{
		if (Actual.Num() != NumSlots)
		{
			OutDetail = FString::Printf(TEXT("slot count %d (expected %d)"), Actual.Num(), NumSlots);
			return false;
		}
		bool bOk = true;
		for (int32 i = 0; i < NumSlots; ++i)
		{
			const FName Want = Expected.IsValidIndex(i) ? Expected[i] : NAME_None;
			const FName Got = Actual[i].PartId;
			if (Got != Want)
			{
				bOk = false;
				OutDetail += FString::Printf(TEXT("slot%d %s!=%s "), i,
					Want.IsNone() ? TEXT("none") : *Want.ToString(),
					Got.IsNone() ? TEXT("none") : *Got.ToString());
			}
			if (!Want.IsNone() && (Actual[i].Serial <= 0 || Actual[i].UpgradeLevel != 0))
			{
				bOk = false;
				OutDetail += FString::Printf(TEXT("slot%d bad serial/level %d/%d "), i, Actual[i].Serial, Actual[i].UpgradeLevel);
			}
		}
		if (bOk)
		{
			OutDetail = TEXT("slots match");
		}
		return bOk;
	}

	inline FString SlotSignature(const TArray<FSRPartInstance>& Slots)
	{
		FString Text = TEXT("[");
		for (int32 i = 0; i < Slots.Num(); ++i)
		{
			if (i > 0)
			{
				Text += TEXT(",");
			}
			if (Slots[i].IsValid())
			{
				Text += FString::Printf(TEXT("%s#%d"), *Slots[i].PartId.ToString(), Slots[i].Serial);
			}
			else
			{
				Text += TEXT("-");
			}
		}
		Text += TEXT("]");
		return Text;
	}

	inline FString LooseSignature(const USRWeaponInventoryComponent* Inventory)
	{
		if (!Inventory)
		{
			return TEXT("no-inventory");
		}
		FString Text = TEXT("[");
		for (int32 i = 0; i < Inventory->GetParts().Num(); ++i)
		{
			if (i > 0)
			{
				Text += TEXT(",");
			}
			const FSRPartInstance& Part = Inventory->GetParts()[i];
			Text += FString::Printf(TEXT("%s#%d"), *Part.PartId.ToString(), Part.Serial);
		}
		Text += TEXT("]");
		return Text;
	}

	inline bool VerifyStarterInventory(const ASRMarineCharacter* Marine, FString& OutDetail)
	{
		const USRWeaponInventoryComponent* Inventory = Marine ? Marine->GetWeaponInventory() : nullptr;
		if (!Inventory)
		{
			OutDetail = TEXT("no weapon inventory");
			return false;
		}
		TMap<FName, int32> WantLoose;
		for (const FName& Id : StarterParts())
		{
			WantLoose.FindOrAdd(Id)++;
		}
		TMap<FName, int32> GotLoose;
		TSet<int32> Serials;
		bool bUniqueSerial = true;
		for (const FSRPartInstance& Part : Inventory->GetParts())
		{
			GotLoose.FindOrAdd(Part.PartId)++;
			if (Serials.Contains(Part.Serial))
			{
				bUniqueSerial = false;
			}
			Serials.Add(Part.Serial);
		}
		bool bLooseOk = bUniqueSerial && WantLoose.Num() == GotLoose.Num() && Inventory->GetParts().Num() == StarterParts().Num();
		for (const TPair<FName, int32>& Pair : WantLoose)
		{
			if (GotLoose.FindRef(Pair.Key) != Pair.Value)
			{
				bLooseOk = false;
			}
		}
		const TArray<FName>& Owned = Inventory->GetOwnedWeaponIds();
		TSet<FName> UniqueOwned(Owned);
		const bool bUniqueOwned = UniqueOwned.Num() == Owned.Num();
		bool bOwnedOk = Owned.Num() == StarterWeaponCount && bUniqueOwned;
		for (const FName& WeaponId : StarterWeapons())
		{
			if (!Owned.Contains(WeaponId))
			{
				bOwnedOk = false;
			}
		}
		const bool bAlloyOk = Inventory->GetAlloy() == 30;
		const TArray<FSRPartInstance> EmptyBuild = MakeSlots(TArray<FName>());
		const bool bBuildEmpty = BuildSlotIds(Inventory->GetBuildForWeapon(TEXT("viper_compact")).Slots) == BuildSlotIds(EmptyBuild);
		const ASRWeaponBase* Weapon = Marine->GetEquippedWeapon();
		OutDetail = FString::Printf(
			TEXT("owned %d (%d unique %d, starter %d), loose %d %s, alloy %d, viper build empty %d, starter parts ok %d, unique serials %d, initial weapon %s"),
			Owned.Num(), UniqueOwned.Num(), bUniqueOwned ? 1 : 0, bOwnedOk ? 1 : 0,
			Inventory->GetParts().Num(), *LooseSignature(Inventory),
			Inventory->GetAlloy(), bBuildEmpty ? 1 : 0, bLooseOk ? 1 : 0, bUniqueSerial ? 1 : 0,
			Weapon && Weapon->IsCatalogWeapon() ? *Weapon->GetCatalogWeaponId().ToString() : TEXT("non-catalog"));
		return bOwnedOk && bLooseOk && bAlloyOk && bBuildEmpty;
	}

	inline bool VerifyLooseMatchesBuilds(
		const USRWeaponInventoryComponent* Inventory,
		const FExpectation& E,
		FString& OutDetail)
	{
		if (!Inventory)
		{
			OutDetail = TEXT("no inventory");
			return false;
		}
		TMap<FName, int32> WantLoose;
		for (const FName& Id : StarterParts())
		{
			WantLoose.FindOrAdd(Id)++;
		}
		if (E.bExtrasAdded)
		{
			for (const FName& Id : ExtraParts())
			{
				WantLoose.FindOrAdd(Id)++;
			}
		}
		// Every saved build takes its fitted parts out of the loose inventory, not only
		// the viper build. Earlier cases only fit viper parts, so their counts do not change.
		TSet<int32> FittedSerials;
		for (const FSRWeaponDefinition& Def : SRWeaponCatalog::GetWeapons())
		{
			const TArray<FSRPartInstance> Build = Inventory->GetBuildForWeapon(Def.WeaponId).Slots;
			for (const FSRPartInstance& Part : Build)
			{
				if (!Part.IsValid())
				{
					continue;
				}
				int32* Count = WantLoose.Find(Part.PartId);
				if (!Count || *Count <= 0)
				{
					OutDetail = FString::Printf(TEXT("build part %s on %s has no spare in the expected inventory"),
						*Part.PartId.ToString(), *Def.WeaponId.ToString());
					return false;
				}
				--(*Count);
				if (*Count == 0)
				{
					WantLoose.Remove(Part.PartId);
				}
				FittedSerials.Add(Part.Serial);
			}
		}
		TMap<FName, int32> GotLoose;
		TSet<int32> LooseSerials;
		bool bUnique = true;
		bool bNoFittedSerial = true;
		for (const FSRPartInstance& Part : Inventory->GetParts())
		{
			GotLoose.FindOrAdd(Part.PartId)++;
			if (LooseSerials.Contains(Part.Serial))
			{
				bUnique = false;
			}
			LooseSerials.Add(Part.Serial);
			if (FittedSerials.Contains(Part.Serial))
			{
				bNoFittedSerial = false;
			}
		}
		bool bOk = bUnique && bNoFittedSerial && WantLoose.Num() == GotLoose.Num();
		FString Difference;
		for (const TPair<FName, int32>& Pair : WantLoose)
		{
			const int32 Got = GotLoose.FindRef(Pair.Key);
			if (Got != Pair.Value)
			{
				bOk = false;
				Difference += FString::Printf(TEXT("%s want %d got %d "), *Pair.Key.ToString(), Pair.Value, Got);
			}
		}
		for (const TPair<FName, int32>& Pair : GotLoose)
		{
			if (!WantLoose.Contains(Pair.Key))
			{
				bOk = false;
				Difference += FString::Printf(TEXT("extra %s x%d "), *Pair.Key.ToString(), Pair.Value);
			}
		}
		OutDetail = FString::Printf(TEXT("loose %d %s uniqueSerials=%d noFittedSerial=%d %s"),
			Inventory->GetParts().Num(), *LooseSignature(Inventory), bUnique ? 1 : 0, bNoFittedSerial ? 1 : 0,
			*Difference.TrimEnd());
		return bOk;
	}

	inline bool VerifyState(
		const ASRMarineCharacter* Marine,
		const FExpectation& E,
		bool bCheckSerials,
		const TArray<FSRPartInstance>* ExpectedSerialSource,
		FString& OutDetail)
	{
		const USRWeaponInventoryComponent* Inventory = Marine ? Marine->GetWeaponInventory() : nullptr;
		const ASRWeaponBase* Weapon = Marine ? Marine->GetEquippedWeapon() : nullptr;
		if (!Marine || !Inventory || !Weapon)
		{
			OutDetail = FString::Printf(TEXT("missing marine/inventory/weapon (marine %d inventory %d weapon %d)"),
				Marine ? 1 : 0, Inventory ? 1 : 0, Weapon ? 1 : 0);
			return false;
		}

		const FSRWeaponDefinition* Def = SRWeaponCatalog::FindWeapon(E.WeaponId);
		const TArray<FName> ExpectedCurrent = ExpectedCurrentSlots(E);
		const USkeletalMeshComponent* MarineMesh = Marine->GetMesh();
		const bool bHasSkeletalBody = MarineMesh && MarineMesh->GetSkeletalMeshAsset() != nullptr;
		const bool bAttached = Weapon->GetRootComponent()
			&& ((bHasSkeletalBody && Weapon->IsWeaponHeldInHand()
					&& Weapon->GetRootComponent()->GetAttachParent() == MarineMesh
					&& Weapon->GetRootComponent()->GetAttachSocketName() == FName(TEXT("hand_r"))
					&& Weapon->GetWeaponMountBone() == FName(TEXT("hand_r")))
				|| (!bHasSkeletalBody && Marine->GetCapsuleComponent()
					&& Weapon->GetRootComponent()->GetAttachParent() == Marine->GetCapsuleComponent()));
		const bool bWeaponOk = Def && Weapon->GetCatalogWeaponId() == E.WeaponId && bAttached && Weapon->GetOwner() == Marine;
		FString CurrentDetail;
		const bool bCurrentPartsOk = SlotsMatchIds(Weapon->GetEquippedParts(), ExpectedCurrent, CurrentDetail);
		const int32 EquippedCount = Weapon->GetEquippedPartCount();
		const int32 VisibleCount = Weapon->GetVisibleAttachmentCount();
		const bool bVisualsOk = EquippedCount == VisibleCount && EquippedCount == ExpectedCurrent.FilterByPredicate([](const FName& Id) { return !Id.IsNone(); }).Num();

		FSRWeaponBuild ViperBuild = Inventory->GetBuildForWeapon(TEXT("viper_compact"));
		FString BuildDetail;
		const bool bBuildOk = SlotsMatchIds(ViperBuild.Slots, E.ViperSlots, BuildDetail);
		FString BuildForCurrentDetail;
		const bool bCurrentBuildOk = SlotsMatchIds(Inventory->GetBuildForWeapon(E.WeaponId).Slots, ExpectedCurrent, BuildForCurrentDetail);

		FString LooseDetail;
		const bool bLooseOk = VerifyLooseMatchesBuilds(Inventory, E, LooseDetail);

		const bool bInventoryOk = Inventory->GetOwnedWeaponIds().Num() == StarterWeaponCount
			&& Inventory->OwnsWeapon(E.WeaponId) && Inventory->GetAlloy() == 30;

		TArray<FSRPartInstance> StatSlots = MakeSlots(ExpectedCurrent);
		const FSRWeaponStats ExpectedStats = SRWeaponCatalog::BuildStats(SRWeaponCatalog::MakeBaseStats(*Def), StatSlots);
		const FSRWeaponStats& Stats = Weapon->GetStats();
		const bool bStatsOk = FMath::IsNearlyEqual(Stats.Damage, ExpectedStats.Damage, 0.01f)
			&& Stats.MagazineSize == ExpectedStats.MagazineSize
			&& FMath::IsNearlyEqual(Stats.ReloadTime, ExpectedStats.ReloadTime, 0.001f)
			&& FMath::IsNearlyEqual(Stats.RoundsPerMinute, ExpectedStats.RoundsPerMinute, 0.01f);

		bool bSerialsOk = true;
		if (bCheckSerials && ExpectedSerialSource)
		{
			const TArray<FSRPartInstance>& Actual = Weapon->GetEquippedParts();
			if (Actual.Num() != ExpectedSerialSource->Num())
			{
				bSerialsOk = false;
			}
			else
			{
				for (int32 i = 0; i < Actual.Num(); ++i)
				{
					if (Actual[i].PartId != (*ExpectedSerialSource)[i].PartId
						|| Actual[i].Serial != (*ExpectedSerialSource)[i].Serial
						|| Actual[i].UpgradeLevel != (*ExpectedSerialSource)[i].UpgradeLevel)
					{
						bSerialsOk = false;
					}
				}
			}
		}

		OutDetail = FString::Printf(
			TEXT("weapon=%s attached=%d owner=%d parts=%s build=%s loose=%s alloy=%d owned=%d stats=(dmg %.1f mag %d rpm %.0f) serialsPreserved=%d flags=(weapon %d parts %d visuals %d eq %d vis %d build %d currentBuild %d loose %d inventory %d stats %d serials %d) | parts %s | build %s | currentBuild %s"),
			Weapon->IsCatalogWeapon() ? *Weapon->GetCatalogWeaponId().ToString() : TEXT("non-catalog"),
			bAttached ? 1 : 0, Weapon->GetOwner() == Marine ? 1 : 0,
			*SlotSignature(Weapon->GetEquippedParts()), *SlotSignature(ViperBuild.Slots), *LooseDetail,
			Inventory->GetAlloy(), Inventory->GetOwnedWeaponIds().Num(),
			Stats.Damage, Stats.MagazineSize, Stats.RoundsPerMinute, bSerialsOk ? 1 : 0,
			bWeaponOk ? 1 : 0, bCurrentPartsOk ? 1 : 0, bVisualsOk ? 1 : 0, EquippedCount, VisibleCount,
			bBuildOk ? 1 : 0, bCurrentBuildOk ? 1 : 0, bLooseOk ? 1 : 0, bInventoryOk ? 1 : 0, bStatsOk ? 1 : 0, bSerialsOk ? 1 : 0,
			*CurrentDetail, *BuildDetail, *BuildForCurrentDetail);
		return bWeaponOk && bCurrentPartsOk && bVisualsOk && bBuildOk && bCurrentBuildOk && bLooseOk && bInventoryOk && bStatsOk && bSerialsOk;
	}

	/**
	 * Checks the looping body montage on one Marine copy. The montage must match the expected
	 * state and weapon family, play on the Marine skeleton, and advance in time.
	 */
	inline bool VerifyBodyMontage(
		const ASRMarineCharacter* Marine,
		const FString& ExpectedState,
		const FString& ExpectedFamily,
		const FName ExpectedWeaponId,
		FString& OutDetail)
	{
		const ASRWeaponBase* Weapon = Marine ? Marine->GetEquippedWeapon() : nullptr;
		const USkeletalMeshComponent* Mesh = Marine ? Marine->GetMesh() : nullptr;
		const USkeletalMesh* SkinnedMesh = Mesh ? Mesh->GetSkeletalMeshAsset() : nullptr;
		const USkeleton* MeshSkeleton = SkinnedMesh ? SkinnedMesh->GetSkeleton() : nullptr;
		const UAnimMontage* Montage = Marine ? Marine->GetActiveBodyAnimationMontage() : nullptr;
		const UAnimSequence* Sequence = Montage ? Cast<UAnimSequence>(Montage->GetFirstAnimReference()) : nullptr;
		FString WeaponFamily = TEXT("none");
		if (Weapon)
		{
			switch (Weapon->GetStats().WeaponFamily)
			{
			case ESRWeaponFamily::Pistol: WeaponFamily = TEXT("Pistol"); break;
			case ESRWeaponFamily::Shotgun: WeaponFamily = TEXT("Shotgun"); break;
			case ESRWeaponFamily::Sniper: WeaponFamily = TEXT("Sniper"); break;
			case ESRWeaponFamily::Rifle:
			default: WeaponFamily = TEXT("Rifle"); break;
			}
		}
		const FString ExpectedMontage = FString::Printf(TEXT("AM_%s_%s"), *ExpectedState, *ExpectedFamily);
		const FString ActualMontage = Marine ? Marine->GetActiveBodyAnimationName() : FString();
		const FString ActualState = Marine ? Marine->GetBodyAnimationStateName() : FString();
		const FString ActualFamily = Marine ? Marine->GetBodyAnimationFamilyName() : FString();
		const float Position = Marine ? Marine->GetBodyAnimationPosition() : 0.0f;
		const float Length = Marine ? Marine->GetBodyAnimationLength() : 0.0f;
		const float Rate = Marine ? Marine->GetBodyAnimationPlayRate() : 0.0f;
		const bool bStateOk = ActualState == ExpectedState && ActualFamily == ExpectedFamily;
		const bool bNameOk = ActualMontage == ExpectedMontage;
		const bool bWeaponFamilyOk = WeaponFamily == ExpectedFamily;
		const FName ActualWeaponId = Weapon && Weapon->IsCatalogWeapon() ? Weapon->GetCatalogWeaponId() : NAME_None;
		const bool bWeaponIdOk = ActualWeaponId == ExpectedWeaponId;
		const bool bSkeletonOk = MeshSkeleton && Montage && Sequence
			&& Montage->GetSkeleton() == MeshSkeleton && Sequence->GetSkeleton() == MeshSkeleton
			&& Montage->SlotAnimTracks.Num() > 0 && Montage->GetPlayLength() > 0.05f
			&& Sequence->GetPlayLength() > 0.05f;
		const bool bPlayingOk = Marine && Marine->IsBodyAnimationPlaying()
			&& Position > 0.03f && Length > 0.05f && Rate > 0.1f;
		OutDetail = FString::Printf(
			TEXT("weapon=%s expectedWeapon=%s bodyState=%s bodyMontage=%s expected=%s bodyFamily=%s expectedFamily=%s playing=%d pos=%.2f/%.2f rate=%.2f changes=%d skeletonMatch=%d weaponFamilyOk=%d weaponIdOk=%d | state=%d name=%d playingFlags=%d"),
			ActualWeaponId.IsNone() ? TEXT("non-catalog") : *ActualWeaponId.ToString(), *ExpectedWeaponId.ToString(),
			*ActualState, *ActualMontage, *ExpectedMontage, *ActualFamily, *ExpectedFamily,
			Marine && Marine->IsBodyAnimationPlaying() ? 1 : 0, Position, Length, Rate,
			Marine ? Marine->GetBodyAnimationChangeCount() : 0, bSkeletonOk ? 1 : 0, bWeaponFamilyOk ? 1 : 0,
			bWeaponIdOk ? 1 : 0, bStateOk ? 1 : 0, bNameOk ? 1 : 0, bPlayingOk ? 1 : 0);
		return bStateOk && bNameOk && bPlayingOk && bSkeletonOk && bWeaponFamilyOk && bWeaponIdOk;
	}

	inline bool SlotsEqualWithSerials(const TArray<FSRPartInstance>& A, const TArray<FSRPartInstance>& B)
	{
		if (A.Num() != B.Num())
		{
			return false;
		}
		for (int32 i = 0; i < A.Num(); ++i)
		{
			if (A[i].PartId != B[i].PartId || A[i].Serial != B[i].Serial || A[i].UpgradeLevel != B[i].UpgradeLevel)
			{
				return false;
			}
		}
		return true;
	}

	inline TArray<FName> StressViperSlots()
	{
		TArray<FName> Slots;
		Slots.Init(NAME_None, NumSlots);
		Slots[SRWeaponCatalog::SlotIndex(ESRWeaponModSlot::Barrel)] = TEXT("barrel_long_marksman");
		Slots[SRWeaponCatalog::SlotIndex(ESRWeaponModSlot::Optic)] = TEXT("optic_compact_reddot");
		return Slots;
	}

	inline TArray<FName> StressServiceSlots()
	{
		TArray<FName> Slots;
		Slots.Init(NAME_None, NumSlots);
		Slots[SRWeaponCatalog::SlotIndex(ESRWeaponModSlot::Optic)] = TEXT("optic_long_scope");
		return Slots;
	}

	inline TArray<FName> StressCrusherSlots()
	{
		TArray<FName> Slots;
		Slots.Init(NAME_None, NumSlots);
		Slots[SRWeaponCatalog::SlotIndex(ESRWeaponModSlot::Barrel)] = TEXT("barrel_heavy_siege");
		return Slots;
	}

	/**
	 * Settled state after the stress burst:
	 *   keys: E 2 E 1 E 2 Z Z 1 E 2 Z E
	 *   weapon: crusher_magnum with barrel_heavy_siege
	 *   builds: viper keeps barrel_long_marksman + optic_compact_reddot,
	 *           service_mag_pistol fits optic_long_scope,
	 *           crusher_magnum fits barrel_heavy_siege
	 *   loose: mag_extended, stock_light_foregrip, muzzle_suppressor, core_tuned
	 * The signed detail lets the test script compare the host and client copies exactly.
	 */
	inline bool VerifyStressSettled(
		const ASRMarineCharacter* Marine,
		const TArray<FSRPartInstance>* ExpectedViperBuild,
		FString& OutDetail)
	{
		const USRWeaponInventoryComponent* Inventory = Marine ? Marine->GetWeaponInventory() : nullptr;
		const ASRWeaponBase* Weapon = Marine ? Marine->GetEquippedWeapon() : nullptr;
		if (!Marine || !Inventory || !Weapon)
		{
			OutDetail = FString::Printf(TEXT("missing marine/inventory/weapon (marine %d inventory %d weapon %d)"),
				Marine ? 1 : 0, Inventory ? 1 : 0, Weapon ? 1 : 0);
			return false;
		}
		const FName ViperId(TEXT("viper_compact"));
		const FName ServiceId(TEXT("service_mag_pistol"));
		const FName CrusherId(TEXT("crusher_magnum"));
		const FName ExpectedWeaponId = CrusherId;
		const FSRWeaponDefinition* Def = SRWeaponCatalog::FindWeapon(ExpectedWeaponId);
		if (!Def)
		{
			OutDetail = TEXT("catalog is missing crusher_magnum");
			return false;
		}

		const TArray<FName> ExpectedCurrent = StressCrusherSlots();
		const TArray<FName> ExpectedViper = StressViperSlots();
		const TArray<FName> ExpectedService = StressServiceSlots();
		const TArray<FName> ExpectedCrusher = StressCrusherSlots();
		const USkeletalMeshComponent* MarineMesh = Marine->GetMesh();
		const bool bHasSkeletalBody = MarineMesh && MarineMesh->GetSkeletalMeshAsset() != nullptr;
		const bool bAttached = Weapon->GetRootComponent()
			&& ((bHasSkeletalBody && Weapon->IsWeaponHeldInHand()
					&& Weapon->GetRootComponent()->GetAttachParent() == MarineMesh
					&& Weapon->GetRootComponent()->GetAttachSocketName() == FName(TEXT("hand_r"))
					&& Weapon->GetWeaponMountBone() == FName(TEXT("hand_r")))
				|| (!bHasSkeletalBody && Marine->GetCapsuleComponent()
					&& Weapon->GetRootComponent()->GetAttachParent() == Marine->GetCapsuleComponent()));
		const bool bWeaponOk = Weapon->GetCatalogWeaponId() == ExpectedWeaponId && bAttached && Weapon->GetOwner() == Marine;

		FString CurrentDetail;
		const bool bCurrentPartsOk = SlotsMatchIds(Weapon->GetEquippedParts(), ExpectedCurrent, CurrentDetail);
		const int32 EquippedCount = Weapon->GetEquippedPartCount();
		const int32 VisibleCount = Weapon->GetVisibleAttachmentCount();
		const bool bVisualsOk = EquippedCount == VisibleCount && EquippedCount == 1;

		const FSRWeaponBuild ViperBuild = Inventory->GetBuildForWeapon(ViperId);
		const FSRWeaponBuild ServiceBuild = Inventory->GetBuildForWeapon(ServiceId);
		const FSRWeaponBuild CrusherBuild = Inventory->GetBuildForWeapon(CrusherId);
		FString ViperDetail;
		FString ServiceDetail;
		FString CrusherDetail;
		const bool bViperOk = SlotsMatchIds(ViperBuild.Slots, ExpectedViper, ViperDetail);
		const bool bServiceOk = SlotsMatchIds(ServiceBuild.Slots, ExpectedService, ServiceDetail);
		const bool bCrusherOk = SlotsMatchIds(CrusherBuild.Slots, ExpectedCrusher, CrusherDetail);
		const bool bViperSerialsOk = !ExpectedViperBuild || SlotsEqualWithSerials(ViperBuild.Slots, *ExpectedViperBuild);
		const bool bCurrentBuildSerialsOk = SlotsEqualWithSerials(CrusherBuild.Slots, Weapon->GetEquippedParts());

		bool bOtherBuildsEmpty = true;
		for (const FSRWeaponDefinition& OtherDef : SRWeaponCatalog::GetWeapons())
		{
			if (OtherDef.WeaponId == ViperId || OtherDef.WeaponId == ServiceId || OtherDef.WeaponId == CrusherId)
			{
				continue;
			}
			for (const FSRPartInstance& Part : Inventory->GetBuildForWeapon(OtherDef.WeaponId).Slots)
			{
				if (Part.IsValid())
				{
					bOtherBuildsEmpty = false;
				}
			}
		}

		TSet<int32> FittedSerials;
		bool bFittedSerialsUnique = true;
		for (const FSRWeaponBuild* Build : { &ViperBuild, &ServiceBuild, &CrusherBuild })
		{
			for (const FSRPartInstance& Part : Build->Slots)
			{
				if (!Part.IsValid())
				{
					continue;
				}
				if (FittedSerials.Contains(Part.Serial))
				{
					bFittedSerialsUnique = false;
				}
				FittedSerials.Add(Part.Serial);
			}
		}

		FString LooseDetail;
		const bool bLooseOk = VerifyLooseMatchesBuilds(Inventory, GetExpectation(StressCase), LooseDetail);
		const TArray<FName> ExpectedLoose = {
			TEXT("mag_extended"),
			TEXT("stock_light_foregrip"),
			TEXT("muzzle_suppressor"),
			TEXT("core_tuned")
		};
		TMap<FName, int32> LooseCounts;
		for (const FSRPartInstance& Part : Inventory->GetParts())
		{
			LooseCounts.FindOrAdd(Part.PartId)++;
		}
		bool bLooseSetOk = Inventory->GetParts().Num() == ExpectedLoose.Num() && LooseCounts.Num() == ExpectedLoose.Num();
		for (const FName& Id : ExpectedLoose)
		{
			if (LooseCounts.FindRef(Id) != 1)
			{
				bLooseSetOk = false;
			}
		}

		const bool bInventoryOk = Inventory->GetOwnedWeaponIds().Num() == StarterWeaponCount
			&& Inventory->OwnsWeapon(ExpectedWeaponId) && Inventory->GetAlloy() == 30;

		TArray<FSRPartInstance> StatSlots = MakeSlots(ExpectedCurrent);
		const FSRWeaponStats ExpectedStats = SRWeaponCatalog::BuildStats(SRWeaponCatalog::MakeBaseStats(*Def), StatSlots);
		const FSRWeaponStats& Stats = Weapon->GetStats();
		const bool bStatsOk = FMath::IsNearlyEqual(Stats.Damage, ExpectedStats.Damage, 0.01f)
			&& Stats.MagazineSize == ExpectedStats.MagazineSize
			&& FMath::IsNearlyEqual(Stats.ReloadTime, ExpectedStats.ReloadTime, 0.001f)
			&& FMath::IsNearlyEqual(Stats.RoundsPerMinute, ExpectedStats.RoundsPerMinute, 0.01f);

		const FString Signature = FString::Printf(
			TEXT("weapon=%s;current=%s;viper=%s;service=%s;crusher=%s;loose=%s;owned=%d;alloy=%d"),
			*ExpectedWeaponId.ToString(), *SlotSignature(Weapon->GetEquippedParts()),
			*SlotSignature(ViperBuild.Slots), *SlotSignature(ServiceBuild.Slots),
			*SlotSignature(CrusherBuild.Slots), *LooseSignature(Inventory),
			Inventory->GetOwnedWeaponIds().Num(), Inventory->GetAlloy());

		OutDetail = FString::Printf(
			TEXT("weapon=%s attached=%d owner=%d settledSig=%s otherBuildsEmpty=%d viperSerialsPreserved=%d currentBuildSerialsMatch=%d fittedSerialsUnique=%d looseSet=%d flags=(weapon %d parts %d visuals %d service %d crusher %d viper %d loose %d looseSet %d inventory %d stats %d) | parts %s | builds %s %s %s | %s"),
			*Weapon->GetCatalogWeaponId().ToString(), bAttached ? 1 : 0, Weapon->GetOwner() == Marine ? 1 : 0,
			*Signature, bOtherBuildsEmpty ? 1 : 0, bViperSerialsOk ? 1 : 0,
			bCurrentBuildSerialsOk ? 1 : 0, bFittedSerialsUnique ? 1 : 0, bLooseSetOk ? 1 : 0,
			bWeaponOk ? 1 : 0, bCurrentPartsOk ? 1 : 0, bVisualsOk ? 1 : 0, bServiceOk ? 1 : 0,
			bCrusherOk ? 1 : 0, bViperOk ? 1 : 0, bLooseOk ? 1 : 0, bLooseSetOk ? 1 : 0,
			bInventoryOk ? 1 : 0, bStatsOk ? 1 : 0,
			*CurrentDetail, *ViperDetail, *ServiceDetail, *CrusherDetail, *LooseDetail);
		return bWeaponOk && bCurrentPartsOk && bVisualsOk && bViperOk && bServiceOk && bCrusherOk
			&& bOtherBuildsEmpty && bViperSerialsOk && bCurrentBuildSerialsOk && bFittedSerialsUnique
			&& bLooseOk && bLooseSetOk && bInventoryOk && bStatsOk;
	}

	inline TArray<FName> OverlapViperSlots()
	{
		TArray<FName> Slots;
		Slots.Init(NAME_None, NumSlots);
		Slots[SRWeaponCatalog::SlotIndex(ESRWeaponModSlot::Barrel)] = TEXT("barrel_long_marksman");
		Slots[SRWeaponCatalog::SlotIndex(ESRWeaponModSlot::Optic)] = TEXT("optic_compact_reddot");
		return Slots;
	}

	inline TArray<FName> OverlapServiceSlots()
	{
		TArray<FName> Slots;
		Slots.Init(NAME_None, NumSlots);
		Slots[SRWeaponCatalog::SlotIndex(ESRWeaponModSlot::Optic)] = TEXT("optic_long_scope");
		Slots[SRWeaponCatalog::SlotIndex(ESRWeaponModSlot::ReceiverCore)] = TEXT("core_tuned");
		return Slots;
	}

	inline TArray<FName> OverlapCrusherSlots()
	{
		TArray<FName> Slots;
		Slots.Init(NAME_None, NumSlots);
		Slots[SRWeaponCatalog::SlotIndex(ESRWeaponModSlot::Barrel)] = TEXT("barrel_heavy_siege");
		Slots[SRWeaponCatalog::SlotIndex(ESRWeaponModSlot::Magazine)] = TEXT("mag_extended");
		return Slots;
	}

	inline TArray<FName> OverlapAssaultSlots()
	{
		TArray<FName> Slots;
		Slots.Init(NAME_None, NumSlots);
		Slots[SRWeaponCatalog::SlotIndex(ESRWeaponModSlot::StockGrip)] = TEXT("stock_light_foregrip");
		return Slots;
	}

	inline TArray<FName> OverlapShotgunSlots()
	{
		TArray<FName> Slots;
		Slots.Init(NAME_None, NumSlots);
		Slots[SRWeaponCatalog::SlotIndex(ESRWeaponModSlot::Muzzle)] = TEXT("muzzle_suppressor");
		return Slots;
	}

	/**
	 * Settled state after the overlap stress burst, which starts right after the client
	 * sends the case 13 acknowledgement and runs while that acknowledgement is in flight:
	 *   keys: 3 E 4 E 5 Z Z Z 6 Z (pressed with overlap, not one clean burst)
	 *   weapon: viper_compact with barrel_long_marksman + optic_compact_reddot
	 *   builds: viper keeps barrel_long_marksman + optic_compact_reddot,
	 *           service_mag_pistol fits optic_long_scope + core_tuned,
	 *           crusher_magnum fits barrel_heavy_siege + mag_extended,
	 *           standard_assault_rifle fits stock_light_foregrip,
	 *           breach_shotgun fits muzzle_suppressor
	 *   loose: empty
	 * The signed detail lets the test script compare the host and client copies exactly.
	 */
	inline bool VerifyOverlapStressSettled(
		const ASRMarineCharacter* Marine,
		const TArray<FSRPartInstance>* ExpectedViperBuild,
		FString& OutDetail)
	{
		const USRWeaponInventoryComponent* Inventory = Marine ? Marine->GetWeaponInventory() : nullptr;
		const ASRWeaponBase* Weapon = Marine ? Marine->GetEquippedWeapon() : nullptr;
		if (!Marine || !Inventory || !Weapon)
		{
			OutDetail = FString::Printf(TEXT("missing marine/inventory/weapon (marine %d inventory %d weapon %d)"),
				Marine ? 1 : 0, Inventory ? 1 : 0, Weapon ? 1 : 0);
			return false;
		}
		const FName ViperId(TEXT("viper_compact"));
		const FName ServiceId(TEXT("service_mag_pistol"));
		const FName CrusherId(TEXT("crusher_magnum"));
		const FName AssaultId(TEXT("standard_assault_rifle"));
		const FName ShotgunId(TEXT("breach_shotgun"));
		const FName ExpectedWeaponId = ViperId;
		const FSRWeaponDefinition* Def = SRWeaponCatalog::FindWeapon(ExpectedWeaponId);
		if (!Def)
		{
			OutDetail = TEXT("catalog is missing viper_compact");
			return false;
		}

		const TArray<FName> ExpectedCurrent = OverlapViperSlots();
		const TArray<FName> ExpectedViper = OverlapViperSlots();
		const TArray<FName> ExpectedService = OverlapServiceSlots();
		const TArray<FName> ExpectedCrusher = OverlapCrusherSlots();
		const TArray<FName> ExpectedAssault = OverlapAssaultSlots();
		const TArray<FName> ExpectedShotgun = OverlapShotgunSlots();
		const USkeletalMeshComponent* MarineMesh = Marine->GetMesh();
		const bool bHasSkeletalBody = MarineMesh && MarineMesh->GetSkeletalMeshAsset() != nullptr;
		const bool bAttached = Weapon->GetRootComponent()
			&& ((bHasSkeletalBody && Weapon->IsWeaponHeldInHand()
					&& Weapon->GetRootComponent()->GetAttachParent() == MarineMesh
					&& Weapon->GetRootComponent()->GetAttachSocketName() == FName(TEXT("hand_r"))
					&& Weapon->GetWeaponMountBone() == FName(TEXT("hand_r")))
				|| (!bHasSkeletalBody && Marine->GetCapsuleComponent()
					&& Weapon->GetRootComponent()->GetAttachParent() == Marine->GetCapsuleComponent()));
		const bool bWeaponOk = Weapon->GetCatalogWeaponId() == ExpectedWeaponId && bAttached && Weapon->GetOwner() == Marine;

		FString CurrentDetail;
		const bool bCurrentPartsOk = SlotsMatchIds(Weapon->GetEquippedParts(), ExpectedCurrent, CurrentDetail);
		const int32 EquippedCount = Weapon->GetEquippedPartCount();
		const int32 VisibleCount = Weapon->GetVisibleAttachmentCount();
		const bool bVisualsOk = EquippedCount == VisibleCount && EquippedCount == 2;

		const FSRWeaponBuild ViperBuild = Inventory->GetBuildForWeapon(ViperId);
		const FSRWeaponBuild ServiceBuild = Inventory->GetBuildForWeapon(ServiceId);
		const FSRWeaponBuild CrusherBuild = Inventory->GetBuildForWeapon(CrusherId);
		const FSRWeaponBuild AssaultBuild = Inventory->GetBuildForWeapon(AssaultId);
		const FSRWeaponBuild ShotgunBuild = Inventory->GetBuildForWeapon(ShotgunId);
		FString ViperDetail;
		FString ServiceDetail;
		FString CrusherDetail;
		FString AssaultDetail;
		FString ShotgunDetail;
		const bool bViperOk = SlotsMatchIds(ViperBuild.Slots, ExpectedViper, ViperDetail);
		const bool bServiceOk = SlotsMatchIds(ServiceBuild.Slots, ExpectedService, ServiceDetail);
		const bool bCrusherOk = SlotsMatchIds(CrusherBuild.Slots, ExpectedCrusher, CrusherDetail);
		const bool bAssaultOk = SlotsMatchIds(AssaultBuild.Slots, ExpectedAssault, AssaultDetail);
		const bool bShotgunOk = SlotsMatchIds(ShotgunBuild.Slots, ExpectedShotgun, ShotgunDetail);
		const bool bViperSerialsOk = !ExpectedViperBuild || SlotsEqualWithSerials(ViperBuild.Slots, *ExpectedViperBuild);
		const bool bCurrentBuildSerialsOk = SlotsEqualWithSerials(ViperBuild.Slots, Weapon->GetEquippedParts());

		bool bOtherBuildsEmpty = true;
		for (const FSRWeaponDefinition& OtherDef : SRWeaponCatalog::GetWeapons())
		{
			if (OtherDef.WeaponId == ViperId || OtherDef.WeaponId == ServiceId || OtherDef.WeaponId == CrusherId
				|| OtherDef.WeaponId == AssaultId || OtherDef.WeaponId == ShotgunId)
			{
				continue;
			}
			for (const FSRPartInstance& Part : Inventory->GetBuildForWeapon(OtherDef.WeaponId).Slots)
			{
				if (Part.IsValid())
				{
					bOtherBuildsEmpty = false;
				}
			}
		}

		TSet<int32> FittedSerials;
		bool bFittedSerialsUnique = true;
		for (const FSRWeaponBuild* Build : { &ViperBuild, &ServiceBuild, &CrusherBuild, &AssaultBuild, &ShotgunBuild })
		{
			for (const FSRPartInstance& Part : Build->Slots)
			{
				if (!Part.IsValid())
				{
					continue;
				}
				if (FittedSerials.Contains(Part.Serial))
				{
					bFittedSerialsUnique = false;
				}
				FittedSerials.Add(Part.Serial);
			}
		}

		FString LooseDetail;
		const bool bLooseOk = VerifyLooseMatchesBuilds(Inventory, GetExpectation(OverlapStressCase), LooseDetail);
		const bool bLooseEmpty = Inventory->GetParts().Num() == 0;

		const bool bInventoryOk = Inventory->GetOwnedWeaponIds().Num() == StarterWeaponCount
			&& Inventory->OwnsWeapon(ExpectedWeaponId) && Inventory->GetAlloy() == 30;

		TArray<FSRPartInstance> StatSlots = MakeSlots(ExpectedCurrent);
		const FSRWeaponStats ExpectedStats = SRWeaponCatalog::BuildStats(SRWeaponCatalog::MakeBaseStats(*Def), StatSlots);
		const FSRWeaponStats& Stats = Weapon->GetStats();
		const bool bStatsOk = FMath::IsNearlyEqual(Stats.Damage, ExpectedStats.Damage, 0.01f)
			&& Stats.MagazineSize == ExpectedStats.MagazineSize
			&& FMath::IsNearlyEqual(Stats.ReloadTime, ExpectedStats.ReloadTime, 0.001f)
			&& FMath::IsNearlyEqual(Stats.RoundsPerMinute, ExpectedStats.RoundsPerMinute, 0.01f);

		const FString Signature = FString::Printf(
			TEXT("weapon=%s;current=%s;viper=%s;service=%s;crusher=%s;assault=%s;shotgun=%s;loose=%s;owned=%d;alloy=%d"),
			*ExpectedWeaponId.ToString(), *SlotSignature(Weapon->GetEquippedParts()),
			*SlotSignature(ViperBuild.Slots), *SlotSignature(ServiceBuild.Slots),
			*SlotSignature(CrusherBuild.Slots), *SlotSignature(AssaultBuild.Slots),
			*SlotSignature(ShotgunBuild.Slots), *LooseSignature(Inventory),
			Inventory->GetOwnedWeaponIds().Num(), Inventory->GetAlloy());

		OutDetail = FString::Printf(
			TEXT("weapon=%s attached=%d owner=%d settledSig=%s otherBuildsEmpty=%d viperSerialsPreserved=%d currentBuildSerialsMatch=%d fittedSerialsUnique=%d looseEmpty=%d flags=(weapon %d parts %d visuals %d viper %d service %d crusher %d assault %d shotgun %d loose %d looseEmpty %d inventory %d stats %d) | parts %s | builds %s %s %s %s %s | %s"),
			*Weapon->GetCatalogWeaponId().ToString(), bAttached ? 1 : 0, Weapon->GetOwner() == Marine ? 1 : 0,
			*Signature, bOtherBuildsEmpty ? 1 : 0, bViperSerialsOk ? 1 : 0,
			bCurrentBuildSerialsOk ? 1 : 0, bFittedSerialsUnique ? 1 : 0, bLooseEmpty ? 1 : 0,
			bWeaponOk ? 1 : 0, bCurrentPartsOk ? 1 : 0, bVisualsOk ? 1 : 0, bViperOk ? 1 : 0,
			bServiceOk ? 1 : 0, bCrusherOk ? 1 : 0, bAssaultOk ? 1 : 0, bShotgunOk ? 1 : 0,
			bLooseOk ? 1 : 0, bLooseEmpty ? 1 : 0, bInventoryOk ? 1 : 0, bStatsOk ? 1 : 0,
			*CurrentDetail, *ViperDetail, *ServiceDetail, *CrusherDetail, *AssaultDetail, *ShotgunDetail, *LooseDetail);
		return bWeaponOk && bCurrentPartsOk && bVisualsOk && bViperOk && bServiceOk && bCrusherOk
			&& bAssaultOk && bShotgunOk && bOtherBuildsEmpty && bViperSerialsOk && bCurrentBuildSerialsOk
			&& bFittedSerialsUnique && bLooseOk && bLooseEmpty && bInventoryOk && bStatsOk;
	}
}
