#pragma once

#include "CoreMinimal.h"
#include "Weapons/SRWeaponBase.h"
#include "SRProjectileWeapon.generated.h"

/**
 * First projectile family. Same base, feedback and tunables as the rifle; the shot
 * spawns a bolt instead of a trace. Damage is higher and the fire rate is slower.
 */
UCLASS()
class AETHERWAKEEMPIRES_API ASRProjectileWeapon : public ASRWeaponBase
{
	GENERATED_BODY()

public:
	ASRProjectileWeapon();
};
