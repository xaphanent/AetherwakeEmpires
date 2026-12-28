#include "Game/SRPlayerState.h"

#include "Net/UnrealNetwork.h"
#include "AetherwakeEmpires.h"

ASRPlayerState::ASRPlayerState()
{
}

void ASRPlayerState::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);
	DOREPLIFETIME(ASRPlayerState, Experience);
	DOREPLIFETIME(ASRPlayerState, Level);
	DOREPLIFETIME(ASRPlayerState, SkillPoints);
	DOREPLIFETIME(ASRPlayerState, CustomizationProfile);
}

void ASRPlayerState::AddExperience(int32 Amount)
{
	if (!HasAuthority() || Amount <= 0)
	{
		return;
	}

	Experience += Amount;
	RecomputeLevel();
}

void ASRPlayerState::RecomputeLevel()
{
	// Simple, readable curve: level N needs 100 * N XP more than level N-1.
	int32 NewLevel = 1;
	int32 RequiredTotal = 0;
	int32 Step = 100;

	while (Experience >= RequiredTotal + Step)
	{
		RequiredTotal += Step;
		++NewLevel;
		Step += 50;
	}

	if (NewLevel > Level)
	{
		SkillPoints += (NewLevel - Level);
		Level = NewLevel;
		UE_LOG(LogAetherwakeEmpires, Log, TEXT("%s reached level %d (%d skill points)"), *GetPlayerName(), Level, SkillPoints);
	}
}

void ASRPlayerState::OnRep_Progression()
{
	// HUD reads the replicated values; the skill tree UI reacts here in M5.
}

bool ASRPlayerState::IsPaletteUnlocked(FName PaletteId) const
{
	return USRCustomizationLibrary::IsPaletteUnlocked(CustomizationProfile, PaletteId);
}

bool ASRPlayerState::GrantInGamePaletteUnlock(FName PaletteId)
{
	if (!HasAuthority() || !USRCustomizationLibrary::GrantInGameUnlock(CustomizationProfile, PaletteId))
	{
		return false;
	}
	UE_LOG(LogAetherwakeEmpires, Log, TEXT("%s unlocked in-game palette %s."), *GetPlayerName(), *PaletteId.ToString());
	return true;
}

bool ASRPlayerState::GrantIapPaletteOwnership(FName PaletteId)
{
	if (!HasAuthority() || !USRCustomizationLibrary::GrantIapOwnership(CustomizationProfile, PaletteId))
	{
		return false;
	}
	UE_LOG(LogAetherwakeEmpires, Log, TEXT("%s owns IAP palette %s."), *GetPlayerName(), *PaletteId.ToString());
	return true;
}

bool ASRPlayerState::IsStoreBundleOwned(FName BundleId) const
{
	return USRCustomizationLibrary::IsBundleOwnedByIap(CustomizationProfile, BundleId);
}

bool ASRPlayerState::GrantIapBundlePurchase(FName BundleId)
{
	if (!HasAuthority() || !USRCustomizationLibrary::GrantIapBundleOwnership(CustomizationProfile, BundleId))
	{
		return false;
	}
	UE_LOG(LogAetherwakeEmpires, Log, TEXT("%s purchased IAP bundle %s."), *GetPlayerName(), *BundleId.ToString());
	return true;
}

void ASRPlayerState::OnRep_Customization()
{
}
