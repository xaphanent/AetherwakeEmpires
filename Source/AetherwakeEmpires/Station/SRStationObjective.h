#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "Station/SRStationTypes.h"
#include "SRStationObjective.generated.h"

class ASRMarineCharacter;
class UMaterialInstanceDynamic;
class UPointLightComponent;
class UStaticMeshComponent;

/** Objective text for one station room role. */
struct FStationObjectiveDefinition
{
	FName Id;
	const TCHAR* Title = TEXT("");
	const TCHAR* Prompt = TEXT("");
};

namespace SRStation
{
	/** One objective is tied to each room role present in a generated station layout. */
	FStationObjectiveDefinition GetStationObjectiveForRole(ERoomRole Role);
}

/**
 * One interactable mission objective placed in a generated station room. The server owns
 * completion and replicates it to every client. Press E near the marker to complete it.
 */
UCLASS()
class AETHERWAKEEMPIRES_API ASRStationObjective : public AActor
{
	GENERATED_BODY()

public:
	ASRStationObjective();

	virtual void BeginPlay() override;
	virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;

	/** Distance in cm at which a Marine can find and complete the objective. */
	static constexpr float InteractRadiusCm = 320.0f;

	/** Server: set the definition and room data before the first network update. */
	void InitObjective(SRStation::ERoomRole InRole, int32 InRoomIndex);

	/** Server: complete this objective once for a nearby living Marine. */
	bool Complete(ASRMarineCharacter* Marine);

	/** True when the Marine is close enough and the objective is still open. */
	bool CanInteract(const ASRMarineCharacter* Marine) const;

	UFUNCTION(BlueprintPure, Category = "Objective")
	FName GetObjectiveId() const { return ObjectiveId; }

	UFUNCTION(BlueprintPure, Category = "Objective")
	const FString& GetObjectiveTitle() const { return ObjectiveTitle; }

	UFUNCTION(BlueprintPure, Category = "Objective")
	const FString& GetPromptText() const { return PromptText; }

	UFUNCTION(BlueprintPure, Category = "Objective")
	const FString& GetRoomName() const { return RoomName; }

	SRStation::ERoomRole GetRoomRole() const { return static_cast<SRStation::ERoomRole>(RoomRoleValue); }
	int32 GetRoomIndex() const { return RoomIndex; }

	UFUNCTION(BlueprintPure, Category = "Objective")
	bool IsCompleted() const { return bCompleted; }

protected:
	UFUNCTION()
	void OnRep_Completed();

	void ApplyObjectiveVisual();

	UPROPERTY(Replicated)
	FName ObjectiveId;

	UPROPERTY(Replicated)
	FString ObjectiveTitle;

	UPROPERTY(Replicated)
	FString PromptText;

	UPROPERTY(Replicated)
	FString RoomName;

	UPROPERTY(Replicated)
	uint8 RoomRoleValue = 0;

	UPROPERTY(Replicated)
	int32 RoomIndex = INDEX_NONE;

	UPROPERTY(ReplicatedUsing = OnRep_Completed)
	bool bCompleted = false;

	UPROPERTY()
	TObjectPtr<USceneComponent> SceneRoot;

	UPROPERTY()
	TObjectPtr<UStaticMeshComponent> BaseMesh;

	UPROPERTY()
	TObjectPtr<UStaticMeshComponent> ColumnMesh;

	UPROPERTY()
	TObjectPtr<UStaticMeshComponent> BeaconMesh;

	UPROPERTY()
	TObjectPtr<UPointLightComponent> BeaconLight;

	UPROPERTY()
	TObjectPtr<UMaterialInstanceDynamic> BeaconMaterial;
};
