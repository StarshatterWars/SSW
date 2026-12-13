// Copyright 2026 Betide Studio. All Rights Reserved.
#include "NativeChat/NativeChatStaging.h"
#include "NativeChat/NativeChatPreview.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "HAL/PlatformTime.h"
#include "Misc/AutomationTest.h"
#include <atomic>

namespace NeoStackNativeChat
{
namespace
{
FACPChatMessage StagingMessage(const FString& Text, bool Streaming = false)
{
    FACPChatMessage Message; Message.Role = EACPMessageRole::Assistant; Message.bIsStreaming = Streaming;
    FACPContentBlock Part; Part.Text = Text; Message.ContentBlocks.Add(MoveTemp(Part)); return Message;
}
TOptional<FPreparedTranscriptWindow> PrepareForTest(FAutomationTestBase& Test, TArray<FTranscriptSourceMessage>&& Sources)
{
    // Local service: never cancel/drain the editor's production jobs or read its store.
    FNativeChatBackgroundJobs Jobs; FBackgroundJobScope Scope;
    if (!Test.TestTrue(TEXT("Isolated preparation worker starts"), Jobs.Start(1, 4))) return {};
    auto OnGameThread = MakeShared<std::atomic<bool>, ESPMode::ThreadSafe>(true);
    auto Future = Jobs.Submit<FPreparedTranscriptWindow>(Scope,
        [Sources = MoveTemp(Sources), OnGameThread](const FBackgroundJobCancellation& Cancellation) mutable
        {
            OnGameThread->store(IsInGameThread());
            return PrepareTranscriptWindow(MoveTemp(Sources), Cancellation);
        });
    const bool Ready = Future.WaitFor(FTimespan::FromSeconds(30));
    Test.TestTrue(TEXT("Owned preparation completes"), Ready);
    TOptional<FPreparedTranscriptWindow> Result;
    if (Ready) Result = Future.Consume();
    Jobs.Shutdown();
    Test.TestFalse(TEXT("Unicode and markdown preparation run off the game thread"), OnGameThread->load());
    return Result;
}
bool FinishStage(FTranscriptStaging& Stage, const FTranscriptWorkBudget& Budget,
    int32& OutSlices, double& OutMaximumMilliseconds, bool& OutQuotaHeld)
{
    OutSlices = 0; OutMaximumMilliseconds = 0; OutQuotaHeld = true;
    ETranscriptStageResult Result = ETranscriptStageResult::Pending;
    while (Result == ETranscriptStageResult::Pending && OutSlices++ < 200000)
    {
        FTranscriptWorkDone Done; Result = Stage.Drain(Budget, &Done);
        OutQuotaHeld &= Done.Operations <= Budget.MaxOperations && Done.Characters <= Budget.MaxCharacters;
        OutMaximumMilliseconds = FMath::Max(OutMaximumMilliseconds, Done.Seconds * 1000.0);
    }
    return Result == ETranscriptStageResult::Ready;
}
bool RetireForTest(FTranscriptStaging& Stage, const FTranscriptWorkBudget& Budget, int32& OutSlices)
{
    OutSlices = 0;
    while (OutSlices++ < 300000)
    {
        FTranscriptWorkDone Done;
        const bool Ready = Stage.DrainRetirement(Budget, &Done);
        if (Done.Operations > Budget.MaxOperations || Done.Characters > Budget.MaxCharacters) return false;
        if (Ready) return true;
    }
    return false;
}

struct FMeasuredDrain
{
    int32 Slices = 0;
    uint64 Operations = 0, Characters = 0;
    double MaximumMilliseconds = 0, ElapsedMilliseconds = 0;
    bool bQuotasHeld = true, bPendingWasBudgetLimited = true;
};

bool MeasureDrain(FTranscriptStaging& Stage, const FTranscriptWorkBudget& Budget, bool Retirement, FMeasuredDrain& Out)
{
    const double Started = FPlatformTime::Seconds();
    bool Complete = false;
    while (!Complete && Out.Slices < 200000)
    {
        FTranscriptWorkDone Done;
        if (Retirement) Complete = Stage.DrainRetirement(Budget, &Done);
        else
        {
            const auto Result = Stage.Drain(Budget, &Done);
            if (Result == ETranscriptStageResult::Obsolete) return false;
            Complete = Result == ETranscriptStageResult::Ready;
        }
        ++Out.Slices; Out.Operations += Done.Operations; Out.Characters += Done.Characters;
        Out.MaximumMilliseconds = FMath::Max(Out.MaximumMilliseconds, Done.Seconds * 1000.0);
        Out.bQuotasHeld &= Done.Operations <= Budget.MaxOperations && Done.Characters <= Budget.MaxCharacters;
        // Every pending slice must have used its count allowance or reached its
        // time deadline. This catches accidental extra yields with unused budget.
        Out.bPendingWasBudgetLimited &= Complete || Done.Operations == Budget.MaxOperations
            || Done.Characters > Budget.MaxCharacters - TranscriptBlockCharacters || Done.Seconds >= Budget.MaxSeconds;
    }
    Out.ElapsedMilliseconds = (FPlatformTime::Seconds() - Started) * 1000.0;
    return Complete;
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeChatStagingHugeWindowTest, "NeoStack.NativeChat.Preparation.HugeWindowBudget",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeChatStagingHugeWindowTest::RunTest(const FString&)
{
    for (const int32 MiB : {1, 8, 32})
    {
        const int32 Characters = MiB * 1024 * 1024 / static_cast<int32>(sizeof(TCHAR));
        const FString Source = TEXT("```cpp\n") + FString::ChrN(Characters - 12, TEXT('x')) + TEXT("\n```\n");
        auto Message = StagingMessage(Source);
        const FGuid Id = Message.MessageId;
        TArray<FTranscriptSourceMessage> Sources;
        Sources.Add({MoveTemp(Message), 7});
        auto Prepared = PrepareForTest(*this, MoveTemp(Sources));
        if (!TestTrue(TEXT("Large window returns complete plain data"), Prepared.IsSet() && !Prepared->bCancelled)) return false;
        TestEqual(TEXT("Worker segments the whole source without truncation"), Prepared->SegmentedCharacters, uint64(Source.Len()));
        bool BoundedSegments = true;
        for (const auto& Part : Prepared->Messages[0].Parts)
            for (const auto& Segment : Part.Segments) BoundedSegments &= Segment.Text.Len() <= TranscriptBlockCharacters;
        TestTrue(TEXT("Every prepared source segment is bounded"), BoundedSegments);

        FTranscriptDocument Document; FTranscriptPresentation Presentation; TArray<FTranscriptBlockPtr> Rows;
        const auto Old = StagingMessage(TEXT("The visible old reply stays usable while preparing its replacement."));
        Document.UpdateMessage(Old, 1); Presentation.Rebuild(Document, {Old.MessageId}, Rows);
        const auto OldRow = Rows[0];
        auto Stage = MakeUnique<FTranscriptStaging>(MoveTemp(Prepared.GetValue()), Presentation);
        FTranscriptWorkBudget Budget; Budget.MaxOperations = 17; Budget.MaxCharacters = 8192; Budget.MaxSeconds = 0.002;
        FTranscriptWorkDone First;
        TestTrue(TEXT("Huge window yields before publication"), Stage->Drain(Budget, &First) == ETranscriptStageResult::Pending);
        TestTrue(TEXT("Old row identity and selection backing remain untouched"), Rows[0] == OldRow);
        TestEqual(TEXT("Visible document revision is unchanged while staging"), Document.MessageRevision(Old.MessageId), uint64(1));
        TestFalse(TEXT("A partial stage cannot publish"), Stage->Publish(Document, Presentation, Rows));
        int32 Slices; double MaximumMilliseconds; bool QuotaHeld;
        TestTrue(TEXT("Quota drains eventually finish the complete view"), FinishStage(*Stage, Budget, Slices, MaximumMilliseconds, QuotaHeld));
        TestTrue(TEXT("Every installation/projection slice respects operation and character quotas"), QuotaHeld);
        TestTrue(TEXT("Old visible row survives every preparation slice"), Rows[0] == OldRow);
        TestEqual(TEXT("Staging has not materialized transcript FText layouts"), Stage->GetDocument().GetStats().TextMaterializations, uint64(0));
        TestTrue(TEXT("Ready view publishes by ownership transfer"), Stage->Publish(Document, Presentation, Rows));
        TestEqual(TEXT("Published revision matches its prepared snapshot"), Document.MessageRevision(Id), uint64(7));
        TestTrue(TEXT("Full copy remains exact after budgeted installation"), Document.CopyMessageText(Id) == Source);
        TestTrue(TEXT("Second publication is rejected"), !Stage->Publish(Document, Presentation, Rows));
        int32 RetireSlices;
        TestTrue(TEXT("Old view and prepared buffers retire within the same operation quota"), RetireForTest(*Stage, Budget, RetireSlices));
        Stage.Reset();
        // Retire the large published view through an empty, atomic replacement.
        auto Empty = MakeUnique<FTranscriptStaging>(FPreparedTranscriptWindow(), Presentation);
        int32 EmptySlices; double EmptyMs; bool EmptyQuota;
        FinishStage(*Empty, Budget, EmptySlices, EmptyMs, EmptyQuota);
        TestTrue(TEXT("Empty replacement publishes"), Empty->Publish(Document, Presentation, Rows));
        TestTrue(TEXT("Large arrays and cached rows retire incrementally"), RetireForTest(*Empty, Budget, RetireSlices));
        AddInfo(FString::Printf(TEXT("PreparedWindow MiB=%d slices=%d maximumGameThreadSliceMs=%.3f retireSlices=%d operations=%d characters=%d"),
            MiB, Slices, MaximumMilliseconds, RetireSlices, Budget.MaxOperations, Budget.MaxCharacters));
    }
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeChatStagingProductionBudgetTest, "NeoStack.NativeChat.Preparation.ProductionBudget",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeChatStagingProductionBudgetTest::RunTest(const FString&)
{
    const FTranscriptWorkBudget Budget; // Exactly the Preview and retirement defaults.
    TestEqual(TEXT("Production keeps a finite operation ceiling"), Budget.MaxOperations, 4096);
    TestEqual(TEXT("Production keeps a finite TCHAR ceiling"), Budget.MaxCharacters, 2 * 1024 * 1024);
    TestEqual(TEXT("Production retains the two millisecond cooperative deadline"), Budget.MaxSeconds, 0.002);
    for (const int32 MiB : {1, 8, 32})
    {
        const int32 Characters = MiB * 1024 * 1024 / static_cast<int32>(sizeof(TCHAR));
        const FString Source = TEXT("```cpp\n") + FString::ChrN(Characters - 12, TEXT('x')) + TEXT("\n```\n");
        auto Message = StagingMessage(Source); const FGuid Id = Message.MessageId;
        TArray<FTranscriptSourceMessage> Sources; Sources.Add({MoveTemp(Message), 7});
        auto Prepared = PrepareForTest(*this, MoveTemp(Sources));
        if (!TestTrue(TEXT("Production fixture prepares fully"), Prepared.IsSet() && !Prepared->bCancelled)) return false;
        const int32 SourceBlocks = Prepared->BlockCount;
        FTranscriptDocument Document; FTranscriptPresentation Presentation; TArray<FTranscriptBlockPtr> Rows;
        const double ConstructStarted = FPlatformTime::Seconds();
        auto Stage = MakeUnique<FTranscriptStaging>(MoveTemp(Prepared.GetValue()), Presentation);
        const double ConstructMs = (FPlatformTime::Seconds() - ConstructStarted) * 1000.0;
        FMeasuredDrain Install;
        TestTrue(TEXT("Actual production budget finishes every source and projected row"), MeasureDrain(*Stage, Budget, false, Install));
        TestTrue(TEXT("Every default slice respects the count ceilings"), Install.bQuotasHeld);
        TestTrue(TEXT("Pending production slices use their available count or time budget"), Install.bPendingWasBudgetLimited);
        // Every answer carries a receipt row: one extra activity, step and
        // footer-phase transition and the receipt's 128 units.
        TestEqual(TEXT("Installation includes all source blocks and markdown projection transitions"), Install.Operations, uint64(3 * SourceBlocks + 15));
        TestEqual(TEXT("Character work includes source and visible code, excluding fence markup"), Install.Characters, uint64(2 * Source.Len() - 12 + 128));
        TestEqual(TEXT("Background staging does not construct visible transcript text layouts"), Stage->GetDocument().GetStats().TextMaterializations, uint64(0));
        const double PublishStarted = FPlatformTime::Seconds();
        const bool Published = Stage->Publish(Document, Presentation, Rows);
        const double PublishMs = (FPlatformTime::Seconds() - PublishStarted) * 1000.0;
        TestTrue(TEXT("Complete production view publishes"), Published);
        TestTrue(TEXT("Production view retains the complete message"), Document.CopyMessageText(Id) == Source);
        FMeasuredDrain PreparedRetirement;
        TestTrue(TEXT("Consumed worker descriptors retire using actual defaults"), MeasureDrain(*Stage, Budget, true, PreparedRetirement));
        TestTrue(TEXT("Descriptor retirement uses available budget within ceilings"), PreparedRetirement.bQuotasHeld && PreparedRetirement.bPendingWasBudgetLimited);
        Stage.Reset();
        auto Empty = MakeUnique<FTranscriptStaging>(FPreparedTranscriptWindow(), Presentation);
        FMeasuredDrain EmptyInstall;
        TestTrue(TEXT("Empty replacement becomes ready"), MeasureDrain(*Empty, Budget, false, EmptyInstall));
        TestTrue(TEXT("Production view can be replaced with an empty view"), Empty->Publish(Document, Presentation, Rows));
        FMeasuredDrain ViewRetirement;
        TestTrue(TEXT("Large published view retires with the production operation ceiling"), MeasureDrain(*Empty, Budget, true, ViewRetirement));
        TestTrue(TEXT("View retirement respects count/time yield boundaries"), ViewRetirement.bQuotasHeld && ViewRetirement.bPendingWasBudgetLimited);
        TestEqual(TEXT("All duplicated row/block owners are released"), ViewRetirement.Operations, uint64(5 * SourceBlocks + 17));
        // This is an unpaced CPU measurement. Cadence delay is a separate estimate
        // from drain count, excluding worker time, selection waits and rendering.
        AddInfo(FString::Printf(TEXT("ProductionWindow MiB=%d slices=%d operations=%llu characters=%llu maxSliceMs=%.3f unpacedDrainMs=%.3f constructMs=%.3f publishMs=%.3f idle20HzCadenceEstimateMs=%.1f descriptorRetireSlices=%d viewRetireSlices=%d maxRetireSliceMs=%.3f"),
            MiB, Install.Slices, Install.Operations, Install.Characters, Install.MaximumMilliseconds, Install.ElapsedMilliseconds,
            ConstructMs, PublishMs, FMath::Max(0, Install.Slices - 1) * 50.0, PreparedRetirement.Slices, ViewRetirement.Slices,
            FMath::Max(PreparedRetirement.MaximumMilliseconds, ViewRetirement.MaximumMilliseconds)));
    }

    FString Markdown;
    const FString Paragraph = TEXT("A short paragraph with **emphasis**.\n\n| Name | Value |\n| --- | --- |\n| one | two |\n\n```cpp\nint Value = 42;\n```\n\n");
    while (Markdown.Len() < 64 * 1024) Markdown += Paragraph;
    TArray<FTranscriptSourceMessage> Sources;
    TArray<FGuid> Ids;
    for (int32 Index = 0; Index < 12; ++Index)
    {
        auto Message = StagingMessage(Markdown);
        if ((Index % 2) == 0) Message.Role = EACPMessageRole::User;
        Ids.Add(Message.MessageId); Sources.Add({MoveTemp(Message), uint64(Index + 1)});
    }
    auto Prepared = PrepareForTest(*this, MoveTemp(Sources));
    if (!TestTrue(TEXT("Mixed multi-message window prepares"), Prepared.IsSet() && !Prepared->bCancelled)) return false;
    FTranscriptPresentation Presentation;
    auto Stage = MakeUnique<FTranscriptStaging>(MoveTemp(Prepared.GetValue()), Presentation);
    FMeasuredDrain Mixed;
    TestTrue(TEXT("Default budget completes mixed text, table and code messages"), MeasureDrain(*Stage, Budget, false, Mixed));
    TestTrue(TEXT("Mixed projection yields across actual default slices"), Mixed.Slices > 1);
    TestTrue(TEXT("Mixed projection uses finite count/time budgets"), Mixed.bQuotasHeld && Mixed.bPendingWasBudgetLimited);
    bool Exact = true;
    for (int32 Index = 0; Index < Ids.Num(); ++Index)
        Exact &= Stage->GetDocument().CopyMessageText(Ids[Index]) == Markdown && Stage->GetDocument().MessageRevision(Ids[Index]) == uint64(Index + 1);
    TestTrue(TEXT("Every mixed message retains its independent identity and complete source"), Exact);
    FMeasuredDrain Retired;
    TestTrue(TEXT("Unpublished mixed window retires using actual defaults"), MeasureDrain(*Stage, Budget, true, Retired));
    TestTrue(TEXT("Mixed retirement respects count/time yield boundaries"), Retired.bQuotasHeld && Retired.bPendingWasBudgetLimited);
    AddInfo(FString::Printf(TEXT("ProductionMixed messages=%d slices=%d operations=%llu characters=%llu maxSliceMs=%.3f unpacedDrainMs=%.3f idle20HzCadenceEstimateMs=%.1f retireSlices=%d"),
        Ids.Num(), Mixed.Slices, Mixed.Operations, Mixed.Characters, Mixed.MaximumMilliseconds, Mixed.ElapsedMilliseconds,
        FMath::Max(0, Mixed.Slices - 1) * 50.0, Retired.Slices));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeChatStagingDeadlineTest, "NeoStack.NativeChat.Preparation.ProductionDeadline",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeChatStagingDeadlineTest::RunTest(const FString&)
{
    // Many short markdown paragraphs make operation count dominate byte count.
    // Relax only count ceilings so this test isolates the real 2 ms deadline.
    FString Source; Source.Reserve(65536 * 3);
    for (int32 Index = 0; Index < 65536; ++Index) Source += TEXT("p\n\n");
    auto Message = StagingMessage(Source); const FGuid Id = Message.MessageId;
    TArray<FTranscriptSourceMessage> Sources; Sources.Add({MoveTemp(Message), 1});
    auto Prepared = PrepareForTest(*this, MoveTemp(Sources));
    if (!TestTrue(TEXT("Operation-dense fixture prepares"), Prepared.IsSet() && !Prepared->bCancelled)) return false;
    FTranscriptPresentation Presentation;
    auto Stage = MakeUnique<FTranscriptStaging>(MoveTemp(Prepared.GetValue()), Presentation);
    FTranscriptWorkBudget TimeOnly; TimeOnly.MaxOperations = MAX_int32; TimeOnly.MaxCharacters = MAX_int32;
    FTranscriptWorkDone First;
    const auto Result = Stage->Drain(TimeOnly, &First);
    TestTrue(TEXT("High count ceilings still yield before dense projection completes"), Result == ETranscriptStageResult::Pending);
    TestTrue(TEXT("The real two millisecond deadline caused that yield"), First.Seconds >= TimeOnly.MaxSeconds
        && First.Operations < TimeOnly.MaxOperations && First.Characters <= TimeOnly.MaxCharacters - TranscriptBlockCharacters);
    FMeasuredDrain Rest;
    TestTrue(TEXT("Default slices finish the yielded dense view"), MeasureDrain(*Stage, FTranscriptWorkBudget(), false, Rest));
    TestTrue(TEXT("Dense rows obey the real operation ceiling"), Rest.bQuotasHeld && Rest.bPendingWasBudgetLimited);
    TestTrue(TEXT("A deadline yield never truncates source"), Stage->GetDocument().CopyMessageText(Id) == Source);
    FMeasuredDrain Retirement;
    TestTrue(TEXT("Dense rows also retire cooperatively"), MeasureDrain(*Stage, FTranscriptWorkBudget(), true, Retirement));
    TestTrue(TEXT("Dense retirement respects count/time yield boundaries"), Retirement.bQuotasHeld && Retirement.bPendingWasBudgetLimited);
    AddInfo(FString::Printf(TEXT("ProductionDeadline firstOperations=%d firstCharacters=%d firstSliceMs=%.3f remainingSlices=%d maxRemainingSliceMs=%.3f retireSlices=%d maxRetireSliceMs=%.3f"),
        First.Operations, First.Characters, First.Seconds * 1000.0, Rest.Slices, Rest.MaximumMilliseconds,
        Retirement.Slices, Retirement.MaximumMilliseconds));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeChatStagingParityTest, "NeoStack.NativeChat.Preparation.ProjectionParity",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeChatStagingParityTest::RunTest(const FString&)
{
    FACPChatMessage Message; Message.Role = EACPMessageRole::Assistant;
    FACPContentBlock Thought; Thought.Type = EACPContentBlockType::Thought;
    Thought.Text = TEXT("**Plan**\n\n") + FString::ChrN(2040, TEXT('x')) + TEXT(" e\u0301 \U0001F600\r\nMore.");
    Message.ContentBlocks.Add(Thought);
    FACPContentBlock Commentary; Commentary.Text = TEXT("I will read the file."); Message.ContentBlocks.Add(Commentary);
    FACPContentBlock Call; Call.Type = EACPContentBlockType::ToolCall; Call.ToolCallId = TEXT("read-1");
    Call.ToolName = TEXT("Read"); Call.ToolCallKind = TEXT("read"); Call.ToolCallStatus = TEXT("completed"); Call.ToolArguments = TEXT("{\"file_path\":\"Source/Example.cpp\"}");
    Message.ContentBlocks.Add(Call);
    FACPContentBlock Result; Result.Type = EACPContentBlockType::ToolResult; Result.ToolCallId = Call.ToolCallId;
    Result.ToolCallStatus = TEXT("completed"); Result.ToolResultContent = TEXT("line one\nline two\n"); Message.ContentBlocks.Add(Result);
    FACPContentBlock Text; Text.Text = TEXT("The result:\n\n| A | B |\n| --- | --- |\n| one | two |\n\n```cpp\nint Value = 42;\n```\nDone."); Message.ContentBlocks.Add(Text);
    auto User = StagingMessage(TEXT("Please inspect this.")); User.Role = EACPMessageRole::User;
    FTranscriptDocument Expected; Expected.UpdateMessage(User, 1); Expected.UpdateMessage(Message, 3);
    FTranscriptPresentation ExpectedView;
    for (const int32 Part : {-1, 0, 2}) ExpectedView.Toggle({Message.MessageId, Part, -1});
    TArray<FTranscriptBlockPtr> ExpectedRows;
    ExpectedView.Rebuild(Expected, {User.MessageId, Message.MessageId}, ExpectedRows);
    TArray<FTranscriptSourceMessage> Sources; Sources.Add({User, 1}); Sources.Add({Message, 3});
    auto Prepared = PrepareForTest(*this, MoveTemp(Sources));
    if (!Prepared) return false;
    auto Stage = MakeUnique<FTranscriptStaging>(MoveTemp(Prepared.GetValue()), ExpectedView);
    FTranscriptWorkBudget Budget; Budget.MaxOperations = 5; Budget.MaxCharacters = 4096; Budget.MaxSeconds = 0.01;
    int32 Slices; double MaximumMs; bool Quota;
    TestTrue(TEXT("Mixed activity view completes in small slices"), FinishStage(*Stage, Budget, Slices, MaximumMs, Quota));
    TestTrue(TEXT("Mixed content respects all count quotas"), Quota);
    const auto& Actual = Stage->GetRows();
    TestEqual(TEXT("Prepared projection has the same number of rows"), Actual.Num(), ExpectedRows.Num());
    bool Same = Actual.Num() == ExpectedRows.Num();
    for (int32 Index = 0; Index < FMath::Min(Actual.Num(), ExpectedRows.Num()); ++Index)
    {
        const auto& A = Actual[Index]; const auto& B = ExpectedRows[Index];
        Same &= A->Id == B->Id && A->CopyBlockText() == B->CopyBlockText() && A->bStreaming == B->bStreaming;
        Same &= A->Presentation->Kind == B->Presentation->Kind && A->Presentation->bCode == B->Presentation->bCode
            && A->Presentation->bCodeStart == B->Presentation->bCodeStart && A->Presentation->bTable == B->Presentation->bTable
            && A->Presentation->bMarkdown == B->Presentation->bMarkdown && A->Presentation->bDetail == B->Presentation->bDetail
            && A->Presentation->Title.ToString() == B->Presentation->Title.ToString()
            && A->Presentation->Label.ToString() == B->Presentation->Label.ToString();
    }
    TestTrue(TEXT("Prepared and synchronous projection agree on identity, Unicode, markdown, code, tables and activity"), Same);
    TestEqual(TEXT("Full mixed tool content remains copyable"), Stage->GetDocument().CopyMessageText(Message.MessageId), Expected.CopyMessageText(Message.MessageId));
    const auto Estimate = EstimateTranscriptWorkload(Message);
    TestTrue(TEXT("Bounded metadata estimate is complete"), Estimate.bFullyCounted);
    TestEqual(TEXT("Estimate uses actual displayed tool/text source lengths"), Estimate.Characters,
        int64(Expected.CopyMessageText(Message.MessageId).Len()));
    TestEqual(TEXT("Metadata count can be summed across a window"), Estimate.ContentParts, Message.ContentBlocks.Num());
    TestFalse(TEXT("Metadata cap does not scan the remaining parts"), EstimateTranscriptWorkload(Message, 2).bFullyCounted);
    int32 RetireSlices; TestTrue(TEXT("Unpublished complete stage retires"), RetireForTest(*Stage, Budget, RetireSlices));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeChatStagingCancellationTest, "NeoStack.NativeChat.Preparation.CancellationAndReplacement",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeChatStagingCancellationTest::RunTest(const FString&)
{
    auto Message = StagingMessage(FString::ChrN(1024 * 1024, TEXT('x')), true);
    FTranscriptDocument Document;
    TestTrue(TEXT("Huge initial source requests worker preparation"), Document.ClassifyPreparation(Message) == ETranscriptPreparationClass::Background);
    Document.UpdateMessage(Message, 1);
    auto Append = Message; Append.ContentBlocks[0].Text += TEXT(" tail");
    TestTrue(TEXT("Verified true append retains the existing append path"), Document.ClassifyPreparation(Append) == ETranscriptPreparationClass::Synchronous);
    auto Burst = Message; Burst.ContentBlocks[0].Text += FString::ChrN(128 * 1024, TEXT('y'));
    TestTrue(TEXT("A large append burst is prepared off-thread too"), Document.ClassifyPreparation(Burst) == ETranscriptPreparationClass::Background);
    auto RoleChange = Message; RoleChange.Role = EACPMessageRole::User;
    TestTrue(TEXT("A huge role correction does not synchronously visit every block"), Document.ClassifyPreparation(RoleChange) == ETranscriptPreparationClass::Background);
    auto Correction = Append; Correction.ContentBlocks[0].Text[0] = TEXT('y');
    TestTrue(TEXT("Growing correction is not mistaken for append"), Document.ClassifyPreparation(Correction) == ETranscriptPreparationClass::Background);
    Correction = Message; Correction.ContentBlocks[0].Text[1] = TEXT('z');
    TestTrue(TEXT("Equal-length correction requests background preparation"), Document.ClassifyPreparation(Correction) == ETranscriptPreparationClass::Background);
    Correction.ContentBlocks[0].Text = TEXT("short replacement");
    TestTrue(TEXT("Shrinking a huge old view also retires it off the update path"), Document.ClassifyPreparation(Correction) == ETranscriptPreparationClass::Background);
    auto Status = Message; Status.bIsStreaming = false;
    TestTrue(TEXT("Status-only changes do not restart preparation"), Document.ClassifyPreparation(Status) == ETranscriptPreparationClass::Synchronous);

    FTranscriptPresentation Presentation;
    TArray<FTranscriptSourceMessage> Sources; Sources.Add({Message, 2});
    auto Prepared = PrepareForTest(*this, MoveTemp(Sources));
    if (!Prepared) return false;
    auto Stage = MakeUnique<FTranscriptStaging>(MoveTemp(Prepared.GetValue()), Presentation);
    FTranscriptWorkBudget Budget; Budget.MaxOperations = 3; Budget.MaxCharacters = 4096; Budget.MaxSeconds = 0.01;
    Stage->Drain(Budget);
    Presentation.Toggle({Message.MessageId, -1, -1});
    TestTrue(TEXT("An expansion change makes in-flight projection obsolete"), Stage->Drain(Budget) == ETranscriptStageResult::Obsolete);
    TArray<FTranscriptBlockPtr> Rows;
    TestFalse(TEXT("Obsolete partial view cannot publish"), Stage->Publish(Document, Presentation, Rows));
    int32 RetireSlices;
    TestTrue(TEXT("Canceled partial rows and unconsumed plain data retire incrementally"), RetireForTest(*Stage, Budget, RetireSlices));
    TestTrue(TEXT("Retirement itself requires multiple bounded slices"), RetireSlices > 1);

    FNativeChatBackgroundJobs Jobs; FBackgroundJobScope Scope;
    Jobs.Start(1, 4); Scope.Cancel();
    auto Called = MakeShared<std::atomic<bool>, ESPMode::ThreadSafe>(false);
    auto Future = Jobs.Submit<FPreparedTranscriptWindow>(Scope, [Called](const FBackgroundJobCancellation& Cancel)
    {
        Called->store(true); TArray<FTranscriptSourceMessage> Empty;
        return PrepareTranscriptWindow(MoveTemp(Empty), Cancel);
    });
    TestTrue(TEXT("Rejected preparation resolves without scheduling UI work"), Future.WaitFor(FTimespan::FromSeconds(5)));
    if (Future.IsReady()) TestFalse(TEXT("Canceled job has no eligible prepared result"), Future.Consume().IsSet());
    Jobs.Shutdown(); TestFalse(TEXT("Canceled preparation callback never ran"), Called->load());
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeChatStagingPreviewLifecycleTest, "NeoStack.NativeChat.Preparation.PreviewLifecycle",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeChatStagingPreviewLifecycleTest::RunTest(const FString&)
{
    const auto Result = ExerciseTranscriptPreparationForTest();
    TestTrue(TEXT("Late prepared result cannot publish into another selected chat"), Result.bOldSessionIgnored);
    TestTrue(TEXT("Late prepared result cannot publish into a newer page generation"), Result.bOldPageIgnored);
    TestTrue(TEXT("Current owned snapshot installs through actual Preview tick"), Result.bSnapshotInstalled);
    TestTrue(TEXT("A notification after capture stays dirty after snapshot publication"), Result.bNewerDirtyRevisionPreserved);
    TestTrue(TEXT("Expansion changed after Ready reschedules instead of spinning forever"), Result.bObsoleteReadyStageRescheduled);
    TestTrue(TEXT("Publication cannot re-enter the old deferred whole-window projection"), Result.bDeferredProjectionCleared);
    TestTrue(TEXT("Panel shutdown rejects late completion and leaves no wake request"), Result.bShutdownCancelsPreparation);
    return true;
}
}
#endif
