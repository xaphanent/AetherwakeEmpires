#include "Tests/SRStationCoverNetObserver.h"

#include "AetherwakeEmpires.h"
#include "Cover/SRCoverActor.h"
#include "Cover/SRCoverComponent.h"
#include "Cover/SRCoverTypes.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/PlayerController.h"
#include "HAL/PlatformMisc.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Player/SRMarineCharacter.h"
#include "Station/SRStationGenerator.h"
#include "Station/SRStationLayout.h"
#include "Station/SRStationTypes.h"
#include "SRTunables.h"
#include "Tests/SRNetTestSwitch.h"
#include "Tests/SRStationCoverNetTest.h"
#include "Tests/SRStationCoverRecord.h"
#include "Tests/SRTestInput.h"
#include "Weapons/SRWeaponAnimComponent.h"
#include "Weapons/SRWeaponBase.h"

namespace
{
	constexpr int32 CoverObserverTestSeed = 100;
	constexpr float CoverObserverTimeoutSeconds = 110.0f;
	constexpr float CoverArrivalWaitSeconds = 30.0f;
	constexpr float CoverWalkStopGapCm = 112.0f;
	constexpr float CoverHostAwayBeforeWalkCm = 150.0f;
	constexpr float CoverHostAwayWaitSeconds = 10.0f;
	constexpr float CoverMatchPlaceCm = 5.0f;
	constexpr float CoverMatchYawDeg = 5.0f;
}

ASRStationCoverNetObserver::ASRStationCoverNetObserver()
{
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.TickInterval = 0.0f;
}

void ASRStationCoverNetObserver::SetLocalKey(const FKey& Key, bool bDown)
{
	UWorld* World = GetWorld();
	APlayerController* PC = World ? World->GetFirstPlayerController() : nullptr;
	if (!PC || !Key.IsValid())
	{
		return;
	}
	SRTestInput::SendKey(PC, Key, bDown);
	if (bDown)
	{
		DownKeys.Add(Key);
	}
	else
	{
		DownKeys.Remove(Key);
	}
}

void ASRStationCoverNetObserver::Check(bool bCondition, const FString& Step, const FString& Detail)
{
	++Checks;
	const FString Line = FString::Printf(TEXT("%s  %-66s %s"), bCondition ? TEXT("PASS") : TEXT("FAIL"), *Step, *Detail);
	Results.Add(Line);
	if (bCondition)
	{
		UE_LOG(LogAetherwakeEmpires, Log, TEXT("[StationCoverObserve] %s"), *Line);
	}
	else
	{
		++Failures;
		UE_LOG(LogAetherwakeEmpires, Error, TEXT("[StationCoverObserve] %s"), *Line);
	}
}

void ASRStationCoverNetObserver::LogStep(const FString& Step, const FString& Detail)
{
	const FString Line = FString::Printf(TEXT("STEP  %5.2fs  %-26s %s"), TotalTime, *Step, *Detail);
	Results.Add(Line);
	UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[StationCoverObserve] %s"), *Line);
}

void ASRStationCoverNetObserver::RunCompare()
{
	UWorld* World = GetWorld();
	const FString HostSig = HostTest ? HostTest->GetCoverSignature() : FString();
	TArray<FString> HostLines;
	HostSig.ParseIntoArrayLines(HostLines, false);
	const int32 HostCount = SRStationCoverRecord::ReadHeaderInt(HostSig, TEXT("count"));
	const int32 HostBridgeIndex = SRStationCoverRecord::ReadHeaderInt(HostSig, TEXT("bridge"));
	TArray<FString> HostPieces;
	if (HostLines.Num() > 1)
	{
		HostPieces.Append(HostLines.GetData() + 1, HostLines.Num() - 1);
	}

	TArray<ASRCoverActor*> ClientCovers;
	SRStationCoverRecord::Collect(World, Generator, ClientCovers);

	Check(HostCount > 0 && ClientCovers.Num() == HostCount,
		TEXT("client station cover actor count matches the host"),
		FString::Printf(TEXT("host %d, client %d"), HostCount, ClientCovers.Num()));

	// Match every host piece to a client cover actor at the same place and facing.
	TArray<bool> Used;
	Used.Init(false, ClientCovers.Num());
	int32 Matched = 0;
	int32 TypeOk = 0;
	int32 SizeOk = 0;
	int32 MeshOk = 0;
	int32 MatOk = 0;
	int32 TagOk = 0;
	int32 TintOk = 0;
	FString TintSample;
	FString TintFailDetail;
	TArray<FString> MismatchNotes;
	ASRCoverActor* BridgeClient = nullptr;
	FString BridgeClientLine;
	for (int32 HostIdx = 0; HostIdx < HostPieces.Num(); ++HostIdx)
	{
		const FString& HostLine = HostPieces[HostIdx];
		const TMap<FString, FString> HostFields = SRStationCoverRecord::SplitFields(HostLine);
		FVector HostPos = FVector::ZeroVector;
		const FString* HostPosText = HostFields.Find(TEXT("pos"));
		const FString* HostYawText = HostFields.Find(TEXT("yaw"));
		if (!HostPosText || !HostYawText || !SRStationCoverRecord::ReadTriple(*HostPosText, HostPos))
		{
			if (MismatchNotes.Num() < 3)
			{
				MismatchNotes.Add(FString::Printf(TEXT("host piece %d has no readable place: [%s]"), HostIdx, *HostLine));
			}
			continue;
		}
		const float HostYaw = FCString::Atof(**HostYawText);
		int32 BestIdx = INDEX_NONE;
		float BestDistSq = TNumericLimits<float>::Max();
		for (int32 Index = 0; Index < ClientCovers.Num(); ++Index)
		{
			if (Used[Index])
			{
				continue;
			}
			const ASRCoverActor* Cover = ClientCovers[Index];
			const FVector Loc = Cover->GetActorLocation();
			const float YawDiff = FMath::Abs(FRotator::NormalizeAxis(Cover->GetActorRotation().Yaw - HostYaw));
			if (FVector::Dist2D(Loc, HostPos) > CoverMatchPlaceCm || FMath::Abs(Loc.Z - HostPos.Z) > CoverMatchPlaceCm || YawDiff > CoverMatchYawDeg)
			{
				continue;
			}
			const float DistSq = FVector::DistSquared2D(Loc, HostPos);
			if (DistSq < BestDistSq)
			{
				BestDistSq = DistSq;
				BestIdx = Index;
			}
		}
		if (BestIdx == INDEX_NONE)
		{
			if (MismatchNotes.Num() < 3)
			{
				MismatchNotes.Add(FString::Printf(TEXT("no client cover at (%.0f,%.0f,%.0f) yaw %.0f"), HostPos.X, HostPos.Y, HostPos.Z, HostYaw));
			}
			continue;
		}
		Used[BestIdx] = true;
		++Matched;
		ASRCoverActor* ClientCover = ClientCovers[BestIdx];
		const FString ClientLine = SRStationCoverRecord::PieceLine(ClientCover);
		const TMap<FString, FString> ClientFields = SRStationCoverRecord::SplitFields(ClientLine);
		const FString PieceWhere = FString::Printf(TEXT("piece at (%.0f,%.0f)"), HostPos.X, HostPos.Y);

		TypeOk += ClientFields.FindRef(TEXT("type")) == HostFields.FindRef(TEXT("type")) ? 1 : 0;

		const FString& HostSize = HostFields.FindRef(TEXT("size"));
		const FString& ClientSize = ClientFields.FindRef(TEXT("size"));
		if (ClientSize == HostSize)
		{
			++SizeOk;
		}
		else if (MismatchNotes.Num() < 3)
		{
			MismatchNotes.Add(FString::Printf(TEXT("%s size host [%s] client [%s]"), *PieceWhere, *HostSize, *ClientSize));
		}

		const FString& HostMesh = HostFields.FindRef(TEXT("mesh"));
		const FString& ClientMesh = ClientFields.FindRef(TEXT("mesh"));
		if (ClientMesh == HostMesh)
		{
			++MeshOk;
		}
		else if (MismatchNotes.Num() < 3)
		{
			MismatchNotes.Add(FString::Printf(TEXT("%s mesh host [%s] client [%s]"), *PieceWhere, *HostMesh, *ClientMesh));
		}

		const FString& HostMat = HostFields.FindRef(TEXT("mat"));
		const FString& ClientMat = ClientFields.FindRef(TEXT("mat"));
		if (ClientMat == HostMat)
		{
			++MatOk;
		}
		else if (MismatchNotes.Num() < 3)
		{
			MismatchNotes.Add(FString::Printf(TEXT("%s material host [%s] client [%s]"), *PieceWhere, *HostMat, *ClientMat));
		}

		const FString& HostTags = HostFields.FindRef(TEXT("tags"));
		const FString& ClientTags = ClientFields.FindRef(TEXT("tags"));
		if (ClientTags == HostTags)
		{
			++TagOk;
		}
		else if (MismatchNotes.Num() < 3)
		{
			MismatchNotes.Add(FString::Printf(TEXT("%s tags host [%s] client [%s]"), *PieceWhere, *HostTags, *ClientTags));
		}

		FString TintDetail;
		if (SRStationCoverRecord::MatchesStationCoverTint(ClientCover, TintDetail))
		{
			++TintOk;
			if (TintSample.IsEmpty())
			{
				TintSample = TintDetail;
			}
		}
		else if (TintFailDetail.IsEmpty())
		{
			TintFailDetail = FString::Printf(TEXT("%s: %s"), *PieceWhere, *TintDetail);
		}

		if (HostIdx == HostBridgeIndex)
		{
			BridgeClient = ClientCover;
			BridgeClientLine = ClientLine;
		}
	}

	const FString Notes = MismatchNotes.Num() > 0 ? FString::Printf(TEXT("; first gaps: %s"), *FString::Join(MismatchNotes, TEXT(" / "))) : FString();
	Check(Matched == HostCount && ClientCovers.Num() == HostCount && TypeOk == HostCount,
		TEXT("client sees every station cover piece at the host place"),
		FString::Printf(TEXT("matched %d/%d pieces at the host place and facing (client pieces %d)%s"),
			Matched, HostCount, ClientCovers.Num(), *Notes));
	Check(Matched == HostCount && SizeOk == HostCount,
		TEXT("client cover pieces have the host cover size"),
		FString::Printf(TEXT("size matches on %d/%d pieces%s"), SizeOk, HostCount, *Notes));
	Check(Matched == HostCount && MeshOk == HostCount,
		TEXT("client cover meshes show the host size"),
		FString::Printf(TEXT("mesh scale and floor offset match on %d/%d pieces%s"), MeshOk, HostCount, *Notes));
	Check(Matched == HostCount && MatOk == HostCount && TintOk == HostCount,
		TEXT("client cover pieces match the host tint material"),
		FString::Printf(TEXT("%d/%d pieces match the host material, %d/%d carry the station cover tint%s%s"),
			MatOk, HostCount, TintOk, HostCount,
			!TintSample.IsEmpty() ? *FString::Printf(TEXT(": %s"), *TintSample) : *FString::Printf(TEXT("; first bad piece: %s"), *TintFailDetail),
			*Notes));
	Check(Matched == HostCount && TagOk == HostCount,
		TEXT("client cover pieces match the host cover tags"),
		FString::Printf(TEXT("tags match on %d/%d pieces%s"), TagOk, HostCount, *Notes));

	TArray<FString> ClientLines;
	const FString ClientSig = SRStationCoverRecord::BuildSignature(World, Generator, BridgeClient, &ClientLines);
	const bool bSameSignature = !HostSig.IsEmpty() && ClientSig == HostSig;
	FString SigNote;
	if (!bSameSignature)
	{
		TArray<FString> ClientAll;
		ClientSig.ParseIntoArrayLines(ClientAll, false);
		const int32 LineCount = FMath::Max(HostLines.Num(), ClientAll.Num());
		for (int32 Index = 0; Index < LineCount && SigNote.IsEmpty(); ++Index)
		{
			const FString HostLine = HostLines.IsValidIndex(Index) ? HostLines[Index] : FString(TEXT("<missing>"));
			const FString ClientLine = ClientAll.IsValidIndex(Index) ? ClientAll[Index] : FString(TEXT("<missing>"));
			if (HostLine != ClientLine)
			{
				SigNote = FString::Printf(TEXT("; first difference at line %d: host [%s] client [%s]"), Index, *HostLine, *ClientLine);
			}
		}
	}
	Check(bSameSignature, TEXT("client station cover signature equals the host"),
		FString::Printf(TEXT("%d pieces, %d client lines%s"), HostCount, ClientLines.Num(), *SigNote));

	// Corporate station at the same seed: compare its cover pieces with the host record the same
	// way as the derelict pieces: count, place, facing, size, mesh, tint material and tags.
	const FString HostCorporateSig = HostTest ? HostTest->GetCorporateCoverSignature() : FString();
	TArray<FString> HostCorporateLines;
	HostCorporateSig.ParseIntoArrayLines(HostCorporateLines, false);
	TArray<FString> HostCorporatePieces;
	if (HostCorporateLines.Num() > 1)
	{
		HostCorporatePieces.Append(HostCorporateLines.GetData() + 1, HostCorporateLines.Num() - 1);
	}
	TArray<ASRCoverActor*> ClientCorporate;
	SRStationCoverRecord::Collect(World, CorporateGenerator, ClientCorporate);
	const int32 HostCorporateCount = SRStationCoverRecord::ReadHeaderInt(HostCorporateSig, TEXT("count"));
	Check(HostCorporateCount > 0 && ClientCorporate.Num() == HostCorporateCount,
		TEXT("client corporate station cover count matches the host"),
		FString::Printf(TEXT("host %d, client %d"), HostCorporateCount, ClientCorporate.Num()));

	TArray<bool> CorporateUsed;
	CorporateUsed.Init(false, ClientCorporate.Num());
	int32 CorporateMatched = 0;
	int32 CorporateTypeOk = 0;
	int32 CorporateSizeOk = 0;
	int32 CorporateMeshOk = 0;
	int32 CorporateMatOk = 0;
	int32 CorporateTagOk = 0;
	int32 CorporateTintOk = 0;
	FString CorporateTintSample;
	FString CorporateTagSample;
	FString CorporateTintFailDetail;
	TArray<FString> CorporateNotes;
	for (int32 HostIdx = 0; HostIdx < HostCorporatePieces.Num(); ++HostIdx)
	{
		const FString& HostLine = HostCorporatePieces[HostIdx];
		const TMap<FString, FString> HostFields = SRStationCoverRecord::SplitFields(HostLine);
		FVector HostPos = FVector::ZeroVector;
		const FString* HostPosText = HostFields.Find(TEXT("pos"));
		const FString* HostYawText = HostFields.Find(TEXT("yaw"));
		if (!HostPosText || !HostYawText || !SRStationCoverRecord::ReadTriple(*HostPosText, HostPos))
		{
			if (CorporateNotes.Num() < 3)
			{
				CorporateNotes.Add(FString::Printf(TEXT("host piece %d has no readable place: [%s]"), HostIdx, *HostLine));
			}
			continue;
		}
		const float HostYaw = FCString::Atof(**HostYawText);
		int32 BestIdx = INDEX_NONE;
		float BestDistSq = TNumericLimits<float>::Max();
		for (int32 Index = 0; Index < ClientCorporate.Num(); ++Index)
		{
			if (CorporateUsed[Index])
			{
				continue;
			}
			const ASRCoverActor* Cover = ClientCorporate[Index];
			const FVector Loc = Cover->GetActorLocation();
			const float YawDiff = FMath::Abs(FRotator::NormalizeAxis(Cover->GetActorRotation().Yaw - HostYaw));
			if (FVector::Dist2D(Loc, HostPos) > CoverMatchPlaceCm || FMath::Abs(Loc.Z - HostPos.Z) > CoverMatchPlaceCm || YawDiff > CoverMatchYawDeg)
			{
				continue;
			}
			const float DistSq = FVector::DistSquared2D(Loc, HostPos);
			if (DistSq < BestDistSq)
			{
				BestDistSq = DistSq;
				BestIdx = Index;
			}
		}
		if (BestIdx == INDEX_NONE)
		{
			if (CorporateNotes.Num() < 3)
			{
				CorporateNotes.Add(FString::Printf(TEXT("no client cover at (%.0f,%.0f,%.0f) yaw %.0f"), HostPos.X, HostPos.Y, HostPos.Z, HostYaw));
			}
			continue;
		}
		CorporateUsed[BestIdx] = true;
		++CorporateMatched;
		ASRCoverActor* ClientCover = ClientCorporate[BestIdx];
		const FString ClientLine = SRStationCoverRecord::PieceLine(ClientCover);
		const TMap<FString, FString> ClientFields = SRStationCoverRecord::SplitFields(ClientLine);
		const FString PieceWhere = FString::Printf(TEXT("piece at (%.0f,%.0f)"), HostPos.X, HostPos.Y);

		CorporateTypeOk += ClientFields.FindRef(TEXT("type")) == HostFields.FindRef(TEXT("type")) ? 1 : 0;

		const FString& HostSize = HostFields.FindRef(TEXT("size"));
		const FString& ClientSize = ClientFields.FindRef(TEXT("size"));
		if (ClientSize == HostSize)
		{
			++CorporateSizeOk;
		}
		else if (CorporateNotes.Num() < 3)
		{
			CorporateNotes.Add(FString::Printf(TEXT("%s size host [%s] client [%s]"), *PieceWhere, *HostSize, *ClientSize));
		}

		const FString& HostMesh = HostFields.FindRef(TEXT("mesh"));
		const FString& ClientMesh = ClientFields.FindRef(TEXT("mesh"));
		if (ClientMesh == HostMesh)
		{
			++CorporateMeshOk;
		}
		else if (CorporateNotes.Num() < 3)
		{
			CorporateNotes.Add(FString::Printf(TEXT("%s mesh host [%s] client [%s]"), *PieceWhere, *HostMesh, *ClientMesh));
		}

		const FString& HostMat = HostFields.FindRef(TEXT("mat"));
		const FString& ClientMat = ClientFields.FindRef(TEXT("mat"));
		if (ClientMat == HostMat)
		{
			++CorporateMatOk;
		}
		else if (CorporateNotes.Num() < 3)
		{
			CorporateNotes.Add(FString::Printf(TEXT("%s material host [%s] client [%s]"), *PieceWhere, *HostMat, *ClientMat));
		}

		const FString& HostTags = HostFields.FindRef(TEXT("tags"));
		const FString& ClientTags = ClientFields.FindRef(TEXT("tags"));
		if (ClientTags == HostTags)
		{
			++CorporateTagOk;
			if (CorporateTagSample.IsEmpty())
			{
				CorporateTagSample = ClientTags;
			}
		}
		else if (CorporateNotes.Num() < 3)
		{
			CorporateNotes.Add(FString::Printf(TEXT("%s tags host [%s] client [%s]"), *PieceWhere, *HostTags, *ClientTags));
		}

		FString Detail;
		if (SRStationCoverRecord::MatchesStationCoverTint(ClientCover, Detail, true))
		{
			++CorporateTintOk;
			if (CorporateTintSample.IsEmpty())
			{
				CorporateTintSample = Detail;
			}
		}
		else if (CorporateTintFailDetail.IsEmpty())
		{
			CorporateTintFailDetail = FString::Printf(TEXT("%s: %s"), *PieceWhere, *Detail);
		}
	}

	const FString CorporateNotesText = CorporateNotes.Num() > 0 ? FString::Printf(TEXT("; first gaps: %s"), *FString::Join(CorporateNotes, TEXT(" / "))) : FString();
	Check(CorporateMatched == HostCorporateCount && ClientCorporate.Num() == HostCorporateCount && CorporateTypeOk == HostCorporateCount,
		TEXT("client sees every corporate station cover piece at the host place"),
		FString::Printf(TEXT("matched %d/%d pieces at the host place and facing (client pieces %d)%s"),
			CorporateMatched, HostCorporateCount, ClientCorporate.Num(), *CorporateNotesText));
	Check(CorporateMatched == HostCorporateCount && CorporateSizeOk == HostCorporateCount,
		TEXT("client corporate cover pieces have the host cover size"),
		FString::Printf(TEXT("size matches on %d/%d pieces%s"), CorporateSizeOk, HostCorporateCount, *CorporateNotesText));
	Check(CorporateMatched == HostCorporateCount && CorporateMeshOk == HostCorporateCount,
		TEXT("client corporate cover meshes show the host size"),
		FString::Printf(TEXT("mesh scale and floor offset match on %d/%d pieces%s"), CorporateMeshOk, HostCorporateCount, *CorporateNotesText));
	Check(CorporateMatched == HostCorporateCount && CorporateMatOk == HostCorporateCount && CorporateTintOk == HostCorporateCount,
		TEXT("client corporate cover pieces match the host tint material"),
		FString::Printf(TEXT("%d/%d pieces match the host material, %d/%d carry the corporate cover tint%s%s"),
			CorporateMatOk, HostCorporateCount, CorporateTintOk, HostCorporateCount,
			!CorporateTintSample.IsEmpty() ? *FString::Printf(TEXT(": %s"), *CorporateTintSample) : *FString::Printf(TEXT("; first bad piece: %s"), *CorporateTintFailDetail),
			*CorporateNotesText));
	Check(CorporateMatched == HostCorporateCount && CorporateTagOk == HostCorporateCount,
		TEXT("client corporate cover pieces match the host cover tags"),
		FString::Printf(TEXT("tags match on %d/%d pieces%s%s"), CorporateTagOk, HostCorporateCount,
			!CorporateTagSample.IsEmpty() ? *FString::Printf(TEXT(": tags=%s"), *CorporateTagSample) : TEXT(""), *CorporateNotesText));
	Check(HostCorporateCount > 0 && ClientCorporate.Num() == HostCorporateCount && CorporateTintOk == ClientCorporate.Num(),
		TEXT("client corporate cover pieces carry the corporate cover tint"),
		HostCorporateCount > 0 && ClientCorporate.Num() == HostCorporateCount && CorporateTintOk == ClientCorporate.Num()
			? FString::Printf(TEXT("%d/%d pieces: %s"), CorporateTintOk, ClientCorporate.Num(), *CorporateTintSample)
			: FString::Printf(TEXT("%d/%d pieces tinted (host %d); first bad piece: %s"),
				CorporateTintOk, ClientCorporate.Num(), HostCorporateCount, *CorporateTintFailDetail));
	const FString ClientCorporateSig = SRStationCoverRecord::BuildSignature(World, CorporateGenerator, nullptr);
	const bool bSameCorporateSignature = !HostCorporateSig.IsEmpty() && ClientCorporateSig == HostCorporateSig;
	FString CorporateSigNote;
	if (!bSameCorporateSignature)
	{
		TArray<FString> ClientCorporateLines;
		ClientCorporateSig.ParseIntoArrayLines(ClientCorporateLines, false);
		const int32 LineCount = FMath::Max(HostCorporateLines.Num(), ClientCorporateLines.Num());
		for (int32 Index = 0; Index < LineCount && CorporateSigNote.IsEmpty(); ++Index)
		{
			const FString HostLine = HostCorporateLines.IsValidIndex(Index) ? HostCorporateLines[Index] : FString(TEXT("<missing>"));
			const FString ClientLine = ClientCorporateLines.IsValidIndex(Index) ? ClientCorporateLines[Index] : FString(TEXT("<missing>"));
			if (HostLine != ClientLine)
			{
				CorporateSigNote = FString::Printf(TEXT("; first difference at line %d: host [%s] client [%s]"), Index, *HostLine, *ClientLine);
			}
		}
	}
	Check(bSameCorporateSignature, TEXT("client corporate station cover signature equals the host"),
		FString::Printf(TEXT("%d pieces, %d client lines%s"), HostCorporateCount, ClientCorporate.Num(), *CorporateSigNote));

	const FString* HostBridgeLine = HostPieces.IsValidIndex(HostBridgeIndex) ? &HostPieces[HostBridgeIndex] : nullptr;
	const bool bBridgeOk = BridgeClient && HostBridgeLine && BridgeClient->GetCoverType() == ESRCoverType::High
		&& BridgeClientLine == *HostBridgeLine;
	if (BridgeClient)
	{
		const FVector Origin = BridgeClient->GetCoverOrigin();
		Check(bBridgeOk, TEXT("client Bridge high cover matches the host piece"),
			FString::Printf(TEXT("cover=%s pos=(%.0f,%.0f,%.0f) yaw=%.0f type=%d height=%.0f halfWidth=%.0f depth=%.0f"),
				*BridgeClient->GetName(), Origin.X, Origin.Y, Origin.Z, BridgeClient->GetActorRotation().Yaw,
				static_cast<int32>(BridgeClient->GetCoverType()), BridgeClient->CoverHeight, BridgeClient->CoverHalfWidth, BridgeClient->CoverDepth));
	}
	else
	{
		Check(false, TEXT("client Bridge high cover matches the host piece"),
			FString::Printf(TEXT("host bridge index %d of %d host pieces; no client cover matched it"), HostBridgeIndex, HostPieces.Num()));
	}

	BridgeCover = BridgeClient;
	Phase = (BridgeCover && LocalMarine) ? EPhase::WalkToCover : EPhase::Finished;
	PhaseTime = 0.0f;
	EnterTime = -1.0f;
	bHostWalkStarted = false;
	if (Phase == EPhase::Finished)
	{
		Check(false, TEXT("client player walks to the Bridge high cover with the real W key"), TEXT("no Bridge high cover or local Marine on the client"));
		Check(false, TEXT("Space enters the Bridge high cover on the client"), TEXT("no Bridge high cover or local Marine on the client"));
		Finish();
	}
}

void ASRStationCoverNetObserver::FinishEnter()
{
	USRCoverComponent* CoverComp = LocalMarine ? LocalMarine->GetCoverComponent() : nullptr;
	const bool bIn = CoverComp && BridgeCover && CoverComp->IsInCover() && CoverComp->GetCurrentCover() == BridgeCover;
	const int32 SlotIndex = CoverComp ? CoverComp->GetCurrentSlot().Index : INDEX_NONE;
	const bool bSlotOccupied = BridgeCover && SlotIndex != INDEX_NONE && BridgeCover->IsSlotOccupied(SlotIndex);
	const bool bCrouch = LocalMarine && LocalMarine->IsCrouchingForCover();

	Check(bWalkReached && WalkTravel > 150.0f, TEXT("client player walks to the Bridge high cover with the real W key"),
		FString::Printf(TEXT("walked=%.0f cm stopped %.0f cm from the cover face"), WalkTravel, WalkGap));
	Check(bIn && bCrouch, TEXT("Space enters the Bridge high cover on the client"),
		FString::Printf(TEXT("inCover=%d state=%d cover=%s type=%d height=%.0f slot=%d slotOccupied=%d crouching=%d loc=(%.0f,%.0f)"),
			CoverComp && CoverComp->IsInCover() ? 1 : 0,
			CoverComp ? static_cast<int32>(CoverComp->GetCoverState()) : -1,
			BridgeCover ? *BridgeCover->GetName() : TEXT("none"),
			BridgeCover ? static_cast<int32>(BridgeCover->GetCoverType()) : -1,
			BridgeCover ? BridgeCover->CoverHeight : 0.0f, SlotIndex, bSlotOccupied ? 1 : 0, bCrouch ? 1 : 0,
			LocalMarine ? LocalMarine->GetActorLocation().X : 0.0f, LocalMarine ? LocalMarine->GetActorLocation().Y : 0.0f));
	Finish();
}

void ASRStationCoverNetObserver::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	if (bFinished)
	{
		return;
	}
	TotalTime += DeltaSeconds;
	PhaseTime += DeltaSeconds;
	UWorld* World = GetWorld();
	if (!World)
	{
		return;
	}
	if (PendingReleaseKey.IsValid() && World->GetTimeSeconds() >= PendingReleaseTime)
	{
		SetLocalKey(PendingReleaseKey, false);
		PendingReleaseKey = FKey();
		PendingReleaseTime = -1.0f;
	}
	if (TotalTime > CoverObserverTimeoutSeconds)
	{
		Check(false, TEXT("station cover co-op client check completes"), TEXT("timeout after 110 s"));
		Finish();
		return;
	}
	APlayerController* PC = World->GetFirstPlayerController();
	if (!LocalMarine && PC)
	{
		LocalMarine = Cast<ASRMarineCharacter>(PC->GetPawn());
	}

	switch (Phase)
	{
	case EPhase::WaitHost:
	{
		if (!HostTest)
		{
			for (TActorIterator<ASRStationCoverNetTest> It(World); It; ++It)
			{
				HostTest = *It;
				break;
			}
		}
		if (!Generator || !CorporateGenerator)
		{
			for (TActorIterator<ASRStationGenerator> It(World); It; ++It)
			{
				if (!It->IsCorporate() && !Generator && It->GetBuiltSeed() == CoverObserverTestSeed
					&& It->GetVisualCorridorMeshCount() > 0)
				{
					Generator = *It;
				}
				else if (It->IsCorporate() && !CorporateGenerator && It->GetBuiltSeed() == CoverObserverTestSeed)
				{
					CorporateGenerator = *It;
				}
			}
		}
		if (!HostTest || !Generator || !CorporateGenerator || !LocalMarine)
		{
			break;
		}
		const FString HostSig = HostTest->GetCoverSignature();
		const FString HostCorporateSig = HostTest->GetCorporateCoverSignature();
		if (HostSig.IsEmpty() || HostCorporateSig.IsEmpty())
		{
			break;
		}
		const int32 HostCount = SRStationCoverRecord::ReadHeaderInt(HostSig, TEXT("count"));
		const int32 HostCorporateCount = SRStationCoverRecord::ReadHeaderInt(HostCorporateSig, TEXT("count"));
		SignatureWaitTime += DeltaSeconds;
		TArray<ASRCoverActor*> Arrived;
		SRStationCoverRecord::Collect(World, Generator, Arrived);
		TArray<ASRCoverActor*> CorporateArrived;
		SRStationCoverRecord::Collect(World, CorporateGenerator, CorporateArrived);
		// Cover actors are runtime actors and cross the link one by one, so wait for all of
		// them (map station and corporate station) or for the arrival window to close, then
		// report what the client sees.
		if (HostCount <= 0 || HostCorporateCount <= 0
			|| ((Arrived.Num() < HostCount || CorporateArrived.Num() < HostCorporateCount) && SignatureWaitTime < CoverArrivalWaitSeconds))
		{
			break;
		}
		UE_LOG(LogAetherwakeEmpires, Warning,
			TEXT("[StationCoverObserve] host record seen at %.2f s: %d host pieces, %d client cover actors; corporate %d host pieces, %d client cover actors."),
			TotalTime, HostCount, Arrived.Num(), HostCorporateCount, CorporateArrived.Num());
		RunCompare();
		break;
	}

	case EPhase::WalkToCover:
	{
		if (!BridgeCover || !LocalMarine)
		{
			FinishEnter();
			break;
		}
		APlayerController* MarinePC = Cast<APlayerController>(LocalMarine->GetController());
		if (!MarinePC)
		{
			break;
		}
		const FVector HostPawn = HostTest ? HostTest->GetHostPawnLocation() : FVector::ZeroVector;
		const bool bHostAway = FVector::Dist2D(HostPawn, LocalMarine->GetActorLocation()) > CoverHostAwayBeforeWalkCm;
		if (!bHostAway && PhaseTime < CoverHostAwayWaitSeconds)
		{
			break;
		}
		if (!bHostWalkStarted)
		{
			bHostWalkStarted = true;
			PhaseTime = 0.0f;
			SpawnLocation = LocalMarine->GetActorLocation();
			MarinePC->SetControlRotation(FRotator(0.0f, (-BridgeCover->GetCoverNormal()).Rotation().Yaw, 0.0f));
			SetLocalKey(EKeys::W, true);
			LogStep(TEXT("walk to bridge high cover"), FString::Printf(TEXT("start=(%.0f,%.0f) cover=%s hostAway=%d"),
				SpawnLocation.X, SpawnLocation.Y, *BridgeCover->GetName(), bHostAway ? 1 : 0));
		}
		const FVector FaceCentre = BridgeCover->GetCoverOrigin() + BridgeCover->GetCoverNormal() * BridgeCover->CoverDepth * 0.5f;
		const float FaceGap = FVector::DotProduct(LocalMarine->GetActorLocation() - FaceCentre, BridgeCover->GetCoverNormal());
		if (FaceGap <= CoverWalkStopGapCm || PhaseTime >= 6.0f)
		{
			SetLocalKey(EKeys::W, false);
			WalkGap = FaceGap;
			WalkTravel = FVector::Dist2D(LocalMarine->GetActorLocation(), SpawnLocation);
			bWalkReached = FaceGap <= CoverWalkStopGapCm;
			LogStep(TEXT("walk stop"), FString::Printf(TEXT("walked=%.0f cm gap=%.0f cm reached=%d"),
				WalkTravel, WalkGap, bWalkReached ? 1 : 0));
			Phase = EPhase::PressCover;
			PhaseTime = 0.0f;
			bCoverPressed = false;
		}
		break;
	}

	case EPhase::PressCover:
	{
		if (!bCoverPressed && PhaseTime >= 0.10f)
		{
			bCoverPressed = true;
			LogStep(TEXT("press cover"), FString::Printf(TEXT("keys=Space gap=%.0f cm"), WalkGap));
			SetLocalKey(EKeys::SpaceBar, true);
			PendingReleaseKey = EKeys::SpaceBar;
			PendingReleaseTime = World->GetTimeSeconds() + 0.08f;
		}
		if (PhaseTime >= 1.0f)
		{
			Phase = EPhase::EnterSettle;
			PhaseTime = 0.0f;
		}
		break;
	}

	case EPhase::EnterSettle:
	{
		USRCoverComponent* CoverComp = LocalMarine ? LocalMarine->GetCoverComponent() : nullptr;
		const bool bIn = CoverComp && BridgeCover && CoverComp->IsInCover() && CoverComp->GetCurrentCover() == BridgeCover;
		if (bIn && EnterTime < 0.0f)
		{
			EnterTime = TotalTime;
		}
		const bool bReady = bIn && EnterTime >= 0.0f && (TotalTime - EnterTime) >= 0.6f;
		if (!bReady && PhaseTime < 3.0f)
		{
			break;
		}
		FinishEnter();
		break;
	}

	case EPhase::Finished:
	default:
		break;
	}
}

void ASRStationCoverNetObserver::Finish()
{
	if (bFinished)
	{
		return;
	}
	bFinished = true;
	Phase = EPhase::Finished;
	for (const FKey& Key : DownKeys.Array())
	{
		SetLocalKey(Key, false);
	}
	const FString Summary = FString::Printf(TEXT("RESULT: %s (%d checks, %d failed)"),
		Failures == 0 ? TEXT("PASS") : TEXT("FAIL"), Checks, Failures);
	Results.Add(Summary);
	UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[StationCoverObserve] %s"), *Summary);

	TArray<FString> Lines;
	Lines.Add(SRBuildMarker());
	Lines.Append(Results);
	const FString Path = FPaths::ProjectSavedDir() / TEXT("StationCoverSyncClientReport.txt");
	FFileHelper::SaveStringToFile(FString::Join(Lines, TEXT("\n")) + TEXT("\n"), *Path);
	UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[StationCoverObserve] report written to %s"), *Path);
	FPlatformMisc::RequestExit(false);
}
