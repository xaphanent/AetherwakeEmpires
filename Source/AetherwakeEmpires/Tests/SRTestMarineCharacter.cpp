#include "Tests/SRTestMarineCharacter.h"

#include "AetherwakeEmpires.h"
#include "Cover/SRCoverComponent.h"
#include "Components/CapsuleComponent.h"
#include "Components/StaticMeshComponent.h"
#include "CollisionQueryParams.h"
#include "CollisionShape.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/World.h"
#include "HAL/PlatformProcess.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Tests/SRMarineTestComponent.h"
#include "Tests/SRNetTestSwitch.h"
#include "Tests/SRTestCoverComponent.h"
#include "Tests/SRTestWeapons.h"
#include "TimerManager.h"

ASRTestMarineCharacter::ASRTestMarineCharacter(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer.SetDefaultSubobjectClass<USRTestCoverComponent>(TEXT("CoverComponent")))
{
	CreateDefaultSubobject<USRMarineTestComponent>(TEXT("NetTestComponent"));
}

USRMarineTestComponent* ASRTestMarineCharacter::GetTestComponent() const
{
	return FindComponentByClass<USRMarineTestComponent>();
}

UClass* ASRTestMarineCharacter::GetDefaultWeaponClass() const
{
	if (FParse::Param(FCommandLine::Get(), TEXT("SRPlasmaWeapon")))
	{
		return ASRTestPlasmaWeapon::StaticClass();
	}
	if (FParse::Param(FCommandLine::Get(), TEXT("SRProjectileWeapon")))
	{
		return ASRTestProjectileWeapon::StaticClass();
	}
	return ASRTestRifle::StaticClass();
}

UClass* ASRTestMarineCharacter::GetNextWeaponClass(const ASRWeaponBase* Current) const
{
	if (!Current || Current->IsA<ASRTestPlasmaWeapon>())
	{
		return ASRTestRifle::StaticClass();
	}
	if (Current->IsA<ASRTestProjectileWeapon>())
	{
		return ASRTestPlasmaWeapon::StaticClass();
	}
	return ASRTestProjectileWeapon::StaticClass();
}

void ASRTestMarineCharacter::StartSlide()
{
	USRMarineTestComponent* Test = GetTestComponent();
	if (Test)
	{
		Test->ClearLocalSlideEnd();
		Test->ClearClientSlideCorrections();
	}
	Super::StartSlide();
	if (Test && IsSliding())
	{
		Test->CaptureTestSlideStart(GetSlideStartLocation());
	}
}

void ASRTestMarineCharacter::OnSlideStarted()
{
	if (USRMarineTestComponent* Test = GetTestComponent())
	{
		if (!HasAuthority() && IsLocallyControlled())
		{
			Test->RecordLocalSlideStart();
		}
		else if (HasAuthority() && !IsLocallyControlled())
		{
			Test->RecordServerSlideStartTime();
		}
	}
}

void ASRTestMarineCharacter::SendSlideStartRequest()
{
	if (USRMarineTestComponent* Test = GetTestComponent())
	{
		Test->ReportSlideStartRequestSent(SlideStartRequestSeq);
	}
	Super::SendSlideStartRequest();
}

void ASRTestMarineCharacter::OnSlideEnded(const FVector& ObservedEnd, const FVector& EndTarget, bool bBlockedByWall,
	float ShortCm, bool bReachedTarget)
{
	USRMarineTestComponent* Test = GetTestComponent();
	if (!Test)
	{
		return;
	}
	if (SRIsNetTestSession())
	{
		Test->CaptureTestSlideEnd(GetActorLocation());
		const TCHAR* CaptureRole = HasAuthority()
			? (IsLocallyControlled() ? TEXT("host-owner") : TEXT("server-copy"))
			: TEXT("client-owner");
		const FVector CapturedEnd = GetActorLocation();
		UE_LOG(LogAetherwakeEmpires, Warning,
			TEXT("[NetObserve] slide end on %s: start %s end %s target %s (end gap %.1f cm, target gap %.1f cm, blocked %s, short of target %.1f cm, reached target %s)"),
			CaptureRole, *SlideStartLocation.ToCompactString(), *CapturedEnd.ToCompactString(),
			*EndTarget.ToCompactString(), FVector::Dist2D(SlideStartLocation, CapturedEnd),
			ShortCm, bBlockedByWall ? TEXT("yes") : TEXT("no"), ShortCm,
			bReachedTarget ? TEXT("yes") : TEXT("no"));
		if (HasAuthority() && !IsLocallyControlled())
		{
			Test->RecordServerSlideEnd(bBlockedByWall, ShortCm, bReachedTarget);
		}
		Test->RecordSlideEnd(ObservedEnd);
		if (HasAuthority() && !IsLocallyControlled() && EarlyStopBlocker.IsValid())
		{
			EarlyStopBlocker->Destroy();
			EarlyStopBlocker.Reset();
		}
	}
}

void ASRTestMarineCharacter::Server_EnterCover_Implementation(FVector ApproachDirection)
{
	if (USRMarineTestComponent* Test = GetTestComponent())
	{
		if (Test->HoldEnterCoverResultForStaleTest(ApproachDirection))
		{
			return;
		}
	}
	Super::Server_EnterCover_Implementation(ApproachDirection);
}

void ASRTestMarineCharacter::Server_StartSlide_Implementation(FVector StartLocation, FVector Direction, float Speed, int32 RequestSeq)
{
	USRMarineTestComponent* Test = GetTestComponent();
	if (!Test)
	{
		Super::Server_StartSlide_Implementation(StartLocation, Direction, Speed, RequestSeq);
		return;
	}

#if WITH_EDITOR
	if (!bTestSkipDelayInjection)
	{
		int32 DelayMs = 0;
		if (!bTestStallApplied)
		{
			int32 HostStallMs = 0;
			if (FParse::Value(FCommandLine::Get(), TEXT("SRHostStall="), HostStallMs) && HostStallMs > 0)
			{
				bTestStallApplied = true;
				DelayMs += HostStallMs;
				UE_LOG(LogAetherwakeEmpires, Warning,
					TEXT("[NetTest] host slide-start delay %d ms (slide-start timing only)"), HostStallMs);
			}
		}
		if (!bTestDelayHandled)
		{
			int32 FirstDelayMs = 0;
			if (FParse::Value(FCommandLine::Get(), TEXT("SRDelayFirstSlideStartMs="), FirstDelayMs) && FirstDelayMs > 0)
			{
				bTestDelayHandled = true;
				DelayMs += FirstDelayMs;
			}
		}
		if (DelayMs > 0)
		{
			UE_LOG(LogAetherwakeEmpires, Warning,
				TEXT("[NetObserve] Server_StartSlide delayed seq %d by %d ms on purpose (test injection)"),
				RequestSeq, DelayMs);
			FTimerHandle DelayedSlideStart;
			GetWorldTimerManager().SetTimer(DelayedSlideStart,
				FTimerDelegate::CreateWeakLambda(this, [this, StartLocation, Direction, Speed, RequestSeq]()
				{
					bTestSkipDelayInjection = true;
					Server_StartSlide_Implementation(StartLocation, Direction, Speed, RequestSeq);
					bTestSkipDelayInjection = false;
				}),
				static_cast<float>(DelayMs) / 1000.0f, false);
			return;
		}
		if (FParse::Param(FCommandLine::Get(), TEXT("SRRejectFirstSlideStart")) && !bTestRejectedFirstSlideStart)
		{
			bTestRejectedFirstSlideStart = true;
			UE_LOG(LogAetherwakeEmpires, Warning,
				TEXT("[NetObserve] Server_StartSlide rejected seq %d: reason test injection"), RequestSeq);
			return;
		}
	}
#endif

	const FVector Dir = Direction.GetSafeNormal2D();
	if (Dir.IsNearlyZero() || IsSliding() || !IsAlive())
	{
		UE_LOG(LogAetherwakeEmpires, Warning,
			TEXT("[NetObserve] Server_StartSlide rejected seq %d: direction zero %s, already sliding %s, alive %s"),
			RequestSeq, Dir.IsNearlyZero() ? TEXT("yes") : TEXT("no"),
			IsSliding() ? TEXT("yes") : TEXT("no"), IsAlive() ? TEXT("yes") : TEXT("no"));
		return;
	}

	// Focused sweep-block regression: give the server copy a clear gap from the reported
	// start so a test blocker can sit between them. The slide lane is clear in this direction.
	const bool bSweepBlockedStart = FParse::Param(FCommandLine::Get(), TEXT("SRSweepBlockedStart"));
	const bool bSweepBlockedStartOld = bSweepBlockedStart
		&& FParse::Param(FCommandLine::Get(), TEXT("SRSweepBlockedStartOld"));
	if (bSweepBlockedStart)
	{
		float SweepBlockGapCm = 120.0f;
		FParse::Value(FCommandLine::Get(), TEXT("SRSweepBlockGapCm="), SweepBlockGapCm);
		if (SweepBlockGapCm > 0.0f)
		{
			SetActorLocation(GetActorLocation() + Dir * SweepBlockGapCm, true);
		}
	}

	// Test-only start poses before the server reads its own position.
	int32 StartAheadCm = 0;
	if (FParse::Value(FCommandLine::Get(), TEXT("SRSlideStartAheadCm="), StartAheadCm) && StartAheadCm > 0)
	{
		SetActorLocation(GetActorLocation() + Dir * static_cast<float>(StartAheadCm), true);
	}
	if (FParse::Param(FCommandLine::Get(), TEXT("SROldSlideStart")))
	{
		int32 OldStartGapCm = 0;
		if (FParse::Value(FCommandLine::Get(), TEXT("SROldSlideStartCm="), OldStartGapCm) && OldStartGapCm > 0)
		{
			SetActorLocation(GetActorLocation() - Dir * static_cast<float>(OldStartGapCm), true);
		}
	}

	const FVector ServerStart = GetActorLocation();
	const FVector ReportedStart = FVector(StartLocation.X, StartLocation.Y, ServerStart.Z);
	const float StartGap = FVector::Dist2D(ReportedStart, ServerStart);
	const bool bUseReportedStart = Test->UseReportedSlideStart(StartLocation, ServerStart);
	bool bAtReportedStart = false;
	ESRSlideStartPath StartPath = ESRSlideStartPath::IgnoredReported;
	if (bUseReportedStart)
	{
		if (StartGap <= 0.1f)
		{
			bAtReportedStart = true;
			StartPath = ESRSlideStartPath::ReportedAtOwnStart;
		}
		else
		{
			AStaticMeshActor* SweepBlocker = nullptr;
			FVector SweepBlockerCentre = FVector::ZeroVector;
			if (bSweepBlockedStart && GetWorld())
			{
				UStaticMesh* Cube = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
				if (Cube)
				{
					// Put a thin, tall wall halfway between the copy and the reported start.
					const FVector ToReported = (ReportedStart - ServerStart).GetSafeNormal2D();
					SweepBlockerCentre = FMath::Lerp(ServerStart, ReportedStart, 0.5f);
					const float CapsuleHalfHeight = GetCapsuleComponent()
						? GetCapsuleComponent()->GetScaledCapsuleHalfHeight() : 96.0f;
					SweepBlockerCentre.Z = ServerStart.Z - CapsuleHalfHeight + 100.0f;
					const FRotator BlockerRotation(0.0f, ToReported.Rotation().Yaw - 90.0f, 0.0f);
					FActorSpawnParameters SpawnParams;
					SpawnParams.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
					SweepBlocker = GetWorld()->SpawnActor<AStaticMeshActor>(AStaticMeshActor::StaticClass(),
						FTransform(BlockerRotation, SweepBlockerCentre), SpawnParams);
					if (SweepBlocker)
					{
						SweepBlocker->SetReplicates(false);
						if (UStaticMeshComponent* BlockMesh = SweepBlocker->GetStaticMeshComponent())
						{
							BlockMesh->SetMobility(EComponentMobility::Movable);
							BlockMesh->SetStaticMesh(Cube);
						}
						// 300 cm wide across the lane, 4 cm thick along the lane, 200 cm tall.
						SweepBlocker->SetActorScale3D(FVector(3.0f, 0.04f, 2.0f));
					}
				}
			}
			// Sweep to the reported start instead of teleporting, so a wall or prop between
			// the copies cannot place the server body inside geometry. Only use the reported
			// point as the slide origin when the copy actually reaches it.
			if (bSweepBlockedStartOld)
			{
				// Deliberate negative case: old teleport ignores the blocker.
				SetActorLocation(ReportedStart, false);
				bAtReportedStart = true;
				StartPath = ESRSlideStartPath::SweptToReported;
			}
			else
			{
				FHitResult StartHit;
				SetActorLocation(ReportedStart, true, &StartHit);
				bAtReportedStart = !StartHit.bBlockingHit && !StartHit.bStartPenetrating
					&& FVector::Dist2D(GetActorLocation(), ReportedStart) <= 1.0f;
				if (!bAtReportedStart)
				{
					SetActorLocation(ServerStart, true);
					StartPath = ESRSlideStartPath::SweepBlockedFallback;
				}
				else
				{
					StartPath = ESRSlideStartPath::SweptToReported;
				}
			}
			if (bSweepBlockedStart)
			{
				bool bOwnStartClear = false;
				if (GetWorld())
				{
					const UCapsuleComponent* Capsule = GetCapsuleComponent();
					const float Radius = Capsule ? Capsule->GetScaledCapsuleRadius() : 45.0f;
					const float HalfHeight = Capsule ? Capsule->GetScaledCapsuleHalfHeight() : 96.0f;
					FCollisionQueryParams OverlapParams(SCENE_QUERY_STAT(SRTestSlideStartOverlap), false, this);
					OverlapParams.AddIgnoredActor(this);
					const FCollisionShape Shape = FCollisionShape::MakeCapsule(Radius - 0.5f, HalfHeight - 0.5f);
					bOwnStartClear = !GetWorld()->OverlapBlockingTestByChannel(GetActorLocation(), FQuat::Identity,
						ECC_Pawn, Shape, OverlapParams);
				}
				Test->SetTestServerSlideSweepGuard(ServerStart, SweepBlockerCentre, SweepBlocker != nullptr, bOwnStartClear);
				UE_LOG(LogAetherwakeEmpires, Warning,
					TEXT("[NetObserve] sweep blocked start test on server-copy: own %s reported %s gap %.1f cm, blocker at %s, path %s, own start clear %s"),
					*ServerStart.ToCompactString(), *ReportedStart.ToCompactString(), StartGap,
					*SweepBlockerCentre.ToCompactString(), SRSlideStartPathName(StartPath),
					bOwnStartClear ? TEXT("yes") : TEXT("no"));
				if (SweepBlocker)
				{
					SweepBlocker->Destroy();
				}
			}
		}
	}

	Super::Server_StartSlide_Implementation(StartLocation, Direction, Speed, RequestSeq);
	if (!IsSliding())
	{
		return;
	}

	const FVector FinalStart = GetSlideStartLocation();
	Test->CaptureTestSlideStart(FinalStart);
	const float FinalStartGap = FVector::Dist2D(FinalStart, ReportedStart);
	UE_LOG(LogAetherwakeEmpires, Warning,
		TEXT("[NetObserve] Server_StartSlide accepted seq %d on server-copy"), RequestSeq);
	UE_LOG(LogAetherwakeEmpires, Warning,
		TEXT("[NetObserve] slide start path on server-copy: reported %s own %s gap %.1f cm, use reported %s, path %s, final start %s (gap %.1f cm)"),
		*ReportedStart.ToCompactString(), *ServerStart.ToCompactString(), StartGap,
		bUseReportedStart ? TEXT("yes") : TEXT("no"), SRSlideStartPathName(StartPath),
		*FinalStart.ToCompactString(), FinalStartGap);
	Test->RecordServerSlideStart(FinalStart, RequestSeq, static_cast<uint8>(StartPath), StartGap);
	Test->SetTestServerSlideTarget(GetSlideEndTarget());
	if (FParse::Param(FCommandLine::Get(), TEXT("SRSlideStopEarly")) && GetWorld())
	{
		UStaticMesh* Cube = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
		if (Cube)
		{
			// Deliberate negative case: put a thin wall just past the end target so the
			// capsule stops 2 cm before the target and the end sweep reports a blocker.
			const FVector SlideDir = GetSlideDirection().GetSafeNormal2D();
			const FVector EndTarget = GetSlideEndTarget();
			const UCapsuleComponent* Capsule = GetCapsuleComponent();
			const float Radius = Capsule ? Capsule->GetScaledCapsuleRadius() : 45.0f;
			const float HalfHeight = Capsule ? Capsule->GetScaledCapsuleHalfHeight() : 96.0f;
			const float BlockerHalfThickness = 2.0f;
			const float EarlyStopShortCm = 2.0f;
			const FVector Centre2D = EndTarget + SlideDir * (Radius + BlockerHalfThickness - EarlyStopShortCm);
			const FVector Centre(Centre2D.X, Centre2D.Y, FinalStart.Z - HalfHeight + 100.0f);
			const FRotator Rotation(0.0f, SlideDir.Rotation().Yaw - 90.0f, 0.0f);
			FActorSpawnParameters SpawnParams;
			SpawnParams.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
			AStaticMeshActor* Blocker = GetWorld()->SpawnActor<AStaticMeshActor>(
				AStaticMeshActor::StaticClass(), FTransform(Rotation, Centre), SpawnParams);
			if (Blocker)
			{
				Blocker->SetReplicates(false);
				if (UStaticMeshComponent* BlockMesh = Blocker->GetStaticMeshComponent())
				{
					BlockMesh->SetMobility(EComponentMobility::Movable);
					BlockMesh->SetStaticMesh(Cube);
				}
				Blocker->SetActorScale3D(FVector(3.0f, 0.04f, 2.0f));
				EarlyStopBlocker = Blocker;
				UE_LOG(LogAetherwakeEmpires, Warning,
					TEXT("[NetObserve] early slide stop blocker at %s, slide target %s, planned short %.1f cm"),
					*Centre.ToCompactString(), *EndTarget.ToCompactString(), EarlyStopShortCm);
			}
		}
	}
}
