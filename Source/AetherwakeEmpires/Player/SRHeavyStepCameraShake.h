#pragma once

#include "CoreMinimal.h"
#include "Shakes/LegacyCameraShake.h"
#include "SRHeavyStepCameraShake.generated.h"

/** Small low-frequency camera thump played on the local client at each Heavy armor footfall. */
UCLASS()
class AETHERWAKEEMPIRES_API USRHeavyStepCameraShake : public ULegacyCameraShake
{
	GENERATED_BODY()

public:
	USRHeavyStepCameraShake();
};
