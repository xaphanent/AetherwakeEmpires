#include "Tests/SRNetWeaponTest.h"

#include "AetherwakeEmpires.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Game/SRPlayerState.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerController.h"
#include "HAL/PlatformMisc.h"
#include "Kismet/KismetSystemLibrary.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Net/UnrealNetwork.h"
#include "Player/SRMarineCharacter.h"
#include "Tests/SRNetTestSwitch.h"
#include "Tests/SRNetWeaponTestCommon.h"
#include "Weapons/SRWeaponBase.h"
#include "Weapons/SRWeaponInventoryComponent.h"

ASRNetWeaponTest::ASRNetWeaponTest()
{
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.TickInterval = 0.0f;
	bReplicates = true;
	bAlwaysRelevant = true;
}

void ASRNetWeaponTest::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);
	DOREPLIFETIME(ASRNetWeaponTest, CommandSeq);
	DOREPLIFETIME(ASRNetWeaponTest, CommandedCase);
	DOREPLIFETIME(ASRNetWeaponTest, bAllCasesDone);
	DOREPLIFETIME(ASRNetWeaponTest, bDoneAckConfirmed);
}

void ASRNetWeaponTest::BeginPlay()
{
	Super::BeginPlay();
	Results.Reset();
	UE_LOG(LogAetherwakeEmpires, Warning,
		TEXT("[WeaponNetHost] catalog weapon and inventory net test starting, waiting for the client."));
}

APlayerController* ASRNetWeaponTest::FindLocalController() const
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

ASRMarineCharacter* ASRNetWeaponTest::FindHostMarine() const
{
	APlayerController* PC = FindLocalController();
	return PC ? Cast<ASRMarineCharacter>(PC->GetPawn()) : nullptr;
}

ASRMarineCharacter* ASRNetWeaponTest::FindOtherMarine() const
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

void ASRNetWeaponTest::ApplyHostNetSettings()
{
	if (bHostNetApplied)
	{
		return;
	}
	APlayerController* PC = FindLocalController();
	if (!PC)
	{
		return;
	}
	bHostNetApplied = true;
	int32 HostLoss = 0;
	if (FParse::Value(FCommandLine::Get(), TEXT("SRHostLoss="), HostLoss) && HostLoss > 0)
	{
		PC->ConsoleCommand(FString::Printf(TEXT("Net PktLoss=%d"), HostLoss));
		UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[WeaponNetHost] host link packet loss %d percent"), HostLoss);
	}
	int32 HostLag = 0;
	if (FParse::Value(FCommandLine::Get(), TEXT("SRHostLag="), HostLag) && HostLag > 0)
	{
		const FString Reply = PC->ConsoleCommand(FString::Printf(TEXT("Net PktLag=%d"), HostLag));
		PC->ConsoleCommand(FString::Printf(TEXT("Net PktLagVariance=%d"), FMath::Max(1, HostLag / 4)));
		UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[WeaponNetHost] host link latency %d ms: %s"),
			HostLag, *Reply.TrimStartAndEnd());
	}
	float LaneHold = 0.0f;
	if (FParse::Value(FCommandLine::Get(), TEXT("SRLaneHold="), LaneHold) && LaneHold > 0.0f)
	{
		LaneHoldSeconds = FMath::Clamp(LaneHold, 0.0f, 30.0f);
		UE_LOG(LogAetherwakeEmpires, Warning,
			TEXT("[WeaponNetHost] lane hold %.1f s per moving case: the client copy holds W and runs the open lane past the turn points before the host checks the case."),
			LaneHoldSeconds);
	}
}

void ASRNetWeaponTest::Check(bool bCondition, const FString& Step, const FString& Detail)
{
	++Checks;
	const FString Line = FString::Printf(TEXT("%s  %-58s %s"), bCondition ? TEXT("PASS") : TEXT("FAIL"), *Step, *Detail);
	Results.Add(Line);
	if (bCondition)
	{
		UE_LOG(LogAetherwakeEmpires, Log, TEXT("[WeaponNetHost] %s"), *Line);
	}
	else
	{
		++Failures;
		UE_LOG(LogAetherwakeEmpires, Error, TEXT("[WeaponNetHost] %s"), *Line);
	}
}

void ASRNetWeaponTest::StartCase(int32 NewCase)
{
	ActiveCase = NewCase;
	StageTime = 0.0f;
	if (NewCase == SRNetWeaponTest::StressCase)
	{
		bStressStateLatched = false;
		StressStateDetail.Reset();
	}
	CommandedCase = NewCase;
	++CommandSeq;
	ForceNetUpdate();
	UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[WeaponNetHost] command seq %d: case %d at %.2f s"),
		CommandSeq, CommandedCase, TotalTime);
}

void ASRNetWeaponTest::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	if (bFinished || !HasAuthority())
	{
		return;
	}

	ApplyHostNetSettings();
	TotalTime += DeltaSeconds;

	if (bWaitingDone)
	{
		DoneTime += DeltaSeconds;
		// The client writes its report when the replicated all-cases-done flag reaches it,
		// then sends a final done acknowledgement (DoneAckSeq) on the reliable step ack RPC
		// and repeats it until it gets the confirmation below. Wait for that acknowledgement
		// instead of a fixed time, so the host never quits before the client report is
		// written, also under heavy loss. The wait runs before the client lookup and the
		// total timeout so a null ClientMarine cannot stall it.
		if (!ClientMarine)
		{
			ClientMarine = FindOtherMarine();
		}
		if (ClientMarine && ClientMarine->GetClientCustomizationAckSeq() >= SRNetWeaponTest::DoneAckSeq)
		{
			// Set the replicated confirmation flag so the client exits, and keep the host
			// open a few seconds so the flag reaches the client before the host quits.
			const float EchoGraceSeconds = 5.0f;
			if (!bDoneAckSeen)
			{
				bDoneAckSeen = true;
				DoneAckSeenTime = DoneTime;
				bDoneAckConfirmed = true;
				ForceNetUpdate();
				UE_LOG(LogAetherwakeEmpires, Warning,
					TEXT("[WeaponNetHost] client final done acknowledgement at %.2f s (%.2f s after the last case); confirmation flag sent, host exits after %.0f s."),
					TotalTime, DoneTime, EchoGraceSeconds);
			}
			if (DoneTime - DoneAckSeenTime >= EchoGraceSeconds)
			{
				Finish();
			}
			return;
		}
		if (!bDoneAckSeen && DoneTime >= SRNetWeaponTest::DoneAckTimeoutSeconds)
		{
			Check(false, TEXT("client final done acknowledgement"),
				FString::Printf(TEXT("no done ack from the client within %.0f s"), SRNetWeaponTest::DoneAckTimeoutSeconds));
			Finish();
		}
		return;
	}

	// The lane hold keeps each moving case live longer, so the total limit grows with it.
	const float TotalLimit = 240.0f + LaneHoldSeconds * SRNetWeaponTest::NumAnimFamilies * 3.0f;
	if (TotalTime > TotalLimit)
	{
		Check(false, TEXT("catalog weapon net test completes"), TEXT("timeout after 240 s"));
		bAllCasesDone = true;
		ForceNetUpdate();
		Finish();
		return;
	}

	if (!ClientMarine)
	{
		ClientMarine = FindOtherMarine();
	}
	if (!ClientMarine)
	{
		return;
	}

	if (!bStarted)
	{
		if (!ClientMarine->GetController() || !ClientMarine->GetWeaponInventory()
			|| ClientMarine->GetWeaponInventory()->GetOwnedWeaponIds().Num() == 0)
		{
			return;
		}
		bStarted = true;
		StartCase(1);
		return;
	}

	if (ActiveCase < 1 || ActiveCase > SRNetWeaponTest::NumCases)
	{
		return;
	}

	StageTime += DeltaSeconds;
	const SRNetWeaponTest::FExpectation Expectation = SRNetWeaponTest::GetExpectation(ActiveCase);
	const FString Step = FString::Printf(TEXT("Case %d server: %s"), ActiveCase, *Expectation.Title);
	const int32 AckSeq = ClientMarine->GetClientCustomizationAckSeq();

	FString Detail;
	bool bServerReady = false;
	if (ActiveCase == 1)
	{
		bServerReady = SRNetWeaponTest::VerifyStarterInventory(ClientMarine, Detail);
	}
	else if (ActiveCase == SRNetWeaponTest::StressCase)
	{
		// The overlap stress case starts sending keys right after the case 13 ack, so on the
		// server the state can move on before the ack reaches us. Latch the settled case 13
		// detail as soon as the server copy shows it, then require the ack for the PASS.
		if (!bStressStateLatched)
		{
			FString ReadyDetail;
			if (SRNetWeaponTest::VerifyStressSettled(ClientMarine, &ViperPartsBeforeSwitch, ReadyDetail))
			{
				bStressStateLatched = true;
				StressStateDetail = MoveTemp(ReadyDetail);
			}
		}
		bServerReady = bStressStateLatched;
		if (bServerReady)
		{
			Detail = StressStateDetail;
		}
	}
	else if (ActiveCase == SRNetWeaponTest::OverlapStressCase)
	{
		bServerReady = SRNetWeaponTest::VerifyOverlapStressSettled(ClientMarine, &ViperPartsBeforeSwitch, Detail);
	}
	else if (SRNetWeaponTest::IsAnimationCase(ActiveCase))
	{
		const SRNetWeaponTest::FAnimExpectation Anim = SRNetWeaponTest::GetAnimExpectation(ActiveCase);
		bServerReady = SRNetWeaponTest::VerifyBodyMontage(ClientMarine, Anim.State, Anim.Family, Anim.WeaponId, Detail);
	}
	else
	{
		const bool bCheckSerials = ActiveCase == 12;
		bServerReady = SRNetWeaponTest::VerifyState(ClientMarine, Expectation,
			bCheckSerials, bCheckSerials ? &ViperPartsBeforeSwitch : nullptr, Detail);
	}

	if (!bServerReady || AckSeq < CommandSeq)
	{
		const float CaseTimeout = (ActiveCase == SRNetWeaponTest::StressCase || ActiveCase == SRNetWeaponTest::OverlapStressCase
			|| SRNetWeaponTest::IsAnimationCase(ActiveCase)) ? 35.0f : 25.0f;
		if (StageTime > CaseTimeout)
		{
			Check(false, Step, FString::Printf(TEXT("timeout: serverReady=%d ack seq %d (command seq %d) %s"),
				bServerReady ? 1 : 0, AckSeq, CommandSeq, *Detail));
			bAllCasesDone = true;
			ForceNetUpdate();
			Finish();
		}
		return;
	}

	// Lane hold: the case is ready and acknowledged, but the host keeps it live for
	// LaneHoldSeconds so the client copy, with W still held by ApplyAnimInput, runs the
	// open lane from the runway start to the east turn point and back to the west turn
	// point. Only Run, Sprint and Walk move forward; Idle and CoverCrouching stand still.
	if (LaneHoldSeconds > 0.0f && SRNetWeaponTest::IsAnimationCase(ActiveCase))
	{
		const SRNetWeaponTest::FAnimExpectation HoldAnim = SRNetWeaponTest::GetAnimExpectation(ActiveCase);
		const bool bMoving = HoldAnim.State == TEXT("Run") || HoldAnim.State == TEXT("Sprint") || HoldAnim.State == TEXT("Walk");
		if (bMoving && StageTime < LaneHoldSeconds)
		{
			return;
		}
	}

	Check(true, Step, Detail);

	if (ActiveCase >= SRNetWeaponTest::NumCases)
	{
		bAllCasesDone = true;
		ForceNetUpdate();
		bWaitingDone = true;
		DoneTime = 0.0f;
		UE_LOG(LogAetherwakeEmpires, Warning,
			TEXT("[WeaponNetHost] all %d cases done at %.2f s, final weapon %s."),
			SRNetWeaponTest::NumCases, TotalTime,
			ClientMarine->GetEquippedWeapon() ? *ClientMarine->GetEquippedWeapon()->GetCatalogWeaponId().ToString() : TEXT("none"));
		return;
	}

	const int32 NextCase = ActiveCase + 1;
	if (SRNetWeaponTest::IsAnimationCase(NextCase))
	{
		const SRNetWeaponTest::FAnimExpectation Anim = SRNetWeaponTest::GetAnimExpectation(NextCase);
		const SRNetWeaponTest::FAnimExpectation Previous = SRNetWeaponTest::GetAnimExpectation(NextCase - 1);
		const bool bNewBlock = NextCase == SRNetWeaponTest::FirstAnimCase || Previous.WeaponId != Anim.WeaponId;
		// Every moving case starts again from the runway start. Under heavy loss the command
		// and ack round trips take seconds, so a moving case can outlast the open lane. The
		// client copy turns back toward the runway before the east wall, and this reset still
		// gives each moving case a clean start.
		const bool bMovingCase = Anim.State == TEXT("Run") || Anim.State == TEXT("Sprint") || Anim.State == TEXT("Walk");
		if (bNewBlock || bMovingCase)
		{
			if (UCharacterMovementComponent* Move = ClientMarine->GetCharacterMovement())
			{
				Move->StopMovementImmediately();
			}
			ClientMarine->SetActorLocation(FVector(-1850.0f, -1300.0f, 100.0f), false, nullptr, ETeleportType::TeleportPhysics);
			ClientMarine->SetActorRotation(FRotator::ZeroRotator);
			if (!bNewBlock)
			{
				UE_LOG(LogAetherwakeEmpires, Warning,
					TEXT("[WeaponNetHost] case %d (%s / %s) resets the client copy to the runway start at %.2f s."),
					NextCase, *Anim.State, *Anim.Family, TotalTime);
			}
		}
		if (bNewBlock)
		{
			// Animation coverage equips one weapon per family. Unlock a missing family here
			// so the starter loadout can stay small while every montage is still checked.
			if (USRWeaponInventoryComponent* Inventory = ClientMarine->GetWeaponInventory())
			{
				if (!Inventory->OwnsWeapon(Anim.WeaponId))
				{
					Inventory->AddOwnedWeapon(Anim.WeaponId);
				}
			}
			const bool bEquipped = ClientMarine->EquipWeaponById(Anim.WeaponId);
			UE_LOG(LogAetherwakeEmpires, Warning,
				TEXT("[WeaponNetHost] animation block %s equips %s on client copy=%d at %.2f s"),
				*Anim.Family, *Anim.WeaponId.ToString(), bEquipped ? 1 : 0, TotalTime);
		}
	}
	if (NextCase == 6)
	{
		USRWeaponInventoryComponent* Inventory = ClientMarine->GetWeaponInventory();
		const bool bSwitched = ClientMarine->EquipWeaponById(TEXT("viper_compact"));
		ASRWeaponBase* Weapon = ClientMarine->GetEquippedWeapon();
		if (Inventory && Weapon)
		{
			FSRPartInstance HeavyBarrel;
			HeavyBarrel.PartId = TEXT("barrel_heavy_siege");
			FSRPartInstance LongOptic;
			LongOptic.PartId = TEXT("optic_long_scope");
			const bool bAddedBarrel = Inventory->AddPart(HeavyBarrel);
			const bool bAddedOptic = Inventory->AddPart(LongOptic);
			int32 OpticSerial = 0;
			for (const FSRPartInstance& Part : Inventory->GetParts())
			{
				if (Part.PartId == FName(TEXT("optic_long_scope")))
				{
					OpticSerial = Part.Serial;
					break;
				}
			}
			const bool bEquipped = OpticSerial > 0 && Inventory->EquipPart(OpticSerial, Weapon);
			UE_LOG(LogAetherwakeEmpires, Warning,
				TEXT("[WeaponNetHost] server switches to viper_compact=%d, grants barrel_heavy_siege=%d and optic_long_scope=%d, equips optic serial %d=%d at %.2f s"),
				bSwitched ? 1 : 0, bAddedBarrel ? 1 : 0, bAddedOptic ? 1 : 0, OpticSerial, bEquipped ? 1 : 0, TotalTime);
		}
	}
	if (NextCase == 11)
	{
		if (const ASRWeaponBase* Weapon = ClientMarine->GetEquippedWeapon())
		{
			ViperPartsBeforeSwitch = Weapon->GetEquippedParts();
		}
	}
	StartCase(NextCase);
}

void ASRNetWeaponTest::Finish()
{
	if (bFinished)
	{
		return;
	}
	bFinished = true;
	const FString Summary = FString::Printf(TEXT("RESULT: %s (%d checks, %d failed)"),
		Failures == 0 ? TEXT("PASS") : TEXT("FAIL"), Checks, Failures);
	Results.Add(Summary);
	UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[WeaponNetHost] %s"), *Summary);

	TArray<FString> Lines;
	Lines.Add(SRBuildMarker());
	Lines.Append(Results);
	const FString Path = FPaths::ProjectSavedDir() / TEXT("NetWeaponHostReport.txt");
	FFileHelper::SaveStringToFile(FString::Join(Lines, TEXT("\n")) + TEXT("\n"), *Path);
	UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[WeaponNetHost] report written to %s"), *Path);

	if (APlayerController* PC = FindLocalController())
	{
		UKismetSystemLibrary::QuitGame(this, PC, EQuitPreference::Quit, false);
	}
	else
	{
		FPlatformMisc::RequestExit(false);
	}
}
