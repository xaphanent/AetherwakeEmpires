#pragma once

#include "CoreMinimal.h"
#include "Engine/DeveloperSettings.h"
#include "Engine/World.h"
#include "Subsystems/WorldSubsystem.h"
#include "SRDifficulty.generated.h"

/** Enemy difficulty modes. Each ascending mode gives the enemy better stats and a faster brain. */
UENUM(BlueprintType)
enum class ESRDifficultyMode : uint8
{
	Easy UMETA(DisplayName = "Easy"),
	Medium UMETA(DisplayName = "Medium"),
	Hard UMETA(DisplayName = "Hard"),
	Nightmare UMETA(DisplayName = "Nightmare")
};

/** Tuning applied to every enemy for one difficulty mode. */
USTRUCT(BlueprintType)
struct FSRDifficultyProfile
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Difficulty")
	ESRDifficultyMode Mode = ESRDifficultyMode::Medium;

	/** Multiplier on enemy base health before armor. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Difficulty", meta = (ClampMin = "0.1"))
	float EnemyHealthMultiplier = 1.0f;

	/** Multiplier on enemy base armor. More armor reduces incoming damage. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Difficulty", meta = (ClampMin = "0.0"))
	float EnemyArmorMultiplier = 1.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Difficulty", meta = (ClampMin = "0.0"))
	float EnemyDamageMultiplier = 1.0f;

	/** Higher accuracy divides the enemy aim error, so shots land closer to the target. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Difficulty", meta = (ClampMin = "0.1"))
	float EnemyAccuracyMultiplier = 1.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Difficulty", meta = (ClampMin = "0.1"))
	float EnemyMoveSpeedMultiplier = 1.0f;

	/** Multiplier on the brain evaluation interval. Lower values mean faster reactions and smarter play. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Difficulty", meta = (ClampMin = "0.05"))
	float DecisionIntervalScale = 1.0f;

	/** Multiplier on how far the enemy brain can score targets. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Difficulty", meta = (ClampMin = "0.1"))
	float AwarenessRangeMultiplier = 1.0f;
};

/** Co-op multipliers applied to every enemy for the number of Marines in the world. */
USTRUCT(BlueprintType)
struct FSRCoopScalingProfile
{
	GENERATED_BODY()

	/** Multiplier on enemy health before armor. */
	UPROPERTY(BlueprintReadOnly, Category = "Co-op")
	float HealthMultiplier = 1.0f;

	/** Multiplier on enemy damage. */
	UPROPERTY(BlueprintReadOnly, Category = "Co-op")
	float DamageMultiplier = 1.0f;

	/** Multiplier on base enemy spawn count. */
	UPROPERTY(BlueprintReadOnly, Category = "Co-op")
	float EnemyCountMultiplier = 1.0f;
};

/** Project Settings > Game > Utility Intelligence Difficulty. */
UCLASS(Config = Game, DefaultConfig, meta = (DisplayName = "Utility Intelligence Difficulty"))
class AETHERWAKEEMPIRES_API USRDifficultySettings : public UDeveloperSettings
{
	GENERATED_BODY()

public:
	USRDifficultySettings();

	static const USRDifficultySettings& Get();

	UPROPERTY(Config, EditAnywhere, Category = "Difficulty")
	ESRDifficultyMode DefaultMode = ESRDifficultyMode::Medium;

	/** Optional overrides. Empty entries use the built-in mode values. */
	UPROPERTY(Config, EditAnywhere, Category = "Difficulty")
	TArray<FSRDifficultyProfile> Profiles;

	/** Extra enemy health, in percent, for each Marine after the first. */
	UPROPERTY(Config, EditAnywhere, Category = "Co-op", meta = (ClampMin = "0.0", ClampMax = "500.0"))
	float CoopHealthPercentPerExtraPlayer = 50.0f;

	/** Extra enemy damage, in percent, for each Marine after the first. */
	UPROPERTY(Config, EditAnywhere, Category = "Co-op", meta = (ClampMin = "0.0", ClampMax = "500.0"))
	float CoopDamagePercentPerExtraPlayer = 20.0f;

	/** Extra enemy spawn count, in percent, for each Marine after the first. */
	UPROPERTY(Config, EditAnywhere, Category = "Co-op", meta = (ClampMin = "0.0", ClampMax = "500.0"))
	float CoopEnemyCountPercentPerExtraPlayer = 50.0f;

	/** Player count cap for co-op scaling. */
	UPROPERTY(Config, EditAnywhere, Category = "Co-op", meta = (ClampMin = "1", ClampMax = "8"))
	int32 CoopMaxPlayers = 4;

	UFUNCTION(BlueprintPure, Category = "Difficulty")
	FSRDifficultyProfile GetProfile(ESRDifficultyMode Mode) const;

	/** Returns the health, damage and enemy-count multipliers for the given player count. */
	UFUNCTION(BlueprintPure, Category = "Difficulty")
	FSRCoopScalingProfile GetCoopScaling(int32 PlayerCount) const;

	/** Returns a base enemy count scaled and rounded for the given player count. */
	UFUNCTION(BlueprintPure, Category = "Difficulty")
	int32 GetCoopEnemyCount(int32 BaseCount, int32 PlayerCount) const;

	static FSRDifficultyProfile MakeBuiltInProfile(ESRDifficultyMode Mode);
	static TArray<FSRDifficultyProfile> MakeBuiltInProfiles();
};

DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FSRDifficultyChanged, ESRDifficultyMode, NewMode);

/**
 * Holds the active difficulty mode for a world. Read -SRDifficulty=Easy/Medium/Hard/Nightmare
 * from the command line, otherwise use the project setting default.
 */
UCLASS()
class AETHERWAKEEMPIRES_API USRDifficultySubsystem : public UWorldSubsystem
{
	GENERATED_BODY()

public:
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual bool DoesSupportWorldType(const EWorldType::Type WorldType) const override;

	UFUNCTION(BlueprintPure, Category = "Difficulty")
	ESRDifficultyMode GetDifficultyMode() const { return CurrentMode; }

	UFUNCTION(BlueprintPure, Category = "Difficulty")
	FSRDifficultyProfile GetActiveProfile() const;

	/** Changes the mode and applies it to every enemy in this world. */
	UFUNCTION(BlueprintCallable, Category = "Difficulty")
	void SetDifficultyMode(ESRDifficultyMode NewMode);

	/** Advances to the next mode in play: Easy, Medium, Hard, Nightmare, then Easy again. */
	UFUNCTION(BlueprintCallable, Category = "Difficulty")
	ESRDifficultyMode CycleDifficultyMode();

	UPROPERTY(BlueprintAssignable, Category = "Difficulty")
	FSRDifficultyChanged OnDifficultyChanged;

	static bool ParseDifficultyName(const FString& Name, ESRDifficultyMode& OutMode);

private:
	ESRDifficultyMode CurrentMode = ESRDifficultyMode::Medium;
};
