// Copyright 2026 Betide Studio. All Rights Reserved.
#include "NativeChat/NativeChatSnapshot.h"
#include "ACPSessionManager.h"
#include "HAL/PlatformTime.h"

namespace NeoStackNativeChat
{
FPreparedLiveTranscript PrepareLiveTranscriptSnapshot(FACPSessionManager& Manager, const FString& SessionId,
 int32 First, int32 Count, const FBackgroundJobCancellation& Cancellation, bool bMeasureTimings)
{
 FPreparedLiveTranscript Result;
 Result.Stats.bTimingsMeasured = bMeasureTimings;
 const double AcquisitionStarted = bMeasureTimings ? FPlatformTime::Seconds() : 0;
 if (Cancellation.IsCancelled()) { Result.Window.bCancelled = true; return Result; }
 if (!Manager.BeginTranscriptSnapshot(SessionId, First, Count, Result.Plan)) { Result.bObsolete = true; return Result; }
 Result.Stats.DescriptorCount = Result.Plan.Messages.Num();
 TArray<FACPTranscriptDisplayMessage> Sources; Sources.Reserve(Result.Plan.Messages.Num());
 for (const auto& Header : Result.Plan.Messages)
 {
  FACPTranscriptDisplayMessage Message; Message.MessageId = Header.MessageId; Message.Revision = Header.Revision;
  Message.Role = Header.Role; Message.Timestamp = Header.Timestamp; Message.bIsStreaming = Header.bStreaming;
  Message.bStandaloneTextPrompt = Header.bStandaloneTextPrompt;
  Sources.Add(MoveTemp(Message));
 }
 FACPTranscriptSnapshotCursor Cursor;
 auto Slice = MakeUnique<FACPTranscriptSnapshotSlice>();
 for (;;)
 {
  if (Cancellation.IsCancelled()) { Result.Window.bCancelled = true; return Result; }
  FACPTranscriptSnapshotLockTiming Timing;
  const auto State = Manager.ReadTranscriptSnapshotSlice(Result.Plan, Cursor, *Slice, bMeasureTimings ? &Timing : nullptr);
  if (bMeasureTimings) Result.Stats.AccumulateTiming(Timing);
  if (State == EACPTranscriptSnapshotResult::Obsolete) { Result.bObsolete = true; return Result; }
  ++Result.Stats.Slices; Result.Stats.Characters += Slice->CharacterCount; Result.Stats.Records += Slice->RecordCount;
  Result.Stats.MaxCharacters = FMath::Max(Result.Stats.MaxCharacters, Slice->CharacterCount);
  Result.Stats.MaxRecords = FMath::Max(Result.Stats.MaxRecords, Slice->RecordCount);
  // All allocations and string growth happen after Read releases SessionLock.
  for (int32 Index = 0; Index < Slice->RecordCount; ++Index)
  {
   const auto& Record = Slice->Records[Index]; auto& Message = Sources[Record.Message];
   if (Record.Field == -1)
   {
    FACPTranscriptDisplayPart Part; Part.Type = Record.Type; Part.Timestamp = Record.Timestamp;
    Part.bSuccess = Record.bSuccess; Part.ImageCount = Record.ImageCount;
    Message.ContentBlocks.Add(MoveTemp(Part));
   }
   else
   {
    auto& Part = Message.ContentBlocks[Record.Part];
    FString* Fields[] = {&Part.Source, &Part.ToolId, &Part.ToolName, &Part.ToolKind, &Part.ToolStatus, &Part.ParentToolId};
    Fields[Record.Field]->AppendChars(Slice->Characters + Record.Offset, Record.Characters);
   }
  }
  if (State == EACPTranscriptSnapshotResult::Complete) break;
 }
 // Identity only: a message that changed while the slices were read stays
 // dirty on the panel and is repaired in place after publication.
 if (!Manager.ValidateTranscriptSnapshot(Result.Plan, false)) { Result.bObsolete = true; return Result; }
 const double PreparationStarted = bMeasureTimings ? FPlatformTime::Seconds() : 0;
 if (bMeasureTimings) Result.Stats.AcquisitionSeconds = PreparationStarted - AcquisitionStarted;
 Result.Window = PrepareTranscriptWindow(MoveTemp(Sources), Cancellation);
 if (bMeasureTimings) Result.Stats.PreparationSeconds = FPlatformTime::Seconds() - PreparationStarted;
 return Result;
}
}
