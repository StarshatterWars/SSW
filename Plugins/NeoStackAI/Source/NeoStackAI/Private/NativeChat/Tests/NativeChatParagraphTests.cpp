// Copyright 2026 Betide Studio. All Rights Reserved.
#if WITH_DEV_AUTOMATION_TESTS
#include "NativeChat/NativeChatParagraph.h"
#include "NativeChat/NativeChatStaging.h"
#include "Misc/AutomationTest.h"
#include <atomic>

namespace
{
FACPChatMessage ParagraphMessage(const FString& Source, EACPMessageRole Role = EACPMessageRole::Assistant)
{
	FACPChatMessage Message; Message.MessageId = FGuid::NewGuid(); Message.Role = Role;
	Message.bIsStreaming = true;
	FACPContentBlock Part; Part.Type = EACPContentBlockType::Text; Part.Text = Source; Part.bIsStreaming = true;
	Message.ContentBlocks.Add(MoveTemp(Part)); return Message;
}
FString ParagraphProse(int32 Minimum)
{
	FString Text;
	while (Text.Len() < Minimum) Text += TEXT("The editor keeps this ordinary sentence in the same readable paragraph. ");
	return Text;
}
void CompareParagraphRows(FAutomationTestBase& Test, const TArray<NeoStackNativeChat::FTranscriptBlockPtr>& A, const TArray<NeoStackNativeChat::FTranscriptBlockPtr>& B)
{
	using namespace NeoStackNativeChat;
	Test.TestEqual(TEXT("Projected row counts agree"), A.Num(), B.Num());
	for (int32 Index = 0; Index < FMath::Min(A.Num(), B.Num()); ++Index)
	{
		Test.TestTrue(TEXT("Projected row IDs remain identical"), A[Index]->Id == B[Index]->Id);
		Test.TestEqual(TEXT("Projected source is preserved"), A[Index]->CopyBlockText(), B[Index]->CopyBlockText());
		Test.TestEqual(TEXT("Before continuation agrees"), A[Index]->bParagraphBefore, B[Index]->bParagraphBefore);
		Test.TestEqual(TEXT("After continuation agrees"), A[Index]->bParagraphAfter, B[Index]->bParagraphAfter);
		Test.TestEqual(TEXT("Final before eligibility agrees"), A[Index]->HasParagraphContinuation(true), B[Index]->HasParagraphContinuation(true));
		Test.TestEqual(TEXT("Final after eligibility agrees"), A[Index]->HasParagraphContinuation(false), B[Index]->HasParagraphContinuation(false));
		Test.TestTrue(TEXT("One projected text layout remains bounded"), A[Index]->NumCharacters() <= TranscriptBlockCharacters);
	}
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeParagraphClassificationTest, "NeoStack.NativeChat.Paragraph.Classification",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeParagraphClassificationTest::RunTest(const FString&)
{
	using namespace NeoStackNativeChat;
	const auto Plain = InspectNativeParagraphSegment(TEXT("An ordinary paragraph carries "), {});
	TestFalse(TEXT("A first segment is not a continuation"), Plain.bContinuesBefore);
	TestTrue(TEXT("Ordinary mid-line continuation is recognized"), InspectNativeParagraphSegment(TEXT("on with more text."), Plain.End).bContinuesBefore);
	const auto Soft = InspectNativeParagraphSegment(TEXT("An ordinary line\n"), {});
	TestTrue(TEXT("A soft line break continues the paragraph"), InspectNativeParagraphSegment(TEXT("continues in this segment"), Soft.End).bContinuesBefore);
	for (const FString Boundary : {TEXT("\nNext paragraph"), TEXT("# Heading"), TEXT("- list item"), TEXT("1. ordered item"),
		TEXT("> quote"), TEXT("    indented code"), TEXT("| Name | Value |"), TEXT("---"), TEXT("```cpp\ncode"), TEXT("~~~\ncode"), TEXT("<div>HTML")})
		TestFalse(TEXT("A structural boundary never loses paragraph spacing"), InspectNativeParagraphSegment(Boundary, Soft.End).bContinuesBefore);
	const auto List = InspectNativeParagraphSegment(TEXT("- a list item\n"), {});
	TestFalse(TEXT("Lazy list continuation is conservatively separate"), InspectNativeParagraphSegment(TEXT("more recorded list text"), List.End).bContinuesBefore);
	const auto Fence = InspectNativeParagraphSegment(TEXT("```cpp\nint value = 1;\n"), {});
	TestFalse(TEXT("Code remains separate across a source segment"), InspectNativeParagraphSegment(TEXT("int next = 2;\n"), Fence.End).bContinuesBefore);
	const auto Closed = InspectNativeParagraphSegment(TEXT("```\nNew paragraph\n"), Fence.End);
	TestTrue(TEXT("A later ordinary paragraph can continue after a closed fence"), InspectNativeParagraphSegment(TEXT("without a new block"), Closed.End).bContinuesBefore);
	TestFalse(TEXT("Empty source never fabricates continuation"), InspectNativeParagraphSegment({}, Soft.End).bContinuesBefore);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeParagraphPreparationParityTest, "NeoStack.NativeChat.Paragraph.PreparationParity",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeParagraphPreparationParityTest::RunTest(const FString&)
{
	using namespace NeoStackNativeChat;
	const FString Long = ParagraphProse(12000);
	const TArray<FString> Cases = {Long, TEXT("# Heading\n\n") + Long, TEXT("- ") + Long,
		TEXT("```cpp\n") + Long + TEXT("\n```\n\n") + Long,
		Long + TEXT("\n\n| Name | Value |\n| --- | --- |\n| one | two |\n\n") + Long,
		FString::ChrN(TranscriptBlockCharacters - 1, TEXT('p')) + TEXT("\ncolumn | value"),
		Long + TEXT("\n\nA separate paragraph.\n")};
	FNativeChatBackgroundJobs Jobs; FBackgroundJobScope Scope;
	if (!TestTrue(TEXT("Owned preparation worker starts"), Jobs.Start(1, 2))) return false;
	for (int32 CaseIndex = 0; CaseIndex < Cases.Num(); ++CaseIndex)
	{
		const auto Message = ParagraphMessage(Cases[CaseIndex]);
		FTranscriptDocument Direct; FTranscriptPresentation DirectView; TArray<FTranscriptBlockPtr> DirectRows;
		Direct.UpdateMessage(Message, 3); DirectView.Rebuild(Direct, {Message.MessageId}, DirectRows);
		TArray<FTranscriptSourceMessage> Inputs; Inputs.Add({Message, 3});
		const auto RanOnGameThread = MakeShared<std::atomic<bool>, ESPMode::ThreadSafe>(true);
		auto Future = Jobs.Submit<FPreparedTranscriptWindow>(Scope,
			[Inputs = MoveTemp(Inputs), RanOnGameThread](const FBackgroundJobCancellation& Cancel) mutable
			{ RanOnGameThread->store(IsInGameThread()); return PrepareTranscriptWindow(MoveTemp(Inputs), Cancel); });
		if (!TestTrue(TEXT("Owned paragraph preparation completes within fixture deadline"), Future.WaitFor(FTimespan::FromSeconds(30))))
		{ Scope.Cancel(); Jobs.Shutdown(); return false; }
		auto Prepared = Future.Consume();
		if (!TestTrue(TEXT("Preparation returns a current value"), Prepared.IsSet() && !Prepared->bCancelled)) { Jobs.Shutdown(); return false; }
		TestFalse(TEXT("Paragraph inspection runs on the preparation worker"), RanOnGameThread->load());
		TestEqual(TEXT("Worker inspects source in bounded segments exactly once"), Prepared->ParagraphSourceCharacters, uint64(Cases[CaseIndex].Len()));
		FTranscriptDocument Installed; FTranscriptPresentation InstalledView; TArray<FTranscriptBlockPtr> InstalledRows;
		FTranscriptStaging Stage(MoveTemp(Prepared.GetValue()), InstalledView);
		FTranscriptWorkBudget Budget; Budget.MaxOperations = 5; Budget.MaxCharacters = TranscriptBlockCharacters; Budget.MaxSeconds = 0.002;
		ETranscriptStageResult Result = ETranscriptStageResult::Pending; int32 Steps = 0;
		while (Result == ETranscriptStageResult::Pending && ++Steps < 20000)
		{
			FTranscriptWorkDone Done; Result = Stage.Drain(Budget, &Done);
			if (!TestTrue(TEXT("Paragraph metadata never escapes existing staging quotas"), Done.Characters <= Budget.MaxCharacters && Done.Operations <= Budget.MaxOperations)) break;
		}
		if (!TestTrue(TEXT("Bounded staging reaches readiness"), Result == ETranscriptStageResult::Ready) || !TestTrue(TEXT("Ready paragraph view publishes"), Stage.Publish(Installed, InstalledView, InstalledRows)))
		{ Jobs.Shutdown(); return false; }
		CompareParagraphRows(*this, DirectRows, InstalledRows);
		TestEqual(TEXT("Canonical copy survives worker installation exactly"), Installed.CopyMessageText(Message.MessageId), Cases[CaseIndex]);
		const auto& A = Direct.GetMessageBlocks(Message.MessageId); const auto& B = Installed.GetMessageBlocks(Message.MessageId);
		TestEqual(TEXT("Canonical segment count agrees"), A.Num(), B.Num());
		for (int32 Index = 0; Index < FMath::Min(A.Num(), B.Num()); ++Index)
			TestTrue(TEXT("Worker and synchronous continuation state agree"), A[Index]->Id == B[Index]->Id && A[Index]->ParagraphState == B[Index]->ParagraphState
				&& A[Index]->bParagraphBefore == B[Index]->bParagraphBefore && A[Index]->bParagraphAfter == B[Index]->bParagraphAfter);
		bool Retired = false;
		for (int32 Step = 0; !Retired && Step < 20000; ++Step) Retired = Stage.DrainRetirement(Budget);
		TestTrue(TEXT("Owned stage retirement completes"), Retired);
	}
	Jobs.Shutdown();
	// Eligibility is a presentation decision. User/tool/code/table rows retain
	// their existing boundaries even if a caller happens to carry raw flags.
	for (const auto Role : {EACPMessageRole::User, EACPMessageRole::Assistant})
	{
		auto Message = ParagraphMessage(Long, Role); FTranscriptDocument Document; FTranscriptPresentation View; TArray<FTranscriptBlockPtr> Rows;
		Document.UpdateMessage(Message, 1); View.Rebuild(Document, {Message.MessageId}, Rows);
		if (Role == EACPMessageRole::User) for (const auto& Row : Rows)
			TestFalse(TEXT("User message bubble spacing stays unchanged"), Row->HasParagraphContinuation(true) || Row->HasParagraphContinuation(false));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeParagraphAppendOwnershipTest, "NeoStack.NativeChat.Paragraph.AppendOwnership",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeParagraphAppendOwnershipTest::RunTest(const FString&)
{
	using namespace NeoStackNativeChat;
	auto Message = ParagraphMessage(FString::ChrN(TranscriptBlockCharacters - 1, TEXT('p')) + TEXT("\ncolumn"));
	FTranscriptDocument Document; FTranscriptPresentation View; TArray<FTranscriptBlockPtr> Rows;
	Document.UpdateMessage(Message, 1); View.Rebuild(Document, {Message.MessageId}, Rows);
	// The receipt row precedes the answer body.
	const int32 Body = Rows.IndexOfByPredicate([](const FTranscriptBlockPtr& Row) { return Row->Presentation && Row->Presentation->Kind == ETranscriptRowKind::Text; });
	if (!TestTrue(TEXT("Fixture crosses a confirmed ordinary paragraph boundary"), Body != INDEX_NONE && Rows.Num() >= Body + 2 && Rows[Body]->HasParagraphContinuation(false) && Rows[Body + 1]->HasParagraphContinuation(true))) return false;
	const auto Prefix = Rows[Body]; const auto PrefixId = Prefix->Id; const uint64 PrefixRevision = Prefix->TextRevision; const FText PrefixText = Prefix->GetText();
	uint64 Revision = 1;
	const TArray<FString> Suffixes = {TEXT(" | value"), TEXT("\n| --- | --- |\n| one | two |"), TEXT("\n\nNext ordinary paragraph ") + ParagraphProse(6000)};
	for (const FString& Suffix : Suffixes)
	{
		FACPMessageAppend Append; TestTrue(TEXT("Canonical append cursor available"), Document.GetAppendCursor(Message.MessageId, Append.Base));
		Append.Revision = ++Revision; Append.Type = EACPContentBlockType::Text; Append.Text = Suffix;
		const auto Before = Document.GetWorkCounters(); FTranscriptDocumentUpdate Update;
		TestTrue(TEXT("Exact append is admitted"), Document.ApplyAppend(Append, Update));
		const auto After = Document.GetWorkCounters();
		TestTrue(TEXT("Only unfinished tail plus new text is classified"), After.ParagraphSourceCharacters - Before.ParagraphSourceCharacters <= uint64(TranscriptBlockCharacters + Suffix.Len()));
		TestEqual(TEXT("Paragraph repair adds no full-prefix comparison"), After.SourceComparisonCharacters, Before.SourceComparisonCharacters);
		bool Changed = false; TestTrue(TEXT("Paragraph repair keeps incremental projection"), View.TryApplyAppend(Document, Append, Rows, Changed));
		Message.ContentBlocks[0].Text += Suffix;
		FTranscriptDocument Oracle; FTranscriptPresentation OracleView; TArray<FTranscriptBlockPtr> OracleRows;
		Oracle.UpdateMessage(Message, Revision); OracleView.Rebuild(Oracle, {Message.MessageId}, OracleRows);
		CompareParagraphRows(*this, Rows, OracleRows);
		TestTrue(TEXT("The completed predecessor widget backing remains identical"), Rows.IsValidIndex(Body) && Rows[Body] == Prefix && Prefix->Id == PrefixId);
		TestEqual(TEXT("Spacing repair does not change predecessor text revision"), Prefix->TextRevision, PrefixRevision);
		TestTrue(TEXT("Spacing repair retains predecessor FText/selection backing"), Prefix->GetText().IdenticalTo(PrefixText));
		TestFalse(TEXT("New structural syntax restores predecessor paragraph spacing"), Prefix->HasParagraphContinuation(false));
		TestEqual(TEXT("Copy remains the exact appended source"), Document.CopyMessageText(Message.MessageId), Message.ContentBlocks[0].Text);
	}
	TestEqual(TEXT("All suffixes took the bounded append projection"), View.GetStats().AcceptedAppends, uint64(3));
	return true;
}
#endif
