// Copyright 2026 Betide Studio. All Rights Reserved.
#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "NativeChat/NativeChatStatus.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeChatStatusTest, "NeoStack.NativeChat.Status.OperationPriority", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeChatStatusTest::RunTest(const FString&)
{
	using namespace NeoStackNativeChat;
	FSessionFeedback Session; FChatStatusContext Context;
	Session.Fail(FText::FromString(TEXT("Authentication failed")));
	Session.ApplyState(EACPClientState::Ready, FString()); Session.Complete();
	Context.Notice = FText::FromString(TEXT("Model updated"));
	TestEqual(TEXT("Completion and unrelated option status preserve the error"), ResolveChatStatus(Session, Context).ToString(), TEXT("Authentication failed"));
	Context.bWaitingForInput = true;
	TestTrue(TEXT("Pending response is actionable even after an error"), ResolveChatStatus(Session, Context).ToString().Contains(TEXT("Waiting for your response")));
	Session.Fail(FText::FromString(TEXT("Agent process failed")), true);
	TestEqual(TEXT("A terminal failure is not hidden behind a stale form"), ResolveChatStatus(Session, Context).ToString(), FString(TEXT("Agent process failed")));
	TestFalse(TEXT("Terminal failures cannot leave a connecting gate stuck"), Session.IsConnecting());
	Context.bWaitingForInput = false; Session.BeginWork(); Context.bWorking = true;
	TestTrue(TEXT("Explicit retry clears the previous failure"), Session.Error.IsEmpty() && !Session.bTerminalFailure);
	Session.ApplyState(EACPClientState::Initializing, TEXT("Waiting for sign-in"));
	TestEqual(TEXT("Authentication progress replaces generic initialization copy"), ResolveChatStatus(Session, Context).ToString(), FString(TEXT("Waiting for sign-in")));
	Session.ApplyState(EACPClientState::Prompting, FString());
	TestTrue(TEXT("Busy state wins over stale informational notices"), ResolveChatStatus(Session, Context).ToString().StartsWith(TEXT("Working")));
	Session.bStopping = true;
	TestTrue(TEXT("Cancellation is visible until completion"), ResolveChatStatus(Session, Context).ToString().StartsWith(TEXT("Stopping")));
	Session.Complete(); TestFalse(TEXT("Completion releases cancellation"), Session.bStopping);
	Session.ApplyState(EACPClientState::Prompting, TEXT("Queued tool: Read"));
	TestEqual(TEXT("Canonical queued tool detail is retained"), ResolveChatStatus(Session, Context).ToString(), TEXT("Queued tool: Read"));
	Session.ApplyState(EACPClientState::Prompting, TEXT("The answer mentions tool usage"));
	TestTrue(TEXT("Ordinary prose is not mistaken for a tool status"), ResolveChatStatus(Session, Context).ToString().StartsWith(TEXT("Working")));
	FSessionFeedback OtherSession;
	Session.Fail(FText::FromString(TEXT("One session failed")));
	TestTrue(TEXT("Background failures stay owned by their session"), OtherSession.Error.IsEmpty());
	return true;
}
#endif
