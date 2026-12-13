// Copyright 2026 Betide Studio. All Rights Reserved.
#if WITH_DEV_AUTOMATION_TESTS
#include "AgentRuntime/PromptImagePersistence.h"
#include "AgentRuntime/PromptImageCapture.h"
#include "AgentRuntime/PromptPresentation.h"
#include "ACPSessionManager.h"
#include "Chat/ChatStore.h"
#include "NativeChat/NativeChatImagePreview.h"
#include "NativeChat/NativeChatStoredSources.h"
#include "IImageWrapperModule.h"
#include "ImageCore.h"
#include "Modules/ModuleManager.h"
#include "HAL/FileManager.h"
#include "HAL/Event.h"
#include "HAL/PlatformProcess.h"
#include "Misc/AutomationTest.h"
#include "Misc/Base64.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "Misc/FileHelper.h"
#include "Async/TaskGraphInterfaces.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeChatUserImagePersistenceTest, "NeoStack.NativeChat.Images.UserSidecarPersistence",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeChatUserImagePersistenceTest::RunTest(const FString&)
{
	using namespace NeoStackNativeChat;
	const FString Base = FPaths::ConvertRelativePathToFull(FPaths::ProjectIntermediateDir() / TEXT("NativeImagePersistenceFixtures"));
	const FString Root = Base / FGuid::NewGuid().ToString(EGuidFormats::Digits);
	if (!TestTrue(TEXT("Create uniquely owned fixture root"), !IFileManager::Get().DirectoryExists(*Root) && IFileManager::Get().MakeDirectory(*Root, true))) return false;
	ON_SCOPE_EXIT { if (FPaths::IsUnderDirectory(Root, Base) && FPaths::GetCleanFilename(Root).Len() == 32) IFileManager::Get().DeleteDirectory(*Root, false, true); };
	FNeoStackChatStore Store; Store.SnapshotTestDatabasePath = Root / TEXT("history.sqlite");
	ON_SCOPE_EXIT { Store.Shutdown(); };
	if (!TestTrue(TEXT("Open only private canonical SQLite fixture"), Store.Initialize())) return false;
	FACPSessionManager Manager(false);
	ON_SCOPE_EXIT { FTaskGraphInterface::Get().ProcessThreadUntilIdle(ENamedThreads::GameThread); };
	auto& Module = FModuleManager::LoadModuleChecked<IImageWrapperModule>(TEXT("ImageWrapper"));
	TArray<FColor> Pixels; Pixels.Init(FColor(16, 130, 210, 255), 8 * 4); TArray64<uint8> Png;
	Module.CompressImage(Png, EImageFormat::PNG, FImageView(Pixels.GetData(), 8, 4));
	const FString Encoded = FBase64::Encode(Png.GetData(), static_cast<uint32>(Png.Num()));
	if (!TestTrue(TEXT("Owned valid PNG input"), !Encoded.IsEmpty())) return false;
	FString SessionId = TEXT("image-") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
	FACPActiveSession Session; Session.Metadata.SessionId = SessionId; Session.Metadata.AgentName = TEXT("fixture"); Session.bIsLoadingHistory = true;
	Manager.ActiveSessions.Add(SessionId, MoveTemp(Session));
	if (!TestTrue(TEXT("Seed undeleted fixture session"), Store.UpsertSession(Manager.ActiveSessions[SessionId].Metadata))) return false;
	auto AddImage = [&]() -> int32
	{
		FACPAgentPrompt Prompt; Prompt.Text = TEXT("Keep this exact image.");
		FACPContextAttachment Attachment; Attachment.Type = EACPAttachmentType::ImageAsset;
		Attachment.ImageAttachment.ImageBase64 = Encoded; Attachment.ImageAttachment.MimeType = TEXT("image/png");
		Attachment.ImageAttachment.DisplayName = TEXT("captured.png"); Attachment.ImageAttachment.Path = TEXT("/never-read/original.png");
		Attachment.ImageAttachment.Width = 8; Attachment.ImageAttachment.Height = 4;
		Prompt.Attachments.Add(MoveTemp(Attachment)); FString Error;
		Prompt.Presentation = NeoStackPromptPresentation::Capture(Prompt, Prompt.Text, {}, false, Error);
		if (!Prompt.Presentation) return INDEX_NONE;
		Manager.AddUserMessage(SessionId, Prompt.Text, {}, FString(), false, Prompt.Presentation, NeoStackPromptImages::TakeAcceptedImages(Prompt));
		const int32 Index = Manager.ActiveSessions[SessionId].Messages.Num() - 1;
		if (Index < 0 || Manager.ActiveSessions[SessionId].Messages[Index].ContentBlocks.Num() != 1
			|| Manager.ActiveSessions[SessionId].Messages[Index].ContentBlocks[0].ToolResultImages.Num() != 1) return INDEX_NONE;
		if (!Store.SaveMessage(SessionId, Index, Manager.ActiveSessions[SessionId].Messages[Index])) return INDEX_NONE;
		return Index;
	};
	struct FGate
	{
		FEvent* Ready = FPlatformProcess::GetSynchEventFromPool(true);
		FEvent* Release = FPlatformProcess::GetSynchEventFromPool(true);
		~FGate() { FPlatformProcess::ReturnSynchEventToPool(Ready); FPlatformProcess::ReturnSynchEventToPool(Release); }
	};
	NeoStackPromptImages::FPersistence Persistence(Manager, Store, Module, Root / TEXT("images"));
	TSharedPtr<FGate, ESPMode::ThreadSafe> Gate;
	TArray<TSharedPtr<FGate, ESPMode::ThreadSafe>> Gates;
	Manager.ImagePersistenceQueueForTest = [&](const FString& Id, int32 Index, const FGuid& MessageId, const FACPToolResultImage& Image, EACPUserImageSaveState* State)
	{ return Persistence.Queue(Id, Index, MessageId, Image, State); };
	ON_SCOPE_EXIT { if (Gate) Gate->Release->Trigger(); Persistence.Shutdown(); };
	auto Queue = [&](int32 Index)
	{
		Gate = MakeShared<FGate, ESPMode::ThreadSafe>(); Gates.Add(Gate);
		Persistence.BeforeCommitForTest = [Owned = Gate](const FBackgroundJobCancellation& Cancel)
		{
			Owned->Ready->Trigger(); const double Deadline = FPlatformTime::Seconds() + 5;
			while (!Cancel.IsCancelled() && !Owned->Release->Wait(10) && FPlatformTime::Seconds() < Deadline) {}
		};
		auto& Message = Manager.ActiveSessions[SessionId].Messages[Index]; auto& Image = Message.ContentBlocks[0].ToolResultImages[0];
		auto Publication = Persistence.Queue(SessionId, Index, Message.MessageId, Image);
		if (Publication) { Image.SidecarPublication = Publication; Manager.PendingImageWrites.Add({SessionId, Index, Publication}); }
		return Publication;
	};
	auto Drain = [&]()
	{
		const double Deadline = FPlatformTime::Seconds() + 5;
		while (Persistence.PendingForTest() > 0 && FPlatformTime::Seconds() < Deadline) { Persistence.Poll(0); FPlatformProcess::Sleep(.001f); }
		return Persistence.PendingForTest() == 0;
	};
	const int32 First = AddImage();
	if (!TestTrue(TEXT("Accepted first image metadata persisted without bytes"), First != INDEX_NONE)) return false;
	TestFalse(TEXT("Traversal session is refused before any worker admission"), Persistence.Queue(TEXT("../outside"), First,
		Manager.ActiveSessions[SessionId].Messages[First].MessageId, Manager.ActiveSessions[SessionId].Messages[First].ContentBlocks[0].ToolResultImages[0]).IsValid());
	auto Publication = Queue(First);
	if (!TestTrue(TEXT("Owned worker reaches stage-before-CAS gate"), Publication && Gate->Ready->Wait(5000))) return false;
	const FString SavedPath = Root / TEXT("images") / SessionId / Publication->FileName;
	TestTrue(TEXT("Sidecar exists before metadata commit"), IFileManager::Get().FileExists(*SavedPath));
	TestFalse(TEXT("Uncommitted reference is not exposed to canonical saves"), Publication->bCommitted.Load());
	Gate->Release->Trigger();
	const double Deadline = FPlatformTime::Seconds() + 5;
	while (!Publication->bCommitted.Load() && FPlatformTime::Seconds() < Deadline) FPlatformProcess::Sleep(.001f);
	if (!TestTrue(TEXT("Worker commits before GT result consumption"), Publication->bCommitted.Load())) return false;
	TestTrue(TEXT("Canonical field has not yet been stamped by Poll"), Manager.ActiveSessions[SessionId].Messages[First].ContentBlocks[0].ToolResultImages[0].StoredFileName.IsEmpty());
	TestTrue(TEXT("Queued normal save succeeds before completion adoption"), Store.SaveMessage(SessionId, First, Manager.ActiveSessions[SessionId].Messages[First]));
	FNeoStackStoredMessagePage Saved;
	TestTrue(TEXT("Queued save cannot erase committed sidecar"), Store.LoadMessagesBefore(SessionId, INDEX_NONE, 200, Saved) && Saved.Messages.Num() == 1
		&& Saved.Messages[0].Message.ContentBlocks[0].ToolResultImages[0].StoredFileName == Publication->FileName);
	if (!TestTrue(TEXT("Worker result is adopted"), Drain())) return false;
	const auto& Recorded = Manager.ActiveSessions[SessionId].Messages[First].ContentBlocks[0].ToolResultImages[0];
	TestTrue(TEXT("Canonical adoption stamps exact name and releases retained capture budget"), Recorded.StoredFileName == Publication->FileName && !Recorded.CapturedBase64 && !Recorded.SidecarPublication);
	TArray<uint8> SavedBytes;
	TestTrue(TEXT("Persisted bytes are the original accepted PNG"), FFileHelper::LoadFileToArray(SavedBytes, *SavedPath) && SavedBytes.Num() == Png.Num()
		&& FMemory::Memcmp(SavedBytes.GetData(), Png.GetData(), SavedBytes.Num()) == 0);
	Store.Shutdown();
	TestTrue(TEXT("Reopen same owned SQLite fixture"), Store.Initialize());
	Saved = {};
	if (!TestTrue(TEXT("Reopened metadata keeps attachment GUID and original sidecar"), Store.LoadMessagesBefore(SessionId, INDEX_NONE, 200, Saved)
		&& Saved.Messages.Num() == 1 && Saved.Messages[0].Message.ContentBlocks[0].ToolResultImages[0].AttachmentId == Recorded.AttachmentId)) return false;
	FNativeChatBackgroundJobs DecodeJobs; FBackgroundJobScope DecodeScope;
	if (!TestTrue(TEXT("Start isolated existing viewer worker"), DecodeJobs.Start(1, 1))) return false;
	ON_SCOPE_EXIT { DecodeJobs.Shutdown(); };
	FStoredToolImageReference Reference; Reference.FileName = Saved.Messages[0].Message.ContentBlocks[0].ToolResultImages[0].StoredFileName; Reference.MimeType = TEXT("image/png");
	auto Preview = DecodeJobs.Submit<FNativeDecodedImage>(DecodeScope, [Directory = Root / TEXT("images") / SessionId, Reference, &Module](const FBackgroundJobCancellation& Cancel)
	{ return LoadNativeSavedImagePreview(Directory, Reference, Module, Cancel); });
	if (!TestTrue(TEXT("Actual saved viewer worker finishes"), Preview.WaitFor(FTimespan::FromSeconds(5)))) return false;
	const auto Decoded = Preview.Consume();
	TestTrue(TEXT("Reopened original reaches existing PNG decoder"), Decoded && Decoded->Error.IsEmpty() && Decoded->Width == 8 && Decoded->Height == 4);

	const int32 Changed = AddImage(); if (Changed == INDEX_NONE) return false;
	auto ChangedPublication = Queue(Changed);
	if (!TestTrue(TEXT("Second image is staged"), ChangedPublication && Gate->Ready->Wait(5000))) return false;
	// The row changes while its write is queued, without touching the active
	// eligibility ticket. The raw-row CAS must independently reject this race.
	auto Replacement = Manager.ActiveSessions[SessionId].Messages[Changed]; Replacement.PromptPresentation.Reset(); Replacement.MessageId = FGuid::NewGuid();
	Replacement.ContentBlocks[0].ToolResultImages.Reset();
	TestTrue(TEXT("Replace only the stored fixture row"), Store.SaveMessage(SessionId, Changed, Replacement));
	Gate->Release->Trigger(); if (!TestTrue(TEXT("Changed row completion drains"), Drain())) return false;
	TestFalse(TEXT("Changed row never publishes stale sidecar"), ChangedPublication->bCommitted.Load());
	TestFalse(TEXT("Rejected owned sidecar is removed"), IFileManager::Get().FileExists(*(Root / TEXT("images") / SessionId / ChangedPublication->FileName)));

	FACPUserImageSaveSnapshot RetryState;
	auto& ChangedImage = Manager.ActiveSessions[SessionId].Messages[Changed].ContentBlocks[0].ToolResultImages[0];
	const auto OriginalBytes = ChangedImage.CapturedBase64;
	TestTrue(TEXT("Failed persistence exposes exact retryable original, without starting work"),
		Manager.BeginUserImageSaveRead(SessionId, Changed, Manager.ActiveSessions[SessionId].Messages[Changed].MessageId, 0, 0, RetryState)
		&& RetryState.State == EACPUserImageSaveState::Failed && RetryState.bCanRetry && Persistence.PendingForTest() == 0);
	{
		auto Wrong = RetryState.Identity; Wrong.SessionId = Wrong.SessionId.ToUpper();
		TestTrue(TEXT("Case-aliased session lookup cannot own image saving"), Manager.ReadUserImageSaveState(Wrong).State == EACPUserImageSaveState::Stale && !Manager.RetryUserImageSave(Wrong));
		Wrong = RetryState.Identity; ++Wrong.Lifetime;
		TestFalse(TEXT("Retired lifetime cannot retry"), Manager.RetryUserImageSave(Wrong));
		Wrong = RetryState.Identity; ++Wrong.Collection;
		TestFalse(TEXT("Replaced collection cannot retry"), Manager.RetryUserImageSave(Wrong));
		Wrong = RetryState.Identity; Wrong.Header.AttachmentId = FGuid::NewGuid();
		TestFalse(TEXT("Different attachment cannot retry"), Manager.RetryUserImageSave(Wrong));
		Wrong = RetryState.Identity; Wrong.MessageId = FGuid::NewGuid();
		TestFalse(TEXT("Different message cannot retry"), Manager.RetryUserImageSave(Wrong));
	}
	TestTrue(TEXT("Restore only canonical fixture row for explicit retry"), Store.SaveMessage(SessionId, Changed, Manager.ActiveSessions[SessionId].Messages[Changed]));
	Manager.FlushMessageChangesForTest(); int32 SaveNotices = 0;
	const auto NoticeHandle = Manager.OnUserImageSaveChanged.AddLambda([&](const FString& Id, const FGuid& MessageId, const FGuid& AttachmentId)
	{
		++SaveNotices;
		TestTrue(TEXT("Deferred save notice preserves identity and can reenter canonical read"), Id == RetryState.Identity.SessionId
			&& MessageId == RetryState.Identity.MessageId && AttachmentId == RetryState.Identity.Header.AttachmentId
			&& Manager.ReadUserImageSaveState(RetryState.Identity).State == EACPUserImageSaveState::Saved);
	});
	ON_SCOPE_EXIT { Manager.OnUserImageSaveChanged.Remove(NoticeHandle); };
	Manager.ActiveSessions[SessionId].bIsLoadingHistory = false;
	TestTrue(TEXT("Explicit retry uses original accepted capture through production admission"), Manager.RetryUserImageSave(RetryState.Identity));
	TestTrue(TEXT("Retry neither copies nor rereads the original source path"), ChangedImage.CapturedBase64 == OriginalBytes);
	const auto RetryPublication = ChangedImage.SidecarPublication;
	TestTrue(TEXT("Retry has a fresh publication identity"), RetryPublication && RetryPublication != ChangedPublication);
	TestFalse(TEXT("Repeated click cannot queue an in-flight duplicate"), Manager.RetryUserImageSave(RetryState.Identity));
	TestEqual(TEXT("Admission does not notify reentrantly"), SaveNotices, 0);
	if (!TestTrue(TEXT("Retry drains original worker before any save callback"), Drain())) return false;
	TestEqual(TEXT("Completion does not notify from inside persistence Poll"), SaveNotices, 0);
	Manager.FlushMessageChangesForTest(); Manager.OnUserImageSaveChanged.Remove(NoticeHandle);
	TestEqual(TEXT("Retry and completion coalesce to one deferred notice"), SaveNotices, 1);
	TestTrue(TEXT("Same metadata token observes successful save after capture release"), Manager.ReadUserImageSaveState(RetryState.Identity).State == EACPUserImageSaveState::Saved
		&& !ChangedImage.CapturedBase64 && !Manager.RetryUserImageSave(RetryState.Identity));
	Manager.FinishImagePersistence(SessionId, Changed, RetryState.Identity.MessageId, ChangedImage.AttachmentId, ChangedPublication.ToSharedRef());
	TestTrue(TEXT("Stale old completion cannot stamp over successful retry"), ChangedImage.StoredFileName == RetryPublication->FileName);
	TestTrue(TEXT("Retried sidecar contains the original accepted bytes"), FFileHelper::LoadFileToArray(SavedBytes, *(Root / TEXT("images") / SessionId / RetryPublication->FileName))
		&& SavedBytes.Num() == Png.Num() && FMemory::Memcmp(SavedBytes.GetData(), Png.GetData(), SavedBytes.Num()) == 0);
	Manager.ActiveSessions[SessionId].bIsLoadingHistory = true;

	const int32 Cancelled = AddImage(); if (Cancelled == INDEX_NONE) return false;
	auto CancelledPublication = Queue(Cancelled);
	if (!TestTrue(TEXT("Third image is staged"), CancelledPublication && Gate->Ready->Wait(5000))) return false;
	FACPUserImageSaveSnapshot BeforeEdit;
	Manager.BeginUserImageSaveRead(SessionId, Cancelled, Manager.ActiveSessions[SessionId].Messages[Cancelled].MessageId, 0, 0, BeforeEdit);
	auto ChangedMessage = Manager.ActiveSessions[SessionId].Messages[Cancelled];
	Manager.UpdateMessage(SessionId, Cancelled, ChangedMessage);
	TestFalse(TEXT("Actual manager nonappend path invalidates pending image ticket"), CancelledPublication->bEligible.Load());
	Gate->Release->Trigger(); if (!TestTrue(TEXT("Cancelled completion drains"), Drain())) return false;
	TestTrue(TEXT("An old nonappend generation cannot retry even if the attachment GUID survived"),
		Manager.ReadUserImageSaveState(BeforeEdit.Identity).State == EACPUserImageSaveState::Stale && !Manager.RetryUserImageSave(BeforeEdit.Identity));
	TestFalse(TEXT("Cancelled write leaves no new sidecar"), IFileManager::Get().FileExists(*(Root / TEXT("images") / SessionId / CancelledPublication->FileName)));

	const int32 Deleted = AddImage(); if (Deleted == INDEX_NONE) return false;
	auto DeletedPublication = Queue(Deleted);
	if (!TestTrue(TEXT("Fourth image is staged"), DeletedPublication && Gate->Ready->Wait(5000))) return false;
	TestTrue(TEXT("Delete only the private fixture session"), Store.MarkSessionDeleted(SessionId));
	Gate->Release->Trigger(); if (!TestTrue(TEXT("Deleted-session completion drains"), Drain())) return false;
	FACPSessionMetadata Missing;
	TestTrue(TEXT("Delayed image does not resurrect a deleted session"), !Store.LoadSession(SessionId, Missing) && !DeletedPublication->bCommitted.Load());
	TestFalse(TEXT("Deleted-session sidecar is disposed"), IFileManager::Get().FileExists(*(Root / TEXT("images") / SessionId / DeletedPublication->FileName)));
	SessionId = FGuid::NewGuid().ToString(EGuidFormats::Digits);
	FACPActiveSession LastSession; LastSession.Metadata.SessionId = SessionId; LastSession.bIsLoadingHistory = true;
	Manager.ActiveSessions.Add(SessionId, MoveTemp(LastSession));
	if (!TestTrue(TEXT("Seed independent shutdown fixture session"), Store.UpsertSession(Manager.ActiveSessions[SessionId].Metadata))) return false;
	const int32 Last = AddImage(); if (Last == INDEX_NONE) return false;
	auto LastPublication = Queue(Last);
	if (!TestTrue(TEXT("Shutdown fixture is staged but uncommitted"), LastPublication && Gate->Ready->Wait(5000))) return false;
	for (int32 Count = 0; Count < 3; ++Count)
	{
		const int32 Queued = AddImage(); if (Queued == INDEX_NONE) return false;
		if (!TestTrue(TEXT("Admit remaining bounded worker slots"), Queue(Queued).IsValid())) return false;
	}
	const int32 Excess = AddImage(); if (Excess == INDEX_NONE) return false;
	FACPUserImageSaveSnapshot ExcessState;
	Manager.BeginUserImageSaveRead(SessionId, Excess, Manager.ActiveSessions[SessionId].Messages[Excess].MessageId, 0, 0, ExcessState);
	Manager.ActiveSessions[SessionId].bIsLoadingHistory = false;
	TestTrue(TEXT("Fifth retained write reports busy without expanding the shared queue"), !Manager.RetryUserImageSave(ExcessState.Identity)
		&& Manager.ReadUserImageSaveState(ExcessState.Identity).State == EACPUserImageSaveState::Busy && Persistence.PendingForTest() == 4);
	for (const auto& Item : Gates) Item->Release->Trigger();
	if (!TestTrue(TEXT("Admitted capacity drains before explicit retry"), Drain())) return false;
	TestTrue(TEXT("Capacity release does not auto-admit the rejected image"), Manager.ReadUserImageSaveState(ExcessState.Identity).State == EACPUserImageSaveState::Busy);
	TestTrue(TEXT("Explicit retry after capacity is available uses the same accepted identity"), Manager.RetryUserImageSave(ExcessState.Identity));
	if (!TestTrue(TEXT("Capacity retry finishes"), Drain())) return false;
	TestTrue(TEXT("Capacity retry is now saved"), Manager.ReadUserImageSaveState(ExcessState.Identity).State == EACPUserImageSaveState::Saved);
	Manager.ActiveSessions[SessionId].bIsLoadingHistory = true;
	const int32 MissingOriginal = AddImage(); if (MissingOriginal == INDEX_NONE) return false;
	auto& MissingImage = Manager.ActiveSessions[SessionId].Messages[MissingOriginal].ContentBlocks[0].ToolResultImages[0]; MissingImage.CapturedBase64.Reset();
	FACPUserImageSaveSnapshot MissingState;
	TestTrue(TEXT("Missing historical original is explicit and cannot be recreated from its path"),
		Manager.BeginUserImageSaveRead(SessionId, MissingOriginal, Manager.ActiveSessions[SessionId].Messages[MissingOriginal].MessageId, 0, 0, MissingState)
		&& MissingState.State == EACPUserImageSaveState::MissingOriginal && !MissingState.bCanRetry && !Manager.RetryUserImageSave(MissingState.Identity));
	const int32 ShutdownImage = AddImage(); if (ShutdownImage == INDEX_NONE) return false;
	auto ShutdownPublication = Queue(ShutdownImage);
	if (!TestTrue(TEXT("Separate shutdown write is staged"), ShutdownPublication && Gate->Ready->Wait(5000))) return false;
	const double BeforeShutdown = FPlatformTime::Seconds();
	Persistence.Shutdown();
	TestTrue(TEXT("Shutdown cancels the held worker and joins it before return"), FPlatformTime::Seconds() - BeforeShutdown < 2
		&& !ShutdownPublication->bCommitted.Load() && !IFileManager::Get().FileExists(*(Root / TEXT("images") / SessionId / ShutdownPublication->FileName)));
	TestTrue(TEXT("Shutdown joins all queued work and removes pending publications"), Persistence.PendingForTest() == 0 && Manager.PendingImageWrites.IsEmpty());
	return true;
}
#endif
