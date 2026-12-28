#pragma once

#include "CoreMinimal.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "SRMarineMovementComponent.generated.h"

/** Movement component that lets the server copy run its own slide through the same tick as the owner. */
UCLASS()
class AETHERWAKEEMPIRES_API USRMarineMovementComponent : public UCharacterMovementComponent
{
	GENERATED_BODY()

public:
	virtual void TickComponent(float DeltaTime, enum ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction) override;
	virtual void CalcVelocity(float DeltaTime, float Friction, bool bFluid, float BrakingDeceleration) override;
	virtual void MoveAutonomous(float ClientTimeStamp, float DeltaTime, uint8 CompressedFlags, const FVector& NewAccel) override;
	virtual void ClientHandleMoveResponse(const FCharacterMoveResponseDataContainer& MoveResponse) override;
	/** Keep movement corrections off after cover exit until a quiet window passes with no old correction. */
	void BeginCoverExitCorrectionHold();
	bool IsCoverExitCorrectionHoldActive() const { return bCoverExitHoldActive; }
	/** Clear the slide's correction hold unless the cover-exit hold is still active. */
	void ReleaseSlideCorrectionIgnore();
	/** Broadcast when a server correction pulls this client back during a slide. */
	DECLARE_MULTICAST_DELEGATE_OneParam(FSRSlidePullbackEvent, float);
	FSRSlidePullbackEvent OnSlidePullback;
	/** Broadcast when a packed move response carries a correction to this client. */
	DECLARE_MULTICAST_DELEGATE_FourParams(FSRClientNetworkCorrectionEvent, float, FVector, bool, bool);
	FSRClientNetworkCorrectionEvent OnClientNetworkCorrection;
	virtual void ClientAdjustPosition_Implementation(float TimeStamp, FVector NewLoc, FVector NewVel, FMovementBaseInterfaceData* NewMovementBaseInterfaceData, FName NewBaseBoneName, bool bHasBase, bool bBaseRelativePosition, uint8 ServerMovementMode, TOptional<FRotator> OptionalRotation = TOptional<FRotator>()) override;

private:
	void EndCoverExitCorrectionHold();
	bool bCoverExitHoldActive = false;
	float CoverExitHoldQuietStart = 0.0f;
	float CoverExitHoldMoveTime = 0.0f;
};
