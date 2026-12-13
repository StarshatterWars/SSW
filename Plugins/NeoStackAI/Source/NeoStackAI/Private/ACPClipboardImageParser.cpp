// Copyright 2026 Betide Studio. All Rights Reserved.
#include "ACPClipboardImageReader.h"

namespace
{
uint32 Read32(TConstArrayView<uint8> Bytes, int32 Offset)
{
	return uint32(Bytes[Offset]) | uint32(Bytes[Offset + 1]) << 8 | uint32(Bytes[Offset + 2]) << 16 |
		   uint32(Bytes[Offset + 3]) << 24;
}
uint16 Read16(TConstArrayView<uint8> Bytes, int32 Offset)
{
	return uint16(Bytes[Offset]) | uint16(Bytes[Offset + 1]) << 8;
}
struct FDibLayout
{
	int32 Width = 0, Height = 0, Bits = 0, Offset = 0, Stride = 0;
	bool bTopDown = false;
	uint32 Red = 0, Green = 0, Blue = 0, Alpha = 0;
};
bool ValidMask(uint32 Mask)
{
	if (!Mask)
	{
		return false;
	}
	while (!(Mask & 1))
	{
		Mask >>= 1;
	}
	return (Mask & (Mask + 1)) == 0;
}
bool ParseDib(TConstArrayView<uint8> Bytes, FDibLayout& Layout, FString& Error)
{
	Error.Reset();
	auto Fail = [&Error](const TCHAR* Message)
	{
		Error = Message;
		return false;
	};
	if (Bytes.Num() < 40 || Bytes.Num() > FACPClipboardImageReader::MaxDibBytes)
	{
		return Fail(TEXT("Clipboard bitmap is truncated or exceeds the byte limit."));
	}
	const uint32 HeaderSize = Read32(Bytes, 0);
	if ((HeaderSize != 40 && HeaderSize != 52 && HeaderSize != 56 && HeaderSize != 108 && HeaderSize != 124) ||
		HeaderSize > uint32(Bytes.Num()))
	{
		return Fail(TEXT("Clipboard bitmap header is unsupported or truncated."));
	}
	const int32 Width = int32(Read32(Bytes, 4)), SignedHeight = int32(Read32(Bytes, 8));
	if (Width <= 0 || Width > FACPClipboardImageReader::MaxDimension || SignedHeight == 0 || SignedHeight == MIN_int32)
	{
		return Fail(TEXT("Clipboard bitmap dimensions are invalid."));
	}
	const int64 Height = SignedHeight < 0 ? -int64(SignedHeight) : int64(SignedHeight);
	if (Height > FACPClipboardImageReader::MaxDimension || int64(Width) * Height > FACPClipboardImageReader::MaxPixels)
	{
		return Fail(TEXT("Clipboard bitmap exceeds the pixel limit."));
	}
	const uint16 Bits = Read16(Bytes, 14);
	const uint32 Compression = Read32(Bytes, 16);
	if (Read16(Bytes, 12) != 1 || (Bits != 24 && Bits != 32) || Read32(Bytes, 32) != 0)
	{
		return Fail(TEXT("Clipboard bitmap planes, depth or palette are unsupported."));
	}
	if (Compression != 0 && Compression != 3 && Compression != 6)
	{
		return Fail(TEXT("Compressed clipboard bitmaps are unsupported."));
	}
	if (Compression != 0 && Bits != 32)
	{
		return Fail(TEXT("Clipboard bitfield masks require 32-bit pixels."));
	}
	int64 Offset = HeaderSize;
	if (Compression != 0)
	{
		const int32 MaskBytes = Compression == 6 ? 16 : 12;
		if (HeaderSize == 40)
		{
			Offset += MaskBytes;
		}
		else if (HeaderSize < uint32(40 + MaskBytes))
		{
			return Fail(TEXT("Clipboard bitmap masks are truncated."));
		}
		if (Bytes.Num() < 40 + MaskBytes)
		{
			return Fail(TEXT("Clipboard bitmap masks are truncated."));
		}
		Layout.Red = Read32(Bytes, 40);
		Layout.Green = Read32(Bytes, 44);
		Layout.Blue = Read32(Bytes, 48);
		if (Compression == 6 || HeaderSize >= 56)
		{
			Layout.Alpha = Read32(Bytes, 52);
		}
		if (!ValidMask(Layout.Red) || !ValidMask(Layout.Green) || !ValidMask(Layout.Blue) ||
			(Layout.Alpha && !ValidMask(Layout.Alpha)) || (Compression == 6 && !Layout.Alpha) ||
			(Layout.Red & Layout.Green) || (Layout.Red & Layout.Blue) || (Layout.Green & Layout.Blue) ||
			(Layout.Alpha & (Layout.Red | Layout.Green | Layout.Blue)))
		{
			return Fail(TEXT("Clipboard bitmap masks overlap or are invalid."));
		}
	}
	if (HeaderSize == 124 && (Read32(Bytes, 112) || Read32(Bytes, 116)))
	{
		return Fail(TEXT("Clipboard bitmap color profiles are unsupported."));
	}
	const int64 Stride = ((int64(Width) * Bits + 31) / 32) * 4;
	const int64 Payload = Stride * Height;
	const uint32 Declared = Read32(Bytes, 20);
	if (Offset > Bytes.Num() || Payload > int64(Bytes.Num()) - Offset ||
		(Declared && (Declared < Payload || int64(Declared) > int64(Bytes.Num()) - Offset)))
	{
		return Fail(TEXT("Clipboard bitmap pixel data is truncated or inconsistent."));
	}
	Layout.Width = Width;
	Layout.Height = int32(Height);
	Layout.Bits = Bits;
	Layout.Offset = int32(Offset);
	Layout.Stride = int32(Stride);
	Layout.bTopDown = SignedHeight < 0;
	return true;
}
uint8 Channel(uint32 Pixel, uint32 Mask)
{
	if (!Mask)
	{
		return 255;
	}
	while (!(Mask & 1))
	{
		Mask >>= 1;
		Pixel >>= 1;
	}
	return uint8((uint64(Pixel & Mask) * 255 + Mask / 2) / Mask);
}
} // namespace
bool FACPClipboardImageReader::ValidateDib(TConstArrayView<uint8> Bytes, FString& Error)
{
	FDibLayout Layout;
	return ParseDib(Bytes, Layout, Error);
}
FACPClipboardImageData FACPClipboardImageReader::ConvertCapturedImage(FACPClipboardImageCapture&& Capture,
																	  TFunction<bool()> IsCancelled)
{
	FACPClipboardImageData Result;
	Result.Error = MoveTemp(Capture.Error);
	if (IsCancelled && IsCancelled())
	{
		Result.Error = TEXT("Clipboard conversion cancelled.");
		return Result;
	}
	if (!Capture.IsValid())
	{
		return Result;
	}
	Result.Error.Reset();
	if (Capture.Format != EACPClipboardImageFormat::Dib)
	{
		if ((Capture.Format != EACPClipboardImageFormat::Png && Capture.Format != EACPClipboardImageFormat::Jpeg) ||
			Capture.Bytes.Num() > MaxEncodedBytes)
		{
			Result.Error = TEXT("Clipboard encoded image is unsupported or too large.");
			return Result;
		}
		// Shared ingestion validates encoded headers before decoding; acquisition
		// must never decode a pasteboard image merely to discover its dimensions.
		Result.EncodedData = MoveTemp(Capture.Bytes);
		Result.MimeType = Capture.Format == EACPClipboardImageFormat::Png ? TEXT("image/png") : TEXT("image/jpeg");
		Result.bIsValid = true;
		return Result;
	}
	FDibLayout Layout;
	if (!ParseDib(Capture.Bytes, Layout, Result.Error))
	{
		return Result;
	}
	Result.RawPixels.SetNumUninitialized(Layout.Width * Layout.Height);
	for (int32 Y = 0; Y < Layout.Height; ++Y)
	{
		if (IsCancelled && IsCancelled())
		{
			Result.RawPixels.Reset();
			Result.Error = TEXT("Clipboard conversion cancelled.");
			return Result;
		}
		const int32 SourceY = Layout.bTopDown ? Y : Layout.Height - 1 - Y;
		const int32 Row = Layout.Offset + SourceY * Layout.Stride;
		for (int32 X = 0; X < Layout.Width; ++X)
		{
			const int32 Offset = Row + X * (Layout.Bits / 8);
			FColor& Pixel = Result.RawPixels[Y * Layout.Width + X];
			if (Layout.Red)
			{
				const uint32 Packed = Read32(Capture.Bytes, Offset);
				Pixel = FColor(Channel(Packed, Layout.Red), Channel(Packed, Layout.Green), Channel(Packed, Layout.Blue),
							   Channel(Packed, Layout.Alpha));
			}
			else
			{
				Pixel = FColor(Capture.Bytes[Offset + 2], Capture.Bytes[Offset + 1], Capture.Bytes[Offset], 255);
			}
		}
	}
	Result.Width = Layout.Width;
	Result.Height = Layout.Height;
	Result.MimeType = TEXT("image/png");
	Result.bIsValid = true;
	return Result;
}
