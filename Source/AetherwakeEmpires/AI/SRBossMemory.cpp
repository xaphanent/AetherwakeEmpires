#include "AI/SRBossMemory.h"

#include "AI/SREnemyCharacter.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"

float FSRBossFightMemory::GetAverageFightSeconds() const
{
	return Defeats > 0 ? TotalFightSeconds / static_cast<float>(Defeats) : 0.0f;
}

float FSRBossFightMemory::GetAverageKillDistance() const
{
	return Defeats > 0 ? TotalKillDistance / static_cast<float>(Defeats) : 0.0f;
}

float FSRBossFightMemory::GetCloseThreatFraction() const
{
	return TotalDamage > 0.0f ? FMath::Clamp(CloseDamage / TotalDamage, 0.0f, 1.0f) : 0.0f;
}

float FSRBossFightMemory::GetFarThreatFraction() const
{
	return TotalDamage > 0.0f ? FMath::Clamp(FarDamage / TotalDamage, 0.0f, 1.0f) : 0.0f;
}

float FSRBossFightMemory::GetCoverThreatFraction() const
{
	return TotalDamage > 0.0f ? FMath::Clamp(CoverDamage / TotalDamage, 0.0f, 1.0f) : 0.0f;
}

ESRBossFightTactic FSRBossFightMemory::GetDominantTactic() const
{
	if (TotalDamage <= 0.0f)
	{
		return ESRBossFightTactic::None;
	}
	const float Close = GetCloseThreatFraction();
	const float Far = GetFarThreatFraction();
	const float Cover = GetCoverThreatFraction();
	if (Cover >= 0.4f && Cover >= Close && Cover >= Far)
	{
		return ESRBossFightTactic::CoverFire;
	}
	return Close >= Far ? ESRBossFightTactic::CloseAssault : ESRBossFightTactic::RangedFire;
}

FSRBossMemoryStore& FSRBossMemoryStore::Get()
{
	static FSRBossMemoryStore Store;
	Store.EnsureLoaded();
	return Store;
}

FString FSRBossMemoryStore::GetSavePath() const
{
	return FPaths::ProjectSavedDir() / TEXT("BossMemory.txt");
}

void FSRBossMemoryStore::EnsureLoaded()
{
	if (!bLoaded)
	{
		LoadFromDisk();
		bLoaded = true;
	}
}

void FSRBossMemoryStore::LoadFromDisk()
{
	Memories.Reset();
	TArray<FString> Lines;
	if (!FFileHelper::LoadFileToStringArray(Lines, *GetSavePath()))
	{
		return;
	}
	uint8 CurrentArchetype = 0;
	bool bInSection = false;
	for (const FString& RawLine : Lines)
	{
		const FString Line = RawLine.TrimStartAndEnd();
		if (Line.StartsWith(TEXT("[")) && Line.EndsWith(TEXT("]")))
		{
			const int32 ArchetypeId = FCString::Atoi(*Line.Mid(1, Line.Len() - 2));
			bInSection = ArchetypeId >= 0 && ArchetypeId < static_cast<int32>(ESREnemyArchetype::Count);
			if (bInSection)
			{
				CurrentArchetype = static_cast<uint8>(ArchetypeId);
				Memories.FindOrAdd(CurrentArchetype);
			}
			continue;
		}
		if (!bInSection)
		{
			continue;
		}
		FString Key;
		FString Value;
		if (!Line.Split(TEXT("="), &Key, &Value))
		{
			continue;
		}
		FSRBossFightMemory& Memory = Memories.FindOrAdd(CurrentArchetype);
		if (Key == TEXT("Defeats")) { Memory.Defeats = FMath::Max(0, FCString::Atoi(*Value)); }
		else if (Key == TEXT("LastPlayerCount")) { Memory.LastPlayerCount = FMath::Max(1, FCString::Atoi(*Value)); }
		else if (Key == TEXT("TotalFightSeconds")) { Memory.TotalFightSeconds = FMath::Max(0.0f, FCString::Atof(*Value)); }
		else if (Key == TEXT("TotalKillDistance")) { Memory.TotalKillDistance = FMath::Max(0.0f, FCString::Atof(*Value)); }
		else if (Key == TEXT("TotalDamage")) { Memory.TotalDamage = FMath::Max(0.0f, FCString::Atof(*Value)); }
		else if (Key == TEXT("CloseDamage")) { Memory.CloseDamage = FMath::Max(0.0f, FCString::Atof(*Value)); }
		else if (Key == TEXT("FarDamage")) { Memory.FarDamage = FMath::Max(0.0f, FCString::Atof(*Value)); }
		else if (Key == TEXT("CoverDamage")) { Memory.CoverDamage = FMath::Max(0.0f, FCString::Atof(*Value)); }
		else if (Key == TEXT("LastTactic")) { Memory.LastTactic = static_cast<ESRBossFightTactic>(FMath::Clamp(FCString::Atoi(*Value), 0, 3)); }
	}
	for (auto& Pair : Memories)
	{
		Pair.Value.LastTactic = Pair.Value.GetDominantTactic();
	}
}

void FSRBossMemoryStore::SaveToDisk() const
{
	TArray<FString> Lines;
	Lines.Add(TEXT("Version=1"));
	for (const auto& Pair : Memories)
	{
		const int32 ArchetypeId = static_cast<int32>(Pair.Key);
		if (ArchetypeId <= 0 || ArchetypeId >= static_cast<int32>(ESREnemyArchetype::Count))
		{
			continue;
		}
		const FSRBossFightMemory& Memory = Pair.Value;
		Lines.Add(FString::Printf(TEXT("[%d]"), ArchetypeId));
		Lines.Add(FString::Printf(TEXT("Defeats=%d"), Memory.Defeats));
		Lines.Add(FString::Printf(TEXT("LastPlayerCount=%d"), Memory.LastPlayerCount));
		Lines.Add(FString::Printf(TEXT("TotalFightSeconds=%.3f"), Memory.TotalFightSeconds));
		Lines.Add(FString::Printf(TEXT("TotalKillDistance=%.3f"), Memory.TotalKillDistance));
		Lines.Add(FString::Printf(TEXT("TotalDamage=%.3f"), Memory.TotalDamage));
		Lines.Add(FString::Printf(TEXT("CloseDamage=%.3f"), Memory.CloseDamage));
		Lines.Add(FString::Printf(TEXT("FarDamage=%.3f"), Memory.FarDamage));
		Lines.Add(FString::Printf(TEXT("CoverDamage=%.3f"), Memory.CoverDamage));
		Lines.Add(FString::Printf(TEXT("LastTactic=%d"), static_cast<int32>(Memory.LastTactic)));
	}
	FFileHelper::SaveStringToFile(FString::Join(Lines, TEXT("\n")) + TEXT("\n"), *GetSavePath());
}

FSRBossFightMemory FSRBossMemoryStore::GetMemory(ESREnemyArchetype Archetype)
{
	EnsureLoaded();
	const uint8 Key = static_cast<uint8>(Archetype);
	if (const FSRBossFightMemory* Memory = Memories.Find(Key))
	{
		return *Memory;
	}
	return FSRBossFightMemory();
}

FSRBossFightMemory FSRBossMemoryStore::RecordDefeat(ESREnemyArchetype Archetype, int32 PlayerCount, float FightSeconds,
	float KillDistance, float TotalDamage, float CloseDamage, float FarDamage, float CoverDamage)
{
	EnsureLoaded();
	FSRBossFightMemory& Memory = Memories.FindOrAdd(static_cast<uint8>(Archetype));
	++Memory.Defeats;
	Memory.LastPlayerCount = FMath::Max(1, PlayerCount);
	Memory.TotalFightSeconds += FMath::Max(0.0f, FightSeconds);
	Memory.TotalKillDistance += FMath::Max(0.0f, KillDistance);
	Memory.TotalDamage += FMath::Max(0.0f, TotalDamage);
	Memory.CloseDamage += FMath::Max(0.0f, CloseDamage);
	Memory.FarDamage += FMath::Max(0.0f, FarDamage);
	Memory.CoverDamage += FMath::Max(0.0f, CoverDamage);
	Memory.LastTactic = Memory.GetDominantTactic();
	SaveToDisk();
	return Memory;
}

void FSRBossMemoryStore::ResetForTest(bool bDeleteSaveFile)
{
	Memories.Reset();
	bLoaded = true;
	if (bDeleteSaveFile)
	{
		IFileManager::Get().Delete(*GetSavePath(), false, true, true);
	}
}

void FSRBossMemoryStore::ReloadForTest()
{
	Memories.Reset();
	bLoaded = false;
	EnsureLoaded();
}
