#include "AI/SRUtilityProfile.h"

#include "AI/SRUtilityScoring.h"

namespace
{
	FSRUtilityConsideration MakeConsideration(ESRUtilityInput Input, ESRUtilityCurve Curve, float Weight, float Midpoint = 0.5f, float Slope = 8.0f)
	{
		FSRUtilityConsideration Result;
		Result.Input = Input;
		Result.Curve = Curve;
		Result.Weight = Weight;
		Result.Midpoint = Midpoint;
		Result.Slope = Slope;
		return Result;
	}
}

USRUtilityProfile::USRUtilityProfile()
{
	Decisions = MakeDefaultDecisions();
}

TArray<FSRUtilityDecision> USRUtilityProfile::MakeDefaultDecisions()
{
	TArray<FSRUtilityDecision> Decisions;

	FSRUtilityDecision Attack;
	Attack.DecisionId = TEXT("attack");
	Attack.DisplayName = TEXT("Attack");
	Attack.ActionId = TEXT("attack");
	Attack.BaseWeight = 0.9f;
	Attack.bRequiresTarget = true;
	Attack.Considerations = {
		MakeConsideration(ESRUtilityInput::TargetVisible, ESRUtilityCurve::Step, 3.0f, 0.5f),
		MakeConsideration(ESRUtilityInput::TargetDistance, ESRUtilityCurve::InverseLinear, 1.0f),
		MakeConsideration(ESRUtilityInput::TargetHealth, ESRUtilityCurve::InverseLinear, 1.0f),
		MakeConsideration(ESRUtilityInput::SelfAmmo, ESRUtilityCurve::Linear, 2.0f),
		MakeConsideration(ESRUtilityInput::SelfHealth, ESRUtilityCurve::Linear, 1.0f),
		MakeConsideration(ESRUtilityInput::TargetThreat, ESRUtilityCurve::Linear, 1.0f)
	};
	Decisions.Add(Attack);

	FSRUtilityDecision FinishTarget;
	FinishTarget.DecisionId = TEXT("finish_target");
	FinishTarget.DisplayName = TEXT("Finish Target");
	FinishTarget.ActionId = TEXT("attack");
	FinishTarget.BaseWeight = 1.15f;
	FinishTarget.bRequiresTarget = true;
	FinishTarget.Considerations = {
		MakeConsideration(ESRUtilityInput::TargetVisible, ESRUtilityCurve::Step, 5.0f, 0.5f),
		MakeConsideration(ESRUtilityInput::TargetHealth, ESRUtilityCurve::InverseQuadratic, 5.0f),
		MakeConsideration(ESRUtilityInput::TargetDistance, ESRUtilityCurve::InverseQuadratic, 1.0f)
	};
	Decisions.Add(FinishTarget);

	FSRUtilityDecision TakeCover;
	TakeCover.DecisionId = TEXT("take_cover");
	TakeCover.DisplayName = TEXT("Take Cover");
	TakeCover.ActionId = TEXT("take_cover");
	TakeCover.BaseWeight = 1.0f;
	TakeCover.bRequiresTarget = false;
	TakeCover.Considerations = {
		MakeConsideration(ESRUtilityInput::SelfHealth, ESRUtilityCurve::InverseLinear, 3.0f),
		MakeConsideration(ESRUtilityInput::SelfUnderFire, ESRUtilityCurve::Linear, 3.0f),
		MakeConsideration(ESRUtilityInput::CoverQuality, ESRUtilityCurve::Linear, 4.0f),
		MakeConsideration(ESRUtilityInput::SelfInCover, ESRUtilityCurve::InverseLinear, 2.0f)
	};
	Decisions.Add(TakeCover);

	FSRUtilityDecision Flank;
	Flank.DecisionId = TEXT("flank");
	Flank.DisplayName = TEXT("Flank");
	Flank.ActionId = TEXT("flank");
	Flank.BaseWeight = 1.0f;
	Flank.bRequiresTarget = true;
	Flank.Considerations = {
		MakeConsideration(ESRUtilityInput::TargetVisible, ESRUtilityCurve::Step, 3.0f, 0.5f),
		MakeConsideration(ESRUtilityInput::TargetInCover, ESRUtilityCurve::Step, 4.0f, 0.5f),
		MakeConsideration(ESRUtilityInput::TargetDistance, ESRUtilityCurve::InverseLinear, 1.5f),
		MakeConsideration(ESRUtilityInput::SelfHealth, ESRUtilityCurve::Linear, 2.0f),
		MakeConsideration(ESRUtilityInput::SelfAmmo, ESRUtilityCurve::Linear, 1.0f)
	};
	Decisions.Add(Flank);

	FSRUtilityDecision Suppress;
	Suppress.DecisionId = TEXT("suppress");
	Suppress.DisplayName = TEXT("Suppress");
	Suppress.ActionId = TEXT("suppress");
	Suppress.BaseWeight = 1.05f;
	Suppress.bRequiresTarget = true;
	Suppress.Considerations = {
		MakeConsideration(ESRUtilityInput::TargetVisible, ESRUtilityCurve::Step, 3.0f, 0.5f),
		MakeConsideration(ESRUtilityInput::TargetInCover, ESRUtilityCurve::Step, 2.0f, 0.5f),
		MakeConsideration(ESRUtilityInput::TargetThreat, ESRUtilityCurve::Linear, 4.0f),
		MakeConsideration(ESRUtilityInput::TargetDistance, ESRUtilityCurve::InverseLinear, 1.5f),
		MakeConsideration(ESRUtilityInput::SelfAmmo, ESRUtilityCurve::Linear, 2.0f)
	};
	Decisions.Add(Suppress);

	FSRUtilityDecision Retreat;
	Retreat.DecisionId = TEXT("retreat");
	Retreat.DisplayName = TEXT("Retreat");
	Retreat.ActionId = TEXT("retreat");
	Retreat.BaseWeight = 1.15f;
	Retreat.bRequiresTarget = false;
	Retreat.Considerations = {
		MakeConsideration(ESRUtilityInput::SelfHealth, ESRUtilityCurve::InverseQuadratic, 5.0f),
		MakeConsideration(ESRUtilityInput::SelfArmor, ESRUtilityCurve::InverseLinear, 2.0f),
		MakeConsideration(ESRUtilityInput::SelfUnderFire, ESRUtilityCurve::Linear, 2.0f),
		MakeConsideration(ESRUtilityInput::NearbyEnemies, ESRUtilityCurve::Linear, 1.0f)
	};
	Decisions.Add(Retreat);

	FSRUtilityDecision Reload;
	Reload.DecisionId = TEXT("reload");
	Reload.DisplayName = TEXT("Reload");
	Reload.ActionId = TEXT("reload");
	Reload.BaseWeight = 1.0f;
	Reload.bRequiresTarget = false;
	Reload.Considerations = {
		MakeConsideration(ESRUtilityInput::SelfAmmo, ESRUtilityCurve::InverseQuadratic, 6.0f),
		MakeConsideration(ESRUtilityInput::ReloadSafety, ESRUtilityCurve::Linear, 3.0f),
		MakeConsideration(ESRUtilityInput::SelfHealth, ESRUtilityCurve::Linear, 1.0f),
		MakeConsideration(ESRUtilityInput::SelfUnderFire, ESRUtilityCurve::InverseLinear, 2.0f)
	};
	Decisions.Add(Reload);

	FSRUtilityDecision Advance;
	Advance.DecisionId = TEXT("advance");
	Advance.DisplayName = TEXT("Advance");
	Advance.ActionId = TEXT("advance");
	// Slightly above Suppress so a healthy enemy advances on a far, open target
	// instead of suppressing from long range. Long range is relative to awareness:
	// TargetDistance is distance divided by Context.MaxRange, so Advance beats
	// Suppress above 57.1% of awareness (3429 cm in Nightmare, 2286 cm in Medium),
	// not above a fixed distance.
	Advance.BaseWeight = 1.05f;
	Advance.bRequiresTarget = true;
	Advance.Considerations = {
		MakeConsideration(ESRUtilityInput::TargetVisible, ESRUtilityCurve::Step, 2.0f, 0.5f),
		MakeConsideration(ESRUtilityInput::TargetDistance, ESRUtilityCurve::Linear, 3.0f),
		MakeConsideration(ESRUtilityInput::SelfHealth, ESRUtilityCurve::Linear, 2.0f),
		MakeConsideration(ESRUtilityInput::SelfAmmo, ESRUtilityCurve::Linear, 2.0f),
		MakeConsideration(ESRUtilityInput::NearbyAllies, ESRUtilityCurve::Linear, 1.0f)
	};
	Decisions.Add(Advance);

	FSRUtilityDecision Investigate;
	Investigate.DecisionId = TEXT("investigate");
	Investigate.DisplayName = TEXT("Investigate Noise");
	Investigate.ActionId = TEXT("investigate");
	Investigate.BaseWeight = 1.5f;
	Investigate.bRequiresTarget = false;
	// HeardNoise is zero without a noise, so the score falls below MinScore and this decision is
	// only eligible while the agent has a noise to investigate.
	Investigate.MinScore = 0.5f;
	Investigate.Considerations = {
		MakeConsideration(ESRUtilityInput::HeardNoise, ESRUtilityCurve::Step, 4.0f, 0.5f),
		MakeConsideration(ESRUtilityInput::SelfHealth, ESRUtilityCurve::Linear, 1.0f)
	};
	Decisions.Add(Investigate);

	FSRUtilityDecision Idle;
	Idle.DecisionId = TEXT("idle");
	Idle.DisplayName = TEXT("Hold Position");
	Idle.ActionId = TEXT("idle");
	Idle.BaseWeight = 0.2f;
	Idle.bRequiresTarget = false;
	Decisions.Add(Idle);

	return Decisions;
}

FSRUtilitySelection USRUtilityProfile::EvaluateSelection(const FSRUtilityContext& Context, const TArray<FSRUtilityTarget>& Targets) const
{
	return USRUtilityScoring::Evaluate(Decisions.Num() > 0 ? Decisions : MakeDefaultDecisions(), Context, Targets);
}
