// Copyright 2026 Betide Studio. All Rights Reserved.
#pragma once
#include "NativeChat/NativeChatPreparation.h"

class FACPSessionManager;
namespace NeoStackNativeChat
{
struct FPreparedLiveTranscript
{
 FACPTranscriptSnapshotPlan Plan;
 FACPTranscriptSnapshotStats Stats;
 FPreparedTranscriptWindow Window;
 bool bObsolete = false;
};
// Worker-only; manager must outlive the owned worker service. No Slate objects,
// UObjects, borrowed session pointers or queued game-thread callbacks.
FPreparedLiveTranscript PrepareLiveTranscriptSnapshot(FACPSessionManager& Manager, const FString& SessionId,
 int32 First, int32 Count, const FBackgroundJobCancellation& Cancellation, bool bMeasureTimings = false);
}
