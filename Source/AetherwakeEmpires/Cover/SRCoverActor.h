#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "Cover/SRCoverTypes.h"
#include "SRCoverActor.generated.h"

class USceneComponent;
class UStaticMeshComponent;

/**
 * A piece of usable cover. Place it in a level (or spawn it from the station generator).
 * The actor origin sits on the floor. +X is the cover face normal, so the face looks along forward.
 * Co-op safe: slots are reserved by pawns, so two Marines never share one slot.
 */
UCLASS()
class AETHERWAKEEMPIRES_API ASRCoverActor : public AActor
{
	GENERATED_BODY()

public:
	ASRCoverActor();

	virtual void OnConstruction(const FTransform& Transform) override;
	virtual void Tick(float DeltaSeconds) override;
	virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;

	/** Root stays at the actor origin on the floor, so moving the mesh never moves the actor. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Cover")
	TObjectPtr<USceneComponent> SceneRoot;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Cover")
	TObjectPtr<UStaticMeshComponent> CoverMesh;

	/** Height of the obstacle in centimetres. 90 is a crate, 220 is a full wall. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, ReplicatedUsing = OnRep_CoverDimensions, Category = "Cover")
	float CoverHeight = 110.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, ReplicatedUsing = OnRep_CoverDimensions, Category = "Cover")
	float CoverHalfWidth = 200.0f;

	/** Thickness along the face normal. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, ReplicatedUsing = OnRep_CoverDimensions, Category = "Cover")
	float CoverDepth = 60.0f;

	/** Where a snapped Marine's body centre sits above the floor. Matches the Marine capsule. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Cover")
	float BodyCentreHeight = 96.0f;

	/**
	 * Station look that travels to clients with the cover actor: 0 plain cover, 1 corporate station,
	 * 2 derelict station. The station generator applies the matching tint material and cover tags.
	 */
	UPROPERTY(ReplicatedUsing = OnRep_StationCoverLook)
	uint8 StationCoverLook = 0;

	static constexpr uint8 StationLookNone = 0;
	static constexpr uint8 StationLookCorporate = 1;
	static constexpr uint8 StationLookDerelict = 2;

	/** Rebuilds the visible blockout mesh from the values above. Call after changing them from script. */
	UFUNCTION(BlueprintCallable, Category = "Cover")
	void RebuildCoverMesh();

	UFUNCTION(BlueprintPure, Category = "Cover")
	FVector GetCoverOrigin() const;

	UFUNCTION(BlueprintPure, Category = "Cover")
	FVector GetCoverNormal() const;

	UFUNCTION(BlueprintPure, Category = "Cover")
	FVector GetCoverRight() const;

	UFUNCTION(BlueprintPure, Category = "Cover")
	ESRCoverType GetCoverType() const;

	UFUNCTION(BlueprintPure, Category = "Cover")
	TArray<FSRCoverSlot> GetSlots() const;

	UFUNCTION(BlueprintPure, Category = "Cover")
	FSRCoverSlot GetSlot(int32 Index) const;

	UFUNCTION(BlueprintPure, Category = "Cover")
	int32 GetSlotCount() const;

	UFUNCTION(BlueprintPure, Category = "Cover")
	int32 FindNearestFreeSlot(const FVector& FromLocation) const;

	/** Nearest slot position, occupied or not. Used while sliding to keep one reservation. */
	UFUNCTION(BlueprintPure, Category = "Cover")
	int32 FindNearestSlot(const FVector& FromLocation) const;

	UFUNCTION(BlueprintPure, Category = "Cover")
	bool IsSlotOccupied(int32 Index) const;

	/** Server only. Returns true when the slot is free or already held by this pawn. */
	bool ReserveSlot(APawn* Pawn, int32 SlotIndex);

	/** Server only. */
	void ReleaseSlot(APawn* Pawn);

	/** Server only. Drops every other reservation of the pawn and takes the new slot. */
	bool MoveReservation(APawn* Pawn, int32 NewSlot);

protected:
	/** Rebuilds the mesh on clients when the replicated size arrives (station cover is spawned at runtime). */
	UFUNCTION()
	void OnRep_CoverDimensions();

	/** Applies the station tint material and cover tags on clients when the replicated look arrives. */
	UFUNCTION()
	void OnRep_StationCoverLook();

	/** Retries the station cover look while the owning generator is not yet resolved on the client. */
	void ApplyPendingStationCoverLook();

	UPROPERTY(Replicated)
	TArray<TObjectPtr<APawn>> SlotOccupants;

	/** True on a client copy until the station cover look has been applied by the owning generator. */
	bool bStationCoverLookPending = false;
};
