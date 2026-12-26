#include "Tests/SRStationCoverNetObserver.h"

#include "AetherwakeEmpires.h"
#include "Animation/AnimMontage.h"
#include "Animation/AnimSequence.h"
#include "Components/CapsuleComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Cover/SRCoverActor.h"
#include "Cover/SRCoverComponent.h"
#include "Cover/SRCoverTypes.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/CharacterMovementComponent.h"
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
	constexpr float CoverHighExitWaitSeconds = 2.0f;
	constexpr float CoverLowStandToleranceCm = 20.0f;
	constexpr float CoverLowWalkSeconds = 10.0f;
	constexpr float CoverLowFaceWalkSeconds = 2.5f;
	constexpr float CoverCorpPlaceWaitSeconds = 0.75f;
	// Tall-wall stand-back face gap tolerance at the Bridge wall (same 4 cm limit as Cover_Wall_D).
	constexpr float CoverBridgeStandBackErrorCm = 4.0f;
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
	bCoverPressed = false;
	bPhaseActed = false;
	if (Phase == EPhase::Finished)
	{
		Check(false, TEXT("client player walks to the Bridge high cover with the real W key"), TEXT("no Bridge high cover or local Marine on the client"));
		Check(false, TEXT("Space enters the Bridge high cover on the client"), TEXT("no Bridge high cover or local Marine on the client"));
		Check(false, TEXT("client Bridge high cover holds the raised standing hold"), TEXT("no Bridge high cover or local Marine on the client"));
		Check(false, TEXT("client stands back from the Bridge wall"), TEXT("no Bridge high cover or local Marine on the client"));
		Check(false, TEXT("client leaves the Bridge wall and drops the raised standing hold"), TEXT("no Bridge high cover or local Marine on the client"));
		Check(false, TEXT("client Bridge low cover matches the host piece"), TEXT("no Bridge high cover or local Marine on the client"));
		Check(false, TEXT("client player walks to the Bridge low cover with the real W key"), TEXT("no Bridge high cover or local Marine on the client"));
		Check(false, TEXT("Space enters the Bridge low cover on the client"), TEXT("no Bridge high cover or local Marine on the client"));
		Check(false, TEXT("client low cover plays the low-ready crouch pose"), TEXT("no Bridge high cover or local Marine on the client"));
		Check(false, TEXT("client corporate low cover matches the host piece"), TEXT("no Bridge high cover or local Marine on the client"));
		Check(false, TEXT("client player walks to the corporate low cover with the real W key"), TEXT("no Bridge high cover or local Marine on the client"));
		Check(false, TEXT("Space enters the corporate low cover on the client"), TEXT("no Bridge high cover or local Marine on the client"));
		Check(false, TEXT("client corporate low cover plays the low-ready crouch pose"), TEXT("no Bridge high cover or local Marine on the client"));
		Finish();
	}
}

bool ASRStationCoverNetObserver::PickBridgeLowCover()
{
	const FVector From = LocalMarine ? LocalMarine->GetActorLocation() : FVector::ZeroVector;
	return PickLowCover(Generator.Get(), From, TEXT("Bridge"));
}

bool ASRStationCoverNetObserver::PickLowCover(ASRStationGenerator* Gen, const FVector& From, const FString& Label)
{
	UWorld* World = GetWorld();
	ASRMarineCharacter* M = LocalMarine.Get();
	if (!World || !Gen || !M)
	{
		PickNote = TEXT("no generator, world or Marine");
		return false;
	}
	const SRStation::FLayout Layout = SRStation::GenerateLayout(CoverObserverTestSeed);
	const int32 BridgeIndex = Layout.FindRoom(SRStation::ERoomRole::Bridge);
	if (!Layout.Rooms.IsValidIndex(BridgeIndex))
	{
		PickNote = TEXT("no Bridge room in the layout");
		return false;
	}
	const SRStation::FRoom& Bridge = Layout.Rooms[BridgeIndex];
	const FTransform Xf = Gen->GetActorTransform();
	const FVector CornerA = Xf.TransformPosition(SRStation::WorldMin(Bridge.Cells));
	const FVector CornerB = Xf.TransformPosition(SRStation::WorldMax(Bridge.Cells));
	LowBridgeMinX = FMath::Min(CornerA.X, CornerB.X);
	LowBridgeMaxX = FMath::Max(CornerA.X, CornerB.X);
	LowBridgeMinY = FMath::Min(CornerA.Y, CornerB.Y);
	LowBridgeMaxY = FMath::Max(CornerA.Y, CornerB.Y);

	TArray<ASRCoverActor*> All;
	SRStationCoverRecord::Collect(World, Gen, All);
	TArray<ASRCoverActor*> Candidates;
	for (ASRCoverActor* Cover : All)
	{
		if (!Cover || Cover->GetCoverType() != ESRCoverType::Low)
		{
			continue;
		}
		const FVector Origin = Cover->GetActorLocation();
		if (Origin.X < LowBridgeMinX || Origin.X > LowBridgeMaxX || Origin.Y < LowBridgeMinY || Origin.Y > LowBridgeMaxY)
		{
			continue;
		}
		Candidates.Add(Cover);
	}
	const FVector StartLocation = From;
	Candidates.Sort([&StartLocation](const ASRCoverActor& A, const ASRCoverActor& B)
	{
		return FVector::DistSquared2D(A.GetActorLocation(), StartLocation) < FVector::DistSquared2D(B.GetActorLocation(), StartLocation);
	});
	UE_LOG(LogAetherwakeEmpires, Warning,
		TEXT("[StationCoverObserve] %s low cover pick: room x %.0f..%.0f y %.0f..%.0f, %d low pieces, from (%.0f,%.0f)."),
		*Label, LowBridgeMinX, LowBridgeMaxX, LowBridgeMinY, LowBridgeMaxY, Candidates.Num(), StartLocation.X, StartLocation.Y);
	if (Candidates.Num() == 0)
	{
		PickNote = FString::Printf(TEXT("no low-cover piece inside the %s room"), *Label);
		return false;
	}

	const UCapsuleComponent* Capsule = M->GetCapsuleComponent();
	const float Radius = Capsule ? Capsule->GetScaledCapsuleRadius() : 45.0f;
	const float HalfHeight = Capsule ? Capsule->GetScaledCapsuleHalfHeight() : 96.0f;
	FCollisionQueryParams Params(SCENE_QUERY_STAT(SRStationCoverLowCoverPath), false, M);
	auto MakeStand = [&StartLocation](const ASRCoverActor* Cover)
	{
		const FVector FaceCentre = Cover->GetCoverOrigin() + Cover->GetCoverNormal() * Cover->CoverDepth * 0.5f;
		const FVector Stand = FaceCentre + Cover->GetCoverNormal() * CoverWalkStopGapCm;
		return FVector(Stand.X, Stand.Y, StartLocation.Z);
	};
	// First choice: the nearest Bridge low-cover piece with an open straight floor path from
	// where the Marine stands now to a point in front of its face.
	for (ASRCoverActor* Cover : Candidates)
	{
		const FVector Stand = MakeStand(Cover);
		FHitResult Hit;
		const bool bBlocked = World->SweepSingleByChannel(Hit, StartLocation, Stand, FQuat::Identity, ECC_Pawn,
			FCollisionShape::MakeCapsule(Radius, HalfHeight), Params);
		if (bBlocked)
		{
			UE_LOG(LogAetherwakeEmpires, Warning,
				TEXT("[StationCoverObserve] path to %s low cover %s at (%.0f,%.0f) is blocked by %s at (%.0f,%.0f)."),
				*Label, *Cover->GetName(), Cover->GetActorLocation().X, Cover->GetActorLocation().Y,
				Hit.GetActor() ? *Hit.GetActor()->GetName() : TEXT("none"), Hit.ImpactPoint.X, Hit.ImpactPoint.Y);
			continue;
		}
		LowCover = Cover;
		LowStandPoint = Stand;
		PickNote = FString::Printf(TEXT("first clear straight path of %d %s low-cover pieces"), Candidates.Num(), *Label);
		return true;
	}
	LowCover = Candidates[0];
	LowStandPoint = MakeStand(Candidates[0]);
	PickNote = FString::Printf(TEXT("no clear straight path; using nearest of %d %s low-cover pieces"), Candidates.Num(), *Label);
	return true;
}

bool ASRStationCoverNetObserver::IsRaisedCoverBody() const
{
	const ASRMarineCharacter* M = LocalMarine.Get();
	if (!M)
	{
		return false;
	}
	const USkeletalMeshComponent* Mesh = M->GetMesh();
	const USkeletalMesh* SkinnedMesh = Mesh ? Mesh->GetSkeletalMeshAsset() : nullptr;
	const UAnimMontage* Montage = M->GetActiveBodyAnimationMontage();
	const UAnimSequence* Sequence = Montage ? Cast<UAnimSequence>(Montage->GetFirstAnimReference()) : nullptr;
	const USkeleton* MeshSkeleton = SkinnedMesh ? SkinnedMesh->GetSkeleton() : nullptr;
	return MeshSkeleton && Montage && Sequence && Montage->GetSkeleton() == MeshSkeleton
		&& M->IsBodyAnimationPlaying() && M->GetBodyAnimationStateName() == TEXT("CoverStanding")
		&& M->GetActiveBodyAnimationName().Contains(TEXT("CoverStanding"));
}

bool ASRStationCoverNetObserver::IsLowReadyCoverBody() const
{
	const ASRMarineCharacter* M = LocalMarine.Get();
	if (!M)
	{
		return false;
	}
	const USkeletalMeshComponent* Mesh = M->GetMesh();
	const USkeletalMesh* SkinnedMesh = Mesh ? Mesh->GetSkeletalMeshAsset() : nullptr;
	const UAnimMontage* Montage = M->GetActiveBodyAnimationMontage();
	const UAnimSequence* Sequence = Montage ? Cast<UAnimSequence>(Montage->GetFirstAnimReference()) : nullptr;
	const USkeleton* MeshSkeleton = SkinnedMesh ? SkinnedMesh->GetSkeleton() : nullptr;
	return MeshSkeleton && Montage && Sequence && Montage->GetSkeleton() == MeshSkeleton
		&& M->IsBodyAnimationPlaying() && M->GetBodyAnimationStateName() == TEXT("CoverCrouching")
		&& M->GetActiveBodyAnimationName().Contains(TEXT("CoverCrouching"));
}

void ASRStationCoverNetObserver::FinishEnter()
{
	USRCoverComponent* CoverComp = LocalMarine ? LocalMarine->GetCoverComponent() : nullptr;
	const bool bIn = CoverComp && BridgeCover && CoverComp->IsInCover() && CoverComp->GetCurrentCover() == BridgeCover;
	const int32 SlotIndex = CoverComp ? CoverComp->GetCurrentSlot().Index : INDEX_NONE;
	const bool bSlotOccupied = BridgeCover && SlotIndex != INDEX_NONE && BridgeCover->IsSlotOccupied(SlotIndex);
	const bool bCrouch = LocalMarine && LocalMarine->IsCrouchingForCover();
	const bool bRaised = LocalMarine && LocalMarine->IsRaisedCoverStanding();
	const ASRWeaponBase* Weapon = LocalMarine ? LocalMarine->GetEquippedWeapon() : nullptr;
	const USRWeaponAnimComponent* Anim = Weapon ? Weapon->GetWeaponAnim() : nullptr;

	Check(bWalkReached && WalkTravel > 150.0f, TEXT("client player walks to the Bridge high cover with the real W key"),
		FString::Printf(TEXT("walked=%.0f cm stopped %.0f cm from the cover face"), WalkTravel, WalkGap));
	// The Bridge wall is tall cover within the raised limit (150 cm): the Marine stands in the
	// raised standing cover hold at the wall, not in the low-ready crouch.
	Check(bIn && bRaised && !bCrouch, TEXT("Space enters the Bridge high cover on the client"),
		FString::Printf(TEXT("inCover=%d state=%d cover=%s type=%d height=%.0f slot=%d slotOccupied=%d crouching=%d raised=%d loc=(%.0f,%.0f)"),
			CoverComp && CoverComp->IsInCover() ? 1 : 0,
			CoverComp ? static_cast<int32>(CoverComp->GetCoverState()) : -1,
			BridgeCover ? *BridgeCover->GetName() : TEXT("none"),
			BridgeCover ? static_cast<int32>(BridgeCover->GetCoverType()) : -1,
			BridgeCover ? BridgeCover->CoverHeight : 0.0f, SlotIndex, bSlotOccupied ? 1 : 0, bCrouch ? 1 : 0,
			bRaised ? 1 : 0,
			LocalMarine ? LocalMarine->GetActorLocation().X : 0.0f, LocalMarine ? LocalMarine->GetActorLocation().Y : 0.0f));
	// Tall-wall hold and stand-back checks at the Bridge wall: the raised standing cover hold
	// must hold on every sampled frame in the cover, and the Marine must stand back from the
	// face by the tall stand-back gap.
	Check(HighSettleFrames > 0 && bHighSettleOk && bIn, TEXT("client Bridge high cover holds the raised standing hold"),
		FString::Printf(TEXT("frames=%d inCover=%d crouching=%d raised=%d bodyState=%s montage=%s playing=%d pose=%s okAll=%d%s"),
			HighSettleFrames, bIn ? 1 : 0, bCrouch ? 1 : 0, bRaised ? 1 : 0,
			LocalMarine ? *LocalMarine->GetBodyAnimationStateName() : TEXT("none"),
			LocalMarine ? *LocalMarine->GetActiveBodyAnimationName() : TEXT("none"),
			LocalMarine && LocalMarine->IsBodyAnimationPlaying() ? 1 : 0,
			Anim ? *Anim->GetCurrentPoseName() : TEXT("none"),
			bHighSettleOk ? 1 : 0,
			FirstHighSettleIssue.IsEmpty() ? TEXT("") : *FString::Printf(TEXT("; first issue: %s"), *FirstHighSettleIssue)));
	Check(HighSettleFrames > 0 && HighFaceErrorMax <= CoverBridgeStandBackErrorCm, TEXT("client stands back from the Bridge wall"),
		FString::Printf(TEXT("%.1f cm from the face, expected %.1f cm (worst error %.1f cm, limit %.0f cm), frames=%d"),
			HighFaceDistance, HighExpectedDistance, HighFaceErrorMax, CoverBridgeStandBackErrorCm, HighSettleFrames));

	// Stay in the check: leave the high cover with Space again, then walk to a Bridge low-cover
	// piece and enter it in the low-ready crouch pose.
	Phase = EPhase::LeaveHighCover;
	PhaseTime = 0.0f;
	EnterTime = -1.0f;
	bCoverPressed = false;
	bPhaseActed = false;
}

void ASRStationCoverNetObserver::FinishLowEnter()
{
	if (bCorporateLowTarget)
	{
		FinishCorporateLowEnter();
		return;
	}
	USRCoverComponent* CoverComp = LocalMarine ? LocalMarine->GetCoverComponent() : nullptr;
	const bool bIn = CoverComp && LowCover && CoverComp->IsInCover() && CoverComp->GetCurrentCover() == LowCover;
	const int32 SlotIndex = CoverComp ? CoverComp->GetCurrentSlot().Index : INDEX_NONE;
	const bool bSlotOccupied = LowCover && SlotIndex != INDEX_NONE && LowCover->IsSlotOccupied(SlotIndex);
	const bool bCrouch = LocalMarine && LocalMarine->IsCrouchingForCover();

	// The low cover must be one of the host's recorded pieces, inside the Bridge room.
	FString LowLine;
	bool bHostPiece = false;
	bool bInBridge = false;
	if (LowCover)
	{
		LowLine = SRStationCoverRecord::PieceLine(LowCover);
		const FVector Origin = LowCover->GetActorLocation();
		bInBridge = Origin.X >= LowBridgeMinX && Origin.X <= LowBridgeMaxX && Origin.Y >= LowBridgeMinY && Origin.Y <= LowBridgeMaxY;
		const FString HostSig = HostTest ? HostTest->GetCoverSignature() : FString();
		TArray<FString> HostLines;
		HostSig.ParseIntoArrayLines(HostLines, false);
		for (int32 Index = 1; Index < HostLines.Num(); ++Index)
		{
			if (HostLines[Index] == LowLine)
			{
				bHostPiece = true;
				break;
			}
		}
	}
	if (LowCover)
	{
		const FVector Origin = LowCover->GetActorLocation();
		Check(LowCover->GetCoverType() == ESRCoverType::Low && bInBridge && bHostPiece,
			TEXT("client Bridge low cover matches the host piece"),
			FString::Printf(TEXT("cover=%s pos=(%.0f,%.0f,%.0f) yaw=%.0f type=%d height=%.0f halfWidth=%.0f depth=%.0f bridgeRect=(%.0f..%.0f, %.0f..%.0f) hostPiece=%d pick=[%s]"),
				*LowCover->GetName(), Origin.X, Origin.Y, Origin.Z, LowCover->GetActorRotation().Yaw,
				static_cast<int32>(LowCover->GetCoverType()), LowCover->CoverHeight, LowCover->CoverHalfWidth, LowCover->CoverDepth,
				LowBridgeMinX, LowBridgeMaxX, LowBridgeMinY, LowBridgeMaxY, bHostPiece ? 1 : 0, *PickNote));
	}
	else
	{
		Check(false, TEXT("client Bridge low cover matches the host piece"),
			FString::Printf(TEXT("no usable Bridge low cover: %s"), *PickNote));
	}

	Check(bLowStandReached && bLowWalkReached && LowWalkTravel > 150.0f,
		TEXT("client player walks to the Bridge low cover with the real W key"),
		FString::Printf(TEXT("walked=%.0f cm stand=%.0f cm (reached=%d) stopped %.0f cm from the cover face (reached=%d)"),
			LowWalkTravel, LowWalkStandDist, bLowStandReached ? 1 : 0, LowWalkGap, bLowWalkReached ? 1 : 0));

	Check(bIn && bCrouch && LowCover && LowCover->GetCoverType() == ESRCoverType::Low,
		TEXT("Space enters the Bridge low cover on the client"),
		FString::Printf(TEXT("inCover=%d state=%d cover=%s type=%d height=%.0f slot=%d slotOccupied=%d crouching=%d loc=(%.0f,%.0f)"),
			CoverComp && CoverComp->IsInCover() ? 1 : 0,
			CoverComp ? static_cast<int32>(CoverComp->GetCoverState()) : -1,
			LowCover ? *LowCover->GetName() : TEXT("none"),
			LowCover ? static_cast<int32>(LowCover->GetCoverType()) : -1,
			LowCover ? LowCover->CoverHeight : 0.0f, SlotIndex, bSlotOccupied ? 1 : 0, bCrouch ? 1 : 0,
			LocalMarine ? LocalMarine->GetActorLocation().X : 0.0f, LocalMarine ? LocalMarine->GetActorLocation().Y : 0.0f));

	const ASRWeaponBase* Weapon = LocalMarine ? LocalMarine->GetEquippedWeapon() : nullptr;
	const USRWeaponAnimComponent* Anim = Weapon ? Weapon->GetWeaponAnim() : nullptr;
	Check(LowSettleFrames > 0 && bLowSettleOk && bIn,
		TEXT("client low cover plays the low-ready crouch pose"),
		FString::Printf(TEXT("frames=%d inCover=%d crouching=%d bodyState=%s montage=%s playing=%d pose=%s okAll=%d%s"),
			LowSettleFrames, bIn ? 1 : 0, bCrouch ? 1 : 0,
			LocalMarine ? *LocalMarine->GetBodyAnimationStateName() : TEXT("none"),
			LocalMarine ? *LocalMarine->GetActiveBodyAnimationName() : TEXT("none"),
			LocalMarine && LocalMarine->IsBodyAnimationPlaying() ? 1 : 0,
			Anim ? *Anim->GetCurrentPoseName() : TEXT("none"),
			bLowSettleOk ? 1 : 0,
			FirstLowSettleIssue.IsEmpty() ? TEXT("") : *FString::Printf(TEXT("; first issue: %s"), *FirstLowSettleIssue)));
	Check(bHighLeftSeen && bHighStanceDropped, TEXT("client leaves the Bridge wall and drops the raised standing hold"),
		FString::Printf(TEXT("left the Bridge wall: %s, raised standing hold off after leaving: %s"),
			bHighLeftSeen ? TEXT("yes") : TEXT("no"), bHighStanceDropped ? TEXT("yes") : TEXT("no")));
	// Stay in the check: after the Bridge low cover, walk to a corporate station low-cover piece
	// the same way.
	const bool bBridgeLowOk = bIn && LowCover && LowCover->GetCoverType() == ESRCoverType::Low
		&& LowSettleFrames > 0 && bLowSettleOk;
	if (!bBridgeLowOk)
	{
		FailCorporateLowChecks(TEXT("the client player did not enter the Bridge low cover"));
		return;
	}
	BeginCorporateLowWalk();
}

void ASRStationCoverNetObserver::BeginCorporateLowWalk()
{
	// Leave the Bridge low cover so the host can move this player to the corporate station:
	// the same exit the cover input uses when the cover cannot be vaulted.
	if (LocalMarine)
	{
		LogStep(TEXT("leave bridge low cover"), FString::Printf(TEXT("cover=%s"), LowCover ? *LowCover->GetName() : TEXT("none")));
		if (USRCoverComponent* CoverComp = LocalMarine->GetCoverComponent())
		{
			CoverComp->ExitCover();
		}
		LocalMarine->Server_ExitCover();
	}
	// Reset the low-cover walk state for the corporate station leg.
	bCorporateLowTarget = true;
	LowCover = nullptr;
	LowStandStart = FVector::ZeroVector;
	LowStandPoint = FVector::ZeroVector;
	LowBridgeMinX = 0.0f;
	LowBridgeMaxX = 0.0f;
	LowBridgeMinY = 0.0f;
	LowBridgeMaxY = 0.0f;
	LowWalkStandDist = 0.0f;
	LowWalkTravel = 0.0f;
	LowWalkGap = 0.0f;
	bLowStandReached = false;
	bLowWalkReached = false;
	LowSettleFrames = 0;
	bLowSettleOk = true;
	FirstLowSettleIssue.Reset();
	bCoverPressed = false;
	bPhaseActed = false;
	EnterTime = -1.0f;
	PickNote.Reset();
	Phase = EPhase::CorpWaitMove;
	PhaseTime = 0.0f;
}

void ASRStationCoverNetObserver::FailCorporateLowChecks(const FString& Detail)
{
	Check(false, TEXT("client corporate low cover matches the host piece"), Detail);
	Check(false, TEXT("client player walks to the corporate low cover with the real W key"), Detail);
	Check(false, TEXT("Space enters the corporate low cover on the client"), Detail);
	Check(false, TEXT("client corporate low cover plays the low-ready crouch pose"), Detail);
	Finish();
}

void ASRStationCoverNetObserver::FinishCorporateLowEnter()
{
	USRCoverComponent* CoverComp = LocalMarine ? LocalMarine->GetCoverComponent() : nullptr;
	const bool bIn = CoverComp && LowCover && CoverComp->IsInCover() && CoverComp->GetCurrentCover() == LowCover;
	const int32 SlotIndex = CoverComp ? CoverComp->GetCurrentSlot().Index : INDEX_NONE;
	const bool bSlotOccupied = LowCover && SlotIndex != INDEX_NONE && LowCover->IsSlotOccupied(SlotIndex);
	const bool bCrouch = LocalMarine && LocalMarine->IsCrouchingForCover();

	// The corporate low cover must be one of the host's recorded corporate pieces, inside the
	// corporate station Bridge room (300 m from the map station).
	FString LowLine;
	bool bHostPiece = false;
	bool bInRoom = false;
	if (LowCover)
	{
		LowLine = SRStationCoverRecord::PieceLine(LowCover);
		const FVector Origin = LowCover->GetActorLocation();
		bInRoom = Origin.X >= LowBridgeMinX && Origin.X <= LowBridgeMaxX && Origin.Y >= LowBridgeMinY && Origin.Y <= LowBridgeMaxY;
		const FString HostSig = HostTest ? HostTest->GetCorporateCoverSignature() : FString();
		TArray<FString> HostLines;
		HostSig.ParseIntoArrayLines(HostLines, false);
		for (int32 Index = 1; Index < HostLines.Num(); ++Index)
		{
			if (HostLines[Index] == LowLine)
			{
				bHostPiece = true;
				break;
			}
		}
	}
	if (LowCover)
	{
		const FVector Origin = LowCover->GetActorLocation();
		Check(LowCover->GetCoverType() == ESRCoverType::Low && bInRoom && bHostPiece,
			TEXT("client corporate low cover matches the host piece"),
			FString::Printf(TEXT("cover=%s pos=(%.0f,%.0f,%.0f) yaw=%.0f type=%d height=%.0f halfWidth=%.0f depth=%.0f corpRoomRect=(%.0f..%.0f, %.0f..%.0f) hostPiece=%d pick=[%s]"),
				*LowCover->GetName(), Origin.X, Origin.Y, Origin.Z, LowCover->GetActorRotation().Yaw,
				static_cast<int32>(LowCover->GetCoverType()), LowCover->CoverHeight, LowCover->CoverHalfWidth, LowCover->CoverDepth,
				LowBridgeMinX, LowBridgeMaxX, LowBridgeMinY, LowBridgeMaxY, bHostPiece ? 1 : 0, *PickNote));
	}
	else
	{
		Check(false, TEXT("client corporate low cover matches the host piece"),
			FString::Printf(TEXT("no usable corporate low cover: %s"), *PickNote));
	}

	Check(bLowStandReached && bLowWalkReached && LowWalkTravel > 150.0f,
		TEXT("client player walks to the corporate low cover with the real W key"),
		FString::Printf(TEXT("walked=%.0f cm stand=%.0f cm (reached=%d) stopped %.0f cm from the cover face (reached=%d)"),
			LowWalkTravel, LowWalkStandDist, bLowStandReached ? 1 : 0, LowWalkGap, bLowWalkReached ? 1 : 0));

	Check(bIn && bCrouch && LowCover && LowCover->GetCoverType() == ESRCoverType::Low,
		TEXT("Space enters the corporate low cover on the client"),
		FString::Printf(TEXT("inCover=%d state=%d cover=%s type=%d height=%.0f slot=%d slotOccupied=%d crouching=%d loc=(%.0f,%.0f)"),
			CoverComp && CoverComp->IsInCover() ? 1 : 0,
			CoverComp ? static_cast<int32>(CoverComp->GetCoverState()) : -1,
			LowCover ? *LowCover->GetName() : TEXT("none"),
			LowCover ? static_cast<int32>(LowCover->GetCoverType()) : -1,
			LowCover ? LowCover->CoverHeight : 0.0f, SlotIndex, bSlotOccupied ? 1 : 0, bCrouch ? 1 : 0,
			LocalMarine ? LocalMarine->GetActorLocation().X : 0.0f, LocalMarine ? LocalMarine->GetActorLocation().Y : 0.0f));

	const ASRWeaponBase* Weapon = LocalMarine ? LocalMarine->GetEquippedWeapon() : nullptr;
	const USRWeaponAnimComponent* Anim = Weapon ? Weapon->GetWeaponAnim() : nullptr;
	Check(LowSettleFrames > 0 && bLowSettleOk && bIn,
		TEXT("client corporate low cover plays the low-ready crouch pose"),
		FString::Printf(TEXT("frames=%d inCover=%d crouching=%d bodyState=%s montage=%s playing=%d pose=%s okAll=%d%s"),
			LowSettleFrames, bIn ? 1 : 0, bCrouch ? 1 : 0,
			LocalMarine ? *LocalMarine->GetBodyAnimationStateName() : TEXT("none"),
			LocalMarine ? *LocalMarine->GetActiveBodyAnimationName() : TEXT("none"),
			LocalMarine && LocalMarine->IsBodyAnimationPlaying() ? 1 : 0,
			Anim ? *Anim->GetCurrentPoseName() : TEXT("none"),
			bLowSettleOk ? 1 : 0,
			FirstLowSettleIssue.IsEmpty() ? TEXT("") : *FString::Printf(TEXT("; first issue: %s"), *FirstLowSettleIssue)));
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
			HighSettleFrames = 0;
			bHighSettleOk = true;
			FirstHighSettleIssue.Reset();
			HighFaceErrorMax = 0.0f;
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
		const float SinceEnter = EnterTime >= 0.0f ? (TotalTime - EnterTime) : 0.0f;
		// Bridge tall-wall settle samples (from 0.20 s after entering): raised standing cover
		// hold, raised standing body (CoverStanding) and weapon pose (Cover_Standing_<Family>),
		// and the tall stand-back face gap, on every sampled frame.
		if (bIn && SinceEnter >= 0.20f)
		{
			const bool bCrouch = LocalMarine->IsCrouchingForCover();
			const bool bRaised = LocalMarine->IsRaisedCoverStanding();
			const bool bStance = bRaised && !bCrouch;
			const bool bBody = IsRaisedCoverBody();
			const ASRWeaponBase* Weapon = LocalMarine->GetEquippedWeapon();
			const USRWeaponAnimComponent* Anim = Weapon ? Weapon->GetWeaponAnim() : nullptr;
			const bool bPose = Anim && Anim->GetCurrentPose() == ESRWeaponHeldPose::CoverStanding;
			++HighSettleFrames;
			const bool bFrameOk = bStance && bBody && bPose;
			bHighSettleOk = bHighSettleOk && bFrameOk;
			if (!bFrameOk && FirstHighSettleIssue.IsEmpty())
			{
				FirstHighSettleIssue = FString::Printf(TEXT("t=%.2fs crouching=%d raised=%d body=%d bodyState=%s montage=%s pose=%s"),
					SinceEnter, bCrouch ? 1 : 0, bRaised ? 1 : 0, bBody ? 1 : 0,
					*LocalMarine->GetBodyAnimationStateName(), *LocalMarine->GetActiveBodyAnimationName(),
					Anim ? *Anim->GetCurrentPoseName() : TEXT("none"));
			}
			const FVector FaceCentre = BridgeCover->GetCoverOrigin() + BridgeCover->GetCoverNormal() * (BridgeCover->CoverDepth * 0.5f);
			const float FaceDistance = FVector::DotProduct(LocalMarine->GetActorLocation() - FaceCentre, BridgeCover->GetCoverNormal());
			const UCapsuleComponent* Capsule = LocalMarine->GetCapsuleComponent();
			const float Radius = Capsule ? Capsule->GetScaledCapsuleRadius() : 45.0f;
			const USRTunables& Tune = USRTunables::Get();
			const float Expected = Radius + Tune.CoverSnapOffset + Tune.TallCoverStandBack;
			const float Error = FMath::Abs(FaceDistance - Expected);
			HighFaceDistance = FaceDistance;
			HighExpectedDistance = Expected;
			HighFaceErrorMax = HighSettleFrames == 1 ? Error : FMath::Max(HighFaceErrorMax, Error);
		}
		const bool bReady = bIn && EnterTime >= 0.0f && (TotalTime - EnterTime) >= 0.6f;
		if (!bReady && PhaseTime < 3.0f)
		{
			break;
		}
		FinishEnter();
		break;
	}

	case EPhase::LeaveHighCover:
	{
		if (!LocalMarine || !BridgeCover)
		{
			PickNote = TEXT("no local Marine or Bridge high cover");
			FinishLowEnter();
			break;
		}
		USRCoverComponent* CoverComp = LocalMarine->GetCoverComponent();
		const bool bInHigh = CoverComp && CoverComp->IsInCover() && CoverComp->GetCurrentCover() == BridgeCover;
		// Bridge wall leave: once the local Marine has left the Bridge wall, its raised standing
		// hold must drop too.
		if (!bInHigh && HighSettleFrames > 0)
		{
			bHighLeftSeen = true;
			if (!LocalMarine->IsRaisedCoverStanding() && !LocalMarine->IsCrouchingForCover())
			{
				bHighStanceDropped = true;
			}
		}
		if (bInHigh && !bPhaseActed && PhaseTime >= 0.20f)
		{
			// The 150 cm wall is too high to vault, so Space leaves the cover.
			bPhaseActed = true;
			LogStep(TEXT("leave high cover"), FString::Printf(TEXT("keys=Space cover=%s"), *BridgeCover->GetName()));
			SetLocalKey(EKeys::SpaceBar, true);
			PendingReleaseKey = EKeys::SpaceBar;
			PendingReleaseTime = World->GetTimeSeconds() + 0.08f;
		}
		if (bInHigh && PhaseTime >= CoverHighExitWaitSeconds)
		{
			PickNote = TEXT("still in the Bridge high cover after Space");
			FinishLowEnter();
			break;
		}
		if (!bInHigh && PhaseTime >= 0.35f)
		{
			if (PickBridgeLowCover())
			{
				LowStandStart = LocalMarine->GetActorLocation();
				LogStep(TEXT("pick bridge low cover"), FString::Printf(TEXT("cover=%s pos=(%.0f,%.0f) stand=(%.0f,%.0f) from=(%.0f,%.0f) pick=[%s]"),
					*LowCover->GetName(), LowCover->GetActorLocation().X, LowCover->GetActorLocation().Y,
					LowStandPoint.X, LowStandPoint.Y, LowStandStart.X, LowStandStart.Y, *PickNote));
				Phase = EPhase::WalkToLowStand;
				PhaseTime = 0.0f;
				bPhaseActed = false;
			}
			else
			{
				FinishLowEnter();
			}
		}
		break;
	}

	case EPhase::WalkToLowStand:
	{
		if (!LowCover || !LocalMarine)
		{
			FinishLowEnter();
			break;
		}
		APlayerController* MarinePC = Cast<APlayerController>(LocalMarine->GetController());
		if (!MarinePC)
		{
			break;
		}
		if (!bPhaseActed)
		{
			bPhaseActed = true;
			const FVector ToStand = (LowStandPoint - LocalMarine->GetActorLocation()).GetSafeNormal2D();
			if (!ToStand.IsNearlyZero())
			{
				MarinePC->SetControlRotation(FRotator(0.0f, ToStand.Rotation().Yaw, 0.0f));
			}
			SetLocalKey(EKeys::W, true);
			LogStep(TEXT("walk to low cover"), FString::Printf(TEXT("start=(%.0f,%.0f) cover=%s stand=(%.0f,%.0f)"),
				LowStandStart.X, LowStandStart.Y, *LowCover->GetName(), LowStandPoint.X, LowStandPoint.Y));
		}
		const FVector Now = LocalMarine->GetActorLocation();
		const FVector ToStand = (LowStandPoint - Now).GetSafeNormal2D();
		if (!ToStand.IsNearlyZero())
		{
			MarinePC->SetControlRotation(FRotator(0.0f, ToStand.Rotation().Yaw, 0.0f));
		}
		LowWalkStandDist = FVector::Dist2D(Now, LowStandPoint);
		if (LowWalkStandDist <= CoverLowStandToleranceCm || PhaseTime >= CoverLowWalkSeconds)
		{
			SetLocalKey(EKeys::W, false);
			bLowStandReached = LowWalkStandDist <= CoverLowStandToleranceCm;
			LogStep(TEXT("low cover stand"), FString::Printf(TEXT("stand left=%.0f cm reached=%d"), LowWalkStandDist, bLowStandReached ? 1 : 0));
			Phase = EPhase::WalkToLowFace;
			PhaseTime = 0.0f;
			bPhaseActed = false;
		}
		break;
	}

	case EPhase::WalkToLowFace:
	{
		if (!LowCover || !LocalMarine)
		{
			FinishLowEnter();
			break;
		}
		APlayerController* MarinePC = Cast<APlayerController>(LocalMarine->GetController());
		if (!MarinePC)
		{
			break;
		}
		if (!bPhaseActed)
		{
			bPhaseActed = true;
			MarinePC->SetControlRotation(FRotator(0.0f, (-LowCover->GetCoverNormal()).Rotation().Yaw, 0.0f));
			SetLocalKey(EKeys::W, true);
		}
		const FVector FaceCentre = LowCover->GetCoverOrigin() + LowCover->GetCoverNormal() * LowCover->CoverDepth * 0.5f;
		const float FaceGap = FVector::DotProduct(LocalMarine->GetActorLocation() - FaceCentre, LowCover->GetCoverNormal());
		if (FaceGap <= CoverWalkStopGapCm || PhaseTime >= CoverLowFaceWalkSeconds)
		{
			SetLocalKey(EKeys::W, false);
			LowWalkGap = FaceGap;
			LowWalkTravel = FVector::Dist2D(LocalMarine->GetActorLocation(), LowStandStart);
			bLowWalkReached = FaceGap <= CoverWalkStopGapCm + 0.5f;
			LogStep(TEXT("low cover face"), FString::Printf(TEXT("walked=%.0f cm gap=%.0f cm reached=%d"),
				LowWalkTravel, LowWalkGap, bLowWalkReached ? 1 : 0));
			Phase = EPhase::PressLowCover;
			PhaseTime = 0.0f;
			bCoverPressed = false;
		}
		break;
	}

	case EPhase::PressLowCover:
	{
		if (!LowCover || !LocalMarine)
		{
			FinishLowEnter();
			break;
		}
		APlayerController* MarinePC = Cast<APlayerController>(LocalMarine->GetController());
		if (!bCoverPressed && PhaseTime >= 0.10f)
		{
			bCoverPressed = true;
			if (MarinePC)
			{
				MarinePC->SetControlRotation(FRotator(0.0f, (-LowCover->GetCoverNormal()).Rotation().Yaw, 0.0f));
			}
			LogStep(TEXT("press low cover"), FString::Printf(TEXT("keys=Space gap=%.0f cm"), LowWalkGap));
			SetLocalKey(EKeys::SpaceBar, true);
			PendingReleaseKey = EKeys::SpaceBar;
			PendingReleaseTime = World->GetTimeSeconds() + 0.08f;
		}
		if (PhaseTime >= 1.0f)
		{
			Phase = EPhase::EnterLowSettle;
			PhaseTime = 0.0f;
			EnterTime = -1.0f;
			LowSettleFrames = 0;
			bLowSettleOk = true;
			FirstLowSettleIssue.Reset();
		}
		break;
	}

	case EPhase::EnterLowSettle:
	{
		USRCoverComponent* CoverComp = LocalMarine ? LocalMarine->GetCoverComponent() : nullptr;
		const bool bIn = CoverComp && LowCover && CoverComp->IsInCover() && CoverComp->GetCurrentCover() == LowCover;
		const bool bCrouch = LocalMarine && LocalMarine->IsCrouchingForCover();
		const ASRWeaponBase* Weapon = LocalMarine ? LocalMarine->GetEquippedWeapon() : nullptr;
		const USRWeaponAnimComponent* Anim = Weapon ? Weapon->GetWeaponAnim() : nullptr;
		const bool bBody = IsLowReadyCoverBody();
		const bool bPose = Anim && Anim->GetCurrentPose() == ESRWeaponHeldPose::CoverCrouching;
		if (bIn && EnterTime < 0.0f)
		{
			EnterTime = TotalTime;
		}
		const float SinceEnter = EnterTime >= 0.0f ? (TotalTime - EnterTime) : 0.0f;
		if (bIn && SinceEnter >= 0.20f)
		{
			++LowSettleFrames;
			const bool bFrameOk = bIn && bCrouch && bBody && bPose;
			bLowSettleOk = bLowSettleOk && bFrameOk;
			if (!bFrameOk && FirstLowSettleIssue.IsEmpty())
			{
				FirstLowSettleIssue = FString::Printf(TEXT("t=%.2fs inCover=%d crouching=%d body=%d bodyState=%s montage=%s pose=%s"),
					SinceEnter, bIn ? 1 : 0, bCrouch ? 1 : 0, bBody ? 1 : 0,
					LocalMarine ? *LocalMarine->GetBodyAnimationStateName() : TEXT("none"),
					LocalMarine ? *LocalMarine->GetActiveBodyAnimationName() : TEXT("none"),
					Anim ? *Anim->GetCurrentPoseName() : TEXT("none"));
			}
		}
		const bool bReady = bIn && SinceEnter >= 1.0f;
		if (bReady || PhaseTime >= 3.5f)
		{
			FinishLowEnter();
		}
		break;
	}

	case EPhase::CorpWaitMove:
	{
		if (!CorporateGenerator || !HostTest || !LocalMarine)
		{
			PickNote = TEXT("no corporate station generator, host record or local Marine");
			FinishCorporateLowEnter();
			break;
		}
		USRCoverComponent* CoverComp = LocalMarine->GetCoverComponent();
		if (HostTest->GetClientMoveSeq() <= 0)
		{
			if (PhaseTime >= 10.0f)
			{
				PickNote = TEXT("the host did not send the corporate station move");
				FinishCorporateLowEnter();
			}
			break;
		}
		// The host moved its copy of this player to the corporate station after it left the
		// Bridge low cover and sent the same place: the client applies the move itself, the
		// same way as the bench check.
		CorpArrival = HostTest->GetClientMoveLocation();
		if (CoverComp && CoverComp->IsInCover())
		{
			CoverComp->ExitCover();
		}
		if (UCharacterMovementComponent* Move = LocalMarine->GetCharacterMovement())
		{
			Move->StopMovementImmediately();
		}
		const FVector Before = LocalMarine->GetActorLocation();
		LocalMarine->SetActorLocation(CorpArrival, false, nullptr, ETeleportType::TeleportPhysics);
		LowStandStart = CorpArrival;
		LogStep(TEXT("move to corporate station"), FString::Printf(TEXT("seq=%d from=(%.0f,%.0f) to=(%.0f,%.0f)"),
			HostTest->GetClientMoveSeq(), Before.X, Before.Y,
			LocalMarine->GetActorLocation().X, LocalMarine->GetActorLocation().Y));
		if (!PickLowCover(CorporateGenerator.Get(), CorpArrival, TEXT("corporate")))
		{
			FinishCorporateLowEnter();
			break;
		}
		LogStep(TEXT("pick corporate low cover"), FString::Printf(TEXT("cover=%s pos=(%.0f,%.0f) stand=(%.0f,%.0f) from=(%.0f,%.0f) pick=[%s]"),
			*LowCover->GetName(), LowCover->GetActorLocation().X, LowCover->GetActorLocation().Y,
			LowStandPoint.X, LowStandPoint.Y, CorpArrival.X, CorpArrival.Y, *PickNote));
		Phase = EPhase::CorpPlace;
		PhaseTime = 0.0f;
		bPhaseActed = false;
		break;
	}

	case EPhase::CorpPlace:
	{
		if (!LowCover || !LocalMarine)
		{
			FinishCorporateLowEnter();
			break;
		}
		APlayerController* MarinePC = Cast<APlayerController>(LocalMarine->GetController());
		if (!bPhaseActed && MarinePC)
		{
			bPhaseActed = true;
			const FVector ToStand = (LowStandPoint - LocalMarine->GetActorLocation()).GetSafeNormal2D();
			if (!ToStand.IsNearlyZero())
			{
				MarinePC->SetControlRotation(FRotator(0.0f, ToStand.Rotation().Yaw, 0.0f));
			}
		}
		// Let the move settle on the floor before the walk with the real W key starts.
		if (PhaseTime >= CoverCorpPlaceWaitSeconds)
		{
			bPhaseActed = false;
			Phase = EPhase::WalkToLowStand;
			PhaseTime = 0.0f;
		}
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
