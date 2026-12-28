#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "SRNetCustomizationTest.generated.h"

class APlayerController;
class ASRMarineCharacter;

/**
 * Host half of the two-player runtime outfit check.
 *
 * Start a listen server with -SRNetCustomizationTest and join it with
 * -SRNetCustomizationObserver. The client changes its palette and then its outfit
 * at runtime. The host checks the server copy of the client Marine for each change
 * and waits for the client acknowledgement.
 * Writes Saved/NetCustomizationHostReport.txt.
 */
UCLASS()
class AETHERWAKEEMPIRES_API ASRNetCustomizationTest : public AActor
{
	GENERATED_BODY()

public:
	ASRNetCustomizationTest();

	virtual void BeginPlay() override;
	virtual void Tick(float DeltaSeconds) override;
	virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;

	int32 GetCommandSeq() const { return CommandSeq; }
	int32 GetCommandedCase() const { return CommandedCase; }
	bool AreAllCasesDone() const { return bAllCasesDone; }

protected:
	enum class EStage : uint8
	{
		WaitClient,
		StepPalette,
		StepOutfit,
		WaitDone
	};

	void Check(bool bCondition, const FString& Step, const FString& Detail);
	void Finish();
	APlayerController* FindLocalController() const;
	ASRMarineCharacter* FindHostMarine() const;
	ASRMarineCharacter* FindOtherMarine() const;

	UPROPERTY()
	TObjectPtr<ASRMarineCharacter> ClientMarine;

	/** Replicated command to the client observer: run case CommandedCase when the seq changes. */
	UPROPERTY(Replicated)
	int32 CommandSeq = 0;

	/** 1 = change palette, 2 = change outfit. */
	UPROPERTY(Replicated)
	int32 CommandedCase = 0;

	UPROPERTY(Replicated)
	bool bAllCasesDone = false;

	TArray<FString> Results;
	EStage Stage = EStage::WaitClient;
	float TotalTime = 0.0f;
	float StageTime = 0.0f;
	int32 Checks = 0;
	int32 Failures = 0;
	bool bFinished = false;
};
