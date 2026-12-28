#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "SRBulletMarkPoolCheck.generated.h"

class ASRBulletMarkPool;
class UInstancedStaticMeshComponent;

/**
 * Focused check of the local bullet mark pool. It adds marks past the 64-mark cap, checks
 * that the pool never exceeds 64 live marks and overwrites the oldest slot, then waits past
 * the 30 s mark life and checks that every instance is hidden and the pool can reuse a hidden
 * slot. Writes Saved/BulletMarkPoolReport.txt.
 *
 * Start with -SRBulletMarkPoolCheck on /Game/Maps/L_CoverTest (headless).
 */
UCLASS()
class AETHERWAKEEMPIRES_API ASRBulletMarkPoolCheck : public AActor
{
	GENERATED_BODY()

public:
	ASRBulletMarkPoolCheck();

	virtual void Tick(float DeltaSeconds) override;

private:
	void BeginCheck();
	void Finish();
	void Check(bool bCondition, const FString& Step, const FString& Detail);
	void LogStep(const FString& Step, const FString& Detail);
	UInstancedStaticMeshComponent* GetMarkMesh() const;
	FVector MarkLocation(int32 Index) const;
	FVector StoredLocation(int32 Index) const;
	bool HasLiveMarkNear(const FVector& Location) const;
	int32 CountHiddenInstances() const;

	TWeakObjectPtr<ASRBulletMarkPool> Pool;
	TArray<FString> Results;
	int32 Checks = 0;
	int32 Failures = 0;
	int32 State = 0;
	float TotalTime = 0.0f;
	float StateTime = 0.0f;
	int32 MaxLiveSeen = 0;
	double LastMarkTime = 0.0;
	bool bCheckedBeforeExpiry = false;
	bool bFinished = false;
};
