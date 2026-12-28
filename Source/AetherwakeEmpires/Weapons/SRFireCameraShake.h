#pragma once

#include "CoreMinimal.h"
#include "Shakes/LegacyCameraShake.h"
#include "SRFireCameraShake.generated.h"

/** Short kick played on the owning client for each shot. */
UCLASS()
class AETHERWAKEEMPIRES_API USRFireCameraShake : public ULegacyCameraShake
{
	GENERATED_BODY()

public:
	USRFireCameraShake();
};
