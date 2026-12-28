#include "Weapons/SRActiveReloadComponent.h"

#include "Engine/World.h"
#include "SRTunables.h"
#include "TimerManager.h"

USRActiveReloadComponent::USRActiveReloadComponent()
{
	PrimaryComponentTick.bCanEverTick = false;
}

void USRActiveReloadComponent::BeginReload(float InReloadDuration)
{
	UWorld* World = GetWorld();
	if (!World)
	{
		return;
	}

	const USRTunables& Settings = USRTunables::Get();

	ReloadDuration = FMath::Max(0.15f, InReloadDuration);
	StartTime = World->GetTimeSeconds();
	Phase = ESRActiveReloadPhase::Reloading;
	bInputConsumed = false;

	const float OpenDelay = ReloadDuration * FMath::Clamp(Settings.ActiveReloadWindowOpen, 0.05f, 0.95f);
	const float WindowWidth = FMath::Max(0.03f, Settings.ActiveReloadWindowWidth);

	WindowOpenTime = StartTime + OpenDelay;
	WindowCloseTime = WindowOpenTime + WindowWidth;

	World->GetTimerManager().ClearTimer(WindowOpenTimer);
	World->GetTimerManager().ClearTimer(WindowCloseTimer);
	World->GetTimerManager().SetTimer(WindowOpenTimer, this, &USRActiveReloadComponent::OpenWindow, OpenDelay, false);
}

void USRActiveReloadComponent::OpenWindow()
{
	UWorld* World = GetWorld();
	if (!World || Phase != ESRActiveReloadPhase::Reloading)
	{
		return;
	}

	Phase = ESRActiveReloadPhase::WindowOpen;
	const float Remaining = FMath::Max(0.01f, WindowCloseTime - World->GetTimeSeconds());
	World->GetTimerManager().SetTimer(WindowCloseTimer, this, &USRActiveReloadComponent::CloseWindow, Remaining, false);
}

void USRActiveReloadComponent::CloseWindow()
{
	if (Phase == ESRActiveReloadPhase::WindowOpen)
	{
		Phase = ESRActiveReloadPhase::Reloading;
	}
}

void USRActiveReloadComponent::CancelReload()
{
	if (UWorld* World = GetWorld())
	{
		World->GetTimerManager().ClearTimer(WindowOpenTimer);
		World->GetTimerManager().ClearTimer(WindowCloseTimer);
	}
	Phase = ESRActiveReloadPhase::Idle;
}

ESRActiveReloadResult USRActiveReloadComponent::SubmitReloadInput()
{
	if (bInputConsumed || Phase == ESRActiveReloadPhase::Finished)
	{
		return ESRActiveReloadResult::None;
	}
	if (Phase == ESRActiveReloadPhase::WindowOpen)
	{
		bInputConsumed = true;
		Phase = ESRActiveReloadPhase::Finished;
		if (UWorld* World = GetWorld())
		{
			World->GetTimerManager().ClearTimer(WindowCloseTimer);
		}
		return ESRActiveReloadResult::Perfect;
	}

	if (Phase == ESRActiveReloadPhase::Reloading)
	{
		bInputConsumed = true;
		return ESRActiveReloadResult::Miss;
	}

	return ESRActiveReloadResult::None;
}

float USRActiveReloadComponent::GetReloadElapsed() const
{
	const UWorld* World = GetWorld();
	if (!World || Phase == ESRActiveReloadPhase::Idle)
	{
		return 0.0f;
	}
	return FMath::Max(0.0f, World->GetTimeSeconds() - StartTime);
}

void USRActiveReloadComponent::ApplyServerOutcome(bool bPerfectTiming, float TotalDuration, float RemainingDuration)
{
	ReloadDuration = FMath::Max(0.15f, TotalDuration);
	if (UWorld* World = GetWorld())
	{
		// Backdate the local bar by the time the server already spent. Its remaining time
		// then lines up with the replicated reload end, so latency does not shorten it.
		const float Remaining = FMath::Clamp(RemainingDuration, 0.0f, ReloadDuration);
		const float ServerElapsed = ReloadDuration - Remaining;
		StartTime = World->GetTimeSeconds() - ServerElapsed;
		World->GetTimerManager().ClearTimer(WindowOpenTimer);
		World->GetTimerManager().ClearTimer(WindowCloseTimer);
	}
	bInputConsumed = true;
	Phase = bPerfectTiming ? ESRActiveReloadPhase::Finished : ESRActiveReloadPhase::Reloading;
}

float USRActiveReloadComponent::GetProgress() const
{
	const UWorld* World = GetWorld();
	if (!World || ReloadDuration <= 0.0f || Phase == ESRActiveReloadPhase::Idle)
	{
		return 0.0f;
	}
	return FMath::Clamp((World->GetTimeSeconds() - StartTime) / ReloadDuration, 0.0f, 1.0f);
}

float USRActiveReloadComponent::GetWindowProgress() const
{
	const UWorld* World = GetWorld();
	if (!World || Phase != ESRActiveReloadPhase::WindowOpen)
	{
		return -1.0f;
	}

	const float Span = FMath::Max(0.001f, WindowCloseTime - WindowOpenTime);
	return FMath::Clamp((World->GetTimeSeconds() - WindowOpenTime) / Span, 0.0f, 1.0f);
}
