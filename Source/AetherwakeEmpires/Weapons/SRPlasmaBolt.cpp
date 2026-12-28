#include "Weapons/SRPlasmaBolt.h"

FLinearColor ASRPlasmaBolt::GetBoltColor() const
{
	return FLinearColor(0.2f, 0.8f, 1.0f);
}

float ASRPlasmaBolt::GetBoltScale() const
{
	return 0.24f;
}
