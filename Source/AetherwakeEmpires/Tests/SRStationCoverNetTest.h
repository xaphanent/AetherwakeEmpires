#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "SRStationCoverNetTest.generated.h"

class ASRCoverActor;
class ASRMarineCharacter;
class ASRStationGenerator;

/**
 * Host half of the live station cover co-op check on L_Station.
 *
 * The station generator spawns every station cover piece as a runtime ASRCoverActor on the host.
 * The harness records every piece (place, facing, size, mesh scale, tint material and tags) and
 * replicates that record to the client. It also spawns a corporate station at the same seed and
 * records its cover pieces, so the corporate cover tint (CorporateSurface / CorporateCover) is
 * checked on the co-op client too. It also steps the host Marine aside from the shared
 * PlayerStart so the client player can walk to the Bridge high cover. It then waits for the
 * client player to enter that cover and then a Bridge low cover, and confirms both on the
 * server copy of the client pawn. At the Bridge wall (150 cm tall cover) it samples the server
 * copy on every tick the copy is at the wall: the raised standing cover hold and the tall
 * stand-back gap from the face, and that the hold drops after the copy leaves the wall. The
 * low cover is confirmed with the low-ready crouch. It then moves the client player's server
 * copy to the corporate station and confirms that the client player enters a corporate station
 * low cover in the low-ready crouch. Writes Saved/StationCoverSyncHostReport.txt and stays up
 * until the run script stops it.
 */
UCLASS()
class AETHERWAKEEMPIRES_API ASRStationCoverNetTest : public AActor
{
	GENERATED_BODY()

public:
	ASRStationCoverNetTest();

	virtual void BeginPlay() override;
	virtual void Tick(float DeltaSeconds) override;
	virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;

	const FString& GetCoverSignature() const { return CoverSignature; }
	const FString& GetCorporateCoverSignature() const { return CorporateCoverSignature; }
	const FVector& GetHostPawnLocation() const { return HostPawnLocation; }
	const FVector& GetClientMoveLocation() const { return ClientMoveLocation; }
	int32 GetClientMoveSeq() const { return ClientMoveSeq; }

protected:
	void Check(bool bCondition, const FString& Step, const FString& Detail);
	void Finish();
	APlayerController* FindLocalController() const;
	APlayerController* FindRemoteController() const;
	ASRStationGenerator* FindMapGenerator() const;
	bool IsInBridgeRoom(const FVector& Location) const;
	bool StepHostAside(ASRMarineCharacter* HostMarine, const FVector& CoverLocation, FString& OutDetail);
	bool BuildCorporateStation(FString& OutDetail);

	UPROPERTY()
	TObjectPtr<ASRStationGenerator> Generator;

	UPROPERTY()
	TObjectPtr<ASRStationGenerator> CorporateGenerator;

	UPROPERTY()
	TObjectPtr<ASRCoverActor> BridgeCover;

	UPROPERTY(Replicated)
	FString CoverSignature;

	UPROPERTY(Replicated)
	FString CorporateCoverSignature;

	UPROPERTY(Replicated)
	FVector HostPawnLocation = FVector::ZeroVector;

	// The corporate station move for the client player: the host moves its server copy and
	// sends the same place, like the bench check.
	UPROPERTY(Replicated)
	FVector ClientMoveLocation = FVector::ZeroVector;

	UPROPERTY(Replicated)
	int32 ClientMoveSeq = 0;

	TArray<FString> Results;
	float TotalTime = 0.0f;
	float SendTime = 0.0f;
	int32 PieceCount = 0;
	int32 CorporatePieceCount = 0;
	int32 Checks = 0;
	int32 Failures = 0;
	bool bSent = false;
	bool bRemoteChecked = false;
	bool bRemoteLowChecked = false;
	bool bRemoteCorpLowChecked = false;
	bool bFinished = false;
	float RemoteHighTime = 0.0f;
	FVector MapSpawnLocation = FVector::ZeroVector;
	float RemoteLowTime = 0.0f;
	bool bRemoteLowMoveSent = false;

	// Bridge wall (150 cm tall cover) over the link: slot, raised standing hold on every tick
	// at the wall, worst stand-back face error, and the hold drop after the wall leave.
	bool bSawBridge = false;
	float BridgeHighTime = 0.0f;
	int32 BridgeTicks = 0;
	bool bBridgeHoldAll = true;
	bool bBridgeLastRaised = false;
	bool bBridgeLastCrouch = false;
	float BridgeFaceDistance = 0.0f;
	float BridgeExpectedFace = 0.0f;
	float BridgeFaceErrorMax = 0.0f;
	bool bBridgeLeft = false;
	bool bBridgeStanceDropped = false;
};
