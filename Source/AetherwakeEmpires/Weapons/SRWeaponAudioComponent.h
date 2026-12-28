#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "SRTypes.h"
#include "SRWeaponAudioComponent.generated.h"

class USoundWaveProcedural;

/** Procedural weapon sound events. No external audio assets are required. */
UENUM(BlueprintType)
enum class ESRWeaponSoundEvent : uint8
{
	Fire UMETA(DisplayName = "Fire"),
	DryFire UMETA(DisplayName = "Dry Fire"),
	ReloadStart UMETA(DisplayName = "Reload Start"),
	ReloadEnd UMETA(DisplayName = "Reload End"),
	PartEquip UMETA(DisplayName = "Part Equip"),
	PartScrap UMETA(DisplayName = "Part Scrap"),
	WeaponSwitch UMETA(DisplayName = "Weapon Switch")
};

/**
 * Generates short PCM waveforms for each weapon event and plays them as 2D sounds.
 * Counters record every triggered event so the headless harness can verify sound hooks.
 */
UCLASS(ClassGroup = (Weapon), meta = (BlueprintSpawnableComponent))
class AETHERWAKEEMPIRES_API USRWeaponAudioComponent : public UActorComponent
{
	GENERATED_BODY()

public:
	USRWeaponAudioComponent();

	void PlayEvent(ESRWeaponSoundEvent Event, ESRWeaponFamily Family, ESRArmorTier WeaponClass, float PitchScale = 1.0f);

	UFUNCTION(BlueprintPure, Category = "Audio")
	int32 GetFireCount() const { return FireCount; }
	UFUNCTION(BlueprintPure, Category = "Audio")
	int32 GetDryFireCount() const { return DryFireCount; }
	UFUNCTION(BlueprintPure, Category = "Audio")
	int32 GetReloadStartCount() const { return ReloadStartCount; }
	UFUNCTION(BlueprintPure, Category = "Audio")
	int32 GetReloadEndCount() const { return ReloadEndCount; }
	UFUNCTION(BlueprintPure, Category = "Audio")
	int32 GetPartEquipCount() const { return PartEquipCount; }
	UFUNCTION(BlueprintPure, Category = "Audio")
	int32 GetPartScrapCount() const { return PartScrapCount; }
	UFUNCTION(BlueprintPure, Category = "Audio")
	int32 GetWeaponSwitchCount() const { return WeaponSwitchCount; }
	UFUNCTION(BlueprintPure, Category = "Audio")
	int32 GetTotalEventCount() const;
	int32 GetLastGeneratedSampleCount() const { return LastGeneratedSampleCount; }
	FString GetLastEventName() const { return LastEventName; }

private:
	UPROPERTY(Transient)
	TArray<TObjectPtr<USoundWaveProcedural>> ActiveWaves;

	int32 FireCount = 0;
	int32 DryFireCount = 0;
	int32 ReloadStartCount = 0;
	int32 ReloadEndCount = 0;
	int32 PartEquipCount = 0;
	int32 PartScrapCount = 0;
	int32 WeaponSwitchCount = 0;
	int32 LastGeneratedSampleCount = 0;
	FString LastEventName;
	int32 WaveCounter = 0;
};
