#include "AI/SRUtilityPreviewAsset.h"

#include "AI/SRUtilityProfile.h"
#include "AI/SRUtilityScoring.h"
#include "AetherwakeEmpires.h"

USRUtilityPreviewAsset::USRUtilityPreviewAsset()
{
	PreviewContext.SelfHealth = 0.55f;
	PreviewContext.SelfAmmo = 0.80f;
	PreviewContext.SelfArmor = 0.40f;
	PreviewContext.bSelfInCover = false;
	PreviewContext.SelfUnderFire = 0.45f;
	PreviewContext.NearbyAllies = 0.35f;
	PreviewContext.NearbyEnemies = 0.60f;
	PreviewContext.CoverQuality = 0.65f;
	PreviewContext.ReloadSafety = 0.50f;
	PreviewContext.MaxRange = 4000.0f;

	FSRUtilityTarget Raider;
	Raider.TargetId = TEXT("Raider");
	Raider.DisplayName = TEXT("Pirate Raider");
	Raider.Distance = 900.0f;
	Raider.Health = 0.35f;
	Raider.Threat = 0.80f;
	Raider.CoverQuality = 0.0f;
	Raider.bVisible = true;
	Raider.bInCover = false;
	Raider.Armor = 0.20f;
	PreviewTargets.Add(Raider);

	FSRUtilityTarget Gunner;
	Gunner.TargetId = TEXT("Gunner");
	Gunner.DisplayName = TEXT("Pirate Gunner");
	Gunner.Distance = 2600.0f;
	Gunner.Health = 1.0f;
	Gunner.Threat = 0.55f;
	Gunner.CoverQuality = 0.85f;
	Gunner.bVisible = true;
	Gunner.bInCover = true;
	Gunner.Armor = 0.50f;
	PreviewTargets.Add(Gunner);
}

void USRUtilityPreviewAsset::RefreshPreview()
{
	const TArray<FSRUtilityDecision> Decisions = Profile && Profile->Decisions.Num() > 0
		? Profile->Decisions
		: USRUtilityProfile::MakeDefaultDecisions();
	PreviewResult = USRUtilityScoring::BuildPreview(Decisions, PreviewContext, PreviewTargets);
	UE_LOG(LogAetherwakeEmpires, Log, TEXT("[UtilityPreview] %s: %s"), *GetName(), *PreviewResult.Summary);
}

#if WITH_EDITOR
void USRUtilityPreviewAsset::PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent)
{
	Super::PostEditChangeProperty(PropertyChangedEvent);
	if (!HasAnyFlags(RF_ClassDefaultObject))
	{
		RefreshPreview();
	}
}

void USRUtilityPreviewAsset::PostLoad()
{
	Super::PostLoad();
	if (!HasAnyFlags(RF_ClassDefaultObject) && PreviewResult.Rows.Num() == 0)
	{
		RefreshPreview();
	}
}
#endif
