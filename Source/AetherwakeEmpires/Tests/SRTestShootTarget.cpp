#include "Tests/SRTestShootTarget.h"

#include "AetherwakeEmpires.h"
#include "TimerManager.h"
#if WITH_EDITORONLY_DATA
#include "Tests/SRNetTestSwitch.h"
#endif

float ASRTestShootTarget::TakeDamage(float DamageAmount, FDamageEvent const& DamageEvent, AController* EventInstigator, AActor* DamageCauser)
{
	if (!HasAuthority() || !IsAlive() || DamageAmount <= 0.0f)
	{
		return 0.0f;
	}

#if WITH_EDITORONLY_DATA
	const bool bUseHealthFloor = MinHealthOnHit > 0.0f && SRIsNetTestSession();
#else
	const bool bUseHealthFloor = false;
#endif
	if (bUseHealthFloor)
	{
		Health = FMath::Max(MinHealthOnHit, Health - DamageAmount);
	}
	else
	{
		Health = FMath::Max(0.0f, Health - DamageAmount);
	}
#if WITH_EDITORONLY_DATA
	SRTestRecordTargetHit(this, Health);
#endif
	if (Health <= 0.0f)
	{
		SetAlive(false);
		UE_LOG(LogAetherwakeEmpires, Log, TEXT("Target %s is down."), *GetName());
		GetWorldTimerManager().SetTimer(RespawnTimer, this, &ASRTestShootTarget::Respawn, FMath::Max(0.2f, RespawnSeconds), false);
	}
	else
	{
#if WITH_EDITORONLY_DATA
		if (SRIsNetTestSession())
		{
			++HitFlashSequence;
			MulticastHitFlash(HitFlashSequence);
		}
#endif
	}

	return DamageAmount;
}
