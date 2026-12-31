#include "Player/SRMetaProgression.h"

#include "Loadout/SRCustomizationRuntime.h"
#include "Player/SRMarineProfile.h"
#include "Weapons/SRWeaponCatalog.h"

namespace
{
	const TCHAR* const WeaponPrefix = TEXT("weapon:");
	const TCHAR* const PalettePrefix = TEXT("palette:");
	const TCHAR* const IapPalettePrefix = TEXT("iap_palette:");

	FName MakePrefixedId(const TCHAR* Prefix, FName Id)
	{
		return Id.IsNone() ? NAME_None : FName(*FString::Printf(TEXT("%s%s"), Prefix, *Id.ToString()));
	}

	bool ParsePrefixedId(FName UnlockId, const TCHAR* Prefix, FName& OutId)
	{
		const FString Text = UnlockId.ToString();
		const FString PrefixText(Prefix);
		if (!Text.StartsWith(PrefixText, ESearchCase::CaseSensitive))
		{
			return false;
		}
		const FString Rest = Text.Mid(PrefixText.Len());
		if (Rest.IsEmpty())
		{
			return false;
		}
		OutId = FName(*Rest);
		return true;
	}
}

namespace SRMetaProgression
{
	const TArray<FSRMarineSkillDefinition>& GetSkills()
	{
		static const TArray<FSRMarineSkillDefinition> Skills = []()
		{
			TArray<FSRMarineSkillDefinition> Result;
			FSRMarineSkillDefinition Vitality;
			Vitality.Id = TEXT("vitality");
			Vitality.DisplayName = TEXT("Vitality");
			Vitality.Description = TEXT("+25 maximum hull per rank.");
			Result.Add(Vitality);

			FSRMarineSkillDefinition Conditioning;
			Conditioning.Id = TEXT("conditioning");
			Conditioning.DisplayName = TEXT("Conditioning");
			Conditioning.Description = TEXT("+5% move speed per rank.");
			Conditioning.PrerequisiteId = TEXT("vitality");
			Result.Add(Conditioning);

			FSRMarineSkillDefinition Firepower;
			Firepower.Id = TEXT("firepower");
			Firepower.DisplayName = TEXT("Firepower");
			Firepower.Description = TEXT("+8% weapon damage per rank.");
			Result.Add(Firepower);

			FSRMarineSkillDefinition Scavenger;
			Scavenger.Id = TEXT("scavenger");
			Scavenger.DisplayName = TEXT("Scavenger");
			Scavenger.Description = TEXT("+15% mission credits per rank.");
			Scavenger.PrerequisiteId = TEXT("firepower");
			Result.Add(Scavenger);
			return Result;
		}();
		return Skills;
	}

	const FSRMarineSkillDefinition* FindSkill(FName SkillId)
	{
		for (const FSRMarineSkillDefinition& Skill : GetSkills())
		{
			if (Skill.Id == SkillId)
			{
				return &Skill;
			}
		}
		return nullptr;
	}

	const TArray<FName>& GetStarterWeaponIds()
	{
		static const TArray<FName> StarterIds = {
			TEXT("viper_compact"),
			TEXT("service_mag_pistol"),
			TEXT("crusher_magnum"),
			TEXT("standard_assault_rifle"),
			TEXT("breach_shotgun")
		};
		return StarterIds;
	}

	bool IsStarterWeapon(FName WeaponId)
	{
		return GetStarterWeaponIds().Contains(WeaponId);
	}

	const TArray<FSRQuartermasterItem>& GetQuartermasterItems()
	{
		static const TArray<FSRQuartermasterItem> Items = []()
		{
			TArray<FSRQuartermasterItem> Result;
			for (const FSRWeaponDefinition& Weapon : SRWeaponCatalog::GetWeapons())
			{
				if (IsStarterWeapon(Weapon.WeaponId))
				{
					continue;
				}
				FSRQuartermasterItem Item;
				Item.Id = Weapon.WeaponId;
				Item.DisplayName = Weapon.DisplayName;
				Item.Kind = TEXT("WEAPON");
				Item.TargetId = Weapon.WeaponId;
				Item.Cost = Weapon.WeaponClass == ESRArmorTier::Light ? 80
					: (Weapon.WeaponClass == ESRArmorTier::Medium ? 120 : 160);
				Item.UnlockId = MakeWeaponUnlockId(Weapon.WeaponId);
				Result.Add(Item);
			}
			const FName StarterPalette = USRCustomizationLibrary::GetStarterPaletteId();
			for (const FSRCustomizationPalette& Palette : USRCustomizationLibrary::GetPalettes())
			{
				if (Palette.Source != ESRPaletteSource::InGame || Palette.Id == StarterPalette)
				{
					continue;
				}
				FSRQuartermasterItem Item;
				Item.Id = Palette.Id;
				Item.DisplayName = Palette.DisplayName.IsEmpty() ? Palette.Id.ToString() : Palette.DisplayName;
				Item.Kind = TEXT("PALETTE");
				Item.TargetId = Palette.Id;
				Item.Cost = 50;
				Item.UnlockId = MakePaletteUnlockId(Palette.Id);
				Result.Add(Item);
			}
			return Result;
		}();
		return Items;
	}

	const FSRQuartermasterItem* FindQuartermasterItem(FName ItemId)
	{
		for (const FSRQuartermasterItem& Item : GetQuartermasterItems())
		{
			if (Item.Id == ItemId)
			{
				return &Item;
			}
		}
		return nullptr;
	}

	FName MakeWeaponUnlockId(FName WeaponId)
	{
		return MakePrefixedId(WeaponPrefix, WeaponId);
	}

	FName MakePaletteUnlockId(FName PaletteId)
	{
		return MakePrefixedId(PalettePrefix, PaletteId);
	}

	FName MakeIapPaletteUnlockId(FName PaletteId)
	{
		return MakePrefixedId(IapPalettePrefix, PaletteId);
	}

	bool ParseWeaponUnlockId(FName UnlockId, FName& OutWeaponId)
	{
		return ParsePrefixedId(UnlockId, WeaponPrefix, OutWeaponId);
	}

	bool ParsePaletteUnlockId(FName UnlockId, FName& OutPaletteId)
	{
		return ParsePrefixedId(UnlockId, PalettePrefix, OutPaletteId);
	}

	bool ParseIapPaletteUnlockId(FName UnlockId, FName& OutPaletteId)
	{
		return ParsePrefixedId(UnlockId, IapPalettePrefix, OutPaletteId);
	}

	int32 GetSkillRank(const FSRMarineProfile& Profile, FName SkillId)
	{
		const int32* Rank = Profile.SkillRanks.Find(SkillId);
		return Rank ? FMath::Max(0, *Rank) : 0;
	}

	bool CanPurchaseSkill(const FSRMarineProfile& Profile, FName SkillId, FString* OutError)
	{
		const FSRMarineSkillDefinition* Skill = FindSkill(SkillId);
		if (!Skill)
		{
			if (OutError) { *OutError = TEXT("Unknown skill."); }
			return false;
		}
		if (Profile.SkillPoints <= 0)
		{
			if (OutError) { *OutError = TEXT("No skill points available."); }
			return false;
		}
		const int32 CurrentRank = GetSkillRank(Profile, SkillId);
		if (CurrentRank >= Skill->MaxRank)
		{
			if (OutError) { *OutError = TEXT("Skill is already at maximum rank."); }
			return false;
		}
		if (!Skill->PrerequisiteId.IsNone()
			&& GetSkillRank(Profile, Skill->PrerequisiteId) < Skill->PrerequisiteRank)
		{
			if (OutError) { *OutError = TEXT("Skill prerequisite is not met."); }
			return false;
		}
		return true;
	}

	bool PurchaseSkill(FSRMarineProfile& Profile, FName SkillId)
	{
		if (!CanPurchaseSkill(Profile, SkillId))
		{
			return false;
		}
		Profile.SkillRanks.FindOrAdd(SkillId) += 1;
		--Profile.SkillPoints;
		return true;
	}

	bool OwnsQuartermasterItem(const FSRMarineProfile& Profile, FName ItemId)
	{
		const FSRQuartermasterItem* Item = FindQuartermasterItem(ItemId);
		return Item && Profile.Unlocks.Contains(Item->UnlockId);
	}

	bool CanPurchaseQuartermasterItem(const FSRMarineProfile& Profile, FName ItemId, FString* OutError)
	{
		const FSRQuartermasterItem* Item = FindQuartermasterItem(ItemId);
		if (!Item)
		{
			if (OutError) { *OutError = TEXT("Unknown Quartermaster item."); }
			return false;
		}
		if (Profile.Unlocks.Contains(Item->UnlockId))
		{
			if (OutError) { *OutError = TEXT("Item is already owned."); }
			return false;
		}
		if (Item->Kind == TEXT("PALETTE"))
		{
			const FSRCustomizationPalette* Palette = USRCustomizationLibrary::FindPalette(Item->TargetId);
			if (!Palette || Palette->Source != ESRPaletteSource::InGame)
			{
				if (OutError) { *OutError = TEXT("Only in-game palettes are sold by the Quartermaster."); }
				return false;
			}
		}
		if (Profile.Currency < Item->Cost)
		{
			if (OutError) { *OutError = TEXT("Not enough credits."); }
			return false;
		}
		return true;
	}

	bool PurchaseQuartermasterItem(FSRMarineProfile& Profile, FName ItemId)
	{
		const FSRQuartermasterItem* Item = FindQuartermasterItem(ItemId);
		if (!Item || !CanPurchaseQuartermasterItem(Profile, ItemId))
		{
			return false;
		}
		Profile.Currency -= Item->Cost;
		Profile.Unlocks.AddUnique(Item->UnlockId);
		return true;
	}

	float GetMaxHealthBonus(int32 Rank)
	{
		return 25.0f * FMath::Clamp(Rank, 0, 3);
	}

	float GetMoveSpeedMultiplier(int32 Rank)
	{
		return 1.0f + 0.05f * FMath::Clamp(Rank, 0, 3);
	}

	float GetDamageMultiplier(int32 Rank)
	{
		return 1.0f + 0.08f * FMath::Clamp(Rank, 0, 3);
	}

	float GetCurrencyMultiplier(int32 Rank)
	{
		return 1.0f + 0.15f * FMath::Clamp(Rank, 0, 3);
	}
}
