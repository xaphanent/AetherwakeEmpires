#include "AI/SRDifficulty.h"

#include "AI/SREnemyCharacter.h"
#include "AetherwakeEmpires.h"
#include "EngineUtils.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"

USRDifficultySettings::USRDifficultySettings()
{
	CategoryName = TEXT("Game");
	SectionName = TEXT("Utility Intelligence Difficulty");
}

const USRDifficultySettings& USRDifficultySettings::Get()
{
	return *GetDefault<USRDifficultySettings>();
}

FSRDifficultyProfile USRDifficultySettings::MakeBuiltInProfile(ESRDifficultyMode Mode)
{
	FSRDifficultyProfile Profile;
	Profile.Mode = Mode;
	switch (Mode)
	{
	case ESRDifficultyMode::Easy:
		Profile.EnemyHealthMultiplier = 0.80f;
		Profile.EnemyArmorMultiplier = 0.70f;
		Profile.EnemyDamageMultiplier = 0.80f;
		Profile.EnemyAccuracyMultiplier = 0.85f;
		Profile.EnemyMoveSpeedMultiplier = 0.92f;
		Profile.DecisionIntervalScale = 1.50f;
		Profile.AwarenessRangeMultiplier = 0.80f;
		break;
	case ESRDifficultyMode::Medium:
		Profile.EnemyHealthMultiplier = 1.00f;
		Profile.EnemyArmorMultiplier = 1.00f;
		Profile.EnemyDamageMultiplier = 1.00f;
		Profile.EnemyAccuracyMultiplier = 1.00f;
		Profile.EnemyMoveSpeedMultiplier = 1.00f;
		Profile.DecisionIntervalScale = 1.00f;
		Profile.AwarenessRangeMultiplier = 1.00f;
		break;
	case ESRDifficultyMode::Hard:
		Profile.EnemyHealthMultiplier = 1.35f;
		Profile.EnemyArmorMultiplier = 1.45f;
		Profile.EnemyDamageMultiplier = 1.20f;
		Profile.EnemyAccuracyMultiplier = 1.12f;
		Profile.EnemyMoveSpeedMultiplier = 1.06f;
		Profile.DecisionIntervalScale = 0.65f;
		Profile.AwarenessRangeMultiplier = 1.25f;
		break;
	case ESRDifficultyMode::Nightmare:
		Profile.EnemyHealthMultiplier = 1.80f;
		Profile.EnemyArmorMultiplier = 2.10f;
		Profile.EnemyDamageMultiplier = 1.45f;
		Profile.EnemyAccuracyMultiplier = 1.25f;
		Profile.EnemyMoveSpeedMultiplier = 1.14f;
		Profile.DecisionIntervalScale = 0.40f;
		Profile.AwarenessRangeMultiplier = 1.50f;
		break;
	default:
		break;
	}
	return Profile;
}

TArray<FSRDifficultyProfile> USRDifficultySettings::MakeBuiltInProfiles()
{
	return {
		MakeBuiltInProfile(ESRDifficultyMode::Easy),
		MakeBuiltInProfile(ESRDifficultyMode::Medium),
		MakeBuiltInProfile(ESRDifficultyMode::Hard),
		MakeBuiltInProfile(ESRDifficultyMode::Nightmare)
	};
}

FSRDifficultyProfile USRDifficultySettings::GetProfile(ESRDifficultyMode Mode) const
{
	for (const FSRDifficultyProfile& Profile : Profiles)
	{
		if (Profile.Mode == Mode)
		{
			return Profile;
		}
	}
	return MakeBuiltInProfile(Mode);
}

FSRCoopScalingProfile USRDifficultySettings::GetCoopScaling(int32 PlayerCount) const
{
	FSRCoopScalingProfile Scaling;
	const int32 MaxPlayers = FMath::Max(1, CoopMaxPlayers);
	const int32 Players = FMath::Clamp(PlayerCount, 1, MaxPlayers);
	const float ExtraPlayers = static_cast<float>(Players - 1);
	Scaling.HealthMultiplier = 1.0f + ExtraPlayers * FMath::Max(0.0f, CoopHealthPercentPerExtraPlayer) / 100.0f;
	Scaling.DamageMultiplier = 1.0f + ExtraPlayers * FMath::Max(0.0f, CoopDamagePercentPerExtraPlayer) / 100.0f;
	Scaling.EnemyCountMultiplier = 1.0f + ExtraPlayers * FMath::Max(0.0f, CoopEnemyCountPercentPerExtraPlayer) / 100.0f;
	return Scaling;
}

int32 USRDifficultySettings::GetCoopEnemyCount(int32 BaseCount, int32 PlayerCount) const
{
	const int32 SafeBase = FMath::Max(0, BaseCount);
	if (SafeBase == 0)
	{
		return 0;
	}
	const FSRCoopScalingProfile Scaling = GetCoopScaling(PlayerCount);
	return FMath::Max(SafeBase, FMath::RoundToInt(static_cast<float>(SafeBase) * Scaling.EnemyCountMultiplier));
}

bool USRDifficultySubsystem::ParseDifficultyName(const FString& Name, ESRDifficultyMode& OutMode)
{
	const FString Clean = Name.TrimStartAndEnd().ToLower();
	if (Clean == TEXT("easy") || Clean == TEXT("east"))
	{
		OutMode = ESRDifficultyMode::Easy;
		return true;
	}
	if (Clean == TEXT("medium") || Clean == TEXT("normal"))
	{
		OutMode = ESRDifficultyMode::Medium;
		return true;
	}
	if (Clean == TEXT("hard"))
	{
		OutMode = ESRDifficultyMode::Hard;
		return true;
	}
	if (Clean == TEXT("nightmare"))
	{
		OutMode = ESRDifficultyMode::Nightmare;
		return true;
	}
	return false;
}

bool USRDifficultySubsystem::DoesSupportWorldType(const EWorldType::Type WorldType) const
{
	return WorldType == EWorldType::Game || WorldType == EWorldType::PIE;
}

void USRDifficultySubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);

	CurrentMode = USRDifficultySettings::Get().DefaultMode;
	FString DifficultyName;
	if (FParse::Value(FCommandLine::Get(), TEXT("SRDifficulty="), DifficultyName))
	{
		ESRDifficultyMode ParsedMode = ESRDifficultyMode::Medium;
		if (ParseDifficultyName(DifficultyName, ParsedMode))
		{
			CurrentMode = ParsedMode;
		}
		else
		{
			UE_LOG(LogAetherwakeEmpires, Warning,
				TEXT("[UtilityIntelligence] unknown -SRDifficulty=%s, using %s"), *DifficultyName, *UEnum::GetValueAsString(CurrentMode));
		}
	}
	UE_LOG(LogAetherwakeEmpires, Log, TEXT("[UtilityIntelligence] active difficulty: %s"), *UEnum::GetValueAsString(CurrentMode));
}

FSRDifficultyProfile USRDifficultySubsystem::GetActiveProfile() const
{
	return USRDifficultySettings::Get().GetProfile(CurrentMode);
}

void USRDifficultySubsystem::SetDifficultyMode(ESRDifficultyMode NewMode)
{
	CurrentMode = NewMode;
	UE_LOG(LogAetherwakeEmpires, Log, TEXT("[UtilityIntelligence] difficulty changed to %s"), *UEnum::GetValueAsString(NewMode));

	if (UWorld* World = GetWorld())
	{
		for (TActorIterator<ASREnemyCharacter> It(World); It; ++It)
		{
			It->ApplyDifficultyMode(NewMode);
		}
	}
	OnDifficultyChanged.Broadcast(NewMode);
}

ESRDifficultyMode USRDifficultySubsystem::CycleDifficultyMode()
{
	const uint8 Next = (static_cast<uint8>(CurrentMode) + 1) % 4;
	SetDifficultyMode(static_cast<ESRDifficultyMode>(Next));
	return CurrentMode;
}
