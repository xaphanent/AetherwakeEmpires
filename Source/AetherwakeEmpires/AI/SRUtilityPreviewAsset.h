#pragma once

#include "CoreMinimal.h"
#include "Engine/DataAsset.h"
#include "AI/SRUtilityTypes.h"
#include "SRUtilityPreviewAsset.generated.h"

class USRUtilityProfile;

/**
 * Decision Making Preview asset. Open it in the editor, change the preview context or
 * targets, and the selected decision updates without entering Play Mode.
 */
UCLASS(BlueprintType)
class AETHERWAKEEMPIRES_API USRUtilityPreviewAsset : public UDataAsset
{
	GENERATED_BODY()

public:
	USRUtilityPreviewAsset();

	/** Decision set to preview. Empty uses the built-in Utility Intelligence combat decisions. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Decision Making Preview")
	TObjectPtr<USRUtilityProfile> Profile = nullptr;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Decision Making Preview")
	FSRUtilityContext PreviewContext;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Decision Making Preview")
	TArray<FSRUtilityTarget> PreviewTargets;

	/** Ranked decisions and the winner. Rebuilt on edit and by the Preview Decision button. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Decision Making Preview", Transient)
	FSRUtilityPreviewResult PreviewResult;

	/** Re-runs the preview with the current context and targets. Works in the editor without Play Mode. */
	UFUNCTION(CallInEditor, BlueprintCallable, Category = "Decision Making Preview")
	void RefreshPreview();

#if WITH_EDITOR
	virtual void PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent) override;
	virtual void PostLoad() override;
#endif
};
