// Copyright 2026 Betide Studio. All Rights Reserved.
#if WITH_DEV_AUTOMATION_TESTS
#include "NativeChat/NativeChatLoadedSearch.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include <atomic>
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLoadedSearchCaptureTest, "NeoStack.NativeChat.Search.Capture",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FLoadedSearchCaptureTest::RunTest(const FString&)
{
	using namespace NeoStackNativeChat;
	FTranscriptDocument Document;
	FACPChatMessage Message;
	FACPContentBlock Block; Block.Text = FString::ChrN(SearchCharacterLimit + 64, TEXT('x'));
	Message.ContentBlocks.Add(MoveTemp(Block));
	Document.UpdateMessage(Message, 1);
	FLoadedSearchCapture Capture; Capture.Begin({Message.MessageId});
	int32 Steps = 0, Last = 0;
	while (!Capture.Advance(Document) && ++Steps < 200)
	{
		TestTrue(TEXT("Each capture tick copies at most32Ki characters"), Capture.CopiedCharacters() - Last <= 32*1024);
		Last = Capture.CopiedCharacters();
	}
	TestTrue(TEXT("Capture completes within finite steps"), Steps < 200);
	TestEqual(TEXT("Character cap enforced"), Capture.CopiedCharacters(), SearchCharacterLimit);
	TestTrue(TEXT("Partial loaded search is disclosed"), Capture.IsLimited());
	// Test owns the old payload explicitly; production hands it to retirement.
	auto PreviousCapture = Capture.TakeChunks();
	Capture.Begin({Message.MessageId}); Capture.Advance(Document);
	Document.UpdateMessage(Message, 2);
	TestTrue(TEXT("Replacement terminates capture"), Capture.Advance(Document));
	TestTrue(TEXT("Replacement is not reported as complete search"), Capture.HasChanged());
	return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLoadedSearchMatchesTest, "NeoStack.NativeChat.Search.Matches",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FLoadedSearchMatchesTest::RunTest(const FString&)
{
	using namespace NeoStackNativeChat;
	const FGuid Id = FGuid::NewGuid();
	TArray<FLoadedSearchChunk> Chunks;
	Chunks.Add({Id, 5, 2, 0, TEXT("tool arguMENT ")});
	Chunks.Add({Id, 5, 2, 14, TEXT("result")});
	auto Found = SearchLoadedChunks(Chunks, TEXT("ment result"), [] { return false; });
	TestEqual(TEXT("Match spans capture slices"), Found.Matches.Num(), 1);
	if (!Found.Matches.IsEmpty())
	{
		TestEqual(TEXT("Exact original offset retained"), Found.Matches[0].Offset, 9);
		TestEqual(TEXT("Tool part retained"), Found.Matches[0].PartIndex, 2);
	}
	Chunks[1].PartIndex = 3;
	TestTrue(TEXT("Matches cannot cross independent parts"), SearchLoadedChunks(Chunks, TEXT("ment result"), [] { return false; }).Matches.IsEmpty());
	Chunks = {{Id, 8, 0, 0, FString::ChrN(1000, TEXT('a'))}};
	Found = SearchLoadedChunks(Chunks, TEXT("a"), [] { return false; });
	TestEqual(TEXT("Result cap"), Found.Matches.Num(), SearchResultLimit);
	TestTrue(TEXT("Result cap disclosed"), Found.bLimited);
	TestTrue(TEXT("Cancelled scan discards results"), SearchLoadedChunks(Chunks, TEXT("a"), [] { return true; }).Matches.IsEmpty());
	Chunks = {{Id, 9, 0, 0, TEXT("Unicode: e\u0301 \u03b1\u03b2")}};
	TestEqual(TEXT("Combining text exact match"), SearchLoadedChunks(Chunks, TEXT("e\u0301"), [] { return false; }).Matches.Num(), 1);
	// Non-overlapping matching must not depend on the capture slice boundaries.
	for (const FString Text : {FString(TEXT("aaaaa")), FString(TEXT("aaaaaaa")), FString(TEXT("xAbCabCabcx")), FString(TEXT("e\u0301e\u0301e\u0301"))})
	{
		const FString Query = Text.StartsWith(TEXT("x")) ? TEXT("abc") : Text.StartsWith(TEXT("e")) ? TEXT("e\u0301") : TEXT("aaa");
		const auto Oracle = SearchLoadedChunks({{Id, 12, 0, 0, Text}}, Query, [] { return false; });
		for (int32 Split = 1; Split < Text.Len(); ++Split)
		{
			const auto SplitResult = SearchLoadedChunks({{Id, 12, 0, 0, Text.Left(Split)}, {Id, 12, 0, Split, Text.Mid(Split)}}, Query, [] { return false; });
			TestEqual(TEXT("Every split retains oracle count"), SplitResult.Matches.Num(), Oracle.Matches.Num());
			for (int32 Index = 0; Index < FMath::Min(SplitResult.Matches.Num(), Oracle.Matches.Num()); ++Index)
				TestEqual(TEXT("Every split retains exact oracle offset"), SplitResult.Matches[Index].Offset, Oracle.Matches[Index].Offset);
		}
		TArray<FLoadedSearchChunk> Singles;
		for (int32 Index = 0; Index < Text.Len(); ++Index) Singles.Add({Id, 12, 0, Index, Text.Mid(Index, 1)});
		const auto SingleResult = SearchLoadedChunks(Singles, Query, [] { return false; });
		TestEqual(TEXT("Single-character slices retain count"), SingleResult.Matches.Num(), Oracle.Matches.Num());
		for (int32 Index = 0; Index < FMath::Min(SingleResult.Matches.Num(), Oracle.Matches.Num()); ++Index)
			TestEqual(TEXT("Single-character slices retain exact offsets"), SingleResult.Matches[Index].Offset, Oracle.Matches[Index].Offset);
	}
	return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLoadedSearchRetirementTest, "NeoStack.NativeChat.Search.Retirement",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FLoadedSearchRetirementTest::RunTest(const FString&)
{
	using namespace NeoStackNativeChat;
	FNativeChatBackgroundJobs Jobs;
	FLoadedSearchRetirement Retirement(Jobs);
	std::atomic<bool> Release{false}, Started{false};
	ON_SCOPE_EXIT { Release.store(true); Jobs.Shutdown(); Retirement.Shutdown(); };
	if (!TestTrue(TEXT("Isolated pool starts"), Jobs.Start(1, 1))) return false;
	FBackgroundJobScope Scope;
	auto Original = Jobs.Submit<FLoadedSearchResult>(Scope, [&Release, &Started](const FBackgroundJobCancellation& Cancel)
	{
		Started.store(true);
		while (!Release.load() && !Cancel.IsCancelled()) FPlatformProcess::Sleep(0.001f);
		return FLoadedSearchResult();
	});
	const double StartDeadline = FPlatformTime::Seconds() + 3;
	while (!Started.load() && FPlatformTime::Seconds() < StartDeadline) FPlatformProcess::Sleep(0.001f);
	if (!TestTrue(TEXT("Owned blocker entered"), Started.load())) return false;
	TestTrue(TEXT("First admission"), Retirement.Acquire());
	TestTrue(TEXT("Second admission"), Retirement.Acquire());
	TestFalse(TEXT("Retiring payloads count against admission"), Retirement.Acquire());
	auto Waiting = MakeShared<FLoadedSearchPayload, ESPMode::ThreadSafe>();
	Waiting->Chunks.Add({FGuid::NewGuid(), 1, 0, 0, FString::ChrN(128 * 1024, TEXT('w'))});
	auto Rejected = MakeShared<FLoadedSearchPayload, ESPMode::ThreadSafe>();
	Rejected->Chunks.Add({FGuid::NewGuid(), 1, 0, 0, FString::ChrN(128 * 1024, TEXT('r'))});
	Retirement.Retire(Waiting, MoveTemp(Original));
	Retirement.Retire(Rejected, {});
	Retirement.Tick(); Retirement.Tick();
	TestEqual(TEXT("Busy original and rejected disposal retain envelopes"), Retirement.Pending(), 2);
	TestEqual(TEXT("Pool refusal preserves source allocation"), Rejected->Chunks.Num(), 1);
	TestEqual(TEXT("Pending original preserves source allocation"), Waiting->Chunks.Num(), 1);
	Scope.Cancel(); Release.store(true);
	const double DrainDeadline = FPlatformTime::Seconds() + 5;
	while (Retirement.Pending() && FPlatformTime::Seconds() < DrainDeadline)
	{
		Retirement.Tick(); FPlatformProcess::Sleep(0.001f);
	}
	TestEqual(TEXT("Cancellation and pool rejection drain after worker release"), Retirement.Pending(), 0);
	if (!Retirement.Pending())
	{
		TestTrue(TEXT("Disposal workers emptied both payloads"), Waiting->Chunks.IsEmpty() && Rejected->Chunks.IsEmpty());
		TestEqual(TEXT("Admission credits restored"), Retirement.Slots(), 0);
	}
	Jobs.Shutdown(); Retirement.Shutdown();
	TestFalse(TEXT("Closed retirement cannot admit work"), Retirement.Acquire());
	return true;
}
#endif
