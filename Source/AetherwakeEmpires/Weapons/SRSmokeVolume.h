#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "SRSmokeVolume.generated.h"

class UStaticMeshComponent;

/**
 * Smoke from a smoke grenade. It blocks vision, not movement: no collision, no cover.
 * The Robot Alien AI adds a line of sight query against it in M4.
 */
UCLASS()
class AETHERWAKEEMPIRES_API ASRSmokeVolume : public AActor
{
	GENERATED_BODY()

public:
	ASRSmokeVolume();

	virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;

	void InitVolume(float InRadius, float LifeSeconds);

protected:
	void Expire();

	/** Radius is replicated so the cloud is the same size on every machine. */
	UFUNCTION()
	void OnRep_Radius();

	void ApplyRadius();

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Smoke")
	TObjectPtr<UStaticMeshComponent> VolumeMesh;

	UPROPERTY(ReplicatedUsing = OnRep_Radius)
	float Radius = 300.0f;
	FTimerHandle LifeTimer;
};
