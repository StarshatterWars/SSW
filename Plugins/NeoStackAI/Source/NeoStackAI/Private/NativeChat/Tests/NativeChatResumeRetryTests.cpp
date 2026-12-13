// Copyright 2026 Betide Studio. All Rights Reserved.
#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "AgentService.h"
#include "AgentRuntime/AgentRuntimeService.h"
#include "ACPSessionManager.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeChatResumeRetryTest, "NeoStack.NativeChat.ResumeImmediateFailureRetry",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeChatResumeRetryTest::RunTest(const FString&)
{
	// Exercise the production loading transition against an isolated session
	// manager. The injected attach callback never opens a store or a provider.
	FACPSessionManager Sessions;
	const FString Id = TEXT("native-resume-retry-fixture");
	FACPActiveSession Cached;
	Cached.Metadata.SessionId = Id;
	Cached.Metadata.AgentName = TEXT("fixture-agent");
	FACPChatMessage Message;
	FACPContentBlock Text; Text.Text = TEXT("Cached history must survive failed resume.");
	Message.ContentBlocks.Add(MoveTemp(Text));
	const FGuid MessageId = Message.MessageId;
	Cached.Messages.Add(MoveTemp(Message));
	Sessions.ActiveSessions.Add(Id, MoveTemp(Cached));
	int32 AttachAttempts = 0;
	TestFalse(TEXT("Cached row alone does not pretend the provider is running"),
		FAgentService::ShouldSelectActiveSession(*Sessions.GetActiveSession(Id), false));

	const auto Failed = FAgentService::RunResumeAttempt(Sessions, Id, [&]
	{
		++AttachAttempts;
		TestTrue(TEXT("Loading is set before calling the provider"), Sessions.GetActiveSession(Id)->bIsLoadingHistory);
		FNeoStackAgentRuntimeResumeResult Result;
		Result.Error = TEXT("Injected transport connection failure");
		// Even an inconsistent failed-provider result must not strand loading.
		Result.bLoading = true;
		return Result;
	});
	TestFalse(TEXT("Immediate provider failure is returned"), Failed.bStarted);
	TestFalse(TEXT("Failure result is not still loading"), Failed.bLoading);
	TestEqual(TEXT("Provider error is preserved"), Failed.Error, FString(TEXT("Injected transport connection failure")));
	TestFalse(TEXT("Failure clears the active row's loading flag"), Sessions.GetActiveSession(Id)->bIsLoadingHistory);
	TestFalse(TEXT("Failed row takes the attach path on retry"),
		FAgentService::ShouldSelectActiveSession(*Sessions.GetActiveSession(Id), false));
	TestEqual(TEXT("Failure preserves cached message identity"), Sessions.GetActiveSession(Id)->Messages[0].MessageId, MessageId);
	TestEqual(TEXT("Failure preserves exact cached text"), Sessions.GetActiveSession(Id)->Messages[0].ContentBlocks[0].Text,
		FString(TEXT("Cached history must survive failed resume.")));

	const auto Retried = FAgentService::RunResumeAttempt(Sessions, Id, [&]
	{
		++AttachAttempts;
		FNeoStackAgentRuntimeResumeResult Result;
		Result.bStarted = Result.bLoading = true;
		return Result;
	});
	TestEqual(TEXT("Retry actually invokes the runtime again"), AttachAttempts, 2);
	TestTrue(TEXT("Successful pending retry reports loading"), Retried.bStarted && Retried.bLoading);
	TestTrue(TEXT("Selecting during replay does not start a duplicate resume"),
		FAgentService::ShouldSelectActiveSession(*Sessions.GetActiveSession(Id), false));
	Sessions.SetSessionLoadingHistory(Id, false);
	TestTrue(TEXT("Existing runtime still being initialized is reused"),
		FAgentService::ShouldSelectActiveSession(*Sessions.GetActiveSession(Id), true));
	Sessions.SetSessionConnected(Id, true);
	TestTrue(TEXT("Connected session only needs selection"),
		FAgentService::ShouldSelectActiveSession(*Sessions.GetActiveSession(Id), false));

	const auto Attached = FAgentService::RunResumeAttempt(Sessions, Id, [&]
	{
		FNeoStackAgentRuntimeResumeResult Result; Result.bStarted = true;
		return Result; // Gateway attachment can complete without replay.
	});
	TestFalse(TEXT("Synchronous successful attachment clears loading"), Attached.bLoading);
	TestFalse(TEXT("Synchronous successful row is not stranded loading"), Sessions.GetActiveSession(Id)->bIsLoadingHistory);
	const auto CompletedInline = FAgentService::RunResumeAttempt(Sessions, Id, [&]
	{
		Sessions.SetSessionLoadingHistory(Id, false); // The runtime response completed inline.
		FNeoStackAgentRuntimeResumeResult Result; Result.bStarted = Result.bLoading = true;
		return Result; // A facade's pending result must not override its completion callback.
	});
	TestFalse(TEXT("Inline completion is reflected in the returned loading state"), CompletedInline.bLoading);
	TestFalse(TEXT("Inline completion is not overwritten by the pending facade result"), Sessions.GetActiveSession(Id)->bIsLoadingHistory);
	FAgentService::RunResumeAttempt(Sessions, Id, [&]
	{
		Sessions.ActiveSessions.Remove(Id);
		return FNeoStackAgentRuntimeResumeResult();
	});
	TestNull(TEXT("Provider callback removal does not resurrect the session"), Sessions.GetActiveSession(Id));
	return true;
}
#endif
