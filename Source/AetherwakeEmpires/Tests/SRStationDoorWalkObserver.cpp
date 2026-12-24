#include "Tests/SRStationDoorWalkObserver.h"

#include "AetherwakeEmpires.h"
#include "Algo/Reverse.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "HAL/PlatformMisc.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Player/SRMarineCharacter.h"
#include "Station/SRStationAudioComponent.h"
#include "Station/SRStationGenerator.h"
#include "Station/SRStationLayout.h"
#include "Tests/SRNetTestSwitch.h"
#include "Tests/SRStationDoorWalkTest.h"

namespace
{
	constexpr float WalkPawnRadius = 34.0f;
	constexpr float WalkPawnHalfHeight = 88.0f;
	constexpr float WalkPawnZ = 100.0f;
	/** The client stops this far from the door centre, inside the 380 cm open range. */
	constexpr float WalkStandDistanceCm = 260.0f;
	constexpr float WalkArriveToleranceCm = 40.0f;
	constexpr float WalkToDoorTimeoutS = 45.0f;
	constexpr float WalkAwayTimeoutS = 20.0f;
}

ASRStationDoorWalkObserver::ASRStationDoorWalkObserver()
{
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.TickInterval = 0.0f;
}

APlayerController* ASRStationDoorWalkObserver::FindLocalController() const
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

ASRMarineCharacter* ASRStationDoorWalkObserver::FindLocalMarine() const
{
	APlayerController* PC = FindLocalController();
	return PC ? Cast<ASRMarineCharacter>(PC->GetPawn()) : nullptr;
}

ASRStationGenerator* ASRStationDoorWalkObserver::FindGenerator() const
{
	UWorld* World = GetWorld();
	if (!World)
	{
		return nullptr;
	}
	for (TActorIterator<ASRStationGenerator> It(World); It; ++It)
	{
		return *It;
	}
	return nullptr;
}

ASRStationDoorWalkTest* ASRStationDoorWalkObserver::FindHostTest() const
{
	UWorld* World = GetWorld();
	if (!World)
	{
		return nullptr;
	}
	for (TActorIterator<ASRStationDoorWalkTest> It(World); It; ++It)
	{
		return *It;
	}
	return nullptr;
}

void ASRStationDoorWalkObserver::Check(bool bCondition, const FString& Step, const FString& Detail)
{
	++Checks;
	const FString Line = FString::Printf(TEXT("%s  %-58s %s"), bCondition ? TEXT("PASS") : TEXT("FAIL"), *Step, *Detail);
	Results.Add(Line);
	if (bCondition)
	{
		UE_LOG(LogAetherwakeEmpires, Log, TEXT("[StationDoorWalkObserve] %s"), *Line);
	}
	else
	{
		++Failures;
		UE_LOG(LogAetherwakeEmpires, Error, TEXT("[StationDoorWalkObserve] %s"), *Line);
	}
}

bool ASRStationDoorWalkObserver::IsFreeSegment(const FVector& From, const FVector& To) const
{
	UWorld* World = GetWorld();
	if (!World)
	{
		return false;
	}
	// Route around the station collision only; the other player capsule is not a wall.
	FCollisionQueryParams Params(SCENE_QUERY_STAT(SRStationDoorWalk), false);
	for (TActorIterator<APawn> It(World); It; ++It)
	{
		Params.AddIgnoredActor(*It);
	}
	FHitResult Hit;
	return !World->SweepSingleByChannel(Hit, From, To, FQuat::Identity, ECC_Pawn,
		FCollisionShape::MakeCapsule(WalkPawnRadius, WalkPawnHalfHeight), Params);
}

bool ASRStationDoorWalkObserver::BuildWalkPath(const FVector& TargetPoint)
{
	PathPoints.Reset();
	PathIndex = 0;
	if (!Marine)
	{
		return false;
	}
	const int32 BridgeIndex = Layout.FindRoom(SRStation::ERoomRole::Bridge);
	const int32 MedicalIndex = Layout.FindRoom(SRStation::ERoomRole::Medical);
	if (BridgeIndex == INDEX_NONE || MedicalIndex == INDEX_NONE)
	{
		return false;
	}
	// Walkable cells: the Bridge room and the corridor that joins it to the Medical room.
	const SRStation::FRoom& Bridge = Layout.Rooms[BridgeIndex];
	TSet<FIntPoint> Allowed;
	for (int32 X = Bridge.Cells.Min.X; X <= Bridge.Cells.Max.X; ++X)
	{
		for (int32 Y = Bridge.Cells.Min.Y; Y <= Bridge.Cells.Max.Y; ++Y)
		{
			Allowed.Add(FIntPoint(X, Y));
		}
	}
	for (const SRStation::FCorridor& Corridor : Layout.Corridors)
	{
		const bool bJoins = (Corridor.RoomA == BridgeIndex && (Corridor.RoomB == MedicalIndex || Corridor.RoomC == MedicalIndex))
			|| (Corridor.RoomB == BridgeIndex && (Corridor.RoomA == MedicalIndex || Corridor.RoomC == MedicalIndex))
			|| (Corridor.RoomC == BridgeIndex && (Corridor.RoomA == MedicalIndex || Corridor.RoomB == MedicalIndex));
		if (!bJoins)
		{
			continue;
		}
		if (Corridor.CellList.Num() > 0)
		{
			for (const FIntPoint& Cell : Corridor.CellList)
			{
				Allowed.Add(Cell);
			}
		}
		else
		{
			for (int32 X = Corridor.Cells.Min.X; X <= Corridor.Cells.Max.X; ++X)
			{
				for (int32 Y = Corridor.Cells.Min.Y; Y <= Corridor.Cells.Max.Y; ++Y)
				{
					Allowed.Add(FIntPoint(X, Y));
				}
			}
		}
	}
	auto CentreOf = [](const FIntPoint& Cell)
	{
		return FVector(SRStation::CellToWorld(Cell.X) + SRStation::CellCm * 0.5f,
			SRStation::CellToWorld(Cell.Y) + SRStation::CellCm * 0.5f, WalkPawnZ);
	};
	auto NearestCell = [&Allowed, &CentreOf](const FVector& Point)
	{
		FIntPoint Best = FIntPoint(0, 0);
		float BestDistSq = TNumericLimits<float>::Max();
		for (const FIntPoint& Cell : Allowed)
		{
			const float DistSq = FVector::DistSquared2D(CentreOf(Cell), Point);
			if (DistSq < BestDistSq)
			{
				BestDistSq = DistSq;
				Best = Cell;
			}
		}
		return Best;
	};
	const FIntPoint StartCell = NearestCell(Marine->GetActorLocation());
	const FIntPoint TargetCell = NearestCell(TargetPoint);
	TMap<FIntPoint, FIntPoint> Came;
	TArray<FIntPoint> Queue;
	Queue.Add(StartCell);
	Came.Add(StartCell, StartCell);
	const FIntPoint Deltas[4] = { FIntPoint(1, 0), FIntPoint(-1, 0), FIntPoint(0, 1), FIntPoint(0, -1) };
	bool bFound = StartCell == TargetCell;
	for (int32 Head = 0; Head < Queue.Num() && !bFound; ++Head)
	{
		const FIntPoint Cell = Queue[Head];
		for (const FIntPoint& Delta : Deltas)
		{
			const FIntPoint Next = Cell + Delta;
			if (!Allowed.Contains(Next) || Came.Contains(Next))
			{
				continue;
			}
			// A cell edge is open only when a pawn capsule can sweep between the two centres.
			if (!IsFreeSegment(CentreOf(Cell), CentreOf(Next)))
			{
				continue;
			}
			Came.Add(Next, Cell);
			if (Next == TargetCell)
			{
				bFound = true;
				break;
			}
			Queue.Add(Next);
		}
	}
	if (!bFound)
	{
		return false;
	}
	TArray<FIntPoint> Cells;
	for (FIntPoint Cell = TargetCell; ; Cell = Came[Cell])
	{
		Cells.Add(Cell);
		if (Cell == StartCell)
		{
			break;
		}
	}
	Algo::Reverse(Cells);
	for (int32 Index = 1; Index < Cells.Num(); ++Index)
	{
		PathPoints.Add(CentreOf(Cells[Index]));
	}
	// Last short step from the last cell centre to the stand point in front of the door.
	const FVector From = PathPoints.Num() > 0 ? PathPoints.Last() : Marine->GetActorLocation();
	if (IsFreeSegment(From, TargetPoint))
	{
		PathPoints.Add(TargetPoint);
	}
	return PathPoints.Num() > 0;
}

void ASRStationDoorWalkObserver::SteerAlongPath(float& WalkedCm)
{
	if (!Marine || !PathPoints.IsValidIndex(PathIndex))
	{
		return;
	}
	const FVector Now = Marine->GetActorLocation();
	WalkedCm += FVector::Dist2D(Now, LastPosition);
	LastPosition = Now;
	FVector ToTarget = PathPoints[PathIndex] - Now;
	ToTarget.Z = 0.0f;
	if (ToTarget.Size() < WalkArriveToleranceCm)
	{
		++PathIndex;
		return;
	}
	ToTarget.Normalize();
	Marine->AddMovementInput(ToTarget, 1.0f);
}

void ASRStationDoorWalkObserver::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	if (bFinished)
	{
		return;
	}
	TotalTime += DeltaSeconds;
	PhaseTime += DeltaSeconds;
	if (TotalTime > 180.0f)
	{
		Check(false, TEXT("co-op airlock door walk client check completes"), TEXT("timeout after 180 s"));
		Finish();
		return;
	}
	if (!Marine)
	{
		Marine = FindLocalMarine();
	}
	if (!Generator)
	{
		Generator = FindGenerator();
	}
	if (!HostTest)
	{
		HostTest = FindHostTest();
	}
	if (!Marine || !Generator)
	{
		return;
	}

	if (Phase == EPhase::WaitReady)
	{
		// Wait for the client copy of the station to arrive and the closed door to be in place.
		if (Generator->GetBuiltSeed() != 100 || Generator->GetAirlockDoorCount() < 1 || Generator->GetBuiltParts().Num() == 0)
		{
			return;
		}
		const float Alpha = Generator->GetAirlockDoorOpenAlpha(0);
		if (Alpha > 0.001f)
		{
			return;
		}
		Layout = SRStation::GenerateLayout(Generator->GetBuiltSeed());
		const int32 BridgeIndex = Layout.FindRoom(SRStation::ERoomRole::Bridge);
		const int32 MedicalIndex = Layout.FindRoom(SRStation::ERoomRole::Medical);
		int32 CorridorIndex = INDEX_NONE;
		for (int32 Index = 0; Index < Layout.Corridors.Num(); ++Index)
		{
			const SRStation::FCorridor& Corridor = Layout.Corridors[Index];
			const bool bJoinsBridgeAndMedical =
				(Corridor.RoomA == BridgeIndex && Corridor.RoomB == MedicalIndex)
				|| (Corridor.RoomA == MedicalIndex && Corridor.RoomB == BridgeIndex);
			if (bJoinsBridgeAndMedical)
			{
				CorridorIndex = Index;
				break;
			}
		}
		const UStaticMeshComponent* Door = Generator->GetAirlockDoors()[0];
		if (BridgeIndex == INDEX_NONE || MedicalIndex == INDEX_NONE || CorridorIndex == INDEX_NONE || !Door
			|| Layout.Corridors[CorridorIndex].AirlockCells.Num() == 0)
		{
			return;
		}
		const FVector CellMin = SRStation::WorldMin(SRStation::CellRect(Layout.Corridors[CorridorIndex].AirlockCells[0]));
		const FVector CellMax = SRStation::WorldMax(SRStation::CellRect(Layout.Corridors[CorridorIndex].AirlockCells[0]));
		DoorCentre = FVector((CellMin.X + CellMax.X) * 0.5f, (CellMin.Y + CellMax.Y) * 0.5f, 0.0f);
		DoorClosedZ = Door->GetComponentLocation().Z;
		const FVector BridgeMin = SRStation::WorldMin(Layout.Rooms[BridgeIndex].Cells);
		const FVector BridgeMax = SRStation::WorldMax(Layout.Rooms[BridgeIndex].Cells);
		BridgeSign = ((BridgeMin.X + BridgeMax.X) * 0.5f) >= DoorCentre.X ? 1.0f : -1.0f;
		StandPoint = FVector(DoorCentre.X + BridgeSign * WalkStandDistanceCm, DoorCentre.Y, WalkPawnZ);
		if (USRStationAudioComponent* Audio = Generator->GetStationAudio())
		{
			OpenCuesAtStart = Audio->GetAirlockDoorOpenCount();
			CloseCuesAtStart = Audio->GetAirlockDoorCloseCount();
		}
		const FVector StartLoc = Marine->GetActorLocation();
		const float StartDist = FVector::Dist2D(StartLoc, DoorCentre);
		const bool bInBridge = StartLoc.X >= BridgeMin.X && StartLoc.X <= BridgeMax.X
			&& StartLoc.Y >= BridgeMin.Y && StartLoc.Y <= BridgeMax.Y;
		Check(bInBridge && StartDist > ASRStationGenerator::AirlockDoorOpenDistanceCm,
			TEXT("client Marine starts in the Bridge with the blast door closed"),
			FString::Printf(TEXT("seed %d, doors %d, client copy open %.2f, door centre %s, client pawn %s, %.0f cm away, in Bridge %s, audio cues open %d close %d"),
				Generator->GetBuiltSeed(), Generator->GetAirlockDoorCount(), Alpha, *DoorCentre.ToCompactString(),
				*StartLoc.ToCompactString(), StartDist, bInBridge ? TEXT("yes") : TEXT("no"), OpenCuesAtStart, CloseCuesAtStart));
		if (!bInBridge || StartDist <= ASRStationGenerator::AirlockDoorOpenDistanceCm)
		{
			Finish();
			return;
		}
		if (!BuildWalkPath(StandPoint))
		{
			Check(false, TEXT("client has a walk route from the Bridge to the blast door"),
				FString::Printf(TEXT("no free grid route from %s to %s"), *StartLoc.ToCompactString(), *StandPoint.ToCompactString()));
			Finish();
			return;
		}
		DoorWaypointCount = PathPoints.Num();
		// Walk back to the corridor cell centre next to the stand point: 500 cm from the door.
		AwayPoint = PathPoints.Num() >= 2 ? PathPoints[PathPoints.Num() - 2]
			: FVector(DoorCentre.X + BridgeSign * 800.0f, DoorCentre.Y, WalkPawnZ);
		WalkedToDoorCm = 0.0f;
		LastPosition = StartLoc;
		UE_LOG(LogAetherwakeEmpires, Warning,
			TEXT("[StationDoorWalkObserve] walk route: %d waypoints from %s to the stand point %s (door centre %s, seed %d, open %.2f)."),
			DoorWaypointCount, *StartLoc.ToCompactString(), *StandPoint.ToCompactString(), *DoorCentre.ToCompactString(),
			Generator->GetBuiltSeed(), Alpha);
		Phase = EPhase::WalkToDoor;
		PhaseTime = 0.0f;
		return;
	}

	if (Phase == EPhase::WalkToDoor)
	{
		if (!PathPoints.IsValidIndex(PathIndex))
		{
			const FVector Loc = Marine->GetActorLocation();
			const float Dist = FVector::Dist2D(Loc, DoorCentre);
			const bool bOk = Dist <= ASRStationGenerator::AirlockDoorOpenDistanceCm && WalkedToDoorCm >= 1000.0f;
			if (UCharacterMovementComponent* Movement = Marine->GetCharacterMovement())
			{
				Movement->StopMovementImmediately();
			}
			Check(bOk, TEXT("client Marine walks up to the airlock blast door"),
				FString::Printf(TEXT("arrived %.0f cm from the door centre after %.1f s, walked %.0f cm over %d waypoints, location %s"),
					Dist, PhaseTime, WalkedToDoorCm, DoorWaypointCount, *Loc.ToCompactString()));
			Phase = EPhase::WaitOpen;
			PhaseTime = 0.0f;
			return;
		}
		if (PhaseTime > WalkToDoorTimeoutS)
		{
			Check(false, TEXT("client Marine walks up to the airlock blast door"),
				FString::Printf(TEXT("timeout: at %s, %.0f cm from the door centre, walked %.0f cm, waypoint %d of %d"),
					*Marine->GetActorLocation().ToCompactString(), FVector::Dist2D(Marine->GetActorLocation(), DoorCentre),
					WalkedToDoorCm, PathIndex, PathPoints.Num()));
			Finish();
			return;
		}
		SteerAlongPath(WalkedToDoorCm);
		return;
	}

	if (Phase == EPhase::WaitOpen)
	{
		const float Alpha = Generator->GetAirlockDoorOpenAlpha(0);
		if (Alpha >= 0.99f)
		{
			const UStaticMeshComponent* Door = Generator->GetAirlockDoors()[0];
			const float Raised = Door ? Door->GetComponentLocation().Z - DoorClosedZ : 0.0f;
			const float ExpectedRaise = ASRStationGenerator::AirlockDoorSlideCm * Alpha;
			const float Dist = FVector::Dist2D(Marine->GetActorLocation(), DoorCentre);
			const bool bOk = Door && FMath::Abs(Raised - ExpectedRaise) <= 2.0f
				&& Dist <= ASRStationGenerator::AirlockDoorOpenDistanceCm;
			Check(bOk, TEXT("client copy opens the blast door and raises the slab"),
				FString::Printf(TEXT("client copy open %.2f after %.2f s, slab raised %.1f cm (expected %.1f cm), door collision %d, client pawn %.0f cm from the door"),
					Alpha, PhaseTime, Raised, ExpectedRaise, Door ? static_cast<int32>(Door->GetCollisionEnabled()) : -1, Dist));
			Phase = EPhase::WaitOpenCue;
			PhaseTime = 0.0f;
			return;
		}
		if (PhaseTime > 15.0f)
		{
			Check(false, TEXT("client copy opens the blast door and raises the slab"),
				FString::Printf(TEXT("timeout: client copy open %.2f after %.1f s, client pawn %s"),
					Alpha, PhaseTime, *Marine->GetActorLocation().ToCompactString()));
			Finish();
			return;
		}
		return;
	}

	if (Phase == EPhase::WaitOpenCue)
	{
		USRStationAudioComponent* Audio = Generator->GetStationAudio();
		const int32 OpenCues = Audio ? Audio->GetAirlockDoorOpenCount() : -1;
		const bool bCueSeen = Audio && OpenCues > OpenCuesAtStart;
		const bool bHostSeen = HostTest && HostTest->GetHostStage() >= 1;
		if ((bCueSeen && bHostSeen) || PhaseTime > 5.0f)
		{
			const FString Last = Audio ? Audio->GetLastEventName() : TEXT("none");
			const int32 Samples = Audio ? Audio->GetLastGeneratedSampleCount() : 0;
			const int32 CloseCues = Audio ? Audio->GetAirlockDoorCloseCount() : -1;
			const bool bOk = Audio && OpenCues == OpenCuesAtStart + 1 && Last == TEXT("AirlockDoorOpen") && Samples > 0;
			Check(bOk, TEXT("client plays the airlock open cue"),
				FString::Printf(TEXT("open cues %d to %d, close cues %d, last event '%s', waveform samples %d, cue seen %.2f s after the door opened"),
					OpenCuesAtStart, OpenCues, CloseCues, *Last, Samples, PhaseTime));
			const float ClientAlpha = Generator->GetAirlockDoorOpenAlpha(0);
			const int32 HostOpen = HostTest ? HostTest->GetHostOpenCues() : -1;
			const int32 HostClose = HostTest ? HostTest->GetHostCloseCues() : -1;
			const FString HostLast = HostTest ? HostTest->GetHostLastCue() : FString(TEXT("none"));
			const float HostAlpha = HostTest ? HostTest->GetHostDoorAlpha() : -1.0f;
			const int32 HostStage = HostTest ? HostTest->GetHostStage() : -1;
			const bool bMatch = HostTest && HostStage >= 1 && HostAlpha >= 0.99f && ClientAlpha >= 0.99f
				&& HostOpen == OpenCues && HostClose == CloseCues && HostLast == Last && Last == TEXT("AirlockDoorOpen");
			Check(bMatch, TEXT("client door and open cue match the host"),
				FString::Printf(TEXT("client open %.2f, host open %.2f; client cues open %d close %d, host cues open %d close %d; client last '%s', host last '%s', host stage %d"),
					ClientAlpha, HostAlpha, OpenCues, CloseCues, HostOpen, HostClose, *Last, *HostLast, HostStage));
			PathPoints.Reset();
			PathPoints.Add(AwayPoint);
			PathIndex = 0;
			WalkedAwayCm = 0.0f;
			LastPosition = Marine->GetActorLocation();
			Phase = EPhase::WalkAway;
			PhaseTime = 0.0f;
		}
		return;
	}

	if (Phase == EPhase::WalkAway)
	{
		if (!PathPoints.IsValidIndex(PathIndex))
		{
			const FVector Loc = Marine->GetActorLocation();
			const float Dist = FVector::Dist2D(Loc, DoorCentre);
			const bool bOk = Dist > ASRStationGenerator::AirlockDoorOpenDistanceCm + 20.0f && WalkedAwayCm >= 100.0f;
			if (UCharacterMovementComponent* Movement = Marine->GetCharacterMovement())
			{
				Movement->StopMovementImmediately();
			}
			Check(bOk, TEXT("client Marine walks away from the blast door"),
				FString::Printf(TEXT("arrived %.0f cm from the door centre after %.1f s, walked %.0f cm, location %s"),
					Dist, PhaseTime, WalkedAwayCm, *Loc.ToCompactString()));
			Phase = EPhase::WaitClose;
			PhaseTime = 0.0f;
			return;
		}
		if (PhaseTime > WalkAwayTimeoutS)
		{
			Check(false, TEXT("client Marine walks away from the blast door"),
				FString::Printf(TEXT("timeout: at %s, %.0f cm from the door centre, walked %.0f cm"),
					*Marine->GetActorLocation().ToCompactString(), FVector::Dist2D(Marine->GetActorLocation(), DoorCentre), WalkedAwayCm));
			Finish();
			return;
		}
		SteerAlongPath(WalkedAwayCm);
		return;
	}

	if (Phase == EPhase::WaitClose)
	{
		const float Alpha = Generator->GetAirlockDoorOpenAlpha(0);
		if (Alpha <= 0.001f)
		{
			const UStaticMeshComponent* Door = Generator->GetAirlockDoors()[0];
			const float Raised = Door ? Door->GetComponentLocation().Z - DoorClosedZ : 0.0f;
			const float Dist = FVector::Dist2D(Marine->GetActorLocation(), DoorCentre);
			const bool bOk = Door && FMath::Abs(Raised) <= 3.0f && Dist > ASRStationGenerator::AirlockDoorOpenDistanceCm;
			Check(bOk, TEXT("client copy closes the blast door when the Marine leaves"),
				FString::Printf(TEXT("client copy open %.2f after %.2f s, slab raised %.1f cm, door collision %d, client pawn %.0f cm from the door"),
					Alpha, PhaseTime, Raised, Door ? static_cast<int32>(Door->GetCollisionEnabled()) : -1, Dist));
			Phase = EPhase::WaitCloseCue;
			PhaseTime = 0.0f;
			return;
		}
		if (PhaseTime > 15.0f)
		{
			Check(false, TEXT("client copy closes the blast door when the Marine leaves"),
				FString::Printf(TEXT("timeout: client copy open %.2f after %.1f s, client pawn %s"),
					Alpha, PhaseTime, *Marine->GetActorLocation().ToCompactString()));
			Finish();
			return;
		}
		return;
	}

	if (Phase == EPhase::WaitCloseCue)
	{
		USRStationAudioComponent* Audio = Generator->GetStationAudio();
		const int32 CloseCues = Audio ? Audio->GetAirlockDoorCloseCount() : -1;
		const bool bCueSeen = Audio && CloseCues > CloseCuesAtStart;
		const bool bHostSeen = HostTest && HostTest->GetHostStage() >= 2;
		if ((bCueSeen && bHostSeen) || PhaseTime > 5.0f)
		{
			const FString Last = Audio ? Audio->GetLastEventName() : TEXT("none");
			const int32 Samples = Audio ? Audio->GetLastGeneratedSampleCount() : 0;
			const int32 OpenCues = Audio ? Audio->GetAirlockDoorOpenCount() : -1;
			const bool bOk = Audio && CloseCues == CloseCuesAtStart + 1 && Last == TEXT("AirlockDoorClose") && Samples > 0;
			Check(bOk, TEXT("client plays the airlock close cue"),
				FString::Printf(TEXT("close cues %d to %d, open cues %d, last event '%s', waveform samples %d, cue seen %.2f s after the door closed"),
					CloseCuesAtStart, CloseCues, OpenCues, *Last, Samples, PhaseTime));
			const float ClientAlpha = Generator->GetAirlockDoorOpenAlpha(0);
			const int32 HostOpen = HostTest ? HostTest->GetHostOpenCues() : -1;
			const int32 HostClose = HostTest ? HostTest->GetHostCloseCues() : -1;
			const FString HostLast = HostTest ? HostTest->GetHostLastCue() : FString(TEXT("none"));
			const float HostAlpha = HostTest ? HostTest->GetHostDoorAlpha() : -1.0f;
			const int32 HostStage = HostTest ? HostTest->GetHostStage() : -1;
			const bool bMatch = HostTest && HostStage >= 2 && HostAlpha <= 0.001f && ClientAlpha <= 0.001f
				&& HostOpen == OpenCues && HostClose == CloseCues && HostLast == Last && Last == TEXT("AirlockDoorClose");
			Check(bMatch, TEXT("client door and close cue match the host"),
				FString::Printf(TEXT("client open %.2f, host open %.2f; client cues open %d close %d, host cues open %d close %d; client last '%s', host last '%s', host stage %d"),
					ClientAlpha, HostAlpha, OpenCues, CloseCues, HostOpen, HostClose, *Last, *HostLast, HostStage));
			Phase = EPhase::Done;
			PhaseTime = 0.0f;
		}
		return;
	}

	if (Phase == EPhase::Done && PhaseTime >= 0.5f)
	{
		Finish();
	}
}

void ASRStationDoorWalkObserver::Finish()
{
	if (bFinished)
	{
		return;
	}
	bFinished = true;
	const FString Summary = FString::Printf(TEXT("RESULT: %s (%d checks, %d failed)"),
		Failures == 0 ? TEXT("PASS") : TEXT("FAIL"), Checks, Failures);
	Results.Add(Summary);
	UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[StationDoorWalkObserve] %s"), *Summary);

	TArray<FString> Lines;
	Lines.Add(SRBuildMarker());
	Lines.Append(Results);
	const FString Path = FPaths::ProjectSavedDir() / TEXT("StationDoorWalkClientReport.txt");
	FFileHelper::SaveStringToFile(FString::Join(Lines, TEXT("\n")) + TEXT("\n"), *Path);
	UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[StationDoorWalkObserve] report written to %s"), *Path);
	FPlatformMisc::RequestExit(false);
}
