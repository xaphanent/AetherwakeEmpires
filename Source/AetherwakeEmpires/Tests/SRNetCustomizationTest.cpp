#include "Tests/SRNetCustomizationTest.h"

#include "AetherwakeEmpires.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Game/SRPlayerState.h"
#include "GameFramework/PlayerController.h"
#include "HAL/PlatformMisc.h"
#include "Kismet/KismetSystemLibrary.h"
#include "Materials/MaterialInterface.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Net/UnrealNetwork.h"
#include "Player/SRMarineCharacter.h"
#include "Tests/SRNetTestSwitch.h"

namespace
{
	const FName PaletteId(TEXT("EmberGuard"));
	const FName OutfitId(TEXT("marine_armor_heavy"));
	const FName StarterPaletteId(TEXT("StandardIssue"));
	const FName StarterOutfitId(TEXT("marine_armor_medium"));

	FString MeshName(const ASRMarineCharacter* Marine)
	{
		const USkeletalMeshComponent* Mesh = Marine ? Marine->GetMesh() : nullptr;
		const USkeletalMesh* Asset = Mesh ? Mesh->GetSkeletalMeshAsset() : nullptr;
		return Asset ? Asset->GetName() : TEXT("none");
	}

	FString MaterialName(const UMaterialInterface* Material)
	{
		return Material ? Material->GetName() : TEXT("none");
	}

	int32 MaterialSlotCount(const ASRMarineCharacter* Marine)
	{
		const USkeletalMeshComponent* Mesh = Marine ? Marine->GetMesh() : nullptr;
		return Mesh ? Mesh->GetNumMaterials() : 0;
	}

	bool AllSlotsUseMaterial(const ASRMarineCharacter* Marine, const FString& ExpectedName)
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

ASRNetCustomizationTest::ASRNetCustomizationTest()
{
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.TickInterval = 0.0f;
	bReplicates = true;
	bAlwaysRelevant = true;
}

void ASRNetCustomizationTest::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);
	DOREPLIFETIME(ASRNetCustomizationTest, CommandSeq);
	DOREPLIFETIME(ASRNetCustomizationTest, CommandedCase);
	DOREPLIFETIME(ASRNetCustomizationTest, bAllCasesDone);
}

void ASRNetCustomizationTest::BeginPlay()
{
	Super::BeginPlay();
	Results.Reset();
	UE_LOG(LogAetherwakeEmpires, Warning,
		TEXT("[CustomizationHost] runtime outfit test starting, waiting for the client."));
}

APlayerController* ASRNetCustomizationTest::FindLocalController() const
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

ASRMarineCharacter* ASRNetCustomizationTest::FindHostMarine() const
{
	APlayerController* LocalPC = FindLocalController();
	return LocalPC ? Cast<ASRMarineCharacter>(LocalPC->GetPawn()) : nullptr;
}

ASRMarineCharacter* ASRNetCustomizationTest::FindOtherMarine() const
{
	UWorld* World = GetWorld();
	if (!World)
	{
		return nullptr;
	}
	ASRMarineCharacter* Host = FindHostMarine();
	for (TActorIterator<ASRMarineCharacter> It(World); It; ++It)
	{
		if (*It != Host && It->GetController())
		{
			return *It;
		}
	}
	return nullptr;
}

void ASRNetCustomizationTest::Check(bool bCondition, const FString& Step, const FString& Detail)
{
	++Checks;
	const FString Line = FString::Printf(TEXT("%s  %-46s %s"), bCondition ? TEXT("PASS") : TEXT("FAIL"), *Step, *Detail);
	Results.Add(Line);
	if (bCondition)
	{
		UE_LOG(LogAetherwakeEmpires, Log, TEXT("[CustomizationHost] %s"), *Line);
	}
	else
	{
		++Failures;
		UE_LOG(LogAetherwakeEmpires, Error, TEXT("[CustomizationHost] %s"), *Line);
	}
}

void ASRNetCustomizationTest::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	if (bFinished || !HasAuthority())
	{
		return;
	}

	TotalTime += DeltaSeconds;
	StageTime += DeltaSeconds;

	if (TotalTime > 60.0f)
	{
		Check(false, TEXT("runtime outfit check completes"), TEXT("timeout after 60 s"));
		Finish();
		return;
	}

	if (!ClientMarine)
	{
		ClientMarine = FindOtherMarine();
	}

	switch (Stage)
	{
	case EStage::WaitClient:
	{
		if (!ClientMarine)
		{
			if (StageTime > 30.0f)
			{
				Check(false, TEXT("client copy joins the outfit check"), TEXT("client Marine did not appear within 30 s"));
				Finish();
			}
			return;
		}
		ASRPlayerState* ClientState = Cast<ASRPlayerState>(ClientMarine->GetPlayerState());
		USkeletalMeshComponent* CharacterMesh = ClientMarine->GetMesh();
		if (!ClientState || !CharacterMesh || !CharacterMesh->GetSkeletalMeshAsset()
			|| !ClientMarine->GetAppliedPaletteMaterial() || MaterialSlotCount(ClientMarine) <= 0)
		{
			if (StageTime > 30.0f)
			{
				Check(false, TEXT("client copy is ready for the outfit check"),
					TEXT("client copy, player state or skeletal mesh was not ready within 30 s"));
				Finish();
			}
			return;
		}

		const FString StarterMaterial = MaterialName(ClientMarine->GetAppliedPaletteMaterial());
		const bool bStarterReady = ClientMarine->GetLoadoutOutfitId() == StarterOutfitId
			&& ClientMarine->GetLoadoutPaletteId() == StarterPaletteId
			&& MeshName(ClientMarine) == TEXT("SK_Chr_Marine_Medium")
			&& StarterMaterial == TEXT("MI_MarineColor_StandardIssue")
			&& AllSlotsUseMaterial(ClientMarine, TEXT("MI_MarineColor_StandardIssue"));
		Check(bStarterReady, TEXT("client copy starts on the starter medium loadout"),
			FString::Printf(TEXT("outfit %s, palette %s, mesh %s, material %s, all slots match %d, slot count %d"),
				*ClientMarine->GetLoadoutOutfitId().ToString(), *ClientMarine->GetLoadoutPaletteId().ToString(),
				*MeshName(ClientMarine), *StarterMaterial,
				AllSlotsUseMaterial(ClientMarine, TEXT("MI_MarineColor_StandardIssue")) ? 1 : 0,
				MaterialSlotCount(ClientMarine)));

		const bool bGranted = ClientState->GrantInGamePaletteUnlock(PaletteId);
		const bool bUnlocked = ClientState->IsPaletteUnlocked(PaletteId);
		Check(bGranted && bUnlocked, TEXT("host unlocks the selected palette for the client"),
			FString::Printf(TEXT("palette %s, granted %d, unlocked %d"),
				*PaletteId.ToString(), bGranted ? 1 : 0, bUnlocked ? 1 : 0));

		++CommandSeq;
		CommandedCase = 1;
		ForceNetUpdate();
		Stage = EStage::StepPalette;
		StageTime = 0.0f;
		UE_LOG(LogAetherwakeEmpires, Warning,
			TEXT("[CustomizationHost] command seq %d: client palette %s"), CommandSeq, *PaletteId.ToString());
		return;
	}
	case EStage::StepPalette:
	{
		const int32 AckSeq = ClientMarine->GetClientCustomizationAckSeq();
		const FString PaletteMaterial = MaterialName(ClientMarine->GetAppliedPaletteMaterial());
		const bool bServerReady = ClientMarine->GetLoadoutOutfitId() == StarterOutfitId
			&& ClientMarine->GetLoadoutPaletteId() == PaletteId
			&& MeshName(ClientMarine) == TEXT("SK_Chr_Marine_Medium")
			&& PaletteMaterial == TEXT("MI_MarineColor_EmberGuard")
			&& AllSlotsUseMaterial(ClientMarine, TEXT("MI_MarineColor_EmberGuard"));
		if (!bServerReady || AckSeq < CommandSeq)
		{
			if (StageTime > 20.0f)
			{
				Check(false, TEXT("server copy applies the client palette request"),
					FString::Printf(TEXT("outfit %s, palette %s, material %s, mesh %s, all slots match %d, slot count %d, ready %d, ack seq %d (command seq %d)"),
						*ClientMarine->GetLoadoutOutfitId().ToString(), *ClientMarine->GetLoadoutPaletteId().ToString(),
						*PaletteMaterial, *MeshName(ClientMarine),
						AllSlotsUseMaterial(ClientMarine, TEXT("MI_MarineColor_EmberGuard")) ? 1 : 0,
						MaterialSlotCount(ClientMarine), bServerReady ? 1 : 0, AckSeq, CommandSeq));
				Finish();
			}
			return;
		}
		Check(true, TEXT("server copy applies the client palette request"),
			FString::Printf(TEXT("outfit %s, palette %s, material %s, mesh %s, all slots match 1, slot count %d"),
				*ClientMarine->GetLoadoutOutfitId().ToString(), *ClientMarine->GetLoadoutPaletteId().ToString(),
				*PaletteMaterial, *MeshName(ClientMarine), MaterialSlotCount(ClientMarine)));

		++CommandSeq;
		CommandedCase = 2;
		ForceNetUpdate();
		Stage = EStage::StepOutfit;
		StageTime = 0.0f;
		UE_LOG(LogAetherwakeEmpires, Warning,
			TEXT("[CustomizationHost] command seq %d: client outfit %s"), CommandSeq, *OutfitId.ToString());
		return;
	}
	case EStage::StepOutfit:
	{
		const int32 AckSeq = ClientMarine->GetClientCustomizationAckSeq();
		const FString PaletteMaterial = MaterialName(ClientMarine->GetAppliedPaletteMaterial());
		const FString CurrentMesh = MeshName(ClientMarine);
		const int32 SlotCount = MaterialSlotCount(ClientMarine);
		const bool bAllSlotsMatch = AllSlotsUseMaterial(ClientMarine, TEXT("MI_MarineColor_EmberGuard"));
		const bool bServerReady = ClientMarine->GetLoadoutOutfitId() == OutfitId
			&& ClientMarine->GetLoadoutPaletteId() == PaletteId
			&& CurrentMesh == TEXT("SK_Chr_Marine_Heavy")
			&& PaletteMaterial == TEXT("MI_MarineColor_EmberGuard")
			&& bAllSlotsMatch;
		if (!bServerReady || AckSeq < CommandSeq)
		{
			if (StageTime > 20.0f)
			{
				Check(false, TEXT("server copy switches to the matching heavy mesh"),
					FString::Printf(TEXT("outfit %s, mesh %s (expected SK_Chr_Marine_Heavy), previous SK_Chr_Marine_Medium, ready %d, ack seq %d (command seq %d)"),
						*ClientMarine->GetLoadoutOutfitId().ToString(), *CurrentMesh, bServerReady ? 1 : 0, AckSeq, CommandSeq));
				Finish();
			}
			return;
		}

		Check(ClientMarine->GetLoadoutOutfitId() == OutfitId && CurrentMesh == TEXT("SK_Chr_Marine_Heavy"),
			TEXT("server copy switches to the matching heavy mesh"),
			FString::Printf(TEXT("outfit %s, mesh %s (expected %s), previous %s"),
				*ClientMarine->GetLoadoutOutfitId().ToString(), *CurrentMesh, TEXT("SK_Chr_Marine_Heavy"),
				TEXT("SK_Chr_Marine_Medium")));
		Check(ClientMarine->GetLoadoutPaletteId() == PaletteId
				&& PaletteMaterial == TEXT("MI_MarineColor_EmberGuard") && bAllSlotsMatch,
			TEXT("server copy keeps the selected palette material after the outfit switch"),
			FString::Printf(TEXT("palette %s, material %s (expected %s), all slots match %d, slot count %d"),
				*ClientMarine->GetLoadoutPaletteId().ToString(), *PaletteMaterial,
				TEXT("MI_MarineColor_EmberGuard"), bAllSlotsMatch ? 1 : 0, SlotCount));
		Check(AckSeq >= CommandSeq, TEXT("client confirmed both runtime changes"),
			FString::Printf(TEXT("ack seq %d (command seq %d)"), AckSeq, CommandSeq));

		bAllCasesDone = true;
		ForceNetUpdate();
		Stage = EStage::WaitDone;
		StageTime = 0.0f;
		UE_LOG(LogAetherwakeEmpires, Warning,
			TEXT("[CustomizationHost] all steps done: server copy outfit %s, mesh %s, palette %s, material %s."),
			*ClientMarine->GetLoadoutOutfitId().ToString(), *CurrentMesh,
			*ClientMarine->GetLoadoutPaletteId().ToString(), *PaletteMaterial);
		return;
	}
	case EStage::WaitDone:
	{
		if (StageTime >= 3.0f)
		{
			Finish();
		}
		return;
	}
	default:
		return;
	}
}

void ASRNetCustomizationTest::Finish()
{
	if (bFinished)
	{
		return;
	}
	bFinished = true;
	const FString Summary = FString::Printf(TEXT("RESULT: %s (%d checks, %d failed)"),
		Failures == 0 ? TEXT("PASS") : TEXT("FAIL"), Checks, Failures);
	Results.Add(Summary);
	UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[CustomizationHost] %s"), *Summary);

	TArray<FString> Lines;
	Lines.Add(SRBuildMarker());
	Lines.Append(Results);
	const FString Path = FPaths::ProjectSavedDir() / TEXT("NetCustomizationHostReport.txt");
	FFileHelper::SaveStringToFile(FString::Join(Lines, TEXT("\n")) + TEXT("\n"), *Path);
	UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[CustomizationHost] report written to %s"), *Path);

	if (APlayerController* PC = FindLocalController())
	{
		UKismetSystemLibrary::QuitGame(this, PC, EQuitPreference::Quit, false);
	}
	else
	{
		FPlatformMisc::RequestExit(false);
	}
}
