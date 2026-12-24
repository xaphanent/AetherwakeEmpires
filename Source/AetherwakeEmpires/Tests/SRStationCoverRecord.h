#pragma once

#include "CoreMinimal.h"
#include "Components/StaticMeshComponent.h"
#include "Cover/SRCoverActor.h"
#include "Cover/SRCoverTypes.h"
#include "EngineUtils.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"
#include "Station/SRStationGenerator.h"

/**
 * Shared text record of one station cover piece, used by the co-op station cover check.
 *
 * The host and the client build the same line from their own copy of a cover actor. The lines
 * match only when the client sees the piece at the host place, facing, size and mesh scale, with
 * the same station cover tint material and tags.
 *
 * Line format (fields split by '|', values split by ',' or '+'):
 *   pos=x,y,z|yaw=d|type=d|size=h,hw,depth|mesh=sx,sy,sz@z|mat=<base>;mid=<0|1>;primary=...|tags=a+b+c
 */
namespace SRStationCoverRecord
{
	inline FString TagsText(const UStaticMeshComponent* Mesh)
	{
		TArray<FString> Tags;
		if (Mesh)
		{
			for (const FName& Tag : Mesh->ComponentTags)
			{
				Tags.Add(Tag.ToString());
			}
		}
		Tags.Sort();
		return FString::Join(Tags, TEXT("+"));
	}

	inline FString MaterialToken(const ASRCoverActor* Cover)
	{
		const UStaticMeshComponent* Mesh = Cover ? Cover->CoverMesh.Get() : nullptr;
		UMaterialInterface* Mat = Mesh ? Mesh->GetMaterial(0) : nullptr;
		if (!Mat)
		{
			return TEXT("mat=none");
		}
		UMaterialInstanceDynamic* Mid = Cast<UMaterialInstanceDynamic>(Mat);
		UMaterial* Base = Mat->GetBaseMaterial();
		FString Token = FString::Printf(TEXT("mat=%s;mid=%d"), Base ? *Base->GetName() : *Mat->GetName(), Mid ? 1 : 0);
		if (Mid)
		{
			FLinearColor Primary = FLinearColor::Black;
			FLinearColor Color = FLinearColor::Black;
			float RustStrength = 0.0f;
			float RustEmissive = 0.0f;
			const bool bPrimary = Mid->GetVectorParameterValue(FMaterialParameterInfo(TEXT("PrimaryColor")), Primary);
			const bool bColor = Mid->GetVectorParameterValue(FMaterialParameterInfo(TEXT("Color")), Color);
			const bool bRust = Mid->GetScalarParameterValue(FHashedMaterialParameterInfo(FName(TEXT("RustStrength"))), RustStrength);
			const bool bEmissive = Mid->GetScalarParameterValue(FHashedMaterialParameterInfo(FName(TEXT("RustEmissive"))), RustEmissive);
			Token += bPrimary ? FString::Printf(TEXT(";primary=%.2f,%.2f,%.2f"), Primary.R, Primary.G, Primary.B) : FString(TEXT(";primary=-"));
			Token += bColor ? FString::Printf(TEXT(";color=%.2f,%.2f,%.2f"), Color.R, Color.G, Color.B) : FString(TEXT(";color=-"));
			Token += (bRust && bEmissive) ? FString::Printf(TEXT(";rust=%.2f,%.2f"), RustStrength, RustEmissive) : FString(TEXT(";rust=-"));
		}
		return Token;
	}

	inline FString PieceLine(const ASRCoverActor* Cover)
	{
		if (!Cover)
		{
			return TEXT("piece=none");
		}
		const FVector Loc = Cover->GetActorLocation();
		const FRotator Rot = Cover->GetActorRotation();
		const UStaticMeshComponent* Mesh = Cover->CoverMesh.Get();
		const FVector Scale = Mesh ? Mesh->GetRelativeScale3D() : FVector::ZeroVector;
		const float MeshZ = Mesh ? Mesh->GetRelativeLocation().Z : 0.0f;
		return FString::Printf(
			TEXT("pos=%.0f,%.0f,%.0f|yaw=%.0f|type=%d|size=%.1f,%.1f,%.1f|mesh=%.3f,%.3f,%.3f@%.1f|%s|tags=%s"),
			Loc.X, Loc.Y, Loc.Z, FRotator::NormalizeAxis(Rot.Yaw), static_cast<int32>(Cover->GetCoverType()),
			Cover->CoverHeight, Cover->CoverHalfWidth, Cover->CoverDepth,
			Scale.X, Scale.Y, Scale.Z, MeshZ, *MaterialToken(Cover), *TagsText(Mesh));
	}

	inline TMap<FString, FString> SplitFields(const FString& Line)
	{
		TMap<FString, FString> Fields;
		TArray<FString> Tokens;
		Line.ParseIntoArray(Tokens, TEXT("|"), false);
		for (const FString& Token : Tokens)
		{
			int32 Eq = INDEX_NONE;
			if (Token.FindChar(TEXT('='), Eq))
			{
				Fields.Add(Token.Left(Eq), Token.Mid(Eq + 1));
			}
		}
		return Fields;
	}

	inline bool ReadTriple(const FString& Value, FVector& Out)
	{
		TArray<FString> Parts;
		Value.ParseIntoArray(Parts, TEXT(","), false);
		if (Parts.Num() != 3)
		{
			return false;
		}
		Out = FVector(FCString::Atof(*Parts[0]), FCString::Atof(*Parts[1]), FCString::Atof(*Parts[2]));
		return true;
	}

	inline int32 ReadHeaderInt(const FString& Signature, const TCHAR* Key)
	{
		TArray<FString> Lines;
		Signature.ParseIntoArrayLines(Lines, false);
		if (Lines.Num() == 0)
		{
			return -1;
		}
		const TMap<FString, FString> Fields = SplitFields(Lines[0]);
		const FString* Value = Fields.Find(Key);
		return Value ? FCString::Atoi(**Value) : -1;
	}

	/** True only for the station cover look: the role tint material with its cover parameters and tags. */
	inline bool MatchesStationCoverTint(const ASRCoverActor* Cover, FString& OutDetail)
	{
		const UStaticMeshComponent* Mesh = Cover ? Cover->CoverMesh.Get() : nullptr;
		UMaterialInterface* Mat = Mesh ? Mesh->GetMaterial(0) : nullptr;
		if (!Mesh || !Mat)
		{
			OutDetail = TEXT("no mesh material");
			return false;
		}
		UMaterialInstanceDynamic* Mid = Cast<UMaterialInstanceDynamic>(Mat);
		UMaterial* Base = Mat->GetBaseMaterial();
		const FString BaseName = Base ? Base->GetName() : Mat->GetName();
		const bool bStationTag = Mesh->ComponentTags.Contains(FName(TEXT("StationCover")));
		const bool bRustyTags = bStationTag && Mesh->ComponentTags.Contains(FName(TEXT("RustySurface")))
			&& Mesh->ComponentTags.Contains(FName(TEXT("RustyCover")));
		const bool bCorporateTags = bStationTag && Mesh->ComponentTags.Contains(FName(TEXT("CorporateSurface")))
			&& Mesh->ComponentTags.Contains(FName(TEXT("CorporateCover")));
		if (Mid && BaseName == TEXT("M_SR_Surface") && bRustyTags)
		{
			FLinearColor Primary = FLinearColor::Black;
			float RustStrength = 0.0f;
			float RustEmissive = 0.0f;
			Mid->GetVectorParameterValue(FMaterialParameterInfo(TEXT("PrimaryColor")), Primary);
			Mid->GetScalarParameterValue(FHashedMaterialParameterInfo(FName(TEXT("RustStrength"))), RustStrength);
			Mid->GetScalarParameterValue(FHashedMaterialParameterInfo(FName(TEXT("RustEmissive"))), RustEmissive);
			const FLinearColor Expected(0.32f, 0.13f, 0.05f);
			const bool bOk = Primary.Equals(Expected, 0.02f) && FMath::IsNearlyEqual(RustStrength, 0.95f, 0.02f)
				&& FMath::IsNearlyEqual(RustEmissive, 0.74f, 0.02f);
			OutDetail = FString::Printf(TEXT("mat=%s(mid=1) primary=(%.2f,%.2f,%.2f) rust=(%.2f,%.2f) tags=%s"),
				*BaseName, Primary.R, Primary.G, Primary.B, RustStrength, RustEmissive, *TagsText(Mesh));
			return bOk;
		}
		if (Mid && BaseName == TEXT("BasicShapeMaterial") && bCorporateTags)
		{
			FLinearColor Color = FLinearColor::Black;
			Mid->GetVectorParameterValue(FMaterialParameterInfo(TEXT("Color")), Color);
			const FLinearColor Expected(0.38f, 0.46f, 0.54f);
			const bool bOk = Color.Equals(Expected, 0.02f);
			OutDetail = FString::Printf(TEXT("mat=%s(mid=1) color=(%.2f,%.2f,%.2f) tags=%s"),
				*BaseName, Color.R, Color.G, Color.B, *TagsText(Mesh));
			return bOk;
		}
		OutDetail = FString::Printf(TEXT("mat=%s(mid=%d) tags=%s"), *BaseName, Mid ? 1 : 0, *TagsText(Mesh));
		return false;
	}

	/** All cover actors that the station generator spawned, sorted by place, facing and line. */
	inline void Collect(const UWorld* World, const ASRStationGenerator* Generator, TArray<ASRCoverActor*>& Out)
	{
		Out.Reset();
		if (!World || !Generator)
		{
			return;
		}
		for (TActorIterator<ASRCoverActor> It(World); It; ++It)
		{
			ASRCoverActor* Cover = *It;
			if (Cover && Cover->GetOwner() == Generator)
			{
				Out.Add(Cover);
			}
		}
		auto Key = [](const ASRCoverActor* Cover, int32& X, int32& Y, int32& Z, int32& Yaw)
		{
			const FVector Loc = Cover->GetActorLocation();
			X = FMath::RoundToInt(Loc.X);
			Y = FMath::RoundToInt(Loc.Y);
			Z = FMath::RoundToInt(Loc.Z);
			Yaw = FMath::RoundToInt(FRotator::NormalizeAxis(Cover->GetActorRotation().Yaw));
		};
		Out.Sort([&Key](const ASRCoverActor& A, const ASRCoverActor& B)
		{
			int32 AX, AY, AZ, AYaw, BX, BY, BZ, BYaw;
			Key(&A, AX, AY, AZ, AYaw);
			Key(&B, BX, BY, BZ, BYaw);
			if (AX != BX) { return AX < BX; }
			if (AY != BY) { return AY < BY; }
			if (AZ != BZ) { return AZ < BZ; }
			if (AYaw != BYaw) { return AYaw < BYaw; }
			return PieceLine(&A) < PieceLine(&B);
		});
	}

	/** The station's high-cover wall in the Bridge: the High cover piece nearest the PlayerStart. */
	inline ASRCoverActor* FindBridgeHighCover(const UWorld* World, const ASRStationGenerator* Generator, const FVector& StartLocation)
	{
		TArray<ASRCoverActor*> Covers;
		Collect(World, Generator, Covers);
		ASRCoverActor* Best = nullptr;
		float BestDistSq = TNumericLimits<float>::Max();
		for (ASRCoverActor* Cover : Covers)
		{
			if (!Cover || Cover->GetCoverType() != ESRCoverType::High)
			{
				continue;
			}
			const float DistSq = FVector::DistSquared2D(Cover->GetActorLocation(), StartLocation);
			if (DistSq < BestDistSq)
			{
				BestDistSq = DistSq;
				Best = Cover;
			}
		}
		return Best;
	}

	/**
	 * Full signature: header line "count=N|bridge=INDEX" (INDEX into the sorted piece lines, or -1)
	 * followed by one line per cover piece.
	 */
	inline FString BuildSignature(const UWorld* World, const ASRStationGenerator* Generator, const ASRCoverActor* BridgeCover, TArray<FString>* OutLines = nullptr)
	{
		TArray<ASRCoverActor*> Covers;
		Collect(World, Generator, Covers);
		TArray<FString> Lines;
		int32 BridgeIndex = INDEX_NONE;
		for (int32 Index = 0; Index < Covers.Num(); ++Index)
		{
			if (Covers[Index] == BridgeCover)
			{
				BridgeIndex = Index;
			}
			Lines.Add(PieceLine(Covers[Index]));
		}
		const FString Header = FString::Printf(TEXT("count=%d|bridge=%d"), Lines.Num(), BridgeIndex);
		if (OutLines)
		{
			*OutLines = Lines;
		}
		TArray<FString> All;
		All.Add(Header);
		All.Append(Lines);
		return FString::Join(All, TEXT("\n"));
	}
}
