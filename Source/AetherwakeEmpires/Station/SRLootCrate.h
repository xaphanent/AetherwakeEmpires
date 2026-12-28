#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "SRLootCrate.generated.h"

class ASRMarineCharacter;
class UMaterialInstanceDynamic;
class UPointLightComponent;
class UStaticMeshComponent;

/**
 * One searchable supply crate in a station. Each crate holds two catalog parts and
 * one catalog weapon, picked from the station seed and the crate index. The server
 * grants the contents once when a nearby Marine searches it with E.
 */
UCLASS()
class AETHERWAKEEMPIRES_API ASRLootCrate : public AActor
{
	GENERATED_BODY()

public:
	ASRLootCrate();

	virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;
	virtual void BeginPlay() override;

	/** Distance in cm at which a Marine can search the crate. */
	static constexpr float InteractRadiusCm = 240.0f;

	/** Pick this crate's weapon and two parts from the station seed and crate index. */
	void InitCrate(int32 InSeed, int32 InIndex, const FString& InLabel);

	/** Server: check the Marine and inventory space, then grant the contents once. */
	bool Search(ASRMarineCharacter* Marine);

	/** True when the Marine is close enough and the crate still has loot. */
	bool CanSearch(const ASRMarineCharacter* Marine) const;

	const FString& GetCrateLabel() const { return CrateLabel; }
	FName GetContainedWeaponId() const { return ContainedWeaponId; }
	const TArray<FName>& GetContainedPartIds() const { return ContainedPartIds; }
	bool IsOpened() const { return bOpened; }
	int32 GetCrateIndex() const { return CrateIndex; }

protected:
	void ApplyColors();
	void ApplyOpenedVisual();

	UFUNCTION()
	void OnRep_Opened();

	UPROPERTY(ReplicatedUsing = OnRep_Opened)
	bool bOpened = false;

	UPROPERTY(Replicated)
	FName ContainedWeaponId;

	UPROPERTY(Replicated)
	TArray<FName> ContainedPartIds;

	UPROPERTY(Replicated)
	FString CrateLabel;

	int32 CrateSeed = 0;
	int32 CrateIndex = 0;

	UPROPERTY()
	TObjectPtr<USceneComponent> SceneRoot;

	UPROPERTY()
	TObjectPtr<UStaticMeshComponent> BodyMesh;

	UPROPERTY()
	TObjectPtr<UStaticMeshComponent> LidMesh;

	UPROPERTY()
	TObjectPtr<UStaticMeshComponent> StripMesh;

	UPROPERTY()
	TObjectPtr<UPointLightComponent> CrateLight;

	UPROPERTY()
	TArray<TObjectPtr<UMaterialInstanceDynamic>> ColorMaterials;
};
