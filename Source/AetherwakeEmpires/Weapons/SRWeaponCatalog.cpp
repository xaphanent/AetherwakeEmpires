#include "Weapons/SRWeaponCatalog.h"

namespace
{
	FSRPartModifiers DamageRangeBarrel(float Damage, float Range, float Ads, float Recoil, float Noise)
	{
		FSRPartModifiers M;
		M.DamagePercent = Damage;
		M.RangePercent = Range;
		M.AdsSpeedPercent = Ads;
		M.RecoilControlPercent = Recoil;
		M.NoiseMeters = Noise;
		return M;
	}

	FSRWeaponDefinition MakeWeapon(
		const TCHAR* Id, const TCHAR* Name, ESRWeaponFamily Family, ESRArmorTier Tier,
		float Damage, float Rpm, int32 Mag, float Accuracy, float Noise, float Reload,
		int32 Pellets, bool bAutomatic, float LengthCm, float GripBehindCenterFraction, FLinearColor Color, float SoundPitch,
		float MuzzleHeightCm)
	{
		FSRWeaponDefinition D;
		D.WeaponId = FName(Id);
		D.DisplayName = Name;
		D.Family = Family;
		D.WeaponClass = Tier;
		D.Damage = Damage;
		D.RoundsPerMinute = Rpm;
		D.MagazineSize = Mag;
		D.Accuracy = Accuracy;
		D.NoiseMeters = Noise;
		D.ReloadTime = Reload;
		D.Pellets = Pellets;
		D.RangeCm = 12000.0f + Noise * 80.0f;
		D.bAutomatic = bAutomatic;
		D.LengthCm = LengthCm;
		D.MuzzleHeightCm = MuzzleHeightCm;
		D.GripBehindCenterFraction = GripBehindCenterFraction;
		D.BodyColor = Color;
		D.SoundPitch = SoundPitch;
		return D;
	}

	FSRPartDefinition MakePart(
		const TCHAR* Id, const TCHAR* Name, ESRWeaponModSlot Slot, ESRPartRarity Rarity,
		const FSRPartModifiers& Mods, FLinearColor Color)
	{
		FSRPartDefinition D;
		D.PartId = FName(Id);
		D.DisplayName = Name;
		D.Slot = Slot;
		D.Rarity = Rarity;
		D.Modifiers = Mods;
		D.AccentColor = Color;
		return D;
	}

	float Improve(float Value, float Level)
	{
		if (FMath::IsNearlyZero(Value))
		{
			return 0.0f;
		}
		const float Up = 1.0f + 0.04f * FMath::Clamp(Level, 0, SRWeaponCatalog::MaxUpgradeLevel);
		const float Down = FMath::Max(0.4f, 1.0f - 0.04f * FMath::Clamp(Level, 0, SRWeaponCatalog::MaxUpgradeLevel));
		return Value > 0.0f ? Value * Up : Value * Down;
	}
}

namespace SRWeaponCatalog
{
	const TArray<FSRWeaponDefinition>& GetWeapons()
	{
		static const TArray<FSRWeaponDefinition> Weapons = {
			// Pistols
			// Pistols are hand-sized: the body lengths are half the first pass values, which
			// looked about twice as large as the Marine hand in normal play.
			MakeWeapon(TEXT("viper_compact"), TEXT("Viper Compact"), ESRWeaponFamily::Pistol, ESRArmorTier::Light,
				18.0f, 720.0f, 20, 0.85f, 25.0f, 1.2f, 1, false, 20.0f, 0.34f, FLinearColor(0.20f, 0.26f, 0.30f), 1.25f, 2.9f),
			MakeWeapon(TEXT("service_mag_pistol"), TEXT("Service Mag-Pistol"), ESRWeaponFamily::Pistol, ESRArmorTier::Medium,
				28.0f, 480.0f, 15, 0.90f, 35.0f, 1.4f, 1, false, 23.5f, 0.34f, FLinearColor(0.28f, 0.30f, 0.26f), 1.05f, 4.5f),
			MakeWeapon(TEXT("crusher_magnum"), TEXT("Crusher Magnum"), ESRWeaponFamily::Pistol, ESRArmorTier::Heavy,
				55.0f, 180.0f, 8, 0.88f, 50.0f, 2.1f, 1, false, 28.5f, 0.34f, FLinearColor(0.36f, 0.24f, 0.18f), 0.82f, 4.3f),
			// Rifles
			MakeWeapon(TEXT("scout_carbine"), TEXT("Scout Carbine"), ESRWeaponFamily::Rifle, ESRArmorTier::Light,
				22.0f, 850.0f, 40, 0.78f, 40.0f, 1.8f, 1, true, 70.0f, 0.10f, FLinearColor(0.18f, 0.28f, 0.32f), 1.12f, 7.7f),
			MakeWeapon(TEXT("standard_assault_rifle"), TEXT("Standard Assault Rifle"), ESRWeaponFamily::Rifle, ESRArmorTier::Medium,
				32.0f, 600.0f, 30, 0.82f, 55.0f, 2.2f, 1, true, 88.0f, 0.19f, FLinearColor(0.22f, 0.25f, 0.27f), 1.00f, 7.7f),
			MakeWeapon(TEXT("heavy_assault_cannon"), TEXT("Heavy Assault Cannon"), ESRWeaponFamily::Rifle, ESRArmorTier::Heavy,
				65.0f, 280.0f, 20, 0.75f, 75.0f, 3.0f, 1, true, 104.0f, 0.245f, FLinearColor(0.32f, 0.22f, 0.18f), 0.72f, 7.7f),
			// Shotguns (8 pellets per shot)
			MakeWeapon(TEXT("tactical_auto_shotgun"), TEXT("Tactical Auto Shotgun"), ESRWeaponFamily::Shotgun, ESRArmorTier::Light,
				12.0f, 280.0f, 8, 0.65f, 45.0f, 2.5f, 8, true, 72.0f, 0.11f, FLinearColor(0.24f, 0.27f, 0.20f), 0.90f, 3.5f),
			MakeWeapon(TEXT("breach_shotgun"), TEXT("Breach Shotgun"), ESRWeaponFamily::Shotgun, ESRArmorTier::Medium,
				18.0f, 120.0f, 6, 0.60f, 60.0f, 3.2f, 8, false, 92.0f, 0.16f, FLinearColor(0.30f, 0.26f, 0.20f), 0.80f, 3.2f),
			MakeWeapon(TEXT("devastator_shotgun"), TEXT("Devastator Shotgun"), ESRWeaponFamily::Shotgun, ESRArmorTier::Heavy,
				28.0f, 60.0f, 4, 0.55f, 85.0f, 4.0f, 8, false, 110.0f, 0.14f, FLinearColor(0.34f, 0.20f, 0.16f), 0.62f, 4.5f),
			// Snipers
			MakeWeapon(TEXT("marksman_carbine"), TEXT("Marksman Carbine"), ESRWeaponFamily::Sniper, ESRArmorTier::Light,
				45.0f, 360.0f, 15, 0.95f, 50.0f, 2.0f, 1, false, 92.0f, 0.25f, FLinearColor(0.20f, 0.24f, 0.30f), 0.95f, 5.8f),
			MakeWeapon(TEXT("bolt_action_sniper"), TEXT("Bolt-Action Sniper"), ESRWeaponFamily::Sniper, ESRArmorTier::Medium,
				85.0f, 60.0f, 8, 0.98f, 70.0f, 2.8f, 1, false, 118.0f, 0.31f, FLinearColor(0.20f, 0.22f, 0.24f), 0.76f, 0.5f),
			MakeWeapon(TEXT("anti_materiel_rifle"), TEXT("Anti-Materiel Rifle"), ESRWeaponFamily::Sniper, ESRArmorTier::Heavy,
				150.0f, 30.0f, 5, 0.96f, 100.0f, 4.5f, 1, false, 140.0f, 0.34f, FLinearColor(0.30f, 0.18f, 0.16f), 0.55f, 7.7f),
		};
		return Weapons;
	}

	const TArray<FSRPartDefinition>& GetParts()
	{
		static const TArray<FSRPartDefinition> Parts = []()
		{
			TArray<FSRPartDefinition> P;

			FSRPartModifiers ShortBarrel;
			ShortBarrel.DamagePercent = 0.05f;
			ShortBarrel.RangePercent = 0.04f;
			ShortBarrel.AdsSpeedPercent = 0.08f;
			ShortBarrel.NoiseMeters = -1.5f;
			P.Add(MakePart(TEXT("barrel_short_tactical"), TEXT("Short Tactical Barrel"), ESRWeaponModSlot::Barrel,
				ESRPartRarity::Common, ShortBarrel, FLinearColor(0.55f, 0.58f, 0.60f)));
			P.Add(MakePart(TEXT("barrel_long_marksman"), TEXT("Long Marksman Barrel"), ESRWeaponModSlot::Barrel,
				ESRPartRarity::Rare, DamageRangeBarrel(0.12f, 0.18f, -0.08f, -0.05f, 10.0f), FLinearColor(0.20f, 0.45f, 0.95f)));
			P.Add(MakePart(TEXT("barrel_heavy_siege"), TEXT("Heavy Siege Barrel"), ESRWeaponModSlot::Barrel,
				ESRPartRarity::Epic, DamageRangeBarrel(0.20f, 0.24f, -0.16f, -0.10f, 18.0f), FLinearColor(0.62f, 0.30f, 0.90f)));

			FSRPartModifiers RedDot;
			RedDot.AccuracyPercent = 0.12f;
			RedDot.AdsSpeedPercent = 0.04f;
			P.Add(MakePart(TEXT("optic_compact_reddot"), TEXT("Compact Red-Dot Optic"), ESRWeaponModSlot::Optic,
				ESRPartRarity::Common, RedDot, FLinearColor(0.45f, 0.60f, 0.58f)));
			FSRPartModifiers Holo;
			Holo.AccuracyPercent = 0.22f;
			Holo.AdsSpeedPercent = -0.04f;
			Holo.RangePercent = 0.06f;
			P.Add(MakePart(TEXT("optic_holo_marksman"), TEXT("Marksman Holo Sight"), ESRWeaponModSlot::Optic,
				ESRPartRarity::Uncommon, Holo, FLinearColor(0.30f, 0.72f, 0.40f)));
			FSRPartModifiers Scope;
			Scope.AccuracyPercent = 0.35f;
			Scope.AdsSpeedPercent = -0.14f;
			Scope.RangePercent = 0.12f;
			P.Add(MakePart(TEXT("optic_long_scope"), TEXT("Long-Range Scope"), ESRWeaponModSlot::Optic,
				ESRPartRarity::Epic, Scope, FLinearColor(0.55f, 0.34f, 0.88f)));

			FSRPartModifiers ExtendedMag;
			ExtendedMag.MagazinePercent = 0.25f;
			ExtendedMag.ReloadSpeedPercent = -0.05f;
			P.Add(MakePart(TEXT("mag_extended"), TEXT("Extended Magazine"), ESRWeaponModSlot::Magazine,
				ESRPartRarity::Common, ExtendedMag, FLinearColor(0.58f, 0.58f, 0.50f)));
			FSRPartModifiers DrumMag;
			DrumMag.MagazinePercent = 0.60f;
			DrumMag.ReloadSpeedPercent = -0.16f;
			DrumMag.AdsSpeedPercent = -0.05f;
			P.Add(MakePart(TEXT("mag_drum"), TEXT("High-Capacity Drum"), ESRWeaponModSlot::Magazine,
				ESRPartRarity::Rare, DrumMag, FLinearColor(0.24f, 0.48f, 0.92f)));
			FSRPartModifiers QuickMag;
			QuickMag.MagazinePercent = 0.15f;
			QuickMag.ReloadSpeedPercent = 0.22f;
			QuickMag.AdsSpeedPercent = 0.05f;
			P.Add(MakePart(TEXT("mag_quickdraw"), TEXT("Quick-Draw Magazine"), ESRWeaponModSlot::Magazine,
				ESRPartRarity::Uncommon, QuickMag, FLinearColor(0.28f, 0.70f, 0.42f)));

			FSRPartModifiers Foregrip;
			Foregrip.RecoilControlPercent = 0.10f;
			Foregrip.AdsSpeedPercent = 0.06f;
			P.Add(MakePart(TEXT("stock_light_foregrip"), TEXT("Light Foregrip"), ESRWeaponModSlot::StockGrip,
				ESRPartRarity::Common, Foregrip, FLinearColor(0.55f, 0.55f, 0.58f)));
			FSRPartModifiers CombatStock;
			CombatStock.RecoilControlPercent = 0.22f;
			CombatStock.AccuracyPercent = 0.06f;
			CombatStock.AdsSpeedPercent = -0.05f;
			P.Add(MakePart(TEXT("stock_combat"), TEXT("Combat Stock"), ESRWeaponModSlot::StockGrip,
				ESRPartRarity::Rare, CombatStock, FLinearColor(0.22f, 0.46f, 0.94f)));
			FSRPartModifiers SiegeStock;
			SiegeStock.RecoilControlPercent = 0.38f;
			SiegeStock.AdsSpeedPercent = -0.16f;
			SiegeStock.AccuracyPercent = 0.08f;
			P.Add(MakePart(TEXT("stock_heavy_siege"), TEXT("Heavy Siege Stock"), ESRWeaponModSlot::StockGrip,
				ESRPartRarity::Epic, SiegeStock, FLinearColor(0.62f, 0.32f, 0.90f)));

			FSRPartModifiers Compensator;
			Compensator.RecoilControlPercent = 0.12f;
			Compensator.NoiseMeters = 5.0f;
			P.Add(MakePart(TEXT("muzzle_compensator"), TEXT("Muzzle Compensator"), ESRWeaponModSlot::Muzzle,
				ESRPartRarity::Common, Compensator, FLinearColor(0.58f, 0.55f, 0.48f)));
			FSRPartModifiers Suppressor;
			Suppressor.NoiseMeters = -18.0f;
			Suppressor.DamagePercent = -0.05f;
			Suppressor.RecoilControlPercent = 0.04f;
			Suppressor.AdsSpeedPercent = -0.03f;
			P.Add(MakePart(TEXT("muzzle_suppressor"), TEXT("Suppressor"), ESRWeaponModSlot::Muzzle,
				ESRPartRarity::Rare, Suppressor, FLinearColor(0.20f, 0.46f, 0.95f)));
			FSRPartModifiers Breacher;
			Breacher.ArmorPenetrationPercent = 0.15f;
			Breacher.DamagePercent = 0.04f;
			Breacher.NoiseMeters = 12.0f;
			Breacher.RecoilControlPercent = -0.06f;
			P.Add(MakePart(TEXT("muzzle_breacher"), TEXT("Breacher Muzzle"), ESRWeaponModSlot::Muzzle,
				ESRPartRarity::Epic, Breacher, FLinearColor(0.64f, 0.32f, 0.90f)));

			FSRPartModifiers StandardCore;
			StandardCore.FireRatePercent = 0.06f;
			StandardCore.DamagePercent = 0.03f;
			StandardCore.ReloadSpeedPercent = 0.03f;
			P.Add(MakePart(TEXT("core_standard"), TEXT("Standard Receiver"), ESRWeaponModSlot::ReceiverCore,
				ESRPartRarity::Uncommon, StandardCore, FLinearColor(0.30f, 0.68f, 0.42f)));
			FSRPartModifiers TunedCore;
			TunedCore.FireRatePercent = 0.12f;
			TunedCore.DamagePercent = 0.06f;
			TunedCore.ReloadSpeedPercent = 0.06f;
			P.Add(MakePart(TEXT("core_tuned"), TEXT("Tuned Receiver"), ESRWeaponModSlot::ReceiverCore,
				ESRPartRarity::Rare, TunedCore, FLinearColor(0.22f, 0.46f, 0.94f)));
			FSRPartModifiers OverclockedCore;
			OverclockedCore.FireRatePercent = 0.20f;
			OverclockedCore.DamagePercent = 0.15f;
			OverclockedCore.NoiseMeters = 8.0f;
			OverclockedCore.ConsecutiveBonusChance = 0.20f;
			P.Add(MakePart(TEXT("core_overclocked"), TEXT("Overclocked Core"), ESRWeaponModSlot::ReceiverCore,
				ESRPartRarity::Legendary, OverclockedCore, FLinearColor(1.0f, 0.58f, 0.12f)));

			return P;
		}();
		return Parts;
	}

	FString GetWeaponMeshPath(const FName& WeaponId)
	{
		TArray<FString> Parts;
		WeaponId.ToString().ParseIntoArray(Parts, TEXT("_"));
		FString Pascal;
		for (const FString& Part : Parts)
		{
			if (Part.IsEmpty())
			{
				continue;
			}
			Pascal += Part.Left(1).ToUpper() + Part.Mid(1);
		}
		return FString::Printf(TEXT("/Game/Weapons/SM_Wpn_%s.SM_Wpn_%s"), *Pascal, *Pascal);
	}

	const FSRWeaponDefinition* FindWeapon(const FName& WeaponId)
	{
		for (const FSRWeaponDefinition& D : GetWeapons())
		{
			if (D.WeaponId == WeaponId)
			{
				return &D;
			}
		}
		return nullptr;
	}

	const FSRPartDefinition* FindPart(const FName& PartId)
	{
		for (const FSRPartDefinition& D : GetParts())
		{
			if (D.PartId == PartId)
			{
				return &D;
			}
		}
		return nullptr;
	}

	int32 SlotIndex(ESRWeaponModSlot Slot)
	{
		return static_cast<int32>(Slot);
	}

	ESRWeaponModSlot SlotFromIndex(int32 Index)
	{
		if (Index < 0 || Index >= NumModSlots)
		{
			return ESRWeaponModSlot::Count;
		}
		return static_cast<ESRWeaponModSlot>(Index);
	}

	FString GetSlotName(ESRWeaponModSlot Slot)
	{
		switch (Slot)
		{
		case ESRWeaponModSlot::Barrel: return TEXT("Barrel");
		case ESRWeaponModSlot::Optic: return TEXT("Optic");
		case ESRWeaponModSlot::Magazine: return TEXT("Magazine");
		case ESRWeaponModSlot::StockGrip: return TEXT("Stock / Grip");
		case ESRWeaponModSlot::Muzzle: return TEXT("Muzzle");
		case ESRWeaponModSlot::ReceiverCore: return TEXT("Receiver / Core");
		default: return TEXT("None");
		}
	}

	FString GetRarityName(ESRPartRarity Rarity)
	{
		switch (Rarity)
		{
		case ESRPartRarity::Common: return TEXT("Common");
		case ESRPartRarity::Uncommon: return TEXT("Uncommon");
		case ESRPartRarity::Rare: return TEXT("Rare");
		case ESRPartRarity::Epic: return TEXT("Epic");
		case ESRPartRarity::Legendary: return TEXT("Legendary");
		default: return TEXT("Common");
		}
	}

	FString GetFamilyName(ESRWeaponFamily Family)
	{
		switch (Family)
		{
		case ESRWeaponFamily::Pistol: return TEXT("Pistol");
		case ESRWeaponFamily::Rifle: return TEXT("Rifle");
		case ESRWeaponFamily::Shotgun: return TEXT("Shotgun");
		case ESRWeaponFamily::Sniper: return TEXT("Sniper");
		default: return TEXT("Rifle");
		}
	}

	FLinearColor GetRarityColor(ESRPartRarity Rarity)
	{
		switch (Rarity)
		{
		case ESRPartRarity::Common: return FLinearColor(0.62f, 0.64f, 0.66f);
		case ESRPartRarity::Uncommon: return FLinearColor(0.28f, 0.72f, 0.40f);
		case ESRPartRarity::Rare: return FLinearColor(0.22f, 0.46f, 0.95f);
		case ESRPartRarity::Epic: return FLinearColor(0.64f, 0.32f, 0.92f);
		case ESRPartRarity::Legendary: return FLinearColor(1.0f, 0.58f, 0.12f);
		default: return FLinearColor::White;
		}
	}

	FSRWeaponStats MakeBaseStats(const FSRWeaponDefinition& D)
	{
		FSRWeaponStats S;
		S.WeaponId = D.WeaponId;
		S.Damage = D.Damage;
		S.RoundsPerMinute = D.RoundsPerMinute;
		S.MagazineSize = D.MagazineSize;
		S.ReloadTime = D.ReloadTime;
		S.Range = D.RangeCm;
		S.bHitscan = true;
		S.Accuracy = D.Accuracy;
		S.SpreadDegrees = FMath::Clamp((1.0f - D.Accuracy) * 8.0f + 0.2f, 0.15f, 6.0f);
		S.NoiseMeters = D.NoiseMeters;
		S.Pellets = D.Pellets;
		S.WeaponClass = D.WeaponClass;
		S.WeaponFamily = D.Family;
		S.bAutomatic = D.bAutomatic;
		S.ArmorPenetrationPercent = 0.0f;
		S.ConsecutiveBonusChance = 0.0f;
		S.ConsecutiveBonusMultiplier = 1.25f;
		S.RecoilScale = 1.0f;
		S.AdsSpeedScale = 1.0f;
		return S;
	}

	FSRPartModifiers GetEffectiveModifiers(const FSRPartDefinition& D, int32 UpgradeLevel)
	{
		const int32 Level = FMath::Clamp(UpgradeLevel, 0, MaxUpgradeLevel);
		FSRPartModifiers M = D.Modifiers;
		if (Level == 0)
		{
			return M;
		}
		M.DamagePercent = Improve(M.DamagePercent, Level);
		M.RangePercent = Improve(M.RangePercent, Level);
		M.AccuracyPercent = Improve(M.AccuracyPercent, Level);
		M.RecoilControlPercent = Improve(M.RecoilControlPercent, Level);
		M.AdsSpeedPercent = Improve(M.AdsSpeedPercent, Level);
		M.MagazinePercent = Improve(M.MagazinePercent, Level);
		M.ReloadSpeedPercent = Improve(M.ReloadSpeedPercent, Level);
		M.FireRatePercent = Improve(M.FireRatePercent, Level);
		// Noise: negative means quieter, which is the primary effect for suppressors.
		if (M.NoiseMeters > 0.0f)
		{
			M.NoiseMeters *= FMath::Max(0.4f, 1.0f - 0.04f * Level);
		}
		else
		{
			M.NoiseMeters = Improve(M.NoiseMeters, Level);
		}
		M.ArmorPenetrationPercent = Improve(M.ArmorPenetrationPercent, Level);
		M.ConsecutiveBonusChance = Improve(M.ConsecutiveBonusChance, Level);
		return M;
	}

	void NormalizeBuild(FSRWeaponBuild& Build)
	{
		Build.Slots.SetNum(NumModSlots);
	}

	FSRWeaponStats BuildStats(const FSRWeaponStats& Base, const TArray<FSRPartInstance>& Slots)
	{
		FSRWeaponStats S = Base;
		float DamageMul = 1.0f;
		float RangeMul = 1.0f;
		float AccuracyDiv = 1.0f;
		float RecoilControl = 1.0f;
		float AdsDiv = 1.0f;
		float MagMul = 1.0f;
		float ReloadDiv = 1.0f;
		float FireRateMul = 1.0f;
		float NoiseAdd = 0.0f;
		float ArmorPenAdd = 0.0f;
		float BonusChance = 0.0f;

		for (int32 SlotIdx = 0; SlotIdx < FMath::Min(Slots.Num(), NumModSlots); ++SlotIdx)
		{
			const FSRPartInstance& Part = Slots[SlotIdx];
			if (!Part.IsValid())
			{
				continue;
			}
			const FSRPartDefinition* Def = FindPart(Part.PartId);
			if (!Def || SlotIndex(Def->Slot) != SlotIdx)
			{
				continue;
			}
			const FSRPartModifiers M = GetEffectiveModifiers(*Def, Part.UpgradeLevel);
			DamageMul *= (1.0f + M.DamagePercent);
			RangeMul *= (1.0f + M.RangePercent);
			AccuracyDiv *= (1.0f + M.AccuracyPercent);
			RecoilControl *= (1.0f + M.RecoilControlPercent);
			AdsDiv *= (1.0f + M.AdsSpeedPercent);
			MagMul *= (1.0f + M.MagazinePercent);
			ReloadDiv *= (1.0f + M.ReloadSpeedPercent);
			FireRateMul *= (1.0f + M.FireRatePercent);
			NoiseAdd += M.NoiseMeters;
			ArmorPenAdd += M.ArmorPenetrationPercent;
			BonusChance += M.ConsecutiveBonusChance;
		}

		S.Damage = FMath::Max(1.0f, Base.Damage * FMath::Max(0.25f, DamageMul));
		S.Range = FMath::Max(500.0f, Base.Range * FMath::Max(0.25f, RangeMul));
		S.SpreadDegrees = FMath::Clamp(Base.SpreadDegrees / FMath::Max(0.3f, AccuracyDiv), 0.08f, 8.0f);
		S.Accuracy = FMath::Clamp(1.0f - S.SpreadDegrees / 8.0f, 0.05f, 0.995f);
		S.RoundsPerMinute = FMath::Max(10.0f, Base.RoundsPerMinute * FireRateMul);
		S.MagazineSize = FMath::Max(1, FMath::RoundToInt(Base.MagazineSize * FMath::Max(0.25f, MagMul)));
		S.ReloadTime = FMath::Max(0.15f, Base.ReloadTime / FMath::Max(0.3f, ReloadDiv));
		S.NoiseMeters = FMath::Clamp(Base.NoiseMeters + NoiseAdd, 0.5f, 250.0f);
		S.ArmorPenetrationPercent = FMath::Clamp(Base.ArmorPenetrationPercent + ArmorPenAdd, 0.0f, 1.0f);
		S.ConsecutiveBonusChance = FMath::Clamp(Base.ConsecutiveBonusChance + BonusChance, 0.0f, 0.75f);
		S.RecoilScale = Base.RecoilScale / FMath::Max(0.25f, RecoilControl);
		S.AdsSpeedScale = Base.AdsSpeedScale / FMath::Max(0.25f, AdsDiv);
		return S;
	}

	FSRHandlingPenalty GetHandlingPenalty(ESRArmorTier HolderArmor, ESRArmorTier WeaponClass)
	{
		FSRHandlingPenalty P;
		P.TierSteps = FMath::Abs(static_cast<int32>(HolderArmor) - static_cast<int32>(WeaponClass));
		if (P.TierSteps == 1)
		{
			P.AdsTimeMultiplier = 1.40f;
			P.RecoilMultiplier = 1.35f;
			P.AimMoveSpeedScale = 0.80f;
			P.SpreadMultiplier = 1.35f;
		}
		else if (P.TierSteps >= 2)
		{
			P.AdsTimeMultiplier = 1.90f;
			P.RecoilMultiplier = 1.80f;
			P.AimMoveSpeedScale = 0.50f;
			P.SpreadMultiplier = 2.20f;
		}
		return P;
	}

	int32 GetScrapYield(ESRPartRarity Rarity)
	{
		switch (Rarity)
		{
		case ESRPartRarity::Common: return 5;
		case ESRPartRarity::Uncommon: return 12;
		case ESRPartRarity::Rare: return 25;
		case ESRPartRarity::Epic: return 50;
		case ESRPartRarity::Legendary: return 100;
		default: return 5;
		}
	}

	int32 GetUpgradeCost(int32 NextLevel)
	{
		static const int32 Costs[MaxUpgradeLevel] = {20, 40, 70, 110, 160};
		if (NextLevel < 1 || NextLevel > MaxUpgradeLevel)
		{
			return 0;
		}
		return Costs[NextLevel - 1];
	}

	FSRWeaponAnimProfile GetAnimProfile(ESRWeaponFamily Family, ESRArmorTier WeaponClass)
	{
		FSRWeaponAnimProfile P;
		switch (Family)
		{
		case ESRWeaponFamily::Pistol:
			P.BobAmplitudeCm = 0.95f;
			P.BobFrequency = 9.5f;
			P.GripRollDegrees = 3.0f;
			P.CoverTiltDegrees = 12.0f;
			P.ReloadDipCm = 8.0f;
			P.SwayScale = 1.15f;
			break;
		case ESRWeaponFamily::Shotgun:
			P.BobAmplitudeCm = 1.10f;
			P.BobFrequency = 7.2f;
			P.GripRollDegrees = 3.6f;
			P.CoverTiltDegrees = 14.0f;
			P.ReloadDipCm = 10.0f;
			P.SwayScale = 1.10f;
			break;
		case ESRWeaponFamily::Sniper:
			P.BobAmplitudeCm = 0.62f;
			P.BobFrequency = 6.0f;
			P.GripRollDegrees = 4.0f;
			P.CoverTiltDegrees = 10.0f;
			P.ReloadDipCm = 12.0f;
			P.SwayScale = 0.85f;
			break;
		case ESRWeaponFamily::Rifle:
		default:
			P.BobAmplitudeCm = 0.80f;
			P.BobFrequency = 8.2f;
			P.GripRollDegrees = 2.2f;
			P.CoverTiltDegrees = 9.0f;
			P.ReloadDipCm = 9.0f;
			P.SwayScale = 1.0f;
			break;
		}
		P.HandlingWeight = 0.78f + 0.22f * static_cast<float>(static_cast<int32>(WeaponClass));
		P.BobAmplitudeCm *= P.HandlingWeight;
		P.BobFrequency /= FMath::Max(0.5f, P.HandlingWeight);
		P.ReloadDipCm *= P.HandlingWeight;
		return P;
	}

	FString GetPoseName(ESRWeaponHeldPose Pose, ESRWeaponFamily Family)
	{
		FString Base;
		switch (Pose)
		{
		case ESRWeaponHeldPose::LocomotionWalk: Base = TEXT("Locomotion_Walk"); break;
		case ESRWeaponHeldPose::LocomotionRun: Base = TEXT("Locomotion_Run"); break;
		case ESRWeaponHeldPose::LocomotionSprint: Base = TEXT("Locomotion_Sprint"); break;
		case ESRWeaponHeldPose::CoverCrouching: Base = TEXT("Cover_Crouching"); break;
		case ESRWeaponHeldPose::CoverStanding: Base = TEXT("Cover_Standing"); break;
		case ESRWeaponHeldPose::Reloading: Base = TEXT("Reload"); break;
		case ESRWeaponHeldPose::Aiming: Base = TEXT("Aim"); break;
		case ESRWeaponHeldPose::Idle:
		default: Base = TEXT("Idle"); break;
		}
		return FString::Printf(TEXT("%s_%s"), *Base, *GetFamilyName(Family));
	}
}
