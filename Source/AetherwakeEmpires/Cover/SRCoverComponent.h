#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "Cover/SRCoverTypes.h"
#include "SRCoverComponent.generated.h"

class ASRCoverActor;
class ASRMarineCharacter;
class UAnimMontage;
class UCharacterMovementComponent;

/**
 * Full Gears-style cover behaviour for the Marine: detect, snap, slide along the face,
 * lean, vault, and cover-to-cover dash. Movement input is taken over while in cover.
 */
UCLASS(ClassGroup = (AetherwakeEmpires), meta = (BlueprintSpawnableComponent))
class AETHERWAKEEMPIRES_API USRCoverComponent : public UActorComponent
{
	GENERATED_BODY()

public:
	USRCoverComponent();

	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;
	virtual void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction) override;
	virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;

	/** Find cover in the approach direction and snap to the best free slot. */
	bool TryEnterCover(const FVector& ApproachDirection);

	/** Leave cover and release the slot. */
	void ExitCover();

	/** Owner only. Adopt the cover and slot the server accepted after a predicted snap. */
	void ConfirmEnterCover(ASRCoverActor* CoverActor, int32 SlotIndex);

	/** Owner only. Drop a predicted snap the server did not take. */
	void CancelPredictedCover();

	/** Climb over vaultable cover. Returns false when the cover is too high for this armor. */
	bool TryVault();

	/** Dash from the current cover to another cover in the given direction. */
	bool TryCoverToCover(const FVector& Direction);

	/** -1 .. 1 along the cover face, positive = the player's right. Called every frame from movement input. */
	void MoveAlongCover(float Axis);

	/** -1 .. 1 camera lean. Only matters while aiming. */
	void SetLeanInput(float Value);

	bool IsInCover() const { return CoverState == ESRCoverState::InCover; }
	ESRCoverState GetCoverState() const { return CoverState; }
	ESRCoverType GetCoverType() const { return CoverType; }
	float GetLeanAmount() const { return LeanAmount; }
	ASRCoverActor* GetCurrentCover() const { return CurrentCover; }
	float GetCoverOffset() const { return CoverOffset; }
	/** Real vault montage on the Marine skeleton. Its play length sets the vault time. */
	UAnimMontage* GetVaultMontage() const { return VaultMontage; }
	/** Seconds for the current vault, taken from the montage play length or the tunable fallback. */
	float GetVaultMoveDuration() const { return VaultMoveDuration; }
	/** True when the vault follows root motion from the real AM_Vault montage. */
	bool UsesAnimationVault() const { return bUsesAnimationVault; }
	FSRCoverSlot GetCurrentSlot() const;
	void HandleOwnerDied();

protected:
	UFUNCTION()
	void OnRep_CoverState();

	UFUNCTION()
	void OnRep_CurrentSlotIndex();

	/** Owner only. Put this copy on the server's stop point after a blocked dash. */
	UFUNCTION()
	void OnRep_DashBlock();

	/** Put the predicted offset on the server's slot, after a snap or a dash arrival. */
	void AlignOffsetToServerSlot();
	/** Drop the pending predicted snap and its saved fields. */
	void ClearPendingEnter();

	ASRCoverActor* ScanForCover(const FVector& ApproachDirection, int32& OutSlotIndex) const;

	/** True when a straight capsule sweep from the Marine to the destination hits something. */
	bool IsPathBlocked(const FVector& Destination) const;
	void SnapToCover(ASRCoverActor* CoverActor, int32 SlotIndex);
	void DetachFromCover(bool bReleaseSlot);
	/** Clear the cover correction ignore unless a slide owns it. */
	void ClearClientIgnoreMovementCorrections();
	void ApplyCoverPlacement();
	/** True when a cover uses the low-ready crouch stance: low cover and tall walls the raised
	 *  standing hold cannot clear. */
	bool UsesLowReadyStance(const ASRCoverActor* Cover) const;
	/** True when a tall cover uses the raised standing hold: the Marine stands and aims over
	 *  the rim. */
	bool UsesRaisedStandingStance(const ASRCoverActor* Cover) const;
	/** Snap gap from a cover face: the base gap plus the stand-back for a tall wall. */
	float GetCoverStandGap(const ASRCoverActor* Cover) const;
	void UpdateLean(float DeltaSeconds);
	void UpdateCoverMovement(float DeltaSeconds);
	void UpdateCoverToCover(float DeltaSeconds);
	void UpdateVaultMove(float DeltaSeconds);
	/** Sample the AM_Vault root motion, fitted to the cover landing point, at path progress S. */
	FVector SampleVaultRootMotion(float S) const;
	/** Smooth progress along the root motion path for normalized vault time U. */
	float VaultPathProgress(float U) const;
	/** Clearance lift weight: zero outside the cover and one across the capsule crossover. */
	float VaultClearanceWeight(float S) const;

	ASRMarineCharacter* GetMarine() const;
	UCharacterMovementComponent* GetMove() const;
	bool IsAuthoritative() const;
	/** True on the machine that owns this Marine, including a remote client. */
	bool IsOwnerLocallyControlled() const;

	/** Called after the cover state changes, so a test subclass can record local state entry. */
	virtual void OnCoverStateChanged(ESRCoverState NewState);
	/** Set the local state and remember it, so the owner can keep it over stale server state. */
	void SetCoverState(ESRCoverState NewState);
	UPROPERTY(ReplicatedUsing = OnRep_CoverState)
	ESRCoverState CoverState = ESRCoverState::None;

	/** Owner's predicted state. Replicated CoverState can arrive late and be older than this. */
	ESRCoverState LocalCoverState = ESRCoverState::None;

	UPROPERTY(Replicated)
	ESRCoverType CoverType = ESRCoverType::None;

	UPROPERTY(Replicated)
	TObjectPtr<ASRCoverActor> CurrentCover = nullptr;

	/** The owner aligns its predicted offset when the server's slot changes. */
	UPROPERTY(ReplicatedUsing = OnRep_CurrentSlotIndex)
	int32 CurrentSlotIndex = INDEX_NONE;

	/** Position along the cover face, measured from the cover centre. */
	UPROPERTY(Replicated)
	float CoverOffset = 0.0f;
	/** Current slide speed along the face, so the slide can ease in and out. */
	float SlideVelocity = 0.0f;

	UPROPERTY(Replicated)
	float LeanAmount = 0.0f;

	UPROPERTY(Replicated)
	FVector CoverSurfacePoint = FVector::ZeroVector;

	UPROPERTY(Replicated)
	FVector CoverNormal = FVector::ForwardVector;

	UPROPERTY()
	TObjectPtr<ASRCoverActor> CoverToCoverTarget = nullptr;

	int32 CoverToCoverSlot = INDEX_NONE;

	/** Scripted dash: both machines cover this line in the same fixed time. */
	FVector DashStartLocation = FVector::ZeroVector;
	FVector DashTargetLocation = FVector::ZeroVector;
	float DashDuration = 1.0f;

	/**
	 * Real vault montage on the Marine skeleton. Its root motion drives the vault path, and
	 * the montage plays through the Marine single-node animation instance.
	 */
	UPROPERTY(EditDefaultsOnly, Category = "Cover")
	TObjectPtr<UAnimMontage> VaultMontage;
	FVector VaultStartLocation = FVector::ZeroVector;
	FVector VaultTargetLocation = FVector::ZeroVector;
	/** True when the rigged Marine mesh and AM_Vault root motion drive the vault path. */
	bool bUsesAnimationVault = false;
	/** Rotation that lines up the montage root motion with the cover forward direction. */
	FQuat VaultRootAlignment = FQuat::Identity;
	/** Scale that fits the montage horizontal root motion to the landing point. */
	float VaultRootScale = 1.0f;
	/** Root path progress range where the capsule overlaps the cover footprint. */
	float VaultOverlapStartS = 0.0f;
	float VaultOverlapEndS = 1.0f;
	/** World Z the capsule centre must reach to clear the cover top with the tunable margin. */
	float VaultClearanceZ = 0.0f;
	/** World Z of the scripted fallback crossing, high enough for the capsule bottom to clear the cover top. */
	float VaultApexZ = 0.0f;
	/** Time fractions for the rise and cross parts of the scripted fallback path. */
	float VaultRiseEnd = 0.0f;
	float VaultCrossEnd = 1.0f;
	/** Set when TryVault built the landing path on this machine, so an owner can run it locally. */
	bool bHasLocalVault = false;

	/**
	 * Where the server's dash stopped on a blocker. The owner moves its copy there, because each
	 * copy sweeps its own world and a late blocker is seen at different times.
	 */
	UPROPERTY(Replicated)
	FVector DashBlockStop = FVector::ZeroVector;

	/** Bumped by the server on every blocked dash, so the owner applies each stop once. */
	UPROPERTY(ReplicatedUsing = OnRep_DashBlock)
	int32 DashBlockSeq = 0;
	int32 AppliedDashBlockSeq = 0;

	/** The owner just arrived from a dash and waits for the server's slot to align. */
	bool bAwaitingDashSlot = false;

	/** Set on the owner when the server's accepted cover and slot arrive. */
	bool bServerConfirmedCover = false;
	/** Set while a predicted owner snap waits for the server's accept or refuse result. */
	bool bAwaitingEnterResult = false;
	/** Predicted snap fields, restored if an older replicated cover state arrives first. */
	UPROPERTY()
	TObjectPtr<ASRCoverActor> PredictedEnterCover = nullptr;
	int32 PredictedEnterSlot = INDEX_NONE;
	ESRCoverType PredictedEnterType = ESRCoverType::None;
	FVector PredictedEnterSurfacePoint = FVector::ZeroVector;
	FVector PredictedEnterNormal = FVector::ZeroVector;
	float PredictedEnterOffset = 0.0f;
	float VaultElapsed = 0.0f;
	float VaultMoveDuration = 0.55f;

	float LeanInput = 0.0f;
	float MoveAxis = 0.0f;
	float CoverToCoverElapsed = 0.0f;
	/** The scripted point of the last dash frame, and whether a blocker stopped the dash. */
	bool bDashBlocked = false;
};
