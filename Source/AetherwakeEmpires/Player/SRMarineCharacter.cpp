#include "Player/SRMarineCharacter.h"

#include "AI/SRDifficulty.h"
#include "AI/SREnemyCharacter.h"
#include "Animation/AnimEnums.h"
#include "Animation/AnimInstance.h"
#include "Animation/AnimMontage.h"
#include "Animation/AnimSequence.h"
#include "Animation/AnimSingleNodeInstance.h"
#include "Animation/SRArmIK.h"
#include "Camera/CameraComponent.h"
#include "Camera/PlayerCameraManager.h"
#include "Components/CapsuleComponent.h"
#include "Components/InputComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/SpotLightComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Cover/SRCoverComponent.h"
#include "Engine/DamageEvents.h"
#include "Engine/LocalPlayer.h"
#include "Engine/SkeletalMesh.h"
#include "Animation/Skeleton.h"
#include "Engine/StaticMesh.h"
#include "EngineUtils.h"
#include "EnhancedInputComponent.h"
#include "EnhancedInputSubsystems.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/SpringArmComponent.h"
#include "Game/SRGameMode.h"
#include "Game/SRPlayerController.h"
#include "Game/SRPlayerState.h"
#include "InputAction.h"
#include "InputActionValue.h"
#include "InputMappingContext.h"
#include "InputModifiers.h"
#include "Kismet/GameplayStatics.h"
#include "Loadout/SRCustomizationRuntime.h"
#include "Loadout/SRLoadoutDataAsset.h"
#include "Materials/MaterialInterface.h"
#include "Misc/CommandLine.h"
#include "Net/UnrealNetwork.h"
#include "Player/SRHeavyStepCameraShake.h"
#include "Player/SRMarineProfile.h"
#include "Player/SRMetaProgression.h"
#include "Player/SRMarineMovementComponent.h"
#include "SRTunables.h"
#include "AetherwakeEmpires.h"
#include "UObject/ConstructorHelpers.h"
#include "Weapons/SRFireCameraShake.h"
#include "Weapons/SRGrenade.h"
#include "Weapons/SRImpactEffect.h"
#include "Weapons/SRPlasmaWeapon.h"
#include "Weapons/SRProjectileWeapon.h"
#include "Weapons/SRRifle.h"
#include "Station/SRLootCrate.h"
#include "Station/SRStationObjective.h"
#include "Station/SRWeaponBench.h"
#include "Weapons/SRWeaponBase.h"
#include "Weapons/SRWeaponCatalog.h"
#include "Weapons/SRWeaponInventoryComponent.h"

void USRMarineSkeletalMeshComponent::FinalizeBoneTransform()
{
	// Keep the arm bone lengths and joint angles natural after each body clip evaluation.
	SRArmIK::ApplyToPose(this);
	Super::FinalizeBoneTransform();
}

ASRMarineCharacter::ASRMarineCharacter(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer
		.SetDefaultSubobjectClass<USRMarineMovementComponent>(ACharacter::CharacterMovementComponentName)
		.SetDefaultSubobjectClass<USRMarineSkeletalMeshComponent>(ACharacter::MeshComponentName))
{
	PrimaryActorTick.bCanEverTick = true;
	bReplicates = true;

	GetCapsuleComponent()->InitCapsuleSize(45.0f, 96.0f);

	bUseControllerRotationYaw = true;
	bUseControllerRotationPitch = false;
	bUseControllerRotationRoll = false;

	UCharacterMovementComponent* Move = GetCharacterMovement();
	Move->bOrientRotationToMovement = false;
	Move->bUseControllerDesiredRotation = false;
	Move->NavAgentProps.bCanCrouch = true;
	Move->MaxWalkSpeed = 430.0f;
	Move->MaxWalkSpeedCrouched = 250.0f;
	Move->AirControl = 0.35f;
	Move->BrakingDecelerationWalking = 2200.0f;
	Move->GravityScale = 1.7f;
	Move->JumpZVelocity = 460.0f;
	Move->bCanWalkOffLedgesWhenCrouching = true;

	CameraBoom = CreateDefaultSubobject<USpringArmComponent>(TEXT("CameraBoom"));
	CameraBoom->SetupAttachment(GetCapsuleComponent());
	CameraBoom->TargetArmLength = 240.0f;
	CameraBoom->bUsePawnControlRotation = true;
	CameraBoom->bEnableCameraLag = true;
	CameraBoom->CameraLagSpeed = 12.0f;
	CameraBoom->SocketOffset = FVector(0.0f, 0.0f, 60.0f);
	CameraBoom->bDoCollisionTest = true;

	Camera = CreateDefaultSubobject<UCameraComponent>(TEXT("Camera"));
	Camera->SetupAttachment(CameraBoom, USpringArmComponent::SocketName);
	Camera->bUsePawnControlRotation = false;
	Camera->FieldOfView = 90.0f;

	BodyMesh = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("BodyMesh"));
	BodyMesh->SetupAttachment(GetCapsuleComponent());
	BodyMesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	BodyMesh->SetGenerateOverlapEvents(false);
	BodyMesh->SetRelativeLocation(FVector(0.0f, 0.0f, -2.0f));

	static ConstructorHelpers::FObjectFinder<UStaticMesh> CylinderMesh(TEXT("/Engine/BasicShapes/Cylinder.Cylinder"));
	if (CylinderMesh.Succeeded())
	{
		BodyMesh->SetStaticMesh(CylinderMesh.Object);
	}
	BodyMesh->SetRelativeScale3D(FVector(0.9f, 0.9f, 1.9f));

	// Helmet flashlight: a narrow cone from the side of the helmet. It starts off and
	// takes its brightness, range and cone angles from the tuning settings.
	HelmetFlashlight = CreateDefaultSubobject<USpotLightComponent>(TEXT("HelmetFlashlight"));
	HelmetFlashlight->SetupAttachment(GetCapsuleComponent());
	HelmetFlashlight->SetRelativeLocation(FVector(20.0f, 18.0f, 70.0f));
	HelmetFlashlight->SetMobility(EComponentMobility::Movable);
	HelmetFlashlight->SetCastShadows(true);
	HelmetFlashlight->SetLightColor(FLinearColor(0.92f, 0.96f, 1.0f));
	HelmetFlashlight->SetVisibility(false);

	// Real rigged Marine mesh setup. The mesh and vault assets load at BeginPlay so the
	// class default does not hold content packages that asset tooling needs to replace.
	// Keep the cylinder as a fallback when the content assets are missing.
	if (USkeletalMeshComponent* CharacterMesh = GetMesh())
	{
		CharacterMesh->SetRelativeLocation(FVector(0.0f, 0.0f, -96.0f));
		CharacterMesh->SetRelativeRotation(FRotator(0.0f, -90.0f, 0.0f));
		CharacterMesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		CharacterMesh->SetGenerateOverlapEvents(false);
		CharacterMesh->SetAnimationMode(EAnimationMode::AnimationSingleNode);
	}
	CoverComponent = CreateDefaultSubobject<USRCoverComponent>(TEXT("CoverComponent"));
	WeaponInventory = CreateDefaultSubobject<USRWeaponInventoryComponent>(TEXT("WeaponInventory"));

	Health = 200.0f;
}

void ASRMarineCharacter::BeginPlay()
{
	Super::BeginPlay();

	// Warm the local bullet mark pool before any shot so the impact material shader is ready.
	if (UWorld* World = GetWorld())
	{
		if (GetNetMode() != NM_DedicatedServer)
		{
			ASRBulletMarkPool::FindOrCreate(World);
		}
	}

	// Focused test switch: simulate an always-relevant Marine without changing normal play.
	if (FParse::Param(FCommandLine::Get(), TEXT("SRMarineAlwaysRelevantTest")))
	{
		bAlwaysRelevant = true;
	}

	const USRTunables& Settings = USRTunables::Get();

	if (HasAuthority())
	{
		const FSRMarineProfile& SavedProfile = FSRMarineProfileStore::Get().GetProfile();
		const int32 PresetCount = USRTunables::GetPresetCount();
		int32 PresetIndex = FMath::Clamp(SavedProfile.LoadoutPreset, 0, FMath::Max(0, PresetCount - 1));
		bool bPresetOverridden = false;
		FString PresetOverride;
		if (FParse::Value(FCommandLine::Get(), TEXT("SRLoadoutPreset="), PresetOverride) && !PresetOverride.IsEmpty())
		{
			int32 MatchedIndex = INDEX_NONE;
			if (PresetOverride.IsNumeric())
			{
				MatchedIndex = FCString::Atoi(*PresetOverride);
			}
			else
			{
				for (int32 Candidate = 0; Candidate < PresetCount; ++Candidate)
				{
					const FSRLoadoutPreset& CandidatePreset = USRTunables::GetPreset(Candidate);
					const bool bMatches = CandidatePreset.PresetId.ToString().Equals(PresetOverride, ESearchCase::IgnoreCase)
						|| CandidatePreset.DisplayName.Equals(PresetOverride, ESearchCase::IgnoreCase)
						|| USRLoadoutDataAsset::GetOutfitId(CandidatePreset.ArmorTier).ToString().Equals(PresetOverride, ESearchCase::IgnoreCase)
						|| (CandidatePreset.ArmorTier == ESRArmorTier::Light && PresetOverride.Equals(TEXT("light"), ESearchCase::IgnoreCase))
						|| (CandidatePreset.ArmorTier == ESRArmorTier::Medium && PresetOverride.Equals(TEXT("medium"), ESearchCase::IgnoreCase))
						|| (CandidatePreset.ArmorTier == ESRArmorTier::Heavy && PresetOverride.Equals(TEXT("heavy"), ESearchCase::IgnoreCase));
					if (bMatches)
					{
						MatchedIndex = Candidate;
						break;
					}
				}
			}
			if (MatchedIndex >= 0 && MatchedIndex < PresetCount)
			{
				PresetIndex = MatchedIndex;
				bPresetOverridden = true;
				UE_LOG(LogAetherwakeEmpires, Log, TEXT("Loadout preset override from command line: %s -> index %d"), *PresetOverride, PresetIndex);
			}
			else
			{
				UE_LOG(LogAetherwakeEmpires, Warning, TEXT("Loadout preset override '%s' is invalid; using default index %d."), *PresetOverride, PresetIndex);
			}
		}
		ApplyLoadout(USRTunables::GetPreset(PresetIndex));
		if (!bPresetOverridden)
		{
			if (!SavedProfile.OutfitId.IsNone() && USRCustomizationLibrary::FindOutfit(SavedProfile.OutfitId))
			{
				ApplyLoadoutOutfit(SavedProfile.OutfitId);
			}
			if (!SavedProfile.PaletteId.IsNone() && USRCustomizationLibrary::FindPalette(SavedProfile.PaletteId))
			{
				ApplyLoadoutPalette(SavedProfile.PaletteId);
			}
		}
		Health = GetMaxHealth();
		FlashlightChargeSeconds = Settings.FlashlightBatteryLifeSeconds;
		SpareBatteries = 0;
		bFlashlightOn = false;
		SpawnDefaultWeapon();
		if (!bPresetOverridden && !SavedProfile.WeaponId.IsNone() && SRWeaponCatalog::FindWeapon(SavedProfile.WeaponId))
		{
			EquipWeaponById(SavedProfile.WeaponId);
		}
		RefreshSkillEffects();
	}
	else
	{
		ApplyCustomizationToMesh();
	}

	ApplyMovementSpeeds();
	ApplyFlashlightSettings();

	UE_LOG(LogAetherwakeEmpires, Log, TEXT("%s deployed. Armor=%d"), *GetName(), static_cast<int32>(ArmorTier));
}

bool ASRMarineCharacter::IsNetRelevantFor(const AActor* RealViewer, const AActor* ViewTarget, const FVector& SrcLocation) const
{
	if (bImpactTestNetIrrelevant && !bAlwaysRelevant)
	{
		return false;
	}
	return Super::IsNetRelevantFor(RealViewer, ViewTarget, SrcLocation);
}

void ASRMarineCharacter::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);

	DOREPLIFETIME(ASRMarineCharacter, Health);
	DOREPLIFETIME(ASRMarineCharacter, ArmorTier);
	DOREPLIFETIME(ASRMarineCharacter, LoadoutSpeedScale);
	DOREPLIFETIME(ASRMarineCharacter, LoadoutVaultScale);
	DOREPLIFETIME(ASRMarineCharacter, LoadoutDamageResistance);
	DOREPLIFETIME(ASRMarineCharacter, LoadoutOutfitId);
	DOREPLIFETIME(ASRMarineCharacter, LoadoutPaletteId);
	// The owner predicts sprint from its own key. A late server value must not clear it during a slide start.
	DOREPLIFETIME_CONDITION(ASRMarineCharacter, bIsSprinting, COND_SkipOwner);
	// The owner predicts its own slide; a replicated server state must not cut its timer short.
	DOREPLIFETIME_CONDITION(ASRMarineCharacter, bIsSliding, COND_SkipOwner);
	DOREPLIFETIME(ASRMarineCharacter, SlideStartAckSeq);
	DOREPLIFETIME(ASRMarineCharacter, bIsAiming);
	DOREPLIFETIME(ASRMarineCharacter, bCoverCrouching);
	DOREPLIFETIME(ASRMarineCharacter, bCoverStanding);
	DOREPLIFETIME(ASRMarineCharacter, GrenadeCount);
	DOREPLIFETIME(ASRMarineCharacter, FlashBlindRemaining);
	DOREPLIFETIME(ASRMarineCharacter, bFlashlightOn);
	DOREPLIFETIME(ASRMarineCharacter, FlashlightChargeSeconds);
	DOREPLIFETIME(ASRMarineCharacter, SpareBatteries);
	DOREPLIFETIME(ASRMarineCharacter, EquippedWeapon);
	DOREPLIFETIME(ASRMarineCharacter, ReplicatedStationNotice);
}

void ASRMarineCharacter::OnRep_EquippedWeapon()
{
	if (EquippedWeapon)
	{
		EquippedWeapon->SetEquippedBy(this);
	}
}

void ASRMarineCharacter::OnRep_StationNotice()
{
	StationNotice = ReplicatedStationNotice.Text;
	const UWorld* World = GetWorld();
	StationNoticeUntil = (World ? World->GetTimeSeconds() : 0.0f)
		+ FMath::Max(0.1f, ReplicatedStationNotice.Duration);
	UE_LOG(LogAetherwakeEmpires, Log, TEXT("[Station] %s"), *StationNotice);
}

void ASRMarineCharacter::OnRep_Loadout()
{
	// Armor tier selects the rigged mesh. Reapply the palette after the swap.
	ApplyCustomizationToMesh();
	ApplyMovementSpeeds();
}

void ASRMarineCharacter::OnRep_Customization()
{
	ApplyCustomizationToMesh();
}

void ASRMarineCharacter::OnRep_Health(float PreviousHealth)
{
	UE_LOG(LogAetherwakeEmpires, Verbose, TEXT("%s health %.0f -> %.0f"), *GetName(), PreviousHealth, Health);
}

void ASRMarineCharacter::OnRep_Flashlight()
{
	UpdateFlashlightVisual();
}

// ---------------------------------------------------------------------------- setup

bool ASRMarineCharacter::HasSkeletalMarineMesh() const
{
	const USkeletalMeshComponent* CharacterMesh = GetMesh();
	return CharacterMesh && CharacterMesh->GetSkeletalMeshAsset() != nullptr;
}

bool ASRMarineCharacter::IsVaultAnimationPlaying() const
{
	const USkeletalMeshComponent* CharacterMesh = GetMesh();
	// A looping body montage plays after the vault ends. Only report playing while the
	// vault is active, or remote copies never settle back to the idle body clip.
	return bVaultAnimationActive && CharacterMesh && CharacterMesh->IsPlaying();
}

bool ASRMarineCharacter::IsBodyAnimationPlaying() const
{
	const USkeletalMeshComponent* CharacterMesh = GetMesh();
	return !bVaultAnimationActive && ActiveBodyAnimationMontage != nullptr
		&& CharacterMesh && CharacterMesh->IsPlaying();
}

float ASRMarineCharacter::GetBodyAnimationPosition() const
{
	if (const USkeletalMeshComponent* CharacterMesh = GetMesh())
	{
		if (const UAnimSingleNodeInstance* SingleNode = Cast<UAnimSingleNodeInstance>(CharacterMesh->GetAnimInstance()))
		{
			return SingleNode->GetCurrentTime();
		}
	}
	return 0.0f;
}

float ASRMarineCharacter::GetBodyAnimationLength() const
{
	return ActiveBodyAnimationMontage ? ActiveBodyAnimationMontage->GetPlayLength() : 0.0f;
}

bool ASRMarineCharacter::HasVaultMontage() const
{
	return VaultMontage != nullptr && VaultMontage->GetSkeleton() != nullptr;
}

void ASRMarineCharacter::ResolveMarineMesh()
{
	USkeletalMeshComponent* CharacterMesh = GetMesh();
	if (!CharacterMesh)
	{
		return;
	}
	FString MeshPath = USRCustomizationLibrary::GetOutfitMeshPath(LoadoutOutfitId);
	if (MeshPath.IsEmpty())
	{
		MeshPath = USRLoadoutDataAsset::GetMeshPath(ArmorTier);
	}
	USkeletalMesh* MarineMesh = LoadObject<USkeletalMesh>(nullptr, *MeshPath);
	if (!MarineMesh)
	{
		UE_LOG(LogAetherwakeEmpires, Warning,
			TEXT("Marine mesh %s is missing for outfit %s (armor tier %d); using the Light mesh."),
			*MeshPath, *LoadoutOutfitId.ToString(), static_cast<int32>(ArmorTier));
		MarineMesh = LoadObject<USkeletalMesh>(nullptr,
			TEXT("/Game/Characters/Marine/SK_Chr_Marine_Light.SK_Chr_Marine_Light"));
	}
	if (!MarineMesh)
	{
		return;
	}
	if (CharacterMesh->GetSkeletalMeshAsset() != MarineMesh)
	{
		CharacterMesh->SetSkeletalMesh(MarineMesh);
		CharacterMesh->SetAnimationMode(EAnimationMode::AnimationSingleNode);
		ResetBodyAnimationState();
		// SetSkeletalMesh puts the asset material back on every slot. Reapply the
		// selected palette here so a mesh swap keeps the outfit color.
		if (!LoadoutPaletteId.IsNone() && USRCustomizationLibrary::CanApplyPalette(LoadoutOutfitId, LoadoutPaletteId))
		{
			AppliedPaletteMaterial = USRCustomizationLibrary::ApplyPaletteToMesh(CharacterMesh, LoadoutOutfitId, LoadoutPaletteId);
		}
		UE_LOG(LogAetherwakeEmpires, Log, TEXT("Marine mesh on %s: %s, skeleton %s."),
			*GetName(), *MarineMesh->GetName(),
			MarineMesh->GetSkeleton() ? *MarineMesh->GetSkeleton()->GetName() : TEXT("None"));
	}
	CharacterMesh->SetVisibility(true);
	if (BodyMesh)
	{
		BodyMesh->SetVisibility(false);
	}
}

void ASRMarineCharacter::ResolveVaultAssets()
{
	if (!VaultMontage)
	{
		VaultMontage = LoadObject<UAnimMontage>(nullptr, TEXT("/Game/Animations/AM_Vault.AM_Vault"));
	}
	if (!VaultSequence)
	{
		VaultSequence = LoadObject<UAnimSequence>(nullptr, TEXT("/Game/Animations/AS_Vault.AS_Vault"));
	}
}

void ASRMarineCharacter::PlayVaultAnimation(float DurationSeconds)
{
	ResolveVaultAssets();
	USkeletalMeshComponent* CharacterMesh = GetMesh();
	if (!CharacterMesh || !HasSkeletalMarineMesh())
	{
		return;
	}
	const USkeletalMesh* SkinnedMesh = CharacterMesh->GetSkeletalMeshAsset();
	if (!SkinnedMesh || SkinnedMesh->GetSkeleton() == nullptr)
	{
		UE_LOG(LogAetherwakeEmpires, Warning,
			TEXT("Vault animation skipped on %s: the Marine skeletal mesh has no skeleton."), *GetName());
		return;
	}
	UAnimationAsset* AnimationToPlay = HasVaultMontage()
		? static_cast<UAnimationAsset*>(VaultMontage.Get())
		: static_cast<UAnimationAsset*>(VaultSequence.Get());
	if (!AnimationToPlay)
	{
		return;
	}
	// The owner predicts the vault and the server multicasts it. Keep the first play;
	// the local multicast can arrive in the same frame before IsPlaying turns true.
	const float Now = GetWorld() ? GetWorld()->GetTimeSeconds() : 0.0f;
	// The single-node instance reports IsPlaying() before its first clip, so only
	// guard on it after this Marine has already started a vault animation.
	if (VaultAnimationPlayCount > 0
		&& (CharacterMesh->IsPlaying() || Now - LastVaultAnimationStartTime < 0.05f))
	{
		return;
	}
	LastVaultAnimationStartTime = Now;
	if (UAnimMontage* MontageToPlay = Cast<UAnimMontage>(AnimationToPlay))
	{
		// Run the whole vault clip. The default 0.25 s blend-out starts 0.25 s before the
		// montage end and reports the clip as stopped before the vault arc ends.
		MontageToPlay->BlendOutTriggerTime = 0.0f;
		MontageToPlay->BlendOut.SetBlendTime(0.0f);
	}
	const UAnimSequence* ClipSequence = Cast<UAnimSequence>(AnimationToPlay);
	if (!ClipSequence)
	{
		if (const UAnimMontage* ClipMontage = Cast<UAnimMontage>(AnimationToPlay))
		{
			ClipSequence = Cast<UAnimSequence>(ClipMontage->GetFirstAnimReference());
		}
	}
	VaultAnimationAssetName = AnimationToPlay->GetName();
	VaultAnimationClipName = ClipSequence ? ClipSequence->GetName() : FString();
	const float ClipLength = FMath::Max(AnimationToPlay->GetPlayLength(), 0.05f);
	const float ArcDuration = DurationSeconds > 0.05f ? DurationSeconds : ClipLength;
	VaultAnimationPlayRate = FMath::Clamp(ClipLength / ArcDuration, 0.1f, 10.0f);
	CharacterMesh->SetAnimationMode(EAnimationMode::AnimationSingleNode);
	CharacterMesh->PlayAnimation(AnimationToPlay, false);
	// The cover component follows the montage root motion itself. Extract it so the mesh
	// root stays locked to the capsule, but do not let character movement apply it twice.
	if (UAnimInstance* AnimInstance = CharacterMesh->GetAnimInstance())
	{
		AnimInstance->SetRootMotionMode(ERootMotionMode::IgnoreRootMotion);
	}
	CharacterMesh->SetPlayRate(VaultAnimationPlayRate);
	bVaultAnimationActive = true;
	++VaultAnimationPlayCount;
	UE_LOG(LogAetherwakeEmpires, Log,
		TEXT("Vault animation started on %s: %s length %.3f s, arc %.3f s, play rate %.3f, play count %d, skeleton %s."),
		*GetName(), *AnimationToPlay->GetName(), ClipLength, ArcDuration, VaultAnimationPlayRate,
		VaultAnimationPlayCount, *SkinnedMesh->GetSkeleton()->GetName());
}

void ASRMarineCharacter::StopVaultAnimation()
{
	if (USkeletalMeshComponent* CharacterMesh = GetMesh())
	{
		if (bVaultAnimationActive && CharacterMesh->IsPlaying())
		{
			CharacterMesh->Stop();
		}
		// Stopping the single-node clip holds its last vault pose. Clear the clip so
		// the next Tick starts the looping body montage again.
		if (bVaultAnimationActive || CharacterMesh->GetAnimationMode() == EAnimationMode::AnimationSingleNode)
		{
			CharacterMesh->SetAnimation(nullptr);
		}
	}
	bVaultAnimationActive = false;
	ResetBodyAnimationState();
}

void ASRMarineCharacter::ResetBodyAnimationState()
{
	ActiveBodyAnimationMontage = nullptr;
	ActiveBodyAnimationName.Reset();
}

FString ASRMarineCharacter::ResolveBodyAnimationFamily() const
{
	if (!EquippedWeapon)
	{
		return TEXT("Rifle");
	}
	switch (EquippedWeapon->GetStats().WeaponFamily)
	{
	case ESRWeaponFamily::Pistol: return TEXT("Pistol");
	case ESRWeaponFamily::Shotgun: return TEXT("Shotgun");
	case ESRWeaponFamily::Sniper: return TEXT("Sniper");
	case ESRWeaponFamily::Rifle:
	default: return TEXT("Rifle");
	}
}

float ASRMarineCharacter::ResolveBodyAnimationRate(const FString& State, const FString& Family) const
{
	// Mirrors the montage manifest built by Scripts/Python/import_marine_animations.py.
	float Rate = 1.0f;
	if (State == TEXT("Idle"))
	{
		Rate = Family == TEXT("Sniper") ? 0.9f : 1.0f;
	}
	else if (State == TEXT("Walk"))
	{
		const float WalkRate = Family == TEXT("Rifle") ? 0.9f
			: Family == TEXT("Sniper") ? 0.93f
			: Family == TEXT("Shotgun") ? 0.93f
			: Family == TEXT("Pistol") ? 1.15f
			: 1.0f;
		if (!bIsCrouched && !bIsAiming)
		{
			Rate = WalkRate;
		}
		else
		{
			// Crouch-walk and aimed walk play the walk clip with both hands on the rifle. Its fixed
			// rate covers a slower stride (WalkClipStride, about 150 cm/s on AM_Walk_Rifle at the
			// 0.9 rate), so at the walking ground speed the planted foot slides. Scale the rate by
			// the walking ground speed (CrouchSpeed for a crouched Marine, WalkSpeed for an upright
			// aimed Marine, with armor and aim scale as in ApplyMovementSpeeds) over that stride
			// speed. Plain upright walking keeps its fixed rate. Shotgun, Sniper and Pistol use the
			// CoverShooter walk clips; their WalkRate values keep the same 150 cm/s reference stride
			// for the crouched clip pose. The upright aimed pose holds less leg bend, so its stance
			// stride is shorter; use its own reference stride (tuned from the live cover motion check).
			const USRTunables& Settings = USRTunables::Get();
			const float Scale = FMath::Max(0.1f, LoadoutSpeedScale);
			const float WeaponAimScale = EquippedWeapon ? EquippedWeapon->GetAimMoveSpeedScale() : 1.0f;
			const float AimScale = bIsAiming ? Settings.AimSpeedScale * WeaponAimScale : 1.0f;
			const float WalkGroundSpeed = (bIsCrouched ? Settings.CrouchSpeed : Settings.WalkSpeed) * Scale * AimScale;
			float WalkClipStride = Settings.WalkClipStride;
			if (!bIsCrouched && bIsAiming)
			{
				if (Family == TEXT("Shotgun") || Family == TEXT("Sniper")) WalkClipStride = 142.5f;
				else if (Family == TEXT("Pistol")) WalkClipStride = 140.7f;
			}
			// Already scaled to the Heavy ground speed, so keep it foot-locked.
			return FMath::Clamp(WalkRate * WalkGroundSpeed / FMath::Max(1.0f, WalkClipStride), 0.1f, 3.0f);
		}
	}
	else if (State == TEXT("Run"))
	{
		if (Family == TEXT("Rifle")) Rate = 1.2f;
		else if (Family == TEXT("Shotgun")) Rate = 1.21f;
		else if (Family == TEXT("Sniper")) Rate = 1.20f;
		else if (Family == TEXT("Pistol")) Rate = 1.18f;
	}
	else if (State == TEXT("Backpedal"))
	{
		if (Family == TEXT("Rifle")) Rate = 1.2f;
		else if (Family == TEXT("Shotgun")) Rate = 1.83f;
		else if (Family == TEXT("Sniper")) Rate = 1.83f;
		else if (Family == TEXT("Pistol")) Rate = 1.75f;
		else Rate = 1.1f;
	}
	else if (State == TEXT("Sprint"))
	{
		if (Family == TEXT("Rifle")) Rate = 1.67f;
		else if (Family == TEXT("Shotgun")) Rate = 1.24f;
		else if (Family == TEXT("Sniper")) Rate = 1.05f;
		else if (Family == TEXT("Pistol")) Rate = 1.28f;
		else Rate = 1.2f;
	}
	else if (State == TEXT("CoverCrouching"))
	{
		if (Family == TEXT("Rifle")) Rate = 1.0f;
		else if (Family == TEXT("Shotgun")) Rate = 0.65f;
		else if (Family == TEXT("Sniper")) Rate = 0.65f;
		else if (Family == TEXT("Pistol")) Rate = 0.8f;
		else Rate = 0.65f;
	}
	// Slow the fixed-rate Heavy body animations a little so the armor mass reads in the
	// movement. Crouch-walk and aimed walk already slow with LoadoutSpeedScale and stay
	// foot-locked to their ground speed.
	if (ArmorTier == ESRArmorTier::Heavy)
	{
		Rate *= FMath::Clamp(USRTunables::Get().HeavyAnimationRateScale, 0.1f, 2.0f);
	}
	return Rate;
}

UAnimMontage* ASRMarineCharacter::ResolveBodyAnimationMontage(const FString& MontageName)
{
	const FName Key(*MontageName);
	if (const TObjectPtr<UAnimMontage>* Cached = BodyAnimationMontageCache.Find(Key))
	{
		return Cached->Get();
	}
	if (MissingBodyAnimations.Contains(Key))
	{
		return nullptr;
	}
	const FString Path = FString::Printf(TEXT("/Game/Animations/Marine/%s.%s"), *MontageName, *MontageName);
	UAnimMontage* Montage = LoadObject<UAnimMontage>(nullptr, *Path);
	if (!Montage || !Montage->GetSkeleton())
	{
		MissingBodyAnimations.Add(Key);
		UE_LOG(LogAetherwakeEmpires, Warning,
			TEXT("[MarineAnim] Body montage %s is missing or has no skeleton; keeping the current pose."), *Path);
		return nullptr;
	}
	BodyAnimationMontageCache.Add(Key, Montage);
	return Montage;
}

void ASRMarineCharacter::UpdateBodyAnimation(float DeltaSeconds)
{
	if (bVaultAnimationActive || !HasSkeletalMarineMesh())
	{
		return;
	}
	USkeletalMeshComponent* CharacterMesh = GetMesh();
	if (!CharacterMesh)
	{
		return;
	}

	const float Speed2D = GetVelocity().Size2D();
	FString State = TEXT("Idle");
	if (IsInCover())
	{
		// Medium cover within the raised limit stands the Marine up in the raised standing hold
		// with the weapon over the rim. High cover blocks fire until a lean past the side edge;
		// low cover and taller walls keep the low-ready crouch.
		State = IsRaisedCoverStanding() ? TEXT("CoverStanding") : TEXT("CoverCrouching");
	}
	else if (bIsCrouched && Speed2D > 18.0f)
	{
		// A crouched Marine never plays the upright run clip. Crouch-walk uses the walk
		// clip with both hands on the rifle, aimed or not.
		State = TEXT("Walk");
	}
	else if (Speed2D > 240.0f && FVector::DotProduct(GetVelocity(), GetActorForwardVector()) < -0.6f * Speed2D)
	{
		// Fast backward movement: the forward run clip runs the legs forward while the
		// body goes backward, so backpedal uses the backward run clip.
		State = TEXT("Backpedal");
	}
	else if (Speed2D > 560.0f)
	{
		State = TEXT("Sprint");
	}
	else if (bIsAiming && !bIsSprinting && !bIsSliding && Speed2D > 240.0f)
	{
		// Aimed forward movement: aiming slows the 430 cm/s walk to 280 cm/s, above the run
		// threshold. It is still a walking fight step, so it uses the two-hand walk clip
		// (State Walk, rate scaled to the aimed walk speed) instead of the upright run clip.
		// Aimed backpedal is caught above and keeps the backward clip.
		State = TEXT("Walk");
	}
	else if (Speed2D > 240.0f)
	{
		State = TEXT("Run");
	}
	else if (Speed2D > 18.0f)
	{
		State = TEXT("Walk");
	}
	else if (bIsCrouched || IsCrouchingForCover())
	{
		State = TEXT("CoverCrouching");
	}

	const FString Family = ResolveBodyAnimationFamily();
	const FString MontageName = FString::Printf(TEXT("AM_%s_%s"), *State, *Family);
	if (ActiveBodyAnimationMontage && ActiveBodyAnimationName == MontageName
		&& BodyAnimationStateName == State
		&& CharacterMesh->GetAnimationMode() == EAnimationMode::AnimationSingleNode
		&& CharacterMesh->IsPlaying())
	{
		return;
	}

	UAnimMontage* Montage = ResolveBodyAnimationMontage(MontageName);
	if (!Montage)
	{
		return;
	}
	const float PlayRate = ResolveBodyAnimationRate(State, Family);
	CharacterMesh->SetAnimationMode(EAnimationMode::AnimationSingleNode);
	CharacterMesh->PlayAnimation(Montage, true);
	if (UAnimInstance* AnimInstance = CharacterMesh->GetAnimInstance())
	{
		AnimInstance->SetRootMotionMode(ERootMotionMode::IgnoreRootMotion);
	}
	CharacterMesh->SetPlayRate(PlayRate);
	ActiveBodyAnimationMontage = Montage;
	ActiveBodyAnimationName = MontageName;
	BodyAnimationStateName = State;
	BodyAnimationFamilyName = Family;
	BodyAnimationPlayRate = PlayRate;
	LastBodyAnimationChangeTime = GetWorld() ? GetWorld()->GetTimeSeconds() : 0.0f;
	++BodyAnimationChangeCount;
	UE_LOG(LogAetherwakeEmpires, Log,
		TEXT("[MarineAnim] %s body montage %s state=%s family=%s rate=%.2f length=%.3f change=%d."),
		*GetName(), *MontageName, *State, *Family, PlayRate, Montage->GetPlayLength(), BodyAnimationChangeCount);
}

void ASRMarineCharacter::ResetHeavyFootsteps()
{
	HeavyFootstepClip.Reset();
	HeavyFootstepCooldown = 0.0f;
	for (int32 Index = 0; Index < 2; ++Index)
	{
		HeavyFootGroundZ[Index] = 0.0f;
		bHeavyFootSwing[Index] = false;
		bHeavyFootSampled[Index] = false;
	}
}

void ASRMarineCharacter::UpdateHeavyFootsteps(float DeltaSeconds)
{
	if (ArmorTier != ESRArmorTier::Heavy || !IsAlive() || !IsLocallyControlled())
	{
		ResetHeavyFootsteps();
		return;
	}
	HeavyFootstepCooldown = FMath::Max(0.0f, HeavyFootstepCooldown - DeltaSeconds);
	const bool bLocomotionState = BodyAnimationStateName == TEXT("Walk")
		|| BodyAnimationStateName == TEXT("Run")
		|| BodyAnimationStateName == TEXT("Backpedal")
		|| BodyAnimationStateName == TEXT("Sprint");
	const UCharacterMovementComponent* Move = GetCharacterMovement();
	USkeletalMeshComponent* MarineMesh = GetMesh();
	const bool bMoving = bLocomotionState && !bVaultAnimationActive && !bIsSliding
		&& Move && Move->IsMovingOnGround()
		&& GetVelocity().SizeSquared2D() > FMath::Square(60.0f);
	if (!bMoving || !MarineMesh || !HasSkeletalMarineMesh())
	{
		ResetHeavyFootsteps();
		return;
	}
	if (HeavyFootstepClip != ActiveBodyAnimationName)
	{
		ResetHeavyFootsteps();
		HeavyFootstepClip = ActiveBodyAnimationName;
	}

	// Detect a landing from the foot height in mesh space: the foot rises during the swing
	// and comes back down to the low stance height at contact. Each landing fires one shake.
	constexpr float LiftThreshold = 3.0f;
	constexpr float LandThreshold = 0.8f;
	constexpr float MinStepInterval = 0.10f;
	for (int32 Index = 0; Index < 2; ++Index)
	{
		const FName BoneName(Index == 0 ? TEXT("foot_l") : TEXT("foot_r"));
		if (MarineMesh->GetBoneIndex(BoneName) == INDEX_NONE)
		{
			continue;
		}
		const float FootZ = static_cast<float>(
			MarineMesh->GetBoneLocation(BoneName, EBoneSpaces::ComponentSpace).Z);
		if (!bHeavyFootSampled[Index])
		{
			bHeavyFootSampled[Index] = true;
			HeavyFootGroundZ[Index] = FootZ;
			bHeavyFootSwing[Index] = false;
			continue;
		}
		if (!bHeavyFootSwing[Index])
		{
			HeavyFootGroundZ[Index] = FMath::Min(HeavyFootGroundZ[Index], FootZ);
			if (FootZ > HeavyFootGroundZ[Index] + LiftThreshold)
			{
				bHeavyFootSwing[Index] = true;
			}
		}
		else
		{
			if (FootZ <= HeavyFootGroundZ[Index] + LandThreshold)
			{
				bHeavyFootSwing[Index] = false;
				HeavyFootGroundZ[Index] = FootZ;
				if (HeavyFootstepCooldown <= 0.0f)
				{
					HeavyFootstepCooldown = MinStepInterval;
					PlayHeavyStepShake();
				}
			}
		}
	}
}

void ASRMarineCharacter::Multicast_PlayVaultAnimation_Implementation(float DurationSeconds, bool bSkipOwnerEcho)
{
	// A client that predicted the vault already played it locally. Under lag and loss this
	// reliable echo can arrive after that clip ends; do not play the vault a second time.
	if (bSkipOwnerEcho && IsLocallyControlled())
	{
		return;
	}
	PlayVaultAnimation(DurationSeconds);
}

void ASRMarineCharacter::ApplyProjectileImpactFallbackLocal(const FVector_NetQuantize& TracerStart, const FVector_NetQuantize& End, const FVector_NetQuantizeNormal& HitNormal)
{
	UWorld* World = GetWorld();
	if (!World || World->GetNetMode() == NM_DedicatedServer)
	{
		return;
	}
	static const bool bLogImpactNet = FParse::Param(FCommandLine::Get(), TEXT("SRNetProjectileTest"))
		|| FParse::Param(FCommandLine::Get(), TEXT("SRNetProjectileObserver"));
	if (ASRImpactEffect* ImpactEffect = ASRImpactEffect::SpawnProjectileImpactVisuals(
		World, this, TracerStart, End, HitNormal))
	{
		++ProjectileImpactFallbackSpawnCount;
		if (bLogImpactNet)
		{
			UE_LOG(LogAetherwakeEmpires, Warning,
				TEXT("[SRImpactNet] fallback impact effect spawned: marine=%s effect=%s netMode=%d fallbackCount=%d tracerStart=%s end=%s t=%.3f"),
				*GetName(), *ImpactEffect->GetName(), static_cast<int32>(World->GetNetMode()), ProjectileImpactFallbackSpawnCount,
				*TracerStart.ToCompactString(), *End.ToCompactString(), World->GetTimeSeconds());
		}
		static const bool bEndImpactBeforeScan = FParse::Param(FCommandLine::Get(), TEXT("SREndImpactBeforeScan"));
		if (bEndImpactBeforeScan)
		{
			ImpactEffect->Destroy();
		}
	}
	else if (bLogImpactNet)
	{
		UE_LOG(LogAetherwakeEmpires, Error,
			TEXT("[SRImpactNet] fallback impact effect spawn failed: marine=%s netMode=%d t=%.3f"),
			*GetName(), static_cast<int32>(World->GetNetMode()), World->GetTimeSeconds());
	}
}

void ASRMarineCharacter::MulticastProjectileImpact_Implementation(ASRWeaponBase* Weapon, FVector_NetQuantize TracerStart, FVector_NetQuantize End, FVector_NetQuantizeNormal HitNormal)
{
	UWorld* World = GetWorld();
	ASRWeaponBase* LiveWeapon = IsValid(Weapon) ? Weapon : nullptr;
	static const bool bLogImpactNet = FParse::Param(FCommandLine::Get(), TEXT("SRNetProjectileTest"))
		|| FParse::Param(FCommandLine::Get(), TEXT("SRNetProjectileObserver"));
	if (bLogImpactNet)
	{
		UE_LOG(LogAetherwakeEmpires, Warning,
			TEXT("[SRImpactNet] marine multicast execute: marine=%s (%s) weapon=%s netMode=%d auth=%d localRole=%d remoteRole=%d t=%.3f"),
			*GetName(), *GetPathName(), LiveWeapon ? *LiveWeapon->GetName() : (Weapon ? TEXT("destroyed") : TEXT("none")),
			World ? static_cast<int32>(World->GetNetMode()) : -1, HasAuthority() ? 1 : 0,
			static_cast<int32>(GetLocalRole()), static_cast<int32>(GetRemoteRole()),
			World ? World->GetTimeSeconds() : -1.0f);
	}
	if (!World)
	{
		return;
	}
	if (LiveWeapon)
	{
		if (HasAuthority())
		{
			LiveWeapon->RecordProjectileImpactOnServer();
		}
		LiveWeapon->ApplyProjectileImpactLocal(End, HitNormal);
		return;
	}
	// The firing weapon can be gone when a projectile lands after its owner switched weapons.
	// The Marine channel persists, so show the impact here without a weapon pointer.
	if (bLogImpactNet)
	{
		UE_LOG(LogAetherwakeEmpires, Warning,
			TEXT("[SRImpactNet] marine multicast missing weapon fallback: marine=%s netMode=%d auth=%d tracerStart=%s end=%s t=%.3f"),
			*GetName(), static_cast<int32>(World->GetNetMode()), HasAuthority() ? 1 : 0,
			*TracerStart.ToCompactString(), *End.ToCompactString(), World->GetTimeSeconds());
	}
	ApplyProjectileImpactFallbackLocal(TracerStart, End, HitNormal);
}

void ASRMarineCharacter::ApplyLoadout(const FSRLoadoutPreset& Preset)
{
	ArmorTier = Preset.ArmorTier;
	ResetHeavyFootsteps();
	LoadoutSpeedScale = Preset.SpeedScale;
	LoadoutVaultScale = Preset.VaultHeightScale;
	LoadoutDamageResistance = Preset.DamageResistance;
	GrenadeCount = Preset.GrenadeCount;
	SelectedGrenade = ESRGrenadeType::Frag;

	LoadoutOutfitId = Preset.OutfitId.IsNone()
		? USRLoadoutDataAsset::GetOutfitId(Preset.ArmorTier) : Preset.OutfitId;
	if (!USRCustomizationLibrary::FindOutfit(LoadoutOutfitId))
	{
		LoadoutOutfitId = USRLoadoutDataAsset::GetOutfitId(Preset.ArmorTier);
	}

	FName DesiredPalette = Preset.PaletteId.IsNone()
		? USRCustomizationLibrary::GetStarterPaletteId() : Preset.PaletteId;
	const ASRPlayerState* MarinePlayerState = GetPlayerState<ASRPlayerState>();
	const bool bPaletteAllowed = MarinePlayerState
		? MarinePlayerState->IsPaletteUnlocked(DesiredPalette)
		: (USRCustomizationLibrary::IsPaletteUnlocked(FSRCustomizationProfile(), DesiredPalette)
			|| FSRMarineProfileStore::Get().HasUnlock(SRMetaProgression::MakePaletteUnlockId(DesiredPalette)));
	if (!bPaletteAllowed)
	{
		DesiredPalette = USRCustomizationLibrary::GetStarterPaletteId();
	}
	LoadoutPaletteId = DesiredPalette;

	ApplyMovementSpeeds();
	ApplyCustomizationToMesh();

	UE_LOG(LogAetherwakeEmpires, Log, TEXT("Loadout applied: %s (armor %d, grenades %d, outfit %s, palette %s)"),
		*Preset.DisplayName, static_cast<int32>(Preset.ArmorTier), Preset.GrenadeCount,
		*LoadoutOutfitId.ToString(), *LoadoutPaletteId.ToString());
}

bool ASRMarineCharacter::ApplyLoadoutPalette(FName PaletteId)
{
	if (!HasAuthority())
	{
		Server_SetLoadoutPalette(PaletteId);
		return true;
	}

	if (!USRCustomizationLibrary::FindPalette(PaletteId))
	{
		UE_LOG(LogAetherwakeEmpires, Warning, TEXT("Palette rejected: %s is not in the customization manifest."), *PaletteId.ToString());
		return false;
	}

	const ASRPlayerState* MarinePlayerState = GetPlayerState<ASRPlayerState>();
	const bool bUnlocked = MarinePlayerState
		? MarinePlayerState->IsPaletteUnlocked(PaletteId)
		: (USRCustomizationLibrary::IsPaletteUnlocked(FSRCustomizationProfile(), PaletteId)
			|| FSRMarineProfileStore::Get().HasUnlock(SRMetaProgression::MakePaletteUnlockId(PaletteId)));
	if (!bUnlocked)
	{
		UE_LOG(LogAetherwakeEmpires, Log, TEXT("Palette rejected: %s is locked for %s."),
			*PaletteId.ToString(), *GetName());
		return false;
	}

	LoadoutPaletteId = PaletteId;
	return ApplyCustomizationToMesh();
}

void ASRMarineCharacter::Server_SetLoadoutPalette_Implementation(FName PaletteId)
{
	ApplyLoadoutPalette(PaletteId);
}

bool ASRMarineCharacter::ApplyLoadoutOutfit(FName OutfitId)
{
	if (!HasAuthority())
	{
		Server_SetLoadoutOutfit(OutfitId);
		return true;
	}

	if (!USRCustomizationLibrary::FindOutfit(OutfitId))
	{
		UE_LOG(LogAetherwakeEmpires, Warning, TEXT("Outfit rejected: %s is not in the customization manifest."), *OutfitId.ToString());
		return false;
	}

	LoadoutOutfitId = OutfitId;
	return ApplyCustomizationToMesh();
}

void ASRMarineCharacter::Server_SetLoadoutOutfit_Implementation(FName OutfitId)
{
	ApplyLoadoutOutfit(OutfitId);
}

bool ASRMarineCharacter::ValidateDeployLoadout(int32 PresetIndex, FName OutfitId, FName PaletteId, FName WeaponId, FString& OutError) const
{
	if (!IsAlive())
	{
		OutError = TEXT("Marine is not alive.");
		return false;
	}
	const int32 PresetCount = USRTunables::GetPresetCount();
	if (PresetIndex < 0 || PresetIndex >= PresetCount)
	{
		OutError = FString::Printf(TEXT("Preset index %d is out of range."), PresetIndex);
		return false;
	}
	const FSRLoadoutPreset& Preset = USRTunables::GetPreset(PresetIndex);

	const FName EffectiveOutfit = OutfitId.IsNone()
		? (Preset.OutfitId.IsNone() ? USRLoadoutDataAsset::GetOutfitId(Preset.ArmorTier) : Preset.OutfitId)
		: OutfitId;
	if (!USRCustomizationLibrary::FindOutfit(EffectiveOutfit))
	{
		OutError = FString::Printf(TEXT("Outfit %s is not in the customization manifest."), *EffectiveOutfit.ToString());
		return false;
	}

	const FName EffectivePalette = PaletteId.IsNone()
		? (Preset.PaletteId.IsNone() ? USRCustomizationLibrary::GetStarterPaletteId() : Preset.PaletteId)
		: PaletteId;
	if (!USRCustomizationLibrary::FindPalette(EffectivePalette))
	{
		OutError = FString::Printf(TEXT("Palette %s is not in the customization manifest."), *EffectivePalette.ToString());
		return false;
	}
	const ASRPlayerState* MarinePlayerState = GetPlayerState<ASRPlayerState>();
	const bool bPaletteUnlocked = MarinePlayerState
		? MarinePlayerState->IsPaletteUnlocked(EffectivePalette)
		: (USRCustomizationLibrary::IsPaletteUnlocked(FSRCustomizationProfile(), EffectivePalette)
			|| FSRMarineProfileStore::Get().HasUnlock(SRMetaProgression::MakePaletteUnlockId(EffectivePalette)));
	if (!bPaletteUnlocked)
	{
		OutError = FString::Printf(TEXT("Palette %s is locked for this player."), *EffectivePalette.ToString());
		return false;
	}

	if (!WeaponId.IsNone())
	{
		if (!SRWeaponCatalog::FindWeapon(WeaponId))
		{
			OutError = FString::Printf(TEXT("Weapon %s is not in the weapon catalog."), *WeaponId.ToString());
			return false;
		}
		if (WeaponInventory && !WeaponInventory->OwnsWeapon(WeaponId))
		{
			OutError = FString::Printf(TEXT("Weapon %s is not owned by this Marine."), *WeaponId.ToString());
			return false;
		}
	}
	return true;
}

bool ASRMarineCharacter::ApplyDeployLoadout(int32 PresetIndex, FName OutfitId, FName PaletteId, FName WeaponId)
{
	if (!HasAuthority())
	{
		return false;
	}
	FString Error;
	if (!ValidateDeployLoadout(PresetIndex, OutfitId, PaletteId, WeaponId, Error))
	{
		UE_LOG(LogAetherwakeEmpires, Warning, TEXT("Deploy loadout rejected for %s: %s"), *GetName(), *Error);
		return false;
	}

	const FSRLoadoutPreset& Preset = USRTunables::GetPreset(PresetIndex);
	ApplyLoadout(Preset);

	const FName EffectiveOutfit = OutfitId.IsNone() ? LoadoutOutfitId : OutfitId;
	if (!EffectiveOutfit.IsNone())
	{
		ApplyLoadoutOutfit(EffectiveOutfit);
	}
	if (!PaletteId.IsNone())
	{
		ApplyLoadoutPalette(PaletteId);
	}

	FName SavedWeapon = WeaponId;
	if (!WeaponId.IsNone())
	{
		if (!EquipWeaponById(WeaponId))
		{
			UE_LOG(LogAetherwakeEmpires, Warning, TEXT("Deploy loadout could not equip weapon %s for %s."), *WeaponId.ToString(), *GetName());
			return false;
		}
	}
	else if (const ASRWeaponBase* CurrentWeapon = GetEquippedWeapon())
	{
		if (CurrentWeapon->IsCatalogWeapon())
		{
			SavedWeapon = CurrentWeapon->GetCatalogWeaponId();
		}
	}

	FSRMarineProfileStore::Get().SetLoadout(PresetIndex, LoadoutOutfitId, LoadoutPaletteId, SavedWeapon);
	SetStationNotice(FString::Printf(TEXT("LOADOUT CONFIRMED: %s  %s  %s"), *Preset.DisplayName,
		*LoadoutPaletteId.ToString(), *SavedWeapon.ToString()), 4.0f);
	UE_LOG(LogAetherwakeEmpires, Log, TEXT("Deploy loadout applied for %s: preset %d (%s), outfit %s, palette %s, weapon %s"),
		*GetName(), PresetIndex, *Preset.DisplayName, *LoadoutOutfitId.ToString(), *LoadoutPaletteId.ToString(), *SavedWeapon.ToString());
	return true;
}

void ASRMarineCharacter::Server_RequestDeployLoadout_Implementation(int32 PresetIndex, FName OutfitId, FName PaletteId, FName WeaponId)
{
	ApplyDeployLoadout(PresetIndex, OutfitId, PaletteId, WeaponId);
}

int32 ASRMarineCharacter::GetSkillRank(FName SkillId) const
{
	if (const ASRPlayerState* MarinePlayerState = GetPlayerState<ASRPlayerState>())
	{
		return MarinePlayerState->GetSkillRank(SkillId);
	}
	return SRMetaProgression::GetSkillRank(FSRMarineProfileStore::Get().GetProfile(), SkillId);
}

float ASRMarineCharacter::GetSkillMoveSpeedMultiplier() const
{
	return SRMetaProgression::GetMoveSpeedMultiplier(GetSkillRank(TEXT("conditioning")));
}

float ASRMarineCharacter::GetSkillDamageMultiplier() const
{
	return SRMetaProgression::GetDamageMultiplier(GetSkillRank(TEXT("firepower")));
}

void ASRMarineCharacter::RefreshSkillEffects()
{
	ApplyMovementSpeeds();
	if (EquippedWeapon)
	{
		EquippedWeapon->SetSkillDamageMultiplier(GetSkillDamageMultiplier());
	}
}

bool ASRMarineCharacter::ValidateQuartermasterPurchase(FName ItemId, FString& OutError) const
{
	if (!IsAlive())
	{
		OutError = TEXT("Marine is not alive.");
		return false;
	}
	const FSRQuartermasterItem* Item = SRMetaProgression::FindQuartermasterItem(ItemId);
	if (!Item)
	{
		OutError = FString::Printf(TEXT("Item %s is not sold by the Quartermaster."), *ItemId.ToString());
		return false;
	}
	FSRMarineProfileStore& ProfileStore = FSRMarineProfileStore::Get();
	const FSRMarineProfile& Profile = ProfileStore.GetProfile();
	const ASRPlayerState* MarinePlayerState = GetPlayerState<ASRPlayerState>();
	const bool bOwned = Profile.Unlocks.Contains(Item->UnlockId)
		|| (MarinePlayerState && MarinePlayerState->HasPersistentUnlock(Item->UnlockId));
	if (bOwned)
	{
		OutError = FString::Printf(TEXT("%s is already owned."), *Item->DisplayName);
		return false;
	}
	if (Item->Kind == TEXT("WEAPON"))
	{
		if (SRMetaProgression::IsStarterWeapon(Item->TargetId))
		{
			OutError = TEXT("Starter weapons are always owned.");
			return false;
		}
	}
	if (Item->Kind == TEXT("PALETTE"))
	{
		const FSRCustomizationPalette* Palette = USRCustomizationLibrary::FindPalette(Item->TargetId);
		if (!Palette || Palette->Source != ESRPaletteSource::InGame)
		{
			OutError = TEXT("Only in-game palettes are sold by the Quartermaster.");
			return false;
		}
	}
	if (Profile.Currency < Item->Cost)
	{
		OutError = FString::Printf(TEXT("Need %d credits, have %d."), Item->Cost, Profile.Currency);
		return false;
	}
	return true;
}

bool ASRMarineCharacter::ApplyQuartermasterPurchase(FName ItemId)
{
	if (!HasAuthority())
	{
		return false;
	}
	FString Error;
	if (!ValidateQuartermasterPurchase(ItemId, Error))
	{
		SetStationNotice(FString::Printf(TEXT("QUARTERMASTER: %s"), *Error), 4.0f);
		UE_LOG(LogAetherwakeEmpires, Warning, TEXT("Quartermaster purchase rejected for %s: %s"), *GetName(), *Error);
		return false;
	}
	const FSRQuartermasterItem& Item = *SRMetaProgression::FindQuartermasterItem(ItemId);
	FSRMarineProfileStore& ProfileStore = FSRMarineProfileStore::Get();
	if (!ProfileStore.PurchaseUnlock(Item.UnlockId, Item.Cost))
	{
		return false;
	}
	ASRPlayerState* MarinePlayerState = GetPlayerState<ASRPlayerState>();
	if (MarinePlayerState)
	{
		MarinePlayerState->SetCurrency(ProfileStore.GetProfile().Currency);
		MarinePlayerState->GrantPersistentUnlock(Item.UnlockId);
	}
	if (Item.Kind == TEXT("WEAPON"))
	{
		if (WeaponInventory)
		{
			WeaponInventory->AddOwnedWeapon(Item.TargetId);
		}
	}
	else if (Item.Kind == TEXT("PALETTE"))
	{
		if (MarinePlayerState)
		{
			MarinePlayerState->GrantInGamePaletteUnlock(Item.TargetId);
		}
	}
	SetStationNotice(FString::Printf(TEXT("QUARTERMASTER: UNLOCKED %s (-%d CREDITS)"), *Item.DisplayName, Item.Cost), 4.0f);
	UE_LOG(LogAetherwakeEmpires, Log, TEXT("Quartermaster purchase by %s: %s (%s) for %d credits."),
		*GetName(), *Item.Id.ToString(), *Item.Kind, Item.Cost);
	return true;
}

void ASRMarineCharacter::Server_RequestBuyQuartermasterItem_Implementation(FName ItemId)
{
	ApplyQuartermasterPurchase(ItemId);
}

bool ASRMarineCharacter::ApplyPurchaseSkill(FName SkillId)
{
	if (!HasAuthority())
	{
		return false;
	}
	FString Error;
	FSRMarineProfileStore& ProfileStore = FSRMarineProfileStore::Get();
	if (!SRMetaProgression::CanPurchaseSkill(ProfileStore.GetProfile(), SkillId, &Error))
	{
		SetStationNotice(FString::Printf(TEXT("SKILL: %s"), *Error), 4.0f);
		return false;
	}
	const float PreviousMaxHealth = GetMaxHealth();
	if (!ProfileStore.PurchaseSkill(SkillId))
	{
		return false;
	}
	ASRPlayerState* MarinePlayerState = GetPlayerState<ASRPlayerState>();
	if (MarinePlayerState)
	{
		MarinePlayerState->ApplySkillPurchase(SkillId);
	}
	RefreshSkillEffects();
	const float NewMaxHealth = GetMaxHealth();
	if (IsAlive() && NewMaxHealth > PreviousMaxHealth)
	{
		Health = FMath::Min(NewMaxHealth, Health + (NewMaxHealth - PreviousMaxHealth));
	}
	const FSRMarineSkillDefinition* Skill = SRMetaProgression::FindSkill(SkillId);
	SetStationNotice(FString::Printf(TEXT("SKILL: %s RANK %d"), Skill ? *Skill->DisplayName : *SkillId.ToString(), GetSkillRank(SkillId)), 4.0f);
	UE_LOG(LogAetherwakeEmpires, Log, TEXT("Skill purchased by %s: %s rank %d."),
		*GetName(), *SkillId.ToString(), GetSkillRank(SkillId));
	return true;
}

void ASRMarineCharacter::Server_RequestBuySkill_Implementation(FName SkillId)
{
	ApplyPurchaseSkill(SkillId);
}

bool ASRMarineCharacter::ApplyCustomizationToMesh()
{
	if (LoadoutOutfitId.IsNone() || !USRCustomizationLibrary::FindOutfit(LoadoutOutfitId))
	{
		LoadoutOutfitId = USRLoadoutDataAsset::GetOutfitId(ArmorTier);
	}
	if (LoadoutPaletteId.IsNone())
	{
		LoadoutPaletteId = USRCustomizationLibrary::GetStarterPaletteId();
	}

	// Select the rigged mesh for the selected outfit before applying the palette material.
	ResolveMarineMesh();
	USkeletalMeshComponent* CharacterMesh = GetMesh();
	if (!CharacterMesh || !HasSkeletalMarineMesh())
	{
		AppliedPaletteMaterial = nullptr;
		return false;
	}

	AppliedPaletteMaterial = USRCustomizationLibrary::ApplyPaletteToMesh(CharacterMesh, LoadoutOutfitId, LoadoutPaletteId);
	if (!AppliedPaletteMaterial)
	{
		return false;
	}

	// The rig reference pose is an A-pose. Reset the single-node pose after the mesh swap
	// so a deployed Marine starts in the same neutral standing pose used after a vault.
	if (!bVaultAnimationActive)
	{
		StopVaultAnimation();
	}

	UE_LOG(LogAetherwakeEmpires, Log, TEXT("Customization applied on %s: outfit %s, palette %s, material %s."),
		*GetName(), *LoadoutOutfitId.ToString(), *LoadoutPaletteId.ToString(), *AppliedPaletteMaterial->GetName());
	return true;
}

void ASRMarineCharacter::ApplyMovementSpeeds()
{
	UCharacterMovementComponent* Move = GetCharacterMovement();
	if (!Move)
	{
		return;
	}

	const USRTunables& Settings = USRTunables::Get();
	const float Scale = FMath::Max(0.1f, LoadoutSpeedScale) * GetSkillMoveSpeedMultiplier();
	const float WeaponAimScale = EquippedWeapon ? EquippedWeapon->GetAimMoveSpeedScale() : 1.0f;
	const float AimScale = bIsAiming ? Settings.AimSpeedScale * WeaponAimScale : 1.0f;
	// A sprint release can arrive on the server copy after the slide starts. Keep the
	// slide speed in that case, or the rest of the slide runs at walk speed.
	const float BaseSpeed = bIsSliding ? GetSlideSpeed() : (bIsSprinting ? Settings.SprintSpeed : Settings.WalkSpeed);
	Move->MaxWalkSpeed = BaseSpeed * Scale * AimScale;
	Move->MaxWalkSpeedCrouched = Settings.CrouchSpeed * Scale * AimScale;
}

UClass* ASRMarineCharacter::GetDefaultWeaponClass() const
{
	return ASRRifle::StaticClass();
}

UClass* ASRMarineCharacter::GetNextWeaponClass(const ASRWeaponBase* Current) const
{
	// Blockout switch that cycles every family: rifle, bolt, plasma, then the rifle again.
	// The plasma class derives from the projectile weapon, so test it first.
	if (!Current || Current->IsA<ASRPlasmaWeapon>())
	{
		return ASRRifle::StaticClass();
	}
	if (Current->IsA<ASRProjectileWeapon>())
	{
		return ASRPlasmaWeapon::StaticClass();
	}
	return ASRProjectileWeapon::StaticClass();
}

void ASRMarineCharacter::SendSlideStartRequest()
{
	if (HasAuthority() || !IsLocallyControlled() || SlideStartRequestSeq <= 0)
	{
		return;
	}
	++SlideStartSendCount;
	Server_StartSlide(SlideRequestStartLocation, SlideRequestDirection, SlideRequestSpeed,
		SlideStartRequestSeq);
}

void ASRMarineCharacter::SpawnDefaultWeapon()
{
	if (!HasAuthority() || EquippedWeapon)
	{
		return;
	}

	UWorld* World = GetWorld();
	if (!World)
	{
		return;
	}

	FActorSpawnParameters SpawnParams;
	SpawnParams.Owner = this;
	SpawnParams.Instigator = this;
	SpawnParams.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;

	ASRWeaponBase* Weapon = World->SpawnActor<ASRWeaponBase>(GetDefaultWeaponClass(), GetActorTransform(), SpawnParams);
	if (!Weapon)
	{
		UE_LOG(LogAetherwakeEmpires, Error, TEXT("Failed to spawn the default weapon."));
		return;
	}

	EquippedWeapon = Weapon;
	Weapon->SetEquippedBy(this);
	UE_LOG(LogAetherwakeEmpires, Log, TEXT("Equipped %s (%d rounds)"), *Weapon->GetName(), Weapon->GetMagazineSize());
}

void ASRMarineCharacter::EnsureInputAssets()
{
	if (DefaultMappingContext)
	{
		return;
	}

	DefaultMappingContext = NewObject<UInputMappingContext>(this, TEXT("IMC_Marine"));

	IA_Move = NewObject<UInputAction>(this, TEXT("IA_Move"));
	IA_Move->ValueType = EInputActionValueType::Axis2D;

	IA_Look = NewObject<UInputAction>(this, TEXT("IA_Look"));
	IA_Look->ValueType = EInputActionValueType::Axis2D;

	auto MakeButton = [this](const TCHAR* Name) -> UInputAction*
	{
		UInputAction* Action = NewObject<UInputAction>(this, Name);
		Action->ValueType = EInputActionValueType::Boolean;
		return Action;
	};

	IA_Fire = MakeButton(TEXT("IA_Fire"));
	IA_Aim = MakeButton(TEXT("IA_Aim"));
	IA_Reload = MakeButton(TEXT("IA_Reload"));
	IA_Cover = MakeButton(TEXT("IA_Cover"));
	IA_Sprint = MakeButton(TEXT("IA_Sprint"));
	IA_CrouchAction = MakeButton(TEXT("IA_Crouch"));
	IA_Evade = MakeButton(TEXT("IA_Evade"));
	IA_Grenade = MakeButton(TEXT("IA_Grenade"));
	IA_CycleGrenade = MakeButton(TEXT("IA_CycleGrenade"));
	IA_SwitchWeapon = MakeButton(TEXT("IA_SwitchWeapon"));
	IA_NextCatalogWeapon = MakeButton(TEXT("IA_NextCatalogWeapon"));
	IA_PreviousCatalogWeapon = MakeButton(TEXT("IA_PreviousCatalogWeapon"));
	IA_ModSlot1 = MakeButton(TEXT("IA_ModSlot1"));
	IA_ModSlot2 = MakeButton(TEXT("IA_ModSlot2"));
	IA_ModSlot3 = MakeButton(TEXT("IA_ModSlot3"));
	IA_ModSlot4 = MakeButton(TEXT("IA_ModSlot4"));
	IA_ModSlot5 = MakeButton(TEXT("IA_ModSlot5"));
	IA_ModSlot6 = MakeButton(TEXT("IA_ModSlot6"));
	IA_UpgradeFirstPart = MakeButton(TEXT("IA_UpgradeFirstPart"));
	IA_WeaponBench = MakeButton(TEXT("IA_WeaponBench"));
	IA_BenchUpgradeLoose = MakeButton(TEXT("IA_BenchUpgradeLoose"));
	IA_Flashlight = MakeButton(TEXT("IA_Flashlight"));
	IA_SpawnEnemy = MakeButton(TEXT("IA_SpawnEnemy"));
	IA_CycleDifficulty = MakeButton(TEXT("IA_CycleDifficulty"));
	IA_StartAlienEncounter = MakeButton(TEXT("IA_StartAlienEncounter"));
	IA_LoadoutToggle = MakeButton(TEXT("IA_LoadoutToggle"));
	IA_LoadoutPreset = MakeButton(TEXT("IA_LoadoutPreset"));
	IA_LoadoutPalette = MakeButton(TEXT("IA_LoadoutPalette"));
	IA_LoadoutOutfit = MakeButton(TEXT("IA_LoadoutOutfit"));
	IA_LoadoutWeapon = MakeButton(TEXT("IA_LoadoutWeapon"));
	IA_LoadoutConfirm = MakeButton(TEXT("IA_LoadoutConfirm"));
	IA_LoadoutNextSkill = MakeButton(TEXT("IA_LoadoutNextSkill"));
	IA_LoadoutBuySkill = MakeButton(TEXT("IA_LoadoutBuySkill"));
	IA_LoadoutNextQuartermaster = MakeButton(TEXT("IA_LoadoutNextQuartermaster"));
	IA_LoadoutBuyQuartermaster = MakeButton(TEXT("IA_LoadoutBuyQuartermaster"));
	IA_SectorPrevious = MakeButton(TEXT("IA_SectorPrevious"));
	IA_SectorNext = MakeButton(TEXT("IA_SectorNext"));
	IA_SectorDeploy = MakeButton(TEXT("IA_SectorDeploy"));

	BuildMappingContext();
}

void ASRMarineCharacter::BuildMappingContext()
{
	if (!DefaultMappingContext)
	{
		return;
	}

	// Bindings live in code so the build has no input assets to break.
	auto AddKey = [this](const UInputAction* Action, const FKey& Key, bool bSwizzleToY, bool bNegate)
	{
		if (!Action)
		{
			return;
		}

		FEnhancedActionKeyMapping& Mapping = DefaultMappingContext->MapKey(Action, Key);
		if (bSwizzleToY)
		{
			UInputModifierSwizzleAxis* Swizzle = NewObject<UInputModifierSwizzleAxis>(DefaultMappingContext);
			Swizzle->Order = EInputAxisSwizzle::YXZ;
			Mapping.Modifiers.Add(Swizzle);
		}
		if (bNegate)
		{
			UInputModifierNegate* Negate = NewObject<UInputModifierNegate>(DefaultMappingContext);
			Mapping.Modifiers.Add(Negate);
		}
	};

	// WASD -> Axis2D (X = right, Y = forward)
	AddKey(IA_Move, EKeys::W, true, false);
	AddKey(IA_Move, EKeys::S, true, true);
	AddKey(IA_Move, EKeys::A, false, true);
	AddKey(IA_Move, EKeys::D, false, false);

	AddKey(IA_Look, EKeys::Mouse2D, false, false);
	AddKey(IA_Fire, EKeys::LeftMouseButton, false, false);
	AddKey(IA_Aim, EKeys::RightMouseButton, false, false);
	AddKey(IA_Reload, EKeys::R, false, false);
	AddKey(IA_Cover, EKeys::SpaceBar, false, false);
	AddKey(IA_Sprint, EKeys::LeftShift, false, false);
	AddKey(IA_CrouchAction, EKeys::C, false, false);
	AddKey(IA_Evade, EKeys::LeftControl, false, false);
	AddKey(IA_Grenade, EKeys::G, false, false);
	AddKey(IA_CycleGrenade, EKeys::X, false, false);
	AddKey(IA_SwitchWeapon, EKeys::Q, false, false);
	AddKey(IA_NextCatalogWeapon, EKeys::E, false, false);
	AddKey(IA_PreviousCatalogWeapon, EKeys::Z, false, false);
	AddKey(IA_ModSlot1, EKeys::One, false, false);
	AddKey(IA_ModSlot2, EKeys::Two, false, false);
	AddKey(IA_ModSlot3, EKeys::Three, false, false);
	AddKey(IA_ModSlot4, EKeys::Four, false, false);
	AddKey(IA_ModSlot5, EKeys::Five, false, false);
	AddKey(IA_ModSlot6, EKeys::Six, false, false);
	AddKey(IA_UpgradeFirstPart, EKeys::V, false, false);
	AddKey(IA_WeaponBench, EKeys::B, false, false);
	AddKey(IA_BenchUpgradeLoose, EKeys::U, false, false);
	AddKey(IA_Flashlight, EKeys::F, false, false);
	AddKey(IA_SpawnEnemy, EKeys::T, false, false);
	AddKey(IA_CycleDifficulty, EKeys::Y, false, false);
	AddKey(IA_StartAlienEncounter, EKeys::K, false, false);
	AddKey(IA_LoadoutToggle, EKeys::H, false, false);
	AddKey(IA_LoadoutPreset, EKeys::J, false, false);
	AddKey(IA_LoadoutPalette, EKeys::L, false, false);
	AddKey(IA_LoadoutOutfit, EKeys::N, false, false);
	AddKey(IA_LoadoutWeapon, EKeys::M, false, false);
	AddKey(IA_LoadoutConfirm, EKeys::P, false, false);
	AddKey(IA_LoadoutNextSkill, EKeys::F1, false, false);
	AddKey(IA_LoadoutBuySkill, EKeys::F2, false, false);
	AddKey(IA_LoadoutNextQuartermaster, EKeys::F3, false, false);
	AddKey(IA_LoadoutBuyQuartermaster, EKeys::F4, false, false);
	AddKey(IA_SectorPrevious, EKeys::Left, false, false);
	AddKey(IA_SectorNext, EKeys::Right, false, false);
	AddKey(IA_SectorDeploy, EKeys::Enter, false, false);
}

void ASRMarineCharacter::AddInputMappingContext()
{
	if (!DefaultMappingContext)
	{
		UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[SRInput] AddInputMappingContext skipped for %s: no mapping context"), *GetName());
		return;
	}

	const APlayerController* PC = Cast<APlayerController>(GetController());
	if (!PC)
	{
		UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[SRInput] AddInputMappingContext skipped for %s: no controller"), *GetName());
		return;
	}

	if (ULocalPlayer* LocalPlayer = PC->GetLocalPlayer())
	{
		if (UEnhancedInputLocalPlayerSubsystem* Subsystem = ULocalPlayer::GetSubsystem<UEnhancedInputLocalPlayerSubsystem>(LocalPlayer))
		{
			UE_LOG(LogAetherwakeEmpires, Warning,
				TEXT("[SRInput] AddInputMappingContext start pawn=%s PC=%s local=%d playerInput=%d contextBefore=%d"),
				*GetName(), *PC->GetName(), PC->IsLocalController() ? 1 : 0, PC->PlayerInput ? 1 : 0,
				Subsystem->HasMappingContext(DefaultMappingContext) ? 1 : 0);
			Subsystem->ClearAllMappings();
			Subsystem->AddMappingContext(DefaultMappingContext, 0);
			bInputMappingReady = true;
			UE_LOG(LogAetherwakeEmpires, Log, TEXT("Enhanced Input context added for %s"), *GetName());
			UE_LOG(LogAetherwakeEmpires, Warning,
				TEXT("[SRInput] AddInputMappingContext done pawn=%s PC=%s contextAfter=%d mappingReady=%d"),
				*GetName(), *PC->GetName(), Subsystem->HasMappingContext(DefaultMappingContext) ? 1 : 0,
				bInputMappingReady ? 1 : 0);
		}
		else
		{
			UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[SRInput] AddInputMappingContext skipped for %s: no Enhanced Input subsystem"), *GetName());
		}
	}
	else
	{
		UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[SRInput] AddInputMappingContext skipped for %s: PC has no local player"), *GetName());
	}
}

bool ASRMarineCharacter::IsInputContextReady() const
{
	if (!bInputMappingReady || !DefaultMappingContext)
	{
		return false;
	}
	const APlayerController* PC = Cast<APlayerController>(GetController());
	if (!PC)
	{
		return false;
	}
	if (ULocalPlayer* LocalPlayer = PC->GetLocalPlayer())
	{
		if (const UEnhancedInputLocalPlayerSubsystem* Subsystem = ULocalPlayer::GetSubsystem<UEnhancedInputLocalPlayerSubsystem>(LocalPlayer))
		{
			return Subsystem->HasMappingContext(DefaultMappingContext);
		}
	}
	return false;
}

void ASRMarineCharacter::SetupPlayerInputComponent(UInputComponent* PlayerInputComponent)
{
	Super::SetupPlayerInputComponent(PlayerInputComponent);

	EnsureInputAssets();
	AddInputMappingContext();

	UEnhancedInputComponent* Input = Cast<UEnhancedInputComponent>(PlayerInputComponent);
	if (!Input)
	{
		UE_LOG(LogAetherwakeEmpires, Error, TEXT("Marine needs an EnhancedInputComponent. Check Config/DefaultInput.ini."));
		return;
	}

	Input->BindAction(IA_Move, ETriggerEvent::Triggered, this, &ASRMarineCharacter::Input_Move);
	Input->BindAction(IA_Move, ETriggerEvent::Completed, this, &ASRMarineCharacter::Input_MoveReleased);
	Input->BindAction(IA_Look, ETriggerEvent::Triggered, this, &ASRMarineCharacter::Input_Look);
	Input->BindAction(IA_Fire, ETriggerEvent::Started, this, &ASRMarineCharacter::Input_FireStarted);
	Input->BindAction(IA_Fire, ETriggerEvent::Completed, this, &ASRMarineCharacter::Input_FireReleased);
	Input->BindAction(IA_Aim, ETriggerEvent::Started, this, &ASRMarineCharacter::Input_AimStarted);
	Input->BindAction(IA_Aim, ETriggerEvent::Completed, this, &ASRMarineCharacter::Input_AimReleased);
	Input->BindAction(IA_Reload, ETriggerEvent::Started, this, &ASRMarineCharacter::Input_Reload);
	Input->BindAction(IA_Cover, ETriggerEvent::Started, this, &ASRMarineCharacter::Input_Cover);
	Input->BindAction(IA_Sprint, ETriggerEvent::Started, this, &ASRMarineCharacter::Input_SprintStarted);
	Input->BindAction(IA_Sprint, ETriggerEvent::Completed, this, &ASRMarineCharacter::Input_SprintReleased);
	Input->BindAction(IA_CrouchAction, ETriggerEvent::Started, this, &ASRMarineCharacter::Input_Crouch);
	Input->BindAction(IA_Evade, ETriggerEvent::Started, this, &ASRMarineCharacter::Input_Evade);
	Input->BindAction(IA_Grenade, ETriggerEvent::Started, this, &ASRMarineCharacter::Input_GrenadeStarted);
	Input->BindAction(IA_Grenade, ETriggerEvent::Completed, this, &ASRMarineCharacter::Input_GrenadeReleased);
	Input->BindAction(IA_CycleGrenade, ETriggerEvent::Started, this, &ASRMarineCharacter::Input_CycleGrenade);
	Input->BindAction(IA_SwitchWeapon, ETriggerEvent::Started, this, &ASRMarineCharacter::Input_SwitchWeapon);
	Input->BindAction(IA_NextCatalogWeapon, ETriggerEvent::Started, this, &ASRMarineCharacter::Input_NextCatalogWeapon);
	Input->BindAction(IA_PreviousCatalogWeapon, ETriggerEvent::Started, this, &ASRMarineCharacter::Input_PreviousCatalogWeapon);
	Input->BindAction(IA_ModSlot1, ETriggerEvent::Started, this, &ASRMarineCharacter::Input_ModSlot1);
	Input->BindAction(IA_ModSlot2, ETriggerEvent::Started, this, &ASRMarineCharacter::Input_ModSlot2);
	Input->BindAction(IA_ModSlot3, ETriggerEvent::Started, this, &ASRMarineCharacter::Input_ModSlot3);
	Input->BindAction(IA_ModSlot4, ETriggerEvent::Started, this, &ASRMarineCharacter::Input_ModSlot4);
	Input->BindAction(IA_ModSlot5, ETriggerEvent::Started, this, &ASRMarineCharacter::Input_ModSlot5);
	Input->BindAction(IA_ModSlot6, ETriggerEvent::Started, this, &ASRMarineCharacter::Input_ModSlot6);
	Input->BindAction(IA_UpgradeFirstPart, ETriggerEvent::Started, this, &ASRMarineCharacter::Input_UpgradeFirstPart);
	Input->BindAction(IA_WeaponBench, ETriggerEvent::Started, this, &ASRMarineCharacter::Input_WeaponBench);
	Input->BindAction(IA_BenchUpgradeLoose, ETriggerEvent::Started, this, &ASRMarineCharacter::Input_BenchUpgradeLoose);
	Input->BindAction(IA_Flashlight, ETriggerEvent::Started, this, &ASRMarineCharacter::Input_Flashlight);
	Input->BindAction(IA_SpawnEnemy, ETriggerEvent::Started, this, &ASRMarineCharacter::Input_SpawnEnemy);
	Input->BindAction(IA_CycleDifficulty, ETriggerEvent::Started, this, &ASRMarineCharacter::Input_CycleDifficulty);
	Input->BindAction(IA_StartAlienEncounter, ETriggerEvent::Started, this, &ASRMarineCharacter::Input_StartAlienEncounter);
	Input->BindAction(IA_LoadoutToggle, ETriggerEvent::Started, this, &ASRMarineCharacter::Input_ToggleLoadoutScreen);
	Input->BindAction(IA_LoadoutPreset, ETriggerEvent::Started, this, &ASRMarineCharacter::Input_LoadoutNextPreset);
	Input->BindAction(IA_LoadoutPalette, ETriggerEvent::Started, this, &ASRMarineCharacter::Input_LoadoutNextPalette);
	Input->BindAction(IA_LoadoutOutfit, ETriggerEvent::Started, this, &ASRMarineCharacter::Input_LoadoutNextOutfit);
	Input->BindAction(IA_LoadoutWeapon, ETriggerEvent::Started, this, &ASRMarineCharacter::Input_LoadoutNextWeapon);
	Input->BindAction(IA_LoadoutConfirm, ETriggerEvent::Started, this, &ASRMarineCharacter::Input_LoadoutConfirm);
	Input->BindAction(IA_LoadoutNextSkill, ETriggerEvent::Started, this, &ASRMarineCharacter::Input_LoadoutNextSkill);
	Input->BindAction(IA_LoadoutBuySkill, ETriggerEvent::Started, this, &ASRMarineCharacter::Input_LoadoutBuySkill);
	Input->BindAction(IA_LoadoutNextQuartermaster, ETriggerEvent::Started, this, &ASRMarineCharacter::Input_LoadoutNextQuartermaster);
	Input->BindAction(IA_LoadoutBuyQuartermaster, ETriggerEvent::Started, this, &ASRMarineCharacter::Input_LoadoutBuyQuartermaster);
	Input->BindAction(IA_SectorPrevious, ETriggerEvent::Started, this, &ASRMarineCharacter::Input_SectorPrevious);
	Input->BindAction(IA_SectorNext, ETriggerEvent::Started, this, &ASRMarineCharacter::Input_SectorNext);
	Input->BindAction(IA_SectorDeploy, ETriggerEvent::Started, this, &ASRMarineCharacter::Input_SectorDeploy);
	UE_LOG(LogAetherwakeEmpires, Warning,
		TEXT("[SRInput] bindings ready pawn=%s PC=%s fireAction=%d contextReady=%d"),
		*GetName(), *GetController()->GetName(), IA_Fire ? 1 : 0, IsInputContextReady() ? 1 : 0);
}

// ------------------------------------------------------------------------ tick

void ASRMarineCharacter::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);

	if (!IsAlive())
	{
		return;
	}

	StationInteractionCooldown -= DeltaSeconds;
	if (StationInteractionCooldown <= 0.0f)
	{
		StationInteractionCooldown = 0.1f;
		RefreshStationInteraction();
	}
	if (bWeaponBenchOpen && !IsNearWeaponBench())
	{
		bWeaponBenchOpen = false;
		SetStationNotice(TEXT("BENCH CLOSED (OUT OF RANGE)"));
	}

	if (HasAuthority() && FlashBlindRemaining > 0.0f)
	{
		FlashBlindRemaining = FMath::Max(0.0f, FlashBlindRemaining - DeltaSeconds);
	}

	if (HasAuthority() && bFlashlightOn)
	{
		FlashlightChargeSeconds = FMath::Max(0.0f, FlashlightChargeSeconds - DeltaSeconds);
		if (FlashlightChargeSeconds <= 0.0f)
		{
			bFlashlightOn = false;
			UpdateFlashlightVisual();
			UE_LOG(LogAetherwakeEmpires, Log, TEXT("[Flashlight] %s battery is empty; the light went out."), *GetName());
		}
	}

	if (HelmetFlashlight)
	{
		FRotator AimRotation = GetBaseAimRotation();
		AimRotation.Roll = 0.0f;
		HelmetFlashlight->SetWorldRotation(AimRotation);
		UpdateFlashlightVisual();
	}

	// Remote copies have no vault arc update to stop the clip. When their clip ends,
	// clear it so the last vault pose does not stay on the mesh.
	if (bVaultAnimationActive && !IsVaultAnimationPlaying())
	{
		StopVaultAnimation();
	}

	if (!HasAuthority() && IsLocallyControlled() && ClientReleaseRetryUntil > 0.0f && GetWorld())
	{
		const float Now = GetWorld()->GetTimeSeconds();
		if (Now <= ClientReleaseRetryUntil)
		{
			Server_StopFiring(ClientFireSeq, ClientReleaseHoldSeconds);
			// The Marine channel can be closed and recreated while a remote burst is active.
			// Keep a release flowing on the controller channel so the burst still stops.
			if (ASRPlayerController* SRPC = Cast<ASRPlayerController>(GetController()))
			{
				if (Now >= NextControllerStopRetryTime)
				{
					NextControllerStopRetryTime = Now + 0.02f;
					SRPC->Server_StopMarineFiring(ClientFireSeq, ClientReleaseHoldSeconds);
				}
			}
		}
		else
		{
			ClientReleaseRetryUntil = 0.0f;
			NextControllerStopRetryTime = 0.0f;
		}
	}

	if (!HasAuthority() && IsLocallyControlled() && EquippedWeapon && GetWorld())
	{
		const float Now = GetWorld()->GetTimeSeconds();
		if (ReloadRetryUntil > 0.0f)
		{
			// Stop for good once the server reload or its ruling replicates. If the retry
			// resumes after the server reload ends, it can start a second reload that
			// consumes a late active reload retry. A local perfect press moves the phase
			// to Finished, so keep retrying through it until the server answers.
			const bool bServerAnswered = EquippedWeapon->IsReloading()
				|| EquippedWeapon->GetActiveReloadOutcomeSeq() > ReloadRetryBaselineSeq;
			if (!bServerAnswered && Now <= ReloadRetryUntil
				&& EquippedWeapon->GetCurrentAmmo() < EquippedWeapon->GetMagazineSize()
				&& EquippedWeapon->GetActiveReloadPhase() != ESRActiveReloadPhase::Idle)
			{
				Server_RequestReloadRetry();
			}
			else
			{
				ReloadRetryUntil = 0.0f;
			}
		}
		if (ActiveReloadRetryUntil > 0.0f)
		{
			if (Now <= ActiveReloadRetryUntil
				&& EquippedWeapon->GetActiveReloadOutcomeSeq() <= ReloadRetryBaselineSeq)
			{
				Server_SubmitActiveReloadRetry(EquippedWeapon->GetReloadElapsed());
			}
			else
			{
				ActiveReloadRetryUntil = 0.0f;
			}
		}
	}

	if (!HasAuthority() && IsLocallyControlled() && SlideStartRequestSeq > 0 && GetWorld())
	{
		const float Now = GetWorld()->GetTimeSeconds();
		if (SlideStartAckSeq >= SlideStartRequestSeq)
		{
		}
		else if (bIsSliding && Now >= NextSlideStartRetryTime)
		{
			NextSlideStartRetryTime = Now + 0.12f;
			SendSlideStartRequest();
		}
	}

	if (CoverComponent && CoverComponent->IsInCover())
	{
		// In cover the cover component drives the body. A/D slides along the face. A small
		// deadband keeps a released stick from leaving a slow slide running on the server.
		const float CoverAxis = FMath::Abs(MoveInputRaw.X) < 0.1f ? 0.0f : MoveInputRaw.X;
		CoverComponent->MoveAlongCover(CoverAxis);

		// A remote owner predicts the slide. The server needs the axis to run the same
		// slide for the other players. Send changes only; the server keeps the value.
		if (!HasAuthority() && FMath::Abs(CoverAxis - LastSentCoverAxis) > 0.1f)
		{
			LastSentCoverAxis = CoverAxis;
			Server_MoveAlongCover(CoverAxis);
		}
	}
	else if (CoverComponent && (CoverComponent->GetCoverState() == ESRCoverState::CoverToCover
		|| CoverComponent->GetCoverState() == ESRCoverState::Vaulting))
	{
		// The cover component is driving the body. Ignore movement input.
	}
	else if (!MoveInputRaw.IsNearlyZero())
	{
		const FRotator YawRotation(0.0f, GetControlRotation().Yaw, 0.0f);
		const FVector Forward = FRotationMatrix(YawRotation).GetUnitAxis(EAxis::X);
		const FVector Right = FRotationMatrix(YawRotation).GetUnitAxis(EAxis::Y);
		AddMovementInput(Forward, MoveInputRaw.Y);
		AddMovementInput(Right, MoveInputRaw.X);
	}

	if (!CoverComponent || !CoverComponent->IsInCover())
	{
		LastSentCoverAxis = 0.0f;
	}

	if (CoverComponent)
	{
		const float LeanTarget = (bIsAiming && CoverComponent->IsInCover()) ? MoveInputRaw.X : 0.0f;
		CoverComponent->SetLeanInput(LeanTarget);
	}

		const USRTunables& Settings = USRTunables::Get();
	const float WeaponAdsScale = (bIsAiming && EquippedWeapon) ? EquippedWeapon->GetAdsSpeedScale() : 1.0f;
	const float AimInterpSpeed = Settings.AimInterpSpeed * WeaponAdsScale;

	if (CameraBoom)
	{
		const float Lean = CoverComponent ? CoverComponent->GetLeanAmount() : 0.0f;
		const float ShoulderOffset = bIsAiming ? Settings.AimCameraSideOffset : Settings.CameraSideOffset;
		const float SideOffset = Lean * Settings.LeanCameraOffset + ShoulderOffset;
		const FVector DesiredOffset(0.0f, SideOffset, Settings.CameraHeightOffset);
		CameraBoom->SocketOffset = FMath::VInterpTo(CameraBoom->SocketOffset, DesiredOffset, DeltaSeconds, AimInterpSpeed);

		const float DesiredArm = bIsAiming ? Settings.AimCameraArmLength
			: (bIsSprinting ? Settings.CameraArmLength + 35.0f : Settings.CameraArmLength);
		CameraBoom->TargetArmLength = FMath::FInterpTo(CameraBoom->TargetArmLength, DesiredArm, DeltaSeconds, 10.0f);
	}

	if (Camera)
	{
		float DesiredFov = bIsAiming ? Settings.AimFov : Settings.BaseFov;
		if (!bIsAiming && bIsSprinting)
		{
			DesiredFov += Settings.RoadieRunFovPenalty;
		}
		Camera->SetFieldOfView(FMath::FInterpTo(Camera->FieldOfView, DesiredFov, DeltaSeconds, AimInterpSpeed));
	}

	UpdateBodyAnimation(DeltaSeconds);
	UpdateHeavyFootsteps(DeltaSeconds);
}

// ----------------------------------------------------------------------- input

void ASRMarineCharacter::Input_Move(const FInputActionValue& Value)
{
	MoveInputRaw = Value.Get<FVector2D>();
}

void ASRMarineCharacter::Input_MoveReleased(const FInputActionValue& Value)
{
	MoveInputRaw = FVector2D::ZeroVector;
}

void ASRMarineCharacter::Input_Look(const FInputActionValue& Value)
{
	if (!IsAlive())
	{
		return;
	}
	const FVector2D Axis = Value.Get<FVector2D>();
	AddControllerYawInput(Axis.X * 1.1f);
	AddControllerPitchInput(-Axis.Y * 1.1f);
}

void ASRMarineCharacter::Input_FireStarted(const FInputActionValue& Value)
{
	UE_LOG(LogAetherwakeEmpires, Warning,
		TEXT("[SRInput] Input_FireStarted pawn=%s alive=%d authority=%d local=%d seqBefore=%d frame=%llu worldTime=%.3f"),
		*GetName(), IsAlive() ? 1 : 0, HasAuthority() ? 1 : 0, IsLocallyControlled() ? 1 : 0,
		ClientFireSeq, (uint64)GFrameCounter, GetWorld() ? GetWorld()->GetTimeSeconds() : -1.0f);
	if (!IsAlive() || bWeaponBenchOpen || IsTallCoverFiringBlocked())
	{
		return;
	}
	// The aim goes with the press: the server has no camera for a remote pawn. Send the control
	// rotation, which changes the moment the aim is set; the camera rotation still holds the
	// point of view from before the last teleport, so a press right after one carried the old aim.
	if (!HasAuthority() && IsLocallyControlled())
	{
		++ClientFireSeq;
		ClientReleaseRetryUntil = 0.0f;
		NextControllerStopRetryTime = 0.0f;
		ClientReleaseHoldSeconds = 0.0f;
		ClientFirePressTime = GetWorld() ? GetWorld()->GetTimeSeconds() : -1.0f;
	}
	Server_SetFiring(true, GetControlRotation(), ClientFireSeq, 0.0f);
}

void ASRMarineCharacter::Input_FireReleased(const FInputActionValue& Value)
{
	UE_LOG(LogAetherwakeEmpires, Warning,
		TEXT("[SRInput] Input_FireReleased pawn=%s alive=%d authority=%d local=%d seq=%d frame=%llu worldTime=%.3f"),
		*GetName(), IsAlive() ? 1 : 0, HasAuthority() ? 1 : 0, IsLocallyControlled() ? 1 : 0,
		ClientFireSeq, (uint64)GFrameCounter, GetWorld() ? GetWorld()->GetTimeSeconds() : -1.0f);
	float HoldSeconds = 0.0f;
	if (!HasAuthority() && IsLocallyControlled() && GetWorld())
	{
		const float Now = GetWorld()->GetTimeSeconds();
		HoldSeconds = ClientFirePressTime >= 0.0f ? FMath::Clamp(Now - ClientFirePressTime, 0.0f, 10.0f) : 0.0f;
		ClientReleaseHoldSeconds = HoldSeconds;
		// The reliable release can sit behind a lost press or release packet under client loss.
		// Keep an unreliable release flowing for one second; its sequence number makes it safe.
		ClientReleaseRetryUntil = Now + 1.0f;
		Server_StopFiring(ClientFireSeq, HoldSeconds);
		if (ASRPlayerController* SRPC = Cast<ASRPlayerController>(GetController()))
		{
			NextControllerStopRetryTime = Now + 0.02f;
			SRPC->Server_StopMarineFiring(ClientFireSeq, HoldSeconds);
		}
	}
	Server_SetFiring(false, GetControlRotation(), ClientFireSeq, HoldSeconds);
}

void ASRMarineCharacter::Input_SwitchWeapon(const FInputActionValue& Value)
{
	if (!IsAlive())
	{
		return;
	}
	if (bWeaponBenchOpen)
	{
		// At the bench Q switches between owned catalog weapons, keeping each saved build.
		if (HasAuthority())
		{
			CycleCatalogWeapon(1);
		}
		else
		{
			Server_CycleCatalogWeapon(1);
		}
		return;
	}
	Server_SwitchWeapon();
}

void ASRMarineCharacter::Input_NextCatalogWeapon(const FInputActionValue& Value)
{
	if (!IsAlive())
	{
		return;
	}
	RefreshStationInteraction();
	if (bWeaponBenchOpen)
	{
		RequestBenchSwapPart(BenchSelectedSlot, 1);
		return;
	}
	if (FindNearbyStationObjective())
	{
		if (HasAuthority())
		{
			Server_InteractStationObjective_Implementation();
		}
		else
		{
			Server_InteractStationObjective();
		}
		return;
	}
	if (ASRLootCrate* Crate = FindNearbyLootCrate())
	{
		if (HasAuthority())
		{
			Server_SearchLootCrate_Implementation();
		}
		else
		{
			Server_SearchLootCrate();
		}
		return;
	}
	if (HasAuthority())
	{
		CycleCatalogWeapon(1);
	}
	else
	{
		Server_CycleCatalogWeapon(1);
	}
}

void ASRMarineCharacter::Input_PreviousCatalogWeapon(const FInputActionValue& Value)
{
	if (!IsAlive())
	{
		return;
	}
	RefreshStationInteraction();
	if (bWeaponBenchOpen)
	{
		RequestBenchSwapPart(BenchSelectedSlot, -1);
		return;
	}
	if (HasAuthority())
	{
		CycleCatalogWeapon(-1);
	}
	else
	{
		Server_CycleCatalogWeapon(-1);
	}
}

void ASRMarineCharacter::RequestCycleModSlot(int32 SlotIndex)
{
	if (!IsAlive())
	{
		return;
	}
	if (bWeaponBenchOpen)
	{
		BenchSelectedSlot = FMath::Clamp(SlotIndex, 0, SRWeaponCatalog::NumModSlots - 1);
		SetStationNotice(FString::Printf(TEXT("BENCH SLOT %d: %s"), BenchSelectedSlot + 1,
			*SRWeaponCatalog::GetSlotName(SRWeaponCatalog::SlotFromIndex(BenchSelectedSlot))));
		return;
	}
	if (HasAuthority())
	{
		if (EquippedWeapon && WeaponInventory)
		{
			WeaponInventory->CyclePartForSlot(EquippedWeapon, SRWeaponCatalog::SlotFromIndex(SlotIndex));
		}
	}
	else
	{
		Server_CycleModSlot(SlotIndex);
	}
}

void ASRMarineCharacter::Input_ModSlot1(const FInputActionValue& Value) { RequestCycleModSlot(0); }
void ASRMarineCharacter::Input_ModSlot2(const FInputActionValue& Value) { RequestCycleModSlot(1); }
void ASRMarineCharacter::Input_ModSlot3(const FInputActionValue& Value) { RequestCycleModSlot(2); }
void ASRMarineCharacter::Input_ModSlot4(const FInputActionValue& Value) { RequestCycleModSlot(3); }
void ASRMarineCharacter::Input_ModSlot5(const FInputActionValue& Value) { RequestCycleModSlot(4); }
void ASRMarineCharacter::Input_ModSlot6(const FInputActionValue& Value) { RequestCycleModSlot(5); }

void ASRMarineCharacter::Input_UpgradeFirstPart(const FInputActionValue& Value)
{
	if (!IsAlive())
	{
		return;
	}
	if (bWeaponBenchOpen)
	{
		RequestBenchUpgradeEquipped(BenchSelectedSlot);
		return;
	}
	if (!HasAuthority())
	{
		Server_UpgradeFirstPart();
		return;
	}
	if (!EquippedWeapon || !WeaponInventory)
	{
		return;
	}
	for (int32 SlotIdx = 0; SlotIdx < SRWeaponCatalog::NumModSlots; ++SlotIdx)
	{
		if (WeaponInventory->UpgradeEquippedPart(EquippedWeapon, SRWeaponCatalog::SlotFromIndex(SlotIdx)))
		{
			break;
		}
	}
}

void ASRMarineCharacter::SetStationNotice(const FString& Text, float Duration)
{
	StationNotice = Text;
	const float SafeDuration = FMath::Max(0.1f, Duration);
	const UWorld* World = GetWorld();
	StationNoticeUntil = (World ? World->GetTimeSeconds() : 0.0f) + SafeDuration;
	if (HasAuthority())
	{
		ReplicatedStationNotice.Text = Text;
		ReplicatedStationNotice.Duration = SafeDuration;
	}
	UE_LOG(LogAetherwakeEmpires, Log, TEXT("[Station] %s"), *Text);
}

float ASRMarineCharacter::GetStationNoticeRemaining() const
{
	const UWorld* World = GetWorld();
	if (!World || StationNotice.IsEmpty())
	{
		return 0.0f;
	}
	return FMath::Max(0.0f, StationNoticeUntil - World->GetTimeSeconds());
}

ASRWeaponBench* ASRMarineCharacter::FindNearbyWeaponBench() const
{
	UWorld* World = GetWorld();
	if (!World || !IsAlive())
	{
		return nullptr;
	}
	ASRWeaponBench* Best = nullptr;
	float BestDistanceSq = FMath::Square(ASRWeaponBench::InteractRadiusCm);
	for (TActorIterator<ASRWeaponBench> It(World); It; ++It)
	{
		const float DistanceSq = FVector::DistSquared(GetActorLocation(), It->GetActorLocation());
		if (DistanceSq <= BestDistanceSq)
		{
			BestDistanceSq = DistanceSq;
			Best = *It;
		}
	}
	return Best;
}

ASRLootCrate* ASRMarineCharacter::FindNearbyLootCrate() const
{
	UWorld* World = GetWorld();
	if (!World || !IsAlive())
	{
		return nullptr;
	}
	ASRLootCrate* Best = nullptr;
	float BestDistanceSq = FMath::Square(ASRLootCrate::InteractRadiusCm);
	for (TActorIterator<ASRLootCrate> It(World); It; ++It)
	{
		if (It->IsOpened())
		{
			continue;
		}
		const float DistanceSq = FVector::DistSquared(GetActorLocation(), It->GetActorLocation());
		if (DistanceSq <= BestDistanceSq)
		{
			BestDistanceSq = DistanceSq;
			Best = *It;
		}
	}
	return Best;
}

ASRStationObjective* ASRMarineCharacter::FindNearbyStationObjective() const
{
	UWorld* World = GetWorld();
	if (!World || !IsAlive())
	{
		return nullptr;
	}
	ASRStationObjective* Best = nullptr;
	float BestDistanceSq = FMath::Square(ASRStationObjective::InteractRadiusCm);
	for (TActorIterator<ASRStationObjective> It(World); It; ++It)
	{
		if (It->IsCompleted())
		{
			continue;
		}
		const float DistanceSq = FVector::DistSquared(GetActorLocation(), It->GetActorLocation());
		if (DistanceSq <= BestDistanceSq)
		{
			BestDistanceSq = DistanceSq;
			Best = *It;
		}
	}
	return Best;
}

bool ASRMarineCharacter::IsNearWeaponBench() const
{
	return FindNearbyWeaponBench() != nullptr;
}

void ASRMarineCharacter::RefreshStationInteraction()
{
	NearbyWeaponBench = FindNearbyWeaponBench();
	NearbyLootCrate = FindNearbyLootCrate();
	NearbyStationObjective = FindNearbyStationObjective();
}

void ASRMarineCharacter::RefreshBenchLooseSelection(bool bAdvance)
{
	if (!WeaponInventory)
	{
		BenchSelectedLooseSerial = 0;
		return;
	}
	const TArray<FSRPartInstance>& Parts = WeaponInventory->GetParts();
	if (Parts.Num() == 0)
	{
		BenchSelectedLooseSerial = 0;
		return;
	}
	int32 Index = INDEX_NONE;
	for (int32 i = 0; i < Parts.Num(); ++i)
	{
		if (Parts[i].Serial == BenchSelectedLooseSerial)
		{
			Index = i;
			break;
		}
	}
	if (Index == INDEX_NONE)
	{
		BenchSelectedLooseSerial = Parts[0].Serial;
	}
	else if (bAdvance)
	{
		BenchSelectedLooseSerial = Parts[(Index + 1) % Parts.Num()].Serial;
	}
}

void ASRMarineCharacter::Input_WeaponBench(const FInputActionValue& Value)
{
	if (!IsAlive())
	{
		return;
	}
	RefreshStationInteraction();
	if (bWeaponBenchOpen)
	{
		bWeaponBenchOpen = false;
		SetStationNotice(TEXT("WEAPON BENCH CLOSED"));
		return;
	}
	if (!IsNearWeaponBench())
	{
		SetStationNotice(TEXT("NO WEAPON BENCH IN RANGE"));
		return;
	}
	bWeaponBenchOpen = true;
	BenchSelectedSlot = 0;
	if (HasAuthority())
	{
		Server_BenchOpen_Implementation();
	}
	else
	{
		Server_BenchOpen();
	}
	RefreshBenchLooseSelection(false);
	SetStationNotice(TEXT("WEAPON BENCH OPEN  |  1-6 SLOT  E/Z SWAP  V UPGRADE FITTED  F LOOSE  U UPGRADE LOOSE  G SCRAP"), 5.0f);
}

void ASRMarineCharacter::Input_BenchNextLoose(const FInputActionValue& Value)
{
	if (!bWeaponBenchOpen || !WeaponInventory)
	{
		return;
	}
	RefreshBenchLooseSelection(true);
	if (const FSRPartInstance* Part = WeaponInventory->FindPart(BenchSelectedLooseSerial))
	{
		const FSRPartDefinition* Def = SRWeaponCatalog::FindPart(Part->PartId);
		SetStationNotice(FString::Printf(TEXT("LOOSE PART: %s LV%d"),
			Def ? *Def->DisplayName : *Part->PartId.ToString(), Part->UpgradeLevel));
	}
	else
	{
		SetStationNotice(TEXT("NO LOOSE PARTS"));
	}
}

void ASRMarineCharacter::Input_BenchUpgradeLoose(const FInputActionValue& Value)
{
	if (!bWeaponBenchOpen)
	{
		return;
	}
	RequestBenchUpgradeLoose();
}

void ASRMarineCharacter::Input_BenchScrapLoose(const FInputActionValue& Value)
{
	if (!bWeaponBenchOpen)
	{
		return;
	}
	RequestBenchScrapLoose();
}

void ASRMarineCharacter::RequestBenchSwapPart(int32 SlotIndex, int32 Direction)
{
	if (!IsAlive() || !bWeaponBenchOpen)
	{
		return;
	}
	if (HasAuthority())
	{
		Server_BenchSwapPart_Implementation(SlotIndex, Direction);
	}
	else
	{
		Server_BenchSwapPart(SlotIndex, Direction);
	}
}

void ASRMarineCharacter::RequestBenchUpgradeEquipped(int32 SlotIndex)
{
	if (!IsAlive() || !bWeaponBenchOpen)
	{
		return;
	}
	if (HasAuthority())
	{
		Server_BenchUpgradeEquipped_Implementation(SlotIndex);
	}
	else
	{
		Server_BenchUpgradeEquipped(SlotIndex);
	}
}

void ASRMarineCharacter::RequestBenchUpgradeLoose()
{
	if (!IsAlive() || !bWeaponBenchOpen)
	{
		return;
	}
	RefreshBenchLooseSelection(false);
	if (HasAuthority())
	{
		Server_BenchUpgradeLoose_Implementation(BenchSelectedLooseSerial);
	}
	else
	{
		Server_BenchUpgradeLoose(BenchSelectedLooseSerial);
	}
}

void ASRMarineCharacter::RequestBenchScrapLoose()
{
	if (!IsAlive() || !bWeaponBenchOpen)
	{
		return;
	}
	RefreshBenchLooseSelection(false);
	if (HasAuthority())
	{
		Server_BenchScrapLoose_Implementation(BenchSelectedLooseSerial);
	}
	else
	{
		Server_BenchScrapLoose(BenchSelectedLooseSerial);
	}
}

void ASRMarineCharacter::Input_Flashlight(const FInputActionValue& Value)
{
	if (bWeaponBenchOpen)
	{
		Input_BenchNextLoose(Value);
		return;
	}
	ToggleFlashlight();
}

void ASRMarineCharacter::Input_AimStarted(const FInputActionValue& Value)
{
	if (!IsAlive() || bWeaponBenchOpen)
	{
		return;
	}
	SetAiming(true);
}

void ASRMarineCharacter::Input_AimReleased(const FInputActionValue& Value)
{
	SetAiming(false);
}

void ASRMarineCharacter::Input_Reload(const FInputActionValue& Value)
{
	if (!IsAlive() || bWeaponBenchOpen)
	{
		return;
	}

	// Second press inside the active reload window is the perfect reload.
	if (EquippedWeapon)
	{
		const ESRActiveReloadPhase Phase = EquippedWeapon->GetActiveReloadPhase();
		if (Phase == ESRActiveReloadPhase::WindowOpen || Phase == ESRActiveReloadPhase::Reloading)
		{
			// Predict locally for response. The server rules from its own reload timer with
			// a small bounded check on the press time for packet-loss clock skew.
			const float ReportedElapsed = EquippedWeapon->GetReloadElapsed();
			const int32 BaselineSeq = EquippedWeapon->GetActiveReloadOutcomeSeq();
			const ESRActiveReloadResult Result = EquippedWeapon->SubmitActiveReloadInput();
			if (Result != ESRActiveReloadResult::None)
			{
				if (!HasAuthority() && GetWorld())
				{
					const float Now = GetWorld()->GetTimeSeconds();
					ReloadRetryBaselineSeq = BaselineSeq;
					ActiveReloadRetryUntil = Now + 0.8f;
				}
				Server_SubmitActiveReload(ReportedElapsed);
			}
			return;
		}
		EquippedWeapon->RequestReload();
		if (!HasAuthority() && GetWorld())
		{
			const float Now = GetWorld()->GetTimeSeconds();
			ReloadRetryBaselineSeq = EquippedWeapon->GetActiveReloadOutcomeSeq();
			// Stay shorter than a perfect reload so a late retry cannot start a second
			// reload after a perfect server reload finishes.
			ReloadRetryUntil = Now + 1.0f;
		}
	}

	Server_RequestReload();
}

void ASRMarineCharacter::Input_Cover(const FInputActionValue& Value)
{
	// Cover and its jump fallback must not stop an active slide.
	if (!IsAlive() || !CoverComponent || bIsSliding)
	{
		return;
	}

	if (CoverComponent->IsInCover())
	{
		if (CoverComponent->TryVault())
		{
			Server_Vault();
		}
		else
		{
			CoverComponent->ExitCover();
			Server_ExitCover();
		}
		return;
	}

	FVector Approach = FVector::ZeroVector;
	GetMoveIntentWorld(Approach);
	if (Approach.IsNearlyZero())
	{
		Approach = GetActorForwardVector();
	}

	if (CoverComponent->TryEnterCover(Approach))
	{
		Server_EnterCover(Approach);
		return;
	}

	// No usable cover: this is the jump / jetpack input.
	Jump();
}

void ASRMarineCharacter::Input_SprintStarted(const FInputActionValue& Value)
{
	if (!IsAlive())
	{
		return;
	}

	if (CoverComponent && CoverComponent->IsInCover())
	{
		// Sprint in cover with a direction = cover-to-cover dash.
		if (!MoveInputRaw.IsNearlyZero())
		{
			FVector Direction = FVector::ZeroVector;
			GetMoveIntentWorld(Direction);
			if (CoverComponent->TryCoverToCover(Direction))
			{
				Server_CoverToCover(Direction);
			}
		}
		return;
	}

	SetSprinting(true);
	Server_SetSprinting(true);
}

void ASRMarineCharacter::Input_SprintReleased(const FInputActionValue& Value)
{
	SetSprinting(false);
	Server_SetSprinting(false);
}

void ASRMarineCharacter::Input_Crouch(const FInputActionValue& Value)
{
	if (!IsAlive() || (CoverComponent && CoverComponent->IsInCover()))
	{
		return;
	}

	const bool bWantCrouch = !bIsCrouched;
	if (bWantCrouch)
	{
		Crouch();
	}
	else
	{
		UnCrouch();
	}
	Server_SetCrouch(bWantCrouch);
}

void ASRMarineCharacter::Input_Evade(const FInputActionValue& Value)
{
	const float Now = GetWorld() ? GetWorld()->GetTimeSeconds() : 0.0f;
	if (!IsAlive() || (CoverComponent && CoverComponent->IsInCover()))
	{
		return;
	}

	if (Now < NextEvadeTime)
	{
		return;
	}

	const USRTunables& Settings = USRTunables::Get();
	const bool bFast = bIsSprinting || GetVelocity().SizeSquared2D() > FMath::Square(Settings.WalkSpeed * 0.9f);
	const bool bGround = GetCharacterMovement()->IsMovingOnGround();
	if (bFast && bGround)
	{
		StartSlide();
	}
	else
	{
		DoRoll();
	}
}

void ASRMarineCharacter::Input_GrenadeStarted(const FInputActionValue& Value)
{
	if (!IsAlive())
	{
		return;
	}
	if (bWeaponBenchOpen)
	{
		RequestBenchScrapLoose();
		return;
	}
	if (GrenadeCount <= 0)
	{
		return;
	}
	bCookingGrenade = true;
	GrenadeCookStartTime = GetWorld() ? GetWorld()->GetTimeSeconds() : 0.0f;
}

void ASRMarineCharacter::Input_GrenadeReleased(const FInputActionValue& Value)
{
	if (!bCookingGrenade)
	{
		return;
	}

	bCookingGrenade = false;
	const float Now = GetWorld() ? GetWorld()->GetTimeSeconds() : 0.0f;
	const float Cooked = FMath::Max(0.0f, Now - GrenadeCookStartTime);
	Server_ThrowGrenade(SelectedGrenade, Cooked);
}

void ASRMarineCharacter::Input_CycleGrenade(const FInputActionValue& Value)
{
	const uint8 Next = (static_cast<uint8>(SelectedGrenade) + 1) % 3;
	SelectedGrenade = static_cast<ESRGrenadeType>(Next);
}

void ASRMarineCharacter::Input_SpawnEnemy(const FInputActionValue& Value)
{
	UWorld* World = GetWorld();
	if (!World || !IsAlive() || !HasAuthority())
	{
		return;
	}
	if (ASRGameMode* GameMode = Cast<ASRGameMode>(World->GetAuthGameMode()))
	{
		constexpr int32 BaseSpawnBurstEnemies = 10;
		const int32 MaxSpawnBurstEnemies = FMath::Max(1, GameMode->GetScaledEnemyCount(BaseSpawnBurstEnemies));
		// Killed enemies free their burst slot, so a T press after kills spawns a
		// replacement and the 2.5 s hold reaches the surviving enemies too.
		SpawnSequenceEnemies.RemoveAll([](const TWeakObjectPtr<ASREnemyCharacter>& Entry)
		{
			const ASREnemyCharacter* EntryEnemy = Entry.Get();
			return !IsValid(EntryEnemy) || !EntryEnemy->IsAlive();
		});
		if (SpawnSequenceEnemies.Num() >= MaxSpawnBurstEnemies)
		{
			return;
		}
		if (ASREnemyCharacter* Enemy = GameMode->SpawnEnemyNear(this))
		{
			SpawnSequenceEnemies.Add(Enemy);
			// Station spawn burst: at most ten enemies per T-key burst. Each press while the
			// burst is below ten adds one enemy and holds every enemy of the burst from firing
			// until 2.5 s after the latest T press, so the full ten-enemy set can spawn at a
			// normal key pace before any of them shoots. Presses after ten are ignored: they add
			// no enemy and do not extend the first-shot hold. Damage stays enabled and the
			// Marine stays damageable; this only holds the first shot.
			for (const TWeakObjectPtr<ASREnemyCharacter>& Entry : SpawnSequenceEnemies)
			{
				if (ASREnemyCharacter* BurstEnemy = Entry.Get(); IsValid(BurstEnemy))
				{
					BurstEnemy->DelayAttack(2.5f);
				}
			}
		}
	}
}

void ASRMarineCharacter::Input_StartAlienEncounter(const FInputActionValue& Value)
{
	if (!GetWorld() || !IsAlive())
	{
		return;
	}
	if (HasAuthority())
	{
		StartAlienEncounterOnServer();
	}
	else
	{
		Server_StartAlienEncounter();
	}
}

void ASRMarineCharacter::Server_StartAlienEncounter_Implementation()
{
	StartAlienEncounterOnServer();
}

void ASRMarineCharacter::StartAlienEncounterOnServer()
{
	if (!HasAuthority())
	{
		return;
	}
	if (ASRGameMode* GameMode = GetWorld() ? Cast<ASRGameMode>(GetWorld()->GetAuthGameMode()) : nullptr)
	{
		GameMode->StartAlienEncounter(this);
	}
}

void ASRMarineCharacter::Input_CycleDifficulty(const FInputActionValue& Value)
{
	if (UWorld* World = GetWorld())
	{
		if (USRDifficultySubsystem* Difficulty = World->GetSubsystem<USRDifficultySubsystem>())
		{
			Difficulty->CycleDifficultyMode();
		}
	}
}

void ASRMarineCharacter::Input_ToggleLoadoutScreen(const FInputActionValue& Value)
{
	if (ASRPlayerController* SRPC = Cast<ASRPlayerController>(GetController()))
	{
		if (SRPC->IsLocalController())
		{
			if (SRPC->IsLoadoutScreenOpen())
			{
				SRPC->CloseLoadoutScreen();
			}
			else
			{
				SRPC->OpenLoadoutScreen();
			}
		}
	}
}

void ASRMarineCharacter::Input_LoadoutNextPreset(const FInputActionValue& Value)
{
	if (ASRPlayerController* SRPC = Cast<ASRPlayerController>(GetController()))
	{
		if (SRPC->IsLocalController() && SRPC->IsLoadoutScreenOpen())
		{
			SRPC->CycleLoadoutPreset(1);
		}
	}
}

void ASRMarineCharacter::Input_LoadoutNextPalette(const FInputActionValue& Value)
{
	if (ASRPlayerController* SRPC = Cast<ASRPlayerController>(GetController()))
	{
		if (SRPC->IsLocalController() && SRPC->IsLoadoutScreenOpen())
		{
			SRPC->CycleLoadoutPalette(1);
		}
	}
}

void ASRMarineCharacter::Input_LoadoutNextOutfit(const FInputActionValue& Value)
{
	if (ASRPlayerController* SRPC = Cast<ASRPlayerController>(GetController()))
	{
		if (SRPC->IsLocalController() && SRPC->IsLoadoutScreenOpen())
		{
			SRPC->CycleLoadoutOutfit(1);
		}
	}
}

void ASRMarineCharacter::Input_LoadoutNextWeapon(const FInputActionValue& Value)
{
	if (ASRPlayerController* SRPC = Cast<ASRPlayerController>(GetController()))
	{
		if (SRPC->IsLocalController() && SRPC->IsLoadoutScreenOpen())
		{
			SRPC->CycleLoadoutWeapon(1);
		}
	}
}

void ASRMarineCharacter::Input_LoadoutConfirm(const FInputActionValue& Value)
{
	if (ASRPlayerController* SRPC = Cast<ASRPlayerController>(GetController()))
	{
		if (SRPC->IsLocalController() && SRPC->IsLoadoutScreenOpen())
		{
			SRPC->ConfirmLoadout();
		}
	}
}

void ASRMarineCharacter::Input_LoadoutNextSkill(const FInputActionValue& Value)
{
	if (ASRPlayerController* SRPC = Cast<ASRPlayerController>(GetController()))
	{
		if (SRPC->IsLocalController() && SRPC->IsLoadoutScreenOpen())
		{
			SRPC->CycleSkill(1);
		}
	}
}

void ASRMarineCharacter::Input_LoadoutBuySkill(const FInputActionValue& Value)
{
	if (ASRPlayerController* SRPC = Cast<ASRPlayerController>(GetController()))
	{
		if (SRPC->IsLocalController() && SRPC->IsLoadoutScreenOpen())
		{
			SRPC->BuySelectedSkill();
		}
	}
}

void ASRMarineCharacter::Input_LoadoutNextQuartermaster(const FInputActionValue& Value)
{
	if (ASRPlayerController* SRPC = Cast<ASRPlayerController>(GetController()))
	{
		if (SRPC->IsLocalController() && SRPC->IsLoadoutScreenOpen())
		{
			SRPC->CycleQuartermasterItem(1);
		}
	}
}

void ASRMarineCharacter::Input_LoadoutBuyQuartermaster(const FInputActionValue& Value)
{
	if (ASRPlayerController* SRPC = Cast<ASRPlayerController>(GetController()))
	{
		if (SRPC->IsLocalController() && SRPC->IsLoadoutScreenOpen())
		{
			SRPC->BuySelectedQuartermasterItem();
		}
	}
}

void ASRMarineCharacter::Input_SectorPrevious(const FInputActionValue& Value)
{
	if (ASRPlayerController* SRPC = Cast<ASRPlayerController>(GetController()))
	{
		if (SRPC->IsLocalController())
		{
			SRPC->CycleSectorStation(-1);
		}
	}
}

void ASRMarineCharacter::Input_SectorNext(const FInputActionValue& Value)
{
	if (ASRPlayerController* SRPC = Cast<ASRPlayerController>(GetController()))
	{
		if (SRPC->IsLocalController())
		{
			SRPC->CycleSectorStation(1);
		}
	}
}

void ASRMarineCharacter::Input_SectorDeploy(const FInputActionValue& Value)
{
	if (ASRPlayerController* SRPC = Cast<ASRPlayerController>(GetController()))
	{
		if (SRPC->IsLocalController() && SRPC->IsOnSectorMap() && !SRPC->IsLoadoutScreenOpen())
		{
			SRPC->DeployToSelectedStation();
		}
	}
}

// -------------------------------------------------------------------- helpers

void ASRMarineCharacter::SetAiming(bool bNewAiming)
{
	if (bIsAiming == bNewAiming)
	{
		return;
	}
	bIsAiming = bNewAiming;
	ApplyMovementSpeeds();

	// bIsAiming is replicated and only the server may write it, or the server's
	// old value overwrites the client's lean a moment later.
	if (!HasAuthority())
	{
		Server_SetAiming(bNewAiming);
	}
}

void ASRMarineCharacter::SetSprinting(bool bNewSprinting)
{
	if (!IsAlive() || bIsSprinting == bNewSprinting)
	{
		return;
	}
	bIsSprinting = bNewSprinting;
	ApplyMovementSpeeds();
}

void ASRMarineCharacter::StartSlide()
{
	if (bIsSliding)
	{
		return;
	}
	UCharacterMovementComponent* Move = GetCharacterMovement();
	if (!Move || !Move->IsMovingOnGround())
	{
		return;
	}

	const USRTunables& Settings = USRTunables::Get();
	const FVector Direction = GetVelocity().GetSafeNormal2D();
	if (Direction.IsNearlyZero())
	{
		return;
	}

	bIsSliding = true;
	SlideDirection = Direction;
	SlideStartLocation = GetActorLocation();
	SlideSpeed = Settings.SlideSpeed * FMath::Max(0.1f, LoadoutSpeedScale);
	bIsSprinting = false;
	ApplyMovementSpeeds(); // leaving sprint must restore the walk speed, not keep it
	SetSlideMovement(true);
	const float StartFriction = Move
		? FMath::Max(0.0f, Move->BrakingFriction) * FMath::Max(0.0f, Move->BrakingFrictionFactor) : 0.0f;
	SlideEndTarget = SlideStartLocation + Direction * SlideCurveDistance(Settings.SlideDuration, StartFriction);
	SlideEndTarget.Z = SlideStartLocation.Z;
	if (!HasAuthority())
	{
		SlideRequestStartLocation = SlideStartLocation;
		SlideRequestDirection = Direction;
		SlideRequestSpeed = SlideSpeed;
		++SlideStartRequestSeq;
		SlideStartSendCount = 0;
		SlideStartFirstSendTime = GetWorld() ? GetWorld()->GetTimeSeconds() : -1.0f;
		NextSlideStartRetryTime = SlideStartFirstSendTime + 0.12f;
		SendSlideStartRequest();
		Server_SetSprinting(false);
	}
	Move->Velocity = Direction * SlideSpeed;
	if (!HasAuthority())
	{
		// The owner predicts its slide. Server corrections must not pull it back while it runs.
		Move->bClientIgnoreMovementCorrections = true;
	}
	NextEvadeTime = GetWorld()->GetTimeSeconds() + Settings.SlideDuration + Settings.SlideCooldown;
	bSlideDurationStarted = false;
	OnSlideStarted();
}

float ASRMarineCharacter::GetSlideSpeed() const
{
	if (SlideSpeed > 0.0f)
	{
		return SlideSpeed;
	}
	const USRTunables& Settings = USRTunables::Get();
	return Settings.SlideSpeed * FMath::Max(0.1f, LoadoutSpeedScale);
}

float ASRMarineCharacter::SlideCurveDistance(float Time, float EffectiveFriction) const
{
	const USRTunables& Settings = USRTunables::Get();
	const float Clamped = FMath::Clamp(Time, 0.0f, FMath::Max(0.001f, Settings.SlideDuration));
	const float Speed = GetSlideSpeed();
	return EffectiveFriction > 1e-4f
		? Speed / EffectiveFriction * (1.0f - FMath::Exp(-EffectiveFriction * Clamped))
		: Speed * Clamped;
}

float ASRMarineCharacter::SlideCurveTime(float Distance, float EffectiveFriction) const
{
	const USRTunables& Settings = USRTunables::Get();
	const float Duration = FMath::Max(0.001f, Settings.SlideDuration);
	const float Speed = GetSlideSpeed();
	const float TotalDistance = SlideCurveDistance(Duration, EffectiveFriction);
	if (Distance <= 0.0f)
	{
		return 0.0f;
	}
	if (Distance >= TotalDistance)
	{
		return Duration;
	}
	return EffectiveFriction > 1e-4f
		? -FMath::Loge(FMath::Clamp(1.0f - Distance * EffectiveFriction / Speed, 1e-4f, 1.0f)) / EffectiveFriction
		: Distance / Speed;
}

void ASRMarineCharacter::NotifySlideMoved()
{
	if (!bIsSliding || bSlideDurationStarted)
	{
		return;
	}

	// The key press can arrive after this frame's movement tick. Starting the timer here,
	// after the first slide move, gives both copies the full slide duration in movement time.
	bSlideDurationStarted = true;
	const USRTunables& Settings = USRTunables::Get();
	GetWorldTimerManager().SetTimer(SlideTimer, this, &ASRMarineCharacter::EndSlide, Settings.SlideDuration, false);
}

void ASRMarineCharacter::EndSlide()
{
	if (!bIsSliding)
	{
		return;
	}

	UCharacterMovementComponent* Move = GetCharacterMovement();
	const FVector EndedDirection = SlideDirection;
	const USRTunables& Settings = USRTunables::Get();
	const float EffectiveFriction = Move
		? FMath::Max(0.0f, Move->BrakingFriction) * FMath::Max(0.0f, Move->BrakingFrictionFactor) : 0.0f;
	const float TotalDistance = SlideCurveDistance(Settings.SlideDuration, EffectiveFriction);
	const float Along = FVector::DotProduct(GetActorLocation() - SlideStartLocation, EndedDirection);
	const bool bReachedEnd = Along >= TotalDistance - 0.5f;
	const float Speed = GetSlideSpeed();
	const float EndSpeed = EffectiveFriction > 1e-4f
		? Speed * FMath::Exp(-EffectiveFriction * Settings.SlideDuration) : Speed;

	// Capture where the slide actually reached before the final sweep to the shared target.
	const FVector ObservedEnd = GetActorLocation();
	// A timer tick can come before the last movement tick after a slow frame, or another move
	// can leave the copy off the end. Finish through one sweep to the shared end target, so
	// both copies end on the same point. A blocking hit stops at the contact point instead.
	FVector EndTarget = SlideEndTarget;
	if (FVector::Dist2D(EndTarget, SlideStartLocation) <= 0.5f)
	{
		EndTarget = SlideStartLocation + EndedDirection * TotalDistance;
	}
	EndTarget.Z = GetActorLocation().Z;
	bool bEndBlockedByWall = false;
	if (TotalDistance > 0.0f && FMath::Abs(Along - TotalDistance) > 0.5f)
	{
		FHitResult EndHit;
		SetActorLocation(EndTarget, true, &EndHit);
		bEndBlockedByWall = EndHit.bBlockingHit && FMath::Abs(EndHit.ImpactNormal.Z) < 0.7f;
		if (!bEndBlockedByWall && FVector::Dist2D(GetActorLocation(), EndTarget) > 0.5f)
		{
			// The sweep can report the floor the capsule rests on as a blocker. Keep the
			// fixed slide line there; a real wall still stops the sweep at its contact point.
			SetActorLocation(EndTarget, false);
		}
	}

	const float EndShortCm = FVector::Dist2D(GetActorLocation(), EndTarget);
	OnSlideEnded(ObservedEnd, EndTarget, bEndBlockedByWall, EndShortCm, EndShortCm <= 0.5f);

	bIsSliding = false;
	bSlideDurationStarted = false;
	SlideDirection = FVector::ZeroVector;
	SlideEndTarget = FVector::ZeroVector;
	if (HasAuthority())
	{
		if (Move && Move->MovementMode == MOVE_None)
		{
			Move->SetMovementMode(MOVE_Walking);
		}
	}
	else if (Move)
	{
		if (USRMarineMovementComponent* MarineMove = Cast<USRMarineMovementComponent>(Move))
		{
			MarineMove->ReleaseSlideCorrectionIgnore();
		}
		else
		{
			Move->bClientIgnoreMovementCorrections = false;
		}
	}
	SetSlideMovement(false);
	if (Move && bReachedEnd)
	{
		// Keep the slide's end speed so the walking brake carries the same short stop.
		Move->Velocity = EndedDirection * EndSpeed;
	}
}

void ASRMarineCharacter::OnSlideStarted()
{
}

void ASRMarineCharacter::OnSlideEnded(const FVector& ObservedEnd, const FVector& EndTarget, bool bBlockedByWall,
	float ShortCm, bool bReachedTarget)
{
}

void ASRMarineCharacter::SetSlideMovement(bool bActive)
{
	UCharacterMovementComponent* Move = GetCharacterMovement();
	if (!Move)
	{
		return;
	}

	if (!bActive)
	{
		Move->bUseSeparateBrakingFriction = false;
		Move->BrakingDecelerationWalking = SlideSavedBrakingDeceleration;
		ApplyMovementSpeeds();
		return;
	}

	const USRTunables& Settings = USRTunables::Get();
	// The movement tick clamps velocity to MaxWalkSpeed, and the walking brake stops the
	// slide in about half a second. Only the slide friction may slow it.
	Move->MaxWalkSpeed = GetSlideSpeed();
	Move->bUseSeparateBrakingFriction = true;
	Move->BrakingFriction = Settings.SlideBrakingFriction;
	SlideSavedBrakingDeceleration = Move->BrakingDecelerationWalking;
	Move->BrakingDecelerationWalking = 0.0f;
}

void ASRMarineCharacter::DoRoll()
{
	const USRTunables& Settings = USRTunables::Get();

	FVector Direction = FVector::ZeroVector;
	GetMoveIntentWorld(Direction);
	Direction.Z = 0.0f;
	Direction = Direction.GetSafeNormal();
	if (Direction.IsNearlyZero())
	{
		Direction = GetActorForwardVector();
	}

	LaunchCharacter(Direction * Settings.RollImpulse, true, false);
	LaunchCharacter(FVector(0.0f, 0.0f, Settings.RollUpImpulse), false, true);
	NextEvadeTime = GetWorld()->GetTimeSeconds() + Settings.RollCooldown;
}

void ASRMarineCharacter::GetMoveIntentWorld(FVector& OutDirection) const
{
	const FRotator YawRotation(0.0f, GetControlRotation().Yaw, 0.0f);
	const FVector Forward = FRotationMatrix(YawRotation).GetUnitAxis(EAxis::X);
	const FVector Right = FRotationMatrix(YawRotation).GetUnitAxis(EAxis::Y);

	if (MoveInputRaw.IsNearlyZero())
	{
		OutDirection = Forward;
		return;
	}

	OutDirection = (Forward * MoveInputRaw.Y + Right * MoveInputRaw.X).GetSafeNormal();
}

void ASRMarineCharacter::SetCoverCrouch(bool bNewCrouching)
{
	bCoverCrouching = bNewCrouching;
}

void ASRMarineCharacter::SetCoverStanding(bool bNewStanding)
{
	bCoverStanding = bNewStanding;
}

void ASRMarineCharacter::AddRecoil(float PitchDegrees, float YawDegrees)
{
	if (!IsAlive())
	{
		return;
	}

	AController* AimController = GetController();
	if (!AimController)
	{
		return;
	}

	// The server's copy of a client control rotation can arrive wrapped as 0..360 (355.13 for
	// -4.87), so wrap both axes to -180..180 before the pitch clamp and the yaw add.
	FRotator Aim = AimController->GetControlRotation();
	Aim.Pitch = FMath::Clamp(FRotator::NormalizeAxis(Aim.Pitch + PitchDegrees), -80.0f, 80.0f);
	Aim.Yaw = FRotator::NormalizeAxis(Aim.Yaw + YawDegrees);
	Aim.Roll = 0.0f;
	AimController->SetControlRotation(Aim);
}

void ASRMarineCharacter::PlayHeavyStepShake()
{
	const float Scale = FMath::Max(0.0f, USRTunables::Get().HeavyFootstepShakeScale);
	if (Scale <= 0.0f)
	{
		return;
	}
	APlayerController* PC = Cast<APlayerController>(GetController());
	if (!PC || !PC->IsLocalController())
	{
		return;
	}
	if (APlayerCameraManager* CameraManager = PC->PlayerCameraManager)
	{
		CameraManager->StartCameraShake(USRHeavyStepCameraShake::StaticClass(), Scale);
	}
}

void ASRMarineCharacter::PlayFireShake(float Scale)
{
	// The scale is kept as requested, so a skipped shake reads as a scale above zero with the
	// played flag false. A scale of zero means the shot asked for no shake at all.
	LastFireShakeScale = Scale;
	bLastFireShakePlayed = false;

	APlayerController* PC = Cast<APlayerController>(GetController());
	if (!PC || !PC->IsLocalController() || Scale <= 0.0f)
	{
		return;
	}

	if (APlayerCameraManager* CameraManager = PC->PlayerCameraManager)
	{
		// The flag is set after the call, so it says this shot's shake started on the camera.
		if (CameraManager->StartCameraShake(USRFireCameraShake::StaticClass(), Scale))
		{
			bLastFireShakePlayed = true;
		}
	}
}

float ASRMarineCharacter::GetLeanAmount() const
{
	return CoverComponent ? CoverComponent->GetLeanAmount() : 0.0f;
}

bool ASRMarineCharacter::IsInCover() const
{
	return CoverComponent ? CoverComponent->IsInCover() : false;
}

bool ASRMarineCharacter::IsTallCoverFiringBlocked() const
{
	if (!CoverComponent || !CoverComponent->IsInCover()
		|| CoverComponent->GetCoverType() != ESRCoverType::High)
	{
		return false;
	}
	// High cover never allows gunfire over the top, even in the raised standing hold.
	// Leaning out past the side edge is the only way to fire from high cover.
	return FMath::Abs(CoverComponent->GetLeanAmount()) < 0.6f;
}

float ASRMarineCharacter::GetMaxHealth() const
{
	return USRTunables::Get().MaxHealth + SRMetaProgression::GetMaxHealthBonus(GetSkillRank(TEXT("vitality")));
}

float ASRMarineCharacter::GetVaultHeightLimit() const
{
	return USRTunables::Get().VaultMaxHeight * FMath::Max(0.1f, LoadoutVaultScale);
}

FVector ASRMarineCharacter::GetCameraLocation() const
{
	return Camera ? Camera->GetComponentLocation() : GetActorLocation();
}

FRotator ASRMarineCharacter::GetCameraRotation() const
{
	return Camera ? Camera->GetComponentRotation() : GetControlRotation();
}

float ASRMarineCharacter::GetCameraFov() const
{
	return Camera ? Camera->FieldOfView : 0.0f;
}

bool ASRMarineCharacter::IsFlashBlinded() const
{
	return FlashBlindRemaining > 0.0f;
}

void ASRMarineCharacter::ApplyFlashbang(float BlindDuration)
{
	if (!HasAuthority() || BlindDuration <= 0.0f)
	{
		return;
	}
	FlashBlindRemaining = FMath::Max(FlashBlindRemaining, BlindDuration);
	UE_LOG(LogAetherwakeEmpires, Log, TEXT("%s flash blinded for %.2fs"), *GetName(), FlashBlindRemaining);
}

float ASRMarineCharacter::GetFlashlightChargeFraction() const
{
	const float Max = USRTunables::Get().FlashlightBatteryLifeSeconds;
	return Max > 0.0f ? FMath::Clamp(FlashlightChargeSeconds / Max, 0.0f, 1.0f) : 0.0f;
}

void ASRMarineCharacter::ApplyFlashlightSettings()
{
	const USRTunables& Settings = USRTunables::Get();
	if (HelmetFlashlight)
	{
		HelmetFlashlight->SetIntensity(Settings.FlashlightIntensity);
		HelmetFlashlight->SetAttenuationRadius(Settings.FlashlightRangeCm);
		HelmetFlashlight->SetInnerConeAngle(Settings.FlashlightInnerConeDegrees);
		HelmetFlashlight->SetOuterConeAngle(Settings.FlashlightOuterConeDegrees);
		HelmetFlashlight->SetLightColor(FLinearColor(0.92f, 0.96f, 1.0f));
	}
	UpdateFlashlightVisual();
}

void ASRMarineCharacter::UpdateFlashlightVisual()
{
	if (!HelmetFlashlight)
	{
		return;
	}
	const bool bLit = bFlashlightOn && FlashlightChargeSeconds > 0.0f;
	HelmetFlashlight->SetVisibility(bLit);
	HelmetFlashlight->SetIntensity(bLit ? USRTunables::Get().FlashlightIntensity : 0.0f);
}

void ASRMarineCharacter::SetFlashlightOn(bool bNewOn)
{
	if (!HasAuthority() || !IsAlive())
	{
		return;
	}
	const USRTunables& Settings = USRTunables::Get();
	if (bNewOn)
	{
		if (FlashlightChargeSeconds <= 0.0f)
		{
			if (SpareBatteries <= 0)
			{
				bFlashlightOn = false;
				UpdateFlashlightVisual();
				UE_LOG(LogAetherwakeEmpires, Log, TEXT("[Flashlight] %s has no charge and no spare battery."), *GetName());
				return;
			}
			--SpareBatteries;
			FlashlightChargeSeconds = Settings.FlashlightBatteryLifeSeconds;
			UE_LOG(LogAetherwakeEmpires, Log, TEXT("[Flashlight] %s loaded a spare battery (spares left %d)."), *GetName(), SpareBatteries);
		}
		bFlashlightOn = true;
	}
	else
	{
		bFlashlightOn = false;
	}
	UpdateFlashlightVisual();
	UE_LOG(LogAetherwakeEmpires, Log, TEXT("[Flashlight] %s flashlight %s, charge %.1f s, spares %d."),
		*GetName(), bFlashlightOn ? TEXT("on") : TEXT("off"), FlashlightChargeSeconds, SpareBatteries);
}

void ASRMarineCharacter::Server_SetFlashlight_Implementation(bool bNewOn)
{
	SetFlashlightOn(bNewOn);
}

void ASRMarineCharacter::ToggleFlashlight()
{
	if (!IsAlive())
	{
		return;
	}
	if (HasAuthority())
	{
		SetFlashlightOn(!bFlashlightOn);
	}
	else
	{
		Server_SetFlashlight(!bFlashlightOn);
	}
}

bool ASRMarineCharacter::GrantSpareBattery()
{
	if (!HasAuthority())
	{
		return false;
	}
	const USRTunables& Settings = USRTunables::Get();
	if (SpareBatteries >= Settings.FlashlightMaxSpareBatteries)
	{
		return false;
	}
	++SpareBatteries;
	return true;
}

void ASRMarineCharacter::SetFlashlightChargeForTest(float Seconds)
{
	if (!HasAuthority())
	{
		return;
	}
	FlashlightChargeSeconds = FMath::Clamp(Seconds, 0.0f, USRTunables::Get().FlashlightBatteryLifeSeconds);
	UpdateFlashlightVisual();
}

void ASRMarineCharacter::ResetHealthForTest()
{
	if (HasAuthority())
	{
		Health = GetMaxHealth();
	}
}

float ASRMarineCharacter::TakeDamage(float DamageAmount, const FDamageEvent& DamageEvent, AController* EventInstigator, AActor* DamageCauser)
{
	if (!IsAlive() || DamageAmount <= 0.0f || !HasAuthority())
	{
		return 0.0f;
	}

	const float Mitigated = DamageAmount * (1.0f - FMath::Clamp(LoadoutDamageResistance, 0.0f, 0.95f));
	const float Allowed = Super::TakeDamage(Mitigated, DamageEvent, EventInstigator, DamageCauser);
	if (Allowed <= 0.0f)
	{
		return 0.0f;
	}

	Health = FMath::Max(0.0f, Health - Allowed);
	if (Health <= 0.0f)
	{
		Die();
	}
	return Allowed;
}

void ASRMarineCharacter::Die()
{
	UE_LOG(LogAetherwakeEmpires, Warning, TEXT("%s is down."), *GetName());

	// A dead Marine must not keep firing through the weapon's loop timer.
	bServerFiringRemote = false;
	GetWorldTimerManager().ClearTimer(RemoteFireStopTimer);
	if (EquippedWeapon)
	{
		EquippedWeapon->StopFire();
	}
	bCookingGrenade = false;
	bFlashlightOn = false;
	UpdateFlashlightVisual();

	if (CoverComponent)
	{
		CoverComponent->HandleOwnerDied();
	}

	if (UCharacterMovementComponent* Move = GetCharacterMovement())
	{
		Move->DisableMovement();
	}

	if (APlayerController* PC = Cast<APlayerController>(GetController()))
	{
		DisableInput(PC);
	}
}

// ------------------------------------------------------------------------ RPCs

void ASRMarineCharacter::Server_EnterCover_Implementation(FVector ApproachDirection)
{
	if (!CoverComponent)
	{
		return;
	}

	// The owner predicted the snap already. Always answer, so the owner can drop a snap
	// the server refused or move to the slot the server reserved instead.
	CoverComponent->TryEnterCover(ApproachDirection);
	Client_EnterCoverResult(CoverComponent->GetCurrentCover(), CoverComponent->GetCurrentSlot().Index);
}

void ASRMarineCharacter::Client_EnterCoverResult_Implementation(ASRCoverActor* Cover, int32 SlotIndex)
{
	if (!CoverComponent)
	{
		return;
	}

	if (!Cover)
	{
		CoverComponent->CancelPredictedCover();
		return;
	}

	CoverComponent->ConfirmEnterCover(Cover, SlotIndex);
}

void ASRMarineCharacter::Server_ExitCover_Implementation()
{
	if (CoverComponent)
	{
		CoverComponent->ExitCover();
	}
}

void ASRMarineCharacter::Server_Vault_Implementation()
{
	if (CoverComponent)
	{
		CoverComponent->TryVault();
	}
}

void ASRMarineCharacter::Server_CoverToCover_Implementation(FVector Direction)
{
	if (CoverComponent)
	{
		CoverComponent->TryCoverToCover(Direction);
	}
}

void ASRMarineCharacter::Server_MoveAlongCover_Implementation(float Axis)
{
	if (CoverComponent && CoverComponent->IsInCover())
	{
		CoverComponent->MoveAlongCover(Axis);
	}
}

void ASRMarineCharacter::Server_SetSprinting_Implementation(bool bNewSprinting)
{
	SetSprinting(bNewSprinting);
}

void ASRMarineCharacter::Server_SetAiming_Implementation(bool bNewAiming)
{
	SetAiming(bNewAiming);
}

void ASRMarineCharacter::Server_StartSlide_Implementation(FVector StartLocation, FVector Direction, float Speed, int32 RequestSeq)
{
	const FVector Dir = Direction.GetSafeNormal2D();
	if (Dir.IsNearlyZero() || bIsSliding || !IsAlive())
	{
		return;
	}
	SlideStartAckSeq = RequestSeq;

	if (CoverComponent && CoverComponent->GetCoverState() != ESRCoverState::None)
	{
		// A slide is not a cover move. Leave any cover state on the server copy first, so
		// the cover component cannot hold the body while the slide runs.
		CoverComponent->ExitCover();
	}

	bIsSliding = true;
	SlideDirection = Dir;
	SlideStartLocation = GetActorLocation();
	ForceNetUpdate();

	const USRTunables& Settings = USRTunables::Get();
	SlideSpeed = FMath::Max(1.0f, Speed);
	bIsSprinting = false;
	ApplyMovementSpeeds();
	SetSlideMovement(true);
	UCharacterMovementComponent* Move = GetCharacterMovement();
	const float StartFriction = Move
		? FMath::Max(0.0f, Move->BrakingFriction) * FMath::Max(0.0f, Move->BrakingFrictionFactor) : 0.0f;
	// The server predicts the whole slide from the start, direction and speed.
	SlideEndTarget = SlideStartLocation + Dir * SlideCurveDistance(Settings.SlideDuration, StartFriction);
	if (Move)
	{
		if (Move->MovementMode == MOVE_None)
		{
			Move->SetMovementMode(MOVE_Walking);
		}
		Move->Velocity = Dir * SlideSpeed;
	}
	NextEvadeTime = GetWorld()->GetTimeSeconds() + Settings.SlideDuration + Settings.SlideCooldown;
	bSlideDurationStarted = false;
	OnSlideStarted();
}

void ASRMarineCharacter::Server_SetFiring_Implementation(bool bNewFiring, FRotator AimRotation, int32 FireSeq, float HoldSeconds)
{
	const bool bRemote = !IsLocallyControlled();
	if (bRemote && !bNewFiring)
	{
		StopRemoteFiring(FireSeq, HoldSeconds);
		return;
	}
	if (bRemote)
	{
		ServerFireSeq = FireSeq;
		bServerFiringRemote = true;
		RemoteFireStartTime = GetWorld() ? GetWorld()->GetTimeSeconds() : 0.0f;
		GetWorldTimerManager().ClearTimer(RemoteFireStopTimer);
	}
	if (!EquippedWeapon)
	{
		return;
	}

	if (bNewFiring)
	{
		if (IsTallCoverFiringBlocked())
		{
			EquippedWeapon->StopFire();
			return;
		}
		// A rotator travels compressed as 0..360, so a client pitch of -4.87 arrives as 355.13. Clamping
		// that raw value pinned it to +80 and the first round of a burst flew straight up. Wrap the
		// axes back to -180..180 before the clamp.
		AimRotation.Pitch = FRotator::NormalizeAxis(AimRotation.Pitch);
		AimRotation.Yaw = FRotator::NormalizeAxis(AimRotation.Yaw);
		AimRotation.Pitch = FMath::Clamp(AimRotation.Pitch, -80.0f, 80.0f);
		AimRotation.Roll = 0.0f;
		if (AController* AimController = GetController())
		{
			AimController->SetControlRotation(AimRotation);
		}
		// A remote client's burst freezes the press aim for every round instead of
		// reading a live or stale controller rotation.
		EquippedWeapon->StartFire(&AimRotation, bRemote);
	}
	else
	{
		EquippedWeapon->StopFire();
	}
}

void ASRMarineCharacter::StopRemoteFiringFromController(int32 FireSeq, float HoldSeconds)
{
	if (HasAuthority() && !IsLocallyControlled())
	{
		StopRemoteFiring(FireSeq, HoldSeconds);
	}
}

void ASRMarineCharacter::StopRemoteFiring(int32 FireSeq, float HoldSeconds)
{
	if (!bServerFiringRemote || FireSeq != ServerFireSeq)
	{
		return;
	}
	UWorld* World = GetWorld();
	// Under loss the reliable press can arrive late with the release queued behind it.
	// Finish the hold time the client reported instead of stopping after the first round.
	const float ClampedHold = FMath::Clamp(HoldSeconds, 0.0f, 10.0f);
	const float Remaining = World ? (RemoteFireStartTime + ClampedHold) - World->GetTimeSeconds() : 0.0f;
	if (World && Remaining > 0.01f)
	{
		if (!World->GetTimerManager().IsTimerActive(RemoteFireStopTimer))
		{
			GetWorldTimerManager().SetTimer(RemoteFireStopTimer,
				FTimerDelegate::CreateUObject(this, &ASRMarineCharacter::FinishRemoteFiring, FireSeq), Remaining, false);
		}
		return;
	}
	bServerFiringRemote = false;
	GetWorldTimerManager().ClearTimer(RemoteFireStopTimer);
	if (EquippedWeapon)
	{
		EquippedWeapon->StopFire();
	}
}

void ASRMarineCharacter::FinishRemoteFiring(int32 FireSeq)
{
	if (!bServerFiringRemote || FireSeq != ServerFireSeq)
	{
		return;
	}
	bServerFiringRemote = false;
	if (EquippedWeapon)
	{
		EquippedWeapon->StopFire();
	}
}

void ASRMarineCharacter::Server_StopFiring_Implementation(int32 FireSeq, float HoldSeconds)
{
	if (!IsLocallyControlled())
	{
		StopRemoteFiring(FireSeq, HoldSeconds);
	}
}

void ASRMarineCharacter::Server_SwitchWeapon_Implementation()
{
	if (!EquippedWeapon)
	{
		return;
	}

	UWorld* World = GetWorld();
	if (!World)
	{
		return;
	}

	UClass* NextClass = GetNextWeaponClass(EquippedWeapon);

	FActorSpawnParameters SpawnParams;
	SpawnParams.Owner = this;
	SpawnParams.Instigator = this;
	SpawnParams.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;

	ASRWeaponBase* Next = World->SpawnActor<ASRWeaponBase>(NextClass, GetActorTransform(), SpawnParams);
	if (!Next)
	{
		UE_LOG(LogAetherwakeEmpires, Error, TEXT("Failed to spawn the switched weapon."));
		return;
	}

	ASRWeaponBase* Old = EquippedWeapon;
	Old->StopFire();
	EquippedWeapon = Next;
	Next->SetEquippedBy(this);
	Old->Destroy();

	UE_LOG(LogAetherwakeEmpires, Log, TEXT("Switched to %s (%d rounds)"), *Next->GetName(), Next->GetMagazineSize());
}

bool ASRMarineCharacter::EquipWeaponById(FName WeaponId)
{
	if (!HasAuthority() || !IsAlive())
	{
		return false;
	}
	if (!SRWeaponCatalog::FindWeapon(WeaponId))
	{
		return false;
	}
	if (WeaponInventory && !WeaponInventory->OwnsWeapon(WeaponId))
	{
		return false;
	}
	if (EquippedWeapon && EquippedWeapon->GetCatalogWeaponId() == WeaponId)
	{
		return true;
	}
	UWorld* World = GetWorld();
	if (!World)
	{
		return false;
	}

	FActorSpawnParameters SpawnParams;
	SpawnParams.Owner = this;
	SpawnParams.Instigator = this;
	SpawnParams.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	ASRWeaponBase* Next = World->SpawnActorDeferred<ASRWeaponBase>(ASRWeaponBase::StaticClass(),
		GetActorTransform(), this, this, ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
	if (!Next)
	{
		return false;
	}
	Next->ConfigureFromCatalog(WeaponId);
	FSRWeaponBuild Build;
	if (WeaponInventory)
	{
		Build = WeaponInventory->GetBuildForWeapon(WeaponId);
	}
	Next->SetEquippedParts(Build.Slots);
	UGameplayStatics::FinishSpawningActor(Next, GetActorTransform());

	ASRWeaponBase* Old = EquippedWeapon;
	if (Old)
	{
		Old->StopFire();
	}
	EquippedWeapon = Next;
	Next->SetEquippedBy(this);
	if (Old)
	{
		Old->Destroy();
	}
	ApplyMovementSpeeds();
	UE_LOG(LogAetherwakeEmpires, Log, TEXT("Equipped catalog weapon %s (%d rounds, %d parts)"),
		*WeaponId.ToString(), Next->GetMagazineSize(), Next->GetEquippedPartCount());
	return true;
}

bool ASRMarineCharacter::CycleCatalogWeapon(int32 Direction)
{
	if (!HasAuthority())
	{
		return false;
	}
	TArray<FName> Owned;
	if (WeaponInventory && WeaponInventory->GetOwnedWeaponIds().Num() > 0)
	{
		Owned = WeaponInventory->GetOwnedWeaponIds();
	}
	else
	{
		for (const FSRWeaponDefinition& Definition : SRWeaponCatalog::GetWeapons())
		{
			Owned.Add(Definition.WeaponId);
		}
	}
	if (Owned.Num() == 0)
	{
		return false;
	}
	const FName CurrentId = EquippedWeapon ? EquippedWeapon->GetCatalogWeaponId() : NAME_None;
	int32 CurrentIndex = Owned.IndexOfByKey(CurrentId);
	if (CurrentIndex == INDEX_NONE)
	{
		CurrentIndex = Direction >= 0 ? -1 : 0;
	}
	const int32 Step = Direction >= 0 ? 1 : -1;
	const int32 NextIndex = (CurrentIndex + Step + Owned.Num()) % Owned.Num();
	return EquipWeaponById(Owned[NextIndex]);
}

void ASRMarineCharacter::Server_EquipWeaponById_Implementation(FName WeaponId)
{
	EquipWeaponById(WeaponId);
}

void ASRMarineCharacter::Server_CycleCatalogWeapon_Implementation(int32 Direction)
{
	CycleCatalogWeapon(Direction);
}

void ASRMarineCharacter::Server_CycleModSlot_Implementation(int32 SlotIndex)
{
	if (EquippedWeapon && WeaponInventory)
	{
		WeaponInventory->CyclePartForSlot(EquippedWeapon, SRWeaponCatalog::SlotFromIndex(SlotIndex));
	}
}

void ASRMarineCharacter::Server_UpgradeFirstPart_Implementation()
{
	if (!EquippedWeapon || !WeaponInventory)
	{
		return;
	}
	for (int32 SlotIdx = 0; SlotIdx < SRWeaponCatalog::NumModSlots; ++SlotIdx)
	{
		if (WeaponInventory->UpgradeEquippedPart(EquippedWeapon, SRWeaponCatalog::SlotFromIndex(SlotIdx)))
		{
			break;
		}
	}
}

void ASRMarineCharacter::Server_BenchOpen_Implementation()
{
	if (!IsAlive() || !FindNearbyWeaponBench())
	{
		return;
	}
	// The bench edits catalog weapons, whose six-slot build is saved in the inventory.
	if (EquippedWeapon && !EquippedWeapon->IsCatalogWeapon())
	{
		EquipWeaponById(TEXT("standard_assault_rifle"));
	}
	SetStationNotice(TEXT("WEAPON BENCH OPEN  |  1-6 SLOT  E/Z SWAP  V UPGRADE FITTED  F LOOSE  U UPGRADE LOOSE  G SCRAP"), 5.0f);
}

void ASRMarineCharacter::Server_InteractStationObjective_Implementation()
{
	if (!IsAlive())
	{
		return;
	}
	ASRStationObjective* Objective = FindNearbyStationObjective();
	if (!Objective)
	{
		SetStationNotice(TEXT("NO STATION OBJECTIVE IN RANGE"));
		return;
	}
	Objective->Complete(this);
	RefreshStationInteraction();
}

void ASRMarineCharacter::Server_SearchLootCrate_Implementation()
{
	if (!IsAlive())
	{
		return;
	}
	ASRLootCrate* Crate = FindNearbyLootCrate();
	if (!Crate)
	{
		SetStationNotice(TEXT("NO CRATE IN RANGE"));
		return;
	}
	Crate->Search(this);
}

void ASRMarineCharacter::Server_BenchSwapPart_Implementation(int32 SlotIndex, int32 Direction)
{
	if (!IsAlive() || !FindNearbyWeaponBench() || !EquippedWeapon || !WeaponInventory)
	{
		return;
	}
	const ESRWeaponModSlot Slot = SRWeaponCatalog::SlotFromIndex(FMath::Clamp(SlotIndex, 0, SRWeaponCatalog::NumModSlots - 1));
	if (WeaponInventory->CyclePartForSlot(EquippedWeapon, Slot, Direction))
	{
		if (const FSRPartInstance* Fitted = EquippedWeapon->GetEquippedPart(Slot))
		{
			const FSRPartDefinition* Def = SRWeaponCatalog::FindPart(Fitted->PartId);
			SetStationNotice(FString::Printf(TEXT("SWAPPED %s: %s LV%d"), *SRWeaponCatalog::GetSlotName(Slot),
				Def ? *Def->DisplayName : *Fitted->PartId.ToString(), Fitted->UpgradeLevel));
		}
	}
	else
	{
		SetStationNotice(FString::Printf(TEXT("NO LOOSE %s PART TO SWAP"), *SRWeaponCatalog::GetSlotName(Slot)));
	}
}

void ASRMarineCharacter::Server_BenchUpgradeEquipped_Implementation(int32 SlotIndex)
{
	if (!IsAlive() || !FindNearbyWeaponBench() || !EquippedWeapon || !WeaponInventory)
	{
		return;
	}
	const ESRWeaponModSlot Slot = SRWeaponCatalog::SlotFromIndex(FMath::Clamp(SlotIndex, 0, SRWeaponCatalog::NumModSlots - 1));
	const FSRPartInstance* Fitted = EquippedWeapon->GetEquippedPart(Slot);
	if (!Fitted)
	{
		SetStationNotice(FString::Printf(TEXT("NO PART FITTED IN %s"), *SRWeaponCatalog::GetSlotName(Slot)));
		return;
	}
	const FSRPartDefinition* Def = SRWeaponCatalog::FindPart(Fitted->PartId);
	const FString PartName = Def ? Def->DisplayName : Fitted->PartId.ToString();
	if (Fitted->UpgradeLevel >= SRWeaponCatalog::MaxUpgradeLevel)
	{
		SetStationNotice(FString::Printf(TEXT("%s IS ALREADY MAX LEVEL"), *PartName));
		return;
	}
	const int32 Cost = SRWeaponCatalog::GetUpgradeCost(Fitted->UpgradeLevel + 1);
	if (WeaponInventory->GetAlloy() < Cost)
	{
		SetStationNotice(FString::Printf(TEXT("NEED %d ALLOY TO UPGRADE %s (HAVE %d)"),
			Cost, *PartName, WeaponInventory->GetAlloy()));
		return;
	}
	if (WeaponInventory->UpgradeEquippedPart(EquippedWeapon, Slot))
	{
		const FSRPartInstance* Upgraded = EquippedWeapon->GetEquippedPart(Slot);
		SetStationNotice(FString::Printf(TEXT("UPGRADED %s TO LV%d (-%d ALLOY)"),
			*PartName, Upgraded ? Upgraded->UpgradeLevel : 0, Cost));
	}
}

void ASRMarineCharacter::Server_BenchUpgradeLoose_Implementation(int32 Serial)
{
	if (!IsAlive() || !FindNearbyWeaponBench() || !WeaponInventory)
	{
		return;
	}
	const FSRPartInstance* Part = WeaponInventory->FindPart(Serial);
	if (!Part)
	{
		SetStationNotice(TEXT("SELECT A LOOSE PART TO UPGRADE"));
		return;
	}
	const FSRPartDefinition* Def = SRWeaponCatalog::FindPart(Part->PartId);
	const FString PartName = Def ? Def->DisplayName : Part->PartId.ToString();
	if (Part->UpgradeLevel >= SRWeaponCatalog::MaxUpgradeLevel)
	{
		SetStationNotice(FString::Printf(TEXT("%s IS ALREADY MAX LEVEL"), *PartName));
		return;
	}
	const int32 Cost = SRWeaponCatalog::GetUpgradeCost(Part->UpgradeLevel + 1);
	if (WeaponInventory->GetAlloy() < Cost)
	{
		SetStationNotice(FString::Printf(TEXT("NEED %d ALLOY TO UPGRADE %s (HAVE %d)"),
			Cost, *PartName, WeaponInventory->GetAlloy()));
		return;
	}
	if (WeaponInventory->UpgradePart(Serial))
	{
		const FSRPartInstance* Upgraded = WeaponInventory->FindPart(Serial);
		SetStationNotice(FString::Printf(TEXT("UPGRADED LOOSE %s TO LV%d (-%d ALLOY)"),
			*PartName, Upgraded ? Upgraded->UpgradeLevel : 0, Cost));
	}
}

void ASRMarineCharacter::Server_BenchScrapLoose_Implementation(int32 Serial)
{
	if (!IsAlive() || !FindNearbyWeaponBench() || !WeaponInventory)
	{
		return;
	}
	const FSRPartInstance* Part = WeaponInventory->FindPart(Serial);
	if (!Part)
	{
		SetStationNotice(TEXT("SELECT A LOOSE PART TO SCRAP"));
		return;
	}
	const FSRPartDefinition* Def = SRWeaponCatalog::FindPart(Part->PartId);
	const FString PartName = Def ? Def->DisplayName : Part->PartId.ToString();
	const FString RarityName = Def ? SRWeaponCatalog::GetRarityName(Def->Rarity) : FString();
	const int32 Yield = WeaponInventory->ScrapPart(Serial, EquippedWeapon ? EquippedWeapon->GetWeaponAudio() : nullptr);
	if (Yield > 0)
	{
		SetStationNotice(FString::Printf(TEXT("SCRAPPED %s %s (+%d ALLOY)"), *RarityName, *PartName, Yield));
		RefreshBenchLooseSelection(false);
	}
	else
	{
		SetStationNotice(TEXT("SCRAP FAILED"));
	}
}

void ASRMarineCharacter::Server_RequestReload_Implementation()
{
	if (EquippedWeapon && !EquippedWeapon->IsReloading())
	{
		EquippedWeapon->StartReloadAuthority(EquippedWeapon->GetStats().ReloadTime);
	}
}

void ASRMarineCharacter::Server_RequestReloadRetry_Implementation()
{
	Server_RequestReload_Implementation();
}

void ASRMarineCharacter::Server_SubmitActiveReload_Implementation(float ReportedElapsed)
{
	if (EquippedWeapon)
	{
		EquippedWeapon->ApplyActiveReloadElapsed(ReportedElapsed);
	}
}

void ASRMarineCharacter::Server_SubmitActiveReloadRetry_Implementation(float ReportedElapsed)
{
	Server_SubmitActiveReload_Implementation(ReportedElapsed);
}

void ASRMarineCharacter::Server_ConfirmReloadEndSeen_Implementation(int32 EndedReloadSeq)
{
	ClientReloadEndAckSeq = FMath::Max(ClientReloadEndAckSeq, EndedReloadSeq);
}

void ASRMarineCharacter::Server_ConfirmCustomizationStep_Implementation(int32 StepSeq)
{
	ClientCustomizationAckSeq = FMath::Max(ClientCustomizationAckSeq, StepSeq);
}

void ASRMarineCharacter::Server_ThrowGrenade_Implementation(ESRGrenadeType Type, float CookedSeconds)
{
	if (GrenadeCount <= 0)
	{
		return;
	}

	UWorld* World = GetWorld();
	if (!World)
	{
		return;
	}

	const USRTunables& Settings = USRTunables::Get();
	const FVector AimDirection = GetControlRotation().Vector().GetSafeNormal();
	const FVector SpawnLocation = GetActorLocation() + AimDirection * 70.0f + FVector(0.0f, 0.0f, 40.0f);

	FActorSpawnParameters SpawnParams;
	SpawnParams.Owner = this;
	SpawnParams.Instigator = this;
	SpawnParams.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;

	ASRGrenade* Grenade = World->SpawnActor<ASRGrenade>(ASRGrenade::StaticClass(), SpawnLocation, AimDirection.Rotation(), SpawnParams);
	if (!Grenade)
	{
		return;
	}

	--GrenadeCount;
	const float Fuse = FMath::Max(0.35f, Settings.GrenadeFuse - CookedSeconds);
	Grenade->InitGrenade(Type, Fuse, GetController());
	Grenade->LaunchGrenade(AimDirection * Settings.GrenadeThrowSpeed + FVector(0.0f, 0.0f, 180.0f));
}

void ASRMarineCharacter::Server_SetCrouch_Implementation(bool bNewCrouch)
{
	if (bNewCrouch)
	{
		Crouch();
	}
	else
	{
		UnCrouch();
	}
}
