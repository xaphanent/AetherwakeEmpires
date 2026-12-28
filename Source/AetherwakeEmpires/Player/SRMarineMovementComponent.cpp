#include "Player/SRMarineMovementComponent.h"
#include "Player/SRMarineCharacter.h"
#include "Cover/SRCoverComponent.h"
#include "SRTunables.h"

namespace
{
	ASRMarineCharacter* GetMarine(const UCharacterMovementComponent* Move)
	{
		return Move ? Cast<ASRMarineCharacter>(Move->GetCharacterOwner()) : nullptr;
	}

	/** Quiet time long enough for a 250 ms link to drain old corrections in both directions. */
	constexpr float CoverExitQuietSeconds = 1.0f;
}

void USRMarineMovementComponent::TickComponent(float DeltaTime, enum ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction)
{
	Super::TickComponent(DeltaTime, TickType, ThisTickFunction);

	ASRMarineCharacter* Marine = GetMarine(this);
	if (!Marine)
	{
		return;
	}

	if (bCoverExitHoldActive && GetWorld()
		&& GetWorld()->GetTimeSeconds() - CoverExitHoldQuietStart >= CoverExitQuietSeconds)
	{
		EndCoverExitCorrectionHold();
	}

	if (GetOwnerRole() == ROLE_Authority && CharacterOwner->GetRemoteRole() == ROLE_AutonomousProxy
		&& Marine->IsSliding() && UpdatedComponent && MovementMode == MOVE_Walking)
	{
		// A remote client pawn normally moves only when its ServerMove packets arrive. During a
		// slide the server runs the same movement tick itself, so packet timing does not change
		// the slide path or its duration.
		ControlledCharacterMove(FVector::ZeroVector, DeltaTime);
	}

	if (Marine->IsSliding() && (GetOwnerRole() == ROLE_Authority || CharacterOwner->IsLocallyControlled()))
	{
		Marine->NotifySlideMoved();
	}

}

void USRMarineMovementComponent::CalcVelocity(float DeltaTime, float Friction, bool bFluid, float BrakingDeceleration)
{
	ASRMarineCharacter* Marine = GetMarine(this);
	if (Marine && Marine->IsSliding() && !Marine->GetSlideDirection().IsNearlyZero())
	{
		// Move along the analytic slide curve from the current position. The client movement
		// component can replay a combined move from an older position, so the slide progress
		// is read from the pawn's place on the line, not from a per-tick time accumulator.
		const float EffectiveFriction = FMath::Max(0.0f, BrakingFriction) * FMath::Max(0.0f, BrakingFrictionFactor);
		const FVector Direction = Marine->GetSlideDirection();
		const float Along = FVector::DotProduct(CharacterOwner->GetActorLocation() - Marine->GetSlideStartLocation(), Direction);
		const float CurrentTime = Marine->SlideCurveTime(Along, EffectiveFriction);
		const float NextDistance = Marine->SlideCurveDistance(CurrentTime + DeltaTime, EffectiveFriction);
		const float StepDistance = FMath::Max(0.0f, NextDistance - Along);
		Velocity = Direction * StepDistance / FMath::Max(DeltaTime, 1e-4f);
		return;
	}

	Super::CalcVelocity(DeltaTime, Friction, bFluid, BrakingDeceleration);
}

void USRMarineMovementComponent::MoveAutonomous(float ClientTimeStamp, float DeltaTime, uint8 CompressedFlags, const FVector& NewAccel)
{
	// While the server runs its own slide, client moves must not move the copy a second time.
	ASRMarineCharacter* Marine = GetMarine(this);
	if (Marine && Marine->IsSliding() && CharacterOwner->GetLocalRole() == ROLE_Authority)
	{
		return;
	}
	Super::MoveAutonomous(ClientTimeStamp, DeltaTime, CompressedFlags, NewAccel);
}

void USRMarineMovementComponent::BeginCoverExitCorrectionHold()
{
	FNetworkPredictionData_Client_Character* ClientData = GetPredictionData_Client_Character();
	CoverExitHoldMoveTime = ClientData ? ClientData->CurrentTimeStamp : 0.0f;
	CoverExitHoldQuietStart = GetWorld() ? GetWorld()->GetTimeSeconds() : 0.0f;
	bCoverExitHoldActive = true;
	bClientIgnoreMovementCorrections = true;
}

void USRMarineMovementComponent::EndCoverExitCorrectionHold()
{
	if (!bCoverExitHoldActive)
	{
		return;
	}
	ASRMarineCharacter* Marine = GetMarine(this);
	// A move response can arrive during the slide. Keep the hold on until the slide ends.
	if (Marine && Marine->IsSliding())
	{
		return;
	}
	bCoverExitHoldActive = false;
	const USRCoverComponent* Cover = Marine ? Marine->GetCoverComponent() : nullptr;
	if (Marine && !Marine->IsSliding() && (!Cover || Cover->GetCoverState() == ESRCoverState::None))
	{
		bClientIgnoreMovementCorrections = false;
	}
}

void USRMarineMovementComponent::ReleaseSlideCorrectionIgnore()
{
	if (!bCoverExitHoldActive)
	{
		bClientIgnoreMovementCorrections = false;
	}
}

void USRMarineMovementComponent::ClientHandleMoveResponse(const FCharacterMoveResponseDataContainer& MoveResponse)
{
	if (MoveResponse.IsCorrection())
	{
		const FClientAdjustment& Correction = MoveResponse.ClientAdjustment;
		OnClientNetworkCorrection.Broadcast(Correction.TimeStamp, Correction.NewLoc,
			bClientIgnoreMovementCorrections, bCoverExitHoldActive);
	}
	if (bCoverExitHoldActive && MoveResponse.IsCorrection()
		&& MoveResponse.ClientAdjustment.TimeStamp <= CoverExitHoldMoveTime && GetWorld())
	{
		// An old response proves the link is not quiet yet. Wait one more quiet window.
		// A newer response cannot prove old responses will not arrive after it.
		CoverExitHoldQuietStart = GetWorld()->GetTimeSeconds();
	}
	Super::ClientHandleMoveResponse(MoveResponse);
}

void USRMarineMovementComponent::ClientAdjustPosition_Implementation(float TimeStamp, FVector NewLoc, FVector NewVel, FMovementBaseInterfaceData* NewMovementBaseInterfaceData, FName NewBaseBoneName, bool bHasBase, bool bBaseRelativePosition, uint8 ServerMovementMode, TOptional<FRotator> OptionalRotation)
{
	ASRMarineCharacter* Marine = GetMarine(this);
	const bool bCountSlideCorrection = Marine && Marine->IsSliding() && !bClientIgnoreMovementCorrections && !Marine->HasAuthority();
	const FVector Before = bCountSlideCorrection && UpdatedComponent ? UpdatedComponent->GetComponentLocation() : FVector::ZeroVector;
	Super::ClientAdjustPosition_Implementation(TimeStamp, NewLoc, NewVel, NewMovementBaseInterfaceData, NewBaseBoneName, bHasBase, bBaseRelativePosition, ServerMovementMode, OptionalRotation);
	if (bCountSlideCorrection && UpdatedComponent)
	{
		const float Pullback = -FVector::DotProduct(UpdatedComponent->GetComponentLocation() - Before, Marine->GetSlideDirection());
		if (Pullback > 0.05f)
		{
			OnSlidePullback.Broadcast(Pullback);
		}
	}
}

