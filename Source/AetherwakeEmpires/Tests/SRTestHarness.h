#pragma once

#include "CoreMinimal.h"
#include "InputCoreTypes.h"

class AActor;
class APlayerController;
class ASRWeaponBase;
class UCameraComponent;
class UPointLightComponent;

/**
 * Shared steps for the live capture harnesses (cover stance, cover motion): real key presses
 * that remember the held keys, the weapon box, and the capture frame setup (one small point
 * light near the camera, a fixed exposure on the capture camera and one pending screenshot).
 */
namespace SRTestHarness
{
	/** Presses or releases one key through the real player controller and tracks the held keys. */
	void SetKey(APlayerController* PC, TArray<FKey>& DownKeys, const FKey& Key, bool bDown);

	/** Releases every tracked key. */
	void ReleaseKeys(APlayerController* PC, TArray<FKey>& DownKeys);

	/** World box around the visible static meshes of the weapon; invalid when there are none. */
	FBox WeaponBounds(const ASRWeaponBase* Weapon);

	/** Camera exposure values saved so the capture exposure can be put back. */
	struct FExposure
	{
		bool bSaved = false;
		bool bSavedMinOverride = false;
		bool bSavedMaxOverride = false;
		float SavedMinBrightness = 0.0f;
		float SavedMaxBrightness = 0.0f;
	};

	/** Fixed exposure (minimum and maximum brightness 6.3) on the camera; the first call saves the old values. */
	void ApplyExposure(UCameraComponent* Camera, FExposure& Exposure);

	/** Puts back the exposure values saved by ApplyExposure. */
	void RestoreExposure(UCameraComponent* Camera, FExposure& Exposure);

	/**
	 * Creates the point light on the first call, then moves it UpOffset above the camera and
	 * sets its intensity from the camera-to-focus distance, so the subject stays readable in
	 * the dim test room. The camera position, rotation and FOV are not touched.
	 */
	UPointLightComponent* UpdateCaptureLight(AActor* Owner, TObjectPtr<UPointLightComponent>& Light, const FVector& CamPos,
		const FVector& Focus, float UpOffset);

	/** One pending screenshot request: the engine writes the file a moment after the request. */
	struct FShot
	{
		bool bRequested = false;
		float RequestTime = 0.0f;
		FString File;
		FString Detail;
	};

	/** Asks the engine for one frame in Saved/<FileName> at time Now. */
	void RequestShot(FShot& Shot, float Now, const FString& FileName, const FString& Detail);

	/** True when a request is pending and the engine has cleared it. */
	bool ShotFinished(const FShot& Shot);

	/**
	 * Polls the pending frame. Returns true and clears the request when the engine has
	 * cleared it and the PNG is written, or 2 s have passed since the request, so a slow
	 * write never reads as a missing frame. bOutSaved tells whether the file exists.
	 */
	bool PollShot(FShot& Shot, float Now, bool& bOutSaved);
}
