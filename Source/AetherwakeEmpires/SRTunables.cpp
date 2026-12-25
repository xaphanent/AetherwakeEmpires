#include "SRTunables.h"

namespace
{
	// Fallback so the marine always deploys, even with a broken or empty ini.
	const TArray<FSRLoadoutPreset>& BuiltInPresets()
	{
		static const TArray<FSRLoadoutPreset> Presets = []()
		{
			TArray<FSRLoadoutPreset> Result;

			FSRLoadoutPreset Light;
			Light.PresetId = TEXT("light_recon");
			Light.DisplayName = TEXT("Light Recon");
			Light.ArmorTier = ESRArmorTier::Light;
			Light.SpeedScale = 1.15f;
			Light.DamageResistance = 0.05f;
			Light.VaultHeightScale = 1.15f;
			Light.GrenadeCount = 2;
			Light.OutfitId = FName(TEXT("marine_armor_light"));
			Light.PaletteId = FName(TEXT("StandardIssue"));
			Result.Add(Light);

			FSRLoadoutPreset Medium;
			Medium.PresetId = TEXT("line_marine");
			Medium.DisplayName = TEXT("Line Marine");
			Medium.ArmorTier = ESRArmorTier::Medium;
			Medium.SpeedScale = 1.0f;
			Medium.DamageResistance = 0.2f;
			Medium.VaultHeightScale = 1.0f;
			Medium.GrenadeCount = 3;
			Medium.OutfitId = FName(TEXT("marine_armor_medium"));
			Medium.PaletteId = FName(TEXT("StandardIssue"));
			Result.Add(Medium);

			FSRLoadoutPreset Heavy;
			Heavy.PresetId = TEXT("siege_breaker");
			Heavy.DisplayName = TEXT("Siege Breaker");
			Heavy.ArmorTier = ESRArmorTier::Heavy;
			Heavy.SpeedScale = 0.82f;
			Heavy.DamageResistance = 0.4f;
			Heavy.VaultHeightScale = 0.75f;
			Heavy.GrenadeCount = 4;
			Heavy.OutfitId = FName(TEXT("marine_armor_heavy"));
			Heavy.PaletteId = FName(TEXT("StandardIssue"));
			Result.Add(Heavy);

			return Result;
		}();

		return Presets;
	}
}

USRTunables::USRTunables()
{
	CategoryName = TEXT("Game");
	SectionName = TEXT("Aetherwake Empires");
}

const USRTunables& USRTunables::Get()
{
	return *GetDefault<USRTunables>();
}

const TArray<FSRLoadoutPreset>& USRTunables::GetBuiltInPresets()
{
	return BuiltInPresets();
}

int32 USRTunables::GetPresetCount()
{
	const USRTunables& Settings = Get();
	return Settings.LoadoutPresets.Num() > 0 ? Settings.LoadoutPresets.Num() : GetBuiltInPresets().Num();
}

FSRLoadoutPreset USRTunables::GetPreset(int32 Index)
{
	const USRTunables& Settings = Get();
	const TArray<FSRLoadoutPreset>& Source = Settings.LoadoutPresets.Num() > 0 ? Settings.LoadoutPresets : GetBuiltInPresets();

	if (Source.Num() == 0)
	{
		return FSRLoadoutPreset();
	}

	return Source[FMath::Clamp(Index, 0, Source.Num() - 1)];
}
