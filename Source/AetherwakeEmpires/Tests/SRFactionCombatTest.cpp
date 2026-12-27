#include "Tests/SRFactionCombatTest.h"

#include "AI/SRDifficulty.h"
#include "AI/SREnemyCharacter.h"
#include "AI/SRUtilityBrainComponent.h"
#include "AetherwakeEmpires.h"
#include "Components/CapsuleComponent.h"
#include "Cover/SRCoverComponent.h"
#include "Engine/World.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerController.h"
#include "HAL/PlatformMisc.h"
#include "Kismet/GameplayStatics.h"
#include "Kismet/KismetSystemLibrary.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Player/SRMarineCharacter.h"
#include "Tests/SRTestWeapons.h"
#include "Weapons/SRGrenade.h"
#include "Weapons/SRProjectileWeapon.h"
#include "Weapons/SRWeaponBase.h"

namespace
{
	const FVector LaneAttacker(-1500.0f, -1100.0f, 120.0f);
	const FVector LaneTarget(-1500.0f, -500.0f, 120.0f);
	const FVector LaneAlly(-1500.0f, -1250.0f, 120.0f);
	const FVector MarineTargetLocation(-1500.0f, -1000.0f, 120.0f);
	const FVector ParkLocation(0.0f, 0.0f, 6000.0f);
	const int32 CaseCount = 12;
	const int32 FirstMarineCase = 4;
	const int32 FirstProjectileCase = 6;
	const int32 FirstFragCase = 9;
	const float FragTestFuse = 0.25f;
}

ASRFactionCombatTest::ASRFactionCombatTest()
{
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.bTickEvenWhenPaused = true;
}

void ASRFactionCombatTest::BeginPlay()
{
	Super::BeginPlay();
	UE_LOG(LogAetherwakeEmpires, Warning, TEXT("Faction combat self-test starting."));
}

void ASRFactionCombatTest::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	if (bFinished)
	{
		return;
	}
	TotalTime += DeltaSeconds;
	if (TotalTime > 60.0f)
	{
		Check(false, TEXT("faction combat test completes"), FString::Printf(TEXT("timeout after %.1f s"), TotalTime));
		Finish();
		return;
	}

	if (CombatStage == 0)
	{
		StartCase();
		return;
	}
	UpdateAiCase(DeltaSeconds);
}

void ASRFactionCombatTest::StartCase()
{
	CleanupCase();
	if (CaseIndex >= CaseCount)
	{
		RestorePlayerMarine();
		Finish();
		return;
	}

	UWorld* World = GetWorld();
	APlayerController* PC = UGameplayStatics::GetPlayerController(this, 0);
	ASRMarineCharacter* Marine = PC ? Cast<ASRMarineCharacter>(PC->GetPawn()) : nullptr;
	if (!World || !Marine)
	{
		Check(false, TEXT("faction combat test finds the player Marine"), TEXT("marine or world missing"));
		Finish();
		return;
	}

	// Cases 4 and 5 use hitscan, 6 to 8 use a projectile weapon and 9 to 11 use frags.
	if (CaseIndex >= FirstMarineCase)
	{
		StartMarineCase();
		return;
	}

	ParkPlayerMarine();
	TargetName = NAME_None;
	LastSelectedTarget = NAME_None;
	bSawHostileDecision = false;
	bSawDamage = false;

	const bool bAttackerPirate = (CaseIndex == 0 || CaseIndex == 2);
	const ESREnemyArchetype AttackerArchetype = bAttackerPirate ? ESREnemyArchetype::PirateRaider : ESREnemyArchetype::AlienTrooper;
	Attacker = SpawnEnemy(static_cast<uint8>(AttackerArchetype), LaneAttacker);
	if (!Attacker)
	{
		Check(false, TEXT("faction combat test spawns the attacker"), TEXT("attacker spawn failed"));
		Finish();
		return;
	}

	float TargetMaxHealth = 100.0f;
	AActor* TargetActor = nullptr;
	if (CaseIndex == 0 || CaseIndex == 1)
	{
		const ESREnemyArchetype TargetArchetype = bAttackerPirate ? ESREnemyArchetype::AlienTrooper : ESREnemyArchetype::PirateRaider;
		TargetEnemy = SpawnEnemy(static_cast<uint8>(TargetArchetype), LaneTarget);
		if (!TargetEnemy)
		{
			Check(false, TEXT("faction combat test spawns the enemy target"), TEXT("target spawn failed"));
			Finish();
			return;
		}
		TargetEnemy->BaseAimErrorDegrees = 0.0f;
		TargetEnemy->ApplyDifficultyMode(TargetEnemy->GetAppliedDifficulty());
		DisableBrain(TargetEnemy);
		TargetEnemy->Health = TargetEnemy->GetMaxHealth() * 0.8f;
		TargetMaxHealth = TargetEnemy->GetMaxHealth();

		// A same-faction ally stands closer than the target. The attacker must ignore it.
		const ESREnemyArchetype AllyArchetype = bAttackerPirate ? ESREnemyArchetype::PirateBrute : ESREnemyArchetype::AlienDrone;
		AllyEnemy = SpawnEnemy(static_cast<uint8>(AllyArchetype), LaneAlly);
		if (AllyEnemy)
		{
			AllyEnemy->ApplyDifficultyMode(AllyEnemy->GetAppliedDifficulty());
			DisableBrain(AllyEnemy);
			AllyHealthBefore = AllyEnemy->GetHealth();
		}
		TargetActor = TargetEnemy;
		TargetName = TargetEnemy->GetFName();
		HealthBefore = TargetEnemy->GetHealth();
	}
	else
	{
		FActorSpawnParameters Params;
		Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
		TargetMarine = World->SpawnActor<ASRMarineCharacter>(ASRMarineCharacter::StaticClass(), LaneTarget, FRotator::ZeroRotator, Params);
		if (!TargetMarine)
		{
			Check(false, TEXT("faction combat test spawns the Marine target"), TEXT("marine spawn failed"));
			Finish();
			return;
		}
		if (UCharacterMovementComponent* Move = TargetMarine->GetCharacterMovement())
		{
			Move->StopMovementImmediately();
			Move->DisableMovement();
		}
		TargetMaxHealth = TargetMarine->GetMaxHealth();
		HealthBefore = TargetMarine->GetHealth();
		TargetActor = TargetMarine;
		TargetName = TargetMarine->GetFName();
	}

	SetupAttacker(Attacker, TargetMaxHealth, TargetActor);

	CaseTime = 0.0f;
	CombatStage = 1;
	UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[FactionCombat] case %d: %s attacks %s, health %.0f"),
		CaseIndex, *Attacker->GetName(), *TargetName.ToString(), HealthBefore);
}

void ASRFactionCombatTest::UpdateAiCase(float DeltaSeconds)
{
	if (CaseIndex >= FirstFragCase)
	{
		UpdateFragCase(DeltaSeconds);
		return;
	}
	if (CaseIndex >= FirstProjectileCase)
	{
		UpdateProjectileCase(DeltaSeconds);
		return;
	}
	CaseTime += DeltaSeconds;
	AActor* TargetActor = TargetEnemy ? static_cast<AActor*>(TargetEnemy.Get()) : static_cast<AActor*>(TargetMarine.Get());
	if (!Attacker || !Attacker->IsAlive() || !TargetActor)
	{
		Check(false, TEXT("AI combat case keeps live actors"), FString::Printf(TEXT("case %d: attacker=%s target=%s"),
			CaseIndex, Attacker ? TEXT("present") : TEXT("missing"), TargetActor ? TEXT("present") : TEXT("missing")));
		CaseIndex++;
		CombatStage = 0;
		return;
	}

	const float HealthNow = TargetEnemy ? TargetEnemy->GetHealth() : TargetMarine->GetHealth();
	const bool bTargetAlive = TargetEnemy ? TargetEnemy->IsAlive() : TargetMarine->IsAlive();
	if (HealthNow < HealthBefore - 0.5f)
	{
		bSawDamage = true;
	}

	if (Attacker->GetDecisionExecutionCount() > 0)
	{
		const FName Selected = Attacker->GetLastDecision().TargetId;
		if (!Selected.IsNone())
		{
			LastSelectedTarget = Selected;
			if (Selected == TargetName)
			{
				bSawHostileDecision = true;
			}
		}
	}

	const bool bKilled = bSawDamage && !bTargetAlive;
	if (bKilled)
	{
		const FString AttackerName = Attacker->GetName();
		const FString TargetLabel = TargetName.ToString();
		const int32 Shots = Attacker->GetShotsFired();
		const int32 Ammo = Attacker->GetCurrentAmmo();
		const bool bAllyUnhurt = !AllyEnemy || FMath::IsNearlyEqual(AllyEnemy->GetHealth(), AllyHealthBefore, 0.01f);
		const bool bDeadState = TargetEnemy
			? (TargetEnemy->GetUtilityBrain() && !TargetEnemy->GetUtilityBrain()->IsComponentTickEnabled()
				&& TargetEnemy->GetCharacterMovement() && TargetEnemy->GetCharacterMovement()->MovementMode == MOVE_None)
			: (TargetMarine && TargetMarine->GetCharacterMovement() && TargetMarine->GetCharacterMovement()->MovementMode == MOVE_None);
		Check(bSawHostileDecision && LastSelectedTarget == TargetName,
			TEXT("AI chooses a hostile faction"),
			FString::Printf(TEXT("case %d: %s chose %s for %s"),
				CaseIndex, *AttackerName, *LastSelectedTarget.ToString(), *TargetLabel));
		Check(Shots > 0 && Ammo < Attacker->GetMagazineSize(),
			TEXT("AI combat shot uses ammo"),
			FString::Printf(TEXT("case %d: shots %d, ammo %d / %d"), CaseIndex, Shots, Ammo, Attacker->GetMagazineSize()));
		if (AllyEnemy)
		{
			Check(bAllyUnhurt, TEXT("same-faction ally takes no combat damage"),
				FString::Printf(TEXT("case %d: ally health %.0f -> %.0f"), CaseIndex, AllyHealthBefore, AllyEnemy->GetHealth()));
		}
		Check(bDeadState, TEXT("defeated target stops its brain and movement"),
			FString::Printf(TEXT("case %d: target %s dead with stopped brain and movement"), CaseIndex, *TargetLabel));
		UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[FactionCombat] case %d killed %s: health %.0f -> %.0f in %.2f s"),
			CaseIndex, *TargetLabel, HealthBefore, HealthNow, CaseTime);
		CaseIndex++;
		CombatStage = 0;
		return;
	}

	if (CaseTime > 6.0f)
	{
		const FString Action = Attacker->CurrentActionId.ToString();
		Check(false, TEXT("AI combat damages and kills the hostile target"),
			FString::Printf(TEXT("case %d: after %.2f s health %.0f -> %.0f, action=%s, selected=%s (wanted %s), shots=%d"),
				CaseIndex, CaseTime, HealthBefore, HealthNow, *Action, *LastSelectedTarget.ToString(),
				*TargetName.ToString(), Attacker->GetShotsFired()));
		CaseIndex++;
		CombatStage = 0;
	}
}

void ASRFactionCombatTest::StartMarineCase()
{
	UWorld* World = GetWorld();
	APlayerController* PC = UGameplayStatics::GetPlayerController(this, 0);
	ASRMarineCharacter* Marine = PC ? Cast<ASRMarineCharacter>(PC->GetPawn()) : nullptr;
	if (!World || !Marine)
	{
		Check(false, TEXT("Marine attack case finds the player Marine"), TEXT("marine or world missing"));
		Finish();
		return;
	}

	RestorePlayerMarine();
	if (USRCoverComponent* Cover = Marine->GetCoverComponent())
	{
		Cover->ExitCover();
	}
	if (UCharacterMovementComponent* Move = Marine->GetCharacterMovement())
	{
		Move->StopMovementImmediately();
		Move->SetMovementMode(MOVE_Walking);
	}
	Marine->SetActorLocation(FVector(-1500.0f, -1600.0f, SavedMarineLocation.Z), false, nullptr, ETeleportType::TeleportPhysics);
	Marine->SetActorRotation(FRotator::ZeroRotator);

	const int32 FactionSlot = CaseIndex >= FirstProjectileCase
		? (CaseIndex >= FirstFragCase ? CaseIndex - FirstFragCase : CaseIndex - FirstProjectileCase)
		: CaseIndex - FirstMarineCase;
	if (CaseIndex >= FirstFragCase)
	{
		StartFragCase(FactionSlot);
		return;
	}
	if (CaseIndex >= FirstProjectileCase)
	{
		StartProjectileCase(Marine, FactionSlot);
		return;
	}

	ASRWeaponBase* Weapon = Marine->GetEquippedWeapon();
	if (!Weapon || !Weapon->GetStats().bHitscan)
	{
		Marine->EquipWeaponById(TEXT("standard_assault_rifle"));
		Weapon = Marine->GetEquippedWeapon();
	}
	if (!Weapon || !Weapon->GetStats().bHitscan || Weapon->GetCurrentAmmo() < 10)
	{
		Check(false, TEXT("Marine has a loaded hitscan weapon"), FString::Printf(TEXT("weapon=%s hitscan=%d ammo=%d"),
			Weapon ? *Weapon->GetName() : TEXT("none"), Weapon && Weapon->GetStats().bHitscan ? 1 : 0,
			Weapon ? Weapon->GetCurrentAmmo() : 0));
		Finish();
		return;
	}

	const bool bPirate = (CaseIndex == 4);
	const ESREnemyArchetype Archetype = bPirate ? ESREnemyArchetype::PirateRaider : ESREnemyArchetype::AlienTrooper;
	TargetEnemy = SpawnEnemy(static_cast<uint8>(Archetype), FVector(-1500.0f, -1000.0f, 120.0f));
	if (!TargetEnemy)
	{
		Check(false, TEXT("Marine attack case spawns the enemy"), TEXT("enemy spawn failed"));
		Finish();
		return;
	}
	DisableBrain(TargetEnemy);
	if (UCharacterMovementComponent* Move = TargetEnemy->GetCharacterMovement())
	{
		Move->StopMovementImmediately();
		Move->DisableMovement();
	}

	const float HealthStart = TargetEnemy->GetHealth();
	const int32 AmmoStart = Weapon->GetCurrentAmmo();
	const FString Label = FString::Printf(TEXT("Marine shoots %s"), bPirate ? TEXT("Pirate") : TEXT("Alien"));
	Weapon->StopFire();
	auto FireAtEnemy = [&]()
	{
		const FVector Eye = Marine->GetPawnViewLocation();
		const FVector TargetPoint = TargetEnemy->GetCapsuleComponent()
			? TargetEnemy->GetCapsuleComponent()->GetComponentLocation() : TargetEnemy->GetActorLocation();
		const FRotator Aim = (TargetPoint - Eye).Rotation();
		Weapon->StartFire(&Aim, true);
		Weapon->StopFire();
	};

	FireAtEnemy();
	const float HealthAfterFirst = TargetEnemy->GetHealth();
	const bool bFirstShotDamaged = HealthAfterFirst < HealthStart - 0.5f && TargetEnemy->IsAlive();
	int32 Shots = 1;
	while (TargetEnemy->IsAlive() && Shots < 20 && Weapon->GetCurrentAmmo() > 0)
	{
		FireAtEnemy();
		++Shots;
	}
	Weapon->StopFire();

	const int32 AmmoUsed = AmmoStart - Weapon->GetCurrentAmmo();
	Check(bFirstShotDamaged, Label + TEXT(": the first shot damages the enemy"),
		FString::Printf(TEXT("%s health %.0f -> %.0f after one hit"), bPirate ? TEXT("Pirate") : TEXT("Alien"),
			HealthStart, HealthAfterFirst));
	Check(!TargetEnemy->IsAlive() && AmmoUsed > 0, Label + TEXT(": later shots kill the enemy"),
		FString::Printf(TEXT("%s health %.0f -> %.0f after %d shots (%d rounds used)"),
			bPirate ? TEXT("Pirate") : TEXT("Alien"), HealthStart, TargetEnemy->GetHealth(), Shots, AmmoUsed));

	CleanupCase();
	CaseIndex++;
	CombatStage = 0;
}

FString ASRFactionCombatTest::GetFactionLabel(int32 FactionSlot) const
{
	if (FactionSlot == 0)
	{
		return TEXT("Pirate");
	}
	if (FactionSlot == 1)
	{
		return TEXT("Alien");
	}
	return TEXT("Marine");
}

float ASRFactionCombatTest::GetCaseTargetHealth() const
{
	if (IsValid(TargetEnemy))
	{
		return TargetEnemy->GetHealth();
	}
	if (IsValid(TargetMarine))
	{
		return TargetMarine->GetHealth();
	}
	return 0.0f;
}

bool ASRFactionCombatTest::IsCaseTargetAlive() const
{
	if (IsValid(TargetEnemy))
	{
		return TargetEnemy->IsAlive();
	}
	if (IsValid(TargetMarine))
	{
		return TargetMarine->IsAlive();
	}
	return false;
}

FVector ASRFactionCombatTest::GetCaseTargetPoint() const
{
	if (IsValid(TargetEnemy))
	{
		if (const UCapsuleComponent* Capsule = TargetEnemy->GetCapsuleComponent())
		{
			return Capsule->GetComponentLocation();
		}
		return TargetEnemy->GetActorLocation();
	}
	if (IsValid(TargetMarine))
	{
		if (const UCapsuleComponent* Capsule = TargetMarine->GetCapsuleComponent())
		{
			return Capsule->GetComponentLocation();
		}
		return TargetMarine->GetActorLocation();
	}
	return FVector::ZeroVector;
}

bool ASRFactionCombatTest::SpawnMarineTargetForCase(int32 FactionSlot)
{
	UWorld* World = GetWorld();
	if (!World)
	{
		return false;
	}
	if (FactionSlot <= 1)
	{
		const ESREnemyArchetype Archetype = FactionSlot == 0
			? ESREnemyArchetype::PirateRaider : ESREnemyArchetype::AlienTrooper;
		TargetEnemy = SpawnEnemy(static_cast<uint8>(Archetype), MarineTargetLocation);
		if (!TargetEnemy)
		{
			Check(false, TEXT("Marine attack case spawns the enemy"), TEXT("enemy spawn failed"));
			Finish();
			return false;
		}
		DisableBrain(TargetEnemy);
		if (UCharacterMovementComponent* Move = TargetEnemy->GetCharacterMovement())
		{
			Move->StopMovementImmediately();
			Move->DisableMovement();
		}
		TargetName = TargetEnemy->GetFName();
		return true;
	}

	FActorSpawnParameters Params;
	Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	TargetMarine = World->SpawnActor<ASRMarineCharacter>(ASRMarineCharacter::StaticClass(),
		MarineTargetLocation, FRotator::ZeroRotator, Params);
	if (!TargetMarine)
	{
		Check(false, TEXT("Marine attack case spawns the Marine target"), TEXT("marine spawn failed"));
		Finish();
		return false;
	}
	if (UCharacterMovementComponent* Move = TargetMarine->GetCharacterMovement())
	{
		Move->StopMovementImmediately();
		Move->DisableMovement();
	}
	TargetName = TargetMarine->GetFName();
	return true;
}

void ASRFactionCombatTest::FireProjectileAtTarget(ASRMarineCharacter* Marine)
{
	if (!Marine || !IsValid(CaseWeapon) || CaseWeapon->GetCurrentAmmo() <= 0)
	{
		return;
	}
	const FVector Eye = Marine->GetPawnViewLocation();
	const FRotator Aim = (GetCaseTargetPoint() - Eye).Rotation();
	CaseWeapon->StartFire(&Aim, true);
	CaseWeapon->StopFire();
	++CaseShots;
}

void ASRFactionCombatTest::StartProjectileCase(ASRMarineCharacter* Marine, int32 FactionSlot)
{
	if (!Marine || !SpawnMarineTargetForCase(FactionSlot))
	{
		return;
	}
	UWorld* World = GetWorld();
	CaseLabel = FString::Printf(TEXT("Marine projectile on %s"), *GetFactionLabel(FactionSlot));
	FActorSpawnParameters Params;
	Params.Owner = Marine;
	Params.Instigator = Marine;
	Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	CaseWeapon = World->SpawnActor<ASRWeaponBase>(ASRTestProjectileWeapon::StaticClass(),
		Marine->GetActorTransform(), Params);
	if (!CaseWeapon || !CaseWeapon->IsA<ASRProjectileWeapon>() || CaseWeapon->GetStats().bHitscan
		|| CaseWeapon->GetCurrentAmmo() <= 0)
	{
		Check(false, TEXT("Marine has a loaded projectile weapon"), FString::Printf(TEXT("weapon=%s hitscan=%d ammo=%d"),
			CaseWeapon ? *CaseWeapon->GetName() : TEXT("none"),
			CaseWeapon && CaseWeapon->GetStats().bHitscan ? 1 : 0,
			CaseWeapon ? CaseWeapon->GetCurrentAmmo() : 0));
		CleanupCase();
		CaseIndex++;
		CombatStage = 0;
		return;
	}
	SRSetTestSpreadEnabled(CaseWeapon, false);
	CaseWeapon->SetEquippedBy(Marine);
	HealthBefore = GetCaseTargetHealth();
	CaseHealthAfterFirst = HealthBefore;
	CaseAmmoStart = CaseWeapon->GetCurrentAmmo();
	CaseShots = 0;
	CaseTime = 0.0f;
	bSawDamage = false;
	bSawNonLethalDamage = false;
	FireProjectileAtTarget(Marine);
	CaseNextFireTime = 0.25f;
	CombatStage = 1;
	UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[FactionCombat] case %d: %s starts at health %.0f"),
		CaseIndex, *CaseLabel, HealthBefore);
}

void ASRFactionCombatTest::UpdateProjectileCase(float DeltaSeconds)
{
	CaseTime += DeltaSeconds;
	const float HealthNow = GetCaseTargetHealth();
	const bool bTargetAlive = IsCaseTargetAlive();
	if (HealthNow < HealthBefore - 0.5f)
	{
		bSawDamage = true;
		if (!bSawNonLethalDamage && bTargetAlive)
		{
			bSawNonLethalDamage = true;
			CaseHealthAfterFirst = HealthNow;
		}
	}

	if (bSawNonLethalDamage && !bTargetAlive)
	{
		const int32 AmmoUsed = CaseAmmoStart - (IsValid(CaseWeapon) ? CaseWeapon->GetCurrentAmmo() : 0);
		Check(bSawNonLethalDamage, CaseLabel + TEXT(": the first hit damages the target"),
			FString::Printf(TEXT("health %.0f -> %.0f after one projectile"), HealthBefore, CaseHealthAfterFirst));
		Check(CaseShots > 1 && AmmoUsed > 0, CaseLabel + TEXT(": later hits kill the target"),
			FString::Printf(TEXT("health %.0f -> %.0f after %d projectiles (%d rounds used)"),
				HealthBefore, HealthNow, CaseShots, AmmoUsed));
		CaseIndex++;
		CombatStage = 0;
		return;
	}

	if (CaseTime > 4.0f)
	{
		Check(false, TEXT("projectile weapon damages and kills the target"),
			FString::Printf(TEXT("case %d: after %.2f s health %.0f -> %.0f, shots=%d, alive=%d"),
				CaseIndex, CaseTime, HealthBefore, HealthNow, CaseShots, bTargetAlive ? 1 : 0));
		CaseIndex++;
		CombatStage = 0;
		return;
	}

	if (bTargetAlive && IsValid(CaseWeapon) && CaseWeapon->GetCurrentAmmo() > 0 && CaseTime >= CaseNextFireTime)
	{
		APlayerController* PC = UGameplayStatics::GetPlayerController(this, 0);
		ASRMarineCharacter* Marine = PC ? Cast<ASRMarineCharacter>(PC->GetPawn()) : nullptr;
		FireProjectileAtTarget(Marine);
		CaseNextFireTime = CaseTime + 0.25f;
	}
}

bool ASRFactionCombatTest::SpawnFragAtTarget()
{
	UWorld* World = GetWorld();
	if (!World)
	{
		return false;
	}
	APlayerController* PC = UGameplayStatics::GetPlayerController(this, 0);
	FVector Origin = GetCaseTargetPoint();
	Origin.Y -= 80.0f;
	FActorSpawnParameters Params;
	Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	ASRGrenade* Grenade = World->SpawnActor<ASRGrenade>(ASRGrenade::StaticClass(),
		Origin, FRotator::ZeroRotator, Params);
	if (!Grenade)
	{
		return false;
	}
	Grenade->InitGrenade(ESRGrenadeType::Frag, FragTestFuse, PC);
	CaseGrenade = Grenade;
	++CaseGrenades;
	return true;
}

void ASRFactionCombatTest::StartFragCase(int32 FactionSlot)
{
	if (!SpawnMarineTargetForCase(FactionSlot))
	{
		return;
	}
	CaseLabel = FString::Printf(TEXT("Marine frag on %s"), *GetFactionLabel(FactionSlot));
	HealthBefore = GetCaseTargetHealth();
	CaseHealthAfterFirst = HealthBefore;
	CaseGrenades = 0;
	CaseTime = 0.0f;
	bSawDamage = false;
	bSawNonLethalDamage = false;
	CaseGrenade = nullptr;
	if (!SpawnFragAtTarget())
	{
		Check(false, TEXT("frag grenade spawns for the faction check"), TEXT("frag spawn failed"));
		CaseIndex++;
		CombatStage = 0;
		return;
	}
	CombatStage = 1;
	UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[FactionCombat] case %d: %s starts at health %.0f"),
		CaseIndex, *CaseLabel, HealthBefore);
}

void ASRFactionCombatTest::UpdateFragCase(float DeltaSeconds)
{
	CaseTime += DeltaSeconds;
	const float HealthNow = GetCaseTargetHealth();
	const bool bTargetAlive = IsCaseTargetAlive();
	if (HealthNow < HealthBefore - 0.5f)
	{
		bSawDamage = true;
		if (!bSawNonLethalDamage && bTargetAlive)
		{
			bSawNonLethalDamage = true;
			CaseHealthAfterFirst = HealthNow;
		}
	}

	if (bSawNonLethalDamage && !bTargetAlive)
	{
		Check(bSawNonLethalDamage, CaseLabel + TEXT(": the first blast damages the target"),
			FString::Printf(TEXT("health %.0f -> %.0f after one frag"), HealthBefore, CaseHealthAfterFirst));
		Check(CaseGrenades > 1, CaseLabel + TEXT(": later blasts kill the target"),
			FString::Printf(TEXT("health %.0f -> %.0f after %d frags"), HealthBefore, HealthNow, CaseGrenades));
		CaseIndex++;
		CombatStage = 0;
		return;
	}

	if (CaseTime > 4.0f)
	{
		Check(false, TEXT("frag grenade damages and kills the target"),
			FString::Printf(TEXT("case %d: after %.2f s health %.0f -> %.0f, frags=%d, alive=%d"),
				CaseIndex, CaseTime, HealthBefore, HealthNow, CaseGrenades, bTargetAlive ? 1 : 0));
		CaseIndex++;
		CombatStage = 0;
		return;
	}

	if (bTargetAlive && !IsValid(CaseGrenade.Get()) && CaseGrenades < 8)
	{
		if (!SpawnFragAtTarget())
		{
			Check(false, TEXT("frag grenade spawns for the faction check"), TEXT("frag spawn failed"));
			CaseIndex++;
			CombatStage = 0;
		}
	}
}

void ASRFactionCombatTest::SetupAttacker(ASREnemyCharacter* Enemy, float TargetMaxHealth, AActor* Target)
{
	if (!Enemy)
	{
		return;
	}
	Enemy->BaseAimErrorDegrees = 0.0f;
	Enemy->ApplyDifficultyMode(Enemy->GetAppliedDifficulty());
	Enemy->AimErrorDegrees = 0.0f;
	Enemy->FireInterval = 0.2f;
	Enemy->AttackDamage = FMath::Max(30.0f, TargetMaxHealth * 0.8f);
	if (USRUtilityBrainComponent* Brain = Enemy->GetUtilityBrain())
	{
		Brain->SetEvaluationInterval(0.1f);
		Brain->bAutoEvaluate = true;
		Brain->bAutoFindPlayerMarines = true;
		Brain->SetComponentTickEnabled(true);
	}
	if (Target)
	{
		Enemy->SetActorRotation((Target->GetActorLocation() - Enemy->GetActorLocation()).Rotation());
	}
}

ASREnemyCharacter* ASRFactionCombatTest::SpawnEnemy(uint8 ArchetypeValue, const FVector& Location)
{
	UWorld* World = GetWorld();
	if (!World)
	{
		return nullptr;
	}
	FActorSpawnParameters Params;
	Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	ASREnemyCharacter* Enemy = World->SpawnActor<ASREnemyCharacter>(ASREnemyCharacter::StaticClass(),
		Location, FRotator::ZeroRotator, Params);
	if (Enemy)
	{
		Enemy->SetEnemyArchetype(static_cast<ESREnemyArchetype>(ArchetypeValue));
	}
	return Enemy;
}

void ASRFactionCombatTest::DisableBrain(ASREnemyCharacter* Enemy)
{
	if (!Enemy)
	{
		return;
	}
	if (USRUtilityBrainComponent* Brain = Enemy->GetUtilityBrain())
	{
		Brain->bAutoEvaluate = false;
		Brain->SetComponentTickEnabled(false);
	}
}

void ASRFactionCombatTest::ParkPlayerMarine()
{
	APlayerController* PC = UGameplayStatics::GetPlayerController(this, 0);
	ASRMarineCharacter* Marine = PC ? Cast<ASRMarineCharacter>(PC->GetPawn()) : nullptr;
	if (!Marine)
	{
		return;
	}
	if (!bPlayerParked)
	{
		SavedMarineLocation = Marine->GetActorLocation();
		SavedMarineRotation = Marine->GetActorRotation();
		bPlayerParked = true;
	}
	if (UCharacterMovementComponent* Move = Marine->GetCharacterMovement())
	{
		Move->StopMovementImmediately();
		Move->DisableMovement();
	}
	Marine->SetActorLocation(ParkLocation, false, nullptr, ETeleportType::TeleportPhysics);
}

void ASRFactionCombatTest::RestorePlayerMarine()
{
	if (!bPlayerParked)
	{
		return;
	}
	APlayerController* PC = UGameplayStatics::GetPlayerController(this, 0);
	ASRMarineCharacter* Marine = PC ? Cast<ASRMarineCharacter>(PC->GetPawn()) : nullptr;
	if (!Marine)
	{
		return;
	}
	Marine->SetActorLocation(SavedMarineLocation, false, nullptr, ETeleportType::TeleportPhysics);
	Marine->SetActorRotation(SavedMarineRotation);
	if (UCharacterMovementComponent* Move = Marine->GetCharacterMovement())
	{
		Move->StopMovementImmediately();
		Move->SetMovementMode(MOVE_Walking);
	}
}

void ASRFactionCombatTest::CleanupCase()
{
	auto DestroyEnemy = [](TObjectPtr<ASREnemyCharacter>& Enemy)
	{
		if (IsValid(Enemy))
		{
			Enemy->Destroy();
		}
		Enemy = nullptr;
	};
	if (IsValid(CaseGrenade.Get()))
	{
		CaseGrenade->Destroy();
	}
	CaseGrenade = nullptr;
	if (IsValid(CaseWeapon))
	{
		CaseWeapon->Destroy();
	}
	CaseWeapon = nullptr;
	DestroyEnemy(Attacker);
	DestroyEnemy(TargetEnemy);
	DestroyEnemy(AllyEnemy);
	if (IsValid(TargetMarine))
	{
		if (ASRWeaponBase* Weapon = TargetMarine->GetEquippedWeapon())
		{
			Weapon->Destroy();
		}
		TargetMarine->Destroy();
	}
	TargetMarine = nullptr;
	AllyHealthBefore = 0.0f;
	CaseLabel.Reset();
	CaseNextFireTime = 0.0f;
	CaseHealthAfterFirst = 0.0f;
	CaseShots = 0;
	CaseAmmoStart = 0;
	CaseGrenades = 0;
	bSawNonLethalDamage = false;
}

void ASRFactionCombatTest::Check(bool bCondition, const FString& Step, const FString& Detail)
{
	++Checks;
	const FString Line = FString::Printf(TEXT("%s  %-58s %s"), bCondition ? TEXT("PASS") : TEXT("FAIL"), *Step, *Detail);
	Results.Add(Line);
	if (bCondition)
	{
		UE_LOG(LogAetherwakeEmpires, Log, TEXT("[FactionCombat] %s"), *Line);
	}
	else
	{
		++Failures;
		UE_LOG(LogAetherwakeEmpires, Error, TEXT("[FactionCombat] %s"), *Line);
	}
}

void ASRFactionCombatTest::Finish()
{
	bFinished = true;
	const FString Summary = FString::Printf(TEXT("RESULT: %s (%d checks, %d failed)"),
		Failures == 0 ? TEXT("PASS") : TEXT("FAIL"), Checks, Failures);
	Results.Add(Summary);
	UE_LOG(LogAetherwakeEmpires, Warning, TEXT("[FactionCombat] %s"), *Summary);

	const FString Path = FPaths::ProjectSavedDir() / TEXT("FactionCombatTestReport.txt");
	FFileHelper::SaveStringToFile(FString::Join(Results, TEXT("\n")) + TEXT("\n"), *Path);

	if (APlayerController* PC = UGameplayStatics::GetPlayerController(this, 0))
	{
		UKismetSystemLibrary::QuitGame(this, PC, EQuitPreference::Quit, false);
	}
	else
	{
		FPlatformMisc::RequestExit(false);
	}
}
