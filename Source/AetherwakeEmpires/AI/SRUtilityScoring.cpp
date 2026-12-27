#include "AI/SRUtilityScoring.h"

namespace
{
	const TCHAR* InputName(ESRUtilityInput Input)
	{
		switch (Input)
		{
		case ESRUtilityInput::SelfHealth: return TEXT("SelfHealth");
		case ESRUtilityInput::SelfAmmo: return TEXT("SelfAmmo");
		case ESRUtilityInput::SelfArmor: return TEXT("SelfArmor");
		case ESRUtilityInput::SelfInCover: return TEXT("SelfInCover");
		case ESRUtilityInput::SelfUnderFire: return TEXT("SelfUnderFire");
		case ESRUtilityInput::TargetDistance: return TEXT("TargetDistance");
		case ESRUtilityInput::TargetHealth: return TEXT("TargetHealth");
		case ESRUtilityInput::TargetVisible: return TEXT("TargetVisible");
		case ESRUtilityInput::TargetInCover: return TEXT("TargetInCover");
		case ESRUtilityInput::TargetThreat: return TEXT("TargetThreat");
		case ESRUtilityInput::TargetArmor: return TEXT("TargetArmor");
		case ESRUtilityInput::NearbyAllies: return TEXT("NearbyAllies");
		case ESRUtilityInput::NearbyEnemies: return TEXT("NearbyEnemies");
		case ESRUtilityInput::CoverQuality: return TEXT("CoverQuality");
		case ESRUtilityInput::ReloadSafety: return TEXT("ReloadSafety");
		case ESRUtilityInput::HeardNoise: return TEXT("HeardNoise");
		default: return TEXT("Unknown");
		}
	}

	const TCHAR* CurveName(ESRUtilityCurve Curve)
	{
		switch (Curve)
		{
		case ESRUtilityCurve::Linear: return TEXT("Linear");
		case ESRUtilityCurve::InverseLinear: return TEXT("InverseLinear");
		case ESRUtilityCurve::Quadratic: return TEXT("Quadratic");
		case ESRUtilityCurve::InverseQuadratic: return TEXT("InverseQuadratic");
		case ESRUtilityCurve::Logistic: return TEXT("Logistic");
		case ESRUtilityCurve::Step: return TEXT("Step");
		default: return TEXT("Unknown");
		}
	}
}

float USRUtilityScoring::EvaluateCurve(const FSRUtilityConsideration& Consideration, float Input)
{
	const float X = FMath::Clamp(Input, 0.0f, 1.0f);
	float Result = 0.0f;
	switch (Consideration.Curve)
	{
	case ESRUtilityCurve::Linear:
		Result = X;
		break;
	case ESRUtilityCurve::InverseLinear:
		Result = 1.0f - X;
		break;
	case ESRUtilityCurve::Quadratic:
		Result = X * X;
		break;
	case ESRUtilityCurve::InverseQuadratic:
		Result = (1.0f - X) * (1.0f - X);
		break;
	case ESRUtilityCurve::Logistic:
	{
		const float Slope = FMath::Max(0.1f, Consideration.Slope);
		Result = 1.0f / (1.0f + FMath::Exp(-Slope * (X - Consideration.Midpoint)));
		break;
	}
	case ESRUtilityCurve::Step:
		Result = X >= Consideration.Midpoint ? 1.0f : 0.0f;
		break;
	default:
		Result = X;
		break;
	}
	return FMath::Clamp(Result, 0.0f, 1.0f);
}

float USRUtilityScoring::ResolveInput(ESRUtilityInput Input, const FSRUtilityContext& Context, const FSRUtilityTarget& Target)
{
	float Value = 0.0f;
	switch (Input)
	{
	case ESRUtilityInput::SelfHealth:
		Value = Context.SelfHealth;
		break;
	case ESRUtilityInput::SelfAmmo:
		Value = Context.SelfAmmo;
		break;
	case ESRUtilityInput::SelfArmor:
		Value = Context.SelfArmor;
		break;
	case ESRUtilityInput::SelfInCover:
		Value = Context.bSelfInCover ? 1.0f : 0.0f;
		break;
	case ESRUtilityInput::SelfUnderFire:
		Value = Context.SelfUnderFire;
		break;
	case ESRUtilityInput::TargetDistance:
		Value = FMath::Clamp(Target.Distance / FMath::Max(Context.MaxRange, 1.0f), 0.0f, 1.0f);
		break;
	case ESRUtilityInput::TargetHealth:
		Value = Target.Health;
		break;
	case ESRUtilityInput::TargetVisible:
		Value = Target.bVisible ? 1.0f : 0.0f;
		break;
	case ESRUtilityInput::TargetInCover:
		Value = Target.bInCover ? 1.0f : 0.0f;
		break;
	case ESRUtilityInput::TargetThreat:
		Value = Target.Threat;
		break;
	case ESRUtilityInput::TargetArmor:
		Value = Target.Armor;
		break;
	case ESRUtilityInput::NearbyAllies:
		Value = Context.NearbyAllies;
		break;
	case ESRUtilityInput::NearbyEnemies:
		Value = Context.NearbyEnemies;
		break;
	case ESRUtilityInput::CoverQuality:
		Value = Context.CoverQuality;
		break;
	case ESRUtilityInput::ReloadSafety:
		Value = Context.ReloadSafety;
		break;
	case ESRUtilityInput::HeardNoise:
		Value = Context.HeardNoise;
		break;
	default:
		Value = 0.0f;
		break;
	}
	return FMath::Clamp(Value, 0.0f, 1.0f);
}

FSRUtilityTargetScore USRUtilityScoring::ScoreTarget(const FSRUtilityDecision& Decision, const FSRUtilityContext& Context, const FSRUtilityTarget& Target)
{
	FSRUtilityTargetScore Result;
	Result.TargetId = Target.TargetId;

	float WeightedSum = 0.0f;
	float WeightSum = 0.0f;
	for (const FSRUtilityConsideration& Consideration : Decision.Considerations)
	{
		const float Weight = FMath::Max(0.0f, Consideration.Weight);
		if (Weight <= 0.0f)
		{
			continue;
		}

		FSRUtilityConsiderationScore Score;
		Score.Input = Consideration.Input;
		Score.RawInput = ResolveInput(Consideration.Input, Context, Target);
		Score.CurveValue = EvaluateCurve(Consideration, Score.RawInput);
		Score.Weight = Weight;
		Score.WeightedValue = Score.CurveValue * Weight;
		Result.ConsiderationScores.Add(Score);
		WeightedSum += Score.WeightedValue;
		WeightSum += Weight;
	}

	const float Average = WeightSum > 0.0f ? WeightedSum / WeightSum : 1.0f;
	Result.Score = Average * FMath::Max(0.0f, Decision.BaseWeight);
	return Result;
}

FSRUtilityDecisionScore USRUtilityScoring::ScoreDecision(const FSRUtilityDecision& Decision, const FSRUtilityContext& Context, const TArray<FSRUtilityTarget>& Targets)
{
	FSRUtilityDecisionScore Result;
	Result.DecisionId = Decision.DecisionId;
	Result.DisplayName = Decision.DisplayName;
	Result.ActionId = Decision.ActionId;
	Result.BaseWeight = Decision.BaseWeight;

	if (Targets.Num() == 0)
	{
		if (Decision.bRequiresTarget)
		{
			return Result;
		}

		FSRUtilityTarget EmptyTarget;
		EmptyTarget.TargetId = TEXT("none");
		EmptyTarget.DisplayName = TEXT("None");
		FSRUtilityTargetScore TargetScore = ScoreTarget(Decision, Context, EmptyTarget);
		Result.TargetScores.Add(TargetScore);
		Result.BestScore = TargetScore.Score;
		Result.BestTargetIndex = INDEX_NONE;
		Result.BestTargetId = EmptyTarget.TargetId;
		return Result;
	}

	for (int32 TargetIndex = 0; TargetIndex < Targets.Num(); ++TargetIndex)
	{
		const FSRUtilityTargetScore TargetScore = ScoreTarget(Decision, Context, Targets[TargetIndex]);
		Result.TargetScores.Add(TargetScore);
		// First target wins a tie so the preview and the game stay deterministic.
		if (TargetIndex == 0 || TargetScore.Score > Result.BestScore)
		{
			Result.BestScore = TargetScore.Score;
			Result.BestTargetIndex = TargetIndex;
			Result.BestTargetId = Targets[TargetIndex].TargetId;
		}
	}
	return Result;
}

FSRUtilitySelection USRUtilityScoring::Evaluate(const TArray<FSRUtilityDecision>& Decisions, const FSRUtilityContext& Context, const TArray<FSRUtilityTarget>& Targets)
{
	FSRUtilitySelection Selection;
	Selection.DecisionScores.Reserve(Decisions.Num());

	for (int32 DecisionIndex = 0; DecisionIndex < Decisions.Num(); ++DecisionIndex)
	{
		const FSRUtilityDecision& Decision = Decisions[DecisionIndex];
		const FSRUtilityDecisionScore Score = ScoreDecision(Decision, Context, Targets);
		Selection.DecisionScores.Add(Score);

		const bool bHasTarget = Targets.Num() > 0;
		const bool bEligible = (!Decision.bRequiresTarget || bHasTarget)
			&& Decision.BaseWeight > 0.0f
			&& Score.BestScore >= Decision.MinScore;
		if (!bEligible)
		{
			continue;
		}

		if (!Selection.bValid || Score.BestScore > Selection.Score)
		{
			Selection.bValid = true;
			Selection.DecisionIndex = DecisionIndex;
			Selection.TargetIndex = bHasTarget ? Score.BestTargetIndex : INDEX_NONE;
			Selection.DecisionId = Decision.DecisionId;
			Selection.DisplayName = Decision.DisplayName;
			Selection.ActionId = Decision.ActionId;
			Selection.TargetId = Score.BestTargetId;
			Selection.Score = Score.BestScore;
		}
	}
	return Selection;
}

FSRUtilityPreviewResult USRUtilityScoring::BuildPreview(const TArray<FSRUtilityDecision>& Decisions, const FSRUtilityContext& Context, const TArray<FSRUtilityTarget>& Targets)
{
	const FSRUtilitySelection Selection = Evaluate(Decisions, Context, Targets);
	FSRUtilityPreviewResult Preview;
	Preview.bValid = Selection.bValid;
	Preview.SelectedDecisionId = Selection.DecisionId;
	Preview.SelectedDisplayName = Selection.DisplayName;
	Preview.SelectedActionId = Selection.ActionId;
	Preview.SelectedTargetId = Selection.TargetId;
	Preview.SelectedScore = Selection.Score;
	Preview.Summary = Selection.bValid
		? FString::Printf(TEXT("Selected: %s (%s) on %s with score %.3f"),
			*Selection.DisplayName, *Selection.ActionId.ToString(), *Selection.TargetId.ToString(), Selection.Score)
		: TEXT("No eligible decision for this context.");

	TArray<int32> Order;
	Order.Reserve(Selection.DecisionScores.Num());
	for (int32 Index = 0; Index < Selection.DecisionScores.Num(); ++Index)
	{
		Order.Add(Index);
	}
	Order.Sort([&Selection](int32 A, int32 B)
	{
		const float ScoreA = Selection.DecisionScores[A].BestScore;
		const float ScoreB = Selection.DecisionScores[B].BestScore;
		if (!FMath::IsNearlyEqual(ScoreA, ScoreB))
		{
			return ScoreA > ScoreB;
		}
		return A < B;
	});

	for (int32 RankIndex = 0; RankIndex < Order.Num(); ++RankIndex)
	{
		const FSRUtilityDecisionScore& DecisionScore = Selection.DecisionScores[Order[RankIndex]];
		FSRUtilityPreviewRow Row;
		Row.Rank = RankIndex + 1;
		Row.DecisionId = DecisionScore.DecisionId;
		Row.DisplayName = DecisionScore.DisplayName;
		Row.ActionId = DecisionScore.ActionId;
		Row.BestTargetId = DecisionScore.BestTargetId;
		Row.BestScore = DecisionScore.BestScore;

		TArray<FString> TargetParts;
		for (const FSRUtilityTargetScore& TargetScore : DecisionScore.TargetScores)
		{
			TargetParts.Add(FString::Printf(TEXT("%s=%.3f"), *TargetScore.TargetId.ToString(), TargetScore.Score));
		}
		Row.TargetBreakdown = FString::Join(TargetParts, TEXT(", "));

		int32 BreakdownIndex = DecisionScore.BestTargetIndex;
		if (BreakdownIndex == INDEX_NONE && DecisionScore.TargetScores.Num() > 0)
		{
			BreakdownIndex = 0;
		}
		if (DecisionScore.TargetScores.IsValidIndex(BreakdownIndex))
		{
			TArray<FString> ConsiderationParts;
			for (const FSRUtilityConsiderationScore& Score : DecisionScore.TargetScores[BreakdownIndex].ConsiderationScores)
			{
				ConsiderationParts.Add(FString::Printf(TEXT("%s %.2f->%.2f x%.1f"),
					*DescribeInput(Score.Input), Score.RawInput, Score.CurveValue, Score.Weight));
			}
			Row.ConsiderationBreakdown = FString::Join(ConsiderationParts, TEXT("; "));
		}

		Preview.Rows.Add(Row);
	}
	return Preview;
}

FString USRUtilityScoring::DescribeInput(ESRUtilityInput Input)
{
	return FString(InputName(Input));
}

FString USRUtilityScoring::DescribeCurve(ESRUtilityCurve Curve)
{
	return FString(CurveName(Curve));
}
