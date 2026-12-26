#include "Tests/SRStationVisualTest.h"

#include "AetherwakeEmpires.h"
#include "Camera/CameraActor.h"
#include "Camera/CameraComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/HUD.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformMisc.h"
#include "Misc/App.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Net/UnrealNetwork.h"
#include "Station/SRStationGenerator.h"
#include "Station/SRStationLayout.h"
#include "Tests/SRNetTestSwitch.h"
#include "UnrealClient.h"

namespace
{
	constexpr int32 VisualTestSeed = 100;
	// Same-spot view capture: wait for the renderer to draw the new camera view, then wait for the
	// screenshot file to be written.
	constexpr float ViewWarmupSeconds = 0.6f;
	constexpr float ViewSettleSeconds = 0.15f;
	constexpr float ViewTimeoutSeconds = 5.0f;
	// After the host flicker samples are replicated, stay up a few seconds so the client can
	// finish its comparison and screenshot before the host writes the report.
	constexpr float LightFinishDelaySeconds = 3.0f;
	constexpr float LightMinFlickerRange = 0.05f;
	constexpr float LightMinScale = 0.85f;
	constexpr float LightMaxScale = 1.01f;
}

TArray<FSRStationViewShot> FSRStationViewCapture::BuildViewShots(int32 Seed)
{
	// The views are picked from the layout alone, so the host and the client build the same list
	// from the same seed: the Bridge room from one corner, the longest X corridor down its
	// length, the Cargo room toward its bay shell, the airlock blast door down its corridor and
	// the Reactor room toward the reactor. The points follow the station corridor capture test
	// cameras.
	const SRStation::FLayout Layout = SRStation::GenerateLayout(Seed);
	const SRStation::FRoom* Bridge = nullptr;
	const SRStation::FRoom* Cargo = nullptr;
	const SRStation::FRoom* Reactor = nullptr;
	const SRStation::FCorridor* BestX = nullptr;
	float BestXLength = 0.0f;
	for (const SRStation::FRoom& Room : Layout.Rooms)
	{
		if (Room.Role == SRStation::ERoomRole::Bridge && !Bridge)
		{
			Bridge = &Room;
		}
		else if (Room.Role == SRStation::ERoomRole::Cargo && !Cargo)
		{
			Cargo = &Room;
		}
		else if (Room.Role == SRStation::ERoomRole::Reactor && !Reactor)
		{
			Reactor = &Room;
		}
	}
	for (const SRStation::FCorridor& Corridor : Layout.Corridors)
	{
		if (Corridor.CellList.Num() > 0)
		{
			continue;
		}
		const FVector Min = SRStation::WorldMin(Corridor.Cells);
		const FVector Max = SRStation::WorldMax(Corridor.Cells);
		if (Max.X - Min.X >= Max.Y - Min.Y && Max.X - Min.X > BestXLength)
		{
			BestXLength = Max.X - Min.X;
			BestX = &Corridor;
		}
	}
	TArray<FSRStationViewShot> Shots;
	if (Bridge)
	{
		const FVector Min = SRStation::WorldMin(Bridge->Cells);
		const FVector Max = SRStation::WorldMax(Bridge->Cells);
		FSRStationViewShot Shot;
		Shot.Name = TEXT("Bridge");
		Shot.LocalCamera = FVector(Min.X + 220.0f, Min.Y + 220.0f, 260.0f);
		Shot.LocalTarget = FVector(Max.X - 350.0f, Max.Y - 350.0f, 110.0f);
		Shot.Fov = 88.0f;
		Shots.Add(Shot);
	}
	if (BestX)
	{
		const FVector Min = SRStation::WorldMin(BestX->Cells);
		const FVector Max = SRStation::WorldMax(BestX->Cells);
		const float CenterY = (Min.Y + Max.Y) * 0.5f;
		FSRStationViewShot Shot;
		Shot.Name = TEXT("CorridorX");
		Shot.LocalCamera = FVector(Min.X + 140.0f, CenterY, 205.0f);
		Shot.LocalTarget = FVector(Max.X - 110.0f, CenterY, 195.0f);
		Shot.Fov = 82.0f;
		Shots.Add(Shot);
	}
	if (Cargo)
	{
		const FVector Min = SRStation::WorldMin(Cargo->Cells);
		const FVector Max = SRStation::WorldMax(Cargo->Cells);
		const FVector Center((Min.X + Max.X) * 0.5f, (Min.Y + Max.Y) * 0.5f, 0.0f);
		FSRStationViewShot Shot;
		Shot.Name = TEXT("CargoBay");
		Shot.LocalCamera = FVector(Center.X - 300.0f, Center.Y, 195.0f);
		Shot.LocalTarget = FVector(Center.X + 400.0f, Center.Y, 170.0f);
		Shot.Fov = 88.0f;
		Shots.Add(Shot);
	}
	// Reactor room: stand in one corner and look at the reactor at the scan fit offset
	// (+40, -40, 0) from the room centre.
	if (Reactor)
	{
		const FVector Min = SRStation::WorldMin(Reactor->Cells);
		const FVector Max = SRStation::WorldMax(Reactor->Cells);
		const FVector Center((Min.X + Max.X) * 0.5f, (Min.Y + Max.Y) * 0.5f, 0.0f);
		FSRStationViewShot Shot;
		Shot.Name = TEXT("Reactor");
		Shot.LocalCamera = FVector(Center.X - 520.0f, Center.Y - 520.0f, 200.0f);
		Shot.LocalTarget = FVector(Center.X + 40.0f, Center.Y - 40.0f, 190.0f);
		Shot.Fov = 85.0f;
		Shots.Add(Shot);
	}
	// Airlock corridor: stand about 7 m from the blast door, looking along the corridor at
	// the door plate. The door cell centre is the door base the generator uses.
	const SRStation::FCorridor* AirlockCorridor = nullptr;
	for (const SRStation::FCorridor& Corridor : Layout.Corridors)
	{
		if (Corridor.AirlockCells.Num() > 0)
		{
			AirlockCorridor = &Corridor;
			break;
		}
	}
	if (AirlockCorridor)
	{
		const FVector Min = SRStation::WorldMin(AirlockCorridor->Cells);
		const FVector Max = SRStation::WorldMax(AirlockCorridor->Cells);
		const bool bAlongX = (Max.X - Min.X) >= (Max.Y - Min.Y);
		const FVector CellMin = SRStation::WorldMin(SRStation::CellRect(AirlockCorridor->AirlockCells[0]));
		const FVector CellMax = SRStation::WorldMax(SRStation::CellRect(AirlockCorridor->AirlockCells[0]));
		const FVector DoorCenter((CellMin.X + CellMax.X) * 0.5f, (CellMin.Y + CellMax.Y) * 0.5f, 0.0f);
		FSRStationViewShot Shot;
		Shot.Name = TEXT("AirlockDoor");
		Shot.LocalCamera = DoorCenter + (bAlongX ? FVector(-700.0f, 0.0f, 200.0f) : FVector(0.0f, -700.0f, 200.0f));
		Shot.LocalTarget = DoorCenter + FVector(0.0f, 0.0f, 200.0f);
		Shot.Fov = 85.0f;
		Shots.Add(Shot);
	}
	return Shots;
}

bool FSRStationViewCapture::Start(UWorld* InWorld, APlayerController* InPC, const FTransform& InStationTransform, const FString& InFilePrefix)
{
	if (!InWorld || !InPC || !FApp::CanEverRender() || !GEngine || !GEngine->GameViewport)
	{
		return false;
	}
	Shots = BuildViewShots(VisualTestSeed);
	if (Shots.Num() == 0)
	{
		return false;
	}
	World = InWorld;
	PC = InPC;
	StationTransform = InStationTransform;
	FilePrefix = InFilePrefix;
	SavedFiles.Reset();
	FailedShots.Reset();
	ShotIndex = 0;
	PhaseTime = 0.0f;
	RequestTime = 0.0f;
	bRequested = false;
	bActive = true;
	// Hide the pawns so the view shows only the station. The host and the client pawn stand in
	// different places and would otherwise make the two frames differ.
	for (TActorIterator<APawn> It(InWorld); It; ++It)
	{
		It->SetActorHiddenInGame(true);
	}
	// Hide the game HUD (crosshair, health, light, armor, ammo, hints, cover label) so the
	// frames show only the station. The canvas HUD draws on top of every view target, so
	// hiding the pawns alone is not enough.
	bHudWasShown = false;
	if (AHUD* Hud = InPC->GetHUD())
	{
		bHudWasShown = Hud->bShowHUD != 0;
		Hud->bShowHUD = false;
	}
	return true;
}

void FSRStationViewCapture::Stop()
{
	if (Camera.IsValid())
	{
		Camera->Destroy();
	}
	Camera = nullptr;
	if (UWorld* W = World.Get())
	{
		for (TActorIterator<APawn> It(W); It; ++It)
		{
			It->SetActorHiddenInGame(false);
		}
	}
	if (APlayerController* LocalPC = PC.Get())
	{
		if (AHUD* Hud = LocalPC->GetHUD())
		{
			Hud->bShowHUD = bHudWasShown;
		}
		if (APawn* Pawn = LocalPC->GetPawn())
		{
			LocalPC->SetViewTarget(Pawn);
		}
	}
	bActive = false;
}

bool FSRStationViewCapture::Tick(float DeltaSeconds)
{
	if (!bActive)
	{
		return false;
	}
	UWorld* W = World.Get();
	APlayerController* LocalPC = PC.Get();
	if (!W || !LocalPC || !Shots.IsValidIndex(ShotIndex))
	{
		Stop();
		return false;
	}
	const FSRStationViewShot& Shot = Shots[ShotIndex];
	const FVector CameraPos = StationTransform.TransformPosition(Shot.LocalCamera);
	const FVector TargetPos = StationTransform.TransformPosition(Shot.LocalTarget);
	const FString ShotPath = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / (FilePrefix + Shot.Name + TEXT(".png")));
	PhaseTime += DeltaSeconds;
	if (!bRequested)
	{
		if (!Camera.IsValid())
		{
			FActorSpawnParameters Params;
			Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
			Camera = W->SpawnActor<ACameraActor>(ACameraActor::StaticClass(),
				FTransform((TargetPos - CameraPos).Rotation(), CameraPos), Params);
		}
		if (!Camera.IsValid())
		{
			FailedShots.Add(Shot.Name);
			++ShotIndex;
			PhaseTime = 0.0f;
			if (!Shots.IsValidIndex(ShotIndex))
			{
				Stop();
				return false;
			}
			return true;
		}
		Camera->SetActorLocationAndRotation(CameraPos, (TargetPos - CameraPos).Rotation());
		Camera->GetCameraComponent()->SetFieldOfView(Shot.Fov);
		LocalPC->SetViewTarget(Camera.Get());
		// Keep the HUD hidden for every frame in case it was created after Start().
		if (AHUD* Hud = LocalPC->GetHUD())
		{
			if (Hud->bShowHUD)
			{
				bHudWasShown = true;
			}
			Hud->bShowHUD = false;
		}
		// Let the renderer draw a few frames from the new camera before the screenshot.
		if (PhaseTime >= ViewWarmupSeconds)
		{
			IFileManager::Get().Delete(*ShotPath, false, true, true);
			FScreenshotRequest::RequestScreenshot(ShotPath, false, false);
			RequestTime = 0.0f;
			bRequested = true;
			UE_LOG(LogAetherwakeEmpires, Warning,
				TEXT("[StationViewCapture] screenshot %s from %s looking at %s (fov %.0f)."),
				*ShotPath, *CameraPos.ToCompactString(), *TargetPos.ToCompactString(), Shot.Fov);
		}
		return true;
	}
	RequestTime += DeltaSeconds;
	const bool bFile = IFileManager::Get().FileSize(*ShotPath) > 0;
	const bool bDone = bFile && !FScreenshotRequest::IsScreenshotRequested() && RequestTime >= ViewSettleSeconds;
	if (bDone || RequestTime >= ViewTimeoutSeconds)
	{
		if (bFile)
		{
			SavedFiles.Add(ShotPath);
		}
		else
		{
			FailedShots.Add(Shot.Name);
		}
		UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[StationViewCapture] view %s %s."),
			*Shot.Name, bFile ? TEXT("saved") : TEXT("failed"));
		++ShotIndex;
		PhaseTime = 0.0f;
		RequestTime = 0.0f;
		bRequested = false;
		if (!Shots.IsValidIndex(ShotIndex))
		{
			Stop();
			return false;
		}
	}
	return true;
}

ASRStationVisualTest::ASRStationVisualTest()
{
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.TickInterval = 0.0f;
	bReplicates = true;
	bAlwaysRelevant = true;
}

void ASRStationVisualTest::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);
	DOREPLIFETIME(ASRStationVisualTest, DerelictSignature);
	DOREPLIFETIME(ASRStationVisualTest, CorporateSignature);
	DOREPLIFETIME(ASRStationVisualTest, DerelictLightLocations);
	DOREPLIFETIME(ASRStationVisualTest, DerelictLightRadii);
	DOREPLIFETIME(ASRStationVisualTest, DerelictLightBaseIntensities);
	DOREPLIFETIME(ASRStationVisualTest, DerelictLightColors);
	DOREPLIFETIME(ASRStationVisualTest, DerelictFlickerIndices);
	DOREPLIFETIME(ASRStationVisualTest, FlickerSampleTimes);
	DOREPLIFETIME(ASRStationVisualTest, FlickerSampleScales);
}

void ASRStationVisualTest::BeginPlay()
{
	Super::BeginPlay();
	UE_LOG(LogAetherwakeEmpires, Warning,
		TEXT("[StationVisualHost] station visual co-op test starting, waiting for the client."));
}

APlayerController* ASRStationVisualTest::FindLocalController() const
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

APlayerController* ASRStationVisualTest::FindRemoteController() const
{
	UWorld* World = GetWorld();
	if (!World)
	{
		return nullptr;
	}
	for (FConstPlayerControllerIterator It = World->GetPlayerControllerIterator(); It; ++It)
	{
		APlayerController* PC = It->Get();
		if (PC && !PC->IsLocalController() && PC->GetPawn() != nullptr)
		{
			return PC;
		}
	}
	return nullptr;
}

ASRStationGenerator* ASRStationVisualTest::FindMapGenerator() const
{
	UWorld* World = GetWorld();
	if (!World)
	{
		return nullptr;
	}
	for (TActorIterator<ASRStationGenerator> It(World); It; ++It)
	{
		if (It->GetBuiltSeed() == VisualTestSeed && !It->IsCorporate() && It->GetVisualCorridorMeshCount() > 0)
		{
			return *It;
		}
	}
	return nullptr;
}

void ASRStationVisualTest::ApplyHostNetSettings()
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
		UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[StationVisualHost] host link packet loss %d percent"), HostLoss);
	}
	int32 HostLag = 0;
	if (FParse::Value(FCommandLine::Get(), TEXT("SRHostLag="), HostLag) && HostLag > 0)
	{
		const FString Reply = PC->ConsoleCommand(FString::Printf(TEXT("Net PktLag=%d"), HostLag));
		PC->ConsoleCommand(FString::Printf(TEXT("Net PktLagVariance=%d"), FMath::Max(1, HostLag / 4)));
		UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[StationVisualHost] host link latency %d ms: %s"),
			HostLag, *Reply.TrimStartAndEnd());
	}
}

void ASRStationVisualTest::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	if (bFinished || !HasAuthority())
	{
		return;
	}
	ApplyHostNetSettings();
	TotalTime += DeltaSeconds;
	if (TotalTime > 120.0f)
	{
		Check(false, TEXT("station visual co-op test completes"), TEXT("timeout after 120 s"));
		Finish();
		return;
	}
	if (bSent)
	{
		UWorld* World = GetWorld();
		const float Now = World ? World->GetTimeSeconds() : TotalTime;
		if (!bSamplesSent && DerelictGenerator != nullptr)
		{
			// Sample the 7 flicker lamps on the host clock. The client rebuilds the same lamps
			// and compares its own brightness at these server times.
			while (SampleCount < LightSampleCount && Now >= NextSampleTime)
			{
				const TArray<float> Current = DerelictGenerator->GetFlickerLightIntensities();
				FlickerSampleTimes.Add(Now);
				for (int32 Lamp = 0; Lamp < FlickerBaseIntensities.Num(); ++Lamp)
				{
					const float Base = FlickerBaseIntensities[Lamp];
					const float Scale = (Base > 0.0f && Current.IsValidIndex(Lamp)) ? Current[Lamp] / Base : 0.0f;
					FlickerSampleScales.Add(Scale);
					FlickerScaleMin[Lamp] = FMath::Min(FlickerScaleMin[Lamp], Scale);
					FlickerScaleMax[Lamp] = FMath::Max(FlickerScaleMax[Lamp], Scale);
				}
				NextSampleTime += LightSampleIntervalSeconds;
				++SampleCount;
			}
			if (SampleCount >= LightSampleCount)
			{
				bool bAllLampsFlicker = FlickerBaseIntensities.Num() == ExpectedFlickerLampCount;
				FString LampDetail;
				for (int32 Lamp = 0; Lamp < FlickerBaseIntensities.Num(); ++Lamp)
				{
					const float Range = FlickerScaleMax[Lamp] - FlickerScaleMin[Lamp];
					bAllLampsFlicker = bAllLampsFlicker && Range >= LightMinFlickerRange
						&& FlickerScaleMin[Lamp] >= LightMinScale && FlickerScaleMax[Lamp] <= LightMaxScale;
					LampDetail += FString::Printf(TEXT("%slamp%d=%.2f..%.2f(range %.2f)"), Lamp ? TEXT(" ") : TEXT(""),
						Lamp + 1, FlickerScaleMin[Lamp], FlickerScaleMax[Lamp], Range);
				}
				Check(bAllLampsFlicker, TEXT("host 7 flicker lamps change brightness over time"),
					FString::Printf(TEXT("%d lamps, %d samples over %.1f s at %.1f s intervals: %s"),
						FlickerBaseIntensities.Num(), FlickerSampleTimes.Num(),
						FlickerSampleTimes.Num() > 0 ? FlickerSampleTimes.Last() - FlickerSampleTimes[0] : 0.0f,
						LightSampleIntervalSeconds, *LampDetail));
				bSamplesSent = true;
				SamplesSentTime = TotalTime;
				ForceNetUpdate();
				UE_LOG(LogAetherwakeEmpires, Warning,
					TEXT("[StationVisualHost] flicker samples sent to the client at %.2f s: %d samples of %d lamps."),
					TotalTime, FlickerSampleTimes.Num(), FlickerBaseIntensities.Num());
			}
		}
		if (bSamplesSent && TotalTime - SamplesSentTime >= LightFinishDelaySeconds)
		{
			// Same-spot view frames: on a rendered host, place a camera at each station view and
			// save one PNG per view before the report is written.
			if (!bViewCaptureDone)
			{
				if (!bViewCaptureStarted)
				{
					bViewCaptureStarted = true;
					bViewCaptureAvail = DerelictGenerator != nullptr
						&& ViewCapture.Start(World, FindLocalController(), DerelictGenerator->GetActorTransform(), TEXT("StationViewHost_"));
					UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[StationVisualHost] host view capture %s at %.2f s."),
						bViewCaptureAvail ? TEXT("started") : TEXT("skipped (no renderer or viewport)"), TotalTime);
				}
				if (bViewCaptureAvail && ViewCapture.IsActive())
				{
					ViewCapture.Tick(DeltaSeconds);
					return;
				}
				if (bViewCaptureAvail)
				{
					Check(ViewCapture.GetShotCount() > 0 && ViewCapture.GetSavedCount() == ViewCapture.GetShotCount(),
						TEXT("host view frames saved"),
						FString::Printf(TEXT("%d of %d views saved: %s"), ViewCapture.GetSavedCount(), ViewCapture.GetShotCount(),
							*FString::Join(ViewCapture.GetSavedFiles(), TEXT(", "))));
				}
				bViewCaptureDone = true;
			}
			Finish();
		}
		return;
	}

	ASRStationGenerator* MapGenerator = FindMapGenerator();
	if (!MapGenerator || !FindRemoteController())
	{
		return;
	}

	// Spawn a corporate station at the same seed so the alien damage pass is compared too.
	// Its visuals are built on the host here, and the client rebuilds them from the replicated
	// seed and corporate flag. Keep it 300 m from the map station: at the same place its
	// coplanar clean panels (and its crates) would overlap the derelict station and hide it.
	FActorSpawnParameters SpawnParams;
	SpawnParams.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	CorporateGenerator = GetWorld()->SpawnActor<ASRStationGenerator>(
		ASRStationGenerator::StaticClass(), FTransform(FRotator::ZeroRotator, FVector(0.0f, 30000.0f, 0.0f)), SpawnParams);
	if (!CorporateGenerator)
	{
		Check(false, TEXT("host builds a corporate station for the visual check"), TEXT("spawn failed"));
		Finish();
		return;
	}
	CorporateGenerator->bCorporate = true;
	CorporateGenerator->bBuildOnBeginPlay = false;
	CorporateGenerator->BuildLayout(SRStation::GenerateLayout(VisualTestSeed));

	DerelictSignature = MapGenerator->GetVisualSignature();
	CorporateSignature = CorporateGenerator->GetVisualSignature();
	UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[StationVisualHost] derelict signature: %s"), *DerelictSignature);
	UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[StationVisualHost] corporate signature: %s"), *CorporateSignature);

	// Replicate the derelict lamp layout and start the flicker sample window.
	DerelictGenerator = MapGenerator;
	DerelictLightLocations = MapGenerator->GetLightWorldLocations();
	DerelictLightRadii = MapGenerator->GetLightRadii();
	DerelictLightBaseIntensities = MapGenerator->GetLightBaseIntensities();
	DerelictLightColors = MapGenerator->GetLightColors();
	DerelictFlickerIndices = MapGenerator->GetFlickerLightIndices();
	FlickerBaseIntensities = MapGenerator->GetFlickerLightBaseIntensities();
	FlickerScaleMin.Init(TNumericLimits<float>::Max(), FlickerBaseIntensities.Num());
	FlickerScaleMax.Init(-TNumericLimits<float>::Max(), FlickerBaseIntensities.Num());
	UE_LOG(LogAetherwakeEmpires, Warning,
		TEXT("[StationVisualHost] derelict lamp layout: %d lights, %d positions, %d flicker lamps, indices [%s]."),
		MapGenerator->GetLightCount(), DerelictLightLocations.Num(), FlickerBaseIntensities.Num(),
		*FString::JoinBy(DerelictFlickerIndices, TEXT(","), [](int32 Index) { return FString::FromInt(Index); }));

	const bool bDerelictOk = MapGenerator->GetVisualCorridorMeshCount() > 0 && MapGenerator->GetVisualRoomMeshCount() > 0
		&& MapGenerator->GetVisualRoomInstanceCount() > 0 && MapGenerator->GetVisualCargoBayMeshCount() > 0
		&& MapGenerator->GetDamageMeshCount() == 0;
	Check(bDerelictOk, TEXT("host derelict station has corridor, room and cargo visuals and no alien damage"),
		DerelictSignature);
	const bool bCorporateOk = CorporateGenerator->GetVisualCorridorMeshCount() > 0 && CorporateGenerator->GetVisualRoomMeshCount() > 0
		&& CorporateGenerator->GetVisualRoomInstanceCount() > 0 && CorporateGenerator->GetVisualCargoBayMeshCount() > 0
		&& CorporateGenerator->GetDamageMeshCount() > 0;
	Check(bCorporateOk, TEXT("host corporate station has corridor, room, cargo and alien damage visuals"),
		CorporateSignature);
	// Both stations carry one reactor in the Reactor room at the scan fit: uniform scale 1.00
	// at offset (+40, -40, 0) cm from the room centre (Saved/ReactorFitScanReport.txt).
	{
		const SRStation::FLayout TestLayout = SRStation::GenerateLayout(VisualTestSeed);
		const int32 ReactorRoom = TestLayout.FindRoom(SRStation::ERoomRole::Reactor);
		bool bReactorOk = ReactorRoom != INDEX_NONE;
		FString ReactorDetail;
		if (ReactorRoom != INDEX_NONE)
		{
			const FVector Min = SRStation::WorldMin(TestLayout.Rooms[ReactorRoom].Cells);
			const FVector Max = SRStation::WorldMax(TestLayout.Rooms[ReactorRoom].Cells);
			const FVector Expected((Min.X + Max.X) * 0.5f + 40.0f, (Min.Y + Max.Y) * 0.5f - 40.0f, 0.0f);
			ASRStationGenerator* Generators[] = { MapGenerator, CorporateGenerator };
			for (ASRStationGenerator* Generator : Generators)
			{
				const TCHAR* Name = Generator == MapGenerator ? TEXT("derelict") : TEXT("corporate");
				const TArray<TObjectPtr<UStaticMeshComponent>>& Reactors = Generator->GetVisualReactorMeshes();
				bReactorOk &= Reactors.Num() == 1;
				if (Reactors.Num() == 1 && Reactors[0])
				{
					const FVector Local = Generator->GetActorTransform().InverseTransformPosition(
						Reactors[0]->GetComponentLocation());
					const FVector Scale = Reactors[0]->GetComponentScale();
					const bool bSpotOk = FVector::Dist(Local, Expected) <= 1.0f
						&& FMath::Abs(Scale.X - 1.0f) <= 0.001f && FMath::Abs(Scale.Y - 1.0f) <= 0.001f
						&& FMath::Abs(Scale.Z - 1.0f) <= 0.001f;
					bReactorOk &= bSpotOk;
					ReactorDetail += FString::Printf(TEXT("%s reactor at (%.0f, %.0f, %.0f) scale %.2f %s; "),
						Name, Local.X, Local.Y, Local.Z, Scale.X,
						bSpotOk ? TEXT("equals the scan fit") : TEXT("is off the scan fit"));
				}
				else
				{
					ReactorDetail += FString::Printf(TEXT("%s %d reactors; "), Name, Reactors.Num());
				}
			}
			ReactorDetail += FString::Printf(TEXT("reactor room centre (%.0f, %.0f), scan fit offset (+40, -40)"),
				(Min.X + Max.X) * 0.5f, (Min.Y + Max.Y) * 0.5f);
		}
		Check(bReactorOk, TEXT("host stations place the reactor at the scan fit"), ReactorDetail);
	}
	Check(MapGenerator->GetStationPropCount() > 0 && MapGenerator->GetBloodSplatCount() > 0 && MapGenerator->GetGrimeMeshCount() > 0,
		TEXT("host derelict station has props, blood splats and grime"),
		FString::Printf(TEXT("%d station props, %d blood splat meshes, %d grime meshes"),
			MapGenerator->GetStationPropCount(), MapGenerator->GetBloodSplatCount(), MapGenerator->GetGrimeMeshCount()));
	Check(CorporateGenerator->GetStationPropCount() > 0 && CorporateGenerator->GetBloodSplatCount() > 0 && CorporateGenerator->GetGrimeMeshCount() == 0,
		TEXT("host corporate station has props and blood splats and no grime"),
		FString::Printf(TEXT("%d station props, %d blood splat meshes, %d grime meshes"),
			CorporateGenerator->GetStationPropCount(), CorporateGenerator->GetBloodSplatCount(), CorporateGenerator->GetGrimeMeshCount()));
	const bool bHostLightsOk = FlickerBaseIntensities.Num() == ExpectedFlickerLampCount
		&& DerelictFlickerIndices.Num() == FlickerBaseIntensities.Num()
		&& DerelictLightLocations.Num() == MapGenerator->GetLightCount()
		&& DerelictLightLocations.Num() == DerelictLightRadii.Num()
		&& DerelictLightLocations.Num() == DerelictLightBaseIntensities.Num()
		&& DerelictLightLocations.Num() == DerelictLightColors.Num();
	Check(bHostLightsOk, TEXT("host derelict station lines up 7 flicker lamps"),
		FString::Printf(TEXT("%d flicker lamps of %d lights, %d positions, %d radii, %d colours, %d bases"),
			FlickerBaseIntensities.Num(), MapGenerator->GetLightCount(), DerelictLightLocations.Num(),
			DerelictLightRadii.Num(), DerelictLightColors.Num(), DerelictLightBaseIntensities.Num()));

	ForceNetUpdate();
	bSent = true;
	SendTime = TotalTime;
	const float Now = GetWorld()->GetTimeSeconds();
	NextSampleTime = Now + LightSampleStartDelaySeconds;
	UE_LOG(LogAetherwakeEmpires, Warning,
		TEXT("[StationVisualHost] signatures and lamp layout sent to the client at %.2f s; flicker samples start at %.2f s."),
		TotalTime, NextSampleTime);
}

void ASRStationVisualTest::Check(bool bCondition, const FString& Step, const FString& Detail)
{
	++Checks;
	const FString Line = FString::Printf(TEXT("%s  %-66s %s"), bCondition ? TEXT("PASS") : TEXT("FAIL"), *Step, *Detail);
	Results.Add(Line);
	if (bCondition)
	{
		UE_LOG(LogAetherwakeEmpires, Log, TEXT("[StationVisualHost] %s"), *Line);
	}
	else
	{
		++Failures;
		UE_LOG(LogAetherwakeEmpires, Error, TEXT("[StationVisualHost] %s"), *Line);
	}
}

void ASRStationVisualTest::Finish()
{
	if (bFinished)
	{
		return;
	}
	bFinished = true;
	const FString Summary = FString::Printf(TEXT("RESULT: %s (%d checks, %d failed)"),
		Failures == 0 ? TEXT("PASS") : TEXT("FAIL"), Checks, Failures);
	Results.Add(Summary);
	UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[StationVisualHost] %s"), *Summary);

	TArray<FString> Lines;
	Lines.Add(SRBuildMarker());
	Lines.Add(FString::Printf(TEXT("derelict: %s"), *DerelictSignature));
	Lines.Add(FString::Printf(TEXT("corporate: %s"), *CorporateSignature));
	Lines.Add(FString::Printf(TEXT("derelict lamps: %d lights, %d flicker lamps, host samples %d over %.1f to %.1f s"),
		DerelictLightLocations.Num(), FlickerBaseIntensities.Num(), FlickerSampleTimes.Num(),
		FlickerSampleTimes.Num() > 0 ? FlickerSampleTimes[0] : 0.0f,
		FlickerSampleTimes.Num() > 0 ? FlickerSampleTimes.Last() : 0.0f));
	Lines.Append(Results);
	const FString Path = FPaths::ProjectSavedDir() / TEXT("StationVisualSyncHostReport.txt");
	FFileHelper::SaveStringToFile(FString::Join(Lines, TEXT("\n")) + TEXT("\n"), *Path);
	UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[StationVisualHost] report written to %s"), *Path);
	// The host stays up so the client keeps receiving the replicated signatures and lamp samples;
	// the run script stops the host process after the client has written its report.
	UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[StationVisualHost] host stays up until the client finishes."));
}
