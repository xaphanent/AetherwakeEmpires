#pragma once

#include "CoreMinimal.h"

class APlayerController;

/** Real key input for the test harnesses, so each one cannot drift from the others. */
namespace SRTestInput
{
	/**
	 * Send one key event through the PlayerController, the same path a keyboard uses.
	 * InputKey drops events from a device that is not mapped to the player's platform
	 * user, so the event uses the device the player owns.
	 */
	void SendKey(APlayerController* PC, const FKey& Key, bool bDown);
}
