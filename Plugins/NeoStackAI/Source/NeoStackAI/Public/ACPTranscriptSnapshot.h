// Copyright 2026 Betide Studio. All Rights Reserved.
#pragma once
#include "ACPTypes.h"

// Display-only owned data. Provider prompt/context and encoded image payloads
// remain in canonical storage; they are not needed to prepare transcript rows.
struct FACPTranscriptDisplayPart
{
 EACPContentBlockType Type = EACPContentBlockType::Text;
 FString Source, ToolId, ToolName, ToolKind, ToolStatus, ParentToolId;
 FDateTime Timestamp;
 int32 ImageCount = 0;
 bool bSuccess = true;
};
struct FACPTranscriptDisplayMessage
{
 FGuid MessageId;
 uint64 Revision = 0;
 EACPMessageRole Role = EACPMessageRole::User;
 FDateTime Timestamp;
 bool bIsStreaming = false;
 // True only for explicitly recorded standalone text without hidden context.
 bool bStandaloneTextPrompt = false;
 TArray<FACPTranscriptDisplayPart> ContentBlocks;
};
struct FACPTranscriptSnapshotMessage
{
 FGuid MessageId;
 uint64 Revision = 0, NonAppendGeneration = 0;
 EACPMessageRole Role = EACPMessageRole::User;
 FDateTime Timestamp;
 int32 PartCount = 0, FinalTextCharacters = 0;
 bool bStreaming = false;
 bool bStandaloneTextPrompt = false;
};
struct FACPTranscriptSnapshotPlan
{
 FString SessionId;
 uint64 Lifetime = 0, Collection = 0;
 int32 First = 0, Total = 0;
 TArray<FACPTranscriptSnapshotMessage> Messages;
};
enum class EACPTranscriptSnapshotResult : uint8 { Pending, Complete, Obsolete };
struct FACPTranscriptSnapshotCursor
{
 int32 Message = 0, Part = 0, Field = -1, Offset = 0;
};
struct FACPTranscriptSnapshotRecord
{
 int32 Message = 0, Part = 0, Field = -1, Offset = 0, Characters = 0;
 // Field == -1 announces a part; other records address one string field.
 EACPContentBlockType Type = EACPContentBlockType::Text;
 FDateTime Timestamp;
 int32 ImageCount = 0;
 bool bSuccess = true;
};
struct FACPTranscriptSnapshotSlice
{
 static constexpr int32 MaxCharacters = 16 * 1024;
 static constexpr int32 MaxRecords = 32;
 int32 CharacterCount = 0, RecordCount = 0;
 TCHAR Characters[MaxCharacters];
 FACPTranscriptSnapshotRecord Records[MaxRecords];
};
struct FACPTranscriptSnapshotLockTiming
{
 double WaitSeconds = 0, HeldSeconds = 0;
};
struct FACPTranscriptSnapshotStats
{
 uint64 Slices = 0, Characters = 0, Records = 0;
 int32 MaxCharacters = 0, MaxRecords = 0, DescriptorCount = 0;
 bool bTimingsMeasured = false;
 uint64 MeasuredLockSlices = 0;
 double LockWaitSeconds = 0, MaxLockWaitSeconds = 0, LockHeldSeconds = 0, MaxLockHeldSeconds = 0;
 // Worker wall time: acquisition includes DTO assembly/validation; preparation
 // is separate. Queue wait, staging, rendering and lock unlock are not measured.
 double AcquisitionSeconds = 0, PreparationSeconds = 0;
 void AccumulateTiming(const FACPTranscriptSnapshotLockTiming& Timing)
 {
  ++MeasuredLockSlices;
  LockWaitSeconds += Timing.WaitSeconds; LockHeldSeconds += Timing.HeldSeconds;
  MaxLockWaitSeconds = FMath::Max(MaxLockWaitSeconds, Timing.WaitSeconds);
  MaxLockHeldSeconds = FMath::Max(MaxLockHeldSeconds, Timing.HeldSeconds);
 }
};

// An explicit image action supplies its visible message index and GUID; no
// whole-history lookup or whole-message copy is needed to locate the image.
struct FACPToolImageReadToken
{
 FString SessionId;
 FGuid MessageId;
 uint64 Lifetime = 0, Collection = 0, NonAppendGeneration = 0;
 int32 MessageIndex = INDEX_NONE, PartIndex = INDEX_NONE, ImageIndex = INDEX_NONE, EncodedCharacters = 0;
 FACPToolResultImage Header; // MIME/dimensions/sidecar only; Base64Data stays empty.
};
struct FACPToolImageReadChunk
{
 int32 Count = 0;
 TCHAR Characters[FACPTranscriptSnapshotSlice::MaxCharacters];
};
