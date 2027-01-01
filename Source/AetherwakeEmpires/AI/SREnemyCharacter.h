#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Character.h"
#include "Components/SkeletalMeshComponent.h"
#include "AI/SRDifficulty.h"
#include "AI/SRBossMemory.h"
#include "AI/SRUtilityTypes.h"
#include "SRTypes.h"
#include "Weapons/SRWeaponMountHelper.h"
#include "SREnemyCharacter.generated.h"

class ASRAlienWaveSpawner;
class ASRCoverActor;
class ASRMarineCharacter;
class ASRWeaponBase;
class UAnimSequence;
class UMaterialInstanceDynamic;
class UMaterialInterface;
class UStaticMesh;
class UStaticMeshComponent;
class USRUtilityBrainComponent;
class USRUtilityProfile;

/**
 * Rigged enemy body mesh that applies the Boss and Miniboss hold override after every
 * animation evaluation, before the pose is finalized for rendering and sockets.
 */
UCLASS()
class AETHERWAKEEMPIRES_API USREnemySkeletalMeshComponent : public USkeletalMeshComponent
{
	GENERATED_BODY()

public:
	/** Set the two-hand hold for the Boss, Miniboss and Gunner rigs; an invalid hold clears it. */
	void SetHoldOverride(const FSRWeaponHoldOverride& InHold);

	virtual void FinalizeBoneTransform() override;

private:
	void ApplyArmIKToPose();

	FSRWeaponHoldOverride HoldOverride;
};

/** The ten Alien Robot and Space Pirate body types with generated Meshy rigs. */
UENUM(BlueprintType)
enum class ESREnemyArchetype : uint8
{
	AlienTrooper,
	PirateRaider,
	AlienMarksman,
	PirateGunner,
	AlienDrone,
	PirateBrute,
	AlienHeavy,
	PirateCaptain,
	AlienMiniBoss,
	AlienBoss,
	Count
};

/** Scripted health phase for AlienBoss and AlienMiniBoss enemies. */
UENUM(BlueprintType)
enum class ESRBossPhase : uint8
{
	None,
	Phase1,
	Phase2,
	Phase3
};

/** Special ability used by AlienBoss and AlienMiniBoss enemies. */
UENUM(BlueprintType)
enum class ESRBossAbility : uint8
{
	None,
	Volley,
	Shockwave,
	DeployDrones,
	AcidPool
};

/** Tuning for one boss phase. */
USTRUCT(BlueprintType)
struct FSRBossPhaseProfile
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "Boss")
	ESRBossPhase Phase = ESRBossPhase::None;

	UPROPERTY(BlueprintReadOnly, Category = "Boss")
	float MinHealthFraction = 0.0f;

	UPROPERTY(BlueprintReadOnly, Category = "Boss")
	float DamageMultiplier = 1.0f;

	UPROPERTY(BlueprintReadOnly, Category = "Boss")
	float MoveSpeedMultiplier = 1.0f;

	UPROPERTY(BlueprintReadOnly, Category = "Boss")
	float FireIntervalScale = 1.0f;

	UPROPERTY(BlueprintReadOnly, Category = "Boss")
	float AbilityCooldown = 6.0f;

	UPROPERTY(BlueprintReadOnly, Category = "Boss")
	int32 AddSpawnCount = 0;

	UPROPERTY(BlueprintReadOnly, Category = "Boss")
	bool bUnlocksVolley = false;

	UPROPERTY(BlueprintReadOnly, Category = "Boss")
	bool bUnlocksShockwave = false;

	UPROPERTY(BlueprintReadOnly, Category = "Boss")
	bool bUnlocksAcidPool = false;
};

/** Base combat numbers for one enemy archetype before difficulty and co-op scaling. */
USTRUCT(BlueprintType)
struct FSREnemyArchetypeProfile
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Archetype", meta = (ClampMin = "1.0"))
	float Health = 100.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Archetype", meta = (ClampMin = "0.0"))
	float Armor = 25.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Archetype", meta = (ClampMin = "0.0"))
	float Damage = 15.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Archetype", meta = (ClampMin = "0.0"))
	float AimErrorDegrees = 6.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Archetype", meta = (ClampMin = "1.0"))
	float MoveSpeed = 360.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Archetype", meta = (ClampMin = "0.02"))
	float DecisionInterval = 0.35f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Archetype", meta = (ClampMin = "1.0"))
	float AwarenessRange = 4000.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Archetype", meta = (ClampMin = "1.0"))
	float HearingRange = 3500.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Archetype", meta = (ClampMin = "1"))
	int32 MagazineSize = 12;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Archetype", meta = (ClampMin = "0.1"))
	float ReloadTime = 1.8f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Archetype", meta = (ClampMin = "0.05"))
	float FireInterval = 0.45f;
};

/**
 * Enemy character driven by Utility Intelligence. Its brain scores every decision for
 * every target. Difficulty modes change its health, armor, damage, accuracy, movement,
 * awareness range and decision interval. Override ExecuteUtilityDecision in a Blueprint
 * or subclass to play animations, shoot, move or use cover.
 */
UCLASS(BlueprintType, Blueprintable)
class AETHERWAKEEMPIRES_API ASREnemyCharacter : public ACharacter
{
	GENERATED_BODY()

public:
	ASREnemyCharacter();

	virtual void BeginPlay() override;
	virtual void Tick(float DeltaSeconds) override;
	virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;
	virtual float TakeDamage(float DamageAmount, const FDamageEvent& DamageEvent, AController* EventInstigator, AActor* DamageCauser) override;

	// ------------------------------------------------------------- base stats
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Enemy")
	float BaseHealth = 100.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Enemy")
	float BaseArmor = 25.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Enemy")
	float BaseDamage = 15.0f;

	/** Aim error in degrees before the difficulty accuracy multiplier divides it. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Enemy")
	float BaseAimErrorDegrees = 6.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Enemy")
	float BaseMoveSpeed = 360.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Enemy")
	float BaseDecisionInterval = 0.35f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Enemy")
	float BaseAwarenessRange = 4000.0f;

	/** Base distance at which this enemy can hear a noise, before the difficulty awareness multiplier. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Hearing")
	float BaseHearingRange = 3500.0f;

	/** Armor constant in the resistance formula Armor / (Armor + ArmorConstant). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Enemy")
	float ArmorConstant = 100.0f;

	// --------------------------------------------------------------- Combat
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Enemy|Combat")
	int32 MagazineSize = 12;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Enemy|Combat", meta = (ClampMin = "0.1"))
	float ReloadTime = 1.8f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Enemy|Combat", meta = (ClampMin = "0.05"))
	float FireInterval = 0.45f;

	/** Attack and suppress move closer when the target is farther than this distance. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Enemy|Combat")
	float AttackMoveRange = 1800.0f;

	/** Advance stops and starts firing at this distance from its target. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Enemy|Combat")
	float AdvanceStopRange = 800.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Enemy|Cover")
	float CoverSearchRange = 2000.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Enemy|Cover")
	float CoverArrivalDistance = 12.0f;

	// ------------------------------------------------------------ live state
	UPROPERTY(Replicated, VisibleAnywhere, BlueprintReadOnly, Transient, Category = "Enemy")
	float MaxHealth = 100.0f;

	UPROPERTY(ReplicatedUsing = OnRep_Health, VisibleAnywhere, BlueprintReadOnly, Transient, Category = "Enemy")
	float Health = 100.0f;

	UFUNCTION()
	void OnRep_Health(float PreviousHealth);

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Transient, Category = "Enemy")
	float Armor = 25.0f;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Transient, Category = "Enemy")
	float AttackDamage = 15.0f;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Transient, Category = "Enemy")
	float AimErrorDegrees = 6.0f;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Transient, Category = "Enemy")
	ESRDifficultyMode AppliedDifficulty = ESRDifficultyMode::Medium;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Transient, Category = "Enemy|Combat")
	int32 CurrentAmmo = 12;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Transient, Category = "Enemy|Combat")
	bool bReloading = false;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Transient, Category = "Enemy|Combat")
	int32 ShotsFired = 0;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Transient, Category = "Enemy|Cover")
	bool bInCover = false;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Transient, Category = "Enemy|Cover")
	FVector CoverTargetLocation = FVector::ZeroVector;

	UPROPERTY(ReplicatedUsing = OnRep_BossPhase, VisibleAnywhere, BlueprintReadOnly, Transient, Category = "Enemy|Boss")
	ESRBossPhase BossPhase = ESRBossPhase::None;

	UFUNCTION()
	void OnRep_BossPhase();

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Enemy|Boss", meta = (ClampMin = "100.0"))
	float BossShockwaveRadius = 550.0f;

	/** Seconds between the Shockwave warning cue and the shockwave damage. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Enemy|Boss", meta = (ClampMin = "0.0"))
	float BossShockwaveWarningTime = 1.25f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Enemy|Boss", meta = (ClampMin = "0.02"))
	float BossVolleyInterval = 0.12f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Enemy|Boss", meta = (ClampMin = "50.0"))
	float BossAcidRadius = 320.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Enemy|Boss", meta = (ClampMin = "0.0"))
	float BossAcidWarningTime = 1.1f;

	/** MiniBoss area attack warning. */
	UPROPERTY(Replicated, VisibleAnywhere, BlueprintReadOnly, Transient, Category = "Enemy|Boss")
	bool bBossAcidWarningActive = false;

	UPROPERTY(Replicated, VisibleAnywhere, BlueprintReadOnly, Transient, Category = "Enemy|Boss")
	float BossAcidWarningRemaining = 0.0f;

	UPROPERTY(Replicated, VisibleAnywhere, BlueprintReadOnly, Transient, Category = "Enemy|Boss")
	FVector BossAcidTargetLocation = FVector::ZeroVector;

	UPROPERTY(Replicated, VisibleAnywhere, BlueprintReadOnly, Transient, Category = "Enemy|Boss")
	float BossAcidWarningRadius = 0.0f;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Transient, Category = "Enemy|Boss")
	ESRBossAbility ActiveBossAbility = ESRBossAbility::None;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Transient, Category = "Enemy|Boss")
	ESRBossAbility LastBossAbility = ESRBossAbility::None;

	UPROPERTY(ReplicatedUsing = OnRep_BossShockwaveWarning, VisibleAnywhere, BlueprintReadOnly, Transient, Category = "Enemy|Boss")
	bool bBossShockwaveWarningActive = false;

	UPROPERTY(Replicated, VisibleAnywhere, BlueprintReadOnly, Transient, Category = "Enemy|Boss")
	float BossShockwaveWarningRemaining = 0.0f;

	UFUNCTION()
	void OnRep_BossShockwaveWarning();

	// ---------------------------------------------------------------- Visual
	/** Body mesh. Keeps a simple cylinder fallback when the asset is missing. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Enemy|Visual")
	TObjectPtr<UStaticMesh> EnemyMeshAsset = nullptr;

	/** Visible static body mesh, used when no rigged skeletal mesh is available. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Enemy|Visual")
	TObjectPtr<UStaticMeshComponent> EnemyMesh;

	/** Ground marker that shows the Acid Pool danger area during the warning. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Enemy|Boss")
	TObjectPtr<UStaticMeshComponent> AcidWarningCueMesh;

	/** Rigged body mesh with the shared enemy skeleton. Preferred over EnemyMesh. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Enemy|Visual")
	TObjectPtr<USREnemySkeletalMeshComponent> EnemySkeletalMesh;

	/** Catalog weapon held in the right hand. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Enemy|Visual")
	TObjectPtr<ASRWeaponBase> EnemyWeapon;

	UPROPERTY(ReplicatedUsing = OnRep_EnemyArchetype, EditAnywhere, BlueprintReadWrite, Category = "Enemy|Visual")
	ESREnemyArchetype EnemyArchetype = ESREnemyArchetype::AlienTrooper;

	UFUNCTION()
	void OnRep_EnemyArchetype();

	UFUNCTION(BlueprintCallable, Category = "Enemy|Visual")
	void SetEnemyArchetype(ESREnemyArchetype NewArchetype);

	/** Base combat numbers for the given archetype before difficulty and co-op scaling. */
	UFUNCTION(BlueprintPure, Category = "Enemy|Visual")
	static FSREnemyArchetypeProfile GetArchetypeProfile(ESREnemyArchetype Archetype);

	/** Applies co-op health and damage multipliers for the given player count. */
	UFUNCTION(BlueprintCallable, Category = "Difficulty")
	void ApplyCoopScaling(int32 PlayerCount);

	/** Finds a floor-level spot around a point with a clear path, no wall or cover overlap,
	 *  no nearby pawn, and space from other living enemies. Shared by wave spawns and boss adds. */
	static bool FindSafeSpawnSpotNear(const UWorld* World, const FVector& AroundLocation, float BaseYaw,
		TArrayView<const float> Distances, float Radius, float HalfHeight, const AActor* IgnoreActor, FVector& OutLocation);

	UFUNCTION(BlueprintPure, Category = "Difficulty")
	int32 GetAppliedCoopPlayers() const { return AppliedCoopPlayers; }

	/** Marks the Robot Alien encounter that owns this enemy, so boss adds count for wave clear. */
	void SetEncounterSpawner(ASRAlienWaveSpawner* InSpawner);
	ASRAlienWaveSpawner* GetEncounterSpawner() const;

	/** Number of health phases for the archetype: 3 for the Boss, 2 for the MiniBoss, 0 otherwise. */
	UFUNCTION(BlueprintPure, Category = "Enemy|Boss")
	static int32 GetBossPhaseCount(ESREnemyArchetype Archetype);

	/** Maps a health fraction to the boss phase for the archetype. */
	UFUNCTION(BlueprintPure, Category = "Enemy|Boss")
	static ESRBossPhase GetBossPhaseForHealth(ESREnemyArchetype Archetype, float HealthFraction);

	/** Returns the tuning profile for one boss phase. */
	UFUNCTION(BlueprintPure, Category = "Enemy|Boss")
	static FSRBossPhaseProfile GetBossPhaseProfile(ESREnemyArchetype Archetype, ESRBossPhase Phase);

	/** Updates the boss phase from current health and runs phase transition effects. */
	UFUNCTION(BlueprintCallable, Category = "Enemy|Boss")
	void RefreshBossPhase();

	/** Picks the next special ability for the current boss state, or None. */
	UFUNCTION(BlueprintPure, Category = "Enemy|Boss")
	static ESRBossAbility SelectBossAbility(ESREnemyArchetype Archetype, ESRBossPhase Phase, ESRBossAbility LastAbility,
		float TargetDistance, ESRBossFightTactic PreferredTactic, float ShockwaveRadius);

	/** Starts one boss ability when the phase allows it. */
	UFUNCTION(BlueprintCallable, Category = "Enemy|Boss")
	bool TryUseBossAbility(ESRBossAbility Ability, bool bIgnoreCooldown = false);

	/** Ends the Shockwave warning now and applies the shockwave damage. */
	UFUNCTION(BlueprintCallable, Category = "Enemy|Boss")
	bool CompleteBossShockwaveWarning();

	/** Ends the MiniBoss Acid Pool warning now and applies the area damage. */
	UFUNCTION(BlueprintCallable, Category = "Enemy|Boss")
	bool CompleteBossAcidWarning();

	UFUNCTION(BlueprintPure, Category = "Enemy|Boss")
	bool IsBossAcidWarningActive() const { return bBossAcidWarningActive; }

	UFUNCTION(BlueprintPure, Category = "Enemy|Boss")
	float GetBossAcidWarningTime() const { return BossAcidWarningTime; }

	UFUNCTION(BlueprintPure, Category = "Enemy|Boss")
	float GetBossAcidWarningRemaining() const { return BossAcidWarningRemaining; }

	UFUNCTION(BlueprintPure, Category = "Enemy|Boss")
	FVector GetBossAcidTargetLocation() const { return BossAcidTargetLocation; }

	UFUNCTION(BlueprintPure, Category = "Enemy|Boss")
	float GetBossAcidRadius() const { return BossAcidRadius; }

	UFUNCTION(BlueprintPure, Category = "Enemy|Boss")
	bool IsBossAcidWarningCueVisible() const { return bBossAcidWarningCueVisible; }

	UFUNCTION(BlueprintPure, Category = "Enemy|Boss")
	FVector GetBossAcidWarningCueLocation() const { return BossAcidWarningCueLocation; }

	UFUNCTION(BlueprintPure, Category = "Enemy|Boss")
	float GetBossAcidWarningCueRadius() const { return BossAcidWarningCueRadius; }

	UFUNCTION(BlueprintPure, Category = "Enemy|Boss")
	int32 GetBossMemoryDefeats() const { return BossMemoryDefeats; }

	UFUNCTION(BlueprintPure, Category = "Enemy|Boss")
	ESRBossFightTactic GetBossPreferredTactic() const { return BossPreferredTactic; }

	UFUNCTION(BlueprintPure, Category = "Enemy|Boss")
	FString GetBossAdaptedPlayerId() const { return BossAdaptedPlayerId; }

	UFUNCTION(BlueprintPure, Category = "Enemy|Boss")
	float GetBossAdaptationCooldownScale() const { return BossAdaptationCooldownScale; }

	UFUNCTION(BlueprintPure, Category = "Enemy|Boss")
	float GetBossAdaptationDamageScale() const { return BossAdaptationDamageScale; }

	UFUNCTION(BlueprintPure, Category = "Enemy|Boss")
	float GetBossAdaptationAccuracyScale() const { return BossAdaptationAccuracyScale; }

	UFUNCTION(BlueprintPure, Category = "Enemy|Boss")
	float GetBossAdaptationMoveSpeedScale() const { return BossAdaptationMoveSpeedScale; }

	UFUNCTION(BlueprintPure, Category = "Enemy|Boss")
	float GetBossAdaptationRadiusScale() const { return BossAdaptationRadiusScale; }

	/** World time when the boss can use its next special ability. */
	UFUNCTION(BlueprintPure, Category = "Enemy|Boss")
	float GetBossNextAbilityTime() const { return NextBossAbilityTime; }

	UFUNCTION(BlueprintPure, Category = "Enemy|Boss")
	FString GetBossAdaptationSummary() const;

	/** Sets the current combat target for scripted or test use. */
	UFUNCTION(BlueprintCallable, Category = "Enemy|Combat")
	void SetCombatTarget(AActor* NewTarget);

	UFUNCTION(BlueprintPure, Category = "Enemy|Boss")
	bool IsBossEnemy() const { return GetBossPhaseCount(EnemyArchetype) > 0; }

	UFUNCTION(BlueprintPure, Category = "Enemy|Boss")
	ESRBossPhase GetBossPhase() const { return BossPhase; }

	UFUNCTION(BlueprintPure, Category = "Enemy|Boss")
	ESRBossAbility GetLastBossAbility() const { return LastBossAbility; }

	UFUNCTION(BlueprintPure, Category = "Enemy|Boss")
	ESRBossAbility GetActiveBossAbility() const { return ActiveBossAbility; }

	UFUNCTION(BlueprintPure, Category = "Enemy|Boss")
	int32 GetBossPhaseTransitionCount() const { return BossPhaseTransitionCount; }

	UFUNCTION(BlueprintPure, Category = "Enemy|Boss")
	int32 GetBossAbilityUseCount() const { return BossAbilityUseCount; }

	UFUNCTION(BlueprintPure, Category = "Enemy|Boss")
	int32 GetBossVolleyShotsRemaining() const { return BossVolleyShotsRemaining; }

	UFUNCTION(BlueprintPure, Category = "Enemy|Boss")
	bool IsBossShockwaveWarningActive() const { return bBossShockwaveWarningActive; }

	UFUNCTION(BlueprintPure, Category = "Enemy|Boss")
	float GetBossShockwaveWarningRemaining() const { return BossShockwaveWarningRemaining; }

	UFUNCTION(BlueprintPure, Category = "Enemy|Boss")
	float GetBossShockwaveWarningTime() const { return BossShockwaveWarningTime; }

	UFUNCTION(BlueprintPure, Category = "Enemy|Boss")
	int32 GetBossSummonedCount() const { return BossSummonedCount; }

	UFUNCTION(BlueprintPure, Category = "Enemy|Visual")
	ESREnemyArchetype GetEnemyArchetype() const { return EnemyArchetype; }

	/** Pirates and Aliens are different sides and fight each other. */
	UFUNCTION(BlueprintPure, Category = "Enemy|Faction")
	ESRFaction GetFaction() const;

	UFUNCTION(BlueprintPure, Category = "Enemy|Visual")
	USkeletalMeshComponent* GetEnemySkeletalMesh() const { return EnemySkeletalMesh; }

	UFUNCTION(BlueprintPure, Category = "Enemy|Visual")
	ASRWeaponBase* GetEnemyWeapon() const { return EnemyWeapon; }

	UFUNCTION(BlueprintPure, Category = "Enemy|Visual")
	bool HasRiggedEnemyMesh() const;

	/** True while the brief white hit flash is shown on this enemy. */
	UFUNCTION(BlueprintPure, Category = "Enemy|Visual")
	bool IsEnemyDamageFlashActive() const { return bDamageFlashActive; }

	int32 GetEnemyDamageFlashCount() const { return DamageFlashCount; }

	UFUNCTION(BlueprintPure, Category = "Enemy|Visual")
	bool IsEnemyAnimationPlaying() const;

	UFUNCTION(BlueprintPure, Category = "Enemy|Visual")
	FString GetEnemyAnimationName() const { return ActiveEnemyAnimationName; }

	UFUNCTION(BlueprintPure, Category = "Enemy|Visual")
	FString GetEnemyAnimationStateName() const { return EnemyAnimationStateName; }

	UFUNCTION(BlueprintPure, Category = "Enemy|Visual")
	float GetEnemyAnimationPosition() const;

	int32 GetEnemyAnimationChangeCount() const { return EnemyAnimationChangeCount; }

	/** Holds AS_Combat_Stance at a fixed time for capture frames and reports Combat state. */
	UFUNCTION(BlueprintCallable, Category = "Enemy|Visual")
	bool HoldCombatStanceForCapture(float TimeSeconds);

	/** Lets the live AI animation update again after a capture hold. */
	void ReleaseCaptureHold();

	/** Keeps this enemy from firing for the given time, used after a spawn. */
	UFUNCTION(BlueprintCallable, Category = "Enemy|Combat")
	void DelayAttack(float Seconds);

	// -------------------------------------------------------------- Hearing
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Transient, Category = "Hearing")
	float HearingRange = 3500.0f;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Transient, Category = "Hearing")
	bool bInvestigatingNoise = false;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Transient, Category = "Hearing")
	FVector HeardNoiseLocation = FVector::ZeroVector;

	// ------------------------------------------------------ Utility Intelligence
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Utility Intelligence")
	TObjectPtr<USRUtilityBrainComponent> UtilityBrain = nullptr;

	/** Optional profile assigned to the brain. Empty uses the built-in combat decisions. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Utility Intelligence")
	TObjectPtr<USRUtilityProfile> UtilityProfile = nullptr;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Transient, Category = "Utility Intelligence")
	FSRUtilitySelection LastDecision;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Transient, Category = "Utility Intelligence")
	FName CurrentActionId = NAME_None;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Transient, Category = "Utility Intelligence")
	FName CurrentTargetId = NAME_None;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Transient, Category = "Utility Intelligence")
	int32 DecisionExecutionCount = 0;

	UFUNCTION(BlueprintPure, Category = "Enemy")
	bool IsAlive() const { return Health > 0.0f; }

	UFUNCTION(BlueprintPure, Category = "Enemy")
	float GetHealth() const { return Health; }

	UFUNCTION(BlueprintPure, Category = "Enemy")
	float GetMaxHealth() const { return MaxHealth; }

	UFUNCTION(BlueprintPure, Category = "Enemy")
	float GetArmor() const { return Armor; }

	UFUNCTION(BlueprintPure, Category = "Enemy")
	float GetAttackDamage() const { return AttackDamage; }

	UFUNCTION(BlueprintPure, Category = "Enemy")
	float GetAimErrorDegrees() const { return AimErrorDegrees; }

	UFUNCTION(BlueprintPure, Category = "Enemy|Combat")
	int32 GetCurrentAmmo() const { return CurrentAmmo; }

	UFUNCTION(BlueprintPure, Category = "Enemy|Combat")
	int32 GetMagazineSize() const { return MagazineSize; }

	UFUNCTION(BlueprintPure, Category = "Enemy|Combat")
	bool IsReloading() const { return bReloading; }

	UFUNCTION(BlueprintPure, Category = "Enemy|Combat")
	int32 GetShotsFired() const { return ShotsFired; }

	UFUNCTION(BlueprintPure, Category = "Enemy|Cover")
	bool IsInCoverState() const { return bInCover; }

	UFUNCTION(BlueprintPure, Category = "Enemy|Cover")
	FVector GetCoverTargetLocation() const { return CoverTargetLocation; }

	UFUNCTION(BlueprintPure, Category = "Enemy")
	float GetArmorDamageResistance() const;

	/** Health divided by the damage that gets through armor, useful for comparing modes. */
	UFUNCTION(BlueprintPure, Category = "Enemy")
	float GetEffectiveHealth() const;

	UFUNCTION(BlueprintPure, Category = "Enemy")
	ESRDifficultyMode GetAppliedDifficulty() const { return AppliedDifficulty; }

	UFUNCTION(BlueprintPure, Category = "Utility Intelligence")
	USRUtilityBrainComponent* GetUtilityBrain() const { return UtilityBrain; }

	UFUNCTION(BlueprintPure, Category = "Utility Intelligence")
	FSRUtilitySelection GetLastDecision() const { return LastDecision; }

	UFUNCTION(BlueprintPure, Category = "Utility Intelligence")
	int32 GetDecisionExecutionCount() const { return DecisionExecutionCount; }

	/** Sends a noise to every living enemy within the noise radius and its hearing range. */
	static void ReportNoise(UWorld* World, const FVector& Location, float Radius, AActor* NoiseInstigator = nullptr);

	/** Starts or updates the investigation of a heard noise. Returns false when the enemy cannot hear it. */
	UFUNCTION(BlueprintCallable, Category = "Hearing")
	bool HearNoise(const FVector& Location, AActor* NoiseInstigator = nullptr);

	UFUNCTION(BlueprintPure, Category = "Hearing")
	bool IsInvestigatingNoise() const { return bInvestigatingNoise; }

	UFUNCTION(BlueprintPure, Category = "Hearing")
	FVector GetHeardNoiseLocation() const { return HeardNoiseLocation; }

	UFUNCTION(BlueprintPure, Category = "Hearing")
	float GetHearingRange() const { return HearingRange; }

	UFUNCTION(BlueprintCallable, Category = "Utility Intelligence")
	void SetUtilityProfile(USRUtilityProfile* NewProfile);

	/** Starts a reload when the magazine is not full. */
	UFUNCTION(BlueprintCallable, Category = "Enemy|Combat")
	void StartReload();

	/** Applies the mode from Project Settings and updates health, armor, damage and the brain. */
	UFUNCTION(BlueprintCallable, Category = "Difficulty")
	void ApplyDifficultyMode(ESRDifficultyMode NewMode);

	UFUNCTION(BlueprintCallable, Category = "Difficulty")
	void ApplyDifficultyProfile(const FSRDifficultyProfile& Profile);

	/** Runs one decision tick now and returns the executed decision. */
	UFUNCTION(BlueprintCallable, Category = "Utility Intelligence")
	FSRUtilitySelection EvaluateDecisionNow();

	/** Called when the brain selects a decision. Override to play animations, shoot or move. */
	UFUNCTION(BlueprintNativeEvent, BlueprintCallable, Category = "Utility Intelligence")
	void ExecuteUtilityDecision(const FSRUtilitySelection& Selection);
	virtual void ExecuteUtilityDecision_Implementation(const FSRUtilitySelection& Selection);

protected:
	UFUNCTION()
	void HandleUtilityDecisionChosen(const FSRUtilitySelection& Selection);

	void ApplyArchetypeProfile(ESREnemyArchetype Archetype);
	void RefreshCombatStats();
	void UpdateBossAbilities(float Now);
	void SpawnBossAdds(int32 Count);
	bool FindBossAddSpawnLocation(int32 Index, int32 Count, FVector& OutLocation) const;
	void ClearBossAdds();
	void ApplyBossShockwaveDamage();
	void ApplyBossAcidDamage();
	void UpdateBossWarningCueVisuals();
	ASRMarineCharacter* ResolvePlayerAttacker(const AController* EventInstigator, const AActor* DamageCauser) const;
	void ApplyBossMemoryProfile(ESREnemyArchetype Archetype);
	void UpdateBossMemoryForTarget();
	void RecordBossFightDefeat();
	void ResolveEnemyMesh();
	void ResolveEnemyWeapon();
	void ApplyEnemyDeathVisuals();
	void ResetEnemyDamageFlashMaterials();
	void PlayDamageFlash();
	void ClearDamageFlash();
	void UpdateEnemyAnimation(float DeltaSeconds);
	UAnimSequence* ResolveEnemyAnimation(const FName& ClipKey);
	void UpdateUtilityContext();
	void UpdateNoiseInvestigation(float DeltaSeconds);
	void UpdateCombatState(float DeltaSeconds);
	void UpdateActionMovement(float DeltaSeconds);
	void UpdateShooting(float Now);
	AActor* ResolveTargetActor(const FName& TargetId) const;
	ASRCoverActor* FindBestCover(const FVector& FromLocation, FVector& OutStandLocation, int32& OutSlotIndex, float& OutQuality,
		TArray<FVector>* OutPath = nullptr) const;
	void ReleaseCover();
	void MoveToward(const FVector& TargetLocation, float StopDistance);
	void ResetMovePath();
	bool RebuildMovePath(const FVector& Goal, FName ActionId);
	bool FollowMovePath(const FVector& Goal, float StopDistance, FName ActionId, float DeltaSeconds,
		float GoalRefreshDistance = 60.0f, float ReplanInterval = 0.0f, float WaypointRadius = 22.0f);

	TWeakObjectPtr<AActor> CurrentTargetActor;
	TWeakObjectPtr<ASRCoverActor> ReservedCoverActor;
	int32 ReservedCoverSlot = INDEX_NONE;
	TArray<FVector> MovePath;
	int32 MovePathIndex = 0;
	FVector MovePathGoal = FVector::ZeroVector;
	FName MovePathActionId = NAME_None;
	FVector MovePathStuckLocation = FVector::ZeroVector;
	float MovePathStuckTime = 0.0f;
	int32 MovePathStuckRetries = 0;
	float MovePathLastPlanTime = -1000.0f;
	float LastReachableCoverQuality = 0.0f;
	float LastCoverSearchTime = -1000.0f;
	FVector LastCoverSearchLocation = FVector::ZeroVector;
	float ReloadEndTime = 0.0f;
	float NextShotTime = 0.0f;
	float LastDamagedTime = -1000.0f;
	float NoiseInvestigationStartTime = 0.0f;
	float NoiseInvestigationTimeout = 15.0f;
	float NoiseArrivalDistance = 120.0f;
	bool bDifficultyApplied = false;
	int32 AppliedCoopPlayers = 1;
	TWeakObjectPtr<ASRAlienWaveSpawner> EncounterSpawner;
	float NextBossAbilityTime = 0.0f;
	float NextBossVolleyShotTime = 0.0f;
	float BossShockwaveImpactTime = 0.0f;
	float BossAcidImpactTime = 0.0f;
	float BossFightStartTime = -1.0f;
	TMap<FString, FSRBossFightMemory> BossFightPlayerStats;
	TMap<FString, FString> BossFightPlayerLegacyIds;
	FString BossAdaptedPlayerId;
	FSRBossFightMemory BossFightMemory;
	ESRBossFightTactic BossPreferredTactic = ESRBossFightTactic::None;
	int32 BossMemoryDefeats = 0;
	float BossAdaptationCooldownScale = 1.0f;
	float BossAdaptationDamageScale = 1.0f;
	float BossAdaptationAccuracyScale = 1.0f;
	float BossAdaptationMoveSpeedScale = 1.0f;
	float BossAdaptationRadiusScale = 1.0f;
	TArray<TWeakObjectPtr<ASREnemyCharacter>> BossSummonedAdds;
	int32 BossVolleyShotsRemaining = 0;
	int32 BossPhaseTransitionCount = 0;
	int32 BossAbilityUseCount = 0;
	int32 BossSummonedCount = 0;
	FSRDifficultyProfile ActiveDifficultyProfile;
	float LastObservedMaxHealth = 0.0f;
	bool bStatsInitialized = false;

	UPROPERTY(Transient)
	TObjectPtr<UAnimSequence> ActiveEnemyAnimation = nullptr;

	UPROPERTY(Transient)
	TMap<FName, TObjectPtr<UAnimSequence>> EnemyAnimationCache;

	FString ActiveEnemyAnimationName;
	FString EnemyAnimationStateName;
	bool bAnimationHeldForCapture = false;
	int32 EnemyAnimationChangeCount = 0;
	float LastEnemyAnimationChangeTime = -100.0f;
	TSet<FName> MissingEnemyAnimations;
	bool bUsingSkeletalEnemyMesh = false;

	/** Host animation inputs sent to clients: bit 0 combat, bit 1 reload, bit 2 cover. */
	UPROPERTY(Replicated)
	uint8 ReplicatedEnemyAnimState = 0;

	/** Dynamic materials used only while the short white hit flash is active. */
	UPROPERTY(Transient)
	TObjectPtr<UMaterialInstanceDynamic> AcidWarningCueMaterial;

	bool bBossAcidWarningCueVisible = false;
	FVector BossAcidWarningCueLocation = FVector::ZeroVector;
	float BossAcidWarningCueRadius = 0.0f;

	UPROPERTY(Transient)
	TArray<TObjectPtr<UMaterialInstanceDynamic>> DamageFlashMaterials;

	UPROPERTY(Transient)
	TArray<TObjectPtr<UMaterialInterface>> DamageFlashOriginalMaterials;

	TArray<FLinearColor> DamageFlashPrimaryColors;
	TArray<float> DamageFlashBaseMapStrengths;
	FTimerHandle DamageFlashTimer;
	bool bDamageFlashActive = false;
	int32 DamageFlashCount = 0;
};
