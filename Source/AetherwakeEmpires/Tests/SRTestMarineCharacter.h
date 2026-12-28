#pragma once

#include "CoreMinimal.h"
#include "Player/SRMarineCharacter.h"
#include "SRTestMarineCharacter.generated.h"

class USRMarineTestComponent;

/**
 * Marine pawn used only by the test harnesses. It owns the test component and
 * carries the slide, weapon and cover injection that the network checks need.
 * The shipped Marine character has no test component or test-only hooks.
 */
UCLASS()
class AETHERWAKEEMPIRES_API ASRTestMarineCharacter : public ASRMarineCharacter
{
	GENERATED_BODY()

public:
	ASRTestMarineCharacter(const FObjectInitializer& ObjectInitializer);

protected:
	virtual UClass* GetDefaultWeaponClass() const override;
	virtual UClass* GetNextWeaponClass(const ASRWeaponBase* Current) const override;
	virtual void StartSlide() override;
	virtual void OnSlideStarted() override;
	virtual void OnSlideEnded(const FVector& ObservedEnd, const FVector& EndTarget, bool bBlockedByWall, float ShortCm, bool bReachedTarget) override;
	virtual void SendSlideStartRequest() override;
	virtual void Server_EnterCover_Implementation(FVector ApproachDirection) override;
	virtual void Server_StartSlide_Implementation(FVector StartLocation, FVector Direction, float Speed, int32 RequestSeq) override;

private:
	USRMarineTestComponent* GetTestComponent() const;

	/** Negative early-stop case: test blocker on the server copy's slide end line. */
	TWeakObjectPtr<AActor> EarlyStopBlocker;

	bool bTestDelayHandled = false;
	bool bTestSkipDelayInjection = false;
	bool bTestRejectedFirstSlideStart = false;
	bool bTestStallApplied = false;
};
