#include "Tests/SRStationCoverNetTest.h"

#include "AetherwakeEmpires.h"
#include "Components/CapsuleComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Cover/SRCoverActor.h"
#include "Cover/SRCoverComponent.h"
#include "Cover/SRCoverTypes.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerController.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Net/UnrealNetwork.h"
#include "Player/SRMarineCharacter.h"
#include "Station/SRStationGenerator.h"
#include "Station/SRStationLayout.h"
#include "SRTunables.h"
#include "Tests/SRNetTestSwitch.h"
#include "Tests/SRStationCoverRecord.h"

namespace
{
	constexpr int32 CoverTestSeed = 100;
	constexpr float CoverHostTimeoutSeconds = 130.0f;
	constexpr float CoverRemoteEnterWaitSeconds = 75.0f;
	constexpr float CoverRemoteLowWaitSeconds = 45.0f;
	constexpr float CoverRemoteCorpWaitSeconds = 45.0f;
	constexpr float CoverHostAsideSideCm = 200.0f;
	constexpr float CoverHostAsideBackCm = 200.0f;
	// Time the server copy must be sampled at the Bridge wall before the hold and stand-back
	// checks are reported, or less when the copy leaves the wall first.
	constexpr float CoverBridgeSettleSeconds = 0.30f;
}

ASRStationCoverNetTest::ASRStationCoverNetTest()
{
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.TickInterval = 0.0f;
	bReplicates = true;
	bAlwaysRelevant = true;
}

void ASRStationCoverNetTest::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);
	DOREPLIFETIME(ASRStationCoverNetTest, CoverSignature);
	DOREPLIFETIME(ASRStationCoverNetTest, CorporateCoverSignature);
	DOREPLIFETIME(ASRStationCoverNetTest, HostPawnLocation);
	DOREPLIFETIME(ASRStationCoverNetTest, ClientMoveLocation);
	DOREPLIFETIME(ASRStationCoverNetTest, ClientMoveSeq);
}

void ASRStationCoverNetTest::BeginPlay()
{
	Super::BeginPlay();
	UE_LOG(LogAetherwakeEmpires, Warning,
		TEXT("[StationCoverHost] station cover co-op test starting, waiting for the client."));
}

APlayerController* ASRStationCoverNetTest::FindLocalController() const
{
	UWorld* World = GetWorld();
	if (!World)
	{
		return nullptr;
	}
	for (FConstPlayerControllerIterator It = World->GetPlayerControllerIterator(); It; ++It)
	{
		APlayerController* PC = It->Get();
		if (PC && PC->IsLocalController() && PC->GetLocalPlayer() != nullptr)
		{
			return PC;
		}
	}
	return nullptr;
}

APlayerController* ASRStationCoverNetTest::FindRemoteController() const
{
	UWorld* World = GetWorld();
	if (!World)
	{
		return nullptr;
	}
	for (FConstPlayerControllerIterator It = World->GetPlayerControllerIterator(); It; ++It)
	{
		APlayerController* PC = It->Get();
		if (PC && !PC->IsLocalController() && PC->GetPawn() != nullptr)
		{
			return PC;
		}
	}
	return nullptr;
}

ASRStationGenerator* ASRStationCoverNetTest::FindMapGenerator() const
{
	UWorld* World = GetWorld();
	if (!World)
	{
		return nullptr;
	}
	for (TActorIterator<ASRStationGenerator> It(World); It; ++It)
	{
		if (!It->IsCorporate() && It->GetBuiltSeed() == CoverTestSeed && It->GetCoverActors().Num() > 0)
		{
			return *It;
		}
	}
	return nullptr;
}

bool ASRStationCoverNetTest::IsInBridgeRoom(const FVector& Location) const
{
	if (!Generator)
	{
		return false;
	}
	const SRStation::FLayout Layout = SRStation::GenerateLayout(CoverTestSeed);
	const int32 BridgeIndex = Layout.FindRoom(SRStation::ERoomRole::Bridge);
	if (!Layout.Rooms.IsValidIndex(BridgeIndex))
	{
		return false;
	}
	const FTransform Xf = Generator->GetActorTransform();
	const FVector A = Xf.TransformPosition(SRStation::WorldMin(Layout.Rooms[BridgeIndex].Cells));
	const FVector B = Xf.TransformPosition(SRStation::WorldMax(Layout.Rooms[BridgeIndex].Cells));
	return Location.X >= FMath::Min(A.X, B.X) && Location.X <= FMath::Max(A.X, B.X)
		&& Location.Y >= FMath::Min(A.Y, B.Y) && Location.Y <= FMath::Max(A.Y, B.Y);
}

bool ASRStationCoverNetTest::StepHostAside(ASRMarineCharacter* HostMarine, const FVector& CoverLocation, FString& OutDetail)
{
	UWorld* World = GetWorld();
	if (!World || !HostMarine)
	{
		OutDetail = TEXT("no host Marine");
		return false;
	}
	const FVector Start = HostMarine->GetActorLocation();
	const FVector ToCover = (CoverLocation - Start).GetSafeNormal2D();
	const FVector Right(-ToCover.Y, ToCover.X, 0.0f);
	// Both players share one PlayerStart. Move the host off the line to the cover, to the side
	// first and then back along the approach, to the first spot that fits the capsule.
	const FVector Offsets[] = {
		Right * CoverHostAsideSideCm,
		-Right * CoverHostAsideSideCm,
		Right * (CoverHostAsideSideCm * 0.8f) - ToCover * (CoverHostAsideBackCm * 0.7f),
		-Right * (CoverHostAsideSideCm * 0.8f) - ToCover * (CoverHostAsideBackCm * 0.7f),
		-ToCover * CoverHostAsideBackCm
	};
	const UCapsuleComponent* Capsule = HostMarine->GetCapsuleComponent();
	const float Radius = Capsule ? Capsule->GetScaledCapsuleRadius() : 45.0f;
	const float HalfHeight = Capsule ? Capsule->GetScaledCapsuleHalfHeight() : 96.0f;
	FCollisionQueryParams Params(SCENE_QUERY_STAT(SRStationCoverHostAside), false, HostMarine);
	for (const FVector& Offset : Offsets)
	{
		const FVector Candidate = Start + Offset;
		if (World->OverlapBlockingTestByChannel(Candidate, FQuat::Identity, ECC_Pawn,
			FCollisionShape::MakeCapsule(Radius, HalfHeight), Params))
		{
			continue;
		}
		if (UCharacterMovementComponent* Move = HostMarine->GetCharacterMovement())
		{
			Move->StopMovementImmediately();
		}
		HostMarine->SetActorLocation(Candidate, false, nullptr, ETeleportType::TeleportPhysics);
		OutDetail = FString::Printf(TEXT("from=(%.0f,%.0f) to=(%.0f,%.0f) moved %.0f cm"),
			Start.X, Start.Y, HostMarine->GetActorLocation().X, HostMarine->GetActorLocation().Y,
			FVector::Dist2D(HostMarine->GetActorLocation(), Start));
		return FVector::Dist2D(HostMarine->GetActorLocation(), Start) > 100.0f;
	}
	OutDetail = FString::Printf(TEXT("no free spot around (%.0f,%.0f)"), Start.X, Start.Y);
	return false;
}

bool ASRStationCoverNetTest::BuildCorporateStation(FString& OutDetail)
{
	UWorld* World = GetWorld();
	if (!World)
	{
		OutDetail = TEXT("no world");
		return false;
	}
	// Keep the corporate station 300 m from the map station: at the same place its clean
	// panels and cover pieces would overlap the derelict station. Its cover pieces are made
	// always relevant so they cross the link from that far away.
	FActorSpawnParameters SpawnParams;
	SpawnParams.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	CorporateGenerator = World->SpawnActor<ASRStationGenerator>(ASRStationGenerator::StaticClass(),
		FTransform(FRotator::ZeroRotator, FVector(0.0f, 30000.0f, 0.0f)), SpawnParams);
	if (!CorporateGenerator)
	{
		OutDetail = TEXT("corporate station spawn failed");
		return false;
	}
	CorporateGenerator->bCorporate = true;
	CorporateGenerator->bBuildOnBeginPlay = false;
	CorporateGenerator->BuildLayout(SRStation::GenerateLayout(CoverTestSeed));
	for (ASRCoverActor* Cover : CorporateGenerator->GetCoverActors())
	{
		if (Cover)
		{
			Cover->bAlwaysRelevant = true;
		}
	}

	int32 Valid = 0;
	int32 LiveMesh = 0;
	int32 Tinted = 0;
	FString TintSample;
	FString TintFailDetail;
	for (ASRCoverActor* Cover : CorporateGenerator->GetCoverActors())
	{
		if (!IsValid(Cover))
		{
			continue;
		}
		++Valid;
		const bool bMeshLive = Cover->GetRootComponent() && Cover->GetRootComponent()->IsRegistered()
			&& Cover->CoverMesh && Cover->CoverMesh->IsRegistered() && !Cover->CoverMesh->IsBeingDestroyed();
		LiveMesh += bMeshLive ? 1 : 0;
		FString Detail;
		if (SRStationCoverRecord::MatchesStationCoverTint(Cover, Detail, true))
		{
			++Tinted;
			if (TintSample.IsEmpty())
			{
				TintSample = Detail;
			}
		}
		else if (TintFailDetail.IsEmpty())
		{
			TintFailDetail = FString::Printf(TEXT("%s at (%.0f,%.0f): %s"), *Cover->GetName(),
				Cover->GetActorLocation().X, Cover->GetActorLocation().Y, *Detail);
		}
	}
	CorporatePieceCount = Valid;
	CorporateCoverSignature = SRStationCoverRecord::BuildSignature(World, CorporateGenerator, nullptr);
	UE_LOG(LogAetherwakeEmpires, Warning,
		TEXT("[StationCoverHost] corporate station at (%.0f,%.0f): %d cover pieces, %d carry the corporate cover tint."),
		CorporateGenerator->GetActorLocation().X, CorporateGenerator->GetActorLocation().Y, Valid, Tinted);
	const bool bOk = Valid > 0 && LiveMesh == Valid && Tinted == Valid;
	OutDetail = bOk
		? FString::Printf(TEXT("covers=%d liveMesh=%d %d/%d pieces: %s"), Valid, LiveMesh, Tinted, Valid, *TintSample)
		: FString::Printf(TEXT("covers=%d liveMesh=%d %d/%d tinted; first bad piece: %s"), Valid, LiveMesh, Tinted, Valid, *TintFailDetail);
	return bOk;
}

void ASRStationCoverNetTest::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	if (bFinished || !HasAuthority())
	{
		return;
	}
	TotalTime += DeltaSeconds;
	if (TotalTime > CoverHostTimeoutSeconds)
	{
		Check(false, TEXT("station cover co-op host check completes"), TEXT("timeout after 130 s"));
		Finish();
		return;
	}

	if (!bSent)
	{
		Generator = FindMapGenerator();
		APlayerController* RemotePC = FindRemoteController();
		APlayerController* LocalPC = FindLocalController();
		ASRMarineCharacter* HostMarine = LocalPC ? Cast<ASRMarineCharacter>(LocalPC->GetPawn()) : nullptr;
		if (!Generator || !RemotePC || !HostMarine)
		{
			return;
		}
		const FVector StartLocation = HostMarine->GetActorLocation();
		MapSpawnLocation = StartLocation;

		// 1) Every station cover piece on the host is a live cover actor with a usable size.
		int32 Valid = 0;
		int32 LiveMesh = 0;
		int32 WithSlots = 0;
		int32 High = 0;
		int32 Low = 0;
		int32 None = 0;
		int32 Tinted = 0;
		FString TintSample;
		FString TintFailDetail;
		for (ASRCoverActor* Cover : Generator->GetCoverActors())
		{
			if (!IsValid(Cover))
			{
				continue;
			}
			++Valid;
			const bool bMeshLive = Cover->GetRootComponent() && Cover->GetRootComponent()->IsRegistered()
				&& Cover->CoverMesh && Cover->CoverMesh->IsRegistered() && !Cover->CoverMesh->IsBeingDestroyed();
			LiveMesh += bMeshLive ? 1 : 0;
			WithSlots += Cover->GetSlotCount() > 0 ? 1 : 0;
			const ESRCoverType Type = Cover->GetCoverType();
			High += Type == ESRCoverType::High ? 1 : 0;
			Low += Type == ESRCoverType::Low ? 1 : 0;
			None += Type == ESRCoverType::None ? 1 : 0;
			FString Detail;
			if (SRStationCoverRecord::MatchesStationCoverTint(Cover, Detail))
			{
				++Tinted;
				if (TintSample.IsEmpty())
				{
					TintSample = Detail;
				}
			}
			else if (TintFailDetail.IsEmpty())
			{
				TintFailDetail = FString::Printf(TEXT("%s at (%.0f,%.0f): %s"), *Cover->GetName(),
					Cover->GetActorLocation().X, Cover->GetActorLocation().Y, *Detail);
			}
		}
		PieceCount = Valid;
		Check(Valid > 0 && Valid == Generator->GetCoverActors().Num() && LiveMesh == Valid && WithSlots == Valid && None == 0,
			TEXT("host station cover count is positive and every piece is a live cover actor"),
			FString::Printf(TEXT("covers=%d high=%d low=%d none=%d liveMesh=%d withSlots=%d"),
				Valid, High, Low, None, LiveMesh, WithSlots));

		Check(Valid > 0 && Tinted == Valid,
			TEXT("host station cover pieces carry the station cover tint"),
			Tinted == Valid && Valid > 0
				? FString::Printf(TEXT("%d/%d pieces: %s"), Tinted, Valid, *TintSample)
				: FString::Printf(TEXT("%d/%d tinted; first bad piece: %s"), Tinted, Valid, *TintFailDetail));

		// 1b) A corporate station at the same seed: every cover piece must carry the corporate
		// cover tint (CorporateSurface and CorporateCover tags on the clean cover material).
		FString CorporateDetail;
		const bool bCorporateCovers = BuildCorporateStation(CorporateDetail);
		Check(bCorporateCovers, TEXT("host corporate station cover pieces carry the corporate cover tint"), CorporateDetail);

		// 2) The Bridge high cover stands ahead of the PlayerStart and faces it.
		BridgeCover = SRStationCoverRecord::FindBridgeHighCover(GetWorld(), Generator, StartLocation);
		if (BridgeCover)
		{
			const FVector Origin = BridgeCover->GetCoverOrigin();
			const FVector Normal = BridgeCover->GetCoverNormal();
			const float Dist2D = FVector::Dist2D(Origin, StartLocation);
			const float FaceToStart = FVector::DotProduct(Normal, (StartLocation - Origin).GetSafeNormal2D());
			Check(BridgeCover->GetCoverType() == ESRCoverType::High && Dist2D > 150.0f && Dist2D < 900.0f && FaceToStart > 0.95f,
				TEXT("host Bridge high cover stands ahead of the PlayerStart"),
				FString::Printf(TEXT("cover=%s pos=(%.0f,%.0f,%.0f) yaw=%.0f type=%d height=%.0f halfWidth=%.0f depth=%.0f distance=%.0f cm faceToStart=%.2f"),
					*BridgeCover->GetName(), Origin.X, Origin.Y, Origin.Z, BridgeCover->GetActorRotation().Yaw,
					static_cast<int32>(BridgeCover->GetCoverType()), BridgeCover->CoverHeight, BridgeCover->CoverHalfWidth,
					BridgeCover->CoverDepth, Dist2D, FaceToStart));
		}
		else
		{
			Check(false, TEXT("host Bridge high cover stands ahead of the PlayerStart"), TEXT("no high cover actor in the station"));
		}

		// 3) Step the host Marine aside so the client player can walk to the cover.
		FString AsideDetail;
		const bool bAside = StepHostAside(HostMarine, BridgeCover ? BridgeCover->GetActorLocation() : StartLocation + FVector(0.0f, 500.0f, 0.0f), AsideDetail);
		HostPawnLocation = HostMarine->GetActorLocation();
		Check(bAside, TEXT("host Marine steps aside so the client can walk to the Bridge high cover"), AsideDetail);

		// 4) Publish every cover piece of the map station and the corporate station to the client.
		CoverSignature = SRStationCoverRecord::BuildSignature(GetWorld(), Generator, BridgeCover);
		ForceNetUpdate();
		bSent = true;
		SendTime = TotalTime;
		UE_LOG(LogAetherwakeEmpires, Warning,
			TEXT("[StationCoverHost] sent %d map station and %d corporate station cover pieces to the client at %.2f s; host Marine moved aside to (%.0f,%.0f)."),
			PieceCount, CorporatePieceCount, TotalTime, HostPawnLocation.X, HostPawnLocation.Y);
		return;
	}

	if (!bRemoteChecked)
	{
		APlayerController* RemotePC = FindRemoteController();
		ASRMarineCharacter* RemoteMarine = RemotePC ? Cast<ASRMarineCharacter>(RemotePC->GetPawn()) : nullptr;
		USRCoverComponent* RemoteCover = RemoteMarine ? RemoteMarine->GetCoverComponent() : nullptr;
		const bool bInBridge = RemoteMarine && RemoteCover && BridgeCover && RemoteCover->IsInCover()
			&& RemoteCover->GetCurrentCover() == BridgeCover;
		if (!bSawBridge && bInBridge)
		{
			const int32 SlotIndex = RemoteCover->GetCurrentSlot().Index;
			const bool bSlotOccupied = BridgeCover->IsSlotOccupied(SlotIndex);
			bSawBridge = true;
			BridgeHighTime = TotalTime;
			Check(bSlotOccupied, TEXT("host sees the client player enter the Bridge high cover"),
				FString::Printf(TEXT("remote=%s inCover=1 cover=%s height=%.0f slot=%d slotOccupied=%d crouching=%d raised=%d remotePos=(%.0f,%.0f)"),
					*RemoteMarine->GetName(), *BridgeCover->GetName(), BridgeCover->CoverHeight, SlotIndex,
					bSlotOccupied ? 1 : 0, RemoteMarine->IsCrouchingForCover() ? 1 : 0,
					RemoteMarine->IsRaisedCoverStanding() ? 1 : 0,
					RemoteMarine->GetActorLocation().X, RemoteMarine->GetActorLocation().Y));
		}
		if (bSawBridge)
		{
			// Bridge tall wall (150 cm): on every tick the server copy is in the Bridge high cover
			// it must hold the raised standing cover hold and stand back from the face by the
			// tall stand-back gap (the same tall-wall hold and stand-back checks as Cover_Wall_D).
			if (bInBridge)
			{
				const FVector FaceCentre = BridgeCover->GetCoverOrigin() + BridgeCover->GetCoverNormal() * (BridgeCover->CoverDepth * 0.5f);
				const FVector MarineLoc = RemoteMarine->GetActorLocation();
				const float FaceDistance = FVector::DotProduct(MarineLoc - FaceCentre, BridgeCover->GetCoverNormal());
				const UCapsuleComponent* RemoteCapsule = RemoteMarine->GetCapsuleComponent();
				const float Radius = RemoteCapsule ? RemoteCapsule->GetScaledCapsuleRadius() : 45.0f;
				const USRTunables& Tune = USRTunables::Get();
				const float Expected = Radius + Tune.CoverSnapOffset + Tune.TallCoverStandBack;
				const float Error = FMath::Abs(FaceDistance - Expected);
				BridgeFaceDistance = FaceDistance;
				BridgeExpectedFace = Expected;
				BridgeFaceErrorMax = BridgeTicks == 0 ? Error : FMath::Max(BridgeFaceErrorMax, Error);
				bBridgeLastRaised = RemoteMarine->IsRaisedCoverStanding();
				bBridgeLastCrouch = RemoteMarine->IsCrouchingForCover();
				++BridgeTicks;
				if (!(bBridgeLastRaised && !bBridgeLastCrouch))
				{
					bBridgeHoldAll = false;
				}
			}
			// Report once the copy has held the wall for the settle time, or after it left the wall.
			const bool bBridgeSettled = !bInBridge || (TotalTime - BridgeHighTime) >= CoverBridgeSettleSeconds;
			if (bBridgeSettled)
			{
				const USRTunables& Tune = USRTunables::Get();
				bRemoteChecked = true;
				RemoteHighTime = TotalTime;
				Check(BridgeTicks >= 2 && bBridgeHoldAll, TEXT("host sees the client hold the raised standing cover hold at the Bridge wall"),
					FString::Printf(TEXT("cover=%s height=%.0f ticks=%d raisedAll=%d lastRaised=%d lastCrouching=%d"),
						*BridgeCover->GetName(), BridgeCover->CoverHeight, BridgeTicks, bBridgeHoldAll ? 1 : 0,
						bBridgeLastRaised ? 1 : 0, bBridgeLastCrouch ? 1 : 0));
				Check(BridgeTicks >= 1 && BridgeFaceErrorMax <= 4.0f, TEXT("host sees the client stand back from the Bridge wall"),
					FString::Printf(TEXT("%.1f cm from the face, expected %.1f cm (45 capsule + %.0f snap gap + %.0f tall stand-back), worst error %.1f cm (limit 4 cm), ticks=%d"),
						BridgeFaceDistance, BridgeExpectedFace, Tune.CoverSnapOffset, Tune.TallCoverStandBack, BridgeFaceErrorMax, BridgeTicks));
			}
			return;
		}
		if (TotalTime - SendTime > CoverRemoteEnterWaitSeconds)
		{
			bRemoteChecked = true;
			Check(false, TEXT("host sees the client player enter the Bridge high cover"),
				FString::Printf(TEXT("timeout; remote pawn=%s inCover=%d cover=%s"),
					RemoteMarine ? *RemoteMarine->GetName() : TEXT("none"),
					RemoteCover && RemoteCover->IsInCover() ? 1 : 0,
					RemoteCover && RemoteCover->GetCurrentCover() ? *RemoteCover->GetCurrentCover()->GetName() : TEXT("none")));
			Check(false, TEXT("host sees the client hold the raised standing cover hold at the Bridge wall"),
				TEXT("the client player did not reach the Bridge high cover"));
			Check(false, TEXT("host sees the client stand back from the Bridge wall"),
				TEXT("the client player did not reach the Bridge high cover"));
			Check(false, TEXT("host sees the client leave the Bridge wall and drop the raised standing hold"),
				TEXT("the client player did not reach the Bridge high cover"));
			Check(false, TEXT("host sees the client player enter the Bridge low cover in the low-ready crouch"),
				TEXT("the client player did not reach the Bridge high cover"));
			Check(false, TEXT("host sees the client player enter the corporate station low cover in the low-ready crouch"),
				TEXT("the client player did not reach the Bridge high cover"));
			Finish();
		}
		return;
	}

	// Second wait: the client leaves the high cover, walks to a Bridge low-cover piece and enters
	// it in the low-ready crouch. Accept any Bridge low cover that the client picks.
	if (!bRemoteLowChecked)
	{
		APlayerController* RemotePC = FindRemoteController();
		ASRMarineCharacter* RemoteMarine = RemotePC ? Cast<ASRMarineCharacter>(RemotePC->GetPawn()) : nullptr;
		USRCoverComponent* RemoteCover = RemoteMarine ? RemoteMarine->GetCoverComponent() : nullptr;
		ASRCoverActor* RemoteActor = RemoteCover && RemoteCover->IsInCover() ? RemoteCover->GetCurrentCover() : nullptr;
		const bool bInLow = RemoteMarine && RemoteCover && RemoteActor && RemoteActor != BridgeCover
			&& RemoteActor->GetCoverType() == ESRCoverType::Low && IsInBridgeRoom(RemoteActor->GetActorLocation());
		// Bridge wall leave: once the server copy has left the Bridge wall, its raised standing
		// hold must drop too.
		if (bSawBridge && RemoteMarine && RemoteCover
			&& !(RemoteCover->IsInCover() && RemoteCover->GetCurrentCover() == BridgeCover))
		{
			bBridgeLeft = true;
			if (!RemoteMarine->IsRaisedCoverStanding() && !RemoteMarine->IsCrouchingForCover())
			{
				bBridgeStanceDropped = true;
			}
		}
		if (bInLow)
		{
			const int32 SlotIndex = RemoteCover->GetCurrentSlot().Index;
			const bool bSlotOccupied = RemoteActor->IsSlotOccupied(SlotIndex);
			const bool bCrouch = RemoteMarine->IsCrouchingForCover();
			bRemoteLowChecked = true;
			RemoteLowTime = TotalTime;
			Check(bBridgeLeft && bBridgeStanceDropped, TEXT("host sees the client leave the Bridge wall and drop the raised standing hold"),
				FString::Printf(TEXT("left the Bridge wall: %s, raised standing hold off after leaving: %s"),
					bBridgeLeft ? TEXT("yes") : TEXT("no"), bBridgeStanceDropped ? TEXT("yes") : TEXT("no")));
			Check(bSlotOccupied && bCrouch, TEXT("host sees the client player enter the Bridge low cover in the low-ready crouch"),
				FString::Printf(TEXT("remote=%s inCover=1 cover=%s type=%d height=%.0f slot=%d slotOccupied=%d crouching=%d remotePos=(%.0f,%.0f)"),
					*RemoteMarine->GetName(), *RemoteActor->GetName(), static_cast<int32>(RemoteActor->GetCoverType()),
					RemoteActor->CoverHeight, SlotIndex, bSlotOccupied ? 1 : 0, bCrouch ? 1 : 0,
					RemoteMarine->GetActorLocation().X, RemoteMarine->GetActorLocation().Y));
			// Stay up for the corporate station low-cover leg in the third wait.
			return;
		}
		if (TotalTime - RemoteHighTime > CoverRemoteLowWaitSeconds)
		{
			bRemoteLowChecked = true;
			Check(false, TEXT("host sees the client leave the Bridge wall and drop the raised standing hold"),
				FString::Printf(TEXT("timeout after %.0f s; left the Bridge wall: %s, hold off after leaving: %s"),
					TotalTime - RemoteHighTime, bBridgeLeft ? TEXT("yes") : TEXT("no"), bBridgeStanceDropped ? TEXT("yes") : TEXT("no")));
			Check(false, TEXT("host sees the client player enter the Bridge low cover in the low-ready crouch"),
				FString::Printf(TEXT("timeout after %.0f s in the high cover; remote pawn=%s inCover=%d cover=%s type=%d crouching=%d"),
					TotalTime - RemoteHighTime, RemoteMarine ? *RemoteMarine->GetName() : TEXT("none"),
					RemoteCover && RemoteCover->IsInCover() ? 1 : 0,
					RemoteActor ? *RemoteActor->GetName() : TEXT("none"),
					RemoteActor ? static_cast<int32>(RemoteActor->GetCoverType()) : -1,
					RemoteMarine && RemoteMarine->IsCrouchingForCover() ? 1 : 0));
			Check(false, TEXT("host sees the client player enter the corporate station low cover in the low-ready crouch"),
				TEXT("the client player did not reach the Bridge low cover"));
			Finish();
		}
		return;
	}

	// Third wait: the client moves to the corporate station, walks to a corporate station
	// low-cover piece and enters it in the low-ready crouch. Accept any corporate low cover
	// that the client picks on the corporate station.
	if (!bRemoteCorpLowChecked)
	{
		APlayerController* RemotePC = FindRemoteController();
		ASRMarineCharacter* RemoteMarine = RemotePC ? Cast<ASRMarineCharacter>(RemotePC->GetPawn()) : nullptr;
		USRCoverComponent* RemoteCover = RemoteMarine ? RemoteMarine->GetCoverComponent() : nullptr;
		if (!RemoteMarine || !RemoteCover)
		{
			return;
		}
		if (!bRemoteLowMoveSent && !RemoteCover->IsInCover())
		{
			// The client leaves the Bridge low cover after its low-ready crouch settle there,
			// then the host moves the client player to the corporate station the same way as
			// the bench check: the host moves its copy and replicates the same place to the client.
			bRemoteLowMoveSent = true;
			if (!Generator || !CorporateGenerator)
			{
				bRemoteCorpLowChecked = true;
				Check(false, TEXT("host sees the client player enter the corporate station low cover in the low-ready crouch"),
					TEXT("no map or corporate station generator"));
				Finish();
				return;
			}
			// Move the client player's server copy to the corporate station the same way as the
			// bench check: the host moves its copy and replicates the same place to the client.
			const FVector Arrival = MapSpawnLocation + (CorporateGenerator->GetActorLocation() - Generator->GetActorLocation());
			const FVector Before = RemoteMarine->GetActorLocation();
			if (RemoteCover->IsInCover())
			{
				RemoteCover->ExitCover();
			}
			if (UCharacterMovementComponent* Move = RemoteMarine->GetCharacterMovement())
			{
				Move->StopMovementImmediately();
			}
			RemoteMarine->SetActorLocation(Arrival, false, nullptr, ETeleportType::TeleportPhysics);
			ClientMoveLocation = Arrival;
			++ClientMoveSeq;
			ForceNetUpdate();
			UE_LOG(LogAetherwakeEmpires, Warning,
				TEXT("[StationCoverHost] move the client to the corporate station at (%.0f,%.0f): remote copy (%.0f,%.0f) -> (%.0f,%.0f), move seq %d."),
				Arrival.X, Arrival.Y, Before.X, Before.Y, RemoteMarine->GetActorLocation().X, RemoteMarine->GetActorLocation().Y, ClientMoveSeq);
		}
		ASRCoverActor* RemoteActor = RemoteCover->IsInCover() ? RemoteCover->GetCurrentCover() : nullptr;
		const bool bCorporatePiece = RemoteActor && CorporateGenerator && CorporateGenerator->GetCoverActors().Contains(RemoteActor);
		const bool bInCorpLow = RemoteActor && RemoteActor != BridgeCover
			&& RemoteActor->GetCoverType() == ESRCoverType::Low && bCorporatePiece;
		if (bInCorpLow)
		{
			const int32 SlotIndex = RemoteCover->GetCurrentSlot().Index;
			const bool bSlotOccupied = RemoteActor->IsSlotOccupied(SlotIndex);
			const bool bCrouch = RemoteMarine->IsCrouchingForCover();
			bRemoteCorpLowChecked = true;
			Check(bSlotOccupied && bCrouch, TEXT("host sees the client player enter the corporate station low cover in the low-ready crouch"),
				FString::Printf(TEXT("remote=%s inCover=1 cover=%s type=%d height=%.0f slot=%d slotOccupied=%d crouching=%d remotePos=(%.0f,%.0f)"),
					*RemoteMarine->GetName(), *RemoteActor->GetName(), static_cast<int32>(RemoteActor->GetCoverType()),
					RemoteActor->CoverHeight, SlotIndex, bSlotOccupied ? 1 : 0, bCrouch ? 1 : 0,
					RemoteMarine->GetActorLocation().X, RemoteMarine->GetActorLocation().Y));
			Finish();
			return;
		}
		if (TotalTime - RemoteLowTime > CoverRemoteCorpWaitSeconds)
		{
			bRemoteCorpLowChecked = true;
			Check(false, TEXT("host sees the client player enter the corporate station low cover in the low-ready crouch"),
				FString::Printf(TEXT("timeout after %.0f s; remote pawn=%s inCover=%d cover=%s type=%d corporatePiece=%d crouching=%d moved=%d remotePos=(%.0f,%.0f)"),
					TotalTime - RemoteLowTime, *RemoteMarine->GetName(), RemoteCover->IsInCover() ? 1 : 0,
					RemoteActor ? *RemoteActor->GetName() : TEXT("none"),
					RemoteActor ? static_cast<int32>(RemoteActor->GetCoverType()) : -1, bCorporatePiece ? 1 : 0,
					RemoteMarine->IsCrouchingForCover() ? 1 : 0, ClientMoveSeq > 0 ? 1 : 0,
					RemoteMarine->GetActorLocation().X, RemoteMarine->GetActorLocation().Y));
			Finish();
		}
	}
}

void ASRStationCoverNetTest::Check(bool bCondition, const FString& Step, const FString& Detail)
{
	++Checks;
	const FString Line = FString::Printf(TEXT("%s  %-66s %s"), bCondition ? TEXT("PASS") : TEXT("FAIL"), *Step, *Detail);
	Results.Add(Line);
	if (bCondition)
	{
		UE_LOG(LogAetherwakeEmpires, Log, TEXT("[StationCoverHost] %s"), *Line);
	}
	else
	{
		++Failures;
		UE_LOG(LogAetherwakeEmpires, Error, TEXT("[StationCoverHost] %s"), *Line);
	}
}

void ASRStationCoverNetTest::Finish()
{
	if (bFinished)
	{
		return;
	}
	bFinished = true;
	const FString Summary = FString::Printf(TEXT("RESULT: %s (%d checks, %d failed)"),
		Failures == 0 ? TEXT("PASS") : TEXT("FAIL"), Checks, Failures);
	Results.Add(Summary);
	UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[StationCoverHost] %s"), *Summary);

	TArray<FString> Lines;
	Lines.Add(SRBuildMarker());
	Lines.Add(FString::Printf(TEXT("station cover pieces: %d"), PieceCount));
	Lines.Add(FString::Printf(TEXT("corporate station cover pieces: %d"), CorporatePieceCount));
	Lines.Append(Results);
	const FString Path = FPaths::ProjectSavedDir() / TEXT("StationCoverSyncHostReport.txt");
	FFileHelper::SaveStringToFile(FString::Join(Lines, TEXT("\n")) + TEXT("\n"), *Path);
	UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[StationCoverHost] report written to %s"), *Path);
	// The host stays up so the client keeps receiving the replicated record; the run script
	// stops the host process after the client has written its report.
	UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[StationCoverHost] host stays up until the client finishes."));
}
