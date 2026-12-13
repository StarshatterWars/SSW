// Copyright 2026 Betide Studio. All Rights Reserved.
#pragma once
#include "NativeChat/NativeChatToolDetail.h"

namespace NeoStackNativeChat
{
constexpr int32 NativeToolNavigationPartLimit = 512;
constexpr int32 NativeToolNavigationNodeLimit = 64;
constexpr int32 NativeToolNavigationPageSize = 6;

// Exact canonical indices/IDs, never a shortened presentation label. A navigation
// belongs to one captured document revision; its owner must re-admit every read.
struct FNativeRecordedTool
{
 FString Id, ParentId, Name, Status;
 FText Refusal;
 int32 CallPart = INDEX_NONE, ResultPart = INDEX_NONE;
 bool bSuccess = true;
};
struct FNativeToolNavigationData
{
 TArray<FNativeRecordedTool> Tools;
 int32 Root = INDEX_NONE;
 FText Notice;
};
FNativeToolNavigationData BuildNativeToolNavigation(const TArray<FTranscriptDocument::FPart>& Parts, int32 RootPart);
TArray<int32> NativeRecordedChildren(const FNativeToolNavigationData& Data, int32 Parent);

// No provider/file access or worker here. Read copies only the chosen record's
// existing bounded preview. Callables are owned copies and retirement/reentry is
// checked again before committing a move. At most 64 trail entries are possible.
class FNativeToolNavigationContext : public TSharedFromThis<FNativeToolNavigationContext>
{
public:
 explicit FNativeToolNavigationContext(FNativeToolNavigationData InData);
 TFunction<bool()> IsCurrent;
 TFunction<bool(const FNativeRecordedTool&, FNativeToolDetailSnapshot&)> Read;
 const FNativeToolNavigationData& GetData() const { return Data; }
 int32 CurrentIndex() const { return Current; }
 int32 PageIndex() const { return Page; }
 TArray<int32> Children() const { return NativeRecordedChildren(Data, Current); }
 bool Admitted();
 bool CanBack() const { return !bStopped && !Trail.IsEmpty(); }
 bool ReadCurrent(FNativeToolDetailSnapshot& Out);
 bool Visit(int32 ChildIndex, FNativeToolDetailSnapshot& Out);
 bool Back(FNativeToolDetailSnapshot& Out);
 bool ChangePage(int32 Direction);
 void Stop();
private:
 bool ReadIndex(int32 Index, FNativeToolDetailSnapshot& Out);
 FNativeToolNavigationData Data;
 TArray<int32> Trail;
 int32 Current = INDEX_NONE, Page = 0;
 uint64 Serial = 0;
 bool bStopped = false, bReading = false, bChecking = false;
};
}
