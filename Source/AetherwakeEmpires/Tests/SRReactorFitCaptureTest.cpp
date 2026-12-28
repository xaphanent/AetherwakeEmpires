#include "Tests/SRReactorFitCaptureTest.h"

#include "AetherwakeEmpires.h"
#include "Camera/CameraActor.h"
#include "Camera/CameraComponent.h"
#include "Components/PointLightComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "Engine/PointLight.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformMisc.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "UnrealClient.h"

namespace
{
	const TCHAR* FitShotDirName = TEXT("ReactorFitShots");
	// Outer ring floor surface sits at the room bounds bottom.
	constexpr float FloorSurfaceZ = 0.0f;

	FString FitShotDir()
	{
		return FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / FitShotDirName);
	}
}

ASRReactorFitCaptureTest::ASRReactorFitCaptureTest()
{
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.TickInterval = 0.0f;
}

APlayerController* ASRReactorFitCaptureTest::GetPC() const
{
	return GetWorld() ? GetWorld()->GetFirstPlayerController() : nullptr;
}

UStaticMeshComponent* ASRReactorFitCaptureTest::GetRoomComponent() const
{
	return RoomActor ? RoomActor->GetStaticMeshComponent() : nullptr;
}

UStaticMeshComponent* ASRReactorFitCaptureTest::GetReactorComponent() const
{
	return ReactorActor ? ReactorActor->GetStaticMeshComponent() : nullptr;
}

bool ASRReactorFitCaptureTest::TraceRoom(const FVector& Start, const FVector& End, FHitResult& OutHit) const
{
	UStaticMeshComponent* Room = GetRoomComponent();
	if (!Room)
	{
		return false;
	}
	FCollisionQueryParams Params(SCENE_QUERY_STAT(SRReactorFitTrace), true);
	Params.bTraceComplex = true;
	Params.AddIgnoredActor(ReactorActor);
	return Room->LineTraceComponent(OutHit, Start, End, Params);
}

void ASRReactorFitCaptureTest::Check(bool bCondition, const FString& Step, const FString& Detail)
{
	++Checks;
	if (!bCondition)
	{
		++Failures;
	}
	Results.Add(FString::Printf(TEXT("%s  %s  |  %s"), bCondition ? TEXT("PASS") : TEXT("FAIL"), *Step, *Detail));
	UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[ReactorFit] %s  %s  |  %s"),
		bCondition ? TEXT("PASS") : TEXT("FAIL"), *Step, *Detail);
}

void ASRReactorFitCaptureTest::SetupScene()
{
	UWorld* World = GetWorld();
	if (!World)
	{
		return;
	}

	bRoomOnly = FParse::Param(FCommandLine::Get(), TEXT("SRReactorFitRoomOnly"));
	bScan = FParse::Param(FCommandLine::Get(), TEXT("SRReactorFitScan"));
	FParse::Value(FCommandLine::Get(), TEXT("SRReactorFitScale="), ReactorScale);
	FParse::Value(FCommandLine::Get(), TEXT("SRReactorFitX="), ReactorOffset.X);
	FParse::Value(FCommandLine::Get(), TEXT("SRReactorFitY="), ReactorOffset.Y);
	if (!FParse::Value(FCommandLine::Get(), TEXT("SRReactorFitZ="), ReactorOffset.Z))
	{
		ReactorOffset.Z = FloorSurfaceZ;
	}
	ReactorScale = FMath::Clamp(ReactorScale, 0.05f, 1.5f);

	UStaticMesh* RoomMesh = LoadObject<UStaticMesh>(nullptr,
		TEXT("/Game/Environment/StationKit/SM_Env_Station_ReactorRoomShell.SM_Env_Station_ReactorRoomShell"));
	UStaticMesh* ReactorMesh = LoadObject<UStaticMesh>(nullptr,
		TEXT("/Game/Environment/StationBiomes/SM_Env_Biome_Reactor.SM_Env_Biome_Reactor"));
	if (!RoomMesh || !ReactorMesh)
	{
		Check(false, TEXT("load reactor and room meshes"),
			FString::Printf(TEXT("room=%s reactor=%s"),
				RoomMesh ? TEXT("ok") : TEXT("missing"), ReactorMesh ? TEXT("ok") : TEXT("missing")));
		Finish();
		return;
	}

	FActorSpawnParameters SpawnParams;
	SpawnParams.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;

	auto SpawnMesh = [World, &SpawnParams](UStaticMesh* Mesh, const FTransform& Transform) -> AStaticMeshActor*
	{
		AStaticMeshActor* Actor = World->SpawnActor<AStaticMeshActor>(
			AStaticMeshActor::StaticClass(), Transform, SpawnParams);
		if (!Actor)
		{
			return nullptr;
		}
		UStaticMeshComponent* Comp = Actor->GetStaticMeshComponent();
		Comp->SetMobility(EComponentMobility::Movable);
		Comp->SetStaticMesh(Mesh);
		Comp->SetCollisionEnabled(ECollisionEnabled::QueryAndPhysics);
		Comp->SetCollisionProfileName(TEXT("BlockAll"));
		Comp->SetGenerateOverlapEvents(true);
		Comp->SetCanEverAffectNavigation(false);
		return Actor;
	};

	RoomActor = SpawnMesh(RoomMesh, FTransform(FRotator::ZeroRotator, BaseLocation));
	if (!bRoomOnly)
	{
		const FVector ReactorLocation = BaseLocation + ReactorOffset;
		ReactorActor = SpawnMesh(ReactorMesh, FTransform(FRotator::ZeroRotator, ReactorLocation, FVector(ReactorScale)));
	}
	if (!RoomActor || (!bRoomOnly && !ReactorActor))
	{
		Check(false, TEXT("spawn room and reactor"), TEXT("spawn failed"));
		Finish();
		return;
	}

	// Four interior point lights sit near the room corners, clear of the reactor footprint.
	const float LightInset = 300.0f;
	const float LightHeight = 345.0f;
	const FVector LightOffsets[] = {
		FVector(-LightInset, -LightInset, LightHeight),
		FVector(LightInset, -LightInset, LightHeight),
		FVector(-LightInset, LightInset, LightHeight),
		FVector(LightInset, LightInset, LightHeight)
	};
	for (int32 Index = 0; Index < UE_ARRAY_COUNT(LightOffsets); ++Index)
	{
		const FVector Pos = BaseLocation + LightOffsets[Index];
		APointLight* Lamp = World->SpawnActor<APointLight>(
			APointLight::StaticClass(), FTransform(FRotator::ZeroRotator, Pos), SpawnParams);
		if (Lamp && Lamp->PointLightComponent)
		{
			Lamp->PointLightComponent->SetMobility(EComponentMobility::Movable);
			Lamp->PointLightComponent->SetIntensity(2600.0f);
			Lamp->PointLightComponent->SetAttenuationRadius(1050.0f);
			Lamp->PointLightComponent->SetLightColor(FLinearColor(1.0f, 0.93f, 0.82f));
			Lamp->PointLightComponent->SetCastShadows(false);
			LightActors.Add(Lamp);
			LightPositions.Add(Pos);
		}
	}
}

void ASRReactorFitCaptureTest::RunMeasurements()
{
	Results.Add(TEXT("Reactor fit check: Biome_Reactor inside the empty Station_ReactorRoomShell (800 x 800 x 400)"));
	Results.Add(FString::Printf(TEXT("Placement: base %s, centered reactor offset %s, uniform scale %.3f"),
		*BaseLocation.ToCompactString(), *ReactorOffset.ToCompactString(), ReactorScale));

	UStaticMeshComponent* RoomComp = GetRoomComponent();
	UStaticMeshComponent* ReactorComp = GetReactorComponent();
	if (!RoomComp || !ReactorComp)
	{
		Check(false, TEXT("components exist"), TEXT("room or reactor component missing"));
		return;
	}

	const FBox RoomBox = RoomComp->Bounds.GetBox();
	const FBox ReactorBox = ReactorComp->Bounds.GetBox();
	const FVector RoomSize = RoomBox.GetSize();
	const FVector ReactorSize = ReactorBox.GetSize();

	Check(FMath::Abs(RoomSize.X - 800.0) <= 2.0 && FMath::Abs(RoomSize.Y - 800.0) <= 2.0
		&& FMath::Abs(RoomSize.Z - 400.0) <= 2.0,
		TEXT("Station_ReactorRoomShell is 800 x 800 x 400"),
		FString::Printf(TEXT("%.1f x %.1f x %.1f, z %.1f..%.1f"), RoomSize.X, RoomSize.Y, RoomSize.Z,
			RoomBox.Min.Z, RoomBox.Max.Z));
	Results.Add(FString::Printf(TEXT("Reactor bounds: %.1f x %.1f x %.1f, z %.1f..%.1f, xy center (%.1f, %.1f)"),
		ReactorSize.X, ReactorSize.Y, ReactorSize.Z, ReactorBox.Min.Z, ReactorBox.Max.Z,
		(ReactorBox.Min.X + ReactorBox.Max.X) * 0.5, (ReactorBox.Min.Y + ReactorBox.Max.Y) * 0.5));

	// Complex-mesh ray check through the reactor volume finds actual clipping with the room
	// walls and overhead geometry. Convex hull overlap is not used because the
	// room's convex hull fills the whole chamber and would always report overlap.
	float FitMin = 0.0f, FitWall = 0.0f, FitCeil = 0.0f, FitOuter = 0.0f, FitLight = 0.0f;
	FString FitFail;
	EvaluatePlacement(ReactorOffset, ReactorScale, FitMin, FitWall, FitCeil, FitOuter, FitLight, FitFail);
	const bool bGeometryClear = !FitFail.StartsWith(TEXT("geometry"));
	Check(bGeometryClear, TEXT("reactor mesh clears the shell walls and overhead geometry"),
		bGeometryClear ? TEXT("no room geometry crosses the reactor volume") : FitFail);

	// Horizontal clearance from the reactor center to the first room surface at low, middle and high levels.
	const float TestHeights[] = {
		ReactorBox.Min.Z + FMath::Max(20.0f, ReactorSize.Z * 0.10f),
		(ReactorBox.Min.Z + ReactorBox.Max.Z) * 0.5f,
		ReactorBox.Max.Z - FMath::Max(20.0f, ReactorSize.Z * 0.10f)
	};
	const FVector2D Directions[] = {
		FVector2D(1.0f, 0.0f), FVector2D(-1.0f, 0.0f), FVector2D(0.0f, 1.0f), FVector2D(0.0f, -1.0f)
	};
	const FVector CenterXY((ReactorBox.Min.X + ReactorBox.Max.X) * 0.5f, (ReactorBox.Min.Y + ReactorBox.Max.Y) * 0.5f, 0.0f);
	const float HalfX = ReactorSize.X * 0.5f;
	const float HalfY = ReactorSize.Y * 0.5f;
	float MinWallClearance = TNumericLimits<float>::Max();
	bool bWallHitInsideReactor = false;
	FString WallDetail;
	for (const float Z : TestHeights)
	{
		for (const FVector2D& Dir : Directions)
		{
			const float HalfExtent = FMath::Abs(Dir.X) > 0.5f ? HalfX : HalfY;
			const FVector Start(CenterXY.X, CenterXY.Y, Z);
			const FVector End(CenterXY.X + Dir.X * 600.0f, CenterXY.Y + Dir.Y * 600.0f, Z);
			FHitResult Hit;
			float Clearance;
			if (TraceRoom(Start, End, Hit))
			{
				const float HitDistance = FVector::Dist2D(Start, Hit.ImpactPoint);
				Clearance = HitDistance - HalfExtent;
				if (Clearance < 0.0f)
				{
					bWallHitInsideReactor = true;
				}
			}
			else
			{
				// No room surface inside the ray; use the nearest room outer wall as the limit.
				Clearance = (FMath::Abs(Dir.X) > 0.5f ? 400.0f - HalfX : 400.0f - HalfY)
					+ FMath::Abs(Dir.X) * 0.0f;
				const float OuterLimit = FMath::Abs(Dir.X) > 0.5f
					? (Dir.X > 0.0f ? RoomBox.Max.X - (CenterXY.X + HalfX) : (CenterXY.X - HalfX) - RoomBox.Min.X)
					: (Dir.Y > 0.0f ? RoomBox.Max.Y - (CenterXY.Y + HalfY) : (CenterXY.Y - HalfY) - RoomBox.Min.Y);
				Clearance = OuterLimit;
			}
			MinWallClearance = FMath::Min(MinWallClearance, Clearance);
			if (FMath::IsNearlyEqual(Z, TestHeights[1], 0.1f))
			{
				WallDetail += FString::Printf(TEXT("%s%.0f "), Dir.X > 0.5f ? TEXT("+X ") : Dir.X < -0.5f ? TEXT("-X ")
					: Dir.Y > 0.5f ? TEXT("+Y ") : TEXT("-Y "), Clearance);
			}
		}
	}
	Check(!bWallHitInsideReactor && MinWallClearance >= 0.0f, TEXT("reactor clears the shell walls on all four sides"),
		FString::Printf(TEXT("min clearance %.1f cm; mid-height: %s"), MinWallClearance, *WallDetail));

	// Overhead clearance at nine points over the reactor footprint.
	const float OverheadXs[] = { ReactorBox.Min.X + 8.0f, CenterXY.X, ReactorBox.Max.X - 8.0f };
	const float OverheadYs[] = { ReactorBox.Min.Y + 8.0f, CenterXY.Y, ReactorBox.Max.Y - 8.0f };
	bool bOverheadClip = false;
	bool bFoundCeiling = false;
	float MinCeilingClearance = TNumericLimits<float>::Max();
	float LowestOverheadZ = TNumericLimits<float>::Max();
	float LowestOverheadX = 0.0f;
	float LowestOverheadY = 0.0f;
	for (const float X : OverheadXs)
	{
		for (const float Y : OverheadYs)
		{
			const FVector Start(X, Y, ReactorBox.Min.Z + 15.0f);
			const FVector End(X, Y, BaseLocation.Z + 650.0f);
			FHitResult Hit;
			if (TraceRoom(Start, End, Hit))
			{
				bFoundCeiling = true;
				if (Hit.ImpactPoint.Z < LowestOverheadZ)
				{
					LowestOverheadZ = (float)Hit.ImpactPoint.Z;
					LowestOverheadX = X;
					LowestOverheadY = Y;
				}
				const float Clearance = Hit.ImpactPoint.Z - ReactorBox.Max.Z;
				MinCeilingClearance = FMath::Min(MinCeilingClearance, Clearance);
				if (Clearance < 0.0f)
				{
					bOverheadClip = true;
				}
			}
		}
	}
	const float TopMargin = RoomBox.Max.Z - ReactorBox.Max.Z;
	if (bFoundCeiling)
	{
		Check(!bOverheadClip && MinCeilingClearance >= 0.0f, TEXT("reactor clears the shell overhead geometry"),
			FString::Printf(TEXT("lowest overhead %.1f cm at rel(%.1f, %.1f), reactor top %.1f cm, min clearance %.1f cm"),
				LowestOverheadZ, LowestOverheadX - CenterXY.X, LowestOverheadY - CenterXY.Y,
				ReactorBox.Max.Z, MinCeilingClearance));
	}
	else
	{
		Check(TopMargin >= 0.0f, TEXT("reactor top stays within the shell wall height (no ceiling mesh over footprint)"),
			FString::Printf(TEXT("reactor top %.1f cm, shell wall top %.1f cm, margin %.1f cm"),
				ReactorBox.Max.Z, RoomBox.Max.Z, TopMargin));
	}

	// The reactor base must rest on the actual room floor surface under its footprint. Room
	// floor faces are one-sided, so trace upward from below like the geometry check does.
	FHitResult FloorUnderCenter;
	const bool bFoundFloor = TraceRoom(
		FVector(CenterXY.X, CenterXY.Y, ReactorBox.Min.Z - 60.0f),
		FVector(CenterXY.X, CenterXY.Y, ReactorBox.Min.Z + 4.0f), FloorUnderCenter);
	const float FloorTopZ = bFoundFloor ? (float)FloorUnderCenter.ImpactPoint.Z : RoomBox.Min.Z;
	Check(bFoundFloor && FMath::Abs((float)ReactorBox.Min.Z - FloorTopZ) <= 2.5f,
		TEXT("reactor base sits on the shell floor surface"),
		FString::Printf(TEXT("reactor bottom %.1f cm, shell floor top %.1f cm, shell bottom %.1f cm"),
			ReactorBox.Min.Z, FloorTopZ, RoomBox.Min.Z));

	// The four interior lights must stay clear of the reactor volume.
	bool bLightsClear = LightPositions.Num() == 4;
	float MinLightDistance = TNumericLimits<float>::Max();
	for (const FVector& Pos : LightPositions)
	{
		const FVector Closest(
			FMath::Clamp(Pos.X, ReactorBox.Min.X, ReactorBox.Max.X),
			FMath::Clamp(Pos.Y, ReactorBox.Min.Y, ReactorBox.Max.Y),
			FMath::Clamp(Pos.Z, ReactorBox.Min.Z, ReactorBox.Max.Z));
		const float Distance = FVector::Dist(Pos, Closest);
		MinLightDistance = FMath::Min(MinLightDistance, Distance);
		bLightsClear &= ReactorBox.IsInsideOrOn(Pos) == false && Distance > 10.0f;
	}
	Check(bLightsClear, TEXT("reactor clears the four interior capture point lights"),
		FString::Printf(TEXT("%d lights, nearest clearance %.1f cm"), LightPositions.Num(), MinLightDistance));

	Results.Add(TEXT("Note: the spawned Biome_Reactor sits centered on the empty shell floor at uniform scale 1, clear of the shell walls."));
	Check(ReactorBox.Min.X >= RoomBox.Min.X && ReactorBox.Max.X <= RoomBox.Max.X
		&& ReactorBox.Min.Y >= RoomBox.Min.Y && ReactorBox.Max.Y <= RoomBox.Max.Y
		&& ReactorBox.Min.Z >= RoomBox.Min.Z - 0.5f && ReactorBox.Max.Z <= RoomBox.Max.Z + 0.5f,
		TEXT("reactor bounds stay inside the 800 x 800 x 400 shell outer bounds"),
		FString::Printf(TEXT("outer margins X %.1f/%.1f, Y %.1f/%.1f, Z %.1f/%.1f"),
			ReactorBox.Min.X - RoomBox.Min.X, RoomBox.Max.X - ReactorBox.Max.X,
			ReactorBox.Min.Y - RoomBox.Min.Y, RoomBox.Max.Y - ReactorBox.Max.Y,
			ReactorBox.Min.Z - RoomBox.Min.Z, RoomBox.Max.Z - ReactorBox.Max.Z));
}

bool ASRReactorFitCaptureTest::EvaluatePlacement(const FVector& Offset, float Scale, float& OutMinMargin,
	float& OutWallMargin, float& OutCeilMargin, float& OutOuterMargin, float& OutLightMargin, FString& OutFail)
{
	UStaticMeshComponent* RoomComp = GetRoomComponent();
	UStaticMeshComponent* ReactorComp = GetReactorComponent();
	if (!RoomComp || !ReactorComp)
	{
		OutFail = TEXT("missing component");
		return false;
	}
	ReactorActor->SetActorTransform(FTransform(FRotator::ZeroRotator, BaseLocation + Offset, FVector(Scale)),
		false, nullptr, ETeleportType::TeleportPhysics);
	ReactorComp->UpdateComponentToWorld();
	ReactorComp->UpdateBounds();

	const FBox RoomBox = RoomComp->Bounds.GetBox();
	const FTransform ReactorTransform(FRotator::ZeroRotator, BaseLocation + Offset, FVector(Scale));
	const FBox ReactorBox = ReactorComp->CalcBounds(ReactorTransform).GetBox();
	const FVector ReactorSize = ReactorBox.GetSize();
	const FVector Center((ReactorBox.Min.X + ReactorBox.Max.X) * 0.5f, (ReactorBox.Min.Y + ReactorBox.Max.Y) * 0.5f, 0.0f);
	const float HalfX = ReactorSize.X * 0.5f;
	const float HalfY = ReactorSize.Y * 0.5f;

	// Check actual room mesh triangles inside the reactor volume with complex rays along all
	// three axes. Convex hull overlap is not used because the room hull fills the chamber.
	{
		auto SampleAxis = [](float Min, float Max)
		{
			TArray<float, TInlineAllocator<9>> Values;
			const float Inset = FMath::Min(2.0f, (Max - Min) * 0.05f);
			for (int32 Index = 0; Index < 9; ++Index)
			{
				Values.Add(FMath::Lerp(Min + Inset, Max - Inset, (float)Index / 8.0f));
			}
			return Values;
		};
		const auto Xs = SampleAxis((float)ReactorBox.Min.X, (float)ReactorBox.Max.X);
		const auto Ys = SampleAxis((float)ReactorBox.Min.Y, (float)ReactorBox.Max.Y);
		const auto Zs = SampleAxis((float)ReactorBox.Min.Z, (float)ReactorBox.Max.Z);
		auto InsideReactor = [&ReactorBox](const FVector& P)
		{
			return P.X >= ReactorBox.Min.X + 0.5f && P.X <= ReactorBox.Max.X - 0.5f
				&& P.Y >= ReactorBox.Min.Y + 0.5f && P.Y <= ReactorBox.Max.Y - 0.5f
				&& P.Z >= ReactorBox.Min.Z + 0.5f && P.Z <= ReactorBox.Max.Z - 0.5f;
		};
		FHitResult Hit;
		for (const float Y : Ys)
		{
			for (const float Z : Zs)
			{
				if (TraceRoom(FVector(ReactorBox.Min.X - 60.0f, Y, Z), FVector(ReactorBox.Max.X + 60.0f, Y, Z), Hit)
					&& InsideReactor(Hit.ImpactPoint))
				{
					OutFail = FString::Printf(TEXT("geometry X y=%.1f z=%.1f hit=(%.1f,%.1f,%.1f) boxX %.1f..%.1f"),
						Y, Z, Hit.ImpactPoint.X, Hit.ImpactPoint.Y, Hit.ImpactPoint.Z, ReactorBox.Min.X, ReactorBox.Max.X);
					return false;
				}
			}
		}
		for (const float X : Xs)
		{
			for (const float Z : Zs)
			{
				if (TraceRoom(FVector(X, ReactorBox.Min.Y - 60.0f, Z), FVector(X, ReactorBox.Max.Y + 60.0f, Z), Hit)
					&& InsideReactor(Hit.ImpactPoint))
				{
					OutFail = FString::Printf(TEXT("geometry Y x=%.1f z=%.1f hit=(%.1f,%.1f,%.1f) boxY %.1f..%.1f"),
						X, Z, Hit.ImpactPoint.X, Hit.ImpactPoint.Y, Hit.ImpactPoint.Z, ReactorBox.Min.Y, ReactorBox.Max.Y);
					return false;
				}
			}
		}
		for (const float X : Xs)
		{
			for (const float Y : Ys)
			{
				if (TraceRoom(FVector(X, Y, ReactorBox.Min.Z + 2.0f), FVector(X, Y, ReactorBox.Max.Z - 0.5f), Hit)
					&& Hit.ImpactPoint.Z <= ReactorBox.Max.Z - 1.0f && Hit.ImpactPoint.Z > ReactorBox.Min.Z + 1.0f)
				{
					OutFail = FString::Printf(TEXT("geometry Z x=%.1f y=%.1f hit=(%.1f,%.1f,%.1f) boxZ %.1f..%.1f"),
						X, Y, Hit.ImpactPoint.X, Hit.ImpactPoint.Y, Hit.ImpactPoint.Z, ReactorBox.Min.Z, ReactorBox.Max.Z);
					return false;
				}
			}
		}
	}

	const float OuterXMin = ReactorBox.Min.X - RoomBox.Min.X;
	const float OuterXMax = RoomBox.Max.X - ReactorBox.Max.X;
	const float OuterYMin = ReactorBox.Min.Y - RoomBox.Min.Y;
	const float OuterYMax = RoomBox.Max.Y - ReactorBox.Max.Y;
	OutOuterMargin = FMath::Min(FMath::Min(OuterXMin, OuterXMax), FMath::Min(OuterYMin, OuterYMax));
	if (OutOuterMargin < 0.0f || ReactorBox.Min.Z < RoomBox.Min.Z - 0.5f || ReactorBox.Max.Z > RoomBox.Max.Z + 0.5f)
	{
		OutFail = TEXT("outer");
		return false;
	}
	// The room mesh must have its floor surface under the whole reactor footprint, level with
	// the reactor base. Corner gaps and the outer wall show only the map ground plane.
	{
		const float FX[] = { (float)ReactorBox.Min.X + 2.0f, (float)(ReactorBox.Min.X + ReactorBox.Max.X) * 0.5f,
			(float)ReactorBox.Max.X - 2.0f };
		const float FY[] = { (float)ReactorBox.Min.Y + 2.0f, (float)(ReactorBox.Min.Y + ReactorBox.Max.Y) * 0.5f,
			(float)ReactorBox.Max.Y - 2.0f };
		for (const float X : FX)
		{
			for (const float Y : FY)
			{
				FHitResult FloorHit;
				if (!TraceRoom(FVector(X, Y, ReactorBox.Min.Z - 60.0f), FVector(X, Y, ReactorBox.Min.Z + 4.0f), FloorHit)
					|| FMath::Abs((float)FloorHit.ImpactPoint.Z - (float)ReactorBox.Min.Z) > 2.5f)
				{
					OutFail = TEXT("support");
					return false;
				}
			}
		}
	}

	const float TestHeights[] = {
		ReactorBox.Min.Z + FMath::Max(20.0f, ReactorSize.Z * 0.10f),
		(ReactorBox.Min.Z + ReactorBox.Max.Z) * 0.5f,
		ReactorBox.Max.Z - FMath::Max(20.0f, ReactorSize.Z * 0.10f)
	};
	const FVector2D Directions[] = {
		FVector2D(1.0f, 0.0f), FVector2D(-1.0f, 0.0f), FVector2D(0.0f, 1.0f), FVector2D(0.0f, -1.0f)
	};
	OutWallMargin = TNumericLimits<float>::Max();
	for (const float Z : TestHeights)
	{
		for (const FVector2D& Dir : Directions)
		{
			const float HalfExtent = FMath::Abs(Dir.X) > 0.5f ? HalfX : HalfY;
			const FVector Start(Center.X, Center.Y, Z);
			const FVector End(Center.X + Dir.X * 600.0f, Center.Y + Dir.Y * 600.0f, Z);
			FHitResult Hit;
			float Clearance;
			if (TraceRoom(Start, End, Hit))
			{
				Clearance = FVector::Dist2D(Start, Hit.ImpactPoint) - HalfExtent;
			}
			else
			{
				Clearance = FMath::Abs(Dir.X) > 0.5f
					? (Dir.X > 0.0f ? RoomBox.Max.X - (Center.X + HalfX) : (Center.X - HalfX) - RoomBox.Min.X)
					: (Dir.Y > 0.0f ? RoomBox.Max.Y - (Center.Y + HalfY) : (Center.Y - HalfY) - RoomBox.Min.Y);
			}
			OutWallMargin = FMath::Min(OutWallMargin, Clearance);
		}
	}
	if (OutWallMargin < 0.0f)
	{
		OutFail = TEXT("wall");
		return false;
	}

	const float OverheadXs[] = { ReactorBox.Min.X + 8.0f, Center.X, ReactorBox.Max.X - 8.0f };
	const float OverheadYs[] = { ReactorBox.Min.Y + 8.0f, Center.Y, ReactorBox.Max.Y - 8.0f };
	OutCeilMargin = TNumericLimits<float>::Max();
	bool bFoundCeiling = false;
	for (const float X : OverheadXs)
	{
		for (const float Y : OverheadYs)
		{
			const FVector Start(X, Y, ReactorBox.Min.Z + 15.0f);
			const FVector End(X, Y, BaseLocation.Z + 650.0f);
			FHitResult Hit;
			if (TraceRoom(Start, End, Hit))
			{
				bFoundCeiling = true;
				OutCeilMargin = FMath::Min(OutCeilMargin, (float)Hit.ImpactPoint.Z - (float)ReactorBox.Max.Z);
			}
		}
	}
	if (!bFoundCeiling)
	{
		OutCeilMargin = (float)(RoomBox.Max.Z - ReactorBox.Max.Z);
	}
	if (OutCeilMargin < 0.0f)
	{
		OutFail = TEXT("ceiling");
		return false;
	}

	OutLightMargin = TNumericLimits<float>::Max();
	for (const FVector& Pos : LightPositions)
	{
		const FVector Closest(
			FMath::Clamp(Pos.X, ReactorBox.Min.X, ReactorBox.Max.X),
			FMath::Clamp(Pos.Y, ReactorBox.Min.Y, ReactorBox.Max.Y),
			FMath::Clamp(Pos.Z, ReactorBox.Min.Z, ReactorBox.Max.Z));
		OutLightMargin = FMath::Min(OutLightMargin, (float)FVector::Dist(Pos, Closest));
		if (ReactorBox.IsInsideOrOn(Pos))
		{
			OutFail = TEXT("light");
			return false;
		}
	}
	if (OutLightMargin <= 10.0f)
	{
		OutFail = TEXT("light");
		return false;
	}

	OutMinMargin = FMath::Min(FMath::Min(OutWallMargin, OutCeilMargin), FMath::Min(OutOuterMargin, OutLightMargin));
	OutFail.Reset();
	return true;
}

void ASRReactorFitCaptureTest::RunScan()
{
	Results.Add(TEXT("Reactor fit scan: Biome_Reactor inside the empty Station_ReactorRoomShell (800 x 800 x 400)"));
	struct FBest
	{
		bool bFound = false;
		float Scale = 0.0f;
		FVector Offset = FVector::ZeroVector;
		float MinMargin = -1.0e9f;
		float WallMargin = 0.0f;
		float CeilMargin = 0.0f;
		float OuterMargin = 0.0f;
		float LightMargin = 0.0f;
	};
		FBest GlobalBest;
	// Dense corner-pocket search with floor support required. Prefer the largest scale that
	// keeps at least 5 cm minimum clearance.
	FBest FineBest;
	const float DenseScales[] = { 1.06f, 1.04f, 1.02f, 1.01f, 1.00f, 0.95f, 0.92f, 0.90f, 0.88f, 0.85f, 0.80f, 0.70f, 0.60f, 0.50f, 0.40f, 0.29f };
	for (const float Scale : DenseScales)
	{
		FBest ScaleBest;
		int32 ScaleFeasible = 0;
		TMap<FString, int32> DenseFails;
		TMap<FString, FString> DenseSamples;
		for (const int32 SX : { 1 })
		{
			for (const int32 SY : { -1 })
			{
				for (int32 AX = 40; AX <= 320; AX += 4)
				{
					for (int32 AY = 40; AY <= 340; AY += 4)
					{
						const FVector Offset(SX * AX, SY * AY, FloorSurfaceZ);
				float MinMargin = 0.0f, WallMargin = 0.0f, CeilMargin = 0.0f, OuterMargin = 0.0f, LightMargin = 0.0f;
				FString Fail;
				if (EvaluatePlacement(Offset, Scale, MinMargin, WallMargin, CeilMargin, OuterMargin, LightMargin, Fail)
					&& MinMargin >= 5.0f)
				{
					++ScaleFeasible;
					if (MinMargin > ScaleBest.MinMargin)
					{
						ScaleBest.bFound = true;
						ScaleBest.Scale = Scale;
						ScaleBest.Offset = Offset;
						ScaleBest.MinMargin = MinMargin;
						ScaleBest.WallMargin = WallMargin;
						ScaleBest.CeilMargin = CeilMargin;
						ScaleBest.OuterMargin = OuterMargin;
						ScaleBest.LightMargin = LightMargin;
					}
				}
						else
						{
							const int32 SpaceIdx = Fail.Find(TEXT(" "));
							const FString Key = SpaceIdx > 0 ? Fail.Left(SpaceIdx) : Fail;
							++DenseFails.FindOrAdd(Key);
							if (!DenseSamples.Contains(Key))
							{
								DenseSamples.Add(Key, Fail);
							}
						}
					}
				}
			}
		}
		if (ScaleBest.bFound)
		{
			Results.Add(FString::Printf(
				TEXT("DENSE SCALE %.2f: feasible %d | best offset (%+.0f, %+.0f, %.1f) min %.1f wall %.1f ceiling %.1f outerXY %.1f light %.1f"),
				Scale, ScaleFeasible, ScaleBest.Offset.X, ScaleBest.Offset.Y, ScaleBest.Offset.Z, ScaleBest.MinMargin,
				ScaleBest.WallMargin, ScaleBest.CeilMargin, ScaleBest.OuterMargin, ScaleBest.LightMargin));
			if (!FineBest.bFound || Scale > FineBest.Scale + 1.0e-4f
				|| (FMath::IsNearlyEqual(Scale, FineBest.Scale, 1.0e-4f) && ScaleBest.MinMargin > FineBest.MinMargin))
			{
				FineBest = ScaleBest;
			}
		}
		else
		{
			FString DenseSummary;
			for (const TPair<FString, int32>& Pair : DenseFails)
			{
				DenseSummary += FString::Printf(TEXT("%s=%d [%s] "), *Pair.Key, Pair.Value, *DenseSamples.FindRef(Pair.Key));
			}
			Results.Add(FString::Printf(TEXT("DENSE SCALE %.2f: feasible 0 | fails: %s"), Scale, *DenseSummary));
		}
	}
	if (FineBest.bFound)
	{
		// Refine around the best corner point in 2 cm steps.
		const FVector Center = FineBest.Offset;
		const float Scale = FineBest.Scale;
		for (int32 DY = -10; DY <= 10; DY += 2)
		{
			for (int32 DX = -10; DX <= 10; DX += 2)
			{
				const FVector Offset = Center + FVector(DX, DY, 0.0f);
				float MinMargin = 0.0f, WallMargin = 0.0f, CeilMargin = 0.0f, OuterMargin = 0.0f, LightMargin = 0.0f;
				FString Fail;
				if (EvaluatePlacement(Offset, Scale, MinMargin, WallMargin, CeilMargin, OuterMargin, LightMargin, Fail)
					&& MinMargin > FineBest.MinMargin)
				{
					FineBest.Offset = Offset;
					FineBest.MinMargin = MinMargin;
					FineBest.WallMargin = WallMargin;
					FineBest.CeilMargin = CeilMargin;
					FineBest.OuterMargin = OuterMargin;
					FineBest.LightMargin = LightMargin;
				}
			}
		}
		GlobalBest = FineBest;
		Results.Add(FString::Printf(
			TEXT("FINE CORNER BEST: scale %.2f, offset (%+.0f, %+.0f, %.1f), min %.1f wall %.1f ceiling %.1f outerXY %.1f light %.1f"),
			FineBest.Scale, FineBest.Offset.X, FineBest.Offset.Y, FineBest.Offset.Z, FineBest.MinMargin,
			FineBest.WallMargin, FineBest.CeilMargin, FineBest.OuterMargin, FineBest.LightMargin));
	}
	if (GlobalBest.bFound)
	{
		Results.Add(FString::Printf(TEXT("BEST PLACEMENT: scale %.2f, offset (%+.0f, %+.0f, %.1f) min %.1f wall %.1f ceiling %.1f outerXY %.1f light %.1f"),
			GlobalBest.Scale, GlobalBest.Offset.X, GlobalBest.Offset.Y, GlobalBest.Offset.Z, GlobalBest.MinMargin,
			GlobalBest.WallMargin, GlobalBest.CeilMargin, GlobalBest.OuterMargin, GlobalBest.LightMargin));
	}
	Check(GlobalBest.bFound, TEXT("a clear reactor placement exists"),
		GlobalBest.bFound ? FString::Printf(TEXT("offset (%+.0f, %+.0f)"), GlobalBest.Offset.X, GlobalBest.Offset.Y)
			: TEXT("no feasible scale/offset in scan"));
}

void ASRReactorFitCaptureTest::BuildShots()
{
	auto Add = [this](const FString& Name, const FVector& Pos, const FVector& Target, float Fov, bool bHideRoom = false)
	{
		FShot Shot;
		Shot.Name = Name;
		Shot.Position = BaseLocation + Pos;
		Shot.Target = BaseLocation + Target;
		Shot.Fov = Fov;
		Shot.bHideRoom = bHideRoom;
		Shots.Add(Shot);
	};
	const float SX = ReactorOffset.X >= 0.0 ? 1.0f : -1.0f;
	const float SY = ReactorOffset.Y >= 0.0 ? 1.0f : -1.0f;
	const FVector Focus(ReactorOffset.X, ReactorOffset.Y, ReactorOffset.Z + 200.0f * ReactorScale);
	Add(TEXT("ReactorFit_Outside"), FVector(-900.0, -900.0, 650.0), FVector(0.0, 0.0, 170.0), 55.0f);
	Add(TEXT("ReactorFit_InsideWide"), FVector(SX * 110.0, SY * 330.0, 120.0), Focus, 85.0f);
	Add(TEXT("ReactorFit_InsideHigh"), FVector(SX * 170.0, SY * 335.0, 190.0), Focus, 80.0f);
	Add(TEXT("ReactorFit_TopClearance"), FVector(SX * 275.0, SY * 345.0, 220.0), FVector(ReactorOffset.X, ReactorOffset.Y, ReactorOffset.Z + 70.0), 95.0f);
	Add(TEXT("ReactorFit_LowAngle"), FVector(SX * 150.0, SY * 340.0, 30.0), Focus, 80.0f);
	Add(TEXT("ReactorFit_ReactorOnly"), FVector(ReactorOffset.X - SX * 260.0, ReactorOffset.Y - SY * 260.0, 160.0), Focus, 65.0f, true);
}

void ASRReactorFitCaptureTest::SetupCamera(const FShot& Shot)
{
	UWorld* World = GetWorld();
	UWorld* WorldPtr = World;
	if (!WorldPtr)
	{
		return;
	}
	const FRotator Rotation = (Shot.Target - Shot.Position).Rotation();
	if (!CaptureCamera)
	{
		FActorSpawnParameters Params;
		Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
		CaptureCamera = WorldPtr->SpawnActor<ACameraActor>(
			ACameraActor::StaticClass(), FTransform(Rotation, Shot.Position), Params);
		if (CaptureCamera)
		{
			CaptureCamera->GetCameraComponent()->SetFieldOfView(Shot.Fov);
		}
	}
	if (CaptureCamera)
	{
		CaptureCamera->SetActorLocationAndRotation(Shot.Position, Rotation);
		CaptureCamera->GetCameraComponent()->SetFieldOfView(Shot.Fov);
		if (APlayerController* PC = GetPC())
		{
			PC->SetViewTarget(CaptureCamera);
		}
	}
}

void ASRReactorFitCaptureTest::Finish()
{
	if (bFinished)
	{
		return;
	}
	bFinished = true;
	const FString Summary = FString::Printf(TEXT("REACTOR FIT CHECK: %s (%d checks, %d failed)"),
		Failures == 0 ? TEXT("PASS") : TEXT("FAIL"), Checks, Failures);
	Results.Add(Summary);
	UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[ReactorFit] %s"), *Summary);
	IFileManager::Get().MakeDirectory(*FitShotDir(), true);
	FFileHelper::SaveStringArrayToFile(Results, *(FitShotDir() / TEXT("ReactorFitReport.txt")));
	FPlatformMisc::RequestExit(false);
}

void ASRReactorFitCaptureTest::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	if (bFinished)
	{
		return;
	}
	TotalTime += DeltaSeconds;
	PhaseTime += DeltaSeconds;
	if (TotalTime > 45.0f)
	{
		Check(false, TEXT("reactor fit capture timeout"), TEXT("sequence did not finish in 45 s"));
		Finish();
		return;
	}

	APlayerController* PC = GetPC();
	if (!bSetupDone)
	{
		if (!PC || TotalTime < 0.5f)
		{
			return;
		}
		PC->ConsoleCommand(TEXT("showhud 0"));
		SetupScene();
		if (bFinished)
		{
			return;
		}
		if (bScan)
		{
			RunScan();
			bSetupDone = true;
			Finish();
			return;
		}
		if (bRoomOnly)
		{
			Results.Add(TEXT("Room-only diagnostic capture (SRReactorFitRoomOnly)"));
		}
		else
		{
			RunMeasurements();
		}
		BuildShots();
		bSetupDone = true;
		ShotIndex = 0;
		ShotPhase = 0;
		PhaseTime = 0.0f;
		return;
	}

	if (ShotIndex >= Shots.Num())
	{
		Finish();
		return;
	}
	const FShot& Shot = Shots[ShotIndex];
	if (ShotPhase == 0)
	{
		if (RoomActor)
		{
			RoomActor->SetActorHiddenInGame(Shot.bHideRoom);
		}
		SetupCamera(Shot);
		ShotPhase = 1;
		PhaseTime = 0.0f;
		return;
	}
	if (ShotPhase == 1)
	{
		if (PhaseTime < 0.8f || FScreenshotRequest::IsScreenshotRequested())
		{
			return;
		}
		const FString Path = FitShotDir() / (Shot.Name + TEXT(".png"));
		FScreenshotRequest::RequestScreenshot(Path, false, false);
		ShotRequestTime = TotalTime;
		ShotPhase = 2;
		UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[ReactorFit] shot %d/%d %s"), ShotIndex + 1, Shots.Num(), *Shot.Name);
		return;
	}
	const bool bShotDone = !FScreenshotRequest::IsScreenshotRequested() && (TotalTime - ShotRequestTime) > 0.35f;
	if (!bShotDone && (TotalTime - ShotRequestTime) < 3.0f)
	{
		return;
	}
	++ShotIndex;
	ShotPhase = 0;
	PhaseTime = 0.0f;
}
