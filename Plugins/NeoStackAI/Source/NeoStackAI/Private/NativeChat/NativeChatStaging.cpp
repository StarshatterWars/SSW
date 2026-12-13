// Copyright 2026 Betide Studio. All Rights Reserved.
#include "NativeChat/NativeChatStaging.h"
#include "NativeChat/NativeChatToolDetail.h"
#include "NativeChat/NativeChatFold.h"
#include "Containers/Ticker.h"
#include "HAL/PlatformTime.h"

#define LOCTEXT_NAMESPACE "NeoStack.NativeChatStaging"

namespace NeoStackNativeChat
{
namespace
{
FString ShortFirstLine(const FString& Text)
{
    FString Line = Text.Left(512).TrimStartAndEnd();
    int32 End;
    if (Line.FindChar(TEXT('\n'), End)) Line.LeftInline(End);
    return Line.Replace(TEXT("**"), TEXT("")).Replace(TEXT("`"), TEXT("")).TrimStartAndEnd();
}

struct FWorkSlice
{
    explicit FWorkSlice(const FTranscriptWorkBudget& In) : Budget(In), Started(FPlatformTime::Seconds()) {}
    const FTranscriptWorkBudget& Budget;
    FTranscriptWorkDone Done;
    double Started;
    bool CanContinue() const
    {
        // Every unit is <= 2048 characters. Reserving that allowance BEFORE the
        // next unit prevents a long final operation from overshooting the quota.
        return Done.Operations < FMath::Max(0, Budget.MaxOperations)
            && Done.Characters <= Budget.MaxCharacters - TranscriptBlockCharacters
            && Budget.MaxSeconds > 0 && FPlatformTime::Seconds() - Started < Budget.MaxSeconds;
    }
    void Finish(FTranscriptWorkDone* Out)
    {
        Done.Seconds = FPlatformTime::Seconds() - Started;
        if (Out) *Out = Done;
    }
};
}

struct FTranscriptStaging::FImpl
{
    FPreparedTranscriptWindow Prepared;
    FTranscriptDocument Document;
    FTranscriptPresentation Presentation;
    TArray<FTranscriptBlockPtr> Rows;
    const FTranscriptPresentation* Visible;
    uint64 VisibleExpansionRevision;
    bool bReady = false, bPublished = false, bRetiring = false;
    enum class EPhase : uint8 { Message, Part, Block, Scan, StartBody,
        Activity, Step, StepAfterBody, FinalBodies, Body, Footer, EndMessage, Done };
    EPhase Phase = EPhase::Message, AfterBody = EPhase::Footer;
    int32 MessageIndex = 0, PartIndex = 0, BlockIndex = 0, ScanIndex = 0;
    int32 StepIndex = 0, BodyPart = 0, BodyBlock = 0, BodyRow = 0, PendingResult = INDEX_NONE;
    bool bAssistant = false, bRunning = false, bBodyDetail = false, bBodyCode = false;
    FNativeToolRecordBudget RecordBudget;
    TMap<int32, TSharedPtr<const FNativeToolDetailRecord>> ToolRecords;
    // Persistent iterators avoid repeatedly scanning a growing prefix of holes.
    TUniquePtr<decltype(Presentation.Headers.CreateIterator())> HeaderRetirement;
    TUniquePtr<decltype(Presentation.Projected.CreateIterator())> ProjectedRetirement;
    TUniquePtr<decltype(Presentation.Expanded.CreateIterator())> ExpandedRetirement;
    TUniquePtr<decltype(Document.Messages.CreateIterator())> DocumentRetirement;
    int32 RetirementPhase = 0;

    FImpl(FPreparedTranscriptWindow&& In, const FTranscriptPresentation& InVisible)
        : Prepared(MoveTemp(In)), Visible(&InVisible), VisibleExpansionRevision(InVisible.ExpansionRevision)
    {
        // Reserve allocates uninitialized reference storage; it does not walk or
        // initialize every row. No existing prefix is relocated on later Add.
        Rows.Reserve(Prepared.RowCapacity);
        Presentation.ExpansionRevision = VisibleExpansionRevision;
    }
    FPreparedTranscriptMessage& Input() { return Prepared.Messages[MessageIndex]; }
    FTranscriptDocument::FMessage& Message() { return Document.Messages.FindChecked(Input().Id); }
    void SeedExpanded(const FTranscriptBlockId& Id)
    {
        if (Visible->Expanded.Contains(Id)) Presentation.Expanded.Add(Id);
    }
    void Emit(const FTranscriptBlockPtr& Row)
    {
        Rows.Add(Row); Presentation.Projected.FindChecked(Input().Id).Rows.Add(Row);
        Presentation.Stats.RowReferences += 2;
    }
    void BeginBody(int32 Index, bool Detail, bool Code, EPhase Next)
    {
        BodyPart = Index; BodyBlock = BodyRow = 0;
        bBodyDetail = Detail; bBodyCode = Code; AfterBody = Next; Phase = EPhase::Body;
    }
    int32 BodyOne()
    {
        auto& Part = Message().Parts[BodyPart];
        if (!Part.Blocks.IsValidIndex(BodyBlock)) { Phase = AfterBody; return 0; }
        if (BodyRow == 0)
        {
            ++Presentation.Stats.BodyBlockVisits;
            if (BodyPart == Message().Parts.Num() - 1 && BodyBlock == Part.Blocks.Num() - 1)
            {
                auto& Cache = Presentation.Projected.FindChecked(Input().Id);
                Cache.TailRow = Cache.Rows.Num();
            }
        }
        const auto& Block = Part.Blocks[BodyBlock];
        auto& Segment = Input().Parts[BodyPart].Segments[BodyBlock];
        const bool Markdown = bAssistant && !bBodyCode
            && (Part.Type == EACPContentBlockType::Text || Part.Type == EACPContentBlockType::Thought);
        if (!Block->Presentation)
        {
            Block->Presentation = MakeShared<FTranscriptRowPresentation>();
            auto& View = *Block->Presentation;
            View.bDetail = bBodyDetail; View.bCode = bBodyCode;
            View.ImageCount = BodyBlock == 0 && !bBodyDetail && (Part.Type == EACPContentBlockType::Image || (!bAssistant && Part.Type == EACPContentBlockType::Text)) ? FMath::Max(Part.Type == EACPContentBlockType::Image ? 1 : 0, Part.ImageCount) : 0;
            View.ImagePartIndex = View.ImageCount > 0 ? BodyPart : INDEX_NONE;
            View.bCodeStart = bBodyCode && BodyBlock == 0;
            View.Language = bBodyCode ? (Part.Type == EACPContentBlockType::ToolCall ? TEXT("Input") : TEXT("Output")) : FString();
            const int32 Start = Block->Id.SourceOffset, End = Start + Block->NumCharacters();
            View.PrefixCharacters = FMath::Clamp(Part.Prefix.Len() - Start, 0, Block->NumCharacters());
            View.SuffixCharacters = FMath::Clamp(End - Part.Prefix.Len() - Part.Source.Len(), 0, Block->NumCharacters() - View.PrefixCharacters);
            if (Block->Type == EACPContentBlockType::Image) View.PrefixCharacters = View.SuffixCharacters = 0;
            if (Markdown)
            {
                Block->ParsedRevision = Block->TextRevision; Block->ParsedRows.Reserve(Segment.Markdown.Num());
            }
        }
        if (Markdown)
        {
            if (!Segment.Markdown.IsValidIndex(BodyRow)) { ++BodyBlock; BodyRow = 0; return 0; }
            auto& PreparedRow = Segment.Markdown[BodyRow++];
            auto Row = MakeShared<FTranscriptBlock>();
            Row->Id = {Input().Id, BodyPart, PreparedRow.Offset}; Row->Role = Block->Role; Row->Type = Block->Type;
            Row->bStreaming = Block->bStreaming; Row->bFirstInMessage = Block->bFirstInMessage && BodyRow == 1;
            Row->Text = MoveTemp(PreparedRow.Text); Row->Counters = Document.Counters;
            Row->bParagraphBefore = PreparedRow.bParagraphBefore; Row->bParagraphAfter = PreparedRow.bParagraphAfter;
            Row->Presentation = MakeShared<FTranscriptRowPresentation>(*Block->Presentation);
            auto& View = *Row->Presentation;
            View.PrefixCharacters = View.SuffixCharacters = 0;
            View.bCode = PreparedRow.bCode; View.bCodeStart = PreparedRow.bCodeStart;
            View.bTable = PreparedRow.bTable; View.bMarkdown = PreparedRow.bMarkdown;
            View.Language = MoveTemp(PreparedRow.Language);
            Block->ParsedRows.Add(Row);
            Emit(Row); return Row->NumCharacters();
        }
        ++BodyBlock; Emit(Block); return Block->NumCharacters();
    }
    int32 One()
    {
        switch (Phase)
        {
        case EPhase::Message:
        {
            if (!Prepared.Messages.IsValidIndex(MessageIndex)) { bReady = true; Phase = EPhase::Done; return 0; }
            auto& New = Document.Messages.Add(Input().Id);
            New.Revision = Input().Revision; New.bInitialized = true;
            New.Role = Input().Role; New.bStreaming = Input().bStreaming; New.Timestamp = Input().Timestamp;
            New.Parts.Reserve(Input().Parts.Num()); New.Blocks.Reserve(Input().BlockCount);
            auto& Projection = Presentation.Projected.Add(Input().Id);
            Projection.Revision = Input().Revision; Projection.Rows.Reserve(Input().RowCapacity);
            Projection.FirstRow = Rows.Num();
            bAssistant = New.Role == EACPMessageRole::Assistant; bRunning = New.bStreaming;
            RecordBudget = {}; ToolRecords.Reset();
            PartIndex = 0; Phase = EPhase::Part; ++Document.Counters->MessageUpdates;
            return 0;
        }
        case EPhase::Part:
        {
            if (!Input().Parts.IsValidIndex(PartIndex))
            {
                if (!Message().Blocks.IsEmpty()) Message().Blocks.Last()->bStreaming = bRunning;
                ScanIndex = 0; Phase = EPhase::Scan; return 0;
            }
            auto& From = Input().Parts[PartIndex];
            FTranscriptDocument::FPart Part;
            Part.Type = From.Type; Part.Prefix = MoveTemp(From.Prefix); Part.Source = MoveTemp(From.Source); Part.Suffix = MoveTemp(From.Suffix);
            Part.ToolId = MoveTemp(From.ToolId); Part.ToolName = MoveTemp(From.ToolName);
            Part.ToolKind = MoveTemp(From.ToolKind); Part.ToolStatus = MoveTemp(From.ToolStatus);
            Part.ParentToolId = MoveTemp(From.ParentToolId);
            Part.Timestamp = From.Timestamp; Part.bSuccess = From.bSuccess;
            Part.ImageCount = From.ImageCount;
            Part.FirstBlockIndex = Message().Blocks.Num(); Part.Blocks.Reserve(From.Segments.Num());
            Message().Parts.Add(MoveTemp(Part)); BlockIndex = 0; Phase = EPhase::Block;
            ++Document.Counters->FormattedParts; ++Document.Counters->RebuiltParts;
            return 0;
        }
        case EPhase::Block:
        {
            auto& Part = Message().Parts[PartIndex]; auto& Segments = Input().Parts[PartIndex].Segments;
            if (!Segments.IsValidIndex(BlockIndex)) { ++PartIndex; Phase = EPhase::Part; return 0; }
            auto& Segment = Segments[BlockIndex++];
            auto Block = MakeShared<FTranscriptBlock>();
            Block->Id = {Input().Id, PartIndex, Segment.Offset}; Block->Type = Part.Type; Block->Role = Input().Role;
            Block->bFirstInMessage = Message().Blocks.IsEmpty(); Block->bGraphemeSplit = Segment.bGraphemeSplit;
            Block->bStartsInCode = Segment.bStartsInCode; Block->CodeLanguage = MoveTemp(Segment.Language);
            Block->ParagraphState = Segment.ParagraphState;
            Block->bParagraphBefore = Segment.bParagraphBefore; Block->bParagraphAfter = Segment.bParagraphAfter;
            Block->Text = MoveTemp(Segment.Text); Block->Counters = Document.Counters;
            Part.Blocks.Add(Block); Message().Blocks.Add(Block);
            ++Document.Counters->PreparedBlocks; ++Document.Counters->FlattenedBlockReferences;
            ++Document.Counters->MetadataBlockVisits;
            return Block->NumCharacters();
        }
        case EPhase::Scan:
            if (Message().Parts.IsValidIndex(ScanIndex))
            {
                const auto& Part = Message().Parts[ScanIndex];
                if (auto Record = MakeNativeToolRecord(Part, RecordBudget)) ToolRecords.Add(ScanIndex, MoveTemp(Record));
                SeedExpanded({Input().Id, ScanIndex++, -1});
            }
            else { PartIndex = 0; Phase = EPhase::StartBody; }
            return 0;
        case EPhase::StartBody:
            if (bAssistant && TranscriptHasReceipt(Input().Fold, bRunning)) { Phase = EPhase::Activity; return 0; }
            if (Message().Parts.IsValidIndex(PartIndex)) BeginBody(PartIndex++, false, false, EPhase::StartBody);
            else Phase = EPhase::Footer;
            return 0;
        case EPhase::Activity:
        {
            SeedExpanded({Input().Id, -1, -1});
            auto Row = Presentation.Header({Input().Id, -1, -1}, ETranscriptRowKind::Activity);
            auto& View = *Row->Presentation;
            const auto& Fold = Input().Fold; const auto& Parts = Message().Parts;
            ApplyTranscriptActivity(View, Fold, bRunning,
                Fold.Steps.IsEmpty() ? Message().Timestamp : Parts[Fold.Steps[0]].Timestamp, Parts.Last().Timestamp);
            // A collapsed streaming thought updates the receipt's newest row in
            // place through the header-only append path.
            if (bRunning && !View.bExpanded && !Parts.IsEmpty() && Parts.Last().Type == EACPContentBlockType::Thought)
            {
                auto& Cache = Presentation.Projected.FindChecked(Input().Id);
                Cache.ThoughtRow = Cache.Rows.Num();
            }
            // Collapsed receipts fold every step into their body rows; only an
            // open receipt promotes its steps to list rows of their own.
            Emit(Row); StepIndex = View.bExpanded ? 0 : Fold.Steps.Num();
            Phase = EPhase::Step; return 128;
        }
        case EPhase::Step:
        {
            if (!Input().Fold.Steps.IsValidIndex(StepIndex)) { PartIndex = 0; Phase = EPhase::FinalBodies; return 0; }
            const int32 Position = StepIndex++, Index = Input().Fold.Steps[Position];
            const auto& Parts = Message().Parts; const auto& Part = Parts[Index];
            if (Part.Type == EACPContentBlockType::Text) { BeginBody(Index, true, false, EPhase::Step); return 0; }
            const bool Thought = Part.Type == EACPContentBlockType::Thought;
            auto Row = Presentation.Header({Input().Id, Index, -1}, Thought ? ETranscriptRowKind::Thought : ETranscriptRowKind::Tool);
            auto& View = *Row->Presentation;
            const int32 PreparedResultIndex = Input().Parts[Index].ResultIndex;
            const int32* ResultIndex = Parts.IsValidIndex(PreparedResultIndex) ? &PreparedResultIndex : nullptr;
            const auto* Result = ResultIndex ? &Parts[*ResultIndex] : Part.Type == EACPContentBlockType::ToolResult ? &Part : nullptr;
            const FString& Status = Result && !Result->ToolStatus.IsEmpty() ? Result->ToolStatus : Part.ToolStatus;
            View.bFailed = Status == TEXT("failed") || (Result && !Result->bSuccess);
            View.bRunning = bRunning && !View.bFailed && (Status == TEXT("pending") || Status == TEXT("in_progress") || (Status.IsEmpty() && !Result));
            if (Thought) View.bRunning = bRunning && Position == Input().Fold.Steps.Num() - 1;
            View.Started = Part.Timestamp;
            View.Title = Thought ? FText::FromString(ShortFirstLine(Part.Source)) : TranscriptToolVerb(Result && !Result->ToolKind.IsEmpty() ? Result->ToolKind : Part.ToolKind, View.bRunning);
            if (View.Title.IsEmpty()) View.Title = LOCTEXT("Thinkingd08d8d", "Thinking");
            View.Label = Thought ? FText() : Input().Parts[Index].Label;
            View.FilePath = Input().Parts[Index].FilePath;
            View.ParentToolId = Part.ParentToolId.Left(512);
            View.ChildToolCount = Input().Parts[Index].ChildToolCount;
            View.ToolInput = Part.Type == EACPContentBlockType::ToolCall ? ToolRecords.FindRef(Index) : nullptr;
            View.ToolOutput = Result ? ToolRecords.FindRef(ResultIndex ? *ResultIndex : Index) : nullptr;
            View.ImageCount = !Thought && Result ? Result->ImageCount : 0;
            View.ImagePartIndex = View.ImageCount > 0 ? (ResultIndex ? *ResultIndex : Index) : INDEX_NONE;
            View.State = (View.bFailed ? LOCTEXT("Failed09fef5", "Failed") : (!bRunning && (Status == TEXT("pending") || Status == TEXT("in_progress")) ? LOCTEXT("Interrupted50be3a", "Interrupted") : FText::FromString(TEXT(""))));
            if (View.bRunning && Result && !View.bExpanded)
            {
                FString Tail = Result->Source.Right(512).TrimStartAndEnd();
                int32 Newline; if (Tail.FindLastChar(TEXT('\n'), Newline)) Tail.RightChopInline(Newline + 1);
                View.Preview = FText::FromString(Tail);
            }
            if (Thought && Index == Parts.Num() - 1)
            {
                auto& Cache = Presentation.Projected.FindChecked(Input().Id);
                Cache.ThoughtRow = Cache.Rows.Num();
            }
            Emit(Row);
            if (View.bExpanded)
            {
                PendingResult = ResultIndex && *ResultIndex != Index ? *ResultIndex : INDEX_NONE;
                BeginBody(Index, true, !Thought, EPhase::StepAfterBody);
            }
            // Title, label and optional preview are individually capped at 512.
            return TranscriptBlockCharacters;
        }
        case EPhase::StepAfterBody:
            if (PendingResult != INDEX_NONE) BeginBody(PendingResult, true, true, EPhase::Step);
            else Phase = EPhase::Step;
            return 0;
        case EPhase::FinalBodies:
        {
            const auto& Bodies = Input().Fold.StandingBodies;
            if (!Bodies.IsValidIndex(PartIndex)) { Phase = EPhase::Footer; return 0; }
            BeginBody(Bodies[PartIndex++], false, false, EPhase::FinalBodies);
            return 0;
        }
        case EPhase::Body: return BodyOne();
        case EPhase::Footer:
            // The action row belongs to a standing answer only, never to a
            // tool-only turn.
            if (bAssistant && !bRunning && Input().Fold.AnswerText != INDEX_NONE)
            {
                auto Row = Presentation.Header({Input().Id, -2, -1}, ETranscriptRowKind::Footer);
                Row->Presentation->Started = Input().Timestamp; Emit(Row);
            }
            Phase = EPhase::EndMessage; return 0;
        case EPhase::EndMessage:
            Presentation.SeedAppendCache(Document, Input().Id, Presentation.Projected.FindChecked(Input().Id));
            Presentation.LastProjectedMessage = Input().Id;
            ++MessageIndex; Phase = EPhase::Message; return 0;
        case EPhase::Done: return 0;
        }
        return 0;
    }

    // Keeps the visible rows, blocks and disclosure headers of every message
    // whose revision did not change, so SListView retains their generated
    // widgets and text layouts across the publish. The fresh copies take their
    // place in this staging object and are released by retirement instead.
    void ReuseUnchanged(FTranscriptDocument& VisibleDocument, FTranscriptPresentation& VisiblePresentation)
    {
        TSet<FGuid> Reused;
        for (const auto& Input : Prepared.Messages)
        {
            auto* Staged = Document.Messages.Find(Input.Id); auto* StagedProjection = Presentation.Projected.Find(Input.Id);
            auto* Current = VisibleDocument.Messages.Find(Input.Id); auto* CurrentProjection = VisiblePresentation.Projected.Find(Input.Id);
            if (!Staged || !StagedProjection || !Current || !CurrentProjection || !Current->bInitialized
                || Current->Revision != Input.Revision || CurrentProjection->Revision != Input.Revision
                || Current->bStreaming != Staged->bStreaming) continue;
            Swap(*Staged, *Current); Swap(*StagedProjection, *CurrentProjection);
            Reused.Add(Input.Id);
        }
        if (Reused.IsEmpty()) return;
        for (auto It = VisiblePresentation.Headers.CreateIterator(); It; ++It)
        {
            if (!Reused.Contains(It.Key().MessageId)) continue;
            Swap(Presentation.Headers.FindOrAdd(It.Key()), It.Value());
        }
        TArray<FTranscriptBlockPtr> Merged; Merged.Reserve(Rows.Num());
        for (const auto& Input : Prepared.Messages)
        {
            auto& Projection = Presentation.Projected.FindChecked(Input.Id);
            Projection.FirstRow = Merged.Num(); Projection.Expansion = Presentation.ExpansionRevision;
            Merged.Append(Projection.Rows);
        }
        Rows = MoveTemp(Merged);
        Presentation.Stats.RowReferences += Rows.Num();
        if (!Prepared.Messages.IsEmpty())
        {
            const FGuid& Last = Prepared.Messages.Last().Id;
            Presentation.SeedAppendCache(Document, Last, Presentation.Projected.FindChecked(Last));
        }
    }

    bool RetireOne()
    {
        // References held by visible rows, parsed caches, flattened blocks and
        // part arrays are each released in bounded operations. FString buffers
        // release once at part destruction; no full string scan is performed.
        switch (RetirementPhase)
        {
        case 0:
            if (!Rows.IsEmpty()) { Rows.Pop(EAllowShrinking::No); return false; }
            ++RetirementPhase; return false;
        case 1:
            ++RetirementPhase; return false;
        case 2:
            if (!HeaderRetirement) HeaderRetirement = MakeUnique<decltype(Presentation.Headers.CreateIterator())>(Presentation.Headers.CreateIterator());
            if (*HeaderRetirement) { HeaderRetirement->RemoveCurrent(); ++(*HeaderRetirement); return false; }
            ++RetirementPhase; return false;
        case 3:
            if (!ProjectedRetirement) ProjectedRetirement = MakeUnique<decltype(Presentation.Projected.CreateIterator())>(Presentation.Projected.CreateIterator());
            if (*ProjectedRetirement)
            {
                auto& Cache = (*ProjectedRetirement)->Value;
                if (!Cache.Rows.IsEmpty()) Cache.Rows.Pop(EAllowShrinking::No);
                else { ProjectedRetirement->RemoveCurrent(); ++(*ProjectedRetirement); }
                return false;
            }
            ++RetirementPhase; return false;
        case 4:
            if (!ExpandedRetirement) ExpandedRetirement = MakeUnique<decltype(Presentation.Expanded.CreateIterator())>(Presentation.Expanded.CreateIterator());
            if (*ExpandedRetirement) { ExpandedRetirement->RemoveCurrent(); ++(*ExpandedRetirement); return false; }
            ++RetirementPhase; return false;
        case 5:
            if (!DocumentRetirement) DocumentRetirement = MakeUnique<decltype(Document.Messages.CreateIterator())>(Document.Messages.CreateIterator());
            if (*DocumentRetirement)
            {
                auto& Old = (*DocumentRetirement)->Value;
                if (!Old.Blocks.IsEmpty())
                {
                    if (!Old.Blocks.Last()->ParsedRows.IsEmpty()) Old.Blocks.Last()->ParsedRows.Pop(EAllowShrinking::No);
                    else Old.Blocks.Pop(EAllowShrinking::No);
                }
                else if (!Old.Parts.IsEmpty())
                {
                    if (!Old.Parts.Last().Blocks.IsEmpty()) Old.Parts.Last().Blocks.Pop(EAllowShrinking::No);
                    else Old.Parts.Pop(EAllowShrinking::No);
                }
                else { DocumentRetirement->RemoveCurrent(); ++(*DocumentRetirement); }
                return false;
            }
            ++RetirementPhase; return false;
        case 6:
            if (!Prepared.Messages.IsEmpty())
            {
                auto& Old = Prepared.Messages.Last();
                if (!Old.Parts.IsEmpty())
                {
                    auto& Part = Old.Parts.Last();
                    if (!Part.Segments.IsEmpty())
                    {
                        auto& Segment = Part.Segments.Last();
                        if (!Segment.Markdown.IsEmpty()) Segment.Markdown.Pop(EAllowShrinking::No);
                        else Part.Segments.Pop(EAllowShrinking::No);
                    }
                    else Old.Parts.Pop(EAllowShrinking::No);
                }
                else if (!Old.Fold.Steps.IsEmpty()) Old.Fold.Steps.Pop(EAllowShrinking::No);
                else Prepared.Messages.Pop(EAllowShrinking::No);
                return false;
            }
            ++RetirementPhase; return false;
        default: return true;
        }
    }
};

FTranscriptStaging::FTranscriptStaging(FPreparedTranscriptWindow&& Prepared, const FTranscriptPresentation& Visible)
    : Impl(MakeUnique<FImpl>(MoveTemp(Prepared), Visible)) { check(IsInGameThread()); }
FTranscriptStaging::~FTranscriptStaging() = default;
const FTranscriptDocument& FTranscriptStaging::GetDocument() const { return Impl->Document; }
const TArray<FTranscriptBlockPtr>& FTranscriptStaging::GetRows() const { return Impl->Rows; }

ETranscriptStageResult FTranscriptStaging::Drain(const FTranscriptWorkBudget& Budget, FTranscriptWorkDone* OutDone)
{
    check(IsInGameThread());
    FWorkSlice Slice(Budget);
    if (Impl->bRetiring || Impl->bPublished || Impl->Prepared.bCancelled
        || Impl->Visible->ExpansionRevision != Impl->VisibleExpansionRevision)
    {
        Slice.Finish(OutDone); return ETranscriptStageResult::Obsolete;
    }
    while (!Impl->bReady && Slice.CanContinue())
    {
        Slice.Done.Characters += Impl->One(); ++Slice.Done.Operations;
    }
    Slice.Finish(OutDone);
    return Impl->bReady ? ETranscriptStageResult::Ready : ETranscriptStageResult::Pending;
}

bool FTranscriptStaging::Publish(FTranscriptDocument& Document, FTranscriptPresentation& Presentation, TArray<FTranscriptBlockPtr>& Rows, bool bReuseUnchanged)
{
    check(IsInGameThread());
    if (!Impl->bReady || Impl->bPublished || Impl->bRetiring
        || Impl->Visible->ExpansionRevision != Impl->VisibleExpansionRevision) return false;
    Impl->Document.Counters->SegmentedCharacters = Impl->Prepared.SegmentedCharacters;
    Impl->Document.Counters->ParagraphSourceCharacters = Impl->Prepared.ParagraphSourceCharacters;
    Impl->Presentation.ParsedCharacters = Impl->Prepared.MarkdownCharacters;
    Impl->Presentation.ExpansionRevision = Presentation.ExpansionRevision;
    if (bReuseUnchanged) Impl->ReuseUnchanged(Document, Presentation);
    Swap(Document, Impl->Document); Swap(Presentation, Impl->Presentation); Swap(Rows, Impl->Rows);
    Impl->Visible = nullptr; Impl->bPublished = true;
    return true;
}

bool FTranscriptStaging::DrainRetirement(const FTranscriptWorkBudget& Budget, FTranscriptWorkDone* OutDone)
{
    check(IsInGameThread());
    Impl->bRetiring = true; Impl->Visible = nullptr;
    FWorkSlice Slice(Budget);
    bool Complete = false;
    while (!Complete && Slice.CanContinue()) { Complete = Impl->RetireOne(); ++Slice.Done.Operations; }
    Slice.Finish(OutDone); return Complete;
}

namespace StagingPrivate
{
TArray<TUniquePtr<FTranscriptStaging>> RetiredWindows;
FTSTicker::FDelegateHandle RetirementTicker;
bool TickTranscriptRetirement(float)
{
    // One deadline and operation allowance for the entire queue, rather than
    // granting every retired window another full frame budget.
    const FTranscriptWorkBudget FrameBudget;
    const double Deadline = FPlatformTime::Seconds() + FrameBudget.MaxSeconds;
    int32 Remaining = FrameBudget.MaxOperations;
    while (!RetiredWindows.IsEmpty() && Remaining > 0 && FPlatformTime::Seconds() < Deadline)
    {
        FTranscriptWorkBudget Budget; Budget.MaxOperations = Remaining; Budget.MaxSeconds = FMath::Max(0.0, Deadline - FPlatformTime::Seconds());
        FTranscriptWorkDone Done;
        const bool Complete = RetiredWindows.Last()->DrainRetirement(Budget, &Done);
        Remaining -= Done.Operations;
        if (Complete) RetiredWindows.Pop(EAllowShrinking::No);
        else break;
    }
    if (RetiredWindows.IsEmpty()) { RetirementTicker.Reset(); return false; }
    return true;
}
} // namespace StagingPrivate
void QueueTranscriptRetirement(TUniquePtr<FTranscriptStaging>&& Staging)
{
    check(IsInGameThread());
    if (!Staging) return;
    StagingPrivate::RetiredWindows.Add(MoveTemp(Staging));
    if (!StagingPrivate::RetirementTicker.IsValid())
        StagingPrivate::RetirementTicker = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateStatic(&StagingPrivate::TickTranscriptRetirement));
}
void RetireTranscriptView(FTranscriptDocument& Document, FTranscriptPresentation& Presentation, TArray<FTranscriptBlockPtr>& Rows)
{
    check(IsInGameThread());
    auto Retired = MakeUnique<FTranscriptStaging>(FPreparedTranscriptWindow(), Presentation);
    Retired->Impl->bReady = true;
    verify(Retired->Publish(Document, Presentation, Rows));
    Presentation.Reset(); // invalidate any other stage still observing this now-empty view
    QueueTranscriptRetirement(MoveTemp(Retired));
}

void ShutdownTranscriptRetirement()
{
    check(IsInGameThread());
    if (StagingPrivate::RetirementTicker.IsValid()) { FTSTicker::RemoveTicker(StagingPrivate::RetirementTicker); StagingPrivate::RetirementTicker.Reset(); }
    // Teardown is the explicit blocking boundary. No module callback or retained
    // FText data may outlive Slate/ICU shutdown or unloading this DLL's code.
    FTranscriptWorkBudget Unlimited; Unlimited.MaxOperations = MAX_int32; Unlimited.MaxCharacters = MAX_int32; Unlimited.MaxSeconds = 60;
    while (!StagingPrivate::RetiredWindows.IsEmpty())
        if (StagingPrivate::RetiredWindows.Last()->DrainRetirement(Unlimited)) StagingPrivate::RetiredWindows.Pop(EAllowShrinking::No);
}
}

#undef LOCTEXT_NAMESPACE
