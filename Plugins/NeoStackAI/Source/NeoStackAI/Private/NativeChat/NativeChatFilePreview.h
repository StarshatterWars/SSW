// Copyright 2026 Betide Studio. All Rights Reserved.
#pragma once
#include "CoreMinimal.h"
#include "NativeChat/NativeChatBackgroundJobs.h"
class SWindow;
class SWidget;

namespace NeoStackNativeChat
{
constexpr int64 NativeFilePreviewByteLimit = 128 * 1024;
// Pure bounded extraction: no filesystem access, relative paths or command inference.
FString ExtractNativeToolFilePath(const FString& ToolKind, const FString& ArgumentsJson);
struct FNativeFilePreviewResult
{
 FString Text;
 FText Error;
 TArray<FString> Chunks;
 bool bTruncated = false;
};
// Worker-only, UTF-8 text preview. Cancellation never publishes a late result.
FNativeFilePreviewResult ReadNativeFilePreview(const FString& Path, const FBackgroundJobCancellation& Cancellation);
void OpenNativeFilePreview(const FString& FilePath, const TSharedPtr<SWidget>& Parent = {});
// Explicit inspection only. The owner supplies a finite viewport and must stop
// the panel before detaching it; reads use the same path/size/worker gates.
TSharedRef<SWidget> BuildNativeInlineFilePreview(const FString& FilePath);
void StopNativeInlineFilePreview(const TSharedRef<SWidget>& Preview);
void ShutdownNativeFilePreviews();
#if WITH_DEV_AUTOMATION_TESTS
TArray<TSharedPtr<SWindow>> GetNativeFilePreviewWindowsForTest();
bool IsNativeFilePreviewClosedForTest(const TSharedRef<SWidget>& Preview);
#endif
}
