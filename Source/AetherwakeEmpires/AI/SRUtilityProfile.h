#pragma once

#include "CoreMinimal.h"
#include "Engine/DataAsset.h"
#include "AI/SRUtilityTypes.h"
#include "SRUtilityProfile.generated.h"

/**
 * A reusable set of Utility Intelligence decisions. Assign one to an enemy brain
 * or to a Decision Making Preview asset.
 */
UCLASS(BlueprintType)
class AETHERWAKEEMPIRES_API USRUtilityProfile : public UDataAsset
{
	GENERATED_BODY()

public:
	USRUtilityProfile();

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Utility Intelligence")
	TArray<FSRUtilityDecision> Decisions;

	/** Evaluates this profile with the same code that runs in the game. */
	UFUNCTION(BlueprintPure, Category = "Utility Intelligence")
	FSRUtilitySelection EvaluateSelection(const FSRUtilityContext& Context, const TArray<FSRUtilityTarget>& Targets) const;

	/** Default combat decision set used when no profile asset is assigned. */
	static TArray<FSRUtilityDecision> MakeDefaultDecisions();
};
