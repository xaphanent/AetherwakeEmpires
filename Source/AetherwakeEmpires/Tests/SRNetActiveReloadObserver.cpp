#include "Tests/SRNetActiveReloadObserver.h"

#include "AetherwakeEmpires.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/PlayerController.h"
#include "HAL/PlatformMisc.h"
#include "InputCoreTypes.h"
#include "Kismet/KismetSystemLibrary.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Player/SRMarineCharacter.h"
#include "Tests/SRNetActiveReloadTest.h"
#include "Tests/SRNetTestSwitch.h"
#include "Tests/SRTestInput.h"
#include "Tests/SRTestWeapons.h"
#include "TimerManager.h"
#include "Weapons/SRActiveReloadComponent.h"
#include "Weapons/SRWeaponBase.h"

namespace
{
	// One shared limit for the server-to-client remaining time match and bar end checks.
	constexpr float ReloadRemainingLimitSeconds = 0.050f;
}

ASRNetActiveReloadObserver::ASRNetActiveReloadObserver()
{
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.TickInterval = 0.0f;
	bFocusedClockTest = FParse::Param(FCommandLine::Get(), TEXT("SRActiveReloadClockTest"));
	bFocusedLateRulingTest = FParse::Param(FCommandLine::Get(), TEXT("SRActiveReloadLateRulingTest"));
}

APlayerController* ASRNetActiveReloadObserver::FindLocalController() const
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

ASRMarineCharacter* ASRNetActiveReloadObserver::FindLocalMarine() const
{
	APlayerController* PC = FindLocalController();
	return PC ? Cast<ASRMarineCharacter>(PC->GetPawn()) : nullptr;
}

ASRNetActiveReloadTest* ASRNetActiveReloadObserver::FindTestActor() const
{
	UWorld* World = GetWorld();
	if (!World)
	{
		return nullptr;
	}
	for (TActorIterator<ASRNetActiveReloadTest> It(World); It; ++It)
	{
		return *It;
	}
	return nullptr;
}

FString ASRNetActiveReloadObserver::CaseLabel() const
{
	switch (ActiveCase)
	{
	case 1: return TEXT("early");
	case 2: return TEXT("late");
	case 3: return TEXT("perfect");
	case 10: return TEXT("clock");
	case 11: return TEXT("boundary");
	case 12: return TEXT("clock late ruling");
	default: return TEXT("none");
	}
}

void ASRNetActiveReloadObserver::ApplyClientNetSettings()
{
	if (bNetSettingsApplied)
	{
		return;
	}
	APlayerController* PC = FindLocalController();
	if (!PC)
	{
		return;
	}
	bNetSettingsApplied = true;
	int32 LagMs = 0;
	if (FParse::Value(FCommandLine::Get(), TEXT("SRLag="), LagMs) && LagMs > 0)
	{
		const FString LagReply = PC->ConsoleCommand(FString::Printf(TEXT("Net PktLag=%d"), LagMs));
		PC->ConsoleCommand(FString::Printf(TEXT("Net PktLagVariance=%d"), FMath::Max(1, LagMs / 4)));
		int32 LossPct = 0;
		if (FParse::Value(FCommandLine::Get(), TEXT("SRLoss="), LossPct) && LossPct > 0)
		{
			PC->ConsoleCommand(FString::Printf(TEXT("Net PktLoss=%d"), LossPct));
			UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[ActiveReloadObserve] client packet loss %d percent"), LossPct);
		}
		UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[ActiveReloadObserve] client latency %d ms: %s"),
			LagMs, *LagReply.TrimStartAndEnd());
	}
}

void ASRNetActiveReloadObserver::TapReload()
{
	APlayerController* PC = FindLocalController();
	if (!PC || bKeyDown)
	{
		return;
	}
	SRTestInput::SendKey(PC, EKeys::R, true);
	bKeyDown = true;
	KeyUpTime = TotalTime + 0.06f;
}

void ASRNetActiveReloadObserver::StartCase(int32 NewCase)
{
	ActiveCase = NewCase;
	CaseStage = ECaseStage::WaitAmmo;
	StageTime = 0.0f;
	LocalPressElapsed = -1.0f;
	bLocalPredictedPerfect = false;
	bSawWindowOpen = false;
	FocusFakeRetryUntil = -1.0f;
	bLateEndAckSent = false;
	OutcomeTime = -1.0f;
	LocalBarRemainingAtOutcome = 0.0f;
	LocalReloadDuration = 0.0f;
	ServerDurationAtOutcome = 0.0f;
	ServerRemainingAtOutcome = 0.0f;
	LocalProgressAtOutcome = 0.0f;
	ReloadEndBaseline = 0;
	UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[ActiveReloadObserve] case %d (%s) command received"),
		ActiveCase, *CaseLabel());
}

void ASRNetActiveReloadObserver::CompleteCase()
{
	CaseStage = ECaseStage::None;
	StageTime = 0.0f;
	++CompletedCases;
	if (PendingCase > 0)
	{
		const int32 Next = PendingCase;
		PendingCase = 0;
		StartCase(Next);
	}
}

void ASRNetActiveReloadObserver::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	if (bFinished)
	{
		return;
	}

	TotalTime += DeltaSeconds;
	StageTime += DeltaSeconds;

	if (GetNetMode() == NM_Standalone)
	{
		Check(false, TEXT("client is connected to the host"), TEXT("standalone, the host connection is gone"));
		Finish();
		return;
	}

	if (TotalTime > 120.0f)
	{
		Check(false, TEXT("active reload test completes"), TEXT("timeout after 120 s"));
		Finish();
		return;
	}

	ApplyClientNetSettings();

	if (bKeyDown && TotalTime >= KeyUpTime)
	{
		if (APlayerController* PC = FindLocalController())
		{
			SRTestInput::SendKey(PC, EKeys::R, false);
		}
		bKeyDown = false;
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

	Weapon = Marine->GetEquippedWeapon();
	ASRWeaponBase* WeaponPtr = Weapon.Get();
	if (!WeaponPtr)
	{
		return;
	}
	SRSetTestSpreadEnabled(WeaponPtr, false);

	if (TestActor->GetCommandSeq() > LastCommandSeq)
	{
		LastCommandSeq = TestActor->GetCommandSeq();
		const int32 NewCase = TestActor->GetCommandedCase();
		if (CaseStage == ECaseStage::None)
		{
			StartCase(NewCase);
		}
		else
		{
			PendingCase = NewCase;
			UE_LOG(LogAetherwakeEmpires, Warning,
				TEXT("[ActiveReloadObserve] case %d queued behind active case %d"), NewCase, ActiveCase);
		}
	}

	if (ActiveCase == 12 && !bLateEndAckSent
		&& (CaseStage == ECaseStage::WaitOutcome || CaseStage == ECaseStage::WaitReloadEnd)
		&& WeaponPtr->GetReloadEndReceiptCount() > ReloadEndBaseline)
	{
		if (ASRMarineCharacter* LocalMarine = FindLocalMarine())
		{
			LocalMarine->Server_ConfirmReloadEndSeen(WeaponPtr->GetReloadSeq());
			bLateEndAckSent = true;
			UE_LOG(LogAetherwakeEmpires, Warning,
				TEXT("[ActiveReloadObserve] case clock late ruling acknowledged reliable reload end seq %d, receipts %d"),
				WeaponPtr->GetReloadSeq(), WeaponPtr->GetReloadEndReceiptCount());
		}
	}

	if (CaseStage != ECaseStage::None)
	{
		USRActiveReloadComponent* Reload = WeaponPtr->FindComponentByClass<USRActiveReloadComponent>();
		switch (CaseStage)
		{
		case ECaseStage::WaitAmmo:
		{
			const ESRActiveReloadPhase Phase = WeaponPtr->GetActiveReloadPhase();
			if (!Reload || WeaponPtr->IsReloading()
				|| (Phase != ESRActiveReloadPhase::Idle && Phase != ESRActiveReloadPhase::Finished))
			{
				break;
			}
			if (WeaponPtr->GetCurrentAmmo() >= WeaponPtr->GetMagazineSize())
			{
				break;
			}
			// Wait for the Enhanced Input context. A press before it is ready is rejected
			// and never reaches the reload handler, so the server gets no request.
			if (!Marine->IsInputContextReady())
			{
				break;
			}
			OutcomeBaselineSeq = WeaponPtr->GetActiveReloadOutcomeSeq();
			ReloadEndBaseline = WeaponPtr->GetReloadEndReceiptCount();
			TapReload();
			CaseStage = ECaseStage::WaitLocalReload;
			StageTime = 0.0f;
			UE_LOG(LogAetherwakeEmpires, Warning,
				TEXT("[ActiveReloadObserve] case %d (%s) R pressed to start reload: local ammo %d / %d, baseline outcome seq %d"),
				ActiveCase, *CaseLabel(), WeaponPtr->GetCurrentAmmo(), WeaponPtr->GetMagazineSize(), OutcomeBaselineSeq);
			break;
		}
		case ECaseStage::WaitLocalReload:
			if (WeaponPtr->GetActiveReloadPhase() != ESRActiveReloadPhase::Idle || WeaponPtr->IsReloading())
			{
				CaseStage = ECaseStage::Timing;
				StageTime = 0.0f;
				UE_LOG(LogAetherwakeEmpires, Warning,
					TEXT("[ActiveReloadObserve] case %d (%s) local reload started: phase %d, reload elapsed %.3f s"),
					ActiveCase, *CaseLabel(), static_cast<int32>(WeaponPtr->GetActiveReloadPhase()),
					WeaponPtr->GetReloadElapsed());
			}
			else if (StageTime > 5.0f)
			{
				Check(false, *FString::Printf(TEXT("%s press starts the reload on the client"), *CaseLabel()),
					TEXT("local reload did not start within 5 s of the R press"));
				CompleteCase();
			}
			else if (StageTime > 0.3f && !bKeyDown && Marine->IsInputContextReady())
			{
				// The first simulated key can be rejected by the input path. Keep pressing
				// until the full 5 s window, because loss can delay input setup.
				UE_LOG(LogAetherwakeEmpires, Warning,
					TEXT("[ActiveReloadObserve] case %d (%s) local reload not started, retrying R press (waited %.2f s)"),
					ActiveCase, *CaseLabel(), StageTime);
				TapReload();
			}
			break;
		case ECaseStage::Timing:
		{
			const float Elapsed = WeaponPtr->GetReloadElapsed();
			const ESRActiveReloadPhase Phase = WeaponPtr->GetActiveReloadPhase();
			bool bPress = false;
			if (ActiveCase == 1)
			{
				bPress = Elapsed >= 0.25f;
			}
			else if (ActiveCase == 2)
			{
				bPress = Elapsed >= 1.50f;
			}
			else if (ActiveCase == 3)
			{
				if (Phase == ESRActiveReloadPhase::WindowOpen)
				{
					bSawWindowOpen = true;
					bPress = true;
				}
				else if (bSawWindowOpen && Phase == ESRActiveReloadPhase::Reloading)
				{
					UE_LOG(LogAetherwakeEmpires, Warning,
						TEXT("[ActiveReloadObserve] case perfect missed the local green window at %.3f s"), Elapsed);
					bPress = true;
				}
			}
			else if (ActiveCase == 12)
			{
				if (Phase == ESRActiveReloadPhase::WindowOpen)
				{
					bSawWindowOpen = true;
					bPress = true;
				}
				else if (bSawWindowOpen && Phase == ESRActiveReloadPhase::Reloading)
				{
					UE_LOG(LogAetherwakeEmpires, Warning,
						TEXT("[ActiveReloadObserve] case clock late ruling missed the local green window at %.3f s"), Elapsed);
					bPress = true;
				}
			}
			else if (ActiveCase == 10)
			{
				bPress = Elapsed >= 0.10f;
			}
			else if (ActiveCase == 11)
			{
				// The host sends the boundary misleading report from its server clock.
				bPress = true;
			}
			if (bPress)
			{
				LocalPressElapsed = Elapsed;
				if (ActiveCase == 12)
				{
					TapReload();
					UE_LOG(LogAetherwakeEmpires, Warning,
						TEXT("[ActiveReloadObserve] case clock late ruling R pressed at local %.3f s, outcome baseline %d"),
						LocalPressElapsed, OutcomeBaselineSeq);
				}
				else if (ActiveCase == 10)
				{
					if (ASRMarineCharacter* LocalMarine = FindLocalMarine())
					{
						LocalMarine->Server_SubmitActiveReload(1.0f);
						LocalMarine->Server_SubmitActiveReloadRetry(1.0f);
					}
					FocusFakeRetryUntil = TotalTime + 0.15f;
					UE_LOG(LogAetherwakeEmpires, Warning,
						TEXT("[ActiveReloadObserve] case clock focused misleading report 1.000 s sent at local %.3f s, outcome baseline %d"),
						LocalPressElapsed, OutcomeBaselineSeq);
				}
				else if (ActiveCase == 11)
				{
					UE_LOG(LogAetherwakeEmpires, Warning,
						TEXT("[ActiveReloadObserve] case boundary waiting for host misleading report at local %.3f s, outcome baseline %d"),
						LocalPressElapsed, OutcomeBaselineSeq);
				}
				else
				{
					TapReload();
					UE_LOG(LogAetherwakeEmpires, Warning,
						TEXT("[ActiveReloadObserve] case %d (%s) R pressed at local %.3f s, outcome baseline %d"),
						ActiveCase, *CaseLabel(), LocalPressElapsed, OutcomeBaselineSeq);
				}
				CaseStage = ECaseStage::WaitOutcome;
				StageTime = 0.0f;
			}
			break;
		}
		case ECaseStage::WaitOutcome:
		{
			if (ActiveCase == 10 && FocusFakeRetryUntil > 0.0f
				&& WeaponPtr->GetActiveReloadOutcomeSeq() <= OutcomeBaselineSeq)
			{
				if (TotalTime <= FocusFakeRetryUntil)
				{
					if (ASRMarineCharacter* LocalMarine = FindLocalMarine())
					{
						LocalMarine->Server_SubmitActiveReloadRetry(1.0f);
					}
				}
				else
				{
					FocusFakeRetryUntil = -1.0f;
				}
			}
			if (OutcomeTime < 0.0f)
			{
				// The simulated key is processed after the press tick, so sample the local
				// prediction here before the server outcome can replace it.
				bLocalPredictedPerfect = WeaponPtr->GetActiveReloadPhase() == ESRActiveReloadPhase::Finished;
			}
			if (WeaponPtr->GetActiveReloadOutcomeSeq() > OutcomeBaselineSeq
				&& WeaponPtr->GetActiveReloadOutcome() != ESRActiveReloadResult::None)
			{
				const ESRActiveReloadResult Outcome = WeaponPtr->GetActiveReloadOutcome();
				const TCHAR* OutcomeText = Outcome == ESRActiveReloadResult::Perfect ? TEXT("Perfect") : TEXT("Miss");
				ServerDurationAtOutcome = WeaponPtr->GetActiveReloadDuration();
				ServerRemainingAtOutcome = WeaponPtr->GetActiveReloadRemaining();
				LocalReloadDuration = Reload ? Reload->GetReloadDuration() : 0.0f;
				const ESRActiveReloadPhase LocalPhaseAtOutcome = WeaponPtr->GetActiveReloadPhase();
				// The ruling can arrive after the reliable reload end already cancelled the
				// local bar. In that late-ruling case the server remaining time is zero and no
				// live local bar exists to compare; check that the bar was cancelled at the end.
				const bool bLateRuling = LocalPhaseAtOutcome == ESRActiveReloadPhase::Idle
					&& !WeaponPtr->IsReloading()
					&& (ServerRemainingAtOutcome <= KINDA_SMALL_NUMBER
						|| WeaponPtr->GetReloadEndReceiptCount() > ReloadEndBaseline);
				if (bLateRuling)
				{
					ServerRemainingAtOutcome = 0.0f;
					LocalProgressAtOutcome = 1.0f;
					LocalBarRemainingAtOutcome = 0.0f;
				}
				else
				{
					LocalProgressAtOutcome = WeaponPtr->GetReloadProgress();
					LocalBarRemainingAtOutcome = FMath::Max(0.0f, 1.0f - LocalProgressAtOutcome) * LocalReloadDuration;
				}
				OutcomeTime = TotalTime;

				const float ExpectedProgress = ServerDurationAtOutcome > 0.001f
					? FMath::Clamp((ServerDurationAtOutcome - ServerRemainingAtOutcome) / ServerDurationAtOutcome, 0.0f, 1.0f)
					: 0.0f;
				const ESRActiveReloadResult ExpectedOutcome = (ActiveCase == 3 || ActiveCase == 12)
					? ESRActiveReloadResult::Perfect : ESRActiveReloadResult::Miss;
				const float ProgressGap = FMath::Abs(LocalProgressAtOutcome - ExpectedProgress);
				const float RemainingGap = FMath::Abs(LocalBarRemainingAtOutcome - ServerRemainingAtOutcome);
				const bool bDurationMatch = FMath::Abs(LocalReloadDuration - ServerDurationAtOutcome) <= 0.01f;
				const bool bProgressMatch = ProgressGap <= 0.08f;
				const bool bRemainingMatch = RemainingGap <= ReloadRemainingLimitSeconds;
				const bool bOutcomeMatch = Outcome == ExpectedOutcome;
				const bool bBarMatch = bLateRuling
					? bOutcomeMatch
					: (bDurationMatch && bProgressMatch && bRemainingMatch && bOutcomeMatch);
				if (ActiveCase == 10)
				{
					if (ASRMarineCharacter* LocalMarine = FindLocalMarine())
					{
						LocalMarine->Server_SubmitActiveReload(0.99f);
					}
					UE_LOG(LogAetherwakeEmpires, Warning,
						TEXT("[ActiveReloadObserve] case clock focused second press 0.990 s sent after replicated ruling seq %d"),
						OutcomeBaselineSeq);
					Check(bBarMatch,
						TEXT("focused client reload bar matches replicated remaining time"),
						bLateRuling
							? FString::Printf(TEXT("late ruling outcome %s, server total %.3f s, server remaining %.3f s, local bar cancelled at server end (phase %d, bar remaining %.3f s, reloading %d), misleading report 1.000 s ignored, second press 0.990 s sent"),
								OutcomeText, ServerDurationAtOutcome, ServerRemainingAtOutcome,
								static_cast<int32>(LocalPhaseAtOutcome), LocalBarRemainingAtOutcome, WeaponPtr->IsReloading() ? 1 : 0)
							: FString::Printf(TEXT("outcome %s, replicated remaining %.3f s, client bar remaining %.3f s (gap %.3f s, limit %.3f s), server total %.3f s, client duration %.3f s (limit diff 0.010 s), server progress %.3f, client progress %.3f (gap %.3f, limit 0.080), misleading report 1.000 s ignored, second press 0.990 s sent"),
								OutcomeText, ServerRemainingAtOutcome, LocalBarRemainingAtOutcome, RemainingGap,
								ReloadRemainingLimitSeconds,
								ServerDurationAtOutcome, LocalReloadDuration, ExpectedProgress, LocalProgressAtOutcome, ProgressGap));
				}
				else
				{
					const TCHAR* ExpectedOutcomeText = ExpectedOutcome == ESRActiveReloadResult::Perfect ? TEXT("Perfect") : TEXT("Miss");
					Check(bBarMatch,
						*FString::Printf(TEXT("client reload bar matches server after %s press"), *CaseLabel()),
						bLateRuling
							? FString::Printf(TEXT("late ruling outcome %s (expected %s), server total %.3f s, server remaining %.3f s, local bar cancelled at server end (phase %d, bar remaining %.3f s, reloading %d), local press %.3f s, predicted %s"),
								OutcomeText, ExpectedOutcomeText, ServerDurationAtOutcome, ServerRemainingAtOutcome,
								static_cast<int32>(LocalPhaseAtOutcome), LocalBarRemainingAtOutcome, WeaponPtr->IsReloading() ? 1 : 0,
								LocalPressElapsed, bLocalPredictedPerfect ? TEXT("Perfect") : TEXT("Miss"))
							: FString::Printf(TEXT("outcome %s (expected %s), server total %.3f s, client bar duration %.3f s (limit diff 0.010), server remaining %.3f s, client bar remaining %.3f s (limit diff %.3f), server progress %.3f, client progress %.3f (limit diff 0.080), local press %.3f s, predicted %s"),
								OutcomeText, ExpectedOutcomeText,
								ServerDurationAtOutcome, LocalReloadDuration, ServerRemainingAtOutcome, LocalBarRemainingAtOutcome,
								ReloadRemainingLimitSeconds, ExpectedProgress, LocalProgressAtOutcome, LocalPressElapsed,
								bLocalPredictedPerfect ? TEXT("Perfect") : TEXT("Miss")));
				}
				UE_LOG(LogAetherwakeEmpires, Warning,
					TEXT("[ActiveReloadObserve] case %d (%s) outcome=%s server_total=%.3f server_remaining=%.3f local_duration=%.3f local_progress=%.3f expected_progress=%.3f bar_remaining=%.3f duration_gap=%.3f progress_gap=%.3f remaining_gap=%.3f"),
					ActiveCase, *CaseLabel(), OutcomeText, ServerDurationAtOutcome, ServerRemainingAtOutcome,
					LocalReloadDuration, LocalProgressAtOutcome, ExpectedProgress, LocalBarRemainingAtOutcome,
					FMath::Abs(LocalReloadDuration - ServerDurationAtOutcome), ProgressGap, RemainingGap);
				CaseStage = ECaseStage::WaitReloadEnd;
				StageTime = 0.0f;
			}
			else if (StageTime > 12.0f)
			{
				Check(false, *FString::Printf(TEXT("client receives server ruling for %s press"), *CaseLabel()),
					TEXT("no replicated server active reload ruling within 12 s"));
				CompleteCase();
			}
			break;
		}
		case ECaseStage::WaitReloadEnd:
		{
			// The local bar must be cancelled to Idle by the reliable server reload end. The
			// bar reaching zero is not enough, because a lost reload flag can leave it active.
			const ESRActiveReloadPhase LocalPhaseAtEnd = WeaponPtr->GetActiveReloadPhase();
			const float EndProgress = LocalPhaseAtEnd != ESRActiveReloadPhase::Idle
				? WeaponPtr->GetReloadProgress() : 0.0f;
			const float LocalBarRemainingAtEnd = LocalPhaseAtEnd != ESRActiveReloadPhase::Idle
				? FMath::Max(0.0f, 1.0f - EndProgress) * LocalReloadDuration : 0.0f;
			const bool bReloadEndReceived = WeaponPtr->GetReloadEndReceiptCount() > ReloadEndBaseline;
			const bool bLocalBarCancelledByEnd = LocalPhaseAtEnd == ESRActiveReloadPhase::Idle
				&& bReloadEndReceived && !WeaponPtr->IsReloading();
			if (bLocalBarCancelledByEnd)
			{
				const float EndRemainingGap = FMath::Abs(LocalBarRemainingAtOutcome - ServerRemainingAtOutcome);
				const TCHAR* EndState = TEXT("cancelled by reliable reload end");
				Check(EndRemainingGap <= ReloadRemainingLimitSeconds,
					ActiveCase == 10
						? TEXT("focused client reload bar ends with replicated reload")
						: *FString::Printf(TEXT("client reload bar ends with the server reload after %s press"), *CaseLabel()),
					FString::Printf(TEXT("server remaining %.3f s, client bar remaining %.3f s (gap %.3f s, limit %.3f s), local bar %s (phase %d, end remaining %.3f s, reloading %d, end receipts %d), local bar ended %.3f s after outcome"),
						ServerRemainingAtOutcome, LocalBarRemainingAtOutcome, EndRemainingGap, ReloadRemainingLimitSeconds,
						EndState, static_cast<int32>(LocalPhaseAtEnd), LocalBarRemainingAtEnd,
						WeaponPtr->IsReloading() ? 1 : 0, WeaponPtr->GetReloadEndReceiptCount(), TotalTime - OutcomeTime));
				UE_LOG(LogAetherwakeEmpires, Warning,
					TEXT("[ActiveReloadObserve] case %d (%s) local bar ended: %s, end remaining gap %.3f s, phase %d, end remaining %.3f s, reloading %d, end receipts %d, %.3f s after outcome"),
					ActiveCase, *CaseLabel(), EndState, EndRemainingGap, static_cast<int32>(LocalPhaseAtEnd), LocalBarRemainingAtEnd,
					WeaponPtr->IsReloading() ? 1 : 0, WeaponPtr->GetReloadEndReceiptCount(), TotalTime - OutcomeTime);
				CompleteCase();
			}
			else if (StageTime > 15.0f)
			{
				Check(false, *FString::Printf(TEXT("client sees reload end after %s press"), *CaseLabel()),
					FString::Printf(TEXT("reliable reload end did not cancel the local bar within 15 s (phase %d, reloading %d, end receipts %d since baseline %d)"),
						static_cast<int32>(LocalPhaseAtEnd), WeaponPtr->IsReloading() ? 1 : 0,
						WeaponPtr->GetReloadEndReceiptCount(), ReloadEndBaseline));
				CompleteCase();
			}
			break;
		}
		default:
			break;
		}
	}

	const int32 ExpectedCases = bFocusedLateRulingTest ? 1 : 3;
	if (CaseStage == ECaseStage::None && CompletedCases >= ExpectedCases && TestActor->AreAllCasesDone())
	{
		Finish();
	}
}

void ASRNetActiveReloadObserver::Check(bool bCondition, const FString& Step, const FString& Detail)
{
	++Checks;
	const FString Line = FString::Printf(TEXT("%s  %-46s %s"), bCondition ? TEXT("PASS") : TEXT("FAIL"), *Step, *Detail);
	Results.Add(Line);
	if (bCondition)
	{
		UE_LOG(LogAetherwakeEmpires, Log, TEXT("[ActiveReloadObserve] %s"), *Line);
	}
	else
	{
		++Failures;
		UE_LOG(LogAetherwakeEmpires, Error, TEXT("[ActiveReloadObserve] %s"), *Line);
	}
}

void ASRNetActiveReloadObserver::Finish()
{
	if (bFinished)
	{
		return;
	}
	bFinished = true;
	const FString Summary = FString::Printf(TEXT("RESULT: %s (%d checks, %d failed)"),
		Failures == 0 ? TEXT("PASS") : TEXT("FAIL"), Checks, Failures);
	Results.Add(Summary);
	UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[ActiveReloadObserve] %s"), *Summary);

	TArray<FString> Lines;
	Lines.Add(SRBuildMarker());
	Lines.Append(Results);
	const TCHAR* ReportName = bFocusedLateRulingTest ? TEXT("ActiveReloadLateRulingClientReport.txt")
		: (bFocusedClockTest ? TEXT("ActiveReloadClockClientReport.txt") : TEXT("NetActiveReloadClientReport.txt"));
	const FString Path = FPaths::ProjectSavedDir() / ReportName;
	FFileHelper::SaveStringToFile(FString::Join(Lines, TEXT("\n")) + TEXT("\n"), *Path);
	UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[ActiveReloadObserve] report written to %s"), *Path);

	if (APlayerController* PC = FindLocalController())
	{
		FTimerDelegate QuitDelegate = FTimerDelegate::CreateWeakLambda(this, [this, PC]()
		{
			UKismetSystemLibrary::QuitGame(this, PC, EQuitPreference::Quit, false);
		});
		GetWorldTimerManager().SetTimer(FinishTimer, QuitDelegate, 3.0f, false);
	}
	else
	{
		FPlatformMisc::RequestExit(false);
	}
}
