#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "SRShootTarget.generated.h"

class USceneComponent;
class UStaticMeshComponent;
class UMaterialInstanceDynamic;

#if WITH_EDITORONLY_DATA
/** One ordered target death or respawn, kept so a lossy client can replay any missing state. */
USTRUCT()
struct FSRTargetAliveEvent
{
	GENERATED_BODY()

	UPROPERTY()
	bool bAlive = true;

	UPROPERTY()
	float Health = 0.0f;

	UPROPERTY()
	int32 Sequence = 0;
};
#endif

/**
 * Simple blockout target dummy: a body and a head on a floor pivot. It takes rifle damage,
 * flashes and rocks back on a hit, drops when its health is gone, and returns after a wait.
 * Code only, no art assets.
 */
UCLASS()
class AETHERWAKEEMPIRES_API ASRShootTarget : public AActor
{
	GENERATED_BODY()

public:
	ASRShootTarget();

	virtual void BeginPlay() override;
	virtual void Tick(float DeltaSeconds) override;
	virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;
	virtual float TakeDamage(float DamageAmount, struct FDamageEvent const& DamageEvent, AController* EventInstigator, AActor* DamageCauser) override;

	/** Root on the floor, so the dummy rocks back around its feet. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Target")
	TObjectPtr<USceneComponent> SceneRoot;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Target")
	TObjectPtr<UStaticMeshComponent> TargetMesh;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Target")
	TObjectPtr<UStaticMeshComponent> HeadMesh;

	UPROPERTY(EditAnywhere, Replicated, Category = "Target")
	float MaxHealth = 100.0f;

	UPROPERTY(EditAnywhere, Category = "Target")
	float RespawnSeconds = 2.0f;

	UPROPERTY(EditAnywhere, Category = "Target")
	float RockAngleDegrees = 9.0f;

	UPROPERTY(EditAnywhere, Category = "Target")
	float RockSeconds = 0.22f;

	/** Time to fall flat when the health is gone. */
	UPROPERTY(EditAnywhere, Category = "Target")
	float FallSeconds = 0.45f;

	/** Time to stand back up on respawn. */
	UPROPERTY(EditAnywhere, Category = "Target")
	float RiseSeconds = 0.35f;

	UFUNCTION(BlueprintPure, Category = "Target")
	bool IsAlive() const { return bAlive; }

	/** Range use: never drops or rocks, so a long burst keeps the same hit surface. */
	void SetMaxHealthAndStopRocks(float NewMaxHealth);

	/** True for the 0.09 s white hit flash. */
	UFUNCTION(BlueprintPure, Category = "Target")
	bool IsFlashing() const { return bFlashing; }

	/** True while the hit rock is moving the pivot. */
	UFUNCTION(BlueprintPure, Category = "Target")
	bool IsRocking() const { return bAlive && PoseDuration <= 0.0f && ReactTime > 0.0f; }

	/** Colour currently on the target. */
	UFUNCTION(BlueprintPure, Category = "Target")
	FLinearColor GetCurrentColor() const { return CurrentColor; }

	UFUNCTION(BlueprintPure, Category = "Target")
	float GetHealth() const { return Health; }

	/** Rock angle on the floor pivot in degrees. Zero when the dummy stands still. */
	UFUNCTION(BlueprintPure, Category = "Target")
	float GetPivotPitch() const;

	/** Sets the replicated health value and marks it for update. */
	void SetHealth(float NewHealth);

	/** Changes the alive state and starts the matching fall or rise pose. */
	void SetAlive(bool bNewAlive);

	/** Plays the white hit flash and, while alive, the rock feedback for a hit event. */
	void PlayHitFlash(int32 Sequence = 0);

	/** Stops the hit rock and returns the pivot to upright. */
	void StopHitReaction();

	/** Restores full health, stands the dummy up, and marks it for update. */
	void Respawn();

	/** Sets the target colour. */
	void SetColor(const FLinearColor& Color);

	/** Starts the flat death fall. */
	void StartFall();

	/** Starts standing the dummy back up. */
	void StartRise();

#if WITH_EDITORONLY_DATA
	/** Largest absolute actual pivot pitch reached by hit reactions since the last reset. */
	float GetHitReactPeakPitch() const { return HitReactPeakPitch; }
	void ResetHitReactPeakPitch() { HitReactPeakPitch = 0.0f; }

	/** Count of white hit flashes actually shown, latched across frames. */
	int32 GetWhiteHitFlashShownCount() const { return WhiteHitFlashShownCount; }

	/** Client-side alive transitions latched from the reliable alive state, not frame samples. */
	int32 GetClientDownTransitionCount() const { return ClientDownTransitionCount; }
	int32 GetClientUpTransitionCount() const { return ClientUpTransitionCount; }

	/** Reliable flash state for the network tests. Every shown flash plays white. */
	int32 GetHitFlashLastSeen() const { return HitFlashSequence; }
	int32 GetHitFlashReceivedCount() const { return HitFlashReceivedNumbers.Num(); }
	int32 GetHitFlashShownCount() const { return HitFlashShownNumbers.Num(); }
	int32 GetHitFlashMissedCount() const { return FMath::Max(0, HitFlashSequence - HitFlashReceivedNumbers.Num()); }
	bool HasHitFlashReceivedNumber(int32 Number) const { return HitFlashReceivedNumbers.Contains(Number); }
	bool HasHitFlashShownNumber(int32 Number) const { return HitFlashShownNumbers.Contains(Number); }
	int32 GetHostFlashBaseline() const { return HostFlashBaseline; }
	void SetHostFlashBaseline(int32 NewBaseline);
	void BroadcastAliveStateSnapshot();
#else
	float GetHitReactPeakPitch() const { return 0.0f; }
	void ResetHitReactPeakPitch() {}
	int32 GetClientDownTransitionCount() const { return 0; }
	int32 GetClientUpTransitionCount() const { return 0; }
	int32 GetHitFlashLastSeen() const { return 0; }
	int32 GetHitFlashReceivedCount() const { return 0; }
	int32 GetHitFlashShownCount() const { return 0; }
	int32 GetHitFlashMissedCount() const { return 0; }
	int32 GetWhiteHitFlashShownCount() const { return 0; }
	bool HasHitFlashReceivedNumber(int32) const { return false; }
	bool HasHitFlashShownNumber(int32) const { return false; }
	int32 GetHostFlashBaseline() const { return -1; }
	void SetHostFlashBaseline(int32) {}
	void BroadcastAliveStateSnapshot() {}
#endif

	static const FLinearColor ReadyColor;

protected:
	UFUNCTION()
	void OnRep_Alive();

	/** Latch a normal replicated alive change even if a later update arrives in the same frame. */
	void ObserveClientAliveState(bool bNewAlive);
	/** Start the rise at once, or after a fall that is still running on this client. */
	void StartRespawnRise();

	int32 ClientDownTransitionCount = 0;
	int32 ClientUpTransitionCount = 0;
	bool bClientObservedAlive = true;
	bool bPendingRespawnRise = false;

#if WITH_EDITORONLY_DATA
	// Reliable: a dropped packet must not cost the client the hit feedback. A late flash
	// still shows white without changing a dead target's pose. The sequence numbers each
	// flash the host sends.
	UFUNCTION(NetMulticast, Reliable)
	void MulticastHitFlash(int32 Sequence);

	UFUNCTION(NetMulticast, Reliable)
	void MulticastHostFlashBaseline(int32 NewBaseline);

	// Reliable and ordered: the only alive-state path in network tests. Each message carries
	// the full ordered history, so a client replays any missing death or respawn in order.
	UFUNCTION(NetMulticast, Reliable)
	void MulticastAliveStateSnapshot(const TArray<FSRTargetAliveEvent>& Events);

	void ApplyClientAliveState(bool bNewAlive, float NewHealth, int32 StateSequence);

	int32 AliveStateSequence = 0;
	int32 LastAliveStateSequence = 0;
	TArray<FSRTargetAliveEvent> AliveStateHistory;
	float HitReactPeakPitch = 0.0f;
	int32 WhiteHitFlashShownCount = 0;
	/** Test fault: suppress target flash and rock for this long after the first hit. */
	float HitFeedbackFaultSeconds = 0.0f;
	float FeedbackFaultEndTime = -1.0f;
	bool bPendingHitFeedback = false;
	/** Test fault: force one slow frame that spans the whole rock pose. */
	bool bForceRockFrameSkip = false;
	bool bRockFrameSkipPending = false;
	int32 PendingHitFeedbackSequence = 0;
	int32 SuppressedHitFeedbackCount = 0;
	int32 HitFlashSequence = 0;
	/** Server flash sequence before the host shot; reliable multicast, kept monotonic. */
	int32 HostFlashBaseline = -1;
	TSet<int32> HitFlashReceivedNumbers;
	TSet<int32> HitFlashShownNumbers;
	TArray<int32> QueuedHitFlashes;
	FTimerHandle HitFlashGapTimer;
#endif

	void ApplyAliveVisuals();
	void ClearHitFlash();
	void BeginHitFlash(int32 Sequence);
#if WITH_EDITORONLY_DATA
	void ShowNextQueuedHitFlash();
#endif
	void StartHitReact();

	UPROPERTY(ReplicatedUsing = OnRep_Alive)
	bool bAlive = true;

	bool bFlashing = false;
	FLinearColor CurrentColor = FLinearColor::White;

	UPROPERTY(Transient)
	TObjectPtr<UMaterialInstanceDynamic> TargetMaterial;

	/** Replicated so a client can see the damage its own bolt caused. */
	UPROPERTY(Replicated)
	float Health = 0.0f;

	float ReactTime = 0.0f;
	float PoseTime = 0.0f;
	float PoseDuration = 0.0f;
	float PoseStartPitch = 0.0f;
	float PoseTargetPitch = 0.0f;
	FTimerHandle RespawnTimer;
	FTimerHandle FlashTimer;

	static const FLinearColor FlashColor;
};
