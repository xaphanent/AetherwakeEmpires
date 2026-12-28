#include "Tests/SRNetTestState.h"

#include "Engine/World.h"
#include "EngineUtils.h"
#include "Game/SRShootTarget.h"
#include "Net/UnrealNetwork.h"
#include "Tests/SRNetTestSwitch.h"
#include "AetherwakeEmpires.h"

ASRNetTestState::ASRNetTestState()
{
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.TickInterval = 0.0f;
#if WITH_EDITORONLY_DATA
	bReplicates = true;
	bAlwaysRelevant = true;
	SetReplicates(true);
#endif
}

void ASRNetTestState::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);
#if WITH_EDITORONLY_DATA
	DOREPLIFETIME(ASRNetTestState, TestTarget);
	DOREPLIFETIME(ASRNetTestState, ServerSlideEnd);
	DOREPLIFETIME(ASRNetTestState, ServerSlideObservedEnd);
	DOREPLIFETIME(ASRNetTestState, bSlideObservedPoseSent);
	DOREPLIFETIME(ASRNetTestState, ServerSlideTarget);
	DOREPLIFETIME(ASRNetTestState, bSlideTargetSent);
	DOREPLIFETIME(ASRNetTestState, ServerSlideMidPose);
	DOREPLIFETIME(ASRNetTestState, ServerSlideTime);
	DOREPLIFETIME(ASRNetTestState, ServerSlideStart);
	DOREPLIFETIME(ASRNetTestState, SlideStartDelayMs);
	DOREPLIFETIME(ASRNetTestState, ServerSlideStartPath);
	DOREPLIFETIME(ASRNetTestState, ServerSlideStartReportGapCm);
	DOREPLIFETIME(ASRNetTestState, bServerSlideEndBlocked);
	DOREPLIFETIME(ASRNetTestState, ServerSlideEndShortCm);
	DOREPLIFETIME(ASRNetTestState, bServerSlideEndReachedTarget);
	DOREPLIFETIME(ASRNetTestState, bSlidePoseSent);
	DOREPLIFETIME(ASRNetTestState, bSlideStartPoseSent);
	DOREPLIFETIME(ASRNetTestState, bSlideMidPoseSent);
	DOREPLIFETIME(ASRNetTestState, bServerSlideStarted);
	DOREPLIFETIME(ASRNetTestState, bDashWatching);
	DOREPLIFETIME(ASRNetTestState, ServerVaultLanding);
	DOREPLIFETIME(ASRNetTestState, ServerDashLanding);
	DOREPLIFETIME(ASRNetTestState, bVaultPoseSent);
	DOREPLIFETIME(ASRNetTestState, bDashPoseSent);
#endif
}

ASRNetTestState* ASRNetTestState::Find(const UWorld* World)
{
	if (!World)
	{
		return nullptr;
	}
	for (TActorIterator<ASRNetTestState> It(const_cast<UWorld*>(World)); It; ++It)
	{
		return *It;
	}
	return nullptr;
}

ASRNetTestState* ASRNetTestState::GetOrSpawn(UWorld* World)
{
	if (!World || !SRIsNetTestSession())
	{
		return nullptr;
	}
	if (ASRNetTestState* Existing = Find(World))
	{
		return Existing;
	}
	if (World->GetNetMode() == NM_Client)
	{
		return nullptr;
	}
	FActorSpawnParameters Params;
	Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	return World->SpawnActor<ASRNetTestState>(ASRNetTestState::StaticClass(), FVector::ZeroVector, FRotator::ZeroRotator, Params);
}

void ASRNetTestState::SetTestTarget(ASRShootTarget* NewTarget)
{
#if WITH_EDITORONLY_DATA
	if (!HasAuthority() || !NewTarget)
	{
		return;
	}
	TestTarget = NewTarget;
	ForceNetUpdate();
#endif
}

void ASRNetTestState::SetTestState(ESRNetProjectileTestState NewState)
{
#if WITH_EDITORONLY_DATA
	if (!SRIsNetTestSession())
	{
		return;
	}
	TestState = NewState;
	if (HasAuthority() && GetNetMode() != NM_Standalone)
	{
		MulticastTestState(NewState);
	}
#endif
}

#if WITH_EDITORONLY_DATA
void ASRNetTestState::MulticastTestState_Implementation(ESRNetProjectileTestState NewState)
{
	if (!HasAuthority() && SRIsNetTestSession())
	{
		TestState = NewState;
	}
}
#endif

void ASRNetTestState::SetHostShotHitCount(int32 NewCount)
{
#if WITH_EDITORONLY_DATA
	if (!SRIsNetTestSession() || !HasAuthority())
	{
		return;
	}
	HostShotHitCount = FMath::Max(0, NewCount);
	if (GetNetMode() != NM_Standalone)
	{
		MulticastHostShotHitCount(HostShotHitCount);
	}
#endif
}

#if WITH_EDITORONLY_DATA
void ASRNetTestState::MulticastHostShotHitCount_Implementation(int32 NewCount)
{
	if (!HasAuthority() && SRIsNetTestSession())
	{
		HostShotHitCount = FMath::Max(0, NewCount);
	}
}
#endif

void ASRNetTestState::RecordTargetHit(float NewHealth)
{
#if WITH_EDITORONLY_DATA
	if (!SRIsNetTestSession())
	{
		return;
	}
	++TotalHitCount;
	if (HasAuthority() && GetNetMode() != NM_Standalone)
	{
		++HitStateSequence;
		MulticastTargetHitCount(TotalHitCount, NewHealth, HitStateSequence);
	}
#endif
}

void ASRNetTestState::RecordTargetReset(float NewHealth)
{
#if WITH_EDITORONLY_DATA
	if (!SRIsNetTestSession() || !HasAuthority())
	{
		return;
	}
	if (GetNetMode() != NM_Standalone)
	{
		// A later sequence wins over any hit message still in flight from before the reset.
		++HitStateSequence;
		MulticastTargetHitCount(TotalHitCount, NewHealth, HitStateSequence);
	}
#endif
}

#if WITH_EDITORONLY_DATA
void ASRNetTestState::MulticastTargetHitCount_Implementation(int32 NewCount, float NewHealth, int32 StateSequence)
{
	if (!SRIsNetTestSession() || HasAuthority())
	{
		return;
	}
	if (StateSequence <= LastHitStateSequence)
	{
		return;
	}
	LastHitStateSequence = StateSequence;
	TotalHitCount = FMath::Max(0, NewCount);
	if (TestTarget)
	{
		TestTarget->SetHealth(FMath::Max(0.0f, NewHealth));
	}
}
#endif

void SRTestRecordTargetHit(AActor* Target, float NewHealth)
{
#if WITH_EDITORONLY_DATA
	if (!Target || !SRIsNetTestSession())
	{
		return;
	}
	if (ASRNetTestState* State = ASRNetTestState::Find(Target->GetWorld()))
	{
		State->RecordTargetHit(NewHealth);
	}
#else
	(void)Target;
	(void)NewHealth;
#endif
}

void ASRNetTestState::SetClientBurstFinalAmmo(int32 NewAmmo)
{
#if WITH_EDITORONLY_DATA
	if (!SRIsNetTestSession())
	{
		return;
	}
	ClientBurstFinalAmmo = NewAmmo;
	if (HasAuthority() && GetNetMode() != NM_Standalone)
	{
		MulticastClientBurstFinalAmmo(NewAmmo);
	}
#endif
}

#if WITH_EDITORONLY_DATA
void ASRNetTestState::MulticastClientBurstFinalAmmo_Implementation(int32 NewAmmo)
{
	if (!HasAuthority() && SRIsNetTestSession())
	{
		ClientBurstFinalAmmo = NewAmmo;
	}
}
#endif

void ASRNetTestState::SetClientRifleFinalAmmo(int32 NewAmmo)
{
#if WITH_EDITORONLY_DATA
	if (!SRIsNetTestSession())
	{
		return;
	}
	ClientRifleFinalAmmo = NewAmmo;
	if (HasAuthority() && GetNetMode() != NM_Standalone)
	{
		MulticastClientRifleFinalAmmo(NewAmmo);
	}
#endif
}

#if WITH_EDITORONLY_DATA
void ASRNetTestState::MulticastClientRifleFinalAmmo_Implementation(int32 NewAmmo)
{
	if (!HasAuthority() && SRIsNetTestSession())
	{
		ClientRifleFinalAmmo = NewAmmo;
	}
}
#endif

void ASRNetTestState::SetServerSlideStart(const FVector& Position, float DelayMs, uint8 StartPath, float ReportedGapCm)
{
#if WITH_EDITORONLY_DATA
	ServerSlideStart = Position;
	ServerSlideEnd = FVector::ZeroVector;
	ServerSlideObservedEnd = FVector::ZeroVector;
	bSlideObservedPoseSent = false;
	ServerSlideTarget = FVector::ZeroVector;
	ServerSlideMidPose = FVector::ZeroVector;
	ServerSlideTime = -1.0f;
	SlideStartDelayMs = DelayMs;
	ServerSlideStartPath = StartPath;
	ServerSlideStartReportGapCm = ReportedGapCm;
	bServerSlideEndBlocked = false;
	ServerSlideEndShortCm = -1.0f;
	bServerSlideEndReachedTarget = false;
	bSlidePoseSent = false;
	bSlideMidPoseSent = false;
	bSlideStartPoseSent = true;
	bSlideTargetSent = false;
	bServerSlideStarted = true;
	ForceNetUpdate();
#endif
}

void ASRNetTestState::SetServerSlideEnd(const FVector& Position)
{
#if WITH_EDITORONLY_DATA
	ServerSlideEnd = Position;
	bSlidePoseSent = true;
	ForceNetUpdate();
#endif
}

void ASRNetTestState::SetServerSlideObservedEnd(const FVector& Position)
{
#if WITH_EDITORONLY_DATA
	ServerSlideObservedEnd = Position;
	bSlideObservedPoseSent = true;
	ForceNetUpdate();
#endif
}

void ASRNetTestState::SetServerSlideEndDiagnostics(bool bBlockedByWall, float ShortCm, bool bReachedTarget)
{
#if WITH_EDITORONLY_DATA
	bServerSlideEndBlocked = bBlockedByWall;
	ServerSlideEndShortCm = ShortCm;
	bServerSlideEndReachedTarget = bReachedTarget;
	ForceNetUpdate();
#endif
}

void ASRNetTestState::SetServerSlideTarget(const FVector& Position)
{
#if WITH_EDITORONLY_DATA
	ServerSlideTarget = Position;
	bSlideTargetSent = true;
	ForceNetUpdate();
#endif
}

void ASRNetTestState::SetServerSlideMid(const FVector& Position)
{
#if WITH_EDITORONLY_DATA
	ServerSlideMidPose = Position;
	bSlideMidPoseSent = true;
#endif
}

void ASRNetTestState::SetServerSlideTime(float Duration)
{
#if WITH_EDITORONLY_DATA
	ServerSlideTime = Duration;
	ForceNetUpdate();
#endif
}

void ASRNetTestState::SetServerVaultLanding(const FVector& Position)
{
#if WITH_EDITORONLY_DATA
	ServerVaultLanding = Position;
	bVaultPoseSent = true;
#endif
}

void ASRNetTestState::SetServerDashLanding(const FVector& Position)
{
#if WITH_EDITORONLY_DATA
	ServerDashLanding = Position;
	bDashPoseSent = true;
#endif
}

void ASRNetTestState::SetDashWatching(bool bNew)
{
#if WITH_EDITORONLY_DATA
	bDashWatching = bNew;
#endif
}
