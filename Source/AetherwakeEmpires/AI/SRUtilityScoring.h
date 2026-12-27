#pragma once

#include "CoreMinimal.h"
#include "Kismet/BlueprintFunctionLibrary.h"
#include "AI/SRUtilityTypes.h"
#include "SRUtilityScoring.generated.h"

/**
 * Pure Utility Intelligence scoring. It evaluates every decision for every target,
 * keeps the best target for each decision, then picks the highest scoring decision.
 */
UCLASS()
class AETHERWAKEEMPIRES_API USRUtilityScoring : public UBlueprintFunctionLibrary
{
	GENERATED_BODY()

public:
	/** Applies a consideration curve to a normalized input value. */
	UFUNCTION(BlueprintPure, Category = "Utility Intelligence")
	static float EvaluateCurve(const FSRUtilityConsideration& Consideration, float Input);

	/** Reads one normalized input from the context and target. */
	UFUNCTION(BlueprintPure, Category = "Utility Intelligence")
	static float ResolveInput(ESRUtilityInput Input, const FSRUtilityContext& Context, const FSRUtilityTarget& Target);

	/** Scores one decision for one target. */
	UFUNCTION(BlueprintPure, Category = "Utility Intelligence")
	static FSRUtilityTargetScore ScoreTarget(const FSRUtilityDecision& Decision, const FSRUtilityContext& Context, const FSRUtilityTarget& Target);

	/** Scores one decision across all targets and keeps its best target. */
	UFUNCTION(BlueprintPure, Category = "Utility Intelligence")
	static FSRUtilityDecisionScore ScoreDecision(const FSRUtilityDecision& Decision, const FSRUtilityContext& Context, const TArray<FSRUtilityTarget>& Targets);

	/** Evaluates every decision for every target and selects the highest scoring pair. */
	UFUNCTION(BlueprintPure, Category = "Utility Intelligence")
	static FSRUtilitySelection Evaluate(const TArray<FSRUtilityDecision>& Decisions, const FSRUtilityContext& Context, const TArray<FSRUtilityTarget>& Targets);

	/** Builds the editor preview rows for the same scoring that runs in the game. */
	UFUNCTION(BlueprintPure, Category = "Utility Intelligence")
	static FSRUtilityPreviewResult BuildPreview(const TArray<FSRUtilityDecision>& Decisions, const FSRUtilityContext& Context, const TArray<FSRUtilityTarget>& Targets);

	static FString DescribeInput(ESRUtilityInput Input);
	static FString DescribeCurve(ESRUtilityCurve Curve);
};
