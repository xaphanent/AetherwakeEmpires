#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "SRProjectile.generated.h"

class AController;
class ASRWeaponBase;
class UProjectileMovementComponent;
class USphereComponent;
class UStaticMeshComponent;

DECLARE_MULTICAST_DELEGATE_ThreeParams(FOnSRProjectileHit, ASRProjectile*, AActor*, const FVector&);

/**
 * A bolt fired by a projectile weapon. It flies straight, applies the weapon's damage
 * on the first blocker, and asks the weapon for the same impact spark the rifle uses.
 */
UCLASS()
class AETHERWAKEEMPIRES_API ASRProjectile : public AActor
{
	GENERATED_BODY()

public:
	ASRProjectile();

	virtual void BeginPlay() override;

	/** Server only. Call right after spawn. */
	void InitProjectile(const FVector& Direction, float InSpeed, float InDamage, float InRange,
		ASRWeaponBase* InWeapon, AController* InInstigatorController, APawn* InShooter);

	/** Real launch speed given to the projectile movement. */
	float GetBoltSpeed() const;

	/** Broadcast on a real blocking hit, before the bolt is destroyed. */
	FOnSRProjectileHit OnProjectileHit;

protected:
	/** Bolt colour and size. The plasma bolt overrides both. */
	virtual FLinearColor GetBoltColor() const;
	virtual float GetBoltScale() const;

	UFUNCTION()
	void OnHit(UPrimitiveComponent* HitComponent, AActor* OtherActor, UPrimitiveComponent* OtherComp,
		FVector NormalImpulse, const FHitResult& Hit);

	UPROPERTY(VisibleAnywhere, Category = "Projectile")
	TObjectPtr<USphereComponent> Collision;

	UPROPERTY(VisibleAnywhere, Category = "Projectile")
	TObjectPtr<UStaticMeshComponent> ProjectileMesh;

	UPROPERTY(VisibleAnywhere, Category = "Projectile")
	TObjectPtr<UProjectileMovementComponent> Movement;

	UPROPERTY(Transient)
	TObjectPtr<ASRWeaponBase> Weapon;

	TWeakObjectPtr<AController> InstigatorController;

	float Damage = 0.0f;
	/** Launch speed set by InitProjectile, so a read before movement starts still reports it. */
	float LaunchSpeed = 0.0f;
	bool bHitHandled = false;
};
