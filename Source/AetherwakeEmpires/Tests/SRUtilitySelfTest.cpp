#include "Tests/SRUtilitySelfTest.h"

#include "AI/SRAlienWaveSpawner.h"
#include "AI/SRDifficulty.h"
#include "AI/SREnemyCharacter.h"
#include "Game/SRGameMode.h"
#include "AI/SRUtilityBrainComponent.h"
#include "AI/SRUtilityPreviewAsset.h"
#include "AI/SRUtilityProfile.h"
#include "AI/SRUtilityScoring.h"
#include "AetherwakeEmpires.h"
#include "CollisionShape.h"
#include "Components/CapsuleComponent.h"
#include "Cover/SRCoverActor.h"
#include "Cover/SRCoverComponent.h"
#include "Engine/DamageEvents.h"
#include "Engine/Engine.h"
#include "Engine/Font.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Game/SRShootTarget.h"
#include "Game/SRHUD.h"
#include "Game/SRPlayerState.h"
#include "Loadout/SRCustomizationRuntime.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerController.h"
#include "Player/SRMarineCharacter.h"
#include "Player/SRMarineProfile.h"
#include "Player/SRMetaProgression.h"
#include "Weapons/SRWeaponInventoryComponent.h"
#include "SRTunables.h"
#include "Weapons/SRWeaponBase.h"
#include "Weapons/SRGrenade.h"
#include "HAL/PlatformMisc.h"
#include "Kismet/GameplayStatics.h"
#include "Kismet/KismetSystemLibrary.h"
#include "Misc/FileHelper.h"
#include "Online/CoreOnline.h"
#include "Misc/Paths.h"

namespace
{
	class FTestAccountIdRegistry : public UE::Online::IOnlineAccountIdRegistry
	{
	public:
		UE::Online::FAccountId AddAccount(const FString& Name)
		{
			const uint32 Handle = NextHandle++;
			Names.Add(Handle, Name);
			return UE::Online::FAccountId(UE::Online::EOnlineServices::GameDefined_0, Handle);
		}
		virtual FString ToString(const UE::Online::FAccountId& AccountId) const override
		{
			const FString* Name = Names.Find(AccountId.GetHandle());
			return Name ? *Name : FString();
		}
		virtual FString ToLogString(const UE::Online::FAccountId& AccountId) const override { return ToString(AccountId); }
		virtual TArray<uint8> ToReplicationData(const UE::Online::FAccountId&) const override { return TArray<uint8>(); }
		virtual UE::Online::FAccountId FromReplicationData(const TArray<uint8>&) override { return UE::Online::FAccountId(); }
		virtual UE::Online::FAccountId FromStringData(const FString&) override { return UE::Online::FAccountId(); }

	private:
		TMap<uint32, FString> Names;
		uint32 NextHandle = 1;
	};

	class FTestUniqueNetId : public FUniqueNetId
	{
	public:
		explicit FTestUniqueNetId(const FString& InId) : Id(InId) {}
		virtual bool IsValid() const override { return !Id.IsEmpty(); }
		virtual FName GetType() const override { return FName(TEXT("SRTest")); }
		virtual const uint8* GetBytes() const override { return reinterpret_cast<const uint8*>(*Id); }
		virtual int32 GetSize() const override { return Id.Len() * sizeof(TCHAR); }
		virtual FString ToString() const override { return Id; }
		virtual FString ToDebugString() const override { return Id; }

	private:
		FString Id;
	};

	FSRUtilityTarget MakeTarget(const TCHAR* Id, float Distance, float Health, float Threat, bool bInCover)
	{
		FSRUtilityTarget Target;
		Target.TargetId = FName(Id);
		Target.DisplayName = Id;
		Target.Distance = Distance;
		Target.Health = Health;
		Target.Threat = Threat;
		Target.bVisible = true;
		Target.bInCover = bInCover;
		Target.CoverQuality = bInCover ? 0.85f : 0.0f;
		return Target;
	}
}

ASRUtilitySelfTest::ASRUtilitySelfTest()
{
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.bTickEvenWhenPaused = true;
}

void ASRUtilitySelfTest::BeginPlay()
{
	Super::BeginPlay();
	UE_LOG(LogAetherwakeEmpires, Warning, TEXT("Utility Intelligence self-test starting."));
}

void ASRUtilitySelfTest::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	if (bDone)
	{
		return;
	}
	if (!bChecksRan)
	{
		bChecksRan = true;
		RunChecks();
		return;
	}
	if (AutoStage > 0)
	{
		UpdateAutoTimerChecks(DeltaSeconds);
		return;
	}
	if (SpawnCombatStage > 0)
	{
		UpdateSpawnCombatChecks(DeltaSeconds);
		return;
	}
	if (WeaponNoiseStage > 0)
	{
		UpdateWeaponNoiseChecks(DeltaSeconds);
		return;
	}
	if (GrenadeNoiseStage > 0)
	{
		UpdateGrenadeNoiseChecks(DeltaSeconds);
		return;
	}
	if (BlockedAdvanceStage > 0)
	{
		UpdateBlockedAdvanceChecks(DeltaSeconds);
		return;
	}
	if (BlockedTakeCoverStage > 0)
	{
		UpdateBlockedTakeCoverChecks(DeltaSeconds);
		return;
	}
	if (BlockedInvestigateStage > 0)
	{
		UpdateBlockedInvestigateChecks(DeltaSeconds);
		return;
	}
	if (BossCycleStage > 0)
	{
		UpdateBossAbilityCycleChecks(DeltaSeconds);
		return;
	}
	if (ActionStage > 0)
	{
		UpdateActionChecks(DeltaSeconds);
		return;
	}
	UpdateHearingChecks(DeltaSeconds);
}

void ASRUtilitySelfTest::RunChecks()
{
	const TArray<FSRUtilityDecision> Defaults = USRUtilityProfile::MakeDefaultDecisions();
	TSet<FName> DefaultIds;
	for (const FSRUtilityDecision& Decision : Defaults)
	{
		DefaultIds.Add(Decision.DecisionId);
	}
	const bool bHasCoreDecisions = Defaults.Num() >= 10
		&& DefaultIds.Contains(TEXT("attack"))
		&& DefaultIds.Contains(TEXT("finish_target"))
		&& DefaultIds.Contains(TEXT("take_cover"))
		&& DefaultIds.Contains(TEXT("flank"))
		&& DefaultIds.Contains(TEXT("suppress"))
		&& DefaultIds.Contains(TEXT("retreat"))
		&& DefaultIds.Contains(TEXT("reload"))
		&& DefaultIds.Contains(TEXT("advance"))
		&& DefaultIds.Contains(TEXT("investigate"))
		&& DefaultIds.Contains(TEXT("idle"));
	Check(bHasCoreDecisions, TEXT("default profile has combat decisions"),
		FString::Printf(TEXT("%d decisions: attack, finish_target, take_cover, flank, suppress, retreat, reload, advance, investigate, idle"), Defaults.Num()));

	// Per-target scoring: the same decision must score both targets and pick the better one.
	FSRUtilityDecision Probe;
	Probe.DecisionId = TEXT("probe");
	Probe.DisplayName = TEXT("Probe");
	Probe.ActionId = TEXT("probe");
	Probe.BaseWeight = 1.0f;
	Probe.bRequiresTarget = true;
	{
		FSRUtilityConsideration HealthInput;
		HealthInput.Input = ESRUtilityInput::TargetHealth;
		HealthInput.Curve = ESRUtilityCurve::InverseLinear;
		HealthInput.Weight = 1.0f;
		Probe.Considerations.Add(HealthInput);
		FSRUtilityConsideration DistanceInput;
		DistanceInput.Input = ESRUtilityInput::TargetDistance;
		DistanceInput.Curve = ESRUtilityCurve::InverseLinear;
		DistanceInput.Weight = 1.0f;
		Probe.Considerations.Add(DistanceInput);
	}
	const TArray<FSRUtilityDecision> ProbeDecisions = { Probe };
	FSRUtilityContext ProbeContext;
	ProbeContext.MaxRange = 4000.0f;
	const TArray<FSRUtilityTarget> ProbeTargets = {
		MakeTarget(TEXT("Near"), 500.0f, 0.2f, 0.8f, false),
		MakeTarget(TEXT("Far"), 3500.0f, 0.9f, 0.2f, false)
	};
	const FSRUtilitySelection ProbeSelection = USRUtilityScoring::Evaluate(ProbeDecisions, ProbeContext, ProbeTargets);
	const FSRUtilityDecisionScore* ProbeScore = ProbeSelection.DecisionScores.Num() > 0 ? &ProbeSelection.DecisionScores[0] : nullptr;
	Check(ProbeSelection.bValid && ProbeSelection.TargetId == TEXT("Near") && ProbeScore && ProbeScore->TargetScores.Num() == 2
		&& ProbeScore->BestTargetIndex == 0 && ProbeScore->BestTargetId == TEXT("Near")
		&& ProbeScore->TargetScores[0].Score > ProbeScore->TargetScores[1].Score,
		TEXT("each decision is scored per target and picks the best target"),
		ProbeScore && ProbeScore->TargetScores.Num() == 2
			? FString::Printf(TEXT("Near=%.3f Far=%.3f selected=%s"), ProbeScore->TargetScores[0].Score, ProbeScore->TargetScores[1].Score, *ProbeSelection.TargetId.ToString())
			: TEXT("missing target scores"));

	// Every default decision is scored for every target, and the winner is the highest score.
	FSRUtilityContext NormalContext;
	const TArray<FSRUtilityTarget> TwoTargets = {
		MakeTarget(TEXT("Raider"), 900.0f, 0.35f, 0.80f, false),
		MakeTarget(TEXT("Gunner"), 2600.0f, 1.0f, 0.55f, true)
	};
	const FSRUtilitySelection NormalSelection = USRUtilityScoring::Evaluate(Defaults, NormalContext, TwoTargets);
	bool bAllDecisionsScoredAllTargets = NormalSelection.DecisionScores.Num() == Defaults.Num();
	for (const FSRUtilityDecisionScore& Score : NormalSelection.DecisionScores)
	{
		bAllDecisionsScoredAllTargets = bAllDecisionsScoredAllTargets && Score.TargetScores.Num() == TwoTargets.Num();
	}
	Check(bAllDecisionsScoredAllTargets, TEXT("all decisions are scored for all targets"),
		FString::Printf(TEXT("%d decisions x %d targets"), NormalSelection.DecisionScores.Num(), TwoTargets.Num()));

	float HighestScore = -1.0f;
	int32 HighestIndex = INDEX_NONE;
	for (int32 Index = 0; Index < NormalSelection.DecisionScores.Num(); ++Index)
	{
		const FSRUtilityDecisionScore& Score = NormalSelection.DecisionScores[Index];
		if (HighestIndex == INDEX_NONE || Score.BestScore > HighestScore)
		{
			HighestScore = Score.BestScore;
			HighestIndex = Index;
		}
	}
	Check(NormalSelection.bValid && HighestIndex == NormalSelection.DecisionIndex
		&& FMath::IsNearlyEqual(NormalSelection.Score, HighestScore, 0.0001f),
		TEXT("highest scoring decision is selected"),
		FString::Printf(TEXT("selected=%s score=%.3f best=%.3f"), *NormalSelection.DecisionId.ToString(), NormalSelection.Score, HighestScore));

	// Context changes should change the winning decision (emergent behavior).
	{
		FSRUtilityContext ReloadContext;
		ReloadContext.SelfAmmo = 0.05f;
		ReloadContext.ReloadSafety = 0.90f;
		const TArray<FSRUtilityTarget> OneFar = { MakeTarget(TEXT("Raider"), 2000.0f, 1.0f, 0.5f, false) };
		const FSRUtilitySelection Selection = USRUtilityScoring::Evaluate(Defaults, ReloadContext, OneFar);
		Check(Selection.bValid && Selection.ActionId == TEXT("reload"), TEXT("low ammo selects Reload"),
			FString::Printf(TEXT("action=%s score=%.3f"), *Selection.ActionId.ToString(), Selection.Score));
	}
	{
		FSRUtilityContext RetreatContext;
		RetreatContext.SelfHealth = 0.15f;
		RetreatContext.SelfArmor = 0.10f;
		RetreatContext.SelfUnderFire = 0.90f;
		RetreatContext.NearbyEnemies = 0.80f;
		RetreatContext.CoverQuality = 0.05f;
		RetreatContext.SelfAmmo = 0.80f;
		const TArray<FSRUtilityTarget> NoTargets;
		const FSRUtilitySelection Selection = USRUtilityScoring::Evaluate(Defaults, RetreatContext, NoTargets);
		Check(Selection.bValid && Selection.ActionId == TEXT("retreat"), TEXT("low health with no cover selects Retreat"),
			FString::Printf(TEXT("action=%s score=%.3f"), *Selection.ActionId.ToString(), Selection.Score));
	}
	{
		FSRUtilityContext CoverContext;
		CoverContext.SelfHealth = 0.30f;
		CoverContext.SelfArmor = 0.40f;
		CoverContext.SelfUnderFire = 0.80f;
		CoverContext.CoverQuality = 0.90f;
		CoverContext.bSelfInCover = false;
		CoverContext.NearbyEnemies = 0.50f;
		CoverContext.SelfAmmo = 0.90f;
		const TArray<FSRUtilityTarget> OneFar = { MakeTarget(TEXT("Raider"), 3200.0f, 1.0f, 0.5f, false) };
		const FSRUtilitySelection Selection = USRUtilityScoring::Evaluate(Defaults, CoverContext, OneFar);
		Check(Selection.bValid && Selection.ActionId == TEXT("take_cover"), TEXT("low health with good cover selects Take Cover"),
			FString::Printf(TEXT("action=%s score=%.3f"), *Selection.ActionId.ToString(), Selection.Score));
	}
	{
		FSRUtilityContext HealthyContext;
		const TArray<FSRUtilityTarget> OneInCover = { MakeTarget(TEXT("Gunner"), 2000.0f, 1.0f, 0.10f, true) };
		const FSRUtilitySelection Selection = USRUtilityScoring::Evaluate(Defaults, HealthyContext, OneInCover);
		Check(Selection.bValid && Selection.ActionId == TEXT("flank"), TEXT("healthy enemy against a low-threat target in cover selects Flank"),
			FString::Printf(TEXT("action=%s score=%.3f"), *Selection.ActionId.ToString(), Selection.Score));
	}
	{
		FSRUtilityContext HealthyContext;
		const TArray<FSRUtilityTarget> ThreatInCover = { MakeTarget(TEXT("Gunner"), 2000.0f, 1.0f, 0.90f, true) };
		const FSRUtilitySelection Selection = USRUtilityScoring::Evaluate(Defaults, HealthyContext, ThreatInCover);
		Check(Selection.bValid && Selection.ActionId == TEXT("suppress"), TEXT("high-threat target in cover selects Suppress"),
			FString::Printf(TEXT("action=%s score=%.3f"), *Selection.ActionId.ToString(), Selection.Score));
	}
	{
		FSRUtilityContext HealthyContext;
		const TArray<FSRUtilityTarget> FarTarget = { MakeTarget(TEXT("Gunner"), 3600.0f, 1.0f, 0.50f, false) };
		const FSRUtilitySelection Selection = USRUtilityScoring::Evaluate(Defaults, HealthyContext, FarTarget);
		Check(Selection.bValid && Selection.ActionId == TEXT("advance"), TEXT("far target at full health selects Advance"),
			FString::Printf(TEXT("action=%s score=%.3f"), *Selection.ActionId.ToString(), Selection.Score));
	}
	{
		// Long range is relative to awareness. The default context uses 4000 cm, the base enemy
		// awareness, so 3000 cm is past the 2286 cm Advance/Suppress crossover and selects Advance.
		// Nightmare has 6000 cm awareness, so 3000 cm is half awareness there and not long range.
		// The per-mode check below tests fixed 3000 cm against each mode's threshold.
		FSRUtilityContext HealthyContext;
		const TArray<FSRUtilityTarget> LongRangeMarine = { MakeTarget(TEXT("Marine"), 3000.0f, 1.0f, 1.0f, false) };
		const FSRUtilitySelection Selection = USRUtilityScoring::Evaluate(Defaults, HealthyContext, LongRangeMarine);
		float AdvanceScore = 0.0f;
		float SuppressScore = 0.0f;
		for (const FSRUtilityDecisionScore& Score : Selection.DecisionScores)
		{
			if (Score.DecisionId == TEXT("advance")) { AdvanceScore = Score.BestScore; }
			if (Score.DecisionId == TEXT("suppress")) { SuppressScore = Score.BestScore; }
		}
		Check(Selection.bValid && Selection.ActionId == TEXT("advance") && AdvanceScore > SuppressScore,
			TEXT("3000 cm Marine is long range at 4000 cm awareness and selects Advance"),
			FString::Printf(TEXT("action=%s score=%.3f advance=%.3f suppress=%.3f"),
				*Selection.ActionId.ToString(), Selection.Score, AdvanceScore, SuppressScore));
	}

	{
		FSRUtilityContext QuietContext;
		const TArray<FSRUtilityTarget> NoTargets;
		const FSRUtilitySelection QuietSelection = USRUtilityScoring::Evaluate(Defaults, QuietContext, NoTargets);
		Check(QuietSelection.bValid && QuietSelection.ActionId != TEXT("investigate"), TEXT("no heard noise does not select Investigate"),
			FString::Printf(TEXT("action=%s score=%.3f"), *QuietSelection.ActionId.ToString(), QuietSelection.Score));
	}
	{
		FSRUtilityContext NoiseContext;
		NoiseContext.HeardNoise = 1.0f;
		const TArray<FSRUtilityTarget> NoTargets;
		const FSRUtilitySelection NoiseSelection = USRUtilityScoring::Evaluate(Defaults, NoiseContext, NoTargets);
		Check(NoiseSelection.bValid && NoiseSelection.ActionId == TEXT("investigate"), TEXT("heard noise selects Investigate"),
			FString::Printf(TEXT("action=%s score=%.3f"), *NoiseSelection.ActionId.ToString(), NoiseSelection.Score));
	}

	// Preview must match runtime scoring and work without Play Mode.
	USRUtilityPreviewAsset* Preview = NewObject<USRUtilityPreviewAsset>(this);
	Preview->PreviewContext = NormalContext;
	Preview->PreviewTargets = TwoTargets;
	Preview->RefreshPreview();
	const FSRUtilityPreviewResult PreviewResult = Preview->PreviewResult;
	bool bPreviewSorted = true;
	for (int32 Index = 1; Index < PreviewResult.Rows.Num(); ++Index)
	{
		bPreviewSorted = bPreviewSorted && PreviewResult.Rows[Index - 1].BestScore >= PreviewResult.Rows[Index].BestScore;
	}
	Check(PreviewResult.bValid && PreviewResult.SelectedDecisionId == NormalSelection.DecisionId
		&& PreviewResult.SelectedTargetId == NormalSelection.TargetId
		&& FMath::IsNearlyEqual(PreviewResult.SelectedScore, NormalSelection.Score, 0.0001f)
		&& PreviewResult.Rows.Num() == Defaults.Num() && bPreviewSorted
		&& PreviewResult.Summary.Contains(NormalSelection.DisplayName),
		TEXT("editor preview matches runtime selection"),
		FString::Printf(TEXT("preview=%s/%s %.3f rows=%d runtime=%s/%s %.3f"), *PreviewResult.SelectedDecisionId.ToString(),
			*PreviewResult.SelectedTargetId.ToString(), PreviewResult.SelectedScore, PreviewResult.Rows.Num(),
			*NormalSelection.DecisionId.ToString(), *NormalSelection.TargetId.ToString(), NormalSelection.Score));

	USRUtilityProfile* Profile = NewObject<USRUtilityProfile>(this);
	Preview->Profile = Profile;
	Preview->RefreshPreview();
	Check(Preview->PreviewResult.bValid && Preview->PreviewResult.SelectedDecisionId == NormalSelection.DecisionId
		&& Preview->PreviewResult.Rows.Num() == Profile->Decisions.Num(),
		TEXT("preview uses an assigned profile asset"),
		FString::Printf(TEXT("decisions=%d selected=%s"), Profile->Decisions.Num(), *Preview->PreviewResult.SelectedDecisionId.ToString()));

	// Difficulty settings must exist for all four modes and ascend in every stat.
	const TArray<FSRDifficultyProfile> EasyToNightmare = {
		USRDifficultySettings::Get().GetProfile(ESRDifficultyMode::Easy),
		USRDifficultySettings::Get().GetProfile(ESRDifficultyMode::Medium),
		USRDifficultySettings::Get().GetProfile(ESRDifficultyMode::Hard),
		USRDifficultySettings::Get().GetProfile(ESRDifficultyMode::Nightmare)
	};
	bool bModesValid = EasyToNightmare.Num() == 4;
	for (int32 Index = 0; Index < EasyToNightmare.Num(); ++Index)
	{
		bModesValid = bModesValid && static_cast<uint8>(EasyToNightmare[Index].Mode) == static_cast<uint8>(Index);
	}
	Check(bModesValid, TEXT("all four difficulty modes are configured"),
		FString::Printf(TEXT("modes: Easy, Medium, Hard, Nightmare (%d profiles)"), EasyToNightmare.Num()));

	// Spawn one enemy and apply every mode to check real enemy stats and brain tuning.
	FActorSpawnParameters SpawnParams;
	SpawnParams.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	ASREnemyCharacter* Enemy = GetWorld() ? GetWorld()->SpawnActor<ASREnemyCharacter>(
		ASREnemyCharacter::StaticClass(), FVector(0.0f, 0.0f, 120.0f), FRotator::ZeroRotator, SpawnParams) : nullptr;
	Check(Enemy != nullptr && Enemy->GetUtilityBrain() != nullptr, TEXT("utility enemy spawns with a brain"),
		Enemy ? FString::Printf(TEXT("%s brain=%s"), *Enemy->GetName(), *Enemy->GetUtilityBrain()->GetName()) : TEXT("spawn failed"));

	if (Enemy)
	{
		if (USRUtilityBrainComponent* Brain = Enemy->GetUtilityBrain())
		{
			Brain->TargetSamples = TwoTargets;
			Brain->Context = NormalContext;
		}
		const FSRUtilitySelection Executed = Enemy->EvaluateDecisionNow();
		Check(Executed.bValid && Enemy->GetLastDecision().bValid && Enemy->GetDecisionExecutionCount() >= 1
			&& Enemy->CurrentActionId == NormalSelection.ActionId && Enemy->CurrentTargetId == NormalSelection.TargetId,
			TEXT("enemy brain executes its highest scoring decision"),
			FString::Printf(TEXT("action=%s target=%s score=%.3f executions=%d"), *Enemy->CurrentActionId.ToString(),
				*Enemy->CurrentTargetId.ToString(), Executed.Score, Enemy->GetDecisionExecutionCount()));

		const TArray<ESRDifficultyMode> Modes = {
			ESRDifficultyMode::Easy,
			ESRDifficultyMode::Medium,
			ESRDifficultyMode::Hard,
			ESRDifficultyMode::Nightmare
		};
		TArray<float> HealthValues;
		TArray<float> ArmorValues;
		TArray<float> EffectiveHealthValues;
		TArray<float> DamageValues;
		TArray<float> AimErrorValues;
		TArray<float> IntervalValues;
		TArray<float> RangeValues;
		bool bAppliedAllModes = true;
		for (const ESRDifficultyMode Mode : Modes)
		{
			Enemy->ApplyDifficultyMode(Mode);
			bAppliedAllModes = bAppliedAllModes && Enemy->GetAppliedDifficulty() == Mode;
			HealthValues.Add(Enemy->GetMaxHealth());
			ArmorValues.Add(Enemy->GetArmor());
			EffectiveHealthValues.Add(Enemy->GetEffectiveHealth());
			DamageValues.Add(Enemy->GetAttackDamage());
			AimErrorValues.Add(Enemy->GetAimErrorDegrees());
			IntervalValues.Add(Enemy->GetUtilityBrain()->EvaluationInterval);
			RangeValues.Add(Enemy->GetUtilityBrain()->Context.MaxRange);
		}
		const bool bHealthAscends = HealthValues[0] < HealthValues[1] && HealthValues[1] < HealthValues[2] && HealthValues[2] < HealthValues[3];
		const bool bArmorAscends = ArmorValues[0] < ArmorValues[1] && ArmorValues[1] < ArmorValues[2] && ArmorValues[2] < ArmorValues[3];
		const bool bEffectiveAscends = EffectiveHealthValues[0] < EffectiveHealthValues[1]
			&& EffectiveHealthValues[1] < EffectiveHealthValues[2] && EffectiveHealthValues[2] < EffectiveHealthValues[3];
		Check(bAppliedAllModes && bHealthAscends && bArmorAscends && bEffectiveAscends,
			TEXT("higher difficulty raises enemy health and armor"),
			FString::Printf(TEXT("HP %.0f/%.0f/%.0f/%.0f armor %.1f/%.1f/%.1f/%.1f effective HP %.1f/%.1f/%.1f/%.1f"),
				HealthValues[0], HealthValues[1], HealthValues[2], HealthValues[3],
				ArmorValues[0], ArmorValues[1], ArmorValues[2], ArmorValues[3],
				EffectiveHealthValues[0], EffectiveHealthValues[1], EffectiveHealthValues[2], EffectiveHealthValues[3]));

		const bool bDamageAscends = DamageValues[0] < DamageValues[1] && DamageValues[1] < DamageValues[2] && DamageValues[2] < DamageValues[3];
		const bool bAimErrorFalls = AimErrorValues[0] > AimErrorValues[1] && AimErrorValues[1] > AimErrorValues[2] && AimErrorValues[2] > AimErrorValues[3];
		Check(bDamageAscends && bAimErrorFalls, TEXT("higher difficulty raises enemy damage and accuracy"),
			FString::Printf(TEXT("damage %.1f/%.1f/%.1f/%.1f aim error %.2f/%.2f/%.2f/%.2f deg"),
				DamageValues[0], DamageValues[1], DamageValues[2], DamageValues[3],
				AimErrorValues[0], AimErrorValues[1], AimErrorValues[2], AimErrorValues[3]));

		const bool bIntervalFalls = IntervalValues[0] > IntervalValues[1] && IntervalValues[1] > IntervalValues[2] && IntervalValues[2] > IntervalValues[3];
		const bool bRangeRises = RangeValues[0] < RangeValues[1] && RangeValues[1] < RangeValues[2] && RangeValues[2] < RangeValues[3];
		Check(bIntervalFalls && bRangeRises, TEXT("higher difficulty makes the brain faster and more aware"),
			FString::Printf(TEXT("interval %.3f/%.3f/%.3f/%.3f s awareness %.0f/%.0f/%.0f/%.0f cm"),
				IntervalValues[0], IntervalValues[1], IntervalValues[2], IntervalValues[3],
				RangeValues[0], RangeValues[1], RangeValues[2], RangeValues[3]));

		// Co-op scaling: extra Marines raise enemy health and damage, capped at the setting.
		Enemy->ApplyCoopScaling(1);
		Enemy->ApplyDifficultyMode(ESRDifficultyMode::Medium);
		const float SoloHealth = Enemy->GetMaxHealth();
		const float SoloDamage = Enemy->GetAttackDamage();
		Enemy->ApplyCoopScaling(2);
		const float DuoHealth = Enemy->GetMaxHealth();
		const float DuoDamage = Enemy->GetAttackDamage();
		const FSRCoopScalingProfile DuoScaling = USRDifficultySettings::Get().GetCoopScaling(2);
		Enemy->ApplyCoopScaling(4);
		const float SquadHealth = Enemy->GetMaxHealth();
		const FSRCoopScalingProfile SquadScaling = USRDifficultySettings::Get().GetCoopScaling(4);
		Check(DuoHealth > SoloHealth && SquadHealth > DuoHealth
			&& FMath::IsNearlyEqual(DuoHealth, SoloHealth * DuoScaling.HealthMultiplier, 1.0f)
			&& FMath::IsNearlyEqual(SquadHealth, SoloHealth * SquadScaling.HealthMultiplier, 1.0f)
			&& FMath::IsNearlyEqual(DuoDamage, SoloDamage * DuoScaling.DamageMultiplier, 0.1f)
			&& Enemy->GetAppliedCoopPlayers() == 4,
			TEXT("co-op scaling raises enemy health and damage per extra Marine"),
			FString::Printf(TEXT("health %.0f/%.0f/%.0f damage %.1f/%.1f for 1/2/4 players, cap %d"),
				SoloHealth, DuoHealth, SquadHealth, SoloDamage, DuoDamage,
				USRDifficultySettings::Get().CoopMaxPlayers));
		Enemy->ApplyCoopScaling(1);
		Enemy->ApplyDifficultyMode(ESRDifficultyMode::Medium);

		// Four robot archetypes plus the boss and mini-boss must have distinct combat profiles.
		if (ASREnemyCharacter* ArchetypeEnemy = GetWorld()->SpawnActor<ASREnemyCharacter>(
			ASREnemyCharacter::StaticClass(), FVector(0.0f, -200.0f, 120.0f), FRotator::ZeroRotator, SpawnParams))
		{
			if (USRUtilityBrainComponent* ArchetypeBrain = ArchetypeEnemy->GetUtilityBrain())
			{
				ArchetypeBrain->bAutoEvaluate = false;
				ArchetypeBrain->SetComponentTickEnabled(false);
			}
			ArchetypeEnemy->ApplyDifficultyMode(ESRDifficultyMode::Medium);
			ArchetypeEnemy->ApplyCoopScaling(1);

			struct FArchetypeSample
			{
				float Health = 0.0f;
				float Armor = 0.0f;
				float Damage = 0.0f;
				float MoveSpeed = 0.0f;
				int32 Magazine = 0;
			};
			const ESREnemyArchetype RobotArchetypes[] = {
				ESREnemyArchetype::AlienTrooper, ESREnemyArchetype::AlienMarksman, ESREnemyArchetype::AlienDrone,
				ESREnemyArchetype::AlienHeavy, ESREnemyArchetype::AlienMiniBoss, ESREnemyArchetype::AlienBoss
			};
			TArray<FArchetypeSample> Samples;
			for (const ESREnemyArchetype Archetype : RobotArchetypes)
			{
				ArchetypeEnemy->SetEnemyArchetype(Archetype);
				FArchetypeSample& Sample = Samples.AddDefaulted_GetRef();
				Sample.Health = ArchetypeEnemy->GetMaxHealth();
				Sample.Armor = ArchetypeEnemy->GetArmor();
				Sample.Damage = ArchetypeEnemy->GetAttackDamage();
				Sample.MoveSpeed = ArchetypeEnemy->GetCharacterMovement() ? ArchetypeEnemy->GetCharacterMovement()->MaxWalkSpeed : 0.0f;
				Sample.Magazine = ArchetypeEnemy->GetMagazineSize();
			}
			const FSREnemyArchetypeProfile TrooperProfile = ASREnemyCharacter::GetArchetypeProfile(ESREnemyArchetype::AlienTrooper);
			const bool bDistinctArchetypes = Samples.Num() == 6
				&& FMath::IsNearlyEqual(Samples[0].Health, TrooperProfile.Health, 1.0f)
				&& Samples[1].Damage > Samples[0].Damage && Samples[1].Magazine < Samples[0].Magazine
				&& Samples[2].Health < Samples[0].Health && Samples[2].MoveSpeed > Samples[0].MoveSpeed
				&& Samples[3].Health > Samples[0].Health && Samples[3].MoveSpeed < Samples[0].MoveSpeed
				&& Samples[4].Health > Samples[3].Health && Samples[5].Health > Samples[4].Health
				&& Samples[5].Damage > Samples[0].Damage && Samples[5].Armor > Samples[0].Armor;
			Check(bDistinctArchetypes, TEXT("four robot archetypes plus boss and mini-boss have distinct stats"),
				FString::Printf(TEXT("HP %.0f/%.0f/%.0f/%.0f/%.0f/%.0f damage %.0f/%.0f/%.0f/%.0f/%.0f/%.0f speed %.0f/%.0f/%.0f/%.0f/%.0f/%.0f mag %d/%d/%d/%d/%d/%d"),
					Samples[0].Health, Samples[1].Health, Samples[2].Health, Samples[3].Health, Samples[4].Health, Samples[5].Health,
					Samples[0].Damage, Samples[1].Damage, Samples[2].Damage, Samples[3].Damage, Samples[4].Damage, Samples[5].Damage,
					Samples[0].MoveSpeed, Samples[1].MoveSpeed, Samples[2].MoveSpeed, Samples[3].MoveSpeed, Samples[4].MoveSpeed, Samples[5].MoveSpeed,
					Samples[0].Magazine, Samples[1].Magazine, Samples[2].Magazine, Samples[3].Magazine, Samples[4].Magazine, Samples[5].Magazine));

			ArchetypeEnemy->SetEnemyArchetype(ESREnemyArchetype::AlienHeavy);
			ArchetypeEnemy->ApplyDifficultyMode(ESRDifficultyMode::Nightmare);
			const FSREnemyArchetypeProfile HeavyProfile = ASREnemyCharacter::GetArchetypeProfile(ESREnemyArchetype::AlienHeavy);
			const FSRDifficultyProfile NightmareProfile = USRDifficultySettings::Get().GetProfile(ESRDifficultyMode::Nightmare);
			const float ExpectedHeavyHealth = FMath::RoundToFloat(HeavyProfile.Health * NightmareProfile.EnemyHealthMultiplier);
			Check(FMath::IsNearlyEqual(ArchetypeEnemy->GetMaxHealth(), ExpectedHeavyHealth, 1.0f)
				&& ArchetypeEnemy->GetMagazineSize() == HeavyProfile.MagazineSize
				&& FMath::IsNearlyEqual(ArchetypeEnemy->GetAttackDamage(), HeavyProfile.Damage * NightmareProfile.EnemyDamageMultiplier, 0.1f),
				TEXT("archetype stats stay in place under difficulty scaling"),
				FString::Printf(TEXT("Heavy Nightmare health %.0f (expected %.0f), damage %.1f, magazine %d"),
					ArchetypeEnemy->GetMaxHealth(), ExpectedHeavyHealth, ArchetypeEnemy->GetAttackDamage(), ArchetypeEnemy->GetMagazineSize()));
			ArchetypeEnemy->Destroy();
		}
		else
		{
			Check(false, TEXT("archetype test enemy spawns"), TEXT("spawn failed"));
		}

		// Co-op enemy count scaling: 50% more per extra Marine, rounded, with a floor at base.
		{
			const USRDifficultySettings& Settings = USRDifficultySettings::Get();
			const FSRCoopScalingProfile DuoCount = Settings.GetCoopScaling(2);
			const FSRCoopScalingProfile FourCount = Settings.GetCoopScaling(4);
			ASRGameMode* GameMode = GetWorld() ? Cast<ASRGameMode>(GetWorld()->GetAuthGameMode()) : nullptr;
			const int32 SoloBurst = GameMode ? GameMode->GetScaledEnemyCount(10) : 0;
			Check(FMath::IsNearlyEqual(DuoCount.EnemyCountMultiplier, 1.5f, 0.01f)
				&& FMath::IsNearlyEqual(FourCount.EnemyCountMultiplier, 2.5f, 0.01f)
				&& Settings.GetCoopEnemyCount(10, 1) == 10
				&& Settings.GetCoopEnemyCount(10, 2) == 15
				&& Settings.GetCoopEnemyCount(10, 4) == 25
				&& Settings.GetCoopEnemyCount(0, 4) == 0
				&& SoloBurst == 10,
				TEXT("co-op enemy count scales with player count"),
				FString::Printf(TEXT("2p mult %.2f 4p mult %.2f counts base 10: %d/%d/%d solo burst %d"),
					DuoCount.EnemyCountMultiplier, FourCount.EnemyCountMultiplier,
					Settings.GetCoopEnemyCount(10, 1), Settings.GetCoopEnemyCount(10, 2),
					Settings.GetCoopEnemyCount(10, 4), SoloBurst));
		}

		Check(ASREnemyCharacter::GetBossPhaseCount(ESREnemyArchetype::AlienBoss) == 3
			&& ASREnemyCharacter::GetBossPhaseCount(ESREnemyArchetype::AlienMiniBoss) == 2
			&& ASREnemyCharacter::GetBossPhaseCount(ESREnemyArchetype::AlienDrone) == 0
			&& ASREnemyCharacter::GetBossPhaseForHealth(ESREnemyArchetype::AlienBoss, 0.67f) == ESRBossPhase::Phase1
			&& ASREnemyCharacter::GetBossPhaseForHealth(ESREnemyArchetype::AlienBoss, 0.50f) == ESRBossPhase::Phase2
			&& ASREnemyCharacter::GetBossPhaseForHealth(ESREnemyArchetype::AlienBoss, 0.34f) == ESRBossPhase::Phase2
			&& ASREnemyCharacter::GetBossPhaseForHealth(ESREnemyArchetype::AlienBoss, 0.25f) == ESRBossPhase::Phase3
			&& ASREnemyCharacter::GetBossPhaseForHealth(ESREnemyArchetype::AlienMiniBoss, 0.51f) == ESRBossPhase::Phase1
			&& ASREnemyCharacter::GetBossPhaseForHealth(ESREnemyArchetype::AlienMiniBoss, 0.50f) == ESRBossPhase::Phase2
			&& ASREnemyCharacter::GetBossPhaseForHealth(ESREnemyArchetype::AlienDrone, 0.50f) == ESRBossPhase::None,
			TEXT("boss phase counts and thresholds match archetypes"),
			FString::Printf(TEXT("Boss=%d MiniBoss=%d Drone=%d thresholds 67/50/34/25 -> %s/%s/%s/%s"),
				ASREnemyCharacter::GetBossPhaseCount(ESREnemyArchetype::AlienBoss),
				ASREnemyCharacter::GetBossPhaseCount(ESREnemyArchetype::AlienMiniBoss),
				ASREnemyCharacter::GetBossPhaseCount(ESREnemyArchetype::AlienDrone),
				*UEnum::GetValueAsString(ASREnemyCharacter::GetBossPhaseForHealth(ESREnemyArchetype::AlienBoss, 0.67f)),
				*UEnum::GetValueAsString(ASREnemyCharacter::GetBossPhaseForHealth(ESREnemyArchetype::AlienBoss, 0.50f)),
				*UEnum::GetValueAsString(ASREnemyCharacter::GetBossPhaseForHealth(ESREnemyArchetype::AlienBoss, 0.34f)),
				*UEnum::GetValueAsString(ASREnemyCharacter::GetBossPhaseForHealth(ESREnemyArchetype::AlienBoss, 0.25f))));

		FSRBossMemoryStore::Get().ResetForTest();
		UWorld* BossWorld = GetWorld();
		TSet<ASREnemyCharacter*> ExistingEnemies;
		if (BossWorld)
		{
			for (TActorIterator<ASREnemyCharacter> It(BossWorld); It; ++It)
			{
				ExistingEnemies.Add(*It);
			}
		}
		FActorSpawnParameters BossSpawnParams;
		BossSpawnParams.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
		ASRMarineCharacter* BossDummy = BossWorld ? BossWorld->SpawnActor<ASRMarineCharacter>(ASRMarineCharacter::StaticClass(),
			FVector(-1000.0f, 1720.0f, 120.0f), FRotator::ZeroRotator, BossSpawnParams) : nullptr;
		ASREnemyCharacter* Boss = BossWorld ? BossWorld->SpawnActor<ASREnemyCharacter>(ASREnemyCharacter::StaticClass(),
			FVector(-1000.0f, 1500.0f, 120.0f), FRotator::ZeroRotator, BossSpawnParams) : nullptr;
		if (Boss && BossDummy && BossWorld)
		{
			Boss->SetEnemyArchetype(ESREnemyArchetype::AlienBoss);
			Boss->BaseAimErrorDegrees = 0.0f;
			Boss->ApplyDifficultyMode(ESRDifficultyMode::Medium);
			Boss->ApplyCoopScaling(1);
			Boss->SetCombatTarget(BossDummy);
			if (USRUtilityBrainComponent* Brain = Boss->GetUtilityBrain())
			{
				Brain->bAutoEvaluate = false;
				Brain->bAutoFindPlayerMarines = false;
			}
			auto CountBossAdds = [Boss, BossWorld, &ExistingEnemies]()
			{
				int32 Count = 0;
				for (TActorIterator<ASREnemyCharacter> It(BossWorld); It; ++It)
				{
					if (*It != Boss && !ExistingEnemies.Contains(*It) && It->IsAlive())
					{
						++Count;
					}
				}
				return Count;
			};

			const float Phase1Damage = Boss->GetAttackDamage();
			const float Phase1Speed = Boss->GetCharacterMovement() ? Boss->GetCharacterMovement()->MaxWalkSpeed : 0.0f;
			const int32 ShotsBeforeVolley = Boss->GetShotsFired();
			const bool bPhase1Shockwave = Boss->TryUseBossAbility(ESRBossAbility::Shockwave, true);
			const bool bPhase1Deploy = Boss->TryUseBossAbility(ESRBossAbility::DeployDrones, true);
			const bool bPhase1Volley = Boss->TryUseBossAbility(ESRBossAbility::Volley, true);
			const int32 VolleyRemainingP1 = Boss->GetBossVolleyShotsRemaining();
			const int32 ShotsAfterVolley = Boss->GetShotsFired();
			Check(!bPhase1Shockwave && !bPhase1Deploy && bPhase1Volley
				&& ShotsAfterVolley > ShotsBeforeVolley && VolleyRemainingP1 == 2
				&& Boss->GetLastBossAbility() == ESRBossAbility::Volley
				&& Boss->GetActiveBossAbility() == ESRBossAbility::Volley,
				TEXT("boss volley fires in Phase1 and Shockwave waits for Phase2"),
				FString::Printf(TEXT("shockwave=%d deploy=%d volley=%d shots %d->%d remaining=%d"),
					bPhase1Shockwave ? 1 : 0, bPhase1Deploy ? 1 : 0, bPhase1Volley ? 1 : 0,
					ShotsBeforeVolley, ShotsAfterVolley, VolleyRemainingP1));

			const float BossMaxHealth = Boss->GetMaxHealth();
			const float ArmorFactor = FMath::Max(0.05f, 1.0f - Boss->GetArmorDamageResistance());
			Boss->TakeDamage((BossMaxHealth * 0.40f) / ArmorFactor, FDamageEvent(), nullptr, nullptr);
			const bool bPhase2 = Boss->GetBossPhase() == ESRBossPhase::Phase2;
			const float Phase2Damage = Boss->GetAttackDamage();
			const float Phase2Speed = Boss->GetCharacterMovement() ? Boss->GetCharacterMovement()->MaxWalkSpeed : 0.0f;
			const int32 AddsAfterP2 = CountBossAdds();
			Boss->TakeDamage((BossMaxHealth * 0.35f) / ArmorFactor, FDamageEvent(), nullptr, nullptr);
			const bool bPhase3 = Boss->GetBossPhase() == ESRBossPhase::Phase3;
			const float Phase3Damage = Boss->GetAttackDamage();
			const float Phase3Speed = Boss->GetCharacterMovement() ? Boss->GetCharacterMovement()->MaxWalkSpeed : 0.0f;
			const int32 AddsAfterP3 = CountBossAdds();
			Check(bPhase2 && bPhase3
				&& Phase2Damage > Phase1Damage + 0.1f && Phase3Damage > Phase2Damage + 0.1f
				&& Phase2Speed > Phase1Speed + 0.1f && Phase3Speed > Phase2Speed + 0.1f
				&& Boss->GetBossPhaseTransitionCount() == 2
				&& AddsAfterP2 == 2 && AddsAfterP3 == 5 && Boss->GetBossSummonedCount() == 5,
				TEXT("boss phase transitions raise damage and speed and deploy Drone adds"),
				FString::Printf(TEXT("phases=%s/%s transitions=%d damage %.1f/%.1f/%.1f speed %.0f/%.0f/%.0f adds %d/%d summoned=%d"),
					bPhase2 ? TEXT("P2") : TEXT("no"), bPhase3 ? TEXT("P3") : TEXT("no"),
					Boss->GetBossPhaseTransitionCount(), Phase1Damage, Phase2Damage, Phase3Damage,
					Phase1Speed, Phase2Speed, Phase3Speed, AddsAfterP2, AddsAfterP3, Boss->GetBossSummonedCount()));

			const float DummyHealthBefore = BossDummy->GetHealth();
			const bool bShockwave = Boss->TryUseBossAbility(ESRBossAbility::Shockwave, true);
			const bool bWarningCue = Boss->IsBossShockwaveWarningActive()
				&& Boss->GetBossShockwaveWarningRemaining() > 0.0f
				&& Boss->GetActiveBossAbility() == ESRBossAbility::Shockwave;
			const float DummyHealthDuringWarning = BossDummy->GetHealth();
			const bool bShockwaveResolved = Boss->CompleteBossShockwaveWarning();
			const float DummyHealthAfter = BossDummy->GetHealth();
			const bool bWarningCleared = !Boss->IsBossShockwaveWarningActive()
				&& Boss->GetActiveBossAbility() == ESRBossAbility::None;
			Check(BossDummy->IsAlive() && bShockwave && bWarningCue && bShockwaveResolved && bWarningCleared
				&& DummyHealthDuringWarning == DummyHealthBefore && DummyHealthAfter < DummyHealthBefore - 0.5f
				&& Boss->GetLastBossAbility() == ESRBossAbility::Shockwave,
				TEXT("boss shockwave warns before it damages a nearby Marine"),
				FString::Printf(TEXT("used=%d warning=%d for %.2f s, health %.1f -> %.1f -> %.1f, cleared=%d, alive=%d"),
					bShockwave ? 1 : 0, bWarningCue ? 1 : 0, Boss->GetBossShockwaveWarningTime(),
					DummyHealthBefore, DummyHealthDuringWarning, DummyHealthAfter, bWarningCleared ? 1 : 0,
					BossDummy->IsAlive() ? 1 : 0));

			// A wall or cover piece between the boss and a second Marine blocks the shockwave,
			// while the open Marine in radius still takes damage.
			ASRMarineCharacter* BlockedMarine = BossWorld ? BossWorld->SpawnActor<ASRMarineCharacter>(
				ASRMarineCharacter::StaticClass(), FVector(-550.0f, 1500.0f, 120.0f), FRotator::ZeroRotator, BossSpawnParams) : nullptr;
			ASRCoverActor* ShockwaveCover = BossWorld ? BossWorld->SpawnActor<ASRCoverActor>(
				ASRCoverActor::StaticClass(), FVector(-775.0f, 1500.0f, 0.0f), FRotator::ZeroRotator, BossSpawnParams) : nullptr;
			if (ShockwaveCover)
			{
				ShockwaveCover->CoverHeight = 220.0f;
				ShockwaveCover->CoverHalfWidth = 200.0f;
				ShockwaveCover->CoverDepth = 60.0f;
				ShockwaveCover->RebuildCoverMesh();
			}
			const float BlockedHealthBefore = BlockedMarine ? BlockedMarine->GetHealth() : 0.0f;
			const float OpenHealthBefore = BossDummy->GetHealth();
			const bool bBlockedUsed = Boss->TryUseBossAbility(ESRBossAbility::Shockwave, true);
			const bool bBlockedWarning = Boss->IsBossShockwaveWarningActive();
			const bool bBlockedResolved = Boss->CompleteBossShockwaveWarning();
			const float BlockedHealthAfter = BlockedMarine ? BlockedMarine->GetHealth() : 0.0f;
			const float OpenHealthAfter = BossDummy->GetHealth();
			Check(BlockedMarine && ShockwaveCover && bBlockedUsed && bBlockedWarning && bBlockedResolved
				&& BlockedHealthAfter >= BlockedHealthBefore - 0.01f
				&& OpenHealthAfter < OpenHealthBefore - 0.5f,
				TEXT("boss shockwave warning cannot damage a Marine through cover"),
				FString::Printf(TEXT("warning=%d resolved=%d blocked marine %.1f -> %.1f, open marine %.1f -> %.1f"),
					bBlockedWarning ? 1 : 0, bBlockedResolved ? 1 : 0, BlockedHealthBefore, BlockedHealthAfter,
					OpenHealthBefore, OpenHealthAfter));
			if (ShockwaveCover) { ShockwaveCover->Destroy(); }

			// A low 90 cm crate between the boss and the marine must also block the shockwave.
			ASRCoverActor* ShockwaveLowCover = BossWorld ? BossWorld->SpawnActor<ASRCoverActor>(
				ASRCoverActor::StaticClass(), FVector(-775.0f, 1500.0f, 0.0f), FRotator::ZeroRotator, BossSpawnParams) : nullptr;
			if (ShockwaveLowCover)
			{
				ShockwaveLowCover->CoverHeight = 90.0f;
				ShockwaveLowCover->CoverHalfWidth = 200.0f;
				ShockwaveLowCover->CoverDepth = 60.0f;
				ShockwaveLowCover->RebuildCoverMesh();
			}
			const float LowBlockedHealthBefore = BlockedMarine ? BlockedMarine->GetHealth() : 0.0f;
			const bool bLowCoverUsed = Boss->TryUseBossAbility(ESRBossAbility::Shockwave, true);
			const bool bLowCoverWarning = Boss->IsBossShockwaveWarningActive();
			const bool bLowCoverResolved = Boss->CompleteBossShockwaveWarning();
			const float LowBlockedHealthAfter = BlockedMarine ? BlockedMarine->GetHealth() : 0.0f;
			Check(BlockedMarine && ShockwaveLowCover && bLowCoverUsed && bLowCoverWarning && bLowCoverResolved
				&& LowBlockedHealthAfter >= LowBlockedHealthBefore - 0.01f,
				TEXT("boss shockwave warning cannot damage a Marine through low cover"),
				FString::Printf(TEXT("warning=%d resolved=%d blocked marine %.1f -> %.1f behind 90 cm cover"),
					bLowCoverWarning ? 1 : 0, bLowCoverResolved ? 1 : 0, LowBlockedHealthBefore, LowBlockedHealthAfter));
			if (BlockedMarine) { BlockedMarine->Destroy(); }
			if (ShockwaveLowCover) { ShockwaveLowCover->Destroy(); }

			const int32 ShotsBeforePhase3Volley = Boss->GetShotsFired();
			const bool bPhase3Volley = Boss->TryUseBossAbility(ESRBossAbility::Volley, true);
			const int32 Phase3VolleyRemaining = Boss->GetBossVolleyShotsRemaining();
			const bool bPhase3VolleyOk = bPhase3Volley
				&& (Phase3VolleyRemaining == 4 || (Phase3VolleyRemaining == 3 && Boss->GetShotsFired() > ShotsBeforePhase3Volley));
			const int32 AddsBeforeDeploy = CountBossAdds();
			const bool bDeploy = Boss->TryUseBossAbility(ESRBossAbility::DeployDrones, true);
			const int32 AddsAfterDeploy = CountBossAdds();
			int32 SafeAddCount = 0;
			int32 TotalAddCount = 0;
			int32 OverlapBlockedAdds = 0;
			int32 BlockedPathAdds = 0;
			if (BossWorld)
			{
				for (TActorIterator<ASREnemyCharacter> It(BossWorld); It; ++It)
				{
					ASREnemyCharacter* Add = *It;
					if (!IsValid(Add) || Add == Boss || ExistingEnemies.Contains(Add) || !Add->IsAlive())
					{
						continue;
					}
					++TotalAddCount;
					FCollisionQueryParams AddParams(SCENE_QUERY_STAT(SRUtilityBossAddSafe), false, Boss);
					for (TActorIterator<APawn> PawnIt(BossWorld); PawnIt; ++PawnIt)
					{
						AddParams.AddIgnoredActor(*PawnIt);
					}
					const UCapsuleComponent* AddCapsule = Add->GetCapsuleComponent();
					const float AddRadius = AddCapsule ? AddCapsule->GetScaledCapsuleRadius() : 42.0f;
					const float AddHalfHeight = AddCapsule ? AddCapsule->GetScaledCapsuleHalfHeight() : 96.0f;
					const bool bOverlapBlocked = BossWorld->OverlapBlockingTestByChannel(Add->GetActorLocation(),
						FQuat::Identity, ECC_Visibility, FCollisionShape::MakeCapsule(AddRadius, AddHalfHeight), AddParams);
					FHitResult PathHit;
					const bool bPathBlocked = BossWorld->LineTraceSingleByChannel(PathHit,
						Boss->GetActorLocation() + FVector(0.0f, 0.0f, 35.0f),
						Add->GetActorLocation() + FVector(0.0f, 0.0f, 35.0f), ECC_Visibility, AddParams);
					const float AddDistance = FVector::Dist2D(Add->GetActorLocation(), Boss->GetActorLocation());
					if (!bOverlapBlocked && !bPathBlocked && AddDistance >= 150.0f)
					{
						++SafeAddCount;
					}
					if (bOverlapBlocked) { ++OverlapBlockedAdds; }
					if (bPathBlocked) { ++BlockedPathAdds; }
				}
			}
			Check(bPhase3VolleyOk && bDeploy && AddsAfterDeploy == AddsBeforeDeploy + 3
				&& TotalAddCount == AddsAfterDeploy && SafeAddCount == AddsAfterDeploy,
				TEXT("boss Phase3 volley has four shots and Drone adds spawn in safe open spots"),
				FString::Printf(TEXT("volley=%d remaining=%d deploy=%d adds %d->%d, safe %d/%d (overlap %d, blocked path %d)"),
					bPhase3Volley ? 1 : 0, Phase3VolleyRemaining, bDeploy ? 1 : 0, AddsBeforeDeploy, AddsAfterDeploy,
					SafeAddCount, TotalAddCount, OverlapBlockedAdds, BlockedPathAdds));

			const float DeathArmorFactor = FMath::Max(0.05f, 1.0f - Boss->GetArmorDamageResistance());
			Boss->TakeDamage((Boss->GetMaxHealth() + 1000.0f) / DeathArmorFactor, FDamageEvent(), nullptr, nullptr);
			const int32 AddsAfterBossDeath = CountBossAdds();
			Check(!Boss->IsAlive() && Boss->GetBossPhase() == ESRBossPhase::None && AddsAfterBossDeath == 0,
				TEXT("boss death clears its Drone adds"),
				FString::Printf(TEXT("boss alive=%d phase=%s adds alive=%d"),
					Boss->IsAlive() ? 1 : 0, *UEnum::GetValueAsString(Boss->GetBossPhase()), AddsAfterBossDeath));
		}
		else
		{
			Check(false, TEXT("boss test actors spawn"),
				FString::Printf(TEXT("boss=%s dummy=%s"), Boss ? TEXT("yes") : TEXT("no"), BossDummy ? TEXT("yes") : TEXT("no")));
		}
		if (BossWorld)
		{
			TArray<ASREnemyCharacter*> BossSpawnedEnemies;
			for (TActorIterator<ASREnemyCharacter> It(BossWorld); It; ++It)
			{
				if (*It != Boss && !ExistingEnemies.Contains(*It))
				{
					BossSpawnedEnemies.Add(*It);
				}
			}
			for (ASREnemyCharacter* Spawned : BossSpawnedEnemies)
			{
				if (IsValid(Spawned)) { Spawned->Destroy(); }
			}
		}
		if (Boss) { Boss->Destroy(); }
		if (BossDummy) { BossDummy->Destroy(); }

		// MiniBoss and Boss attack sets differ, and each remembers player tactics across fights.
		{
			FSRBossMemoryStore::Get().ResetForTest();
			UWorld* MemoryWorld = GetWorld();
			TSet<ASREnemyCharacter*> BeforeMemoryEnemies;
			if (MemoryWorld)
			{
				for (TActorIterator<ASREnemyCharacter> It(MemoryWorld); It; ++It)
				{
					BeforeMemoryEnemies.Add(*It);
				}
			}
			FActorSpawnParameters MemorySpawnParams;
			MemorySpawnParams.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
			ASRMarineCharacter* MemoryMarine = MemoryWorld ? MemoryWorld->SpawnActor<ASRMarineCharacter>(
				ASRMarineCharacter::StaticClass(), FVector(-1000.0f, 1720.0f, 120.0f), FRotator::ZeroRotator, MemorySpawnParams) : nullptr;
			ASREnemyCharacter* MiniBoss = MemoryWorld ? MemoryWorld->SpawnActor<ASREnemyCharacter>(
				ASREnemyCharacter::StaticClass(), FVector(-1000.0f, 1500.0f, 120.0f), FRotator::ZeroRotator, MemorySpawnParams) : nullptr;
			ASREnemyCharacter* Boss2 = MemoryWorld ? MemoryWorld->SpawnActor<ASREnemyCharacter>(
				ASREnemyCharacter::StaticClass(), FVector(-1300.0f, 1500.0f, 120.0f), FRotator::ZeroRotator, MemorySpawnParams) : nullptr;
			if (MiniBoss && Boss2 && MemoryMarine && MemoryWorld)
			{
				MiniBoss->SetEnemyArchetype(ESREnemyArchetype::AlienMiniBoss);
				MiniBoss->BaseAimErrorDegrees = 0.0f;
				MiniBoss->ApplyDifficultyMode(ESRDifficultyMode::Medium);
				MiniBoss->ApplyCoopScaling(1);
				MiniBoss->SetCombatTarget(MemoryMarine);
				if (USRUtilityBrainComponent* Brain = MiniBoss->GetUtilityBrain())
				{
					Brain->bAutoEvaluate = false;
					Brain->bAutoFindPlayerMarines = false;
				}
				Boss2->SetEnemyArchetype(ESREnemyArchetype::AlienBoss);
				Boss2->BaseAimErrorDegrees = 0.0f;
				Boss2->ApplyDifficultyMode(ESRDifficultyMode::Medium);
				Boss2->ApplyCoopScaling(1);
				Boss2->SetCombatTarget(MemoryMarine);
				if (USRUtilityBrainComponent* Brain = Boss2->GetUtilityBrain())
				{
					Brain->bAutoEvaluate = false;
					Brain->bAutoFindPlayerMarines = false;
				}
				const float BaseMiniDamage = MiniBoss->GetAttackDamage();
				const float BaseMiniSpeed = MiniBoss->GetCharacterMovement() ? MiniBoss->GetCharacterMovement()->MaxWalkSpeed : 0.0f;
				const bool bMiniShockwave = MiniBoss->TryUseBossAbility(ESRBossAbility::Shockwave, true);
				const bool bMiniDeploy = MiniBoss->TryUseBossAbility(ESRBossAbility::DeployDrones, true);
				const bool bMiniAcid = MiniBoss->TryUseBossAbility(ESRBossAbility::AcidPool, true);
				const bool bAcidCue = MiniBoss->IsBossAcidWarningActive()
					&& MiniBoss->GetBossAcidWarningRemaining() > 0.0f
					&& MiniBoss->GetActiveBossAbility() == ESRBossAbility::AcidPool;
				FString HudAcidLabel;
				float HudAcidFraction = 0.0f;
				const bool bHudAcidCue = ASRHUD::GetActiveAcidWarning(MemoryWorld, HudAcidLabel, HudAcidFraction);
				Check(bHudAcidCue && HudAcidLabel.Contains(TEXT("ACID POOL INCOMING"))
					&& HudAcidFraction > 0.0f && HudAcidFraction <= 1.0f,
					TEXT("Acid Pool warning cue shows on the HUD"),
					FString::Printf(TEXT("label=\"%s\" fraction=%.2f remaining=%.2f s"),
						*HudAcidLabel, HudAcidFraction, MiniBoss->GetBossAcidWarningRemaining()));

				// The bright L_CoverTest floor must not wash out the warning text or timer bar,
				// and the timer bar must stay clear of the label on every supported resolution.
				{
					UFont* HudFont = GEngine ? GEngine->GetMediumFont() : nullptr;
					int32 RawLabelHeight = 0;
					int32 RawLabelWidth = 0;
					if (HudFont && !HudAcidLabel.IsEmpty())
					{
						HudFont->GetStringHeightAndWidth(HudAcidLabel, RawLabelHeight, RawLabelWidth);
					}
					const float LabelScale = 1.35f;
					const float LabelWidth = RawLabelWidth * LabelScale;
					const float LabelHeight = RawLabelHeight * LabelScale;
					const FLinearColor BrightFloor(1.0f, 1.0f, 1.0f, 1.0f);
					auto Luminance = [](const FLinearColor& Colour)
					{
						return 0.2126f * Colour.R + 0.7152f * Colour.G + 0.0722f * Colour.B;
					};
					auto CompositeOver = [](const FLinearColor& Foreground, const FLinearColor& Background)
					{
						const float Alpha = FMath::Clamp(Foreground.A, 0.0f, 1.0f);
						return FLinearColor(
							Foreground.R * Alpha + Background.R * (1.0f - Alpha),
							Foreground.G * Alpha + Background.G * (1.0f - Alpha),
							Foreground.B * Alpha + Background.B * (1.0f - Alpha),
							1.0f);
					};
					auto ContrastRatio = [&Luminance, &CompositeOver](const FLinearColor& Foreground, const FLinearColor& Background)
					{
						const float ForegroundLuminance = Luminance(CompositeOver(Foreground, Background));
						const float BackgroundLuminance = Luminance(Background);
						return (FMath::Max(ForegroundLuminance, BackgroundLuminance) + 0.05f)
							/ (FMath::Min(ForegroundLuminance, BackgroundLuminance) + 0.05f);
					};
					const FString MapName = MemoryWorld ? UWorld::RemovePIEPrefix(MemoryWorld->GetMapName()) : FString();
					bool bLayoutOk = MapName == TEXT("L_CoverTest") && HudFont && RawLabelWidth > 0 && RawLabelHeight > 0;
					float MinGap = 1000.0f;
					float MinLabelContrast = 100.0f;
					float MinBarContrast = 100.0f;
					float MaxBackedLuminance = 0.0f;
					const float TestResolutions[][2] = { {1280.0f, 720.0f}, {1600.0f, 900.0f}, {1920.0f, 1080.0f} };
					for (const auto& Resolution : TestResolutions)
					{
						const FSRWarningHudLayout Layout = ASRHUD::GetAcidWarningLayout(
							Resolution[0], Resolution[1], LabelWidth, LabelHeight, 0.8f);
						const float Gap = Layout.BarY - (Layout.LabelY + Layout.LabelHeight);
						const bool bLabelInside = Layout.LabelX >= Layout.BackingX && Layout.LabelY >= Layout.BackingY
							&& Layout.LabelX + Layout.LabelWidth <= Layout.BackingX + Layout.BackingWidth
							&& Layout.LabelY + Layout.LabelHeight <= Layout.BackingY + Layout.BackingHeight;
						const bool bBarInside = Layout.BarX >= Layout.BackingX && Layout.BarY >= Layout.BackingY
							&& Layout.BarX + Layout.BarWidth <= Layout.BackingX + Layout.BackingWidth
							&& Layout.BarY + Layout.BarHeight <= Layout.BackingY + Layout.BackingHeight;
						const FLinearColor BackedFloor = CompositeOver(Layout.BackingColour, BrightFloor);
						const float BackedLuminance = Luminance(BackedFloor);
						const float LabelContrast = ContrastRatio(Layout.LabelColour, BackedFloor);
						const float BarContrast = ContrastRatio(Layout.BarColour, BackedFloor);
						MinGap = FMath::Min(MinGap, Gap);
						MinLabelContrast = FMath::Min(MinLabelContrast, LabelContrast);
						MinBarContrast = FMath::Min(MinBarContrast, BarContrast);
						MaxBackedLuminance = FMath::Max(MaxBackedLuminance, BackedLuminance);
						bLayoutOk = bLayoutOk && Gap >= 8.0f && bLabelInside && bBarInside
							&& BackedLuminance <= 0.5f && LabelContrast >= 1.5f && BarContrast >= 1.5f;
					}
					Check(bLayoutOk,
						TEXT("Acid Pool HUD warning label and timer bar do not overlap and stay readable on L_CoverTest"),
						FString::Printf(TEXT("map=%s label=%.0fx%.0f gap=%.1f px backedLum=%.2f contrast label=%.2f bar=%.2f"),
							*MapName, LabelWidth, LabelHeight, MinGap, MaxBackedLuminance, MinLabelContrast, MinBarContrast));
				}

				const FVector AcidCueLocation = MiniBoss->GetBossAcidWarningCueLocation();
				const float AcidCueRadius = MiniBoss->GetBossAcidWarningCueRadius();
				const bool bAcidWorldCue = MiniBoss->IsBossAcidWarningCueVisible()
					&& FVector::Dist2D(AcidCueLocation, MiniBoss->GetBossAcidTargetLocation()) <= 5.0f
					&& FMath::IsNearlyEqual(AcidCueRadius, MiniBoss->GetBossAcidRadius(), 1.0f);
				const float MarineHealthBefore = MemoryMarine->GetHealth();
				const bool bAcidResolved = MiniBoss->CompleteBossAcidWarning();
				const float MarineHealthAfter = MemoryMarine->GetHealth();
				const bool bAcidWorldCueCleared = !MiniBoss->IsBossAcidWarningCueVisible();
				Check(bMiniAcid && !bMiniShockwave && !bMiniDeploy && bAcidCue && bAcidResolved
					&& MarineHealthAfter < MarineHealthBefore - 0.5f
					&& MiniBoss->GetLastBossAbility() == ESRBossAbility::AcidPool,
					TEXT("MiniBoss uses Acid Pool and cannot use Shockwave or DeployDrones"),
					FString::Printf(TEXT("acid=%d shockwave=%d deploy=%d warning=%d resolved=%d health %.1f -> %.1f"),
						bMiniAcid ? 1 : 0, bMiniShockwave ? 1 : 0, bMiniDeploy ? 1 : 0,
						bAcidCue ? 1 : 0, bAcidResolved ? 1 : 0, MarineHealthBefore, MarineHealthAfter));
				Check(bAcidWorldCue && bAcidWorldCueCleared,
					TEXT("Acid Pool warning shows the danger area in the world"),
					FString::Printf(TEXT("visible=%d cleared=%d cue=(%.0f,%.0f,%.0f) target=(%.0f,%.0f,%.0f) radius=%.0f"),
						bAcidWorldCue ? 1 : 0, bAcidWorldCueCleared ? 1 : 0,
						AcidCueLocation.X, AcidCueLocation.Y, AcidCueLocation.Z,
						MiniBoss->GetBossAcidTargetLocation().X, MiniBoss->GetBossAcidTargetLocation().Y,
						MiniBoss->GetBossAcidTargetLocation().Z, AcidCueRadius));

				const ESRBossAbility MiniAfterAcid = ASREnemyCharacter::SelectBossAbility(
					ESREnemyArchetype::AlienMiniBoss, ESRBossPhase::Phase1, ESRBossAbility::AcidPool,
					220.0f, ESRBossFightTactic::None, 0.0f);
				const bool bMiniVolley = MiniBoss->TryUseBossAbility(ESRBossAbility::Volley, true);
				const bool bMiniVolleyUsed = bMiniVolley && MiniBoss->GetLastBossAbility() == ESRBossAbility::Volley;
				const ESRBossAbility MiniAfterVolley = ASREnemyCharacter::SelectBossAbility(
					ESREnemyArchetype::AlienMiniBoss, ESRBossPhase::Phase1, MiniBoss->GetLastBossAbility(),
					220.0f, ESRBossFightTactic::None, 0.0f);
				Check(MiniAfterAcid == ESRBossAbility::Volley && bMiniVolleyUsed
					&& MiniAfterVolley == ESRBossAbility::AcidPool,
					TEXT("MiniBoss alternates Acid Pool and Volley"),
					FString::Printf(TEXT("after acid=%s, volley used=%d, after volley=%s"),
						*UEnum::GetValueAsString(MiniAfterAcid), bMiniVolleyUsed ? 1 : 0,
						*UEnum::GetValueAsString(MiniAfterVolley)));

				const bool bBossP1Acid = Boss2->TryUseBossAbility(ESRBossAbility::AcidPool, true);
				const float Boss2MaxHealth = Boss2->GetMaxHealth();
				const float Boss2ArmorFactor = FMath::Max(0.05f, 1.0f - Boss2->GetArmorDamageResistance());
				Boss2->TakeDamage((Boss2MaxHealth * 0.40f) / Boss2ArmorFactor, FDamageEvent(), nullptr, nullptr);
				const bool bBossP2Acid = Boss2->TryUseBossAbility(ESRBossAbility::AcidPool, true);
				const bool bBossP2Deploy = Boss2->TryUseBossAbility(ESRBossAbility::DeployDrones, true);
				const bool bBossP2Shockwave = Boss2->TryUseBossAbility(ESRBossAbility::Shockwave, true);
				Check(!bBossP1Acid && Boss2->GetBossPhase() == ESRBossPhase::Phase2 && bBossP2Shockwave && !bBossP2Acid && bBossP2Deploy,
					TEXT("Boss uses Shockwave and DeployDrones and cannot use Acid Pool"),
					FString::Printf(TEXT("P1 acid=%d P2 shockwave=%d acid=%d deploy=%d"),
						bBossP1Acid ? 1 : 0, bBossP2Shockwave ? 1 : 0, bBossP2Acid ? 1 : 0, bBossP2Deploy ? 1 : 0));

				const float KillArmorFactor = FMath::Max(0.05f, 1.0f - MiniBoss->GetArmorDamageResistance());
				MiniBoss->TakeDamage((MiniBoss->GetMaxHealth() + 1000.0f) / KillArmorFactor, FDamageEvent(), nullptr, MemoryMarine);
				const FString MemoryPlayerId = FSRBossMemoryStore::GetPlayerId(MemoryMarine);
				const FSRBossFightMemory SavedMemory = FSRBossMemoryStore::Get().GetMemory(ESREnemyArchetype::AlienMiniBoss, MemoryPlayerId);
				FSRBossMemoryStore::Get().ReloadForTest();
				const FSRBossFightMemory ReloadedMemory = FSRBossMemoryStore::Get().GetMemory(ESREnemyArchetype::AlienMiniBoss, MemoryPlayerId);
				ASREnemyCharacter* MiniBoss2 = MemoryWorld->SpawnActor<ASREnemyCharacter>(ASREnemyCharacter::StaticClass(),
					FVector(-1600.0f, 1500.0f, 120.0f), FRotator::ZeroRotator, MemorySpawnParams);
				bool bAdapted = false;
				FString AdaptDetail = TEXT("no second MiniBoss");
				if (MiniBoss2)
				{
					MiniBoss2->SetEnemyArchetype(ESREnemyArchetype::AlienMiniBoss);
					if (USRUtilityBrainComponent* Brain = MiniBoss2->GetUtilityBrain())
					{
						Brain->bAutoEvaluate = false;
						Brain->bAutoFindPlayerMarines = false;
					}
					MiniBoss2->SetCombatTarget(MemoryMarine);
					const float AdaptedDamage = MiniBoss2->GetAttackDamage();
					const float AdaptedSpeed = MiniBoss2->GetCharacterMovement() ? MiniBoss2->GetCharacterMovement()->MaxWalkSpeed : 0.0f;
					bAdapted = MiniBoss2->GetBossMemoryDefeats() == 1
						&& MiniBoss2->GetBossPreferredTactic() == ESRBossFightTactic::CloseAssault
						&& MiniBoss2->GetBossAdaptationCooldownScale() < 0.999f
						&& MiniBoss2->GetBossAdaptationDamageScale() > 1.001f
						&& MiniBoss2->GetBossAdaptationAccuracyScale() < 0.999f
						&& MiniBoss2->GetBossAdaptationMoveSpeedScale() > 1.001f
						&& AdaptedDamage > BaseMiniDamage + 0.01f && AdaptedSpeed > BaseMiniSpeed + 0.1f;
					AdaptDetail = FString::Printf(TEXT("defeats=%d tactic=%s damage %.1f->%.1f speed %.0f->%.0f %s"),
						MiniBoss2->GetBossMemoryDefeats(), *UEnum::GetValueAsString(MiniBoss2->GetBossPreferredTactic()),
						BaseMiniDamage, AdaptedDamage, BaseMiniSpeed, AdaptedSpeed, *MiniBoss2->GetBossAdaptationSummary());
					MiniBoss2->Destroy();
				}
				Check(SavedMemory.Defeats == 1 && SavedMemory.LastTactic == ESRBossFightTactic::CloseAssault
					&& ReloadedMemory.Defeats == 1 && ReloadedMemory.LastTactic == ESRBossFightTactic::CloseAssault
					&& ReloadedMemory.GetCloseThreatFraction() > 0.99f && bAdapted,
					TEXT("MiniBoss remembers close-range defeat, saves it, and the next MiniBoss adapts"),
					FString::Printf(TEXT("saved defeats=%d tactic=%s, reloaded defeats=%d close=%.2f, %s"),
						SavedMemory.Defeats, *UEnum::GetValueAsString(SavedMemory.LastTactic),
						ReloadedMemory.Defeats, ReloadedMemory.GetCloseThreatFraction(), *AdaptDetail));
			}
			if (MiniBoss) { MiniBoss->Destroy(); }
			if (Boss2) { Boss2->Destroy(); }
			if (MemoryMarine) { MemoryMarine->Destroy(); }
			if (MemoryWorld)
			{
				for (TActorIterator<ASREnemyCharacter> It(MemoryWorld); It; ++It)
				{
					if (!BeforeMemoryEnemies.Contains(*It))
					{
						It->Destroy();
					}
				}
			}
			FSRBossMemoryStore::Get().ResetForTest();
		}

		// Boss memory keeps close, far, cover and defeat stats separate for each player, and a
		// boss adapts to the player it is currently fighting rather than to a blended team total.
		{
			FSRBossMemoryStore::Get().ResetForTest();
			UWorld* CoopMemoryWorld = GetWorld();
			TSet<ASREnemyCharacter*> BeforeCoopMemoryEnemies;
			if (CoopMemoryWorld)
			{
				for (TActorIterator<ASREnemyCharacter> It(CoopMemoryWorld); It; ++It)
				{
					BeforeCoopMemoryEnemies.Add(*It);
				}
			}
			FActorSpawnParameters CoopMemorySpawnParams;
			CoopMemorySpawnParams.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
			ASRMarineCharacter* CloseMarine = CoopMemoryWorld ? CoopMemoryWorld->SpawnActor<ASRMarineCharacter>(
				ASRMarineCharacter::StaticClass(), FVector(-1000.0f, 1000.0f, 120.0f), FRotator::ZeroRotator, CoopMemorySpawnParams) : nullptr;
			ASRMarineCharacter* FarMarine = CoopMemoryWorld ? CoopMemoryWorld->SpawnActor<ASRMarineCharacter>(
				ASRMarineCharacter::StaticClass(), FVector(-1000.0f, 3100.0f, 120.0f), FRotator::ZeroRotator, CoopMemorySpawnParams) : nullptr;
			ASREnemyCharacter* CoopBoss = CoopMemoryWorld ? CoopMemoryWorld->SpawnActor<ASREnemyCharacter>(
				ASREnemyCharacter::StaticClass(), FVector(-1000.0f, 1500.0f, 120.0f), FRotator::ZeroRotator, CoopMemorySpawnParams) : nullptr;
			ASREnemyCharacter* NextCoopBoss = nullptr;
			if (CoopMemoryWorld && CloseMarine && FarMarine && CoopBoss)
			{
				CoopBoss->SetEnemyArchetype(ESREnemyArchetype::AlienMiniBoss);
				CoopBoss->ApplyDifficultyMode(ESRDifficultyMode::Medium);
				CoopBoss->ApplyCoopScaling(2);
				CoopBoss->SetCombatTarget(CloseMarine);
				if (USRUtilityBrainComponent* Brain = CoopBoss->GetUtilityBrain())
				{
					Brain->bAutoEvaluate = false;
					Brain->bAutoFindPlayerMarines = false;
				}
				const float CoopArmorFactor = FMath::Max(0.05f, 1.0f - CoopBoss->GetArmorDamageResistance());
				CoopBoss->TakeDamage((CoopBoss->GetMaxHealth() * 0.40f) / CoopArmorFactor, FDamageEvent(), nullptr, CloseMarine);
				CoopBoss->TakeDamage((CoopBoss->GetHealth() + 10.0f) / CoopArmorFactor, FDamageEvent(), nullptr, FarMarine);
				const FString ClosePlayerId = FSRBossMemoryStore::GetPlayerId(CloseMarine);
				const FString FarPlayerId = FSRBossMemoryStore::GetPlayerId(FarMarine);
				const FSRBossFightMemory CloseSaved = FSRBossMemoryStore::Get().GetMemory(ESREnemyArchetype::AlienMiniBoss, ClosePlayerId);
				const FSRBossFightMemory FarSaved = FSRBossMemoryStore::Get().GetMemory(ESREnemyArchetype::AlienMiniBoss, FarPlayerId);
				FSRBossMemoryStore::Get().ReloadForTest();
				const FSRBossFightMemory CloseReloaded = FSRBossMemoryStore::Get().GetMemory(ESREnemyArchetype::AlienMiniBoss, ClosePlayerId);
				const FSRBossFightMemory FarReloaded = FSRBossMemoryStore::Get().GetMemory(ESREnemyArchetype::AlienMiniBoss, FarPlayerId);
				const int32 CoopPlayerRecords = FSRBossMemoryStore::Get().GetPlayerIds(ESREnemyArchetype::AlienMiniBoss).Num();
				Check(ClosePlayerId != FarPlayerId && CoopPlayerRecords == 2
					&& CloseSaved.Defeats == 1 && CloseSaved.GetCloseThreatFraction() > 0.99f && CloseSaved.GetFarThreatFraction() < 0.01f
					&& FarSaved.Defeats == 1 && FarSaved.GetFarThreatFraction() > 0.99f && FarSaved.GetCloseThreatFraction() < 0.01f
					&& CloseReloaded.Defeats == 1 && CloseReloaded.GetCloseThreatFraction() > 0.99f
					&& FarReloaded.Defeats == 1 && FarReloaded.GetFarThreatFraction() > 0.99f
					&& CloseReloaded.LastPlayerCount == 2 && FarReloaded.LastPlayerCount == 2,
					TEXT("Boss memory saves and reloads separate close/far/cover and defeat stats per player"),
					FString::Printf(TEXT("players=%d close close=%.2f far=%.2f defeats=%d, far close=%.2f far=%.2f defeats=%d"),
						CoopPlayerRecords, CloseReloaded.GetCloseThreatFraction(), CloseReloaded.GetFarThreatFraction(), CloseReloaded.Defeats,
						FarReloaded.GetCloseThreatFraction(), FarReloaded.GetFarThreatFraction(), FarReloaded.Defeats));

				NextCoopBoss = CoopMemoryWorld->SpawnActor<ASREnemyCharacter>(ASREnemyCharacter::StaticClass(),
					FVector(-1600.0f, 1500.0f, 120.0f), FRotator::ZeroRotator, CoopMemorySpawnParams);
				if (NextCoopBoss)
				{
					NextCoopBoss->SetEnemyArchetype(ESREnemyArchetype::AlienMiniBoss);
					NextCoopBoss->ApplyDifficultyMode(ESRDifficultyMode::Medium);
					NextCoopBoss->ApplyCoopScaling(1);
					if (USRUtilityBrainComponent* Brain = NextCoopBoss->GetUtilityBrain())
					{
						Brain->bAutoEvaluate = false;
						Brain->bAutoFindPlayerMarines = false;
					}
					NextCoopBoss->SetCombatTarget(CloseMarine);
					const ESRBossFightTactic CloseTactic = NextCoopBoss->GetBossPreferredTactic();
					const float CloseDamageScale = NextCoopBoss->GetBossAdaptationDamageScale();
					const float CloseAccuracyScale = NextCoopBoss->GetBossAdaptationAccuracyScale();
					const float CloseSpeedScale = NextCoopBoss->GetBossAdaptationMoveSpeedScale();
					const FString CloseAdaptedId = NextCoopBoss->GetBossAdaptedPlayerId();
					NextCoopBoss->SetCombatTarget(FarMarine);
					const ESRBossFightTactic FarTactic = NextCoopBoss->GetBossPreferredTactic();
					const float FarDamageScale = NextCoopBoss->GetBossAdaptationDamageScale();
					const float FarAccuracyScale = NextCoopBoss->GetBossAdaptationAccuracyScale();
					const float FarSpeedScale = NextCoopBoss->GetBossAdaptationMoveSpeedScale();
					const FString FarAdaptedId = NextCoopBoss->GetBossAdaptedPlayerId();
					Check(CloseAdaptedId == ClosePlayerId && FarAdaptedId == FarPlayerId
						&& CloseTactic == ESRBossFightTactic::CloseAssault && FarTactic == ESRBossFightTactic::RangedFire
						&& CloseDamageScale > FarDamageScale + 0.05f && CloseSpeedScale > FarSpeedScale + 0.05f
						&& FarAccuracyScale < CloseAccuracyScale - 0.05f,
						TEXT("Boss adaptation switches to the memory of the player it is fighting"),
						FString::Printf(TEXT("close tactic=%s dmg=%.3f spd=%.3f acc=%.3f, far tactic=%s dmg=%.3f spd=%.3f acc=%.3f"),
							*UEnum::GetValueAsString(CloseTactic), CloseDamageScale, CloseSpeedScale, CloseAccuracyScale,
							*UEnum::GetValueAsString(FarTactic), FarDamageScale, FarSpeedScale, FarAccuracyScale));
				}
			}
			if (CoopBoss) { CoopBoss->Destroy(); }
			if (NextCoopBoss) { NextCoopBoss->Destroy(); }
			if (CloseMarine) { CloseMarine->Destroy(); }
			if (FarMarine) { FarMarine->Destroy(); }
			if (CoopMemoryWorld)
			{
				for (TActorIterator<ASREnemyCharacter> It(CoopMemoryWorld); It; ++It)
				{
					if (!BeforeCoopMemoryEnemies.Contains(*It))
					{
						It->Destroy();
					}
				}
			}
			FSRBossMemoryStore::Get().ResetForTest();
		}

		// Two co-op players can share the same default display name. Their player state ids
		// keep their boss memory records separate.
		{
			FSRBossMemoryStore::Get().ResetForTest();
			UWorld* DupWorld = GetWorld();
			FActorSpawnParameters DupSpawnParams;
			DupSpawnParams.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
			ASRPlayerState* FirstState = DupWorld ? DupWorld->SpawnActor<ASRPlayerState>(ASRPlayerState::StaticClass(),
				FVector::ZeroVector, FRotator::ZeroRotator, DupSpawnParams) : nullptr;
			ASRPlayerState* SecondState = DupWorld ? DupWorld->SpawnActor<ASRPlayerState>(ASRPlayerState::StaticClass(),
				FVector::ZeroVector, FRotator::ZeroRotator, DupSpawnParams) : nullptr;
			if (FirstState && SecondState)
			{
				FirstState->SetPlayerName(TEXT("Player"));
				SecondState->SetPlayerName(TEXT("Player"));
				FirstState->SetPlayerId(101);
				SecondState->SetPlayerId(102);
				const FString FirstPlayerId = FSRBossMemoryStore::GetPlayerId(FirstState, TEXT("First"));
				const FString SecondPlayerId = FSRBossMemoryStore::GetPlayerId(SecondState, TEXT("Second"));
				FSRBossMemoryStore::Get().RecordDefeat(ESREnemyArchetype::AlienMiniBoss, FirstPlayerId, 2,
					10.0f, 500.0f, 100.0f, 100.0f, 0.0f, 0.0f);
				FSRBossMemoryStore::Get().RecordDefeat(ESREnemyArchetype::AlienMiniBoss, SecondPlayerId, 2,
					10.0f, 2500.0f, 100.0f, 0.0f, 100.0f, 0.0f);
				const FSRBossFightMemory FirstMemory = FSRBossMemoryStore::Get().GetMemory(
					ESREnemyArchetype::AlienMiniBoss, FirstPlayerId);
				const FSRBossFightMemory SecondMemory = FSRBossMemoryStore::Get().GetMemory(
					ESREnemyArchetype::AlienMiniBoss, SecondPlayerId);
				const int32 DuplicateNameRecords = FSRBossMemoryStore::Get().GetPlayerIds(ESREnemyArchetype::AlienMiniBoss).Num();
				Check(FirstState->GetPlayerName() == SecondState->GetPlayerName()
					&& !FirstPlayerId.IsEmpty() && !SecondPlayerId.IsEmpty() && FirstPlayerId != SecondPlayerId
					&& DuplicateNameRecords == 2
					&& FirstMemory.Defeats == 1 && FirstMemory.GetCloseThreatFraction() > 0.99f
					&& SecondMemory.Defeats == 1 && SecondMemory.GetFarThreatFraction() > 0.99f,
					TEXT("Boss memory keeps separate records for co-op players with the same display name"),
					FString::Printf(TEXT("name=%s ids=%s/%s records=%d close=%.2f far=%.2f"),
						*FirstState->GetPlayerName(), *FirstPlayerId, *SecondPlayerId, DuplicateNameRecords,
						FirstMemory.GetCloseThreatFraction(), SecondMemory.GetFarThreatFraction()));
			}
			else
			{
				Check(false, TEXT("Boss memory keeps separate records for co-op players with the same display name"),
					FString::Printf(TEXT("first=%s second=%s"), FirstState ? TEXT("yes") : TEXT("no"), SecondState ? TEXT("yes") : TEXT("no")));
			}
			if (FirstState) { FirstState->Destroy(); }
			if (SecondState) { SecondState->Destroy(); }
			FSRBossMemoryStore::Get().ResetForTest();
		}

		// A valid unique net id is the preferred boss memory key, even when both players
		// share a display name and player number.
		{
			FSRBossMemoryStore::Get().ResetForTest();
			UWorld* UniqueWorld = GetWorld();
			FActorSpawnParameters UniqueSpawnParams;
			UniqueSpawnParams.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
			ASRPlayerState* FirstState = UniqueWorld ? UniqueWorld->SpawnActor<ASRPlayerState>(ASRPlayerState::StaticClass(),
				FVector::ZeroVector, FRotator::ZeroRotator, UniqueSpawnParams) : nullptr;
			ASRPlayerState* SecondState = UniqueWorld ? UniqueWorld->SpawnActor<ASRPlayerState>(ASRPlayerState::StaticClass(),
				FVector::ZeroVector, FRotator::ZeroRotator, UniqueSpawnParams) : nullptr;
			if (FirstState && SecondState)
			{
				FirstState->SetPlayerName(TEXT("Player"));
				SecondState->SetPlayerName(TEXT("Player"));
				const FUniqueNetIdPtr FirstNetId = MakeShared<FTestUniqueNetId>(TEXT("UniquePlayerA"));
				const FUniqueNetIdPtr SecondNetId = MakeShared<FTestUniqueNetId>(TEXT("UniquePlayerB"));
				FirstState->SetUniqueId(FUniqueNetIdRepl(FirstNetId));
				SecondState->SetUniqueId(FUniqueNetIdRepl(SecondNetId));
				const FString FirstPlayerId = FSRBossMemoryStore::GetPlayerId(FirstState, TEXT("First"));
				const FString SecondPlayerId = FSRBossMemoryStore::GetPlayerId(SecondState, TEXT("Second"));
				FSRBossMemoryStore::Get().RecordDefeat(ESREnemyArchetype::AlienMiniBoss, FirstPlayerId, 2,
					10.0f, 500.0f, 100.0f, 100.0f, 0.0f, 0.0f);
				FSRBossMemoryStore::Get().RecordDefeat(ESREnemyArchetype::AlienMiniBoss, SecondPlayerId, 2,
					10.0f, 2500.0f, 100.0f, 0.0f, 100.0f, 0.0f);
				const int32 UniquePlayerRecords = FSRBossMemoryStore::Get().GetPlayerIds(ESREnemyArchetype::AlienMiniBoss).Num();
				Check(FirstPlayerId != SecondPlayerId && FirstPlayerId.StartsWith(TEXT("Id:"))
					&& SecondPlayerId.StartsWith(TEXT("Id:"))
					&& FirstPlayerId.Contains(TEXT("UniquePlayerA")) && SecondPlayerId.Contains(TEXT("UniquePlayerB"))
					&& UniquePlayerRecords == 2,
					TEXT("Boss memory uses unique net ids as player keys"),
					FString::Printf(TEXT("ids=%s/%s records=%d"), *FirstPlayerId, *SecondPlayerId, UniquePlayerRecords));
			}
			else
			{
				Check(false, TEXT("Boss memory uses unique net ids as player keys"),
					FString::Printf(TEXT("first=%s second=%s"), FirstState ? TEXT("yes") : TEXT("no"), SecondState ? TEXT("yes") : TEXT("no")));
			}
			if (FirstState) { FirstState->Destroy(); }
			if (SecondState) { SecondState->Destroy(); }
			FSRBossMemoryStore::Get().ResetForTest();
		}

		// V2 account ids are valid unique ids too. Two co-op players with the same display
		// name and player number still get separate boss memory records.
		{
			FSRBossMemoryStore::Get().ResetForTest();
			UWorld* V2World = GetWorld();
			FActorSpawnParameters V2SpawnParams;
			V2SpawnParams.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
			ASRPlayerState* FirstState = V2World ? V2World->SpawnActor<ASRPlayerState>(ASRPlayerState::StaticClass(),
				FVector::ZeroVector, FRotator::ZeroRotator, V2SpawnParams) : nullptr;
			ASRPlayerState* SecondState = V2World ? V2World->SpawnActor<ASRPlayerState>(ASRPlayerState::StaticClass(),
				FVector::ZeroVector, FRotator::ZeroRotator, V2SpawnParams) : nullptr;
			if (FirstState && SecondState)
			{
				FTestAccountIdRegistry V2Registry;
				UE::Online::FOnlineIdRegistryRegistry::Get().RegisterAccountIdRegistry(
					UE::Online::EOnlineServices::GameDefined_0, &V2Registry);
				const UE::Online::FAccountId FirstAccount = V2Registry.AddAccount(TEXT("V2PlayerA"));
				const UE::Online::FAccountId SecondAccount = V2Registry.AddAccount(TEXT("V2PlayerB"));
				FUniqueNetIdRepl FirstUniqueId;
				FUniqueNetIdRepl SecondUniqueId;
				FirstUniqueId.SetAccountId(FirstAccount);
				SecondUniqueId.SetAccountId(SecondAccount);
				FirstState->SetPlayerName(TEXT("Player"));
				SecondState->SetPlayerName(TEXT("Player"));
				FirstState->SetUniqueId(FirstUniqueId);
				SecondState->SetUniqueId(SecondUniqueId);
				const FString FirstPlayerId = FSRBossMemoryStore::GetPlayerId(FirstState, TEXT("First"));
				const FString SecondPlayerId = FSRBossMemoryStore::GetPlayerId(SecondState, TEXT("Second"));
				UE::Online::FOnlineIdRegistryRegistry::Get().UnregisterAccountIdRegistry(
					UE::Online::EOnlineServices::GameDefined_0);
				FSRBossMemoryStore::Get().RecordDefeat(ESREnemyArchetype::AlienMiniBoss, FirstPlayerId, 2,
					10.0f, 500.0f, 100.0f, 100.0f, 0.0f, 0.0f);
				FSRBossMemoryStore::Get().RecordDefeat(ESREnemyArchetype::AlienMiniBoss, SecondPlayerId, 2,
					10.0f, 2500.0f, 100.0f, 0.0f, 100.0f, 0.0f);
				const int32 V2PlayerRecords = FSRBossMemoryStore::Get().GetPlayerIds(ESREnemyArchetype::AlienMiniBoss).Num();
				Check(FirstState->GetUniqueId().IsV2() && SecondState->GetUniqueId().IsV2()
					&& FirstPlayerId != SecondPlayerId
					&& FirstPlayerId.StartsWith(TEXT("IdV2:GameDefined_0:"))
					&& SecondPlayerId.StartsWith(TEXT("IdV2:GameDefined_0:"))
					&& FirstPlayerId.Contains(TEXT("V2PlayerA")) && SecondPlayerId.Contains(TEXT("V2PlayerB"))
					&& V2PlayerRecords == 2,
					TEXT("Boss memory uses V2 account ids as player keys"),
					FString::Printf(TEXT("ids=%s/%s records=%d"), *FirstPlayerId, *SecondPlayerId, V2PlayerRecords));
			}
			else
			{
				Check(false, TEXT("Boss memory uses V2 account ids as player keys"),
					FString::Printf(TEXT("first=%s second=%s"), FirstState ? TEXT("yes") : TEXT("no"), SecondState ? TEXT("yes") : TEXT("no")));
			}
			if (FirstState) { FirstState->Destroy(); }
			if (SecondState) { SecondState->Destroy(); }
			FSRBossMemoryStore::Get().ResetForTest();
		}

		// Saved files from before the player-key change kept records under the display name.
		// A missing unique-id record falls back to that record, and a new defeat keeps its stats.
		{
			FSRBossMemoryStore::Get().ResetForTest();
			UWorld* LegacyWorld = GetWorld();
			FActorSpawnParameters LegacySpawnParams;
			LegacySpawnParams.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
			ASRPlayerState* LegacyState = LegacyWorld ? LegacyWorld->SpawnActor<ASRPlayerState>(ASRPlayerState::StaticClass(),
				FVector::ZeroVector, FRotator::ZeroRotator, LegacySpawnParams) : nullptr;
			if (LegacyState)
			{
				LegacyState->SetPlayerName(TEXT("LegacyPlayer"));
				const FUniqueNetIdPtr LegacyNetId = MakeShared<FTestUniqueNetId>(TEXT("UniqueLegacy"));
				LegacyState->SetUniqueId(FUniqueNetIdRepl(LegacyNetId));
				const FString LegacyKey = FSRBossMemoryStore::GetLegacyPlayerId(LegacyState, TEXT("Fallback"));
				const FString NewKey = FSRBossMemoryStore::GetPlayerId(LegacyState, TEXT("Fallback"));
				FSRBossMemoryStore::Get().RecordDefeat(ESREnemyArchetype::AlienMiniBoss, LegacyKey, 2,
					10.0f, 500.0f, 100.0f, 100.0f, 0.0f, 0.0f);
				const FSRBossFightMemory FallbackMemory = FSRBossMemoryStore::Get().GetMemory(
					ESREnemyArchetype::AlienMiniBoss, NewKey, LegacyKey);
				const FSRBossFightMemory SavedMemory = FSRBossMemoryStore::Get().RecordDefeat(
					ESREnemyArchetype::AlienMiniBoss, NewKey, 2, 10.0f, 500.0f, 100.0f, 100.0f, 0.0f, 0.0f, LegacyKey);
				const FSRBossFightMemory PrimaryMemory = FSRBossMemoryStore::Get().GetMemory(
					ESREnemyArchetype::AlienMiniBoss, NewKey, LegacyKey);
				const FSRBossFightMemory OldMemory = FSRBossMemoryStore::Get().GetMemory(
					ESREnemyArchetype::AlienMiniBoss, LegacyKey);
				Check(NewKey.StartsWith(TEXT("Id:")) && LegacyKey == TEXT("LegacyPlayer")
					&& FallbackMemory.Defeats == 1 && FallbackMemory.GetCloseThreatFraction() > 0.99f
					&& SavedMemory.Defeats == 2 && SavedMemory.GetCloseThreatFraction() > 0.99f
					&& PrimaryMemory.Defeats == 2 && OldMemory.Defeats == 1,
					TEXT("Boss memory falls back to old name record and keeps it after a new defeat"),
					FString::Printf(TEXT("new=%s legacy=%s fallback=%d saved=%d primary=%d old=%d close=%.2f"),
						*NewKey, *LegacyKey, FallbackMemory.Defeats, SavedMemory.Defeats,
						PrimaryMemory.Defeats, OldMemory.Defeats, PrimaryMemory.GetCloseThreatFraction()));
			}
			else
			{
				Check(false, TEXT("Boss memory falls back to old name record and keeps it after a new defeat"), TEXT("no player state"));
			}
			if (LegacyState) { LegacyState->Destroy(); }
			FSRBossMemoryStore::Get().ResetForTest();
		}

		// A far-range boss defeat adapts accuracy and cooldown, and a defeat from cover gives a
		// larger attack radius. These are separate from the close-range memory check above.
		{
			FSRBossMemoryStore::Get().ResetForTest();
			UWorld* RangeCoverWorld = GetWorld();
			FActorSpawnParameters RangeCoverSpawnParams;
			RangeCoverSpawnParams.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
			auto ConfigureMemoryBoss = [](ASREnemyCharacter* Boss, ASRMarineCharacter* Target)
			{
				if (!Boss)
				{
					return;
				}
				Boss->SetEnemyArchetype(ESREnemyArchetype::AlienMiniBoss);
				Boss->ApplyDifficultyMode(ESRDifficultyMode::Medium);
				Boss->ApplyCoopScaling(1);
				Boss->SetCombatTarget(Target);
				if (USRUtilityBrainComponent* Brain = Boss->GetUtilityBrain())
				{
					Brain->bAutoEvaluate = false;
					Brain->bAutoFindPlayerMarines = false;
				}
			};
			ASRMarineCharacter* FarRangeMarine = RangeCoverWorld ? RangeCoverWorld->SpawnActor<ASRMarineCharacter>(
				ASRMarineCharacter::StaticClass(), FVector(-1000.0f, 3300.0f, 120.0f), FRotator::ZeroRotator, RangeCoverSpawnParams) : nullptr;
			ASREnemyCharacter* FarRangeBoss = RangeCoverWorld ? RangeCoverWorld->SpawnActor<ASREnemyCharacter>(
				ASREnemyCharacter::StaticClass(), FVector(-1000.0f, 1500.0f, 120.0f), FRotator::ZeroRotator, RangeCoverSpawnParams) : nullptr;
			ASRMarineCharacter* CoverMarine = RangeCoverWorld ? RangeCoverWorld->SpawnActor<ASRMarineCharacter>(
				ASRMarineCharacter::StaticClass(), FVector(-1880.0f, 1300.0f, 120.0f), FRotator::ZeroRotator, RangeCoverSpawnParams) : nullptr;
			ASRCoverActor* MemoryCover = RangeCoverWorld ? RangeCoverWorld->SpawnActor<ASRCoverActor>(
				ASRCoverActor::StaticClass(), FVector(-2000.0f, 1300.0f, 0.0f), FRotator::ZeroRotator, RangeCoverSpawnParams) : nullptr;
			if (MemoryCover)
			{
				MemoryCover->CoverHeight = 160.0f;
				MemoryCover->CoverHalfWidth = 200.0f;
				MemoryCover->CoverDepth = 60.0f;
				MemoryCover->RebuildCoverMesh();
			}
			ASREnemyCharacter* CoverBoss = RangeCoverWorld ? RangeCoverWorld->SpawnActor<ASREnemyCharacter>(
				ASREnemyCharacter::StaticClass(), FVector(-800.0f, 1300.0f, 120.0f), FRotator::ZeroRotator, RangeCoverSpawnParams) : nullptr;
			ASREnemyCharacter* FarAdaptedBoss = nullptr;
			ASREnemyCharacter* CoverAdaptedBoss = nullptr;
			if (RangeCoverWorld && FarRangeMarine && FarRangeBoss && CoverMarine && MemoryCover && CoverBoss)
			{
				ConfigureMemoryBoss(FarRangeBoss, FarRangeMarine);
				const float BaseAimError = FarRangeBoss->GetAimErrorDegrees();
				const float FarArmorFactor = FMath::Max(0.05f, 1.0f - FarRangeBoss->GetArmorDamageResistance());
				FarRangeBoss->TakeDamage((FarRangeBoss->GetMaxHealth() + 1000.0f) / FarArmorFactor, FDamageEvent(), nullptr, FarRangeMarine);

				ConfigureMemoryBoss(CoverBoss, CoverMarine);
				USRCoverComponent* CoverComp = CoverMarine->GetCoverComponent();
				const bool bEnteredCover = CoverComp && CoverComp->TryEnterCover(FVector(-1.0f, 0.0f, 0.0f)) && CoverMarine->IsInCover();
				if (bEnteredCover)
				{
					const float CoverArmorFactor = FMath::Max(0.05f, 1.0f - CoverBoss->GetArmorDamageResistance());
					CoverBoss->TakeDamage((CoverBoss->GetMaxHealth() + 1000.0f) / CoverArmorFactor, FDamageEvent(), nullptr, CoverMarine);
				}

				const FString FarRangePlayerId = FSRBossMemoryStore::GetPlayerId(FarRangeMarine);
				const FSRBossFightMemory FarRangeMemory = FSRBossMemoryStore::Get().GetMemory(ESREnemyArchetype::AlienMiniBoss, FarRangePlayerId);
				const FString CoverPlayerId = FSRBossMemoryStore::GetPlayerId(CoverMarine);
				const FSRBossFightMemory CoverMemory = FSRBossMemoryStore::Get().GetMemory(ESREnemyArchetype::AlienMiniBoss, CoverPlayerId);

				FarAdaptedBoss = RangeCoverWorld->SpawnActor<ASREnemyCharacter>(ASREnemyCharacter::StaticClass(),
					FVector(-1600.0f, 1500.0f, 120.0f), FRotator::ZeroRotator, RangeCoverSpawnParams);
				ConfigureMemoryBoss(FarAdaptedBoss, FarRangeMarine);
				float FarAdaptedAimError = -1.0f;
				float FarAdaptedCooldown = -1.0f;
				if (FarAdaptedBoss)
				{
					FarAdaptedAimError = FarAdaptedBoss->GetAimErrorDegrees();
					const float Now = RangeCoverWorld->GetTimeSeconds();
					if (FarAdaptedBoss->TryUseBossAbility(ESRBossAbility::Volley, true))
					{
						FarAdaptedCooldown = FarAdaptedBoss->GetBossNextAbilityTime() - Now;
					}
				}
				const float BaseMiniCooldown = ASREnemyCharacter::GetBossPhaseProfile(
					ESREnemyArchetype::AlienMiniBoss, ESRBossPhase::Phase1).AbilityCooldown;
				Check(FarRangeMemory.Defeats == 1 && FarRangeMemory.LastTactic == ESRBossFightTactic::RangedFire
					&& FarRangeMemory.GetFarThreatFraction() > 0.99f
					&& FarAdaptedBoss && FarAdaptedBoss->GetBossMemoryDefeats() == 1
					&& FarAdaptedBoss->GetBossPreferredTactic() == ESRBossFightTactic::RangedFire
					&& FarAdaptedAimError < BaseAimError - 0.1f
					&& FarAdaptedCooldown > 0.0f && FarAdaptedCooldown < BaseMiniCooldown - 0.1f,
					TEXT("Boss defeated from range lowers aim error and ability cooldown"),
					FString::Printf(TEXT("far=%.2f tactic=%s defeats=%d aim %.2f->%.2f deg cooldown %.2f->%.2f s"),
						FarRangeMemory.GetFarThreatFraction(), *UEnum::GetValueAsString(FarRangeMemory.LastTactic), FarRangeMemory.Defeats,
						BaseAimError, FarAdaptedAimError, BaseMiniCooldown, FarAdaptedCooldown));

				CoverAdaptedBoss = RangeCoverWorld->SpawnActor<ASREnemyCharacter>(ASREnemyCharacter::StaticClass(),
					FVector(-1600.0f, 1100.0f, 120.0f), FRotator::ZeroRotator, RangeCoverSpawnParams);
				ConfigureMemoryBoss(CoverAdaptedBoss, CoverMarine);
				float BaseAcidRadius = 0.0f;
				float CoverProbeDistance = 0.0f;
				float CoverHealthBefore = 0.0f;
				float CoverHealthAfter = 0.0f;
				bool bCoverAcidStarted = false;
				if (CoverAdaptedBoss && CoverMarine)
				{
					BaseAcidRadius = CoverAdaptedBoss->GetBossAcidRadius();
					CoverProbeDistance = BaseAcidRadius * 1.07f;
					bCoverAcidStarted = CoverAdaptedBoss->TryUseBossAbility(ESRBossAbility::AcidPool, true);
					CoverHealthBefore = CoverMarine->GetHealth();
					const FVector AcidCenter = CoverAdaptedBoss->GetBossAcidTargetLocation();
					CoverMarine->SetActorLocation(AcidCenter + FVector(CoverProbeDistance, 0.0f, 0.0f),
						false, nullptr, ETeleportType::TeleportPhysics);
					CoverAdaptedBoss->CompleteBossAcidWarning();
					CoverHealthAfter = CoverMarine->GetHealth();
				}
				Check(bEnteredCover && CoverMemory.Defeats == 1 && CoverMemory.LastTactic == ESRBossFightTactic::CoverFire
					&& CoverMemory.GetCoverThreatFraction() > 0.99f
					&& CoverAdaptedBoss && CoverAdaptedBoss->GetBossMemoryDefeats() == 1
					&& CoverAdaptedBoss->GetBossPreferredTactic() == ESRBossFightTactic::CoverFire
					&& CoverAdaptedBoss->GetBossAdaptationRadiusScale() > 1.07f
					&& bCoverAcidStarted && CoverProbeDistance > BaseAcidRadius
					&& CoverHealthAfter < CoverHealthBefore - 0.5f,
					TEXT("Boss defeated from cover enlarges Acid Pool radius beyond base"),
					FString::Printf(TEXT("inCover=%d cover=%.2f tactic=%s defeats=%d radius x%.3f base %.0f probe %.0f cm health %.1f->%.1f"),
						bEnteredCover ? 1 : 0, CoverMemory.GetCoverThreatFraction(), *UEnum::GetValueAsString(CoverMemory.LastTactic),
						CoverMemory.Defeats, CoverAdaptedBoss ? CoverAdaptedBoss->GetBossAdaptationRadiusScale() : -1.0f,
						BaseAcidRadius, CoverProbeDistance, CoverHealthBefore, CoverHealthAfter));
			}
			if (FarRangeBoss) { FarRangeBoss->Destroy(); }
			if (CoverBoss) { CoverBoss->Destroy(); }
			if (FarAdaptedBoss) { FarAdaptedBoss->Destroy(); }
			if (CoverAdaptedBoss) { CoverAdaptedBoss->Destroy(); }
			if (FarRangeMarine) { FarRangeMarine->Destroy(); }
			if (CoverMarine) { CoverMarine->Destroy(); }
			if (MemoryCover) { MemoryCover->Destroy(); }
			FSRBossMemoryStore::Get().ResetForTest();
		}

		// Robot Alien boss encounter and wave spawner: three Robot Alien waves end in the
		// AlienBoss, and each wave count uses the co-op enemy count scaling.
		{
			UWorld* EncounterWorld = GetWorld();
			ASRGameMode* EncounterGameMode = EncounterWorld ? Cast<ASRGameMode>(EncounterWorld->GetAuthGameMode()) : nullptr;
			APlayerController* EncounterPC = UGameplayStatics::GetPlayerController(this, 0);
			ASRMarineCharacter* EncounterMarine = EncounterPC ? Cast<ASRMarineCharacter>(EncounterPC->GetPawn()) : nullptr;
			FActorSpawnParameters EncounterSpawnParams;
			EncounterSpawnParams.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
			ASRAlienWaveSpawner* Encounter = EncounterWorld ? EncounterWorld->SpawnActor<ASRAlienWaveSpawner>(
				ASRAlienWaveSpawner::StaticClass(), FVector::ZeroVector, FRotator::ZeroRotator, EncounterSpawnParams) : nullptr;
			if (Encounter && EncounterGameMode && EncounterMarine && EncounterMarine->IsAlive())
			{
				EncounterMarine->SetActorLocation(FVector(-1500.0f, -1600.0f, EncounterMarine->GetActorLocation().Z),
					false, nullptr, ETeleportType::TeleportPhysics);
				Encounter->InterWaveDelay = 0.0f;
				Encounter->FirstAttackDelay = 10.0f;

				auto IsRobotAlienArchetype = [](ESREnemyArchetype Archetype)
				{
					switch (Archetype)
					{
					case ESREnemyArchetype::AlienTrooper:
					case ESREnemyArchetype::AlienMarksman:
					case ESREnemyArchetype::AlienDrone:
					case ESREnemyArchetype::AlienHeavy:
					case ESREnemyArchetype::AlienMiniBoss:
					case ESREnemyArchetype::AlienBoss:
						return true;
					default:
						return false;
					}
				};
				const TArray<FSRAlienWave>& WaveDefs = Encounter->Waves;
				bool bDefsOk = WaveDefs.Num() == 3 && Encounter->GetWaveCount() == 3
					&& WaveDefs[2].bBossWave && WaveDefs[2].BossArchetype == ESREnemyArchetype::AlienBoss;
				for (const FSRAlienWave& WaveDef : WaveDefs)
				{
					bDefsOk = bDefsOk && (WaveDef.bBossWave ? IsRobotAlienArchetype(WaveDef.BossArchetype) : true)
						&& WaveDef.EnemyArchetypes.Num() > 0;
					for (const ESREnemyArchetype Archetype : WaveDef.EnemyArchetypes)
					{
						bDefsOk = bDefsOk && IsRobotAlienArchetype(Archetype);
					}
				}
				const int32 SoloWave1 = Encounter->GetWaveEnemyCountForPlayers(0, 1);
				const int32 DuoWave1 = Encounter->GetWaveEnemyCountForPlayers(0, 2);
				const int32 SquadWave1 = Encounter->GetWaveEnemyCountForPlayers(0, 4);
				const int32 SquadBoss = Encounter->GetWaveEnemyCountForPlayers(2, 4);
				const int32 LiveWave1 = Encounter->GetScaledWaveEnemyCount(0);
				Check(bDefsOk && WaveDefs.Num() > 0 && WaveDefs[0].BaseEnemyCount == 5
					&& SoloWave1 == 5 && DuoWave1 == 8 && SquadWave1 == 13 && SquadBoss == 13
					&& LiveWave1 == EncounterGameMode->GetScaledEnemyCount(WaveDefs[0].BaseEnemyCount),
					TEXT("alien wave spawner has three Robot Alien waves ending in the AlienBoss"),
					FString::Printf(TEXT("waves %d boss wave %s, base 5 counts 1/2/4 players %d/%d/%d, boss wave 4 players %d, live wave 1 %d"),
						WaveDefs.Num(), WaveDefs.Num() >= 3 && WaveDefs[2].bBossWave ? TEXT("yes") : TEXT("no"),
						SoloWave1, DuoWave1, SquadWave1, SquadBoss, LiveWave1));

				auto CountEncounterEnemies = [Encounter, EncounterWorld]()
				{
					int32 Count = 0;
					for (TActorIterator<ASREnemyCharacter> It(EncounterWorld); It; ++It)
					{
						if (IsValid(*It) && It->IsAlive() && It->GetEncounterSpawner() == Encounter)
						{
							++Count;
						}
					}
					return Count;
				};
				auto CountEncounterBosses = [Encounter, EncounterWorld]()
				{
					int32 Count = 0;
					for (TActorIterator<ASREnemyCharacter> It(EncounterWorld); It; ++It)
					{
						if (IsValid(*It) && It->IsAlive() && It->GetEncounterSpawner() == Encounter
							&& It->GetEnemyArchetype() == ESREnemyArchetype::AlienBoss)
						{
							++Count;
						}
					}
					return Count;
				};
				auto AllEncounterEnemiesAreAliens = [Encounter, EncounterWorld]()
				{
					bool bAliens = true;
					for (TActorIterator<ASREnemyCharacter> It(EncounterWorld); It; ++It)
					{
						if (IsValid(*It) && It->IsAlive() && It->GetEncounterSpawner() == Encounter)
						{
							bAliens = bAliens && It->GetFaction() == ESRFaction::Aliens;
						}
					}
					return bAliens;
				};
				auto KillEncounterEnemies = [Encounter, EncounterWorld]()
				{
					for (TActorIterator<ASREnemyCharacter> It(EncounterWorld); It; ++It)
					{
						if (IsValid(*It) && It->IsAlive() && It->GetEncounterSpawner() == Encounter)
						{
							It->TakeDamage(It->GetMaxHealth() * 20.0f + 1000.0f, FDamageEvent(), nullptr, nullptr);
						}
					}
				};

				// Two players on wave 1: base 5 rounds to 8 enemies.
				Encounter->SetPlayerCountOverrideForTest(2);
				const bool bStarted = Encounter->StartEncounter(EncounterMarine);
				const int32 Wave1Count = CountEncounterEnemies();
				Check(bStarted && Wave1Count == 8 && AllEncounterEnemiesAreAliens()
					&& Encounter->GetEncounterState() == ESRAlienEncounterState::InWave
					&& Encounter->GetCurrentWaveNumber() == 1 && Encounter->GetRemainingEnemies() == Wave1Count,
					TEXT("alien wave spawner starts wave 1 with co-op scaled enemy count"),
					FString::Printf(TEXT("started=%d enemies=%d (base 5 for 2 players -> 8), state=%s, remaining=%d, alien faction=%d"),
						bStarted ? 1 : 0, Wave1Count, *UEnum::GetValueAsString(Encounter->GetEncounterState()),
						Encounter->GetRemainingEnemies(), AllEncounterEnemiesAreAliens() ? 1 : 0));

				// One player for the rest: wave 2 has 7 enemies, the boss wave has 5 with one AlienBoss.
				Encounter->SetPlayerCountOverrideForTest(1);
				KillEncounterEnemies();
				Encounter->Tick(0.0f);
				const int32 Wave2Count = CountEncounterEnemies();
				const bool bWave2 = Encounter->GetEncounterState() == ESRAlienEncounterState::InWave
					&& Encounter->GetCurrentWaveNumber() == 2 && Wave2Count == 7 && AllEncounterEnemiesAreAliens();
				KillEncounterEnemies();
				Encounter->Tick(0.0f);
				const int32 BossWaveCount = CountEncounterEnemies();
				const int32 BossCount = CountEncounterBosses();
				ASREnemyCharacter* EncounterBoss = nullptr;
				for (TActorIterator<ASREnemyCharacter> It(EncounterWorld); It; ++It)
				{
					if (IsValid(*It) && It->IsAlive() && It->GetEncounterSpawner() == Encounter
						&& It->GetEnemyArchetype() == ESREnemyArchetype::AlienBoss)
					{
						EncounterBoss = *It;
						break;
					}
				}
				const bool bBossWave = Encounter->GetEncounterState() == ESRAlienEncounterState::InWave
					&& Encounter->GetCurrentWaveNumber() == 3 && Encounter->IsBossWave() && Encounter->IsBossActive()
					&& BossWaveCount == 5 && BossCount == 1 && EncounterBoss
					&& EncounterBoss->GetBossPhase() == ESRBossPhase::Phase1;
				Check(bWave2 && bBossWave,
					TEXT("alien wave spawner advances through wave 2 to the boss wave"),
					FString::Printf(TEXT("wave 2 enemies=%d, wave 3 enemies=%d bosses=%d phase=%s active=%d"),
						Wave2Count, BossWaveCount, BossCount,
						EncounterBoss ? *UEnum::GetValueAsString(EncounterBoss->GetBossPhase()) : TEXT("none"),
						Encounter->IsBossActive() ? 1 : 0));

				// A second player joins during the boss wave. Living enemies scale health in
				// place, dead escorts stay dead, and no new escorts join mid-wave.
				if (EncounterBoss)
				{
					TArray<ASREnemyCharacter*> BossWaveEnemies;
					for (TActorIterator<ASREnemyCharacter> It(EncounterWorld); It; ++It)
					{
						if (IsValid(*It) && It->IsAlive() && It->GetEncounterSpawner() == Encounter)
						{
							BossWaveEnemies.Add(*It);
						}
					}
					const float JoinBossArmor = FMath::Max(0.05f, 1.0f - EncounterBoss->GetArmorDamageResistance());
					EncounterBoss->TakeDamage((EncounterBoss->GetMaxHealth() * 0.30f) / JoinBossArmor,
						FDamageEvent(), nullptr, nullptr);
					ASREnemyCharacter* WoundedEscort = nullptr;
					ASREnemyCharacter* DeadEscort = nullptr;
					for (ASREnemyCharacter* WaveEnemy : BossWaveEnemies)
					{
						if (WaveEnemy == EncounterBoss || !WaveEnemy->IsAlive())
						{
							continue;
						}
						if (!WoundedEscort)
						{
							const float EscortArmor = FMath::Max(0.05f, 1.0f - WaveEnemy->GetArmorDamageResistance());
							WaveEnemy->TakeDamage((WaveEnemy->GetMaxHealth() * 0.40f) / EscortArmor,
								FDamageEvent(), nullptr, nullptr);
							WoundedEscort = WaveEnemy;
						}
						else if (!DeadEscort)
						{
							WaveEnemy->TakeDamage(WaveEnemy->GetMaxHealth() * 20.0f + 1000.0f,
								FDamageEvent(), nullptr, nullptr);
							DeadEscort = WaveEnemy;
						}
					}
					Encounter->Tick(0.0f);
					const int32 LivingBeforeJoin = CountEncounterEnemies();
					const int32 RemainingBeforeJoin = Encounter->GetRemainingEnemies();
					const float BossMaxBeforeJoin = EncounterBoss->GetMaxHealth();
					const float BossFractionBeforeJoin = BossMaxBeforeJoin > 0.0f
						? EncounterBoss->GetHealth() / BossMaxBeforeJoin : 0.0f;
					const float EscortMaxBeforeJoin = WoundedEscort ? WoundedEscort->GetMaxHealth() : 0.0f;
					const float EscortFractionBeforeJoin = EscortMaxBeforeJoin > 0.0f
						? WoundedEscort->GetHealth() / EscortMaxBeforeJoin : 0.0f;
					const float DeadMaxBeforeJoin = DeadEscort ? DeadEscort->GetMaxHealth() : 0.0f;
					const float CoopHealthRatio = USRDifficultySettings::Get().GetCoopScaling(2).HealthMultiplier
						/ FMath::Max(0.01f, USRDifficultySettings::Get().GetCoopScaling(1).HealthMultiplier);
					Encounter->SetPlayerCountOverrideForTest(2);
					for (ASREnemyCharacter* WaveEnemy : BossWaveEnemies)
					{
						WaveEnemy->ApplyCoopScaling(2);
					}
					Encounter->Tick(0.0f);
					const int32 LivingAfterJoin = CountEncounterEnemies();
					const int32 BossesAfterJoin = CountEncounterBosses();
					const float BossFractionAfterJoin = EncounterBoss->GetMaxHealth() > 0.0f
						? EncounterBoss->GetHealth() / EncounterBoss->GetMaxHealth() : 0.0f;
					const float EscortFractionAfterJoin = WoundedEscort && WoundedEscort->GetMaxHealth() > 0.0f
						? WoundedEscort->GetHealth() / WoundedEscort->GetMaxHealth() : 0.0f;
					const bool bJoinBossOk = EncounterBoss->IsAlive()
						&& EncounterBoss->GetBossPhase() == ESRBossPhase::Phase1
						&& EncounterBoss->GetAppliedCoopPlayers() == 2
						&& Encounter->IsBossWave() && Encounter->IsBossActive()
						&& Encounter->GetEncounterState() == ESRAlienEncounterState::InWave
						&& Encounter->GetCurrentWaveNumber() == 3
						&& FMath::IsNearlyEqual(EncounterBoss->GetMaxHealth(), BossMaxBeforeJoin * CoopHealthRatio, 1.0f)
						&& FMath::IsNearlyEqual(BossFractionAfterJoin, BossFractionBeforeJoin, 0.01f);
					const bool bJoinCountOk = LivingAfterJoin == LivingBeforeJoin
						&& RemainingBeforeJoin == LivingBeforeJoin
						&& Encounter->GetRemainingEnemies() == LivingAfterJoin
						&& LivingAfterJoin == BossWaveEnemies.Num() - 1
						&& BossesAfterJoin == 1
						&& Encounter->GetScaledWaveEnemyCount(2) > LivingAfterJoin;
					const bool bJoinHealthOk = WoundedEscort && WoundedEscort->IsAlive()
						&& WoundedEscort->GetAppliedCoopPlayers() == 2
						&& FMath::IsNearlyEqual(WoundedEscort->GetMaxHealth(), EscortMaxBeforeJoin * CoopHealthRatio, 1.0f)
						&& FMath::IsNearlyEqual(EscortFractionAfterJoin, EscortFractionBeforeJoin, 0.01f);
					const bool bJoinDeadOk = DeadEscort && !DeadEscort->IsAlive()
						&& DeadEscort->GetHealth() <= 0.0f
						&& DeadEscort->GetAppliedCoopPlayers() == 2
						&& FMath::IsNearlyEqual(DeadEscort->GetMaxHealth(), DeadMaxBeforeJoin * CoopHealthRatio, 1.0f);
					Check(bJoinBossOk && bJoinCountOk && bJoinHealthOk && bJoinDeadOk,
						TEXT("a join during the boss wave keeps the boss, enemy count, health and dead enemies"),
						FString::Printf(TEXT("boss alive=%d phase=%s coop=%d health %.0f -> %.0f fraction %.3f -> %.3f, living %d -> %d remaining=%d scaled2p=%d escort health %.0f -> %.0f fraction %.3f -> %.3f, dead alive=%d health=%.1f maxHealth=%.0f coop=%d"),
							EncounterBoss->IsAlive() ? 1 : 0, *UEnum::GetValueAsString(EncounterBoss->GetBossPhase()),
							EncounterBoss->GetAppliedCoopPlayers(), BossMaxBeforeJoin, EncounterBoss->GetMaxHealth(),
							BossFractionBeforeJoin, BossFractionAfterJoin, LivingBeforeJoin, LivingAfterJoin,
							Encounter->GetRemainingEnemies(), Encounter->GetScaledWaveEnemyCount(2),
							EscortMaxBeforeJoin, WoundedEscort ? WoundedEscort->GetMaxHealth() : 0.0f,
							EscortFractionBeforeJoin, EscortFractionAfterJoin,
							DeadEscort && DeadEscort->IsAlive() ? 1 : 0, DeadEscort ? DeadEscort->GetHealth() : -1.0f,
							DeadEscort ? DeadEscort->GetMaxHealth() : 0.0f,
							DeadEscort ? DeadEscort->GetAppliedCoopPlayers() : 0));
				}

				FSRMarineProfileStore& RewardProfileStore = FSRMarineProfileStore::Get();
				RewardProfileStore.ResetForTest(true);
				ASRPlayerState* EncounterPlayerState = EncounterPC ? EncounterPC->GetPlayerState<ASRPlayerState>() : nullptr;
				const int32 PlayerXPBeforeClear = EncounterPlayerState ? EncounterPlayerState->GetExperience() : 0;
				const int32 ClearedCountBefore = EncounterGameMode ? EncounterGameMode->GetClearedEncounterCount() : 0;
				KillEncounterEnemies();
				Encounter->Tick(0.0f);
				const int32 AfterClear = CountEncounterEnemies();
				Check(Encounter->GetEncounterState() == ESRAlienEncounterState::Cleared
					&& Encounter->GetRemainingEnemies() == 0 && AfterClear == 0 && Encounter->GetCurrentWaveNumber() == 0,
					TEXT("alien wave encounter clears after the boss wave dies"),
					FString::Printf(TEXT("state=%s remaining=%d enemies=%d wave=%d"),
						*UEnum::GetValueAsString(Encounter->GetEncounterState()),
						Encounter->GetRemainingEnemies(), AfterClear, Encounter->GetCurrentWaveNumber()));

				const FSRMarineProfile& RewardProfile = RewardProfileStore.GetProfile();
				const int32 ExpectedRewardXP = FMath::Max(0, USRTunables::Get().EncounterClearExperience);
				const int32 ExpectedRewardCurrency = FMath::Max(0, USRTunables::Get().EncounterClearCurrency);
				const bool bRewardOk = EncounterGameMode && EncounterGameMode->HasMissionResult()
					&& EncounterGameMode->GetLastMissionRewardExperience() == ExpectedRewardXP
					&& EncounterGameMode->GetLastMissionRewardCurrency() == ExpectedRewardCurrency
					&& EncounterGameMode->GetClearedEncounterCount() == ClearedCountBefore + 1
					&& EncounterPlayerState
					&& EncounterPlayerState->GetExperience() == PlayerXPBeforeClear + ExpectedRewardXP
					&& RewardProfile.Experience == ExpectedRewardXP
					&& RewardProfile.Currency == ExpectedRewardCurrency
					&& RewardProfile.Rank == FSRMarineProfile::ComputeRankForExperience(ExpectedRewardXP);
				Check(bRewardOk, TEXT("cleared alien encounter grants mission result and saves progress reward"),
					FString::Printf(TEXT("result=%s cleared=%d rewardXP=%d rewardCurrency=%d playerXP %d -> %d profileXP=%d profileRank=%d profileSkill=%d profileCurrency=%d"),
						EncounterGameMode ? *EncounterGameMode->GetLastMissionResult() : TEXT("none"),
						EncounterGameMode ? EncounterGameMode->GetClearedEncounterCount() : -1,
						EncounterGameMode ? EncounterGameMode->GetLastMissionRewardExperience() : -1,
						EncounterGameMode ? EncounterGameMode->GetLastMissionRewardCurrency() : -1,
						PlayerXPBeforeClear, EncounterPlayerState ? EncounterPlayerState->GetExperience() : -1,
						RewardProfile.Experience, RewardProfile.Rank, RewardProfile.SkillPoints, RewardProfile.Currency));

				// Repeated ticks on the cleared spawner must not grant the reward again.
				Encounter->Tick(0.0f);
				RewardProfileStore.ReloadForTest();
				const FSRMarineProfile& ReloadedReward = RewardProfileStore.GetProfile();
				const bool bNoDoubleReward = EncounterGameMode
					&& EncounterGameMode->GetClearedEncounterCount() == ClearedCountBefore + 1
					&& EncounterPlayerState
					&& EncounterPlayerState->GetExperience() == PlayerXPBeforeClear + ExpectedRewardXP
					&& ReloadedReward.Experience == ExpectedRewardXP
					&& ReloadedReward.Currency == ExpectedRewardCurrency;
				Check(bNoDoubleReward, TEXT("a cleared encounter grants the mission reward only once"),
					FString::Printf(TEXT("cleared=%d rewardXP=%d playerXP=%d savedProfileXP=%d savedCurrency=%d"),
						EncounterGameMode ? EncounterGameMode->GetClearedEncounterCount() : -1,
						EncounterGameMode ? EncounterGameMode->GetLastMissionRewardExperience() : -1,
						EncounterPlayerState ? EncounterPlayerState->GetExperience() : -1,
						ReloadedReward.Experience, ReloadedReward.Currency));
				RewardProfileStore.ResetForTest(true);

				TArray<ASREnemyCharacter*> LeftoverEncounterEnemies;
				for (TActorIterator<ASREnemyCharacter> It(EncounterWorld); It; ++It)
				{
					if (IsValid(*It) && It->GetEncounterSpawner() == Encounter)
					{
						LeftoverEncounterEnemies.Add(*It);
					}
				}
				for (ASREnemyCharacter* Leftover : LeftoverEncounterEnemies)
				{
					Leftover->Destroy();
				}
				Encounter->Destroy();

				// Four players on a fresh encounter: base 5 rounds to 13 spawned enemies.
				ASRAlienWaveSpawner* SquadEncounter = EncounterWorld->SpawnActor<ASRAlienWaveSpawner>(
					ASRAlienWaveSpawner::StaticClass(), FVector::ZeroVector, FRotator::ZeroRotator, EncounterSpawnParams);
				if (SquadEncounter)
				{
					SquadEncounter->InterWaveDelay = 0.0f;
					SquadEncounter->FirstAttackDelay = 10.0f;
					SquadEncounter->SetPlayerCountOverrideForTest(4);
					const bool bSquadStarted = SquadEncounter->StartEncounter(EncounterMarine);
					TArray<ASREnemyCharacter*> SquadSpawned;
					for (TActorIterator<ASREnemyCharacter> It(EncounterWorld); It; ++It)
					{
						if (IsValid(*It) && It->GetEncounterSpawner() == SquadEncounter)
						{
							SquadSpawned.Add(*It);
						}
					}
					Check(bSquadStarted && SquadSpawned.Num() == 13 && SquadSpawned.Num() > Wave1Count
						&& SquadEncounter->GetRemainingEnemies() == SquadSpawned.Num(),
						TEXT("alien wave spawner scales spawned enemies for 4 players"),
						FString::Printf(TEXT("started=%d spawned=%d (base 5 for 4 players -> 13, 2 players -> %d), remaining=%d"),
							bSquadStarted ? 1 : 0, SquadSpawned.Num(), Wave1Count, SquadEncounter->GetRemainingEnemies()));
					for (ASREnemyCharacter* Spawned : SquadSpawned)
					{
						Spawned->Destroy();
					}
					SquadEncounter->Destroy();
				}
				else
				{
					Check(false, TEXT("alien wave spawner scales spawned enemies for 4 players"), TEXT("spawner spawn failed"));
				}

				// Focused late join, reconnect and host leave checks on an active normal wave.
				ASRAlienWaveSpawner* FlowEncounter = EncounterWorld->SpawnActor<ASRAlienWaveSpawner>(
					ASRAlienWaveSpawner::StaticClass(), FVector::ZeroVector, FRotator::ZeroRotator, EncounterSpawnParams);
				if (FlowEncounter)
				{
					FlowEncounter->InterWaveDelay = 0.0f;
					FlowEncounter->FirstAttackDelay = 10.0f;
					FlowEncounter->SetPlayerCountOverrideForTest(1);
					const bool bFlowStarted = FlowEncounter->StartEncounter(EncounterMarine);
					TArray<ASREnemyCharacter*> FlowEnemies;
					for (TActorIterator<ASREnemyCharacter> It(EncounterWorld); It; ++It)
					{
						if (IsValid(*It) && It->GetEncounterSpawner() == FlowEncounter)
						{
							FlowEnemies.Add(*It);
						}
					}
					auto CountFlowLiving = [FlowEncounter, EncounterWorld]()
					{
						int32 Living = 0;
						for (TActorIterator<ASREnemyCharacter> It(EncounterWorld); It; ++It)
						{
							if (IsValid(*It) && It->IsAlive() && It->GetEncounterSpawner() == FlowEncounter)
							{
								++Living;
							}
						}
						return Living;
					};
					ASREnemyCharacter* FlowWounded = FlowEnemies.Num() > 0 ? FlowEnemies[0] : nullptr;
					ASREnemyCharacter* FlowDead = FlowEnemies.Num() > 1 ? FlowEnemies[1] : nullptr;
					if (FlowWounded)
					{
						const float Armor = FMath::Max(0.05f, 1.0f - FlowWounded->GetArmorDamageResistance());
						FlowWounded->TakeDamage((FlowWounded->GetMaxHealth() * 0.40f) / Armor, FDamageEvent(), nullptr, nullptr);
					}
					if (FlowDead)
					{
						FlowDead->TakeDamage(FlowDead->GetMaxHealth() * 20.0f + 1000.0f, FDamageEvent(), nullptr, nullptr);
					}
					FlowEncounter->Tick(0.0f);
					const int32 FlowLivingBefore = CountFlowLiving();
					const float WoundedMaxBefore = FlowWounded ? FlowWounded->GetMaxHealth() : 0.0f;
					const float WoundedFraction = FlowWounded && WoundedMaxBefore > 0.0f
						? FlowWounded->GetHealth() / WoundedMaxBefore : 0.0f;
					const float DeadMaxBefore = FlowDead ? FlowDead->GetMaxHealth() : 0.0f;
					const float FlowHealthRatio = USRDifficultySettings::Get().GetCoopScaling(2).HealthMultiplier
						/ FMath::Max(0.01f, USRDifficultySettings::Get().GetCoopScaling(1).HealthMultiplier);
					auto FlowWaveOk = [&](int32 ExpectedLiving, float HealthScale, int32 ExpectedPlayers)
					{
						return FlowEncounter->IsEncounterActive() && !FlowEncounter->IsEncounterDefeated()
							&& FlowEncounter->GetEncounterState() == ESRAlienEncounterState::InWave
							&& ExpectedLiving > 0 && CountFlowLiving() == ExpectedLiving
							&& FlowEncounter->GetRemainingEnemies() == ExpectedLiving
							&& FlowWounded && FlowWounded->IsAlive()
							&& FlowWounded->GetAppliedCoopPlayers() == ExpectedPlayers
							&& FMath::IsNearlyEqual(FlowWounded->GetMaxHealth(), WoundedMaxBefore * HealthScale, 2.0f)
							&& FlowWounded->GetMaxHealth() > 0.0f
							&& FMath::IsNearlyEqual(FlowWounded->GetHealth() / FlowWounded->GetMaxHealth(), WoundedFraction, 0.01f)
							&& FlowDead && !FlowDead->IsAlive() && FlowDead->GetHealth() <= 0.0f
							&& FlowDead->GetAppliedCoopPlayers() == ExpectedPlayers
							&& FMath::IsNearlyEqual(FlowDead->GetMaxHealth(), DeadMaxBefore * HealthScale, 2.0f);
					};

					FlowEncounter->SetPlayerCountOverrideForTest(2);
					EncounterGameMode->SetPlayerCountOverrideForTest(2);
					EncounterGameMode->RefreshEnemyCoopScaling();
					FlowEncounter->Tick(0.0f);
					const bool bLateJoinWaveOk = FlowWaveOk(FlowLivingBefore, FlowHealthRatio, 2);
					Check(bFlowStarted && bLateJoinWaveOk,
						TEXT("a late join during an active wave keeps count, health and dead enemies"),
						FString::Printf(TEXT("started=%d living=%d remaining=%d wounded max=%.0f expected=%.0f fraction=%.3f dead alive=%d max=%.0f coop=%d"),
							bFlowStarted ? 1 : 0, CountFlowLiving(), FlowEncounter->GetRemainingEnemies(),
							FlowWounded ? FlowWounded->GetMaxHealth() : 0.0f, WoundedMaxBefore * FlowHealthRatio, WoundedFraction,
							FlowDead && FlowDead->IsAlive() ? 1 : 0, FlowDead ? FlowDead->GetMaxHealth() : 0.0f,
							FlowDead ? FlowDead->GetAppliedCoopPlayers() : -1));

					FlowEncounter->SetPlayerCountOverrideForTest(1);
					EncounterGameMode->SetPlayerCountOverrideForTest(1);
					EncounterGameMode->RefreshEnemyCoopScaling();
					FlowEncounter->Tick(0.0f);
					const bool bHostLeaveWaveOk = FlowWaveOk(FlowLivingBefore, 1.0f, 1);
					Check(bHostLeaveWaveOk,
						TEXT("host leaving an active wave keeps it active for the remaining Marine"),
						FString::Printf(TEXT("state=%s living=%d remaining=%d wounded max=%.0f expected=%.0f dead alive=%d max=%.0f coop=%d"),
							*UEnum::GetValueAsString(FlowEncounter->GetEncounterState()), CountFlowLiving(),
							FlowEncounter->GetRemainingEnemies(), FlowWounded ? FlowWounded->GetMaxHealth() : 0.0f,
							WoundedMaxBefore, FlowDead && FlowDead->IsAlive() ? 1 : 0, FlowDead ? FlowDead->GetMaxHealth() : 0.0f,
							FlowDead ? FlowDead->GetAppliedCoopPlayers() : -1));

					FlowEncounter->SetPlayerCountOverrideForTest(2);
					EncounterGameMode->SetPlayerCountOverrideForTest(2);
					EncounterGameMode->RefreshEnemyCoopScaling();
					FlowEncounter->Tick(0.0f);
					const bool bReconnectWaveOk = FlowWaveOk(FlowLivingBefore, FlowHealthRatio, 2);
					Check(bReconnectWaveOk,
						TEXT("a reconnect during an active wave keeps enemy count, health and dead enemies"),
						FString::Printf(TEXT("state=%s living=%d remaining=%d wounded max=%.0f expected=%.0f fraction=%.3f dead alive=%d max=%.0f coop=%d"),
							*UEnum::GetValueAsString(FlowEncounter->GetEncounterState()), CountFlowLiving(),
							FlowEncounter->GetRemainingEnemies(), FlowWounded ? FlowWounded->GetMaxHealth() : 0.0f,
							WoundedMaxBefore * FlowHealthRatio, WoundedFraction,
							FlowDead && FlowDead->IsAlive() ? 1 : 0, FlowDead ? FlowDead->GetMaxHealth() : 0.0f,
							FlowDead ? FlowDead->GetAppliedCoopPlayers() : -1));

					const int32 FlowRemainingBeforeDefeat = FlowEncounter->GetRemainingEnemies();
					bool bUnpossessed = false;
					if (EncounterPC && EncounterMarine)
					{
						EncounterPC->UnPossess();
						bUnpossessed = EncounterPC->GetPawn() == nullptr;
					}
					FlowEncounter->Tick(0.0f);
					const bool bNoMarineDefeatOk = bUnpossessed && FlowEncounter->IsEncounterDefeated()
						&& FlowEncounter->GetEncounterState() == ESRAlienEncounterState::Defeated
						&& !FlowEncounter->IsEncounterActive()
						&& FlowEncounter->GetRemainingEnemies() == FlowRemainingBeforeDefeat;
					if (EncounterPC && EncounterMarine)
					{
						EncounterPC->Possess(EncounterMarine);
					}
					Check(bNoMarineDefeatOk,
						TEXT("an active wave is defeated when no controlled Marine remains"),
						FString::Printf(TEXT("unpossessed=%d state=%s defeated=%d active=%d remaining=%d before=%d"),
							bUnpossessed ? 1 : 0, *UEnum::GetValueAsString(FlowEncounter->GetEncounterState()),
							FlowEncounter->IsEncounterDefeated() ? 1 : 0, FlowEncounter->IsEncounterActive() ? 1 : 0,
							FlowEncounter->GetRemainingEnemies(), FlowRemainingBeforeDefeat));

					for (ASREnemyCharacter* Spawned : FlowEnemies)
					{
						if (IsValid(Spawned)) { Spawned->Destroy(); }
					}
					EncounterGameMode->SetPlayerCountOverrideForTest(0);
					FlowEncounter->Destroy();
				}
				else
				{
					Check(false, TEXT("a late join during an active wave keeps count, health and dead enemies"), TEXT("spawner spawn failed"));
				}

				// Defeat: when all Marines die during an active wave, the encounter enters a clear
				// defeat state, stops being active, and grants no clear reward.
				ASRAlienWaveSpawner* DefeatEncounter = EncounterWorld->SpawnActor<ASRAlienWaveSpawner>(
					ASRAlienWaveSpawner::StaticClass(), FVector::ZeroVector, FRotator::ZeroRotator, EncounterSpawnParams);
				if (DefeatEncounter)
				{
					DefeatEncounter->InterWaveDelay = 0.0f;
					DefeatEncounter->FirstAttackDelay = 10.0f;
					DefeatEncounter->SetPlayerCountOverrideForTest(1);
					const bool bDefeatStarted = DefeatEncounter->StartEncounter(EncounterMarine);
					const int32 DefeatRemainingBefore = DefeatEncounter->GetRemainingEnemies();
					const float DefeatBossFractionBefore = DefeatEncounter->GetBossHealthFraction();
					const int32 ClearedBeforeDefeat = EncounterGameMode ? EncounterGameMode->GetClearedEncounterCount() : 0;
					DefeatEncounter->SetNoLivingMarinesForTest(true);
					DefeatEncounter->Tick(0.0f);
					const bool bDefeated = DefeatEncounter->IsEncounterDefeated()
						&& DefeatEncounter->GetEncounterState() == ESRAlienEncounterState::Defeated
						&& !DefeatEncounter->IsEncounterActive()
						&& DefeatRemainingBefore > 0
						&& DefeatEncounter->GetRemainingEnemies() == DefeatRemainingBefore
						&& FMath::IsNearlyEqual(DefeatEncounter->GetBossHealthFraction(), DefeatBossFractionBefore, 0.001f)
						&& DefeatEncounter->GetCurrentWaveNumber() == 0
						&& EncounterGameMode
						&& EncounterGameMode->GetClearedEncounterCount() == ClearedBeforeDefeat;
					DefeatEncounter->Tick(0.0f);
					const bool bDefeatStays = DefeatEncounter->IsEncounterDefeated()
						&& EncounterGameMode
						&& EncounterGameMode->GetClearedEncounterCount() == ClearedBeforeDefeat;
					Check(bDefeatStarted && bDefeated && bDefeatStays,
						TEXT("all Marines dying during an active wave sets the encounter defeat state"),
						FString::Printf(TEXT("started=%d state=%s defeated=%d active=%d remaining=%d before=%d wave=%d clearedUnchanged=%d"),
							bDefeatStarted ? 1 : 0, *UEnum::GetValueAsString(DefeatEncounter->GetEncounterState()),
							DefeatEncounter->IsEncounterDefeated() ? 1 : 0, DefeatEncounter->IsEncounterActive() ? 1 : 0,
							DefeatEncounter->GetRemainingEnemies(), DefeatRemainingBefore, DefeatEncounter->GetCurrentWaveNumber(),
							EncounterGameMode && EncounterGameMode->GetClearedEncounterCount() == ClearedBeforeDefeat ? 1 : 0));
					DefeatEncounter->SetNoLivingMarinesForTest(false);
					TArray<ASREnemyCharacter*> DefeatEnemies;
					for (TActorIterator<ASREnemyCharacter> It(EncounterWorld); It; ++It)
					{
						if (IsValid(*It) && It->GetEncounterSpawner() == DefeatEncounter)
						{
							DefeatEnemies.Add(*It);
						}
					}
					for (ASREnemyCharacter* Spawned : DefeatEnemies)
					{
						Spawned->Destroy();
					}
					DefeatEncounter->Destroy();
				}
				else
				{
					Check(false, TEXT("all Marines dying during an active wave sets the encounter defeat state"), TEXT("spawner spawn failed"));
				}
			}
			else
			{
				Check(false, TEXT("alien wave spawner test actors spawn"),
					FString::Printf(TEXT("spawner=%s gameMode=%s marine=%s"),
						Encounter ? TEXT("yes") : TEXT("no"), EncounterGameMode ? TEXT("yes") : TEXT("no"),
						EncounterMarine ? TEXT("yes") : TEXT("no")));
				if (Encounter) { Encounter->Destroy(); }
			}
		}

		// A player joins during a boss fight and leaves again, driven through the game
		// mode refresh. Health scales down and back up with the fraction kept, the boss
		// stays in its phase, and dead enemies stay dead.
		{
			UWorld* JoinWorld = GetWorld();
			ASRGameMode* JoinGameMode = JoinWorld ? Cast<ASRGameMode>(JoinWorld->GetAuthGameMode()) : nullptr;
			APlayerController* JoinPC = UGameplayStatics::GetPlayerController(this, 0);
			ASRMarineCharacter* JoinMarine = JoinPC ? Cast<ASRMarineCharacter>(JoinPC->GetPawn()) : nullptr;
			FActorSpawnParameters JoinSpawnParams;
			JoinSpawnParams.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
			TSet<ASREnemyCharacter*> PreexistingEnemies;
			if (JoinWorld)
			{
				for (TActorIterator<ASREnemyCharacter> It(JoinWorld); It; ++It)
				{
					PreexistingEnemies.Add(*It);
				}
			}
			ASRAlienWaveSpawner* JoinEncounter = JoinWorld ? JoinWorld->SpawnActor<ASRAlienWaveSpawner>(
				ASRAlienWaveSpawner::StaticClass(), FVector::ZeroVector, FRotator::ZeroRotator, JoinSpawnParams) : nullptr;
			if (JoinEncounter && JoinGameMode && JoinMarine && JoinMarine->IsAlive())
			{
				JoinMarine->SetActorLocation(FVector(-1500.0f, -1600.0f, JoinMarine->GetActorLocation().Z),
					false, nullptr, ETeleportType::TeleportPhysics);
				JoinEncounter->InterWaveDelay = 0.0f;
				JoinEncounter->FirstAttackDelay = 10.0f;
				JoinGameMode->SetPlayerCountOverrideForTest(1);
				auto CollectOwnEnemies = [JoinWorld, &PreexistingEnemies](TArray<ASREnemyCharacter*>& OutAlive, TArray<ASREnemyCharacter*>& OutDead)
				{
					OutAlive.Reset();
					OutDead.Reset();
					for (TActorIterator<ASREnemyCharacter> It(JoinWorld); It; ++It)
					{
						ASREnemyCharacter* Owned = *It;
						if (!IsValid(Owned) || PreexistingEnemies.Contains(Owned))
						{
							continue;
						}
						if (Owned->IsAlive())
						{
							OutAlive.Add(Owned);
						}
						else
						{
							OutDead.Add(Owned);
						}
					}
				};
				auto KillEncounterWave = [JoinEncounter, JoinWorld]()
				{
					for (TActorIterator<ASREnemyCharacter> It(JoinWorld); It; ++It)
					{
						if (IsValid(*It) && It->IsAlive() && It->GetEncounterSpawner() == JoinEncounter)
						{
							It->TakeDamage(It->GetMaxHealth() * 20.0f + 1000.0f, FDamageEvent(), nullptr, nullptr);
						}
					}
				};
				auto CountJoinEncounterLiving = [JoinEncounter, JoinWorld]()
				{
					int32 Living = 0;
					for (TActorIterator<ASREnemyCharacter> It(JoinWorld); It; ++It)
					{
						if (IsValid(*It) && It->IsAlive() && It->GetEncounterSpawner() == JoinEncounter)
						{
							++Living;
						}
					}
					return Living;
				};

				const bool bJoinEnteredBossWave = JoinEncounter->StartEncounter(JoinMarine);
				KillEncounterWave();
				JoinEncounter->Tick(0.0f);
				KillEncounterWave();
				JoinEncounter->Tick(0.0f);
				ASREnemyCharacter* JoinBoss = nullptr;
				TArray<ASREnemyCharacter*> JoinEscorts;
				for (TActorIterator<ASREnemyCharacter> It(JoinWorld); It; ++It)
				{
					if (IsValid(*It) && It->IsAlive() && It->GetEncounterSpawner() == JoinEncounter)
					{
						if (It->GetEnemyArchetype() == ESREnemyArchetype::AlienBoss)
						{
							JoinBoss = *It;
						}
						else
						{
							JoinEscorts.Add(*It);
						}
					}
				}
				if (bJoinEnteredBossWave && JoinBoss && JoinEscorts.Num() >= 2)
				{
					const float JoinBossArmor = FMath::Max(0.05f, 1.0f - JoinBoss->GetArmorDamageResistance());
					JoinBoss->TakeDamage((JoinBoss->GetMaxHealth() * 0.44f) / JoinBossArmor,
						FDamageEvent(), nullptr, nullptr);
					ASREnemyCharacter* WoundedJoinEscort = JoinEscorts[0];
					const float EscortArmor = FMath::Max(0.05f, 1.0f - WoundedJoinEscort->GetArmorDamageResistance());
					WoundedJoinEscort->TakeDamage((WoundedJoinEscort->GetMaxHealth() * 0.40f) / EscortArmor,
						FDamageEvent(), nullptr, nullptr);
					ASREnemyCharacter* DeadJoinEscort = JoinEscorts[1];
					DeadJoinEscort->TakeDamage(DeadJoinEscort->GetMaxHealth() * 20.0f + 1000.0f,
						FDamageEvent(), nullptr, nullptr);
					JoinEncounter->Tick(0.0f);

					TArray<ASREnemyCharacter*> SoloAlive;
					TArray<ASREnemyCharacter*> SoloDead;
					CollectOwnEnemies(SoloAlive, SoloDead);
					TMap<ASREnemyCharacter*, float> MaxBeforeJoin;
					TMap<ASREnemyCharacter*, float> FractionBeforeJoin;
					for (ASREnemyCharacter* Owned : SoloAlive)
					{
						MaxBeforeJoin.Add(Owned, Owned->GetMaxHealth());
						FractionBeforeJoin.Add(Owned, Owned->GetMaxHealth() > 0.0f
							? Owned->GetHealth() / Owned->GetMaxHealth() : 0.0f);
					}
					const float DeadMaxBeforeJoin = DeadJoinEscort->GetMaxHealth();
					const ESRBossPhase BossPhaseBeforeJoin = JoinBoss->GetBossPhase();
					const float DistanceHealthRatio = USRDifficultySettings::Get().GetCoopScaling(2).HealthMultiplier
						/ FMath::Max(0.01f, USRDifficultySettings::Get().GetCoopScaling(1).HealthMultiplier);
					const int32 EncounterLivingBeforeJoin = CountJoinEncounterLiving();

					// Second player joins during Phase2.
					JoinGameMode->SetPlayerCountOverrideForTest(2);
					JoinGameMode->RefreshEnemyCoopScaling();
					JoinEncounter->Tick(0.0f);
					const int32 PlayersOnJoin = JoinGameMode->CountConnectedPlayers();
					bool bJoinStateOk = PlayersOnJoin == 2 && JoinBoss->IsAlive()
						&& JoinBoss->GetBossPhase() == BossPhaseBeforeJoin
						&& JoinBoss->GetBossPhase() == ESRBossPhase::Phase2
						&& JoinBoss->GetAppliedCoopPlayers() == 2
						&& JoinEncounter->IsBossWave() && JoinEncounter->IsBossActive()
						&& JoinEncounter->GetRemainingEnemies() == EncounterLivingBeforeJoin;
					int32 JoinedLivingChecked = 0;
					for (ASREnemyCharacter* Owned : SoloAlive)
					{
						if (!IsValid(Owned) || !Owned->IsAlive())
						{
							bJoinStateOk = false;
							continue;
						}
						++JoinedLivingChecked;
						const float BeforeMax = MaxBeforeJoin[Owned];
						const float BeforeFraction = FractionBeforeJoin[Owned];
						const float NowFraction = Owned->GetMaxHealth() > 0.0f
							? Owned->GetHealth() / Owned->GetMaxHealth() : 0.0f;
						bJoinStateOk = bJoinStateOk && Owned->GetAppliedCoopPlayers() == 2
							&& FMath::IsNearlyEqual(Owned->GetMaxHealth(), BeforeMax * DistanceHealthRatio, 1.0f)
							&& FMath::IsNearlyEqual(NowFraction, BeforeFraction, 0.01f);
					}
					const bool bJoinDeadOk = !DeadJoinEscort->IsAlive() && DeadJoinEscort->GetHealth() <= 0.0f
						&& DeadJoinEscort->GetAppliedCoopPlayers() == 2
						&& FMath::IsNearlyEqual(DeadJoinEscort->GetMaxHealth(), DeadMaxBeforeJoin * DistanceHealthRatio, 1.0f);

					// Second player leaves again.
					JoinGameMode->SetPlayerCountOverrideForTest(1);
					JoinGameMode->RefreshEnemyCoopScaling();
					JoinEncounter->Tick(0.0f);
					const int32 PlayersOnLeave = JoinGameMode->CountConnectedPlayers();
					bool bLeaveStateOk = PlayersOnLeave == 1 && JoinBoss->IsAlive()
						&& JoinBoss->GetBossPhase() == BossPhaseBeforeJoin
						&& JoinBoss->GetBossPhase() == ESRBossPhase::Phase2
						&& JoinBoss->GetAppliedCoopPlayers() == 1
						&& JoinEncounter->IsBossWave() && JoinEncounter->IsBossActive()
						&& JoinEncounter->GetRemainingEnemies() == EncounterLivingBeforeJoin
						&& CountJoinEncounterLiving() == EncounterLivingBeforeJoin;
					int32 LeftLivingChecked = 0;
					for (ASREnemyCharacter* Owned : SoloAlive)
					{
						if (!IsValid(Owned) || !Owned->IsAlive())
						{
							bLeaveStateOk = false;
							continue;
						}
						++LeftLivingChecked;
						const float BeforeMax = MaxBeforeJoin[Owned];
						const float BeforeFraction = FractionBeforeJoin[Owned];
						const float NowFraction = Owned->GetMaxHealth() > 0.0f
							? Owned->GetHealth() / Owned->GetMaxHealth() : 0.0f;
						bLeaveStateOk = bLeaveStateOk && Owned->GetAppliedCoopPlayers() == 1
							&& FMath::IsNearlyEqual(Owned->GetMaxHealth(), BeforeMax, 1.0f)
							&& FMath::IsNearlyEqual(NowFraction, BeforeFraction, 0.01f);
					}
					const bool bLeaveDeadOk = !DeadJoinEscort->IsAlive() && DeadJoinEscort->GetHealth() <= 0.0f
						&& DeadJoinEscort->GetAppliedCoopPlayers() == 1
						&& FMath::IsNearlyEqual(DeadJoinEscort->GetMaxHealth(), DeadMaxBeforeJoin, 1.0f);

					Check(bJoinStateOk && bJoinDeadOk && bLeaveStateOk && bLeaveDeadOk,
						TEXT("a join then leave during a boss fight keeps boss phase, enemy health and dead enemies"),
						FString::Printf(TEXT("players %d -> %d -> %d, boss phase=%s health %.0f -> %.0f -> %.0f, living enemies checked %d -> %d (encounter living=%d remaining=%d), dead alive=%d health=%.1f maxHealth %.0f -> %.0f -> %.0f, ok join=%d joindead=%d leave=%d leavedead=%d"),
							1, PlayersOnJoin, PlayersOnLeave, *UEnum::GetValueAsString(JoinBoss->GetBossPhase()),
							MaxBeforeJoin[JoinBoss], MaxBeforeJoin[JoinBoss] * DistanceHealthRatio, JoinBoss->GetMaxHealth(),
							JoinedLivingChecked, LeftLivingChecked, EncounterLivingBeforeJoin, JoinEncounter->GetRemainingEnemies(),
							DeadJoinEscort->IsAlive() ? 1 : 0, DeadJoinEscort->GetHealth(), DeadMaxBeforeJoin,
							DeadMaxBeforeJoin * DistanceHealthRatio, DeadJoinEscort->GetMaxHealth(),
							bJoinStateOk ? 1 : 0, bJoinDeadOk ? 1 : 0, bLeaveStateOk ? 1 : 0, bLeaveDeadOk ? 1 : 0));

					// The same player reconnects during the same boss fight.
					JoinGameMode->SetPlayerCountOverrideForTest(2);
					JoinGameMode->RefreshEnemyCoopScaling();
					JoinEncounter->Tick(0.0f);
					const int32 PlayersOnReconnect = JoinGameMode->CountConnectedPlayers();
					bool bReconnectOk = PlayersOnReconnect == 2 && JoinBoss->IsAlive()
						&& JoinBoss->GetBossPhase() == BossPhaseBeforeJoin
						&& JoinBoss->GetBossPhase() == ESRBossPhase::Phase2
						&& JoinBoss->GetAppliedCoopPlayers() == 2
						&& JoinEncounter->IsBossWave() && JoinEncounter->IsBossActive()
						&& JoinEncounter->GetRemainingEnemies() == EncounterLivingBeforeJoin
						&& CountJoinEncounterLiving() == EncounterLivingBeforeJoin;
					int32 ReconnectLivingChecked = 0;
					for (ASREnemyCharacter* Owned : SoloAlive)
					{
						if (!IsValid(Owned) || !Owned->IsAlive())
						{
							bReconnectOk = false;
							continue;
						}
						++ReconnectLivingChecked;
						const float BeforeMax = MaxBeforeJoin[Owned];
						const float BeforeFraction = FractionBeforeJoin[Owned];
						const float NowFraction = Owned->GetMaxHealth() > 0.0f
							? Owned->GetHealth() / Owned->GetMaxHealth() : 0.0f;
						bReconnectOk = bReconnectOk && Owned->GetAppliedCoopPlayers() == 2
							&& FMath::IsNearlyEqual(Owned->GetMaxHealth(), BeforeMax * DistanceHealthRatio, 1.0f)
							&& FMath::IsNearlyEqual(NowFraction, BeforeFraction, 0.01f);
					}
					const bool bReconnectDeadOk = !DeadJoinEscort->IsAlive() && DeadJoinEscort->GetHealth() <= 0.0f
						&& DeadJoinEscort->GetAppliedCoopPlayers() == 2
						&& FMath::IsNearlyEqual(DeadJoinEscort->GetMaxHealth(), DeadMaxBeforeJoin * DistanceHealthRatio, 1.0f);
					Check(bReconnectOk && bReconnectDeadOk,
						TEXT("a reconnect during a boss fight keeps boss phase, enemy health and count, and dead enemies"),
						FString::Printf(TEXT("players=%d boss alive=%d phase=%s health=%.0f expected=%.0f, living %d/%d remaining=%d, dead alive=%d health=%.1f maxHealth=%.0f expected=%.0f"),
							PlayersOnReconnect, JoinBoss->IsAlive() ? 1 : 0, *UEnum::GetValueAsString(JoinBoss->GetBossPhase()),
							JoinBoss->GetMaxHealth(), MaxBeforeJoin[JoinBoss] * DistanceHealthRatio, ReconnectLivingChecked,
							EncounterLivingBeforeJoin, JoinEncounter->GetRemainingEnemies(),
							DeadJoinEscort->IsAlive() ? 1 : 0, DeadJoinEscort->GetHealth(), DeadJoinEscort->GetMaxHealth(),
							DeadMaxBeforeJoin * DistanceHealthRatio));

					// All Marines die during the boss phase: failure state, no clear reward.
					const int32 JoinClearedBeforeDefeat = JoinGameMode->GetClearedEncounterCount();
					const int32 JoinRemainingBeforeDefeat = JoinEncounter->GetRemainingEnemies();
					const float JoinBossFractionBeforeDefeat = JoinEncounter->GetBossHealthFraction();
					const bool bJoinBossAliveBeforeDefeat = JoinBoss->IsAlive();
					JoinEncounter->SetNoLivingMarinesForTest(true);
					JoinEncounter->Tick(0.0f);
					JoinEncounter->Tick(0.0f);
					const bool bBossDefeatOk = JoinEncounter->IsEncounterDefeated()
						&& JoinEncounter->GetEncounterState() == ESRAlienEncounterState::Defeated
						&& !JoinEncounter->IsEncounterActive() && !JoinEncounter->IsBossActive()
						&& JoinEncounter->GetRemainingEnemies() == JoinRemainingBeforeDefeat
						&& FMath::IsNearlyEqual(JoinEncounter->GetBossHealthFraction(), JoinBossFractionBeforeDefeat, 0.001f)
						&& JoinBoss->IsAlive() == bJoinBossAliveBeforeDefeat
						&& JoinGameMode->GetClearedEncounterCount() == JoinClearedBeforeDefeat;
					JoinEncounter->SetNoLivingMarinesForTest(false);
					Check(bBossDefeatOk,
						TEXT("all Marines dying during a boss phase sets the encounter defeat state"),
						FString::Printf(TEXT("state=%s defeated=%d active=%d bossActive=%d remaining=%d before=%d bossFraction=%.3f before=%.3f clearedUnchanged=%d"),
							*UEnum::GetValueAsString(JoinEncounter->GetEncounterState()),
							JoinEncounter->IsEncounterDefeated() ? 1 : 0, JoinEncounter->IsEncounterActive() ? 1 : 0,
							JoinEncounter->IsBossActive() ? 1 : 0, JoinEncounter->GetRemainingEnemies(), JoinRemainingBeforeDefeat,
							JoinEncounter->GetBossHealthFraction(), JoinBossFractionBeforeDefeat,
							JoinGameMode->GetClearedEncounterCount() == JoinClearedBeforeDefeat ? 1 : 0));
				}
				else
				{
					Check(false, TEXT("a join then leave during a boss fight keeps boss phase, enemy health and dead enemies"),
						FString::Printf(TEXT("boss wave setup failed: started=%d boss=%s escorts=%d"),
							bJoinEnteredBossWave ? 1 : 0, JoinBoss ? TEXT("yes") : TEXT("no"), JoinEscorts.Num()));
				}
				JoinGameMode->SetPlayerCountOverrideForTest(0);
			}
			else
			{
				Check(false, TEXT("a join then leave during a boss fight keeps boss phase, enemy health and dead enemies"),
					FString::Printf(TEXT("spawner=%s gameMode=%s marine=%s"), JoinEncounter ? TEXT("yes") : TEXT("no"),
						JoinGameMode ? TEXT("yes") : TEXT("no"), JoinMarine ? TEXT("yes") : TEXT("no")));
			}
			if (JoinWorld)
			{
				TArray<ASREnemyCharacter*> JoinOwnedToDestroy;
				for (TActorIterator<ASREnemyCharacter> It(JoinWorld); It; ++It)
				{
					if (IsValid(*It) && !PreexistingEnemies.Contains(*It))
					{
						JoinOwnedToDestroy.Add(*It);
					}
				}
				for (ASREnemyCharacter* Owned : JoinOwnedToDestroy)
				{
					Owned->Destroy();
				}
			}
			if (JoinEncounter) { JoinEncounter->Destroy(); }
		}

		// Every wave type, including the boss wave, uses the same safe-spot check: no spawn
		// inside a wall or cover, on a blocked path, on top of a player, or close to another enemy.
		{
			UWorld* WaveSafeWorld = GetWorld();
			ASRGameMode* WaveSafeGameMode = WaveSafeWorld ? Cast<ASRGameMode>(WaveSafeWorld->GetAuthGameMode()) : nullptr;
			APlayerController* WaveSafePC = UGameplayStatics::GetPlayerController(this, 0);
			ASRMarineCharacter* WaveSafeMarine = WaveSafePC ? Cast<ASRMarineCharacter>(WaveSafePC->GetPawn()) : nullptr;
			FActorSpawnParameters WaveSafeSpawnParams;
			WaveSafeSpawnParams.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
			TSet<ASREnemyCharacter*> WaveSafePreexisting;
			if (WaveSafeWorld)
			{
				for (TActorIterator<ASREnemyCharacter> It(WaveSafeWorld); It; ++It)
				{
					WaveSafePreexisting.Add(*It);
				}
			}
			ASRAlienWaveSpawner* WaveSafeEncounter = WaveSafeWorld ? WaveSafeWorld->SpawnActor<ASRAlienWaveSpawner>(
				ASRAlienWaveSpawner::StaticClass(), FVector::ZeroVector, FRotator::ZeroRotator, WaveSafeSpawnParams) : nullptr;
			if (WaveSafeEncounter && WaveSafeGameMode && WaveSafeMarine && WaveSafeMarine->IsAlive())
			{
				WaveSafeMarine->SetActorLocation(FVector(-1500.0f, -1600.0f, WaveSafeMarine->GetActorLocation().Z),
					false, nullptr, ETeleportType::TeleportPhysics);
				const FVector MarineStart = WaveSafeMarine->GetActorLocation();
				const float BaseYaw = WaveSafeMarine->GetControlRotation().Yaw;
				// A cover wall at 350 cm on the base yaw, and a second Marine on the first
				// candidate spot in front, force the safe-spot check to pick other spots.
				ASRCoverActor* WaveSafeCover = WaveSafeWorld->SpawnActor<ASRCoverActor>(ASRCoverActor::StaticClass(),
					FVector(MarineStart.X, MarineStart.Y, MarineStart.Z - 90.0f) + FRotator(0.0f, BaseYaw, 0.0f).Vector().GetSafeNormal2D() * 350.0f,
					FRotator::ZeroRotator, WaveSafeSpawnParams);
				if (WaveSafeCover)
				{
					WaveSafeCover->CoverHeight = 220.0f;
					WaveSafeCover->CoverHalfWidth = 150.0f;
					WaveSafeCover->CoverDepth = 60.0f;
					WaveSafeCover->RebuildCoverMesh();
				}
				ASRMarineCharacter* WaveSafeDummy = WaveSafeWorld->SpawnActor<ASRMarineCharacter>(ASRMarineCharacter::StaticClass(),
					FVector(MarineStart.X, MarineStart.Y, MarineStart.Z) + FRotator(0.0f, BaseYaw + 30.0f, 0.0f).Vector().GetSafeNormal2D() * 350.0f,
					FRotator::ZeroRotator, WaveSafeSpawnParams);
				WaveSafeEncounter->InterWaveDelay = 0.0f;
				WaveSafeEncounter->FirstAttackDelay = 10.0f;
				WaveSafeGameMode->SetPlayerCountOverrideForTest(1);
				const bool bWaveSafeStarted = WaveSafeEncounter->StartEncounter(WaveSafeMarine);
				int32 WaveSafeTotal = 0;
				int32 WaveSafeOkCount = 0;
				int32 WaveOverlapBlocked = 0;
				int32 WavePathBlocked = 0;
				int32 WaveNearPawn = 0;
				int32 WaveNearEnemy = 0;
				int32 WavesStarted = 0;
				int32 WavesSafe = 0;
				TArray<FString> WaveSummary;
				const int32 WaveCount = WaveSafeEncounter->GetWaveCount();
				for (int32 WaveIndex = 0; WaveIndex < WaveCount; ++WaveIndex)
				{
					if (WaveIndex > 0)
					{
						// Clear the previous wave, advance the encounter, and start the next wave type.
						for (TActorIterator<ASREnemyCharacter> It(WaveSafeWorld); It; ++It)
						{
							if (IsValid(*It) && It->IsAlive() && It->GetEncounterSpawner() == WaveSafeEncounter)
							{
								It->TakeDamage(It->GetMaxHealth() * 20.0f + 1000.0f, FDamageEvent(), nullptr, nullptr);
							}
						}
						WaveSafeEncounter->Tick(0.0f);
						WaveSafeEncounter->Tick(0.0f);
					}
					const bool bWaveStarted = bWaveSafeStarted
						&& WaveSafeEncounter->GetEncounterState() == ESRAlienEncounterState::InWave
						&& WaveSafeEncounter->GetCurrentWaveIndex() == WaveIndex
						&& WaveSafeEncounter->GetCurrentWaveNumber() == WaveIndex + 1;
					const bool bBossTypeOk = WaveIndex == WaveCount - 1
						? WaveSafeEncounter->IsBossWave() && WaveSafeEncounter->IsBossActive()
						: !WaveSafeEncounter->IsBossWave();
					TArray<ASREnemyCharacter*> WaveSafeEnemies;
					for (TActorIterator<ASREnemyCharacter> It(WaveSafeWorld); It; ++It)
					{
						if (IsValid(*It) && It->IsAlive() && It->GetEncounterSpawner() == WaveSafeEncounter)
						{
							WaveSafeEnemies.Add(*It);
						}
					}
					int32 WaveSafeThisWave = 0;
					for (ASREnemyCharacter* WaveEnemy : WaveSafeEnemies)
					{
						++WaveSafeTotal;
						FCollisionQueryParams SafeParams(SCENE_QUERY_STAT(SRUtilityWaveSpawnSafe), false, WaveEnemy);
						for (TActorIterator<APawn> PawnIt(WaveSafeWorld); PawnIt; ++PawnIt)
						{
							SafeParams.AddIgnoredActor(*PawnIt);
						}
						const UCapsuleComponent* EnemyCapsule = WaveEnemy->GetCapsuleComponent();
						const float EnemyRadius = EnemyCapsule ? EnemyCapsule->GetScaledCapsuleRadius() : 42.0f;
						const float EnemyHalfHeight = EnemyCapsule ? EnemyCapsule->GetScaledCapsuleHalfHeight() : 96.0f;
						const bool bOverlapBlocked = WaveSafeWorld->OverlapBlockingTestByChannel(WaveEnemy->GetActorLocation(),
							FQuat::Identity, ECC_Visibility, FCollisionShape::MakeCapsule(EnemyRadius, EnemyHalfHeight), SafeParams);
						FHitResult PathHit;
						const bool bPathBlocked = WaveSafeWorld->LineTraceSingleByChannel(PathHit,
							WaveSafeMarine->GetActorLocation() + FVector(0.0f, 0.0f, 35.0f),
							WaveEnemy->GetActorLocation() + FVector(0.0f, 0.0f, 35.0f), ECC_Visibility, SafeParams);
						bool bPawnTooClose = false;
						for (const ASRMarineCharacter* OtherMarine : { WaveSafeMarine, WaveSafeDummy })
						{
							if (OtherMarine && FVector::Dist2D(OtherMarine->GetActorLocation(), WaveEnemy->GetActorLocation())
								< EnemyRadius + OtherMarine->GetSimpleCollisionRadius() + 25.0f)
							{
								bPawnTooClose = true;
							}
						}
						bool bEnemyTooClose = false;
						for (const ASREnemyCharacter* OtherEnemy : WaveSafeEnemies)
						{
							if (OtherEnemy != WaveEnemy && FVector::Dist2D(OtherEnemy->GetActorLocation(), WaveEnemy->GetActorLocation()) < 130.0f)
							{
								bEnemyTooClose = true;
							}
						}
						if (bOverlapBlocked) { ++WaveOverlapBlocked; }
						if (bPathBlocked) { ++WavePathBlocked; }
						if (bPawnTooClose) { ++WaveNearPawn; }
						if (bEnemyTooClose) { ++WaveNearEnemy; }
						if (!bOverlapBlocked && !bPathBlocked && !bPawnTooClose && !bEnemyTooClose)
						{
							++WaveSafeOkCount;
							++WaveSafeThisWave;
						}
					}
					const int32 ExpectedWaveCount = WaveSafeEncounter->GetScaledWaveEnemyCount(WaveIndex);
					const bool bWaveOk = bWaveStarted && bBossTypeOk
						&& WaveSafeEnemies.Num() == ExpectedWaveCount
						&& WaveSafeThisWave == WaveSafeEnemies.Num();
					if (bWaveStarted) { ++WavesStarted; }
					if (bWaveOk) { ++WavesSafe; }
					WaveSummary.Add(FString::Printf(TEXT("%s=%d/%d%s"), *WaveSafeEncounter->GetCurrentWaveName(),
						WaveSafeThisWave, ExpectedWaveCount, WaveSafeEncounter->IsBossWave() ? TEXT(" boss") : TEXT("")));
				}
				const bool bAllWavesOk = bWaveSafeStarted && WaveCount == 3 && WavesStarted == WaveCount
					&& WavesSafe == WaveCount && WaveSafeTotal > 0 && WaveSafeOkCount == WaveSafeTotal;
				Check(bAllWavesOk && WaveSafeCover && WaveSafeDummy,
					TEXT("every wave type spawns safely and avoids walls, cover, blocked paths, players and other enemies"),
					FString::Printf(TEXT("started=%d waves=%d safeWaves=%d/%d cover=%s dummy=%s enemies=%d safe=%d (overlap %d, blocked path %d, near pawn %d, near enemy %d) [%s]"),
						bWaveSafeStarted ? 1 : 0, WavesStarted, WavesSafe, WaveCount, WaveSafeCover ? TEXT("yes") : TEXT("no"),
						WaveSafeDummy ? TEXT("yes") : TEXT("no"), WaveSafeTotal, WaveSafeOkCount,
						WaveOverlapBlocked, WavePathBlocked, WaveNearPawn, WaveNearEnemy, *FString::Join(WaveSummary, TEXT(", "))));
				WaveSafeGameMode->SetPlayerCountOverrideForTest(0);
				if (WaveSafeDummy) { WaveSafeDummy->Destroy(); }
				if (WaveSafeCover) { WaveSafeCover->Destroy(); }
			}
			else
			{
				Check(false, TEXT("every wave type spawns safely and avoids walls, cover, blocked paths, players and other enemies"),
					FString::Printf(TEXT("spawner=%s gameMode=%s marine=%s"), WaveSafeEncounter ? TEXT("yes") : TEXT("no"),
						WaveSafeGameMode ? TEXT("yes") : TEXT("no"), WaveSafeMarine ? TEXT("yes") : TEXT("no")));
			}
			if (WaveSafeWorld)
			{
				TArray<ASREnemyCharacter*> WaveSafeToDestroy;
				for (TActorIterator<ASREnemyCharacter> It(WaveSafeWorld); It; ++It)
				{
					if (IsValid(*It) && !WaveSafePreexisting.Contains(*It))
					{
						WaveSafeToDestroy.Add(*It);
					}
				}
				for (ASREnemyCharacter* Owned : WaveSafeToDestroy)
				{
					Owned->Destroy();
				}
			}
			if (WaveSafeEncounter) { WaveSafeEncounter->Destroy(); }
		}


		// Advance scales up with distance while Suppress scales down. Because TargetDistance
		// is normalized by awareness range, the crossover moves with difficulty. Check the
		// actual crossover in every mode, then check one target below it and one above it.
		for (const ESRDifficultyMode Mode : Modes)
		{
			Enemy->ApplyDifficultyMode(Mode);
			USRUtilityBrainComponent* Brain = Enemy->GetUtilityBrain();
			const float MaxRange = Brain->Context.MaxRange;
			FSRUtilityContext ThresholdContext;
			ThresholdContext.MaxRange = MaxRange;
			auto EvaluateAt = [&Defaults, &ThresholdContext, Brain](float Distance, float& OutAdvance, float& OutSuppress,
				FSRUtilitySelection& OutSelection)
			{
				const TArray<FSRUtilityTarget> Targets = { MakeTarget(TEXT("Marine"), Distance, 1.0f, 1.0f, false) };
				OutSelection = Brain->EvaluateSelection(ThresholdContext, Targets);
				OutAdvance = 0.0f;
				OutSuppress = 0.0f;
				for (const FSRUtilityDecisionScore& Score : OutSelection.DecisionScores)
				{
					if (Score.DecisionId == TEXT("advance")) { OutAdvance = Score.BestScore; }
					if (Score.DecisionId == TEXT("suppress")) { OutSuppress = Score.BestScore; }
				}
			};

			float LowAdvance = 0.0f, LowSuppress = 0.0f, HighAdvance = 0.0f, HighSuppress = 0.0f;
			FSRUtilitySelection LowSelection, HighSelection;
			EvaluateAt(0.0f, LowAdvance, LowSuppress, LowSelection);
			EvaluateAt(MaxRange, HighAdvance, HighSuppress, HighSelection);
			float Low = 0.0f;
			float High = MaxRange;
			for (int32 Step = 0; Step < 40; ++Step)
			{
				const float Mid = (Low + High) * 0.5f;
				float MidAdvance = 0.0f, MidSuppress = 0.0f;
				FSRUtilitySelection MidSelection;
				EvaluateAt(Mid, MidAdvance, MidSuppress, MidSelection);
				if (MidAdvance > MidSuppress) { High = Mid; }
				else { Low = Mid; }
			}
			const float Crossover = (Low + High) * 0.5f;
			const float CloseDistance = Crossover * 0.5f;
			const float LongDistance = Crossover + (MaxRange - Crossover) * 0.5f;
			float CloseAdvance = 0.0f, CloseSuppress = 0.0f, FarAdvance = 0.0f, FarSuppress = 0.0f;
			FSRUtilitySelection CloseSelection, FarSelection;
			EvaluateAt(CloseDistance, CloseAdvance, CloseSuppress, CloseSelection);
			EvaluateAt(LongDistance, FarAdvance, FarSuppress, FarSelection);

			Brain->TargetSamples = { MakeTarget(TEXT("Marine"), CloseDistance, 1.0f, 1.0f, false) };
			const FSRUtilitySelection CloseBrain = Enemy->EvaluateDecisionNow();
			Brain->TargetSamples = { MakeTarget(TEXT("Marine"), LongDistance, 1.0f, 1.0f, false) };
			const FSRUtilitySelection LongBrain = Enemy->EvaluateDecisionNow();

			const bool bCloseSuppress = LowSuppress > LowAdvance && LowSelection.ActionId == TEXT("suppress")
				&& CloseSuppress > CloseAdvance && CloseSelection.ActionId == TEXT("suppress")
				&& CloseBrain.bValid && CloseBrain.ActionId == TEXT("suppress");
			const bool bLongAdvance = HighAdvance > HighSuppress && HighSelection.ActionId == TEXT("advance")
				&& FarAdvance > FarSuppress && FarSelection.ActionId == TEXT("advance")
				&& LongBrain.bValid && LongBrain.ActionId == TEXT("advance");
			Check(bCloseSuppress && bLongAdvance && Crossover > 0.0f && Crossover < MaxRange,
				FString::Printf(TEXT("Advance/Suppress threshold in %s"), *UEnum::GetValueAsString(Mode)),
				FString::Printf(TEXT("awareness=%.0f cm threshold=%.0f cm close=%.0f cm suppress %.3f>%.3f action=%s brain=%s long=%.0f cm advance %.3f>%.3f action=%s brain=%s"),
					MaxRange, Crossover, CloseDistance, CloseSuppress, CloseAdvance,
					*CloseSelection.ActionId.ToString(), *CloseBrain.ActionId.ToString(),
					LongDistance, FarAdvance, FarSuppress,
					*FarSelection.ActionId.ToString(), *LongBrain.ActionId.ToString()));

			// Long range is relative to awareness, never a fixed distance. In Nightmare
			// (6000 cm awareness, 3429 cm crossover) fixed 3000 cm must select Suppress.
			const float FixedDistance = 3000.0f;
			float FixedAdvance = 0.0f, FixedSuppress = 0.0f;
			FSRUtilitySelection FixedSelection;
			EvaluateAt(FixedDistance, FixedAdvance, FixedSuppress, FixedSelection);
			const bool bFixedOnLongSide = FixedDistance > Crossover;
			const FString ExpectedAction = bFixedOnLongSide ? TEXT("advance") : TEXT("suppress");
			Check(FixedSelection.bValid && FixedSelection.ActionId == ExpectedAction
					&& (bFixedOnLongSide ? FixedAdvance > FixedSuppress : FixedSuppress > FixedAdvance),
				FString::Printf(TEXT("fixed 3000 cm follows the awareness-relative threshold in %s"), *UEnum::GetValueAsString(Mode)),
				FString::Printf(TEXT("awareness=%.0f cm threshold=%.0f cm expected=%s action=%s advance=%.3f suppress=%.3f"),
					MaxRange, Crossover, *ExpectedAction, *FixedSelection.ActionId.ToString(), FixedAdvance, FixedSuppress));
		}
		Enemy->GetUtilityBrain()->TargetSamples.Reset();

		if (USRDifficultySubsystem* Difficulty = GetWorld() ? GetWorld()->GetSubsystem<USRDifficultySubsystem>() : nullptr)
		{
			const ESRDifficultyMode Original = Difficulty->GetDifficultyMode();
			Difficulty->SetDifficultyMode(ESRDifficultyMode::Nightmare);
			const bool bApplied = Enemy->GetAppliedDifficulty() == ESRDifficultyMode::Nightmare;
			Difficulty->SetDifficultyMode(Original);
			Check(bApplied && Enemy->GetAppliedDifficulty() == Original, TEXT("difficulty subsystem updates enemies when mode changes"),
				FString::Printf(TEXT("Nightmare applied=%s restored=%s"), bApplied ? TEXT("yes") : TEXT("no"),
					*UEnum::GetValueAsString(Enemy->GetAppliedDifficulty())));

			TArray<ESRDifficultyMode> CycleModes;
			bool bCycleApplied = true;
			for (int32 Step = 0; Step < 4; ++Step)
			{
				const ESRDifficultyMode Next = Difficulty->CycleDifficultyMode();
				CycleModes.Add(Next);
				bCycleApplied = bCycleApplied && Enemy->GetAppliedDifficulty() == Next;
			}
			bool bCycleOrder = CycleModes.Num() == 4;
			for (int32 Step = 0; Step < 4 && bCycleOrder; ++Step)
			{
				bCycleOrder = CycleModes[Step] == static_cast<ESRDifficultyMode>((static_cast<uint8>(Original) + Step + 1) % 4);
			}
			Check(bCycleApplied && bCycleOrder && Difficulty->GetDifficultyMode() == Original,
				TEXT("in-play difficulty cycle visits all four modes in order"),
				FString::Printf(TEXT("start %s, cycle %s, %s, %s, %s, updated enemies=%s"),
					*UEnum::GetValueAsString(Original), *UEnum::GetValueAsString(CycleModes[0]),
					*UEnum::GetValueAsString(CycleModes[1]), *UEnum::GetValueAsString(CycleModes[2]),
					*UEnum::GetValueAsString(CycleModes[3]), bCycleApplied ? TEXT("yes") : TEXT("no")));
		}
		else
		{
			Check(false, TEXT("difficulty subsystem is present"), TEXT("world has no USRDifficultySubsystem"));
		}

		{
			ASRGameMode* GameMode = Cast<ASRGameMode>(GetWorld() ? GetWorld()->GetAuthGameMode() : nullptr);
			APlayerController* PC = UGameplayStatics::GetPlayerController(this, 0);
			ASRMarineCharacter* PlayerMarine = PC ? Cast<ASRMarineCharacter>(PC->GetPawn()) : nullptr;
			int32 EnemiesBefore = 0;
			for (TActorIterator<ASREnemyCharacter> It(GetWorld()); It; ++It)
			{
				++EnemiesBefore;
			}
			ASREnemyCharacter* SpawnedEnemy = GameMode ? GameMode->SpawnEnemyNear(PlayerMarine) : nullptr;
			int32 EnemiesAfter = 0;
			for (TActorIterator<ASREnemyCharacter> It(GetWorld()); It; ++It)
			{
				++EnemiesAfter;
			}
			const USRDifficultySubsystem* Difficulty = GetWorld() ? GetWorld()->GetSubsystem<USRDifficultySubsystem>() : nullptr;
			const float SpawnDistance = SpawnedEnemy && PlayerMarine ? FVector::Dist(SpawnedEnemy->GetActorLocation(), PlayerMarine->GetActorLocation()) : -1.0f;
			Check(SpawnedEnemy != nullptr && EnemiesAfter == EnemiesBefore + 1 && SpawnDistance <= 500.0f
				&& Difficulty && SpawnedEnemy->GetAppliedDifficulty() == Difficulty->GetDifficultyMode(),
				TEXT("in-play enemy spawn creates a nearby enemy at the active difficulty"),
				FString::Printf(TEXT("enemies %d to %d, spawn distance %.0f cm, difficulty %s"),
					EnemiesBefore, EnemiesAfter, SpawnDistance,
					SpawnedEnemy ? *UEnum::GetValueAsString(SpawnedEnemy->GetAppliedDifficulty()) : TEXT("none")));
			if (SpawnedEnemy)
			{
				SpawnedEnemy->Destroy();
			}
		}

		// Hearing: place the enemy in the open, report a noise, and let it walk to the noise.
		// Fixed sample targets are used here, so real Marines must not add targets.
		if (USRUtilityBrainComponent* HearingBrain = Enemy->GetUtilityBrain())
		{
			HearingBrain->bAutoFindPlayerMarines = false;
		}
		Enemy->ApplyDifficultyMode(ESRDifficultyMode::Medium);
		const FVector OpenStart(-300.0f, 500.0f, 120.0f);
		Enemy->SetActorLocation(OpenStart, false, nullptr, ETeleportType::TeleportPhysics);
		HearingNoiseLocation = FVector(-300.0f, 900.0f, 120.0f);
		HearingInitialDistance = FVector::Dist2D(Enemy->GetActorLocation(), HearingNoiseLocation);
		HearingMinDistance = HearingInitialDistance;

		ASREnemyCharacter::ReportNoise(GetWorld(), HearingNoiseLocation, 100.0f, nullptr);
		Check(!Enemy->IsInvestigatingNoise(), TEXT("enemy ignores a noise out of range"),
			FString::Printf(TEXT("noise radius 100 cm, distance %.0f cm, hearing range %.0f cm"),
				HearingInitialDistance, Enemy->GetHearingRange()));

		ASREnemyCharacter::ReportNoise(GetWorld(), HearingNoiseLocation, 4000.0f, nullptr);
		const bool bHeard = Enemy->IsInvestigatingNoise();
		const FVector HeardLocation = Enemy->GetHeardNoiseLocation();
		const float ContextNoise = Enemy->GetUtilityBrain() ? Enemy->GetUtilityBrain()->Context.HeardNoise : 0.0f;
		Check(bHeard && FVector::Dist(HeardLocation, HearingNoiseLocation) <= 1.0f && ContextNoise >= 0.99f,
			TEXT("enemy hears a noise and records its location"),
			FString::Printf(TEXT("investigating=%d location=%s distance %.0f cm, context noise %.2f, hearing range %.0f cm"),
				bHeard ? 1 : 0, *HeardLocation.ToCompactString(), HearingInitialDistance, ContextNoise, Enemy->GetHearingRange()));

		const FSRUtilitySelection HearingSelection = Enemy->EvaluateDecisionNow();
		Check(HearingSelection.bValid && HearingSelection.ActionId == TEXT("investigate")
			&& Enemy->CurrentActionId == TEXT("investigate"),
			TEXT("Utility decision chooses Investigate after hearing a noise"),
			FString::Printf(TEXT("action=%s target=%s score=%.3f"), *HearingSelection.ActionId.ToString(),
				*HearingSelection.TargetId.ToString(), HearingSelection.Score));
		HearingEnemy = Enemy;
	}

	// Saved Marine profile (M5): one versioned record for unlocks, loadout, XP, rank,
	// skill points, and currency. Every change saves at once, and startup loads it.
	{
		FSRMarineProfileStore& ProfileStore = FSRMarineProfileStore::Get();
		ProfileStore.ResetForTest(true);
		const bool bUnlockA = ProfileStore.GrantUnlock(TEXT("Profile_UnlockA"));
		const bool bUnlockB = ProfileStore.GrantUnlock(TEXT("Profile_UnlockB"));
		const bool bDuplicateUnlock = ProfileStore.GrantUnlock(TEXT("Profile_UnlockA"));
		const bool bLoadoutChanged = ProfileStore.SetLoadout(2, TEXT("Heavy"), TEXT("Profile_Palette"), TEXT("breach_shotgun"));
		const bool bExperienceChanged = ProfileStore.AddExperience(350);
		const bool bCurrencyChanged = ProfileStore.AddCurrency(120);
		TArray<FString> FileLines;
		const bool bSavedBeforeReload = FPaths::FileExists(ProfileStore.GetSavePath())
			&& FFileHelper::LoadFileToStringArray(FileLines, *ProfileStore.GetSavePath()) && FileLines.Contains(TEXT("Unlock=Profile_UnlockA"));
		ProfileStore.ReloadForTest();
		const FSRMarineProfile& Loaded = ProfileStore.GetProfile();
		const bool bRoundTripOk = bUnlockA && bUnlockB && !bDuplicateUnlock && bLoadoutChanged
			&& bExperienceChanged && bCurrencyChanged && bSavedBeforeReload
			&& Loaded.Version == FSRMarineProfile::CurrentVersion && Loaded.IsValid()
			&& Loaded.Unlocks.Num() == 2 && Loaded.Unlocks.Contains(TEXT("Profile_UnlockA"))
			&& Loaded.Unlocks.Contains(TEXT("Profile_UnlockB"))
			&& Loaded.LoadoutPreset == 2 && Loaded.OutfitId == FName(TEXT("Heavy"))
			&& Loaded.PaletteId == FName(TEXT("Profile_Palette"))
			&& Loaded.WeaponId == FName(TEXT("breach_shotgun"))
			&& Loaded.Experience == 350 && Loaded.Rank == 3 && Loaded.SkillPoints == 2
			&& Loaded.Currency == 120;
		Check(bRoundTripOk, TEXT("Marine profile saves on change and round-trips all fields"),
			FString::Printf(TEXT("version=%d unlocks=%d loadout=%d outfit=%s palette=%s weapon=%s xp=%d rank=%d skill=%d currency=%d savedBeforeReload=%d"),
				Loaded.Version, Loaded.Unlocks.Num(), Loaded.LoadoutPreset, *Loaded.OutfitId.ToString(),
				*Loaded.PaletteId.ToString(), *Loaded.WeaponId.ToString(), Loaded.Experience, Loaded.Rank, Loaded.SkillPoints, Loaded.Currency,
				bSavedBeforeReload ? 1 : 0));

		ProfileStore.ResetForTest(true);
		ProfileStore.ReloadForTest();
		const FSRMarineProfile& Missing = ProfileStore.GetProfile();
		const bool bMissingOk = Missing.Version == FSRMarineProfile::CurrentVersion && Missing.IsValid()
			&& Missing.Unlocks.Num() == 0 && Missing.LoadoutPreset == 1
			&& Missing.OutfitId.IsNone() && Missing.PaletteId.IsNone() && Missing.WeaponId.IsNone()
			&& Missing.Experience == 0 && Missing.Rank == 1 && Missing.SkillPoints == 0 && Missing.Currency == 0;
		Check(bMissingOk, TEXT("missing Marine profile file loads the default profile"),
			FString::Printf(TEXT("exists=%d version=%d xp=%d rank=%d skill=%d currency=%d unlocks=%d"),
				FPaths::FileExists(ProfileStore.GetSavePath()) ? 1 : 0, Missing.Version, Missing.Experience,
				Missing.Rank, Missing.SkillPoints, Missing.Currency, Missing.Unlocks.Num()));

		ProfileStore.ResetForTest(true);
		FFileHelper::SaveStringToFile(TEXT("Version=99\nExperience=notanumber\nGarbage line\n"), *ProfileStore.GetSavePath());
		ProfileStore.ReloadForTest();
		const FSRMarineProfile& Corrupt = ProfileStore.GetProfile();
		const bool bCorruptOk = Corrupt.Version == FSRMarineProfile::CurrentVersion && Corrupt.IsValid()
			&& Corrupt.Unlocks.Num() == 0 && Corrupt.Experience == 0 && Corrupt.Rank == 1
			&& Corrupt.SkillPoints == 0 && Corrupt.Currency == 0;
		Check(bCorruptOk, TEXT("corrupt Marine profile file loads the default profile"),
			FString::Printf(TEXT("version=%d xp=%d rank=%d skill=%d currency=%d unlocks=%d"),
				Corrupt.Version, Corrupt.Experience, Corrupt.Rank, Corrupt.SkillPoints, Corrupt.Currency, Corrupt.Unlocks.Num()));

		// Skill tree: prereq, point spend, rank cap and saved ranks.
		ProfileStore.ResetForTest(true);
		const bool bPrereqRejected = !ProfileStore.PurchaseSkill(TEXT("conditioning"));
		const bool bSkillXp = ProfileStore.AddExperience(700);
		const bool bVitality = ProfileStore.PurchaseSkill(TEXT("vitality"));
		const bool bConditioning = ProfileStore.PurchaseSkill(TEXT("conditioning"));
		const bool bFirepower = ProfileStore.PurchaseSkill(TEXT("firepower"));
		const bool bScavenger = ProfileStore.PurchaseSkill(TEXT("scavenger"));
		const bool bNoPointsRejected = !ProfileStore.PurchaseSkill(TEXT("firepower"));
		const bool bUnknownSkillRejected = !ProfileStore.PurchaseSkill(TEXT("not_a_skill"));
		ProfileStore.ReloadForTest();
		const FSRMarineProfile& SkillProfile = ProfileStore.GetProfile();
		const bool bSkillTreeOk = bPrereqRejected && bSkillXp && bVitality && bConditioning && bFirepower
			&& bScavenger && bNoPointsRejected && bUnknownSkillRejected
			&& SkillProfile.IsValid() && SkillProfile.Experience == 700 && SkillProfile.Rank == 5
			&& SkillProfile.SkillPoints == 0
			&& SRMetaProgression::GetSkillRank(SkillProfile, TEXT("vitality")) == 1
			&& SRMetaProgression::GetSkillRank(SkillProfile, TEXT("conditioning")) == 1
			&& SRMetaProgression::GetSkillRank(SkillProfile, TEXT("firepower")) == 1
			&& SRMetaProgression::GetSkillRank(SkillProfile, TEXT("scavenger")) == 1;
		Check(bSkillTreeOk, TEXT("skill tree checks prerequisites, spends points and saves ranks"),
			FString::Printf(TEXT("xp=%d rank=%d skillPoints=%d ranks=%d/%d/%d/%d prereqRejected=%d noPointsRejected=%d"),
				SkillProfile.Experience, SkillProfile.Rank, SkillProfile.SkillPoints,
				SRMetaProgression::GetSkillRank(SkillProfile, TEXT("vitality")),
				SRMetaProgression::GetSkillRank(SkillProfile, TEXT("conditioning")),
				SRMetaProgression::GetSkillRank(SkillProfile, TEXT("firepower")),
				SRMetaProgression::GetSkillRank(SkillProfile, TEXT("scavenger")),
				bPrereqRejected ? 1 : 0, bNoPointsRejected ? 1 : 0));

		// Quartermaster: spend credits, unlock weapon and palette, keep IAP out of credit sales.
		ProfileStore.ResetForTest(true);
		ProfileStore.AddCurrency(150);
		const FSRQuartermasterItem* ScoutItem = SRMetaProgression::FindQuartermasterItem(TEXT("scout_carbine"));
		const FSRQuartermasterItem* PaletteItem = SRMetaProgression::FindQuartermasterItem(TEXT("AzureVanguard"));
		const bool bScoutUnlock = ScoutItem && ProfileStore.PurchaseUnlock(ScoutItem->UnlockId, ScoutItem->Cost);
		const bool bDuplicateRejected = ScoutItem && !ProfileStore.PurchaseUnlock(ScoutItem->UnlockId, ScoutItem->Cost);
		const bool bPaletteUnlock = PaletteItem && ProfileStore.PurchaseUnlock(PaletteItem->UnlockId, PaletteItem->Cost);
		const FSRQuartermasterItem* ExpensiveItem = SRMetaProgression::FindQuartermasterItem(TEXT("heavy_assault_cannon"));
		const bool bTooExpensiveRejected = ExpensiveItem && !ProfileStore.PurchaseUnlock(ExpensiveItem->UnlockId, ExpensiveItem->Cost);
		const bool bIapNotSold = !SRMetaProgression::FindQuartermasterItem(TEXT("ObsidianPrime"));
		ProfileStore.ReloadForTest();
		const FSRMarineProfile& StoreProfile = ProfileStore.GetProfile();
		const bool bQuartermasterOk = bScoutUnlock && bDuplicateRejected && bPaletteUnlock
			&& bTooExpensiveRejected && bIapNotSold && StoreProfile.IsValid()
			&& StoreProfile.Currency == 20
			&& StoreProfile.Unlocks.Contains(SRMetaProgression::MakeWeaponUnlockId(TEXT("scout_carbine")))
			&& StoreProfile.Unlocks.Contains(SRMetaProgression::MakePaletteUnlockId(TEXT("AzureVanguard")));
		Check(bQuartermasterOk, TEXT("Quartermaster spends credits, blocks duplicates and saves unlocks"),
			FString::Printf(TEXT("currency=%d unlocks=%d scout=%s palette=%s duplicateRejected=%d iapSold=%d"),
				StoreProfile.Currency, StoreProfile.Unlocks.Num(),
				StoreProfile.Unlocks.Contains(SRMetaProgression::MakeWeaponUnlockId(TEXT("scout_carbine"))) ? TEXT("yes") : TEXT("no"),
				StoreProfile.Unlocks.Contains(SRMetaProgression::MakePaletteUnlockId(TEXT("AzureVanguard"))) ? TEXT("yes") : TEXT("no"),
				bDuplicateRejected ? 1 : 0, bIapNotSold ? 0 : 1));
		ProfileStore.ResetForTest(true);
	}

	// Pre-deploy loadout screen: server validation reuses the armor preset, palette unlock and
	// weapon catalog systems, applies the choice and saves it in the Marine profile.
	{
		FSRMarineProfileStore& ProfileStore = FSRMarineProfileStore::Get();
		ProfileStore.ResetForTest(true);
		FActorSpawnParameters LoadoutSpawnParams;
		LoadoutSpawnParams.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
		ASRMarineCharacter* LoadoutMarine = GetWorld() ? GetWorld()->SpawnActor<ASRMarineCharacter>(
			ASRMarineCharacter::StaticClass(), FVector(5000.0f, 5000.0f, 300.0f), FRotator::ZeroRotator, LoadoutSpawnParams) : nullptr;
		const FName StarterPalette = USRCustomizationLibrary::GetStarterPaletteId();
		FString Error;
		const bool bValidAccepted = LoadoutMarine && LoadoutMarine->ValidateDeployLoadout(2, TEXT("marine_armor_heavy"), StarterPalette, TEXT("breach_shotgun"), Error);
		const bool bRejectPreset = LoadoutMarine && !LoadoutMarine->ValidateDeployLoadout(99, TEXT("marine_armor_heavy"), StarterPalette, TEXT("breach_shotgun"), Error);
		const bool bRejectOutfit = LoadoutMarine && !LoadoutMarine->ValidateDeployLoadout(0, TEXT("not_an_outfit"), StarterPalette, TEXT("breach_shotgun"), Error);
		const bool bRejectPalette = LoadoutMarine && !LoadoutMarine->ValidateDeployLoadout(0, TEXT("marine_armor_light"), TEXT("AzureVanguard"), TEXT("breach_shotgun"), Error);
		const bool bRejectWeapon = LoadoutMarine && !LoadoutMarine->ValidateDeployLoadout(0, TEXT("marine_armor_light"), StarterPalette, TEXT("not_a_weapon"), Error);
		Check(LoadoutMarine && bValidAccepted && bRejectPreset && bRejectOutfit && bRejectPalette && bRejectWeapon,
			TEXT("server validates deploy loadout preset, outfit, palette unlock and weapon"),
			FString::Printf(TEXT("valid=%d rejectPreset=%d rejectOutfit=%d rejectPalette=%d rejectWeapon=%d starter=%s"),
				bValidAccepted ? 1 : 0, bRejectPreset ? 1 : 0, bRejectOutfit ? 1 : 0, bRejectPalette ? 1 : 0, bRejectWeapon ? 1 : 0,
				*StarterPalette.ToString()));

		const bool bApplied = LoadoutMarine && LoadoutMarine->ApplyDeployLoadout(2, TEXT("marine_armor_heavy"), StarterPalette, TEXT("breach_shotgun"));
		const ASRWeaponBase* AppliedWeapon = LoadoutMarine ? LoadoutMarine->GetEquippedWeapon() : nullptr;
		const bool bStateApplied = bApplied && LoadoutMarine->GetArmorTier() == ESRArmorTier::Heavy
			&& LoadoutMarine->GetLoadoutOutfitId() == FName(TEXT("marine_armor_heavy"))
			&& LoadoutMarine->GetLoadoutPaletteId() == StarterPalette
			&& AppliedWeapon && AppliedWeapon->IsCatalogWeapon()
			&& AppliedWeapon->GetCatalogWeaponId() == FName(TEXT("breach_shotgun"));
		ProfileStore.ReloadForTest();
		const FSRMarineProfile& SavedLoadout = ProfileStore.GetProfile();
		const bool bChoiceSaved = SavedLoadout.LoadoutPreset == 2
			&& SavedLoadout.OutfitId == FName(TEXT("marine_armor_heavy"))
			&& SavedLoadout.PaletteId == StarterPalette
			&& SavedLoadout.WeaponId == FName(TEXT("breach_shotgun"));
		Check(bStateApplied && bChoiceSaved, TEXT("deploy loadout applies armor, outfit, palette and weapon and saves the choice"),
			FString::Printf(TEXT("applied=%d armor=%d outfit=%s palette=%s weapon=%s savedPreset=%d savedWeapon=%s"),
				bApplied ? 1 : 0, LoadoutMarine ? static_cast<int32>(LoadoutMarine->GetArmorTier()) : -1,
				LoadoutMarine ? *LoadoutMarine->GetLoadoutOutfitId().ToString() : TEXT("none"),
				LoadoutMarine ? *LoadoutMarine->GetLoadoutPaletteId().ToString() : TEXT("none"),
				AppliedWeapon ? *AppliedWeapon->GetCatalogWeaponId().ToString() : TEXT("none"),
				SavedLoadout.LoadoutPreset, *SavedLoadout.WeaponId.ToString()));

		const bool bRejected = LoadoutMarine && !LoadoutMarine->ApplyDeployLoadout(0, TEXT("marine_armor_light"), TEXT("AzureVanguard"), TEXT("viper_compact"));
		ProfileStore.ReloadForTest();
		const FSRMarineProfile& AfterReject = ProfileStore.GetProfile();
		const ASRWeaponBase* AfterRejectWeapon = LoadoutMarine ? LoadoutMarine->GetEquippedWeapon() : nullptr;
		const bool bUnchanged = bRejected && LoadoutMarine->GetArmorTier() == ESRArmorTier::Heavy
			&& LoadoutMarine->GetLoadoutPaletteId() == StarterPalette
			&& AfterRejectWeapon && AfterRejectWeapon->GetCatalogWeaponId() == FName(TEXT("breach_shotgun"))
			&& AfterReject.LoadoutPreset == 2 && AfterReject.WeaponId == FName(TEXT("breach_shotgun"));
		Check(bUnchanged, TEXT("rejected deploy loadout leaves Marine state and saved profile unchanged"),
			FString::Printf(TEXT("rejected=%d armor=%d palette=%s weapon=%s savedPreset=%d"),
				bRejected ? 1 : 0, LoadoutMarine ? static_cast<int32>(LoadoutMarine->GetArmorTier()) : -1,
				LoadoutMarine ? *LoadoutMarine->GetLoadoutPaletteId().ToString() : TEXT("none"),
				AfterRejectWeapon ? *AfterRejectWeapon->GetCatalogWeaponId().ToString() : TEXT("none"),
				AfterReject.LoadoutPreset));

		// Persistent Marine on a new spawn: saved loadout, purchased weapon, and skill effects.
		ProfileStore.AddExperience(700);
		const bool bRestoreVitality = ProfileStore.PurchaseSkill(TEXT("vitality"));
		const bool bRestoreConditioning = ProfileStore.PurchaseSkill(TEXT("conditioning"));
		const bool bRestoreFirepower = ProfileStore.PurchaseSkill(TEXT("firepower"));
		const bool bRestoreScavenger = ProfileStore.PurchaseSkill(TEXT("scavenger"));
		ProfileStore.AddCurrency(100);
		const FSRQuartermasterItem* RestoreScout = SRMetaProgression::FindQuartermasterItem(TEXT("scout_carbine"));
		const bool bRestoreWeaponUnlock = RestoreScout && ProfileStore.PurchaseUnlock(RestoreScout->UnlockId, RestoreScout->Cost);
		const bool bRestoreLoadoutSaved = ProfileStore.SetLoadout(2, TEXT("marine_armor_heavy"), StarterPalette, TEXT("scout_carbine"));
		ASRMarineCharacter* RestoredMarine = GetWorld() ? GetWorld()->SpawnActor<ASRMarineCharacter>(
			ASRMarineCharacter::StaticClass(), FVector(5200.0f, 5000.0f, 300.0f), FRotator::ZeroRotator, LoadoutSpawnParams) : nullptr;
		const ASRWeaponBase* RestoredWeapon = RestoredMarine ? RestoredMarine->GetEquippedWeapon() : nullptr;
		const USRWeaponInventoryComponent* RestoredInventory = RestoredMarine ? RestoredMarine->GetWeaponInventory() : nullptr;
		const bool bPersistentSpawnOk = bRestoreVitality && bRestoreConditioning && bRestoreFirepower
			&& bRestoreScavenger && bRestoreWeaponUnlock && bRestoreLoadoutSaved && RestoredMarine
			&& RestoredMarine->GetArmorTier() == ESRArmorTier::Heavy
			&& RestoredMarine->GetLoadoutOutfitId() == FName(TEXT("marine_armor_heavy"))
			&& RestoredMarine->GetLoadoutPaletteId() == StarterPalette
			&& RestoredWeapon && RestoredWeapon->GetCatalogWeaponId() == FName(TEXT("scout_carbine"))
			&& RestoredInventory && RestoredInventory->OwnsWeapon(TEXT("scout_carbine"))
			&& FMath::IsNearlyEqual(RestoredMarine->GetMaxHealth(), USRTunables::Get().MaxHealth + 25.0f, 0.1f)
			&& FMath::IsNearlyEqual(RestoredMarine->GetSkillMoveSpeedMultiplier(), 1.05f, 0.001f)
			&& FMath::IsNearlyEqual(RestoredMarine->GetSkillDamageMultiplier(), 1.08f, 0.001f)
			&& RestoredWeapon && FMath::IsNearlyEqual(RestoredWeapon->GetSkillDamageMultiplier(), 1.08f, 0.001f);
		Check(bPersistentSpawnOk, TEXT("new Marine restores saved loadout, Quartermaster weapon and skill effects"),
			FString::Printf(TEXT("armor=%d outfit=%s palette=%s weapon=%s scoutOwned=%d maxHealth=%.0f speedSkill=%.2f damageSkill=%.2f weaponSkill=%.2f"),
				RestoredMarine ? static_cast<int32>(RestoredMarine->GetArmorTier()) : -1,
				RestoredMarine ? *RestoredMarine->GetLoadoutOutfitId().ToString() : TEXT("none"),
				RestoredMarine ? *RestoredMarine->GetLoadoutPaletteId().ToString() : TEXT("none"),
				RestoredWeapon ? *RestoredWeapon->GetCatalogWeaponId().ToString() : TEXT("none"),
				RestoredInventory && RestoredInventory->OwnsWeapon(TEXT("scout_carbine")) ? 1 : 0,
				RestoredMarine ? RestoredMarine->GetMaxHealth() : 0.0f,
				RestoredMarine ? RestoredMarine->GetSkillMoveSpeedMultiplier() : 0.0f,
				RestoredMarine ? RestoredMarine->GetSkillDamageMultiplier() : 0.0f,
				RestoredWeapon ? RestoredWeapon->GetSkillDamageMultiplier() : 0.0f));

		// Live Quartermaster purchase and redeploy uses the bought palette and weapon.
		if (RestoredMarine)
		{
			ProfileStore.AddCurrency(200);
			const bool bRedeployScout = !RestoredMarine->ApplyQuartermasterPurchase(TEXT("scout_carbine"));
			const bool bLivePalette = RestoredMarine->ApplyQuartermasterPurchase(TEXT("AzureVanguard"));
			const bool bLiveTactical = RestoredMarine->ApplyQuartermasterPurchase(TEXT("tactical_auto_shotgun"));
			const bool bRejectIap = !RestoredMarine->ApplyQuartermasterPurchase(TEXT("ObsidianPrime"));
			const bool bRejectUnknown = !RestoredMarine->ApplyQuartermasterPurchase(TEXT("not_an_item"));
			const bool bRedeploy = RestoredMarine->ApplyDeployLoadout(2, TEXT("marine_armor_heavy"), TEXT("AzureVanguard"), TEXT("tactical_auto_shotgun"));
			const ASRWeaponBase* RedeployWeapon = RestoredMarine->GetEquippedWeapon();
			ProfileStore.ReloadForTest();
			const FSRMarineProfile& LiveProfile = ProfileStore.GetProfile();
			const bool bLiveQuartermasterOk = bRedeployScout && bLivePalette && bLiveTactical
				&& bRejectIap && bRejectUnknown && bRedeploy && RedeployWeapon
				&& RedeployWeapon->GetCatalogWeaponId() == FName(TEXT("tactical_auto_shotgun"))
				&& RestoredMarine->GetLoadoutPaletteId() == FName(TEXT("AzureVanguard"))
				&& LiveProfile.Currency == 90
				&& LiveProfile.Unlocks.Contains(SRMetaProgression::MakePaletteUnlockId(TEXT("AzureVanguard")))
				&& LiveProfile.Unlocks.Contains(SRMetaProgression::MakeWeaponUnlockId(TEXT("tactical_auto_shotgun")))
				&& LiveProfile.PaletteId == FName(TEXT("AzureVanguard"))
				&& LiveProfile.WeaponId == FName(TEXT("tactical_auto_shotgun"));
			Check(bLiveQuartermasterOk, TEXT("Quartermaster purchase updates Marine inventory, palette and saved loadout"),
				FString::Printf(TEXT("currency=%d palette=%s weapon=%s owned=%d/%d redeploy=%d"),
					LiveProfile.Currency, *RestoredMarine->GetLoadoutPaletteId().ToString(),
					RedeployWeapon ? *RedeployWeapon->GetCatalogWeaponId().ToString() : TEXT("none"),
					LiveProfile.Unlocks.Contains(SRMetaProgression::MakeWeaponUnlockId(TEXT("tactical_auto_shotgun"))) ? 1 : 0,
					LiveProfile.Unlocks.Contains(SRMetaProgression::MakePaletteUnlockId(TEXT("AzureVanguard"))) ? 1 : 0,
					bRedeploy ? 1 : 0));
		}

		if (LoadoutMarine)
		{
			LoadoutMarine->Destroy();
		}
		if (RestoredMarine)
		{
			RestoredMarine->Destroy();
		}
		ProfileStore.ResetForTest(true);
	}
}

void ASRUtilitySelfTest::UpdateHearingChecks(float DeltaSeconds)
{
	if (!HearingEnemy)
	{
		StartActionChecks();
		return;
	}

	HearingElapsed += DeltaSeconds;
	if (HearingEnemy->IsInvestigatingNoise())
	{
		const float Distance = FVector::Dist2D(HearingEnemy->GetActorLocation(), HearingNoiseLocation);
		HearingMinDistance = FMath::Min(HearingMinDistance, Distance);
		if (!bHearingMovedChecked && HearingElapsed >= 0.5f)
		{
			bHearingMovedChecked = true;
			Check(HearingMinDistance <= HearingInitialDistance - 50.0f,
				TEXT("enemy moves toward the heard noise"),
				FString::Printf(TEXT("start %.0f cm, closest %.0f cm after %.2f s, action %s"),
					HearingInitialDistance, HearingMinDistance, HearingElapsed,
					*HearingEnemy->CurrentActionId.ToString()));
		}
	}

	if (bHearingMovedChecked && !HearingEnemy->IsInvestigatingNoise())
	{
		const float FinalDistance = FVector::Dist2D(HearingEnemy->GetActorLocation(), HearingNoiseLocation);
		const float ContextNoise = HearingEnemy->GetUtilityBrain() ? HearingEnemy->GetUtilityBrain()->Context.HeardNoise : 1.0f;
		Check(HearingElapsed <= 8.0f && FinalDistance <= 130.0f && ContextNoise <= 0.01f,
			TEXT("enemy reaches the noise and clears the investigation"),
			FString::Printf(TEXT("final distance %.0f cm after %.2f s, closest %.0f cm, context noise %.2f"),
				FinalDistance, HearingElapsed, HearingMinDistance, ContextNoise));
		const FSRUtilitySelection AfterSelection = HearingEnemy->EvaluateDecisionNow();
		Check(AfterSelection.bValid && AfterSelection.ActionId != TEXT("investigate"),
			TEXT("enemy returns to normal decisions after investigating"),
			FString::Printf(TEXT("action=%s score=%.3f"), *AfterSelection.ActionId.ToString(), AfterSelection.Score));
		HearingEnemy->Destroy();
		HearingEnemy = nullptr;
		StartActionChecks();
		return;
	}

	if (HearingElapsed > 8.0f)
	{
		Check(false, TEXT("enemy reaches the noise and clears the investigation"),
			FString::Printf(TEXT("still investigating after %.2f s, distance %.0f cm, action %s"),
				HearingElapsed,
				FVector::Dist2D(HearingEnemy->GetActorLocation(), HearingNoiseLocation),
				*HearingEnemy->CurrentActionId.ToString()));
		HearingEnemy->Destroy();
		HearingEnemy = nullptr;
		StartActionChecks();
	}
}

void ASRUtilitySelfTest::StartActionChecks()
{
	UWorld* World = GetWorld();
	FActorSpawnParameters Params;
	Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;

	ActionEnemy = World ? World->SpawnActor<ASREnemyCharacter>(ASREnemyCharacter::StaticClass(),
		FVector(-1000.0f, 1300.0f, 120.0f), FRotator::ZeroRotator, Params) : nullptr;
	ActionTarget = World ? World->SpawnActor<ASRShootTarget>(ASRShootTarget::StaticClass(),
		FVector(-1000.0f, 1800.0f, 0.0f), FRotator::ZeroRotator, Params) : nullptr;
	if (!ActionEnemy || !ActionTarget || !ActionEnemy->GetUtilityBrain())
	{
		Check(false, TEXT("action test actors spawn"),
			FString::Printf(TEXT("enemy=%s target=%s"), ActionEnemy ? TEXT("yes") : TEXT("no"), ActionTarget ? TEXT("yes") : TEXT("no")));
		Finish();
		return;
	}

	ActionTarget->SetMaxHealthAndStopRocks(500.0f);
	if (USRUtilityBrainComponent* Brain = ActionEnemy->GetUtilityBrain())
	{
		// The test drives one decision at each stage; the enemy still runs its actions every tick.
		Brain->bAutoEvaluate = false;
		Brain->TargetSamples.Reset();
		Brain->TargetActors.Reset();
		Brain->TargetActors.Add(ActionTarget);
		Brain->bAutoFindPlayerMarines = false;
	}
	ActionEnemy->BaseAimErrorDegrees = 0.0f;
	ActionEnemy->ApplyDifficultyMode(ESRDifficultyMode::Medium);

	ActionInitialAmmo = ActionEnemy->GetCurrentAmmo();
	ActionInitialShots = ActionEnemy->GetShotsFired();
	ActionInitialTargetHealth = ActionTarget->GetHealth();
	ActionStage = 1;
	ActionStageTime = 0.0f;
}

void ASRUtilitySelfTest::UpdateActionChecks(float DeltaSeconds)
{
	ActionStageTime += DeltaSeconds;
	if (!ActionEnemy || !ActionEnemy->IsAlive() || !ActionEnemy->GetUtilityBrain())
	{
		Check(false, TEXT("action enemy stays alive during the action checks"), TEXT("enemy missing or dead"));
		if (ActionTarget) { ActionTarget->Destroy(); ActionTarget = nullptr; }
		if (ActionCover) { ActionCover->Destroy(); ActionCover = nullptr; }
		if (ActionEnemy) { ActionEnemy->Destroy(); ActionEnemy = nullptr; }
		ActionStage = 0;
		Finish();
		return;
	}

	USRUtilityBrainComponent* Brain = ActionEnemy->GetUtilityBrain();
	UWorld* World = GetWorld();
	const auto CleanupActionActors = [this]()
	{
		if (ActionTarget) { ActionTarget->Destroy(); ActionTarget = nullptr; }
		if (ActionCover) { ActionCover->Destroy(); ActionCover = nullptr; }
		if (ActionEnemy) { ActionEnemy->Destroy(); ActionEnemy = nullptr; }
		ActionStage = 0;
	};
	const auto FinishActions = [this, &CleanupActionActors]()
	{
		CleanupActionActors();
		Finish();
	};

	switch (ActionStage)
	{
	case 1:
	{
		if (ActionStageTime < 0.1f)
		{
			return;
		}
		const FSRUtilitySelection Selection = ActionEnemy->EvaluateDecisionNow();
		Check(Selection.bValid && (Selection.ActionId == TEXT("attack") || Selection.ActionId == TEXT("suppress"))
			&& ActionEnemy->CurrentActionId == Selection.ActionId,
			TEXT("Utility decision chooses Attack on a visible target"),
			FString::Printf(TEXT("action=%s target=%s score=%.3f"), *Selection.ActionId.ToString(),
				*Selection.TargetId.ToString(), Selection.Score));
		ActionStage = 2;
		ActionStageTime = 0.0f;
		return;
	}
	case 2:
	{
		if (ActionTarget && ActionEnemy->GetShotsFired() > ActionInitialShots
			&& ActionEnemy->GetCurrentAmmo() < ActionInitialAmmo
			&& ActionTarget->GetHealth() < ActionInitialTargetHealth - 1.0f)
		{
			Check(true, TEXT("Attack shoots the target and uses ammo"),
				FString::Printf(TEXT("shots %d, ammo %d / %d, target health %.0f to %.0f"),
					ActionEnemy->GetShotsFired(), ActionEnemy->GetCurrentAmmo(), ActionEnemy->GetMagazineSize(),
					ActionInitialTargetHealth, ActionTarget->GetHealth()));
			ActionEnemy->TakeDamage(10.0f, FDamageEvent(), nullptr, nullptr);
			ActionStage = 3;
			ActionStageTime = 0.0f;
			return;
		}
		if (ActionStageTime > 3.0f)
		{
			Check(false, TEXT("Attack shoots the target and uses ammo"),
				FString::Printf(TEXT("after %.2f s: shots %d, ammo %d / %d, action %s, target health %.0f"),
					ActionStageTime, ActionEnemy->GetShotsFired(), ActionEnemy->GetCurrentAmmo(), ActionEnemy->GetMagazineSize(),
					*ActionEnemy->CurrentActionId.ToString(), ActionTarget ? ActionTarget->GetHealth() : -1.0f));
			FinishActions();
		}
		return;
	}
	case 3:
	{
		if (ActionStageTime < 0.1f)
		{
			return;
		}
		const FSRUtilityContext& Context = Brain->Context;
		const float ExpectedAmmo = ActionEnemy->GetMagazineSize() > 0
			? static_cast<float>(ActionEnemy->GetCurrentAmmo()) / static_cast<float>(ActionEnemy->GetMagazineSize()) : 0.0f;
		Check(FMath::IsNearlyEqual(Context.SelfAmmo, ExpectedAmmo, 0.02f) && Context.SelfAmmo < 0.99f
			&& Context.SelfUnderFire > 0.5f && Context.SelfHealth < 0.995f,
			TEXT("brain context tracks ammo and under-fire state"),
			FString::Printf(TEXT("ammo context %.2f (live %.2f), under fire %.2f, health %.2f"),
				Context.SelfAmmo, ExpectedAmmo, Context.SelfUnderFire, Context.SelfHealth));

		if (ActionTarget) { ActionTarget->Destroy(); ActionTarget = nullptr; }
		Brain->TargetSamples.Reset();
		Brain->TargetActors.Reset();
		ActionEnemy->ReloadTime = 0.4f;
		ActionEnemy->CurrentAmmo = 1;
		ActionStage = 4;
		ActionStageTime = 0.0f;
		return;
	}
	case 4:
	{
		if (ActionStageTime < 0.1f)
		{
			return;
		}
		const FSRUtilitySelection ReloadSelection = ActionEnemy->EvaluateDecisionNow();
		Check(ReloadSelection.bValid && ReloadSelection.ActionId == TEXT("reload")
			&& ActionEnemy->CurrentActionId == TEXT("reload") && ActionEnemy->IsReloading(),
			TEXT("low ammo selects Reload and starts a reload"),
			FString::Printf(TEXT("action=%s ammo=%d / %d context ammo=%.2f reloading=%d score=%.3f"),
				*ReloadSelection.ActionId.ToString(), ActionEnemy->GetCurrentAmmo(), ActionEnemy->GetMagazineSize(),
				Brain->Context.SelfAmmo, ActionEnemy->IsReloading() ? 1 : 0, ReloadSelection.Score));
		ActionStage = 5;
		ActionStageTime = 0.0f;
		return;
	}
	case 5:
	{
		if (!ActionEnemy->IsReloading() && ActionEnemy->GetCurrentAmmo() == ActionEnemy->GetMagazineSize()
			&& Brain->Context.SelfAmmo >= 0.99f)
		{
			Check(true, TEXT("Reload completes and refills the magazine"),
				FString::Printf(TEXT("ammo %d / %d, context ammo %.2f after %.2f s"),
					ActionEnemy->GetCurrentAmmo(), ActionEnemy->GetMagazineSize(), Brain->Context.SelfAmmo, ActionStageTime));

			FActorSpawnParameters Params;
			Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
			ActionCover = World ? World->SpawnActor<ASRCoverActor>(ASRCoverActor::StaticClass(),
				FVector(-1500.0f, 1300.0f, 0.0f), FRotator::ZeroRotator, Params) : nullptr;
			if (ActionCover)
			{
				ActionCover->CoverHeight = 160.0f;
				ActionCover->CoverHalfWidth = 200.0f;
				ActionCover->CoverDepth = 60.0f;
				ActionCover->RebuildCoverMesh();
			}
			// Move the enemy more than the 80 cm cover-search cache distance along the
			// wide cover face so the next context update sees the new cover at once.
			ActionEnemy->SetActorLocation(FVector(-1000.0f, 1385.0f, 120.0f), false, nullptr, ETeleportType::TeleportPhysics);
			ActionEnemy->Health = ActionEnemy->MaxHealth * 0.35f;
			ActionEnemy->TakeDamage(5.0f, FDamageEvent(), nullptr, nullptr);
			ActionStartLocation = ActionEnemy->GetActorLocation();
			ActionStage = 6;
			ActionStageTime = 0.0f;
			return;
		}
		if (ActionStageTime > 3.0f)
		{
			Check(false, TEXT("Reload completes and refills the magazine"),
				FString::Printf(TEXT("after %.2f s: reloading=%d, ammo %d / %d, context ammo %.2f"),
					ActionStageTime, ActionEnemy->IsReloading() ? 1 : 0, ActionEnemy->GetCurrentAmmo(),
					ActionEnemy->GetMagazineSize(), Brain->Context.SelfAmmo));
			FinishActions();
		}
		return;
	}
	case 6:
	{
		// Let the new cover mesh settle, then evaluate with a fresh context so the
		// decision does not depend on the enemy tick order or the cover cache age.
		if (ActionStageTime < 0.35f)
		{
			return;
		}
		const FSRUtilitySelection CoverSelection = ActionEnemy->EvaluateDecisionNow();
		Check(CoverSelection.bValid && CoverSelection.ActionId == TEXT("take_cover")
			&& ActionEnemy->CurrentActionId == TEXT("take_cover"),
			TEXT("low health, under fire and cover selects Take Cover"),
			FString::Printf(TEXT("action=%s score=%.3f health=%.2f under fire=%.2f cover=%.2f"),
				*CoverSelection.ActionId.ToString(), CoverSelection.Score, Brain->Context.SelfHealth,
				Brain->Context.SelfUnderFire, Brain->Context.CoverQuality));
		ActionStage = 7;
		ActionStageTime = 0.0f;
		return;
	}
	case 7:
	{
		if (ActionEnemy->IsInCoverState())
		{
			const float Moved = FVector::Dist2D(ActionEnemy->GetActorLocation(), ActionStartLocation);
			Check(Moved > 50.0f && ActionStageTime <= 8.0f, TEXT("Take Cover moves the enemy into cover"),
				FString::Printf(TEXT("moved %.0f cm in %.2f s to %s"), Moved, ActionStageTime,
					*ActionEnemy->GetActorLocation().ToCompactString()));
			const FSRUtilityContext& Context = Brain->Context;
			Check(Context.bSelfInCover && Context.CoverQuality > 0.3f && Context.ReloadSafety > 0.5f,
				TEXT("brain context reports in-cover state and cover quality"),
				FString::Printf(TEXT("in cover=%d quality=%.2f reload safety=%.2f"),
					Context.bSelfInCover ? 1 : 0, Context.CoverQuality, Context.ReloadSafety));

			if (ActionCover) { ActionCover->Destroy(); ActionCover = nullptr; }
			FActorSpawnParameters Params;
			Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
			ActionTarget = World ? World->SpawnActor<ASRShootTarget>(ASRShootTarget::StaticClass(),
				FVector(-1500.0f, -1600.0f, 0.0f), FRotator::ZeroRotator, Params) : nullptr;
			if (ActionTarget)
			{
				ActionTarget->SetMaxHealthAndStopRocks(500.0f);
			}
			Brain->TargetSamples.Reset();
			Brain->TargetActors.Reset();
			if (ActionTarget)
			{
				Brain->TargetActors.Add(ActionTarget);
			}
			ActionEnemy->Health = ActionEnemy->MaxHealth;
			ActionEnemy->SetActorLocation(FVector(-1500.0f, 1500.0f, 120.0f), false, nullptr, ETeleportType::TeleportPhysics);
			ActionStage = 8;
			ActionStageTime = 0.0f;
			return;
		}
		if (ActionStageTime > 8.0f)
		{
			Check(false, TEXT("Take Cover moves the enemy into cover"),
				FString::Printf(TEXT("after %.2f s: in cover=%d, action=%s, location=%s, target=%s"),
					ActionStageTime, ActionEnemy->IsInCoverState() ? 1 : 0, *ActionEnemy->CurrentActionId.ToString(),
					*ActionEnemy->GetActorLocation().ToCompactString(), *ActionEnemy->GetCoverTargetLocation().ToCompactString()));
			FinishActions();
		}
		return;
	}
	case 8:
	{
		if (ActionStageTime < 0.1f)
		{
			return;
		}
		const FSRUtilitySelection AdvanceSelection = ActionEnemy->EvaluateDecisionNow();
		Check(AdvanceSelection.bValid && AdvanceSelection.ActionId == TEXT("advance")
			&& ActionEnemy->CurrentActionId == TEXT("advance") && !ActionEnemy->IsInCoverState(),
			TEXT("far target at full health selects Advance"),
			FString::Printf(TEXT("action=%s score=%.3f health=%.2f under fire=%.2f in cover=%d"),
				*AdvanceSelection.ActionId.ToString(), AdvanceSelection.Score, Brain->Context.SelfHealth,
				Brain->Context.SelfUnderFire, Brain->Context.bSelfInCover ? 1 : 0));
		ActionStartDistance = ActionTarget
			? FVector::Dist2D(ActionEnemy->GetActorLocation(), ActionTarget->GetActorLocation()) : 0.0f;
		ActionStage = 9;
		ActionStageTime = 0.0f;
		return;
	}
	case 9:
	{
		if (ActionTarget && ActionStartDistance > 0.0f)
		{
			const float CurrentDistance = FVector::Dist2D(ActionEnemy->GetActorLocation(), ActionTarget->GetActorLocation());
			if (ActionStageTime >= 0.5f && CurrentDistance <= ActionStartDistance - 50.0f)
			{
				Check(true, TEXT("Advance moves the enemy toward a far target"),
					FString::Printf(TEXT("distance %.0f to %.0f cm after %.2f s (action %s)"),
						ActionStartDistance, CurrentDistance, ActionStageTime, *ActionEnemy->CurrentActionId.ToString()));
				CleanupActionActors();
				StartAutoTimerChecks();
				return;
			}
			if (ActionStageTime > 3.0f)
			{
				Check(false, TEXT("Advance moves the enemy toward a far target"),
					FString::Printf(TEXT("after %.2f s: distance %.0f to %.0f cm, action=%s"),
						ActionStageTime, ActionStartDistance, CurrentDistance, *ActionEnemy->CurrentActionId.ToString()));
				FinishActions();
			}
			return;
		}
		Check(false, TEXT("Advance moves the enemy toward a far target"), TEXT("advance target missing"));
		FinishActions();
		return;
	}
	default:
		FinishActions();
		return;
	}
}

void ASRUtilitySelfTest::StartAutoTimerChecks()
{
	UWorld* World = GetWorld();
	FActorSpawnParameters Params;
	Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;

	// A fresh enemy keeps its default auto-evaluating brain. No test code calls
	// EvaluateDecisionNow on this enemy; only its own timer drives decisions.
	AutoEnemy = World ? World->SpawnActor<ASREnemyCharacter>(ASREnemyCharacter::StaticClass(),
		FVector(-1000.0f, 1300.0f, 120.0f), FRotator::ZeroRotator, Params) : nullptr;
	AutoTarget = World ? World->SpawnActor<ASRShootTarget>(ASRShootTarget::StaticClass(),
		FVector(-1000.0f, 1800.0f, 0.0f), FRotator::ZeroRotator, Params) : nullptr;
	if (!AutoEnemy || !AutoEnemy->GetUtilityBrain() || !AutoTarget)
	{
		Check(false, TEXT("auto-timer enemy and target spawn with a brain"),
			FString::Printf(TEXT("enemy=%s target=%s"), AutoEnemy ? TEXT("yes") : TEXT("no"),
				AutoTarget ? TEXT("yes") : TEXT("no")));
		Finish();
		return;
	}

	AutoTarget->SetMaxHealthAndStopRocks(500.0f);
	USRUtilityBrainComponent* Brain = AutoEnemy->GetUtilityBrain();
	Brain->TargetActors.Reset();
	Brain->TargetActors.Add(AutoTarget);
	Brain->bAutoFindPlayerMarines = false;
	AutoEnemy->BaseAimErrorDegrees = 0.0f;
	AutoEnemy->ApplyDifficultyMode(ESRDifficultyMode::Medium);
	AutoEnemy->ReloadTime = 0.4f;
	AutoInitialTargetHealth = AutoTarget->GetHealth();
	AutoInitialDecisions = AutoEnemy->GetDecisionExecutionCount();
	AutoStage = 1;
	AutoStageTime = 0.0f;
}

void ASRUtilitySelfTest::UpdateAutoTimerChecks(float DeltaSeconds)
{
	AutoStageTime += DeltaSeconds;
	// The brain's own timer chooses every action in this phase; never call EvaluateDecisionNow here.
	const auto FinishAuto = [this]()
	{
		if (AutoTarget) { AutoTarget->Destroy(); AutoTarget = nullptr; }
		if (AutoCover) { AutoCover->Destroy(); AutoCover = nullptr; }
		if (AutoEnemy) { AutoEnemy->Destroy(); AutoEnemy = nullptr; }
		AutoStage = 0;
		StartSpawnCombatChecks();
	};
	if (!AutoEnemy || !AutoEnemy->IsAlive() || !AutoEnemy->GetUtilityBrain())
	{
		Check(false, TEXT("auto-timer enemy stays alive during the timer checks"), TEXT("enemy missing or dead"));
		FinishAuto();
		return;
	}

	USRUtilityBrainComponent* Brain = AutoEnemy->GetUtilityBrain();
	UWorld* World = GetWorld();
	const auto PrepareReloadStage = [this, Brain]()
	{
		if (AutoTarget) { AutoTarget->Destroy(); AutoTarget = nullptr; }
		Brain->TargetActors.Reset();
		AutoEnemy->ReloadTime = 0.4f;
		AutoEnemy->CurrentAmmo = 1;
		AutoStage = 2;
		AutoStageTime = 0.0f;
	};

	switch (AutoStage)
	{
	case 1:
	{
		const bool bFired = AutoTarget && AutoEnemy->GetShotsFired() > 0
			&& AutoEnemy->GetCurrentAmmo() < AutoEnemy->GetMagazineSize()
			&& AutoTarget->GetHealth() < AutoInitialTargetHealth - 1.0f;
		if (bFired)
		{
			Check(Brain->bAutoEvaluate && (AutoEnemy->CurrentActionId == TEXT("attack")
					|| AutoEnemy->CurrentActionId == TEXT("suppress"))
				&& AutoEnemy->GetDecisionExecutionCount() > AutoInitialDecisions,
				TEXT("auto-timer brain fires at a visible target without a manual decision call"),
				FString::Printf(TEXT("action=%s shots=%d ammo=%d / %d target health %.0f to %.0f decisions %d to %d after %.2f s"),
					*AutoEnemy->CurrentActionId.ToString(), AutoEnemy->GetShotsFired(),
					AutoEnemy->GetCurrentAmmo(), AutoEnemy->GetMagazineSize(),
					AutoInitialTargetHealth, AutoTarget->GetHealth(),
					AutoInitialDecisions, AutoEnemy->GetDecisionExecutionCount(), AutoStageTime));
			PrepareReloadStage();
			return;
		}
		if (AutoStageTime > 3.0f)
		{
			Check(false, TEXT("auto-timer brain fires at a visible target without a manual decision call"),
				FString::Printf(TEXT("after %.2f s: action=%s shots=%d ammo=%d / %d target health %.0f, auto=%d decisions=%d"),
					AutoStageTime, *AutoEnemy->CurrentActionId.ToString(), AutoEnemy->GetShotsFired(),
					AutoEnemy->GetCurrentAmmo(), AutoEnemy->GetMagazineSize(),
					AutoTarget ? AutoTarget->GetHealth() : -1.0f, Brain->bAutoEvaluate ? 1 : 0,
					AutoEnemy->GetDecisionExecutionCount()));
			PrepareReloadStage();
		}
		return;
	}
	case 2:
	{
		if (AutoEnemy->IsReloading())
		{
			Check(Brain->bAutoEvaluate && AutoEnemy->CurrentActionId == TEXT("reload")
				&& AutoEnemy->GetDecisionExecutionCount() > AutoInitialDecisions,
				TEXT("auto-timer brain starts Reload without a manual decision call"),
				FString::Printf(TEXT("action=%s ammo=%d / %d reloading=%d decisions %d to %d after %.2f s"),
					*AutoEnemy->CurrentActionId.ToString(), AutoEnemy->GetCurrentAmmo(), AutoEnemy->GetMagazineSize(),
					AutoEnemy->IsReloading() ? 1 : 0, AutoInitialDecisions,
					AutoEnemy->GetDecisionExecutionCount(), AutoStageTime));

			// Set up low health and a nearby cover slot. The running brain timer must
			// now pick Take Cover on its own after the reload finishes.
			FActorSpawnParameters Params;
			Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
			AutoCover = World ? World->SpawnActor<ASRCoverActor>(ASRCoverActor::StaticClass(),
				FVector(-1500.0f, 1300.0f, 0.0f), FRotator::ZeroRotator, Params) : nullptr;
			if (AutoCover)
			{
				AutoCover->CoverHeight = 160.0f;
				AutoCover->CoverHalfWidth = 200.0f;
				AutoCover->CoverDepth = 60.0f;
				AutoCover->RebuildCoverMesh();
			}
			AutoEnemy->Health = AutoEnemy->MaxHealth * 0.35f;
			AutoEnemy->TakeDamage(5.0f, FDamageEvent(), nullptr, nullptr);
			AutoStartLocation = AutoEnemy->GetActorLocation();
			AutoStage = 3;
			AutoStageTime = 0.0f;
			return;
		}
		if (AutoStageTime > 2.0f)
		{
			Check(false, TEXT("auto-timer brain starts Reload without a manual decision call"),
				FString::Printf(TEXT("after %.2f s: action=%s ammo=%d / %d reloading=%d auto=%d decisions=%d"),
					AutoStageTime, *AutoEnemy->CurrentActionId.ToString(), AutoEnemy->GetCurrentAmmo(),
					AutoEnemy->GetMagazineSize(), AutoEnemy->IsReloading() ? 1 : 0,
					Brain->bAutoEvaluate ? 1 : 0, AutoEnemy->GetDecisionExecutionCount()));
			FinishAuto();
		}
		return;
	}
	case 3:
	{
		if (AutoEnemy->IsInCoverState())
		{
			const float Moved = FVector::Dist2D(AutoEnemy->GetActorLocation(), AutoStartLocation);
			Check(Brain->bAutoEvaluate && AutoEnemy->CurrentActionId == TEXT("take_cover")
				&& AutoEnemy->GetDecisionExecutionCount() > AutoInitialDecisions
				&& Moved > 50.0f,
				TEXT("auto-timer brain takes cover without a manual decision call"),
				FString::Printf(TEXT("action=%s in cover=%d moved %.0f cm, decisions %d to %d after %.2f s"),
					*AutoEnemy->CurrentActionId.ToString(), AutoEnemy->IsInCoverState() ? 1 : 0, Moved,
					AutoInitialDecisions, AutoEnemy->GetDecisionExecutionCount(), AutoStageTime));
			FinishAuto();
			return;
		}
		if (AutoStageTime > 8.0f)
		{
			const float Moved = FVector::Dist2D(AutoEnemy->GetActorLocation(), AutoStartLocation);
			Check(false, TEXT("auto-timer brain takes cover without a manual decision call"),
				FString::Printf(TEXT("after %.2f s: action=%s in cover=%d moved %.0f cm, location=%s, target=%s, decisions=%d"),
					AutoStageTime, *AutoEnemy->CurrentActionId.ToString(), AutoEnemy->IsInCoverState() ? 1 : 0, Moved,
					*AutoEnemy->GetActorLocation().ToCompactString(), *AutoEnemy->GetCoverTargetLocation().ToCompactString(),
					AutoEnemy->GetDecisionExecutionCount()));
			FinishAuto();
		}
		return;
	}
	default:
		FinishAuto();
		return;
	}
}

void ASRUtilitySelfTest::StartSpawnCombatChecks()
{
	SpawnCombatStage = 0;
	APlayerController* PC = UGameplayStatics::GetPlayerController(this, 0);
	ASRMarineCharacter* Marine = PC ? Cast<ASRMarineCharacter>(PC->GetPawn()) : nullptr;
	ASRGameMode* GameMode = Cast<ASRGameMode>(GetWorld() ? GetWorld()->GetAuthGameMode() : nullptr);
	if (!PC || !Marine || !Marine->IsAlive() || !GameMode)
	{
		Check(false, TEXT("spawn-combat test needs a live Marine and game mode"),
			FString::Printf(TEXT("marine=%s gameMode=%s"), Marine ? TEXT("yes") : TEXT("no"),
				GameMode ? TEXT("yes") : TEXT("no")));
		Finish();
		return;
	}

	// Put the full-health Marine on the open test floor. Spawn through the normal
	// in-play path, then move the enemy to long range before its first brain tick so
	// the live auto-timer chooses against a far, full-health Marine.
	Marine->SetActorLocation(FVector(-1500.0f, -1600.0f, Marine->GetActorLocation().Z), false, nullptr, ETeleportType::TeleportPhysics);
	PC->SetControlRotation(FRotator(0.0f, 90.0f, 0.0f));
	Marine->SetActorRotation(FRotator(0.0f, 90.0f, 0.0f));

	SpawnCombatEnemy = GameMode->SpawnEnemyNear(Marine);
	if (!SpawnCombatEnemy || !SpawnCombatEnemy->GetUtilityBrain())
	{
		Check(false, TEXT("spawned enemy starts with an auto-evaluating brain"),
			FString::Printf(TEXT("enemy=%s"), SpawnCombatEnemy ? TEXT("yes") : TEXT("no")));
		StartWeaponNoiseChecks();
		return;
	}

	SpawnCombatEnemy->BaseAimErrorDegrees = 0.0f;
	SpawnCombatEnemy->ApplyDifficultyMode(SpawnCombatEnemy->GetAppliedDifficulty());
	SpawnCombatEnemy->SetActorLocation(FVector(-1500.0f, 1400.0f, 120.0f), false, nullptr, ETeleportType::TeleportPhysics);
	SpawnCombatHealthBefore = Marine->GetHealth();
	SpawnCombatStartDistance = FVector::Dist2D(SpawnCombatEnemy->GetActorLocation(), Marine->GetActorLocation());
	SpawnCombatTime = 0.0f;
	SpawnCombatStage = 3;
}

void ASRUtilitySelfTest::UpdateSpawnCombatChecks(float DeltaSeconds)
{
	SpawnCombatTime += DeltaSeconds;
	APlayerController* PC = UGameplayStatics::GetPlayerController(this, 0);
	ASRMarineCharacter* Marine = PC ? Cast<ASRMarineCharacter>(PC->GetPawn()) : nullptr;
	if (!Marine || !Marine->IsAlive())
	{
		Check(false, TEXT("Marine stays alive while the spawned enemy fights"), TEXT("marine missing or dead"));
		if (SpawnCombatEnemy) { SpawnCombatEnemy->Destroy(); SpawnCombatEnemy = nullptr; }
		SpawnCombatStage = 0;
		StartWeaponNoiseChecks();
		return;
	}

	const auto FinishSpawnCombat = [this]()
	{
		if (SpawnCombatEnemy) { SpawnCombatEnemy->Destroy(); SpawnCombatEnemy = nullptr; }
		SpawnCombatStage = 0;
		StartWeaponNoiseChecks();
	};

	switch (SpawnCombatStage)
	{
	case 1:
	{
		if (!SpawnCombatEnemy || !SpawnCombatEnemy->IsAlive() || !SpawnCombatEnemy->GetUtilityBrain())
		{
			Check(false, TEXT("spawned enemy stays alive while fighting the Marine"), TEXT("enemy missing or dead"));
			FinishSpawnCombat();
			return;
		}

		const FString Action = SpawnCombatEnemy->CurrentActionId.ToString();
		const bool bCombatAction = Action == TEXT("attack") || Action == TEXT("suppress");
		const float MarineHealth = Marine->GetHealth();
		if (SpawnCombatEnemy->GetShotsFired() > 0 && MarineHealth < SpawnCombatHealthBefore - 0.5f && bCombatAction)
		{
			Check(SpawnCombatEnemy->GetUtilityBrain()->bAutoEvaluate
				&& SpawnCombatEnemy->GetDecisionExecutionCount() > 0
				&& SpawnCombatEnemy->GetCurrentAmmo() < SpawnCombatEnemy->GetMagazineSize(),
				TEXT("spawned enemy auto-selects combat and shoots the Marine"),
				FString::Printf(TEXT("action=%s shots=%d ammo=%d / %d marine health %.0f to %.0f decisions=%d after %.2f s"),
					*Action, SpawnCombatEnemy->GetShotsFired(), SpawnCombatEnemy->GetCurrentAmmo(),
					SpawnCombatEnemy->GetMagazineSize(), SpawnCombatHealthBefore, MarineHealth,
					SpawnCombatEnemy->GetDecisionExecutionCount(), SpawnCombatTime));

			// Move both to opposite ends of the open floor. The spawned enemy must close
			// the distance to the Marine on its own.
			Marine->SetActorLocation(FVector(-1500.0f, -1600.0f, Marine->GetActorLocation().Z), false, nullptr, ETeleportType::TeleportPhysics);
			SpawnCombatEnemy->SetActorLocation(FVector(-1500.0f, 1500.0f, 120.0f), false, nullptr, ETeleportType::TeleportPhysics);
			SpawnCombatStartDistance = FVector::Dist2D(SpawnCombatEnemy->GetActorLocation(), Marine->GetActorLocation());
			SpawnCombatTime = 0.0f;
			SpawnCombatStage = 2;
			return;
		}
		if (SpawnCombatTime > 4.0f)
		{
			Check(false, TEXT("spawned enemy auto-selects combat and shoots the Marine"),
				FString::Printf(TEXT("after %.2f s: action=%s shots=%d ammo=%d / %d marine health %.0f to %.0f spawn distance %.0f investigating=%d decisions=%d"),
					SpawnCombatTime, *Action, SpawnCombatEnemy->GetShotsFired(), SpawnCombatEnemy->GetCurrentAmmo(),
					SpawnCombatEnemy->GetMagazineSize(), SpawnCombatHealthBefore, MarineHealth, SpawnCombatStartDistance,
					SpawnCombatEnemy->IsInvestigatingNoise() ? 1 : 0, SpawnCombatEnemy->GetDecisionExecutionCount()));
			Marine->SetActorLocation(FVector(-1500.0f, -1600.0f, Marine->GetActorLocation().Z), false, nullptr, ETeleportType::TeleportPhysics);
			SpawnCombatEnemy->SetActorLocation(FVector(-1500.0f, 1500.0f, 120.0f), false, nullptr, ETeleportType::TeleportPhysics);
			SpawnCombatStartDistance = FVector::Dist2D(SpawnCombatEnemy->GetActorLocation(), Marine->GetActorLocation());
			SpawnCombatTime = 0.0f;
			SpawnCombatStage = 2;
		}
		return;
	}
	case 2:
	{
		if (!SpawnCombatEnemy || !SpawnCombatEnemy->IsAlive() || !SpawnCombatEnemy->GetUtilityBrain())
		{
			Check(false, TEXT("spawned enemy uses Utility movement to close on the Marine"), TEXT("enemy missing or dead"));
			FinishSpawnCombat();
			return;
		}

		const float Distance = FVector::Dist2D(SpawnCombatEnemy->GetActorLocation(), Marine->GetActorLocation());
		const FString Action = SpawnCombatEnemy->CurrentActionId.ToString();
		const bool bMoveAction = Action == TEXT("advance") || Action == TEXT("attack")
			|| Action == TEXT("suppress") || Action == TEXT("flank");
		if (SpawnCombatTime >= 0.2f && SpawnCombatStartDistance > 0.0f
			&& Distance <= SpawnCombatStartDistance - 50.0f && bMoveAction)
		{
			Check(SpawnCombatEnemy->GetUtilityBrain()->bAutoEvaluate
				&& SpawnCombatEnemy->GetDecisionExecutionCount() > 0,
				TEXT("spawned enemy uses Utility movement to close on the Marine"),
				FString::Printf(TEXT("distance %.0f to %.0f cm after %.2f s (action %s, decisions %d)"),
					SpawnCombatStartDistance, Distance, SpawnCombatTime, *Action,
					SpawnCombatEnemy->GetDecisionExecutionCount()));
			FinishSpawnCombat();
			return;
		}
		if (SpawnCombatTime > 3.0f)
		{
			Check(false, TEXT("spawned enemy uses Utility movement to close on the Marine"),
				FString::Printf(TEXT("after %.2f s: distance %.0f to %.0f cm, action=%s, decisions=%d"),
					SpawnCombatTime, SpawnCombatStartDistance, Distance, *Action,
					SpawnCombatEnemy->GetDecisionExecutionCount()));
			FinishSpawnCombat();
		}
		return;
	}
	case 3:
	{
		if (!SpawnCombatEnemy || !SpawnCombatEnemy->IsAlive() || !SpawnCombatEnemy->GetUtilityBrain())
		{
			Check(false, TEXT("long-range full-health Marine selects Advance live"), TEXT("enemy missing or dead"));
			FinishSpawnCombat();
			return;
		}

		const float Distance = FVector::Dist2D(SpawnCombatEnemy->GetActorLocation(), Marine->GetActorLocation());
		const float MarineHealth = Marine->GetHealth();
		const float MarineMaxHealth = Marine->GetMaxHealth();
		const FString Action = SpawnCombatEnemy->CurrentActionId.ToString();
		const bool bFullHealth = MarineHealth >= MarineMaxHealth - 0.5f;
		if (SpawnCombatEnemy->GetDecisionExecutionCount() > 0)
		{
			const FSRUtilitySelection Last = SpawnCombatEnemy->GetLastDecision();
			Check(SpawnCombatEnemy->GetUtilityBrain()->bAutoEvaluate
				&& Action == TEXT("advance") && Last.ActionId == TEXT("advance")
				&& bFullHealth && SpawnCombatStartDistance >= 2900.0f,
				TEXT("long-range full-health Marine selects Advance live"),
				FString::Printf(TEXT("action=%s score=%.3f distance %.0f cm marine health %.0f / %.0f decisions=%d after %.2f s"),
					*Action, Last.Score, SpawnCombatStartDistance, MarineHealth, MarineMaxHealth,
					SpawnCombatEnemy->GetDecisionExecutionCount(), SpawnCombatTime));

			SpawnCombatEnemy->Destroy();
			SpawnCombatEnemy = nullptr;
			// Reset for the near-spawn combat and movement checks.
			Marine->SetActorLocation(FVector(-300.0f, 500.0f, Marine->GetActorLocation().Z), false, nullptr, ETeleportType::TeleportPhysics);
			PC->SetControlRotation(FRotator(0.0f, 90.0f, 0.0f));
			Marine->SetActorRotation(FRotator(0.0f, 90.0f, 0.0f));
			ASRGameMode* GameMode = Cast<ASRGameMode>(GetWorld() ? GetWorld()->GetAuthGameMode() : nullptr);
			SpawnCombatEnemy = GameMode ? GameMode->SpawnEnemyNear(Marine) : nullptr;
			if (!SpawnCombatEnemy || !SpawnCombatEnemy->GetUtilityBrain())
			{
				Check(false, TEXT("spawned enemy starts with an auto-evaluating brain"),
					FString::Printf(TEXT("enemy=%s"), SpawnCombatEnemy ? TEXT("yes") : TEXT("no")));
				FinishSpawnCombat();
				return;
			}
			SpawnCombatEnemy->BaseAimErrorDegrees = 0.0f;
			SpawnCombatEnemy->ApplyDifficultyMode(SpawnCombatEnemy->GetAppliedDifficulty());
			SpawnCombatHealthBefore = Marine->GetHealth();
			SpawnCombatStartDistance = FVector::Dist2D(SpawnCombatEnemy->GetActorLocation(), Marine->GetActorLocation());
			SpawnCombatTime = 0.0f;
			SpawnCombatStage = 1;
			return;
		}
		if (SpawnCombatTime > 1.5f)
		{
			Check(false, TEXT("long-range full-health Marine selects Advance live"),
				FString::Printf(TEXT("after %.2f s: action=%s distance %.0f cm marine health %.0f / %.0f decisions=%d"),
					SpawnCombatTime, *Action, Distance, MarineHealth, MarineMaxHealth,
					SpawnCombatEnemy->GetDecisionExecutionCount()));
			FinishSpawnCombat();
		}
		return;
	}
	default:
		FinishSpawnCombat();
		return;
	}
}

void ASRUtilitySelfTest::StartWeaponNoiseChecks()
{
	WeaponNoiseStage = 0;
	APlayerController* PC = UGameplayStatics::GetPlayerController(this, 0);
	ASRMarineCharacter* Marine = PC ? Cast<ASRMarineCharacter>(PC->GetPawn()) : nullptr;
	if (!PC || !Marine || !Marine->IsAlive())
	{
		Check(false, TEXT("weapon noise test needs a live Marine"), TEXT("marine missing or dead"));
		Finish();
		return;
	}

	const FVector MarineLocation(-300.0f, 500.0f, Marine->GetActorLocation().Z);
	Marine->SetActorLocation(MarineLocation, false, nullptr, ETeleportType::TeleportPhysics);
	ASRWeaponBase* Weapon = Marine->GetEquippedWeapon();
	if (!Weapon || Weapon->IsReloading() || Weapon->GetCurrentAmmo() <= 0)
	{
		Check(false, TEXT("Marine has a loaded weapon for the gunshot noise check"),
			FString::Printf(TEXT("weapon=%s reloading=%d ammo=%d"), Weapon ? TEXT("yes") : TEXT("no"),
				Weapon && Weapon->IsReloading() ? 1 : 0, Weapon ? Weapon->GetCurrentAmmo() : 0));
		Finish();
		return;
	}

	UWorld* World = GetWorld();
	FActorSpawnParameters Params;
	Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	NoiseCover = World ? World->SpawnActor<ASRCoverActor>(ASRCoverActor::StaticClass(),
		FVector(-300.0f, 750.0f, 0.0f), FRotator::ZeroRotator, Params) : nullptr;
	if (NoiseCover)
	{
		NoiseCover->CoverHeight = 300.0f;
		NoiseCover->CoverHalfWidth = 300.0f;
		NoiseCover->CoverDepth = 60.0f;
		NoiseCover->RebuildCoverMesh();
	}

	// The cover hides the Marine from this enemy, so the real gunshot noise changes
	// its Utility choice to Investigate through the normal auto-evaluating brain.
	NoiseEnemy = World ? World->SpawnActor<ASREnemyCharacter>(ASREnemyCharacter::StaticClass(),
		FVector(-300.0f, 1200.0f, 120.0f), FRotator::ZeroRotator, Params) : nullptr;
	if (!NoiseEnemy || !NoiseEnemy->GetUtilityBrain())
	{
		Check(false, TEXT("weapon noise enemy spawns with an auto-evaluating brain"),
			FString::Printf(TEXT("enemy=%s"), NoiseEnemy ? TEXT("yes") : TEXT("no")));
		if (NoiseCover) { NoiseCover->Destroy(); NoiseCover = nullptr; }
		if (NoiseEnemy) { NoiseEnemy->Destroy(); NoiseEnemy = nullptr; }
		Finish();
		return;
	}

	WeaponNoiseAmmoBefore = Weapon->GetCurrentAmmo();
	const FRotator Aim(60.0f, 90.0f, 0.0f);
	Weapon->StartFire(&Aim, false);
	Weapon->StopFire();
	WeaponNoiseAmmoAfter = Weapon->GetCurrentAmmo();
	WeaponNoiseLocation = Marine->GetPawnViewLocation();
	WeaponNoiseTime = 0.0f;
	WeaponNoiseStage = 1;
}

void ASRUtilitySelfTest::UpdateWeaponNoiseChecks(float DeltaSeconds)
{
	WeaponNoiseTime += DeltaSeconds;
	if (!NoiseEnemy || !NoiseEnemy->IsAlive() || !NoiseEnemy->GetUtilityBrain())
	{
		Check(false, TEXT("weapon noise enemy stays alive during the check"), TEXT("enemy missing or dead"));
		if (NoiseCover) { NoiseCover->Destroy(); NoiseCover = nullptr; }
		if (NoiseEnemy) { NoiseEnemy->Destroy(); NoiseEnemy = nullptr; }
		WeaponNoiseStage = 0;
		StartGrenadeNoiseChecks();
		return;
	}

	USRUtilityBrainComponent* Brain = NoiseEnemy->GetUtilityBrain();
	const bool bShotFired = WeaponNoiseAmmoAfter == WeaponNoiseAmmoBefore - 1;
	const bool bHeard = NoiseEnemy->IsInvestigatingNoise()
		&& FVector::Dist(NoiseEnemy->GetHeardNoiseLocation(), WeaponNoiseLocation) <= 5.0f;
	const FString Action = NoiseEnemy->CurrentActionId.ToString();
	const bool bSelected = Action == TEXT("investigate")
		&& NoiseEnemy->GetLastDecision().ActionId == TEXT("investigate")
		&& NoiseEnemy->GetDecisionExecutionCount() > 0;

	if ((bShotFired && bHeard && bSelected) || WeaponNoiseTime > 2.0f)
	{
		Check(bShotFired && bHeard && bSelected && Brain->bAutoEvaluate,
			TEXT("a real gunshot makes a nearby enemy hear and select Investigate"),
			FString::Printf(TEXT("ammo %d to %d, heard=%d at %.0f cm, action=%s, decisions=%d, context noise=%.2f after %.2f s"),
				WeaponNoiseAmmoBefore, WeaponNoiseAmmoAfter, bHeard ? 1 : 0,
				FVector::Dist(NoiseEnemy->GetHeardNoiseLocation(), WeaponNoiseLocation), *Action,
				NoiseEnemy->GetDecisionExecutionCount(), Brain->Context.HeardNoise, WeaponNoiseTime));
		if (NoiseCover) { NoiseCover->Destroy(); NoiseCover = nullptr; }
		if (NoiseEnemy) { NoiseEnemy->Destroy(); NoiseEnemy = nullptr; }
		WeaponNoiseStage = 0;
		StartGrenadeNoiseChecks();
	}
}

void ASRUtilitySelfTest::StartGrenadeNoiseChecks()
{
	GrenadeNoiseStage = 0;
	UWorld* World = GetWorld();
	if (!World)
	{
		Check(false, TEXT("grenade noise test needs a world"), TEXT("world missing"));
		Finish();
		return;
	}

	APlayerController* PC = UGameplayStatics::GetPlayerController(this, 0);
	if (ASRMarineCharacter* Marine = PC ? Cast<ASRMarineCharacter>(PC->GetPawn()) : nullptr)
	{
		Marine->SetActorLocation(FVector(-300.0f, 500.0f, Marine->GetActorLocation().Z), false, nullptr, ETeleportType::TeleportPhysics);
	}

	FActorSpawnParameters Params;
	Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	GrenadeNoiseCover = World->SpawnActor<ASRCoverActor>(ASRCoverActor::StaticClass(),
		FVector(-300.0f, 750.0f, 0.0f), FRotator::ZeroRotator, Params);
	if (GrenadeNoiseCover)
	{
		GrenadeNoiseCover->CoverHeight = 300.0f;
		GrenadeNoiseCover->CoverHalfWidth = 300.0f;
		GrenadeNoiseCover->CoverDepth = 60.0f;
		GrenadeNoiseCover->RebuildCoverMesh();
	}

	GrenadeNoiseEnemy = World->SpawnActor<ASREnemyCharacter>(ASREnemyCharacter::StaticClass(),
		FVector(-300.0f, 1200.0f, 120.0f), FRotator::ZeroRotator, Params);
	if (!GrenadeNoiseEnemy || !GrenadeNoiseEnemy->GetUtilityBrain())
	{
		Check(false, TEXT("grenade noise enemy spawns with an auto-evaluating brain"),
			FString::Printf(TEXT("enemy=%s"), GrenadeNoiseEnemy ? TEXT("yes") : TEXT("no")));
		if (GrenadeNoiseCover) { GrenadeNoiseCover->Destroy(); GrenadeNoiseCover = nullptr; }
		if (GrenadeNoiseEnemy) { GrenadeNoiseEnemy->Destroy(); GrenadeNoiseEnemy = nullptr; }
		Finish();
		return;
	}

	// A real smoke grenade uses its own fuse and Explode path, which reports the noise.
	GrenadeNoiseActor = World->SpawnActor<ASRGrenade>(ASRGrenade::StaticClass(),
		FVector(-300.0f, 900.0f, 120.0f), FRotator::ZeroRotator, Params);
	if (!GrenadeNoiseActor)
	{
		Check(false, TEXT("real grenade spawns for the noise check"), TEXT("grenade spawn failed"));
		if (GrenadeNoiseCover) { GrenadeNoiseCover->Destroy(); GrenadeNoiseCover = nullptr; }
		if (GrenadeNoiseEnemy) { GrenadeNoiseEnemy->Destroy(); GrenadeNoiseEnemy = nullptr; }
		Finish();
		return;
	}

	GrenadeNoiseLocation = GrenadeNoiseActor->GetActorLocation();
	GrenadeNoiseActor->InitGrenade(ESRGrenadeType::Smoke, 0.2f, PC);
	GrenadeNoiseTime = 0.0f;
	GrenadeNoiseStage = 1;
}

void ASRUtilitySelfTest::UpdateGrenadeNoiseChecks(float DeltaSeconds)
{
	GrenadeNoiseTime += DeltaSeconds;
	if (!GrenadeNoiseEnemy || !GrenadeNoiseEnemy->IsAlive() || !GrenadeNoiseEnemy->GetUtilityBrain())
	{
		Check(false, TEXT("grenade noise enemy stays alive during the check"), TEXT("enemy missing or dead"));
		if (IsValid(GrenadeNoiseActor)) { GrenadeNoiseActor->Destroy(); }
		GrenadeNoiseActor = nullptr;
		if (GrenadeNoiseCover) { GrenadeNoiseCover->Destroy(); GrenadeNoiseCover = nullptr; }
		if (GrenadeNoiseEnemy) { GrenadeNoiseEnemy->Destroy(); GrenadeNoiseEnemy = nullptr; }
		GrenadeNoiseStage = 0;
		Finish();
		return;
	}

	USRUtilityBrainComponent* Brain = GrenadeNoiseEnemy->GetUtilityBrain();
	const bool bExploded = !IsValid(GrenadeNoiseActor);
	const bool bHeard = GrenadeNoiseEnemy->IsInvestigatingNoise()
		&& FVector::Dist(GrenadeNoiseEnemy->GetHeardNoiseLocation(), GrenadeNoiseLocation) <= 300.0f;
	const FString Action = GrenadeNoiseEnemy->CurrentActionId.ToString();
	const bool bSelected = Action == TEXT("investigate")
		&& GrenadeNoiseEnemy->GetLastDecision().ActionId == TEXT("investigate")
		&& GrenadeNoiseEnemy->GetDecisionExecutionCount() > 0;

	if ((bExploded && bHeard && bSelected) || GrenadeNoiseTime > 2.5f)
	{
		Check(bExploded && bHeard && bSelected && Brain->bAutoEvaluate,
			TEXT("a real grenade explosion makes a nearby enemy hear and select Investigate"),
			FString::Printf(TEXT("exploded=%d, heard=%d at %.0f cm, action=%s, decisions=%d, context noise=%.2f after %.2f s"),
				bExploded ? 1 : 0, bHeard ? 1 : 0,
				FVector::Dist(GrenadeNoiseEnemy->GetHeardNoiseLocation(), GrenadeNoiseLocation), *Action,
				GrenadeNoiseEnemy->GetDecisionExecutionCount(), Brain->Context.HeardNoise, GrenadeNoiseTime));
		if (IsValid(GrenadeNoiseActor)) { GrenadeNoiseActor->Destroy(); }
		GrenadeNoiseActor = nullptr;
		if (GrenadeNoiseCover) { GrenadeNoiseCover->Destroy(); GrenadeNoiseCover = nullptr; }
		if (GrenadeNoiseEnemy) { GrenadeNoiseEnemy->Destroy(); GrenadeNoiseEnemy = nullptr; }
		GrenadeNoiseStage = 0;
		StartBlockedAdvanceChecks();
	}
}

void ASRUtilitySelfTest::StartBlockedAdvanceChecks()
{
	BlockedAdvanceStage = 0;
	UWorld* World = GetWorld();
	FActorSpawnParameters Params;
	Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	// On L_CoverTest, Cover_Low_E spans X [-780, -420] at Y 250. It blocks movement
	// but not the eye line to the far target, so the brain must pick Advance and route around it.
	BlockedAdvanceEnemy = World ? World->SpawnActor<ASREnemyCharacter>(ASREnemyCharacter::StaticClass(),
		FVector(-1700.0f, 250.0f, 120.0f), FRotator::ZeroRotator, Params) : nullptr;
	BlockedAdvanceTarget = World ? World->SpawnActor<ASRShootTarget>(ASRShootTarget::StaticClass(),
		FVector(900.0f, 250.0f, 0.0f), FRotator::ZeroRotator, Params) : nullptr;
	if (!BlockedAdvanceEnemy || !BlockedAdvanceTarget || !BlockedAdvanceEnemy->GetUtilityBrain())
	{
		Check(false, TEXT("Advance routes around live level cover"),
			FString::Printf(TEXT("spawn failed: enemy=%s target=%s"), BlockedAdvanceEnemy ? TEXT("yes") : TEXT("no"),
				BlockedAdvanceTarget ? TEXT("yes") : TEXT("no")));
		Finish();
		return;
	}
	BlockedAdvanceTarget->SetMaxHealthAndStopRocks(500.0f);
	if (USRUtilityBrainComponent* Brain = BlockedAdvanceEnemy->GetUtilityBrain())
	{
		Brain->bAutoEvaluate = false;
		Brain->TargetSamples.Reset();
		Brain->TargetActors.Reset();
		Brain->TargetActors.Add(BlockedAdvanceTarget);
		Brain->bAutoFindPlayerMarines = false;
	}
	BlockedAdvanceEnemy->BaseAimErrorDegrees = 0.0f;
	BlockedAdvanceEnemy->ApplyDifficultyMode(ESRDifficultyMode::Medium);
	BlockedAdvanceStartDistance = FVector::Dist2D(BlockedAdvanceEnemy->GetActorLocation(), BlockedAdvanceTarget->GetActorLocation());
	BlockedAdvanceTime = 0.0f;
	BlockedAdvanceStage = 1;
}

void ASRUtilitySelfTest::UpdateBlockedAdvanceChecks(float DeltaSeconds)
{
	BlockedAdvanceTime += DeltaSeconds;
	if (!BlockedAdvanceEnemy || !BlockedAdvanceEnemy->IsAlive() || !BlockedAdvanceTarget)
	{
		Check(false, TEXT("Advance routes around live level cover"), TEXT("enemy or target missing"));
		if (BlockedAdvanceTarget) { BlockedAdvanceTarget->Destroy(); BlockedAdvanceTarget = nullptr; }
		if (BlockedAdvanceEnemy) { BlockedAdvanceEnemy->Destroy(); BlockedAdvanceEnemy = nullptr; }
		BlockedAdvanceStage = 0;
		Finish();
		return;
	}

	if (BlockedAdvanceStage == 1)
	{
		if (BlockedAdvanceTime < 0.15f)
		{
			return;
		}
		BlockedAdvanceEnemy->EvaluateDecisionNow();
		BlockedAdvanceStage = 2;
		BlockedAdvanceTime = 0.0f;
		return;
	}

	const float Distance = FVector::Dist2D(BlockedAdvanceEnemy->GetActorLocation(), BlockedAdvanceTarget->GetActorLocation());
	const bool bReached = Distance <= BlockedAdvanceEnemy->AdvanceStopRange + 60.0f;
	if (bReached || BlockedAdvanceTime > 10.0f)
	{
		Check(bReached && BlockedAdvanceEnemy->CurrentActionId == TEXT("advance"),
			TEXT("Advance routes around live level cover"),
			FString::Printf(TEXT("distance %.0f to %.0f cm after %.2f s, action=%s, location=%s"),
				BlockedAdvanceStartDistance, Distance, BlockedAdvanceTime,
				*BlockedAdvanceEnemy->CurrentActionId.ToString(), *BlockedAdvanceEnemy->GetActorLocation().ToCompactString()));
		BlockedAdvanceTarget->Destroy();
		BlockedAdvanceTarget = nullptr;
		BlockedAdvanceEnemy->Destroy();
		BlockedAdvanceEnemy = nullptr;
		BlockedAdvanceStage = 0;
		StartBlockedTakeCoverChecks();
	}
}

void ASRUtilitySelfTest::StartBlockedTakeCoverChecks()
{
	BlockedTakeCoverStage = 0;
	UWorld* World = GetWorld();
	if (!World)
	{
		Check(false, TEXT("Take Cover routes around live level cover"), TEXT("world missing"));
		Finish();
		return;
	}

	APlayerController* PC = UGameplayStatics::GetPlayerController(this, 0);
	ASRMarineCharacter* Marine = PC ? Cast<ASRMarineCharacter>(PC->GetPawn()) : nullptr;
	if (Marine)
	{
		// Keep the player away from the route; the pawn only reserves slots for this check.
		Marine->SetActorLocation(FVector(1700.0f, -1700.0f, Marine->GetActorLocation().Z), false, nullptr, ETeleportType::TeleportPhysics);
	}

	ASRCoverActor* Blocker = nullptr;
	ASRCoverActor* GoalCover = nullptr;
	for (TActorIterator<ASRCoverActor> It(World); It; ++It)
	{
		const FVector CoverLocation = It->GetActorLocation();
		if (FVector::Dist2D(CoverLocation, FVector(-600.0f, 250.0f, 0.0f)) < 20.0f) { Blocker = *It; }
		if (FVector::Dist2D(CoverLocation, FVector(-600.0f, 0.0f, 0.0f)) < 20.0f) { GoalCover = *It; }
	}
	BlockedTakeCoverBlocker = Blocker;
	BlockedTakeCoverGoal = GoalCover;

	// Cover_Low_E spans X [-780, -420] at Y 250 and blocks the direct route west of
	// Cover_C2C_G. Occupy E's slots and G's slot above E, so the nearest free slot
	// is on G's east face below E and the brain must route around E to reach it.
	bool bReserved = Marine && Blocker && GoalCover;
	if (bReserved)
	{
		for (int32 SlotIndex = 0; SlotIndex < Blocker->GetSlotCount(); ++SlotIndex)
		{
			bReserved = Blocker->ReserveSlot(Marine, SlotIndex) && bReserved;
		}
		for (const FSRCoverSlot& Slot : GoalCover->GetSlots())
		{
			if (Slot.WorldLocation.Y > 100.0f)
			{
				bReserved = GoalCover->ReserveSlot(Marine, Slot.Index) && bReserved;
			}
		}
	}

	FActorSpawnParameters Params;
	Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	BlockedTakeCoverEnemy = World->SpawnActor<ASREnemyCharacter>(ASREnemyCharacter::StaticClass(),
		FVector(-1000.0f, 400.0f, 120.0f), FRotator::ZeroRotator, Params);
	BlockedTakeCoverTarget = World->SpawnActor<ASRShootTarget>(ASRShootTarget::StaticClass(),
		FVector(-1000.0f, 900.0f, 0.0f), FRotator::ZeroRotator, Params);
	if (!bReserved || !BlockedTakeCoverEnemy || !BlockedTakeCoverEnemy->GetUtilityBrain() || !BlockedTakeCoverTarget)
	{
		Check(false, TEXT("Take Cover routes around live level cover"),
			FString::Printf(TEXT("setup failed: marine=%s blocker=%s goal=%s reserved=%d enemy=%s target=%s"),
				Marine ? TEXT("yes") : TEXT("no"), Blocker ? TEXT("yes") : TEXT("no"),
				GoalCover ? TEXT("yes") : TEXT("no"), bReserved ? 1 : 0,
				BlockedTakeCoverEnemy ? TEXT("yes") : TEXT("no"), BlockedTakeCoverTarget ? TEXT("yes") : TEXT("no")));
		if (Marine && Blocker) { Blocker->ReleaseSlot(Marine); }
		if (Marine && GoalCover) { GoalCover->ReleaseSlot(Marine); }
		if (BlockedTakeCoverTarget) { BlockedTakeCoverTarget->Destroy(); BlockedTakeCoverTarget = nullptr; }
		if (BlockedTakeCoverEnemy) { BlockedTakeCoverEnemy->Destroy(); BlockedTakeCoverEnemy = nullptr; }
		BlockedTakeCoverBlocker = nullptr;
		BlockedTakeCoverGoal = nullptr;
		Finish();
		return;
	}

	BlockedTakeCoverTarget->SetMaxHealthAndStopRocks(500.0f);
	if (USRUtilityBrainComponent* Brain = BlockedTakeCoverEnemy->GetUtilityBrain())
	{
		Brain->bAutoEvaluate = false;
		Brain->TargetSamples.Reset();
		Brain->TargetActors.Reset();
		Brain->TargetActors.Add(BlockedTakeCoverTarget);
		Brain->bAutoFindPlayerMarines = false;
	}
	BlockedTakeCoverEnemy->BaseAimErrorDegrees = 0.0f;
	BlockedTakeCoverEnemy->ApplyDifficultyMode(ESRDifficultyMode::Medium);
	BlockedTakeCoverEnemy->Health = BlockedTakeCoverEnemy->MaxHealth * 0.35f;
	BlockedTakeCoverEnemy->TakeDamage(5.0f, FDamageEvent(), nullptr, nullptr);
	BlockedTakeCoverStart = BlockedTakeCoverEnemy->GetActorLocation();
	BlockedTakeCoverStartDistance = FVector::Dist2D(BlockedTakeCoverStart, BlockedTakeCoverTarget->GetActorLocation());
	BlockedTakeCoverGoalLocation = FVector::ZeroVector;
	BlockedTakeCoverMaxDetour = 0.0f;
	BlockedTakeCoverTime = 0.0f;
	BlockedTakeCoverStage = 1;
}

void ASRUtilitySelfTest::UpdateBlockedTakeCoverChecks(float DeltaSeconds)
{
	BlockedTakeCoverTime += DeltaSeconds;
	const auto FinishTakeCover = [this]()
	{
		APlayerController* PC = UGameplayStatics::GetPlayerController(this, 0);
		APawn* MarinePawn = PC ? PC->GetPawn() : nullptr;
		if (BlockedTakeCoverBlocker)
		{
			if (MarinePawn) { BlockedTakeCoverBlocker->ReleaseSlot(MarinePawn); }
			if (BlockedTakeCoverEnemy) { BlockedTakeCoverBlocker->ReleaseSlot(BlockedTakeCoverEnemy); }
		}
		if (BlockedTakeCoverGoal)
		{
			if (MarinePawn) { BlockedTakeCoverGoal->ReleaseSlot(MarinePawn); }
			if (BlockedTakeCoverEnemy) { BlockedTakeCoverGoal->ReleaseSlot(BlockedTakeCoverEnemy); }
		}
		if (BlockedTakeCoverTarget) { BlockedTakeCoverTarget->Destroy(); BlockedTakeCoverTarget = nullptr; }
		if (BlockedTakeCoverEnemy) { BlockedTakeCoverEnemy->Destroy(); BlockedTakeCoverEnemy = nullptr; }
		BlockedTakeCoverBlocker = nullptr;
		BlockedTakeCoverGoal = nullptr;
		BlockedTakeCoverStage = 0;
	};

	if (!BlockedTakeCoverEnemy || !BlockedTakeCoverEnemy->IsAlive()
		|| !BlockedTakeCoverEnemy->GetUtilityBrain() || !BlockedTakeCoverTarget)
	{
		Check(false, TEXT("Take Cover routes around live level cover"), TEXT("enemy or target missing"));
		FinishTakeCover();
		Finish();
		return;
	}

	if (BlockedTakeCoverStage == 1)
	{
		if (BlockedTakeCoverTime < 0.15f)
		{
			return;
		}
		BlockedTakeCoverEnemy->EvaluateDecisionNow();
		BlockedTakeCoverGoalLocation = BlockedTakeCoverEnemy->GetCoverTargetLocation();
		BlockedTakeCoverStage = 2;
		BlockedTakeCoverTime = 0.0f;
		return;
	}

	const FVector Location = BlockedTakeCoverEnemy->GetActorLocation();
	if (!BlockedTakeCoverGoalLocation.IsNearlyZero())
	{
		const FVector2D Start2D(BlockedTakeCoverStart.X, BlockedTakeCoverStart.Y);
		const FVector2D Goal2D(BlockedTakeCoverGoalLocation.X, BlockedTakeCoverGoalLocation.Y);
		const FVector2D Route = Goal2D - Start2D;
		const float RouteLength = Route.Size();
		if (RouteLength > 1.0f)
		{
			const float Detour = FMath::Abs((Location.X - Start2D.X) * Route.Y - (Location.Y - Start2D.Y) * Route.X) / RouteLength;
			BlockedTakeCoverMaxDetour = FMath::Max(BlockedTakeCoverMaxDetour, Detour);
		}
	}

	const bool bArrived = BlockedTakeCoverEnemy->IsInCoverState();
	if (bArrived || BlockedTakeCoverTime > 12.0f)
	{
		const float Distance = FVector::Dist2D(Location, BlockedTakeCoverGoalLocation);
		Check(bArrived && BlockedTakeCoverEnemy->CurrentActionId == TEXT("take_cover")
			&& BlockedTakeCoverMaxDetour > 60.0f,
			TEXT("Take Cover routes around live level cover"),
			FString::Printf(TEXT("distance %.0f cm, goal %s, max detour %.0f cm after %.2f s, action=%s, in cover=%d, location=%s"),
				BlockedTakeCoverStartDistance, *BlockedTakeCoverGoalLocation.ToCompactString(), BlockedTakeCoverMaxDetour,
				BlockedTakeCoverTime, *BlockedTakeCoverEnemy->CurrentActionId.ToString(), bArrived ? 1 : 0,
				*Location.ToCompactString()));
		FinishTakeCover();
		StartBlockedInvestigateChecks();
	}
}

void ASRUtilitySelfTest::StartBlockedInvestigateChecks()
{
	BlockedInvestigateStage = 0;
	UWorld* World = GetWorld();
	FActorSpawnParameters Params;
	Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	// Cover_Low_E blocks the direct line from west to east at Y 250. The brain must
	// select Investigate for the far noise and route around the cover to reach it.
	BlockedInvestigateEnemy = World ? World->SpawnActor<ASREnemyCharacter>(ASREnemyCharacter::StaticClass(),
		FVector(-1000.0f, 250.0f, 120.0f), FRotator::ZeroRotator, Params) : nullptr;
	if (!BlockedInvestigateEnemy || !BlockedInvestigateEnemy->GetUtilityBrain())
	{
		Check(false, TEXT("Investigate routes around live level cover"),
			FString::Printf(TEXT("spawn failed: enemy=%s"), BlockedInvestigateEnemy ? TEXT("yes") : TEXT("no")));
		if (BlockedInvestigateEnemy) { BlockedInvestigateEnemy->Destroy(); BlockedInvestigateEnemy = nullptr; }
		Finish();
		return;
	}
	if (USRUtilityBrainComponent* Brain = BlockedInvestigateEnemy->GetUtilityBrain())
	{
		Brain->bAutoEvaluate = false;
		Brain->TargetSamples.Reset();
		Brain->TargetActors.Reset();
		Brain->bAutoFindPlayerMarines = false;
	}
	BlockedInvestigateEnemy->BaseAimErrorDegrees = 0.0f;
	BlockedInvestigateEnemy->ApplyDifficultyMode(ESRDifficultyMode::Medium);
	BlockedInvestigateLocation = FVector(-200.0f, 250.0f, 120.0f);
	ASREnemyCharacter::ReportNoise(World, BlockedInvestigateLocation, 4000.0f, nullptr);
	BlockedInvestigateStartDistance = FVector::Dist2D(BlockedInvestigateEnemy->GetActorLocation(), BlockedInvestigateLocation);
	if (!BlockedInvestigateEnemy->IsInvestigatingNoise())
	{
		Check(false, TEXT("Investigate routes around live level cover"),
			FString::Printf(TEXT("noise not heard at %.0f cm, hearing range %.0f cm"),
				BlockedInvestigateStartDistance, BlockedInvestigateEnemy->GetHearingRange()));
		BlockedInvestigateEnemy->Destroy();
		BlockedInvestigateEnemy = nullptr;
		Finish();
		return;
	}
	BlockedInvestigateMaxDetour = 0.0f;
	BlockedInvestigateTime = 0.0f;
	BlockedInvestigateStage = 1;
}

void ASRUtilitySelfTest::UpdateBlockedInvestigateChecks(float DeltaSeconds)
{
	BlockedInvestigateTime += DeltaSeconds;
	if (!BlockedInvestigateEnemy || !BlockedInvestigateEnemy->IsAlive() || !BlockedInvestigateEnemy->GetUtilityBrain())
	{
		Check(false, TEXT("Investigate routes around live level cover"), TEXT("enemy missing or dead"));
		if (BlockedInvestigateEnemy) { BlockedInvestigateEnemy->Destroy(); BlockedInvestigateEnemy = nullptr; }
		BlockedInvestigateStage = 0;
		Finish();
		return;
	}

	if (BlockedInvestigateStage == 1)
	{
		if (BlockedInvestigateTime < 0.15f)
		{
			return;
		}
		BlockedInvestigateEnemy->EvaluateDecisionNow();
		BlockedInvestigateStage = 2;
		BlockedInvestigateTime = 0.0f;
		return;
	}

	USRUtilityBrainComponent* Brain = BlockedInvestigateEnemy->GetUtilityBrain();
	const FVector Location = BlockedInvestigateEnemy->GetActorLocation();
	BlockedInvestigateMaxDetour = FMath::Max(BlockedInvestigateMaxDetour,
		FMath::Abs(Location.Y - BlockedInvestigateLocation.Y));
	const bool bInvestigating = BlockedInvestigateEnemy->IsInvestigatingNoise();
	if (!bInvestigating || BlockedInvestigateTime > 10.0f)
	{
		const float FinalDistance = FVector::Dist2D(Location, BlockedInvestigateLocation);
		const float ContextNoise = Brain ? Brain->Context.HeardNoise : 1.0f;
		const bool bArrived = !bInvestigating && FinalDistance <= 130.0f && ContextNoise <= 0.01f;
		Check(bArrived && BlockedInvestigateEnemy->CurrentActionId == TEXT("investigate")
			&& BlockedInvestigateMaxDetour > 60.0f,
			TEXT("Investigate routes around live level cover"),
			FString::Printf(TEXT("distance %.0f to %.0f cm after %.2f s, max detour %.0f cm, action=%s, context noise %.2f, location=%s"),
				BlockedInvestigateStartDistance, FinalDistance, BlockedInvestigateTime, BlockedInvestigateMaxDetour,
				*BlockedInvestigateEnemy->CurrentActionId.ToString(), ContextNoise, *Location.ToCompactString()));
		BlockedInvestigateEnemy->Destroy();
		BlockedInvestigateEnemy = nullptr;
		BlockedInvestigateStage = 0;
		StartBossAbilityCycleChecks();
	}
}

void ASRUtilitySelfTest::StartBossAbilityCycleChecks()
{
	BossCycleStage = 0;
	BossCycleTime = 0.0f;
	BossCycleFirstAbility = ESRBossAbility::None;
	FSRBossMemoryStore::Get().ResetForTest();
	UWorld* World = GetWorld();
	if (!World)
	{
		Check(false, TEXT("MiniBoss alternates Acid Pool and Volley in normal ability updates"), TEXT("world missing"));
		Finish();
		return;
	}
	FActorSpawnParameters Params;
	Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	BossCycleTarget = World->SpawnActor<ASRMarineCharacter>(ASRMarineCharacter::StaticClass(),
		FVector(-1000.0f, 1720.0f, 120.0f), FRotator::ZeroRotator, Params);
	BossCycleEnemy = World->SpawnActor<ASREnemyCharacter>(ASREnemyCharacter::StaticClass(),
		FVector(-1000.0f, 1500.0f, 120.0f), FRotator::ZeroRotator, Params);
	if (!BossCycleEnemy || !BossCycleTarget)
	{
		Check(false, TEXT("MiniBoss alternates Acid Pool and Volley in normal ability updates"),
			FString::Printf(TEXT("spawn failed: enemy=%s target=%s"),
				BossCycleEnemy ? TEXT("yes") : TEXT("no"), BossCycleTarget ? TEXT("yes") : TEXT("no")));
		if (BossCycleEnemy) { BossCycleEnemy->Destroy(); BossCycleEnemy = nullptr; }
		if (BossCycleTarget) { BossCycleTarget->Destroy(); BossCycleTarget = nullptr; }
		Finish();
		return;
	}
	BossCycleEnemy->SetEnemyArchetype(ESREnemyArchetype::AlienMiniBoss);
	BossCycleEnemy->BaseAimErrorDegrees = 0.0f;
	BossCycleEnemy->ApplyDifficultyMode(ESRDifficultyMode::Medium);
	BossCycleEnemy->ApplyCoopScaling(1);
	BossCycleEnemy->BossAcidWarningTime = 0.2f;
	BossCycleEnemy->BossVolleyInterval = 0.05f;
	BossCycleEnemy->SetCombatTarget(BossCycleTarget);
	if (USRUtilityBrainComponent* Brain = BossCycleEnemy->GetUtilityBrain())
	{
		Brain->bAutoEvaluate = false;
		Brain->bAutoFindPlayerMarines = false;
	}
	BossCycleStage = 1;
}

void ASRUtilitySelfTest::UpdateBossAbilityCycleChecks(float DeltaSeconds)
{
	BossCycleTime += DeltaSeconds;
	const auto FinishCycle = [this]()
	{
		if (BossCycleEnemy) { BossCycleEnemy->Destroy(); BossCycleEnemy = nullptr; }
		if (BossCycleTarget) { BossCycleTarget->Destroy(); BossCycleTarget = nullptr; }
		BossCycleStage = 0;
	};
	if (!BossCycleEnemy || !BossCycleEnemy->IsAlive() || !BossCycleTarget)
	{
		Check(false, TEXT("MiniBoss alternates Acid Pool and Volley in normal ability updates"),
			TEXT("enemy or target missing"));
		FinishCycle();
		Finish();
		return;
	}
	const int32 Uses = BossCycleEnemy->GetBossAbilityUseCount();
	if (BossCycleFirstAbility == ESRBossAbility::None && Uses >= 1)
	{
		BossCycleFirstAbility = BossCycleEnemy->GetLastBossAbility();
		BossCycleTime = 0.0f;
	}
	if (BossCycleFirstAbility != ESRBossAbility::None && Uses >= 2)
	{
		const ESRBossAbility SecondAbility = BossCycleEnemy->GetLastBossAbility();
		Check(BossCycleFirstAbility == ESRBossAbility::AcidPool
			&& SecondAbility == ESRBossAbility::Volley && Uses == 2,
			TEXT("MiniBoss alternates Acid Pool and Volley in normal ability updates"),
			FString::Printf(TEXT("first=%s second=%s uses=%d elapsed=%.2f s"),
				*UEnum::GetValueAsString(BossCycleFirstAbility),
				*UEnum::GetValueAsString(SecondAbility), Uses, BossCycleTime));
		FinishCycle();
		Finish();
		return;
	}
	if (BossCycleTime > 12.0f)
	{
		Check(false, TEXT("MiniBoss alternates Acid Pool and Volley in normal ability updates"),
			FString::Printf(TEXT("after %.2f s: first=%s last=%s uses=%d active=%s"),
				BossCycleTime, *UEnum::GetValueAsString(BossCycleFirstAbility),
				*UEnum::GetValueAsString(BossCycleEnemy->GetLastBossAbility()), Uses,
				*UEnum::GetValueAsString(BossCycleEnemy->GetActiveBossAbility())));
		FinishCycle();
		Finish();
	}
}

void ASRUtilitySelfTest::Check(bool bCondition, const FString& Step, const FString& Detail)
{
	++Checks;
	const FString Line = FString::Printf(TEXT("%s  %-58s %s"), bCondition ? TEXT("PASS") : TEXT("FAIL"), *Step, *Detail);
	Results.Add(Line);
	if (bCondition)
	{
		UE_LOG(LogAetherwakeEmpires, Log, TEXT("[UtilityTest] %s"), *Line);
	}
	else
	{
		++Failures;
		UE_LOG(LogAetherwakeEmpires, Error, TEXT("[UtilityTest] %s"), *Line);
	}
}

void ASRUtilitySelfTest::Finish()
{
	bDone = true;
	const FString Summary = FString::Printf(TEXT("RESULT: %s (%d checks, %d failed)"),
		Failures == 0 ? TEXT("PASS") : TEXT("FAIL"), Checks, Failures);
	Results.Add(Summary);
	UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[UtilityTest] %s"), *Summary);

	const FString Path = FPaths::ProjectSavedDir() / TEXT("UtilityIntelligenceTestReport.txt");
	FFileHelper::SaveStringToFile(FString::Join(Results, TEXT("\n")) + TEXT("\n"), *Path);

	if (APlayerController* PC = UGameplayStatics::GetPlayerController(this, 0))
	{
		UKismetSystemLibrary::QuitGame(this, PC, EQuitPreference::Quit, false);
	}
	else
	{
		FPlatformMisc::RequestExit(false);
	}
}
