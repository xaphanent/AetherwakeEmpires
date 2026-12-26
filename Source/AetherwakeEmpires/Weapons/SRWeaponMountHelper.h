#pragma once

#include "CoreMinimal.h"
#include "SRTypes.h"

class AActor;
class ASRWeaponBase;
class USkeletalMeshComponent;
enum class ESREnemyArchetype : uint8;

/**
 * Two-hand hold override for the bulky rigs whose hands sit inside the body with the shared
 * clips (Alien Robot Boss and Miniboss). The hand targets are offsets in the holder's actor
 * space from the shoulder midpoint (X forward, Y right, Z up); a two-bone solve reaches
 * them and keeps the animated grip orientation, so the closed fingers wrap the weapon in
 * front of the torso. The grip moves back along the weapon to the trigger so the rear of
 * the weapon stays clear of the torso.
 */
struct FSRWeaponHoldOverride
{
  bool bValid = false;
  FVector RightHandOffset = FVector::ZeroVector;
  FVector LeftHandOffset = FVector::ZeroVector;
  /** Elbow direction in actor space for the right arm; the left arm mirrors Y. */
  FVector ElbowPole = FVector(0.0f, 0.7f, -1.0f);
  /** Trigger point behind the weapon centre as a fraction of the body length. */
  float GripBehindCenterFraction = 0.0f;
};

/**
 * Mount state for one held weapon. The weapon root is attached to the right hand bone
 * socket. Every tick the transform is rebuilt from the right hand (handle) and the left
 * hand (barrel support), so the pose cannot flip or invert with hand-bone rotation.
 * Pose offsets are applied as small relative transforms on top of that.
 */
struct FSRWeaponMountCache
{
  TWeakObjectPtr<USkeletalMeshComponent> Mesh;
  FName Bone = NAME_None;
  FTransform SocketToWeapon = FTransform::Identity;
  bool bValid = false;

  void Reset()
  {
    Mesh = nullptr;
    Bone = NAME_None;
    SocketToWeapon = FTransform::Identity;
    bValid = false;
  }
};

/**
 * Shared hand-socket mount helper for the Space Marine and every enemy skeleton.
 * It finds the right hand bone for the handle and the left hand bone for barrel support on
 * any UE5 mannequin-based rig. The weapon stays upright along the right-to-left hand line.
 * When a skeletal mesh or hand bone is missing it falls back to the old capsule mount, so
 * blockout and headless test actors keep working.
 */
namespace SRWeaponMountHelper
{
  FName ResolveHandBone(const USkeletalMeshComponent* Mesh, bool bLeftHand = false);

  FVector GripLocalOffset(ESRWeaponFamily Family, float LengthCm, float BehindCenterFraction = 0.0f);

  /** Hold override for an enemy archetype; bValid is false for rigs with the shared hold. */
  FSRWeaponHoldOverride GetEnemyHoldOverride(ESREnemyArchetype Archetype);

  /** Limit a hand target to the two-bone arm maximum reach. The hold override and the
   *  hold-reach check use the same rule so a target that is out of reach clamps instead of missing. */
  FVector ClampHoldTargetToArmReach(
    const FVector& ShoulderWorld,
    const FVector& TargetWorld,
    float UpperArmLength,
    float ForearmLength);

  /** World point on the support-hand side that the barrel aims along. Normally this is the
   *  left hand bone. Run, sprint and raised standing cover put it back on a level line along
   *  the holder's forward, so a raised support wrist cannot pitch the barrel up or down. */
  FVector ResolveAimLeftHand(
    ESRWeaponHeldPose Pose,
    const FVector& RightHandWorld,
    const FVector& LeftHandWorld,
    const FVector& HolderForward,
    const FVector& HolderUp);

  /** Attach the weapon root to the hand bone socket, or to the capsule as a fallback. */
  void AttachWeaponRoot(ASRWeaponBase* Weapon, AActor* Holder, USkeletalMeshComponent* Mesh);

  /** Calibrate the hand socket offset and apply sway while the bone drives the weapon. */
  void ApplyHeldTransform(
    ASRWeaponBase* Weapon,
    AActor* Holder,
    USkeletalMeshComponent* Mesh,
    FSRWeaponMountCache& Cache,
    const FVector& LocationOffset,
    const FRotator& RotationOffset,
    ESRWeaponHeldPose Pose = ESRWeaponHeldPose::Idle);
}
