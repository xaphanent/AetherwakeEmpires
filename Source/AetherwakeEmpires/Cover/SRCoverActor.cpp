#include "Cover/SRCoverActor.h"

#include "Components/SceneComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Net/UnrealNetwork.h"
#include "SRTunables.h"
#include "Station/SRStationGenerator.h"
#include "UObject/ConstructorHelpers.h"

ASRCoverActor::ASRCoverActor()
{
	// Tick stays off unless a client cover piece still waits for the look from its generator.
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.bStartWithTickEnabled = false;
	bReplicates = true;

	SceneRoot = CreateDefaultSubobject<USceneComponent>(TEXT("SceneRoot"));
	SetRootComponent(SceneRoot);

	CoverMesh = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("CoverMesh"));
	CoverMesh->SetupAttachment(SceneRoot);

	static ConstructorHelpers::FObjectFinder<UStaticMesh> CubeMesh(TEXT("/Engine/BasicShapes/Cube.Cube"));
	if (CubeMesh.Succeeded())
	{
		CoverMesh->SetStaticMesh(CubeMesh.Object);
	}

	CoverMesh->SetMobility(EComponentMobility::Movable);
	CoverMesh->SetCollisionProfileName(TEXT("BlockAll"));
	CoverMesh->SetCollisionEnabled(ECollisionEnabled::QueryAndPhysics);
	CoverMesh->SetGenerateOverlapEvents(false);
	CoverMesh->SetCastShadow(true);
	CoverMesh->bReceivesDecals = true;
}

void ASRCoverActor::OnConstruction(const FTransform& Transform)
{
	Super::OnConstruction(Transform);
	RebuildCoverMesh();
}

void ASRCoverActor::RebuildCoverMesh()
{
	if (!CoverMesh)
	{
		return;
	}

	// Engine cube is 100 x 100 x 100 cm. X = thickness, Y = width, Z = height.
	// CoverMesh is a child of SceneRoot, so this offset never moves the actor itself.
	CoverMesh->SetRelativeScale3D(FVector(
		FMath::Max(CoverDepth, 5.0f) / 100.0f,
		FMath::Max(CoverHalfWidth * 2.0f, 5.0f) / 100.0f,
		FMath::Max(CoverHeight, 5.0f) / 100.0f));
	CoverMesh->SetRelativeLocation(FVector(0.0f, 0.0f, FMath::Max(CoverHeight * 0.5f, 2.5f)));
}

void ASRCoverActor::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);
	DOREPLIFETIME(ASRCoverActor, SlotOccupants);
	// Station cover actors are spawned at runtime with layout sizes, so the sizes travel to clients.
	DOREPLIFETIME(ASRCoverActor, CoverHeight);
	DOREPLIFETIME(ASRCoverActor, CoverHalfWidth);
	DOREPLIFETIME(ASRCoverActor, CoverDepth);
	DOREPLIFETIME(ASRCoverActor, StationCoverLook);
}

void ASRCoverActor::OnRep_CoverDimensions()
{
	RebuildCoverMesh();
}

void ASRCoverActor::OnRep_StationCoverLook()
{
	// The station generator owns the tint materials. Ask the owner for the look that the host
	// gave this piece, then rebuild the mesh so a piece with default layout size also shows
	// its real blockout on the client.
	// A station spawned at runtime and its cover pieces open their channels together, so the
	// owner copy can still be missing here. Keep the look pending and retry in Tick until the
	// generator is resolved.
	RebuildCoverMesh();
	bStationCoverLookPending = StationCoverLook != StationLookNone;
	if (bStationCoverLookPending)
	{
		ApplyPendingStationCoverLook();
	}
}

void ASRCoverActor::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	if (bStationCoverLookPending)
	{
		ApplyPendingStationCoverLook();
	}
}

void ASRCoverActor::ApplyPendingStationCoverLook()
{
	if (StationCoverLook == StationLookNone)
	{
		bStationCoverLookPending = false;
		SetActorTickEnabled(false);
		return;
	}
	ASRStationGenerator* Generator = Cast<ASRStationGenerator>(GetOwner());
	if (!Generator)
	{
		SetActorTickEnabled(true);
		return;
	}
	Generator->ApplyStationCoverLook(this, StationCoverLook == StationLookCorporate);
	bStationCoverLookPending = false;
	SetActorTickEnabled(false);
}

FVector ASRCoverActor::GetCoverOrigin() const
{
	return GetActorLocation();
}

FVector ASRCoverActor::GetCoverNormal() const
{
	return GetActorForwardVector().GetSafeNormal();
}

FVector ASRCoverActor::GetCoverRight() const
{
	return GetActorRightVector().GetSafeNormal();
}

ESRCoverType ASRCoverActor::GetCoverType() const
{
	const USRTunables& Settings = USRTunables::Get();
	return FSRCoverMath::ClassifyHeight(CoverHeight, Settings.LowCoverMaxHeight, Settings.HighCoverMaxHeight);
}

TArray<FSRCoverSlot> ASRCoverActor::GetSlots() const
{
	return FSRCoverMath::BuildSlots(
		GetCoverOrigin(),
		GetCoverNormal(),
		GetCoverRight(),
		CoverHeight,
		CoverHalfWidth,
		USRTunables::Get().CoverSlotSpacing,
		BodyCentreHeight);
}

FSRCoverSlot ASRCoverActor::GetSlot(int32 Index) const
{
	const TArray<FSRCoverSlot> Slots = GetSlots();
	if (Slots.IsValidIndex(Index))
	{
		return Slots[Index];
	}
	return FSRCoverSlot();
}

int32 ASRCoverActor::GetSlotCount() const
{
	return FSRCoverMath::ComputeSlotCount(CoverHalfWidth, USRTunables::Get().CoverSlotSpacing);
}

int32 ASRCoverActor::FindNearestFreeSlot(const FVector& FromLocation) const
{
	const TArray<FSRCoverSlot> Slots = GetSlots();
	int32 BestIndex = INDEX_NONE;
	float BestDistSq = TNumericLimits<float>::Max();

	for (const FSRCoverSlot& Slot : Slots)
	{
		if (IsSlotOccupied(Slot.Index))
		{
			continue;
		}
		const float DistSq = FVector::DistSquared2D(Slot.WorldLocation, FromLocation);
		if (DistSq < BestDistSq)
		{
			BestDistSq = DistSq;
			BestIndex = Slot.Index;
		}
	}

	return BestIndex;
}

int32 ASRCoverActor::FindNearestSlot(const FVector& FromLocation) const
{
	const TArray<FSRCoverSlot> Slots = GetSlots();
	int32 BestIndex = INDEX_NONE;
	float BestDistSq = TNumericLimits<float>::Max();

	for (const FSRCoverSlot& Slot : Slots)
	{
		const float DistSq = FVector::DistSquared2D(Slot.WorldLocation, FromLocation);
		if (DistSq < BestDistSq)
		{
			BestDistSq = DistSq;
			BestIndex = Slot.Index;
		}
	}

	return BestIndex;
}

bool ASRCoverActor::IsSlotOccupied(int32 Index) const
{
	return SlotOccupants.IsValidIndex(Index) && SlotOccupants[Index] != nullptr;
}

bool ASRCoverActor::ReserveSlot(APawn* Pawn, int32 SlotIndex)
{
	if (!HasAuthority() || !Pawn || SlotIndex < 0)
	{
		return false;
	}

	const int32 Count = GetSlotCount();
	if (SlotIndex >= Count)
	{
		return false;
	}

	if (SlotOccupants.Num() < Count)
	{
		SlotOccupants.SetNum(Count);
	}

	APawn* Current = SlotOccupants[SlotIndex];
	if (Current && Current != Pawn)
	{
		return false;
	}

	SlotOccupants[SlotIndex] = Pawn;
	return true;
}

bool ASRCoverActor::MoveReservation(APawn* Pawn, int32 NewSlot)
{
	if (!HasAuthority() || !Pawn || NewSlot < 0 || NewSlot >= GetSlotCount())
	{
		return false;
	}

	if (IsSlotOccupied(NewSlot) && SlotOccupants[NewSlot] != Pawn)
	{
		return false;
	}

	if (SlotOccupants.Num() < GetSlotCount())
	{
		SlotOccupants.SetNum(GetSlotCount());
	}

	// Release the old slot after the new one is confirmed, so the pawn is never slotless.
	for (TObjectPtr<APawn>& Occupant : SlotOccupants)
	{
		if (Occupant == Pawn)
		{
			Occupant = nullptr;
		}
	}

	SlotOccupants[NewSlot] = Pawn;
	return true;
}

void ASRCoverActor::ReleaseSlot(APawn* Pawn)
{
	if (!HasAuthority() || !Pawn)
	{
		return;
	}

	for (TObjectPtr<APawn>& Occupant : SlotOccupants)
	{
		if (Occupant == Pawn)
		{
			Occupant = nullptr;
		}
	}
}
