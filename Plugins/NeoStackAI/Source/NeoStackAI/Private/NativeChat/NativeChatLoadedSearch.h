// Copyright 2026 Betide Studio. All Rights Reserved.
#pragma once
#include "NativeChat/NativeChatDocument.h"
#include "NativeChat/NativeChatBackgroundJobs.h"
#include "NativeChat/NativeChatSearchContext.h"

class SWidget;
namespace NeoStackNativeChat
{
constexpr int32 SearchCharacterLimit = 2 * 1024 * 1024;
constexpr int32 SearchResultLimit = 500;
constexpr int32 SearchQueryLimit = 128;
struct FLoadedSearchChunk
{
	FGuid MessageId;
	uint64 Revision = 0;
	int32 PartIndex = 0, Offset = 0;
	FString Text;
};
struct FLoadedSearchMatch
{
	FGuid MessageId;
	uint64 Revision = 0;
	int32 PartIndex = 0, Offset = 0;
	FNativeSearchContext Context;
};
// A fresh result at the same source location may have a new revision after an
// append. Only newly matched data is adopted; old revisions are never revealed.
int32 FindRetainedLoadedSearchMatch(const TArray<FLoadedSearchMatch>& Matches, const FLoadedSearchMatch& Anchor);
struct FLoadedSearchResult
{
	TArray<FLoadedSearchMatch> Matches;
	bool bLimited = false;
};
// GT acquisition is incremental. Document blocks/parts are mutable and use
// non-thread-safe ownership, so never pass their borrowed references to workers.
class FLoadedSearchCapture
{
public:
	void Begin(const TArray<FGuid>& Messages);
	bool Advance(const FTranscriptDocument& Document);
	TArray<FLoadedSearchChunk> TakeChunks() { return MoveTemp(Chunks); }
	bool HasChanged() const { return bChanged; }
	bool IsLimited() const { return bLimited; }
	int32 CopiedCharacters() const { return Characters; }
private:
	TArray<FGuid> Ids;
	TArray<uint64> Revisions;
	TArray<FLoadedSearchChunk> Chunks;
	int32 Message = 0, Part = 0, Offset = 0, Characters = 0, Visits = 0, Validation = 0;
	bool bChanged = false, bLimited = false, bValidating = false;
};
FLoadedSearchResult SearchLoadedChunks(const TArray<FLoadedSearchChunk>& Chunks, const FString& Query,
	TFunctionRef<bool()> IsCancelled);
struct FLoadedSearchPayload
{
	TArray<FLoadedSearchChunk> Chunks;
};
// GT owner of at most two searches, including capture, matching and retirement.
// Tick never destroys source text; rejected disposal retains its envelope.
class FLoadedSearchRetirement
{
public:
	explicit FLoadedSearchRetirement(FNativeChatBackgroundJobs& InJobs) : Jobs(InJobs) {}
	~FLoadedSearchRetirement();
	bool Acquire();
	void Retire(TSharedPtr<FLoadedSearchPayload, ESPMode::ThreadSafe> Payload,
		TFuture<TOptional<FLoadedSearchResult>>&& Original);
	void Tick();
	// Must follow Jobs.Shutdown: final teardown may release cancelled leftovers.
	void Shutdown();
	int32 Pending() const { return Retired.Num(); }
	int32 Slots() const { return Occupied; }
private:
	struct FEntry
	{
		TSharedPtr<FLoadedSearchPayload, ESPMode::ThreadSafe> Payload;
		TFuture<TOptional<FLoadedSearchResult>> Original;
		TFuture<TOptional<bool>> Disposal;
	};
	FNativeChatBackgroundJobs& Jobs;
	FBackgroundJobScope DisposalScope;
	TArray<TUniquePtr<FEntry>> Retired;
	int32 Occupied = 0;
	bool bStopped = false;
};
enum class ELoadedSearchReveal : uint8 { Missing, Visible, Folded };
struct FLoadedSearchCallbacks
{
	TFunction<FString()> Owner;
	// Stable chat identity, distinct from the capture/page-generation token.
	// If omitted, Owner is used and retention cannot cross an owner-token change.
	TFunction<FString()> SelectionOwner;
	TFunction<void(FLoadedSearchCapture&)> Begin;
	TFunction<bool(FLoadedSearchCapture&)> Advance;
	// Called only on explicit navigation. Folded targets reveal their existing
	// disclosure header without rebuilding content or changing expansion state.
	TFunction<ELoadedSearchReveal(const FLoadedSearchMatch&)> Reveal;
	// New query, cancellation and close retire a previously revealed decoration.
	FSimpleDelegate InvalidateReveal;
};
TSharedRef<SWidget> BuildNativeLoadedSearch(FLoadedSearchCallbacks Callbacks);
void ShutdownNativeLoadedSearchWidget(const TSharedRef<SWidget>& Widget);
void ShutdownNativeLoadedSearchRetirement();
void OpenNativeLoadedSearch(const TSharedRef<SWidget>& Widget);
void CloseNativeLoadedSearch(const TSharedRef<SWidget>& Widget, bool bRestoreFocus = true);
#if WITH_DEV_AUTOMATION_TESTS
bool NativeLoadedSearchHasWorkForTest(const TSharedRef<SWidget>& Widget);
int32 NativeLoadedSearchCaptureStartsForTest(const TSharedRef<SWidget>& Widget);
void NativeLoadedSearchLateNavigateForTest(const TSharedRef<SWidget>& Widget);
int32 NativeLoadedSearchSelectionForTest(const TSharedRef<SWidget>& Widget);
int32 NativeLoadedSearchCountForTest(const TSharedRef<SWidget>& Widget);
#endif
bool IsNativeLoadedSearchOpen(const TSharedRef<SWidget>& Widget);
}
