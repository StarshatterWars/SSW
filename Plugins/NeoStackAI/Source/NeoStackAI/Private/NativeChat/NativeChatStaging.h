// Copyright 2026 Betide Studio. All Rights Reserved.
#pragma once

#include "NativeChat/NativeChatPreparation.h"
#include "NativeChat/NativeChatPresentation.h"

namespace NeoStackNativeChat
{
struct FTranscriptWorkBudget
{
    // Counts bounded operations: one block, projected row, part scan or release.
    // Time is the primary yield boundary. Count ceilings still bound work on
    // unusually fast CPUs and metadata-heavy rows without forcing hundreds of
    // almost-empty UI wakes for a large, otherwise inexpensive message.
    int32 MaxOperations = 4096;
    // Must be at least TranscriptBlockCharacters to admit one bounded unit.
    int32 MaxCharacters = 2 * 1024 * 1024; // TCHAR units, including projected text
    double MaxSeconds = 0.002;
};
struct FTranscriptWorkDone
{
    int32 Operations = 0, Characters = 0;
    double Seconds = 0;
};
enum class ETranscriptStageResult : uint8 { Pending, Ready, Obsolete };

// Whole retained-window staging. The caller keeps the source presentation alive
// and leaves the visible Document/Rows in place until Ready and its own session,
// page-generation and every message-revision gate all pass. Expansion changes
// make Drain return Obsolete. No raw source string is copied during installation.
class FTranscriptStaging
{
public:
    FTranscriptStaging(FPreparedTranscriptWindow&& Prepared, const FTranscriptPresentation& Visible);
    ~FTranscriptStaging();
    FTranscriptStaging(const FTranscriptStaging&) = delete;
    FTranscriptStaging& operator=(const FTranscriptStaging&) = delete;
    ETranscriptStageResult Drain(const FTranscriptWorkBudget& Budget, FTranscriptWorkDone* OutDone = nullptr);
    const FTranscriptDocument& GetDocument() const;
    const TArray<FTranscriptBlockPtr>& GetRows() const;
    // Constant-size ownership swaps. This staging object then owns the old view;
    // move it into QueueTranscriptRetirement immediately, including on rejection.
    // bReuseUnchanged keeps the visible rows, blocks and headers of messages whose
    // revision is unchanged, so their generated widgets survive. Only a live
    // snapshot of the same page may reuse: stored pages and resets renumber
    // their page generation, which row widgets capture.
    bool Publish(FTranscriptDocument& Document, FTranscriptPresentation& Presentation,
        TArray<FTranscriptBlockPtr>& Rows, bool bReuseUnchanged = true);
    // Game-thread incremental destruction, also used for canceled preparations.
    bool DrainRetirement(const FTranscriptWorkBudget& Budget, FTranscriptWorkDone* OutDone = nullptr);
private:
    friend void RetireTranscriptView(FTranscriptDocument&, FTranscriptPresentation&, TArray<FTranscriptBlockPtr>&);
    struct FImpl;
    TUniquePtr<FImpl> Impl;
};

// Owns retired views after panel closure; lazily ticks on the game thread. Module
// Unregister MUST call ShutdownTranscriptRetirement before unloading this code or
// shutting down Slate/style/ICU. Normal close never waits for all row destruction.
// Reset/close helper: replaces the caller's three containers with empty values
// and queues their former ownership without visiting all rows on the close path.
void RetireTranscriptView(FTranscriptDocument& Document, FTranscriptPresentation& Presentation,
    TArray<FTranscriptBlockPtr>& Rows);
void QueueTranscriptRetirement(TUniquePtr<FTranscriptStaging>&& Staging);
void ShutdownTranscriptRetirement();
}
