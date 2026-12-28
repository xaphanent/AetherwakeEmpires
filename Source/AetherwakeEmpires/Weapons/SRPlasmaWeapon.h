#pragma once

#include "CoreMinimal.h"
#include "Weapons/SRProjectileWeapon.h"
#include "SRPlasmaWeapon.generated.h"

/**
 * Second projectile family. A slower, heavier bolt that hits harder: fewer rounds,
 * a smaller magazine and a wider gap between shots than the first projectile weapon.
 */
UCLASS()
class AETHERWAKEEMPIRES_API ASRPlasmaWeapon : public ASRProjectileWeapon
{
	GENERATED_BODY()

public:
	ASRPlasmaWeapon();

protected:
	virtual TSubclassOf<ASRProjectile> GetProjectileClass() const override;
	virtual float GetProjectileSpeed() const override;
};
