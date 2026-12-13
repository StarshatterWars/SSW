// Copyright 2026 Betide Studio. All Rights Reserved.
#pragma once

#include "ACPTypes.h"

namespace NeoStackNativeChat
{
// Owned by a session, not by the selected view. Routine ready/completion events
// must not erase an actionable failure from a different operation.
struct FSessionFeedback
{
	EACPClientState State = EACPClientState::Disconnected;
	FText Detail;
	FText Error;
	bool bStopping = false;
	bool bTerminalFailure = false;

	void ApplyState(EACPClientState NewState, const FString& Message);
	void ApplyState(EACPClientState NewState, const FText& Message);
	void BeginWork();
	void Complete();
	void Fail(const FText& Message, bool bTerminal = false);
	bool IsConnecting() const { return State == EACPClientState::Connecting || State == EACPClientState::Initializing; }
};

struct FChatStatusContext
{
	bool bWaitingForInput = false;
	bool bLoadingHistory = false;
	bool bApplyingOption = false;
	bool bPreparingAttachments = false;
	bool bWorking = false;
	bool bSaved = false;
	bool bNeedsResume = false;
	FText Notice;
};

FText ResolveChatStatus(const FSessionFeedback& Session, const FChatStatusContext& Context);
}
