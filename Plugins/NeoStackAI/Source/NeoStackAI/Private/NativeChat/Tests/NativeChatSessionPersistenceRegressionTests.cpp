// Copyright 2026 Betide Studio. All Rights Reserved.
#if WITH_DEV_AUTOMATION_TESTS
#include "ACPSessionManager.h"
#include "AgentService.h"
#include "AgentRuntime/PromptImagePersistence.h"
#include "AgentRuntime/PromptImageCapture.h"
#include "AgentRuntime/PromptPresentation.h"
#include "Async/TaskGraphInterfaces.h"
#include "Chat/ChatHistoryProducer.h"
#include "Chat/ChatStore.h"
#include "HAL/PlatformProcess.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "Misc/ScopeLock.h"
#include "SQLiteDatabase.h"
#include "IImageWrapperModule.h"
#include "ImageCore.h"
#include "Modules/ModuleManager.h"
#include "HAL/FileManager.h"
#include "HAL/Event.h"
#include "Misc/Base64.h"
#include "Misc/Paths.h"
#include "Misc/FileHelper.h"

// The manager, producer, token acquisition and SQLite sink are production code.
// Only the store identity and explicit pump are owned by this fixture.
class FNativeHistoryPersistenceFixture
{
public:
    FNativeHistoryPersistenceFixture() : Manager(false)
    {
        Store.Database = MakeUnique<FSQLiteDatabase>();
        bReady = Store.Database->Open(TEXT(":memory:"));
        if (!bReady) return;
        Store.bInitialized = true;
        bReady = Store.CreateSchema();
        Manager.bFixtureWithoutStorage = false;
        Manager.HistoryProducer = MakeUnique<FNeoStackHistoryProducer>(
            [this](const FString& Id, int32 Index, FACPChatMessage& Out)
            {
                FScopeLock Lock(&Manager.SessionLock);
                const auto* Session = Manager.ActiveSessions.Find(Id);
                if (!Session || !Session->Messages.IsValidIndex(Index)) return false;
                Out = Session->Messages[Index]; return true;
            }, &Store);
    }
    ~FNativeHistoryPersistenceFixture()
    {
        Manager.ShutdownPersistence();
        // Message/session delegates capture the private manager pointer.
        FTaskGraphInterface::Get().ProcessThreadUntilIdle(ENamedThreads::GameThread);
        Store.Shutdown();
    }
    bool Wait(TFunctionRef<bool()> Done)
    {
        const double Deadline = FPlatformTime::Seconds() + 5;
        do
        {
            Manager.PollHistoryImagePersistence();
            Manager.PumpHistoryPersistence();
            FTaskGraphInterface::Get().ProcessThreadUntilIdle(ENamedThreads::GameThread);
            if (Done()) return true;
            FPlatformProcess::SleepNoStats(.001f);
        } while (FPlatformTime::Seconds() < Deadline);
        return false;
    }
    bool Resume(const FString& Id, FString& Error) { return Manager.ResumeSessionFromStore(Id, Store, &Error); }
    void BindImages(NeoStackPromptImages::FPersistence& Service, TFunction<void()> BeforePoll = {})
    {
        Manager.ImagePersistenceQueueForTest = [&Service](const FString& Id, int32 Index, const FGuid& MessageId, const FACPToolResultImage& Image, EACPUserImageSaveState* State)
        { return Service.Queue(Id, Index, MessageId, Image, State); };
        Manager.ImagePersistencePollForTest = [&Service, BeforePoll = MoveTemp(BeforePoll)]
        { if (BeforePoll) BeforePoll(); Service.Poll(0); return Service.PendingForTest() > 0; };
    }
    void UnbindImages() { Manager.ImagePersistenceQueueForTest = {}; Manager.ImagePersistencePollForTest = {}; }
    bool Sql(const TCHAR* Text) { return Store.Database->Execute(Text); }
    FACPSessionManager Manager;
    FNeoStackChatStore Store;
    bool bReady = false;
};

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeAsyncClosePersistenceRegression, "NeoStack.NativeChat.Sessions.AsyncClosePersistence",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeAsyncClosePersistenceRegression::RunTest(const FString&)
{
    FNativeHistoryPersistenceFixture F;
    if (!TestTrue(TEXT("Isolated SQLite schema is ready"), F.bReady)) return false;
    struct FResult { int32 Calls = 0; bool Saved = false; bool ActiveAtCompletion = false; bool ClosingAtCompletion = false; FString Error; };
    for (const bool FailFirst : {false, true})
    {
        const FString Id = F.Manager.CreateSession(TEXT("isolated-persistence-agent"));
        TestTrue(TEXT("Fresh provider binding follows the same ordered producer"), F.Manager.QueueProviderBinding(Id, TEXT("fixture-provider"), TEXT("acp"), TEXT("fixture-agent"), TEXT("{}"), TEXT("{}"), TEXT("ready")));
        if (FailFirst && !TestTrue(TEXT("Install actual SQLite failure for only this owner"), F.Sql(*FString::Printf(TEXT(
            "CREATE TRIGGER fixture_fail_row BEFORE INSERT ON chat_messages_v2 WHEN NEW.session_id='%s' BEGIN SELECT RAISE(ABORT, 'fixture row failure'); END;"), *Id)))) return false;
        F.Manager.AddUserMessage(Id, TEXT("Keep the exact received response."));
        const int32 Tail = F.Manager.StartAssistantMessage(Id);
        F.Manager.AppendStreamingText(Id, Tail, EACPContentBlockType::Text, TEXT("first "));
        auto Result = MakeShared<FResult>(); FString Error;
        const auto Completion = [Result, Manager = &F.Manager, Id](bool Saved, const FString& Failure)
        {
            ++Result->Calls; Result->Saved = Saved; Result->Error = Failure;
            Result->ActiveAtCompletion = Manager->GetActiveSession(Id) != nullptr;
            Result->ClosingAtCompletion = Manager->IsSessionClosing(Id);
        };
        TestTrue(TEXT("Close accepts an asynchronous checkpoint"), F.Manager.RequestCloseSession(Id, Completion, Error));
        TestEqual(TEXT("Admission never reports a durable completion"), Result->Calls, 0);
        TestTrue(TEXT("The in-memory owner remains until its checkpoint"), F.Manager.GetActiveSession(Id) != nullptr);
        // Models output already accepted by the provider before its stop arrives.
        F.Manager.AppendStreamingText(Id, Tail, EACPContentBlockType::Text, TEXT("last received tail"));
        if (!TestTrue(TEXT("Close checkpoint produces a completion"), F.Wait([Result] { return Result->Calls != 0; }))) return false;
        if (FailFirst)
        {
            TestFalse(TEXT("A real SQLite failure is not reported as saved"), Result->Saved);
            TestTrue(TEXT("Failure callback can query the retained owner after gate release"), Result->ActiveAtCompletion && !Result->ClosingAtCompletion);
            TestTrue(TEXT("Failed close retains the exact active owner and error"), F.Manager.GetActiveSession(Id) && !Result->Error.IsEmpty());
            TestFalse(TEXT("Failed close clears its closing admission gate"), F.Manager.IsSessionClosing(Id));
            const FString OtherId = F.Manager.CreateSession(TEXT("unrelated-persistence-agent"));
            F.Manager.AddUserMessage(OtherId, TEXT("Unrelated history still saves."));
            const auto Other = MakeShared<FResult>();
            TestTrue(TEXT("Unrelated close is admitted while failed owner is retained"), F.Manager.RequestCloseSession(OtherId,
                [Other](bool Saved, const FString& Failure) { ++Other->Calls; Other->Saved = Saved; Other->Error = Failure; }, Error));
            TestTrue(TEXT("A failed SQLite owner does not block another owner"), F.Wait([Other] { return Other->Calls != 0; }) && Other->Saved);
            if (!TestTrue(TEXT("Restore SQLite writes"), F.Sql(TEXT("DROP TRIGGER fixture_fail_row;")))) return false;
            Result = MakeShared<FResult>();
            TestTrue(TEXT("A new explicit close retries retained dirty history"), F.Manager.RequestCloseSession(Id,
                [Result, Manager = &F.Manager, Id](bool Saved, const FString& Failure)
                { ++Result->Calls; Result->Saved = Saved; Result->Error = Failure; Result->ActiveAtCompletion = Manager->GetActiveSession(Id) != nullptr; Result->ClosingAtCompletion = Manager->IsSessionClosing(Id); }, Error));
            if (!TestTrue(TEXT("Retry finishes"), F.Wait([Result] { return Result->Calls != 0; }))) return false;
        }
        TestTrue(TEXT("Durable close reports success exactly once"), Result->Saved && Result->Calls == 1);
        TestFalse(TEXT("Success callback sees the owner retired and gate released"), Result->ActiveAtCompletion || Result->ClosingAtCompletion);
        TestNull(TEXT("Only the saved owner is retired"), F.Manager.GetActiveSession(Id));
        TArray<FACPChatMessage> Stored;
        if (!TestTrue(TEXT("Read actual committed transcript"), F.Store.LoadMessages(Id, Stored))) return false;
        if (!TestEqual(TEXT("Both user and assistant rows survive"), Stored.Num(), 2)) return false;
        TestFalse(TEXT("Closed assistant row is sealed"), Stored[1].bIsStreaming);
        FString Text;
        for (const auto& Block : Stored[1].ContentBlocks) { Text += Block.Text; TestFalse(TEXT("Closed content is sealed"), Block.bIsStreaming); }
        TestEqual(TEXT("Late accepted tail is durable without duplication"), Text, FString(TEXT("first last received tail")));
    }
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeInactiveMutationAdmissionRegression, "NeoStack.NativeChat.Sessions.InactiveMutationAdmission",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeInactiveMutationAdmissionRegression::RunTest(const FString&)
{
    FNativeHistoryPersistenceFixture F;
    if (!TestTrue(TEXT("Isolated store ready"), F.bReady)) return false;
    const FString Id = FGuid::NewGuid().ToString();
    FACPSessionMetadata Metadata; Metadata.SessionId = Id; Metadata.AgentName = TEXT("fixture");
    Metadata.CreatedAt = Metadata.LastModifiedAt = FDateTime::Now();
    TestTrue(TEXT("Seed only an inactive stored session"), F.Store.UpsertSession(Metadata));
    FString Error;
    TestTrue(TEXT("Inactive mutation reserves its identity"), F.Manager.BeginSessionMutation(Id, Error));
    TestTrue(TEXT("Reservation participates in shared admission state"), F.Manager.IsSessionPersistenceBusy(Id));
    TestFalse(TEXT("Resume cannot race an inactive mutation"), F.Resume(Id, Error));
    TestNull(TEXT("Rejected resume creates no active owner"), F.Manager.GetActiveSession(Id));
    F.Manager.EndSessionMutation(Id);
    TestTrue(TEXT("Resume is available after reservation release"), F.Resume(Id, Error));

    // SendPrompt uses the shared singleton gate. Reserve a fresh nonexistent ID
    // only; rejection happens before any session/provider/store creation.
    const FString AdmissionId = FGuid::NewGuid().ToString();
    auto& Shared = FACPSessionManager::Get();
    if (!TestTrue(TEXT("Reserve isolated service-admission identity"), Shared.BeginSessionMutation(AdmissionId, Error))) return false;
    ON_SCOPE_EXIT { Shared.EndSessionMutation(AdmissionId); };
    const FString Reply = FAgentService::Get().SendPrompt(AdmissionId, TEXT("must not reach a provider"));
    TestTrue(TEXT("Actual SendPrompt rejects the mutation reservation first"), Reply.Contains(TEXT("session_action_pending")));
    TestNull(TEXT("Rejected send never creates a live session"), Shared.GetActiveSession(AdmissionId));
    return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeInitialPersistenceOwnershipRegression, "NeoStack.NativeChat.Sessions.InitialPersistenceOwnership",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeInitialPersistenceOwnershipRegression::RunTest(const FString&)
{
    FNativeHistoryPersistenceFixture F;
    if (!TestTrue(TEXT("Isolated store ready"), F.bReady)) return false;
    const FString Id = FGuid::NewGuid().ToString();
    FACPSessionMetadata Metadata; Metadata.SessionId = Id; Metadata.AgentName = TEXT("fixture"); Metadata.MessageCount = 1;
    Metadata.CreatedAt = Metadata.LastModifiedAt = FDateTime::Now();
    FACPChatMessage Original; Original.Role = EACPMessageRole::Assistant;
    FACPContentBlock Block; Block.Type = EACPContentBlockType::Text; Block.Text = TEXT("original-baseline"); Original.ContentBlocks.Add(Block);
    if (!TestTrue(TEXT("Persist original history"), F.Store.UpsertSession(Metadata) && F.Store.SaveMessage(Id, 0, Original))) return false;
    FString Error;
    if (!TestTrue(TEXT("Real resume reads the stored version before any producer pump"), F.Resume(Id, Error))) return false;
    auto* Active = F.Manager.GetActiveSession(Id);
    if (!TestTrue(TEXT("Resume retained the original row"), Active && Active->Messages.Num() == 1)) return false;
    FACPChatMessage Stale = Active->Messages[0];
    Active->bIsLoadingHistory = false; // Provider readiness; no external provider is invoked by this fixture.
    TestTrue(TEXT("Resumed binding stays queued behind its loaded ownership"), F.Manager.QueueProviderBinding(Id, TEXT("fixture-provider"), TEXT("acp"), TEXT("fixture-agent"), TEXT("{}"), TEXT("{}"), TEXT("ready")));
    if (!TestTrue(TEXT("External SQL edit bypasses local ownership helpers"), F.Sql(*FString::Printf(TEXT(
        "UPDATE chat_messages_v2 SET message_json=replace(message_json,'original-baseline','external-newer-version') WHERE session_id='%s';"), *Id)))) return false;
    Stale.ContentBlocks[0].Text = TEXT("stale-local-overwrite");
    F.Manager.UpdateMessage(Id, 0, Stale);
    if (!TestTrue(TEXT("First producer write rejects the changed loaded baseline"), F.Wait([&F, &Id]
        { return !F.Manager.GetSessionPersistenceError(Id).IsEmpty(); }))) return false;
    TArray<FACPChatMessage> Stored;
    if (!TestTrue(TEXT("Newer external history remains readable"), F.Store.LoadMessages(Id, Stored)) ||
        !TestEqual(TEXT("External transcript row count remains exact"), Stored.Num(), 1)) return false;
    TestEqual(TEXT("First write never adopts a newer baseline to overwrite it"), Stored[0].ContentBlocks[0].Text, FString(TEXT("external-newer-version")));
    TestTrue(TEXT("Rejected local owner remains available for explicit recovery"), F.Manager.GetActiveSession(Id) != nullptr);
    AddExpectedError(TEXT("History shutdown completed with unsaved rows"), EAutomationExpectedErrorFlags::Contains, 1);
    TestFalse(TEXT("Shutdown honestly reports the unresolved ownership conflict"), F.Manager.ShutdownPersistence());
    return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeAcceptedImageCloseRegression, "NeoStack.NativeChat.Sessions.AcceptedImageCloseAndShutdown",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeAcceptedImageCloseRegression::RunTest(const FString&)
{
    // LoadMessages hydrates through the canonical store image directory. Use
    // only a fresh fixture session beneath it, never a parallel service root.
    const FString Root = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / TEXT("NeoStackAI/ChatImages"));
    auto& Module = FModuleManager::LoadModuleChecked<IImageWrapperModule>(TEXT("ImageWrapper"));
    TArray<FColor> Pixels; Pixels.Init(FColor(35, 150, 220, 255), 8 * 4);
    TArray64<uint8> Png; Module.CompressImage(Png, EImageFormat::PNG, FImageView(Pixels.GetData(), 8, 4));
    if (!TestTrue(TEXT("Real image fixture is encoded"), !Png.IsEmpty())) return false;
    for (const bool Shutdown : {false, true})
    {
        FNativeHistoryPersistenceFixture F;
        if (!TestTrue(TEXT("Image store schema ready"), F.bReady)) return false;
        const FString Id = F.Manager.CreateSession(TEXT("image-close-fixture"));
        const FString OwnedDirectory = Root / Id;
        if (!TestTrue(TEXT("Create fresh canonical fixture image directory"), FPaths::IsUnderDirectory(OwnedDirectory, Root)
            && !IFileManager::Get().DirectoryExists(*OwnedDirectory) && IFileManager::Get().MakeDirectory(*OwnedDirectory, true))) return false;
        ON_SCOPE_EXIT
        {
            FGuid Parsed;
            if (FPaths::IsUnderDirectory(OwnedDirectory, Root) && FGuid::Parse(FPaths::GetCleanFilename(OwnedDirectory), Parsed))
                IFileManager::Get().DeleteDirectory(*OwnedDirectory, false, true);
        };
        NeoStackPromptImages::FPersistence Service(F.Manager, F.Store, Module, Root);
        FEvent* Held = FPlatformProcess::GetSynchEventFromPool(true);
        FEvent* Release = FPlatformProcess::GetSynchEventFromPool(true);
        bool DrainingShutdown = false, ReleasedByShutdownPump = false;
        F.BindImages(Service, [&]
        { if (DrainingShutdown) { ReleasedByShutdownPump = true; Release->Trigger(); } });
        Service.BeforeCommitForTest = [Held, Release](const NeoStackNativeChat::FBackgroundJobCancellation& Cancel)
        {
            Held->Trigger(); const double Deadline = FPlatformTime::Seconds() + 5;
            while (!Cancel.IsCancelled() && !Release->Wait(10) && FPlatformTime::Seconds() < Deadline) {}
        };
        ON_SCOPE_EXIT
        {
            Release->Trigger(); F.Manager.ShutdownPersistence(); Service.Shutdown(); F.UnbindImages();
            FPlatformProcess::ReturnSynchEventToPool(Held); FPlatformProcess::ReturnSynchEventToPool(Release);
        };
        FACPAgentPrompt Prompt; Prompt.Text = TEXT("Retain accepted image.");
        FACPContextAttachment Attachment; Attachment.Type = EACPAttachmentType::ImageAsset;
        Attachment.ImageAttachment.ImageBase64 = FBase64::Encode(Png.GetData(), static_cast<uint32>(Png.Num()));
        Attachment.ImageAttachment.MimeType = TEXT("image/png"); Attachment.ImageAttachment.DisplayName = TEXT("owned.png");
        Attachment.ImageAttachment.Width = 8; Attachment.ImageAttachment.Height = 4;
        Prompt.Attachments.Add(MoveTemp(Attachment)); FString Error;
        Prompt.Presentation = NeoStackPromptPresentation::Capture(Prompt, Prompt.Text, {}, false, Error);
        if (!TestTrue(TEXT("Capture actual accepted image presentation"), Prompt.Presentation.IsValid())) return false;
        F.Manager.AddUserMessage(Id, Prompt.Text, {}, FString(), false, Prompt.Presentation, NeoStackPromptImages::TakeAcceptedImages(Prompt));
        const auto Completions = MakeShared<int32>(0); const auto Saved = MakeShared<bool>(false);
        TestTrue(TEXT("Close with accepted image is admitted"), F.Manager.RequestCloseSession(Id,
            [Completions, Saved](bool Ok, const FString&) { ++*Completions; *Saved = Ok; }, Error));
        if (!TestTrue(TEXT("Real image worker reaches its before-commit hold"), F.Wait([Held] { return Held->Wait(0); }))) return false;
        // Drive multiple actual manager passes while the accepted worker is held.
        for (int32 I = 0; I < 4; ++I) F.Wait([] { return true; });
        TestEqual(TEXT("Checkpoint cannot complete close before image commit"), *Completions, 0);
        TestTrue(TEXT("Held image preserves its in-memory owner"), F.Manager.GetActiveSession(Id) != nullptr);
        if (Shutdown)
        {
            DrainingShutdown = true;
            TestTrue(TEXT("Shutdown drains accepted image and history through the real services"), F.Manager.ShutdownPersistence());
            TestTrue(TEXT("Shutdown actively polls the held image service"), ReleasedByShutdownPump);
        }
        else
        {
            Release->Trigger();
            TestTrue(TEXT("Close finishes only after actual sidecar publication"), F.Wait([Completions] { return *Completions != 0; }) && *Saved);
            TestEqual(TEXT("Image close completes once"), *Completions, 1);
        }
        TArray<FACPChatMessage> Stored;
        if (!TestTrue(TEXT("Committed image row remains readable"), F.Store.LoadMessages(Id, Stored)) ||
            !TestTrue(TEXT("Stored accepted image reference exists"), Stored.Num() == 1 && Stored[0].ContentBlocks.Num() == 1 && Stored[0].ContentBlocks[0].ToolResultImages.Num() == 1)) return false;
        const auto& Image = Stored[0].ContentBlocks[0].ToolResultImages[0];
        TArray<uint8> Bytes;
        TestTrue(TEXT("Final database references the exact original sidecar bytes"), !Image.StoredFileName.IsEmpty()
            && FFileHelper::LoadFileToArray(Bytes, *(Root / Id / Image.StoredFileName))
            && Bytes.Num() == Png.Num() && FMemory::Memcmp(Bytes.GetData(), Png.GetData(), Bytes.Num()) == 0);
    }
    return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeControlledMutationOwnershipRegression, "NeoStack.NativeChat.Sessions.ControlledMutationOwnership",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeControlledMutationOwnershipRegression::RunTest(const FString&)
{
    for (const bool ExternalEdit : {false, true})
    {
        FNativeHistoryPersistenceFixture F;
        if (!TestTrue(TEXT("Controlled mutation fixture ready"), F.bReady)) return false;
        const FString Id = F.Manager.CreateSession(TEXT("controlled-mutation-fixture"));
        F.Manager.AddUserMessage(Id, TEXT("original-controlled-row"));
        struct FCheckpoint { bool Done = false; bool Saved = false; };
        auto Initial = MakeShared<FCheckpoint>(); FString Error;
        TestTrue(TEXT("Initial barrier admitted"), F.Manager.RequestPersistenceBarrier(Id,
            [Initial](bool Saved, const FString&) { Initial->Done = true; Initial->Saved = Saved; }, Error));
        if (!TestTrue(TEXT("Original version committed before rename"), F.Wait([Initial] { return Initial->Done; }) && Initial->Saved)) return false;
        const auto* Active = F.Manager.GetActiveSession(Id);
        if (!TestTrue(TEXT("Paused original owner exists"), Active && Active->Messages.Num() == 1)) return false;
        FACPChatMessage Local = Active->Messages[0];
        TestTrue(TEXT("Controlled rename commits against paused ownership"), F.Store.RenameStoredSession(Active->Metadata, TEXT("Renamed fixture")));
        F.Manager.ApplyPersistedCustomTitle(Id, TEXT("Renamed fixture"));
        if (ExternalEdit)
        {
            if (!TestTrue(TEXT("External edit arrives after rename before ownership reset"), F.Sql(*FString::Printf(TEXT(
                "UPDATE chat_messages_v2 SET message_json=replace(message_json,'original-controlled-row','external-after-rename') WHERE session_id='%s';"), *Id)))) return false;
        }
        Local.ContentBlocks[0].Text = TEXT("local-after-rename");
        F.Manager.UpdateMessage(Id, 0, Local);
        F.Manager.ReleasePersistenceBarrier(Id, true);
        auto Final = MakeShared<FCheckpoint>();
        TestTrue(TEXT("Post-rename checkpoint admitted"), F.Manager.RequestPersistenceBarrier(Id,
            [Final](bool Saved, const FString&) { Final->Done = true; Final->Saved = Saved; }, Error));
        if (!TestTrue(TEXT("Post-rename checkpoint completes"), F.Wait([Final] { return Final->Done; }))) return false;
        TestEqual(TEXT("Only exact controlled ownership authorizes the next write"), Final->Saved, !ExternalEdit);
        F.Manager.ReleasePersistenceBarrier(Id, false);
        TArray<FACPChatMessage> Stored;
        if (!TestTrue(TEXT("Read exact post-rename row"), F.Store.LoadMessages(Id, Stored)) ||
            !TestTrue(TEXT("Post-rename row shape remains intact"), Stored.Num() == 1 && Stored[0].ContentBlocks.Num() == 1)) return false;
        TestEqual(TEXT("Reset does not adopt external changes as permission to overwrite"), Stored[0].ContentBlocks[0].Text,
            FString(ExternalEdit ? TEXT("external-after-rename") : TEXT("local-after-rename")));
        FACPSessionMetadata Metadata;
        TestTrue(TEXT("Controlled title remains durable"), F.Store.LoadSession(Id, Metadata) && Metadata.Title == TEXT("Renamed fixture"));
        if (ExternalEdit)
        {
            AddExpectedError(TEXT("History shutdown completed with unsaved rows"), EAutomationExpectedErrorFlags::Contains, 1);
            TestFalse(TEXT("Conflicting local data is not reported saved during shutdown"), F.Manager.ShutdownPersistence());
        }
    }
    return true;
}
#endif
