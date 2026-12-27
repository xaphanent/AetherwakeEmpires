#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "SRFactionCombatTest.generated.h"

class ASREnemyCharacter;
class ASRMarineCharacter;
class ASRWeaponBase;

/**
 * Checks that Marines, Pirates and Aliens can damage and kill each other with combat
 * action. Start the game with -SRFactionCombatTest. The harness writes
 * Saved/FactionCombatTestReport.txt and quits.
 */
UCLASS()
class AETHERWAKEEMPIRES_API ASRFactionCombatTest : public AActor
{
	GENERATED_BODY()

public:
	ASRFactionCombatTest();

	virtual void BeginPlay() override;
	virtual void Tick(float DeltaSeconds) override;

protected:
	void StartCase();
	void UpdateAiCase(float DeltaSeconds);
	void StartMarineCase();
	void StartProjectileCase(ASRMarineCharacter* Marine, int32 FactionSlot);
	void StartFragCase(int32 FactionSlot);
	void UpdateProjectileCase(float DeltaSeconds);
	void UpdateFragCase(float DeltaSeconds);
	bool SpawnMarineTargetForCase(int32 FactionSlot);
	void FireProjectileAtTarget(ASRMarineCharacter* Marine);
	bool SpawnFragAtTarget();
	FVector GetCaseTargetPoint() const;
	float GetCaseTargetHealth() const;
	bool IsCaseTargetAlive() const;
	FString GetFactionLabel(int32 FactionSlot) const;
	void CleanupCase();
	void ParkPlayerMarine();
	void RestorePlayerMarine();
	ASREnemyCharacter* SpawnEnemy(uint8 ArchetypeValue, const FVector& Location);
	void DisableBrain(ASREnemyCharacter* Enemy);
	void SetupAttacker(ASREnemyCharacter* Enemy, float TargetMaxHealth, AActor* Target);
	void Check(bool bCondition, const FString& Step, const FString& Detail);
	void Finish();

	UPROPERTY()
	TObjectPtr<ASREnemyCharacter> Attacker;

	UPROPERTY()
	TObjectPtr<ASREnemyCharacter> TargetEnemy;

	UPROPERTY()
	TObjectPtr<ASREnemyCharacter> AllyEnemy;

	UPROPERTY()
	TObjectPtr<ASRMarineCharacter> TargetMarine;

	UPROPERTY()
	TObjectPtr<ASRWeaponBase> CaseWeapon;

	TWeakObjectPtr<AActor> CaseGrenade;
	TArray<FString> Results;
	int32 Checks = 0;
	int32 Failures = 0;
	bool bFinished = false;

	int32 CaseIndex = 0;
	int32 CombatStage = 0;
	float TotalTime = 0.0f;
	float CaseTime = 0.0f;
	float HealthBefore = 0.0f;
	float AllyHealthBefore = 0.0f;
	FName TargetName = NAME_None;
	FName LastSelectedTarget = NAME_None;
	bool bSawHostileDecision = false;
	bool bSawDamage = false;
	bool bSawNonLethalDamage = false;
	bool bPlayerParked = false;
	FString CaseLabel;
	float CaseNextFireTime = 0.0f;
	float CaseHealthAfterFirst = 0.0f;
	int32 CaseShots = 0;
	int32 CaseAmmoStart = 0;
	int32 CaseGrenades = 0;
	FVector SavedMarineLocation = FVector::ZeroVector;
	FRotator SavedMarineRotation = FRotator::ZeroRotator;
};
