// Copyright 2026 Betide Studio. All Rights Reserved.
#include "NativeChat/NativeChatSessionExport.h"
#include "NativeChat/NativeChatSessionActions.h"
#include "NativeChat/NativeChatBackgroundJobs.h"
#include "ACPSessionManager.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "HAL/Event.h"
#include "HAL/FileManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/Paths.h"
#include <atomic>

namespace NeoStackNativeChat
{
namespace
{
struct FExportOwnerGate
{
    FEventRef Started{EEventMode::ManualReset};
    FEventRef Release{EEventMode::ManualReset};
    std::atomic<bool> bTimedOut{false}, bQueuedBodyRan{false};
};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeSessionExportOwnershipTest, "NeoStack.NativeChat.Sessions.ExportOwnership",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeSessionExportOwnershipTest::RunTest(const FString&)
{
    FACPSessionMetadata Metadata;
    Metadata.SessionId = TEXT("isolated-export-owner"); Metadata.Title = TEXT("Isolated owner fixture");
    const FString TestRoot = FPaths::ProjectIntermediateDir() / TEXT("NativeSessionExportTests");
    FString Error, WaitingPath;
    {
        // Equivalent to shutdown while only the operation owns the writer and
        // the runtime page callback is still pending with a weak operation ref.
        auto Waiting = MakeShared<FNativeTranscriptExport, ESPMode::ThreadSafe>();
        if (!TestTrue(TEXT("Create waiting export fixture"), StartTranscriptExport(*Waiting, Metadata, Error, TestRoot))) return false;
        WaitingPath = Waiting->MarkdownTemporary;
        TestTrue(TEXT("Pending export has an owned partial file"), IFileManager::Get().FileExists(*WaitingPath));
    }
    TestFalse(TEXT("Dropping the last pending-callback owner removes unpublished files"), IFileManager::Get().FileExists(*WaitingPath));

    FNativeChatBackgroundJobs Jobs;
    if (!TestTrue(TEXT("Start isolated export worker"), Jobs.Start(1, 4))) return false;
    FBackgroundJobScope Scope;
    auto Gate = MakeShared<FExportOwnerGate, ESPMode::ThreadSafe>();
    TSharedPtr<FNativeTranscriptExport, ESPMode::ThreadSafe> Writing = MakeShared<FNativeTranscriptExport, ESPMode::ThreadSafe>();
    if (!TestTrue(TEXT("Create in-flight writer fixture"), StartTranscriptExport(*Writing, Metadata, Error, TestRoot))) { Jobs.Shutdown(); return false; }
    const FString WritingPath = Writing->MarkdownTemporary;
    auto InFlight = Jobs.Submit<bool>(Scope, [Data = Writing, Gate](const FBackgroundJobCancellation&)
    {
        Gate->Started->Trigger();
        if (!Gate->Release->Wait(5000)) Gate->bTimedOut.store(true);
        // Deliberately ignore cancellation to model I/O already in progress.
        // The service still owns this capture until the complete body returns.
        return !Data->Directory.IsEmpty();
    });
    if (!TestTrue(TEXT("Writer reaches controlled in-flight boundary"), Gate->Started->Wait(5000)))
    { Gate->Release->Trigger(); Jobs.Shutdown(); return false; }
    Scope.Cancel(); Writing.Reset();
    TestTrue(TEXT("Closing operation cannot delete files under an active writer"), IFileManager::Get().FileExists(*WritingPath));
    Gate->Release->Trigger();
    TestTrue(TEXT("Canceled in-flight writer settles"), InFlight.WaitFor(FTimespan::FromSeconds(5)));
    Jobs.Shutdown(); // capture destruction, not future readiness, is the barrier
    TestFalse(TEXT("Last worker capture cleans files before service shutdown returns"), IFileManager::Get().FileExists(*WritingPath));
    TestFalse(TEXT("In-flight fixture did not time out"), Gate->bTimedOut.load());

    if (!TestTrue(TEXT("Restart isolated worker for queued cancellation"), Jobs.Start(1, 4))) return false;
    FBackgroundJobScope BlockerScope, QueuedScope;
    Gate = MakeShared<FExportOwnerGate, ESPMode::ThreadSafe>();
    auto Blocker = Jobs.Submit<bool>(BlockerScope, [Gate](const FBackgroundJobCancellation&)
    {
        Gate->Started->Trigger();
        if (!Gate->Release->Wait(5000)) Gate->bTimedOut.store(true);
        return true;
    });
    if (!TestTrue(TEXT("Worker is occupied before enqueueing export"), Gate->Started->Wait(5000)))
    { Gate->Release->Trigger(); Jobs.Shutdown(); return false; }
    TSharedPtr<FNativeTranscriptExport, ESPMode::ThreadSafe> Queued = MakeShared<FNativeTranscriptExport, ESPMode::ThreadSafe>();
    if (!TestTrue(TEXT("Create queued writer fixture"), StartTranscriptExport(*Queued, Metadata, Error, TestRoot)))
    { Gate->Release->Trigger(); Jobs.Shutdown(); return false; }
    const FString QueuedPath = Queued->MarkdownTemporary;
    auto Abandoned = Jobs.Submit<bool>(QueuedScope, [Data = Queued, Gate](const FBackgroundJobCancellation&)
    { Gate->bQueuedBodyRan.store(true); return !Data->Directory.IsEmpty(); });
    QueuedScope.Cancel(); Queued.Reset();
    Gate->Release->Trigger();
    TestTrue(TEXT("Canceled queued export resolves"), Abandoned.WaitFor(FTimespan::FromSeconds(5)));
    Jobs.Shutdown();
    TestFalse(TEXT("Queued export body never ran"), Gate->bQueuedBodyRan.load());
    TestFalse(TEXT("Even a skipped body releases and cleans its unpublished files"), IFileManager::Get().FileExists(*QueuedPath));
    TestFalse(TEXT("Queued fixture did not time out"), Gate->bTimedOut.load());

    FString PublishedPath, PublishedDirectory;
    {
        auto Published = MakeShared<FNativeTranscriptExport, ESPMode::ThreadSafe>();
        if (!TestTrue(TEXT("Create completed export fixture"), StartTranscriptExport(*Published, Metadata, Error, TestRoot))) return false;
        if (!TestTrue(TEXT("Publish final Markdown"), FinishTranscriptExport(*Published, false, Error))) return false;
        PublishedPath = Published->MarkdownPath; PublishedDirectory = Published->Directory;
    }
    TestTrue(TEXT("Last-owner cleanup never removes a completed export"), IFileManager::Get().FileExists(*PublishedPath));
    IFileManager::Get().Delete(*PublishedPath);
    IFileManager::Get().DeleteDirectory(*PublishedDirectory, false, false);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeSessionActionCompletionTest, "NeoStack.NativeChat.Sessions.CompletionIsolation",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeSessionActionCompletionTest::RunTest(const FString&)
{
    TestTrue(TEXT("Old runtime pages cannot enter a retried, aborting or shut-down operation"), ExerciseNativeSessionActionCompletionIsolationForTest());
    FString Error;
    TestFalse(TEXT("Checked rename rejects missing identity before any store access"), FACPSessionManager::Get().TrySetCustomTitle(FString(), TEXT("Name"), Error));
    TestFalse(TEXT("Checked rename returns the failure reason to its caller"), Error.IsEmpty());
    TestFalse(TEXT("Checked rename rejects oversized titles before any store access"), FACPSessionManager::Get().TrySetCustomTitle(TEXT("unused-fixture"), FString::ChrN(201, TEXT('x')), Error));
    return true;
}
}
#endif
