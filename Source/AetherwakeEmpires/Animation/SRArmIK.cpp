#include "Animation/SRArmIK.h"

#include "Components/SkeletalMeshComponent.h"
#include "Engine/SkeletalMesh.h"
#include "GameFramework/Actor.h"
#include "Weapons/SRWeaponMountHelper.h"

namespace
{
	float VectorAngleDeg(const FVector& A, const FVector& B)
	{
		const FVector Na = A.GetSafeNormal();
		const FVector Nb = B.GetSafeNormal();
		if (Na.IsNearlyZero() || Nb.IsNearlyZero())
		{
			return 0.0f;
		}
		return FMath::RadiansToDegrees(FMath::Acos(FMath::Clamp(FVector::DotProduct(Na, Nb), -1.0f, 1.0f)));
	}

	float ElbowBendDeg(const FVector& Shoulder, const FVector& Wrist, const FVector& Elbow)
	{
		return 180.0f - VectorAngleDeg(Shoulder - Elbow, Wrist - Elbow);
	}

	/** Wrist distance from the shoulder for a given elbow bend. */
	float WristDistanceForBend(float UpperLen, float ForeLen, float BendDeg)
	{
		const float InteriorRad = FMath::DegreesToRadians(180.0f - FMath::Clamp(BendDeg, 0.0f, 180.0f));
		const float CosInterior = FMath::Cos(InteriorRad);
		const float DistSq = UpperLen * UpperLen + ForeLen * ForeLen
			- 2.0f * UpperLen * ForeLen * CosInterior;
		return FMath::Sqrt(FMath::Max(0.0f, DistSq));
	}

	FTransform RefComponentSpaceTransform(const FReferenceSkeleton& Ref, int32 BoneIndex)
	{
		TArray<FTransform> Chain;
		for (int32 Index = BoneIndex; Index != INDEX_NONE; Index = Ref.GetParentIndex(Index))
		{
			Chain.Add(Ref.GetRefBonePose()[Index]);
		}
		FTransform Result = FTransform::Identity;
		for (int32 Index = Chain.Num() - 1; Index >= 0; --Index)
		{
			Result = Result * Chain[Index];
		}
		return Result;
	}

	/**
	 * Wrist bend is the angle between the hand forward axis and the forearm line, compared
	 * with the same angle in the rest pose. Forearm twist around the forearm axis does not
	 * change this angle, so it measures wrist bend instead of authored pronation.
	 */
	float HandForearmAngleDeg(const FVector& HandForward, const FVector& ForearmDir)
	{
		return VectorAngleDeg(HandForward, ForearmDir);
	}

	bool RestHandForearmAxes(const USkeletalMeshComponent* Mesh, int32 LowerIndex, int32 HandIndex,
		FVector& OutHandForward, FVector& OutForearmDir)
	{
		const USkeletalMesh* SkinnedMesh = Mesh ? Mesh->GetSkeletalMeshAsset() : nullptr;
		if (!SkinnedMesh)
		{
			return false;
		}
		const FReferenceSkeleton& Ref = SkinnedMesh->GetRefSkeleton();
		if (!Ref.IsValidIndex(LowerIndex) || !Ref.IsValidIndex(HandIndex))
		{
			return false;
		}
		const FTransform RefLower = RefComponentSpaceTransform(Ref, LowerIndex);
		const FTransform RefHand = RefComponentSpaceTransform(Ref, HandIndex);
		OutHandForward = RefHand.GetRotation().GetForwardVector();
		OutForearmDir = (RefHand.GetLocation() - RefLower.GetLocation()).GetSafeNormal();
		return !OutHandForward.IsNearlyZero() && !OutForearmDir.IsNearlyZero();
	}

	void TurnMaskedBones(TArray<FTransform>& BoneTransforms, const TArray<uint8>& Mask,
		const FVector& Pivot, const FQuat& Turn);

	bool ClampWristToLimits(TArray<FTransform>& BoneTransforms, const TArray<uint8>& HandMask,
		const USkeletalMeshComponent* Mesh, int32 LowerIndex, int32 HandIndex, float MaxBendDeg)
	{
		FVector RestHandForward;
		FVector RestForearmDir;
		if (!RestHandForearmAxes(Mesh, LowerIndex, HandIndex, RestHandForward, RestForearmDir))
		{
			return false;
		}
		const float RestAngle = HandForearmAngleDeg(RestHandForward, RestForearmDir);
		const FVector Wrist = BoneTransforms[HandIndex].GetLocation();
		const FVector ForearmDir = (Wrist - BoneTransforms[LowerIndex].GetLocation()).GetSafeNormal();
		const FQuat HandRot = BoneTransforms[HandIndex].GetRotation();
		const FVector HandForward = HandRot.GetForwardVector();
		const float CurrentAngle = HandForearmAngleDeg(HandForward, ForearmDir);
		const float MinAngle = FMath::Max(0.0f, RestAngle - MaxBendDeg);
		const float MaxAngle = FMath::Min(180.0f, RestAngle + MaxBendDeg);
		if (CurrentAngle >= MinAngle && CurrentAngle <= MaxAngle)
		{
			return false;
		}
		const bool bTooStraight = CurrentAngle > MaxAngle;
		const float DeltaDeg = FMath::Abs(CurrentAngle - (bTooStraight ? MaxAngle : MinAngle));
		const FVector Axis = (bTooStraight
			? FVector::CrossProduct(HandForward, ForearmDir)
			: FVector::CrossProduct(ForearmDir, HandForward)).GetSafeNormal();
		if (Axis.IsNearlyZero() || DeltaDeg < 0.01f)
		{
			return false;
		}
		const FQuat Correction(Axis, FMath::DegreesToRadians(DeltaDeg));
		TurnMaskedBones(BoneTransforms, HandMask, Wrist, Correction);
		return true;
	}

	bool IsDescendantOf(const USkeletalMeshComponent* Mesh, FName Bone, FName Root)
	{
		FName Cursor = Bone;
		while (!Cursor.IsNone())
		{
			if (Cursor == Root)
			{
				return true;
			}
			Cursor = Mesh->GetParentBone(Cursor);
		}
		return false;
	}

	void BuildSubtreeMask(const USkeletalMeshComponent* Mesh, int32 NumBones, FName Root, TArray<uint8>& OutMask)
	{
		OutMask.Init(0, NumBones);
		for (int32 Index = 0; Index < NumBones; ++Index)
		{
			OutMask[Index] = IsDescendantOf(Mesh, Mesh->GetBoneName(Index), Root) ? 1 : 0;
		}
	}

	void TurnMaskedBones(TArray<FTransform>& BoneTransforms, const TArray<uint8>& Mask,
		const FVector& Pivot, const FQuat& Turn)
	{
		for (int32 Index = 0; Index < BoneTransforms.Num(); ++Index)
		{
			if (!Mask.IsValidIndex(Index) || !Mask[Index])
			{
				continue;
			}
			FTransform& Transform = BoneTransforms[Index];
			Transform.SetLocation(Pivot + Turn.RotateVector(Transform.GetLocation() - Pivot));
			Transform.SetRotation(Turn * Transform.GetRotation());
		}
	}

	struct FArmBones
	{
		FName Upper;
		FName Lower;
		FName Hand;
		int32 UpperIndex = INDEX_NONE;
		int32 LowerIndex = INDEX_NONE;
		int32 HandIndex = INDEX_NONE;
		TArray<uint8> UpperMask;
		TArray<uint8> LowerMask;
		TArray<uint8> HandMask;
	};
}

namespace SRArmIK
{
	FVector ClampWristTarget(
		const FVector& Shoulder,
		const FVector& Target,
		float UpperLen,
		float ForeLen,
		float MinElbowDeg,
		float MaxElbowDeg)
	{
		if (UpperLen < 1.0f || ForeLen < 1.0f)
		{
			return Target;
		}
		const FVector Offset = Target - Shoulder;
		const float Distance = Offset.Size();
		if (Distance < KINDA_SMALL_NUMBER)
		{
			return Target;
		}
		const float MaxReach = (UpperLen + ForeLen) * MaxReachFraction;
		// Keep the bend just inside both limits so rounding cannot land outside them.
		const float MinDistance = WristDistanceForBend(UpperLen, ForeLen, MaxElbowDeg) * 1.0005f;
		const float MaxDistance = FMath::Min(MaxReach,
			WristDistanceForBend(UpperLen, ForeLen, MinElbowDeg) * 0.9995f);
		const float ClampedDistance = FMath::Clamp(Distance, MinDistance, MaxDistance);
		if (FMath::IsNearlyEqual(ClampedDistance, Distance, 0.01f))
		{
			return Target;
		}
		return Shoulder + Offset * (ClampedDistance / Distance);
	}

	void ApplyToPose(USkeletalMeshComponent* Mesh, const FSRWeaponHoldOverride* HoldOverride)
	{
		if (!Mesh || !Mesh->GetSkeletalMeshAsset())
		{
			return;
		}
		TArray<FTransform>& BoneTransforms = Mesh->GetEditableComponentSpaceTransforms();
		const int32 NumBones = BoneTransforms.Num();
		if (NumBones <= 0)
		{
			return;
		}

		FArmBones Right;
		Right.Upper = FName(TEXT("upperarm_r"));
		Right.Lower = FName(TEXT("lowerarm_r"));
		Right.Hand = FName(TEXT("hand_r"));
		FArmBones Left;
		Left.Upper = FName(TEXT("upperarm_l"));
		Left.Lower = FName(TEXT("lowerarm_l"));
		Left.Hand = FName(TEXT("hand_l"));

		auto ResolveArm = [Mesh, NumBones](FArmBones& Arm) -> bool
		{
			Arm.UpperIndex = Mesh->GetBoneIndex(Arm.Upper);
			Arm.LowerIndex = Mesh->GetBoneIndex(Arm.Lower);
			Arm.HandIndex = Mesh->GetBoneIndex(Arm.Hand);
			const int32 Highest = FMath::Max(Arm.UpperIndex, FMath::Max(Arm.LowerIndex, Arm.HandIndex));
			return Arm.UpperIndex != INDEX_NONE && Arm.LowerIndex != INDEX_NONE && Arm.HandIndex != INDEX_NONE
				&& Highest < NumBones;
		};
		const bool bRightValid = ResolveArm(Right);
		const bool bLeftValid = ResolveArm(Left);
		if (!bRightValid && !bLeftValid)
		{
			return;
		}
		if (bRightValid)
		{
			BuildSubtreeMask(Mesh, NumBones, Right.Upper, Right.UpperMask);
			BuildSubtreeMask(Mesh, NumBones, Right.Lower, Right.LowerMask);
			BuildSubtreeMask(Mesh, NumBones, Right.Hand, Right.HandMask);
		}
		if (bLeftValid)
		{
			BuildSubtreeMask(Mesh, NumBones, Left.Upper, Left.UpperMask);
			BuildSubtreeMask(Mesh, NumBones, Left.Lower, Left.LowerMask);
			BuildSubtreeMask(Mesh, NumBones, Left.Hand, Left.HandMask);
		}

		FVector HoldTargetRightComp = FVector::ZeroVector;
		FVector HoldTargetLeftComp = FVector::ZeroVector;
		FVector HoldPoleRightComp = FVector::ZeroVector;
		FVector HoldPoleLeftComp = FVector::ZeroVector;
		bool bUseHoldOverride = false;
		if (HoldOverride && HoldOverride->bValid && Mesh->GetOwner() && bRightValid && bLeftValid)
		{
			const FTransform MeshToWorld = Mesh->GetComponentTransform();
			const FTransform MeshFromWorld = MeshToWorld.Inverse();
			const FTransform ActorToWorld = Mesh->GetOwner()->GetActorTransform();
			const FVector Forward = ActorToWorld.GetUnitAxis(EAxis::X);
			const FVector RightAxis = ActorToWorld.GetUnitAxis(EAxis::Y);
			const FVector Up = ActorToWorld.GetUnitAxis(EAxis::Z);
			const FVector ShoulderR = MeshToWorld.TransformPosition(BoneTransforms[Right.UpperIndex].GetLocation());
			const FVector ShoulderL = MeshToWorld.TransformPosition(BoneTransforms[Left.UpperIndex].GetLocation());
			const FVector Mid = (ShoulderR + ShoulderL) * 0.5f;
			const FVector TargetRWorld = Mid + Forward * HoldOverride->RightHandOffset.X
				+ RightAxis * HoldOverride->RightHandOffset.Y + Up * HoldOverride->RightHandOffset.Z;
			const FVector TargetLWorld = Mid + Forward * HoldOverride->LeftHandOffset.X
				+ RightAxis * HoldOverride->LeftHandOffset.Y + Up * HoldOverride->LeftHandOffset.Z;
			const FVector PoleRWorld = Forward * HoldOverride->ElbowPole.X
				+ RightAxis * HoldOverride->ElbowPole.Y + Up * HoldOverride->ElbowPole.Z;
			const FVector PoleLWorld = Forward * HoldOverride->ElbowPole.X
				- RightAxis * HoldOverride->ElbowPole.Y + Up * HoldOverride->ElbowPole.Z;
			HoldTargetRightComp = MeshFromWorld.TransformPosition(TargetRWorld);
			HoldTargetLeftComp = MeshFromWorld.TransformPosition(TargetLWorld);
			HoldPoleRightComp = MeshFromWorld.TransformVectorNoScale(PoleRWorld);
			HoldPoleLeftComp = MeshFromWorld.TransformVectorNoScale(PoleLWorld);
			bUseHoldOverride = true;
		}

		const FTransform MeshTransform = Mesh->GetComponentTransform();
		const FVector ComponentRight = MeshTransform.GetRotation().GetRightVector();
		const FVector ComponentUp = MeshTransform.GetRotation().GetUpVector();

		auto SolveArm = [Mesh, &BoneTransforms, bUseHoldOverride, ComponentRight, ComponentUp](
			const FArmBones& Arm, const FVector& HoldTargetComp, const FVector& HoldPoleComp,
			const FVector& TargetShift) -> FVector
		{
			if (Arm.UpperIndex == INDEX_NONE || Arm.LowerIndex == INDEX_NONE || Arm.HandIndex == INDEX_NONE)
			{
				return FVector::ZeroVector;
			}
			const FVector Shoulder = BoneTransforms[Arm.UpperIndex].GetLocation();
			const FVector ElbowOrig = BoneTransforms[Arm.LowerIndex].GetLocation();
			const FVector WristOrig = BoneTransforms[Arm.HandIndex].GetLocation();
			const FQuat HandOrigRot = BoneTransforms[Arm.HandIndex].GetRotation();
			const FVector UpperOrig = ElbowOrig - Shoulder;
			const FVector LowerOrig = WristOrig - ElbowOrig;
			const float UpperLen = UpperOrig.Size();
			const float LowerLen = LowerOrig.Size();
			if (UpperLen < 1.0f || LowerLen < 1.0f)
			{
				return FVector::ZeroVector;
			}

			// Hold-override rigs drive the wrist to the weapon hold point. Clip-driven arms
			// keep the animated wrist point and only correct joint-limit violations.
			const FVector RawTarget = bUseHoldOverride ? HoldTargetComp : (WristOrig + TargetShift);
			const FVector Target = ClampWristTarget(Shoulder, RawTarget, UpperLen, LowerLen);
			const bool bTargetClamped = FVector::DistSquared(Target, RawTarget) > 0.0001f;
			const FVector ToTarget = Target - Shoulder;
			const float Reach = ToTarget.Size();
			if (Reach < KINDA_SMALL_NUMBER)
			{
				return FVector::ZeroVector;
			}
			const FVector Direction = ToTarget / Reach;
			const float Along = (UpperLen * UpperLen - LowerLen * LowerLen + Reach * Reach) / (2.0f * Reach);
			const float Out = FMath::Sqrt(FMath::Max(0.0f, UpperLen * UpperLen - Along * Along));

			// Elbow direction: the hold pole for IK holds, or the animated elbow plane for clips.
			const FVector OrigElbowOffset = ElbowOrig - Shoulder;
			FVector BendHint = bUseHoldOverride
				? (HoldPoleComp - Direction * FVector::DotProduct(HoldPoleComp, Direction))
				: (OrigElbowOffset - Direction * FVector::DotProduct(OrigElbowOffset, Direction));
			if (!BendHint.Normalize())
			{
				const FVector Fallback = -ComponentUp + ComponentRight * 0.5f;
				BendHint = Fallback - Direction * FVector::DotProduct(Fallback, Direction);
				if (!BendHint.Normalize())
				{
					BendHint = FVector::CrossProduct(Direction, ComponentRight).GetSafeNormal();
				}
			}

			const FVector Elbow = Shoulder + Direction * Along + BendHint * Out;
			const FVector Wrist = Shoulder + Direction * Reach;
			const FQuat UpperTurn = FQuat::FindBetweenNormals(UpperOrig.GetSafeNormal(), (Elbow - Shoulder).GetSafeNormal());
			const FQuat LowerTurn = FQuat::FindBetweenNormals(
				UpperTurn.RotateVector(LowerOrig.GetSafeNormal()), (Wrist - Elbow).GetSafeNormal());

			TurnMaskedBones(BoneTransforms, Arm.UpperMask, Shoulder, UpperTurn);
			TurnMaskedBones(BoneTransforms, Arm.LowerMask, Elbow, LowerTurn);

			if (bUseHoldOverride || bTargetClamped || !TargetShift.IsNearlyZero())
			{
				// Keep the animated grip orientation when the arm target is overridden or
				// clamped, so the weapon aim and palm contact stay with the animated pose.
				const FVector WristNow = BoneTransforms[Arm.HandIndex].GetLocation();
				const FQuat HandNowRot = BoneTransforms[Arm.HandIndex].GetRotation();
				const FQuat RestoreTurn = HandOrigRot * HandNowRot.Inverse();
				TurnMaskedBones(BoneTransforms, Arm.HandMask, WristNow, RestoreTurn);
			}

			// Wrist joint limit: cap hand bend away from the rest hand-to-forearm line.
			ClampWristToLimits(BoneTransforms, Arm.HandMask, Mesh, Arm.LowerIndex, Arm.HandIndex, MaxWristBendDeg);
			return BoneTransforms[Arm.HandIndex].GetLocation() - WristOrig;
		};

		FVector RightShift = FVector::ZeroVector;
		if (bRightValid)
		{
			RightShift = SolveArm(Right, HoldTargetRightComp, HoldPoleRightComp, FVector::ZeroVector);
		}
		if (bLeftValid)
		{
			// A clamped two-hand clip arm moves the weapon, so the other hand follows it.
			const FVector LeftShift = bUseHoldOverride ? FVector::ZeroVector : RightShift;
			SolveArm(Left, HoldTargetLeftComp, HoldPoleLeftComp, LeftShift);
		}
	}

	FPose Measure(const USkeletalMeshComponent* Mesh)
	{
		FPose Result;
		const USkeletalMesh* SkinnedMesh = Mesh ? Mesh->GetSkeletalMeshAsset() : nullptr;
		if (!Mesh || !SkinnedMesh)
		{
			return Result;
		}
		const TArray<FTransform>& BoneTransforms = Mesh->GetComponentSpaceTransforms();
		const FReferenceSkeleton& Ref = SkinnedMesh->GetRefSkeleton();
		if (BoneTransforms.Num() <= 0)
		{
			return Result;
		}

		const int32 SpineIndex = [Mesh]() -> int32
		{
			for (const TCHAR* Name : { TEXT("spine_03"), TEXT("spine_02"), TEXT("spine_01"), TEXT("pelvis") })
			{
				const int32 Index = Mesh->GetBoneIndex(FName(Name));
				if (Index != INDEX_NONE)
				{
					return Index;
				}
			}
			return INDEX_NONE;
		}();
		const FTransform RefSpine = SpineIndex != INDEX_NONE && Ref.IsValidIndex(SpineIndex)
			? RefComponentSpaceTransform(Ref, SpineIndex) : FTransform::Identity;
		const FQuat CurrentSpineRot = SpineIndex != INDEX_NONE && BoneTransforms.IsValidIndex(SpineIndex)
			? BoneTransforms[SpineIndex].GetRotation() : FQuat::Identity;

		auto MeasureArm = [Mesh, &BoneTransforms, &Ref, &RefSpine, &CurrentSpineRot](const TCHAR* UpperName,
			const TCHAR* LowerName, const TCHAR* HandName) -> FArmPose
		{
			FArmPose Arm;
			const int32 UpperIndex = Mesh->GetBoneIndex(FName(UpperName));
			const int32 LowerIndex = Mesh->GetBoneIndex(FName(LowerName));
			const int32 HandIndex = Mesh->GetBoneIndex(FName(HandName));
			const int32 Highest = FMath::Max(UpperIndex, FMath::Max(LowerIndex, HandIndex));
			if (UpperIndex == INDEX_NONE || LowerIndex == INDEX_NONE || HandIndex == INDEX_NONE
				|| Highest >= BoneTransforms.Num() || !Ref.IsValidIndex(Highest))
			{
				return Arm;
			}
			const FVector Shoulder = BoneTransforms[UpperIndex].GetLocation();
			const FVector Elbow = BoneTransforms[LowerIndex].GetLocation();
			const FVector Wrist = BoneTransforms[HandIndex].GetLocation();
			Arm.UpperLen = FVector::Dist(Shoulder, Elbow);
			Arm.ForeLen = FVector::Dist(Elbow, Wrist);
			const FTransform RefUpper = RefComponentSpaceTransform(Ref, UpperIndex);
			const FTransform RefLower = RefComponentSpaceTransform(Ref, LowerIndex);
			Arm.ElbowBendDeg = ElbowBendDeg(Shoulder, Wrist, Elbow);

			FVector RestHandForward;
			FVector RestForearmDir;
			if (RestHandForearmAxes(Mesh, LowerIndex, HandIndex, RestHandForward, RestForearmDir))
			{
				const float RestAngle = HandForearmAngleDeg(RestHandForward, RestForearmDir);
				const FVector HandForward = BoneTransforms[HandIndex].GetRotation().GetForwardVector();
				const FVector ForearmDir = (Wrist - Elbow).GetSafeNormal();
				Arm.WristBendDeg = FMath::Abs(HandForearmAngleDeg(HandForward, ForearmDir) - RestAngle);
			}

			const FVector RefUpperDir = (RefLower.GetLocation() - RefUpper.GetLocation()).GetSafeNormal();
			const FVector CurrentUpperDir = (Elbow - Shoulder).GetSafeNormal();
			const FVector RefDirInSpine = RefSpine.GetRotation().Inverse().RotateVector(RefUpperDir);
			const FVector CurrentDirInSpine = CurrentSpineRot.Inverse().RotateVector(CurrentUpperDir);
			Arm.ShoulderSwingDeg = VectorAngleDeg(RefDirInSpine, CurrentDirInSpine);
			Arm.bValid = Arm.UpperLen > 1.0f && Arm.ForeLen > 1.0f;
			return Arm;
		};

		Result.Right = MeasureArm(TEXT("upperarm_r"), TEXT("lowerarm_r"), TEXT("hand_r"));
		Result.Left = MeasureArm(TEXT("upperarm_l"), TEXT("lowerarm_l"), TEXT("hand_l"));
		Result.bValid = Result.Right.bValid && Result.Left.bValid;
		return Result;
	}
}
