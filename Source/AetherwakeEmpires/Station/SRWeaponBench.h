#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "SRWeaponBench.generated.h"

class UMaterialInstanceDynamic;
class UPointLightComponent;
class UStaticMeshComponent;

/**
 * One weapon workbench in a station. It has no collision; the Marine checks the
 * distance and opens the bench panel with B. Swapping, upgrading and scrapping
 * all run through the server on the Marine's inventory component.
 */
UCLASS()
class AETHERWAKEEMPIRES_API ASRWeaponBench : public AActor
{
	GENERATED_BODY()

public:
	ASRWeaponBench();

	virtual void BeginPlay() override;

	/** Distance in cm at which a Marine can open the bench. */
	static constexpr float InteractRadiusCm = 300.0f;

	FString GetBenchName() const { return TEXT("Weapon Bench"); }

protected:
	void ApplyBenchColors();

	UPROPERTY()
	TObjectPtr<USceneComponent> SceneRoot;

	UPROPERTY()
	TObjectPtr<UStaticMeshComponent> BaseMesh;

	UPROPERTY()
	TObjectPtr<UStaticMeshComponent> WorktopMesh;

	UPROPERTY()
	TObjectPtr<UStaticMeshComponent> BackboardMesh;

	UPROPERTY()
	TObjectPtr<UStaticMeshComponent> ScreenMesh;

	UPROPERTY()
	TObjectPtr<UStaticMeshComponent> RackMesh;

	UPROPERTY()
	TObjectPtr<UPointLightComponent> BenchLight;

	UPROPERTY()
	TArray<TObjectPtr<UMaterialInstanceDynamic>> ColorMaterials;
};
