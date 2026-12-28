#include "Weapons/SRWeaponAudioComponent.h"

#include "Engine/Engine.h"
#include "Kismet/GameplayStatics.h"
#include "Sound/SoundWaveProcedural.h"

namespace
{
	constexpr int32 SoundSampleRate = 22050;

	float FamilyPitch(ESRWeaponFamily Family)
	{
		switch (Family)
		{
		case ESRWeaponFamily::Pistol: return 1.25f;
		case ESRWeaponFamily::Shotgun: return 0.82f;
		case ESRWeaponFamily::Sniper: return 0.70f;
		case ESRWeaponFamily::Rifle:
		default: return 1.0f;
		}
	}

	float ClassPitch(ESRArmorTier Tier)
	{
		switch (Tier)
		{
		case ESRArmorTier::Light: return 1.12f;
		case ESRArmorTier::Heavy: return 0.80f;
		case ESRArmorTier::Medium:
		default: return 1.0f;
		}
	}

	const TCHAR* EventName(ESRWeaponSoundEvent Event)
	{
		switch (Event)
		{
		case ESRWeaponSoundEvent::Fire: return TEXT("Fire");
		case ESRWeaponSoundEvent::DryFire: return TEXT("DryFire");
		case ESRWeaponSoundEvent::ReloadStart: return TEXT("ReloadStart");
		case ESRWeaponSoundEvent::ReloadEnd: return TEXT("ReloadEnd");
		case ESRWeaponSoundEvent::PartEquip: return TEXT("PartEquip");
		case ESRWeaponSoundEvent::PartScrap: return TEXT("PartScrap");
		case ESRWeaponSoundEvent::WeaponSwitch: return TEXT("WeaponSwitch");
		default: return TEXT("Unknown");
		}
	}

	void GenerateWaveform(ESRWeaponSoundEvent Event, float Pitch, TArray<uint8>& OutBytes, int32& OutSamples)
	{
		float Seconds = 0.16f;
		switch (Event)
		{
		case ESRWeaponSoundEvent::Fire: Seconds = 0.16f; break;
		case ESRWeaponSoundEvent::DryFire: Seconds = 0.045f; break;
		case ESRWeaponSoundEvent::ReloadStart: Seconds = 0.14f; break;
		case ESRWeaponSoundEvent::ReloadEnd: Seconds = 0.12f; break;
		case ESRWeaponSoundEvent::PartEquip: Seconds = 0.08f; break;
		case ESRWeaponSoundEvent::PartScrap: Seconds = 0.10f; break;
		case ESRWeaponSoundEvent::WeaponSwitch: Seconds = 0.09f; break;
		default: break;
		}

		OutSamples = FMath::Max(64, FMath::RoundToInt(Seconds * SoundSampleRate));
		OutBytes.SetNumUninitialized(OutSamples * sizeof(int16));
		int16* Pcm = reinterpret_cast<int16*>(OutBytes.GetData());
		FRandomStream Noise(static_cast<int32>(Event) * 7919 + 1337);

		for (int32 i = 0; i < OutSamples; ++i)
		{
			const float T = static_cast<float>(i) / static_cast<float>(SoundSampleRate);
			const float Alpha = static_cast<float>(i) / static_cast<float>(FMath::Max(1, OutSamples - 1));
			const float Envelope = FMath::Pow(FMath::Max(0.0f, 1.0f - Alpha), Event == ESRWeaponSoundEvent::Fire ? 2.4f : 1.2f);
			float Sample = 0.0f;

			switch (Event)
			{
			case ESRWeaponSoundEvent::Fire:
			{
				// Low thump plus a short noise burst. Heavier classes pitch down.
				const float Thump = FMath::Sin(2.0f * PI * 95.0f * Pitch * T) * 0.55f;
				const float Crack = Noise.FRandRange(-1.0f, 1.0f) * (0.65f - 0.4f * Alpha);
				Sample = (Thump + Crack) * Envelope;
				break;
			}
			case ESRWeaponSoundEvent::DryFire:
				Sample = (Noise.FRandRange(-1.0f, 1.0f) * 0.45f + FMath::Sin(2.0f * PI * 900.0f * T) * 0.25f) * Envelope;
				break;
			case ESRWeaponSoundEvent::ReloadStart:
			case ESRWeaponSoundEvent::PartEquip:
			case ESRWeaponSoundEvent::WeaponSwitch:
			{
				// Two mechanical clicks: magazine release and latch.
				const float Click1 = FMath::Exp(-T * 160.0f) * FMath::Sin(2.0f * PI * 620.0f * T) * 0.5f;
				const float T2 = FMath::Max(0.0f, T - Seconds * 0.55f);
				const float Click2 = FMath::Exp(-T2 * 190.0f) * FMath::Sin(2.0f * PI * 440.0f * T2) * 0.42f;
				Sample = Click1 + Click2 + Noise.FRandRange(-1.0f, 1.0f) * 0.08f * Envelope;
				break;
			}
			case ESRWeaponSoundEvent::ReloadEnd:
				Sample = (FMath::Exp(-T * 120.0f) * FMath::Sin(2.0f * PI * 520.0f * T) * 0.55f
					+ Noise.FRandRange(-1.0f, 1.0f) * 0.10f * Envelope);
				break;
			case ESRWeaponSoundEvent::PartScrap:
			{
				const float Saw = FMath::Fmod(T * 340.0f, 1.0f) * 2.0f - 1.0f;
				Sample = (Saw * 0.30f + Noise.FRandRange(-1.0f, 1.0f) * 0.35f) * Envelope;
				break;
			}
			default:
				break;
			}

			Pcm[i] = static_cast<int16>(FMath::Clamp(Sample, -1.0f, 1.0f) * 22000.0f);
		}
	}
}

USRWeaponAudioComponent::USRWeaponAudioComponent()
{
	PrimaryComponentTick.bCanEverTick = false;
}

int32 USRWeaponAudioComponent::GetTotalEventCount() const
{
	return FireCount + DryFireCount + ReloadStartCount + ReloadEndCount + PartEquipCount + PartScrapCount + WeaponSwitchCount;
}

void USRWeaponAudioComponent::PlayEvent(ESRWeaponSoundEvent Event, ESRWeaponFamily Family, ESRArmorTier WeaponClass, float PitchScale)
{
	switch (Event)
	{
	case ESRWeaponSoundEvent::Fire: ++FireCount; break;
	case ESRWeaponSoundEvent::DryFire: ++DryFireCount; break;
	case ESRWeaponSoundEvent::ReloadStart: ++ReloadStartCount; break;
	case ESRWeaponSoundEvent::ReloadEnd: ++ReloadEndCount; break;
	case ESRWeaponSoundEvent::PartEquip: ++PartEquipCount; break;
	case ESRWeaponSoundEvent::PartScrap: ++PartScrapCount; break;
	case ESRWeaponSoundEvent::WeaponSwitch: ++WeaponSwitchCount; break;
	default: break;
	}
	LastEventName = EventName(Event);

	TArray<uint8> Pcm;
	int32 SampleCount = 0;
	const float Pitch = FMath::Clamp(FamilyPitch(Family) * ClassPitch(WeaponClass) * PitchScale, 0.35f, 3.0f);
	GenerateWaveform(Event, Pitch, Pcm, SampleCount);
	LastGeneratedSampleCount = SampleCount;

	UWorld* World = GetWorld();
	if (!World || !GEngine || !GEngine->UseSound() || Pcm.Num() == 0)
	{
		return;
	}

	USoundWaveProcedural* Wave = NewObject<USoundWaveProcedural>(this);
	Wave->SetSampleRate(SoundSampleRate);
	Wave->NumChannels = 1;
	Wave->Duration = static_cast<float>(SampleCount) / static_cast<float>(SoundSampleRate);
	Wave->SoundGroup = SOUNDGROUP_Default;
	Wave->bLooping = false;
	Wave->QueueAudio(Pcm.GetData(), Pcm.Num());

	ActiveWaves.Add(Wave);
	if (ActiveWaves.Num() > 16)
	{
		ActiveWaves.RemoveAt(0, ActiveWaves.Num() - 16);
	}

	const float Volume = Event == ESRWeaponSoundEvent::Fire ? 0.55f : 0.35f;
	UGameplayStatics::PlaySound2D(World, Wave, Volume, Pitch, 0.0f, nullptr, nullptr, false);
}
