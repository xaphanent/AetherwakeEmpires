#pragma once

#include "CoreMinimal.h"
#include "GameFramework/PlayerController.h"
#include "HAL/FileManager.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Modules/ModuleManager.h"

/**
 * True only in a two-player network test process: the server or the client of the cover test or
 * the projectile test. Test-only properties join the replication list only when this is true, so
 * a normal game never replicates them.
 */
inline bool SRIsNetTestSession()
{
	return FParse::Param(FCommandLine::Get(), TEXT("SRNetCoverTest"))
		|| FParse::Param(FCommandLine::Get(), TEXT("SRNetObserver"))
		|| FParse::Param(FCommandLine::Get(), TEXT("SRNetProjectileTest"))
		|| FParse::Param(FCommandLine::Get(), TEXT("SRNetProjectileObserver"))
		|| FParse::Param(FCommandLine::Get(), TEXT("SRNetActiveReloadTest"))
		|| FParse::Param(FCommandLine::Get(), TEXT("SRNetActiveReloadObserver"))
		|| FParse::Param(FCommandLine::Get(), TEXT("SRNetWeaponTest"))
		|| FParse::Param(FCommandLine::Get(), TEXT("SRNetWeaponObserver"))
		|| FParse::Param(FCommandLine::Get(), TEXT("SRNetBenchTest"))
		|| FParse::Param(FCommandLine::Get(), TEXT("SRNetBenchObserver"))
		|| FParse::Param(FCommandLine::Get(), TEXT("SRStationCrateTest"))
		|| FParse::Param(FCommandLine::Get(), TEXT("SRStationCrateObserver"))
		|| FParse::Param(FCommandLine::Get(), TEXT("SRStationAirlockTest"))
		|| FParse::Param(FCommandLine::Get(), TEXT("SRStationAirlockObserver"))
		|| FParse::Param(FCommandLine::Get(), TEXT("SRStationDoorWalkTest"))
		|| FParse::Param(FCommandLine::Get(), TEXT("SRStationDoorWalkObserver"))
		|| FParse::Param(FCommandLine::Get(), TEXT("SRStationVisualTest"))
		|| FParse::Param(FCommandLine::Get(), TEXT("SRStationVisualObserver"))
		|| FParse::Param(FCommandLine::Get(), TEXT("SRStationCoverNetTest"))
		|| FParse::Param(FCommandLine::Get(), TEXT("SRStationCoverNetObserver"))
		|| FParse::Param(FCommandLine::Get(), TEXT("SRNetSectorFlowTest"))
		|| FParse::Param(FCommandLine::Get(), TEXT("SRNetSectorFlowObserver"));
}

class AActor;

/** Apply optional -SRLag/-SRLoss style link simulation to a player controller's net driver. */
inline void SRApplySimulatedLink(APlayerController* PC, const TCHAR* LossArg, const TCHAR* LagArg, const TCHAR* Label,
	const TFunction<void(const FString&, const FString&)>& LogStep)
{
	if (!PC)
	{
		return;
	}
	int32 LossPercent = 0;
	if (FParse::Value(FCommandLine::Get(), LossArg, LossPercent) && LossPercent > 0)
	{
		PC->ConsoleCommand(FString::Printf(TEXT("Net PktLoss=%d"), LossPercent));
		LogStep(Label, FString::Printf(TEXT("packet loss %d percent"), LossPercent));
	}
	int32 LagMs = 0;
	if (FParse::Value(FCommandLine::Get(), LagArg, LagMs) && LagMs > 0)
	{
		PC->ConsoleCommand(FString::Printf(TEXT("Net PktLag=%d"), LagMs));
		PC->ConsoleCommand(FString::Printf(TEXT("Net PktLagVariance=%d"), FMath::Max(1, LagMs / 4)));
		LogStep(Label, FString::Printf(TEXT("latency %d ms"), LagMs));
	}
}

/** Test-only target hit hook: records the hit on the replicated test-state actor. */
void SRTestRecordTargetHit(AActor* Target, float NewHealth);

/** Optional per-hit projectile log for the network tests: -SRShotLog. */
inline bool SRIsShotLogEnabled()
{
	static const bool bShotLog = FParse::Param(FCommandLine::Get(), TEXT("SRShotLog"));
	return bShotLog;
}

/**
 * First report line: the loaded game module's build time, the newest source file time,
 * and the time this report was made. Compare these with the last build to tell whether a
 * run used the current binary and source.
 */
inline FString SRBuildMarker()
{
#if WITH_EDITOR
	const FString ModulePath = FPaths::ConvertRelativePathToFull(
		FModuleManager::Get().GetModuleFilename(FName(TEXT("AetherwakeEmpires"))));
	const FDateTime Built = IFileManager::Get().GetTimeStamp(*ModulePath);
	const FString BuiltText = Built.GetTicks() > 0
		? Built.ToString(TEXT("%Y.%m.%d-%H.%M.%S")) : TEXT("unknown-time");

	const FString SourceDir = FPaths::ConvertRelativePathToFull(FPaths::ProjectDir() / TEXT("Source/AetherwakeEmpires"));
	TArray<FString> SourceFiles;
	IFileManager::Get().FindFilesRecursive(SourceFiles, *SourceDir, TEXT("*.cpp"), true, false);
	TArray<FString> HeaderFiles;
	IFileManager::Get().FindFilesRecursive(HeaderFiles, *SourceDir, TEXT("*.h"), true, false);
	SourceFiles.Append(HeaderFiles);
	FDateTime NewestSource(0);
	for (const FString& SourceFile : SourceFiles)
	{
		const FDateTime Stamp = IFileManager::Get().GetTimeStamp(*SourceFile);
		if (Stamp > NewestSource)
		{
			NewestSource = Stamp;
		}
	}
	const FString SourceText = NewestSource.GetTicks() > 0
		? NewestSource.ToString(TEXT("%Y.%m.%d-%H.%M.%S")) : TEXT("unknown-time");

	const FDateTime Now = FDateTime::UtcNow();
	return FString::Printf(TEXT("BUILD: %s built %s UTC, source %s UTC, report at %s UTC"),
		*FPaths::GetCleanFilename(ModulePath), *BuiltText, *SourceText, *Now.ToString(TEXT("%Y.%m.%d-%H.%M.%S")));
#else
	const FDateTime Now = FDateTime::UtcNow();
	return FString::Printf(TEXT("BUILD: game build, report at %s UTC"),
		*Now.ToString(TEXT("%Y.%m.%d-%H.%M.%S")));
#endif
}
