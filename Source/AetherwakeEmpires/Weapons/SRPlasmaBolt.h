#pragma once

#include "CoreMinimal.h"
#include "Weapons/SRProjectile.h"
#include "SRPlasmaBolt.generated.h"

/** Plasma bolt: same flight as the first bolt, but bigger and cyan. */
UCLASS()
class AETHERWAKEEMPIRES_API ASRPlasmaBolt : public ASRProjectile
{
	GENERATED_BODY()

protected:
	virtual FLinearColor GetBoltColor() const override;
	virtual float GetBoltScale() const override;
};
