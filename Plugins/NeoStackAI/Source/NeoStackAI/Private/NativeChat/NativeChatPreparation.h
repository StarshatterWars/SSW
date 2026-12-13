// Copyright 2026 Betide Studio. All Rights Reserved.
#pragma once

#include "NativeChat/NativeChatDocument.h"
#include "NativeChat/NativeChatBackgroundJobs.h"
#include "ACPTranscriptSnapshot.h"
#include "NativeChat/NativeChatPromptRecall.h"
#include "NativeChat/NativeChatFold.h"

namespace NeoStackNativeChat
{
// Cross-thread output is plain owned data: no FText, widget, UObject or iterator.
struct FPreparedTranscriptRow
{
    int32 Offset = 0;
    FString Text, Language;
    bool bCode = false, bCodeStart = false, bTable = false, bMarkdown = false;
    bool bParagraphBefore = false, bParagraphAfter = false;
};
struct FPreparedTranscriptSegment
{
    int32 Offset = 0;
    FString Text, Language;
    bool bGraphemeSplit = false, bStartsInCode = false;
    FNativeParagraphState ParagraphState;
    bool bParagraphBefore = false, bParagraphAfter = false;
    TArray<FPreparedTranscriptRow> Markdown;
};
struct FPreparedTranscriptPart
{
    EACPContentBlockType Type = EACPContentBlockType::Text;
    FString Prefix, Source, Suffix, ToolId, ToolName, ToolKind, ToolStatus, ParentToolId, FilePath; FText Label;
    int32 ResultIndex = INDEX_NONE, ImageCount = 0, ChildToolCount = 0;
    FDateTime Timestamp;
    bool bSuccess = true;
    TArray<FPreparedTranscriptSegment> Segments;
};
struct FTranscriptSourceMessage
{
    FACPChatMessage Message;
    uint64 Revision = 0;
};
struct FPreparedTranscriptMessage
{
    FGuid Id;
    uint64 Revision = 0;
    EACPMessageRole Role = EACPMessageRole::Assistant;
    bool bStreaming = false;
    FDateTime Timestamp;
    TArray<FPreparedTranscriptPart> Parts;
    int32 BlockCount = 0, RowCapacity = 0;
    // The receipt plan, computed on the worker with the same rule the
    // game-thread rebuild uses (NativeChatFold.h).
    FTranscriptFoldPlan Fold;
};
struct FPreparedTranscriptWindow
{
    TArray<FPreparedTranscriptMessage> Messages;
    FNativePromptRecallSeed PromptRecall;
    uint64 SegmentedCharacters = 0, MarkdownCharacters = 0, ParagraphSourceCharacters = 0;
    int32 BlockCount = 0, RowCapacity = 0;
    bool bCancelled = false;
};

// Call inside BackgroundJobs::Submit. The owned input is released on that worker.
// Cancellation is checked between parts/segments/markdown blocks; an allocator or
// individual ICU operation already running cannot be preempted.
FPreparedTranscriptWindow PrepareTranscriptWindow(TArray<FTranscriptSourceMessage>&& Sources,
    const FBackgroundJobCancellation& Cancellation);
FPreparedTranscriptWindow PrepareTranscriptWindow(TArray<FACPTranscriptDisplayMessage>&& Sources,
    const FBackgroundJobCancellation& Cancellation);

// Shared parser for worker preparation and the existing bounded append path.
// Source is at most TranscriptBlockCharacters; output owns every string.
TArray<FPreparedTranscriptRow> PrepareTranscriptMarkdown(const FString& Source,
    bool bStartsInCode, const FString& CodeLanguage, bool bParagraphBefore = false, bool bParagraphAfter = false);
}
