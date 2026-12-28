#include "Tests/SRStationCrateTest.h"

#include "AetherwakeEmpires.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerController.h"
#include "Kismet/KismetSystemLibrary.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Net/UnrealNetwork.h"
#include "Player/SRMarineCharacter.h"
#include "Station/SRLootCrate.h"
#include "Station/SRStationGenerator.h"
#include "Station/SRWeaponBench.h"
#include "Tests/SRNetTestSwitch.h"
#include "Weapons/SRWeaponBase.h"
#include "Weapons/SRWeaponCatalog.h"
#include "Weapons/SRWeaponInventoryComponent.h"

ASRStationCrateTest::ASRStationCrateTest()
{
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.TickInterval = 0.0f;
	bReplicates = true;
	bAlwaysRelevant = true;
}

void ASRStationCrateTest::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);
	DOREPLIFETIME(ASRStationCrateTest, CommandSeq);
	DOREPLIFETIME(ASRStationCrateTest, CommandedCase);
	DOREPLIFETIME(ASRStationCrateTest, CommandCrateLabel);
	DOREPLIFETIME(ASRStationCrateTest, CommandMoveSeq);
	DOREPLIFETIME(ASRStationCrateTest, CommandMoveLocation);
	DOREPLIFETIME(ASRStationCrateTest, TotalCases);
	DOREPLIFETIME(ASRStationCrateTest, bAllCasesDone);
}

void ASRStationCrateTest::BeginPlay()
{
	Super::BeginPlay();
	Results.Reset();
	UE_LOG(LogAetherwakeEmpires, Warning,
		TEXT("[StationCrateHost] station generated-crate unlock test starting, waiting for the client."));
}

APlayerController* ASRStationCrateTest::FindLocalController() const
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

ASRMarineCharacter* ASRStationCrateTest::FindHostMarine() const
{
	APlayerController* PC = FindLocalController();
	return PC ? Cast<ASRMarineCharacter>(PC->GetPawn()) : nullptr;
}

ASRMarineCharacter* ASRStationCrateTest::FindOtherMarine() const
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

void ASRStationCrateTest::ApplyHostNetSettings()
{
	if (bHostNetApplied)
	{
		return;
	}
	APlayerController* PC = FindLocalController();
	if (!PC)
	{
		return;
	}
	bHostNetApplied = true;
	int32 HostLoss = 0;
	if (FParse::Value(FCommandLine::Get(), TEXT("SRHostLoss="), HostLoss) && HostLoss > 0)
	{
		PC->ConsoleCommand(FString::Printf(TEXT("Net PktLoss=%d"), HostLoss));
		UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[StationCrateHost] host link packet loss %d percent"), HostLoss);
	}
	int32 HostLag = 0;
	if (FParse::Value(FCommandLine::Get(), TEXT("SRHostLag="), HostLag) && HostLag > 0)
	{
		const FString Reply = PC->ConsoleCommand(FString::Printf(TEXT("Net PktLag=%d"), HostLag));
		PC->ConsoleCommand(FString::Printf(TEXT("Net PktLagVariance=%d"), FMath::Max(1, HostLag / 4)));
		UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[StationCrateHost] host link latency %d ms: %s"),
			HostLag, *Reply.TrimStartAndEnd());
	}
}

void ASRStationCrateTest::Check(bool bCondition, const FString& Step, const FString& Detail)
{
	++Checks;
	const FString Line = FString::Printf(TEXT("%s  %-46s %s"), bCondition ? TEXT("PASS") : TEXT("FAIL"), *Step, *Detail);
	Results.Add(Line);
	if (bCondition)
	{
		UE_LOG(LogAetherwakeEmpires, Log, TEXT("[StationCrateHost] %s"), *Line);
	}
	else
	{
		++Failures;
		UE_LOG(LogAetherwakeEmpires, Error, TEXT("[StationCrateHost] %s"), *Line);
	}
}

bool ASRStationCrateTest::CollectCrates()
{
	UWorld* World = GetWorld();
	ASRStationGenerator* Generator = nullptr;
	if (World)
	{
		for (TActorIterator<ASRStationGenerator> It(World); It; ++It)
		{
			Generator = *It;
			break;
		}
	}
	if (!Generator || Generator->GetBuiltSeed() != 100 || Generator->GetLootCrates().Num() == 0)
	{
		return false;
	}
	Crates = Generator->GetLootCrates();
	Crates.Sort([](const ASRLootCrate& A, const ASRLootCrate& B)
	{
		return A.GetCrateIndex() < B.GetCrateIndex();
	});
	for (const ASRLootCrate* Crate : Crates)
	{
		if (!Crate || !SRWeaponCatalog::FindWeapon(Crate->GetContainedWeaponId()) || Crate->IsOpened())
		{
			return false;
		}
	}
	return Crates.Num() > 0;
}

void ASRStationCrateTest::PlaceClientNear(const AActor* Target, float DistanceCm)
{
	if (!Target || !ClientMarine)
	{
		return;
	}
	const FVector TargetLoc = Target->GetActorLocation();
	FVector Desired = TargetLoc + FVector(0.0f, DistanceCm, 0.0f);
	Desired.Z = 100.0f;
	UWorld* World = GetWorld();
	if (World)
	{
		float BestClearanceSq = -1.0f;
		FVector BestDesired = Desired;
		for (int32 Angle = 0; Angle < 360; Angle += 15)
		{
			const FVector Direction = FRotator(0.0f, 90.0f + static_cast<float>(Angle), 0.0f).Vector();
			FVector Candidate = TargetLoc + Direction * DistanceCm;
			Candidate.Z = 100.0f;
			float NearestOtherSq = TNumericLimits<float>::Max();
			for (TActorIterator<ASRLootCrate> It(World); It; ++It)
			{
				if (*It != Target)
				{
					NearestOtherSq = FMath::Min(NearestOtherSq, FVector::DistSquared2D(Candidate, It->GetActorLocation()));
				}
			}
			for (TActorIterator<ASRWeaponBench> It(World); It; ++It)
			{
				NearestOtherSq = FMath::Min(NearestOtherSq, FVector::DistSquared2D(Candidate, It->GetActorLocation()));
			}
			if (NearestOtherSq > BestClearanceSq)
			{
				BestClearanceSq = NearestOtherSq;
				BestDesired = Candidate;
			}
		}
		Desired = BestDesired;
	}
	const float Yaw = (TargetLoc - Desired).Rotation().Yaw;
	if (UCharacterMovementComponent* Movement = ClientMarine->GetCharacterMovement())
	{
		Movement->StopMovementImmediately();
	}
	ClientMarine->SetActorLocation(Desired, false, nullptr, ETeleportType::TeleportPhysics);
	ClientMarine->SetActorRotation(FRotator(0.0f, Yaw, 0.0f));
	ClientMarine->RefreshStationInteraction();
}

void ASRStationCrateTest::StartCase(int32 Index)
{
	ActiveIndex = Index;
	StageTime = 0.0f;
	CommandedCase = Index + 1;
	USRWeaponInventoryComponent* Inventory = ClientMarine ? ClientMarine->GetWeaponInventory() : nullptr;
	OwnedBeforeCase = Inventory ? Inventory->GetOwnedWeaponIds().Num() : 0;
	bWasOwnedBefore = false;
	if (Index == 0)
	{
		InitialOwned = OwnedBeforeCase;
	}
	if (Crates.IsValidIndex(Index))
	{
		CommandCrateLabel = Crates[Index]->GetCrateLabel();
		if (Inventory)
		{
			bWasOwnedBefore = Inventory->OwnsWeapon(Crates[Index]->GetContainedWeaponId());
		}
		PlaceClientNear(Crates[Index], 170.0f);
		CommandMoveLocation = ClientMarine ? ClientMarine->GetActorLocation() : FVector::ZeroVector;
		++CommandMoveSeq;
	}
	++CommandSeq;
	ForceNetUpdate();
	UE_LOG(LogAetherwakeEmpires, Warning,
		TEXT("[StationCrateHost] command seq %d: generated crate %d '%s' at %.2f s"),
		CommandSeq, Index + 1, *CommandCrateLabel, TotalTime);
}

void ASRStationCrateTest::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	if (bFinished || !HasAuthority())
	{
		return;
	}

	ApplyHostNetSettings();
	TotalTime += DeltaSeconds;

	if (TotalTime > 150.0f)
	{
		Check(false, TEXT("station generated-crate test completes"), TEXT("timeout after 150 s"));
		bAllCasesDone = true;
		ForceNetUpdate();
		Finish();
		return;
	}

	if (!ClientMarine)
	{
		ClientMarine = FindOtherMarine();
	}
	if (!ClientMarine)
	{
		return;
	}

	if (bWaitingDone)
	{
		DoneTime += DeltaSeconds;
		if (DoneTime >= 3.0f)
		{
			Finish();
		}
		return;
	}

	if (!bStarted)
	{
		USRWeaponInventoryComponent* Inventory = ClientMarine->GetWeaponInventory();
		if (!ClientMarine->GetController() || !Inventory || !ClientMarine->GetEquippedWeapon()
			|| Inventory->GetOwnedWeaponIds().Num() < 5)
		{
			return;
		}
		if (!CollectCrates())
		{
			if (TotalTime > 30.0f)
			{
				Check(false, TEXT("station generated crates found"), TEXT("station generator or generated crates missing"));
				Finish();
			}
			return;
		}
		TotalCases = Crates.Num();
		bStarted = true;
		StartCase(0);
		return;
	}

	if (!Crates.IsValidIndex(ActiveIndex))
	{
		return;
	}
	StageTime += DeltaSeconds;

	const int32 AckSeq = ClientMarine->GetClientCustomizationAckSeq();
	if (AckSeq < CommandSeq)
	{
		if (StageTime > 35.0f)
		{
			Check(false, FString::Printf(TEXT("Case %d generated crate searched"), ActiveIndex + 1),
				TEXT("client did not acknowledge the crate search"));
			bAllCasesDone = true;
			ForceNetUpdate();
			Finish();
		}
		return;
	}

	ASRLootCrate* Crate = Crates[ActiveIndex];
	USRWeaponInventoryComponent* Inventory = ClientMarine->GetWeaponInventory();
	const FName WeaponId = Crate ? Crate->GetContainedWeaponId() : NAME_None;
	const FSRWeaponDefinition* WeaponDef = SRWeaponCatalog::FindWeapon(WeaponId);
	const FString WeaponName = WeaponDef ? WeaponDef->DisplayName : WeaponId.ToString();
	const int32 OwnedAfter = Inventory ? Inventory->GetOwnedWeaponIds().Num() : 0;
	const int32 ExpectedOwned = OwnedBeforeCase + (bWasOwnedBefore ? 0 : 1);
	const bool bOpened = Crate && Crate->IsOpened();
	const bool bOwns = Inventory && Inventory->OwnsWeapon(WeaponId);
	const bool bCountOk = OwnedAfter == ExpectedOwned;
	const FString Notice = ClientMarine->GetStationNotice();
	const bool bNoticeOk = WeaponDef && Notice.Contains(WeaponName)
		&& (bWasOwnedBefore ? Notice.Contains(TEXT("(OWNED, +15 ALLOY)")) : Notice.StartsWith(TEXT("FOUND WEAPON:")));
	const bool bOk = bOpened && bOwns && bCountOk && bNoticeOk;
	const FString Detail = FString::Printf(
		TEXT("crate='%s' weapon='%s' %s owned %d -> %d opened=%d notice='%s'"),
		Crate ? *Crate->GetCrateLabel() : TEXT("none"), *WeaponName,
		bWasOwnedBefore ? TEXT("(duplicate)") : TEXT("(NEW)"), OwnedBeforeCase, OwnedAfter,
		bOpened ? 1 : 0, *Notice);
	const FString Step = FString::Printf(TEXT("Case %d server: %s"), ActiveIndex + 1,
		Crate ? *Crate->GetCrateLabel() : TEXT("crate"));

	if (bOk)
	{
		Check(true, Step, Detail);
		if (!bWasOwnedBefore && !NewWeapons.Contains(WeaponName))
		{
			NewWeapons.Add(WeaponName);
		}
		if (ActiveIndex + 1 >= Crates.Num())
		{
			int32 OpenedCount = 0;
			for (const ASRLootCrate* Each : Crates)
			{
				if (Each && Each->IsOpened())
				{
					++OpenedCount;
				}
			}
			const bool bFinalOk = OpenedCount == Crates.Num() && NewWeapons.Num() == 2
				&& OwnedAfter == InitialOwned + NewWeapons.Num();
			Check(bFinalOk, TEXT("all generated crates searched"),
				FString::Printf(TEXT("opened=%d/%d owned %d -> %d new weapons: %s"), OpenedCount, Crates.Num(),
					InitialOwned, OwnedAfter, *FString::Join(NewWeapons, TEXT(", "))));
			UE_LOG(LogAetherwakeEmpires, Warning,
				TEXT("[StationCrateHost] UNLOCKS: %s; owned %d -> %d"),
				*FString::Join(NewWeapons, TEXT(", ")), InitialOwned, OwnedAfter);
			bAllCasesDone = true;
			ForceNetUpdate();
			bWaitingDone = true;
			DoneTime = 0.0f;
		}
		else
		{
			StartCase(ActiveIndex + 1);
		}
		return;
	}

	if (StageTime > 35.0f)
	{
		Check(false, Step, FString::Printf(TEXT("timeout: %s"), *Detail));
		bAllCasesDone = true;
		ForceNetUpdate();
		Finish();
	}
}

void ASRStationCrateTest::Finish()
{
	if (bFinished)
	{
		return;
	}
	bFinished = true;
	const FString Summary = FString::Printf(TEXT("RESULT: %s (%d checks, %d failed)"),
		Failures == 0 ? TEXT("PASS") : TEXT("FAIL"), Checks, Failures);
	Results.Add(Summary);
	UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[StationCrateHost] %s"), *Summary);

	TArray<FString> Lines;
	Lines.Add(SRBuildMarker());
	Lines.Append(Results);
	const FString Path = FPaths::ProjectSavedDir() / TEXT("StationCrateSyncHostReport.txt");
	FFileHelper::SaveStringToFile(FString::Join(Lines, TEXT("\n")) + TEXT("\n"), *Path);
	UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[StationCrateHost] report written to %s"), *Path);

	FPlatformMisc::RequestExit(false);
}
