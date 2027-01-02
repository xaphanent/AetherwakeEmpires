#include "Tests/SRAcidPoolTimingTest.h"

#include "AetherwakeEmpires.h"
#include "AI/SREnemyCharacter.h"
#include "Camera/PlayerCameraManager.h"
#include "Components/SceneCaptureComponent2D.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "Engine/SceneCapture2D.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Game/SRGameMode.h"
#include "Game/SRHUD.h"
#include "Game/SRPlayerController.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformMisc.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Player/SRMarineCharacter.h"
#include "Station/SRStationGenerator.h"
#include "TextureResource.h"
#include "UnrealClient.h"

int32 ASRAcidPoolTimingTest::RunStage = 0;
int32 ASRAcidPoolTimingTest::Checks = 0;
int32 ASRAcidPoolTimingTest::Failures = 0;
bool ASRAcidPoolTimingTest::bFinished = false;
TArray<FString> ASRAcidPoolTimingTest::Results;

ASRAcidPoolTimingTest::ASRAcidPoolTimingTest()
{
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.TickInterval = 0.0f;
}

void ASRAcidPoolTimingTest::BeginPlay()
{
	Super::BeginPlay();
	StageStartTime = GetWorld() ? GetWorld()->GetTimeSeconds() : 0.0f;
	bCapture = FParse::Param(FCommandLine::Get(), TEXT("SRAcidPoolTimingCapture"));
}

void ASRAcidPoolTimingTest::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	if (bFinished || !GetWorld())
	{
		return;
	}
	const float Now = GetWorld()->GetTimeSeconds();
	const FString MapName = UWorld::RemovePIEPrefix(GetWorld()->GetMapName());

	if (RunStage == 0)
	{
		if (Now - StageStartTime < 0.8f)
		{
			return;
		}
		ASRGameMode* GameMode = Cast<ASRGameMode>(GetWorld()->GetAuthGameMode());
		ASRPlayerController* PC = Cast<ASRPlayerController>(GetWorld()->GetFirstPlayerController());
		ASRStationGenerator* Generator = nullptr;
		for (TActorIterator<ASRStationGenerator> It(GetWorld()); It; ++It)
		{
			Generator = *It;
			break;
		}
		Check(MapName == TEXT("L_Station"), TEXT("Acid timing check starts on L_Station"), MapName);
		Check(GameMode && GameMode->IsMissionMap(), TEXT("game mode recognises the L_Station mission map"),
			FString::Printf(TEXT("gameMode=%s"), GameMode ? *GameMode->GetName() : TEXT("none")));
		Check(Generator && Generator->GetBuiltSeed() == 100, TEXT("L_Station station is generated"),
			FString::Printf(TEXT("generator=%s seed=%d"),
				Generator ? *Generator->GetName() : TEXT("none"),
				Generator ? Generator->GetBuiltSeed() : 0));
		if (PC && PC->IsLoadoutScreenOpen())
		{
			PC->CloseLoadoutScreen();
		}
		Check(PC && !PC->IsLoadoutScreenOpen(), TEXT("pre-deploy loadout screen is closed for the fight"),
			FString::Printf(TEXT("pc=%s loadoutOpen=%d"), PC ? *PC->GetName() : TEXT("none"),
				PC && PC->IsLoadoutScreenOpen() ? 1 : 0));
		if (Failures > 0)
		{
			Finish();
			return;
		}
		StageStartTime = Now;
		RunStage = 1;
		return;
	}

	if (RunStage == 1)
	{
		// Let the player controller finish its one-time Acid Pool marker material prewarm.
		if (Now - StageStartTime < 1.0f)
		{
			return;
		}
		ASRGameMode* GameMode = Cast<ASRGameMode>(GetWorld()->GetAuthGameMode());
		ASRMarineCharacter* Marine = FindLiveMarine();
		if (!EnsureRenderProbe())
		{
			Check(false, TEXT("Acid Pool floor marker render probe starts on L_Station"),
				TEXT("scene capture is unavailable"));
			Finish();
			return;
		}
		UpdateRenderProbeView();
		RenderProbe->GetCaptureComponent2D()->CaptureScene();
		if (!ReadRenderProbeGreenPixels(BaselineGreenPixels))
		{
			bRenderProbeFailed = true;
		}
		if (bCapture && !bScreenshotWarmed)
		{
			const FString WarmShotPath = FPaths::ConvertRelativePathToFull(
				FPaths::ProjectSavedDir() / TEXT("AcidStationTiming_00_Warm.png"));
			if (!bScreenshotWarmRequested)
			{
				IFileManager::Get().Delete(*WarmShotPath, false, true, true);
				FScreenshotRequest::RequestScreenshot(WarmShotPath, false, false);
				bScreenshotWarmRequested = true;
				StageStartTime = Now;
				return;
			}
			if (FScreenshotRequest::IsScreenshotRequested() && Now - StageStartTime < 3.0f)
			{
				return;
			}
			IFileManager::Get().Delete(*WarmShotPath, false, true, true);
			bScreenshotWarmed = true;
		}
		ASREnemyCharacter* MiniBoss = GameMode && Marine
			? GameMode->SpawnEnemyOfArchetypeNear(Marine, ESREnemyArchetype::AlienMiniBoss, 0.0f, 0.0f)
			: nullptr;
		Check(MiniBoss != nullptr, TEXT("real MiniBoss spawns on L_Station"),
			FString::Printf(TEXT("boss=%s marine=%s"), MiniBoss ? *MiniBoss->GetName() : TEXT("none"),
				Marine ? *Marine->GetName() : TEXT("none")));
		if (Failures > 0 || !MiniBoss)
		{
			Finish();
			return;
		}
		StageStartTime = Now;
		RunStage = 2;
		UE_LOG(LogAetherwakeEmpires, Warning,
			TEXT("[AcidTiming] live MiniBoss on L_Station: spawned %s near %s; waiting for AI Acid Pool."),
			*MiniBoss->GetName(), *Marine->GetName());
		return;
	}

	if (RunStage == 2)
	{
		if (Now - StageStartTime > 20.0f)
		{
			Check(false, TEXT("real MiniBoss AI uses Acid Pool on L_Station"),
				FString::Printf(TEXT("no Acid Pool warning after %.1f s"), Now - StageStartTime));
			Finish();
			return;
		}
		ASREnemyCharacter* MiniBoss = FindLiveMiniBoss();
		ASRMarineCharacter* Marine = FindLiveMarine();
		if (!MiniBoss || !Marine || !Marine->IsAlive())
		{
			Check(false, TEXT("real MiniBoss fight stays active on L_Station"),
				FString::Printf(TEXT("boss=%s marine=%s"), MiniBoss ? *MiniBoss->GetName() : TEXT("none"),
					Marine ? *Marine->GetName() : TEXT("none")));
			Finish();
			return;
		}
		if (!MiniBoss->IsBossAcidWarningActive() || MiniBoss->GetActiveBossAbility() != ESRBossAbility::AcidPool)
		{
			return;
		}

		const float WarningTime = MiniBoss->GetBossAcidWarningTime();
		const float Remaining = MiniBoss->GetBossAcidWarningRemaining();
		const FVector CueLocation = MiniBoss->GetBossAcidWarningCueLocation();
		const float CueRadius = MiniBoss->GetBossAcidWarningCueRadius();
		const FVector TargetLocation = MiniBoss->GetBossAcidTargetLocation();
		const float BaseRadius = MiniBoss->GetBossAcidRadius();
		const bool bMarkerVisible = MiniBoss->IsBossAcidWarningCueVisible()
			&& FVector::Dist2D(CueLocation, TargetLocation) <= 5.0f
			&& CueRadius >= BaseRadius - 1.0f && CueRadius <= BaseRadius * 1.6f
			&& CueLocation.Z >= -10.0f && CueLocation.Z <= 10.0f;
		FString HudLabel;
		float HudFraction = 0.0f;
		const bool bHudWarning = ASRHUD::GetActiveAcidWarning(GetWorld(), HudLabel, HudFraction);

		Check(MiniBoss->GetLastBossAbility() == ESRBossAbility::AcidPool && MiniBoss->GetBossAbilityUseCount() > 0,
			TEXT("real MiniBoss AI uses Acid Pool on L_Station"),
			FString::Printf(TEXT("ability=%s uses=%d distance=%.0f"),
				*UEnum::GetValueAsString(MiniBoss->GetLastBossAbility()), MiniBoss->GetBossAbilityUseCount(),
				FVector::Dist2D(MiniBoss->GetActorLocation(), Marine->GetActorLocation())));
		Check(FMath::IsNearlyEqual(WarningTime, 1.1f, 0.01f),
			TEXT("Acid Pool warning uses the default 1.1 s duration on L_Station"),
			FString::Printf(TEXT("duration=%.3f s remaining=%.3f s"), WarningTime, Remaining));
		Check(bHudWarning && HudLabel.Contains(TEXT("ACID POOL INCOMING")) && HudFraction > 0.0f && HudFraction <= 1.0f,
			TEXT("Acid Pool HUD warning shows on L_Station"),
			FString::Printf(TEXT("label=\"%s\" fraction=%.2f remaining=%.2f s"), *HudLabel, HudFraction, Remaining));
		Check(Remaining >= 0.90f && bMarkerVisible,
			TEXT("Acid Pool floor marker is visible on the first warning frame before impact"),
			FString::Printf(TEXT("visible=%d remaining=%.2f s cue=(%.0f,%.0f,%.0f) target=(%.0f,%.0f,%.0f) radius=%.0f"),
				MiniBoss->IsBossAcidWarningCueVisible() ? 1 : 0, Remaining,
				CueLocation.X, CueLocation.Y, CueLocation.Z,
				TargetLocation.X, TargetLocation.Y, TargetLocation.Z, CueRadius));

		WarningStartTime = Now;
		InitialRemaining = Remaining;
		WarningHealth = Marine->GetHealth();
		ProbeMarkerRender(Remaining);
		RequestShot(TEXT("AcidStationTiming_01_Start.png"), TEXT("warning start"), Remaining);
		RunStage = 3;
		return;
	}

	if (RunStage == 3)
	{
		ASREnemyCharacter* MiniBoss = FindLiveMiniBoss();
		ASRMarineCharacter* Marine = FindLiveMarine();
		if (!MiniBoss || !Marine)
		{
			Check(false, TEXT("Acid Pool warning stays active on L_Station"),
				FString::Printf(TEXT("boss=%s marine=%s"), MiniBoss ? *MiniBoss->GetName() : TEXT("none"),
					Marine ? *Marine->GetName() : TEXT("none")));
			Finish();
			return;
		}
		if (Now - WarningStartTime > 5.0f)
		{
			Check(false, TEXT("Acid Pool warning resolves on L_Station"),
				FString::Printf(TEXT("warning still active after %.1f s"), Now - WarningStartTime));
			Finish();
			return;
		}

		if (MiniBoss->IsBossAcidWarningActive() && MiniBoss->GetActiveBossAbility() == ESRBossAbility::AcidPool)
		{
			const float Remaining = MiniBoss->GetBossAcidWarningRemaining();
			const bool bMarkerVisible = MiniBoss->IsBossAcidWarningCueVisible();
			FString HudLabel;
			float HudFraction = 0.0f;
			const bool bHudWarning = ASRHUD::GetActiveAcidWarning(GetWorld(), HudLabel, HudFraction);
			if (!bMarkerVisible)
			{
				bMarkerMissing = true;
			}
			if (!bHudWarning)
			{
				bHudMissing = true;
			}
			if (!bSawEarly && Remaining <= 0.85f)
			{
				bSawEarly = true;
				Check(bMarkerVisible && bHudWarning,
					TEXT("Acid Pool floor marker is visible early in the warning before impact"),
					FString::Printf(TEXT("remaining=%.2f s markerVisible=%d hud=%d"), Remaining,
						bMarkerVisible ? 1 : 0, bHudWarning ? 1 : 0));
			}
			if (!bSawMid && Remaining <= 0.50f)
			{
				bSawMid = true;
				Check(bMarkerVisible && bHudWarning,
					TEXT("Acid Pool floor marker is visible mid-way through the warning before impact"),
					FString::Printf(TEXT("remaining=%.2f s markerVisible=%d hud=%d"), Remaining,
						bMarkerVisible ? 1 : 0, bHudWarning ? 1 : 0));
			}
			if (!bSawLate && Remaining <= 0.20f)
			{
				bSawLate = true;
				Check(bMarkerVisible && bHudWarning,
					TEXT("Acid Pool floor marker is visible near the end of the warning before impact"),
					FString::Printf(TEXT("remaining=%.2f s markerVisible=%d hud=%d"), Remaining,
						bMarkerVisible ? 1 : 0, bHudWarning ? 1 : 0));
			}
			ProbeMarkerRender(Remaining);
			if (!bRequestedMidShot && Remaining <= 0.70f)
			{
				bRequestedMidShot = true;
				RequestShot(TEXT("AcidStationTiming_02_Mid.png"), TEXT("warning mid"), Remaining);
			}
			return;
		}

		const float HealthAfter = Marine->GetHealth();
		FString ClearedLabel;
		float ClearedFraction = 0.0f;
		const bool bHudCleared = !ASRHUD::GetActiveAcidWarning(GetWorld(), ClearedLabel, ClearedFraction);
		const bool bCueCleared = !MiniBoss->IsBossAcidWarningCueVisible();
		Check(bSawEarly && bSawMid && bSawLate && !bMarkerMissing && !bHudMissing,
			TEXT("Acid Pool floor marker stays visible through the 1.1 s warning before impact"),
			FString::Printf(TEXT("early=%d mid=%d late=%d markerMissing=%d hudMissing=%d"),
				bSawEarly ? 1 : 0, bSawMid ? 1 : 0, bSawLate ? 1 : 0,
				bMarkerMissing ? 1 : 0, bHudMissing ? 1 : 0));
		Check(FirstRenderedRemaining >= 0.95f,
			TEXT("Acid Pool floor marker is rendered by 0.95 s remaining at the default 1.1 s warning"),
			FString::Printf(TEXT("renderedRemaining=%.2f s baselineGreen=%d peakGreen=%d renderProbeFailed=%d"),
				FirstRenderedRemaining, BaselineGreenPixels, PeakGreenPixels, bRenderProbeFailed ? 1 : 0));
		Check(Marine->IsAlive() && bHudCleared && bCueCleared && HealthAfter < WarningHealth - 0.5f,
			TEXT("Acid Pool impact damages the Marine and clears the marker on L_Station"),
			FString::Printf(TEXT("alive=%d health %.1f -> %.1f hudCleared=%d markerCleared=%d remainingAtStart=%.2f"),
				Marine->IsAlive() ? 1 : 0, WarningHealth, HealthAfter, bHudCleared ? 1 : 0,
				bCueCleared ? 1 : 0, InitialRemaining));
		MiniBoss->Destroy();
		StageStartTime = Now;
		RunStage = 4;
		return;
	}

	if (RunStage == 4)
	{
		if (FScreenshotRequest::IsScreenshotRequested() && Now - StageStartTime < 3.0f)
		{
			return;
		}
		if (bCapture)
		{
			Check(CapturedFiles.Num() >= 1, TEXT("Acid Pool timing warning frame is requested"),
				FString::Printf(TEXT("frames=%d"), CapturedFiles.Num()));
			for (const FString& ShotPath : CapturedFiles)
			{
				const int64 Bytes = IFileManager::Get().FileSize(*ShotPath);
				Check(Bytes > 0, TEXT("Acid Pool timing warning frame is saved"),
					FString::Printf(TEXT("%s bytes=%lld"), *FPaths::GetCleanFilename(ShotPath), Bytes));
			}
		}
		Finish();
	}
}

bool ASRAcidPoolTimingTest::EnsureRenderProbe()
{
	if (RenderProbe && RenderTarget)
	{
		return true;
	}
	UWorld* World = GetWorld();
	if (!World)
	{
		return false;
	}
	RenderTarget = NewObject<UTextureRenderTarget2D>(this, TEXT("AcidMarkerRenderTarget"));
	RenderTarget->RenderTargetFormat = RTF_RGBA8_SRGB;
	RenderTarget->ClearColor = FLinearColor::Black;
	RenderTarget->InitAutoFormat(256, 144);
	RenderTarget->UpdateResourceImmediate(true);

	FActorSpawnParameters SpawnParams;
	SpawnParams.Owner = this;
	SpawnParams.ObjectFlags |= RF_Transient;
	SpawnParams.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	RenderProbe = World->SpawnActor<ASceneCapture2D>(ASceneCapture2D::StaticClass(), FTransform::Identity, SpawnParams);
	USceneCaptureComponent2D* Capture = RenderProbe ? RenderProbe->GetCaptureComponent2D() : nullptr;
	if (!Capture)
	{
		return false;
	}
	Capture->TextureTarget = RenderTarget;
	Capture->CaptureSource = ESceneCaptureSource::SCS_FinalColorLDR;
	Capture->bCaptureEveryFrame = false;
	Capture->bCaptureOnMovement = false;
	Capture->bAlwaysPersistRenderingState = true;
	return true;
}

void ASRAcidPoolTimingTest::ProbeMarkerRender(float Remaining)
{
	if (FirstRenderedRemaining >= 0.0f)
	{
		return;
	}
	UpdateRenderProbeView();
	if (RenderProbe && RenderProbe->GetCaptureComponent2D())
	{
		RenderProbe->GetCaptureComponent2D()->CaptureScene();
	}
	int32 GreenPixels = 0;
	if (RenderProbe && ReadRenderProbeGreenPixels(GreenPixels))
	{
		PeakGreenPixels = FMath::Max(PeakGreenPixels, GreenPixels);
		if (GreenPixels > BaselineGreenPixels + 1000)
		{
			FirstRenderedRemaining = Remaining;
		}
	}
	else
	{
		bRenderProbeFailed = true;
	}
}

void ASRAcidPoolTimingTest::UpdateRenderProbeView()
{
	if (!RenderProbe || !GetWorld())
	{
		return;
	}
	APlayerController* PC = GetWorld()->GetFirstPlayerController();
	USceneCaptureComponent2D* Capture = RenderProbe->GetCaptureComponent2D();
	if (!PC || !PC->PlayerCameraManager || !Capture)
	{
		return;
	}
	Capture->SetWorldLocationAndRotation(PC->PlayerCameraManager->GetCameraLocation(),
		PC->PlayerCameraManager->GetCameraRotation());
	Capture->FOVAngle = PC->PlayerCameraManager->GetFOVAngle();
}

bool ASRAcidPoolTimingTest::ReadRenderProbeGreenPixels(int32& OutGreenPixels)
{
	OutGreenPixels = 0;
	if (!RenderTarget)
	{
		return false;
	}
	FTextureRenderTargetResource* Resource = RenderTarget->GameThread_GetRenderTargetResource();
	if (!Resource)
	{
		return false;
	}
	TArray<FColor> Pixels;
	if (!Resource->ReadPixels(Pixels) || Pixels.Num() == 0)
	{
		return false;
	}
	for (int32 Index = 0; Index < Pixels.Num(); Index += 2)
	{
		const FColor& Pixel = Pixels[Index];
		if (Pixel.G >= 120 && Pixel.G > Pixel.R + 25 && Pixel.G > Pixel.B + 30)
		{
			++OutGreenPixels;
		}
	}
	return true;
}

void ASRAcidPoolTimingTest::RequestShot(const FString& FileName, const FString& Label, float Remaining)
{
	if (!bCapture || !GEngine || !GEngine->GameViewport || FScreenshotRequest::IsScreenshotRequested())
	{
		return;
	}
	const FString ShotPath = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / FileName);
	IFileManager::Get().Delete(*ShotPath, false, true, true);
	FScreenshotRequest::RequestScreenshot(ShotPath, false, false);
	CapturedFiles.Add(ShotPath);
	UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[AcidTiming] screenshot requested %s (%s) at remaining=%.2f s"),
		*FileName, *Label, Remaining);
}

ASREnemyCharacter* ASRAcidPoolTimingTest::FindLiveMiniBoss() const
{
	if (!GetWorld())
	{
		return nullptr;
	}
	for (TActorIterator<ASREnemyCharacter> It(GetWorld()); It; ++It)
	{
		if (IsValid(*It) && It->IsAlive() && It->GetEnemyArchetype() == ESREnemyArchetype::AlienMiniBoss)
		{
			return *It;
		}
	}
	return nullptr;
}

ASRMarineCharacter* ASRAcidPoolTimingTest::FindLiveMarine() const
{
	APlayerController* PC = GetWorld() ? GetWorld()->GetFirstPlayerController() : nullptr;
	return PC ? Cast<ASRMarineCharacter>(PC->GetPawn()) : nullptr;
}

void ASRAcidPoolTimingTest::Check(bool bCondition, const FString& Step, const FString& Detail)
{
	if (bCondition)
	{
		++Checks;
		Results.Add(FString::Printf(TEXT("PASS: %s (%s)"), *Step, *Detail));
		UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[AcidTiming] PASS: %s (%s)"), *Step, *Detail);
	}
	else
	{
		++Failures;
		Results.Add(FString::Printf(TEXT("FAIL: %s (%s)"), *Step, *Detail));
		UE_LOG(LogAetherwakeEmpires, Error, TEXT("[AcidTiming] FAIL: %s (%s)"), *Step, *Detail);
	}
}

void ASRAcidPoolTimingTest::Finish()
{
	if (bFinished)
	{
		return;
	}
	bFinished = true;
	TArray<FString> Lines = Results;
	Lines.Add(TEXT(""));
	Lines.Add(FString::Printf(TEXT("RESULT: %s (%d checks, %d failed)"),
		Failures == 0 ? TEXT("PASS") : TEXT("FAIL"), Checks, Failures));
	FFileHelper::SaveStringArrayToFile(Lines, *(FPaths::ProjectSavedDir() / TEXT("AcidPoolTimingReport.txt")));
	UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[AcidTiming] RESULT: %s (%d checks, %d failed)"),
		Failures == 0 ? TEXT("PASS") : TEXT("FAIL"), Checks, Failures);
	FPlatformMisc::RequestExit(false);
}
