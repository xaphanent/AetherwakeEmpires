#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "Weapons/SRWeaponCatalog.h"
#include "Weapons/SRWeaponMountHelper.h"
#include "SRWeaponAnimComponent.generated.h"

class ASRWeaponBase;

/**
 * Code-driven holding animation for every weapon. It drives the weapon mount through
 * locomotion bobs, reload dips, and standing/crouching cover poses. This works without
 * an AnimBlueprint, and the pose state is mirrored to USRAnimInstance for future clips.
 */
UCLASS(ClassGroup = (Weapon), meta = (BlueprintSpawnableComponent))
class AETHERWAKEEMPIRES_API USRWeaponAnimComponent : public UActorComponent
{
	GENERATED_BODY()

public:
	USRWeaponAnimComponent();

	virtual void BeginPlay() override;
	virtual void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction) override;

	void RefreshProfile();
	/** Clear the hand-bone calibration so the next tick calibrates for the new holder or mesh. */
	void ResetMountCache() { MountCache.Reset(); }
	const FSRWeaponAnimProfile& GetProfile() const { return Profile; }

	ESRWeaponHeldPose GetCurrentPose() const { return CurrentPose; }
	FString GetCurrentPoseName() const;
	FVector GetLastAppliedLocationOffset() const { return LastLocationOffset; }
	FRotator GetLastAppliedRotationOffset() const { return LastRotationOffset; }
	int32 GetPoseUpdateCount() const { return PoseUpdateCount; }
	int32 GetPoseChangeCount() const { return PoseChangeCount; }

	/** Sample one holding pose for tools and tests. All offsets are in cm and degrees. */
	static void SamplePose(
		const FSRWeaponAnimProfile& InProfile,
		ESRWeaponHeldPose Pose,
		float TimeSeconds,
		float SpeedRatio,
		float LeanAmount,
		float ReloadAlpha,
		float AdsAlpha,
		bool bCrouched,
		FVector& OutLocationOffset,
		FRotator& OutRotationOffset);

private:
	TWeakObjectPtr<ASRWeaponBase> OwningWeapon;
	FSRWeaponAnimProfile Profile;
	FSRWeaponMountCache MountCache;
	ESRWeaponHeldPose CurrentPose = ESRWeaponHeldPose::Idle;
	FVector LastLocationOffset = FVector::ZeroVector;
	FRotator LastRotationOffset = FRotator::ZeroRotator;
	int32 PoseUpdateCount = 0;
	int32 PoseChangeCount = 0;
};
