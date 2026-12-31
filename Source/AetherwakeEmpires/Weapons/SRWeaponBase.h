#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "SRTypes.h"
#include "Weapons/SRWeaponCatalog.h"
#include "SRWeaponBase.generated.h"

class ASRMarineCharacter;
class ASREnemyCharacter;
class ASRProjectile;
class UMaterialInstanceDynamic;
class UMaterialInterface;
class USceneComponent;
class USkeletalMeshComponent;
class UStaticMeshComponent;
class USRActiveReloadComponent;
class USRWeaponAnimComponent;
class USRWeaponAudioComponent;

/** Per-shot data for tuning harnesses: time, aim pitch, spread, and where the shot landed. */
DECLARE_MULTICAST_DELEGATE_FiveParams(FOnSRShotResolved, float, float, float, bool, const FHitResult&);

/** Fires once per bolt on the authority for the weapon that spawned it. */
DECLARE_MULTICAST_DELEGATE_OneParam(FOnSRProjectileSpawned, ASRProjectile*);

/**
 * Base weapon. The server owns ammo, fire rate, damage and the active reload ruling. The
 * owning client predicts the active reload locally for response, then the server ruling
 * corrects the local bar and outcome.
 *
 * A catalog weapon (CatalogWeaponId != None) uses the twelve-weapon design data and six
 * modular part slots. Legacy rifle, projectile and plasma weapons keep their old behavior
 * until a catalog weapon is equipped or parts are fitted.
 */
UCLASS()
class AETHERWAKEEMPIRES_API ASRWeaponBase : public AActor
{
	GENERATED_BODY()

public:
	ASRWeaponBase();

	virtual void BeginPlay() override;
	virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;

	void SetEquippedBy(ASRMarineCharacter* NewOwnerCharacter);
	/** Attach this weapon as a visible held weapon on an enemy character. */
	void SetEquippedByEnemy(ASREnemyCharacter* NewOwnerEnemy);
	ASRMarineCharacter* GetOwningMarine() const { return OwningMarine; }
	ASREnemyCharacter* GetOwningEnemy() const { return OwningEnemy.Get(); }
	AActor* GetHolderActor() const;
	USkeletalMeshComponent* GetHolderMesh() const;

	/** True when the body visual is a Meshy-generated weapon mesh instead of the cube blockout. */
	bool IsUsingRealWeaponMesh() const { return bUsingRealWeaponMesh; }
	bool IsWeaponHeldInHand() const { return bUsingHandMount; }
	bool IsUsingHandMount() const { return bUsingHandMount; }
	FName GetWeaponMountBone() const { return HandMountBone; }
	void NotifyHandMount(FName Bone, bool bInHand) { HandMountBone = Bone; bUsingHandMount = bInHand; }
	FVector GetCurrentGripLocalOffset() const;
	/** World location of the trigger-hand grip point on the visible weapon. */
	FVector GetWeaponGripLocation() const;

	/** Starts the real fire loop. FirstShotAim is the press aim for round one. */
	void StartFire(const FRotator* FirstShotAim = nullptr, bool bFreezeAimForBurst = false);

	/** Stops the automatic fire loop. Authority only. */
	void StopFire();

	/** True while the automatic fire timer is active. */
	bool IsFiring() const;

	/** True when this burst uses the frozen press aim on every round. */
	bool HasFrozenBurstAim() const { return bBurstAimFrozen; }
	FRotator GetFrozenBurstAim() const { return FrozenBurstAim; }

	/** Local: starts the active reload window and asks the server to reload. */
	void RequestReload();

	/** Authority: bounded ping-based tolerance around the server active reload window. */
	float GetActiveReloadLatencyTolerance() const;

	/** Local: evaluate a reload press. Returns Perfect, Miss or None. */
	ESRActiveReloadResult SubmitActiveReloadInput();

	/** Local: seconds since this copy started the reload. */
	float GetReloadElapsed() const;

	/** Authority: decide the active reload from the server reload time only. ReportedElapsed is diagnostic and never changes the ruling. */
	void ApplyActiveReloadElapsed(float ReportedElapsed);

	/** Authority: start a reload with an exact duration. */
	void StartReloadAuthority(float Duration);

	/** Test hook: publish a ruling held by -SRActiveReloadLateRulingTest after the server reload end. */
	bool PublishHeldActiveReloadOutcome();

	/** Test hook: hold the next active reload ruling until PublishHeldActiveReloadOutcome. */
	void SetHoldActiveReloadOutcomeForTest(bool bHold) { bHoldActiveReloadOutcomeForTest = bHold; }

	UFUNCTION(BlueprintPure, Category = "Weapon")
	int32 GetCurrentAmmo() const { return CurrentAmmo; }

	UFUNCTION(BlueprintPure, Category = "Weapon")
	int32 GetMagazineSize() const;

	UFUNCTION(BlueprintPure, Category = "Weapon")
	bool IsReloading() const { return bReloading; }

	UFUNCTION(BlueprintPure, Category = "Weapon")
	ESRActiveReloadPhase GetActiveReloadPhase() const;

	UFUNCTION(BlueprintPure, Category = "Weapon")
	float GetReloadProgress() const;

	/** Server ruling for the current reload, replicated to clients. */
	ESRActiveReloadResult GetActiveReloadOutcome() const { return ActiveReloadOutcome; }
	int32 GetActiveReloadOutcomeSeq() const { return ActiveReloadOutcomeSeq; }
	float GetActiveReloadDuration() const { return ActiveReloadDuration; }
	float GetActiveReloadRemaining() const { return ActiveReloadRemaining; }
	float GetDamageMultiplier() const { return DamageMultiplier; }
	/** Persistent Marine Firepower skill multiplier. Kept apart from the active reload bonus. */
	UFUNCTION(BlueprintPure, Category = "Weapon")
	float GetSkillDamageMultiplier() const { return SkillDamageMultiplier; }
	void SetSkillDamageMultiplier(float Multiplier);
	int32 GetReloadSeq() const { return ReloadSeq; }
	/** Local count of reliable server reload-end messages applied to this weapon copy. */
	int32 GetReloadEndReceiptCount() const { return ReloadEndReceiptCount; }

	/** Current shot cone in degrees: hip or aim base, armor penalty, plus bloom. */
	UFUNCTION(BlueprintPure, Category = "Weapon")
	float GetSpreadDegrees() const;

	/** World time of the last shot that hit something. Negative until the first hit. */
	UFUNCTION(BlueprintPure, Category = "Weapon")
	float GetLastHitTime() const { return LastHitTime; }

	/** Replicated count of projectile impacts, so a client keeps the event after the flash actor ends. */
	UFUNCTION(BlueprintPure, Category = "Weapon")
	int32 GetProjectileImpactCount() const { return ProjectileImpactCount; }

	/** Local count of impact effect actors spawned by the reliable impact multicast. */
	int32 GetProjectileImpactSpawnCount() const { return ProjectileImpactSpawnCount; }

	const FSRWeaponStats& GetStats() const { return Stats; }
	const FSRWeaponStats& GetBaseStats() const { return BaseStats; }

	/** World point at the front of the visible weapon barrel. */
	FVector GetMuzzleLocation() const;

	// ---------------------------------------------------------------------
	// Catalog weapons and modular parts
	// ---------------------------------------------------------------------

	/** Turn this weapon into a catalog weapon. Can be called before or after BeginPlay. */
	void ConfigureFromCatalog(const FName& WeaponId);

	UFUNCTION(BlueprintPure, Category = "Weapon")
	FName GetCatalogWeaponId() const { return CatalogWeaponId; }

	bool IsCatalogWeapon() const { return !CatalogWeaponId.IsNone(); }

	/** Base stat block before parts, kept separately from the final Stats block. */
	void SetBaseStats(const FSRWeaponStats& InBaseStats);

	/** Replace all six part slots and recompute final stats. */
	void SetEquippedParts(const TArray<FSRPartInstance>& InSlots);

	/** Fit one part into its slot. Returns the replaced part through OutReplaced. */
	bool EquipPart(const FSRPartInstance& Part, FSRPartInstance* OutReplaced = nullptr);

	/** Remove the part in a slot. Returns false when the slot is empty. */
	bool UnequipPart(ESRWeaponModSlot Slot, FSRPartInstance* OutRemoved = nullptr);

	const TArray<FSRPartInstance>& GetEquippedParts() const { return EquippedParts; }
	const FSRPartInstance* GetEquippedPart(ESRWeaponModSlot Slot) const;

	int32 GetEquippedPartCount() const;
	int32 GetVisibleAttachmentCount() const;

	/** Rebuild final stats from BaseStats and the six slots. */
	void RecalculateStats();

	FVector GetMountLocation() const { return MountLocation; }
	FSRHandlingPenalty GetHandlingPenalty() const;

	/** Recoil multiplier from the owned part build and the holder armor penalty. */
	float GetRecoilMultiplier() const;

	/** Aim-down-sights speed multiplier. Values below 1 are slower. */
	float GetAdsSpeedScale() const;

	/** Movement speed multiplier while aiming. */
	float GetAimMoveSpeedScale() const;

	/** Armor penetration as a 0..1 fraction of enemy armor resistance ignored. */
	float GetArmorPenetrationPercent() const { return Stats.ArmorPenetrationPercent; }

	/** AI hearing radius of one shot in cm. Suppressors can make this very small. */
	float GetNoiseRadiusCm() const { return FMath::Max(0.0f, Stats.NoiseMeters * 100.0f); }

	USRWeaponAnimComponent* GetWeaponAnim() const { return WeaponAnim; }
	USRWeaponAudioComponent* GetWeaponAudio() const { return WeaponAudio; }

	/** Broadcast on the authority for each hitscan shot or pellet. Used by the firing range harness. */
	FOnSRShotResolved OnShotResolved;

	/** Broadcast on the authority for each projectile shot once the bolt exists. Used by the
	 *  net projectile harness to count bolts at spawn time. */
	FOnSRProjectileSpawned OnProjectileSpawned;

	UFUNCTION(NetMulticast, Unreliable)
	void MulticastFireFX(FVector_NetQuantize End, FVector_NetQuantizeNormal HitNormal, bool bHit);

	/** Reliable, so a lost FX packet cannot drop the per-shot aim kick and fire sound. */
	UFUNCTION(NetMulticast, Reliable)
	void MulticastFireKick();

	/** Reliable reload start sound for remote copies. */
	UFUNCTION(NetMulticast, Reliable)
	void MulticastReloadStarted();

	/** Fallback reliable impact for projectile weapons without an owning Marine; normal impacts use the Marine channel. */
	UFUNCTION(NetMulticast, Reliable)
	void MulticastProjectileImpact(FVector_NetQuantize End, FVector_NetQuantizeNormal HitNormal);

	/** Reliable reload end, so a lost reload flag update cannot leave the client bar active. */
	UFUNCTION(NetMulticast, Reliable)
	void MulticastReloadEnded(int32 EndedReloadSeq);

	/** Authority: count one projectile impact in the replicated counter. */
	void RecordProjectileImpactOnServer();

	/** Local machine: spawn the impact effect and latch the spawn count. */
	void ApplyProjectileImpactLocal(FVector_NetQuantize End, FVector_NetQuantizeNormal HitNormal);

protected:
	void FireShot();
	void FireShotInternal(const FRotator* AimOverride);
	/** Direction of one round inside the spread cone. */
	virtual FVector ComputeShotDirection(const FRotator& AimRotation, float SpreadDegrees) const;
	void SpawnProjectile(const FVector& Direction);

	/** Class of the bolt this weapon spawns. The plasma family overrides it. */
	virtual TSubclassOf<ASRProjectile> GetProjectileClass() const;

	/** Speed of the bolt in cm/s. The plasma family overrides it. */
	virtual float GetProjectileSpeed() const;
	void FinishReload();

	UFUNCTION()
	void OnRep_Reloading();

	UFUNCTION()
	void OnRep_ActiveReloadOutcome();

	UFUNCTION()
	void OnRep_EquippedParts();

	UFUNCTION()
	void OnRep_CatalogWeaponId();

	void InitializeStatsFromBase();
	void ApplyCatalogVisuals(const FSRWeaponDefinition* Definition);
	void RefreshAttachmentVisuals();
	void RefreshVisualMaterials();

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Weapon")
	TObjectPtr<USceneComponent> WeaponRoot;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Weapon")
	TObjectPtr<UStaticMeshComponent> WeaponMesh;

	/** Six attachment visuals. Index equals ESRWeaponModSlot. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Weapon")
	TArray<TObjectPtr<UStaticMeshComponent>> AttachmentMeshes;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Weapon")
	TObjectPtr<USRActiveReloadComponent> ActiveReload;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Weapon")
	TObjectPtr<USRWeaponAnimComponent> WeaponAnim;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Weapon")
	TObjectPtr<USRWeaponAudioComponent> WeaponAudio;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Weapon")
	FSRWeaponStats Stats;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Weapon")
	FSRWeaponStats BaseStats;

	UPROPERTY(ReplicatedUsing = OnRep_CatalogWeaponId, BlueprintReadOnly, Category = "Weapon")
	FName CatalogWeaponId = NAME_None;

	/** Six slots, index equals ESRWeaponModSlot. Replicated so clients compute the same stats and visuals. */
	UPROPERTY(ReplicatedUsing = OnRep_EquippedParts, BlueprintReadOnly, Category = "Weapon")
	TArray<FSRPartInstance> EquippedParts;

	UPROPERTY(Transient)
	TObjectPtr<UMaterialInstanceDynamic> BodyMaterial;

	UPROPERTY(Transient)
	TArray<TObjectPtr<UMaterialInstanceDynamic>> AttachmentMaterials;

	UPROPERTY(Replicated, BlueprintReadOnly, Category = "Weapon")
	int32 CurrentAmmo = 0;

	UPROPERTY(ReplicatedUsing = OnRep_Reloading, BlueprintReadOnly, Category = "Weapon")
	bool bReloading = false;

	/** Server reload counter, used to ignore a late reload-end message for an older reload. */
	UPROPERTY(Replicated)
	int32 ReloadSeq = 0;
	int32 ReloadEndReceiptCount = 0;

	/** Server ruling sent to the shooter so the local reload bar matches the server timer. */
	UPROPERTY(Replicated)
	ESRActiveReloadResult ActiveReloadOutcome = ESRActiveReloadResult::None;

	/** Authority: true after the one accepted active reload press for this reload. */
	bool bActiveReloadResolved = false;

	/** Test hook: hold the replicated ruling sequence until PublishHeldActiveReloadOutcome. */
	bool bHoldActiveReloadOutcomeForTest = false;
	bool bHeldActiveReloadOutcomePending = false;

	UPROPERTY(Replicated)
	float ActiveReloadDuration = 0.0f;

	/** Authority: time left on the server reload timer when the ruling was made. */
	UPROPERTY(Replicated)
	float ActiveReloadRemaining = 0.0f;

	UPROPERTY(ReplicatedUsing = OnRep_ActiveReloadOutcome)
	int32 ActiveReloadOutcomeSeq = 0;
	int32 LastAppliedActiveReloadOutcomeSeq = 0;

	UPROPERTY(Replicated)
	float DamageMultiplier = 1.0f;

	UPROPERTY(Replicated)
	float SkillDamageMultiplier = 1.0f;

	UPROPERTY(Replicated, BlueprintReadOnly, Category = "Weapon")
	int32 ProjectileImpactCount = 0;

	/** Latches a local spawn after the short-lived effect actor ends, so a tick scan cannot miss it. */
	int32 ProjectileImpactSpawnCount = 0;

	UPROPERTY(Transient)
	TObjectPtr<ASRMarineCharacter> OwningMarine = nullptr;

	/** Local mount point on the capsule. Used as the fallback when no hand bone exists. */
	FVector MountLocation = FVector(55.0f, 50.0f, 55.0f);

	/** Trigger-hand point in weapon local space. The hand bone stays on this point. */
	FVector CurrentGripLocalOffset = FVector(-5.5f, 0.0f, -2.5f);
	FName HandMountBone = NAME_None;
	bool bUsingHandMount = false;

	UPROPERTY(Transient)
	TObjectPtr<ASREnemyCharacter> OwningEnemy = nullptr;

	/** Visible body length in cm, used for muzzle and attachment placement. */
	float BodyLengthCm = 55.0f;
	float MuzzleOffsetCm = 27.5f;
	float MuzzleLiftCm = 0.0f;
	bool bUsingCatalogVisuals = false;
	bool bUsingRealWeaponMesh = false;

	UPROPERTY(Transient)
	TObjectPtr<UStaticMesh> RealWeaponMesh = nullptr;

	/** Consecutive hitting shots, for the Legendary receiver bonus. */
	int32 ConsecutiveHitCount = 0;

	/** Time-decayed spread added by recent shots, in degrees. */
	float GetSpreadBloom() const;

	FTimerHandle FireTimer;
	FTimerHandle ReloadTimer;
	float ReloadStartTime = 0.0f;

	float SpreadBloom = 0.0f;
	bool bBurstAimFrozen = false;
	FRotator FrozenBurstAim = FRotator::ZeroRotator;
	float LastShotTime = -1000.0f;
	float LastHitTime = -1000.0f;
};
