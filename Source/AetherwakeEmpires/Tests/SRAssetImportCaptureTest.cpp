#include "Tests/SRAssetImportCaptureTest.h"

#include "AetherwakeEmpires.h"
#include "Camera/CameraActor.h"
#include "Camera/CameraComponent.h"
#include "Components/PrimitiveComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/GameViewportClient.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformMisc.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "PhysicsEngine/BodySetup.h"
#include "UnrealClient.h"

namespace
{
	const TCHAR* ShotDirName = TEXT("AssetImportShots");
	const TCHAR* RowPrefixes[] = {
		TEXT("Marine_"),
		TEXT("AlienRobot_"),
		TEXT("Pirate_"),
		TEXT("Cover_"),
		TEXT("Biome_"),
		TEXT("Prop_"),
		TEXT("Station_"),
		TEXT("Planet_")
	};

	FString ShotDir()
	{
		return FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / ShotDirName);
	}

	bool IsAuditedLabel(const FString& Label)
	{
		static const TCHAR* Prefixes[] = {
			TEXT("Marine_"), TEXT("AlienRobot_"), TEXT("Pirate_"), TEXT("Cover_"),
			TEXT("Biome_"), TEXT("Prop_"), TEXT("Station_"), TEXT("Planet_")
		};
		for (const TCHAR* Prefix : Prefixes)
		{
			if (Label.StartsWith(Prefix))
			{
				return true;
			}
		}
		return false;
	}

	bool IsNonBlockingProp(const FString& Label)
	{
		return Label == TEXT("Prop_Medkit") || Label == TEXT("Prop_WallTerminal")
			|| Label == TEXT("Prop_FloorLamp");
	}

	bool ExpectsNoCollision(const FString& Label)
	{
		return Label.StartsWith(TEXT("Marine_")) || Label.StartsWith(TEXT("AlienRobot_"))
			|| Label.StartsWith(TEXT("Pirate_")) || Label.StartsWith(TEXT("Planet_"))
			|| IsNonBlockingProp(Label);
	}

	bool ExpectsBoxSimpleHull(const FString& Label)
	{
		return Label.StartsWith(TEXT("Cover_"))
			|| Label == TEXT("Prop_Barrel") || Label == TEXT("Prop_AmmoCrate")
			|| Label == TEXT("Prop_PipeBundle") || Label == TEXT("Station_FloorPanel")
			|| Label == TEXT("Station_CeilingPanel") || Label == TEXT("Station_WallBulkhead");
	}
}

ASRAssetImportCaptureTest::ASRAssetImportCaptureTest()
{
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.TickInterval = 0.0f;
}

APlayerController* ASRAssetImportCaptureTest::GetPC() const
{
	return GetWorld() ? GetWorld()->GetFirstPlayerController() : nullptr;
}

void ASRAssetImportCaptureTest::AuditActors()
{
	UWorld* World = GetWorld();
	if (!World)
	{
		return;
	}

	AuditReport.Reset();
	RowOverviewShots.Reset();
	MissingRowShots.Reset();
	AuditReport.Add(TEXT("AssetImportTest visual audit"));
	AuditReport.Add(TEXT("Format: Label | bounds size cm | min_z | materials | collision enabled | hulls | top trace z | visual top z | result"));

	for (TActorIterator<AStaticMeshActor> It(World); It; ++It)
	{
		AStaticMeshActor* Actor = *It;
		if (!Actor)
		{
			continue;
		}
		const FString Label = Actor->GetActorLabel();
		if (!IsAuditedLabel(Label))
		{
			continue;
		}
		UStaticMeshComponent* Comp = Actor->GetStaticMeshComponent();
		if (!Comp)
		{
			continue;
		}
		UStaticMesh* Mesh = Comp->GetStaticMesh();
		const FBoxSphereBounds Bounds = Comp->Bounds;
		const FVector Size = Bounds.BoxExtent * 2.0f;
		const double MinZ = Bounds.Origin.Z - Bounds.BoxExtent.Z;
		const double TopZ = Bounds.Origin.Z + Bounds.BoxExtent.Z;

		FString MaterialNames;
		bool bBadMaterial = false;
		const int32 NumMats = Comp->GetNumMaterials();
		for (int32 Index = 0; Index < NumMats; ++Index)
		{
			UMaterialInterface* Mat = Comp->GetMaterial(Index);
			const FString MatName = Mat ? Mat->GetName() : TEXT("NULL");
			if (!Mat || MatName.Contains(TEXT("WorldGridMaterial")) || MatName.Contains(TEXT("DefaultMaterial")))
			{
				bBadMaterial = true;
			}
			if (Index > 0)
			{
				MaterialNames += TEXT(",");
			}
			MaterialNames += MatName;
		}

		const ECollisionEnabled::Type CollisionType = Comp->GetCollisionEnabled();
		const bool bHasCollision = CollisionType != ECollisionEnabled::NoCollision;
		const UBodySetup* Body = Mesh ? Mesh->GetBodySetup() : nullptr;
		const int32 Hulls = Body ? Body->AggGeom.GetElementCount() : -1;

		FString CollisionName;
		switch (CollisionType)
		{
		case ECollisionEnabled::NoCollision: CollisionName = TEXT("NoCollision"); break;
		case ECollisionEnabled::QueryOnly: CollisionName = TEXT("QueryOnly"); break;
		case ECollisionEnabled::PhysicsOnly: CollisionName = TEXT("PhysicsOnly"); break;
		case ECollisionEnabled::QueryAndPhysics: CollisionName = TEXT("QueryAndPhysics"); break;
		default: CollisionName = TEXT("Other"); break;
		}

		double TraceZ = -9999.0;
		if (bHasCollision)
		{
			FHitResult Hit;
			const FVector Start(Bounds.Origin.X, Bounds.Origin.Y, TopZ + 100.0);
			const FVector End(Bounds.Origin.X, Bounds.Origin.Y, -50.0);
			FCollisionQueryParams Params(SCENE_QUERY_STAT(SRAssetImportAudit), true);
			if (World->LineTraceSingleByChannel(Hit, Start, End, ECC_WorldStatic, Params))
			{
				TraceZ = Hit.ImpactPoint.Z;
			}
		}

		const bool bCollisionExpected = !ExpectsNoCollision(Label);
		bool bPass = !bBadMaterial && (bHasCollision == bCollisionExpected);
		if (bCollisionExpected)
		{
			// Center top traces are information only: many meshes have a lower center
			// (chair, cradle, recessed panel) than their bounding-box top. Simple
			// collision presence is checked here; the shape is checked visually.
			bPass = bPass && Hulls > 0;
		}
		if (IsNonBlockingProp(Label))
		{
			const bool bComplexCollisionOff = Body && Body->CollisionTraceFlag == CTF_UseSimpleAsComplex;
			bPass = bPass && Hulls == 0 && bComplexCollisionOff;
		}
		if (ExpectsBoxSimpleHull(Label))
		{
			const bool bSimpleHull = Body && Body->CollisionTraceFlag == CTF_UseSimpleAsComplex && Hulls == 1;
			const bool bTopMatchesVisual = TraceZ > -9000.0 && FMath::Abs(TraceZ - TopZ) <= 1.0;
			bPass = bPass && bSimpleHull && bTopMatchesVisual;
		}
		if (!bPass)
		{
			++AuditFailures;
			UE_LOG(LogAetherwakeEmpires, Warning,
				TEXT("[AssetAudit] FAIL %s collision=%s hulls=%d trace=%.1f top=%.1f flag=%d materials=%s"),
				*Label, *CollisionName, Hulls, TraceZ, TopZ, Body ? static_cast<int32>(Body->CollisionTraceFlag) : -1,
				*MaterialNames);
		}

		AuditReport.Add(FString::Printf(
			TEXT("%s | %.1f x %.1f x %.1f | %.1f | %s | %s | %d | %.1f | %.1f | %s"),
			*Label, Size.X, Size.Y, Size.Z, MinZ, *MaterialNames, *CollisionName, Hulls,
			TraceZ, TopZ, bPass ? TEXT("PASS") : TEXT("FAIL")));
	}

	for (const TCHAR* Prefix : RowPrefixes)
	{
		bool bRowHasActors = false;
		for (const TPair<FString, TWeakObjectPtr<AActor>>& Pair : ActorsByLabel)
		{
			if (Pair.Key.StartsWith(Prefix))
			{
				bRowHasActors = true;
				break;
			}
		}
		if (!bRowHasActors)
		{
			continue;
		}
		FString RowName = FString(Prefix);
		RowName.RemoveFromEnd(TEXT("_"));
		const FString RowShotName = TEXT("Row_") + RowName + TEXT("s");
		RowOverviewShots.Add(RowShotName);
		const bool bHasRowShot = Shots.ContainsByPredicate([&RowShotName](const FShot& Shot)
		{
			return Shot.Name == RowShotName;
		});
		if (!bHasRowShot)
		{
			MissingRowShots.Add(RowShotName + TEXT(".png"));
		}
	}
	if (MissingRowShots.Num() > 0)
	{
		const FString MissingText = FString::Join(MissingRowShots, TEXT(", "));
		UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[AssetAudit] FAIL row overview shots missing from plan: %s"), *MissingText);
	}
}

void ASRAssetImportCaptureTest::WriteAuditReport()
{
	// Check every row overview PNG after capture. A shot that was planned but produced no
	// file on disk also fails the report.
	for (const FString& RowShotName : RowOverviewShots)
	{
		const FString FileName = RowShotName + TEXT(".png");
		if (MissingRowShots.Contains(FileName))
		{
			continue;
		}
		const FString ShotPath = ShotDir() / FileName;
		if (IFileManager::Get().FileSize(*ShotPath) <= 0)
		{
			MissingRowShots.Add(FileName);
			UE_LOG(LogAetherwakeEmpires, Warning,
				TEXT("[AssetAudit] FAIL row overview file missing after capture: %s"), *ShotPath);
		}
	}
	const int32 RowsChecked = RowOverviewShots.Num();
	const int32 MissingCount = MissingRowShots.Num();
	AuditFailures += MissingCount;
	if (MissingCount > 0)
	{
		const FString MissingText = FString::Join(MissingRowShots, TEXT(", "));
		AuditReport.Add(FString::Printf(TEXT("Row overview shots | %d/%d rows | FAIL (missing %s)"),
			RowsChecked - MissingCount, RowsChecked, *MissingText));
	}
	else
	{
		AuditReport.Add(FString::Printf(TEXT("Row overview shots | %d/%d rows | PASS"), RowsChecked, RowsChecked));
	}
	AuditReport.Add(FString::Printf(TEXT("Audit failures: %d"), AuditFailures));
	const FString ReportPath = ShotDir() / TEXT("AssetAuditReport.txt");
	FFileHelper::SaveStringArrayToFile(AuditReport, *ReportPath);
	UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[AssetAudit] report written to %s (failures %d)"),
		*ReportPath, AuditFailures);
}

void ASRAssetImportCaptureTest::AddRowShot(const FString& Name, const TArray<FString>& Labels,
	bool bCollisionOverlay, const FString& RowPrefix)
{
	FBox Box(ForceInit);
	int32 Found = 0;
	for (const FString& Label : Labels)
	{
		const TWeakObjectPtr<AActor>* FoundActor = ActorsByLabel.Find(Label);
		if (!FoundActor || !FoundActor->IsValid())
		{
			continue;
		}
		FVector Origin, Extent;
		FoundActor->Get()->GetActorBounds(false, Origin, Extent);
		Box += FBox(Origin - Extent, Origin + Extent);
		++Found;
	}
	if (Found == 0)
	{
		return;
	}
	const FVector Center = Box.GetCenter();
	const FVector Extent = Box.GetExtent();
	const float ExtentX = static_cast<float>(Extent.X);
	const float ExtentZ = static_cast<float>(Extent.Z);
	const float Distance = FMath::Max3(ExtentX * 2.35f, ExtentZ * 4.8f, 600.0f);
	FShot Shot;
	Shot.Name = Name;
	Shot.Focus = Center;
	// View rows from the +Y side and keep the camera angle steep enough that the
	// full row stays readable without a wide, empty strip of floor below it.
	Shot.Offset = FVector(0.0f, Distance * 0.78f, FMath::Max(ExtentZ * 1.8f, Distance * 0.68f));
	Shot.Fov = 50.0f;
	Shot.bCollisionOverlay = bCollisionOverlay;
	Shot.RowPrefix = RowPrefix;
	Shots.Add(Shot);
}

void ASRAssetImportCaptureTest::AddRowCollisionShot(const FString& Name, const TArray<FString>& Labels,
	const FString& RowPrefix)
{
	const int32 Before = Shots.Num();
	AddRowShot(Name, Labels, true, RowPrefix);
	if (Shots.Num() > Before)
	{
		Shots.Last().Offset *= 1.1f;
	}
}

void ASRAssetImportCaptureTest::HideEditorIcons()
{
	UWorld* World = GetWorld();
	if (!World)
	{
		return;
	}
	int32 Hidden = 0;
	for (TActorIterator<AActor> It(World); It; ++It)
	{
		TArray<UPrimitiveComponent*> Primitives;
		It->GetComponents(Primitives);
		for (UPrimitiveComponent* Component : Primitives)
		{
			if (!Component)
			{
				continue;
			}
			const FString ClassName = Component->GetClass()->GetName();
			if (ClassName.Contains(TEXT("Billboard")) || ClassName.Contains(TEXT("Arrow")))
			{
				Component->SetVisibility(false, true);
				Component->SetHiddenInGame(true);
				++Hidden;
			}
		}
	}
	for (TActorIterator<APawn> It(World); It; ++It)
	{
		It->SetActorHiddenInGame(true);
		++Hidden;
	}
	UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[AssetCapture] hid %d editor icons and pawns"), Hidden);
}

void ASRAssetImportCaptureTest::SetRowIsolation(const FString& RowPrefix)
{
	UWorld* World = GetWorld();
	if (!World)
	{
		return;
	}
	const bool bIsolate = !RowPrefix.IsEmpty();
	for (TActorIterator<AStaticMeshActor> It(World); It; ++It)
	{
		AStaticMeshActor* Actor = *It;
		if (!Actor)
		{
			continue;
		}
		if (!bIsolate)
		{
			Actor->SetActorHiddenInGame(false);
			continue;
		}
		const FString Label = Actor->GetActorLabel();
		const bool bKeepFloor = Label == TEXT("Floor_Grid");
		const bool bKeepPlanetPad = RowPrefix == TEXT("Planet_") && Label.StartsWith(TEXT("Pad_"));
		const bool bInRow = Label.StartsWith(RowPrefix);
		Actor->SetActorHiddenInGame(!(bKeepFloor || bKeepPlanetPad || bInRow));
	}
}

void ASRAssetImportCaptureTest::AddActorShot(const FString& Name, const FString& Label)
{
	const TWeakObjectPtr<AActor>* FoundActor = ActorsByLabel.Find(Label);
	if (!FoundActor || !FoundActor->IsValid())
	{
		return;
	}
	FVector Origin, Extent;
	FoundActor->Get()->GetActorBounds(false, Origin, Extent);
	const float MaxDim = FMath::Max3(
		static_cast<float>(Extent.X), static_cast<float>(Extent.Y), static_cast<float>(Extent.Z)) * 2.0f;
	const float Distance = MaxDim * 2.1f + 250.0f;
	FShot Shot;
	Shot.Name = Name;
	Shot.Focus = Origin;
	Shot.Offset = FVector(1.25f, -1.55f, 0.85f).GetSafeNormal() * Distance;
	Shot.Fov = 50.0f;
	Shot.bCollisionOverlay = false;
	Shots.Add(Shot);
}

void ASRAssetImportCaptureTest::BuildShots()
{
	UWorld* World = GetWorld();
	if (!World)
	{
		return;
	}
	ActorsByLabel.Reset();
	for (TActorIterator<AStaticMeshActor> It(World); It; ++It)
	{
		if (AStaticMeshActor* Actor = *It)
		{
			ActorsByLabel.Add(Actor->GetActorLabel(), Actor);
		}
	}

	for (const TCHAR* Prefix : RowPrefixes)
	{
		TArray<FString> Labels;
		for (const TPair<FString, TWeakObjectPtr<AActor>>& Pair : ActorsByLabel)
		{
			if (Pair.Key.StartsWith(Prefix))
			{
				Labels.Add(Pair.Key);
			}
		}
		Labels.Sort();
		if (Labels.Num() == 0)
		{
			continue;
		}

		FString RowName = FString(Prefix);
		RowName.RemoveFromEnd(TEXT("_"));
		const bool bNeedsCollision = !RowName.StartsWith(TEXT("AlienRobot"))
			&& !RowName.StartsWith(TEXT("Marine")) && !RowName.StartsWith(TEXT("Pirate"))
			&& !RowName.StartsWith(TEXT("Planet"));
		AddRowShot(TEXT("Row_") + RowName + TEXT("s"), Labels, false, Prefix);
		if (bNeedsCollision)
		{
			AddRowCollisionShot(TEXT("Collision_") + RowName + TEXT("s"), Labels, Prefix);
		}
		for (const FString& Label : Labels)
		{
			FString ShotName = Label;
			ShotName.ReplaceInline(TEXT(" "), TEXT("_"));
			AddActorShot(ShotName, Label);
		}
	}

	// Extra close views for the corridor corner and the chain entry, so the
	// openings and the closed ceiling of the corner can be checked from each side.
	auto AddFixedShot = [this](const FString& Name, const FVector& Focus, const FVector& Offset)
	{
		FShot Shot;
		Shot.Name = Name;
		Shot.Focus = Focus;
		Shot.Offset = Offset;
		Shot.Fov = 55.0f;
		Shots.Add(Shot);
	};
	const float CornerX = 3600.0f;
	const float CornerY = 4800.0f;
	AddFixedShot(TEXT("Station_CorridorCorner_PlusX"), FVector(CornerX, CornerY, 200.0f), FVector(900.0f, 0.0f, 140.0f));
	AddFixedShot(TEXT("Station_CorridorCorner_MinusX"), FVector(CornerX, CornerY, 200.0f), FVector(-900.0f, 0.0f, 140.0f));
	AddFixedShot(TEXT("Station_CorridorCorner_PlusY"), FVector(CornerX, CornerY, 200.0f), FVector(0.0f, 900.0f, 140.0f));
	AddFixedShot(TEXT("Station_CorridorCorner_MinusY"), FVector(CornerX, CornerY, 200.0f), FVector(0.0f, -900.0f, 140.0f));
	AddFixedShot(TEXT("Station_CorridorChain_Entry"), FVector(3450.0f, 4800.0f, 200.0f), FVector(-1100.0f, 0.0f, 90.0f));
}

void ASRAssetImportCaptureTest::SetupCamera(const FVector& Focus, const FVector& Offset, float Fov)
{
	UWorld* World = GetWorld();
	if (!World)
	{
		return;
	}
	const FVector CameraPos = Focus + Offset;
	const FRotator CameraRot = (Focus - CameraPos).Rotation();
	if (!CaptureCamera)
	{
		FActorSpawnParameters Params;
		Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
		CaptureCamera = World->SpawnActor<ACameraActor>(ACameraActor::StaticClass(),
			FTransform(CameraRot, CameraPos), Params);
		if (CaptureCamera)
		{
			CaptureCamera->GetCameraComponent()->SetFieldOfView(Fov);
		}
	}
	if (CaptureCamera)
	{
		CaptureCamera->SetActorLocationAndRotation(CameraPos, CameraRot);
		CaptureCamera->GetCameraComponent()->SetFieldOfView(Fov);
		if (APlayerController* PC = GetPC())
		{
			PC->SetViewTarget(CaptureCamera);
		}
	}
}

void ASRAssetImportCaptureTest::Finish()
{
	bFinished = true;
	WriteAuditReport();
	UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[AssetCapture] finished: %d shots, %d audit failures"),
		Shots.Num(), AuditFailures);
	FPlatformMisc::RequestExit(false);
}

void ASRAssetImportCaptureTest::Tick(float DeltaSeconds)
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
		IFileManager::Get().MakeDirectory(*ShotDir(), true);
		PC->ConsoleCommand(TEXT("showhud 0"));
		HideEditorIcons();
		BuildShots();
		AuditActors();
		bSetupDone = true;
		ShotIndex = 0;
		ShotPhase = 0;
		PhaseTime = 0.0f;
		UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[AssetCapture] starting %d shots in %s"),
			Shots.Num(), *ShotDir());
		if (Shots.Num() == 0)
		{
			Finish();
		}
		return;
	}

	if (TotalTime > 180.0f)
	{
		UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[AssetCapture] timed out at shot %d/%d"), ShotIndex, Shots.Num());
		Finish();
		return;
	}
	if (ShotIndex >= Shots.Num())
	{
		Finish();
		return;
	}

	const FShot& Shot = Shots[ShotIndex];
	PhaseTime += DeltaSeconds;

	if (ShotPhase == 0)
	{
		if (Shot.bCollisionOverlay != bCollisionOn)
		{
			PC->ConsoleCommand(TEXT("show collision"));
			bCollisionOn = Shot.bCollisionOverlay;
			PhaseTime = 0.0f;
			return;
		}
		SetRowIsolation(Shot.RowPrefix);
		SetupCamera(Shot.Focus, Shot.Offset, Shot.Fov);
		ShotPhase = 1;
		PhaseTime = 0.0f;
		return;
	}

	if (ShotPhase == 1)
	{
		if (PhaseTime < 0.6f || FScreenshotRequest::IsScreenshotRequested())
		{
			return;
		}
		const FString ShotPath = ShotDir() / (Shot.Name + TEXT(".png"));
		FScreenshotRequest::RequestScreenshot(ShotPath, false, false);
		ShotRequestTime = TotalTime;
		UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[AssetCapture] shot %d/%d %s -> %s"),
			ShotIndex + 1, Shots.Num(), *Shot.Name, *ShotPath);
		ShotPhase = 2;
		PhaseTime = 0.0f;
		return;
	}

	if (ShotPhase == 2)
	{
		const bool bShotDone = !FScreenshotRequest::IsScreenshotRequested() && (TotalTime - ShotRequestTime) > 0.35f;
		if (!bShotDone && (TotalTime - ShotRequestTime) < 3.0f)
		{
			return;
		}
		++ShotIndex;
		ShotPhase = 0;
		PhaseTime = 0.0f;
	}
}
