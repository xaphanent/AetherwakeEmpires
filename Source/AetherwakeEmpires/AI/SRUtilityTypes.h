#pragma once

#include "CoreMinimal.h"
#include "SRUtilityTypes.generated.h"

class AActor;

/**
 * Context and target value that a Utility Intelligence consideration reads.
 * Every value is normalized to 0..1 so curves and weights behave the same for every agent.
 */
UENUM(BlueprintType)
enum class ESRUtilityInput : uint8
{
	SelfHealth UMETA(DisplayName = "Self Health"),
	SelfAmmo UMETA(DisplayName = "Self Ammo"),
	SelfArmor UMETA(DisplayName = "Self Armor"),
	SelfInCover UMETA(DisplayName = "Self In Cover"),
	SelfUnderFire UMETA(DisplayName = "Self Under Fire"),
	/** Distance divided by the context MaxRange. Zero is adjacent, one is at max range. */
	TargetDistance UMETA(DisplayName = "Target Distance"),
	TargetHealth UMETA(DisplayName = "Target Health"),
	TargetVisible UMETA(DisplayName = "Target Visible"),
	TargetInCover UMETA(DisplayName = "Target In Cover"),
	TargetThreat UMETA(DisplayName = "Target Threat"),
	TargetArmor UMETA(DisplayName = "Target Armor"),
	NearbyAllies UMETA(DisplayName = "Nearby Allies"),
	NearbyEnemies UMETA(DisplayName = "Nearby Enemies"),
	CoverQuality UMETA(DisplayName = "Cover Quality"),
	ReloadSafety UMETA(DisplayName = "Reload Safety"),
	/** One when the agent has a heard noise to investigate, zero otherwise. */
	HeardNoise UMETA(DisplayName = "Heard Noise")
};

/** Shape that turns a normalized input into a 0..1 usefulness score. */
UENUM(BlueprintType)
enum class ESRUtilityCurve : uint8
{
	Linear UMETA(DisplayName = "Linear"),
	InverseLinear UMETA(DisplayName = "Inverse Linear"),
	Quadratic UMETA(DisplayName = "Quadratic"),
	InverseQuadratic UMETA(DisplayName = "Inverse Quadratic"),
	Logistic UMETA(DisplayName = "Logistic"),
	Step UMETA(DisplayName = "Step")
};

/** One scored input of a decision. */
USTRUCT(BlueprintType)
struct FSRUtilityConsideration
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Consideration")
	ESRUtilityInput Input = ESRUtilityInput::SelfHealth;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Consideration")
	ESRUtilityCurve Curve = ESRUtilityCurve::Linear;

	/** Steepness of the logistic curve. Higher values make a sharper change near Midpoint. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Consideration", meta = (ClampMin = "0.1", ClampMax = "40.0"))
	float Slope = 8.0f;

	/** Center of the logistic curve, or the cutoff of the step curve. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Consideration", meta = (ClampMin = "0.0", ClampMax = "1.0"))
	float Midpoint = 0.5f;

	/** Share of the decision score. The decision score is the weighted average of its inputs. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Consideration", meta = (ClampMin = "0.0"))
	float Weight = 1.0f;
};

/** One possible action. Every decision is scored for every target before a winner is chosen. */
USTRUCT(BlueprintType)
struct FSRUtilityDecision
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Decision")
	FName DecisionId = NAME_None;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Decision")
	FString DisplayName;

	/** The action the agent runs after this decision wins. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Decision")
	FName ActionId = NAME_None;

	/** Multiplier on the weighted average. Use it to make a decision more or less likely overall. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Decision", meta = (ClampMin = "0.0"))
	float BaseWeight = 1.0f;

	/** When true, this decision is skipped if there are no targets. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Decision")
	bool bRequiresTarget = true;

	/** Decisions below this score are not eligible to win. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Decision", meta = (ClampMin = "0.0"))
	float MinScore = 0.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Decision")
	TArray<FSRUtilityConsideration> Considerations;
};

/** Facts about the agent that do not belong to one target. */
USTRUCT(BlueprintType)
struct FSRUtilityContext
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Context", meta = (ClampMin = "0.0", ClampMax = "1.0"))
	float SelfHealth = 1.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Context", meta = (ClampMin = "0.0", ClampMax = "1.0"))
	float SelfAmmo = 1.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Context", meta = (ClampMin = "0.0", ClampMax = "1.0"))
	float SelfArmor = 1.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Context")
	bool bSelfInCover = false;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Context", meta = (ClampMin = "0.0", ClampMax = "1.0"))
	float SelfUnderFire = 0.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Context", meta = (ClampMin = "0.0", ClampMax = "1.0"))
	float NearbyAllies = 0.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Context", meta = (ClampMin = "0.0", ClampMax = "1.0"))
	float NearbyEnemies = 0.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Context", meta = (ClampMin = "0.0", ClampMax = "1.0"))
	float CoverQuality = 0.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Context", meta = (ClampMin = "0.0", ClampMax = "1.0"))
	float ReloadSafety = 0.0f;

	/** One while the agent is investigating a heard noise, zero otherwise. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Context", meta = (ClampMin = "0.0", ClampMax = "1.0"))
	float HeardNoise = 0.0f;

	/** Distance at which TargetDistance reaches 1.0, in centimeters. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Context", meta = (ClampMin = "1.0"))
	float MaxRange = 4000.0f;
};

/** One selectable target and its facts. */
USTRUCT(BlueprintType)
struct FSRUtilityTarget
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Target")
	FName TargetId = TEXT("target");

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Target")
	FString DisplayName;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Target", meta = (ClampMin = "0.0"))
	float Distance = 1000.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Target", meta = (ClampMin = "0.0", ClampMax = "1.0"))
	float Health = 1.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Target", meta = (ClampMin = "0.0", ClampMax = "1.0"))
	float Threat = 0.5f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Target", meta = (ClampMin = "0.0", ClampMax = "1.0"))
	float CoverQuality = 0.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Target")
	bool bVisible = true;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Target")
	bool bInCover = false;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Target", meta = (ClampMin = "0.0", ClampMax = "1.0"))
	float Armor = 0.0f;

	/** Optional runtime actor that supplies the target. Preview targets leave this empty. */
	UPROPERTY(BlueprintReadOnly, Category = "Target")
	TObjectPtr<AActor> SourceActor = nullptr;
};

/** Score of one consideration for one target. */
USTRUCT(BlueprintType)
struct FSRUtilityConsiderationScore
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "Score")
	ESRUtilityInput Input = ESRUtilityInput::SelfHealth;

	UPROPERTY(BlueprintReadOnly, Category = "Score")
	float RawInput = 0.0f;

	UPROPERTY(BlueprintReadOnly, Category = "Score")
	float CurveValue = 0.0f;

	UPROPERTY(BlueprintReadOnly, Category = "Score")
	float Weight = 0.0f;

	UPROPERTY(BlueprintReadOnly, Category = "Score")
	float WeightedValue = 0.0f;
};

/** Score of one decision for one target. */
USTRUCT(BlueprintType)
struct FSRUtilityTargetScore
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "Score")
	FName TargetId = NAME_None;

	UPROPERTY(BlueprintReadOnly, Category = "Score")
	float Score = 0.0f;

	UPROPERTY(BlueprintReadOnly, Category = "Score")
	TArray<FSRUtilityConsiderationScore> ConsiderationScores;
};

/** Score of one decision across all targets, with its best target. */
USTRUCT(BlueprintType)
struct FSRUtilityDecisionScore
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "Score")
	FName DecisionId = NAME_None;

	UPROPERTY(BlueprintReadOnly, Category = "Score")
	FString DisplayName;

	UPROPERTY(BlueprintReadOnly, Category = "Score")
	FName ActionId = NAME_None;

	UPROPERTY(BlueprintReadOnly, Category = "Score")
	float BaseWeight = 1.0f;

	UPROPERTY(BlueprintReadOnly, Category = "Score")
	float BestScore = 0.0f;

	UPROPERTY(BlueprintReadOnly, Category = "Score")
	int32 BestTargetIndex = INDEX_NONE;

	UPROPERTY(BlueprintReadOnly, Category = "Score")
	FName BestTargetId = NAME_None;

	UPROPERTY(BlueprintReadOnly, Category = "Score")
	TArray<FSRUtilityTargetScore> TargetScores;
};

/** Full result of one decision tick: every decision score and the chosen pair. */
USTRUCT(BlueprintType)
struct FSRUtilitySelection
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "Selection")
	bool bValid = false;

	UPROPERTY(BlueprintReadOnly, Category = "Selection")
	int32 DecisionIndex = INDEX_NONE;

	UPROPERTY(BlueprintReadOnly, Category = "Selection")
	int32 TargetIndex = INDEX_NONE;

	UPROPERTY(BlueprintReadOnly, Category = "Selection")
	FName DecisionId = NAME_None;

	UPROPERTY(BlueprintReadOnly, Category = "Selection")
	FString DisplayName;

	UPROPERTY(BlueprintReadOnly, Category = "Selection")
	FName ActionId = NAME_None;

	UPROPERTY(BlueprintReadOnly, Category = "Selection")
	FName TargetId = NAME_None;

	UPROPERTY(BlueprintReadOnly, Category = "Selection")
	float Score = 0.0f;

	UPROPERTY(BlueprintReadOnly, Category = "Selection")
	TArray<FSRUtilityDecisionScore> DecisionScores;
};

/** One row of the Decision Making Preview, ordered from highest to lowest score. */
USTRUCT(BlueprintType)
struct FSRUtilityPreviewRow
{
	GENERATED_BODY()

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Preview")
	int32 Rank = 0;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Preview")
	FName DecisionId = NAME_None;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Preview")
	FString DisplayName;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Preview")
	FName ActionId = NAME_None;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Preview")
	FName BestTargetId = NAME_None;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Preview")
	float BestScore = 0.0f;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Preview")
	FString TargetBreakdown;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Preview")
	FString ConsiderationBreakdown;
};

/** Result shown in the editor by the Decision Making Preview asset. */
USTRUCT(BlueprintType)
struct FSRUtilityPreviewResult
{
	GENERATED_BODY()

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Preview")
	bool bValid = false;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Preview")
	FName SelectedDecisionId = NAME_None;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Preview")
	FString SelectedDisplayName;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Preview")
	FName SelectedActionId = NAME_None;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Preview")
	FName SelectedTargetId = NAME_None;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Preview")
	float SelectedScore = 0.0f;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Preview")
	FString Summary;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Preview")
	TArray<FSRUtilityPreviewRow> Rows;
};
