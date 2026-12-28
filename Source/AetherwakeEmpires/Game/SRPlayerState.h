#pragma once

#include "CoreMinimal.h"
#include "GameFramework/PlayerState.h"
#include "Loadout/SRCustomizationRuntime.h"
#include "SRPlayerState.generated.h"

/**
 * Persistent-progress carrier for co-op: shared world, individual progression.
 * One skill point per level. The skill tree spends them in M5.
 */
UCLASS()
class AETHERWAKEEMPIRES_API ASRPlayerState : public APlayerState
{
	GENERATED_BODY()

public:
	ASRPlayerState();

	virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;

	UFUNCTION(BlueprintPure, Category = "Progression")
	int32 GetExperience() const { return Experience; }

	UFUNCTION(BlueprintPure, Category = "Progression")
	int32 GetMarineLevel() const { return Level; }

	UFUNCTION(BlueprintPure, Category = "Progression")
	int32 GetSkillPoints() const { return SkillPoints; }

	/** Server only. Adds XP and grants one skill point per new level. */
	void AddExperience(int32 Amount);

	const FSRCustomizationProfile& GetCustomizationProfile() const { return CustomizationProfile; }

	/** True when the palette is unlocked through its own source (in-game or IAP). */
	UFUNCTION(BlueprintPure, Category = "Customization")
	bool IsPaletteUnlocked(FName PaletteId) const;

	/** Server only. Grants an in-game source palette unlock. Cannot grant IAP ownership. */
	UFUNCTION(BlueprintCallable, Category = "Customization")
	bool GrantInGamePaletteUnlock(FName PaletteId);

	/** Server only. Grants IAP palette ownership. Cannot grant an in-game unlock. */
	UFUNCTION(BlueprintCallable, Category = "Customization")
	bool GrantIapPaletteOwnership(FName PaletteId);

	/** True when every palette in the store bundle is owned through IAP. */
	UFUNCTION(BlueprintPure, Category = "Customization")
	bool IsStoreBundleOwned(FName BundleId) const;

	/** Server only. Grants every IAP palette in a store bundle. */
	UFUNCTION(BlueprintCallable, Category = "Customization")
	bool GrantIapBundlePurchase(FName BundleId);

protected:
	void RecomputeLevel();

	UFUNCTION()
	void OnRep_Progression();

	UFUNCTION()
	void OnRep_Customization();

	UPROPERTY(ReplicatedUsing = OnRep_Progression, BlueprintReadOnly, Category = "Progression")
	int32 Experience = 0;

	UPROPERTY(ReplicatedUsing = OnRep_Progression, BlueprintReadOnly, Category = "Progression")
	int32 Level = 1;

	UPROPERTY(ReplicatedUsing = OnRep_Progression, BlueprintReadOnly, Category = "Progression")
	int32 SkillPoints = 0;

	/** In-game progression unlocks and IAP store ownership, tracked as separate lists. */
	UPROPERTY(ReplicatedUsing = OnRep_Customization, BlueprintReadOnly, Category = "Customization")
	FSRCustomizationProfile CustomizationProfile;
};
