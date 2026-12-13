// Copyright 2026 Betide Studio. All Rights Reserved.
#pragma once
#include "CoreMinimal.h"
#include "NativeChat/NativeChatDocument.h"
#include "NativeChat/NativeChatMatchedWheel.h"
#include "NativeChat/NativeChatPresentation.h"

#if WITH_DEV_AUTOMATION_TESTS
class SWidget;
class FACPSessionManager;
namespace NeoStackNativeChat
{
// Must be installed before Construct. The diagnostic owns an explicitly isolated manager;
// a post-construction override cannot undo production subscriptions or history reads.
struct FNativeMatchedPreviewContext
{
	TSharedPtr<FACPSessionManager, ESPMode::ThreadSafe> Manager;
	FString SessionId;
	int32 ReadingTextSize = 10, CodeTextSize = 9;
	bool bFollowLatest = true;
};
struct FNativeMatchedPreviewCounters
{
	// Timed samples contain work counters only; Inspect fills retained totals.
	FTranscriptDocumentStats Document;
	FTranscriptPresentationStats Presentation;
	uint64 ParsedCharacters = 0, WakeRegistrations = 0, WakeExecutions = 0;
};
struct FNativeMatchedPreviewPart
{
	EACPContentBlockType Type = EACPContentBlockType::Text;
	FString Source, ToolId, ToolName, ToolKind, ToolStatus;
	FDateTime Timestamp;
	bool bSuccess = true;
};
struct FNativeMatchedPreviewMessage
{
	FGuid Id;
	EACPMessageRole Role = EACPMessageRole::Assistant;
	FDateTime Timestamp;
	bool bStreaming = false;
	TArray<FNativeMatchedPreviewPart> Parts;
};
struct FNativeMatchedPreviewInspection
{
	bool bSettled = false, bFailed = false, bComposerFocused = false;
	FString Draft;
	TArray<FNativeMatchedPreviewMessage> Messages;
	FVector2D TranscriptPosition = FVector2D::ZeroVector, TranscriptSize = FVector2D::ZeroVector;
	FVector2D ComposerPosition = FVector2D::ZeroVector, ComposerSize = FVector2D::ZeroVector;
	double ScrollOffset = 0, DistanceToTail = 0;
	FNativeMatchedPreviewCounters Counters;
};
TSharedRef<SWidget> CreateMatchedPreview(const FNativeMatchedPreviewContext& Context);
TSharedRef<SWidget> GetMatchedComposer(const TSharedRef<SWidget>& Widget);
bool IsMatchedPreviewSettled(const TSharedRef<SWidget>& Widget);
FNativeMatchedPreviewCounters ReadMatchedPreviewCounters(const TSharedRef<SWidget>& Widget);
// Bounded cached geometry only: no transcript/source copy, prepass or row creation.
FMatchedWheelObservation ReadMatchedScrollObservation(const TSharedRef<SWidget>& Widget, const FString& ExpectedDraft);
// Full text copies and geometry inspection belong outside the measurement interval.
FNativeMatchedPreviewInspection InspectMatchedPreview(const TSharedRef<SWidget>& Widget);
void SetMatchedPreviewStreaming(const TSharedRef<SWidget>& Widget, bool bStreaming);
void StopMatchedPreview(const TSharedRef<SWidget>& Widget);
}
#endif
