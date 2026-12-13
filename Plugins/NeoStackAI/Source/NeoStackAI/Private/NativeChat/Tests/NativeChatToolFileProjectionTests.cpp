// Copyright 2026 Betide Studio. All Rights Reserved.
#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "Misc/Paths.h"
#include "NativeChat/NativeChatStaging.h"
#include "NativeChat/NativeChatToolDetail.h"
#include "Dom/JsonObject.h"
#include "Serialization/JsonWriter.h"
#include "Serialization/JsonSerializer.h"

namespace
{
FString FileArguments(const FString& Path)
{
    const auto Object = MakeShared<FJsonObject>(); Object->SetStringField(TEXT("file_path"), Path);
    FString Json; FJsonSerializer::Serialize(Object, TJsonWriterFactory<>::Create(&Json)); return Json;
}
NeoStackNativeChat::FTranscriptBlockPtr ToolHeader(const TArray<NeoStackNativeChat::FTranscriptBlockPtr>& Rows, int32 Part)
{
    using namespace NeoStackNativeChat;
    for (const auto& Row : Rows)
        if (Row->Id.PartIndex == Part && Row->Presentation && Row->Presentation->Kind == ETranscriptRowKind::Tool) return Row;
    return nullptr;
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeToolFileProjectionTest, "NeoStack.NativeChat.Presentation.ToolFileTargets",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeToolFileProjectionTest::RunTest(const FString&)
{
    using namespace NeoStackNativeChat;
    FString Target = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / TEXT("NativeChat/source.cpp"));
    FPaths::NormalizeFilename(Target);
    FString ChangedTarget = FPaths::GetPath(Target) / TEXT("other.cpp");
    FACPChatMessage Message; Message.Role = EACPMessageRole::Assistant; Message.bIsStreaming = true;
    FACPContentBlock Call; Call.Type = EACPContentBlockType::ToolCall; Call.ToolCallId = TEXT("read-one");
    Call.ToolName = TEXT("Read"); Call.ToolCallKind = TEXT("read"); Call.ToolArguments = FileArguments(Target);
    Message.ContentBlocks.Add(Call);
    FACPContentBlock Result; Result.Type = EACPContentBlockType::ToolResult; Result.ToolCallId = Call.ToolCallId;
    Result.ToolCallKind = TEXT("read"); Result.ToolResultContent = FileArguments(ChangedTarget);
    Message.ContentBlocks.Add(Result);
    Result.ToolCallId = TEXT("orphan"); Message.ContentBlocks.Add(Result);
    Call.ToolCallId = TEXT("exec"); Call.ToolCallKind = TEXT("execute"); Message.ContentBlocks.Add(Call);
    Message.ContentBlocks.Last().ParentToolCallId = TEXT("read-one");

    FTranscriptDocument Document; FTranscriptPresentation View; TArray<FTranscriptBlockPtr> Rows;
    // Collapsed receipts fold their steps into body rows; open the receipt to
    // project the tool headers themselves.
    View.Toggle({Message.MessageId, -1, -1});
    Document.UpdateMessage(Message, 1); View.Rebuild(Document, {Message.MessageId}, Rows);
    const auto Read = ToolHeader(Rows, 0), Orphan = ToolHeader(Rows, 2), Exec = ToolHeader(Rows, 3);
    if (!TestTrue(TEXT("Live projection exposes all three tool headers"), Read && Orphan && Exec)) return false;
    TestEqual(TEXT("Paired output cannot replace the call's file target"), Read->Presentation->FilePath, Target);
    TestTrue(TEXT("A result JSON object cannot become a file target"), Orphan->Presentation->FilePath.IsEmpty());
    TestTrue(TEXT("An execute argument cannot become a file target"), Exec->Presentation->FilePath.IsEmpty());

    Message.ContentBlocks[0].ToolArguments = FileArguments(ChangedTarget);
    Document.UpdateMessage(Message, 2); View.Rebuild(Document, {Message.MessageId}, Rows);
    TestTrue(TEXT("Tool metadata updates retain the header object"), ToolHeader(Rows, 0) == Read);
    TestEqual(TEXT("Updated call arguments replace the old file target"), Read->Presentation->FilePath, ChangedTarget);

    FNativeChatBackgroundJobs Jobs; FBackgroundJobScope Scope;
    if (!TestTrue(TEXT("Isolated worker starts"), Jobs.Start(1, 4))) return false;
    TArray<FTranscriptSourceMessage> Sources; Sources.Add({Message, 2});
    auto Future = Jobs.Submit<FPreparedTranscriptWindow>(Scope,
        [Sources = MoveTemp(Sources)](const FBackgroundJobCancellation& Cancellation) mutable
        { return PrepareTranscriptWindow(MoveTemp(Sources), Cancellation); });
    const bool Ready = Future.WaitFor(FTimespan::FromSeconds(5));
    TOptional<FPreparedTranscriptWindow> Prepared;
    if (Ready) Prepared = Future.Consume();
    Jobs.Shutdown();
    if (!TestTrue(TEXT("Worker returns an owned prepared window"), Prepared.IsSet() && !Prepared->bCancelled)) return false;
    FTranscriptDocument StagedDocument; FTranscriptPresentation StagedView; TArray<FTranscriptBlockPtr> StagedRows;
    StagedView.Toggle({Message.MessageId, -1, -1});
    FTranscriptStaging Stage(MoveTemp(Prepared.GetValue()), StagedView);
    ETranscriptStageResult State = ETranscriptStageResult::Pending;
    FTranscriptWorkBudget Budget; Budget.MaxOperations = 17; Budget.MaxCharacters = 8192;
    for (int32 Slice = 0; State == ETranscriptStageResult::Pending && Slice < 1000; ++Slice) State = Stage.Drain(Budget);
    if (!TestTrue(TEXT("Bounded staging reaches publication"), State == ETranscriptStageResult::Ready
        && Stage.Publish(StagedDocument, StagedView, StagedRows))) return false;
    for (int32 Part : {0, 2, 3})
    {
        const auto Actual = ToolHeader(StagedRows, Part), Expected = ToolHeader(Rows, Part);
        if (TestTrue(TEXT("Staged and ordinary tool headers exist"), Actual && Expected))
        {
            TestEqual(TEXT("Staging preserves the same eligibility and exact target"), Actual->Presentation->FilePath, Expected->Presentation->FilePath);
            TestEqual(TEXT("Staging preserves actual parent identity"), Actual->Presentation->ParentToolId, Expected->Presentation->ParentToolId);
            TestEqual(TEXT("Staging preserves actual child count"), Actual->Presentation->ChildToolCount, Expected->Presentation->ChildToolCount);
            const auto ActualDetail = SnapshotNativeToolDetail(Actual->Presentation->ToolInput, Actual->Presentation->ToolOutput);
            const auto ExpectedDetail = SnapshotNativeToolDetail(Expected->Presentation->ToolInput, Expected->Presentation->ToolOutput);
            TestEqual(TEXT("Staging preserves exact recorded input"), ActualDetail.Input, ExpectedDetail.Input);
            TestEqual(TEXT("Staging preserves exact recorded output"), ActualDetail.Output, ExpectedDetail.Output);
        }
    }
    Message.ContentBlocks[0].ToolCallKind = TEXT("execute");
    Document.UpdateMessage(Message, 3); View.Rebuild(Document, {Message.MessageId}, Rows);
    TestTrue(TEXT("An ineligible metadata replacement clears a reused header target"), ToolHeader(Rows, 0) == Read && Read->Presentation->FilePath.IsEmpty());
    return true;
}
#endif
