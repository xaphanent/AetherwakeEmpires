#include "Game/SRPlayerController.h"

#include "Player/SRMarineCharacter.h"

ASRPlayerController::ASRPlayerController()
{
	bShowMouseCursor = false;
	bEnableClickEvents = false;
	bEnableMouseOverEvents = false;
}

void ASRPlayerController::BeginPlay()
{
	Super::BeginPlay();

	SetInputMode(FInputModeGameOnly());
	bShowMouseCursor = false;
}

void ASRPlayerController::Server_StopMarineFiring_Implementation(int32 FireSeq, float HoldSeconds)
{
	if (ASRMarineCharacter* Marine = Cast<ASRMarineCharacter>(GetPawn()))
	{
		Marine->StopRemoteFiringFromController(FireSeq, HoldSeconds);
	}
}
