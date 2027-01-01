#pragma once

#include "CoreMinimal.h"
#include "GameFramework/HUD.h"
#include "SRTypes.h"
#include "SRHUD.generated.h"

class ASRMarineCharacter;
class ASRPlayerController;
class ASRStationObjective;

/** Screen-space layout in pixels for a boss warning label, timer bar and dark backing panel. */
struct FSRWarningHudLayout
{
	float BackingX = 0.0f;
	float BackingY = 0.0f;
	float BackingWidth = 0.0f;
	float BackingHeight = 0.0f;
	float LabelX = 0.0f;
	float LabelY = 0.0f;
	float LabelWidth = 0.0f;
	float LabelHeight = 0.0f;
	float BarX = 0.0f;
	float BarY = 0.0f;
	float BarWidth = 0.0f;
	float BarHeight = 0.0f;
	FLinearColor BackingColour;
	FLinearColor LabelColour;
	FLinearColor BarColour;
};

/** Blockout HUD: crosshair, ammo, health, cover state, active reload bar. No assets needed. */
UCLASS()
class AETHERWAKEEMPIRES_API ASRHUD : public AHUD
{
	GENERATED_BODY()

public:
	ASRHUD();

	virtual void DrawHUD() override;

	/** Centre-top cover label for a cover state: LOW COVER, VAULTING, MOVING UP, or empty. */
	static const TCHAR* GetCoverLabel(ESRCoverState State, bool bRaisedStanding = false);

	/** The cover label the HUD drew on its last frame (empty when it drew none). */
	const FString& GetDrawnCoverLabel() const { return DrawnCoverLabel; }

	/** Acid Pool warning text and remaining fraction for the HUD; false when no warning is active. */
	static bool GetActiveAcidWarning(const UWorld* World, FString& OutLabel, float& OutFraction);

	/** Acid Pool warning layout for a screen size and measured label size; shared by drawing and tests. */
	static FSRWarningHudLayout GetAcidWarningLayout(float ScreenWidth, float ScreenHeight,
		float LabelWidth, float LabelHeight, float Pulse);

	/** Shockwave warning text and remaining fraction for the HUD; false when no warning is active. */
	static bool GetActiveShockwaveWarning(const UWorld* World, FString& OutLabel, float& OutFraction);

protected:
	void DrawCrosshair(float CentreX, float CentreY, const ASRMarineCharacter* Marine);
	void DrawStatus(const ASRMarineCharacter* Marine, float ScreenWidth, float ScreenHeight);
	void DrawHints(float ScreenWidth, float ScreenHeight);
	void DrawStationInteraction(const ASRMarineCharacter* Marine, float ScreenWidth, float ScreenHeight);
	void DrawEncounterStatus(float ScreenWidth, float ScreenHeight);
	void DrawMissionObjectives();
	void RefreshMissionObjectives(const UWorld* World, int32 ExpectedTotal);
	void DrawShockwaveWarning(float ScreenWidth, float ScreenHeight);
	void DrawAcidWarning(float ScreenWidth, float ScreenHeight);
	void DrawBenchPanel(const ASRMarineCharacter* Marine, float ScreenWidth, float ScreenHeight);
	void DrawLoadoutScreen(const ASRPlayerController* PC, const ASRMarineCharacter* Marine, float ScreenWidth, float ScreenHeight);
	void DrawSectorMap(const ASRPlayerController* PC, const ASRMarineCharacter* Marine, float ScreenWidth, float ScreenHeight);
	void DrawBar(float X, float Y, float Width, float Height, float Fraction, const FLinearColor& FillColour);
	void DrawLabel(const FString& Text, float X, float Y, const FLinearColor& Colour, float Scale);

	FString DrawnCoverLabel;
	TArray<TObjectPtr<ASRStationObjective>> CachedMissionObjectives;
	int32 CachedMissionObjectiveTotal = 0;
	bool bMissionObjectivesCached = false;
};
