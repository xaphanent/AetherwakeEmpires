#include "Game/SRPlayerState.h"

#include "Net/UnrealNetwork.h"
#include "AetherwakeEmpires.h"
#include "Player/SRMarineCharacter.h"
#include "Player/SRMarineProfile.h"
#include "Player/SRMetaProgression.h"

ASRPlayerState::ASRPlayerState()
{
}

void ASRPlayerState::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);
	DOREPLIFETIME(ASRPlayerState, Experience);
	DOREPLIFETIME(ASRPlayerState, Level);
	DOREPLIFETIME(ASRPlayerState, SkillPoints);
	DOREPLIFETIME(ASRPlayerState, Currency);
	DOREPLIFETIME(ASRPlayerState, SkillRanks);
	DOREPLIFETIME(ASRPlayerState, UnlockIds);
	DOREPLIFETIME(ASRPlayerState, CustomizationProfile);
}

int32 ASRPlayerState::GetSkillRank(FName SkillId) const
{
	for (const FSRSkillRank& Entry : SkillRanks)
	{
		if (Entry.SkillId == SkillId)
		{
			return Entry.Rank;
		}
	}
	return 0;
}

void ASRPlayerState::ApplyProfileProgress(const FSRMarineProfile& Profile)
{
	if (!HasAuthority())
	{
		return;
	}
	Experience = Profile.Experience;
	Level = FMath::Max(1, Profile.Rank);
	SkillPoints = FMath::Max(0, Profile.SkillPoints);
	Currency = FMath::Max(0, Profile.Currency);
	UnlockIds = Profile.Unlocks;
	SkillRanks.Reset();
	for (const TPair<FName, int32>& Entry : Profile.SkillRanks)
	{
		FSRSkillRank RankEntry;
		RankEntry.SkillId = Entry.Key;
		RankEntry.Rank = Entry.Value;
		SkillRanks.Add(RankEntry);
	}

	CustomizationProfile = FSRCustomizationProfile();
	for (const FName& UnlockId : UnlockIds)
	{
		FName PaletteId;
		if (SRMetaProgression::ParsePaletteUnlockId(UnlockId, PaletteId))
		{
			const FSRCustomizationPalette* Palette = USRCustomizationLibrary::FindPalette(PaletteId);
			if (Palette && Palette->Source == ESRPaletteSource::InGame)
			{
				USRCustomizationLibrary::GrantInGameUnlock(CustomizationProfile, PaletteId);
			}
		}
		else if (SRMetaProgression::ParseIapPaletteUnlockId(UnlockId, PaletteId))
		{
			const FSRCustomizationPalette* Palette = USRCustomizationLibrary::FindPalette(PaletteId);
			if (Palette && Palette->Source == ESRPaletteSource::Iap)
			{
				USRCustomizationLibrary::GrantIapOwnership(CustomizationProfile, PaletteId);
			}
		}
	}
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

void ASRPlayerState::AddCurrency(int32 Amount)
{
	if (!HasAuthority() || Amount <= 0)
	{
		return;
	}
	Currency += Amount;
}

void ASRPlayerState::SetCurrency(int32 NewCurrency)
{
	if (!HasAuthority())
	{
		return;
	}
	Currency = FMath::Max(0, NewCurrency);
}

bool ASRPlayerState::ApplySkillPurchase(FName SkillId)
{
	if (!HasAuthority() || SkillPoints <= 0 || !SRMetaProgression::FindSkill(SkillId))
	{
		return false;
	}
	for (FSRSkillRank& Entry : SkillRanks)
	{
		if (Entry.SkillId == SkillId)
		{
			++Entry.Rank;
			--SkillPoints;
			return true;
		}
	}
	FSRSkillRank NewEntry;
	NewEntry.SkillId = SkillId;
	NewEntry.Rank = 1;
	SkillRanks.Add(NewEntry);
	--SkillPoints;
	return true;
}

void ASRPlayerState::GrantPersistentUnlock(FName UnlockId)
{
	if (HasAuthority() && !UnlockId.IsNone())
	{
		UnlockIds.AddUnique(UnlockId);
	}
}

void ASRPlayerState::OnRep_Progression()
{
	if (ASRMarineCharacter* Marine = Cast<ASRMarineCharacter>(GetPawn()))
	{
		Marine->RefreshSkillEffects();
	}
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
	GrantPersistentUnlock(SRMetaProgression::MakePaletteUnlockId(PaletteId));
	FSRMarineProfileStore::Get().GrantUnlock(SRMetaProgression::MakePaletteUnlockId(PaletteId));
	UE_LOG(LogAetherwakeEmpires, Log, TEXT("%s unlocked in-game palette %s."), *GetPlayerName(), *PaletteId.ToString());
	return true;
}

bool ASRPlayerState::GrantIapPaletteOwnership(FName PaletteId)
{
	if (!HasAuthority() || !USRCustomizationLibrary::GrantIapOwnership(CustomizationProfile, PaletteId))
	{
		return false;
	}
	GrantPersistentUnlock(SRMetaProgression::MakeIapPaletteUnlockId(PaletteId));
	FSRMarineProfileStore::Get().GrantUnlock(SRMetaProgression::MakeIapPaletteUnlockId(PaletteId));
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
	if (const FSRCustomizationStoreBundle* Bundle = USRCustomizationLibrary::FindStoreBundle(BundleId))
	{
		FSRMarineProfileStore& ProfileStore = FSRMarineProfileStore::Get();
		for (const FName& PaletteId : Bundle->PaletteIds)
		{
			const FName UnlockId = SRMetaProgression::MakeIapPaletteUnlockId(PaletteId);
			GrantPersistentUnlock(UnlockId);
			ProfileStore.GrantUnlock(UnlockId);
		}
	}
	UE_LOG(LogAetherwakeEmpires, Log, TEXT("%s purchased IAP bundle %s."), *GetPlayerName(), *BundleId.ToString());
	return true;
}

void ASRPlayerState::OnRep_Customization()
{
}
