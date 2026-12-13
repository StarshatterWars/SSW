// Copyright 2026 Betide Studio. All Rights Reserved.
#pragma once
#include "CoreMinimal.h"
#include "Containers/Ticker.h"
#include "TerminalManager.h"

// Reader-to-game-thread delivery owns its state, never the reader runnable.
// A single removable ticker bounds queued output and is canceled before unload.
struct FTerminalDispatchState : TSharedFromThis<FTerminalDispatchState,ESPMode::ThreadSafe>
{
	static constexpr int32 MaxQueuedBytes=1024*1024, MaxDeliveryBytes=64*1024;
	FTerminalDispatchState(FString Id,FOnTerminalOutput& Output,FOnTerminalExit& Exit,FTSTicker& Ticker=FTSTicker::GetCoreTicker());
	bool Output(TConstArrayView<uint8> Bytes);
	void Exit(int32 Code);
	void Deactivate();
private:
	FCriticalSection Lock;
	FString Id;
	FOnTerminalOutput& OutputDelegate;
	FOnTerminalExit& ExitDelegate;
	FTSTicker& Ticker;
	FTSTicker::FDelegateHandle Handle;
	TArray<uint8> Pending;
	TOptional<int32> ExitCode;
	bool bActive=true,bScheduled=false,bOverflow=false;
	void Schedule();
	bool Deliver(float);
};
