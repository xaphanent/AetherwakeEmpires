#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "SRStationDoorWalkTest.generated.h"

class ASRMarineCharacter;
class ASRStationGenerator;

/**
 * Host half of the live co-op airlock door walk check on L_Station.
 *
 * The host keeps its own Marine in the Bridge away from the airlock door and watches the door:
 * the client Marine walks up to the door on its own, the door opens, then it closes again when
 * the client walks away. The client observer checks its own copy of the door and the door cues.
 * Writes Saved/StationDoorWalkHostReport.txt.
 */
UCLASS()
class AETHERWAKEEMPIRES_API ASRStationDoorWalkTest : public AActor
{
	GENERATED_BODY()

public:
	ASRStationDoorWalkTest();

	virtual void BeginPlay() override;
	virtual void Tick(float DeltaSeconds) override;
	virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;

	// Host observations replicated to the client so the client report can match them.
	int32 GetHostStage() const { return HostStage; }
	int32 GetHostOpenCues() const { return HostOpenCues; }
	int32 GetHostCloseCues() const { return HostCloseCues; }
	const FString& GetHostLastCue() const { return HostLastCue; }
	float GetHostDoorAlpha() const { return HostDoorAlpha; }

protected:
	enum class EPhase : uint8
	{
		WaitForPlayers,
		Settle,
		WaitOpen,
		WaitClose,
		Done
	};

	void Check(bool bCondition, const FString& Step, const FString& Detail);
	void Finish();
	APlayerController* FindLocalController() const;
	ASRMarineCharacter* FindHostMarine() const;
	ASRMarineCharacter* FindOtherMarine() const;
	ASRStationGenerator* FindGenerator() const;
	FVector DoorBaseLocation() const;
	void PlaceMarine(ASRMarineCharacter* Marine, const FVector& Point);
	void SeparateHostFromClient();
	void SetHostStage(int32 NewStage);

	UPROPERTY()
	TObjectPtr<ASRMarineCharacter> HostMarine;

	UPROPERTY()
	TObjectPtr<ASRMarineCharacter> ClientMarine;

	UPROPERTY()
	TObjectPtr<ASRStationGenerator> Generator;

	UPROPERTY(Replicated)
	int32 HostStage = 0;

	UPROPERTY(Replicated)
	int32 HostOpenCues = 0;

	UPROPERTY(Replicated)
	int32 HostCloseCues = 0;

	UPROPERTY(Replicated)
	FString HostLastCue = TEXT("none");

	UPROPERTY(Replicated)
	float HostDoorAlpha = 0.0f;

	TArray<FString> Results;
	float TotalTime = 0.0f;
	float PhaseTime = 0.0f;
	int32 Checks = 0;
	int32 Failures = 0;
	int32 OpenCuesAtStart = 0;
	int32 CloseCuesAtStart = 0;
	EPhase Phase = EPhase::WaitForPlayers;
	bool bSeparated = false;
	bool bCapturedCues = false;
	bool bFinished = false;
};
