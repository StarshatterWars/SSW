// Copyright 2026 Betide Studio. All Rights Reserved.
#include "NativeChat/NativeChatStatus.h"

#define LOCTEXT_NAMESPACE "NeoStackNativeChatStatus"
namespace NeoStackNativeChat
{
void FSessionFeedback::ApplyState(EACPClientState NewState, const FString& Message)
{
	ApplyState(NewState, FText::FromString(Message));
}
void FSessionFeedback::ApplyState(EACPClientState NewState, const FText& Message)
{
	State = NewState;
	Detail = Message;
	if (State == EACPClientState::Error) Fail(Detail.IsEmpty() ? LOCTEXT("Failed", "The agent encountered an error. Try again or check Settings.") : Detail, true);
	if (State == EACPClientState::Ready || State == EACPClientState::InSession || State == EACPClientState::Disconnected) bStopping = false;
}

void FSessionFeedback::BeginWork()
{
	Error = FText::GetEmpty(); Detail = FText::GetEmpty(); bStopping = false; bTerminalFailure = false;
}

void FSessionFeedback::Complete()
{
	State = EACPClientState::InSession; Detail = FText::GetEmpty(); bStopping = false;
}

void FSessionFeedback::Fail(const FText& Message, bool bTerminal)
{
	Error = Message.IsEmpty() ? LOCTEXT("UnknownFailure", "The request failed. Try again or check Settings.") : Message;
	bStopping = false; bTerminalFailure = bTerminal;
	if (bTerminal) State = EACPClientState::Error;
}

FText ResolveChatStatus(const FSessionFeedback& Session, const FChatStatusContext& Context)
{
	if (Session.bTerminalFailure && !Session.Error.IsEmpty()) return Session.Error;
	if (Context.bWaitingForInput) return LOCTEXT("Input", "Waiting for your response below. You can keep drafting or switch chats.");
	if (!Session.Error.IsEmpty()) return Session.Error;
	if (Context.bLoadingHistory) return LOCTEXT("History", "Loading messages… You can keep drafting or switch chats.");
	if (Session.bStopping && Context.bWorking) return LOCTEXT("Stopping", "Stopping… Waiting for the agent to finish cancelling.");
	if (Session.State == EACPClientState::Connecting) return Session.Detail.IsEmpty() ? LOCTEXT("Connecting", "Connecting to the agent…") : Session.Detail;
	if (Session.State == EACPClientState::Initializing) return Session.Detail.IsEmpty() ? LOCTEXT("Initializing", "Preparing the agent and its available tools…") : Session.Detail;
	if (Context.bApplyingOption) return LOCTEXT("Option", "Waiting for the agent to confirm the setting…");
	if (Context.bPreparingAttachments) return LOCTEXT("Attachments", "Preparing attachments… Your draft is kept until sending succeeds.");
	if (Context.bWorking)
	{
		if (NeoStackAgentStateText::IsToolActivityMessage(Session.Detail.ToString()) || NeoStackAgentStateText::IsQueuedToolMessage(Session.Detail.ToString())) return Session.Detail;
		return LOCTEXT("Working", "Working… You can keep drafting or switch chats.");
	}
	if (!Context.Notice.IsEmpty()) return Context.Notice;
	if (Context.bSaved) return LOCTEXT("Saved", "Saved conversation. Resume to reconnect; your draft will be kept.");
	if (Context.bNeedsResume) return LOCTEXT("Disconnected", "The agent is disconnected. Resume to reconnect; your draft will be kept.");
	return FText::GetEmpty();
}
}
#undef LOCTEXT_NAMESPACE
