// Copyright 2026 Betide Studio. All Rights Reserved.
#if WITH_DEV_AUTOMATION_TESTS
#include "NativeChat/NativeChatSmoke.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeChatSmokeReadinessTest, "NeoStack.NativeChat.Smoke.ReadinessAndOneShot",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeChatSmokeReadinessTest::RunTest(const FString&)
{
	using namespace NeoStackNativeChat;
	FNativeChatSmokeRun Run;
	const FString Id = TEXT("diagnostic-only"), Prompt = FNativeChatSmokeRun::Prompt();
	Run.Start(Id, 10.0);
	TestEqual(TEXT("A connecting session waits instead of claiming to send"), Run.Poll(Id, true, Prompt, false, false, 11.0), ESmokeStep::Waiting);
	TestTrue(TEXT("Waiting retains its finite UI-wake obligation"), Run.IsActive());
	TestEqual(TEXT("Readiness allows the exact diagnostic prompt once"), Run.Poll(Id, true, Prompt, true, false, 12.0), ESmokeStep::Send);
	Run.RecordSend(true);
	TestEqual(TEXT("An accepted prompt is observed without sending a second time"), Run.Poll(Id, true, TEXT(""), true, false, 13.0), ESmokeStep::Observe);
	TestEqual(TEXT("A user can draft after the diagnostic was sent without another automatic send"), Run.Poll(Id, true, TEXT("My next task"), true, false, 14.0), ESmokeStep::Observe);
	TestEqual(TEXT("Observation expires even when no provider event arrives"), Run.Poll(Id, true, TEXT(""), false, false, 130.0), ESmokeStep::TimedOut);
	TestFalse(TEXT("Timeout releases the wake obligation"), Run.IsActive());
	Run.Start(Id, 20.0);
	TestEqual(TEXT("Editing the diagnostic draft cancels automatic sending"), Run.Poll(Id, true, TEXT("A real user draft"), true, false, 21.0), ESmokeStep::Cancelled);
	TestFalse(TEXT("A changed draft is never retried automatically"), Run.IsActive());
	Run.Start(Id, 30.0);
	TestEqual(TEXT("Changing chats cancels the diagnostic"), Run.Poll(TEXT("another-chat"), true, Prompt, true, false, 31.0), ESmokeStep::Cancelled);
	Run.Start(Id, 40.0);
	TestEqual(TEXT("A closed session cannot send a diagnostic"), Run.Poll(Id, false, Prompt, true, false, 41.0), ESmokeStep::Cancelled);
	Run.Start(Id, 50.0);
	TestEqual(TEXT("A connection error stops the wait"), Run.Poll(Id, true, Prompt, false, true, 51.0), ESmokeStep::Failed);
	Run.Start(Id, 60.0);
	TestEqual(TEXT("An unready connection also has a deadline"), Run.Poll(Id, true, Prompt, false, false, 180.0), ESmokeStep::TimedOut);
	Run.Start(Id, 200.0);
	Run.Poll(Id, true, Prompt, true, false, 201.0); Run.RecordSend(false);
	TestEqual(TEXT("A rejected send is not automatically repeated"), Run.Poll(Id, true, Prompt, true, false, 202.0), ESmokeStep::Inactive);
	return true;
}
#endif
