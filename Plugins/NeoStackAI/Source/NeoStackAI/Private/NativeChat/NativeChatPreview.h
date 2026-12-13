// Copyright 2026 Betide Studio. All Rights Reserved.
#pragma once

#include "CoreMinimal.h"
#include "ACPTypes.h"

struct FToolMenuSection;
class SWidget;
class SDockTab;
class FSpawnTabArgs;
class FACPSessionManager;
struct FNeoStackStoredMessagePage;

namespace NeoStackNativeChat
{
const FName& GetTabName();
bool IsForeground();
// Explicit settings/onboarding action; opens the native workspace and starts exact managed setup.
bool OpenNativeAccountSetup(const FString& RegistryId, FText& Error, TSharedPtr<SWidget> Source = nullptr);
TSharedRef<SDockTab> SpawnTab(const FSpawnTabArgs& Args);
void Register();
void Unregister();
void AddMenuEntry(FToolMenuSection& Section);
// Explicit UI action: stage a resume command in a new native PTY, without Enter.
bool OpenNativeTerminalCommand(const FString& Command, const FString& WorkingDirectory);

// Deliberately bounded plain-text presentation.
// Do not parse Markdown or copy image payloads on the streaming event path.
constexpr int32 MaxPreviewCharacters = 16000;
FString FormatChatMessage(const FACPChatMessage& Message);

#if WITH_DEV_AUTOMATION_TESTS
struct FNativeHistorySearchMatch;
TSharedRef<SWidget> TranscriptSearchForTest(const TSharedRef<SWidget>& Widget);
void InvalidateTranscriptSearchForTest(const TSharedRef<SWidget>& Widget);
void QueueSavedTranscriptSearchForTest(const TSharedRef<SWidget>& Widget, const FNativeHistorySearchMatch& Match, FNeoStackStoredMessagePage&& Page);
// Isolated raw page fixture; adoption, preparation and publication use real workers.
TSharedRef<SWidget> CreateStoredHistoryForTest(const FString& SessionId);
void SwitchStoredHistoryForTest(const TSharedRef<SWidget>& Widget, const FString& SessionId);
void QueueStoredHistoryForTest(const TSharedRef<SWidget>& Widget, FNeoStackStoredMessagePage&& Page, bool bPrepend=false);
bool IsStoredHistorySettledForTest(const TSharedRef<SWidget>& Widget);
bool HasStoredHistoryFailureForTest(const TSharedRef<SWidget>& Widget);
bool HasNewerStoredHistoryForTest(const TSharedRef<SWidget>& Widget);
int32 RejectedOwnedHistoryPagesForTest(const TSharedRef<SWidget>& Widget);
TSharedRef<SWidget> CreateLiveSnapshotForTest(TSharedRef<FACPSessionManager,ESPMode::ThreadSafe> Manager, const FString& SessionId);
void FlushLiveSnapshotForTest(const TSharedRef<SWidget>& Widget);
bool IsLiveSnapshotReadyForTest(const TSharedRef<SWidget>& Widget);
FString LiveSnapshotTextForTest(const TSharedRef<SWidget>& Widget, const FGuid& MessageId);
struct FTranscriptPreparationRegressionResult
{
	bool bOldSessionIgnored=false,bOldPageIgnored=false,bSnapshotInstalled=false;
	bool bNewerDirtyRevisionPreserved=false,bObsoleteReadyStageRescheduled=false,bDeferredProjectionCleared=false;
	bool bShutdownCancelsPreparation=false;
};
FTranscriptPreparationRegressionResult ExerciseTranscriptPreparationForTest();
struct FHistoryCompletionRegressionResult
{
	bool bOldSessionIgnored = false;
	bool bOldPageGenerationIgnored = false;
	bool bOldQueryGenerationIgnored = false;
	bool bCurrentPageRejectionVisible = false;
	bool bCurrentQueryRejectionVisible = false;
	bool bSuccessfulPageClearsFailure = false;
	bool bSuccessfulQueryClearsFailure = false;
	bool bRecoveredMessageInstalled = false;
	bool bFuturesConsumed = false;
};
// Isolated widget, injected owned completions, real TickHistory; no store reads.
FHistoryCompletionRegressionResult ExerciseHistoryCompletionsForTest();
TSharedRef<SWidget> CreateDemoForTest();
TSharedRef<SWidget> CreateShowcaseForTest();
TSharedRef<SWidget> CreateSelectionFollowForTest();
TSharedRef<SWidget> CreateIncrementalSelectionForTest();
struct FTranscriptPresentationStats;
FTranscriptPresentationStats PresentationStatsForTest(const TSharedRef<SWidget>& Widget);
bool AppendProjectedMessageForTest(const TSharedRef<SWidget>& Widget, const TSharedRef<SWidget>& Text, const FString& Suffix);
int32 VisibleRowsForTest(const TSharedRef<SWidget>& Widget);
int32 MessageCountForTest(const TSharedRef<SWidget>& Widget);
void ScrollToStartForTest(const TSharedRef<SWidget>& Widget);
double ScrollOffsetForTest(const TSharedRef<SWidget>& Widget);
double DistanceToTailForTest(const TSharedRef<SWidget>& Widget);
bool IsFollowingLatestForTest(const TSharedRef<SWidget>& Widget);
double TailBottomOverflowForTest(const TSharedRef<SWidget>& Widget);
// Read only: existing visible editable layouts after real Slate paint. No layout
// forcing, source copies, scrolling, or replacement text renderer.
struct FNativeParagraphGeometryForTest
{
    FGuid MessageId;
    int32 PartIndex = 0, SourceOffset = 0, LineCount = 0;
    bool bBefore = false, bAfter = false;
    double FirstLineY = 0, LastLineY = 0, LastLineAdvance = 0;
    TWeakPtr<SWidget> Text;
};
TArray<FNativeParagraphGeometryForTest> ReadParagraphGeometryForTest(const TSharedRef<SWidget>& Widget);
void AppendVisibleMessageForTest(const TSharedRef<SWidget>& Widget,const TSharedRef<SWidget>& Text);
void RefreshVisibleTextForTest(const TSharedRef<SWidget>& Widget);
struct FNativeWheelDisplayedStateForTest
{
	bool bHasCurrentTailBound = false;
	int32 RowCount = 0;
	uint64 PresentationRevision = 0, DisplayedRevision = 0;
};
FNativeWheelDisplayedStateForTest ReadWheelDisplayedStateForTest(const TSharedRef<SWidget>& Widget);
void RequestWheelLayoutForTest(const TSharedRef<SWidget>& Widget);
void SetTextSizesForTest(const TSharedRef<SWidget>& Widget, int32 ReadingSize, int32 CodeSize);
void SetUsageFixtureForTest(const TSharedRef<SWidget>& Widget, const FString& Id);
// Calls the real native IME context without injecting text or a wake.
bool SetComposerCompositionForTest(const TSharedRef<SWidget>& Widget, bool bBegin);
void ResetTranscriptForTest(const TSharedRef<SWidget>& Widget);
bool IsTranscriptStagedForTest(const TSharedRef<SWidget>& Widget);
int32 RetainedMessagesForTest(const TSharedRef<SWidget>& Widget);
int32 WindowStartForTest(const TSharedRef<SWidget>& Widget);
void PageOlderForTest(const TSharedRef<SWidget>& Widget);
void JumpLatestForTest(const TSharedRef<SWidget>& Widget);
void AppendDemoMessageForTest(const TSharedRef<SWidget>& Widget);
bool HasUiWakeForTest(const TSharedRef<SWidget>& Widget);
uint64 UiWakeRegistrationsForTest(const TSharedRef<SWidget>& Widget);
uint64 UiWakeExecutionsForTest(const TSharedRef<SWidget>& Widget);
void NotifyDemoTextForTest(const TSharedRef<SWidget>& Widget);
void SetTranscriptMessageForTest(const TSharedRef<SWidget>& Widget, const FACPChatMessage& Message);
void SetChatStatusForTest(const TSharedRef<SWidget>& Widget, const FText& Text);
bool HasDeferredPresentationForTest(const TSharedRef<SWidget>& Widget);
void ShutdownForTest(const TSharedRef<SWidget>& Widget);
bool IsNarrowForTest(const TSharedRef<SWidget>& Widget);
bool IsHistoryVisibleForTest(const TSharedRef<SWidget>& Widget);
#endif
}
