#pragma once

#include "CoreMinimal.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/StaticMesh.h"
#include "GameFramework/Actor.h"
#include "Rendering/SkeletalMeshLODRenderData.h"
#include "Rendering/SkeletalMeshRenderData.h"
#include "Rendering/SkinWeightVertexBuffer.h"
#include "Weapons/SRWeaponBase.h"

// Pistol idle armor clearance: the right hand and the visible pistol must sit ahead of the
// chest armor, not sink into it. The hold capture checks all armor tiers. Sample the skinned
// chest armor vertices weighted at least half to spine_02/spine_03 and the right-hand
// vertices weighted at least half to hand_r or its finger bones. The chest front is the
// front-most armor vertex in a +-10 cm slab around the
// hand/pistol footprint; the hand rear and pistol rear are the rear-most points in that
// same footprint. A gap below zero means the hand or pistol sits inside the chest armor.
namespace SRHeavyPistolGap
{
	constexpr float BandCm = 10.0f;
	constexpr float MinClearanceCm = 3.0f;

	inline bool bTriangleHitsBox(const FVector& A, const FVector& B, const FVector& C, const FBox& Box)
	{
		if (FMath::Max3(A.X, B.X, C.X) < Box.Min.X || FMath::Min3(A.X, B.X, C.X) > Box.Max.X
			|| FMath::Max3(A.Y, B.Y, C.Y) < Box.Min.Y || FMath::Min3(A.Y, B.Y, C.Y) > Box.Max.Y
			|| FMath::Max3(A.Z, B.Z, C.Z) < Box.Min.Z || FMath::Min3(A.Z, B.Z, C.Z) > Box.Max.Z)
		{
			return false;
		}
		const FVector Center = (Box.Min + Box.Max) * 0.5;
		const FVector Extent = (Box.Max - Box.Min) * 0.5;
		const FVector P[3] = { A - Center, B - Center, C - Center };
		const auto bSeparated = [&](const FVector& Axis)
		{
			const float D0 = Axis.Dot(P[0]);
			const float D1 = Axis.Dot(P[1]);
			const float D2 = Axis.Dot(P[2]);
			const float R = Extent.X * FMath::Abs(Axis.X) + Extent.Y * FMath::Abs(Axis.Y) + Extent.Z * FMath::Abs(Axis.Z);
			return FMath::Min3(D0, D1, D2) > R || FMath::Max3(D0, D1, D2) < -R;
		};
		const FVector E0 = B - A;
		const FVector E1 = C - B;
		const FVector E2 = A - C;
		if (bSeparated(FVector(1.0, 0.0, 0.0)) || bSeparated(FVector(0.0, 1.0, 0.0))
			|| bSeparated(FVector(0.0, 0.0, 1.0)) || bSeparated(E0.Cross(E1)))
		{
			return false;
		}
		for (int32 EdgeIndex = 0; EdgeIndex < 3; ++EdgeIndex)
		{
			const FVector& Edge = EdgeIndex == 0 ? E0 : (EdgeIndex == 1 ? E1 : E2);
			if (bSeparated(Edge.Cross(FVector(1.0, 0.0, 0.0)))
				|| bSeparated(Edge.Cross(FVector(0.0, 1.0, 0.0)))
				|| bSeparated(Edge.Cross(FVector(0.0, 0.0, 1.0))))
			{
				return false;
			}
		}
		return true;
	}

	struct FClearance
	{
		bool bValid = false;
		int32 ChestVerts = 0;
		int32 ChestBandVerts = 0;
		int32 HandVerts = 0;
		int32 ShoulderVerts = 0;
		int32 ChestBoxOverlapVerts = 0;
		int32 ShoulderBoxOverlapVerts = 0;
		int32 ChestBoxOverlapTris = 0;
		int32 ShoulderBoxOverlapTris = 0;
		int32 ChestHandBoxOverlapVerts = 0;
		int32 ShoulderHandBoxOverlapVerts = 0;
		float ChestFrontCm = 0.0f;
		float HandRearCm = 0.0f;
		float HandGapCm = 0.0f;
		float PistolRearCm = 0.0f;
		float PistolGapCm = 0.0f;
		float SideCm = 0.0f;
		float HeightCm = 0.0f;
		FString ChestBone;
	};

	inline FClearance Measure(const ASRWeaponBase* Weapon,
		USkeletalMeshComponent* Mesh, const AActor* Holder)
	{
		FClearance M;
		const USkeletalMesh* Skinned = Mesh ? Mesh->GetSkeletalMeshAsset() : nullptr;
		if (!Weapon || !Mesh || !Holder || !Skinned)
		{
			return M;
		}
		const FSkeletalMeshRenderData* RenderData = Skinned->GetResourceForRendering();
		const FSkeletalMeshLODRenderData* LOD = (RenderData && RenderData->LODRenderData.Num() > 0)
			? &RenderData->LODRenderData[0] : nullptr;
		const FSkinWeightVertexBuffer* Weights = LOD ? LOD->GetSkinWeightVertexBuffer() : nullptr;
		const FReferenceSkeleton& RefSkeleton = Skinned->GetRefSkeleton();
		const int32 Spine2 = RefSkeleton.FindBoneIndex(FName(TEXT("spine_02")));
		const int32 Spine3 = RefSkeleton.FindBoneIndex(FName(TEXT("spine_03")));
		const int32 HandR = RefSkeleton.FindBoneIndex(FName(TEXT("hand_r")));
		const int32 ClavL = RefSkeleton.FindBoneIndex(FName(TEXT("clavicle_l")));
		const int32 ClavR = RefSkeleton.FindBoneIndex(FName(TEXT("clavicle_r")));
		const int32 UpperL = RefSkeleton.FindBoneIndex(FName(TEXT("upperarm_l")));
		const int32 UpperR = RefSkeleton.FindBoneIndex(FName(TEXT("upperarm_r")));
		if (!LOD || !Weights || HandR == INDEX_NONE || (Spine2 == INDEX_NONE && Spine3 == INDEX_NONE))
		{
			return M;
		}
		const FTransform ActorTransform = Holder->GetActorTransform();
		FBox PistolBox(ForceInit);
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
				PistolBox += PartToActor.TransformPosition(PartBounds.Origin + Signs * PartBounds.BoxExtent);
			}
		}
		if (!PistolBox.IsValid)
		{
			return M;
		}
		TArray<FMatrix44f> RefToLocals;
		Mesh->CacheRefToLocalMatrices(RefToLocals);
		TArray<FVector3f> Positions;
		USkeletalMeshComponent::ComputeSkinnedPositions(Mesh, Positions, RefToLocals, *LOD, *Weights);
		if (Positions.Num() == 0)
		{
			return M;
		}
		const FTransform MeshToWorld = Mesh->GetComponentTransform();
		const int32 MaxInfluences = Weights->GetMaxBoneInfluences();
		TArray<uint32> Indices;
		if (LOD->MultiSizeIndexContainer.IsIndexBufferValid())
		{
			LOD->MultiSizeIndexContainer.GetIndexBuffer(Indices);
		}
		TArray<uint8> VertexFlags;
		VertexFlags.SetNumZeroed(Positions.Num());
		TArray<FVector> ChestVerts;
		TArray<FVector> HandVerts;
		TArray<FVector> ShoulderVertices;
		TArray<FString> ChestBones;
		const auto LocalPoint = [&](uint32 VertexIndex)
		{
			return ActorTransform.InverseTransformPosition(
				MeshToWorld.TransformPosition(FVector(Positions[VertexIndex])));
		};
		const auto bInsidePistolBox = [&PistolBox](const FVector& Point)
		{
			return Point.X >= PistolBox.Min.X && Point.X <= PistolBox.Max.X
				&& Point.Y >= PistolBox.Min.Y && Point.Y <= PistolBox.Max.Y
				&& Point.Z >= PistolBox.Min.Z && Point.Z <= PistolBox.Max.Z;
		};
		for (const FSkelMeshRenderSection& Section : LOD->RenderSections)
		{
			const uint32 FirstVertex = static_cast<uint32>(Section.GetVertexBufferIndex());
			const uint32 LastVertex = FMath::Min<uint32>(FirstVertex + Section.NumVertices, static_cast<uint32>(Positions.Num()));
			for (uint32 VertexIndex = FirstVertex; VertexIndex < LastVertex; ++VertexIndex)
			{
				float ChestWeight = 0.0f;
				float HandWeight = 0.0f;
				float ShoulderWeight = 0.0f;
				float DominantChestWeight = 0.0f;
				FString DominantChestBone;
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
					const int32 RefBone = Section.BoneMap[LocalBone];
					const float BoneWeight = static_cast<float>(Weight) / 65535.0f;
					if (RefBone == Spine2 || RefBone == Spine3)
					{
						ChestWeight += BoneWeight;
						if (BoneWeight > DominantChestWeight)
						{
							DominantChestWeight = BoneWeight;
							DominantChestBone = RefBone == Spine3 ? TEXT("spine_03") : TEXT("spine_02");
						}
					}
					for (int32 Bone = RefBone; Bone != INDEX_NONE; Bone = RefSkeleton.GetParentIndex(Bone))
					{
						if (Bone == HandR)
						{
							HandWeight += BoneWeight;
							break;
						}
					}
					if (RefBone == ClavL || RefBone == ClavR || RefBone == UpperL || RefBone == UpperR)
					{
						ShoulderWeight += BoneWeight;
					}
				}
				if (ChestWeight < 0.5f && HandWeight < 0.5f && ShoulderWeight < 0.5f)
				{
					continue;
				}
				const FVector Local = LocalPoint(VertexIndex);
				if (ChestWeight >= 0.5f)
				{
					VertexFlags[VertexIndex] |= 1;
					ChestVerts.Add(Local);
					ChestBones.Add(DominantChestBone);
					if (bInsidePistolBox(Local))
					{
						++M.ChestBoxOverlapVerts;
					}
				}
				if (ShoulderWeight >= 0.5f)
				{
					VertexFlags[VertexIndex] |= 2;
					++M.ShoulderVerts;
					ShoulderVertices.Add(Local);
					if (bInsidePistolBox(Local))
					{
						++M.ShoulderBoxOverlapVerts;
					}
				}
				if (HandWeight >= 0.5f)
				{
					HandVerts.Add(Local);
				}
			}
		}
		for (const FSkelMeshRenderSection& Section : LOD->RenderSections)
		{
			if (Section.bDisabled || Section.NumTriangles == 0)
			{
				continue;
			}
			const uint32 FirstIndex = Section.BaseIndex;
			const uint32 LastIndex = FMath::Min<uint32>(FirstIndex + Section.NumTriangles * 3, static_cast<uint32>(Indices.Num()));
			for (uint32 Index = FirstIndex; Index + 2 < LastIndex; Index += 3)
			{
				const uint32 I0 = Indices[Index];
				const uint32 I1 = Indices[Index + 1];
				const uint32 I2 = Indices[Index + 2];
				if (I0 >= static_cast<uint32>(Positions.Num()) || I1 >= static_cast<uint32>(Positions.Num())
					|| I2 >= static_cast<uint32>(Positions.Num()))
				{
					continue;
				}
				const bool bChestTri = (VertexFlags[I0] & 1) || (VertexFlags[I1] & 1) || (VertexFlags[I2] & 1);
				const bool bShoulderTri = (VertexFlags[I0] & 2) || (VertexFlags[I1] & 2) || (VertexFlags[I2] & 2);
				if (!bChestTri && !bShoulderTri)
				{
					continue;
				}
				if (bTriangleHitsBox(LocalPoint(I0), LocalPoint(I1), LocalPoint(I2), PistolBox))
				{
					if (bChestTri)
					{
						++M.ChestBoxOverlapTris;
					}
					if (bShoulderTri)
					{
						++M.ShoulderBoxOverlapTris;
					}
				}
			}
		}
		if (ChestVerts.Num() == 0 || HandVerts.Num() == 0)
		{
			return M;
		}
		FBox HandBox(ForceInit);
		for (const FVector& Vertex : HandVerts)
		{
			HandBox += Vertex;
		}
		const auto bInsideHandBox = [&HandBox](const FVector& Point)
		{
			return Point.X >= HandBox.Min.X && Point.X <= HandBox.Max.X
				&& Point.Y >= HandBox.Min.Y && Point.Y <= HandBox.Max.Y
				&& Point.Z >= HandBox.Min.Z && Point.Z <= HandBox.Max.Z;
		};
		for (const FVector& Vertex : ChestVerts)
		{
			if (bInsideHandBox(Vertex))
			{
				++M.ChestHandBoxOverlapVerts;
			}
		}
		for (const FVector& Vertex : ShoulderVertices)
		{
			if (bInsideHandBox(Vertex))
			{
				++M.ShoulderHandBoxOverlapVerts;
			}
		}
		const FVector Center = ((HandBox.Min + HandBox.Max) * 0.5 + (PistolBox.Min + PistolBox.Max) * 0.5) * 0.5;
		M.SideCm = static_cast<float>(Center.Y);
		M.HeightCm = static_cast<float>(Center.Z);
		M.HandVerts = HandVerts.Num();
		M.ChestVerts = ChestVerts.Num();
		M.HandRearCm = static_cast<float>(HandBox.Min.X);
		M.PistolRearCm = static_cast<float>(PistolBox.Min.X);
		bool bChestFrontSet = false;
		for (int32 Index = 0; Index < ChestVerts.Num(); ++Index)
		{
			const FVector& Vertex = ChestVerts[Index];
			if (FMath::Abs(Vertex.Y - Center.Y) > BandCm
				|| FMath::Abs(Vertex.Z - Center.Z) > BandCm)
			{
				continue;
			}
			++M.ChestBandVerts;
			if (!bChestFrontSet || Vertex.X > M.ChestFrontCm)
			{
				bChestFrontSet = true;
				M.ChestFrontCm = static_cast<float>(Vertex.X);
				M.ChestBone = ChestBones[Index];
			}
		}
		if (!bChestFrontSet)
		{
			return M;
		}
		M.HandGapCm = M.HandRearCm - M.ChestFrontCm;
		M.PistolGapCm = M.PistolRearCm - M.ChestFrontCm;
		M.bValid = true;
		return M;
	}

	inline FString ClearanceDetail(const FClearance& M)
	{
		return FString::Printf(
			TEXT("valid=%d chestFront=%.1f cm (%s) handRear=%.1f cm handGap=%.1f cm pistolRear=%.1f cm pistolGap=%.1f cm slab=(side %.1f, height %.1f) band=+-%.0f cm chestVerts=%d bandVerts=%d handVerts=%d"),
			M.bValid ? 1 : 0, M.ChestFrontCm, M.ChestBone.IsEmpty() ? TEXT("none") : *M.ChestBone,
			M.HandRearCm, M.HandGapCm, M.PistolRearCm, M.PistolGapCm, M.SideCm, M.HeightCm,
			BandCm, M.ChestVerts, M.ChestBandVerts, M.HandVerts);
	}

	inline FString BoxOverlapDetail(const FClearance& M)
	{
		return FString::Printf(
			TEXT("valid=%d chestBoxVerts=%d shoulderBoxVerts=%d chestBoxTris=%d shoulderBoxTris=%d chestVerts=%d shoulderVerts=%d pistolRear=%.1f cm chestFront=%.1f cm"),
			M.bValid ? 1 : 0, M.ChestBoxOverlapVerts, M.ShoulderBoxOverlapVerts,
			M.ChestBoxOverlapTris, M.ShoulderBoxOverlapTris,
			M.ChestVerts, M.ShoulderVerts, M.PistolRearCm, M.ChestFrontCm);
	}

	inline FString HandBoxOverlapDetail(const FClearance& M)
	{
		return FString::Printf(
			TEXT("valid=%d handChestOverlap=%d handShoulderOverlap=%d pistolChestOverlap=%d pistolShoulderOverlap=%d pistolChestTris=%d pistolShoulderTris=%d handVerts=%d chestVerts=%d shoulderVerts=%d"),
			M.bValid ? 1 : 0, M.ChestHandBoxOverlapVerts, M.ShoulderHandBoxOverlapVerts,
			M.ChestBoxOverlapVerts, M.ShoulderBoxOverlapVerts, M.ChestBoxOverlapTris, M.ShoulderBoxOverlapTris,
			M.HandVerts, M.ChestVerts, M.ShoulderVerts);
	}
}
