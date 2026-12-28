#pragma once

#include "CoreMinimal.h"
#include "GameFramework/PlayerController.h"
#include "SRPlayerController.generated.h"

UCLASS()
class AETHERWAKEEMPIRES_API ASRPlayerController : public APlayerController
{
	GENERATED_BODY()

public:
	ASRPlayerController();

	/** Client release retry on the controller channel, which stays open when the Marine channel closes. */
	UFUNCTION(Server, Unreliable)
	void Server_StopMarineFiring(int32 FireSeq, float HoldSeconds);

protected:
	virtual void BeginPlay() override;
};
