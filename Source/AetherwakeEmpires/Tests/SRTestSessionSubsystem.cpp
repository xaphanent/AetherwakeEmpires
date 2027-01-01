#include "Tests/SRTestSessionSubsystem.h"

#include "AetherwakeEmpires.h"
#include "Engine/World.h"
#include "GameFramework/GameModeBase.h"
#include "GameFramework/PlayerController.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Player/SRMarineCharacter.h"
#include "Tests/SRArmorCaptureTest.h"
#include "Tests/SRAssetImportCaptureTest.h"
#include "Tests/SRAcidPoolTimingTest.h"
#include "Tests/SRCoverSelfTest.h"
#include "Tests/SRFiringRangeTest.h"
#include "Tests/SRImpactSurfaceCheck.h"
#include "Tests/SRNetActiveReloadObserver.h"
#include "Tests/SRNetActiveReloadTest.h"
#include "Tests/SRNetBenchObserver.h"
#include "Tests/SRNetBenchTest.h"
#include "Tests/SRNetCoverObserver.h"
#include "Tests/SRNetCoverTest.h"
#include "Tests/SRNetCustomizationObserver.h"
#include "Tests/SRNetCustomizationTest.h"
#include "Tests/SRNetWeaponObserver.h"
#include "Tests/SRNetWeaponTest.h"
#include "Tests/SRNetProjectileObserver.h"
#include "Tests/SRNetProjectileTest.h"
#include "Tests/SRBulletMarkPoolCheck.h"
#include "Tests/SRNetEnemyMarkTest.h"
#include "Tests/SRNetEnemyMoveTest.h"
#include "Tests/SRNetBossTest.h"
#include "Tests/SRNetCoopScaleTest.h"
#include "Tests/SRNetSectorFlowTest.h"
#include "Tests/SRNetTestSwitch.h"
#include "Tests/SRProjectileSelfTest.h"
#include "Tests/SRRockCaptureTest.h"
#include "Tests/SRKuboldCaptureTest.h"
#include "Tests/SRStationAtmosphereTest.h"
#include "Tests/SRStationAirlockObserver.h"
#include "Tests/SRStationAirlockTest.h"
#include "Tests/SRStationVisualObserver.h"
#include "Tests/SRStationVisualTest.h"
#include "Tests/SRStationCoverNetObserver.h"
#include "Tests/SRStationCoverNetTest.h"
#include "Tests/SRStationLowCoverTest.h"
#include "Tests/SRStationCrateObserver.h"
#include "Tests/SRStationCrateTest.h"
#include "Tests/SRStationDoorWalkObserver.h"
#include "Tests/SRStationDoorWalkTest.h"
#include "Tests/SRStationCorridorCaptureTest.h"
#include "Tests/SRStationSeedCheck.h"
#include "Tests/SRStationWalkTest.h"
#include "Tests/SRLoadoutRestartTest.h"
#include "Tests/SRSectorFlowTest.h"
#include "Tests/SRTestMarineCharacter.h"
#include "Tests/SRUtilitySelfTest.h"
#include "Tests/SRFactionCombatTest.h"
#include "Tests/SRReactorFitCaptureTest.h"
#include "Tests/SRWeaponBenchTest.h"
#include "Tests/SRWeaponHoldCaptureTest.h"
#include "Tests/SRStationCoverTest.h"
#include "Tests/SRStationImpactCheck.h"
#include "Tests/SRCoverMotionCheck.h"
#include "Tests/SRCoverStanceCheck.h"
#include "Tests/SRStationHandCheck.h"
#include "Tests/SRStationVaultCheck.h"
#include "Tests/SRWeaponSelfTest.h"
#include "Tests/SRWeaponSwitchTest.h"
#include "Tests/SRWeaponSystemTest.h"
#include "TimerManager.h"
#include "Weapons/SRWeaponBase.h"

namespace
{
	bool SRHasAnyTestFlag()
	{
		static const TCHAR* Flags[] = {
			TEXT("SRCoverSelfTest"),
			TEXT("SRArmorCapture"),
			TEXT("SRAssetImportCapture"),
			TEXT("SRWeaponHoldCapture"),
			TEXT("SRWeaponClipCapture"),
			TEXT("SRWeaponBenchTest"),
			TEXT("SRReactorFitCapture"),
			TEXT("SRWeaponSelfTest"),
			TEXT("SRProjectileSelfTest"),
			TEXT("SRRockCapture"),
			TEXT("SRKuboldCapture"),
			TEXT("SRStationSeeds"),
			TEXT("SRStationAtmosphereTest"),
			TEXT("SRStationCorridorCapture"),
			TEXT("SRStationCorporateCapture"),
			TEXT("SRStationLightingCapture"),
			TEXT("SRStationWalkTest"),
			TEXT("SRStationCoverTest"),
			TEXT("SRStationLowCoverTest"),
			TEXT("SRStationHandCheck"),
			TEXT("SRStationVaultCheck"),
			TEXT("SRCoverMotionCheck"),
			TEXT("SRCoverStanceCheck"),
			TEXT("SRWeaponSwitchTest"),
			TEXT("SRWeaponSystemTest"),
			TEXT("SRNetProjectileTest"),
			TEXT("SRFiringRange"),
			TEXT("SRImpactSurfaceCheck"),
			TEXT("SRStationImpactCheck"),
			TEXT("SRBulletMarkPoolCheck"),
			TEXT("SRNetCoverTest"),
			TEXT("SRNetObserver"),
			TEXT("SRNetProjectileObserver"),
			TEXT("SRNetEnemyMarkTest"),
			TEXT("SRNetEnemyMarkObserver"),
			TEXT("SRNetEnemyMoveTest"),
			TEXT("SRNetEnemyMoveObserver"),
			TEXT("SRNetBossTest"),
			TEXT("SRNetBossObserver"),
			TEXT("SRNetCoopScaleTest"),
			TEXT("SRNetCoopScaleObserver"),
			TEXT("SRNetActiveReloadTest"),
			TEXT("SRNetActiveReloadObserver"),
			TEXT("SRNetCustomizationTest"),
			TEXT("SRNetCustomizationObserver"),
			TEXT("SRNetWeaponTest"),
			TEXT("SRNetWeaponObserver"),
			TEXT("SRNetBenchTest"),
			TEXT("SRNetBenchObserver"),
			TEXT("SRStationCrateTest"),
			TEXT("SRStationCrateObserver"),
			TEXT("SRStationAirlockTest"),
			TEXT("SRStationAirlockObserver"),
			TEXT("SRStationDoorWalkTest"),
			TEXT("SRStationDoorWalkObserver"),
			TEXT("SRStationVisualTest"),
			TEXT("SRStationVisualObserver"),
			TEXT("SRStationCoverNetTest"),
			TEXT("SRStationCoverNetObserver"),
			TEXT("SRProjectileWeapon"),
			TEXT("SRPlasmaWeapon"),
			TEXT("SRUtilitySelfTest"),
			TEXT("SRAcidPoolTimingTest"),
			TEXT("SRSectorFlowTest"),
			TEXT("SRNetSectorFlowTest"),
			TEXT("SRNetSectorFlowObserver"),
			TEXT("SRLoadoutRestartPrepare"),
			TEXT("SRLoadoutRestartCheck"),
			TEXT("SRFactionCombatTest")
		};
		for (const TCHAR* Flag : Flags)
		{
			if (FParse::Param(FCommandLine::Get(), Flag))
			{
				return true;
			}
		}
		return false;
	}

	bool SRShouldUseTestPawn()
	{
		return SRIsNetTestSession()
			|| FParse::Param(FCommandLine::Get(), TEXT("SRProjectileWeapon"))
			|| FParse::Param(FCommandLine::Get(), TEXT("SRPlasmaWeapon"))
			|| FParse::Param(FCommandLine::Get(), TEXT("SRStationWalkTest"));
	}
}

bool USRTestSessionSubsystem::ShouldCreateSubsystem(UObject* Outer) const
{
	if (!Super::ShouldCreateSubsystem(Outer))
	{
		return false;
	}
#if WITH_EDITOR
	return SRHasAnyTestFlag();
#else
	return false;
#endif
}

void USRTestSessionSubsystem::OnWorldBeginPlay(UWorld& InWorld)
{
	Super::OnWorldBeginPlay(InWorld);
	if (bStarted)
	{
		return;
	}
	bStarted = true;

	if (AGameModeBase* GameMode = InWorld.GetAuthGameMode())
	{
		if (SRShouldUseTestPawn())
		{
			GameMode->DefaultPawnClass = ASRTestMarineCharacter::StaticClass();
			ReplaceLocalPawnWithTestPawn(InWorld);
		}
		SpawnServerHarness(InWorld);
		return;
	}

	if (InWorld.GetNetMode() == NM_Client)
	{
		TrySpawnObservers();
	}
}

void USRTestSessionSubsystem::ReplaceLocalPawnWithTestPawn(UWorld& World)
{
	APlayerController* PC = World.GetFirstPlayerController();
	if (!PC)
	{
		return;
	}
	APawn* OldPawn = PC->GetPawn();
	if (!OldPawn || OldPawn->IsA<ASRTestMarineCharacter>())
	{
		return;
	}

	FActorSpawnParameters SpawnParams;
	SpawnParams.Owner = PC;
	SpawnParams.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	ASRTestMarineCharacter* NewPawn = World.SpawnActor<ASRTestMarineCharacter>(
		ASRTestMarineCharacter::StaticClass(), OldPawn->GetActorTransform(), SpawnParams);
	if (!NewPawn)
	{
		return;
	}
	if (ASRMarineCharacter* OldMarine = Cast<ASRMarineCharacter>(OldPawn))
	{
		if (ASRWeaponBase* OldWeapon = OldMarine->GetEquippedWeapon())
		{
			OldWeapon->Destroy();
		}
	}
	PC->Possess(NewPawn);
	OldPawn->Destroy();
}

void USRTestSessionSubsystem::SpawnServerHarness(UWorld& World)
{
	FActorSpawnParameters SpawnParams;
	SpawnParams.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;

	auto Spawn = [&World, &SpawnParams](UClass* Class, const TCHAR* LogLine)
	{
		if (World.SpawnActor<AActor>(Class, FTransform::Identity, SpawnParams))
		{
			UE_LOG(LogAetherwakeEmpires, Warning, TEXT("%s"), LogLine);
		}
	};

	if (FParse::Param(FCommandLine::Get(), TEXT("SRCoverSelfTest")))
	{
		Spawn(ASRCoverSelfTest::StaticClass(), TEXT("Cover self-test harness spawned."));
	}
	if (FParse::Param(FCommandLine::Get(), TEXT("SRArmorCapture")))
	{
		Spawn(ASRArmorCaptureTest::StaticClass(), TEXT("Armor capture harness spawned."));
	}
	if (FParse::Param(FCommandLine::Get(), TEXT("SRWeaponHoldCapture")))
	{
		Spawn(ASRWeaponHoldCaptureTest::StaticClass(), TEXT("Weapon hold capture harness spawned."));
	}
	if (FParse::Param(FCommandLine::Get(), TEXT("SRWeaponClipCapture")))
	{
		Spawn(ASRWeaponHoldCaptureTest::StaticClass(), TEXT("Weapon clip capture harness spawned."));
	}
	if (FParse::Param(FCommandLine::Get(), TEXT("SRWeaponBenchTest")))
	{
		Spawn(ASRWeaponBenchTest::StaticClass(), TEXT("Weapon bench live test harness spawned."));
	}
	if (FParse::Param(FCommandLine::Get(), TEXT("SRReactorFitCapture")))
	{
		Spawn(ASRReactorFitCaptureTest::StaticClass(), TEXT("Reactor fit capture harness spawned."));
	}
	if (FParse::Param(FCommandLine::Get(), TEXT("SRAssetImportCapture")))
	{
		Spawn(ASRAssetImportCaptureTest::StaticClass(), TEXT("Asset import capture harness spawned."));
	}
	if (FParse::Param(FCommandLine::Get(), TEXT("SRWeaponSelfTest")))
	{
		Spawn(ASRWeaponSelfTest::StaticClass(), TEXT("Weapon self-test harness spawned."));
	}
	if (FParse::Param(FCommandLine::Get(), TEXT("SRProjectileSelfTest")))
	{
		Spawn(ASRProjectileSelfTest::StaticClass(), TEXT("Projectile self-test harness spawned."));
	}
	if (FParse::Param(FCommandLine::Get(), TEXT("SRRockCapture")))
	{
		Spawn(ASRRockCaptureTest::StaticClass(), TEXT("Rock capture harness spawned."));
	}
	if (FParse::Param(FCommandLine::Get(), TEXT("SRKuboldCapture")))
	{
		Spawn(ASRKuboldCaptureTest::StaticClass(), TEXT("Kubold skeleton capture harness spawned."));
	}
	if (FParse::Param(FCommandLine::Get(), TEXT("SRStationSeeds")))
	{
		Spawn(ASRStationSeedCheck::StaticClass(), TEXT("Station seed check spawned."));
	}
	if (FParse::Param(FCommandLine::Get(), TEXT("SRStationWalkTest")))
	{
		Spawn(ASRStationWalkTest::StaticClass(), TEXT("Station walk test harness spawned."));
	}
	if (FParse::Param(FCommandLine::Get(), TEXT("SRStationCoverTest")))
	{
		Spawn(ASRStationCoverTest::StaticClass(), TEXT("Station cover live test harness spawned."));
	}
	if (FParse::Param(FCommandLine::Get(), TEXT("SRStationHandCheck")))
	{
		Spawn(ASRStationHandCheck::StaticClass(), TEXT("Station hand check harness spawned."));
	}
	if (FParse::Param(FCommandLine::Get(), TEXT("SRStationVaultCheck")))
	{
		Spawn(ASRStationVaultCheck::StaticClass(), TEXT("Station vault live check harness spawned."));
	}
	if (FParse::Param(FCommandLine::Get(), TEXT("SRCoverMotionCheck")))
	{
		Spawn(ASRCoverMotionCheck::StaticClass(), TEXT("Cover motion check harness spawned."));
	}
	if (FParse::Param(FCommandLine::Get(), TEXT("SRCoverStanceCheck")))
	{
		Spawn(ASRCoverStanceCheck::StaticClass(), TEXT("Cover stance check harness spawned."));
	}
	if (FParse::Param(FCommandLine::Get(), TEXT("SRStationAtmosphereTest")))
	{
		Spawn(ASRStationAtmosphereTest::StaticClass(), TEXT("Station atmosphere test harness spawned."));
	}
	if (FParse::Param(FCommandLine::Get(), TEXT("SRStationCorridorCapture"))
		|| FParse::Param(FCommandLine::Get(), TEXT("SRStationCorporateCapture"))
		|| FParse::Param(FCommandLine::Get(), TEXT("SRStationLightingCapture")))
	{
		Spawn(ASRStationCorridorCaptureTest::StaticClass(), TEXT("Station corridor capture harness spawned."));
	}
	if (FParse::Param(FCommandLine::Get(), TEXT("SRWeaponSwitchTest")))
	{
		Spawn(ASRWeaponSwitchTest::StaticClass(), TEXT("Weapon switch test harness spawned."));
	}
	if (FParse::Param(FCommandLine::Get(), TEXT("SRWeaponSystemTest")))
	{
		Spawn(ASRWeaponSystemTest::StaticClass(), TEXT("Weapon system test harness spawned."));
	}
	if (FParse::Param(FCommandLine::Get(), TEXT("SRNetProjectileTest")))
	{
		Spawn(ASRNetProjectileTest::StaticClass(), TEXT("Projectile net-test harness spawned."));
	}
	if (FParse::Param(FCommandLine::Get(), TEXT("SRNetEnemyMarkTest")))
	{
		Spawn(ASRNetEnemyMarkTest::StaticClass(), TEXT("Enemy gunshot mark net-test harness spawned."));
	}
	if (FParse::Param(FCommandLine::Get(), TEXT("SRNetEnemyMoveTest")))
	{
		Spawn(ASRNetEnemyMoveTest::StaticClass(), TEXT("Moving enemy net-test harness spawned."));
	}
	if (FParse::Param(FCommandLine::Get(), TEXT("SRNetBossTest")))
	{
		Spawn(ASRNetBossTest::StaticClass(), TEXT("Boss and co-op scaling net-test harness spawned."));
	}
	if (FParse::Param(FCommandLine::Get(), TEXT("SRNetCoopScaleTest")))
	{
		Spawn(ASRNetCoopScaleTest::StaticClass(), TEXT("Co-op join and leave scaling net-test harness spawned."));
	}
	if (FParse::Param(FCommandLine::Get(), TEXT("SRFiringRange")))
	{
		Spawn(ASRFiringRangeTest::StaticClass(), TEXT("Firing range harness spawned."));
	}
	if (FParse::Param(FCommandLine::Get(), TEXT("SRImpactSurfaceCheck")))
	{
		Spawn(ASRImpactSurfaceCheck::StaticClass(), TEXT("Impact surface check harness spawned."));
	}
	if (FParse::Param(FCommandLine::Get(), TEXT("SRStationImpactCheck")))
	{
		Spawn(ASRStationImpactCheck::StaticClass(), TEXT("Station impact check harness spawned."));
	}
	if (FParse::Param(FCommandLine::Get(), TEXT("SRBulletMarkPoolCheck")))
	{
		Spawn(ASRBulletMarkPoolCheck::StaticClass(), TEXT("Bullet mark pool check harness spawned."));
	}
	if (FParse::Param(FCommandLine::Get(), TEXT("SRNetCoverTest")))
	{
		Spawn(ASRNetCoverTest::StaticClass(), TEXT("Cover replication test harness spawned."));
	}
	if (FParse::Param(FCommandLine::Get(), TEXT("SRNetActiveReloadTest")))
	{
		Spawn(ASRNetActiveReloadTest::StaticClass(), TEXT("Active reload net-test harness spawned."));
	}
	if (FParse::Param(FCommandLine::Get(), TEXT("SRNetCustomizationTest")))
	{
		Spawn(ASRNetCustomizationTest::StaticClass(), TEXT("Runtime outfit net-test harness spawned."));
	}
	if (FParse::Param(FCommandLine::Get(), TEXT("SRNetWeaponTest")))
	{
		Spawn(ASRNetWeaponTest::StaticClass(), TEXT("Catalog weapon replication net-test harness spawned."));
	}
	if (FParse::Param(FCommandLine::Get(), TEXT("SRNetBenchTest")))
	{
		Spawn(ASRNetBenchTest::StaticClass(), TEXT("Weapon bench and crate search net-test harness spawned."));
	}
	if (FParse::Param(FCommandLine::Get(), TEXT("SRStationCrateTest")))
	{
		Spawn(ASRStationCrateTest::StaticClass(), TEXT("Station generated-crate unlock net-test harness spawned."));
	}
	if (FParse::Param(FCommandLine::Get(), TEXT("SRStationAirlockTest")))
	{
		Spawn(ASRStationAirlockTest::StaticClass(), TEXT("Station airlock co-op door net-test harness spawned."));
	}
	if (FParse::Param(FCommandLine::Get(), TEXT("SRStationDoorWalkTest")))
	{
		Spawn(ASRStationDoorWalkTest::StaticClass(), TEXT("Station airlock door walk co-op net-test harness spawned."));
	}
	if (FParse::Param(FCommandLine::Get(), TEXT("SRStationVisualTest")))
	{
		Spawn(ASRStationVisualTest::StaticClass(), TEXT("Station visual co-op net-test harness spawned."));
	}
	if (FParse::Param(FCommandLine::Get(), TEXT("SRStationCoverNetTest")))
	{
		Spawn(ASRStationCoverNetTest::StaticClass(), TEXT("Station cover co-op net-test harness spawned."));
	}
	if (FParse::Param(FCommandLine::Get(), TEXT("SRStationLowCoverTest")))
	{
		Spawn(ASRStationLowCoverTest::StaticClass(), TEXT("Station Bridge low-cover live check harness spawned."));
	}
	if (FParse::Param(FCommandLine::Get(), TEXT("SRUtilitySelfTest")))
	{
		Spawn(ASRUtilitySelfTest::StaticClass(), TEXT("Utility Intelligence self-test harness spawned."));
	}
	if (FParse::Param(FCommandLine::Get(), TEXT("SRAcidPoolTimingTest")))
	{
		Spawn(ASRAcidPoolTimingTest::StaticClass(), TEXT("Acid Pool timing test harness spawned."));
	}
	if (FParse::Param(FCommandLine::Get(), TEXT("SRSectorFlowTest")))
	{
		Spawn(ASRSectorFlowTest::StaticClass(), TEXT("Sector flow test harness spawned."));
	}
	if (FParse::Param(FCommandLine::Get(), TEXT("SRNetSectorFlowTest")))
	{
		Spawn(ASRNetSectorFlowTest::StaticClass(), TEXT("Co-op sector flow test harness spawned."));
	}
	if (FParse::Param(FCommandLine::Get(), TEXT("SRLoadoutRestartPrepare"))
		|| FParse::Param(FCommandLine::Get(), TEXT("SRLoadoutRestartCheck")))
	{
		Spawn(ASRLoadoutRestartTest::StaticClass(), TEXT("Saved loadout restart test harness spawned."));
	}
	if (FParse::Param(FCommandLine::Get(), TEXT("SRFactionCombatTest")))
	{
		Spawn(ASRFactionCombatTest::StaticClass(), TEXT("Faction combat self-test harness spawned."));
	}
}

void USRTestSessionSubsystem::TrySpawnObservers()
{
	UWorld* World = GetWorld();
	if (!World || World->GetNetMode() != NM_Client)
	{
		return;
	}
	const bool bCoverObserver = FParse::Param(FCommandLine::Get(), TEXT("SRNetObserver"));
	const bool bProjectileObserver = FParse::Param(FCommandLine::Get(), TEXT("SRNetProjectileObserver"));
	const bool bActiveReloadObserver = FParse::Param(FCommandLine::Get(), TEXT("SRNetActiveReloadObserver"));
	const bool bCustomizationObserver = FParse::Param(FCommandLine::Get(), TEXT("SRNetCustomizationObserver"));
	const bool bWeaponObserver = FParse::Param(FCommandLine::Get(), TEXT("SRNetWeaponObserver"));
	const bool bBenchObserver = FParse::Param(FCommandLine::Get(), TEXT("SRNetBenchObserver"));
	const bool bStationCrateObserver = FParse::Param(FCommandLine::Get(), TEXT("SRStationCrateObserver"));
	const bool bStationAirlockObserver = FParse::Param(FCommandLine::Get(), TEXT("SRStationAirlockObserver"));
	const bool bStationDoorWalkObserver = FParse::Param(FCommandLine::Get(), TEXT("SRStationDoorWalkObserver"));
	const bool bStationVisualObserver = FParse::Param(FCommandLine::Get(), TEXT("SRStationVisualObserver"));
	const bool bStationCoverObserver = FParse::Param(FCommandLine::Get(), TEXT("SRStationCoverNetObserver"));
	const bool bEnemyMarkObserver = FParse::Param(FCommandLine::Get(), TEXT("SRNetEnemyMarkObserver"));
	const bool bEnemyMoveObserver = FParse::Param(FCommandLine::Get(), TEXT("SRNetEnemyMoveObserver"));
	const bool bBossObserver = FParse::Param(FCommandLine::Get(), TEXT("SRNetBossObserver"));
	const bool bCoopScaleObserver = FParse::Param(FCommandLine::Get(), TEXT("SRNetCoopScaleObserver"));
	const bool bSectorFlowObserver = FParse::Param(FCommandLine::Get(), TEXT("SRNetSectorFlowObserver"));
	if (!bCoverObserver && !bProjectileObserver && !bActiveReloadObserver && !bCustomizationObserver && !bWeaponObserver
		&& !bBenchObserver && !bStationCrateObserver && !bStationAirlockObserver && !bStationDoorWalkObserver
		&& !bStationVisualObserver && !bStationCoverObserver && !bEnemyMarkObserver && !bEnemyMoveObserver
		&& !bBossObserver && !bCoopScaleObserver && !bSectorFlowObserver)
	{
		return;
	}
	APlayerController* PC = World->GetFirstPlayerController();
	if (!PC)
	{
		if (ObserverRetries++ < 600)
		{
			World->GetTimerManager().SetTimerForNextTick(
				FTimerDelegate::CreateUObject(this, &USRTestSessionSubsystem::TrySpawnObservers));
		}
		return;
	}

	FActorSpawnParameters SpawnParams;
	SpawnParams.Owner = PC;
	SpawnParams.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	if (bCoverObserver && World->SpawnActor<ASRNetCoverObserver>(
		ASRNetCoverObserver::StaticClass(), FTransform::Identity, SpawnParams))
	{
		UE_LOG(LogAetherwakeEmpires, Warning, TEXT("Cover replication observer spawned on the client."));
	}
	if (bProjectileObserver && World->SpawnActor<ASRNetProjectileObserver>(
		ASRNetProjectileObserver::StaticClass(), FTransform::Identity, SpawnParams))
	{
		UE_LOG(LogAetherwakeEmpires, Warning, TEXT("Projectile net observer spawned on the client."));
	}
	if (bActiveReloadObserver && World->SpawnActor<ASRNetActiveReloadObserver>(
		ASRNetActiveReloadObserver::StaticClass(), FTransform::Identity, SpawnParams))
	{
		UE_LOG(LogAetherwakeEmpires, Warning, TEXT("Active reload net observer spawned on the client."));
	}
	if (bCustomizationObserver && World->SpawnActor<ASRNetCustomizationObserver>(
		ASRNetCustomizationObserver::StaticClass(), FTransform::Identity, SpawnParams))
	{
		UE_LOG(LogAetherwakeEmpires, Warning, TEXT("Runtime outfit net observer spawned on the client."));
	}
	if (bWeaponObserver && World->SpawnActor<ASRNetWeaponObserver>(
		ASRNetWeaponObserver::StaticClass(), FTransform::Identity, SpawnParams))
	{
		UE_LOG(LogAetherwakeEmpires, Warning, TEXT("Catalog weapon net observer spawned on the client."));
	}
	if (bBenchObserver && World->SpawnActor<ASRNetBenchObserver>(
		ASRNetBenchObserver::StaticClass(), FTransform::Identity, SpawnParams))
	{
		UE_LOG(LogAetherwakeEmpires, Warning, TEXT("Weapon bench net observer spawned on the client."));
	}
	if (bStationCrateObserver && World->SpawnActor<ASRStationCrateObserver>(
		ASRStationCrateObserver::StaticClass(), FTransform::Identity, SpawnParams))
	{
		UE_LOG(LogAetherwakeEmpires, Warning, TEXT("Station generated-crate net observer spawned on the client."));
	}
	if (bStationAirlockObserver && World->SpawnActor<ASRStationAirlockObserver>(
		ASRStationAirlockObserver::StaticClass(), FTransform::Identity, SpawnParams))
	{
		UE_LOG(LogAetherwakeEmpires, Warning, TEXT("Station airlock door net observer spawned on the client."));
	}
	if (bStationDoorWalkObserver && World->SpawnActor<ASRStationDoorWalkObserver>(
		ASRStationDoorWalkObserver::StaticClass(), FTransform::Identity, SpawnParams))
	{
		UE_LOG(LogAetherwakeEmpires, Warning, TEXT("Station airlock door walk observer spawned on the client."));
	}
	if (bStationVisualObserver && World->SpawnActor<ASRStationVisualObserver>(
		ASRStationVisualObserver::StaticClass(), FTransform::Identity, SpawnParams))
	{
		UE_LOG(LogAetherwakeEmpires, Warning, TEXT("Station visual net observer spawned on the client."));
	}
	if (bStationCoverObserver && World->SpawnActor<ASRStationCoverNetObserver>(
		ASRStationCoverNetObserver::StaticClass(), FTransform::Identity, SpawnParams))
	{
		UE_LOG(LogAetherwakeEmpires, Warning, TEXT("Station cover net observer spawned on the client."));
	}
	if (bEnemyMarkObserver && World->SpawnActor<ASRNetEnemyMarkObserver>(
		ASRNetEnemyMarkObserver::StaticClass(), FTransform::Identity, SpawnParams))
	{
		UE_LOG(LogAetherwakeEmpires, Warning, TEXT("Enemy gunshot mark co-op observer spawned on the client."));
	}
	if (bEnemyMoveObserver && World->SpawnActor<ASRNetEnemyMoveObserver>(
		ASRNetEnemyMoveObserver::StaticClass(), FTransform::Identity, SpawnParams))
	{
		UE_LOG(LogAetherwakeEmpires, Warning, TEXT("Moving enemy co-op observer spawned on the client."));
	}
	if (bBossObserver && World->SpawnActor<ASRNetBossObserver>(
		ASRNetBossObserver::StaticClass(), FTransform::Identity, SpawnParams))
	{
		UE_LOG(LogAetherwakeEmpires, Warning, TEXT("Boss and co-op scaling observer spawned on the client."));
	}
	if (bCoopScaleObserver && World->SpawnActor<ASRNetCoopScaleObserver>(
		ASRNetCoopScaleObserver::StaticClass(), FTransform::Identity, SpawnParams))
	{
		UE_LOG(LogAetherwakeEmpires, Warning, TEXT("Co-op join and leave scaling observer spawned on the client."));
	}
	if (bSectorFlowObserver && World->SpawnActor<ASRNetSectorFlowObserver>(
		ASRNetSectorFlowObserver::StaticClass(), FTransform::Identity, SpawnParams))
	{
		UE_LOG(LogAetherwakeEmpires, Warning, TEXT("Co-op sector flow observer spawned on the client."));
	}
}
