// Copyright 2026 Betide Studio. All Rights Reserved.
#pragma once
#include "CoreMinimal.h"
class SWidget;
class SWindow;
struct FNeoStackStoredSearchPage;
namespace NeoStackNativeChat
{
struct FNativeHistorySearchMatch
{
	FGuid MessageId;
	int32 MessageIndex = INDEX_NONE;
	FString Snippet, Highlight; FText SourceLabel;
	int32 PartIndex = INDEX_NONE, SourceOffset = INDEX_NONE, SnippetHitOffset = INDEX_NONE;
};
// A single bounded selected result survives a discarded list page. Re-querying
// invalidates its displayed context until the exact message/index is rematched.
// Reattachment is presentation only; the widget must not invoke navigation.
class FNativeHistorySearchSelection
{
public:
	void Reset();
	void BeginQuery(bool bEmpty);
	void BeginBatch();
	void Select(const FNativeHistorySearchMatch& Match);
	int32 Reconcile(const TArray<TSharedPtr<FNativeHistorySearchMatch>>& Matches, bool bComplete);
	const TOptional<FNativeHistorySearchMatch>& Get() const { return Selected; }
	bool IsVerified() const { return bVerified; }
	bool IsChecking() const { return bChecking; }
	bool IsInBatch() const { return bInBatch; }
private:
	TOptional<FNativeHistorySearchMatch> Selected;
	bool bVerified = false, bChecking = false, bInBatch = false;
};
struct FNativeHistorySearchBatch
{
	TArray<FNativeHistorySearchMatch> Matches;
	int32 NextAfterIndex = INDEX_NONE, RowsScanned = 0, SkippedLargeRows = 0;
	bool bSuccess = false, bHasMore = false, bLegacy = false;
};
FNativeHistorySearchBatch MatchNativeHistoryPage(FNeoStackStoredSearchPage&& Page, const FString& Query, TFunctionRef<bool()> Cancelled);
// Invoked only by the owned worker. A captured source must own its store/data
// until every admitted page completes; matching and cancellation stay shared.
using FNativeHistorySearchPageSource = TFunction<bool(const FString&, int32, FNeoStackStoredSearchPage&)>;
DECLARE_DELEGATE_OneParam(FNativeHistorySearchNavigate, const FNativeHistorySearchMatch&);
void OpenNativeHistorySearch(const FString& SessionId, const TSharedRef<SWidget>& Parent, FNativeHistorySearchNavigate Navigate, FSimpleDelegate InvalidateReveal = {});
void ShutdownNativeHistorySearch();
void ShutdownNativeHistorySearchForOwner(const SWidget* Owner);
#if WITH_DEV_AUTOMATION_TESTS
TSharedPtr<SWindow> OpenNativeHistorySearchForTest(const FString& SessionId, const TSharedRef<SWidget>& Parent,
	FNativeHistorySearchNavigate Navigate, FNativeHistorySearchPageSource Source, FSimpleDelegate InvalidateReveal = {});
TArray<TSharedPtr<SWindow>> GetNativeHistorySearchWindowsForTest();
#endif
}
