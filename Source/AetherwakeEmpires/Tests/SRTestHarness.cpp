#include "Tests/SRTestHarness.h"

#include "Tests/SRTestInput.h"

#include "Camera/CameraComponent.h"
#include "Components/PointLightComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/GameViewportClient.h"
#include "GameFramework/PlayerController.h"
#include "HAL/FileManager.h"
#include "Misc/Paths.h"
#include "UnrealClient.h"
#include "Weapons/SRWeaponBase.h"

namespace
{
	constexpr float CaptureExposureBrightness = 6.3f;
	constexpr float CaptureLightPerCm2 = 0.012f;
}

void SRTestHarness::SetKey(APlayerController* PC, TArray<FKey>& DownKeys, const FKey& Key, bool bDown)
{
	if (!Key.IsValid() || bDown == DownKeys.Contains(Key) || !PC)
	{
		return;
	}
	SRTestInput::SendKey(PC, Key, bDown);
	if (bDown)
	{
		DownKeys.Add(Key);
	}
	else
	{
		DownKeys.Remove(Key);
	}
}

void SRTestHarness::ReleaseKeys(APlayerController* PC, TArray<FKey>& DownKeys)
{
	if (PC)
	{
		for (const FKey& Key : DownKeys)
		{
			SRTestInput::SendKey(PC, Key, false);
		}
	}
	DownKeys.Reset();
}

FBox SRTestHarness::WeaponBounds(const ASRWeaponBase* Weapon)
{
	FBox Bounds(ForceInit);
	if (!Weapon)
	{
		return Bounds;
	}
	TArray<UStaticMeshComponent*> Meshes;
	Weapon->GetComponents(Meshes);
	for (const UStaticMeshComponent* Mesh : Meshes)
	{
		if (Mesh && Mesh->IsVisible() && Mesh->GetStaticMesh())
		{
			Bounds += Mesh->Bounds.GetBox();
		}
	}
	return Bounds;
}

void SRTestHarness::ApplyExposure(UCameraComponent* Camera, FExposure& Exposure)
{
	if (!Camera)
	{
		return;
	}
	FPostProcessSettings& PostProcess = Camera->PostProcessSettings;
	if (!Exposure.bSaved)
	{
		Exposure.bSaved = true;
		Exposure.bSavedMinOverride = PostProcess.bOverride_AutoExposureMinBrightness;
		Exposure.bSavedMaxOverride = PostProcess.bOverride_AutoExposureMaxBrightness;
		Exposure.SavedMinBrightness = PostProcess.AutoExposureMinBrightness;
		Exposure.SavedMaxBrightness = PostProcess.AutoExposureMaxBrightness;
	}
	PostProcess.bOverride_AutoExposureMinBrightness = true;
	PostProcess.bOverride_AutoExposureMaxBrightness = true;
	PostProcess.AutoExposureMinBrightness = CaptureExposureBrightness;
	PostProcess.AutoExposureMaxBrightness = CaptureExposureBrightness;
	Camera->PostProcessBlendWeight = 1.0f;
}

void SRTestHarness::RestoreExposure(UCameraComponent* Camera, FExposure& Exposure)
{
	if (!Camera || !Exposure.bSaved)
	{
		return;
	}
	FPostProcessSettings& PostProcess = Camera->PostProcessSettings;
	PostProcess.bOverride_AutoExposureMinBrightness = Exposure.bSavedMinOverride;
	PostProcess.bOverride_AutoExposureMaxBrightness = Exposure.bSavedMaxOverride;
	PostProcess.AutoExposureMinBrightness = Exposure.SavedMinBrightness;
	PostProcess.AutoExposureMaxBrightness = Exposure.SavedMaxBrightness;
	Exposure.bSaved = false;
}

UPointLightComponent* SRTestHarness::UpdateCaptureLight(AActor* Owner, TObjectPtr<UPointLightComponent>& Light, const FVector& CamPos,
	const FVector& Focus, float UpOffset)
{
	if (!Owner)
	{
		return nullptr;
	}
	if (!Light)
	{
		Light = NewObject<UPointLightComponent>(Owner, TEXT("HarnessCaptureLight"));
		Light->SetMobility(EComponentMobility::Movable);
		Light->SetIntensityUnits(ELightUnits::Candelas);
		Light->SetAttenuationRadius(1800.0f);
		Light->SetSourceRadius(12.0f);
		Light->SetCastShadows(false);
		Light->RegisterComponent();
	}
	const float Dist = static_cast<float>(FVector::Dist(CamPos, Focus));
	Light->SetWorldLocation(CamPos + FVector(0.0f, 0.0f, UpOffset));
	Light->SetIntensity(CaptureLightPerCm2 * Dist * Dist);
	return Light;
}

void SRTestHarness::RequestShot(FShot& Shot, float Now, const FString& FileName, const FString& Detail)
{
	Shot.bRequested = true;
	Shot.RequestTime = Now;
	Shot.File = FileName;
	Shot.Detail = Detail;
	if (!GEngine || !GEngine->GameViewport)
	{
		return;
	}
	FScreenshotRequest::RequestScreenshot(FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / FileName), false, false);
}

bool SRTestHarness::ShotFinished(const FShot& Shot)
{
	return Shot.bRequested && !FScreenshotRequest::IsScreenshotRequested();
}

bool SRTestHarness::PollShot(FShot& Shot, float Now, bool& bOutSaved)
{
	bOutSaved = false;
	if (!ShotFinished(Shot))
	{
		return false;
	}
	bOutSaved = IFileManager::Get().FileSize(*FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / Shot.File)) > 0;
	if (!bOutSaved && Now - Shot.RequestTime < 2.0f)
	{
		return false;
	}
	Shot.bRequested = false;
	return true;
}
