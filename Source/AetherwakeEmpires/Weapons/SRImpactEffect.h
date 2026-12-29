#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "SRImpactEffect.generated.h"

class UInstancedStaticMeshComponent;
class UMaterialInterface;
class UPointLightComponent;
class UStaticMesh;
class UStaticMeshComponent;
class UWorld;

/**
 * Capped pool of local bullet marks. One instanced plane component and one shared bullet-hole
 * material hold up to MaxMarks impact marks, so sustained fire does not spawn an actor and two
 * dynamic materials per hit. The oldest mark is overwritten when the pool is full; marks expire after 30 s.
 */
UCLASS()
class AETHERWAKEEMPIRES_API ASRBulletMarkPool : public AActor
{
	GENERATED_BODY()

public:
	ASRBulletMarkPool();

	virtual void BeginPlay() override;
	virtual void Tick(float DeltaSeconds) override;

	/** Adds one mark at the surface hit, reusing a free or the oldest slot when needed. */
	bool AddBulletMark(const FVector& ImpactLocation, const FVector& ImpactNormal);

	/** World locations of the marks that are still inside their 30 s life. */
	void GetLiveMarkLocations(TArray<FVector>& OutLocations) const;

	int32 GetLiveMarkCount() const { return LiveCount; }

	/** World location of the most recently added live mark. */
	bool GetNewestMarkLocation(FVector& OutLocation) const;

	/** Finds the local mark pool for this world without creating one. */
	static ASRBulletMarkPool* Find(const UWorld* World);

	/** Finds or spawns the local mark pool for this world. */
	static ASRBulletMarkPool* FindOrCreate(UWorld* World);

	static constexpr int32 MaxMarks = 64;
	static constexpr float MarkLifeSeconds = 30.0f;

protected:
	UPROPERTY(VisibleAnywhere, Category = "Impact")
	TObjectPtr<UInstancedStaticMeshComponent> MarkMesh;

private:
	void ExpireMarks();
	void HideSlot(int32 Slot);
	bool IsImpactMaterialReady() const;
	void BeginFallbackMark();
	void RefreshImpactMaterial();
	void ApplyImpactMaterial();

	TArray<FTransform> SlotTransforms;
	TArray<double> SlotTimes;
	TArray<uint8> SlotLive;
	TArray<float> SlotMarkSizes;
	int32 InstanceCount = 0;
	int32 LiveCount = 0;
	bool bCanDrawMarks = false;
	bool bUsingFallbackMark = false;
	bool bWaitingForImpactMaterial = false;

	UPROPERTY()
	TObjectPtr<UMaterialInterface> ImpactMaterial;

	UPROPERTY()
	TObjectPtr<UStaticMesh> ImpactPlaneMesh;
};

/** A spark and a short light flash where a shot lands. */
UCLASS()
class AETHERWAKEEMPIRES_API ASRImpactEffect : public AActor
{
	GENERATED_BODY()

public:
	ASRImpactEffect();

	void InitImpact(const FVector& Location, const FVector& Normal);

	/** Leave a capped pooled dark bullet mark on a wall or cover hit, never on a character. */
	static void SpawnBulletMark(UWorld* World, const FVector& ImpactLocation, const FVector& ImpactNormal);

	/** Spawn a local tracer and impact spark; no live weapon is needed. */
	static ASRImpactEffect* SpawnProjectileImpactVisuals(UWorld* World, AActor* EffectOwner,
		const FVector& TracerStart, const FVector& ImpactLocation, const FVector& ImpactNormal);

protected:
	UPROPERTY(VisibleAnywhere, Category = "Impact")
	TObjectPtr<UStaticMeshComponent> SparkMesh;

	UPROPERTY(VisibleAnywhere, Category = "Impact")
	TObjectPtr<UPointLightComponent> FlashLight;
};
