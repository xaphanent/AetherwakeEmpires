#include "Weapons/SRFireCameraShake.h"

USRFireCameraShake::USRFireCameraShake()
{
	OscillationDuration = 0.11f;
	OscillationBlendInTime = 0.02f;
	OscillationBlendOutTime = 0.08f;

	RotOscillation.Pitch.Amplitude = 0.35f;
	RotOscillation.Pitch.Frequency = 45.0f;
	RotOscillation.Pitch.InitialOffset = EOO_OffsetZero;

	RotOscillation.Yaw.Amplitude = 0.18f;
	RotOscillation.Yaw.Frequency = 35.0f;
	RotOscillation.Yaw.InitialOffset = EOO_OffsetZero;

	LocOscillation.Z.Amplitude = 0.35f;
	LocOscillation.Z.Frequency = 40.0f;
	LocOscillation.Z.InitialOffset = EOO_OffsetZero;

	FOVOscillation.Amplitude = 0.3f;
	FOVOscillation.Frequency = 30.0f;
}
