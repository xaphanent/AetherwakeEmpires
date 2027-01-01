#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "SRUtilitySelfTest.generated.h"

/**
 * Self-test for Utility Intelligence, the editor preview scoring path, and all four
 * difficulty modes. Start the game with -SRUtilitySelfTest. The harness writes
 * Saved/UtilityIntelligenceTestReport.txt and quits.
 */
class ASREnemyCharacter;
class ASRMarineCharacter;
class ASRShootTarget;
class ASRCoverActor;
class ASRGrenade;
enum class ESRBossAbility : uint8;

UCLASS()
class AETHERWAKEEMPIRES_API ASRUtilitySelfTest : public AActor
{
	GENERATED_BODY()

public:
	ASRUtilitySelfTest();

	virtual void BeginPlay() override;
	virtual void Tick(float DeltaSeconds) override;

protected:
	void RunChecks();
	void UpdateHearingChecks(float DeltaSeconds);
	void StartActionChecks();
	void UpdateActionChecks(float DeltaSeconds);
	void StartAutoTimerChecks();
	void UpdateAutoTimerChecks(float DeltaSeconds);
	void StartSpawnCombatChecks();
	void UpdateSpawnCombatChecks(float DeltaSeconds);
	void StartWeaponNoiseChecks();
	void UpdateWeaponNoiseChecks(float DeltaSeconds);
	void StartGrenadeNoiseChecks();
	void UpdateGrenadeNoiseChecks(float DeltaSeconds);
	void StartBlockedAdvanceChecks();
	void UpdateBlockedAdvanceChecks(float DeltaSeconds);
	void StartBlockedTakeCoverChecks();
	void UpdateBlockedTakeCoverChecks(float DeltaSeconds);
	void StartBlockedInvestigateChecks();
	void UpdateBlockedInvestigateChecks(float DeltaSeconds);
	void StartBossAbilityCycleChecks();
	void UpdateBossAbilityCycleChecks(float DeltaSeconds);
	void Check(bool bCondition, const FString& Step, const FString& Detail);
	void Finish();

	UPROPERTY()
	TObjectPtr<ASREnemyCharacter> HearingEnemy;

	UPROPERTY()
	TObjectPtr<ASREnemyCharacter> ActionEnemy;

	UPROPERTY()
	TObjectPtr<ASRShootTarget> ActionTarget;

	UPROPERTY()
	TObjectPtr<ASRCoverActor> ActionCover;

	UPROPERTY()
	TObjectPtr<ASREnemyCharacter> AutoEnemy;

	UPROPERTY()
	TObjectPtr<ASRCoverActor> AutoCover;

	UPROPERTY()
	TObjectPtr<ASRShootTarget> AutoTarget;

	UPROPERTY()
	TObjectPtr<ASREnemyCharacter> SpawnCombatEnemy;

	UPROPERTY()
	TObjectPtr<ASREnemyCharacter> NoiseEnemy;

	UPROPERTY()
	TObjectPtr<ASRCoverActor> NoiseCover;

	UPROPERTY()
	TObjectPtr<ASREnemyCharacter> GrenadeNoiseEnemy;

	UPROPERTY()
	TObjectPtr<ASRCoverActor> GrenadeNoiseCover;

	UPROPERTY()
	TObjectPtr<ASRGrenade> GrenadeNoiseActor;

	UPROPERTY()
	TObjectPtr<ASREnemyCharacter> BlockedAdvanceEnemy;

	UPROPERTY()
	TObjectPtr<ASRShootTarget> BlockedAdvanceTarget;

	UPROPERTY()
	TObjectPtr<ASREnemyCharacter> BlockedTakeCoverEnemy;

	UPROPERTY()
	TObjectPtr<ASRShootTarget> BlockedTakeCoverTarget;

	UPROPERTY()
	TObjectPtr<ASRCoverActor> BlockedTakeCoverBlocker;

	UPROPERTY()
	TObjectPtr<ASRCoverActor> BlockedTakeCoverGoal;

	UPROPERTY()
	TObjectPtr<ASREnemyCharacter> BlockedInvestigateEnemy;

	UPROPERTY()
	TObjectPtr<ASREnemyCharacter> BossCycleEnemy;

	UPROPERTY()
	TObjectPtr<ASRMarineCharacter> BossCycleTarget;

	TArray<FString> Results;
	int32 Checks = 0;
	int32 Failures = 0;
	bool bDone = false;
	bool bChecksRan = false;
	bool bHearingMovedChecked = false;
	FVector HearingNoiseLocation = FVector::ZeroVector;
	float HearingInitialDistance = 0.0f;
	float HearingMinDistance = 0.0f;
	float HearingElapsed = 0.0f;
	int32 ActionStage = 0;
	float ActionStageTime = 0.0f;
	int32 ActionInitialAmmo = 0;
	int32 ActionInitialShots = 0;
	float ActionInitialTargetHealth = 0.0f;
	FVector ActionStartLocation = FVector::ZeroVector;
	float ActionStartDistance = 0.0f;
	int32 AutoStage = 0;
	float AutoStageTime = 0.0f;
	int32 AutoInitialDecisions = 0;
	float AutoInitialTargetHealth = 0.0f;
	FVector AutoStartLocation = FVector::ZeroVector;
	int32 SpawnCombatStage = 0;
	float SpawnCombatTime = 0.0f;
	float SpawnCombatHealthBefore = 0.0f;
	float SpawnCombatStartDistance = 0.0f;
	int32 WeaponNoiseStage = 0;
	float WeaponNoiseTime = 0.0f;
	int32 WeaponNoiseAmmoBefore = 0;
	int32 WeaponNoiseAmmoAfter = 0;
	FVector WeaponNoiseLocation = FVector::ZeroVector;
	int32 GrenadeNoiseStage = 0;
	float GrenadeNoiseTime = 0.0f;
	FVector GrenadeNoiseLocation = FVector::ZeroVector;
	int32 BlockedAdvanceStage = 0;
	float BlockedAdvanceTime = 0.0f;
	float BlockedAdvanceStartDistance = 0.0f;
	int32 BlockedTakeCoverStage = 0;
	float BlockedTakeCoverTime = 0.0f;
	float BlockedTakeCoverStartDistance = 0.0f;
	float BlockedTakeCoverMaxDetour = 0.0f;
	FVector BlockedTakeCoverStart = FVector::ZeroVector;
	FVector BlockedTakeCoverGoalLocation = FVector::ZeroVector;
	int32 BlockedInvestigateStage = 0;
	float BlockedInvestigateTime = 0.0f;
	float BlockedInvestigateStartDistance = 0.0f;
	float BlockedInvestigateMaxDetour = 0.0f;
	FVector BlockedInvestigateLocation = FVector::ZeroVector;
	int32 BossCycleStage = 0;
	float BossCycleTime = 0.0f;
	ESRBossAbility BossCycleFirstAbility = static_cast<ESRBossAbility>(0);
};
