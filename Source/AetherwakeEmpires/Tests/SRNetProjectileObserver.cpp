#include "Tests/SRNetProjectileObserver.h"
#include "Tests/SRMarineTestComponent.h"
#include "Tests/SRNetTestSwitch.h"
#include "Tests/SRNetTestState.h"

#include "Game/SRShootTarget.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerInput.h"
#include "GameFramework/PlayerState.h"
#include "Components/InputComponent.h"
#include "Engine/NetConnection.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "InputCoreTypes.h"
#include "Kismet/GameplayStatics.h"
#include "Kismet/KismetSystemLibrary.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Player/SRMarineCharacter.h"
#include "SRTunables.h"
#include "AetherwakeEmpires.h"
#include "Tests/SRTestInput.h"
#include "Tests/SRTestWeapons.h"
#include "TimerManager.h"
#include "Weapons/SRImpactEffect.h"
#include "Weapons/SRProjectile.h"
#include "Weapons/SRRifle.h"
#include "Weapons/SRWeaponBase.h"

namespace
{
	ASRNetTestState* ObserverGetTargetTestState(const ASRShootTarget* Target)
	{
		return Target ? ASRNetTestState::Find(Target->GetWorld()) : nullptr;
	}

	int32 SRGetTargetClientDownTransitions(const ASRShootTarget* Target)
	{
		return Target ? Target->GetClientDownTransitionCount() : 0;
	}

	int32 SRGetHitFlashShownCount(const ASRShootTarget* Target)
	{
		return Target ? Target->GetHitFlashShownCount() : 0;
	}

	int32 SRGetHitFlashReceivedCount(const ASRShootTarget* Target)
	{
		return Target ? Target->GetHitFlashReceivedCount() : 0;
	}

	bool SRHasHitFlashReceivedNumber(const ASRShootTarget* Target, int32 Number)
	{
		return Target && Target->HasHitFlashReceivedNumber(Number);
	}

	bool SRHasHitFlashShownNumber(const ASRShootTarget* Target, int32 Number)
	{
		return Target && Target->HasHitFlashShownNumber(Number);
	}

	int32 SRGetHitFlashMissedCount(const ASRShootTarget* Target)
	{
		return Target ? Target->GetHitFlashMissedCount() : 0;
	}

	int32 SRGetHitFlashLastSeen(const ASRShootTarget* Target)
	{
		return Target ? Target->GetHitFlashLastSeen() : 0;
	}

	ESRNetProjectileTestState SRGetTargetProjectileState(const ASRShootTarget* Target)
	{
		const ASRNetTestState* State = ObserverGetTargetTestState(Target);
		return State ? State->GetTestState() : ESRNetProjectileTestState::Idle;
	}

	int32 SRGetTargetClientBurstFinalAmmo(const ASRShootTarget* Target)
	{
		const ASRNetTestState* State = ObserverGetTargetTestState(Target);
		return State ? State->GetClientBurstFinalAmmo() : -1;
	}

	int32 SRGetTargetClientRifleFinalAmmo(const ASRShootTarget* Target)
	{
		const ASRNetTestState* State = ObserverGetTargetTestState(Target);
		return State ? State->GetClientRifleFinalAmmo() : -1;
	}

	int32 SRGetTargetHostShotHitCount(const ASRShootTarget* Target)
	{
		const ASRNetTestState* State = ObserverGetTargetTestState(Target);
		return State ? State->GetHostShotHitCount() : 0;
	}

	int32 SRGetTargetTotalHitCount(const ASRShootTarget* Target)
	{
#if WITH_EDITORONLY_DATA
		const ASRNetTestState* State = ObserverGetTargetTestState(Target);
		return State ? State->GetTotalHitCount() : 0;
#else
		return 0;
#endif
	}

	float SRBurstBaselineHealth(const ASRShootTarget* Target, float TargetHealthBefore)
	{
		const float TargetMaxHealth = Target && Target->MaxHealth > 0.0f ? Target->MaxHealth : 100.0f;
		return FMath::Max(FMath::Max(0.0f, TargetHealthBefore), TargetMaxHealth);
	}

	int32 SRMinimumHitsToDrop(float BaselineHealth, float Damage)
	{
		if (!(BaselineHealth > 0.0f) || !(Damage > 0.0f))
		{
			return 1;
		}
		return FMath::Max(1, FMath::CeilToInt(BaselineHealth / Damage));
	}

	float SRGetTargetHitReactPeakPitch(const ASRShootTarget* Target)
	{
#if WITH_EDITORONLY_DATA
		return Target ? Target->GetHitReactPeakPitch() : 0.0f;
#else
		return 0.0f;
#endif
	}

	void SRResetTargetHitReactPeakPitch(ASRShootTarget* Target)
	{
#if WITH_EDITORONLY_DATA
		if (Target)
		{
			Target->ResetHitReactPeakPitch();
		}
#endif
	}

	static constexpr float HostShotRockMinDegrees = 1.0f;
	static constexpr float HostShotRockMaxDegrees = 15.0f;
	static constexpr float RifleMissPitchOffsetDeg = 30.0f;
	static constexpr float RifleMissYawOffsetDeg = 20.0f;
	static constexpr float MissSettleSeconds = 1.5f;
	static constexpr float FirstMissSettleSeconds = 4.0f;
	static constexpr float MissImpactWaitSeconds = 20.0f;
	static constexpr float HostUpdateWaitSeconds = 20.0f;
	static constexpr float RifleHandshakeTimeoutSeconds = 60.0f;

	struct FHostFlashStatus
	{
		int32 Baseline = -1;
		bool bFirstReceived = false;
		bool bFirstShown = false;

		bool HasBaseline() const { return Baseline >= 0; }
		bool HasReceived() const { return HasBaseline() && bFirstReceived; }
		bool HasShown() const { return HasBaseline() && bFirstShown; }
	};

	FHostFlashStatus SRGetHostFlashStatus(const ASRShootTarget* Target)
	{
		FHostFlashStatus Status;
		Status.Baseline = Target ? Target->GetHostFlashBaseline() : -1;
		if (Status.Baseline < 0)
		{
			return Status;
		}
		Status.bFirstReceived = SRHasHitFlashReceivedNumber(Target, Status.Baseline + 1);
		Status.bFirstShown = SRHasHitFlashShownNumber(Target, Status.Baseline + 1);
		return Status;
	}

}

ASRNetProjectileObserver::ASRNetProjectileObserver()
{
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.TickInterval = 0.0f;
}

APlayerController* ASRNetProjectileObserver::FindLocalController() const
{
	UWorld* World = GetWorld();
	if (!World)
	{
		return nullptr;
	}
	for (FConstPlayerControllerIterator It = World->GetPlayerControllerIterator(); It; ++It)
	{
		APlayerController* PC = It->Get();
		if (PC && PC->IsLocalController() && PC->GetLocalPlayer() != nullptr)
		{
			return PC;
		}
	}
	return nullptr;
}

ASRMarineCharacter* ASRNetProjectileObserver::FindLocalMarine() const
{
	APlayerController* LocalPC = FindLocalController();
	return LocalPC ? Cast<ASRMarineCharacter>(LocalPC->GetPawn()) : nullptr;
}

void ASRNetProjectileObserver::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);

	if (bFinished)
	{
		return;
	}

	TotalTime += DeltaSeconds;

	// A lost host must not turn this run into a local game that passes on its own.
	if (GetNetMode() == NM_Standalone)
	{
		Check(false, TEXT("client is connected to the host"), TEXT("standalone, the host connection is gone"));
		Finish();
		return;
	}

	if (!Marine)
	{
		Marine = FindLocalMarine();
	}
	if (!Marine)
	{
		if (TotalTime > 20.0f)
		{
			Check(false, TEXT("client pawn"), TEXT("no pawn after 20 s"));
			Finish();
		}
		return;
	}

	// Single-shot variant: one round, fired only after the server confirms it holds this aim.
	if (!bSingleShotChecked)
	{
		bSingleShotChecked = true;
		bSingleShot = FParse::Param(FCommandLine::Get(), TEXT("SRSingleShot"));
	}
	if (!bSwitchAfterShotChecked)
	{
		bSwitchAfterShotChecked = true;
		bSwitchAfterShot = FParse::Param(FCommandLine::Get(), TEXT("SRSwitchAfterShot"));
	}
	if (!bMissChecked)
	{
		bMissChecked = true;
		bMissAll = FParse::Param(FCommandLine::Get(), TEXT("SRMissAll"));
		bMissOne = FParse::Param(FCommandLine::Get(), TEXT("SRMissOne"))
			|| FParse::Param(FCommandLine::Get(), TEXT("SRRockingMiss"))
			|| FParse::Param(FCommandLine::Get(), TEXT("SRFlyingMiss")) || bMissAll;
		bExactAim = FParse::Param(FCommandLine::Get(), TEXT("SRExactAim"))
			|| FParse::Param(FCommandLine::Get(), TEXT("SRNoSpread"));
		bRapidRePress = FParse::Param(FCommandLine::Get(), TEXT("SRRapidRePress"));
		bForceRifleMiss = FParse::Param(FCommandLine::Get(), TEXT("SRRifleMiss"));
		UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[NetProjectileObserve] %s%s%s"),
			bExactAim ? TEXT("mode: spread off, exact-aim checks") : TEXT("mode: normal game spread, spread-aware checks"),
			bRapidRePress ? TEXT(", rapid release and re-press") : TEXT(""),
			bForceRifleMiss ? TEXT(", forced rifle miss") : TEXT(""));
	}
	// Optional simulated latency. -SRLag=100 delays the client's outgoing packets by 100 ms.
	if (!bLagApplied && GetNetMode() == NM_Client)
	{
		bLagApplied = true;
		int32 RequestedLag = 0;
		if (FParse::Value(FCommandLine::Get(), TEXT("SRLag="), RequestedLag) && RequestedLag > 0)
		{
			if (APlayerController* LagPC = FindLocalController())
			{
				AppliedLagMs = RequestedLag;
				const FString LagReply = LagPC->ConsoleCommand(FString::Printf(TEXT("Net PktLag=%d"), RequestedLag));
				LagPC->ConsoleCommand(FString::Printf(TEXT("Net PktLagVariance=%d"), FMath::Max(1, RequestedLag / 4)));
				// Optional packet loss, so a run can test lost packets and not only delay.
				int32 RequestedLoss = 0;
				if (FParse::Value(FCommandLine::Get(), TEXT("SRLoss="), RequestedLoss) && RequestedLoss > 0)
				{
					LagPC->ConsoleCommand(FString::Printf(TEXT("Net PktLoss=%d"), RequestedLoss));
					UE_LOG(LogAetherwakeEmpires, Log, TEXT("[NetProjectileObserve] client packet loss %d percent"), RequestedLoss);
				}
				UE_LOG(LogAetherwakeEmpires, Log, TEXT("[NetProjectileObserve] client latency %d ms: %s"),
					RequestedLag, *LagReply.TrimStartAndEnd());
			}
		}
	}

	if (bSingleShot)
	{
		TickSingleShot();
		return;
	}

	if (!Weapon.IsValid())
	{
		Weapon = Marine->GetEquippedWeapon();
		if (!Weapon.IsValid())
		{
			return;
		}
	}
	if (ASRWeaponBase* Gun = Weapon.Get())
	{
		SRSetTestSpreadEnabled(Gun, !bExactAim);
		if (!bExactAim)
		{
			SRSetTestSpreadStream(Gun, 20261218);
		}
	}

	if (UWorld* World = GetWorld())
	{
		const bool bObservingOwnBurst = bFired && !bMainChecksDone;
		for (TActorIterator<ASRProjectile> It(World); It; ++It)
		{
			if (bObservingOwnBurst && It->GetOwner() == Marine)
			{
				bSawOwnBurstBolt = true;
			}
		}
		// The impact actor lives for only 0.12 s, so a client frame hitch can miss it even
		// after the reliable multicast runs. The multicast latches a successful local spawn
		// count, so accept only the live actor or that spawn latch as pass evidence.
		// LastHitTime and the replicated server count stay diagnostics only.
		if (bObservingOwnBurst && Weapon.IsValid())
		{
			ASRWeaponBase* EquippedWeaponNow = Marine ? Marine->GetEquippedWeapon() : nullptr;
			const float HitTimeNow = Weapon->GetLastHitTime();
			const int32 ImpactCountNow = Weapon->GetProjectileImpactCount();
			const int32 SpawnCountNow = Weapon->GetProjectileImpactSpawnCount();
			if (!bLoggedImpactWatchStart)
			{
				bLoggedImpactWatchStart = true;
				LastLoggedImpactCount = WeaponImpactCountBefore;
				LastLoggedImpactSpawnCount = WeaponImpactSpawnCountBefore;
				LastLoggedImpactHitTime = WeaponLastHitTimeBefore;
				UE_LOG(LogAetherwakeEmpires, Warning,
					TEXT("[NetProjectileObserve] impact watch start: weapon=%s path=%s equipped=%s same=%d owner=%s netMode=%d auth=%d localRole=%d remoteRole=%d lastHit=%.3f count=%d spawn=%d baselineHit=%.3f baselineCount=%d baselineSpawn=%d t=%.3f"),
					*Weapon->GetName(), *Weapon->GetPathName(), EquippedWeaponNow ? *EquippedWeaponNow->GetName() : TEXT("none"),
					EquippedWeaponNow == Weapon.Get() ? 1 : 0, Weapon->GetOwner() ? *Weapon->GetOwner()->GetName() : TEXT("none"),
					static_cast<int32>(GetWorld()->GetNetMode()), Weapon->HasAuthority() ? 1 : 0,
					static_cast<int32>(Weapon->GetLocalRole()), static_cast<int32>(Weapon->GetRemoteRole()),
					HitTimeNow, ImpactCountNow, SpawnCountNow, WeaponLastHitTimeBefore, WeaponImpactCountBefore, WeaponImpactSpawnCountBefore, TotalTime);
			}
			if (EquippedWeaponNow != Weapon.Get() && !bLoggedWeaponMismatch)
			{
				bLoggedWeaponMismatch = true;
				UE_LOG(LogAetherwakeEmpires, Warning,
					TEXT("[NetProjectileObserve] impact watch weapon mismatch: watched=%s equipped=%s t=%.3f"),
					*Weapon->GetName(), EquippedWeaponNow ? *EquippedWeaponNow->GetName() : TEXT("none"), TotalTime);
			}
			if (SpawnCountNow > WeaponImpactSpawnCountBefore)
			{
				bSawImpactEffectSpawned = true;
			}
			if (ImpactCountNow != LastLoggedImpactCount || SpawnCountNow != LastLoggedImpactSpawnCount
				|| HitTimeNow > LastLoggedImpactHitTime + 0.0001f)
			{
				UE_LOG(LogAetherwakeEmpires, Warning,
					TEXT("[NetProjectileObserve] impact state: weapon=%s equippedSame=%d lastHit %.3f to %.3f, count %d to %d, spawn %d to %d, sawSpawn=%d t=%.3f"),
					*Weapon->GetName(), EquippedWeaponNow == Weapon.Get() ? 1 : 0, LastLoggedImpactHitTime, HitTimeNow,
					LastLoggedImpactCount, ImpactCountNow, LastLoggedImpactSpawnCount, SpawnCountNow, bSawImpactEffectSpawned ? 1 : 0, TotalTime);
				LastLoggedImpactCount = ImpactCountNow;
				LastLoggedImpactSpawnCount = SpawnCountNow;
				LastLoggedImpactHitTime = HitTimeNow;
			}
			const bool bDiagnosticSignal = HitTimeNow > WeaponLastHitTimeBefore + 0.0001f
				|| ImpactCountNow > WeaponImpactCountBefore;
			if (bDiagnosticSignal && !bSawImpactEffectSpawned && !bMissAll)
			{
				UE_LOG(LogAetherwakeEmpires, Log,
					TEXT("[NetProjectileObserve] client impact diagnostic signal only: last hit time %.3f after %.3f, server count %d after %d, spawn count %d after %d"),
					HitTimeNow, WeaponLastHitTimeBefore, ImpactCountNow, WeaponImpactCountBefore,
					SpawnCountNow, WeaponImpactSpawnCountBefore);
			}
		}
		for (TActorIterator<ASRImpactEffect> It(World); It; ++It)
		{
			if (bObservingOwnBurst && Weapon.IsValid() && It->GetOwner() == Weapon.Get())
			{
				if (!bSawImpactActor)
				{
					UE_LOG(LogAetherwakeEmpires, Warning,
						TEXT("[NetProjectileObserve] impact actor seen: weapon=%s effect=%s owner=%s netMode=%d t=%.3f"),
						*Weapon->GetName(), *It->GetName(), It->GetOwner() ? *It->GetOwner()->GetName() : TEXT("none"),
						static_cast<int32>(World->GetNetMode()), TotalTime);
				}
				bSawImpactActor = true;
			}
		}
		bSawImpact = bSawImpactActor || bSawImpactEffectSpawned;
	}

	// The client's copy of the board gets the same damage from the server.
	if (Target.IsValid() && bFired)
	{
		const float SeenHealth = Target->GetHealth();
		LowestTargetHealthSeen = bHealthSampled ? FMath::Min(LowestTargetHealthSeen, SeenHealth) : SeenHealth;
		bHealthSampled = true;
		// The board dies on the server and falls here on the replicated death.
		const float PitchNow = Target->GetPivotPitch();
		const bool bDownNow = !Target->IsAlive() || SeenHealth <= 0.0f;
		LowestPitchSeen = FMath::Min(LowestPitchSeen, PitchNow);

				// Count alive transitions latched by normal target replication, not frame samples.
		// Under loss the kill and respawn can arrive in the same frame; the target still
		// records both changes and plays the fall before the rise.
		const int32 TargetDownTransitions = SRGetTargetClientDownTransitions(Target.Get());
		while (TargetDowns < TargetDownTransitions)
		{
			++TargetDowns;
			if (TargetDowns == 2)
			{
				ServerKillFallPitch = 90.0f;
				bSawServerKill = false;
				ServerRiseStartTime = -1.0;
				RespawnRisePitch = -90.0f;
				bSawStandUp = false;
				UE_LOG(LogAetherwakeEmpires, Log, TEXT("[NetProjectile] server kill seen on the client at utc %lld"),
					FDateTime::UtcNow().GetTicks());
			}
		}
		bWasDown = bDownNow;

		// The white hit flash is a reliable multicast, but it can arrive late under loss, so
		// watch for it every frame.
		const bool bFlashingNow = Target->IsFlashing();
		if (bFlashingNow && !bWasFlashing)
		{
			FlashStartTime = TotalTime;
		}
		else if (!bFlashingNow && bWasFlashing)
		{
			LongestFlash = FMath::Max(LongestFlash, TotalTime - FlashStartTime);
		}
		bWasFlashing = bFlashingNow;
		// Count the flashes the board actually showed, not queued messages still waiting.
		FlashCount = SRGetHitFlashShownCount(Target.Get());

		if (!bSingleShot)
		{
			const ESRNetProjectileTestState TestState = SRGetTargetProjectileState(Target.Get());
				const bool bTargetLiveAt100 = Target->IsAlive() && Target->GetHealth() > 0.0f
					&& FMath::IsNearlyEqual(Target->GetHealth(), 100.0f, 0.5f)
					&& FMath::Abs(Target->GetPivotPitch()) <= 0.1f;
				if (TestState == ESRNetProjectileTestState::RifleBoardReady && bTargetLiveAt100)
				{
					bSawRifleBoardReady = true;
				}
			if (!bLoggedTestState || TestState != LastLoggedTestState)
			{
				LastLoggedTestState = TestState;
				bLoggedTestState = true;
				UE_LOG(LogAetherwakeEmpires, Warning,
					TEXT("[NetProjectile] client sees test state %s at utc %lld, health %.0f, alive %d, pitch %.1f, shown %d, received %d, missed %d"),
					SRNetProjectileTestStateName(TestState), FDateTime::UtcNow().GetTicks(), Target->GetHealth(), Target->IsAlive() ? 1 : 0,
					Target->GetPivotPitch(), SRGetHitFlashShownCount(Target.Get()),
					SRGetHitFlashReceivedCount(Target.Get()), SRGetHitFlashMissedCount(Target.Get()));
			}
		}

		if (!bTargetDied && bDownNow)
		{
			bTargetDied = true;
			HealthAtDeath = Target->IsAlive() ? SeenHealth : 0.0f;
		}
		if (bTargetDied && TargetDowns == 1 && !Target->IsAlive())
		{
			// A dead board has zero health even if the final health=0 update was lost.
			HealthAtDeath = 0.0f;
		}
		// Count this burst's board hits every frame up to the server kill from the reliable
		// total hit count. Respawn does not reset that total, and lost health updates cannot
		// hide a hit. The later server kill and host shot must not raise this burst's count.
		if (TargetDowns <= 1)
		{
			const int32 ReliableHits = FMath::Max(0, SRGetTargetTotalHitCount(Target.Get()) - OwnBurstHitBaseline);
			const float ProjectileDamage = FMath::Max(USRTunables::Get().ProjectileDamage, 1.0f);
			const float BaselineHealth = SRBurstBaselineHealth(Target.Get(), TargetHealthBefore);
			const int32 DropHits = FMath::CeilToInt(FMath::Max(0.0f, BaselineHealth - LowestTargetHealthSeen) / ProjectileDamage);
			OwnBurstBoardHits = FMath::Max(OwnBurstBoardHits, FMath::Max(ReliableHits, DropHits));
		}
		bSawFall |= bTargetDied && PitchNow <= -80.0f;
		// Tell the host when the board is upright again after its own kill, so the host
		// does not send the server kill before the client can see this respawn.
		if (TargetDowns == 1 && Target->IsAlive() && PitchNow >= -0.1f && !bOwnRespawnReported && Marine)
		{
			bOwnRespawnReported = true;
			if (USRMarineTestComponent* Test = Marine->FindComponentByClass<USRMarineTestComponent>())
			{
				Test->Server_TestClientFirstRespawnSeen();
			}
		}

		if (TargetDowns >= 2)
			{
				ServerKillFallPitch = FMath::Min(ServerKillFallPitch, PitchNow);
				bSawServerKill |= PitchNow <= -89.9f;
				if (Target->IsAlive())
				{
					if (ServerRiseStartTime < 0.0)
					{
						ServerRiseStartTime = TotalTime;
						UE_LOG(LogAetherwakeEmpires, Log, TEXT("[NetProjectile] respawn alive seen on the client at utc %lld, pitch %.1f"),
							FDateTime::UtcNow().GetTicks(), PitchNow);
					}
					RespawnRisePitch = FMath::Max(RespawnRisePitch, PitchNow);
					const bool bRespawnReady = bSawServerKill;
					if (bRespawnReady && !bSawStandUp && PitchNow >= -0.1f)
					{
						RiseSeenSeconds = TotalTime - ServerRiseStartTime;
						UE_LOG(LogAetherwakeEmpires, Log, TEXT("[NetProjectile] upright seen on the client at utc %lld, %.2f s after the first alive sample"),
							FDateTime::UtcNow().GetTicks(), RiseSeenSeconds);
					}
					if (bRespawnReady && !bSawStandUp && PitchNow >= -0.1f)
					{
						bSawStandUp = true;
						// Open the host shot rock window after the respawn stands upright.
						HostShotRockPitch = 0.0f;
						SRResetTargetHitReactPeakPitch(Target.Get());
					}
					if (bSawStandUp)
					{
						HostShotRockPitch = FMath::Max(HostShotRockPitch, FMath::Max(0.0f, -PitchNow));
						HostShotRockPitch = FMath::Max(HostShotRockPitch, SRGetTargetHitReactPeakPitch(Target.Get()));
					}
				}
			}
		}

	APlayerController* PC = Cast<APlayerController>(Marine->GetController());
	const FVector Spot(-700.0f, 0.0f, 98.0f);
	auto HoldAimOnBoard = [this, PC](bool bOffBoard)
	{
		if (!PC || !Target.IsValid())
		{
			return;
		}
		const FRotator Held = (Target->GetActorLocation() + FVector(0.0f, 0.0f, 60.0f)
			- Marine->GetPawnViewLocation()).Rotation();
		PC->ClientSetRotation(bOffBoard ? FRotator(Held.Pitch + 30.0f, Held.Yaw + 20.0f, 0.0f)
			: FRotator(Held.Pitch, Held.Yaw, 0.0f), true);
	};
	// Targeted input diagnostics: show why a simulated press does or does not reach the fire action.
	auto LogPressInputState = [this, PC](const TCHAR* Label)
	{
		if (!PC || !Marine)
		{
			return;
		}
		UInputComponent* PCInput = PC->FindComponentByClass<UInputComponent>();
		UInputComponent* PawnInput = Marine->FindComponentByClass<UInputComponent>();
		const AController* PawnOwner = Marine->GetController();
		ASRMarineCharacter* CurrentLocal = FindLocalMarine();
		UE_LOG(LogAetherwakeEmpires, Warning,
			TEXT("[NetProjectileObserve] %s: t=%.2f frame=%llu ctx=%d mapReady=%d local=%d marineLocal=%d marineAuth=%d pawn=%s localPawn=%s samePawn=%d pawnOwner=%s ownerIsPC=%d playerInput=%d pcIC=%d pcActive=%d pcReg=%d pawnIC=%d pawnActive=%d pawnReg=%d keyDown=%d fireSeq=%d worldTime=%.3f"),
			Label, TotalTime, (uint64)GFrameCounter, Marine->IsInputContextReady() ? 1 : 0,
			Marine->IsInputMappingReady() ? 1 : 0, PC->IsLocalController() ? 1 : 0,
			Marine->IsLocallyControlled() ? 1 : 0, Marine->HasAuthority() ? 1 : 0,
			*Marine->GetName(), CurrentLocal ? *CurrentLocal->GetName() : TEXT("none"), CurrentLocal == Marine ? 1 : 0,
			PawnOwner ? *PawnOwner->GetName() : TEXT("none"), PawnOwner == PC ? 1 : 0, PC->PlayerInput ? 1 : 0,
			PCInput ? 1 : 0, PCInput && PCInput->IsActive() ? 1 : 0, PCInput && PCInput->IsRegistered() ? 1 : 0,
			PawnInput ? 1 : 0, PawnInput && PawnInput->IsActive() ? 1 : 0, PawnInput && PawnInput->IsRegistered() ? 1 : 0,
			PC->IsInputKeyDown(EKeys::LeftMouseButton) ? 1 : 0, Marine->GetClientFireSeq(),
			GetWorld() ? GetWorld()->GetTimeSeconds() : -1.0f);
	};
	// Both the normal burst and the one-miss case use the same release-then-press retry
	// when the first simulated press leaves the local fire action at its old sequence.
	auto RetryIgnoredFirePress = [this, PC, &HoldAimOnBoard, &LogPressInputState](const TCHAR* Context, bool bRestartHold)
	{
		if (!bFireRetryReleaseSent)
		{
			const FString Label = FString::Printf(TEXT("%s first fire press ignored, releasing for retry"), Context);
			LogPressInputState(*Label);
			SRTestInput::SendKey(PC, EKeys::LeftMouseButton, false);
			const FString Released = FString::Printf(TEXT("%s retry release sent"), Context);
			LogPressInputState(*Released);
			bFireRetryReleaseSent = true;
			if (!bFireRetryLogged)
			{
				bFireRetryLogged = true;
				UE_LOG(LogAetherwakeEmpires, Warning,
					TEXT("[NetProjectileObserve] first fire press did not start the fire action; releasing and pressing again"));
			}
		}
		else
		{
			HoldAimOnBoard(bMissAll);
			++ClientFirePressAttempts;
			const FString Sending = FString::Printf(TEXT("%s retry press send"), Context);
			LogPressInputState(*Sending);
			SRTestInput::SendKey(PC, EKeys::LeftMouseButton, true);
			const FString Sent = FString::Printf(TEXT("%s retry press sent"), Context);
			LogPressInputState(*Sent);
			bFireRetryReleaseSent = false;
			if (bRestartHold)
			{
				FireTime = TotalTime;
			}
		}
		LastFirePressTime = TotalTime;
	};
	if (Marine && bFired && !bLoggedFireSeqStarted && Marine->GetClientFireSeq() != ClientFireSeqBeforePress)
	{
		bLoggedFireSeqStarted = true;
		LogPressInputState(TEXT("fire action observed after client press"));
	}

	if (!bFired)
	{
		if (PC && FVector::Dist2D(Marine->GetActorLocation(), Spot) < 250.0f)
		{
			// Give possession and the input mapping a moment, or the key does nothing.
			if (ArrivedTime < 0.0f)
			{
				ArrivedTime = TotalTime;
				return;
			}
							if (TotalTime - ArrivedTime < 1.0f)
				{
					return;
				}
				// Wait for the local Enhanced Input context to be active, or the first simulated press does nothing.
				if (!Marine->IsInputContextReady())
				{
					if (!bLoggedInputContextWait)
					{
						bLoggedInputContextWait = true;
						LogPressInputState(TEXT("waiting for input context before first press"));
					}
					return;
				}
				if (!bLoggedInputContextReady)
				{
					bLoggedInputContextReady = true;
					LogPressInputState(TEXT("input context ready before first press"));
				}

				// Aim at the middle board. The aim also goes with the fire RPC.
			if (!Target.IsValid())
			{
				if (UWorld* World = GetWorld())
				{
					// The same choice the host makes: the board closest to Y=0, which is unique here.
					// Under host-link loss some boards can arrive late, so wait until the Y=0 board
					// is present instead of locking onto a distant board.
					Target = nullptr;
					float BestY = 100000.0f;
					for (TActorIterator<ASRShootTarget> It(World); It; ++It)
					{
						const float AbsY = FMath::Abs(It->GetActorLocation().Y);
						if (AbsY < BestY)
						{
							BestY = AbsY;
							Target = *It;
						}
					}
					if (BestY > 5.0f)
					{
						Target = nullptr;
					}
					if (Target.IsValid())
					{
						const FVector Where = Target->GetActorLocation();
						UE_LOG(LogAetherwakeEmpires, Log, TEXT("[NetProjectile] client watches board %s at X %.0f Y %.0f Z %.0f"),
							*Target->GetActorNameOrLabel(), Where.X, Where.Y, Where.Z);
					}
				}
				if (!Target.IsValid())
				{
					return;
				}
			}

			// Hold the aim every frame up to the press. The controller rebuilds its own rotation
			// from the camera each tick, so an aim written once is gone by the time the trigger
			// is pulled, and the first round then leaves with whatever the camera pointed at.
			HoldAimOnBoard(bMissAll);

			{
				// The reported ping shows how much delay the link really has.
				if (PC->PlayerState)
				{
					UE_LOG(LogAetherwakeEmpires, Log, TEXT("[NetProjectileObserve] ping at fire %d ms (lag setting %d ms)"),
						FMath::RoundToInt(PC->PlayerState->GetPingInMilliseconds()), AppliedLagMs);
				}
				// Aim from the pawn's own eye on the press frame, the same point the weapon fires
				// from. The cached camera point of view can still hold the pre-teleport place, and
				// an aim taken from it sends the bolts a metre or so beside the board.
				if (Target.IsValid())
				{
					const FRotator Aim = (Target->GetActorLocation() + FVector(0.0f, 0.0f, 60.0f)
						- Marine->GetPawnViewLocation()).Rotation();
					PC->SetControlRotation(bMissAll ? FRotator(Aim.Pitch + 30.0f, Aim.Yaw + 20.0f, 0.0f)
						: FRotator(Aim.Pitch, Aim.Yaw, 0.0f));
				}
				AmmoBefore = Weapon->GetCurrentAmmo();
				WeaponLastHitTimeBefore = Weapon->GetLastHitTime();
				WeaponImpactCountBefore = Weapon->GetProjectileImpactCount();
				WeaponImpactSpawnCountBefore = Weapon->GetProjectileImpactSpawnCount();
				// Read the board health at the press, so this copy reports the same baseline
				// the server does.
				if (Target.IsValid())
				{
					TargetHealthBefore = Target->GetHealth();
					OwnBurstHitBaseline = SRGetTargetTotalHitCount(Target.Get());
					OwnBurstBoardHits = 0;
				}
				// The aim this client holds at the press. Pair it with the server's copy of the
				// same aim to get the angle between the two in degrees.
				const FRotator PressAim = PC->GetControlRotation();
				UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[NetProjectileObserve] client aim at the press: P=%.2f Y=%.2f"),
					PressAim.Pitch, PressAim.Yaw);
				Marine->FindComponentByClass<USRMarineTestComponent>()->Server_TestClientPressAim(1, PressAim.Pitch, PressAim.Yaw);
				ClientFireSeqBeforePress = Marine->GetClientFireSeq();
				bFireRetryReleaseSent = false;
				++ClientFirePressAttempts;
				LogPressInputState(TEXT("first press send"));
				SRTestInput::SendKey(PC, EKeys::LeftMouseButton, true);
				LogPressInputState(TEXT("first press sent"));
				FireTime = TotalTime;
				bFired = true;
			}
		}
		return;
	}

	if (!bReleased && bMissOne)
	{
		// Two single-round presses: the first aimed at the board, the second aimed 20 degrees
		// off it. The off-board aim is held every tick, so the server has it before the press.
		const FRotator OnBoard = Target.IsValid()
			? (Target->GetActorLocation() + FVector(0.0f, 0.0f, 60.0f) - Marine->GetPawnViewLocation()).Rotation()
			: FRotator::ZeroRotator;
		if (MissStage == 0)
		{
			if (MissFirstPressTime < 0.0f)
			{
				MissFirstPressTime = FireTime;
			}
			// Under loss the first press can be ignored, leaving only the off-board second
			// shot and no impact on the board. Release and press again until the local fire
			// action starts, then let the short hold and release run as usual.
			const bool bFireStarted = Marine && Marine->GetClientFireSeq() != ClientFireSeqBeforePress;
			if (!bFireStarted && TotalTime - MissFirstPressTime <= 0.7f)
			{
				if (TotalTime - MissFirstPressTime > 0.2f
					&& (LastFirePressTime < 0.0f || TotalTime - LastFirePressTime >= 0.1f))
				{
					RetryIgnoredFirePress(TEXT("one-miss"), true);
				}
				return;
			}
			if (TotalTime - FireTime > 0.15f)
			{
				SRTestInput::SendKey(PC, EKeys::LeftMouseButton, false);
				MissStage = 1;
				MissTime = TotalTime;
			}
			return;
		}
		// Up and to the side, so the bolt passes above the board and the wall behind it, then
		// ends by range with no hit.
		const FRotator OffBoard(OnBoard.Pitch + 30.0f, OnBoard.Yaw + 20.0f, 0.0f);
		// Keep the first-shot aim on the board until that shot has landed. Rotating as soon
		// as the button releases lets the server read the off-board miss aim when bolt 1
		// spawns under lag, which fails the press-aim check. MissAll has no hit to wait for.
		// Bound the wait for the first hit, so a delayed health update cannot block the second
		// press, its press-aim report and the miss checks.
		const int32 OwnMissAmmo = Weapon.IsValid() ? Weapon->GetCurrentAmmo() : AmmoBefore;
		const bool bFirstMissShotSettled = (bMissAll
			? AmmoBefore - OwnMissAmmo >= 1
			: (Target.IsValid() && Target->GetHealth() < TargetHealthBefore - 0.5f))
			|| TotalTime - MissTime > FirstMissSettleSeconds;
		if (MissStage == 1)
		{
			if (TotalTime - MissTime > 0.5f && bFirstMissShotSettled)
			{
				PC->ClientSetRotation(OffBoard, true);
				MissStage = 2;
				MissTime = TotalTime;
			}
			return;
		}
		if (MissStage == 2)
		{
			// Keep the off-board aim flowing to the server before the miss press, so its
			// control rotation copy cannot still hold the first shot's board aim at the bolt.
			PC->ClientSetRotation(OffBoard, true);
			if (TotalTime - MissTime > 0.45f)
			{
				PC->SetControlRotation(OffBoard);
				// Report the off-board press aim, so the host compares it with the second bolt.
				const FRotator PressAim = PC->GetControlRotation();
				Marine->FindComponentByClass<USRMarineTestComponent>()->Server_TestClientPressAim(2, PressAim.Pitch, PressAim.Yaw);
				SRTestInput::SendKey(PC, EKeys::LeftMouseButton, true);
				MissStage = 3;
				MissTime = TotalTime;
			}
			return;
		}
		// Hold the all-miss second press longer, so the server gets two rounds even if a lost
		// press lands while the first burst timer is still winding down.
		const float MissShotHoldSeconds = bMissAll ? 0.35f : 0.15f;
		if (MissStage == 3 && TotalTime - MissTime > MissShotHoldSeconds)
		{
			SRTestInput::SendKey(PC, EKeys::LeftMouseButton, false);
			MissStage = 4;
			bReleased = true;
			BurstReleaseTime = TotalTime;
			MissTime = TotalTime;
		}
		return;
	}

	if (!bReleased)
	{
		// Keep holding the aim through the burst too. Each shot adds 0.5 deg of upward recoil and
		// a little yaw, so with the aim left alone the third round leaves 1 deg high and the fifth
		// 2 deg high (about 75 cm at board range), over the tilted board top. Holding the line
		// every tick cancels the recoil drift before the next round.
		if (bFired)
		{
			HoldAimOnBoard(bMissAll);
		}
		// Stop the burst when the board falls or when the replicated ammo shows the
		// requested 4 rounds, whichever comes first. Also cap the hold time, so a slow
		// or lossy link cannot add several rounds while waiting for the kill or ammo
		// update to replicate. The server sees roughly the same hold because press and
		// release cross the same link.
		const int32 BurstRounds = 4;
		const float BurstHoldSeconds = 1.05f;
		const int32 OwnAmmo = Weapon.IsValid() ? Weapon->GetCurrentAmmo() : AmmoBefore;
		const bool bKillSeen = bTargetDied || (Target.IsValid() && !Target->IsAlive());
		// Under high loss the first press can be ignored, leaving the key down with no fire
		// started. Enhanced Input does not start the action on a repeated press while the
		// key is down, so release it, then press again. Retry only while the local fire
		// action has not started; an ammo copy that is merely delayed must not restart a
		// live burst or add rounds. Stop retrying well before release, so a late retried
		// press cannot keep the server firing after the release has arrived.
		if (PC && Marine && bFired && AmmoBefore - OwnAmmo <= 0 && !bKillSeen
			&& Marine->GetClientFireSeq() == ClientFireSeqBeforePress
			&& TotalTime - FireTime > 0.2f && TotalTime - FireTime <= 0.55f
			&& (LastFirePressTime < 0.0f || TotalTime - LastFirePressTime >= 0.1f))
		{
			RetryIgnoredFirePress(TEXT("normal burst"), false);
		}
		// Cap the hold too, so a client that never sees a kill or an ammo update still releases
		// and reaches the bounded ammo check instead of holding the trigger forever.
		const bool bHoldExpired = !bMissOne && bFired && TotalTime - FireTime >= BurstHoldSeconds;
		if (bKillSeen || AmmoBefore - OwnAmmo >= BurstRounds || bHoldExpired)
		{
			SRTestInput::SendKey(PC, EKeys::LeftMouseButton, false);
			bReleased = true;
			BurstReleaseTime = TotalTime;
		}
		return;
	}

	// Wait for the server's kill and the respawn, so both can be seen on this copy.
	// Report this copy's own ammo only after it matches the server's final value. Under
	// host-to-client loss the last ammo update can be late, and reporting early gives a
	// stale count one round short.
	const int32 OwnNow = Weapon.IsValid() ? Weapon->GetCurrentAmmo() : -1;
	const int32 ServerFinalAmmo = Target.IsValid() ? SRGetTargetClientBurstFinalAmmo(Target.Get()) : -1;
	const bool bAmmoReplicated = ServerFinalAmmo >= 0 && OwnNow == ServerFinalAmmo;
	// Do not wait forever when the final ammo update is lost. After 8 s, report the
	// client's real ammo so the host can finish, and fail the ammo check below.
	const float ReleaseTime = BurstReleaseTime >= 0.0f ? BurstReleaseTime
		: (MissTime >= 0.0f ? MissTime : FireTime);
	const bool bAmmoWaitTimedOut = bReleased && !bAmmoReported
		&& TotalTime - ReleaseTime >= 8.0f;
	if (bAmmoWaitTimedOut)
	{
		bAmmoReplicationTimedOut = true;
		bAmmoReported = true;
		AmmoAfter = OwnNow;
		if (Marine)
		{
			Marine->FindComponentByClass<USRMarineTestComponent>()->Server_TestClientAmmo(AmmoBefore, AmmoAfter);
		}
		UE_LOG(LogAetherwakeEmpires, Error,
			TEXT("[NetProjectileObserve] client ammo replication timed out after %.1f s (own %d, server final %d); reporting %d to %d"),
			TotalTime - ReleaseTime, OwnNow, ServerFinalAmmo, AmmoBefore, AmmoAfter);
	}
	if (Marine && bReleased && bAmmoReplicated
		&& (bMissOne ? TotalTime - MissTime > MissSettleSeconds : true)
		&& (!bAmmoReported || AmmoAfter != OwnNow))
	{
		bAmmoReported = true;
		AmmoAfter = OwnNow;
		UE_LOG(LogAetherwakeEmpires, Warning,
			TEXT("[NetProjectileObserve] client ammo copy matched server final %d, reporting %d to %d"),
			ServerFinalAmmo, AmmoBefore, AmmoAfter);
		Marine->FindComponentByClass<USRMarineTestComponent>()->Server_TestClientAmmo(AmmoBefore, AmmoAfter);
	}

	// The miss case has no kill to wait for: its checks run once the second shot is released.
	// A lost reliable impact multicast can arrive late, so the one-miss case waits for it
	// before running the impact check, with a bounded wait when the hit never happened.
	const bool bWaitingForMissImpact = bMissOne && !bMissAll && !bSawImpact
		&& TotalTime - MissTime < MissImpactWaitSeconds;
	if (bMissOne && !bMissAll && bReleased && !bLoggedMissImpactWaitEnd)
	{
		if (bWaitingForMissImpact && !bLoggedMissImpactWaitStart)
		{
			bLoggedMissImpactWaitStart = true;
			UE_LOG(LogAetherwakeEmpires, Warning,
				TEXT("[NetProjectileObserve] one-miss impact wait start: t=%.3f missTime=%.3f waited=%.3f weapon=%s spawnCount=%d before %d serverCount=%d before %d lastHit=%.3f before %.3f actor=%d spawnLatch=%d"),
				TotalTime, MissTime, TotalTime - MissTime, Weapon.IsValid() ? *Weapon->GetName() : TEXT("none"),
				Weapon.IsValid() ? Weapon->GetProjectileImpactSpawnCount() : -1, WeaponImpactSpawnCountBefore,
				Weapon.IsValid() ? Weapon->GetProjectileImpactCount() : -1, WeaponImpactCountBefore,
				Weapon.IsValid() ? Weapon->GetLastHitTime() : -1.0f, WeaponLastHitTimeBefore,
				bSawImpactActor ? 1 : 0, bSawImpactEffectSpawned ? 1 : 0);
		}
		else if (!bWaitingForMissImpact)
		{
			bLoggedMissImpactWaitEnd = true;
			UE_LOG(LogAetherwakeEmpires, Warning,
				TEXT("[NetProjectileObserve] one-miss impact wait end: t=%.3f missTime=%.3f waited=%.3f sawImpact=%d actor=%d spawnLatch=%d weapon=%s spawnCount=%d before %d serverCount=%d before %d lastHit=%.3f before %.3f"),
				TotalTime, MissTime, TotalTime - MissTime, bSawImpact ? 1 : 0, bSawImpactActor ? 1 : 0, bSawImpactEffectSpawned ? 1 : 0,
				Weapon.IsValid() ? *Weapon->GetName() : TEXT("none"),
				Weapon.IsValid() ? Weapon->GetProjectileImpactSpawnCount() : -1, WeaponImpactSpawnCountBefore,
				Weapon.IsValid() ? Weapon->GetProjectileImpactCount() : -1, WeaponImpactCountBefore,
				Weapon.IsValid() ? Weapon->GetLastHitTime() : -1.0f, WeaponLastHitTimeBefore);
		}
	}
	const bool bMainReady = bMissOne
		? (bReleased && bAmmoReported && TotalTime - MissTime > MissSettleSeconds
			&& !bWaitingForMissImpact)
		: (TotalTime - FireTime > 2.6f && bAmmoReported);
	// Report the death as soon as it is seen, without waiting for the respawn checks.
	if (!bMissOne && !bKillReported && Marine && (bTargetDied || bMainReady))
	{
		bKillReported = true;
					Marine->FindComponentByClass<USRMarineTestComponent>()->Server_TestClientKillSeen(bTargetDied ? HealthAtDeath : -1.0f);
		}
	if (!bMainChecksDone && bMainReady)
	{
		// A late server kill/respawn, host shot hit flash or rock under host loss must
		// arrive before the checks. Wait for all of them; only the 20-second bound ends
		// the wait when updates are actually lost.
		if (!bMissOne && Target.IsValid())
		{
			const FHostFlashStatus HostFlash = SRGetHostFlashStatus(Target.Get());
			const bool bHostUpdatesReady = bSawServerKill && bSawStandUp
				&& SRGetTargetHostShotHitCount(Target.Get()) >= 1
				&& HostFlash.HasShown()
				&& SRHasHitFlashShownNumber(Target.Get(), 1)
				&& HostShotRockPitch > HostShotRockMinDegrees
				&& !Target->IsRocking();
			if (!bHostUpdatesReady)
			{
				if (HostUpdateWaitStart < 0.0f)
				{
					HostUpdateWaitStart = TotalTime;
				}
				// Keep waiting while host updates are missing, even after the burst ends;
				// only the single loss-bound fallback ends the wait.
				if (TotalTime - HostUpdateWaitStart < HostUpdateWaitSeconds)
				{
					return;
				}
			}
		}
		const int32 SeenRounds = AmmoBefore - AmmoAfter;
		// The burst stops at the kill or the bounded hold, so a normal burst can fire 2 to 6 rounds.
		const bool bBurstRoundsInRange = SeenRounds >= 2 && SeenRounds <= 6;
		bAmmoDropped = bMissOne ? (AmmoAfter < AmmoBefore) : bBurstRoundsInRange;
		if (!bMissOne)
		{
			const bool bSawBurstAmmoDrop = !bAmmoReplicationTimedOut && bBurstRoundsInRange;
			if (!bSawBurstAmmoDrop)
			{
				Check(false, TEXT("client sees the burst ammo drop"),
					FString::Printf(TEXT("client ammo %d to %d (%d rounds, expected 2 to 6), server final %d, waited %.1f s%s"),
						AmmoBefore, AmmoAfter, SeenRounds, ServerFinalAmmo,
						BurstReleaseTime >= 0.0f ? TotalTime - BurstReleaseTime : -1.0f,
						bAmmoReplicationTimedOut ? TEXT(" (replication wait timed out)") : TEXT("")));
			}
		}

		Check(bAmmoDropped, TEXT("client fires bolts with real input"),
			FString::Printf(TEXT("reported ammo %d to %d (%d rounds%s)"), AmmoBefore, AmmoAfter, SeenRounds,
				bMissOne ? TEXT("") : TEXT(", expected 2 to 6")));
		Check(bSawOwnBurstBolt, TEXT("client sees its own bolt"),
			bSawOwnBurstBolt ? TEXT("projectile actor seen on the client") : TEXT("no projectile actor seen"));
		const bool bImpactOk = bMissAll ? !bSawImpact : bSawImpact;
		FString ImpactDetail = bSawImpactActor ? TEXT("client weapon impact actor seen")
			: (bSawImpactEffectSpawned ? TEXT("client weapon impact effect spawned on the client")
				: TEXT("no client weapon impact actor or spawned effect latch seen"));
		if (!bSawImpact)
		{
			const float ImpactWait = FMath::Max(0.0f, TotalTime - MissTime);
			const ASRWeaponBase* EquippedNow = Marine ? Marine->GetEquippedWeapon() : nullptr;
			ImpactDetail = FString::Printf(
				TEXT("no client weapon impact actor or spawned effect latch seen after %.1f s (spawn latch %d before %d; diagnostics only: server impact count %d before %d, last hit %.3f before %.3f; weapon %s equipped %s same %d netMode %d auth %d)"),
				ImpactWait, Weapon.IsValid() ? Weapon->GetProjectileImpactSpawnCount() : -1, WeaponImpactSpawnCountBefore,
				Weapon.IsValid() ? Weapon->GetProjectileImpactCount() : -1, WeaponImpactCountBefore,
				Weapon.IsValid() ? Weapon->GetLastHitTime() : -1.0f, WeaponLastHitTimeBefore,
				Weapon.IsValid() ? *Weapon->GetName() : TEXT("none"), EquippedNow ? *EquippedNow->GetName() : TEXT("none"),
				EquippedNow == Weapon.Get() ? 1 : 0, static_cast<int32>(GetNetMode()), Weapon.IsValid() && Weapon->HasAuthority() ? 1 : 0);
		}
		Check(bImpactOk, bMissAll ? TEXT("client sees no bolt impact on an all-miss burst") : TEXT("client sees the bolt impact"),
			bMissAll ? (bSawImpact ? ImpactDetail : FString(TEXT("no client weapon impact actor seen"))) : ImpactDetail);
		const bool bHealthDropOk = bMissAll
			? (bHealthSampled && Target.IsValid() && Target->IsAlive()
				&& FMath::IsNearlyEqual(Target->GetHealth(), TargetHealthBefore, 0.5f)
				&& LowestTargetHealthSeen >= TargetHealthBefore - 0.5f)
			: (bHealthSampled && LowestTargetHealthSeen < TargetHealthBefore);
		Check(bHealthDropOk, bMissAll ? TEXT("client sees board health hold on an all-miss burst") : TEXT("client sees board health drop during the burst"),
			FString::Printf(TEXT("board health %.0f to %.0f"), TargetHealthBefore, bMissAll && Target.IsValid() ? Target->GetHealth() : LowestTargetHealthSeen));
		if (bMissOne)
		{
			// MissOne leaves the board at its starting health minus one hit. MissAll leaves it
			// at its full starting health.
			const float ExpectedHealth = bMissAll
				? TargetHealthBefore : TargetHealthBefore - USRTunables::Get().ProjectileDamage;
			const bool bStaysUp = Target.IsValid() && Target->IsAlive()
				&& FMath::IsNearlyEqual(Target->GetHealth(), ExpectedHealth, 0.5f);
			Check(bStaysUp, FString::Printf(TEXT("client sees the board stay up at %.0f health"), ExpectedHealth),
				Target.IsValid() ? FString::Printf(TEXT("board health %.0f, alive %s, lowest seen %.0f"),
					Target->GetHealth(), Target->IsAlive() ? TEXT("yes") : TEXT("no"), LowestTargetHealthSeen)
					: TEXT("no target to check"));
		}
		else
		{
			// Require at least two bolts on the board as well as the board going down, so a run
			// where one aimed bolt hits the wall behind cannot pass on the other two alone.
			int32 BoardHitsSeen = OwnBurstBoardHits;
			if (bTargetDied && Target.IsValid())
			{
				const float BaselineHealth = SRBurstBaselineHealth(Target.Get(), TargetHealthBefore);
				const float ProjectileDamage = FMath::Max(USRTunables::Get().ProjectileDamage, 1.0f);
				BoardHitsSeen = FMath::Max(BoardHitsSeen, SRMinimumHitsToDrop(BaselineHealth, ProjectileDamage));
			}
			const bool bClientDrop = bTargetDied && BoardHitsSeen >= 2;
			FString DropDetail;
			if (bClientDrop)
			{
				DropDetail = FString::Printf(TEXT("board down at health %.0f on the client"), HealthAtDeath);
			}
			else if (bTargetDied)
			{
				DropDetail = TEXT("the board went down on fewer than 2 bolts on the board");
			}
			else
			{
				DropDetail = FString::Printf(TEXT("board alive at health %.0f"), LowestTargetHealthSeen);
			}
			DropDetail += FString::Printf(TEXT(", %d on the board (need at least 2)"), BoardHitsSeen);
			if (!bClientDrop)
			{
				DropDetail += FString::Printf(
					TEXT(" [died %s, downs %d, snapshot %d, total hits %d, before %.0f, lowest %.0f, alive %s] "),
					bTargetDied ? TEXT("yes") : TEXT("no"), TargetDowns, OwnBurstBoardHits,
					SRGetTargetTotalHitCount(Target.Get()),
					TargetHealthBefore, LowestTargetHealthSeen,
					Target.IsValid() && Target->IsAlive() ? TEXT("yes") : TEXT("no"));
			}
			Check(bClientDrop, TEXT("client sees its bolts drop the board"), DropDetail);
		}
		const int32 BoardHitsNow = SRGetTargetTotalHitCount(Target.Get());
		const int32 WhiteFlashCount = SRGetHitFlashShownCount(Target.Get());
		const int32 ReceivedFlashCount = SRGetHitFlashReceivedCount(Target.Get());
		const int32 FlashLastSeen = SRGetHitFlashLastSeen(Target.Get());
		// Count only visible flashes on the board.
		const bool bClientFlashOk = bMissAll ? FlashCount == 0 : FlashCount >= 1;
		const TCHAR* ClientFlashCause = bMissAll
			? (FlashCount == 0 ? TEXT("both bolts missed") : TEXT("a missed burst flashed the board"))
			: (bClientFlashOk
				? (bMissOne ? TEXT("the single hit flashed white")
					: TEXT("the hit before the kill flashed white; the killing hit falls without a flash"))
				: (!bSawOwnBurstBolt ? TEXT("no bolt")
					: (BoardHitsNow == 0 ? TEXT("a miss")
						: (FlashCount == 0 ? TEXT("a bolt with no visible flash")
							: (bMissOne ? TEXT("a bolt with no white flash") : TEXT("no white flash before the kill"))))));
		Check(bClientFlashOk, bMissAll ? TEXT("client sees no hit flash on an all-miss burst") : TEXT("client counts at least one board hit flash"),
			FString::Printf(TEXT("visible white hit flash seen %d times, longest %.2f s; %s (shown messages %d, received messages %d, last message seen %d)"),
				FlashCount, LongestFlash, ClientFlashCause, WhiteFlashCount, ReceivedFlashCount, FlashLastSeen));
		if (!bMissOne && !bMissAll)
		{
			const bool bSawMarker1 = SRHasHitFlashShownNumber(Target.Get(), 1);
			Check(bSawMarker1, TEXT("client sees marker 1 hit flash"),
				bSawMarker1
					? TEXT("client recorded white hit-flash message 1")
					: FString::Printf(TEXT("white hit-flash message 1 was not shown (shown messages %d, received messages %d, last message seen %d)"),
						WhiteFlashCount, ReceivedFlashCount, FlashLastSeen));
		}
		if (!bMissOne)
		{
			Check(bSawFall, TEXT("client sees the board fall"),
				FString::Printf(TEXT("pivot pitch %.1f deg after the kill (flat is -90)"), LowestPitchSeen));
			const float WaitElapsed = HostUpdateWaitStart >= 0.0f ? TotalTime - HostUpdateWaitStart : 0.0f;
			Check(bSawServerKill, TEXT("client sees the server's kill drop the dummy"),
				bSawServerKill
					? FString::Printf(TEXT("pivot pitch %.1f deg after the server's kill"), ServerKillFallPitch)
					: FString::Printf(TEXT("server kill fall pose was not observed within %.1f s (down events seen %d, lowest pitch %.1f)"),
						WaitElapsed, TargetDowns, ServerKillFallPitch));
			Check(bSawStandUp, TEXT("client sees the dummy stand back up"),
				bSawStandUp
					? FString::Printf(TEXT("pivot pitch %.1f deg after respawn (0 is upright), rise seen over %.2f s"),
						RespawnRisePitch, RiseSeenSeconds)
					: FString::Printf(TEXT("respawn pose was not observed within %.1f s (down events seen %d, pivot pitch %.1f)"),
						WaitElapsed, TargetDowns, RespawnRisePitch));
			const int32 FinalHostShotHits = SRGetTargetHostShotHitCount(Target.Get());
			Check(FinalHostShotHits >= 1, TEXT("client sees replicated host shot hit count"),
				FinalHostShotHits >= 1
					? FString::Printf(TEXT("client replicated host shot hit count reached %d before the host shot checks"), FinalHostShotHits)
					: FString::Printf(TEXT("replicated host shot hit count was lost: reached %d of 1 within %.1f s"),
						FinalHostShotHits, WaitElapsed));
			const FHostFlashStatus FinalHostFlash = SRGetHostFlashStatus(Target.Get());
			const bool bHostFlashReceived = FinalHostFlash.HasReceived();
			FString HostFlashDetail;
			if (!FinalHostFlash.HasBaseline())
			{
				HostFlashDetail = TEXT("host shot hit-flash baseline was not received");
			}
			else if (bHostFlashReceived)
			{
				HostFlashDetail = FString::Printf(
					TEXT("client received host shot hit-flash message %d after baseline %d (last seen %d, shown %d, received %d)"),
					FinalHostFlash.Baseline + 1, FinalHostFlash.Baseline,
					SRGetHitFlashLastSeen(Target.Get()), SRGetHitFlashShownCount(Target.Get()), SRGetHitFlashReceivedCount(Target.Get()));
			}
			else
			{
				HostFlashDetail = FString::Printf(
					TEXT("host shot hit flash was lost: message %d missing after baseline %d within %.1f s (shown %d, received %d)"),
					FinalHostFlash.Baseline + 1, FinalHostFlash.Baseline, WaitElapsed,
					SRGetHitFlashShownCount(Target.Get()), SRGetHitFlashReceivedCount(Target.Get()));
			}
			Check(bHostFlashReceived, TEXT("client sees the host shot hit flash"), HostFlashDetail);
			const bool bHostFlashShown = FinalHostFlash.HasShown();
			FString HostWhiteDetail;
			if (!FinalHostFlash.HasBaseline())
			{
				HostWhiteDetail = TEXT("host shot hit-flash baseline was not received");
			}
			else if (bHostFlashShown)
			{
				HostWhiteDetail = FString::Printf(TEXT("host shot hit-flash message %d flashed white"), FinalHostFlash.Baseline + 1);
			}
			else
			{
				HostWhiteDetail = FString::Printf(
					TEXT("host shot hit flash did not play white: message %d received %s shown %s (last seen %d, shown %d, received %d) within %.1f s"),
					FinalHostFlash.Baseline + 1, FinalHostFlash.bFirstReceived ? TEXT("yes") : TEXT("no"),
					FinalHostFlash.bFirstShown ? TEXT("yes") : TEXT("no"), SRGetHitFlashLastSeen(Target.Get()),
					SRGetHitFlashShownCount(Target.Get()), SRGetHitFlashReceivedCount(Target.Get()), WaitElapsed);
			}
			Check(bHostFlashShown, TEXT("client sees the host shot hit flash white"), HostWhiteDetail);
			const bool bFinalHostRockOk = HostShotRockPitch > HostShotRockMinDegrees && HostShotRockPitch <= HostShotRockMaxDegrees;
			Check(bFinalHostRockOk,
				TEXT("client sees the host shot rock the board"),
				bFinalHostRockOk
					? FString::Printf(TEXT("host shot rock pitch reached %.1f deg on the client"), HostShotRockPitch)
					: FString::Printf(TEXT("host shot rock was lost: peak %.1f deg within %.1f s"),
						HostShotRockPitch, WaitElapsed));
		}

		// Now switch weapons with Q and fire the rifle over the connection.
		bMainChecksDone = true;
		RifleStageStartTime = TotalTime;
		if (bMissOne && Marine)
		{
			Marine->FindComponentByClass<USRMarineTestComponent>()->Server_TestClientMissChecksDone();
		}
		SwitchStage = 0;
		SwitchTime = TotalTime;
		return;
	}

	if (bMainChecksDone)
	{
		// Log every client-side board health change from the start of the rifle stage,
		// even before the rifle baseline is read, so a transient value cannot be missed.
		if (Target.IsValid())
		{
			const float RifleHealthNow = Target->GetHealth();
			const bool bFirstRifleHealth = LastLoggedRifleHealth < 0.0f;
			if (bFirstRifleHealth || !FMath::IsNearlyEqual(RifleHealthNow, LastLoggedRifleHealth, 0.01f))
			{
				const float StageTime = TotalTime - RifleStageStartTime;
				const TCHAR* StateName = SRNetProjectileTestStateName(SRGetTargetProjectileState(Target.Get()));
				if (bFirstRifleHealth)
				{
					UE_LOG(LogAetherwakeEmpires, Warning,
						TEXT("[NetProjectileObserve] rifle stage board health start %.0f (max %.0f), alive %d, pitch %.1f, test state %s, %.2f s after main checks"),
						RifleHealthNow, Target->MaxHealth, Target->IsAlive() ? 1 : 0,
						Target->GetPivotPitch(), StateName, StageTime);
				}
				else
				{
					UE_LOG(LogAetherwakeEmpires, Warning,
						TEXT("[NetProjectileObserve] rifle stage board health change %.0f to %.0f (max %.0f), alive %d, pitch %.1f, test state %s, %.2f s after main checks"),
						LastLoggedRifleHealth, RifleHealthNow, Target->MaxHealth, Target->IsAlive() ? 1 : 0,
						Target->GetPivotPitch(), StateName, StageTime);
				}
				LastLoggedRifleHealth = RifleHealthNow;
			}
		}
		ASRWeaponBase* Equipped = Marine->GetEquippedWeapon();
		auto HoldRifleAim = [this, PC]()
		{
			if (!PC || !Marine || !Target.IsValid())
			{
				return;
			}
			const FRotator Aim = (Target->GetActorLocation() + FVector(0.0f, 0.0f, 60.0f)
				- Marine->GetPawnViewLocation()).Rotation();
			const FRotator HeldAim = bForceRifleMiss
				? FRotator(Aim.Pitch + RifleMissPitchOffsetDeg, Aim.Yaw + RifleMissYawOffsetDeg, 0.0f) : Aim;
			PC->ClientSetRotation(FRotator(HeldAim.Pitch, HeldAim.Yaw, 0.0f), true);
		};
		if (SwitchStage == 0)
		{
			SRTestInput::SendKey(PC, EKeys::Q, true);
			SRTestInput::SendKey(PC, EKeys::Q, false);
			SwitchTime = TotalTime;
			SwitchStage = 1;
			return;
		}
		if (SwitchStage == 1 && TotalTime - SwitchTime > 0.1f)
		{
			// The cycle is rifle, bolt, plasma, rifle, so this client holds the bolt and needs two
			// presses to come back to the rifle.
			SRTestInput::SendKey(PC, EKeys::Q, true);
			SRTestInput::SendKey(PC, EKeys::Q, false);
			SwitchTime = TotalTime;
			SwitchStage = 2;
			return;
		}
		// At high lag the Q presses reach the server late and the new weapon actor needs another
		// round trip to replicate back here, so wait for the rifle to show on this copy (cap 3 s).
		const bool bRifleShown = Cast<ASRRifle>(Equipped) != nullptr;
		// Wait for the rifle's replicated ammo before reading the before value, so a fresh
		// rifle actor that already exists on this copy cannot report its default 0 ammo.
		const bool bRifleAmmoReady = bRifleShown && Equipped->GetCurrentAmmo() > 0
			&& Equipped->GetCurrentAmmo() == Equipped->GetMagazineSize();
										if (SwitchStage == 2 && TotalTime - SwitchTime > RifleHandshakeTimeoutSeconds)
	{
				const bool bHasRifle = Cast<ASRRifle>(Equipped) != nullptr;
				Check(bHasRifle, TEXT("client switch equips the rifle"),
					FString::Printf(TEXT("timed out after %.0f s with weapon %s on the client"),
						RifleHandshakeTimeoutSeconds, Equipped ? *Equipped->GetClass()->GetName() : TEXT("none")));
				Check(bSawRifleBoardReady, TEXT("client sees the rifle board ready handshake"),
					bSawRifleBoardReady ? TEXT("RifleBoardReady seen before the timeout")
						: FString::Printf(TEXT("RifleBoardReady was not seen within %.0f s"), RifleHandshakeTimeoutSeconds));
				Finish();
				return;
			}
			if (SwitchStage == 2 && bRifleAmmoReady && TotalTime - SwitchTime > 0.6f)
			{
				const bool bClientBoardLive100Upright = Target.IsValid() && Target->IsAlive()
					&& Target->GetHealth() > 0.0f
					&& FMath::IsNearlyEqual(Target->GetHealth(), 100.0f, 0.5f)
					&& FMath::Abs(Target->GetPivotPitch()) <= 0.1f;
				if (!bClientDeadProbeStarted && bSawRifleBoardReady && bClientBoardLive100Upright)
				{
					// Regression probe on this client copy only: make the board dead at 100 health
					// while it is upright and the handshake is seen. The normal stage 2 alive guard
					// must keep the rifle from starting until the board is alive again.
					bClientDeadProbeStarted = true;
					bClientDeadProbeStart = TotalTime;
					bClientDeadProbeHealth = Target->GetHealth();
					bClientDeadProbeHandshakeSeen = bSawRifleBoardReady;
					Target->SetAlive(false);
					Target->StopHitReaction();
					Target->SetActorTickEnabled(false);
					UE_LOG(LogAetherwakeEmpires, Warning,
						TEXT("[NetProjectileObserve] rifle stage: forcing client board dead at 100 health (max %.0f), alive %d, pitch %.1f after RifleBoardReady"),
						Target->MaxHealth, Target->IsAlive() ? 1 : 0, Target->GetPivotPitch());
					// Fall through so the stage 2 guard must hold this tick.
				}
				if (bClientDeadProbeStarted && !bClientDeadProbeDone && Target.IsValid() && Target->IsAlive())
				{
					// A late server alive update can arrive during the probe. Put this client copy
					// back to dead at 100 health so the stage 2 guard still holds for the dead board.
					Target->SetAlive(false);
					Target->StopHitReaction();
					Target->SetActorTickEnabled(false);
					UE_LOG(LogAetherwakeEmpires, Warning,
						TEXT("[NetProjectileObserve] rifle stage: late alive update during dead-at-100 probe; holding client board dead at 100 health"));
				}
				// Fire only at a board this copy shows alive at the fresh-board health, after the
				// host's RifleBoardReady state. Record this copy's health as the rifle baseline.
				if (!Target.IsValid() || !Target->IsAlive() || Target->GetHealth() <= 0.0f
					|| FMath::Abs(Target->GetHealth() - 100.0f) > 0.5f
					|| FMath::Abs(Target->GetPivotPitch()) > 0.1f)
				{
					const float WaitHealth = Target.IsValid() ? Target->GetHealth() : -1.0f;
					if (!FMath::IsNearlyEqual(WaitHealth, RifleHealthWaitLogged, 0.5f))
					{
						RifleHealthWaitLogged = WaitHealth;
						UE_LOG(LogAetherwakeEmpires, Warning,
							TEXT("[NetProjectileObserve] rifle stage waiting for board health 100: health %.0f (max %.0f), alive %d, pitch %.1f, test state %s, health wait %.2f s"),
							WaitHealth, Target.IsValid() ? Target->MaxHealth : -1.0f,
							Target.IsValid() && Target->IsAlive() ? 1 : 0,
							Target.IsValid() ? Target->GetPivotPitch() : 0.0f,
							Target.IsValid() ? SRNetProjectileTestStateName(SRGetTargetProjectileState(Target.Get())) : TEXT("none"),
							TotalTime - SwitchTime);
					}
					if (bClientDeadProbeStarted && !bClientDeadProbeDone)
					{
						const bool bStillDeadAt100 = Target.IsValid() && !Target->IsAlive()
							&& FMath::IsNearlyEqual(Target->GetHealth(), 100.0f, 0.5f);
						if (!bStillDeadAt100)
						{
							bClientDeadProbeBroken = true;
						}
						if (SwitchStage != 2 || RifleAttempts != 0 || bRifleBurstPressed)
						{
							bClientStartedWhileDead100 = true;
						}
						if (TotalTime - bClientDeadProbeStart < 0.6f)
						{
							return;
						}
						bClientDeadProbeDone = true;
						bClientDeadProbeHeldSeconds = TotalTime - bClientDeadProbeStart;
						if (Target.IsValid())
						{
							Target->SetAlive(true);
						}
						UE_LOG(LogAetherwakeEmpires, Warning,
							TEXT("[NetProjectileObserve] rifle stage: client board waited %.2f s dead at 100 health; restoring alive 100"),
							bClientDeadProbeHeldSeconds);
					}
					return;
				}
				if (bClientDeadProbeStarted && !bClientDeadProbeDone)
				{
					// The guard let the stage move on while the board was dead. Restore the board
					// so the run can end, and fail the wait check in the report.
					bClientStartedWhileDead100 = true;
					if (Target.IsValid())
					{
						Target->SetAlive(true);
					}
					UE_LOG(LogAetherwakeEmpires, Error,
						TEXT("[NetProjectileObserve] rifle stage moved on while the client board was dead at 100 health"));
				}
				// The host can wait up to 28 s for the miss reports before it resets the
				// board and sends the handshake. Wait past that, so this copy does not fire
				// the rifle while the host is still in the miss stage.
				if (!bSawRifleBoardReady && TotalTime - SwitchTime < 45.0f)
				{
					return;
				}
				if (RifleBaselineHealth < 0.0f)
				{
					RifleBaselineHealth = Target->GetHealth();
					UE_LOG(LogAetherwakeEmpires, Warning,
						TEXT("[NetProjectileObserve] rifle stage: client before-value health %.0f (max %.0f), alive %d, pitch %.1f, test state %s, %.2f s after main checks"),
						RifleBaselineHealth, Target->MaxHealth, Target->IsAlive() ? 1 : 0,
						Target->GetPivotPitch(), SRNetProjectileTestStateName(SRGetTargetProjectileState(Target.Get())),
						TotalTime - RifleStageStartTime);
				}
				const float ShotBefore = RifleBaselineHealth;
				if (!(ShotBefore > 0.0f) || FMath::Abs(Target->GetHealth() - ShotBefore) > 0.5f)
				{
					return;
				}
				bSwitchEquipped = Cast<ASRRifle>(Equipped) != nullptr;
				Check(bSwitchEquipped, TEXT("client switch equips the rifle"),
					FString::Printf(TEXT("equipped weapon is %s on the client"),
						Equipped ? *Equipped->GetClass()->GetName() : TEXT("none")));
				Check(bSawRifleBoardReady, TEXT("client sees the rifle board ready handshake"),
					bSawRifleBoardReady ? FString::Printf(TEXT("RifleBoardReady seen %.1f s after the switch"), TotalTime - SwitchTime)
						: FString::Printf(TEXT("RifleBoardReady was not seen within %.1f s; fired after the wait"), TotalTime - SwitchTime));
				if (bSwitchEquipped && Target.IsValid())
			{
				RifleAmmoBefore = Equipped->GetCurrentAmmo();
				SwitchTime = TotalTime;
				SwitchStage = 5;
			}
			else
			{
				SwitchStage = 4;
			}
			return;
		}
		// Hold the aim on the board before the press, like the bolt stages. The fire RPC carries
		// the aim; the hold also lets the server copy and eye position settle before the shot.
		if (SwitchStage == 5)
		{
			HoldRifleAim();
			const float ShotBefore = RifleBaselineHealth;
			if (!Target.IsValid() || !Target->IsAlive() || !(ShotBefore > 0.0f)
				|| FMath::Abs(ShotBefore - 100.0f) > 0.5f
				|| FMath::Abs(Target->GetHealth() - ShotBefore) > 0.5f)
			{
				return;
			}
			if (TotalTime - SwitchTime > 0.4f && !bRifleBurstPressed)
			{
				++RifleAttempts;
				bRifleBurstPressed = true;
				bClientPressedOnlyWhenAlive100 = Target.IsValid() && Target->IsAlive()
					&& Target->GetHealth() > 0.0f
					&& FMath::IsNearlyEqual(Target->GetHealth(), 100.0f, 0.5f)
					&& FMath::Abs(Target->GetPivotPitch()) <= 0.1f;
				const FRotator PressAim = PC ? PC->GetControlRotation() : FRotator::ZeroRotator;
				RiflePressAimPitch = PressAim.Pitch;
				RiflePressAimYaw = PressAim.Yaw;
				RiflePressTime = TotalTime;
				UE_LOG(LogAetherwakeEmpires, Warning,
					TEXT("[NetProjectileObserve] rifle burst %d press: aim P=%.2f Y=%.2f, board health %.0f, eye %s, board %s"),
					RifleAttempts, PressAim.Pitch, PressAim.Yaw, Target->GetHealth(),
					*Marine->GetPawnViewLocation().ToCompactString(), *Target->GetActorLocation().ToCompactString());
				SRTestInput::SendKey(PC, EKeys::LeftMouseButton, true);
				SwitchTime = TotalTime;
				SwitchStage = 3;
			}
			return;
		}
		// Hold the aim each tick, so the client's recoil does not walk a later round off the
		// board. With loss the server can see a longer hold and enough rounds to kill it; a
		// board down at 0 health still proves the rifle damaged it.
		if (SwitchStage == 6)
		{
			HoldRifleAim();
			if (TotalTime - SwitchTime > 0.08f)
			{
				// Announce the re-press before the press RPC, so the server counts every
				// shot of the new burst from its first round.
				if (USRMarineTestComponent* Test = Marine->FindComponentByClass<USRMarineTestComponent>())
				{
					Test->Server_TestClientRifleRepressed();
				}
				const FRotator PressAim = PC ? PC->GetControlRotation() : FRotator::ZeroRotator;
				RiflePressAimPitch = PressAim.Pitch;
				RiflePressAimYaw = PressAim.Yaw;
				RiflePressTime = TotalTime;
				UE_LOG(LogAetherwakeEmpires, Warning,
					TEXT("[NetProjectileObserve] rifle rapid re-press: aim P=%.2f Y=%.2f, board health %.0f, %.2f s after the release"),
					PressAim.Pitch, PressAim.Yaw, Target.IsValid() ? Target->GetHealth() : -1.0f,
					TotalTime - RifleReleaseTime);
				SRTestInput::SendKey(PC, EKeys::LeftMouseButton, true);
				bRifleRepressed = true;
				SwitchTime = TotalTime;
				SwitchStage = 3;
			}
			return;
		}
		if (SwitchStage == 3)
		{
			HoldRifleAim();
			const float HoldSeconds = bRapidRePress ? (bRifleRepressed ? 0.4f : 0.15f) : 0.2f;
			if (TotalTime - SwitchTime > HoldSeconds)
			{
				SRTestInput::SendKey(PC, EKeys::LeftMouseButton, false);
				RifleReleaseTime = TotalTime;
				if (bRapidRePress && !bRifleRepressed)
				{
					// Rapid release, a short gap, then a re-press for a new burst.
					SwitchTime = TotalTime;
					SwitchStage = 6;
				}
				else
				{
					SwitchStage = 4;
					SwitchTime = TotalTime;
					RifleSettleAmmo = -1;
					RifleSettleHealth = -1.0f;
					RifleSettleStart = -1.0f;
				}
			}
			return;
		}
		if (SwitchStage == 4)
		{
			HoldRifleAim();
			const ASRWeaponBase* NowGun = Marine->GetEquippedWeapon();
			const int32 NowAmmo = NowGun ? NowGun->GetCurrentAmmo() : 0;
			const bool bAmmoDown = NowGun && NowAmmo < RifleAmmoBefore;
			const float ServerBefore = RifleBaselineHealth;
			const float HealthNow = Target.IsValid() ? Target->GetHealth() : -1.0f;
			const bool bHealthDown = ServerBefore > 0.0f && HealthNow < ServerBefore;
			const float SinceRelease = TotalTime - SwitchTime;
			// Wait for the replicated ammo and health to stop changing. Under 400 ms lag,
			// later rifle rounds arrive after the first hit, so checking on the first hit
			// records a different final health from the host's own check.
			if (NowAmmo != RifleSettleAmmo || !FMath::IsNearlyEqual(HealthNow, RifleSettleHealth, 0.01f))
			{
				RifleSettleAmmo = NowAmmo;
				RifleSettleHealth = HealthNow;
				RifleSettleStart = TotalTime;
			}
			const int32 ServerFinalRifleAmmo = Target.IsValid() ? SRGetTargetClientRifleFinalAmmo(Target.Get()) : -1;
			const bool bAmmoMatchedServerFinal = ServerFinalRifleAmmo >= 0 && NowAmmo == ServerFinalRifleAmmo;
			const bool bSettled = RifleSettleStart >= 0.0f && TotalTime - RifleSettleStart > 0.6f;
			if (bHealthDown && !bLoggedRifleHitDelay)
			{
				bLoggedRifleHitDelay = true;
				UE_LOG(LogAetherwakeEmpires, Warning,
					TEXT("[NetProjectileObserve] rifle damage seen %.2f s after key release (%.2f s after press): board health %.0f to %.0f, ammo %d to %d"),
					SinceRelease, RifleReleaseTime >= 0.0f && RiflePressTime >= 0.0f ? TotalTime - RiflePressTime : -1.0f,
					ServerBefore, HealthNow, RifleAmmoBefore, NowAmmo);
			}
			const bool bRifleReportReady = SinceRelease > 0.6f && bAmmoDown
				&& (bHealthDown || bForceRifleMiss) && bAmmoMatchedServerFinal && bSettled;
			if (bRifleReportReady)
			{
				if (!bRifleDoneReported && Marine)
				{
					bRifleDoneReported = true;
					Marine->FindComponentByClass<USRMarineTestComponent>()->Server_TestClientRifleDone();
				}
			}
			else if (SinceRelease < 20.0f)
			{
				return;
			}
			if (!bRifleReportReady)
			{
				UE_LOG(LogAetherwakeEmpires, Error,
					TEXT("[NetProjectileObserve] rifle ammo wait timed out after %.1f s (local %d, server final %d, before %d, health %.0f, settled %d)"),
					SinceRelease, NowAmmo, ServerFinalRifleAmmo, RifleAmmoBefore, HealthNow, bSettled ? 1 : 0);
			}
			ASRWeaponBase* Now = Marine->GetEquippedWeapon();
			RifleAmmoAfter = Now ? Now->GetCurrentAmmo() : 0;
			if (Marine && Marine->FindComponentByClass<USRMarineTestComponent>())
			{
				Marine->FindComponentByClass<USRMarineTestComponent>()->Server_TestClientRifleAmmo(RifleAmmoBefore, RifleAmmoAfter);
			}
			const bool bRifleFired = bSwitchEquipped && RifleAmmoAfter < RifleAmmoBefore;
			Check(bRifleFired, TEXT("client fires the rifle after the switch"),
				FString::Printf(TEXT("rifle ammo %d to %d"), RifleAmmoBefore, RifleAmmoAfter));
			// A normal hit leaves the board alive with lower health. Death at 0 health is only
			// the fallback proof, for when the replicated alive flag has not arrived as false
			// yet (health and alive can arrive on different updates).
			const bool bRifleAliveDamaged = Target.IsValid() && Target->IsAlive() && HealthNow > 0.0f
				&& HealthNow < ServerBefore;
			const bool bRifleDeadAt0Fallback = Target.IsValid() && HealthNow <= 0.0f;
			const bool bRifleDamaged = ServerBefore > 0.0f
				&& FMath::IsNearlyEqual(ServerBefore, 100.0f, 0.5f)
				&& (bRifleAliveDamaged || bRifleDeadAt0Fallback);
			FString RifleFireDetail = FString::Printf(
				TEXT("board health %.0f to %.0f, alive %s, %d burst(s)"), ServerBefore, HealthNow,
				Target.IsValid() && Target->IsAlive() ? TEXT("yes") : TEXT("no"), RifleAttempts);
			if (!bRifleDamaged)
			{
				const FRotator BoardAim = Target.IsValid() && Marine
					? (Target->GetActorLocation() + FVector(0.0f, 0.0f, 60.0f)
						- Marine->GetPawnViewLocation()).Rotation() : FRotator::ZeroRotator;
				const FString BoardAimText = Target.IsValid() && Marine
					? FString::Printf(TEXT("P=%.2f Y=%.2f"), BoardAim.Pitch, BoardAim.Yaw)
					: FString(TEXT("missing"));
				const FString MissCause = bForceRifleMiss
					? FString::Printf(TEXT("forced off-board aim offset P=+%.1f Y=+%.1f deg; "),
						RifleMissPitchOffsetDeg, RifleMissYawOffsetDeg)
					: FString();
				RifleFireDetail = FString::Printf(
					TEXT("SHOT MISSED: %sboard health stayed %.0f, alive %s, pitch %.1f, %d burst(s), no damage seen %.2f s after release (%.2f s after press); rifle ammo %d to %d; press aim P=%.2f Y=%.2f vs board aim %s; client eye %s; board %s"),
					*MissCause, ServerBefore, Target.IsValid() && Target->IsAlive() ? TEXT("yes") : TEXT("no"),
					Target.IsValid() ? Target->GetPivotPitch() : 0.0f, RifleAttempts,
					RifleReleaseTime >= 0.0f ? TotalTime - RifleReleaseTime : -1.0f,
					RiflePressTime >= 0.0f ? TotalTime - RiflePressTime : -1.0f,
					RifleAmmoBefore, RifleAmmoAfter, RiflePressAimPitch, RiflePressAimYaw, *BoardAimText,
					Marine ? *Marine->GetPawnViewLocation().ToCompactString() : TEXT("missing"),
					Target.IsValid() ? *Target->GetActorLocation().ToCompactString() : TEXT("missing"));
				UE_LOG(LogAetherwakeEmpires, Error, TEXT("[NetProjectileObserve] rifle fire failure: %s"), *RifleFireDetail);
			}
			Check(bRifleDamaged, TEXT("rifle fire lowers board health on the client"), RifleFireDetail);
			const bool bClientWaitDeadOk = bClientDeadProbeStarted && bClientDeadProbeDone
				&& bClientDeadProbeHandshakeSeen && !bClientDeadProbeBroken
				&& !bClientStartedWhileDead100
				&& FMath::IsNearlyEqual(bClientDeadProbeHealth, 100.0f, 0.5f);
			Check(bClientWaitDeadOk, TEXT("client waits while the board is dead at 100 health"),
				bClientWaitDeadOk
					? FString::Printf(TEXT("client board health %.0f, alive no for %.2f s after RifleBoardReady; started while dead no; board restored alive at 100 before firing"),
						bClientDeadProbeHealth, bClientDeadProbeHeldSeconds)
					: FString::Printf(TEXT("client did not wait on the dead 100-health board: probe started %s, finished %s, held %.2f s, handshake seen %s, broken %s, started while dead %s"),
						bClientDeadProbeStarted ? TEXT("yes") : TEXT("no"), bClientDeadProbeDone ? TEXT("yes") : TEXT("no"),
						bClientDeadProbeHeldSeconds, bClientDeadProbeHandshakeSeen ? TEXT("yes") : TEXT("no"),
						bClientDeadProbeBroken ? TEXT("yes") : TEXT("no"), bClientStartedWhileDead100 ? TEXT("yes") : TEXT("no")));
			const bool bClientStartAliveOk = bClientDeadProbeDone && bClientPressedOnlyWhenAlive100
				&& !bClientStartedWhileDead100;
			Check(bClientStartAliveOk, TEXT("client starts the rifle only when the board is alive at 100 health"),
				FString::Printf(TEXT("board alive at the rifle press %s, dead-at-100 wait finished %s, started while dead %s"),
					bClientPressedOnlyWhenAlive100 ? TEXT("yes") : TEXT("no"), bClientDeadProbeDone ? TEXT("yes") : TEXT("no"),
					bClientStartedWhileDead100 ? TEXT("yes") : TEXT("no")));
			Finish();
			return;
		}
	}
}

void ASRNetProjectileObserver::TickSingleShot()
{
	APlayerController* PC = Cast<APlayerController>(Marine->GetController());
	ASRWeaponBase* Gun = Marine->GetEquippedWeapon();
	if (!PC || !Gun)
	{
		return;
	}
	const FVector Spot(-700.0f, 0.0f, 98.0f);
	if (SingleStage == 0)
	{
		if (FVector::Dist2D(Marine->GetActorLocation(), Spot) > 250.0f)
		{
			return;
		}
		// Wait a moment after arrival, as the burst flow does, so every board has its real
		// replicated place before this path picks the middle board.
		if (SingleTime <= 0.0f)
		{
			SingleTime = TotalTime;
			return;
		}
		if (TotalTime - SingleTime < 1.0f || !Marine->IsInputContextReady())
		{
			return;
		}
		SingleStage = 1;
		SingleTime = TotalTime;
	}

	if (!Target.IsValid())
	{
		// The burst flow picks the board; this path never runs it, so pick it here.
		if (UWorld* World = GetWorld())
		{
			float BestY = 100000.0f;
			for (TActorIterator<ASRShootTarget> It(World); It; ++It)
			{
				const float AbsY = FMath::Abs(It->GetActorLocation().Y);
				if (AbsY < BestY)
				{
					BestY = AbsY;
					Target = *It;
				}
			}
		}
		return;
	}

	// Hold the aim on the board every frame, as the burst case does.
	const FRotator Want = (Target->GetActorLocation() + FVector(0.0f, 0.0f, 60.0f)
		- Marine->GetPawnViewLocation()).Rotation();
	PC->ClientSetRotation(FRotator(Want.Pitch, Want.Yaw, 0.0f), true);

	if (bSwitchAfterShot && SingleStage >= 2)
	{
		if (ASRWeaponBase* Fired = SingleFiredWeapon.Get())
		{
			if (Fired->GetCurrentAmmo() < SingleAmmoBefore)
			{
				SingleAmmoAfter = Fired->GetCurrentAmmo();
			}
			if (Fired->GetProjectileImpactSpawnCount() > SingleWeaponSpawnBefore && bSingleSwitchSeen)
			{
				bSingleImpactAfterSwitch = true;
				SingleImpactTime = TotalTime;
			}
		}
		if (!bSingleSwitchSeen && Marine->GetEquippedWeapon() != SingleFiredWeapon.Get())
		{
			bSingleSwitchSeen = true;
			SingleSwitchTime = TotalTime;
			UE_LOG(LogAetherwakeEmpires, Warning,
				TEXT("[NetProjectileObserve] weapon switch seen before impact: old=%s oldValid=%d new=%s fallbackCount=%d t=%.3f"),
				SingleFiredWeapon.IsValid() ? *SingleFiredWeapon->GetName() : TEXT("gone"), SingleFiredWeapon.IsValid() ? 1 : 0,
				Marine->GetEquippedWeapon() ? *Marine->GetEquippedWeapon()->GetName() : TEXT("none"),
				Marine->GetProjectileImpactFallbackSpawnCount(), TotalTime);
		}
		if (bSingleSwitchSeen && !bSingleImpactAfterSwitch)
		{
			if (Marine->GetProjectileImpactFallbackSpawnCount() > SingleFallbackSpawnBefore)
			{
				bSingleImpactAfterSwitch = true;
				SingleImpactTime = TotalTime;
				UE_LOG(LogAetherwakeEmpires, Warning,
					TEXT("[NetProjectileObserve] fallback impact seen after switch: oldValid=%d fallbackCount %d to %d t=%.3f"),
					SingleFiredWeapon.IsValid() ? 1 : 0, SingleFallbackSpawnBefore,
					Marine->GetProjectileImpactFallbackSpawnCount(), TotalTime);
			}
			else if (UWorld* World = GetWorld())
			{
				for (TActorIterator<ASRImpactEffect> It(World); It; ++It)
				{
					if (It->GetOwner() == Marine || (SingleFiredWeapon.IsValid() && It->GetOwner() == SingleFiredWeapon.Get()))
					{
						bSingleImpactAfterSwitch = true;
						SingleImpactTime = TotalTime;
						UE_LOG(LogAetherwakeEmpires, Warning,
							TEXT("[NetProjectileObserve] impact actor seen after switch: effect=%s owner=%s oldValid=%d t=%.3f"),
							*It->GetName(), It->GetOwner() ? *It->GetOwner()->GetName() : TEXT("none"),
							SingleFiredWeapon.IsValid() ? 1 : 0, TotalTime);
						break;
					}
				}
			}
		}
	}

	if (SingleStage == 1)
	{
		if (TotalTime - SingleTime > 0.4f)
		{
			SingleAmmoBefore = Gun->GetCurrentAmmo();
			SingleAmmoAfter = SingleAmmoBefore;
			SinglePressTime = TotalTime;
			SingleHealthBefore = Target->GetHealth();
			SingleFiredWeapon = Gun;
			SingleFallbackSpawnBefore = Marine->GetProjectileImpactFallbackSpawnCount();
			SingleWeaponSpawnBefore = Gun->GetProjectileImpactSpawnCount();
			// Read and report the aim at the press, like the burst flow, so the host can
			// compare it against the aim the server holds at bolt 1.
			const FRotator PressAim = PC->GetControlRotation();
			UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[NetProjectileObserve] client aim at the press: P=%.2f Y=%.2f"),
				PressAim.Pitch, PressAim.Yaw);
			Marine->FindComponentByClass<USRMarineTestComponent>()->Server_TestClientPressAim(1, PressAim.Pitch, PressAim.Yaw);
			SRTestInput::SendKey(PC, EKeys::LeftMouseButton, true);
			SingleTime = TotalTime;
			SingleStage = 2;
		}
		return;
	}

	if (SingleStage == 2 && TotalTime - SingleTime > 0.05f)
	{
		SRTestInput::SendKey(PC, EKeys::LeftMouseButton, false);
		SingleTime = TotalTime;
		SingleStage = 3;
		return;
	}

	if (SingleStage == 3 && TotalTime - SingleTime > 2.0f)
	{
		if (!bSwitchAfterShot)
		{
			SingleAmmoAfter = Gun->GetCurrentAmmo();
		}
		SingleHealthAfter = Target.IsValid() ? Target->GetHealth() : -1.0f;
		if (Marine)
		{
			Marine->FindComponentByClass<USRMarineTestComponent>()->Server_TestClientAmmo(SingleAmmoBefore, SingleAmmoAfter);
		}
		SingleTime = TotalTime;
		SingleStage = 4;
		return;
	}

	// Keep the client alive until the server acknowledges the ammo report. Quitting in the
	// same frame as the RPC can close the link before the report reaches the host under lag.
	if (SingleStage == 4)
	{
		const bool bAmmoSeen = Marine && Marine->FindComponentByClass<USRMarineTestComponent>()->HasTestSingleShotAmmoSeen();
		if (!bAmmoSeen && TotalTime - SingleTime < 5.0f)
		{
			return;
		}
		Check(SingleAmmoAfter == SingleAmmoBefore - 1, TEXT("client fires a single round"),
			FString::Printf(TEXT("ammo %d to %d"), SingleAmmoBefore, SingleAmmoAfter));
		Check(SingleHealthBefore > 0.0f && SingleHealthAfter > 0.0f && SingleHealthAfter < SingleHealthBefore,
			TEXT("single round lowers board health on the client"),
			FString::Printf(TEXT("board health %.0f to %.0f"), SingleHealthBefore, SingleHealthAfter));
		if (bSwitchAfterShot)
		{
			ASRWeaponBase* NowWeapon = Marine ? Marine->GetEquippedWeapon() : nullptr;
			Check(bSingleSwitchSeen && NowWeapon && NowWeapon != SingleFiredWeapon.Get(),
				TEXT("client switches weapon before the bolt impact"),
				FString::Printf(TEXT("switch seen %s at %.2f s after press, old weapon valid %s, now %s"),
					bSingleSwitchSeen ? TEXT("yes") : TEXT("no"), SingleSwitchTime >= 0.0f && SinglePressTime >= 0.0f ? SingleSwitchTime - SinglePressTime : -1.0f,
					SingleFiredWeapon.IsValid() ? TEXT("yes") : TEXT("no"), NowWeapon ? *NowWeapon->GetName() : TEXT("none")));
			const int32 FallbackSpawns = Marine ? Marine->GetProjectileImpactFallbackSpawnCount() - SingleFallbackSpawnBefore : 0;
			Check(bSingleImpactAfterSwitch && FallbackSpawns > 0 && !SingleFiredWeapon.IsValid(),
				TEXT("client shows the impact after the old weapon is gone"),
				FString::Printf(TEXT("impact seen after switch %s, fallback spawns %d, old weapon valid %s, time after switch %.2f s"),
					bSingleImpactAfterSwitch ? TEXT("yes") : TEXT("no"), FallbackSpawns,
					SingleFiredWeapon.IsValid() ? TEXT("yes") : TEXT("no"),
					SingleImpactTime >= 0.0f && SingleSwitchTime >= 0.0f ? SingleImpactTime - SingleSwitchTime : -1.0f));
		}
		Finish();
	}
}

void ASRNetProjectileObserver::Check(bool bCondition, const FString& Step, const FString& Detail)
{
	++Checks;
	const FString Line = FString::Printf(TEXT("%s  %-46s %s"), bCondition ? TEXT("PASS") : TEXT("FAIL"), *Step, *Detail);
	Results.Add(Line);
	if (bCondition)
	{
		UE_LOG(LogAetherwakeEmpires, Log, TEXT("[NetProjectileObserve] %s"), *Line);
	}
	else
	{
		++Failures;
		UE_LOG(LogAetherwakeEmpires, Error, TEXT("[NetProjectileObserve] %s"), *Line);
	}
}

void ASRNetProjectileObserver::Finish()
{
	if (bFinished)
	{
		return;
	}
	bFinished = true;
	Results.Insert(bExactAim ? TEXT("mode: spread off, exact-aim checks") : TEXT("mode: normal game spread, spread-aware checks"), 0);
	if (bRapidRePress)
	{
		Results.Insert(TEXT("fire mode: rapid release and re-press"), 1);
	}

	// Hit-flash message numbers: the host numbers each hit-flash multicast it sends, and this
	// copy counts gaps plus any trailing messages the host sent that never arrived.
	if (Target.IsValid())
	{
		const int32 SendCount = SRGetHitFlashLastSeen(Target.Get());
		const int32 ReceivedCount = SRGetHitFlashReceivedCount(Target.Get());
		const int32 ShownCount = SRGetHitFlashShownCount(Target.Get());
		const int32 GapMisses = SRGetHitFlashMissedCount(Target.Get());
		const int32 MissedMessages = FMath::Max(GapMisses, SendCount - ReceivedCount);
		const FString FlashMessageLine = FString::Printf(
			TEXT("hit-flash messages: host sent %d, client received %d, shown %d, missed %d"),
			SendCount, ReceivedCount, ShownCount, FMath::Max(MissedMessages, 0));
		Results.Add(FlashMessageLine);
		UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[NetProjectileObserve] %s"), *FlashMessageLine);
	}

	// Real packet counters for this client's link, read from the engine's own connection:
	// incoming = host-to-client packets detected missing, outgoing = client-to-host packets
	// the host did not acknowledge. A missed rock or flash points here when they are above zero.
	if (APlayerController* ReportPC = FindLocalController())
	{
		if (UNetConnection* Conn = ReportPC->GetNetConnection())
		{
			const FString LossLine = FString::Printf(
				TEXT("dropped packets on the client link: incoming %d (host to client), outgoing %d (client to host)"),
				Conn->InTotalPacketsLost, Conn->OutTotalPacketsLost);
			Results.Add(LossLine);
			UE_LOG(LogAetherwakeEmpires, Log, TEXT("[NetProjectileObserve] %s"), *LossLine);
		}
	}

	const FString Summary = FString::Printf(TEXT("RESULT: %s (%d checks, %d failed)"),
		Failures == 0 ? TEXT("PASS") : TEXT("FAIL"), Checks, Failures);
	Results.Add(Summary);
	UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[NetProjectileObserve] %s"), *Summary);

	TArray<FString> Lines;
	Lines.Add(SRBuildMarker());
	Lines.Append(Results);
	const FString Path = FPaths::ProjectSavedDir() / TEXT("NetProjectileObserveReport.txt");
	FFileHelper::SaveStringToFile(FString::Join(Lines, TEXT("\n")) + TEXT("\n"), *Path);

	if (APlayerController* PC = FindLocalController())
	{
		// Keep the process alive after writing the report so the final reliable report RPCs
		// can flush under client latency before the network connection closes.
		FTimerDelegate QuitDelegate = FTimerDelegate::CreateWeakLambda(this, [this, PC]()
		{
			UKismetSystemLibrary::QuitGame(this, PC, EQuitPreference::Quit, false);
		});
		GetWorldTimerManager().SetTimer(FinishTimer, QuitDelegate, 8.0f, false);
	}
	else
	{
		FPlatformMisc::RequestExit(false);
	}
}
