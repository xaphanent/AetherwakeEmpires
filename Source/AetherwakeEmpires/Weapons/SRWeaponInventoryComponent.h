#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "SRTypes.h"
#include "SRWeaponInventoryComponent.generated.h"

class ASRWeaponBase;
class USRWeaponAudioComponent;

/** Saved build for one catalog weapon, replicated as an array entry. */
USTRUCT(BlueprintType)
struct FSRWeaponBuildEntry
{
	GENERATED_BODY()

	UPROPERTY()
	FName WeaponId = NAME_None;

	UPROPERTY()
	FSRWeaponBuild Build;
};

/**
 * Server-authoritative part inventory for the Marine. It owns loose parts, alloy, the
 * twelve-weapon armory and the saved six-slot build for every catalog weapon.
 * Scrapping and upgrading follow the design document tables.
 */
UCLASS(ClassGroup = (Weapon), meta = (BlueprintSpawnableComponent))
class AETHERWAKEEMPIRES_API USRWeaponInventoryComponent : public UActorComponent
{
	GENERATED_BODY()

public:
	USRWeaponInventoryComponent();

	virtual void BeginPlay() override;
	virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;

	/** Give the starter six parts, alloy and all twelve armory weapons once. Authority only. */
	void GrantStarterKit();

	bool AddPart(FSRPartInstance Part);
	bool RemovePart(int32 Serial);
	const FSRPartInstance* FindPart(int32 Serial) const;
	const TArray<FSRPartInstance>& GetParts() const { return Parts; }
	int32 GetPartCount() const { return Parts.Num(); }
	int32 GetMaxParts() const { return MaxParts; }

	int32 GetAlloy() const { return Alloy; }
	void AddAlloy(int32 Amount);

	/** Remove a loose part and add alloy equal to its rarity scrap yield. Returns the yield. */
	int32 ScrapPart(int32 Serial, USRWeaponAudioComponent* AudioForEvent = nullptr);

	/** Spend alloy to add one upgrade level to a loose part. */
	bool UpgradePart(int32 Serial);

	/** Spend alloy to upgrade the part currently fitted to a weapon slot. */
	bool UpgradeEquippedPart(ASRWeaponBase* Weapon, ESRWeaponModSlot Slot);

	/** Move a loose part into the weapon slot. The replaced part returns to the inventory. */
	bool EquipPart(int32 Serial, ASRWeaponBase* Weapon);

	/** Move a fitted part back into the inventory. */
	bool UnequipPart(ASRWeaponBase* Weapon, ESRWeaponModSlot Slot);

	/** Fit the next loose part for this slot, cycling through the parts in catalog order. */
	bool CyclePartForSlot(ASRWeaponBase* Weapon, ESRWeaponModSlot Slot, int32 Direction = 1);

	FSRWeaponBuild GetBuildForWeapon(FName WeaponId) const;
	void SaveBuildForWeapon(ASRWeaponBase* Weapon);

	const TArray<FName>& GetOwnedWeaponIds() const { return OwnedWeaponIds; }
	bool OwnsWeapon(FName WeaponId) const;
	void AddOwnedWeapon(FName WeaponId);

private:
	UPROPERTY(Replicated)
	TArray<FSRPartInstance> Parts;

	UPROPERTY(Replicated)
	int32 Alloy = 0;

	UPROPERTY(Replicated)
	TArray<FName> OwnedWeaponIds;

	/** Saved slot builds per catalog weapon ID. */
	UPROPERTY(Replicated)
	TArray<FSRWeaponBuildEntry> Builds;

	UPROPERTY(EditAnywhere, Category = "Inventory")
	int32 MaxParts = 50;

	int32 NextSerial = 1;
	bool bStarterGranted = false;
};
