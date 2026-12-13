// Copyright 2026 Betide Studio. All Rights Reserved.
#pragma once
#include "CoreMinimal.h"
#include "Input/Events.h"
#include "Misc/Attribute.h"
#include "NativeChat/NativeChatBackgroundJobs.h"
class SWidget;
namespace NeoStackNativeChat
{
constexpr int32 ContextQueryLimit = 128;
constexpr int32 ContextPathLimit = 768;
constexpr int32 ContextDraftLimit = 64 * 1024;
constexpr int32 ContextResultLimit = 6;
enum class ENativeContextKind : uint8 { Folder, Asset, File };
struct FNativeContextItem
{
	FString Path;
	ENativeContextKind Kind = ENativeContextKind::File;
};
struct FNativeContextCapture
{
	FString Session, Query;
	uint64 View = 0, Draft = 0;
	int32 Line = 0, Begin = 0, Caret = 0;
	bool Same(const FNativeContextCapture& Other) const;
};
struct FNativeContextCompletedMention
{
	FString Session, Text;
	uint64 View = 0;
	int32 Line = 0, Begin = 0;
};
// Caller supplies one bounded current line and exact composer revisions; no
// full draft is retained or hashed by the picker. Selected text/IME are refused
// before capture. A selected path is text, never an attachment or tool request.
bool FindNativeContextMention(const FString& Line, const FNativeContextCompletedMention& Completed,
	FNativeContextCapture& InOut);
bool IsNativeContextPath(const FString& Path);
FString NativeContextInsertion(const FNativeContextItem& Item);
struct FNativeContextResults
{
	TArray<FNativeContextItem> Items;
	FText Notice;
	bool bLimited = false;
	int32 EntryVisits = 0;
};
struct FNativeContextLimits
{
	int32 Entries = 16384, Items = 4096, Directories = 512, Characters = 1024 * 1024;
	double Seconds = 0.25;
};
// Filesystem-only cache. Its caller serializes Query calls on one outstanding
// owned worker. The immutable project root is captured on the game thread.
// No UObject, Asset Registry callback, file contents, provider or config access.
class FNativeContextPathSource
{
public:
	explicit FNativeContextPathSource(FString InProject, FNativeContextLimits InLimits = {});
	FNativeContextResults Query(const FString& Query, TFunctionRef<bool()> Cancelled);
	void Reset(); // Same serialized worker as Query; explicit refresh only.
	int32 CatalogBuilds() const { return Builds; }
private:
	FNativeContextResults Scan(const FString& Directory, bool Recursive, TFunctionRef<bool()> Cancelled) const;
	FString Project, BrowseDirectory;
	FNativeContextLimits Limits;
	FNativeContextResults Catalog, Browse;
	bool bCatalogReady = false, bBrowseReady = false;
	int32 Builds = 0;
};
using FNativeContextQuery = TFunction<FNativeContextResults(const FString&, bool, const FBackgroundJobCancellation&)>;
struct FNativeContextCallbacks
{
	TFunction<bool(FNativeContextCapture&)> Capture;
	TFunction<bool(const FNativeContextCapture&, const FNativeContextItem&)> Apply;
};
TSharedRef<SWidget> BuildNativeContextPicker(FString Project, FNativeContextCallbacks Callbacks,
	FNativeChatBackgroundJobs& Jobs, FNativeContextQuery Query = {}, TAttribute<float> MaxHeight = 180.0f);
void RefreshNativeContextPicker(const TSharedRef<SWidget>& Widget);
void DismissNativeContextPicker(const TSharedRef<SWidget>& Widget);
void ShutdownNativeContextPicker(const TSharedRef<SWidget>& Widget);
// True consumes this key before recall or send. bAccepted only means that an
// exact currently-owned selection was inserted (including folder navigation).
bool NativeContextPickerKey(const TSharedRef<SWidget>& Widget, const FKeyEvent& Event, bool& bAccepted);
#if WITH_DEV_AUTOMATION_TESTS
void ConfigureNativeContextPickerForTest(const TSharedRef<SWidget>& Preview, FNativeChatBackgroundJobs& Jobs, FNativeContextQuery Query);
int32 NativeContextPickerCountForTest(const TSharedRef<SWidget>& Widget);
#endif
}
