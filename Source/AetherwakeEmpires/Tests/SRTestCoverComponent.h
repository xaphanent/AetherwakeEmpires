#pragma once

#include "CoreMinimal.h"
#include "Cover/SRCoverComponent.h"
#include "SRTestCoverComponent.generated.h"

/**
 * Cover component used by the test pawn. It exposes the cover state and fault
 * injection the network tests need, so the shipped cover component keeps no
 * test-only methods or friend classes.
 */
UCLASS()
class AETHERWAKEEMPIRES_API USRTestCoverComponent : public USRCoverComponent
{
	GENERATED_BODY()

public:
	/** True once the server has accepted this cover and sent its slot back to the owner. */
	bool IsCoverConfirmedForTest() const { return bServerConfirmedCover; }
	/** True while the owner's predicted snap waits for the server's enter result. */
	bool IsAwaitingCoverConfirmationForTest() const { return bAwaitingEnterResult; }
	/** Where the server's dash stopped on a blocker. */
	FVector GetDashBlockStopForTest() const { return DashBlockStop; }
	/** True on the machine that owns this Marine, including a remote client. */
	bool IsOwnerLocallyControlledForTest() const { return IsOwnerLocallyControlled(); }
	/** True when this copy owns the authoritative cover state. */
	bool IsAuthoritativeForTest() const { return IsAuthoritative(); }
	/** Where the current scripted dash started. */
	FVector GetDashStartLocationForTest() const { return DashStartLocation; }

	/** Simulate a replicated None cover state from before the server accepted a predicted snap. */
	void InjectStaleCoverState();
	/** Server only: end the current scripted dash on the owner's reported stop point. */
	void StopDashAt(const FVector& StopPoint);

protected:
	virtual void OnCoverStateChanged(ESRCoverState NewState) override;
};
