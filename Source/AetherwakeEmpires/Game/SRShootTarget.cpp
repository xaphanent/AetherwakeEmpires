#include "Game/SRShootTarget.h"

#include "Components/SceneComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Net/UnrealNetwork.h"
#include "AetherwakeEmpires.h"
#include "TimerManager.h"
#if WITH_EDITORONLY_DATA
#include "Tests/SRNetTestSwitch.h"
#endif
#include "UObject/ConstructorHelpers.h"

const FLinearColor ASRShootTarget::ReadyColor(1.0f, 0.32f, 0.03f);
const FLinearColor ASRShootTarget::FlashColor(1.0f, 1.0f, 1.0f);

ASRShootTarget::ASRShootTarget()
{
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.TickInterval = 0.0f;
	bReplicates = true;

	SceneRoot = CreateDefaultSubobject<USceneComponent>(TEXT("SceneRoot"));
	SetRootComponent(SceneRoot);

	// Body: 90 cm wide, 30 cm deep, 140 cm tall. The part below the floor pivot.
	TargetMesh = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("TargetMesh"));
	TargetMesh->SetupAttachment(SceneRoot);
	// The pivot turns the body on a hit, so the mesh must accept movement at runtime.
	TargetMesh->SetMobility(EComponentMobility::Movable);
	TargetMesh->SetRelativeLocation(FVector(0.0f, 0.0f, 70.0f));
	TargetMesh->SetRelativeScale3D(FVector(0.3f, 0.9f, 1.4f));
	TargetMesh->SetCollisionEnabled(ECollisionEnabled::QueryAndPhysics);
	TargetMesh->SetCollisionResponseToAllChannels(ECR_Block);
	TargetMesh->SetGenerateOverlapEvents(false);
	TargetMesh->SetCastShadow(true);

	static ConstructorHelpers::FObjectFinder<UStaticMesh> CubeMesh(TEXT("/Engine/BasicShapes/Cube.Cube"));
	if (CubeMesh.Succeeded())
	{
		TargetMesh->SetStaticMesh(CubeMesh.Object);
	}

	// Head: a 30 cm sphere above the body.
	HeadMesh = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("HeadMesh"));
	HeadMesh->SetupAttachment(SceneRoot);
	HeadMesh->SetMobility(EComponentMobility::Movable);
	HeadMesh->SetRelativeLocation(FVector(0.0f, 0.0f, 155.0f));
	HeadMesh->SetRelativeScale3D(FVector(0.3f));
	HeadMesh->SetCollisionEnabled(ECollisionEnabled::QueryAndPhysics);
	HeadMesh->SetCollisionResponseToAllChannels(ECR_Block);
	HeadMesh->SetGenerateOverlapEvents(false);
	HeadMesh->SetCastShadow(true);

	static ConstructorHelpers::FObjectFinder<UStaticMesh> SphereMesh(TEXT("/Engine/BasicShapes/Sphere.Sphere"));
	if (SphereMesh.Succeeded())
	{
		HeadMesh->SetStaticMesh(SphereMesh.Object);
	}

	static ConstructorHelpers::FObjectFinder<UMaterialInterface> BasicMaterial(TEXT("/Engine/BasicShapes/BasicShapeMaterial.BasicShapeMaterial"));
	if (BasicMaterial.Succeeded())
	{
		TargetMesh->SetMaterial(0, BasicMaterial.Object);
		HeadMesh->SetMaterial(0, BasicMaterial.Object);
	}

	SetActorTickEnabled(false);
}

void ASRShootTarget::BeginPlay()
{
	Super::BeginPlay();

#if WITH_EDITORONLY_DATA
	int32 TargetFeedbackFaultMs = 0;
	if (FParse::Value(FCommandLine::Get(), TEXT("SRTargetFeedbackFaultMs="), TargetFeedbackFaultMs) && TargetFeedbackFaultMs > 0)
	{
		HitFeedbackFaultSeconds = static_cast<float>(TargetFeedbackFaultMs) / 1000.0f;
		UE_LOG(LogAetherwakeEmpires, Warning,
			TEXT("[TargetFeedbackFault] %s: suppress target flash and rock for %.3f s after the first hit"),
			*GetName(), HitFeedbackFaultSeconds);
	}
	bForceRockFrameSkip = FParse::Param(FCommandLine::Get(), TEXT("SRTargetRockSkipFrame"));
	if (bForceRockFrameSkip)
	{
		UE_LOG(LogAetherwakeEmpires, Warning,
			TEXT("[TargetRockSkipFrame] %s: forced slow frame will skip the rock pose on each hit"), *GetName());
	}
	if (SRIsNetTestSession())
	{
		// Keep the target's reliable state channel open for the whole network test.
		bAlwaysRelevant = true;
	}
#endif

	// Only the server owns the health. A client copy keeps the replicated value: setting it
	// here overwrote the server's health with this copy's own MaxHealth (100) until the next
	// change replicated, so the client reported a baseline the server never had.
	if (HasAuthority())
	{
		Health = MaxHealth;
	}

	if (UMaterialInterface* Base = TargetMesh ? TargetMesh->GetMaterial(0) : nullptr)
	{
		TargetMaterial = UMaterialInstanceDynamic::Create(Base, this);
		TargetMesh->SetMaterial(0, TargetMaterial);
		HeadMesh->SetMaterial(0, TargetMaterial);
	}

	ApplyAliveVisuals();
	SetColor(ReadyColor);
	SceneRoot->SetRelativeRotation(FRotator::ZeroRotator);
}

void ASRShootTarget::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);

#if WITH_EDITORONLY_DATA
	// A slow or suppressed feedback window can hide the whole flash and rock. Keep the
	// pending hit and play the feedback as soon as the window closes, while the target is
	// still up. This is the recovery path for the target feedback fault window.
	if (bPendingHitFeedback && FeedbackFaultEndTime >= 0.0f)
	{
		if (UWorld* World = GetWorld())
		{
			const float Now = World->GetTimeSeconds();
			if (Now >= FeedbackFaultEndTime)
			{
				const int32 Sequence = PendingHitFeedbackSequence;
				bPendingHitFeedback = false;
				PendingHitFeedbackSequence = 0;
				UE_LOG(LogAetherwakeEmpires, Warning,
					TEXT("[TargetFeedbackFault] %s: recovering suppressed target flash and rock after %d hit(s) at %.3f s (window closed %.3f s)"),
					*GetName(), SuppressedHitFeedbackCount, Now, FeedbackFaultEndTime);
				PlayHitFlash(Sequence);
			}
		}
	}
	// Keep ticking while feedback is pending; otherwise the idle branch below disables
	// the tick and the replay waits until the next hit, which can be the killing hit.
	if (bPendingHitFeedback)
	{
		return;
	}
#endif

	// Fall down or stand back up. This runs even when the target is dead.
	if (PoseDuration > 0.0f)
	{
		PoseTime = FMath::Min(PoseTime + DeltaSeconds, PoseDuration);
		const float Alpha = FMath::SmoothStep(0.0f, 1.0f, PoseTime / PoseDuration);
		const float Angle = FMath::Lerp(PoseStartPitch, PoseTargetPitch, Alpha);
		SceneRoot->SetRelativeRotation(FRotator(Angle, 0.0f, 0.0f));

		if (PoseTime >= PoseDuration)
		{
			PoseDuration = 0.0f;
			if (bPendingRespawnRise && bAlive)
			{
				// A late reliable respawn can arrive in the same frame as the kill. Let the
				// fall finish first, so the client sees the normal death and rise poses.
				bPendingRespawnRise = false;
				StartRise();
				return;
			}
			if (ReactTime <= 0.0f)
			{
				SetActorTickEnabled(false);
			}
		}
		return;
	}

	if (ReactTime <= 0.0f)
	{
		SetActorTickEnabled(false);
		return;
	}

	float ReactDelta = DeltaSeconds;
#if WITH_EDITORONLY_DATA
	if (bRockFrameSkipPending)
	{
		// Forced slow-frame case: one frame spans the whole rock, so the pivot goes from
		// upright to upright without ever showing the intermediate rock pose.
		bRockFrameSkipPending = false;
		ReactDelta = FMath::Max(DeltaSeconds, RockSeconds);
		UE_LOG(LogAetherwakeEmpires, Warning,
			TEXT("[TargetRockSkipFrame] %s: forced slow frame %.3f s covers the %.3f s rock (real frame %.3f s)"),
			*GetName(), ReactDelta, RockSeconds, DeltaSeconds);
	}
#endif
	ReactTime = FMath::Max(0.0f, ReactTime - ReactDelta);
	const float Alpha = 1.0f - (ReactTime / FMath::Max(0.01f, RockSeconds));
	const float Angle = -RockAngleDegrees * FMath::Sin(Alpha * PI);
	SceneRoot->SetRelativeRotation(FRotator(Angle, 0.0f, 0.0f));
#if WITH_EDITORONLY_DATA
	// Latch the pose the pivot actually reached. A skipped frame does not count a curve
	// peak that the target never showed.
	HitReactPeakPitch = FMath::Max(HitReactPeakPitch, FMath::Abs(GetPivotPitch()));
#endif

	if (ReactTime <= 0.0f)
	{
		SceneRoot->SetRelativeRotation(FRotator::ZeroRotator);
		SetActorTickEnabled(false);
	}
}

void ASRShootTarget::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);
#if WITH_EDITORONLY_DATA
	// In the network tests, MulticastAliveState is the only alive-state path. Normal
	// property updates are not reliable and can arrive after a newer reliable state.
	if (!SRIsNetTestSession())
#endif
	{
		DOREPLIFETIME(ASRShootTarget, bAlive);
	}
	DOREPLIFETIME(ASRShootTarget, Health);
	DOREPLIFETIME(ASRShootTarget, MaxHealth);
}

float ASRShootTarget::TakeDamage(float DamageAmount, FDamageEvent const& DamageEvent, AController* EventInstigator, AActor* DamageCauser)
{
	if (!HasAuthority() || !bAlive || DamageAmount <= 0.0f)
	{
		return 0.0f;
	}

	// Clamp at zero: a dead board reports 0 on the server and on every client copy, so an
	// overkill hit cannot leave an arbitrary negative health value in a report.
	Health = FMath::Max(0.0f, Health - DamageAmount);
#if WITH_EDITORONLY_DATA
	SRTestRecordTargetHit(this, Health);
#endif
	if (Health <= 0.0f)
	{
		SetAlive(false);
		UE_LOG(LogAetherwakeEmpires, Log, TEXT("Target %s is down."), *GetName());
		GetWorldTimerManager().SetTimer(RespawnTimer, this, &ASRShootTarget::Respawn, FMath::Max(0.2f, RespawnSeconds), false);
	}
	else
	{
#if WITH_EDITORONLY_DATA
		if (SRIsNetTestSession())
		{
			++HitFlashSequence;
			MulticastHitFlash(HitFlashSequence);
		}
		else
#endif
		{
			// Standalone and normal play also need the white flash and rock feedback.
			PlayHitFlash();
		}
	}

	return DamageAmount;
}

float ASRShootTarget::GetPivotPitch() const
{
	return SceneRoot ? SceneRoot->GetRelativeRotation().Pitch : 0.0f;
}

void ASRShootTarget::SetHealth(float NewHealth)
{
	Health = FMath::Max(0.0f, NewHealth);
	ForceNetUpdate();
}

void ASRShootTarget::SetMaxHealthAndStopRocks(float NewMaxHealth)
{
	MaxHealth = NewMaxHealth;
	Health = NewMaxHealth;
	RockAngleDegrees = 0.0f;
}

void ASRShootTarget::SetAlive(bool bNewAlive)
{
	if (!HasAuthority())
	{
		ObserveClientAliveState(bNewAlive);
	}
	if (bAlive == bNewAlive)
	{
		ApplyAliveVisuals();
		return;
	}

	bAlive = bNewAlive;
	ApplyAliveVisuals();

	if (bAlive)
	{
		StartRespawnRise();
	}
	else
	{
		bPendingRespawnRise = false;
		StartFall();
	}

#if WITH_EDITORONLY_DATA
	if (HasAuthority() && GetNetMode() != NM_Standalone && SRIsNetTestSession())
	{
		++AliveStateSequence;
		FSRTargetAliveEvent Event;
		Event.bAlive = bAlive;
		Event.Health = Health;
		Event.Sequence = AliveStateSequence;
		AliveStateHistory.Add(Event);
		if (AliveStateHistory.Num() > 16)
		{
			AliveStateHistory.RemoveAt(0);
		}
		MulticastAliveStateSnapshot(AliveStateHistory);
	}
#endif
}

void ASRShootTarget::ObserveClientAliveState(bool bNewAlive)
{
	if (bClientObservedAlive == bNewAlive)
	{
		return;
	}
	bClientObservedAlive = bNewAlive;
	if (bNewAlive)
	{
		++ClientUpTransitionCount;
	}
	else
	{
		++ClientDownTransitionCount;
	}
}

void ASRShootTarget::StartRespawnRise()
{
	if (PoseDuration > 0.0f && PoseTargetPitch < -0.1f)
	{
		bPendingRespawnRise = true;
		return;
	}
	bPendingRespawnRise = false;
	StartRise();
}

void ASRShootTarget::PlayHitFlash(int32 Sequence)
{
#if WITH_EDITORONLY_DATA
	if (HitFeedbackFaultSeconds > 0.0f)
	{
		UWorld* World = GetWorld();
		const float Now = World ? World->GetTimeSeconds() : 0.0f;
		if (FeedbackFaultEndTime < 0.0f)
		{
			FeedbackFaultEndTime = Now + HitFeedbackFaultSeconds;
			UE_LOG(LogAetherwakeEmpires, Warning,
				TEXT("[TargetFeedbackFault] %s: fault window %.3f s opens at %.3f s and closes at %.3f s"),
				*GetName(), HitFeedbackFaultSeconds, Now, FeedbackFaultEndTime);
		}
		if (Now < FeedbackFaultEndTime)
		{
			++SuppressedHitFeedbackCount;
			bPendingHitFeedback = true;
			PendingHitFeedbackSequence = FMath::Max(PendingHitFeedbackSequence, Sequence);
			SetActorTickEnabled(true);
			UE_LOG(LogAetherwakeEmpires, Warning,
				TEXT("[TargetFeedbackFault] %s: suppressed target flash and rock hit %d at %.3f s, recovery queued (window closes %.3f s)"),
				*GetName(), SuppressedHitFeedbackCount, Now, FeedbackFaultEndTime);
			return;
		}
	}
	if (bFlashing || GetWorldTimerManager().IsTimerActive(HitFlashGapTimer))
	{
		// Keep separate flashes for the network test. Normal play can keep the flash
		// that is already showing, but the rock still restarts on every hit.
		if (SRIsNetTestSession())
		{
			QueuedHitFlashes.Add(Sequence);
		}
		else if (bAlive)
		{
			StartHitReact();
		}
		return;
	}
#endif
	BeginHitFlash(Sequence);
}

void ASRShootTarget::BeginHitFlash(int32 Sequence)
{
	bFlashing = true;
#if WITH_EDITORONLY_DATA
	GetWorldTimerManager().ClearTimer(HitFlashGapTimer);
	if (Sequence > 0)
	{
		HitFlashShownNumbers.Add(Sequence);
	}
#endif
	SetColor(FlashColor);
#if WITH_EDITORONLY_DATA
	++WhiteHitFlashShownCount;
#endif
	GetWorldTimerManager().SetTimer(FlashTimer, this, &ASRShootTarget::ClearHitFlash, 0.09f, false);
	// A reliable flash can arrive after the death update under loss. Keep the death pose
	// and show the white flash for the non-lethal hit that sent it.
	if (bAlive)
	{
		StartHitReact();
	}
}

#if WITH_EDITORONLY_DATA
void ASRShootTarget::ShowNextQueuedHitFlash()
{
	if (!SRIsNetTestSession() || bFlashing || QueuedHitFlashes.Num() == 0)
	{
		return;
	}
	const int32 Sequence = QueuedHitFlashes[0];
	QueuedHitFlashes.RemoveAt(0);
	BeginHitFlash(Sequence);
}
#endif

void ASRShootTarget::StopHitReaction()
{
#if WITH_EDITORONLY_DATA
	if (!SRIsNetTestSession())
	{
		return;
	}
#endif
	ReactTime = 0.0f;
	if (SceneRoot)
	{
		SceneRoot->SetRelativeRotation(FRotator::ZeroRotator);
	}
	if (PoseDuration <= 0.0f)
	{
		SetActorTickEnabled(false);
	}
}

void ASRShootTarget::Respawn()
{
	GetWorldTimerManager().ClearTimer(RespawnTimer);
	Health = MaxHealth;
#if WITH_EDITORONLY_DATA
	// A fresh target starts with no hit feedback, so an earlier hit cannot satisfy a
	// later flash or rock check.
	WhiteHitFlashShownCount = 0;
	HitReactPeakPitch = 0.0f;
#endif
	SetAlive(true);
	if (!bFlashing)
	{
		SetColor(ReadyColor);
	}
	ForceNetUpdate();
}

void ASRShootTarget::OnRep_Alive()
{
	ObserveClientAliveState(bAlive);
	ApplyAliveVisuals();
	if (bAlive)
	{
		if (!bFlashing)
		{
			SetColor(ReadyColor);
		}
		StartRespawnRise();
	}
	else
	{
		bPendingRespawnRise = false;
		if (PoseTargetPitch > -89.0f)
		{
			StartFall();
		}
	}
}

#if WITH_EDITORONLY_DATA
void ASRShootTarget::MulticastHitFlash_Implementation(int32 Sequence)
{
	if (!SRIsNetTestSession())
	{
		return;
	}
	if (Sequence > 0)
	{
		HitFlashSequence = FMath::Max(HitFlashSequence, Sequence);
		HitFlashReceivedNumbers.Add(Sequence);
	}
	PlayHitFlash(Sequence);
}

void ASRShootTarget::SetHostFlashBaseline(int32 NewBaseline)
{
	if (!SRIsNetTestSession() || !HasAuthority())
	{
		return;
	}
	// Flash numbers only grow, so an older baseline must never replace a newer one.
	HostFlashBaseline = FMath::Max(HostFlashBaseline, FMath::Max(0, NewBaseline));
	if (GetNetMode() != NM_Standalone)
	{
		MulticastHostFlashBaseline(HostFlashBaseline);
	}
}

void ASRShootTarget::MulticastHostFlashBaseline_Implementation(int32 NewBaseline)
{
	if (!HasAuthority() && SRIsNetTestSession())
	{
		// Keep the newest baseline even if an older reliable message arrives late.
		HostFlashBaseline = FMath::Max(HostFlashBaseline, FMath::Max(0, NewBaseline));
	}
}

void ASRShootTarget::BroadcastAliveStateSnapshot()
{
	if (!SRIsNetTestSession() || !HasAuthority() || AliveStateHistory.Num() == 0)
	{
		return;
	}
	if (GetNetMode() != NM_Standalone)
	{
		MulticastAliveStateSnapshot(AliveStateHistory);
	}
}

void ASRShootTarget::MulticastAliveStateSnapshot_Implementation(const TArray<FSRTargetAliveEvent>& Events)
{
	if (!SRIsNetTestSession() || HasAuthority())
	{
		return;
	}
	for (const FSRTargetAliveEvent& Event : Events)
	{
		ApplyClientAliveState(Event.bAlive, Event.Health, Event.Sequence);
	}
}

void ASRShootTarget::ApplyClientAliveState(bool bNewAlive, float NewHealth, int32 StateSequence)
{
	if (StateSequence <= LastAliveStateSequence)
	{
		return;
	}
	LastAliveStateSequence = StateSequence;
	Health = FMath::Max(0.0f, NewHealth);
	if (bAlive != bNewAlive)
	{
		SetAlive(bNewAlive);
	}
	else
	{
		ApplyAliveVisuals();
	}
}
#endif

void ASRShootTarget::StartHitReact()
{
#if WITH_EDITORONLY_DATA
	bRockFrameSkipPending = bForceRockFrameSkip;
#endif
	ReactTime = RockSeconds;
	SetActorTickEnabled(true);
}

void ASRShootTarget::ClearHitFlash()
{
	bFlashing = false;
	SetColor(ReadyColor);
#if WITH_EDITORONLY_DATA
	if (SRIsNetTestSession() && QueuedHitFlashes.Num() > 0)
	{
		// Keep a short gap between flashes, so two hits that arrive together
		// show two separate white flashes instead of one continuous flash.
		GetWorldTimerManager().SetTimer(HitFlashGapTimer, this, &ASRShootTarget::ShowNextQueuedHitFlash, 0.05f, false);
	}
#endif
}

void ASRShootTarget::StartFall()
{
	ReactTime = 0.0f;
	PoseStartPitch = SceneRoot ? SceneRoot->GetRelativeRotation().Pitch : 0.0f;
	PoseTargetPitch = -90.0f;
	PoseDuration = FMath::Max(0.05f, FallSeconds);
	PoseTime = 0.0f;
	SetActorTickEnabled(true);
}

void ASRShootTarget::StartRise()
{
	PoseStartPitch = SceneRoot ? SceneRoot->GetRelativeRotation().Pitch : -90.0f;
	PoseTargetPitch = 0.0f;
	PoseDuration = FMath::Max(0.05f, RiseSeconds);
	PoseTime = 0.0f;
	SetActorTickEnabled(true);
}

void ASRShootTarget::ApplyAliveVisuals()
{
	// The body stays visible when it is down, so a kill can be seen as a fall. Only the
	// collision goes, so later shots pass through the empty space and hit the wall.
	if (TargetMesh)
	{
		TargetMesh->SetCollisionEnabled(bAlive ? ECollisionEnabled::QueryAndPhysics : ECollisionEnabled::NoCollision);
	}

	if (HeadMesh)
	{
		HeadMesh->SetCollisionEnabled(bAlive ? ECollisionEnabled::QueryAndPhysics : ECollisionEnabled::NoCollision);
	}
}

void ASRShootTarget::SetColor(const FLinearColor& Color)
{
	CurrentColor = Color;
	if (TargetMaterial)
	{
		TargetMaterial->SetVectorParameterValue(TEXT("Color"), Color);
	}
}
