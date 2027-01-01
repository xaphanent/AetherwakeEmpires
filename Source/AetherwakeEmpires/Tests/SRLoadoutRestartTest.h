#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "SRLoadoutRestartTest.generated.h"

class APlayerController;
class ASRMarineCharacter;

/**
 * Two-process saved-loadout restart check.
 * Run with -SRLoadoutRestartPrepare and -SRLoadoutRestartCheck in separate game starts:
 * - Prepare saves a non-default armor, outfit, palette and weapon to Saved/MarineProfile.txt.
 * - Check starts on /Game/Maps/L_Station, waits for the pre-deploy screen to open, and
 *   checks that the Marine and the screen both use the saved loadout instead of defaults.
 * Writes Saved/LoadoutRestartReport.txt in check mode and exits the game.
 */
UCLASS()
class AETHERWAKEEMPIRES_API ASRLoadoutRestartTest : public AActor
{
	GENERATED_BODY()

public:
	ASRLoadoutRestartTest();

	virtual void BeginPlay() override;
	virtual void Tick(float DeltaSeconds) override;

private:
	void RunPrepare();
	void RunChecks(APlayerController* PC, ASRMarineCharacter* Marine);
	void Check(bool bCondition, const FString& Step, const FString& Detail);
	void Finish();

	bool bPrepareMode = false;
	bool bCheckMode = false;
	bool bFinished = false;
	float Elapsed = 0.0f;
	int32 Checks = 0;
	int32 Failures = 0;
	FString ReportFileName;
	TArray<FString> Results;
};
