#pragma once

#include "CoreMinimal.h"
#include "AI/SREnemyCharacter.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/StaticMesh.h"
#include "GameFramework/Actor.h"
#include "Rendering/SkeletalMeshLODRenderData.h"
#include "Rendering/SkeletalMeshRenderData.h"
#include "Rendering/SkinWeightVertexBuffer.h"
#include "Weapons/SRWeaponBase.h"

// Boss/MiniBoss hand-to-stock contact. The hold override moves the weapon forward on
// GripBehindCenterFraction, so the torso gap can pass while the hands no longer touch the
// stock. Sample skinned vertices weighted at least half to each hand and its finger bones,
// then measure them against the visible weapon box in the holder's actor space. Each hand
// must come within MaxContactCm of the box. BehindStockCm is how far the front-most hand
// vertex sits behind the rear face (negative means the hand reaches ahead of the face).
namespace SRWeaponHandContact
{
	constexpr float MaxContactCm = 2.0f;

	struct FHandContact
	{
		int32 Verts = 0;
		float NearestCm = 0.0f;
		float BehindStockCm = 0.0f;
		bool bValid() const { return Verts > 0; }
	};

	struct FContact
	{
		FHandContact Right;
		FHandContact Left;
		float WeaponRearCm = 0.0f;
		float WeaponFrontCm = 0.0f;
		bool bValid() const { return Right.bValid() && Left.bValid(); }
	};

	inline bool bContact(const FContact& C)
	{
		return C.Right.bValid() && C.Right.NearestCm <= MaxContactCm
			&& C.Left.bValid() && C.Left.NearestCm <= MaxContactCm;
	}

	inline FContact Measure(const ASREnemyCharacter* Enemy)
	{
		FContact C;
		USkeletalMeshComponent* Mesh = Enemy ? Enemy->GetEnemySkeletalMesh() : nullptr;
		const ASRWeaponBase* Weapon = Enemy ? Enemy->GetEnemyWeapon() : nullptr;
		const USkeletalMesh* Skinned = Mesh ? Mesh->GetSkeletalMeshAsset() : nullptr;
		if (!Enemy || !Mesh || !Weapon || !Skinned)
		{
			return C;
		}
		const FSkeletalMeshRenderData* RenderData = Skinned->GetResourceForRendering();
		const FSkeletalMeshLODRenderData* LOD = (RenderData && RenderData->LODRenderData.Num() > 0)
			? &RenderData->LODRenderData[0] : nullptr;
		const FSkinWeightVertexBuffer* Weights = LOD ? LOD->GetSkinWeightVertexBuffer() : nullptr;
		if (!LOD || !Weights)
		{
			return C;
		}
		const FTransform ActorTransform = Enemy->GetActorTransform();
		FBox WeaponBox(ForceInit);
		TArray<UStaticMeshComponent*> Parts;
		Weapon->GetComponents(Parts);
		for (const UStaticMeshComponent* Part : Parts)
		{
			const UStaticMesh* PartMesh = (Part && Part->IsVisible()) ? Part->GetStaticMesh() : nullptr;
			if (!PartMesh)
			{
				continue;
			}
			const FBoxSphereBounds PartBounds = PartMesh->GetBounds();
			const FTransform PartToActor = Part->GetComponentTransform().GetRelativeTransform(ActorTransform);
			for (int32 Corner = 0; Corner < 8; ++Corner)
			{
				const FVector Signs((Corner & 1) ? 1.0 : -1.0, (Corner & 2) ? 1.0 : -1.0, (Corner & 4) ? 1.0 : -1.0);
				WeaponBox += PartToActor.TransformPosition(PartBounds.Origin + Signs * PartBounds.BoxExtent);
			}
		}
		if (!WeaponBox.IsValid)
		{
			return C;
		}
		C.WeaponRearCm = static_cast<float>(WeaponBox.Min.X);
		C.WeaponFrontCm = static_cast<float>(WeaponBox.Max.X);
		const FReferenceSkeleton& RefSkeleton = Skinned->GetRefSkeleton();
		TArray<int8> HandSides;
		HandSides.Init(INDEX_NONE, RefSkeleton.GetNum());
		for (int32 BoneIndex = 0; BoneIndex < RefSkeleton.GetNum(); ++BoneIndex)
		{
			const FString Name = RefSkeleton.GetBoneName(BoneIndex).ToString().ToLower();
			const bool bRight = Name.EndsWith(TEXT("_r"));
			const bool bLeft = Name.EndsWith(TEXT("_l"));
			if (!bRight && !bLeft)
			{
				continue;
			}
			const FString Stem = Name.Left(Name.Len() - 2);
			const bool bHand = Stem == TEXT("hand") || Stem.StartsWith(TEXT("thumb_")) || Stem.StartsWith(TEXT("index_"))
				|| Stem.StartsWith(TEXT("middle_")) || Stem.StartsWith(TEXT("ring_")) || Stem.StartsWith(TEXT("pinky"));
			if (bHand)
			{
				HandSides[BoneIndex] = bRight ? 0 : 1;
			}
		}
		TArray<FMatrix44f> RefToLocals;
		Mesh->CacheRefToLocalMatrices(RefToLocals);
		TArray<FVector3f> Positions;
		USkeletalMeshComponent::ComputeSkinnedPositions(Mesh, Positions, RefToLocals, *LOD, *Weights);
		if (Positions.Num() == 0)
		{
			return C;
		}
		const FTransform MeshToWorld = Mesh->GetComponentTransform();
		const int32 MaxInfluences = Weights->GetMaxBoneInfluences();
		float Front[2] = { -TNumericLimits<float>::Max(), -TNumericLimits<float>::Max() };
		float NearestSq[2] = { TNumericLimits<float>::Max(), TNumericLimits<float>::Max() };
		int32 VertCount[2] = {};
		for (const FSkelMeshRenderSection& Section : LOD->RenderSections)
		{
			const uint32 FirstVertex = static_cast<uint32>(Section.GetVertexBufferIndex());
			const uint32 LastVertex = FMath::Min<uint32>(FirstVertex + Section.NumVertices, static_cast<uint32>(Positions.Num()));
			for (uint32 VertexIndex = FirstVertex; VertexIndex < LastVertex; ++VertexIndex)
			{
				float SideWeight[2] = {};
				for (int32 Influence = 0; Influence < MaxInfluences; ++Influence)
				{
					const uint16 Weight = Weights->GetBoneWeight(VertexIndex, Influence);
					if (Weight == 0)
					{
						continue;
					}
					const uint32 LocalBone = Weights->GetBoneIndex(VertexIndex, Influence);
					if (!Section.BoneMap.IsValidIndex(LocalBone))
					{
						continue;
					}
					const int8 Side = HandSides[Section.BoneMap[LocalBone]];
					if (Side != INDEX_NONE)
					{
						SideWeight[Side] += static_cast<float>(Weight) / 65535.0f;
					}
				}
				const FVector Local = ActorTransform.InverseTransformPosition(
					MeshToWorld.TransformPosition(FVector(Positions[VertexIndex])));
				for (int32 Side = 0; Side < 2; ++Side)
				{
					if (SideWeight[Side] < 0.5f)
					{
						continue;
					}
					++VertCount[Side];
					Front[Side] = FMath::Max(Front[Side], static_cast<float>(Local.X));
					const FVector Closest(
						FMath::Clamp(Local.X, WeaponBox.Min.X, WeaponBox.Max.X),
						FMath::Clamp(Local.Y, WeaponBox.Min.Y, WeaponBox.Max.Y),
						FMath::Clamp(Local.Z, WeaponBox.Min.Z, WeaponBox.Max.Z));
					NearestSq[Side] = FMath::Min(NearestSq[Side], static_cast<float>(FVector::DistSquared(Local, Closest)));
				}
			}
		}
		auto Fill = [&](int32 Side, FHandContact& Hand)
		{
			Hand.Verts = VertCount[Side];
			if (Hand.Verts > 0)
			{
				Hand.NearestCm = FMath::Sqrt(FMath::Max(0.0f, NearestSq[Side]));
				Hand.BehindStockCm = C.WeaponRearCm - Front[Side];
			}
		};
		Fill(0, C.Right);
		Fill(1, C.Left);
		return C;
	}

	inline FString Text(const FContact& C)
	{
		auto HandText = [](const TCHAR* Label, const FHandContact& Hand)
		{
			return Hand.bValid()
				? FString::Printf(TEXT("%sNearest=%.1f cm %sBehindStock=%.1f cm verts=%d"),
					Label, Hand.NearestCm, Label, Hand.BehindStockCm, Hand.Verts)
				: FString::Printf(TEXT("%s=invalid"), Label);
		};
		return FString::Printf(TEXT("valid=%d weaponX=%.1f..%.1f cm %s %s"),
			C.bValid() ? 1 : 0, C.WeaponRearCm, C.WeaponFrontCm,
			*HandText(TEXT("right"), C.Right), *HandText(TEXT("left"), C.Left));
	}
}
