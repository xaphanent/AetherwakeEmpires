#include "Tests/SRCoverSelfTest.h"

#include "Tests/SRTestInput.h"

#include "Camera/CameraActor.h"
#include "Camera/CameraComponent.h"
#include "Components/CapsuleComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Cover/SRCoverActor.h"
#include "Cover/SRCoverComponent.h"
#include "Cover/SRCoverTypes.h"
#include "Engine/SkeletalMesh.h"
#include "Animation/AnimMontage.h"
#include "Animation/Skeleton.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerInput.h"
#include "Game/SRPlayerState.h"
#include "HAL/PlatformMisc.h"
#include "Loadout/SRCustomizationRuntime.h"
#include "Loadout/SRLoadoutDataAsset.h"
#include "Materials/MaterialInterface.h"
#include "Kismet/GameplayStatics.h"
#include "Kismet/KismetSystemLibrary.h"
#include "Engine/GameViewportClient.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Player/SRMarineCharacter.h"
#include "AetherwakeEmpires.h"
#include "SRTunables.h"
#include "UnrealClient.h"

namespace
{
	FString CoverStateName(ESRCoverState State)
	{
		switch (State)
		{
		case ESRCoverState::None:
			return TEXT("None");
		case ESRCoverState::Entering:
			return TEXT("Entering");
		case ESRCoverState::InCover:
			return TEXT("InCover");
		case ESRCoverState::Vaulting:
			return TEXT("Vaulting");
		case ESRCoverState::CoverToCover:
			return TEXT("CoverToCover");
		default:
			return TEXT("Unknown");
		}
	}
}

ASRCoverSelfTest::ASRCoverSelfTest()
{
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.TickInterval = 0.0f;
}

void ASRCoverSelfTest::BeginPlay()
{
	Super::BeginPlay();

	Results.Reset();
	bCaptureFrames = FParse::Param(FCommandLine::Get(), TEXT("SRCoverCapture"));
	bVaultCaptureFrames = FParse::Param(FCommandLine::Get(), TEXT("SRVaultCapture"));
	UE_LOG(LogAetherwakeEmpires, Warning, TEXT("SR cover self-test starting (real key input)."));
}

/** Above any real slide speed: a rate this high is a screenshot freeze, not motion. */
static constexpr float SlideSpikeRate = 1000.0f;

float ASRCoverSelfTest::SpeedOverWindow(float Now, float OffsetNow, float Window) const
{
	for (int32 Index = SlideSampleTimes.Num() - 1; Index >= 0; --Index)
	{
		if (Now - SlideSampleTimes[Index] >= Window)
		{
			const float Span = FMath::Max(Now - SlideSampleTimes[Index], 0.0001f);
			return (OffsetNow - SlideSampleOffsets[Index]) / Span;
		}
	}
	return 0.0f;
}

void ASRCoverSelfTest::FindSlideBrakeStart()
{
	bSlowing = false;
	BrakeRefTime = -1.0f;
	BrakeRefOffset = SlideEndOffset;
	if (SlideSampleTimes.Num() < 2 || SlideCruiseSpeed <= 5.0f)
	{
		return;
	}

	// Find the slow-down start from the curve samples themselves, with no smoothing window.
	// Under the constant slide deceleration each sample gives the same start time:
	// t0 = t + (v - steady) / accel. Average the moving coast samples, then take the
	// nearest sample for the stop distance.
	const float Steady = SlideCruiseSpeed;
	const float Accel = FMath::Max(USRTunables::Get().CoverSlideAccel, 1.0f);
	float StartTimeSum = 0.0f;
	int32 SampleCount = 0;
	for (int32 Index = 0; Index < SlideSampleTimes.Num(); ++Index)
	{
		const float Time = SlideSampleTimes[Index];
		if (Time < SlideEndTime || Time > SlideSteadySince + 0.05f)
		{
			continue;
		}
		// Measure coast speed along the slide direction, so left and right slides use the same curve.
		const float Rate = SlideSampleRates[Index] * SlideTravelSign;
		if (Rate < Steady * 0.25f || Rate > Steady * 1.20f)
		{
			continue;
		}
		StartTimeSum += Time + (Rate - Steady) / Accel;
		++SampleCount;
	}
	if (SampleCount == 0)
	{
		return;
	}
	const float StartTime = StartTimeSum / static_cast<float>(SampleCount);
	int32 BestIndex = INDEX_NONE;
	float BestGap = 1.0e9f;
	for (int32 Index = 0; Index < SlideSampleTimes.Num(); ++Index)
	{
		if (SlideSampleTimes[Index] < SlideEndTime)
		{
			continue;
		}
		const float Gap = FMath::Abs(SlideSampleTimes[Index] - StartTime);
		if (Gap < BestGap)
		{
			BestGap = Gap;
			BestIndex = Index;
		}
	}
	if (BestIndex != INDEX_NONE)
	{
		bSlowing = true;
		BrakeRefTime = SlideSampleTimes[BestIndex];
		BrakeRefOffset = SlideSampleOffsets[BestIndex];
		SlideEndSpeed = FMath::Min(SlideSampleRates[BestIndex] * SlideTravelSign, Steady - 0.1f);
	}
}

void ASRCoverSelfTest::WriteSlideCurve()
{
	if (bSlideCurveWritten || !bCaptureFrames || SlideSampleTimes.Num() < 2)
	{
		return;
	}
	bSlideCurveWritten = true;

	// One line every 0.02 s: time, cover offset along the face and the speed since the last line.
	const float LogInterval = 0.02f;
	float NextLogTime = SlideSampleTimes[0];

	for (int32 Index = 0; Index < SlideSampleTimes.Num(); ++Index)
	{
		const float Time = SlideSampleTimes[Index];
		const float Offset = SlideSampleOffsets[Index];
		const bool bLast = Index + 1 == SlideSampleTimes.Num();
		if (Time < NextLogTime && !bLast)
		{
			continue;
		}
		UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[SlideCurve] %.3f s offset %.1f cm speed %.0f cm/s"),
			Time, Offset, SlideSampleRates.IsValidIndex(Index) ? SlideSampleRates[Index] : 0.0f);
		NextLogTime = Time + LogInterval;
	}
	UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[SlideCurve] %d samples over %.2f s, offset %.1f to %.1f cm"),
		SlideSampleTimes.Num(), SlideSampleTimes.Last() - SlideSampleTimes[0],
		SlideSampleOffsets[0], SlideSampleOffsets.Last());
}

void ASRCoverSelfTest::SetupVaultCaptureCamera()
{
	if (!bVaultCaptureFrames || VaultCaptureCamera.IsValid() || !VaultCover.IsValid() || !GetWorld())
	{
		return;
	}
	const ASRCoverActor* Vault = VaultCover.Get();
	const FVector Focus = Vault->GetCoverOrigin() + FVector(0.0f, 0.0f, 155.0f);
	// Side view: full standing body, the air over the crate, and the landing side.
	const FVector CameraPos = Focus + Vault->GetCoverRight() * 450.0f + Vault->GetCoverNormal() * 30.0f + FVector(0.0f, 0.0f, 220.0f);
	FActorSpawnParameters Params;
	Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	ACameraActor* Cam = GetWorld()->SpawnActor<ACameraActor>(ACameraActor::StaticClass(),
		FTransform((Focus - CameraPos).Rotation(), CameraPos), Params);
	if (!Cam)
	{
		return;
	}
	Cam->GetCameraComponent()->SetFieldOfView(55.0f);
	VaultCaptureCamera = Cam;
	if (APlayerController* PC = GetPC())
	{
		PC->SetViewTarget(Cam);
	}
}

void ASRCoverSelfTest::RequestVaultFrame(const TCHAR* FileName, bool& bDone) const
{
	if (!bVaultCaptureFrames || bDone || !GEngine || !GEngine->GameViewport)
	{
		return;
	}
	bDone = true;
	const FString ShotPath = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / FileName);
	FScreenshotRequest::RequestScreenshot(ShotPath, false, false);
	UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[VaultCapture] frame requested at %.2f s to %s"), TotalTime, *ShotPath);
}

void ASRCoverSelfTest::RequestSlideFrame(const TCHAR* FileName, bool& bDone) const
{
	if (!bCaptureFrames || bDone || !GEngine || !GEngine->GameViewport)
	{
		return;
	}
	bDone = true;
	const FString ShotPath = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / FileName);
	FScreenshotRequest::RequestScreenshot(ShotPath, false, false);
	UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[CoverCapture] frame requested at %.2f s to %s"), TotalTime, *ShotPath);
}

void ASRCoverSelfTest::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);

	if (bFinished)
	{
		return;
	}

	// One-frame taps end here, before this frame's phase logic.
	ProcessTapReleases();

	TotalTime += DeltaSeconds;
	PhaseTime += DeltaSeconds;

	// Hard stop so a broken step cannot hang a headless run.
	if (TotalTime > 40.0f)
	{
		Check(false, TEXT("self-test timeout"), TEXT("the sequence did not complete in 40 s"));
		Finish();
		return;
	}

	if (!Marine.IsValid())
	{
		Marine = Cast<ASRMarineCharacter>(UGameplayStatics::GetPlayerCharacter(this, 0));
		if (!Marine.IsValid())
		{
			return;
		}
	}

	USRCoverComponent* Cover = Marine->GetCoverComponent();
	if (!Cover)
	{
		Check(false, TEXT("cover component"), TEXT("the Marine has no cover component"));
		Finish();
		return;
	}

	// Sample the capsule clearance while the vault overlaps the crate footprint.
	if (Phase == EPhase::VaultFlight && Cover->GetCoverState() == ESRCoverState::Vaulting && VaultCover.IsValid())
	{
		const ASRCoverActor* Vault = VaultCover.Get();
		const FVector Local = Marine->GetActorLocation() - Vault->GetCoverOrigin();
		const float DepthGap = FMath::Max(FMath::Abs(FVector::DotProduct(Local, Vault->GetCoverNormal())) - Vault->CoverDepth * 0.5f, 0.0f);
		const float WidthGap = FMath::Max(FMath::Abs(FVector::DotProduct(Local, Vault->GetCoverRight())) - Vault->CoverHalfWidth, 0.0f);
		const float CapsuleRadius = Marine->GetCapsuleComponent()->GetScaledCapsuleRadius();
		if (FMath::Square(DepthGap) + FMath::Square(WidthGap) <= FMath::Square(CapsuleRadius))
		{
			const float CapsuleBottomZ = Marine->GetActorLocation().Z - Marine->GetCapsuleComponent()->GetScaledCapsuleHalfHeight();
			const float Clearance = CapsuleBottomZ - (Vault->GetCoverOrigin().Z + Vault->CoverHeight);
			VaultLowestClearance = VaultClearanceSamples == 0 ? Clearance : FMath::Min(VaultLowestClearance, Clearance);
			++VaultClearanceSamples;
		}
	}

	switch (Phase)
	{
	case EPhase::WaitForPawn:
	{
		if (!ResolveTargets())
		{
			if (PhaseTime > 5.0f)
			{
				Check(false, TEXT("map targets"), TEXT("could not find Cover_Low_A, Cover_Vault_C and Cover_C2C_G"));
				Finish();
			}
			return;
		}
		SetupVaultCaptureCamera();

		if (!GetPC())
		{
			if (PhaseTime > 5.0f)
			{
				Check(false, TEXT("player controller"), TEXT("the Marine has no local player controller to send keys to"));
				Finish();
			}
			return;
		}

		// Stand in front of low cover A, face it, then hold W like a player would.
		ASRCoverActor* CoverA = LowCover.Get();
		const FVector StandPoint = CoverA->GetCoverOrigin() + CoverA->GetCoverNormal() * 150.0f + FVector(0.0f, 0.0f, 4.0f);
		PrepareMarineAt(FVector(StandPoint.X, StandPoint.Y, 100.0f), (-CoverA->GetCoverNormal()).Rotation().Yaw);
		InputProbeStart = Marine->GetActorLocation();
		HoldMove(EKeys::W);
		LogStep(TEXT("walk to low cover"), FString::Printf(TEXT("keys=W  %s"), *DescribeState()));
		BeginPhase(EPhase::EnterCover, 0.5f);
		break;
	}

	case EPhase::EnterCover:
	{
		if (!bPhaseActed && PhaseTime > 0.15f)
		{
			bPhaseActed = true;

			// Proof that the key reached the game before any cover result is judged.
			const float Moved = FVector::Dist2D(InputProbeStart, Marine->GetActorLocation());
			const float ForwardMove = FVector::DotProduct(Marine->GetActorLocation() - InputProbeStart,
				Marine->GetActorForwardVector());
			Check(Moved > 10.0f && ForwardMove > 10.0f, TEXT("real input: W moves the Marine forward"),
				FString::Printf(TEXT("moved %.1f cm forward in %.2f s after the W press"), ForwardMove, PhaseTime));
			if (Moved <= 10.0f)
			{
				LogStep(TEXT("input not delivered"), TEXT("W did not move the Marine, so the cover steps would test nothing. Run stops."));
				Finish();
				return;
			}

			LogStep(TEXT("press cover"), FString::Printf(TEXT("keys=Space (W held)  %s"), *DescribeState()));
			TapKey(EKeys::SpaceBar);
		}
		if (PhaseTime < PhaseDuration)
		{
			break;
		}

		ASRCoverActor* CoverA = LowCover.Get();
		const float Distance = DistanceOutsideFace(CoverA);
		LogStep(TEXT("snap result"), FString::Printf(TEXT("gap=%.1f cm  %s"), Distance, *DescribeState()));

		Check(Cover->IsInCover(), TEXT("enter cover"), FString::Printf(TEXT("state=%s after the Space press"), *CoverStateName(Cover->GetCoverState())));
		Check(Cover->GetCurrentCover() == CoverA, TEXT("enter cover picks the near cover"), Cover->GetCurrentCover() ? Cover->GetCurrentCover()->GetActorNameOrLabel() : TEXT("none"));
		Check(Cover->GetCoverType() == ESRCoverType::Low, TEXT("cover height class"), FString::Printf(TEXT("type=%d expected Low"), static_cast<int32>(Cover->GetCoverType())));
		Check(Distance > 47.0f && Distance < 63.0f, TEXT("snap distance from the cover face"),
			FString::Printf(TEXT("%.1f cm (expected 55 = capsule radius 45 + clearance 10, positive = outside the face)"), Distance));

		const FSRCoverSlot Slot = Cover->GetCurrentSlot();
		Check(Slot.Index != INDEX_NONE && CoverA->IsSlotOccupied(Slot.Index), TEXT("slot reserved on the server"),
			FString::Printf(TEXT("slot index %d"), Slot.Index));

		RequestSlideFrame(TEXT("SlideStart.png"), bShotSlideStart);
		BeginPhase(EPhase::SlideStartWait, 0.1f);
		break;
	}

	case EPhase::SlideStartWait:
	{
		// Wait for the start frame to finish, so its capture pause cannot move the pawn
		// during the first curve step.
		if (FScreenshotRequest::IsScreenshotRequested() && PhaseTime < 1.0f)
		{
			break;
		}
		SlideStartOffset = Cover->GetCoverOffset();
		SlideStartLocation = Marine->GetActorLocation();
		SlideTravelSign = 1.0f;
		SlidePeakDelta = 0.0f;
		SlideSampleTimes.Reset();
		SlideSampleOffsets.Reset();
		SlideSampleRates.Reset();
		bSlideSampled = true;
		bSlideBrakeWatch = false;
		bSlideStopMeasured = false;
		SlideRestTime = -1.0f;
		SlideSteadySince = -1.0f;
		SlideDistance = 0.0f;
		SlideEndSpeed = 0.0f;
		SlideStopDistance = 0.0f;
		SlideStopSeconds = 0.0f;
		LastMoveTime = -1.0f;
		LastMoveOffset = SlideStartOffset;
		LastMoveRate = 0.0f;
		SlidePeakRate = 0.0f;
		EndRefTime = -1.0f;
		EndRefOffset = SlideStartOffset;
		// Seed the curve at the instant the slide begins, before any movement.
		SlideSampleTimes.Add(TotalTime);
		SlideSampleOffsets.Add(SlideStartOffset);
		SlideSampleRates.Add(0.0f);
		HoldMove(EKeys::D);
		LogStep(TEXT("slide start"), FString::Printf(TEXT("keys=D offset=%.1f  %s"), SlideStartOffset, *DescribeState()));
		BeginPhase(EPhase::SlideAlongCover, 0.7f);
		break;
	}

	case EPhase::SlideAlongCover:
	{
		SlidePeakDelta = FMath::Max(SlidePeakDelta, FMath::Abs(Cover->GetCoverOffset() - SlideStartOffset));
		{
			// The rate is taken tick by tick, the same measure the stop rule uses, so a long frame
			// shows in the curve instead of hiding between two logged lines.
			const float OffsetNow = Cover->GetCoverOffset();
			const float PrevTime = SlideSampleTimes.Num() > 0 ? SlideSampleTimes.Last() : TotalTime;
			const float PrevOffset = SlideSampleOffsets.Num() > 0 ? SlideSampleOffsets.Last() : OffsetNow;
			const float Span = FMath::Max(TotalTime - PrevTime, 0.0001f);
			const float Rate = (OffsetNow - PrevOffset) / Span;
			SlideSampleRates.Add(Rate);
			SlideSampleTimes.Add(TotalTime);
			SlideSampleOffsets.Add(OffsetNow);
			// A screenshot freezes the game for a moment. The tick after the freeze then carries that
			// whole move with a tiny time step, so its rate is far above any real slide speed. Such
			// a step stays in the curve, but it is not a moving frame for the brake numbers.
			if (FMath::Abs(Rate) > 5.0f && FMath::Abs(Rate) <= SlideSpikeRate)
			{
				LastMoveTime = TotalTime;
				LastMoveOffset = OffsetNow;
				LastMoveRate = FMath::Abs(Rate);
				SlidePeakRate = FMath::Max(SlidePeakRate, LastMoveRate);
			}
		}
		if (PhaseTime < PhaseDuration)
		{
			break;
		}

		// The slide has reached its farthest point: save that frame before the lean starts.
		RequestSlideFrame(TEXT("SlidePeak.png"), bShotSlidePeak);
		const float Delta = FMath::Abs(Cover->GetCoverOffset() - SlideStartOffset);

		// Distance moved and the speed at the end of the slide, from the samples of the last
		// 0.05 s. The stop is watched from the next phase after D is released.
		SlideDistance = Delta;
		SlideEndOffset = Cover->GetCoverOffset();
		SlideEndTime = TotalTime;
		SlideLastOffset = SlideEndOffset;
		SlideLastTime = TotalTime;
		// Cruise speed before the ease-out, averaged over the last 0.03 s so a jittery tick cannot
		// move it. The stop is measured from the tick where the speed first drops under it.
		const float SignedCruise = SpeedOverWindow(SlideEndTime, SlideEndOffset, 0.03f);
		SlideCruiseSpeed = FMath::Abs(SignedCruise);
		SlideTravelSign = SlideEndOffset < SlideStartOffset ? -1.0f : 1.0f;
		SlideEndSpeed = SlideCruiseSpeed;
		EndRefTime = LastMoveTime;
		EndRefOffset = LastMoveOffset;
		BrakeRefTime = -1.0f;
		BrakeRefOffset = SlideEndOffset;
		bSlowing = false;
		bSlideBrakeWatch = true;
		const float RightTravel = FVector::DotProduct(Marine->GetActorLocation() - SlideStartLocation,
			Marine->GetActorRightVector());
		LogStep(TEXT("slide result"), FString::Printf(TEXT("keys=D moved %.1f cm along the face  %s"), Delta, *DescribeState()));
		Check(Delta > 80.0f, TEXT("slide along the cover face"), FString::Printf(TEXT("moved %.1f cm along the face from the D key"), Delta));
		Check(RightTravel > 80.0f, TEXT("D slides the Marine to the right"),
			FString::Printf(TEXT("moved %.1f cm along the Marine's right vector"), RightTravel));

		SetKeyDown(EKeys::RightMouseButton, true);
		// Release D before the edge, so the slide coasts to rest on its deceleration ramp.
		HoldMove(FKey());
		LogStep(TEXT("lean start"), FString::Printf(TEXT("keys=RMB (D released)  %s"), *DescribeState()));
		BeginPhase(EPhase::Lean, 0.9f);
		bLeanCameraRecorded = false;
		bLeanInputRestored = false;
		break;
	}

	case EPhase::Lean:
	{
		// Watch the slide offset until it stops, so the report holds the stop distance and time.
		if (bSlideBrakeWatch && !bSlideStopMeasured)
		{
			const float OffsetNow = Cover->GetCoverOffset();
			const float Now = TotalTime;
			const float Span = FMath::Max(Now - SlideLastTime, 0.0001f);
			// The harness ticks thousands of times a second, so a per-tick distance is too small
			// to test. Use the rate: under 5 cm/s counts as stopped.
			const float Rate = FMath::Abs(OffsetNow - SlideLastOffset) / Span;
			SlideLastOffset = OffsetNow;
			SlideLastTime = Now;
			// Keep sampling through the brake, so the curve runs from the slide start to the stop.
			SlideSampleRates.Add((OffsetNow - (SlideSampleOffsets.Num() > 0 ? SlideSampleOffsets.Last() : OffsetNow)) / FMath::Max(Now - (SlideSampleTimes.Num() > 0 ? SlideSampleTimes.Last() : Now), 0.0001f));
			SlideSampleTimes.Add(Now);
			SlideSampleOffsets.Add(OffsetNow);
			if (Rate > 5.0f && Rate <= SlideSpikeRate)
			{
				SlidePeakRate = FMath::Max(SlidePeakRate, Rate);
			}
			// Explicit ease-out frames: start, about halfway, and rest. The halfway point uses
			// the predicted coast distance from the measured steady speed and slide acceleration.
			const float Accel = FMath::Max(USRTunables::Get().CoverSlideAccel, 1.0f);
			const float HalfCoast = 0.5f * SlideCruiseSpeed * SlideCruiseSpeed / (2.0f * Accel);
			const float Traveled = (OffsetNow - SlideEndOffset) * SlideTravelSign;
			if (!bShotSlideEaseStart && !FScreenshotRequest::IsScreenshotRequested()
				&& Traveled <= HalfCoast)
			{
				RequestSlideFrame(TEXT("SlideEaseStart.png"), bShotSlideEaseStart);
			}
			else if (!bShotSlideEaseMid && !FScreenshotRequest::IsScreenshotRequested()
				&& Traveled >= HalfCoast)
			{
				RequestSlideFrame(TEXT("SlideEaseMid.png"), bShotSlideEaseMid);
			}
			// Half the speed the slide had at its end: the brake is under way and the pawn is still
			// moving, so this frame shows the slowing slide and not the start or the resting pose.
			const bool bEaseMidDone = !bCaptureFrames || bShotSlideEaseMid;
			if (!bShotSlideBrake && bEaseMidDone && !FScreenshotRequest::IsScreenshotRequested()
				&& Rate < FMath::Max(SlidePeakRate * 0.5f, 5.0f))
			{
				RequestSlideFrame(TEXT("SlideBrake.png"), bShotSlideBrake);
			}
			if (Rate < 0.5f)
			{
				if (SlideSteadySince < 0.0f)
				{
					SlideSteadySince = TotalTime;
				}
				else if (TotalTime - SlideSteadySince > 0.15f)
				{
					bSlideStopMeasured = true;
					SlideRestTime = TotalTime;
					// The pawn is at rest here; save the resting frame before D returns for the lean.
					RequestSlideFrame(TEXT("SlideStop.png"), bShotSlideStop);
					FindSlideBrakeStart();
					// From the moment the movement starts to slow to the first frame of full rest.
					const float RefTime = bSlowing ? BrakeRefTime : EndRefTime;
					const float RefOffset = bSlowing ? BrakeRefOffset : EndRefOffset;
					SlideStopDistance = FMath::Abs(OffsetNow - RefOffset);
					SlideStopSeconds = FMath::Max(SlideSteadySince - RefTime, 0.0f);
					UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[SelfTest] slide stop: %.1f cm more over %.2f s"),
						SlideStopDistance, SlideStopSeconds);
					WriteSlideCurve();
				}
			}
			else
			{
				SlideSteadySince = -1.0f;
			}
		}

		// Let the spring arm settle after the slide, then measure the lean shift.
		if (!bLeanCameraRecorded && PhaseTime > 0.25f
			&& ((bSlideStopMeasured && TotalTime - SlideRestTime > 0.12f) || PhaseTime > 0.6f))
		{
			LeanStartCamera = Marine->GetCameraLocation();
			bLeanCameraRecorded = true;
		}
		// Save a second resting frame for the explicit ease-out sequence once the stop frame is done.
		if (bCaptureFrames && bShotSlideStop && !bShotSlideEaseRest
			&& !FScreenshotRequest::IsScreenshotRequested())
		{
			RequestSlideFrame(TEXT("SlideEaseRest.png"), bShotSlideEaseRest);
		}
		// Once the resting frames are captured, hold D again for the lean check.
		const bool bRestFramesDone = !bCaptureFrames || bShotSlideEaseRest;
		if (bLeanCameraRecorded && bRestFramesDone && !bLeanInputRestored
			&& !FScreenshotRequest::IsScreenshotRequested())
		{
			HoldMove(EKeys::D);
			bLeanInputRestored = true;
		}
		// A stop that never settles still leaves a curve and honest numbers behind.
		if (!bSlideStopMeasured && PhaseTime > 0.6f)
		{
			if (bSlowing)
			{
				SlideStopDistance = FMath::Abs(Cover->GetCoverOffset() - BrakeRefOffset);
				SlideStopSeconds = FMath::Max(TotalTime - BrakeRefTime, 0.0f);
			}
			else if (EndRefTime >= 0.0f)
			{
				SlideStopDistance = FMath::Abs(Cover->GetCoverOffset() - EndRefOffset);
				SlideStopSeconds = FMath::Max(TotalTime - EndRefTime, 0.0f);
			}
			WriteSlideCurve();
		}
		if (PhaseTime < PhaseDuration)
		{
			break;
		}

		const float Lean = Cover->GetLeanAmount();
		const float CameraShift = FVector::Dist2D(LeanStartCamera, Marine->GetCameraLocation());
		const bool bAiming = Marine->IsAiming();
		LogStep(TEXT("lean result"), FString::Printf(TEXT("aim=%s lean=%.2f camera_shift=%.1f cm  %s"),
			bAiming ? TEXT("on") : TEXT("off"), Lean, CameraShift, *DescribeState()));

		SetKeyDown(EKeys::RightMouseButton, false);
		HoldMove(FKey());

		Check(bAiming, TEXT("real input: RMB aims the Marine"), FString::Printf(TEXT("bIsAiming=%s after the RMB press"), bAiming ? TEXT("true") : TEXT("false")));
		Check(Lean > 0.5f, TEXT("lean amount"), FString::Printf(TEXT("lean=%.2f expected above 0.5"), Lean));
		Check(CameraShift > 8.0f, TEXT("lean moves the camera"), FString::Printf(TEXT("camera moved %.1f cm while leaning"), CameraShift));

		SlideStartLocation = Marine->GetActorLocation();
		SlideStartOffset = Cover->GetCoverOffset();
		HoldMove(EKeys::A);
		LogStep(TEXT("slide left"), FString::Printf(TEXT("keys=A offset=%.1f  %s"), SlideStartOffset, *DescribeState()));
		// Hold long enough to brake the right slide first, then build left speed.
		BeginPhase(EPhase::SlideLeftCheck, 0.9f);
		break;
	}

	case EPhase::SlideLeftCheck:
	{
		if (PhaseTime < PhaseDuration)
		{
			break;
		}

		const float LeftTravel = FVector::DotProduct(Marine->GetActorLocation() - SlideStartLocation,
			Marine->GetActorRightVector());
		const float OffsetDelta = Cover->GetCoverOffset() - SlideStartOffset;
		HoldMove(FKey());
		Check(LeftTravel < -20.0f && OffsetDelta > 5.0f, TEXT("A slides the Marine to the left"),
			FString::Printf(TEXT("moved %.1f cm along the Marine's right vector, offset change %.1f cm"),
				LeftTravel, OffsetDelta));
		LogStep(TEXT("exit cover"), TEXT("direct ExitCover() call (setup only, not a key)"));
		BeginPhase(EPhase::ExitCover, 0.3f);
		Cover->ExitCover();
		break;
	}

	case EPhase::ExitCover:
	{
		if (PhaseTime < PhaseDuration)
		{
			break;
		}

		LogStep(TEXT("exit result"), DescribeState());
		Check(!Cover->IsInCover(), TEXT("leave cover"), TEXT("still in cover after ExitCover"));
		Check(Cover->GetCurrentCover() == nullptr, TEXT("cover reference cleared"), TEXT("CurrentCover not cleared"));
		Check(Marine->GetCharacterMovement()->MovementMode == MOVE_Walking, TEXT("movement restored on exit"),
			FString::Printf(TEXT("movement mode=%d"), static_cast<int32>(Marine->GetCharacterMovement()->MovementMode)));

		// Walk to the vaultable crate and take cover behind it.
		ASRCoverActor* Vault = VaultCover.Get();
		const FVector Stand = Vault->GetCoverOrigin() + Vault->GetCoverNormal() * 150.0f;
		PrepareMarineAt(FVector(Stand.X, Stand.Y, 100.0f), (-Vault->GetCoverNormal()).Rotation().Yaw);
		HoldMove(EKeys::W);
		LogStep(TEXT("walk to vault cover"), FString::Printf(TEXT("keys=W  %s"), *DescribeState()));
		BeginPhase(EPhase::VaultPrepare, 0.6f);
		break;
	}

	case EPhase::VaultPrepare:
	{
		if (!bPhaseActed && PhaseTime > 0.15f)
		{
			bPhaseActed = true;
			LogStep(TEXT("press cover on crate"), FString::Printf(TEXT("keys=Space (W held)  %s"), *DescribeState()));
			TapKey(EKeys::SpaceBar);
		}
		if (bVaultCaptureFrames && !bShotVaultBefore && !FScreenshotRequest::IsScreenshotRequested()
			&& Cover->GetCoverState() == ESRCoverState::InCover && PhaseTime > 0.35f)
		{
			RequestVaultFrame(TEXT("VaultBefore.png"), bShotVaultBefore);
		}
		if (PhaseTime < PhaseDuration)
		{
			break;
		}

		ASRCoverActor* Vault = VaultCover.Get();
		const bool bOnVaultCover = Cover->GetCurrentCover() == Vault;
		Check(bOnVaultCover, TEXT("enter cover on the vaultable crate"),
			Cover->GetCurrentCover() ? Cover->GetCurrentCover()->GetActorNameOrLabel() : TEXT("none"));

		VaultSlot = Cover->GetCurrentSlot().Index;
		LogStep(TEXT("press vault"), FString::Printf(TEXT("keys=Space (in cover), crate height %.0f cm  %s"), Vault->CoverHeight, *DescribeState()));

		// Let go of the stick, or the Marine keeps running after landing and the
		// measured vault distance is really a run.
		HoldMove(FKey());
		TapKey(EKeys::SpaceBar);
		bVaultReentryPressed = false;
		bVaultReentryChecked = false;
		bVaultRunningAtPress = false;
		VaultLowestClearance = 0.0f;
		VaultClearanceSamples = 0;
		BeginPhase(EPhase::VaultFlight, 1.8f);
		bPhaseActed = true;
		break;
	}

	case EPhase::VaultFlight:
	{
		if (bVaultCaptureFrames && !FScreenshotRequest::IsScreenshotRequested())
		{
			const ESRCoverState VaultState = Cover->GetCoverState();
			if (!bShotVaultStart && VaultState == ESRCoverState::Vaulting && PhaseTime > 0.04f)
			{
				RequestVaultFrame(TEXT("VaultStart.png"), bShotVaultStart);
			}
			else if (!bShotVaultEarly && VaultState == ESRCoverState::Vaulting && PhaseTime > 0.18f)
			{
				RequestVaultFrame(TEXT("VaultEarly.png"), bShotVaultEarly);
			}
			else if (!bShotVaultMid && VaultState == ESRCoverState::Vaulting && PhaseTime > 0.36f)
			{
				RequestVaultFrame(TEXT("VaultMid.png"), bShotVaultMid);
			}
			else if (!bShotVaultLate && VaultState == ESRCoverState::Vaulting && PhaseTime > 0.55f)
			{
				RequestVaultFrame(TEXT("VaultLate.png"), bShotVaultLate);
			}
			else if (!bShotVaultLanding && bShotVaultLate && VaultState != ESRCoverState::Vaulting && PhaseTime > 0.90f)
			{
				RequestVaultFrame(TEXT("VaultLanding.png"), bShotVaultLanding);
			}
			else if (!bShotVaultIdle && bShotVaultLanding && PhaseTime > 1.45f)
			{
				RequestVaultFrame(TEXT("VaultIdle.png"), bShotVaultIdle);
			}
		}

		// Press cover again while the vault runs. TryEnterCover must refuse, or the
		// Marine would stop the arc in mid-air and snap to the crate.
		if (!bVaultReentryPressed && PhaseTime > 0.20f)
		{
			bVaultReentryPressed = true;
			bVaultRunningAtPress = Cover->GetCoverState() == ESRCoverState::Vaulting;
			LogStep(TEXT("press cover during vault"), FString::Printf(TEXT("keys=Space  %s"), *DescribeState()));
			TapKey(EKeys::SpaceBar);
		}

		if (bVaultReentryPressed && !bVaultReentryChecked && PhaseTime > 0.40f)
		{
			bVaultReentryChecked = true;
			Check(bVaultRunningAtPress, TEXT("the vault runs when Space is pressed again"),
				TEXT("a second cover press only tests the guard while the vault state is active"));
			Check(Cover->GetCoverState() == ESRCoverState::Vaulting, TEXT("cover press during a vault is ignored"),
				FString::Printf(TEXT("state=%s after the second Space press"), *CoverStateName(Cover->GetCoverState())));
			Check(Cover->GetCurrentCover() == nullptr && !Cover->IsInCover(), TEXT("cover press during a vault does not snap"),
				FString::Printf(TEXT("cover=%s state=%s"),
					Cover->GetCurrentCover() ? *Cover->GetCurrentCover()->GetActorNameOrLabel() : TEXT("none"),
					*CoverStateName(Cover->GetCoverState())));
		}

		if (PhaseTime < PhaseDuration)
		{
			break;
		}

		ASRCoverActor* Vault = VaultCover.Get();
		const float Side = FVector::DotProduct(Marine->GetActorLocation() - FaceCentre(Vault), Vault->GetCoverNormal());
		LogStep(TEXT("vault result"), FString::Printf(TEXT("landed %.1f cm past the face  %s"), -Side, *DescribeState()));

		Check(VaultClearanceSamples > 0 && VaultLowestClearance > 0.0f, TEXT("vault clears the crate top"),
			FString::Printf(TEXT("lowest capsule bottom is %.1f cm above the crate top over %d samples"), VaultLowestClearance, VaultClearanceSamples));
		Check(Side < -40.0f && Side > -300.0f, TEXT("vault crosses the cover and lands close"),
			FString::Printf(TEXT("Marine is %.1f cm from the face along the normal (want -40 to -300)"), Side));
		Check(!Cover->IsInCover(), TEXT("vault leaves cover"), TEXT("still in cover after vault"));
		Check(!Vault->IsSlotOccupied(VaultSlot), TEXT("vault releases the slot"), FString::Printf(TEXT("slot %d still reserved"), VaultSlot));
		Check(Marine->HasSkeletalMarineMesh(), TEXT("Marine uses the rigged skeletal mesh"),
			FString::Printf(TEXT("skeletal mesh assigned: %s, body mesh visible: %s"),
				Marine->HasSkeletalMarineMesh() ? TEXT("yes") : TEXT("no"),
				Marine->GetMesh() && Marine->GetMesh()->IsVisible() ? TEXT("yes") : TEXT("no")));
		const USkeletalMesh* VaultMesh = Marine->GetMesh() ? Marine->GetMesh()->GetSkeletalMeshAsset() : nullptr;
		const bool bRiggedSkeleton = VaultMesh != nullptr && VaultMesh->GetSkeleton() != nullptr;
		Check(bRiggedSkeleton && Cover->UsesAnimationVault() && Marine->GetVaultAnimationPlayCount() >= 1,
			TEXT("vault plays the real rigged animation"),
			FString::Printf(TEXT("vault animation plays %d, play rate %.2f, vault duration %.2f s, mesh %s, skeleton %s, %s"),
				Marine->GetVaultAnimationPlayCount(), Marine->GetVaultAnimationPlayRate(), Cover->GetVaultMoveDuration(),
				VaultMesh ? *VaultMesh->GetName() : TEXT("none"),
				bRiggedSkeleton ? TEXT("yes") : TEXT("no"),
				Cover->UsesAnimationVault() ? TEXT("root motion path") : TEXT("scripted fallback")));
		const USkeleton* VaultSkeleton = VaultMesh ? VaultMesh->GetSkeleton() : nullptr;
		const UAnimMontage* VaultMontage = Cover->GetVaultMontage();
		Check(VaultSkeleton != nullptr && VaultMontage != nullptr && VaultMontage->GetSkeleton() == VaultSkeleton,
			TEXT("Marine armor mesh shares the vault skeleton"),
			FString::Printf(TEXT("mesh %s skeleton %s, vault montage skeleton %s"),
				VaultMesh ? *VaultMesh->GetName() : TEXT("none"),
				VaultSkeleton ? *VaultSkeleton->GetName() : TEXT("none"),
				VaultMontage && VaultMontage->GetSkeleton() ? *VaultMontage->GetSkeleton()->GetName() : TEXT("none")));

		UMaterialInterface* StarterMaterial = Marine->GetAppliedPaletteMaterial();
		const bool bStarterApplied = Marine->GetLoadoutOutfitId() == USRLoadoutDataAsset::GetOutfitId(Marine->GetArmorTier())
			&& Marine->GetLoadoutPaletteId() == FName(TEXT("StandardIssue"))
			&& StarterMaterial != nullptr
			&& StarterMaterial->GetName() == TEXT("MI_MarineColor_StandardIssue")
			&& Marine->GetMesh() != nullptr
			&& Marine->GetMesh()->GetMaterial(0) == StarterMaterial;
		Check(bStarterApplied, TEXT("Marine applies the starter palette material"),
			FString::Printf(TEXT("outfit=%s palette=%s material=%s slot0=%s"),
				*Marine->GetLoadoutOutfitId().ToString(), *Marine->GetLoadoutPaletteId().ToString(),
				StarterMaterial ? *StarterMaterial->GetName() : TEXT("none"),
				Marine->GetMesh() && Marine->GetMesh()->GetMaterial(0) ? *Marine->GetMesh()->GetMaterial(0)->GetName() : TEXT("none")));

		const bool bLockedRejected = !Marine->ApplyLoadoutPalette(FName(TEXT("EmberGuard")));
		Check(bLockedRejected, TEXT("locked palette is rejected"),
			FString::Printf(TEXT("palette after rejected apply: %s"), *Marine->GetLoadoutPaletteId().ToString()));

		ASRPlayerState* CustomizationState = Cast<ASRPlayerState>(Marine->GetPlayerState());
		bool bUnlockSeparate = false;
		bool bUnlockedApplies = false;
		bool bOutfitSwitchKeepsPalette = false;
		bool bUnknownOutfitRejected = false;
		FString OutfitSwitchDetail;
		if (CustomizationState)
		{
			const FName EmberId(TEXT("EmberGuard"));
			const bool bCrossRejected = !CustomizationState->GrantIapPaletteOwnership(EmberId);
			const bool bUnlockGranted = CustomizationState->GrantInGamePaletteUnlock(EmberId);
			const FSRCustomizationProfile& Profile = CustomizationState->GetCustomizationProfile();
			bUnlockSeparate = bCrossRejected && bUnlockGranted
				&& Profile.InGameUnlocks.Contains(EmberId) && Profile.IapOwnership.Num() == 0;
			UMaterialInterface* EmberMaterial = Marine->ApplyLoadoutPalette(EmberId)
				? Marine->GetAppliedPaletteMaterial() : nullptr;
			bUnlockedApplies = Marine->GetLoadoutPaletteId() == EmberId
				&& EmberMaterial != nullptr
				&& EmberMaterial->GetName() == TEXT("MI_MarineColor_EmberGuard")
				&& Marine->GetMesh() != nullptr
				&& Marine->GetMesh()->GetMaterial(0) == EmberMaterial;
			const FName OriginalOutfit = Marine->GetLoadoutOutfitId();
			auto ApplyOutfitAndCheck = [this, EmberMaterial](const TCHAR* OutfitId, const TCHAR* ExpectedMesh)
			{
				if (!Marine->ApplyLoadoutOutfit(FName(OutfitId)))
				{
					return false;
				}
				const USkeletalMesh* MeshAsset = Marine->GetMesh() ? Marine->GetMesh()->GetSkeletalMeshAsset() : nullptr;
				return Marine->GetLoadoutOutfitId() == FName(OutfitId)
					&& MeshAsset != nullptr && MeshAsset->GetName() == ExpectedMesh
					&& Marine->GetAppliedPaletteMaterial() == EmberMaterial
					&& Marine->GetMesh()->GetMaterial(0) == EmberMaterial;
			};
			const bool bHeavySwitch = ApplyOutfitAndCheck(TEXT("marine_armor_heavy"), TEXT("SK_Chr_Marine_Heavy"));
			const bool bLightSwitch = ApplyOutfitAndCheck(TEXT("marine_armor_light"), TEXT("SK_Chr_Marine_Light"));
			const bool bMediumSwitch = ApplyOutfitAndCheck(TEXT("marine_armor_medium"), TEXT("SK_Chr_Marine_Medium"));
			const FName BeforeUnknown = Marine->GetLoadoutOutfitId();
			bUnknownOutfitRejected = !Marine->ApplyLoadoutOutfit(FName(TEXT("not_an_outfit")))
				&& Marine->GetLoadoutOutfitId() == BeforeUnknown
				&& Marine->GetMesh() != nullptr && Marine->GetMesh()->GetMaterial(0) == EmberMaterial;
			bOutfitSwitchKeepsPalette = bHeavySwitch && bLightSwitch && bMediumSwitch;
			OutfitSwitchDetail = FString::Printf(TEXT("heavy=%s light=%s medium=%s, palette=%s, slot0=%s"),
				bHeavySwitch ? TEXT("yes") : TEXT("no"), bLightSwitch ? TEXT("yes") : TEXT("no"),
				bMediumSwitch ? TEXT("yes") : TEXT("no"),
				Marine->GetAppliedPaletteMaterial() ? *Marine->GetAppliedPaletteMaterial()->GetName() : TEXT("none"),
				Marine->GetMesh() && Marine->GetMesh()->GetMaterial(0) ? *Marine->GetMesh()->GetMaterial(0)->GetName() : TEXT("none"));
			Marine->ApplyLoadoutOutfit(OriginalOutfit);
			Marine->ApplyLoadoutPalette(FName(TEXT("StandardIssue")));
		}
		Check(bUnlockSeparate, TEXT("in-game unlock is separate from IAP ownership"),
			FString::Printf(TEXT("in-game list=%d, IAP list=%d"),
				CustomizationState ? CustomizationState->GetCustomizationProfile().InGameUnlocks.Num() : -1,
				CustomizationState ? CustomizationState->GetCustomizationProfile().IapOwnership.Num() : -1));
		Check(bUnlockedApplies, TEXT("unlocked palette applies to the outfit"),
			FString::Printf(TEXT("restored palette=%s material=%s"),
				*Marine->GetLoadoutPaletteId().ToString(),
				Marine->GetAppliedPaletteMaterial() ? *Marine->GetAppliedPaletteMaterial()->GetName() : TEXT("none")));
		Check(bOutfitSwitchKeepsPalette, TEXT("switching outfit changes the mesh and keeps the palette material"), OutfitSwitchDetail);
		Check(bUnknownOutfitRejected, TEXT("unknown outfit is rejected"),
			FString::Printf(TEXT("outfit after rejected apply: %s"), *Marine->GetLoadoutOutfitId().ToString()));

		// Set up cover to cover: A to C2C_G.
		ASRCoverActor* CoverA = LowCover.Get();
		const FVector Stand = CoverA->GetCoverOrigin() + CoverA->GetCoverNormal() * 150.0f;
		PrepareMarineAt(FVector(Stand.X, Stand.Y, 100.0f), (-CoverA->GetCoverNormal()).Rotation().Yaw);
		HoldMove(EKeys::W);
		LogStep(TEXT("walk to low cover for dash"), FString::Printf(TEXT("keys=W  %s"), *DescribeState()));
		BeginPhase(EPhase::CoverToCoverPrepare, 0.6f);
		break;
	}

	case EPhase::CoverToCoverPrepare:
	{
		if (!bPhaseActed && PhaseTime > 0.15f)
		{
			bPhaseActed = true;
			LogStep(TEXT("press cover before dash"), FString::Printf(TEXT("keys=Space (W held)  %s"), *DescribeState()));
			TapKey(EKeys::SpaceBar);
		}
		if (PhaseTime < PhaseDuration)
		{
			break;
		}

		ASRCoverActor* CoverA = LowCover.Get();
		Check(Cover->GetCurrentCover() == CoverA, TEXT("cover to cover starts in cover"),
			Cover->GetCurrentCover() ? Cover->GetCurrentCover()->GetActorNameOrLabel() : TEXT("none"));

		// A dash east would run straight through the cover we are leaning on. The
		// cover component must reject it before it moves.
		if (AController* Controller = Marine->GetController())
		{
			Controller->SetControlRotation(FRotator(0.0f, 0.0f, 0.0f));
		}
		HoldMove(EKeys::W);
		LogStep(TEXT("dash at our own cover"), FString::Printf(TEXT("keys=W+Shift, facing east  %s"), *DescribeState()));
		TapKey(EKeys::LeftShift);
		LogStep(TEXT("blocked dash pressed"), DescribeState());
		BeginPhase(EPhase::BlockedDash, 0.5f);
		break;
	}

	case EPhase::BlockedDash:
	{
		if (PhaseTime < PhaseDuration)
		{
			break;
		}

		const bool bStayedOnA = Cover->IsInCover() && Cover->GetCurrentCover() == LowCover.Get();
		LogStep(TEXT("blocked dash result"), FString::Printf(TEXT("keys=W+Shift  %s"), *DescribeState()));
		Check(bStayedOnA, TEXT("blocked dash is rejected"),
			FString::Printf(TEXT("state=%s, cover=%s (a dash into our own cover must not start)"),
				*CoverStateName(Cover->GetCoverState()),
				Cover->GetCurrentCover() ? *Cover->GetCurrentCover()->GetActorNameOrLabel() : TEXT("none")));

		// Next case: the far cover has one free slot when the dash starts. The test
		// takes that slot during the run, so the arrival must not put the Marine in it.
		ASRCoverActor* CoverA = LowCover.Get();
		ASRCoverActor* CoverB = DashTarget.Get();
		ReleaseAllInput();
		const FVector Direction = (CoverB->GetCoverOrigin() - CoverA->GetCoverOrigin()).GetSafeNormal2D();
		if (AController* Controller = Marine->GetController())
		{
			Controller->SetControlRotation(FRotator(0.0f, Direction.Rotation().Yaw, 0.0f));
		}
		HoldMove(EKeys::W);
		OccupyAllButOneSlot(CoverB, Direction);
		LogStep(TEXT("occupy slots before dash"), FString::Printf(TEXT("%d of %d slots taken  %s"),
			Occupants.Num(), CoverB->GetSlotCount(), *DescribeState()));
		bOccupiedDashChecked = false;
		TapKey(EKeys::LeftShift);
		LogStep(TEXT("occupied dash pressed"), DescribeState());
		BeginPhase(EPhase::OccupiedDashWait, 3.0f);
		break;
	}

	case EPhase::OccupiedDashWait:
	{
		if (!bOccupiedDashChecked && PhaseTime > 0.15f)
		{
			bOccupiedDashChecked = true;
			Check(Cover->GetCoverState() == ESRCoverState::CoverToCover, TEXT("dash starts while one slot is free"),
				FString::Printf(TEXT("state=%s %.2f s after the Shift press"),
					*CoverStateName(Cover->GetCoverState()), PhaseTime));
			OccupyRemainingSlots(DashTarget.Get());
			LogStep(TEXT("take the last slot mid-dash"), FString::Printf(TEXT("%d occupants  %s"),
				Occupants.Num(), *DescribeState()));
		}

		if (Cover->GetCoverState() == ESRCoverState::CoverToCover && PhaseTime < PhaseDuration)
		{
			break;
		}

		LogStep(TEXT("occupied dash result"), FString::Printf(TEXT("%.1f s  %s"), PhaseTime, *DescribeState()));
		Check(!Cover->IsInCover(), TEXT("occupied slot arrival does not enter cover"),
			FString::Printf(TEXT("state=%s, cover=%s (the slot was taken during the dash)"),
				*CoverStateName(Cover->GetCoverState()),
				Cover->GetCurrentCover() ? *Cover->GetCurrentCover()->GetActorNameOrLabel() : TEXT("none")));
		Check(Cover->GetCurrentCover() == nullptr, TEXT("occupied slot arrival keeps no cover reference"),
			Cover->GetCurrentCover() ? *Cover->GetCurrentCover()->GetActorNameOrLabel() : TEXT("none"));
		Check(Cover->GetCoverState() == ESRCoverState::None, TEXT("occupied slot arrival returns free movement"),
			FString::Printf(TEXT("state=%s"), *CoverStateName(Cover->GetCoverState())));

		// Free the slots again, then run the normal dash, so the rejection above cannot
		// hide a broken clear path.
		ReleaseOccupants();
		ASRCoverActor* CoverA = LowCover.Get();
		const FVector Stand = CoverA->GetCoverOrigin() + CoverA->GetCoverNormal() * 150.0f;
		PrepareMarineAt(FVector(Stand.X, Stand.Y, 100.0f), (-CoverA->GetCoverNormal()).Rotation().Yaw);
		HoldMove(EKeys::W);
		LogStep(TEXT("walk back to low cover"), FString::Printf(TEXT("keys=W  %s"), *DescribeState()));
		BeginPhase(EPhase::ClearDashPrepare, 0.6f);
		break;
	}

	case EPhase::ClearDashPrepare:
	{
		if (!bPhaseActed && PhaseTime > 0.15f)
		{
			bPhaseActed = true;
			LogStep(TEXT("press cover before clear dash"), FString::Printf(TEXT("keys=Space (W held)  %s"), *DescribeState()));
			TapKey(EKeys::SpaceBar);
		}
		if (PhaseTime < PhaseDuration)
		{
			break;
		}

		ASRCoverActor* CoverA = LowCover.Get();
		ASRCoverActor* CoverB = DashTarget.Get();
		Check(Cover->GetCurrentCover() == CoverA, TEXT("clear dash starts in cover"),
			Cover->GetCurrentCover() ? Cover->GetCurrentCover()->GetActorNameOrLabel() : TEXT("none"));

		const FVector Direction = (CoverB->GetCoverOrigin() - CoverA->GetCoverOrigin()).GetSafeNormal2D();
		if (AController* Controller = Marine->GetController())
		{
			Controller->SetControlRotation(FRotator(0.0f, Direction.Rotation().Yaw, 0.0f));
		}
		HoldMove(EKeys::W);
		LogStep(TEXT("dash to far cover"), FString::Printf(TEXT("keys=W+Shift, facing %.0f deg  %s"),
			Direction.Rotation().Yaw, *DescribeState()));
		TapKey(EKeys::LeftShift);
		LogStep(TEXT("clear dash pressed"), DescribeState());
		bDashStartChecked = false;
		BeginPhase(EPhase::CoverToCoverTravel, 3.0f);
		break;
	}

	case EPhase::CoverToCoverTravel:
	{
		// Enhanced Input acts on the tick after the key event, so check the dash start
		// a moment later instead of inside the press call.
		if (!bDashStartChecked && PhaseTime > 0.1f)
		{
			bDashStartChecked = true;
			const bool bDashStarted = Cover->GetCoverState() == ESRCoverState::CoverToCover;
			Check(bDashStarted, TEXT("real input: Shift starts the dash"),
				FString::Printf(TEXT("state=%s %.2f s after the Shift press"), *CoverStateName(Cover->GetCoverState()), PhaseTime));
		}

		const bool bArrived = Cover->IsInCover() && Cover->GetCurrentCover() == DashTarget.Get();
		if (!bArrived && PhaseTime < PhaseDuration)
		{
			break;
		}

		LogStep(bArrived ? TEXT("dash arrived") : TEXT("dash did not arrive"),
			FString::Printf(TEXT("%.1f s  %s"), PhaseTime, *DescribeState()));
		Check(bArrived, TEXT("cover to cover dash arrives at the far cover"),
			FString::Printf(TEXT("state=%s, cover=%s, %.1f s"),
				*CoverStateName(Cover->GetCoverState()),
				Cover->GetCurrentCover() ? *Cover->GetCurrentCover()->GetActorNameOrLabel() : TEXT("none"),
				PhaseTime));

		if (bArrived)
		{
			const FSRCoverSlot Slot = Cover->GetCurrentSlot();
			LogStep(TEXT("dash slot"), FString::Printf(TEXT("slot=%d offset=%.1f  %s"), Slot.Index, Cover->GetCoverOffset(), *DescribeState()));
			Check(Slot.Index != INDEX_NONE && DashTarget->IsSlotOccupied(Slot.Index), TEXT("cover to cover reserves a slot"),
				FString::Printf(TEXT("slot index %d"), Slot.Index));
			Check(Cover->GetCoverType() == ESRCoverType::High, TEXT("cover to cover reaches high cover"),
				FString::Printf(TEXT("type=%d"), static_cast<int32>(Cover->GetCoverType())));
		}

		BeginPhase(EPhase::Finished, 0.0f);
		Finish();
		break;
	}

	case EPhase::Finished:
	default:
		break;
	}
}

void ASRCoverSelfTest::BeginPhase(EPhase NewPhase, float Duration)
{
	Phase = NewPhase;
	PhaseTime = 0.0f;
	PhaseDuration = Duration;
	bPhaseActed = false;
}

void ASRCoverSelfTest::Check(bool bCondition, const FString& Step, const FString& Detail)
{
	++Checks;

	const FString Line = FString::Printf(TEXT("%s  %-42s %s"), bCondition ? TEXT("PASS") : TEXT("FAIL"), *Step, *Detail);
	Results.Add(Line);

	if (bCondition)
	{
		UE_LOG(LogAetherwakeEmpires, Log, TEXT("[SelfTest] %s"), *Line);
	}
	else
	{
		++Failures;
		UE_LOG(LogAetherwakeEmpires, Error, TEXT("[SelfTest] %s"), *Line);
	}
}

void ASRCoverSelfTest::LogStep(const FString& Step, const FString& Detail)
{
	const FString Line = FString::Printf(TEXT("STEP  %5.2fs  %-26s %s"), TotalTime, *Step, *Detail);
	Results.Add(Line);
	UE_LOG(LogAetherwakeEmpires, Log, TEXT("[SelfTest] %s"), *Line);
}

void ASRCoverSelfTest::Finish()
{
	if (bFinished)
	{
		return;
	}
	bFinished = true;

	ReleaseAllInput();
	ReleaseOccupants();

	WriteSlideBrake();
	const FString Summary = FString::Printf(TEXT("RESULT: %s (%d checks, %d failed)"),
		Failures == 0 ? TEXT("PASS") : TEXT("FAIL"), Checks, Failures);
	Results.Add(Summary);

	if (Failures == 0)
	{
		UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[SelfTest] %s"), *Summary);
	}
	else
	{
		UE_LOG(LogAetherwakeEmpires, Error, TEXT("[SelfTest] %s"), *Summary);
	}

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

void ASRCoverSelfTest::WriteReport() const
{
	const FString Path = FPaths::ProjectSavedDir() / TEXT("SelfTestReport.txt");
	FFileHelper::SaveStringToFile(FString::Join(Results, TEXT("\n")) + TEXT("\n"), *Path);
	UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[SelfTest] report written to %s"), *Path);
}

void ASRCoverSelfTest::WriteSlideBrake()
{
	if (!bSlideSampled)
	{
		return;
	}

	// The brake numbers go into the report and into their own CSV, so the slide can be tuned
	// from the run files alone.
	Results.Add(FString::Printf(
		TEXT("slide brake: %.1f cm, %.1f cm/s when the slow-down starts, %.1f cm more over %.2f s to a stop%s"),
		SlideDistance, SlideEndSpeed, SlideStopDistance, SlideStopSeconds,
		bSlideStopMeasured ? TEXT("") : TEXT(" (the offset was still moving when the phase ended)")));
	Check(bSlideStopMeasured && SlideStopSeconds > 0.0f && SlideStopDistance > 0.0f
			&& SlideEndSpeed > 0.0f && SlideEndSpeed < SlideCruiseSpeed,
		TEXT("slide brake coasts after the slow-down"),
		FString::Printf(TEXT("stop %.2f cm more over %.2f s, end speed %.1f below steady %.1f cm/s"),
			SlideStopDistance, SlideStopSeconds, SlideEndSpeed, SlideCruiseSpeed));
	if (bCaptureFrames)
	{
		Results.Add(TEXT("slide brake note: this capture run's brake numbers are distorted by the screenshot pause; use a plain run for brake tuning"));
	}

	const FString CsvPath = FPaths::ProjectSavedDir() / TEXT("SlideBrake.csv");
	const FString Csv = FString::Printf(
		TEXT("slide_distance_cm,end_speed_cm_s,stop_distance_cm,stop_time_s\n%.2f,%.2f,%.2f,%.2f\n"),
		SlideDistance, SlideEndSpeed, SlideStopDistance, SlideStopSeconds);
	FFileHelper::SaveStringToFile(Csv, *CsvPath);
	UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[SelfTest] slide brake numbers written to %s"), *CsvPath);

	// Every sampled tick, so the slowing curve can be plotted instead of read from the stills.
	TArray<FString> CurveRows;
	CurveRows.Add(TEXT("time_s,offset_cm,speed_cm_s"));
	for (int32 Index = 0; Index < SlideSampleTimes.Num(); ++Index)
	{
		CurveRows.Add(FString::Printf(TEXT("%.3f,%.2f,%.1f"), SlideSampleTimes[Index], SlideSampleOffsets[Index],
			SlideSampleRates.IsValidIndex(Index) ? SlideSampleRates[Index] : 0.0f));
	}
	const FString CurvePath = FPaths::ProjectSavedDir() / TEXT("SlideCurve.csv");
	FFileHelper::SaveStringToFile(FString::Join(CurveRows, TEXT("\n")) + TEXT("\n"), *CurvePath);
	UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[SelfTest] slide curve (%d samples) written to %s"),
		SlideSampleTimes.Num(), *CurvePath);
}

bool ASRCoverSelfTest::ResolveTargets()
{
	LowCover = FindCoverByLabel(TEXT("Low_A"));
	VaultCover = FindCoverByLabel(TEXT("Vault_C"));
	DashTarget = FindCoverByLabel(TEXT("C2C_G"));
	return LowCover.IsValid() && VaultCover.IsValid() && DashTarget.IsValid();
}

ASRCoverActor* ASRCoverSelfTest::FindCoverByLabel(const FString& Fragment) const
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

void ASRCoverSelfTest::OccupySlot(ASRCoverActor* Cover, int32 SlotIndex)
{
	UWorld* World = GetWorld();
	if (!Cover || !World || SlotIndex < 0)
	{
		return;
	}

	FActorSpawnParameters Params;
	Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	APawn* Occupant = World->SpawnActor<APawn>(APawn::StaticClass(), FTransform(Cover->GetSlot(SlotIndex).WorldLocation), Params);
	if (!Occupant)
	{
		Check(false, TEXT("spawn a slot occupant"), FString::Printf(TEXT("slot %d"), SlotIndex));
		return;
	}

	if (!Cover->ReserveSlot(Occupant, SlotIndex))
	{
		Check(false, TEXT("reserve a slot occupant"), FString::Printf(TEXT("slot %d"), SlotIndex));
		Occupant->Destroy();
		return;
	}

	Occupants.Add(Occupant);
}

void ASRCoverSelfTest::OccupyAllButOneSlot(ASRCoverActor* Cover, const FVector& Direction)
{
	if (!Cover || !Marine.IsValid())
	{
		return;
	}

	// Leave the slot the dash will pick free, or TryCoverToCover finds no free slot
	// and the dash never starts.
	const int32 LeaveFree = Cover->FindNearestFreeSlot(Marine->GetActorLocation() + Direction * 200.0f);
	const TArray<FSRCoverSlot> Slots = Cover->GetSlots();
	for (const FSRCoverSlot& Slot : Slots)
	{
		if (Slot.Index != LeaveFree)
		{
			OccupySlot(Cover, Slot.Index);
		}
	}
}

void ASRCoverSelfTest::OccupyRemainingSlots(ASRCoverActor* Cover)
{
	if (!Cover)
	{
		return;
	}

	const TArray<FSRCoverSlot> Slots = Cover->GetSlots();
	for (const FSRCoverSlot& Slot : Slots)
	{
		if (!Cover->IsSlotOccupied(Slot.Index))
		{
			OccupySlot(Cover, Slot.Index);
		}
	}
}

void ASRCoverSelfTest::ReleaseOccupants()
{
	UWorld* World = GetWorld();
	for (const TWeakObjectPtr<APawn>& Entry : Occupants)
	{
		if (APawn* Occupant = Entry.Get())
		{
			if (World)
			{
				for (TActorIterator<ASRCoverActor> It(World); It; ++It)
				{
					It->ReleaseSlot(Occupant);
				}
			}
			Occupant->Destroy();
		}
	}
	Occupants.Reset();
}

void ASRCoverSelfTest::PrepareMarineAt(const FVector& Location, float YawDegrees)
{
	if (!Marine.IsValid())
	{
		return;
	}

	// Setup only: drop every key first, then place the Marine. No cover action is faked here.
	ReleaseAllInput();

	if (USRCoverComponent* Cover = Marine->GetCoverComponent())
	{
		Cover->ExitCover();
	}

	if (UCharacterMovementComponent* Move = Marine->GetCharacterMovement())
	{
		Move->StopMovementImmediately();
		Move->SetMovementMode(MOVE_Walking);
	}

	Marine->SetActorLocation(Location, false);
	Marine->SetActorRotation(FRotator(0.0f, YawDegrees, 0.0f));

	if (AController* Controller = Marine->GetController())
	{
		Controller->SetControlRotation(FRotator(0.0f, YawDegrees, 0.0f));
	}
}

APlayerController* ASRCoverSelfTest::GetPC() const
{
	if (!Marine.IsValid())
	{
		return nullptr;
	}
	return Cast<APlayerController>(Marine->GetController());
}

void ASRCoverSelfTest::SetKeyDown(const FKey& Key, bool bDown)
{
	if (!Key.IsValid() || bDown == DownKeys.Contains(Key))
	{
		return;
	}

	APlayerController* PC = GetPC();
	if (!PC)
	{
		return;
	}

	SRTestInput::SendKey(PC, Key, bDown);

	if (bDown)
	{
		DownKeys.Add(Key);
	}
	else
	{
		DownKeys.Remove(Key);
	}
}

void ASRCoverSelfTest::TapKey(const FKey& Key)
{
	SetKeyDown(Key, true);
	if (DownKeys.Contains(Key))
	{
		TapKeys.AddUnique(Key);
	}
}

void ASRCoverSelfTest::HoldMove(const FKey& Key)
{
	if (MoveKey == Key)
	{
		return;
	}

	if (MoveKey.IsValid())
	{
		SetKeyDown(MoveKey, false);
	}
	MoveKey = Key;
	if (Key.IsValid())
	{
		SetKeyDown(Key, true);
	}
}

void ASRCoverSelfTest::ReleaseAllInput()
{
	TArray<FKey> ToRelease = DownKeys;
	TapKeys.Reset();
	MoveKey = FKey();

	for (const FKey& Key : ToRelease)
	{
		SetKeyDown(Key, false);
	}
}

void ASRCoverSelfTest::ProcessTapReleases()
{
	TArray<FKey> ToRelease = MoveTemp(TapKeys);
	TapKeys.Reset();

	for (const FKey& Key : ToRelease)
	{
		SetKeyDown(Key, false);
	}
}

FString ASRCoverSelfTest::DescribeState() const
{
	if (!Marine.IsValid())
	{
		return TEXT("marine=missing");
	}

	const USRCoverComponent* Cover = Marine->GetCoverComponent();
	if (!Cover)
	{
		return TEXT("cover_component=missing");
	}

	const ASRCoverActor* Current = Cover->GetCurrentCover();
	const FSRCoverSlot Slot = Cover->GetCurrentSlot();
	const FVector Position = Marine->GetActorLocation();
	return FString::Printf(TEXT("state=%s cover=%s slot=%d offset=%.1f lean=%.2f from_face=%.1f pos=(%.0f,%.0f,%.0f)"),
		*CoverStateName(Cover->GetCoverState()), Current ? *Current->GetActorNameOrLabel() : TEXT("none"),
		Slot.Index, Cover->GetCoverOffset(), Cover->GetLeanAmount(),
		Current ? DistanceOutsideFace(Current) : 0.0f,
		Position.X, Position.Y, Position.Z);
}

FVector ASRCoverSelfTest::FaceCentre(const ASRCoverActor* Cover) const
{
	return Cover ? Cover->GetCoverOrigin() + Cover->GetCoverNormal() * (Cover->CoverDepth * 0.5f) : FVector::ZeroVector;
}

float ASRCoverSelfTest::DistanceOutsideFace(const ASRCoverActor* Cover) const
{
	if (!Cover || !Marine.IsValid())
	{
		return 0.0f;
	}
	return FVector::DotProduct(Marine->GetActorLocation() - FaceCentre(Cover), Cover->GetCoverNormal());
}
