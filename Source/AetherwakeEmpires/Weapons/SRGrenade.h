#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "SRTypes.h"
#include "SRGrenade.generated.h"

class UProjectileMovementComponent;
class USphereComponent;
class UStaticMeshComponent;

/**
 * Frag, flashbang and smoke grenade in one actor.
 * Fuse starts when thrown, so cooking a grenade shortens it.
 */
UCLASS()
class AETHERWAKEEMPIRES_API ASRGrenade : public AActor
{
	GENERATED_BODY()

public:
	ASRGrenade();

	virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;

	/** Server only: set kind and fuse, then start the fuse timer. */
	void InitGrenade(ESRGrenadeType InType, float FuseSeconds, AController* InInstigatorController);

	void LaunchGrenade(const FVector& Velocity);

protected:
	void Explode();
	void ExplodeFrag();
	void ExplodeFlash();
	void ExplodeSmoke();

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Grenade")
	TObjectPtr<USphereComponent> CollisionComponent;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Grenade")
	TObjectPtr<UStaticMeshComponent> GrenadeMesh;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Grenade")
	TObjectPtr<UProjectileMovementComponent> Projectile;

	UPROPERTY(Replicated, BlueprintReadOnly, Category = "Grenade")
	ESRGrenadeType Type = ESRGrenadeType::Frag;

	TWeakObjectPtr<AController> GrenadeInstigatorController;
	FTimerHandle FuseTimer;
};
