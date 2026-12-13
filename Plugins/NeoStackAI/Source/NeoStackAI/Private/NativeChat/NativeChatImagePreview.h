// Copyright 2026 Betide Studio. All Rights Reserved.
#pragma once
#include "CoreMinimal.h"
#include "ACPTypes.h"
#include "NativeChat/NativeChatBackgroundJobs.h"
class IImageWrapperModule;
class SWidget;
class SWindow;
namespace NeoStackNativeChat
{
constexpr int32 NativeImageCompressedLimit = 4 * 1024 * 1024;
constexpr int32 NativeImageEncodedLimit = ((NativeImageCompressedLimit + 2) / 3) * 4;
constexpr int64 NativeImagePixelLimit = 4 * 1024 * 1024;
struct FStoredToolImageReference;
struct FNativeDecodedImage
{
 TArray<uint8> Pixels;
 int32 Width = 0, Height = 0;
 FText Error;
};
// Worker-only. Header dimensions are checked before decoding/allocating pixels.
FNativeDecodedImage DecodeNativeImagePreview(FACPToolResultImage&& Image, IImageWrapperModule& Module, const FBackgroundJobCancellation& Cancellation);
void OpenNativeImagePreview(const FString& SessionId, int32 MessageIndex, const FGuid& MessageId, int32 PartIndex, int32 ImageIndex, const TSharedPtr<SWidget>& Parent = {});
// Worker-only bounded sidecar reader/decoder. Directory is supplied by the owned
// history store; the reference may contain only a single GUID PNG/JPEG filename.
FNativeDecodedImage LoadNativeSavedImagePreview(const FString& Directory, const FStoredToolImageReference& Reference,
 IImageWrapperModule& Module, const FBackgroundJobCancellation& Cancellation);
void OpenNativeSavedImagePreview(const FString& SessionId, const FStoredToolImageReference& Reference,
 int32 ImageIndex, const TSharedPtr<SWidget>& Parent = {});
void ShutdownNativeImagePreviews();
#if WITH_DEV_AUTOMATION_TESTS
void OpenNativeImagePreviewForTest(FACPToolResultImage&& Image, const TSharedPtr<SWidget>& Parent);
TArray<TSharedPtr<SWindow>> GetNativeImagePreviewWindowsForTest();
#endif
}
