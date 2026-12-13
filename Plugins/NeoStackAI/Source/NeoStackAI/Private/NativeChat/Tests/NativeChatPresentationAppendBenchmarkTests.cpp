// Copyright 2026 Betide Studio. All Rights Reserved.
#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "ACPSessionManager.h"
#include "NativeChat/NativeChatPresentation.h"
#include "NativeChat/NativeChatStaging.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeChatPresentationAppendBenchmarkTest,
	"NeoStack.NativeChat.Presentation.SessionAppendBenchmark",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeChatPresentationAppendBenchmarkTest::RunTest(const FString&)
{
	using namespace NeoStackNativeChat;
	// The baseline is the revision-aware document path plus a full presentation
	// Rebuild. Both modes use the actual isolated session mutation/read API. No
	// rendering, provider, disk, or user sessions are used.
	FACPSessionManager Manager;
	const FString SessionId = TEXT("native-presentation-append-fixture");
	FACPActiveSession Session; Session.Metadata.SessionId = SessionId; Session.bIsLoadingHistory = true;
	Manager.ActiveSessions.Add(SessionId, MoveTemp(Session));
	constexpr int32 MessageCount = 100, Appends = 256, SourceCharacters = 4 * 1024 * 1024;
	const FString Source = FString::ChrN(SourceCharacters, TEXT('x'));
	const FString Chunk = TEXT(" small live delta");
	struct FRun
	{
		double Milliseconds = 0;
		uint64 BodyVisits = 0, RowReferences = 0, ParsedCharacters = 0, MaxBodyVisits = 0, MaxRowReferences = 0;
	};
	auto Run = [&](bool Incremental)
	{
		auto& Messages = Manager.ActiveSessions[SessionId].Messages;
		Messages.Reset();
		for (int32 Index = 0; Index < MessageCount; ++Index)
		{
			FACPChatMessage Message; Message.Role = EACPMessageRole::Assistant; Message.bIsStreaming = Index == MessageCount - 1;
			FACPContentBlock Part; Part.bIsStreaming = Message.bIsStreaming;
			Part.Text = Message.bIsStreaming ? Source : FString::Printf(TEXT("History message %d\n\nAn unchanged earlier answer."), Index);
			Message.ContentBlocks.Add(MoveTemp(Part)); Messages.Add(MoveTemp(Message));
			Manager.QueueMessageChange(SessionId, Index);
		}
		TArray<FACPChatMessage> Snapshots; TArray<uint64> Revisions; TArray<FGuid> Ids;
		Manager.GetSessionMessageRange(SessionId, 0, MessageCount, Snapshots, &Revisions);
		FTranscriptDocument Document; FTranscriptPresentation Presentation; TArray<FTranscriptBlockPtr> Rows;
		for (int32 Index = 0; Index < Snapshots.Num(); ++Index)
		{ Ids.Add(Snapshots[Index].MessageId); Document.UpdateMessage(Snapshots[Index], Revisions[Index]); }
		Presentation.Rebuild(Document, Ids, Rows);
		const FGuid Id = Ids.Last();
		const auto Prefix = Rows[0], Middle = Rows[Rows.Num() / 2];
		const auto PrefixText = Prefix->GetText();
		const auto Before = Presentation.GetStats();
		const uint64 ParsedBefore = Presentation.GetParsedCharacters();
		FRun Result; bool Accepted = true;
		const double Started = FPlatformTime::Seconds();
		for (int32 Index = 0; Index < Appends; ++Index)
		{
			const auto Previous = Presentation.GetStats();
			FACPMessageAppendCursor Cursor; FACPMessageAppend Append; FTranscriptDocumentUpdate Update;
			Manager.AppendStreamingText(SessionId, MessageCount - 1, EACPContentBlockType::Text, Chunk);
			const bool Read = Document.GetAppendCursor(Id, Cursor)
				&& Manager.TryGetSessionMessageAppend(SessionId, MessageCount - 1, Cursor, Append)
				&& Document.ApplyAppend(Append, Update);
			Accepted &= Read;
			if (!Read) break;
			if (Incremental)
			{
				bool Changed = false;
				Accepted &= Presentation.TryApplyAppend(Document, Append, Rows, Changed);
			}
			else Presentation.Rebuild(Document, Ids, Rows);
			const auto Current = Presentation.GetStats();
			Result.MaxBodyVisits = FMath::Max(Result.MaxBodyVisits, Current.BodyBlockVisits - Previous.BodyBlockVisits);
			Result.MaxRowReferences = FMath::Max(Result.MaxRowReferences, Current.RowReferences - Previous.RowReferences);
		}
		Result.Milliseconds = (FPlatformTime::Seconds() - Started) * 1000;
		const auto After = Presentation.GetStats();
		Result.BodyVisits = After.BodyBlockVisits - Before.BodyBlockVisits;
		Result.RowReferences = After.RowReferences - Before.RowReferences;
		Result.ParsedCharacters = Presentation.GetParsedCharacters() - ParsedBefore;
		TestTrue(TEXT("Every real service/document/presentation update succeeds"), Accepted);
		TestEqual(TEXT("Both modes retain the entire canonical answer"), Document.CopyMessageText(Id), Messages.Last().ContentBlocks[0].Text);
		TestEqual(TEXT("Neither mode compares the old document prefix"), Document.GetStats().SourceComparisonCharacters, uint64(0));
		TestTrue(TEXT("An earlier history row retains its exact pointer"), Rows[0] == Prefix);
		TestTrue(TEXT("An earlier answer segment retains its exact pointer"), Rows.Contains(Middle));
		TestTrue(TEXT("Earlier cached text retains identity"), Prefix->GetText().IdenticalTo(PrefixText));
		if (Incremental)
		{
			TestEqual(TEXT("Every suffix uses incremental presentation"), After.AcceptedAppends - Before.AcceptedAppends, uint64(Appends));
			TestEqual(TEXT("No full projection runs during the incremental stream"), After.Rebuilds, Before.Rebuilds);
			TestTrue(TEXT("Only the old tail and at most one new block are visited per small delta"), Result.MaxBodyVisits <= 2);
			TestTrue(TEXT("Reference writes stay within two plain rows in three arrays"), Result.MaxRowReferences <= 6);
		}
		else TestEqual(TEXT("Baseline rebuilds the full projection for every append"), After.Rebuilds - Before.Rebuilds, uint64(Appends));
		return Result;
	};
	const auto Baseline = Run(false), Incremental = Run(true);
	TestTrue(TEXT("Incremental work eliminates completed-body visits"), Incremental.BodyVisits < Baseline.BodyVisits);
	TestTrue(TEXT("Incremental work eliminates whole-window reference copies"), Incremental.RowReferences < Baseline.RowReferences);
	TestEqual(TEXT("Both paths parse the same bounded changed content"), Incremental.ParsedCharacters, Baseline.ParsedCharacters);
	UE_LOG(LogTemp, Display, TEXT("NativePresentationAppendBenchmark sourceTCHAR=%d messages=%d appends=%d baselineMs=%.3f incrementalMs=%.3f baselineBodyVisits=%llu incrementalBodyVisits=%llu baselineRowRefs=%llu incrementalRowRefs=%llu maxIncrementalBodyVisits=%llu maxIncrementalRowRefs=%llu parsedTCHAR=%llu rendering=excluded allocatorRelocation=uncounted"),
		SourceCharacters, MessageCount, Appends, Baseline.Milliseconds, Incremental.Milliseconds,
		Baseline.BodyVisits, Incremental.BodyVisits, Baseline.RowReferences, Incremental.RowReferences,
		Incremental.MaxBodyVisits, Incremental.MaxRowReferences, Incremental.ParsedCharacters);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeChatPresentationAppendStagedTest,
	"NeoStack.NativeChat.Presentation.FirstAppendAfterStaging",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeChatPresentationAppendStagedTest::RunTest(const FString&)
{
	using namespace NeoStackNativeChat;
	FNativeChatBackgroundJobs Jobs; FBackgroundJobScope Scope;
	if (!TestTrue(TEXT("An isolated preparation worker starts"), Jobs.Start(1, 4))) return false;
	for (const auto Type : {EACPContentBlockType::Text, EACPContentBlockType::Thought})
	{
		FACPChatMessage Message; Message.Role = EACPMessageRole::Assistant; Message.bIsStreaming = true;
		FACPContentBlock Part; Part.Type = Type; Part.bIsStreaming = true;
		Part.Text = TEXT("Inspect this source\n") + FString::ChrN(64 * 1024, TEXT('x'));
		Message.ContentBlocks.Add(MoveTemp(Part));
		TArray<FTranscriptSourceMessage> Sources; Sources.Add({Message, 1});
		auto Future = Jobs.Submit<FPreparedTranscriptWindow>(Scope,
			[Sources = MoveTemp(Sources)](const FBackgroundJobCancellation& Cancel) mutable
			{ return PrepareTranscriptWindow(MoveTemp(Sources), Cancel); });
		if (!TestTrue(TEXT("Owned worker preparation completes"), Future.WaitFor(FTimespan::FromSeconds(30)))) break;
		auto Prepared = Future.Consume();
		if (!TestTrue(TEXT("Prepared source is available"), Prepared.IsSet() && !Prepared->bCancelled)) break;
		FTranscriptDocument Document; FTranscriptPresentation Presentation; TArray<FTranscriptBlockPtr> Rows;
		// A nonzero expansion generation must survive staging's ownership swap.
		Presentation.Toggle({Message.MessageId, -1, -1});
		FTranscriptStaging Stage(MoveTemp(Prepared.GetValue()), Presentation);
		FTranscriptWorkBudget Budget; Budget.MaxOperations = 32; Budget.MaxCharacters = 8192;
		ETranscriptStageResult State = ETranscriptStageResult::Pending;
		int32 Slices = 0;
		while (State == ETranscriptStageResult::Pending && Slices++ < 20000)
		{
			FTranscriptWorkDone Done; State = Stage.Drain(Budget, &Done);
			TestTrue(TEXT("Cache seeding stays inside staged operation quota"), Done.Operations <= Budget.MaxOperations);
		}
		if (!TestTrue(TEXT("The staged window finishes"), State == ETranscriptStageResult::Ready)
			|| !TestTrue(TEXT("The real ownership swap publishes"), Stage.Publish(Document, Presentation, Rows))) continue;
		const auto Before = Presentation.GetStats(); const uint64 Parsed = Presentation.GetParsedCharacters();
		const auto First = Rows.IsEmpty() ? FTranscriptBlockPtr() : Rows[0];
		FACPMessageAppend Delta; Document.GetAppendCursor(Message.MessageId, Delta.Base);
		Delta.Revision = 2; Delta.Type = Type; Delta.Text = TEXT(" appended after staged publication");
		FTranscriptDocumentUpdate Update; bool Changed = false;
		TestTrue(TEXT("The first append applies to the staged document"), Document.ApplyAppend(Delta, Update));
		TestTrue(TEXT("The first append uses the staged projection cache immediately"), Presentation.TryApplyAppend(Document, Delta, Rows, Changed));
		TestEqual(TEXT("No full projection is needed after publication"), Presentation.GetStats().Rebuilds, Before.Rebuilds);
		TestTrue(TEXT("Published prefix identity survives its first append"), !Rows.IsEmpty() && Rows[0] == First);
		if (Type == EACPContentBlockType::Thought)
		{
			TestEqual(TEXT("Collapsed staged thought does not parse hidden body text"), Presentation.GetParsedCharacters(), Parsed);
			TestEqual(TEXT("Collapsed staged thought uses its header cache"), Presentation.GetStats().HeaderOnlyAppends - Before.HeaderOnlyAppends, uint64(1));
		}
		else TestTrue(TEXT("Staged text append visits only the bounded final blocks"), Presentation.GetStats().BodyBlockVisits - Before.BodyBlockVisits <= 2);
	}
	Jobs.Shutdown();
	return true;
}
#endif
