#include "Weapons/SRWeaponMountHelper.h"

#include "AI/SREnemyCharacter.h"
#include "Components/CapsuleComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/SkeletalMesh.h"
#include "GameFramework/Character.h"
#include "Weapons/SRWeaponBase.h"

namespace SRWeaponMountHelper
{
  FName ResolveHandBone(const USkeletalMeshComponent* Mesh, bool bLeftHand)
  {
    if (!Mesh || !Mesh->GetSkeletalMeshAsset())
    {
      return NAME_None;
    }
    static const FName RightCandidates[] = {
      FName(TEXT("hand_r")), FName(TEXT("Hand_R")), FName(TEXT("hand.R")),
      FName(TEXT("RightHand")), FName(TEXT("mixamorig:RightHand")),
      FName(TEXT("Bip01_R_Hand")), FName(TEXT("R_Hand"))
    };
    static const FName LeftCandidates[] = {
      FName(TEXT("hand_l")), FName(TEXT("Hand_L")), FName(TEXT("hand.L")),
      FName(TEXT("LeftHand")), FName(TEXT("mixamorig:LeftHand")),
      FName(TEXT("Bip01_L_Hand")), FName(TEXT("L_Hand"))
    };
    const FName* Candidates = bLeftHand ? LeftCandidates : RightCandidates;
    const int32 Count = bLeftHand ? UE_ARRAY_COUNT(LeftCandidates) : UE_ARRAY_COUNT(RightCandidates);
    for (int32 Index = 0; Index < Count; ++Index)
    {
      if (Mesh->GetBoneIndex(Candidates[Index]) != INDEX_NONE)
      {
        return Candidates[Index];
      }
    }
    return NAME_None;
  }

  FVector GripLocalOffset(ESRWeaponFamily Family, float LengthCm, float BehindCenterFraction)
  {
    const float Length = FMath::Max(16.0f, LengthCm);
    // The positive Z offset puts the weapon centre below the wrist line so the open
    // palm mesh rests against the body. The trigger grip of every catalog weapon is
    // measured on its own Meshy body (fraction of the length behind the body centre).
    // The family value is the fallback for bodies without a measurement.
    float Fraction = BehindCenterFraction;
    if (Fraction <= 0.0f)
    {
      switch (Family)
      {
      case ESRWeaponFamily::Pistol:
        Fraction = 0.34f;
        break;
      case ESRWeaponFamily::Shotgun:
        Fraction = 0.13f;
        break;
      case ESRWeaponFamily::Sniper:
        Fraction = 0.07f;
        break;
      case ESRWeaponFamily::Rifle:
      default:
        Fraction = 0.10f;
        break;
      }
    }
    return FVector(-Length * Fraction, 0.0f, 1.5f);
  }

  FSRWeaponHoldOverride GetEnemyHoldOverride(ESREnemyArchetype Archetype)
  {
    FSRWeaponHoldOverride Hold;
    switch (Archetype)
    {
    case ESREnemyArchetype::AlienBoss:
    {
      // Boss arm reach from the shoulder is about 62 cm and its chest front sits near the
      // actor centre axis at weapon height, so the hands reach out to about 65/75 cm.
      Hold.bValid = true;
      // The left hand sits 6 cm ahead of, 3 cm left of and 1 cm below the right hand, so the
      // hand line is 6.8 cm long and points along the facing (forward dot about 0.89); the
      // hold capture needs the hand line over 6 cm and aligned with the weapon. The old
      // 10 cm forward gap (X 52, right hand at X 42) put the left target out of reach in
      // Crouch_and_Step_Back (3.66 cm short) because the crouched shoulders carry the left
      // shoulder back, so both hands sit 3 cm closer to the body.
      Hold.RightHandOffset = FVector(39.0f, 5.5f, 2.0f);
      Hold.LeftHandOffset = FVector(45.0f, 2.5f, 1.0f);
      Hold.GripBehindCenterFraction = 0.33f;
      break;
    }
    case ESREnemyArchetype::AlienMiniBoss:
    {
      // Miniboss arm reach is about 66 cm; the belly armour reaches to about 30 cm.
      Hold.bValid = true;
      // Same layout as the Boss: the left hand sits 6 cm ahead of, 3 cm left of and 1 cm
      // below the right hand, a 6.8 cm hand line along the facing (forward dot about 0.89).
      // The old 10 cm forward gap (X 56, right hand at X 46) put the left target out of
      // reach in Crouch_and_Step_Back (5.14 cm short), so both hands sit 4 cm closer.
      Hold.RightHandOffset = FVector(42.0f, 6.5f, 6.0f);
      Hold.LeftHandOffset = FVector(48.0f, 3.5f, 5.0f);
      Hold.GripBehindCenterFraction = 0.25f;
      break;
    }
    case ESREnemyArchetype::PirateGunner:
    {
      // Gunner arm reach from the shoulder is about 63 cm. Its heavy cannon body and drum
      // are deep, so the shared close hold puts the receiver over the trigger hand. Hold
      // the cannon further out at the trigger grip so the right hand shows on the grip.
      // Both hands sit on the bore line, so the cannon points along the Gunner facing.
      Hold.bValid = true;
      Hold.RightHandOffset = FVector(44.0f, 4.0f, 2.0f);
      Hold.LeftHandOffset = FVector(54.0f, 4.0f, 2.0f);
      Hold.GripBehindCenterFraction = 0.245f;
      break;
    }
    default:
      break;
    }
    return Hold;
  }

  FVector ClampHoldTargetToArmReach(
    const FVector& ShoulderWorld,
    const FVector& TargetWorld,
    float UpperArmLength,
    float ForearmLength)
  {
    const FVector ToTarget = TargetWorld - ShoulderWorld;
    const float Distance = ToTarget.Size();
    if (UpperArmLength < 1.0f || ForearmLength < 1.0f || Distance < KINDA_SMALL_NUMBER)
    {
      return TargetWorld;
    }
    // Same limits as the arm solve: keep a small elbow bend at full reach and do not fold
    // the arm tighter than the upper-arm and forearm length difference.
    const float MaxReach = (UpperArmLength + ForearmLength) * 0.99f;
    const float MinReach = FMath::Abs(UpperArmLength - ForearmLength) + 0.5f;
    const float Reach = FMath::Clamp(Distance, FMath::Min(MinReach, MaxReach), MaxReach);
    return ShoulderWorld + ToTarget * (Reach / Distance);
  }

  FVector ResolveAimLeftHand(
    ESRWeaponHeldPose Pose,
    const FVector& RightHandWorld,
    const FVector& LeftHandWorld,
    const FVector& HolderForward,
    const FVector& HolderUp)
  {
    if (Pose != ESRWeaponHeldPose::LocomotionRun && Pose != ESRWeaponHeldPose::LocomotionSprint)
    {
      return LeftHandWorld;
    }
    // In run and sprint the support wrist sits above the weapon line. Put the support-hand
    // aim point back on a level line along the holder's forward so the barrel stays level
    // while the grip stays on the right hand bone.
    FVector LevelForward = FVector::VectorPlaneProject(HolderForward, HolderUp).GetSafeNormal();
    if (LevelForward.IsNearlyZero())
    {
      LevelForward = HolderForward.GetSafeNormal();
    }
    const float Reach = FMath::Max(6.0f, FVector::DotProduct(LeftHandWorld - RightHandWorld, LevelForward));
    return RightHandWorld + LevelForward * Reach;
  }

  void AttachWeaponRoot(ASRWeaponBase* Weapon, AActor* Holder, USkeletalMeshComponent* Mesh)
  {
    if (!Weapon || !Holder || !Weapon->GetRootComponent())
    {
      return;
    }
    const FName HandBone = ResolveHandBone(Mesh, false);
    if (Mesh && !HandBone.IsNone() && Mesh->GetBoneIndex(HandBone) != INDEX_NONE)
    {
      Weapon->AttachToComponent(Mesh, FAttachmentTransformRules::KeepWorldTransform, HandBone);
      Weapon->NotifyHandMount(HandBone, true);
      return;
    }
    if (ACharacter* Character = Cast<ACharacter>(Holder))
    {
      if (UCapsuleComponent* Capsule = Character->GetCapsuleComponent())
      {
        Weapon->AttachToComponent(Capsule, FAttachmentTransformRules::SnapToTargetNotIncludingScale, NAME_None);
      }
    }
    else
    {
      Weapon->AttachToActor(Holder, FAttachmentTransformRules::KeepWorldTransform);
    }
    Weapon->NotifyHandMount(NAME_None, false);
    Weapon->SetActorRelativeLocation(Weapon->GetMountLocation());
    Weapon->SetActorRelativeRotation(FRotator::ZeroRotator);
  }

  void ApplyHeldTransform(
    ASRWeaponBase* Weapon,
    AActor* Holder,
    USkeletalMeshComponent* Mesh,
    FSRWeaponMountCache& Cache,
    const FVector& LocationOffset,
    const FRotator& RotationOffset,
    ESRWeaponHeldPose Pose)
  {
    if (!Weapon || !Holder || !Weapon->GetRootComponent())
    {
      return;
    }
    const FName HandBone = ResolveHandBone(Mesh, false);
    if (!Mesh || HandBone.IsNone() || Mesh->GetBoneIndex(HandBone) == INDEX_NONE)
    {
      Cache.Reset();
      Weapon->NotifyHandMount(NAME_None, false);
      Weapon->SetActorRelativeLocation(Weapon->GetMountLocation() + LocationOffset);
      Weapon->SetActorRelativeRotation(RotationOffset);
      return;
    }
    if (!Weapon->IsWeaponHeldInHand() || !Weapon->GetRootComponent()->GetAttachParent()
      || Weapon->GetRootComponent()->GetAttachSocketName() != HandBone)
    {
      AttachWeaponRoot(Weapon, Holder, Mesh);
    }

    // Two-hand hold: the grip stays in the right hand, and the barrel points along the
    // line from the right hand to the left hand. Run and sprint use a pose-aware support
    // hand offset so wrist lift cannot pitch the barrel upward. Keep the weapon upright
    // with the holder up axis so hand-bone roll cannot flip or invert the weapon.
    // The big claw rigs (Alien Heavy, Miniboss and Boss) aim along their facing instead:
    // the shared clips lift the left hand by several centimetres (Alien Heavy tilts the
    // cannon 22 degrees up over the shoulder), and the claw bones do not follow the hand
    // line. Every other enemy keeps the hand-line aim.
    const FTransform HandWorld = Mesh->GetSocketTransform(HandBone, RTS_World);
    const FVector RightHandWorld = HandWorld.GetLocation();
    const FVector HolderForward = Holder->GetActorForwardVector().GetSafeNormal();
    FVector Forward = HolderForward;
    FVector Up = Holder->GetActorUpVector().GetSafeNormal();
    const ASREnemyCharacter* EnemyHolder = Cast<ASREnemyCharacter>(Holder);
    bool bFacingAim = false;
    if (EnemyHolder)
    {
      const ESREnemyArchetype Archetype = EnemyHolder->GetEnemyArchetype();
      bFacingAim = Archetype == ESREnemyArchetype::AlienHeavy
        || Archetype == ESREnemyArchetype::AlienMiniBoss
        || Archetype == ESREnemyArchetype::AlienBoss;
    }
    const FName LeftBone = ResolveHandBone(Mesh, true);
    if (!bFacingAim && !LeftBone.IsNone() && Mesh->GetBoneIndex(LeftBone) != INDEX_NONE)
    {
      const FVector LeftHandWorld = Mesh->GetSocketLocation(LeftBone);
      // The Pistol barrel always aims along the holder's level forward and never along the
      // line to the left hand: the left hand is free in the idle and run holds, and wraps
      // the right hand at the grip in the walk holds (Pistol_Walk, Pistol_Backpedal).
      // Shotgun and Sniper keep their reference carry in a sprint too: the shotgun across
      // the chest and the sniper low across the body with the muzzle toward the deck. Their
      // barrel follows the hand line in the sprint pose instead of the level forward aim
      // that the Rifle and the enemy rigs use.
      const ESRWeaponFamily Family = Weapon->GetStats().WeaponFamily;
      const bool bPistolOneHand = !EnemyHolder && Family == ESRWeaponFamily::Pistol;
      const bool bHandLineSprint = !EnemyHolder && Pose == ESRWeaponHeldPose::LocomotionSprint
        && (Family == ESRWeaponFamily::Shotgun || Family == ESRWeaponFamily::Sniper);
      const FVector AimLeftHand = bPistolOneHand
        ? ResolveAimLeftHand(ESRWeaponHeldPose::LocomotionRun, RightHandWorld, LeftHandWorld, HolderForward, Up)
        : (bHandLineSprint ? LeftHandWorld
          : ResolveAimLeftHand(Pose, RightHandWorld, LeftHandWorld, HolderForward, Up));
      const FVector ToLeftHand = AimLeftHand - RightHandWorld;
      if (ToLeftHand.SizeSquared() >= FMath::Square(6.0f))
      {
        Forward = ToLeftHand.GetSafeNormal();
      }
    }
    FVector WeaponUp = Up - Forward * FVector::DotProduct(Up, Forward);
    if (!WeaponUp.Normalize())
    {
      WeaponUp = FVector::UpVector;
    }
    const FQuat BaseRotWorld = FRotationMatrix::MakeFromXZ(Forward, WeaponUp).ToQuat();
    const FVector BaseLocWorld = RightHandWorld - BaseRotWorld.RotateVector(Weapon->GetCurrentGripLocalOffset());
    const FTransform DesiredWorld(BaseRotWorld, BaseLocWorld);
    Cache.Mesh = Mesh;
    Cache.Bone = HandBone;
    Cache.SocketToWeapon = DesiredWorld.GetRelativeTransform(HandWorld);
    Cache.bValid = true;

    // Store the aligned pose in hand bone space so the root stays on the hand socket
    // and follows animation updates without a one-frame gap. Procedural sway is a small
    // local offset on top of the aligned pose.
    const FTransform OffsetTransform(RotationOffset.Quaternion(), LocationOffset);
    const FTransform Relative = Cache.SocketToWeapon * OffsetTransform;
    Weapon->SetActorRelativeTransform(Relative, false, nullptr, ETeleportType::None);
  }
}
