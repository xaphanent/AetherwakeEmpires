#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "SRTracer.generated.h"

class UStaticMeshComponent;

/** A thin, short-lived line from the muzzle to the impact point. */
UCLASS()
class AETHERWAKEEMPIRES_API ASRTracer : public AActor
{
	GENERATED_BODY()

public:
	ASRTracer();

	void InitTracer(const FVector& Start, const FVector& End);

	FVector GetTracerStart() const { return TracerStart; }

protected:
	FVector TracerStart = FVector::ZeroVector;

	UPROPERTY(VisibleAnywhere, Category = "Tracer")
	TObjectPtr<UStaticMeshComponent> TracerMesh;
};
