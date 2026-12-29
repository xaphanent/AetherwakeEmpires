#pragma once

#include "CoreMinimal.h"
#include "Math/RandomStream.h"
#include "Weapons/SRPlasmaWeapon.h"
#include "Weapons/SRProjectileWeapon.h"
#include "Weapons/SRRifle.h"
#include "SRTestWeapons.generated.h"

class ASRWeaponBase;

/** Max distance from a test hit point to the newest bullet mark, in cm. */
inline constexpr float SRBulletMarkToleranceCm = 3.0f;

/** Fixed spread stream used only by test weapons, so test shot sequences repeat. */
struct FSRTestSpreadStream
{
	int32 Seed = -1;
	bool bEnabled = true;
	mutable FRandomStream Stream;

	void SetSeed(int32 InSeed);
	void SetEnabled(bool bInEnabled) { bEnabled = bInEnabled; }
	FVector ConeDirection(const FRotator& Aim, float SpreadDegrees) const;
};

/** Test-only rifle with a repeatable spread cone. */
UCLASS()
class AETHERWAKEEMPIRES_API ASRTestRifle : public ASRRifle
{
	GENERATED_BODY()

public:
	ASRTestRifle();

	void SetTestSpreadStream(int32 Seed);
	void SetTestSpreadEnabled(bool bEnabled);

protected:
	virtual FVector ComputeShotDirection(const FRotator& AimRotation, float SpreadDegrees) const override;

private:
	FSRTestSpreadStream TestSpread;
};

/** Test-only projectile weapon with a repeatable spread cone. */
UCLASS()
class AETHERWAKEEMPIRES_API ASRTestProjectileWeapon : public ASRProjectileWeapon
{
	GENERATED_BODY()

public:
	ASRTestProjectileWeapon();

	void SetTestSpreadStream(int32 Seed);
	void SetTestSpreadEnabled(bool bEnabled);

protected:
	virtual FVector ComputeShotDirection(const FRotator& AimRotation, float SpreadDegrees) const override;

private:
	FSRTestSpreadStream TestSpread;
};

/** Test-only plasma weapon with a repeatable spread cone. */
UCLASS()
class AETHERWAKEEMPIRES_API ASRTestPlasmaWeapon : public ASRPlasmaWeapon
{
	GENERATED_BODY()

public:
	ASRTestPlasmaWeapon();

	void SetTestSpreadStream(int32 Seed);
	void SetTestSpreadEnabled(bool bEnabled);

protected:
	virtual FVector ComputeShotDirection(const FRotator& AimRotation, float SpreadDegrees) const override;

private:
	FSRTestSpreadStream TestSpread;
};

/** Seed a test weapon's spread stream. Other weapons keep their normal spread. */
void SRSetTestSpreadStream(ASRWeaponBase* Weapon, int32 Seed);

/** Turn a test weapon's spread cone off for exact-aim checks. */
void SRSetTestSpreadEnabled(ASRWeaponBase* Weapon, bool bEnabled);
