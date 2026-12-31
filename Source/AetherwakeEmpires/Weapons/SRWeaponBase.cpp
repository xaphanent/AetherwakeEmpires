#include "Weapons/SRWeaponBase.h"

#include "AI/SREnemyCharacter.h"
#include "Components/CapsuleComponent.h"
#include "Components/SceneComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/PlayerState.h"
#include "Kismet/GameplayStatics.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"
#include "Misc/CommandLine.h"
#include "Net/UnrealNetwork.h"
#include "Player/SRMarineCharacter.h"
#include "SRTunables.h"
#include "AetherwakeEmpires.h"
#include "TimerManager.h"
#include "UObject/ConstructorHelpers.h"
#include "Weapons/SRActiveReloadComponent.h"
#include "Weapons/SRImpactEffect.h"
#include "Weapons/SRProjectile.h"
#include "Weapons/SRTracer.h"
#include "Weapons/SRWeaponAnimComponent.h"
#include "Weapons/SRWeaponAudioComponent.h"
#include "Weapons/SRWeaponCatalog.h"
#include "Weapons/SRWeaponMountHelper.h"

ASRWeaponBase::ASRWeaponBase()
{
	PrimaryActorTick.bCanEverTick = false;
	bReplicates = true;
	SetReplicateMovement(true);

	WeaponRoot = CreateDefaultSubobject<USceneComponent>(TEXT("WeaponRoot"));
	SetRootComponent(WeaponRoot);

	WeaponMesh = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("WeaponMesh"));
	WeaponMesh->SetupAttachment(WeaponRoot);
	WeaponMesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	WeaponMesh->SetGenerateOverlapEvents(false);
	WeaponMesh->SetCastShadow(true);

	static ConstructorHelpers::FObjectFinder<UStaticMesh> CubeMesh(TEXT("/Engine/BasicShapes/Cube.Cube"));
	if (CubeMesh.Succeeded())
	{
		WeaponMesh->SetStaticMesh(CubeMesh.Object);
	}

	WeaponMesh->SetRelativeScale3D(FVector(0.55f, 0.1f, 0.12f));

	for (int32 SlotIdx = 0; SlotIdx < SRWeaponCatalog::NumModSlots; ++SlotIdx)
	{
		const FName ComponentName(*FString::Printf(TEXT("Attachment_%d"), SlotIdx));
		UStaticMeshComponent* Attachment = CreateDefaultSubobject<UStaticMeshComponent>(ComponentName);
		Attachment->SetupAttachment(WeaponRoot);
		Attachment->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		Attachment->SetGenerateOverlapEvents(false);
		Attachment->SetCastShadow(true);
		if (CubeMesh.Succeeded())
		{
			Attachment->SetStaticMesh(CubeMesh.Object);
		}
		Attachment->SetVisibility(false);
		AttachmentMeshes.Add(Attachment);
	}

	ActiveReload = CreateDefaultSubobject<USRActiveReloadComponent>(TEXT("ActiveReload"));
	WeaponAnim = CreateDefaultSubobject<USRWeaponAnimComponent>(TEXT("WeaponAnim"));
	WeaponAudio = CreateDefaultSubobject<USRWeaponAudioComponent>(TEXT("WeaponAudio"));

	const USRTunables& Settings = USRTunables::Get();
	Stats.Damage = Settings.RifleDamage;
	Stats.RoundsPerMinute = Settings.RifleRoundsPerMinute;
	Stats.MagazineSize = Settings.RifleMagazineSize;
	Stats.ReloadTime = Settings.RifleReloadTime;
	Stats.SpreadDegrees = Settings.RifleSpreadDegrees;
	Stats.Range = Settings.RifleRange;
	Stats.NoiseMeters = Settings.GunshotNoiseRadius / 100.0f;
	EquippedParts.SetNum(SRWeaponCatalog::NumModSlots);
}

void ASRWeaponBase::BeginPlay()
{
	Super::BeginPlay();

	// Focused test switch: simulate the proposed always-relevant change without
	// making it the normal weapon behavior.
	if (FParse::Param(FCommandLine::Get(), TEXT("SRWeaponAlwaysRelevantTest")))
	{
		bAlwaysRelevant = true;
	}

	InitializeStatsFromBase();

	if (HasAuthority())
	{
		CurrentAmmo = Stats.MagazineSize;
		bHoldActiveReloadOutcomeForTest = FParse::Param(FCommandLine::Get(), TEXT("SRActiveReloadLateRulingTest"));
	}
}

void ASRWeaponBase::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);
	DOREPLIFETIME(ASRWeaponBase, CurrentAmmo);
	DOREPLIFETIME(ASRWeaponBase, bReloading);
	DOREPLIFETIME(ASRWeaponBase, ReloadSeq);
	DOREPLIFETIME(ASRWeaponBase, ActiveReloadOutcome);
	DOREPLIFETIME(ASRWeaponBase, ActiveReloadDuration);
	DOREPLIFETIME(ASRWeaponBase, ActiveReloadRemaining);
	DOREPLIFETIME(ASRWeaponBase, ActiveReloadOutcomeSeq);
	DOREPLIFETIME(ASRWeaponBase, DamageMultiplier);
	DOREPLIFETIME(ASRWeaponBase, SkillDamageMultiplier);
	DOREPLIFETIME(ASRWeaponBase, ProjectileImpactCount);
	DOREPLIFETIME(ASRWeaponBase, CatalogWeaponId);
	DOREPLIFETIME(ASRWeaponBase, EquippedParts);
}

void ASRWeaponBase::InitializeStatsFromBase()
{
	const FSRWeaponDefinition* Definition = CatalogWeaponId.IsNone() ? nullptr : SRWeaponCatalog::FindWeapon(CatalogWeaponId);
	if (Definition)
	{
		BaseStats = SRWeaponCatalog::MakeBaseStats(*Definition);
		ApplyCatalogVisuals(Definition);
	}
	else
	{
		BaseStats = Stats;
		ApplyCatalogVisuals(nullptr);
	}
	EquippedParts.SetNum(SRWeaponCatalog::NumModSlots);
	RecalculateStats();
	RefreshAttachmentVisuals();
	RefreshVisualMaterials();
}

void ASRWeaponBase::SetBaseStats(const FSRWeaponStats& InBaseStats)
{
	BaseStats = InBaseStats;
	RecalculateStats();
}

void ASRWeaponBase::ConfigureFromCatalog(const FName& WeaponId)
{
	const FSRWeaponDefinition* Definition = SRWeaponCatalog::FindWeapon(WeaponId);
	if (!Definition)
	{
		UE_LOG(LogAetherwakeEmpires, Warning, TEXT("Unknown catalog weapon id %s"), *WeaponId.ToString());
		return;
	}
	CatalogWeaponId = WeaponId;
	BaseStats = SRWeaponCatalog::MakeBaseStats(*Definition);
	EquippedParts.SetNum(SRWeaponCatalog::NumModSlots);
	ApplyCatalogVisuals(Definition);
	RecalculateStats();
	RefreshAttachmentVisuals();
	RefreshVisualMaterials();
	if (HasAuthority())
	{
		CurrentAmmo = Stats.MagazineSize;
		ForceNetUpdate();
	}
}

void ASRWeaponBase::SetEquippedParts(const TArray<FSRPartInstance>& InSlots)
{
	EquippedParts = InSlots;
	EquippedParts.SetNum(SRWeaponCatalog::NumModSlots);
	RecalculateStats();
	RefreshAttachmentVisuals();
	RefreshVisualMaterials();
	if (HasAuthority())
	{
		ForceNetUpdate();
	}
}

bool ASRWeaponBase::EquipPart(const FSRPartInstance& Part, FSRPartInstance* OutReplaced)
{
	const FSRPartDefinition* PartDef = SRWeaponCatalog::FindPart(Part.PartId);
	if (!PartDef)
	{
		return false;
	}
	const int32 SlotIdx = SRWeaponCatalog::SlotIndex(PartDef->Slot);
	if (SlotIdx < 0 || SlotIdx >= SRWeaponCatalog::NumModSlots)
	{
		return false;
	}
	EquippedParts.SetNum(SRWeaponCatalog::NumModSlots);
	if (OutReplaced)
	{
		*OutReplaced = EquippedParts[SlotIdx];
	}
	FSRPartInstance NewPart = Part;
	NewPart.UpgradeLevel = FMath::Clamp(NewPart.UpgradeLevel, 0, SRWeaponCatalog::MaxUpgradeLevel);
	EquippedParts[SlotIdx] = NewPart;
	RecalculateStats();
	RefreshAttachmentVisuals();
	RefreshVisualMaterials();
	if (WeaponAudio && HasAuthority())
	{
		WeaponAudio->PlayEvent(ESRWeaponSoundEvent::PartEquip, Stats.WeaponFamily, Stats.WeaponClass);
	}
	if (HasAuthority())
	{
		ForceNetUpdate();
	}
	return true;
}

bool ASRWeaponBase::UnequipPart(ESRWeaponModSlot Slot, FSRPartInstance* OutRemoved)
{
	const int32 SlotIdx = SRWeaponCatalog::SlotIndex(Slot);
	EquippedParts.SetNum(SRWeaponCatalog::NumModSlots);
	if (SlotIdx < 0 || SlotIdx >= SRWeaponCatalog::NumModSlots || !EquippedParts[SlotIdx].IsValid())
	{
		return false;
	}
	if (OutRemoved)
	{
		*OutRemoved = EquippedParts[SlotIdx];
	}
	EquippedParts[SlotIdx] = FSRPartInstance();
	RecalculateStats();
	RefreshAttachmentVisuals();
	RefreshVisualMaterials();
	if (HasAuthority())
	{
		ForceNetUpdate();
	}
	return true;
}

const FSRPartInstance* ASRWeaponBase::GetEquippedPart(ESRWeaponModSlot Slot) const
{
	const int32 SlotIdx = SRWeaponCatalog::SlotIndex(Slot);
	if (SlotIdx < 0 || SlotIdx >= EquippedParts.Num() || !EquippedParts[SlotIdx].IsValid())
	{
		return nullptr;
	}
	return &EquippedParts[SlotIdx];
}

int32 ASRWeaponBase::GetEquippedPartCount() const
{
	int32 Count = 0;
	for (const FSRPartInstance& Part : EquippedParts)
	{
		if (Part.IsValid())
		{
			++Count;
		}
	}
	return Count;
}

int32 ASRWeaponBase::GetVisibleAttachmentCount() const
{
	int32 Count = 0;
	for (const UStaticMeshComponent* Attachment : AttachmentMeshes)
	{
		if (Attachment && Attachment->IsVisible())
		{
			++Count;
		}
	}
	return Count;
}

void ASRWeaponBase::RecalculateStats()
{
	Stats = SRWeaponCatalog::BuildStats(BaseStats, EquippedParts);
	CurrentAmmo = FMath::Clamp(CurrentAmmo, 0, FMath::Max(1, Stats.MagazineSize));
	if (WeaponAnim)
	{
		WeaponAnim->RefreshProfile();
	}
}

void ASRWeaponBase::OnRep_EquippedParts()
{
	RecalculateStats();
	RefreshAttachmentVisuals();
	RefreshVisualMaterials();
}

void ASRWeaponBase::OnRep_CatalogWeaponId()
{
	InitializeStatsFromBase();
}

void ASRWeaponBase::ApplyCatalogVisuals(const FSRWeaponDefinition* Definition)
{
	RealWeaponMesh = nullptr;
	bUsingRealWeaponMesh = false;
	MuzzleLiftCm = 0.0f;
	if (!Definition)
	{
		bUsingCatalogVisuals = false;
		BodyLengthCm = 55.0f;
		MuzzleOffsetCm = 27.5f;
		MountLocation = FVector(55.0f, 50.0f, 55.0f);
		CurrentGripLocalOffset = SRWeaponMountHelper::GripLocalOffset(ESRWeaponFamily::Rifle, BodyLengthCm);
		if (WeaponMesh)
		{
			WeaponMesh->SetRelativeLocation(FVector::ZeroVector);
			WeaponMesh->SetRelativeRotation(FRotator::ZeroRotator);
			WeaponMesh->SetRelativeScale3D(FVector(0.55f, 0.1f, 0.12f));
		}
		return;
	}
	bUsingCatalogVisuals = true;
	// Prefer the Meshy-generated weapon mesh. Scale the longest axis to the design length
	// and keep the mesh centered so the grip helper can place the trigger hand on it.
	UStaticMesh* ImportedMesh = LoadObject<UStaticMesh>(nullptr, *SRWeaponCatalog::GetWeaponMeshPath(Definition->WeaponId));
	if (ImportedMesh)
	{
		RealWeaponMesh = ImportedMesh;
		bUsingRealWeaponMesh = true;
		MuzzleLiftCm = Definition->MuzzleHeightCm;
	}
	BodyLengthCm = FMath::Max(16.0f, Definition->LengthCm);
	CurrentGripLocalOffset = SRWeaponMountHelper::GripLocalOffset(Definition->Family, BodyLengthCm, Definition->GripBehindCenterFraction);
	MuzzleOffsetCm = BodyLengthCm * 0.5f + 3.0f;
	if (WeaponMesh)
	{
		WeaponMesh->SetRelativeLocation(FVector::ZeroVector);
		WeaponMesh->SetRelativeRotation(FRotator::ZeroRotator);
		if (RealWeaponMesh)
		{
			WeaponMesh->SetStaticMesh(RealWeaponMesh);
			// Meshy weapon bodies arrive with the barrel along local -X. Turn the body so
			// its barrel points along the actor +X muzzle axis and matches the mod parts.
			WeaponMesh->SetRelativeRotation(FRotator(0.0f, 180.0f, 0.0f));
			const FBoxSphereBounds MeshBounds = RealWeaponMesh->GetBounds();
			const float MeshLength = FMath::Max(1.0f, MeshBounds.BoxExtent.X * 2.0f);
			const float UniformScale = BodyLengthCm / MeshLength;
			WeaponMesh->SetRelativeScale3D(FVector(UniformScale));
		}
		else
		{
			// Blockout fallback: the cube body is about 62 percent of the full length.
			BodyLengthCm = FMath::Max(16.0f, Definition->LengthCm * 0.62f);
			CurrentGripLocalOffset = SRWeaponMountHelper::GripLocalOffset(Definition->Family, BodyLengthCm, Definition->GripBehindCenterFraction);
			MuzzleOffsetCm = BodyLengthCm * 0.5f + 3.0f;
			WeaponMesh->SetRelativeScale3D(FVector(BodyLengthCm / 100.0f, 0.085f, 0.115f));
		}
	}
	if (WeaponAnim)
	{
		WeaponAnim->ResetMountCache();
	}
}

void ASRWeaponBase::RefreshVisualMaterials()
{
	UMaterialInterface* BaseMaterial = LoadObject<UMaterialInterface>(nullptr, TEXT("/Engine/BasicShapes/BasicShapeMaterial.BasicShapeMaterial"));
	if (!BaseMaterial)
	{
		return;
	}
	if (!bUsingRealWeaponMesh && !BodyMaterial)
	{
		BodyMaterial = UMaterialInstanceDynamic::Create(BaseMaterial, this);
	}
	if (BodyMaterial)
	{
		FLinearColor BodyColor(0.20f, 0.34f, 0.40f);
		if (const FSRWeaponDefinition* Definition = SRWeaponCatalog::FindWeapon(CatalogWeaponId))
		{
			BodyColor = Definition->BodyColor;
		}
		// Keep the fallback weapon albedo in a readable gunmetal range. A near-black tint
		// disappears under normal lighting, while a bright tint washes out against white
		// cover under hot key lights. Scale to mid gunmetal with a small lift floor.
		BodyColor = FLinearColor(
			FMath::Clamp(BodyColor.R * 0.45f + 0.03f, 0.09f, 0.20f),
			FMath::Clamp(BodyColor.G * 0.45f + 0.03f, 0.09f, 0.20f),
			FMath::Clamp(BodyColor.B * 0.45f + 0.03f, 0.09f, 0.22f),
			1.0f);
		if (BodyMaterial)
		{
			BodyMaterial->SetVectorParameterValue(TEXT("Color"), BodyColor);
		}
		if (WeaponMesh)
		{
			if (bUsingRealWeaponMesh)
			{
				// A weapon that spawned before its catalog id was set started as the blockout
				// body and carries the blockout tint as a component override. Clear the override
				// so the Meshy body shows its own textured material.
				if (WeaponMesh->GetNumMaterials() > 0)
				{
					WeaponMesh->SetMaterial(0, nullptr);
				}
			}
			else if (BodyMaterial)
			{
				WeaponMesh->SetMaterial(0, BodyMaterial);
			}
		}
	}
	AttachmentMaterials.SetNum(AttachmentMeshes.Num());
	for (int32 i = 0; i < AttachmentMeshes.Num(); ++i)
	{
		if (!AttachmentMaterials[i])
		{
			AttachmentMaterials[i] = UMaterialInstanceDynamic::Create(BaseMaterial, this);
		}
		if (AttachmentMaterials[i] && AttachmentMeshes[i])
		{
			AttachmentMeshes[i]->SetMaterial(0, AttachmentMaterials[i]);
		}
	}
}

void ASRWeaponBase::RefreshAttachmentVisuals()
{
	if (AttachmentMeshes.Num() < SRWeaponCatalog::NumModSlots)
	{
		return;
	}
	if (AttachmentMaterials.Num() < SRWeaponCatalog::NumModSlots)
	{
		RefreshVisualMaterials();
	}
	EquippedParts.SetNum(SRWeaponCatalog::NumModSlots);

	// The cube fallback body is the full visual length. A real Meshy mesh includes its own
	// stock and barrel, so mod parts anchor around the same 62 percent core region.
	const float AttachmentLengthCm = bUsingRealWeaponMesh ? BodyLengthCm * 0.62f : BodyLengthCm;
	const float Half = AttachmentLengthCm * 0.5f;
	const float RealTipCm = bUsingRealWeaponMesh ? BodyLengthCm * 0.5f : Half;
	float BarrelLength = 0.0f;
	float MuzzleLength = 0.0f;

	for (int32 SlotIdx = 0; SlotIdx < SRWeaponCatalog::NumModSlots; ++SlotIdx)
	{
		const FSRPartInstance& Part = EquippedParts[SlotIdx];
		const FSRPartDefinition* PartDef = Part.IsValid() ? SRWeaponCatalog::FindPart(Part.PartId) : nullptr;
		UStaticMeshComponent* Mesh = AttachmentMeshes[SlotIdx];
		if (!Mesh)
		{
			continue;
		}
		if (!PartDef || SRWeaponCatalog::SlotIndex(PartDef->Slot) != SlotIdx)
		{
			Mesh->SetVisibility(false);
			continue;
		}
		if (SlotIdx == SRWeaponCatalog::SlotIndex(ESRWeaponModSlot::Barrel))
		{
			if (Part.PartId == TEXT("barrel_short_tactical")) BarrelLength = AttachmentLengthCm * 0.24f;
			else if (Part.PartId == TEXT("barrel_heavy_siege")) BarrelLength = AttachmentLengthCm * 0.46f;
			else BarrelLength = AttachmentLengthCm * 0.38f;
		}
		else if (SlotIdx == SRWeaponCatalog::SlotIndex(ESRWeaponModSlot::Muzzle))
		{
			if (Part.PartId == TEXT("muzzle_suppressor")) MuzzleLength = 18.0f;
			else if (Part.PartId == TEXT("muzzle_breacher")) MuzzleLength = 13.0f;
			else MuzzleLength = 8.0f;
		}
	}

	MuzzleOffsetCm = FMath::Max(RealTipCm, Half + BarrelLength + MuzzleLength) + 3.0f;

	auto PlaceAttachment = [&](int32 SlotIdx, const FSRPartInstance& Part, const FSRPartDefinition& PartDef,
		const FVector& LocationCm, const FVector& SizeCm)
	{
		UStaticMeshComponent* Mesh = AttachmentMeshes[SlotIdx];
		if (!Mesh)
		{
			return;
		}
		Mesh->SetVisibility(true);
		Mesh->SetRelativeLocation(LocationCm);
		Mesh->SetRelativeRotation(FRotator::ZeroRotator);
		Mesh->SetRelativeScale3D(SizeCm / 100.0f);
		if (AttachmentMaterials.IsValidIndex(SlotIdx) && AttachmentMaterials[SlotIdx])
		{
			AttachmentMaterials[SlotIdx]->SetVectorParameterValue(TEXT("Color"),
				FLinearColor(PartDef.AccentColor.R * 0.08f, PartDef.AccentColor.G * 0.08f, PartDef.AccentColor.B * 0.08f, 1.0f));
		}
	};

	for (int32 SlotIdx = 0; SlotIdx < SRWeaponCatalog::NumModSlots; ++SlotIdx)
	{
		const FSRPartInstance& Part = EquippedParts[SlotIdx];
		const FSRPartDefinition* PartDef = Part.IsValid() ? SRWeaponCatalog::FindPart(Part.PartId) : nullptr;
		if (!PartDef || SRWeaponCatalog::SlotIndex(PartDef->Slot) != SlotIdx)
		{
			continue;
		}
		switch (static_cast<ESRWeaponModSlot>(SlotIdx))
		{
		case ESRWeaponModSlot::Barrel:
			PlaceAttachment(SlotIdx, Part, *PartDef, FVector(Half + BarrelLength * 0.5f, 0.0f, MuzzleLiftCm),
				FVector(BarrelLength, 4.4f, 4.4f));
			break;
		case ESRWeaponModSlot::Optic:
			PlaceAttachment(SlotIdx, Part, *PartDef, FVector(AttachmentLengthCm * 0.06f, 0.0f, 8.2f),
				FVector(AttachmentLengthCm * 0.16f, 4.6f, 4.6f));
			break;
		case ESRWeaponModSlot::Magazine:
			PlaceAttachment(SlotIdx, Part, *PartDef, FVector(-AttachmentLengthCm * 0.02f, 0.0f, -10.0f),
				FVector(AttachmentLengthCm * 0.11f, 4.4f, 12.0f));
			break;
		case ESRWeaponModSlot::StockGrip:
			PlaceAttachment(SlotIdx, Part, *PartDef, FVector(-Half - AttachmentLengthCm * 0.12f, 0.0f, -0.5f),
				FVector(AttachmentLengthCm * 0.24f, 5.2f, 7.4f));
			break;
		case ESRWeaponModSlot::Muzzle:
			PlaceAttachment(SlotIdx, Part, *PartDef, FVector(Half + BarrelLength + MuzzleLength * 0.5f + 1.0f, 0.0f, MuzzleLiftCm),
				FVector(MuzzleLength, 5.2f, 5.2f));
			break;
		case ESRWeaponModSlot::ReceiverCore:
			PlaceAttachment(SlotIdx, Part, *PartDef, FVector(-AttachmentLengthCm * 0.04f, 0.0f, 0.6f),
				FVector(AttachmentLengthCm * 0.22f, 9.4f, 9.0f));
			break;
		default:
			break;
		}
	}
}

FSRHandlingPenalty ASRWeaponBase::GetHandlingPenalty() const
{
	// The legacy blockout weapon classes keep their old tuning for existing tests.
	// The twelve catalog weapons use the cross-class armor rules from the design.
	if (!IsCatalogWeapon())
	{
		return FSRHandlingPenalty();
	}
	const ESRArmorTier HolderArmor = OwningMarine ? OwningMarine->GetArmorTier() : Stats.WeaponClass;
	return SRWeaponCatalog::GetHandlingPenalty(HolderArmor, Stats.WeaponClass);
}

float ASRWeaponBase::GetRecoilMultiplier() const
{
	return FMath::Max(0.1f, Stats.RecoilScale) * GetHandlingPenalty().RecoilMultiplier;
}

float ASRWeaponBase::GetAdsSpeedScale() const
{
	return FMath::Clamp(FMath::Max(0.15f, Stats.AdsSpeedScale) / FMath::Max(0.1f, GetHandlingPenalty().AdsTimeMultiplier), 0.15f, 3.0f);
}

float ASRWeaponBase::GetAimMoveSpeedScale() const
{
	return GetHandlingPenalty().AimMoveSpeedScale;
}

void ASRWeaponBase::SetSkillDamageMultiplier(float Multiplier)
{
	SkillDamageMultiplier = FMath::Clamp(Multiplier, 0.1f, 5.0f);
}

void ASRWeaponBase::SetEquippedBy(ASRMarineCharacter* NewOwnerCharacter)
{
	OwningMarine = NewOwnerCharacter;
	OwningEnemy = nullptr;
	if (!NewOwnerCharacter)
	{
		return;
	}
	SetSkillDamageMultiplier(NewOwnerCharacter->GetSkillDamageMultiplier());

	SetOwner(NewOwnerCharacter);
	USkeletalMeshComponent* HolderMesh = NewOwnerCharacter->GetMesh();
	if (!HolderMesh || !HolderMesh->GetSkeletalMeshAsset())
	{
		HolderMesh = nullptr;
	}
	SRWeaponMountHelper::AttachWeaponRoot(this, NewOwnerCharacter, HolderMesh);
	if (WeaponAnim)
	{
		WeaponAnim->RefreshProfile();
		WeaponAnim->ResetMountCache();
	}
	if (WeaponAudio)
	{
		WeaponAudio->PlayEvent(ESRWeaponSoundEvent::WeaponSwitch, Stats.WeaponFamily, Stats.WeaponClass);
	}
}

void ASRWeaponBase::SetEquippedByEnemy(ASREnemyCharacter* NewOwnerEnemy)
{
	OwningMarine = nullptr;
	OwningEnemy = NewOwnerEnemy;
	if (!NewOwnerEnemy)
	{
		return;
	}

	SetOwner(NewOwnerEnemy);
	SRWeaponMountHelper::AttachWeaponRoot(this, NewOwnerEnemy, NewOwnerEnemy->GetEnemySkeletalMesh());
	if (WeaponAnim)
	{
		WeaponAnim->RefreshProfile();
		WeaponAnim->ResetMountCache();
	}
}

AActor* ASRWeaponBase::GetHolderActor() const
{
	if (OwningMarine)
	{
		return OwningMarine;
	}
	return OwningEnemy.Get();
}

USkeletalMeshComponent* ASRWeaponBase::GetHolderMesh() const
{
	if (OwningMarine)
	{
		return OwningMarine->GetMesh();
	}
	return OwningEnemy ? OwningEnemy->GetEnemySkeletalMesh() : nullptr;
}

FVector ASRWeaponBase::GetCurrentGripLocalOffset() const
{
	// The big Boss and Miniboss rigs hold the weapon at the trigger, near the rear of the
	// weapon, so the rear of the weapon stays in front of the torso instead of passing
	// through it. Every other holder keeps the family grip offset.
	if (OwningEnemy)
	{
		const FSRWeaponHoldOverride Hold = SRWeaponMountHelper::GetEnemyHoldOverride(OwningEnemy->GetEnemyArchetype());
		if (Hold.bValid)
		{
			FVector Offset = CurrentGripLocalOffset;
			Offset.X = -FMath::Max(16.0f, BodyLengthCm) * Hold.GripBehindCenterFraction;
			return Offset;
		}
	}
	return CurrentGripLocalOffset;
}

FVector ASRWeaponBase::GetWeaponGripLocation() const
{
	return GetActorLocation() + GetActorQuat().RotateVector(GetCurrentGripLocalOffset());
}

FVector ASRWeaponBase::GetMuzzleLocation() const
{
	// The legacy blockout cube is 55 cm long. Catalog bodies and fitted barrel or muzzle
	// parts move this offset forward to the visible barrel tip, and the barrel sits above
	// the mesh centre on the Meshy bodies.
	return GetActorLocation() + GetActorQuat().RotateVector(FVector(MuzzleOffsetCm, 0.0f, MuzzleLiftCm));
}

int32 ASRWeaponBase::GetMagazineSize() const
{
	return Stats.MagazineSize;
}

ESRActiveReloadPhase ASRWeaponBase::GetActiveReloadPhase() const
{
	return ActiveReload ? ActiveReload->GetPhase() : ESRActiveReloadPhase::Idle;
}

float ASRWeaponBase::GetReloadProgress() const
{
	return ActiveReload ? ActiveReload->GetProgress() : 0.0f;
}

float ASRWeaponBase::GetSpreadDegrees() const
{
	const USRTunables& Settings = USRTunables::Get();
	const bool bAiming = OwningMarine && OwningMarine->IsAiming();
	const float AimSpread = IsCatalogWeapon() ? Stats.SpreadDegrees * 0.35f : Settings.RifleAimSpreadDegrees;
	const float BaseSpread = bAiming ? AimSpread : Stats.SpreadDegrees;
	const float Penalty = GetHandlingPenalty().SpreadMultiplier;
	return BaseSpread * Penalty + GetSpreadBloom();
}

float ASRWeaponBase::GetSpreadBloom() const
{
	const UWorld* World = GetWorld();
	if (!World)
	{
		return SpreadBloom;
	}

	const float Age = FMath::Max(0.0f, World->GetTimeSeconds() - LastShotTime);
	return FMath::Max(0.0f, SpreadBloom - Age * USRTunables::Get().SpreadBloomRecovery);
}

void ASRWeaponBase::StartFire(const FRotator* FirstShotAim, bool bFreezeAimForBurst)
{
	if (!HasAuthority() || bReloading)
	{
		return;
	}
	// High cover blocks fire straight over the top; leaning out around the edge clears this.
	if (OwningMarine && OwningMarine->IsTallCoverFiringBlocked())
	{
		StopFire();
		return;
	}

	// A second press while the fire loop runs must not add a shot inside the rate limit.
	if (GetWorldTimerManager().IsTimerActive(FireTimer))
	{
		return;
	}

	// The first round uses the press aim passed by the server firing RPC. A remote
	// client burst keeps that same press aim for every round, so later shots cannot
	// pick up a stale or recoil-changed controller rotation.
	bBurstAimFrozen = bFreezeAimForBurst && FirstShotAim != nullptr;
	FrozenBurstAim = bBurstAimFrozen ? *FirstShotAim : FRotator::ZeroRotator;
	FireShotInternal(bBurstAimFrozen ? &FrozenBurstAim : FirstShotAim);

	// Semi-automatic weapons fire once per trigger press. Automatic weapons keep the loop.
	if (Stats.bAutomatic)
	{
		const float Interval = 60.0f / FMath::Max(Stats.RoundsPerMinute, 1.0f);
		GetWorldTimerManager().SetTimer(FireTimer, this, &ASRWeaponBase::FireShot, Interval, true, Interval);
	}
}

void ASRWeaponBase::StopFire()
{
	bBurstAimFrozen = false;
	FrozenBurstAim = FRotator::ZeroRotator;
	GetWorldTimerManager().ClearTimer(FireTimer);
}

bool ASRWeaponBase::IsFiring() const
{
	return GetWorld() && GetWorldTimerManager().IsTimerActive(FireTimer);
}

void ASRWeaponBase::FireShot()
{
	FireShotInternal(bBurstAimFrozen ? &FrozenBurstAim : nullptr);
}

void ASRWeaponBase::FireShotInternal(const FRotator* AimOverride)
{
	if (!HasAuthority() || bReloading)
	{
		return;
	}
	if (OwningMarine && OwningMarine->IsTallCoverFiringBlocked())
	{
		StopFire();
		return;
	}

	if (CurrentAmmo <= 0)
	{
		if (WeaponAudio)
		{
			WeaponAudio->PlayEvent(ESRWeaponSoundEvent::DryFire, Stats.WeaponFamily, Stats.WeaponClass);
		}
		StopFire();
		StartReloadAuthority(Stats.ReloadTime);
		return;
	}

	ASRMarineCharacter* Marine = GetOwningMarine();
	UWorld* World = GetWorld();
	if (!Marine || !World)
	{
		return;
	}

	const USRTunables& Settings = USRTunables::Get();
	const float Spread = GetSpreadDegrees();

	// Both machines aim from the pawn's own eye at its current pose, never from the cached
	// camera point of view: that POV is updated once per frame by the camera manager, so after
	// a teleport it still holds the old place and shots would leave from where the pawn was.
	// The server's copy of a remote controller rotation can read back wrapped (355.13 for
	// -4.87). Normalise it here before the shot. The first round and a frozen burst use the
	// press aim passed into StartFire so a stale controller rotation cannot steer them.
	FRotator AimRotation = AimOverride ? *AimOverride : Marine->GetControlRotation();
	AimRotation.Pitch = FRotator::NormalizeAxis(AimRotation.Pitch);
	AimRotation.Yaw = FRotator::NormalizeAxis(AimRotation.Yaw);
	AimRotation.Roll = 0.0f;
	const FVector AimOrigin = Marine->GetPawnViewLocation();
	const FVector AimDirection = ComputeShotDirection(AimRotation, Spread);
	float BonusMultiplier = 1.0f;
	if (Stats.ConsecutiveBonusChance > 0.0f && ConsecutiveHitCount > 0
		&& FMath::FRand() < Stats.ConsecutiveBonusChance)
	{
		BonusMultiplier = FMath::Max(1.0f, Stats.ConsecutiveBonusMultiplier);
	}

	if (Stats.bHitscan)
	{
		const int32 PelletCount = FMath::Max(1, Stats.Pellets);
		bool bAnyHit = false;
		for (int32 PelletIdx = 0; PelletIdx < PelletCount; ++PelletIdx)
		{
			// Pellet zero keeps the exact single-shot cone direction. Extra shotgun pellets
			// draw their own direction from the same cone.
			const FVector PelletDirection = PelletIdx == 0
				? AimDirection
				: ComputeShotDirection(AimRotation, Spread);
			const FVector Start = AimOrigin;
			const FVector End = Start + PelletDirection * Stats.Range;

			FCollisionQueryParams Params(SCENE_QUERY_STAT(SRWeaponTrace), true, Marine);
			Params.AddIgnoredActor(this);

			FHitResult Hit;
			const bool bHit = World->LineTraceSingleByChannel(Hit, Start, End, ECC_Visibility, Params);
			const FVector Impact = bHit ? Hit.ImpactPoint : End;
			const FVector ImpactNormal = bHit ? Hit.ImpactNormal : FVector::UpVector;
			if (bHit)
			{
				bAnyHit = true;
				LastHitTime = World->GetTimeSeconds();
				if (AActor* HitActor = Hit.GetActor())
				{
					UGameplayStatics::ApplyPointDamage(
						HitActor,
						Stats.Damage * DamageMultiplier * SkillDamageMultiplier * BonusMultiplier,
						PelletDirection,
						Hit,
						Marine->GetController(),
						this,
						UDamageType::StaticClass());
				}
			}

			MulticastFireFX(Impact, ImpactNormal, bHit);
			OnShotResolved.Broadcast(World->GetTimeSeconds(), AimRotation.Pitch, Spread, bHit, Hit);
		}
		if (bAnyHit)
		{
			++ConsecutiveHitCount;
		}
		else
		{
			ConsecutiveHitCount = 0;
		}
	}
	else
	{
		SpawnProjectile(AimDirection);
	}

	// The kick stays after the shot is resolved; a data run reads its values on the next tick.
	MulticastFireKick();
	// Noise uses the current modded noise stat. A suppressor can drop it below 20 m.
	ASREnemyCharacter::ReportNoise(World, AimOrigin, GetNoiseRadiusCm(), this);

	DamageMultiplier = 1.0f;

	CurrentAmmo = FMath::Max(0, CurrentAmmo - 1);
	SpreadBloom = FMath::Min(GetSpreadBloom() + Settings.SpreadBloomPerShot, Settings.SpreadBloomMax);
	LastShotTime = World->GetTimeSeconds();

	if (CurrentAmmo <= 0)
	{
		StopFire();
		StartReloadAuthority(Stats.ReloadTime);
	}
}

FVector ASRWeaponBase::ComputeShotDirection(const FRotator& AimRotation, float SpreadDegrees) const
{
	return FMath::VRandCone(AimRotation.Vector(), FMath::DegreesToRadians(SpreadDegrees));
}

void ASRWeaponBase::SpawnProjectile(const FVector& Direction)
{
	UWorld* World = GetWorld();
	ASRMarineCharacter* Marine = GetOwningMarine();
	if (!World || !Marine)
	{
		return;
	}

	const float Speed = FMath::Max(100.0f, GetProjectileSpeed());

	FActorSpawnParameters SpawnParams;
	SpawnParams.Owner = Marine;
	SpawnParams.Instigator = Marine;
	SpawnParams.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;

	// The eye ray picks the aim point, and the bolt starts on that same eye line, not at the
	// weapon muzzle, so nearby cover cannot block a shot the eye can see. The visible tracer
	// still starts at the muzzle. The eye trace ignores the shooter, this weapon and impact
	// sparks, as the bolt does.
	const FVector AimOrigin = Marine->GetPawnViewLocation();
	const FVector EyeEnd = AimOrigin + Direction * Stats.Range;
	FCollisionQueryParams Params(SCENE_QUERY_STAT(SRWeaponAimTrace), true, Marine);
	Params.AddIgnoredActor(this);
	for (TActorIterator<ASRImpactEffect> It(World); It; ++It)
	{
		Params.AddIgnoredActor(*It);
	}
	for (TActorIterator<ASRProjectile> It(World); It; ++It)
	{
		Params.AddIgnoredActor(*It);
	}
	FHitResult AimHit;
	const FVector AimPoint = World->LineTraceSingleByChannel(AimHit, AimOrigin, EyeEnd, ECC_Visibility, Params)
		? AimHit.ImpactPoint : EyeEnd;
	const FVector SpawnPoint = AimOrigin;
	FVector ShotDirection = (AimPoint - SpawnPoint).GetSafeNormal();
	if (ShotDirection.IsNearlyZero())
	{
		ShotDirection = Direction;
	}

	ASRProjectile* Projectile = World->SpawnActor<ASRProjectile>(GetProjectileClass(), SpawnPoint, ShotDirection.Rotation(), SpawnParams);
	if (!Projectile)
	{
		UE_LOG(LogAetherwakeEmpires, Error, TEXT("%s fired a round but no bolt spawned at %s, ammo %d."),
			*GetName(), *SpawnPoint.ToCompactString(), CurrentAmmo);
		return;
	}

	Projectile->InitProjectile(ShotDirection, Speed, Stats.Damage * DamageMultiplier * SkillDamageMultiplier, Stats.Range, this, Marine->GetController(), Marine);
	OnProjectileSpawned.Broadcast(Projectile);
}

TSubclassOf<ASRProjectile> ASRWeaponBase::GetProjectileClass() const
{
	return ASRProjectile::StaticClass();
}

float ASRWeaponBase::GetProjectileSpeed() const
{
	return USRTunables::Get().ProjectileSpeed;
}

void ASRWeaponBase::RequestReload()
{
	if (!ActiveReload || bReloading || CurrentAmmo >= Stats.MagazineSize)
	{
		return;
	}

	ActiveReload->BeginReload(Stats.ReloadTime);
}

ESRActiveReloadResult ASRWeaponBase::SubmitActiveReloadInput()
{
	if (!ActiveReload)
	{
		return ESRActiveReloadResult::None;
	}
	return ActiveReload->SubmitReloadInput();
}

float ASRWeaponBase::GetReloadElapsed() const
{
	return ActiveReload ? ActiveReload->GetReloadElapsed() : 0.0f;
}

float ASRWeaponBase::GetActiveReloadLatencyTolerance() const
{
	float Tolerance = 0.03f;
	if (const ASRMarineCharacter* Marine = GetOwningMarine())
	{
		if (const APlayerState* PlayerState = Marine->GetPlayerState())
		{
			const float PingSeconds = FMath::Max(0.0f, PlayerState->GetPingInMilliseconds() * 0.001f);
			// Reload start and reload press share the client-to-server link. Half the
			// round trip covers normal jitter, capped so a late press cannot stretch
			// the perfect window without limit.
			Tolerance += FMath::Min(PingSeconds * 0.5f, 0.12f);
		}
	}
	return Tolerance;
}

void ASRWeaponBase::ApplyActiveReloadElapsed(float ReportedElapsed)
{
	if (!HasAuthority())
	{
		return;
	}
	const float BaseReload = FMath::Max(0.15f, Stats.ReloadTime);
	if (!bReloading)
	{
		if (!bActiveReloadResolved)
		{
			const UWorld* World = GetWorld();
			const float ServerElapsed = World ? FMath::Max(0.0f, World->GetTimeSeconds() - ReloadStartTime) : BaseReload;
			UE_LOG(LogAetherwakeEmpires, Warning,
				TEXT("Active reload press arrived after the base reload ended: server %.3f s, reported %.3f s, base %.3f s"),
				ServerElapsed, FMath::Max(0.0f, ReportedElapsed), BaseReload);
		}
		return;
	}
	if (bActiveReloadResolved)
	{
		return;
	}

	const USRTunables& Settings = USRTunables::Get();
	const float OpenTime = BaseReload * FMath::Clamp(Settings.ActiveReloadWindowOpen, 0.05f, 0.95f);
	const float WindowWidth = FMath::Max(0.03f, Settings.ActiveReloadWindowWidth);
	const float Tolerance = GetActiveReloadLatencyTolerance();

	// Rule only from the server reload clock. The client-reported elapsed time is
	// diagnostic data and never moves the ruling time, so a misleading or forged report
	// cannot flip Miss to Perfect at any point in the window.
	const UWorld* World = GetWorld();
	const float ServerNow = World ? World->GetTimeSeconds() : ReloadStartTime;
	const float ServerElapsed = FMath::Max(0.0f, ServerNow - ReloadStartTime);
	const float Reported = FMath::Max(0.0f, ReportedElapsed);
	const bool bPerfectTiming = ServerElapsed >= OpenTime - Tolerance
		&& ServerElapsed <= OpenTime + WindowWidth + Tolerance;

	const float NewTotal = bPerfectTiming
		? BaseReload * Settings.ActiveReloadPerfectReloadScale
		: BaseReload + Settings.ActiveReloadMissPenalty;
	DamageMultiplier = bPerfectTiming ? Settings.ActiveReloadPerfectDamageBonus : 1.0f;
	bActiveReloadResolved = true;

	// The server timer started when the reload request arrived. Keep the time already
	// spent on this reload, so latency cannot add a full reload after the press. If the
	// press RPC arrives after the shorter perfect duration, finish at once instead of
	// stretching the perfect reload past its own total.
	const float Remaining = FMath::Max(0.0f, NewTotal - ServerElapsed);
	ActiveReloadOutcome = bPerfectTiming ? ESRActiveReloadResult::Perfect : ESRActiveReloadResult::Miss;
	ActiveReloadDuration = NewTotal;
	ActiveReloadRemaining = Remaining;
	if (bHoldActiveReloadOutcomeForTest)
	{
		bHeldActiveReloadOutcomePending = true;
	}
	else
	{
		++ActiveReloadOutcomeSeq;
	}
	if (Remaining <= KINDA_SMALL_NUMBER)
	{
		FinishReload();
	}
	else
	{
		GetWorldTimerManager().SetTimer(ReloadTimer, this, &ASRWeaponBase::FinishReload, Remaining, false);
	}
	ForceNetUpdate();

	UE_LOG(LogAetherwakeEmpires, Log,
		TEXT("Active reload %s: server %.3f s, reported %.3f s (ignored), tolerance %.3f s, remaining %.3f s"),
		bPerfectTiming ? TEXT("PERFECT") : TEXT("missed"), ServerElapsed, Reported,
		Tolerance, Remaining);
}

void ASRWeaponBase::StartReloadAuthority(float Duration)
{
	if (!HasAuthority())
	{
		return;
	}

	GetWorldTimerManager().ClearTimer(FireTimer);
	++ReloadSeq;
	bReloading = true;
	bActiveReloadResolved = false;
	ReloadStartTime = GetWorld() ? GetWorld()->GetTimeSeconds() : 0.0f;
	ActiveReloadOutcome = ESRActiveReloadResult::None;
	bHeldActiveReloadOutcomePending = false;
	ActiveReloadDuration = FMath::Max(0.15f, Duration);
	ActiveReloadRemaining = ActiveReloadDuration;
	GetWorldTimerManager().SetTimer(ReloadTimer, this, &ASRWeaponBase::FinishReload, FMath::Max(0.15f, Duration), false);
	if (WeaponAudio)
	{
		WeaponAudio->PlayEvent(ESRWeaponSoundEvent::ReloadStart, Stats.WeaponFamily, Stats.WeaponClass);
	}
	MulticastReloadStarted();
	ForceNetUpdate();
}

void ASRWeaponBase::MulticastReloadStarted_Implementation()
{
	if (!HasAuthority() && WeaponAudio)
	{
		WeaponAudio->PlayEvent(ESRWeaponSoundEvent::ReloadStart, Stats.WeaponFamily, Stats.WeaponClass);
	}
}

void ASRWeaponBase::FinishReload()
{
	if (!HasAuthority())
	{
		return;
	}
	if (UWorld* World = GetWorld())
	{
		World->GetTimerManager().ClearTimer(ReloadTimer);
	}
	CurrentAmmo = Stats.MagazineSize;
	bReloading = false;
	ActiveReloadRemaining = 0.0f;
	if (ActiveReload)
	{
		ActiveReload->CancelReload();
	}
	if (WeaponAudio)
	{
		WeaponAudio->PlayEvent(ESRWeaponSoundEvent::ReloadEnd, Stats.WeaponFamily, Stats.WeaponClass);
	}
	// bReloading is an unreliable property update. Send the end as a reliable event too,
	// so packet loss cannot leave the client reload bar active after the server ends.
	MulticastReloadEnded(ReloadSeq);
	ForceNetUpdate();
}

void ASRWeaponBase::MulticastReloadEnded_Implementation(int32 EndedReloadSeq)
{
	if (HasAuthority())
	{
		return;
	}
	if (EndedReloadSeq < ReloadSeq)
	{
		return;
	}
	ReloadSeq = EndedReloadSeq;
	bReloading = false;
	ActiveReloadRemaining = 0.0f;
	if (ActiveReload)
	{
		ActiveReload->CancelReload();
	}
	if (WeaponAudio)
	{
		WeaponAudio->PlayEvent(ESRWeaponSoundEvent::ReloadEnd, Stats.WeaponFamily, Stats.WeaponClass);
	}
	++ReloadEndReceiptCount;
	UE_LOG(LogAetherwakeEmpires, Log, TEXT("Reliable reload end %d applied on %s."), EndedReloadSeq, *GetName());
}

bool ASRWeaponBase::PublishHeldActiveReloadOutcome()
{
	if (!HasAuthority() || !bHeldActiveReloadOutcomePending || bReloading)
	{
		return false;
	}
	bHeldActiveReloadOutcomePending = false;
	++ActiveReloadOutcomeSeq;
	ForceNetUpdate();
	UE_LOG(LogAetherwakeEmpires, Warning,
		TEXT("Held active reload ruling seq %d published after the server reload end on %s."),
		ActiveReloadOutcomeSeq, *GetName());
	return true;
}

void ASRWeaponBase::OnRep_Reloading()
{
	if (!ActiveReload)
	{
		return;
	}

	if (bReloading)
	{
		// A perfect outcome can arrive in the same update as bReloading. Do not restart
		// the base bar when the finished phase belongs to the current perfect reload.
		const bool bCurrentPerfectOutcome = ActiveReloadOutcome == ESRActiveReloadResult::Perfect
			&& ActiveReloadRemaining > 0.0f;
		if (ActiveReload->GetPhase() == ESRActiveReloadPhase::Idle
			|| (ActiveReload->GetPhase() == ESRActiveReloadPhase::Finished && !bCurrentPerfectOutcome))
		{
			ActiveReload->BeginReload(Stats.ReloadTime);
		}
	}
	else
	{
		ActiveReload->CancelReload();
	}
}

void ASRWeaponBase::OnRep_ActiveReloadOutcome()
{
	if (HasAuthority() || !ActiveReload || ActiveReloadOutcomeSeq <= LastAppliedActiveReloadOutcomeSeq)
	{
		return;
	}
	LastAppliedActiveReloadOutcomeSeq = ActiveReloadOutcomeSeq;
	if (ActiveReloadOutcome == ESRActiveReloadResult::None)
	{
		return;
	}
	const bool bReloadActive = bReloading || ActiveReloadRemaining > 0.0f;
	if (!bReloadActive)
	{
		// The reload end can arrive before the outcome. Once the server reload has ended,
		// do not reopen the local bar or show a stale PERFECT phase.
		ActiveReload->CancelReload();
		UE_LOG(LogAetherwakeEmpires, Warning,
			TEXT("Late active reload outcome seq %d applied after the server reload end on %s."),
			ActiveReloadOutcomeSeq, *GetName());
		return;
	}
	ActiveReload->ApplyServerOutcome(ActiveReloadOutcome == ESRActiveReloadResult::Perfect,
		ActiveReloadDuration > 0.0f ? ActiveReloadDuration : Stats.ReloadTime, ActiveReloadRemaining);
}

void ASRWeaponBase::MulticastFireFX_Implementation(FVector_NetQuantize End, FVector_NetQuantizeNormal HitNormal, bool bHit)
{
	UWorld* World = GetWorld();
	if (!World)
	{
		return;
	}

	const FVector Impact = End;

	// Every player sees the tracer and the impact, not only the shooter.
	if (World->GetNetMode() != NM_DedicatedServer)
	{
		FActorSpawnParameters SpawnParams;
		SpawnParams.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;

		if (ASRTracer* Tracer = World->SpawnActor<ASRTracer>(ASRTracer::StaticClass(), FTransform::Identity, SpawnParams))
		{
			Tracer->InitTracer(GetMuzzleLocation(), Impact);
		}

		if (bHit)
		{
			if (ASRImpactEffect* ImpactEffect = World->SpawnActor<ASRImpactEffect>(ASRImpactEffect::StaticClass(), FTransform::Identity, SpawnParams))
			{
				ImpactEffect->InitImpact(Impact, HitNormal);
			}
		}
	}

	LastHitTime = bHit ? World->GetTimeSeconds() : LastHitTime;
}

void ASRWeaponBase::RecordProjectileImpactOnServer()
{
	UWorld* World = GetWorld();
	if (!World || !HasAuthority())
	{
		return;
	}
	++ProjectileImpactCount;
	static const bool bLogImpactNet = FParse::Param(FCommandLine::Get(), TEXT("SRNetProjectileTest"))
		|| FParse::Param(FCommandLine::Get(), TEXT("SRNetProjectileObserver"));
	if (bLogImpactNet)
	{
		UE_LOG(LogAetherwakeEmpires, Warning,
			TEXT("[SRImpactNet] server impact count incremented: weapon=%s count=%d t=%.3f"),
			*GetName(), ProjectileImpactCount, World->GetTimeSeconds());
	}
}

void ASRWeaponBase::ApplyProjectileImpactLocal(FVector_NetQuantize End, FVector_NetQuantizeNormal HitNormal)
{
	UWorld* World = GetWorld();
	if (!World)
	{
		return;
	}
	static const bool bLogImpactNet = FParse::Param(FCommandLine::Get(), TEXT("SRNetProjectileTest"))
		|| FParse::Param(FCommandLine::Get(), TEXT("SRNetProjectileObserver"));
	if (World->GetNetMode() != NM_DedicatedServer)
	{
		if (ASRImpactEffect* ImpactEffect = ASRImpactEffect::SpawnProjectileImpactVisuals(
			World, this, GetMuzzleLocation(), End, HitNormal))
		{
			// The effect is local to each machine and ends after 0.12 s. Latch the successful
			// spawn so a client tick scan still sees the impact after the actor is gone.
			++ProjectileImpactSpawnCount;
			if (bLogImpactNet)
			{
				UE_LOG(LogAetherwakeEmpires, Warning,
					TEXT("[SRImpactNet] impact effect spawned: weapon=%s effect=%s netMode=%d spawnCount=%d t=%.3f"),
					*GetName(), *ImpactEffect->GetName(), static_cast<int32>(World->GetNetMode()), ProjectileImpactSpawnCount, World->GetTimeSeconds());
			}
			// Focused test hook: end the actor at once so the next observer tick cannot scan it.
			static const bool bEndImpactBeforeScan = FParse::Param(FCommandLine::Get(), TEXT("SREndImpactBeforeScan"));
			if (bEndImpactBeforeScan)
			{
				ImpactEffect->Destroy();
			}
		}
		else if (bLogImpactNet)
		{
			UE_LOG(LogAetherwakeEmpires, Error,
				TEXT("[SRImpactNet] impact effect spawn failed: weapon=%s netMode=%d count=%d spawnCount=%d t=%.3f"),
				*GetName(), static_cast<int32>(World->GetNetMode()), ProjectileImpactCount, ProjectileImpactSpawnCount, World->GetTimeSeconds());
		}
	}

	LastHitTime = World->GetTimeSeconds();
	if (bLogImpactNet)
	{
		UE_LOG(LogAetherwakeEmpires, Warning,
			TEXT("[SRImpactNet] impact local done: weapon=%s netMode=%d count=%d spawnCount=%d lastHit=%.3f t=%.3f"),
			*GetName(), static_cast<int32>(World->GetNetMode()), ProjectileImpactCount, ProjectileImpactSpawnCount, LastHitTime, World->GetTimeSeconds());
	}
}

void ASRWeaponBase::MulticastProjectileImpact_Implementation(FVector_NetQuantize End, FVector_NetQuantizeNormal HitNormal)
{
	UWorld* World = GetWorld();
	if (!World)
	{
		return;
	}
	static const bool bLogImpactNet = FParse::Param(FCommandLine::Get(), TEXT("SRNetProjectileTest"))
		|| FParse::Param(FCommandLine::Get(), TEXT("SRNetProjectileObserver"));
	if (bLogImpactNet)
	{
		UE_LOG(LogAetherwakeEmpires, Warning,
			TEXT("[SRImpactNet] multicast execute: weapon=%s (%s) owner=%s netMode=%d auth=%d localRole=%d remoteRole=%d countBefore=%d spawnBefore=%d end=%s t=%.3f"),
			*GetName(), *GetPathName(), GetOwner() ? *GetOwner()->GetName() : TEXT("none"),
			static_cast<int32>(World->GetNetMode()), HasAuthority() ? 1 : 0,
			static_cast<int32>(GetLocalRole()), static_cast<int32>(GetRemoteRole()),
			ProjectileImpactCount, ProjectileImpactSpawnCount, *End.ToCompactString(), World->GetTimeSeconds());
	}
	if (HasAuthority())
	{
		RecordProjectileImpactOnServer();
	}
	ApplyProjectileImpactLocal(End, HitNormal);
	if (bLogImpactNet)
	{
		UE_LOG(LogAetherwakeEmpires, Warning,
			TEXT("[SRImpactNet] multicast done: weapon=%s netMode=%d count=%d spawnCount=%d lastHit=%.3f t=%.3f"),
			*GetName(), static_cast<int32>(World->GetNetMode()), ProjectileImpactCount, ProjectileImpactSpawnCount, LastHitTime, World->GetTimeSeconds());
	}
}

void ASRWeaponBase::MulticastFireKick_Implementation()
{
	if (WeaponAudio)
	{
		WeaponAudio->PlayEvent(ESRWeaponSoundEvent::Fire, Stats.WeaponFamily, Stats.WeaponClass);
	}

	// The aim kick belongs to the player who pulled the trigger. It runs on its own
	// reliable multicast, so a lost tracer or impact packet cannot drop the kick.
	if (ASRMarineCharacter* Marine = GetOwningMarine())
	{
		if (Marine->IsLocallyControlled())
		{
			const USRTunables& Settings = USRTunables::Get();
			const float AimScale = Marine->IsAiming() ? Settings.AimRecoilScale : 1.0f;
			const float Scale = AimScale * GetRecoilMultiplier();
			Marine->AddRecoil(Settings.RecoilPitchDegrees * Scale,
				FMath::FRandRange(-Settings.RecoilYawDegrees, Settings.RecoilYawDegrees) * Scale);
			Marine->PlayFireShake(Settings.FireShakeScale * Scale);
		}
	}

	// The server owns the trace cone. A client keeps its own bloom for the crosshair.
	if (!HasAuthority())
	{
		const USRTunables& Settings = USRTunables::Get();
		SpreadBloom = FMath::Min(GetSpreadBloom() + Settings.SpreadBloomPerShot, Settings.SpreadBloomMax);
		LastShotTime = GetWorld()->GetTimeSeconds();
	}
}
