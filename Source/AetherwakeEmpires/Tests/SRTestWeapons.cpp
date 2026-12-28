#include "Tests/SRTestWeapons.h"

#include "Weapons/SRWeaponBase.h"

void FSRTestSpreadStream::SetSeed(int32 InSeed)
{
	if (InSeed <= 0 || Seed == InSeed)
	{
		return;
	}
	Seed = InSeed;
	Stream.Initialize(InSeed);
}

FVector FSRTestSpreadStream::ConeDirection(const FRotator& Aim, float SpreadDegrees) const
{
	const FVector Axis = Aim.Vector();
	if (SpreadDegrees <= 0.0f)
	{
		return Axis;
	}
	const float ConeRadians = FMath::DegreesToRadians(SpreadDegrees);
	const float CosCone = FMath::Cos(ConeRadians);
	const float CosTheta = FMath::Lerp(1.0f, CosCone, Stream.FRand());
	const float SinTheta = FMath::Sqrt(FMath::Max(0.0f, 1.0f - CosTheta * CosTheta));
	const float Azimuth = Stream.FRandRange(0.0f, 2.0f * PI);
	FVector Right, Up;
	Axis.FindBestAxisVectors(Right, Up);
	return (Axis * CosTheta + (Right * FMath::Cos(Azimuth) + Up * FMath::Sin(Azimuth)) * SinTheta).GetSafeNormal();
}

ASRTestRifle::ASRTestRifle()
{
}

void ASRTestRifle::SetTestSpreadStream(int32 Seed)
{
	TestSpread.SetSeed(Seed);
}

void ASRTestRifle::SetTestSpreadEnabled(bool bEnabled)
{
	TestSpread.SetEnabled(bEnabled);
}

FVector ASRTestRifle::ComputeShotDirection(const FRotator& AimRotation, float SpreadDegrees) const
{
	if (!TestSpread.bEnabled)
	{
		return AimRotation.Vector();
	}
	return TestSpread.Seed > 0
		? TestSpread.ConeDirection(AimRotation, SpreadDegrees)
		: Super::ComputeShotDirection(AimRotation, SpreadDegrees);
}

ASRTestProjectileWeapon::ASRTestProjectileWeapon()
{
}

void ASRTestProjectileWeapon::SetTestSpreadStream(int32 Seed)
{
	TestSpread.SetSeed(Seed);
}

void ASRTestProjectileWeapon::SetTestSpreadEnabled(bool bEnabled)
{
	TestSpread.SetEnabled(bEnabled);
}

FVector ASRTestProjectileWeapon::ComputeShotDirection(const FRotator& AimRotation, float SpreadDegrees) const
{
	if (!TestSpread.bEnabled)
	{
		return AimRotation.Vector();
	}
	return TestSpread.Seed > 0
		? TestSpread.ConeDirection(AimRotation, SpreadDegrees)
		: Super::ComputeShotDirection(AimRotation, SpreadDegrees);
}

ASRTestPlasmaWeapon::ASRTestPlasmaWeapon()
{
}

void ASRTestPlasmaWeapon::SetTestSpreadStream(int32 Seed)
{
	TestSpread.SetSeed(Seed);
}

void ASRTestPlasmaWeapon::SetTestSpreadEnabled(bool bEnabled)
{
	TestSpread.SetEnabled(bEnabled);
}

FVector ASRTestPlasmaWeapon::ComputeShotDirection(const FRotator& AimRotation, float SpreadDegrees) const
{
	if (!TestSpread.bEnabled)
	{
		return AimRotation.Vector();
	}
	return TestSpread.Seed > 0
		? TestSpread.ConeDirection(AimRotation, SpreadDegrees)
		: Super::ComputeShotDirection(AimRotation, SpreadDegrees);
}

void SRSetTestSpreadStream(ASRWeaponBase* Weapon, int32 Seed)
{
	if (ASRTestPlasmaWeapon* Plasma = Cast<ASRTestPlasmaWeapon>(Weapon))
	{
		Plasma->SetTestSpreadStream(Seed);
		return;
	}
	if (ASRTestProjectileWeapon* Projectile = Cast<ASRTestProjectileWeapon>(Weapon))
	{
		Projectile->SetTestSpreadStream(Seed);
		return;
	}
	if (ASRTestRifle* Rifle = Cast<ASRTestRifle>(Weapon))
	{
		Rifle->SetTestSpreadStream(Seed);
	}
}

void SRSetTestSpreadEnabled(ASRWeaponBase* Weapon, bool bEnabled)
{
	if (ASRTestPlasmaWeapon* Plasma = Cast<ASRTestPlasmaWeapon>(Weapon))
	{
		Plasma->SetTestSpreadEnabled(bEnabled);
		return;
	}
	if (ASRTestProjectileWeapon* Projectile = Cast<ASRTestProjectileWeapon>(Weapon))
	{
		Projectile->SetTestSpreadEnabled(bEnabled);
		return;
	}
	if (ASRTestRifle* Rifle = Cast<ASRTestRifle>(Weapon))
	{
		Rifle->SetTestSpreadEnabled(bEnabled);
	}
}
