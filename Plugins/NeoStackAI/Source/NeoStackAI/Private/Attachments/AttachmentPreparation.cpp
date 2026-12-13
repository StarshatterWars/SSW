// Copyright 2026 Betide Studio. All Rights Reserved.
#include "Attachments/AttachmentPreparation.h"
#include "HAL/PlatformFileManager.h"
#include "IImageWrapper.h"
#include "IImageWrapperModule.h"

namespace NeoStackAttachments
{
bool ReadFile(const FString& Path, int64 MaxBytes, TFunctionRef<bool()> IsCancelled,
	TArray<uint8>& OutBytes, FString& Error, FPreparationStats* Stats)
{
	OutBytes.Reset(); Error.Reset();
	if (IsCancelled()) return false;
	TUniquePtr<IFileHandle> File(FPlatformFileManager::Get().GetPlatformFile().OpenRead(*Path));
	const int64 Size = File ? File->Size() : -1;
	if (Size <= 0 || Size > MaxBytes || Size > MAX_int32)
	{
		Error = TEXT("The attachment is missing, unreadable, empty, or exceeds its size limit.");
		return false;
	}
	if (IsCancelled()) return false;
	OutBytes.SetNumUninitialized(static_cast<int32>(Size));
	if (Stats) Stats->AllocatedFileBytes = Size;
	for (int32 Offset = 0; Offset < OutBytes.Num();)
	{
		if (IsCancelled()) { OutBytes.Reset(); return false; }
		const int32 Count = FMath::Min(ReadChunkBytes, OutBytes.Num() - Offset);
		if (Stats) Stats->MaxReadBytes = FMath::Max(Stats->MaxReadBytes, Count);
		if (!File->Read(OutBytes.GetData() + Offset, Count))
		{
			Error = TEXT("The attachment changed or could not be read. Try attaching it again.");
			OutBytes.Reset(); return false;
		}
		Offset += Count;
	}
	if (IsCancelled()) { OutBytes.Reset(); return false; }
	if (File->Size() != Size)
	{
		Error = TEXT("The attachment size changed during reading. Try attaching it again.");
		OutBytes.Reset(); return false;
	}
	return true;
}

bool DecodeImage(const TArray<uint8>& Encoded, IImageWrapperModule& Module, FImage& OutImage,
	FString& MimeType, FString& Error, TFunctionRef<bool()> IsCancelled,
	int32 MaxDimension, int64 MaxPixels, FPreparationStats* Stats)
{
	Error.Reset(); MimeType.Reset(); OutImage = FImage();
	if (IsCancelled()) return false;
	if (Encoded.IsEmpty() || Encoded.Num() > MaxImageBytes)
	{
		Error = TEXT("Images must contain PNG or JPEG data within the 2.5 MiB encoded limit."); return false;
	}
	const EImageFormat Format = Module.DetectImageFormat(Encoded.GetData(), Encoded.Num());
	if (Format != EImageFormat::PNG && Format != EImageFormat::JPEG)
	{
		Error = TEXT("This attachment supports PNG and JPEG images only."); return false;
	}
	auto Wrapper = Module.CreateImageWrapper(Format);
	if (!Wrapper || !Wrapper->SetCompressed(Encoded.GetData(), Encoded.Num()))
	{
		Error = TEXT("The image header is corrupt or unreadable."); return false;
	}
	const int64 Width = Wrapper->GetWidth(), Height = Wrapper->GetHeight();
	const int32 BitDepth = Wrapper->GetBitDepth();
	if (Width <= 0 || Height <= 0 || Width > MaxDimension || Height > MaxDimension
		|| Width > MaxPixels / Height || BitDepth <= 0 || BitDepth > 16)
	{
		Error = FString::Printf(TEXT("Image exceeds the attachment limits (%d pixels per side, %lld pixels total)."), MaxDimension, MaxPixels);
		return false;
	}
	// Header inspection happens before any full raw-image allocation. Preserve
	// existing 16-bit PNG support; worst-case raw RGBA is eight bytes per pixel.
	const int64 MaxRawBytes = Width * Height * 8;
	Wrapper.Reset();
	if (IsCancelled()) return false;
	if (Stats) ++Stats->RawDecodeCalls;
	// GetRawImage is not exported in UE5.8. Decode the same owned bytes through
	// the public module virtual after applying our header bounds.
	if (!Module.DecompressImage(Encoded.GetData(), Encoded.Num(), OutImage)
		|| OutImage.SizeX != Width || OutImage.SizeY != Height || OutImage.NumSlices != 1
		|| OutImage.RawData.Num() > MaxRawBytes)
	{
		Error = TEXT("The image could not be decoded."); OutImage = FImage(); return false;
	}
	if (IsCancelled()) { OutImage = FImage(); return false; }
	MimeType = Format == EImageFormat::PNG ? TEXT("image/png") : TEXT("image/jpeg");
	return true;
}
}
