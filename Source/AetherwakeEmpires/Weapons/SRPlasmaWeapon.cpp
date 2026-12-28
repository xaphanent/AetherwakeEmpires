#include "Weapons/SRPlasmaWeapon.h"

#include "SRTunables.h"
#include "Weapons/SRPlasmaBolt.h"

ASRPlasmaWeapon::ASRPlasmaWeapon()
{
	const USRTunables& Settings = USRTunables::Get();
	Stats.WeaponId = TEXT("plasma_rifle");
	Stats.Damage = Settings.PlasmaDamage;
	Stats.RoundsPerMinute = Settings.PlasmaRoundsPerMinute;
	Stats.MagazineSize = Settings.PlasmaMagazineSize;
	Stats.ReloadTime = Settings.PlasmaReloadTime;
	Stats.SpreadDegrees = Settings.PlasmaSpreadDegrees;
	Stats.Range = Settings.RifleRange;
	Stats.bHitscan = false;
}

TSubclassOf<ASRProjectile> ASRPlasmaWeapon::GetProjectileClass() const
{
	return ASRPlasmaBolt::StaticClass();
}

float ASRPlasmaWeapon::GetProjectileSpeed() const
{
	return USRTunables::Get().PlasmaProjectileSpeed;
}
