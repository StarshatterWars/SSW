// Copyright 2026 Betide Studio. All Rights Reserved.
#if WITH_DEV_AUTOMATION_TESTS
#include "Attachments/AttachmentPreparation.h"
#include "HAL/FileManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "IImageWrapperModule.h"
#include "Modules/ModuleManager.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAttachmentBoundedPreparationTest, "NeoStack.NativeChat.Attachments.BoundedPreparation",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FAttachmentBoundedPreparationTest::RunTest(const FString&)
{
	using namespace NeoStackAttachments;
	const FString Directory = FPaths::ProjectSavedDir() / TEXT("Automation/AttachmentPreparation") / FGuid::NewGuid().ToString(EGuidFormats::Digits);
	const FString Path = Directory / TEXT("fixture.bin");
	IFileManager::Get().MakeDirectory(*Directory, true);
	ON_SCOPE_EXIT { IFileManager::Get().Delete(*Path, false, false, true); IFileManager::Get().DeleteDirectory(*Directory, false, false); };
	TArray<uint8> Original; Original.SetNumUninitialized(ReadChunkBytes * 2 + 11);
	for (int32 Index = 0; Index < Original.Num(); ++Index) Original[Index] = static_cast<uint8>(Index % 251);
	if (!TestTrue(TEXT("Write isolated binary fixture"), FFileHelper::SaveArrayToFile(Original, *Path))) return false;
	TArray<uint8> Read;
	FString Error;
	FPreparationStats Stats;
	TestTrue(TEXT("One-handle bounded read succeeds"), ReadFile(Path, Original.Num(), [] { return false; }, Read, Error, &Stats));
	TestTrue(TEXT("Bounded chunks retain exact bytes"), Read == Original);
	TestEqual(TEXT("Allocation is the checked handle size"), Stats.AllocatedFileBytes, int64(Original.Num()));
	TestEqual(TEXT("Read chunk ceiling is enforced"), Stats.MaxReadBytes, ReadChunkBytes);
	// A later worker open must not trust a size observed before queuing.
	const int64 OriginalSize = IFileManager::Get().FileSize(*Path);
	Original.Add(3);
	TestTrue(TEXT("Grow file after earlier observation"), FFileHelper::SaveArrayToFile(Original, *Path));
	Stats = {};
	TestFalse(TEXT("Growth past admitted ceiling is rejected"), ReadFile(Path, OriginalSize, [] { return false; }, Read, Error, &Stats));
	TestEqual(TEXT("Oversize file never allocates read buffer"), Stats.AllocatedFileBytes, int64(0));
	TestTrue(TEXT("Oversize read returns reason and no partial bytes"), !Error.IsEmpty() && Read.IsEmpty());
	int32 CancellationChecks = 0; Stats = {};
	TestFalse(TEXT("Cancellation interrupts between chunks"), ReadFile(Path, Original.Num(), [&] { return ++CancellationChecks >= 4; }, Read, Error, &Stats));
	TestEqual(TEXT("One bounded chunk read before cancellation"), Stats.MaxReadBytes, ReadChunkBytes);
	TestTrue(TEXT("Cancellation discards partial result"), Read.IsEmpty());
	IImageWrapperModule* Module = FModuleManager::GetModulePtr<IImageWrapperModule>(TEXT("ImageWrapper"));
	if (!TestNotNull(TEXT("Startup owns decoder dependency"), Module)) return false;
	const auto Encode = [&](int32 Width, int32 Height, EImageFormat Format)
	{
		TArray<FColor> Pixels; Pixels.Init(FColor(11, 82, 203, 255), Width * Height);
		TArray64<uint8> Compressed;
		Module->CompressImage(Compressed, Format, FImageView(Pixels.GetData(), Width, Height));
		TArray<uint8> Bytes; Bytes.Append(Compressed.GetData(), static_cast<int32>(Compressed.Num())); return Bytes;
	};
	FImage Image; FString Mime;
	for (const EImageFormat Format : {EImageFormat::PNG, EImageFormat::JPEG})
	{
		const auto Bytes = Encode(16, 8, Format); Stats = {};
		TestTrue(TEXT("Supported image decodes after preflight"), DecodeImage(Bytes, *Module, Image, Mime, Error, [] { return false; }, NeoStackAttachments::MaxImageDimension, NeoStackAttachments::MaxImagePixels, &Stats));
		TestEqual(TEXT("Header width retained"), Image.SizeX, 16);
		TestEqual(TEXT("Raw decode invoked once for eligible image"), Stats.RawDecodeCalls, 1);
		TestEqual(TEXT("MIME matches actual bytes"), Mime, FString(Format == EImageFormat::PNG ? TEXT("image/png") : TEXT("image/jpeg")));
		if (Format == EImageFormat::PNG && Image.RawData.Num() > 0)
		{
			FImage BGRA; Image.CopyTo(BGRA, ERawImageFormat::BGRA8, EGammaSpace::sRGB);
			TestTrue(TEXT("Lossless PNG retains exact channels"), BGRA.AsBGRA8()[0] == FColor(11, 82, 203, 255));
		}
		Stats = {};
		TestFalse(TEXT("Over-wide header rejected before full decode"), DecodeImage(Encode(8193, 1, Format), *Module, Image, Mime, Error, [] { return false; }, NeoStackAttachments::MaxImageDimension, NeoStackAttachments::MaxImagePixels, &Stats));
		TestEqual(TEXT("Over-wide image raw calls"), Stats.RawDecodeCalls, 0);
		Stats = {};
		TestFalse(TEXT("Pixel budget independently enforced"), DecodeImage(Bytes, *Module, Image, Mime, Error, [] { return false; }, 4096, 127, &Stats));
		TestEqual(TEXT("Excess pixel count raw calls"), Stats.RawDecodeCalls, 0);
	}
	Stats = {};
	TestFalse(TEXT("Cancellation skips codec"), DecodeImage(Encode(1, 1, EImageFormat::PNG), *Module, Image, Mime, Error, [] { return true; }, NeoStackAttachments::MaxImageDimension, NeoStackAttachments::MaxImagePixels, &Stats));
	TestEqual(TEXT("Cancelled raw calls"), Stats.RawDecodeCalls, 0);
	return true;
}
#endif
