// Copyright 2026 Betide Studio. All Rights Reserved.
#include "ACPClipboardImageReader.h"
#include "Misc/ScopeExit.h"
#if PLATFORM_WINDOWS
#include "Windows/AllowWindowsPlatformTypes.h"
#include <Windows.h>
#include "Windows/HideWindowsPlatformTypes.h"

bool FACPClipboardImageReader::HasImageOnClipboard()
{
	return ::IsClipboardFormatAvailable(CF_DIBV5) || ::IsClipboardFormatAvailable(CF_DIB) ||
		   ::IsClipboardFormatAvailable(CF_BITMAP);
}
FACPClipboardImageCapture FACPClipboardImageReader::CaptureImageFromClipboard()
{
	FACPClipboardImageCapture Result;
	const UINT Format = ::IsClipboardFormatAvailable(CF_DIBV5) ? CF_DIBV5 : CF_DIB;
	if (!::IsClipboardFormatAvailable(Format))
	{
		Result.bImagePresent = ::IsClipboardFormatAvailable(CF_BITMAP) != 0;
		if (Result.bImagePresent)
		{
			Result.Error = TEXT("The clipboard image has no supported DIB representation.");
		}
		return Result;
	}
	Result.bImagePresent = true;
	if (!::OpenClipboard(nullptr))
	{
		Result.Error = TEXT("The clipboard is busy. Try pasting again.");
		return Result;
	}
	ON_SCOPE_EXIT
	{
		::CloseClipboard();
	};
	HGLOBAL Handle = ::GetClipboardData(Format);
	if (!Handle)
	{
		Result.Error = TEXT("The clipboard image could not be read.");
		return Result;
	}
	const SIZE_T Size = ::GlobalSize(Handle);
	if (Size < 40 || Size > SIZE_T(MaxDibBytes))
	{
		Result.Error = TEXT("Clipboard bitmap is truncated or exceeds the 16 MiB pixel-data limit.");
		return Result;
	}
	const uint8* Bytes = static_cast<const uint8*>(::GlobalLock(Handle));
	if (!Bytes)
	{
		Result.Error = TEXT("The clipboard image could not be locked for reading.");
		return Result;
	}
	ON_SCOPE_EXIT
	{
		::GlobalUnlock(Handle);
	};
	if (!ValidateDib(MakeArrayView(Bytes, int32(Size)), Result.Error))
	{
		return Result;
	}
	Result.Bytes.Append(Bytes, int32(Size));
	Result.Format = EACPClipboardImageFormat::Dib;
	return Result;
}
#elif !PLATFORM_MAC
bool FACPClipboardImageReader::HasImageOnClipboard()
{
	return false;
}
FACPClipboardImageCapture FACPClipboardImageReader::CaptureImageFromClipboard()
{
	return {};
}
#endif

FACPClipboardImageData FACPClipboardImageReader::ReadImageFromClipboard()
{
	return ConvertCapturedImage(CaptureImageFromClipboard());
}
