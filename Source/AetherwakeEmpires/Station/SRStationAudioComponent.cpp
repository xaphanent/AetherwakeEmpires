#include "Station/SRStationAudioComponent.h"

#include "Engine/Engine.h"
#include "Kismet/GameplayStatics.h"
#include "Sound/SoundWaveProcedural.h"

namespace
{
	constexpr int32 SoundSampleRate = 22050;

	const TCHAR* EventName(ESRStationSoundEvent Event)
	{
		switch (Event)
		{
		case ESRStationSoundEvent::AirlockDoorOpen: return TEXT("AirlockDoorOpen");
		case ESRStationSoundEvent::AirlockDoorClose: return TEXT("AirlockDoorClose");
		default: return TEXT("Unknown");
		}
	}

	void GenerateWaveform(ESRStationSoundEvent Event, TArray<uint8>& OutBytes, int32& OutSamples)
	{
		const bool bOpening = Event == ESRStationSoundEvent::AirlockDoorOpen;
		const float Seconds = bOpening ? 0.45f : 0.40f;
		OutSamples = FMath::Max(64, FMath::RoundToInt(Seconds * SoundSampleRate));
		OutBytes.SetNumUninitialized(OutSamples * sizeof(int16));
		int16* Pcm = reinterpret_cast<int16*>(OutBytes.GetData());
		FRandomStream Noise(static_cast<int32>(Event) * 7919 + 4242);

		for (int32 i = 0; i < OutSamples; ++i)
		{
			const float T = static_cast<float>(i) / static_cast<float>(SoundSampleRate);
			const float Alpha = static_cast<float>(i) / static_cast<float>(FMath::Max(1, OutSamples - 1));
			const float Envelope = FMath::Pow(FMath::Max(0.0f, 1.0f - Alpha), 1.2f);
			float Sample = 0.0f;

			if (bOpening)
			{
				// Clunk at the start, then a rising servo slide and a light hiss.
				const float Thump = FMath::Sin(2.0f * PI * 72.0f * T) * FMath::Exp(-T * 12.0f) * 0.55f;
				const float ServoFreq = 170.0f + 210.0f * Alpha;
				const float Servo = FMath::Sin(2.0f * PI * ServoFreq * T) * 0.28f * (0.3f + 0.7f * Alpha);
				const float Slide = Noise.FRandRange(-1.0f, 1.0f) * 0.18f * Envelope;
				Sample = Thump + Servo * Envelope + Slide;
			}
			else
			{
				// Falling servo slide, then a heavy thud as the leaves seat.
				const float ServoFreq = 360.0f - 190.0f * Alpha;
				const float Servo = FMath::Sin(2.0f * PI * ServoFreq * T) * 0.25f * (1.0f - 0.5f * Alpha) * Envelope;
				const float T2 = FMath::Max(0.0f, T - Seconds * 0.72f);
				const float Thud = FMath::Sin(2.0f * PI * 58.0f * T2) * FMath::Exp(-T2 * 18.0f) * 0.75f;
				const float Clunk = Noise.FRandRange(-1.0f, 1.0f) * FMath::Exp(-T2 * 35.0f) * 0.35f;
				Sample = Servo + Thud + Clunk;
			}

			Pcm[i] = static_cast<int16>(FMath::Clamp(Sample, -1.0f, 1.0f) * 22000.0f);
		}
	}
}

USRStationAudioComponent::USRStationAudioComponent()
{
	PrimaryComponentTick.bCanEverTick = false;
}

int32 USRStationAudioComponent::GetTotalEventCount() const
{
	return AirlockDoorOpenCount + AirlockDoorCloseCount;
}

void USRStationAudioComponent::PlayEvent(ESRStationSoundEvent Event)
{
	switch (Event)
	{
	case ESRStationSoundEvent::AirlockDoorOpen: ++AirlockDoorOpenCount; break;
	case ESRStationSoundEvent::AirlockDoorClose: ++AirlockDoorCloseCount; break;
	default: break;
	}
	LastEventName = EventName(Event);

	TArray<uint8> Pcm;
	int32 SampleCount = 0;
	GenerateWaveform(Event, Pcm, SampleCount);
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

	const float Volume = Event == ESRStationSoundEvent::AirlockDoorOpen ? 0.50f : 0.55f;
	UGameplayStatics::PlaySound2D(World, Wave, Volume, 1.0f, 0.0f, nullptr, nullptr, false);
}
