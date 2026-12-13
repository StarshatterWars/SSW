// Copyright 2026 Betide Studio. All Rights Reserved.
#pragma once
#include "NativeChat/NativeChatPreparation.h"
#include "Chat/ChatStore.h"

namespace NeoStackNativeChat
{
// Small immutable current-format reference only; encoded image data never enters
// a display owner. Limits match the menu and cap per-message metadata retention.
constexpr int32 NativeStoredImagesPerTool = 16, NativeStoredImagesPerMessage = 256;
struct FStoredToolImageReference
{
 FString FileName, MimeType;
 FGuid AttachmentId;
};
struct FStoredTranscriptSource;
struct FStoredSourceRetirementState;
struct FStoredTranscriptEntry
{
 int32 MessageIndex = INDEX_NONE;
 FGuid MessageId;
 uint64 Revision = 0;
 TSharedPtr<const FStoredTranscriptSource, ESPMode::ThreadSafe> Source;
};
// O(256) maximum; checks the exact source revision before copying bounded metadata.
// A missing sidecar is distinct from an unsupported legacy inline image.
bool FindStoredToolImage(const FStoredTranscriptEntry& Entry, int32 PartIndex, int32 ImageIndex,
 FStoredToolImageReference& Out, FText& Error);
struct FStoredTranscriptPage
{
 TArray<FStoredTranscriptEntry> Entries;
 int32 NextBeforeIndex = INDEX_NONE, NextAfterIndex = INDEX_NONE;
 bool bHasOlder = false, bHasNewer = false, bRequiresLegacyMigration = false;
};
struct FStoredSourceStats
{
 uint64 LiveSources = 0, PendingSources = 0, PendingCharacters = 0;
 uint64 WorkerDestroyed = 0, GameThreadDestroyed = 0, TeardownDestroyed = 0;
 uint64 WorkerClonedCharacters = 0, GameThreadClonedCharacters = 0;
 uint64 SubmittedBatches = 0, RejectedBatches = 0;
 int32 ActiveBatches = 0, MaxActiveBatches = 0;
};

// Owners contain display data and bounded saved-image references only. The final game-thread release transfers
// payload ownership to this service; failed submissions retain it for retry.
// Release all UI/future owners, shut down Jobs, then call Shutdown. That final
// module barrier is the only permitted synchronous payload-disposal boundary.
class FStoredSourceRetirement
{
public:
 explicit FStoredSourceRetirement(FNativeChatBackgroundJobs& Jobs);
 ~FStoredSourceRetirement();
 FStoredSourceRetirement(const FStoredSourceRetirement&) = delete;
 FStoredSourceRetirement& operator=(const FStoredSourceRetirement&) = delete;
 // Worker-only; moves display fields and destroys discarded canonical fields
 // on that worker. Does not read image sidecars or access Slate/UObjects.
 FStoredTranscriptPage AdoptPage(FNeoStackStoredMessagePage&& Page, uint64 ReadGeneration);
 FPreparedTranscriptWindow PrepareWindow(TArray<FStoredTranscriptEntry>&& Entries,
  const FBackgroundJobCancellation& Cancellation);
 bool CanAcquire() const;
 void Tick();
 void Shutdown();
 FStoredSourceStats GetStats() const;
 static constexpr int32 MaxBatchSources = 16, MaxConcurrentBatches = 2;
 static constexpr uint64 PendingSourceThreshold = 400, PendingCharacterThreshold = 64ull * 1024 * 1024;
private:
 TSharedRef<FStoredSourceRetirementState, ESPMode::ThreadSafe> State;
};
FStoredSourceRetirement& GetStoredSourceRetirement();
}
