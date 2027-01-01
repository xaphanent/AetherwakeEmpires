#include "Cover/SRCoverComponent.h"

#include "Animation/AnimMontage.h"
#include "Animation/AnimSequence.h"
#include "Animation/AnimationAsset.h"
#include "Components/CapsuleComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/SkeletalMesh.h"
#include "Animation/Skeleton.h"
#include "Cover/SRCoverActor.h"
#include "Engine/OverlapResult.h"
#include "Engine/World.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/Pawn.h"
#include "Net/UnrealNetwork.h"
#include "Player/SRMarineCharacter.h"
#include "Player/SRMarineMovementComponent.h"
#include "SRTunables.h"
#include "Weapons/SRWeaponBase.h"
#include "AetherwakeEmpires.h"

namespace
{
	// Sample the pelvis root bone of the vault sequence directly. The compressed track
	// map in the imported AS_Vault is not root-first, so the engine helper that assumes
	// track 0 is the root returns the reference pose. GetBoneTransform reads the root
	// track through the codec and works in editor and cooked builds.
	bool ExtractVaultRootDelta(const UAnimSequence* Sequence, double StartTime, double EndTime, FTransform& OutDelta)
	{
		if (!Sequence || !Sequence->GetSkeleton() || Sequence->GetSkeleton()->GetReferenceSkeleton().GetNum() <= 0)
		{
			return false;
		}
		const double SequenceLength = FMath::Max(static_cast<double>(Sequence->GetPlayLength()), 0.01);
		const FAnimExtractContext StartContext(FMath::Clamp(StartTime, 0.0, SequenceLength), false);
		const FAnimExtractContext EndContext(FMath::Clamp(EndTime, 0.0, SequenceLength), false);
		FTransform StartLocal = FTransform::Identity;
		FTransform EndLocal = FTransform::Identity;
		Sequence->GetBoneTransform(StartLocal, FSkeletonPoseBoneIndex(0), StartContext, false);
		Sequence->GetBoneTransform(EndLocal, FSkeletonPoseBoneIndex(0), EndContext, false);
		// The root bone has no parent, so its translations are already in component
		// space. Keep the plain translation delta; GetRelativeTransform would rotate it
		// by the pelvis start rotation.
		const FQuat DeltaRotation = EndLocal.GetRotation() * StartLocal.GetRotation().Inverse();
		const FVector DeltaTranslation = EndLocal.GetTranslation() - StartLocal.GetTranslation();
		const FVector DeltaScale = EndLocal.GetScale3D() / StartLocal.GetScale3D();
		OutDelta = FTransform(DeltaRotation, DeltaTranslation, DeltaScale);
		return !DeltaTranslation.IsNearlyZero(1.0);
	}
}

USRCoverComponent::USRCoverComponent()
{
	PrimaryComponentTick.bCanEverTick = true;
	PrimaryComponentTick.TickGroup = TG_PostPhysics;
	SetIsReplicatedByDefault(true);
}

void USRCoverComponent::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	DetachFromCover(true);
	Super::EndPlay(EndPlayReason);
}

void USRCoverComponent::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);
	DOREPLIFETIME(USRCoverComponent, CoverState);
	DOREPLIFETIME(USRCoverComponent, CoverType);
	DOREPLIFETIME(USRCoverComponent, CurrentCover);
	DOREPLIFETIME(USRCoverComponent, CurrentSlotIndex);
	// The owner predicts its own slide, so the server must not push its offset back.
	DOREPLIFETIME_CONDITION(USRCoverComponent, CoverOffset, COND_SkipOwner);
	DOREPLIFETIME(USRCoverComponent, LeanAmount);
	DOREPLIFETIME(USRCoverComponent, CoverSurfacePoint);
	DOREPLIFETIME(USRCoverComponent, CoverNormal);
	// Only the owning client uses the stop point and its counter, to end its own dash there.
	DOREPLIFETIME_CONDITION(USRCoverComponent, DashBlockStop, COND_OwnerOnly);
	DOREPLIFETIME_CONDITION(USRCoverComponent, DashBlockSeq, COND_OwnerOnly);
}

ASRMarineCharacter* USRCoverComponent::GetMarine() const
{
	return Cast<ASRMarineCharacter>(GetOwner());
}

UCharacterMovementComponent* USRCoverComponent::GetMove() const
{
	const ASRMarineCharacter* Marine = GetMarine();
	return Marine ? Marine->GetCharacterMovement() : nullptr;
}

void USRCoverComponent::ClearClientIgnoreMovementCorrections()
{
	const ASRMarineCharacter* Marine = GetMarine();
	if (!Marine)
	{
		return;
	}
	if (UCharacterMovementComponent* Move = GetMove())
	{
		if (const USRMarineMovementComponent* MarineMove = Cast<USRMarineMovementComponent>(Move))
		{
			if (MarineMove->IsCoverExitCorrectionHoldActive())
			{
				return;
			}
		}
		// A stale cover state from before the exit must not release the slide's own guard.
		if (Marine->IsSliding())
		{
			return;
		}
		Move->bClientIgnoreMovementCorrections = false;
	}
}

bool USRCoverComponent::IsOwnerLocallyControlled() const
{
	const APawn* Pawn = Cast<APawn>(GetOwner());
	return Pawn && Pawn->IsLocallyControlled();
}

bool USRCoverComponent::IsAuthoritative() const
{
	const AActor* OwnerActor = GetOwner();
	return OwnerActor && OwnerActor->HasAuthority();
}

void USRCoverComponent::OnCoverStateChanged(ESRCoverState NewState)
{
}

void USRCoverComponent::SetCoverState(ESRCoverState NewState)
{
	const bool bChanged = CoverState != NewState || LocalCoverState != NewState;
	CoverState = NewState;
	LocalCoverState = NewState;
	if (bChanged)
	{
		OnCoverStateChanged(NewState);
	}
}

void USRCoverComponent::TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction)
{
	Super::TickComponent(DeltaTime, TickType, ThisTickFunction);

	UpdateLean(DeltaTime);

	const bool bAuthoritative = IsAuthoritative();
	const bool bOwnerLocal = IsOwnerLocallyControlled();

	// A simulated proxy must not drive the body. The server does. The owner also runs its
	// own slide and vault arc, so that player sees them without a round trip.
	if (!bAuthoritative && !bOwnerLocal)
	{
		MoveAxis = 0.0f;
		return;
	}

	if (CoverState == ESRCoverState::Vaulting)
	{
		// Only run the arc where the start and target points exist. On the owner they are
		// set by its own TryVault; without them the arc would aim at the world origin.
		if (bAuthoritative || bHasLocalVault)
		{
			UpdateVaultMove(DeltaTime);
		}
		return;
	}

	if (CoverState == ESRCoverState::CoverToCover)
	{
		// The owner runs its own dash, so the acting player moves and arrives without a
		// round trip. The server still runs the same dash for every other player.
		if (bAuthoritative || bOwnerLocal)
		{
			UpdateCoverToCover(DeltaTime);
		}
		return;
	}

	if (IsInCover())
	{
		UpdateCoverMovement(DeltaTime);
	}
}

void USRCoverComponent::OnRep_CoverState()
{
	const bool bOwnerLocal = IsOwnerLocallyControlled() && !IsAuthoritative();

	// The owner predicts cover entry, exit, vault and dash. A replicated state that is older
	// than the local prediction must not overwrite it: a late InCover would pull the pawn
	// back to the old slot, during a sprint, slide, vault or dash.
	if (bOwnerLocal)
	{
					// A late replicated state from before the dash must not restore walking movement
			// while the predicted scripted dash is running.
		if (LocalCoverState == ESRCoverState::CoverToCover)
		{
			// Property replication writes CoverState before this callback. Put the predicted
			// state back, or an older server state can freeze or jump the local dash line.
			CoverState = LocalCoverState;
			return;
		}
		if (CoverState == ESRCoverState::None)
		{
			if (LocalCoverState == ESRCoverState::InCover && bAwaitingEnterResult)
			{
				// A replicated None from before the server accepted the predicted snap is
				// older than the local prediction. Restore the full prediction until the
				// server's enter result confirms or cancels it.
				CoverState = LocalCoverState;
				CurrentCover = PredictedEnterCover;
				CurrentSlotIndex = PredictedEnterSlot;
				CoverType = PredictedEnterType;
				CoverSurfacePoint = PredictedEnterSurfacePoint;
				CoverNormal = PredictedEnterNormal;
				CoverOffset = PredictedEnterOffset;
				return;
			}
			LocalCoverState = ESRCoverState::None;
			if (UCharacterMovementComponent* Move = GetMove())
			{
				// Leaving cover ends any local scripted dash, so stop ignoring corrections.
				ClearClientIgnoreMovementCorrections();
				if (Move->MovementMode == MOVE_None)
				{
					Move->SetMovementMode(MOVE_Walking);
				}
			}
			return;
		}

		if (CoverState != LocalCoverState)
		{
			CoverState = LocalCoverState;
			if (LocalCoverState != ESRCoverState::InCover)
			{
				CurrentCover = nullptr;
				CurrentSlotIndex = INDEX_NONE;
				CoverType = ESRCoverType::None;
			}
			if (CoverState == ESRCoverState::None)
			{
				if (UCharacterMovementComponent* Move = GetMove())
				{
					if (Move->MovementMode == MOVE_None)
					{
						Move->SetMovementMode(MOVE_Walking);
					}
				}
			}
			return;
		}

		LocalCoverState = CoverState;
	}
	else if (CoverState == ESRCoverState::None)
	{
		// A remote copy only needs movement restored when the state returns to None,
		// because snap disabled it.
		if (UCharacterMovementComponent* Move = GetMove())
		{
			if (Move->MovementMode == MOVE_None)
			{
				Move->SetMovementMode(MOVE_Walking);
			}
		}
		return;
	}

	if (CoverState == ESRCoverState::InCover)
	{
		AlignOffsetToServerSlot();
	}
}

void USRCoverComponent::OnRep_CurrentSlotIndex()
{
	// The slot also changes while the owner slides; the predicted offset must win then.
	// Aligning only after the owner's own dash arrival avoids a jump at the slide stop.
	if (!IsInCover() || !IsOwnerLocallyControlled())
	{
		return;
	}

	// The server's accepted slot has arrived, so this cover is confirmed.
	bServerConfirmedCover = true;

	if (!bAwaitingDashSlot)
	{
		return;
	}

	AlignOffsetToServerSlot();
	bAwaitingDashSlot = false;
}

void USRCoverComponent::OnRep_DashBlock()
{
	if (IsAuthoritative() || !IsOwnerLocallyControlled() || DashBlockSeq == AppliedDashBlockSeq
		|| DashBlockStop.IsNearlyZero())
	{
		return;
	}
	AppliedDashBlockSeq = DashBlockSeq;

	ASRMarineCharacter* Marine = GetMarine();
	if (!Marine)
	{
		return;
	}

	if (Marine->IsSliding())
	{
		// A late dash result must not move a slide that has already started.
		return;
	}

	// This copy could not see the blocker, so it was still dashing or had already reached the
	// cover. End it on the server's stop point, so both copies agree on where the dash ended.
	Marine->SetActorLocation(DashBlockStop, false, nullptr, ETeleportType::TeleportPhysics);
	DetachFromCover(true);
	UE_LOG(LogAetherwakeEmpires, Warning,
		TEXT("Cover to cover blocked on the server: local copy stopped at %s after %.0f cm."),
		*DashBlockStop.ToCompactString(), FVector::Dist2D(DashStartLocation, DashBlockStop));
}

void USRCoverComponent::AlignOffsetToServerSlot()
{
	if (!IsOwnerLocallyControlled() || !CurrentCover || CurrentSlotIndex == INDEX_NONE)
	{
		return;
	}

	const FSRCoverSlot Slot = CurrentCover->GetSlot(CurrentSlotIndex);
	CoverOffset = FVector::DotProduct(Slot.WorldLocation - CurrentCover->GetCoverOrigin(), CurrentCover->GetCoverRight());
}

ASRCoverActor* USRCoverComponent::ScanForCover(const FVector& ApproachDirection, int32& OutSlotIndex) const
{
	OutSlotIndex = INDEX_NONE;

	const ASRMarineCharacter* Marine = GetMarine();
	UWorld* World = GetWorld();
	if (!Marine || !World)
	{
		return nullptr;
	}

	const USRTunables& Settings = USRTunables::Get();
	const FVector Approach = ApproachDirection.GetSafeNormal();
	const FVector Origin = Marine->GetActorLocation();
	const FVector ProbeStart = Origin + FVector(0.0f, 0.0f, Settings.CoverProbeHeight);

	FCollisionQueryParams Params(SCENE_QUERY_STAT(SRCoverProbe), false, Marine);

	// 1) Direct hit in front of the Marine.
	FHitResult Hit;
	if (World->LineTraceSingleByChannel(Hit, ProbeStart, ProbeStart + Approach * Settings.CoverProbeDistance, ECC_Visibility, Params))
	{
		if (ASRCoverActor* Cover = Cast<ASRCoverActor>(Hit.GetActor()))
		{
			if (FSRCoverMath::IsApproachValid(Cover->GetCoverNormal(), Approach, Settings.CoverMaxApproachAngle))
			{
				const FVector Candidate = Hit.ImpactPoint;
				const int32 SlotIndex = Cover->FindNearestFreeSlot(Candidate);
				if (SlotIndex != INDEX_NONE)
				{
					OutSlotIndex = SlotIndex;
					return Cover;
				}
			}
		}
	}

	// 2) Sweep the area: the Marine may be slightly off the face, or the face is at an angle.
	TArray<FOverlapResult> Overlaps;
	const FCollisionShape Shape = FCollisionShape::MakeSphere(Settings.CoverSearchRadius);
	if (World->OverlapMultiByChannel(Overlaps, Origin, FQuat::Identity, ECC_Visibility, Shape, Params))
	{
		ASRCoverActor* BestCover = nullptr;
		int32 BestSlot = INDEX_NONE;
		float BestScore = TNumericLimits<float>::Max();

		for (const FOverlapResult& Overlap : Overlaps)
		{
			ASRCoverActor* Cover = Cast<ASRCoverActor>(Overlap.GetActor());
			if (!Cover || Cover->GetCoverType() == ESRCoverType::None)
			{
				continue;
			}
			if (!FSRCoverMath::IsApproachValid(Cover->GetCoverNormal(), Approach, Settings.CoverMaxApproachAngle))
			{
				continue;
			}

			const int32 SlotIndex = Cover->FindNearestFreeSlot(Origin);
			if (SlotIndex == INDEX_NONE)
			{
				continue;
			}

			const FSRCoverSlot Slot = Cover->GetSlot(SlotIndex);
			const float Score = FVector::DistSquared2D(Slot.WorldLocation, Origin);
			if (Score < BestScore)
			{
				BestScore = Score;
				BestCover = Cover;
				BestSlot = SlotIndex;
			}
		}

		if (BestCover)
		{
			OutSlotIndex = BestSlot;
			return BestCover;
		}
	}

	return nullptr;
}

bool USRCoverComponent::TryEnterCover(const FVector& ApproachDirection)
{
	// Any other state (vaulting, dashing, sliding) owns the body. Entering cover then would
	// stop that move or pull it to the cover slot.
	const ASRMarineCharacter* Marine = GetMarine();
	if (!Marine || Marine->IsSliding() || CoverState != ESRCoverState::None)
	{
		return false;
	}

	int32 SlotIndex = INDEX_NONE;
	ASRCoverActor* Cover = ScanForCover(ApproachDirection, SlotIndex);
	if (!Cover || SlotIndex == INDEX_NONE)
	{
		return false;
	}

	SnapToCover(Cover, SlotIndex);
	return true;
}

void USRCoverComponent::SnapToCover(ASRCoverActor* CoverActor, int32 SlotIndex)
{
	ASRMarineCharacter* Marine = GetMarine();
	UCharacterMovementComponent* Move = GetMove();
	if (!Marine || !Move || !CoverActor)
	{
		return;
	}

	// Take the slot before any state is written. If a co-op partner took it first, the
	// Marine must stay where it is and keep no cover reference at all.
	if (IsAuthoritative() && !CoverActor->ReserveSlot(Marine, SlotIndex))
	{
		UE_LOG(LogAetherwakeEmpires, Log, TEXT("%s cannot take slot %d on %s, it is taken."),
			*Marine->GetName(), SlotIndex, *CoverActor->GetActorNameOrLabel());
		return;
	}

	const FSRCoverSlot Slot = CoverActor->GetSlot(SlotIndex);
	CurrentCover = CoverActor;
	CurrentSlotIndex = SlotIndex;
	CoverType = CoverActor->GetCoverType();
	CoverSurfacePoint = Slot.WorldLocation;
	CoverNormal = Slot.WorldNormal;
	CoverOffset = FVector::DotProduct(Slot.WorldLocation - CoverActor->GetCoverOrigin(), CoverActor->GetCoverRight());
	LeanInput = 0.0f;
	LeanAmount = 0.0f;
	if (!IsAuthoritative() && IsOwnerLocallyControlled() && !bServerConfirmedCover)
	{
		bAwaitingEnterResult = true;
		PredictedEnterCover = CoverActor;
		PredictedEnterSlot = SlotIndex;
		PredictedEnterType = CoverType;
		PredictedEnterSurfacePoint = CoverSurfacePoint;
		PredictedEnterNormal = CoverNormal;
		PredictedEnterOffset = CoverOffset;
	}

	Move->StopMovementImmediately();
	Move->DisableMovement();
	if (!IsAuthoritative() && IsOwnerLocallyControlled())
	{
		// A correction sent before the server accepted this snap would pull the predicted
		// cover pose away. Keep corrections off while the cover state owns the body.
		Move->bClientIgnoreMovementCorrections = true;
	}
	SetCoverState(ESRCoverState::InCover);
	ApplyCoverPlacement();

	// Low cover and tall walls the raised hold cannot clear use the low-ready crouch. Medium
	// cover within the raised limit stands the Marine up and holds the weapon over the rim,
	// but high cover blocks fire without a lean. The pistol is too short for the raised hold,
	// so it keeps the low-ready crouch at every cover and stays below the rim.
	const ASRWeaponBase* HeldWeapon = Marine->GetEquippedWeapon();
	const bool bPistolHold = HeldWeapon && HeldWeapon->GetStats().WeaponFamily == ESRWeaponFamily::Pistol;
	const bool bLowReadyCover = UsesLowReadyStance(CoverActor) || bPistolHold;
	const bool bRaisedCover = !bPistolHold && UsesRaisedStandingStance(CoverActor);
	Marine->SetCoverCrouch(bLowReadyCover);
	Marine->SetCoverStanding(bRaisedCover);

	UE_LOG(LogAetherwakeEmpires, Log, TEXT("%s snapped to cover %s slot %d (%s, %s)"), *Marine->GetName(), *CoverActor->GetName(), SlotIndex,
		CoverType == ESRCoverType::Low ? TEXT("low") : TEXT("high"), bRaisedCover ? TEXT("raised standing hold") : TEXT("low ready stance"));
}

bool USRCoverComponent::UsesLowReadyStance(const ASRCoverActor* Cover) const
{
	if (!Cover)
	{
		return false;
	}
	const USRTunables& Settings = USRTunables::Get();
	return FSRCoverMath::UsesLowReadyCover(Cover->CoverHeight, Settings.LowCoverMaxHeight, Settings.TallCoverAimMaxHeight);
}

bool USRCoverComponent::UsesRaisedStandingStance(const ASRCoverActor* Cover) const
{
	if (!Cover)
	{
		return false;
	}
	const USRTunables& Settings = USRTunables::Get();
	return FSRCoverMath::UsesRaisedStandingCover(Cover->CoverHeight, Settings.LowCoverMaxHeight, Settings.TallCoverAimMaxHeight);
}

float USRCoverComponent::GetCoverStandGap(const ASRCoverActor* Cover) const
{
	const USRTunables& Settings = USRTunables::Get();
	if (!Cover)
	{
		return Settings.CoverSnapOffset;
	}
	return FSRCoverMath::StandGap(Cover->CoverHeight, Settings.LowCoverMaxHeight,
		Settings.CoverSnapOffset, Settings.TallCoverStandBack);
}

void USRCoverComponent::ApplyCoverPlacement()
{
	ASRMarineCharacter* Marine = GetMarine();
	UCharacterMovementComponent* Move = GetMove();
	if (!Marine || !Move || !CurrentCover)
	{
		return;
	}

	const float Radius = Marine->GetCapsuleComponent()->GetScaledCapsuleRadius();
	const USRTunables& Settings = USRTunables::Get();
	const FVector Right = CurrentCover->GetCoverRight();

	// Continuous position along the face, stored in CoverOffset.
	const FVector Surface = CurrentCover->GetCoverOrigin() + Right * CoverOffset;
	// A wall needs the Marine further back so the low-ready weapon stays behind the face.
	const FVector Target = FSRCoverMath::SnapLocation(
		FVector(Surface.X, Surface.Y, CoverSurfacePoint.Z),
		CoverNormal,
		CurrentCover->CoverDepth * 0.5f,
		Radius,
		GetCoverStandGap(CurrentCover));

	if (IsPathBlocked(Target))
	{
		// A co-op partner or a prop sits in the stand spot. Keep the state and log it.
		UE_LOG(LogAetherwakeEmpires, Warning, TEXT("Cover placement blocked at %s, Marine at %s (%s)."),
			*Target.ToCompactString(), *Marine->GetActorLocation().ToCompactString(), *Marine->GetName());
		return;
	}

	// The stand spot is clear, so move without a sweep: the capsule rests exactly on the
	// floor, and a sweep from there reports the floor itself as a blocker.
	Marine->SetActorLocation(Target, false);
	Marine->SetActorRotation(FRotator(0.0f, FSRCoverMath::FacingRotation(CoverNormal).Yaw, 0.0f));
}

void USRCoverComponent::UpdateCoverMovement(float DeltaSeconds)
{
	ASRMarineCharacter* Marine = GetMarine();
	if (!Marine || !CurrentCover || Marine->IsSliding())
	{
		return;
	}

	const USRTunables& Settings = USRTunables::Get();
	const float Radius = Marine->GetCapsuleComponent()->GetScaledCapsuleRadius();
	const float MaxOffset = FMath::Max(0.0f, CurrentCover->CoverHalfWidth - Radius * 0.5f);

	// The slide speed ramps toward the key direction, so it eases in and, more important,
	// eases out when the key is released. A hard stop reads as a snap.
	{
		const float SpeedScale = Marine->GetArmorSpeedScale();
		const float TargetSpeed = MoveAxis * Settings.CoverSlideSpeed * SpeedScale;
		const float Step = Settings.CoverSlideAccel * DeltaSeconds;
		if (SlideVelocity < TargetSpeed)
		{
			SlideVelocity = FMath::Min(TargetSpeed, SlideVelocity + Step);
		}
		else
		{
			SlideVelocity = FMath::Max(TargetSpeed, SlideVelocity - Step);
		}

		// Ease out toward the end of the cover: cap the speed at what the slide acceleration can
		// still stop over the room left (v = sqrt(2 * a * d)), so the pawn glides to a stop
		// instead of hitting the edge clamp at full speed.
		const float RoomAhead = SlideVelocity >= 0.0f ? MaxOffset - CoverOffset : CoverOffset + MaxOffset;
		const float EdgeSpeed = FMath::Sqrt(FMath::Max(0.0f, 2.0f * Settings.CoverSlideAccel * FMath::Max(RoomAhead, 0.0f)));
		if (FMath::Abs(SlideVelocity) > EdgeSpeed)
		{
			SlideVelocity = FMath::Sign(SlideVelocity) * EdgeSpeed;
		}

		CoverOffset = FMath::Clamp(CoverOffset + SlideVelocity * DeltaSeconds, -MaxOffset, MaxOffset);
		// At the end of the cover the pawn cannot move on, so stop the outward speed only.
		// An inward input from the edge must keep building speed so the Marine can move back.
		if ((SlideVelocity > 0.0f && FMath::IsNearlyEqual(CoverOffset, MaxOffset, 0.5f))
			|| (SlideVelocity < 0.0f && FMath::IsNearlyEqual(CoverOffset, -MaxOffset, 0.5f)))
		{
			SlideVelocity = 0.0f;
		}
	}

	// Keep slot occupancy honest while sliding so co-op partners take free slots only.
	// MoveReservation drops the old slot, so a long slide cannot reserve several slots.
	if (IsAuthoritative())
	{
		const FVector Surface = CurrentCover->GetCoverOrigin() + CurrentCover->GetCoverRight() * CoverOffset;
		const int32 NearestSlot = CurrentCover->FindNearestSlot(Surface);
		if (NearestSlot != INDEX_NONE && NearestSlot != CurrentSlotIndex)
		{
			if (CurrentCover->MoveReservation(Marine, NearestSlot))
			{
				CurrentSlotIndex = NearestSlot;
			}
		}
	}

	ApplyCoverPlacement();
}

void USRCoverComponent::UpdateLean(float DeltaSeconds)
{
	const float TargetLean = IsInCover() ? FMath::Clamp(LeanInput, -1.0f, 1.0f) : 0.0f;
	LeanAmount = FMath::FInterpTo(LeanAmount, TargetLean, DeltaSeconds, USRTunables::Get().LeanSpeed);
}

void USRCoverComponent::UpdateCoverToCover(float DeltaSeconds)
{
	ASRMarineCharacter* Marine = GetMarine();
	UCharacterMovementComponent* Move = GetMove();
	if (!Marine || !Move)
	{
		SetCoverState(ESRCoverState::None);
		return;
	}

	CoverToCoverElapsed += DeltaSeconds;
	if (!CoverToCoverTarget)
	{
		SetCoverState(ESRCoverState::None);
		return;
	}

	if (CoverToCoverElapsed > 2.5f)
	{
		UE_LOG(LogAetherwakeEmpires, Warning, TEXT("Cover to cover gave up after %.2f s, %.0f cm from %s."),
			CoverToCoverElapsed,
			FVector::Dist2D(Marine->GetActorLocation(), CoverToCoverTarget->GetCoverOrigin()),
			*CoverToCoverTarget->GetActorNameOrLabel());
		ClearClientIgnoreMovementCorrections();
		if (Move->MovementMode == MOVE_None)
		{
			Move->SetMovementMode(MOVE_Walking);
		}
		CoverToCoverTarget = nullptr;
		SetCoverState(ESRCoverState::None);
		return;
	}

	// Scripted dash, like the vault. The line and the time are fixed when the dash starts,
	// so a long frame cannot leave the Marine short of the cover. Every machine that runs
	// the dash uses the same line, so the owner and the server copy land in the same place.
	const float Alpha = FMath::Clamp(CoverToCoverElapsed / FMath::Max(0.1f, DashDuration), 0.0f, 1.0f);
	const FVector Desired = FMath::Lerp(DashStartLocation, DashTargetLocation, Alpha);

	// The line was checked before the dash started, but an obstacle can appear later. Sweep the
	// step, so the body cannot pass through it. A blocked sweep leaves the Marine at the contact
	// point already, so there is nothing more to place.
	FHitResult MoveHit;
	const bool bMoved = Marine->SetActorLocation(Desired, true, &MoveHit);
	if (MoveHit.bBlockingHit && FMath::Abs(MoveHit.ImpactNormal.Z) < 0.7f)
	{
		// A wall, crate or body across the line: end the dash where it stopped. Send that point
		// to the owner, so a copy that cannot see the blocker ends at the same place.
		DashBlockStop = Marine->GetActorLocation();
		bDashBlocked = true;
		++DashBlockSeq;
		UE_LOG(LogAetherwakeEmpires, Warning,
			TEXT("Cover to cover stopped after %.0f cm: %s blocks the path at %s."),
			FVector::Dist2D(DashStartLocation, Marine->GetActorLocation()),
			MoveHit.GetActor() ? *MoveHit.GetActor()->GetName() : TEXT("something"),
			*Marine->GetActorLocation().ToCompactString());
		CoverToCoverTarget = nullptr;
		SetCoverState(ESRCoverState::None);
		ClearClientIgnoreMovementCorrections();
		if (Move->MovementMode == MOVE_None)
		{
			Move->SetMovementMode(MOVE_Walking);
		}
					return;
	}
	if (!bMoved)
	{
		// The sweep stopped on a surface that faces mostly up or down, so it is the floor, a
		// ceiling or a gentle slope. The capsule rests on the floor every frame, so keep the
		// fixed line. A steep obstacle is already handled above.
		Marine->SetActorLocation(Desired, false);
	}

	const int32 SlotIndex = CoverToCoverTarget->FindNearestFreeSlot(Marine->GetActorLocation());
	// On the owner keep the slot chosen when the dash started. The server may already have
	// reserved that slot for this pawn, so a free-slot search would skip it and miss arrival.
	const int32 UseSlot = (IsAuthoritative() && SlotIndex != INDEX_NONE) ? SlotIndex : CoverToCoverSlot;
	const FSRCoverSlot Slot = CoverToCoverTarget->GetSlot(UseSlot);
	const float Radius = Marine->GetCapsuleComponent()->GetScaledCapsuleRadius();
	const FVector Destination = FSRCoverMath::SnapLocation(
		Slot.WorldLocation,
		Slot.WorldNormal,
		CoverToCoverTarget->CoverDepth * 0.5f,
		Radius,
		GetCoverStandGap(CoverToCoverTarget));

	FVector ToTarget = Destination - Marine->GetActorLocation();
	ToTarget.Z = 0.0f;

	if (ToTarget.SizeSquared() <= FMath::Square(120.0f))
	{
		if (!IsAuthoritative())
		{
			// The server may pick a different slot; align when its slot reaches this client.
			bAwaitingDashSlot = true;
		}

		ASRCoverActor* ArrivedCover = CoverToCoverTarget;
		CoverToCoverTarget = nullptr;
		SetCoverState(ESRCoverState::None);
		if (ASRCoverActor* Target = ArrivedCover)
		{
			if (UCharacterMovementComponent* Walking = GetMove())
			{
				if (Walking->MovementMode == MOVE_None)
				{
					Walking->SetMovementMode(MOVE_Walking);
				}
			}
			SnapToCover(Target, UseSlot);
		}
		return;
	}

	// The scripted position is the whole move. Movement input would fight it.
}

void USRCoverComponent::MoveAlongCover(float Axis)
{
	if (!FMath::IsNearlyZero(Axis))
	{
		bAwaitingDashSlot = false;
	}

	// CoverOffset is measured along the cover actor's right vector, but the Marine faces
	// the cover, so his right is opposite the cover's right. Input uses player space:
	// +1 is D (right) and -1 is A (left). Invert it for the cover offset direction.
	MoveAxis = FMath::Clamp(-Axis, -1.0f, 1.0f);
}

void USRCoverComponent::SetLeanInput(float Value)
{
	LeanInput = FMath::Clamp(Value, -1.0f, 1.0f);
}

void USRCoverComponent::ExitCover()
{
	if (CoverState == ESRCoverState::None)
	{
		return;
	}
	if (!IsAuthoritative() && IsOwnerLocallyControlled())
	{
		if (USRMarineMovementComponent* MarineMove = Cast<USRMarineMovementComponent>(GetMove()))
		{
			MarineMove->BeginCoverExitCorrectionHold();
		}
	}
	DetachFromCover(true);
}

void USRCoverComponent::ClearPendingEnter()
{
	bAwaitingEnterResult = false;
	PredictedEnterCover = nullptr;
	PredictedEnterSlot = INDEX_NONE;
	PredictedEnterType = ESRCoverType::None;
	PredictedEnterSurfacePoint = FVector::ZeroVector;
	PredictedEnterNormal = FVector::ZeroVector;
	PredictedEnterOffset = 0.0f;
}

void USRCoverComponent::ConfirmEnterCover(ASRCoverActor* CoverActor, int32 SlotIndex)
{
	if (!IsOwnerLocallyControlled() || !bAwaitingEnterResult || !CoverActor || SlotIndex == INDEX_NONE)
	{
		return;
	}

	// Only confirm the snap that is still waiting. A later action owns the body.
	if (CoverState != ESRCoverState::InCover)
	{
		ClearPendingEnter();
		return;
	}

	bServerConfirmedCover = true;
	ClearPendingEnter();

	// Always re-place on the server's slot. The replicated cover and slot may already have
	// overwritten the prediction, but the offset still points at the predicted slot.
	// SnapToCover skips the slot reservation on a non-authoritative owner.
	SnapToCover(CoverActor, SlotIndex);
}

void USRCoverComponent::CancelPredictedCover()
{
	if (!IsOwnerLocallyControlled() || !bAwaitingEnterResult)
	{
		return;
	}

	// Only cancel the snap that is still waiting. A late refusal must not end a newer action.
	if (CoverState == ESRCoverState::InCover)
	{
		// The client never held a server slot, so there is nothing to release.
		DetachFromCover(false);
	}
	else
	{
		ClearPendingEnter();
	}
}

void USRCoverComponent::DetachFromCover(bool bReleaseSlot)
{
	ASRMarineCharacter* Marine = GetMarine();

	if (CurrentCover && Marine && bReleaseSlot && IsAuthoritative())
	{
		CurrentCover->ReleaseSlot(Marine);
	}

	CurrentCover = nullptr;
	CurrentSlotIndex = INDEX_NONE;
	CoverToCoverTarget = nullptr;
	bHasLocalVault = false;
	bAwaitingDashSlot = false;
	bServerConfirmedCover = false;
	ClearPendingEnter();
	SetCoverState(ESRCoverState::None);
	CoverType = ESRCoverType::None;
	ClearClientIgnoreMovementCorrections();
	CoverOffset = 0.0f;
	SlideVelocity = 0.0f;
	LeanAmount = 0.0f;
	LeanInput = 0.0f;
	MoveAxis = 0.0f;

	if (Marine)
	{
		Marine->SetCoverCrouch(false);
		Marine->SetCoverStanding(false);
		// A vault turns collision off; never leave it off if the vault is interrupted.
		Marine->SetActorEnableCollision(true);
	}

	if (UCharacterMovementComponent* Move = GetMove())
	{
		if (Move->MovementMode == MOVE_None)
		{
			Move->SetMovementMode(MOVE_Walking);
		}
	}
}

bool USRCoverComponent::TryVault()
{
	ASRMarineCharacter* Marine = GetMarine();
	UCharacterMovementComponent* Move = GetMove();
	UWorld* World = GetWorld();
	if (!Marine || !Move || !World || !CurrentCover || !IsInCover())
	{
		UE_LOG(LogAetherwakeEmpires, Log, TEXT("Vault rejected: the Marine is not in cover."));
		return false;
	}

	const float Limit = Marine->GetVaultHeightLimit();
	if (!FSRCoverMath::IsVaultable(CurrentCover->CoverHeight, Limit))
	{
		UE_LOG(LogAetherwakeEmpires, Log, TEXT("Vault rejected: cover is %.0f cm, this loadout clears %.0f cm."), CurrentCover->CoverHeight, Limit);
		return false;
	}

	// There must be floor on the far side, or the Marine would jump into the station shell.
	const UCapsuleComponent* Capsule = Marine->GetCapsuleComponent();
	const float Radius = Capsule->GetScaledCapsuleRadius();
	const float HalfHeight = Capsule->GetScaledCapsuleHalfHeight();
	const float CoverHeight = CurrentCover->CoverHeight;
	const FVector CoverOrigin = CurrentCover->GetCoverOrigin();
	const FVector CoverFaceNormal = CurrentCover->GetCoverNormal();
	const FVector CoverRight = CurrentCover->GetCoverRight();
	const float CoverDepth = CurrentCover->CoverDepth;
	const float CoverHalfWidth = CurrentCover->CoverHalfWidth;
	const FVector Forward = -CoverFaceNormal;
	const FVector FarFaceCentre = CoverSurfacePoint - CoverFaceNormal * (CoverDepth * 0.5f);
	const FVector FarPoint = FarFaceCentre + Forward * (Radius + USRTunables::Get().CoverSnapOffset);

	FCollisionQueryParams Params(SCENE_QUERY_STAT(SRVaultProbe), false, Marine);
	const FVector GroundProbe(FarPoint.X, FarPoint.Y, Marine->GetActorLocation().Z + 200.0f);

	FHitResult GroundHit;
	if (!World->LineTraceSingleByChannel(GroundHit, GroundProbe, GroundProbe - FVector(0.0f, 0.0f, 500.0f), ECC_Visibility, Params))
	{
		UE_LOG(LogAetherwakeEmpires, Log, TEXT("Vault rejected: no floor on the far side (probe at %s)."), *GroundProbe.ToCompactString());
		return false;
	}

	// Data-driven clearance: cover top plus the capsule half-height plus a margin.
	const float CoverTopZ = CoverOrigin.Z + CoverHeight;
	const float RequiredApexZ = CoverTopZ + HalfHeight + FMath::Max(0.0f, USRTunables::Get().VaultClearance);

	DetachFromCover(true);
	VaultStartLocation = Marine->GetActorLocation();
	VaultTargetLocation = FVector(FarPoint.X, FarPoint.Y, GroundHit.ImpactPoint.Z + HalfHeight + 2.0f);
	VaultElapsed = 0.0f;
	VaultClearanceZ = RequiredApexZ;
	bUsesAnimationVault = false;
	VaultRootAlignment = FQuat::Identity;
	VaultRootScale = 1.0f;
	VaultOverlapStartS = 0.0f;
	VaultOverlapEndS = 1.0f;

	// A rigged Marine with the real AM_Vault montage follows its root motion. The
	// scripted three-phase arc stays only as the fallback when no rigged mesh or no
	// root motion is available.
	USkeletalMeshComponent* CharacterMesh = Marine->GetMesh();
	const USkeletalMesh* SkinnedMesh = CharacterMesh ? CharacterMesh->GetSkeletalMeshAsset() : nullptr;
	const bool bRiggedMesh = Marine->HasSkeletalMarineMesh() && SkinnedMesh && SkinnedMesh->GetSkeleton() != nullptr;
	if (!VaultMontage)
	{
		VaultMontage = LoadObject<UAnimMontage>(nullptr, TEXT("/Game/Animations/AM_Vault.AM_Vault"));
	}
	const float MontageSeconds = (bRiggedMesh && VaultMontage && VaultMontage->GetSkeleton())
		? VaultMontage->GetPlayLength() : 0.0f;
	const bool bHasRealMontage = MontageSeconds > 0.05f;
	VaultMoveDuration = bHasRealMontage
		? MontageSeconds : FMath::Max(0.2f, USRTunables::Get().VaultDuration);
	FString TimingSource;
	if (bHasRealMontage && CharacterMesh)
	{
		const UAnimSequence* SourceSequence = Cast<UAnimSequence>(VaultMontage->GetFirstAnimReference());
		FTransform RootEnd;
		if (SourceSequence && ExtractVaultRootDelta(SourceSequence, 0.0, VaultMoveDuration, RootEnd))
		{
			const FVector RootWorldEnd = CharacterMesh->GetComponentQuat().RotateVector(RootEnd.GetTranslation());
		const FVector TargetDelta = VaultTargetLocation - VaultStartLocation;
		const FVector TargetHorizontal(TargetDelta.X, TargetDelta.Y, 0.0f);
		const FVector RootHorizontal(RootWorldEnd.X, RootWorldEnd.Y, 0.0f);
			if (RootHorizontal.Size() > 5.0f && TargetHorizontal.Size() > 5.0f)
			{
				const float RootYaw = FMath::Atan2(RootHorizontal.Y, RootHorizontal.X);
				const float TargetYaw = FMath::Atan2(TargetHorizontal.Y, TargetHorizontal.X);
				VaultRootAlignment = FQuat(FVector::UpVector, TargetYaw - RootYaw);
				VaultRootScale = TargetHorizontal.Size() / RootHorizontal.Size();

				// Find where the fitted root motion path overlaps the cover footprint. The
				// clearance lift is full across this range and eases out before and after it.
				VaultOverlapStartS = 1.0f;
				VaultOverlapEndS = 0.0f;
				bool bFoundOverlap = false;
				const int32 Steps = 128;
				const float OverlapRadius = Radius + 2.0f;
				for (int32 Index = 0; Index <= Steps; ++Index)
				{
					const float S = static_cast<float>(Index) / static_cast<float>(Steps);
					const FVector PathPoint = VaultStartLocation + SampleVaultRootMotion(S);
					const FVector Local = PathPoint - CoverOrigin;
					const float DepthGap = FMath::Max(FMath::Abs(FVector::DotProduct(Local, CoverFaceNormal)) - CoverDepth * 0.5f, 0.0f);
					const float WidthGap = FMath::Max(FMath::Abs(FVector::DotProduct(Local, CoverRight)) - CoverHalfWidth, 0.0f);
					if (DepthGap * DepthGap + WidthGap * WidthGap <= OverlapRadius * OverlapRadius)
					{
						VaultOverlapStartS = FMath::Min(VaultOverlapStartS, S);
						VaultOverlapEndS = FMath::Max(VaultOverlapEndS, S);
						bFoundOverlap = true;
					}
				}
				if (!bFoundOverlap)
				{
					VaultOverlapStartS = 0.0f;
					VaultOverlapEndS = 1.0f;
				}
				VaultOverlapStartS = FMath::Max(VaultOverlapStartS, 0.02f);
				VaultOverlapEndS = FMath::Min(VaultOverlapEndS, 0.98f);
				if (VaultOverlapEndS <= VaultOverlapStartS)
				{
					VaultOverlapStartS = 0.02f;
					VaultOverlapEndS = 0.98f;
				}
				bUsesAnimationVault = true;
				TimingSource = FString::Printf(TEXT("%s root motion path (fit %.3f, cover %.2f..%.2f)"),
					*VaultMontage->GetName(), VaultRootScale, VaultOverlapStartS, VaultOverlapEndS);
			}
			else
			{
				TimingSource = FString::Printf(TEXT("%s (no root motion, scripted fallback)"), *VaultMontage->GetName());
			}
		}
		else
		{
			TimingSource = FString::Printf(TEXT("%s (no root motion, scripted fallback)"), *VaultMontage->GetName());
		}
	}
	else
	{
		TimingSource = bRiggedMesh ? TEXT("VaultDuration tunable fallback") : TEXT("no rigged mesh, VaultDuration tunable fallback");
	}

	if (!bUsesAnimationVault)
	{
		VaultApexZ = FMath::Max3(RequiredApexZ, static_cast<float>(VaultStartLocation.Z), static_cast<float>(VaultTargetLocation.Z));
		const float RiseDistance = VaultApexZ - VaultStartLocation.Z;
		const float DropDistance = VaultApexZ - VaultTargetLocation.Z;
		const float CrossDistance = FVector::Dist2D(VaultStartLocation, VaultTargetLocation);
		const float TotalPath = FMath::Max(RiseDistance + CrossDistance + DropDistance, KINDA_SMALL_NUMBER);
		VaultRiseEnd = RiseDistance / TotalPath;
		VaultCrossEnd = (RiseDistance + CrossDistance) / TotalPath;
	}

	Marine->SetActorEnableCollision(false);
	Move->StopMovementImmediately();
	Move->DisableMovement();
	bHasLocalVault = true;
	SetCoverState(ESRCoverState::Vaulting);

	if (bRiggedMesh)
	{
		Marine->PlayVaultAnimation(VaultMoveDuration);
		if (IsAuthoritative())
		{
			// A client owner has already predicted and played this vault locally. Tell its
			// copy to skip the reliable multicast echo; other copies still play it.
			const bool bSkipOwnerEcho = !Marine->IsLocallyControlled();
			Marine->Multicast_PlayVaultAnimation(VaultMoveDuration, bSkipOwnerEcho);
		}
	}

	UE_LOG(LogAetherwakeEmpires, Log,
		TEXT("Vaulting over %.0f cm cover: %.2f s from %s; %s, capsule path clears to Z %.1f cm, from %s to %s."),
		CoverHeight, VaultMoveDuration, *TimingSource,
		bUsesAnimationVault ? TEXT("root motion drives the capsule path") : TEXT("scripted capsule path"),
		RequiredApexZ, *VaultStartLocation.ToCompactString(), *VaultTargetLocation.ToCompactString());
	return true;
}

float USRCoverComponent::VaultPathProgress(float U) const
{
	const float T = FMath::Clamp(U, 0.0f, 1.0f);
	const float S1 = T * T * T * (T * (T * 6.0f - 15.0f) + 10.0f);
	return S1 * S1 * S1 * (S1 * (S1 * 6.0f - 15.0f) + 10.0f);
}

FVector USRCoverComponent::SampleVaultRootMotion(float S) const
{
	const ASRMarineCharacter* Marine = GetMarine();
	const USkeletalMeshComponent* CharacterMesh = Marine ? Marine->GetMesh() : nullptr;
	const UAnimSequence* SourceSequence = VaultMontage ? Cast<UAnimSequence>(VaultMontage->GetFirstAnimReference()) : nullptr;
	if (!SourceSequence || !CharacterMesh)
	{
		return FVector::ZeroVector;
	}
	const float SampleTime = FMath::Clamp(S, 0.0f, 1.0f) * FMath::Max(0.05f, VaultMoveDuration);
	FTransform RootMotion;
	if (!ExtractVaultRootDelta(SourceSequence, 0.0, SampleTime, RootMotion))
	{
		return FVector::ZeroVector;
	}
	const FVector WorldDelta = CharacterMesh->GetComponentQuat().RotateVector(RootMotion.GetTranslation());
	return VaultRootAlignment.RotateVector(WorldDelta) * VaultRootScale;
}

float USRCoverComponent::VaultClearanceWeight(float S) const
{
	if (VaultOverlapEndS <= VaultOverlapStartS + KINDA_SMALL_NUMBER)
	{
		return 0.0f;
	}
	if (S < VaultOverlapStartS)
	{
		const float T = FMath::Clamp(S / VaultOverlapStartS, 0.0f, 1.0f);
		return T * T * (3.0f - 2.0f * T);
	}
	if (S > VaultOverlapEndS)
	{
		const float Span = FMath::Max(1.0f - VaultOverlapEndS, KINDA_SMALL_NUMBER);
		const float T = FMath::Clamp((1.0f - S) / Span, 0.0f, 1.0f);
		return T * T * (3.0f - 2.0f * T);
	}
	return 1.0f;
}

void USRCoverComponent::UpdateVaultMove(float DeltaSeconds)
{
	ASRMarineCharacter* Marine = GetMarine();
	if (!Marine)
	{
		SetCoverState(ESRCoverState::None);
		return;
	}

	const float Duration = FMath::Max(0.05f, VaultMoveDuration);
	VaultElapsed += DeltaSeconds;
	const float U = FMath::Clamp(VaultElapsed / Duration, 0.0f, 1.0f);
	FVector DesiredLocation;
	if (bUsesAnimationVault)
	{
		// The real AM_Vault root motion supplies the vault path shape. It is fitted to the
		// cover landing point and eased at both ends so the capsule can rise clear of the
		// cover before it overlaps and drop only after it has left the far side.
		const float S = VaultPathProgress(U);
		DesiredLocation = VaultStartLocation + SampleVaultRootMotion(S);
		const float Weight = VaultClearanceWeight(S);
		if (Weight > 0.0f)
		{
			const float LiftZ = FMath::Max(VaultClearanceZ - static_cast<float>(DesiredLocation.Z), 0.0f) * Weight;
			DesiredLocation.Z += LiftZ;
		}
	}
	else
	{
		// Scripted fallback: three capsule segments (rise, cross, drop) in fixed time.
		const float Alpha = U;
		if (Alpha <= VaultRiseEnd)
		{
			const float LocalAlpha = VaultRiseEnd > KINDA_SMALL_NUMBER ? Alpha / VaultRiseEnd : 1.0f;
			DesiredLocation = FVector(
				VaultStartLocation.X,
				VaultStartLocation.Y,
				FMath::Lerp(VaultStartLocation.Z, VaultApexZ, LocalAlpha));
		}
		else if (Alpha <= VaultCrossEnd)
		{
			const float Span = FMath::Max(VaultCrossEnd - VaultRiseEnd, KINDA_SMALL_NUMBER);
			const float LocalAlpha = (Alpha - VaultRiseEnd) / Span;
			const FVector Horizontal = FMath::Lerp(
				FVector(VaultStartLocation.X, VaultStartLocation.Y, 0.0f),
				FVector(VaultTargetLocation.X, VaultTargetLocation.Y, 0.0f),
				LocalAlpha);
			DesiredLocation = FVector(Horizontal.X, Horizontal.Y, VaultApexZ);
		}
		else
		{
			const float Span = FMath::Max(1.0f - VaultCrossEnd, KINDA_SMALL_NUMBER);
			const float LocalAlpha = (Alpha - VaultCrossEnd) / Span;
			DesiredLocation = FVector(
				VaultTargetLocation.X,
				VaultTargetLocation.Y,
				FMath::Lerp(VaultApexZ, VaultTargetLocation.Z, LocalAlpha));
		}
	}
	Marine->SetActorLocation(DesiredLocation, false);

	if (VaultElapsed >= Duration)
	{
		Marine->SetActorLocation(VaultTargetLocation, false);
		Marine->SetActorEnableCollision(true);

		if (UCharacterMovementComponent* Move = GetMove())
		{
			Move->SetMovementMode(MOVE_Walking);
		}

		bHasLocalVault = false;
		Marine->StopVaultAnimation();
		SetCoverState(ESRCoverState::None);
	}
}

bool USRCoverComponent::TryCoverToCover(const FVector& Direction)
{
	ASRMarineCharacter* Marine = GetMarine();
	UWorld* World = GetWorld();
	if (!Marine || !World)
	{
		return false;
	}
	if (!IsInCover())
	{
		return false;
	}

	const USRTunables& Settings = USRTunables::Get();
	const FVector Dir = Direction.GetSafeNormal();
	if (Dir.IsNearlyZero())
	{
		return false;
	}

	TArray<FOverlapResult> Overlaps;
	FCollisionQueryParams Params(SCENE_QUERY_STAT(SRCoverToCover), false, Marine);
	const FCollisionShape Shape = FCollisionShape::MakeSphere(Settings.CoverToCoverRange * 0.5f);
	const FVector SearchCentre = Marine->GetActorLocation() + Dir * (Settings.CoverToCoverRange * 0.5f);

	ASRCoverActor* BestCover = nullptr;
	int32 BestSlot = INDEX_NONE;
	float BestDistSq = TNumericLimits<float>::Max();
	int32 BadApproachCount = 0;
	int32 NoFreeSlotCount = 0;
	int32 TooCloseCount = 0;

	if (World->OverlapMultiByChannel(Overlaps, SearchCentre, FQuat::Identity, ECC_Visibility, Shape, Params))
	{
		for (const FOverlapResult& Overlap : Overlaps)
		{
			ASRCoverActor* Cover = Cast<ASRCoverActor>(Overlap.GetActor());
			if (!Cover || Cover == CurrentCover || Cover->GetCoverType() == ESRCoverType::None)
			{
				continue;
			}
			if (!FSRCoverMath::IsApproachValid(Cover->GetCoverNormal(), Dir, 55.0f))
			{
				++BadApproachCount;
				continue;
			}

			const int32 SlotIndex = Cover->FindNearestFreeSlot(Marine->GetActorLocation() + Dir * 200.0f);
			if (SlotIndex == INDEX_NONE)
			{
				++NoFreeSlotCount;
				continue;
			}

			const FSRCoverSlot Slot = Cover->GetSlot(SlotIndex);
			const float DistSq = FVector::DistSquared2D(Slot.WorldLocation, Marine->GetActorLocation());
			if (DistSq <= FMath::Square(150.0f))
			{
				++TooCloseCount;
				continue;
			}
			if (DistSq < BestDistSq)
			{
				BestDistSq = DistSq;
				BestCover = Cover;
				BestSlot = SlotIndex;
			}
		}
	}

	if (!BestCover)
	{
		return false;
	}

	// The dash runs in a straight line at walking height. Reject it when a wall, a prop
	// or the Marine's own cover is in the way, instead of dashing into it and stopping.
	const float CapsuleRadius = Marine->GetCapsuleComponent()->GetScaledCapsuleRadius();
	const FSRCoverSlot TargetSlot = BestCover->GetSlot(BestSlot);
	const FVector DashDestination = FSRCoverMath::SnapLocation(
		TargetSlot.WorldLocation,
		TargetSlot.WorldNormal,
		BestCover->CoverDepth * 0.5f,
		CapsuleRadius,
		GetCoverStandGap(BestCover));

	if (IsPathBlocked(DashDestination))
	{
		return false;
	}

	DetachFromCover(true);

	CoverToCoverTarget = BestCover;
	CoverToCoverSlot = BestSlot;
	CoverToCoverElapsed = 0.0f;
	bDashBlocked = false;
	DashStartLocation = Marine->GetActorLocation();
	DashTargetLocation = DashDestination;
	DashDuration = FMath::Clamp(
		FVector::Dist2D(DashStartLocation, DashTargetLocation) / FMath::Max(1.0f, Settings.CoverToCoverSpeed),
		0.3f, 1.5f);
	SetCoverState(ESRCoverState::CoverToCover);

	if (UCharacterMovementComponent* Move = GetMove())
	{
		// The scripted dash owns the transform until it ends. Stop the movement component so
		// its floor sweep, prediction replay or a server correction cannot move the pawn.
		Move->StopMovementImmediately();
		Move->DisableMovement();
		if (!IsAuthoritative() && IsOwnerLocallyControlled())
		{
			Move->bClientIgnoreMovementCorrections = true;
		}
	}

	UE_LOG(LogAetherwakeEmpires, Log, TEXT("Cover to cover dash to %s: %.0f cm in %.2f s."),
		*BestCover->GetActorNameOrLabel(), FVector::Dist2D(DashStartLocation, DashTargetLocation), DashDuration);

	// Arrival is handled in UpdateCoverToCover; snap when close.
	return true;
}

bool USRCoverComponent::IsPathBlocked(const FVector& Destination) const
{
	ASRMarineCharacter* Marine = GetMarine();
	UWorld* World = GetWorld();
	if (!Marine || !World)
	{
		return true;
	}

	const UCapsuleComponent* Capsule = Marine->GetCapsuleComponent();
	const FCollisionShape Shape = FCollisionShape::MakeCapsule(
		Capsule->GetScaledCapsuleRadius() * 0.9f,
		Capsule->GetScaledCapsuleHalfHeight());
	FCollisionQueryParams Params(SCENE_QUERY_STAT(SRCoverDashPath), false, Marine);

	// Lift the sweep a little: a Marine standing on the floor makes the capsule touch it,
	// and a sweep that starts touching reports the floor as a blocker.
	const FVector Lift(0.0f, 0.0f, 2.0f);
	FHitResult Hit;
	if (World->SweepSingleByChannel(Hit, Marine->GetActorLocation() + Lift, Destination + Lift, FQuat::Identity, ECC_Pawn, Shape, Params))
	{
		UE_LOG(LogAetherwakeEmpires, Log, TEXT("Dash path blocked by %s at %s (from %s)."),
			*GetNameSafe(Hit.GetActor()), *Hit.ImpactPoint.ToCompactString(), *Marine->GetActorLocation().ToCompactString());
		return true;
	}

	return false;
}

FSRCoverSlot USRCoverComponent::GetCurrentSlot() const
{
	return CurrentCover ? CurrentCover->GetSlot(CurrentSlotIndex) : FSRCoverSlot();
}

void USRCoverComponent::HandleOwnerDied()
{
	DetachFromCover(true);
	LeanInput = 0.0f;
}
