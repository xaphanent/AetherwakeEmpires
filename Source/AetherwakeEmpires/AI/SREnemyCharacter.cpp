#include "AI/SREnemyCharacter.h"

#include "AI/SRAlienWaveSpawner.h"
#include "AI/SRUtilityBrainComponent.h"
#include "Animation/SRArmIK.h"
#include "AI/SRUtilityProfile.h"
#include "AetherwakeEmpires.h"
#include "Animation/AnimInstance.h"
#include "Animation/AnimSequence.h"
#include "Animation/AnimSingleNodeInstance.h"
#include "Animation/Skeleton.h"
#include "CollisionQueryParams.h"
#include "CollisionShape.h"
#include "Components/CapsuleComponent.h"
#include "Components/PrimitiveComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Cover/SRCoverActor.h"
#include "Engine/DamageEvents.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "Game/SRGameMode.h"
#include "GameFramework/Info.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "Kismet/GameplayStatics.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"
#include "Net/UnrealNetwork.h"
#include "Player/SRMarineCharacter.h"
#include "TimerManager.h"
#include "UObject/ConstructorHelpers.h"
#include "Weapons/SRImpactEffect.h"
#include "Weapons/SRWeaponBase.h"

void USREnemySkeletalMeshComponent::SetHoldOverride(const FSRWeaponHoldOverride& InHold)
{
	HoldOverride = InHold;
}

void USREnemySkeletalMeshComponent::FinalizeBoneTransform()
{
	// The editable component-space buffer holds the freshly evaluated animation pose here and
	// becomes the pose used for rendering, sockets and attachments when the super call flips it.
	ApplyArmIKToPose();
	Super::FinalizeBoneTransform();
}

void USREnemySkeletalMeshComponent::ApplyArmIKToPose()
{
	// Every enemy arm gets the runtime two-bone solve. Hold-override rigs drive the wrists to
	// the weapon hold targets; the other rigs keep their clip wrist points and only correct
	// joint-limit and bone-length violations.
	SRArmIK::ApplyToPose(this, HoldOverride.bValid ? &HoldOverride : nullptr);
}

namespace
{
	constexpr float CoverNavCellSize = 20.0f;
	constexpr float CoverNavStepHeight = 35.0f;
	constexpr float CoverNavBodyHeight = 170.0f;
	constexpr float CoverNavSafetyClearance = 45.0f;

	struct FEnemyVisualInfo
	{
		const TCHAR* SkeletalPath = nullptr;
		const TCHAR* StaticPath = nullptr;
		const TCHAR* WeaponId = nullptr;
		float HeightCm = 200.0f;
	};

	FEnemyVisualInfo GetEnemyVisualInfo(ESREnemyArchetype Archetype)
	{
		switch (Archetype)
		{
		case ESREnemyArchetype::PirateRaider:
			return { TEXT("/Game/Characters/EnemyRigs/SK_Chr_Pirate_Raider.SK_Chr_Pirate_Raider"),
				TEXT("/Game/Characters/PirateEnemies/SM_Chr_Pirate_Raider.SM_Chr_Pirate_Raider"), TEXT("scout_carbine"), 188.0f };
		case ESREnemyArchetype::AlienMarksman:
			return { TEXT("/Game/Characters/EnemyRigs/SK_Chr_AlienRobot_Marksman.SK_Chr_AlienRobot_Marksman"),
				TEXT("/Game/Characters/AlienRobots/SM_Chr_AlienRobot_Marksman.SM_Chr_AlienRobot_Marksman"), TEXT("bolt_action_sniper"), 210.0f };
		case ESREnemyArchetype::PirateGunner:
			return { TEXT("/Game/Characters/EnemyRigs/SK_Chr_Pirate_Gunner.SK_Chr_Pirate_Gunner"),
				TEXT("/Game/Characters/PirateEnemies/SM_Chr_Pirate_Gunner.SM_Chr_Pirate_Gunner"), TEXT("heavy_assault_cannon"), 202.0f };
		case ESREnemyArchetype::AlienDrone:
			return { TEXT("/Game/Characters/EnemyRigs/SK_Chr_AlienRobot_Drone.SK_Chr_AlienRobot_Drone"),
				TEXT("/Game/Characters/AlienRobots/SM_Chr_AlienRobot_Drone.SM_Chr_AlienRobot_Drone"), TEXT("viper_compact"), 105.0f };
		case ESREnemyArchetype::PirateBrute:
			return { TEXT("/Game/Characters/EnemyRigs/SK_Chr_Pirate_Brute.SK_Chr_Pirate_Brute"),
				TEXT("/Game/Characters/PirateEnemies/SM_Chr_Pirate_Brute.SM_Chr_Pirate_Brute"), TEXT("breach_shotgun"), 215.0f };
		case ESREnemyArchetype::AlienHeavy:
			return { TEXT("/Game/Characters/EnemyRigs/SK_Chr_AlienRobot_Heavy.SK_Chr_AlienRobot_Heavy"),
				TEXT("/Game/Characters/AlienRobots/SM_Chr_AlienRobot_Heavy.SM_Chr_AlienRobot_Heavy"), TEXT("heavy_assault_cannon"), 280.0f };
		case ESREnemyArchetype::PirateCaptain:
			return { TEXT("/Game/Characters/EnemyRigs/SK_Chr_Pirate_Captain.SK_Chr_Pirate_Captain"),
				TEXT("/Game/Characters/PirateEnemies/SM_Chr_Pirate_Captain.SM_Chr_Pirate_Captain"), TEXT("crusher_magnum"), 200.0f };
		case ESREnemyArchetype::AlienMiniBoss:
			return { TEXT("/Game/Characters/EnemyRigs/SK_Chr_AlienRobot_Miniboss.SK_Chr_AlienRobot_Miniboss"),
				TEXT("/Game/Characters/AlienRobots/SM_Chr_AlienRobot_MiniBoss.SM_Chr_AlienRobot_MiniBoss"), TEXT("heavy_assault_cannon"), 290.0f };
		case ESREnemyArchetype::AlienBoss:
			return { TEXT("/Game/Characters/EnemyRigs/SK_Chr_AlienRobot_Boss.SK_Chr_AlienRobot_Boss"),
				TEXT("/Game/Characters/AlienRobots/SM_Chr_AlienRobot_Boss.SM_Chr_AlienRobot_Boss"), TEXT("anti_materiel_rifle"), 370.0f };
		case ESREnemyArchetype::AlienTrooper:
		default:
			return { TEXT("/Game/Characters/EnemyRigs/SK_Chr_AlienRobot_Trooper.SK_Chr_AlienRobot_Trooper"),
				TEXT("/Game/Characters/AlienRobots/SM_Chr_AlienRobot_Trooper.SM_Chr_AlienRobot_Trooper"), TEXT("standard_assault_rifle"), 200.0f };
		}
	}

	struct FCoverObstacle2D
	{
		float MinX = 0.0f;
		float MaxX = 0.0f;
		float MinY = 0.0f;
		float MaxY = 0.0f;
	};

	bool IsCoverPointFree(const FVector2D& Point, const TArray<FCoverObstacle2D>& Obstacles)
	{
		for (const FCoverObstacle2D& Obstacle : Obstacles)
		{
			if (Point.X > Obstacle.MinX && Point.X < Obstacle.MaxX
				&& Point.Y > Obstacle.MinY && Point.Y < Obstacle.MaxY)
			{
				return false;
			}
		}
		return true;
	}

	bool IsCoverSegmentFree(const FVector2D& From, const FVector2D& To, const TArray<FCoverObstacle2D>& Obstacles)
	{
		const FVector2D Delta = To - From;
		for (const FCoverObstacle2D& Obstacle : Obstacles)
		{
			float TMin = 0.0f;
			float TMax = 1.0f;
			const auto ClipAxis = [&TMin, &TMax](float Start, float DeltaValue, float MinValue, float MaxValue) -> bool
			{
				if (FMath::IsNearlyZero(DeltaValue))
				{
					return Start >= MinValue && Start <= MaxValue;
				}
				float T1 = (MinValue - Start) / DeltaValue;
				float T2 = (MaxValue - Start) / DeltaValue;
				if (T1 > T2)
				{
					Swap(T1, T2);
				}
				TMin = FMath::Max(TMin, T1);
				TMax = FMath::Min(TMax, T2);
				return TMin <= TMax;
			};
			// A single touch at an endpoint or corner is allowed; crossing the interior blocks.
			if (ClipAxis(From.X, Delta.X, Obstacle.MinX, Obstacle.MaxX)
				&& ClipAxis(From.Y, Delta.Y, Obstacle.MinY, Obstacle.MaxY)
				&& TMin <= 1.0f && TMax >= 0.0f && (TMax - TMin) > 1e-4f)
			{
				return false;
			}
		}
		return true;
	}

	/** Collects the blocking geometry that the enemy capsule cannot pass through. */
	void GatherCoverObstacles(UWorld* World, const AActor* Self, const FVector& FromLocation, float CapsuleRadius,
		TArray<FCoverObstacle2D>& OutObstacles)
	{
		OutObstacles.Reset();
		if (!World)
		{
			return;
		}
		const float FeetZ = FromLocation.Z - 96.0f;
		const float BlockingBottomZ = FeetZ + CoverNavStepHeight;
		const float BlockingTopZ = FeetZ + CoverNavBodyHeight;
		for (TActorIterator<AActor> It(World); It; ++It)
		{
			AActor* Actor = *It;
			if (!IsValid(Actor) || Actor == Self || Actor->IsA<APawn>() || Actor->IsA<AInfo>())
			{
				continue;
			}
			TArray<UPrimitiveComponent*> Primitives;
			Actor->GetComponents(Primitives);
			FBox Bounds(ForceInit);
			bool bHasBlocker = false;
			for (UPrimitiveComponent* Primitive : Primitives)
			{
				if (!Primitive || Primitive->GetCollisionEnabled() == ECollisionEnabled::NoCollision
					|| Primitive->GetCollisionResponseToChannel(ECC_Pawn) != ECR_Block)
				{
					continue;
				}
				const FBox PrimitiveBox = Primitive->Bounds.GetBox();
				// Debug visualizers use enormous proxy bounds; they are not level collision.
				if (!PrimitiveBox.IsValid || PrimitiveBox.GetSize().GetMax() > 100000.0f)
				{
					continue;
				}
				Bounds += PrimitiveBox;
				bHasBlocker = true;
			}
			if (!bHasBlocker || !Bounds.IsValid || Bounds.Max.Z <= BlockingBottomZ || Bounds.Min.Z >= BlockingTopZ)
			{
				continue;
			}
			FCoverObstacle2D Obstacle;
			Obstacle.MinX = Bounds.Min.X - CapsuleRadius;
			Obstacle.MaxX = Bounds.Max.X + CapsuleRadius;
			Obstacle.MinY = Bounds.Min.Y - CapsuleRadius;
			Obstacle.MaxY = Bounds.Max.Y + CapsuleRadius;
			OutObstacles.Add(Obstacle);
		}
	}

	// Plans on a grid centered on Start. A* uses obstacles inflated by the capsule radius plus
	// extra safety clearance, while the actual Start and Goal may sit inside that extra ring
	// (for example a cover slot is 10 cm outside the capsule-inflated cover). The endpoints
	// connect to their nearest safe cells through a segment checked against the base obstacles.
	bool PlanCoverPathWithMargin(const FVector2D& Start, const FVector2D& Goal, const TArray<FCoverObstacle2D>& BaseObstacles,
		const TArray<FCoverObstacle2D>& SafeObstacles, float Margin, TArray<FVector2D>& OutPoints)
	{
		const float Cell = CoverNavCellSize;
		const float MinX = FMath::Min(Start.X, Goal.X) - Margin;
		const float MaxX = FMath::Max(Start.X, Goal.X) + Margin;
		const float MinY = FMath::Min(Start.Y, Goal.Y) - Margin;
		const float MaxY = FMath::Max(Start.Y, Goal.Y) + Margin;
		const int32 KMin = FMath::FloorToInt((MinX - Start.X) / Cell) - 1;
		const int32 KMax = FMath::CeilToInt((MaxX - Start.X) / Cell) + 1;
		const int32 LMin = FMath::FloorToInt((MinY - Start.Y) / Cell) - 1;
		const int32 LMax = FMath::CeilToInt((MaxY - Start.Y) / Cell) + 1;
		const int32 Width = KMax - KMin + 1;
		const int32 Height = LMax - LMin + 1;
		const int32 CellCount = Width * Height;
		if (Width <= 0 || Height <= 0 || CellCount > 90000)
		{
			return false;
		}

		const auto CellCenter = [&Start, Cell](int32 SX, int32 SY) -> FVector2D
		{
			return Start + FVector2D(static_cast<float>(SX) * Cell, static_cast<float>(SY) * Cell);
		};

		TArray<uint8> Blocked;
		Blocked.SetNumZeroed(CellCount);
		for (int32 SY = LMin; SY <= LMax; ++SY)
		{
			for (int32 SX = KMin; SX <= KMax; ++SX)
			{
				const int32 GX = SX - KMin;
				const int32 GY = SY - LMin;
				Blocked[GY * Width + GX] = IsCoverPointFree(CellCenter(SX, SY), SafeObstacles) ? 0 : 1;
			}
		}

		const auto FindFreeCell = [&](const FVector2D& Point, int32& OutSX, int32& OutSY) -> bool
		{
			const int32 NearSX = FMath::Clamp(FMath::RoundToInt((Point.X - Start.X) / Cell), KMin, KMax);
			const int32 NearSY = FMath::Clamp(FMath::RoundToInt((Point.Y - Start.Y) / Cell), LMin, LMax);
			const TArray<FCoverObstacle2D>& EndpointObstacles = IsCoverPointFree(Point, SafeObstacles) ? SafeObstacles : BaseObstacles;
			float BestDistSq = TNumericLimits<float>::Max();
			bool bFound = false;
			for (int32 DY = -12; DY <= 12; ++DY)
			{
				for (int32 DX = -12; DX <= 12; ++DX)
				{
					const int32 SX = NearSX + DX;
					const int32 SY = NearSY + DY;
					if (SX < KMin || SX > KMax || SY < LMin || SY > LMax)
					{
						continue;
					}
					const int32 GX = SX - KMin;
					const int32 GY = SY - LMin;
					if (Blocked[GY * Width + GX])
					{
						continue;
					}
					const FVector2D Center = CellCenter(SX, SY);
					if (!IsCoverSegmentFree(Center, Point, EndpointObstacles))
					{
						continue;
					}
					const float DistSq = FVector2D::DistSquared(Center, Point);
					if (DistSq < BestDistSq)
					{
						BestDistSq = DistSq;
						OutSX = SX;
						OutSY = SY;
						bFound = true;
					}
				}
			}
			return bFound;
		};

		int32 StartSX = 0;
		int32 StartSY = 0;
		int32 GoalSX = 0;
		int32 GoalSY = 0;
		if (!FindFreeCell(Start, StartSX, StartSY) || !FindFreeCell(Goal, GoalSX, GoalSY))
		{
			return false;
		}
		const int32 StartX = StartSX - KMin;
		const int32 StartY = StartSY - LMin;
		const int32 GoalX = GoalSX - KMin;
		const int32 GoalY = GoalSY - LMin;
		const int32 StartIndex = StartY * Width + StartX;
		const int32 GoalIndex = GoalY * Width + GoalX;

		struct FOpenNode
		{
			int32 Index = 0;
			float Score = 0.0f;
		};
		TArray<FOpenNode> Open;
		const auto PushOpen = [&Open](int32 Index, float Score)
		{
			int32 At = Open.Add({ Index, Score });
			while (At > 0)
			{
				const int32 Parent = (At - 1) / 2;
				if (Open[Parent].Score <= Open[At].Score)
				{
					break;
				}
				Swap(Open[Parent], Open[At]);
				At = Parent;
			}
		};
		const auto PopOpen = [&Open]() -> FOpenNode
		{
			const FOpenNode Top = Open[0];
			const FOpenNode Last = Open.Pop(EAllowShrinking::No);
			if (Open.Num() > 0)
			{
				Open[0] = Last;
				int32 At = 0;
				while (true)
				{
					const int32 Left = At * 2 + 1;
					if (Left >= Open.Num())
					{
						break;
					}
					const int32 Right = Left + 1;
					int32 Child = Left;
					if (Right < Open.Num() && Open[Right].Score < Open[Left].Score)
					{
						Child = Right;
					}
					if (Open[At].Score <= Open[Child].Score)
					{
						break;
					}
					Swap(Open[At], Open[Child]);
					At = Child;
				}
			}
			return Top;
		};

		TArray<float> GScore;
		GScore.Init(TNumericLimits<float>::Max(), CellCount);
		TArray<int32> Parents;
		Parents.Init(-1, CellCount);
		TArray<uint8> Closed;
		Closed.SetNumZeroed(CellCount);

		const auto Heuristic = [GoalX, GoalY, Cell](int32 X, int32 Y) -> float
		{
			const float DX = static_cast<float>(FMath::Abs(X - GoalX));
			const float DY = static_cast<float>(FMath::Abs(Y - GoalY));
			return (FMath::Max(DX, DY) + 0.41421356f * FMath::Min(DX, DY)) * Cell;
		};

		GScore[StartIndex] = 0.0f;
		PushOpen(StartIndex, Heuristic(StartX, StartY));
		bool bReached = (StartIndex == GoalIndex);
		while (Open.Num() > 0 && !bReached)
		{
			const FOpenNode CurrentNode = PopOpen();
			const int32 Current = CurrentNode.Index;
			if (Closed[Current])
			{
				continue;
			}
			Closed[Current] = 1;
			if (Current == GoalIndex)
			{
				bReached = true;
				break;
			}
			const int32 CX = Current % Width;
			const int32 CY = Current / Width;
			for (int32 DY = -1; DY <= 1; ++DY)
			{
				for (int32 DX = -1; DX <= 1; ++DX)
				{
					if (DX == 0 && DY == 0)
					{
						continue;
					}
					const int32 NX = CX + DX;
					const int32 NY = CY + DY;
					if (NX < 0 || NX >= Width || NY < 0 || NY >= Height)
					{
						continue;
					}
					const int32 Next = NY * Width + NX;
					if (Blocked[Next] || Closed[Next])
					{
						continue;
					}
					if (DX != 0 && DY != 0)
					{
						// Do not cut through the corner between two blocked side cells.
						if (Blocked[CY * Width + NX] || Blocked[NY * Width + CX])
						{
							continue;
						}
					}
					const float Step = (DX != 0 && DY != 0) ? 1.41421356f * Cell : Cell;
					const float NewG = GScore[Current] + Step;
					if (NewG < GScore[Next])
					{
						GScore[Next] = NewG;
						Parents[Next] = Current;
						PushOpen(Next, NewG + Heuristic(NX, NY));
					}
				}
			}
		}
		if (!bReached)
		{
			return false;
		}

		TArray<int32> Cells;
		for (int32 At = GoalIndex; At != -1; At = Parents[At])
		{
			Cells.Add(At);
		}
		TArray<FVector2D> Raw;
		Raw.Reserve(Cells.Num() + 1);
		for (int32 I = Cells.Num() - 1; I >= 0; --I)
		{
			const int32 CellIndex = Cells[I];
			Raw.Add(CellCenter((CellIndex % Width) + KMin, (CellIndex / Width) + LMin));
		}
		Raw.Add(Goal);

		OutPoints.Reset();
		const int32 LastIndex = Raw.Num() - 1;
		const bool bStartInsideSafe = !IsCoverPointFree(Start, SafeObstacles);
		const bool bGoalInsideSafe = !IsCoverPointFree(Goal, SafeObstacles);
		FVector2D Anchor = Start;
		int32 Index = 0;
		int32 AnchorRawIndex = -1;
		if (bStartInsideSafe)
		{
			// Leave the safety ring through the nearest safe cell, checked against base obstacles.
			if (!IsCoverSegmentFree(Start, Raw[0], BaseObstacles))
			{
				return false;
			}
			OutPoints.Add(Raw[0]);
			Anchor = Raw[0];
			AnchorRawIndex = 0;
			Index = 1;
		}
		while (Index < Raw.Num())
		{
			int32 Furthest = Index;
			for (int32 J = LastIndex; J > Index; --J)
			{
				// Only enter the goal's safety ring from its nearest safe cell, not from far away.
				if (J == LastIndex && bGoalInsideSafe && AnchorRawIndex != LastIndex - 1)
				{
					continue;
				}
				const TArray<FCoverObstacle2D>& CheckObstacles = (J == LastIndex && bGoalInsideSafe) ? BaseObstacles : SafeObstacles;
				if (IsCoverSegmentFree(Anchor, Raw[J], CheckObstacles))
				{
					Furthest = J;
					break;
				}
			}
			const bool bFinalInside = (Furthest == LastIndex && bGoalInsideSafe);
			const TArray<FCoverObstacle2D>& CheckObstacles = bFinalInside ? BaseObstacles : SafeObstacles;
			if (!IsCoverSegmentFree(Anchor, Raw[Furthest], CheckObstacles))
			{
				return false;
			}
			OutPoints.Add(Raw[Furthest]);
			Anchor = Raw[Furthest];
			AnchorRawIndex = Furthest;
			Index = Furthest + 1;
		}
		return OutPoints.Num() > 0;
	}

	bool IsCoverPointFree(const FVector2D& Point, const TArray<FCoverObstacle2D>& Obstacles);

	FVector2D ClampGoalToFreeSpace(const FVector2D& Goal, const TArray<FCoverObstacle2D>& BaseObstacles)
	{
		if (IsCoverPointFree(Goal, BaseObstacles))
		{
			return Goal;
		}
		// A goal can sit on or inside blocking geometry (a non-pawn target or a noise point at cover).
		// Move the route endpoint to the nearest base-free point; the action still measures
		// arrival against the real goal.
		for (float Radius = 10.0f; Radius <= 800.0f; Radius += 10.0f)
		{
			for (int32 Step = 0; Step < 24; ++Step)
			{
				const float Angle = (static_cast<float>(Step) / 24.0f) * 2.0f * PI;
				const FVector2D Candidate = Goal + FVector2D(FMath::Cos(Angle), FMath::Sin(Angle)) * Radius;
				if (IsCoverPointFree(Candidate, BaseObstacles))
				{
					return Candidate;
				}
			}
		}
		return Goal;
	}

	bool PlanCoverPath(const FVector2D& Start, const FVector2D& Goal, const TArray<FCoverObstacle2D>& BaseObstacles,
		TArray<FVector2D>& OutPoints)
	{
		OutPoints.Reset();
		if (!IsCoverPointFree(Start, BaseObstacles))
		{
			return false;
		}
		const FVector2D PlanGoal = ClampGoalToFreeSpace(Goal, BaseObstacles);
		if (!IsCoverPointFree(PlanGoal, BaseObstacles))
		{
			return false;
		}
		// Keep a wider clearance while moving, then relax the extra clearance only if the
		// map is too tight. The base obstacles always keep the full capsule radius.
		static const float Extras[] = { CoverNavSafetyClearance, 20.0f, 5.0f };
		static const float Margins[] = { 300.0f, 600.0f, 1000.0f };
		for (const float Extra : Extras)
		{
			TArray<FCoverObstacle2D> SafeObstacles = BaseObstacles;
			if (Extra > 0.0f)
			{
				for (FCoverObstacle2D& Obstacle : SafeObstacles)
				{
					Obstacle.MinX -= Extra;
					Obstacle.MaxX += Extra;
					Obstacle.MinY -= Extra;
					Obstacle.MaxY += Extra;
				}
			}
			if (IsCoverPointFree(Start, SafeObstacles) && IsCoverPointFree(PlanGoal, SafeObstacles)
				&& IsCoverSegmentFree(Start, PlanGoal, SafeObstacles))
			{
				OutPoints.Add(PlanGoal);
				return true;
			}
			for (const float Margin : Margins)
			{
				if (PlanCoverPathWithMargin(Start, PlanGoal, BaseObstacles, SafeObstacles, Margin, OutPoints))
				{
					return true;
				}
			}
		}
		return false;
	}
}

int32 ASREnemyCharacter::GetBossPhaseCount(ESREnemyArchetype Archetype)
{
	switch (Archetype)
	{
	case ESREnemyArchetype::AlienMiniBoss:
		return 2;
	case ESREnemyArchetype::AlienBoss:
		return 3;
	default:
		return 0;
	}
}

ESRBossPhase ASREnemyCharacter::GetBossPhaseForHealth(ESREnemyArchetype Archetype, float HealthFraction)
{
	if (HealthFraction <= 0.0f)
	{
		return ESRBossPhase::None;
	}
	switch (Archetype)
	{
	case ESREnemyArchetype::AlienMiniBoss:
		return HealthFraction > 0.5f ? ESRBossPhase::Phase1 : ESRBossPhase::Phase2;
	case ESREnemyArchetype::AlienBoss:
		if (HealthFraction > 0.66f)
		{
			return ESRBossPhase::Phase1;
		}
		if (HealthFraction > 0.33f)
		{
			return ESRBossPhase::Phase2;
		}
		return ESRBossPhase::Phase3;
	default:
		return ESRBossPhase::None;
	}
}

FSRBossPhaseProfile ASREnemyCharacter::GetBossPhaseProfile(ESREnemyArchetype Archetype, ESRBossPhase Phase)
{
	FSRBossPhaseProfile Profile;
	Profile.Phase = Phase;
	if (Archetype == ESREnemyArchetype::AlienMiniBoss)
	{
		switch (Phase)
		{
		case ESRBossPhase::Phase1:
			Profile.MinHealthFraction = 0.50f;
			Profile.DamageMultiplier = 1.0f;
			Profile.MoveSpeedMultiplier = 1.0f;
			Profile.FireIntervalScale = 1.0f;
			Profile.AbilityCooldown = 7.0f;
			Profile.AddSpawnCount = 0;
			Profile.bUnlocksVolley = true;
			Profile.bUnlocksShockwave = false;
			Profile.bUnlocksAcidPool = true;
			break;
		case ESRBossPhase::Phase2:
			Profile.MinHealthFraction = 0.0f;
			Profile.DamageMultiplier = 1.25f;
			Profile.MoveSpeedMultiplier = 1.15f;
			Profile.FireIntervalScale = 0.80f;
			Profile.AbilityCooldown = 5.5f;
			Profile.AddSpawnCount = 0;
			Profile.bUnlocksVolley = true;
			Profile.bUnlocksShockwave = false;
			Profile.bUnlocksAcidPool = true;
			break;
		default:
			break;
		}
	}
	else if (Archetype == ESREnemyArchetype::AlienBoss)
	{
		switch (Phase)
		{
		case ESRBossPhase::Phase1:
			Profile.MinHealthFraction = 0.66f;
			Profile.DamageMultiplier = 1.0f;
			Profile.MoveSpeedMultiplier = 1.0f;
			Profile.FireIntervalScale = 1.0f;
			Profile.AbilityCooldown = 6.0f;
			Profile.AddSpawnCount = 0;
			Profile.bUnlocksVolley = true;
			Profile.bUnlocksShockwave = false;
			break;
		case ESRBossPhase::Phase2:
			Profile.MinHealthFraction = 0.33f;
			Profile.DamageMultiplier = 1.20f;
			Profile.MoveSpeedMultiplier = 1.10f;
			Profile.FireIntervalScale = 0.85f;
			Profile.AbilityCooldown = 5.0f;
			Profile.AddSpawnCount = 2;
			Profile.bUnlocksVolley = true;
			Profile.bUnlocksShockwave = true;
			break;
		case ESRBossPhase::Phase3:
			Profile.MinHealthFraction = 0.0f;
			Profile.DamageMultiplier = 1.45f;
			Profile.MoveSpeedMultiplier = 1.25f;
			Profile.FireIntervalScale = 0.65f;
			Profile.AbilityCooldown = 4.0f;
			Profile.AddSpawnCount = 3;
			Profile.bUnlocksVolley = true;
			Profile.bUnlocksShockwave = true;
			break;
		default:
			break;
		}
	}
	return Profile;
}

FSREnemyArchetypeProfile ASREnemyCharacter::GetArchetypeProfile(ESREnemyArchetype Archetype)
{
	FSREnemyArchetypeProfile Profile;
	switch (Archetype)
	{
	case ESREnemyArchetype::PirateRaider:
		Profile.Health = 95.0f;
		Profile.Armor = 20.0f;
		Profile.Damage = 14.0f;
		Profile.AimErrorDegrees = 6.0f;
		Profile.MoveSpeed = 380.0f;
		Profile.DecisionInterval = 0.30f;
		Profile.AwarenessRange = 3800.0f;
		Profile.HearingRange = 3500.0f;
		Profile.MagazineSize = 12;
		Profile.ReloadTime = 1.7f;
		Profile.FireInterval = 0.40f;
		break;
	case ESREnemyArchetype::AlienMarksman:
		Profile.Health = 85.0f;
		Profile.Armor = 15.0f;
		Profile.Damage = 28.0f;
		Profile.AimErrorDegrees = 1.5f;
		Profile.MoveSpeed = 320.0f;
		Profile.DecisionInterval = 0.45f;
		Profile.AwarenessRange = 5200.0f;
		Profile.HearingRange = 3400.0f;
		Profile.MagazineSize = 5;
		Profile.ReloadTime = 2.4f;
		Profile.FireInterval = 0.90f;
		break;
	case ESREnemyArchetype::PirateGunner:
		Profile.Health = 150.0f;
		Profile.Armor = 35.0f;
		Profile.Damage = 16.0f;
		Profile.AimErrorDegrees = 6.5f;
		Profile.MoveSpeed = 300.0f;
		Profile.DecisionInterval = 0.40f;
		Profile.AwarenessRange = 3800.0f;
		Profile.HearingRange = 3500.0f;
		Profile.MagazineSize = 20;
		Profile.ReloadTime = 2.2f;
		Profile.FireInterval = 0.22f;
		break;
	case ESREnemyArchetype::AlienDrone:
		Profile.Health = 55.0f;
		Profile.Armor = 5.0f;
		Profile.Damage = 8.0f;
		Profile.AimErrorDegrees = 5.0f;
		Profile.MoveSpeed = 450.0f;
		Profile.DecisionInterval = 0.22f;
		Profile.AwarenessRange = 2800.0f;
		Profile.HearingRange = 4500.0f;
		Profile.MagazineSize = 16;
		Profile.ReloadTime = 1.3f;
		Profile.FireInterval = 0.20f;
		break;
	case ESREnemyArchetype::PirateBrute:
		Profile.Health = 200.0f;
		Profile.Armor = 45.0f;
		Profile.Damage = 22.0f;
		Profile.AimErrorDegrees = 8.0f;
		Profile.MoveSpeed = 280.0f;
		Profile.DecisionInterval = 0.50f;
		Profile.AwarenessRange = 3200.0f;
		Profile.HearingRange = 3000.0f;
		Profile.MagazineSize = 8;
		Profile.ReloadTime = 2.4f;
		Profile.FireInterval = 0.70f;
		break;
	case ESREnemyArchetype::AlienHeavy:
		Profile.Health = 240.0f;
		Profile.Armor = 60.0f;
		Profile.Damage = 20.0f;
		Profile.AimErrorDegrees = 7.0f;
		Profile.MoveSpeed = 250.0f;
		Profile.DecisionInterval = 0.45f;
		Profile.AwarenessRange = 3600.0f;
		Profile.HearingRange = 3200.0f;
		Profile.MagazineSize = 18;
		Profile.ReloadTime = 2.6f;
		Profile.FireInterval = 0.25f;
		break;
	case ESREnemyArchetype::PirateCaptain:
		Profile.Health = 320.0f;
		Profile.Armor = 60.0f;
		Profile.Damage = 24.0f;
		Profile.AimErrorDegrees = 4.0f;
		Profile.MoveSpeed = 300.0f;
		Profile.DecisionInterval = 0.30f;
		Profile.AwarenessRange = 4500.0f;
		Profile.HearingRange = 3800.0f;
		Profile.MagazineSize = 18;
		Profile.ReloadTime = 2.2f;
		Profile.FireInterval = 0.28f;
		break;
	case ESREnemyArchetype::AlienMiniBoss:
		Profile.Health = 460.0f;
		Profile.Armor = 75.0f;
		Profile.Damage = 24.0f;
		Profile.AimErrorDegrees = 4.0f;
		Profile.MoveSpeed = 280.0f;
		Profile.DecisionInterval = 0.32f;
		Profile.AwarenessRange = 4800.0f;
		Profile.HearingRange = 4000.0f;
		Profile.MagazineSize = 24;
		Profile.ReloadTime = 2.4f;
		Profile.FireInterval = 0.28f;
		break;
	case ESREnemyArchetype::AlienBoss:
		Profile.Health = 950.0f;
		Profile.Armor = 95.0f;
		Profile.Damage = 32.0f;
		Profile.AimErrorDegrees = 3.0f;
		Profile.MoveSpeed = 260.0f;
		Profile.DecisionInterval = 0.30f;
		Profile.AwarenessRange = 5600.0f;
		Profile.HearingRange = 4500.0f;
		Profile.MagazineSize = 30;
		Profile.ReloadTime = 2.8f;
		Profile.FireInterval = 0.30f;
		break;
	case ESREnemyArchetype::AlienTrooper:
	default:
		break;
	}
	return Profile;
}

ASREnemyCharacter::ASREnemyCharacter()
{
	PrimaryActorTick.bCanEverTick = true;
	bReplicates = true;
	SetReplicateMovement(true);

	GetCapsuleComponent()->InitCapsuleSize(42.0f, 96.0f);
	// Pawn capsules ignore Visibility by default. Marine hitscan shots trace on Visibility.
	GetCapsuleComponent()->SetCollisionResponseToChannel(ECC_Visibility, ECR_Block);

	EnemyMesh = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("EnemyMesh"));
	EnemyMesh->SetupAttachment(GetCapsuleComponent());
	EnemyMesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	EnemyMesh->SetGenerateOverlapEvents(false);
	EnemyMesh->SetRelativeLocation(FVector(0.0f, 0.0f, -2.0f));
	EnemyMesh->SetRelativeScale3D(FVector(0.9f, 0.9f, 1.9f));

	EnemySkeletalMesh = CreateDefaultSubobject<USREnemySkeletalMeshComponent>(TEXT("EnemySkeletalMesh"));
	EnemySkeletalMesh->SetupAttachment(GetCapsuleComponent());
	EnemySkeletalMesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	EnemySkeletalMesh->SetGenerateOverlapEvents(false);
	EnemySkeletalMesh->SetRelativeRotation(FRotator(0.0f, -90.0f, 0.0f));
	EnemySkeletalMesh->SetAnimationMode(EAnimationMode::AnimationSingleNode);
	EnemySkeletalMesh->SetVisibility(false);

	static ConstructorHelpers::FObjectFinder<UStaticMesh> FallbackCylinder(TEXT("/Engine/BasicShapes/Cylinder.Cylinder"));
	if (FallbackCylinder.Succeeded())
	{
		EnemyMesh->SetStaticMesh(FallbackCylinder.Object);
	}

	AcidWarningCueMesh = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("AcidWarningCueMesh"));
	AcidWarningCueMesh->SetupAttachment(GetCapsuleComponent());
	AcidWarningCueMesh->SetMobility(EComponentMobility::Movable);
	AcidWarningCueMesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	AcidWarningCueMesh->SetGenerateOverlapEvents(false);
	AcidWarningCueMesh->SetCastShadow(false);
	AcidWarningCueMesh->SetReceivesDecals(false);
	AcidWarningCueMesh->SetVisibility(false);
	if (FallbackCylinder.Succeeded())
	{
		AcidWarningCueMesh->SetStaticMesh(FallbackCylinder.Object);
	}
	static ConstructorHelpers::FObjectFinder<UMaterialInterface> AcidCueMaterial(
		TEXT("/Game/Materials/M_SR_AcidWarning.M_SR_AcidWarning"));
	if (AcidCueMaterial.Succeeded())
	{
		AcidWarningCueMesh->SetMaterial(0, AcidCueMaterial.Object);
	}

	UtilityBrain = CreateDefaultSubobject<USRUtilityBrainComponent>(TEXT("UtilityBrain"));
	UtilityBrain->bAutoEvaluate = true;
	UtilityBrain->bAutoFindPlayerMarines = true;
	UtilityBrain->EvaluationInterval = BaseDecisionInterval;
	UtilityBrain->Context.MaxRange = BaseAwarenessRange;
	HearingRange = BaseHearingRange;
	CurrentAmmo = MagazineSize;

	if (UCharacterMovementComponent* Move = GetCharacterMovement())
	{
		Move->bRunPhysicsWithNoController = true;
		Move->bOrientRotationToMovement = true;
		Move->RotationRate = FRotator(0.0f, 480.0f, 0.0f);
	}
}

void ASREnemyCharacter::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);
	DOREPLIFETIME(ASREnemyCharacter, EnemyArchetype);
	DOREPLIFETIME(ASREnemyCharacter, ReplicatedEnemyAnimState);
	DOREPLIFETIME(ASREnemyCharacter, BossPhase);
	DOREPLIFETIME(ASREnemyCharacter, bBossShockwaveWarningActive);
	DOREPLIFETIME(ASREnemyCharacter, BossShockwaveWarningRemaining);
	DOREPLIFETIME(ASREnemyCharacter, bBossAcidWarningActive);
	DOREPLIFETIME(ASREnemyCharacter, BossAcidWarningRemaining);
	DOREPLIFETIME(ASREnemyCharacter, BossAcidTargetLocation);
	DOREPLIFETIME(ASREnemyCharacter, BossAcidWarningRadius);
	DOREPLIFETIME(ASREnemyCharacter, MaxHealth);
	DOREPLIFETIME(ASREnemyCharacter, Health);
}

void ASREnemyCharacter::BeginPlay()
{
	Super::BeginPlay();

	// Client copies keep the replicated archetype, health and co-op scaling sent by the host.
	// Running the local single-player setup here would overwrite those values.
	if (HasAuthority())
	{
		ApplyArchetypeProfile(EnemyArchetype);
	}
	ResolveEnemyMesh();
	if (AcidWarningCueMesh)
	{
		AcidWarningCueMaterial = AcidWarningCueMesh->CreateAndSetMaterialInstanceDynamic(0);
		UpdateBossWarningCueVisuals();
	}
	if (UtilityBrain && !HasAuthority())
	{
		UtilityBrain->SetComponentTickEnabled(false);
	}

	if (UtilityBrain)
	{
		if (UtilityProfile)
		{
			UtilityBrain->Profile = UtilityProfile;
		}
		UtilityBrain->OnDecisionChosen.AddDynamic(this, &ASREnemyCharacter::HandleUtilityDecisionChosen);
	}

	if (HasAuthority())
	{
		if (UWorld* World = GetWorld())
		{
			if (USRDifficultySubsystem* Difficulty = World->GetSubsystem<USRDifficultySubsystem>())
			{
				ApplyDifficultyMode(Difficulty->GetDifficultyMode());
			}
			else
			{
				ApplyDifficultyProfile(USRDifficultySettings::Get().GetProfile(ESRDifficultyMode::Medium));
			}
			const ASRGameMode* GameMode = World ? Cast<ASRGameMode>(World->GetAuthGameMode()) : nullptr;
			ApplyCoopScaling(GameMode ? GameMode->CountConnectedPlayers() : 1);
		}
	}
}

void ASREnemyCharacter::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	if (HasAuthority())
	{
		UpdateNoiseInvestigation(DeltaSeconds);
		UpdateCombatState(DeltaSeconds);
		UpdateUtilityContext();
	}
	UpdateBossWarningCueVisuals();
	UpdateEnemyAnimation(DeltaSeconds);
}

ESRFaction ASREnemyCharacter::GetFaction() const
{
	switch (EnemyArchetype)
	{
	case ESREnemyArchetype::PirateRaider:
	case ESREnemyArchetype::PirateGunner:
	case ESREnemyArchetype::PirateBrute:
	case ESREnemyArchetype::PirateCaptain:
		return ESRFaction::Pirates;
	default:
		return ESRFaction::Aliens;
	}
}

void ASREnemyCharacter::SetEnemyArchetype(ESREnemyArchetype NewArchetype)
{
	EnemyArchetype = NewArchetype;
	// The host owns stats. A client copy keeps the health and boss phase sent by the host.
	if (HasAuthority())
	{
		ApplyArchetypeProfile(NewArchetype);
	}
	if (!GetWorld() || !GetWorld()->HasBegunPlay())
	{
		return;
	}
	ResolveEnemyMesh();
	if (HasAuthority())
	{
		ForceNetUpdate();
	}
}

void ASREnemyCharacter::OnRep_EnemyArchetype()
{
	if (GetWorld() && GetWorld()->HasBegunPlay())
	{
		ResolveEnemyMesh();
	}
}

bool ASREnemyCharacter::HasRiggedEnemyMesh() const
{
	return bUsingSkeletalEnemyMesh && EnemySkeletalMesh && EnemySkeletalMesh->GetSkeletalMeshAsset() != nullptr;
}

bool ASREnemyCharacter::IsEnemyAnimationPlaying() const
{
	return ActiveEnemyAnimation != nullptr && EnemySkeletalMesh && EnemySkeletalMesh->IsPlaying();
}

float ASREnemyCharacter::GetEnemyAnimationPosition() const
{
	if (const USkeletalMeshComponent* SkelComp = EnemySkeletalMesh)
	{
		if (const UAnimSingleNodeInstance* SingleNode = Cast<UAnimSingleNodeInstance>(SkelComp->GetAnimInstance()))
		{
			return SingleNode->GetCurrentTime();
		}
	}
	return 0.0f;
}

bool ASREnemyCharacter::HoldCombatStanceForCapture(float TimeSeconds)
{
	if (!HasRiggedEnemyMesh() || !EnemySkeletalMesh)
	{
		return false;
	}
	USkeletalMesh* SkinnedMesh = EnemySkeletalMesh->GetSkeletalMeshAsset();
	USkeleton* MeshSkeleton = SkinnedMesh ? SkinnedMesh->GetSkeleton() : nullptr;
	UAnimSequence* Sequence = ResolveEnemyAnimation(FName(TEXT("Combat_Stance")));
	if (!MeshSkeleton || !Sequence || Sequence->GetSkeleton() != MeshSkeleton)
	{
		return false;
	}
	bAnimationHeldForCapture = true;
	EnemySkeletalMesh->SetAnimationMode(EAnimationMode::AnimationSingleNode);
	EnemySkeletalMesh->PlayAnimation(Sequence, true);
	if (UAnimInstance* AnimInstance = EnemySkeletalMesh->GetAnimInstance())
	{
		AnimInstance->SetRootMotionMode(ERootMotionMode::IgnoreRootMotion);
	}
	EnemySkeletalMesh->SetPlayRate(0.0f);
	EnemySkeletalMesh->SetPosition(TimeSeconds, false);
	EnemySkeletalMesh->TickAnimation(0.0f, false);
	EnemySkeletalMesh->RefreshBoneTransforms();
	ActiveEnemyAnimation = Sequence;
	ActiveEnemyAnimationName = TEXT("AS_Combat_Stance");
	EnemyAnimationStateName = TEXT("Combat");
	LastEnemyAnimationChangeTime = GetWorld() ? GetWorld()->GetTimeSeconds() : 0.0f;
	++EnemyAnimationChangeCount;
	return true;
}

void ASREnemyCharacter::ReleaseCaptureHold()
{
	bAnimationHeldForCapture = false;
}

void ASREnemyCharacter::ResolveEnemyMesh()
{
	ResetEnemyDamageFlashMaterials();
	const FEnemyVisualInfo Info = GetEnemyVisualInfo(EnemyArchetype);
	EnemySkeletalMesh->SetHoldOverride(SRWeaponMountHelper::GetEnemyHoldOverride(EnemyArchetype));
	USkeletalMesh* SkinnedMesh = nullptr;
	if (!EnemyMeshAsset && EnemySkeletalMesh)
	{
		SkinnedMesh = LoadObject<USkeletalMesh>(nullptr, Info.SkeletalPath);
	}
	if (SkinnedMesh && EnemySkeletalMesh)
	{
		EnemySkeletalMesh->SetSkeletalMesh(SkinnedMesh);
		EnemySkeletalMesh->SetAnimationMode(EAnimationMode::AnimationSingleNode);
		EnemySkeletalMesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		EnemySkeletalMesh->SetGenerateOverlapEvents(false);
		const FBoxSphereBounds Bounds = SkinnedMesh->GetBounds();
		const float MeshHeight = FMath::Max(1.0f, Bounds.BoxExtent.Z * 2.0f);
		const float HeightScale = FMath::Clamp(Info.HeightCm / MeshHeight, 0.4f, 2.5f);
		const float CapsuleHalfHeight = GetCapsuleComponent() ? GetCapsuleComponent()->GetScaledCapsuleHalfHeight() : 96.0f;
		EnemySkeletalMesh->SetRelativeRotation(FRotator(0.0f, -90.0f, 0.0f));
		EnemySkeletalMesh->SetRelativeScale3D(FVector(HeightScale));
		EnemySkeletalMesh->SetRelativeLocation(FVector(0.0f, 0.0f,
			-CapsuleHalfHeight - (Bounds.Origin.Z - Bounds.BoxExtent.Z) * HeightScale));
		EnemySkeletalMesh->SetVisibility(true);
		if (EnemyMesh)
		{
			EnemyMesh->SetVisibility(false);
		}
		bUsingSkeletalEnemyMesh = true;
		ActiveEnemyAnimation = nullptr;
		ActiveEnemyAnimationName.Reset();
		EnemyAnimationStateName.Reset();
		ResolveEnemyWeapon();
		UpdateEnemyAnimation(0.0f);
		UE_LOG(LogAetherwakeEmpires, Log,
			TEXT("[EnemyMesh] %s uses rigged %s (skeleton %s, scale %.2f, height %.0f cm)."),
			*GetName(), *SkinnedMesh->GetName(),
			SkinnedMesh->GetSkeleton() ? *SkinnedMesh->GetSkeleton()->GetName() : TEXT("None"),
			HeightScale, Info.HeightCm);
		if (!IsAlive())
		{
			ApplyEnemyDeathVisuals();
		}
		return;
	}

	if (EnemySkeletalMesh)
	{
		EnemySkeletalMesh->SetVisibility(false);
		EnemySkeletalMesh->SetSkeletalMesh(nullptr);
	}
	bUsingSkeletalEnemyMesh = false;
	ActiveEnemyAnimation = nullptr;
	ActiveEnemyAnimationName.Reset();
	EnemyAnimationStateName.Reset();

	if (!EnemyMesh)
	{
		if (!IsAlive())
		{
			ApplyEnemyDeathVisuals();
		}
		return;
	}

	UStaticMesh* EnemyMeshObject = EnemyMeshAsset;
	if (!EnemyMeshObject)
	{
		EnemyMeshObject = LoadObject<UStaticMesh>(nullptr, Info.StaticPath);
	}
	if (!EnemyMeshObject)
	{
		UE_LOG(LogAetherwakeEmpires, Warning,
			TEXT("[EnemyMesh] %s has no enemy mesh asset; keeping the fallback cylinder."), *GetName());
		ResolveEnemyWeapon();
		return;
	}

	EnemyMesh->SetStaticMesh(EnemyMeshObject);
	const FBoxSphereBounds Bounds = EnemyMeshObject->GetBounds();
	const float CapsuleHalfHeight = GetCapsuleComponent() ? GetCapsuleComponent()->GetScaledCapsuleHalfHeight() : 96.0f;
	EnemyMesh->SetRelativeLocation(FVector(0.0f, 0.0f, -CapsuleHalfHeight - (Bounds.Origin.Z - Bounds.BoxExtent.Z)));
	// The static enemy meshes already face actor forward (+X).
	EnemyMesh->SetRelativeRotation(FRotator::ZeroRotator);
	EnemyMesh->SetRelativeScale3D(FVector(1.0f, 1.0f, 1.0f));
	EnemyMesh->SetVisibility(true);
	ResolveEnemyWeapon();
	UE_LOG(LogAetherwakeEmpires, Log, TEXT("[EnemyMesh] %s uses static %s (bounds %.1f x %.1f x %.1f cm)."),
		*GetName(), *EnemyMeshObject->GetName(), Bounds.BoxExtent.X * 2.0f, Bounds.BoxExtent.Y * 2.0f, Bounds.BoxExtent.Z * 2.0f);
	if (!IsAlive())
	{
		ApplyEnemyDeathVisuals();
	}
}

void ASREnemyCharacter::ResolveEnemyWeapon()
{
	if (EnemyMeshAsset)
	{
		return;
	}
	const FEnemyVisualInfo Info = GetEnemyVisualInfo(EnemyArchetype);
	UWorld* World = GetWorld();
	if (!World)
	{
		return;
	}
	if (!EnemyWeapon)
	{
		FActorSpawnParameters Params;
		Params.Owner = this;
		Params.Instigator = this;
		Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
		EnemyWeapon = World->SpawnActor<ASRWeaponBase>(ASRWeaponBase::StaticClass(), GetActorTransform(), Params);
		if (EnemyWeapon)
		{
			EnemyWeapon->SetReplicates(false);
			EnemyWeapon->ConfigureFromCatalog(FName(Info.WeaponId));
		}
	}
	else if (EnemyWeapon->GetCatalogWeaponId() != FName(Info.WeaponId))
	{
		EnemyWeapon->ConfigureFromCatalog(FName(Info.WeaponId));
	}
	if (EnemyWeapon)
	{
		EnemyWeapon->SetEquippedByEnemy(this);
	}
}

UAnimSequence* ASREnemyCharacter::ResolveEnemyAnimation(const FName& ClipKey)
{
	if (const TObjectPtr<UAnimSequence>* Cached = EnemyAnimationCache.Find(ClipKey))
	{
		return Cached->Get();
	}
	if (MissingEnemyAnimations.Contains(ClipKey))
	{
		return nullptr;
	}
	const FString Path = FString::Printf(TEXT("/Game/Animations/Enemies/AS_%s.AS_%s"), *ClipKey.ToString(), *ClipKey.ToString());
	UAnimSequence* Sequence = LoadObject<UAnimSequence>(nullptr, *Path);
	if (!Sequence || !Sequence->GetSkeleton())
	{
		MissingEnemyAnimations.Add(ClipKey);
		UE_LOG(LogAetherwakeEmpires, Warning,
			TEXT("[EnemyAnim] Clip %s is missing or has no skeleton; keeping the current pose."), *Path);
		return nullptr;
	}
	EnemyAnimationCache.Add(ClipKey, Sequence);
	return Sequence;
}

void ASREnemyCharacter::UpdateEnemyAnimation(float DeltaSeconds)
{
	if (!IsAlive() || bAnimationHeldForCapture || !HasRiggedEnemyMesh() || !EnemySkeletalMesh)
	{
		return;
	}
	USkeletalMesh* SkinnedMesh = EnemySkeletalMesh->GetSkeletalMeshAsset();
	USkeleton* MeshSkeleton = SkinnedMesh ? SkinnedMesh->GetSkeleton() : nullptr;
	if (!MeshSkeleton)
	{
		return;
	}

	const float Speed2D = GetVelocity().Size2D();
	bool bCombatAction;
	bool bAnimReloading;
	bool bAnimInCover;
	if (HasAuthority())
	{
		bCombatAction = CurrentTargetActor.IsValid() || CurrentActionId == TEXT("attack")
			|| CurrentActionId == TEXT("suppress") || CurrentActionId == TEXT("advance");
		bAnimReloading = bReloading;
		bAnimInCover = bInCover;
		ReplicatedEnemyAnimState = static_cast<uint8>((bCombatAction ? 1 : 0) | (bAnimReloading ? 2 : 0) | (bAnimInCover ? 4 : 0));
	}
	else
	{
		bCombatAction = (ReplicatedEnemyAnimState & 1) != 0;
		bAnimReloading = (ReplicatedEnemyAnimState & 2) != 0;
		bAnimInCover = (ReplicatedEnemyAnimState & 4) != 0;
	}
	FString State;
	FString ClipKey;
	if (bAnimReloading)
	{
		State = TEXT("Reload");
		ClipKey = TEXT("Cautious_Crouch_Walk_Backward_inplace");
	}
	else if (bAnimInCover)
	{
		State = TEXT("Cover");
		ClipKey = TEXT("Crouch_and_Step_Back");
	}
	else if (Speed2D > 240.0f)
	{
		State = TEXT("Run");
		ClipKey = TEXT("Rifle_Charge_inplace");
	}
	else if (Speed2D > 18.0f)
	{
		State = TEXT("Walk");
		ClipKey = bCombatAction ? TEXT("Walk_Forward_While_Shooting_inplace") : TEXT("Walk_Fight_Forward_inplace");
	}
	else if (bCombatAction)
	{
		State = TEXT("Combat");
		ClipKey = TEXT("Combat_Stance");
	}
	else
	{
		State = TEXT("Idle");
		ClipKey = TEXT("Idle");
	}

	const FString AssetName = FString::Printf(TEXT("AS_%s"), *ClipKey);
	if (ActiveEnemyAnimation && ActiveEnemyAnimationName == AssetName
		&& EnemySkeletalMesh->GetAnimationMode() == EAnimationMode::AnimationSingleNode
		&& EnemySkeletalMesh->IsPlaying())
	{
		EnemyAnimationStateName = State;
		return;
	}
	UAnimSequence* Sequence = ResolveEnemyAnimation(FName(*ClipKey));
	if (!Sequence || Sequence->GetSkeleton() != MeshSkeleton)
	{
		return;
	}
	EnemySkeletalMesh->SetAnimationMode(EAnimationMode::AnimationSingleNode);
	EnemySkeletalMesh->PlayAnimation(Sequence, true);
	if (UAnimInstance* AnimInstance = EnemySkeletalMesh->GetAnimInstance())
	{
		AnimInstance->SetRootMotionMode(ERootMotionMode::IgnoreRootMotion);
	}
	EnemySkeletalMesh->SetPlayRate(1.0f);
	ActiveEnemyAnimation = Sequence;
	ActiveEnemyAnimationName = AssetName;
	EnemyAnimationStateName = State;
	LastEnemyAnimationChangeTime = GetWorld() ? GetWorld()->GetTimeSeconds() : 0.0f;
	++EnemyAnimationChangeCount;
	UE_LOG(LogAetherwakeEmpires, Log, TEXT("[EnemyAnim] %s plays %s state=%s length=%.3f change=%d."),
		*GetName(), *AssetName, *State, Sequence->GetPlayLength(), EnemyAnimationChangeCount);
}

float ASREnemyCharacter::GetArmorDamageResistance() const
{
	const float SafeConstant = FMath::Max(1.0f, ArmorConstant);
	return FMath::Clamp(Armor / (Armor + SafeConstant), 0.0f, 0.85f);
}

float ASREnemyCharacter::GetEffectiveHealth() const
{
	return MaxHealth / FMath::Max(0.01f, 1.0f - GetArmorDamageResistance());
}

void ASREnemyCharacter::SetUtilityProfile(USRUtilityProfile* NewProfile)
{
	UtilityProfile = NewProfile;
	if (UtilityBrain)
	{
		UtilityBrain->Profile = NewProfile;
	}
}

void ASREnemyCharacter::ApplyDifficultyMode(ESRDifficultyMode NewMode)
{
	ApplyDifficultyProfile(USRDifficultySettings::Get().GetProfile(NewMode));
}

void ASREnemyCharacter::ApplyDifficultyProfile(const FSRDifficultyProfile& Profile)
{
	ActiveDifficultyProfile = Profile;
	AppliedDifficulty = Profile.Mode;
	bDifficultyApplied = true;
	RefreshCombatStats();
}

void ASREnemyCharacter::ApplyCoopScaling(int32 PlayerCount)
{
	const int32 MaxPlayers = FMath::Max(1, USRDifficultySettings::Get().CoopMaxPlayers);
	const int32 NewCount = FMath::Clamp(PlayerCount, 1, MaxPlayers);
	if (bStatsInitialized && NewCount == AppliedCoopPlayers)
	{
		return;
	}
	AppliedCoopPlayers = NewCount;
	RefreshCombatStats();
}

void ASREnemyCharacter::SetEncounterSpawner(ASRAlienWaveSpawner* InSpawner)
{
	EncounterSpawner = InSpawner;
}

ASRAlienWaveSpawner* ASREnemyCharacter::GetEncounterSpawner() const
{
	return EncounterSpawner.Get();
}

void ASREnemyCharacter::ApplyArchetypeProfile(ESREnemyArchetype Archetype)
{
	const FSREnemyArchetypeProfile Profile = GetArchetypeProfile(Archetype);
	BaseHealth = Profile.Health;
	BaseArmor = Profile.Armor;
	BaseDamage = Profile.Damage;
	BaseAimErrorDegrees = Profile.AimErrorDegrees;
	BaseMoveSpeed = Profile.MoveSpeed;
	BaseDecisionInterval = Profile.DecisionInterval;
	BaseAwarenessRange = Profile.AwarenessRange;
	BaseHearingRange = Profile.HearingRange;
	MagazineSize = Profile.MagazineSize;
	ReloadTime = Profile.ReloadTime;
	FireInterval = Profile.FireInterval;
	if (IsAlive())
	{
		CurrentAmmo = MagazineSize;
		bReloading = false;
	}
	BossPhase = GetBossPhaseForHealth(Archetype, 1.0f);
	ActiveBossAbility = ESRBossAbility::None;
	LastBossAbility = ESRBossAbility::None;
	bBossShockwaveWarningActive = false;
	BossShockwaveWarningRemaining = 0.0f;
	BossShockwaveImpactTime = 0.0f;
	bBossAcidWarningActive = false;
	BossAcidWarningRemaining = 0.0f;
	BossAcidTargetLocation = FVector::ZeroVector;
	BossAcidWarningRadius = 0.0f;
	UpdateBossWarningCueVisuals();
	BossSummonedAdds.Reset();
	BossVolleyShotsRemaining = 0;
	BossPhaseTransitionCount = 0;
	BossAbilityUseCount = 0;
	BossSummonedCount = 0;
	NextBossAbilityTime = 0.0f;
	NextBossVolleyShotTime = 0.0f;
	BossFightStartTime = -1.0f;
	BossFightPlayerStats.Reset();
	BossFightPlayerLegacyIds.Reset();
	BossAdaptedPlayerId.Reset();
	ApplyBossMemoryProfile(Archetype);
	RefreshCombatStats();
}

void ASREnemyCharacter::SetCombatTarget(AActor* NewTarget)
{
	CurrentTargetActor = NewTarget;
	UpdateBossMemoryForTarget();
}

void ASREnemyCharacter::OnRep_BossPhase()
{
	UE_LOG(LogAetherwakeEmpires, Log, TEXT("[Boss] %s replicated phase %s."),
		*GetName(), *UEnum::GetValueAsString(BossPhase));
}

void ASREnemyCharacter::OnRep_BossShockwaveWarning()
{
	if (bBossShockwaveWarningActive)
	{
		UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[Boss] %s client received the Shockwave warning cue."), *GetName());
	}
}

void ASREnemyCharacter::RefreshBossPhase()
{
	if (!HasAuthority() || !IsBossEnemy())
	{
		return;
	}
	const ESRBossPhase NewPhase = IsAlive()
		? GetBossPhaseForHealth(EnemyArchetype, MaxHealth > 0.0f ? Health / MaxHealth : 0.0f)
		: ESRBossPhase::None;
	if (NewPhase == BossPhase)
	{
		return;
	}
	const ESRBossPhase PreviousPhase = BossPhase;
	BossPhase = NewPhase;
	if (BossPhase == ESRBossPhase::None)
	{
		BossVolleyShotsRemaining = 0;
		bBossShockwaveWarningActive = false;
		BossShockwaveWarningRemaining = 0.0f;
		BossShockwaveImpactTime = 0.0f;
		bBossAcidWarningActive = false;
		BossAcidWarningRemaining = 0.0f;
		BossAcidWarningRadius = 0.0f;
		ActiveBossAbility = ESRBossAbility::None;
		UpdateBossWarningCueVisuals();
		ForceNetUpdate();
		return;
	}
	++BossPhaseTransitionCount;
	const FSRBossPhaseProfile PhaseProfile = GetBossPhaseProfile(EnemyArchetype, BossPhase);
	RefreshCombatStats();
	const float Now = GetWorld() ? GetWorld()->GetTimeSeconds() : 0.0f;
	NextBossAbilityTime = Now + 0.75f;
	if (PhaseProfile.AddSpawnCount > 0)
	{
		SpawnBossAdds(PhaseProfile.AddSpawnCount);
	}
	ForceNetUpdate();
	UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[Boss] %s phase %s -> %s at health %.0f/%.0f (adds %d, damage %.1f, speed %.0f)."),
		*GetName(), *UEnum::GetValueAsString(PreviousPhase), *UEnum::GetValueAsString(BossPhase),
		Health, MaxHealth, PhaseProfile.AddSpawnCount, AttackDamage,
		GetCharacterMovement() ? GetCharacterMovement()->MaxWalkSpeed : 0.0f);
}

ESRBossAbility ASREnemyCharacter::SelectBossAbility(ESREnemyArchetype Archetype, ESRBossPhase Phase, ESRBossAbility LastAbility,
	float TargetDistance, ESRBossFightTactic PreferredTactic, float ShockwaveRadius)
{
	const FSRBossPhaseProfile PhaseProfile = GetBossPhaseProfile(Archetype, Phase);
	if (Archetype == ESREnemyArchetype::AlienMiniBoss)
	{
		// MiniBoss alternates Acid Pool to flush players from cover with a follow-up Volley.
		const bool bUseAcid = PhaseProfile.bUnlocksAcidPool
			&& LastAbility != ESRBossAbility::AcidPool
			&& (TargetDistance <= 1500.0f || PreferredTactic == ESRBossFightTactic::CoverFire);
		if (bUseAcid)
		{
			return ESRBossAbility::AcidPool;
		}
		return PhaseProfile.bUnlocksVolley ? ESRBossAbility::Volley : ESRBossAbility::None;
	}
	if (PhaseProfile.bUnlocksShockwave && TargetDistance <= FMath::Max(50.0f, ShockwaveRadius))
	{
		return ESRBossAbility::Shockwave;
	}
	return PhaseProfile.bUnlocksVolley ? ESRBossAbility::Volley : ESRBossAbility::None;
}

bool ASREnemyCharacter::TryUseBossAbility(ESRBossAbility Ability, bool bIgnoreCooldown)
{
	if (!HasAuthority() || !IsAlive() || !IsBossEnemy() || Ability == ESRBossAbility::None
		|| BossPhase == ESRBossPhase::None || bBossShockwaveWarningActive || bBossAcidWarningActive)
	{
		return false;
	}
	UpdateBossMemoryForTarget();
	const FSRBossPhaseProfile PhaseProfile = GetBossPhaseProfile(EnemyArchetype, BossPhase);
	if (Ability == ESRBossAbility::Volley && !PhaseProfile.bUnlocksVolley)
	{
		return false;
	}
	if (Ability == ESRBossAbility::Shockwave && !PhaseProfile.bUnlocksShockwave)
	{
		return false;
	}
	if (Ability == ESRBossAbility::DeployDrones && PhaseProfile.AddSpawnCount <= 0)
	{
		return false;
	}
	if (Ability == ESRBossAbility::AcidPool && !PhaseProfile.bUnlocksAcidPool)
	{
		return false;
	}
	const float Now = GetWorld() ? GetWorld()->GetTimeSeconds() : 0.0f;
	if (!bIgnoreCooldown && Now < NextBossAbilityTime)
	{
		return false;
	}
	if (Ability != ESRBossAbility::Volley)
	{
		BossVolleyShotsRemaining = 0;
		if (ActiveBossAbility == ESRBossAbility::Volley)
		{
			ActiveBossAbility = ESRBossAbility::None;
		}
	}

	switch (Ability)
	{
	case ESRBossAbility::Volley:
	{
		int32 VolleyShots = 2;
		if (EnemyArchetype == ESREnemyArchetype::AlienBoss)
		{
			VolleyShots = BossPhase == ESRBossPhase::Phase3 ? 4 : 3;
		}
		else if (EnemyArchetype == ESREnemyArchetype::AlienMiniBoss)
		{
			VolleyShots = BossPhase == ESRBossPhase::Phase2 ? 3 : 2;
		}
		ActiveBossAbility = ESRBossAbility::Volley;
		BossVolleyShotsRemaining = VolleyShots;
		NextBossVolleyShotTime = Now;
		if (IsValid(CurrentTargetActor.Get()) && CurrentAmmo > 0 && !bReloading && Now >= NextShotTime)
		{
			const int32 ShotsBefore = ShotsFired;
			UpdateShooting(Now);
			if (ShotsFired > ShotsBefore)
			{
				--BossVolleyShotsRemaining;
			}
		}
		if (BossVolleyShotsRemaining <= 0)
		{
			ActiveBossAbility = ESRBossAbility::None;
		}
		NextBossVolleyShotTime = Now + FMath::Max(0.02f, BossVolleyInterval);
		break;
	}
	case ESRBossAbility::Shockwave:
	{
		const float WarningTime = FMath::Max(0.0f, BossShockwaveWarningTime);
		ActiveBossAbility = ESRBossAbility::Shockwave;
		BossShockwaveImpactTime = Now + WarningTime;
		bBossShockwaveWarningActive = true;
		BossShockwaveWarningRemaining = WarningTime;
		ForceNetUpdate();
		UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[Boss] %s Shockwave warning started: impact in %.2f s."),
			*GetName(), WarningTime);
		if (WarningTime <= 0.0f)
		{
			CompleteBossShockwaveWarning();
		}
		break;
	}
	case ESRBossAbility::AcidPool:
	{
		AActor* Target = CurrentTargetActor.Get();
		const FVector TargetLocation = IsValid(Target)
			? Target->GetActorLocation()
			: GetActorLocation() + GetActorForwardVector() * 400.0f;
		const float WarningTime = FMath::Max(0.0f, BossAcidWarningTime);
		ActiveBossAbility = ESRBossAbility::AcidPool;
		BossAcidTargetLocation = TargetLocation;
		BossAcidImpactTime = Now + WarningTime;
		bBossAcidWarningActive = true;
		BossAcidWarningRemaining = WarningTime;
		BossAcidWarningRadius = FMath::Max(50.0f, BossAcidRadius * BossAdaptationRadiusScale);
		UpdateBossWarningCueVisuals();
		ForceNetUpdate();
		UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[Boss] %s Acid Pool warning started at %s: impact in %.2f s."),
			*GetName(), *TargetLocation.ToCompactString(), WarningTime);
		if (WarningTime <= 0.0f)
		{
			CompleteBossAcidWarning();
		}
		break;
	}
	case ESRBossAbility::DeployDrones:
		ActiveBossAbility = ESRBossAbility::DeployDrones;
		SpawnBossAdds(FMath::Max(1, PhaseProfile.AddSpawnCount));
		ActiveBossAbility = ESRBossAbility::None;
		break;
	default:
		return false;
	}

	LastBossAbility = Ability;
	++BossAbilityUseCount;
	const float Cooldown = FMath::Max(0.5f, PhaseProfile.AbilityCooldown * BossAdaptationCooldownScale);
	NextBossAbilityTime = Now + Cooldown;
	ForceNetUpdate();
	UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[Boss] %s used %s in %s (volley remaining %d, cooldown %.1f s, adaptation %.2f)."),
		*GetName(), *UEnum::GetValueAsString(Ability), *UEnum::GetValueAsString(BossPhase),
		BossVolleyShotsRemaining, Cooldown, BossAdaptationCooldownScale);
	return true;
}

bool ASREnemyCharacter::CompleteBossShockwaveWarning()
{
	if (!HasAuthority() || !bBossShockwaveWarningActive)
	{
		return false;
	}
	bBossShockwaveWarningActive = false;
	BossShockwaveWarningRemaining = 0.0f;
	ActiveBossAbility = ESRBossAbility::None;
	ForceNetUpdate();
	ApplyBossShockwaveDamage();
	return true;
}

void ASREnemyCharacter::UpdateBossAbilities(float Now)
{
	if (!HasAuthority() || !IsAlive() || !IsBossEnemy() || BossPhase == ESRBossPhase::None)
	{
		return;
	}
	UpdateBossMemoryForTarget();
	if (bBossAcidWarningActive)
	{
		BossAcidWarningRemaining = FMath::Max(0.0f, BossAcidImpactTime - Now);
		ForceNetUpdate();
		if (Now >= BossAcidImpactTime)
		{
			CompleteBossAcidWarning();
		}
		return;
	}
	if (bBossShockwaveWarningActive)
	{
		BossShockwaveWarningRemaining = FMath::Max(0.0f, BossShockwaveImpactTime - Now);
		ForceNetUpdate();
		if (Now >= BossShockwaveImpactTime)
		{
			CompleteBossShockwaveWarning();
		}
		return;
	}
	if (BossVolleyShotsRemaining > 0)
	{
		AActor* Target = CurrentTargetActor.Get();
		if (!IsValid(Target) || bReloading || CurrentAmmo <= 0)
		{
			BossVolleyShotsRemaining = 0;
			if (ActiveBossAbility == ESRBossAbility::Volley)
			{
				ActiveBossAbility = ESRBossAbility::None;
			}
			return;
		}
		if (Now < NextBossVolleyShotTime)
		{
			return;
		}
		const float MaxRange = UtilityBrain ? FMath::Max(500.0f, UtilityBrain->Context.MaxRange) : BaseAwarenessRange;
		if (FVector::Dist(GetActorLocation(), Target->GetActorLocation()) > MaxRange)
		{
			return;
		}
		NextShotTime = FMath::Min(NextShotTime, Now);
		const int32 ShotsBefore = ShotsFired;
		UpdateShooting(Now);
		if (ShotsFired > ShotsBefore)
		{
			--BossVolleyShotsRemaining;
		}
		NextBossVolleyShotTime = Now + FMath::Max(0.02f, BossVolleyInterval);
		if (BossVolleyShotsRemaining <= 0 && ActiveBossAbility == ESRBossAbility::Volley)
		{
			ActiveBossAbility = ESRBossAbility::None;
		}
		return;
	}
	if (Now < NextBossAbilityTime || Now < NextShotTime)
	{
		return;
	}
	AActor* Target = CurrentTargetActor.Get();
	if (!IsValid(Target))
	{
		return;
	}
	const float Distance = FVector::Dist2D(GetActorLocation(), Target->GetActorLocation());
	const ESRBossAbility NextAbility = SelectBossAbility(EnemyArchetype, BossPhase, LastBossAbility, Distance,
		BossPreferredTactic, BossShockwaveRadius * BossAdaptationRadiusScale);
	if (NextAbility != ESRBossAbility::None)
	{
		TryUseBossAbility(NextAbility, false);
	}
}

bool ASREnemyCharacter::FindSafeSpawnSpotNear(const UWorld* World, const FVector& AroundLocation, float BaseYaw,
	TArrayView<const float> Distances, float Radius, float HalfHeight, const AActor* IgnoreActor, FVector& OutLocation)
{
	if (!World)
	{
		return false;
	}
	const AActor* Ignored = IgnoreActor ? IgnoreActor : World->GetWorldSettings();
	const FVector Origin = AroundLocation;
	const float FloorZ = Origin.Z - HalfHeight;
	static const float YawSteps[] = { 0.0f, 45.0f, -45.0f, 90.0f, -90.0f, 135.0f, -135.0f, 180.0f };

	for (const float Distance : Distances)
	{
		for (const float YawStep : YawSteps)
		{
			const FVector Direction = FRotator(0.0f, BaseYaw + YawStep, 0.0f).Vector().GetSafeNormal2D();
			const FVector FloorStart = Origin + Direction * Distance + FVector(0.0f, 0.0f, HalfHeight + 80.0f);
			const FVector FloorEnd = FloorStart - FVector(0.0f, 0.0f, HalfHeight + 380.0f);
			FHitResult FloorHit;
			FCollisionQueryParams FloorParams(SCENE_QUERY_STAT(SRSpawnSafeFloor), false, Ignored);
			if (!World->LineTraceSingleByChannel(FloorHit, FloorStart, FloorEnd, ECC_Visibility, FloorParams))
			{
				continue;
			}
			// Keep the spawn on the same floor level so it does not land on a ledge or drop.
			if (FMath::Abs(FloorHit.ImpactPoint.Z - FloorZ) > 80.0f)
			{
				continue;
			}
			const FVector Candidate(FloorHit.ImpactPoint.X, FloorHit.ImpactPoint.Y,
				FloorHit.ImpactPoint.Z + HalfHeight + 2.0f);

			FCollisionQueryParams ClearParams(SCENE_QUERY_STAT(SRSpawnSafeClear), false, Ignored);
			for (TActorIterator<APawn> It(World); It; ++It)
			{
				ClearParams.AddIgnoredActor(*It);
			}
			FHitResult PathHit;
			if (World->LineTraceSingleByChannel(PathHit, Origin + FVector(0.0f, 0.0f, 35.0f),
				Candidate + FVector(0.0f, 0.0f, 35.0f), ECC_Visibility, ClearParams))
			{
				continue;
			}
			const FCollisionShape Shape = FCollisionShape::MakeCapsule(Radius, HalfHeight);
			FCollisionQueryParams OverlapParams(SCENE_QUERY_STAT(SRSpawnSafeOverlap), false, Ignored);
			if (World->OverlapBlockingTestByChannel(Candidate, FQuat::Identity, ECC_Visibility, Shape, OverlapParams))
			{
				continue;
			}

			// Marine capsules do not block Visibility, so check every pawn for clearance too.
			bool bNearOtherPawn = false;
			for (TActorIterator<APawn> PawnIt(World); PawnIt; ++PawnIt)
			{
				APawn* OtherPawn = *PawnIt;
				if (!IsValid(OtherPawn) || OtherPawn == IgnoreActor || OtherPawn->IsHidden())
				{
					continue;
				}
				const float Clearance = Radius + OtherPawn->GetSimpleCollisionRadius() + 25.0f;
				if (FVector::Dist2D(OtherPawn->GetActorLocation(), Candidate) < Clearance)
				{
					bNearOtherPawn = true;
					break;
				}
			}
			if (bNearOtherPawn)
			{
				continue;
			}

			bool bNearOtherEnemy = false;
			for (TActorIterator<ASREnemyCharacter> EnemyIt(World); EnemyIt; ++EnemyIt)
			{
				const ASREnemyCharacter* Existing = *EnemyIt;
				if (!IsValid(Existing) || Existing == IgnoreActor || !Existing->IsAlive())
				{
					continue;
				}
				if (FVector::Dist2D(Existing->GetActorLocation(), Candidate) < 130.0f)
				{
					bNearOtherEnemy = true;
					break;
				}
			}
			if (bNearOtherEnemy)
			{
				continue;
			}

			OutLocation = Candidate;
			return true;
		}
	}
	return false;
}

bool ASREnemyCharacter::FindBossAddSpawnLocation(int32 Index, int32 Count, FVector& OutLocation) const
{
	UWorld* World = GetWorld();
	const UCapsuleComponent* Capsule = GetCapsuleComponent();
	if (!World || !Capsule)
	{
		return false;
	}
	static const float Distances[] = { 220.0f, 300.0f, 380.0f, 460.0f };
	const float BaseYaw = (Count > 0 ? 360.0f / static_cast<float>(Count) : 0.0f) * Index + 45.0f;
	return FindSafeSpawnSpotNear(World, GetActorLocation(), BaseYaw, MakeArrayView(Distances),
		Capsule->GetScaledCapsuleRadius(), Capsule->GetScaledCapsuleHalfHeight(), this, OutLocation);
}

void ASREnemyCharacter::ClearBossAdds()
{
	if (!HasAuthority())
	{
		BossSummonedAdds.Reset();
		return;
	}
	int32 Cleared = 0;
	for (const TWeakObjectPtr<ASREnemyCharacter>& AddPtr : BossSummonedAdds)
	{
		ASREnemyCharacter* Add = AddPtr.Get();
		if (IsValid(Add) && Add->IsAlive())
		{
			const float ArmorFactor = FMath::Max(0.05f, 1.0f - Add->GetArmorDamageResistance());
			Add->TakeDamage((Add->GetMaxHealth() + 1000.0f) / ArmorFactor, FDamageEvent(), GetController(), this);
			++Cleared;
		}
	}
	BossSummonedAdds.Reset();
	if (Cleared > 0)
	{
		UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[Boss] %s cleared %d Drone add(s) on death."), *GetName(), Cleared);
	}
}

void ASREnemyCharacter::SpawnBossAdds(int32 Count)
{
	UWorld* World = GetWorld();
	if (!World || !HasAuthority() || Count <= 0)
	{
		return;
	}
	constexpr int32 MaxSummonedAdds = 12;
	const int32 DesiredCount = FMath::Max(1, Count);
	const int32 SpawnCount = FMath::Min(DesiredCount, FMath::Max(0, MaxSummonedAdds - BossSummonedCount));
	for (int32 Index = 0; Index < SpawnCount; ++Index)
	{
		FVector SpawnLocation = FVector::ZeroVector;
		if (!FindBossAddSpawnLocation(Index, DesiredCount, SpawnLocation))
		{
			UE_LOG(LogAetherwakeEmpires, Warning,
				TEXT("[Boss] %s skipped Drone add %d/%d: no safe spot near %s."),
				*GetName(), Index + 1, DesiredCount, *GetActorLocation().ToCompactString());
			continue;
		}
		FActorSpawnParameters Params;
		Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AdjustIfPossibleButAlwaysSpawn;
		ASREnemyCharacter* Add = World->SpawnActor<ASREnemyCharacter>(
			ASREnemyCharacter::StaticClass(), SpawnLocation, GetActorRotation(), Params);
		if (!Add)
		{
			continue;
		}
		Add->SetEnemyArchetype(ESREnemyArchetype::AlienDrone);
		Add->ApplyDifficultyMode(AppliedDifficulty);
		Add->ApplyCoopScaling(AppliedCoopPlayers);
		Add->SetEncounterSpawner(EncounterSpawner.Get());
		Add->DelayAttack(0.75f);
		BossSummonedAdds.Add(Add);
		++BossSummonedCount;
		UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[Boss] %s deployed Drone add %s at safe spot %s (%.0f cm from boss)."),
			*GetName(), *Add->GetName(), *SpawnLocation.ToCompactString(),
			FVector::Dist2D(SpawnLocation, GetActorLocation()));
	}
}

void ASREnemyCharacter::ApplyBossShockwaveDamage()
{
	UWorld* World = GetWorld();
	if (!World || !HasAuthority())
	{
		return;
	}
	const float Radius = FMath::Max(50.0f, BossShockwaveRadius * BossAdaptationRadiusScale);
	const float Damage = FMath::Max(1.0f, AttackDamage * 75.0f / 100.0f);
	const FVector Origin = GetActorLocation();
	// The shockwave travels through open space only. Walls, cover and closed doors stop it;
	// pawns do not, so other enemies between the boss and a Marine do not shield the Marine.
	auto HasClearShockwavePath = [this, World, &Origin](const AActor* Target) -> bool
	{
		if (!IsValid(Target))
		{
			return false;
		}
		FCollisionQueryParams Params(SCENE_QUERY_STAT(SRBossShockwaveTrace), false, this);
		Params.AddIgnoredActor(Target);
		for (TActorIterator<APawn> It(World); It; ++It)
		{
			Params.AddIgnoredActor(*It);
		}
		FHitResult Hit;
		if (World->LineTraceSingleByChannel(Hit, Origin, Target->GetActorLocation(), ECC_Visibility, Params))
		{
			return false;
		}
		// Also trace low so short cover (about 90 cm) stops the shockwave.
		const float FeetZ = Origin.Z - (GetCapsuleComponent() ? GetCapsuleComponent()->GetScaledCapsuleHalfHeight() : 0.0f);
		const float LowZ = FeetZ + 45.0f;
		const FVector TargetLocation = Target->GetActorLocation();
		const FVector LowOrigin(Origin.X, Origin.Y, LowZ);
		const FVector LowTarget(TargetLocation.X, TargetLocation.Y, LowZ);
		return !World->LineTraceSingleByChannel(Hit, LowOrigin, LowTarget, ECC_Visibility, Params);
	};
	if (SRFactionsAreHostile(GetFaction(), ESRFaction::Marines))
	{
		for (TActorIterator<ASRMarineCharacter> It(World); It; ++It)
		{
			ASRMarineCharacter* Marine = *It;
			if (IsValid(Marine) && Marine->IsAlive() && FVector::Dist2D(Origin, Marine->GetActorLocation()) <= Radius)
			{
				if (!HasClearShockwavePath(Marine))
				{
					UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[Boss] shockwave blocked by cover for %s."), *Marine->GetName());
					continue;
				}
				UGameplayStatics::ApplyDamage(Marine, Damage, GetController(), this, nullptr);
				UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[Boss] shockwave hit %s for %.1f damage."),
					*Marine->GetName(), Damage);
			}
		}
	}
	for (TActorIterator<ASREnemyCharacter> It(World); It; ++It)
	{
		ASREnemyCharacter* Other = *It;
		if (Other != this && IsValid(Other) && Other->IsAlive()
			&& SRFactionsAreHostile(GetFaction(), Other->GetFaction())
			&& FVector::Dist2D(Origin, Other->GetActorLocation()) <= Radius
			&& HasClearShockwavePath(Other))
		{
			UGameplayStatics::ApplyDamage(Other, Damage, GetController(), this, nullptr);
		}
	}
}

bool ASREnemyCharacter::CompleteBossAcidWarning()
{
	if (!HasAuthority() || !bBossAcidWarningActive)
	{
		return false;
	}
	bBossAcidWarningActive = false;
	BossAcidWarningRemaining = 0.0f;
	BossAcidWarningRadius = 0.0f;
	ActiveBossAbility = ESRBossAbility::None;
	UpdateBossWarningCueVisuals();
	ForceNetUpdate();
	ApplyBossAcidDamage();
	return true;
}

void ASREnemyCharacter::UpdateBossWarningCueVisuals()
{
	if (!AcidWarningCueMesh)
	{
		return;
	}
	const bool bShowCue = IsAlive() && bBossAcidWarningActive;
	AcidWarningCueMesh->SetVisibility(bShowCue, true);
	bBossAcidWarningCueVisible = bShowCue;
	if (!bShowCue)
	{
		BossAcidWarningCueLocation = FVector::ZeroVector;
		BossAcidWarningCueRadius = 0.0f;
		return;
	}
	UWorld* World = GetWorld();
	const float Radius = BossAcidWarningRadius > 0.0f
		? BossAcidWarningRadius
		: FMath::Max(50.0f, BossAcidRadius * BossAdaptationRadiusScale);
	FVector CueLocation = BossAcidTargetLocation;
	bool bFoundGround = false;
	if (World)
	{
		const FVector TraceStart = BossAcidTargetLocation + FVector(0.0f, 0.0f, 50.0f);
		const FVector TraceEnd = BossAcidTargetLocation - FVector(0.0f, 0.0f, 1000.0f);
		FCollisionQueryParams Params(SCENE_QUERY_STAT(SRAcidWarningGround), false, this);
		FHitResult Hit;
		if (World->LineTraceSingleByChannel(Hit, TraceStart, TraceEnd, ECC_Visibility, Params))
		{
			CueLocation.Z = Hit.ImpactPoint.Z + 2.0f;
			bFoundGround = true;
		}
	}
	if (!bFoundGround)
	{
		CueLocation.Z = BossAcidTargetLocation.Z - 94.0f;
	}
	const float ScaleXY = Radius / 50.0f;
	AcidWarningCueMesh->SetWorldLocation(CueLocation, false, nullptr, ETeleportType::TeleportPhysics);
	AcidWarningCueMesh->SetWorldRotation(FRotator::ZeroRotator);
	AcidWarningCueMesh->SetWorldScale3D(FVector(ScaleXY, ScaleXY, 0.025f));
	BossAcidWarningCueLocation = CueLocation;
	BossAcidWarningCueRadius = Radius;
	if (AcidWarningCueMaterial)
	{
		const float Time = World ? World->GetRealTimeSeconds() : 0.0f;
		const float Pulse = 0.55f + 0.45f * FMath::Abs(FMath::Sin(Time * 12.0f));
		// Unlit translucent green keeps the pool readable and green under bright room light.
		// Alpha supplies the fixed 0.75 opacity used by M_SR_AcidWarning.
		AcidWarningCueMaterial->SetVectorParameterValue(TEXT("Color"),
			FLinearColor(0.02f * Pulse, 0.50f * Pulse, 0.02f * Pulse, 0.75f));
	}
}

void ASREnemyCharacter::ApplyBossAcidDamage()
{
	UWorld* World = GetWorld();
	if (!World || !HasAuthority() || !SRFactionsAreHostile(GetFaction(), ESRFaction::Marines))
	{
		return;
	}
	// Acid Pool is an area attack: it does not need a clear line and catches players behind cover.
	const float Radius = FMath::Max(50.0f, BossAcidRadius * BossAdaptationRadiusScale);
	const float Damage = FMath::Max(1.0f, AttackDamage * 65.0f / 100.0f);
	for (TActorIterator<ASRMarineCharacter> It(World); It; ++It)
	{
		ASRMarineCharacter* Marine = *It;
		if (IsValid(Marine) && Marine->IsAlive()
			&& FVector::Dist2D(BossAcidTargetLocation, Marine->GetActorLocation()) <= Radius)
		{
			UGameplayStatics::ApplyDamage(Marine, Damage, GetController(), this, nullptr);
			UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[Boss] acid pool hit %s for %.1f damage."),
				*Marine->GetName(), Damage);
		}
	}
}

ASRMarineCharacter* ASREnemyCharacter::ResolvePlayerAttacker(const AController* EventInstigator, const AActor* DamageCauser) const
{
	if (const APawn* InstigatorPawn = EventInstigator ? EventInstigator->GetPawn() : nullptr)
	{
		if (ASRMarineCharacter* Marine = Cast<ASRMarineCharacter>(const_cast<APawn*>(InstigatorPawn)))
		{
			return Marine;
		}
	}
	if (const ASRMarineCharacter* Marine = Cast<ASRMarineCharacter>(DamageCauser))
	{
		return const_cast<ASRMarineCharacter*>(Marine);
	}
	if (const AActor* CauserOwner = DamageCauser ? DamageCauser->GetOwner() : nullptr)
	{
		return Cast<ASRMarineCharacter>(const_cast<AActor*>(CauserOwner));
	}
	return nullptr;
}

void ASREnemyCharacter::ApplyBossMemoryProfile(ESREnemyArchetype Archetype)
{
	BossFightMemory = FSRBossFightMemory();
	BossPreferredTactic = ESRBossFightTactic::None;
	BossMemoryDefeats = 0;
	BossAdaptedPlayerId.Reset();
	BossAdaptationCooldownScale = 1.0f;
	BossAdaptationDamageScale = 1.0f;
	BossAdaptationAccuracyScale = 1.0f;
	BossAdaptationMoveSpeedScale = 1.0f;
	BossAdaptationRadiusScale = 1.0f;
	if (Archetype != ESREnemyArchetype::AlienMiniBoss && Archetype != ESREnemyArchetype::AlienBoss)
	{
		return;
	}
	const ASRMarineCharacter* TargetMarine = Cast<ASRMarineCharacter>(CurrentTargetActor.Get());
	if (!TargetMarine)
	{
		return;
	}
	BossAdaptedPlayerId = FSRBossMemoryStore::GetPlayerId(TargetMarine);
	BossFightMemory = FSRBossMemoryStore::Get().GetMemory(Archetype, BossAdaptedPlayerId,
		FSRBossMemoryStore::GetLegacyPlayerId(TargetMarine));
	BossMemoryDefeats = BossFightMemory.Defeats;
	BossPreferredTactic = BossFightMemory.GetDominantTactic();
	if (BossMemoryDefeats <= 0)
	{
		return;
	}
	const float Experience = FMath::Clamp(static_cast<float>(BossMemoryDefeats) / 3.0f, 0.0f, 1.0f);
	const float Close = BossFightMemory.GetCloseThreatFraction();
	const float Far = BossFightMemory.GetFarThreatFraction();
	const float Cover = BossFightMemory.GetCoverThreatFraction();
	BossAdaptationCooldownScale = FMath::Clamp(1.0f - 0.12f * Experience - 0.08f * Cover, 0.55f, 1.0f);
	BossAdaptationDamageScale = FMath::Clamp(1.0f + 0.08f * Experience + 0.06f * Close, 1.0f, 1.40f);
	BossAdaptationAccuracyScale = FMath::Clamp(1.0f - 0.10f * Experience - 0.08f * Far, 0.55f, 1.0f);
	BossAdaptationMoveSpeedScale = FMath::Clamp(1.0f + 0.06f * Experience + 0.08f * Close, 1.0f, 1.35f);
	BossAdaptationRadiusScale = FMath::Clamp(1.0f + 0.10f * Experience + 0.12f * Cover, 1.0f, 1.45f);
	if (Archetype == ESREnemyArchetype::AlienMiniBoss)
	{
		// MiniBoss answers cover tactics and close pressure with wider, stronger acid pools.
		BossAdaptationRadiusScale = FMath::Clamp(BossAdaptationRadiusScale + 0.08f * Experience, 1.0f, 1.55f);
	}
	UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[Boss] %s remembers %d defeat(s) by player %s: tactic %s, cooldown x%.2f, damage x%.2f, accuracy x%.2f, speed x%.2f, radius x%.2f."),
		*GetName(), BossMemoryDefeats, *BossAdaptedPlayerId, *UEnum::GetValueAsString(BossPreferredTactic),
		BossAdaptationCooldownScale, BossAdaptationDamageScale, BossAdaptationAccuracyScale,
		BossAdaptationMoveSpeedScale, BossAdaptationRadiusScale);
}

void ASREnemyCharacter::UpdateBossMemoryForTarget()
{
	if (!HasAuthority() || !IsBossEnemy())
	{
		return;
	}
	const ASRMarineCharacter* TargetMarine = Cast<ASRMarineCharacter>(CurrentTargetActor.Get());
	const FString PlayerId = TargetMarine ? FSRBossMemoryStore::GetPlayerId(TargetMarine) : FString();
	if (PlayerId == BossAdaptedPlayerId)
	{
		return;
	}
	ApplyBossMemoryProfile(EnemyArchetype);
	RefreshCombatStats();
}

FString ASREnemyCharacter::GetBossAdaptationSummary() const
{
	return FString::Printf(TEXT("defeats %d tactic %s cooldown x%.2f damage x%.2f accuracy x%.2f speed x%.2f radius x%.2f"),
		BossMemoryDefeats, *UEnum::GetValueAsString(BossPreferredTactic),
		BossAdaptationCooldownScale, BossAdaptationDamageScale, BossAdaptationAccuracyScale,
		BossAdaptationMoveSpeedScale, BossAdaptationRadiusScale);
}

void ASREnemyCharacter::RecordBossFightDefeat()
{
	if (!IsBossEnemy() || BossFightPlayerStats.Num() == 0 || !GetWorld())
	{
		return;
	}
	const float Now = GetWorld()->GetTimeSeconds();
	const float FightSeconds = BossFightStartTime >= 0.0f ? FMath::Max(0.0f, Now - BossFightStartTime) : 0.0f;
	const ASRGameMode* PlayerCountGameMode = GetWorld() ? Cast<ASRGameMode>(GetWorld()->GetAuthGameMode()) : nullptr;
	const int32 ConnectedPlayers = PlayerCountGameMode ? PlayerCountGameMode->CountConnectedPlayers() : 1;
	const int32 PlayerCount = FMath::Max(1, FMath::Max(BossFightPlayerStats.Num(), ConnectedPlayers));
	const ASRMarineCharacter* TargetMarine = Cast<ASRMarineCharacter>(CurrentTargetActor.Get());
	const FString TargetPlayerId = TargetMarine ? FSRBossMemoryStore::GetPlayerId(TargetMarine) : FString();
	FString ChosenPlayerId;
	FSRBossFightMemory ChosenMemory;
	bool bHaveChosen = false;
	for (const TPair<FString, FSRBossFightMemory>& Pair : BossFightPlayerStats)
	{
		const FSRBossFightMemory& Fight = Pair.Value;
		const FString* LegacyPlayerId = BossFightPlayerLegacyIds.Find(Pair.Key);
		const FSRBossFightMemory Updated = FSRBossMemoryStore::Get().RecordDefeat(EnemyArchetype, Pair.Key, PlayerCount,
			FightSeconds, Fight.TotalKillDistance, Fight.TotalDamage, Fight.CloseDamage, Fight.FarDamage, Fight.CoverDamage,
			LegacyPlayerId ? *LegacyPlayerId : FString());
		UE_LOG(LogAetherwakeEmpires, Warning,
			TEXT("[Boss] %s recorded defeat #%d by player %s (%d player(s), %.1f s): tactic %s, damage total %.1f close %.1f far %.1f cover %.1f."),
			*GetName(), Updated.Defeats, *Pair.Key, PlayerCount, FightSeconds, *UEnum::GetValueAsString(Updated.LastTactic),
			Fight.TotalDamage, Fight.CloseDamage, Fight.FarDamage, Fight.CoverDamage);
		if (!bHaveChosen || Pair.Key == TargetPlayerId)
		{
			ChosenPlayerId = Pair.Key;
			ChosenMemory = Updated;
			bHaveChosen = true;
		}
	}
	BossFightMemory = ChosenMemory;
	BossMemoryDefeats = ChosenMemory.Defeats;
	BossPreferredTactic = ChosenMemory.LastTactic;
	BossAdaptedPlayerId = ChosenPlayerId;
	BossFightStartTime = -1.0f;
	BossFightPlayerStats.Reset();
	BossFightPlayerLegacyIds.Reset();
}

void ASREnemyCharacter::RefreshCombatStats()
{
	if (!HasAuthority())
	{
		Health = FMath::Min(Health, MaxHealth);
		return;
	}
	const FSRDifficultyProfile& Profile = ActiveDifficultyProfile;
	const FSRCoopScalingProfile Coop = USRDifficultySettings::Get().GetCoopScaling(AppliedCoopPlayers);
	const FSRBossPhaseProfile BossProfile = GetBossPhaseProfile(EnemyArchetype, BossPhase);
	const float OldMaxHealth = MaxHealth;
	const bool bHadStats = bStatsInitialized;
	const bool bWasDead = bHadStats && Health <= 0.0f;
	const float HealthFraction = bHadStats && OldMaxHealth > 0.0f ? FMath::Clamp(Health / OldMaxHealth, 0.0f, 1.0f) : 1.0f;

	MaxHealth = FMath::Max(1.0f, FMath::RoundToFloat(BaseHealth * FMath::Max(0.1f, Profile.EnemyHealthMultiplier) * Coop.HealthMultiplier));
	Health = bWasDead ? 0.0f : (bHadStats ? FMath::Clamp(HealthFraction * MaxHealth, 1.0f, MaxHealth) : MaxHealth);
	Armor = FMath::Max(0.0f, BaseArmor * Profile.EnemyArmorMultiplier);
	AttackDamage = FMath::Max(0.0f, BaseDamage * Profile.EnemyDamageMultiplier * Coop.DamageMultiplier
		* FMath::Max(0.0f, BossProfile.DamageMultiplier) * BossAdaptationDamageScale);
	AimErrorDegrees = FMath::Max(0.0f, BaseAimErrorDegrees * FMath::Max(0.1f, BossAdaptationAccuracyScale)
		/ FMath::Max(0.1f, Profile.EnemyAccuracyMultiplier));

	if (UCharacterMovementComponent* Move = GetCharacterMovement())
	{
		Move->MaxWalkSpeed = FMath::Max(1.0f, BaseMoveSpeed * Profile.EnemyMoveSpeedMultiplier
			* FMath::Max(0.1f, BossProfile.MoveSpeedMultiplier) * BossAdaptationMoveSpeedScale);
	}
	if (UtilityBrain)
	{
		UtilityBrain->SetEvaluationInterval(BaseDecisionInterval * Profile.DecisionIntervalScale);
		UtilityBrain->SetTargetRange(BaseAwarenessRange * Profile.AwarenessRangeMultiplier);
	}
	HearingRange = FMath::Max(1.0f, BaseHearingRange * Profile.AwarenessRangeMultiplier);
	bStatsInitialized = true;
	UpdateUtilityContext();
}

void ASREnemyCharacter::OnRep_Health(float PreviousHealth)
{
	const float PreviousMaxHealth = LastObservedMaxHealth;
	LastObservedMaxHealth = MaxHealth;
	if (Health <= 0.0f)
	{
		ApplyEnemyDeathVisuals();
		UE_LOG(LogAetherwakeEmpires, Log, TEXT("[EnemyHealth] %s client copy defeated (health %.1f -> %.1f)."),
			*GetName(), PreviousHealth, Health);
	}
	else if (PreviousHealth > Health + 0.01f)
	{
		// A co-op join or leave changes health and max health together and keeps the same fraction.
		const float PreviousFraction = PreviousMaxHealth > 0.0f ? PreviousHealth / PreviousMaxHealth : 0.0f;
		const float NewFraction = MaxHealth > 0.0f ? Health / MaxHealth : 0.0f;
		if (NewFraction < PreviousFraction - 0.001f)
		{
			PlayDamageFlash();
			UE_LOG(LogAetherwakeEmpires, Log, TEXT("[EnemyHealth] %s client health %.1f -> %.1f (%.1f / %.1f)."),
				*GetName(), PreviousHealth, Health, Health, MaxHealth);
		}
	}
}

void ASREnemyCharacter::ApplyEnemyDeathVisuals()
{
	if (UWorld* World = GetWorld())
	{
		World->GetTimerManager().ClearTimer(DamageFlashTimer);
	}
	bDamageFlashActive = false;
	if (EnemySkeletalMesh)
	{
		EnemySkeletalMesh->Stop();
		EnemySkeletalMesh->SetVisibility(false);
	}
	if (EnemyMesh)
	{
		EnemyMesh->SetVisibility(false);
	}
	if (EnemyWeapon)
	{
		EnemyWeapon->SetActorHiddenInGame(true);
		EnemyWeapon->SetActorEnableCollision(false);
	}
	if (UCapsuleComponent* Capsule = GetCapsuleComponent())
	{
		Capsule->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	}
	SetActorEnableCollision(false);
	SetActorHiddenInGame(true);
}

void ASREnemyCharacter::ResetEnemyDamageFlashMaterials()
{
	if (UWorld* World = GetWorld())
	{
		World->GetTimerManager().ClearTimer(DamageFlashTimer);
	}
	bDamageFlashActive = false;
	DamageFlashMaterials.Reset();
	DamageFlashOriginalMaterials.Reset();
	DamageFlashPrimaryColors.Reset();
	DamageFlashBaseMapStrengths.Reset();
}

void ASREnemyCharacter::PlayDamageFlash()
{
	if (!IsAlive() || !EnemySkeletalMesh)
	{
		return;
	}
	if (DamageFlashMaterials.Num() == 0)
	{
		const int32 NumMaterials = EnemySkeletalMesh->GetNumMaterials();
		for (int32 Index = 0; Index < NumMaterials; ++Index)
		{
			UMaterialInterface* Original = EnemySkeletalMesh->GetMaterial(Index);
			DamageFlashOriginalMaterials.Add(Original);
			UMaterialInstanceDynamic* MID = Original ? UMaterialInstanceDynamic::Create(Original, this) : nullptr;
			DamageFlashMaterials.Add(MID);
			DamageFlashPrimaryColors.Add(MID ? MID->K2_GetVectorParameterValue(TEXT("PrimaryColor")) : FLinearColor::White);
			DamageFlashBaseMapStrengths.Add(MID ? MID->K2_GetScalarParameterValue(TEXT("BaseColorMapStrength")) : 1.0f);
		}
	}
	if (DamageFlashMaterials.Num() == 0)
	{
		return;
	}
	const int32 NumSlots = FMath::Min(DamageFlashMaterials.Num(), EnemySkeletalMesh->GetNumMaterials());
	for (int32 Index = 0; Index < DamageFlashMaterials.Num(); ++Index)
	{
		if (UMaterialInstanceDynamic* MID = DamageFlashMaterials[Index])
		{
			if (Index < NumSlots)
			{
				EnemySkeletalMesh->SetMaterial(Index, MID);
			}
			MID->SetVectorParameterValue(TEXT("PrimaryColor"), FLinearColor(1.0f, 0.82f, 0.70f));
			MID->SetScalarParameterValue(TEXT("BaseColorMapStrength"), 0.0f);
		}
	}
	bDamageFlashActive = true;
	++DamageFlashCount;
	if (UWorld* World = GetWorld())
	{
		World->GetTimerManager().SetTimer(DamageFlashTimer, this, &ASREnemyCharacter::ClearDamageFlash, 0.12f, false);
	}
}

void ASREnemyCharacter::ClearDamageFlash()
{
	if (EnemySkeletalMesh)
	{
		const int32 NumSlots = FMath::Min(DamageFlashOriginalMaterials.Num(), EnemySkeletalMesh->GetNumMaterials());
		for (int32 Index = 0; Index < NumSlots; ++Index)
		{
			EnemySkeletalMesh->SetMaterial(Index, DamageFlashOriginalMaterials[Index]);
		}
	}
	for (int32 Index = 0; Index < DamageFlashMaterials.Num(); ++Index)
	{
		if (UMaterialInstanceDynamic* MID = DamageFlashMaterials[Index])
		{
			if (DamageFlashPrimaryColors.IsValidIndex(Index))
			{
				MID->SetVectorParameterValue(TEXT("PrimaryColor"), DamageFlashPrimaryColors[Index]);
			}
			if (DamageFlashBaseMapStrengths.IsValidIndex(Index))
			{
				MID->SetScalarParameterValue(TEXT("BaseColorMapStrength"), DamageFlashBaseMapStrengths[Index]);
			}
		}
	}
	bDamageFlashActive = false;
}

float ASREnemyCharacter::TakeDamage(float DamageAmount, const FDamageEvent& DamageEvent, AController* EventInstigator, AActor* DamageCauser)
{
	if (!HasAuthority() || DamageAmount <= 0.0f || !IsAlive() || !CanBeDamaged())
	{
		return 0.0f;
	}

	// Armor-piercing parts ignore a fraction of this enemy's armor resistance. The damage
	// causer is the live weapon for both hitscan shots and spawned projectiles.
	float ArmorPenetration = 0.0f;
	if (const ASRWeaponBase* WeaponCauser = Cast<ASRWeaponBase>(DamageCauser))
	{
		ArmorPenetration = FMath::Clamp(WeaponCauser->GetArmorPenetrationPercent(), 0.0f, 1.0f);
	}
	const float EffectiveResistance = FMath::Clamp(GetArmorDamageResistance() * (1.0f - ArmorPenetration), 0.0f, 1.0f);
	const float Mitigated = DamageAmount * (1.0f - EffectiveResistance);
	Health = FMath::Clamp(Health - Mitigated, 0.0f, MaxHealth);
	const float Now = GetWorld() ? GetWorld()->GetTimeSeconds() : 0.0f;
	LastDamagedTime = Now;
	if (IsBossEnemy())
	{
		if (ASRMarineCharacter* Attacker = ResolvePlayerAttacker(EventInstigator, DamageCauser))
		{
			if (BossFightStartTime < 0.0f)
			{
				BossFightStartTime = Now;
			}
			const float Distance = FVector::Dist2D(GetActorLocation(), Attacker->GetActorLocation());
			const FString PlayerId = FSRBossMemoryStore::GetPlayerId(Attacker);
			BossFightPlayerLegacyIds.FindOrAdd(PlayerId) = FSRBossMemoryStore::GetLegacyPlayerId(Attacker);
			FSRBossFightMemory& Fight = BossFightPlayerStats.FindOrAdd(PlayerId);
			Fight.TotalDamage += Mitigated;
			if (Distance <= 700.0f)
			{
				Fight.CloseDamage += Mitigated;
			}
			if (Distance >= 1400.0f)
			{
				Fight.FarDamage += Mitigated;
			}
			if (Attacker->IsInCover())
			{
				Fight.CoverDamage += Mitigated;
			}
			Fight.TotalKillDistance = Distance;
		}
	}
	if (!IsAlive())
	{
		BossPhase = ESRBossPhase::None;
		BossVolleyShotsRemaining = 0;
		bBossShockwaveWarningActive = false;
		BossShockwaveWarningRemaining = 0.0f;
		BossShockwaveImpactTime = 0.0f;
		bBossAcidWarningActive = false;
		BossAcidWarningRemaining = 0.0f;
		ActiveBossAbility = ESRBossAbility::None;
		RecordBossFightDefeat();
		ClearBossAdds();
		bInvestigatingNoise = false;
		HeardNoiseLocation = FVector::ZeroVector;
		CurrentTargetActor = nullptr;
		CurrentActionId = TEXT("idle");
		CurrentTargetId = NAME_None;
		ReleaseCover();
		ResetMovePath();
		if (UtilityBrain)
		{
			UtilityBrain->SetComponentTickEnabled(false);
		}
		if (UCharacterMovementComponent* Movement = GetCharacterMovement())
		{
			Movement->StopMovementImmediately();
			Movement->DisableMovement();
		}
		ApplyEnemyDeathVisuals();
		ForceNetUpdate();
		UE_LOG(LogAetherwakeEmpires, Log, TEXT("[UtilityIntelligence] %s defeated (health %.1f / %.1f)."),
			*GetName(), Health, MaxHealth);
	}
	else
	{
		RefreshBossPhase();
		PlayDamageFlash();
		ForceNetUpdate();
		UE_LOG(LogAetherwakeEmpires, Log, TEXT("[EnemyHealth] %s damaged %.1f -> %.1f / %.1f."),
			*GetName(), Health + Mitigated, Health, MaxHealth);
	}
	return Mitigated;
}

FSRUtilitySelection ASREnemyCharacter::EvaluateDecisionNow()
{
	if (UtilityBrain)
	{
		// Manual evaluation must use the current health, damage and cover state instead
		// of the context from the last enemy tick.
		UpdateUtilityContext();
		UtilityBrain->EvaluateNow();
	}
	return LastDecision;
}

void ASREnemyCharacter::ExecuteUtilityDecision_Implementation(const FSRUtilitySelection& Selection)
{
	if (!Selection.bValid)
	{
		return;
	}
	LastDecision = Selection;
	CurrentActionId = Selection.ActionId;
	CurrentTargetId = Selection.TargetId;
	CurrentTargetActor = ResolveTargetActor(Selection.TargetId);
	UpdateBossMemoryForTarget();
	++DecisionExecutionCount;

	if (Selection.ActionId != TEXT("investigate") && bInvestigatingNoise)
	{
		bInvestigatingNoise = false;
		HeardNoiseLocation = FVector::ZeroVector;
		if (UtilityBrain)
		{
			UtilityBrain->Context.HeardNoise = 0.0f;
		}
	}

	if (Selection.ActionId == TEXT("reload"))
	{
		StartReload();
	}
	else if (Selection.ActionId == TEXT("take_cover"))
	{
		if (!bInCover)
		{
			FVector StandLocation = FVector::ZeroVector;
			int32 SlotIndex = INDEX_NONE;
			float Quality = 0.0f;
			TArray<FVector> PlannedPath;
			ASRCoverActor* Cover = FindBestCover(GetActorLocation(), StandLocation, SlotIndex, Quality, &PlannedPath);
			LastReachableCoverQuality = Quality;
			LastCoverSearchLocation = GetActorLocation();
			LastCoverSearchTime = GetWorld() ? GetWorld()->GetTimeSeconds() : 0.0f;
			if (Cover)
			{
				const float Now = GetWorld() ? GetWorld()->GetTimeSeconds() : 0.0f;
				const bool bSameTarget = ReservedCoverActor.Get() == Cover && ReservedCoverSlot == SlotIndex
					&& FVector::DistSquared2D(CoverTargetLocation, StandLocation) < 1.0f;
				if (!bSameTarget)
				{
					ReleaseCover();
					if (Cover->ReserveSlot(this, SlotIndex))
					{
						ReservedCoverActor = Cover;
						ReservedCoverSlot = SlotIndex;
						CoverTargetLocation = StandLocation;
						ResetMovePath();
						MovePath = MoveTemp(PlannedPath);
						MovePathIndex = 0;
						MovePathGoal = StandLocation;
						MovePathActionId = TEXT("take_cover");
						MovePathStuckLocation = GetActorLocation();
						MovePathLastPlanTime = Now;
						float RouteLength = 0.0f;
						FVector Previous = GetActorLocation();
						for (const FVector& Point : MovePath)
						{
							RouteLength += FVector::Dist2D(Previous, Point);
							Previous = Point;
						}
						UE_LOG(LogAetherwakeEmpires, Log,
							TEXT("[EnemyCover] %s selected %s slot %d at %s (quality %.2f, %d path points, direct %.0f cm, route %.0f cm)"),
							*GetName(), *Cover->GetActorNameOrLabel(), SlotIndex, *StandLocation.ToCompactString(),
							Quality, MovePath.Num(), FVector::Dist2D(GetActorLocation(), StandLocation), RouteLength);
					}
					else
					{
						CoverTargetLocation = FVector::ZeroVector;
						ResetMovePath();
					}
				}
				else if (MovePath.Num() == 0 || MovePathIndex >= MovePath.Num())
				{
					CoverTargetLocation = StandLocation;
					ResetMovePath();
					MovePath = MoveTemp(PlannedPath);
					MovePathIndex = 0;
					MovePathGoal = StandLocation;
					MovePathActionId = TEXT("take_cover");
					MovePathStuckLocation = GetActorLocation();
					MovePathLastPlanTime = Now;
				}
			}
			else
			{
				const bool bHadCover = ReservedCoverActor.IsValid();
				ReleaseCover();
				CoverTargetLocation = FVector::ZeroVector;
				if (bHadCover)
				{
					UE_LOG(LogAetherwakeEmpires, Log, TEXT("[EnemyCover] %s found no reachable cover"), *GetName());
				}
			}
		}
	}
	else if (Selection.ActionId == TEXT("advance") || Selection.ActionId == TEXT("flank")
		|| Selection.ActionId == TEXT("retreat") || Selection.ActionId == TEXT("investigate"))
	{
		ReleaseCover();
	}

	UE_LOG(LogAetherwakeEmpires, Log, TEXT("[UtilityIntelligence] %s executes %s on %s (score %.3f)"),
		*GetName(), *Selection.ActionId.ToString(), *Selection.TargetId.ToString(), Selection.Score);
}

void ASREnemyCharacter::HandleUtilityDecisionChosen(const FSRUtilitySelection& Selection)
{
	ExecuteUtilityDecision(Selection);
}

void ASREnemyCharacter::ReportNoise(UWorld* World, const FVector& Location, float Radius, AActor* NoiseInstigator)
{
	if (!World || Radius <= 0.0f)
	{
		return;
	}
	for (TActorIterator<ASREnemyCharacter> It(World); It; ++It)
	{
		ASREnemyCharacter* Enemy = *It;
		if (!IsValid(Enemy) || !Enemy->IsAlive() || Enemy == NoiseInstigator)
		{
			continue;
		}
		const float Distance = FVector::Dist(Enemy->GetActorLocation(), Location);
		if (Distance <= FMath::Min(Radius, Enemy->GetHearingRange()))
		{
			Enemy->HearNoise(Location, NoiseInstigator);
		}
	}
}

bool ASREnemyCharacter::HearNoise(const FVector& Location, AActor* NoiseInstigator)
{
	if (!IsAlive() || NoiseInstigator == this)
	{
		return false;
	}
	const bool bWasInvestigating = bInvestigatingNoise;
	const bool bLocationChanged = FVector::DistSquared(HeardNoiseLocation, Location) > 1.0f;
	HeardNoiseLocation = Location;
	bInvestigatingNoise = true;
	if (bLocationChanged && (CurrentActionId == TEXT("investigate") || MovePathActionId == TEXT("investigate")))
	{
		ResetMovePath();
	}
	if (!bWasInvestigating)
	{
		NoiseInvestigationStartTime = GetWorld() ? GetWorld()->GetTimeSeconds() : 0.0f;
	}
	if (UtilityBrain)
	{
		UtilityBrain->Context.HeardNoise = 1.0f;
	}
	UE_LOG(LogAetherwakeEmpires, Log,
		TEXT("[UtilityIntelligence] %s heard noise at %s from %s (distance %.0f cm, hearing range %.0f cm)"),
		*GetName(), *Location.ToCompactString(), NoiseInstigator ? *NoiseInstigator->GetName() : TEXT("world"),
		FVector::Dist(GetActorLocation(), Location), HearingRange);
	return true;
}

void ASREnemyCharacter::UpdateNoiseInvestigation(float DeltaSeconds)
{
	if (!bInvestigatingNoise || !IsAlive())
	{
		return;
	}
	if (CurrentActionId != TEXT("investigate"))
	{
		return;
	}

	const FVector Location = GetActorLocation();
	const float Distance2D = FVector::Dist2D(Location, HeardNoiseLocation);
	if (Distance2D <= NoiseArrivalDistance)
	{
		bInvestigatingNoise = false;
		if (UtilityBrain)
		{
			UtilityBrain->Context.HeardNoise = 0.0f;
		}
		if (MovePathActionId == TEXT("investigate"))
		{
			ResetMovePath();
		}
		UE_LOG(LogAetherwakeEmpires, Log,
			TEXT("[UtilityIntelligence] %s reached noise location %s (distance %.0f cm) and stopped investigating"),
			*GetName(), *HeardNoiseLocation.ToCompactString(), Distance2D);
		return;
	}

	const float Now = GetWorld() ? GetWorld()->GetTimeSeconds() : 0.0f;
	if (Now - NoiseInvestigationStartTime > NoiseInvestigationTimeout)
	{
		bInvestigatingNoise = false;
		if (UtilityBrain)
		{
			UtilityBrain->Context.HeardNoise = 0.0f;
		}
		if (MovePathActionId == TEXT("investigate"))
		{
			ResetMovePath();
		}
		UE_LOG(LogAetherwakeEmpires, Log,
			TEXT("[UtilityIntelligence] %s gave up investigating noise at %s after %.1f s"),
			*GetName(), *HeardNoiseLocation.ToCompactString(), Now - NoiseInvestigationStartTime);
		return;
	}

	if (FollowMovePath(HeardNoiseLocation, NoiseArrivalDistance, TEXT("investigate"), DeltaSeconds, 20.0f, 0.0f))
	{
		const float FinalDistance = FVector::Dist2D(GetActorLocation(), HeardNoiseLocation);
		bInvestigatingNoise = false;
		if (UtilityBrain)
		{
			UtilityBrain->Context.HeardNoise = 0.0f;
		}
		ResetMovePath();
		UE_LOG(LogAetherwakeEmpires, Log,
			TEXT("[UtilityIntelligence] %s reached noise location %s (distance %.0f cm) and stopped investigating"),
			*GetName(), *HeardNoiseLocation.ToCompactString(), FinalDistance);
	}
}

AActor* ASREnemyCharacter::ResolveTargetActor(const FName& TargetId) const
{
	if (!UtilityBrain)
	{
		return nullptr;
	}
	for (AActor* Actor : UtilityBrain->TargetActors)
	{
		if (IsValid(Actor) && Actor->GetFName() == TargetId)
		{
			return Actor;
		}
	}
	for (const FSRUtilityTarget& Sample : UtilityBrain->TargetSamples)
	{
		if (Sample.TargetId == TargetId && IsValid(Sample.SourceActor))
		{
			return Sample.SourceActor;
		}
	}
	if (UtilityBrain->bAutoFindPlayerMarines)
	{
		for (TActorIterator<ASRMarineCharacter> It(GetWorld()); It; ++It)
		{
			if (IsValid(*It) && It->GetFName() == TargetId)
			{
				return *It;
			}
		}
		for (TActorIterator<ASREnemyCharacter> It(GetWorld()); It; ++It)
		{
			ASREnemyCharacter* Other = *It;
			if (IsValid(Other) && Other != this && Other->IsAlive()
				&& SRFactionsAreHostile(GetFaction(), Other->GetFaction()) && Other->GetFName() == TargetId)
			{
				return Other;
			}
		}
	}
	return nullptr;
}

ASRCoverActor* ASREnemyCharacter::FindBestCover(const FVector& FromLocation, FVector& OutStandLocation, int32& OutSlotIndex,
	float& OutQuality, TArray<FVector>* OutPath) const
{
	UWorld* World = GetWorld();
	OutSlotIndex = INDEX_NONE;
	OutQuality = 0.0f;
	OutStandLocation = FVector::ZeroVector;
	if (OutPath)
	{
		OutPath->Reset();
	}
	if (!World)
	{
		return nullptr;
	}
	const float Range = FMath::Max(1.0f, CoverSearchRange);
	const float CapsuleRadius = GetCapsuleComponent() ? GetCapsuleComponent()->GetScaledCapsuleRadius() : 42.0f;
	struct FCoverCandidate
	{
		ASRCoverActor* Cover = nullptr;
		int32 SlotIndex = INDEX_NONE;
		FVector Stand = FVector::ZeroVector;
		float Quality = 0.0f;
	};
	TArray<FCoverCandidate> Candidates;
	for (TActorIterator<ASRCoverActor> It(World); It; ++It)
	{
		ASRCoverActor* Cover = *It;
		if (!IsValid(Cover))
		{
			continue;
		}
		const TArray<FSRCoverSlot> Slots = Cover->GetSlots();
		for (const FSRCoverSlot& Slot : Slots)
		{
			const bool bOwnReservation = ReservedCoverActor.Get() == Cover && ReservedCoverSlot == Slot.Index;
			if (Cover->IsSlotOccupied(Slot.Index) && !bOwnReservation)
			{
				continue;
			}
			const FVector Stand = FSRCoverMath::SnapLocation(Slot.WorldLocation, Slot.WorldNormal,
				Cover->CoverDepth * 0.5f, CapsuleRadius, 10.0f);
			const float Distance = FVector::Dist2D(FromLocation, Stand);
			if (Distance > Range)
			{
				continue;
			}
			const float HeightFactor = Slot.CoverHeight >= 150.0f ? 1.0f : 0.8f;
			FCoverCandidate Candidate;
			Candidate.Cover = Cover;
			Candidate.SlotIndex = Slot.Index;
			Candidate.Stand = Stand;
			Candidate.Quality = FMath::Clamp(1.0f - Distance / Range, 0.0f, 1.0f) * HeightFactor;
			Candidates.Add(Candidate);
		}
	}
	if (Candidates.Num() == 0)
	{
		return nullptr;
	}
	Candidates.Sort([](const FCoverCandidate& A, const FCoverCandidate& B)
	{
		return A.Quality > B.Quality;
	});

	TArray<FCoverObstacle2D> Obstacles;
	GatherCoverObstacles(World, this, FromLocation, CapsuleRadius, Obstacles);
	const FVector2D Start(FromLocation.X, FromLocation.Y);
	for (const FCoverCandidate& Candidate : Candidates)
	{
		const FVector2D Goal(Candidate.Stand.X, Candidate.Stand.Y);
		TArray<FVector2D> Points;
		if (!PlanCoverPath(Start, Goal, Obstacles, Points))
		{
			continue;
		}
		OutStandLocation = Candidate.Stand;
		OutSlotIndex = Candidate.SlotIndex;
		OutQuality = Candidate.Quality;
		if (OutPath)
		{
			OutPath->Reserve(Points.Num());
			for (const FVector2D& Point : Points)
			{
				OutPath->Add(FVector(Point.X, Point.Y, Candidate.Stand.Z));
			}
		}
		return Candidate.Cover;
	}
	return nullptr;
}

void ASREnemyCharacter::ReleaseCover()
{
	if (ASRCoverActor* Cover = ReservedCoverActor.Get())
	{
		Cover->ReleaseSlot(this);
	}
	ReservedCoverActor = nullptr;
	ReservedCoverSlot = INDEX_NONE;
	bInCover = false;
	if (MovePathActionId == TEXT("take_cover"))
	{
		ResetMovePath();
	}
}

void ASREnemyCharacter::MoveToward(const FVector& TargetLocation, float StopDistance)
{
	FVector ToTarget = TargetLocation - GetActorLocation();
	ToTarget.Z = 0.0f;
	const float Distance = ToTarget.Size();
	if (Distance <= FMath::Max(0.0f, StopDistance) || Distance <= KINDA_SMALL_NUMBER)
	{
		return;
	}
	AddMovementInput(ToTarget / Distance, 1.0f);
}

void ASREnemyCharacter::ResetMovePath()
{
	MovePath.Reset();
	MovePathIndex = 0;
	MovePathGoal = FVector::ZeroVector;
	MovePathActionId = NAME_None;
	MovePathStuckLocation = FVector::ZeroVector;
	MovePathStuckTime = 0.0f;
	MovePathStuckRetries = 0;
	MovePathLastPlanTime = -1000.0f;
}

bool ASREnemyCharacter::RebuildMovePath(const FVector& Goal, FName ActionId)
{
	const FVector Location = GetActorLocation();
	const float CapsuleRadius = GetCapsuleComponent() ? GetCapsuleComponent()->GetScaledCapsuleRadius() : 42.0f;
	TArray<FCoverObstacle2D> Obstacles;
	GatherCoverObstacles(GetWorld(), this, Location, CapsuleRadius, Obstacles);
	TArray<FVector2D> Points;
	const float Now = GetWorld() ? GetWorld()->GetTimeSeconds() : 0.0f;
	MovePathActionId = ActionId;
	MovePathGoal = Goal;
	MovePathLastPlanTime = Now;
	if (!PlanCoverPath(FVector2D(Location.X, Location.Y), FVector2D(Goal.X, Goal.Y), Obstacles, Points))
	{
		MovePath.Reset();
		MovePathIndex = 0;
		UE_LOG(LogAetherwakeEmpires, Log, TEXT("[EnemyMove] %s action %s could not plan a route from %s to %s"),
			*GetName(), *ActionId.ToString(), *Location.ToCompactString(), *Goal.ToCompactString());
		return false;
	}

	MovePath.Reset();
	MovePath.Reserve(Points.Num());
	float RouteLength = 0.0f;
	FVector Previous = Location;
	for (const FVector2D& Point : Points)
	{
		const FVector Waypoint(Point.X, Point.Y, Location.Z);
		RouteLength += FVector::Dist2D(Previous, Waypoint);
		Previous = Waypoint;
		MovePath.Add(Waypoint);
	}
	MovePathIndex = 0;
	MovePathStuckLocation = Location;
	MovePathStuckTime = 0.0f;
	UE_LOG(LogAetherwakeEmpires, Log,
		TEXT("[EnemyMove] %s action %s planned route to %s: %d waypoints, direct %.0f cm, route %.0f cm"),
		*GetName(), *ActionId.ToString(), *Goal.ToCompactString(), MovePath.Num(),
		FVector::Dist2D(Location, Goal), RouteLength);
	return MovePath.Num() > 0;
}

bool ASREnemyCharacter::FollowMovePath(const FVector& Goal, float StopDistance, FName ActionId, float DeltaSeconds,
	float GoalRefreshDistance, float ReplanInterval, float WaypointRadius)
{
	const FVector Location = GetActorLocation();
	if (FVector::Dist2D(Location, Goal) <= FMath::Max(0.0f, StopDistance))
	{
		return true;
	}

	const float Now = GetWorld() ? GetWorld()->GetTimeSeconds() : 0.0f;
	const bool bActionOrGoalChanged = MovePathActionId != ActionId
		|| FVector::DistSquared2D(MovePathGoal, Goal) > FMath::Square(FMath::Max(1.0f, GoalRefreshDistance));
	const bool bMissingPath = MovePath.Num() == 0 || !MovePath.IsValidIndex(MovePathIndex);
	const bool bRepathDueToTime = ReplanInterval > 0.0f && (Now - MovePathLastPlanTime) >= ReplanInterval;
	if (bActionOrGoalChanged || bMissingPath || bRepathDueToTime)
	{
		// Do not hammer the planner every tick when a route is impossible or just failed.
		if (bMissingPath && !bActionOrGoalChanged && (Now - MovePathLastPlanTime) < 0.25f)
		{
			return false;
		}
		if (bActionOrGoalChanged)
		{
			MovePathStuckRetries = 0;
			MovePathStuckTime = 0.0f;
			MovePathStuckLocation = Location;
		}
		if (!RebuildMovePath(Goal, ActionId))
		{
			return false;
		}
	}

	if (FVector::DistSquared2D(Location, MovePathStuckLocation) > FMath::Square(3.0f))
	{
		MovePathStuckLocation = Location;
		MovePathStuckTime = 0.0f;
	}
	else
	{
		MovePathStuckTime += DeltaSeconds;
		if (MovePathStuckTime >= 0.5f)
		{
			++MovePathStuckRetries;
			MovePathStuckTime = 0.0f;
			MovePathStuckLocation = Location;
			UE_LOG(LogAetherwakeEmpires, Log,
				TEXT("[EnemyMove] %s action %s stuck at %s; replanning route to %s (retry %d)"),
				*GetName(), *ActionId.ToString(), *Location.ToCompactString(), *Goal.ToCompactString(), MovePathStuckRetries);
			if (!RebuildMovePath(Goal, ActionId))
			{
				return false;
			}
		}
	}

	while (MovePathIndex < MovePath.Num() - 1
		&& FVector::DistSquared2D(Location, MovePath[MovePathIndex]) <= FMath::Square(WaypointRadius))
	{
		++MovePathIndex;
	}
	if (MovePath.IsValidIndex(MovePathIndex))
	{
		MoveToward(MovePath[MovePathIndex], 0.0f);
	}
	return false;
}

void ASREnemyCharacter::DelayAttack(float Seconds)
{
	const float Now = GetWorld() ? GetWorld()->GetTimeSeconds() : 0.0f;
	NextShotTime = FMath::Max(NextShotTime, Now + FMath::Max(0.0f, Seconds));
}

void ASREnemyCharacter::StartReload()
{
	if (!IsAlive() || bReloading || CurrentAmmo >= MagazineSize)
	{
		return;
	}
	bReloading = true;
	ReloadEndTime = (GetWorld() ? GetWorld()->GetTimeSeconds() : 0.0f) + FMath::Max(0.1f, ReloadTime);
	UE_LOG(LogAetherwakeEmpires, Log, TEXT("[UtilityIntelligence] %s starts reload with %d / %d ammo"),
		*GetName(), CurrentAmmo, MagazineSize);
}

void ASREnemyCharacter::UpdateShooting(float Now)
{
	AActor* Target = CurrentTargetActor.Get();
	UWorld* World = GetWorld();
	if (!IsValid(Target) || !World || bReloading)
	{
		return;
	}
	if (CurrentAmmo <= 0)
	{
		StartReload();
		return;
	}
	const float MaxRange = UtilityBrain ? FMath::Max(500.0f, UtilityBrain->Context.MaxRange) : BaseAwarenessRange;
	if (FVector::Dist(GetActorLocation(), Target->GetActorLocation()) > MaxRange)
	{
		return;
	}
	if (Now < NextShotTime)
	{
		return;
	}

	const FVector Eye = GetActorLocation() + FVector(0.0f, 0.0f, 50.0f);
	// Aim at the character capsule centre. Full-component bounds can include large
	// attached visual helpers and pull the aim point away from the body.
	FVector TargetPoint = Target->GetComponentsBoundingBox(true).GetCenter();
	if (const ACharacter* TargetCharacter = Cast<ACharacter>(Target))
	{
		if (const UCapsuleComponent* TargetCapsule = TargetCharacter->GetCapsuleComponent())
		{
			TargetPoint = TargetCapsule->GetComponentLocation();
		}
	}
	FVector ShotDirection = (TargetPoint - Eye).GetSafeNormal();
	if (AimErrorDegrees > 0.0f && !ShotDirection.IsNearlyZero())
	{
		ShotDirection = FMath::VRandCone(ShotDirection, FMath::DegreesToRadians(AimErrorDegrees));
	}
	if (!ShotDirection.IsNearlyZero())
	{
		SetActorRotation(FRotator(0.0f, ShotDirection.Rotation().Yaw, 0.0f));
	}

	FCollisionQueryParams Params(SCENE_QUERY_STAT(SREnemyShotTrace), false, this);
	FHitResult Hit;
	// Pawn capsules ignore the Visibility channel, so shots trace on Pawn to hit characters
	// and still stop on walls and cover.
	const bool bHit = World->LineTraceSingleByChannel(Hit, Eye, Eye + ShotDirection * 6000.0f, ECC_Pawn, Params);
	AActor* HitActor = bHit ? Hit.GetActor() : nullptr;
	if (HitActor && HitActor == Target)
	{
		UGameplayStatics::ApplyPointDamage(HitActor, AttackDamage, ShotDirection, Hit, GetController(), this, UDamageType::StaticClass());
	}
	else if (HitActor && !HitActor->IsA<APawn>())
	{
		// Send the wall or cover impact over the existing reliable Marine impact channel so
		// co-op clients spawn the same impact spark and bullet mark as the host. The enemy
		// weapon is local to the host and not replicated, so send no weapon pointer; pass its
		// muzzle as the tracer start so every machine draws the tracer from the enemy weapon.
		ASRMarineCharacter* ImpactMarine = Cast<ASRMarineCharacter>(Target);
		if (!ImpactMarine)
		{
			APlayerController* ChannelController = nullptr;
			for (FConstPlayerControllerIterator It = World->GetPlayerControllerIterator(); It; ++It)
			{
				APlayerController* Candidate = It->Get();
				if (Candidate && Candidate->IsLocalController())
				{
					ChannelController = Candidate;
					break;
				}
			}
			if (!ChannelController)
			{
				ChannelController = World->GetFirstPlayerController();
			}
			if (ChannelController)
			{
				ImpactMarine = Cast<ASRMarineCharacter>(ChannelController->GetPawn());
			}
		}
		if (!ImpactMarine)
		{
			for (TActorIterator<ASRMarineCharacter> It(World); It; ++It)
			{
				if (IsValid(*It))
				{
					ImpactMarine = *It;
					break;
				}
			}
		}
		if (ImpactMarine)
		{
			const FVector TracerStart = IsValid(EnemyWeapon) ? EnemyWeapon->GetMuzzleLocation() : Eye;
			ImpactMarine->MulticastProjectileImpact(nullptr, TracerStart, Hit.ImpactPoint, Hit.ImpactNormal);
		}
		else
		{
			ASRImpactEffect::SpawnBulletMark(World, Hit.ImpactPoint, Hit.ImpactNormal);
		}
	}

	--CurrentAmmo;
	++ShotsFired;
	const FSRBossPhaseProfile BossPhaseProfile = GetBossPhaseProfile(EnemyArchetype, BossPhase);
	const float ShotInterval = FMath::Max(0.05f, FireInterval * FMath::Max(0.1f, BossPhaseProfile.FireIntervalScale));
	NextShotTime = Now + ShotInterval;
	UE_LOG(LogAetherwakeEmpires, Log, TEXT("[UtilityIntelligence] %s fires at %s (%s), ammo %d / %d"),
		*GetName(), *Target->GetName(), HitActor == Target ? TEXT("hit") : TEXT("miss"), CurrentAmmo, MagazineSize);
	if (CurrentAmmo <= 0)
	{
		StartReload();
	}
}

void ASREnemyCharacter::UpdateActionMovement(float DeltaSeconds)
{
	if (!IsAlive() || bReloading)
	{
		return;
	}
	AActor* Target = CurrentTargetActor.Get();
	if (!IsValid(Target))
	{
		Target = nullptr;
	}

	if (CurrentActionId == TEXT("attack") || CurrentActionId == TEXT("suppress"))
	{
		if (Target)
		{
			const float Distance = FVector::Dist2D(GetActorLocation(), Target->GetActorLocation());
			if (Distance > AttackMoveRange)
			{
				ReleaseCover();
				const bool bHadPath = MovePath.Num() > 0 && MovePathActionId == TEXT("approach");
				const bool bArrived = FollowMovePath(Target->GetActorLocation(), AttackMoveRange, TEXT("approach"),
					DeltaSeconds, 60.0f, 0.0f);
				if (bArrived)
				{
					ResetMovePath();
					if (bHadPath)
					{
						UE_LOG(LogAetherwakeEmpires, Log,
							TEXT("[EnemyMove] %s reached attack range %.0f cm from %s"),
							*GetName(), Distance, *Target->GetName());
					}
				}
			}
			else if (MovePathActionId == TEXT("approach"))
			{
				ResetMovePath();
			}
		}
		return;
	}

	if (CurrentActionId == TEXT("advance"))
	{
		if (Target)
		{
			ReleaseCover();
			const bool bHadPath = MovePath.Num() > 0 && MovePathActionId == TEXT("advance");
			const bool bArrived = FollowMovePath(Target->GetActorLocation(), AdvanceStopRange, TEXT("advance"),
				DeltaSeconds, 60.0f, 0.0f);
			if (bArrived)
			{
				ResetMovePath();
				if (bHadPath)
				{
					UE_LOG(LogAetherwakeEmpires, Log,
						TEXT("[EnemyMove] %s advance reached %.0f cm from %s"),
						*GetName(), FVector::Dist2D(GetActorLocation(), Target->GetActorLocation()), *Target->GetName());
				}
			}
		}
		return;
	}

	if (CurrentActionId == TEXT("flank"))
	{
		if (Target)
		{
			ReleaseCover();
			FVector ToTarget = Target->GetActorLocation() - GetActorLocation();
			ToTarget.Z = 0.0f;
			const FVector Side = FVector(-ToTarget.Y, ToTarget.X, 0.0f).GetSafeNormal();
			FollowMovePath(Target->GetActorLocation() + Side * 350.0f, 80.0f, TEXT("flank"),
				DeltaSeconds, 60.0f, 0.0f);
		}
		return;
	}

	if (CurrentActionId == TEXT("retreat"))
	{
		if (Target)
		{
			ReleaseCover();
			FVector Away = GetActorLocation() - Target->GetActorLocation();
			Away.Z = 0.0f;
			FollowMovePath(GetActorLocation() + Away.GetSafeNormal() * 300.0f, 10.0f, TEXT("retreat"),
				DeltaSeconds, 80.0f, 0.0f);
		}
		return;
	}

	if (CurrentActionId == TEXT("take_cover"))
	{
		if (bInCover || !ReservedCoverActor.IsValid())
		{
			return;
		}
		const bool bArrived = FollowMovePath(CoverTargetLocation, CoverArrivalDistance, TEXT("take_cover"),
			DeltaSeconds, 5.0f, 0.0f);
		if (bArrived)
		{
			const float Distance = FVector::Dist2D(GetActorLocation(), CoverTargetLocation);
			bInCover = true;
			ResetMovePath();
			UE_LOG(LogAetherwakeEmpires, Log, TEXT("[UtilityIntelligence] %s takes cover at %s (distance %.1f cm)"),
				*GetName(), *CoverTargetLocation.ToCompactString(), Distance);
			return;
		}
		if (MovePath.Num() == 0)
		{
			UE_LOG(LogAetherwakeEmpires, Log, TEXT("[EnemyCover] %s could not plan a path to %s"),
				*GetName(), *CoverTargetLocation.ToCompactString());
			ReleaseCover();
			CoverTargetLocation = FVector::ZeroVector;
		}
		return;
	}
}

void ASREnemyCharacter::UpdateCombatState(float DeltaSeconds)
{
	if (!IsAlive())
	{
		return;
	}
	const float Now = GetWorld() ? GetWorld()->GetTimeSeconds() : 0.0f;
	if (bReloading && Now >= ReloadEndTime)
	{
		bReloading = false;
		CurrentAmmo = MagazineSize;
		UE_LOG(LogAetherwakeEmpires, Log, TEXT("[UtilityIntelligence] %s reloaded to %d / %d ammo"),
			*GetName(), CurrentAmmo, MagazineSize);
	}
	if (IsBossEnemy())
	{
		RefreshBossPhase();
		UpdateBossAbilities(Now);
	}
	const bool bAdvanceShooting = CurrentActionId == TEXT("advance") && CurrentTargetActor.IsValid()
		&& FVector::Dist2D(GetActorLocation(), CurrentTargetActor->GetActorLocation()) <= AdvanceStopRange;
	if (CurrentActionId == TEXT("attack") || CurrentActionId == TEXT("suppress") || bAdvanceShooting)
	{
		UpdateShooting(Now);
	}
	UpdateActionMovement(DeltaSeconds);
}

void ASREnemyCharacter::UpdateUtilityContext()
{
	if (!UtilityBrain)
	{
		return;
	}

	const float Now = GetWorld() ? GetWorld()->GetTimeSeconds() : 0.0f;
	FSRUtilityContext& Context = UtilityBrain->Context;
	Context.SelfHealth = MaxHealth > 0.0f ? FMath::Clamp(Health / MaxHealth, 0.0f, 1.0f) : 0.0f;
	Context.SelfArmor = GetArmorDamageResistance();
	Context.SelfAmmo = MagazineSize > 0 ? FMath::Clamp(static_cast<float>(CurrentAmmo) / static_cast<float>(MagazineSize), 0.0f, 1.0f) : 0.0f;
	Context.SelfUnderFire = LastDamagedTime >= 0.0f
		? FMath::Clamp(1.0f - (Now - LastDamagedTime) / 2.0f, 0.0f, 1.0f)
		: 0.0f;

	const bool bCoverCacheStale = Now - LastCoverSearchTime >= 0.25f
		|| FVector::DistSquared2D(GetActorLocation(), LastCoverSearchLocation) > FMath::Square(80.0f);
	if (!bInCover && bCoverCacheStale)
	{
		FVector StandLocation = FVector::ZeroVector;
		int32 SlotIndex = INDEX_NONE;
		float CoverQuality = 0.0f;
		FindBestCover(GetActorLocation(), StandLocation, SlotIndex, CoverQuality);
		LastReachableCoverQuality = CoverQuality;
		LastCoverSearchLocation = GetActorLocation();
		LastCoverSearchTime = Now;
	}
	Context.bSelfInCover = bInCover;
	Context.CoverQuality = bInCover ? FMath::Max(LastReachableCoverQuality, 0.8f) : LastReachableCoverQuality;
	Context.ReloadSafety = bInCover ? 1.0f : FMath::Clamp(LastReachableCoverQuality * 0.6f, 0.0f, 0.6f);

	if (UWorld* World = GetWorld())
	{
		int32 NearbyEnemies = 0;
		bool bVisibleThreat = false;
		const bool bAutoTargetHostiles = UtilityBrain && UtilityBrain->bAutoFindPlayerMarines;
		const ESRFaction MyFaction = GetFaction();
		auto ConsiderHostile = [&](AActor* Candidate)
		{
			if (!IsValid(Candidate) || Candidate == this
				|| FVector::Dist(GetActorLocation(), Candidate->GetActorLocation()) > Context.MaxRange)
			{
				return;
			}
			++NearbyEnemies;
			if (!bAutoTargetHostiles || bVisibleThreat)
			{
				return;
			}
			FHitResult SightHit;
			FCollisionQueryParams SightParams(SCENE_QUERY_STAT(SREnemySightCheck), false, this);
			SightParams.AddIgnoredActor(Candidate);
			const FVector Eye = GetActorLocation() + FVector(0.0f, 0.0f, 50.0f);
			const FVector TargetPoint = Candidate->GetActorLocation() + FVector(0.0f, 0.0f, 50.0f);
			if (!World->LineTraceSingleByChannel(SightHit, Eye, TargetPoint, ECC_Visibility, SightParams))
			{
				bVisibleThreat = true;
			}
		};
		if (SRFactionsAreHostile(MyFaction, ESRFaction::Marines))
		{
			for (TActorIterator<ASRMarineCharacter> It(World); It; ++It)
			{
				if (IsValid(*It) && It->IsAlive())
				{
					ConsiderHostile(*It);
				}
			}
		}
		if (SRFactionsAreHostile(MyFaction, ESRFaction::Pirates) || SRFactionsAreHostile(MyFaction, ESRFaction::Aliens))
		{
			for (TActorIterator<ASREnemyCharacter> It(World); It; ++It)
			{
				ASREnemyCharacter* Other = *It;
				if (IsValid(Other) && Other != this && Other->IsAlive()
					&& SRFactionsAreHostile(MyFaction, Other->GetFaction()))
				{
					ConsiderHostile(Other);
				}
			}
		}
		Context.NearbyEnemies = FMath::Clamp(NearbyEnemies / 3.0f, 0.0f, 1.0f);
		// A visible Marine outranks a heard noise. Only investigate a noise when no
		// Marine is visible in range.
		Context.HeardNoise = (bInvestigatingNoise && !bVisibleThreat) ? 1.0f : 0.0f;
	}
	else
	{
		Context.HeardNoise = bInvestigatingNoise ? 1.0f : 0.0f;
	}
}
