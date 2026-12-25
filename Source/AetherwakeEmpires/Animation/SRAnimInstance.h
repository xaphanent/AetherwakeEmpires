#pragma once

#include "CoreMinimal.h"
#include "Animation/AnimInstance.h"
#include "SRTypes.h"
#include "SRAnimInstance.generated.h"

/**
 * Animation state cache for the Marine. An Animation Blueprint reads these values,
 * so the state machine stays thin and the gameplay code stays the single source of truth.
 */
UCLASS()
class AETHERWAKEEMPIRES_API USRAnimInstance : public UAnimInstance
{
	GENERATED_BODY()

public:
	virtual void NativeUpdateAnimation(float DeltaSeconds) override;

	UPROPERTY(BlueprintReadOnly, Category = "Locomotion")
	float Speed = 0.0f;

	UPROPERTY(BlueprintReadOnly, Category = "Locomotion")
	bool bSprinting = false;

	UPROPERTY(BlueprintReadOnly, Category = "Locomotion")
	bool bSliding = false;

	UPROPERTY(BlueprintReadOnly, Category = "Locomotion")
	bool bFalling = false;

	UPROPERTY(BlueprintReadOnly, Category = "Locomotion")
	bool bCrouching = false;

	UPROPERTY(BlueprintReadOnly, Category = "Combat")
	bool bAiming = false;

	UPROPERTY(BlueprintReadOnly, Category = "Combat")
	bool bReloading = false;

	UPROPERTY(BlueprintReadOnly, Category = "Combat")
	bool bFlashBlinded = false;

	UPROPERTY(BlueprintReadOnly, Category = "Cover")
	bool bInCover = false;

	UPROPERTY(BlueprintReadOnly, Category = "Cover")
	ESRCoverType CoverType = ESRCoverType::None;

	UPROPERTY(BlueprintReadOnly, Category = "Cover")
	bool bCoverCrouching = false;

	/** -1 = leaning left, +1 = leaning right. Drives the lean pose and the cover peek. */
	UPROPERTY(BlueprintReadOnly, Category = "Cover")
	float LeanAmount = 0.0f;

	/** True while the Marine holds a catalog or legacy weapon. */
	UPROPERTY(BlueprintReadOnly, Category = "Weapon")
	bool bWeaponHeld = false;

	UPROPERTY(BlueprintReadOnly, Category = "Weapon")
	ESRWeaponFamily WeaponFamily = ESRWeaponFamily::Rifle;

	UPROPERTY(BlueprintReadOnly, Category = "Weapon")
	ESRArmorTier WeaponClass = ESRArmorTier::Medium;

	/** Current held weapon pose name, for example Locomotion_Run_Rifle or Cover_Crouching_Shotgun. */
	UPROPERTY(BlueprintReadOnly, Category = "Weapon")
	ESRWeaponHeldPose WeaponPose = ESRWeaponHeldPose::Idle;

	UPROPERTY(BlueprintReadOnly, Category = "Weapon")
	FString WeaponPoseName;

};
