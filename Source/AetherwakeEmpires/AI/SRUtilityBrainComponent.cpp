#include "AI/SRUtilityBrainComponent.h"

#include "AI/SREnemyCharacter.h"
#include "AI/SRUtilityProfile.h"
#include "AI/SRUtilityScoring.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Player/SRMarineCharacter.h"

USRUtilityBrainComponent::USRUtilityBrainComponent()
{
	PrimaryComponentTick.bCanEverTick = true;
	PrimaryComponentTick.bStartWithTickEnabled = true;
}

void USRUtilityBrainComponent::BeginPlay()
{
	Super::BeginPlay();
	EvaluationTimer = 0.0f;
	const AActor* Owner = GetOwner();
	SetComponentTickEnabled(bAutoEvaluate && Owner && Owner->HasAuthority());
}

void USRUtilityBrainComponent::TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction)
{
	Super::TickComponent(DeltaTime, TickType, ThisTickFunction);

	const AActor* Owner = GetOwner();
	if (!bAutoEvaluate || !Owner || !Owner->HasAuthority())
	{
		return;
	}

	EvaluationTimer -= DeltaTime;
	if (EvaluationTimer > 0.0f)
	{
		return;
	}
	EvaluationTimer = FMath::Max(0.02f, EvaluationInterval);
	EvaluateNow();
}

const TArray<FSRUtilityDecision>& USRUtilityBrainComponent::GetDecisions() const
{
	if (Profile && Profile->Decisions.Num() > 0)
	{
		return Profile->Decisions;
	}
	static const TArray<FSRUtilityDecision> DefaultDecisions = USRUtilityProfile::MakeDefaultDecisions();
	return DefaultDecisions;
}

void USRUtilityBrainComponent::SetEvaluationInterval(float NewInterval)
{
	EvaluationInterval = FMath::Clamp(NewInterval, 0.02f, 10.0f);
}

void USRUtilityBrainComponent::SetTargetRange(float NewRange)
{
	Context.MaxRange = FMath::Max(1.0f, NewRange);
}

FSRUtilitySelection USRUtilityBrainComponent::EvaluateSelection(const FSRUtilityContext& InContext, const TArray<FSRUtilityTarget>& InTargets) const
{
	return USRUtilityScoring::Evaluate(GetDecisions(), InContext, InTargets);
}

FSRUtilitySelection USRUtilityBrainComponent::EvaluateWithProfile(const USRUtilityProfile* InProfile, const FSRUtilityContext& InContext, const TArray<FSRUtilityTarget>& InTargets)
{
	if (InProfile && InProfile->Decisions.Num() > 0)
	{
		return USRUtilityScoring::Evaluate(InProfile->Decisions, InContext, InTargets);
	}
	return USRUtilityScoring::Evaluate(USRUtilityProfile::MakeDefaultDecisions(), InContext, InTargets);
}

bool USRUtilityBrainComponent::EvaluateNow()
{
	TArray<FSRUtilityTarget> Targets;
	BuildRuntimeTargets(Targets);

	LastSelection = EvaluateSelection(Context, Targets);
	if (!LastSelection.bValid)
	{
		return false;
	}

	const bool bChanged = !bHasExecutedDecision
		|| LastExecutedDecisionId != LastSelection.DecisionId
		|| LastExecutedTargetId != LastSelection.TargetId;
	if (!bExecuteOnlyWhenDecisionChanges || bChanged)
	{
		bHasExecutedDecision = true;
		LastExecutedDecisionId = LastSelection.DecisionId;
		LastExecutedTargetId = LastSelection.TargetId;
		OnDecisionChosen.Broadcast(LastSelection);
	}
	return true;
}

void USRUtilityBrainComponent::BuildRuntimeTargets(TArray<FSRUtilityTarget>& OutTargets) const
{
	if (TargetSamples.Num() > 0)
	{
		OutTargets = TargetSamples;
		return;
	}

	TArray<AActor*> Candidates;
	for (AActor* Actor : TargetActors)
	{
		if (IsValid(Actor))
		{
			Candidates.AddUnique(Actor);
		}
	}

	if (bAutoFindPlayerMarines && GetWorld())
	{
		const AActor* Owner = GetOwner();
		const FVector OwnerLocation = Owner ? Owner->GetActorLocation() : FVector::ZeroVector;
		const float MaxRange = FMath::Max(1.0f, Context.MaxRange);
		for (TActorIterator<ASRMarineCharacter> It(GetWorld()); It; ++It)
		{
			ASRMarineCharacter* Marine = *It;
			if (IsValid(Marine) && Marine->IsAlive()
				&& FVector::Dist(OwnerLocation, Marine->GetActorLocation()) <= MaxRange)
			{
				Candidates.AddUnique(Marine);
			}
		}
		if (const ASREnemyCharacter* OwnerEnemy = Cast<ASREnemyCharacter>(Owner))
		{
			const ESRFaction OwnerFaction = OwnerEnemy->GetFaction();
			for (TActorIterator<ASREnemyCharacter> It(GetWorld()); It; ++It)
			{
				ASREnemyCharacter* Other = *It;
				if (IsValid(Other) && Other != OwnerEnemy && Other->IsAlive()
					&& SRFactionsAreHostile(OwnerFaction, Other->GetFaction())
					&& FVector::Dist(OwnerLocation, Other->GetActorLocation()) <= MaxRange)
				{
					Candidates.AddUnique(Other);
				}
			}
		}
	}

	for (AActor* Actor : Candidates)
	{
		FSRUtilityTarget Target;
		if (BuildLiveTarget(Actor, Target))
		{
			OutTargets.Add(Target);
		}
	}
}

bool USRUtilityBrainComponent::BuildLiveTarget(AActor* TargetActor, FSRUtilityTarget& OutTarget) const
{
	if (!IsValid(TargetActor))
	{
		return false;
	}

	const AActor* Owner = GetOwner();
	const FVector OwnerLocation = Owner ? Owner->GetActorLocation() : FVector::ZeroVector;
	OutTarget.TargetId = FName(*TargetActor->GetName());
	OutTarget.DisplayName = TargetActor->GetName();
	OutTarget.Distance = FVector::Dist(OwnerLocation, TargetActor->GetActorLocation());
	OutTarget.bVisible = true;
	OutTarget.SourceActor = TargetActor;

	if (const ASRMarineCharacter* Marine = Cast<ASRMarineCharacter>(TargetActor))
	{
		if (!Marine->IsAlive())
		{
			return false;
		}
		const float MaxHealth = Marine->GetMaxHealth();
		OutTarget.Health = MaxHealth > 0.0f ? FMath::Clamp(Marine->GetHealth() / MaxHealth, 0.0f, 1.0f) : 1.0f;
		OutTarget.Threat = 1.0f;
		OutTarget.bInCover = Marine->IsInCover();
		OutTarget.CoverQuality = OutTarget.bInCover ? 1.0f : 0.0f;
	}
	else if (const ASREnemyCharacter* Enemy = Cast<ASREnemyCharacter>(TargetActor))
	{
		if (!Enemy->IsAlive())
		{
			return false;
		}
		const float MaxHealth = Enemy->GetMaxHealth();
		OutTarget.Health = MaxHealth > 0.0f ? FMath::Clamp(Enemy->GetHealth() / MaxHealth, 0.0f, 1.0f) : 1.0f;
		OutTarget.Threat = 1.0f;
		OutTarget.Armor = Enemy->GetArmorDamageResistance();
		OutTarget.bInCover = Enemy->IsInCoverState();
		OutTarget.CoverQuality = OutTarget.bInCover ? 1.0f : 0.0f;
	}

	if (const UWorld* World = GetWorld())
	{
		if (Owner)
		{
			FHitResult Hit;
			FCollisionQueryParams Params(SCENE_QUERY_STAT(SRUtilityLineOfSight), false, Owner);
			Params.AddIgnoredActor(TargetActor);
			const FVector Start = Owner->GetActorLocation() + FVector(0.0f, 0.0f, 50.0f);
			const FVector End = TargetActor->GetActorLocation() + FVector(0.0f, 0.0f, 50.0f);
			if (World->LineTraceSingleByChannel(Hit, Start, End, ECC_Visibility, Params))
			{
				OutTarget.bVisible = false;
			}
		}
	}
	return true;
}
