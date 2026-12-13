// Copyright 2026 Betide Studio. All Rights Reserved.
#include "NativeChat/NativeChatSessionActions.h"
#include "ACPSessionManager.h"
#include "AgentRuntime/AgentRuntimeService.h"

#define LOCTEXT_NAMESPACE "NeoStack.NativeChatSessionActions"

namespace NeoStackNativeChat
{
bool CloseNativeSession(const FString& SessionId, TFunction<void(bool, const FString&)> Completion, FString& Error)
{
	check(IsInGameThread());
	auto& Sessions=FACPSessionManager::Get();
	const FACPActiveSession* Session=Sessions.GetActiveSession(SessionId);
	if (!Session) { Error=LOCTEXT("ThisChatIsAlreadyClosed972434", "This chat is already closed.").ToString(); return false; }
	if (!Sessions.RequestCloseSession(SessionId, MoveTemp(Completion), Error)) return false;
	FNeoStackAgentRuntimeService::Get().CloseSession(SessionId);
	return true;
}
}

#undef LOCTEXT_NAMESPACE
