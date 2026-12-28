#pragma once

#include "CoreMinimal.h"
#include "Engine/DataAsset.h"
#include "SRTypes.h"
#include "SRLoadoutDataAsset.generated.h"

/**
 * A pre-deploy loadout asset. One instance per preset.
 * The armor math lives in static helpers so the UI, the Marine and the tests share it.
 */
UCLASS(BlueprintType)
class AETHERWAKEEMPIRES_API USRLoadoutDataAsset : public UPrimaryDataAsset
{
	GENERATED_BODY()

public:
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Loadout")
	FSRLoadoutPreset Preset;

	/** Base armor values per tier. The preset values in DefaultGame.ini must match these. */
	UFUNCTION(BlueprintPure, Category = "Loadout")
	static FSRArmorProfile GetArmorProfile(ESRArmorTier Tier);

	/** Outfit ID from the customization manifest for an armor tier. */
	UFUNCTION(BlueprintPure, Category = "Loadout")
	static FName GetOutfitId(ESRArmorTier Tier);

	/** Rigged skeletal mesh path for an armor tier. All tiers use the Marine skeleton. */
	UFUNCTION(BlueprintPure, Category = "Loadout")
	static FString GetMeshPath(ESRArmorTier Tier);
};
