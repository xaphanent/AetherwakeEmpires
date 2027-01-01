#include "Game/SRHUD.h"
#include "Game/SRPlayerController.h"
#include "Game/SRSectorGameState.h"
#include "Sector/SRSectorState.h"
#include "Loadout/SRCustomizationRuntime.h"
#include "Loadout/SRLoadoutDataAsset.h"
#include "Player/SRMarineProfile.h"
#include "Player/SRMetaProgression.h"

#include "AI/SRAlienWaveSpawner.h"
#include "AI/SRDifficulty.h"
#include "AI/SREnemyCharacter.h"
#include "CollisionQueryParams.h"
#include "Cover/SRCoverComponent.h"
#include "Engine/Canvas.h"
#include "Engine/World.h"
#include "Engine/Engine.h"
#include "Engine/Font.h"
#include "EngineUtils.h"
#include "Player/SRMarineCharacter.h"
#include "SRTunables.h"
#include "SRTypes.h"
#include "Station/SRLootCrate.h"
#include "Station/SRStationObjective.h"
#include "Station/SRWeaponBench.h"
#include "Weapons/SRActiveReloadComponent.h"
#include "Weapons/SRImpactEffect.h"
#include "Weapons/SRProjectile.h"
#include "Weapons/SRWeaponBase.h"
#include "Weapons/SRWeaponCatalog.h"
#include "Weapons/SRWeaponInventoryComponent.h"

ASRHUD::ASRHUD()
{
}

void ASRHUD::DrawHUD()
{
	Super::DrawHUD();

	if (!Canvas)
	{
		return;
	}

	const ASRMarineCharacter* Marine = Cast<ASRMarineCharacter>(GetOwningPawn());
	if (!Marine)
	{
		return;
	}

	const float Width = Canvas->SizeX;
	const float Height = Canvas->SizeY;
	const UWorld* World = Marine->GetWorld();

	if (SRSector::IsSectorMap(World))
	{
		if (const ASRPlayerController* PC = Cast<ASRPlayerController>(Marine->GetController()))
		{
			DrawSectorMap(PC, Marine, Width, Height);
			DrawLoadoutScreen(PC, Marine, Width, Height);
		}
		return;
	}

	float CrosshairX = Width * 0.5f;
	float CrosshairY = Height * 0.5f;
	const ASRWeaponBase* Weapon = Marine->GetEquippedWeapon();
	if (World)
	{
		// The crosshair follows the eye-line bolt, not the offset camera's centre.
		FRotator AimRotation = Marine->GetControlRotation();
		AimRotation.Pitch = FRotator::NormalizeAxis(AimRotation.Pitch);
		AimRotation.Yaw = FRotator::NormalizeAxis(AimRotation.Yaw);
		AimRotation.Roll = 0.0f;
		const FVector AimDirection = AimRotation.Vector().GetSafeNormal();
		const FVector AimOrigin = Marine->GetPawnViewLocation();
		const float Range = Weapon ? Weapon->GetStats().Range : 12000.0f;
		const FVector AimEnd = AimOrigin + AimDirection * Range;

		FCollisionQueryParams Params(SCENE_QUERY_STAT(SRHUDCrosshairTrace), true, Marine);
		if (Weapon)
		{
			Params.AddIgnoredActor(Weapon);
		}
		for (TActorIterator<ASRProjectile> It(World); It; ++It)
		{
			Params.AddIgnoredActor(*It);
		}
		for (TActorIterator<ASRImpactEffect> It(World); It; ++It)
		{
			Params.AddIgnoredActor(*It);
		}

		FHitResult AimHit;
		const FVector AimPoint = World->LineTraceSingleByChannel(AimHit, AimOrigin, AimEnd, ECC_Visibility, Params)
			? AimHit.ImpactPoint : AimEnd;
		const FVector ScreenPoint = Project(AimPoint);
		if (ScreenPoint.X >= 0.0f && ScreenPoint.X <= Width && ScreenPoint.Y >= 0.0f && ScreenPoint.Y <= Height)
		{
			CrosshairX = ScreenPoint.X;
			CrosshairY = ScreenPoint.Y;
		}
	}

	DrawCrosshair(CrosshairX, CrosshairY, Marine);
	DrawStatus(Marine, Width, Height);
	DrawHints(Width, Height);
	DrawStationInteraction(Marine, Width, Height);
	DrawEncounterStatus(Width, Height);
	DrawMissionObjectives();
	DrawShockwaveWarning(Width, Height);
	DrawAcidWarning(Width, Height);

	if (const ASRPlayerController* PC = Cast<ASRPlayerController>(Marine->GetController()))
	{
		DrawLoadoutScreen(PC, Marine, Width, Height);
	}

	if (Marine->IsFlashBlinded())
	{
		DrawRect(FLinearColor(1.0f, 1.0f, 1.0f, 0.45f), 0.0f, 0.0f, Width, Height);
	}
}

void ASRHUD::DrawCrosshair(float CentreX, float CentreY, const ASRMarineCharacter* Marine)
{
	const ASRWeaponBase* Weapon = Marine ? Marine->GetEquippedWeapon() : nullptr;
	const float Spread = Weapon ? Weapon->GetSpreadDegrees() : 1.4f;
	const float Gap = FMath::Clamp(4.0f + Spread * 12.0f, 4.0f, 44.0f);
	const float Length = 8.0f;
	const FLinearColor Colour(0.92f, 0.95f, 1.0f, 0.85f);

	DrawLine(CentreX - Gap - Length, CentreY, CentreX - Gap, CentreY, Colour, 1.5f);
	DrawLine(CentreX + Gap, CentreY, CentreX + Gap + Length, CentreY, Colour, 1.5f);
	DrawLine(CentreX, CentreY - Gap - Length, CentreX, CentreY - Gap, Colour, 1.5f);
	DrawLine(CentreX, CentreY + Gap, CentreX, CentreY + Gap + Length, Colour, 1.5f);

	const float Dot = (Marine && Marine->IsAiming()) ? 1.0f : 1.5f;
	DrawLine(CentreX - Dot, CentreY, CentreX + Dot, CentreY, FLinearColor::Red, 2.0f);

	if (Weapon)
	{
		const UWorld* World = Weapon->GetWorld();
		const float HitAge = World ? World->GetTimeSeconds() - Weapon->GetLastHitTime() : 1000.0f;
		if (HitAge >= 0.0f && HitAge < USRTunables::Get().HitMarkerSeconds)
		{
			const float Inner = 4.0f;
			const float Outer = 12.0f;
			const FLinearColor HitColour(1.0f, 0.3f, 0.25f, 0.95f);
			DrawLine(CentreX - Outer, CentreY - Outer, CentreX - Inner, CentreY - Inner, HitColour, 2.0f);
			DrawLine(CentreX + Inner, CentreY - Inner, CentreX + Outer, CentreY - Outer, HitColour, 2.0f);
			DrawLine(CentreX - Outer, CentreY + Outer, CentreX - Inner, CentreY + Inner, HitColour, 2.0f);
			DrawLine(CentreX + Inner, CentreY + Inner, CentreX + Outer, CentreY + Outer, HitColour, 2.0f);
		}
	}
}

void ASRHUD::DrawStatus(const ASRMarineCharacter* Marine, float ScreenWidth, float ScreenHeight)
{
	if (!Marine)
	{
		return;
	}

	// Health, bottom left.
	const float HealthFraction = Marine->GetMaxHealth() > 0.0f ? Marine->GetHealth() / Marine->GetMaxHealth() : 0.0f;
	DrawBar(40.0f, ScreenHeight - 90.0f, 260.0f, 14.0f, HealthFraction, FLinearColor(0.85f, 0.15f, 0.12f));
	DrawLabel(FString::Printf(TEXT("HULL %d / %d"), FMath::RoundToInt(Marine->GetHealth()), FMath::RoundToInt(Marine->GetMaxHealth())),
		40.0f, ScreenHeight - 112.0f, FLinearColor(0.9f, 0.9f, 0.9f), 1.0f);

	// Helmet flashlight, battery charge and spare batteries.
	const float BatteryFraction = Marine->GetFlashlightChargeFraction();
	const FLinearColor BatteryColour = Marine->IsFlashlightOn()
		? FLinearColor(0.75f, 0.92f, 1.0f) : FLinearColor(0.35f, 0.4f, 0.45f);
	DrawBar(40.0f, ScreenHeight - 140.0f, 260.0f, 10.0f, BatteryFraction, BatteryColour);
	DrawLabel(FString::Printf(TEXT("LIGHT %s   BATTERY %d%%   SPARE x%d"),
		Marine->IsFlashlightOn() ? TEXT("ON") : TEXT("OFF"),
		FMath::RoundToInt(BatteryFraction * 100.0f), Marine->GetSpareBatteryCount()),
		40.0f, ScreenHeight - 162.0f, FLinearColor(0.7f, 0.78f, 0.82f), 1.0f);

	// Armor tier and grenades.
	const TCHAR* ArmorName = TEXT("Medium");
	switch (Marine->GetArmorTier())
	{
	case ESRArmorTier::Light: ArmorName = TEXT("Light"); break;
	case ESRArmorTier::Heavy: ArmorName = TEXT("Heavy"); break;
	default: break;
	}

	const TCHAR* GrenadeName = TEXT("Frag");
	switch (Marine->GetSelectedGrenade())
	{
	case ESRGrenadeType::Flashbang: GrenadeName = TEXT("Flashbang"); break;
	case ESRGrenadeType::Smoke: GrenadeName = TEXT("Smoke"); break;
	default: break;
	}

	DrawLabel(FString::Printf(TEXT("ARMOR %s   GRENADE %s x%d"), ArmorName, GrenadeName, Marine->GetGrenadeCount()),
		40.0f, ScreenHeight - 62.0f, FLinearColor(0.75f, 0.78f, 0.8f), 1.0f);

	// Ammo, bottom right.
	const ASRWeaponBase* Weapon = Marine->GetEquippedWeapon();
	if (Weapon)
	{
		const FString AmmoText = FString::Printf(TEXT("%d / %d"), Weapon->GetCurrentAmmo(), Weapon->GetMagazineSize());
		DrawLabel(AmmoText, ScreenWidth - 210.0f, ScreenHeight - 112.0f, FLinearColor::White, 1.6f);

		if (Weapon->IsCatalogWeapon())
		{
			const FSRWeaponDefinition* Def = SRWeaponCatalog::FindWeapon(Weapon->GetCatalogWeaponId());
			const FSRHandlingPenalty Penalty = Weapon->GetHandlingPenalty();
			const FString WeaponName = Def ? Def->DisplayName : Weapon->GetCatalogWeaponId().ToString();
			const FString Info = FString::Printf(TEXT("%s   NOISE %.0f m   PARTS %d/6%s"), *WeaponName,
				Weapon->GetStats().NoiseMeters, Weapon->GetEquippedPartCount(),
				Penalty.TierSteps > 0 ? TEXT("   CROSS-CLASS PENALTY") : TEXT(""));
			DrawLabel(Info, ScreenWidth - 250.0f, ScreenHeight - 156.0f,
				Penalty.TierSteps > 0 ? FLinearColor(1.0f, 0.62f, 0.22f) : FLinearColor(0.72f, 0.80f, 0.86f), 0.9f);
		}

		if (Weapon->IsReloading())
		{
			const float Progress = Weapon->GetReloadProgress();
			DrawBar(ScreenWidth - 250.0f, ScreenHeight - 90.0f, 210.0f, 10.0f, Progress, FLinearColor(0.9f, 0.7f, 0.2f));

			const USRActiveReloadComponent* Reload = Weapon->FindComponentByClass<USRActiveReloadComponent>();
			const float WindowProgress = Reload ? Reload->GetWindowProgress() : -1.0f;
			if (WindowProgress >= 0.0f)
			{
				DrawLabel(TEXT("RELOAD!"), ScreenWidth - 250.0f, ScreenHeight - 132.0f, FLinearColor(0.3f, 1.0f, 0.4f), 1.3f);
				DrawBar(ScreenWidth - 250.0f, ScreenHeight - 76.0f, 210.0f, 5.0f, 1.0f - WindowProgress, FLinearColor(0.3f, 1.0f, 0.4f));
			}
		}
		else if (Weapon->GetActiveReloadPhase() == ESRActiveReloadPhase::Finished)
		{
			DrawLabel(TEXT("PERFECT"), ScreenWidth - 250.0f, ScreenHeight - 132.0f, FLinearColor(0.3f, 1.0f, 0.4f), 1.2f);
		}
	}

	// Enemy difficulty, top right.
	if (const UWorld* World = Marine->GetWorld())
	{
		if (const USRDifficultySubsystem* Difficulty = World->GetSubsystem<USRDifficultySubsystem>())
		{
			const TCHAR* DifficultyName = TEXT("Medium");
			switch (Difficulty->GetDifficultyMode())
			{
			case ESRDifficultyMode::Easy: DifficultyName = TEXT("Easy"); break;
			case ESRDifficultyMode::Hard: DifficultyName = TEXT("Hard"); break;
			case ESRDifficultyMode::Nightmare: DifficultyName = TEXT("Nightmare"); break;
			default: break;
			}
			DrawLabel(FString::Printf(TEXT("DIFFICULTY %s"), DifficultyName),
				ScreenWidth - 240.0f, 40.0f, FLinearColor(0.85f, 0.78f, 0.5f), 1.0f);
		}
	}

	// Cover state, centre top. The harnesses read DrawnCoverLabel, so this is the one place
	// that names the label.
	const TCHAR* CoverText = Marine->GetCoverComponent()
		? ASRHUD::GetCoverLabel(Marine->GetCoverComponent()->GetCoverState(), Marine->IsRaisedCoverStanding()) : TEXT("");
	DrawnCoverLabel = CoverText;
	if (CoverText[0] != 0)
	{
		DrawLabel(CoverText, ScreenWidth * 0.5f - 50.0f, 40.0f, FLinearColor(0.85f, 0.9f, 1.0f), 1.2f);
	}
}

const TCHAR* ASRHUD::GetCoverLabel(ESRCoverState State, bool bRaisedStanding)
{
	switch (State)
	{
	case ESRCoverState::InCover:
		// Medium cover within the raised limit stands the Marine up in the raised standing hold
		// with the weapon over the rim; high cover blocks fire until a lean past the side edge.
		// Low cover and taller walls keep the low-ready crouch behind the face, so the label
		// names the stance the Marine holds.
		return bRaisedStanding ? TEXT("HIGH COVER") : TEXT("LOW COVER");
	case ESRCoverState::Vaulting:
		return TEXT("VAULTING");
	case ESRCoverState::CoverToCover:
		return TEXT("MOVING UP");
	default:
		return TEXT("");
	}
}

void ASRHUD::DrawHints(float ScreenWidth, float ScreenHeight)
{
	const FString Hints = TEXT("WASD move  |  MOUSE look  |  LMB fire  |  RMB aim  |  R reload (press again in the green window)  |  SPACE cover / vault / jump  |  SHIFT sprint  |  CTRL slide or roll  |  C crouch  |  G throw grenade (hold to cook)  |  X cycle grenade  |  E interact / catalog weapon  |  Z previous weapon  |  1-6 cycle mod slot  |  V upgrade part  |  F flashlight  |  T spawn enemy  |  K alien encounter  |  Y cycle difficulty");
	DrawLabel(Hints, 40.0f, ScreenHeight - 30.0f, FLinearColor(0.03f, 0.035f, 0.04f, 1.0f), 0.9f);
}

void ASRHUD::DrawStationInteraction(const ASRMarineCharacter* Marine, float ScreenWidth, float ScreenHeight)
{
	if (!Marine)
	{
		return;
	}
	if (Marine->IsWeaponBenchOpen())
	{
		DrawBenchPanel(Marine, ScreenWidth, ScreenHeight);
		return;
	}

	const float NoticeRemaining = Marine->GetStationNoticeRemaining();
	if (NoticeRemaining > 0.0f)
	{
		const float Alpha = FMath::Clamp(NoticeRemaining / 0.5f, 0.0f, 1.0f);
		DrawLabel(Marine->GetStationNotice(), ScreenWidth * 0.5f - 300.0f, 92.0f,
			FLinearColor(1.0f, 0.84f, 0.42f, Alpha), 1.05f);
	}

	if (const ASRWeaponBench* Bench = Marine->GetNearbyWeaponBench())
	{
		if (FVector::DistSquared(Marine->GetActorLocation(), Bench->GetActorLocation())
			<= FMath::Square(ASRWeaponBench::InteractRadiusCm + 40.0f))
		{
			DrawLabel(TEXT("[B] WEAPON BENCH - SWAP, UPGRADE AND SCRAP PARTS"),
				ScreenWidth * 0.5f - 260.0f, ScreenHeight * 0.60f, FLinearColor(1.0f, 0.82f, 0.36f), 1.15f);
		}
	}
	if (const ASRStationObjective* Objective = Marine->GetNearbyStationObjective())
	{
		if (!Objective->IsCompleted()
			&& FVector::DistSquared(Marine->GetActorLocation(), Objective->GetActorLocation())
				<= FMath::Square(ASRStationObjective::InteractRadiusCm))
		{
			DrawLabel(FString::Printf(TEXT("[E] %s - %s"), *Objective->GetPromptText(), *Objective->GetRoomName().ToUpper()),
				ScreenWidth * 0.5f - 260.0f, ScreenHeight * 0.64f, FLinearColor(0.92f, 1.0f, 0.62f), 1.15f);
		}
	}
	if (const ASRLootCrate* Crate = Marine->GetNearbyLootCrate())
	{
		if (!Crate->IsOpened()
			&& FVector::DistSquared(Marine->GetActorLocation(), Crate->GetActorLocation())
				<= FMath::Square(ASRLootCrate::InteractRadiusCm + 40.0f))
		{
			DrawLabel(FString::Printf(TEXT("[E] SEARCH %s - PARTS AND WEAPONS"), *Crate->GetCrateLabel().ToUpper()),
				ScreenWidth * 0.5f - 220.0f, ScreenHeight * 0.56f, FLinearColor(1.0f, 0.82f, 0.36f), 1.1f);
		}
	}
}

void ASRHUD::RefreshMissionObjectives(const UWorld* World, int32 ExpectedTotal)
{
	CachedMissionObjectives.Reset();
	CachedMissionObjectiveTotal = ExpectedTotal;
	bMissionObjectivesCached = true;
	if (!World)
	{
		return;
	}
	for (TActorIterator<ASRStationObjective> It(World); It; ++It)
	{
		if (IsValid(*It))
		{
			CachedMissionObjectives.Add(*It);
		}
	}
	CachedMissionObjectives.Sort([](const ASRStationObjective& A, const ASRStationObjective& B)
	{
		if (A.GetRoomIndex() != B.GetRoomIndex())
		{
			return A.GetRoomIndex() < B.GetRoomIndex();
		}
		return A.GetObjectiveId().ToString() < B.GetObjectiveId().ToString();
	});
}

void ASRHUD::DrawMissionObjectives()
{
	const UWorld* World = GetWorld();
	if (!World)
	{
		return;
	}
	const ASRSectorGameState* SectorState = World->GetGameState<ASRSectorGameState>();
	const int32 ExpectedTotal = SectorState ? SectorState->GetObjectivesTotal() : 0;
	// Refresh when the registered total changes or a cached actor becomes invalid.
	// Do not require the actor count to match the total, so extra or unregistered
	// objectives do not force a world scan every frame.
	bool bCacheValid = bMissionObjectivesCached && CachedMissionObjectiveTotal == ExpectedTotal;
	for (int32 Index = 0; bCacheValid && Index < CachedMissionObjectives.Num(); ++Index)
	{
		if (!IsValid(CachedMissionObjectives[Index]))
		{
			bCacheValid = false;
		}
	}
	if (!bCacheValid)
	{
		RefreshMissionObjectives(World, ExpectedTotal);
	}
	if (CachedMissionObjectives.Num() == 0)
	{
		return;
	}
	const TArray<TObjectPtr<ASRStationObjective>>& Objectives = CachedMissionObjectives;
	int32 Completed = 0;
	for (const ASRStationObjective* Objective : Objectives)
	{
		if (Objective->IsCompleted())
		{
			++Completed;
		}
	}

	const float X = 40.0f;
	float Y = 42.0f;
	const float PanelW = 430.0f;
	const float PanelH = 42.0f + Objectives.Num() * 22.0f;
	DrawRect(FLinearColor(0.015f, 0.025f, 0.05f, 0.78f), X - 12.0f, Y - 10.0f, PanelW, PanelH);
	DrawRect(FLinearColor(0.35f, 0.72f, 0.95f, 0.85f), X - 12.0f, Y - 10.0f, 3.0f, PanelH);
	DrawLabel(FString::Printf(TEXT("STATION OBJECTIVES  %d / %d"), Completed, Objectives.Num()),
		X, Y, FLinearColor(0.55f, 0.86f, 1.0f), 1.02f);
	Y += 26.0f;
	for (const ASRStationObjective* Objective : Objectives)
	{
		const FLinearColor Colour = Objective->IsCompleted()
			? FLinearColor(0.45f, 0.95f, 0.58f) : FLinearColor(0.92f, 0.94f, 0.98f);
		DrawLabel(FString::Printf(TEXT("[%s] %s - %s"), Objective->IsCompleted() ? TEXT("X") : TEXT(" "),
			*Objective->GetObjectiveTitle().ToUpper(), *Objective->GetRoomName().ToUpper()),
			X, Y, Colour, 0.90f);
		Y += 22.0f;
	}
}

void ASRHUD::DrawEncounterStatus(float ScreenWidth, float ScreenHeight)
{
	const UWorld* World = GetWorld();
	if (!World)
	{
		return;
	}
	const ASRAlienWaveSpawner* Encounter = nullptr;
	for (TActorIterator<ASRAlienWaveSpawner> It(World); It; ++It)
	{
		if (IsValid(*It))
		{
			Encounter = *It;
			break;
		}
	}
	if (!Encounter)
	{
		return;
	}
	const ESRAlienEncounterState State = Encounter->GetEncounterState();
	if (State == ESRAlienEncounterState::Inactive)
	{
		return;
	}

	const float CenterX = ScreenWidth * 0.5f;
	if (State == ESRAlienEncounterState::Cleared)
	{
		DrawLabel(TEXT("ROBOT ALIEN ENCOUNTER CLEARED"), CenterX - 150.0f, 78.0f,
			FLinearColor(0.4f, 1.0f, 0.55f), 1.15f);
		return;
	}

	const int32 WaveNumber = Encounter->GetCurrentWaveNumber();
	const int32 TotalWaves = Encounter->GetTotalWaves();
	const FString WaveName = Encounter->GetCurrentWaveName().ToUpper();
	if (State == ESRAlienEncounterState::WaitingForWave)
	{
		DrawLabel(FString::Printf(TEXT("ALIEN WAVE %d / %d INCOMING"), WaveNumber, TotalWaves),
			CenterX - 140.0f, 78.0f, FLinearColor(1.0f, 0.72f, 0.3f), 1.15f);
		return;
	}

	if (Encounter->IsBossWave())
	{
		DrawLabel(FString::Printf(TEXT("ALIEN BOSS - %s - %d HOSTILES"), *WaveName, Encounter->GetRemainingEnemies()),
			CenterX - 170.0f, 78.0f, FLinearColor(1.0f, 0.42f, 0.32f), 1.15f);
		DrawBar(CenterX - 220.0f, 104.0f, 440.0f, 14.0f, Encounter->GetBossHealthFraction(),
			FLinearColor(0.95f, 0.22f, 0.18f));
	}
	else
	{
		DrawLabel(FString::Printf(TEXT("ALIEN WAVE %d / %d - %s - %d HOSTILES"),
			WaveNumber, TotalWaves, *WaveName, Encounter->GetRemainingEnemies()),
			CenterX - 210.0f, 78.0f, FLinearColor(1.0f, 0.72f, 0.3f), 1.15f);
	}
}

bool ASRHUD::GetActiveShockwaveWarning(const UWorld* World, FString& OutLabel, float& OutFraction)
{
	OutLabel.Reset();
	OutFraction = 0.0f;
	if (!World)
	{
		return false;
	}
	const ASREnemyCharacter* WarningBoss = nullptr;
	for (TActorIterator<ASREnemyCharacter> It(World); It; ++It)
	{
		if (IsValid(*It) && It->IsAlive() && It->IsBossShockwaveWarningActive())
		{
			WarningBoss = *It;
			break;
		}
	}
	if (!WarningBoss)
	{
		return false;
	}
	const float Remaining = FMath::Max(0.0f, WarningBoss->GetBossShockwaveWarningRemaining());
	const float Duration = FMath::Max(0.05f, WarningBoss->GetBossShockwaveWarningTime());
	OutFraction = FMath::Clamp(Remaining / Duration, 0.0f, 1.0f);
	OutLabel = TEXT("SHOCKWAVE INCOMING - GET BEHIND COVER");
	return true;
}

void ASRHUD::DrawShockwaveWarning(float ScreenWidth, float ScreenHeight)
{
	const UWorld* World = GetWorld();
	FString Label;
	float Fraction = 0.0f;
	if (!World || !GetActiveShockwaveWarning(World, Label, Fraction))
	{
		return;
	}
	const float Pulse = 0.8f + 0.2f * FMath::Abs(FMath::Sin(World->GetRealTimeSeconds() * 12.0f));
	const float CenterX = ScreenWidth * 0.5f;
	const float LabelY = ScreenHeight * 0.66f;
	// Dark panel keeps the warning readable over the bright test-room floor.
	DrawRect(FLinearColor(0.0f, 0.0f, 0.0f, 0.55f), CenterX - 260.0f, LabelY - 8.0f, 520.0f, 68.0f);
	float TextWidth = 0.0f;
	float TextHeight = 0.0f;
	GetTextSize(Label, TextWidth, TextHeight, GEngine ? GEngine->GetMediumFont() : nullptr, 1.35f);
	DrawLabel(Label, CenterX - TextWidth * 0.5f, LabelY,
		FLinearColor(1.0f, 0.28f, 0.18f, Pulse), 1.35f);
	DrawBar(CenterX - 220.0f, LabelY + 40.0f, 440.0f, 12.0f, Fraction,
		FLinearColor(1.0f, 0.45f, 0.18f, Pulse));
}

bool ASRHUD::GetActiveAcidWarning(const UWorld* World, FString& OutLabel, float& OutFraction)
{
	OutLabel.Reset();
	OutFraction = 0.0f;
	if (!World)
	{
		return false;
	}
	const ASREnemyCharacter* WarningBoss = nullptr;
	for (TActorIterator<ASREnemyCharacter> It(World); It; ++It)
	{
		if (IsValid(*It) && It->IsAlive() && It->IsBossAcidWarningActive())
		{
			WarningBoss = *It;
			break;
		}
	}
	if (!WarningBoss)
	{
		return false;
	}
	const float Remaining = FMath::Max(0.0f, WarningBoss->GetBossAcidWarningRemaining());
	const float Duration = FMath::Max(0.05f, WarningBoss->GetBossAcidWarningTime());
	OutFraction = FMath::Clamp(Remaining / Duration, 0.0f, 1.0f);
	OutLabel = TEXT("ACID POOL INCOMING - MOVE OUT");
	return true;
}

FSRWarningHudLayout ASRHUD::GetAcidWarningLayout(float ScreenWidth, float ScreenHeight,
	float LabelWidth, float LabelHeight, float Pulse)
{
	const float ClampedPulse = FMath::Clamp(Pulse, 0.0f, 1.0f);
	const float CenterX = ScreenWidth * 0.5f;
	const float LabelY = ScreenHeight * 0.72f;
	FSRWarningHudLayout Layout;
	// Dark panel keeps the warning readable over the bright test-room floor.
	Layout.BackingX = CenterX - 240.0f;
	Layout.BackingY = LabelY - 8.0f;
	Layout.BackingWidth = 480.0f;
	Layout.BackingHeight = 68.0f;
	Layout.BackingColour = FLinearColor(0.0f, 0.0f, 0.0f, 0.55f);
	Layout.LabelX = CenterX - LabelWidth * 0.5f;
	Layout.LabelY = LabelY;
	Layout.LabelWidth = LabelWidth;
	Layout.LabelHeight = LabelHeight;
	Layout.LabelColour = FLinearColor(0.55f, 1.0f, 0.25f, ClampedPulse);
	Layout.BarX = CenterX - 220.0f;
	Layout.BarY = LabelY + 40.0f;
	Layout.BarWidth = 440.0f;
	Layout.BarHeight = 12.0f;
	Layout.BarColour = FLinearColor(0.65f, 1.0f, 0.2f, ClampedPulse);
	return Layout;
}

void ASRHUD::DrawAcidWarning(float ScreenWidth, float ScreenHeight)
{
	const UWorld* World = GetWorld();
	FString Label;
	float Fraction = 0.0f;
	if (!World || !GetActiveAcidWarning(World, Label, Fraction))
	{
		return;
	}
	const float Pulse = 0.8f + 0.2f * FMath::Abs(FMath::Sin(World->GetRealTimeSeconds() * 12.0f));
	float TextWidth = 0.0f;
	float TextHeight = 0.0f;
	GetTextSize(Label, TextWidth, TextHeight, GEngine ? GEngine->GetMediumFont() : nullptr, 1.35f);
	const FSRWarningHudLayout Layout = GetAcidWarningLayout(ScreenWidth, ScreenHeight, TextWidth, TextHeight, Pulse);
	DrawRect(Layout.BackingColour, Layout.BackingX, Layout.BackingY, Layout.BackingWidth, Layout.BackingHeight);
	DrawLabel(Label, Layout.LabelX, Layout.LabelY, Layout.LabelColour, 1.35f);
	DrawBar(Layout.BarX, Layout.BarY, Layout.BarWidth, Layout.BarHeight, Fraction, Layout.BarColour);
}

void ASRHUD::DrawBenchPanel(const ASRMarineCharacter* Marine, float ScreenWidth, float ScreenHeight)
{
	if (!Marine)
	{
		return;
	}
	const float PanelX = 50.0f;
	const float PanelY = 118.0f;
	const float PanelW = 760.0f;
	const float PanelH = 466.0f;
	DrawRect(FLinearColor(0.02f, 0.03f, 0.05f, 0.90f), PanelX, PanelY, PanelW, PanelH);
	DrawRect(FLinearColor(0.85f, 0.58f, 0.16f, 0.95f), PanelX, PanelY, PanelW, 3.0f);

	const USRWeaponInventoryComponent* Inventory = Marine->GetWeaponInventory();
	const ASRWeaponBase* Weapon = Marine->GetEquippedWeapon();
	const int32 Alloy = Inventory ? Inventory->GetAlloy() : 0;
	const int32 LooseCount = Inventory ? Inventory->GetPartCount() : 0;
	const int32 MaxParts = Inventory ? Inventory->GetMaxParts() : 0;

	float X = PanelX + 22.0f;
	float Y = PanelY + 14.0f;
	const FLinearColor White(0.90f, 0.94f, 0.98f);
	const FLinearColor Gold(1.0f, 0.80f, 0.32f);
	const FLinearColor Dim(0.66f, 0.72f, 0.78f);

	DrawLabel(TEXT("WEAPON BENCH"), X, Y, Gold, 1.45f);
	DrawLabel(FString::Printf(TEXT("ALLOY %d   LOOSE %d / %d"), Alloy, LooseCount, MaxParts),
		PanelX + 540.0f, Y + 5.0f, Gold, 1.0f);
	Y += 34.0f;

	FString WeaponName = Weapon ? Weapon->GetName() : FString(TEXT("NO WEAPON"));
	if (Weapon && Weapon->IsCatalogWeapon())
	{
		if (const FSRWeaponDefinition* Def = SRWeaponCatalog::FindWeapon(Weapon->GetCatalogWeaponId()))
		{
			WeaponName = Def->DisplayName;
		}
	}
	DrawLabel(FString::Printf(TEXT("WEAPON: %s   [Q] SWITCH"), *WeaponName), X, Y, White, 1.0f);
	Y += 26.0f;

	const int32 SelectedSlot = Marine->GetBenchSelectedSlot();
	for (int32 Index = 0; Index < SRWeaponCatalog::NumModSlots; ++Index)
	{
		const ESRWeaponModSlot Slot = SRWeaponCatalog::SlotFromIndex(Index);
		const FSRPartInstance* Part = Weapon ? Weapon->GetEquippedPart(Slot) : nullptr;
		FString PartText = TEXT("-- EMPTY --");
		if (Part)
		{
			const FSRPartDefinition* Def = SRWeaponCatalog::FindPart(Part->PartId);
			PartText = FString::Printf(TEXT("%s [%s] LV%d"),
				Def ? *Def->DisplayName : *Part->PartId.ToString(),
				Def ? *SRWeaponCatalog::GetRarityName(Def->Rarity) : TEXT("?"), Part->UpgradeLevel);
		}
		const bool bSelected = Index == SelectedSlot;
		DrawLabel(FString::Printf(TEXT("%s %d  %s: %s"), bSelected ? TEXT(">") : TEXT(" "), Index + 1,
			*SRWeaponCatalog::GetSlotName(Slot).ToUpper(), *PartText),
			X, Y, bSelected ? Gold : White, 1.0f);
		Y += 22.0f;
	}

	Y += 6.0f;
	DrawRect(FLinearColor(0.45f, 0.50f, 0.56f, 0.7f), X, Y, PanelW - 44.0f, 1.0f);
	Y += 10.0f;
	DrawLabel(FString::Printf(TEXT("LOOSE PARTS (%d)   [F] NEXT LOOSE PART"), LooseCount), X, Y, FLinearColor(0.70f, 0.90f, 1.0f), 1.0f);
	Y += 24.0f;

	const FSRPartInstance* Loose = Inventory ? Inventory->FindPart(Marine->GetBenchSelectedLooseSerial()) : nullptr;
	if (Loose)
	{
		const FSRPartDefinition* Def = SRWeaponCatalog::FindPart(Loose->PartId);
		const FString PartName = Def ? Def->DisplayName : Loose->PartId.ToString();
		const int32 NextCost = Loose->UpgradeLevel < SRWeaponCatalog::MaxUpgradeLevel
			? SRWeaponCatalog::GetUpgradeCost(Loose->UpgradeLevel + 1) : 0;
		const int32 ScrapYield = Def ? SRWeaponCatalog::GetScrapYield(Def->Rarity) : 0;
		DrawLabel(FString::Printf(TEXT("> %s [%s] LV%d   UPGRADE %s   SCRAP +%d ALLOY"),
			*PartName, Def ? *SRWeaponCatalog::GetRarityName(Def->Rarity) : TEXT("?"), Loose->UpgradeLevel,
			NextCost > 0 ? *FString::Printf(TEXT("(%d ALLOY)"), NextCost) : TEXT("(MAX)"), ScrapYield),
			X, Y, Gold, 0.95f);
	}
	else
	{
		DrawLabel(TEXT("> NO LOOSE PARTS IN INVENTORY"), X, Y, Dim, 1.0f);
	}
	Y += 28.0f;

	int32 FittedCost = 0;
	if (Weapon)
	{
		if (const FSRPartInstance* Fitted = Weapon->GetEquippedPart(SRWeaponCatalog::SlotFromIndex(SelectedSlot)))
		{
			if (Fitted->UpgradeLevel < SRWeaponCatalog::MaxUpgradeLevel)
			{
				FittedCost = SRWeaponCatalog::GetUpgradeCost(Fitted->UpgradeLevel + 1);
			}
		}
	}
	DrawLabel(FString::Printf(TEXT("[V] UPGRADE FITTED PART %s    [U] UPGRADE LOOSE    [G] SCRAP LOOSE"),
		FittedCost > 0 ? *FString::Printf(TEXT("(%d ALLOY)"), FittedCost) : TEXT("(FULL OR EMPTY)")),
		X, Y, White, 0.95f);
	Y += 22.0f;
	DrawLabel(TEXT("[1-6] SELECT SLOT   [E/Z] SWAP PART   [Q] SWITCH WEAPON   [F] NEXT LOOSE   [B] CLOSE"),
		X, Y, Dim, 0.9f);
	Y += 26.0f;

	if (Marine->GetStationNoticeRemaining() > 0.0f)
	{
		DrawLabel(Marine->GetStationNotice(), X, Y, FLinearColor(1.0f, 0.86f, 0.48f), 0.95f);
	}
}

void ASRHUD::DrawLoadoutScreen(const ASRPlayerController* PC, const ASRMarineCharacter* Marine, float ScreenWidth, float ScreenHeight)
{
	if (!PC || !PC->IsLoadoutScreenOpen())
	{
		return;
	}
	const float PanelW = 1160.0f;
	const float PanelH = 600.0f;
	const float PanelX = FMath::Max(20.0f, (ScreenWidth - PanelW) * 0.5f);
	const float PanelY = FMath::Max(24.0f, (ScreenHeight - PanelH) * 0.5f - 24.0f);
	DrawRect(FLinearColor(0.02f, 0.03f, 0.05f, 0.94f), PanelX, PanelY, PanelW, PanelH);
	DrawRect(FLinearColor(0.35f, 0.72f, 0.95f, 0.95f), PanelX, PanelY, PanelW, 3.0f);

	const FLinearColor White(0.90f, 0.94f, 0.98f);
	const FLinearColor Cyan(0.55f, 0.86f, 1.0f);
	const FLinearColor Gold(1.0f, 0.80f, 0.32f);
	const FLinearColor Dim(0.66f, 0.72f, 0.78f);
	const FLinearColor Green(0.45f, 0.95f, 0.58f);
	const float TopY = PanelY + 16.0f;
	const int32 Rank = PC->GetProgressionRank();
	const int32 Experience = PC->GetProgressionExperience();
	const int32 NextRankXP = FSRMarineProfile::GetTotalExperienceForRank(Rank + 1);

	DrawLabel(TEXT("PRE-DEPLOY LOADOUT"), PanelX + 24.0f, TopY, Cyan, 1.55f);
	DrawLabel(FString::Printf(TEXT("RANK %d   XP %d / %d   SKILL POINTS %d   CREDITS %d"),
		Rank, Experience, NextRankXP, PC->GetProgressionSkillPoints(), PC->GetProgressionCurrency()),
		PanelX + 330.0f, TopY + 8.0f, Gold, 1.0f);
	DrawLabel(TEXT("[P] CONFIRM DEPLOY   [H] CLOSE"), PanelX + 880.0f, TopY + 8.0f, Gold, 0.9f);
	const float ColumnY = TopY + 48.0f;
	DrawRect(FLinearColor(0.35f, 0.72f, 0.95f, 0.35f), PanelX + 24.0f, ColumnY - 8.0f, PanelW - 48.0f, 1.0f);

	// Left column: loadout choices.
	{
		float X = PanelX + 24.0f;
		float Y = ColumnY;
		const int32 PresetCount = USRTunables::GetPresetCount();
		const int32 PresetIndex = FMath::Clamp(PC->GetPendingLoadoutPreset(), 0, FMath::Max(0, PresetCount - 1));
		const FSRLoadoutPreset Preset = USRTunables::GetPreset(PresetIndex);

		DrawLabel(TEXT("LOADOUT"), X, Y, Cyan, 1.2f);
		Y += 28.0f;
		DrawLabel(FString::Printf(TEXT("ARMOR  [J]  %s (%d/%d)"), *Preset.DisplayName, PresetIndex + 1, PresetCount),
			X, Y, White, 1.05f);
		Y += 22.0f;
		DrawLabel(FString::Printf(TEXT("SPEED %.2f  RESIST %.0f%%  GRENADES %d  VAULT %.2f"),
			Preset.SpeedScale, Preset.DamageResistance * 100.0f, Preset.GrenadeCount, Preset.VaultHeightScale),
			X, Y, Dim, 0.88f);
		Y += 30.0f;

		const FName OutfitId = PC->GetPendingLoadoutOutfit();
		FString OutfitName = OutfitId.ToString();
		if (const FSRCustomizationOutfit* Outfit = USRCustomizationLibrary::FindOutfit(OutfitId))
		{
			OutfitName = Outfit->DisplayName;
		}
		DrawLabel(FString::Printf(TEXT("OUTFIT [N]  %s"), *OutfitName), X, Y, White, 1.0f);
		Y += 22.0f;
		DrawLabel(FString::Printf(TEXT("  %s"), *OutfitId.ToString()), X, Y, Dim, 0.82f);
		Y += 28.0f;

		const FName PaletteId = PC->GetPendingLoadoutPalette();
		FString PaletteName = PaletteId.ToString();
		if (const FSRCustomizationPalette* Palette = USRCustomizationLibrary::FindPalette(PaletteId))
		{
			PaletteName = Palette->DisplayName;
		}
		DrawLabel(FString::Printf(TEXT("PALETTE [L]  %s"), *PaletteName), X, Y, White, 1.0f);
		Y += 22.0f;
		DrawLabel(FString::Printf(TEXT("  %s   unlocked palettes can be cycled"), *PaletteId.ToString()), X, Y, Dim, 0.82f);
		Y += 28.0f;

		const FName WeaponId = PC->GetPendingLoadoutWeapon();
		FString WeaponName = WeaponId.ToString();
		if (const FSRWeaponDefinition* Definition = SRWeaponCatalog::FindWeapon(WeaponId))
		{
			WeaponName = Definition->DisplayName;
		}
		DrawLabel(FString::Printf(TEXT("WEAPON [M]  %s"), *WeaponName), X, Y, White, 1.0f);
		Y += 22.0f;
		DrawLabel(FString::Printf(TEXT("  %s"), *WeaponId.ToString()), X, Y, Dim, 0.82f);
		Y += 32.0f;

		DrawRect(FLinearColor(0.45f, 0.50f, 0.56f, 0.5f), X, Y, 330.0f, 1.0f);
		Y += 12.0f;
		DrawLabel(TEXT("Armor changes speed, vault and grenades."), X, Y, Dim, 0.86f);
		Y += 18.0f;
		DrawLabel(TEXT("Palettes and weapons follow saved unlocks."), X, Y, Dim, 0.86f);
		Y += 18.0f;
		DrawLabel(TEXT("Skills and store choices save at once."), X, Y, Dim, 0.86f);
	}

	// Middle column: skill tree.
	DrawRect(FLinearColor(0.45f, 0.50f, 0.56f, 0.5f), PanelX + 370.0f, ColumnY, 1.0f, 448.0f);
	{
		float X = PanelX + 390.0f;
		float Y = ColumnY;
		DrawLabel(TEXT("SKILL TREE  [F1] NEXT  [F2] BUY"), X, Y, Cyan, 1.2f);
		Y += 28.0f;
		const TArray<FSRMarineSkillDefinition>& Skills = SRMetaProgression::GetSkills();
		const int32 Selected = FMath::Clamp(PC->GetSelectedSkillIndex(), 0, FMath::Max(0, Skills.Num() - 1));
		for (int32 Index = 0; Index < Skills.Num(); ++Index)
		{
			const FSRMarineSkillDefinition& Skill = Skills[Index];
			const int32 SkillRank = PC->GetPlayerSkillRank(Skill.Id);
			const bool bSelected = Index == Selected;
			const bool bPrereqMet = Skill.PrerequisiteId.IsNone()
				|| PC->GetPlayerSkillRank(Skill.PrerequisiteId) >= Skill.PrerequisiteRank;
			FString ReqText;
			if (!Skill.PrerequisiteId.IsNone())
			{
				const FSRMarineSkillDefinition* Prereq = SRMetaProgression::FindSkill(Skill.PrerequisiteId);
				ReqText = FString::Printf(TEXT("  NEEDS %s %d"), Prereq ? *Prereq->DisplayName.ToUpper() : TEXT("PREREQ"), Skill.PrerequisiteRank);
			}
			const FString RankText = FString::Printf(TEXT("%s %s  RANK %d/%d%s"),
				bSelected ? TEXT(">") : TEXT(" "), *Skill.DisplayName.ToUpper(), SkillRank, Skill.MaxRank,
				SkillRank >= Skill.MaxRank ? TEXT("  MAX") : (bPrereqMet ? TEXT("") : *ReqText));
			DrawLabel(RankText, X, Y, bSelected ? Gold : (bPrereqMet ? White : Dim), 1.0f);
			Y += 20.0f;
			DrawLabel(FString::Printf(TEXT("   %s"), *Skill.Description), X, Y, Dim, 0.84f);
			Y += 30.0f;
		}
		Y += 4.0f;
		DrawLabel(FString::Printf(TEXT("AVAILABLE SKILL POINTS: %d"), PC->GetProgressionSkillPoints()), X, Y,
			PC->GetProgressionSkillPoints() > 0 ? Green : Dim, 1.0f);
		Y += 22.0f;
		DrawLabel(TEXT("Each rank costs 1 skill point. Two advanced nodes need their root."), X, Y, Dim, 0.82f);
	}

	// Right column: Quartermaster.
	DrawRect(FLinearColor(0.45f, 0.50f, 0.56f, 0.5f), PanelX + 750.0f, ColumnY, 1.0f, 448.0f);
	{
		float X = PanelX + 770.0f;
		float Y = ColumnY;
		DrawLabel(TEXT("QUARTERMASTER  [F3] NEXT  [F4] BUY"), X, Y, Cyan, 1.2f);
		Y += 28.0f;
		const TArray<FSRQuartermasterItem>& Items = SRMetaProgression::GetQuartermasterItems();
		const int32 Selected = FMath::Clamp(PC->GetSelectedQuartermasterIndex(), 0, FMath::Max(0, Items.Num() - 1));
		const FName SelectedId = PC->GetSelectedQuartermasterItemId();
		const FSRQuartermasterItem* Item = SRMetaProgression::FindQuartermasterItem(SelectedId);
		if (Item)
		{
			const bool bOwned = PC->IsQuartermasterItemOwned(Item->Id);
			const bool bAffordable = PC->GetProgressionCurrency() >= Item->Cost;
			DrawLabel(FString::Printf(TEXT("%s (%d/%d)"), *Item->Kind, Selected + 1, Items.Num()), X, Y, Dim, 0.86f);
			Y += 22.0f;
			DrawLabel(Item->DisplayName, X, Y, White, 1.25f);
			Y += 28.0f;
			DrawLabel(FString::Printf(TEXT("  %s"), *Item->TargetId.ToString()), X, Y, Dim, 0.84f);
			Y += 26.0f;
			DrawLabel(bOwned ? TEXT("OWNED") : FString::Printf(TEXT("COST %d CREDITS"), Item->Cost), X, Y,
				bOwned ? Green : (bAffordable ? Gold : FLinearColor(1.0f, 0.42f, 0.32f)), 1.05f);
			Y += 32.0f;
			DrawLabel(Item->Kind == TEXT("WEAPON")
				? TEXT("Unlocks this catalog weapon for the pre-deploy loadout.")
				: TEXT("Unlocks this in-game palette for every outfit."), X, Y, Dim, 0.84f);
			Y += 20.0f;
			DrawLabel(TEXT("IAP store palettes are not sold for credits."), X, Y, Dim, 0.84f);
			Y += 32.0f;
		}
		DrawRect(FLinearColor(0.45f, 0.50f, 0.56f, 0.5f), X, Y, 340.0f, 1.0f);
		Y += 12.0f;
		DrawLabel(TEXT("Mission clears grant XP and credits."), X, Y, Dim, 0.86f);
		Y += 18.0f;
		DrawLabel(TEXT("New ranks grant one skill point each."), X, Y, Dim, 0.86f);
		Y += 18.0f;
		DrawLabel(TEXT("Purchases and loadout saves persist to your Marine."), X, Y, Dim, 0.86f);
	}

	DrawRect(FLinearColor(0.45f, 0.50f, 0.56f, 0.5f), PanelX + 24.0f, PanelY + PanelH - 64.0f, PanelW - 48.0f, 1.0f);
	DrawLabel(TEXT("[J] ARMOR   [L] PALETTE   [N] OUTFIT   [M] WEAPON   [F1/F2] SKILL SELECT/BUY   [F3/F4] STORE SELECT/BUY   [P] CONFIRM   [H] CLOSE"),
		PanelX + 24.0f, PanelY + PanelH - 50.0f, Dim, 0.86f);
	if (Marine && Marine->GetStationNoticeRemaining() > 0.0f)
	{
		DrawLabel(Marine->GetStationNotice(), PanelX + 24.0f, PanelY + PanelH - 28.0f,
			FLinearColor(1.0f, 0.86f, 0.48f), 0.92f);
	}
}

void ASRHUD::DrawSectorMap(const ASRPlayerController* PC, const ASRMarineCharacter* Marine, float ScreenWidth, float ScreenHeight)
{
	if (!PC)
	{
		return;
	}
	const float PanelW = FMath::Min(1120.0f, FMath::Max(760.0f, ScreenWidth - 80.0f));
	const float PanelH = FMath::Min(620.0f, FMath::Max(460.0f, ScreenHeight - 80.0f));
	const float PanelX = (ScreenWidth - PanelW) * 0.5f;
	const float PanelY = (ScreenHeight - PanelH) * 0.5f;
	const FLinearColor White(0.90f, 0.94f, 0.98f);
	const FLinearColor Cyan(0.55f, 0.86f, 1.0f);
	const FLinearColor Gold(1.0f, 0.80f, 0.32f);
	const FLinearColor Dim(0.62f, 0.70f, 0.78f);
	const FLinearColor Green(0.45f, 0.95f, 0.58f);

	DrawRect(FLinearColor(0.015f, 0.025f, 0.05f, 0.95f), PanelX, PanelY, PanelW, PanelH);
	DrawRect(FLinearColor(0.35f, 0.72f, 0.95f, 0.95f), PanelX, PanelY, PanelW, 3.0f);
	DrawLabel(TEXT("SECTOR MAP"), PanelX + 28.0f, PanelY + 20.0f, Cyan, 1.65f);
	DrawLabel(TEXT("SECTOR RECLAMATION NETWORK // SELECT A STATION"), PanelX + 260.0f, PanelY + 30.0f, Dim, 0.95f);
	DrawLabel(FString::Printf(TEXT("RANK %d   CENTER %d CREDITS"), PC->GetProgressionRank(), PC->GetProgressionCurrency()),
		PanelX + PanelW - 330.0f, PanelY + 30.0f, Gold, 0.95f);

	const float ColumnY = PanelY + 78.0f;
	const float ColumnH = PanelH - 148.0f;
	const float LeftX = PanelX + 28.0f;
	const float LeftW = (PanelW - 84.0f) * 0.56f;
	const float RightX = LeftX + LeftW + 28.0f;
	const float RightW = PanelW - 56.0f - LeftW;

	// Left column: stations.
	DrawRect(FLinearColor(0.35f, 0.72f, 0.95f, 0.30f), LeftX, ColumnY - 8.0f, LeftW, 1.0f);
	DrawLabel(TEXT("STATION SELECT"), LeftX, ColumnY, Cyan, 1.2f);
	float Y = ColumnY + 32.0f;
	const TArray<FSRSectorStationDefinition>& Stations = SRSector::GetStations();
	const int32 Selected = PC->GetSectorSelectedStationIndex();
	for (int32 Index = 0; Index < Stations.Num(); ++Index)
	{
		const FSRSectorStationDefinition& Station = Stations[Index];
		const bool bSelected = Index == Selected;
		DrawRect(bSelected ? FLinearColor(0.16f, 0.30f, 0.42f, 0.85f) : FLinearColor(0.04f, 0.06f, 0.09f, 0.85f),
			LeftX, Y, LeftW, 78.0f);
		DrawRect(bSelected ? Gold : FLinearColor(0.22f, 0.28f, 0.34f, 0.8f), LeftX, Y, 4.0f, 78.0f);
		DrawLabel(FString::Printf(TEXT("%s %s"), bSelected ? TEXT(">") : TEXT(" "), *Station.DisplayName.ToUpper()),
			LeftX + 16.0f, Y + 10.0f, bSelected ? Gold : White, 1.05f);
		DrawLabel(Station.Summary, LeftX + 16.0f, Y + 34.0f, Dim, 0.86f);
		DrawLabel(FString::Printf(TEXT("SEED %d   %s"), Station.Seed, Station.bCorporate ? TEXT("CORPORATE") : TEXT("DERELICT")),
			LeftX + 16.0f, Y + 54.0f, bSelected ? Cyan : Dim, 0.82f);
		Y += 90.0f;
	}
	DrawLabel(FString::Printf(TEXT("%d STATIONS AVAILABLE"), Stations.Num()), LeftX, ColumnY + ColumnH - 26.0f, Dim, 0.86f);

	// Right column: the active quest.
	DrawRect(FLinearColor(0.35f, 0.72f, 0.95f, 0.30f), RightX, ColumnY - 8.0f, RightW, 1.0f);
	DrawLabel(TEXT("QUEST"), RightX, ColumnY, Cyan, 1.2f);
	Y = ColumnY + 32.0f;
	const ASRSectorGameState* SectorState = PC->GetWorld() ? PC->GetWorld()->GetGameState<ASRSectorGameState>() : nullptr;
	const ESRSectorQuestStatus QuestStatus = SectorState
		? SectorState->GetQuestStatus() : FSRSectorRuntimeState::Get().QuestStatus;
	const FString MissionSummary = SectorState
		? SectorState->GetLastMissionSummary() : FSRSectorRuntimeState::Get().LastMissionSummary;
	const FLinearColor StatusColour = QuestStatus == ESRSectorQuestStatus::Completed ? Green
		: (QuestStatus == ESRSectorQuestStatus::Active ? Gold : Dim);

	DrawLabel(SRSector::GetQuestTitle(), RightX, Y, White, 1.1f);
	Y += 28.0f;
	DrawLabel(SRSector::GetQuestDescription(), RightX, Y, Dim, 0.88f);
	Y += 44.0f;
	DrawLabel(FString::Printf(TEXT("STATUS: %s"), SRSector::GetQuestStatusLabel(QuestStatus)), RightX, Y, StatusColour, 1.05f);
	Y += 28.0f;
	if (QuestStatus == ESRSectorQuestStatus::Completed && !MissionSummary.IsEmpty())
	{
		DrawLabel(FString::Printf(TEXT("LAST MISSION: %s"), *MissionSummary), RightX, Y, Green, 0.86f);
		Y += 24.0f;
	}
	if (const FSRSectorStationDefinition* Station = SRSector::GetStation(Selected))
	{
		DrawRect(FLinearColor(0.45f, 0.50f, 0.56f, 0.5f), RightX, Y + 8.0f, RightW - 16.0f, 1.0f);
		Y += 24.0f;
		DrawLabel(TEXT("DEPLOYMENT"), RightX, Y, Cyan, 0.95f);
		Y += 22.0f;
		DrawLabel(FString::Printf(TEXT("DESTINATION  %s"), *Station->DisplayName), RightX, Y, White, 0.95f);
		Y += 22.0f;
		DrawLabel(TEXT("OBJECTIVE  CLEAR ENCOUNTER + ROOM OBJECTIVES"), RightX, Y, Dim, 0.86f);
	}

	DrawRect(FLinearColor(0.45f, 0.50f, 0.56f, 0.5f), PanelX + 24.0f, PanelY + PanelH - 58.0f, PanelW - 48.0f, 1.0f);
	DrawLabel(TEXT("[LEFT / RIGHT] SELECT STATION    [ENTER] DEPLOY    [H] PRE-DEPLOY LOADOUT"),
		PanelX + 28.0f, PanelY + PanelH - 40.0f, Dim, 0.92f);
	if (Marine && Marine->GetStationNoticeRemaining() > 0.0f)
	{
		DrawLabel(Marine->GetStationNotice(), PanelX + 28.0f, PanelY + PanelH - 22.0f, Gold, 0.86f);
	}
}

void ASRHUD::DrawBar(float X, float Y, float Width, float Height, float Fraction, const FLinearColor& FillColour)
{
	const float ClampedFraction = FMath::Clamp(Fraction, 0.0f, 1.0f);
	DrawRect(FLinearColor(0.0f, 0.0f, 0.0f, 0.55f), X, Y, Width, Height);
	DrawRect(FillColour, X, Y, Width * ClampedFraction, Height);
}

void ASRHUD::DrawLabel(const FString& Text, float X, float Y, const FLinearColor& Colour, float Scale)
{
	UFont* Font = GEngine ? GEngine->GetMediumFont() : nullptr;
	DrawText(Text, Colour, X, Y, Font, Scale, false);
}
