// Copyright 2026 Betide Studio. All Rights Reserved.
#include "NativeChat/NativeChatImagePreview.h"
#include "NativeChat/NativeChatImageSaveStatus.h"
#include "NativeChat/NativeChatStoredSources.h"
#include "NativeChat/NativeChatPreviewWindow.h"
#include "NativeChat/NativeChatStyle.h"
#include "NativeChat/NativeSettingsWake.h"
#include "ACPSessionManager.h"
#include "Chat/ChatStore.h"
#include "HAL/PlatformFileManager.h"
#include "Misc/Paths.h"
#include "IImageWrapperModule.h"
#include "IImageWrapper.h"
#include "ImageCore.h"
#include "Misc/Base64.h"
#include "Modules/ModuleManager.h"
#include "Containers/Ticker.h"
#include "Brushes/SlateDynamicImageBrush.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/SNullWidget.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SScaleBox.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "NeoStack.NativeChatImagePreview"

namespace NeoStackNativeChat
{
FNativeDecodedImage DecodeNativeImagePreview(FACPToolResultImage&& Image, IImageWrapperModule& Module, const FBackgroundJobCancellation& Cancellation)
{
 FNativeDecodedImage Result;
 const EImageFormat Format = Image.MimeType.Equals(TEXT("image/png"), ESearchCase::IgnoreCase) ? EImageFormat::PNG
  : Image.MimeType.Equals(TEXT("image/jpeg"), ESearchCase::IgnoreCase) ? EImageFormat::JPEG : EImageFormat::Invalid;
 if (Format == EImageFormat::Invalid) { Result.Error = LOCTEXT("ThisPreviewSupportsPngAndJpegImagesOnlyc8d83b", "This preview supports PNG and JPEG images only."); return Result; }
 if (Image.Base64Data.Len() > NativeImageEncodedLimit) { Result.Error = LOCTEXT("ImageExceedsThe4MibCompressedPreviewLimit53c054", "Image exceeds the 4 MiB compressed preview limit."); return Result; }
 if (Cancellation.IsCancelled()) return Result;
 TArray<uint8> Compressed;
 if (Image.Base64Data.IsEmpty() || !FBase64::Decode(Image.Base64Data, Compressed) || Compressed.IsEmpty())
 { Result.Error = LOCTEXT("ImageDataIsMissingOrIsNotValidBase64e5b4ef", "Image data is missing or is not valid base64."); return Result; }
 Image.Base64Data.Reset();
 if (Compressed.Num() > NativeImageCompressedLimit) { Result.Error = LOCTEXT("ImageExceedsThe4MibCompressedPreviewLimit53c054", "Image exceeds the 4 MiB compressed preview limit."); return Result; }
 if (Module.DetectImageFormat(Compressed.GetData(), Compressed.Num()) != Format)
 { Result.Error = LOCTEXT("ImageFormatDoesNotMatchItsReportedContentTypee68130", "Image format does not match its reported content type."); return Result; }
 if (Cancellation.IsCancelled()) return Result;
 // Individual wrappers allow header inspection before the recommended raw-image
 // decode API. Module.DecompressImage alone would allocate before our size check.
 auto Wrapper = Module.CreateImageWrapper(Format);
 if (!Wrapper || !Wrapper->SetCompressed(Compressed.GetData(), Compressed.Num()))
 { Result.Error = LOCTEXT("ImageHeaderCouldNotBeReade7c328", "Image header could not be read."); return Result; }
 const int64 Width = Wrapper->GetWidth(), Height = Wrapper->GetHeight();
 if (Width <= 0 || Height <= 0 || Width > 4096 || Height > 4096 || Width * Height > NativeImagePixelLimit)
 { Result.Error = LOCTEXT("ImageExceedsPreviewLimits4096PixelsPerSideAnd4Megapixels3d06d0", "Image exceeds preview limits: 4096 pixels per side and 4 megapixels total."); return Result; }
 if (Wrapper->GetBitDepth() > 8) { Result.Error = LOCTEXT("ThisPreviewSupports8BitPngJpegImagesOnlyed3bcc", "This preview supports 8-bit PNG/JPEG images only."); return Result; }
 if (Cancellation.IsCancelled()) return Result;
 // GetRawImage is not DLL-exported in UE5.8. Use the public module virtual
 // against the same immutable owned bytes, after the header allocation guards.
 Wrapper.Reset();
 FImage Decoded;
 if (!Module.DecompressImage(Compressed.GetData(), Compressed.Num(), Decoded) || Decoded.SizeX != Width || Decoded.SizeY != Height || Decoded.NumSlices != 1)
 { Result.Error = LOCTEXT("ImageCouldNotBeDecodedf3b36f", "Image could not be decoded."); return Result; }
 if (Cancellation.IsCancelled()) return Result;
 FImage BGRA;
 Decoded.CopyTo(BGRA, ERawImageFormat::BGRA8, EGammaSpace::sRGB);
 if (BGRA.RawData.Num() != Width * Height * 4) { Result.Error = LOCTEXT("DecodedImageHasAnUnexpectedSize85e90b", "Decoded image has an unexpected size."); return Result; }
 Result.Width = static_cast<int32>(Width); Result.Height = static_cast<int32>(Height);
 Result.Pixels = MoveTemp(BGRA.RawData);
 return Result;
}
namespace
{
bool ValidImageSession(const FString& Id)
{
 if (Id.IsEmpty() || Id.Len() > 256 || Id.Contains(TEXT("/")) || Id.Contains(TEXT("\\"))
  || Id.Contains(TEXT(":")) || Id.Contains(TEXT(".."))) return false;
 for (TCHAR C : Id) if (C < 0x20 || C == 0x7f) return false;
 return true;
}
bool ReadImageSidecar(const FString& Directory, FACPToolResultImage& Image,
 const FBackgroundJobCancellation& Cancellation, FText& Error)
{
 if (Cancellation.IsCancelled()) return false;
 const FString& Name = Image.StoredFileName;
 if (Name.IsEmpty() || Name.Len() > 256 || Image.MimeType.Len() > 128 || Directory.IsEmpty() || Directory.Len() > 4096)
 { Error = LOCTEXT("SavedImageReferenceIsMissingOrExceedsPreviewLimits9fc9e2", "Saved image reference is missing or exceeds preview limits."); return false; }
 FGuid StoredId;
 const FString Extension = FPaths::GetExtension(Name).ToLower();
 if (Name.Contains(TEXT("/")) || Name.Contains(TEXT("\\")) || Name.Contains(TEXT(":")) || Name.Contains(TEXT(".."))
  || !FGuid::ParseExact(FPaths::GetBaseFilename(Name), EGuidFormats::Digits, StoredId)
  || (Extension != TEXT("png") && Extension != TEXT("jpg") && Extension != TEXT("jpeg")))
 { Error = LOCTEXT("SavedImageReferenceIsInvalidOnlyGuidNamedPngJpegSidecarsab3987", "Saved image reference is invalid. Only GUID-named PNG/JPEG sidecars can be previewed."); return false; }
 if (!Image.MimeType.Equals(TEXT("image/png"), ESearchCase::IgnoreCase)
  && !Image.MimeType.Equals(TEXT("image/jpeg"), ESearchCase::IgnoreCase))
 { Error = LOCTEXT("ThisSavedImagePreviewSupportsPngAndJpegOnly3245f9", "This saved image preview supports PNG and JPEG only."); return false; }
 FString Root = FPaths::ConvertRelativePathToFull(Directory); FPaths::NormalizeDirectoryName(Root);
 if (!FPaths::CollapseRelativeDirectories(Root))
 { Error = LOCTEXT("SavedImageDirectoryIsInvalid5078c8", "Saved image directory is invalid."); return false; }
 const FString Path = FPaths::Combine(Root, Name);
 auto& Files = FPlatformFileManager::Get().GetPlatformFile();
 // Reject redirected session directories and sidecars. This is a checked local
 // read, not an atomic defense against a filesystem changed by another process.
 if (Files.IsSymlink(*Root) == ESymlinkResult::Symlink || Files.IsSymlink(*Path) == ESymlinkResult::Symlink)
 { Error = LOCTEXT("LinkedSavedImagesCannotBePreviewedHere80b7eb", "Linked saved images cannot be previewed here."); return false; }
 TUniquePtr<IFileHandle> File(Files.OpenRead(*Path));
 const int64 Size = File ? File->Size() : -1;
 if (Size <= 0 || Size > NativeImageCompressedLimit)
 { Error = LOCTEXT("SavedImageIsMissingUnreadableOrExceedsThe4MibPreviewLimi472001", "Saved image is missing, unreadable, or exceeds the 4 MiB preview limit. Restore the saved file, then reload the preview."); return false; }
 TArray<uint8> Bytes; Bytes.SetNumUninitialized(static_cast<int32>(Size));
 for (int32 Offset = 0; Offset < Bytes.Num();)
 {
  if (Cancellation.IsCancelled()) return false;
  const int32 Count = FMath::Min(16 * 1024, Bytes.Num() - Offset);
  if (!File->Read(Bytes.GetData() + Offset, Count))
  { Error = LOCTEXT("SavedImageChangedOrCouldNotBeReadRetryForTheCurrentFileeadbe9", "Saved image changed or could not be read. Retry for the current file."); return false; }
  Offset += Count;
 }
 if (Cancellation.IsCancelled()) return false;
 if (File->Size() != Size || Files.IsSymlink(*Root) == ESymlinkResult::Symlink || Files.IsSymlink(*Path) == ESymlinkResult::Symlink)
 { Error = LOCTEXT("SavedImageChangedWhileReadingRetryForTheCurrentFilec1c2e7", "Saved image changed while reading. Retry for the current file."); return false; }
 Image.Base64Data = FBase64::Encode(Bytes); return true;
}
}
FNativeDecodedImage LoadNativeSavedImagePreview(const FString& Directory, const FStoredToolImageReference& Reference,
 IImageWrapperModule& Module, const FBackgroundJobCancellation& Cancellation)
{
 FNativeDecodedImage Result;
 if (Reference.FileName.Len() > 256 || Reference.MimeType.Len() > 128)
 { Result.Error = LOCTEXT("SavedImageReferenceExceedsPreviewLimitsbb152b", "Saved image reference exceeds preview limits."); return Result; }
 if (Reference.FileName.IsEmpty() && Reference.AttachmentId.IsValid())
 { Result.Error = LOCTEXT("TheOriginalImageIsNoLongerAvailableAndNoSavedCopyIsRecor22e2fd", "The original image is no longer available, and no saved copy is recorded. To use an image again, attach it in a new message."); return Result; }
 FACPToolResultImage Image; Image.StoredFileName = Reference.FileName; Image.MimeType = Reference.MimeType;
 if (!ReadImageSidecar(Directory, Image, Cancellation, Result.Error)) return Result;
 return DecodeNativeImagePreview(MoveTemp(Image), Module, Cancellation);
}
namespace
{
struct FImageRequest
{
 FString SessionId;
 FGuid MessageId;
 int32 MessageIndex = INDEX_NONE, PartIndex = INDEX_NONE, ImageIndex = INDEX_NONE;
 bool bSaved = false;
 FStoredToolImageReference Saved;
};
FNativeDecodedImage LoadImageRequest(const FImageRequest& Request, IImageWrapperModule& Module, const FBackgroundJobCancellation& Cancellation)
{
 FNativeDecodedImage Result;
 if (Request.bSaved)
 {
  if (!ValidImageSession(Request.SessionId)) { Result.Error = LOCTEXT("SavedImageChatIdentityIsInvalid3dd2f3", "Saved image chat identity is invalid."); return Result; }
  return LoadNativeSavedImagePreview(FNeoStackChatStore::ImageDirectory(Request.SessionId), Request.Saved, Module, Cancellation);
 }
 FACPToolImageReadToken Token;
 auto& Manager = FACPSessionManager::Get();
 if (Cancellation.IsCancelled()) return Result;
 if (!Manager.BeginSessionToolImageRead(Request.SessionId, Request.MessageIndex, Request.MessageId, Request.PartIndex, Request.ImageIndex, NativeImageEncodedLimit, Token, Result.Error)) return Result;
 FACPToolImageReadChunk Chunk;
 Token.Header.Base64Data.Reserve(Token.EncodedCharacters);
 for (int32 Offset = 0; Offset < Token.EncodedCharacters;)
 {
  if (Cancellation.IsCancelled()) return {};
  if (!Manager.ReadSessionToolImageSlice(Token, Offset, Chunk, Result.Error)) return Result;
  if (Chunk.Count <= 0 || Chunk.Count > Token.EncodedCharacters - Offset)
  { Result.Error = LOCTEXT("ImageDataChangedDuringReadingRetryForTheCurrentImage329d1c", "Image data changed during reading. Retry for the current image."); return Result; }
  Token.Header.Base64Data.AppendChars(Chunk.Characters, Chunk.Count); Offset += Chunk.Count;
 }
 if (Token.EncodedCharacters == 0 && !Token.Header.StoredFileName.IsEmpty())
 {
  if (!ValidImageSession(Request.SessionId)) { Result.Error = LOCTEXT("SavedImageChatIdentityIsInvalid3dd2f3", "Saved image chat identity is invalid."); return Result; }
  if (!ReadImageSidecar(FNeoStackChatStore::ImageDirectory(Request.SessionId), Token.Header, Cancellation, Result.Error)) return Result;
 }
 if (Cancellation.IsCancelled()) return {};
 // Validate identity again after the final chunk/sidecar read, before decode.
 if (!Manager.ReadSessionToolImageSlice(Token, Token.EncodedCharacters, Chunk, Result.Error)) return Result;
 return DecodeNativeImagePreview(MoveTemp(Token.Header), Module, Cancellation);
}
class SNativeImagePreview;
TArray<TWeakPtr<SWindow>> ImageWindows;
TArray<TWeakPtr<SNativeImagePreview>> ImagePanels;
using FImageFixturePtr = TSharedPtr<FACPToolResultImage, ESPMode::ThreadSafe>;
class SNativeImagePreview : public SCompoundWidget
{
public:
 SLATE_BEGIN_ARGS(SNativeImagePreview) {} SLATE_ARGUMENT(FImageRequest, Request)
#if WITH_DEV_AUTOMATION_TESTS
 SLATE_ARGUMENT(FImageFixturePtr, Fixture)
#endif
 SLATE_END_ARGS()
 void Construct(const FArguments& Args)
 {
  Request = Args._Request;
#if WITH_DEV_AUTOMATION_TESTS
  Fixture = Args._Fixture;
#endif
  // Startup establishes dependency shutdown order; never introduce a late-loaded decoder.
  Module = FModuleManager::GetModulePtr<IImageWrapperModule>(TEXT("ImageWrapper"));
  const auto& Style = FNativeChatStyle::Get();
  TSharedRef<SWidget> SaveWidget = SNullWidget::NullWidget;
  if (!Request.bSaved && !Request.SessionId.IsEmpty())
  {
   auto& Manager = FACPSessionManager::Get(); FACPUserImageSaveSnapshot Snapshot;
   if (Manager.BeginUserImageSaveRead(Request.SessionId, Request.MessageIndex, Request.MessageId, Request.PartIndex, Request.ImageIndex, Snapshot))
   { SAssignNew(SaveStatus, SNativeImageSaveStatus).Manager(&Manager).Identity(Snapshot.Identity); SaveWidget = SaveStatus.ToSharedRef(); }
  }
  ChildSlot[SNew(SBorder).BorderImage(&Style.Panel).Padding(10)
   [SNew(SVerticalBox)
    + SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 6)[SaveWidget]
    + SVerticalBox::Slot().AutoHeight()[SNew(STextBlock).Text_Lambda([this] { return Status; }).Font(Style.LabelFont).AutoWrapText(false).WrapTextAt(280)]
    + SVerticalBox::Slot().FillHeight(1).Padding(0, 8)
     [SNew(SScaleBox).Stretch(EStretch::ScaleToFit).StretchDirection(EStretchDirection::DownOnly)
      [SAssignNew(ImageWidget, SImage).Tag("NativeChat.ImagePreview")]]
    + SVerticalBox::Slot().AutoHeight()[SNew(SHorizontalBox)
     + SHorizontalBox::Slot().AutoWidth()[SNew(SButton).Text(LOCTEXT("ReloadPreview0db303", "Reload preview")).ButtonStyle(&Style.QuietButton)
      .IsEnabled_Lambda([this] { return !Closed && !Pending; }).OnClicked_Lambda([this] { Start(); return FReply::Handled(); })]
     + SHorizontalBox::Slot().FillWidth(1).Padding(10, 0)[SNew(STextBlock).Text(LOCTEXT("ExistingImageFitToWindow2b7391", "Existing image · fit to window")).Font(Style.LabelFont)]]]];
  Start();
 }
 ~SNativeImagePreview() { Stop(); }
 void OnClosed(const TSharedRef<SWindow>&) { Stop(); }
 void CapacityNotice() { Status = LOCTEXT("Preview8c6a07fec0", "Two image previews are already open. Close one, then choose the requested image again."); Wake.Request(); }
 void Stop()
 {
  Closed = true; Pending = false; Scope.Cancel(); Wake.Stop();
  if (SaveStatus) SaveStatus->Stop();
  Future = TFuture<TOptional<FNativeDecodedImage>>();
  if (Ticker.IsValid()) { FTSTicker::RemoveTicker(Ticker); Ticker.Reset(); }
  if (ImageWidget) ImageWidget->SetImage(nullptr);
  Brush.Reset();
#if WITH_DEV_AUTOMATION_TESTS
  Fixture.Reset();
#endif
 }
private:
 void Start()
 {
  if (Closed || Pending) return;
  if (!Module) { Status = LOCTEXT("Preview0d1e23ff6e", "The native image decoder is unavailable."); Wake.Request(); return; }
  Scope.Reset(); Pending = true; Status = LOCTEXT("Previewa2e1ea367c", "Loading existing image locally…");
  ImageWidget->SetImage(nullptr); Brush.Reset(); Wake.Request(); Deadline = FPlatformTime::Seconds() + 15;
#if WITH_DEV_AUTOMATION_TESTS
  if (Fixture)
  {
   Future = GetBackgroundJobs().Submit<FNativeDecodedImage>(Scope, [Owned = Fixture, Decoder = Module](const FBackgroundJobCancellation& Cancel)
   { FACPToolResultImage Copy = *Owned; return DecodeNativeImagePreview(MoveTemp(Copy), *Decoder, Cancel); });
  }
  else
#endif
  Future = GetBackgroundJobs().Submit<FNativeDecodedImage>(Scope, [Owned = Request, Decoder = Module](const FBackgroundJobCancellation& Cancel) { return LoadImageRequest(Owned, *Decoder, Cancel); });
  Ticker = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateSP(this, &SNativeImagePreview::Poll), 0.05f);
 }
 bool Poll(float)
 {
  if (Closed) { Ticker.Reset(); return false; }
  if (!Future.IsReady() && FPlatformTime::Seconds() < Deadline) return true;
  Pending = false; Ticker.Reset();
  if (!Future.IsReady())
  { Scope.Cancel(); Future = TFuture<TOptional<FNativeDecodedImage>>(); Status = LOCTEXT("Preview491d63b2b4", "Image read timed out. Retry for the current image."); }
  else
  {
   auto Result = Future.Consume();
   if (!Result.IsSet()) Status = LOCTEXT("Preview2e631a1380", "Image read was cancelled or unavailable. You can retry.");
   else if (!Result->Error.IsEmpty()) Status = Result->Error;
   else if (Result->Width <= 0 || Result->Height <= 0 || Result->Pixels.Num() != int64(Result->Width) * Result->Height * 4)
    Status = LOCTEXT("Preview0a5d7e94fe", "Decoded image is unavailable.");
   else
   {
    // Only a user-requested bounded bitmap reaches the renderer. The engine
    // dynamic brush owns/retires its resource; no UObject or external URL lives here.
    Brush = FSlateDynamicImageBrush::CreateWithImageData(FName(*FGuid::NewGuid().ToString()), FVector2D(Result->Width, Result->Height), Result->Pixels);
    if (!Brush) Status = LOCTEXT("Preview591324a55b", "The renderer could not create this image preview.");
    else
    {
     ImageWidget->SetImage(Brush.Get());
     Status = FText::Format(Request.bSaved ? LOCTEXT("SavedImageDimensions", "Saved image {Index} · {Width} × {Height} · read-only") : LOCTEXT("RecordedImageDimensions", "Recorded image {Index} · {Width} × {Height} · read-only"), FFormatNamedArguments{{TEXT("Index"), Request.ImageIndex + 1}, {TEXT("Width"), Result->Width}, {TEXT("Height"), Result->Height}});
    }
   }
  }
  Wake.Request(); return false;
 }
 FImageRequest Request;
 IImageWrapperModule* Module = nullptr;
 FText Status;
 bool Closed = false, Pending = false;
 double Deadline = 0;
 TSharedPtr<SNativeImageSaveStatus> SaveStatus;
 TSharedPtr<SImage> ImageWidget;
 TSharedPtr<FSlateDynamicImageBrush> Brush;
 FBackgroundJobScope Scope;
 TFuture<TOptional<FNativeDecodedImage>> Future;
 FTSTicker::FDelegateHandle Ticker;
 FNativeSettingsWake Wake{*this};
#if WITH_DEV_AUTOMATION_TESTS
 TSharedPtr<FACPToolResultImage, ESPMode::ThreadSafe> Fixture;
#endif
};
void ShowImagePanel(const TSharedRef<SNativeImagePreview>& Panel, const TSharedPtr<SWidget>& Parent)
{
 const auto Window = SNew(SWindow).Title(LOCTEXT("ImagePreview6c5de6", "Image preview")).ClientSize(FVector2D(660, 480)).MinWidth(320).MinHeight(240).SupportsMaximize(false).SupportsMinimize(false);
 Window->SetContent(Panel); Window->SetOnWindowClosed(FOnWindowClosed::CreateSP(Panel, &SNativeImagePreview::OnClosed));
 ImageWindows.Add(Window); ImagePanels.Add(Panel); ShowNativePreviewWindow(Window, Parent);
}
}
namespace
{
void OpenImageRequest(FImageRequest Request, const TSharedPtr<SWidget>& Parent)
{
 if (!FSlateApplication::IsInitialized()) return;
 ImageWindows.RemoveAll([](const auto& Window) { return !Window.IsValid(); });
 ImagePanels.RemoveAll([](const auto& Panel) { return !Panel.IsValid(); });
 if (ImageWindows.Num() >= 2)
 {
  if (!ImagePanels.IsEmpty()) if (auto Panel = ImagePanels.Last().Pin()) Panel->CapacityNotice();
  if (auto Window = ImageWindows.Last().Pin()) Window->BringToFront(); return;
 }
 ShowImagePanel(SNew(SNativeImagePreview).Request(Request), Parent);
}
}
void OpenNativeImagePreview(const FString& SessionId, int32 MessageIndex, const FGuid& MessageId, int32 PartIndex, int32 ImageIndex, const TSharedPtr<SWidget>& Parent)
{
 if (SessionId.IsEmpty() || MessageIndex < 0 || !MessageId.IsValid() || PartIndex < 0 || ImageIndex < 0) return;
 FImageRequest Request; Request.SessionId = SessionId; Request.MessageId = MessageId;
 Request.MessageIndex = MessageIndex; Request.PartIndex = PartIndex; Request.ImageIndex = ImageIndex;
 OpenImageRequest(MoveTemp(Request), Parent);
}
void OpenNativeSavedImagePreview(const FString& SessionId, const FStoredToolImageReference& Reference, int32 ImageIndex, const TSharedPtr<SWidget>& Parent)
{
 if (SessionId.IsEmpty() || ImageIndex < 0) return;
 FImageRequest Request; Request.SessionId = SessionId; Request.ImageIndex = ImageIndex; Request.bSaved = true; Request.Saved = Reference;
 OpenImageRequest(MoveTemp(Request), Parent);
}
void ShutdownNativeImagePreviews()
{
 for (auto& Weak : ImagePanels) if (auto Panel = Weak.Pin()) Panel->Stop();
 ImagePanels.Reset();
 auto Closing = MoveTemp(ImageWindows); ImageWindows.Reset();
 for (auto& Weak : Closing) if (auto Window = Weak.Pin())
 { Window->SetOnWindowClosed(FOnWindowClosed()); Window->SetContent(SNullWidget::NullWidget); Window->RequestDestroyWindow(); }
}
#if WITH_DEV_AUTOMATION_TESTS
void OpenNativeImagePreviewForTest(FACPToolResultImage&& Image, const TSharedPtr<SWidget>& Parent)
{
 FImageRequest Request; Request.ImageIndex = 0;
 ShowImagePanel(SNew(SNativeImagePreview).Request(Request).Fixture(MakeShared<FACPToolResultImage, ESPMode::ThreadSafe>(MoveTemp(Image))), Parent);
}
TArray<TSharedPtr<SWindow>> GetNativeImagePreviewWindowsForTest()
{
 TArray<TSharedPtr<SWindow>> Result; for (auto& Weak : ImageWindows) if (auto Window = Weak.Pin()) Result.Add(Window); return Result;
}
#endif
}

#undef LOCTEXT_NAMESPACE
