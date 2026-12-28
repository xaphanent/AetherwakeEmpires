#pragma once

#include "CoreMinimal.h"
#include "Subsystems/WorldSubsystem.h"
#include "SRTestSessionSubsystem.generated.h"

/**
 * Test-only world bootstrap. It creates the command-line test harnesses and client observers
 * without any test references in the shipped game mode or player controller.
 */
UCLASS()
class AETHERWAKEEMPIRES_API USRTestSessionSubsystem : public UWorldSubsystem
{
	GENERATED_BODY()

public:
	virtual bool ShouldCreateSubsystem(UObject* Outer) const override;
	virtual void OnWorldBeginPlay(UWorld& InWorld) override;

private:
	void SpawnServerHarness(UWorld& World);
	void ReplaceLocalPawnWithTestPawn(UWorld& World);
	void TrySpawnObservers();

	bool bStarted = false;
	int32 ObserverRetries = 0;
};
