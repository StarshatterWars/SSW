// Copyright 2026 Betide Studio. All Rights Reserved.
#include "NativeChat/NativeChatPreview.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Framework/Application/SlateApplication.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeChatHistoryCompletionTest,
	"NeoStack.NativeChat.History.CompletionIsolation",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeChatHistoryCompletionTest::RunTest(const FString& Parameters)
{
	if (!FSlateApplication::IsInitialized())
	{
		AddError(TEXT("An editor with Slate is required; no rendered window is needed."));
		return false;
	}
	const auto Result = NeoStackNativeChat::ExerciseHistoryCompletionsForTest();
	TestTrue(TEXT("Rejected chat A cannot mark selected chat B as failed"), Result.bOldSessionIgnored);
	TestTrue(TEXT("Rejected older page generation cannot mark its newer request as failed"), Result.bOldPageGenerationIgnored);
	TestTrue(TEXT("Rejected previous search cannot mark the current session list as failed"), Result.bOldQueryGenerationIgnored);
	TestTrue(TEXT("Current page rejection remains visible and recoverable"), Result.bCurrentPageRejectionVisible);
	TestTrue(TEXT("Current list rejection remains visible and recoverable"), Result.bCurrentQueryRejectionVisible);
	TestTrue(TEXT("Successful page retry clears the error flag and notice"), Result.bSuccessfulPageClearsFailure);
	TestTrue(TEXT("Successful list retry clears its error and installs sessions"), Result.bSuccessfulQueryClearsFailure);
	TestTrue(TEXT("Recovered page installs its owned message in the transcript"), Result.bRecoveredMessageInstalled);
	TestTrue(TEXT("TickHistory consumes both futures"), Result.bFuturesConsumed);
	return true;
}
#endif
