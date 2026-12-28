#include "Tests/SRNetCoverObserver.h"
#include "Tests/SRMarineTestComponent.h"
#include "Tests/SRNetTestSwitch.h"
#include "Tests/SRTestCoverComponent.h"

#include "Tests/SRTestInput.h"

#include "Camera/CameraActor.h"
#include "Camera/CameraComponent.h"
#include "Cover/SRCoverActor.h"
#include "Cover/SRCoverComponent.h"
#include "Cover/SRCoverTypes.h"
#include "Components/CapsuleComponent.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "UnrealClient.h"
#include "Engine/World.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "Components/StaticMeshComponent.h"
#include "Game/SRShootTarget.h"
#include "EngineUtils.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerState.h"
#include "HAL/PlatformMisc.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Kismet/GameplayStatics.h"
#include "Kismet/KismetSystemLibrary.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Player/SRMarineCharacter.h"
#include "SRTunables.h"
#include "AetherwakeEmpires.h"
#include "Weapons/SRWeaponBase.h"

namespace
{
	USRMarineTestComponent* SRCoverObserverMarineTest(const ASRMarineCharacter* Marine)
	{
		return Marine ? Marine->FindComponentByClass<USRMarineTestComponent>() : nullptr;
	}

	const USRTestCoverComponent* SRTestCover(const USRCoverComponent* Cover)
	{
		return Cast<USRTestCoverComponent>(Cover);
	}

	bool SRIsCoverConfirmed(const USRCoverComponent* Cover)
	{
		const USRTestCoverComponent* TestCover = SRTestCover(Cover);
		return TestCover && TestCover->IsCoverConfirmedForTest();
	}

	bool SRIsAwaitingCoverConfirmation(const USRCoverComponent* Cover)
	{
		const USRTestCoverComponent* TestCover = SRTestCover(Cover);
		return TestCover && TestCover->IsAwaitingCoverConfirmationForTest();
	}

	FVector SRGetDashBlockStop(const USRCoverComponent* Cover)
	{
		const USRTestCoverComponent* TestCover = SRTestCover(Cover);
		return TestCover ? TestCover->GetDashBlockStopForTest() : FVector::ZeroVector;
	}

	const TCHAR* DashCoverLabel = TEXT("C2C_G");
	const TCHAR* FirstCoverLabel = TEXT("Low_A");
	const TCHAR* VaultCoverLabel = TEXT("Vault_C");

	/** Room walls sit at 2000 cm; allow 100 cm past them before a position counts as off-map. */
	constexpr float MapHalfExtent = 2100.0f;
	constexpr float MapMinZ = -200.0f;
	constexpr float MapMaxZ = 1000.0f;

	/**
	 * The vault rises outside the cover, crosses about 170 cm above it, then drops outside
	 * the far face, all in about 0.57 s. Measured normal-run steps are about 10 cm on the
	 * other player's copy and 22 cm on the owner's path, so a step above 100 cm is a
	 * teleport, not movement. The limit scales with the sample gap at the path speed
	 * (about 715 cm/s), with the 100 cm floor kept for normal frames.
	 */
	constexpr float VaultStepLimit = 100.0f;
	constexpr float VaultStepCmPerSecond = 720.0f;

	float VaultStepLimitForGap(float SampleGap)
	{
		return FMath::Max(VaultStepLimit, VaultStepCmPerSecond * SampleGap);
	}

	/**
	 * The dash moves about 4 cm per frame, so a travel step above 60 cm is a teleport or a
	 * correction, not movement. The limit leaves room for a frame of up to 0.25 s.
	 */
	constexpr float DashTravelStepLimit = 60.0f;
	constexpr float DashTravelStepCmPerSecond = 1200.0f;

	float DashTravelLimitForGap(float SampleGap)
	{
		return FMath::Max(DashTravelStepLimit, DashTravelStepCmPerSecond * SampleGap);
	}

	/**
	 * The dash ends with a snap onto the slot. The move stops within 120 cm of the slot, so
	 * the snap is at most about 124 cm. A step above 150 cm is a wrong or a double snap.
	 */
	constexpr float DashSnapStepLimit = 150.0f;

	/** Timing limits for the client's own cover exit and slide input, in seconds. */
	constexpr float StartLatencyLimit = 0.1f;
	constexpr float SpaceHoldSeconds = 0.05f;
	constexpr float CoverExitTimeoutSeconds = 2.5f;
	constexpr float SlideApproachTimeoutSeconds = 2.5f;
	constexpr float SlideStartTimeoutSeconds = 2.0f;
	constexpr float SlideKeyDownDelaySeconds = 0.03f;
	constexpr float SlideKeyUpHoldSeconds = 0.10f;
	/** Smallest ground speed that still gives StartSlide a real direction. */
	constexpr float SlideDirectionMinSpeed = 1.0f;

	/** Vault animation check: the 0.80 s vault clip must run through the arc and stop with it. */
	constexpr float VaultAnimationArcSeconds = 0.8f;
	constexpr float VaultAnimationStopToleranceSeconds = 0.15f;
}

bool ASRNetCoverObserver::IsLocalSlideReady(const ASRMarineCharacter* Local) const
{
	if (!Local)
	{
		return false;
	}
	const UCharacterMovementComponent* Move = Local->GetCharacterMovement();
	if (!Move || !Move->IsMovingOnGround())
	{
		return false;
	}
	const float SpeedSq = Local->GetVelocity().SizeSquared2D();
	// Match Input_Evade's fast check, with a small floor so StartSlide gets a direction.
	const bool bFast = Local->IsSprinting()
		|| SpeedSq > FMath::Square(USRTunables::Get().WalkSpeed * 0.9f);
	return bFast && SpeedSq > FMath::Square(SlideDirectionMinSpeed);
}

void ASRNetCoverObserver::FailLocalSlide(ASRMarineCharacter* Local, const TCHAR* Reason)
{
	UCharacterMovementComponent* Move = Local ? Local->GetCharacterMovement() : nullptr;
	const USRCoverComponent* Cover = Local ? Local->GetCoverComponent() : nullptr;
	const float FailNow = Local && Local->GetWorld() ? Local->GetWorld()->GetTimeSeconds() : 0.0f;
	OwnSlideFailureDetail = FString::Printf(
		TEXT("%s: speed %.1f cm/s, ground %s, sprinting %s, sliding %s, in cover %s, cover state %d, retry key up %s, next evade in %.3f s"),
		Reason, Local ? Local->GetVelocity().Size2D() : 0.0f,
		Move && Move->IsMovingOnGround() ? TEXT("yes") : TEXT("no"),
		Local && Local->IsSprinting() ? TEXT("yes") : TEXT("no"),
		Local && Local->IsSliding() ? TEXT("yes") : TEXT("no"),
		Local && Local->IsInCover() ? TEXT("yes") : TEXT("no"),
		Cover ? static_cast<int32>(Cover->GetCoverState()) : -1,
		bSlideRetryKeyUp ? TEXT("yes") : TEXT("no"),
		Local ? Local->GetEvadeCooldownEndTime() - FailNow : 0.0f);
	UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[NetObserve] client missed its slide: %s"), *OwnSlideFailureDetail);
	OwnSlideDistance = FVector::Dist2D(OwnSlideStart, Local ? Local->GetActorLocation() : FVector::ZeroVector);
	SetLocalKey(EKeys::LeftControl, false);
	SetLocalKey(EKeys::W, false);
	SetLocalKey(EKeys::LeftShift, false);
	SetLocalKey(EKeys::SpaceBar, false);
	SpaceKeyUpTime = -1.0f;
	bPostSlideWalkActive = false;
	ClientMoveTime = Elapsed;
	ClientMovePhase = 4;
}

ASRNetCoverObserver::ASRNetCoverObserver()
{
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.TickInterval = 0.0f;
}

void ASRNetCoverObserver::BeginPlay()
{
	Super::BeginPlay();
	bRemoteVaultCapture = FParse::Param(FCommandLine::Get(), TEXT("SRNetCoverCapture"));
	bSnapSlideRaceMode = FParse::Param(FCommandLine::Get(), TEXT("SRSnapSlideRace"));
	bStaleSnapMode = bSnapSlideRaceMode || FParse::Param(FCommandLine::Get(), TEXT("SRStaleSnap"));
	bStaleExitCorrectionMode = FParse::Param(FCommandLine::Get(), TEXT("SRStaleExitCorrection"));
	bStaleExitCorrectionNetMode = FParse::Param(FCommandLine::Get(), TEXT("SRStaleExitCorrectionNet"));
	bTallCoverMode = FParse::Param(FCommandLine::Get(), TEXT("SRTallCover"));
	bWallSnapMode = FParse::Param(FCommandLine::Get(), TEXT("SRWallSnap"));
	FParse::Value(FCommandLine::Get(), TEXT("SRStartStall="), ObserverStartStallMs);
	FParse::Value(FCommandLine::Get(), TEXT("SRStartDelay="), ObserverStartDelayMs);
	UE_LOG(LogAetherwakeEmpires, Warning, TEXT("SR cover replication observer started on this client (start stall %d ms, start delay %d ms)."),
		ObserverStartStallMs, ObserverStartDelayMs);
}

void ASRNetCoverObserver::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	// The server may close the connection before the observer is done. Keep the evidence.
	if (!bFinished)
	{
		bFinished = true;
		Check(false, TEXT("client finished before the sequence ended"),
			FString::Printf(TEXT("server closed the connection after %.1f s; covers seen: %s"),
				Elapsed, SeenCovers.Num() > 0 ? *FString::Join(SeenCovers, TEXT(" -> ")) : TEXT("none")));
		WriteReport();
	}

	Super::EndPlay(EndPlayReason);
}

ASRMarineCharacter* ASRNetCoverObserver::FindLocalMarine() const
{
	UWorld* World = GetWorld();
	if (!World)
	{
		return nullptr;
	}

	for (TActorIterator<ASRMarineCharacter> It(World); It; ++It)
	{
		if (It->IsLocallyControlled())
		{
			return *It;
		}
	}
	return nullptr;
}

ASRCoverActor* ASRNetCoverObserver::FindCoverByLabel(const FString& Fragment) const
{
	UWorld* World = GetWorld();
	if (!World)
	{
		return nullptr;
	}

	for (TActorIterator<ASRCoverActor> It(World); It; ++It)
	{
		if (It->GetActorNameOrLabel().Contains(Fragment))
		{
			return *It;
		}
	}
	return nullptr;
}

ASRCoverActor* ASRNetCoverObserver::ResolveVaultCover() const
{
	const ASRMarineCharacter* Local = FindLocalMarine();
	const float Limit = Local ? Local->GetVaultHeightLimit() : 130.0f;
	ASRCoverActor* Preferred = FindCoverByLabel(VaultCoverLabel);
	if (Preferred && FSRCoverMath::IsVaultable(Preferred->CoverHeight, Limit))
	{
		return Preferred;
	}
	ASRCoverActor* Fallback = FindCoverByLabel(TEXT("Low_A"));
	if (Fallback && FSRCoverMath::IsVaultable(Fallback->CoverHeight, Limit))
	{
		return Fallback;
	}
	return Preferred ? Preferred : Fallback;
}

void ASRNetCoverObserver::SetLocalKey(const FKey& Key, bool bDown)
{
	ASRMarineCharacter* Local = FindLocalMarine();
	SRTestInput::SendKey(Local ? Cast<APlayerController>(Local->GetController()) : nullptr, Key, bDown);
	if (Key == EKeys::LeftMouseButton)
	{
		bOwnFireKeyDown = bDown;
	}
}

void ASRNetCoverObserver::PressStartKey(const FKey& Key)
{
	const bool bStall = ObserverStartStallMs > 0;
	const bool bDelay = ObserverStartDelayMs > 0;
	if (!bStall && !bDelay)
	{
		SetLocalKey(Key, true);
		if (Key == EKeys::SpaceBar)
		{
			SpaceKeyUpTime = Elapsed + 0.05f;
		}
		return;
	}
	bStartKeyPending = true;
	PendingStartKey = Key;
	PendingStartQueueElapsed = Elapsed;
	++StartHookCount;
	if (Key == EKeys::SpaceBar)
	{
		SpaceKeyUpTime = -1.0f;
	}
	if (bStall)
	{
		PendingStartTicksLeft = 2;
		UE_LOG(LogAetherwakeEmpires, Warning,
			TEXT("[NetObserve] start hook: observer stall %d ms across %s press"),
			ObserverStartStallMs, *Key.ToString());
		FPlatformProcess::Sleep(ObserverStartStallMs / 1000.0f);
	}
	else
	{
		UE_LOG(LogAetherwakeEmpires, Warning,
			TEXT("[NetObserve] start hook: real start delay %d ms before %s press"),
			ObserverStartDelayMs, *Key.ToString());
	}
}

bool ASRNetCoverObserver::ApplyStaleNoneCoverState(USRCoverComponent* Cover)
{
	USRTestCoverComponent* TestCover = Cast<USRTestCoverComponent>(Cover);
	if (!TestCover || !Cover->GetOwner() || Cover->GetOwner()->HasAuthority()
		|| !TestCover->IsOwnerLocallyControlledForTest() || !TestCover->IsAwaitingCoverConfirmationForTest())
	{
		return false;
	}
	// Simulate a replicated cover state from before the server accepted the snap.
	TestCover->InjectStaleCoverState();
	return true;
}

bool ASRNetCoverObserver::InjectStaleCoverExitCorrection(ASRMarineCharacter* Local)
{
	USRCoverComponent* Cover = Local ? Local->GetCoverComponent() : nullptr;
	UCharacterMovementComponent* Move = Local ? Local->GetCharacterMovement() : nullptr;
	FNetworkPredictionData_Client_Character* ClientData = Move ? Move->GetPredictionData_Client_Character() : nullptr;
	if (!Local || !Cover || !Move || !ClientData || !Local->IsSliding()
		|| ClientData->SavedMoves.Num() == 0 || !ClientData->SavedMoves.Last().IsValid())
	{
		return false;
	}

	const FVector Before = Local->GetActorLocation();
	const FVector Direction = Local->GetSlideDirection().GetSafeNormal2D();
	const float TimeStamp = ClientData->SavedMoves.Last()->TimeStamp;

	// A replicated None from before the cover exit reaches this client while its slide runs.
	if (USRTestCoverComponent* TestCover = Cast<USRTestCoverComponent>(Cover))
	{
		TestCover->InjectStaleCoverState();
	}
	bStaleExitCoverNoneApplied = true;
	bStaleExitIgnoreHeld = Move->bClientIgnoreMovementCorrections;

	// A server correction from before the cover exit arrives right after it and pulls the
	// owner 72 cm back along the slide direction.
	const FVector StaleLocation = Before - Direction * 72.0f;
	FMovementBaseInterfaceData EmptyBase(nullptr);
	Move->ClientAdjustPosition_Implementation(TimeStamp, StaleLocation, FVector::ZeroVector, &EmptyBase,
		NAME_None, false, false, static_cast<uint8>(Move->MovementMode), TOptional<FRotator>());
	bStaleExitMoveBackCm = -FVector::DotProduct(Local->GetActorLocation() - Before, Direction);
	bStaleExitInjected = true;
	return true;
}

bool ASRNetCoverObserver::InjectStaleExitCoverNone(ASRMarineCharacter* Local)
{
	USRCoverComponent* Cover = Local ? Local->GetCoverComponent() : nullptr;
	UCharacterMovementComponent* Move = Local ? Local->GetCharacterMovement() : nullptr;
	if (!Local || !Cover || !Move || !Local->IsSliding())
	{
		return false;
	}
	// A replicated None from before the cover exit reaches this client while its slide runs.
	// The stale server correction is sent separately by the host over the real network link.
	if (USRTestCoverComponent* TestCover = Cast<USRTestCoverComponent>(Cover))
	{
		TestCover->InjectStaleCoverState();
	}
	bStaleExitCoverNoneApplied = true;
	bStaleExitIgnoreHeld = Move->bClientIgnoreMovementCorrections;
	return true;
}

void ASRNetCoverObserver::FaceCoverAndEnter(const ASRCoverActor* Cover)
{
	if (!Cover)
	{
		return;
	}

	ASRMarineCharacter* Local = FindLocalMarine();
	if (AController* Controller = Local ? Local->GetController() : nullptr)
	{
		Controller->SetControlRotation(FRotator(0.0f, (-Cover->GetCoverNormal()).Rotation().Yaw, 0.0f));
	}
	SetLocalKey(EKeys::W, true);
	SetLocalKey(EKeys::SpaceBar, true);
}

ASRMarineCharacter* ASRNetCoverObserver::FindRemoteMarine() const
{
	UWorld* World = GetWorld();
	if (!World)
	{
		return nullptr;
	}

	for (TActorIterator<ASRMarineCharacter> It(World); It; ++It)
	{
		// Our own pawn is locally controlled. The other player's pawn is not.
		if (!It->IsLocallyControlled())
		{
			return *It;
		}
	}
	return nullptr;
}

void ASRNetCoverObserver::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);

	if (bFinished)
	{
		return;
	}

	Elapsed += DeltaSeconds;
	const double NowWall = FPlatformTime::Seconds();

	if (bStartKeyPending)
	{
		bool bSendPendingKey = false;
		if (ObserverStartStallMs > 0)
		{
			--PendingStartTicksLeft;
			bSendPendingKey = PendingStartTicksLeft <= 0;
		}
		else if (ObserverStartDelayMs > 0)
		{
			bSendPendingKey = Elapsed - PendingStartQueueElapsed >= ObserverStartDelayMs / 1000.0f;
		}
		else
		{
			bSendPendingKey = true;
		}
		if (bSendPendingKey)
		{
			bStartKeyPending = false;
			SetLocalKey(PendingStartKey, true);
			ClientMoveTime = Elapsed;
			if (PendingStartKey == EKeys::SpaceBar)
			{
				SpaceKeyUpTime = Elapsed + 0.05f;
			}
			else if (PendingStartKey == EKeys::LeftControl)
			{
				SlideKeyTime = Elapsed;
				SlidePressStartTime = Elapsed;
			}
			else if (PendingStartKey == EKeys::LeftShift)
			{
				OwnShiftWorldTime = GetWorld() ? GetWorld()->GetTimeSeconds() : -1.0f;
			}
			UE_LOG(LogAetherwakeEmpires, Warning,
				TEXT("[NetObserve] start hook: sent %s press after %.3f s observer time"),
				*PendingStartKey.ToString(), Elapsed - PendingStartQueueElapsed);
		}
	}

	// Optional simulated latency: -SRLag=150 delays this client's outgoing packets by 150 ms.
	if (!bLagApplied && GetNetMode() == NM_Client)
	{
		bLagApplied = true;
		int32 RequestedLag = 0;
		if (FParse::Value(FCommandLine::Get(), TEXT("SRLag="), RequestedLag) && RequestedLag > 0)
		{
			if (APlayerController* LagPC = Cast<APlayerController>(UGameplayStatics::GetPlayerController(this, 0)))
			{
				LagPC->ConsoleCommand(FString::Printf(TEXT("Net PktLag=%d"), RequestedLag));
				LagPC->ConsoleCommand(FString::Printf(TEXT("Net PktLagVariance=%d"), FMath::Max(1, RequestedLag / 4)));
				AppliedLagMs = RequestedLag;
				UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[NetObserve] client latency %d ms"), RequestedLag);
			}
		}
	}

	// Optional packet loss on the client outgoing link: -SRLoss=30 drops 30 percent.
	if (!bLossApplied && GetNetMode() == NM_Client)
	{
		bLossApplied = true;
		int32 RequestedLoss = 0;
		if (FParse::Value(FCommandLine::Get(), TEXT("SRLoss="), RequestedLoss) && RequestedLoss > 0)
		{
			if (APlayerController* LossPC = Cast<APlayerController>(UGameplayStatics::GetPlayerController(this, 0)))
			{
				LossPC->ConsoleCommand(FString::Printf(TEXT("Net PktLoss=%d"), RequestedLoss));
				UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[NetObserve] client packet loss %d percent"), RequestedLoss);
			}
		}
	}

	ASRMarineCharacter* Remote = FindRemoteMarine();
	if (!Remote)
	{
		NoPawnTime += DeltaSeconds;
		if (NoPawnTime > 30.0f)
		{
			Check(false, TEXT("remote Marine present"), TEXT("no other player's pawn was replicated to this client in 30 s"));
			Finish();
		}
		return;
	}

	const FVector PreviousLocation = LastLocation;
	const bool bHadPreviousLocation = bHavePreviousLocation;
	LastLocation = Remote->GetActorLocation();

	const USRCoverComponent* Cover = Remote->GetCoverComponent();
	if (!Cover)
	{
		Check(false, TEXT("remote Marine has a cover component"), TEXT("the replicated pawn has no cover component"));
		Finish();
		return;
	}

	const ESRCoverState State = Cover->GetCoverState();
	const FString CoverName = CurrentCoverName(Remote);
	SampleVaultAnimation(Remote, State == ESRCoverState::Vaulting, Elapsed, RemoteVaultAnim);
	if (bRemoteVaultCapture)
	{
		UpdateRemoteVaultCapture(Elapsed);
	}
	if (ASRMarineCharacter* LocalCopy = FindLocalMarine())
	{
		const USRCoverComponent* LocalCopyCover = LocalCopy->GetCoverComponent();
		SampleVaultAnimation(LocalCopy, LocalCopyCover && LocalCopyCover->GetCoverState() == ESRCoverState::Vaulting,
			Elapsed, LocalVaultAnim);
	}

	// Sample the vault path on every frame, not only the first vault frame. A proxy that
	// teleports to the world origin, or leaves the room, must fail these checks.
	const float Step = bHadPreviousLocation ? FVector::Dist(LastLocation, PreviousLocation) : 0.0f;
	const bool bOutOfBounds = FMath::Abs(LastLocation.X) > MapHalfExtent
		|| FMath::Abs(LastLocation.Y) > MapHalfExtent
		|| LastLocation.Z < MapMinZ || LastLocation.Z > MapMaxZ;

	if (State == ESRCoverState::Vaulting)
	{
		if (!bVaultSampling)
		{
			bVaultSampling = true;
			VaultSamples = 0;
			MaxVaultStep = 0.0f;
			MaxVaultStepGap = 0.0f;
			MaxVaultStepLimit = VaultStepLimit;
			bVaultJumped = false;
			bVaultLeftBounds = false;
			VaultStartSample = bHadPreviousLocation ? PreviousLocation : LastLocation;
			LastVaultSampleTime = NowWall;
			LastVaultSampleFrameDelta = 0.0f;
		}

		VaultEndSample = LastLocation;
		++VaultSamples;

		const float WallGap = LastVaultSampleTime >= 0.0
			? static_cast<float>(NowWall - LastVaultSampleTime) : DeltaSeconds;
		const float SampleGap = FMath::Max3(DeltaSeconds, WallGap, LastVaultSampleFrameDelta);
		const float StepLimit = VaultStepLimitForGap(SampleGap);
		LastVaultSampleTime = NowWall;
		LastVaultSampleFrameDelta = DeltaSeconds;
		if (bHadPreviousLocation)
		{
			if (Step > MaxVaultStep)
			{
				MaxVaultStep = Step;
				MaxVaultStepGap = SampleGap;
				MaxVaultStepLimit = StepLimit;
			}
			bVaultJumped |= Step > StepLimit;
		}
		bVaultLeftBounds |= bOutOfBounds;
	}
	else if (bVaultSampling)
	{
		// One more sample on the frame the vault ends, so a teleport on exit is caught.
		if (bHadPreviousLocation)
		{
			const float WallGap = LastVaultSampleTime >= 0.0
				? static_cast<float>(NowWall - LastVaultSampleTime) : DeltaSeconds;
			const float SampleGap = FMath::Max3(DeltaSeconds, WallGap, LastVaultSampleFrameDelta);
			const float StepLimit = VaultStepLimitForGap(SampleGap);
			LastVaultSampleTime = NowWall;
			LastVaultSampleFrameDelta = DeltaSeconds;
			if (Step > MaxVaultStep)
			{
				MaxVaultStep = Step;
				MaxVaultStepGap = SampleGap;
				MaxVaultStepLimit = StepLimit;
			}
			bVaultJumped |= Step > StepLimit;
		}
		bVaultLeftBounds |= bOutOfBounds;
		bVaultSampling = false;
	}

	// Sample the cover-to-cover dash on every frame with the same rules as the vault.
	if (State == ESRCoverState::CoverToCover)
	{
		if (!bDashSampling)
		{
			bDashSampling = true;
			DashSamples = 0;
				MaxDashTravelStep = 0.0f;
				MaxDashTravelStepGap = 0.0f;
				MaxDashTravelStepLimit = DashTravelStepLimit;
				DashSnapStep = 0.0f;

			bDashJumped = false;
			bHasPendingDashJump = false;
			bDashLeftBounds = false;
			DashStartSample = bHadPreviousLocation ? PreviousLocation : LastLocation;
			LastDashSampleTime = NowWall;
			LastDashSampleFrameDelta = 0.0f;
		}

		DashEndSample = LastLocation;
		++DashSamples;

		const float WallGap = LastDashSampleTime >= 0.0f
			? static_cast<float>(NowWall - LastDashSampleTime) : DeltaSeconds;
		const float SampleGap = FMath::Max3(DeltaSeconds, WallGap, LastDashSampleFrameDelta);
		const float TravelLimit = DashTravelLimitForGap(SampleGap);
		LastDashSampleTime = NowWall;
		LastDashSampleFrameDelta = DeltaSeconds;
					if (bHadPreviousLocation)
			{
				const auto RecordDashTravelStep = [this](float InStep, float InGap, float InLimit)
				{
					if (InStep > MaxDashTravelStep)
					{
						MaxDashTravelStep = InStep;
						MaxDashTravelStepGap = InGap;
						MaxDashTravelStepLimit = InLimit;
					}
				};
				if (bHasPendingDashJump)
				{
					// Keep following the held step while the state is still CoverToCover. If the
					// copied pose stays near the held point and the dash then ends, it was the
					// arrival snap and the state change was late. If it travels on by more than
					// the snap limit, or the next step is over its own limit, the held step was a
					// real travel jump.
					const float FromPending = FVector::Dist(PendingDashJumpFrom, LastLocation);
					if (FromPending > DashSnapStepLimit || Step > TravelLimit)
					{
						RecordDashTravelStep(PendingDashJumpStep, PendingDashJumpGap, PendingDashJumpLimit);
						bDashJumped = true;
						bHasPendingDashJump = false;
					}
				}
				if (bHasPendingDashJump)
				{
					RecordDashTravelStep(Step, SampleGap, TravelLimit);
				}
				else if (Step > TravelLimit)
				{
					if (Step > DashSnapStepLimit)
					{
						RecordDashTravelStep(Step, SampleGap, TravelLimit);
						bDashJumped = true;
					}
					else
					{
						bHasPendingDashJump = true;
						PendingDashJumpStep = Step;
						PendingDashJumpGap = SampleGap;
						PendingDashJumpLimit = TravelLimit;
						PendingDashJumpFrom = PreviousLocation;
					}
				}
				else
				{
					RecordDashTravelStep(Step, SampleGap, TravelLimit);
				}
			}

		bDashLeftBounds |= bOutOfBounds;
	}
	else if (bDashSampling)
	{
		// One more sample on the frame the dash ends, so a teleport on exit is caught.
		if (bHadPreviousLocation)
		{
			if (bHasPendingDashJump)
			{
				// The dash ended after the held step. Compare the whole move from the sample
				// before that step to the final pose against the arrival snap limit.
				const float ResolvedSnap = FVector::Dist(PendingDashJumpFrom, LastLocation);
									if (ResolvedSnap > DashSnapStepLimit)
					{
						if (PendingDashJumpStep > MaxDashTravelStep)
						{
							MaxDashTravelStep = PendingDashJumpStep;
							MaxDashTravelStepGap = PendingDashJumpGap;
							MaxDashTravelStepLimit = PendingDashJumpLimit;
						}
						bDashJumped = true;
					}

				else
				{
					DashSnapStep = FMath::Max(DashSnapStep, ResolvedSnap);
				}
				bHasPendingDashJump = false;
			}
			else
			{
				DashSnapStep = FMath::Max(DashSnapStep, Step);
				bDashJumped |= Step > DashSnapStepLimit;
			}
		}
		bDashLeftBounds |= bOutOfBounds;
		bDashSampling = false;
	}

	if (State == ESRCoverState::InCover && !CoverName.IsEmpty())
	{
		if (SeenCovers.Num() == 0 || SeenCovers.Last() != CoverName)
		{
			SeenCovers.Add(CoverName);

			if (CoverName.Contains(FirstCoverLabel) && !bHaveFirstSnap)
			{
				FirstSnapLocation = LastLocation;
				bHaveFirstSnap = true;
			}
			if (CoverName.Contains(DashCoverLabel))
			{
				bSawDashArrival = true;
			}
		}
	}

	// Tall wall cover: on every tick the replicated copy is in Cover_Wall_D it must hold the
	// cover crouch and stand back from the face by the tall stand-back gap.
	if (State == ESRCoverState::InCover && CoverName.Contains(TEXT("Wall_D")))
	{
		const ASRCoverActor* TallWall = FindCoverByLabel(TEXT("Wall_D"));
		const UCapsuleComponent* RemoteCapsule = Remote->GetCapsuleComponent();
		if (TallWall && RemoteCapsule)
		{
			const FVector FaceCentre = TallWall->GetCoverOrigin() + TallWall->GetCoverNormal() * (TallWall->CoverDepth * 0.5f);
			const float FaceDistance = static_cast<float>(FVector::DotProduct(LastLocation - FaceCentre, TallWall->GetCoverNormal()));
			const USRTunables& Tune = USRTunables::Get();
			const float Expected = RemoteCapsule->GetScaledCapsuleRadius() + Tune.CoverSnapOffset + Tune.TallCoverStandBack;
			const float Error = FMath::Abs(FaceDistance - Expected);
			TallWallFaceDistance = FaceDistance;
			TallWallExpectedDistance = Expected;
			TallWallFaceErrorMax = bSawTallWall ? FMath::Max(TallWallFaceErrorMax, Error) : Error;
			bSawTallWall = true;
			++TallWallSamples;
			if (!Remote->IsCrouchingForCover())
			{
				bTallWallCrouchedAll = false;
			}
		}
	}

	// Tall wall leave: once the copy has left Cover_Wall_D, its cover crouch must drop too.
	if (bSawTallWall && !(State == ESRCoverState::InCover && CoverName.Contains(TEXT("Wall_D"))))
	{
		bSawTallWallLeave = true;
		if (!Remote->IsCrouchingForCover())
		{
			bTallWallCrouchDropped = true;
		}
	}

	// Tall-wall dash: the copy runs a cover-to-cover dash after its tall-wall snap and
	// lands in Cover_C2C_G, the far cover.
	if (bSawTallWall && State == ESRCoverState::CoverToCover)
	{
		bSawTallWallDash = true;
	}
	if (bSawTallWallDash && State == ESRCoverState::InCover && CoverName.Contains(DashCoverLabel))
	{
		bSawTallWallDashArrival = true;
	}

	if (State == ESRCoverState::Vaulting && !bSawVaulting)
	{
		bSawVaulting = true;
	}

			// Watch the other copy slide, fire and die. The test component replicates the
		// captured start and end poses, so normal Marines do not replicate test data.
		const USRMarineTestComponent* RemoteTest = SRCoverObserverMarineTest(Remote);
		if (Remote->IsSliding())
		{
			bSawSlide = true;
		}
		if (bSawSlide && RemoteTest)
		{
			if (!bRemoteSlideStartCaptured && RemoteTest->HasTestCapturedSlideStart())
			{
				SlideStartLocation = RemoteTest->GetTestCapturedSlideStart();
				bRemoteSlideStartCaptured = true;
			}
			if (!Remote->IsSliding() && !bRemoteSlideEndCaptured && RemoteTest->HasTestCapturedSlideEnd())
			{
				SlideEndLocation = RemoteTest->GetTestCapturedSlideEnd();
				bRemoteSlideEndCaptured = true;
			}
		}

	ASRWeaponBase* RemoteWeapon = Remote->GetEquippedWeapon();
	const int32 RemoteAmmo = RemoteWeapon ? RemoteWeapon->GetCurrentAmmo() : 0;
	if (RemoteWeapon)
	{
		if (bHaveRemoteAmmo && RemoteAmmo < LastRemoteAmmo && Remote->IsAlive())
		{
			bSawHostFire = true;
		}
		LastRemoteAmmo = RemoteAmmo;
		bHaveRemoteAmmo = true;
	}

	if (!Remote->IsAlive())
	{
		if (!bSawHostDeath)
		{
			bSawHostDeath = true;
			DeathSeenTime = Elapsed;
			HostAmmoAtDeath = RemoteAmmo;
		}
		else if (!bHostAmmoChecked && Elapsed - DeathSeenTime > 0.4f)
		{
			// Let shots that were already in flight finish before the steady check.
			bHostAmmoChecked = true;
			HostAmmoAtDeath = RemoteAmmo;
		}
		else if (bHostAmmoChecked && RemoteAmmo < HostAmmoAtDeath)
		{
			bHostAmmoDroppedAfterDeath = true;
		}
	}

	// Snap this client's own pawn into cover with real keys. The local TryEnterCover runs
	// at once, so the player sees the snap without waiting for the server.
	if (!bClientSnapChecked)
	{
		ASRMarineCharacter* Local = FindLocalMarine();
		ASRCoverActor* SnapCover = FindCoverByLabel(bWallSnapMode ? TEXT("Wall_D") : TEXT("High_B"));
		if (Local && SnapCover && Local->IsAlive())
		{
			USRCoverComponent* LocalCoverNow = Local->GetCoverComponent();
			if (PredictedSlot == INDEX_NONE && LocalCoverNow && LocalCoverNow->IsInCover())
			{
				PredictedSlot = LocalCoverNow->GetCurrentSlot().Index;
			}

			// Deterministic stale None check: the server holds its enter result until this
			// client has applied a stale None packet and sent the release request.
			if (bStaleSnapMode && LocalCoverNow && !bStaleSnapDone)
			{
				if (!bStaleSnapStarted)
				{
					if (LocalCoverNow->IsInCover() && LocalCoverNow->GetCurrentCover() == SnapCover
						&& PredictedSlot != INDEX_NONE && !SRIsCoverConfirmed(LocalCoverNow))
					{
						bStaleSnapStarted = true;
						bStaleSnapWaitingBefore = SRIsAwaitingCoverConfirmation(LocalCoverNow);
						StaleSnapSlot = LocalCoverNow->GetCurrentSlot().Index;
						StaleSnapLocation = Local->GetActorLocation();
						StaleSnapWaitingDetail = FString::Printf(
							TEXT("before stale None: state %d (%s), cover %s, slot %d, awaiting %s, confirmed %s"),
							static_cast<int32>(LocalCoverNow->GetCoverState()),
							LocalCoverNow->IsInCover() ? TEXT("InCover") : TEXT("not in cover"),
							LocalCoverNow->GetCurrentCover() ? *LocalCoverNow->GetCurrentCover()->GetActorNameOrLabel() : TEXT("none"),
							StaleSnapSlot,
							SRIsAwaitingCoverConfirmation(LocalCoverNow) ? TEXT("yes") : TEXT("no"),
							SRIsCoverConfirmed(LocalCoverNow) ? TEXT("yes") : TEXT("no"));
													bStaleSnapApplied = ApplyStaleNoneCoverState(LocalCoverNow);
						const UCharacterMovementComponent* StaleMove = Local->GetCharacterMovement();
						bStaleSnapStillWaiting = bStaleSnapApplied && LocalCoverNow->IsInCover()
							&& LocalCoverNow->GetCurrentCover() == SnapCover
							&& LocalCoverNow->GetCurrentSlot().Index == StaleSnapSlot
							&& SRIsAwaitingCoverConfirmation(LocalCoverNow)
							&& !SRIsCoverConfirmed(LocalCoverNow);
						bStaleSnapKept = bStaleSnapStillWaiting && StaleMove
							&& StaleMove->MovementMode == MOVE_None
							&& FVector::Dist(StaleSnapLocation, Local->GetActorLocation()) < 1.0f;
						StaleSnapTime = Elapsed;
					}
				}
				else if (!bStaleSnapReleased)
				{
					if (Elapsed - StaleSnapTime >= 0.05f)
					{
						const UCharacterMovementComponent* StaleMove = Local->GetCharacterMovement();
						const bool bStillWaitingNow = bStaleSnapApplied && LocalCoverNow->IsInCover()
							&& LocalCoverNow->GetCurrentCover() == SnapCover
							&& LocalCoverNow->GetCurrentSlot().Index == StaleSnapSlot
							&& SRIsAwaitingCoverConfirmation(LocalCoverNow)
							&& !SRIsCoverConfirmed(LocalCoverNow);
						bStaleSnapStillWaiting &= bStillWaitingNow;
						bStaleSnapKept = bStaleSnapKept && bStillWaitingNow
							&& StaleMove && StaleMove->MovementMode == MOVE_None
							&& FVector::Dist(StaleSnapLocation, Local->GetActorLocation()) < 1.0f;
						StaleSnapAliveDetail = FString::Printf(
							TEXT("state %d (%s), cover %s, slot %d (predicted %d), awaiting %s, confirmed %s, movement %s, moved %.1f cm, kept for %.2f s before release"),
							static_cast<int32>(LocalCoverNow->GetCoverState()),
							LocalCoverNow->IsInCover() ? TEXT("InCover") : TEXT("not in cover"),
							LocalCoverNow->GetCurrentCover() ? *LocalCoverNow->GetCurrentCover()->GetActorNameOrLabel() : TEXT("none"),
							LocalCoverNow->GetCurrentSlot().Index, StaleSnapSlot,
							SRIsAwaitingCoverConfirmation(LocalCoverNow) ? TEXT("yes") : TEXT("no"),
							SRIsCoverConfirmed(LocalCoverNow) ? TEXT("yes") : TEXT("no"),
							StaleMove && StaleMove->MovementMode == MOVE_None ? TEXT("off") : TEXT("on"),
							FVector::Dist(StaleSnapLocation, Local->GetActorLocation()),
							Elapsed - StaleSnapTime);
						if (USRMarineTestComponent* LocalTest = Local->FindComponentByClass<USRMarineTestComponent>())
						{
							LocalTest->ReleaseHeldEnterCoverResult();
						}
						bStaleSnapReleased = true;
						StaleSnapReleaseTime = Elapsed;
					}
				}
				else if (SRIsCoverConfirmed(LocalCoverNow) && !SRIsAwaitingCoverConfirmation(LocalCoverNow))
				{
					bStaleSnapDone = true;
					const bool bResultKept = LocalCoverNow->IsInCover()
						&& LocalCoverNow->GetCurrentCover() == SnapCover
						&& SRIsCoverConfirmed(LocalCoverNow)
						&& !SRIsAwaitingCoverConfirmation(LocalCoverNow);
					const FString ResultDetail = FString::Printf(
						TEXT("state %d (%s), cover %s, slot %d (predicted %d), awaiting %s, confirmed %s, server result after %.2f s"),
						static_cast<int32>(LocalCoverNow->GetCoverState()),
						LocalCoverNow->IsInCover() ? TEXT("InCover") : TEXT("not in cover"),
						LocalCoverNow->GetCurrentCover() ? *LocalCoverNow->GetCurrentCover()->GetActorNameOrLabel() : TEXT("none"),
						LocalCoverNow->GetCurrentSlot().Index, StaleSnapSlot,
						SRIsAwaitingCoverConfirmation(LocalCoverNow) ? TEXT("yes") : TEXT("no"),
						SRIsCoverConfirmed(LocalCoverNow) ? TEXT("yes") : TEXT("no"),
						Elapsed - StaleSnapReleaseTime);
					Check(bStaleSnapWaitingBefore && bStaleSnapApplied,
						TEXT("stale None arrives while client snap waits for confirmation"), StaleSnapWaitingDetail);
					Check(bStaleSnapKept, TEXT("stale None keeps the waiting client snap alive"), StaleSnapAliveDetail);
					Check(bResultKept, TEXT("server result confirms the snap after stale None"), ResultDetail);
				}
				else if (bStaleSnapReleased && Elapsed - StaleSnapReleaseTime > 2.0f)
				{
					bStaleSnapDone = true;
					bStaleSnapTimedOut = true;
					const FString ResultDetail = FString::Printf(
						TEXT("no enter cover result after %.1f s: state %d, awaiting %s, confirmed %s"),
						Elapsed - StaleSnapReleaseTime, static_cast<int32>(LocalCoverNow->GetCoverState()),
						SRIsAwaitingCoverConfirmation(LocalCoverNow) ? TEXT("yes") : TEXT("no"),
						SRIsCoverConfirmed(LocalCoverNow) ? TEXT("yes") : TEXT("no"));
					Check(bStaleSnapWaitingBefore && bStaleSnapApplied,
						TEXT("stale None arrives while client snap waits for confirmation"), StaleSnapWaitingDetail);
					Check(bStaleSnapKept, TEXT("stale None keeps the waiting client snap alive"), StaleSnapAliveDetail);
					Check(false, TEXT("server result confirms the snap after stale None"), ResultDetail);
					Finish();
					return;
				}
			}

			const FVector Stand = SnapCover->GetCoverOrigin() + SnapCover->GetCoverNormal() * 150.0f;
			if (ClientSnapPhase == 0 && FVector::Dist2D(Local->GetActorLocation(), Stand) < 120.0f)
			{
				if (AController* Controller = Local->GetController())
				{
					Controller->SetControlRotation(FRotator(0.0f, (-SnapCover->GetCoverNormal()).Rotation().Yaw, 0.0f));
				}
				SetLocalKey(EKeys::W, true);
				SetLocalKey(EKeys::SpaceBar, true);
				ClientSnapTime = Elapsed;
				ClientSnapPhase = 1;
			}
			else if (ClientSnapPhase == 1 && Elapsed - ClientSnapTime > 0.1f)
			{
				SetLocalKey(EKeys::SpaceBar, false);
				ClientSnapPhase = 2;
			}
			else if (ClientSnapPhase == 2 && Elapsed - ClientSnapTime > 0.3f)
			{
				SetLocalKey(EKeys::W, false);
				SetLocalKey(EKeys::SpaceBar, false);
				const USRCoverComponent* LocalCover = Local->GetCoverComponent();
				const bool bInCoverNow = LocalCover && LocalCover->IsInCover();
				CorrectedSlot = bInCoverNow ? LocalCover->GetCurrentSlot().Index : INDEX_NONE;

					// The server may answer with another slot. Wait for that answer, or for the
					// confirmation that keeps the predicted slot, with a 4 s loss bound.
					const bool bSnapServerAnswered = SRIsCoverConfirmed(LocalCover)
						&& !SRIsAwaitingCoverConfirmation(LocalCover);
					if (bStaleSnapMode && bStaleSnapStarted && !bStaleSnapDone)
					{
						// Wait for the released server result before reading the corrected slot.
					}
					else if (!bInCoverNow)
					{
						// A dropped key press must not end the snap attempt. Try W and Space again.
						ClientSnapPhase = 0;
						ClientSnapTime = Elapsed;
						PredictedSlot = INDEX_NONE;
						ClientMoveTime = Elapsed;
					}
					else if (CorrectedSlot != PredictedSlot || bSnapServerAnswered
						|| Elapsed - ClientSnapTime >= 4.0f || (bStaleSnapMode && bStaleSnapDone))

				{
					bClientSnapSeen = LocalCover->GetCurrentCover() == SnapCover;
					if (!bClientSnapSeen)
					{
						// The pawn entered another cover: leave it and try the intended snap again.
						SetLocalKey(EKeys::SpaceBar, true);
						SpaceKeyUpTime = Elapsed + 0.05f;
						ClientSnapPhase = 0;
						ClientSnapTime = Elapsed;
						PredictedSlot = INDEX_NONE;
						ClientMoveTime = Elapsed;
					}
					else
					{
						bClientSlotCorrected = PredictedSlot != INDEX_NONE && CorrectedSlot != INDEX_NONE && CorrectedSlot != PredictedSlot;
						const FSRCoverSlot ServerSlot = LocalCover->GetCurrentSlot();
						ClientSlotSide = FVector::DotProduct(Local->GetActorLocation() - ServerSlot.WorldLocation, SnapCover->GetCoverRight());
						const FVector FaceCentre = SnapCover->GetCoverOrigin() + SnapCover->GetCoverNormal() * (SnapCover->CoverDepth * 0.5f);
						ClientSnapDistance = FVector::DotProduct(Local->GetActorLocation() - FaceCentre, SnapCover->GetCoverNormal());
						bClientSnapChecked = true;
						ClientMoveTime = Elapsed;
						ClientSnapPhase = 3;
					}
				}
			}
		}
	}

	// Slide and vault this client's own pawn. The local cover and movement code runs at once,
	// so the player moves without waiting for the server. The server's copy is checked by
	// the host half of this test.
	if (bClientSnapChecked && !bOwnDashDone)
	{
					ASRMarineCharacter* Local = FindLocalMarine();
			ASRCoverActor* Vault = ResolveVaultCover();
			if (Local && Vault)
			{
				const bool bHadLocalPreviousTick = bHaveLocalPreviousTick;
				const FVector LocalPreviousLocation = LocalPreviousTickLocation;
				const double LocalPreviousTime = LocalPreviousTickTime;
				const float LocalPreviousDelta = LocalPreviousTickFrameDelta;
				LocalPreviousTickLocation = Local->GetActorLocation();
				LocalPreviousTickTime = NowWall;
				LocalPreviousTickFrameDelta = DeltaSeconds;
				bHaveLocalPreviousTick = true;

			if (SpaceKeyUpTime >= 0.0f && Elapsed >= SpaceKeyUpTime)
			{
				SetLocalKey(EKeys::SpaceBar, false);
				SpaceKeyUpTime = -1.0f;
				SpaceReleaseTime = Elapsed;
			}
			const USRCoverComponent* LocalCover = Local->GetCoverComponent();
			const bool bCurrentlyVaulting = LocalCover && LocalCover->GetCoverState() == ESRCoverState::Vaulting;
			if (bSnapSlideRaceMode && bRaceSprintScheduled)
			{
				const USRMarineTestComponent* RaceTest = Local->FindComponentByClass<USRMarineTestComponent>();
				if (RaceTest && RaceTest->HasTestDelayedSprintRaceSeen() && RaceServerUpdateSeenTime < 0.0f)
				{
					RaceServerUpdateSeenTime = Elapsed;
					bRaceUpdateDuringSlideStart = RaceSlideKeyTime < 0.0f || Local->IsSliding();
				}
				if (RaceSlideKeyTime < 0.0f)
				{
					if (Local->IsSprinting())
					{
						bRaceSprintObserved = true;
					}
					else if (bRaceSprintObserved)
					{
						bRaceSprintDropped = true;
					}
				}
			}
			if (SlideKeyLatencyTime >= 0.0f && OwnSlideLatency < 0.0f && Local->IsSliding())
			{
				const float EntryTime = SRCoverObserverMarineTest(Local)->GetTestLocalSlideStartLatencyTime();
				if (EntryTime >= 0.0f)
				{
					OwnSlideLatency = EntryTime - SlideKeyLatencyTime;
				}
			}

			// Sample this client's own slide path and end, then compare with the server copy.
			if (Local->IsSliding())
			{
				if (OwnSlideStartWorldTime < 0.0f)
				{
					OwnSlideStartWorldTime = Elapsed;
					// Use the test component pose captured in BeginSlide, not a pre-key live sample.
					OwnSlideStart = SRCoverObserverMarineTest(Local)->GetTestCapturedSlideStart();
					OwnSlideTarget = Local->GetSlideEndTarget();
					bOwnSlideTargetCaptured = true;
					OwnSlidePath.Reset();
					OwnSlidePath.Add(OwnSlideStart);
				}
				// Optional one long frame in the middle of the slide, like a slow client.
				if (!bSlideStallApplied && Elapsed - OwnSlideStartWorldTime > 0.15f)
				{
					bSlideStallApplied = true;
					int32 SlideStallMs = 0;
					if (FParse::Value(FCommandLine::Get(), TEXT("SRSlideStall="), SlideStallMs) && SlideStallMs > 0)
					{
													UE_LOG(LogAetherwakeEmpires, Log, TEXT("[NetObserve] slow client frame: stalling %d ms during the slide"), SlideStallMs);
						FPlatformProcess::Sleep(SlideStallMs / 1000.0f);
					}
				}
				const FVector Location = Local->GetActorLocation();
				if (OwnSlidePath.Num() == 0 || FVector::Dist2D(Location, OwnSlidePath.Last()) > 0.05f)
				{
					OwnSlidePath.Add(Location);
				}
																		if (bStaleExitCorrectionNetMode && !bStaleExitCoverNoneApplied && ClientMovePhase == 3
						&& Elapsed - OwnSlideStartWorldTime >= 0.08f)
						{
							InjectStaleExitCoverNone(Local);
						}
						else if (bStaleExitCorrectionMode && !bStaleExitInjected && ClientMovePhase == 3
						&& Elapsed - OwnSlideStartWorldTime >= 0.08f)
						{
							InjectStaleCoverExitCorrection(Local);
						}
					bLocalSlideActive = true;
				}
				else if (bLocalSlideActive && !bOwnSlideEndSeen)
			{
				bOwnSlideEndSeen = true;
				// Use the pose captured inside EndSlide. A later observer tick can see movement
				// that keeps running after the slide ended, because W and Shift are still held.
																			bOwnSlideEndCaptured = SRCoverObserverMarineTest(Local)->HasTestLocalSlideEnd();
								if (bOwnSlideEndCaptured)
								{
									OwnSlideEndLocal = SRCoverObserverMarineTest(Local)->GetTestLocalSlideEnd();
								}
								bOwnSlideObservedEndCaptured = SRCoverObserverMarineTest(Local)->HasTestLocalSlideObservedEnd();
								if (bOwnSlideObservedEndCaptured)
								{
									OwnSlideObservedEndLocal = SRCoverObserverMarineTest(Local)->GetTestLocalSlideObservedEnd();
								}


				OwnSlideEndWorldTime = Elapsed;
				if (bOwnSlideEndCaptured && (OwnSlidePath.Num() == 0 || FVector::Dist2D(OwnSlideEndLocal, OwnSlidePath.Last()) > 0.05f))
				{
					OwnSlidePath.Add(OwnSlideEndLocal);
				}
				float TotalLength = 0.0f;
				for (int32 Index = 1; Index < OwnSlidePath.Num(); ++Index)
				{
					TotalLength += FVector::Dist2D(OwnSlidePath[Index - 1], OwnSlidePath[Index]);
				}
				if (bOwnSlideEndCaptured && TotalLength > 0.0f)
				{
					const float Target = TotalLength * 0.5f;
					float Travelled = 0.0f;
					for (int32 Index = 1; Index < OwnSlidePath.Num(); ++Index)
					{
						const float Segment = FVector::Dist2D(OwnSlidePath[Index - 1], OwnSlidePath[Index]);
						if (Travelled + Segment >= Target)
						{
							const float Alpha = Segment > 0.0f ? (Target - Travelled) / Segment : 0.0f;
							OwnSlideMidLocal = FMath::Lerp(OwnSlidePath[Index - 1], OwnSlidePath[Index], Alpha);
							bOwnSlideMidSeen = true;
							break;
						}
						Travelled += Segment;
					}
				}
			}
			if (bCurrentlyVaulting)
			{
				bSawLocalVaulting = true;
				if (OwnVaultLatency < 0.0f && VaultKeyTime >= 0.0f)
				{
					const float EntryTime = SRCoverObserverMarineTest(Local)->GetTestLocalVaultStartLatencyTime();
					if (EntryTime >= 0.0f)
					{
						OwnVaultLatency = EntryTime - VaultKeyTime;
					}
				}

				// Sample the arc on the local pawn. No server state is needed to see it.
				const FVector Now = Local->GetActorLocation();
				if (OwnVaultSamples == 0)
				{
					OwnVaultFirstLocation = Now;
					OwnVaultJumpSamples = 0;
					OwnVaultMaxStep = 0.0f;
					OwnVaultMaxStepGap = 0.0f;
					OwnVaultMaxStepLimit = VaultStepLimit;
					// Check the first vault sample from the previous tick too, so a jump on
					// the first vault frame cannot hide before sampling starts.
					if (bHadLocalPreviousTick && LocalPreviousTime >= 0.0)
					{
						const float WallGap = static_cast<float>(NowWall - LocalPreviousTime);
						const float SampleGap = FMath::Max3(DeltaSeconds, WallGap, LocalPreviousDelta);
						const float StepLimit = VaultStepLimitForGap(SampleGap);
						const float VaultStep = FVector::Dist(LocalPreviousLocation, Now);
						if (VaultStep > OwnVaultMaxStep)
						{
							OwnVaultMaxStep = VaultStep;
							OwnVaultMaxStepGap = SampleGap;
							OwnVaultMaxStepLimit = StepLimit;
						}
						if (VaultStep > StepLimit)
						{
							++OwnVaultJumpSamples;
						}
					}
					OwnVaultLastSampleTime = NowWall;
					OwnVaultLastSampleFrameDelta = 0.0f;
				}
				else
				{
					// Scale each sample by its own gap, so a slow frame cannot raise the limit
					// for a later step, and keep the 100 cm floor for normal frames.
					const float WallGap = OwnVaultLastSampleTime >= 0.0
						? static_cast<float>(NowWall - OwnVaultLastSampleTime) : DeltaSeconds;
					const float SampleGap = FMath::Max3(DeltaSeconds, WallGap, OwnVaultLastSampleFrameDelta);
					const float StepLimit = VaultStepLimitForGap(SampleGap);
					const float VaultStep = FVector::Dist(OwnVaultLastLocation, Now);
					if (VaultStep > OwnVaultMaxStep)
					{
						OwnVaultMaxStep = VaultStep;
						OwnVaultMaxStepGap = SampleGap;
						OwnVaultMaxStepLimit = StepLimit;
					}
					if (VaultStep > StepLimit)
					{
						++OwnVaultJumpSamples;
					}
				}
				OwnVaultLastLocation = Now;
				OwnVaultLastSampleTime = NowWall;
				OwnVaultLastSampleFrameDelta = DeltaSeconds;
				++OwnVaultSamples;
			}
			if (LocalCover && LocalCover->GetCoverState() == ESRCoverState::CoverToCover)
			{
				bSawOwnDash = true;
				if (OwnDashSeenTime < 0.0f)
				{
					const float EntryTime = SRCoverObserverMarineTest(Local)->GetTestLocalDashStartLatencyTime();
					if (EntryTime >= 0.0f)
					{
						OwnDashSeenTime = EntryTime;
					}
				}

				// Sample the local dash every tick, so a jump shows up as one large step.
									const FVector DashNow = Local->GetActorLocation();
					if (OwnDashSamples == 0)
					{
						OwnDashFirstLocation = DashNow;
						if (bHadLocalPreviousTick && LocalPreviousTime >= 0.0)
						{
							const float WallGap = static_cast<float>(NowWall - LocalPreviousTime);
							const float SampleGap = FMath::Max3(DeltaSeconds, WallGap, LocalPreviousDelta);
							const float StepLimit = DashTravelLimitForGap(SampleGap);
							const float DashStep = FVector::Dist(LocalPreviousLocation, DashNow);
							if (DashStep > OwnDashMaxStep)
							{
								OwnDashMaxStep = DashStep;
								OwnDashMaxStepFrom = LocalPreviousLocation;
								OwnDashMaxStepLocation = DashNow;
								OwnDashMaxStepFrame = DeltaSeconds;
								OwnDashMaxStepGap = SampleGap;
								OwnDashMaxStepLimit = StepLimit;
								OwnDashMaxStepSample = OwnDashSamples;
							}
							if (DashStep > StepLimit)
							{
								++OwnDashJumpSamples;
								UE_LOG(LogAetherwakeEmpires, Warning,
									TEXT("Client dash jump %.1f cm on sample %d after %.3f s since the last sample (%.3f s frame), from %s to %s (limit %.1f cm)."),
									DashStep, OwnDashSamples, SampleGap, DeltaSeconds, *LocalPreviousLocation.ToCompactString(),
									*DashNow.ToCompactString(), StepLimit);
							}
						}
					}
					else
					{
						// A slow frame is not a teleport: allow the distance the dash can cover
						// since the last dash sample at 1200 cm/s (above the dash speed). Scale each
						// sample by its own gap, so a slow frame cannot raise the limit for a later step.
						const float WallGap = OwnDashLastSampleTime >= 0.0f
							? static_cast<float>(NowWall - OwnDashLastSampleTime) : DeltaSeconds;
						const float SampleGap = FMath::Max3(DeltaSeconds, WallGap, OwnDashLastSampleFrameDelta);
						const float StepLimit = DashTravelLimitForGap(SampleGap);
						const float DashStep = FVector::Dist(OwnDashLastLocation, DashNow);
						if (DashStep > OwnDashMaxStep)
						{
							OwnDashMaxStep = DashStep;
							OwnDashMaxStepFrom = OwnDashLastLocation;
							OwnDashMaxStepLocation = DashNow;
							OwnDashMaxStepFrame = DeltaSeconds;
							OwnDashMaxStepGap = SampleGap;
							OwnDashMaxStepLimit = StepLimit;
							OwnDashMaxStepSample = OwnDashSamples;
						}
						if (DashStep > StepLimit)
						{
							++OwnDashJumpSamples;
							UE_LOG(LogAetherwakeEmpires, Warning,
								TEXT("Client dash jump %.1f cm on sample %d after %.3f s since the last sample (%.3f s frame), from %s to %s (limit %.1f cm)."),
								DashStep, OwnDashSamples, SampleGap, DeltaSeconds, *OwnDashLastLocation.ToCompactString(),
								*DashNow.ToCompactString(), StepLimit);
						}
					}
					OwnDashLastLocation = DashNow;
					OwnDashLastSampleTime = NowWall;
					OwnDashLastSampleFrameDelta = DeltaSeconds;
					++OwnDashSamples;

			}
			if (bSawOwnDash && OwnDashLandingWorldTime < 0.0f
				&& (!LocalCover || LocalCover->GetCoverState() != ESRCoverState::CoverToCover))
			{
				OwnDashLandingWorldTime = Local->GetWorld() ? Local->GetWorld()->GetTimeSeconds() : -1.0f;
			}

			const FVector VaultStand = Vault->GetCoverOrigin() + Vault->GetCoverNormal() * 150.0f;

			// Blocked-dash case: find the board that enters the lane during the dash, and keep the
			// closest gap, so passing through it would show up.
			if (Local && (ClientMovePhase == 11 || ClientMovePhase == 12))
			{
				if (!OwnBlockBoard.IsValid())
				{
					for (TActorIterator<ASRShootTarget> It(Local->GetWorld()); It; ++It)
					{
						if (FVector::Dist2D(Local->GetActorLocation(), It->GetActorLocation()) < 400.0f)
						{
							OwnBlockBoard = *It;
							break;
						}
					}
				}
				if (OwnBlockBoard.IsValid())
				{
					const float Gap = FVector::Dist2D(Local->GetActorLocation(), OwnBlockBoard->GetActorLocation());
					OwnBlockMinGap = OwnBlockMinGap < 0.0f ? Gap : FMath::Min(OwnBlockMinGap, Gap);
				}
			}

			if (ClientMovePhase == 0)
			{
				if (SnapConfirmStartTime < 0.0f)
				{
					SnapConfirmStartTime = Elapsed;
				}
				// Leave cover only after the server has accepted the snap: its slot arrival is the
				// event, not a fixed delay from the press. Re-read the cover in phase 0 so a
				// prediction restored by the server's enter result is still recognised.
				const ASRCoverActor* SnapCoverNow = FindCoverByLabel(bWallSnapMode ? TEXT("Wall_D") : TEXT("High_B"));
				const bool bOnSnapCover = LocalCover && LocalCover->IsInCover()
					&& SnapCoverNow && LocalCover->GetCurrentCover() == SnapCoverNow;
				if (bOnSnapCover)
				{
					bClientSnapSeen = true;
				}
				const bool bSnapAccepted = bClientSnapSeen && bOnSnapCover && SRIsCoverConfirmed(LocalCover);
				if (!bSnapAccepted && Elapsed - SnapConfirmStartTime > 5.0f)
				{
					SetLocalKey(EKeys::W, false);
					SetLocalKey(EKeys::SpaceBar, false);
					Check(false, TEXT("client snap confirmation arrives"),
						FString::Printf(TEXT("no server confirmation after %.1f s: in cover %s, on snap cover %s, confirmed %s, state %d"),
							Elapsed - SnapConfirmStartTime,
							LocalCover && LocalCover->IsInCover() ? TEXT("yes") : TEXT("no"),
							bOnSnapCover ? TEXT("yes") : TEXT("no"),
							LocalCover && SRIsCoverConfirmed(LocalCover) ? TEXT("yes") : TEXT("no"),
							LocalCover ? static_cast<int32>(LocalCover->GetCoverState()) : -1));
					Finish();
					return;
				}
				if (!bSnapAccepted && !bOnSnapCover && Elapsed - ClientMoveTime > 0.5f)
				{
					// The predicted snap was dropped or refused. Start the snap attempt again.
					SetLocalKey(EKeys::W, false);
					SetLocalKey(EKeys::SpaceBar, false);
					bClientSnapChecked = false;
					bClientSnapSeen = false;
					PredictedSlot = INDEX_NONE;
					ClientSnapPhase = 0;
					ClientSnapTime = Elapsed;
					ClientMoveTime = Elapsed;
				}
									if (bSnapAccepted)
					{
						// Leave cover first. W and Shift must not be pressed in the same frame as
					// Space: the sprint action can run before the cover action, see the pawn still
					// in cover with no move direction, and drop the press. The pawn then walks
					// instead of sprinting, so the slide start is not reliable.
											SetLocalKey(EKeys::SpaceBar, true);
						SpaceKeyUpTime = Elapsed + SpaceHoldSeconds;
						if (AController* Controller = Local->GetController())
						{
							Controller->SetControlRotation(FRotator(0.0f, 90.0f, 0.0f));
						}
						CoverExitStartTime = Elapsed;
						ClientMoveTime = Elapsed;
						ClientMovePhase = 2;
				}
			}
				else if (ClientMovePhase == 2)
				{
					const bool bStillInCover = LocalCover && LocalCover->IsInCover();
											if (!bStillInCover)
						{
							// Press W first and Shift a moment later, so the sprint action cannot run
						// before the cover exit state has fully cleared on this client.
						SetLocalKey(EKeys::W, true);
						ClientMoveTime = Elapsed;
						SlideApproachStartTime = Elapsed;
						SlidePrimeTime = Elapsed;
						bSlideShiftPending = true;
						ClientMovePhase = 1;
					}
											else if (SpaceKeyUpTime < 0.0f
							&& Elapsed - CoverExitStartTime > CoverExitTimeoutSeconds)
						{
							FailLocalSlide(Local, TEXT("cover exit did not happen"));
						}
				}
				else if (ClientMovePhase == 1)
				{
					if (bSlideShiftPending && Elapsed - SlidePrimeTime > SlideKeyDownDelaySeconds)
					{
						SetLocalKey(EKeys::LeftShift, true);
						bSlideShiftPending = false;
						SlidePrimeTime = Elapsed;
						if (bSnapSlideRaceMode && !bRaceSprintScheduled)
						{
							if (USRMarineTestComponent* RaceTest = Local->FindComponentByClass<USRMarineTestComponent>())
							{
								RaceTest->ScheduleDelayedSprintRaceUpdate();
								bRaceSprintScheduled = true;
							}
						}
					}
					if (Elapsed - SlideApproachStartTime >= SlideApproachTimeoutSeconds)
					{
						FailLocalSlide(Local, TEXT("sprint did not reach slide speed"));
					}
											else if (Elapsed - SlidePrimeTime > SlideKeyDownDelaySeconds
							&& IsLocalSlideReady(Local))
					{
						SlidePressStartTime = Elapsed;
						SlideKeyTime = Elapsed;
						SlideKeyLatencyTime = SRCoverObserverMarineTest(Local)->GetTestStartLatencyTime();
						RaceSlideKeyTime = Elapsed;
						bRaceSprintKeptAtSlideKey = Local->IsSprinting();
						RaceSprintKeySpeed = Local->GetVelocity().Size2D();
						bSlideRetryKeyUp = false;
						PressStartKey(EKeys::LeftControl);
						ClientMoveTime = Elapsed;
						ClientMovePhase = 3;
					}
				}
				else if (ClientMovePhase == 3 && !bStartKeyPending)
				{
					if (OwnSlideLatency >= 0.0f && !Local->IsSliding())
					{
						OwnSlideDistance = FVector::Dist2D(OwnSlideStart, Local->GetActorLocation());
						SetLocalKey(EKeys::LeftControl, false);
						SetLocalKey(EKeys::LeftShift, false);
						// Keep W held for a short walk after the slide, so the host can check that
						// the server copy accepts owner movement as soon as its slide ends.
						bPostSlideWalkActive = true;
						PostSlideWalkStart = Elapsed;
						ClientMovePhase = 4;
					}
					else if (!Local->IsSliding() && OwnSlideLatency < 0.0f)
					{
						if (Elapsed - SlidePressStartTime >= SlideStartTimeoutSeconds)
						{
							FailLocalSlide(Local, TEXT("slide key did not start the slide"));
						}
													if (!bSlideRetryKeyUp && Elapsed - SlideKeyTime > SlideKeyUpHoldSeconds)
							{
								SetLocalKey(EKeys::LeftControl, false);
								bSlideRetryKeyUp = true;
								SlidePrimeTime = Elapsed;
							}
							else if (bSlideRetryKeyUp && Elapsed - SlidePrimeTime > SlideKeyDownDelaySeconds
								&& IsLocalSlideReady(Local))
							{
								SetLocalKey(EKeys::LeftControl, true);
								bSlideRetryKeyUp = false;
								SlideKeyTime = Elapsed;
								SlideKeyLatencyTime = SRCoverObserverMarineTest(Local)->GetTestStartLatencyTime();
								UE_LOG(LogAetherwakeEmpires, Log, TEXT("[NetObserve] slide key re-pressed after %.3f s: speed %.1f cm/s, sprinting %s"),
									Elapsed - SlidePressStartTime, Local->GetVelocity().Size2D(), Local->IsSprinting() ? TEXT("yes") : TEXT("no"));
							}
					}
				}
			else if (ClientMovePhase == 4)
			{
				if (bPostSlideWalkActive)
				{
					if (Elapsed - PostSlideWalkStart >= 0.35f)
					{
						SetLocalKey(EKeys::W, false);
						bPostSlideWalkActive = false;
						ClientMoveTime = Elapsed;
					}
				}
				else if (FVector::Dist2D(Local->GetActorLocation(), VaultStand) < 150.0f)
				{
					// The host put this pawn in front of the vaultable crate. Enter cover with real
					// keys, then press Space again only after the cover state is present and the
					// first Space press has been released.
					VaultKeyTime = -1.0f;
					VaultAttemptTime = Elapsed;
					FaceCoverAndEnter(Vault);
					SpaceKeyUpTime = Elapsed + 0.15f;
					ClientMoveTime = Elapsed;
					ClientMovePhase = 5;
				}
			}
			else if (ClientMovePhase == 5)
			{
				const bool bInVaultCover = LocalCover && LocalCover->IsInCover()
					&& LocalCover->GetCurrentCover() == Vault;
				if (bInVaultCover && SpaceKeyUpTime < 0.0f && Elapsed - ClientMoveTime > 0.15f
					&& (SpaceReleaseTime < 0.0f || Elapsed - SpaceReleaseTime > 0.03f))
				{
					SetLocalKey(EKeys::W, false);
					VaultKeyTime = SRCoverObserverMarineTest(Local)->GetTestStartLatencyTime();
					PressStartKey(EKeys::SpaceBar);
					ClientMoveTime = Elapsed;
					ClientMovePhase = 6;
				}
				else if (!bInVaultCover && Elapsed - ClientMoveTime > 0.4f
					&& SpaceKeyUpTime < 0.0f)
				{
					// The enter-cover press did not take. Release Space before pressing it again.
					SetLocalKey(EKeys::W, true);
					SetLocalKey(EKeys::SpaceBar, true);
					SpaceKeyUpTime = Elapsed + 0.15f;
					ClientMoveTime = Elapsed;
				}
			}
			else if (ClientMovePhase == 6 && !bStartKeyPending)
			{
				const bool bInVaultCover = LocalCover && LocalCover->IsInCover()
					&& LocalCover->GetCurrentCover() == Vault;
				if (bCurrentlyVaulting)
				{
					ClientMoveTime = Elapsed;
					ClientMovePhase = 7;
				}
				else if (Elapsed - VaultAttemptTime > 1.5f)
				{
					// No vault state after the retries. Record the miss and move on.
					const FVector FaceCentre = Vault->GetCoverOrigin() + Vault->GetCoverNormal() * (Vault->CoverDepth * 0.5f);
					OwnVaultLanding = Local->GetActorLocation();
					OwnVaultOffset = FVector::DotProduct(OwnVaultLanding - FaceCentre, Vault->GetCoverNormal());
					bOwnVaultSeen = false;
					bOwnVaultDone = true;
					bOwnDashSpotReported = false;
					SetLocalKey(EKeys::W, false);
					SetLocalKey(EKeys::SpaceBar, false);
					ClientMoveTime = Elapsed;
					ClientMovePhase = 8;
				}
				else if (!bInVaultCover && Elapsed - ClientMoveTime > 0.35f && SpaceKeyUpTime < 0.0f)
				{
					SetLocalKey(EKeys::W, true);
					SetLocalKey(EKeys::SpaceBar, true);
					SpaceKeyUpTime = Elapsed + 0.15f;
					ClientMoveTime = Elapsed;
					ClientMovePhase = 5;
				}
				else if (Elapsed - ClientMoveTime > 0.35f && SpaceKeyUpTime < 0.0f)
				{
					VaultKeyTime = SRCoverObserverMarineTest(Local)->GetTestStartLatencyTime();
					PressStartKey(EKeys::SpaceBar);
					ClientMoveTime = Elapsed;
				}
			}
			else if (ClientMovePhase == 7)
			{
				const bool bLanded = bSawLocalVaulting && !bCurrentlyVaulting;
				const bool bVaultMissed = !bSawLocalVaulting && Elapsed - VaultAttemptTime > 1.5f;
				if (bLanded || bVaultMissed)
				{
					SetLocalKey(EKeys::W, false);
					SetLocalKey(EKeys::SpaceBar, false);
					const FVector FaceCentre = Vault->GetCoverOrigin() + Vault->GetCoverNormal() * (Vault->CoverDepth * 0.5f);
					OwnVaultLanding = Local->GetActorLocation();
					OwnVaultOffset = FVector::DotProduct(OwnVaultLanding - FaceCentre, Vault->GetCoverNormal());
					bOwnVaultSeen = bSawLocalVaulting;
					bOwnVaultDone = true;
					bOwnDashSpotReported = false;
					VaultAttemptTime = -1.0f;
					ClientMoveTime = Elapsed;
					ClientMovePhase = 8;
				}
			}
			else if (ClientMovePhase == 8)
			{
				// The host teleports this pawn in front of the far cover and then watches for the dash.
				// Start only when the host says it is watching, so a change to its prepare step cannot
				// make this client dash while the host looks elsewhere.
				ASRCoverActor* DashStartCover = FindCoverByLabel(TEXT("C2C_G"));
				const bool bHostWatching = SRCoverObserverMarineTest(Local)->IsTestDashWatching();
				const float StandSpeed = Local->GetVelocity().Size2D();
				// Stand on the spot the host sends: 150 cm in front of the dash cover. The watch flag
				// alone can arrive before the spot does, so the position is part of the condition.
				const FVector StandSpot = DashStartCover
					? DashStartCover->GetCoverOrigin() + DashStartCover->GetCoverNormal() * 150.0f
					: FVector::ZeroVector;
				const float SpotDistance = DashStartCover
					? FVector::Dist2D(Local->GetActorLocation(), StandSpot) : -1.0f;
				const bool bOnSpot = SpotDistance >= 0.0f && SpotDistance < 40.0f && StandSpeed < 20.0f;
				if (bOnSpot && !bOwnDashSpotReported)
				{
					bOwnDashSpotReported = true;
					const int32 PlacementTry = SRCoverObserverMarineTest(Local)->GetTestDashLastPlacementAttempt();
					if (USRMarineTestComponent* LocalTest = Local->FindComponentByClass<USRMarineTestComponent>())
					{
						LocalTest->Server_TestDashReady(PlacementTry);
					}
				}
				if (bHostWatching && bOnSpot)
				{
					FaceCoverAndEnter(DashStartCover);
					ClientMoveTime = Elapsed;
					ClientMovePhase = 9;
				}
				else if (Elapsed - ClientMoveTime > 5.0f)
				{
					SetLocalKey(EKeys::W, false);
					SetLocalKey(EKeys::SpaceBar, false);
					Check(false, TEXT("client dash setup is ready"),
						FString::Printf(TEXT("not ready after %.1f s: host watching %s, on spot %s, %.1f cm from the stand spot, speed %.1f cm/s, placement try %d"),
							Elapsed - ClientMoveTime, bHostWatching ? TEXT("yes") : TEXT("no"),
							bOnSpot ? TEXT("yes") : TEXT("no"), SpotDistance, StandSpeed,
							SRCoverObserverMarineTest(Local)->GetTestDashLastPlacementAttempt()));
					Finish();
					return;
				}
			}
			else if (ClientMovePhase == 9)
			{
				// Do not press Shift until the server confirms the cover entry and its slot, or the
				// key is lost or refused while the enter-cover round trip is still in flight.
				const bool bInCover = LocalCover && LocalCover->IsInCover();
				if (bInCover && OwnCoverEntryWorldTime < 0.0f && SRCoverObserverMarineTest(Local)->GetTestLocalDashPlacementTime() >= 0.0f)
				{
					OwnCoverEntryWorldTime = Local->GetWorld() ? Local->GetWorld()->GetTimeSeconds() : -1.0f;
				}
				const bool bSlotReady = bInCover && LocalCover->GetCurrentCover()
					&& LocalCover->GetCurrentSlot().Index != INDEX_NONE
					&& LocalCover->GetCurrentCover()->IsSlotOccupied(LocalCover->GetCurrentSlot().Index);
				// The server's own confirmation must arrive too, or a lagged press is refused.
				const bool bConfirmed = bSlotReady && SRIsCoverConfirmed(LocalCover);
				if (bConfirmed)
				{
					SetLocalKey(EKeys::SpaceBar, false);
					if (AController* Controller = Local->GetController())
					{
						Controller->SetControlRotation(FRotator::ZeroRotator);
					}
					ClientMoveTime = Elapsed;
					ClientMovePhase = 10;
				}
				else if (Elapsed - ClientMoveTime > 5.0f)
				{
					SetLocalKey(EKeys::W, false);
					SetLocalKey(EKeys::SpaceBar, false);
					Check(false, TEXT("client dash cover entry is confirmed"),
						FString::Printf(TEXT("no server confirmation after %.1f s: in cover %s, slot ready %s, confirmed %s, cover %s, state %d"),
							Elapsed - ClientMoveTime, bInCover ? TEXT("yes") : TEXT("no"),
							bSlotReady ? TEXT("yes") : TEXT("no"),
							LocalCover && SRIsCoverConfirmed(LocalCover) ? TEXT("yes") : TEXT("no"),
							LocalCover && LocalCover->GetCurrentCover()
								? *LocalCover->GetCurrentCover()->GetActorNameOrLabel() : TEXT("none"),
							LocalCover ? static_cast<int32>(LocalCover->GetCoverState()) : -1));
					Finish();
					return;
				}
			}
			else if (ClientMovePhase == 10 && Elapsed - ClientMoveTime > 0.15f)
			{
									OwnDashStart = Local->GetActorLocation();
					OwnShiftTime = SRCoverObserverMarineTest(Local)->GetTestStartLatencyTime();
					PressStartKey(EKeys::LeftShift);
					OwnShiftWorldTime = Local->GetWorld() ? Local->GetWorld()->GetTimeSeconds() : -1.0f;
				ClientMoveTime = Elapsed;
				ClientMovePhase = 11;
			}
			else if (ClientMovePhase == 11 && !bStartKeyPending && Elapsed - ClientMoveTime > 0.1f)
			{
				// Optional one long frame in the middle of the dash, like a slow client.
				if (!bStallApplied)
				{
					bStallApplied = true;
					int32 StallMs = 0;
					if (FParse::Value(FCommandLine::Get(), TEXT("SRStall="), StallMs) && StallMs > 0)
					{
						FPlatformProcess::Sleep(StallMs / 1000.0f);
					}
				}
				// Ground-dash case: the client spawns the same ramp and step at the same offsets
				// from its own dash start, so its sweep sees the same geometry as the server copy.
				// It must appear after the dash check, or the path check refuses the dash.
				if (!bGroundPropsSpawned)
				{
					bGroundPropsSpawned = true;
					if (FParse::Param(FCommandLine::Get(), TEXT("SRGroundDash")))
					{
						SpawnGroundProps(OwnDashStart);
					}
				}
				// Client-blocker case: the blocker exists on this client only. The server never
				// sees it, so only this copy hits it; the server copy must stop on this copy's
				// report of the stop point.
				if (!bClientBoardSpawned)
				{
					bClientBoardSpawned = true;
					if (FParse::Param(FCommandLine::Get(), TEXT("SRClientBlock")) && GetWorld())
					{
						// Matches the server's board: 260 cm ahead of the tall-wall C2C_G slot start.
						const FVector Ahead = OwnDashStart + FVector(260.0f, 0.0f, 0.0f);
						FActorSpawnParameters SpawnParams;
						SpawnParams.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
						ASRShootTarget* Board = GetWorld()->SpawnActor<ASRShootTarget>(ASRShootTarget::StaticClass(),
							FTransform(FRotator::ZeroRotator, FVector(Ahead.X, Ahead.Y, 0.0f)), SpawnParams);
						if (Board)
						{
							Board->SetReplicates(false);
						}
					}
				}
				// The dash start is timed from the Shift press in the cover tick, not sampled once
				// at 0.1 s: an input press can reach the cover component a frame later.
				ClientMoveTime = Elapsed;
				ClientMovePhase = 12;
			}
			else if (ClientMovePhase == 12 && bSawOwnDash && LocalCover && LocalCover->GetCoverState() == ESRCoverState::None
				&& !SRGetDashBlockStop(LocalCover).IsNearlyZero())
			{
									// The dash stopped on a blocker or on the step. Let go of the keys at once, or the
					// held W key walks the pawn on past the stop before the landing is read.
					if (USRMarineTestComponent* LocalTest = Local->FindComponentByClass<USRMarineTestComponent>())
					{
						// Test only: a blocker that only this client sees must also stop the server copy.
						LocalTest->Server_TestDashStop(SRGetDashBlockStop(LocalCover));
					}
					SetLocalKey(EKeys::W, false);
				SetLocalKey(EKeys::LeftShift, false);
				OwnDashLanding = Local->GetActorLocation();
				OwnDashDistance = FVector::Dist2D(OwnDashStart, OwnDashLanding);
				bOwnDashArrived = false;
				OwnBlockFinalGap = OwnBlockBoard.IsValid()
					? FVector::Dist2D(OwnDashLanding, OwnBlockBoard->GetActorLocation()) : -1.0f;
				bOwnDashDone = true;
				ClientMovePhase = 13;
			}
			else if (ClientMovePhase == 12 && Elapsed - ClientMoveTime > 1.4f)
			{
				SetLocalKey(EKeys::W, false);
				SetLocalKey(EKeys::LeftShift, false);
				OwnDashLanding = Local->GetActorLocation();
				OwnDashDistance = FVector::Dist2D(OwnDashStart, OwnDashLanding);
				const ASRCoverActor* ArrivedCover = LocalCover ? LocalCover->GetCurrentCover() : nullptr;
				// The landing pose is compared with the server's copy at the end of the run.
				bOwnDashArrived = LocalCover && LocalCover->IsInCover() && ArrivedCover
					&& ArrivedCover->GetActorNameOrLabel().Contains(TEXT("Low_A"));
				OwnBlockFinalGap = OwnBlockBoard.IsValid()
					? FVector::Dist2D(OwnDashLanding, OwnBlockBoard->GetActorLocation()) : -1.0f;
				bOwnDashDone = true;
				ClientMovePhase = 13;
			}
		}
	}

	// Fire this client's own rifle. The server owns the ammo, so a drop on this copy
	// proves Server_SetFiring reached the server over the connection.
	if (bSawDashArrival && bClientSnapChecked && !bOwnFireDone)
	{
		ASRMarineCharacter* Local = FindLocalMarine();
		ASRWeaponBase* Weapon = Local ? Local->GetEquippedWeapon() : nullptr;
		if (Local && Weapon)
		{
			// Sample the aim pitch every frame during the burst, so the check can read each
			// step of the kick curve and not only its total.
			if (OwnFirePhase == 1 || OwnFirePhase == 2)
			{
				const float PitchNow = Local->GetControlRotation().Pitch;
				const float KickStep = FRotator::NormalizeAxis(PitchNow - OwnLastPitch);
				const float SinceStart = FRotator::NormalizeAxis(PitchNow - OwnPitchBefore);
				OwnKickPitches.Add(SinceStart);
				OwnKickWallTimes.Add(NowWall);
				OwnKickFrameDeltas.Add(DeltaSeconds);

				OwnLastPitch = PitchNow;
			}

			if (OwnFirePhase == 0)
			{
				OwnAmmoBefore = Weapon->GetCurrentAmmo();
				OwnPitchBefore = Local->GetControlRotation().Pitch;
				OwnLastPitch = OwnPitchBefore;
				OwnKickPitches.Reset();
				OwnKickWallTimes.Reset();
				OwnKickFrameDeltas.Reset();
				OwnFirePressTime = Elapsed;
				OwnFirePressWallTime = NowWall;
				OwnFirePressFrameDelta = DeltaSeconds;
				SetLocalKey(EKeys::LeftMouseButton, true);
				OwnFireTime = Elapsed;
				OwnFirePhase = 1;
			}
			else if (OwnFirePhase == 1 && Elapsed - OwnFireTime > 0.6f)
			{
				SetLocalKey(EKeys::LeftMouseButton, false);
				OwnFireReleaseTime = Elapsed;
				OwnFireReleaseWallTime = NowWall;
				OwnFireTime = Elapsed;
				OwnFirePhase = 2;
			}
			else if (OwnFirePhase == 2 && Elapsed - OwnFireTime > 0.4f)
			{
				// Read the final pitch and the kick count in the same window, after the last
				// kick has had time to arrive, so a late shot cannot split the two numbers.
				// Read the ammo and the pitch in the same tick, so both numbers cover the same
				// window. The ammo lives on the server, so it may still be one shot behind.
				OwnAmmoAfterFire = Weapon->GetCurrentAmmo();
				bOwnFireDropped = OwnAmmoAfterFire < OwnAmmoBefore - 1;
				OwnPitchAfter = Local->GetControlRotation().Pitch;
				const float Rise = FRotator::NormalizeAxis(OwnPitchAfter - OwnPitchBefore);


				// Read the curve one step at a time. A burst with the right total rise but a
				// wrong single step must fail. A step may hold more than one shot only when the
				// frame gap to the previous sample was long enough to hide that many shots.
				const USRTunables& Settings = USRTunables::Get();
				const float PerShot = FMath::Max(0.01f, Settings.RecoilPitchDegrees);
				const float ShotInterval = 60.0f / FMath::Max(1.0f, Settings.RifleRoundsPerMinute);
				const int32 MaxBurstShots = FMath::Max(1, FMath::CeilToInt(FMath::Max(OwnFireReleaseTime - OwnFirePressTime, 0.0f) / ShotInterval) + 1);
				OwnKickShots = 0;
				OwnKickMaxGap = 0.0f;
				OwnKickMaxGapShots = 0;
				OwnKickBadSteps.Reset();
				bOwnKickPerShot = OwnKickPitches.Num() > 0;
				float PreviousKick = 0.0f;
				double PreviousWall = OwnFirePressWallTime;
				float PreviousFrameDelta = OwnFirePressFrameDelta;
				for (int32 Index = 0; Index <= OwnKickPitches.Num(); ++Index)
				{
					const bool bTail = Index == OwnKickPitches.Num();
					const float PointPitch = bTail ? Rise : OwnKickPitches[Index];
					const double PointWall = bTail ? FMath::Max(OwnFireReleaseWallTime, PreviousWall)
						: OwnKickWallTimes[Index];
					const float PointFrameDelta = bTail ? PreviousFrameDelta : OwnKickFrameDeltas[Index];
					const float StepSize = PointPitch - PreviousKick;
					// Use wall time and both frame deltas, so a slow frame or a hitch is not read
					// as a wrong single kick step. The tolerance itself is unchanged.
					const float Gap = FMath::Max3(static_cast<float>(PointWall - PreviousWall),
						PointFrameDelta, PreviousFrameDelta);
					// A slow frame merges the shots of its gap into one step. A gap of G seconds can
					// hide at most ceil(G / interval) shots; a long gap (two intervals or more, as a
					// stall leaves) also holds the shot on each edge, so it allows one more. The cap is
					// the whole burst, so a long stall never fails a good curve.
					const int32 GapShots = FMath::CeilToInt(Gap / ShotInterval);
					const int32 MostShots = FMath::Clamp(GapShots + (Gap >= 2.0f * ShotInterval ? 1 : 0), 1, MaxBurstShots);
					if (Gap > OwnKickMaxGap)
					{
						OwnKickMaxGap = Gap;
						OwnKickMaxGapShots = MostShots;
					}
					const int32 StepShots = FMath::RoundToInt(StepSize / PerShot);
					const float Tolerance = 0.2f + 0.02f * (MostShots - 1);
					const bool bStepOk = StepShots >= 0 && StepShots <= MostShots
						&& FMath::Abs(StepSize - StepShots * PerShot) <= Tolerance;
					if (!bStepOk)
					{
						bOwnKickPerShot = false;
						OwnKickBadSteps += FString::Printf(TEXT("%s%.2f deg over %.2f s"),
							OwnKickBadSteps.IsEmpty() ? TEXT("") : TEXT(", "), StepSize, Gap);
					}
					OwnKickShots += StepShots;
					PreviousKick = PointPitch;
					PreviousWall = PointWall;
					PreviousFrameDelta = PointFrameDelta;
				}

				// A burst that produced no kick at all is not a match: zero shots times the per-shot
				// kick is zero, which would otherwise pass every step.
				bOwnKickPerShot = bOwnKickPerShot && OwnKickShots > 0;
				bOwnPitchRose = Rise >= 1.0f;
				OwnAmmoAtRelease = Weapon->GetCurrentAmmo();
				OwnFireTime = Elapsed;
				OwnFirePhase = 3;
			}
			else if (OwnFirePhase == 3)
			{
				const int32 AmmoNow = Weapon->GetCurrentAmmo();
				if (AmmoNow != OwnAmmoAtRelease && Elapsed - OwnFireReleaseTime < 0.8f)
				{
					// The stop RPC can arrive late at high lag; allow a queued shot to land,
					// then require a stable ammo reading after it.
					OwnAmmoAtRelease = AmmoNow;
					OwnFireTime = Elapsed;
				}
				else if (Elapsed - OwnFireTime > 0.5f)
				{
					bOwnFireStopped = AmmoNow == OwnAmmoAtRelease;
					bOwnFireDone = true;
				}
				else if (Elapsed - OwnFireReleaseTime > 1.5f)
				{
					bOwnFireStopped = false;
					bOwnFireDone = true;
				}
			}
		}
	}

	// The server refuses a predicted snap when every slot is taken. The client must drop
	// that prediction and end outside cover, like the server's copy.
	if (bOwnDashDone && bOwnFireDone && !bClientRejectDone)
	{
		ASRMarineCharacter* Local = FindLocalMarine();
		ASRCoverActor* RejectCover = FindCoverByLabel(TEXT("C2C_G"));
		USRCoverComponent* LocalCover = Local ? Local->GetCoverComponent() : nullptr;
		if (!Local || !RejectCover || !LocalCover)
		{
			bClientRejectDone = true;
			ClientRejectDetail = TEXT("the pawn or the cover is missing");
		}
		else
		{
			if (ClientRejectStartTime < 0.0f)
			{
				ClientRejectStartTime = Elapsed;
			}
			const FVector Stand = RejectCover->GetCoverOrigin() + RejectCover->GetCoverNormal() * 150.0f;
			if (ClientRejectPhase == 0 && FVector::Dist2D(Local->GetActorLocation(), Stand) < 150.0f)
			{
				if (!bClientRejectAtStand)
				{
					bClientRejectAtStand = true;
					ClientRejectStartTime = Elapsed;
				}
				if (LocalCover->IsInCover())
				{
					// Exit the cover from the previous dash directly. A Space tap can vault that
					// old cover first, which starts a scripted move and skips this snap test.
					if (Elapsed - ClientRejectTime > 0.35f)
					{
						LocalCover->ExitCover();
						ClientRejectTime = Elapsed;
					}
				}
				else
				{
					FaceCoverAndEnter(RejectCover);
					bClientRejectTried = true;
					ClientRejectTime = Elapsed;
					ClientRejectPhase = 1;
				}
			}

			if (ClientRejectPhase >= 1 && ClientRejectPhase <= 2 && LocalCover->IsInCover())
			{
				bClientRejectPredicted = true;
			}

			if (ClientRejectPhase == 1 && Elapsed - ClientRejectTime > 0.15f)
			{
				SetLocalKey(EKeys::SpaceBar, false);
				ClientRejectPhase = 2;
			}
			else if (ClientRejectPhase == 2 && bClientRejectPredicted && !LocalCover->IsInCover())
			{
				SetLocalKey(EKeys::W, false);
				const FVector FaceCentre = RejectCover->GetCoverOrigin() + RejectCover->GetCoverNormal() * (RejectCover->CoverDepth * 0.5f);
				const float FromFace = FVector::DotProduct(Local->GetActorLocation() - FaceCentre, RejectCover->GetCoverNormal());
				bClientRejectNotInCover = !LocalCover->IsInCover() && LocalCover->GetCurrentCover() == nullptr;
				ClientRejectDetail = FString::Printf(TEXT("state=%d, cover=%s, %.1f cm from the face"),
					static_cast<int32>(LocalCover->GetCoverState()),
					LocalCover->GetCurrentCover() ? *LocalCover->GetCurrentCover()->GetActorNameOrLabel() : TEXT("none"),
					FromFace);
				bClientRejectDone = true;
				ClientRejectPhase = 3;
			}
			const float RejectTimeout = bClientRejectAtStand ? 5.0f : 15.0f;
			if (!bClientRejectDone && Elapsed - ClientRejectStartTime > RejectTimeout)
			{
				SetLocalKey(EKeys::W, false);
				SetLocalKey(EKeys::SpaceBar, false);
				if (!bClientRejectTried)
				{
					ClientRejectDetail = FString::Printf(
						TEXT("the client never reached or entered the refused-snap cover: %.1f cm from the stand spot"),
						FVector::Dist2D(Local->GetActorLocation(), Stand));
				}
				else if (bClientRejectPredicted && LocalCover->IsInCover())
				{
					const FVector FaceCentre = RejectCover->GetCoverOrigin() + RejectCover->GetCoverNormal() * (RejectCover->CoverDepth * 0.5f);
					ClientRejectDetail = FString::Printf(
						TEXT("the server never cleared the refused snap: local cover %s, state %d, %.1f cm from the face"),
						LocalCover->GetCurrentCover() ? *LocalCover->GetCurrentCover()->GetActorNameOrLabel() : TEXT("none"),
						static_cast<int32>(LocalCover->GetCoverState()),
						FVector::DotProduct(Local->GetActorLocation() - FaceCentre, RejectCover->GetCoverNormal()));
				}
				else
				{
					ClientRejectDetail = FString::Printf(
						TEXT("the local refused snap never entered cover: in cover %s, state %d"),
						LocalCover->IsInCover() ? TEXT("yes") : TEXT("no"),
						static_cast<int32>(LocalCover->GetCoverState()));
				}
				ClientRejectDetail += FString::Printf(TEXT(" after %.1f s"), Elapsed - ClientRejectStartTime);
				bClientRejectNotInCover = false;
				bClientRejectDone = true;
				bClientRejectTimedOut = true;
				ClientRejectPhase = 3;
			}
		}

		if (bClientRejectDone && !bClientRejectChecked)
		{
			bClientRejectChecked = true;
			Check(bClientRejectPredicted, TEXT("client predicts the refused snap"),
				bClientRejectPredicted ? TEXT("the local snap ran before the server answered") : TEXT("the client never entered cover locally"));
			Check(bClientRejectTried && bClientRejectNotInCover, TEXT("client drops the refused snap"),
				ClientRejectDetail);
			if (bClientRejectTimedOut)
			{
				Finish();
				return;
			}
		}
	}

	PreviousTickLocation = LastLocation;
	bHavePreviousLocation = true;

	const ASRMarineCharacter* FinishLocal = FindLocalMarine();

	// Tall wall case: done when the copy has snapped, held the crouch and stand-back, left,
	// and dashed from the tall wall to Cover_C2C_G.
	if (bTallCoverMode && bSawTallWall && bSawTallWallLeave && bTallWallCrouchDropped && bSawTallWallDashArrival)
	{
		Finish();
		return;
	}

	// Wait for the server's dash pose too, so the landing agreement can be checked.
	const bool bDashPoseReady = FinishLocal && SRCoverObserverMarineTest(FinishLocal)->HasTestServerDashPose();
	if (bHaveFirstSnap && bSawVaulting && bSawDashArrival && bSawTallWall && bSawTallWallDashArrival && bSawSlide && bSawHostFire && bSawHostDeath && bHostAmmoChecked && bClientSnapChecked && bOwnVaultDone && bOwnDashDone && bOwnFireDone && bClientRejectChecked && bDashPoseReady)
	{
		Finish();
		return;
	}

	if (Elapsed > 60.0f)
	{
		Finish();
	}
}

void ASRNetCoverObserver::UpdateRemoteVaultCapture(float Now)
{
	if (bRemoteVaultCaptureDone || RemoteVaultAnim.VaultStartTime < 0.0f)
	{
		return;
	}
	if (!RemoteVaultCaptureCamera.IsValid())
	{
		const ASRCoverActor* Vault = ResolveVaultCover();
		UWorld* World = GetWorld();
		if (!Vault || !World)
		{
			return;
		}
		const FVector Focus = Vault->GetCoverOrigin() + FVector(0.0f, 0.0f, 185.0f);
		const FVector Offset = Vault->GetCoverRight() * 500.0f + Vault->GetCoverNormal() * 40.0f + FVector(0.0f, 0.0f, 240.0f);
		const FVector CameraPos = Focus + Offset;
		FActorSpawnParameters Params;
		Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
		ACameraActor* Camera = World->SpawnActor<ACameraActor>(ACameraActor::StaticClass(),
			FTransform((Focus - CameraPos).Rotation(), CameraPos), Params);
		if (!Camera)
		{
			return;
		}
		Camera->GetCameraComponent()->SetFieldOfView(55.0f);
		if (APlayerController* PC = Cast<APlayerController>(UGameplayStatics::GetPlayerController(this, 0)))
		{
			PC->SetViewTarget(Camera);
		}
		RemoteVaultCaptureCamera = Camera;
	}
	// Take the frame only after the arc and the settle window, so the screenshot
	// readback hitch cannot hide the end of the arc from the animation sampler.
	if (RemoteVaultAnim.bSettled)
	{
		RequestRemoteVaultFrame(TEXT("NetCover_RemoteVaultIdle.png"), bShotRemoteVaultIdle);
	}
	if (bShotRemoteVaultIdle && !FScreenshotRequest::IsScreenshotRequested())
	{
		bRemoteVaultCaptureDone = true;
	}
}

void ASRNetCoverObserver::RequestRemoteVaultFrame(const TCHAR* FileName, bool& bDone)
{
	if (bDone || !GEngine || !GEngine->GameViewport || FScreenshotRequest::IsScreenshotRequested())
	{
		return;
	}
	bDone = true;
	const FString ShotPath = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / FileName);
	FScreenshotRequest::RequestScreenshot(ShotPath, false, false);
	UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[NetObserve] remote vault frame requested at %.2f s to %s"), Elapsed, *ShotPath);
}

void ASRNetCoverObserver::SampleVaultAnimation(ASRMarineCharacter* Copy, bool bVaulting, float Now,
	FSRClientVaultAnimationState& State)
{
	if (!Copy)
	{
		return;
	}
	const int32 PlayCount = Copy->GetVaultAnimationPlayCount();
	const bool bPlaying = Copy->IsVaultAnimationPlaying();
	if (State.PlayCountBefore < 0)
	{
		// Each copy starts with no vault animation, before its first vault in the test.
		State.PlayCountBefore = bVaulting ? 0 : PlayCount;
	}
	if (PlayCount > 0 && State.AssetName.IsEmpty())
	{
		State.AssetName = Copy->GetVaultAnimationAssetName();
		State.ClipName = Copy->GetVaultAnimationClipName();
	}
	if (bVaulting)
	{
		State.bVaultSeen = true;
		if (!State.bVaultActive)
		{
			State.bVaultActive = true;
			State.VaultStartTime = Now;
		}
	}
	else if (State.bVaultActive)
	{
		State.bVaultActive = false;
		State.ArcEndTime = Now;
	}

	// A reliable vault multicast and the cover state can arrive in either order under
	// lag and loss. Measure the clip from its own start and stop so a late start still
	// passes when the clip plays once for its full arc length.
	const bool bClipPlaying = PlayCount > 0 && bPlaying;
	if (bClipPlaying)
	{
		if (!State.bAnimationActive)
		{
			State.bAnimationActive = true;
			State.bAnimationSeen = true;
			State.AnimationStartTime = Now;
			State.bSettled = false;
		}
	}
	else if (State.bAnimationActive)
	{
		State.bAnimationActive = false;
		State.StoppedTime = Now;
	}

	if (State.bAnimationSeen && !State.bAnimationActive)
	{
		State.FinalPlayCount = PlayCount;
		State.bFinalPlaying = bPlaying;
		if (State.StoppedTime >= 0.0f)
		{
			State.bSettled = Now - State.StoppedTime >= VaultAnimationStopToleranceSeconds;
		}
	}
}

void ASRNetCoverObserver::SpawnGroundProps(const FVector& Lane)
{
	UStaticMesh* Cube = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
	if (!Cube || !GetWorld())
	{
		return;
	}
	// Same numbers as the server side: a ramp 160 cm long that rises 25 cm (8.9 degrees, so its
	// top face is a floor to the sweep), then a step with a vertical face 40 cm tall.
	// 60 cm ahead: the dash starts in the tall-wall slot of Cover_C2C_G, 60 cm closer to
	// Cover_Low_A than an ordinary low cover slot, so the lane keeps its place at Low_A.
	const float RampStartX = Lane.X + 60.0f;
	const float RampLength = 160.0f;
	const float RampRise = 25.0f;
	const float RampAngle = FMath::RadiansToDegrees(FMath::Atan2(RampRise, RampLength));
	const float RampEndX = RampStartX + RampLength;
	const float StepFaceX = RampEndX + 50.0f;
	FActorSpawnParameters SpawnParams;
	SpawnParams.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	const float HalfThick = 20.0f;
	const float Rad = FMath::DegreesToRadians(RampAngle);
	const FVector RampCentre((RampStartX + RampEndX) * 0.5f - HalfThick * FMath::Sin(Rad), Lane.Y,
		RampRise * 0.5f - HalfThick * FMath::Cos(Rad));
	if (AStaticMeshActor* Ramp = GetWorld()->SpawnActor<AStaticMeshActor>(AStaticMeshActor::StaticClass(),
		FTransform(FRotator(RampAngle, 0.0f, 0.0f), RampCentre), SpawnParams))
	{
		UStaticMeshComponent* Mesh = Ramp->GetStaticMeshComponent();
		Mesh->SetMobility(EComponentMobility::Movable);
		Mesh->SetStaticMesh(Cube);
		Ramp->SetActorScale3D(FVector(FMath::Sqrt(RampLength * RampLength + RampRise * RampRise) / 100.0f, 3.0f, 0.4f));
	}
	if (AStaticMeshActor* Step = GetWorld()->SpawnActor<AStaticMeshActor>(AStaticMeshActor::StaticClass(),
		FTransform(FRotator::ZeroRotator, FVector(StepFaceX + 50.0f, Lane.Y, 20.0f)), SpawnParams))
	{
		UStaticMeshComponent* Mesh = Step->GetStaticMeshComponent();
		Mesh->SetMobility(EComponentMobility::Movable);
		Mesh->SetStaticMesh(Cube);
		Step->SetActorScale3D(FVector(1.0f, 3.0f, 0.4f));
	}
}

void ASRNetCoverObserver::Finish()
{
	if (bFinished)
	{
		return;
	}
	bFinished = true;

	if (bHasPendingDashJump)
	{
		// A held step that never ended on a cover snap was a travel jump.
		MaxDashTravelStep = FMath::Max(MaxDashTravelStep, PendingDashJumpStep);
		bDashJumped = true;
		bHasPendingDashJump = false;
	}

	if (bOwnFireKeyDown)
	{
		SetLocalKey(EKeys::LeftMouseButton, false);
	}

	bool bSawFirst = false;
	for (const FString& Seen : SeenCovers)
	{
		if (Seen.Contains(FirstCoverLabel))
		{
			bSawFirst = true;
		}
	}

	const FString SeenList = SeenCovers.Num() > 0 ? FString::Join(SeenCovers, TEXT(" -> ")) : TEXT("none");

	if (bTallCoverMode)
	{
		// Tall-wall case: only the tall-wall snap, crouch, stand-back and leave are under test.
		CheckTallWall(SeenList);
		WriteReport();
		if (APlayerController* TallPC = UGameplayStatics::GetPlayerController(this, 0))
		{
			UKismetSystemLibrary::QuitGame(this, TallPC, EQuitPreference::Quit, false);
		}
		else
		{
			FPlatformMisc::RequestExit(false);
		}
		return;
	}

	Check(bSawFirst, TEXT("other player sees the cover snap"), FString::Printf(TEXT("covers seen: %s"), *SeenList));
	Check(bSawVaulting, TEXT("other player sees the vault"), FString::Printf(TEXT("Vaulting state seen: %s"), bSawVaulting ? TEXT("yes") : TEXT("no")));

	Check(VaultSamples >= 2, TEXT("vault path sampled every tick"),
		FString::Printf(TEXT("%d samples, from %s to %s"), VaultSamples,
			*VaultStartSample.ToCompactString(), *VaultEndSample.ToCompactString()));
	Check(!bVaultLeftBounds, TEXT("vault path stays inside the map bounds"),
		FString::Printf(TEXT("bounds: +-%.0f cm in X and Y, Z %.0f to %.0f"), MapHalfExtent, MapMinZ, MapMaxZ));
	Check(!bVaultJumped, TEXT("vault path has no teleport"),
		FString::Printf(TEXT("largest step %.1f cm after %.3f s since the last sample (limit %.0f cm)"),
			MaxVaultStep, MaxVaultStepGap, MaxVaultStepLimit));

	Check(bSawDashArrival, TEXT("other player sees the cover-to-cover arrival"), FString::Printf(TEXT("covers seen: %s"), *SeenList));
	CheckTallWall(SeenList);
	Check(DashSamples >= 2, TEXT("dash path sampled every tick"),
		FString::Printf(TEXT("%d samples, from %s to %s"), DashSamples,
			*DashStartSample.ToCompactString(), *DashEndSample.ToCompactString()));
	Check(!bDashLeftBounds, TEXT("dash path stays inside the map bounds"),
		FString::Printf(TEXT("bounds: +-%.0f cm in X and Y, Z %.0f to %.0f"), MapHalfExtent, MapMinZ, MapMaxZ));
			Check(!bDashJumped, TEXT("dash path has no teleport"),
			FString::Printf(TEXT("largest travel step %.1f cm after %.3f s since the last sample (limit %.0f cm), arrival snap %.1f cm (limit %.0f cm)"),
				MaxDashTravelStep, MaxDashTravelStepGap, MaxDashTravelStepLimit, DashSnapStep, DashSnapStepLimit));


	const bool bRemoteSlidePosesCaptured = bRemoteSlideStartCaptured && bRemoteSlideEndCaptured;
	const float SlideDistance = bRemoteSlidePosesCaptured
		? FVector::Dist2D(SlideStartLocation, SlideEndLocation) : 0.0f;
	Check(bSawSlide && bRemoteSlidePosesCaptured && SlideDistance > 80.0f, TEXT("other player sees the slide"),
		bRemoteSlidePosesCaptured
							? FString::Printf(TEXT("%.1f cm from slide start %s to observed end %s"),
					SlideDistance, *SlideStartLocation.ToCompactString(), *SlideEndLocation.ToCompactString())
				: !bRemoteSlideStartCaptured ? FString(TEXT("the other copy did not send its slide start pose"))
					: FString(TEXT("the other copy's slide end was not observed")));
	Check(bSawHostFire, TEXT("other player sees the host firing"),
		FString::Printf(TEXT("ammo dropped while alive: %s"), bSawHostFire ? TEXT("yes") : TEXT("no")));
	Check(bSawHostDeath && bHostAmmoChecked && !bHostAmmoDroppedAfterDeath, TEXT("host fire stops on death"),
		FString::Printf(TEXT("death seen: %s, settle window elapsed: %s, ammo steady: %s"),
			bSawHostDeath ? TEXT("yes") : TEXT("no"),
			bHostAmmoChecked ? TEXT("yes") : TEXT("no"),
			bHostAmmoDroppedAfterDeath ? TEXT("no") : TEXT("yes")));
	Check(bClientSnapSeen, TEXT("client sees its own cover snap"),
		FString::Printf(TEXT("local cover state after W+Space: %s"), bClientSnapSeen ? TEXT("InCover") : TEXT("not in cover")));
	{
		// Every snap cover in this test is a tall wall, so the client must stand back by the
		// tall stand-back gap. The wall-snap case uses Cover_Wall_D instead of Cover_High_B.
		const USRTunables& SnapTune = USRTunables::Get();
		const ASRCoverActor* SnapCoverActor = FindCoverByLabel(bWallSnapMode ? TEXT("Wall_D") : TEXT("High_B"));
		const float SnapBaseGap = 45.0f + SnapTune.CoverSnapOffset;
		const float ExpectedSnapGap = SnapCoverActor
			? FSRCoverMath::StandGap(SnapCoverActor->CoverHeight, SnapTune.LowCoverMaxHeight, SnapBaseGap, SnapTune.TallCoverStandBack)
			: -1.0f;
		Check(ExpectedSnapGap > 0.0f && FMath::Abs(ClientSnapDistance - ExpectedSnapGap) <= 4.0f, TEXT("client snap offset from the face"),
			FString::Printf(TEXT("%.1f cm from the face (expected %.1f cm: 45 capsule + %.0f snap gap + tall stand-back for the %s wall)"),
				ClientSnapDistance, ExpectedSnapGap, SnapTune.CoverSnapOffset,
				SnapCoverActor ? *SnapCoverActor->GetActorNameOrLabel() : TEXT("missing")));
	}
	Check(bClientSlotCorrected, TEXT("client adopts the server's slot"),
		FString::Printf(TEXT("predicted slot %d, server slot %d"), PredictedSlot, CorrectedSlot));
	Check(bClientSlotCorrected && FMath::Abs(ClientSlotSide) < 10.0f, TEXT("client body sits on the server slot"),
		FString::Printf(TEXT("%.1f cm from the slot centre along the face"), ClientSlotSide));
			Check(OwnSlideLatency >= 0.0f && OwnSlideLatency <= StartLatencyLimit, TEXT("client slide starts at once"),
			OwnSlideFailureDetail.IsEmpty()
				? FString::Printf(TEXT("local slide state after %.3f s, before a round trip"), OwnSlideLatency)
				: FString::Printf(TEXT("local slide state after %.3f s; %s"), OwnSlideLatency, *OwnSlideFailureDetail));
		ASRMarineCharacter* Local = FindLocalMarine();
		if (bSnapSlideRaceMode)
		{
			const USRMarineTestComponent* RaceTest = Local ? Local->FindComponentByClass<USRMarineTestComponent>() : nullptr;
			const bool bRaceSeen = RaceTest && RaceTest->HasTestDelayedSprintRaceSeen();
			const bool bRaceArrivedDuringSlideStart = bRaceSeen && RaceServerUpdateSeenTime >= 0.0f
				&& bRaceUpdateDuringSlideStart;
			Check(bRaceSprintScheduled && bRaceArrivedDuringSlideStart,
				TEXT("delayed server sprint update arrives during slide start"),
				FString::Printf(TEXT("scheduled %s, seen %s at %.3f s, slide key at %.3f s, during slide start %s"),
					bRaceSprintScheduled ? TEXT("yes") : TEXT("no"),
					bRaceSeen ? TEXT("yes") : TEXT("no"),
					RaceServerUpdateSeenTime, RaceSlideKeyTime,
					bRaceUpdateDuringSlideStart ? TEXT("yes") : TEXT("no")));
			Check(bRaceSprintObserved && bRaceSprintKeptAtSlideKey && !bRaceSprintDropped,
				TEXT("late server sprint update does not clear local sprint"),
				FString::Printf(TEXT("sprint seen before key %s, sprint at slide key %s, speed %.1f cm/s, dropped before key %s"),
					bRaceSprintObserved ? TEXT("yes") : TEXT("no"),
					bRaceSprintKeptAtSlideKey ? TEXT("yes") : TEXT("no"), RaceSprintKeySpeed,
					bRaceSprintDropped ? TEXT("yes") : TEXT("no")));
		}

	const USRMarineTestComponent* LocalTestState = Local ? Local->FindComponentByClass<USRMarineTestComponent>() : nullptr;
			const int32 SlideCorrections = LocalTestState ? LocalTestState->GetClientSlideCorrectionsApplied() : -1;
		const float SlidePullback = LocalTestState ? LocalTestState->GetClientSlideMaxPullback() : -1.0f;
		Check(SlideCorrections == 0, TEXT("slide corrections do not pull the client back"),
			FString::Printf(TEXT("%d corrections applied during the slide, largest pull-back %.1f cm"),
				SlideCorrections, SlidePullback));
		if (bStaleExitCorrectionMode)
		{
			Check(bStaleExitInjected && bStaleExitCoverNoneApplied && bStaleExitIgnoreHeld
				&& bStaleExitMoveBackCm < 1.0f,
				TEXT("stale cover-exit correction does not pull the slide back"),
				FString::Printf(TEXT("injected %s, stale cover None applied %s, correction ignore held %s, moved back %.1f cm, slide corrections %d, largest pull-back %.1f cm"),
					bStaleExitInjected ? TEXT("yes") : TEXT("no"),
					bStaleExitCoverNoneApplied ? TEXT("yes") : TEXT("no"),
					bStaleExitIgnoreHeld ? TEXT("yes") : TEXT("no"),
					bStaleExitMoveBackCm, SlideCorrections, SlidePullback));
		}
		if (bStaleExitCorrectionNetMode)
		{
			const int32 NetworkCorrections = LocalTestState ? LocalTestState->GetTestClientNetworkCorrectionsSeen() : 0;
			const bool bNetworkIgnoreHeld = LocalTestState && LocalTestState->WasTestClientNetworkCorrectionIgnoreHeld();
			const bool bNetworkHoldActive = LocalTestState && LocalTestState->WasTestClientNetworkCorrectionHoldActive();
			const float NetworkSlideTime = LocalTestState ? LocalTestState->GetTestClientNetworkCorrectionSlideTime() : -1.0f;
			const float NetworkRequestedPullback = LocalTestState ? LocalTestState->GetTestClientNetworkCorrectionRequestedPullbackCm() : -1.0f;
			const float SlideDuration = USRTunables::Get().SlideDuration;
			const bool bNetworkStaleSeen = LocalTestState && LocalTestState->HasTestClientNetworkStaleCorrection();
			Check(bStaleExitCoverNoneApplied && bStaleExitIgnoreHeld && NetworkCorrections > 0
				&& bNetworkStaleSeen && bNetworkIgnoreHeld && bNetworkHoldActive && NetworkSlideTime >= 0.0f
				&& NetworkSlideTime < SlideDuration && NetworkRequestedPullback > 10.0f,
				TEXT("stale cover-exit correction over the network does not pull the slide back"),
				FString::Printf(TEXT("stale cover None applied %s, ignore held %s, real network corrections during the slide %d, stale correction seen %s, ignore held at arrival %s, hold active at arrival %s, arrived %.3f s into the %.3f s slide, asked back %.1f cm, slide corrections %d, largest pull-back %.1f cm"),
					bStaleExitCoverNoneApplied ? TEXT("yes") : TEXT("no"),
					bStaleExitIgnoreHeld ? TEXT("yes") : TEXT("no"), NetworkCorrections,
					bNetworkStaleSeen ? TEXT("yes") : TEXT("no"),
					bNetworkIgnoreHeld ? TEXT("yes") : TEXT("no"), bNetworkHoldActive ? TEXT("yes") : TEXT("no"),
					NetworkSlideTime, SlideDuration, NetworkRequestedPullback, SlideCorrections, SlidePullback));
		}
	Check(OwnVaultLatency >= 0.0f && OwnVaultLatency <= StartLatencyLimit, TEXT("client vault starts at once"),
		FString::Printf(TEXT("local Vaulting state after %.3f s, before a round trip"), OwnVaultLatency));
	// Compare the client's own end position with the server's copy of the same pawn. Both
	// must agree inside one tolerance, which proves the two sides ran the same slide.
	if (Local)
	{
		// Compare each copy's displacement at the same 50% progress point of its own slide.
		// The server copy can start later, so absolute positions include the delayed start pose.
		// Subtracting each copy's own start leaves only real slide-path disagreement. The server
		// copy predicts the same curve from the owner's direction and speed on its own mover, so
		// the displacements at mid-slide must match with a fixed limit independent of link delay.
		const FVector LocalSlide = OwnSlideEndLocal - OwnSlideStart;
		const FVector ServerSlide = SRCoverObserverMarineTest(Local)->GetTestServerSlideEnd() - SRCoverObserverMarineTest(Local)->GetTestServerSlideStart();
		SlideAgreementLocalDistance = LocalSlide.Size2D();
		SlideAgreementServerDistance = ServerSlide.Size2D();
		SlideAgreementDistance = (bOwnSlideMidSeen && SRCoverObserverMarineTest(Local)->HasTestServerSlideStart()
			&& SRCoverObserverMarineTest(Local)->HasTestServerSlideMidPose())
			? FVector::Dist2D(OwnSlideMidLocal - OwnSlideStart,
				SRCoverObserverMarineTest(Local)->GetTestServerSlideMidPose() - SRCoverObserverMarineTest(Local)->GetTestServerSlideStart()) : -1.0f;
		VaultAgreementDistance = SRCoverObserverMarineTest(Local)->HasTestServerVaultPose()
			? FVector::Dist(OwnVaultLanding, SRCoverObserverMarineTest(Local)->GetTestServerVaultLanding()) : -1.0f;
	}

	// Fixed limits for the slide progress and length, plus the vault and dash landings.
	// They do not grow with the link delay. The server copy runs through the real character
	// movement on the replicated slide, so its pose is read at the same travel progress,
	// not at the same wall clock time; network delivery delays do not enter the reading.
	constexpr float PoseAgreementTolerance = 25.0f;
	// Final aligned slide-progress allowance: compare midpoint displacements from each
	// copy's own slide start with a fixed 2 cm limit. A gap above 2 cm fails.
	// The 250 ms lag run measured a 0.0 cm gap.
	constexpr float SlideProgressTolerance = 2.0f;
	constexpr float SlideLengthTolerance = 20.0f;
	constexpr float SlideDurationTolerance = 0.010f;
	constexpr float SlideSpeedTolerance = 45.0f;
	// End check: compare the completed observed end poses and the post-sweep final poses
	// against a fixed 25 cm limit. The measured slide-start delay is report data only.
	constexpr float SlideEndRealLimit = 25.0f;
	const float MeasuredSlideDelayMs = Local ? SRCoverObserverMarineTest(Local)->GetTestSlideStartDelayMs() : -1.0f;
	const bool bSlideEndPosesReady = Local && bOwnSlideEndCaptured && SRCoverObserverMarineTest(Local)->HasTestServerSlidePose();
	const float SlideFinalEndDistance = bSlideEndPosesReady
		? FVector::Dist2D(OwnSlideEndLocal, SRCoverObserverMarineTest(Local)->GetTestServerSlideEnd()) : -1.0f;
	const bool bSlideObservedEndPosesReady = Local && bOwnSlideObservedEndCaptured
		&& SRCoverObserverMarineTest(Local)->HasTestServerSlideObservedPose();
	const bool bServerSlideStartReady = Local && SRCoverObserverMarineTest(Local)->HasTestServerSlideStart();
	const bool bServerSlideTargetReady = Local && SRCoverObserverMarineTest(Local)->HasTestServerSlideTarget();
	const FVector ServerSlideStart = bServerSlideStartReady ? SRCoverObserverMarineTest(Local)->GetTestServerSlideStart() : FVector::ZeroVector;
	const FVector ServerSlideEnd = Local && SRCoverObserverMarineTest(Local)->HasTestServerSlidePose() ? SRCoverObserverMarineTest(Local)->GetTestServerSlideEnd() : FVector::ZeroVector;
	const FVector ServerSlideTarget = bServerSlideTargetReady ? SRCoverObserverMarineTest(Local)->GetTestServerSlideTarget() : FVector::ZeroVector;
	FVector LocalObservedEnd = OwnSlideObservedEndLocal;
	if (bOwnSlideTargetCaptured)
	{
		const FVector Dir = (OwnSlideTarget - OwnSlideStart).GetSafeNormal2D();
		const float Total = FVector::Dist2D(OwnSlideTarget, OwnSlideStart);
		const float Along = FVector::DotProduct(LocalObservedEnd - OwnSlideStart, Dir);
		if (!Dir.IsNearlyZero() && Along < Total)
		{
			LocalObservedEnd += Dir * (Total - Along);
		}
	}
	const FVector RawServerObservedEnd = bSlideObservedEndPosesReady ? SRCoverObserverMarineTest(Local)->GetTestServerSlideObservedEnd() : FVector::ZeroVector;
	FVector ServerObservedEnd = RawServerObservedEnd;
	if (bSlideObservedEndPosesReady && bServerSlideTargetReady && bServerSlideStartReady)
	{
		const FVector Dir = (ServerSlideTarget - ServerSlideStart).GetSafeNormal2D();
		const float Total = FVector::Dist2D(ServerSlideTarget, ServerSlideStart);
		const float Along = FVector::DotProduct(ServerObservedEnd - ServerSlideStart, Dir);
		if (!Dir.IsNearlyZero() && Along < Total)
		{
			ServerObservedEnd += Dir * (Total - Along);
		}
	}
	const float SlideObservedEndDistance = bSlideObservedEndPosesReady
		? FVector::Dist2D(LocalObservedEnd, ServerObservedEnd) : -1.0f;
	const float SlideLengthDifference = FMath::Abs(SlideAgreementLocalDistance - SlideAgreementServerDistance);
	const bool bSlideLengthMatches = SlideAgreementLocalDistance > 0.0f && SlideAgreementServerDistance > 0.0f
		&& SlideLengthDifference <= SlideLengthTolerance;
	// Use the exact start and end timestamps recorded inside StartSlide and EndSlide on the
	// owner and the server copy, not observer ticks, so a frame hitch does not change it.
	const float SlideAgreementLocalDuration = Local ? SRCoverObserverMarineTest(Local)->GetTestLocalSlideTime() : -1.0f;
	const float SlideAgreementServerDuration = Local ? SRCoverObserverMarineTest(Local)->GetTestServerSlideTime() : -1.0f;
	const float SlideDurationDifference = FMath::Abs(SlideAgreementLocalDuration - SlideAgreementServerDuration);
	const bool bSlideTimeMatches = SlideAgreementLocalDuration > 0.0f && SlideAgreementServerDuration > 0.0f
		&& SlideDurationDifference <= SlideDurationTolerance;
	const float SlideAgreementLocalSpeed = SlideAgreementLocalDuration > 0.0f
		? SlideAgreementLocalDistance / SlideAgreementLocalDuration : -1.0f;
	const float SlideAgreementServerSpeed = SlideAgreementServerDuration > 0.0f
		? SlideAgreementServerDistance / SlideAgreementServerDuration : -1.0f;
	const float SlideSpeedDifference = FMath::Abs(SlideAgreementLocalSpeed - SlideAgreementServerSpeed);
	const bool bSlideSpeedMatches = SlideAgreementLocalSpeed > 0.0f && SlideAgreementServerSpeed > 0.0f
		&& SlideSpeedDifference <= SlideSpeedTolerance;

	const bool bSlideMidSamplesReady = Local && bOwnSlideMidSeen && SRCoverObserverMarineTest(Local)->HasTestServerSlideMidPose()
		&& SRCoverObserverMarineTest(Local)->HasTestServerSlideStart();
	const FVector LocalMidDisplacement = bSlideMidSamplesReady
		? OwnSlideMidLocal - OwnSlideStart : FVector::ZeroVector;
	const FVector ServerMidDisplacement = bSlideMidSamplesReady
		? SRCoverObserverMarineTest(Local)->GetTestServerSlideMidPose() - SRCoverObserverMarineTest(Local)->GetTestServerSlideStart() : FVector::ZeroVector;
	const FString SlideAgreementDetail = (Local && bSlideMidSamplesReady && SlideAgreementDistance >= 0.0f)
		? FString::Printf(TEXT("%.1f cm apart at 50%% slide progress (limit %.1f cm), local mid displacement %s from start %s vs server %s from start %s, local slide %.1f cm / %.3f s / %.0f cm/s vs server %.1f cm / %.3f s / %.0f cm/s, length difference %.1f cm (limit %.0f cm), duration difference %.3f s (limit %.3f s), speed difference %.0f cm/s (limit %.0f cm/s)"),
			SlideAgreementDistance, SlideProgressTolerance, *LocalMidDisplacement.ToCompactString(),
			*OwnSlideStart.ToCompactString(), *ServerMidDisplacement.ToCompactString(),
			*SRCoverObserverMarineTest(Local)->GetTestServerSlideStart().ToCompactString(),
			SlideAgreementLocalDistance, SlideAgreementLocalDuration, SlideAgreementLocalSpeed,
			SlideAgreementServerDistance, SlideAgreementServerDuration, SlideAgreementServerSpeed,
			SlideLengthDifference, SlideLengthTolerance, SlideDurationDifference, SlideDurationTolerance,
			SlideSpeedDifference, SlideSpeedTolerance)
		: (Local && SRCoverObserverMarineTest(Local)->HasTestServerSlideStart() && SRCoverObserverMarineTest(Local)->HasTestServerSlidePose()
			&& !SRCoverObserverMarineTest(Local)->HasTestServerSlideMidPose())
			? TEXT("the host missed the server slide sampling window: no measured midpoint pose was recorded")
			: TEXT("the server did not send its slide start or mid pose");
	Check(bSlideMidSamplesReady && SlideAgreementDistance >= 0.0f
			&& SlideAgreementDistance <= SlideProgressTolerance
			&& bSlideLengthMatches && bSlideTimeMatches && bSlideSpeedMatches,
		TEXT("client and server agree at the same slide progress"), SlideAgreementDetail);
	const float SlideStartGap = bServerSlideStartReady && bOwnSlideEndCaptured
		? FVector::Dist2D(OwnSlideStart, ServerSlideStart) : -1.0f;
	const float SlideTargetGap = bServerSlideTargetReady && bOwnSlideTargetCaptured
		? FVector::Dist2D(OwnSlideTarget, ServerSlideTarget) : -1.0f;
	const uint8 ServerSlideStartPath = Local ? SRCoverObserverMarineTest(Local)->GetTestServerSlideStartPath() : 0;
	const ESRSlideStartPath ServerSlideStartPathEnum = static_cast<ESRSlideStartPath>(ServerSlideStartPath);
	const float ServerStartReportGapCm = Local ? SRCoverObserverMarineTest(Local)->GetTestServerSlideStartReportGapCm() : -1.0f;
	const bool bServerSlideEndBlocked = Local && SRCoverObserverMarineTest(Local)->IsTestServerSlideEndBlocked();
	const float ServerSlideEndShortCm = Local ? SRCoverObserverMarineTest(Local)->GetTestServerSlideEndShortCm() : -1.0f;
	const bool bServerSlideReachedTarget = Local && SRCoverObserverMarineTest(Local)->DidTestServerSlideReachTarget();
	const FString SlidePairedPoses = FString::Printf(
		TEXT("paired start local %s vs server %s (gap %.1f cm), end local %s vs server %s, target local %s vs server %s (gap %.1f cm); server start path %s (reported-to-own gap %.1f cm), end blocked %s, short of target %.1f cm, reached target %s"),
		*OwnSlideStart.ToCompactString(), bServerSlideStartReady ? *ServerSlideStart.ToCompactString() : TEXT("missing"),
		SlideStartGap, *OwnSlideEndLocal.ToCompactString(),
		Local && SRCoverObserverMarineTest(Local)->HasTestServerSlidePose() ? *ServerSlideEnd.ToCompactString() : TEXT("missing"),
		bOwnSlideTargetCaptured ? *OwnSlideTarget.ToCompactString() : TEXT("missing"),
		bServerSlideTargetReady ? *ServerSlideTarget.ToCompactString() : TEXT("missing"), SlideTargetGap,
		SRSlideStartPathName(ServerSlideStartPathEnum), ServerStartReportGapCm,
		bServerSlideEndBlocked ? TEXT("yes") : TEXT("no"), ServerSlideEndShortCm,
		bServerSlideReachedTarget ? TEXT("yes") : TEXT("no"));
	const bool bSweepBlockedStart = FParse::Param(FCommandLine::Get(), TEXT("SRSweepBlockedStart"));
	const FString SlideEndDetail = !Local ? FString(TEXT("no client pawn"))
		: (!bOwnSlideObservedEndCaptured ? FString(TEXT("the client did not capture its observed slide end pose"))
			: (!SRCoverObserverMarineTest(Local)->HasTestServerSlideObservedPose() ? FString(TEXT("the server did not send its observed slide end pose"))
				: FString::Printf(TEXT("real slide-end difference %.1f cm (fixed limit %.1f cm), final gap %.1f cm (fixed limit %.1f cm), measured slide-start delay %.1f ms; completed observed end local %s vs server %s; %s"),
					SlideObservedEndDistance, SlideEndRealLimit,
					SlideFinalEndDistance, SlideEndRealLimit, MeasuredSlideDelayMs,
					*LocalObservedEnd.ToCompactString(), *ServerObservedEnd.ToCompactString(),
					*SlidePairedPoses)));
	if (bSweepBlockedStart)
	{
		const bool bKeptStartEndOffset = bSlideObservedEndPosesReady && bSlideEndPosesReady
			&& ServerStartReportGapCm > 1.0f
			&& FMath::Abs(SlideObservedEndDistance - ServerStartReportGapCm) <= SlideEndRealLimit
			&& FMath::Abs(SlideFinalEndDistance - ServerStartReportGapCm) <= SlideEndRealLimit;
		Check(bKeptStartEndOffset, TEXT("server slide end keeps its own-origin offset"),
			FString::Printf(TEXT("observed end offset %.1f cm and final end offset %.1f cm vs kept own-start offset %.1f cm (fixed limit %.0f cm); %s"),
				SlideObservedEndDistance, SlideFinalEndDistance, ServerStartReportGapCm, SlideEndRealLimit,
				*SlidePairedPoses));
		const bool bBlockedSweepKeptOwnStart = bSlideEndPosesReady
			&& ServerSlideStartPathEnum == ESRSlideStartPath::SweepBlockedFallback
			&& ServerStartReportGapCm > 1.0f
			&& SlideStartGap >= 0.0f && FMath::Abs(SlideStartGap - ServerStartReportGapCm) <= 1.0f;
		Check(bBlockedSweepKeptOwnStart, TEXT("blocked sweep keeps the server copy at its own start"),
			FString::Printf(TEXT("path %s, reported-to-own gap %.1f cm, final start gap %.1f cm; server start %s vs reported start %s"),
				SRSlideStartPathName(ServerSlideStartPathEnum), ServerStartReportGapCm, SlideStartGap,
				bServerSlideStartReady ? *ServerSlideStart.ToCompactString() : TEXT("missing"),
				bOwnSlideEndCaptured ? *OwnSlideStart.ToCompactString() : TEXT("missing")));
	}
	else
	{
		Check(bSlideObservedEndPosesReady && bSlideEndPosesReady && SlideObservedEndDistance >= 0.0f
				&& SlideObservedEndDistance <= SlideEndRealLimit
				&& SlideFinalEndDistance >= 0.0f && SlideFinalEndDistance <= SlideEndRealLimit,
			TEXT("both copies agree where the slide ended"), SlideEndDetail);
		const bool bServerUsedReportedStart = bSlideEndPosesReady
			&& (ServerSlideStartPathEnum == ESRSlideStartPath::ReportedAtOwnStart
				|| ServerSlideStartPathEnum == ESRSlideStartPath::SweptToReported)
			&& SlideStartGap >= 0.0f && SlideStartGap <= 1.0f;
		Check(bServerUsedReportedStart, TEXT("server slide used the reported start"),
			FString::Printf(TEXT("path %s, reported-to-own gap %.1f cm, final start gap %.1f cm; server start %s vs reported start %s"),
				SRSlideStartPathName(ServerSlideStartPathEnum), ServerStartReportGapCm, SlideStartGap,
				bServerSlideStartReady ? *ServerSlideStart.ToCompactString() : TEXT("missing"),
				bOwnSlideEndCaptured ? *OwnSlideStart.ToCompactString() : TEXT("missing")));
	}
	const float OwnEndTargetGap = bOwnSlideEndCaptured && bOwnSlideTargetCaptured
		? FVector::Dist2D(OwnSlideEndLocal, OwnSlideTarget) : -1.0f;
	const bool bSlideEndNotBlocked = bSlideEndPosesReady && !bServerSlideEndBlocked
		&& ServerSlideEndShortCm >= 0.0f && ServerSlideEndShortCm <= 0.5f
		&& bServerSlideReachedTarget && OwnEndTargetGap >= 0.0f && OwnEndTargetGap <= 0.5f;
	Check(bSlideEndNotBlocked, TEXT("slide reaches its end target without a blocker stop"),
		FString::Printf(TEXT("server blocked %s, short of target %.1f cm, reached target %s; local end-target gap %.1f cm; %s"),
			bServerSlideEndBlocked ? TEXT("yes") : TEXT("no"), ServerSlideEndShortCm,
			bServerSlideReachedTarget ? TEXT("yes") : TEXT("no"), OwnEndTargetGap, *SlidePairedPoses));
	Check(bOwnVaultSeen, TEXT("client sees its own vault"),
		bOwnVaultSeen ? TEXT("local Vaulting state seen") : TEXT("no local Vaulting state seen"));
	Check(OwnVaultSamples >= 2, TEXT("client sees its own vault arc"),
		FString::Printf(TEXT("%d samples from %s to %s"), OwnVaultSamples,
			*OwnVaultFirstLocation.ToCompactString(), *OwnVaultLastLocation.ToCompactString()));
	Check(OwnVaultSamples >= 2 && OwnVaultJumpSamples == 0, TEXT("client vault arc has no teleport"),
		FString::Printf(TEXT("largest step %.1f cm after %.3f s since the last sample (limit %.0f cm), %d over limit"),
			OwnVaultMaxStep, OwnVaultMaxStepGap, OwnVaultMaxStepLimit, OwnVaultJumpSamples));
	const FString VaultAgreementDetail = (Local && VaultAgreementDistance >= 0.0f)
		? FString::Printf(TEXT("%.1f cm apart (limit %.0f cm), local %s vs server %s"),
			VaultAgreementDistance, PoseAgreementTolerance, *OwnVaultLanding.ToCompactString(),
			*SRCoverObserverMarineTest(Local)->GetTestServerVaultLanding().ToCompactString())
		: TEXT("the server did not send its vault pose");
	Check(VaultAgreementDistance >= 0.0f && VaultAgreementDistance <= PoseAgreementTolerance,
		TEXT("client and server agree on the vault landing"), VaultAgreementDetail);

	const auto VaultAnimationDetail = [](const FSRClientVaultAnimationState& Anim) -> FString
	{
		if (!Anim.bVaultSeen || Anim.PlayCountBefore < 0)
		{
			return TEXT("no vault was seen on this copy");
		}
		const FString Clip = Anim.ClipName.IsEmpty() ? FString(TEXT("no vault clip")) : Anim.ClipName;
		const FString Asset = Anim.AssetName.IsEmpty() || Anim.AssetName == Anim.ClipName
			? FString() : FString::Printf(TEXT(" via %s"), *Anim.AssetName);
		const float StartDelay = (Anim.AnimationStartTime >= 0.0f && Anim.VaultStartTime >= 0.0f)
			? Anim.AnimationStartTime - Anim.VaultStartTime : -99.0f;
		const float Played = (Anim.StoppedTime >= 0.0f && Anim.AnimationStartTime >= 0.0f)
			? Anim.StoppedTime - Anim.AnimationStartTime : -1.0f;
		const float ArcSeen = (Anim.ArcEndTime >= 0.0f && Anim.VaultStartTime >= 0.0f)
			? Anim.ArcEndTime - Anim.VaultStartTime : -1.0f;
		return FString::Printf(
			TEXT("%s%s, play count %d -> %d for one vault, animation start %+.3f s vs vault state, played %.2f s (clip %.2f s), arc seen %.2f s, playing after settle: %s"),
			*Clip, *Asset, Anim.PlayCountBefore, Anim.FinalPlayCount, StartDelay, Played,
			VaultAnimationArcSeconds, ArcSeen, Anim.bFinalPlaying ? TEXT("yes") : TEXT("no"));
	};
	const auto VaultAnimationPlayedOnce = [](const FSRClientVaultAnimationState& Anim) -> bool
	{
		return Anim.bVaultSeen && Anim.PlayCountBefore >= 0
			&& Anim.FinalPlayCount == Anim.PlayCountBefore + 1
			&& Anim.bAnimationSeen
			&& Anim.ClipName == TEXT("AS_Vault");
	};
	const auto VaultAnimationStoppedWithArc = [](const FSRClientVaultAnimationState& Anim) -> bool
	{
		const float Played = (Anim.StoppedTime >= 0.0f && Anim.AnimationStartTime >= 0.0f)
			? Anim.StoppedTime - Anim.AnimationStartTime : -1.0f;
		return Anim.bVaultSeen && Anim.bAnimationSeen && Anim.bSettled
			&& !Anim.bFinalPlaying
			&& Played >= VaultAnimationArcSeconds - VaultAnimationStopToleranceSeconds
			&& Played <= VaultAnimationArcSeconds + VaultAnimationStopToleranceSeconds;
	};
	Check(VaultAnimationPlayedOnce(RemoteVaultAnim),
		TEXT("client host copy plays AS_Vault once for the vault"), VaultAnimationDetail(RemoteVaultAnim));
	Check(VaultAnimationStoppedWithArc(RemoteVaultAnim),
		TEXT("client host copy stops AS_Vault with the arc"), VaultAnimationDetail(RemoteVaultAnim));
	Check(VaultAnimationPlayedOnce(LocalVaultAnim),
		TEXT("client own copy plays AS_Vault once for the vault"), VaultAnimationDetail(LocalVaultAnim));
	Check(VaultAnimationStoppedWithArc(LocalVaultAnim),
		TEXT("client own copy stops AS_Vault with the arc"), VaultAnimationDetail(LocalVaultAnim));
	Check(bSawOwnDash, TEXT("client sees its own dash"),
		bSawOwnDash ? TEXT("local CoverToCover state seen") : TEXT("no local CoverToCover state seen"));
	const float DashStartDelay = (OwnShiftTime >= 0.0f && OwnDashSeenTime >= 0.0f) ? OwnDashSeenTime - OwnShiftTime : -1.0f;
	bOwnDashAtOnce = DashStartDelay >= 0.0f && DashStartDelay <= StartLatencyLimit;
	Check(bOwnDashAtOnce, TEXT("client dash moves at once"),
		DashStartDelay >= 0.0f
			? FString::Printf(TEXT("local CoverToCover state %.3f s after Shift"), DashStartDelay)
			: TEXT("no local CoverToCover state after Shift"));
	Check(OwnDashSamples > 2 && OwnDashJumpSamples == 0, TEXT("client dash path has no teleport"),
		FString::Printf(TEXT("%d samples from %s, largest travel step %.1f cm on sample %d from %s to %s after %.3f s since the last sample (%.3f s frame, limit %.0f cm), %d over limit"),
			OwnDashSamples, *OwnDashFirstLocation.ToCompactString(), OwnDashMaxStep, OwnDashMaxStepSample,
			*OwnDashMaxStepFrom.ToCompactString(), *OwnDashMaxStepLocation.ToCompactString(),
			OwnDashMaxStepGap, OwnDashMaxStepFrame, OwnDashMaxStepLimit, OwnDashJumpSamples));
	// A dash that stopped on a blocker, or on the step of the ground case, when the server
	// sent its stop point. Either way the copies must stop on the same point, out of cover.
	const USRCoverComponent* StopCover = Local ? Local->GetCoverComponent() : nullptr;
	const FVector ServerStop = StopCover ? SRGetDashBlockStop(StopCover) : FVector::ZeroVector;
	if (OwnBlockBoard.IsValid() || !ServerStop.IsNearlyZero())
	{
		// A board was on the dash line, so the dash was meant to stop on it, not arrive.
		if (OwnBlockBoard.IsValid())
		{
			Check(OwnBlockFinalGap > 40.0f, TEXT("own copy stops short of the blocker"),
				FString::Printf(TEXT("stopped %.1f cm from the board at %s after %.1f cm"), OwnBlockFinalGap,
					*OwnBlockBoard->GetActorLocation().ToCompactString(), OwnDashDistance));
			Check(OwnBlockMinGap > 40.0f, TEXT("own copy never passes the blocker"),
				FString::Printf(TEXT("closest approach %.1f cm over %d samples"), OwnBlockMinGap, OwnDashSamples));
		}
		// A dash that stops on a blocker must not leave this copy in cover either.
		const USRCoverComponent* OwnCover = Local ? Local->GetCoverComponent() : nullptr;
		Check(OwnCover && OwnCover->GetCoverState() == ESRCoverState::None && !OwnCover->GetCurrentCover(),
			TEXT("own copy has no cover state at the stop"),
			OwnCover ? FString::Printf(TEXT("state %d, cover=%s at %s"), static_cast<int32>(OwnCover->GetCoverState()),
				OwnCover->GetCurrentCover() ? *OwnCover->GetCurrentCover()->GetActorNameOrLabel() : TEXT("none"),
				*OwnDashLanding.ToCompactString()) : TEXT("no cover component"));
		// Both copies must end the dash on the same point. The server sends its stop point over,
		// and a copy that missed the blocker is placed on it.
		const float StopAgreement = FVector::Dist2D(OwnDashLanding, ServerStop);
		Check(StopAgreement >= 0.0f && StopAgreement <= 40.0f, TEXT("both copies agree where the dash stopped"),
			StopAgreement >= 0.0f
				? FString::Printf(TEXT("%.1f cm apart (limit 40 cm), local %s vs server %s"),
					StopAgreement, *OwnDashLanding.ToCompactString(), *ServerStop.ToCompactString())
				: TEXT("the server did not send a stop point"));
	}
	else
	{
		Check(bOwnDashArrived, TEXT("client sees its own dash arrival"),
			FString::Printf(TEXT("%.1f cm to %s on the local copy"), OwnDashDistance,
				*OwnDashLanding.ToCompactString()));
	}
	const float DashAgreementDistance = (Local && SRCoverObserverMarineTest(Local)->HasTestServerDashPose())
		? FVector::Dist2D(OwnDashLanding, SRCoverObserverMarineTest(Local)->GetTestServerDashLanding()) : -1.0f;
	const FString DashAgreementDetail = (Local && DashAgreementDistance >= 0.0f)
		? FString::Printf(TEXT("%.1f cm apart (limit %.0f cm), local %s vs server %s"),
			DashAgreementDistance, PoseAgreementTolerance, *OwnDashLanding.ToCompactString(),
			*SRCoverObserverMarineTest(Local)->GetTestServerDashLanding().ToCompactString())
		: TEXT("the server did not send its dash pose");
	Check(DashAgreementDistance >= 0.0f && DashAgreementDistance <= PoseAgreementTolerance,
		TEXT("client and server agree on the dash landing"), DashAgreementDetail);
	Check(bOwnFireDropped, TEXT("client fire RPC reaches the server"),
		FString::Printf(TEXT("own ammo %d before the press, %d after the 1.0 s burst"), OwnAmmoBefore, OwnAmmoAtRelease));
	Check(bOwnFireStopped, TEXT("client stop fire reaches the server"),
		FString::Printf(TEXT("own ammo held at %d after the release"), OwnAmmoAtRelease));
	Check(bOwnPitchRose, TEXT("client aim kick rises over the link"),
		FString::Printf(TEXT("aim pitch %.2f to %.2f deg (+%.2f) after 0.6 s of fire"),
			OwnPitchBefore, OwnPitchAfter, FRotator::NormalizeAxis(OwnPitchAfter - OwnPitchBefore)));
	Check(bOwnKickPerShot, TEXT("client kick matches the per-shot kick"),
		FString::Printf(TEXT("%d shots, +%.2f deg, %.2f per shot, %d curve samples; bad steps: %s; longest sample gap %.2f s allows %d shots"),
			OwnKickShots, FRotator::NormalizeAxis(OwnPitchAfter - OwnPitchBefore),
			USRTunables::Get().RecoilPitchDegrees, OwnKickPitches.Num(),
			!OwnKickBadSteps.IsEmpty() ? *OwnKickBadSteps : (OwnKickShots > 0 ? TEXT("none") : TEXT("no kick steps at all")),
			OwnKickMaxGap, OwnKickMaxGapShots));

	const float Travelled = bHaveFirstSnap ? FVector::Dist2D(FirstSnapLocation, LastLocation) : 0.0f;
	Check(bHaveFirstSnap && Travelled > 200.0f, TEXT("other player sees the Marine move"), 
		FString::Printf(TEXT("%.1f cm between the first snap and the last position"), Travelled));

	const float SpotWorldTime = Local ? SRCoverObserverMarineTest(Local)->GetTestLocalDashPlacementTime() : -1.0f;
	const float ShiftToLanding = (OwnShiftWorldTime >= 0.0f && OwnDashLandingWorldTime >= 0.0f)
		? OwnDashLandingWorldTime - OwnShiftWorldTime : -1.0f;
	const float SpotToCoverEntry = (SpotWorldTime >= 0.0f && OwnCoverEntryWorldTime >= 0.0f)
		? OwnCoverEntryWorldTime - SpotWorldTime : -1.0f;
	const FString ShiftToLandingText = ShiftToLanding >= 0.0f
		? FString::Printf(TEXT("%.3f s"), ShiftToLanding) : FString(TEXT("not seen"));
	const FString SpotToCoverEntryText = SpotToCoverEntry >= 0.0f
		? FString::Printf(TEXT("%.3f s"), SpotToCoverEntry) : FString(TEXT("not seen"));
	Results.Add(FString::Printf(
		TEXT("client dash timing: Shift to landing %s, spot message to cover entry %s"),
		*ShiftToLandingText, *SpotToCoverEntryText));
	if (StartHookCount > 0)
	{
		const FString StartHookLine = ObserverStartStallMs > 0
			? FString::Printf(TEXT("start hook: observer stall %d ms across %d start presses"), ObserverStartStallMs, StartHookCount)
			: FString::Printf(TEXT("start hook: real start delay %d ms on %d start presses"), ObserverStartDelayMs, StartHookCount);
		Results.Add(StartHookLine);
		UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[NetObserve] %s"), *StartHookLine);
	}

	int32 MeasuredPingMs = -1;
	if (APlayerController* ReportPC = UGameplayStatics::GetPlayerController(this, 0))
	{
		if (ReportPC->PlayerState)
		{
			MeasuredPingMs = FMath::RoundToInt(ReportPC->PlayerState->GetPingInMilliseconds());
		}
	}
	const FString PingLine = MeasuredPingMs >= 0
		? FString::Printf(TEXT("client ping: configured delay %d ms, measured ping %d ms"),
			AppliedLagMs, MeasuredPingMs)
		: FString::Printf(TEXT("client ping: configured delay %d ms, measured ping not available"),
			AppliedLagMs);
	Results.Add(PingLine);
	UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[NetObserve] %s"), *PingLine);

	WriteReport();

	if (APlayerController* PC = UGameplayStatics::GetPlayerController(this, 0))
	{
		UKismetSystemLibrary::QuitGame(this, PC, EQuitPreference::Quit, false);
	}
	else
	{
		FPlatformMisc::RequestExit(false);
	}
}

void ASRNetCoverObserver::CheckTallWall(const FString& SeenList)
{
	Check(bSawTallWall, TEXT("other player sees the tall wall snap"), FString::Printf(TEXT("covers seen: %s"), *SeenList));
	Check(bSawTallWall && TallWallSamples >= 2 && bTallWallCrouchedAll, TEXT("other player sees the crouch behind the tall wall"),
		FString::Printf(TEXT("%d ticks in Cover_Wall_D, cover crouch on every tick: %s"), TallWallSamples,
			bTallWallCrouchedAll ? TEXT("yes") : TEXT("no")));
	Check(bSawTallWall && TallWallFaceErrorMax <= 4.0f, TEXT("other player sees the stand-back behind the tall wall"),
		FString::Printf(TEXT("%.1f cm from the face, expected %.1f cm (worst error %.1f cm, limit 4.0 cm)"),
			TallWallFaceDistance, TallWallExpectedDistance, TallWallFaceErrorMax));
	Check(bSawTallWallLeave && bTallWallCrouchDropped, TEXT("other player sees the tall wall leave and drops the cover crouch"),
		FString::Printf(TEXT("left the tall wall: %s, cover crouch off after leaving: %s"),
			bSawTallWallLeave ? TEXT("yes") : TEXT("no"), bTallWallCrouchDropped ? TEXT("yes") : TEXT("no")));
	Check(bSawTallWallDash && bSawTallWallDashArrival, TEXT("other player sees the tall wall dash to Cover_C2C_G"),
		FString::Printf(TEXT("CoverToCover after the tall wall snap seen: %s, arrival in Cover_C2C_G seen: %s"),
			bSawTallWallDash ? TEXT("yes") : TEXT("no"), bSawTallWallDashArrival ? TEXT("yes") : TEXT("no")));
}

void ASRNetCoverObserver::Check(bool bCondition, const FString& StepName, const FString& Detail)
{
	++Checks;
	const FString Line = FString::Printf(TEXT("%s  %-52s %s"), bCondition ? TEXT("PASS") : TEXT("FAIL"), *StepName, *Detail);
	Results.Add(Line);

	if (!bCondition)
	{
		++Failures;
		UE_LOG(LogAetherwakeEmpires, Error, TEXT("[NetObserve] %s"), *Line);
	}
}

void ASRNetCoverObserver::WriteReport() const
{
	const FString Summary = FString::Printf(TEXT("RESULT: %s (%d checks, %d failed)"),
		Failures == 0 ? TEXT("PASS") : TEXT("FAIL"), Checks, Failures);

	TArray<FString> Lines;
	Lines.Add(SRBuildMarker());
	Lines.Append(Results);
	Lines.Add(Summary);

	const FString Path = FPaths::ProjectSavedDir() / TEXT("NetObserveReport.txt");
	FFileHelper::SaveStringToFile(FString::Join(Lines, TEXT("\n")) + TEXT("\n"), *Path);
	UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[NetObserve] %s, report at %s"), *Summary, *Path);
}

FString ASRNetCoverObserver::CurrentCoverName(const ASRMarineCharacter* Marine) const
{
	if (!Marine)
	{
		return FString();
	}
	const USRCoverComponent* Cover = Marine->GetCoverComponent();
	if (!Cover || !Cover->GetCurrentCover())
	{
		return FString();
	}
	return Cover->GetCurrentCover()->GetActorNameOrLabel();
}
