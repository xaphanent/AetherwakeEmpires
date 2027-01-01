#pragma once

#include "CoreMinimal.h"
#include "GameFramework/HUD.h"
#include "SRTypes.h"
#include "SRHUD.generated.h"

class ASRMarineCharacter;
class ASRPlayerController;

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

protected:
	void DrawCrosshair(float CentreX, float CentreY, const ASRMarineCharacter* Marine);
	void DrawStatus(const ASRMarineCharacter* Marine, float ScreenWidth, float ScreenHeight);
	void DrawHints(float ScreenWidth, float ScreenHeight);
	void DrawStationInteraction(const ASRMarineCharacter* Marine, float ScreenWidth, float ScreenHeight);
	void DrawEncounterStatus(float ScreenWidth, float ScreenHeight);
	void DrawMissionObjectives(float ScreenWidth, float ScreenHeight);
	void DrawShockwaveWarning(float ScreenWidth, float ScreenHeight);
	void DrawAcidWarning(float ScreenWidth, float ScreenHeight);
	void DrawBenchPanel(const ASRMarineCharacter* Marine, float ScreenWidth, float ScreenHeight);
	void DrawLoadoutScreen(const ASRPlayerController* PC, const ASRMarineCharacter* Marine, float ScreenWidth, float ScreenHeight);
	void DrawSectorMap(const ASRPlayerController* PC, const ASRMarineCharacter* Marine, float ScreenWidth, float ScreenHeight);
	void DrawBar(float X, float Y, float Width, float Height, float Fraction, const FLinearColor& FillColour);
	void DrawLabel(const FString& Text, float X, float Y, const FLinearColor& Colour, float Scale);

	FString DrawnCoverLabel;
};
