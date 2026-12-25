#include "Animation/SRAnimInstance.h"

#include "Cover/SRCoverComponent.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "Player/SRMarineCharacter.h"
#include "Weapons/SRWeaponAnimComponent.h"
#include "Weapons/SRWeaponBase.h"
#include "Weapons/SRWeaponCatalog.h"

void USRAnimInstance::NativeUpdateAnimation(float DeltaSeconds)
{
	Super::NativeUpdateAnimation(DeltaSeconds);

	ASRMarineCharacter* Marine = Cast<ASRMarineCharacter>(TryGetPawnOwner());
	if (!Marine)
	{
		return;
	}

	Speed = Marine->GetVelocity().Size();
	bSprinting = Marine->IsSprinting();
	bSliding = Marine->IsSliding();
	bAiming = Marine->IsAiming();
	bFlashBlinded = Marine->IsFlashBlinded();
	bCrouching = Marine->bIsCrouched;

	if (const UCharacterMovementComponent* Move = Marine->GetCharacterMovement())
	{
		bFalling = Move->IsFalling();
	}

	bWeaponHeld = false;
	WeaponPoseName.Reset();
	if (const ASRWeaponBase* Weapon = Marine->GetEquippedWeapon())
	{
		bReloading = Weapon->IsReloading();
		bWeaponHeld = true;
		WeaponFamily = Weapon->GetStats().WeaponFamily;
		WeaponClass = Weapon->GetStats().WeaponClass;
		if (const USRWeaponAnimComponent* WeaponAnim = Weapon->GetWeaponAnim())
		{
			WeaponPose = WeaponAnim->GetCurrentPose();
			WeaponPoseName = WeaponAnim->GetCurrentPoseName();
		}
	}

	if (const USRCoverComponent* Cover = Marine->GetCoverComponent())
	{
		bInCover = Cover->IsInCover();
		CoverType = Cover->GetCoverType();
		LeanAmount = Cover->GetLeanAmount();
	}

	bCoverCrouching = Marine->IsCrouchingForCover();
}
