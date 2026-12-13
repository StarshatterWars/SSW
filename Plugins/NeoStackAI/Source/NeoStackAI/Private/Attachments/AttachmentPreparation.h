// Copyright 2026 Betide Studio. All Rights Reserved.
#pragma once
#include "CoreMinimal.h"
#include "ImageCore.h"
class IImageWrapperModule;

namespace NeoStackAttachments
{
constexpr int64 MaxImageBytes = 2560ll * 1024;
constexpr int64 MaxFileBytes = 10ll * 1024 * 1024;
constexpr int32 MaxImageDimension = 8192;
constexpr int64 MaxImagePixels = 32ll * 1024 * 1024;
constexpr int32 ReadChunkBytes = 64 * 1024;
struct FPreparationStats
{
	int64 AllocatedFileBytes = 0;
	int32 MaxReadBytes = 0;
	int32 RawDecodeCalls = 0;
};
bool ReadFile(const FString& Path, int64 MaxBytes, TFunctionRef<bool()> IsCancelled,
	TArray<uint8>& OutBytes, FString& Error, FPreparationStats* Stats = nullptr);
bool DecodeImage(const TArray<uint8>& Encoded, IImageWrapperModule& Module, FImage& OutImage,
	FString& MimeType, FString& Error, TFunctionRef<bool()> IsCancelled,
	int32 MaxDimension = MaxImageDimension, int64 MaxPixels = MaxImagePixels,
	FPreparationStats* Stats = nullptr);
}
