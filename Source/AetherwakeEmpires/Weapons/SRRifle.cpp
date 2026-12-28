#include "Weapons/SRRifle.h"

#include "SRTunables.h"

ASRRifle::ASRRifle()
{
	const USRTunables& Settings = USRTunables::Get();
	Stats.WeaponId = TEXT("rifle_standard");
	Stats.Damage = Settings.RifleDamage;
	Stats.RoundsPerMinute = Settings.RifleRoundsPerMinute;
	Stats.MagazineSize = Settings.RifleMagazineSize;
	Stats.ReloadTime = Settings.RifleReloadTime;
	Stats.SpreadDegrees = Settings.RifleSpreadDegrees;
	Stats.Range = Settings.RifleRange;
	Stats.bHitscan = true;
}
