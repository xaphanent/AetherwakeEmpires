#include "Tests/SRNetCoverTest.h"
#include "Tests/SRMarineTestComponent.h"
#include "Tests/SRNetTestSwitch.h"
#include "Tests/SRNetTestState.h"
#include "Tests/SRTestCoverComponent.h"


#include "Tests/SRTestInput.h"

#include "Cover/SRCoverActor.h"
#include "Cover/SRCoverComponent.h"
#include "Cover/SRCoverTypes.h"
#include "Components/CapsuleComponent.h"
#include "Engine/World.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "Components/StaticMeshComponent.h"
#include "Game/SRShootTarget.h"
#include "EngineUtils.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/CharacterMovementReplication.h"
#include "GameFramework/DamageType.h"
#include "GameFramework/GameStateBase.h"
#include "GameFramework/PlayerController.h"
#include "HAL/PlatformMisc.h"
#include "Kismet/GameplayStatics.h"
#include "Kismet/KismetSystemLibrary.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Player/SRMarineCharacter.h"
#include "Player/SRMarineMovementComponent.h"
#include "SRTunables.h"
#include "AetherwakeEmpires.h"
#include "Weapons/SRWeaponBase.h"

namespace
{
	USRMarineTestComponent* SRMarineTest(const ASRMarineCharacter* Marine)
	{
		return Marine ? Marine->FindComponentByClass<USRMarineTestComponent>() : nullptr;
	}
}

ASRNetCoverTest::ASRNetCoverTest()
{
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.TickInterval = 0.0f;
}

void ASRNetCoverTest::BeginPlay()
{
	Super::BeginPlay();
	ASRNetTestState::GetOrSpawn(GetWorld());
	bBlockDashMode = FParse::Param(FCommandLine::Get(), TEXT("SRBlockDash"));
	bGroundDashMode = FParse::Param(FCommandLine::Get(), TEXT("SRGroundDash"));
	bClientBlockMode = FParse::Param(FCommandLine::Get(), TEXT("SRClientBlock"));
	bTallCoverMode = FParse::Param(FCommandLine::Get(), TEXT("SRTallCover"));
	bSweepBlockedStartMode = FParse::Param(FCommandLine::Get(), TEXT("SRSweepBlockedStart"));
	bSlideDriftMode = FParse::Param(FCommandLine::Get(), TEXT("SRSlideDrift"));
	bStaleExitNetMode = FParse::Param(FCommandLine::Get(), TEXT("SRStaleExitCorrectionNet"));
	bWallSnapMode = FParse::Param(FCommandLine::Get(), TEXT("SRWallSnap"));
	ClientSnapLabel = bWallSnapMode ? TEXT("Wall_D") : TEXT("High_B");
	UE_LOG(LogAetherwakeEmpires, Warning, TEXT("SR cover replication test (server) starting, blocked dash case %s, ground dash case %s, slide drift case %s, stale exit network case %s, tall wall case %s, wall snap case %s. Waiting for a second player."),
		bBlockDashMode ? TEXT("on") : TEXT("off"), bGroundDashMode ? TEXT("on") : TEXT("off"),
		bSlideDriftMode ? TEXT("on") : TEXT("off"), bStaleExitNetMode ? TEXT("on") : TEXT("off"),
		bTallCoverMode ? TEXT("on") : TEXT("off"), bWallSnapMode ? TEXT("on") : TEXT("off"));
}

int32 ASRNetCoverTest::CountPlayers() const
{
	const AGameStateBase* GameState = GetWorld() ? GetWorld()->GetGameState<AGameStateBase>() : nullptr;
	return GameState ? GameState->PlayerArray.Num() : 0;
}

ASRMarineCharacter* ASRNetCoverTest::GetMarine() const
{
	return Cast<ASRMarineCharacter>(UGameplayStatics::GetPlayerCharacter(this, 0));
}

ASRMarineCharacter* ASRNetCoverTest::FindOtherMarine() const
{
	UWorld* World = GetWorld();
	if (!World)
	{
		return nullptr;
	}

	for (TActorIterator<ASRMarineCharacter> It(World); It; ++It)
	{
		// The host pawn is locally controlled. The other pawn belongs to the client.
		if (!It->IsLocallyControlled())
		{
			return *It;
		}
	}
	return nullptr;
}

void ASRNetCoverTest::RecordClientFirstStates(ASRMarineCharacter* Client)
{
	if (!Client)
	{
		return;
	}

	const USRCoverComponent* ClientCover = Client->GetCoverComponent();
	if (!bSawOtherSnap && ClientCover && ClientCover->IsInCover() && ClientCover->GetCurrentCover()
		&& ClientCover->GetCurrentCover()->GetActorNameOrLabel().Contains(ClientSnapLabel))
	{
		const ASRCoverActor* Cover = ClientCover->GetCurrentCover();
		bSawOtherSnap = true;
		OtherSnapSlot = ClientCover->GetCurrentSlot().Index;
		OtherSnapLocation = Client->GetActorLocation();
		bOtherSnapCoverCrouch = Client->IsCrouchingForCover();
		const FVector FaceCentre = Cover->GetCoverOrigin() + Cover->GetCoverNormal() * (Cover->CoverDepth * 0.5f);
		OtherSnapFaceDistance = static_cast<float>(FVector::DotProduct(OtherSnapLocation - FaceCentre, Cover->GetCoverNormal()));
		const UCapsuleComponent* Capsule = Client->GetCapsuleComponent();
		const USRTunables& Tune = USRTunables::Get();
		const float BaseGap = (Capsule ? Capsule->GetScaledCapsuleRadius() : 0.0f) + Tune.CoverSnapOffset;
		OtherSnapExpectedFace = FSRCoverMath::StandGap(Cover->CoverHeight, Tune.LowCoverMaxHeight, BaseGap, Tune.TallCoverStandBack);
	}
	if (!bSawClientSlide && (Client->IsSliding() || SRMarineTest(Client)->HasTestServerSlideStarted()))
	{
					bSawClientSlide = true;
			ClientSlideStartLocation = Client->GetSlideStartLocation();
			ClientSlideDirection = Client->GetSlideDirection();

	}
}

void ASRNetCoverTest::SampleClientSlide(ASRMarineCharacter* Client)
{
	if (!Client || !GetWorld())
	{
		return;
	}
	USRMarineTestComponent* TestState = Client->FindComponentByClass<USRMarineTestComponent>();
	if (!TestState)
	{
		return;
	}
	if (Client->IsSliding())
	{
		if (!bServerSlideActive)
		{
								bServerSlideActive = true;
				bServerSlideMotionStarted = false;
				// The server character records the true owner-reported start inside Server_StartSlide.
			// Do not resample it here: this tick can run after the copy has already moved.
			ServerSlideStartPosition = Client->GetSlideStartLocation();
			ServerSlideSamples.Reset();
		}
		else
		{
			const FVector Location = Client->GetActorLocation();
							if (!bServerSlideMotionStarted && FVector::Dist2D(Location, ServerSlideStartPosition) > 0.5f)
				{
					bServerSlideMotionStarted = true;
					ServerSlideSamples.Add(ServerSlideStartPosition);
				}
			if (bServerSlideMotionStarted)
			{
				if (ServerSlideSamples.Num() == 0 || FVector::Dist2D(Location, ServerSlideSamples.Last()) > 0.05f)
				{
					ServerSlideSamples.Add(Location);
				}
			}
		}
	}
			else if (bServerSlideActive)
	{
		bServerSlideActive = false;
		bServerSlideFinalized = true;
		if (!bServerSlideMotionStarted)
		{
			UE_LOG(LogAetherwakeEmpires, Warning,
				TEXT("[NetTest] host missed the active client slide window: no measured midpoint pose was recorded"));
		}
		else
		{
			const int32 ServerSlideSampleCount = ServerSlideSamples.Num();
			float TotalLength = 0.0f;
			for (int32 Index = 1; Index < ServerSlideSampleCount; ++Index)
			{
				TotalLength += FVector::Dist2D(ServerSlideSamples[Index - 1], ServerSlideSamples[Index]);
			}
			FVector MidPose = ServerSlideStartPosition;
			if (ServerSlideSampleCount > 0 && TotalLength > 0.0f)
			{
				const float Target = TotalLength * 0.5f;
				float Travelled = 0.0f;
				for (int32 Index = 1; Index < ServerSlideSampleCount; ++Index)
				{
					const float Segment = FVector::Dist2D(ServerSlideSamples[Index - 1], ServerSlideSamples[Index]);
					if (Travelled + Segment >= Target)
					{
						const float Alpha = Segment > 0.0f ? (Target - Travelled) / Segment : 0.0f;
						MidPose = FMath::Lerp(ServerSlideSamples[Index - 1], ServerSlideSamples[Index], Alpha);
						break;
					}
					Travelled += Segment;
				}
				if (bSlideDriftMode)
				{
					// Deliberate mismatch case: offset the server midpoint 10 cm sideways,
					// clearly past the fixed 2 cm progress limit, so the midpoint check must fail.
					const FVector SlideDir = (MidPose - ServerSlideStartPosition).GetSafeNormal2D();
					if (!SlideDir.IsNearlyZero())
					{
						MidPose += FVector(-SlideDir.Y, SlideDir.X, 0.0f) * 10.0f;
					}
				}
				TestState->SetTestServerSlideMid(MidPose);
			}
		}
	}
	else if (!bServerSlideFinalized && SRMarineTest(Client)->HasTestServerSlideStarted()
		&& SRMarineTest(Client)->HasTestServerSlideStart() && SRMarineTest(Client)->HasTestServerSlidePose())
	{
		// Do not invent a midpoint or duration: report the missed host window in the agreement checks.
		bServerSlideFinalized = true;
		UE_LOG(LogAetherwakeEmpires, Warning,
			TEXT("[NetTest] host missed the whole client slide window: no measured midpoint pose was recorded"));
	}
}

void ASRNetCoverTest::SendStaleExitNetCorrection(ASRMarineCharacter* Client)
{
	USRMarineMovementComponent* Move = Client ? Cast<USRMarineMovementComponent>(Client->GetCharacterMovement()) : nullptr;
	if (!Move)
	{
		return;
	}
	const FNetworkPredictionData_Server_Character* ServerData = Move->GetPredictionData_Server_Character();
	const float CurrentClientTime = ServerData ? ServerData->CurrentClientTimeStamp : 0.0f;
	const FVector Direction = Client->GetSlideDirection().GetSafeNormal2D();
	const FVector StaleLocation = Client->GetActorLocation() - Direction * 72.0f;

	// This response belongs to a client move from before the cover exit. Its old timestamp
	// keeps the client's one-second exit hold active when the response arrives during the slide.
	FClientAdjustment Adjustment;
	Adjustment.TimeStamp = CurrentClientTime - 1.0f;
	Adjustment.NewLoc = StaleLocation;
	Adjustment.NewVel = FVector::ZeroVector;
	Adjustment.NewRot = Client->GetActorRotation();
	Adjustment.MovementMode = static_cast<uint8>(Move->MovementMode);
	Adjustment.bAckGoodMove = false;
	Move->ServerSendMoveResponse(Adjustment);
	bStaleExitNetSent = true;
	UE_LOG(LogAetherwakeEmpires, Warning,
		TEXT("[NetTest] sent stale cover-exit correction over the network: timestamp %.3f (client now %.3f), location %s, %.1f cm behind server slide copy"),
		Adjustment.TimeStamp, CurrentClientTime, *StaleLocation.ToCompactString(), 72.0f);
}

void ASRNetCoverTest::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);

	if (bFinished)
	{
		return;
	}

	// One-frame taps end here, before this frame's phase logic.
	ProcessTapReleases();

	if (!bHostLagApplied)
	{
		bHostLagApplied = true;
		int32 RequestedHostLag = 0;
		if (FParse::Value(FCommandLine::Get(), TEXT("SRLag="), RequestedHostLag) && RequestedHostLag > 0)
		{
			if (APlayerController* LagPC = UGameplayStatics::GetPlayerController(this, 0))
			{
				LagPC->ConsoleCommand(FString::Printf(TEXT("Net PktLag=%d"), RequestedHostLag));
				LagPC->ConsoleCommand(FString::Printf(TEXT("Net PktLagVariance=%d"), FMath::Max(1, RequestedHostLag / 4)));
				UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[NetTest] host latency %d ms"), RequestedHostLag);
			}
		}
	}

	if (!bHostLossApplied)
	{
		bHostLossApplied = true;
		int32 RequestedHostLoss = 0;
		if (FParse::Value(FCommandLine::Get(), TEXT("SRHostLoss="), RequestedHostLoss) && RequestedHostLoss > 0)
		{
			if (APlayerController* LossPC = UGameplayStatics::GetPlayerController(this, 0))
			{
				LossPC->ConsoleCommand(FString::Printf(TEXT("Net PktLoss=%d"), RequestedHostLoss));
				UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[NetTest] host link packet loss %d percent"), RequestedHostLoss);
			}
		}
	}

	TotalTime += DeltaSeconds;
	StepTime += DeltaSeconds;

	// Record the client copy's first snap and slide on every tick, before the step logic,
	// so the checks use the state seen at that moment and not a later read.
	ASRMarineCharacter* ClientCopy = OtherMarine.IsValid() ? OtherMarine.Get() : FindOtherMarine();
	RecordClientFirstStates(ClientCopy);
	SampleClientSlide(ClientCopy);
	if (ClientCopy && ClientCopy->GetCoverComponent()
		&& ClientCopy->GetCoverComponent()->GetCoverState() == ESRCoverState::Vaulting)
	{
		bSawClientVault = true;
	}

	if (TotalTime > 75.0f)
	{
		Check(false, TEXT("replication test timeout"), TEXT("the sequence did not complete in 75 s"));
		Finish();
		return;
	}

	if (!Marine.IsValid())
	{
		Marine = GetMarine();
	}

	switch (Step)
	{
	case EStep::WaitForPlayers:
	{
		// The client must be connected before the sequence starts, or it misses the snap.
		if (CountPlayers() >= 2 && Marine.IsValid() && StepTime > 1.0f)
		{
			Check(true, TEXT("second player connected"), FString::Printf(TEXT("%d players"), CountPlayers()));

			LowCover = FindCoverByLabel(TEXT("Low_A"));
			VaultCover = FindCoverByLabel(TEXT("Vault_C"));
			DashCover = FindCoverByLabel(TEXT("C2C_G"));
			TallCover = FindCoverByLabel(TEXT("Wall_D"));
			if (Marine.IsValid() && VaultCover.IsValid()
				&& !FSRCoverMath::IsVaultable(VaultCover->CoverHeight, Marine->GetVaultHeightLimit()))
			{
				if (ASRCoverActor* Fallback = FindCoverByLabel(TEXT("Low_A")))
				{
					if (FSRCoverMath::IsVaultable(Fallback->CoverHeight, Marine->GetVaultHeightLimit()))
					{
						VaultCover = Fallback;
					}
				}
			}
			UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[NetTest] vault cover %s (height %.0f cm, limit %.1f cm)"),
				VaultCover.IsValid() ? *VaultCover->GetActorNameOrLabel() : TEXT("none"),
				VaultCover.IsValid() ? VaultCover->CoverHeight : 0.0f,
				Marine.IsValid() ? Marine->GetVaultHeightLimit() : 0.0f);

			const bool bCoversOk = bTallCoverMode
				? TallCover.IsValid()
				: LowCover.IsValid() && VaultCover.IsValid() && DashCover.IsValid() && TallCover.IsValid();
			if (!bCoversOk)
			{
				Check(false, TEXT("map covers"), TEXT("a cover used by the replication test is missing"));
				Finish();
				return;
			}

			// Tall wall case: Cover_Wall_D is the snap cover, so the tall-cover crouch and
			// stand-back run over the network on their own.
			ASRCoverActor* CoverA = (bTallCoverMode ? TallCover : LowCover).Get();
			const FVector Stand = CoverA->GetCoverOrigin() + CoverA->GetCoverNormal() * 150.0f;
			PrepareMarineAt(FVector(Stand.X, Stand.Y, 100.0f), (-CoverA->GetCoverNormal()).Rotation().Yaw);
			HoldMove(EKeys::W);
			BeginStep(bTallCoverMode ? EStep::TallSnapPrepare : EStep::Snap, 0.6f);
		}
		else if (StepTime > 30.0f)
		{
			Check(false, TEXT("second player connected"), FString::Printf(TEXT("only %d player(s) after 30 s"), CountPlayers()));
			Finish();
		}
		break;
	}

	case EStep::Snap:
	{
		if (!bStepActed && StepTime > 0.15f)
		{
			bStepActed = true;
			TapKey(EKeys::SpaceBar);
		}
		if (StepTime < StepDuration)
		{
			break;
		}

		const bool bInCover = Marine->GetCoverComponent() && Marine->GetCoverComponent()->IsInCover();
		Check(bInCover && CurrentCoverName().Contains(TEXT("Low_A")), TEXT("server snapped into cover"),
			FString::Printf(TEXT("cover=%s"), *CurrentCoverName()));

		ASRCoverActor* Vault = VaultCover.Get();
		const FVector Stand = Vault->GetCoverOrigin() + Vault->GetCoverNormal() * 150.0f;
		PrepareMarineAt(FVector(Stand.X, Stand.Y, 100.0f), (-Vault->GetCoverNormal()).Rotation().Yaw);
		HoldMove(EKeys::W);
		BeginStep(EStep::VaultEnter, 0.7f);
		break;
	}

	case EStep::VaultEnter:
	{
		if (!bStepActed && StepTime > 0.15f)
		{
			bStepActed = true;
			TapKey(EKeys::SpaceBar);
		}
		if (StepTime < StepDuration)
		{
			break;
		}

		Check(Marine->GetCoverComponent()->IsInCover(), TEXT("server in cover on the vaultable crate"), *CurrentCoverName());

		TapKey(EKeys::SpaceBar); // second press: vault
		HoldMove(FKey());
		BeginStep(EStep::VaultFlight, 2.0f);
		break;
	}

	case EStep::VaultFlight:
	{
		if (StepTime < StepDuration)
		{
			break;
		}

		const float Side = DistanceOutsideFace(VaultCover.Get());
		Check(Side < -40.0f, TEXT("server vaulted to the far side"),
			FString::Printf(TEXT("%.1f cm from the face (negative = far side)"), Side));

		ASRCoverActor* CoverA = LowCover.Get();
		const FVector Stand = CoverA->GetCoverOrigin() + CoverA->GetCoverNormal() * 150.0f;
		PrepareMarineAt(FVector(Stand.X, Stand.Y, 100.0f), (-CoverA->GetCoverNormal()).Rotation().Yaw);
		HoldMove(EKeys::W);
		BeginStep(EStep::DashPrepare, 0.7f);
		break;
	}

	case EStep::DashPrepare:
	{
		if (!bStepActed && StepTime > 0.15f)
		{
			bStepActed = true;
			TapKey(EKeys::SpaceBar);
		}
		if (StepTime < StepDuration)
		{
			break;
		}

		if (!Marine->GetCoverComponent()->IsInCover())
		{
			Check(false, TEXT("server in cover before the dash"), *CurrentCoverName());
			Finish();
			return;
		}

		const FVector Direction = (DashCover->GetCoverOrigin() - LowCover->GetCoverOrigin()).GetSafeNormal2D();
		FaceDirection(Direction);
		HoldMove(EKeys::W);
		TapKey(EKeys::LeftShift);
		BeginStep(EStep::DashWait, 3.0f);
		break;
	}

	case EStep::DashWait:
	{
		const bool bArrived = Marine->GetCoverComponent()->IsInCover() && CurrentCoverName().Contains(TEXT("C2C_G"));
		if (!bArrived && StepTime < StepDuration)
		{
			break;
		}

		Check(bArrived, TEXT("server dashed to the far cover"),
			FString::Printf(TEXT("state=%d cover=%s after %.1f s"),
				static_cast<int32>(Marine->GetCoverComponent()->GetCoverState()), *CurrentCoverName(), StepTime));

		BeginStep(EStep::ClientSnap, 2.0f);
		break;
	}

	case EStep::ClientSnap:
	{
		// Put the client's pawn in front of a free cover. The client then presses W and
		// Space with real keys, and must see its own snap before the server replies.
		if (!bStepActed)
		{
			bStepActed = true;
			OtherMarine = FindOtherMarine();
			if (ASRCoverActor* Cover = FindCoverByLabel(ClientSnapLabel))
			{
				const FVector Stand = Cover->GetCoverOrigin() + Cover->GetCoverNormal() * 150.0f;

				// Hold the slot the client will predict with a pawn the client cannot see. The
				// server must then reserve another slot, and the client must adopt it.
				BlockedSlotIndex = Cover->FindNearestFreeSlot(Stand);
				if (BlockedSlotIndex != INDEX_NONE && GetWorld())
				{
					const FTransform Where(Cover->GetSlot(BlockedSlotIndex).WorldLocation);
					APawn* Blocker = GetWorld()->SpawnActorDeferred<APawn>(APawn::StaticClass(), Where);
					if (Blocker)
					{
						Blocker->SetReplicates(false);
						Blocker->FinishSpawning(Where);
						Cover->ReserveSlot(Blocker, BlockedSlotIndex);
						SlotBlocker = Blocker;
					}
				}

				PrepareOtherMarineAt(FVector(Stand.X, Stand.Y, 100.0f), (-Cover->GetCoverNormal()).Rotation().Yaw);
			}
		}
		// The host Tick captures the snap on the first tick the copy is in High_B, so
		// the checks read that capture even if the client leaves cover at once.
		if (!bSawOtherSnap && StepTime < StepDuration)
		{
			break;
		}

		ASRCoverActor* CoverB = FindCoverByLabel(ClientSnapLabel);
		const bool bOtherInCover = bSawOtherSnap && CoverB;
		Check(bOtherInCover, TEXT("server sees the client's own cover snap"),
			bOtherInCover ? FString::Printf(TEXT("captured in %s on slot %d at %s"), *ClientSnapLabel, OtherSnapSlot, *OtherSnapLocation.ToCompactString())
			: TEXT("state=0, cover=none on every tick of the wait"));
		if (bWallSnapMode)
		{
			// Wall-snap case: the client's copy on Cover_Wall_D must hold the tall-cover crouch
			// and stand-back, read on the first tick the copy is in cover.
			const UCapsuleComponent* OtherCapsule = OtherMarine.IsValid() ? OtherMarine->GetCapsuleComponent() : nullptr;
			const float Radius = OtherCapsule ? OtherCapsule->GetScaledCapsuleRadius() : 0.0f;
			const USRTunables& Tune = USRTunables::Get();
			const float ExpectedFace = Radius + Tune.CoverSnapOffset + Tune.TallCoverStandBack;
			Check(bOtherInCover && bOtherSnapCoverCrouch, TEXT("server sees the client crouch behind the tall wall"),
				FString::Printf(TEXT("cover=%s coverCrouch=%d coverHeight=%.0f"), bOtherInCover ? *ClientSnapLabel : TEXT("none"),
					bOtherSnapCoverCrouch ? 1 : 0, CoverB ? CoverB->CoverHeight : 0.0f));
			Check(bOtherInCover && FMath::Abs(OtherSnapFaceDistance - OtherSnapExpectedFace) <= 4.0f,
				TEXT("server sees the client stand back from the tall wall"),
				FString::Printf(TEXT("%.1f cm from the face, expected %.1f cm (%.0f capsule + %.0f snap gap + %.0f tall stand-back), worst error %.1f cm (limit 4 cm)"),
					OtherSnapFaceDistance, OtherSnapExpectedFace, Radius, Tune.CoverSnapOffset, Tune.TallCoverStandBack,
					FMath::Abs(OtherSnapFaceDistance - OtherSnapExpectedFace)));
		}
		if (bOtherInCover)
		{
			const int32 Slot = OtherSnapSlot;
			Check(Slot != INDEX_NONE && CoverB->IsSlotOccupied(Slot), TEXT("client snap reserves a slot on the server"),
				FString::Printf(TEXT("slot index %d"), Slot));
			Check(Slot != INDEX_NONE && Slot != BlockedSlotIndex, TEXT("server gave the client another slot"),
				FString::Printf(TEXT("blocked slot %d, client got slot %d"), BlockedSlotIndex, Slot));

			if (Slot != INDEX_NONE)
			{
				const FSRCoverSlot ServerSlot = CoverB->GetSlot(Slot);
				const float Side = FVector::DotProduct(OtherSnapLocation - ServerSlot.WorldLocation, CoverB->GetCoverRight());
				Check(FMath::Abs(Side) < 10.0f, TEXT("client body sits on the server slot"),
					FString::Printf(TEXT("%.1f cm from the slot centre along the face"), Side));
			}
		}

		if (SlotBlocker.IsValid())
		{
			if (CoverB)
			{
				CoverB->ReleaseSlot(SlotBlocker.Get());
			}
			SlotBlocker->Destroy();
		}
		BeginStep(EStep::ClientSlideWait, 6.0f);
		break;
	}

	case EStep::ClientSlideWait:
	{
		// The client presses sprint and slide on its own pawn. Its local copy moves at once;
		// the server's copy must show the same slide and travel.
		ASRMarineCharacter* Other = OtherMarine.Get();
		if (!Other)
		{
			Check(false, TEXT("server sees the client's own slide"), TEXT("the client pawn is gone"));
			BeginStep(EStep::ClientVaultPrepare, 1.0f);
			break;
		}

		if (bStaleExitNetMode && !bStaleExitNetSent)
		{
			if (!bServerSlideActive)
			{
				StaleExitNetServerSlideTime = -1.0f;
			}
			else if (StaleExitNetServerSlideTime < 0.0f)
			{
				StaleExitNetServerSlideTime = StepTime;
			}
			else if (StepTime - StaleExitNetServerSlideTime >= 0.03f)
			{
				SendStaleExitNetCorrection(Other);
			}
		}

		if (bSweepBlockedStartMode && bSawClientSlide && !bSweepBlockedStartChecked)
		{
			bSweepBlockedStartChecked = true;
			USRMarineTestComponent* SweepTest = SRMarineTest(Other);
			const uint8 StartPathCode = SweepTest ? SweepTest->GetTestServerSlideStartPath() : 0;
			const ESRSlideStartPath StartPath = static_cast<ESRSlideStartPath>(StartPathCode);
			const bool bGuardSet = SweepTest && SweepTest->HasTestServerSlideSweepGuard();
			const float ReportGap = SweepTest ? SweepTest->GetTestServerSlideStartReportGapCm() : -1.0f;
			const FVector OwnStart = SweepTest ? SweepTest->GetTestServerSlideOwnStart() : FVector::ZeroVector;
			const bool bHasFinalStart = SweepTest && SweepTest->HasTestServerSlideStart();
			const FVector FinalStart = bHasFinalStart ? SweepTest->GetTestServerSlideStart() : FVector::ZeroVector;
			const FVector BlockerCentre = SweepTest ? SweepTest->GetTestServerSlideBlockerCentre() : FVector::ZeroVector;
			const bool bBlockerSpawned = SweepTest && SweepTest->DidTestServerSlideSpawnBlocker();
			const bool bOwnStartClear = SweepTest && SweepTest->IsTestServerSlideOwnStartClear();
			const float OwnStartGap = bGuardSet && bHasFinalStart ? FVector::Dist2D(OwnStart, FinalStart) : -1.0f;
			const float BlockerDistance = bBlockerSpawned ? FVector::Dist2D(OwnStart, BlockerCentre) : -1.0f;
			Check(bGuardSet && bBlockerSpawned && StartPath == ESRSlideStartPath::SweepBlockedFallback && ReportGap > 1.0f,
				TEXT("server slide start sweep is blocked"),
				FString::Printf(TEXT("path %s, blocker spawned %s at %s, reported-to-own gap %.1f cm; own start %s, final start %s"),
					SRSlideStartPathName(StartPath), bBlockerSpawned ? TEXT("yes") : TEXT("no"),
					*BlockerCentre.ToCompactString(), ReportGap, *OwnStart.ToCompactString(), *FinalStart.ToCompactString()));
			Check(bGuardSet && bHasFinalStart && OwnStartGap >= 0.0f && OwnStartGap <= 1.0f,
				TEXT("server copy stays at its own slide start"),
				FString::Printf(TEXT("%.1f cm from own start %s to final start %s"), OwnStartGap,
					*OwnStart.ToCompactString(), *FinalStart.ToCompactString()));
			Check(bGuardSet && bOwnStartClear,
				TEXT("server copy does not enter geometry at its own start"),
				FString::Printf(TEXT("capsule blocking overlap clear %s at %s; blocker %.1f cm from own start at %s"),
					bOwnStartClear ? TEXT("yes") : TEXT("no"), *FinalStart.ToCompactString(), BlockerDistance,
					*BlockerCentre.ToCompactString()));
		}
		// The host Tick captures the slide on the first tick it is visible. Record the check
		// at that moment, then wait for the server copy's own end event. It records its own
		// end pose there and does not move the copy to the owner's position.
		if (bSawClientSlide && !bClientSlideCheckLogged)
		{
			bClientSlideCheckLogged = true;
			Check(true, TEXT("server sees the client's own slide"),
				FString::Printf(TEXT("slide state on the server copy at %s"), *ClientSlideStartLocation.ToCompactString()));
		}
		const bool bSlideOver = bSawClientSlide && !Other->IsSliding();
		if (bSlideOver && ClientSlideEndStepTime < 0.0f)
		{
			ClientSlideEndStepTime = StepTime;
			bClientPostSlideStartCaptured = SRMarineTest(Other)->HasTestServerSlidePose();
			ClientPostSlideStartLocation = bClientPostSlideStartCaptured
				? SRMarineTest(Other)->GetTestServerSlideEnd() : FVector::ZeroVector;
			ClientPostSlideEndLocation = Other->GetActorLocation();
		}
		if (bSlideOver)
		{
			ClientPostSlideEndLocation = Other->GetActorLocation();
		}
		// Hold off the vault setup until the client has measured its own slide.
		const bool bSlideSettled = ClientSlideEndStepTime >= 0.0f && StepTime > ClientSlideEndStepTime + 0.8f;
		if (!bSlideSettled && StepTime < StepDuration)
		{
			break;
		}

		if (!bClientSlideCheckLogged)
		{
			bClientSlideCheckLogged = true;
			Check(false, TEXT("server sees the client's own slide"), TEXT("no slide state on the server copy"));
		}
		if (bSlideOver)
		{
			const FVector PostSlideMove = ClientPostSlideEndLocation - ClientPostSlideStartLocation;
			ClientPostSlideDistance = FVector::DotProduct(PostSlideMove, ClientSlideDirection);
		}
		Check(bSlideOver && bClientPostSlideStartCaptured && ClientPostSlideDistance > 20.0f,
			TEXT("server accepts client movement after the slide"),
			!bSlideOver ? FString(TEXT("the server copy never ran a slide"))
				: !bClientPostSlideStartCaptured ? FString(TEXT("the server copy did not record its slide end pose"))
				: FString::Printf(TEXT("server copy moved %.1f cm along the slide direction after its slide ended, from %s to %s"),
					ClientPostSlideDistance, *ClientPostSlideStartLocation.ToCompactString(), *ClientPostSlideEndLocation.ToCompactString()));
		// The client compares its own end pose with this copy, so the travel is not checked here.

		BeginStep(EStep::ClientVaultPrepare, 1.0f);
		break;
	}

	case EStep::ClientVaultPrepare:
	{
		// Put the client's pawn in front of the vaultable crate. The client then enters
		// cover and vaults with real keys.
		if (!bStepActed)
		{
			bStepActed = true;
			OtherMarine = FindOtherMarine();
			if (ASRCoverActor* Vault = VaultCover.Get())
			{
				const FVector Stand = Vault->GetCoverOrigin() + Vault->GetCoverNormal() * 150.0f;
				PrepareOtherMarineAt(FVector(Stand.X, Stand.Y, 100.0f), (-Vault->GetCoverNormal()).Rotation().Yaw);
			}
		}
		if (StepTime < StepDuration)
		{
			break;
		}

		BeginStep(EStep::ClientVaultWait, 4.0f);
		break;
	}

	case EStep::ClientVaultWait:
	{
		ASRMarineCharacter* Other = OtherMarine.Get();
		if (!Other)
		{
			Check(false, TEXT("server sees the client's own vault"), TEXT("the client pawn is gone"));
			BeginStep(EStep::ClientDashPrepare, 1.0f);
			break;
		}

		const USRCoverComponent* OtherCover = Other->GetCoverComponent();
		const bool bVaultingNow = OtherCover && OtherCover->GetCoverState() == ESRCoverState::Vaulting;
		if (bVaultingNow)
		{
			bSawClientVault = true;
		}

		// Check when the vault state ends, so the reading is the landing, not mid-air.
		const bool bVaultOver = bSawClientVault && !bVaultingNow;
		if (!bVaultOver && StepTime < StepDuration)
		{
			break;
		}

		ClientVaultEndLocation = Other->GetActorLocation();
		if (USRMarineTestComponent* OtherTest = Other->FindComponentByClass<USRMarineTestComponent>())
		{
			OtherTest->SetTestServerVaultLanding(ClientVaultEndLocation);
		}
		Check(bSawClientVault, TEXT("server sees the client's own vault"),
			bSawClientVault ? TEXT("Vaulting state on the server copy") : TEXT("no Vaulting state on the server copy"));
		// The client compares its own landing with this copy, so the offset is not checked here.

		BeginStep(EStep::ClientDashPrepare, 1.0f);
		break;
	}

	case EStep::ClientDashPrepare:
	{
		// Put the client's pawn in front of the far cover, for its own owner-side dash back.
		// Re-send the spot until the client reports that it is standing still on it. The client
		// does not enter cover until the host starts watching, so repeats cannot pull it away
		// from an entry that is already under way.
		if (!bStepActed)
		{
			bStepActed = true;
			OtherMarine = FindOtherMarine();
			if (ASRMarineCharacter* Found = OtherMarine.Get())
			{
				if (USRMarineTestComponent* FoundTest = Found->FindComponentByClass<USRMarineTestComponent>())
				{
					FoundTest->ResetTestDashPlacement();
				}
			}
			// The host still sits in its Cover_C2C_G slot, 115 cm from the face after the tall-wall
			// stand-back. That spot is on the client's dash line from the C2C_G stand spot, so move
			// the host to the open north-east floor where only the test's own blockers sit.
			PrepareMarineAt(FVector(350.0f, 500.0f, 100.0f), 0.0f);
		}
		ASRCoverActor* Cover = DashCover.Get();
		ASRMarineCharacter* Other = OtherMarine.Get();
		const FVector Stand = Cover ? Cover->GetCoverOrigin() + Cover->GetCoverNormal() * 150.0f : FVector::ZeroVector;
		const USRCoverComponent* OtherCoverNow = Other ? Other->GetCoverComponent() : nullptr;
		const bool bClientBusy = OtherCoverNow && OtherCoverNow->GetCoverState() != ESRCoverState::None;
		// The client's own copy can end its vault a few tens of milliseconds after the server's
		// copy. A teleport that arrives before that is overwritten by the rest of the vault arc,
		// so wait a short settle time. The client then records its landing before the move.
		const bool bVaultSettled = StepTime >= 0.2f;
		if (Cover && Other && !bClientPlacedOnce && !bClientBusy && bVaultSettled)
		{
			ClientDashPlacementCount = 1;
			ClientDashLastPlaceTime = StepTime;
			PrepareOtherMarineAt(FVector(Stand.X, Stand.Y, 100.0f), (-Cover->GetCoverNormal()).Rotation().Yaw, ClientDashPlacementCount);
			bClientPlacedOnce = true;
		}
		if (!bClientPlacedOnce)
		{
			if (StepTime < StepDuration)
			{
				break;
			}
		}
		else if (Other && !SRMarineTest(Other)->WasTestClientDashPlacementAcked())
		{
			const bool bTimedOut = StepTime >= StepDuration;
			// Wait for the client's acknowledgement before re-applying. The acknowledgement
			// crosses the link, so a short 50 ms retry sends several copies of the same spot.
			if (!bTimedOut && StepTime - ClientDashLastPlaceTime >= 0.5f)
			{
				++ClientDashPlacementCount;
				ClientDashLastPlaceTime = StepTime;
				PrepareOtherMarineAt(FVector(Stand.X, Stand.Y, 100.0f), (-Cover->GetCoverNormal()).Rotation().Yaw, ClientDashPlacementCount);
			}
			if (!bTimedOut)
			{
				break;
			}
		}
		else if (Other && !SRMarineTest(Other)->WasTestClientDashSpotReady())
		{
			if (StepTime < StepDuration)
			{
				break;
			}
		}

		if (Other && !bClientDashPlacementLogged)
		{
			bClientDashPlacementLogged = true;
			if (!SRMarineTest(Other)->WasTestClientDashSpotReady() || !SRMarineTest(Other)->WasTestClientDashPlacementAcked())
			{
				Check(false, TEXT("client dash placement"),
					FString::Printf(TEXT("%d tries (%d re-applies), client missed first: %s, spot ready: %s, ack: %s"),
						ClientDashPlacementCount, FMath::Max(0, ClientDashPlacementCount - 1),
						SRMarineTest(Other)->DidTestClientMissFirstPlacement() ? TEXT("yes") : TEXT("no"),
						SRMarineTest(Other)->WasTestClientDashSpotReady() ? TEXT("yes") : TEXT("no"),
						SRMarineTest(Other)->WasTestClientDashPlacementAcked() ? TEXT("yes") : TEXT("no")));
			}
		}

		DashCoverFrames.Reset();
		DashCoverFrameCount = 0;
		bHasDashCoverState = false;
		LastDashCoverActor.Reset();
		LastDashCoverSlot = INDEX_NONE;
		BeginStep(EStep::ClientDashWait, 8.0f);
		break;
	}

	case EStep::ClientDashWait:
	{
		ASRMarineCharacter* Other = OtherMarine.Get();
		const USRCoverComponent* OtherCover = Other ? Other->GetCoverComponent() : nullptr;
		if (!Other || !OtherCover)
		{
			Check(false, TEXT("server sees the client's own dash"), TEXT("the client pawn is gone"));
			BeginStep(EStep::SlidePrepare, 1.5f);
			break;
		}

		if (OtherCover->GetCoverState() == ESRCoverState::CoverToCover)
		{
			bSawClientDash = true;
		}

		// Record the state only on the ticks where it changes. A check that fails on a one-off
		// state then has the whole sequence, without one entry for every frame of the wait.
		{
			const ASRCoverActor* CoverNow = OtherCover->GetCurrentCover();
			const uint8 StateCode = OtherCover->GetCoverState() == ESRCoverState::InCover ? 1 : 0;
			const int32 SlotNow = OtherCover->GetCurrentSlot().Index;
			++DashCoverFrameCount;
			if (!bHasDashCoverState || StateCode != LastDashCoverStateCode
				|| CoverNow != LastDashCoverActor.Get() || SlotNow != LastDashCoverSlot)
			{
				bHasDashCoverState = true;
				LastDashCoverStateCode = StateCode;
				LastDashCoverActor = CoverNow;
				LastDashCoverSlot = SlotNow;
				const TCHAR* StateName = StateCode == 1 ? TEXT("InCover") : TEXT("other");
				const FString CoverLabel = CoverNow ? CoverNow->GetActorNameOrLabel() : FString(TEXT("cover=none"));
				DashCoverFrames.Add(FString::Printf(TEXT("%.3f s %s/%s/slot %d"), StepTime, StateName, *CoverLabel, SlotNow));
			}
		}

		// Ground-dash case: put a gentle ramp and then a step on the line once the dash runs, and
		// track where the server's copy goes. Both enter the lane after the dash check, so only
		// the sweep inside the dash can see them.
		if (bGroundDashMode)
		{
			if (bSawClientDash && !RampProp && !StepProp)
			{
				UStaticMesh* Cube = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
				const FVector Lane = Other->GetActorLocation();
				// A ramp 140 cm long that rises 25 cm: its top face is 10 degrees from level, so its
				// normal is 0.98 and the dash sweep treats it as a floor, not as a wall.
				const float RampLength = 160.0f;
				const float RampRise = 25.0f;
				const float RampAngle = FMath::RadiansToDegrees(FMath::Atan2(RampRise, RampLength));
				// The dash starts in the tall-wall slot of Cover_C2C_G (115 cm from the face), so the
				// lane is 60 cm shorter than from an ordinary low cover slot. The ramp and step sit
				// at the same place relative to Cover_Low_A as before the tall stand-back.
				RampStartX = Lane.X + 60.0f;
				RampEndX = RampStartX + RampLength;
				// A step with a vertical face 40 cm tall, after the ramp.
				StepFaceX = RampEndX + 50.0f;
				if (Cube)
				{
					const float TopMidX = (RampStartX + RampEndX) * 0.5f;
					const float HalfThick = 20.0f;
					const float Rad = FMath::DegreesToRadians(RampAngle);
					const FVector RampCentre(TopMidX - HalfThick * FMath::Sin(Rad), Lane.Y, RampRise * 0.5f - HalfThick * FMath::Cos(Rad));
					FActorSpawnParameters SpawnParams;
					SpawnParams.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
					RampProp = GetWorld()->SpawnActor<AStaticMeshActor>(AStaticMeshActor::StaticClass(),
						FTransform(FRotator(RampAngle, 0.0f, 0.0f), RampCentre), SpawnParams);
					if (RampProp)
					{
						UStaticMeshComponent* Mesh = RampProp->GetStaticMeshComponent();
						Mesh->SetMobility(EComponentMobility::Movable);
						Mesh->SetStaticMesh(Cube);
						RampProp->SetActorScale3D(FVector(FMath::Sqrt(RampLength * RampLength + RampRise * RampRise) / 100.0f, 3.0f, 0.4f));
						RampProp->SetReplicates(true);
					}
					const FVector StepCentre(StepFaceX + 50.0f, Lane.Y, 20.0f);
					StepProp = GetWorld()->SpawnActor<AStaticMeshActor>(AStaticMeshActor::StaticClass(),
						FTransform(FRotator::ZeroRotator, StepCentre), SpawnParams);
					if (StepProp)
					{
						UStaticMeshComponent* Mesh = StepProp->GetStaticMeshComponent();
						Mesh->SetMobility(EComponentMobility::Movable);
						Mesh->SetStaticMesh(Cube);
						StepProp->SetActorScale3D(FVector(1.0f, 3.0f, 0.4f));
						StepProp->SetReplicates(true);
					}
				}
				GroundDashMaxX = -1.0e9f;
				GroundDashZMin = 1.0e9f;
				GroundDashZMax = -1.0e9f;
			}
			if (bSawClientDash && OtherCover->GetCoverState() == ESRCoverState::CoverToCover)
			{
				const FVector Now = Other->GetActorLocation();
				GroundDashMaxX = FMath::Max(GroundDashMaxX, Now.X);
				GroundDashZMin = FMath::Min(GroundDashZMin, Now.Z);
				GroundDashZMax = FMath::Max(GroundDashZMax, Now.Z);
			}
		}

		// Blocked-dash case: put a board in the lane once the dash runs, then track how close the
		// server's copy comes to it. The board can only replicate after the dash has started.
		if (bBlockDashMode)
		{
			if (bSawClientDash && !BlockBoard)
			{
				// 260 cm ahead, not 320: the dash starts 60 cm closer in the tall-wall C2C_G slot, so
				// the board keeps its old distance from the Cover_Low_A slot and its placement.
				const FVector Ahead = Other->GetActorLocation() + FVector(260.0f, 0.0f, 0.0f);
				FActorSpawnParameters SpawnParams;
				SpawnParams.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
				BlockBoard = GetWorld()->SpawnActor<ASRShootTarget>(ASRShootTarget::StaticClass(),
					FTransform(FRotator::ZeroRotator, FVector(Ahead.X, Ahead.Y, 0.0f)), SpawnParams);
				BlockMinGap = -1.0f;
			}
			if (BlockBoard)
			{
				const float Gap = FVector::Dist2D(Other->GetActorLocation(), BlockBoard->GetActorLocation());
				BlockMinGap = BlockMinGap < 0.0f ? Gap : FMath::Min(BlockMinGap, Gap);
			}
		}

		const bool bArrived = bSawClientDash && OtherCover->IsInCover() && OtherCover->GetCurrentCover()
			&& OtherCover->GetCurrentCover()->GetActorNameOrLabel().Contains(TEXT("Low_A"));
		const int32 Slot = OtherCover->GetCurrentSlot().Index;
		const bool bSlotHeld = OtherCover->GetCurrentCover() && Slot != INDEX_NONE && OtherCover->GetCurrentCover()->IsSlotOccupied(Slot);

		// There is no settle window and no 0.3 s wait. Read on the first tick where the copy
		// has seen its own dash, is in Cover_Low_A, and holds the slot it reports. An arrival
		// report without a held slot is not accepted; this waits for a later tick or the
		// timeout, and the final check rejects a copy that never holds a slot.
		const bool bReady = bArrived && bSlotHeld;
		// A blocked dash never arrives, so that case runs the step for its full length instead.
		if ((bBlockDashMode || bGroundDashMode || bClientBlockMode) ? StepTime < StepDuration : (!bReady && StepTime < StepDuration))
		{
			break;
		}

		ClientDashLanding = Other->GetActorLocation();
		// Send the server's copy pose to the client, for the landing agreement check.
		if (USRMarineTestComponent* OtherTest = Other->FindComponentByClass<USRMarineTestComponent>())
		{
			OtherTest->SetTestServerDashLanding(ClientDashLanding);
		}
		Check(bSawClientDash, TEXT("server sees the client's own dash"),
			bSawClientDash ? TEXT("CoverToCover state on the server copy") : TEXT("no CoverToCover state on the server copy"));
		const int32 FailuresBefore = Failures;
		if (bGroundDashMode)
		{
			// The copy may walk on after the dash stops, so read the point where the dash stopped.
			const USRTestCoverComponent* TestOtherCover = Cast<USRTestCoverComponent>(OtherCover);
			const FVector OtherStop = TestOtherCover ? TestOtherCover->GetDashBlockStopForTest() : FVector::ZeroVector;
			const FVector StopPoint = OtherStop.IsNearlyZero() ? ClientDashLanding : OtherStop;
			// Did the sweep keep going over the ramp, or stop on it? The sweep places the copy on
			// the fixed line, so the Z range shows whether the body stayed on that line.
			const float ReachedX = FMath::Max(GroundDashMaxX, StopPoint.X);
			const float PassedRamp = ReachedX - RampEndX;
			Check(PassedRamp > 5.0f, TEXT("dash crosses the gentle slope without stopping"),
				FString::Printf(TEXT("dash reached X %.0f, %.0f cm past the ramp end at X %.0f; Z went %.1f to %.1f while the line is at 98.4"),
					ReachedX, PassedRamp, RampEndX, GroundDashZMin, StopPoint.Z));
			// The step face is vertical, so the sweep must stop the dash before it.
			const float StepShort = StepFaceX - StopPoint.X;
			Check(!StopPoint.IsNearlyZero() && StepShort >= 10.0f && StepShort <= 80.0f, TEXT("dash stops at the step"),
				StopPoint.IsNearlyZero() ? FString(TEXT("no stop point"))
					: FString::Printf(TEXT("stopped %.1f cm before the step face at X %.0f, at %s"),
						StepShort, StepFaceX, *StopPoint.ToCompactString()));
			Check(OtherCover->GetCoverState() == ESRCoverState::None && !OtherCover->GetCurrentCover(),
				TEXT("server copy has no cover state at the stop"),
				FString::Printf(TEXT("state %d, cover=%s at %s"), static_cast<int32>(OtherCover->GetCoverState()),
					OtherCover->GetCurrentCover() ? *OtherCover->GetCurrentCover()->GetActorNameOrLabel() : TEXT("none"),
					*StopPoint.ToCompactString()));
		}
		else if (bClientBlockMode)
		{
			// The blocker exists only on the client. This copy never saw it, so it must have
			// stopped on the owner's report, at the same point the owner stopped.
			const FVector Reported = SRMarineTest(Other)->GetTestClientDashStop();
			const float ReportGap = Reported.IsNearlyZero() ? -1.0f : FVector::Dist2D(ClientDashLanding, Reported);
			Check(ReportGap >= 0.0f && ReportGap <= 40.0f, TEXT("server copy stops on the client's stop report"),
				ReportGap >= 0.0f
					? FString::Printf(TEXT("%.1f cm apart (limit 40 cm), copy %s vs report %s"),
						ReportGap, *ClientDashLanding.ToCompactString(), *Reported.ToCompactString())
					: TEXT("the client sent no stop point"));
			Check(OtherCover->GetCoverState() == ESRCoverState::None && !OtherCover->GetCurrentCover(),
				TEXT("server copy has no cover state at the stop"),
				FString::Printf(TEXT("state %d, cover=%s at %s"), static_cast<int32>(OtherCover->GetCoverState()),
					OtherCover->GetCurrentCover() ? *OtherCover->GetCurrentCover()->GetActorNameOrLabel() : TEXT("none"),
					*ClientDashLanding.ToCompactString()));
		}
		else if (bBlockDashMode)
		{
			const float FinalGap = BlockBoard ? FVector::Dist2D(ClientDashLanding, BlockBoard->GetActorLocation()) : -1.0f;
			Check(BlockBoard && FinalGap > 40.0f, TEXT("server copy stops short of the blocker"),
				BlockBoard ? FString::Printf(TEXT("stopped %.1f cm from the board at %s, cover=%s"),
					FinalGap, *BlockBoard->GetActorLocation().ToCompactString(),
					OtherCover->GetCurrentCover() ? *OtherCover->GetCurrentCover()->GetActorNameOrLabel() : TEXT("none"))
					: TEXT("no blocker was placed"));
			Check(BlockBoard && BlockMinGap > 40.0f, TEXT("server copy never passes the blocker"),
				FString::Printf(TEXT("closest approach %.1f cm over %d frames"), BlockMinGap, DashCoverFrameCount));
			// A dash that stops on a blocker must not leave the copy in cover.
			Check(OtherCover->GetCoverState() == ESRCoverState::None && !OtherCover->GetCurrentCover(),
				TEXT("server copy has no cover state at the stop"),
				FString::Printf(TEXT("state %d, cover=%s at %s"), static_cast<int32>(OtherCover->GetCoverState()),
					OtherCover->GetCurrentCover() ? *OtherCover->GetCurrentCover()->GetActorNameOrLabel() : TEXT("none"),
					*ClientDashLanding.ToCompactString()));
		}
		else
		{
			Check(bArrived && bSlotHeld, TEXT("client dash arrives on the server"),
				FString::Printf(TEXT("cover=%s slot=%d at %s"),
					OtherCover->GetCurrentCover() ? *OtherCover->GetCurrentCover()->GetActorNameOrLabel() : TEXT("none"),
					Slot, *ClientDashLanding.ToCompactString()));
		}

		if (Failures > FailuresBefore)
		{
			// The array holds only the states that differ from the one before, so a one-off frame
			// is easy to find and the line stays short.
			const FString Sequence = FString::Join(DashCoverFrames, TEXT(", "));
			const FString SequenceLine = FString::Printf(
				TEXT("cover state during the client dash wait (%d frames, changes only): %s"),
				DashCoverFrameCount, Sequence.IsEmpty() ? TEXT("no frames") : *Sequence);
			Results.Add(SequenceLine);
		}

		BeginStep(EStep::ClientRejectPrepare, 2.5f);
		break;
	}

	case EStep::ClientRejectPrepare:
	{
		// Take the client out of the cover it dashed into, put it in front of a free cover,
		// then fill every slot with pawns the client cannot see. Its next snap must be refused.
		// Wait first: a teleport now would cut the client's own dash short.
		if (!bStepActed && StepTime > StepDuration)
		{
			bStepActed = true;
			if (!OtherMarine.IsValid())
			{
				OtherMarine = FindOtherMarine();
			}
			ASRMarineCharacter* Other = OtherMarine.Get();
			RejectCover = FindCoverByLabel(TEXT("C2C_G"));
			if (!Other || !RejectCover.IsValid())
			{
				Check(false, TEXT("server refuses the client's snap with every slot taken"),
					TEXT("the client pawn or the cover is missing"));
				BeginStep(EStep::SlidePrepare, 1.5f);
				break;
			}
			if (USRCoverComponent* OtherCover = Other->GetCoverComponent())
			{
				OtherCover->ExitCover();
			}
			const FVector Stand = RejectCover->GetCoverOrigin() + RejectCover->GetCoverNormal() * 150.0f;
			PrepareOtherMarineAt(FVector(Stand.X, Stand.Y, 100.0f), (-RejectCover->GetCoverNormal()).Rotation().Yaw);
			FillAllSlots(RejectCover.Get());
			RejectSlotCount = RejectCover->GetSlotCount();
			RejectBlockerCount = RejectBlockers.Num();
		}
		if (bStepActed)
		{
			BeginStep(EStep::ClientRejectWait, 7.0f);
		}
		break;
	}

	case EStep::ClientRejectWait:
	{
		ASRMarineCharacter* Other = OtherMarine.Get();
		const USRCoverComponent* OtherCover = Other ? Other->GetCoverComponent() : nullptr;
		if (!Other || !OtherCover)
		{
			Check(false, TEXT("server refuses the client's snap with every slot taken"), TEXT("the client pawn is gone"));
			BeginStep(EStep::SlidePrepare, 1.5f);
			break;
		}
		if (StepTime < StepDuration)
		{
			break;
		}

		const bool bNotInCover = !OtherCover->IsInCover() && OtherCover->GetCurrentCover() == nullptr;
		Check(bNotInCover, TEXT("server refuses the client's snap with every slot taken"),
			FString::Printf(TEXT("%d slots, %d filled by test pawns, %d already held, client state=%d, cover=%s"),
				RejectSlotCount, RejectBlockerCount, FMath::Max(0, RejectSlotCount - RejectBlockerCount),
				static_cast<int32>(OtherCover->GetCoverState()),
				OtherCover->GetCurrentCover() ? *OtherCover->GetCurrentCover()->GetActorNameOrLabel() : TEXT("none")));

		for (const TWeakObjectPtr<APawn>& Entry : RejectBlockers)
		{
			if (APawn* Blocker = Entry.Get())
			{
				if (RejectCover.IsValid())
				{
					RejectCover->ReleaseSlot(Blocker);
				}
				Blocker->Destroy();
			}
		}
		RejectBlockers.Reset();
		BeginStep(EStep::SlidePrepare, 1.5f);
		break;
	}

	case EStep::SlidePrepare:
	{
		if (!bStepActed && StepTime > 0.3f)
		{
			bStepActed = true;
			if (USRCoverComponent* Cover = Marine->GetCoverComponent())
			{
				Cover->ExitCover();
			}
			// Clear lane east: about 16 m of room, so the sprint and the slide do not hit the wall.
			PrepareMarineAt(FVector(400.0f, -1200.0f, 100.0f), 0.0f);
			HoldMove(EKeys::W);
			SetKeyDown(EKeys::LeftShift, true);
		}
		if (StepTime < StepDuration)
		{
			break;
		}

		const float Speed = Marine->GetVelocity().Size2D();
		Check(Speed > 500.0f, TEXT("sprint reaches speed before the slide"),
			FString::Printf(TEXT("%.0f cm/s after %.2f s"), Speed, StepTime));

								SlideStartLocation = Marine->GetActorLocation();
			SlidePeakSpeed = 0.0f;
			TapKey(EKeys::LeftControl);
		// Release the stick and sprint, or walk acceleration fights the slide.
		HoldMove(FKey());
		SetKeyDown(EKeys::LeftShift, false);
		bSlideStartedChecked = false;
		bSlideChecksDone = false;
		bSlideStopRecorded = false;
		SlideStopStartStep = -1.0f;
		BeginStep(EStep::SlideWait, 1.6f);
		break;
	}

	case EStep::SlideWait:
	{
		// Enhanced Input acts on the tick after the press, and the movement tick then
		// brakes the slide. Track the peak to see the speed the slide set.
		SlidePeakSpeed = FMath::Max(SlidePeakSpeed, Marine->GetVelocity().Size2D());

		if (!bSlideStartedChecked)
		{
			const bool bSliding = Marine->IsSliding();
			if (bSliding || StepWaitTimedOut(0.5f))
			{
				bSlideStartedChecked = true;
				Check(bSliding, TEXT("evade starts a slide"),
					FString::Printf(TEXT("bIsSliding=%s"), bSliding ? TEXT("true") : TEXT("false")));
			}
		}
		// The stop: from the end of the slide until the pawn is slow again, so the feel of the
		// brake can be read as a distance and a time, not only as a burst length.
		if (!Marine->IsSliding() && !bSlideStopRecorded)
		{
			if (SlideStopStartStep < 0.0f)
			{
				SlideStopStartStep = StepTime;
				SlideStopStartLocation = Marine->GetActorLocation();
				SlideEndSpeed = Marine->GetVelocity().Size2D();
			}
			if (Marine->GetVelocity().Size2D() < 50.0f || StepTime - SlideStopStartStep > 0.8f)
			{
				SlideStopSeconds = StepTime - SlideStopStartStep;
				SlideStopEndLocation = Marine->GetActorLocation();
				SlideStopDistance = FVector::Dist2D(SlideStopStartLocation, SlideStopEndLocation);
				bSlideStopRecorded = true;
			}
		}

		if (bSlideChecksDone && (bSlideStopRecorded || StepTime >= StepDuration))
		{
			// Tall wall cover: snap onto Cover_Wall_D so the tall-cover crouch and stand-back
			// run over the network, then leave with Space and go on to the fire and death checks.
			ASRCoverActor* Wall = TallCover.Get();
			const FVector Stand = Wall->GetCoverOrigin() + Wall->GetCoverNormal() * 150.0f;
			PrepareMarineAt(FVector(Stand.X, Stand.Y, 100.0f), (-Wall->GetCoverNormal()).Rotation().Yaw);
			HoldMove(EKeys::W);
			BeginStep(EStep::TallSnapPrepare, 0.6f);
			break;
		}

		// Wait for the captured slide end and the post-slide stop, not a fixed time. A frame
		// hitch near the end must not change the measured slide and post-slide travel.
		USRMarineTestComponent* SlideTest = SRMarineTest(Marine.Get());
		const bool bSlidePosesCaptured = !Marine->IsSliding() && SlideTest
			&& SlideTest->HasTestCapturedSlideStart() && SlideTest->HasTestCapturedSlideEnd();
		const bool bSlideTravelRecorded = bSlidePosesCaptured && bSlideStopRecorded;
		if (!bSlideChecksDone && !bSlideTravelRecorded && StepTime < StepDuration)
		{
			break;
		}
		if (bSlideChecksDone)
		{
			break;
		}
		bSlideChecksDone = true;

		const float ExpectedSpeed = USRTunables::Get().SlideSpeed * FMath::Max(0.1f, Marine->GetArmorSpeedScale());
		Check(SlidePeakSpeed > ExpectedSpeed - 80.0f && SlidePeakSpeed <= ExpectedSpeed + 5.0f, TEXT("slide uses the configured slide speed"),
			FString::Printf(TEXT("peak %.0f cm/s, expected %.0f to %.0f (%.0f x %.2f armor scale)"),
				SlidePeakSpeed, ExpectedSpeed - 80.0f, ExpectedSpeed + 5.0f,
				USRTunables::Get().SlideSpeed, Marine->GetArmorSpeedScale()));

		const FVector CapturedSlideStart = bSlidePosesCaptured ? SlideTest->GetTestCapturedSlideStart() : FVector::ZeroVector;
		const FVector CapturedSlideEnd = bSlidePosesCaptured ? SlideTest->GetTestCapturedSlideEnd() : FVector::ZeroVector;
		const float SlideDistance = bSlideTravelRecorded
			? FVector::Dist2D(CapturedSlideStart, SlideStopEndLocation) : -1.0f;
		// The slide and its short post-slide braking travel should carry most of the burst,
		// not stop at walk speed. The burst is SlideSpeed x SlideDuration; the band is unchanged.
		const USRTunables& Tune = USRTunables::Get();
		const float BurstDistance = Tune.SlideSpeed * Tune.SlideDuration * FMath::Max(0.1f, Marine->GetArmorSpeedScale());
		Check(bSlideTravelRecorded && SlideDistance > BurstDistance * 0.8f && SlideDistance <= BurstDistance,
			TEXT("slide carries the intended distance"),
			bSlideTravelRecorded
				? FString::Printf(TEXT("%.1f cm from captured slide start %s through slide end %s to stop %s, target %.1f to %.1f cm (80%% to 100%% of the %.0f cm burst)"),
					SlideDistance, *CapturedSlideStart.ToCompactString(), *CapturedSlideEnd.ToCompactString(),
					*SlideStopEndLocation.ToCompactString(), BurstDistance * 0.8f, BurstDistance, BurstDistance)
				: FString(TEXT("the slide poses or post-slide stop were not captured")));
		break;
	}

	case EStep::TallSnapPrepare:
	{
		if (!bStepActed && StepTime > 0.15f)
		{
			bStepActed = true;
			TapKey(EKeys::SpaceBar);
		}
		if (StepTime < StepDuration)
		{
			break;
		}

		ASRCoverActor* Wall = TallCover.Get();
		const bool bInTall = Marine->GetCoverComponent() && Marine->GetCoverComponent()->IsInCover()
			&& CurrentCoverName().Contains(TEXT("Wall_D"));
		Check(bInTall, TEXT("server snapped to the tall wall"),
			FString::Printf(TEXT("cover=%s"), *CurrentCoverName()));
		const float FaceDistance = DistanceOutsideFace(Wall);
		const float Radius = Marine->GetCapsuleComponent() ? Marine->GetCapsuleComponent()->GetScaledCapsuleRadius() : 0.0f;
		const USRTunables& Tune = USRTunables::Get();
		const float ExpectedFace = Radius + Tune.CoverSnapOffset + Tune.TallCoverStandBack;
		Check(bInTall && Marine->IsCrouchingForCover(), TEXT("server crouches behind the tall wall"),
			FString::Printf(TEXT("cover=%s coverCrouch=%d coverHeight=%.0f"), *CurrentCoverName(),
				Marine->IsCrouchingForCover() ? 1 : 0, Wall ? Wall->CoverHeight : 0.0f));
		Check(bInTall && FMath::Abs(FaceDistance - ExpectedFace) <= 4.0f, TEXT("server stands back from the tall wall"),
			FString::Printf(TEXT("%.1f cm from the face, expected %.1f cm (%.0f capsule + %.0f snap gap + %.0f tall stand-back)"),
				FaceDistance, ExpectedFace, Radius, Tune.CoverSnapOffset, Tune.TallCoverStandBack));
		BeginStep(EStep::TallWallWait, 0.6f);
		break;
	}

	case EStep::TallWallWait:
	{
		// Hold the wall for a few server ticks so the replicated copy settles there, then leave.
		if (StepTime < StepDuration)
		{
			break;
		}
		HoldMove(FKey());
		TapKey(EKeys::SpaceBar);
		BeginStep(EStep::TallLeave, 0.5f);
		break;
	}

	case EStep::TallLeave:
	{
		if (StepTime < StepDuration)
		{
			break;
		}
		const bool bLeft = Marine->GetCoverComponent() && !Marine->GetCoverComponent()->IsInCover()
			&& !Marine->IsCrouchingForCover();
		Check(bLeft, TEXT("server leaves the tall wall and drops the cover crouch"),
			FString::Printf(TEXT("cover=%s coverCrouch=%d"), *CurrentCoverName(), Marine->IsCrouchingForCover() ? 1 : 0));
		// Tall-wall dash: go back to the wall's stand spot and snap into Cover_Wall_D again,
		// so the host can dash out of the tall wall and use Cover_Wall_D as a dash start.
		ASRCoverActor* Wall = TallCover.Get();
		const FVector Stand = Wall->GetCoverOrigin() + Wall->GetCoverNormal() * 150.0f;
		PrepareMarineAt(FVector(Stand.X, Stand.Y, 100.0f), (-Wall->GetCoverNormal()).Rotation().Yaw);
		HoldMove(EKeys::W);
		BeginStep(EStep::TallDashSnap, 0.7f);
		break;
	}

	case EStep::TallDashSnap:
	{
		if (!bStepActed && StepTime > 0.15f)
		{
			bStepActed = true;
			TapKey(EKeys::SpaceBar);
		}
		if (StepTime < StepDuration)
		{
			break;
		}

		const bool bInTall = Marine->GetCoverComponent() && Marine->GetCoverComponent()->IsInCover()
			&& CurrentCoverName().Contains(TEXT("Wall_D"));
		const int32 Slot = bInTall ? Marine->GetCoverComponent()->GetCurrentSlot().Index : INDEX_NONE;
		Check(bInTall, TEXT("server back in cover on the tall wall for the dash"),
			FString::Printf(TEXT("cover=%s slot=%d"), *CurrentCoverName(), Slot));
		if (!bInTall || !DashCover.IsValid())
		{
			if (bTallCoverMode)
			{
				Finish();
			}
			else
			{
				BeginStep(EStep::FireStart, 0.6f);
			}
			break;
		}

		// Aim 40 degrees north of the far cover's face normal. With this direction the
		// 350 cm search sphere reaches Cover_C2C_G but not Cover_Low_A, and the 55 degree
		// approach cone of Cover_C2C_G accepts it (dot about 0.76).
		const FVector Direction = (-DashCover->GetCoverNormal() + FVector(0.0f, 0.85f, 0.0f)).GetSafeNormal2D();
		FaceDirection(Direction);
		HoldMove(EKeys::W);
		TallDashStartLocation = Marine->GetActorLocation();
		TallDashStartSlot = Slot;
		bSawTallDash = false;
		TapKey(EKeys::LeftShift);
		BeginStep(EStep::TallDashWait, 3.0f);
		break;
	}

	case EStep::TallDashWait:
	{
		if (Marine->GetCoverComponent()->GetCoverState() == ESRCoverState::CoverToCover)
		{
			bSawTallDash = true;
		}
		const bool bArrived = Marine->GetCoverComponent()->IsInCover() && CurrentCoverName().Contains(TEXT("C2C_G"));
		if (!bArrived && StepTime < StepDuration)
		{
			break;
		}

		const int32 Slot = bArrived ? Marine->GetCoverComponent()->GetCurrentSlot().Index : INDEX_NONE;
		const float Travel = FVector::Dist2D(TallDashStartLocation, Marine->GetActorLocation());
		Check(bArrived && bSawTallDash, TEXT("server dashed from the tall wall to Cover_C2C_G"),
			FString::Printf(TEXT("cover=%s slot=%d at %s, %.0f cm from the tall wall slot %d at %s, state=%d after %.1f s"),
				*CurrentCoverName(), Slot, *Marine->GetActorLocation().ToCompactString(), Travel,
				TallDashStartSlot, *TallDashStartLocation.ToCompactString(),
				static_cast<int32>(Marine->GetCoverComponent()->GetCoverState()), StepTime));
		// Hold the far cover for a moment so the replicated copy settles there, then leave.
		BeginStep(EStep::TallDashLeave, 1.2f);
		break;
	}

	case EStep::TallDashLeave:
	{
		if (!bStepActed && StepTime > 0.6f)
		{
			bStepActed = true;
			// The far cover is a tall wall and the host does not lean, so firing is blocked in it.
			// Leave the cover with Space, as before the tall wall segment, so the fire and death
			// checks read a Marine that can fire.
			HoldMove(FKey());
			TapKey(EKeys::SpaceBar);
		}
		if (StepTime < StepDuration)
		{
			break;
		}
		if (bTallCoverMode)
		{
			Finish();
			break;
		}
		BeginStep(EStep::FireStart, 0.6f);
		break;
	}

	case EStep::FireStart:
	{
		if (!bStepActed && StepTime > 0.1f)
		{
			bStepActed = true;
			if (ASRWeaponBase* Weapon = Marine->GetEquippedWeapon())
			{
				AmmoBeforeFire = Weapon->GetCurrentAmmo();
			}
			SetKeyDown(EKeys::LeftMouseButton, true);
		}
		if (StepTime < StepDuration)
		{
			break;
		}

		ASRWeaponBase* Weapon = Marine->GetEquippedWeapon();
		const int32 AmmoAfter = Weapon ? Weapon->GetCurrentAmmo() : 0;
		Check(Weapon != nullptr && AmmoAfter < AmmoBeforeFire - 1, TEXT("trigger starts the fire loop"),
			FString::Printf(TEXT("ammo %d -> %d in %.2f s"), AmmoBeforeFire, AmmoAfter, StepTime));
		BeginStep(EStep::DeathStart, 0.5f);
		break;
	}

	case EStep::DeathStart:
	{
		if (!bStepActed && StepTime > 0.1f)
		{
			bStepActed = true;
			UGameplayStatics::ApplyDamage(Marine.Get(), 9999.0f, Marine->GetController(), nullptr, UDamageType::StaticClass());
		}
		if (StepTime < StepDuration)
		{
			break;
		}

		Check(!Marine->IsAlive(), TEXT("Marine dies while the trigger is held"),
			FString::Printf(TEXT("health=%.0f"), Marine->GetHealth()));
		bDeathAmmoRecorded = false;
		BeginStep(EStep::DeathWait, 1.0f);
		break;
	}

	case EStep::DeathWait:
	{
		ASRWeaponBase* Weapon = Marine->GetEquippedWeapon();
		if (!bDeathAmmoRecorded && StepTime > 0.25f)
		{
			bDeathAmmoRecorded = true;
			AmmoAfterDeath = Weapon ? Weapon->GetCurrentAmmo() : 0;
		}
		if (StepTime < StepDuration)
		{
			break;
		}

		const int32 AmmoNow = Weapon ? Weapon->GetCurrentAmmo() : 0;
		Check(bDeathAmmoRecorded && AmmoNow == AmmoAfterDeath, TEXT("death stops the fire loop"),
			FString::Printf(TEXT("ammo %d at +0.25 s, %d at +%.1f s (the trigger is still held)"),
				AmmoAfterDeath, AmmoNow, StepTime));
		BeginStep(EStep::Hold, 4.0f);
		break;
	}

	case EStep::Hold:
	{
		if (StepTime >= StepDuration)
		{
			Finish();
		}
		break;
	}

	default:
		break;
	}
}

APlayerController* ASRNetCoverTest::GetPC() const
{
	if (!Marine.IsValid())
	{
		return nullptr;
	}
	return Cast<APlayerController>(Marine->GetController());
}

void ASRNetCoverTest::SetKeyDown(const FKey& Key, bool bDown)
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

void ASRNetCoverTest::TapKey(const FKey& Key)
{
	SetKeyDown(Key, true);
	if (DownKeys.Contains(Key))
	{
		TapKeys.AddUnique(Key);
	}
}

void ASRNetCoverTest::HoldMove(const FKey& Key)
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

void ASRNetCoverTest::ReleaseAllInput()
{
	TArray<FKey> ToRelease = DownKeys;
	TapKeys.Reset();
	MoveKey = FKey();

	for (const FKey& Key : ToRelease)
	{
		SetKeyDown(Key, false);
	}
}

void ASRNetCoverTest::ProcessTapReleases()
{
	TArray<FKey> ToRelease = MoveTemp(TapKeys);
	TapKeys.Reset();

	for (const FKey& Key : ToRelease)
	{
		SetKeyDown(Key, false);
	}
}

void ASRNetCoverTest::BeginStep(EStep NewStep, float Duration)
{
	Step = NewStep;
	StepTime = 0.0f;
	StepTransitionTime = 0.0f;
	StepDuration = Duration;
	bStepActed = false;
	if (NewStep == EStep::ClientDashPrepare)
	{
		bClientPlacedOnce = false;
		ClientDashPlacementCount = 0;
		ClientDashLastPlaceTime = -1.0f;
		bClientDashPlacementLogged = false;
		if (ASRMarineCharacter* Client = OtherMarine.Get())
		{
			if (USRMarineTestComponent* ClientTest = Client->FindComponentByClass<USRMarineTestComponent>())
			{
				ClientTest->ResetTestDashPlacement();
			}
		}
	}
	// Tell the owning client whether this step is watching its dash, so it starts on the
	// host's watch and not on a fixed delay.
	if (ASRMarineCharacter* Client = OtherMarine.Get())
	{
		if (USRMarineTestComponent* ClientTest = Client->FindComponentByClass<USRMarineTestComponent>())
		{
			ClientTest->SetTestDashWatching(NewStep == EStep::ClientDashWait);
		}
		// Hold movement corrections off from the moment the spot is sent until the dash step
		// ends. The server's copy enters its own dash about one lag later, and a correction in
		// that window pulls the owner's pawn back in the middle of its dash.
		if (UCharacterMovementComponent* Move = Client->GetCharacterMovement())
		{
			Move->bIgnoreClientMovementErrorChecksAndCorrection =
				(NewStep == EStep::ClientDashPrepare || NewStep == EStep::ClientDashWait);
		}
	}
}

void ASRNetCoverTest::Check(bool bCondition, const FString& StepName, const FString& Detail)
{
	++Checks;

	const FString Line = FString::Printf(TEXT("%s  %-52s %s"), bCondition ? TEXT("PASS") : TEXT("FAIL"), *StepName, *Detail);
	Results.Add(Line);

	if (!bCondition)
	{
		++Failures;
		UE_LOG(LogAetherwakeEmpires, Error, TEXT("[NetTest] %s"), *Line);
	}
}

void ASRNetCoverTest::Finish()
{
	if (bFinished)
	{
		return;
	}
	bFinished = true;

	ReleaseAllInput();

	const FString Summary = FString::Printf(TEXT("RESULT: %s (%d checks, %d failed)"),
		Failures == 0 ? TEXT("PASS") : TEXT("FAIL"), Checks, Failures);
	Results.Add(Summary);

	if (Failures == 0)
	{
		UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[NetTest] %s"), *Summary);
	}
	else
	{
		UE_LOG(LogAetherwakeEmpires, Error, TEXT("[NetTest] %s"), *Summary);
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

void ASRNetCoverTest::WriteReport() const
{
	TArray<FString> Lines;
	Lines.Add(SRBuildMarker());
	Lines.Append(Results);
	const FString Path = FPaths::ProjectSavedDir() / TEXT("NetCoverTestReport.txt");
	FFileHelper::SaveStringToFile(FString::Join(Lines, TEXT("\n")) + TEXT("\n"), *Path);
	UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[NetTest] report written to %s"), *Path);
}

void ASRNetCoverTest::FillAllSlots(ASRCoverActor* Cover)
{
	UWorld* World = GetWorld();
	if (!Cover || !World)
	{
		return;
	}

	for (int32 Index = 0; Index < Cover->GetSlotCount(); ++Index)
	{
		if (Cover->IsSlotOccupied(Index))
		{
			continue;
		}

		const FTransform Where(Cover->GetSlot(Index).WorldLocation);
		APawn* Blocker = World->SpawnActorDeferred<APawn>(APawn::StaticClass(), Where);
		if (!Blocker)
		{
			continue;
		}
		// Not replicated: the client still believes every slot is free and predicts a snap.
		Blocker->SetReplicates(false);
		Blocker->FinishSpawning(Where);
		Cover->ReserveSlot(Blocker, Index);
		RejectBlockers.Add(Blocker);
	}
}

ASRCoverActor* ASRNetCoverTest::FindCoverByLabel(const FString& Fragment) const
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

void ASRNetCoverTest::PrepareMarineAt(const FVector& Location, float YawDegrees)
{
	if (!Marine.IsValid())
	{
		return;
	}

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
	FaceDirection(FRotator(0.0f, YawDegrees, 0.0f).Vector());

	ReleaseAllInput();
}

void ASRNetCoverTest::PrepareOtherMarineAt(const FVector& Location, float YawDegrees, int32 DashAttempt)
{
	ASRMarineCharacter* Other = OtherMarine.Get();
	if (!Other)
	{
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

	Other->SetActorLocation(Location, false);
	Other->SetActorRotation(FRotator(0.0f, YawDegrees, 0.0f));
	// A server-side teleport alone never reaches the owner: an idle pawn sends no moves, so the
	// movement component has nothing to correct on. Send the spot over the owner's connection.
	if (DashAttempt > 0)
	{
		if (USRMarineTestComponent* OtherTest = Other->FindComponentByClass<USRMarineTestComponent>())
	{
		OtherTest->Client_TestDashPlacement(Location, YawDegrees, DashAttempt);
	}
	}
	else if (APlayerController* OtherPC = Cast<APlayerController>(Other->GetController()))
	{
		OtherPC->ClientSetLocation(Location, FRotator(0.0f, YawDegrees, 0.0f));
	}

}

void ASRNetCoverTest::FaceDirection(const FVector& Direction)
{
	if (!Marine.IsValid() || Direction.IsNearlyZero())
	{
		return;
	}

	if (AController* Controller = Marine->GetController())
	{
		Controller->SetControlRotation(FRotator(0.0f, Direction.Rotation().Yaw, 0.0f));
	}
}

FString ASRNetCoverTest::CurrentCoverName() const
{
	if (!Marine.IsValid())
	{
		return TEXT("none");
	}
	const USRCoverComponent* Cover = Marine->GetCoverComponent();
	if (!Cover || !Cover->GetCurrentCover())
	{
		return TEXT("none");
	}
	return Cover->GetCurrentCover()->GetActorNameOrLabel();
}

float ASRNetCoverTest::DistanceOutsideFace(const ASRCoverActor* Cover) const
{
	if (!Cover || !Marine.IsValid())
	{
		return 0.0f;
	}
	const FVector FaceCentre = Cover->GetCoverOrigin() + Cover->GetCoverNormal() * (Cover->CoverDepth * 0.5f);
	return FVector::DotProduct(Marine->GetActorLocation() - FaceCentre, Cover->GetCoverNormal());
}
