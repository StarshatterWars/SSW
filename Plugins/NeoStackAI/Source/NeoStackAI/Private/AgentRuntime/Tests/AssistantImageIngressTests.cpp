// Copyright 2026 Betide Studio. All Rights Reserved.
#if WITH_DEV_AUTOMATION_TESTS
#include "AgentRuntime/AssistantImageCapture.h"
#include "AgentRuntime/PromptImagePersistence.h"
#include "ACPSessionManager.h"
#include "Chat/ChatStore.h"
#include "NativeChat/NativeChatImagePreview.h"
#include "NativeChat/NativeChatStoredSources.h"
#include "IImageWrapperModule.h"
#include "ImageCore.h"
#include "Modules/ModuleManager.h"
#include "HAL/Event.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformProcess.h"
#include "Misc/AutomationTest.h"
#include "Misc/Base64.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "Async/TaskGraphInterfaces.h"

namespace
{
struct FAssistantSourceProbe
{
	TAtomic<int32> GameThreadReads{0}, WorkerReads{0}, GameThreadDestructions{0}, WorkerDestructions{0};
	FEvent* Entered = FPlatformProcess::GetSynchEventFromPool(true);
	FEvent* Release = FPlatformProcess::GetSynchEventFromPool(true);
	~FAssistantSourceProbe() { FPlatformProcess::ReturnSynchEventToPool(Entered); FPlatformProcess::ReturnSynchEventToPool(Release); }
};
// The real worker borrows this immutable scalar. The probe observes extraction
// and final reference release without putting a non-thread-safe ref on a worker.
class FAssistantObservedString final : public FJsonValueString
{
public:
	FAssistantObservedString(const FString& Text, FAssistantSourceProbe& InProbe) : FJsonValueString(Text), Probe(InProbe) {}
	~FAssistantObservedString() override
	{ if (IsInGameThread()) ++Probe.GameThreadDestructions; else ++Probe.WorkerDestructions; }
	bool TryGetString(FString& Out) const override
	{
		if (IsInGameThread()) ++Probe.GameThreadReads;
		else { ++Probe.WorkerReads; Probe.Entered->Trigger(); Probe.Release->Wait(5000); }
		return FJsonValueString::TryGetString(Out);
	}
private:
	FAssistantSourceProbe& Probe;
};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeAssistantImageIngressTest, "NeoStack.NativeChat.Images.AssistantIngress",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeAssistantImageIngressTest::RunTest(const FString&)
{
	using namespace NeoStackNativeChat;
	const FString Base = FPaths::ConvertRelativePathToFull(FPaths::ProjectIntermediateDir() / TEXT("NativeAssistantImageFixtures"));
	const FString Root = Base / FGuid::NewGuid().ToString(EGuidFormats::Digits);
	if (!TestTrue(TEXT("Create uniquely owned image fixture"), !IFileManager::Get().DirectoryExists(*Root) && IFileManager::Get().MakeDirectory(*Root, true))) return false;
	ON_SCOPE_EXIT { if (FPaths::IsUnderDirectory(Root, Base) && FPaths::GetCleanFilename(Root).Len() == 32) IFileManager::Get().DeleteDirectory(*Root, false, true); };
	FNeoStackChatStore Store; Store.SnapshotTestDatabasePath = Root / TEXT("history.sqlite");
	ON_SCOPE_EXIT { Store.Shutdown(); };
	if (!TestTrue(TEXT("Open only owned history database"), Store.Initialize())) return false;
	FACPSessionManager Manager(false);
	ON_SCOPE_EXIT { FTaskGraphInterface::Get().ProcessThreadUntilIdle(ENamedThreads::GameThread); };
	auto& Module = FModuleManager::LoadModuleChecked<IImageWrapperModule>(TEXT("ImageWrapper"));
	TArray<FColor> Pixels; Pixels.Init(FColor(16, 130, 210, 255), 8 * 4);
	TArray64<uint8> Png, Jpeg;
	Module.CompressImage(Png, EImageFormat::PNG, FImageView(Pixels.GetData(), 8, 4));
	Module.CompressImage(Jpeg, EImageFormat::JPEG, FImageView(Pixels.GetData(), 8, 4));
	const FString PngText = FBase64::Encode(Png.GetData(), static_cast<uint32>(Png.Num()));
	const FString JpegText = FBase64::Encode(Jpeg.GetData(), static_cast<uint32>(Jpeg.Num()));
	if (!TestTrue(TEXT("Owned PNG and JPEG fixtures exist"), !PngText.IsEmpty() && !JpegText.IsEmpty())) return false;
	TArray<TUniquePtr<FAssistantSourceProbe>> Probes;
	NeoStackPromptImages::FPersistence Persistence(Manager, Store, Module, Root / TEXT("images"));
	ON_SCOPE_EXIT { for (const auto& Probe : Probes) Probe->Release->Trigger(); Persistence.Shutdown(); };
	TArray<FACPAssistantImageIdentity> Accepted;
	Manager.AssistantCaptureForTest = [&](const FACPAssistantImageIdentity& Identity, const FACPAssistantImageSource& Source,
		const TSharedRef<TAtomic<bool>, ESPMode::ThreadSafe>& Eligibility)
	{
		const bool Admitted = Persistence.QueueAssistantCapture(Identity, Source, Eligibility);
		if (Admitted) Accepted.Add(Identity);
		return Admitted;
	};
	Manager.AssistantPersistenceForTest = [&](const FString& Id, int32 Index, const FGuid& MessageId, const FACPToolResultImage& Image, EACPUserImageSaveState* State, int32 Part)
	{ return Persistence.Queue(Id, Index, MessageId, Image, State, Part); };
	auto Drain = [&]
	{
		const double Deadline = FPlatformTime::Seconds() + 5;
		while (Persistence.PendingForTest() && FPlatformTime::Seconds() < Deadline) { Persistence.Poll(0); FPlatformProcess::Sleep(.001f); }
		return Persistence.PendingForTest() == 0;
	};
	FString SessionId;
	auto NewSession = [&]
	{
		SessionId = TEXT("assistant-") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
		FACPActiveSession Session; Session.Metadata.SessionId = SessionId; Session.bIsLoadingHistory = true;
		Manager.ActiveSessions.Add(SessionId, MoveTemp(Session));
		return Store.UpsertSession(Manager.ActiveSessions[SessionId].Metadata);
	};
	auto Append = [&](int32 MessageIndex, const FString& Encoded, const FString& Mime, bool bHeld = false)
	{
		auto Probe = MakeUnique<FAssistantSourceProbe>(); auto* Raw = Probe.Get();
		if (!bHeld) Raw->Release->Trigger(); Probes.Add(MoveTemp(Probe));
		auto Content = MakeShared<FJsonObject>(); Content->SetStringField(TEXT("mimeType"), Mime);
		Content->SetField(TEXT("data"), MakeShared<FAssistantObservedString>(Encoded, *Raw));
		const auto Source = NeoStackAssistantImages::Describe(*Content);
		Manager.AppendAssistantImage(SessionId, MessageIndex, Source);
		return Raw;
	};
	auto ImageAt = [&](int32 MessageIndex, int32 PartIndex = 0) -> FACPToolResultImage&
	{ return Manager.ActiveSessions[SessionId].Messages[MessageIndex].ContentBlocks[PartIndex].ToolResultImages[0]; };
	auto FinishDurable = [&](int32 Index)
	{
		// Loading suppresses every normal singleton write. The durable projection
		// is the fixture's actual private Store; production uses that same gate.
		Manager.FinishMessage(SessionId, Index);
		const bool Saved = Store.SaveMessage(SessionId, Index, Manager.ActiveSessions[SessionId].Messages[Index]);
		Manager.SetSessionLoadingHistory(SessionId, false);
		return Saved;
	};
	if (!NewSession()) return false;
	const int32 First = Manager.StartAssistantMessage(SessionId);
	Manager.AppendStreamingText(SessionId, First, EACPContentBlockType::Text, TEXT("Before image"));
	auto* FirstProbe = Append(First, PngText, TEXT("image/png"), true);
	if (!TestTrue(TEXT("Actual capture worker enters while source remains pinned"), FirstProbe->Entered->Wait(5000))) return false;
	TestEqual(TEXT("No game-thread encoded extraction"), FirstProbe->GameThreadReads.Load(), 0);
	TestEqual(TEXT("Caller source references released but worker pin remains"), FirstProbe->GameThreadDestructions.Load(), 0);
	FACPUserImageSaveSnapshot Initial;
	const FGuid FirstMessageId = Manager.ActiveSessions[SessionId].Messages[First].MessageId;
	TestTrue(TEXT("Separate assistant media is visibly preparing"), Manager.BeginUserImageSaveRead(SessionId, First, FirstMessageId, 1, 0, Initial)
		&& Initial.State == EACPUserImageSaveState::Preparing && Initial.Identity.Header.MediaId.IsValid() && !Initial.Identity.Header.AttachmentId.IsValid());
	FACPToolImageReadToken Read; FString Error;
	TestFalse(TEXT("Preview cannot read incomplete encoded bytes"), Manager.BeginSessionToolImageRead(SessionId, First, FirstMessageId, 1, 0, NeoStackAssistantImages::MaxSourceCharacters, Read, Error));
	Manager.AppendStreamingText(SessionId, First, EACPContentBlockType::Text, TEXT("After image"));
	FirstProbe->Release->Trigger(); if (!TestTrue(TEXT("Actual capture drains"), Drain())) return false;
	TestTrue(TEXT("Pin is released exactly once on the game thread"), FirstProbe->WorkerReads.Load() == 1 && FirstProbe->GameThreadDestructions.Load() == 1 && FirstProbe->WorkerDestructions.Load() == 0);
	TestTrue(TEXT("Header comes from PNG bytes and keeps user identity empty"), ImageAt(First, 1).Width == 8 && ImageAt(First, 1).Height == 4
		&& ImageAt(First, 1).CapturedBase64 && !ImageAt(First, 1).AttachmentId.IsValid() && !ImageAt(First, 1).SidecarPublication);
	if (!TestTrue(TEXT("Live preview begins from exact captured media"), Manager.BeginSessionToolImageRead(SessionId, First, FirstMessageId, 1, 0,
		NeoStackAssistantImages::MaxSourceCharacters, Read, Error))) return false;
	FACPToolImageReadChunk Chunk;
	TestTrue(TEXT("Existing bounded live preview reader returns exact source bytes"), Manager.ReadSessionToolImageSlice(Read, 0, Chunk, Error)
		&& Chunk.Count == PngText.Len() && FString(Chunk.Count, Chunk.Characters) == PngText);
	auto WrongRead = Read; WrongRead.Header.MediaId = FGuid::NewGuid();
	TestFalse(TEXT("A different assistant media owner cannot read those bytes"), Manager.ReadSessionToolImageSlice(WrongRead, 0, Chunk, Error));
	WrongRead = Read; WrongRead.SessionId = SessionId.ToUpper();
	TestFalse(TEXT("Case-aliased session cannot read captured media"), Manager.ReadSessionToolImageSlice(WrongRead, 0, Chunk, Error));
	const auto& Blocks = Manager.ActiveSessions[SessionId].Messages[First].ContentBlocks;
	TestTrue(TEXT("Image preserves exact before/after text boundaries"), Blocks.Num() == 3 && Blocks[0].Text == TEXT("Before image") && Blocks[1].Type == EACPContentBlockType::Image && Blocks[2].Text == TEXT("After image"));
	const FGuid MediaId = ImageAt(First, 1).MediaId;
	if (!TestTrue(TEXT("Completed message is durably available before storage"), FinishDurable(First))) return false;
	if (!TestTrue(TEXT("Actual assistant sidecar writer drains"), Drain())) return false;
	const FString FileName = ImageAt(First, 1).StoredFileName;
	TestTrue(TEXT("Successful sidecar publication releases capture budget"), !FileName.IsEmpty() && !ImageAt(First, 1).CapturedBase64 && ImageAt(First, 1).SaveState == EACPUserImageSaveState::Saved);
	TArray<uint8> SavedBytes;
	TestTrue(TEXT("Sidecar retains exact provider bytes"), FFileHelper::LoadFileToArray(SavedBytes, *(Root / TEXT("images") / SessionId / FileName))
		&& SavedBytes.Num() == Png.Num() && FMemory::Memcmp(SavedBytes.GetData(), Png.GetData(), SavedBytes.Num()) == 0);
	Store.Shutdown(); if (!Store.Initialize()) return false;
	TArray<FACPChatMessage> Reopened;
	if (!TestTrue(TEXT("Default hydrated reopen retains assistant sidecar without reading/base64 on GT"), Store.LoadMessages(SessionId, Reopened)
		&& Reopened.Num() == 1 && Reopened[0].ContentBlocks[1].ToolResultImages[0].MediaId == MediaId
		&& Reopened[0].ContentBlocks[1].ToolResultImages[0].StoredFileName == FileName
		&& Reopened[0].ContentBlocks[1].ToolResultImages[0].Base64Data.IsEmpty())) return false;
	FNativeChatBackgroundJobs DecodeJobs; FBackgroundJobScope DecodeScope;
	if (!DecodeJobs.Start(1, 1)) return false; ON_SCOPE_EXIT { DecodeJobs.Shutdown(); };
	FStoredToolImageReference Reference; Reference.FileName = FileName; Reference.MimeType = TEXT("image/png");
	auto Preview = DecodeJobs.Submit<FNativeDecodedImage>(DecodeScope, [Directory = Root / TEXT("images") / SessionId, Reference, &Module](const FBackgroundJobCancellation& Cancel)
	{ return LoadNativeSavedImagePreview(Directory, Reference, Module, Cancel); });
	if (!TestTrue(TEXT("Existing saved-image decoder finishes on its worker"), Preview.WaitFor(FTimespan::FromSeconds(5)))) return false;
	const auto Decoded = Preview.Consume(); TestTrue(TEXT("Persisted assistant image reaches existing decoder"), Decoded && Decoded->Error.IsEmpty() && Decoded->Width == 8 && Decoded->Height == 4);

	if (!NewSession()) return false;
	const int32 Formats = Manager.StartAssistantMessage(SessionId);
	Append(Formats, JpegText, TEXT("image/jpeg"));
	Append(Formats, PngText, TEXT("image/jpeg"));
	Append(Formats, TEXT("not base64!?"), TEXT("image/png"));
	if (!TestTrue(TEXT("PNG/JPEG validation jobs finish"), Drain())) return false;
	TestTrue(TEXT("JPEG header is accepted"), ImageAt(Formats).CapturedBase64 && ImageAt(Formats).Width == 8);
	TestTrue(TEXT("Reported JPEG cannot disguise PNG bytes"), !ImageAt(Formats, 1).CapturedBase64 && ImageAt(Formats, 1).CaptureError.Contains(TEXT("does not match")));
	TestTrue(TEXT("Malformed data has honest unavailable result"), !ImageAt(Formats, 2).CapturedBase64 && !ImageAt(Formats, 2).CaptureError.IsEmpty());
	auto Url = MakeShared<FJsonObject>(); Url->SetStringField(TEXT("mimeType"), TEXT("image/png")); Url->SetStringField(TEXT("url"), TEXT("https://invalid.example/never-download.png"));
	Manager.AppendAssistantImage(SessionId, Formats, NeoStackAssistantImages::Describe(*Url));
	TestTrue(TEXT("URL-only image is preserved as unavailable without a job"), !ImageAt(Formats, 3).CaptureError.IsEmpty() && Persistence.PendingForTest() == 0);
	auto* Oversized = Append(Formats, FString::ChrN(NeoStackAssistantImages::MaxSourceCharacters + 1024, TEXT('A')), TEXT("image/png"));
	TestTrue(TEXT("Oversized scalar rejected before extraction or worker admission"), !ImageAt(Formats, 4).CaptureError.IsEmpty()
		&& Oversized->GameThreadReads.Load() == 0 && Oversized->WorkerReads.Load() == 0 && Persistence.PendingForTest() == 0);

	// A real source blocked in extraction lets all four shared slots be measured;
	// excess admission is refused, never silently queued in a second service.
	if (!NewSession()) return false;
	const int32 Capacity = Manager.StartAssistantMessage(SessionId);
	auto* Held = Append(Capacity, PngText, TEXT("image/png"), true);
	if (!Held->Entered->Wait(5000)) return false;
	for (int32 I = 0; I < 3; ++I) Append(Capacity, PngText, TEXT("image/png"));
	auto* Excess = Append(Capacity, PngText, TEXT("image/png"));
	TestTrue(TEXT("Fifth source cannot expand shared four-job queue"), Persistence.PendingForTest() == 4 && !ImageAt(Capacity, 4).CaptureError.IsEmpty()
		&& Excess->WorkerReads.Load() == 0 && Excess->GameThreadDestructions.Load() == 1);
	// Preserve IDs deliberately: collection/eligibility, not a convenient GUID
	// difference alone, must reject the actual late completions.
	const auto OldIdentity = Accepted[Accepted.Num() - 4];
	Manager.ResetSessionMessagesForReplay(SessionId);
	Held->Release->Trigger(); if (!Drain()) return false;
	TestTrue(TEXT("Replay replacement cannot receive any late image"), Manager.ActiveSessions[SessionId].Messages.IsEmpty() && Manager.FindAssistantImageLocked(OldIdentity) == nullptr);

	const int32 Changed = Manager.StartAssistantMessage(SessionId);
	auto* ChangeProbe = Append(Changed, PngText, TEXT("image/png"), true);
	if (!ChangeProbe->Entered->Wait(5000)) return false;
	auto Replacement = Manager.ActiveSessions[SessionId].Messages[Changed];
	Manager.UpdateMessage(SessionId, Changed, Replacement);
	ChangeProbe->Release->Trigger(); if (!Drain()) return false;
	TestTrue(TEXT("Same-message replacement retires its exact capture ticket"), !ImageAt(Changed).CapturedBase64 && !ImageAt(Changed).bCapturePending && !ImageAt(Changed).CaptureError.IsEmpty());

	const int32 Closed = Manager.StartAssistantMessage(SessionId);
	auto* CloseProbe = Append(Closed, PngText, TEXT("image/png"), true);
	if (!CloseProbe->Entered->Wait(5000)) return false;
	const FString ClosedId = SessionId; Manager.CloseSession(SessionId);
	CloseProbe->Release->Trigger(); if (!Drain()) return false;
	TestTrue(TEXT("Closed session cannot be recreated by capture completion"), !Manager.GetActiveSession(ClosedId) && CloseProbe->GameThreadDestructions.Load() == 1 && CloseProbe->WorkerDestructions.Load() == 0);

	// Independently change only the durable row while a real sidecar is staged.
	// The storage CAS must refuse even though the in-memory owner is still current.
	if (!NewSession()) return false;
	const int32 Cas = Manager.StartAssistantMessage(SessionId); Append(Cas, PngText, TEXT("image/png")); if (!Drain()) return false;
	auto CommitGate = MakeUnique<FAssistantSourceProbe>(); auto* CommitRaw = CommitGate.Get(); Probes.Add(MoveTemp(CommitGate));
	Persistence.BeforeCommitForTest = [CommitRaw](const FBackgroundJobCancellation& Cancel)
	{ CommitRaw->Entered->Trigger(); const double Deadline = FPlatformTime::Seconds() + 5; while (!Cancel.IsCancelled() && !CommitRaw->Release->Wait(10) && FPlatformTime::Seconds() < Deadline) {} };
	if (!FinishDurable(Cas)) return false;
	const auto CasPublication = ImageAt(Cas).SidecarPublication;
	if (!TestTrue(TEXT("Actual assistant write reaches before-commit gate"), CasPublication && CommitRaw->Entered->Wait(5000))) return false;
	auto DifferentRow = Manager.ActiveSessions[SessionId].Messages[Cas]; DifferentRow.MessageId = FGuid::NewGuid();
	TestTrue(TEXT("Only owned durable row is replaced"), Store.SaveMessage(SessionId, Cas, DifferentRow));
	CommitRaw->Release->Trigger(); if (!Drain()) return false;
	TestTrue(TEXT("Stale CAS cannot publish or leave an owned orphan"), !CasPublication->bCommitted.Load()
		&& !IFileManager::Get().FileExists(*(Root / TEXT("images") / SessionId / CasPublication->FileName)) && ImageAt(Cas).CapturedBase64);
	FACPUserImageSaveSnapshot Retry;
	TestTrue(TEXT("Assistant retry identity remains separate and actionable"), Manager.BeginUserImageSaveRead(SessionId, Cas, Manager.ActiveSessions[SessionId].Messages[Cas].MessageId, 0, 0, Retry)
		&& Retry.State == EACPUserImageSaveState::Failed && Retry.bCanRetry);
	auto Wrong = Retry.Identity; Wrong.Header.AttachmentId = Wrong.Header.MediaId; Wrong.Header.MediaId.Invalidate();
	TestFalse(TEXT("Assistant media cannot retry as a user attachment"), Manager.RetryUserImageSave(Wrong));
	Wrong = Retry.Identity; ++Wrong.Collection; TestFalse(TEXT("Old collection cannot retry an image"), Manager.RetryUserImageSave(Wrong));
	TestTrue(TEXT("Restore exact owned row for explicit retry"), Store.SaveMessage(SessionId, Cas, Manager.ActiveSessions[SessionId].Messages[Cas]));
	if (!TestTrue(TEXT("Real explicit assistant retry is admitted"), Manager.RetryUserImageSave(Retry.Identity)) || !Drain()) return false;
	TestEqual(TEXT("Explicit retry can finish with exact same media owner"), Manager.ReadUserImageSaveState(Retry.Identity).State, EACPUserImageSaveState::Saved);

	if (!NewSession()) return false;
	const int32 Last = Manager.StartAssistantMessage(SessionId);
	auto* ShutdownProbe = Append(Last, PngText, TEXT("image/png"), true);
	if (!ShutdownProbe->Entered->Wait(5000)) return false;
	ShutdownProbe->Release->Trigger(); Persistence.Shutdown();
	TestTrue(TEXT("Shutdown joins source borrower then releases its pin on GT"), Persistence.PendingForTest() == 0
		&& ShutdownProbe->GameThreadDestructions.Load() == 1 && ShutdownProbe->WorkerDestructions.Load() == 0 && !ImageAt(Last).CapturedBase64);
	for (const auto& Probe : Probes) TestEqual(TEXT("All encoded scalar reads stayed off the game thread"), Probe->GameThreadReads.Load(), 0);
	return true;
}
#endif
