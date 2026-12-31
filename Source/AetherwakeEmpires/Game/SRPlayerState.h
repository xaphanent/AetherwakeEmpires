#pragma once

#include "CoreMinimal.h"
#include "GameFramework/PlayerState.h"
#include "Loadout/SRCustomizationRuntime.h"
#include "SRPlayerState.generated.h"

struct FSRMarineProfile;

/** One purchased skill rank replicated to the owner and observers. */
USTRUCT(BlueprintType)
struct FSRSkillRank
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "Progression")
	FName SkillId = NAME_None;

	UPROPERTY(BlueprintReadOnly, Category = "Progression")
	int32 Rank = 0;
};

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

	UFUNCTION(BlueprintPure, Category = "Progression")
	int32 GetCurrency() const { return Currency; }

	UFUNCTION(BlueprintPure, Category = "Progression")
	int32 GetSkillRank(FName SkillId) const;

	/** True when the persistent profile has this gear or palette unlock id. */
	UFUNCTION(BlueprintPure, Category = "Progression")
	bool HasPersistentUnlock(FName UnlockId) const { return UnlockIds.Contains(UnlockId); }

	/** Server only. Carries the saved profile into this session and replicated state. */
	void ApplyProfileProgress(const FSRMarineProfile& Profile);
	/** Server only. Adds XP and grants one skill point per new level. */
	void AddExperience(int32 Amount);
	/** Server only. Adds mission credits. */
	void AddCurrency(int32 Amount);
	/** Server only. Keeps replicated credits equal to the saved profile after a purchase. */
	void SetCurrency(int32 NewCurrency);
	/** Server only. Records a successful skill purchase after the profile store saved it. */
	bool ApplySkillPurchase(FName SkillId);
	/** Server only. Records a saved gear or palette unlock for replication. */
	void GrantPersistentUnlock(FName UnlockId);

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

	UPROPERTY(ReplicatedUsing = OnRep_Progression, BlueprintReadOnly, Category = "Progression")
	int32 Currency = 0;

	UPROPERTY(ReplicatedUsing = OnRep_Progression, BlueprintReadOnly, Category = "Progression")
	TArray<FSRSkillRank> SkillRanks;

	UPROPERTY(ReplicatedUsing = OnRep_Progression, BlueprintReadOnly, Category = "Progression")
	TArray<FName> UnlockIds;

	/** In-game progression unlocks and IAP store ownership, tracked as separate lists. */
	UPROPERTY(ReplicatedUsing = OnRep_Customization, BlueprintReadOnly, Category = "Customization")
	FSRCustomizationProfile CustomizationProfile;
};
