#include "Tests/SRNetEnemyMarkTest.h"

#include "AI/SREnemyCharacter.h"
#include "AI/SRUtilityBrainComponent.h"
#include "AetherwakeEmpires.h"
#include "Camera/CameraActor.h"
#include "Camera/CameraComponent.h"
#include "Components/CapsuleComponent.h"
#include "Components/PointLightComponent.h"
#include "Components/PrimitiveComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Cover/SRCoverActor.h"
#include "Cover/SRCoverComponent.h"
#include "Cover/SRCoverTypes.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/HUD.h"
#include "GameFramework/PlayerController.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformMisc.h"
#include "Misc/CommandLine.h"
#include "UnrealClient.h"
#include "Kismet/GameplayStatics.h"
#include "Kismet/KismetSystemLibrary.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Net/UnrealNetwork.h"
#include "Player/SRMarineCharacter.h"
#include "Station/SRStationGenerator.h"
#include "Tests/SRStationImpactCheck.h"
#include "Tests/SRTestWeapons.h"
#include "Weapons/SRImpactEffect.h"
#include "Weapons/SRTracer.h"
#include "Weapons/SRWeaponBase.h"

namespace
{
	// The player bolt leaves from the weapon muzzle while the aim trace runs from the eye,
	// so its wall hit sits a few centimeters from the traced point. Keep a safe margin here.
	constexpr float MaxPlayerBulletMarkDistanceCm = 6.0f;
	constexpr float MaxTracerMuzzleDistanceCm = 3.0f;
	constexpr float HostTimeoutSeconds = 90.0f;
	constexpr float ClientTimeoutSeconds = 70.0f;
	constexpr float ClientReadyTimeoutSeconds = 40.0f;

	void RecordNewTracers(UWorld* World, TArray<TWeakObjectPtr<ASRTracer>>& Seen, TArray<FVector>& OutStarts,
		TArray<ASRTracer*>& OutNewTracers)
	{
		if (!World)
		{
			return;
		}
		for (TActorIterator<ASRTracer> It(World); It; ++It)
		{
			ASRTracer* Tracer = *It;
			if (!IsValid(Tracer) || Seen.Contains(Tracer))
			{
				continue;
			}
			Seen.Add(Tracer);
			OutStarts.Add(Tracer->GetTracerStart());
			OutNewTracers.Add(Tracer);
		}
	}

	void ApplySimulatedLink(APlayerController* PC, const TCHAR* LossArg, const TCHAR* LagArg, const TCHAR* Label,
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

	ASRTracer* FindEnemyTracer(const TArray<ASRTracer*>& NewTracers, const FVector& Muzzle)
	{
		if (Muzzle.IsNearlyZero())
		{
			return nullptr;
		}
		for (ASRTracer* Tracer : NewTracers)
		{
			if (IsValid(Tracer) && FVector::Dist(Tracer->GetTracerStart(), Muzzle) <= MaxTracerMuzzleDistanceCm)
			{
				return Tracer;
			}
		}
		return nullptr;
	}

	void PumpTracerCapture(FTracerCapture& Capture, bool& bAttempted, bool bEnabled, AActor* Owner, APlayerController* PC,
		float DeltaSeconds, const TArray<ASRTracer*>& NewTracers, const FVector& Muzzle, const TCHAR* File,
		const TFunction<void(bool, const FString&)>& CheckFn)
	{
		if (!bEnabled)
		{
			return;
		}
		if (!bAttempted)
		{
			if (ASRTracer* Tracer = FindEnemyTracer(NewTracers, Muzzle))
			{
				bAttempted = true;
				Capture.Begin(Owner->GetWorld(), Owner, PC, Tracer, File, CheckFn);
			}
		}
		if (Capture.IsActive())
		{
			Capture.Tick(DeltaSeconds, PC, CheckFn);
		}
	}

	float NearestTracerStartDistance(const TArray<FVector>& Starts, const FVector& Point, FVector& OutNearest)
	{
		float Best = -1.0f;
		OutNearest = FVector::ZeroVector;
		for (const FVector& Start : Starts)
		{
			const float Distance = FVector::Dist(Start, Point);
			if (Best < 0.0f || Distance < Best)
			{
				Best = Distance;
				OutNearest = Start;
			}
		}
		return Best;
	}
}

void FTracerCapture::Begin(UWorld* World, AActor* Owner, APlayerController* LocalPC, ASRTracer* Tracer,
	const FString& InFile, const TFunction<void(bool, const FString&)>& CheckFn)
{
	File = InFile;
	if (!Tracer || !World || !Owner || !LocalPC || !GEngine || !GEngine->GameViewport)
	{
		CheckFn(false, FString::Printf(TEXT("file=%s no windowed game viewport"), *File));
		bActive = false;
		return;
	}
	PinnedTracer = Tracer;
	// Keep the short tracer visible long enough to switch the camera and take the frame.
	Tracer->SetLifeSpan(4.0f);
	bActive = true;
	bRequested = false;
	WarmupTime = 0.0f;
	RequestTime = 0.0f;

	const FVector Start = Tracer->GetTracerStart();
	const FVector End = Tracer->GetTracerEnd();
	const FVector Axis = (End - Start).GetSafeNormal();
	FVector Side = FVector::CrossProduct(FVector::UpVector, Axis).GetSafeNormal();
	if (Side.IsNearlyZero())
	{
		Side = FVector::RightVector;
	}
	const FVector Mid = (Start + End) * 0.5f;
	// Stand beside the shot line, inside the room, so the enemy, weapon, full tracer line
	// and wall impact all show clearly in profile.
	const FVector CamPos = Mid + Side * 205.0f - Axis * 25.0f + FVector(0.0f, 0.0f, 35.0f);
	const FVector LookAt = Mid + FVector(0.0f, 0.0f, 10.0f);
	const FRotator CamRot = (LookAt - CamPos).Rotation();
	if (!Camera.IsValid())
	{
		FActorSpawnParameters Params;
		Params.Owner = Owner;
		Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
		Camera.Reset(World->SpawnActor<ACameraActor>(ACameraActor::StaticClass(), CamPos, CamRot, Params));
	}
	if (Camera.IsValid())
	{
		Camera->SetActorLocationAndRotation(CamPos, CamRot);
		if (UCameraComponent* CameraComp = Camera->GetCameraComponent())
		{
			CameraComp->SetFieldOfView(55.0f);
			CameraComp->PostProcessSettings.bOverride_AutoExposureMinBrightness = true;
			CameraComp->PostProcessSettings.bOverride_AutoExposureMaxBrightness = true;
			CameraComp->PostProcessSettings.AutoExposureMinBrightness = 6.3f;
			CameraComp->PostProcessSettings.AutoExposureMaxBrightness = 6.3f;
			CameraComp->PostProcessBlendWeight = 1.0f;
		}
	}
	if (!Light.IsValid())
	{
		Light.Reset(NewObject<UPointLightComponent>(Owner, TEXT("TracerCaptureLight")));
		Light->SetMobility(EComponentMobility::Movable);
		Light->SetIntensityUnits(ELightUnits::Candelas);
		Light->SetAttenuationRadius(800.0f);
		Light->SetSourceRadius(12.0f);
		Light->SetCastShadows(false);
		Light->RegisterComponent();
	}
	if (Light.IsValid())
	{
		const float Dist = static_cast<float>(FVector::Dist(CamPos, Mid));
		Light->SetWorldLocation(CamPos + FVector(0.0f, 0.0f, 20.0f));
		Light->SetIntensity(0.0007f * Dist * Dist);
		Light->SetVisibility(true);
	}
	if (Camera.IsValid())
	{
		LocalPC->SetViewTarget(Camera.Get());
		if (AHUD* Hud = LocalPC->GetHUD())
		{
			bHudWasShown = Hud->bShowHUD != 0;
			Hud->bShowHUD = false;
		}
	}
}

void FTracerCapture::Tick(float DeltaSeconds, APlayerController* LocalPC,
	const TFunction<void(bool, const FString&)>& CheckFn)
{
	if (!bActive)
	{
		return;
	}
	const FString FullPath = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / File);
	if (!bRequested)
	{
		WarmupTime += DeltaSeconds;
		if (WarmupTime >= 0.10f)
		{
			IFileManager::Get().Delete(*FullPath, false, true, true);
			FScreenshotRequest::RequestScreenshot(FullPath, false, false);
			RequestTime = 0.0f;
			bRequested = true;
		}
		return;
	}
	RequestTime += DeltaSeconds;
	const int64 Bytes = IFileManager::Get().FileSize(*FullPath);
	const bool bRequestDone = !FScreenshotRequest::IsScreenshotRequested();
	if ((bRequestDone && Bytes > 0 && RequestTime >= 0.25f) || RequestTime > 3.0f)
	{
		CheckFn(bRequestDone && Bytes > 0,
			FString::Printf(TEXT("file=%s bytes=%lld camera=%s tracerStart=%s tracerEnd=%s"), *FullPath, Bytes,
				Camera.IsValid() ? *Camera->GetActorLocation().ToCompactString() : TEXT("none"),
				PinnedTracer.IsValid() ? *PinnedTracer->GetTracerStart().ToCompactString() : TEXT("none"),
				PinnedTracer.IsValid() ? *PinnedTracer->GetTracerEnd().ToCompactString() : TEXT("none")));
		Restore(LocalPC);
	}
}

void FTracerCapture::Restore(APlayerController* LocalPC)
{
	if (!bActive)
	{
		return;
	}
	bActive = false;
	if (Light.IsValid())
	{
		Light->SetVisibility(false);
	}
	if (LocalPC)
	{
		if (AHUD* Hud = LocalPC->GetHUD())
		{
			Hud->bShowHUD = bHudWasShown;
		}
		if (APawn* Pawn = LocalPC->GetPawn())
		{
			LocalPC->SetViewTarget(Pawn);
		}
	}
	if (PinnedTracer.IsValid())
	{
		PinnedTracer->SetLifeSpan(0.05f);
	}
	PinnedTracer = nullptr;
	bRequested = false;
}

ASRNetEnemyMarkTest::ASRNetEnemyMarkTest()
{
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.TickInterval = 0.0f;
	bReplicates = true;
	bAlwaysRelevant = true;
	SetReplicates(true);
	bCaptureTracer = FParse::Param(FCommandLine::Get(), TEXT("SRNetEnemyMarkCapture"));
}

void ASRNetEnemyMarkTest::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);
	DOREPLIFETIME(ASRNetEnemyMarkTest, ShotSeq);
	DOREPLIFETIME(ASRNetEnemyMarkTest, ExpectedHitPoint);
	DOREPLIFETIME(ASRNetEnemyMarkTest, ExpectedPlayerHitPoint);
	DOREPLIFETIME(ASRNetEnemyMarkTest, ExpectedCoverHitPoint);
	DOREPLIFETIME(ASRNetEnemyMarkTest, ExpectedClientHitPoint);
	DOREPLIFETIME(ASRNetEnemyMarkTest, ExpectedEnemyMuzzle);
	DOREPLIFETIME(ASRNetEnemyMarkTest, bClientReady);
}

void ASRNetEnemyMarkTest::LogStep(const FString& Step, const FString& Detail)
{
	const FString Line = FString::Printf(TEXT("STEP  %5.2fs  %-24s %s"), TotalTime, *Step, *Detail);
	Results.Add(Line);
	UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[NetEnemyMarkHost] %s"), *Line);
}

void ASRNetEnemyMarkTest::Check(bool bCondition, const FString& Step, const FString& Detail)
{
	++Checks;
	if (!bCondition)
	{
		++Failures;
	}
	const FString Line = FString::Printf(TEXT("%s  %-64s %s"), bCondition ? TEXT("PASS") : TEXT("FAIL"), *Step, *Detail);
	Results.Add(Line);
	if (bCondition)
	{
		UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[NetEnemyMarkHost] %s"), *Line);
	}
	else
	{
		UE_LOG(LogAetherwakeEmpires, Error, TEXT("[NetEnemyMarkHost] %s"), *Line);
	}
}

APlayerController* ASRNetEnemyMarkTest::FindLocalController() const
{
	UWorld* World = GetWorld();
	if (!World)
	{
		return nullptr;
	}
	for (FConstPlayerControllerIterator It = World->GetPlayerControllerIterator(); It; ++It)
	{
		APlayerController* PC = It->Get();
		if (PC && PC->IsLocalController())
		{
			return PC;
		}
	}
	return nullptr;
}

APlayerController* ASRNetEnemyMarkTest::FindRemoteController() const
{
	UWorld* World = GetWorld();
	if (!World)
	{
		return nullptr;
	}
	for (FConstPlayerControllerIterator It = World->GetPlayerControllerIterator(); It; ++It)
	{
		APlayerController* PC = It->Get();
		if (PC && !PC->IsLocalController())
		{
			return PC;
		}
	}
	return nullptr;
}

bool ASRNetEnemyMarkTest::TraceLine(const FVector& Start, const FVector& End, const AActor* IgnoreA,
	ECollisionChannel Channel, FHitResult& OutHit) const
{
	UWorld* World = GetWorld();
	if (!World)
	{
		return false;
	}
	FCollisionQueryParams Params(SCENE_QUERY_STAT(SRNetEnemyMarkTrace), true, IgnoreA);
	return World->LineTraceSingleByChannel(OutHit, Start, End, Channel, Params);
}

ASRStationImpactTestEnemy* ASRNetEnemyMarkTest::SpawnEnemyAt(const FVector& Location)
{
	UWorld* World = GetWorld();
	if (!World)
	{
		return nullptr;
	}
	FActorSpawnParameters Params;
	Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	ASRStationImpactTestEnemy* NewEnemy = World->SpawnActor<ASRStationImpactTestEnemy>(
		ASRStationImpactTestEnemy::StaticClass(), Location, FRotator::ZeroRotator, Params);
	if (!NewEnemy)
	{
		return nullptr;
	}
	NewEnemy->SetEnemyArchetype(ESREnemyArchetype::AlienTrooper);
	NewEnemy->BaseAimErrorDegrees = 0.0f;
	NewEnemy->ApplyDifficultyMode(NewEnemy->GetAppliedDifficulty());
	NewEnemy->AimErrorDegrees = 0.0f;
	NewEnemy->FireInterval = 5.0f;
	NewEnemy->CurrentAmmo = NewEnemy->MagazineSize;
	NewEnemy->bReloading = false;
	if (USRUtilityBrainComponent* Brain = NewEnemy->GetUtilityBrain())
	{
		Brain->bAutoEvaluate = false;
		Brain->SetComponentTickEnabled(false);
	}
	if (UCharacterMovementComponent* Move = NewEnemy->GetCharacterMovement())
	{
		Move->StopMovementImmediately();
		Move->SetMovementMode(MOVE_None);
	}
	return NewEnemy;
}

bool ASRNetEnemyMarkTest::FindStationWall(const FVector& Eye, FHitResult& OutHit) const
{
	UWorld* World = GetWorld();
	if (!World)
	{
		return false;
	}
	bool bFound = false;
	float BestDistSq = TNumericLimits<float>::Max();
	FHitResult BestHit;
	for (int32 Index = 0; Index < 24; ++Index)
	{
		const FVector Direction = FRotator(0.0f, Index * 15.0f, 0.0f).Vector();
		FHitResult Hit;
		FCollisionQueryParams Params(SCENE_QUERY_STAT(SRNetEnemyMarkWallSearch), true, HostMarine);
		if (!World->LineTraceSingleByChannel(Hit, Eye, Eye + Direction * 4000.0f, ECC_Visibility, Params))
		{
			continue;
		}
		UPrimitiveComponent* Component = Hit.GetComponent();
		AActor* Actor = Hit.GetActor();
		if (!Component || !Actor || Actor->IsA<APawn>() || Actor->IsA<ASRCoverActor>())
		{
			continue;
		}
		const bool bWallTag = Component->ComponentTags.Contains(FName(TEXT("CorporateWall")))
			|| Component->ComponentTags.Contains(FName(TEXT("RustyWall")));
		if (!bWallTag)
		{
			continue;
		}
		const float DistSq = FVector::DistSquared(Eye, Hit.ImpactPoint);
		if (DistSq < BestDistSq)
		{
			BestDistSq = DistSq;
			BestHit = Hit;
			bFound = true;
		}
	}
	if (bFound)
	{
		OutHit = BestHit;
	}
	return bFound;
}

void ASRNetEnemyMarkTest::PublishShot()
{
	ShotSeq = 1;
	ForceNetUpdate();
	UE_LOG(LogAetherwakeEmpires, Warning,
		TEXT("[NetEnemyMarkHost] published shot seq=%d point=%s t=%.3f"),
		ShotSeq, *ExpectedHitPoint.ToCompactString(),
		GetWorld() ? GetWorld()->GetTimeSeconds() : -1.0f);
}

void ASRNetEnemyMarkTest::Finish()
{
	if (bFinished)
	{
		return;
	}
	bFinished = true;
	const FString Summary = FString::Printf(TEXT("RESULT: %s (%d checks, %d failed)"),
		Failures == 0 ? TEXT("PASS") : TEXT("FAIL"), Checks, Failures);
	Results.Add(Summary);
	UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[NetEnemyMarkHost] %s"), *Summary);
	const FString Path = FPaths::ProjectSavedDir() / TEXT("NetEnemyMarkHostReport.txt");
	FFileHelper::SaveStringToFile(FString::Join(Results, TEXT("\n")) + TEXT("\n"), *Path);
}

void ASRNetEnemyMarkTest::ServerClientReady_Implementation()
{
	if (bClientReady)
	{
		return;
	}
	bClientReady = true;
	ForceNetUpdate();
	LogStep(TEXT("client ready received"), TEXT("client station and mark baseline are ready"));
}

void ASRNetEnemyMarkTest::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	if (bFinished)
	{
		return;
	}
	TotalTime += DeltaSeconds;
	StateTime += DeltaSeconds;
	TArray<ASRTracer*> NewTracers;
	RecordNewTracers(GetWorld(), SeenTracers, ObservedTracerStarts, NewTracers);
	PumpTracerCapture(TracerCapture, bCaptureAttempted, bCaptureTracer && HasAuthority(), this, FindLocalController(),
		DeltaSeconds, NewTracers, ExpectedEnemyMuzzle, TEXT("NetEnemyMarkHostTracer.png"),
		[this](bool bOk, const FString& Detail)
		{
			Check(bOk, TEXT("host enemy wall tracer screenshot saved"), Detail);
		});

	// Optional simulated latency and packet loss on the host's link to the client.
	if (!bLinkApplied && GetNetMode() != NM_Client)
	{
		bLinkApplied = true;
		ApplySimulatedLink(FindLocalController(), TEXT("SRHostLoss="), TEXT("SRHostLag="), TEXT("host link"),
			[this](const FString& Step, const FString& Detail) { LogStep(Step, Detail); });
	}

	if (TotalTime > HostTimeoutSeconds)
	{
		Check(false, TEXT("host enemy mark check finishes in time"), TEXT("timeout"));
		if (ShotSeq == 0)
		{
			PublishShot();
		}
		Finish();
		return;
	}

	switch (State)
	{
	case 0: // Wait for both player pawns and the client's ready signal before the first shot.
	{
		APlayerController* LocalPC = FindLocalController();
		APlayerController* RemotePC = FindRemoteController();
		// Give the host test actor the client connection so the client can send its ready call.
		if (RemotePC && HasAuthority() && GetOwner() != RemotePC)
		{
			SetOwner(RemotePC);
			ForceNetUpdate();
		}
		HostMarine = LocalPC ? Cast<ASRMarineCharacter>(LocalPC->GetPawn()) : nullptr;
		ClientMarine = RemotePC ? Cast<ASRMarineCharacter>(RemotePC->GetPawn()) : nullptr;
		if (!HostMarine || !ClientMarine)
		{
			break;
		}
		if (!bPlayersLogged)
		{
			bPlayersLogged = true;
			StateTime = 0.0f;
			LogStep(TEXT("players ready"), FString::Printf(TEXT("host=%s clientPawn=%s hostMarine=%s clientMarine=%s"),
				LocalPC->GetPawn() ? *LocalPC->GetPawn()->GetName() : TEXT("none"),
				RemotePC->GetPawn() ? *RemotePC->GetPawn()->GetName() : TEXT("none"),
				*HostMarine->GetName(), *ClientMarine->GetName()));
		}
		if (!bClientReady)
		{
			break;
		}
		State = 1;
		StateTime = 0.0f;
		break;
	}
	case 1: // Wait for the host station and set up one enemy wall shot.
	{
		ASRStationGenerator* Generator = nullptr;
		for (TActorIterator<ASRStationGenerator> It(GetWorld()); It; ++It)
		{
			Generator = *It;
			break;
		}
		if (!Generator || Generator->GetCoverActors().Num() == 0 || Generator->GetBuiltParts().Num() == 0)
		{
			break;
		}
		if (StateTime < 0.5f)
		{
			break;
		}
		if (UCharacterMovementComponent* Move = HostMarine->GetCharacterMovement())
		{
			Move->StopMovementImmediately();
			Move->SetMovementMode(MOVE_None);
		}
		if (USRCoverComponent* CoverComp = HostMarine->GetCoverComponent())
		{
			CoverComp->ExitCover();
		}
		StartLocation = HostMarine->GetActorLocation();
		FHitResult WallHit;
		const bool bWall = FindStationWall(HostMarine->GetPawnViewLocation(), WallHit);
		if (!bWall)
		{
			Check(false, TEXT("host finds a station wall for the enemy shot"), TEXT("no tagged station wall within 4000 cm"));
			PublishShot();
			Finish();
			return;
		}
		WallActor = WallHit.GetActor();
		WallPoint = WallHit.ImpactPoint;
		WallNormal = WallHit.ImpactNormal.GetSafeNormal();
		WallComponent = WallHit.GetComponent() ? WallHit.GetComponent()->GetName() : TEXT("none");

		// The enemy stands inside the room; the player Marine stands behind the real station wall.
		const FVector MarineLocation = FVector(WallPoint.X, WallPoint.Y, StartLocation.Z) - WallNormal * 100.0f;
		HostMarine->SetActorLocation(MarineLocation, false, nullptr, ETeleportType::TeleportPhysics);
		EnemyLocation = FVector(WallPoint.X, WallPoint.Y, StartLocation.Z) + WallNormal * 160.0f;

		Enemy = SpawnEnemyAt(EnemyLocation);
		const FVector MarineTarget = HostMarine->GetCapsuleComponent()
			? HostMarine->GetCapsuleComponent()->GetComponentLocation() : HostMarine->GetActorLocation();
		FHitResult ExpectedHit;
		const FVector EnemyEye = Enemy ? Enemy->GetActorLocation() + FVector(0.0f, 0.0f, 50.0f) : FVector::ZeroVector;
		const bool bSetupOk = Enemy && TraceLine(EnemyEye, MarineTarget, Enemy, ECC_Pawn, ExpectedHit)
			&& ExpectedHit.GetActor() == WallActor.Get();
		if (bSetupOk)
		{
			ExpectedHitPoint = ExpectedHit.ImpactPoint;
			const ASRBulletMarkPool* Pool = ASRBulletMarkPool::Find(GetWorld());
			MarksBefore = Pool ? Pool->GetLiveMarkCount() : 0;
			HealthBefore = HostMarine->GetHealth();
			ShotsBefore = Enemy->GetShotsFired();
			const FVector FireDirection = (MarineTarget - EnemyEye).GetSafeNormal();
			if (!FireDirection.IsNearlyZero())
			{
				Enemy->SetActorRotation(FRotator(0.0f, FireDirection.Rotation().Yaw, 0.0f));
			}
		}
		Check(bSetupOk, TEXT("host enemy line of fire meets the station wall"),
			FString::Printf(TEXT("enemy=%s wall=%s component=%s wallPoint=%s expectedPoint=%s marine=%s"),
				Enemy ? *Enemy->GetName() : TEXT("none"), *GetNameSafe(WallHit.GetActor()), *WallComponent,
				*WallPoint.ToCompactString(), *ExpectedHitPoint.ToCompactString(), *MarineLocation.ToCompactString()));
		if (!bSetupOk)
		{
			PublishShot();
			Finish();
			return;
		}
		LogStep(TEXT("enemy shot setup"), FString::Printf(TEXT("enemy=%s marine=%s wall=%s expected=%s marksBefore=%d"),
			*Enemy->GetActorLocation().ToCompactString(), *MarineLocation.ToCompactString(), *WallComponent,
			*ExpectedHitPoint.ToCompactString(), MarksBefore));
		State = 2;
		StateTime = 0.0f;
		break;
	}
	case 2: // Let the weapon mount in the enemy's hand, settle into combat, fire, then check the host mark.
	{
		if (!bWallShotArmed)
		{
			if (StateTime < 0.25f)
			{
				break;
			}
			if (Enemy && HostMarine)
			{
				const FVector MarineTarget = HostMarine->GetCapsuleComponent()
					? HostMarine->GetCapsuleComponent()->GetComponentLocation() : HostMarine->GetActorLocation();
				const FVector EnemyEye = Enemy->GetActorLocation() + FVector(0.0f, 0.0f, 50.0f);
				const FVector FireDirection = (MarineTarget - EnemyEye).GetSafeNormal();
				if (!FireDirection.IsNearlyZero())
				{
					Enemy->SetActorRotation(FRotator(0.0f, FireDirection.Rotation().Yaw, 0.0f));
				}
				// Hold the shot until the enemy has switched to its combat stance, so the
				// shot and the captured frame use the same holding pose.
				Enemy->ForceAttackTarget(HostMarine);
				Enemy->DelayAttack(0.5f);
			}
			bWallShotArmed = true;
			StateTime = 0.0f;
			break;
		}
		if (Enemy && !bWallShotReleased)
		{
			if (StateTime < 0.5f)
			{
				break;
			}
			if (HostMarine)
			{
				const FVector MarineTarget = HostMarine->GetCapsuleComponent()
					? HostMarine->GetCapsuleComponent()->GetComponentLocation() : HostMarine->GetActorLocation();
				const FVector EnemyEye = Enemy->GetActorLocation() + FVector(0.0f, 0.0f, 50.0f);
				const FVector FireDirection = (MarineTarget - EnemyEye).GetSafeNormal();
				if (!FireDirection.IsNearlyZero())
				{
					Enemy->SetActorRotation(FRotator(0.0f, FireDirection.Rotation().Yaw, 0.0f));
				}
				ExpectedEnemyMuzzle = Enemy->GetEnemyWeapon()
					? Enemy->GetEnemyWeapon()->GetMuzzleLocation() : FVector::ZeroVector;
			}
			ForceNetUpdate();
			Enemy->AllowOneShotNow();
			bWallShotReleased = true;
			break;
		}
		const ASRBulletMarkPool* Pool = ASRBulletMarkPool::Find(GetWorld());
		const int32 MarksAfter = Pool ? Pool->GetLiveMarkCount() : 0;
		const bool bShotSeen = Enemy && Enemy->GetShotsFired() == ShotsBefore + 1;
		const bool bMarkSeen = MarksAfter > MarksBefore;
		if (!(bShotSeen && bMarkSeen) && StateTime < 3.0f)
		{
			break;
		}
		FVector NewestMark = FVector::ZeroVector;
		const bool bHasNewest = Pool && Pool->GetNewestMarkLocation(NewestMark);
		const float MarkDistance = bHasNewest ? FVector::Dist(NewestMark, ExpectedHitPoint) : -1.0f;
		const float HealthAfter = HostMarine ? HostMarine->GetHealth() : -1.0f;
		Check(bShotSeen, TEXT("host enemy fires one round"),
			FString::Printf(TEXT("shots=%d before=%d ammo=%d/%d"), Enemy ? Enemy->GetShotsFired() : -1, ShotsBefore,
				Enemy ? Enemy->GetCurrentAmmo() : -1, Enemy ? Enemy->GetMagazineSize() : -1));
		Check(Enemy && FMath::IsNearlyEqual(HealthAfter, HealthBefore, 0.01f),
			TEXT("host enemy shot stops on the station wall"),
			FString::Printf(TEXT("targetHealth=%.1f/%.1f wall=%s"), HealthBefore, HealthAfter, *WallComponent));
		Check((MarksAfter - MarksBefore) == 1 && bHasNewest && MarkDistance <= SRBulletMarkToleranceCm,
			TEXT("host sees the enemy gunshot mark on the wall"),
			FString::Printf(TEXT("newMarks=%d newest=%s distance=%.2fcm pool=%d"), MarksAfter - MarksBefore,
				*NewestMark.ToCompactString(), MarkDistance, MarksAfter));
		FVector TracerStart = FVector::ZeroVector;
		const float TracerDistance = NearestTracerStartDistance(ObservedTracerStarts, ExpectedEnemyMuzzle, TracerStart);
		Check(Enemy && Enemy->GetEnemyWeapon() && TracerDistance >= 0.0f && TracerDistance <= MaxTracerMuzzleDistanceCm,
			TEXT("host enemy wall tracer starts at the enemy weapon muzzle"),
			FString::Printf(TEXT("muzzle=%s tracerStart=%s distance=%.2fcm observed=%d"),
				*ExpectedEnemyMuzzle.ToCompactString(), *TracerStart.ToCompactString(), TracerDistance, ObservedTracerStarts.Num()));
		State = 3;
		StateTime = 0.0f;
		break;
	}
	case 3: // Fire one real player projectile at the station wall and check the host mark.
	{
		if (StateTime < 0.25f)
		{
			break;
		}
		// Use the clear firing spot that the enemy just used, away from side geometry.
		if (Enemy)
		{
			Enemy->Destroy();
			Enemy = nullptr;
		}
		const FVector PlayerLocation = FVector(EnemyLocation.X, EnemyLocation.Y, HostMarine->GetActorLocation().Z);
		HostMarine->SetActorLocation(PlayerLocation, false, nullptr, ETeleportType::TeleportPhysics);
		FActorSpawnParameters Params;
		Params.Owner = HostMarine;
		Params.Instigator = HostMarine;
		Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
		PlayerWeapon = GetWorld()->SpawnActor<ASRWeaponBase>(
			ASRTestProjectileWeapon::StaticClass(), HostMarine->GetActorTransform(), Params);
		if (PlayerWeapon)
		{
			SRSetTestSpreadEnabled(PlayerWeapon, false);
			PlayerWeapon->SetEquippedBy(HostMarine);
		}
		const FVector WallRight = FVector::CrossProduct(FVector::UpVector, WallNormal).GetSafeNormal();
		const FVector AimPoint = WallPoint + WallRight * 30.0f + FVector(0.0f, 0.0f, -22.0f);
		const FVector Eye = HostMarine->GetPawnViewLocation();
		const FVector AimDir = (AimPoint - Eye).GetSafeNormal();
		FHitResult PlayerTrace;
		const bool bPlayerSetup = PlayerWeapon && !AimDir.IsNearlyZero()
			&& TraceLine(Eye, AimPoint + AimDir * 25.0f, HostMarine, ECC_Visibility, PlayerTrace)
			&& PlayerTrace.GetActor() && !PlayerTrace.GetActor()->IsA<APawn>()
			&& FVector::Dist(PlayerTrace.ImpactPoint, AimPoint) <= 5.0f
			&& FMath::Abs(FVector::DotProduct(PlayerTrace.ImpactNormal.GetSafeNormal(), WallNormal.GetSafeNormal())) >= 0.9f;
		if (bPlayerSetup)
		{
			ExpectedPlayerHitPoint = PlayerTrace.ImpactPoint;
			const ASRBulletMarkPool* Pool = ASRBulletMarkPool::Find(GetWorld());
			PlayerMarksBefore = Pool ? Pool->GetLiveMarkCount() : 0;
			PlayerHealthBefore = HostMarine->GetHealth();
			PlayerAmmoBefore = PlayerWeapon->GetCurrentAmmo();
			const FRotator AimRotation = (ExpectedPlayerHitPoint - Eye).Rotation();
			PlayerWeapon->StartFire(&AimRotation, true);
			PlayerWeapon->StopFire();
		}
		Check(bPlayerSetup, TEXT("host player shot is aimed at the station wall"),
			FString::Printf(TEXT("weapon=%s ammo=%d marine=%s aimPoint=%s tracePoint=%s hit=%s"),
				PlayerWeapon ? *PlayerWeapon->GetName() : TEXT("none"),
				PlayerWeapon ? PlayerWeapon->GetCurrentAmmo() : -1,
				*PlayerLocation.ToCompactString(), *AimPoint.ToCompactString(), *PlayerTrace.ImpactPoint.ToCompactString(),
				*GetNameSafe(PlayerTrace.GetActor())));
		if (!bPlayerSetup)
		{
			PublishShot();
			Finish();
			return;
		}
		LogStep(TEXT("player shot setup"), FString::Printf(TEXT("weapon=%s expected=%s marksBefore=%d"),
			*PlayerWeapon->GetName(), *ExpectedPlayerHitPoint.ToCompactString(), PlayerMarksBefore));
		State = 4;
		StateTime = 0.0f;
		break;
	}
	case 4: // Wait for the player bolt mark, then publish both hit points.
	{
		const ASRBulletMarkPool* Pool = ASRBulletMarkPool::Find(GetWorld());
		const int32 MarksAfter = Pool ? Pool->GetLiveMarkCount() : 0;
		const bool bAmmoUsed = PlayerWeapon && PlayerWeapon->GetCurrentAmmo() == PlayerAmmoBefore - 1;
		const bool bMarkSeen = MarksAfter > PlayerMarksBefore;
		if (!(bAmmoUsed && bMarkSeen) && StateTime < 3.0f)
		{
			break;
		}
		FVector NewestMark = FVector::ZeroVector;
		const bool bHasNewest = Pool && Pool->GetNewestMarkLocation(NewestMark);
		const float MarkDistance = bHasNewest ? FVector::Dist(NewestMark, ExpectedPlayerHitPoint) : -1.0f;
		const float PlayerHealthAfter = HostMarine ? HostMarine->GetHealth() : -1.0f;
		Check(bAmmoUsed, TEXT("host player fires one round"),
			FString::Printf(TEXT("ammo=%d before=%d weapon=%s"), PlayerWeapon ? PlayerWeapon->GetCurrentAmmo() : -1,
				PlayerAmmoBefore, PlayerWeapon ? *PlayerWeapon->GetName() : TEXT("none")));
		Check(HostMarine && FMath::IsNearlyEqual(PlayerHealthAfter, PlayerHealthBefore, 0.01f),
			TEXT("host player shot stops on the station wall"),
			FString::Printf(TEXT("targetHealth=%.1f/%.1f"), PlayerHealthBefore, PlayerHealthAfter));
		Check((MarksAfter - PlayerMarksBefore) == 1 && bHasNewest && MarkDistance <= MaxPlayerBulletMarkDistanceCm,
			TEXT("host sees the player gunshot mark on the wall"),
			FString::Printf(TEXT("newMarks=%d newest=%s distance=%.2fcm pool=%d"), MarksAfter - PlayerMarksBefore,
				*NewestMark.ToCompactString(), MarkDistance, MarksAfter));
		State = 5;
		StateTime = 0.0f;
		break;
	}
	case 5: // Set up one real enemy shot at a station cover piece.
	{
		if (StateTime < 0.25f)
		{
			break;
		}
		ASRStationGenerator* Generator = nullptr;
		for (TActorIterator<ASRStationGenerator> It(GetWorld()); It; ++It)
		{
			Generator = *It;
			break;
		}
		float BestCoverDistSq = TNumericLimits<float>::Max();
		if (Generator)
		{
			for (ASRCoverActor* Candidate : Generator->GetCoverActors())
			{
				if (!IsValid(Candidate) || Candidate->GetCoverType() != ESRCoverType::High)
				{
					continue;
				}
				const float DistSq = FVector::DistSquared2D(Candidate->GetCoverOrigin(), StartLocation);
				if (DistSq < BestCoverDistSq)
				{
					BestCoverDistSq = DistSq;
					Cover = Candidate;
				}
			}
		}
		bool bCoverSetup = false;
		FVector CoverEnemyLocation = FVector::ZeroVector;
		if (Cover)
		{
			const FVector Origin = Cover->GetCoverOrigin();
			const FVector Normal = Cover->GetCoverNormal().GetSafeNormal();
			const float GroundZ = HostMarine->GetActorLocation().Z;
			const FVector MarineLocation = FVector(Origin.X, Origin.Y, GroundZ)
				- Normal * (Cover->CoverDepth * 0.5f + 90.0f);
			CoverEnemyLocation = FVector(Origin.X, Origin.Y, GroundZ)
				+ Normal * (Cover->CoverDepth * 0.5f + 260.0f);
			HostMarine->SetActorLocation(MarineLocation, false, nullptr, ETeleportType::TeleportPhysics);
			const FVector MarineTarget = HostMarine->GetCapsuleComponent()
				? HostMarine->GetCapsuleComponent()->GetComponentLocation() : HostMarine->GetActorLocation();
			FHitResult ExpectedHit;
			const FVector VirtualEye = CoverEnemyLocation + FVector(0.0f, 0.0f, 50.0f);
			bCoverSetup = TraceLine(VirtualEye, MarineTarget, HostMarine, ECC_Pawn, ExpectedHit)
				&& ExpectedHit.GetActor() == Cover;
			if (bCoverSetup)
			{
				Enemy = SpawnEnemyAt(CoverEnemyLocation);
				if (Enemy)
				{
					const FVector Eye = Enemy->GetActorLocation() + FVector(0.0f, 0.0f, 50.0f);
					FHitResult ActualHit;
					bCoverSetup = TraceLine(Eye, MarineTarget, Enemy, ECC_Pawn, ActualHit)
						&& ActualHit.GetActor() == Cover;
					if (bCoverSetup)
					{
						ExpectedCoverHitPoint = ActualHit.ImpactPoint;
						const ASRBulletMarkPool* Pool = ASRBulletMarkPool::Find(GetWorld());
						CoverMarksBefore = Pool ? Pool->GetLiveMarkCount() : 0;
						CoverHealthBefore = HostMarine->GetHealth();
						CoverShotsBefore = Enemy->GetShotsFired();
						Enemy->ForceAttackTarget(HostMarine);
						Enemy->AllowOneShotNow();
					}
				}
			}
		}
		Check(bCoverSetup, TEXT("host enemy cover line of fire meets the station cover"),
			FString::Printf(TEXT("cover=%s component=%s enemy=%s expected=%s marine=%s"),
				Cover ? *Cover->GetName() : TEXT("none"),
				Cover ? *GetNameSafe(Cover->CoverMesh) : TEXT("none"),
				Enemy ? *Enemy->GetName() : TEXT("none"), *ExpectedCoverHitPoint.ToCompactString(),
				*HostMarine->GetActorLocation().ToCompactString()));
		if (!bCoverSetup)
		{
			PublishShot();
			Finish();
			return;
		}
		LogStep(TEXT("enemy cover shot setup"), FString::Printf(TEXT("enemy=%s marine=%s cover=%s expected=%s marksBefore=%d"),
			*Enemy->GetActorLocation().ToCompactString(), *HostMarine->GetActorLocation().ToCompactString(),
			*Cover->GetName(), *ExpectedCoverHitPoint.ToCompactString(), CoverMarksBefore));
		State = 6;
		StateTime = 0.0f;
		break;
	}
	case 6: // Wait for the enemy cover shot, then check the host cover mark and publish all hit points.
	{
		const ASRBulletMarkPool* Pool = ASRBulletMarkPool::Find(GetWorld());
		const int32 MarksAfter = Pool ? Pool->GetLiveMarkCount() : 0;
		const bool bShotSeen = Enemy && Enemy->GetShotsFired() == CoverShotsBefore + 1;
		const bool bMarkSeen = MarksAfter > CoverMarksBefore;
		if (!(bShotSeen && bMarkSeen) && StateTime < 3.0f)
		{
			break;
		}
		FVector NewestMark = FVector::ZeroVector;
		const bool bHasNewest = Pool && Pool->GetNewestMarkLocation(NewestMark);
		const float MarkDistance = bHasNewest ? FVector::Dist(NewestMark, ExpectedCoverHitPoint) : -1.0f;
		const float HealthAfter = HostMarine ? HostMarine->GetHealth() : -1.0f;
		Check(bShotSeen, TEXT("host enemy cover shot fires one round"),
			FString::Printf(TEXT("shots=%d before=%d ammo=%d/%d"), Enemy ? Enemy->GetShotsFired() : -1, CoverShotsBefore,
				Enemy ? Enemy->GetCurrentAmmo() : -1, Enemy ? Enemy->GetMagazineSize() : -1));
		Check(Enemy && FMath::IsNearlyEqual(HealthAfter, CoverHealthBefore, 0.01f),
			TEXT("host enemy cover shot stops on the station cover"),
			FString::Printf(TEXT("targetHealth=%.1f/%.1f cover=%s"), CoverHealthBefore, HealthAfter,
				Cover ? *Cover->GetName() : TEXT("none")));
		Check((MarksAfter - CoverMarksBefore) == 1 && bHasNewest && MarkDistance <= SRBulletMarkToleranceCm,
			TEXT("host sees the enemy cover gunshot mark"),
			FString::Printf(TEXT("newMarks=%d newest=%s distance=%.2fcm pool=%d"), MarksAfter - CoverMarksBefore,
				*NewestMark.ToCompactString(), MarkDistance, MarksAfter));
		State = 7;
		StateTime = 0.0f;
		break;
	}
	case 7: // Set up one real enemy shot at the client player's Marine behind the station wall.
	{
		if (StateTime < 0.25f)
		{
			break;
		}
		if (Enemy)
		{
			Enemy->Destroy();
			Enemy = nullptr;
		}
		if (!ClientMarine || !WallActor.IsValid())
		{
			Check(false, TEXT("host finds the client player Marine and station wall"),
				FString::Printf(TEXT("clientMarine=%s wall=%s"), *GetNameSafe(ClientMarine), *GetNameSafe(WallActor.Get())));
			PublishShot();
			Finish();
			return;
		}
		if (UCharacterMovementComponent* Move = ClientMarine->GetCharacterMovement())
		{
			Move->StopMovementImmediately();
			Move->SetMovementMode(MOVE_None);
		}
		if (USRCoverComponent* CoverComp = ClientMarine->GetCoverComponent())
		{
			CoverComp->ExitCover();
		}
		const FVector WallTangent = FVector::CrossProduct(FVector::UpVector, WallNormal).GetSafeNormal();
		const FVector ClientPlanePoint = WallPoint + WallTangent * 45.0f;
		const FVector ClientMarineLocation = FVector(ClientPlanePoint.X, ClientPlanePoint.Y, StartLocation.Z)
			- WallNormal * 100.0f;
		const FVector ClientEnemyLocation = FVector(ClientPlanePoint.X, ClientPlanePoint.Y, StartLocation.Z)
			+ WallNormal * 160.0f;
		ClientMarine->SetActorLocation(ClientMarineLocation, false, nullptr, ETeleportType::TeleportPhysics);
		Enemy = SpawnEnemyAt(ClientEnemyLocation);
		const FVector ClientTarget = ClientMarine->GetCapsuleComponent()
			? ClientMarine->GetCapsuleComponent()->GetComponentLocation() : ClientMarine->GetActorLocation();
		const FVector EnemyEye = Enemy ? Enemy->GetActorLocation() + FVector(0.0f, 0.0f, 50.0f) : FVector::ZeroVector;
		FHitResult ExpectedHit;
		const bool bClientSetup = Enemy && TraceLine(EnemyEye, ClientTarget, Enemy, ECC_Pawn, ExpectedHit)
			&& ExpectedHit.GetActor() == WallActor.Get();
		if (bClientSetup)
		{
			ExpectedClientHitPoint = ExpectedHit.ImpactPoint;
			const ASRBulletMarkPool* Pool = ASRBulletMarkPool::Find(GetWorld());
			ClientMarksBefore = Pool ? Pool->GetLiveMarkCount() : 0;
			ClientHealthBefore = ClientMarine->GetHealth();
			ClientShotsBefore = Enemy->GetShotsFired();
			Enemy->ForceAttackTarget(ClientMarine);
			Enemy->AllowOneShotNow();
		}
		Check(bClientSetup, TEXT("host enemy line of fire meets the wall in front of the client player"),
			FString::Printf(TEXT("enemy=%s wall=%s expected=%s clientMarine=%s"),
				Enemy ? *Enemy->GetName() : TEXT("none"), *GetNameSafe(WallActor.Get()),
				*ExpectedClientHitPoint.ToCompactString(), *ClientMarineLocation.ToCompactString()));
		if (!bClientSetup)
		{
			PublishShot();
			Finish();
			return;
		}
		LogStep(TEXT("client player shot setup"), FString::Printf(
			TEXT("enemy=%s clientMarine=%s expected=%s marksBefore=%d"),
			*Enemy->GetActorLocation().ToCompactString(), *ClientMarineLocation.ToCompactString(),
			*ExpectedClientHitPoint.ToCompactString(), ClientMarksBefore));
		State = 8;
		StateTime = 0.0f;
		break;
	}
	case 8: // Wait for the enemy shot at the client player, then publish all hit points.
	{
		const ASRBulletMarkPool* Pool = ASRBulletMarkPool::Find(GetWorld());
		const int32 MarksAfter = Pool ? Pool->GetLiveMarkCount() : 0;
		const bool bShotSeen = Enemy && Enemy->GetShotsFired() == ClientShotsBefore + 1;
		const bool bMarkSeen = MarksAfter > ClientMarksBefore;
		if (!(bShotSeen && bMarkSeen) && StateTime < 3.0f)
		{
			break;
		}
		FVector NewestMark = FVector::ZeroVector;
		const bool bHasNewest = Pool && Pool->GetNewestMarkLocation(NewestMark);
		const float MarkDistance = bHasNewest ? FVector::Dist(NewestMark, ExpectedClientHitPoint) : -1.0f;
		const float HealthAfter = ClientMarine ? ClientMarine->GetHealth() : -1.0f;
		Check(bShotSeen, TEXT("host enemy targeting client player fires one round"),
			FString::Printf(TEXT("shots=%d before=%d ammo=%d/%d"), Enemy ? Enemy->GetShotsFired() : -1, ClientShotsBefore,
				Enemy ? Enemy->GetCurrentAmmo() : -1, Enemy ? Enemy->GetMagazineSize() : -1));
		Check(ClientMarine && FMath::IsNearlyEqual(HealthAfter, ClientHealthBefore, 0.01f),
			TEXT("host enemy shot at client player stops on the station wall"),
			FString::Printf(TEXT("clientHealth=%.1f/%.1f wall=%s"), ClientHealthBefore, HealthAfter, *WallComponent));
		Check((MarksAfter - ClientMarksBefore) == 1 && bHasNewest && MarkDistance <= SRBulletMarkToleranceCm,
			TEXT("host sees the enemy mark from the shot at the client player"),
			FString::Printf(TEXT("newMarks=%d newest=%s distance=%.2fcm pool=%d"), MarksAfter - ClientMarksBefore,
				*NewestMark.ToCompactString(), MarkDistance, MarksAfter));
		PublishShot();
		Finish();
		break;
	}
	default:
		break;
	}
}

ASRNetEnemyMarkObserver::ASRNetEnemyMarkObserver()
{
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.TickInterval = 0.0f;
	bCaptureTracer = FParse::Param(FCommandLine::Get(), TEXT("SRNetEnemyMarkCapture"));
}

void ASRNetEnemyMarkObserver::LogStep(const FString& Step, const FString& Detail)
{
	const FString Line = FString::Printf(TEXT("STEP  %5.2fs  %-24s %s"), TotalTime, *Step, *Detail);
	Results.Add(Line);
	UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[NetEnemyMarkObserve] %s"), *Line);
}

void ASRNetEnemyMarkObserver::Check(bool bCondition, const FString& Step, const FString& Detail)
{
	++Checks;
	if (!bCondition)
	{
		++Failures;
	}
	const FString Line = FString::Printf(TEXT("%s  %-64s %s"), bCondition ? TEXT("PASS") : TEXT("FAIL"), *Step, *Detail);
	Results.Add(Line);
	if (bCondition)
	{
		UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[NetEnemyMarkObserve] %s"), *Line);
	}
	else
	{
		UE_LOG(LogAetherwakeEmpires, Error, TEXT("[NetEnemyMarkObserve] %s"), *Line);
	}
}

void ASRNetEnemyMarkObserver::Finish()
{
	if (bFinished)
	{
		return;
	}
	bFinished = true;
	const FString Summary = FString::Printf(TEXT("RESULT: %s (%d checks, %d failed)"),
		Failures == 0 ? TEXT("PASS") : TEXT("FAIL"), Checks, Failures);
	Results.Add(Summary);
	UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[NetEnemyMarkObserve] %s"), *Summary);
	const FString Path = FPaths::ProjectSavedDir() / TEXT("NetEnemyMarkClientReport.txt");
	FFileHelper::SaveStringToFile(FString::Join(Results, TEXT("\n")) + TEXT("\n"), *Path);
	if (APlayerController* PC = UGameplayStatics::GetPlayerController(this, 0))
	{
		UKismetSystemLibrary::QuitGame(this, PC, EQuitPreference::Quit, false);
	}
}

void ASRNetEnemyMarkObserver::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	if (bFinished)
	{
		return;
	}
	TotalTime += DeltaSeconds;
	TArray<ASRTracer*> NewTracers;
	RecordNewTracers(GetWorld(), SeenTracers, ObservedTracerStarts, NewTracers);
	for (TActorIterator<ASREnemyCharacter> It(GetWorld()); It; ++It)
	{
		ASREnemyCharacter* Enemy = *It;
		if (!IsValid(Enemy) || !Enemy->HasRiggedEnemyMesh() || !Enemy->GetEnemySkeletalMesh()
			|| !Enemy->GetEnemySkeletalMesh()->IsVisible() || !Enemy->GetEnemyWeapon())
		{
			continue;
		}
		const USkeletalMesh* SkinnedMesh = Enemy->GetEnemySkeletalMesh()->GetSkeletalMeshAsset();
		ASRWeaponBase* Weapon = Enemy->GetEnemyWeapon();
		const bool bWeaponAttached = Weapon->GetRootComponent() && Weapon->GetRootComponent()->GetAttachParent() != nullptr;
		if (!bClientEnemySeen)
		{
			bClientEnemySeen = true;
			ClientEnemyDetail = FString::Printf(TEXT("enemy=%s archetype=%d mesh=%s visible=1 weapon=%s catalog=%s attached=%d actor=%s"),
				*Enemy->GetName(), static_cast<int32>(Enemy->GetEnemyArchetype()),
				SkinnedMesh ? *SkinnedMesh->GetName() : TEXT("none"), *Weapon->GetName(),
				*Weapon->GetCatalogWeaponId().ToString(), bWeaponAttached ? 1 : 0,
				*Enemy->GetActorLocation().ToCompactString());
		}
		if (HostTest && !HostTest->GetExpectedEnemyMuzzle().IsNearlyZero())
		{
			const float MuzzleDistance = FVector::Dist(Weapon->GetMuzzleLocation(), HostTest->GetExpectedEnemyMuzzle());
			if (ClosestClientEnemyMuzzleCm < 0.0f || MuzzleDistance < ClosestClientEnemyMuzzleCm)
			{
				ClosestClientEnemyMuzzleCm = MuzzleDistance;
			}
		}
	}
	APlayerController* LocalPC = UGameplayStatics::GetPlayerController(this, 0);
	PumpTracerCapture(TracerCapture, bCaptureAttempted, bCaptureTracer, this, LocalPC, DeltaSeconds, NewTracers,
		HostTest ? HostTest->GetExpectedEnemyMuzzle() : FVector::ZeroVector, TEXT("NetEnemyMarkClientTracer.png"),
		[this](bool bOk, const FString& Detail)
		{
			Check(bOk, TEXT("client enemy wall tracer screenshot saved"), Detail);
		});
	if (TracerCapture.IsActive())
	{
		return;
	}

	// Optional simulated latency and packet loss on the client's link.
	if (!bLinkApplied && GetNetMode() == NM_Client)
	{
		bLinkApplied = true;
		ApplySimulatedLink(LocalPC, TEXT("SRLoss="), TEXT("SRLag="), TEXT("client link"),
			[this](const FString& Step, const FString& Detail) { LogStep(Step, Detail); });
	}

	if (TotalTime > ClientTimeoutSeconds)
	{
		Check(false, TEXT("client enemy mark check finishes in time"), TEXT("timeout"));
		Finish();
		return;
	}

	if (!HostTest)
	{
		for (TActorIterator<ASRNetEnemyMarkTest> It(GetWorld()); It; ++It)
		{
			HostTest = *It;
			break;
		}
	}
	if (!HostTest)
	{
		return;
	}

	if (!bSentReady)
	{
		ASRStationGenerator* Generator = nullptr;
		for (TActorIterator<ASRStationGenerator> It(GetWorld()); It; ++It)
		{
			Generator = *It;
			break;
		}
		// Client cover actors replicate on their own; the generator's rebuilt collision parts are
		// the shared geometry that the bullet mark trace needs on this machine.
		if (!Generator || Generator->GetBuiltParts().Num() == 0)
		{
			ReadyWaitTime += DeltaSeconds;
			if (ReadyWaitTime > ClientReadyTimeoutSeconds)
			{
				Check(false, TEXT("client station is ready before the enemy shot"), TEXT("no replicated station geometry"));
				Finish();
			}
			return;
		}
		const ASRBulletMarkPool* Pool = ASRBulletMarkPool::Find(GetWorld());
		BaselineMarks = Pool ? Pool->GetLiveMarkCount() : 0;
		bSentReady = true;
		LogStep(TEXT("client ready"), FString::Printf(TEXT("stationParts=%d baselineMarks=%d hostTest=%s"),
			Generator->GetBuiltParts().Num(), BaselineMarks, *HostTest->GetName()));
		return;
	}

	if (!HostTest->HasClientReady())
	{
		ReadySendRetryTime -= DeltaSeconds;
		if (ReadySendRetryTime <= 0.0f && HostTest->GetNetConnection())
		{
			ReadySendRetryTime = 0.5f;
			HostTest->ServerClientReady();
			LogStep(TEXT("client ready sent"), FString::Printf(TEXT("baselineMarks=%d"), BaselineMarks));
		}
		return;
	}

	if (HostTest->GetShotSeq() <= 0)
	{
		return;
	}
	if (ExpectedShotSeq <= 0)
	{
		ExpectedShotSeq = HostTest->GetShotSeq();
		ExpectedHitPoint = HostTest->GetExpectedHitPoint();
		ExpectedPlayerHitPoint = HostTest->GetExpectedPlayerHitPoint();
		ExpectedCoverHitPoint = HostTest->GetExpectedCoverHitPoint();
		ExpectedClientHitPoint = HostTest->GetExpectedClientHitPoint();
		ExpectedEnemyMuzzle = HostTest->GetExpectedEnemyMuzzle();
		LogStep(TEXT("shot published"), FString::Printf(
			TEXT("seq=%d enemyWall=%s enemyCover=%s clientPlayerWall=%s playerWall=%s"),
			ExpectedShotSeq, *ExpectedHitPoint.ToCompactString(), *ExpectedCoverHitPoint.ToCompactString(),
			*ExpectedClientHitPoint.ToCompactString(), *ExpectedPlayerHitPoint.ToCompactString()));
	}

	const ASRBulletMarkPool* Pool = ASRBulletMarkPool::Find(GetWorld());
	const int32 LiveMarks = Pool ? Pool->GetLiveMarkCount() : 0;
	if (LiveMarks < BaselineMarks + 4 && TotalTime < ClientTimeoutSeconds - 1.0f)
	{
		return;
	}
	TArray<FVector> LiveLocations;
	if (Pool)
	{
		Pool->GetLiveMarkLocations(LiveLocations);
	}
	auto NearestDistance = [&LiveLocations](const FVector& Point)
	{
		float Best = -1.0f;
		for (const FVector& Live : LiveLocations)
		{
			const float Distance = FVector::Dist(Live, Point);
			Best = Best < 0.0f ? Distance : FMath::Min(Best, Distance);
		}
		return Best;
	};
	const float EnemyDistance = NearestDistance(ExpectedHitPoint);
	const float CoverDistance = NearestDistance(ExpectedCoverHitPoint);
	const float PlayerDistance = NearestDistance(ExpectedPlayerHitPoint);
	const float ClientDistance = NearestDistance(ExpectedClientHitPoint);
	Check(Pool != nullptr && LiveMarks >= BaselineMarks + 4, TEXT("client receives all four gunshot marks"),
		FString::Printf(TEXT("baseline=%d live=%d pool=%s"), BaselineMarks, LiveMarks, Pool ? *Pool->GetName() : TEXT("none")));
	Check(EnemyDistance >= 0.0f && EnemyDistance <= SRBulletMarkToleranceCm,
		TEXT("client enemy wall mark sits on the station wall hit point"),
		FString::Printf(TEXT("expectedPoint=%s distance=%.2fcm live=%d"),
			*ExpectedHitPoint.ToCompactString(), EnemyDistance, LiveMarks));
	Check(CoverDistance >= 0.0f && CoverDistance <= SRBulletMarkToleranceCm,
		TEXT("client enemy cover mark sits on the station cover hit point"),
		FString::Printf(TEXT("expectedPoint=%s distance=%.2fcm live=%d"),
			*ExpectedCoverHitPoint.ToCompactString(), CoverDistance, LiveMarks));
	Check(PlayerDistance >= 0.0f && PlayerDistance <= MaxPlayerBulletMarkDistanceCm,
		TEXT("client player mark sits on the station wall hit point"),
		FString::Printf(TEXT("expectedPoint=%s distance=%.2fcm live=%d"),
			*ExpectedPlayerHitPoint.ToCompactString(), PlayerDistance, LiveMarks));
	Check(ClientDistance >= 0.0f && ClientDistance <= SRBulletMarkToleranceCm,
		TEXT("client receives the mark from the enemy shot at the client player"),
		FString::Printf(TEXT("expectedPoint=%s distance=%.2fcm live=%d"),
			*ExpectedClientHitPoint.ToCompactString(), ClientDistance, LiveMarks));
	Check(bClientEnemySeen, TEXT("client sees the replicated enemy model"),
		FString::Printf(TEXT("%s closestMuzzle=%.2fcm"), *ClientEnemyDetail, ClosestClientEnemyMuzzleCm));
	const bool bHasFirstTracer = ObservedTracerStarts.Num() > 0;
	const FVector FirstTracerStart = bHasFirstTracer ? ObservedTracerStarts[0] : FVector::ZeroVector;
	const float FirstTracerMuzzleDistance = (bHasFirstTracer && !ExpectedEnemyMuzzle.IsNearlyZero())
		? FVector::Dist(FirstTracerStart, ExpectedEnemyMuzzle) : -1.0f;
	Check(FirstTracerMuzzleDistance >= 0.0f && FirstTracerMuzzleDistance <= MaxTracerMuzzleDistanceCm,
		TEXT("client enemy muzzle arrives as the first tracer start"),
		FString::Printf(TEXT("muzzle=%s firstTracerStart=%s distance=%.2fcm observed=%d"),
			*ExpectedEnemyMuzzle.ToCompactString(), *FirstTracerStart.ToCompactString(), FirstTracerMuzzleDistance,
			ObservedTracerStarts.Num()));
	FVector TracerStart = FVector::ZeroVector;
	const float TracerDistance = NearestTracerStartDistance(ObservedTracerStarts, ExpectedEnemyMuzzle, TracerStart);
	Check(TracerDistance >= 0.0f && TracerDistance <= MaxTracerMuzzleDistanceCm,
		TEXT("client enemy wall tracer starts at the enemy weapon muzzle"),
		FString::Printf(TEXT("muzzle=%s tracerStart=%s distance=%.2fcm observed=%d"),
			*ExpectedEnemyMuzzle.ToCompactString(), *TracerStart.ToCompactString(), TracerDistance, ObservedTracerStarts.Num()));
	Finish();
}
