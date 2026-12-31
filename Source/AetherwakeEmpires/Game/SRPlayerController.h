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

protected:
	virtual void BeginPlay() override;

private:
	void RefreshPendingFromMarine();
	TArray<FName> GetSelectablePaletteIds() const;
	TArray<FName> GetSelectableWeaponIds() const;

	bool bLoadoutScreenOpen = false;
	int32 PendingLoadoutPreset = 1;
	FName PendingLoadoutOutfit;
	FName PendingLoadoutPalette;
	FName PendingLoadoutWeapon;
};
