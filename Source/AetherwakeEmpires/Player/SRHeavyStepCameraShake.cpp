#include "Player/SRHeavyStepCameraShake.h"

USRHeavyStepCameraShake::USRHeavyStepCameraShake()
{
	OscillationDuration = 0.16f;
	OscillationBlendInTime = 0.012f;
	OscillationBlendOutTime = 0.12f;

	RotOscillation.Pitch.Amplitude = 0.10f;
	RotOscillation.Pitch.Frequency = 16.0f;
	RotOscillation.Pitch.InitialOffset = EOO_OffsetZero;

	RotOscillation.Yaw.Amplitude = 0.035f;
	RotOscillation.Yaw.Frequency = 14.0f;
	RotOscillation.Yaw.InitialOffset = EOO_OffsetZero;

	RotOscillation.Roll.Amplitude = 0.07f;
	RotOscillation.Roll.Frequency = 15.0f;
	RotOscillation.Roll.InitialOffset = EOO_OffsetZero;

	LocOscillation.Z.Amplitude = 0.55f;
	LocOscillation.Z.Frequency = 18.0f;
	LocOscillation.Z.InitialOffset = EOO_OffsetZero;
}
