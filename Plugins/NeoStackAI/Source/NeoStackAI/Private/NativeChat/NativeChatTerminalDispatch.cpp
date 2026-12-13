// Copyright 2026 Betide Studio. All Rights Reserved.
#include "NativeChat/NativeChatTerminalDispatch.h"
#include "Misc/ScopeLock.h"

FTerminalDispatchState::FTerminalDispatchState(FString InId,FOnTerminalOutput& Output,FOnTerminalExit& Exit,FTSTicker& InTicker)
	:Id(MoveTemp(InId)),OutputDelegate(Output),ExitDelegate(Exit),Ticker(InTicker){}
void FTerminalDispatchState::Schedule()
{
	if(bScheduled)return;bScheduled=true;
	Handle=Ticker.AddTicker(FTickerDelegate::CreateLambda([State=AsShared()](float Delta){return State->Deliver(Delta);}));
}
bool FTerminalDispatchState::Output(TConstArrayView<uint8> Bytes)
{
	FScopeLock Guard(&Lock);if(!bActive || bOverflow)return false;
	if(Bytes.Num()>MaxQueuedBytes-Pending.Num()) {Pending.Reset();ExitCode=-2;bOverflow=true;Schedule();return false;}
	Pending.Append(Bytes.GetData(),Bytes.Num());if(Pending.Num())Schedule();return true;
}
void FTerminalDispatchState::Exit(int32 Code)
{
	FScopeLock Guard(&Lock);if(!bActive)return;if(!bOverflow)ExitCode=Code;Schedule();
}
bool FTerminalDispatchState::Deliver(float)
{
	TArray<uint8> Bytes;TOptional<int32> Code;bool bAgain=false;
	{
		FScopeLock Guard(&Lock);if(!bActive){bScheduled=false;return false;}
		const int32 Count=FMath::Min(Pending.Num(),MaxDeliveryBytes);Bytes.Append(Pending.GetData(),Count);Pending.RemoveAt(0,Count,EAllowShrinking::No);
		bAgain=Pending.Num()>0;
		if(!bAgain){Code=ExitCode;ExitCode.Reset();bScheduled=false;Handle.Reset();}
	}
	if(Bytes.Num())OutputDelegate.Broadcast(Id,FBase64::Encode(Bytes.GetData(),Bytes.Num()));
	if(Code.IsSet())ExitDelegate.Broadcast(Id,Code.GetValue());return bAgain;
}
void FTerminalDispatchState::Deactivate()
{
	FTSTicker::FDelegateHandle Removed;
	{FScopeLock Guard(&Lock);bActive=false;Pending.Reset();ExitCode.Reset();Removed=Handle;Handle.Reset();bScheduled=false;}
	FTSTicker::RemoveTicker(Removed);
}
