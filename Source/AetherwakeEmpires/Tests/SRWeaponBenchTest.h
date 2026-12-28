#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "SRWeaponBenchTest.generated.h"

class ASRLootCrate;
class ASRMarineCharacter;
class ASRStationGenerator;
class ASRWeaponBench;

/**
 * Live in-game check for the station weapon bench and loot crate flow.
 *
 * Start with -SRWeaponBenchTest on L_Station. The harness uses real key input:
 *   - E searches a station crate and grants parts and a weapon
 *   - B opens the bench panel near the weapon bench
 *   - 1-6 selects a slot, E/Z swap loose parts into it
 *   - V upgrades the fitted part, F selects a loose part, U upgrades it
 *   - G scraps the selected loose part for Salvage Alloy
 * Writes Saved/WeaponBenchReport.txt and three screenshots in Saved/.
 */
UCLASS()
class AETHERWAKEEMPIRES_API ASRWeaponBenchTest : public AActor
{
	GENERATED_BODY()

public:
	ASRWeaponBenchTest();

	virtual void Tick(float DeltaSeconds) override;

protected:
	enum class EPhase : uint8
	{
		WaitForWorld,
		PlaceAtCrate,
		ShotCratePrompt,
		SearchCrate,
		ShotCrateSearched,
		PlaceAtBench,
		OpenBench,
		ShotBenchPanel,
		SelectSlot,
		SwapEquip,
		SwapNext,
		SwapPrev,
		UpgradeFitted,
		SelectLoose,
		UpgradeLoose,
		SelectLooseForScrap,
		ScrapLoose,
		ShotBenchResult,
		CloseBench,
		Finished
	};

	void BeginPhase(EPhase NewPhase, float Duration);
	void SetPhase(EPhase NewPhase, float Duration);
	void PlaceMarineNear(const AActor* Target, float DistanceCm);
	void TapKey(const FKey& Key);
	void ReleasePendingKey();
	void RequestShot(const FString& FileName);
	bool ShotFinished() const;
	FString ShotPath(const FString& FileName) const;
	void Check(bool bCondition, const FString& Step, const FString& Detail);
	void Finish();
	APlayerController* GetPC() const;
	int32 CountLooseForSlot(int32 SlotIndex) const;

	EPhase Phase = EPhase::WaitForWorld;
	float PhaseTime = 0.0f;
	float PhaseDuration = 0.0f;
	float TotalTime = 0.0f;
	bool bFinished = false;
	bool bWorldChecked = false;

	TArray<FString> Results;
	int32 Checks = 0;
	int32 Failures = 0;

	TWeakObjectPtr<ASRMarineCharacter> Marine;
	TWeakObjectPtr<ASRStationGenerator> Generator;
	TWeakObjectPtr<ASRWeaponBench> Bench;
	TWeakObjectPtr<ASRLootCrate> Crate;

	FKey PendingReleaseKey;
	float PendingReleaseTime = 0.0f;
	bool bShotRequested = false;
	bool bShotDone = false;
	FString ShotFile;

	int32 SwapSlotIndex = 0;
	int32 LooseBeforeSwap = 0;
	int32 LooseAfterFirst = 0;
	bool bHadFittedBeforeSwap = false;
	int32 SerialAfterFirst = 0;
	int32 SerialAfterSecond = 0;
	int32 FittedSerialBeforeUpgrade = 0;
	int32 FittedLevelBeforeUpgrade = 0;
	int32 AlloyBeforeFittedUpgrade = 0;
	int32 FittedUpgradeCost = 0;
	int32 LooseSerialToUpgrade = 0;
	int32 LooseLevelBeforeUpgrade = 0;
	int32 AlloyBeforeLooseUpgrade = 0;
	int32 LooseUpgradeCost = 0;
	int32 LooseSerialToScrap = 0;
	int32 LooseScrapYield = 0;
	int32 AlloyBeforeScrap = 0;
	int32 LooseCountBeforeScrap = 0;
	int32 ScrapAudioBefore = 0;
	int32 InitialParts = 0;
	int32 InitialAlloy = 0;
};
