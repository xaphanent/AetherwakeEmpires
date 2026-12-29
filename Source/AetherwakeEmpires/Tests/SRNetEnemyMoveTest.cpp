#include "Tests/SRNetEnemyMoveTest.h"

#include "AI/SRUtilityBrainComponent.h"
#include "AetherwakeEmpires.h"
#include "Components/CapsuleComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Game/SRGameMode.h"
#include "GameFramework/PlayerController.h"
#include "InputCoreTypes.h"
#include "Kismet/GameplayStatics.h"
#include "Kismet/KismetSystemLibrary.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Net/UnrealNetwork.h"
#include "Player/SRMarineCharacter.h"
#include "Tests/SRTestHarness.h"
#include "Tests/SRTestInput.h"
#include "Weapons/SRWeaponBase.h"
#include "Weapons/SRWeaponMountHelper.h"

namespace
{
	constexpr float NetEnemyMoveHostTimeoutSeconds = 90.0f;
	constexpr float NetEnemyMoveClientTimeoutSeconds = 45.0f;
	constexpr float NetEnemyMoveClientReadyTimeoutSeconds = 40.0f;
	constexpr float NetEnemyMoveHostObserveSeconds = 4.0f;
	constexpr float NetEnemyMoveClientObserveSeconds = 4.5f;
	constexpr float NetEnemyMoveMinDistanceCm = 120.0f;
	constexpr float NetEnemyMoveMinSpeedCm = 200.0f;
	constexpr float NetEnemyMoveMovingSpeedThresholdCm = 100.0f;
	constexpr float NetEnemyMoveMaxSyncErrorCm = 100.0f;
	constexpr float NetEnemyMoveAnimationWarmupSeconds = 0.20f;
	constexpr float NetEnemyMoveTargetStopDistanceCm = 120.0f;
	constexpr float NetEnemyMoveAttackDelaySeconds = 30.0f;
	constexpr float NetEnemyMoveMaxHandToWeaponCm = 8.0f;
	constexpr float NetEnemyMoveMaxSupportBoreCm = 8.0f;
	constexpr float NetEnemyMoveMinHandGapCm = 11.0f;
	constexpr float NetEnemyMoveMinSupportAlongPct = 0.38f;
	constexpr float NetEnemyMoveMaxSupportAlongPct = 1.10f;

	struct FNetEnemySupportHand
	{
		float BoreCm = 1000.0f;
		float AlongPct = -1.0f;
	};

	float NetEnemyHandToWeaponBox(const USkeletalMeshComponent* Mesh, FName BoneName, const FBox& Bounds)
	{
		if (!Mesh || !Bounds.IsValid || BoneName.IsNone() || Mesh->GetBoneIndex(BoneName) == INDEX_NONE)
		{
			return -1.0f;
		}
		const FVector Point = Mesh->GetBoneLocation(BoneName, EBoneSpaces::WorldSpace);
		const FVector Closest(FMath::Clamp(Point.X, Bounds.Min.X, Bounds.Max.X),
			FMath::Clamp(Point.Y, Bounds.Min.Y, Bounds.Max.Y),
			FMath::Clamp(Point.Z, Bounds.Min.Z, Bounds.Max.Z));
		return static_cast<float>(FVector::Dist(Point, Closest));
	}

	FNetEnemySupportHand NetEnemyMeasureSupportHand(const ASRWeaponBase* Weapon, const USkeletalMeshComponent* Mesh, FName BoneName)
	{
		FNetEnemySupportHand Result;
		if (!Weapon || !Mesh || BoneName.IsNone() || Mesh->GetBoneIndex(BoneName) == INDEX_NONE)
		{
			return Result;
		}
		const FVector Centre = Weapon->GetActorLocation();
		const FVector Forward = Weapon->GetActorForwardVector().GetSafeNormal();
		const float HalfLength = static_cast<float>(FVector::DotProduct(Weapon->GetMuzzleLocation() - Centre, Forward)) - 3.0f;
		if (HalfLength < 5.0f || Forward.IsNearlyZero())
		{
			return Result;
		}
		const FVector Offset = Mesh->GetBoneLocation(BoneName, EBoneSpaces::WorldSpace) - Centre;
		const float Along = static_cast<float>(FVector::DotProduct(Offset, Forward));
		Result.BoreCm = static_cast<float>((Offset - Forward * Along).Size());
		Result.AlongPct = (Along + HalfLength) / (HalfLength * 2.0f);
		return Result;
	}
}

ASRNetEnemyMoveTest::ASRNetEnemyMoveTest()
{
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.TickInterval = 0.0f;
	bReplicates = true;
	bAlwaysRelevant = true;
	SetReplicates(true);
}

void ASRNetEnemyMoveTest::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);
	DOREPLIFETIME(ASRNetEnemyMoveTest, bClientReady);
	DOREPLIFETIME(ASRNetEnemyMoveTest, bEnemyPublished);
	DOREPLIFETIME(ASRNetEnemyMoveTest, PublishedEnemyLocation);
	DOREPLIFETIME(ASRNetEnemyMoveTest, PublishedEnemyClip);
	DOREPLIFETIME(ASRNetEnemyMoveTest, PublishedEnemyState);
	DOREPLIFETIME(ASRNetEnemyMoveTest, PublishedEnemySpeed);
	DOREPLIFETIME(ASRNetEnemyMoveTest, PublishedEnemyArchetype);
	DOREPLIFETIME(ASRNetEnemyMoveTest, PublishedEnemyWeaponMountBone);
	DOREPLIFETIME(ASRNetEnemyMoveTest, bPublishedEnemyWeaponHeldInHand);
	DOREPLIFETIME(ASRNetEnemyMoveTest, bPublishedEnemyWeaponRealMesh);
	DOREPLIFETIME(ASRNetEnemyMoveTest, bDamagePublished);
	DOREPLIFETIME(ASRNetEnemyMoveTest, PublishedEnemyHealth);
	DOREPLIFETIME(ASRNetEnemyMoveTest, bDeathPublished);
}

void ASRNetEnemyMoveTest::LogStep(const FString& Step, const FString& Detail)
{
	const FString Line = FString::Printf(TEXT("STEP  %5.2fs  %-24s %s"), TotalTime, *Step, *Detail);
	Results.Add(Line);
	UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[NetEnemyMoveHost] %s"), *Line);
}

void ASRNetEnemyMoveTest::Check(bool bCondition, const FString& Step, const FString& Detail)
{
	++Checks;
	if (!bCondition)
	{
		++Failures;
	}
	const FString Line = FString::Printf(TEXT("%s  %-64s %s"), bCondition ? TEXT("PASS") : TEXT("FAIL"), *Step, *Detail);
	Results.Add(Line);
	if (bCondition)
	{
		UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[NetEnemyMoveHost] %s"), *Line);
	}
	else
	{
		UE_LOG(LogAetherwakeEmpires, Error, TEXT("[NetEnemyMoveHost] %s"), *Line);
	}
}

void ASRNetEnemyMoveTest::WriteReport()
{
	if (bReportWritten)
	{
		return;
	}
	bReportWritten = true;
	const FString Summary = FString::Printf(TEXT("RESULT: %s (%d checks, %d failed)"),
		Failures == 0 ? TEXT("PASS") : TEXT("FAIL"), Checks, Failures);
	Results.Add(Summary);
	UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[NetEnemyMoveHost] %s"), *Summary);
	const FString Path = FPaths::ProjectSavedDir() / TEXT("NetEnemyMoveHostReport.txt");
	FFileHelper::SaveStringToFile(FString::Join(Results, TEXT("\n")) + TEXT("\n"), *Path);
}

APlayerController* ASRNetEnemyMoveTest::FindLocalController() const
{
	UWorld* World = GetWorld();
	if (!World)
	{
		return nullptr;
	}
	for (FConstPlayerControllerIterator It = World->GetPlayerControllerIterator(); It; ++It)
	{
		APlayerController* PC = It->Get();
		if (PC && PC->IsLocalController())
		{
			return PC;
		}
	}
	return nullptr;
}

APlayerController* ASRNetEnemyMoveTest::FindRemoteController() const
{
	UWorld* World = GetWorld();
	if (!World)
	{
		return nullptr;
	}
	for (FConstPlayerControllerIterator It = World->GetPlayerControllerIterator(); It; ++It)
	{
		APlayerController* PC = It->Get();
		if (PC && !PC->IsLocalController())
		{
			return PC;
		}
	}
	return nullptr;
}

void ASRNetEnemyMoveTest::ServerClientReady_Implementation()
{
	if (bClientReady)
	{
		return;
	}
	bClientReady = true;
	ForceNetUpdate();
	LogStep(TEXT("client ready received"), TEXT("client station is ready"));
}

void ASRNetEnemyMoveTest::ServerDamageObserved_Implementation()
{
	if (bClientDamageObserved)
	{
		return;
	}
	bClientDamageObserved = true;
	LogStep(TEXT("client damage observed"), TEXT("client saw the health drop and hit flash"));
}

void ASRNetEnemyMoveTest::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	TotalTime += DeltaSeconds;
	StateTime += DeltaSeconds;

	if (HasAuthority() && Enemy)
	{
		PublishedEnemyLocation = Enemy->GetActorLocation();
		PublishedEnemyClip = Enemy->GetEnemyAnimationName();
		PublishedEnemyState = Enemy->GetEnemyAnimationStateName();
		PublishedEnemySpeed = static_cast<float>(Enemy->GetVelocity().Size2D());
		PublishedEnemyArchetype = Enemy->GetEnemyArchetype();
		const ASRWeaponBase* EnemyWeapon = Enemy->GetEnemyWeapon();
		PublishedEnemyWeaponMountBone = EnemyWeapon ? EnemyWeapon->GetWeaponMountBone().ToString() : TEXT("none");
		bPublishedEnemyWeaponHeldInHand = EnemyWeapon && EnemyWeapon->IsWeaponHeldInHand();
		bPublishedEnemyWeaponRealMesh = EnemyWeapon && EnemyWeapon->IsUsingRealWeaponMesh();
		PublishedEnemyHealth = Enemy->GetHealth();
		bEnemyPublished = true;
	}
	if (bReportWritten)
	{
		return;
	}

	if (TotalTime > NetEnemyMoveHostTimeoutSeconds)
	{
		Check(false, TEXT("host enemy move check finishes in time"), TEXT("timeout"));
		WriteReport();
		return;
	}

	switch (State)
	{
	case 0: // Wait for both player pawns and the client's ready signal.
	{
		APlayerController* LocalPC = FindLocalController();
		APlayerController* RemotePC = FindRemoteController();
		if (RemotePC && HasAuthority() && GetOwner() != RemotePC)
		{
			SetOwner(RemotePC);
			ForceNetUpdate();
		}
		HostMarine = LocalPC ? Cast<ASRMarineCharacter>(LocalPC->GetPawn()) : nullptr;
		ClientMarine = RemotePC ? Cast<ASRMarineCharacter>(RemotePC->GetPawn()) : nullptr;
		if (!HostMarine || !ClientMarine || !bClientReady)
		{
			break;
		}
		if (!bLoggedPlayers)
		{
			bLoggedPlayers = true;
			LogStep(TEXT("players ready"), FString::Printf(TEXT("hostMarine=%s clientMarine=%s"),
				*HostMarine->GetName(), *ClientMarine->GetName()));
		}
		State = 1;
		StateTime = 0.0f;
		break;
	}
	case 1: // Spawn a real AI enemy through the host Marine's normal T-key gameplay input.
	{
		APlayerController* LocalPC = FindLocalController();
		if (!HostMarine || !LocalPC)
		{
			break;
		}
		if (!bSpawnKeyPressed)
		{
			if (StateTime < 0.5f)
			{
				break;
			}
			bSpawnKeyPressed = true;
			bSpawnKeyDown = true;
			SpawnKeyReleaseTime = StateTime + 0.03f;
			SRTestInput::SendKey(LocalPC, EKeys::T, true);
			LogStep(TEXT("spawn key pressed"), FString::Printf(TEXT("T down hostPC=%s"), *LocalPC->GetName()));
			break;
		}
		if (bSpawnKeyDown)
		{
			if (StateTime < SpawnKeyReleaseTime)
			{
				break;
			}
			SRTestInput::SendKey(LocalPC, EKeys::T, false);
			bSpawnKeyDown = false;
			SpawnKeyReleaseTime = StateTime + 0.03f;
			break;
		}
		if (StateTime < SpawnKeyReleaseTime)
		{
			break;
		}
		for (TActorIterator<ASREnemyCharacter> It(GetWorld()); It; ++It)
		{
			if (IsValid(*It))
			{
				Enemy = *It;
				break;
			}
		}
		if (!Enemy)
		{
			if (StateTime < 5.0f)
			{
				break;
			}
			Check(false, TEXT("host T key spawns a real AI enemy"), TEXT("no enemy spawned after the host pressed T"));
			WriteReport();
			return;
		}
		Enemy->DelayAttack(NetEnemyMoveAttackDelaySeconds);
		// The real attack and advance decisions approach a target outside these ranges.
		Enemy->AttackMoveRange = NetEnemyMoveTargetStopDistanceCm;
		Enemy->AdvanceStopRange = NetEnemyMoveTargetStopDistanceCm;
		bEnemyHasBrain = Enemy->GetUtilityBrain() != nullptr;
		StartLocation = Enemy->GetActorLocation();
		const FString SpawnDetail = FString::Printf(TEXT("enemy=%s class=%s archetype=%d location=%s brain=%d mesh=%s via=T"),
			*Enemy->GetName(), *Enemy->GetClass()->GetName(), static_cast<int32>(Enemy->GetEnemyArchetype()),
			*StartLocation.ToCompactString(), bEnemyHasBrain ? 1 : 0,
			Enemy->HasRiggedEnemyMesh() ? TEXT("rigged") : TEXT("fallback"));
		LogStep(TEXT("enemy spawned"), SpawnDetail);
		Check(Enemy->GetClass() == ASREnemyCharacter::StaticClass() && bEnemyHasBrain,
			TEXT("host T key spawns a real AI enemy with the utility brain"), SpawnDetail);
		Check(Enemy->HasRiggedEnemyMesh(), TEXT("host real AI enemy uses a rigged skeletal mesh"), SpawnDetail);
		State = 2;
		StateTime = 0.0f;
		break;
	}
	case 2: // Watch the real enemy move and animate under its own AI.
	{
		if (!Enemy)
		{
			break;
		}
		const float Speed = static_cast<float>(Enemy->GetVelocity().Size2D());
		const float Moved = static_cast<float>(FVector::Dist2D(Enemy->GetActorLocation(), StartLocation));
		MaxSpeed = FMath::Max(MaxSpeed, Speed);
		MaxMoved = FMath::Max(MaxMoved, Moved);
		const FString Clip = Enemy->GetEnemyAnimationName();
		const FString AnimState = Enemy->GetEnemyAnimationStateName();
		if (Clip != LastClip)
		{
			LastClip = Clip;
			LogStep(TEXT("enemy clip"), FString::Printf(TEXT("%s clip=%s state=%s speed=%.0f moved=%.0f"),
				*Enemy->GetName(), *Clip, *AnimState, Speed, Moved));
		}
		if (Speed > NetEnemyMoveMovingSpeedThresholdCm && Enemy->IsEnemyAnimationPlaying()
			&& (AnimState == TEXT("Walk") || AnimState == TEXT("Run")))
		{
			bSawLocomotion = true;
			LocomotionClip = Clip;
			LocomotionState = AnimState;
		}
		if (StateTime >= NetEnemyMoveHostObserveSeconds)
		{
			const FString BrainDetail = FString::Printf(TEXT("%s class=%s brain=%d decisions=%d moved=%.0fcm maxSpeed=%.0fcm/s"),
				*Enemy->GetName(), *Enemy->GetClass()->GetName(), bEnemyHasBrain ? 1 : 0,
				Enemy->GetDecisionExecutionCount(), MaxMoved, MaxSpeed);
			Check(bEnemyHasBrain && Enemy->GetDecisionExecutionCount() > 0,
				TEXT("host real AI enemy runs its utility brain"), BrainDetail);
			Check(Enemy->GetClass() == ASREnemyCharacter::StaticClass(),
				TEXT("host enemy is a real AI character, not the stationary test enemy"), BrainDetail);
			Check(MaxMoved >= NetEnemyMoveMinDistanceCm && MaxSpeed >= NetEnemyMoveMinSpeedCm,
				TEXT("host real AI enemy moves on its own"), BrainDetail);
			Check(bSawLocomotion, TEXT("host real AI enemy plays a locomotion clip while moving"),
				FString::Printf(TEXT("clip=%s state=%s moved=%.0fcm maxSpeed=%.0fcm/s play=%d"),
					*LocomotionClip, *LocomotionState, MaxMoved, MaxSpeed, Enemy->IsEnemyAnimationPlaying() ? 1 : 0));
			const float HealthBeforeDamage = Enemy->GetHealth();
			UGameplayStatics::ApplyDamage(Enemy, 20.0f, FindLocalController(), nullptr, UDamageType::StaticClass());
			const float HealthAfterDamage = Enemy->GetHealth();
			const FString DamageDetail = FString::Printf(TEXT("health %.1f -> %.1f / %.1f alive=%d flash=%d flashCount=%d"),
				HealthBeforeDamage, HealthAfterDamage, Enemy->GetMaxHealth(), Enemy->IsAlive() ? 1 : 0,
				Enemy->IsEnemyDamageFlashActive() ? 1 : 0, Enemy->GetEnemyDamageFlashCount());
			LogStep(TEXT("enemy damaged"), DamageDetail);
			Check(HealthAfterDamage < HealthBeforeDamage - 0.5f && HealthAfterDamage > 0.0f && Enemy->IsAlive(),
				TEXT("host damage lowers enemy health"), DamageDetail);
			Check(Enemy->IsEnemyDamageFlashActive() && Enemy->GetEnemyDamageFlashCount() > 0,
				TEXT("host enemy shows the hit flash"), DamageDetail);
			PublishedEnemyHealth = HealthAfterDamage;
			bDamagePublished = true;
			ForceNetUpdate();
			State = 3;
			StateTime = 0.0f;
		}
		break;
	}
	case 3: // Wait for the client to see the non-lethal damage, then kill the enemy.
	{
		if (!Enemy)
		{
			break;
		}
		if (!bClientDamageObserved && StateTime < 5.0f)
		{
			break;
		}
		Check(bClientDamageObserved, TEXT("client observed enemy damage before death"),
			FString::Printf(TEXT("acked=%d waited=%.2fs"), bClientDamageObserved ? 1 : 0, StateTime));
		const float HealthBeforeKill = Enemy->GetHealth();
		UGameplayStatics::ApplyDamage(Enemy, HealthBeforeKill + 1000.0f, FindLocalController(), nullptr, UDamageType::StaticClass());
		USkeletalMeshComponent* SkelMesh = Enemy->GetEnemySkeletalMesh();
		ASRWeaponBase* EnemyWeapon = Enemy->GetEnemyWeapon();
		const bool bActorHidden = Enemy->IsHidden();
		const bool bSkelHidden = !SkelMesh || !SkelMesh->IsVisible();
		const bool bStaticHidden = !Enemy->EnemyMesh || !Enemy->EnemyMesh->IsVisible();
		const bool bWeaponHidden = !EnemyWeapon || EnemyWeapon->IsHidden();
		const bool bNoCapsule = !Enemy->GetCapsuleComponent()
			|| Enemy->GetCapsuleComponent()->GetCollisionEnabled() == ECollisionEnabled::NoCollision;
		const FString DeathDetail = FString::Printf(TEXT("health=%.1f alive=%d actorHidden=%d skelHidden=%d staticHidden=%d weaponHidden=%d capsuleOff=%d"),
			Enemy->GetHealth(), Enemy->IsAlive() ? 1 : 0, bActorHidden ? 1 : 0, bSkelHidden ? 1 : 0,
			bStaticHidden ? 1 : 0, bWeaponHidden ? 1 : 0, bNoCapsule ? 1 : 0);
		LogStep(TEXT("enemy killed"), DeathDetail);
		Check(!Enemy->IsAlive() && Enemy->GetHealth() <= 0.01f, TEXT("host lethal damage kills the enemy"), DeathDetail);
		Check(bActorHidden && bSkelHidden && bStaticHidden && bWeaponHidden && bNoCapsule,
			TEXT("host hides the defeated enemy body and weapon"), DeathDetail);
		PublishedEnemyHealth = Enemy->GetHealth();
		bDeathPublished = true;
		ForceNetUpdate();
		State = 4;
		StateTime = 0.0f;
		break;
	}
	case 4: // Give the client time to finish its report, then write the host report.
	{
		if (StateTime >= 2.0f)
		{
			WriteReport();
		}
		break;
	}
	default:
		break;
	}
}

ASRNetEnemyMoveObserver::ASRNetEnemyMoveObserver()
{
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.TickInterval = 0.0f;
}

void ASRNetEnemyMoveObserver::LogStep(const FString& Step, const FString& Detail)
{
	const FString Line = FString::Printf(TEXT("STEP  %5.2fs  %-24s %s"), TotalTime, *Step, *Detail);
	Results.Add(Line);
	UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[NetEnemyMoveObserve] %s"), *Line);
}

void ASRNetEnemyMoveObserver::Check(bool bCondition, const FString& Step, const FString& Detail)
{
	++Checks;
	if (!bCondition)
	{
		++Failures;
	}
	const FString Line = FString::Printf(TEXT("%s  %-64s %s"), bCondition ? TEXT("PASS") : TEXT("FAIL"), *Step, *Detail);
	Results.Add(Line);
	if (bCondition)
	{
		UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[NetEnemyMoveObserve] %s"), *Line);
	}
	else
	{
		UE_LOG(LogAetherwakeEmpires, Error, TEXT("[NetEnemyMoveObserve] %s"), *Line);
	}
}

void ASRNetEnemyMoveObserver::Finish()
{
	if (bFinished)
	{
		return;
	}
	bFinished = true;
	const FString Summary = FString::Printf(TEXT("RESULT: %s (%d checks, %d failed)"),
		Failures == 0 ? TEXT("PASS") : TEXT("FAIL"), Checks, Failures);
	Results.Add(Summary);
	UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[NetEnemyMoveObserve] %s"), *Summary);
	const FString Path = FPaths::ProjectSavedDir() / TEXT("NetEnemyMoveClientReport.txt");
	FFileHelper::SaveStringToFile(FString::Join(Results, TEXT("\n")) + TEXT("\n"), *Path);
	if (APlayerController* PC = UGameplayStatics::GetPlayerController(this, 0))
	{
		UKismetSystemLibrary::QuitGame(this, PC, EQuitPreference::Quit, false);
	}
}

void ASRNetEnemyMoveObserver::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	if (bFinished)
	{
		return;
	}
	TotalTime += DeltaSeconds;

	if (!HostTest)
	{
		for (TActorIterator<ASRNetEnemyMoveTest> It(GetWorld()); It; ++It)
		{
			HostTest = *It;
			break;
		}
	}
	if (!HostTest)
	{
		if (TotalTime > NetEnemyMoveClientTimeoutSeconds)
		{
			Check(false, TEXT("client sees the replicated host enemy test actor"), TEXT("timeout"));
			Finish();
		}
		return;
	}

	if (!bSentReady)
	{
		APlayerController* LocalPC = UGameplayStatics::GetPlayerController(this, 0);
		if (!LocalPC || !HostTest->GetNetConnection())
		{
			ReadyWaitTime += DeltaSeconds;
			if (ReadyWaitTime > NetEnemyMoveClientReadyTimeoutSeconds)
			{
				Check(false, TEXT("client is connected before the enemy spawns"), TEXT("no local controller or net connection"));
				Finish();
			}
			return;
		}
		bSentReady = true;
		LogStep(TEXT("client ready"), FString::Printf(TEXT("controller=%s hostTest=%s"),
			*LocalPC->GetName(), *HostTest->GetName()));
		return;
	}

	if (!HostTest->HasClientReady())
	{
		ReadySendRetryTime -= DeltaSeconds;
		if (ReadySendRetryTime <= 0.0f && HostTest->GetNetConnection())
		{
			ReadySendRetryTime = 0.5f;
			HostTest->ServerClientReady();
			LogStep(TEXT("client ready sent"), TEXT("waiting for host confirmation"));
		}
		return;
	}

	if (TotalTime > NetEnemyMoveClientTimeoutSeconds)
	{
		Check(false, TEXT("client enemy move check finishes in time"), TEXT("timeout"));
		Finish();
		return;
	}

	if (!Enemy)
	{
		for (TActorIterator<ASREnemyCharacter> It(GetWorld()); It; ++It)
		{
			if (IsValid(*It))
			{
				Enemy = *It;
				break;
			}
		}
		if (Enemy)
		{
			LogStep(TEXT("client enemy seen"), FString::Printf(TEXT("enemy=%s class=%s mesh=%s archetype=%d"),
				*Enemy->GetName(), *Enemy->GetClass()->GetName(),
				Enemy->HasRiggedEnemyMesh() ? TEXT("rigged") : TEXT("fallback"),
				static_cast<int32>(Enemy->GetEnemyArchetype())));
		}
	}
	if (!Enemy || !HostTest->HasPublishedEnemy())
	{
		return;
	}
	if (!bEnemySeen)
	{
		bEnemySeen = true;
		EnemySeenTime = TotalTime;
	}

	const FVector ClientLocation = Enemy->GetActorLocation();
	if (!bHaveInitialLocation)
	{
		InitialLocation = ClientLocation;
		bHaveInitialLocation = true;
	}
	const float ClientSpeed = static_cast<float>(Enemy->GetVelocity().Size2D());
	const float HostSpeed = HostTest->GetPublishedEnemySpeed();
	const float ClientMoved = static_cast<float>(FVector::Dist2D(ClientLocation, InitialLocation));
	MaxClientSpeed = FMath::Max(MaxClientSpeed, ClientSpeed);
	MaxHostSpeed = FMath::Max(MaxHostSpeed, HostSpeed);
	MaxClientMoved = FMath::Max(MaxClientMoved, ClientMoved);

	if (Enemy->IsEnemyAnimationPlaying())
	{
		const float Position = Enemy->GetEnemyAnimationPosition();
		if (bHaveAnimPosition && FMath::Abs(Position - LastAnimPosition) > 0.0001f)
		{
			bAnimPositionAdvanced = true;
		}
		LastAnimPosition = Position;
		bHaveAnimPosition = true;
	}

	const FString ClientClip = Enemy->GetEnemyAnimationName();
	const FString ClientState = Enemy->GetEnemyAnimationStateName();
	const FString HostClip = HostTest->GetPublishedEnemyClip();
	const FString HostState = HostTest->GetPublishedEnemyState();

	if (HostSpeed > NetEnemyMoveMovingSpeedThresholdCm && ClientSpeed > NetEnemyMoveMovingSpeedThresholdCm)
	{
		if (!bMovingWindowStarted)
		{
			bMovingWindowStarted = true;
			MovingStartTime = TotalTime;
		}
		if (TotalTime - MovingStartTime >= NetEnemyMoveAnimationWarmupSeconds)
		{
			++MovingSamples;
			const float SyncError = static_cast<float>(FVector::Dist(ClientLocation, HostTest->GetPublishedEnemyLocation()));
			MaxSyncError = FMath::Max(MaxSyncError, SyncError);
			SumSyncError += SyncError;
			if (Enemy->IsEnemyAnimationPlaying())
			{
				++AnimationPlayingSamples;
			}
			if (ClientClip == HostClip)
			{
				++ClipMatches;
				CurrentClipMismatchRun = 0;
				if ((ClientState == TEXT("Run") || ClientState == TEXT("Walk")) && ClientState == HostState)
				{
					++LocomotionClipMatches;
				}
			}
			else
			{
				++ClipMismatches;
				++CurrentClipMismatchRun;
				MaxClipMismatchRun = FMath::Max(MaxClipMismatchRun, CurrentClipMismatchRun);
				if (ClipMismatches <= 3)
				{
					LastClipMismatch = FString::Printf(TEXT("host=%s client=%s hostState=%s clientState=%s hostSpeed=%.0f clientSpeed=%.0f"),
						*HostClip, *ClientClip, *HostState, *ClientState, HostSpeed, ClientSpeed);
					LogStep(TEXT("clip mismatch"), LastClipMismatch);
				}
			}
			if (ClientState == HostState)
			{
				++StateMatches;
				CurrentStateMismatchRun = 0;
			}
			else
			{
				++StateMismatches;
				++CurrentStateMismatchRun;
				MaxStateMismatchRun = FMath::Max(MaxStateMismatchRun, CurrentStateMismatchRun);
				if (StateMismatches <= 3)
				{
					LogStep(TEXT("state mismatch"), FString::Printf(TEXT("hostState=%s clientState=%s hostClip=%s clientClip=%s"),
						*HostState, *ClientState, *HostClip, *ClientClip));
				}
			}

			const ASRWeaponBase* ClientWeapon = Enemy->GetEnemyWeapon();
			USkeletalMeshComponent* ClientMesh = Enemy->GetEnemySkeletalMesh();
			if (ClientWeapon && ClientMesh)
			{
				const FName RightHandBone = SRWeaponMountHelper::ResolveHandBone(ClientMesh, false);
				const FName LeftHandBone = SRWeaponMountHelper::ResolveHandBone(ClientMesh, true);
				const FString ClientMountBone = ClientWeapon->GetWeaponMountBone().ToString();
				const bool bAttached = ClientWeapon->GetRootComponent()
					&& ClientWeapon->GetRootComponent()->GetAttachParent() == ClientMesh;
				const bool bHandMount = ClientWeapon->IsWeaponHeldInHand() && !RightHandBone.IsNone()
					&& ClientWeapon->GetWeaponMountBone() == RightHandBone;
				const bool bRealVisible = ClientWeapon->IsUsingRealWeaponMesh() && !ClientWeapon->IsHidden();
				const bool bHostMatch = ClientMountBone.Equals(HostTest->GetPublishedEnemyWeaponMountBone(), ESearchCase::IgnoreCase)
					&& ClientWeapon->IsWeaponHeldInHand() == HostTest->IsPublishedEnemyWeaponHeldInHand()
					&& ClientWeapon->IsUsingRealWeaponMesh() == HostTest->IsPublishedEnemyWeaponRealMesh();
				bEveryHoldSampleAttached &= bAttached;
				bEveryHoldSampleHandMount &= bHandMount;
				bEveryHoldSampleRealVisible &= bRealVisible;
				bEveryHoldSampleHostMatch &= bHostMatch;
				const FBox Bounds = SRTestHarness::WeaponBounds(ClientWeapon);
				if (Bounds.IsValid && !RightHandBone.IsNone() && !LeftHandBone.IsNone()
					&& ClientMesh->GetBoneIndex(RightHandBone) != INDEX_NONE && ClientMesh->GetBoneIndex(LeftHandBone) != INDEX_NONE)
				{
					const FVector HandR = ClientMesh->GetBoneLocation(RightHandBone, EBoneSpaces::WorldSpace);
					const FVector HandL = ClientMesh->GetBoneLocation(LeftHandBone, EBoneSpaces::WorldSpace);
					const float HandGap = static_cast<float>(FVector::Dist(HandR, HandL));
					const float RightHandGap = NetEnemyHandToWeaponBox(ClientMesh, RightHandBone, Bounds);
					const float LeftHandGap = NetEnemyHandToWeaponBox(ClientMesh, LeftHandBone, Bounds);
					const FNetEnemySupportHand Support = NetEnemyMeasureSupportHand(ClientWeapon, ClientMesh, LeftHandBone);
					MinHandGap = FMath::Min(MinHandGap, HandGap);
					MaxRightHandToWeaponCm = FMath::Max(MaxRightHandToWeaponCm, RightHandGap);
					MaxLeftHandToWeaponCm = FMath::Max(MaxLeftHandToWeaponCm, LeftHandGap);
					MaxSupportBoreCm = FMath::Max(MaxSupportBoreCm, Support.BoreCm);
					MinSupportAlong = FMath::Min(MinSupportAlong, Support.AlongPct);
					MaxSupportAlong = FMath::Max(MaxSupportAlong, Support.AlongPct);
					++WeaponHoldSamples;
					LastHoldDetail = FString::Printf(
						TEXT("weapon=%s mount=%s hostMount=%s attached=%d handMount=%d realVisible=%d hostMatch=%d handGap=%.1fcm rWpn=%.1fcm lWpn=%.1fcm lBore=%.1fcm lAlong=%.2f..%.2f"),
						*ClientWeapon->GetName(), *ClientMountBone, *HostTest->GetPublishedEnemyWeaponMountBone(),
						bAttached ? 1 : 0, bHandMount ? 1 : 0, bRealVisible ? 1 : 0, bHostMatch ? 1 : 0,
						HandGap, RightHandGap, LeftHandGap, Support.BoreCm, Support.AlongPct, Support.AlongPct);
				}
			}
		}
	}

	if (!bMoveChecksRecorded && TotalTime - EnemySeenTime >= NetEnemyMoveClientObserveSeconds)
	{
		bMoveChecksRecorded = true;
		const float AverageSyncError = MovingSamples > 0 ? static_cast<float>(SumSyncError / MovingSamples) : -1.0f;
		const FString EnemyDetail = FString::Printf(TEXT("enemy=%s class=%s mesh=%s archetype=%d hostArchetype=%d"),
			*Enemy->GetName(), *Enemy->GetClass()->GetName(),
			Enemy->HasRiggedEnemyMesh() ? TEXT("rigged") : TEXT("fallback"),
			static_cast<int32>(Enemy->GetEnemyArchetype()), static_cast<int32>(HostTest->GetPublishedEnemyArchetype()));
		Check(Enemy->GetClass() == ASREnemyCharacter::StaticClass() && Enemy->HasRiggedEnemyMesh()
			&& Enemy->GetEnemyArchetype() == HostTest->GetPublishedEnemyArchetype(),
			TEXT("client sees the replicated real AI enemy and rig"), EnemyDetail);
		Check(MaxClientMoved >= NetEnemyMoveMinDistanceCm && MaxClientSpeed >= NetEnemyMoveMinSpeedCm,
			TEXT("client enemy moves with replicated AI movement"),
			FString::Printf(TEXT("moved=%.0fcm maxClientSpeed=%.0fcm/s maxHostSpeed=%.0fcm/s"),
				MaxClientMoved, MaxClientSpeed, MaxHostSpeed));
		Check(MovingSamples >= 3 && MaxSyncError <= NetEnemyMoveMaxSyncErrorCm,
			TEXT("client enemy stays in sync with the host while moving"),
			FString::Printf(TEXT("samples=%d maxError=%.1fcm avgError=%.1fcm limit=%.0fcm"),
				MovingSamples, MaxSyncError, AverageSyncError, NetEnemyMoveMaxSyncErrorCm));
		const int32 AllowedTransitionMismatches = FMath::Max(1, MovingSamples / 10);
		Check(MovingSamples >= 5 && ClipMatches > 0 && StateMatches > 0 && LocomotionClipMatches >= 2
			&& ClipMismatches <= AllowedTransitionMismatches && StateMismatches <= AllowedTransitionMismatches
			&& MaxClipMismatchRun <= 2 && MaxStateMismatchRun <= 2,
			TEXT("client enemy animation matches the host while moving"),
			FString::Printf(TEXT("samples=%d clipMatches=%d clipMismatches=%d maxClipRun=%d stateMatches=%d stateMismatches=%d maxStateRun=%d locomotionMatches=%d allowed=%d"),
				MovingSamples, ClipMatches, ClipMismatches, MaxClipMismatchRun, StateMatches, StateMismatches,
				MaxStateMismatchRun, LocomotionClipMatches, AllowedTransitionMismatches));
		Check(AnimationPlayingSamples >= 3 && bAnimPositionAdvanced,
			TEXT("client enemy animation plays while moving"),
			FString::Printf(TEXT("playingSamples=%d animAdvance=%d samples=%d"),
				AnimationPlayingSamples, bAnimPositionAdvanced ? 1 : 0, MovingSamples));
		const bool bHoldOk = WeaponHoldSamples >= 5 && bEveryHoldSampleAttached && bEveryHoldSampleHandMount
			&& bEveryHoldSampleRealVisible && bEveryHoldSampleHostMatch
			&& MinHandGap >= NetEnemyMoveMinHandGapCm
			&& MaxRightHandToWeaponCm >= 0.0f && MaxRightHandToWeaponCm <= NetEnemyMoveMaxHandToWeaponCm
			&& MaxLeftHandToWeaponCm >= 0.0f && MaxLeftHandToWeaponCm <= NetEnemyMoveMaxHandToWeaponCm
			&& MaxSupportBoreCm <= NetEnemyMoveMaxSupportBoreCm
			&& MinSupportAlong >= NetEnemyMoveMinSupportAlongPct && MaxSupportAlong <= NetEnemyMoveMaxSupportAlongPct;
		Check(bHoldOk, TEXT("client enemy weapon stays in the right-hand two-hand hold while moving"),
			FString::Printf(TEXT("samples=%d attached=%d handMount=%d realVisible=%d hostMatch=%d handGapMin=%.1fcm rWpnMax=%.1fcm lWpnMax=%.1fcm lBoreMax=%.1fcm lAlong=%.2f..%.2f | %s"),
				WeaponHoldSamples, bEveryHoldSampleAttached ? 1 : 0, bEveryHoldSampleHandMount ? 1 : 0,
				bEveryHoldSampleRealVisible ? 1 : 0, bEveryHoldSampleHostMatch ? 1 : 0, MinHandGap,
				MaxRightHandToWeaponCm, MaxLeftHandToWeaponCm, MaxSupportBoreCm, MinSupportAlong,
				MaxSupportAlong, *LastHoldDetail));
	}

	if (HostTest->HasPublishedDamage() && !bDeathCheckRecorded)
	{
		if (HostHealthAfterDamage < 0.0f && HostTest->GetPublishedEnemyHealth() > 0.0f
			&& HostTest->GetPublishedEnemyHealth() < Enemy->GetMaxHealth() - 0.5f)
		{
			HostHealthAfterDamage = HostTest->GetPublishedEnemyHealth();
		}
		if (Enemy->IsEnemyDamageFlashActive() || Enemy->GetEnemyDamageFlashCount() > 0)
		{
			bSawDamageFlash = true;
		}
		if (!bSawHealthDrop && Enemy->IsAlive() && Enemy->GetHealth() < Enemy->GetMaxHealth() - 0.5f
			&& FMath::Abs(Enemy->GetHealth() - HostTest->GetPublishedEnemyHealth()) <= 1.0f)
		{
			bSawHealthDrop = true;
			ClientHealthAfterDamage = Enemy->GetHealth();
			USkeletalMeshComponent* SkelMesh = Enemy->GetEnemySkeletalMesh();
			bSawAliveVisibleAfterDamage = !Enemy->IsHidden() && SkelMesh && SkelMesh->IsVisible();
			bSawDamageFlash = bSawDamageFlash || Enemy->IsEnemyDamageFlashActive() || Enemy->GetEnemyDamageFlashCount() > 0;
			LogStep(TEXT("client enemy damaged"), FString::Printf(
				TEXT("health=%.1f hostHealth=%.1f flash=%d flashCount=%d visibleAlive=%d"),
				ClientHealthAfterDamage, HostHealthAfterDamage, bSawDamageFlash ? 1 : 0,
				Enemy->GetEnemyDamageFlashCount(), bSawAliveVisibleAfterDamage ? 1 : 0));
		}
		if (!bSentDamageObserved && bSawHealthDrop && bSawDamageFlash && bSawAliveVisibleAfterDamage)
		{
			bSentDamageObserved = true;
			HostTest->ServerDamageObserved();
			LogStep(TEXT("client damage observed sent"), TEXT("waiting for the host kill"));
		}
	}

	if (HostTest->HasPublishedDeath() && bMoveChecksRecorded)
	{
		DeathWaitTime += DeltaSeconds;
		const bool bClientDead = !Enemy->IsAlive() && Enemy->GetHealth() <= 0.01f
			&& FMath::Abs(Enemy->GetHealth() - HostTest->GetPublishedEnemyHealth()) <= 0.01f;
		if (bClientDead || DeathWaitTime > 3.0f)
		{
			bDeathCheckRecorded = true;
			const float DamageSyncError = (bSawHealthDrop && HostHealthAfterDamage >= 0.0f)
				? FMath::Abs(ClientHealthAfterDamage - HostHealthAfterDamage) : -1.0f;
			Check(bSawHealthDrop && bSawDamageFlash && bSawAliveVisibleAfterDamage
				&& DamageSyncError >= 0.0f && DamageSyncError <= 1.0f,
				TEXT("client sees enemy damage and hit flash while it stays visible"),
				FString::Printf(TEXT("health=%.1f hostHealth=%.1f maxHealth=%.1f delta=%.1f flash=%d flashCount=%d visibleAlive=%d"),
					ClientHealthAfterDamage, HostHealthAfterDamage, Enemy->GetMaxHealth(), DamageSyncError,
					bSawDamageFlash ? 1 : 0, Enemy->GetEnemyDamageFlashCount(), bSawAliveVisibleAfterDamage ? 1 : 0));
			Check(bClientDead, TEXT("client sees enemy death with zero health"),
				FString::Printf(TEXT("alive=%d health=%.1f hostHealth=%.1f waited=%.2fs"),
					Enemy->IsAlive() ? 1 : 0, Enemy->GetHealth(), HostTest->GetPublishedEnemyHealth(), DeathWaitTime));
			USkeletalMeshComponent* SkelMesh = Enemy->GetEnemySkeletalMesh();
			ASRWeaponBase* EnemyWeapon = Enemy->GetEnemyWeapon();
			const bool bActorHidden = Enemy->IsHidden();
			const bool bSkelHidden = !SkelMesh || !SkelMesh->IsVisible();
			const bool bStaticHidden = !Enemy->EnemyMesh || !Enemy->EnemyMesh->IsVisible();
			const bool bWeaponHidden = !EnemyWeapon || EnemyWeapon->IsHidden();
			const bool bNoCapsule = !Enemy->GetCapsuleComponent()
				|| Enemy->GetCapsuleComponent()->GetCollisionEnabled() == ECollisionEnabled::NoCollision;
			Check(bClientDead && bActorHidden && bSkelHidden && bStaticHidden && bWeaponHidden && bNoCapsule,
				TEXT("client hides the defeated enemy body and weapon"),
				FString::Printf(TEXT("actorHidden=%d skelHidden=%d staticHidden=%d weaponHidden=%d capsuleOff=%d"),
					bActorHidden ? 1 : 0, bSkelHidden ? 1 : 0, bStaticHidden ? 1 : 0,
					bWeaponHidden ? 1 : 0, bNoCapsule ? 1 : 0));
			Finish();
		}
	}
}
