// Copyright 2026 Betide Studio. All Rights Reserved.
#if WITH_DEV_AUTOMATION_TESTS
#include "NativeChat/NativeChatImagePreview.h"
#include "NativeChat/NativeChatStoredSources.h"
#include "IImageWrapperModule.h"
#include "ImageCore.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "HAL/FileManager.h"
#include "Modules/ModuleManager.h"

namespace NeoStackNativeChat
{
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeSavedImageMetadataTest, "NeoStack.NativeChat.Images.SavedMetadata",
 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeSavedImageMetadataTest::RunTest(const FString&)
{
 FNativeChatBackgroundJobs Jobs; if (!TestTrue(TEXT("Start owned history worker"), Jobs.Start(1, 4))) return false;
 FStoredSourceRetirement Sources(Jobs); FBackgroundJobScope Scope;
 ON_SCOPE_EXIT { Jobs.Shutdown(); Sources.Shutdown(); };
 const FGuid MessageId = FGuid::NewGuid();
 auto Future = Jobs.Submit<FStoredTranscriptPage>(Scope, [&Sources, MessageId](const FBackgroundJobCancellation&)
 {
  FNeoStackStoredMessagePage Page; FNeoStackStoredMessage Row;
  Row.MessageIndex = 42; Row.Message.MessageId = MessageId;
  for (int32 PartIndex = 0; PartIndex < 17; ++PartIndex)
  {
   FACPContentBlock Part; Part.Type = EACPContentBlockType::ToolResult;
   for (int32 Index = 0; Index < 17; ++Index)
   {
    FACPToolResultImage Image; Image.MimeType = TEXT("image/png");
    Image.StoredFileName = FGuid(1, 2, PartIndex, Index + 1).ToString(EGuidFormats::Digits) + TEXT(".png");
    if (PartIndex == 0 && Index == 1) { Image.StoredFileName.Reset(); Image.Base64Data = FString::ChrN(1024 * 1024, 'A'); }
    if (PartIndex == 0 && Index == 2) Image.StoredFileName = FString::ChrN(300, 'x');
    Part.ToolResultImages.Add(MoveTemp(Image));
   }
   Row.Message.ContentBlocks.Add(MoveTemp(Part));
  }
  Page.Messages.Add(MoveTemp(Row)); return Sources.AdoptPage(MoveTemp(Page), 9);
 });
 if (!TestTrue(TEXT("Stored metadata adoption completes"), Future.WaitFor(FTimespan::FromSeconds(5)))) return false;
 auto Page = Future.Consume(); if (!TestTrue(TEXT("Stored metadata result available"), Page.IsSet() && Page->Entries.Num() == 1)) return false;
 const auto& Entry = Page->Entries[0]; FStoredToolImageReference Image; FText Error;
 TestEqual(TEXT("Sparse original index survives adoption"), Entry.MessageIndex, 42);
 TestTrue(TEXT("Exact sidecar identity retained without image hydration"), FindStoredToolImage(Entry, 0, 0, Image, Error)
  && Image.FileName == FGuid(1, 2, 0, 1).ToString(EGuidFormats::Digits) + TEXT(".png") && Image.MimeType == TEXT("image/png"));
 TestFalse(TEXT("Legacy inline image is not silently treated as a missing file"), FindStoredToolImage(Entry, 0, 1, Image, Error));
 TestTrue(TEXT("Inline format gets explicit recovery boundary and no carried reference"), Error.ToString().Contains(TEXT("Inline")) && Image.FileName.IsEmpty());
 TestFalse(TEXT("Oversized metadata is not copied into a reference"), FindStoredToolImage(Entry, 0, 2, Image, Error));
 TestTrue(TEXT("Oversized metadata is identified"), Error.ToString().Contains(TEXT("metadata")) && Image.FileName.IsEmpty());
 TestFalse(TEXT("Per-tool menu bound is enforced"), FindStoredToolImage(Entry, 0, 16, Image, Error));
 TestTrue(TEXT("Final admitted reference is retained"), FindStoredToolImage(Entry, 15, 15, Image, Error));
 TestFalse(TEXT("Per-message metadata retention is bounded"), FindStoredToolImage(Entry, 16, 0, Image, Error));
 TestFalse(TEXT("Invalid part cannot alias another image"), FindStoredToolImage(Entry, 99, 0, Image, Error));
 auto Stale = Entry; ++Stale.Revision;
 TestFalse(TEXT("Stale source revision cannot return saved image metadata"), FindStoredToolImage(Stale, 0, 0, Image, Error));
 Stale = Entry; Stale.MessageId = FGuid::NewGuid();
 TestFalse(TEXT("Changed message identity cannot return saved image metadata"), FindStoredToolImage(Stale, 0, 0, Image, Error));
 return true;
}

namespace
{
struct FOwnedSavedImageFiles
{
 FString Base = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / TEXT("NativeSavedImageFixtures"));
 FString Root = Base / FGuid::NewGuid().ToString(EGuidFormats::Digits);
 FOwnedSavedImageFiles() { IFileManager::Get().MakeDirectory(*Root, true); }
 ~FOwnedSavedImageFiles()
 {
  // Only this fixture's checked absolute GUID root is a cleanup candidate.
  if (FPaths::IsUnderDirectory(Root, Base) && FPaths::GetCleanFilename(Root).Len() == 32)
   IFileManager::Get().DeleteDirectory(*Root, false, true);
 }
 bool Write(const FString& Name, const TArray<uint8>& Bytes) const
 { return FFileHelper::SaveArrayToFile(Bytes, *(Root / Name)); }
};
TArray<uint8> SavedImageBytes(IImageWrapperModule& Module, EImageFormat Format)
{
 TArray<FColor> Pixels; Pixels.Init(FColor(20, 80, 160, 255), 32 * 16);
 TArray64<uint8> Compressed; Module.CompressImage(Compressed, Format, FImageView(Pixels.GetData(), 32, 16));
 TArray<uint8> Out; Out.Append(Compressed.GetData(), static_cast<int32>(Compressed.Num())); return Out;
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeSavedImageSidecarTest, "NeoStack.NativeChat.Images.SavedSidecars",
 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeSavedImageSidecarTest::RunTest(const FString&)
{
 auto& Module = FModuleManager::LoadModuleChecked<IImageWrapperModule>(TEXT("ImageWrapper"));
 FOwnedSavedImageFiles Files;
 FNativeChatBackgroundJobs Jobs; if (!TestTrue(TEXT("Start isolated image worker"), Jobs.Start(1, 4))) return false;
 FBackgroundJobScope Scope; ON_SCOPE_EXIT { Jobs.Shutdown(); };
 auto Load = [&](const FStoredToolImageReference& Reference)
 {
  auto Future = Jobs.Submit<FNativeDecodedImage>(Scope, [Directory = Files.Root, Reference, &Module](const FBackgroundJobCancellation& Cancel)
  { return LoadNativeSavedImagePreview(Directory, Reference, Module, Cancel); });
  if (!TestTrue(TEXT("Bounded sidecar read completes"), Future.WaitFor(FTimespan::FromSeconds(5)))) return TOptional<FNativeDecodedImage>();
  return Future.Consume();
 };
 for (const auto Format : {EImageFormat::PNG, EImageFormat::JPEG})
 {
  const FString Name = FGuid::NewGuid().ToString(EGuidFormats::Digits) + (Format == EImageFormat::PNG ? TEXT(".png") : TEXT(".jpg"));
  const auto Original = SavedImageBytes(Module, Format);
  TestTrue(TEXT("Write fixture image"), !Original.IsEmpty() && Files.Write(Name, Original));
  const FStoredToolImageReference Reference{Name, Format == EImageFormat::PNG ? TEXT("image/png") : TEXT("image/jpeg")};
  const auto Result = Load(Reference);
  if (TestTrue(TEXT("Saved sidecar result delivered"), Result.IsSet()))
   TestTrue(TEXT("Saved PNG/JPEG decodes without any session"), Result->Error.IsEmpty() && Result->Width == 32 && Result->Height == 16 && Result->Pixels.Num() == 32 * 16 * 4);
  TArray<uint8> After; FFileHelper::LoadFileToArray(After, *(Files.Root / Name));
  TestTrue(TEXT("Preview preserves original sidecar bytes"), After == Original);
  const auto WrongMime = Load({Name, Format == EImageFormat::PNG ? TEXT("image/jpeg") : TEXT("image/png")});
  TestTrue(TEXT("Stored bytes must match declared MIME"), WrongMime.IsSet() && !WrongMime->Error.IsEmpty() && WrongMime->Pixels.IsEmpty());
 }
 const FString Missing = FGuid::NewGuid().ToString(EGuidFormats::Digits) + TEXT(".png");
 auto Result = Load({Missing, TEXT("image/png")});
 TestTrue(TEXT("Missing sidecar explains restoration before preview reload"), Result.IsSet()
  && Result->Error.ToString().Contains(TEXT("Saved image is missing"))
  && Result->Error.ToString().Contains(TEXT("Restore the saved file"))
  && Result->Error.ToString().Contains(TEXT("reload the preview")) && Result->Pixels.IsEmpty());
 const auto Original = SavedImageBytes(Module, EImageFormat::PNG); TestTrue(TEXT("Restore missing fixture"), Files.Write(Missing, Original));
 Result = Load({Missing, TEXT("image/png")});
 TestTrue(TEXT("Reload reads restored sidecar"), Result.IsSet() && Result->Error.IsEmpty() && !Result->Pixels.IsEmpty());
 const FStoredToolImageReference NoRecordedCopy{FString(), TEXT("image/png"), FGuid::NewGuid()};
 Result = Load(NoRecordedCopy);
 TestTrue(TEXT("Missing original without a recorded sidecar offers a new attachment, not save recovery"), Result.IsSet()
  && Result->Error.ToString().Contains(TEXT("original image is no longer available"))
  && Result->Error.ToString().Contains(TEXT("no saved copy is recorded"))
  && Result->Error.ToString().Contains(TEXT("attach it in a new message")) && Result->Pixels.IsEmpty());
 for (const FString& Name : TArray<FString>{TEXT("../") + Missing, TEXT("C:/") + Missing, TEXT("bad.png"), Missing + TEXT(":stream"), FGuid::NewGuid().ToString(EGuidFormats::Digits) + TEXT(".gif")})
 {
  Result = Load({Name, TEXT("image/png")});
  TestTrue(TEXT("Unowned path or unsupported filename refuses before decode"), Result.IsSet() && !Result->Error.IsEmpty() && Result->Pixels.IsEmpty());
 }
 TArray<uint8> Huge; Huge.SetNumZeroed(NativeImageCompressedLimit + 1); TestTrue(TEXT("Write oversized fixture"), Files.Write(Missing, Huge));
 Result = Load({Missing, TEXT("image/png")});
 TestTrue(TEXT("File-size cap refuses before allocating pixels"), Result.IsSet() && Result->Error.ToString().Contains(TEXT("4 MiB")) && Result->Pixels.IsEmpty());
 TArray<uint8> Corrupt{1, 2, 3, 4}; TestTrue(TEXT("Write corrupt fixture"), Files.Write(Missing, Corrupt));
 Result = Load({Missing, TEXT("image/png")});
 TestTrue(TEXT("Corrupt sidecar reports failure"), Result.IsSet() && !Result->Error.IsEmpty() && Result->Pixels.IsEmpty());
 Scope.Cancel(); Result = Load({Missing, TEXT("image/png")});
 TestFalse(TEXT("Cancelled owner receives no image"), Result.IsSet());
 return true;
}
}
#endif
