#pragma once

#include "CoreMinimal.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "AetherwakeEmpires.h"

/**
 * Per-bolt diagnostics for the net tests, turned on with -SRShotLog. It changes no behaviour.
 * Only the bolt's arm line and hit line are logged; the harness report carries the spawn,
 * impact and damage trail, so the weapon and character classes do not log shots at all.
 */
inline bool SRShotLogEnabled()
{
	static const bool bEnabled = FParse::Param(FCommandLine::Get(), TEXT("SRShotLog"));
	return bEnabled;
}

inline void SRShotLog(const FString& Text)
{
	if (SRShotLogEnabled())
	{
		UE_LOG(LogAetherwakeEmpires, Log, TEXT("[ShotLog] %s"), *Text);
	}
}
