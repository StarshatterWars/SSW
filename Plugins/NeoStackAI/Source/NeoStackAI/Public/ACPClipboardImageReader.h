// Copyright 2026 Betide Studio. All Rights Reserved.
#pragma once
#include "CoreMinimal.h"

struct FACPClipboardImageData
{
	TArray<uint8> EncodedData;
	TArray<FColor> RawPixels;
	FString MimeType;
	int32 Width = 0, Height = 0;
	bool bIsValid = false;
	FString Error;
};

enum class EACPClipboardImageFormat : uint8
{
	None,
	Dib,
	Png,
	Jpeg
};

/** Owned clipboard snapshot. No OS pointer or clipboard lock escapes capture. */
struct FACPClipboardImageCapture
{
	TArray<uint8> Bytes;
	EACPClipboardImageFormat Format = EACPClipboardImageFormat::None;
	FString Error;
	bool bImagePresent = false;
	bool IsValid() const
	{
		return Format != EACPClipboardImageFormat::None && !Bytes.IsEmpty();
	}
};

class NEOSTACKAI_API FACPClipboardImageReader
{
public:
	// Explicit clipboard ingress limits, not provider/image-format limits.
	static constexpr int32 MaxDimension = 4096;
	static constexpr int64 MaxPixels = 4ll * 1024 * 1024;
	static constexpr int64 MaxDibBytes = MaxPixels * 4 + 124;
	static constexpr int32 MaxEncodedBytes = 2560 * 1024;
	static bool HasImageOnClipboard();
	/** Bounded acquisition only. May be called only in the platform clipboard context. */
	static FACPClipboardImageCapture CaptureImageFromClipboard();
	/** Worker-safe pure conversion; no platform clipboard access or module loading. */
	static FACPClipboardImageData ConvertCapturedImage(FACPClipboardImageCapture&& Capture,
													   TFunction<bool()> IsCancelled = {});
	/** Compatibility entry point; new UI routes should capture then queue conversion. */
	static FACPClipboardImageData ReadImageFromClipboard();
	/** Pure DIB validation seam; validates all byte spans before pixel access. */
	static bool ValidateDib(TConstArrayView<uint8> Bytes, FString& Error);
};
