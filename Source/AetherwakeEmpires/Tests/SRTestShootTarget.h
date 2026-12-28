#pragma once

#include "CoreMinimal.h"
#include "Game/SRShootTarget.h"
#include "SRTestShootTarget.generated.h"

/**
 * Target board used by the projectile network test. It adds a test-only minimum
 * health on a hit, so the one-round host shot stays alive and flashes white once.
 */
UCLASS()
class AETHERWAKEEMPIRES_API ASRTestShootTarget : public ASRShootTarget
{
	GENERATED_BODY()

public:
	/** Holds health at this floor on a hit. Zero disables the floor. */
	void SetMinHealthOnHit(float NewFloor) { MinHealthOnHit = FMath::Max(0.0f, NewFloor); }

	virtual float TakeDamage(float DamageAmount, struct FDamageEvent const& DamageEvent, AController* EventInstigator, AActor* DamageCauser) override;

private:
	float MinHealthOnHit = 0.0f;
};
