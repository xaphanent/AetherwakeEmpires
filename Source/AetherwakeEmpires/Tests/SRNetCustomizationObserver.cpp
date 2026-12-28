#include "Tests/SRNetCustomizationObserver.h"

#include "AetherwakeEmpires.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/PlayerController.h"
#include "HAL/PlatformMisc.h"
#include "Kismet/KismetSystemLibrary.h"
#include "Materials/MaterialInterface.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Player/SRMarineCharacter.h"
#include "Tests/SRNetCustomizationTest.h"
#include "Tests/SRNetTestSwitch.h"
#include "TimerManager.h"

namespace
{
	const FName ObserverPaletteId(TEXT("EmberGuard"));
	const FName ObserverOutfitId(TEXT("marine_armor_heavy"));
	const FName ObserverStarterPaletteId(TEXT("StandardIssue"));
	const FName ObserverStarterOutfitId(TEXT("marine_armor_medium"));

	FString ObserverMeshName(const ASRMarineCharacter* Marine)
	{
		const USkeletalMeshComponent* Mesh = Marine ? Marine->GetMesh() : nullptr;
		const USkeletalMesh* Asset = Mesh ? Mesh->GetSkeletalMeshAsset() : nullptr;
		return Asset ? Asset->GetName() : TEXT("none");
	}

	FString ObserverMaterialName(const UMaterialInterface* Material)
	{
		return Material ? Material->GetName() : TEXT("none");
	}

	int32 ObserverMaterialSlotCount(const ASRMarineCharacter* Marine)
	{
		const USkeletalMeshComponent* Mesh = Marine ? Marine->GetMesh() : nullptr;
		return Mesh ? Mesh->GetNumMaterials() : 0;
	}

	bool ObserverAllSlotsUseMaterial(const ASRMarineCharacter* Marine, const FString& ExpectedName)
	{
		const USkeletalMeshComponent* Mesh = Marine ? Marine->GetMesh() : nullptr;
		if (!Mesh || Mesh->GetNumMaterials() <= 0)
		{
			return false;
		}
		for (int32 SlotIndex = 0; SlotIndex < Mesh->GetNumMaterials(); ++SlotIndex)
		{
			const UMaterialInterface* Material = Mesh->GetMaterial(SlotIndex);
			if (!Material || Material->GetName() != ExpectedName)
			{
				return false;
			}
		}
		return true;
	}
}

ASRNetCustomizationObserver::ASRNetCustomizationObserver()
{
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.TickInterval = 0.0f;
}

void ASRNetCustomizationObserver::Check(bool bCondition, const FString& Step, const FString& Detail)
{
	++Checks;
	const FString Line = FString::Printf(TEXT("%s  %-46s %s"), bCondition ? TEXT("PASS") : TEXT("FAIL"), *Step, *Detail);
	Results.Add(Line);
	if (bCondition)
	{
		UE_LOG(LogAetherwakeEmpires, Log, TEXT("[CustomizationObserve] %s"), *Line);
	}
	else
	{
		++Failures;
		UE_LOG(LogAetherwakeEmpires, Error, TEXT("[CustomizationObserve] %s"), *Line);
	}
}

APlayerController* ASRNetCustomizationObserver::FindLocalController() const
{
	UWorld* World = GetWorld();
	if (!World)
	{
		return nullptr;
	}
	for (FConstPlayerControllerIterator It = World->GetPlayerControllerIterator(); It; ++It)
	{
		APlayerController* PC = It->Get();
		if (PC && PC->IsLocalController() && PC->GetLocalPlayer() != nullptr)
		{
			return PC;
		}
	}
	return nullptr;
}

ASRMarineCharacter* ASRNetCustomizationObserver::FindLocalMarine() const
{
	APlayerController* PC = FindLocalController();
	return PC ? Cast<ASRMarineCharacter>(PC->GetPawn()) : nullptr;
}

ASRNetCustomizationTest* ASRNetCustomizationObserver::FindTestActor() const
{
	UWorld* World = GetWorld();
	if (!World)
	{
		return nullptr;
	}
	for (TActorIterator<ASRNetCustomizationTest> It(World); It; ++It)
	{
		return *It;
	}
	return nullptr;
}

void ASRNetCustomizationObserver::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	if (bFinished)
	{
		return;
	}

	TotalTime += DeltaSeconds;
	StageTime += DeltaSeconds;

	if (TotalTime > 60.0f)
	{
		Check(false, TEXT("client runtime outfit check completes"), TEXT("timeout after 60 s"));
		Finish();
		return;
	}

	if (!Marine)
	{
		Marine = FindLocalMarine();
	}
	if (!TestActor)
	{
		TestActor = FindTestActor();
	}
	if (!Marine || !TestActor)
	{
		return;
	}

	if (TestActor->GetCommandSeq() != LastCommandSeq && TestActor->GetCommandedCase() != 0)
	{
		LastCommandSeq = TestActor->GetCommandSeq();
		ActiveCase = TestActor->GetCommandedCase();
		bStepRequested = false;
		bStepChecked = false;
		StageTime = 0.0f;
		PreviousMesh = ObserverMeshName(Marine);

		if (ActiveCase == 1)
		{
			const bool bRequested = Marine->ApplyLoadoutPalette(ObserverPaletteId);
			bStepRequested = bRequested;
			UE_LOG(LogAetherwakeEmpires, Warning,
				TEXT("[CustomizationObserve] step 1 palette %s requested (accepted %d) at %.3f s, mesh %s, palette %s."),
				*ObserverPaletteId.ToString(), bRequested ? 1 : 0, TotalTime, *PreviousMesh,
				*Marine->GetLoadoutPaletteId().ToString());
		}
		else if (ActiveCase == 2)
		{
			const bool bRequested = Marine->ApplyLoadoutOutfit(ObserverOutfitId);
			bStepRequested = bRequested;
			UE_LOG(LogAetherwakeEmpires, Warning,
				TEXT("[CustomizationObserve] step 2 outfit %s requested (accepted %d) at %.3f s, mesh %s, palette %s."),
				*ObserverOutfitId.ToString(), bRequested ? 1 : 0, TotalTime, *PreviousMesh,
				*Marine->GetLoadoutPaletteId().ToString());
		}
	}

	if (ActiveCase == 1 && bStepRequested && !bStepChecked)
	{
		const FString Material = ObserverMaterialName(Marine->GetAppliedPaletteMaterial());
		const bool bPaletteReady = Marine->GetLoadoutPaletteId() == ObserverPaletteId
			&& Marine->GetLoadoutOutfitId() == ObserverStarterOutfitId
			&& Material == TEXT("MI_MarineColor_EmberGuard")
			&& ObserverAllSlotsUseMaterial(Marine, TEXT("MI_MarineColor_EmberGuard"));
		if (!bPaletteReady)
		{
			if (StageTime > 20.0f)
			{
				Check(false, TEXT("client copy applies the selected palette material"),
					FString::Printf(TEXT("palette %s, material %s (expected MI_MarineColor_EmberGuard), slot0 match %d, all slots match %d, slots %d / %d, timeout"),
						*Marine->GetLoadoutPaletteId().ToString(), *Material,
						Marine->GetMesh() && Marine->GetMesh()->GetMaterial(0) == Marine->GetAppliedPaletteMaterial() ? 1 : 0,
						ObserverAllSlotsUseMaterial(Marine, TEXT("MI_MarineColor_EmberGuard")) ? 1 : 0,
						0, ObserverMaterialSlotCount(Marine)));
				bStepChecked = true;
				Marine->Server_ConfirmCustomizationStep(TestActor->GetCommandSeq());
				++CompletedCases;
			}
			return;
		}
		const int32 SlotCount = ObserverMaterialSlotCount(Marine);
		const bool bSlot0Match = Marine->GetMesh() && Marine->GetMesh()->GetMaterial(0) == Marine->GetAppliedPaletteMaterial();
		const bool bAllSlots = ObserverAllSlotsUseMaterial(Marine, TEXT("MI_MarineColor_EmberGuard"));
		Check(Marine->GetLoadoutPaletteId() == ObserverPaletteId && Material == TEXT("MI_MarineColor_EmberGuard")
				&& bSlot0Match && bAllSlots,
			TEXT("client copy applies the selected palette material"),
			FString::Printf(TEXT("palette %s, material %s (expected %s), slot0 match %d, all slots match %d, slots %d / %d"),
				*Marine->GetLoadoutPaletteId().ToString(), *Material, TEXT("MI_MarineColor_EmberGuard"),
				bSlot0Match ? 1 : 0, bAllSlots ? 1 : 0, SlotCount, SlotCount));
		Check(Marine->GetLoadoutOutfitId() == ObserverStarterOutfitId && ObserverMeshName(Marine) == TEXT("SK_Chr_Marine_Medium"),
			TEXT("client copy keeps the starter medium mesh after the palette change"),
			FString::Printf(TEXT("outfit %s, mesh %s (expected %s)"),
				*Marine->GetLoadoutOutfitId().ToString(), *ObserverMeshName(Marine), TEXT("SK_Chr_Marine_Medium")));
		bStepChecked = true;
		++CompletedCases;
		UE_LOG(LogAetherwakeEmpires, Warning,
			TEXT("[CustomizationObserve] step 1 acknowledged at %.3f s, palette %s, material %s, mesh %s."),
			TotalTime, *Marine->GetLoadoutPaletteId().ToString(), *Material, *ObserverMeshName(Marine));
		Marine->Server_ConfirmCustomizationStep(TestActor->GetCommandSeq());
		return;
	}

	if (ActiveCase == 2 && bStepRequested && !bStepChecked)
	{
		const FString Material = ObserverMaterialName(Marine->GetAppliedPaletteMaterial());
		const FString CurrentMesh = ObserverMeshName(Marine);
		const bool bAllSlots = ObserverAllSlotsUseMaterial(Marine, TEXT("MI_MarineColor_EmberGuard"));
		const bool bOutfitReady = Marine->GetLoadoutOutfitId() == ObserverOutfitId
			&& Marine->GetLoadoutPaletteId() == ObserverPaletteId
			&& CurrentMesh == TEXT("SK_Chr_Marine_Heavy")
			&& Material == TEXT("MI_MarineColor_EmberGuard")
			&& bAllSlots;
		if (!bOutfitReady)
		{
			if (StageTime > 20.0f)
			{
				Check(false, TEXT("client copy switches to the matching heavy mesh"),
					FString::Printf(TEXT("outfit %s, mesh %s (expected SK_Chr_Marine_Heavy), previous %s, timeout"),
						*Marine->GetLoadoutOutfitId().ToString(), *CurrentMesh, *PreviousMesh));
				bStepChecked = true;
				++CompletedCases;
				Marine->Server_ConfirmCustomizationStep(TestActor->GetCommandSeq());
			}
			return;
		}
		const int32 SlotCount = ObserverMaterialSlotCount(Marine);
		Check(Marine->GetLoadoutOutfitId() == ObserverOutfitId && CurrentMesh == TEXT("SK_Chr_Marine_Heavy"),
			TEXT("client copy switches to the matching heavy mesh"),
			FString::Printf(TEXT("outfit %s, mesh %s (expected %s), previous %s"),
				*Marine->GetLoadoutOutfitId().ToString(), *CurrentMesh, TEXT("SK_Chr_Marine_Heavy"), *PreviousMesh));
		Check(Marine->GetLoadoutPaletteId() == ObserverPaletteId && Material == TEXT("MI_MarineColor_EmberGuard") && bAllSlots,
			TEXT("client copy keeps the selected palette material after the outfit switch"),
			FString::Printf(TEXT("palette %s, material %s (expected %s), all slots match %d, slots %d / %d"),
				*Marine->GetLoadoutPaletteId().ToString(), *Material, TEXT("MI_MarineColor_EmberGuard"),
				bAllSlots ? 1 : 0, SlotCount, SlotCount));
		bStepChecked = true;
		++CompletedCases;
		UE_LOG(LogAetherwakeEmpires, Warning,
			TEXT("[CustomizationObserve] step 2 acknowledged at %.3f s, outfit %s, mesh %s, palette %s, material %s."),
			TotalTime, *Marine->GetLoadoutOutfitId().ToString(), *CurrentMesh,
			*Marine->GetLoadoutPaletteId().ToString(), *Material);
		Marine->Server_ConfirmCustomizationStep(TestActor->GetCommandSeq());
		return;
	}

	if (CompletedCases >= 2 && TestActor->AreAllCasesDone())
	{
		Finish();
	}
}

void ASRNetCustomizationObserver::Finish()
{
	if (bFinished)
	{
		return;
	}
	bFinished = true;
	const FString Summary = FString::Printf(TEXT("RESULT: %s (%d checks, %d failed)"),
		Failures == 0 ? TEXT("PASS") : TEXT("FAIL"), Checks, Failures);
	Results.Add(Summary);
	UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[CustomizationObserve] %s"), *Summary);

	TArray<FString> Lines;
	Lines.Add(SRBuildMarker());
	Lines.Append(Results);
	const FString Path = FPaths::ProjectSavedDir() / TEXT("NetCustomizationClientReport.txt");
	FFileHelper::SaveStringToFile(FString::Join(Lines, TEXT("\n")) + TEXT("\n"), *Path);
	UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[CustomizationObserve] report written to %s"), *Path);

	if (APlayerController* PC = FindLocalController())
	{
		FTimerDelegate QuitDelegate = FTimerDelegate::CreateWeakLambda(this, [this, PC]()
		{
			UKismetSystemLibrary::QuitGame(this, PC, EQuitPreference::Quit, false);
		});
		GetWorldTimerManager().SetTimer(FinishTimer, QuitDelegate, 3.0f, false);
	}
	else
	{
		FPlatformMisc::RequestExit(false);
	}
}
