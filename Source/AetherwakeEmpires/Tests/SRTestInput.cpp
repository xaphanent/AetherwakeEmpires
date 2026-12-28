#include "Tests/SRTestInput.h"

#include "GameFramework/PlayerController.h"
#include "GenericPlatform/GenericPlatformInputDeviceMapper.h"
#include "InputKeyEventArgs.h"
#include "AetherwakeEmpires.h"

void SRTestInput::SendKey(APlayerController* PC, const FKey& Key, bool bDown)
{
	if (!PC || !Key.IsValid())
	{
		return;
	}

	const FPlatformUserId UserId = PC->GetPlatformUserId();
	const FInputDeviceId PrimaryDevice = IPlatformInputDeviceMapper::Get().GetPrimaryInputDeviceForUser(UserId);
	FInputDeviceId DeviceId = PrimaryDevice;
	if (!DeviceId.IsValid())
	{
		DeviceId = IPlatformInputDeviceMapper::Get().GetDefaultInputDevice();
	}

	// A simulated event goes through the same PlayerController path as a keyboard. Amount
	// 1 on a press, or the key reaches the bindings with value 0 and drives nothing.
	const bool bKeyDownBefore = PC->IsInputKeyDown(Key);
	UE_LOG(LogAetherwakeEmpires, Warning,
		TEXT("[SRInput] SendKey PC=%s key=%s down=%d userValid=%d primaryDeviceValid=%d deviceValid=%d keyDownBefore=%d local=%d playerInput=%d"),
		*PC->GetName(), *Key.GetFName().ToString(), bDown ? 1 : 0, UserId.IsValid() ? 1 : 0,
		PrimaryDevice.IsValid() ? 1 : 0, DeviceId.IsValid() ? 1 : 0, bKeyDownBefore ? 1 : 0,
		PC->IsLocalController() ? 1 : 0, PC->PlayerInput ? 1 : 0);
	const bool bInputKeyResult = PC->InputKey(FInputKeyEventArgs::CreateSimulated(Key,
		bDown ? EInputEvent::IE_Pressed : EInputEvent::IE_Released, bDown ? 1.0f : 0.0f, 1, DeviceId));
	UE_LOG(LogAetherwakeEmpires, Warning,
		TEXT("[SRInput] SendKey done PC=%s key=%s down=%d accepted=%d keyDownAfter=%d"),
		*PC->GetName(), *Key.GetFName().ToString(), bDown ? 1 : 0, bInputKeyResult ? 1 : 0,
		PC->IsInputKeyDown(Key) ? 1 : 0);
}
