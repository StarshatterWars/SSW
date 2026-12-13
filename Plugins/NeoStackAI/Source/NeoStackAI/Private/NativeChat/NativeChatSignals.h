// Copyright 2026 Betide Studio. All Rights Reserved.
#pragma once
#include "CoreMinimal.h"
#include "NativeChat/NativeChatStyle.h"

namespace NeoStackNativeChat
{
// What a chat row says about a chat the user is not looking at.
enum class ENativeSessionSignal : uint8 { None, Attention, Error, Connecting, Working, Finished };
struct FNativeSessionSignalState
{
	bool bAttention = false, bError = false, bConnecting = false, bBusy = false, bFinished = false;
};
// A chat waiting on the user outranks everything; "finished" is only what is left
// once nothing is running, so a new prompt in that chat replaces it.
inline ENativeSessionSignal ResolveNativeSessionSignal(const FNativeSessionSignalState& State)
{
	if (State.bAttention) return ENativeSessionSignal::Attention;
	if (State.bError) return ENativeSessionSignal::Error;
	if (State.bConnecting) return ENativeSessionSignal::Connecting;
	if (State.bBusy) return ENativeSessionSignal::Working;
	return State.bFinished ? ENativeSessionSignal::Finished : ENativeSessionSignal::None;
}
inline FLinearColor NativeSessionSignalColor(ENativeSessionSignal Signal)
{
	switch (Signal)
	{
	case ENativeSessionSignal::Attention: case ENativeSessionSignal::Connecting: return FNativeChatStyle::Attention();
	case ENativeSessionSignal::Error: return FNativeChatStyle::Reject();
	case ENativeSessionSignal::Working: return FNativeChatStyle::Working();
	case ENativeSessionSignal::Finished: return FNativeChatStyle::Allow();
	default: return FNativeChatStyle::Neutral();
	}
}

// ACP permission option kinds: allow_once, allow_always, reject_once, reject_always.
// An adapter's own kind stays neutral rather than being guessed from its label.
enum class ENativePermissionTone : uint8 { Neutral, Allow, Reject };
inline ENativePermissionTone NativePermissionTone(const FString& Kind)
{
	if (Kind == TEXT("allow_once") || Kind == TEXT("allow_always")) return ENativePermissionTone::Allow;
	if (Kind == TEXT("reject_once") || Kind == TEXT("reject_always")) return ENativePermissionTone::Reject;
	return ENativePermissionTone::Neutral;
}
// Leaving plan mode is an approval to start work, not a risky tool call.
inline bool IsNativePlanReadyRequest(const FString& ToolCallId, const FString& Title)
{
	return ToolCallId.Contains(TEXT("exitplanmode"), ESearchCase::IgnoreCase)
		|| Title.Contains(TEXT("ready to code"), ESearchCase::IgnoreCase) || Title.Contains(TEXT("exit plan"), ESearchCase::IgnoreCase);
}
}
