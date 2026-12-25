#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "Station/SRStationTypes.h"
#include "SRStationWalkTest.generated.h"

class ASRMarineCharacter;
class ASRProjectile;
class ASRStationGenerator;
class ASRWeaponBase;

/**
 * Walk check for the station map. It finds the generated station and the player pawn that
 * started at the Bridge PlayerStart, asks the navmesh for a Bridge-to-Hangar path, and walks
 * the Marine along that path with real character movement and collision. The report records
 * whether the Marine reached the Hangar, stayed above the floor and stayed inside the station.
 * Start the game on /Game/Maps/L_Station with -SRStationWalkTest.
 */
UCLASS()
class AETHERWAKEEMPIRES_API ASRStationWalkTest : public AActor
{
	GENERATED_BODY()

public:
	ASRStationWalkTest();

	virtual void BeginPlay() override;
	virtual void Tick(float DeltaSeconds) override;

protected:
	void Setup();
	void RunChecksAndFinish();
	void Check(bool bCondition, const FString& Step, const FString& Detail);
	bool IsInsideStation(const FVector& Location) const;
	bool IsInRoom(const SRStation::FRoom& Room, const FVector& Location) const;
	bool IsInCorridor(const SRStation::FCorridor& Corridor, const FVector& Location) const;
	void BeginCorridorWalk();
	void TickCorridor(float DeltaSeconds);
	void OnCorridorBoltSpawned(ASRProjectile* Projectile);
	void OnCorridorBoltHit(ASRProjectile* Projectile, AActor* HitActor, const FVector& HitLocation);
	void StopCorridorFire();

	UPROPERTY()
	TObjectPtr<ASRStationGenerator> Generator;

	UPROPERTY()
	TObjectPtr<ASRMarineCharacter> Marine;

	SRStation::FLayout Layout;
	int32 BridgeIndex = INDEX_NONE;
	int32 HangarIndex = INDEX_NONE;
	int32 MedicalIndex = INDEX_NONE;
	int32 CorridorIndex = INDEX_NONE;
	FVector BridgeCenter = FVector::ZeroVector;
	FVector HangarCenter = FVector::ZeroVector;
	FVector StartLocation = FVector::ZeroVector;
	FVector PlayerStartLocation = FVector::ZeroVector;
	FRotator PlayerStartRotation = FRotator::ZeroRotator;
	TArray<FVector> PathPoints;
	int32 PathIndex = 0;

	TArray<FString> Results;
	int32 Checks = 0;
	int32 Failures = 0;
	bool bSetupDone = false;
	bool bSetupFailed = false;
	bool bWalking = false;
	bool bArrived = false;
	bool bFinished = false;
	bool bSawCorridor = false;
	bool bLeftStation = false;
	bool bStartInBridge = false;
	bool bPathReady = false;
	float StartTime = -1.0f;
	float WalkStartTime = -1.0f;
	float ArrivalTime = -1.0f;
	float LastZ = 0.0f;
	float LowestZ = TNumericLimits<float>::Max();
	float FinalZ = 0.0f;
	float WalkedCm = 0.0f;
	float LastOutsideZ = 0.0f;
	FVector LastPosition = FVector::ZeroVector;
	FVector ArrivalLocation = FVector::ZeroVector;
	int32 OutsideSamples = 0;
	int32 PathPointCount = 0;
	float PathLengthCm = 0.0f;

	// One corridor bolt: where it spawned, where it flew and what it hit.
	struct FCorridorBolt
	{
		TWeakObjectPtr<ASRProjectile> Projectile;
		TWeakObjectPtr<AActor> HitActorPtr;
		FString HitActor = TEXT("none");
		FVector SpawnLocation = FVector::ZeroVector;
		FVector Direction = FVector::ZeroVector;
		FVector LastLocation = FVector::ZeroVector;
		FVector HitLocation = FVector::ZeroVector;
		float AxisDot = 0.0f;
		float TravelCm = 0.0f;
		float MaxLateralCm = 0.0f;
		float DoorCrossingLateralCm = -1.0f;
		float DoorCrossingZ = -1.0f;
		float DoorAlphaAtFire = -1.0f;
		float DoorAlphaAtStop = -1.0f;
		float HitTime = -1.0f;
		int32 AmmoBefore = 0;
		int32 AmmoAfter = 0;
		int32 CorridorSamples = 0;
		int32 CorridorSamplesBeyondDoor = 0;
		int32 FarRoomSamples = 0;
		int32 BadSamples = 0;
		int32 OutsideSamples = 0;
		bool bPassedDoor = false;
		bool bHit = false;
	};

	// Door-to-door corridor walk and two bolts: one at the closed blast door, one at the open door.
	enum class ECorridorPhase : uint8
	{
		None,
		Walk,
		Aim,
		Fire,
		Return,
		WaitOpen,
		AimOpen,
		FireOpen
	};
	ECorridorPhase CorridorPhase = ECorridorPhase::None;

	// Direct blast door passage test: a closed door must stop the Marine capsule,
	// and the door must let it through only after it is fully open.
	enum class EDoorBlockPhase : uint8
	{
		None,
		Open
	};
	EDoorBlockPhase DoorBlockPhase = EDoorBlockPhase::None;
	float DoorBlockStartTime = -1.0f;
	FVector DoorBlockTarget = FVector::ZeroVector;
	void BeginDoorBlockTest();
	void TickDoorBlock(float DeltaSeconds);
	FVector CorridorStart = FVector::ZeroVector;
	FVector CorridorEnd = FVector::ZeroVector;
	FVector CorridorAxis = FVector::ForwardVector;
	FVector CorridorMin = FVector::ZeroVector;
	FVector CorridorMax = FVector::ZeroVector;
	FVector BlastDoorCenter = FVector::ZeroVector;
	float BlastDoorBridgeSign = 1.0f;
	bool bHasBlastDoorCell = false;
	float CorridorCenterY = 0.0f;
	float CorridorLengthCm = 0.0f;
	float CorridorWalkStartTime = -1.0f;
	float CorridorPhaseStartTime = -1.0f;
	float CorridorWalkedCm = 0.0f;
	float CorridorLowestZ = 0.0f;
	float CorridorWalkSeconds = 0.0f;
	FVector CorridorLastPosition = FVector::ZeroVector;
	int32 CorridorOutsideSamples = 0;
	bool bCorridorEndpointsValid = false;
	bool bCorridorStartInMedical = false;
	bool bCorridorEntered = false;
	bool bCorridorReachedBridgeDoor = false;
	bool bCorridorLeftStation = false;
	int32 CorridorAirlockDoorCount = 0;
	float CorridorAirlockPeakAlpha = 0.0f;
	bool bCorridorPassedAirlockCell = false;

	TWeakObjectPtr<ASRWeaponBase> CorridorWeapon;
	FDelegateHandle CorridorSpawnHandle;
	FString CorridorWeaponName;
	FCorridorBolt ClosedBolt;
	FCorridorBolt OpenBolt;
	int32 CorridorBoltSpawns = 0;
	bool bCorridorFireHeld = false;
	FVector OpenBoltStandPoint = FVector::ZeroVector;

	void SampleCorridorBolt(FCorridorBolt& Bolt);
	void BeginOpenDoorBolt();
};
