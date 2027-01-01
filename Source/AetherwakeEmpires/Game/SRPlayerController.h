#pragma once

#include "CoreMinimal.h"
#include "GameFramework/PlayerController.h"
#include "SRPlayerController.generated.h"

UCLASS()
class AETHERWAKEEMPIRES_API ASRPlayerController : public APlayerController
{
	GENERATED_BODY()

public:
	ASRPlayerController();

	/** Client release retry on the controller channel, which stays open when the Marine channel closes. */
	UFUNCTION(Server, Unreliable)
	void Server_StopMarineFiring(int32 FireSeq, float HoldSeconds);

	// ----------------------------------------------------------- sector map
	/** True when the current map is the sector map. */
	UFUNCTION(BlueprintPure, Category = "Sector")
	bool IsOnSectorMap() const;

	/** Move the local station selection by Direction (+1 or -1), wrapping at the ends. */
	UFUNCTION(BlueprintCallable, Category = "Sector")
	void CycleSectorStation(int32 Direction = 1);

	/** Ask the server to deploy to the selected station. */
	UFUNCTION(BlueprintCallable, Category = "Sector")
	void DeployToSelectedStation();

	UFUNCTION(BlueprintPure, Category = "Sector")
	int32 GetSectorSelectedStationIndex() const;

	UFUNCTION(Server, Reliable)
	void Server_RequestDeployToStation(int32 StationIndex);

	// ------------------------------------------------------ pre-deploy loadout
	/** Open the pre-deploy loadout screen, starting from the Marine's current loadout. */
	UFUNCTION(BlueprintCallable, Category = "Loadout")
	void OpenLoadoutScreen();

	UFUNCTION(BlueprintCallable, Category = "Loadout")
	void CloseLoadoutScreen();

	UFUNCTION(BlueprintPure, Category = "Loadout")
	bool IsLoadoutScreenOpen() const { return bLoadoutScreenOpen; }

	/** Move the pending armor preset by Direction (+1 or -1), wrapping at the ends. */
	UFUNCTION(BlueprintCallable, Category = "Loadout")
	void CycleLoadoutPreset(int32 Direction = 1);

	/** Move the pending palette through the palettes this player has unlocked. */
	UFUNCTION(BlueprintCallable, Category = "Loadout")
	void CycleLoadoutPalette(int32 Direction = 1);

	/** Move the pending outfit through the customization manifest. */
	UFUNCTION(BlueprintCallable, Category = "Loadout")
	void CycleLoadoutOutfit(int32 Direction = 1);

	/** Move the pending weapon through the catalog weapons this Marine owns. */
	UFUNCTION(BlueprintCallable, Category = "Loadout")
	void CycleLoadoutWeapon(int32 Direction = 1);

	/** Send the pending loadout to the server, which validates, applies and saves it. */
	UFUNCTION(BlueprintCallable, Category = "Loadout")
	void ConfirmLoadout();

	UFUNCTION(BlueprintPure, Category = "Loadout")
	int32 GetPendingLoadoutPreset() const { return PendingLoadoutPreset; }

	UFUNCTION(BlueprintPure, Category = "Loadout")
	FName GetPendingLoadoutOutfit() const { return PendingLoadoutOutfit; }

	UFUNCTION(BlueprintPure, Category = "Loadout")
	FName GetPendingLoadoutPalette() const { return PendingLoadoutPalette; }

	UFUNCTION(BlueprintPure, Category = "Loadout")
	FName GetPendingLoadoutWeapon() const { return PendingLoadoutWeapon; }

	// ------------------------------------------------------ skills / Quartermaster
	UFUNCTION(BlueprintCallable, Category = "Progression")
	void CycleSkill(int32 Direction = 1);

	UFUNCTION(BlueprintCallable, Category = "Progression")
	void BuySelectedSkill();

	UFUNCTION(BlueprintCallable, Category = "Quartermaster")
	void CycleQuartermasterItem(int32 Direction = 1);

	UFUNCTION(BlueprintCallable, Category = "Quartermaster")
	void BuySelectedQuartermasterItem();

	UFUNCTION(BlueprintPure, Category = "Progression")
	int32 GetSelectedSkillIndex() const { return SelectedSkillIndex; }

	UFUNCTION(BlueprintPure, Category = "Quartermaster")
	FName GetSelectedQuartermasterItemId() const;

	UFUNCTION(BlueprintPure, Category = "Quartermaster")
	int32 GetSelectedQuartermasterIndex() const { return SelectedQuartermasterIndex; }

	UFUNCTION(BlueprintPure, Category = "Progression")
	int32 GetProgressionExperience() const;

	UFUNCTION(BlueprintPure, Category = "Progression")
	int32 GetProgressionRank() const;

	UFUNCTION(BlueprintPure, Category = "Progression")
	int32 GetProgressionSkillPoints() const;

	UFUNCTION(BlueprintPure, Category = "Quartermaster")
	int32 GetProgressionCurrency() const;

	UFUNCTION(BlueprintPure, Category = "Progression")
	int32 GetPlayerSkillRank(FName SkillId) const;

	UFUNCTION(BlueprintPure, Category = "Quartermaster")
	bool IsQuartermasterItemOwned(FName ItemId) const;

protected:
	virtual void BeginPlay() override;
	virtual void Tick(float DeltaSeconds) override;

private:
	void UpdateAcidCuePrewarm();
	void RefreshPendingFromMarine();
	TArray<FName> GetSelectablePaletteIds() const;
	TArray<FName> GetSelectableWeaponIds() const;

	bool bPendingInitialLoadoutOpen = false;
	bool bLoadoutScreenOpen = false;
	int32 PendingLoadoutPreset = 1;
	FName PendingLoadoutOutfit;
	FName PendingLoadoutPalette;
	FName PendingLoadoutWeapon;
	int32 SelectedSkillIndex = 0;
	int32 SelectedQuartermasterIndex = 0;
	int32 SectorSelectedStationIndex = 0;
	bool bSectorSelectionTouched = false;

	/** One-time tiny off-size draw of the Acid Pool marker so its material is ready for the first warning. */
	UPROPERTY(Transient)
	TObjectPtr<AActor> AcidCuePrewarmActor;
	float AcidCuePrewarmStartTime = -1.0f;
	FVector AcidCuePrewarmCameraRef = FVector::ZeroVector;
	int32 AcidCuePrewarmStableTicks = 0;
	int32 AcidCuePrewarmFrames = 0;
};
