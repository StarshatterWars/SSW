// Copyright 2026 Betide Studio. All Rights Reserved.
#include "NativeChat/NativeChatStoredSources.h"
#include "Containers/Ticker.h"
#include <atomic>

#define LOCTEXT_NAMESPACE "NeoStack.NativeChatStoredSources"

namespace NeoStackNativeChat
{
struct FStoredImageEntry
{
 int32 PartIndex = INDEX_NONE, ImageIndex = INDEX_NONE;
 FStoredToolImageReference Reference;
 bool bMetadataValid = false;
};
struct FStoredTranscriptSource
{
 FACPTranscriptDisplayMessage Message;
 TArray<FStoredImageEntry> Images;
 uint64 Characters = 0;
};
bool FindStoredToolImage(const FStoredTranscriptEntry& Entry, int32 PartIndex, int32 ImageIndex,
 FStoredToolImageReference& Out, FText& Error)
{
 Out = {}; Error = FText();
 if (!Entry.Source || Entry.MessageId != Entry.Source->Message.MessageId || Entry.Revision != Entry.Source->Message.Revision)
 { Error = LOCTEXT("TheSavedChatChangedOpenItsImagesMenuAgain36a0cd", "The saved chat changed. Open its Images menu again."); return false; }
 const auto& Parts = Entry.Source->Message.ContentBlocks;
 if (!Parts.IsValidIndex(PartIndex) || (Parts[PartIndex].Type != EACPContentBlockType::ToolResult && Parts[PartIndex].Type != EACPContentBlockType::Image && !(Entry.Source->Message.Role == EACPMessageRole::User && Parts[PartIndex].Type == EACPContentBlockType::Text))
  || ImageIndex < 0 || ImageIndex >= Parts[PartIndex].ImageCount)
 { Error = LOCTEXT("ThisSavedImageIsNoLongerAvailable881384", "This saved image is no longer available."); return false; }
 const auto* Image = Entry.Source->Images.FindByPredicate([&](const FStoredImageEntry& Item)
 { return Item.PartIndex == PartIndex && Item.ImageIndex == ImageIndex; });
 if (!Image)
 { Error = LOCTEXT("SavedPreviewMetadataIsLimitedToTheFirst16ImagesPerToolAn676f39", "Saved preview metadata is limited to the first 16 images per tool and 256 images per message."); return false; }
 if (!Image->bMetadataValid)
 { Error = LOCTEXT("ThisSavedImageHasInvalidOrOversizedPreviewMetadata51bf21", "This saved image has invalid or oversized preview metadata."); return false; }
 if (Image->Reference.FileName.IsEmpty())
 { Error = Image->Reference.AttachmentId.IsValid()
   ? LOCTEXT("UserImageSidecarMissing", "This user image has no saved sidecar. Its original bytes were not retained in history; this preview does not read today's source file.")
   : LOCTEXT("ImageSidecarMissing", "This image has no saved sidecar. Inline and older image formats are not available in this preview."); return false; }
 Out = Image->Reference; return true;
}
struct FStoredSourceEnvelope
{
 TUniquePtr<FStoredTranscriptSource> Payload;
 std::atomic<bool> bDisposed{false};
};
struct FStoredSourceBatch
{
 TArray<TSharedRef<FStoredSourceEnvelope, ESPMode::ThreadSafe>> Sources;
 TFuture<TOptional<bool>> Future;
};
struct FStoredSourceRetirementState : TSharedFromThis<FStoredSourceRetirementState, ESPMode::ThreadSafe>
{
 explicit FStoredSourceRetirementState(FNativeChatBackgroundJobs& InJobs) : Jobs(InJobs) {}
 FNativeChatBackgroundJobs& Jobs;
 FBackgroundJobScope Scope;
 TArray<TSharedRef<FStoredSourceEnvelope, ESPMode::ThreadSafe>> Pending;
 TArray<FStoredSourceBatch> Batches;
 FTSTicker::FDelegateHandle Ticker;
 std::atomic<bool> bStopped{false};
 std::atomic<uint64> LiveSources{0}, PendingSources{0}, PendingCharacters{0};
 std::atomic<uint64> WorkerDestroyed{0}, GameThreadDestroyed{0}, TeardownDestroyed{0};
 std::atomic<uint64> WorkerClonedCharacters{0}, GameThreadClonedCharacters{0};
 uint64 SubmittedBatches = 0, RejectedBatches = 0;
 int32 MaxActiveBatches = 0;

 void Destroy(FStoredTranscriptSource* Source, bool bQueued, bool bTeardown)
 {
  if (!Source) return;
  const uint64 Characters = Source->Characters;
  delete Source;
  LiveSources.fetch_sub(1);
  if (bQueued) { PendingSources.fetch_sub(1); PendingCharacters.fetch_sub(Characters); }
  if (bTeardown) TeardownDestroyed.fetch_add(1);
  else if (IsInGameThread()) GameThreadDestroyed.fetch_add(1);
  else WorkerDestroyed.fetch_add(1);
 }
 void Release(FStoredTranscriptSource* Source)
 {
  if (!IsInGameThread() || bStopped.load()) { Destroy(Source, false, bStopped.load()); return; }
  auto Envelope = MakeShared<FStoredSourceEnvelope, ESPMode::ThreadSafe>();
  Envelope->Payload.Reset(Source);
  PendingSources.fetch_add(1); PendingCharacters.fetch_add(Source->Characters);
  Pending.Add(Envelope);
  if (!Ticker.IsValid())
   Ticker = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda(
    [Weak = TWeakPtr<FStoredSourceRetirementState, ESPMode::ThreadSafe>(AsShared())](float)
    {
     const auto State = Weak.Pin(); if (!State) return false;
     State->Tick();
     if (State->Pending.IsEmpty() && State->Batches.IsEmpty()) { State->Ticker.Reset(); return false; }
     return true;
    }), 0.01f);
 }
 void Tick()
 {
  check(IsInGameThread());
  if (bStopped.load()) return;
  for (int32 Index = Batches.Num() - 1; Index >= 0; --Index)
  {
   auto& Batch = Batches[Index];
   if (!Batch.Future.IsReady()) continue;
   (void)Batch.Future.Consume();
   bool bComplete = true;
   for (const auto& Envelope : Batch.Sources) bComplete &= Envelope->bDisposed.load();
   if (!bComplete)
   {
    ++RejectedBatches;
    // A rejection/cancel before the callable starts cannot transfer ownership.
    // Retain undisposed envelopes, never destroy their payload on this thread.
    for (auto& Envelope : Batch.Sources) if (!Envelope->bDisposed.load()) Pending.Add(MoveTemp(Envelope));
   }
   Batches.RemoveAtSwap(Index, 1, EAllowShrinking::No);
  }
  // Do not spin a canceled/stopped worker service or submit unbounded cleanup.
  if (!Jobs.IsRunning()) return;
  while (!Pending.IsEmpty() && Batches.Num() < FStoredSourceRetirement::MaxConcurrentBatches)
  {
   FStoredSourceBatch Batch;
   const int32 Count = FMath::Min(Pending.Num(), FStoredSourceRetirement::MaxBatchSources);
   Batch.Sources.Reserve(Count);
   for (int32 Index = 0; Index < Count; ++Index) Batch.Sources.Add(Pending.Pop(EAllowShrinking::No));
   Batch.Future = Jobs.Submit<bool>(Scope,
    [State = AsShared(), Sources = Batch.Sources](const FBackgroundJobCancellation&)
    {
     // Cleanup has service ownership. Once admitted, complete it even if a
     // panel closes; all payload destructors run before the completion flag.
     for (const auto& Envelope : Sources)
     {
      State->Destroy(Envelope->Payload.Release(), true, false);
      Envelope->bDisposed.store(true);
     }
     return true;
    });
   ++SubmittedBatches;
   Batches.Add(MoveTemp(Batch));
   MaxActiveBatches = FMath::Max(MaxActiveBatches, Batches.Num());
  }
 }
};

FStoredSourceRetirement::FStoredSourceRetirement(FNativeChatBackgroundJobs& Jobs)
 : State(MakeShared<FStoredSourceRetirementState, ESPMode::ThreadSafe>(Jobs))
{ check(IsInGameThread()); }
FStoredSourceRetirement::~FStoredSourceRetirement() { Shutdown(); }

FStoredTranscriptPage FStoredSourceRetirement::AdoptPage(FNeoStackStoredMessagePage&& Page, uint64 ReadGeneration)
{
 check(!IsInGameThread());
 FStoredTranscriptPage Result;
 Result.NextBeforeIndex = Page.NextBeforeIndex; Result.NextAfterIndex = Page.NextAfterIndex;
 Result.bHasOlder = Page.bHasOlder; Result.bHasNewer = Page.bHasNewer; Result.bRequiresLegacyMigration = Page.bRequiresLegacyMigration;
 Result.Entries.Reserve(Page.Messages.Num());
 for (auto& Stored : Page.Messages)
 {
  auto Payload = MakeUnique<FStoredTranscriptSource>();
  auto& Target = Payload->Message; auto& Source = Stored.Message;
  Target.MessageId = Source.MessageId; Target.Revision = (ReadGeneration << 32) | (static_cast<uint64>(Stored.MessageIndex) + 1);
  Target.Role = Source.Role; Target.Timestamp = Source.Timestamp; Target.bIsStreaming = Source.bIsStreaming;
  Target.bStandaloneTextPrompt = Source.bStandaloneTextPrompt && Source.Contexts.IsEmpty() && Source.ProviderText.IsEmpty();
  Target.ContentBlocks.Reserve(Source.ContentBlocks.Num());
  for (int32 PartIndex = 0; PartIndex < Source.ContentBlocks.Num(); ++PartIndex)
  {
   auto& Input = Source.ContentBlocks[PartIndex];
   FACPTranscriptDisplayPart Part; Part.Type = Input.Type; Part.Timestamp = Input.Timestamp;
   Part.bSuccess = Input.bToolSuccess; Part.ImageCount = Input.ToolResultImages.Num();
   if (Input.Type == EACPContentBlockType::ToolResult || Input.Type == EACPContentBlockType::Image || (Source.Role == EACPMessageRole::User && Input.Type == EACPContentBlockType::Text))
   {
    const int32 Count = FMath::Min(Input.ToolResultImages.Num(), NativeStoredImagesPerTool);
    for (int32 ImageIndex = 0; ImageIndex < Count && Payload->Images.Num() < NativeStoredImagesPerMessage; ++ImageIndex)
    {
     const auto& Image = Input.ToolResultImages[ImageIndex];
     FStoredImageEntry Saved; Saved.PartIndex = PartIndex; Saved.ImageIndex = ImageIndex;
     Saved.bMetadataValid = Image.StoredFileName.Len() <= 256 && Image.MimeType.Len() <= 128;
     if (Saved.bMetadataValid)
     {
      Saved.Reference.FileName = Image.StoredFileName; Saved.Reference.MimeType = Image.MimeType; Saved.Reference.AttachmentId = Image.AttachmentId;
      Payload->Characters += Saved.Reference.FileName.Len() + Saved.Reference.MimeType.Len();
     }
     Payload->Images.Add(MoveTemp(Saved));
    }
   }
   if (Input.Type == EACPContentBlockType::ToolCall) Part.Source = MoveTemp(Input.ToolArguments);
   else if (Input.Type == EACPContentBlockType::ToolResult) Part.Source = MoveTemp(Input.ToolResultContent);
   else if (Input.Type != EACPContentBlockType::Image) Part.Source = MoveTemp(Input.Text);
   Part.ToolId = MoveTemp(Input.ToolCallId); Part.ToolName = MoveTemp(Input.ToolName);
   Part.ToolKind = MoveTemp(Input.ToolCallKind); Part.ToolStatus = MoveTemp(Input.ToolCallStatus);
   Part.ParentToolId = MoveTemp(Input.ParentToolCallId);
   Payload->Characters += static_cast<uint64>(Part.Source.Len()) + Part.ToolId.Len() + Part.ToolName.Len() + Part.ToolKind.Len() + Part.ToolStatus.Len() + Part.ParentToolId.Len();
   Target.ContentBlocks.Add(MoveTemp(Part));
  }
  FStoredTranscriptEntry Entry; Entry.MessageIndex = Stored.MessageIndex; Entry.MessageId = Source.MessageId; Entry.Revision = Target.Revision;
  State->LiveSources.fetch_add(1);
  Entry.Source = MakeShareable(Payload.Release(), [Owner = State](FStoredTranscriptSource* Value) { Owner->Release(Value); });
  Result.Entries.Add(MoveTemp(Entry));
 }
 // Contexts, provider prompts and encoded image bytes never enter the UI owner.
 Page.Messages.Reset();
 return Result;
}

FPreparedTranscriptWindow FStoredSourceRetirement::PrepareWindow(TArray<FStoredTranscriptEntry>&& Entries,
 const FBackgroundJobCancellation& Cancellation)
{
 check(!IsInGameThread());
 TArray<FACPTranscriptDisplayMessage> Sources; Sources.Reserve(Entries.Num());
 for (const auto& Entry : Entries)
 {
  if (Cancellation.IsCancelled()) { FPreparedTranscriptWindow Result; Result.bCancelled = true; return Result; }
  if (!Entry.Source || Entry.MessageId != Entry.Source->Message.MessageId || Entry.Revision != Entry.Source->Message.Revision)
  { FPreparedTranscriptWindow Result; Result.bCancelled = true; return Result; }
  State->WorkerClonedCharacters.fetch_add(Entry.Source->Characters);
  Sources.Add(Entry.Source->Message);
 }
 return PrepareTranscriptWindow(MoveTemp(Sources), Cancellation);
}
bool FStoredSourceRetirement::CanAcquire() const
{
 check(IsInGameThread());
 return !State->bStopped.load() && State->Jobs.IsRunning()
  && State->PendingSources.load() < PendingSourceThreshold && State->PendingCharacters.load() < PendingCharacterThreshold;
}
void FStoredSourceRetirement::Tick() { State->Tick(); }
void FStoredSourceRetirement::Shutdown()
{
 check(IsInGameThread());
 if (State->bStopped.exchange(true)) return;
 // Caller has joined Jobs before this explicit final teardown boundary.
 check(!State->Jobs.IsRunning());
 State->Scope.Cancel();
 if (State->Ticker.IsValid()) { FTSTicker::RemoveTicker(State->Ticker); State->Ticker.Reset(); }
 for (auto& Batch : State->Batches)
  for (auto& Envelope : Batch.Sources)
   if (!Envelope->bDisposed.load()) { State->Destroy(Envelope->Payload.Release(), true, true); Envelope->bDisposed.store(true); }
 for (auto& Envelope : State->Pending) State->Destroy(Envelope->Payload.Release(), true, true);
 State->Batches.Reset(); State->Pending.Reset();
}
FStoredSourceStats FStoredSourceRetirement::GetStats() const
{
 check(IsInGameThread());
 FStoredSourceStats Result;
 Result.LiveSources = State->LiveSources.load(); Result.PendingSources = State->PendingSources.load(); Result.PendingCharacters = State->PendingCharacters.load();
 Result.WorkerDestroyed = State->WorkerDestroyed.load(); Result.GameThreadDestroyed = State->GameThreadDestroyed.load(); Result.TeardownDestroyed = State->TeardownDestroyed.load();
 Result.WorkerClonedCharacters = State->WorkerClonedCharacters.load(); Result.GameThreadClonedCharacters = State->GameThreadClonedCharacters.load();
 Result.SubmittedBatches = State->SubmittedBatches; Result.RejectedBatches = State->RejectedBatches;
 Result.ActiveBatches = State->Batches.Num(); Result.MaxActiveBatches = State->MaxActiveBatches;
 return Result;
}
FStoredSourceRetirement& GetStoredSourceRetirement()
{
 static FStoredSourceRetirement Service(GetBackgroundJobs());
 return Service;
}
}

#undef LOCTEXT_NAMESPACE
