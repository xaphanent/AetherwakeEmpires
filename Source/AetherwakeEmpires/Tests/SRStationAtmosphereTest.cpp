#include "Tests/SRStationAtmosphereTest.h"

#include "AetherwakeEmpires.h"
#include "Components/CapsuleComponent.h"
#include "Components/PointLightComponent.h"
#include "Components/SpotLightComponent.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Cover/SRCoverActor.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/PlayerController.h"
#include "HAL/PlatformMisc.h"
#include "InputCoreTypes.h"
#include "Kismet/GameplayStatics.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Player/SRMarineCharacter.h"
#include "SRTunables.h"
#include "Station/SRStationGenerator.h"
#include "Station/SRStationLayout.h"
#include "Tests/SRTestInput.h"

ASRStationAtmosphereTest::ASRStationAtmosphereTest()
{
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.TickInterval = 0.0f;
}

void ASRStationAtmosphereTest::BeginPlay()
{
	Super::BeginPlay();

	Marine = Cast<ASRMarineCharacter>(UGameplayStatics::GetPlayerCharacter(this, 0));
	PC = UGameplayStatics::GetPlayerController(this, 0);
	for (TActorIterator<ASRStationGenerator> It(GetWorld()); It; ++It)
	{
		Generator = *It;
		break;
	}
	BatteryLife = USRTunables::Get().FlashlightBatteryLifeSeconds;
}

void ASRStationAtmosphereTest::SendFlashlightKey(bool bDown)
{
	if (PC)
	{
		SRTestInput::SendKey(PC, EKeys::F, bDown);
	}
}

void ASRStationAtmosphereTest::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);

	if (bFinished)
	{
		return;
	}
	const float Now = GetWorld()->GetTimeSeconds();
	if (StartTime < 0.0f)
	{
		StartTime = Now;
		return;
	}

	auto SampleLightSum = [](ASRStationGenerator* Station)
	{
		if (!Station)
		{
			return 0.0f;
		}
		TArray<UPointLightComponent*> StationLights;
		Station->GetComponents<UPointLightComponent>(StationLights);
		float Sum = 0.0f;
		for (const UPointLightComponent* StationLight : StationLights)
		{
			if (StationLight)
			{
				Sum += StationLight->Intensity;
			}
		}
		return Sum;
	};
	if (Generator && Generator->GetFlickerLightCount() > 0)
	{
		const float Sum = SampleLightSum(Generator);
		DerelictLightSumMin = FMath::Min(DerelictLightSumMin, Sum);
		DerelictLightSumMax = FMath::Max(DerelictLightSumMax, Sum);
	}
	if (CorporateGenerator)
	{
		const float Sum = SampleLightSum(CorporateGenerator);
		CorporateLightSumMin = FMath::Min(CorporateLightSumMin, Sum);
		CorporateLightSumMax = FMath::Max(CorporateLightSumMax, Sum);
	}

	if (Phase == 0)
	{
		if (Now - StartTime < 0.5f)
		{
			return;
		}
		Setup();
		if (bFinished)
		{
			return;
		}
		Phase = 1;
		StateStartTime = Now;
		return;
	}

	if (!Marine || !PC)
	{
		FailureDetail = TEXT("Marine or player controller is missing");
		RunChecksAndFinish();
		return;
	}

	if (Phase == 1)
	{
		if (Marine->IsInputContextReady())
		{
			SendFlashlightKey(true);
			Phase = 2;
			StateStartTime = Now;
		}
		else if (Now - StateStartTime > 5.0f)
		{
			Check(false, TEXT("input context is ready for the flashlight key"), TEXT("Enhanced Input context not ready after 5 s"));
			RunChecksAndFinish();
		}
		return;
	}

	if (Phase == 2)
	{
		if (Now - StateStartTime >= 0.08f)
		{
			SendFlashlightKey(false);
			if (Marine && Marine->IsFlashlightOn())
			{
				USpotLightComponent* Torch = Marine->GetHelmetFlashlight();
				ChargeAtOn = Marine->GetFlashlightCharge();
				Check(Torch && Torch->IsVisible(), TEXT("F key turns the helmet flashlight on"),
					FString::Printf(TEXT("on=%d visible=%d charge %.1f s, outer cone %.0f deg, range %.0f cm"),
						Marine->IsFlashlightOn() ? 1 : 0, Torch && Torch->IsVisible() ? 1 : 0, ChargeAtOn,
						Torch ? Torch->OuterConeAngle : 0.0f, Torch ? Torch->AttenuationRadius : 0.0f));
				Phase = 3;
				StateStartTime = Now;
				return;
			}
		}
		if (Now - StateStartTime > 2.0f)
		{
			Check(false, TEXT("F key turns the helmet flashlight on"), TEXT("the flashlight did not turn on after F"));
			RunChecksAndFinish();
		}
		return;
	}

	if (Phase == 3)
	{
		if (Now - StateStartTime < 1.0f)
		{
			return;
		}
		ChargeAfterOneSecond = Marine->GetFlashlightCharge();
		const float Drained = ChargeAtOn - ChargeAfterOneSecond;
		Check(Marine->IsFlashlightOn() && Drained >= 0.7f && Drained <= 1.3f,
			TEXT("flashlight battery drains while the light is on"),
			FString::Printf(TEXT("charge %.2f s -> %.2f s in %.2f s (drain %.2f s), light on %d"),
				ChargeAtOn, ChargeAfterOneSecond, Now - StateStartTime, Drained, Marine->IsFlashlightOn() ? 1 : 0));
		Marine->SetFlashlightChargeForTest(0.35f);
		Phase = 4;
		StateStartTime = Now;
		return;
	}

	if (Phase == 4)
	{
		if (Marine->IsFlashlightOn() && Now - StateStartTime < 1.5f)
		{
			return;
		}
		USpotLightComponent* Torch = Marine->GetHelmetFlashlight();
		Check(!Marine->IsFlashlightOn() && Marine->GetFlashlightCharge() <= 0.0f && Torch && !Torch->IsVisible(),
			TEXT("flashlight battery dies and turns the light off"),
			FString::Printf(TEXT("charge %.2f s, light on %d, visible %d, %.2f s after 0.35 s charge"),
				Marine->GetFlashlightCharge(), Marine->IsFlashlightOn() ? 1 : 0,
				Torch && Torch->IsVisible() ? 1 : 0, Now - StateStartTime));
		if (!Generator)
		{
			RunChecksAndFinish();
			return;
		}
		const TArray<FVector> Pickups = Generator->GetBatteryPickupWorldLocations();
		if (Pickups.Num() == 0)
		{
			Check(false, TEXT("station battery pickup is collected on contact"), TEXT("no battery pickup left in the station"));
			RunChecksAndFinish();
			return;
		}
		SpareBeforePickup = Marine->GetSpareBatteryCount();
		PickupsBefore = Generator->GetBatteryPickupCount();
		Marine->SetActorLocation(FVector(Pickups[0].X, Pickups[0].Y, 98.0f), false, nullptr, ETeleportType::TeleportPhysics);
		Phase = 5;
		StateStartTime = Now;
		return;
	}

	if (Phase == 5)
	{
		if (Marine->GetSpareBatteryCount() > SpareBeforePickup && Now - StateStartTime >= 0.15f)
		{
			const int32 SpareAfter = Marine->GetSpareBatteryCount();
			const int32 PickupsAfter = Generator ? Generator->GetBatteryPickupCount() : -1;
			Check(SpareAfter == SpareBeforePickup + 1 && PickupsBefore >= 0 && PickupsAfter == PickupsBefore - 1,
				TEXT("station battery pickup gives a spare battery"),
				FString::Printf(TEXT("spares %d -> %d, pickups %d -> %d, collected at %s"),
					SpareBeforePickup, SpareAfter, PickupsBefore, PickupsAfter, *Marine->GetActorLocation().ToCompactString()));
			SendFlashlightKey(true);
			Phase = 6;
			StateStartTime = Now;
			return;
		}
		if (Now - StateStartTime > 1.5f)
		{
			Check(false, TEXT("station battery pickup gives a spare battery"),
				FString::Printf(TEXT("spares stayed %d, pickups %d, Marine at %s"),
					Marine->GetSpareBatteryCount(), Generator ? Generator->GetBatteryPickupCount() : -1,
					*Marine->GetActorLocation().ToCompactString()));
			RunChecksAndFinish();
		}
		return;
	}

	if (Phase == 6)
	{
		if (Now - StateStartTime >= 0.08f)
		{
			SendFlashlightKey(false);
			if (Marine->IsFlashlightOn())
			{
				USpotLightComponent* Torch = Marine->GetHelmetFlashlight();
				const bool bRefilled = Marine->GetFlashlightCharge() >= BatteryLife * 0.95f;
				Check(bRefilled && Marine->GetSpareBatteryCount() == SpareBeforePickup && Torch && Torch->IsVisible(),
					TEXT("F loads a spare battery when the charge is empty"),
					FString::Printf(TEXT("charge %.1f s of %.1f s, spares %d, light on %d, visible %d"),
						Marine->GetFlashlightCharge(), BatteryLife, Marine->GetSpareBatteryCount(),
						Marine->IsFlashlightOn() ? 1 : 0, Torch && Torch->IsVisible() ? 1 : 0));
				Phase = 8;
				StateStartTime = Now;
				return;
			}
		}
		if (Now - StateStartTime > 2.0f)
		{
			Check(false, TEXT("F loads a spare battery when the charge is empty"),
				FString::Printf(TEXT("charge %.1f s, spares %d, light on %d"),
					Marine->GetFlashlightCharge(), Marine->GetSpareBatteryCount(), Marine->IsFlashlightOn() ? 1 : 0));
			RunChecksAndFinish();
		}
		return;
	}

	if (Phase == 8)
	{
		if (Now - StateStartTime >= 0.08f)
		{
			SendFlashlightKey(true);
			Phase = 7;
			StateStartTime = Now;
		}
		return;
	}

	if (Phase == 7)
	{
		if (Now - StateStartTime >= 0.08f)
		{
			SendFlashlightKey(false);
			if (!Marine->IsFlashlightOn())
			{
				USpotLightComponent* Torch = Marine->GetHelmetFlashlight();
				Check(Torch && !Torch->IsVisible(), TEXT("F turns the helmet flashlight off"),
					FString::Printf(TEXT("light on %d, visible %d, charge %.1f s"),
						Marine->IsFlashlightOn() ? 1 : 0, Torch && Torch->IsVisible() ? 1 : 0, Marine->GetFlashlightCharge()));
				RunChecksAndFinish();
				return;
			}
		}
		if (Now - StateStartTime > 1.0f)
		{
			Check(false, TEXT("F turns the helmet flashlight off"), TEXT("the flashlight stayed on after F"));
			RunChecksAndFinish();
		}
	}
}

void ASRStationAtmosphereTest::Setup()
{
	if (!Generator)
	{
		Check(false, TEXT("station map holds a generated station"), TEXT("no station generator actor in the map"));
		RunChecksAndFinish();
		return;
	}
	Layout = SRStation::GenerateLayout(Generator->GetBuiltSeed());

	auto IsCreepyColor = [](const FLinearColor& C)
	{
		auto Close = [&C](float R, float G, float B)
		{
			return FMath::IsNearlyEqual(C.R, R, 0.02f) && FMath::IsNearlyEqual(C.G, G, 0.02f)
				&& FMath::IsNearlyEqual(C.B, B, 0.02f);
		};
		return Close(0.88f, 0.42f, 0.38f) || Close(0.52f, 0.78f, 0.44f)
			|| Close(0.90f, 0.76f, 0.50f) || Close(0.66f, 0.46f, 0.74f);
	};

	const TArray<FLinearColor> DerelictColors = Generator->GetLightColors();
	bool bAllCreepy = DerelictColors.Num() > 0 && !Generator->IsCorporate();
	bool bHasRed = false;
	bool bHasGreen = false;
	bool bHasYellow = false;
	bool bHasViolet = false;
	for (const FLinearColor& Color : DerelictColors)
	{
		bAllCreepy = bAllCreepy && IsCreepyColor(Color);
		bHasRed |= FMath::IsNearlyEqual(Color.R, 0.88f, 0.02f) && FMath::IsNearlyEqual(Color.G, 0.42f, 0.02f);
		bHasGreen |= FMath::IsNearlyEqual(Color.R, 0.52f, 0.02f) && FMath::IsNearlyEqual(Color.G, 0.78f, 0.02f);
		bHasYellow |= FMath::IsNearlyEqual(Color.R, 0.90f, 0.02f) && FMath::IsNearlyEqual(Color.G, 0.76f, 0.02f);
		bHasViolet |= FMath::IsNearlyEqual(Color.R, 0.66f, 0.02f) && FMath::IsNearlyEqual(Color.B, 0.74f, 0.02f);
	}
	Check(bAllCreepy && bHasRed && bHasGreen && bHasYellow && bHasViolet,
		TEXT("derelict station lights use the creepy palette"),
		FString::Printf(TEXT("%d lights, red %d, green %d, yellow %d, violet %d, all match %d"),
			DerelictColors.Num(), bHasRed ? 1 : 0, bHasGreen ? 1 : 0, bHasYellow ? 1 : 0, bHasViolet ? 1 : 0, bAllCreepy ? 1 : 0));
	Check(Generator->GetFlickerLightCount() > 0 && Generator->GetFlickerLightCount() <= 8,
		TEXT("derelict station flickers a few lamps"),
		FString::Printf(TEXT("%d flicker lamps of %d"), Generator->GetFlickerLightCount(), Generator->GetLightCount()));

	TArray<UPointLightComponent*> DerelictLights;
	Generator->GetComponents<UPointLightComponent>(DerelictLights);
	float MinRadius = TNumericLimits<float>::Max();
	float MaxRadius = 0.0f;
	float MinIntensity = TNumericLimits<float>::Max();
	float MaxIntensity = 0.0f;
	for (const UPointLightComponent* Light : DerelictLights)
	{
		if (!Light)
		{
			continue;
		}
		MinRadius = FMath::Min(MinRadius, Light->AttenuationRadius);
		MaxRadius = FMath::Max(MaxRadius, Light->AttenuationRadius);
		MinIntensity = FMath::Min(MinIntensity, Light->Intensity);
		MaxIntensity = FMath::Max(MaxIntensity, Light->Intensity);
	}
	// Derelict pools run at corridor 2500 and room 3500 (was 3500 and 4000), so the wash-out
	// level is 4500 at the top and the flicker dip stays above 1800 (0.86 of 2500 is 2150).
	Check(DerelictLights.Num() > 0 && MaxRadius <= 1300.0f && MinRadius >= 900.0f
		&& MaxIntensity <= 4500.0f && MinIntensity >= 1800.0f,
		TEXT("derelict light pools stay dim and leave dark gaps"),
		FString::Printf(TEXT("%d lights, radius %.0f to %.0f cm, intensity %.0f to %.0f"),
			DerelictLights.Num(), MinRadius, MaxRadius, MinIntensity, MaxIntensity));

	// Build a second copy high above the playable station to compare corporate power.
	if (UWorld* World = GetWorld())
	{
		FActorSpawnParameters SpawnParams;
		SpawnParams.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
		CorporateGenerator = World->SpawnActor<ASRStationGenerator>(ASRStationGenerator::StaticClass(),
			FTransform(FRotator::ZeroRotator, FVector(0.0f, 0.0f, 30000.0f)), SpawnParams);
		if (CorporateGenerator)
		{
			CorporateGenerator->bCorporate = true;
			CorporateGenerator->BuildLayout(Layout);
			const TArray<FLinearColor> CorporateColors = CorporateGenerator->GetLightColors();
			TArray<UPointLightComponent*> CorporateLights;
			CorporateGenerator->GetComponents<UPointLightComponent>(CorporateLights);
			bool bAllWhite = CorporateColors.Num() > 0;
			for (const FLinearColor& Color : CorporateColors)
			{
				bAllWhite = bAllWhite && Color.R >= 0.90f && Color.G >= 0.93f && Color.B >= 0.96f;
			}
			float CorporateMinRadius = TNumericLimits<float>::Max();
			float CorporateMinIntensity = TNumericLimits<float>::Max();
			for (const UPointLightComponent* Light : CorporateLights)
			{
				if (Light)
				{
					CorporateMinRadius = FMath::Min(CorporateMinRadius, Light->AttenuationRadius);
					CorporateMinIntensity = FMath::Min(CorporateMinIntensity, Light->Intensity);
				}
			}
			Check(CorporateGenerator->IsCorporate() && bAllWhite && CorporateColors.Num() > 0
				&& CorporateMinRadius >= 2000.0f && CorporateMinIntensity >= 5500.0f,
				TEXT("corporate station uses normal white power"),
				FString::Printf(TEXT("%d lights, white %d, min radius %.0f cm, min intensity %.0f"),
					CorporateColors.Num(), bAllWhite ? 1 : 0, CorporateMinRadius, CorporateMinIntensity));
			Check(CorporateGenerator->GetFlickerLightCount() == 0,
				TEXT("corporate station has no flicker lamps"),
				FString::Printf(TEXT("%d flicker lamps"), CorporateGenerator->GetFlickerLightCount()));

			TArray<UStaticMeshComponent*> CorporateMeshes;
			CorporateGenerator->GetComponents<UStaticMeshComponent>(CorporateMeshes);
			int32 TintedSurfaces = 0;
			int32 TintedFloors = 0;
			int32 TintedCeilings = 0;
			int32 TintedWalls = 0;
			int32 TintedCovers = 0;
			bool bAllSurfaceTinted = true;
			for (const UStaticMeshComponent* Comp : CorporateMeshes)
			{
				if (!Comp || !Comp->ComponentTags.Contains(FName(TEXT("CorporateSurface"))))
				{
					continue;
				}
				++TintedSurfaces;
				TintedFloors += Comp->ComponentTags.Contains(FName(TEXT("CorporateFloor"))) ? 1 : 0;
				TintedCeilings += Comp->ComponentTags.Contains(FName(TEXT("CorporateCeiling"))) ? 1 : 0;
				TintedWalls += Comp->ComponentTags.Contains(FName(TEXT("CorporateWall"))) ? 1 : 0;
				TintedCovers += Comp->ComponentTags.Contains(FName(TEXT("CorporateCover"))) ? 1 : 0;
				bAllSurfaceTinted = bAllSurfaceTinted && Cast<UMaterialInstanceDynamic>(Comp->GetMaterial(0)) != nullptr;
			}
			// Cover pieces are ASRCoverActor actors, so their meshes are counted from the actors.
			int32 CorporateCoverActors = 0;
			bool bAllCoverActorsTinted = true;
			for (const ASRCoverActor* CoverActor : CorporateGenerator->GetCoverActors())
			{
				const UStaticMeshComponent* Comp = CoverActor ? CoverActor->CoverMesh.Get() : nullptr;
				if (!Comp)
				{
					bAllCoverActorsTinted = false;
					continue;
				}
				++CorporateCoverActors;
				bAllCoverActorsTinted = bAllCoverActorsTinted
					&& Comp->ComponentTags.Contains(FName(TEXT("CorporateCover")))
					&& Comp->ComponentTags.Contains(FName(TEXT("CorporateSurface")))
					&& Cast<UMaterialInstanceDynamic>(Comp->GetMaterial(0)) != nullptr;
			}
			Check(TintedSurfaces > 0 && bAllSurfaceTinted && TintedFloors > 0 && TintedCeilings > 0
				&& TintedWalls > 0 && TintedCovers == 0 && CorporateCoverActors > 0 && bAllCoverActorsTinted,
				TEXT("corporate station uses clean tinted surfaces"),
				FString::Printf(TEXT("%d surfaces, tinted %d, floor %d, ceiling %d, wall %d, cover actors %d (%d tinted)"),
					TintedSurfaces, bAllSurfaceTinted ? 1 : 0, TintedFloors, TintedCeilings, TintedWalls,
					CorporateCoverActors, bAllCoverActorsTinted ? 1 : 0));

			int32 CleanVisualCount = 0;
			bool bAllVisualClean = true;
			bool bVisualTagged = true;
			for (const UStaticMeshComponent* VisualComp : CorporateGenerator->GetVisualCorridorMeshes())
			{
				if (!VisualComp)
				{
					bAllVisualClean = false;
					continue;
				}
				++CleanVisualCount;
				bVisualTagged = bVisualTagged && VisualComp->ComponentTags.Contains(FName(TEXT("CorporateSurface")))
					&& VisualComp->ComponentTags.Contains(FName(TEXT("CorporateCorridorKit")));
				bAllVisualClean = bAllVisualClean && Cast<UMaterialInstanceDynamic>(VisualComp->GetMaterial(0)) != nullptr;
			}
			Check(CleanVisualCount > 0 && bAllVisualClean && bVisualTagged,
				TEXT("corporate corridor visual kit uses clean surface material"),
				FString::Printf(TEXT("%d visual kit meshes, clean material %d, tagged %d"),
					CleanVisualCount, bAllVisualClean ? 1 : 0, bVisualTagged ? 1 : 0));

			int32 ExpectedRoomPanels = 0;
			for (const SRStation::FRoom& Room : Layout.Rooms)
			{
				const int32 CellsX = Room.Cells.Max.X - Room.Cells.Min.X + 1;
				const int32 CellsY = Room.Cells.Max.Y - Room.Cells.Min.Y + 1;
				ExpectedRoomPanels += 2 * CellsX * CellsY + 2 * (CellsX + CellsY);
			}
			int32 CleanRoomCount = 0;
			int32 RoomComponentCount = 0;
			bool bAllRoomClean = true;
			bool bRoomTagged = true;
			for (const UInstancedStaticMeshComponent* RoomComp : CorporateGenerator->GetVisualRoomMeshes())
			{
				if (!RoomComp)
				{
					bAllRoomClean = false;
					continue;
				}
				++RoomComponentCount;
				CleanRoomCount += RoomComp->GetInstanceCount();
				bRoomTagged = bRoomTagged && RoomComp->ComponentTags.Contains(FName(TEXT("CorporateSurface")))
					&& RoomComp->ComponentTags.Contains(FName(TEXT("CorporateRoomKit")))
					&& RoomComp->ComponentTags.Contains(FName(TEXT("VisualRoomKit")));
				bAllRoomClean = bAllRoomClean && Cast<UMaterialInstanceDynamic>(RoomComp->GetMaterial(0)) != nullptr
					&& RoomComp->GetCollisionEnabled() == ECollisionEnabled::NoCollision;
			}
			Check(CleanRoomCount > 0 && CleanRoomCount == ExpectedRoomPanels && RoomComponentCount > 0
				&& RoomComponentCount <= 4 && bAllRoomClean && bRoomTagged,
				TEXT("corporate room panels use clean surface material"),
				FString::Printf(TEXT("%d room panel instances in %d instanced components (expected %d), clean material %d, tagged %d"),
					CleanRoomCount, RoomComponentCount, ExpectedRoomPanels, bAllRoomClean ? 1 : 0, bRoomTagged ? 1 : 0));

			const TArray<TObjectPtr<UStaticMeshComponent>>& CorporateDamage = CorporateGenerator->GetDamageMeshes();
			int32 SlimeCount = 0;
			int32 ClawCount = 0;
			bool bDamageSafe = true;
			bool bDamageTagged = true;
			for (const UStaticMeshComponent* DamageComp : CorporateDamage)
			{
				if (!DamageComp)
				{
					bDamageSafe = false;
					continue;
				}
				SlimeCount += DamageComp->ComponentTags.Contains(FName(TEXT("AlienSlime"))) ? 1 : 0;
				ClawCount += DamageComp->ComponentTags.Contains(FName(TEXT("AlienClaw"))) ? 1 : 0;
				bDamageTagged = bDamageTagged && DamageComp->ComponentTags.Contains(FName(TEXT("AlienDamage")));
				bDamageSafe = bDamageSafe && DamageComp->GetCollisionEnabled() == ECollisionEnabled::NoCollision
					&& Cast<UMaterialInstanceDynamic>(DamageComp->GetMaterial(0)) != nullptr;
			}
			const int32 MinimumDamage = Layout.Rooms.Num() * 5 + Layout.Corridors.Num() * 2;
			Check(CorporateDamage.Num() >= MinimumDamage && SlimeCount > 0 && ClawCount > 0 && bDamageTagged
				&& bDamageSafe && Generator->GetDamageMeshCount() == 0
				&& CorporateGenerator->GetBuiltParts().Num() == Generator->GetBuiltParts().Num(),
				TEXT("corporate station shows alien infestation damage"),
				FString::Printf(TEXT("%d damage meshes (min %d), slime %d, claw %d, no collision %d, tagged %d, parts %d"),
					CorporateDamage.Num(), MinimumDamage, SlimeCount, ClawCount, bDamageSafe ? 1 : 0,
					bDamageTagged ? 1 : 0, CorporateGenerator->GetBuiltParts().Num()));
		}
		else
		{
			Check(false, TEXT("corporate station uses normal white power"), TEXT("could not spawn the corporate test generator"));
		}
	}

	// Derelict stations must look dirty: grimy kit material, grime decals and blood splats.
	{
		int32 GrimeKitCount = 0;
		bool bGrimeKitTinted = true;
		bool bGrimeKitTagged = true;
		for (const UStaticMeshComponent* VisualComp : Generator->GetVisualCorridorMeshes())
		{
			if (!VisualComp) continue;
			GrimeKitCount += VisualComp->ComponentTags.Contains(FName(TEXT("GrimeSurface"))) ? 1 : 0;
			bGrimeKitTagged = bGrimeKitTagged && VisualComp->ComponentTags.Contains(FName(TEXT("GrimeCorridorKit")));
			const UMaterialInstanceDynamic* Mid = Cast<UMaterialInstanceDynamic>(VisualComp->GetMaterial(0));
			bGrimeKitTinted = bGrimeKitTinted && Mid && Mid->Parent != nullptr;
		}
		int32 GrimeRoomCount = 0;
		bool bGrimeRoomTinted = true;
		for (const UInstancedStaticMeshComponent* RoomComp : Generator->GetVisualRoomMeshes())
		{
			if (!RoomComp) continue;
			GrimeRoomCount += RoomComp->ComponentTags.Contains(FName(TEXT("GrimeSurface"))) ? 1 : 0;
			const UMaterialInstanceDynamic* Mid = Cast<UMaterialInstanceDynamic>(RoomComp->GetMaterial(0));
			bGrimeRoomTinted = bGrimeRoomTinted && Mid && Mid->Parent != nullptr;
		}
		Check(GrimeKitCount > 0 && GrimeKitCount == Generator->GetVisualCorridorMeshes().Num() && GrimeRoomCount > 0
			&& GrimeRoomCount == Generator->GetVisualRoomMeshes().Num() && bGrimeKitTinted && bGrimeKitTagged && bGrimeRoomTinted,
			TEXT("derelict station kit uses grimy rusty materials"),
			FString::Printf(TEXT("%d/%d corridor kit, %d/%d room kit, tinted %d, tagged %d"),
				GrimeKitCount, Generator->GetVisualCorridorMeshes().Num(), GrimeRoomCount,
				Generator->GetVisualRoomMeshes().Num(), (bGrimeKitTinted && bGrimeRoomTinted) ? 1 : 0, bGrimeKitTagged ? 1 : 0));

		bool bGrimeTagged = true;
		bool bGrimeSafe = Generator->GetGrimeMeshCount() > 0;
		for (const UStaticMeshComponent* GrimeComp : Generator->GetGrimeMeshes())
		{
			if (!GrimeComp)
			{
				bGrimeSafe = false;
				continue;
			}
			bGrimeTagged = bGrimeTagged && GrimeComp->ComponentTags.Contains(FName(TEXT("GrimeDecal")));
			bGrimeSafe = bGrimeSafe && GrimeComp->GetCollisionEnabled() == ECollisionEnabled::NoCollision
				&& Cast<UMaterialInstanceDynamic>(GrimeComp->GetMaterial(0)) != nullptr;
		}
		Check(bGrimeSafe && bGrimeTagged,
			TEXT("derelict station walls and floors carry rust and grime decals"),
			FString::Printf(TEXT("%d grime decals, safe %d, tagged %d"),
				Generator->GetGrimeMeshCount(), bGrimeSafe ? 1 : 0, bGrimeTagged ? 1 : 0));
	}

	auto CheckBloodSplats = [this](const ASRStationGenerator* Station, const TCHAR* Step)
	{
		int32 WallSplats = 0;
		bool bTagged = true;
		bool bSafe = Station && Station->GetBloodSplatCount() > 0;
		if (Station)
		{
			for (const UStaticMeshComponent* BloodComp : Station->GetBloodSplatMeshes())
			{
				if (!BloodComp)
				{
					bSafe = false;
					continue;
				}
				WallSplats += BloodComp->ComponentTags.Contains(FName(TEXT("BloodOnWall"))) ? 1 : 0;
				bTagged = bTagged && BloodComp->ComponentTags.Contains(FName(TEXT("BloodSplat")));
				bSafe = bSafe && BloodComp->GetCollisionEnabled() == ECollisionEnabled::NoCollision
					&& Cast<UMaterialInstanceDynamic>(BloodComp->GetMaterial(0)) != nullptr;
			}
		}
		const int32 MinimumWallSplats = Layout.Rooms.Num() * 2;
		Check(bSafe && bTagged && WallSplats >= MinimumWallSplats, Step,
			FString::Printf(TEXT("%d blood meshes, %d wall splats (min %d), safe %d, tagged %d"),
				Station ? Station->GetBloodSplatCount() : 0, WallSplats, MinimumWallSplats, bSafe ? 1 : 0, bTagged ? 1 : 0));
	};
	CheckBloodSplats(Generator, TEXT("derelict station walls show blood splats from the invasion"));

	auto CheckStationProps = [this](const ASRStationGenerator* Station, int32 MinProps, const TCHAR* Step)
	{
		bool bTagged = true;
		bool bSafe = Station && Station->GetStationPropCount() >= MinProps;
		int32 DistinctKinds = 0;
		if (Station)
		{
			TSet<FName> Kinds;
			for (const UStaticMeshComponent* PropComp : Station->GetStationPropMeshes())
			{
				if (!PropComp)
				{
					bSafe = false;
					continue;
				}
				bool bHasKind = false;
				for (const FName& Tag : PropComp->ComponentTags)
				{
					if (Tag.ToString().StartsWith(TEXT("StationProp_")))
					{
						bHasKind = true;
						Kinds.Add(Tag);
					}
				}
				bTagged = bTagged && PropComp->ComponentTags.Contains(FName(TEXT("StationProp"))) && bHasKind;
				bSafe = bSafe && PropComp->GetCollisionEnabled() == ECollisionEnabled::NoCollision
					&& PropComp->GetStaticMesh() != nullptr;
			}
			DistinctKinds = Kinds.Num();
		}
		Check(bSafe && bTagged && DistinctKinds >= 10, Step,
			FString::Printf(TEXT("%d props (min %d), %d kinds, safe %d, tagged %d"),
				Station ? Station->GetStationPropCount() : 0, MinProps, DistinctKinds, bSafe ? 1 : 0, bTagged ? 1 : 0));
	};
	const int32 MinimumProps = Layout.Rooms.Num() * 6;
	CheckStationProps(Generator, MinimumProps, TEXT("derelict station rooms are filled with interior props"));
	if (CorporateGenerator)
	{
		CheckStationProps(CorporateGenerator, MinimumProps, TEXT("corporate station rooms are filled with interior props"));
		CheckBloodSplats(CorporateGenerator, TEXT("corporate station walls show blood splats from the invasion"));
		int32 CorporateGrime = CorporateGenerator->GetGrimeMeshCount();
		for (const UStaticMeshComponent* VisualComp : CorporateGenerator->GetVisualCorridorMeshes())
		{
			CorporateGrime += (VisualComp && VisualComp->ComponentTags.Contains(FName(TEXT("GrimeSurface")))) ? 1 : 0;
		}
		for (const UInstancedStaticMeshComponent* RoomComp : CorporateGenerator->GetVisualRoomMeshes())
		{
			CorporateGrime += (RoomComp && RoomComp->ComponentTags.Contains(FName(TEXT("GrimeSurface")))) ? 1 : 0;
		}
		Check(CorporateGrime == 0 && CorporateGenerator->GetBloodSplatCount() > 0,
			TEXT("corporate station stays clean with no grime decals or grimy kit"),
			FString::Printf(TEXT("grime %d, blood splats %d"), CorporateGrime, CorporateGenerator->GetBloodSplatCount()));
	}

	const int32 ExpectedPickups = Layout.Rooms.Num() + Layout.Corridors.Num();
	const TArray<FVector> PickupLocations = Generator->GetBatteryPickupWorldLocations();
	int32 RoomsWithPickup = 0;
	for (const SRStation::FRoom& Room : Layout.Rooms)
	{
		const FVector Min = SRStation::WorldMin(Room.Cells);
		const FVector Max = SRStation::WorldMax(Room.Cells);
		for (const FVector& Location : PickupLocations)
		{
			if (Location.X >= Min.X && Location.X <= Max.X && Location.Y >= Min.Y && Location.Y <= Max.Y)
			{
				++RoomsWithPickup;
				break;
			}
		}
	}
	Check(Generator->GetBatteryPickupCount() >= ExpectedPickups && RoomsWithPickup == Layout.Rooms.Num(),
		TEXT("station places spare batteries in rooms and corridors"),
		FString::Printf(TEXT("%d pickups for %d rooms and %d corridors, %d/%d rooms covered"),
			Generator->GetBatteryPickupCount(), Layout.Rooms.Num(), Layout.Corridors.Num(), RoomsWithPickup, Layout.Rooms.Num()));

	if (!Marine)
	{
		Check(false, TEXT("Marine exists for the flashlight check"), TEXT("no player character"));
		RunChecksAndFinish();
		return;
	}

	USpotLightComponent* Torch = Marine->GetHelmetFlashlight();
	const USRTunables& Settings = USRTunables::Get();
	const bool bMounted = Torch && Torch->GetAttachParent() == Marine->GetCapsuleComponent();
	Check(Torch && bMounted && Torch->InnerConeAngle > 0.0f && Torch->OuterConeAngle > Torch->InnerConeAngle
		&& FMath::IsNearlyEqual(Torch->OuterConeAngle, Settings.FlashlightOuterConeDegrees, 0.1f)
		&& FMath::IsNearlyEqual(Torch->AttenuationRadius, Settings.FlashlightRangeCm, 1.0f)
		&& !Torch->IsVisible() && !Marine->IsFlashlightOn()
		&& FMath::IsNearlyEqual(Marine->GetFlashlightCharge(), BatteryLife, 0.1f),
		TEXT("helmet flashlight is a hidden cone spotlight at full charge"),
		FString::Printf(TEXT("component %s, mounted %d, cone %.0f to %.0f deg, range %.0f cm, visible %d, charge %.1f s, spares %d"),
			Torch ? TEXT("yes") : TEXT("no"), bMounted ? 1 : 0, Torch ? Torch->InnerConeAngle : 0.0f,
			Torch ? Torch->OuterConeAngle : 0.0f, Torch ? Torch->AttenuationRadius : 0.0f,
			Torch && Torch->IsVisible() ? 1 : 0, Marine->GetFlashlightCharge(), Marine->GetSpareBatteryCount()));
}

void ASRStationAtmosphereTest::Check(bool bCondition, const FString& Step, const FString& Detail)
{
	++Checks;
	const FString Line = FString::Printf(TEXT("%s  %-52s %s"), bCondition ? TEXT("PASS") : TEXT("FAIL"), *Step, *Detail);
	Results.Add(Line);
	if (bCondition)
	{
		UE_LOG(LogAetherwakeEmpires, Log, TEXT("[StationAtmosphere] %s"), *Line);
	}
	else
	{
		++Failures;
		UE_LOG(LogAetherwakeEmpires, Error, TEXT("[StationAtmosphere] %s"), *Line);
	}
}

void ASRStationAtmosphereTest::RunChecksAndFinish()
{
	if (bFinished)
	{
		return;
	}
	bFinished = true;
	if (FailureDetail.IsEmpty() == false)
	{
		Check(false, TEXT("station atmosphere test finished"), FailureDetail);
	}
	if (!Marine)
	{
		Check(false, TEXT("Marine exists for the flashlight check"), TEXT("no player character"));
	}
	if (Generator && Generator->GetFlickerLightCount() > 0 && DerelictLightSumMax > 0.0f)
	{
		const float Range = DerelictLightSumMax - DerelictLightSumMin;
		Check(Range > 50.0f, TEXT("derelict lamps change intensity over time"),
			FString::Printf(TEXT("light sum %.0f to %.0f, range %.1f over %.1f s"),
				DerelictLightSumMin, DerelictLightSumMax, Range, GetWorld()->GetTimeSeconds() - StartTime));
	}
	if (CorporateGenerator && CorporateLightSumMax > 0.0f)
	{
		const float Range = CorporateLightSumMax - CorporateLightSumMin;
		Check(Range < 0.01f, TEXT("corporate lights stay steady over time"),
			FString::Printf(TEXT("light sum %.1f to %.1f, range %.2f over %.1f s"),
				CorporateLightSumMin, CorporateLightSumMax, Range, GetWorld()->GetTimeSeconds() - StartTime));
	}

	TArray<FString> Report;
	Report.Add(FString::Printf(TEXT("STATION ATMOSPHERE CHECK: map %s, seed %d"),
		*GetWorld()->GetMapName(), Generator ? Generator->GetBuiltSeed() : 0));
	Report.Append(Results);
	Report.Add(FString::Printf(TEXT("RESULT: %s (%d checks, %d failed)"),
		Failures == 0 ? TEXT("PASS") : TEXT("FAIL"), Checks, Failures));
	const FString ReportPath = FPaths::ProjectSavedDir() / TEXT("StationAtmosphereReport.txt");
	FFileHelper::SaveStringToFile(FString::Join(Report, TEXT("\n")) + TEXT("\n"), *ReportPath);
	for (const FString& Line : Report)
	{
		UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[StationAtmosphere] %s"), *Line);
	}
	FPlatformMisc::RequestExit(false);
}
