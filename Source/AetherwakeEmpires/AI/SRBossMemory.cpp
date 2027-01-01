#include "AI/SRBossMemory.h"

#include "AI/SREnemyCharacter.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerState.h"
#include "HAL/FileManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Online/CoreOnline.h"
#include "Player/SRMarineCharacter.h"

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

FString FSRBossMemoryStore::GetPlayerId(const ASRMarineCharacter* Marine)
{
	if (!Marine)
	{
		return TEXT("Player");
	}
	const APlayerState* PlayerState = nullptr;
	if (const AController* Controller = Marine->GetController())
	{
		PlayerState = Controller->PlayerState;
	}
	return GetPlayerId(PlayerState, Marine->GetName());
}

FString FSRBossMemoryStore::GetPlayerId(const APlayerState* PlayerState, const FString& FallbackName)
{
	if (PlayerState)
	{
		const FUniqueNetIdRepl& UniqueId = PlayerState->GetUniqueId();
		if (UniqueId.IsValid() && UniqueId.IsV1())
		{
			const FUniqueNetIdPtr NetId = UniqueId.GetUniqueNetId();
			if (NetId.IsValid() && NetId->IsValid())
			{
				const FString Id = NetId->ToString();
				if (!Id.IsEmpty())
				{
					return FString::Printf(TEXT("Id:%s"), *Id);
				}
			}
		}
		else if (UniqueId.IsValid() && UniqueId.IsV2())
		{
			const UE::Online::FAccountId AccountId = UniqueId.GetV2();
			const FString Id = UniqueId.ToString();
			if (!Id.IsEmpty())
			{
				return FString::Printf(TEXT("IdV2:%s:%s"),
					UE::Online::LexToString(AccountId.GetOnlineServicesType()), *Id);
			}
		}
		FString Name = PlayerState->GetPlayerName();
		if (Name.IsEmpty())
		{
			Name = TEXT("Player");
		}
		const int32 PlayerNumber = PlayerState->GetPlayerId();
		if (PlayerNumber >= 0)
		{
			return FString::Printf(TEXT("PlayerId:%d:%s"), PlayerNumber, *Name);
		}
		return Name;
	}
	return FallbackName.IsEmpty() ? FString(TEXT("Player")) : FallbackName;
}

FString FSRBossMemoryStore::GetLegacyPlayerId(const ASRMarineCharacter* Marine)
{
	if (!Marine)
	{
		return TEXT("Player");
	}
	const APlayerState* PlayerState = nullptr;
	if (const AController* Controller = Marine->GetController())
	{
		PlayerState = Controller->PlayerState;
	}
	return GetLegacyPlayerId(PlayerState, Marine->GetName());
}

FString FSRBossMemoryStore::GetLegacyPlayerId(const APlayerState* PlayerState, const FString& FallbackName)
{
	if (PlayerState)
	{
		const FString Name = PlayerState->GetPlayerName();
		if (!Name.IsEmpty())
		{
			return Name;
		}
	}
	return FallbackName.IsEmpty() ? FString(TEXT("Player")) : FallbackName;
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
	FString CurrentPlayer;
	bool bInSection = false;
	int32 FileVersion = 2;
	auto ParseMemoryValue = [](FSRBossFightMemory& Memory, const FString& Key, const FString& Value)
	{
		if (Key == TEXT("Defeats")) { Memory.Defeats = FMath::Max(0, FCString::Atoi(*Value)); }
		else if (Key == TEXT("LastPlayerCount")) { Memory.LastPlayerCount = FMath::Max(1, FCString::Atoi(*Value)); }
		else if (Key == TEXT("TotalFightSeconds")) { Memory.TotalFightSeconds = FMath::Max(0.0f, FCString::Atof(*Value)); }
		else if (Key == TEXT("TotalKillDistance")) { Memory.TotalKillDistance = FMath::Max(0.0f, FCString::Atof(*Value)); }
		else if (Key == TEXT("TotalDamage")) { Memory.TotalDamage = FMath::Max(0.0f, FCString::Atof(*Value)); }
		else if (Key == TEXT("CloseDamage")) { Memory.CloseDamage = FMath::Max(0.0f, FCString::Atof(*Value)); }
		else if (Key == TEXT("FarDamage")) { Memory.FarDamage = FMath::Max(0.0f, FCString::Atof(*Value)); }
		else if (Key == TEXT("CoverDamage")) { Memory.CoverDamage = FMath::Max(0.0f, FCString::Atof(*Value)); }
		else if (Key == TEXT("LastTactic")) { Memory.LastTactic = static_cast<ESRBossFightTactic>(FMath::Clamp(FCString::Atoi(*Value), 0, 3)); }
	};
	for (const FString& RawLine : Lines)
	{
		const FString Line = RawLine.TrimStartAndEnd();
		if (Line.StartsWith(TEXT("[")) && Line.EndsWith(TEXT("]")))
		{
			const int32 ArchetypeId = FCString::Atoi(*Line.Mid(1, Line.Len() - 2));
			bInSection = ArchetypeId >= 0 && ArchetypeId < static_cast<int32>(ESREnemyArchetype::Count);
			CurrentPlayer.Reset();
			if (bInSection)
			{
				CurrentArchetype = static_cast<uint8>(ArchetypeId);
				Memories.FindOrAdd(CurrentArchetype);
				if (FileVersion < 2)
				{
					// Version 1 stored one shared record per archetype; keep it under the default player.
					CurrentPlayer = TEXT("Player");
					Memories.FindOrAdd(CurrentArchetype).FindOrAdd(CurrentPlayer);
				}
			}
			continue;
		}
		FString Key;
		FString Value;
		if (!Line.Split(TEXT("="), &Key, &Value))
		{
			continue;
		}
		if (Key == TEXT("Version"))
		{
			FileVersion = FCString::Atoi(*Value);
			continue;
		}
		if (!bInSection)
		{
			continue;
		}
		if (Key == TEXT("Player"))
		{
			CurrentPlayer = Value.Replace(TEXT("\r"), TEXT("")).Replace(TEXT("\n"), TEXT(""));
			if (CurrentPlayer.IsEmpty())
			{
				CurrentPlayer = TEXT("Player");
			}
			Memories.FindOrAdd(CurrentArchetype).FindOrAdd(CurrentPlayer);
			continue;
		}
		if (CurrentPlayer.IsEmpty())
		{
			continue;
		}
		ParseMemoryValue(Memories.FindOrAdd(CurrentArchetype).FindOrAdd(CurrentPlayer), Key, Value);
	}
	for (auto& ArchetypePair : Memories)
	{
		for (auto& PlayerPair : ArchetypePair.Value)
		{
			PlayerPair.Value.LastTactic = PlayerPair.Value.GetDominantTactic();
		}
	}
}

void FSRBossMemoryStore::SaveToDisk() const
{
	TArray<uint8> ArchetypeKeys;
	Memories.GetKeys(ArchetypeKeys);
	ArchetypeKeys.Sort();
	TArray<FString> Lines;
	Lines.Add(TEXT("Version=2"));
	for (const uint8 ArchetypeKey : ArchetypeKeys)
	{
		const int32 ArchetypeId = static_cast<int32>(ArchetypeKey);
		if (ArchetypeId <= 0 || ArchetypeId >= static_cast<int32>(ESREnemyArchetype::Count))
		{
			continue;
		}
		const TMap<FString, FSRBossFightMemory>* PlayerMemories = Memories.Find(ArchetypeKey);
		if (!PlayerMemories)
		{
			continue;
		}
		TArray<FString> PlayerIds;
		PlayerMemories->GetKeys(PlayerIds);
		PlayerIds.Sort();
		for (const FString& PlayerId : PlayerIds)
		{
			const FSRBossFightMemory* Memory = PlayerMemories->Find(PlayerId);
			if (!Memory)
			{
				continue;
			}
			const FString SafePlayerId = PlayerId.Replace(TEXT("\r"), TEXT("")).Replace(TEXT("\n"), TEXT(""));
			Lines.Add(FString::Printf(TEXT("[%d]"), ArchetypeId));
			Lines.Add(FString::Printf(TEXT("Player=%s"), *SafePlayerId));
			Lines.Add(FString::Printf(TEXT("Defeats=%d"), Memory->Defeats));
			Lines.Add(FString::Printf(TEXT("LastPlayerCount=%d"), Memory->LastPlayerCount));
			Lines.Add(FString::Printf(TEXT("TotalFightSeconds=%.3f"), Memory->TotalFightSeconds));
			Lines.Add(FString::Printf(TEXT("TotalKillDistance=%.3f"), Memory->TotalKillDistance));
			Lines.Add(FString::Printf(TEXT("TotalDamage=%.3f"), Memory->TotalDamage));
			Lines.Add(FString::Printf(TEXT("CloseDamage=%.3f"), Memory->CloseDamage));
			Lines.Add(FString::Printf(TEXT("FarDamage=%.3f"), Memory->FarDamage));
			Lines.Add(FString::Printf(TEXT("CoverDamage=%.3f"), Memory->CoverDamage));
			Lines.Add(FString::Printf(TEXT("LastTactic=%d"), static_cast<int32>(Memory->LastTactic)));
		}
	}
	FFileHelper::SaveStringToFile(FString::Join(Lines, TEXT("\n")) + TEXT("\n"), *GetSavePath());
}

FSRBossFightMemory FSRBossMemoryStore::GetMemory(ESREnemyArchetype Archetype, const FString& PlayerId,
	const FString& LegacyPlayerId)
{
	EnsureLoaded();
	const uint8 Key = static_cast<uint8>(Archetype);
	if (const TMap<FString, FSRBossFightMemory>* PlayerMemories = Memories.Find(Key))
	{
		if (const FSRBossFightMemory* Memory = PlayerMemories->Find(PlayerId))
		{
			return *Memory;
		}
		if (!LegacyPlayerId.IsEmpty() && LegacyPlayerId != PlayerId)
		{
			if (const FSRBossFightMemory* LegacyMemory = PlayerMemories->Find(LegacyPlayerId))
			{
				return *LegacyMemory;
			}
		}
	}
	return FSRBossFightMemory();
}

FSRBossFightMemory FSRBossMemoryStore::RecordDefeat(ESREnemyArchetype Archetype, const FString& PlayerId, int32 PlayerCount,
	float FightSeconds, float KillDistance, float TotalDamage, float CloseDamage, float FarDamage, float CoverDamage,
	const FString& LegacyPlayerId)
{
	EnsureLoaded();
	const uint8 Key = static_cast<uint8>(Archetype);
	const FString SafePlayerId = PlayerId.IsEmpty() ? FString(TEXT("Player")) : PlayerId;
	TMap<FString, FSRBossFightMemory>& PlayerMemories = Memories.FindOrAdd(Key);
	FSRBossFightMemory* FoundMemory = PlayerMemories.Find(SafePlayerId);
	if (!FoundMemory)
	{
		const FSRBossFightMemory* LegacyMemory = !LegacyPlayerId.IsEmpty() && LegacyPlayerId != SafePlayerId
			? PlayerMemories.Find(LegacyPlayerId) : nullptr;
		FoundMemory = &PlayerMemories.Add(SafePlayerId, LegacyMemory ? *LegacyMemory : FSRBossFightMemory());
	}
	FSRBossFightMemory& Memory = *FoundMemory;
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

TArray<FString> FSRBossMemoryStore::GetPlayerIds(ESREnemyArchetype Archetype)
{
	EnsureLoaded();
	TArray<FString> PlayerIds;
	if (const TMap<FString, FSRBossFightMemory>* PlayerMemories = Memories.Find(static_cast<uint8>(Archetype)))
	{
		PlayerMemories->GetKeys(PlayerIds);
	}
	PlayerIds.Sort();
	return PlayerIds;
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
