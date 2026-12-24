#include "Tests/SRStationAirlockTest.h"

#include "AetherwakeEmpires.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerController.h"
#include "HAL/PlatformMisc.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Player/SRMarineCharacter.h"
#include "Station/SRStationGenerator.h"
#include "Tests/SRNetTestSwitch.h"

namespace
{
	constexpr float AirlockStandDistanceCm = 220.0f;
	constexpr float AirlockFarDistanceCm = 1200.0f;
	constexpr float AirlockPawnRadius = 34.0f;
	constexpr float AirlockPawnHalfHeight = 88.0f;
	constexpr float AirlockStandZ = 100.0f;
	// Bad-link margins: with 300 ms latency and 45 percent loss each way the client observer
	// needs time to spawn and see the closed door before the cycle starts, the open state must
	// stay long enough to arrive over the lossy link, and the host must stay up until the client
	// has seen the door close.
	constexpr float AirlockSettleSeconds = 5.0f;
	constexpr float AirlockHoldOpenSeconds = 3.0f;
	constexpr float AirlockDoneSeconds = 10.0f;
}

ASRStationAirlockTest::ASRStationAirlockTest()
{
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.TickInterval = 0.0f;
}

void ASRStationAirlockTest::BeginPlay()
{
	Super::BeginPlay();
	UE_LOG(LogAetherwakeEmpires, Warning,
		TEXT("[StationAirlockHost] airlock co-op door test starting, waiting for the client."));
}

APlayerController* ASRStationAirlockTest::FindLocalController() const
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

ASRMarineCharacter* ASRStationAirlockTest::FindHostMarine() const
{
	APlayerController* PC = FindLocalController();
	return PC ? Cast<ASRMarineCharacter>(PC->GetPawn()) : nullptr;
}

ASRMarineCharacter* ASRStationAirlockTest::FindOtherMarine() const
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

ASRStationGenerator* ASRStationAirlockTest::FindGenerator() const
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

FVector ASRStationAirlockTest::DoorBaseLocation() const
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

bool ASRStationAirlockTest::FindFreeStandPoint(const FVector& Base, float DistanceCm, FVector& OutPoint) const
{
	UWorld* World = GetWorld();
	if (!World)
	{
		return false;
	}
	for (int32 Angle = 0; Angle < 360; Angle += 15)
	{
		const FVector Direction = FRotator(0.0f, static_cast<float>(Angle), 0.0f).Vector();
		const FVector Candidate(Base.X + Direction.X * DistanceCm, Base.Y + Direction.Y * DistanceCm, AirlockStandZ);
		if (!World->OverlapBlockingTestByChannel(Candidate, FQuat::Identity, ECC_Pawn,
			FCollisionShape::MakeCapsule(AirlockPawnRadius, AirlockPawnHalfHeight)))
		{
			OutPoint = Candidate;
			return true;
		}
	}
	return false;
}

void ASRStationAirlockTest::PlaceMarine(ASRMarineCharacter* Marine, const FVector& Point)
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

void ASRStationAirlockTest::ApplyHostNetSettings()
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
		UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[StationAirlockHost] host link packet loss %d percent"), HostLoss);
	}
	int32 HostLag = 0;
	if (FParse::Value(FCommandLine::Get(), TEXT("SRHostLag="), HostLag) && HostLag > 0)
	{
		const FString Reply = PC->ConsoleCommand(FString::Printf(TEXT("Net PktLag=%d"), HostLag));
		PC->ConsoleCommand(FString::Printf(TEXT("Net PktLagVariance=%d"), FMath::Max(1, HostLag / 4)));
		UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[StationAirlockHost] host link latency %d ms: %s"),
			HostLag, *Reply.TrimStartAndEnd());
	}
}

void ASRStationAirlockTest::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	if (bFinished || !HasAuthority())
	{
		return;
	}
	ApplyHostNetSettings();
	TotalTime += DeltaSeconds;
	PhaseTime += DeltaSeconds;
	if (TotalTime > 120.0f)
	{
		Check(false, TEXT("airlock co-op door test completes"), TEXT("timeout after 120 s"));
		Finish();
		return;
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
		const FVector Base = DoorBaseLocation();
		ClientStartLocation = ClientMarine->GetActorLocation();
		Phase = EPhase::Settle;
		PhaseTime = 0.0f;
		UE_LOG(LogAetherwakeEmpires, Warning,
			TEXT("[StationAirlockHost] door base %s; host pawn %.0f cm away, client pawn starts %.0f cm away (%.2f s)."),
			*Base.ToCompactString(), FVector::Dist2D(HostMarine->GetActorLocation(), Base),
			FVector::Dist2D(ClientStartLocation, Base), TotalTime);
		return;
	}
	case EPhase::Settle:
	{
		const FVector Base = DoorBaseLocation();
		if (!bMovedClientClear)
		{
			// The client pawn must start outside the door's open range for the closed check.
			if (FVector::Dist2D(ClientMarine->GetActorLocation(), Base) <= ASRStationGenerator::AirlockDoorOpenDistanceCm + 40.0f)
			{
				FVector Far;
				if (FindFreeStandPoint(Base, AirlockFarDistanceCm, Far))
				{
					PlaceMarine(ClientMarine, Far);
					ClientStartLocation = Far;
					UE_LOG(LogAetherwakeEmpires, Warning,
						TEXT("[StationAirlockHost] client pawn started near the door; moved it %.0f cm away to %s."),
						AirlockFarDistanceCm, *Far.ToCompactString());
				}
			}
			bMovedClientClear = true;
		}
		if (PhaseTime < AirlockSettleSeconds)
		{
			return;
		}
		const float Alpha = Generator->GetAirlockDoorOpenAlpha(0);
		const float HostDist = FVector::Dist2D(HostMarine->GetActorLocation(), Base);
		const float ClientDist = FVector::Dist2D(ClientMarine->GetActorLocation(), Base);
		const bool bClosed = Alpha <= 0.001f && ClientDist > ASRStationGenerator::AirlockDoorOpenDistanceCm;
		Check(bClosed, TEXT("airlock door stays closed while the client Marine is away"),
			FString::Printf(TEXT("open %.2f, host pawn %.0f cm away, client pawn %.0f cm away"), Alpha, HostDist, ClientDist));
		if (!bClosed)
		{
			Finish();
			return;
		}
		FVector Stand;
		if (!FindFreeStandPoint(Base, AirlockStandDistanceCm, Stand))
		{
			Check(false, TEXT("free stand point near the airlock door"),
				FString::Printf(TEXT("no free spot %.0f cm around %s"), AirlockStandDistanceCm, *Base.ToCompactString()));
			Finish();
			return;
		}
		StandPoint = Stand;
		PlaceMarine(ClientMarine, StandPoint);
		Phase = EPhase::WaitOpen;
		PhaseTime = 0.0f;
		UE_LOG(LogAetherwakeEmpires, Warning,
			TEXT("[StationAirlockHost] client Marine placed at %s, %.0f cm from the door; host pawn %.0f cm away (%.2f s)."),
			*StandPoint.ToCompactString(), FVector::Dist2D(StandPoint, Base),
			FVector::Dist2D(HostMarine->GetActorLocation(), Base), TotalTime);
		return;
	}
	case EPhase::WaitOpen:
	{
		const float Alpha = Generator->GetAirlockDoorOpenAlpha(0);
		const float ClientDist = FVector::Dist2D(ClientMarine->GetActorLocation(), DoorBaseLocation());
		const float HostDist = FVector::Dist2D(HostMarine->GetActorLocation(), DoorBaseLocation());
		if (Alpha >= 0.99f)
		{
			// The door must open for the client pawn: the host pawn alone is outside the open range.
			const bool bOk = HostDist > ASRStationGenerator::AirlockDoorOpenDistanceCm;
			Check(bOk, TEXT("host opens the airlock door for the client Marine"),
				FString::Printf(TEXT("open %.2f after %.2f s; client pawn %.0f cm from the door, host pawn %.0f cm from the door"),
					Alpha, PhaseTime, ClientDist, HostDist));
			Phase = EPhase::HoldOpen;
			PhaseTime = 0.0f;
			return;
		}
		if (PhaseTime > 12.0f)
		{
			Check(false, TEXT("host opens the airlock door for the client Marine"),
				FString::Printf(TEXT("timeout: open %.2f after %.1f s; client pawn %.0f cm from the door, host pawn %.0f cm from the door"),
					Alpha, PhaseTime, ClientDist, HostDist));
			Finish();
		}
		return;
	}
	case EPhase::HoldOpen:
		if (PhaseTime < AirlockHoldOpenSeconds)
		{
			return;
		}
	{
		const FVector Base = DoorBaseLocation();
		FVector Away = ClientStartLocation;
		if (FVector::Dist2D(Away, Base) <= ASRStationGenerator::AirlockDoorOpenDistanceCm + 40.0f)
		{
			FindFreeStandPoint(Base, AirlockFarDistanceCm, Away);
		}
		PlaceMarine(ClientMarine, Away);
		Phase = EPhase::WaitClose;
		PhaseTime = 0.0f;
		UE_LOG(LogAetherwakeEmpires, Warning,
			TEXT("[StationAirlockHost] client Marine moved back to %s, %.0f cm from the door (%.2f s)."),
			*Away.ToCompactString(), FVector::Dist2D(Away, Base), TotalTime);
		return;
	}
	case EPhase::WaitClose:
	{
		const float Alpha = Generator->GetAirlockDoorOpenAlpha(0);
		const float ClientDist = FVector::Dist2D(ClientMarine->GetActorLocation(), DoorBaseLocation());
		if (Alpha <= 0.001f)
		{
			Check(true, TEXT("host closes the airlock door when the client Marine leaves"),
				FString::Printf(TEXT("open %.2f after %.2f s; client pawn %.0f cm from the door"), Alpha, PhaseTime, ClientDist));
			Phase = EPhase::Done;
			PhaseTime = 0.0f;
			return;
		}
		if (PhaseTime > 12.0f)
		{
			Check(false, TEXT("host closes the airlock door when the client Marine leaves"),
				FString::Printf(TEXT("timeout: open %.2f after %.1f s; client pawn %.0f cm from the door"), Alpha, PhaseTime, ClientDist));
			Finish();
		}
		return;
	}
	case EPhase::Done:
		if (PhaseTime >= AirlockDoneSeconds)
		{
			Finish();
		}
		return;
	default:
		return;
	}
}

void ASRStationAirlockTest::Check(bool bCondition, const FString& Step, const FString& Detail)
{
	++Checks;
	const FString Line = FString::Printf(TEXT("%s  %-58s %s"), bCondition ? TEXT("PASS") : TEXT("FAIL"), *Step, *Detail);
	Results.Add(Line);
	if (bCondition)
	{
		UE_LOG(LogAetherwakeEmpires, Log, TEXT("[StationAirlockHost] %s"), *Line);
	}
	else
	{
		++Failures;
		UE_LOG(LogAetherwakeEmpires, Error, TEXT("[StationAirlockHost] %s"), *Line);
	}
}

void ASRStationAirlockTest::Finish()
{
	if (bFinished)
	{
		return;
	}
	bFinished = true;
	const FString Summary = FString::Printf(TEXT("RESULT: %s (%d checks, %d failed)"),
		Failures == 0 ? TEXT("PASS") : TEXT("FAIL"), Checks, Failures);
	Results.Add(Summary);
	UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[StationAirlockHost] %s"), *Summary);

	TArray<FString> Lines;
	Lines.Add(SRBuildMarker());
	Lines.Append(Results);
	const FString Path = FPaths::ProjectSavedDir() / TEXT("StationAirlockSyncHostReport.txt");
	FFileHelper::SaveStringToFile(FString::Join(Lines, TEXT("\n")) + TEXT("\n"), *Path);
	UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[StationAirlockHost] report written to %s"), *Path);
	FPlatformMisc::RequestExit(false);
}
