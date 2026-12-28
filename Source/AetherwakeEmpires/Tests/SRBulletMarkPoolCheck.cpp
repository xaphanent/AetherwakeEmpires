#include "Tests/SRBulletMarkPoolCheck.h"

#include "AetherwakeEmpires.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Engine/World.h"
#include "HAL/PlatformMisc.h"
#include "Kismet/GameplayStatics.h"
#include "Kismet/KismetSystemLibrary.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Weapons/SRImpactEffect.h"

namespace
{
	constexpr int32 FillMarks = 64;
	constexpr int32 OverflowMarks = 6;
	constexpr float MarkOffsetCm = 0.3f;
	constexpr float MatchToleranceCm = 0.05f;
	constexpr double EarlyExpiryCheckSeconds = 29.0;
	constexpr double ExpiryCheckSeconds = 30.7;
	constexpr float CheckTimeoutSeconds = 50.0f;
}

ASRBulletMarkPoolCheck::ASRBulletMarkPoolCheck()
{
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.TickInterval = 0.0f;
}

void ASRBulletMarkPoolCheck::LogStep(const FString& Step, const FString& Detail)
{
	const FString Line = FString::Printf(TEXT("STEP  %5.2fs  %-24s %s"), TotalTime, *Step, *Detail);
	Results.Add(Line);
	UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[BulletMarkPool] %s"), *Line);
}

void ASRBulletMarkPoolCheck::Check(bool bCondition, const FString& Step, const FString& Detail)
{
	++Checks;
	if (!bCondition)
	{
		++Failures;
	}
	const FString Line = FString::Printf(TEXT("%s  %-58s %s"), bCondition ? TEXT("PASS") : TEXT("FAIL"), *Step, *Detail);
	Results.Add(Line);
	if (bCondition)
	{
		UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[BulletMarkPool] %s"), *Line);
	}
	else
	{
		UE_LOG(LogAetherwakeEmpires, Error, TEXT("[BulletMarkPool] %s"), *Line);
	}
}

UInstancedStaticMeshComponent* ASRBulletMarkPoolCheck::GetMarkMesh() const
{
	return Pool.IsValid() ? Pool->FindComponentByClass<UInstancedStaticMeshComponent>() : nullptr;
}

FVector ASRBulletMarkPoolCheck::MarkLocation(int32 Index) const
{
	return FVector(100.0f + Index * 10.0f, 200.0f, 100.0f);
}

FVector ASRBulletMarkPoolCheck::StoredLocation(int32 Index) const
{
	return MarkLocation(Index) + FVector(0.0f, 0.0f, MarkOffsetCm);
}

bool ASRBulletMarkPoolCheck::HasLiveMarkNear(const FVector& Location) const
{
	if (!Pool.IsValid())
	{
		return false;
	}
	TArray<FVector> Locations;
	Pool->GetLiveMarkLocations(Locations);
	for (const FVector& Live : Locations)
	{
		if (FVector::Dist(Live, Location) <= MatchToleranceCm)
		{
			return true;
		}
	}
	return false;
}

int32 ASRBulletMarkPoolCheck::CountHiddenInstances() const
{
	const UInstancedStaticMeshComponent* Mesh = GetMarkMesh();
	if (!Mesh)
	{
		return 0;
	}
	int32 Hidden = 0;
	for (int32 Index = 0; Index < Mesh->GetInstanceCount(); ++Index)
	{
		FTransform Transform;
		if (Mesh->GetInstanceTransform(Index, Transform, true)
			&& Transform.GetScale3D().GetAbsMax() <= 0.001f)
		{
			++Hidden;
		}
	}
	return Hidden;
}

void ASRBulletMarkPoolCheck::BeginCheck()
{
	UWorld* World = GetWorld();
	Pool = ASRBulletMarkPool::FindOrCreate(World);
	const bool bPoolReady = World && Pool.IsValid() && GetMarkMesh();
	Check(bPoolReady, TEXT("bullet mark pool is ready"),
		FString::Printf(TEXT("pool=%s mesh=%s maxMarks=%d markLife=%.0fs"),
			Pool.IsValid() ? *Pool->GetName() : TEXT("none"),
			GetMarkMesh() ? *GetMarkMesh()->GetName() : TEXT("none"),
			ASRBulletMarkPool::MaxMarks, ASRBulletMarkPool::MarkLifeSeconds));
	if (!bPoolReady)
	{
		Finish();
		return;
	}

	const FVector Normal(0.0f, 0.0f, 1.0f);
	const int32 Baseline = Pool->GetLiveMarkCount();
	MaxLiveSeen = Baseline;
	Check(Baseline == 0, TEXT("bullet mark pool starts empty"), FString::Printf(TEXT("live=%d"), Baseline));

	bool bFilled = true;
	for (int32 Index = 0; Index < FillMarks; ++Index)
	{
		bFilled &= Pool->AddBulletMark(MarkLocation(Index), Normal);
		MaxLiveSeen = FMath::Max(MaxLiveSeen, Pool->GetLiveMarkCount());
	}
	const int32 FilledLive = Pool->GetLiveMarkCount();
	Check(bFilled && FilledLive == ASRBulletMarkPool::MaxMarks && MaxLiveSeen <= ASRBulletMarkPool::MaxMarks,
		TEXT("64 marks fill the bullet mark pool"),
		FString::Printf(TEXT("added=64 live=%d maxLiveSeen=%d cap=%d"),
			FilledLive, MaxLiveSeen, ASRBulletMarkPool::MaxMarks));
	Check(HasLiveMarkNear(StoredLocation(0)) && HasLiveMarkNear(StoredLocation(FillMarks - 1)),
		TEXT("first and last filled marks are live"),
		FString::Printf(TEXT("first=%d last=%d live=%d"), HasLiveMarkNear(StoredLocation(0)) ? 1 : 0,
			HasLiveMarkNear(StoredLocation(FillMarks - 1)) ? 1 : 0, FilledLive));

	const bool bFirstOverflow = Pool->AddBulletMark(MarkLocation(FillMarks), Normal);
	MaxLiveSeen = FMath::Max(MaxLiveSeen, Pool->GetLiveMarkCount());
	const bool bOldestGone = !HasLiveMarkNear(StoredLocation(0));
	const bool bSecondStillLive = HasLiveMarkNear(StoredLocation(1));
	const bool bNewLive = HasLiveMarkNear(StoredLocation(FillMarks));
	FTransform SlotZero;
	const UInstancedStaticMeshComponent* Mesh = GetMarkMesh();
	const bool bSlotZeroReused = Mesh && Mesh->GetInstanceTransform(0, SlotZero, true)
		&& FVector::Dist(SlotZero.GetLocation(), StoredLocation(FillMarks)) <= MatchToleranceCm;
	Check(bFirstOverflow && Pool->GetLiveMarkCount() == ASRBulletMarkPool::MaxMarks && MaxLiveSeen <= ASRBulletMarkPool::MaxMarks
		&& bOldestGone && bSecondStillLive && bNewLive && bSlotZeroReused,
		TEXT("pool full overwrites the oldest mark slot"),
		FString::Printf(TEXT("live=%d oldestLive=%d secondLive=%d newLive=%d slot0Reused=%d slot0=%s new=%s"),
			Pool->GetLiveMarkCount(), bOldestGone ? 0 : 1, bSecondStillLive ? 1 : 0, bNewLive ? 1 : 0,
			bSlotZeroReused ? 1 : 0, *SlotZero.GetLocation().ToCompactString(),
			*StoredLocation(FillMarks).ToCompactString()));

	bool bOverflowAdded = true;
	for (int32 Index = FillMarks + 1; Index < FillMarks + OverflowMarks; ++Index)
	{
		bOverflowAdded &= Pool->AddBulletMark(MarkLocation(Index), Normal);
		MaxLiveSeen = FMath::Max(MaxLiveSeen, Pool->GetLiveMarkCount());
	}
	const int32 LiveAfterOverflow = Pool->GetLiveMarkCount();
	FVector Newest = FVector::ZeroVector;
	const bool bHasNewest = Pool->GetNewestMarkLocation(Newest);
	const int32 NewestIndex = FillMarks + OverflowMarks - 1;
	Check(bOverflowAdded && LiveAfterOverflow == ASRBulletMarkPool::MaxMarks
		&& MaxLiveSeen <= ASRBulletMarkPool::MaxMarks && bHasNewest
		&& FVector::Dist(Newest, StoredLocation(NewestIndex)) <= MatchToleranceCm,
		TEXT("pool never exceeds 64 live marks across 70 adds"),
		FString::Printf(TEXT("adds=%d live=%d maxLiveSeen=%d cap=%d newest=%s expected=%s"),
			FillMarks + OverflowMarks, LiveAfterOverflow, MaxLiveSeen, ASRBulletMarkPool::MaxMarks,
			*Newest.ToCompactString(), *StoredLocation(NewestIndex).ToCompactString()));

	LastMarkTime = World->GetTimeSeconds();
	LogStep(TEXT("filled and overflowed"), FString::Printf(TEXT("live=%d maxLiveSeen=%d lastMarkTime=%.2f"),
		LiveAfterOverflow, MaxLiveSeen, LastMarkTime));
	State = 1;
	StateTime = 0.0f;
}

void ASRBulletMarkPoolCheck::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	if (bFinished)
	{
		return;
	}
	TotalTime += DeltaSeconds;
	StateTime += DeltaSeconds;
	if (TotalTime > CheckTimeoutSeconds)
	{
		Check(false, TEXT("bullet mark pool check finishes in time"), TEXT("timeout"));
		Finish();
		return;
	}
	UWorld* World = GetWorld();
	if (!World)
	{
		return;
	}
	if (State == 0)
	{
		if (StateTime >= 0.25f)
		{
			BeginCheck();
		}
		return;
	}
	if (!Pool.IsValid())
	{
		Check(false, TEXT("bullet mark pool stays valid"), TEXT("pool was destroyed"));
		Finish();
		return;
	}

	const double Elapsed = World->GetTimeSeconds() - LastMarkTime;
	if (!bCheckedBeforeExpiry && Elapsed >= EarlyExpiryCheckSeconds)
	{
		bCheckedBeforeExpiry = true;
		Check(Elapsed < ExpiryCheckSeconds && Pool->GetLiveMarkCount() == ASRBulletMarkPool::MaxMarks,
			TEXT("marks stay live before the 30 s life ends"),
			FString::Printf(TEXT("elapsed=%.2fs live=%d/%d"), Elapsed,
				Pool->GetLiveMarkCount(), ASRBulletMarkPool::MaxMarks));
	}
	if (Elapsed < ExpiryCheckSeconds)
	{
		return;
	}

	const int32 LiveAfterExpiry = Pool->GetLiveMarkCount();
	TArray<FVector> LiveLocations;
	Pool->GetLiveMarkLocations(LiveLocations);
	FVector UnusedNewest = FVector::ZeroVector;
	const bool bHasNewestAfterExpiry = Pool->GetNewestMarkLocation(UnusedNewest);
	const UInstancedStaticMeshComponent* Mesh = GetMarkMesh();
	const int32 Instances = Mesh ? Mesh->GetInstanceCount() : 0;
	const int32 Hidden = CountHiddenInstances();
	Check(LiveAfterExpiry == 0 && LiveLocations.Num() == 0 && !bHasNewestAfterExpiry,
		TEXT("all marks expire after 30 seconds"),
		FString::Printf(TEXT("elapsed=%.2fs live=%d locations=%d newest=%d"),
			Elapsed, LiveAfterExpiry, LiveLocations.Num(), bHasNewestAfterExpiry ? 1 : 0));
	Check(Instances == ASRBulletMarkPool::MaxMarks && Hidden == Instances,
		TEXT("expired mark instances are hidden"),
		FString::Printf(TEXT("instances=%d hidden=%d cap=%d"), Instances, Hidden, ASRBulletMarkPool::MaxMarks));

	const FVector Normal(0.0f, 0.0f, 1.0f);
	const int32 AfterExpiryIndex = FillMarks + OverflowMarks;
	const bool bReusedAdded = Pool->AddBulletMark(MarkLocation(AfterExpiryIndex), Normal);
	FTransform ReusedSlot;
	const bool bReusedSlotVisible = Mesh && Mesh->GetInstanceTransform(0, ReusedSlot, true)
		&& FVector::Dist(ReusedSlot.GetLocation(), StoredLocation(AfterExpiryIndex)) <= MatchToleranceCm
		&& ReusedSlot.GetScale3D().GetAbsMax() > 0.01f;
	Check(bReusedAdded && Pool->GetLiveMarkCount() == 1 && bReusedSlotVisible,
		TEXT("pool reuses a hidden slot after expiry"),
		FString::Printf(TEXT("live=%d slot0=%s expected=%s scale=%.4f"),
			Pool->GetLiveMarkCount(), *ReusedSlot.GetLocation().ToCompactString(),
			*StoredLocation(AfterExpiryIndex).ToCompactString(), ReusedSlot.GetScale3D().GetAbsMax()));
	Finish();
}

void ASRBulletMarkPoolCheck::Finish()
{
	if (bFinished)
	{
		return;
	}
	bFinished = true;
	const FString Summary = FString::Printf(TEXT("RESULT: %s (%d checks, %d failed)"),
		Failures == 0 ? TEXT("PASS") : TEXT("FAIL"), Checks, Failures);
	Results.Add(Summary);
	if (Failures == 0)
	{
		UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[BulletMarkPool] %s"), *Summary);
	}
	else
	{
		UE_LOG(LogAetherwakeEmpires, Error, TEXT("[BulletMarkPool] %s"), *Summary);
	}
	const FString Path = FPaths::ProjectSavedDir() / TEXT("BulletMarkPoolReport.txt");
	FFileHelper::SaveStringToFile(FString::Join(Results, TEXT("\n")) + TEXT("\n"), *Path);
	UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[BulletMarkPool] report written to %s"), *Path);
	if (APlayerController* PC = UGameplayStatics::GetPlayerController(this, 0))
	{
		UKismetSystemLibrary::QuitGame(this, PC, EQuitPreference::Quit, false);
	}
	else
	{
		FPlatformMisc::RequestExit(false);
	}
}
