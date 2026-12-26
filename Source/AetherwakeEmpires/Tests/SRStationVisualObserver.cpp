#include "Tests/SRStationVisualObserver.h"

#include "AetherwakeEmpires.h"
#include "Components/PointLightComponent.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/GameStateBase.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformMisc.h"
#include "Misc/App.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Station/SRStationGenerator.h"
#include "Tests/SRNetTestSwitch.h"
#include "Tests/SRStationVisualTest.h"
#include "UnrealClient.h"

namespace
{
	constexpr int32 ObserverVisualTestSeed = 100;
	constexpr float LightHistoryIntervalSeconds = 0.03f;
	constexpr float LightSampleMatchWindowSeconds = 0.12f;
	constexpr float LightWindowGuardSeconds = 0.2f;
	// Server clock estimate stability for the flicker range check: the offset between the synced
	// server clock and the client local clock must stay within the band for the hold time, and the
	// host sample window must hold at least this many client samples, before the window is read.
	constexpr float LightClockStableBandSeconds = 0.15f;
	constexpr float LightClockStableSeconds = 0.5f;
	constexpr int32 LightRangeMinSamples = 40;
	constexpr float LightMatchTolerance = 0.03f;
	constexpr float ObserverLightMinFlickerRange = 0.05f;
	constexpr float ObserverLightMinScale = 0.85f;
	constexpr float ObserverLightMaxScale = 1.01f;
	constexpr float LightPositionToleranceCm = 1.0f;
	constexpr float LightRadiusToleranceCm = 1.0f;
	constexpr float LightColorTolerance = 0.01f;
	constexpr float LightSteadyIntensityTolerance = 1.0f;
	constexpr float LightShotWaitSeconds = 3.0f;
	const TCHAR* LightShotFileName = TEXT("StationLightsNetClient.png");

	/** Client estimate of the host clock: the game state replicates the server world time. */
	float GetServerClock(const UWorld* World)
	{
		const AGameStateBase* GameState = World ? World->GetGameState<AGameStateBase>() : nullptr;
		return GameState ? static_cast<float>(GameState->GetServerWorldTimeSeconds())
			: (World ? World->GetTimeSeconds() : 0.0f);
	}
}

ASRStationVisualObserver::ASRStationVisualObserver()
{
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.TickInterval = 0.0f;
}

int32 ASRStationVisualObserver::CountFromSignature(const FString& Signature, const TCHAR* Key)
{
	const FString Prefix = FString::Printf(TEXT("%s="), Key);
	const int32 Start = Signature.Find(Prefix, ESearchCase::CaseSensitive);
	if (Start == INDEX_NONE)
	{
		return -1;
	}
	int32 End = Start + Prefix.Len();
	while (End < Signature.Len() && FChar::IsDigit(Signature[End]))
	{
		++End;
	}
	return FCString::Atoi(*Signature.Mid(Start + Prefix.Len(), End - Start - Prefix.Len()));
}

void ASRStationVisualObserver::CheckGenerator(const FString& Label, ASRStationGenerator* Generator, const FString& HostSignature)
{
	const FString Local = Generator ? Generator->GetVisualSignature() : FString(TEXT("missing"));
	struct FCategory { const TCHAR* Key; const TCHAR* Step; };
	const FCategory Categories[] = {
		{ TEXT("corridor"), TEXT("corridor kit parts") },
		{ TEXT("room"), TEXT("room panel instances") },
		{ TEXT("cargo"), TEXT("cargo bay shells") },
		{ TEXT("reactor"), TEXT("reactor meshes") },
		{ TEXT("damage"), TEXT("alien damage meshes") },
		{ TEXT("props"), TEXT("station props") },
		{ TEXT("blood"), TEXT("blood splat meshes") },
		{ TEXT("grime"), TEXT("grime meshes") }
	};
	for (const FCategory& Category : Categories)
	{
		const int32 HostCount = CountFromSignature(HostSignature, Category.Key);
		const int32 ClientCount = CountFromSignature(Local, Category.Key);
		const bool bOk = HostCount >= 0 && HostCount == ClientCount;
		Check(bOk, FString::Printf(TEXT("client %s %s match the host"), *Label, Category.Step),
			FString::Printf(TEXT("host %d, client %d"), HostCount, ClientCount));
	}
	const bool bSame = !HostSignature.IsEmpty() && Local == HostSignature;
	Check(bSame, FString::Printf(TEXT("client %s station visual signature equals the host"), *Label),
		FString::Printf(TEXT("host [%s], client [%s]"), *HostSignature, *Local));
}

void ASRStationVisualObserver::RecordFlickerSample(const UWorld* World)
{
	if (!DerelictGenerator)
	{
		return;
	}
	const TArray<float> Current = DerelictGenerator->GetFlickerLightIntensities();
	const TArray<float> Base = DerelictGenerator->GetFlickerLightBaseIntensities();
	if (Current.Num() == 0 || Current.Num() != Base.Num())
	{
		return;
	}
	const float ServerTime = GetServerClock(World);
	if (FlickerHistory.Num() > 0 && ServerTime - FlickerHistory.Last().Time < LightHistoryIntervalSeconds)
	{
		return;
	}
	FFlickerSample& Sample = FlickerHistory.AddDefaulted_GetRef();
	Sample.Time = ServerTime;
	Sample.Scales.Reserve(Current.Num());
	for (int32 Lamp = 0; Lamp < Current.Num(); ++Lamp)
	{
		Sample.Scales.Add(Base[Lamp] > 0.0f ? Current[Lamp] / Base[Lamp] : 0.0f);
	}
	if (FlickerHistory.Num() > 6000)
	{
		FlickerHistory.RemoveAt(0, 3000);
	}
}

void ASRStationVisualObserver::ApplyClientNetSettings()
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
		UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[StationVisualObserve] client latency %d ms: %s"),
			LagMs, *Reply.TrimStartAndEnd());
	}
	int32 LossPct = 0;
	if (FParse::Value(FCommandLine::Get(), TEXT("SRLoss="), LossPct) && LossPct > 0)
	{
		PC->ConsoleCommand(FString::Printf(TEXT("Net PktLoss=%d"), LossPct));
		UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[StationVisualObserve] client packet loss %d percent"), LossPct);
	}
}

void ASRStationVisualObserver::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	if (bFinished)
	{
		return;
	}
	ApplyClientNetSettings();
	TotalTime += DeltaSeconds;
	if (TotalTime > 100.0f)
	{
		Check(false, TEXT("station light co-op client check completes"), TEXT("timeout after 100 s"));
		Finish();
		return;
	}
	UWorld* World = GetWorld();
	if (!World)
	{
		return;
	}
	if (!HostTest)
	{
		for (TActorIterator<ASRStationVisualTest> It(World); It; ++It)
		{
			HostTest = *It;
			break;
		}
	}
	for (TActorIterator<ASRStationGenerator> It(World); It; ++It)
	{
		if (!It->IsCorporate() && !DerelictGenerator && It->GetBuiltSeed() == ObserverVisualTestSeed)
		{
			DerelictGenerator = *It;
		}
		else if (It->IsCorporate() && !CorporateGenerator && It->GetBuiltSeed() == ObserverVisualTestSeed)
		{
			CorporateGenerator = *It;
		}
	}
	// Record the client flicker lamp brightness against the synced host clock from the moment
	// the replicated station lamps exist, so the host sample window is covered.
	if (DerelictGenerator && DerelictGenerator->GetFlickerLightCount() > 0)
	{
		RecordFlickerSample(World);
	}
	if (!bVisualChecksDone)
	{
		if (!HostTest || HostTest->GetDerelictSignature().IsEmpty() || HostTest->GetCorporateSignature().IsEmpty()
			|| !DerelictGenerator || !CorporateGenerator)
		{
			return;
		}
		// Wait until the client rebuild has filled both stations: the host has corridor kit for both
		// and alien damage only for the corporate one.
		const bool bDerelictReady = DerelictGenerator->GetVisualCorridorMeshCount() > 0 && DerelictGenerator->GetVisualRoomMeshCount() > 0
			&& DerelictGenerator->GetVisualCargoBayMeshCount() > 0 && DerelictGenerator->GetVisualReactorMeshCount() > 0
			&& DerelictGenerator->GetStationPropCount() > 0
			&& DerelictGenerator->GetBloodSplatCount() > 0 && DerelictGenerator->GetGrimeMeshCount() > 0;
		// Corporate stations have no grime pass, so their grime count stays zero on both sides.
		const bool bCorporateReady = CorporateGenerator->GetVisualCorridorMeshCount() > 0 && CorporateGenerator->GetVisualRoomMeshCount() > 0
			&& CorporateGenerator->GetVisualCargoBayMeshCount() > 0 && CorporateGenerator->GetVisualReactorMeshCount() > 0
			&& CorporateGenerator->GetDamageMeshCount() > 0
			&& CorporateGenerator->GetStationPropCount() > 0 && CorporateGenerator->GetBloodSplatCount() > 0;
		if (!bDerelictReady || !bCorporateReady)
		{
			return;
		}
		UE_LOG(LogAetherwakeEmpires, Warning,
			TEXT("[StationVisualObserve] client signatures at %.2f s: derelict [%s], corporate [%s]."),
			TotalTime, *DerelictGenerator->GetVisualSignature(), *CorporateGenerator->GetVisualSignature());
		CheckGenerator(TEXT("derelict"), DerelictGenerator, HostTest->GetDerelictSignature());
		CheckGenerator(TEXT("corporate"), CorporateGenerator, HostTest->GetCorporateSignature());
		bVisualChecksDone = true;
	}
	if (!bLightChecksDone)
	{
		RunLightChecks(World);
		return;
	}
	if (ViewCapture.IsActive())
	{
		ViewCapture.Tick(DeltaSeconds);
		return;
	}
	if (bViewCaptureStarted && !bViewCaptureDone)
	{
		bViewCaptureDone = true;
		Check(ViewCapture.GetShotCount() > 0 && ViewCapture.GetSavedCount() == ViewCapture.GetShotCount(),
			TEXT("client view frames saved"),
			FString::Printf(TEXT("%d of %d views saved: %s"), ViewCapture.GetSavedCount(), ViewCapture.GetShotCount(),
				*FString::Join(ViewCapture.GetSavedFiles(), TEXT(", "))));
		Finish();
	}
}

void ASRStationVisualObserver::RunLightChecks(UWorld* World)
{
	if (!DerelictGenerator || !HostTest || !World)
	{
		return;
	}
	const TArray<FVector>& HostLocations = HostTest->GetDerelictLightLocations();
	const TArray<float>& HostRadii = HostTest->GetDerelictLightRadii();
	const TArray<float>& HostBaseIntensities = HostTest->GetDerelictLightBaseIntensities();
	const TArray<FLinearColor>& HostColors = HostTest->GetDerelictLightColors();
	const TArray<int32>& HostFlickerIndices = HostTest->GetDerelictFlickerIndices();
	const TArray<float>& HostSampleTimes = HostTest->GetFlickerSampleTimes();
	const TArray<float>& HostSampleScales = HostTest->GetFlickerSampleScales();
	if (HostLocations.Num() == 0 || HostSampleTimes.Num() == 0)
	{
		return;
	}
	const int32 HostLightCount = HostLocations.Num();
	const int32 HostFlickerCount = HostFlickerIndices.Num();
	if (DerelictGenerator->GetLightCount() != HostLightCount
		|| HostSampleScales.Num() != HostSampleTimes.Num() * HostFlickerCount)
	{
		return;
	}
	// On a lossy link the replicated host sample array arrives in pieces. Wait for the full
	// window with real times in it before the checks, or the window and lamp checks run on a
	// partial sample set (a resized array can still hold a zero at its end for a moment).
	if (HostSampleTimes.Num() < ASRStationVisualTest::LightSampleCount || HostSampleTimes[0] <= 0.0f
		|| HostSampleTimes.Last() <= 0.0f)
	{
		return;
	}

	// Save one frame of the rendered client station once the lamps are rebuilt.
	const FString ShotPath = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / LightShotFileName);
	if (!bShotRequested)
	{
		bShotRequested = true;
		ShotRequestTime = TotalTime;
		if (GEngine && GEngine->GameViewport)
		{
			IFileManager::Get().Delete(*ShotPath, false, true, true);
			FScreenshotRequest::RequestScreenshot(ShotPath, false, false);
			UE_LOG(LogAetherwakeEmpires, Warning,
				TEXT("[StationVisualObserve] client station light frame requested at %.2f s to %s."), TotalTime, *ShotPath);
		}
	}
	const bool bShotFile = IFileManager::Get().FileSize(*ShotPath) > 0;
	const bool bShotPending = !bShotFile && TotalTime - ShotRequestTime < LightShotWaitSeconds;

	// The client flicker lamps run on the synced server clock (the station generator reads the
	// game state server time on a client), so at the same server time the client lamps follow the
	// host flicker pattern. The client sample history is stamped with the same server clock too,
	// so the host sample window applies to it directly. The client local clock offset is kept for
	// the diagnostic: lamp values read on the client local clock are shifted by it.
	const float ClockOffset = GetServerClock(World) - World->GetTimeSeconds();
	const float HostFirstTime = HostSampleTimes[0];
	const float HostLastTime = HostSampleTimes.Last();
	const float WindowStart = HostFirstTime;
	const float WindowEnd = HostLastTime;
	// The client samples are stamped with the synced server clock estimate, which the game state
	// smooths from replicated time updates. On a slow lossy link (300 ms, 45 percent loss) the
	// estimate can still be moving when the host sample window arrives, and a step in the clock
	// leaves the window with no client samples. Wait until the offset has held steady, the history
	// covers the window and client samples sit inside the window before the range check reads it.
	if (!bClockOffsetSeen || FMath::Abs(ClockOffset - ClockOffsetReference) > LightClockStableBandSeconds)
	{
		bClockOffsetSeen = true;
		ClockOffsetReference = ClockOffset;
		ClockStableTime = 0.0f;
	}
	else
	{
		ClockStableTime += World->GetDeltaSeconds();
	}
	const bool bClockStable = ClockStableTime >= LightClockStableSeconds;
	int32 ReadyWindowSamples = 0;
	for (const FFlickerSample& Sample : FlickerHistory)
	{
		if (Sample.Time >= WindowStart - 0.05f && Sample.Time <= WindowEnd + 0.05f)
		{
			++ReadyWindowSamples;
		}
	}
	const bool bHistoryReady = bClockStable && FlickerHistory.Num() > 0
		&& FlickerHistory.Last().Time >= WindowEnd + LightWindowGuardSeconds
		&& ReadyWindowSamples >= LightRangeMinSamples;
	if (!bHistoryReady || bShotPending)
	{
		if (!bWaitingLogged)
		{
			bWaitingLogged = true;
			UE_LOG(LogAetherwakeEmpires, Warning,
				TEXT("[StationVisualObserve] client light check waiting at %.2f s: lights %d/%d, history %d samples to %.2f s, window %.2f..%.2f s (%d samples in window), local clock offset %.2f s stable %.2f s, frame=%s."),
				TotalTime, DerelictGenerator->GetLightCount(), HostLightCount, FlickerHistory.Num(),
				FlickerHistory.Num() > 0 ? FlickerHistory.Last().Time : -1.0f, WindowStart, WindowEnd,
				ReadyWindowSamples, ClockOffset, ClockStableTime, bShotFile ? TEXT("yes") : TEXT("no"));
		}
		return;
	}

	// ---- Replicated lamps on the client: count, places, radius, colour, brightness, visibility ----
	TArray<UPointLightComponent*> ClientLightComponents;
	DerelictGenerator->GetComponents<UPointLightComponent>(ClientLightComponents);
	ClientLightComponents.RemoveAll([](const UPointLightComponent* Light) { return Light == nullptr || !Light->IsRegistered(); });
	const int32 ClientLightCount = ClientLightComponents.Num();
	int32 VisibleLights = 0;
	int32 MovableLights = 0;
	for (const UPointLightComponent* Light : ClientLightComponents)
	{
		VisibleLights += Light->IsVisible() ? 1 : 0;
		MovableLights += Light->Mobility == EComponentMobility::Movable ? 1 : 0;
	}
	Check(ClientLightCount == HostLightCount && HostLightCount > 0,
		TEXT("client derelict station rebuilds the host light count"),
		FString::Printf(TEXT("client %d lights, host %d"), ClientLightCount, HostLightCount));

	TSet<int32> FlickerLampSet;
	for (int32 Index : HostFlickerIndices)
	{
		FlickerLampSet.Add(Index);
	}
	TSet<int32> MatchedClient;
	float WorstDistance = 0.0f;
	int32 WorstLamp = -1;
	int32 MissingLamps = 0;
	int32 RadiusMismatches = 0;
	int32 ColorMismatches = 0;
	int32 BrightnessMismatches = 0;
	float WorstRadiusDiff = 0.0f;
	float WorstColorDiff = 0.0f;
	for (int32 Lamp = 0; Lamp < HostLightCount; ++Lamp)
	{
		int32 BestIndex = INDEX_NONE;
		float BestDistance = TNumericLimits<float>::Max();
		for (int32 ClientIndex = 0; ClientIndex < ClientLightComponents.Num(); ++ClientIndex)
		{
			const float Distance = static_cast<float>(FVector::Dist(ClientLightComponents[ClientIndex]->GetComponentLocation(), HostLocations[Lamp]));
			if (Distance < BestDistance)
			{
				BestDistance = Distance;
				BestIndex = ClientIndex;
			}
		}
		if (BestIndex == INDEX_NONE || BestDistance > LightPositionToleranceCm)
		{
			++MissingLamps;
			if (BestDistance > WorstDistance)
			{
				WorstDistance = BestDistance;
				WorstLamp = Lamp;
			}
			continue;
		}
		MatchedClient.Add(BestIndex);
		if (BestDistance > WorstDistance)
		{
			WorstDistance = BestDistance;
			WorstLamp = Lamp;
		}
		const UPointLightComponent* Light = ClientLightComponents[BestIndex];
		if (HostRadii.IsValidIndex(Lamp))
		{
			const float RadiusDiff = FMath::Abs(Light->AttenuationRadius - HostRadii[Lamp]);
			WorstRadiusDiff = FMath::Max(WorstRadiusDiff, RadiusDiff);
			if (RadiusDiff > LightRadiusToleranceCm)
			{
				++RadiusMismatches;
			}
		}
		if (HostColors.IsValidIndex(Lamp))
		{
			const FLinearColor& HostColor = HostColors[Lamp];
			const FLinearColor ClientColor = Light->GetLightColor();
			const float ColorDiff = FMath::Max3(FMath::Abs(ClientColor.R - HostColor.R),
				FMath::Abs(ClientColor.G - HostColor.G), FMath::Abs(ClientColor.B - HostColor.B));
			WorstColorDiff = FMath::Max(WorstColorDiff, ColorDiff);
			if (ColorDiff > LightColorTolerance)
			{
				++ColorMismatches;
			}
		}
		if (HostBaseIntensities.IsValidIndex(Lamp))
		{
			const float Base = HostBaseIntensities[Lamp];
			const float Intensity = Light->Intensity;
			const bool bIntensityOk = FlickerLampSet.Contains(Lamp)
				? (Intensity >= Base * ObserverLightMinScale && Intensity <= Base * ObserverLightMaxScale)
				: (FMath::Abs(Intensity - Base) <= LightSteadyIntensityTolerance);
			if (!bIntensityOk)
			{
				++BrightnessMismatches;
			}
		}
	}
	const int32 ExtraClientLights = ClientLightCount - MatchedClient.Num();
	Check(MissingLamps == 0 && ExtraClientLights == 0 && WorstDistance <= LightPositionToleranceCm,
		TEXT("client replicated lights sit at the host lamp positions"),
		FString::Printf(TEXT("client %d lights, host %d, matched %d, missing %d, extra %d, worst lamp %d at %.2f cm"),
			ClientLightCount, HostLightCount, MatchedClient.Num(), MissingLamps, ExtraClientLights, WorstLamp + 1, WorstDistance));
	Check(MissingLamps == 0 && RadiusMismatches == 0 && ColorMismatches == 0 && BrightnessMismatches == 0,
		TEXT("client replicated lights keep the host radius, colour and brightness"),
		FString::Printf(TEXT("missing %d, radius mismatches %d (worst %.2f cm), colour mismatches %d (worst %.3f), brightness mismatches %d"),
			MissingLamps, RadiusMismatches, WorstRadiusDiff, ColorMismatches, WorstColorDiff, BrightnessMismatches));
	Check(VisibleLights == ClientLightCount && MovableLights == ClientLightCount && ClientLightCount > 0,
		TEXT("client replicated lights are visible for rendering"),
		FString::Printf(TEXT("%d lights, registered %d, visible %d, movable %d"),
			ClientLightCount, ClientLightCount, VisibleLights, MovableLights));
	const bool bRenderWindow = FApp::CanEverRender() && GEngine && GEngine->GameViewport != nullptr;
	Check(bRenderWindow, TEXT("client runs a windowed view with the station rendered"),
		FString::Printf(TEXT("canRender=%d viewport=%d featureLevel=%d"),
			FApp::CanEverRender() ? 1 : 0, (GEngine && GEngine->GameViewport) ? 1 : 0,
			static_cast<int32>(World->GetFeatureLevel())));
	const long long ShotBytes = bShotFile ? static_cast<long long>(IFileManager::Get().FileSize(*ShotPath)) : 0;
	Check(bShotFile && !FScreenshotRequest::IsScreenshotRequested(),
		TEXT("client station light frame saved"),
		FString::Printf(TEXT("%s (%lld bytes)"), *ShotPath, ShotBytes));

	// ---- Flicker lamps: count, indices and brightness change over time ----
	const TArray<int32> ClientFlickerIndices = DerelictGenerator->GetFlickerLightIndices();
	Check(ClientFlickerIndices.Num() == HostFlickerCount
			&& ClientFlickerIndices.Num() == ASRStationVisualTest::ExpectedFlickerLampCount
			&& ClientFlickerIndices == HostFlickerIndices,
		TEXT("client derelict station rebuilds the 7 host flicker lamps"),
		FString::Printf(TEXT("client %d flicker lamps, host %d, indices match %d"),
			ClientFlickerIndices.Num(), HostFlickerCount, ClientFlickerIndices == HostFlickerIndices ? 1 : 0));

	TArray<float> ClientMin;
	TArray<float> ClientMax;
	ClientMin.Init(TNumericLimits<float>::Max(), HostFlickerCount);
	ClientMax.Init(-TNumericLimits<float>::Max(), HostFlickerCount);
	int32 WindowSamples = 0;
	for (const FFlickerSample& Sample : FlickerHistory)
	{
		if (Sample.Time < WindowStart - 0.05f || Sample.Time > WindowEnd + 0.05f)
		{
			continue;
		}
		++WindowSamples;
		for (int32 Lamp = 0; Lamp < HostFlickerCount && Lamp < Sample.Scales.Num(); ++Lamp)
		{
			ClientMin[Lamp] = FMath::Min(ClientMin[Lamp], Sample.Scales[Lamp]);
			ClientMax[Lamp] = FMath::Max(ClientMax[Lamp], Sample.Scales[Lamp]);
		}
	}
	bool bClientFlickerOk = HostFlickerCount == ASRStationVisualTest::ExpectedFlickerLampCount && WindowSamples >= LightRangeMinSamples;
	FString ClientFlickerDetail;
	for (int32 Lamp = 0; Lamp < HostFlickerCount; ++Lamp)
	{
		const float Range = ClientMax[Lamp] - ClientMin[Lamp];
		bClientFlickerOk = bClientFlickerOk && Range >= ObserverLightMinFlickerRange
			&& ClientMin[Lamp] >= ObserverLightMinScale && ClientMax[Lamp] <= ObserverLightMaxScale;
		ClientFlickerDetail += FString::Printf(TEXT("%slamp%d=%.2f..%.2f(range %.2f)"), Lamp ? TEXT(" ") : TEXT(""),
			Lamp + 1, ClientMin[Lamp], ClientMax[Lamp], Range);
	}
	Check(bClientFlickerOk, TEXT("client 7 flicker lamps change brightness over time"),
		FString::Printf(TEXT("%d client samples in window %.2f..%.2f s (host %d samples %.2f..%.2f, offset %.2f): %s"),
			WindowSamples, WindowStart, WindowEnd, HostSampleTimes.Num(), HostFirstTime, HostLastTime, ClockOffset, *ClientFlickerDetail));

	// ---- Flicker match: client lamp brightness against the host samples at the same server time ----
	auto FindNearest = [this](float TargetTime, float& OutDelta) -> const FFlickerSample*
	{
		const FFlickerSample* Best = nullptr;
		float BestDelta = TNumericLimits<float>::Max();
		for (const FFlickerSample& Sample : FlickerHistory)
		{
			const float Delta = FMath::Abs(Sample.Time - TargetTime);
			if (Delta < BestDelta)
			{
				BestDelta = Delta;
				Best = &Sample;
			}
		}
		OutDelta = BestDelta;
		return Best;
	};
	const int32 HostSampleCount = HostSampleTimes.Num();
	int32 MatchedSamples = 0;
	float SumAbsTimeDelta = 0.0f;
	float MaxDiff = 0.0f;
	float SumDiff = 0.0f;
	float WorstHostScale = 0.0f;
	float WorstClientScale = 0.0f;
	float WorstSampleTime = 0.0f;
	int32 WorstFlickerLamp = -1;
	int32 ComparedValues = 0;
	for (int32 SampleIndex = 0; SampleIndex < HostSampleCount; ++SampleIndex)
	{
		const float HostTime = HostSampleTimes[SampleIndex];
		float Delta = 0.0f;
		if (const FFlickerSample* ClientSample = FindNearest(HostTime, Delta))
		{
			if (Delta <= LightSampleMatchWindowSeconds)
			{
				++MatchedSamples;
				SumAbsTimeDelta += Delta;
				for (int32 Lamp = 0; Lamp < HostFlickerCount; ++Lamp)
				{
					const int32 FlatIndex = SampleIndex * HostFlickerCount + Lamp;
					if (!HostSampleScales.IsValidIndex(FlatIndex) || !ClientSample->Scales.IsValidIndex(Lamp))
					{
						continue;
					}
					const float Diff = FMath::Abs(ClientSample->Scales[Lamp] - HostSampleScales[FlatIndex]);
					++ComparedValues;
					SumDiff += Diff;
					if (Diff > MaxDiff)
					{
						MaxDiff = Diff;
						WorstFlickerLamp = Lamp;
						WorstHostScale = HostSampleScales[FlatIndex];
						WorstClientScale = ClientSample->Scales[Lamp];
						WorstSampleTime = HostTime;
					}
				}
			}
		}
	}
	const float MeanDiff = ComparedValues > 0 ? SumDiff / ComparedValues : 1.0f;
	const bool bMatchOk = HostFlickerCount == ASRStationVisualTest::ExpectedFlickerLampCount
		&& MatchedSamples >= FMath::CeilToInt(HostSampleCount * 0.9f) && MaxDiff <= LightMatchTolerance;
	Check(bMatchOk, TEXT("client 7 flicker lamps match the host at the same server time"),
		FString::Printf(TEXT("matched %d/%d host samples within %.2f s (mean |dt| %.3f s), max brightness diff %.3f (lamp %d at server %.2f s: host %.3f, client %.3f), mean diff %.3f; client local clock offset %.2f s"),
			MatchedSamples, HostSampleCount, LightSampleMatchWindowSeconds,
			MatchedSamples > 0 ? SumAbsTimeDelta / MatchedSamples : 0.0f,
			MaxDiff, WorstFlickerLamp + 1, WorstSampleTime, WorstHostScale, WorstClientScale, MeanDiff, ClockOffset));

	bLightChecksDone = true;
	// Same-spot view frames: the windowed client places a camera at each host station view and
	// saves one PNG per view before it writes the report.
	if (bRenderWindow && DerelictGenerator && World->GetFirstPlayerController())
	{
		bViewCaptureStarted = ViewCapture.Start(World, World->GetFirstPlayerController(), DerelictGenerator->GetActorTransform(), TEXT("StationViewClient_"));
	}
	UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[StationVisualObserve] client view capture %s at %.2f s."),
		bViewCaptureStarted ? TEXT("started") : TEXT("skipped (no renderer or viewport)"), TotalTime);
	if (!bViewCaptureStarted)
	{
		Finish();
	}
}

void ASRStationVisualObserver::Check(bool bCondition, const FString& Step, const FString& Detail)
{
	++Checks;
	const FString Line = FString::Printf(TEXT("%s  %-66s %s"), bCondition ? TEXT("PASS") : TEXT("FAIL"), *Step, *Detail);
	Results.Add(Line);
	if (bCondition)
	{
		UE_LOG(LogAetherwakeEmpires, Log, TEXT("[StationVisualObserve] %s"), *Line);
	}
	else
	{
		++Failures;
		UE_LOG(LogAetherwakeEmpires, Error, TEXT("[StationVisualObserve] %s"), *Line);
	}
}

void ASRStationVisualObserver::Finish()
{
	if (bFinished)
	{
		return;
	}
	bFinished = true;
	const FString Summary = FString::Printf(TEXT("RESULT: %s (%d checks, %d failed)"),
		Failures == 0 ? TEXT("PASS") : TEXT("FAIL"), Checks, Failures);
	Results.Add(Summary);
	UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[StationVisualObserve] %s"), *Summary);

	TArray<FString> Lines;
	Lines.Add(SRBuildMarker());
	Lines.Append(Results);
	const FString Path = FPaths::ProjectSavedDir() / TEXT("StationVisualSyncClientReport.txt");
	FFileHelper::SaveStringToFile(FString::Join(Lines, TEXT("\n")) + TEXT("\n"), *Path);
	UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[StationVisualObserve] report written to %s"), *Path);
	FPlatformMisc::RequestExit(false);
}
