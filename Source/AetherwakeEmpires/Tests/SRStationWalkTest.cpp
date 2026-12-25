#include "Tests/SRStationWalkTest.h"

#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerStart.h"
#include "HAL/PlatformMisc.h"
#include "InputCoreTypes.h"
#include "Kismet/GameplayStatics.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "NavigationData.h"
#include "NavigationPath.h"
#include "NavigationSystem.h"
#include "Player/SRMarineCharacter.h"
#include "AetherwakeEmpires.h"
#include "SRTunables.h"
#include "Station/SRStationGenerator.h"
#include "Station/SRStationLayout.h"
#include "Tests/SRTestInput.h"
#include "Tests/SRTestWeapons.h"
#include "Weapons/SRProjectile.h"
#include "Weapons/SRProjectileWeapon.h"
#include "Weapons/SRWeaponBase.h"

ASRStationWalkTest::ASRStationWalkTest()
{
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.TickInterval = 0.0f;
}

void ASRStationWalkTest::BeginPlay()
{
	Super::BeginPlay();

	Marine = Cast<ASRMarineCharacter>(UGameplayStatics::GetPlayerCharacter(this, 0));
	if (Marine)
	{
		StartLocation = Marine->GetActorLocation();
	}
}

void ASRStationWalkTest::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);

	if (bFinished)
	{
		return;
	}
	if (StartTime < 0.0f)
	{
		StartTime = GetWorld()->GetTimeSeconds();
		return;
	}
	if (!bSetupDone)
	{
		if (GetWorld()->GetTimeSeconds() - StartTime < 0.5f)
		{
			return;
		}
		Setup();
		if (bSetupFailed)
		{
			RunChecksAndFinish();
			return;
		}
		return;
	}

	if (!Marine)
	{
		RunChecksAndFinish();
		return;
	}

	const FVector Now = Marine->GetActorLocation();
	LastZ = Now.Z;
	LowestZ = FMath::Min(LowestZ, Now.Z);
	if (bWalking && !IsInsideStation(Now))
	{
		++OutsideSamples;
		bLeftStation = true;
		LastOutsideZ = Now.Z;
	}
	if (bSawCorridor == false)
	{
		for (int32 Index = 0; Index < Layout.Corridors.Num(); ++Index)
		{
			const SRStation::FCorridor& Corridor = Layout.Corridors[Index];
			const bool bJoinsBridgeAndHangar = SRStation::CorridorJoinsRoom(Corridor, BridgeIndex)
				&& SRStation::CorridorJoinsRoom(Corridor, HangarIndex);
			if (bJoinsBridgeAndHangar && IsInCorridor(Corridor, Now))
			{
				bSawCorridor = true;
				break;
			}
		}
	}

	if (CorridorPhase != ECorridorPhase::None)
	{
		TickCorridor(DeltaSeconds);
		return;
	}
	if (DoorBlockPhase != EDoorBlockPhase::None)
	{
		TickDoorBlock(DeltaSeconds);
		return;
	}

	if (bWalking && !bArrived)
	{
		WalkedCm += FVector::Dist2D(Now, LastPosition);
		LastPosition = Now;

		if (PathPoints.IsValidIndex(PathIndex))
		{
			const FVector Target = PathPoints[PathIndex];
			const float Distance = FVector::Dist2D(Now, Target);
			if (Distance < 75.0f)
			{
				++PathIndex;
				if (PathIndex >= PathPoints.Num())
				{
					bArrived = true;
					ArrivalTime = GetWorld()->GetTimeSeconds();
					ArrivalLocation = Now;
				}
			}
			else
			{
				FVector Direction = Target - Now;
				Direction.Z = 0.0f;
				Direction.Normalize();
				Marine->AddMovementInput(Direction, 1.0f);
			}
		}
		else
		{
			bArrived = true;
			ArrivalTime = GetWorld()->GetTimeSeconds();
			ArrivalLocation = Now;
		}
	}

	if (bArrived && GetWorld()->GetTimeSeconds() - ArrivalTime >= 0.4f)
	{
		BeginDoorBlockTest();
		return;
	}
	if (bWalking && GetWorld()->GetTimeSeconds() - WalkStartTime > 45.0f)
	{
		RunChecksAndFinish();
	}
}

void ASRStationWalkTest::Setup()
{
	bSetupDone = true;

	for (TActorIterator<ASRStationGenerator> It(GetWorld()); It; ++It)
	{
		Generator = *It;
		break;
	}
	if (!Generator)
	{
		bSetupFailed = true;
		Check(false, TEXT("station map holds a generated station"), TEXT("no station generator actor in the map"));
		return;
	}
	if (Generator->GetBuiltParts().Num() == 0)
	{
		bSetupFailed = true;
		Check(false, TEXT("station map holds a generated station"), TEXT("generator has no built parts"));
		return;
	}

	const int32 Seed = Generator->GetBuiltSeed();
	Layout = SRStation::GenerateLayout(Seed);
	BridgeIndex = Layout.FindRoom(SRStation::ERoomRole::Bridge);
	HangarIndex = Layout.FindRoom(SRStation::ERoomRole::Hangar);
	MedicalIndex = Layout.FindRoom(SRStation::ERoomRole::Medical);
	if (BridgeIndex != INDEX_NONE && MedicalIndex != INDEX_NONE)
	{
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
	}
	if (BridgeIndex == INDEX_NONE || HangarIndex == INDEX_NONE || MedicalIndex == INDEX_NONE
		|| CorridorIndex == INDEX_NONE)
	{
		bSetupFailed = true;
		Check(false, TEXT("station map holds the required rooms and corridor"), TEXT("missing required room or Bridge-Medical corridor"));
		return;
	}
	CorridorAirlockDoorCount = Generator->GetAirlockDoorCount();
	Check(Generator->GetBuiltParts().Num() > 0, TEXT("station map holds a generated station"),
		FString::Printf(TEXT("seed %d, %d rooms, %d corridors, %d parts"),
			Seed, Layout.Rooms.Num(), Layout.Corridors.Num(), Generator->GetBuiltParts().Num()));

	// Every room and corridor must contain at least one registered point light in the layout space.
	const FTransform ToLayout = Generator->GetActorTransform().Inverse();
	TArray<FVector> LightsInLayout;
	for (const FVector& WorldLight : Generator->GetLightWorldLocations())
	{
		LightsInLayout.Add(ToLayout.TransformPosition(WorldLight));
	}
	auto HasLightInRect = [&LightsInLayout](const SRStation::FGridRect& Cells)
	{
		const FVector Min = SRStation::WorldMin(Cells);
		const FVector Max = SRStation::WorldMax(Cells);
		for (const FVector& Light : LightsInLayout)
		{
			if (Light.X >= Min.X && Light.X <= Max.X && Light.Y >= Min.Y && Light.Y <= Max.Y
				&& Light.Z >= 0.0f && Light.Z <= SRStation::RoomHeightCm)
			{
				return true;
			}
		}
		return false;
	};
	int32 LitRooms = 0;
	for (const SRStation::FRoom& Room : Layout.Rooms)
	{
		LitRooms += HasLightInRect(Room.Cells) ? 1 : 0;
	}
	int32 LitCorridors = 0;
	for (const SRStation::FCorridor& Corridor : Layout.Corridors)
	{
		LitCorridors += HasLightInRect(Corridor.Cells) ? 1 : 0;
	}
	const bool bEveryAreaHasLight = Layout.Rooms.Num() > 0 && Layout.Corridors.Num() > 0
		&& LitRooms == Layout.Rooms.Num() && LitCorridors == Layout.Corridors.Num();
	Check(bEveryAreaHasLight, TEXT("generator creates a light in every room and corridor"),
		FString::Printf(TEXT("%d lights, %d/%d rooms lit, %d/%d corridors lit"),
			LightsInLayout.Num(), LitRooms, Layout.Rooms.Num(), LitCorridors, Layout.Corridors.Num()));

	const FVector BridgeMin = SRStation::WorldMin(Layout.Rooms[BridgeIndex].Cells);
	const FVector BridgeMax = SRStation::WorldMax(Layout.Rooms[BridgeIndex].Cells);
	BridgeCenter = FVector((BridgeMin.X + BridgeMax.X) * 0.5f, (BridgeMin.Y + BridgeMax.Y) * 0.5f, 0.0f);
	const FVector HangarMin = SRStation::WorldMin(Layout.Rooms[HangarIndex].Cells);
	const FVector HangarMax = SRStation::WorldMax(Layout.Rooms[HangarIndex].Cells);
	HangarCenter = FVector((HangarMin.X + HangarMax.X) * 0.5f, (HangarMin.Y + HangarMax.Y) * 0.5f, 0.0f);

	const SRStation::FCorridor& Corridor = Layout.Corridors[CorridorIndex];
	CorridorMin = SRStation::WorldMin(Corridor.Cells);
	CorridorMax = SRStation::WorldMax(Corridor.Cells);
	CorridorCenterY = (CorridorMin.Y + CorridorMax.Y) * 0.5f;
	CorridorLengthCm = CorridorMax.X - CorridorMin.X;
	const bool bCorridorAlongX = (CorridorMax.X - CorridorMin.X) >= (CorridorMax.Y - CorridorMin.Y);
	if (bCorridorAlongX && Layout.Rooms[MedicalIndex].Cells.Max.X < Corridor.Cells.Min.X)
	{
		CorridorStart = FVector(CorridorMin.X - 150.0f, CorridorCenterY, 100.0f);
		CorridorEnd = FVector(CorridorMax.X + 150.0f, CorridorCenterY, 100.0f);
		CorridorAxis = FVector(1.0f, 0.0f, 0.0f);
	}
	else if (bCorridorAlongX && Layout.Rooms[MedicalIndex].Cells.Min.X > Corridor.Cells.Max.X)
	{
		CorridorStart = FVector(CorridorMax.X + 150.0f, CorridorCenterY, 100.0f);
		CorridorEnd = FVector(CorridorMin.X - 150.0f, CorridorCenterY, 100.0f);
		CorridorAxis = FVector(-1.0f, 0.0f, 0.0f);
	}
	bCorridorEndpointsValid = bCorridorAlongX && IsInRoom(Layout.Rooms[MedicalIndex], CorridorStart)
		&& IsInRoom(Layout.Rooms[BridgeIndex], CorridorEnd);
	if (Corridor.AirlockCells.Num() > 0)
	{
		const FVector DoorMin = SRStation::WorldMin(SRStation::CellRect(Corridor.AirlockCells[0]));
		const FVector DoorMax = SRStation::WorldMax(SRStation::CellRect(Corridor.AirlockCells[0]));
		BlastDoorCenter = FVector((DoorMin.X + DoorMax.X) * 0.5f, (DoorMin.Y + DoorMax.Y) * 0.5f, 0.0f);
		BlastDoorBridgeSign = CorridorEnd.X >= BlastDoorCenter.X ? 1.0f : -1.0f;
		bHasBlastDoorCell = true;
	}
	if (!bCorridorEndpointsValid)
	{
		bSetupFailed = true;
		Check(false, TEXT("Bridge-Medical corridor has a door at both ends"),
			FString::Printf(TEXT("corridor X %.0f to %.0f, start %s, end %s"),
				CorridorMin.X, CorridorMax.X, *CorridorStart.ToCompactString(), *CorridorEnd.ToCompactString()));
		return;
	}

	for (TActorIterator<APlayerStart> It(GetWorld()); It; ++It)
	{
		PlayerStartLocation = It->GetActorLocation();
		PlayerStartRotation = It->GetActorRotation();
		break;
	}
	Marine = Cast<ASRMarineCharacter>(UGameplayStatics::GetPlayerCharacter(this, 0));
	if (Marine && StartLocation.IsNearlyZero())
	{
		StartLocation = Marine->GetActorLocation();
	}
	bStartInBridge = IsInRoom(Layout.Rooms[BridgeIndex], PlayerStartLocation)
		&& (!Marine || IsInRoom(Layout.Rooms[BridgeIndex], StartLocation));
	Check(bStartInBridge, TEXT("start point is in the Bridge"),
		FString::Printf(TEXT("PlayerStart %s, Marine %s, Bridge %s to %s"),
			*PlayerStartLocation.ToCompactString(),
			Marine ? *StartLocation.ToCompactString() : TEXT("missing"),
			*BridgeMin.ToCompactString(), *BridgeMax.ToCompactString()));
	if (!Marine)
	{
		bSetupFailed = true;
		Check(false, TEXT("Marine exists in the station map"), TEXT("no player character"));
		return;
	}
	Check(IsInRoom(Layout.Rooms[BridgeIndex], Marine->GetActorLocation()),
		TEXT("Marine starts on the Bridge floor"),
		FString::Printf(TEXT("at %s, Z %.0f"), *Marine->GetActorLocation().ToCompactString(), Marine->GetActorLocation().Z));

	// Spawn camera guard: the Marine must spawn on L_Station with a level control rotation and
	// the third-person camera at arm's length on the boom behind the Marine. A PlayerStart
	// that stored its yaw in the pitch slot used to tilt the control rotation at spawn and
	// point the camera boom straight down.
	{
		const USRTunables& Settings = USRTunables::Get();
		const FString MapName = UWorld::RemovePIEPrefix(GetWorld()->GetMapName());
		APlayerController* PC = Cast<APlayerController>(Marine->GetController());
		const FRotator Control = PC ? PC->GetControlRotation() : FRotator::ZeroRotator;
		const FRotator ActorRotation = Marine->GetActorRotation();
		const FRotator CameraRotation = Marine->GetCameraRotation();
		const FVector PawnLocation = Marine->GetActorLocation();
		const FVector CameraLocation = Marine->GetCameraLocation();
		const FVector ToCamera = CameraLocation - PawnLocation;
		const float CameraBehind = -FVector::DotProduct(ToCamera, Marine->GetActorForwardVector());
		const float CameraHoriz = FVector::Dist2D(CameraLocation, PawnLocation);
		const float CameraHeight = ToCamera.Z;
		const float ControlPitch = FRotator::NormalizeAxis(Control.Pitch);
		const float ControlRoll = FRotator::NormalizeAxis(Control.Roll);
		const float ControlYawError = FRotator::NormalizeAxis(Control.Yaw - PlayerStartRotation.Yaw);
		const float CameraPitch = FRotator::NormalizeAxis(CameraRotation.Pitch);
		const bool bOnStation = MapName == FString(TEXT("L_Station"));
		const bool bLevelRotation = PC && FMath::Abs(ControlPitch) <= 2.0f && FMath::Abs(ControlRoll) <= 2.0f
			&& FMath::Abs(ControlYawError) <= 2.0f
			&& FMath::Abs(FRotator::NormalizeAxis(ActorRotation.Pitch)) <= 2.0f
			&& FMath::Abs(FRotator::NormalizeAxis(ActorRotation.Roll)) <= 2.0f;
		// The camera sits at the end of the spring arm: behind the Marine near the arm
		// length, at the socket height above the capsule, with a level view.
		const bool bCameraAtArm = CameraBehind >= Settings.CameraArmLength - 60.0f
			&& CameraBehind <= Settings.CameraArmLength + 25.0f
			&& CameraHoriz >= Settings.CameraArmLength - 60.0f
			&& CameraHoriz <= Settings.CameraArmLength + Settings.CameraSideOffset + 40.0f
			&& CameraHeight >= Settings.CameraHeightOffset - 25.0f
			&& CameraHeight <= Settings.CameraHeightOffset + 25.0f
			&& FMath::Abs(CameraPitch) <= 5.0f;
		Check(bOnStation && bLevelRotation && bCameraAtArm,
			TEXT("Marine spawns on L_Station level with the camera at arm's length"),
			FString::Printf(TEXT("map=%s PlayerStart=(pitch=%.1f yaw=%.1f) control=(pitch=%.1f yaw=%.1f roll=%.1f yawVsStart=%.1f) actor=(pitch=%.1f roll=%.1f) camera=(pitch=%.1f yaw=%.1f) behind=%.0f horiz=%.0f height=%.0f arm=%.0f heightOffset=%.0f fov=%.0f"),
				*MapName, PlayerStartRotation.Pitch, PlayerStartRotation.Yaw, ControlPitch, Control.Yaw, ControlRoll, ControlYawError,
				ActorRotation.Pitch, ActorRotation.Roll, CameraPitch, CameraRotation.Yaw,
				CameraBehind, CameraHoriz, CameraHeight, Settings.CameraArmLength, Settings.CameraHeightOffset, Marine->GetCameraFov()));
	}

	// A navmesh over the generated station gives the walk a route around the cover boxes.
	Generator->AddNavMeshBounds(Layout);
	const bool bBuilt = Generator->BuildNavMesh();
	UNavigationSystemV1* NavSys = UNavigationSystemV1::GetCurrent(GetWorld());
	ANavigationData* NavData = (NavSys && bBuilt)
		? NavSys->GetDefaultNavDataInstance(FNavigationSystem::DontCreate) : nullptr;
	FNavLocation StartNav;
	FNavLocation EndNav;
	const FVector StartProbe(BridgeCenter.X, BridgeCenter.Y, 50.0f);
	const FVector EndProbe(HangarCenter.X, HangarCenter.Y, 50.0f);
	bool bPathBuilt = false;
	if (NavSys && NavData
		&& NavSys->ProjectPointToNavigation(StartProbe, StartNav, FVector(250.0f, 250.0f, 250.0f), NavData)
		&& NavSys->ProjectPointToNavigation(EndProbe, EndNav, FVector(250.0f, 250.0f, 250.0f), NavData))
	{
		const FPathFindingQuery Query(this, *NavData, StartNav.Location, EndNav.Location);
		const FPathFindingResult Result = NavSys->FindPathSync(Query);
		if (Result.IsSuccessful() && Result.Path.IsValid())
		{
			for (const FNavPathPoint& Point : Result.Path->GetPathPoints())
			{
				PathPoints.Add(Point.Location);
			}
			PathPointCount = PathPoints.Num();
			PathLengthCm = static_cast<float>(Result.Path->GetLength());
			bPathBuilt = PathPointCount > 1
				&& FVector::Dist2D(PathPoints.Last(), HangarCenter) <= 150.0f;
		}
	}
	Check(bBuilt && bPathBuilt, TEXT("navmesh path from Bridge to Hangar"),
		FString::Printf(TEXT("build %s, nav data %s, %d points, %.0f cm"),
			bBuilt ? TEXT("done") : TEXT("failed"),
			NavData ? *NavData->GetClass()->GetName() : TEXT("none"), PathPointCount, PathLengthCm));
	if (!bBuilt || !bPathBuilt)
	{
		bSetupFailed = true;
		return;
	}

	// The path starts on the Bridge; walk from the point after the start.
	PathIndex = 0;
	if (PathPoints.Num() > 1 && FVector::Dist2D(PathPoints[0], Marine->GetActorLocation()) < 100.0f)
	{
		PathIndex = 1;
	}
	LastPosition = Marine->GetActorLocation();
	LastZ = LastPosition.Z;
	LowestZ = LastPosition.Z;
	bWalking = true;
	WalkStartTime = GetWorld()->GetTimeSeconds();
}

void ASRStationWalkTest::BeginDoorBlockTest()
{
	const bool bHasAirlockCell = Layout.Corridors.IsValidIndex(CorridorIndex)
		&& Layout.Corridors[CorridorIndex].AirlockCells.Num() > 0;
	if (!bHasAirlockCell || !Generator || !Marine || Generator->GetAirlockDoorCount() < 1)
	{
		Check(false, TEXT("closed airlock blast door blocks the Marine"),
			FString::Printf(TEXT("airlock cell %s, blast doors %d, Marine %s"),
				bHasAirlockCell ? TEXT("present") : TEXT("missing"),
				Generator ? Generator->GetAirlockDoorCount() : 0,
				Marine ? TEXT("present") : TEXT("missing")));
		BeginCorridorWalk();
		return;
	}
	const FVector CellMin = SRStation::WorldMin(SRStation::CellRect(Layout.Corridors[CorridorIndex].AirlockCells[0]));
	const FVector CellMax = SRStation::WorldMax(SRStation::CellRect(Layout.Corridors[CorridorIndex].AirlockCells[0]));
	const FVector DoorCenter((CellMin.X + CellMax.X) * 0.5f, (CellMin.Y + CellMax.Y) * 0.5f, 0.0f);
	// Stand on the Bridge side of the door, outside the 380 cm proximity open range,
	// then sweep the capsule through the closed door toward the Medical side.
	const float SideSign = CorridorEnd.X >= DoorCenter.X ? 1.0f : -1.0f;
	const FVector Start(DoorCenter.X + SideSign * 420.0f, DoorCenter.Y, 100.0f);
	DoorBlockTarget = FVector(DoorCenter.X - SideSign * 200.0f, DoorCenter.Y, 100.0f);
	if (UCharacterMovementComponent* Move = Marine->GetCharacterMovement())
	{
		Move->StopMovementImmediately();
		Move->SetMovementMode(MOVE_Walking);
	}
	Marine->SetActorLocation(Start, false, nullptr, ETeleportType::TeleportPhysics);
	const float ClosedAlpha = Generator->GetAirlockDoorOpenAlpha(0);

	FHitResult ClosedHit;
	Marine->SetActorLocation(DoorBlockTarget, true, &ClosedHit, ETeleportType::None);
	const FVector ClosedStop = Marine->GetActorLocation();
	const bool bClosedHitDoor = ClosedHit.bBlockingHit && ClosedHit.GetActor() == Generator;
	const bool bClosedNearSide = (ClosedStop.X - DoorCenter.X) * SideSign > 5.0f;
	const bool bClosedAtDoor = FMath::Abs(static_cast<float>(ClosedStop.X - DoorCenter.X)) <= 150.0f;
	const bool bClosedBlocked = ClosedAlpha <= 0.001f && bClosedHitDoor && bClosedNearSide && bClosedAtDoor;
	Check(bClosedBlocked, TEXT("closed airlock blast door blocks the Marine"),
		FString::Printf(TEXT("door X %.0f, start X %.0f, target X %.0f, stopped at X %.2f (moved %.0f cm of %.0f cm), hit %s blocking %s, door open %.2f"),
			DoorCenter.X, Start.X, DoorBlockTarget.X, ClosedStop.X,
			FMath::Abs(Start.X - ClosedStop.X), FMath::Abs(Start.X - DoorBlockTarget.X),
			ClosedHit.GetActor() ? *ClosedHit.GetActor()->GetName() : TEXT("none"),
			ClosedHit.bBlockingHit ? TEXT("yes") : TEXT("no"), ClosedAlpha));
	if (!bClosedBlocked)
	{
		BeginCorridorWalk();
		return;
	}

	// Raise the door part way (0.25 open, 107 cm up) and sweep again. The slab still
	// crosses the doorway, so the capsule must still stop.
	Generator->Tick(0.1f);
	const float PartAlpha = Generator->GetAirlockDoorOpenAlpha(0);
	FHitResult PartHit;
	Marine->SetActorLocation(DoorBlockTarget, true, &PartHit, ETeleportType::None);
	const FVector PartStop = Marine->GetActorLocation();
	const bool bPartHitDoor = PartHit.bBlockingHit && PartHit.GetActor() == Generator;
	const bool bPartStillBlocked = PartAlpha > 0.0f && PartAlpha < 0.99f && bPartHitDoor
		&& FMath::Abs(static_cast<float>(PartStop.X - ClosedStop.X)) <= 2.0f;
	Check(bPartStillBlocked, TEXT("partly open blast door still blocks the Marine"),
		FString::Printf(TEXT("door open %.2f, stopped at X %.2f before and %.2f after sweep, hit %s blocking %s"),
			PartAlpha, ClosedStop.X, PartStop.X,
			PartHit.GetActor() ? *PartHit.GetActor()->GetName() : TEXT("none"),
			PartHit.bBlockingHit ? TEXT("yes") : TEXT("no")));
	if (!bPartStillBlocked)
	{
		BeginCorridorWalk();
		return;
	}
	DoorBlockStartTime = GetWorld()->GetTimeSeconds();
	DoorBlockPhase = EDoorBlockPhase::Open;
}

void ASRStationWalkTest::TickDoorBlock(float DeltaSeconds)
{
	if (!Generator || !Marine)
	{
		DoorBlockPhase = EDoorBlockPhase::None;
		BeginCorridorWalk();
		return;
	}
	const float Alpha = Generator->GetAirlockDoorOpenAlpha(0);
	const float Elapsed = GetWorld()->GetTimeSeconds() - DoorBlockStartTime;
	if (Alpha >= 0.99f)
	{
		const FVector Before = Marine->GetActorLocation();
		FHitResult OpenHit;
		Marine->SetActorLocation(DoorBlockTarget, true, &OpenHit, ETeleportType::None);
		const FVector After = Marine->GetActorLocation();
		const bool bHitDoor = OpenHit.bBlockingHit && OpenHit.GetActor() == Generator;
		const bool bPassed = !bHitDoor && FMath::Abs(static_cast<float>(After.X - DoorBlockTarget.X)) <= 2.0f;
		Check(bPassed, TEXT("open airlock blast door lets the Marine pass"),
			FString::Printf(TEXT("door open %.2f after %.2f s, X %.2f to %.2f (target X %.0f), hit %s blocking %s"),
				Alpha, Elapsed, Before.X, After.X, DoorBlockTarget.X,
				OpenHit.GetActor() ? *OpenHit.GetActor()->GetName() : TEXT("none"),
				OpenHit.bBlockingHit ? TEXT("yes") : TEXT("no")));
		DoorBlockPhase = EDoorBlockPhase::None;
		BeginCorridorWalk();
		return;
	}
	if (Elapsed > 3.0f)
	{
		Check(false, TEXT("open airlock blast door lets the Marine pass"),
			FString::Printf(TEXT("door open %.2f after %.2f s, Marine X %.2f"), Alpha, Elapsed, Marine->GetActorLocation().X));
		DoorBlockPhase = EDoorBlockPhase::None;
		BeginCorridorWalk();
	}
}

void ASRStationWalkTest::BeginCorridorWalk()
{
	bWalking = false;
	CorridorPhase = ECorridorPhase::Walk;
	CorridorWalkStartTime = GetWorld()->GetTimeSeconds();
	CorridorPhaseStartTime = CorridorWalkStartTime;
	CorridorWalkedCm = 0.0f;
	CorridorOutsideSamples = 0;
	bCorridorEntered = false;
	bCorridorReachedBridgeDoor = false;
	bCorridorLeftStation = false;
	bCorridorFireHeld = false;
	CorridorBoltSpawns = 0;
	ClosedBolt = FCorridorBolt();
	OpenBolt = FCorridorBolt();

	if (UCharacterMovementComponent* Move = Marine->GetCharacterMovement())
	{
		Move->StopMovementImmediately();
		Move->SetMovementMode(MOVE_Walking);
	}
	Marine->SetActorLocation(CorridorStart, false, nullptr, ETeleportType::TeleportPhysics);
	const float WalkYaw = CorridorAxis.Rotation().Yaw;
	Marine->SetActorRotation(FRotator(0.0f, WalkYaw, 0.0f));
	if (APlayerController* PC = Cast<APlayerController>(Marine->GetController()))
	{
		PC->SetControlRotation(FRotator(0.0f, WalkYaw, 0.0f));
	}

	bCorridorStartInMedical = IsInRoom(Layout.Rooms[MedicalIndex], Marine->GetActorLocation());
	CorridorLastPosition = Marine->GetActorLocation();
	CorridorLowestZ = CorridorLastPosition.Z;
}

void ASRStationWalkTest::TickCorridor(float DeltaSeconds)
{
	if (!Marine)
	{
		RunChecksAndFinish();
		return;
	}

	const float NowTime = GetWorld()->GetTimeSeconds();
	const FVector Now = Marine->GetActorLocation();

	if (CorridorPhase == ECorridorPhase::Walk)
	{
		CorridorLowestZ = FMath::Min(CorridorLowestZ, Now.Z);
		if (!IsInsideStation(Now))
		{
			++CorridorOutsideSamples;
			bCorridorLeftStation = true;
		}
		if (IsInCorridor(Layout.Corridors[CorridorIndex], Now))
		{
			bCorridorEntered = true;
		}
		if (Generator)
		{
			CorridorAirlockPeakAlpha = FMath::Max(CorridorAirlockPeakAlpha, Generator->GetAirlockDoorOpenAlpha(0));
		}
		if (!bCorridorPassedAirlockCell)
		{
			for (const FIntPoint& Cell : Layout.Corridors[CorridorIndex].AirlockCells)
			{
				const FVector CellMin = SRStation::WorldMin(SRStation::CellRect(Cell));
				const FVector CellMax = SRStation::WorldMax(SRStation::CellRect(Cell));
				if (Now.X >= CellMin.X - 2.0f && Now.X <= CellMax.X + 2.0f
					&& Now.Y >= CellMin.Y - 2.0f && Now.Y <= CellMax.Y + 2.0f)
				{
					bCorridorPassedAirlockCell = true;
					break;
				}
			}
		}
		CorridorWalkedCm += FVector::Dist2D(Now, CorridorLastPosition);
		CorridorLastPosition = Now;

		const float Distance = FVector::Dist2D(Now, CorridorEnd);
		if (Distance < 50.0f)
		{
			CorridorWalkSeconds = NowTime - CorridorWalkStartTime;
			bCorridorReachedBridgeDoor = IsInRoom(Layout.Rooms[BridgeIndex], Now);
			if (UCharacterMovementComponent* Move = Marine->GetCharacterMovement())
			{
				Move->StopMovementImmediately();
			}

			const float FireYaw = (-CorridorAxis).Rotation().Yaw;
			Marine->SetActorRotation(FRotator(0.0f, FireYaw, 0.0f));
			if (APlayerController* PC = Cast<APlayerController>(Marine->GetController()))
			{
				PC->SetControlRotation(FRotator(0.0f, FireYaw, 0.0f));
			}
			CorridorPhase = ECorridorPhase::Aim;
			CorridorPhaseStartTime = NowTime;
			return;
		}

		FVector Direction = CorridorEnd - Now;
		Direction.Z = 0.0f;
		Direction.Normalize();
		Marine->AddMovementInput(Direction, 1.0f);
		if (NowTime - CorridorWalkStartTime > 20.0f)
		{
			CorridorWalkSeconds = NowTime - CorridorWalkStartTime;
			RunChecksAndFinish();
		}
		return;
	}

	if (CorridorPhase == ECorridorPhase::Aim)
	{
		if (NowTime - CorridorPhaseStartTime < 0.4f)
		{
			return;
		}
		if (UCharacterMovementComponent* Move = Marine->GetCharacterMovement())
		{
			Move->StopMovementImmediately();
		}

		ASRWeaponBase* Weapon = Marine->GetEquippedWeapon();
		CorridorWeapon = Weapon;
		CorridorWeaponName = Weapon ? Weapon->GetClass()->GetName() : TEXT("none");
		if (!Weapon || !Weapon->IsA<ASRProjectileWeapon>())
		{
			RunChecksAndFinish();
			return;
		}

		SRSetTestSpreadStream(Weapon, 20261218);
		CorridorSpawnHandle = Weapon->OnProjectileSpawned.AddUObject(this, &ASRStationWalkTest::OnCorridorBoltSpawned);
		ClosedBolt.AmmoBefore = Weapon->GetCurrentAmmo();
		ClosedBolt.AmmoAfter = ClosedBolt.AmmoBefore;
		ClosedBolt.DoorAlphaAtFire = Generator ? Generator->GetAirlockDoorOpenAlpha(0) : -1.0f;
		if (APlayerController* PC = Cast<APlayerController>(Marine->GetController()))
		{
			SRTestInput::SendKey(PC, EKeys::LeftMouseButton, true);
			bCorridorFireHeld = true;
		}
		CorridorPhase = ECorridorPhase::Fire;
		CorridorPhaseStartTime = NowTime;
		return;
	}

	if (CorridorPhase == ECorridorPhase::Fire)
	{
		SampleCorridorBolt(ClosedBolt);

		if (CorridorBoltSpawns >= 1 && bCorridorFireHeld)
		{
			StopCorridorFire();
			if (ASRWeaponBase* Weapon = CorridorWeapon.Get())
			{
				ClosedBolt.AmmoAfter = Weapon->GetCurrentAmmo();
			}
		}

		if (ClosedBolt.bHit)
		{
			if (ClosedBolt.HitTime >= 0.0f && NowTime - ClosedBolt.HitTime >= 0.25f)
			{
				BeginOpenDoorBolt();
			}
			return;
		}

		if (NowTime - CorridorPhaseStartTime > 3.0f)
		{
			StopCorridorFire();
			BeginOpenDoorBolt();
		}
		return;
	}

	if (CorridorPhase == ECorridorPhase::Return)
	{
		const float Distance = FVector::Dist2D(Now, OpenBoltStandPoint);
		if (Distance < 25.0f)
		{
			if (UCharacterMovementComponent* Move = Marine->GetCharacterMovement())
			{
				Move->StopMovementImmediately();
			}
			CorridorPhase = ECorridorPhase::WaitOpen;
			CorridorPhaseStartTime = NowTime;
			return;
		}
		FVector Direction = OpenBoltStandPoint - Now;
		Direction.Z = 0.0f;
		Direction.Normalize();
		Marine->AddMovementInput(Direction, 1.0f);
		if (NowTime - CorridorPhaseStartTime > 10.0f)
		{
			RunChecksAndFinish();
		}
		return;
	}

	if (CorridorPhase == ECorridorPhase::WaitOpen)
	{
		if (Generator && Generator->GetAirlockDoorOpenAlpha(0) >= 0.99f)
		{
			if (UCharacterMovementComponent* Move = Marine->GetCharacterMovement())
			{
				Move->StopMovementImmediately();
			}
			const float FireYaw = (-CorridorAxis).Rotation().Yaw;
			Marine->SetActorRotation(FRotator(0.0f, FireYaw, 0.0f));
			if (APlayerController* PC = Cast<APlayerController>(Marine->GetController()))
			{
				PC->SetControlRotation(FRotator(0.0f, FireYaw, 0.0f));
			}
			CorridorPhase = ECorridorPhase::AimOpen;
			CorridorPhaseStartTime = NowTime;
			return;
		}
		if (NowTime - CorridorPhaseStartTime > 4.0f)
		{
			RunChecksAndFinish();
		}
		return;
	}

	if (CorridorPhase == ECorridorPhase::AimOpen)
	{
		if (NowTime - CorridorPhaseStartTime < 0.4f)
		{
			return;
		}
		ASRWeaponBase* Weapon = Marine->GetEquippedWeapon();
		if (!Weapon || !Weapon->IsA<ASRProjectileWeapon>())
		{
			RunChecksAndFinish();
			return;
		}
		OpenBolt.AmmoBefore = Weapon->GetCurrentAmmo();
		OpenBolt.AmmoAfter = OpenBolt.AmmoBefore;
		OpenBolt.DoorAlphaAtFire = Generator ? Generator->GetAirlockDoorOpenAlpha(0) : -1.0f;
		if (APlayerController* PC = Cast<APlayerController>(Marine->GetController()))
		{
			SRTestInput::SendKey(PC, EKeys::LeftMouseButton, true);
			bCorridorFireHeld = true;
		}
		CorridorPhase = ECorridorPhase::FireOpen;
		CorridorPhaseStartTime = NowTime;
		return;
	}

	if (CorridorPhase == ECorridorPhase::FireOpen)
	{
		SampleCorridorBolt(OpenBolt);

		if (CorridorBoltSpawns >= 2 && bCorridorFireHeld)
		{
			StopCorridorFire();
			if (ASRWeaponBase* Weapon = CorridorWeapon.Get())
			{
				OpenBolt.AmmoAfter = Weapon->GetCurrentAmmo();
			}
		}

		if (OpenBolt.bHit)
		{
			if (OpenBolt.HitTime >= 0.0f && NowTime - OpenBolt.HitTime >= 0.25f)
			{
				RunChecksAndFinish();
			}
			return;
		}

		if (NowTime - CorridorPhaseStartTime > 3.0f)
		{
			StopCorridorFire();
			OpenBolt.DoorAlphaAtStop = Generator ? Generator->GetAirlockDoorOpenAlpha(0) : -1.0f;
			RunChecksAndFinish();
		}
		return;
	}
}

void ASRStationWalkTest::OnCorridorBoltSpawned(ASRProjectile* Projectile)
{
	if (!Projectile)
	{
		return;
	}
	++CorridorBoltSpawns;
	if (CorridorBoltSpawns > 2)
	{
		return;
	}

	FCorridorBolt& Bolt = CorridorBoltSpawns == 1 ? ClosedBolt : OpenBolt;
	Bolt.Projectile = Projectile;
	Bolt.SpawnLocation = Projectile->GetActorLocation();
	Bolt.LastLocation = Bolt.SpawnLocation;
	Bolt.Direction = Projectile->GetVelocity().GetSafeNormal();
	if (Bolt.Direction.IsNearlyZero())
	{
		Bolt.Direction = Projectile->GetActorForwardVector();
	}
	Bolt.AxisDot = FVector::DotProduct(Bolt.Direction, -CorridorAxis);
	Bolt.TravelCm = 0.0f;
	Projectile->OnProjectileHit.AddUObject(this, &ASRStationWalkTest::OnCorridorBoltHit);
}

void ASRStationWalkTest::OnCorridorBoltHit(ASRProjectile* Projectile, AActor* HitActor, const FVector& HitLocation)
{
	FCorridorBolt* Bolt = Projectile == ClosedBolt.Projectile.Get() ? &ClosedBolt
		: Projectile == OpenBolt.Projectile.Get() ? &OpenBolt : nullptr;
	if (!Bolt)
	{
		return;
	}
	Bolt->bHit = true;
	Bolt->HitActor = HitActor ? HitActor->GetName() : TEXT("none");
	Bolt->HitActorPtr = HitActor;
	Bolt->HitLocation = HitLocation;
	Bolt->TravelCm = FVector::Dist(Bolt->SpawnLocation, HitLocation);
	Bolt->DoorAlphaAtStop = Generator ? Generator->GetAirlockDoorOpenAlpha(0) : -1.0f;
	Bolt->HitTime = GetWorld()->GetTimeSeconds();
}

void ASRStationWalkTest::SampleCorridorBolt(FCorridorBolt& Bolt)
{
	if (!Bolt.Projectile.IsValid() || Bolt.bHit)
	{
		return;
	}
	const FVector Location = Bolt.Projectile->GetActorLocation();
	Bolt.LastLocation = Location;
	Bolt.TravelCm = FMath::Max(Bolt.TravelCm, FVector::Dist(Bolt.SpawnLocation, Location));
	if (Layout.Rooms.IsValidIndex(MedicalIndex) && IsInRoom(Layout.Rooms[MedicalIndex], Location))
	{
		++Bolt.FarRoomSamples;
	}
	if (!IsInsideStation(Location))
	{
		++Bolt.OutsideSamples;
	}
	if (bHasBlastDoorCell && (Location.X - BlastDoorCenter.X) * BlastDoorBridgeSign < 0.0f)
	{
		if (!Bolt.bPassedDoor)
		{
			// First sample past the door plane: where the bolt went through the doorway.
			Bolt.bPassedDoor = true;
			Bolt.DoorCrossingLateralCm = FMath::Abs(Location.Y - BlastDoorCenter.Y);
			Bolt.DoorCrossingZ = Location.Z;
		}
		if (Location.X >= CorridorMin.X - 2.0f && Location.X <= CorridorMax.X + 2.0f)
		{
			++Bolt.CorridorSamplesBeyondDoor;
		}
	}
	if (Location.X >= CorridorMin.X - 2.0f && Location.X <= CorridorMax.X + 2.0f)
	{
		++Bolt.CorridorSamples;
		Bolt.MaxLateralCm = FMath::Max(Bolt.MaxLateralCm, FMath::Abs(Location.Y - CorridorCenterY));
		if (!IsInCorridor(Layout.Corridors[CorridorIndex], Location)
			|| Location.Z < 0.0f || Location.Z > SRStation::RoomHeightCm + 2.0f)
		{
			++Bolt.BadSamples;
		}
	}
}

void ASRStationWalkTest::StopCorridorFire()
{
	if (bCorridorFireHeld)
	{
		if (APlayerController* PC = Cast<APlayerController>(Marine ? Marine->GetController() : nullptr))
		{
			SRTestInput::SendKey(PC, EKeys::LeftMouseButton, false);
		}
		bCorridorFireHeld = false;
	}
}

void ASRStationWalkTest::BeginOpenDoorBolt()
{
	if (!bHasBlastDoorCell || !Generator || !Marine)
	{
		RunChecksAndFinish();
		return;
	}
	// Walk back toward the blast door and stop inside its 380 cm open range so the door opens.
	// The second bolt is then fired through the open doorway toward the Medical room.
	OpenBoltStandPoint = FVector(BlastDoorCenter.X + BlastDoorBridgeSign * 300.0f, BlastDoorCenter.Y, 100.0f);
	CorridorPhase = ECorridorPhase::Return;
	CorridorPhaseStartTime = GetWorld()->GetTimeSeconds();
}

bool ASRStationWalkTest::IsInRoom(const SRStation::FRoom& Room, const FVector& Location) const
{
	const FVector Min = SRStation::WorldMin(Room.Cells);
	const FVector Max = SRStation::WorldMax(Room.Cells);
	const float Slop = 2.0f;
	return Location.X >= Min.X - Slop && Location.X <= Max.X + Slop
		&& Location.Y >= Min.Y - Slop && Location.Y <= Max.Y + Slop;
}

bool ASRStationWalkTest::IsInCorridor(const SRStation::FCorridor& Corridor, const FVector& Location) const
{
	const float Slop = 2.0f;
	if (Corridor.CellList.Num() > 0)
	{
		for (const FIntPoint& Cell : Corridor.CellList)
		{
			const FVector Min = SRStation::WorldMin(SRStation::CellRect(Cell));
			const FVector Max = SRStation::WorldMax(SRStation::CellRect(Cell));
			if (Location.X >= Min.X - Slop && Location.X <= Max.X + Slop
				&& Location.Y >= Min.Y - Slop && Location.Y <= Max.Y + Slop)
			{
				return true;
			}
		}
		return false;
	}
	const FVector Min = SRStation::WorldMin(Corridor.Cells);
	const FVector Max = SRStation::WorldMax(Corridor.Cells);
	return Location.X >= Min.X - Slop && Location.X <= Max.X + Slop
		&& Location.Y >= Min.Y - Slop && Location.Y <= Max.Y + Slop;
}

bool ASRStationWalkTest::IsInsideStation(const FVector& Location) const
{
	for (const SRStation::FRoom& Room : Layout.Rooms)
	{
		if (IsInRoom(Room, Location))
		{
			return true;
		}
	}
	for (const SRStation::FCorridor& Corridor : Layout.Corridors)
	{
		if (IsInCorridor(Corridor, Location))
		{
			return true;
		}
	}
	return false;
}

void ASRStationWalkTest::RunChecksAndFinish()
{
	if (bFinished)
	{
		return;
	}
	bFinished = true;
	StopCorridorFire();
	if (ASRWeaponBase* Weapon = CorridorWeapon.Get())
	{
		if (CorridorSpawnHandle.IsValid())
		{
			Weapon->OnProjectileSpawned.Remove(CorridorSpawnHandle);
			CorridorSpawnHandle.Reset();
		}
	}
	FinalZ = Marine ? Marine->GetActorLocation().Z : 0.0f;
	const float EndGap = bArrived ? FVector::Dist2D(ArrivalLocation, HangarCenter) : -1.0f;
	const float WalkSeconds = (bArrived && WalkStartTime >= 0.0f) ? ArrivalTime - WalkStartTime : 0.0f;

	Check(bSawCorridor, TEXT("Marine walks through the Bridge-Hangar corridor"),
		bSawCorridor ? TEXT("passed through the corridor between Bridge and Hangar") : TEXT("corridor was not crossed"));
	Check(bArrived && EndGap >= 0.0f && EndGap <= 150.0f, TEXT("Marine walks from Bridge to Hangar"),
		FString::Printf(TEXT("arrived %s, %.0f cm from Hangar centre in %.1f s, walked %.0f cm of %.0f cm path"),
			bArrived ? TEXT("yes") : TEXT("no"), EndGap, WalkSeconds, WalkedCm, PathLengthCm));
	const bool bOnFloor = LowestZ >= 30.0f && FinalZ >= 30.0f;
	Check(bOnFloor, TEXT("Marine never falls through the floor"),
		FString::Printf(TEXT("lowest Z %.1f, final Z %.1f (floor surface Z 0)"), LowestZ, FinalZ));
	Check(!bLeftStation, TEXT("Marine never passes through a station wall"),
		bLeftStation ? FString::Printf(TEXT("%d positions outside the station, last at Z %.1f"), OutsideSamples, LastOutsideZ)
			: TEXT("every sampled position stayed inside a room or corridor"));

	const bool bWalkedDoors = bCorridorEndpointsValid && bCorridorStartInMedical && bCorridorEntered
		&& bCorridorReachedBridgeDoor && !bCorridorLeftStation;
	Check(bWalkedDoors, TEXT("Marine walks the corridor from door to door"),
		FString::Printf(TEXT("Medical door X %.0f to Bridge door X %.0f, entered %s, reached %s, walked %.0f cm in %.1f s, outside samples %d"),
			CorridorStart.X, CorridorEnd.X, bCorridorEntered ? TEXT("yes") : TEXT("no"),
			bCorridorReachedBridgeDoor ? TEXT("yes") : TEXT("no"), CorridorWalkedCm, CorridorWalkSeconds,
			CorridorOutsideSamples));
	const bool bStayedInCorridor = bCorridorEntered && !bCorridorLeftStation && CorridorOutsideSamples == 0
		&& CorridorLowestZ >= 30.0f;
	Check(bStayedInCorridor, TEXT("Marine stays inside the corridor above its floor"),
		FString::Printf(TEXT("outside samples %d, lowest Z %.1f, corridor length %.0f cm"),
			CorridorOutsideSamples, CorridorLowestZ, CorridorLengthCm));
	const bool bAirlockDoorWorked = CorridorAirlockDoorCount >= 1 && CorridorAirlockPeakAlpha >= 0.99f
		&& bCorridorPassedAirlockCell && bCorridorReachedBridgeDoor;
	Check(bAirlockDoorWorked, TEXT("airlock blast door opens and lets the Marine pass"),
		FString::Printf(TEXT("%d blast door(s), peak open %.2f, passed airlock cell %s, reached Bridge door %s"),
			CorridorAirlockDoorCount, CorridorAirlockPeakAlpha,
			bCorridorPassedAirlockCell ? TEXT("yes") : TEXT("no"),
			bCorridorReachedBridgeDoor ? TEXT("yes") : TEXT("no")));

	// The Marine fired back down the corridor after the blast door closed behind him, then
	// walked back to the door and fired a second bolt while it was open toward the Medical room.
	const bool bProjectileWeapon = CorridorWeapon.IsValid() && CorridorWeapon->IsA<ASRProjectileWeapon>();
	const bool bOneBoltPerPress = bProjectileWeapon && CorridorBoltSpawns == 2
		&& ClosedBolt.AmmoBefore - ClosedBolt.AmmoAfter == 1 && ClosedBolt.AxisDot > 0.99f;
	Check(bOneBoltPerPress, TEXT("projectile weapon fires one bolt down the corridor"),
		FString::Printf(TEXT("weapon %s, %d bolt(s), one per press, ammo %d to %d, axis dot %.3f, spawn %s, direction %s"),
			*CorridorWeaponName, CorridorBoltSpawns, ClosedBolt.AmmoBefore, ClosedBolt.AmmoAfter, ClosedBolt.AxisDot,
			*ClosedBolt.SpawnLocation.ToCompactString(), *ClosedBolt.Direction.ToCompactString()));

	const bool bHitGenerator = ClosedBolt.bHit && Generator && ClosedBolt.HitActorPtr.Get() == Generator;
	const bool bHitAtClosedDoor = bHitGenerator && bHasBlastDoorCell
		&& FMath::Abs(static_cast<float>(ClosedBolt.HitLocation.X - BlastDoorCenter.X)) <= 60.0f
		&& FMath::Abs(static_cast<float>(ClosedBolt.HitLocation.Y - BlastDoorCenter.Y)) <= 180.0f
		&& ClosedBolt.HitLocation.Z >= 0.0f && ClosedBolt.HitLocation.Z <= SRStation::RoomHeightCm + 2.0f;
	const bool bDoorWasClosed = ClosedBolt.DoorAlphaAtFire >= 0.0f && ClosedBolt.DoorAlphaAtFire <= 0.01f
		&& ClosedBolt.DoorAlphaAtStop >= 0.0f && ClosedBolt.DoorAlphaAtStop <= 0.01f;
	const bool bBoltPath = bHitAtClosedDoor && bDoorWasClosed
		&& ClosedBolt.TravelCm >= 800.0f && ClosedBolt.TravelCm <= CorridorLengthCm + 100.0f
		&& ClosedBolt.CorridorSamples > 0 && ClosedBolt.FarRoomSamples == 0
		&& ClosedBolt.BadSamples == 0 && ClosedBolt.MaxLateralCm <= 180.0f;
	Check(bBoltPath, TEXT("bolt hits the closed airlock blast door"),
		FString::Printf(TEXT("travel %.0f cm of %.0f cm corridor, %d corridor samples, %d far room samples, %d outside, max lateral %.0f cm, last %s, hit %s at %s, door centre %s, door open %.2f at fire and %.2f at stop"),
			ClosedBolt.TravelCm, CorridorLengthCm, ClosedBolt.CorridorSamples, ClosedBolt.FarRoomSamples,
			ClosedBolt.BadSamples, ClosedBolt.MaxLateralCm, *ClosedBolt.LastLocation.ToCompactString(),
			*ClosedBolt.HitActor, *ClosedBolt.HitLocation.ToCompactString(), *BlastDoorCenter.ToCompactString(),
			ClosedBolt.DoorAlphaAtFire, ClosedBolt.DoorAlphaAtStop));

	// Follow-up: the second bolt was fired while the door was open. It must pass through the
	// open doorway, keep flying down the rest of the corridor, and end inside the Medical room.
	const bool bDoorWasOpen = OpenBolt.DoorAlphaAtFire >= 0.99f && OpenBolt.DoorAlphaAtStop >= 0.99f;
	const bool bOpenBoltFired = bProjectileWeapon && CorridorBoltSpawns == 2
		&& OpenBolt.AmmoBefore - OpenBolt.AmmoAfter == 1 && OpenBolt.AxisDot > 0.99f;
	const bool bClearedDoorway = bOpenBoltFired && bDoorWasOpen && OpenBolt.bPassedDoor
		&& OpenBolt.DoorCrossingLateralCm >= 0.0f
		&& OpenBolt.DoorCrossingLateralCm <= SRStation::DoorOpeningWidthCm * 0.5f
		&& OpenBolt.DoorCrossingZ >= 0.0f && OpenBolt.DoorCrossingZ <= SRStation::DoorOpeningHeightCm
		&& OpenBolt.BadSamples == 0;
	Check(bClearedDoorway, TEXT("second bolt clears the open airlock doorway"),
		FString::Printf(TEXT("door open %.2f at fire and %.2f at stop, passed door plane %s, door centre %s, crossing lateral %.0f cm (limit %.0f cm), crossing Z %.0f cm (opening 0 to %.0f cm), ammo %d to %d, axis dot %.3f, spawn %s"),
			OpenBolt.DoorAlphaAtFire, OpenBolt.DoorAlphaAtStop, OpenBolt.bPassedDoor ? TEXT("yes") : TEXT("no"),
			*BlastDoorCenter.ToCompactString(), OpenBolt.DoorCrossingLateralCm, SRStation::DoorOpeningWidthCm * 0.5f,
			OpenBolt.DoorCrossingZ, SRStation::DoorOpeningHeightCm, OpenBolt.AmmoBefore, OpenBolt.AmmoAfter,
			OpenBolt.AxisDot, *OpenBolt.SpawnLocation.ToCompactString()));
	const bool bHitInMedical = OpenBolt.bHit && Layout.Rooms.IsValidIndex(MedicalIndex)
		&& IsInRoom(Layout.Rooms[MedicalIndex], OpenBolt.HitLocation)
		&& IsInRoom(Layout.Rooms[MedicalIndex], OpenBolt.LastLocation);
	const bool bCrossedIntoMedical = bOpenBoltFired && OpenBolt.bPassedDoor && bHitInMedical
		&& OpenBolt.CorridorSamplesBeyondDoor > 0 && OpenBolt.FarRoomSamples > 0
		&& OpenBolt.BadSamples == 0 && OpenBolt.OutsideSamples == 0 && OpenBolt.MaxLateralCm <= 180.0f;
	const FVector MedicalMin = Layout.Rooms.IsValidIndex(MedicalIndex) ? SRStation::WorldMin(Layout.Rooms[MedicalIndex].Cells) : FVector::ZeroVector;
	const FVector MedicalMax = Layout.Rooms.IsValidIndex(MedicalIndex) ? SRStation::WorldMax(Layout.Rooms[MedicalIndex].Cells) : FVector::ZeroVector;
	Check(bCrossedIntoMedical, TEXT("second bolt crosses the corridor into Medical"),
		FString::Printf(TEXT("travel %.0f cm, %d corridor samples past the door, %d Medical samples, %d outside, %d outside station, max lateral %.0f cm, last %s, hit %s at %s, Medical room X %.0f to %.0f"),
			OpenBolt.TravelCm, OpenBolt.CorridorSamplesBeyondDoor, OpenBolt.FarRoomSamples, OpenBolt.BadSamples,
			OpenBolt.OutsideSamples, OpenBolt.MaxLateralCm, *OpenBolt.LastLocation.ToCompactString(),
			*OpenBolt.HitActor, *OpenBolt.HitLocation.ToCompactString(), MedicalMin.X, MedicalMax.X));

	TArray<FString> Report;
	Report.Add(FString::Printf(TEXT("STATION WALK CHECK: map %s, seed %d"), *GetWorld()->GetMapName(), Generator ? Generator->GetBuiltSeed() : 0));
	Report.Add(FString::Printf(TEXT("route: Bridge %s to Hangar %s, %d path points, %.0f cm"), *BridgeCenter.ToCompactString(),
		*HangarCenter.ToCompactString(), PathPointCount, PathLengthCm));
	Report.Add(FString::Printf(TEXT("corridor: Medical door %s to Bridge door %s, %.0f cm long"),
		*CorridorStart.ToCompactString(), *CorridorEnd.ToCompactString(), CorridorLengthCm));
	Report.Append(Results);
	Report.Add(FString::Printf(TEXT("RESULT: %s (%d checks, %d failed)"),
		Failures == 0 ? TEXT("PASS") : TEXT("FAIL"), Checks, Failures));

	const FString ReportPath = FPaths::ProjectSavedDir() / TEXT("StationWalkReport.txt");
	FFileHelper::SaveStringToFile(FString::Join(Report, TEXT("\n")) + TEXT("\n"), *ReportPath);
	for (const FString& Line : Report)
	{
		UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[StationWalk] %s"), *Line);
	}
	UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[StationWalk] report: %s"), *ReportPath);
	FPlatformMisc::RequestExit(false);
}

void ASRStationWalkTest::Check(bool bCondition, const FString& Step, const FString& Detail)
{
	++Checks;
	const FString Line = FString::Printf(TEXT("%s  %-46s %s"), bCondition ? TEXT("PASS") : TEXT("FAIL"), *Step, *Detail);
	Results.Add(Line);
	if (bCondition)
	{
		UE_LOG(LogAetherwakeEmpires, Log, TEXT("[StationWalk] %s"), *Line);
	}
	else
	{
		++Failures;
		UE_LOG(LogAetherwakeEmpires, Error, TEXT("[StationWalk] %s"), *Line);
	}
}
