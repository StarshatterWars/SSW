// Copyright 2026 Betide Studio. All Rights Reserved.
#include "ACPClipboardImageReader.h"
#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
namespace
{
void Put32(TArray<uint8>& Bytes, int32 Offset, uint32 Value)
{
	for (int32 Index = 0; Index < 4; ++Index)
	{
		Bytes[Offset + Index] = uint8(Value >> (Index * 8));
	}
}
TArray<uint8> Dib(int32 Width = 1, int32 Height = 1, int32 Bits = 24, int32 Header = 40)
{
	TArray<uint8> Bytes;
	Bytes.SetNumZeroed(Header + ((Width * Bits + 31) / 32) * 4 * FMath::Abs(Height));
	Put32(Bytes, 0, Header);
	Put32(Bytes, 4, Width);
	Put32(Bytes, 8, uint32(Height));
	Bytes[12] = 1;
	Bytes[14] = uint8(Bits);
	return Bytes;
}
FACPClipboardImageData Convert(TArray<uint8> Bytes, TFunction<bool()> Cancel = {})
{
	FACPClipboardImageCapture Capture;
	Capture.Format = EACPClipboardImageFormat::Dib;
	Capture.Bytes = MoveTemp(Bytes);
	Capture.bImagePresent = true;
	return FACPClipboardImageReader::ConvertCapturedImage(MoveTemp(Capture), MoveTemp(Cancel));
}
} // namespace
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FACPClipboardDibValidationTest,
								 "NeoStack.NativeChat.Attachments.ClipboardDibValidation",
								 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FACPClipboardDibValidationTest::RunTest(const FString&)
{
	auto Reject = [this](TArray<uint8> Bytes, const TCHAR* Description)
	{
		FString Error;
		TestFalse(Description, FACPClipboardImageReader::ValidateDib(Bytes, Error));
		TestFalse(TEXT("Invalid DIB gives an actionable error"), Error.IsEmpty());
		const auto Result = Convert(MoveTemp(Bytes));
		TestTrue(TEXT("Invalid DIB never publishes pixels"), !Result.bIsValid && Result.RawPixels.IsEmpty());
	};
	Reject({}, TEXT("Missing header"));
	auto Bytes = Dib();
	Bytes.SetNum(39);
	Reject(MoveTemp(Bytes), TEXT("Truncated fixed header"));
	Bytes = Dib();
	Bytes.SetNum(42);
	Reject(MoveTemp(Bytes), TEXT("Truncated padded pixel row"));
	Bytes = Dib();
	Put32(Bytes, 8, 0x80000000u);
	Reject(MoveTemp(Bytes), TEXT("INT_MIN height without signed abs overflow"));
	Bytes = Dib();
	Put32(Bytes, 4, 0x7fffffffu);
	Reject(MoveTemp(Bytes), TEXT("Stride overflow dimensions rejected before arithmetic"));
	Bytes = Dib();
	Put32(Bytes, 0, 0xffffffffu);
	Reject(MoveTemp(Bytes), TEXT("Invalid pixel offset rejected"));
	Bytes = Dib();
	Put32(Bytes, 8, 0);
	Reject(MoveTemp(Bytes), TEXT("Zero height"));
	Bytes = Dib();
	Put32(Bytes, 16, 1);
	Reject(MoveTemp(Bytes), TEXT("RLE compression not interpreted as raw pixels"));
	Bytes = Dib();
	Bytes[12] = 2;
	Reject(MoveTemp(Bytes), TEXT("Invalid planes"));
	Bytes = Dib();
	Put32(Bytes, 32, 1);
	Reject(MoveTemp(Bytes), TEXT("Unsupported palette changes pixel offset"));
	Bytes = Dib();
	Put32(Bytes, 20, 1000);
	Reject(MoveTemp(Bytes), TEXT("Declared image length exceeds clipboard bytes"));
	Bytes = Dib();
	Put32(Bytes, 4, 4096);
	Put32(Bytes, 8, 4096);
	Reject(MoveTemp(Bytes), TEXT("Pixel cap applies before allocation"));
	Bytes = Dib(1, 1, 32, 56);
	Put32(Bytes, 16, 3);
	Put32(Bytes, 40, 0xff0000);
	Put32(Bytes, 44, 0xff0000);
	Put32(Bytes, 48, 0xff);
	Reject(MoveTemp(Bytes), TEXT("Overlapping channel masks"));
	Bytes = Dib(1, 1, 32, 56);
	Put32(Bytes, 16, 3);
	Put32(Bytes, 40, 0x550000);
	Put32(Bytes, 44, 0xff00);
	Put32(Bytes, 48, 0xff);
	Reject(MoveTemp(Bytes), TEXT("Noncontiguous channel mask"));
	Bytes = Dib(1, 1, 32, 124);
	Put32(Bytes, 112, 124);
	Put32(Bytes, 116, 20);
	Reject(MoveTemp(Bytes), TEXT("Embedded color profile requires unsupported offset handling"));
	return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FACPClipboardDibPixelsTest, "NeoStack.NativeChat.Attachments.ClipboardDibPixels",
								 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FACPClipboardDibPixelsTest::RunTest(const FString&)
{
	auto Bytes = Dib(1, 2);
	Bytes[40] = 30;
	Bytes[41] = 20;
	Bytes[42] = 10;
	Bytes[44] = 60;
	Bytes[45] = 50;
	Bytes[46] = 40;
	auto Result = Convert(Bytes);
	if (TestTrue(TEXT("Valid padded bottom-up24bit image"), Result.bIsValid && Result.RawPixels.Num() == 2))
	{
		TestEqual(TEXT("Top row uses correct BGR and orientation"), Result.RawPixels[0], FColor(40, 50, 60, 255));
		TestEqual(TEXT("Bottom row skips padding"), Result.RawPixels[1], FColor(10, 20, 30, 255));
	}
	Put32(Bytes, 8, uint32(-2));
	Result = Convert(Bytes);
	if (TestTrue(TEXT("Top-down supported"), Result.bIsValid && Result.RawPixels.Num() == 2))
	{
		TestEqual(TEXT("Negative height preserves row order"), Result.RawPixels[0], FColor(10, 20, 30, 255));
	}
	Bytes = Dib(1, 1, 32);
	Bytes[40] = 3;
	Bytes[41] = 2;
	Bytes[42] = 1;
	Result = Convert(Bytes);
	if (TestTrue(TEXT("BI_RGB32 accepted"), Result.bIsValid && Result.RawPixels.Num() == 1))
	{
		TestEqual(TEXT("BI_RGB reserved alpha is opaque, not accidentally transparent"), Result.RawPixels[0],
				  FColor(1, 2, 3, 255));
	}
	Bytes = Dib(1, 1, 32, 56);
	Put32(Bytes, 16, 6);
	Put32(Bytes, 40, 0xff);
	Put32(Bytes, 44, 0xff00);
	Put32(Bytes, 48, 0xff0000);
	Put32(Bytes, 52, 0xff000000);
	Put32(Bytes, 56, 0x44332211);
	Result = Convert(Bytes);
	if (TestTrue(TEXT("Explicit RGBA masks accepted"), Result.bIsValid && Result.RawPixels.Num() == 1))
	{
		TestEqual(TEXT("Mask order and alpha preserved"), Result.RawPixels[0], FColor(0x11, 0x22, 0x33, 0x44));
	}
	int32 Checks = 0;
	Result = Convert(Dib(1, 2), [&Checks] { return ++Checks > 1; });
	TestTrue(TEXT("Worker cancellation releases uncompleted pixels"),
			 !Result.bIsValid && Result.RawPixels.IsEmpty() && Result.Error.Contains(TEXT("cancelled")));
	FACPClipboardImageCapture Empty;
	TestFalse(TEXT("No image distinguishable from unreadable image"), Empty.bImagePresent);
	Empty.bImagePresent = true;
	Empty.Error = TEXT("Unreadable clipboard image");
	TestFalse(TEXT("Present but unreadable image is never valid"), Empty.IsValid());
	return true;
}
#endif
