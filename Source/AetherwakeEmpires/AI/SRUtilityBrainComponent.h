#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "AI/SRUtilityTypes.h"
#include "SRUtilityBrainComponent.generated.h"

class USRUtilityProfile;

DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FSRUtilityDecisionChosen, const FSRUtilitySelection&, Selection);

/**
 * Runs Utility Intelligence for its owner. It scores every decision for every target,
 * keeps the best target for each decision, selects the highest scoring decision,
 * and broadcasts the selection for the owner or a Blueprint to execute.
 */
UCLASS(ClassGroup = (AI), meta = (BlueprintSpawnableComponent, DisplayName = "Utility Intelligence Brain"))
class AETHERWAKEEMPIRES_API USRUtilityBrainComponent : public UActorComponent
{
	GENERATED_BODY()

public:
	USRUtilityBrainComponent();

	virtual void BeginPlay() override;
	virtual void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction) override;

	/** Decision set. Empty uses the built-in combat decisions. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Utility Intelligence")
	TObjectPtr<USRUtilityProfile> Profile = nullptr;

	/** Live facts about this agent. An enemy actor fills these from its stats each tick. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Utility Intelligence")
	FSRUtilityContext Context;

	/** Optional fixed targets for tests or design-time use. When set, they win over target actors. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Utility Intelligence")
	TArray<FSRUtilityTarget> TargetSamples;

	/** Optional actors to score as targets. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Utility Intelligence")
	TArray<TObjectPtr<AActor>> TargetActors;

	/** When true, target actors are built from hostile Marines and enemy factions in the world. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Utility Intelligence")
	bool bAutoFindPlayerMarines = false;

	/** Seconds between decision evaluations. Lower values react faster. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Utility Intelligence", meta = (ClampMin = "0.02", ClampMax = "10.0"))
	float EvaluationInterval = 0.35f;

	/** Start evaluating as soon as this component begins play. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Utility Intelligence")
	bool bAutoEvaluate = true;

	/** Execute only when the winning decision or target changes. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Utility Intelligence")
	bool bExecuteOnlyWhenDecisionChanges = false;

	UPROPERTY(BlueprintAssignable, Category = "Utility Intelligence")
	FSRUtilityDecisionChosen OnDecisionChosen;

	UFUNCTION(BlueprintPure, Category = "Utility Intelligence")
	const TArray<FSRUtilityDecision>& GetDecisions() const;

	/** Runs one decision tick now and executes the selected decision. */
	UFUNCTION(BlueprintCallable, Category = "Utility Intelligence")
	bool EvaluateNow();

	/** Runs the decision logic without executing or storing state. */
	UFUNCTION(BlueprintPure, Category = "Utility Intelligence")
	FSRUtilitySelection EvaluateSelection(const FSRUtilityContext& InContext, const TArray<FSRUtilityTarget>& InTargets) const;

	UFUNCTION(BlueprintPure, Category = "Utility Intelligence")
	static FSRUtilitySelection EvaluateWithProfile(const USRUtilityProfile* InProfile, const FSRUtilityContext& InContext, const TArray<FSRUtilityTarget>& InTargets);

	UFUNCTION(BlueprintPure, Category = "Utility Intelligence")
	const FSRUtilitySelection& GetLastSelection() const { return LastSelection; }

	void SetEvaluationInterval(float NewInterval);
	void SetTargetRange(float NewRange);

protected:
	void BuildRuntimeTargets(TArray<FSRUtilityTarget>& OutTargets) const;
	bool BuildLiveTarget(AActor* TargetActor, FSRUtilityTarget& OutTarget) const;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Utility Intelligence", Transient)
	FSRUtilitySelection LastSelection;

	float EvaluationTimer = 0.0f;
	bool bHasExecutedDecision = false;
	FName LastExecutedDecisionId = NAME_None;
	FName LastExecutedTargetId = NAME_None;
};
