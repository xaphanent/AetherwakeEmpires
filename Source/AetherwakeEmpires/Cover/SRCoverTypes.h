#pragma once

#include "CoreMinimal.h"
#include "SRTypes.h"
#include "SRCoverTypes.generated.h"

/** One place a Marine can occupy against a piece of cover. */
USTRUCT(BlueprintType)
struct FSRCoverSlot
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "Cover")
	int32 Index = INDEX_NONE;

	/** Point on the cover face, at the height the Marine's body centre sits at. */
	UPROPERTY(BlueprintReadOnly, Category = "Cover")
	FVector WorldLocation = FVector::ZeroVector;

	/** Points away from the cover, towards the Marine. */
	UPROPERTY(BlueprintReadOnly, Category = "Cover")
	FVector WorldNormal = FVector::ForwardVector;

	UPROPERTY(BlueprintReadOnly, Category = "Cover")
	float CoverHeight = 0.0f;

	/** True for the two end slots. Melee executions and leans feel best at the edges. */
	UPROPERTY(BlueprintReadOnly, Category = "Cover")
	bool bIsEdge = false;
};

/**
 * Pure cover math. No world, no components: this is the part the automation tests lock down.
 * The cover system, the station generator and the AI all call the same functions.
 */
struct AETHERWAKEEMPIRES_API FSRCoverMath
{
	/** Classify an obstacle by its height. Too low is a step, too high is a wall, not cover. */
	static ESRCoverType ClassifyHeight(float CoverHeight, float LowMax, float HighMax)
	{
		if (CoverHeight <= KINDA_SMALL_NUMBER)
		{
			return ESRCoverType::None;
		}
		if (CoverHeight <= LowMax)
		{
			return ESRCoverType::Low;
		}
		if (CoverHeight <= HighMax)
		{
			return ESRCoverType::High;
		}
		return ESRCoverType::None;
	}

	/** Rim clearance rule for the raised standing hold at tall cover: the top of the weapon box
	 *  must sit at least Clearance centimetres above the cover rim. The live stance check and
	 *  the hold capture call this one rule. */
	static bool HasRimClearance(float WeaponTopZ, float RimTopZ, float Clearance)
	{
		return WeaponTopZ - RimTopZ >= Clearance;
	}

	/** Medium cover up to RaisedMax height uses the raised standing hold: the Marine stands at
	 *  the wall with the weapon over the rim. High cover blocks fire without a lean; taller
	 *  walls keep the low-ready crouch and also block fire. */
	static bool UsesRaisedStandingCover(float CoverHeight, float LowMax, float RaisedMax)
	{
		return CoverHeight > LowMax && CoverHeight <= RaisedMax;
	}

	/** Cover the Marine takes in the low-ready crouch stance: low cover and tall walls the raised
	 *  standing hold cannot clear. The Marine crouches behind the face and leans out past the edge. */
	static bool UsesLowReadyCover(float CoverHeight, float LowMax, float RaisedMax)
	{
		return CoverHeight > KINDA_SMALL_NUMBER && !UsesRaisedStandingCover(CoverHeight, LowMax, RaisedMax);
	}

	/** True for a wall (high cover): stood back from the face; crouched unless the raised standing
	 *  hold holds the weapon over the rim. Fire stays blocked until a lean past the side edge. */
	static bool IsTallWall(float CoverHeight, float LowMax)
	{
		return CoverHeight > LowMax;
	}

	/** Snap gap from the cover face: the base gap plus the stand-back for a wall. */
	static float StandGap(float CoverHeight, float LowMax, float BaseGap, float TallStandBack)
	{
		return IsTallWall(CoverHeight, LowMax) ? BaseGap + TallStandBack : BaseGap;
	}

	/** Heavy armor cannot vault what light armor can. */
	static bool IsVaultable(float CoverHeight, float VaultMaxHeight)
	{
		return CoverHeight > KINDA_SMALL_NUMBER && CoverHeight <= VaultMaxHeight;
	}

	/** Cover face normal must oppose the approach direction, within a cone. */
	static bool IsApproachValid(const FVector& CoverNormal, const FVector& ApproachDirection, float MaxApproachAngle)
	{
		const FVector Normal = CoverNormal.GetSafeNormal();
		const FVector Approach = ApproachDirection.GetSafeNormal();
		if (Normal.IsNearlyZero() || Approach.IsNearlyZero())
		{
			return false;
		}
		const float CosLimit = FMath::Cos(FMath::DegreesToRadians(FMath::Clamp(MaxApproachAngle, 0.0f, 180.0f)));
		return FVector::DotProduct(Approach, -Normal) >= CosLimit;
	}

	static int32 ComputeSlotCount(float HalfWidth, float Spacing)
	{
		if (HalfWidth <= KINDA_SMALL_NUMBER || Spacing <= KINDA_SMALL_NUMBER)
		{
			return 0;
		}
		return FMath::Max(1, FMath::FloorToInt((2.0f * HalfWidth) / Spacing));
	}

	/**
	 * Spread slots evenly along the cover face.
	 * Z is the cover's floor height plus the Marine's body centre height, so a snapped
	 * Marine keeps its normal stand height.
	 */
	static TArray<FSRCoverSlot> BuildSlots(const FVector& CoverOrigin, const FVector& CoverNormal, const FVector& CoverRight,
		float CoverHeight, float HalfWidth, float Spacing, float BodyCentreHeight)
	{
		TArray<FSRCoverSlot> Slots;
		const int32 Count = ComputeSlotCount(HalfWidth, Spacing);
		if (Count <= 0)
		{
			return Slots;
		}

		const FVector Right = CoverRight.GetSafeNormal();
		const FVector Normal = CoverNormal.GetSafeNormal();
		const float Step = (2.0f * HalfWidth) / static_cast<float>(Count);
		const float SlotZ = CoverOrigin.Z + BodyCentreHeight;

		Slots.Reserve(Count);
		for (int32 Index = 0; Index < Count; ++Index)
		{
			FSRCoverSlot Slot;
			Slot.Index = Index;
			const float Offset = -HalfWidth + Step * (static_cast<float>(Index) + 0.5f);
			Slot.WorldLocation = FVector(CoverOrigin.X, CoverOrigin.Y, SlotZ) + Right * Offset;
			Slot.WorldNormal = Normal;
			Slot.CoverHeight = CoverHeight;
			Slot.bIsEdge = (Index == 0 || Index == Count - 1);
			Slots.Add(Slot);
		}
		return Slots;
	}

	/**
	 * Stand point in front of the cover. The cover normal points at the Marine, so the
	 * stand point is the slot pushed along the normal by half the cover depth, the
	 * capsule radius and the snap clearance.
	 */
	static FVector SnapLocation(const FVector& SlotLocation, const FVector& SlotNormal, float FaceOffset, float CapsuleRadius, float SnapOffset)
	{
		return SlotLocation + SlotNormal.GetSafeNormal() * (FaceOffset + CapsuleRadius + SnapOffset);
	}

	/** Yaw that faces the cover. */
	static FRotator FacingRotation(const FVector& SlotNormal)
	{
		return FRotationMatrix::MakeFromX(-SlotNormal.GetSafeNormal()).Rotator();
	}
};
