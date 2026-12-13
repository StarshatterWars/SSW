// Copyright 2026 Betide Studio. All Rights Reserved.
#include "NativeChat/NativeChatPreparation.h"
#include "NativeChat/NativeChatPresentation.h"
#include "NativeChat/NativeChatFilePreview.h"
#include "Internationalization/BreakIterator.h"
#include "Internationalization/IBreakIterator.h"

namespace NeoStackNativeChat
{
namespace
{
int32 ScalarBoundary(const FString& Text, int32 End)
{
    if (End > 0 && End < Text.Len())
    {
        if (sizeof(TCHAR) == 2 && uint32(Text[End - 1]) >= 0xD800 && uint32(Text[End - 1]) <= 0xDBFF
            && uint32(Text[End]) >= 0xDC00 && uint32(Text[End]) <= 0xDFFF) --End;
        if (End > 0 && Text[End - 1] == TEXT('\r') && Text[End] == TEXT('\n')) --End;
    }
    return End;
}

FPreparedTranscriptPart ConsumePart(FACPTranscriptDisplayPart* Block, int32 Index)
{
    FPreparedTranscriptPart Part; Part.Prefix = Index > 0 ? TEXT("\n\n") : TEXT("");
    if (!Block) return Part;
    Part.Type = Block->Type; Part.Source = MoveTemp(Block->Source);
    Part.ToolId = MoveTemp(Block->ToolId); Part.ToolName = MoveTemp(Block->ToolName);
    Part.ToolKind = MoveTemp(Block->ToolKind); Part.ToolStatus = MoveTemp(Block->ToolStatus);
    Part.ParentToolId = MoveTemp(Block->ParentToolId);
    Part.Timestamp = Block->Timestamp; Part.bSuccess = Block->bSuccess; Part.ImageCount = Block->ImageCount;
    switch (Part.Type)
    {
    case EACPContentBlockType::Thought: Part.Prefix += TEXT("Thinking\n"); break;
    case EACPContentBlockType::ToolCall:
        Part.Prefix += TEXT("Tool: ") + Part.ToolName + TEXT("\n");
        Part.FilePath = ExtractNativeToolFilePath(Part.ToolKind, Part.Source); break;
    case EACPContentBlockType::ToolResult:
        Part.Prefix += Part.bSuccess ? TEXT("Tool result\n") : TEXT("Tool failed\n");
        if (Block->ImageCount > 0) Part.Suffix = TEXT("\n[Tool-result images: use the Images menu]"); break;
    case EACPContentBlockType::Image: Part.Prefix += TEXT("[Recorded image: use Images to preview; missing data is unavailable]"); break;
    case EACPContentBlockType::Error: Part.Prefix += TEXT("Error: "); break;
    default: break;
    }
    return Part;
}

FPreparedTranscriptPart ConsumePart(FACPContentBlock* Block, int32 Index)
{
    FPreparedTranscriptPart Part;
    Part.Prefix = Index > 0 ? TEXT("\n\n") : TEXT("");
    if (!Block) return Part;
    Part.Type = Block->Type;
    Part.ToolId = MoveTemp(Block->ToolCallId); Part.ToolName = MoveTemp(Block->ToolName);
    Part.ToolKind = MoveTemp(Block->ToolCallKind); Part.ToolStatus = MoveTemp(Block->ToolCallStatus);
    Part.ParentToolId = MoveTemp(Block->ParentToolCallId);
    Part.Timestamp = Block->Timestamp; Part.bSuccess = Block->bToolSuccess; Part.ImageCount = Block->ToolResultImages.Num();
    switch (Part.Type)
    {
    case EACPContentBlockType::Thought:
        Part.Prefix += TEXT("Thinking\n"); Part.Source = MoveTemp(Block->Text); break;
    case EACPContentBlockType::ToolCall:
        Part.Prefix += TEXT("Tool: ") + Part.ToolName + TEXT("\n"); Part.Source = MoveTemp(Block->ToolArguments);
        Part.FilePath = ExtractNativeToolFilePath(Part.ToolKind, Part.Source); break;
    case EACPContentBlockType::ToolResult:
        Part.Prefix += Part.bSuccess ? TEXT("Tool result\n") : TEXT("Tool failed\n");
        Part.Source = MoveTemp(Block->ToolResultContent);
        if (!Block->ToolResultImages.IsEmpty()) Part.Suffix = TEXT("\n[Tool-result images: use the Images menu]");
        break;
    case EACPContentBlockType::Image: Part.Prefix += TEXT("[Recorded image: use Images to preview; missing data is unavailable]"); break;
    case EACPContentBlockType::Error: Part.Prefix += TEXT("Error: "); Part.Source = MoveTemp(Block->Text); break;
    default: Part.Source = MoveTemp(Block->Text); break;
    }
    return Part;
}
}

TArray<FPreparedTranscriptRow> PrepareTranscriptMarkdown(const FString& Source, bool bStartsInCode, const FString& CodeLanguage, bool bParagraphBefore, bool bParagraphAfter)
{
    check(Source.Len() <= TranscriptBlockCharacters);
    TArray<FPreparedTranscriptRow> Rows;
    TArray<FTextRange> Lines;
    FTextRange::CalculateLineRangesFromString(Source, Lines);
    bool Code = bStartsInCode, CodeStart = false, Table = false;
    FString Language = CodeLanguage, Buffer;
    int32 Start = 0;
    auto Flush = [&]
    {
        if (Buffer.IsEmpty() && !CodeStart) return;
        FMarkdownTableData TableData;
        const auto Result = Table ? ParseMarkdownTable(Buffer, TableData) : EMarkdownTableParseResult::NotTable;
        FPreparedTranscriptRow Row;
        Row.Offset = Start; Row.Text = MoveTemp(Buffer); Row.Language = Language;
        Row.bCode = Code; Row.bCodeStart = CodeStart;
        Row.bTable = Result == EMarkdownTableParseResult::RichTable;
        Row.bMarkdown = !Code && Result != EMarkdownTableParseResult::PlainText;
        Rows.Add(MoveTemp(Row));
        CodeStart = false;
    };
    for (const auto& Range : Lines)
    {
        const FString Line = Source.Mid(Range.BeginIndex, Range.Len());
        const FString Trimmed = Line.TrimStartAndEnd();
        if (Trimmed.StartsWith(TEXT("```")))
        {
            Flush(); Code = !Code; CodeStart = Code;
            Language = Code ? Trimmed.Mid(3) : FString(); Start = Range.EndIndex + 1; Table = false;
            continue;
        }
        const bool IsTable = !Code && Line.Contains(TEXT("|"));
        if (!Code && (!Buffer.IsEmpty() && (IsTable != Table || Trimmed.IsEmpty()))) Flush();
        if (Buffer.IsEmpty()) { Start = Range.BeginIndex; Table = IsTable; }
        if (!Trimmed.IsEmpty() || Code)
        {
            if (!Buffer.IsEmpty()) Buffer += TEXT("\n");
            Buffer += Line;
        }
    }
    Flush();
    if (!Rows.IsEmpty())
    {
        auto& First = Rows[0]; auto& Last = Rows.Last();
        First.bParagraphBefore = bParagraphBefore && First.Offset == 0 && First.bMarkdown && !First.bCode && !First.bTable;
        Last.bParagraphAfter = bParagraphAfter && Last.bMarkdown && !Last.bCode && !Last.bTable;
    }
    return Rows;
}

static bool IsStandalonePrompt(const FACPChatMessage& Message)
{
    return Message.bStandaloneTextPrompt && Message.Contexts.IsEmpty() && Message.ProviderText.IsEmpty();
}
static bool IsStandalonePrompt(const FACPTranscriptDisplayMessage& Message)
{
    return Message.bStandaloneTextPrompt;
}
static FACPChatMessage& SnapshotMessage(FTranscriptSourceMessage& Source) { return Source.Message; }
static FACPTranscriptDisplayMessage& SnapshotMessage(FACPTranscriptDisplayMessage& Source) { return Source; }

template<typename TSource>
static FPreparedTranscriptWindow PrepareTranscriptWindowImpl(TArray<TSource>& Sources,
    const FBackgroundJobCancellation& Cancellation)
{
    // A fresh iterator belongs to this job; never use a shared cached iterator.
    // UE5.8 ICUBreakIterator::SetStringRef borrows the backing FString. Clear the
    // reference before destroying/moving Text and before this owned iterator dies.
    FPreparedTranscriptWindow Window;
    Window.Messages.Reserve(Sources.Num());
    for (auto& Source : Sources)
    {
        if (Cancellation.IsCancelled()) { Window.bCancelled = true; return Window; }
        auto& Input = SnapshotMessage(Source);
        FPreparedTranscriptMessage Message;
        Message.Id = Input.MessageId; Message.Revision = Source.Revision;
        Message.Role = Input.Role; Message.bStreaming = Input.bIsStreaming;
        Message.Timestamp = Input.Timestamp;
        const int32 PartCount = FMath::Max(1, Input.ContentBlocks.Num());
        Message.Parts.Reserve(PartCount);
        for (int32 PartIndex = 0; PartIndex < PartCount; ++PartIndex)
        {
            if (Cancellation.IsCancelled()) { Window.bCancelled = true; return Window; }
            auto Part = ConsumePart(Input.ContentBlocks.IsValidIndex(PartIndex)
                ? &Input.ContentBlocks[PartIndex] : nullptr, PartIndex);
            const FString Text = Part.Prefix + Part.Source + Part.Suffix;
            Window.SegmentedCharacters += Text.Len();
            TSharedRef<IBreakIterator> Boundaries = FBreakIterator::CreateCharacterBoundaryIterator();
            Boundaries->SetStringRef(Text);
            int32 Offset = 0;
            bool InCode = false;
            FString Language;
            FNativeParagraphState ParagraphState;
            do
            {
                if (Cancellation.IsCancelled())
                {
                    Boundaries->ClearString(); Window.bCancelled = true; return Window;
                }
                int32 End = Offset + FMath::Min(TranscriptBlockCharacters, Text.Len() - Offset);
                bool GraphemeSplit = false;
                if (End < Text.Len())
                {
                    const int32 Candidate = Boundaries->MoveToCandidateBefore(End + 1);
                    if (Candidate > Offset && Candidate <= End) End = Candidate;
                    else { End = ScalarBoundary(Text, End); GraphemeSplit = true; }
                    bool LineBreak = false;
                    for (int32 Index = End - 1; Index >= Offset + TranscriptBlockCharacters / 2; --Index)
                        if (Text[Index] == TEXT('\n')) { End = Index + 1; GraphemeSplit = false; LineBreak = true; break; }
                    if (!LineBreak)
                        for (int32 Index = End - 1; Index >= Offset + TranscriptBlockCharacters / 2; --Index)
                            if ((Text[Index] == TEXT(' ') || Text[Index] == TEXT('\t'))
                                && Boundaries->MoveToCandidateBefore(Index + 2) == Index + 1)
                            { End = Index + 1; GraphemeSplit = false; break; }
                    End = ScalarBoundary(Text, End);
                }
                FPreparedTranscriptSegment Segment;
                Segment.Offset = Offset; Segment.Text = Text.Mid(Offset, End - Offset);
                Segment.bGraphemeSplit = GraphemeSplit; Segment.bStartsInCode = InCode; Segment.Language = Language;
                FNativeParagraphSegment Paragraph;
                if (Part.Type == EACPContentBlockType::Text || Part.Type == EACPContentBlockType::Thought)
                    Paragraph = InspectNativeParagraphSegment(Segment.Text, ParagraphState);
                Window.ParagraphSourceCharacters += Paragraph.InspectedCharacters;
                Segment.ParagraphState = ParagraphState; ParagraphState = Paragraph.End;
                Segment.bParagraphBefore = Paragraph.bContinuesBefore;
                if (!Part.Segments.IsEmpty())
                {
                    auto& Previous = Part.Segments.Last();
                    Previous.bParagraphAfter = Segment.bParagraphBefore;
                    if (!Previous.Markdown.IsEmpty())
                    {
                        auto& Last = Previous.Markdown.Last();
                        Last.bParagraphAfter = Previous.bParagraphAfter && Last.bMarkdown && !Last.bCode && !Last.bTable;
                    }
                }
                for (int32 Fence = Segment.Text.Find(TEXT("```")); Fence != INDEX_NONE;
                    Fence = Segment.Text.Find(TEXT("```"), ESearchCase::CaseSensitive, ESearchDir::FromStart, Fence + 3))
                {
                    int32 Begin = Fence;
                    while (Begin > 0 && Segment.Text[Begin - 1] == TEXT(' ')) --Begin;
                    if (Fence - Begin <= 3 && (Begin == 0 || Segment.Text[Begin - 1] == TEXT('\n')))
                    {
                        InCode = !InCode;
                        int32 FenceEnd = Segment.Text.Find(TEXT("\n"), ESearchCase::CaseSensitive, ESearchDir::FromStart, Fence + 3);
                        if (FenceEnd == INDEX_NONE) FenceEnd = Segment.Text.Len();
                        Language = InCode ? Segment.Text.Mid(Fence + 3, FenceEnd - Fence - 3).TrimStartAndEnd() : FString();
                    }
                }
                if (Message.Role == EACPMessageRole::Assistant
                    && (Part.Type == EACPContentBlockType::Text || Part.Type == EACPContentBlockType::Thought))
                {
                    const int32 Prefix = FMath::Clamp(Part.Prefix.Len() - Offset, 0, Segment.Text.Len());
                    const int32 Suffix = FMath::Clamp(End - Part.Prefix.Len() - Part.Source.Len(), 0, Segment.Text.Len() - Prefix);
                    const FString Content = Segment.Text.Mid(Prefix, Segment.Text.Len() - Prefix - Suffix);
                    Window.MarkdownCharacters += Content.Len();
                    Segment.Markdown = PrepareTranscriptMarkdown(Content, Segment.bStartsInCode, Segment.Language, Segment.bParagraphBefore, Segment.bParagraphAfter);
                    for (auto& Row : Segment.Markdown) Row.Offset += Offset + Prefix;
                    Message.RowCapacity += Segment.Markdown.Num();
                }
                else ++Message.RowCapacity;
                Part.Segments.Add(MoveTemp(Segment)); ++Message.BlockCount;
                Offset = End;
            } while (Offset < Text.Len());
            Boundaries->ClearString();
            if (Part.Type == EACPContentBlockType::ToolCall || Part.Type == EACPContentBlockType::ToolResult)
                Part.Label = TranscriptToolLabel(Part.Source, Part.ToolName);
            Message.Parts.Add(MoveTemp(Part));
        }
        TMap<FString, int32> Calls, Results, ChildCounts;
        TArray<FTranscriptFoldPart> FoldParts; FoldParts.Reserve(Message.Parts.Num());
        for (int32 Index = 0; Index < Message.Parts.Num(); ++Index)
        {
            if (Cancellation.IsCancelled()) { Window.bCancelled = true; return Window; }
            const auto& Part = Message.Parts[Index];
            if (Part.Type == EACPContentBlockType::ToolCall && !Part.ToolId.IsEmpty()) Calls.Add(Part.ToolId, Index);
            if (Part.Type == EACPContentBlockType::ToolResult && !Part.ToolId.IsEmpty()) Results.Add(Part.ToolId, Index);
            if (Part.Type == EACPContentBlockType::ToolCall && !Part.ParentToolId.IsEmpty()) ++ChildCounts.FindOrAdd(Part.ParentToolId);
            FTranscriptFoldPart Fold;
            Fold.Type = Part.Type; Fold.ToolId = Part.ToolId; Fold.ToolKind = Part.ToolKind; Fold.ToolStatus = Part.ToolStatus;
            Fold.FilePath = Part.FilePath; Fold.Label = Part.Label.ToString();
            Fold.Timestamp = Part.Timestamp; Fold.bSuccess = Part.bSuccess;
            Fold.bAwaitsUser = Part.Type == EACPContentBlockType::ToolCall && IsTranscriptUserQuestionTool(Part.ToolName);
            switch (Part.Type)
            {
            case EACPContentBlockType::ToolResult: Fold.ResultTail = Part.Source.Right(512); break;
            case EACPContentBlockType::Thought: Fold.TitleLine = TranscriptFirstLine(Part.Source); break;
            case EACPContentBlockType::Text: Fold.TitleLine = Part.Source.Left(TranscriptInterimPreviewCharacters); break;
            default: break;
            }
            FoldParts.Add(MoveTemp(Fold));
        }
        for (auto& Part : Message.Parts)
        {
            if (Cancellation.IsCancelled()) { Window.bCancelled = true; return Window; }
            if (const int32* Index = Results.Find(Part.ToolId)) Part.ResultIndex = *Index;
            Part.ChildToolCount = ChildCounts.FindRef(Part.ToolId);
        }
        if (Message.Role == EACPMessageRole::Assistant) Message.Fold = ComputeTranscriptFold(FoldParts, Message.bStreaming);
        Message.RowCapacity += PartCount + 2;
        Window.RowCapacity += Message.RowCapacity; Window.BlockCount += Message.BlockCount;
        // The existing owned worker already visits every prepared message.
        // Recall adds no history pass on the game thread, and never retains
        // provider context, media bytes or presentation prefixes as prompt text.
        ++Window.PromptRecall.VisitedMessages;
        if (Message.Role == EACPMessageRole::User && !Message.bStreaming)
        {
            if (IsStandalonePrompt(Input) && Message.Parts.Num() == 1 && Message.Parts[0].Type == EACPContentBlockType::Text)
                Window.PromptRecall.Add(Message.Id, Message.Parts[0].Source);
            else ++Window.PromptRecall.SkippedUnsupported;
        }
        Window.Messages.Add(MoveTemp(Message));
    }
    return Window;
}

FPreparedTranscriptWindow PrepareTranscriptWindow(TArray<FTranscriptSourceMessage>&& Sources,
    const FBackgroundJobCancellation& Cancellation) { return PrepareTranscriptWindowImpl(Sources, Cancellation); }
FPreparedTranscriptWindow PrepareTranscriptWindow(TArray<FACPTranscriptDisplayMessage>&& Sources,
    const FBackgroundJobCancellation& Cancellation) { return PrepareTranscriptWindowImpl(Sources, Cancellation); }
}
