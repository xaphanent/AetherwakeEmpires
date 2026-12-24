#include "Tests/SRStationAirlockObserver.h"

#include "AetherwakeEmpires.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/PlayerController.h"
#include "HAL/PlatformMisc.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Station/SRStationGenerator.h"
#include "Tests/SRNetTestSwitch.h"

namespace
{
	constexpr float ObserverProbeRadius = 34.0f;
	constexpr float ObserverProbeHalfHeight = 88.0f;
	constexpr float ObserverProbeZ = 100.0f;
}

ASRStationAirlockObserver::ASRStationAirlockObserver()
{
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.TickInterval = 0.0f;
}

bool ASRStationAirlockObserver::ProbePawnBlocked(const FVector& Base) const
{
	UWorld* World = GetWorld();
	if (!World)
	{
		return false;
	}
	// A standing pawn capsule at the doorway centre. It can be blocked only by a lowered door:
	// the corridor walls have a gap at the doorway and the kit meshes have no collision.
	return World->OverlapBlockingTestByChannel(Base + FVector(0.0f, 0.0f, ObserverProbeZ), FQuat::Identity, ECC_Pawn,
		FCollisionShape::MakeCapsule(ObserverProbeRadius, ObserverProbeHalfHeight));
}

void ASRStationAirlockObserver::Check(bool bCondition, const FString& Step, const FString& Detail)
{
	++Checks;
	const FString Line = FString::Printf(TEXT("%s  %-58s %s"), bCondition ? TEXT("PASS") : TEXT("FAIL"), *Step, *Detail);
	Results.Add(Line);
	if (bCondition)
	{
		UE_LOG(LogAetherwakeEmpires, Log, TEXT("[StationAirlockObserve] %s"), *Line);
	}
	else
	{
		++Failures;
		UE_LOG(LogAetherwakeEmpires, Error, TEXT("[StationAirlockObserve] %s"), *Line);
	}
}

void ASRStationAirlockObserver::ApplyClientNetSettings()
{
	if (bClientNetApplied)
	{
		return;
	}
	APlayerController* PC = GetWorld() ? GetWorld()->GetFirstPlayerController() : nullptr;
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
		UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[StationAirlockObserve] client latency %d ms: %s"),
			LagMs, *Reply.TrimStartAndEnd());
	}
	int32 LossPct = 0;
	if (FParse::Value(FCommandLine::Get(), TEXT("SRLoss="), LossPct) && LossPct > 0)
	{
		PC->ConsoleCommand(FString::Printf(TEXT("Net PktLoss=%d"), LossPct));
		UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[StationAirlockObserve] client packet loss %d percent"), LossPct);
	}
}

void ASRStationAirlockObserver::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	if (bFinished)
	{
		return;
	}
	ApplyClientNetSettings();
	TotalTime += DeltaSeconds;
	PhaseTime += DeltaSeconds;
	if (TotalTime > 90.0f)
	{
		Check(false, TEXT("airlock co-op client check completes"), TEXT("timeout after 90 s"));
		Finish();
		return;
	}
	if (!Generator)
	{
		for (TActorIterator<ASRStationGenerator> It(GetWorld()); It; ++It)
		{
			Generator = *It;
			break;
		}
	}
	if (!Generator || Generator->GetAirlockDoorCount() < 1)
	{
		return;
	}
	UStaticMeshComponent* Door = Generator->GetAirlockDoors()[0];
	if (!Door)
	{
		return;
	}
	const float Alpha = Generator->GetAirlockDoorOpenAlpha(0);

	switch (Phase)
	{
	case EPhase::WaitDoor:
		if (Alpha > 0.001f)
		{
			return;
		}
		DoorBase = Door->GetComponentLocation();
		Phase = EPhase::WaitOpen;
		PhaseTime = 0.0f;
		Check(true, TEXT("client has the replicated airlock blast door"),
			FString::Printf(TEXT("seed %d, doors %d, open %.2f, base %s (%.2f s)"),
				Generator->GetBuiltSeed(), Generator->GetAirlockDoorCount(), Alpha, *DoorBase.ToCompactString(), TotalTime));
		{
			const bool bBlocked = ProbePawnBlocked(DoorBase);
			Check(bBlocked, TEXT("closed blast door blocks pawns on the client copy"),
				FString::Printf(TEXT("open %.2f, pawn capsule at the doorway blocked=%d, door collision %d"),
					Alpha, bBlocked ? 1 : 0, static_cast<int32>(Door->GetCollisionEnabled())));
		}
		return;
	case EPhase::WaitOpen:
		if (PhaseTime > 45.0f)
		{
			Check(false, TEXT("client door opens from the replicated host state"),
				FString::Printf(TEXT("timeout: open %.2f after %.1f s"), Alpha, PhaseTime));
			Finish();
			return;
		}
		if (Alpha < 0.99f)
		{
			return;
		}
		{
			const float Raised = Door->GetComponentLocation().Z - DoorBase.Z;
			const bool bBlocked = ProbePawnBlocked(DoorBase);
			const bool bNoCollision = Door->GetCollisionEnabled() == ECollisionEnabled::NoCollision;
			// The client checks the first replicated value at or above 0.99, so compare the raise with
			// the replicated open fraction, not with the full 430 cm.
			const float ExpectedRaise = ASRStationGenerator::AirlockDoorSlideCm * Alpha;
			const bool bOk = bNoCollision && !bBlocked && FMath::Abs(Raised - ExpectedRaise) <= 2.0f;
			Check(bOk, TEXT("client door is raised and no longer blocks pawns"),
				FString::Printf(TEXT("open %.2f after %.2f s, raised %.1f cm, door collision %d, pawn capsule at the doorway blocked=%d"),
					Alpha, PhaseTime, Raised, static_cast<int32>(Door->GetCollisionEnabled()), bBlocked ? 1 : 0));
			Phase = EPhase::WaitClose;
			PhaseTime = 0.0f;
		}
		return;
	case EPhase::WaitClose:
		if (PhaseTime > 45.0f)
		{
			Check(false, TEXT("client door closes from the replicated host state"),
				FString::Printf(TEXT("timeout: open %.2f after %.1f s"), Alpha, PhaseTime));
			Finish();
			return;
		}
		if (Alpha > 0.001f)
		{
			return;
		}
		{
			const float Raised = Door->GetComponentLocation().Z - DoorBase.Z;
			const bool bBlocked = ProbePawnBlocked(DoorBase);
			const bool bHasCollision = Door->GetCollisionEnabled() != ECollisionEnabled::NoCollision;
			const bool bOk = FMath::Abs(Raised) <= 3.0f && bBlocked && bHasCollision;
			Check(bOk, TEXT("client door lowers and blocks pawns again"),
				FString::Printf(TEXT("open %.2f after %.2f s, raised %.1f cm, door collision %d, pawn capsule at the doorway blocked=%d"),
					Alpha, PhaseTime, Raised, static_cast<int32>(Door->GetCollisionEnabled()), bBlocked ? 1 : 0));
			Phase = EPhase::Done;
			PhaseTime = 0.0f;
		}
		return;
	case EPhase::Done:
		if (PhaseTime >= 0.5f)
		{
			Finish();
		}
		return;
	default:
		return;
	}
}

void ASRStationAirlockObserver::Finish()
{
	if (bFinished)
	{
		return;
	}
	bFinished = true;
	const FString Summary = FString::Printf(TEXT("RESULT: %s (%d checks, %d failed)"),
		Failures == 0 ? TEXT("PASS") : TEXT("FAIL"), Checks, Failures);
	Results.Add(Summary);
	UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[StationAirlockObserve] %s"), *Summary);

	TArray<FString> Lines;
	Lines.Add(SRBuildMarker());
	Lines.Append(Results);
	const FString Path = FPaths::ProjectSavedDir() / TEXT("StationAirlockSyncClientReport.txt");
	FFileHelper::SaveStringToFile(FString::Join(Lines, TEXT("\n")) + TEXT("\n"), *Path);
	UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[StationAirlockObserve] report written to %s"), *Path);
	FPlatformMisc::RequestExit(false);
}
