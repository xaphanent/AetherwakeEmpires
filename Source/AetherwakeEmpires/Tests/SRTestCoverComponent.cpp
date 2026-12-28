#include "Tests/SRTestCoverComponent.h"

#include "GameFramework/Actor.h"
#include "Player/SRMarineCharacter.h"
#include "Tests/SRMarineTestComponent.h"

void USRTestCoverComponent::OnCoverStateChanged(ESRCoverState NewState)
{
	if (!IsOwnerLocallyControlledForTest() || IsAuthoritativeForTest())
	{
		return;
	}
	if (NewState != ESRCoverState::Vaulting && NewState != ESRCoverState::CoverToCover)
	{
		return;
	}
	USRMarineTestComponent* Test = GetOwner() ? GetOwner()->FindComponentByClass<USRMarineTestComponent>() : nullptr;
	if (!Test)
	{
		return;
	}
	if (NewState == ESRCoverState::Vaulting)
	{
		Test->RecordTestLocalVaultStart();
	}
	else
	{
		Test->RecordTestLocalDashStart();
	}
}

void USRTestCoverComponent::InjectStaleCoverState()
{
	// Replication writes the fields first and then calls the rep notify.
	CoverState = ESRCoverState::None;
	CoverType = ESRCoverType::None;
	CurrentCover = nullptr;
	CurrentSlotIndex = INDEX_NONE;
	CoverOffset = 0.0f;
	CoverSurfacePoint = FVector::ZeroVector;
	CoverNormal = FVector::ForwardVector;
	OnRep_CoverState();
}

void USRTestCoverComponent::StopDashAt(const FVector& StopPoint)
{
	if (!IsAuthoritative() || CoverState != ESRCoverState::CoverToCover)
	{
		return;
	}
	bDashBlocked = true;
	DashBlockStop = StopPoint;
	++DashBlockSeq;
	UE_LOG(LogTemp, Warning, TEXT("Cover to cover stopped on the owner's report at %s after %.0f cm."),
		*StopPoint.ToCompactString(), FVector::Dist2D(DashStartLocation, StopPoint));
	if (ASRMarineCharacter* Marine = Cast<ASRMarineCharacter>(GetOwner()))
	{
		Marine->SetActorLocation(StopPoint, false, nullptr, ETeleportType::TeleportPhysics);
	}
	CoverToCoverTarget = nullptr;
	SetCoverState(ESRCoverState::None);
}
