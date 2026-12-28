#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "SRBatteryPickup.generated.h"

class UStaticMeshComponent;

/**
 * One spare flashlight battery in a station. The server grants it to the first Marine
 * that walks close enough, then removes the pickup. The pickup has no collision and
 * uses a simple proximity check so it works the same in normal play and headless tests.
 */
UCLASS()
class AETHERWAKEEMPIRES_API ASRBatteryPickup : public AActor
{
	GENERATED_BODY()

public:
	ASRBatteryPickup();

	virtual void Tick(float DeltaSeconds) override;

	/** Distance in cm at which a Marine picks up the battery. */
	static constexpr float PickupRadiusCm = 120.0f;

protected:
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Battery")
	TObjectPtr<UStaticMeshComponent> PickupMesh;
};
