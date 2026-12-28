#include "Weapons/SRProjectileWeapon.h"

#include "SRTunables.h"

ASRProjectileWeapon::ASRProjectileWeapon()
{
	const USRTunables& Settings = USRTunables::Get();
	Stats.WeaponId = TEXT("projectile_rifle");
	Stats.Damage = Settings.ProjectileDamage;
	Stats.RoundsPerMinute = Settings.ProjectileRoundsPerMinute;
	Stats.MagazineSize = Settings.ProjectileMagazineSize;
	Stats.ReloadTime = Settings.ProjectileReloadTime;
	Stats.SpreadDegrees = Settings.ProjectileSpreadDegrees;
	Stats.Range = Settings.RifleRange;
	Stats.bHitscan = false;
}
