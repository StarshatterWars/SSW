// Copyright 2026 Betide Studio. All Rights Reserved.
#pragma once
#include "NativeChat/NativeChatDocument.h"
#include "NativeChat/NativeChatBackgroundJobs.h"

class SWidget;
class SWindow;

namespace NeoStackNativeChat
{
class FNativeToolNavigationContext;
// References reuse canonical blocks; they never duplicate the transcript text.
// A message retains at most 64 records / 256 references, a record at most 16
// blocks. Opening makes an independent bounded snapshot on the game thread.
constexpr int32 NativeToolRecordBlockLimit = 16;
struct FNativeToolRecordBudget { int32 Records = 64, Blocks = 256; };
struct FNativeToolDetailRecord
{
	FString Name, Kind, Id, ParentId, Status;
	TArray<FTranscriptBlockPtr> Blocks;
	int32 PrefixCharacters = 0, SourceCharacters = 0;
	bool bMetadataTruncated = false, bSuccess = true;
};
TSharedPtr<const FNativeToolDetailRecord> MakeNativeToolRecord(const FTranscriptDocument::FPart& Part, FNativeToolRecordBudget& Budget);

struct FNativeToolDetailSnapshot
{
	FString Name, Kind, Id, ParentId, Input, Output;
	int32 ChildCount = 0;
	bool bInputPresent = false, bOutputPresent = false;
	bool bInputTruncated = false, bOutputTruncated = false, bMetadataTruncated = false;
	bool bFailed = false;
};
FNativeToolDetailSnapshot SnapshotNativeToolDetail(const TSharedPtr<const FNativeToolDetailRecord>& Input,
	const TSharedPtr<const FNativeToolDetailRecord>& Output, int32 ChildCount = 0);

enum class ENativeToolDetailTone : uint8 { Text, Heading, Added, Removed, Notice };
struct FNativeToolDetailLine { FString Text; TOptional<FText> DisplayText; ENativeToolDetailTone Tone = ENativeToolDetailTone::Text; };
struct FNativeToolDetailPrepared
{
	FText Summary, Notice;
	FString Input, Output;
	TArray<TSharedPtr<FNativeToolDetailLine>> Overview, InputLines, OutputLines;
	bool bHasStructuredEdit = false, bFailed = false;
};
// Pure bounded worker preparation. No filesystem, provider or editor requests.
FNativeToolDetailPrepared PrepareNativeToolDetail(FNativeToolDetailSnapshot Snapshot, const FBackgroundJobCancellation& Cancel);
void OpenNativeToolDetail(const TSharedPtr<const FNativeToolDetailRecord>& Input,
	const TSharedPtr<const FNativeToolDetailRecord>& Output, int32 ChildCount, const TSharedPtr<SWidget>& Parent = {},
	TSharedPtr<FNativeToolNavigationContext> Navigation = {});
void ShutdownNativeToolDetails();
#if WITH_DEV_AUTOMATION_TESTS
TArray<TSharedPtr<SWindow>> GetNativeToolDetailWindowsForTest();
#endif
}
