#pragma once

#include "CoreMinimal.h"
#include "Weapons/SRWeaponBase.h"
#include "SRRifle.generated.h"

/**
 * Standard issue rifle. Hitscan, automatic, 30 round magazine.
 * Later weapon families (plasma, explosive, projectile) extend this class.
 */
UCLASS()
class AETHERWAKEEMPIRES_API ASRRifle : public ASRWeaponBase
{
	GENERATED_BODY()

public:
	ASRRifle();
};
