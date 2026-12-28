#include "Tests/SRNetProjectileTest.h"
#include "Tests/SRMarineTestComponent.h"
#include "Tests/SRNetTestSwitch.h"
#include "Tests/SRNetTestState.h"
#include "Tests/SRTestShootTarget.h"
#include "Tests/SRTestWeapons.h"

#include "Cover/SRCoverComponent.h"
#include "Engine/World.h"
#include "InputCoreTypes.h"
#include "Tests/SRTestInput.h"
#include "EngineUtils.h"
#include "Game/SRShootTarget.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerController.h"
#include "Kismet/GameplayStatics.h"
#include "Kismet/KismetSystemLibrary.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Player/SRMarineCharacter.h"
#include "Tests/SRShotLog.h"
#include "SRTunables.h"
#include "AetherwakeEmpires.h"
#include "Weapons/SRImpactEffect.h"
#include "Weapons/SRProjectile.h"
#include "Weapons/SRRifle.h"
#include "Weapons/SRWeaponBase.h"

namespace
{
	USRMarineTestComponent* SRProjectileMarineTest(const ASRMarineCharacter* Marine)
	{
		return Marine ? Marine->FindComponentByClass<USRMarineTestComponent>() : nullptr;
	}

	ASRNetTestState* SRGetTargetTestState(const ASRShootTarget* Target)
	{
		return Target ? ASRNetTestState::Find(Target->GetWorld()) : nullptr;
	}

	void SRResetTargetHealth(ASRShootTarget* Target, float NewHealth)
	{
		if (!Target || !Target->HasAuthority() || !SRGetTargetTestState(Target))
		{
			return;
		}
		if (ASRTestShootTarget* TestTarget = Cast<ASRTestShootTarget>(Target))
		{
			TestTarget->SetMinHealthOnHit(0.0f);
		}
		Target->MaxHealth = NewHealth;
		Target->Respawn();
		Target->StopHitReaction();
		if (ASRNetTestState* State = SRGetTargetTestState(Target))
		{
			State->RecordTargetReset(NewHealth);
		}
	}

	FRotator SRNormalizeAim(const FRotator& Aim)
	{
		return FRotator(FRotator::NormalizeAxis(Aim.Pitch), FRotator::NormalizeAxis(Aim.Yaw), 0.0f);
	}

	/** Server aim for a shot: the frozen press aim during a client burst, else the controller aim. */
	FRotator SRServerAimCopy(ASRMarineCharacter* Marine)
	{
		if (ASRWeaponBase* Weapon = Marine ? Marine->GetEquippedWeapon() : nullptr)
		{
			if (Weapon->HasFrozenBurstAim())
			{
				return SRNormalizeAim(Weapon->GetFrozenBurstAim());
			}
		}
		return SRNormalizeAim(Marine ? Marine->GetControlRotation() : FRotator::ZeroRotator);
	}

	float SRAngleBetweenAims(const FRotator& A, const FRotator& B)
	{
		const float Dot = FMath::Clamp(FVector::DotProduct(A.Vector(), B.Vector()), -1.0f, 1.0f);
		return FMath::RadiansToDegrees(FMath::Acos(Dot));
	}

	/** How far a bolt's launch line misses the eye aim point for a given control aim. */
	float SRShotAimErrorCm(UWorld* World, ASRMarineCharacter* ShooterMarine, ASRProjectile* Projectile,
		const FRotator& ControlAim)
	{
		if (!World || !ShooterMarine || !Projectile)
		{
			return -1.0f;
		}
		const FRotator AimRot = SRNormalizeAim(ControlAim);
		const FVector AimDir = AimRot.Vector();
		const FVector Eye = ShooterMarine->GetPawnViewLocation();
		const FVector Spawn = Projectile->GetActorLocation();
		const FVector Flight = Projectile->GetVelocity().GetSafeNormal();
		const float Range = ShooterMarine->GetEquippedWeapon()
			? ShooterMarine->GetEquippedWeapon()->GetStats().Range : 12000.0f;

		FCollisionQueryParams Params(SCENE_QUERY_STAT(SRHostShotAimCheck), true, ShooterMarine);
		if (ASRWeaponBase* Weapon = ShooterMarine->GetEquippedWeapon())
		{
			Params.AddIgnoredActor(Weapon);
		}
		for (TActorIterator<ASRImpactEffect> It(World); It; ++It)
		{
			Params.AddIgnoredActor(*It);
		}
		for (TActorIterator<ASRProjectile> It(World); It; ++It)
		{
			Params.AddIgnoredActor(*It);
		}
		FHitResult Hit;
		const FVector EyeEnd = Eye + AimDir * Range;
		const FVector AimPoint = World->LineTraceSingleByChannel(Hit, Eye, EyeEnd, ECC_Visibility, Params)
			? Hit.ImpactPoint : EyeEnd;
		const FVector ToAim = AimPoint - Spawn;
		const float AlongFlight = FVector::DotProduct(ToAim, Flight);
		return AlongFlight >= 0.0f
			? FVector::Dist(Spawn + Flight * AlongFlight, AimPoint)
			: FVector::Dist(Spawn, AimPoint);
	}

	void SRConfigureTestSpread(ASRWeaponBase* Weapon, bool bExactAim)
	{
		if (Weapon)
		{
			SRSetTestSpreadEnabled(Weapon, !bExactAim);
			if (!bExactAim)
			{
				SRSetTestSpreadStream(Weapon, 20261218);
			}
		}
	}

	FString SRHitHeightNote(const ASRShootTarget* Target, const FVector& HitLocation, bool bOnBoard)
	{
		if (!bOnBoard)
		{
			return TEXT("not on the board face");
		}
		// The board face is the 1.4 m body on the floor pivot, so its centre is 70 cm up.
		const float CentreZ = Target ? Target->GetActorLocation().Z + 70.0f : 0.0f;
		const float Offset = HitLocation.Z - CentreZ;
		return Offset < 0.0f
			? FString::Printf(TEXT("low hit, %.0f cm below the board centre at height %.0f cm"), -Offset, HitLocation.Z)
			: FString::Printf(TEXT("on the board face, %.0f cm above the board centre at height %.0f cm"), Offset, HitLocation.Z);
	}
}

ASRNetProjectileTest::ASRNetProjectileTest()
{
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.TickInterval = 0.0f;
}

void ASRNetProjectileTest::LogClientBurst(int32 AmmoBefore, int32 AmmoAfter, int32 BoltsSpawned)
{
	const int32 Rounds = AmmoBefore >= 0 && AmmoAfter >= 0 ? FMath::Max(AmmoBefore - AmmoAfter, 0) : -1;
	const int32 MissingBolts = Rounds >= 0 ? FMath::Max(Rounds - BoltsSpawned, 0) : -1;
	SRShotLog(FString::Printf(TEXT("client burst: server ammo %d to %d, %d rounds, bolts spawned %d, rounds with no bolt %d%s"),
		AmmoBefore, AmmoAfter, Rounds, BoltsSpawned, MissingBolts,
		MissingBolts > 0 ? TEXT(" (a round left no bolt)") : TEXT("")));
}

APlayerController* ASRNetProjectileTest::FindLocalController() const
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

ASRMarineCharacter* ASRNetProjectileTest::FindHostMarine() const
{
	APlayerController* LocalPC = FindLocalController();
	return LocalPC ? Cast<ASRMarineCharacter>(LocalPC->GetPawn()) : nullptr;
}

ASRMarineCharacter* ASRNetProjectileTest::FindOtherMarine() const
{
	UWorld* World = GetWorld();
	if (!World)
	{
		return nullptr;
	}
	ASRMarineCharacter* Host = FindHostMarine();
	for (TActorIterator<ASRMarineCharacter> It(World); It; ++It)
	{
		if (*It != Host && It->GetController())
		{
			return *It;
		}
	}
	return nullptr;
}

void ASRNetProjectileTest::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);

	if (bFinished)
	{
		return;
	}

	TotalTime += DeltaSeconds;
	StepTime += DeltaSeconds;

	// Subscribe to the client's current weapon once it exists, and again if a switch replaces it.
	if (Other)
	{
		ASRWeaponBase* Equipped = Other->GetEquippedWeapon();
		if (Equipped && Equipped != BoundWeapon.Get())
		{
			if (ASRWeaponBase* Old = BoundWeapon.Get())
			{
				Old->OnProjectileSpawned.Remove(SpawnHandle);
			}
			SpawnHandle = Equipped->OnProjectileSpawned.AddUObject(this, &ASRNetProjectileTest::OnBoltSpawned);
			SRConfigureTestSpread(Equipped, bExactAim);
			BoundWeapon = Equipped;
		}
	}

	// Keep resending the target's ordered death and respawn history during the test. A client
	// that missed a state replays every missing death and respawn in order.
	if (GetNetMode() != NM_Client && Target && TotalTime >= NextAliveStateResendTime)
	{
		Target->BroadcastAliveStateSnapshot();
		NextAliveStateResendTime = TotalTime + 1.0f;
	}

	// Optional packet loss and latency on the host's link to the client. The client's
	// own settings only apply to packets the client sends, so these test the other way.
	if (!bHostLossApplied && GetNetMode() != NM_Client)
	{
		bHostLossApplied = true;
		if (APlayerController* HostPC = FindLocalController())
		{
			int32 HostLossPercent = 0;
			if (FParse::Value(FCommandLine::Get(), TEXT("SRHostLoss="), HostLossPercent) && HostLossPercent > 0)
			{
				HostPC->ConsoleCommand(FString::Printf(TEXT("Net PktLoss=%d"), HostLossPercent));
				UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[NetProjectile] host link packet loss %d percent"), HostLossPercent);
			}
			int32 HostLagMs = 0;
			if (FParse::Value(FCommandLine::Get(), TEXT("SRHostLag="), HostLagMs) && HostLagMs > 0)
			{
				const FString LagReply = HostPC->ConsoleCommand(FString::Printf(TEXT("Net PktLag=%d"), HostLagMs));
				HostPC->ConsoleCommand(FString::Printf(TEXT("Net PktLagVariance=%d"), FMath::Max(1, HostLagMs / 4)));
				UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[NetProjectile] host link latency %d ms: %s"),
					HostLagMs, *LagReply.TrimStartAndEnd());
			}
		}
	}

	if (Phase == 0)
	{
		if (!Other)
		{
			Other = FindOtherMarine();
		}
		if (!Other)
		{
			if (TotalTime > 30.0f)
			{
				Check(false, TEXT("client joined"), TEXT("no second player after 30 s"));
				Finish();
			}
			return;
		}

		if (USRCoverComponent* Cover = Other->GetCoverComponent())
		{
			Cover->ExitCover();
		}
		if (UCharacterMovementComponent* Move = Other->GetCharacterMovement())
		{
			Move->StopMovementImmediately();
			Move->SetMovementMode(MOVE_Walking);
		}

		// Keep the host's own body out of the firing lane.
		if (ASRMarineCharacter* HostPawn = FindHostMarine())
		{
			HostPawn->SetActorLocation(FVector(200.0f, 600.0f, 98.0f), false, nullptr, ETeleportType::TeleportPhysics);
		}

		// A clear lane 12 m east of the middle board, facing west.
		Other->SetActorLocation(FVector(-700.0f, 0.0f, 100.0f), false, nullptr, ETeleportType::TeleportPhysics);
		Other->SetActorRotation(FRotator(0.0f, 180.0f, 0.0f));
		if (AController* AimController = Other->GetController())
		{
			AimController->SetControlRotation(FRotator(0.0f, 180.0f, 0.0f));
		}

		UWorld* World = GetWorld();
		if (World)
		{
			// The board closest to Y=0 is unique in this level (Y 0, +-500, +-1000), so distance
			// alone picks the same actor on both machines. Actor names differ per machine and
			// must not be used to choose.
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
			if (Target && !Target->IsA<ASRTestShootTarget>())
			{
				ASRShootTarget* OldTarget = Target;
				FActorSpawnParameters SpawnParams;
				SpawnParams.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
				if (ASRTestShootTarget* TestTarget = World->SpawnActor<ASRTestShootTarget>(
					ASRTestShootTarget::StaticClass(), OldTarget->GetActorTransform(), SpawnParams))
				{
					Target = TestTarget;
					OldTarget->Destroy();
				}
			}
			if (Target)
			{
				const FVector Where = Target->GetActorLocation();
				UE_LOG(LogAetherwakeEmpires, Log, TEXT("[NetProjectile] host watches board %s at X %.0f Y %.0f Z %.0f"),
					*Target->GetActorNameOrLabel(), Where.X, Where.Y, Where.Z);
			}
			for (TActorIterator<ASRImpactEffect> It(World); It; ++It)
			{
				++ImpactsBaseline;
			}
		}
		// The normal burst runs on a 100-health board. The aim check must stand on its own,
		// not on a larger health margin.
		if (Target)
		{
			if (ASRNetTestState* State = SRGetTargetTestState(Target))
			{
				State->SetTestTarget(Target);
				State->SetClientBurstFinalAmmo(-1);
			}
			SRResetTargetHealth(Target, 100.0f);
		}
		if (Other)
		{
			if (USRMarineTestComponent* OtherTest = Other->FindComponentByClass<USRMarineTestComponent>())
			{
				OtherTest->ResetTestFiringState();
			OtherTest->ResetTestClientRifleAmmo();
			}
			if (ASRWeaponBase* ClientWeapon = Other->GetEquippedWeapon())
			{
				SRConfigureTestSpread(ClientWeapon, bExactAim);
					ClientBurstWeapon = ClientWeapon;
				// Snapshot the starting ammo before the client fires or switches weapons.
				ClientAmmoBefore = ClientWeapon->GetCurrentAmmo();
			}
		}
		if (ASRMarineCharacter* HostPawn = FindHostMarine())
		{
			if (ASRWeaponBase* HostWeapon = HostPawn->GetEquippedWeapon())
			{
				SRConfigureTestSpread(HostWeapon, bExactAim);
			}
		}
		HealthBefore = Target ? Target->GetHealth() : -1.0f;
		// The box is taken now, while the board stands: later the board may be down, and its
		// fallen box would no longer hold the place where the first bolts hit it.
		BoardBox = Target ? Target->GetComponentsBoundingBox(true).ExpandBy(20.0f) : FBox(ForceInit);
		if (Target)
		{
			NormalRockSeconds = Target->RockSeconds;
		}
		if (Target && bRockingMiss)
		{
			// Long enough for the second bolt to end by range while the first hit still rocks it.
			Target->RockSeconds = 5.0f;
		}
		if (ASRNetTestState* State = SRGetTargetTestState(Target))
		{
			State->SetTestState(ESRNetProjectileTestState::Idle);
		}
		Phase = 1;
		StepTime = 0.0f;
		return;
	}

	if (Phase == 1)
	{
		// Watch from the first frame: a bolt lives only about 0.2 s.
		int32 ImpactsNow = 0;
		// Read the client's ammo on the server once, so the report can compare the rounds
		// fired with the bolts that reached the server.
		if (ClientAmmoBefore < 0 && Other && ClientBurstWeapon.IsValid())
		{
			ClientAmmoBefore = ClientBurstWeapon->GetCurrentAmmo();
		}
		// Under lag the first read can land after the first miss shot, and the client's
		// pre-shot report can arrive after final ammo is published. Always take the
		// client's higher pre-shot ammo, so the server count covers both client shots.
		if (Other && ClientBurstWeapon.IsValid())
		{
			// Ignore a value from another weapon, such as the 30-round rifle.
			const int32 ReportedBefore = SRProjectileMarineTest(Other)->GetTestClientAmmoBefore();
			if (ReportedBefore > ClientAmmoBefore
				&& ReportedBefore <= ClientBurstWeapon->GetMagazineSize())
			{
				ClientAmmoBefore = ReportedBefore;
			}
		}
		// Publish the server's final ammo once the client has stopped firing and the server
		// has seen all of its fire presses, so the client reports the same value the server holds.
		if (Other && ClientBurstWeapon.IsValid())
		{
			const int32 ServerAmmoNow = ClientBurstWeapon->GetCurrentAmmo();
			const bool bClientStoppedFiring = SRProjectileMarineTest(Other)->HasTestFiringStopped();
			const int32 RequiredFireStarts = bMissOne ? 2 : 1;
			const USRMarineTestComponent* OtherTest = Other->FindComponentByClass<USRMarineTestComponent>();
			const bool bAllPressesSeen = OtherTest && OtherTest->GetTestFireStartCount() >= RequiredFireStarts;
			if (Target && ClientAmmoBefore >= 0 && bClientStoppedFiring && bAllPressesSeen
				&& ClientAmmoBefore - ServerAmmoNow >= 1
				&& (!bClientBurstFinalAmmoSet || PublishedClientFinalAmmo != ServerAmmoNow))
			{
				bClientBurstFinalAmmoSet = true;
				PublishedClientFinalAmmo = ServerAmmoNow;
				if (ASRNetTestState* State = SRGetTargetTestState(Target))
				{
					State->SetClientBurstFinalAmmo(ServerAmmoNow);
				}
				UE_LOG(LogAetherwakeEmpires, Warning,
					TEXT("[NetProjectile] server final ammo %d published at %.2f s after the client stopped firing"),
					ServerAmmoNow, StepTime);
			}
			// Keep the weapon's ammo replication alive until the client's own copy catches
			// the final value; host-link loss can drop the last ammo update.
			if (bClientBurstFinalAmmoSet && SRProjectileMarineTest(Other)->GetTestClientAmmoAfter() != PublishedClientFinalAmmo)
			{
				ClientBurstWeapon->ForceNetUpdate();
			}
		}
		// Every client bolt is added to BoltTraces the moment it spawns (see OnBoltSpawned), so this
		// block only follows them. A tick scan for actors could miss a bolt that hit and vanished
		// between two ticks, and the count then fell short of the rounds fired.
		if (UWorld* World = GetWorld())
		{
			bSawBolt |= BoltTraces.Num() > 0;

			// Follow each bolt to its end, so the report can say which shot landed and which one
			// vanished or missed.
			for (int32 Index = 0; Index < BoltTraces.Num(); ++Index)
			{
				FBoltTrace& Trace = BoltTraces[Index];
				if (Trace.bGone)
				{
					continue;
				}
				if (const AActor* BoltActor = Trace.Actor.Get())
				{
					Trace.LastTime = TotalTime;
					Trace.LastLocation = BoltActor->GetActorLocation();
					// One mid-flight line per bolt, so its path is in the log and not only its ends.
					const float Travelled = FVector::Dist(Trace.LastLocation, Trace.SpawnLocation);
					if (!Trace.bFlightLogged && Travelled > 500.0f)
					{
						Trace.bFlightLogged = true;
						UE_LOG(LogAetherwakeEmpires, Warning,
							TEXT("[NetProjectile] bolt %d flying at %s, %.0f cm from the shot after %.2f s, board pitch %.1f"),
							Index + 1, *Trace.LastLocation.ToCompactString(), Travelled,
							Trace.LastTime - Trace.SpawnTime, Target ? Target->GetPivotPitch() : 0.0f);
					}
				}
				else
				{
					Trace.bGone = true;
				}
			}
			for (TActorIterator<ASRImpactEffect> It(World); It; ++It)
			{
				++ImpactsNow;
				if (!ClientImpacts.Contains(*It))
				{
					ClientImpacts.Add(*It);
					UE_LOG(LogAetherwakeEmpires, Log, TEXT("[NetProjectile] impact %d at %s, %.0f cm from the board, board health %.0f"),
						ClientImpacts.Num(), *It->GetActorLocation().ToCompactString(),
						Target ? FVector::Dist(It->GetActorLocation(), Target->GetActorLocation()) : -1.0f,
						Target ? Target->GetHealth() : -1.0f);
				}
			}
		}
			// Bolt hits are recorded by the bolt's own hit event in OnBoltHit. Impact sparks are
			// not matched to bolts here: a leftover spark near where a bolt times out would turn
			// a real miss into a false "hit something else".

			// One line per bolt as it ends, so a shot that missed is visible in the log and not
			// only as a health change: where it started, where it stopped, how far the board rocked.
			for (int32 Index = 0; Index < BoltTraces.Num(); ++Index)
			{
				FBoltTrace& Trace = BoltTraces[Index];
				if (Trace.bLogged || !Trace.bGone)
				{
					continue;
				}
				Trace.bLogged = true;
				Trace.EndBoardPitch = Target ? Target->GetPivotPitch() : 0.0f;
				if (Trace.bHit)
				{
					const bool bOnBoard = Target && BoardBox.IsInsideOrOn(Trace.HitLocation);
					UE_LOG(LogAetherwakeEmpires, Warning,
						TEXT("[NetProjectile] bolt %d spawned at %s, hit at %s (%.0f cm from the board at %s), %s, board pitch %.1f at the hit, %.2f s after the shot"),
						Index + 1, *Trace.SpawnLocation.ToCompactString(), *Trace.HitLocation.ToCompactString(),
						Target ? FVector::Dist(Trace.HitLocation, Target->GetActorLocation()) : -1.0f,
						Target ? *Target->GetActorLocation().ToCompactString() : TEXT("none"),
						*SRHitHeightNote(Target, Trace.HitLocation, bOnBoard),
						Trace.HitBoardPitch, Trace.LastTime - Trace.SpawnTime);
				}
				else
				{
					UE_LOG(LogAetherwakeEmpires, Warning,
						TEXT("[NetProjectile] bolt %d spawned at %s, no hit, last seen at %s (%.0f cm from the board), board pitch %.1f now, %.2f s after the shot"),
						Index + 1, *Trace.SpawnLocation.ToCompactString(), *Trace.LastLocation.ToCompactString(),
						Target ? FVector::Dist(Trace.LastLocation, Target->GetActorLocation()) : -1.0f,
						Trace.EndBoardPitch, Trace.LastTime - Trace.SpawnTime);
				}
			}
		bSawImpact |= ImpactsNow > ImpactsBaseline;

		if (Target)
		{
			const float HealthNow = Target->GetHealth();
			if (HealthNow != LastLoggedHealth)
			{
				UE_LOG(LogAetherwakeEmpires, Log, TEXT("[NetProjectile] board health %.0f at %.2f s, pitch %.1f, alive %d"),
					HealthNow, StepTime, Target->GetPivotPitch(), Target->IsAlive() ? 1 : 0);
				LastLoggedHealth = HealthNow;
			}
			if (!bDamaged && (HealthNow < HealthBefore || !Target->IsAlive()))
			{
				bDamaged = true;
				HealthAfter = HealthNow;
			}
			// One line when the server's board dies on the client's bolts, so the report can say
			// whether the fall is a server kill that failed to reach the client.
			if (!bLoggedClientKill && !Target->IsAlive())
			{
				bLoggedClientKill = true;
				// Any later round after the kill hits the wall behind the fallen board and is
				// counted apart from the board hits.
				BoardDownTime = StepTime;
				BoardDownHealth = HealthNow;
				UE_LOG(LogAetherwakeEmpires, Warning,
					TEXT("[NetProjectile] server board went down at %.2f s of the client phase, health %.0f, %d bolts and %d impacts seen"),
					StepTime, HealthNow, BoltTraces.Num(), ClientImpacts.Num());
			}
			if (Target->IsAlive())
			{
				MaxRockPitch = FMath::Max(MaxRockPitch, FMath::Abs(Target->GetPivotPitch()));
			}
			else
			{
				// Sample the client-kill fall here too: at high lag the board can respawn
				// before the burst finishes and Phase 2 starts.
				ClientKillFallPitch = FMath::Min(ClientKillFallPitch, Target->GetPivotPitch());
			}
			const bool bFlashingNow = Target->IsFlashing();
			if (bFlashingNow && !bWasFlashing)
			{
				FlashStartTime = TotalTime;
			}
			else if (!bFlashingNow && bWasFlashing)
			{
				LongestFlash = FMath::Max(LongestFlash, TotalTime - FlashStartTime);
			}
			// Count flashes by the board's own hit counter: a second hit inside the 0.09 s
			// flash keeps the colour white, so the rising edge alone misses it.
			FlashCount = Target->GetHitFlashShownCount();
			if (bFlashingNow)
			{
				SeenFlashColor = Target->GetCurrentColor();
				bSawWhiteFlash |= SeenFlashColor.R > 0.95f && SeenFlashColor.G > 0.95f && SeenFlashColor.B > 0.95f;
			}
			bWasFlashing = bFlashingNow;
			// The board can respawn, so remember that it went down at all.
			bTargetDied |= !Target->IsAlive();
		}

		// Switch the client's weapon after its bolt leaves, while that bolt is still in flight.
		if (bSwitchAfterShot && !bSwitchedAfterShot && Other && SingleBoltSpawnTime >= 0.0f
			&& StepTime - SingleBoltSpawnTime >= 0.08f)
		{
			ASRWeaponBase* OldWeapon = Other->GetEquippedWeapon();
			Other->Server_SwitchWeapon();
			bSwitchedAfterShot = true;
			UE_LOG(LogAetherwakeEmpires, Warning,
				TEXT("[NetProjectile] switched client weapon %.2f s after the client bolt spawned: old=%s new=%s"),
				StepTime - SingleBoltSpawnTime, OldWeapon ? *OldWeapon->GetName() : TEXT("none"),
				Other->GetEquippedWeapon() ? *Other->GetEquippedWeapon()->GetName() : TEXT("none"));
		}
		// The single-shot variant only waits for its one bolt and its impact, then a short pause so
		// the client can read the result on its own copy before this side quits.
		if (bSingleShot && bSawBolt && bSawImpact && SingleSeenTime < 0.0f)
		{
			SingleSeenTime = TotalTime;
		}
		// Wait for the single-shot client ammo report, so the server-count check can compare
		// it. The 8 s fallback keeps a lost report from hanging the run.
		const bool bClientSingleAmmoSeen = Other
			&& SRProjectileMarineTest(Other)->GetTestClientAmmoBefore() >= 0 && SRProjectileMarineTest(Other)->GetTestClientAmmoAfter() >= 0;
		if (bClientSingleAmmoSeen && SingleAmmoSeenTime < 0.0f)
		{
			SingleAmmoSeenTime = TotalTime;
		}
		// Keep the host alive for 2 s after the report so the client's acknowledgement can
		// arrive before the server quits.
		const bool bSingleAmmoAcked = bClientSingleAmmoSeen && SingleAmmoSeenTime >= 0.0f
			&& TotalTime - SingleAmmoSeenTime > 2.0f;
		const bool bSingleReady = bSingleShot && SingleSeenTime >= 0.0f
			&& TotalTime - SingleSeenTime > 3.0f
			&& (bSingleAmmoAcked || TotalTime - SingleSeenTime > 8.0f);
		// Wait for the client's settled ammo report, so the burst has stopped and its count is
		// final before this side ends the phase. A 24 s fallback after the last bolt bounds a
		// lost link.
		const bool bClientAmmoSeen = Other && bClientBurstFinalAmmoSet
			&& SRProjectileMarineTest(Other)->GetTestClientAmmoAfter() >= 0
			&& SRProjectileMarineTest(Other)->GetTestClientAmmoAfter() == PublishedClientFinalAmmo;
		// Do not end the phase while any spawned client bolt is still flying. Wait until every
		// trace has ended and written its end line, so the every-bolt-accounted check below
		// always evaluates a finished set of bolts. A fast ammo report can arrive before the
		// last bolt ends and must not cut the phase short.
		bool bAllBoltsFinished = true;
		for (const FBoltTrace& Trace : BoltTraces)
		{
			if (!Trace.bLogged)
			{
				bAllBoltsFinished = false;
				break;
			}
		}
		const bool bBurstDone = bSawBolt && bSawImpact && bDamaged && bTargetDied
			&& bAllBoltsFinished
			&& (bClientAmmoSeen || TotalTime - BoltTraces.Last().SpawnTime > 24.0f);
		// Miss modes finish their 45-health checks on the client before the host marked-shot
		// phase resets the board to 100 health. Wait for that report, the 8 s miss window, and
		// the client's ammo and press-aim reports, so missing values never run silently.
		USRMarineTestComponent* OtherComponent = Other ? Other->FindComponentByClass<USRMarineTestComponent>() : nullptr;
		const int32 MissPressShot = bMissOne ? 2 : 1;
		const bool bMissReportsSeen = OtherComponent
			&& OtherComponent->GetTestClientAmmoBefore() >= 0
			&& OtherComponent->GetTestClientAmmoAfter() >= 0
			&& OtherComponent->HasTestClientPressAimForShot(MissPressShot);
		const bool bMissBoltAndAimSeen = bClientServerPressAimKnown && BoltTraces.Num() >= 2;
		const bool bMissDone = bMissOne && StepTime >= 8.0f && OtherComponent
			&& OtherComponent->HasTestClientMissChecksDone() && bMissReportsSeen
			&& bMissBoltAndAimSeen;
		const bool bNormalBurstTimeout = !bMissOne && !bMissAll && StepTime > 28.0f && bAllBoltsFinished;
		const bool bMissTimeout = (bMissOne || bMissAll) && StepTime > 28.0f;
		if ((!bSingleShot && (bBurstDone || bMissDone || bNormalBurstTimeout || bMissTimeout))
			|| bSingleReady || (bSingleShot && StepTime > 20.0f))
		{
			// One line per client bolt: shot time, gap to the shot before it, where it went and
			// how it ended. A missing shot shows as a hole in the shot times.
			BoltLines.Reset();
			int32 RoundsFired = -1;
			int32 BoardHits = 0;
			int32 OtherHits = 0;
			int32 FlewOut = 0;
			int32 StillFlying = 0;
			if (Other)
			{
				// Use the client's own ammo report, because the client can switch to its
				// rifle after it reports. The pre-switch server snapshot is only a fallback.
				if (SRProjectileMarineTest(Other)->GetTestClientAmmoBefore() >= 0)
				{
					ClientAmmoBefore = SRProjectileMarineTest(Other)->GetTestClientAmmoBefore();
				}
				// A valid after value cannot exceed the starting ammo. Ignore a value from
				// the wrong weapon, such as the 30-round rifle after a switch.
				auto ValidAfterAmmo = [this](int32 Value)
				{
					return ClientAmmoBefore >= 0 && Value >= 0 && Value <= ClientAmmoBefore;
				};
				if (ValidAfterAmmo(SRProjectileMarineTest(Other)->GetTestClientAmmoAfter()))
				{
					ClientAmmoAfter = SRProjectileMarineTest(Other)->GetTestClientAmmoAfter();
				}
				else if (bClientBurstFinalAmmoSet && ValidAfterAmmo(PublishedClientFinalAmmo))
				{
					ClientAmmoAfter = PublishedClientFinalAmmo;
				}
				else
				{
					ClientAmmoAfter = -1;
				}
				RoundsFired = ClientAmmoBefore >= 0 && ClientAmmoAfter >= 0
					? FMath::Max(ClientAmmoBefore - ClientAmmoAfter, 0) : -1;
			}
			// A bolt counts for the board only when it stopped inside the board's own box. A hit on
			// the wall behind the board lies outside that box in X, so it counts as a miss.
			for (int32 Index = 0; Index < BoltTraces.Num(); ++Index)
			{
				const FBoltTrace& Trace = BoltTraces[Index];
				const float Age = FMath::Max(Trace.LastTime - Trace.SpawnTime, 0.0f);
				const float Gap = Index > 0 ? Trace.SpawnTime - BoltTraces[Index - 1].SpawnTime : 0.0f;
				const bool bHitBoard = Trace.bHit && Target && BoardBox.IsInsideOrOn(Trace.HitLocation);
				const FVector EndPoint = Trace.bHit ? Trace.HitLocation : Trace.LastLocation;
				const float EndFromBoardCm = Target ? FVector::Dist(EndPoint, Target->GetActorLocation()) : -1.0f;
				FString End;
				if (bHitBoard)
				{
					++BoardHits;
					End = FString::Printf(TEXT("hit the board (%s)"), *SRHitHeightNote(Target, Trace.HitLocation, true));
				}
				else if (Trace.bHit)
				{
					++OtherHits;
					End = FString::Printf(TEXT("hit something else (%s, %.0f cm from the board)"), *Trace.HitActor, EndFromBoardCm);
				}
				else if (Trace.bGone)
				{
					++FlewOut;
					End = FString::Printf(TEXT("no hit, flew out (%.0f cm from the board)"), EndFromBoardCm);
				}
				else
				{
					++StillFlying;
					End = FString::Printf(TEXT("still flying (%.0f cm from the board)"), EndFromBoardCm);
				}
				const FString AimGapText = Trace.PressAimGapDeg >= 0.0f
					? FString::Printf(TEXT("%.2f deg"), Trace.PressAimGapDeg)
					: FString(TEXT("not recorded"));
				const TCHAR* AimGapLabel = Index == 0 ? TEXT("press aim vs server copy")
					: TEXT("aim change from press");
				const FString Line = FString::Printf(
					TEXT("bolt %d (client round %d): shot at %.3f s (+%.2f s), from %s towards %s, %s after %.2f s, last at %s, %s %s"),
					Index + 1, Index + 1, Trace.SpawnTime, Gap, *Trace.SpawnLocation.ToCompactString(),
					*Trace.Direction.ToCompactString(), *End, Age, *Trace.LastLocation.ToCompactString(), AimGapLabel, *AimGapText);
				BoltLines.Add(Line);
				UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[NetProjectile] %s"), *Line);
			}

			// The summary tells the two cases apart: a round with no bolt never reached the
			// server, while a bolt that flew out or hit something else reached it and missed.
			const int32 MissingBolts = RoundsFired >= 0 ? FMath::Max(RoundsFired - BoltTraces.Num(), 0) : -1;
			// Both ammo readings side by side: the server's own count and the ammo the client's
			// copy read before and after the burst. The match result is part of the same line.
			const int32 ClientOwnBefore = Other ? SRProjectileMarineTest(Other)->GetTestClientAmmoBefore() : -1;
			const int32 ClientOwnAfter = Other ? SRProjectileMarineTest(Other)->GetTestClientAmmoAfter() : -1;
			const int32 ClientOwnRounds = (ClientOwnBefore >= 0 && ClientOwnAfter >= 0) ? (ClientOwnBefore - ClientOwnAfter) : -1;
			const bool bCountsMatch = ClientOwnRounds >= 0 && RoundsFired >= 0
				&& ClientOwnRounds == RoundsFired && RoundsFired == BoltTraces.Num();
			const FString SummaryLine = FString::Printf(
				TEXT("rounds fired %d (server ammo), client's reported ammo %d to %d (%d client rounds), counts %s, bolts on the server %d, hit the board %d, hit something else %d, flew out %d, still flying %d, rounds with no bolt %d"),
				RoundsFired, ClientOwnBefore, ClientOwnAfter, ClientOwnRounds,
				bCountsMatch ? TEXT("match") : TEXT("LOST ROUND"),
				BoltTraces.Num(), BoardHits, OtherHits, FlewOut, StillFlying, MissingBolts);
			BoltLines.Add(SummaryLine);
			UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[NetProjectile] %s"), *SummaryLine);
			LogClientBurst(ClientAmmoBefore, ClientAmmoAfter, BoltTraces.Num());
			Check(RoundsFired >= 0 && ClientOwnRounds >= 0 && RoundsFired == ClientOwnRounds,
				TEXT("server round count matches the client's reported ammo drop"),
				FString::Printf(TEXT("server %d rounds (ammo %d to %d), client reported %d rounds (ammo %d to %d)"),
					RoundsFired, ClientAmmoBefore, ClientAmmoAfter, ClientOwnRounds, ClientOwnBefore, ClientOwnAfter));
			Check(RoundsFired >= 0 && BoltTraces.Num() >= RoundsFired,
				TEXT("rounds fired do not exceed the bolts on the server"),
				FString::Printf(TEXT("%d rounds fired, %d bolts on the server, %d rounds with no bolt"),
					RoundsFired, BoltTraces.Num(), MissingBolts));
			if (bSingleShot)
			{
				const FString SingleDetail = FString::Printf(
					TEXT("%d rounds fired, %d bolts spawned, %d on the board, %d hit something else, %d impacts"),
					RoundsFired, BoltTraces.Num(), BoardHits, OtherHits, ClientImpacts.Num());
				if (bSwitchAfterShot)
				{
					ASRWeaponBase* NowWeapon = Other ? Other->GetEquippedWeapon() : nullptr;
					Check(bSwitchedAfterShot && NowWeapon && NowWeapon != ClientBurstWeapon.Get(),
						TEXT("client weapon switch completes while the bolt is in flight"),
						FString::Printf(TEXT("switched %s, old gone %s, now %s"), bSwitchedAfterShot ? TEXT("yes") : TEXT("no"),
							ClientBurstWeapon.IsValid() ? TEXT("no") : TEXT("yes"), NowWeapon ? *NowWeapon->GetName() : TEXT("none")));
				}
				if (bExactAim)
				{
					// One round, one bolt, one hit on the board: the lag case with a clean hit and no burst.
					Check(RoundsFired == 1 && BoltTraces.Num() == 1 && BoardHits == 1,
						TEXT("single round hits the board with lag"), SingleDetail);
					CheckPressAimGuard();
				}
				else
				{
					// Normal spread keeps the round, bolt and damage checks and skips exact aim.
					Check(RoundsFired == 1 && BoltTraces.Num() == 1,
						TEXT("single round fires one bolt with lag"), SingleDetail);
					Check(bDamaged, TEXT("single round damages the board with lag"), SingleDetail);
				}
				Finish();
				return;
			}
			Check(bSawBolt, TEXT("server sees the client's bolt"),
				bSawBolt ? TEXT("projectile actor seen on the server") : TEXT("no projectile actor seen"));
			const bool bImpactOk = bMissAll ? ClientImpacts.Num() == 0 : bSawImpact;
			Check(bImpactOk, bMissAll ? TEXT("miss-all burst makes no server impact") : TEXT("server sees the bolt impact"),
				FString::Printf(TEXT("%d impacts on the server"), ClientImpacts.Num()));
			const bool bHealthOk = bMissAll
				? (Target && Target->IsAlive() && FMath::IsNearlyEqual(Target->GetHealth(), HealthBefore, 0.5f) && !bDamaged)
				: bDamaged;
			Check(bHealthOk, bMissAll ? TEXT("board keeps its health during an all-miss burst") : TEXT("board loses health during the client burst on the server"),
				Target ? FString::Printf(TEXT("health %.0f to %.0f"), HealthBefore, Target->GetHealth())
					: TEXT("no target to check"));
			// Bolt 1 is aimed at the board in every burst except the all-miss negative case.
			// A miss there must fail the run, not just print its direction in the bolt table.
			if (!bMissAll && !bSingleShot && bExactAim)
			{
				const bool bBolt1OnBoard = BoltTraces.Num() > 0 && BoltTraces[0].bHit
					&& Target && BoltTraces[0].HitActorPtr.Get() == Target;
				FString Bolt1Detail;
				if (BoltTraces.Num() == 0)
				{
					Bolt1Detail = TEXT("no bolt spawned");
				}
				else if (bBolt1OnBoard)
				{
					Bolt1Detail = FString::Printf(TEXT("bolt 1 hit the board at %s (%s)"),
						*BoltTraces[0].HitLocation.ToCompactString(),
						Target ? *SRHitHeightNote(Target, BoltTraces[0].HitLocation, true) : TEXT("no target note"));
				}
				else if (BoltTraces[0].bHit)
				{
					Bolt1Detail = FString::Printf(TEXT("bolt 1 hit %s at %s instead of the board"),
						*BoltTraces[0].HitActor, *BoltTraces[0].HitLocation.ToCompactString());
				}
				else
				{
					Bolt1Detail = FString::Printf(TEXT("bolt 1 had no hit, last at %s"),
						*BoltTraces[0].LastLocation.ToCompactString());
				}
				Check(bBolt1OnBoard, TEXT("bolt 1 hits the board"), Bolt1Detail);
			}
			if (bMissOne)
			{
				// MissOne: one bolt hits and one misses, so the board stays up at its starting
				// health minus one round's damage. MissAll: both bolts miss, so the board keeps
				// its full starting health. Both require every missed bolt to end clear of the board.
				const float ExpectedHealth = bMissAll ? HealthBefore : HealthBefore - USRTunables::Get().ProjectileDamage;
				const int32 ExpectedBoardHits = bMissAll ? 0 : 1;
				const int32 ExpectedMisses = bMissAll ? 2 : 1;
				// The farthest point of the board box is about 204 cm from its floor pivot, so
				// 250 cm puts a missed bolt well clear of the board.
				const float ClearMissCm = 250.0f;
				float NearestMissEndCm = -1.0f;
				bool bAllMissesEnded = true;
				for (const FBoltTrace& Trace : BoltTraces)
				{
					if (Trace.bHit && BoardBox.IsInsideOrOn(Trace.HitLocation))
					{
						continue;
					}
					if (!(Trace.bHit || Trace.bGone))
					{
						bAllMissesEnded = false;
						continue;
					}
					if (!Target)
					{
						continue;
					}
					const FVector EndPoint = Trace.bHit ? Trace.HitLocation : Trace.LastLocation;
					const float EndDist = FVector::Dist(EndPoint, Target->GetActorLocation());
					NearestMissEndCm = NearestMissEndCm < 0.0f ? EndDist : FMath::Min(NearestMissEndCm, EndDist);
				}
				const bool bMissClear = bAllMissesEnded && NearestMissEndCm >= ClearMissCm;
				const bool bStaysUp = Target && Target->IsAlive()
					&& FMath::IsNearlyEqual(Target->GetHealth(), ExpectedHealth, 0.5f)
					&& BoardHits == ExpectedBoardHits && (OtherHits + FlewOut) >= ExpectedMisses
					&& StillFlying == 0 && bMissClear && StepTime >= 8.0f;
				const FString StayDetail = FString::Printf(TEXT("%s: %d rounds fired, %d bolts spawned, %d on the board, %d hit something else, %d flew out, %d still flying, miss ended %.0f cm from the board (clear limit %.0f cm), board health %.0f, alive %s, waited %.1f s"),
					bStaysUp ? TEXT("the board stayed up") : TEXT("the board did not stay up as expected"),
					RoundsFired, BoltTraces.Num(), BoardHits, OtherHits, FlewOut, StillFlying,
					NearestMissEndCm, ClearMissCm,
					Target ? Target->GetHealth() : -1.0f, Target && Target->IsAlive() ? TEXT("yes") : TEXT("no"), StepTime);
				if (bMissAll)
				{
					Check(bStaysUp, FString::Printf(TEXT("both bolts miss, the board stays up at %.0f health"), ExpectedHealth), StayDetail);
				}
				else
				{
					Check(bStaysUp, FString::Printf(TEXT("one bolt misses, the board stays up at %.0f health"), ExpectedHealth), StayDetail);
				}
				if (bRockingMiss)
				{
					float MissEndPitch = 0.0f;
					bool bFoundMissEnd = false;
					for (const FBoltTrace& Trace : BoltTraces)
					{
						if (Trace.bHit && BoardBox.IsInsideOrOn(Trace.HitLocation))
						{
							continue;
						}
						if (Trace.bHit || Trace.bGone)
						{
							MissEndPitch = Trace.EndBoardPitch;
							bFoundMissEnd = true;
						}
					}
					const bool bRockingAtMiss = bFoundMissEnd && FMath::Abs(MissEndPitch) > 1.0f;
					Check(bRockingAtMiss, TEXT("missed bolt ends while the board still rocks"),
						FString::Printf(TEXT("board pitch %.1f deg at the miss end (minimum 1.0 deg)"), MissEndPitch));
				}
			}
			else
			{
				// A board killed by extra hits is not the client's drop: require at least two client
				// bolts on the board as well as the board going down.
				const bool bDropped = bTargetDied && BoardHits >= 2;
				Check(bDropped, TEXT("client's bolts drop the board on the server"),
					FString::Printf(TEXT("%s: %d rounds fired, %d bolts spawned, %d on the board (need at least 2), %d hit something else, %d impacts, board health %.0f"),
						bDropped ? TEXT("the board went down")
							: (bTargetDied ? TEXT("the board went down on fewer than 2 bolts on the board") : TEXT("the board stayed up")),
						RoundsFired, BoltTraces.Num(), BoardHits, OtherHits, ClientImpacts.Num(), Target ? Target->GetHealth() : -1.0f));
																		// One round does ProjectileDamage (55 in Config/DefaultGame.ini); the normal board is
									// at its default 100 health, so the first two hits drop it. The burst stops at the kill
									// or the bounded hold, and release RPC travel can add a round or two, so the
									// accepted stop range is 2 to 6 rounds.
				// The miss case fires two single rounds on purpose, so this check only runs for a burst.
				Check(RoundsFired >= 2 && RoundsFired <= 6 && BoltTraces.Num() == RoundsFired,
					TEXT("client burst fires 2 to 6 rounds"),
											FString::Printf(TEXT("stop at kill, fired %d rounds, %d bolts spawned, %d on the board, %d hit something else (expected 2 to 6)"),
						RoundsFired, BoltTraces.Num(), BoardHits, OtherHits));
			}
			// Every spawned client bolt must be accounted for: either it hit the standing board,
			// or its end is logged as a miss with its last position. A bolt still flying at the
			// end of the phase, or one with no logged end line, fails the run.
			int32 Unaccounted = 0;
			FString FirstUnaccounted;
			for (int32 Index = 0; Index < BoltTraces.Num(); ++Index)
			{
				const FBoltTrace& Trace = BoltTraces[Index];
				const bool bOnBoard = Trace.bHit && BoardBox.IsInsideOrOn(Trace.HitLocation);
				const FVector EndPoint = Trace.bHit ? Trace.HitLocation : Trace.LastLocation;
				const bool bMissLogged = (Trace.bHit || Trace.bGone) && Trace.bLogged && !EndPoint.ContainsNaN();
				if (!bOnBoard && !bMissLogged)
				{
					++Unaccounted;
					if (FirstUnaccounted.IsEmpty())
					{
						FirstUnaccounted = FString::Printf(TEXT("first unaccounted is bolt %d at %s"), Index + 1,
							*Trace.LastLocation.ToCompactString());
					}
				}
			}
			FString OtherHitActors;
			for (const FBoltTrace& Trace : BoltTraces)
			{
				const bool bOnBoard = Trace.bHit && BoardBox.IsInsideOrOn(Trace.HitLocation);
				if (!Trace.bHit || bOnBoard)
				{
					continue;
				}
				const FString HitLabel = Trace.HitActor.IsEmpty() ? TEXT("world") : Trace.HitActor;
				if (!OtherHitActors.Contains(HitLabel))
				{
					OtherHitActors += OtherHitActors.IsEmpty() ? HitLabel : FString::Printf(TEXT(", %s"), *HitLabel);
				}
			}
			const bool bEveryBoltAccounted = BoltTraces.Num() > 0 && Unaccounted == 0
				&& BoardHits + OtherHits + FlewOut == BoltTraces.Num();
			Check(bEveryBoltAccounted, TEXT("every client bolt hits the board, hits the wall or other geometry, or is logged as a miss"),
				FString::Printf(TEXT("%d bolts: %d on the board, %d hit the wall or other geometry%s%s, %d flew out, %d still flying, %d unaccounted%s%s"),
					BoltTraces.Num(), BoardHits, OtherHits,
					OtherHitActors.IsEmpty() ? TEXT("") : TEXT(" ("),
					OtherHitActors.IsEmpty() ? TEXT("") : *FString::Printf(TEXT("%s)"), *OtherHitActors),
					FlewOut, StillFlying, Unaccounted,
					FirstUnaccounted.IsEmpty() ? TEXT("") : TEXT(", "), *FirstUnaccounted));
											const bool bClientFlashOk = bMissAll ? (FlashCount == 0 && !bSawWhiteFlash) : (bSawWhiteFlash && FlashCount >= 1);
				const TCHAR* ClientFlashCause = bMissAll
					? (FlashCount == 0 ? TEXT("both bolts missed") : TEXT("a missed burst flashed the board"))
					: (bClientFlashOk
						? (bMissOne ? TEXT("the single hit flashed white")
							: TEXT("the hit before the kill flashed white; the killing hit falls without a flash"))
						: (BoltTraces.Num() == 0 ? TEXT("no bolt")
							: (BoardHits == 0 ? TEXT("a miss")
								: (FlashCount == 0 ? TEXT("a bolt with no flash")
									: TEXT("no white flash")))));
				Check(bClientFlashOk, bMissAll ? TEXT("no client hit flashes the board white on an all-miss burst") : TEXT("at least one client hit flashes the board white"),
					FString::Printf(TEXT("flash colour R %.2f G %.2f B %.2f, %d flashes, longest %.2f s; %s"),
						SeenFlashColor.R, SeenFlashColor.G, SeenFlashColor.B, FlashCount, LongestFlash, ClientFlashCause));
				const bool bRockOk = bMissAll ? MaxRockPitch <= 0.1f : MaxRockPitch > 3.0f;
				Check(bRockOk, bMissAll ? TEXT("board stays still after an all-miss burst") : TEXT("server board pivot exceeds 3 deg after a hit"),
					FString::Printf(TEXT("pivot pitch reached %.1f deg while the board was up"), MaxRockPitch));
			Check(bCountsMatch, TEXT("client rounds match the bolts on the server"),
				FString::Printf(TEXT("client %d rounds (reported ammo %d to %d), server %d rounds, %d bolts spawned"),
					ClientOwnRounds, ClientOwnBefore, ClientOwnAfter, RoundsFired, BoltTraces.Num()));
							if (bExactAim)
							{
								CheckPressAimGuard();
								bool bAllRoundsKeepPressAim = BoltTraces.Num() > 0;
								float MaxRoundAimGap = -1.0f;
								float MaxAllowedGap = 0.15f;
								for (const FBoltTrace& Trace : BoltTraces)
								{
									const float AllowedGap = 0.15f;
									if (Trace.PressAimGapDeg < 0.0f || Trace.PressAimGapDeg > AllowedGap)
									{
										bAllRoundsKeepPressAim = false;
									}
									MaxRoundAimGap = FMath::Max(MaxRoundAimGap, Trace.PressAimGapDeg);
									MaxAllowedGap = FMath::Max(MaxAllowedGap, AllowedGap);
								}
								Check(bAllRoundsKeepPressAim, TEXT("every client burst round uses the press aim"),
									FString::Printf(TEXT("spread off: %d rounds, largest launch deviation from the press aim %.2f deg (limit %.2f deg)"),
										BoltTraces.Num(), MaxRoundAimGap, MaxAllowedGap));
							}
				// The miss cases skip the client-kill and respawn phases: the board never went down,
			// so those checks do not apply. They still run the host marked-shot phase on a fresh
			// 100-health board before the rifle stage.
			Phase = bMissOne ? 5 : 2;
			StepTime = 0.0f;
		}
	}

	// Let the board come back, then kill it from the server. The client watches its
	// replicated copy fall and stand up again.
	if (Phase == 2)
	{
		const float Pitch = Target ? Target->GetPivotPitch() : 0.0f;
		// The client's kill must also drop the board on the server's own copy, not only
		// through the replicated death, so sample the fall here before it comes back.
		if (Target && !Target->IsAlive())
		{
			ClientKillFallPitch = FMath::Min(ClientKillFallPitch, Pitch);
		}
		// Emitted once, either when the board is back or when the wait runs out, so a stuck
		// board fails the checks instead of skipping them and the check count stays the same.
		auto EmitClientKillChecks = [&](bool bBackUp)
		{
			if (bRespawnChecked)
			{
				return;
			}
			bRespawnChecked = true;
			Check(bTargetDied && ClientKillFallPitch <= -80.0f,
				TEXT("client's kill drops the board to -80 deg or less on the server"),
				FString::Printf(TEXT("pivot pitch reached %.1f deg on the server's copy (flat is -90)"),
					ClientKillFallPitch));
			Check(bTargetDied && Target && Target->IsAlive() && Target->GetHealth() > 0.0f,
				TEXT("the client's kill returns to the board"),
				!bTargetDied ? TEXT("the board never dropped, so there is no return to check")
					: (bBackUp ? FString::Printf(TEXT("alive again at health %.0f, pitch %.1f"), Target->GetHealth(), Pitch)
						: FString::Printf(TEXT("still down after the %.0f s wait, pitch %.1f"), StepTime, Pitch)));
		};

		const bool bBackUp = Target && Target->IsAlive() && Pitch > -0.5f;
		const bool bClientRespawnSeen = Other && SRProjectileMarineTest(Other)->HasTestClientFirstRespawnSeen();
		if (bBackUp)
		{
			// The board the client dropped must come back on the server's copy too.
			EmitClientKillChecks(true);
			// Let the client see and report this upright state before the next kill. Without
			// this, a respawn and kill in the same packet can hide the second down event.
			if (bClientRespawnSeen || StepTime > 12.0f)
			{
				// Stamp the kill, so the client's copy of it can be timed against this moment.
				UE_LOG(LogAetherwakeEmpires, Log, TEXT("[NetProjectile] server kill sent at utc %lld (client respawn seen %s)"),
					FDateTime::UtcNow().GetTicks(), bClientRespawnSeen ? TEXT("yes") : TEXT("no after wait"));
				// Deal exactly the health the board has left, so it lands at 0 on both copies and
				// the client reports the same number the server sees, not an arbitrary overkill.
				UGameplayStatics::ApplyDamage(Target, FMath::Max(Target->GetHealth(), 1.0f), nullptr, this, nullptr);
				Phase = 3;
				StepTime = 0.0f;
			}
		}
		else if (StepTime > 12.0f)
		{
			EmitClientKillChecks(false);
			Phase = 3;
			StepTime = 0.0f;
		}
		return;
	}

	if (Phase == 3)
	{
		const float Pitch = Target ? Target->GetPivotPitch() : 0.0f;
		const bool bFell = Target && !Target->IsAlive() && Pitch <= -89.9f;
		if (bFell || StepTime > 5.0f)
		{
			Check(bFell, TEXT("server's kill drops the dummy"),
				Target ? FString::Printf(TEXT("alive=%s, pivot pitch %.1f deg"),
					Target->IsAlive() ? TEXT("yes") : TEXT("no"), Target->GetPivotPitch())
					: TEXT("no target to check"));
			Phase = 4;
			StepTime = 0.0f;
		}
		return;
	}

	if (Phase == 4)
	{
		const float Pitch = Target ? Target->GetPivotPitch() : 0.0f;
		const bool bRose = Target && Target->IsAlive() && Pitch >= -0.1f;
		if (bRose || StepTime > 6.0f)
		{
			Check(bRose, TEXT("dummy stands back up after respawn"),
				Target ? FString::Printf(TEXT("alive=%s, pivot pitch %.1f deg"),
					Target->IsAlive() ? TEXT("yes") : TEXT("no"), Target->GetPivotPitch())
					: TEXT("no target to check"));
			Phase = 5;
			StepTime = 0.0f;
		}
		return;
	}

	if (Phase == 5)
	{
		// The host shot fires one real round at a clean 100-health board. A test health floor
		// keeps that normal-damage hit non-lethal, so the hit flashes white and the board stays
		// up without resetting health, flash colour, or rock during the shot.
		const float HostShotProjectileDamage = USRTunables::Get().ProjectileDamage;
		const float HostShotBoardHealth = 100.0f;
		const float ExpectedHostShotHealth = FMath::Max(1.0f, HostShotBoardHealth - HostShotProjectileDamage);
		ASRMarineCharacter* HostMarine = FindHostMarine();
		APlayerController* HostPC = FindLocalController();
		ASRWeaponBase* HostWeapon = HostMarine ? HostMarine->GetEquippedWeapon() : nullptr;
		if (!HostMarine || !HostPC || !Target)
		{
			Check(false, TEXT("host shot board pivot exceeds 3 deg on the server"), TEXT("host pawn, controller or board is missing"));
			Check(false, bExactAim ? TEXT("host shot leaves the exact remaining board health on the server")
				: TEXT("host shot lowers board health on the server"), TEXT("host pawn, controller or board is missing"));
			if (bExactAim)
			{
				Check(false, TEXT("host shot uses the live control aim"), TEXT("host pawn, controller or board is missing"));
			}
			Check(false, TEXT("client's board health before the host shot matches the server's board health"),
				TEXT("host pawn, controller or board is missing"));
			Phase = 6;
			StepTime = 0.0f;
			return;
		}
		auto SetupHostShotBoard = [this, HostShotBoardHealth, ExpectedHostShotHealth]()
		{
			// One clean setup before the shots only. Nothing resets the target during the burst.
			Target->MaxHealth = HostShotBoardHealth;
			Target->Respawn();
			Target->StopHitReaction();
			Target->RockSeconds = NormalRockSeconds;
			if (ASRTestShootTarget* TestTarget = Cast<ASRTestShootTarget>(Target))
			{
				TestTarget->SetMinHealthOnHit(ExpectedHostShotHealth);
			}
		};

		if (!bHostShotSetup)
		{
			bHostShotSetup = true;
			HostShotAttempts = 0;
			HostShotBoardHits = 0;
			HostShotImpacts = 0;
			HostShotBoltsSpawned = 0;
			HostShotBolts.Reset();
			HostShotRoundsFired = 0;
			HostShotAimSets = 0;
			HostShotFirstControlAim = FRotator::ZeroRotator;
			HostShotFirstAimDeviationDeg = -1.0f;
			HostShotFirstSpreadDegrees = 0.0f;
			bHostShotFired = false;
			bHostShotReleased = false;
			if (HostWeapon)
			{
				SRConfigureTestSpread(HostWeapon, bExactAim);
			}
			if (HostWeapon && HostWeapon != HostShotBoundWeapon.Get())
			{
				if (ASRWeaponBase* Old = HostShotBoundWeapon.Get())
				{
					Old->OnProjectileSpawned.Remove(HostShotSpawnHandle);
				}
				HostShotSpawnHandle = HostWeapon->OnProjectileSpawned.AddUObject(
					this, &ASRNetProjectileTest::OnHostShotBoltSpawned);
				HostShotBoundWeapon = HostWeapon;
			}
			if (UCharacterMovementComponent* Move = HostMarine->GetCharacterMovement())
			{
				Move->StopMovementImmediately();
				Move->SetMovementMode(MOVE_Walking);
			}
			HostMarine->SetActorLocation(FVector(-700.0f, 90.0f, 100.0f), false, nullptr, ETeleportType::TeleportPhysics);
			HostMarine->SetActorRotation(FRotator(0.0f, 180.0f, 0.0f));
			// Set the local host's control rotation directly. ClientSetRotation is a
			// server-to-client camera update and must not supply the firing aim here.
			HostPC->SetControlRotation(FRotator(0.0f, 180.0f, 0.0f));
			SetupHostShotBoard();
			// Count the host shot flash from the server's sequence before this shot.
			Target->SetHostFlashBaseline(Target->GetHitFlashLastSeen());
			if (ASRNetTestState* State = SRGetTargetTestState(Target))
			{
				State->SetHostShotHitCount(0);
			}
			HostShotRockPitch = 0.0f;
#if WITH_EDITORONLY_DATA
			Target->ResetHitReactPeakPitch();
#endif
			HostShotAmmoBeforeAll = HostWeapon ? HostWeapon->GetCurrentAmmo() : -1;
			HostShotTotalRoundsFired = 0;
			StepTime = 0.0f;
			return;
		}

		// Miss mode enters this phase with the board at 45 health. Set up the clean 100-health
		// board before the shot, so the host shot never fires from the surviving miss health.
		if (!bHostShotFired && (!Target->IsAlive()
			|| !FMath::IsNearlyEqual(Target->GetHealth(), HostShotBoardHealth, 0.5f)))
		{
			SetupHostShotBoard();
			HostShotRockPitch = 0.0f;
#if WITH_EDITORONLY_DATA
			Target->ResetHitReactPeakPitch();
#endif
			StepTime = 0.0f;
			return;
		}
		// Wait for this copy's board reset to settle and the board to be upright before the
		// rounds. Do not write the controller aim here: the live shot sets it once.
		// Keep the reset health flowing so a stale miss-phase health value cannot return.
		Target->ForceNetUpdate();
		const float HostBoardPitch = Target->GetPivotPitch();
		if (Target->IsAlive())
		{
			HostShotRockPitch = FMath::Max(HostShotRockPitch, FMath::Abs(HostBoardPitch));
#if WITH_EDITORONLY_DATA
			HostShotRockPitch = FMath::Max(HostShotRockPitch, Target->GetHitReactPeakPitch());
#endif
		}
		const bool bHostBoardUpright = Target->IsAlive() && FMath::Abs(HostBoardPitch) <= 0.1f;
		// Wait for the board reset to reach this copy and for the board to be upright
		// before the shot. This check uses server state only.
		if (!bHostBoardUpright)
		{
			return;
		}

		// Set the controller aim once for this shot. The release after the bolt spawns
		// stops the fire timer after one round, so the shot uses the live control aim.
		if (HostWeapon && !bHostShotFired)
		{
			FRotator StartAim = (Target->GetActorLocation() + FVector(0.0f, 0.0f, 60.0f)
				- HostMarine->GetPawnViewLocation()).Rotation();
			static const bool bForceHostShotMiss = FParse::Param(FCommandLine::Get(), TEXT("SRHostShotMiss"));
			static const bool bForceHostShotMissOnce = FParse::Param(FCommandLine::Get(), TEXT("SRHostShotMissOnce"));
			if (bForceHostShotMiss || (bForceHostShotMissOnce && HostShotAttempts == 0))
			{
				StartAim.Pitch += 30.0f;
				StartAim.Yaw += 20.0f;
			}
			const FRotator StartAimRotation(StartAim.Pitch, StartAim.Yaw, 0.0f);
			HostPC->SetControlRotation(StartAimRotation);
			++HostShotAimSets;
			bHostShotFired = true;
			const int32 StartAmmo = HostWeapon->GetCurrentAmmo();
			// Use the same mouse input path as a player so the press carries the current
			// control aim through Input_FireStarted and Server_SetFiring.
			SRTestInput::SendKey(HostPC, EKeys::LeftMouseButton, true);
			UE_LOG(LogAetherwakeEmpires, Warning,
				TEXT("[NetProjectile] host shot start: control P=%.2f Y=%.2f, ammo %d, aim writes %d"),
				StartAimRotation.Pitch, StartAimRotation.Yaw, StartAmmo, HostShotAimSets);
		}

		// Release on the next frame, after StartFire has set its fire timer, so the timer is
		// cleared before a second round can fire.
		if (bHostShotFired && !bHostShotReleased && HostShotRoundsFired >= 1)
		{
			bHostShotReleased = true;
			SRTestInput::SendKey(HostPC, EKeys::LeftMouseButton, false);
		}

		if (Target->IsAlive())
		{
			HostShotRockPitch = FMath::Max(HostShotRockPitch, FMath::Abs(Target->GetPivotPitch()));
#if WITH_EDITORONLY_DATA
			HostShotRockPitch = FMath::Max(HostShotRockPitch, Target->GetHitReactPeakPitch());
#endif
		}
		const float ExpectedHealth = ExpectedHostShotHealth;
		const float HealthNow = Target->GetHealth();
		int32 HostBoltsAlive = 0;
		for (const TWeakObjectPtr<ASRProjectile>& Bolt : HostShotBolts)
		{
			if (Bolt.IsValid() && !Bolt->IsActorBeingDestroyed())
			{
				++HostBoltsAlive;
			}
		}
		// Wait for the actual host bolt: either its hit lowered the board health, or the bolt
		// left the world. A time cutoff alone can fire on the same frame as a long server
		// hitch, before the bolt moves, and read the starting health as a miss.
		const bool bHostBoltsResolved = HostShotRoundsFired >= 1 && HostShotBoltsSpawned >= 1
			&& HostBoltsAlive == 0;
		// StepTime starts at setup and resets on a board reset or retry, so it bounds
		// the whole host shot wait without a second set of timestamps.
		const bool bHostShotTimedOut = StepTime >= 20.0f;
		const bool bHostShotDone = (bHostShotReleased && HostShotRoundsFired >= 1
			&& (HealthNow <= ExpectedHealth + 0.5f || bHostBoltsResolved))
			|| bHostShotTimedOut;
		if (!bHostShotDone)
		{
			return;
		}
		// If the attempt hit nothing (including a weapon that fired no rounds), retry up to
		// three shot attempts. A zero-hit attempt caused no flash or rock, so a retry starts clean.
		if (HostShotBoardHits == 0 && HostShotAttempts < 2)
		{
			++HostShotAttempts;
			UE_LOG(LogAetherwakeEmpires, Warning,
				TEXT("[NetProjectile] host shot attempt %d missed the board (spawned %d bolts, health %.0f); retrying"),
				HostShotAttempts, HostShotBoltsSpawned, HealthNow);
			if (bHostShotFired && !bHostShotReleased)
			{
				bHostShotReleased = true;
			}
			SRTestInput::SendKey(HostPC, EKeys::LeftMouseButton, false);
			if (ASRNetTestState* State = SRGetTargetTestState(Target))
			{
				State->SetHostShotHitCount(0);
			}
			Target->ForceNetUpdate();
			HostShotBoardHits = 0;
			HostShotImpacts = 0;
			HostShotRoundsFired = 0;
			HostShotFirstControlAim = FRotator::ZeroRotator;
			HostShotFirstAimDeviationDeg = -1.0f;
			HostShotFirstSpreadDegrees = 0.0f;
			bHostShotFired = false;
			bHostShotReleased = false;
			HostShotBoltsSpawned = 0;
			HostShotBolts.Reset();
			HostShotRockPitch = 0.0f;
#if WITH_EDITORONLY_DATA
			Target->ResetHitReactPeakPitch();
#endif
			StepTime = 0.0f;
			return;
		}
		if (bHostShotFired && !bHostShotReleased)
		{
			bHostShotReleased = true;
			SRTestInput::SendKey(HostPC, EKeys::LeftMouseButton, false);
		}
		// Wait for the server's own hit rock to show after the shot, with a timeout.
		if (HostShotBoardHits > 0 && HostShotRockPitch <= 3.0f && StepTime < 5.0f)
		{
			return;
		}

			const int32 HostAmmoAfterBurst = HostWeapon ? HostWeapon->GetCurrentAmmo() : -1;
			const int32 HostAmmoUsed = HostShotAmmoBeforeAll >= 0 && HostAmmoAfterBurst >= 0
				? HostShotAmmoBeforeAll - HostAmmoAfterBurst : -1;
			const int32 ExpectedHostRounds = HostShotAttempts + 1;
			const bool bHostAmmoOk = HostAmmoUsed == HostShotTotalRoundsFired
				&& HostShotTotalRoundsFired == ExpectedHostRounds;
			const TCHAR* ExpectedRoundWord = ExpectedHostRounds == 1 ? TEXT("round") : TEXT("rounds");
			Check(bHostAmmoOk, TEXT("host shot ammo use matches all burst attempts"),
				FString::Printf(TEXT("host ammo %d to %d (%d used), %d %s fired over %d attempt(s), expected %d %s"),
					HostShotAmmoBeforeAll, HostAmmoAfterBurst, HostAmmoUsed,
					HostShotTotalRoundsFired, ExpectedRoundWord, HostShotAttempts + 1, ExpectedHostRounds, ExpectedRoundWord));
		const int32 HostShotOtherHits = FMath::Max(HostShotImpacts - HostShotBoardHits, 0);
		const FString HostShotCounts = FString::Printf(
			TEXT("%d %s fired, %d %s spawned, %d on the board, %d hit something else, %d %s"),
			HostShotRoundsFired, HostShotRoundsFired == 1 ? TEXT("round") : TEXT("rounds"),
			HostShotBoltsSpawned, HostShotBoltsSpawned == 1 ? TEXT("bolt") : TEXT("bolts"),
			HostShotBoardHits, HostShotOtherHits, HostShotImpacts,
			HostShotImpacts == 1 ? TEXT("impact") : TEXT("impacts"));
		const bool bHostShotCountsOk = bExactAim
			? (HostShotRoundsFired == 1 && HostShotBoltsSpawned == 1
				&& HostShotBoardHits == 1 && HostShotImpacts == 1 && HostShotOtherHits == 0)
			: (HostShotRoundsFired == 1 && HostShotBoltsSpawned == 1 && HostShotBoardHits == 1
				&& HostShotImpacts == HostShotBoltsSpawned);
		Check(bHostShotCountsOk, bExactAim
				? TEXT("host shot fires exactly one round, one bolt and one board hit")
				: TEXT("host shot fires one round, one bolt and hits the board"), HostShotCounts);
		Check(HostShotRockPitch > 3.0f, TEXT("host shot board pivot exceeds 3 deg on the server"),
			FString::Printf(TEXT("pivot pitch reached %.1f deg on the server's copy, %s"),
				HostShotRockPitch, *HostShotCounts));
		const bool bDamageOk = bExactAim
			? (Target->IsAlive() && HealthNow > 0.0f && ExpectedHealth > 0.0f
				&& FMath::IsNearlyEqual(HealthNow, ExpectedHealth, 0.5f))
			: (Target->IsAlive() && HealthNow > 0.0f && HealthNow < HostShotBoardHealth);
		Check(bDamageOk, bExactAim
				? TEXT("host shot leaves the exact remaining board health on the server")
				: TEXT("host shot lowers board health on the server"),
			bExactAim
				? FString::Printf(TEXT("board health %.0f to %.0f (expected %.0f from one hit of %.1f on the %.0f-health board with the test health floor), alive %s, %s"),
					HostShotBoardHealth, HealthNow, ExpectedHealth, HostShotProjectileDamage, HostShotBoardHealth,
					Target->IsAlive() ? TEXT("yes") : TEXT("no"), *HostShotCounts)
				: FString::Printf(TEXT("board health %.0f to %.0f, alive %s, %s"),
					HostShotBoardHealth, HealthNow, Target->IsAlive() ? TEXT("yes") : TEXT("no"), *HostShotCounts));
		if (bExactAim)
		{
			const bool bInsideSpread = HostShotFirstAimDeviationDeg >= 0.0f && HostShotFirstAimDeviationDeg <= 0.15f
				&& HostShotAimSets == HostShotAttempts + 1;
			Check(bInsideSpread, TEXT("host shot uses the live control aim"),
				FString::Printf(TEXT("spread off: round 1 P=%.2f Y=%.2f deviation %.2f deg (limit 0.15 deg), %d aim write(s) for %d attempt(s)"),
					HostShotFirstControlAim.Pitch, HostShotFirstControlAim.Yaw, HostShotFirstAimDeviationDeg,
					HostShotAimSets, HostShotAttempts + 1));
		}
		// Phase 6 keeps the board at normal 100 health for the rifle stage.
		Phase = 6;
		StepTime = 0.0f;
		return;
	}

	// The client presses Q after its main checks. The server must see the rifle.
	if (Phase == 6)
	{
		// Each barrage starts from a fresh board, so the rifle's round count cannot kill it and
		// both halves measure the drop from the fresh board's full health. Reset here, not
		// earlier, so every path into this stage starts from the same 100-health board.
		const float RifleBoardHealth = 100.0f;
		if (Target && !bRifleBoardReset)
		{
			bRifleBoardReset = true;
			bRifleBoardAlive100BeforeFire = false;
			ServerRifleWeapon = nullptr;
			ServerRifleAmmoBefore = -1;
			bRifleFinalAmmoPublished = false;
			PublishedClientRifleAmmo = -1;
			SRResetTargetHealth(Target, RifleBoardHealth);
			UE_LOG(LogAetherwakeEmpires, Warning,
				TEXT("[NetProjectile] rifle stage: board health after phase 6 reset %.0f (max %.0f), alive %d, pitch %.1f"),
				Target ? Target->GetHealth() : -1.0f, Target ? Target->MaxHealth : -1.0f,
				Target && Target->IsAlive() ? 1 : 0, Target ? Target->GetPivotPitch() : 0.0f);
			StepTime = 0.0f;
			return;
		}
		const bool bRifleBoardAlive100 = Target && Target->IsAlive() && Target->GetHealth() > 0.0f
			&& FMath::IsNearlyEqual(Target->GetHealth(), RifleBoardHealth, 0.5f);
		if (Target && !bRifleBoardAlive100)
		{
			if (bRifleDeadProbeStarted && !bRifleDeadProbeDone)
			{
				const bool bStillDeadAt100 = !Target->IsAlive()
					&& FMath::IsNearlyEqual(Target->GetHealth(), 100.0f, 0.5f);
				bRifleDeadProbeDone = true;
				bRifleHostWaitedDead100 = bStillDeadAt100 && !bRifleReadySent && RifleShotsResolved == 0;
				Check(bRifleHostWaitedDead100, TEXT("host waits while the board is dead at 100 health"),
					FString::Printf(TEXT("host board health %.0f, alive %s, ready sent %s, rifle shots resolved %d; the phase 6 guard held the handshake and reset the board to alive 100"),
						Target->GetHealth(), Target->IsAlive() ? TEXT("yes") : TEXT("no"),
						bRifleReadySent ? TEXT("yes") : TEXT("no"), RifleShotsResolved));
				UE_LOG(LogAetherwakeEmpires, Warning,
					TEXT("[NetProjectile] rifle stage: dead-at-100 guard observed on host; resetting board to alive 100 before RifleBoardReady"));
			}
			// Revive or restore the board, then wait one tick to confirm it is alive at 100
			// before the handshake lets the client fire.
			SRResetTargetHealth(Target, RifleBoardHealth);
			bRifleBoardAlive100BeforeFire = false;
			Target->ForceNetUpdate();
			StepTime = 0.0f;
			return;
		}
		if (Target)
		{
			// Keep the fresh health and before-value flowing before the handshake is sent.
			Target->ForceNetUpdate();
		}
		const bool bRifleBoardUpright = Target && FMath::Abs(Target->GetPivotPitch()) <= 0.1f;
		const bool bRifleBoardReady = bRifleBoardAlive100 && bRifleBoardUpright;
			ASRWeaponBase* ClientWeapon = Other ? Other->GetEquippedWeapon() : nullptr;
			ASRRifle* ServerRifleNow = Cast<ASRRifle>(ClientWeapon);
			const bool bRifle = ServerRifleNow != nullptr;
			if (bRifle)
			{
				// Store the server's own fresh rifle actor before the client can fire it.
				if (!ServerRifleWeapon.IsValid() && !ServerRifleNow->IsActorBeingDestroyed()
					&& ServerRifleNow->GetCurrentAmmo() > 0)
				{
					ServerRifleWeapon = ServerRifleNow;
					ServerRifleAmmoBefore = ServerRifleNow->GetCurrentAmmo();
					ServerRifleShotHandle = ServerRifleNow->OnShotResolved.AddUObject(
						this, &ASRNetProjectileTest::OnRifleShotResolved);
					UE_LOG(LogAetherwakeEmpires, Warning,
						TEXT("[NetProjectile] rifle stage: tracking server rifle %s shots with ammo %d"),
						*ServerRifleNow->GetName(), ServerRifleAmmoBefore);
				}
				// Apply the mode's spread setting to the rifle and refresh its replicated ammo
				// while the stage waits for the client.
				SRConfigureTestSpread(ClientWeapon, bExactAim);
				ServerRifleNow->ForceNetUpdate();
			}
			const bool bServerRifleReady = bRifle && ServerRifleWeapon.IsValid() && ServerRifleAmmoBefore > 0;
			if (Target && !bRifleDeadProbeStarted && bRifleBoardReady && bServerRifleReady)
			{
				// Regression probe: make the board dead at 100 health while it is upright and
				// the rifle is ready. The normal phase 6 guard must hold the handshake and
				// restore the board to alive 100 before the rifle stage starts.
				bRifleDeadProbeStarted = true;
				bRifleDeadProbeHealth = Target->GetHealth();
				Target->SetAlive(false);
				Target->StopHitReaction();
				Target->SetActorTickEnabled(false);
				Target->ForceNetUpdate();
				bRifleBoardAlive100BeforeFire = false;
				StepTime = 0.0f;
				UE_LOG(LogAetherwakeEmpires, Warning,
					TEXT("[NetProjectile] rifle stage: forcing board dead at 100 health (max %.0f), alive %d, pitch %.1f before RifleBoardReady"),
					Target->MaxHealth, Target->IsAlive() ? 1 : 0, Target->GetPivotPitch());
				return;
			}
			if (Target && bRifleBoardReady && bServerRifleReady)
			{
				if (bRifleDeadProbeStarted && !bRifleDeadProbeDone)
				{
					Check(false, TEXT("host waits while the board is dead at 100 health"),
						TEXT("host reached the RifleBoardReady handshake while the board was still dead at 100 health"));
					SRResetTargetHealth(Target, RifleBoardHealth);
					Target->ForceNetUpdate();
				}
				const bool bHostBoardAlive100AtReady = Target && Target->IsAlive() && Target->GetHealth() > 0.0f
					&& FMath::IsNearlyEqual(Target->GetHealth(), RifleBoardHealth, 0.5f);
				Check(bRifleHostWaitedDead100 && bHostBoardAlive100AtReady && bRifleBoardUpright,
					TEXT("host starts the rifle stage only after the board is alive at 100 health"),
					FString::Printf(TEXT("host board health %.0f, alive %s, upright %s; dead-at-100 wait passed %s before RifleBoardReady"),
						Target ? Target->GetHealth() : -1.0f, Target && Target->IsAlive() ? TEXT("yes") : TEXT("no"),
						bRifleBoardUpright ? TEXT("yes") : TEXT("no"), bRifleHostWaitedDead100 ? TEXT("yes") : TEXT("no")));
				// Tell the client that the fresh board is up only after the server has stored
				// the rifle's starting ammo and the board is alive at 100 health, so the client
				// cannot start the rifle stage with a dead or stale board.
				bRifleBoardAlive100BeforeFire = bHostBoardAlive100AtReady && bRifleBoardUpright;
				bRifleReadySent = true;
				UE_LOG(LogAetherwakeEmpires, Warning,
					TEXT("[NetProjectile] rifle stage: sending RifleBoardReady to client with before-value health %.0f (max %.0f), alive %d, pitch %.1f, server rifle ammo %d"),
					Target ? Target->GetHealth() : -1.0f, Target ? Target->MaxHealth : -1.0f,
					Target && Target->IsAlive() ? 1 : 0, Target ? Target->GetPivotPitch() : 0.0f, ServerRifleAmmoBefore);
				if (ASRNetTestState* State = SRGetTargetTestState(Target))
				{
					State->SetTestState(ESRNetProjectileTestState::RifleBoardReady);
				}
				Check(bRifle, TEXT("client's switch reaches the server"),
					FString::Printf(TEXT("server copy holds %s"),
						ClientWeapon ? *ClientWeapon->GetClass()->GetName() : TEXT("none")));
				Phase = 7;
				StepTime = 0.0f;
			}
			else if (StepTime > 50.0f)
			{
				Check(bServerRifleReady && bRifleBoardReady, TEXT("client's switch reaches the server"),
					FString::Printf(TEXT("timed out after %.0f s: armed %s, board reset %s, board alive %s, health %.0f, pitch %.1f, upright %s, rifle ammo %d"),
						StepTime, bRifle ? TEXT("yes") : TEXT("no"),
						bRifleBoardReset ? TEXT("yes") : TEXT("no"),
						Target && Target->IsAlive() ? TEXT("yes") : TEXT("no"),
						Target ? Target->GetHealth() : -1.0f, Target ? Target->GetPivotPitch() : 0.0f,
						bRifleBoardUpright ? TEXT("yes") : TEXT("no"), ServerRifleAmmoBefore));
				Phase = 7;
				StepTime = 0.0f;
			}
			return;
	}

	if (Phase == 7)
	{
		USRMarineTestComponent* OtherComponent = Other ? Other->FindComponentByClass<USRMarineTestComponent>() : nullptr;
		const float RifleBoardHealth = 100.0f;
		const int32 ServerRifleAmmoNow = ServerRifleWeapon.IsValid() ? ServerRifleWeapon->GetCurrentAmmo() : -1;
		const bool bRifleHasFired = RifleShotsResolved > 0
			|| (ServerRifleWeapon.IsValid() && ServerRifleAmmoBefore > 0 && ServerRifleAmmoNow < ServerRifleAmmoBefore);
		const bool bRifleBoardAlive100Now = Target && Target->IsAlive() && Target->GetHealth() > 0.0f
			&& FMath::IsNearlyEqual(Target->GetHealth(), RifleBoardHealth, 0.5f)
			&& FMath::Abs(Target->GetPivotPitch()) <= 0.1f;
		if (!bRifleHasFired && Target && !bRifleBoardAlive100Now)
		{
			// Never let the first rifle shot land on a dead or stale board. Restore it and
			// republish the ready state before accepting any rifle damage.
			SRResetTargetHealth(Target, RifleBoardHealth);
			bRifleBoardAlive100BeforeFire = false;
			Target->ForceNetUpdate();
			if (ASRNetTestState* State = SRGetTargetTestState(Target))
			{
				State->SetTestState(ESRNetProjectileTestState::RifleBoardReady);
			}
			StepTime = 0.0f;
			return;
		}
		if (!bRifleHasFired && bRifleBoardAlive100Now)
		{
			bRifleBoardAlive100BeforeFire = true;
		}
		// A normal hit leaves the board alive with lower health. Death at 0 health is only
		// the fallback proof, for when the alive flag has not carried the same update yet.
		const bool bRifleAliveDamaged = Target && bRifleBoardAlive100BeforeFire && Target->IsAlive()
			&& Target->GetHealth() > 0.0f && Target->GetHealth() < RifleBoardHealth;
		const bool bRifleDeadAt0Fallback = Target && bRifleBoardAlive100BeforeFire
			&& Target->GetHealth() <= 0.0f;
		const bool bRifleDamaged = bRifleAliveDamaged || bRifleDeadAt0Fallback;
		if (!bRifleDamaged && Target)
		{
			// Keep the fresh 100-health board state flowing until the rifle hit lands, so a
			// late stale health update on the client cannot leave it waiting on a mismatch.
			Target->ForceNetUpdate();
		}
		// Wait for the client's settled rifle report. With lag the rifle fires several rounds,
		// so exiting on the first hit records a higher health than the client sees.
					const bool bClientRifleDone = OtherComponent && OtherComponent->HasTestClientRifleDone();
			const bool bClientRifleAmmoReported = OtherComponent && OtherComponent->HasTestClientRifleAmmoReported();
			// The client report uses another actor channel, so it can arrive before a delayed
			// release. Wait for the server rifle timer to stop before reading final ammo.
											const bool bServerRifleStopped = ServerRifleWeapon.IsValid() && !ServerRifleWeapon->IsFiring();
			if (bServerRifleStopped && ServerRifleAmmoBefore > 0 && ServerRifleAmmoNow >= 0
				&& ServerRifleAmmoNow < ServerRifleAmmoBefore)
			{
				if (!bRifleFinalAmmoPublished || PublishedClientRifleAmmo != ServerRifleAmmoNow)
				{
					bRifleFinalAmmoPublished = true;
					PublishedClientRifleAmmo = ServerRifleAmmoNow;
					if (ASRNetTestState* State = SRGetTargetTestState(Target))
					{
						State->SetClientRifleFinalAmmo(ServerRifleAmmoNow);
					}
					UE_LOG(LogAetherwakeEmpires, Warning,
						TEXT("[NetProjectile] server final rifle ammo %d published after the rifle stopped"),
						ServerRifleAmmoNow);
				}
				if (!bClientRifleAmmoReported
					|| OtherComponent->GetTestClientRifleAmmoAfter() != ServerRifleAmmoNow)
				{
					ServerRifleWeapon->ForceNetUpdate();
				}
			}
				// If phase 6 never sent the handshake, the client is not in the rifle stage. Do not
				// wait 30 s for reports that cannot arrive; emit the honest failure checks now.
				const bool bRifleReportsDone = bRifleReadySent
					&& (bRifleDamaged || bForceRifleMiss)
					&& bClientRifleDone && bClientRifleAmmoReported && bServerRifleStopped;
				if (bRifleReportsDone || !bRifleReadySent || StepTime > 30.0f)
		{
			const FString RifleBoltDetail = FString::Printf(
				TEXT("%sserver rifle shots resolved %d, board hits %d, other hits %d, last shot %s"),
				bForceRifleMiss ? TEXT("miss cause: forced off-board rifle aim; ") : TEXT(""),
				RifleShotsResolved, RifleBoardHits, RifleOtherHits,
				RifleLastShot.IsEmpty() ? TEXT("none") : *RifleLastShot);
			if (!bRifleDamaged)
			{
				UE_LOG(LogAetherwakeEmpires, Error,
					TEXT("[NetProjectile] rifle fire failure on server: board health stayed %.0f, alive %s, pitch %.1f, rifle ammo before %d, server rifle ammo now %d, client reports done %s, waited %.1f s; %s"),
					Target ? Target->GetHealth() : -1.0f, Target && Target->IsAlive() ? TEXT("yes") : TEXT("no"),
					Target ? Target->GetPivotPitch() : 0.0f, ServerRifleAmmoBefore,
					ServerRifleWeapon.IsValid() ? ServerRifleWeapon->GetCurrentAmmo() : -1,
					OtherComponent && OtherComponent->HasTestClientRifleDone() ? TEXT("yes") : TEXT("no"), StepTime,
					*RifleBoltDetail);
			}
			Check(bRifleDamaged, TEXT("rifle fire lowers board health on the server"),
				Target ? FString::Printf(TEXT("board health %.0f to %.0f, alive %s; %s"), RifleBoardHealth, Target->GetHealth(),
					Target->IsAlive() ? TEXT("yes") : TEXT("no"), *RifleBoltDetail)
					: FString::Printf(TEXT("no target to check; %s"), *RifleBoltDetail));
			ASRWeaponBase* ServerRifle = ServerRifleWeapon.Get();
			const bool bServerRifleValid = ServerRifle && !ServerRifle->IsActorBeingDestroyed()
				&& Cast<ASRRifle>(ServerRifle) != nullptr;
			const int32 ServerRifleAmmoAfter = bServerRifleValid ? ServerRifle->GetCurrentAmmo() : -1;
			const int32 ServerRifleRounds = ServerRifleAmmoBefore >= 0 && ServerRifleAmmoAfter >= 0
				? FMath::Max(ServerRifleAmmoBefore - ServerRifleAmmoAfter, 0) : -1;
			const int32 ClientRifleAmmoBefore = OtherComponent ? OtherComponent->GetTestClientRifleAmmoBefore() : -1;
			const int32 ClientRifleAmmoAfter = OtherComponent ? OtherComponent->GetTestClientRifleAmmoAfter() : -1;
			const int32 ClientRifleRounds = ClientRifleAmmoBefore >= 0 && ClientRifleAmmoAfter >= 0
				? FMath::Max(ClientRifleAmmoBefore - ClientRifleAmmoAfter, 0) : -1;
						const bool bRifleAcked = bClientRifleDone && bServerRifleStopped;
			const bool bRifleRoundsOk = bServerRifleValid && ServerRifleAmmoBefore > 0
					&& ServerRifleRounds > 0 && ClientRifleRounds == ServerRifleRounds && bRifleAcked;
				Check(bRifleRoundsOk, TEXT("server rifle rounds match the client's reported rifle ammo drop"),
					FString::Printf(TEXT("server %d rounds (ammo %d to %d), client reported %d rounds (ammo %d to %d), client done %s, server stopped %s, waited %.1f s"),
						ServerRifleRounds, ServerRifleAmmoBefore, ServerRifleAmmoAfter,
						ClientRifleRounds, ClientRifleAmmoBefore, ClientRifleAmmoAfter,
						bClientRifleDone ? TEXT("yes") : TEXT("no"), bServerRifleStopped ? TEXT("yes") : TEXT("no"), StepTime));
			if (bRapidRePress)
			{
				const bool bRepressBurstOk = bRifleRoundsOk && RifleShotsAfterRepress >= 2;
				Check(bRepressBurstOk, TEXT("rapid re-press fires a new rifle burst after the release"),
					FString::Printf(TEXT("%d rifle shot(s) resolved on the server after the re-press, server %d rounds, client reported %d rounds, client done %s, server stopped %s"),
						RifleShotsAfterRepress, ServerRifleRounds, ClientRifleRounds,
						bClientRifleDone ? TEXT("yes") : TEXT("no"), bServerRifleStopped ? TEXT("yes") : TEXT("no")));
			}
			Phase = 8;
			StepTime = 0.0f;
		}
		return;
	}

	// Keep the session up so the client can write its own report.
	if (Phase == 8 && StepTime > 6.0f)
	{
		Finish();
	}

}

void ASRNetProjectileTest::BeginPlay()
{
	Super::BeginPlay();
	ASRNetTestState::GetOrSpawn(GetWorld());
	bSingleShot = FParse::Param(FCommandLine::Get(), TEXT("SRSingleShot"));
	bSwitchAfterShot = FParse::Param(FCommandLine::Get(), TEXT("SRSwitchAfterShot"));
	bMissAll = FParse::Param(FCommandLine::Get(), TEXT("SRMissAll"));
	bRockingMiss = FParse::Param(FCommandLine::Get(), TEXT("SRRockingMiss"));
	bFlyingMiss = FParse::Param(FCommandLine::Get(), TEXT("SRFlyingMiss"));
	bExactAim = FParse::Param(FCommandLine::Get(), TEXT("SRExactAim"))
		|| FParse::Param(FCommandLine::Get(), TEXT("SRNoSpread"));
	bRapidRePress = FParse::Param(FCommandLine::Get(), TEXT("SRRapidRePress"));
	bForceRifleMiss = FParse::Param(FCommandLine::Get(), TEXT("SRRifleMiss"));
	bMissOne = FParse::Param(FCommandLine::Get(), TEXT("SRMissOne")) || bMissAll || bRockingMiss || bFlyingMiss;
	UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[NetProjectile] %s%s%s"),
		bExactAim ? TEXT("mode: spread off, exact-aim checks") : TEXT("mode: normal game spread, spread-aware checks"),
		bRapidRePress ? TEXT(", rapid release and re-press") : TEXT(""),
		bForceRifleMiss ? TEXT(", forced rifle miss") : TEXT(""));
}

void ASRNetProjectileTest::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	if (ASRWeaponBase* Old = BoundWeapon.Get())
	{
		Old->OnProjectileSpawned.Remove(SpawnHandle);
	}
	if (ASRWeaponBase* OldHost = HostShotBoundWeapon.Get())
	{
		OldHost->OnProjectileSpawned.Remove(HostShotSpawnHandle);
	}
	if (ASRWeaponBase* OldRifle = ServerRifleWeapon.Get())
	{
		OldRifle->OnShotResolved.Remove(ServerRifleShotHandle);
	}
	Super::EndPlay(EndPlayReason);
}

void ASRNetProjectileTest::OnHostShotBoltSpawned(ASRProjectile* Projectile)
{
	if (Phase != 5 || !Projectile)
	{
		return;
	}
	HostShotBolts.Add(Projectile);
	++HostShotBoltsSpawned;
	++HostShotRoundsFired;
	++HostShotTotalRoundsFired;
	Projectile->OnProjectileHit.AddUObject(this, &ASRNetProjectileTest::OnHostShotBoltHit);
	const int32 Round = HostShotBoltsSpawned;
	const FVector Direction = Projectile->GetVelocity().GetSafeNormal();
	if (SRIsShotLogEnabled())
	{
		const FRotator LaunchDir = Direction.Rotation();
		UE_LOG(LogAetherwakeEmpires, Log, TEXT("[ShotLog] bolt %s armed at %s, dir P=%.2f Y=%.2f, speed %.0f, range %.0f"),
			*Projectile->GetName(), *Projectile->GetActorLocation().ToCompactString(), LaunchDir.Pitch, LaunchDir.Yaw,
			Projectile->GetBoltSpeed(), Projectile->GetLifeSpan());
	}
	ASRMarineCharacter* HostMarine = FindHostMarine();
	APlayerController* HostPC = HostMarine ? Cast<APlayerController>(HostMarine->GetController()) : nullptr;
	FRotator ControlAim = FRotator::ZeroRotator;
	float AimErrorCm = -1.0f;
	float AimDeviationDeg = -1.0f;
	const float SpreadDegrees = HostMarine && HostMarine->GetEquippedWeapon()
		? HostMarine->GetEquippedWeapon()->GetSpreadDegrees() : 0.0f;
	if (HostPC)
	{
		ControlAim = SRNormalizeAim(HostPC->GetControlRotation());
		AimErrorCm = SRShotAimErrorCm(GetWorld(), HostMarine, Projectile, ControlAim);
		AimDeviationDeg = SRAngleBetweenAims(ControlAim, Direction.Rotation());
		if (Round == 1)
		{
			HostShotFirstControlAim = ControlAim;
			HostShotFirstAimDeviationDeg = AimDeviationDeg;
			HostShotFirstSpreadDegrees = SpreadDegrees;
		}
	}
	UE_LOG(LogAetherwakeEmpires, Warning,
		TEXT("[NetProjectile] host shot bolt %d spawned at %s, towards %s, control P=%.2f Y=%.2f, aim error %.1f cm, target health %.0f, alive %d"),
		Round, *Projectile->GetActorLocation().ToCompactString(), *Direction.ToCompactString(),
		ControlAim.Pitch, ControlAim.Yaw, AimErrorCm,
		Target ? Target->GetHealth() : -1.0f, Target && Target->IsAlive() ? 1 : 0);
}

void ASRNetProjectileTest::OnHostShotBoltHit(ASRProjectile* Projectile, AActor* HitActor, const FVector& HitLocation)
{
	if (Phase != 5)
	{
		return;
	}
	++HostShotImpacts;
			if (HitActor == Target)
		{
			++HostShotBoardHits;
			if (ASRNetTestState* State = SRGetTargetTestState(Target))
			{
				State->SetHostShotHitCount(HostShotBoardHits);
			}
		}
	UE_LOG(LogAetherwakeEmpires, Warning,
		TEXT("[NetProjectile] host shot bolt hit %s at %s, target health %.0f, board hits %d"),
		HitActor ? *HitActor->GetName() : TEXT("world"), *HitLocation.ToCompactString(),
		Target ? Target->GetHealth() : -1.0f, HostShotBoardHits);
	if (SRIsShotLogEnabled() && Projectile)
	{
		UE_LOG(LogAetherwakeEmpires, Log, TEXT("[ShotLog] bolt %s hits %s at %s"),
			*Projectile->GetName(), HitActor ? *HitActor->GetName() : TEXT("none"),
			*Projectile->GetActorLocation().ToCompactString());
	}
}

void ASRNetProjectileTest::OnRifleShotResolved(float TimeSeconds, float AimPitch, float Spread, bool bHit, const FHitResult& Hit)
{
	if (Phase != 7)
	{
		return;
	}
	++RifleShotsResolved;
	if (bRapidRePress && Other && SRProjectileMarineTest(Other) && SRProjectileMarineTest(Other)->HasTestClientRifleRepressed())
	{
		++RifleShotsAfterRepress;
	}
	AActor* HitActor = bHit ? Hit.GetActor() : nullptr;
	if (HitActor && HitActor == Target)
	{
		++RifleBoardHits;
	}
	else
	{
		++RifleOtherHits;
	}
	RifleLastShot = FString::Printf(
		TEXT("aim pitch %.2f, spread %.2f deg, hit %s at %s, board health %.0f, alive %s"),
		AimPitch, Spread, HitActor ? *HitActor->GetName() : TEXT("no actor"),
		bHit ? *Hit.Location.ToCompactString() : TEXT("none"),
		Target ? Target->GetHealth() : -1.0f, Target && Target->IsAlive() ? TEXT("yes") : TEXT("no"));
	UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[NetProjectile] rifle shot %d resolved on server: %s"),
		RifleShotsResolved, *RifleLastShot);
}

void ASRNetProjectileTest::OnBoltSpawned(ASRProjectile* Projectile)
{
	// Only the client's burst spawns projectile bolts before the rifle stage.
	if (Phase != 1 || !Projectile)
	{
		return;
	}
	if (bFlyingMiss)
	{
		// Keep the bolts alive past the 8 s miss phase, so the missed one is still flying.
		Projectile->SetLifeSpan(30.0f);
	}
	Projectile->OnProjectileHit.AddUObject(this, &ASRNetProjectileTest::OnBoltHit);
	if (bSingleShot && SingleBoltSpawnTime < 0.0f)
	{
		SingleBoltSpawnTime = StepTime;
	}
	RecordAimSample(Projectile);
	FBoltTrace& Trace = BoltTraces.AddDefaulted_GetRef();
	Trace.Actor = Projectile;
	Trace.SpawnTime = TotalTime;
	Trace.SpawnLocation = Projectile->GetActorLocation();
	Trace.Direction = Projectile->GetVelocity().GetSafeNormal();
	Trace.LastTime = TotalTime;
	Trace.LastLocation = Trace.SpawnLocation;
	UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[NetProjectile] client bolt %d spawned at %s, speed %.0f, towards %s"),
		BoltTraces.Num(), *Trace.SpawnLocation.ToCompactString(), Projectile->GetBoltSpeed(),
		*Trace.Direction.ToCompactString());
	if (SRIsShotLogEnabled())
	{
		const FRotator LaunchDir = Trace.Direction.Rotation();
		UE_LOG(LogAetherwakeEmpires, Log, TEXT("[ShotLog] bolt %s armed at %s, dir P=%.2f Y=%.2f, speed %.0f, range %.0f"),
			*Projectile->GetName(), *Trace.SpawnLocation.ToCompactString(), LaunchDir.Pitch, LaunchDir.Yaw,
			Projectile->GetBoltSpeed(), Projectile->GetLifeSpan());
	}
						// The server's copy of the aim the client held at its press, so the two can be compared.
		if (Other)
		{
			Trace.SpreadDegrees = Other->GetEquippedWeapon() ? Other->GetEquippedWeapon()->GetSpreadDegrees() : 0.0f;
			const FRotator ControlCopy = SRServerAimCopy(Other);
			// The miss modes press once on the board and once off it. Pair the client's last
			// press aim with the second bolt's direction, not the first bolt's direction.
			if (!bClientServerPressAimKnown || (bMissOne && BoltTraces.Num() >= 2))
			{
				bClientServerPressAimKnown = true;
				ClientServerPressAim = ControlCopy;
			}
			// Angle between this bolt's launch direction and the server's copy of the aim.
			Trace.PressAimGapDeg = SRAngleBetweenAims(Trace.Direction.Rotation(), ControlCopy);
			UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[NetProjectile] server copy of the client aim at bolt %d: P=%.2f Y=%.2f, %s %.2f deg"),
				BoltTraces.Num(), ControlCopy.Pitch, ControlCopy.Yaw,
				BoltTraces.Num() == 1 ? TEXT("bolt direction vs server copy") : TEXT("aim change from bolt 1"),
				Trace.PressAimGapDeg);
		}
}

void ASRNetProjectileTest::RecordAimSample(ASRProjectile* Projectile)
{
	if (!Other || !Projectile)
	{
		return;
	}
	const FVector Eye = Other->GetPawnViewLocation();
	const FRotator AimRot = SRServerAimCopy(Other);
	const FVector AimDir = AimRot.Vector();

	const FVector Spawn = Projectile->GetActorLocation();
	const FVector Flight = Projectile->GetVelocity().GetSafeNormal();
	const float Range = Other->GetEquippedWeapon() ? Other->GetEquippedWeapon()->GetStats().Range : 12000.0f;
	const float SpreadDegrees = Other->GetEquippedWeapon() ? Other->GetEquippedWeapon()->GetSpreadDegrees() : 0.0f;

	// The aim point is where the eye ray stops: the board, a wall, or the end of the weapon range.
	FCollisionQueryParams Params(SCENE_QUERY_STAT(SRWeaponAimCheck), true, Other);
	if (ASRWeaponBase* Weapon = Other->GetEquippedWeapon())
	{
		Params.AddIgnoredActor(Weapon);
	}
	for (TActorIterator<ASRImpactEffect> It(GetWorld()); It; ++It)
	{
		Params.AddIgnoredActor(*It);
	}
	for (TActorIterator<ASRProjectile> It(GetWorld()); It; ++It)
	{
		Params.AddIgnoredActor(*It);
	}
	FHitResult Hit;
	const FVector EyeEnd = Eye + AimDir * Range;
	const FVector AimPoint = GetWorld()->LineTraceSingleByChannel(Hit, Eye, EyeEnd, ECC_Visibility, Params)
		? Hit.ImpactPoint : EyeEnd;

	// How far the spawn sits off the eye-to-aim line itself.
	const float AlongEye = FVector::DotProduct(Spawn - Eye, AimDir);
	const FVector OnEyeLine = Eye + AimDir * AlongEye;
	const float SpawnOffset = FVector::Dist(Spawn, OnEyeLine);

	// How far the bolt's own launch line misses the eye aim point. The check requires the
	// bolt to spawn on the eye line and fly through the eye aim point. A muzzle spawn sits
	// off that line and fails the spawn check.
	const FVector ToAim = AimPoint - Spawn;
	const float AlongFlight = FVector::DotProduct(ToAim, Flight);
	const float AimError = AlongFlight >= 0.0f
		? FVector::Dist(Spawn + Flight * AlongFlight, AimPoint)
		: FVector::Dist(Spawn, AimPoint);

	FAimSample& Sample = AimSamples.AddDefaulted_GetRef();
	Sample.SpawnOffsetCm = SpawnOffset;
	Sample.AimDeviationDeg = SRAngleBetweenAims(AimRot, Flight.Rotation());
	Sample.SpreadDegrees = SpreadDegrees;
	UE_LOG(LogAetherwakeEmpires, Warning,
		TEXT("[NetProjectile] aim check client bolt at %s, eye aim point %s: spawn %.1f cm off the eye line, flight misses the aim point by %.1f cm, aim deviation %.2f deg (spread %.2f deg)"),
		*Spawn.ToCompactString(), *AimPoint.ToCompactString(), SpawnOffset, AimError, Sample.AimDeviationDeg, SpreadDegrees);
}

void ASRNetProjectileTest::OnBoltHit(ASRProjectile* Projectile, AActor* HitActor, const FVector& HitLocation)
{
	for (FBoltTrace& Trace : BoltTraces)
	{
		if (Trace.Actor.Get() == Projectile)
		{
			if (SRIsShotLogEnabled() && Projectile)
			{
				UE_LOG(LogAetherwakeEmpires, Log, TEXT("[ShotLog] bolt %s hits %s at %s"),
					*Projectile->GetName(), HitActor ? *HitActor->GetName() : TEXT("none"),
					*Projectile->GetActorLocation().ToCompactString());
			}
			Trace.bHit = true;
			Trace.HitActorPtr = HitActor;
			Trace.HitActor = HitActor ? HitActor->GetActorNameOrLabel() : TEXT("world");
			Trace.HitLocation = HitLocation;
			Trace.HitBoardPitch = Target ? Target->GetPivotPitch() : 0.0f;
			Trace.LastTime = TotalTime;
			return;
		}
	}
}

void ASRNetProjectileTest::CheckPressAimGuard()
{
	// The client's own press aim next to the aim the server read at bolt 1.
	// A wrap or clamp fault there (a pitch of 355 arriving as +80) shows as a named fail
	// instead of a bolt that flies up. A missing report names which side is missing.
	const int32 PressShotIndex = bMissOne ? 2 : 1;
	const bool bClientAimKnown = Other && SRProjectileMarineTest(Other)->HasTestClientPressAimForShot(PressShotIndex);
	const FRotator Own = bClientAimKnown
		? SRNormalizeAim(FRotator(SRProjectileMarineTest(Other)->GetTestClientPressAimPitchForShot(PressShotIndex),
			SRProjectileMarineTest(Other)->GetTestClientPressAimYawForShot(PressShotIndex), 0.0f))
		: FRotator::ZeroRotator;
	const float GapDeg = bClientAimKnown && bClientServerPressAimKnown
		? SRAngleBetweenAims(Own, ClientServerPressAim) : -1.0f;
	const FString Detail = bClientAimKnown && bClientServerPressAimKnown
		? FString::Printf(TEXT("client press P=%.2f Y=%.2f, server press P=%.2f Y=%.2f, gap %.2f deg (limit 5)"),
			Own.Pitch, Own.Yaw, ClientServerPressAim.Pitch, ClientServerPressAim.Yaw, GapDeg)
		: !bClientAimKnown && !bClientServerPressAimKnown
			? FString(TEXT("missing client press aim and server copy at bolt 1"))
			: !bClientAimKnown
				? FString::Printf(TEXT("missing client press aim (server copy P=%.2f Y=%.2f)"),
					ClientServerPressAim.Pitch, ClientServerPressAim.Yaw)
				: FString::Printf(TEXT("missing server copy at bolt 1 (client press P=%.2f Y=%.2f)"),
					Own.Pitch, Own.Yaw);
	Check(bClientAimKnown && bClientServerPressAimKnown && GapDeg <= 5.0f,
		TEXT("server's copy of the client's press aim is within 5 deg"), Detail);
}

void ASRNetProjectileTest::Check(bool bCondition, const FString& Step, const FString& Detail)
{
	++Checks;
	const FString Line = FString::Printf(TEXT("%s  %-46s %s"), bCondition ? TEXT("PASS") : TEXT("FAIL"), *Step, *Detail);
	Results.Add(Line);
	if (bCondition)
	{
		UE_LOG(LogAetherwakeEmpires, Log, TEXT("[NetProjectile] %s"), *Line);
	}
	else
	{
		++Failures;
		UE_LOG(LogAetherwakeEmpires, Error, TEXT("[NetProjectile] %s"), *Line);
	}
}

void ASRNetProjectileTest::Finish()
{
	if (bFinished)
	{
		return;
	}
	bFinished = true;

	// Exact-aim guard for spread-off runs. Normal spread runs use spread-aware checks.
	if (bExactAim)
	{
		constexpr float AimLimitDeg = 0.15f;
		float MaxSpawnOffset = 0.0f;
		float MaxAimDeviation = 0.0f;
		int32 OutOfSpread = 0;
		for (const FAimSample& Sample : AimSamples)
		{
			MaxSpawnOffset = FMath::Max(MaxSpawnOffset, Sample.SpawnOffsetCm);
			MaxAimDeviation = FMath::Max(MaxAimDeviation, Sample.AimDeviationDeg);
			if (Sample.SpawnOffsetCm > 5.0f || Sample.AimDeviationDeg < 0.0f
				|| Sample.AimDeviationDeg > AimLimitDeg)
			{
				++OutOfSpread;
			}
		}
		Check(AimSamples.Num() > 0 && OutOfSpread == 0,
			TEXT("every bolt spawns on the eye line and flies through the eye aim point"),
			AimSamples.Num() > 0
				? FString::Printf(TEXT("spread off: %d bolts, max spawn offset %.1f cm, max aim deviation %.2f deg (limit %.2f deg), %d outside limit"),
					AimSamples.Num(), MaxSpawnOffset, MaxAimDeviation, AimLimitDeg, OutOfSpread)
				: FString(TEXT("no bolts sampled")));
		const bool bBolt1OnAim = AimSamples.Num() > 0 && AimSamples[0].SpawnOffsetCm <= 5.0f
			&& AimSamples[0].AimDeviationDeg >= 0.0f && AimSamples[0].AimDeviationDeg <= AimLimitDeg;
		Check(bBolt1OnAim, TEXT("bolt 1 spawns on the eye line and flies through the eye aim point"),
			AimSamples.Num() > 0
				? FString::Printf(TEXT("spread off: spawn %.1f cm off the eye line, aim deviation %.2f deg (limit %.2f deg)"),
					AimSamples[0].SpawnOffsetCm, AimSamples[0].AimDeviationDeg, AimLimitDeg)
				: FString(TEXT("no bolt sampled")));
	}
	Results.Insert(bExactAim ? TEXT("mode: spread off, exact-aim checks") : TEXT("mode: normal game spread, spread-aware checks"), 0);
	if (bRapidRePress)
	{
		Results.Insert(TEXT("fire mode: rapid release and re-press"), 1);
	}

	// The bolt table goes into the report under the checks, so a repeat run shows the shots.
	if (BoltLines.Num() > 0)
	{
		Results.Add(TEXT(""));
		Results.Add(TEXT("client bolts on the server:"));
		Results.Append(BoltLines);
	}

	// One line with the server's board-down time and health, and whether the client saw the death.
	if (BoardDownTime >= 0.0f)
	{
		const bool bClientReported = Other && SRProjectileMarineTest(Other)->HasTestClientKillSeen();
		const float ClientHealth = bClientReported ? SRProjectileMarineTest(Other)->GetTestClientKillSeenHealth() : -1.0f;
		const TCHAR* ClientSawDeath = !bClientReported ? TEXT("no report")
			: (ClientHealth >= 0.0f ? TEXT("yes") : TEXT("no"));
		const FString KillLine = FString::Printf(TEXT("kill check: server board down at %.2f s, health %.0f; client saw the death: %s"),
			BoardDownTime, BoardDownHealth, ClientSawDeath);
		UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[NetProjectile] %s"), *KillLine);
		Results.Add(TEXT(""));
		Results.Add(KillLine);
	}

	// The two copies' health at the kill must agree, but only when a kill happened. A miss
	// case leaves the board up, so it has no kill-health comparison to make.
	if (!bMissOne && BoardDownTime >= 0.0f && Other && SRProjectileMarineTest(Other)->HasTestClientKillSeen())
	{
		const float ClientHealth = SRProjectileMarineTest(Other)->GetTestClientKillSeenHealth();
		const bool bSameHealth = BoardDownTime >= 0.0f && ClientHealth >= 0.0f
			&& FMath::Abs(ClientHealth - BoardDownHealth) <= 0.5f;
		Check(bSameHealth, TEXT("client's board health agrees with the server's at the kill"),
			FString::Printf(TEXT("server board health %.0f (down at %.2f s), client saw death: %s at health %.0f"),
				BoardDownTime >= 0.0f ? BoardDownHealth : -1.0f, BoardDownTime,
				ClientHealth >= 0.0f ? TEXT("yes") : TEXT("no"), ClientHealth));
	}

	const FString Summary = FString::Printf(TEXT("RESULT: %s (%d checks, %d failed)"),
		Failures == 0 ? TEXT("PASS") : TEXT("FAIL"), Checks, Failures);
	Results.Add(Summary);
	UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[NetProjectile] %s"), *Summary);

	TArray<FString> Lines;
	Lines.Add(SRBuildMarker());
	Lines.Append(Results);
	const FString Path = FPaths::ProjectSavedDir() / TEXT("NetProjectileTestReport.txt");
	FFileHelper::SaveStringToFile(FString::Join(Lines, TEXT("\n")) + TEXT("\n"), *Path);

	if (APlayerController* PC = FindLocalController())
	{
		UKismetSystemLibrary::QuitGame(this, PC, EQuitPreference::Quit, false);
	}
	else
	{
		FPlatformMisc::RequestExit(false);
	}
}
