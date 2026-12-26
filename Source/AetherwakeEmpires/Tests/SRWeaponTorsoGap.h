#pragma once

#include "CoreMinimal.h"
#include "AI/SREnemyCharacter.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/StaticMesh.h"
#include "Rendering/SkeletalMeshLODRenderData.h"
#include "Rendering/SkeletalMeshRenderData.h"
#include "Rendering/SkinWeightVertexBuffer.h"
#include "Weapons/SRWeaponBase.h"

// Weapon rear against the torso for the hold-override rigs (Boss, Miniboss). The weapon
// rear is the centre of the rear face of the rear-most visible weapon part (the mesh
// bounds of each part in the weapon's own space). The torso is the skinned mesh surface:
// every vertex weighted at least half to the trunk bones (pelvis, spine_01, spine_02,
// spine_03). The gap is the distance along the holder facing from the front-most torso
// vertex in a slab around the rear point (+-10 cm in height, +-20 cm to the side) to the
// weapon rear. A gap below zero means the weapon rear sits inside the torso. If the slab
// holds no torso vertex, the rear point sits outside the torso there; the gap is then the
// distance from the rear point to the nearest torso vertex.
namespace SRWeaponTorsoGap
{
	constexpr float SampleBandCm = 10.0f;
	constexpr float LateralBandCm = 20.0f;

	struct FWeaponTorsoGap
	{
		bool bValid = false;
		float GapCm = 0.0f;             // weapon rear ahead of the torso front surface, cm
		float RearAheadCm = 0.0f;       // weapon rear ahead of the actor axis, cm
		float TorsoFrontAheadCm = 0.0f; // torso front surface ahead of the actor axis, cm
		float RearHeightCm = 0.0f;      // weapon rear height above the actor origin, cm
		float RearSideCm = 0.0f;        // weapon rear to the right of the actor axis, cm
		int32 TorsoVerts = 0;           // torso surface vertices in the mesh
		int32 BandVerts = 0;            // torso surface vertices in the sample slab
		bool bNearestFallback = false;  // slab is empty; GapCm is the distance to the nearest torso vertex
		FString FrontBone;              // main torso bone of the front-most vertex in the slab
	};

	inline FString Text(const FWeaponTorsoGap& Gap)
	{
		if (!Gap.bValid)
		{
			return TEXT("torsoGap=invalid");
		}
		if (Gap.bNearestFallback)
		{
			return FString::Printf(
				TEXT("torsoGap=%.1f cm (nearest torso vertex; no torso in +-%.0f/+-%.0f cm slab) rearAhead=%.1f cm rearHeight=%.0f cm rearSide=%.1f cm torsoVerts=%d bandVerts=%d"),
				Gap.GapCm, SampleBandCm, LateralBandCm, Gap.RearAheadCm, Gap.RearHeightCm, Gap.RearSideCm, Gap.TorsoVerts, Gap.BandVerts);
		}
		return FString::Printf(
			TEXT("torsoGap=%.1f cm rearAhead=%.1f cm torsoFrontAhead=%.1f cm (%s) rearHeight=%.0f cm rearSide=%.1f cm torsoVerts=%d bandVerts=%d band=+-%.0f/+-%.0f cm"),
			Gap.GapCm, Gap.RearAheadCm, Gap.TorsoFrontAheadCm, Gap.FrontBone.IsEmpty() ? TEXT("none") : *Gap.FrontBone,
			Gap.RearHeightCm, Gap.RearSideCm, Gap.TorsoVerts, Gap.BandVerts, SampleBandCm, LateralBandCm);
	}

	inline FWeaponTorsoGap Measure(const ASREnemyCharacter* Enemy)
	{
		FWeaponTorsoGap M;
		USkeletalMeshComponent* Mesh = Enemy ? Enemy->GetEnemySkeletalMesh() : nullptr;
		const ASRWeaponBase* Weapon = Enemy ? Enemy->GetEnemyWeapon() : nullptr;
		const USkeletalMesh* Skinned = Mesh ? Mesh->GetSkeletalMeshAsset() : nullptr;
		if (!Enemy || !Mesh || !Weapon || !Skinned)
		{
			return M;
		}
		const FSkeletalMeshRenderData* RenderData = Skinned->GetResourceForRendering();
		const FSkeletalMeshLODRenderData* LOD = (RenderData && RenderData->LODRenderData.Num() > 0)
			? &RenderData->LODRenderData[0] : nullptr;
		const FSkinWeightVertexBuffer* Weights = LOD ? LOD->GetSkinWeightVertexBuffer() : nullptr;
		if (!LOD || !Weights)
		{
			return M;
		}
		const FName TorsoBoneNames[] = { FName(TEXT("pelvis")), FName(TEXT("spine_01")), FName(TEXT("spine_02")), FName(TEXT("spine_03")) };
		const FReferenceSkeleton& RefSkeleton = Skinned->GetRefSkeleton();
		TArray<int8> TorsoBoneSlot;
		TorsoBoneSlot.Init(INDEX_NONE, RefSkeleton.GetNum());
		int32 TorsoBoneCount = 0;
		for (int32 Slot = 0; Slot < UE_ARRAY_COUNT(TorsoBoneNames); ++Slot)
		{
			const int32 BoneIndex = RefSkeleton.FindBoneIndex(TorsoBoneNames[Slot]);
			if (RefSkeleton.IsValidIndex(BoneIndex))
			{
				TorsoBoneSlot[BoneIndex] = static_cast<int8>(Slot);
				++TorsoBoneCount;
			}
		}
		if (TorsoBoneCount == 0)
		{
			return M;
		}

		// Rear face centre of the rear-most visible weapon part, in weapon space.
		FBox RearPartBox(ForceInit);
		TArray<UStaticMeshComponent*> Parts;
		Weapon->GetComponents(Parts);
		const FTransform WeaponTransform = Weapon->GetActorTransform();
		for (const UStaticMeshComponent* Part : Parts)
		{
			const UStaticMesh* PartMesh = (Part && Part->IsVisible()) ? Part->GetStaticMesh() : nullptr;
			if (!PartMesh)
			{
				continue;
			}
			const FBoxSphereBounds PartBounds = PartMesh->GetBounds();
			const FTransform PartToWeapon = Part->GetComponentTransform().GetRelativeTransform(WeaponTransform);
			FBox PartBox(ForceInit);
			for (int32 Corner = 0; Corner < 8; ++Corner)
			{
				const FVector Signs((Corner & 1) ? 1.0 : -1.0, (Corner & 2) ? 1.0 : -1.0, (Corner & 4) ? 1.0 : -1.0);
				PartBox += PartToWeapon.TransformPosition(PartBounds.Origin + Signs * PartBounds.BoxExtent);
			}
			if (PartBox.IsValid && (!RearPartBox.IsValid || PartBox.Min.X < RearPartBox.Min.X))
			{
				RearPartBox = PartBox;
			}
		}
		if (!RearPartBox.IsValid)
		{
			return M;
		}
		const FVector RearLocal(RearPartBox.Min.X, (RearPartBox.Min.Y + RearPartBox.Max.Y) * 0.5f, (RearPartBox.Min.Z + RearPartBox.Max.Z) * 0.5f);
		const FVector RearWorld = WeaponTransform.TransformPosition(RearLocal);

		const FTransform ActorTransform = Enemy->GetActorTransform();
		const FVector Forward = ActorTransform.GetUnitAxis(EAxis::X);
		const FVector Right = ActorTransform.GetUnitAxis(EAxis::Y);
		const FVector Up = ActorTransform.GetUnitAxis(EAxis::Z);
		const FVector Origin = ActorTransform.GetLocation();
		const FVector RearOffset = RearWorld - Origin;
		M.RearAheadCm = static_cast<float>(FVector::DotProduct(RearOffset, Forward));
		M.RearHeightCm = static_cast<float>(FVector::DotProduct(RearOffset, Up));
		M.RearSideCm = static_cast<float>(FVector::DotProduct(RearOffset, Right));

		// Skinned vertex positions (component space, the same linear blend skinning the renderer
		// uses), then the torso surface in world space.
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
		float TorsoFront = -TNumericLimits<float>::Max();
		float NearestTorsoSq = TNumericLimits<float>::Max();
		for (const FSkelMeshRenderSection& Section : LOD->RenderSections)
		{
			const uint32 FirstVertex = static_cast<uint32>(Section.GetVertexBufferIndex());
			const uint32 LastVertex = FMath::Min<uint32>(FirstVertex + Section.NumVertices, static_cast<uint32>(Positions.Num()));
			for (uint32 VertexIndex = FirstVertex; VertexIndex < LastVertex; ++VertexIndex)
			{
				float TorsoWeight = 0.0f;
				int8 DominantSlot = INDEX_NONE;
				float DominantWeight = 0.0f;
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
					const int8 Slot = TorsoBoneSlot.IsValidIndex(RefBone) ? TorsoBoneSlot[RefBone] : INDEX_NONE;
					if (Slot != INDEX_NONE)
					{
						const float BoneWeight = static_cast<float>(Weight) / 65535.0f;
						TorsoWeight += BoneWeight;
						if (BoneWeight > DominantWeight)
						{
							DominantWeight = BoneWeight;
							DominantSlot = Slot;
						}
					}
				}
				if (TorsoWeight < 0.5f)
				{
					continue;
				}
				++M.TorsoVerts;
				const FVector Offset = MeshToWorld.TransformPosition(FVector(Positions[VertexIndex])) - Origin;
				const FVector Delta = Offset - RearOffset;
				NearestTorsoSq = FMath::Min(NearestTorsoSq, static_cast<float>(Delta.SizeSquared()));
				if (FMath::Abs(FVector::DotProduct(Offset, Up) - M.RearHeightCm) > SampleBandCm
					|| FMath::Abs(FVector::DotProduct(Offset, Right) - M.RearSideCm) > LateralBandCm)
				{
					continue;
				}
				++M.BandVerts;
				const float Ahead = static_cast<float>(FVector::DotProduct(Offset, Forward));
				if (Ahead > TorsoFront)
				{
					TorsoFront = Ahead;
					M.FrontBone = DominantSlot != INDEX_NONE ? TorsoBoneNames[DominantSlot].ToString() : TEXT("mixed");
				}
			}
		}
		if (M.TorsoVerts == 0)
		{
			return M;
		}
		if (TorsoFront <= -TNumericLimits<float>::Max() * 0.5f)
		{
			// The sample slab holds no torso vertices. The rear point sits more than the slab
			// half-widths away from the torso surface (for example, the MiniBoss cannon sits
			// to the side in Crouch_and_Step_Back), so the nearest torso vertex gives the
			// clearance instead of an invalid gap.
			const float NearestCm = FMath::Sqrt(FMath::Max(0.0f, NearestTorsoSq));
			if (NearestCm <= 0.0f)
			{
				return M;
			}
			M.GapCm = NearestCm;
			M.bNearestFallback = true;
			M.bValid = true;
			return M;
		}
		M.TorsoFrontAheadCm = TorsoFront;
		M.GapCm = M.RearAheadCm - M.TorsoFrontAheadCm;
		M.bValid = true;
		return M;
	}
}
