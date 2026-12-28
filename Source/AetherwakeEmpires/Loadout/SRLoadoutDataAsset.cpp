#include "Loadout/SRLoadoutDataAsset.h"

FSRArmorProfile USRLoadoutDataAsset::GetArmorProfile(ESRArmorTier Tier)
{
	FSRArmorProfile Profile;
	Profile.Tier = Tier;

	switch (Tier)
	{
	case ESRArmorTier::Light:
		Profile.SpeedScale = 1.15f;
		Profile.DamageResistance = 0.05f;
		Profile.VaultHeightScale = 1.15f;
		break;
	case ESRArmorTier::Heavy:
		Profile.SpeedScale = 0.82f;
		Profile.DamageResistance = 0.40f;
		Profile.VaultHeightScale = 0.75f;
		break;
	case ESRArmorTier::Medium:
	default:
		Profile.SpeedScale = 1.0f;
		Profile.DamageResistance = 0.20f;
		Profile.VaultHeightScale = 1.0f;
		break;
	}

	return Profile;
}

FName USRLoadoutDataAsset::GetOutfitId(ESRArmorTier Tier)
{
	switch (Tier)
	{
	case ESRArmorTier::Light:
		return FName(TEXT("marine_armor_light"));
	case ESRArmorTier::Heavy:
		return FName(TEXT("marine_armor_heavy"));
	case ESRArmorTier::Medium:
	default:
		return FName(TEXT("marine_armor_medium"));
	}
}

FString USRLoadoutDataAsset::GetMeshPath(ESRArmorTier Tier)
{
	switch (Tier)
	{
	case ESRArmorTier::Light:
		return TEXT("/Game/Characters/Marine/SK_Chr_Marine_Light.SK_Chr_Marine_Light");
	case ESRArmorTier::Heavy:
		return TEXT("/Game/Characters/Marine/SK_Chr_Marine_Heavy.SK_Chr_Marine_Heavy");
	case ESRArmorTier::Medium:
	default:
		return TEXT("/Game/Characters/Marine/SK_Chr_Marine_Medium.SK_Chr_Marine_Medium");
	}
}
