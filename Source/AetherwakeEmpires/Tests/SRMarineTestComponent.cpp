#include "Tests/SRMarineTestComponent.h"

#include "Cover/SRCoverComponent.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerController.h"
#include "Net/UnrealNetwork.h"
#include "Player/SRMarineCharacter.h"
#include "Player/SRMarineMovementComponent.h"
#include "Misc/CommandLine.h"
#include "Misc/DateTime.h"
#include "Misc/Parse.h"
#include "Tests/SRNetTestSwitch.h"
#include "Tests/SRNetTestState.h"
#include "Tests/SRTestCoverComponent.h"
#include "Weapons/SRWeaponBase.h"
#include "AetherwakeEmpires.h"

namespace
{
	/** One frame above this is an observer or client hitch, not a real start delay. */
	constexpr float StartLatencyFrameCap = 0.05f;

	ASRNetTestState* GetStateForComponent(const UActorComponent* Component)
	{
		return Component ? ASRNetTestState::GetOrSpawn(Component->GetWorld()) : nullptr;
	}
}

USRMarineTestComponent::USRMarineTestComponent()
{
	PrimaryComponentTick.bCanEverTick = true;
	PrimaryComponentTick.TickGroup = TG_PostPhysics;
	SetIsReplicatedByDefault(true);
}

void USRMarineTestComponent::BeginPlay()
{
	Super::BeginPlay();

	if (AActor* Owner = GetOwner())
	{
		if (USRCoverComponent* Cover = Owner->FindComponentByClass<USRCoverComponent>())
		{
			// The dash check runs after the cover script moves the pawn for this frame.
			AddTickPrerequisiteComponent(Cover);
		}
		if (USRMarineMovementComponent* MarineMove = Owner->FindComponentByClass<USRMarineMovementComponent>())
		{
			MarineMove->OnSlidePullback.AddUObject(this, &USRMarineTestComponent::RecordClientSlideCorrection);
			MarineMove->OnClientNetworkCorrection.AddUObject(this, &USRMarineTestComponent::RecordClientNetworkCorrection);
		}
	}
}

void USRMarineTestComponent::TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction)
{
	Super::TickComponent(DeltaTime, TickType, ThisTickFunction);

	if (!SRIsNetTestSession())
	{
		return;
	}
	TestStartLatencyTime += FMath::Min(DeltaTime, StartLatencyFrameCap);
	ASRMarineCharacter* Marine = GetMarine();
	USRCoverComponent* Cover = Marine ? Marine->GetCoverComponent() : nullptr;
	UCharacterMovementComponent* Move = Marine ? Marine->GetCharacterMovement() : nullptr;
	if (!Marine || !Cover || !Move)
	{
		return;
	}

	if (Marine->HasAuthority())
	{
		ASRWeaponBase* Weapon = Marine->GetEquippedWeapon();
		const bool bFiringNow = Weapon && Weapon->IsFiring();
		const int32 AmmoNow = Weapon ? Weapon->GetCurrentAmmo() : -1;
		if (Weapon != TestLastObservedWeapon)
		{
			TestLastObservedWeapon = Weapon;
			TestLastObservedAmmo = AmmoNow;
		}
		// A very short press can start and stop the weapon before a tick sees IsFiring(),
		// especially when delay bunches the press and release RPCs together. Ammo use
		// still shows that the server fired, so record the start and then the stop.
		const bool bAmmoUsed = Weapon && TestLastObservedAmmo >= 0 && AmmoNow >= 0
			&& AmmoNow < TestLastObservedAmmo;
		if (bAmmoUsed && !bTestWasFiring)
		{
			bTestWasFiring = true;
			RecordServerFiring(true);
		}
		if (AmmoNow >= 0)
		{
			TestLastObservedAmmo = AmmoNow;
		}
		if (!bFiringNow && bTestWasFiring)
		{
			bTestWasFiring = false;
			RecordServerFiring(false);
		}
	}

	if (bTestDelayedSprintRacePending && GetWorld()
		&& GetWorld()->GetTimeSeconds() >= TestDelayedSprintRaceTime)
	{
		bTestDelayedSprintRacePending = false;
		if (Marine->HasAuthority() && !Marine->IsLocallyControlled())
		{
							Marine->Server_SetSprinting_Implementation(false);
			Client_TestDelayedSprintRaceSeen();
			UE_LOG(LogTemp, Warning, TEXT("[NetTest] delayed server sprint update applied during slide start"));
		}
	}

	// Test only: the scripted dash can be sampled between ticks, and the copy one lag behind
	// can send corrections during it. Pause the owner movement tick and hold corrections while
	// the dash state is active, then restore normal movement when it ends.
	const bool bDashNow = Cover->GetCoverState() == ESRCoverState::CoverToCover;
	if (bDashNow == bDashTestActive)
	{
		return;
	}
	bDashTestActive = bDashNow;

	if (bDashNow)
	{
		if (Marine->HasAuthority())
		{
			Move->bIgnoreClientMovementErrorChecksAndCorrection = true;
		}
		else if (Marine->IsLocallyControlled())
		{
			Move->bClientIgnoreMovementCorrections = true;
			if (FNetworkPredictionData_Client_Character* ClientData = Move->GetPredictionData_Client_Character())
			{
				ClientData->SavedMoves.Reset();
				ClientData->PendingMove = nullptr;
				ClientData->bUpdatePosition = false;
			}
			Move->SetComponentTickEnabled(false);
		}
	}
	else
	{
		if (Marine->HasAuthority())
		{
			Move->bIgnoreClientMovementErrorChecksAndCorrection = false;
		}
		else if (Marine->IsLocallyControlled())
		{
			Move->SetComponentTickEnabled(true);
		}
	}
}

ASRMarineCharacter* USRMarineTestComponent::GetMarine() const
{
	return Cast<ASRMarineCharacter>(GetOwner());
}

void USRMarineTestComponent::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);
	DOREPLIFETIME(USRMarineTestComponent, TestCapturedSlideStart);
	DOREPLIFETIME(USRMarineTestComponent, bTestCapturedSlideStartSet);
	DOREPLIFETIME(USRMarineTestComponent, TestCapturedSlideEnd);
	DOREPLIFETIME(USRMarineTestComponent, bTestCapturedSlideEndSet);
}

bool USRMarineTestComponent::HasTestServerSlidePose() const { const ASRNetTestState* S = GetStateForComponent(this); return S && S->HasServerSlidePose(); }
bool USRMarineTestComponent::HasTestServerSlideObservedPose() const { const ASRNetTestState* S = GetStateForComponent(this); return S && S->HasServerSlideObservedPose(); }
bool USRMarineTestComponent::HasTestServerSlideMidPose() const { const ASRNetTestState* S = GetStateForComponent(this); return S && S->HasServerSlideMid(); }
bool USRMarineTestComponent::HasTestServerSlideStart() const { const ASRNetTestState* S = GetStateForComponent(this); return S && S->HasServerSlideStart(); }
bool USRMarineTestComponent::HasTestServerSlideTarget() const { const ASRNetTestState* S = GetStateForComponent(this); return S && S->HasServerSlideTarget(); }
bool USRMarineTestComponent::HasTestServerSlideStarted() const { const ASRNetTestState* S = GetStateForComponent(this); return S && S->HasServerSlideStarted(); }
uint8 USRMarineTestComponent::GetTestServerSlideStartPath() const { const ASRNetTestState* S = GetStateForComponent(this); return S ? S->GetServerSlideStartPath() : 0; }
float USRMarineTestComponent::GetTestServerSlideStartReportGapCm() const { const ASRNetTestState* S = GetStateForComponent(this); return S ? S->GetServerSlideStartReportGapCm() : -1.0f; }
bool USRMarineTestComponent::IsTestServerSlideEndBlocked() const { const ASRNetTestState* S = GetStateForComponent(this); return S && S->IsServerSlideEndBlocked(); }
float USRMarineTestComponent::GetTestServerSlideEndShortCm() const { const ASRNetTestState* S = GetStateForComponent(this); return S ? S->GetServerSlideEndShortCm() : -1.0f; }
bool USRMarineTestComponent::DidTestServerSlideReachTarget() const { const ASRNetTestState* S = GetStateForComponent(this); return S && S->DidServerSlideReachTarget(); }
bool USRMarineTestComponent::IsTestDashWatching() const { const ASRNetTestState* S = GetStateForComponent(this); return S && S->IsDashWatching(); }
FVector USRMarineTestComponent::GetTestServerSlideStart() const { const ASRNetTestState* S = GetStateForComponent(this); return S ? S->GetServerSlideStart() : FVector::ZeroVector; }
float USRMarineTestComponent::GetTestSlideStartDelayMs() const { const ASRNetTestState* S = GetStateForComponent(this); return S ? S->GetSlideStartDelayMs() : -1.0f; }
FVector USRMarineTestComponent::GetTestServerSlideMidPose() const { const ASRNetTestState* S = GetStateForComponent(this); return S ? S->GetServerSlideMid() : FVector::ZeroVector; }
float USRMarineTestComponent::GetTestServerSlideTime() const { const ASRNetTestState* S = GetStateForComponent(this); return S ? S->GetServerSlideTime() : -1.0f; }
bool USRMarineTestComponent::HasTestServerVaultPose() const { const ASRNetTestState* S = GetStateForComponent(this); return S && S->HasServerVaultPose(); }
bool USRMarineTestComponent::HasTestServerDashPose() const { const ASRNetTestState* S = GetStateForComponent(this); return S && S->HasServerDashPose(); }
FVector USRMarineTestComponent::GetTestServerSlideEnd() const { const ASRNetTestState* S = GetStateForComponent(this); return S ? S->GetServerSlideEnd() : FVector::ZeroVector; }
FVector USRMarineTestComponent::GetTestServerSlideObservedEnd() const { const ASRNetTestState* S = GetStateForComponent(this); return S ? S->GetServerSlideObservedEnd() : FVector::ZeroVector; }
FVector USRMarineTestComponent::GetTestServerSlideTarget() const { const ASRNetTestState* S = GetStateForComponent(this); return S ? S->GetServerSlideTarget() : FVector::ZeroVector; }
FVector USRMarineTestComponent::GetTestServerVaultLanding() const { const ASRNetTestState* S = GetStateForComponent(this); return S ? S->GetServerVaultLanding() : FVector::ZeroVector; }
FVector USRMarineTestComponent::GetTestServerDashLanding() const { const ASRNetTestState* S = GetStateForComponent(this); return S ? S->GetServerDashLanding() : FVector::ZeroVector; }

void USRMarineTestComponent::ClearLocalSlideEnd()
{
	TestLocalSlideEnd = FVector::ZeroVector;
	bTestLocalSlideEndSet = false;
	TestLocalSlideObservedEnd = FVector::ZeroVector;
	bTestLocalSlideObservedEndSet = false;
}

void USRMarineTestComponent::CaptureTestSlideStart(const FVector& Position)
{
	if (!SRIsNetTestSession())
	{
		return;
	}
	TestCapturedSlideStart = Position;
	bTestCapturedSlideStartSet = true;
	TestCapturedSlideEnd = FVector::ZeroVector;
	bTestCapturedSlideEndSet = false;
}

void USRMarineTestComponent::CaptureTestSlideEnd(const FVector& Position)
{
	if (!SRIsNetTestSession())
	{
		return;
	}
	TestCapturedSlideEnd = Position;
	bTestCapturedSlideEndSet = true;
}

void USRMarineTestComponent::RecordLocalSlideStart()
{
	ASRMarineCharacter* Marine = GetMarine();
	if (!SRIsNetTestSession() || !Marine || Marine->HasAuthority() || !Marine->IsLocallyControlled())
	{
		return;
	}
	LocalSlideStartTimestamp = Marine->GetWorld() ? Marine->GetWorld()->GetTimeSeconds() : -1.0;
	LocalSlideEndTimestamp = -1.0;
	LocalSlideStartLatencyTime = TestStartLatencyTime;
}

void USRMarineTestComponent::RecordTestLocalVaultStart()
{
	ASRMarineCharacter* Marine = GetMarine();
	if (!SRIsNetTestSession() || !Marine || Marine->HasAuthority() || !Marine->IsLocallyControlled())
	{
		return;
	}
	LocalVaultStartLatencyTime = TestStartLatencyTime;
}

void USRMarineTestComponent::RecordTestLocalDashStart()
{
	ASRMarineCharacter* Marine = GetMarine();
	if (!SRIsNetTestSession() || !Marine || Marine->HasAuthority() || !Marine->IsLocallyControlled())
	{
		return;
	}
	LocalDashStartLatencyTime = TestStartLatencyTime;
}

void USRMarineTestComponent::RecordServerSlideStartTime()
{
	ASRMarineCharacter* Marine = GetMarine();
	if (!SRIsNetTestSession() || !Marine || !Marine->HasAuthority() || Marine->IsLocallyControlled())
	{
		return;
	}
	ServerSlideStartTimestamp = Marine->GetWorld() ? Marine->GetWorld()->GetTimeSeconds() : -1.0;
	ServerSlideEndTimestamp = -1.0;
}

float USRMarineTestComponent::GetTestLocalSlideTime() const
{
	return LocalSlideStartTimestamp >= 0.0 && LocalSlideEndTimestamp >= 0.0
		? static_cast<float>(LocalSlideEndTimestamp - LocalSlideStartTimestamp) : -1.0f;
}

void USRMarineTestComponent::ClearClientSlideCorrections()
{
	ClientSlideCorrectionsApplied = 0;
	ClientSlideMaxPullback = 0.0f;
}

void USRMarineTestComponent::RecordClientSlideCorrection(float PullbackCm)
{
	++ClientSlideCorrectionsApplied;
	ClientSlideMaxPullback = FMath::Max(ClientSlideMaxPullback, PullbackCm);
}

void USRMarineTestComponent::RecordClientNetworkCorrection(float TimeStamp, FVector NewLocation,
	bool bIgnoreHeld, bool bCoverExitHoldActive)
{
	if (!SRIsNetTestSession())
	{
		return;
	}
	ASRMarineCharacter* Marine = GetMarine();
	if (!Marine || Marine->HasAuthority() || !Marine->IsLocallyControlled() || !Marine->IsSliding())
	{
		return;
	}
	++ClientNetworkSlideCorrections;
	UCharacterMovementComponent* Move = Marine->GetCharacterMovement();
	const FNetworkPredictionData_Client_Character* ClientData = Move
		? Move->GetPredictionData_Client_Character() : nullptr;
	const float CurrentClientTime = ClientData ? ClientData->CurrentTimeStamp : 0.0f;
	const float CorrectionAge = CurrentClientTime - TimeStamp;
	const bool bStaleCorrection = CorrectionAge >= 0.5f;
	if (bStaleCorrection)
	{
		bTestClientNetworkCorrectionStaleSeen = true;
		bTestClientNetworkCorrectionIgnoreHeld = bIgnoreHeld;
		bTestClientNetworkCorrectionHoldActive = bCoverExitHoldActive;
		const float Now = GetWorld() ? GetWorld()->GetTimeSeconds() : 0.0f;
		TestClientNetworkCorrectionSlideTime = LocalSlideStartTimestamp >= 0.0
			? Now - static_cast<float>(LocalSlideStartTimestamp) : -1.0f;
		const FVector Direction = Marine->GetSlideDirection().GetSafeNormal2D();
		TestClientNetworkCorrectionRequestedPullbackCm = -FVector::DotProduct(NewLocation - Marine->GetActorLocation(), Direction);
	}
	UE_LOG(LogAetherwakeEmpires, Warning,
		TEXT("[NetObserve] real network movement correction arrived during the slide: timestamp %.3f (client now %.3f, age %.3f s, stale %s), requested pull-back %.1f cm, ignore held %s, cover-exit hold %s, arrived %.3f s into the slide"),
		TimeStamp, CurrentClientTime, CorrectionAge, bStaleCorrection ? TEXT("yes") : TEXT("no"),
		-FVector::DotProduct(NewLocation - Marine->GetActorLocation(), Marine->GetSlideDirection().GetSafeNormal2D()),
		bIgnoreHeld ? TEXT("yes") : TEXT("no"), bCoverExitHoldActive ? TEXT("yes") : TEXT("no"),
		LocalSlideStartTimestamp >= 0.0 && GetWorld()
			? GetWorld()->GetTimeSeconds() - static_cast<float>(LocalSlideStartTimestamp) : -1.0f);
}

void USRMarineTestComponent::SetTestServerSlideTarget(const FVector& Position)
{
	if (ASRNetTestState* State = GetStateForComponent(this))
	{
		State->SetServerSlideTarget(Position);
	}
}

void USRMarineTestComponent::RecordSlideEnd(const FVector& ObservedPosition)
{
	if (!SRIsNetTestSession())
	{
		return;
	}
	ASRMarineCharacter* Marine = GetMarine();
	if (!Marine)
	{
		return;
	}
	const FVector Position = Marine->GetActorLocation();
	ASRNetTestState* State = GetStateForComponent(this);
	if (Marine->HasAuthority() && !Marine->IsLocallyControlled())
	{
		// Record the server copy's own end pose and exact end timestamp before any later
		// client move can run.
		ServerSlideEndTimestamp = Marine->GetWorld() ? Marine->GetWorld()->GetTimeSeconds() : -1.0;
		if (State)
		{
			State->SetServerSlideEnd(Position);
			if (ServerSlideStartTimestamp >= 0.0 && ServerSlideEndTimestamp >= 0.0)
			{
				State->SetServerSlideTime(static_cast<float>(ServerSlideEndTimestamp - ServerSlideStartTimestamp));
			}
		}
		FVector Observed = ObservedPosition;
		// Focused negative case: make the server copy's observed end differ from the owner's
		// before the final sweep brings both copies to the shared target.
		int32 EndDriftCm = 0;
		if (FParse::Value(FCommandLine::Get(), TEXT("SRSlideEndDriftCm="), EndDriftCm) && EndDriftCm > 0)
		{
			const FVector Dir = Marine->GetSlideDirection().GetSafeNormal2D();
			Observed += FVector(-Dir.Y, Dir.X, 0.0f) * static_cast<float>(EndDriftCm);
		}
		if (State)
		{
			State->SetServerSlideObservedEnd(Observed);
		}
	}
	else if (!Marine->HasAuthority() && Marine->IsLocallyControlled())
	{
		// Record the owner's own end pose and exact end timestamp before post-slide movement
		// can change it.
		LocalSlideEndTimestamp = Marine->GetWorld() ? Marine->GetWorld()->GetTimeSeconds() : -1.0;
		TestLocalSlideEnd = Position;
		bTestLocalSlideEndSet = true;
		TestLocalSlideObservedEnd = ObservedPosition;
		bTestLocalSlideObservedEndSet = true;
	}
}

void USRMarineTestComponent::SetTestServerSlideMid(const FVector& Position)
{
	if (ASRNetTestState* State = GetStateForComponent(this))
	{
		State->SetServerSlideMid(Position);
	}
}

void USRMarineTestComponent::SetTestServerVaultLanding(const FVector& Position)
{
	if (ASRNetTestState* State = GetStateForComponent(this))
	{
		State->SetServerVaultLanding(Position);
	}
}

void USRMarineTestComponent::SetTestServerDashLanding(const FVector& Position)
{
	if (ASRNetTestState* State = GetStateForComponent(this))
	{
		State->SetServerDashLanding(Position);
	}
}

void USRMarineTestComponent::SetTestDashWatching(bool bNew)
{
	if (ASRNetTestState* State = GetStateForComponent(this))
	{
		State->SetDashWatching(bNew);
	}
}

void USRMarineTestComponent::SetTestServerSlideSweepGuard(const FVector& OwnStart, const FVector& BlockerCentre, bool bBlockerSpawned, bool bOwnStartClear)
{
	if (!SRIsNetTestSession())
	{
		return;
	}
	TestServerSlideOwnStart = OwnStart;
	TestServerSlideBlockerCentre = BlockerCentre;
	bTestServerSlideBlockerSpawned = bBlockerSpawned;
	bTestServerSlideOwnStartClear = bOwnStartClear;
	bTestServerSlideSweepGuardSet = true;
}

void USRMarineTestComponent::SetTestServerSlideStart(const FVector& Position, float DelayMs, uint8 StartPath, float ReportedGapCm)
{
	if (ASRNetTestState* State = GetStateForComponent(this))
	{
		State->SetServerSlideStart(Position, DelayMs, StartPath, ReportedGapCm);
	}
}

void USRMarineTestComponent::RecordServerSlideStart(const FVector& Position, int32 RequestSeq, uint8 StartPath, float ReportedGapCm)
{
	ASRMarineCharacter* Marine = GetMarine();
	if (!SRIsNetTestSession() || !Marine || !Marine->HasAuthority() || Marine->IsLocallyControlled())
	{
		return;
	}
	int64 SentUtcTicks = 0;
	if (int64* Found = SlideStartSentUtcTicksBySeq.Find(RequestSeq))
	{
		SentUtcTicks = *Found;
		SlideStartSentUtcTicksBySeq.Remove(RequestSeq);
	}
	const int64 NowUtcTicks = FDateTime::UtcNow().GetTicks();
	const float DelayMs = SentUtcTicks > 0
		? FMath::Max(0.0f, static_cast<float>(NowUtcTicks - SentUtcTicks) / ETimespan::TicksPerMillisecond)
		: -1.0f;
	SetTestServerSlideStart(Position, DelayMs, StartPath, ReportedGapCm);
}

void USRMarineTestComponent::ReportSlideStartRequestSent(int32 RequestSeq)
{
	ASRMarineCharacter* Marine = GetMarine();
	if (!SRIsNetTestSession() || !Marine || Marine->HasAuthority() || !Marine->IsLocallyControlled())
	{
		return;
	}
	Server_TestSlideStartRequestSent(RequestSeq, FDateTime::UtcNow().GetTicks());
}

void USRMarineTestComponent::Server_TestSlideStartRequestSent_Implementation(int32 RequestSeq, int64 SentUtcTicks)
{
	if (!SRIsNetTestSession())
	{
		return;
	}
	SlideStartSentUtcTicksBySeq.Add(RequestSeq, SentUtcTicks);
}

void USRMarineTestComponent::RecordServerSlideEnd(bool bBlockedByWall, float ShortCm, bool bReachedTarget)
{
	ASRMarineCharacter* Marine = GetMarine();
	if (!SRIsNetTestSession() || !Marine || !Marine->HasAuthority() || Marine->IsLocallyControlled())
	{
		return;
	}
	if (ASRNetTestState* State = GetStateForComponent(this))
	{
		State->SetServerSlideEndDiagnostics(bBlockedByWall, ShortCm, bReachedTarget);
	}
}

void USRMarineTestComponent::RecordServerFiring(bool bNewFiring)
{
	if (!SRIsNetTestSession())
	{
		return;
	}
	if (bNewFiring)
	{
		bTestFiringStopped = false;
		++TestFireStartCount;
	}
	else
	{
		bTestFiringStopped = true;
	}
}

void USRMarineTestComponent::ResetTestFiringState()
{
	bTestFiringStopped = false;
	bTestWasFiring = false;
	TestLastObservedWeapon = nullptr;
	TestLastObservedAmmo = -1;
	TestFireStartCount = 0;
	TestClientPressAims.Reset();
	TestClientAmmoBefore = -1;
	TestClientAmmoAfter = -1;
	bTestClientKillSeenReported = false;
	TestClientKillSeenHealth = -1.0f;
	bTestClientFirstRespawnSeenReported = false;
	bTestClientMissChecksDone = false;
	bTestClientRifleDone = false;
	bTestClientRifleRepressed = false;
	bTestSingleShotAmmoSeen = false;
}

void USRMarineTestComponent::ResetTestClientRifleAmmo()
{
	TestClientRifleAmmoBefore = -1;
	TestClientRifleAmmoAfter = -1;
}

bool USRMarineTestComponent::UseReportedSlideStart(const FVector& StartLocation, const FVector& ServerStart) const
{
	// Focused negative case: force the old server start path that keeps the server's own
	// late position instead of using the owner's reported slide start.
	if (FParse::Param(FCommandLine::Get(), TEXT("SROldSlideStart")))
	{
		return false;
	}
	if (!SRIsNetTestSession() || StartLocation.ContainsNaN())
	{
		return false;
	}
	const FVector ReportedStart(StartLocation.X, StartLocation.Y, ServerStart.Z);
	// Focused negative case: restore the old 200 cm start-gap limit for one check.
	const float MaxStartGapCm = FParse::Param(FCommandLine::Get(), TEXT("SROldSlideStartLimit"))
		? 200.0f : 1200.0f;
	return FMath::Abs(StartLocation.Z - ServerStart.Z) <= 100.0f
		&& FVector::Dist2D(ReportedStart, ServerStart) <= MaxStartGapCm;
}

void USRMarineTestComponent::ResetTestDashPlacement()
{
	TestDashLastPlacementAttempt = 0;
	bTestClientDashPlacementAcked = false;
	bTestClientDashSpotReady = false;
	bTestClientMissedFirstPlacement = false;
}

void USRMarineTestComponent::Client_TestDashPlacement_Implementation(FVector Location, float YawDegrees, int32 Attempt)
{
	if (!SRIsNetTestSession())
	{
		return;
	}
	ASRMarineCharacter* Marine = GetMarine();
	if (!Marine || Marine->HasAuthority() || !Marine->IsLocallyControlled())
	{
		return;
	}
	// A delayed test placement must not teleport the pawn out of cover or out of a dash.
	const USRCoverComponent* Cover = Marine->GetCoverComponent();
	if (Cover && Cover->GetCoverState() != ESRCoverState::None)
	{
		return;
	}
	TestDashLastPlacementAttempt = Attempt;
	TestLocalDashPlacementTime = Marine->GetWorld() ? Marine->GetWorld()->GetTimeSeconds() : -1.0f;
	const bool bLanded = Marine->TeleportTo(Location, FRotator(0.0f, YawDegrees, 0.0f));
	if (AController* PlacementController = Marine->GetController())
	{
		PlacementController->SetControlRotation(FRotator(0.0f, YawDegrees, 0.0f));
	}
	if (UCharacterMovementComponent* PlacementMove = Marine->GetCharacterMovement())
	{
		// The host stops retrying once this copy acknowledges. Clear any leftover speed so
		// the copy stays on the stand spot while the host watches for cover entry.
		PlacementMove->StopMovementImmediately();
		if (PlacementMove->MovementMode == MOVE_None)
		{
			PlacementMove->SetMovementMode(MOVE_Walking);
		}
	}
	if (bLanded)
	{
		Server_TestDashPlacementAck(Attempt, Marine->GetActorLocation());
	}
}

void USRMarineTestComponent::Server_TestDashPlacementAck_Implementation(int32, FVector)
{
	if (!SRIsNetTestSession())
	{
		return;
	}
	bTestClientDashPlacementAcked = true;
}

void USRMarineTestComponent::Server_TestDashReady_Implementation(int32 Attempt)
{
	if (!SRIsNetTestSession())
	{
		return;
	}
	bTestClientDashSpotReady = true;
	bTestClientMissedFirstPlacement = Attempt > 1;
}

void USRMarineTestComponent::Server_TestDashStop_Implementation(FVector StopPoint)
{
	if (!SRIsNetTestSession())
	{
		return;
	}
	TestClientDashStop = StopPoint;
	ASRMarineCharacter* Marine = GetMarine();
	USRTestCoverComponent* Cover = Marine ? Cast<USRTestCoverComponent>(Marine->GetCoverComponent()) : nullptr;
	if (!Marine || !Cover)
	{
		return;
	}
	// Test only: the owner hit a blocker this server copy cannot see. End this copy's dash
	// on the owner's stop point through the test cover component.
	if (Cover->GetCoverState() == ESRCoverState::CoverToCover && Cover->IsAuthoritativeForTest())
	{
		Cover->StopDashAt(StopPoint);
		if (UCharacterMovementComponent* Move = Marine->GetCharacterMovement())
		{
			if (Move->MovementMode == MOVE_None)
			{
				Move->SetMovementMode(MOVE_Walking);
			}
		}
	}
}

void USRMarineTestComponent::Server_TestClientPressAim_Implementation(int32 ShotIndex, float Pitch, float Yaw)
{
	if (!SRIsNetTestSession())
	{
		return;
	}
	TestClientPressAims.Add(FMath::Max(ShotIndex, 1), FVector2D(Pitch, Yaw));
}

void USRMarineTestComponent::Server_TestClientRifleAmmo_Implementation(int32 Before, int32 After)
{
	if (!SRIsNetTestSession())
	{
		return;
	}
	TestClientRifleAmmoBefore = Before;
	TestClientRifleAmmoAfter = After;
}

void USRMarineTestComponent::Server_TestClientAmmo_Implementation(int32 Before, int32 After)
{
	if (!SRIsNetTestSession())
	{
		return;
	}
	TestClientAmmoBefore = Before;
	TestClientAmmoAfter = After;
	Client_TestSingleShotAmmoSeen();
}

void USRMarineTestComponent::Client_TestSingleShotAmmoSeen_Implementation()
{
	if (!SRIsNetTestSession())
	{
		return;
	}
	bTestSingleShotAmmoSeen = true;
}

bool USRMarineTestComponent::HoldEnterCoverResultForStaleTest(const FVector& Approach)
{
	if (!SRIsNetTestSession() || bTestEnterCoverHoldUsed
		|| (!FParse::Param(FCommandLine::Get(), TEXT("SRStaleSnap"))
			&& !FParse::Param(FCommandLine::Get(), TEXT("SRSnapSlideRace"))))
	{
		return false;
	}
	ASRMarineCharacter* Marine = GetMarine();
	if (!Marine || !Marine->HasAuthority() || Marine->IsLocallyControlled())
	{
		return false;
	}
	bTestEnterCoverHoldUsed = true;
	bTestHeldEnterCoverResult = true;
	HeldEnterCoverApproach = Approach;
	return true;
}

void USRMarineTestComponent::ReleaseHeldEnterCoverResult()
{
	if (!SRIsNetTestSession())
	{
		return;
	}
	Server_TestReleaseHeldEnterCover();
}

void USRMarineTestComponent::Server_TestReleaseHeldEnterCover_Implementation()
{
	if (!SRIsNetTestSession() || !bTestHeldEnterCoverResult)
	{
		return;
	}
	bTestHeldEnterCoverResult = false;
	if (ASRMarineCharacter* Marine = GetMarine())
	{
		Marine->Server_EnterCover_Implementation(HeldEnterCoverApproach);
	}
}

void USRMarineTestComponent::ScheduleDelayedSprintRaceUpdate()
{
	if (!SRIsNetTestSession() || !FParse::Param(FCommandLine::Get(), TEXT("SRSnapSlideRace")))
	{
		return;
	}
	Server_TestScheduleDelayedSprintRace(0.05f);
}

void USRMarineTestComponent::Server_TestScheduleDelayedSprintRace_Implementation(float DelaySeconds)
{
	if (!SRIsNetTestSession() || !FParse::Param(FCommandLine::Get(), TEXT("SRSnapSlideRace")))
	{
		return;
	}
	if (const UWorld* World = GetWorld())
	{
		TestDelayedSprintRaceTime = World->GetTimeSeconds() + FMath::Max(0.0f, DelaySeconds);
		bTestDelayedSprintRacePending = true;
	}
}

void USRMarineTestComponent::Client_TestDelayedSprintRaceSeen_Implementation()
{
	if (!SRIsNetTestSession())
	{
		return;
	}
	bTestDelayedSprintRaceSeen = true;
}

void USRMarineTestComponent::Server_TestClientKillSeen_Implementation(float InHealthAtDeath)
{
	if (!SRIsNetTestSession())
	{
		return;
	}
	bTestClientKillSeenReported = true;
	TestClientKillSeenHealth = InHealthAtDeath;
}

void USRMarineTestComponent::Server_TestClientFirstRespawnSeen_Implementation()
{
	if (!SRIsNetTestSession())
	{
		return;
	}
	bTestClientFirstRespawnSeenReported = true;
}

void USRMarineTestComponent::Server_TestClientMissChecksDone_Implementation()
{
	if (!SRIsNetTestSession())
	{
		return;
	}
	bTestClientMissChecksDone = true;
}

void USRMarineTestComponent::Server_TestClientRifleDone_Implementation()
{
	if (!SRIsNetTestSession())
	{
		return;
	}
	bTestClientRifleDone = true;
}

void USRMarineTestComponent::Server_TestClientRifleRepressed_Implementation()
{
	if (!SRIsNetTestSession())
	{
		return;
	}
	bTestClientRifleRepressed = true;
}
