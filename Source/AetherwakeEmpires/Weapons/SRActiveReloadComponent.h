#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "SRTypes.h"
#include "SRActiveReloadComponent.generated.h"

/**
 * The active reload timing game.
 * Reload starts -> a short perfect window opens -> press reload inside it for a faster
 * reload and a damage bonus. Press too early or too late and the reload gets slower.
 */
UCLASS(ClassGroup = (AetherwakeEmpires), meta = (BlueprintSpawnableComponent))
class AETHERWAKEEMPIRES_API USRActiveReloadComponent : public UActorComponent
{
	GENERATED_BODY()

public:
	USRActiveReloadComponent();

	void BeginReload(float InReloadDuration);
	void CancelReload();

	/** Called when the player presses reload again. */
	ESRActiveReloadResult SubmitReloadInput();

	ESRActiveReloadPhase GetPhase() const { return Phase; }
	float GetReloadDuration() const { return ReloadDuration; }
	float GetWindowOpenTime() const { return WindowOpenTime; }
	float GetWindowCloseTime() const { return WindowCloseTime; }

	/** Seconds since this copy started the reload. */
	float GetReloadElapsed() const;

	/** Client: align the local bar and phase with the server's ruling and remaining time. */
	void ApplyServerOutcome(bool bPerfectTiming, float TotalDuration, float RemainingDuration);

	/** 0..1 progress through the whole reload. */
	float GetProgress() const;

	/** 0..1 progress from window open to close, or -1 when no window is active. */
	float GetWindowProgress() const;

protected:
	void OpenWindow();
	void CloseWindow();

	ESRActiveReloadPhase Phase = ESRActiveReloadPhase::Idle;
	float ReloadDuration = 0.0f;
	float StartTime = 0.0f;
	float WindowOpenTime = 0.0f;
	float WindowCloseTime = 0.0f;
	bool bInputConsumed = false;

	FTimerHandle WindowOpenTimer;
	FTimerHandle WindowCloseTimer;
};
