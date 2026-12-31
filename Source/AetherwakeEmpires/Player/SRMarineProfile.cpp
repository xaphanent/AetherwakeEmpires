#include "Player/SRMarineProfile.h"

#include "HAL/FileManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Player/SRMetaProgression.h"

namespace
{
	bool ParseStrictInt(const FString& Text, int32& OutValue)
	{
		if (Text.IsEmpty())
		{
			return false;
		}
		for (int32 Index = 0; Index < Text.Len(); ++Index)
		{
			const TCHAR Char = Text[Index];
			if (Char < TEXT('0') || Char > TEXT('9'))
			{
				return false;
			}
		}
		OutValue = FCString::Atoi(*Text);
		return true;
	}

	bool AreSkillRanksEqual(const TMap<FName, int32>& A, const TMap<FName, int32>& B)
	{
		if (A.Num() != B.Num())
		{
			return false;
		}
		for (const TPair<FName, int32>& Entry : A)
		{
			const int32* Other = B.Find(Entry.Key);
			if (!Other || *Other != Entry.Value)
			{
				return false;
			}
		}
		return true;
	}
}

int32 FSRMarineProfile::GetTotalExperienceForRank(int32 Rank)
{
	int32 RequiredTotal = 0;
	int32 Step = 100;
	for (int32 CurrentRank = 1; CurrentRank < FMath::Max(1, Rank); ++CurrentRank)
	{
		RequiredTotal += Step;
		Step += 50;
	}
	return RequiredTotal;
}

int32 FSRMarineProfile::ComputeRankForExperience(int32 InExperience)
{
	int32 NewRank = 1;
	int32 RequiredTotal = 0;
	int32 Step = 100;
	while (InExperience >= RequiredTotal + Step)
	{
		RequiredTotal += Step;
		++NewRank;
		Step += 50;
	}
	return NewRank;
}

bool FSRMarineProfile::IsValid() const
{
	if (Version != CurrentVersion || Experience < 0 || Rank < 1 || SkillPoints < 0 || Currency < 0)
	{
		return false;
	}
	for (const TPair<FName, int32>& Entry : SkillRanks)
	{
		const FSRMarineSkillDefinition* Skill = SRMetaProgression::FindSkill(Entry.Key);
		if (!Skill || Entry.Value < 1 || Entry.Value > Skill->MaxRank)
		{
			return false;
		}
	}
	return true;
}

FSRMarineProfileStore& FSRMarineProfileStore::Get()
{
	static FSRMarineProfileStore Store;
	Store.EnsureLoaded();
	return Store;
}

FString FSRMarineProfileStore::GetSavePath() const
{
	return FPaths::ProjectSavedDir() / TEXT("MarineProfile.txt");
}

void FSRMarineProfileStore::EnsureLoaded()
{
	if (!bLoaded)
	{
		LoadFromDisk();
		bLoaded = true;
	}
}

void FSRMarineProfileStore::LoadFromDisk()
{
	Profile = FSRMarineProfile();
	TArray<FString> Lines;
	if (!FFileHelper::LoadFileToStringArray(Lines, *GetSavePath()))
	{
		// Missing file: keep the fresh default profile.
		return;
	}
	FSRMarineProfile Loaded;
	bool bHasVersion = false;
	bool bCorrupt = false;
	for (const FString& RawLine : Lines)
	{
		const FString Line = RawLine.TrimStartAndEnd();
		if (Line.IsEmpty())
		{
			continue;
		}
		FString Key;
		FString Value;
		if (!Line.Split(TEXT("="), &Key, &Value))
		{
			bCorrupt = true;
			break;
		}
		if (Key == TEXT("Version"))
		{
			int32 Version = 0;
			if (!ParseStrictInt(Value, Version) || Version != FSRMarineProfile::CurrentVersion)
			{
				bCorrupt = true;
				break;
			}
			bHasVersion = true;
		}
		else if (Key == TEXT("LoadoutPreset"))
		{
			int32 Value32 = 0;
			if (!ParseStrictInt(Value, Value32) || Value32 < 0) { bCorrupt = true; break; }
			Loaded.LoadoutPreset = Value32;
		}
		else if (Key == TEXT("Experience"))
		{
			int32 Value32 = 0;
			if (!ParseStrictInt(Value, Value32) || Value32 < 0) { bCorrupt = true; break; }
			Loaded.Experience = Value32;
		}
		else if (Key == TEXT("Rank"))
		{
			int32 Value32 = 0;
			if (!ParseStrictInt(Value, Value32) || Value32 < 1) { bCorrupt = true; break; }
			Loaded.Rank = Value32;
		}
		else if (Key == TEXT("SkillPoints"))
		{
			int32 Value32 = 0;
			if (!ParseStrictInt(Value, Value32) || Value32 < 0) { bCorrupt = true; break; }
			Loaded.SkillPoints = Value32;
		}
		else if (Key == TEXT("Currency"))
		{
			int32 Value32 = 0;
			if (!ParseStrictInt(Value, Value32) || Value32 < 0) { bCorrupt = true; break; }
			Loaded.Currency = Value32;
		}
		else if (Key == TEXT("OutfitId"))
		{
			Loaded.OutfitId = Value.IsEmpty() ? NAME_None : FName(*Value);
		}
		else if (Key == TEXT("PaletteId"))
		{
			Loaded.PaletteId = Value.IsEmpty() ? NAME_None : FName(*Value);
		}
		else if (Key == TEXT("WeaponId"))
		{
			Loaded.WeaponId = Value.IsEmpty() ? NAME_None : FName(*Value);
		}
		else if (Key == TEXT("Unlock"))
		{
			if (!Value.IsEmpty())
			{
				Loaded.Unlocks.AddUnique(FName(*Value));
			}
		}
		else if (Key == TEXT("Skill"))
		{
			FString SkillText;
			FString RankText;
			if (!Value.Split(TEXT(":"), &SkillText, &RankText) || SkillText.IsEmpty())
			{
				bCorrupt = true;
				break;
			}
			int32 SkillRank = 0;
			const FSRMarineSkillDefinition* Skill = SRMetaProgression::FindSkill(FName(*SkillText));
			if (!Skill || !ParseStrictInt(RankText, SkillRank) || SkillRank < 1 || SkillRank > Skill->MaxRank)
			{
				bCorrupt = true;
				break;
			}
			Loaded.SkillRanks.Add(Skill->Id, SkillRank);
		}
		else
		{
			bCorrupt = true;
			break;
		}
	}
	if (!bHasVersion || bCorrupt)
	{
		// Corrupt or unknown version: fall back to the fresh default profile.
		Profile = FSRMarineProfile();
		return;
	}
	Loaded.Rank = FSRMarineProfile::ComputeRankForExperience(Loaded.Experience);
	Profile = Loaded;
}

void FSRMarineProfileStore::SaveToDisk() const
{
	TArray<FString> Lines;
	Lines.Add(FString::Printf(TEXT("Version=%d"), Profile.Version));
	Lines.Add(FString::Printf(TEXT("LoadoutPreset=%d"), Profile.LoadoutPreset));
	Lines.Add(FString::Printf(TEXT("OutfitId=%s"), *Profile.OutfitId.ToString()));
	Lines.Add(FString::Printf(TEXT("PaletteId=%s"), *Profile.PaletteId.ToString()));
	Lines.Add(FString::Printf(TEXT("WeaponId=%s"), *Profile.WeaponId.ToString()));
	Lines.Add(FString::Printf(TEXT("Experience=%d"), Profile.Experience));
	Lines.Add(FString::Printf(TEXT("Rank=%d"), Profile.Rank));
	Lines.Add(FString::Printf(TEXT("SkillPoints=%d"), Profile.SkillPoints));
	Lines.Add(FString::Printf(TEXT("Currency=%d"), Profile.Currency));
	for (const FName& Unlock : Profile.Unlocks)
	{
		Lines.Add(FString::Printf(TEXT("Unlock=%s"), *Unlock.ToString()));
	}
	TArray<FName> SkillIds;
	Profile.SkillRanks.GetKeys(SkillIds);
	SkillIds.Sort([](const FName& A, const FName& B) { return A.ToString() < B.ToString(); });
	for (const FName& SkillId : SkillIds)
	{
		Lines.Add(FString::Printf(TEXT("Skill=%s:%d"), *SkillId.ToString(), Profile.SkillRanks.FindRef(SkillId)));
	}
	IFileManager::Get().MakeDirectory(*FPaths::GetPath(GetSavePath()), true);
	FFileHelper::SaveStringToFile(FString::Join(Lines, TEXT("\n")) + TEXT("\n"), *GetSavePath());
}

bool FSRMarineProfileStore::SaveIfChanged(const FSRMarineProfile& Before)
{
	if (Profile.Version == Before.Version && Profile.LoadoutPreset == Before.LoadoutPreset
		&& Profile.OutfitId == Before.OutfitId && Profile.PaletteId == Before.PaletteId
		&& Profile.WeaponId == Before.WeaponId && Profile.Experience == Before.Experience && Profile.Rank == Before.Rank
		&& Profile.SkillPoints == Before.SkillPoints && Profile.Currency == Before.Currency
		&& Profile.Unlocks == Before.Unlocks && AreSkillRanksEqual(Profile.SkillRanks, Before.SkillRanks))
	{
		return false;
	}
	SaveToDisk();
	return true;
}

const FSRMarineProfile& FSRMarineProfileStore::GetProfile()
{
	EnsureLoaded();
	return Profile;
}

bool FSRMarineProfileStore::GrantUnlock(FName UnlockId)
{
	EnsureLoaded();
	if (UnlockId.IsNone() || Profile.Unlocks.Contains(UnlockId))
	{
		return false;
	}
	const FSRMarineProfile Before = Profile;
	Profile.Unlocks.Add(UnlockId);
	return SaveIfChanged(Before);
}

bool FSRMarineProfileStore::HasUnlock(FName UnlockId)
{
	EnsureLoaded();
	return Profile.Unlocks.Contains(UnlockId);
}

bool FSRMarineProfileStore::SetLoadout(int32 PresetIndex, FName InOutfitId, FName InPaletteId, FName InWeaponId)
{
	EnsureLoaded();
	const FSRMarineProfile Before = Profile;
	Profile.LoadoutPreset = FMath::Max(0, PresetIndex);
	Profile.OutfitId = InOutfitId;
	Profile.PaletteId = InPaletteId;
	Profile.WeaponId = InWeaponId;
	return SaveIfChanged(Before);
}

bool FSRMarineProfileStore::AddExperience(int32 Amount)
{
	EnsureLoaded();
	if (Amount <= 0)
	{
		return false;
	}
	const FSRMarineProfile Before = Profile;
	Profile.Experience += Amount;
	const int32 NewRank = FSRMarineProfile::ComputeRankForExperience(Profile.Experience);
	if (NewRank > Profile.Rank)
	{
		Profile.SkillPoints += NewRank - Profile.Rank;
		Profile.Rank = NewRank;
	}
	return SaveIfChanged(Before);
}

bool FSRMarineProfileStore::AddSkillPoints(int32 Amount)
{
	EnsureLoaded();
	if (Amount <= 0)
	{
		return false;
	}
	const FSRMarineProfile Before = Profile;
	Profile.SkillPoints += Amount;
	return SaveIfChanged(Before);
}

bool FSRMarineProfileStore::SpendSkillPoint()
{
	EnsureLoaded();
	if (Profile.SkillPoints <= 0)
	{
		return false;
	}
	const FSRMarineProfile Before = Profile;
	--Profile.SkillPoints;
	return SaveIfChanged(Before);
}

bool FSRMarineProfileStore::PurchaseSkill(FName SkillId)
{
	EnsureLoaded();
	const FSRMarineProfile Before = Profile;
	if (!SRMetaProgression::PurchaseSkill(Profile, SkillId))
	{
		return false;
	}
	return SaveIfChanged(Before);
}

bool FSRMarineProfileStore::AddCurrency(int32 Amount)
{
	EnsureLoaded();
	if (Amount <= 0)
	{
		return false;
	}
	const FSRMarineProfile Before = Profile;
	Profile.Currency += Amount;
	return SaveIfChanged(Before);
}

bool FSRMarineProfileStore::SpendCurrency(int32 Amount)
{
	EnsureLoaded();
	if (Amount <= 0 || Profile.Currency < Amount)
	{
		return false;
	}
	const FSRMarineProfile Before = Profile;
	Profile.Currency -= Amount;
	return SaveIfChanged(Before);
}

bool FSRMarineProfileStore::PurchaseUnlock(FName UnlockId, int32 Cost)
{
	EnsureLoaded();
	if (UnlockId.IsNone() || Cost < 0 || Profile.Unlocks.Contains(UnlockId) || Profile.Currency < Cost)
	{
		return false;
	}
	const FSRMarineProfile Before = Profile;
	Profile.Currency -= Cost;
	Profile.Unlocks.AddUnique(UnlockId);
	return SaveIfChanged(Before);
}

void FSRMarineProfileStore::ResetForTest(bool bDeleteSaveFile)
{
	Profile = FSRMarineProfile();
	bLoaded = true;
	if (bDeleteSaveFile)
	{
		IFileManager::Get().Delete(*GetSavePath(), false, true, true);
	}
}

void FSRMarineProfileStore::ReloadForTest()
{
	Profile = FSRMarineProfile();
	bLoaded = false;
	EnsureLoaded();
}

void FSRMarineProfileStore::SaveForTest()
{
	EnsureLoaded();
	SaveToDisk();
}
