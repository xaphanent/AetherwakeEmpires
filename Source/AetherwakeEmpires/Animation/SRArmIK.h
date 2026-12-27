#pragma once

#include "CoreMinimal.h"

class USkeletalMeshComponent;
struct FSRWeaponHoldOverride;

/**
 * Shared runtime two-bone arm IK for the Marine and every enemy rig.
 *
 * The solve keeps the upper-arm and forearm bone lengths, puts the elbow on a controlled
 * bend plane (the actor-space elbow pole for override holds, or the animated elbow plane for
 * clip-driven arms), clamps the elbow bend and wrist bend to joint limits, and limits the
 * wrist target to the arm reach. The shoulder root stays on the animated upper-arm pivot.
 */
namespace SRArmIK
{
	/** Elbow bend is 0 deg for a straight arm and 180 deg for a fully folded arm. */
	constexpr float MinElbowBendDeg = 30.0f;
	constexpr float MaxElbowBendDeg = 150.0f;
	/** Hand deviation from the rest hand-to-forearm line. */
	constexpr float MaxWristBendDeg = 70.0f;
	/** Upper-arm direction swing away from the rest arm direction, measured in torso space. */
	constexpr float MaxShoulderSwingDeg = 175.0f;
	/** Keep a small bend margin at full reach. */
	constexpr float MaxReachFraction = 0.99f;

	struct FArmPose
	{
		bool bValid = false;
		float UpperLen = 0.0f;
		float ForeLen = 0.0f;
		float ElbowBendDeg = 0.0f;
		float WristBendDeg = 0.0f;
		float ShoulderSwingDeg = 0.0f;
	};

	struct FPose
	{
		FArmPose Right;
		FArmPose Left;
		bool bValid = false;
	};

	/** Clamp a wrist target to the two-bone arm reach and the elbow joint limits. */
	FVector ClampWristTarget(
		const FVector& Shoulder,
		const FVector& Target,
		float UpperLen,
		float ForeLen,
		float MinElbowDeg = MinElbowBendDeg,
		float MaxElbowDeg = MaxElbowBendDeg);

	/** Apply runtime two-bone arm IK to the editable pose before it is finalized. */
	void ApplyToPose(USkeletalMeshComponent* Mesh, const FSRWeaponHoldOverride* HoldOverride = nullptr);

	/** Measure the current arm bone lengths, elbow bend, wrist bend and shoulder swing. */
	FPose Measure(const USkeletalMeshComponent* Mesh);
}
