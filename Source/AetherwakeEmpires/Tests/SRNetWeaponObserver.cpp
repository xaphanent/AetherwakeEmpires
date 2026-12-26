#include "Tests/SRNetWeaponObserver.h"

#include "AetherwakeEmpires.h"
#include "Components/CapsuleComponent.h"
#include "Containers/Ticker.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerController.h"
#include "HAL/PlatformMisc.h"
#include "InputCoreTypes.h"
#include "Kismet/KismetSystemLibrary.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Player/SRMarineCharacter.h"
#include "Tests/SRNetTestSwitch.h"
#include "Tests/SRNetWeaponTest.h"
#include "Tests/SRNetWeaponTestCommon.h"
#include "Tests/SRTestInput.h"
#include "TimerManager.h"
#include "Weapons/SRWeaponBase.h"

namespace
{
	/**
	 * Real key burst for the stress step. Starting from the case 12 viper build:
	 *   E 2 E 1 E 2 Z Z 1 E 2 Z E
	 * After the burst both copies must show crusher_magnum with barrel_heavy_siege,
	 * viper keeps its saved build, service_mag_pistol holds optic_long_scope, and the
	 * loose inventory has the four remaining starter parts.
	 */
	const TArray<FKey>& GetStressKeys()
	{
		static const TArray<FKey> Keys = {
			EKeys::E, EKeys::Two, EKeys::E, EKeys::One, EKeys::E, EKeys::Two, EKeys::Z,
			EKeys::Z, EKeys::One, EKeys::E, EKeys::Two, EKeys::Z, EKeys::E
		};
		return Keys;
	}

	constexpr float StressKeyHoldSeconds = 0.06f;
	constexpr float StressKeyGapSeconds = 0.05f;

	/**
	 * Overlapping key burst for case 14, sent while case 13's acknowledgement is in flight.
	 * Starting from the case 13 settled state:
	 *   3 E 4 E 5 Z Z Z 6 Z
	 * Keys are pressed faster than their hold times, so consecutive weapon and part keys
	 * overlap. The final state puts all eight fitted parts on builds and leaves no loose part.
	 */
	const TArray<FKey>& GetOverlapStressKeys()
	{
		static const TArray<FKey> Keys = {
			EKeys::Three, EKeys::E, EKeys::Four, EKeys::E, EKeys::Five,
			EKeys::Z, EKeys::Z, EKeys::Z, EKeys::Six, EKeys::Z
		};
		return Keys;
	}

	constexpr float OverlapKeyHoldSeconds = 0.14f;
	constexpr float OverlapKeyIntervalSeconds = 0.09f;

	// Open lane on L_CoverTest: the runway start is at X -1850, the west wall face is at
	// X -1980 and the east wall face is at X 1980. That is about 7 s of floor at Sprint
	// speed (565 cm/s), and under heavy loss the host can take longer than that to command
	// the next case. Turn the Marine back before the east wall, then east again before the
	// west wall. At 300 ms lag and 45 percent loss the turn arrives late: a turn commanded
	// at the west point overshot it by 335 cm (the old -1600 point let the Marine reach
	// X -1935, 45 cm from the west wall face). The west turn point is now -1000, the mirror
	// of the east point: 980 cm to each wall face, so the same overshoot ends about 645 cm
	// from the wall.
	constexpr float AnimTurnEastX = 1000.0f;
	constexpr float AnimTurnWestX = -1000.0f;
}

ASRNetWeaponObserver::ASRNetWeaponObserver()
{
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.TickInterval = 0.0f;
}

FKey ASRNetWeaponObserver::KeyForCase(int32 Case)
{
	switch (Case)
	{
	case 2:
	case 3:
	case 11:
		return EKeys::E;
	case 4:
	case 5:
	case 12:
		return EKeys::Z;
	case 7:
		return EKeys::Two;
	case 8:
	case 9:
	case 10:
		return EKeys::One;
	default:
		return FKey();
	}
}

APlayerController* ASRNetWeaponObserver::FindLocalController() const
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

ASRMarineCharacter* ASRNetWeaponObserver::FindLocalMarine() const
{
	APlayerController* PC = FindLocalController();
	return PC ? Cast<ASRMarineCharacter>(PC->GetPawn()) : nullptr;
}

ASRNetWeaponTest* ASRNetWeaponObserver::FindTestActor() const
{
	UWorld* World = GetWorld();
	if (!World)
	{
		return nullptr;
	}
	for (TActorIterator<ASRNetWeaponTest> It(World); It; ++It)
	{
		return *It;
	}
	return nullptr;
}

void ASRNetWeaponObserver::ApplyClientNetSettings()
{
	if (bClientNetApplied)
	{
		return;
	}
	APlayerController* PC = FindLocalController();
	if (!PC)
	{
		return;
	}
	bClientNetApplied = true;
	int32 LagMs = 0;
	if (FParse::Value(FCommandLine::Get(), TEXT("SRLag="), LagMs) && LagMs > 0)
	{
		const FString Reply = PC->ConsoleCommand(FString::Printf(TEXT("Net PktLag=%d"), LagMs));
		PC->ConsoleCommand(FString::Printf(TEXT("Net PktLagVariance=%d"), FMath::Max(1, LagMs / 4)));
		UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[WeaponNetObserve] client latency %d ms: %s"),
			LagMs, *Reply.TrimStartAndEnd());
	}
	int32 LossPct = 0;
	if (FParse::Value(FCommandLine::Get(), TEXT("SRLoss="), LossPct) && LossPct > 0)
	{
		PC->ConsoleCommand(FString::Printf(TEXT("Net PktLoss=%d"), LossPct));
		UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[WeaponNetObserve] client packet loss %d percent"), LossPct);
	}
}

void ASRNetWeaponObserver::Check(bool bCondition, const FString& Step, const FString& Detail)
{
	++Checks;
	const FString Line = FString::Printf(TEXT("%s  %-58s %s"), bCondition ? TEXT("PASS") : TEXT("FAIL"), *Step, *Detail);
	Results.Add(Line);
	if (bCondition)
	{
		UE_LOG(LogAetherwakeEmpires, Log, TEXT("[WeaponNetObserve] %s"), *Line);
	}
	else
	{
		++Failures;
		UE_LOG(LogAetherwakeEmpires, Error, TEXT("[WeaponNetObserve] %s"), *Line);
	}
}

void ASRNetWeaponObserver::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	TotalTime += DeltaSeconds;
	if (bFinished)
	{
		// The report is written. Keep the process alive until the host confirms the final
		// done acknowledgement.
		TickDoneAck();
		return;
	}

	ApplyClientNetSettings();
	StageTime += DeltaSeconds;
	TickAnimCRelease();
	TickOverlapStressBurst();

	if (TotalTime > 240.0f)
	{
		Check(false, TEXT("client catalog weapon net test completes"), TEXT("timeout after 240 s"));
		Finish();
		return;
	}

	if (!Marine)
	{
		Marine = FindLocalMarine();
	}
	if (!TestActor)
	{
		TestActor = FindTestActor();
	}
	if (!Marine || !TestActor)
	{
		return;
	}
	// The first command can arrive before the client pawn has its input bindings ready. A key
	// sent before then is dropped by Enhanced Input (accepted=0), so wait for the context
	// before any case starts. The host waits for the case 1 ack, so it commands no key case
	// until the context is ready.
	if (!Marine->IsInputContextReady())
	{
		return;
	}

	if (TestActor->AreAllCasesDone() && !(bCaseChecked && CompletedCases >= SRNetWeaponTest::NumCases))
	{
		Check(false, TEXT("client catalog weapon net test completes"), TEXT("host stopped the test before the client finished"));
		Finish();
		return;
	}

	if (bCaseChecked && CompletedCases >= SRNetWeaponTest::NumCases && TestActor->AreAllCasesDone())
	{
		Finish();
		return;
	}

	if (!bCaseChecked && bKeyDown && TotalTime >= KeyDownTime + 0.08f)
	{
		if (APlayerController* PC = FindLocalController())
		{
			SRTestInput::SendKey(PC, KeyForCase(ActiveCase), false);
		}
		bKeyDown = false;
	}

	if (TestActor->GetCommandSeq() != LastCommandSeq && TestActor->GetCommandedCase() != 0)
	{
		LastCommandSeq = TestActor->GetCommandSeq();
		ActiveCase = TestActor->GetCommandedCase();
		StageTime = 0.0f;
		bActionSent = false;
		bCaseChecked = false;
		if (SRNetWeaponTest::IsAnimationCase(ActiveCase))
		{
			bAnimActionStarted = false;
			AnimSteadySince = -1.0f;
			AnimNextNotReadyLogTime = 0.0f;
			AnimLoggedState.Reset();
		}
		if (ActiveCase == 11)
		{
			if (const ASRWeaponBase* Weapon = Marine->GetEquippedWeapon())
			{
				SlotsBeforeSwap = Weapon->GetEquippedParts();
			}
		}
		if (ActiveCase >= 1 && ActiveCase <= SRNetWeaponTest::NumCases)
		{
			UE_LOG(LogAetherwakeEmpires, Warning,
				TEXT("[WeaponNetObserve] command seq %d: case %d at %.2f s, current weapon %s, parts %s."),
				LastCommandSeq, ActiveCase, TotalTime,
				Marine->GetEquippedWeapon() && Marine->GetEquippedWeapon()->IsCatalogWeapon()
					? *Marine->GetEquippedWeapon()->GetCatalogWeaponId().ToString() : TEXT("non-catalog"),
				Marine->GetEquippedWeapon() ? *SRNetWeaponTest::SlotSignature(Marine->GetEquippedWeapon()->GetEquippedParts()) : TEXT("none"));
		}
		if (ActiveCase == SRNetWeaponTest::StressCase)
		{
			StressKeyIndex = 0;
			bStressKeyDown = false;
			bStressKeysSent = false;
			StressNextPressTime = TotalTime + 0.10f;
			UE_LOG(LogAetherwakeEmpires, Warning,
				TEXT("[WeaponNetObserve] case %d starts a back-to-back burst of %d weapon and part keys."),
				ActiveCase, GetStressKeys().Num());
		}
		if (ActiveCase == SRNetWeaponTest::OverlapStressCase)
		{
			bOverlapCommandSeen = true;
			UE_LOG(LogAetherwakeEmpires, Warning,
				TEXT("[WeaponNetObserve] case %d overlap command arrived at %.2f s; %d overlap keys were already sent while the prior case ack was in flight, keysDone=%d, overlapKeysActive=%d."),
				ActiveCase, TotalTime, OverlapKeysBeforeCommand, bOverlapKeysSent ? 1 : 0, bOverlapKeysActive ? 1 : 0);
		}
	}

	UpdateAnimHeading();

	if (ActiveCase < 1 || ActiveCase > SRNetWeaponTest::NumCases || bCaseChecked)
	{
		return;
	}

	const SRNetWeaponTest::FExpectation Expectation = SRNetWeaponTest::GetExpectation(ActiveCase);
	const FString Step = FString::Printf(TEXT("Case %d client: %s"), ActiveCase, *Expectation.Title);

	if (SRNetWeaponTest::IsAnimationCase(ActiveCase))
	{
		if (!bAnimActionStarted)
		{
			bAnimActionStarted = true;
			const SRNetWeaponTest::FAnimExpectation StartAnim = SRNetWeaponTest::GetAnimExpectation(ActiveCase);
			if (StartAnim.State == TEXT("Run") || StartAnim.State == TEXT("Sprint") || StartAnim.State == TEXT("Walk"))
			{
				ResetAnimRunway();
			}
			ApplyAnimInput();
			return;
		}
		// Re-assert the keys every tick. Held keys stay held, and a crouch that was refused
		// or undone on this client is requested again from the real local stance.
		ApplyAnimInput();
		const SRNetWeaponTest::FAnimExpectation Anim = SRNetWeaponTest::GetAnimExpectation(ActiveCase);
		FString Detail;
		const bool bLocalReady = SRNetWeaponTest::VerifyBodyMontage(Marine, Anim.State, Anim.Family, Anim.WeaponId, Detail);
		const FString LocalSignature = FString::Printf(TEXT(" local state %s speed=%.0f pos=%s crouched=%d aiming=%d wDown=%d"),
			*Marine->GetBodyAnimationStateName(), Marine->GetVelocity().Size2D(),
			*Marine->GetActorLocation().ToCompactString(), Marine->bIsCrouched ? 1 : 0,
			Marine->IsAiming() ? 1 : 0, bAnimWDown ? 1 : 0);
		if (Marine->GetBodyAnimationStateName() != AnimLoggedState)
		{
			AnimLoggedState = Marine->GetBodyAnimationStateName();
			UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[WeaponNetObserve] case %d local body state at %.2f s:%s vel=%s crouchedHalfHeight=%.0f."),
				ActiveCase, TotalTime, *LocalSignature, *Marine->GetVelocity().ToCompactString(),
				Marine->GetCapsuleComponent() ? Marine->GetCapsuleComponent()->GetScaledCapsuleHalfHeight() : 0.0f);
		}
		// Steady means the local body state itself does not leave the wanted state. The
		// montage position restarts every loop (Sprint loops every 0.5 s), so a low position
		// is a loop wrap, not a state change and must not reset the settle timer.
		const bool bStateHeld = Marine->GetBodyAnimationStateName() == Anim.State
			&& Marine->GetBodyAnimationFamilyName() == Anim.Family;
		if (!bStateHeld)
		{
			AnimSteadySince = -1.0f;
		}
		else if (AnimSteadySince < 0.0f)
		{
			AnimSteadySince = TotalTime;
		}
		if (!bLocalReady)
		{
			if (TotalTime >= AnimNextNotReadyLogTime)
			{
				AnimNextNotReadyLogTime = TotalTime + 1.0f;
				UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[WeaponNetObserve] case %d not ready at %.2f s: %s |%s."),
					ActiveCase, TotalTime, *Detail, *LocalSignature);
			}
			if (StageTime > 35.0f)
			{
				Check(false, Step, FString::Printf(TEXT("timeout: body montage did not match after 35 s; %s%s"), *Detail, *LocalSignature));
				bCaseChecked = true;
				++CompletedCases;
				Marine->Server_ConfirmCustomizationStep(TestActor->GetCommandSeq());
			}
			return;
		}
		// Acknowledge only after the local pose held for a settle time, so one transient
		// frame of the wanted state cannot end the case while the host copy catches up.
		if (bAnimCDown || TotalTime - AnimSteadySince < 0.40f)
		{
			return;
		}
		Check(true, Step, Detail);
		bCaseChecked = true;
		++CompletedCases;
		Marine->Server_ConfirmCustomizationStep(TestActor->GetCommandSeq());
		UE_LOG(LogAetherwakeEmpires, Warning,
			TEXT("[WeaponNetObserve] case %d body montage acknowledged at %.2f s: %s / %s."),
			ActiveCase, TotalTime, *Anim.State, *Anim.Family);
		if (CompletedCases >= SRNetWeaponTest::NumCases && TestActor->AreAllCasesDone())
		{
			Finish();
		}
		return;
	}

	if (ActiveCase == SRNetWeaponTest::StressCase)
	{
		if (!bStressKeysSent)
		{
			TickStressBurst();
			return;
		}
		FString Detail;
		const bool bLocalReady = SRNetWeaponTest::VerifyStressSettled(Marine, &SlotsBeforeSwap, Detail);
		if (!bLocalReady)
		{
			if (StageTime > 35.0f)
			{
				Check(false, Step, FString::Printf(TEXT("timeout: stress burst state did not settle after 35 s; %s"), *Detail));
				bCaseChecked = true;
				++CompletedCases;
				Marine->Server_ConfirmCustomizationStep(TestActor->GetCommandSeq());
			}
			return;
		}
		Check(true, Step, Detail);
		bCaseChecked = true;
		++CompletedCases;
		Marine->Server_ConfirmCustomizationStep(TestActor->GetCommandSeq());
		UE_LOG(LogAetherwakeEmpires, Warning,
			TEXT("[WeaponNetObserve] case %d stress burst acknowledged at %.2f s, weapon %s, parts %s."),
			ActiveCase, TotalTime,
			Marine->GetEquippedWeapon() && Marine->GetEquippedWeapon()->IsCatalogWeapon()
				? *Marine->GetEquippedWeapon()->GetCatalogWeaponId().ToString() : TEXT("non-catalog"),
			Marine->GetEquippedWeapon() ? *SRNetWeaponTest::SlotSignature(Marine->GetEquippedWeapon()->GetEquippedParts()) : TEXT("none"));
		BeginOverlapStressBurst();
		if (CompletedCases >= SRNetWeaponTest::NumCases && TestActor->AreAllCasesDone())
		{
			Finish();
		}
		return;
	}

	if (ActiveCase == SRNetWeaponTest::OverlapStressCase)
	{
		if (!bOverlapKeysSent)
		{
			return;
		}
		FString Detail;
		const bool bStateReady = SRNetWeaponTest::VerifyOverlapStressSettled(Marine, &SlotsBeforeSwap, Detail);
		if (!bStateReady)
		{
			if (StageTime > 35.0f)
			{
				Check(false, Step, FString::Printf(TEXT("timeout: overlapping stress state did not settle after 35 s; keysBeforeCommand=%d %s"),
					OverlapKeysBeforeCommand, *Detail));
				bCaseChecked = true;
				++CompletedCases;
				Marine->Server_ConfirmCustomizationStep(TestActor->GetCommandSeq());
			}
			return;
		}
		const bool bOverlapOk = bOverlapAckSent && bOverlapCommandSeen && OverlapKeysBeforeCommand > 0
			&& !bOverlapKeysActive && OverlapHeldKeys.Num() == 0;
		Detail += FString::Printf(TEXT(" overlapOk=%d keysBeforeCommand=%d overlapKeys=%d"),
			bOverlapOk ? 1 : 0, OverlapKeysBeforeCommand, GetOverlapStressKeys().Num());
		Check(bOverlapOk, Step, Detail);
		bCaseChecked = true;
		++CompletedCases;
		Marine->Server_ConfirmCustomizationStep(TestActor->GetCommandSeq());
		UE_LOG(LogAetherwakeEmpires, Warning,
			TEXT("[WeaponNetObserve] case %d overlap burst acknowledged at %.2f s, weapon %s, parts %s, overlapOk=%d, keysBeforeCommand=%d."),
			ActiveCase, TotalTime,
			Marine->GetEquippedWeapon() && Marine->GetEquippedWeapon()->IsCatalogWeapon()
				? *Marine->GetEquippedWeapon()->GetCatalogWeaponId().ToString() : TEXT("non-catalog"),
			Marine->GetEquippedWeapon() ? *SRNetWeaponTest::SlotSignature(Marine->GetEquippedWeapon()->GetEquippedParts()) : TEXT("none"),
			bOverlapOk ? 1 : 0, OverlapKeysBeforeCommand);
		if (CompletedCases >= SRNetWeaponTest::NumCases && TestActor->AreAllCasesDone())
		{
			Finish();
		}
		return;
	}

	if (!bActionSent)
	{
		const FKey Key = KeyForCase(ActiveCase);
		if (Key.IsValid())
		{
			if (APlayerController* PC = FindLocalController())
			{
				SRTestInput::SendKey(PC, Key, true);
				bKeyDown = true;
				KeyDownTime = TotalTime;
				bActionSent = true;
				UE_LOG(LogAetherwakeEmpires, Warning,
					TEXT("[WeaponNetObserve] case %d sends key %s at %.2f s."),
					ActiveCase, *Key.GetFName().ToString(), TotalTime);
			}
			return;
		}
		bActionSent = true;
		// The host performs the part equip for case 6. Give the replicated command a moment
		// before sending the acknowledgement so the client checks the applied state.
	}

	FString Detail;
	bool bLocalReady = false;
	if (ActiveCase == 1)
	{
		bLocalReady = SRNetWeaponTest::VerifyStarterInventory(Marine, Detail);
	}
	else
	{
		const bool bCheckSerials = ActiveCase == 12;
		bLocalReady = SRNetWeaponTest::VerifyState(Marine, Expectation,
			bCheckSerials, bCheckSerials ? &SlotsBeforeSwap : nullptr, Detail);
	}

	if (!bLocalReady)
	{
		if (StageTime > 25.0f)
		{
			if (bKeyDown)
			{
				if (APlayerController* PC = FindLocalController())
				{
					SRTestInput::SendKey(PC, KeyForCase(ActiveCase), false);
				}
				bKeyDown = false;
			}
			Check(false, Step, FString::Printf(TEXT("timeout: local state did not match after 25 s; %s"), *Detail));
			bCaseChecked = true;
			++CompletedCases;
			Marine->Server_ConfirmCustomizationStep(TestActor->GetCommandSeq());
		}
		return;
	}

	if (bKeyDown)
	{
		// Release before acknowledging so the next key starts from a clean state.
		return;
	}
	Check(true, Step, Detail);
	bCaseChecked = true;
	++CompletedCases;
	Marine->Server_ConfirmCustomizationStep(TestActor->GetCommandSeq());
	UE_LOG(LogAetherwakeEmpires, Warning,
		TEXT("[WeaponNetObserve] case %d acknowledged at %.2f s, weapon %s, parts %s."),
		ActiveCase, TotalTime,
		Marine->GetEquippedWeapon() && Marine->GetEquippedWeapon()->IsCatalogWeapon()
			? *Marine->GetEquippedWeapon()->GetCatalogWeaponId().ToString() : TEXT("non-catalog"),
		Marine->GetEquippedWeapon() ? *SRNetWeaponTest::SlotSignature(Marine->GetEquippedWeapon()->GetEquippedParts()) : TEXT("none"));

	if (CompletedCases >= SRNetWeaponTest::NumCases && TestActor->AreAllCasesDone())
	{
		Finish();
	}
}

void ASRNetWeaponObserver::ApplyAnimInput()
{
	APlayerController* PC = FindLocalController();
	auto SetKey = [this, PC](const FKey& Key, bool bDown, bool& bFlag)
	{
		if (bDown == bFlag)
		{
			return;
		}
		if (PC)
		{
			SRTestInput::SendKey(PC, Key, bDown);
		}
		bFlag = bDown;
		UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[WeaponNetObserve] case %d %s key %s at %.2f s."),
			ActiveCase, bDown ? TEXT("press") : TEXT("release"), *Key.GetFName().ToString(), TotalTime);
	};
	auto TapC = [this, PC]()
	{
		if (PC && !bAnimCDown)
		{
			SRTestInput::SendKey(PC, EKeys::C, true);
			bAnimCDown = true;
			AnimCReleaseTime = TotalTime + 0.06f;
			UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[WeaponNetObserve] case %d press key C at %.2f s."),
				ActiveCase, TotalTime);
		}
	};

	// Crouch is a toggle on the owner's local stance (bIsCrouched is not replicated to the
	// owner), so ask for the wanted stance instead of trusting earlier C taps. A tap can be
	// refused, for example while the capsule is still falling after a server correction.
	auto EnsureCrouch = [this, &TapC](bool bWantCrouch)
	{
		if (!Marine || bAnimCDown || TotalTime < AnimNextCrouchTapTime)
		{
			return;
		}
		if ((Marine->bIsCrouched != 0) == bWantCrouch)
		{
			return;
		}
		TapC();
		AnimNextCrouchTapTime = TotalTime + 0.5f;
	};

	const SRNetWeaponTest::FAnimExpectation Anim = SRNetWeaponTest::GetAnimExpectation(ActiveCase);
	if (Anim.State == TEXT("Idle"))
	{
		SetKey(EKeys::W, false, bAnimWDown);
		SetKey(EKeys::LeftShift, false, bAnimShiftDown);
		SetKey(EKeys::RightMouseButton, false, bAnimAimDown);
		EnsureCrouch(false);
	}
	else if (Anim.State == TEXT("Run"))
	{
		SetKey(EKeys::LeftShift, false, bAnimShiftDown);
		SetKey(EKeys::RightMouseButton, false, bAnimAimDown);
		SetKey(EKeys::W, true, bAnimWDown);
		EnsureCrouch(false);
	}
	else if (Anim.State == TEXT("Sprint"))
	{
		SetKey(EKeys::RightMouseButton, false, bAnimAimDown);
		SetKey(EKeys::W, true, bAnimWDown);
		SetKey(EKeys::LeftShift, true, bAnimShiftDown);
		EnsureCrouch(false);
	}
	else if (Anim.State == TEXT("Walk"))
	{
		// Hold a steady slow walk instead of sampling a short speed transition. Crouch
		// plus aim lowers the forward speed well inside the Walk band (18..240 cm/s), so
		// the state stays stable while the reliable input RPCs catch up under loss.
		SetKey(EKeys::LeftShift, false, bAnimShiftDown);
		SetKey(EKeys::W, true, bAnimWDown);
		SetKey(EKeys::RightMouseButton, true, bAnimAimDown);
		EnsureCrouch(true);
	}
	else
	{
		SetKey(EKeys::W, false, bAnimWDown);
		SetKey(EKeys::LeftShift, false, bAnimShiftDown);
		SetKey(EKeys::RightMouseButton, false, bAnimAimDown);
		EnsureCrouch(true);
	}
}

void ASRNetWeaponObserver::UpdateAnimHeading()
{
	// W is held only by the moving cases and stays held after their acknowledgement until
	// the next case command arrives, so the turn-back also runs in that gap. W stays held
	// through each turn, so the body state stays Run, Sprint or Walk.
	if (!Marine || !bAnimWDown)
	{
		return;
	}
	const float X = static_cast<float>(Marine->GetActorLocation().X);
	if (!bAnimHeadingWest && X >= AnimTurnEastX)
	{
		bAnimHeadingWest = true;
	}
	else if (bAnimHeadingWest && X <= AnimTurnWestX)
	{
		bAnimHeadingWest = false;
	}
	APlayerController* HeadingPC = FindLocalController();
	if (!HeadingPC)
	{
		return;
	}
	const float Yaw = bAnimHeadingWest ? 180.0f : 0.0f;
	const float CurrentYaw = static_cast<float>(HeadingPC->GetControlRotation().Yaw);
	if (FMath::Abs(FMath::FindDeltaAngleDegrees(CurrentYaw, Yaw)) > 1.0f)
	{
		HeadingPC->SetControlRotation(FRotator(0.0f, Yaw, 0.0f));
		UE_LOG(LogAetherwakeEmpires, Warning,
			TEXT("[WeaponNetObserve] case %d turns the Marine to yaw %.0f at %.2f s, x=%.0f, %s."),
			ActiveCase, Yaw, TotalTime, X, bAnimHeadingWest ? TEXT("west again") : TEXT("east again"));
	}
}

void ASRNetWeaponObserver::ResetAnimRunway()
{
	// At high lag the host's runway teleport does not pull this copy back: the saved-move
	// buffer is shorter than the round trip, so the server correction arrives for a move
	// that was already flushed and the character movement component ignores it. Place the
	// local predicted pawn at the same runway start the host copies, so the walk, run and
	// sprint cases always have open floor in front of the Marine.
	APlayerController* PC = FindLocalController();
	if (!Marine)
	{
		return;
	}
	if (UCharacterMovementComponent* Move = Marine->GetCharacterMovement())
	{
		Move->StopMovementImmediately();
	}
	Marine->SetActorLocation(FVector(-1850.0f, -1300.0f, 100.0f), false, nullptr, ETeleportType::TeleportPhysics);
	bAnimHeadingWest = false;
	if (PC)
	{
		PC->SetControlRotation(FRotator::ZeroRotator);
	}
	UE_LOG(LogAetherwakeEmpires, Warning,
		TEXT("[WeaponNetObserve] case %d local runway reset at %.2f s: pos=%s vel=%s crouched=%d aiming=%d."),
		ActiveCase, TotalTime, *Marine->GetActorLocation().ToCompactString(), *Marine->GetVelocity().ToCompactString(),
		Marine->bIsCrouched ? 1 : 0, Marine->IsAiming() ? 1 : 0);
}

void ASRNetWeaponObserver::TickAnimCRelease()
{
	if (!bAnimCDown || TotalTime < AnimCReleaseTime)
	{
		return;
	}
	if (APlayerController* PC = FindLocalController())
	{
		SRTestInput::SendKey(PC, EKeys::C, false);
	}
	bAnimCDown = false;
	UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[WeaponNetObserve] release key C at %.2f s."), TotalTime);
}

void ASRNetWeaponObserver::BeginOverlapStressBurst()
{
	bOverlapAckSent = true;
	bOverlapCommandSeen = false;
	bOverlapKeysActive = true;
	bOverlapKeysSent = false;
	OverlapKeyIndex = 0;
	OverlapKeysBeforeCommand = 0;
	OverlapHeldKeys.Reset();
	OverlapReleaseTimes.Reset();
	OverlapNextPressTime = TotalTime;
	UE_LOG(LogAetherwakeEmpires, Warning,
		TEXT("[WeaponNetObserve] case %d starts overlapping weapon and part key burst of %d keys at %.2f s right after acknowledging case %d."),
		SRNetWeaponTest::OverlapStressCase, GetOverlapStressKeys().Num(), TotalTime, SRNetWeaponTest::StressCase);
	TickOverlapStressBurst();
}

void ASRNetWeaponObserver::TickOverlapStressBurst()
{
	if (!bOverlapKeysActive)
	{
		return;
	}
	APlayerController* PC = FindLocalController();
	if (!PC)
	{
		return;
	}
	const TArray<FKey>& Keys = GetOverlapStressKeys();
	TSet<FKey> ReleasedThisTick;
	for (int32 i = OverlapHeldKeys.Num() - 1; i >= 0; --i)
	{
		if (TotalTime >= OverlapReleaseTimes[i])
		{
			SRTestInput::SendKey(PC, OverlapHeldKeys[i], false);
			ReleasedThisTick.Add(OverlapHeldKeys[i]);
			OverlapHeldKeys.RemoveAtSwap(i);
			OverlapReleaseTimes.RemoveAtSwap(i);
		}
	}
	while (OverlapKeyIndex < Keys.Num() && TotalTime >= OverlapNextPressTime)
	{
		const FKey Key = Keys[OverlapKeyIndex];
		if (ReleasedThisTick.Contains(Key))
		{
			// InputKey needs a frame after a release before the same key can press again.
			break;
		}
		if (const int32 HeldIndex = OverlapHeldKeys.Find(Key); HeldIndex != INDEX_NONE)
		{
			// Release an older hold of this same key first, then press it on the next frame.
			// Different keys stay held together, so weapon and part keys still overlap.
			SRTestInput::SendKey(PC, Key, false);
			OverlapHeldKeys.RemoveAtSwap(HeldIndex);
			OverlapReleaseTimes.RemoveAtSwap(HeldIndex);
			ReleasedThisTick.Add(Key);
			UE_LOG(LogAetherwakeEmpires, Warning,
				TEXT("[WeaponNetObserve] case %d overlap key %d/%d releases held %s early at %.2f s, next press deferred one frame."),
				SRNetWeaponTest::OverlapStressCase, OverlapKeyIndex + 1, Keys.Num(), *Key.GetFName().ToString(), TotalTime);
			break;
		}
		SRTestInput::SendKey(PC, Key, true);
		OverlapHeldKeys.Add(Key);
		OverlapReleaseTimes.Add(TotalTime + OverlapKeyHoldSeconds);
		if (!bOverlapCommandSeen)
		{
			++OverlapKeysBeforeCommand;
		}
		UE_LOG(LogAetherwakeEmpires, Warning,
			TEXT("[WeaponNetObserve] case %d overlap key %d/%d sends %s at %.2f s; beforeCommand=%d priorAckInFlight=%d held=%d."),
			SRNetWeaponTest::OverlapStressCase, OverlapKeyIndex + 1, Keys.Num(), *Key.GetFName().ToString(), TotalTime,
			OverlapKeysBeforeCommand, bOverlapCommandSeen ? 0 : 1, OverlapHeldKeys.Num());
		++OverlapKeyIndex;
		OverlapNextPressTime = TotalTime + OverlapKeyIntervalSeconds;
	}
	if (OverlapKeyIndex >= Keys.Num() && OverlapHeldKeys.Num() == 0)
	{
		bOverlapKeysActive = false;
		bOverlapKeysSent = true;
		UE_LOG(LogAetherwakeEmpires, Warning,
			TEXT("[WeaponNetObserve] case %d overlap burst finished at %.2f s; keysBeforeCommand=%d, waiting for the overlap command and local copy."),
			SRNetWeaponTest::OverlapStressCase, TotalTime, OverlapKeysBeforeCommand);
	}
}

void ASRNetWeaponObserver::TickStressBurst()
{
	APlayerController* PC = FindLocalController();
	if (!PC)
	{
		return;
	}
	const TArray<FKey>& Keys = GetStressKeys();
	if (bStressKeyDown)
	{
		if (TotalTime >= StressKeyDownTime + StressKeyHoldSeconds)
		{
			SRTestInput::SendKey(PC, StressKeyDownKey, false);
			bStressKeyDown = false;
			StressNextPressTime = TotalTime + StressKeyGapSeconds;
		}
		return;
	}
	if (StressKeyIndex < Keys.Num())
	{
		if (TotalTime >= StressNextPressTime)
		{
			const FKey Key = Keys[StressKeyIndex];
			SRTestInput::SendKey(PC, Key, true);
			bStressKeyDown = true;
			StressKeyDownKey = Key;
			StressKeyDownTime = TotalTime;
			UE_LOG(LogAetherwakeEmpires, Warning,
				TEXT("[WeaponNetObserve] case %d stress key %d/%d sends %s at %.2f s."),
				ActiveCase, StressKeyIndex + 1, Keys.Num(), *Key.GetFName().ToString(), TotalTime);
			++StressKeyIndex;
		}
		return;
	}
	bStressKeysSent = true;
	UE_LOG(LogAetherwakeEmpires, Warning,
		TEXT("[WeaponNetObserve] case %d stress burst finished at %.2f s; waiting for the local copy to settle."),
		ActiveCase, TotalTime);
}

void ASRNetWeaponObserver::Finish()
{
	if (bFinished)
	{
		return;
	}
	bFinished = true;
	const FString Summary = FString::Printf(TEXT("RESULT: %s (%d checks, %d failed)"),
		Failures == 0 ? TEXT("PASS") : TEXT("FAIL"), Checks, Failures);
	Results.Add(Summary);
	UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[WeaponNetObserve] %s"), *Summary);

	TArray<FString> Lines;
	Lines.Add(SRBuildMarker());
	Lines.Append(Results);
	const FString Path = FPaths::ProjectSavedDir() / TEXT("NetWeaponClientReport.txt");
	FFileHelper::SaveStringToFile(FString::Join(Lines, TEXT("\n")) + TEXT("\n"), *Path);
	UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[WeaponNetObserve] report written to %s"), *Path);

	// Final done acknowledgement: tell the host the report is on disk and keep repeating it
	// until the host sets the replicated confirmation flag, so the host never quits before
	// this report exists. Backstop: the core ticker still exits the process if the map
	// changes first, because this observer stops ticking after a map change.
	FTSTicker::GetCoreTicker().AddTicker(
		FTickerDelegate::CreateLambda([](float) { FPlatformMisc::RequestExit(false); return false; }),
		SRNetWeaponTest::DoneAckTimeoutSeconds);
	DoneAckStartTime = TotalTime;
	NextDoneAckTime = TotalTime + 1.0f;
	if (!Marine)
	{
		Marine = FindLocalMarine();
	}
	if (Marine)
	{
		Marine->Server_ConfirmCustomizationStep(SRNetWeaponTest::DoneAckSeq);
		UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[WeaponNetObserve] final done acknowledgement sent at %.2f s."), TotalTime);
	}
}

void ASRNetWeaponObserver::TickDoneAck()
{
	if (!Marine)
	{
		Marine = FindLocalMarine();
	}
	if (!TestActor)
	{
		TestActor = FindTestActor();
	}
	const bool bConfirmed = TestActor && TestActor->IsDoneAckConfirmed();
	if (bConfirmed || TotalTime - DoneAckStartTime > SRNetWeaponTest::DoneAckTimeoutSeconds - 5.0f)
	{
		UE_LOG(LogAetherwakeEmpires, Warning,
			TEXT("[WeaponNetObserve] final done acknowledgement %s at %.2f s; client exits."),
			bConfirmed ? TEXT("confirmed by the host") : TEXT("not confirmed, exit on timeout"), TotalTime);
		// Exit the client process directly. When the listen host quits first, the client can
		// travel to the default map and clear a pending quit timer, leaving the process open.
		FPlatformMisc::RequestExit(false);
		return;
	}
	if (Marine && TotalTime >= NextDoneAckTime)
	{
		Marine->Server_ConfirmCustomizationStep(SRNetWeaponTest::DoneAckSeq);
		NextDoneAckTime = TotalTime + 1.0f;
	}
}
