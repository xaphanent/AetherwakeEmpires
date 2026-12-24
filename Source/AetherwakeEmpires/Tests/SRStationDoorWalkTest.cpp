#include "Tests/SRStationDoorWalkTest.h"

#include "AetherwakeEmpires.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerController.h"
#include "HAL/PlatformMisc.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Net/UnrealNetwork.h"
#include "Player/SRMarineCharacter.h"
#include "Station/SRStationAudioComponent.h"
#include "Station/SRStationGenerator.h"
#include "Station/SRStationLayout.h"
#include "Tests/SRNetTestSwitch.h"

namespace
{
	constexpr float WalkPawnRadius = 34.0f;
	constexpr float WalkPawnHalfHeight = 88.0f;
	constexpr float WalkPawnZ = 100.0f;
	constexpr float WalkHostSeparationCm = 280.0f;
	constexpr float WalkHostStartGapCm = 120.0f;
	constexpr float WalkHostOpenTimeoutS = 120.0f;
	constexpr float WalkHostCloseTimeoutS = 60.0f;
}

ASRStationDoorWalkTest::ASRStationDoorWalkTest()
{
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.TickInterval = 0.0f;
	bReplicates = true;
	bAlwaysRelevant = true;
}

void ASRStationDoorWalkTest::BeginPlay()
{
	Super::BeginPlay();
	UE_LOG(LogAetherwakeEmpires, Warning,
		TEXT("[StationDoorWalkHost] co-op airlock door walk test starting, waiting for the client."));
}

void ASRStationDoorWalkTest::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);
	DOREPLIFETIME(ASRStationDoorWalkTest, HostStage);
	DOREPLIFETIME(ASRStationDoorWalkTest, HostOpenCues);
	DOREPLIFETIME(ASRStationDoorWalkTest, HostCloseCues);
	DOREPLIFETIME(ASRStationDoorWalkTest, HostLastCue);
	DOREPLIFETIME(ASRStationDoorWalkTest, HostDoorAlpha);
}

void ASRStationDoorWalkTest::SetHostStage(int32 NewStage)
{
	HostStage = NewStage;
	ForceNetUpdate();
}

APlayerController* ASRStationDoorWalkTest::FindLocalController() const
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

ASRMarineCharacter* ASRStationDoorWalkTest::FindHostMarine() const
{
	APlayerController* PC = FindLocalController();
	return PC ? Cast<ASRMarineCharacter>(PC->GetPawn()) : nullptr;
}

ASRMarineCharacter* ASRStationDoorWalkTest::FindOtherMarine() const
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

ASRStationGenerator* ASRStationDoorWalkTest::FindGenerator() const
{
	UWorld* World = GetWorld();
	if (!World)
	{
		return nullptr;
	}
	for (TActorIterator<ASRStationGenerator> It(World); It; ++It)
	{
		if (It->GetBuiltSeed() == 100 && It->GetAirlockDoorCount() >= 1)
		{
			return *It;
		}
	}
	return nullptr;
}

FVector ASRStationDoorWalkTest::DoorBaseLocation() const
{
	if (!Generator || Generator->GetAirlockDoorCount() < 1)
	{
		return FVector::ZeroVector;
	}
	const UStaticMeshComponent* Door = Generator->GetAirlockDoors()[0];
	if (!Door)
	{
		return FVector::ZeroVector;
	}
	const float Alpha = Generator->GetAirlockDoorOpenAlpha(0);
	return Door->GetComponentLocation() - FVector(0.0f, 0.0f, ASRStationGenerator::AirlockDoorSlideCm * Alpha);
}

void ASRStationDoorWalkTest::PlaceMarine(ASRMarineCharacter* Marine, const FVector& Point)
{
	if (!Marine)
	{
		return;
	}
	if (UCharacterMovementComponent* Movement = Marine->GetCharacterMovement())
	{
		Movement->StopMovementImmediately();
	}
	Marine->SetActorLocation(Point, false, nullptr, ETeleportType::TeleportPhysics);
	Marine->RefreshStationInteraction();
}

void ASRStationDoorWalkTest::SeparateHostFromClient()
{
	// Both players share one PlayerStart, so the host steps aside and the client can walk out.
	UWorld* World = GetWorld();
	if (!World || !HostMarine)
	{
		return;
	}
	const FVector Start = HostMarine->GetActorLocation();
	for (int32 Angle = 0; Angle < 360; Angle += 20)
	{
		const FVector Direction = FRotator(0.0f, static_cast<float>(Angle), 0.0f).Vector();
		const FVector Candidate(Start.X + Direction.X * WalkHostSeparationCm,
			Start.Y + Direction.Y * WalkHostSeparationCm, WalkPawnZ);
		if (!World->OverlapBlockingTestByChannel(Candidate, FQuat::Identity, ECC_Pawn,
			FCollisionShape::MakeCapsule(WalkPawnRadius, WalkPawnHalfHeight)))
		{
			PlaceMarine(HostMarine, Candidate);
			UE_LOG(LogAetherwakeEmpires, Warning,
				TEXT("[StationDoorWalkHost] host Marine stepped aside to %s so the client can walk out of the shared start."),
				*Candidate.ToCompactString());
			return;
		}
	}
}

void ASRStationDoorWalkTest::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	if (bFinished || !HasAuthority())
	{
		return;
	}
	TotalTime += DeltaSeconds;
	PhaseTime += DeltaSeconds;
	if (TotalTime > 200.0f)
	{
		Check(false, TEXT("co-op airlock door walk host check completes"), TEXT("timeout after 200 s"));
		Finish();
		return;
	}

	// Publish what the host sees so the client report can compare its own copy against it.
	if (Generator)
	{
		bool bChanged = false;
		const float Alpha = Generator->GetAirlockDoorOpenAlpha(0);
		if (HostDoorAlpha != Alpha)
		{
			HostDoorAlpha = Alpha;
			bChanged = true;
		}
		if (USRStationAudioComponent* Audio = Generator->GetStationAudio())
		{
			const int32 OpenCues = Audio->GetAirlockDoorOpenCount();
			const int32 CloseCues = Audio->GetAirlockDoorCloseCount();
			const FString LastCue = Audio->GetLastEventName();
			if (HostOpenCues != OpenCues)
			{
				HostOpenCues = OpenCues;
				bChanged = true;
			}
			if (HostCloseCues != CloseCues)
			{
				HostCloseCues = CloseCues;
				bChanged = true;
			}
			if (HostLastCue != LastCue)
			{
				HostLastCue = LastCue;
				bChanged = true;
			}
		}
		if (bChanged)
		{
			ForceNetUpdate();
		}
	}

	switch (Phase)
	{
	case EPhase::WaitForPlayers:
	{
		if (!Generator)
		{
			Generator = FindGenerator();
		}
		if (!HostMarine)
		{
			HostMarine = FindHostMarine();
		}
		if (!ClientMarine)
		{
			ClientMarine = FindOtherMarine();
		}
		if (!Generator || !HostMarine || !ClientMarine || !ClientMarine->GetController())
		{
			return;
		}
		Phase = EPhase::Settle;
		PhaseTime = 0.0f;
		UE_LOG(LogAetherwakeEmpires, Warning,
			TEXT("[StationDoorWalkHost] door base %s; host pawn %s, client pawn starts %s (%.2f s)."),
			*DoorBaseLocation().ToCompactString(), *HostMarine->GetActorLocation().ToCompactString(),
			*ClientMarine->GetActorLocation().ToCompactString(), TotalTime);
		return;
	}
	case EPhase::Settle:
	{
		if (!bSeparated)
		{
			bSeparated = true;
			if (FVector::Dist2D(HostMarine->GetActorLocation(), ClientMarine->GetActorLocation()) < WalkHostStartGapCm)
			{
				SeparateHostFromClient();
			}
		}
		if (!bCapturedCues)
		{
			bCapturedCues = true;
			if (USRStationAudioComponent* Audio = Generator->GetStationAudio())
			{
				OpenCuesAtStart = Audio->GetAirlockDoorOpenCount();
				CloseCuesAtStart = Audio->GetAirlockDoorCloseCount();
			}
		}
		if (PhaseTime < 2.5f)
		{
			return;
		}
		const FVector Base = DoorBaseLocation();
		const float Alpha = Generator->GetAirlockDoorOpenAlpha(0);
		const float ClientDist = FVector::Dist2D(ClientMarine->GetActorLocation(), Base);
		const float HostDist = FVector::Dist2D(HostMarine->GetActorLocation(), Base);
		const SRStation::FLayout Layout = SRStation::GenerateLayout(Generator->GetBuiltSeed());
		const int32 BridgeIndex = Layout.FindRoom(SRStation::ERoomRole::Bridge);
		bool bClientInBridge = false;
		if (BridgeIndex != INDEX_NONE)
		{
			const FVector Min = SRStation::WorldMin(Layout.Rooms[BridgeIndex].Cells);
			const FVector Max = SRStation::WorldMax(Layout.Rooms[BridgeIndex].Cells);
			const FVector Loc = ClientMarine->GetActorLocation();
			bClientInBridge = Loc.X >= Min.X && Loc.X <= Max.X && Loc.Y >= Min.Y && Loc.Y <= Max.Y;
		}
		const bool bClosed = Alpha <= 0.001f && bClientInBridge
			&& ClientDist > ASRStationGenerator::AirlockDoorOpenDistanceCm
			&& HostDist > ASRStationGenerator::AirlockDoorOpenDistanceCm;
		Check(bClosed, TEXT("client starts in the Bridge with the airlock door closed"),
			FString::Printf(TEXT("open %.2f, client pawn %.0f cm from the door (in Bridge %s), host pawn %.0f cm from the door"),
				Alpha, ClientDist, bClientInBridge ? TEXT("yes") : TEXT("no"), HostDist));
		if (!bClosed)
		{
			Finish();
			return;
		}
		Phase = EPhase::WaitOpen;
		PhaseTime = 0.0f;
		return;
	}
	case EPhase::WaitOpen:
	{
		const FVector Base = DoorBaseLocation();
		const float Alpha = Generator->GetAirlockDoorOpenAlpha(0);
		const float ClientDist = FVector::Dist2D(ClientMarine->GetActorLocation(), Base);
		const float HostDist = FVector::Dist2D(HostMarine->GetActorLocation(), Base);
		const bool bOk = Alpha >= 0.99f && HostDist > ASRStationGenerator::AirlockDoorOpenDistanceCm
			&& ClientDist <= ASRStationGenerator::AirlockDoorOpenDistanceCm;
		if (bOk)
		{
			Check(true, TEXT("host opens the airlock door while the client walks to it"),
				FString::Printf(TEXT("open %.2f after %.2f s; client pawn %.0f cm from the door, host pawn %.0f cm from the door"),
					Alpha, PhaseTime, ClientDist, HostDist));
			USRStationAudioComponent* Audio = Generator->GetStationAudio();
			const int32 OpenCues = Audio ? Audio->GetAirlockDoorOpenCount() : -1;
			const FString Last = Audio ? Audio->GetLastEventName() : TEXT("none");
			const int32 Samples = Audio ? Audio->GetLastGeneratedSampleCount() : 0;
			const bool bCueOk = Audio && OpenCues == OpenCuesAtStart + 1 && Last == TEXT("AirlockDoorOpen") && Samples > 0;
			Check(bCueOk, TEXT("host plays the airlock open cue"),
				FString::Printf(TEXT("open cues %d to %d, close cues %d, last event '%s', waveform samples %d"),
					OpenCuesAtStart, OpenCues, Audio ? Audio->GetAirlockDoorCloseCount() : -1, *Last, Samples));
			SetHostStage(1);
			Phase = EPhase::WaitClose;
			PhaseTime = 0.0f;
			return;
		}
		if (PhaseTime > WalkHostOpenTimeoutS)
		{
			Check(false, TEXT("host opens the airlock door while the client walks to it"),
				FString::Printf(TEXT("timeout: open %.2f after %.1f s; client pawn %s (%.0f cm from the door), host pawn %.0f cm from the door"),
					Alpha, PhaseTime, *ClientMarine->GetActorLocation().ToCompactString(), ClientDist, HostDist));
			Finish();
		}
		return;
	}
	case EPhase::WaitClose:
	{
		const FVector Base = DoorBaseLocation();
		const float Alpha = Generator->GetAirlockDoorOpenAlpha(0);
		const float ClientDist = FVector::Dist2D(ClientMarine->GetActorLocation(), Base);
		const float HostDist = FVector::Dist2D(HostMarine->GetActorLocation(), Base);
		if (Alpha <= 0.001f && ClientDist > ASRStationGenerator::AirlockDoorOpenDistanceCm)
		{
			Check(true, TEXT("host closes the airlock door when the client walks away"),
				FString::Printf(TEXT("open %.2f after %.2f s; client pawn %.0f cm from the door, host pawn %.0f cm from the door"),
					Alpha, PhaseTime, ClientDist, HostDist));
			USRStationAudioComponent* Audio = Generator->GetStationAudio();
			const int32 CloseCues = Audio ? Audio->GetAirlockDoorCloseCount() : -1;
			const FString Last = Audio ? Audio->GetLastEventName() : TEXT("none");
			const int32 Samples = Audio ? Audio->GetLastGeneratedSampleCount() : 0;
			const bool bCueOk = Audio && CloseCues == CloseCuesAtStart + 1 && Last == TEXT("AirlockDoorClose") && Samples > 0;
			Check(bCueOk, TEXT("host plays the airlock close cue"),
				FString::Printf(TEXT("close cues %d to %d, open cues %d, last event '%s', waveform samples %d"),
					CloseCuesAtStart, CloseCues, Audio ? Audio->GetAirlockDoorOpenCount() : -1, *Last, Samples));
			SetHostStage(2);
			Phase = EPhase::Done;
			PhaseTime = 0.0f;
			return;
		}
		if (PhaseTime > WalkHostCloseTimeoutS)
		{
			Check(false, TEXT("host closes the airlock door when the client walks away"),
				FString::Printf(TEXT("timeout: open %.2f after %.1f s; client pawn %s (%.0f cm from the door), host pawn %.0f cm from the door"),
					Alpha, PhaseTime, *ClientMarine->GetActorLocation().ToCompactString(), ClientDist, HostDist));
			Finish();
		}
		return;
	}
	case EPhase::Done:
		// Hold open a little longer so the client can finish its host match checks first.
		if (PhaseTime >= 6.0f)
		{
			Finish();
		}
		return;
	default:
		return;
	}
}

void ASRStationDoorWalkTest::Check(bool bCondition, const FString& Step, const FString& Detail)
{
	++Checks;
	const FString Line = FString::Printf(TEXT("%s  %-58s %s"), bCondition ? TEXT("PASS") : TEXT("FAIL"), *Step, *Detail);
	Results.Add(Line);
	if (bCondition)
	{
		UE_LOG(LogAetherwakeEmpires, Log, TEXT("[StationDoorWalkHost] %s"), *Line);
	}
	else
	{
		++Failures;
		UE_LOG(LogAetherwakeEmpires, Error, TEXT("[StationDoorWalkHost] %s"), *Line);
	}
}

void ASRStationDoorWalkTest::Finish()
{
	if (bFinished)
	{
		return;
	}
	bFinished = true;
	const FString Summary = FString::Printf(TEXT("RESULT: %s (%d checks, %d failed)"),
		Failures == 0 ? TEXT("PASS") : TEXT("FAIL"), Checks, Failures);
	Results.Add(Summary);
	UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[StationDoorWalkHost] %s"), *Summary);

	TArray<FString> Lines;
	Lines.Add(SRBuildMarker());
	Lines.Append(Results);
	const FString Path = FPaths::ProjectSavedDir() / TEXT("StationDoorWalkHostReport.txt");
	FFileHelper::SaveStringToFile(FString::Join(Lines, TEXT("\n")) + TEXT("\n"), *Path);
	UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[StationDoorWalkHost] report written to %s"), *Path);
	FPlatformMisc::RequestExit(false);
}
