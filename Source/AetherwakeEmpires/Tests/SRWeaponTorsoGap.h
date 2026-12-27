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

// Weapon rear against the torso and shoulder/arm armor for the hold-override rigs (Boss,
// Miniboss). The weapon rear is the centre of the rear face of the rear-most visible weapon
// part (the mesh bounds of each part in the weapon's own space). Each surface is sampled
// from the skinned mesh: torso vertices weighted at least half to the trunk bones (pelvis,
// spine_01, spine_02, spine_03), and shoulder/arm vertices weighted at least half to the
// shoulder and upper-arm bones (clavicle, upperarm). Forearm and hand armor are excluded
// because the support arm naturally sits ahead of the weapon rear. The gap is the distance
// along the holder facing from the front-most surface vertex in a slab around the rear
// point (+-10 cm in height, +-20 cm to the side for the torso, +-10 cm to the side for the
// shoulder/arm armor). A gap of zero or below means the rear face touches or sits behind
// that surface. If the slab holds no surface vertex, the rear point sits outside the
// surface there; the gap is then the distance from the rear point to the nearest surface
// vertex.
namespace SRWeaponTorsoGap
{
	constexpr float SampleBandCm = 10.0f;
	constexpr float LateralBandCm = 20.0f;
	constexpr float ArmLateralBandCm = 10.0f;

	struct FSurfaceGap
	{
		bool bValid = false;
		float GapCm = 0.0f;
		float FrontAheadCm = 0.0f;      // surface front ahead of the actor axis, cm
		int32 Verts = 0;                // surface vertices in the mesh
		int32 BandVerts = 0;            // surface vertices in the sample slab; 0 means nearest-vertex gap
		FString FrontBone;              // main bone of the front-most vertex in the slab
	};

	struct FWeaponTorsoGap
	{
		FSurfaceGap Torso;
		FSurfaceGap ShoulderArm;
		float RearAheadCm = 0.0f;   // weapon rear ahead of the actor axis, cm
		float RearHeightCm = 0.0f;  // weapon rear height above the actor origin, cm
		float RearSideCm = 0.0f;    // weapon rear to the right of the actor axis, cm
	};

	// The pass limit is 0 cm: the rear face must stay ahead of the surface.
	inline bool bClear(const FSurfaceGap& Surface)
	{
		return Surface.bValid && Surface.GapCm > 0.0f;
	}

	inline FString SurfaceText(const TCHAR* Key, const TCHAR* NearestLabel, const TCHAR* SurfaceLabel,
		float LateralBand, const FSurfaceGap& Surface, const FWeaponTorsoGap& Gap)
	{
		if (!Surface.bValid)
		{
			return FString::Printf(TEXT("%sGap=invalid"), Key);
		}
		if (Surface.BandVerts == 0)
		{
			return FString::Printf(
				TEXT("%sGap=%.1f cm (nearest %s vertex; no %s in +-%.0f/+-%.0f cm slab) rearAhead=%.1f cm rearHeight=%.0f cm rearSide=%.1f cm %sVerts=%d bandVerts=%d"),
				Key, Surface.GapCm, NearestLabel, SurfaceLabel, SampleBandCm, LateralBand,
				Gap.RearAheadCm, Gap.RearHeightCm, Gap.RearSideCm, Key, Surface.Verts, Surface.BandVerts);
		}
		return FString::Printf(
			TEXT("%sGap=%.1f cm rearAhead=%.1f cm %sFrontAhead=%.1f cm (%s) rearHeight=%.0f cm rearSide=%.1f cm %sVerts=%d bandVerts=%d band=+-%.0f/+-%.0f cm"),
			Key, Surface.GapCm, Gap.RearAheadCm, Key, Surface.FrontAheadCm,
			Surface.FrontBone.IsEmpty() ? TEXT("none") : *Surface.FrontBone,
			Gap.RearHeightCm, Gap.RearSideCm, Key, Surface.Verts, Surface.BandVerts, SampleBandCm, LateralBand);
	}

	inline FString Text(const FWeaponTorsoGap& Gap)
	{
		return SurfaceText(TEXT("torso"), TEXT("torso"), TEXT("torso"), LateralBandCm, Gap.Torso, Gap);
	}

	inline FString TextShoulderArm(const FWeaponTorsoGap& Gap)
	{
		return SurfaceText(TEXT("shoulderArm"), TEXT("shoulder/arm"), TEXT("shoulder/arm armor"), ArmLateralBandCm,
			Gap.ShoulderArm, Gap);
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
		const FReferenceSkeleton& RefSkeleton = Skinned->GetRefSkeleton();
		const FName TorsoBoneNames[] = {
			FName(TEXT("pelvis")), FName(TEXT("spine_01")), FName(TEXT("spine_02")), FName(TEXT("spine_03"))
		};
		const FName ArmBoneNames[] = {
			FName(TEXT("clavicle_l")), FName(TEXT("clavicle_r")), FName(TEXT("upperarm_l")), FName(TEXT("upperarm_r"))
		};
		auto BuildSlots = [&RefSkeleton](const FName* Names, int32 Count, TArray<int8>& Slots)
		{
			Slots.Init(INDEX_NONE, RefSkeleton.GetNum());
			int32 Found = 0;
			for (int32 Slot = 0; Slot < Count; ++Slot)
			{
				const int32 BoneIndex = RefSkeleton.FindBoneIndex(Names[Slot]);
				if (RefSkeleton.IsValidIndex(BoneIndex))
				{
					Slots[BoneIndex] = static_cast<int8>(Slot);
					++Found;
				}
			}
			return Found;
		};
		TArray<int8> TorsoSlots;
		TArray<int8> ArmSlots;
		if (BuildSlots(TorsoBoneNames, UE_ARRAY_COUNT(TorsoBoneNames), TorsoSlots) == 0)
		{
			return M;
		}
		BuildSlots(ArmBoneNames, UE_ARRAY_COUNT(ArmBoneNames), ArmSlots);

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
		const FVector RearLocal(RearPartBox.Min.X, (RearPartBox.Min.Y + RearPartBox.Max.Y) * 0.5f,
			(RearPartBox.Min.Z + RearPartBox.Max.Z) * 0.5f);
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
		// uses), then the torso and shoulder/arm surfaces in world space.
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
		struct FAccumulator
		{
			int32 Verts = 0;
			int32 BandVerts = 0;
			float FrontAhead = -TNumericLimits<float>::Max();
			float NearestSq = TNumericLimits<float>::Max();
			FString FrontBone;
		};
		FAccumulator TorsoAcc;
		FAccumulator ArmAcc;
		auto AddVertex = [&](FAccumulator& Acc, const FName* Names, int8 DominantSlot,
			const FVector& Delta, bool bInBand, float Ahead)
		{
			++Acc.Verts;
			Acc.NearestSq = FMath::Min(Acc.NearestSq, static_cast<float>(Delta.SizeSquared()));
			if (!bInBand)
			{
				return;
			}
			++Acc.BandVerts;
			if (Ahead > Acc.FrontAhead)
			{
				Acc.FrontAhead = Ahead;
				Acc.FrontBone = DominantSlot != INDEX_NONE ? Names[DominantSlot].ToString() : TEXT("mixed");
			}
		};
		for (const FSkelMeshRenderSection& Section : LOD->RenderSections)
		{
			const uint32 FirstVertex = static_cast<uint32>(Section.GetVertexBufferIndex());
			const uint32 LastVertex = FMath::Min<uint32>(FirstVertex + Section.NumVertices, static_cast<uint32>(Positions.Num()));
			for (uint32 VertexIndex = FirstVertex; VertexIndex < LastVertex; ++VertexIndex)
			{
				float TorsoWeight = 0.0f;
				float ArmWeight = 0.0f;
				int8 DominantTorsoSlot = INDEX_NONE;
				int8 DominantArmSlot = INDEX_NONE;
				float DominantTorsoWeight = 0.0f;
				float DominantArmWeight = 0.0f;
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
					const int8 TorsoSlot = TorsoSlots.IsValidIndex(RefBone) ? TorsoSlots[RefBone] : INDEX_NONE;
					if (TorsoSlot != INDEX_NONE)
					{
						TorsoWeight += BoneWeight;
						if (BoneWeight > DominantTorsoWeight)
						{
							DominantTorsoWeight = BoneWeight;
							DominantTorsoSlot = TorsoSlot;
						}
					}
					const int8 ArmSlot = ArmSlots.IsValidIndex(RefBone) ? ArmSlots[RefBone] : INDEX_NONE;
					if (ArmSlot != INDEX_NONE)
					{
						ArmWeight += BoneWeight;
						if (BoneWeight > DominantArmWeight)
						{
							DominantArmWeight = BoneWeight;
							DominantArmSlot = ArmSlot;
						}
					}
				}
				if (TorsoWeight < 0.5f && ArmWeight < 0.5f)
				{
					continue;
				}
				const FVector Offset = MeshToWorld.TransformPosition(FVector(Positions[VertexIndex])) - Origin;
				const FVector Delta = Offset - RearOffset;
				const float HeightOffset = FMath::Abs(FVector::DotProduct(Offset, Up) - M.RearHeightCm);
				const float SideOffset = FMath::Abs(FVector::DotProduct(Offset, Right) - M.RearSideCm);
				const float Ahead = static_cast<float>(FVector::DotProduct(Offset, Forward));
				if (TorsoWeight >= 0.5f)
				{
					const bool bInBand = HeightOffset <= SampleBandCm && SideOffset <= LateralBandCm;
					AddVertex(TorsoAcc, TorsoBoneNames, DominantTorsoSlot, Delta, bInBand, Ahead);
				}
				if (ArmWeight >= 0.5f)
				{
					const bool bInBand = HeightOffset <= SampleBandCm && SideOffset <= ArmLateralBandCm;
					AddVertex(ArmAcc, ArmBoneNames, DominantArmSlot, Delta, bInBand, Ahead);
				}
			}
		}
		auto Finish = [&M](const FAccumulator& Acc, FSurfaceGap& Surface)
		{
			if (Acc.Verts == 0)
			{
				return;
			}
			Surface.Verts = Acc.Verts;
			Surface.BandVerts = Acc.BandVerts;
			if (Acc.FrontAhead > -TNumericLimits<float>::Max() * 0.5f)
			{
				Surface.FrontAheadCm = Acc.FrontAhead;
				Surface.GapCm = M.RearAheadCm - Surface.FrontAheadCm;
				Surface.FrontBone = Acc.FrontBone;
				Surface.bValid = true;
				return;
			}
			// The sample slab holds no surface vertices. The rear point sits outside the
			// surface there (for example, the MiniBoss cannon sits to the side in
			// Crouch_and_Step_Back), so the nearest vertex gives the clearance.
			const float NearestCm = FMath::Sqrt(FMath::Max(0.0f, Acc.NearestSq));
			if (NearestCm > 0.0f)
			{
				Surface.GapCm = NearestCm;
				Surface.bValid = true;
			}
		};
		Finish(TorsoAcc, M.Torso);
		Finish(ArmAcc, M.ShoulderArm);
		return M;
	}
}
