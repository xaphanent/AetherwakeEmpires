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
 * replicates that record to the client. It also steps the host Marine aside from the shared
 * PlayerStart so the client player can walk to the Bridge high cover. It then waits for the
 * client player to enter that cover and confirms it on the server copy of the client pawn.
 * Writes Saved/StationCoverSyncHostReport.txt and stays up until the run script stops it.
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

protected:
	void Check(bool bCondition, const FString& Step, const FString& Detail);
	void Finish();
	APlayerController* FindLocalController() const;
	APlayerController* FindRemoteController() const;
	ASRStationGenerator* FindMapGenerator() const;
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

	TArray<FString> Results;
	float TotalTime = 0.0f;
	float SendTime = 0.0f;
	int32 PieceCount = 0;
	int32 CorporatePieceCount = 0;
	int32 Checks = 0;
	int32 Failures = 0;
	bool bSent = false;
	bool bRemoteChecked = false;
	bool bFinished = false;
};
