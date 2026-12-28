#include "Weapons/SRWeaponAnimComponent.h"

#include "AI/SREnemyCharacter.h"
#include "Components/SkeletalMeshComponent.h"
#include "Player/SRMarineCharacter.h"
#include "Weapons/SRWeaponBase.h"
#include "Weapons/SRWeaponMountHelper.h"

USRWeaponAnimComponent::USRWeaponAnimComponent()
{
	PrimaryComponentTick.bCanEverTick = true;
	PrimaryComponentTick.bStartWithTickEnabled = true;
	PrimaryComponentTick.TickGroup = TG_PostPhysics;
}

void USRWeaponAnimComponent::BeginPlay()
{
	Super::BeginPlay();
	OwningWeapon = Cast<ASRWeaponBase>(GetOwner());
	RefreshProfile();
}

void USRWeaponAnimComponent::RefreshProfile()
{
	const ASRWeaponBase* Weapon = OwningWeapon.Get();
	if (!Weapon)
	{
		Weapon = Cast<ASRWeaponBase>(GetOwner());
		OwningWeapon = const_cast<ASRWeaponBase*>(Weapon);
	}
	if (!Weapon)
	{
		return;
	}
	const FSRWeaponStats& Stats = Weapon->GetStats();
	Profile = SRWeaponCatalog::GetAnimProfile(Stats.WeaponFamily, Stats.WeaponClass);
}

FString USRWeaponAnimComponent::GetCurrentPoseName() const
{
	const ASRWeaponBase* Weapon = OwningWeapon.Get();
	const ESRWeaponFamily Family = Weapon ? Weapon->GetStats().WeaponFamily : ESRWeaponFamily::Rifle;
	return SRWeaponCatalog::GetPoseName(CurrentPose, Family);
}

void USRWeaponAnimComponent::SamplePose(
	const FSRWeaponAnimProfile& InProfile,
	ESRWeaponHeldPose Pose,
	float TimeSeconds,
	float SpeedRatio,
	float LeanAmount,
	float ReloadAlpha,
	float AdsAlpha,
	bool bCrouched,
	FVector& OutLocationOffset,
	FRotator& OutRotationOffset)
{
	OutLocationOffset = FVector::ZeroVector;
	OutRotationOffset = FRotator::ZeroRotator;

	const float ClampedSpeed = FMath::Clamp(SpeedRatio, 0.0f, 1.5f);
	const float ClampedAds = FMath::Clamp(AdsAlpha, 0.0f, 1.0f);
	const float T = TimeSeconds;
	const float Breathing = FMath::Sin(T * 1.6f) * 0.18f;
	const float BobScale = InProfile.BobAmplitudeCm * (1.0f - 0.55f * ClampedAds);
	const float Freq = InProfile.BobFrequency;

	switch (Pose)
	{
	case ESRWeaponHeldPose::LocomotionWalk:
	{
		const float A = BobScale * FMath::Max(0.35f, ClampedSpeed);
		OutLocationOffset = FVector(0.0f, FMath::Sin(T * Freq * 0.5f) * A * 0.7f, FMath::Sin(T * Freq) * A);
		OutRotationOffset = FRotator(FMath::Sin(T * Freq) * 0.7f * InProfile.SwayScale,
			FMath::Cos(T * Freq * 0.5f) * 1.1f * InProfile.SwayScale,
			FMath::Sin(T * Freq * 0.5f) * InProfile.GripRollDegrees * 0.45f);
		break;
	}
	case ESRWeaponHeldPose::LocomotionRun:
	{
		const float A = BobScale * 1.55f * FMath::Max(0.45f, ClampedSpeed);
		OutLocationOffset = FVector(FMath::Sin(T * Freq * 0.5f) * A * 0.35f,
			FMath::Sin(T * Freq * 0.5f) * A * 0.9f, FMath::Sin(T * Freq) * A);
		OutRotationOffset = FRotator(FMath::Sin(T * Freq) * 1.25f * InProfile.SwayScale,
			FMath::Cos(T * Freq * 0.5f) * 1.8f * InProfile.SwayScale,
			FMath::Sin(T * Freq * 0.5f) * InProfile.GripRollDegrees * 0.8f);
		break;
	}
	case ESRWeaponHeldPose::LocomotionSprint:
	{
		const float A = BobScale * 2.1f * FMath::Max(0.6f, ClampedSpeed);
		OutLocationOffset = FVector(-5.0f, 4.0f + FMath::Sin(T * Freq * 0.5f) * A * 0.8f, FMath::Sin(T * Freq) * A);
		OutRotationOffset = FRotator(-5.0f + FMath::Sin(T * Freq) * 1.5f * InProfile.SwayScale,
			FMath::Cos(T * Freq * 0.5f) * 2.2f * InProfile.SwayScale,
			InProfile.GripRollDegrees + FMath::Sin(T * Freq * 0.5f) * InProfile.GripRollDegrees);
		break;
	}
	case ESRWeaponHeldPose::CoverCrouching:
	{
		// Low ready pose for low cover and crouched cover. The weapon dips toward the deck.
		const float Dip = 10.5f * InProfile.HandlingWeight;
		OutLocationOffset = FVector(4.0f, 3.0f - 4.5f * LeanAmount, -Dip + Breathing * 0.6f);
		OutRotationOffset = FRotator(9.0f + FMath::Sin(T * 1.3f) * 0.6f,
			-6.0f,
			-InProfile.CoverTiltDegrees * 0.85f - FMath::Sin(T * 1.0f) * 1.4f + LeanAmount * 12.0f);
		break;
	}
	case ESRWeaponHeldPose::CoverStanding:
	{
		// Raised standing hold at tall cover: the weapon points level over the rim and only
		// breathes a little with the stance. High cover stays fire-blocked without a lean. The
		// offsets stay small so the rim clearance holds.
		OutLocationOffset = FVector(3.0f, 2.0f - 3.0f * LeanAmount, Breathing * 0.5f);
		OutRotationOffset = FRotator(FMath::Sin(T * 1.3f) * 0.5f, -2.0f,
			-InProfile.CoverTiltDegrees * 0.25f - FMath::Sin(T * 1.0f) * 0.8f + LeanAmount * 10.0f);
		break;
	}
	case ESRWeaponHeldPose::Reloading:
	{
		const float Alpha = FMath::Clamp(ReloadAlpha, 0.0f, 1.0f);
		const float Wave = FMath::Sin(Alpha * PI);
		OutLocationOffset = FVector(-2.0f, 5.0f * Wave, -InProfile.ReloadDipCm * Wave);
		OutRotationOffset = FRotator(4.0f * Wave, -7.0f * Wave, InProfile.CoverTiltDegrees * Wave);
		break;
	}
	case ESRWeaponHeldPose::Aiming:
	{
		// Pull the weapon in toward the eye line and damp the sway.
		OutLocationOffset = FVector(6.0f, -22.0f - InProfile.HandlingWeight * 2.0f, 3.0f + Breathing * 0.25f);
		OutRotationOffset = FRotator(0.0f, 0.0f, 0.0f);
		break;
	}
	case ESRWeaponHeldPose::Idle:
	default:
	{
		const float Rest = bCrouched ? -5.5f : 0.0f;
		OutLocationOffset = FVector(0.0f, 0.0f, Rest + Breathing * 0.5f);
		OutRotationOffset = FRotator(bCrouched ? 4.0f : 0.0f, 0.0f, LeanAmount * 6.0f);
		break;
	}
	}

	// An ADS blend tightens the weapon even in a locomotion or cover state.
	if (ClampedAds > 0.0f)
	{
		OutLocationOffset.Y -= 10.0f * ClampedAds;
		OutLocationOffset.Z += 1.5f * ClampedAds;
		OutRotationOffset.Pitch *= (1.0f - 0.5f * ClampedAds);
		OutRotationOffset.Yaw *= (1.0f - 0.5f * ClampedAds);
	}
}

void USRWeaponAnimComponent::TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction)
{
	Super::TickComponent(DeltaTime, TickType, ThisTickFunction);

	ASRWeaponBase* Weapon = OwningWeapon.Get();
	if (!Weapon)
	{
		Weapon = Cast<ASRWeaponBase>(GetOwner());
		OwningWeapon = Weapon;
	}
	if (!Weapon)
	{
		return;
	}
	RefreshProfile();

	AActor* Holder = Weapon->GetHolderActor();
	if (!Holder || !Weapon->GetRootComponent())
	{
		return;
	}
	ASRMarineCharacter* Marine = Cast<ASRMarineCharacter>(Holder);
	ASREnemyCharacter* Enemy = Cast<ASREnemyCharacter>(Holder);

	const float Speed2D = Holder->GetVelocity().Size2D();
	const bool bCrouched = Marine ? (Marine->bIsCrouched || Marine->IsCrouchingForCover()) : false;
	const bool bInCover = Marine ? Marine->IsInCover() : (Enemy && Enemy->IsInCoverState());
	const bool bAiming = Marine ? Marine->IsAiming() : false;
	const float LeanAmount = Marine ? Marine->GetLeanAmount() : 0.0f;
	ESRWeaponHeldPose NewPose = ESRWeaponHeldPose::Idle;
	if (Weapon->IsReloading())
	{
		NewPose = ESRWeaponHeldPose::Reloading;
	}
	else if (bInCover)
	{
		// Tall cover within the raised limit stands the Marine up in the raised standing hold
		// with the weapon over the rim; fire stays blocked until a lean past the side edge.
		// Low cover and taller walls keep the low-ready crouch.
		NewPose = Marine && Marine->IsRaisedCoverStanding() ? ESRWeaponHeldPose::CoverStanding : ESRWeaponHeldPose::CoverCrouching;
	}
	else if (bCrouched && Speed2D > 18.0f)
	{
		// A crouched Marine walks, aimed or not. The run carry leaves the support hand off
		// the fore-end, so crouch-walk keeps the walk pose that points the rifle at the
		// left hand.
		NewPose = ESRWeaponHeldPose::LocomotionWalk;
	}
	else if (Marine && Speed2D > 240.0f
		&& FVector::DotProduct(Holder->GetVelocity(), Holder->GetActorForwardVector()) < -0.6f * Speed2D)
	{
		// Backpedal plays the backward run clip. The run carry aims the rifle along the
		// facing and leaves the support hand off the fore-end, so backpedal keeps the walk
		// pose that points the rifle through the left hand.
		NewPose = ESRWeaponHeldPose::LocomotionWalk;
	}
	else if (Speed2D > 560.0f)
	{
		NewPose = ESRWeaponHeldPose::LocomotionSprint;
	}
	else if (Marine && Marine->IsAiming() && !Marine->IsSprinting() && !Marine->IsSliding() && Speed2D > 240.0f)
	{
		// Aimed forward movement above the run threshold is a walking fight: the body plays
		// the two-hand walk clip (State Walk, see ASRMarineCharacter::UpdateBodyAnimation),
		// so the weapon keeps the walk pose too instead of the run carry. The run carry aims
		// the rifle level along the facing; the walk pose points it through the left hand
		// on the fore-end, the same hold the walk clip is built for.
		NewPose = ESRWeaponHeldPose::LocomotionWalk;
	}
	else if (Speed2D > 240.0f)
	{
		NewPose = ESRWeaponHeldPose::LocomotionRun;
	}
	else if (Speed2D > 18.0f)
	{
		NewPose = ESRWeaponHeldPose::LocomotionWalk;
	}
	else if (bAiming)
	{
		NewPose = ESRWeaponHeldPose::Aiming;
	}
	if (NewPose != CurrentPose)
	{
		CurrentPose = NewPose;
		++PoseChangeCount;
	}

	FVector Offset;
	FRotator RotOffset;
	const float TimeSeconds = GetWorld() ? GetWorld()->GetTimeSeconds() : 0.0f;
	const float ReloadAlpha = Weapon->IsReloading() ? FMath::Clamp(Weapon->GetReloadProgress(), 0.0f, 1.0f) : 0.0f;
	SamplePose(Profile, CurrentPose, TimeSeconds, Speed2D / 560.0f, LeanAmount,
		ReloadAlpha, bAiming ? 1.0f : 0.0f, bCrouched, Offset, RotOffset);

	LastLocationOffset = Offset;
	LastRotationOffset = RotOffset;

	// A hand-held weapon follows the animated hand bone. Keep the procedural pose as a
	// small additive sway so the grip never leaves the hand; the capsule fallback keeps
	// the original full offsets for blockout actors without a skeleton. Pistols use the
	// clean hand-socket hold with no additive pose offset.
	USkeletalMeshComponent* HolderMesh = Weapon->GetHolderMesh();
	const bool bHandHold = SRWeaponMountHelper::ResolveHandBone(HolderMesh, false) != NAME_None;
	const bool bPistol = Weapon->GetStats().WeaponFamily == ESRWeaponFamily::Pistol;
	const bool bFixedHold = bHandHold && bPistol;
	const FVector AppliedOffset = bFixedHold ? FVector::ZeroVector : (bHandHold ? Offset * 0.15f : Offset);
	const FRotator AppliedRotOffset = bFixedHold ? FRotator::ZeroRotator
		: (bHandHold ? FRotator(RotOffset.Pitch * 0.5f, RotOffset.Yaw * 0.35f, RotOffset.Roll * 0.5f) : RotOffset);
	SRWeaponMountHelper::ApplyHeldTransform(Weapon, Holder, HolderMesh, MountCache, AppliedOffset, AppliedRotOffset, CurrentPose);
	++PoseUpdateCount;
}
