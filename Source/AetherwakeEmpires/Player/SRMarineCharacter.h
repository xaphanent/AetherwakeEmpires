#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Character.h"
#include "Components/SkeletalMeshComponent.h"
#include "SRTypes.h"
#include "SRMarineCharacter.generated.h"

class ASRCoverActor;
class ASREnemyCharacter;
class ASRLootCrate;
class ASRStationObjective;
class ASRWeaponBase;
class ASRWeaponBench;
class UAnimMontage;
class UAnimSequence;
class UCameraComponent;
class UInputAction;
class UInputMappingContext;
class UMaterialInterface;
class USRCoverComponent;
class USpringArmComponent;
class USpotLightComponent;
class UStaticMeshComponent;
class USRWeaponInventoryComponent;
struct FDamageEvent;
struct FInputActionValue;

/** Replicated station/bench panel notice text and display time. */
USTRUCT()
struct FSRStationNoticeState
{
	GENERATED_BODY()

	UPROPERTY()
	FString Text;

	UPROPERTY()
	float Duration = 4.0f;
};

/** Rigged Marine body mesh that applies the runtime two-bone arm IK before the pose is finalized. */
UCLASS()
class AETHERWAKEEMPIRES_API USRMarineSkeletalMeshComponent : public USkeletalMeshComponent
{
	GENERATED_BODY()

public:
	virtual void FinalizeBoneTransform() override;
};

/**
 * The persistent elite Marine. One-man killing machine: weighty cover movement,
 * roadie run, slide, roll, vault, and a loadout chosen before the deploy.
 *
 * All gameplay state that co-op partners must see is replicated. Input that changes
 * the world runs through Server RPCs on this class.
 */
UCLASS()
class AETHERWAKEEMPIRES_API ASRMarineCharacter : public ACharacter
{
	GENERATED_BODY()

public:
	ASRMarineCharacter(const FObjectInitializer& ObjectInitializer);

	virtual void BeginPlay() override;
	virtual void Tick(float DeltaSeconds) override;
	virtual void SetupPlayerInputComponent(UInputComponent* PlayerInputComponent) override;
	virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;
	virtual bool IsNetRelevantFor(const AActor* RealViewer, const AActor* ViewTarget, const FVector& SrcLocation) const override;
	virtual float TakeDamage(float DamageAmount, const FDamageEvent& DamageEvent, AController* EventInstigator, AActor* DamageCauser) override;

	// ------------------------------------------------------------------ queries
	UFUNCTION(BlueprintPure, Category = "Marine")
	bool IsAlive() const { return Health > 0.0f; }

	UFUNCTION(BlueprintPure, Category = "Marine")
	ESRFaction GetFaction() const { return ESRFaction::Marines; }

	UFUNCTION(BlueprintPure, Category = "Marine")
	float GetHealth() const { return Health; }

	UFUNCTION(BlueprintPure, Category = "Marine")
	float GetMaxHealth() const;

	UFUNCTION(BlueprintPure, Category = "Marine")
	float GetLoadoutDamageResistance() const { return LoadoutDamageResistance; }

	UFUNCTION(BlueprintPure, Category = "Marine")
	ESRArmorTier GetArmorTier() const { return ArmorTier; }

	UFUNCTION(BlueprintPure, Category = "Marine")
	bool IsSprinting() const { return bIsSprinting; }

	UFUNCTION(BlueprintPure, Category = "Marine")
	bool IsSliding() const { return bIsSliding; }
	FVector GetSlideDirection() const { return SlideDirection; }
	FVector GetSlideStartLocation() const { return SlideStartLocation; }
	FVector GetSlideEndTarget() const { return SlideEndTarget; }
	float GetSlideSpeed() const;
	/** World time when the evade cooldown ends. */
	float GetEvadeCooldownEndTime() const { return NextEvadeTime; }

	/** Slide curve helpers shared by the slide movement and its end speed. */
	float SlideCurveDistance(float Time, float EffectiveFriction) const;
	float SlideCurveTime(float Distance, float EffectiveFriction) const;

	/** Starts the slide duration timer on the first movement tick that moves the slide. */
	void NotifySlideMoved();

	UFUNCTION(BlueprintPure, Category = "Marine")
	bool IsAiming() const { return bIsAiming; }

	UFUNCTION(BlueprintPure, Category = "Marine")
	bool IsFlashBlinded() const;

	/** Remaining flashbang blindness, in seconds. Server-authoritative and replicated. */
	UFUNCTION(BlueprintPure, Category = "Marine")
	float GetFlashBlindRemaining() const { return FlashBlindRemaining; }

	UFUNCTION(BlueprintPure, Category = "Marine")
	bool IsInCover() const;

	/** True while standing behind tall cover without leaning out far enough to shoot around it. */
	UFUNCTION(BlueprintPure, Category = "Marine")
	bool IsTallCoverFiringBlocked() const;

	UFUNCTION(BlueprintPure, Category = "Marine")
	bool IsCrouchingForCover() const { return bCoverCrouching; }

	/** True in medium cover within the raised limit: the Marine stands at the wall with the weapon over the rim; fire stays blocked without a lean. */
	UFUNCTION(BlueprintPure, Category = "Marine")
	bool IsRaisedCoverStanding() const { return bCoverStanding; }

	UFUNCTION(BlueprintPure, Category = "Marine")
	int32 GetGrenadeCount() const { return GrenadeCount; }

	UFUNCTION(BlueprintPure, Category = "Marine")
	ESRGrenadeType GetSelectedGrenade() const { return SelectedGrenade; }

	/** True while the helmet flashlight is on and has battery charge. */
	UFUNCTION(BlueprintPure, Category = "Flashlight")
	bool IsFlashlightOn() const { return bFlashlightOn && FlashlightChargeSeconds > 0.0f; }

	/** Remaining flashlight battery charge, in seconds. */
	UFUNCTION(BlueprintPure, Category = "Flashlight")
	float GetFlashlightCharge() const { return FlashlightChargeSeconds; }

	/** Remaining flashlight charge as a 0 to 1 fraction. */
	UFUNCTION(BlueprintPure, Category = "Flashlight")
	float GetFlashlightChargeFraction() const;

	/** Number of spare batteries carried for the flashlight. */
	UFUNCTION(BlueprintPure, Category = "Flashlight")
	int32 GetSpareBatteryCount() const { return SpareBatteries; }

	/** Helmet spotlight component, exposed for HUD and test checks. */
	USpotLightComponent* GetHelmetFlashlight() const { return HelmetFlashlight; }

	/** Turn the helmet flashlight on or off, or request the change from the server. */
	UFUNCTION(BlueprintCallable, Category = "Flashlight")
	void ToggleFlashlight();

	/** Server: add one spare battery if there is room. Returns true when the pickup is used. */
	bool GrantSpareBattery();

	/** Test hook: set the remaining charge on the authoritative copy. */
	void SetFlashlightChargeForTest(float Seconds);

	/** Test hook: restore full health on the authoritative copy. */
	void ResetHealthForTest();

	UFUNCTION(BlueprintPure, Category = "Marine")
	ASRWeaponBase* GetEquippedWeapon() const { return EquippedWeapon; }

	UFUNCTION(BlueprintPure, Category = "Weapon")
	USRWeaponInventoryComponent* GetWeaponInventory() const { return WeaponInventory; }

	/** True while the local weapon bench panel is open. */
	UFUNCTION(BlueprintPure, Category = "Bench")
	bool IsWeaponBenchOpen() const { return bWeaponBenchOpen; }

	int32 GetBenchSelectedSlot() const { return BenchSelectedSlot; }
	int32 GetBenchSelectedLooseSerial() const { return BenchSelectedLooseSerial; }
	ASRWeaponBench* GetNearbyWeaponBench() const { return NearbyWeaponBench.Get(); }
	ASRLootCrate* GetNearbyLootCrate() const { return NearbyLootCrate.Get(); }
	ASRStationObjective* GetNearbyStationObjective() const { return NearbyStationObjective.Get(); }
	const FString& GetStationNotice() const { return StationNotice; }
	float GetStationNoticeRemaining() const;
	void SetStationNotice(const FString& Text, float Duration = 4.0f);
	bool IsNearWeaponBench() const;
	ASRWeaponBench* FindNearbyWeaponBench() const;
	ASRLootCrate* FindNearbyLootCrate() const;
	ASRStationObjective* FindNearbyStationObjective() const;
	/** Refresh the cached nearest bench and unopened crate around this Marine. */
	void RefreshStationInteraction();

	/** Authority: equip a catalog weapon by ID, keeping its saved six-slot build. */
	bool EquipWeaponById(FName WeaponId);

	/** Server check for a pre-deploy loadout: preset, outfit, palette unlock and weapon ownership. */
	UFUNCTION(BlueprintCallable, Category = "Loadout")
	bool ValidateDeployLoadout(int32 PresetIndex, FName OutfitId, FName PaletteId, FName WeaponId, FString& OutError) const;

	/** Server: validate, apply through the armor, palette and weapon systems, and save the choice. */
	UFUNCTION(BlueprintCallable, Category = "Loadout")
	bool ApplyDeployLoadout(int32 PresetIndex, FName OutfitId, FName PaletteId, FName WeaponId);

	// ------------------------------------------------------- progression / store
	UFUNCTION(BlueprintPure, Category = "Progression")
	int32 GetSkillRank(FName SkillId) const;

	/** Server only. Validates, saves and applies one Quartermaster purchase. */
	UFUNCTION(BlueprintCallable, Category = "Quartermaster")
	bool ApplyQuartermasterPurchase(FName ItemId);

	UFUNCTION(BlueprintCallable, Category = "Quartermaster")
	bool ValidateQuartermasterPurchase(FName ItemId, FString& OutError) const;

	/** Server only. Purchases one skill rank with a saved skill point and applies its effect. */
	UFUNCTION(BlueprintCallable, Category = "Progression")
	bool ApplyPurchaseSkill(FName SkillId);

	/** Reapplies movement and weapon effects after skill ranks change or replicate. */
	void RefreshSkillEffects();

	UFUNCTION(BlueprintPure, Category = "Progression")
	float GetSkillMoveSpeedMultiplier() const;

	UFUNCTION(BlueprintPure, Category = "Progression")
	float GetSkillDamageMultiplier() const;

	/** Authority: cycle to the next (+1) or previous (-1) owned catalog weapon. */
	bool CycleCatalogWeapon(int32 Direction);

	UFUNCTION(BlueprintPure, Category = "Marine")
	USRCoverComponent* GetCoverComponent() const { return CoverComponent; }

	UFUNCTION(BlueprintPure, Category = "Marine")
	float GetLeanAmount() const;

	UFUNCTION(BlueprintPure, Category = "Marine")
	float GetArmorSpeedScale() const { return LoadoutSpeedScale; }

	/** Armor changes how high a vault this Marine can clear. */
	float GetVaultHeightLimit() const;

	FVector GetCameraLocation() const;
	FRotator GetCameraRotation() const;

	UFUNCTION(BlueprintPure, Category = "Marine")
	float GetCameraFov() const;

	/** True when the rigged Marine skeletal mesh is assigned to this character. */
	UFUNCTION(BlueprintPure, Category = "Marine")
	bool HasSkeletalMarineMesh() const;

	/** Outfit ID selected by the current loadout and validated against the customization manifest. */
	UFUNCTION(BlueprintPure, Category = "Customization")
	FName GetLoadoutOutfitId() const { return LoadoutOutfitId; }

	/** Palette ID currently selected for the Marine. */
	UFUNCTION(BlueprintPure, Category = "Customization")
	FName GetLoadoutPaletteId() const { return LoadoutPaletteId; }

	/** Palette material instance currently applied to the Marine mesh. */
	UFUNCTION(BlueprintPure, Category = "Customization")
	UMaterialInterface* GetAppliedPaletteMaterial() const { return AppliedPaletteMaterial; }

	/** Select and apply a palette on the server, or request it from the owning client. */
	UFUNCTION(BlueprintCallable, Category = "Customization")
	bool ApplyLoadoutPalette(FName PaletteId);

	/** Select an outfit on the server, or request it from the owning client, and switch the rigged mesh. */
	UFUNCTION(BlueprintCallable, Category = "Customization")
	bool ApplyLoadoutOutfit(FName OutfitId);

	/** True while the vault montage plays on the single-node animation instance. */
	UFUNCTION(BlueprintPure, Category = "Marine")
	bool IsVaultAnimationPlaying() const;

	/** Number of times the real vault montage started on this copy. */
	int32 GetVaultAnimationPlayCount() const { return VaultAnimationPlayCount; }

	/** Play rate used to fit the vault montage to the capsule path time. */
	float GetVaultAnimationPlayRate() const { return VaultAnimationPlayRate; }

	/** Name of the vault clip asset (AS_Vault) used by the last vault start. */
	FString GetVaultAnimationClipName() const { return VaultAnimationClipName; }

	/** Name of the asset passed to the animation instance by the last vault start. */
	FString GetVaultAnimationAssetName() const { return VaultAnimationAssetName; }

	/** Active looping body montage for locomotion or cover, or null before the first update. */
	UFUNCTION(BlueprintPure, Category = "Animation")
	UAnimMontage* GetActiveBodyAnimationMontage() const { return ActiveBodyAnimationMontage; }

	/** Asset name of the active body montage, for example AM_Run_Rifle. */
	UFUNCTION(BlueprintPure, Category = "Animation")
	FString GetActiveBodyAnimationName() const { return ActiveBodyAnimationName; }

	/** Body animation state: Idle, Walk, Run, Sprint or CoverCrouching. */
	UFUNCTION(BlueprintPure, Category = "Animation")
	FString GetBodyAnimationStateName() const { return BodyAnimationStateName; }

	/** Weapon family that selects the active body montage. */
	UFUNCTION(BlueprintPure, Category = "Animation")
	FString GetBodyAnimationFamilyName() const { return BodyAnimationFamilyName; }

	UFUNCTION(BlueprintPure, Category = "Animation")
	float GetBodyAnimationPlayRate() const { return BodyAnimationPlayRate; }

	/** Number of body montage changes on this copy. */
	UFUNCTION(BlueprintPure, Category = "Animation")
	int32 GetBodyAnimationChangeCount() const { return BodyAnimationChangeCount; }

	/** True while a looping body montage plays on this copy. */
	UFUNCTION(BlueprintPure, Category = "Animation")
	bool IsBodyAnimationPlaying() const;

	/** Current position in the active body montage, in seconds. */
	UFUNCTION(BlueprintPure, Category = "Animation")
	float GetBodyAnimationPosition() const;

	/** Play length of the active body montage, in seconds. */
	UFUNCTION(BlueprintPure, Category = "Animation")
	float GetBodyAnimationLength() const;

	/** Last body montage change time, in world seconds. */
	float GetLastBodyAnimationChangeTime() const { return LastBodyAnimationChangeTime; }

	/** Starts the real vault montage on this machine and syncs remote copies. */
	void PlayVaultAnimation(float DurationSeconds);
	void StopVaultAnimation();

	/** True when the vault montage on the Marine skeleton is assigned. */
	bool HasVaultMontage() const;

	/** Load the rigged Marine mesh when customization is applied, not in the class constructor. */
	void ResolveMarineMesh();

	/** Load AM_Vault and AS_Vault when a vault starts, not in the class constructor. */
	void ResolveVaultAssets();

	/** Select and play the looping body montage for the current state and weapon family. */
	void UpdateBodyAnimation(float DeltaSeconds);

	/** Forget the active body montage so the next update plays it again. */
	void ResetBodyAnimationState();

	UAnimMontage* ResolveBodyAnimationMontage(const FString& MontageName);
	FString ResolveBodyAnimationFamily() const;
	float ResolveBodyAnimationRate(const FString& State, const FString& Family) const;
	void UpdateHeavyFootsteps(float DeltaSeconds);
	void ResetHeavyFootsteps();

	/** Focused test hook: make this Marine irrelevant to a client during the Marine channel impact test. */
	void SetImpactTestNetIrrelevant(bool bNewIrrelevant) { bImpactTestNetIrrelevant = bNewIrrelevant; }

	/** Called by the cover component when the Marine takes low or high cover. */
	void SetCoverCrouch(bool bNewCrouching);
	void SetCoverStanding(bool bNewStanding);
	void ApplyFlashbang(float BlindDuration);

	/** True after the local player input mapping is ready for simulated keys. */
	bool IsInputMappingReady() const { return bInputMappingReady; }

	/** True when the local player's Enhanced Input context is active for simulated keys. */
	bool IsInputContextReady() const;

	/** Number of fire presses that reached the local fire action. */
	int32 GetClientFireSeq() const { return ClientFireSeq; }

	/** Adds an aim kick to the owning controller. Called for each shot on the local player. */
	void AddRecoil(float PitchDegrees, float YawDegrees);

	/** Plays the short per-shot camera shake on the local player. */
	void PlayFireShake(float Scale);

	/** Plays the small per-step camera shake for Heavy armor on the local player. */
	void PlayHeavyStepShake();

	/**
	 * Scale the last shot asked for, so a data run can log it. A value above zero with the played
	 * flag false means the shake was skipped. Zero means the shot asked for no shake.
	 */
	UFUNCTION(BlueprintPure, Category = "Marine")
	float GetLastFireShakeScale() const { return LastFireShakeScale; }

	/** True when the last shot's shake reached the camera manager, set after that call. */
	UFUNCTION(BlueprintPure, Category = "Marine")
	bool WasLastFireShakePlayed() const { return bLastFireShakePlayed; }

	// ------------------------------------------------------- gameplay entry RPCs
	UFUNCTION(Server, Reliable)
	void Server_EnterCover(FVector ApproachDirection);
	virtual void Server_EnterCover_Implementation(FVector ApproachDirection);

	/** The server's answer to a predicted snap. A null cover means it took no cover. */
	UFUNCTION(Client, Reliable)
	void Client_EnterCoverResult(ASRCoverActor* Cover, int32 SlotIndex);

	UFUNCTION(Server, Reliable)
	void Server_ExitCover();

	UFUNCTION(Server, Reliable)
	void Server_Vault();

	/** Play the vault clip on every copy; an owner that predicted the vault skips the echo. */
	UFUNCTION(NetMulticast, Reliable)
	void Multicast_PlayVaultAnimation(float DurationSeconds, bool bSkipOwnerEcho);

	/** Reliable impact route through this Marine's actor channel; applies the effect on the given local weapon copy, or at TracerStart when the pointer is gone. */
	UFUNCTION(NetMulticast, Reliable)
	void MulticastProjectileImpact(ASRWeaponBase* Weapon, FVector_NetQuantize TracerStart, FVector_NetQuantize End, FVector_NetQuantizeNormal HitNormal);

	/** Local count of impact effects shown without a live weapon pointer. */
	int32 GetProjectileImpactFallbackSpawnCount() const { return ProjectileImpactFallbackSpawnCount; }

	UFUNCTION(Server, Reliable)
	void Server_CoverToCover(FVector Direction);

	UFUNCTION(Server, Reliable)
	void Server_MoveAlongCover(float Axis);

	UFUNCTION(Server, Reliable)
	void Server_SetSprinting(bool bNewSprinting);

	UFUNCTION(Server, Reliable)
	void Server_SetFiring(bool bNewFiring, FRotator AimRotation, int32 FireSeq, float HoldSeconds);

	/** Repeated release for a remote client, so a lost reliable release stops the rifle fast. */
	UFUNCTION(Server, Unreliable)
	void Server_StopFiring(int32 FireSeq, float HoldSeconds);

	/** Release retry that arrives on the PlayerController channel when the Marine channel is closed. */
	void StopRemoteFiringFromController(int32 FireSeq, float HoldSeconds);

	UFUNCTION(Server, Reliable)
	void Server_SetAiming(bool bNewAiming);

	/** The owner sends its slide start, direction and speed. The server copy runs its own slide curve. */
	UFUNCTION(Server, Reliable)
	void Server_StartSlide(FVector StartLocation, FVector Direction, float Speed, int32 RequestSeq);
	virtual void Server_StartSlide_Implementation(FVector StartLocation, FVector Direction, float Speed, int32 RequestSeq);

	UFUNCTION(Server, Reliable)
	void Server_RequestReload();

	/** Repeated start under loss, so a lost reliable request does not delay the server timer. */
	UFUNCTION(Server, Unreliable)
	void Server_RequestReloadRetry();

	UFUNCTION(Server, Reliable)
	void Server_SubmitActiveReload(float ReportedElapsed);

	/** Repeated press under loss. The server accepts only the first press for each reload. */
	UFUNCTION(Server, Unreliable)
	void Server_SubmitActiveReloadRetry(float ReportedElapsed);

	/** Test hook: the client confirms that it applied the reliable reload end for this reload sequence. */
	UFUNCTION(Server, Reliable)
	void Server_ConfirmReloadEndSeen(int32 EndedReloadSeq);

	int32 GetClientReloadEndAckSeq() const { return ClientReloadEndAckSeq; }

	/** Test hook: the client confirms that its copy applied a runtime customization step. */
	UFUNCTION(Server, Reliable)
	void Server_ConfirmCustomizationStep(int32 StepSeq);

	int32 GetClientCustomizationAckSeq() const { return ClientCustomizationAckSeq; }

	UFUNCTION(Server, Reliable)
	void Server_ThrowGrenade(ESRGrenadeType Type, float CookedSeconds);

	UFUNCTION(Server, Reliable)
	void Server_SetCrouch(bool bNewCrouch);

	UFUNCTION(Server, Reliable)
	void Server_SwitchWeapon();

	UFUNCTION(Server, Reliable)
	void Server_EquipWeaponById(FName WeaponId);

	UFUNCTION(Server, Reliable)
	void Server_CycleCatalogWeapon(int32 Direction);

	UFUNCTION(Server, Reliable)
	void Server_CycleModSlot(int32 SlotIndex);

	UFUNCTION(Server, Reliable)
	void Server_UpgradeFirstPart();

	/** Owner request: complete the nearest open station objective with E. */
	UFUNCTION(Server, Reliable)
	void Server_InteractStationObjective();

	/** Owner request: search the nearest unopened station crate with E. */
	UFUNCTION(Server, Reliable)
	void Server_SearchLootCrate();

	/** Owner request: open the bench; a non-catalog starting rifle switches to the owned catalog rifle. */
	UFUNCTION(Server, Reliable)
	void Server_BenchOpen();

	/** Owner request at a weapon bench: swap the selected slot to the next (+1) or previous (-1) loose part. */
	UFUNCTION(Server, Reliable)
	void Server_BenchSwapPart(int32 SlotIndex, int32 Direction);

	/** Owner request at a weapon bench: upgrade the fitted part in a slot with Salvage Alloy. */
	UFUNCTION(Server, Reliable)
	void Server_BenchUpgradeEquipped(int32 SlotIndex);

	/** Owner request at a weapon bench: upgrade one loose part with Salvage Alloy. */
	UFUNCTION(Server, Reliable)
	void Server_BenchUpgradeLoose(int32 Serial);

	/** Owner request at a weapon bench: scrap one loose part for Salvage Alloy. */
	UFUNCTION(Server, Reliable)
	void Server_BenchScrapLoose(int32 Serial);

	/** Owner request to change the selected Marine palette. The server checks ownership. */
	UFUNCTION(Server, Reliable)
	void Server_SetLoadoutPalette(FName PaletteId);

	UFUNCTION(Server, Reliable)
	void Server_SetLoadoutOutfit(FName OutfitId);

	/** Owner request: the server validates the pre-deploy loadout, applies it and saves it. */
	UFUNCTION(Server, Reliable)
	void Server_RequestDeployLoadout(int32 PresetIndex, FName OutfitId, FName PaletteId, FName WeaponId);

	UFUNCTION(Server, Reliable)
	void Server_RequestBuySkill(FName SkillId);

	UFUNCTION(Server, Reliable)
	void Server_RequestBuyQuartermasterItem(FName ItemId);

	UFUNCTION(Server, Reliable)
	void Server_SetFlashlight(bool bNewOn);

	/** Owner request: start the Robot Alien wave encounter. */
	UFUNCTION(Server, Reliable)
	void Server_StartAlienEncounter();

protected:
	// ------------------------------------------------------------------- input
	void Input_Move(const FInputActionValue& Value);
	void Input_MoveReleased(const FInputActionValue& Value);
	void Input_Look(const FInputActionValue& Value);
	void Input_FireStarted(const FInputActionValue& Value);
	void Input_FireReleased(const FInputActionValue& Value);
	void Input_AimStarted(const FInputActionValue& Value);
	void Input_AimReleased(const FInputActionValue& Value);
	void Input_Reload(const FInputActionValue& Value);
	void Input_Cover(const FInputActionValue& Value);
	void Input_SprintStarted(const FInputActionValue& Value);
	void Input_SprintReleased(const FInputActionValue& Value);
	void Input_Crouch(const FInputActionValue& Value);
	void Input_Evade(const FInputActionValue& Value);
	void Input_GrenadeStarted(const FInputActionValue& Value);
	void Input_GrenadeReleased(const FInputActionValue& Value);
	void Input_CycleGrenade(const FInputActionValue& Value);
	void Input_SwitchWeapon(const FInputActionValue& Value);
	void Input_NextCatalogWeapon(const FInputActionValue& Value);
	void Input_PreviousCatalogWeapon(const FInputActionValue& Value);
	void Input_ModSlot1(const FInputActionValue& Value);
	void Input_ModSlot2(const FInputActionValue& Value);
	void Input_ModSlot3(const FInputActionValue& Value);
	void Input_ModSlot4(const FInputActionValue& Value);
	void Input_ModSlot5(const FInputActionValue& Value);
	void Input_ModSlot6(const FInputActionValue& Value);
	void Input_UpgradeFirstPart(const FInputActionValue& Value);
	void Input_WeaponBench(const FInputActionValue& Value);
	void Input_BenchNextLoose(const FInputActionValue& Value);
	void Input_BenchUpgradeLoose(const FInputActionValue& Value);
	void Input_BenchScrapLoose(const FInputActionValue& Value);
	void RequestCycleModSlot(int32 SlotIndex);
	void RequestBenchSwapPart(int32 SlotIndex, int32 Direction);
	void RequestBenchUpgradeEquipped(int32 SlotIndex);
	void RequestBenchUpgradeLoose();
	void RequestBenchScrapLoose();
	void RefreshBenchLooseSelection(bool bAdvance);
	void Input_Flashlight(const FInputActionValue& Value);
	/** Spawns one enemy in front of the Marine. Normal gameplay only; host or standalone. */
	void Input_SpawnEnemy(const FInputActionValue& Value);
	/** Starts the Robot Alien wave encounter on the server; host or standalone. */
	void Input_StartAlienEncounter(const FInputActionValue& Value);
	/** Advances the enemy difficulty mode through Easy, Medium, Hard and Nightmare. */
	void Input_CycleDifficulty(const FInputActionValue& Value);
	/** Pre-deploy loadout screen keys: H open/close, J preset, L palette, N outfit, M weapon, P confirm. */
	void Input_ToggleLoadoutScreen(const FInputActionValue& Value);
	void Input_LoadoutNextPreset(const FInputActionValue& Value);
	void Input_LoadoutNextPalette(const FInputActionValue& Value);
	void Input_LoadoutNextOutfit(const FInputActionValue& Value);
	void Input_LoadoutNextWeapon(const FInputActionValue& Value);
	void Input_LoadoutConfirm(const FInputActionValue& Value);
	void Input_LoadoutNextSkill(const FInputActionValue& Value);
	void Input_LoadoutBuySkill(const FInputActionValue& Value);
	void Input_LoadoutNextQuartermaster(const FInputActionValue& Value);
	void Input_LoadoutBuyQuartermaster(const FInputActionValue& Value);
	/** Sector map keys: Left/Right station select, Enter deploy. */
	void Input_SectorPrevious(const FInputActionValue& Value);
	void Input_SectorNext(const FInputActionValue& Value);
	void Input_SectorDeploy(const FInputActionValue& Value);
	/** Server helper: starts the encounter through the game mode. */
	void StartAlienEncounterOnServer();

	// ------------------------------------------------------------------- helpers
	void EnsureInputAssets();
	void AddInputMappingContext();
	void BuildMappingContext();
	void ApplyMovementSpeeds();
	void ApplyFlashlightSettings();
	void UpdateFlashlightVisual();
	void SetFlashlightOn(bool bNewOn);
	void ApplyLoadout(const FSRLoadoutPreset& Preset);
	/** Load and apply the selected palette material instance to the Marine mesh. */
	bool ApplyCustomizationToMesh();
	/** Weapon class spawned on the server at the start of play. */
	virtual UClass* GetDefaultWeaponClass() const;
	/** Weapon class spawned by the server when the owner presses weapon switch. */
	virtual UClass* GetNextWeaponClass(const ASRWeaponBase* Current) const;
	virtual void SpawnDefaultWeapon();
	void SetAiming(bool bNewAiming);
	void SetSprinting(bool bNewSprinting);
	virtual void StartSlide();
	virtual void EndSlide();
	/** Called after the slide state is set, on the owner or the server copy. */
	virtual void OnSlideStarted();
	virtual void SendSlideStartRequest();
	void StopRemoteFiring(int32 FireSeq, float HoldSeconds);
	/** Ends a remote burst after the client's reported hold time finishes. */
	void FinishRemoteFiring(int32 FireSeq);
	/** Called before the slide state is cleared, with the end pose and final sweep details. */
	virtual void OnSlideEnded(const FVector& ObservedEnd, const FVector& EndTarget, bool bBlockedByWall, float ShortCm, bool bReachedTarget);
	void SetSlideMovement(bool bActive);
	void DoRoll();
	void GetMoveIntentWorld(FVector& OutDirection) const;
	void Die();

	UFUNCTION()
	void OnRep_EquippedWeapon();

	UFUNCTION()
	void OnRep_Loadout();

	UFUNCTION()
	void OnRep_Customization();

	UFUNCTION()
	void OnRep_Health(float PreviousHealth);

	UFUNCTION()
	void OnRep_Flashlight();

	UFUNCTION()
	void OnRep_StationNotice();

	// ------------------------------------------------------------------- camera
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Camera")
	TObjectPtr<USpringArmComponent> CameraBoom;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Camera")
	TObjectPtr<UCameraComponent> Camera;

	/** Blockout silhouette. Hidden when the rigged skeletal Marine loads. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Marine")
	TObjectPtr<UStaticMeshComponent> BodyMesh;

	/** Helmet flashlight cone. Follows the aim direction and points ahead of the Marine. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Flashlight")
	TObjectPtr<USpotLightComponent> HelmetFlashlight;

	/** Real vault montage on the Marine skeleton, loaded on first vault. */
	UPROPERTY(Transient)
	TObjectPtr<UAnimMontage> VaultMontage;

	/** Source sequence on the Marine skeleton, kept as a fallback when no montage is valid. */
	UPROPERTY(Transient)
	TObjectPtr<UAnimSequence> VaultSequence;

	int32 VaultAnimationPlayCount = 0;
	float VaultAnimationPlayRate = 1.0f;
	float LastVaultAnimationStartTime = -100.0f;
	bool bVaultAnimationActive = false;
	FString VaultAnimationClipName;
	FString VaultAnimationAssetName;

	/** Real looping body montage for locomotion and cover, loaded from /Game/Animations/Marine. */
	UPROPERTY(Transient)
	TObjectPtr<UAnimMontage> ActiveBodyAnimationMontage;

	UPROPERTY(Transient)
	TMap<FName, TObjectPtr<UAnimMontage>> BodyAnimationMontageCache;

	FString ActiveBodyAnimationName;
	FString BodyAnimationStateName;
	FString BodyAnimationFamilyName;
	float BodyAnimationPlayRate = 1.0f;
	int32 BodyAnimationChangeCount = 0;
	float LastBodyAnimationChangeTime = -100.0f;
	TSet<FName> MissingBodyAnimations;
	bool bImpactTestNetIrrelevant = false;

	/** Body montage the local Heavy footstep sampling belongs to. Index 0 is the left foot, 1 the right. */
	FString HeavyFootstepClip;
	float HeavyFootGroundZ[2] = { 0.0f, 0.0f };
	bool bHeavyFootSwing[2] = { false, false };
	bool bHeavyFootSampled[2] = { false, false };
	float HeavyFootstepCooldown = 0.0f;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Cover")
	TObjectPtr<USRCoverComponent> CoverComponent;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Weapon")
	TObjectPtr<USRWeaponInventoryComponent> WeaponInventory;

	// ------------------------------------------------------------------- state
	UPROPERTY(ReplicatedUsing = OnRep_Health, BlueprintReadOnly, Category = "Marine")
	float Health = 200.0f;

	UPROPERTY(ReplicatedUsing = OnRep_Loadout, BlueprintReadOnly, Category = "Marine")
	ESRArmorTier ArmorTier = ESRArmorTier::Medium;

	UPROPERTY(Replicated, BlueprintReadOnly, Category = "Marine")
	float LoadoutSpeedScale = 1.0f;

	UPROPERTY(Replicated, BlueprintReadOnly, Category = "Marine")
	float LoadoutVaultScale = 1.0f;

	UPROPERTY(Replicated, BlueprintReadOnly, Category = "Marine")
	float LoadoutDamageResistance = 0.2f;

	UPROPERTY(ReplicatedUsing = OnRep_Customization, BlueprintReadOnly, Category = "Customization")
	FName LoadoutOutfitId = NAME_None;

	UPROPERTY(ReplicatedUsing = OnRep_Customization, BlueprintReadOnly, Category = "Customization")
	FName LoadoutPaletteId = NAME_None;

	/** The palette material instance applied to every slot of the Marine mesh. */
	UPROPERTY(Transient, BlueprintReadOnly, Category = "Customization")
	TObjectPtr<UMaterialInterface> AppliedPaletteMaterial = nullptr;

	UPROPERTY(Replicated, BlueprintReadOnly, Category = "Marine")
	bool bIsSprinting = false;

	UPROPERTY(Replicated, BlueprintReadOnly, Category = "Marine")
	bool bIsSliding = false;
	FVector SlideDirection = FVector::ZeroVector;
	/** Local slide origin used by the slide curve. Test captures replicate on the test component. */
	FVector SlideStartLocation = FVector::ZeroVector;
	FVector SlideEndTarget = FVector::ZeroVector;
	float SlideSpeed = 0.0f;

	/** Walking brake saved at the slide start, so the slide can keep its speed. */
	float SlideSavedBrakingDeceleration = 2048.0f;

	UPROPERTY(Replicated, BlueprintReadOnly, Category = "Marine")
	bool bIsAiming = false;

	UPROPERTY(Replicated, BlueprintReadOnly, Category = "Marine")
	bool bCoverCrouching = false;

	/** Tall cover within the raised limit: standing raised hold with the weapon over the rim; fire stays blocked without a lean. */
	UPROPERTY(Replicated, BlueprintReadOnly, Category = "Marine")
	bool bCoverStanding = false;

	UPROPERTY(Replicated, BlueprintReadOnly, Category = "Marine")
	int32 GrenadeCount = 3;

	/** Chosen grenade is a client-side selection. The throw RPC carries the type. */
	UPROPERTY(BlueprintReadOnly, Category = "Marine")
	ESRGrenadeType SelectedGrenade = ESRGrenadeType::Frag;

	UPROPERTY(Replicated, BlueprintReadOnly, Category = "Marine")
	float FlashBlindRemaining = 0.0f;

	UPROPERTY(ReplicatedUsing = OnRep_Flashlight, BlueprintReadOnly, Category = "Flashlight")
	bool bFlashlightOn = false;

	UPROPERTY(Replicated, BlueprintReadOnly, Category = "Flashlight")
	float FlashlightChargeSeconds = 0.0f;

	UPROPERTY(Replicated, BlueprintReadOnly, Category = "Flashlight")
	int32 SpareBatteries = 0;

	UPROPERTY(ReplicatedUsing = OnRep_EquippedWeapon, BlueprintReadOnly, Category = "Marine")
	TObjectPtr<ASRWeaponBase> EquippedWeapon = nullptr;

	/** Server only: highest reload sequence that the owning client confirmed as ended. */
	int32 ClientReloadEndAckSeq = 0;

	/** Server only: highest runtime customization step that the owning client confirmed. */
	int32 ClientCustomizationAckSeq = 0;

	/** Local only: counts local fallback impact effects after the passed weapon was destroyed. */
	int32 ProjectileImpactFallbackSpawnCount = 0;

	void ApplyProjectileImpactFallbackLocal(const FVector_NetQuantize& TracerStart, const FVector_NetQuantize& End, const FVector_NetQuantizeNormal& HitNormal);


	// --------------------------------------------------------- enhanced input
	UPROPERTY(Transient)
	TObjectPtr<UInputMappingContext> DefaultMappingContext = nullptr;

	UPROPERTY(Transient)
	TObjectPtr<UInputAction> IA_Move = nullptr;

	UPROPERTY(Transient)
	TObjectPtr<UInputAction> IA_Look = nullptr;

	UPROPERTY(Transient)
	TObjectPtr<UInputAction> IA_Fire = nullptr;

	UPROPERTY(Transient)
	TObjectPtr<UInputAction> IA_Aim = nullptr;

	UPROPERTY(Transient)
	TObjectPtr<UInputAction> IA_Reload = nullptr;

	UPROPERTY(Transient)
	TObjectPtr<UInputAction> IA_Cover = nullptr;

	UPROPERTY(Transient)
	TObjectPtr<UInputAction> IA_Sprint = nullptr;

	UPROPERTY(Transient)
	TObjectPtr<UInputAction> IA_CrouchAction = nullptr;

	UPROPERTY(Transient)
	TObjectPtr<UInputAction> IA_Evade = nullptr;

	UPROPERTY(Transient)
	TObjectPtr<UInputAction> IA_Grenade = nullptr;

	UPROPERTY(Transient)
	TObjectPtr<UInputAction> IA_CycleGrenade = nullptr;

	UPROPERTY(Transient)
	TObjectPtr<UInputAction> IA_SwitchWeapon = nullptr;

	UPROPERTY(Transient)
	TObjectPtr<UInputAction> IA_NextCatalogWeapon = nullptr;

	UPROPERTY(Transient)
	TObjectPtr<UInputAction> IA_PreviousCatalogWeapon = nullptr;

	UPROPERTY(Transient)
	TObjectPtr<UInputAction> IA_ModSlot1 = nullptr;

	UPROPERTY(Transient)
	TObjectPtr<UInputAction> IA_ModSlot2 = nullptr;

	UPROPERTY(Transient)
	TObjectPtr<UInputAction> IA_ModSlot3 = nullptr;

	UPROPERTY(Transient)
	TObjectPtr<UInputAction> IA_ModSlot4 = nullptr;

	UPROPERTY(Transient)
	TObjectPtr<UInputAction> IA_ModSlot5 = nullptr;

	UPROPERTY(Transient)
	TObjectPtr<UInputAction> IA_ModSlot6 = nullptr;

	UPROPERTY(Transient)
	TObjectPtr<UInputAction> IA_UpgradeFirstPart = nullptr;

	UPROPERTY(Transient)
	TObjectPtr<UInputAction> IA_WeaponBench = nullptr;

	UPROPERTY(Transient)
	TObjectPtr<UInputAction> IA_BenchUpgradeLoose = nullptr;

	UPROPERTY(Transient)
	TObjectPtr<UInputAction> IA_Flashlight = nullptr;

	UPROPERTY(Transient)
	TObjectPtr<UInputAction> IA_SpawnEnemy = nullptr;

	/** Enemies spawned by the current T-key station spawn burst; held from firing until the burst ends. */
	TArray<TWeakObjectPtr<ASREnemyCharacter>> SpawnSequenceEnemies;

	UPROPERTY(Transient)
	TObjectPtr<UInputAction> IA_CycleDifficulty = nullptr;

	UPROPERTY(Transient)
	TObjectPtr<UInputAction> IA_StartAlienEncounter = nullptr;

	UPROPERTY(Transient)
	TObjectPtr<UInputAction> IA_LoadoutToggle = nullptr;

	UPROPERTY(Transient)
	TObjectPtr<UInputAction> IA_LoadoutPreset = nullptr;

	UPROPERTY(Transient)
	TObjectPtr<UInputAction> IA_LoadoutPalette = nullptr;

	UPROPERTY(Transient)
	TObjectPtr<UInputAction> IA_LoadoutOutfit = nullptr;

	UPROPERTY(Transient)
	TObjectPtr<UInputAction> IA_LoadoutWeapon = nullptr;

	UPROPERTY(Transient)
	TObjectPtr<UInputAction> IA_LoadoutConfirm = nullptr;

	UPROPERTY(Transient)
	TObjectPtr<UInputAction> IA_LoadoutNextSkill = nullptr;

	UPROPERTY(Transient)
	TObjectPtr<UInputAction> IA_LoadoutBuySkill = nullptr;

	UPROPERTY(Transient)
	TObjectPtr<UInputAction> IA_LoadoutNextQuartermaster = nullptr;

	UPROPERTY(Transient)
	TObjectPtr<UInputAction> IA_LoadoutBuyQuartermaster = nullptr;

	UPROPERTY(Transient)
	TObjectPtr<UInputAction> IA_SectorPrevious = nullptr;

	UPROPERTY(Transient)
	TObjectPtr<UInputAction> IA_SectorNext = nullptr;

	UPROPERTY(Transient)
	TObjectPtr<UInputAction> IA_SectorDeploy = nullptr;

	// --------------------------------------------------------------- internals
	bool bInputMappingReady = false;
	FVector2D MoveInputRaw = FVector2D::ZeroVector;
	/** Fire press number, so a late release cannot stop a newer burst. */
	int32 ClientFireSeq = 0;
	int32 ServerFireSeq = 0;
	bool bServerFiringRemote = false;
	/** Local time when the client stops resending the unreliable remote release. Zero when idle. */
	float ClientReleaseRetryUntil = 0.0f;
	float NextControllerStopRetryTime = 0.0f;
	float ClientFirePressTime = -1.0f;
	float ClientReleaseHoldSeconds = 0.0f;
	float RemoteFireStartTime = 0.0f;
	FTimerHandle RemoteFireStopTimer;
	float ReloadRetryUntil = 0.0f;
	float ActiveReloadRetryUntil = 0.0f;
	/** Outcome sequence at the current reload start or active reload press. */
	int32 ReloadRetryBaselineSeq = 0;
	/** Last slide axis sent to the server, so the owner sends changes only. */
	float LastSentCoverAxis = 0.0f;
	FTimerHandle SlideTimer;
	bool bSlideDurationStarted = false;
	float NextEvadeTime = 0.0f;
	/** Scale the last shot gave the camera shake, for the tuning log. */
	float LastFireShakeScale = 0.0f;
	/** Set after the last shot's shake was handed to the camera manager. */
	bool bLastFireShakePlayed = false;
	float GrenadeCookStartTime = 0.0f;
	bool bCookingGrenade = false;
	FVector SlideRequestStartLocation = FVector::ZeroVector;
	FVector SlideRequestDirection = FVector::ZeroVector;
	float SlideRequestSpeed = 0.0f;
	/** Slide request number, used by server slide start diagnostics. */
	int32 SlideStartRequestSeq = 0;
	/** Latest slide request sequence the server accepted. */
	UPROPERTY(Replicated)
	int32 SlideStartAckSeq = 0;
	float NextSlideStartRetryTime = 0.0f;
	float SlideStartFirstSendTime = -1.0f;
	int32 SlideStartSendCount = 0;

	// ----------------------------------------------------------- station bench
	bool bWeaponBenchOpen = false;
	int32 BenchSelectedSlot = 0;
	int32 BenchSelectedLooseSerial = 0;
	UPROPERTY(ReplicatedUsing = OnRep_StationNotice)
	FSRStationNoticeState ReplicatedStationNotice;
	FString StationNotice;
	float StationNoticeUntil = 0.0f;
	float StationInteractionCooldown = 0.0f;
	TWeakObjectPtr<ASRWeaponBench> NearbyWeaponBench;
	TWeakObjectPtr<ASRLootCrate> NearbyLootCrate;
	TWeakObjectPtr<ASRStationObjective> NearbyStationObjective;
};
