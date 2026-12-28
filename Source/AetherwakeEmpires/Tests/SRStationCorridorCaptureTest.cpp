#include "Tests/SRStationCorridorCaptureTest.h"

#include "AetherwakeEmpires.h"
#include "Camera/CameraActor.h"
#include "Camera/CameraComponent.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/GameViewportClient.h"
#include "Engine/StaticMesh.h"
#include "Engine/Texture2D.h"
#include "Materials/Material.h"
#include "Materials/MaterialInterface.h"
#include "Materials/MaterialInstance.h"
#include "StaticMeshResources.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerController.h"
#include "Kismet/GameplayStatics.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformMisc.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Player/SRMarineCharacter.h"
#include "Station/SRStationGenerator.h"
#include "Station/SRStationAudioComponent.h"
#include "Station/SRStationLayout.h"
#include "UnrealClient.h"

namespace
{
	const TCHAR* VisualMeshName = TEXT("SM_Env_Station_CorridorStraight");
	constexpr float VisualScale = 1.0f;
	constexpr float SegmentSizeCm = 500.0f;
	constexpr float KitFloorShellCm = 15.0f;
	constexpr float ExpectedVisualZ = -KitFloorShellCm * VisualScale;
	constexpr float ExpectedVisualFloorTopZ = 0.0f;

	bool IsCorporateCapture()
	{
		static const bool bCorporate = FParse::Param(FCommandLine::Get(), TEXT("SRStationCorporateCapture"));
		return bCorporate;
	}

	bool IsLightingCapture()
	{
		static const bool bLighting = FParse::Param(FCommandLine::Get(), TEXT("SRStationLightingCapture"));
		return bLighting;
	}

	FString CorridorShotDir()
	{
		const TCHAR* DirName = IsLightingCapture() ? TEXT("StationLightingShots")
			: (IsCorporateCapture() ? TEXT("StationCorporateShots") : TEXT("StationCorridorShots"));
		return FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / DirName);
	}

	constexpr int32 OpenPlusY = 1;
	constexpr int32 OpenPlusX = 2;
	constexpr int32 OpenMinusY = 4;
	constexpr int32 OpenMinusX = 8;

	int32 LogicalOpeningMaskForCell(const SRStation::FLayout& Layout, const TSet<FIntPoint>& CorridorCells,
		const TSet<FIntPoint>& DoorCells, const FIntPoint& Cell)
	{
		auto Open = [&CorridorCells, &DoorCells, &Cell](const FIntPoint& Delta)
		{
			const FIntPoint Neighbor = Cell + Delta;
			return CorridorCells.Contains(Neighbor) || DoorCells.Contains(Neighbor);
		};
		int32 Mask = 0;
		Mask |= Open(FIntPoint(0, 1)) ? OpenPlusY : 0;
		Mask |= Open(FIntPoint(1, 0)) ? OpenPlusX : 0;
		Mask |= Open(FIntPoint(0, -1)) ? OpenMinusY : 0;
		Mask |= Open(FIntPoint(-1, 0)) ? OpenMinusX : 0;
		return Mask;
	}

	void BuildCellSets(const SRStation::FLayout& Layout, TSet<FIntPoint>& CorridorCells, TSet<FIntPoint>& DoorCells)
	{
		for (const SRStation::FCorridor& Corridor : Layout.Corridors)
		{
			TArray<FIntPoint> Cells;
			SRStation::CorridorCells(Corridor, Cells);
			for (const FIntPoint& Cell : Cells)
			{
				CorridorCells.Add(Cell);
			}
		}
		for (const SRStation::FRoom& Room : Layout.Rooms)
		{
			for (const SRStation::FGridRect& Door : Room.Doors)
			{
				for (int32 Y = Door.Min.Y; Y <= Door.Max.Y; ++Y)
				{
					for (int32 X = Door.Min.X; X <= Door.Max.X; ++X)
					{
						DoorCells.Add(FIntPoint(X, Y));
					}
				}
			}
		}
	}

	FString PortalMaskText(int32 Mask)
	{
		TArray<FString> Parts;
		if (Mask & OpenPlusX) { Parts.Add(TEXT("+X")); }
		if (Mask & OpenMinusX) { Parts.Add(TEXT("-X")); }
		if (Mask & OpenPlusY) { Parts.Add(TEXT("+Y")); }
		if (Mask & OpenMinusY) { Parts.Add(TEXT("-Y")); }
		return Parts.Num() > 0 ? FString::Join(Parts, TEXT(" ")) : FString(TEXT("none"));
	}

	/** A straight or airlock mesh opens at both ends, so a one-open dead-end cell still shows two portals. */
	int32 VisualMeshOpeningMask(int32 LogicalMask)
	{
		if (FMath::CountBits(static_cast<uint32>(LogicalMask)) == 1)
		{
			if (LogicalMask & OpenPlusX) { return LogicalMask | OpenMinusX; }
			if (LogicalMask & OpenMinusX) { return LogicalMask | OpenPlusX; }
			if (LogicalMask & OpenPlusY) { return LogicalMask | OpenMinusY; }
			if (LogicalMask & OpenMinusY) { return LogicalMask | OpenPlusY; }
		}
		return LogicalMask;
	}

	enum class EPortalShape
	{
		Straight,
		Corner,
		Tee,
		Cross
	};

	EPortalShape PortalShape(int32 Mask)
	{
		const int32 Count = FMath::CountBits(static_cast<uint32>(Mask));
		if (Count == 4) { return EPortalShape::Cross; }
		if (Count == 3) { return EPortalShape::Tee; }
		if (Count == 2 && Mask != (OpenPlusY | OpenMinusY) && Mask != (OpenPlusX | OpenMinusX))
		{
			return EPortalShape::Corner;
		}
		return EPortalShape::Straight;
	}

	void CountPortalShape(EPortalShape Shape, int32& Straight, int32& Corner, int32& Tee, int32& Cross)
	{
		if (Shape == EPortalShape::Cross) { ++Cross; }
		else if (Shape == EPortalShape::Tee) { ++Tee; }
		else if (Shape == EPortalShape::Corner) { ++Corner; }
		else { ++Straight; }
	}

	struct FMeshPortalInfo
	{
		bool bGeometryOk = false;
		int32 LocalMask = 0;
		int32 VertexCount = 0;
		int32 TriangleCount = 0;
		FString Error;
	};

	bool RaySegmentHitsMesh(const TArray<FVector>& Vertices, const TArray<uint32>& Indices,
		const FVector& Origin, const FVector& Direction, double MaxDistance)
	{
		for (int32 Index = 0; Index + 2 < Indices.Num(); Index += 3)
		{
			const uint32 IA = Indices[Index];
			const uint32 IB = Indices[Index + 1];
			const uint32 IC = Indices[Index + 2];
			if (IA >= static_cast<uint32>(Vertices.Num()) || IB >= static_cast<uint32>(Vertices.Num())
				|| IC >= static_cast<uint32>(Vertices.Num()))
			{
				continue;
			}
			const FVector& A = Vertices[IA];
			const FVector& B = Vertices[IB];
			const FVector& C = Vertices[IC];
			const FVector E1 = B - A;
			const FVector E2 = C - A;
			const FVector P = FVector::CrossProduct(Direction, E2);
			const double Determinant = FVector::DotProduct(E1, P);
			if (FMath::Abs(Determinant) < 1e-9)
			{
				continue;
			}
			const double InvDeterminant = 1.0 / Determinant;
			const FVector T = Origin - A;
			const double U = FVector::DotProduct(T, P) * InvDeterminant;
			if (U < -1e-5 || U > 1.0 + 1e-5)
			{
				continue;
			}
			const FVector Q = FVector::CrossProduct(T, E1);
			const double V = FVector::DotProduct(Direction, Q) * InvDeterminant;
			if (V < -1e-5 || U + V > 1.0 + 1e-5)
			{
				continue;
			}
			const double Distance = FVector::DotProduct(E2, Q) * InvDeterminant;
			if (Distance > 1e-4 && Distance <= MaxDistance)
			{
				return true;
			}
		}
		return false;
	}

	/** Probe the central opening of one cube face against the imported triangles. */
	bool FaceIsBlocked(const TArray<FVector>& Vertices, const TArray<uint32>& Indices,
		const FBox& Bounds, int32 Axis, int32 Sign)
	{
		const FVector Size = Bounds.GetSize();
		const FVector Center = Bounds.GetCenter();
		const float OtherSize = Axis == 0 ? static_cast<float>(Size.Y) : static_cast<float>(Size.X);
		const float SlabThickness = FMath::Max(30.0f, OtherSize * 0.12f);
		const float StartOutside = 80.0f;
		const double MaxDistance = StartOutside + SlabThickness;
		const float Face = Axis == 0
			? static_cast<float>(Sign > 0 ? Bounds.Max.X : Bounds.Min.X)
			: static_cast<float>(Sign > 0 ? Bounds.Max.Y : Bounds.Min.Y);
		const float LateralCenter = Axis == 0 ? static_cast<float>(Center.Y) : static_cast<float>(Center.X);
		static const float LateralFractions[] = { -0.20f, 0.0f, 0.20f };
		static const float HeightFractions[] = { 0.25f, 0.50f, 0.75f };
		for (const float LateralFraction : LateralFractions)
		{
			for (const float HeightFraction : HeightFractions)
			{
				const float Lateral = LateralCenter + OtherSize * LateralFraction;
				const float Z = static_cast<float>(Bounds.Min.Z + Size.Z * HeightFraction);
				FVector Origin;
				FVector Direction;
				if (Axis == 0)
				{
					Origin = FVector(Face + Sign * StartOutside, Lateral, Z);
					Direction = FVector(-Sign, 0.0, 0.0);
				}
				else
				{
					Origin = FVector(Lateral, Face + Sign * StartOutside, Z);
					Direction = FVector(0.0, -Sign, 0.0);
				}
				if (RaySegmentHitsMesh(Vertices, Indices, Origin, Direction, MaxDistance))
				{
					return true;
				}
			}
		}
		return false;
	}

	FMeshPortalInfo ReadMeshPortals(const UStaticMesh* Mesh)
	{
		FMeshPortalInfo Info;
		if (!Mesh)
		{
			Info.Error = TEXT("mesh missing");
			return Info;
		}
		if (!Mesh->GetRenderData() || Mesh->GetRenderData()->LODResources.Num() == 0)
		{
			Info.Error = TEXT("no LOD0 render data");
			return Info;
		}
		const FStaticMeshLODResources& LOD = Mesh->GetLODForExport(0);
		const FPositionVertexBuffer& VertexBuffer = LOD.VertexBuffers.PositionVertexBuffer;
		const uint32 VertexCount = VertexBuffer.GetNumVertices();
		if (VertexCount == 0)
		{
			Info.Error = TEXT("no vertices");
			return Info;
		}
		TArray<FVector> Vertices;
		Vertices.Reserve(VertexCount);
		FBox Bounds(ForceInit);
		for (uint32 VertexIndex = 0; VertexIndex < VertexCount; ++VertexIndex)
		{
			const FVector3f Position = VertexBuffer.VertexPosition(VertexIndex);
			const FVector Point(Position.X, Position.Y, Position.Z);
			Vertices.Add(Point);
			Bounds += Point;
		}
		const FIndexArrayView Indices = LOD.IndexBuffer.GetArrayView();
		if (Indices.Num() < 3)
		{
			Info.Error = TEXT("no triangles");
			return Info;
		}
		TArray<uint32> Triangles;
		Triangles.Reserve(Indices.Num());
		for (int32 Index = 0; Index < Indices.Num(); ++Index)
		{
			Triangles.Add(Indices[Index]);
		}
		Info.VertexCount = Vertices.Num();
		Info.TriangleCount = Triangles.Num() / 3;
		const FVector Size = Bounds.GetSize();
		if (Size.X < 100.0 || Size.Y < 100.0 || Size.Z < 100.0)
		{
			Info.Error = TEXT("mesh bounds too small");
			return Info;
		}
		if (!FaceIsBlocked(Vertices, Triangles, Bounds, 0, 1)) { Info.LocalMask |= OpenPlusX; }
		if (!FaceIsBlocked(Vertices, Triangles, Bounds, 0, -1)) { Info.LocalMask |= OpenMinusX; }
		if (!FaceIsBlocked(Vertices, Triangles, Bounds, 1, 1)) { Info.LocalMask |= OpenPlusY; }
		if (!FaceIsBlocked(Vertices, Triangles, Bounds, 1, -1)) { Info.LocalMask |= OpenMinusY; }
		Info.bGeometryOk = true;
		return Info;
	}

	double RayMeshNearestDistance(const TArray<FVector>& Vertices, const TArray<uint32>& Indices,
		const FVector& Origin, const FVector& Direction, double MaxDistance)
	{
		double Nearest = MaxDistance + 1.0;
		for (int32 Index = 0; Index + 2 < Indices.Num(); Index += 3)
		{
			const uint32 IA = Indices[Index];
			const uint32 IB = Indices[Index + 1];
			const uint32 IC = Indices[Index + 2];
			if (IA >= static_cast<uint32>(Vertices.Num()) || IB >= static_cast<uint32>(Vertices.Num())
				|| IC >= static_cast<uint32>(Vertices.Num()))
			{
				continue;
			}
			const FVector& A = Vertices[IA];
			const FVector& B = Vertices[IB];
			const FVector& C = Vertices[IC];
			const FVector E1 = B - A;
			const FVector E2 = C - A;
			const FVector P = FVector::CrossProduct(Direction, E2);
			const double Determinant = FVector::DotProduct(E1, P);
			if (FMath::Abs(Determinant) < 1e-9)
			{
				continue;
			}
			const double InvDeterminant = 1.0 / Determinant;
			const FVector T = Origin - A;
			const double U = FVector::DotProduct(T, P) * InvDeterminant;
			if (U < -1e-5 || U > 1.0 + 1e-5)
			{
				continue;
			}
			const FVector Q = FVector::CrossProduct(T, E1);
			const double V = FVector::DotProduct(Direction, Q) * InvDeterminant;
			if (V < -1e-5 || U + V > 1.0 + 1e-5)
			{
				continue;
			}
			const double Distance = FVector::DotProduct(E2, Q) * InvDeterminant;
			if (Distance > 1e-4 && Distance < Nearest)
			{
				Nearest = Distance;
			}
		}
		return Nearest;
	}

	struct FDoorFrameOpeningInfo
	{
		bool bGeometryOk = false;
		float WidthCm = 0.0f;
		float LeftHalfCm = 0.0f;
		float RightHalfCm = 0.0f;
		float WorstHalfErrorCm = 0.0f;
		float HeightCm = 0.0f;
		float WorstHeightErrorCm = 0.0f;
		int32 VertexCount = 0;
		int32 TriangleCount = 0;
		FString Error;
	};

	/** Probe the door-frame LOD0 triangles for the clear opening width and height. */
	FDoorFrameOpeningInfo ReadDoorFrameOpening(const UStaticMesh* Mesh)
	{
		FDoorFrameOpeningInfo Info;
		if (!Mesh)
		{
			Info.Error = TEXT("mesh missing");
			return Info;
		}
		if (!Mesh->GetRenderData() || Mesh->GetRenderData()->LODResources.Num() == 0)
		{
			Info.Error = TEXT("no LOD0 render data");
			return Info;
		}
		const FStaticMeshLODResources& LOD = Mesh->GetLODForExport(0);
		const FPositionVertexBuffer& VertexBuffer = LOD.VertexBuffers.PositionVertexBuffer;
		const uint32 VertexCount = VertexBuffer.GetNumVertices();
		if (VertexCount == 0)
		{
			Info.Error = TEXT("no vertices");
			return Info;
		}
		TArray<FVector> Vertices;
		Vertices.Reserve(VertexCount);
		FBox Bounds(ForceInit);
		for (uint32 VertexIndex = 0; VertexIndex < VertexCount; ++VertexIndex)
		{
			const FVector3f Position = VertexBuffer.VertexPosition(VertexIndex);
			const FVector Point(Position.X, Position.Y, Position.Z);
			Vertices.Add(Point);
			Bounds += Point;
		}
		const FIndexArrayView Indices = LOD.IndexBuffer.GetArrayView();
		if (Indices.Num() < 3)
		{
			Info.Error = TEXT("no triangles");
			return Info;
		}
		TArray<uint32> Triangles;
		Triangles.Reserve(Indices.Num());
		for (int32 Index = 0; Index < Indices.Num(); ++Index)
		{
			Triangles.Add(Indices[Index]);
		}
		Info.VertexCount = Vertices.Num();
		Info.TriangleCount = Triangles.Num() / 3;
		const FVector Size = Bounds.GetSize();
		const FVector Center = Bounds.GetCenter();
		const int32 WidthAxis = Size.Y >= Size.X ? 1 : 0;
		const double HalfWidth = static_cast<double>(WidthAxis == 1 ? Size.Y : Size.X) * 0.5;
		const double MaxDistance = HalfWidth;
		static const double HeightFractions[] = { 0.25, 0.50, 0.75 };
		const float ExpectedHalf = SRStation::DoorOpeningWidthCm * 0.5f;
		for (int32 Sample = 0; Sample < UE_ARRAY_COUNT(HeightFractions); ++Sample)
		{
			FVector Origin = Center;
			if (WidthAxis == 1)
			{
				Origin.X = Center.X;
			}
			else
			{
				Origin.Y = Center.Y;
			}
			Origin.Z = Bounds.Min.Z + Size.Z * HeightFractions[Sample];
			FVector PlusDir = FVector::ZeroVector;
			FVector MinusDir = FVector::ZeroVector;
			if (WidthAxis == 1)
			{
				PlusDir.Y = 1.0;
				MinusDir.Y = -1.0;
			}
			else
			{
				PlusDir.X = 1.0;
				MinusDir.X = -1.0;
			}
			const double Right = RayMeshNearestDistance(Vertices, Triangles, Origin, PlusDir, MaxDistance);
			const double Left = RayMeshNearestDistance(Vertices, Triangles, Origin, MinusDir, MaxDistance);
			if (Right > MaxDistance || Left > MaxDistance)
			{
				Info.Error = FString::Printf(TEXT("no jamb hit at height %.0f cm"), Origin.Z);
				return Info;
			}
			const float RightF = static_cast<float>(Right);
			const float LeftF = static_cast<float>(Left);
			Info.WorstHalfErrorCm = FMath::Max(Info.WorstHalfErrorCm,
				FMath::Max(FMath::Abs(RightF - ExpectedHalf), FMath::Abs(LeftF - ExpectedHalf)));
			if (Sample == 1)
			{
				Info.RightHalfCm = RightF;
				Info.LeftHalfCm = LeftF;
				Info.WidthCm = RightF + LeftF;
			}
		}
		static const double WidthFractions[] = { 0.40, 0.50, 0.60 };
		const float ExpectedHeight = SRStation::DoorOpeningHeightCm;
		const double HeightMaxDistance = Size.Z + 2.0;
		for (int32 Sample = 0; Sample < UE_ARRAY_COUNT(WidthFractions); ++Sample)
		{
			FVector Origin = Center;
			if (WidthAxis == 1)
			{
				Origin.Y = Bounds.Min.Y + Size.Y * WidthFractions[Sample];
			}
			else
			{
				Origin.X = Bounds.Min.X + Size.X * WidthFractions[Sample];
			}
			Origin.Z = Bounds.Min.Z - 1.0;
			const double Hit = RayMeshNearestDistance(Vertices, Triangles, Origin, FVector(0.0, 0.0, 1.0), HeightMaxDistance);
			if (Hit > HeightMaxDistance)
			{
				Info.Error = FString::Printf(TEXT("no header hit at width %.0f cm"),
					WidthFractions[Sample] * (Size.Y >= Size.X ? Size.Y : Size.X));
				return Info;
			}
			const float HeightF = static_cast<float>(Hit - 1.0);
			Info.WorstHeightErrorCm = FMath::Max(Info.WorstHeightErrorCm, FMath::Abs(HeightF - ExpectedHeight));
			if (Sample == 1)
			{
				Info.HeightCm = HeightF;
			}
		}
		Info.bGeometryOk = true;
		return Info;
	}

	int32 WorldPortalMask(int32 LocalMask, const FQuat& WorldRotation)
	{
		int32 WorldMask = 0;
		auto AddDirection = [&LocalMask, &WorldRotation, &WorldMask](int32 Bit, const FVector& LocalDirection)
		{
			if ((LocalMask & Bit) == 0)
			{
				return;
			}
			const FVector WorldDirection = WorldRotation.RotateVector(LocalDirection);
			if (FMath::Abs(WorldDirection.X) >= FMath::Abs(WorldDirection.Y))
			{
				WorldMask |= WorldDirection.X >= 0.0 ? OpenPlusX : OpenMinusX;
			}
			else
			{
				WorldMask |= WorldDirection.Y >= 0.0 ? OpenPlusY : OpenMinusY;
			}
		};
		AddDirection(OpenPlusX, FVector(1.0, 0.0, 0.0));
		AddDirection(OpenMinusX, FVector(-1.0, 0.0, 0.0));
		AddDirection(OpenPlusY, FVector(0.0, 1.0, 0.0));
		AddDirection(OpenMinusY, FVector(0.0, -1.0, 0.0));
		return WorldMask;
	}

	const TCHAR* ExpectedKitMesh(int32 Mask)
	{
		if (Mask == (OpenPlusY | OpenPlusX | OpenMinusY | OpenMinusX))
		{
			return TEXT("SM_Env_Station_JunctionCross");
		}
		const int32 Count = FMath::CountBits(static_cast<uint32>(Mask));
		if (Count == 3)
		{
			return TEXT("SM_Env_Station_JunctionT");
		}
		if (Count == 2 && Mask != (OpenPlusY | OpenMinusY) && Mask != (OpenPlusX | OpenMinusX))
		{
			return TEXT("SM_Env_Station_CorridorCorner");
		}
		return TEXT("SM_Env_Station_CorridorStraight");
	}

}

ASRStationCorridorCaptureTest::ASRStationCorridorCaptureTest()
{
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.TickInterval = 0.0f;
}

APlayerController* ASRStationCorridorCaptureTest::GetPC() const
{
	return GetWorld() ? GetWorld()->GetFirstPlayerController() : nullptr;
}

void ASRStationCorridorCaptureTest::AuditVisualPass(ASRStationGenerator* Station, const SRStation::FLayout& Layout)
{
	TArray<FString> Report;
	Report.Add(TEXT("Station corridor visual kit placement"));
	Report.Add(TEXT("Logical openings come only from adjacent corridor cells and room door cells. Mesh portals are probed from the imported LOD0 triangles and turned by each component's world rotation; no expected-mask tag or mesh-name/yaw mapping is used."));
	Report.Add(TEXT("Visual corridor meshes use the native 500 cm kit at scale 1.0 and sit at Z=-15.0 cm (15 cm floor shell), so the visual floor top is at Z=0.0 cm and matches the collision floor."));
	Report.Add(TEXT("Seed | visual meshes | expected corridor cells | straight | corner | T | cross | built collision parts | audit failures"));

	if (!Station)
	{
		Report.Add(TEXT("FAIL: station generator missing"));
		FFileHelper::SaveStringArrayToFile(Report, *(CorridorShotDir() / TEXT("StationCorridorReport.txt")));
		AuditFailures = 1;
		return;
	}

	TSet<FIntPoint> CorridorCells;
	TSet<FIntPoint> DoorCells;
	TSet<FIntPoint> LayoutAirlockCells;
	BuildCellSets(Layout, CorridorCells, DoorCells);
	for (const SRStation::FCorridor& Corridor : Layout.Corridors)
	{
		for (const FIntPoint& Cell : Corridor.AirlockCells)
		{
			LayoutAirlockCells.Add(Cell);
		}
	}
	TMap<FIntPoint, int32> LogicalMasks;
	int32 LogicalStraight = 0;
	int32 LogicalCorner = 0;
	int32 LogicalTee = 0;
	int32 LogicalCross = 0;
	for (const FIntPoint& Cell : CorridorCells)
	{
		const int32 LogicalMask = LogicalOpeningMaskForCell(Layout, CorridorCells, DoorCells, Cell);
		LogicalMasks.Add(Cell, LogicalMask);
		CountPortalShape(PortalShape(LogicalMask), LogicalStraight, LogicalCorner, LogicalTee, LogicalCross);
	}

	const TArray<TObjectPtr<UStaticMeshComponent>>& VisualParts = Station->GetVisualCorridorMeshes();
	const int32 BuiltPartCount = Station->GetBuiltParts().Num();
	int32 ActualStraight = 0;
	int32 ActualCorner = 0;
	int32 ActualTee = 0;
	int32 ActualCross = 0;
	int32 ActualAirlocks = 0;
	int32 PortalFailures = 0;
	TSet<FIntPoint> SeenCells;
	TMap<const UStaticMesh*, FMeshPortalInfo> MeshPortalCache;
	TMap<FString, FMeshPortalInfo> MeshPortalByName;
	TArray<FString> MeshPortalOrder;
	int32 Index = 0;
	for (const UStaticMeshComponent* Comp : VisualParts)
	{
		bool bPass = Comp != nullptr;
		FString Detail;
		if (Comp)
		{
			const UStaticMesh* Mesh = Comp->GetStaticMesh();
			const FVector Scale = Comp->GetComponentTransform().GetScale3D();
			const FBoxSphereBounds Bounds = Comp->Bounds;
			const FVector Size = Bounds.BoxExtent * 2.0f;
			const float MinZ = static_cast<float>(Bounds.Origin.Z - Bounds.BoxExtent.Z);
			const float VisualFloorTopZ = MinZ + KitFloorShellCm * VisualScale;
			const FVector Location = Comp->GetComponentLocation();
			const FIntPoint Cell(FMath::RoundToInt(Location.X / SRStation::CellCm + 19.5f),
				FMath::RoundToInt(Location.Y / SRStation::CellCm + 19.5f));
			const int32* LogicalMaskPtr = LogicalMasks.Find(Cell);
			const int32 LogicalMask = LogicalMaskPtr ? *LogicalMaskPtr : 0;
			const bool bCellExpected = LogicalMaskPtr != nullptr && !SeenCells.Contains(Cell);
			if (bCellExpected) { SeenCells.Add(Cell); }
			const FString MeshName = Mesh ? Mesh->GetName() : FString(TEXT("None"));
			const bool bAirlockCell = LayoutAirlockCells.Contains(Cell);
			const int32 VisualExpectedMask = VisualMeshOpeningMask(LogicalMask);
			const FString ExpectedMeshName = bAirlockCell
				? FString(TEXT("SM_Env_Station_Airlock")) : FString(ExpectedKitMesh(LogicalMask));
			const bool bKnownMesh = MeshName == TEXT("SM_Env_Station_CorridorStraight")
				|| MeshName == TEXT("SM_Env_Station_CorridorCorner")
				|| MeshName == TEXT("SM_Env_Station_JunctionT")
				|| MeshName == TEXT("SM_Env_Station_JunctionCross")
				|| MeshName == TEXT("SM_Env_Station_Airlock");
			const bool bMeshOk = bCellExpected && MeshName == ExpectedMeshName;
			FMeshPortalInfo PortalInfo;
			if (Mesh)
			{
				if (const FMeshPortalInfo* Cached = MeshPortalCache.Find(Mesh))
				{
					PortalInfo = *Cached;
				}
				else
				{
					PortalInfo = ReadMeshPortals(Mesh);
					MeshPortalCache.Add(Mesh, PortalInfo);
				}
				if (!MeshPortalByName.Contains(MeshName))
				{
					MeshPortalByName.Add(MeshName, PortalInfo);
					MeshPortalOrder.Add(MeshName);
				}
			}
			else
			{
				PortalInfo.Error = TEXT("mesh missing");
			}
			const int32 ActualWorldMask = PortalInfo.bGeometryOk
				? WorldPortalMask(PortalInfo.LocalMask, Comp->GetComponentTransform().GetRotation()) : 0;
			const bool bPortalOk = PortalInfo.bGeometryOk && bCellExpected && ActualWorldMask == VisualExpectedMask;
			if (!bPortalOk) { ++PortalFailures; }
			if (MeshName == TEXT("SM_Env_Station_Airlock")) { ++ActualAirlocks; }
			CountPortalShape(PortalShape(ActualWorldMask), ActualStraight, ActualCorner, ActualTee, ActualCross);
			const bool bScaleOk = FMath::IsNearlyEqual(Scale.X, VisualScale, 0.001f)
				&& FMath::IsNearlyEqual(Scale.Y, VisualScale, 0.001f)
				&& FMath::IsNearlyEqual(Scale.Z, VisualScale, 0.001f);
			const bool bSizeOk = FMath::IsNearlyEqual(static_cast<float>(Size.X), SegmentSizeCm, 2.0f)
				&& FMath::IsNearlyEqual(static_cast<float>(Size.Y), SegmentSizeCm, 2.0f)
				&& FMath::IsNearlyEqual(static_cast<float>(Size.Z), SegmentSizeCm, 2.0f)
				&& FMath::Abs(MinZ - ExpectedVisualZ) <= 1.0f
				&& FMath::Abs(VisualFloorTopZ - ExpectedVisualFloorTopZ) <= 0.5f;
			const bool bNoCollision = Comp->GetCollisionEnabled() == ECollisionEnabled::NoCollision;
			const bool bCellOk = bCellExpected && FMath::Abs(Location.Z - ExpectedVisualZ) <= 1.0f
				&& Comp->ComponentTags.Contains(FName(TEXT("VisualCorridorKit")));
			const FString LocalPortals = PortalInfo.bGeometryOk ? PortalMaskText(PortalInfo.LocalMask) : FString(TEXT("unreadable"));
			const FString WorldPortals = PortalInfo.bGeometryOk ? PortalMaskText(ActualWorldMask) : FString(TEXT("unreadable"));
			const FString LogicalPortals = bCellExpected ? PortalMaskText(LogicalMask) : FString(TEXT("no cell"));
			const FString ExpectedPortals = bCellExpected ? PortalMaskText(VisualExpectedMask) : FString(TEXT("none"));
			const FString GeometryNote = PortalInfo.bGeometryOk ? FString() : FString::Printf(TEXT(" geometry_error=%s"), *PortalInfo.Error);
			const FString MeshNote = bKnownMesh ? FString() : FString(TEXT(" unknown_mesh=1"));
			bPass = bKnownMesh && bMeshOk && bPortalOk && bScaleOk && bSizeOk && bNoCollision && bCellOk;
			Detail = FString::Printf(TEXT("%s %d: cell=(%d,%d) logical_openings=%s mesh_openings=%s local_portals=%s world_portals=%s portals_ok=%s mesh=%s want_mesh=%s mesh_ok=%d scale=(%.3f,%.3f,%.3f) size=%.1fx%.1fx%.1f z=%.1f want_z=%.1f floor_top=%.2f want_floor_top=%.2f min_z=%.1f collision=%s%s%s"),
				bPass ? TEXT("PASS") : TEXT("FAIL"), Index + 1, Cell.X, Cell.Y, *LogicalPortals, *ExpectedPortals, *LocalPortals, *WorldPortals,
				bPortalOk ? TEXT("ok") : TEXT("FAIL"), *MeshName, *ExpectedMeshName, bMeshOk ? 1 : 0,
				Scale.X, Scale.Y, Scale.Z, Size.X, Size.Y, Size.Z, Location.Z, ExpectedVisualZ, VisualFloorTopZ, ExpectedVisualFloorTopZ, MinZ,
				bNoCollision ? TEXT("NoCollision") : TEXT("CollisionOn"), *GeometryNote, *MeshNote);
		}
		else
		{
			Detail = FString::Printf(TEXT("FAIL %d: component is null"), Index + 1);
		}
		if (!bPass)
		{
			++AuditFailures;
		}
		Report.Add(Detail);
		UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[StationCorridorCapture] %s"), *Detail);
		++Index;
	}

	if (VisualParts.Num() != CorridorCells.Num())
	{
		++AuditFailures;
		Report.Add(FString::Printf(TEXT("FAIL: visual mesh count %d, expected %d"), VisualParts.Num(), CorridorCells.Num()));
	}
	for (const FIntPoint& Cell : CorridorCells)
	{
		if (!SeenCells.Contains(Cell))
		{
			++AuditFailures;
			Report.Add(FString::Printf(TEXT("FAIL: corridor cell (%d,%d) has no visual kit mesh"), Cell.X, Cell.Y));
		}
	}
	if (ActualStraight != LogicalStraight || ActualCorner != LogicalCorner || ActualTee != LogicalTee || ActualCross != LogicalCross)
	{
		++AuditFailures;
		Report.Add(FString::Printf(TEXT("FAIL: kit portal shape counts straight %d/%d, corner %d/%d, T %d/%d, cross %d/%d"),
			ActualStraight, LogicalStraight, ActualCorner, LogicalCorner, ActualTee, LogicalTee, ActualCross, LogicalCross));
	}
	// Derelict rooms draw no floor panels, so the flat collision floor is the visible floor
	// and no 500 cm tile grid shows. Corporate rooms draw one floor panel per room cell.
	const bool bCorporateRooms = Station->IsCorporate();
	int32 ExpectedRoomFloor = 0;
	int32 ExpectedRoomCeiling = 0;
	int32 ExpectedRoomWall = 0;
	int32 ExpectedRoomDoor = 0;
	for (const SRStation::FRoom& Room : Layout.Rooms)
	{
		const int32 CellsX = Room.Cells.Max.X - Room.Cells.Min.X + 1;
		const int32 CellsY = Room.Cells.Max.Y - Room.Cells.Min.Y + 1;
		const int32 CellCount = CellsX * CellsY;
		if (bCorporateRooms)
		{
			ExpectedRoomFloor += CellCount;
		}
		ExpectedRoomCeiling += CellCount;
		int32 DoorCellCount = 0;
		for (const SRStation::FGridRect& Door : Room.Doors)
		{
			DoorCellCount += (Door.Max.X - Door.Min.X + 1) * (Door.Max.Y - Door.Min.Y + 1);
		}
		const int32 PerimeterCells = 2 * (CellsX + CellsY);
		ExpectedRoomDoor += DoorCellCount;
		ExpectedRoomWall += PerimeterCells - DoorCellCount;
	}

	const TArray<TObjectPtr<UInstancedStaticMeshComponent>>& RoomParts = Station->GetVisualRoomMeshes();
	int32 ActualRoomFloor = 0;
	int32 ActualRoomCeiling = 0;
	int32 ActualRoomWall = 0;
	int32 ActualRoomDoor = 0;
	int32 RoomPanelInstances = 0;
	int32 RoomFailures = 0;
	for (const UInstancedStaticMeshComponent* Comp : RoomParts)
	{
		if (!Comp)
		{
			++RoomFailures;
			continue;
		}
		const bool bFloor = Comp->ComponentTags.Contains(FName(TEXT("RoomPanelFloor")));
		const bool bCeiling = Comp->ComponentTags.Contains(FName(TEXT("RoomPanelCeiling")));
		const bool bWall = Comp->ComponentTags.Contains(FName(TEXT("RoomPanelWall")));
		const bool bDoor = Comp->ComponentTags.Contains(FName(TEXT("RoomPanelDoorFrame")));
		const bool bTypeOk = bFloor || bCeiling || bWall || bDoor;
		const UStaticMesh* PanelMesh = Comp->GetStaticMesh();
		const FVector Size = PanelMesh ? PanelMesh->GetBounds().BoxExtent * 2.0f : FVector::ZeroVector;
		const float MinHorizontal = FMath::Min(static_cast<float>(Size.X), static_cast<float>(Size.Y));
		const float MaxHorizontal = FMath::Max(static_cast<float>(Size.X), static_cast<float>(Size.Y));
		bool bSizeOk = false;
		if (bFloor)
		{
			bSizeOk = FMath::Abs(Size.X - 500.0f) <= 2.0f && FMath::Abs(Size.Y - 500.0f) <= 2.0f
				&& FMath::Abs(Size.Z - 15.0f) <= 2.0f;
		}
		else if (bCeiling)
		{
			bSizeOk = FMath::Abs(Size.X - 500.0f) <= 2.0f && FMath::Abs(Size.Y - 500.0f) <= 2.0f
				&& FMath::Abs(Size.Z - 30.0f) <= 2.0f;
		}
		else if (bWall || bDoor)
		{
			bSizeOk = FMath::Abs(MinHorizontal - 18.0f) <= 2.0f && FMath::Abs(MaxHorizontal - 500.0f) <= 2.0f
				&& FMath::Abs(Size.Z - 500.0f) <= 2.0f;
		}
		const int32 InstanceCount = Comp->GetInstanceCount();
		bool bInstanceOk = InstanceCount > 0;
		for (int32 InstanceIndex = 0; bInstanceOk && InstanceIndex < InstanceCount; ++InstanceIndex)
		{
			FTransform InstanceTransform;
			if (!Comp->GetInstanceTransform(InstanceIndex, InstanceTransform, true))
			{
				bInstanceOk = false;
				break;
			}
			const FVector Scale = InstanceTransform.GetScale3D();
			bInstanceOk = FMath::IsNearlyEqual(Scale.X, 1.0f, 0.001f)
				&& FMath::IsNearlyEqual(Scale.Y, 1.0f, 0.001f)
				&& FMath::IsNearlyEqual(Scale.Z, 1.0f, 0.001f);
		}
		const bool bPass = bTypeOk && bSizeOk && bInstanceOk
			&& Comp->ComponentTags.Contains(FName(TEXT("VisualRoomKit")))
			&& Comp->GetCollisionEnabled() == ECollisionEnabled::NoCollision;
		if (!bPass)
		{
			++RoomFailures;
			if (RoomFailures <= 8)
			{
				Report.Add(FString::Printf(TEXT("FAIL: room panel group %s type=%d size=%.1fx%.1fx%.1f instances=%d instance_ok=%d collision=%s"),
					*Comp->GetName(), bTypeOk ? 1 : 0, Size.X, Size.Y, Size.Z, InstanceCount,
					bInstanceOk ? 1 : 0,
					Comp->GetCollisionEnabled() == ECollisionEnabled::NoCollision ? TEXT("NoCollision") : TEXT("CollisionOn")));
			}
			continue;
		}
		RoomPanelInstances += InstanceCount;
		ActualRoomFloor += bFloor ? InstanceCount : 0;
		ActualRoomCeiling += bCeiling ? InstanceCount : 0;
		ActualRoomWall += bWall ? InstanceCount : 0;
		ActualRoomDoor += bDoor ? InstanceCount : 0;
	}
	if (RoomParts.Num() > 4)
	{
		++RoomFailures;
		Report.Add(FString::Printf(TEXT("FAIL: room visual panels use %d components, expected at most 4 instanced groups"),
			RoomParts.Num()));
	}
	if (ActualRoomFloor != ExpectedRoomFloor || ActualRoomCeiling != ExpectedRoomCeiling
		|| ActualRoomWall != ExpectedRoomWall || ActualRoomDoor != ExpectedRoomDoor)
	{
		++RoomFailures;
		Report.Add(FString::Printf(TEXT("FAIL: room panel counts floor %d/%d, ceiling %d/%d, wall %d/%d, door frame %d/%d"),
			ActualRoomFloor, ExpectedRoomFloor, ActualRoomCeiling, ExpectedRoomCeiling,
			ActualRoomWall, ExpectedRoomWall, ActualRoomDoor, ExpectedRoomDoor));
	}
	AuditFailures += RoomFailures;
	Report.Add(FString::Printf(TEXT("Room visual panels | floor %d/%d | ceiling %d/%d | wall %d/%d | door frame %d/%d | total %d instances in %d instanced components | room failures %d | cube collision parts %d"),
		ActualRoomFloor, ExpectedRoomFloor, ActualRoomCeiling, ExpectedRoomCeiling,
		ActualRoomWall, ExpectedRoomWall, ActualRoomDoor, ExpectedRoomDoor,
		RoomPanelInstances, RoomParts.Num(), RoomFailures, BuiltPartCount));
	const UStaticMesh* DoorFramePanelMesh = nullptr;
	for (const UInstancedStaticMeshComponent* Comp : RoomParts)
	{
		if (Comp && Comp->ComponentTags.Contains(FName(TEXT("RoomPanelDoorFrame"))))
		{
			DoorFramePanelMesh = Comp->GetStaticMesh();
			break;
		}
	}
	const FDoorFrameOpeningInfo DoorFrameOpening = ReadDoorFrameOpening(DoorFramePanelMesh);
	const bool bDoorFrameOpeningOk = DoorFrameOpening.bGeometryOk
		&& DoorFrameOpening.WorstHalfErrorCm <= 1.0f
		&& DoorFrameOpening.WorstHeightErrorCm <= 1.0f;
	if (!bDoorFrameOpeningOk)
	{
		++AuditFailures;
	}
	if (DoorFrameOpening.bGeometryOk)
	{
		Report.Add(FString::Printf(TEXT("Door frame LOD0 clear opening | %s | width %.1f cm (left %.1f, right %.1f), height %.1f cm, expected %.1f x %.1f cm | worst half-width error %.2f cm, height error %.2f cm | vertices %d | triangles %d"),
			bDoorFrameOpeningOk ? TEXT("PASS") : TEXT("FAIL"), DoorFrameOpening.WidthCm,
			DoorFrameOpening.LeftHalfCm, DoorFrameOpening.RightHalfCm, DoorFrameOpening.HeightCm,
			SRStation::DoorOpeningWidthCm, SRStation::DoorOpeningHeightCm,
			DoorFrameOpening.WorstHalfErrorCm, DoorFrameOpening.WorstHeightErrorCm,
			DoorFrameOpening.VertexCount, DoorFrameOpening.TriangleCount));
	}
	else
	{
		Report.Add(FString::Printf(TEXT("FAIL: door frame LOD0 clear opening unreadable (%s)"), *DoorFrameOpening.Error));
	}
	AuditFailures += AuditKitReview(Station, Report);
	AuditFailures += AuditAirlockDoors(Station, Layout, Report);
	AuditFailures += AuditVisualCargoBays(Station, Layout, Report);
	AuditFailures += AuditPlacedKitModules(Station, Layout, Report);
	AuditFailures += AuditRebuiltKitMaterials(Report);

	Report.Insert(FString::Printf(TEXT("Seed %d | visual meshes %d | logical cells %d | straight %d | corner %d | T %d | cross %d | airlocks %d/%d | portal failures %d | built collision parts %d | %d"),
		Station->GetBuiltSeed(), VisualParts.Num(), CorridorCells.Num(), ActualStraight, ActualCorner, ActualTee, ActualCross,
		ActualAirlocks, LayoutAirlockCells.Num(), PortalFailures, BuiltPartCount, AuditFailures), 4);
	int32 InsertIndex = 5;
	Report.Insert(TEXT("Imported mesh portals probed from LOD0 triangles at local mesh axes:"), InsertIndex++);
	for (const FString& MeshKey : MeshPortalOrder)
	{
		const FMeshPortalInfo& Info = MeshPortalByName[MeshKey];
		if (Info.bGeometryOk)
		{
			Report.Insert(FString::Printf(TEXT("  %s: vertices %d, triangles %d, portals %s"),
				*MeshKey, Info.VertexCount, Info.TriangleCount, *PortalMaskText(Info.LocalMask)), InsertIndex++);
		}
		else
		{
			Report.Insert(FString::Printf(TEXT("  %s: geometry unreadable (%s)"), *MeshKey, *Info.Error), InsertIndex++);
		}
	}
	Report.Add(FString::Printf(TEXT("Audit failures: %d"), AuditFailures));
	const FString ReportPath = CorridorShotDir() / TEXT("StationCorridorReport.txt");
	FFileHelper::SaveStringArrayToFile(Report, *ReportPath);
	UE_LOG(LogAetherwakeEmpires, Warning,
		TEXT("[StationCorridorCapture] audit: %d visual meshes, %d built parts, %d failures, report %s"),
		VisualParts.Num(), BuiltPartCount, AuditFailures, *ReportPath);
}

int32 ASRStationCorridorCaptureTest::AuditRebuiltKitMaterials(TArray<FString>& Report)
{
	static const TCHAR* RebuiltModules[] = {
		TEXT("SM_Env_Station_CorridorStraight"),
		TEXT("SM_Env_Station_CorridorCorner"),
		TEXT("SM_Env_Station_JunctionT"),
		TEXT("SM_Env_Station_JunctionCross"),
		TEXT("SM_Env_Station_Airlock"),
		TEXT("SM_Env_Station_AirlockDoor"),
		TEXT("SM_Env_Station_FloorPanel"),
		TEXT("SM_Env_Station_CeilingPanel"),
		TEXT("SM_Env_Station_WallBulkhead"),
		TEXT("SM_Env_Station_WallDoorFrame"),
		TEXT("SM_Env_Station_CargoBay")
	};
	int32 Failures = 0;
	int32 Passed = 0;
	for (const TCHAR* MeshName : RebuiltModules)
	{
		const FString MeshPath = FString::Printf(TEXT("/Game/Environment/StationKit/%s.%s"), MeshName, MeshName);
		UStaticMesh* Mesh = LoadObject<UStaticMesh>(nullptr, *MeshPath);
		const FString ExpectedMaterialName = FString::Printf(TEXT("MI_%s"), MeshName);
		const FString ExpectedTextureName = FString::Printf(TEXT("T_%s_BaseColor"), MeshName);
		const FString ExpectedTexturePath = FString::Printf(
			TEXT("/Game/Environment/StationKit/Textures/T_%s_BaseColor.T_%s_BaseColor"), MeshName, MeshName);
		bool bPass = Mesh != nullptr;
		int32 SlotCount = 0;
		FString ActualMaterialName = TEXT("none");
		FString ActualMasterName = TEXT("none");
		FString ActualTextureName = TEXT("none");
		FString ActualTexturePath = TEXT("none");
		int32 TextureWidth = 0;
		int32 TextureHeight = 0;
		int32 Mip0Width = 0;
		int32 Mip0Height = 0;
		float Strength = -1.0f;
		bool bSlotsOk = false;
		bool bCleanMaster = false;
		bool bOwnAtlas = false;
		bool bAtlasSizeOk = false;
		bool bStrengthOk = false;
		if (Mesh)
		{
			const TArray<FStaticMaterial>& Slots = Mesh->GetStaticMaterials();
			SlotCount = Slots.Num();
			bSlotsOk = SlotCount > 0;
			UMaterialInterface* FirstMaterial = nullptr;
			for (const FStaticMaterial& Slot : Slots)
			{
				UMaterialInterface* SlotMaterial = Slot.MaterialInterface;
				if (SlotMaterial == nullptr)
				{
					bSlotsOk = false;
				}
				else if (FirstMaterial == nullptr)
				{
					FirstMaterial = SlotMaterial;
				}
			}
			UMaterialInterface* Mat = FirstMaterial ? FirstMaterial : Mesh->GetMaterial(0);
			if (Mat)
			{
				ActualMaterialName = Mat->GetName();
				bSlotsOk = bSlotsOk && ActualMaterialName == ExpectedMaterialName;
				for (const FStaticMaterial& Slot : Slots)
				{
					bSlotsOk = bSlotsOk && Slot.MaterialInterface != nullptr
						&& Slot.MaterialInterface->GetName() == ExpectedMaterialName;
				}
				const UMaterial* Master = Mat->GetBaseMaterial();
				if (Master)
				{
					ActualMasterName = Master->GetName();
					bCleanMaster = ActualMasterName == TEXT("M_SR_Surface");
				}
				if (const UMaterialInstance* Instance = Cast<UMaterialInstance>(Mat))
				{
					UTexture* BaseTexture = nullptr;
					const FHashedMaterialParameterInfo TextureInfo(FName(TEXT("BaseColorMap")));
					const FHashedMaterialParameterInfo StrengthInfo(FName(TEXT("BaseColorMapStrength")));
					Instance->GetTextureParameterValue(TextureInfo, BaseTexture);
					Instance->GetScalarParameterValue(StrengthInfo, Strength);
					bStrengthOk = FMath::IsNearlyEqual(Strength, 1.0f, 0.001f);
					if (BaseTexture)
					{
						ActualTextureName = BaseTexture->GetName();
						ActualTexturePath = BaseTexture->GetPathName();
						const UTexture2D* Atlas = Cast<UTexture2D>(BaseTexture);
						if (Atlas)
						{
							// Use the texture asset dimensions and mip 0, not the resident stream size.
							// A module that is not placed in the level can hold only a small placeholder.
							if (const FTexturePlatformData* PlatformData = Atlas->GetPlatformData())
							{
								TextureWidth = PlatformData->SizeX;
								TextureHeight = PlatformData->SizeY;
								if (PlatformData->Mips.Num() > 0)
								{
									Mip0Width = PlatformData->Mips[0].SizeX;
									Mip0Height = PlatformData->Mips[0].SizeY;
								}
							}
							else
							{
								TextureWidth = Atlas->GetSizeX();
								TextureHeight = Atlas->GetSizeY();
							}
							bAtlasSizeOk = TextureWidth == 2048 && TextureHeight == 2048
								&& (Mip0Width == 0 || (Mip0Width == 2048 && Mip0Height == 2048));
						}
						bOwnAtlas = ActualTextureName == ExpectedTextureName && ActualTexturePath == ExpectedTexturePath;
					}
				}
			}
		}
		bPass = Mesh != nullptr && bSlotsOk && bCleanMaster && bOwnAtlas && bAtlasSizeOk && bStrengthOk;
		if (bPass)
		{
			++Passed;
		}
		else
		{
			++Failures;
		}
		const FString Detail = FString::Printf(TEXT("%s rebuilt kit %s: material=%s slots=%d clean_master=%s(%s) texture=%s own_atlas=%d size=%dx%d mip0=%dx%d strength=%.2f"),
			bPass ? TEXT("PASS") : TEXT("FAIL"), MeshName,
			*ActualMaterialName, SlotCount, bCleanMaster ? TEXT("ok") : TEXT("FAIL"), *ActualMasterName,
			*ActualTextureName, bOwnAtlas ? 1 : 0, TextureWidth, TextureHeight, Mip0Width, Mip0Height, Strength);
		Report.Add(Detail);
		UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[StationCorridorCapture] %s"), *Detail);
	}
	Report.Add(FString::Printf(TEXT("Rebuilt station kit materials | modules %d/%d | atlas 2048x2048 | clean master M_SR_Surface | failures %d"),
		Passed, static_cast<int32>(UE_ARRAY_COUNT(RebuiltModules)), Failures));
	return Failures;
}

int32 ASRStationCorridorCaptureTest::AuditKitReview(ASRStationGenerator* Station, TArray<FString>& Report)
{
	if (!Station || !Station->bVisualKitReviewPass)
	{
		return 0;
	}
	const TArray<TObjectPtr<UStaticMeshComponent>>& ReviewParts = Station->GetKitReviewMeshes();
	const int32 AllOpen = OpenPlusX | OpenMinusX | OpenPlusY | OpenMinusY;
	struct FExpectedReviewCell
	{
		FIntPoint Cell;
		int32 Mask;
		const TCHAR* MeshName;
		const TCHAR* Kind;
		const TCHAR* RoleTag;
	};
	const FExpectedReviewCell Expected[] = {
		{ FIntPoint(0, 0), AllOpen, TEXT("SM_Env_Station_JunctionCross"), TEXT("cross"), TEXT("KitReviewCross") },
		{ FIntPoint(-1, 0), OpenPlusX | OpenMinusX, TEXT("SM_Env_Station_CorridorStraight"), TEXT("straight"), TEXT("KitReviewStraight") },
		{ FIntPoint(1, 0), OpenPlusX | OpenMinusX, TEXT("SM_Env_Station_CorridorStraight"), TEXT("straight"), TEXT("KitReviewStraight") },
		{ FIntPoint(0, -1), OpenPlusY | OpenMinusY, TEXT("SM_Env_Station_CorridorStraight"), TEXT("straight"), TEXT("KitReviewStraight") },
		{ FIntPoint(0, 1), OpenPlusY | OpenMinusY, TEXT("SM_Env_Station_Airlock"), TEXT("airlock"), TEXT("KitReviewAirlock") },
		{ FIntPoint(0, 2), OpenPlusY | OpenMinusY, TEXT("SM_Env_Station_CorridorStraight"), TEXT("straight"), TEXT("KitReviewStraight") }
	};
	auto FindExpected = [&Expected](const FIntPoint& Cell) -> const FExpectedReviewCell*
	{
		for (const FExpectedReviewCell& Entry : Expected)
		{
			if (Entry.Cell == Cell)
			{
				return &Entry;
			}
		}
		return nullptr;
	};

	TMap<FIntPoint, const UStaticMeshComponent*> FoundByCell;
	TMap<FIntPoint, int32> ActualMasks;
	int32 Failures = 0;
	int32 Index = 0;
	for (const UStaticMeshComponent* Comp : ReviewParts)
	{
		bool bPass = Comp != nullptr;
		FString Detail;
		if (Comp)
		{
			const UStaticMesh* Mesh = Comp->GetStaticMesh();
			const FString MeshName = Mesh ? Mesh->GetName() : FString(TEXT("None"));
			const FVector Local = Station->GetActorTransform().InverseTransformPosition(Comp->GetComponentLocation());
			const FIntPoint Cell(FMath::RoundToInt(Local.X / SRStation::CellCm),
				FMath::RoundToInt((Local.Y - ASRStationGenerator::KitReviewCenterY) / SRStation::CellCm));
			const FExpectedReviewCell* ExpectedCell = FindExpected(Cell);
			const bool bDuplicate = FoundByCell.Contains(Cell);
			if (!bDuplicate)
			{
				FoundByCell.Add(Cell, Comp);
			}
			const FMeshPortalInfo PortalInfo = Mesh ? ReadMeshPortals(Mesh) : FMeshPortalInfo();
			const int32 ActualWorldMask = PortalInfo.bGeometryOk
				? WorldPortalMask(PortalInfo.LocalMask, Comp->GetComponentTransform().GetRotation()) : 0;
			ActualMasks.Add(Cell, ActualWorldMask);
			const FVector Scale = Comp->GetComponentTransform().GetScale3D();
			const FBoxSphereBounds Bounds = Comp->Bounds;
			const FVector Size = Bounds.BoxExtent * 2.0f;
			const float MinZ = static_cast<float>(Bounds.Origin.Z - Bounds.BoxExtent.Z);
			const float VisualFloorTopZ = MinZ + KitFloorShellCm * VisualScale;
			const bool bKnownCell = ExpectedCell != nullptr && !bDuplicate;
			const bool bMeshOk = bKnownCell && MeshName == ExpectedCell->MeshName;
			const bool bPortalOk = bKnownCell && PortalInfo.bGeometryOk && ActualWorldMask == ExpectedCell->Mask;
			const bool bScaleOk = FMath::IsNearlyEqual(Scale.X, 1.0f, 0.001f)
				&& FMath::IsNearlyEqual(Scale.Y, 1.0f, 0.001f)
				&& FMath::IsNearlyEqual(Scale.Z, 1.0f, 0.001f);
			const bool bSizeOk = FMath::IsNearlyEqual(static_cast<float>(Size.X), 500.0f, 2.0f)
				&& FMath::IsNearlyEqual(static_cast<float>(Size.Y), 500.0f, 2.0f)
				&& FMath::IsNearlyEqual(static_cast<float>(Size.Z), 500.0f, 2.0f)
				&& FMath::Abs(MinZ - ExpectedVisualZ) <= 1.0f
				&& FMath::Abs(VisualFloorTopZ - ExpectedVisualFloorTopZ) <= 0.5f;
			const bool bTagsOk = Comp->ComponentTags.Contains(FName(TEXT("KitReview")))
				&& bKnownCell && Comp->ComponentTags.Contains(FName(ExpectedCell->RoleTag));
			const bool bNoCollision = Comp->GetCollisionEnabled() == ECollisionEnabled::NoCollision;
			const bool bMaterialOk = Comp->GetMaterial(0) != nullptr;
			bPass = bMeshOk && bPortalOk && bScaleOk && bSizeOk && bTagsOk && bNoCollision && bMaterialOk;
			Detail = FString::Printf(TEXT("%s kit review %d: cell=(%d,%d) kind=%s mesh=%s portals=%s want=%s mesh_ok=%d portal_ok=%d scale=(%.3f,%.3f,%.3f) size=%.1fx%.1fx%.1f z=%.1f floor_top=%.2f collision=%s material=%s"),
				bPass ? TEXT("PASS") : TEXT("FAIL"), Index + 1, Cell.X, Cell.Y,
				ExpectedCell ? ExpectedCell->Kind : TEXT("extra"), *MeshName,
				PortalInfo.bGeometryOk ? *PortalMaskText(ActualWorldMask) : TEXT("unreadable"),
				ExpectedCell ? *PortalMaskText(ExpectedCell->Mask) : TEXT("none"),
				bMeshOk ? 1 : 0, bPortalOk ? 1 : 0, Scale.X, Scale.Y, Scale.Z, Size.X, Size.Y, Size.Z,
				Comp->GetComponentLocation().Z, VisualFloorTopZ,
				bNoCollision ? TEXT("NoCollision") : TEXT("CollisionOn"),
				bMaterialOk ? TEXT("set") : TEXT("missing"));
		}
		else
		{
			Detail = FString::Printf(TEXT("FAIL kit review %d: component is null"), Index + 1);
		}
		if (!bPass) { ++Failures; }
		Report.Add(Detail);
		UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[StationCorridorCapture] %s"), *Detail);
		++Index;
	}
	for (const FExpectedReviewCell& Entry : Expected)
	{
		if (!FoundByCell.Contains(Entry.Cell))
		{
			++Failures;
			Report.Add(FString::Printf(TEXT("FAIL kit review: missing %s at cell (%d,%d)"), Entry.Kind, Entry.Cell.X, Entry.Cell.Y));
		}
	}

	int32 CrossJoins = 0, CrossJoinTotal = 0;
	int32 AirlockJoins = 0, AirlockJoinTotal = 0;
	int32 StraightJoins = 0, StraightJoinTotal = 0;
	int32 JoinFailures = 0;
	int32 SeamTotal = 0, SeamOkCount = 0, SeamFailures = 0, SeamIssues = 0;
	int32 CrossSeamTotal = 0, CrossSeamOk = 0, AirlockSeamTotal = 0, AirlockSeamOk = 0;
	float MaxSeamCenterErrorCm = 0.0f;
	float MaxSeamFloorErrorCm = 0.0f;
	auto AddJoinCount = [&](const TCHAR* Kind, bool bOk)
	{
		if (FCString::Strcmp(Kind, TEXT("cross")) == 0)
		{
			++CrossJoinTotal; CrossJoins += bOk ? 1 : 0;
		}
		else if (FCString::Strcmp(Kind, TEXT("airlock")) == 0)
		{
			++AirlockJoinTotal; AirlockJoins += bOk ? 1 : 0;
		}
		else
		{
			++StraightJoinTotal; StraightJoins += bOk ? 1 : 0;
		}
	};
	struct FJoinDir { FIntPoint Delta; int32 Bit; int32 Opposite; };
	const FJoinDir JoinDirs[] = {
		{ FIntPoint(1, 0), OpenPlusX, OpenMinusX },
		{ FIntPoint(-1, 0), OpenMinusX, OpenPlusX },
		{ FIntPoint(0, 1), OpenPlusY, OpenMinusY },
		{ FIntPoint(0, -1), OpenMinusY, OpenPlusY }
	};
	for (const FExpectedReviewCell& Entry : Expected)
	{
		for (const FJoinDir& Dir : JoinDirs)
		{
			if ((Entry.Mask & Dir.Bit) == 0)
			{
				continue;
			}
			const FIntPoint Neighbor = Entry.Cell + Dir.Delta;
			if (!(Neighbor.X > Entry.Cell.X || (Neighbor.X == Entry.Cell.X && Neighbor.Y > Entry.Cell.Y)))
			{
				continue;
			}
			const FExpectedReviewCell* NeighborEntry = FindExpected(Neighbor);
			if (!NeighborEntry)
			{
				continue;
			}
			const int32 ThisMask = ActualMasks.FindRef(Entry.Cell);
			const int32 NeighborMask = ActualMasks.FindRef(Neighbor);
			const bool bJoinOk = (ThisMask & Dir.Bit) != 0 && (NeighborMask & Dir.Opposite) != 0;
			AddJoinCount(Entry.Kind, bJoinOk);
			AddJoinCount(NeighborEntry->Kind, bJoinOk);
			if (!bJoinOk)
			{
				++JoinFailures;
				Report.Add(FString::Printf(TEXT("FAIL kit review join: (%d,%d) %s to (%d,%d) %s"),
					Entry.Cell.X, Entry.Cell.Y, Entry.Kind, Neighbor.X, Neighbor.Y, NeighborEntry->Kind));
			}

			const UStaticMeshComponent* CompA = FoundByCell.FindRef(Entry.Cell);
			const UStaticMeshComponent* CompB = FoundByCell.FindRef(Neighbor);
			float CenterErrorCm = -1.0f;
			float FloorErrorCm = -1.0f;
			bool bAlignmentOk = false;
			if (CompA && CompB)
			{
				const FTransform ActorXf = Station->GetActorTransform();
				const FVector LocalA = ActorXf.InverseTransformPosition(CompA->GetComponentLocation());
				const FVector LocalB = ActorXf.InverseTransformPosition(CompB->GetComponentLocation());
				const FVector ExpectedDelta(Dir.Delta.X * SRStation::CellCm, Dir.Delta.Y * SRStation::CellCm, 0.0f);
				CenterErrorCm = static_cast<float>(FVector::Dist(LocalB - LocalA, ExpectedDelta));
				const FBoxSphereBounds BoundsA = CompA->Bounds;
				const FBoxSphereBounds BoundsB = CompB->Bounds;
				const float FloorA = static_cast<float>(BoundsA.Origin.Z - BoundsA.BoxExtent.Z) + KitFloorShellCm;
				const float FloorB = static_cast<float>(BoundsB.Origin.Z - BoundsB.BoxExtent.Z) + KitFloorShellCm;
				FloorErrorCm = FMath::Abs(FloorA - FloorB);
				MaxSeamCenterErrorCm = FMath::Max(MaxSeamCenterErrorCm, CenterErrorCm);
				MaxSeamFloorErrorCm = FMath::Max(MaxSeamFloorErrorCm, FloorErrorCm);
				bAlignmentOk = CenterErrorCm <= 1.0f && FloorErrorCm <= 0.5f;
			}
			const bool bSeamOk = bJoinOk && bAlignmentOk;
			++SeamTotal;
			SeamOkCount += bSeamOk ? 1 : 0;
			if (!bSeamOk) { ++SeamIssues; }
			const bool bCrossSeam = FCString::Strcmp(Entry.Kind, TEXT("cross")) == 0
				|| FCString::Strcmp(NeighborEntry->Kind, TEXT("cross")) == 0;
			const bool bAirlockSeam = FCString::Strcmp(Entry.Kind, TEXT("airlock")) == 0
				|| FCString::Strcmp(NeighborEntry->Kind, TEXT("airlock")) == 0;
			if (bCrossSeam) { ++CrossSeamTotal; CrossSeamOk += bSeamOk ? 1 : 0; }
			if (bAirlockSeam) { ++AirlockSeamTotal; AirlockSeamOk += bSeamOk ? 1 : 0; }
			if (!bAlignmentOk)
			{
				++SeamFailures;
				Report.Add(FString::Printf(TEXT("FAIL kit review seam alignment: (%d,%d) %s to (%d,%d) %s center_error=%.2f cm floor_error=%.2f cm"),
					Entry.Cell.X, Entry.Cell.Y, Entry.Kind, Neighbor.X, Neighbor.Y, NeighborEntry->Kind,
					CenterErrorCm, FloorErrorCm));
			}
		}
	}
	int32 ReviewDoorOk = 0;
	for (const UStaticMeshComponent* Door : Station->GetKitReviewDoorMeshes())
	{
		bool bDoorOk = Door != nullptr;
		if (Door)
		{
			const UStaticMesh* Mesh = Door->GetStaticMesh();
			const FVector Local = Station->GetActorTransform().InverseTransformPosition(Door->GetComponentLocation());
			bDoorOk = Mesh && Mesh->GetName() == TEXT("SM_Env_Station_AirlockDoor")
				&& Door->GetCollisionEnabled() == ECollisionEnabled::NoCollision
				&& Door->GetMaterial(0) != nullptr
				&& Door->ComponentTags.Contains(FName(TEXT("KitReviewAirlockDoor")))
				&& FMath::Abs(Local.X) <= 1.0f
				&& FMath::Abs(Local.Y - (ASRStationGenerator::KitReviewCenterY + 500.0f)) <= 1.0f
				&& FMath::Abs(Local.Z - ASRStationGenerator::AirlockDoorFloorOffsetCm) <= 1.0f;
		}
		if (bDoorOk) { ++ReviewDoorOk; }
		else
		{
			++Failures;
			Report.Add(TEXT("FAIL kit review airlock door: missing or misplaced blast door at the review airlock"));
		}
	}
	if (ReviewDoorOk != 1)
	{
		++Failures;
		Report.Add(FString::Printf(TEXT("FAIL kit review airlock door: found %d review blast doors, expected 1"), ReviewDoorOk));
	}
	Failures += JoinFailures + SeamFailures;
	Report.Add(FString::Printf(TEXT("Kit review airlock door | closed at review cell | count %d | failures %d"), ReviewDoorOk, Failures));
	Report.Add(FString::Printf(TEXT("Kit review chain | cells %d/%d | joins cross %d/%d, airlock %d/%d, straight %d/%d | failures %d"),
		ReviewParts.Num(), static_cast<int32>(UE_ARRAY_COUNT(Expected)),
		CrossJoins, CrossJoinTotal, AirlockJoins, AirlockJoinTotal, StraightJoins, StraightJoinTotal, Failures));
	Report.Add(FString::Printf(TEXT("Kit review seam alignment | seams %d/%d | cross %d/%d | airlock %d/%d | max center error %.2f cm | max floor top error %.2f cm | failures %d"),
		SeamOkCount, SeamTotal, CrossSeamOk, CrossSeamTotal, AirlockSeamOk, AirlockSeamTotal,
		MaxSeamCenterErrorCm, MaxSeamFloorErrorCm, SeamIssues));
	return Failures;
}

int32 ASRStationCorridorCaptureTest::AuditAirlockDoors(ASRStationGenerator* Station,
	const SRStation::FLayout& Layout, TArray<FString>& Report)
{
	int32 Failures = 0;
	if (!Station)
	{
		Report.Add(TEXT("FAIL airlock blast door: station generator missing"));
		return 1;
	}
	TSet<FIntPoint> AirlockCells;
	for (const SRStation::FCorridor& Corridor : Layout.Corridors)
	{
		for (const FIntPoint& Cell : Corridor.AirlockCells)
		{
			AirlockCells.Add(Cell);
		}
	}
	const TArray<TObjectPtr<UStaticMeshComponent>>& Doors = Station->GetAirlockDoors();
	const FTransform ActorXf = Station->GetActorTransform();
	TSet<FIntPoint> SeenCells;
	int32 DoorPassed = 0;
	float ClosedZ = 0.0f;
	for (int32 Index = 0; Index < Doors.Num(); ++Index)
	{
		const UStaticMeshComponent* Door = Doors[Index];
		bool bPass = Door != nullptr;
		FString Detail;
		if (Door)
		{
			const UStaticMesh* Mesh = Door->GetStaticMesh();
			const FString MeshName = Mesh ? Mesh->GetName() : FString(TEXT("None"));
			const FVector Local = ActorXf.InverseTransformPosition(Door->GetComponentLocation());
			const FIntPoint Cell(FMath::RoundToInt(Local.X / SRStation::CellCm + 19.5f),
				FMath::RoundToInt(Local.Y / SRStation::CellCm + 19.5f));
			const FVector CellMin = SRStation::WorldMin(SRStation::CellRect(Cell));
			const FVector CellMax = SRStation::WorldMax(SRStation::CellRect(Cell));
			const FVector CellCenter((CellMin.X + CellMax.X) * 0.5f, (CellMin.Y + CellMax.Y) * 0.5f, 0.0f);
			const bool bExpectedCell = AirlockCells.Contains(Cell) && !SeenCells.Contains(Cell);
			if (bExpectedCell) { SeenCells.Add(Cell); }
			const bool bMeshOk = MeshName == TEXT("SM_Env_Station_AirlockDoor");
			const bool bPlaceOk = FMath::Abs(Local.X - CellCenter.X) <= 1.0f
				&& FMath::Abs(Local.Y - CellCenter.Y) <= 1.0f
				&& FMath::Abs(Local.Z - ASRStationGenerator::AirlockDoorFloorOffsetCm) <= 1.0f;
			const FVector Scale = Door->GetComponentTransform().GetScale3D();
			const bool bScaleOk = FMath::IsNearlyEqual(Scale.X, 1.0f, 0.001f)
				&& FMath::IsNearlyEqual(Scale.Y, 1.0f, 0.001f) && FMath::IsNearlyEqual(Scale.Z, 1.0f, 0.001f);
			const bool bClosed = Door->GetCollisionEnabled() != ECollisionEnabled::NoCollision;
			const bool bBlocksPawn = bClosed && Door->GetCollisionResponseToChannel(ECC_Pawn) == ECR_Block;
			const bool bBlocksBolt = bClosed && Door->GetCollisionResponseToChannel(ECC_WorldDynamic) == ECR_Block;
			const bool bBlocksAim = bClosed && Door->GetCollisionResponseToChannel(ECC_Visibility) == ECR_Block;
			const bool bTagsOk = Door->ComponentTags.Contains(FName(TEXT("VisualAirlockDoor")))
				&& Door->ComponentTags.Contains(FName(TEXT("AirlockBlastDoor")));
			const bool bMaterialOk = Door->GetMaterial(0) != nullptr;
			bPass = bExpectedCell && bMeshOk && bPlaceOk && bScaleOk && bBlocksPawn && bBlocksBolt
				&& bBlocksAim && bTagsOk && bMaterialOk;
			ClosedZ = static_cast<float>(Local.Z);
			Detail = FString::Printf(TEXT("%s airlock door %d: cell=(%d,%d) mesh=%s local=(%.0f,%.0f,%.2f) scale=(%.3f,%.3f,%.3f) pawnBlock=%s boltBlock=%s aimBlock=%s tags=%d material=%s"),
				bPass ? TEXT("PASS") : TEXT("FAIL"), Index + 1, Cell.X, Cell.Y, *MeshName, Local.X, Local.Y, Local.Z,
				Scale.X, Scale.Y, Scale.Z, bBlocksPawn ? TEXT("yes") : TEXT("no"),
				bBlocksBolt ? TEXT("yes") : TEXT("no"), bBlocksAim ? TEXT("yes") : TEXT("no"),
				bTagsOk ? 1 : 0, bMaterialOk ? TEXT("set") : TEXT("missing"));
		}
		else
		{
			Detail = FString::Printf(TEXT("FAIL airlock door %d: component is null"), Index + 1);
		}
		if (!bPass) { ++Failures; }
		else { ++DoorPassed; }
		Report.Add(Detail);
		UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[StationCorridorCapture] %s"), *Detail);
	}
	for (const FIntPoint& Cell : AirlockCells)
	{
		if (!SeenCells.Contains(Cell))
		{
			++Failures;
			Report.Add(FString::Printf(TEXT("FAIL airlock door: live airlock cell (%d,%d) has no blast door"), Cell.X, Cell.Y));
		}
	}
	if (Doors.Num() != AirlockCells.Num())
	{
		++Failures;
		Report.Add(FString::Printf(TEXT("FAIL airlock door: %d doors for %d live airlock cells"), Doors.Num(), AirlockCells.Num()));
	}
	int32 OpenPassed = 0;
	int32 AudioOpens = 0;
	int32 AudioCloses = 0;
	float MaxSlideErrorCm = 0.0f;
	float MaxCloseErrorCm = 0.0f;
	USRStationAudioComponent* Audio = Station->GetStationAudio();
	const int32 AudioOpenBefore = Audio ? Audio->GetAirlockDoorOpenCount() : 0;
	const int32 AudioCloseBefore = Audio ? Audio->GetAirlockDoorCloseCount() : 0;
	if (Doors.Num() > 0)
	{
		TArray<FVector> ClosedLocations;
		for (const UStaticMeshComponent* Door : Doors)
		{
			ClosedLocations.Add(Door ? Door->GetComponentLocation() : FVector::ZeroVector);
		}
		APlayerController* PC = GetPC();
		APawn* Pawn = PC ? PC->GetPawn() : nullptr;
		if (!Pawn)
		{
			++Failures;
			Report.Add(TEXT("FAIL airlock door: no player pawn for the proximity open check"));
		}
		else
		{
			const FVector SavedPawnLocation = Pawn->GetActorLocation();
			const FRotator SavedPawnRotation = Pawn->GetActorRotation();
			const FVector FarLocation(1.0e7f, 1.0e7f, 100.0f);
			for (int32 Index = 0; Index < Doors.Num(); ++Index)
			{
				if (!Doors[Index]) { continue; }
				Pawn->SetActorLocation(FVector(ClosedLocations[Index].X, ClosedLocations[Index].Y, 100.0f),
					false, nullptr, ETeleportType::TeleportPhysics);
				Station->Tick(0.5f);
				const FVector OpenLocation = Doors[Index]->GetComponentLocation();
				const float Rise = static_cast<float>(OpenLocation.Z - ClosedLocations[Index].Z);
				const float SlideError = FMath::Abs(Rise - ASRStationGenerator::AirlockDoorSlideCm);
				const float LateralError = static_cast<float>(FVector::Dist2D(OpenLocation, ClosedLocations[Index]));
				const bool bCollisionOff = Doors[Index]->GetCollisionEnabled() == ECollisionEnabled::NoCollision;
				MaxSlideErrorCm = FMath::Max(MaxSlideErrorCm, SlideError);
				if (SlideError <= 1.0f && LateralError <= 0.1f && bCollisionOff)
				{
					++OpenPassed;
				}
				else
				{
					++Failures;
					Report.Add(FString::Printf(TEXT("FAIL airlock door: door %d proximity open slide %.1f cm, expected %.1f cm, lateral %.2f cm, collision off %s"),
						Index + 1, Rise, ASRStationGenerator::AirlockDoorSlideCm, LateralError,
						bCollisionOff ? TEXT("yes") : TEXT("no")));
				}
				Pawn->SetActorLocation(FarLocation, false, nullptr, ETeleportType::TeleportPhysics);
				Station->Tick(0.5f);
				const float CloseError = static_cast<float>(FVector::Dist(Doors[Index]->GetComponentLocation(), ClosedLocations[Index]));
				const bool bCollisionOnAgain = Doors[Index]->GetCollisionEnabled() != ECollisionEnabled::NoCollision;
				const bool bBlocksAgain = bCollisionOnAgain
					&& Doors[Index]->GetCollisionResponseToChannel(ECC_Pawn) == ECR_Block
					&& Doors[Index]->GetCollisionResponseToChannel(ECC_WorldDynamic) == ECR_Block
					&& Doors[Index]->GetCollisionResponseToChannel(ECC_Visibility) == ECR_Block;
				MaxCloseErrorCm = FMath::Max(MaxCloseErrorCm, CloseError);
				if (CloseError > 0.1f || !bBlocksAgain)
				{
					++Failures;
					Report.Add(FString::Printf(TEXT("FAIL airlock door: door %d did not close, error %.2f cm, pawn/bolt/aim block %s"),
						Index + 1, CloseError, bBlocksAgain ? TEXT("yes") : TEXT("no")));
				}
			}
			Pawn->SetActorLocation(SavedPawnLocation, false, nullptr, ETeleportType::TeleportPhysics);
			Pawn->SetActorRotation(SavedPawnRotation);
		}
		AudioOpens = Audio ? Audio->GetAirlockDoorOpenCount() - AudioOpenBefore : 0;
		AudioCloses = Audio ? Audio->GetAirlockDoorCloseCount() - AudioCloseBefore : 0;
		if (!Audio || AudioOpens != Doors.Num() || AudioCloses != Doors.Num())
		{
			++Failures;
			Report.Add(FString::Printf(TEXT("FAIL airlock door: audio cues open %d close %d, expected %d/%d"),
				AudioOpens, AudioCloses, Doors.Num(), Doors.Num()));
		}
	}
	Report.Add(FString::Printf(TEXT("Airlock blast door | live cells %d | doors %d/%d | mesh SM_Env_Station_AirlockDoor | closed z %.1f | open slide %.1f cm | proximal open %d/%d | audio open/close %d/%d | max slide error %.2f cm | close error %.2f cm | failures %d"),
		AirlockCells.Num(), DoorPassed, Doors.Num(), ClosedZ, ASRStationGenerator::AirlockDoorSlideCm,
		OpenPassed, Doors.Num(), AudioOpens, AudioCloses, MaxSlideErrorCm, MaxCloseErrorCm, Failures));
	return Failures;
}

int32 ASRStationCorridorCaptureTest::AuditVisualCargoBays(ASRStationGenerator* Station,
	const SRStation::FLayout& Layout, TArray<FString>& Report)
{
	const TArray<TObjectPtr<UStaticMeshComponent>>& CargoParts = Station->GetVisualCargoBayMeshes();
	TArray<FVector> RoomCenters;
	for (const SRStation::FRoom& Room : Layout.Rooms)
	{
		if (Room.Role != SRStation::ERoomRole::Cargo)
		{
			continue;
		}
		const FVector Min = SRStation::WorldMin(Room.Cells);
		const FVector Max = SRStation::WorldMax(Room.Cells);
		RoomCenters.Add(FVector((Min.X + Max.X) * 0.5f, (Min.Y + Max.Y) * 0.5f, 0.0f));
	}
	TArray<bool> MatchedRooms;
	MatchedRooms.Init(false, RoomCenters.Num());
	int32 Failures = 0;
	int32 Index = 0;
	const float ActorZ = static_cast<float>(Station->GetActorLocation().Z);
	for (const UStaticMeshComponent* Comp : CargoParts)
	{
		bool bPass = Comp != nullptr;
		FString Detail;
		if (Comp)
		{
			const UStaticMesh* Mesh = Comp->GetStaticMesh();
			const FString MeshName = Mesh ? Mesh->GetName() : FString(TEXT("None"));
			const FVector Local = Station->GetActorTransform().InverseTransformPosition(Comp->GetComponentLocation());
			const FVector Scale = Comp->GetComponentTransform().GetScale3D();
			const FBoxSphereBounds Bounds = Comp->Bounds;
			const FVector Size = Bounds.BoxExtent * 2.0f;
			const float LocalMinZ = static_cast<float>(Bounds.Origin.Z - Bounds.BoxExtent.Z) - ActorZ;
			const float FloorTopZ = LocalMinZ + KitFloorShellCm;
			int32 RoomIndex = INDEX_NONE;
			for (int32 Candidate = 0; Candidate < RoomCenters.Num(); ++Candidate)
			{
				if (!MatchedRooms[Candidate]
					&& FMath::Abs(Local.X - RoomCenters[Candidate].X) <= 2.0f
					&& FMath::Abs(Local.Y - RoomCenters[Candidate].Y) <= 2.0f)
				{
					RoomIndex = Candidate;
					break;
				}
			}
			const bool bRoomMatch = RoomIndex != INDEX_NONE;
			if (bRoomMatch) { MatchedRooms[RoomIndex] = true; }
			const bool bMeshOk = MeshName == TEXT("SM_Env_Station_CargoBay");
			const bool bSizeOk = FMath::Abs(Size.X - 800.0f) <= 2.0f && FMath::Abs(Size.Y - 800.0f) <= 2.0f
				&& FMath::Abs(Size.Z - 400.0f) <= 2.0f;
			const bool bScaleOk = FMath::IsNearlyEqual(Scale.X, 1.0f, 0.001f)
				&& FMath::IsNearlyEqual(Scale.Y, 1.0f, 0.001f) && FMath::IsNearlyEqual(Scale.Z, 1.0f, 0.001f);
			const bool bZOk = FMath::Abs(Local.Z + KitFloorShellCm) <= 1.0f && FMath::Abs(FloorTopZ) <= 0.5f;
			const bool bCollisionOk = Comp->GetCollisionEnabled() != ECollisionEnabled::NoCollision
				&& Comp->GetCollisionProfileName() == FName(TEXT("BlockAll"));
			const bool bTagsOk = Comp->ComponentTags.Contains(FName(TEXT("VisualCargoBayKit")))
				&& Comp->ComponentTags.Contains(FName(TEXT("CargoBayKit")));
			const bool bMaterialOk = Comp->GetNumMaterials() > 0 && Comp->GetMaterial(0) != nullptr
				&& (!Station->IsCorporate() || Cast<UMaterialInstanceDynamic>(Comp->GetMaterial(0)) != nullptr);
			bPass = bMeshOk && bSizeOk && bScaleOk && bZOk && bCollisionOk && bRoomMatch && bTagsOk && bMaterialOk;
			Detail = FString::Printf(TEXT("%s cargo bay %d: room=%d center=(%.0f,%.0f) local=(%.0f,%.0f,%.1f) mesh=%s size=%.1fx%.1fx%.1f scale=(%.3f,%.3f,%.3f) floor_top=%.2f collision=%s tags=%d material=%s"),
				bPass ? TEXT("PASS") : TEXT("FAIL"), Index + 1, RoomIndex,
				RoomIndex != INDEX_NONE ? RoomCenters[RoomIndex].X : 0.0f,
				RoomIndex != INDEX_NONE ? RoomCenters[RoomIndex].Y : 0.0f,
				Local.X, Local.Y, Local.Z, *MeshName, Size.X, Size.Y, Size.Z, Scale.X, Scale.Y, Scale.Z,
				FloorTopZ, *Comp->GetCollisionProfileName().ToString(), bTagsOk ? 1 : 0,
				bMaterialOk ? TEXT("set") : TEXT("missing"));
		}
		else
		{
			Detail = FString::Printf(TEXT("FAIL cargo bay %d: component is null"), Index + 1);
		}
		if (!bPass) { ++Failures; }
		Report.Add(Detail);
		UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[StationCorridorCapture] %s"), *Detail);
		++Index;
	}
	for (int32 RoomIndex = 0; RoomIndex < MatchedRooms.Num(); ++RoomIndex)
	{
		if (!MatchedRooms[RoomIndex])
		{
			++Failures;
			Report.Add(FString::Printf(TEXT("FAIL cargo bay: Cargo room %d at (%.0f,%.0f) has no cargo bay shell"),
				RoomIndex, RoomCenters[RoomIndex].X, RoomCenters[RoomIndex].Y));
		}
	}
	int32 MatchedCount = 0;
	for (const bool bSeen : MatchedRooms)
	{
		MatchedCount += bSeen ? 1 : 0;
	}
	Report.Add(FString::Printf(TEXT("Cargo bay placement | rooms %d/%d | mesh SM_Env_Station_CargoBay | size 800x800x400 | floor_top=0 | collision=BlockAll | failures %d"),
		MatchedCount, RoomCenters.Num(), Failures));
	return Failures;
}

int32 ASRStationCorridorCaptureTest::AuditPlacedKitModules(ASRStationGenerator* Station,
	const SRStation::FLayout& Layout, TArray<FString>& Report)
{
	static const TCHAR* ModuleNames[] = {
		TEXT("SM_Env_Station_CorridorStraight"), TEXT("SM_Env_Station_CorridorCorner"),
		TEXT("SM_Env_Station_JunctionT"), TEXT("SM_Env_Station_JunctionCross"),
		TEXT("SM_Env_Station_Airlock"), TEXT("SM_Env_Station_CargoBay")
	};
	auto ModuleIndex = [](const FString& MeshName) -> int32
	{
		for (int32 Index = 0; Index < UE_ARRAY_COUNT(ModuleNames); ++Index)
		{
			if (MeshName == ModuleNames[Index]) { return Index; }
		}
		return INDEX_NONE;
	};

	int32 Counts[UE_ARRAY_COUNT(ModuleNames)] = {};
	int32 Failures = 0;
	int32 PlacedMaterials = 0;
	int32 PlacedMaterialsOk = 0;
	auto CheckPlacedMaterial = [Station, &Report, &Failures, &PlacedMaterials, &PlacedMaterialsOk](
		const UStaticMeshComponent* Comp, const FString& MeshName, const FVector& Local)
	{
		++PlacedMaterials;
		bool bMaterialOk = false;
		FString MaterialNote = TEXT("none");
		UMaterialInterface* Mat = Comp ? Comp->GetMaterial(0) : nullptr;
		if (!Mat)
		{
			MaterialNote = TEXT("missing");
		}
		else if (Station->IsCorporate())
		{
			const bool bDynamic = Cast<UMaterialInstanceDynamic>(Mat) != nullptr;
			const bool bTagged = Comp->ComponentTags.Contains(FName(TEXT("CorporateSurface")));
			bMaterialOk = bDynamic && bTagged;
			MaterialNote = bDynamic ? TEXT("clean_dynamic") : TEXT("not_dynamic");
		}
		else
		{
			// Derelict stations use a grimy dynamic instance whose parent is the grime
			// master M_SR_Surface. The rust and wear noise must be on and the kit atlas
			// mix low so the clean atlas does not show through.
			const UMaterial* Master = Mat->GetBaseMaterial();
			const bool bMasterOk = Master && Master->GetName() == TEXT("M_SR_Surface");
			const UMaterialInstanceDynamic* Mid = Cast<UMaterialInstanceDynamic>(Mat);
			const bool bGrimeTag = Comp->ComponentTags.Contains(FName(TEXT("GrimeSurface")));
			bool bNoiseOk = false;
			bool bAtlasOk = false;
			if (Mid)
			{
				float RustStrength = 0.0f;
				float WearStrength = 0.0f;
				float AtlasStrength = 1.0f;
				Mid->GetScalarParameterValue(FHashedMaterialParameterInfo(FName(TEXT("RustStrength"))), RustStrength);
				Mid->GetScalarParameterValue(FHashedMaterialParameterInfo(FName(TEXT("WearStrength"))), WearStrength);
				Mid->GetScalarParameterValue(FHashedMaterialParameterInfo(FName(TEXT("BaseColorMapStrength"))), AtlasStrength);
				bNoiseOk = RustStrength > 0.0f && WearStrength > 0.0f;
				bAtlasOk = AtlasStrength <= 0.25f;
			}
			bMaterialOk = bMasterOk && Mid != nullptr && bGrimeTag && bNoiseOk && bAtlasOk;
			MaterialNote = FString::Printf(TEXT("%s parent=%s grime=%d noise=%d atlas=%d"), *Mat->GetName(),
				(Mid && Mid->Parent) ? *Mid->Parent->GetName() : TEXT("none"), bGrimeTag ? 1 : 0, bNoiseOk ? 1 : 0, bAtlasOk ? 1 : 0);
		}
		if (bMaterialOk)
		{
			++PlacedMaterialsOk;
		}
		else
		{
			++Failures;
			Report.Add(FString::Printf(TEXT("FAIL placed kit material: mesh=%s cell=(%.0f,%.0f) material=%s"),
				*MeshName, Local.X, Local.Y, *MaterialNote));
		}
	};

	TSet<FIntPoint> CorridorCells;
	TSet<FIntPoint> DoorCells;
	BuildCellSets(Layout, CorridorCells, DoorCells);
	TMap<FIntPoint, const UStaticMeshComponent*> CorridorByCell;
	TMap<FIntPoint, int32> ActualCorridorMasks;
	TMap<FIntPoint, FString> CorridorNames;
	TMap<const UStaticMesh*, FMeshPortalInfo> PortalCache;
	for (const UStaticMeshComponent* Comp : Station->GetVisualCorridorMeshes())
	{
		if (!Comp) { continue; }
		const UStaticMesh* Mesh = Comp->GetStaticMesh();
		const FString MeshName = Mesh ? Mesh->GetName() : FString(TEXT("None"));
		const int32 Module = ModuleIndex(MeshName);
		if (Module != INDEX_NONE) { ++Counts[Module]; }
		const FVector Location = Comp->GetComponentLocation();
		const FIntPoint Cell(FMath::RoundToInt(Location.X / SRStation::CellCm + 19.5f),
			FMath::RoundToInt(Location.Y / SRStation::CellCm + 19.5f));
		CorridorByCell.Add(Cell, Comp);
		CorridorNames.Add(Cell, MeshName);
		if (Mesh)
		{
			FMeshPortalInfo PortalInfo;
			if (const FMeshPortalInfo* Cached = PortalCache.Find(Mesh)) { PortalInfo = *Cached; }
			else { PortalInfo = ReadMeshPortals(Mesh); PortalCache.Add(Mesh, PortalInfo); }
			ActualCorridorMasks.Add(Cell, PortalInfo.bGeometryOk
				? WorldPortalMask(PortalInfo.LocalMask, Comp->GetComponentTransform().GetRotation()) : 0);
		}
		CheckPlacedMaterial(Comp, MeshName, FVector(Location.X, Location.Y, 0.0f));
	}
	for (const UStaticMeshComponent* Comp : Station->GetVisualCargoBayMeshes())
	{
		if (!Comp) { continue; }
		const UStaticMesh* Mesh = Comp->GetStaticMesh();
		const FString MeshName = Mesh ? Mesh->GetName() : FString(TEXT("None"));
		const int32 Module = ModuleIndex(MeshName);
		if (Module != INDEX_NONE) { ++Counts[Module]; }
		const FVector Local = Station->GetActorTransform().InverseTransformPosition(Comp->GetComponentLocation());
		CheckPlacedMaterial(Comp, MeshName, Local);
	}

	int32 PlacedModules = 0;
	for (int32 Index = 0; Index < UE_ARRAY_COUNT(ModuleNames); ++Index)
	{
		if (Counts[Index] > 0) { ++PlacedModules; }
		else
		{
			++Failures;
			Report.Add(FString::Printf(TEXT("FAIL playable station kit: missing %s"), ModuleNames[Index]));
		}
	}

	int32 TotalJoins = 0;
	int32 JoinedEdges = 0;
	int32 CrossStraightTotal = 0;
	int32 CrossStraightJoined = 0;
	int32 CrossAirlockTotal = 0;
	int32 CrossAirlockJoined = 0;
	const FIntPoint JoinDirs[] = { FIntPoint(1, 0), FIntPoint(0, 1) };
	const int32 JoinBits[] = { OpenPlusX, OpenPlusY };
	const int32 JoinOpposites[] = { OpenMinusX, OpenMinusY };
	for (const FIntPoint& Cell : CorridorCells)
	{
		for (int32 DirIndex = 0; DirIndex < 2; ++DirIndex)
		{
			const FIntPoint Neighbor = Cell + JoinDirs[DirIndex];
			if (!CorridorCells.Contains(Neighbor)) { continue; }
			++TotalJoins;
			const int32 MaskA = ActualCorridorMasks.FindRef(Cell);
			const int32 MaskB = ActualCorridorMasks.FindRef(Neighbor);
			const bool bJoinOk = CorridorByCell.Contains(Cell) && CorridorByCell.Contains(Neighbor)
				&& (MaskA & JoinBits[DirIndex]) != 0 && (MaskB & JoinOpposites[DirIndex]) != 0;
			if (bJoinOk) { ++JoinedEdges; }
			else
			{
				++Failures;
				Report.Add(FString::Printf(TEXT("FAIL station corridor join: cells (%d,%d) to (%d,%d)"),
					Cell.X, Cell.Y, Neighbor.X, Neighbor.Y));
			}
			const FString& NameA = CorridorNames.FindRef(Cell);
			const FString& NameB = CorridorNames.FindRef(Neighbor);
			const bool bCrossA = NameA == ModuleNames[3];
			const bool bCrossB = NameB == ModuleNames[3];
			const bool bStraightA = NameA == ModuleNames[0];
			const bool bStraightB = NameB == ModuleNames[0];
			const bool bAirlockA = NameA == ModuleNames[4];
			const bool bAirlockB = NameB == ModuleNames[4];
			if ((bCrossA && bStraightB) || (bStraightA && bCrossB))
			{
				++CrossStraightTotal; CrossStraightJoined += bJoinOk ? 1 : 0;
			}
			if ((bCrossA && bAirlockB) || (bAirlockA && bCrossB))
			{
				++CrossAirlockTotal; CrossAirlockJoined += bJoinOk ? 1 : 0;
			}
		}
	}

	int32 CargoSeamsTotal = 0;
	int32 CargoSeamsOk = 0;
	for (const UStaticMeshComponent* Comp : Station->GetVisualCargoBayMeshes())
	{
		if (!Comp) { continue; }
		++CargoSeamsTotal;
		const FVector Local = Station->GetActorTransform().InverseTransformPosition(Comp->GetComponentLocation());
		const FBoxSphereBounds Bounds = Comp->Bounds;
		const float LocalMinZ = static_cast<float>(Bounds.Origin.Z - Bounds.BoxExtent.Z)
			- static_cast<float>(Station->GetActorLocation().Z);
		bool bInsideCargoRoom = false;
		for (const SRStation::FRoom& Room : Layout.Rooms)
		{
			if (Room.Role != SRStation::ERoomRole::Cargo) { continue; }
			const FVector Min = SRStation::WorldMin(Room.Cells);
			const FVector Max = SRStation::WorldMax(Room.Cells);
			bInsideCargoRoom = Local.X - 400.0f >= Min.X - 1.0f && Local.X + 400.0f <= Max.X + 1.0f
				&& Local.Y - 400.0f >= Min.Y - 1.0f && Local.Y + 400.0f <= Max.Y + 1.0f;
			if (bInsideCargoRoom) { break; }
		}
		const bool bSeamOk = bInsideCargoRoom && FMath::Abs(LocalMinZ + KitFloorShellCm) <= 0.5f;
		if (bSeamOk) { ++CargoSeamsOk; }
		else
		{
			++Failures;
			Report.Add(FString::Printf(TEXT("FAIL cargo bay room seam: center=(%.0f,%.0f) inside_room=%d floor_top=%.2f"),
				Local.X, Local.Y, bInsideCargoRoom ? 1 : 0, LocalMinZ + KitFloorShellCm));
		}
	}

	Report.Add(FString::Printf(TEXT("Playable station kit modules | straight %d | corner %d | T %d | cross %d | airlock %d | cargo bay %d | modules %d/6 | placed textures %d/%d | failures %d"),
		Counts[0], Counts[1], Counts[2], Counts[3], Counts[4], Counts[5], PlacedModules,
		PlacedMaterialsOk, PlacedMaterials, Failures));
	Report.Add(FString::Printf(TEXT("Station kit joins | corridor joins %d/%d | cross-straight %d/%d | cross-airlock %d/%d | cargo bay floor seams %d/%d | failures %d"),
		JoinedEdges, TotalJoins, CrossStraightJoined, CrossStraightTotal, CrossAirlockJoined, CrossAirlockTotal,
		CargoSeamsOk, CargoSeamsTotal, Failures));
	return Failures;
}

void ASRStationCorridorCaptureTest::AddCorridorShots(const FString& Prefix, const SRStation::FCorridor& Corridor)
{
	const FVector Min = SRStation::WorldMin(Corridor.Cells);
	const FVector Max = SRStation::WorldMax(Corridor.Cells);
	const bool bAlongX = (Max.X - Min.X) >= (Max.Y - Min.Y);
	const float CenterX = (Min.X + Max.X) * 0.5f;
	const float CenterY = (Min.Y + Max.Y) * 0.5f;
	const float Length = bAlongX ? (Max.X - Min.X) : (Max.Y - Min.Y);

	auto Point = [&](float Along, float Lateral, float Height)
	{
		return bAlongX ? FVector(Min.X + Along, CenterY + Lateral, Height)
			: FVector(CenterX + Lateral, Min.Y + Along, Height);
	};
	auto Add = [this](const FString& Name, const FVector& Camera, const FVector& Target, float Fov)
	{
		FShot Shot;
		Shot.Name = Name;
		Shot.CameraPos = Camera;
		Shot.Target = Target;
		Shot.Fov = Fov;
		Shots.Add(Shot);
	};

	const float SafeLength = FMath::Max(Length, 500.0f);
	Add(Prefix + TEXT("_Down_A"), Point(140.0f, 0.0f, 205.0f), Point(SafeLength - 110.0f, 0.0f, 195.0f), 82.0f);
	Add(Prefix + TEXT("_Down_B"), Point(SafeLength - 140.0f, 0.0f, 205.0f), Point(110.0f, 0.0f, 195.0f), 82.0f);
	Add(Prefix + TEXT("_End_Door"), Point(300.0f, 70.0f, 195.0f), Point(-25.0f, 185.0f, 190.0f), 78.0f);
	Add(Prefix + TEXT("_Seam_Mid"), Point(430.0f, 0.0f, 155.0f), Point(525.0f, -200.0f, 40.0f), 72.0f);
	Add(Prefix + TEXT("_Seam_Floor"), Point(310.0f, -90.0f, 95.0f), Point(500.0f, -215.0f, 45.0f), 65.0f);
}

void ASRStationCorridorCaptureTest::BuildShots(const SRStation::FLayout& Layout)
{
	if (IsLightingCapture())
	{
		BuildLightingShots(Layout);
		return;
	}
	const SRStation::FCorridor* BestX = nullptr;
	const SRStation::FCorridor* BestY = nullptr;
	float BestXLength = 0.0f;
	float BestYLength = 0.0f;
	for (const SRStation::FCorridor& Corridor : Layout.Corridors)
	{
		const FVector Min = SRStation::WorldMin(Corridor.Cells);
		const FVector Max = SRStation::WorldMax(Corridor.Cells);
		if (Corridor.CellList.Num() > 0)
		{
			continue;
		}
		const float LengthX = Max.X - Min.X;
		const float LengthY = Max.Y - Min.Y;
		if (LengthX >= LengthY && LengthX > BestXLength)
		{
			BestXLength = LengthX;
			BestX = &Corridor;
		}
		else if (LengthY > LengthX && LengthY > BestYLength)
		{
			BestYLength = LengthY;
			BestY = &Corridor;
		}
	}
	if (BestX)
	{
		AddCorridorShots(TEXT("CorridorX"), *BestX);
	}
	if (BestY)
	{
		AddCorridorShots(TEXT("CorridorY"), *BestY);
	}
	{
		TSet<FIntPoint> CorridorCells;
		TSet<FIntPoint> DoorCells;
		TSet<FIntPoint> LayoutAirlockCells;
		BuildCellSets(Layout, CorridorCells, DoorCells);
		for (const SRStation::FCorridor& Corridor : Layout.Corridors)
		{
			for (const FIntPoint& Cell : Corridor.AirlockCells) { LayoutAirlockCells.Add(Cell); }
		}
		bool bCornerAdded = false;
		bool bTeeAdded = false;
		bool bCrossAdded = false;
		for (const FIntPoint& Cell : CorridorCells)
		{
			const int32 Mask = LogicalOpeningMaskForCell(Layout, CorridorCells, DoorCells, Cell);
			const FString MeshName = ExpectedKitMesh(Mask);
			const bool bCorner = MeshName == TEXT("SM_Env_Station_CorridorCorner");
			const bool bTee = MeshName == TEXT("SM_Env_Station_JunctionT");
			const bool bCross = MeshName == TEXT("SM_Env_Station_JunctionCross");
			if ((!bCorner || bCornerAdded) && (!bTee || bTeeAdded) && (!bCross || bCrossAdded))
			{
				continue;
			}
			const FVector Min = SRStation::WorldMin(SRStation::CellRect(Cell));
			const FVector Max = SRStation::WorldMax(SRStation::CellRect(Cell));
			const FVector Center((Min.X + Max.X) * 0.5f, (Min.Y + Max.Y) * 0.5f, 190.0f);
			FVector ArmDir(0.0f, 1.0f, 0.0f);
			if (bCross)
			{
				// Stand in an open arm that is not an airlock cell, so the blast door
				// does not hide the cross junction from the camera. Prefer the west arm
				// so the view crosses the junction toward the clean airlock face.
				const FIntPoint CrossDirs[] = { FIntPoint(-1, 0), FIntPoint(0, 1), FIntPoint(0, -1), FIntPoint(1, 0) };
				const int32 CrossBits[] = { OpenMinusX, OpenPlusY, OpenMinusY, OpenPlusX };
				bool bPicked = false;
				for (int32 DirIndex = 0; DirIndex < 4; ++DirIndex)
				{
					const FIntPoint Neighbor = Cell + CrossDirs[DirIndex];
					if ((Mask & CrossBits[DirIndex]) != 0 && CorridorCells.Contains(Neighbor)
						&& !LayoutAirlockCells.Contains(Neighbor))
					{
						ArmDir = FVector(CrossDirs[DirIndex].X, CrossDirs[DirIndex].Y, 0.0f);
						bPicked = true;
						break;
					}
				}
				if (!bPicked)
				{
					if (Mask & OpenPlusX) { ArmDir = FVector(1.0f, 0.0f, 0.0f); }
					else if (Mask & OpenMinusX) { ArmDir = FVector(-1.0f, 0.0f, 0.0f); }
				}
			}
			else if (Mask & OpenPlusY) { ArmDir = FVector(0.0f, 1.0f, 0.0f); }
			else if (Mask & OpenPlusX) { ArmDir = FVector(1.0f, 0.0f, 0.0f); }
			else if (Mask & OpenMinusY) { ArmDir = FVector(0.0f, -1.0f, 0.0f); }
			else { ArmDir = FVector(-1.0f, 0.0f, 0.0f); }
			FShot KitShot;
			KitShot.Name = bCorner ? TEXT("Kit_Corner") : (bTee ? TEXT("Kit_JunctionT") : TEXT("Kit_JunctionCross"));
			KitShot.CameraPos = Center + ArmDir * (bCross ? 640.0f : 300.0f) + FVector(0.0f, 0.0f, 15.0f);
			KitShot.Target = Center;
			if (bCorner || bTee || bCross)
			{
				// Stand on a perpendicular open arm, away from the growth on walls,
				// so the clean kit faces and open arms stay in view.
				FVector OtherOpenDir(0.0f, 0.0f, 0.0f);
				const FVector OpenDirs[] = { FVector(1.0f, 0.0f, 0.0f), FVector(-1.0f, 0.0f, 0.0f),
					FVector(0.0f, 1.0f, 0.0f), FVector(0.0f, -1.0f, 0.0f) };
				for (const FVector& Dir : OpenDirs)
				{
					if (Dir == ArmDir || Dir == -ArmDir) { continue; }
					const FIntPoint Neighbor = Cell + FIntPoint(FMath::RoundToInt(Dir.X), FMath::RoundToInt(Dir.Y));
					if (!CorridorCells.Contains(Neighbor) || LayoutAirlockCells.Contains(Neighbor)) { continue; }
					if ((Mask & OpenPlusX) && Dir.X > 0.5f) { OtherOpenDir = Dir; break; }
					if ((Mask & OpenMinusX) && Dir.X < -0.5f) { OtherOpenDir = Dir; break; }
					if ((Mask & OpenPlusY) && Dir.Y > 0.5f) { OtherOpenDir = Dir; break; }
					if ((Mask & OpenMinusY) && Dir.Y < -0.5f) { OtherOpenDir = Dir; break; }
				}
				KitShot.CameraPos = Center + ArmDir * 300.0f + OtherOpenDir * 120.0f + FVector(0.0f, 0.0f, 15.0f);
				KitShot.Target = Center + OtherOpenDir * 20.0f;
			}
			KitShot.Fov = 88.0f;
			// Hide alien growth for the corner and T seam views so it does not block the kit.
			KitShot.bHideAlienDamage = bCorner || bTee;
			Shots.Add(KitShot);
			if (bCorner) { bCornerAdded = true; }
			if (bTee) { bTeeAdded = true; }
			if (bCross) { bCrossAdded = true; }
			if (bCornerAdded && bTeeAdded && bCrossAdded) { break; }
		}

		/** Stand in the open neighbour and look into the placed airlock door and joins. */
		bool bAirlockShotAdded = false;
		for (const FIntPoint& Cell : LayoutAirlockCells)
		{
			const int32 Mask = LogicalOpeningMaskForCell(Layout, CorridorCells, DoorCells, Cell);
			FVector OpenDir = FVector::ZeroVector;
			if (Mask & OpenPlusY) { OpenDir = FVector(0.0f, 1.0f, 0.0f); }
			else if (Mask & OpenPlusX) { OpenDir = FVector(1.0f, 0.0f, 0.0f); }
			else if (Mask & OpenMinusY) { OpenDir = FVector(0.0f, -1.0f, 0.0f); }
			else if (Mask & OpenMinusX) { OpenDir = FVector(-1.0f, 0.0f, 0.0f); }
			if (OpenDir.IsNearlyZero()) { continue; }
			const FVector Min = SRStation::WorldMin(SRStation::CellRect(Cell));
			const FVector Max = SRStation::WorldMax(SRStation::CellRect(Cell));
			const FVector Center((Min.X + Max.X) * 0.5f, (Min.Y + Max.Y) * 0.5f, 190.0f);
			FShot AirlockShot;
			AirlockShot.Name = TEXT("Kit_Airlock");
			AirlockShot.CameraPos = Center + OpenDir * 430.0f + FVector(0.0f, 0.0f, 15.0f);
			AirlockShot.Target = Center;
			AirlockShot.Fov = 86.0f;
			Shots.Add(AirlockShot);
			const FVector Lateral(-OpenDir.Y, OpenDir.X, 0.0f);
			FShot JoinShot;
			JoinShot.Name = TEXT("Kit_Airlock_Join");
			// Stand back in the open corridor neighbour, slightly off the centre line,
			// and look at the seam plane where the corridor kit ends and the airlock
			// cell begins. The corridor walls and ceiling frame the portal, the floor
			// trim marks the join and the hazard-striped blast door sits beyond.
			JoinShot.CameraPos = Center + OpenDir * 650.0f + Lateral * 45.0f + FVector(0.0f, 0.0f, 15.0f);
			JoinShot.Target = Center + OpenDir * 250.0f + FVector(0.0f, 0.0f, -5.0f);
			JoinShot.Fov = 82.0f;
			Shots.Add(JoinShot);
			FShot OpenShot = AirlockShot;
			OpenShot.Name = TEXT("Kit_Airlock_Open");
			OpenShot.bOpenAirlockByProximity = true;
			Shots.Add(OpenShot);
			bAirlockShotAdded = true;
			break;
		}
		(void)bAirlockShotAdded;
		for (const FIntPoint& Cell : CorridorCells)
		{
			const int32 Mask = LogicalOpeningMaskForCell(Layout, CorridorCells, DoorCells, Cell);
			if (Mask != (OpenPlusX | OpenMinusX | OpenPlusY | OpenMinusY)) { continue; }
			FVector TrimDir = FVector::ZeroVector;
			for (const FIntPoint& AirlockCell : LayoutAirlockCells)
			{
				const FIntPoint Delta = AirlockCell - Cell;
				if (FMath::Abs(Delta.X) + FMath::Abs(Delta.Y) == 1)
				{
					TrimDir = FVector(Delta.X, Delta.Y, 0.0f);
					break;
				}
			}
			if (TrimDir.IsNearlyZero()) { continue; }
			const FVector Min = SRStation::WorldMin(SRStation::CellRect(Cell));
			const FVector Max = SRStation::WorldMax(SRStation::CellRect(Cell));
			const FVector Center((Min.X + Max.X) * 0.5f, (Min.Y + Max.Y) * 0.5f, 190.0f);
			FShot JoinShot;
			JoinShot.Name = TEXT("Kit_JunctionCross_Join");
			JoinShot.CameraPos = Center - TrimDir * 150.0f + FVector(0.0f, 0.0f, 15.0f);
			JoinShot.Target = Center + TrimDir * 250.0f + FVector(0.0f, 0.0f, -5.0f);
			JoinShot.Fov = 82.0f;
			Shots.Add(JoinShot);
			break;
		}
	}
	{
		int32 AddedRooms = 0;
		bool bAddedDoorShot = false;
		for (const SRStation::FRoom& Room : Layout.Rooms)
		{
			const FVector Min = SRStation::WorldMin(Room.Cells);
			const FVector Max = SRStation::WorldMax(Room.Cells);
			if (AddedRooms < 2)
			{
				FShot RoomShot;
				RoomShot.Name = FString::Printf(TEXT("Room_%s_Wide"), SRStation::RoleName(Room.Role));
				RoomShot.CameraPos = FVector(Min.X + 220.0f, Min.Y + 220.0f, 260.0f);
				RoomShot.Target = FVector(Max.X - 350.0f, Max.Y - 350.0f, 110.0f);
				RoomShot.Fov = 88.0f;
				Shots.Add(RoomShot);
			}
			if (!bAddedDoorShot && Room.Doors.Num() > 0)
			{
				const SRStation::FGridRect& Door = Room.Doors[0];
				const FVector DoorMin = SRStation::WorldMin(Door);
				const FVector DoorMax = SRStation::WorldMax(Door);
				const FVector DoorCenter((DoorMin.X + DoorMax.X) * 0.5f, (DoorMin.Y + DoorMax.Y) * 0.5f, 220.0f);
				FVector Inward(0.0f, 1.0f, 0.0f);
				if (Door.Min.X == Door.Max.X && Door.Min.X == Room.Cells.Max.X) { Inward = FVector(-1.0f, 0.0f, 0.0f); }
				else if (Door.Min.X == Door.Max.X && Door.Min.X == Room.Cells.Min.X) { Inward = FVector(1.0f, 0.0f, 0.0f); }
				else if (Door.Min.Y == Door.Max.Y && Door.Min.Y == Room.Cells.Max.Y) { Inward = FVector(0.0f, -1.0f, 0.0f); }
				else if (Door.Min.Y == Door.Max.Y && Door.Min.Y == Room.Cells.Min.Y) { Inward = FVector(0.0f, 1.0f, 0.0f); }
				FShot DoorShot;
				DoorShot.Name = TEXT("Room_DoorFrame");
				DoorShot.CameraPos = DoorCenter + Inward * 430.0f;
				DoorShot.Target = DoorCenter;
				DoorShot.Fov = 82.0f;
				Shots.Add(DoorShot);
				bAddedDoorShot = true;
			}
			++AddedRooms;
		}
	}
	{
		const SRStation::FRoom* CargoRoom = nullptr;
		for (const SRStation::FRoom& Room : Layout.Rooms)
		{
			if (Room.Role == SRStation::ERoomRole::Cargo)
			{
				CargoRoom = &Room;
				break;
			}
		}
		if (CargoRoom)
		{
			const FVector Min = SRStation::WorldMin(CargoRoom->Cells);
			const FVector Max = SRStation::WorldMax(CargoRoom->Cells);
			const FVector Center((Min.X + Max.X) * 0.5f, (Min.Y + Max.Y) * 0.5f, 150.0f);
			FShot CargoWide;
			CargoWide.Name = TEXT("Room_CargoBay_Wide");
			CargoWide.CameraPos = FVector(Min.X + 360.0f, Min.Y + 360.0f, 280.0f);
			CargoWide.Target = Center;
			CargoWide.Fov = 88.0f;
			Shots.Add(CargoWide);
			FShot CargoInterior;
			CargoInterior.Name = TEXT("Room_CargoBay_Interior");
			CargoInterior.CameraPos = FVector(Center.X - 300.0f, Center.Y, 195.0f);
			CargoInterior.Target = FVector(Center.X + 400.0f, Center.Y, 170.0f);
			CargoInterior.Fov = 88.0f;
			Shots.Add(CargoInterior);
			FShot CargoPort;
			CargoPort.Name = TEXT("Room_CargoBay_Port");
			CargoPort.CameraPos = FVector(Center.X - 520.0f, Center.Y - 210.0f, 210.0f);
			CargoPort.Target = FVector(Center.X - 360.0f, Center.Y, 180.0f);
			CargoPort.Fov = 82.0f;
			Shots.Add(CargoPort);
			FShot CargoFloor;
			CargoFloor.Name = TEXT("Room_CargoBay_FloorSeam");
			CargoFloor.CameraPos = FVector(Center.X + 200.0f, Center.Y + 610.0f, 130.0f);
			CargoFloor.Target = FVector(Center.X + 20.0f, Center.Y + 390.0f, 35.0f);
			CargoFloor.Fov = 72.0f;
			Shots.Add(CargoFloor);
		}
	}
	// Close-ups of the rebuilt small props in the rooms. The station generator places
	// the props, so read their live transforms and view each one from its front.
	if (ASRStationGenerator* Station = Generator.Get())
	{
		struct FPropCloseUp
		{
			const TCHAR* Tag;
			const TCHAR* Name;
			float Distance;
			float CameraZ;
			float TargetZ;
			float Fov;
		};
		static const FPropCloseUp CloseUps[] = {
			{ TEXT("StationProp_Medkit"), TEXT("Prop_Medkit"), 130.0f, 75.0f, 32.0f, 55.0f },
			{ TEXT("StationProp_WallTerminal"), TEXT("Prop_WallTerminal"), 165.0f, 150.0f, 143.0f, 58.0f },
			{ TEXT("StationProp_FloorLamp"), TEXT("Prop_FloorLamp"), 140.0f, 95.0f, 40.0f, 55.0f },
		};
		for (const FPropCloseUp& CloseUp : CloseUps)
		{
			for (const UStaticMeshComponent* Prop : Station->GetStationPropMeshes())
			{
				if (!Prop || !Prop->ComponentTags.Contains(FName(CloseUp.Tag)))
				{
					continue;
				}
				const FVector PropLocation = Prop->GetComponentLocation();
				const FVector Facing = Prop->GetForwardVector();
				FShot CloseUpShot;
				CloseUpShot.Name = CloseUp.Name;
				CloseUpShot.CameraPos = FVector(PropLocation.X + Facing.X * CloseUp.Distance,
					PropLocation.Y + Facing.Y * CloseUp.Distance, CloseUp.CameraZ);
				CloseUpShot.Target = FVector(PropLocation.X, PropLocation.Y, CloseUp.TargetZ);
				CloseUpShot.Fov = CloseUp.Fov;
				Shots.Add(CloseUpShot);
				UE_LOG(LogAetherwakeEmpires, Warning,
					TEXT("[StationCorridorCapture] %s at %.0f, %.0f, %.0f, facing yaw %.0f"),
					CloseUp.Name, PropLocation.X, PropLocation.Y, PropLocation.Z, Facing.Rotation().Yaw);
				break;
			}
		}
	}
	if (ASRStationGenerator* Station = Generator.Get())
	{
		if (Station->bVisualKitReviewPass && Station->GetKitReviewMeshes().Num() > 0)
		{
			const FTransform Xf = Station->GetActorTransform();
			auto ReviewPoint = [&Xf](float X, float YOffset, float Z)
			{
				return Xf.TransformPosition(FVector(X, ASRStationGenerator::KitReviewCenterY + YOffset, Z));
			};
			auto AddReviewShot = [this](const FString& Name, const FVector& Camera, const FVector& Target, float Fov)
			{
				FShot Shot;
				Shot.Name = Name;
				Shot.CameraPos = Camera;
				Shot.Target = Target;
				Shot.Fov = Fov;
				Shots.Add(Shot);
			};
			AddReviewShot(TEXT("KitReview_Cross_Wide"), ReviewPoint(0.0f, -430.0f, 200.0f), ReviewPoint(0.0f, 80.0f, 175.0f), 88.0f);
			AddReviewShot(TEXT("KitReview_Cross_Seam"), ReviewPoint(190.0f, -390.0f, 225.0f), ReviewPoint(0.0f, -250.0f, 185.0f), 78.0f);
			AddReviewShot(TEXT("KitReview_Cross_EastArm"), ReviewPoint(700.0f, 0.0f, 200.0f), ReviewPoint(0.0f, 0.0f, 180.0f), 90.0f);
			AddReviewShot(TEXT("KitReview_Airlock_Wide"), ReviewPoint(0.0f, -120.0f, 200.0f), ReviewPoint(0.0f, 620.0f, 180.0f), 88.0f);
			AddReviewShot(TEXT("KitReview_Airlock_Seam"), ReviewPoint(185.0f, 20.0f, 220.0f), ReviewPoint(0.0f, 250.0f, 185.0f), 75.0f);
			AddReviewShot(TEXT("KitReview_Airlock_North"), ReviewPoint(0.0f, 1130.0f, 200.0f), ReviewPoint(0.0f, 420.0f, 185.0f), 86.0f);
			AddReviewShot(TEXT("KitReview_Cross_UV"), ReviewPoint(170.0f, -170.0f, 160.0f), ReviewPoint(-230.0f, 230.0f, 130.0f), 75.0f);
			AddReviewShot(TEXT("KitReview_Airlock_UV"), ReviewPoint(150.0f, 330.0f, 155.0f), ReviewPoint(-240.0f, 620.0f, 130.0f), 75.0f);
		}
	}
	UE_LOG(LogAetherwakeEmpires, Warning,
		TEXT("[StationCorridorCapture] planned %d shots (%s, %s)"),
		Shots.Num(), BestX ? TEXT("X corridor") : TEXT("no X corridor"), BestY ? TEXT("Y corridor") : TEXT("no Y corridor"));
}

void ASRStationCorridorCaptureTest::BuildLightingShots(const SRStation::FLayout& Layout)
{
	const SRStation::FCorridor* BestX = nullptr;
	const SRStation::FCorridor* BestY = nullptr;
	float BestXLength = 0.0f;
	float BestYLength = 0.0f;
	const SRStation::FRoom* Bridge = nullptr;
	for (const SRStation::FCorridor& Corridor : Layout.Corridors)
	{
		const FVector Min = SRStation::WorldMin(Corridor.Cells);
		const FVector Max = SRStation::WorldMax(Corridor.Cells);
		if (Corridor.CellList.Num() > 0)
		{
			continue;
		}
		const float LengthX = Max.X - Min.X;
		const float LengthY = Max.Y - Min.Y;
		if (LengthX >= LengthY && LengthX > BestXLength)
		{
			BestXLength = LengthX;
			BestX = &Corridor;
		}
		else if (LengthY > LengthX && LengthY > BestYLength)
		{
			BestYLength = LengthY;
			BestY = &Corridor;
		}
	}
	for (const SRStation::FRoom& Room : Layout.Rooms)
	{
		if (Room.Role == SRStation::ERoomRole::Bridge)
		{
			Bridge = &Room;
			break;
		}
	}

	auto Add = [this](const FString& Name, const FVector& Camera, const FVector& Target, float Fov,
		int32 Style, int32 Flashlight)
	{
		FShot Shot;
		Shot.Name = Name;
		Shot.CameraPos = Camera;
		Shot.Target = Target;
		Shot.Fov = Fov;
		Shot.Style = Style;
		Shot.Flashlight = Flashlight;
		Shots.Add(Shot);
	};

	if (Bridge)
	{
		const FVector Min = SRStation::WorldMin(Bridge->Cells);
		const FVector Max = SRStation::WorldMax(Bridge->Cells);
		Add(TEXT("Derelict_Room_Bridge"), FVector(Min.X + 220.0f, Min.Y + 220.0f, 260.0f),
			FVector(Max.X - 350.0f, Max.Y - 350.0f, 110.0f), 88.0f, 0, 0);
		Add(TEXT("Corporate_Room_Bridge"), FVector(Min.X + 220.0f, Min.Y + 220.0f, 260.0f),
			FVector(Max.X - 350.0f, Max.Y - 350.0f, 110.0f), 88.0f, 1, 0);
	}
	if (BestX)
	{
		const FVector Min = SRStation::WorldMin(BestX->Cells);
		const FVector Max = SRStation::WorldMax(BestX->Cells);
		const float CenterY = (Min.Y + Max.Y) * 0.5f;
		Add(TEXT("Derelict_CorridorX_Down"), FVector(Min.X + 140.0f, CenterY, 205.0f),
			FVector(Max.X - 110.0f, CenterY, 195.0f), 82.0f, 0, 0);
		Add(TEXT("Corporate_CorridorX_Down"), FVector(Min.X + 140.0f, CenterY, 205.0f),
			FVector(Max.X - 110.0f, CenterY, 195.0f), 82.0f, 1, 0);
		const FVector MarineLocation(Min.X + 420.0f, CenterY, 98.2f);
		const FVector EyePos(MarineLocation.X + 55.0f, CenterY, 180.0f);
		const FVector EyeTarget(MarineLocation.X + 1500.0f, CenterY, 145.0f);
		FShot OffShot;
		OffShot.Name = TEXT("Derelict_CorridorX_Flashlight_Off");
		OffShot.CameraPos = EyePos;
		OffShot.Target = EyeTarget;
		OffShot.Fov = 90.0f;
		OffShot.Style = 0;
		OffShot.Flashlight = 0;
		OffShot.bPlaceMarine = true;
		OffShot.MarineLocation = MarineLocation;
		OffShot.MarineYaw = 0.0f;
		Shots.Add(OffShot);
		FShot OnShot = OffShot;
		OnShot.Name = TEXT("Derelict_CorridorX_Flashlight_On");
		OnShot.Flashlight = 1;
		Shots.Add(OnShot);
		FShot CorpOnShot = OffShot;
		CorpOnShot.Name = TEXT("Corporate_CorridorX_Flashlight_On");
		CorpOnShot.Style = 1;
		CorpOnShot.Flashlight = 1;
		Shots.Add(CorpOnShot);
	}
	if (BestY)
	{
		const FVector Min = SRStation::WorldMin(BestY->Cells);
		const FVector Max = SRStation::WorldMax(BestY->Cells);
		const float CenterX = (Min.X + Max.X) * 0.5f;
		Add(TEXT("Derelict_CorridorY_Down"), FVector(CenterX, Min.Y + 140.0f, 205.0f),
			FVector(CenterX, Max.Y - 110.0f, 195.0f), 82.0f, 0, 0);
		Add(TEXT("Corporate_CorridorY_Down"), FVector(CenterX, Min.Y + 140.0f, 205.0f),
			FVector(CenterX, Max.Y - 110.0f, 195.0f), 82.0f, 1, 0);
	}
	// Remaining derelict rooms: one view per room role besides the Bridge, so the rusty
	// gritty surfaces show under the coloured lamps. The Cargo room looks at its bay
	// shell, the Reactor room at the reactor, and the other roles from a corner.
	TSet<FString> RoomShotNames;
	for (int32 RoomIndex = 0; RoomIndex < Layout.Rooms.Num(); ++RoomIndex)
	{
		const SRStation::FRoom& Room = Layout.Rooms[RoomIndex];
		if (Room.Role == SRStation::ERoomRole::Bridge)
		{
			continue;
		}
		const FVector Min = SRStation::WorldMin(Room.Cells);
		const FVector Max = SRStation::WorldMax(Room.Cells);
		const FVector Center((Min.X + Max.X) * 0.5f, (Min.Y + Max.Y) * 0.5f, 0.0f);
		FString Name = FString::Printf(TEXT("Derelict_Room_%s"), SRStation::RoleName(Room.Role));
		if (RoomShotNames.Contains(Name))
		{
			Name = FString::Printf(TEXT("%s_%d"), *Name, RoomIndex);
		}
		RoomShotNames.Add(Name);
		if (Room.Role == SRStation::ERoomRole::Cargo)
		{
			Add(Name, FVector(Center.X - 300.0f, Center.Y, 195.0f),
				FVector(Center.X + 400.0f, Center.Y, 170.0f), 88.0f, 0, 0);
		}
		else if (Room.Role == SRStation::ERoomRole::Reactor)
		{
			Add(Name, FVector(Center.X - 520.0f, Center.Y - 520.0f, 200.0f),
				FVector(Center.X + 40.0f, Center.Y - 40.0f, 190.0f), 85.0f, 0, 0);
		}
		else
		{
			Add(Name, FVector(Min.X + 220.0f, Min.Y + 220.0f, 260.0f),
				FVector(Max.X - 350.0f, Max.Y - 350.0f, 110.0f), 88.0f, 0, 0);
		}
	}
	// Airlock corridor: stand about 7 m from the blast door and look at it down the corridor.
	for (const SRStation::FCorridor& Corridor : Layout.Corridors)
	{
		if (Corridor.AirlockCells.Num() == 0)
		{
			continue;
		}
		const FVector Min = SRStation::WorldMin(Corridor.Cells);
		const FVector Max = SRStation::WorldMax(Corridor.Cells);
		const bool bAlongX = (Max.X - Min.X) >= (Max.Y - Min.Y);
		const FVector CellMin = SRStation::WorldMin(SRStation::CellRect(Corridor.AirlockCells[0]));
		const FVector CellMax = SRStation::WorldMax(SRStation::CellRect(Corridor.AirlockCells[0]));
		const FVector DoorCenter((CellMin.X + CellMax.X) * 0.5f, (CellMin.Y + CellMax.Y) * 0.5f, 0.0f);
		Add(TEXT("Derelict_Airlock_Door"),
			DoorCenter + (bAlongX ? FVector(-700.0f, 0.0f, 200.0f) : FVector(0.0f, -700.0f, 200.0f)),
			DoorCenter + FVector(0.0f, 0.0f, 200.0f), 85.0f, 0, 0);
		break;
	}
	UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[StationCorridorCapture] lighting run planned %d shots"), Shots.Num());
}

void ASRStationCorridorCaptureTest::ApplyShotState(const FShot& Shot)
{
	ASRStationGenerator* Station = Generator.Get();
	if (Station)
	{
		for (UStaticMeshComponent* Damage : Station->GetDamageMeshes())
		{
			if (Damage)
			{
				Damage->SetVisibility(!Shot.bHideAlienDamage);
				Damage->SetHiddenInGame(Shot.bHideAlienDamage);
			}
		}
	}
	if (Station && Shot.Style >= 0 && Shot.Style != CurrentStyle)
	{
		Station->bCorporate = Shot.Style == 1;
		Station->BuildLayout(SRStation::GenerateLayout(Station->GetBuiltSeed()));
		CurrentStyle = Shot.Style;
	}
	if (!Marine.IsValid())
	{
		Marine = Cast<ASRMarineCharacter>(UGameplayStatics::GetPlayerCharacter(this, 0));
	}
	if (!Marine.IsValid())
	{
		return;
	}
	APlayerController* PC = GetPC();
	if (bRestoreMarineAfterAirlockShot && !Shot.bOpenAirlockByProximity)
	{
		if (UCharacterMovementComponent* Movement = Marine->GetCharacterMovement())
		{
			Movement->StopMovementImmediately();
		}
		Marine->SetActorLocation(SavedMarineLocation, false, nullptr, ETeleportType::TeleportPhysics);
		Marine->SetActorRotation(FRotator(0.0f, SavedMarineYaw, 0.0f));
		if (PC)
		{
			PC->SetControlRotation(FRotator(0.0f, SavedMarineYaw, 0.0f));
		}
		Marine->SetActorHiddenInGame(false);
		bRestoreMarineAfterAirlockShot = false;
	}
	if (Shot.bOpenAirlockByProximity)
	{
		if (Station && Station->GetAirlockDoorCount() > 0)
		{
			UStaticMeshComponent* NearestDoor = nullptr;
			float NearestDistSq = TNumericLimits<float>::Max();
			for (UStaticMeshComponent* Door : Station->GetAirlockDoors())
			{
				if (!Door) { continue; }
				const float DistSq = static_cast<float>(FVector::DistSquared2D(Door->GetComponentLocation(), Shot.Target));
				if (DistSq < NearestDistSq)
				{
					NearestDistSq = DistSq;
					NearestDoor = Door;
				}
			}
			if (NearestDoor)
			{
				if (!bRestoreMarineAfterAirlockShot)
				{
					SavedMarineLocation = Marine->GetActorLocation();
					SavedMarineYaw = Marine->GetActorRotation().Yaw;
					bRestoreMarineAfterAirlockShot = true;
				}
				if (UCharacterMovementComponent* Movement = Marine->GetCharacterMovement())
				{
					Movement->StopMovementImmediately();
				}
				const FVector DoorLocation = NearestDoor->GetComponentLocation();
				const FVector CorridorAxis = FRotationMatrix(NearestDoor->GetComponentRotation()).GetScaledAxis(EAxis::Y);
				const FVector NearLocation = DoorLocation + FVector(CorridorAxis.X, CorridorAxis.Y, 0.0f) * 200.0f;
				Marine->SetActorLocation(FVector(NearLocation.X, NearLocation.Y, 98.2f), false, nullptr,
					ETeleportType::TeleportPhysics);
				Marine->SetActorHiddenInGame(true);
			}
		}
	}
	else if (Shot.bPlaceMarine)
	{
		if (UCharacterMovementComponent* Movement = Marine->GetCharacterMovement())
		{
			Movement->StopMovementImmediately();
		}
		Marine->SetActorLocation(Shot.MarineLocation, false, nullptr, ETeleportType::TeleportPhysics);
		Marine->SetActorRotation(FRotator(0.0f, Shot.MarineYaw, 0.0f));
		if (PC)
		{
			PC->SetControlRotation(FRotator(0.0f, Shot.MarineYaw, 0.0f));
		}
	}
	if (Shot.Flashlight >= 0)
	{
		const bool bWantOn = Shot.Flashlight == 1;
		if (Marine->IsFlashlightOn() != bWantOn)
		{
			Marine->ToggleFlashlight();
		}
	}
}

void ASRStationCorridorCaptureTest::SetupCamera(const FShot& Shot)
{
	UWorld* World = GetWorld();
	if (!World)
	{
		return;
	}
	const FRotator Rotation = (Shot.Target - Shot.CameraPos).Rotation();
	if (!CaptureCamera)
	{
		FActorSpawnParameters Params;
		Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
		CaptureCamera = World->SpawnActor<ACameraActor>(ACameraActor::StaticClass(),
			FTransform(Rotation, Shot.CameraPos), Params);
	}
	if (CaptureCamera)
	{
		CaptureCamera->SetActorLocationAndRotation(Shot.CameraPos, Rotation);
		CaptureCamera->GetCameraComponent()->SetFieldOfView(Shot.Fov);
		if (APlayerController* PC = GetPC())
		{
			PC->SetViewTarget(CaptureCamera);
		}
	}
}

void ASRStationCorridorCaptureTest::Finish()
{
	bFinished = true;
	UE_LOG(LogAetherwakeEmpires, Warning,
		TEXT("[StationCorridorCapture] finished: %d shots, %d audit failures"), Shots.Num(), AuditFailures);
	FPlatformMisc::RequestExit(false);
}

void ASRStationCorridorCaptureTest::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	if (bFinished)
	{
		return;
	}

	APlayerController* PC = GetPC();
	if (!PC)
	{
		return;
	}
	TotalTime += DeltaSeconds;

	if (!bSetupDone)
	{
		if (!Generator.IsValid())
		{
			for (TActorIterator<ASRStationGenerator> It(GetWorld()); It; ++It)
			{
				Generator = *It;
				break;
			}
		}
		ASRStationGenerator* Station = Generator.Get();
		if (!Station || Station->GetBuiltSeed() == 0)
		{
			if (TotalTime > 60.0f)
			{
				UE_LOG(LogAetherwakeEmpires, Error, TEXT("[StationCorridorCapture] station generator did not build in time."));
				Finish();
			}
			return;
		}

		IFileManager::Get().MakeDirectory(*CorridorShotDir(), true);
		PC->ConsoleCommand(TEXT("showhud 0"));
		const SRStation::FLayout Layout = SRStation::GenerateLayout(Station->GetBuiltSeed());
		if (!IsLightingCapture() && !Station->bVisualKitReviewPass)
		{
			Station->bVisualKitReviewPass = true;
			Station->BuildLayout(Layout);
		}
		if (IsCorporateCapture())
		{
			Station->bCorporate = true;
			Station->BuildLayout(Layout);
		}
		if (IsLightingCapture())
		{
			CurrentStyle = Station->IsCorporate() ? 1 : 0;
		}
		if (!IsLightingCapture())
		{
			AuditVisualPass(Station, Layout);
		}
		BuildShots(Layout);
		bSetupDone = true;
		ShotIndex = 0;
		ShotPhase = 0;
		PhaseTime = 0.0f;
		TotalTime = 0.0f;
		if (Shots.Num() == 0)
		{
			Finish();
		}
		return;
	}

	if (TotalTime > 90.0f)
	{
		UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[StationCorridorCapture] timed out at shot %d/%d"), ShotIndex, Shots.Num());
		Finish();
		return;
	}
	if (ShotIndex >= Shots.Num())
	{
		Finish();
		return;
	}

	PhaseTime += DeltaSeconds;
	const FShot& Shot = Shots[ShotIndex];
	if (ShotPhase == 0)
	{
		ApplyShotState(Shot);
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
		const FString ShotPath = CorridorShotDir() / (Shot.Name + TEXT(".png"));
		FScreenshotRequest::RequestScreenshot(ShotPath, false, false);
		ShotRequestTime = TotalTime;
		UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[StationCorridorCapture] shot %d/%d %s -> %s"),
			ShotIndex + 1, Shots.Num(), *Shot.Name, *ShotPath);
		ShotPhase = 2;
		PhaseTime = 0.0f;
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
