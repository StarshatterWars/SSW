// Copyright 2026 Betide Studio. All Rights Reserved.
#if WITH_DEV_AUTOMATION_TESTS
#include "NativeChat/Tests/NativeChatRenderingRequirements.h"
#include "Misc/AutomationTest.h"
#include "NativeChat/NativeChatImagePreview.h"
#include "NativeChat/NativeChatPresentation.h"
#include "NativeChat/NativeChatPreviewWindow.h"
#include "IImageWrapperModule.h"
#include "ImageCore.h"
#include "ImageUtils.h"
#include "Misc/Base64.h"
#include "Misc/Paths.h"
#include "HAL/FileManager.h"
#include "HAL/Event.h"
#include "HAL/PlatformProcess.h"
#include <atomic>
#include "Modules/ModuleManager.h"
#include "Framework/Application/SlateApplication.h"
#include "Widgets/SWindow.h"
#include "Widgets/SNullWidget.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Text/STextBlock.h"
namespace NeoStackNativeChat
{
namespace
{
FACPToolResultImage SyntheticImage(IImageWrapperModule& Module, int32 Width, int32 Height, EImageFormat Format = EImageFormat::PNG)
{
 TArray<FColor> Pixels; Pixels.Init(FColor(40, 160, 210, 255), Width * Height);
 for (int32 Y = 0; Y < Height; ++Y) for (int32 X = 0; X < Width; ++X)
  if ((X / 16 + Y / 16) % 2) Pixels[Y * Width + X] = FColor(210, 110, 50, 255);
 TArray64<uint8> Compressed; Module.CompressImage(Compressed, Format, FImageView(Pixels.GetData(), Width, Height));
 FACPToolResultImage Result; Result.MimeType = Format == EImageFormat::PNG ? TEXT("image/png") : TEXT("image/jpeg");
 Result.Base64Data = FBase64::Encode(Compressed.GetData(), static_cast<uint32>(Compressed.Num())); return Result;
}
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeImageDecodeTest, "NeoStack.NativeChat.Images.BoundedDecode", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeImageDecodeTest::RunTest(const FString&)
{
 TestTrue(TEXT("Wide monitor preview centers over 1920px parent, not desktop"), NativePreviewWindowPosition(FVector2D(960, 540), FVector2D(660, 480), FSlateRect(0, 0, 5120, 1440)).Equals(FVector2D(630, 300), 0.1));
 TestTrue(TEXT("Physical coordinates preserve doubled DPI geometry"), NativePreviewWindowPosition(FVector2D(1920, 1080), FVector2D(1320, 960), FSlateRect(0, 0, 10240, 2880)).Equals(FVector2D(1260, 600), 0.1));
 TestTrue(TEXT("Negative-origin monitor clamps within its work area"), NativePreviewWindowPosition(FVector2D(-1870, 200), FVector2D(660, 480), FSlateRect(-1920, 0, 0, 1080)).Equals(FVector2D(-1920, 0), 0.1));
 auto& Module = FModuleManager::LoadModuleChecked<IImageWrapperModule>(TEXT("ImageWrapper"));
 FNativeChatBackgroundJobs Jobs; if (!TestTrue(TEXT("Isolated image worker starts"), Jobs.Start(1, 4))) return false;
 FBackgroundJobScope Scope;
 auto Decode = [&](FACPToolResultImage&& Image)
 {
  auto Future = Jobs.Submit<FNativeDecodedImage>(Scope, [Image = MoveTemp(Image), &Module](const FBackgroundJobCancellation& Cancel) mutable { return DecodeNativeImagePreview(MoveTemp(Image), Module, Cancel); });
  if (!TestTrue(TEXT("Image decode completes"), Future.WaitFor(FTimespan::FromSeconds(5)))) return TOptional<FNativeDecodedImage>();
  return Future.Consume();
 };
 for (const auto Format : {EImageFormat::PNG, EImageFormat::JPEG})
 {
  auto Result = Decode(SyntheticImage(Module, 32, 16, Format));
  if (TestTrue(TEXT("Supported decode returns a result"), Result.IsSet()))
  {
   TestTrue(TEXT("Supported image decodes"), Result->Error.IsEmpty()); TestEqual(TEXT("Header width is authoritative"), Result->Width, 32); TestEqual(TEXT("Bounded BGRA pixel allocation"), Result->Pixels.Num(), 32 * 16 * 4);
   if (Format == EImageFormat::PNG && Result->Pixels.Num() >= 4)
    TestTrue(TEXT("PNG pixel channels preserved as BGRA"), Result->Pixels[0] == 210 && Result->Pixels[1] == 160 && Result->Pixels[2] == 40 && Result->Pixels[3] == 255);
  }
 }
 auto TooWide = Decode(SyntheticImage(Module, 4097, 1));
 if (TooWide.IsSet()) TestTrue(TEXT("Oversize dimensions rejected before raw pixels"), !TooWide->Error.IsEmpty() && TooWide->Pixels.IsEmpty());
 auto WrongMime = SyntheticImage(Module, 1, 1); WrongMime.MimeType = TEXT("image/jpeg");
 auto Result = Decode(MoveTemp(WrongMime)); if (Result.IsSet()) TestTrue(TEXT("Content type mismatch rejected"), !Result->Error.IsEmpty() && Result->Pixels.IsEmpty());
 FACPToolResultImage Bad; Bad.MimeType = TEXT("image/png"); Bad.Base64Data = TEXT("not base64!");
 Result = Decode(MoveTemp(Bad)); if (Result.IsSet()) TestTrue(TEXT("Malformed data returns error"), !Result->Error.IsEmpty() && Result->Pixels.IsEmpty());
 Bad.MimeType = TEXT("image/gif"); Result = Decode(MoveTemp(Bad)); if (Result.IsSet()) TestTrue(TEXT("Unsupported format is explicit"), !Result->Error.IsEmpty());
 Bad.MimeType = TEXT("image/png"); Bad.Base64Data = FString::ChrN(NativeImageEncodedLimit + 1, 'A');
 Result = Decode(MoveTemp(Bad)); if (Result.IsSet()) TestTrue(TEXT("Encoded cap checked before decoder allocation"), !Result->Error.IsEmpty() && Result->Pixels.IsEmpty());
 Scope.Cancel(); Result = Decode(SyntheticImage(Module, 1, 1)); TestFalse(TEXT("Closed owner cannot receive decoded pixels"), Result.IsSet());
 Jobs.Shutdown();

 FACPChatMessage Message; Message.Role = EACPMessageRole::Assistant;
 FACPContentBlock Call; Call.Type = EACPContentBlockType::ToolCall; Call.ToolCallId = TEXT("image-tool"); Call.ToolName = TEXT("screenshot"); Message.ContentBlocks.Add(Call);
 FACPContentBlock Output; Output.Type = EACPContentBlockType::ToolResult; Output.ToolCallId = Call.ToolCallId; Output.ToolResultImages.SetNum(2); Message.ContentBlocks.Add(Output);
 FTranscriptDocument Document; Document.UpdateMessage(Message, 1);
 FTranscriptPresentation View; View.Toggle({Message.MessageId, -1, -1});
 TArray<FTranscriptBlockPtr> Rows; View.Rebuild(Document, {Message.MessageId}, Rows);
 const auto* Tool = Rows.FindByPredicate([](const auto& Row) { return Row->Presentation && Row->Presentation->Kind == ETranscriptRowKind::Tool; });
 if (TestTrue(TEXT("Tool header projected"), Tool != nullptr))
 { TestEqual(TEXT("Only image count enters display metadata"), (*Tool)->Presentation->ImageCount, 2); TestEqual(TEXT("Header targets matching result part"), (*Tool)->Presentation->ImagePartIndex, 1); }
 return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeImageDrainTest, "NeoStack.NativeChat.Images.DecoderDrain", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeImageDrainTest::RunTest(const FString&)
{
 auto* Module = FModuleManager::GetModulePtr<IImageWrapperModule>(TEXT("ImageWrapper"));
 if (!TestNotNull(TEXT("Startup owns decoder dependency before opening preview"), Module)) return false;
 FNativeChatBackgroundJobs Jobs;
 if (!TestTrue(TEXT("Isolated decoder pool starts"), Jobs.Start(1, 4))) return false;
 FEvent* Decoded = FPlatformProcess::GetSynchEventFromPool(true);
 FEvent* Release = FPlatformProcess::GetSynchEventFromPool(true);
 std::atomic<bool> Retired{false};
 struct FRetirementMarker
 {
  std::atomic<bool>& Flag;
  explicit FRetirementMarker(std::atomic<bool>& InFlag) : Flag(InFlag) {}
  ~FRetirementMarker() { Flag.store(true); }
 };
 FBackgroundJobScope Scope;
 auto Future = Jobs.Submit<FNativeDecodedImage>(Scope,
  [Image = SyntheticImage(*Module, 32, 16), Module, Decoded, Release,
   Marker = MakeUnique<FRetirementMarker>(Retired)](const FBackgroundJobCancellation& Cancel) mutable
  {
   auto Result = DecodeNativeImagePreview(MoveTemp(Image), *Module, Cancel);
   Decoded->Trigger();
   // Finite worker-only gate; no game-thread callback or engine module unload.
   Release->Wait(5000);
   return Result;
  });
 TestTrue(TEXT("Real decoder reaches worker gate"), Decoded->Wait(5000));
 TestFalse(TEXT("Module-borrowing callable remains owned while gated"), Retired.load());
 Scope.Cancel(); Release->Trigger(); Jobs.Shutdown();
 TestTrue(TEXT("Shutdown barrier retires decoder callable"), Retired.load());
 TestEqual(TEXT("Shutdown leaves no queued decoder work"), Jobs.GetOutstandingJobs(), 0);
 TestFalse(TEXT("Cancelled decoded result is not delivered"), Future.Consume().IsSet());
 TestTrue(TEXT("Dependency remains loaded; fixture never unloads engine modules"), FModuleManager::GetModulePtr<IImageWrapperModule>(TEXT("ImageWrapper")) == Module);
 FPlatformProcess::ReturnSynchEventToPool(Decoded);
 FPlatformProcess::ReturnSynchEventToPool(Release);
 return true;
}
namespace
{
TSharedPtr<SWidget> FindImageWidget(const TSharedRef<SWidget>& Widget)
{
 if (Widget->GetTag() == TEXT("NativeChat.ImagePreview")) return Widget;
 auto* Children = Widget->GetChildren(); for (int32 I = 0; I < Children->Num(); ++I) if (auto Found = FindImageWidget(Children->GetChildAt(I))) return Found;
 return nullptr;
}
class FImagePreviewRenderCheck : public IAutomationLatentCommand
{
public:
 FImagePreviewRenderCheck(FAutomationTestBase* InTest, TSharedRef<SWindow> InParent) : Test(InTest), Parent(InParent) {}
 bool Update() override
 {
  const double Now = FPlatformTime::Seconds(); if (Now - Changed < 0.4) return false;
  if (Now - Started > 15) { Test->AddError(TEXT("Image preview rendering timed out")); return Finish(); }
  if (Phase == 0)
  {
   auto& Module = FModuleManager::LoadModuleChecked<IImageWrapperModule>(TEXT("ImageWrapper"));
   OpenNativeImagePreviewForTest(SyntheticImage(Module, 320, 180), Parent->GetContent());
   const auto PreviewWindows = GetNativeImagePreviewWindowsForTest();
   if (!Test->TestEqual(TEXT("One modeless image preview opens"), PreviewWindows.Num(), 1)) return Finish();
   Preview = PreviewWindows[0]; Phase = 1; Changed = Now; return false;
  }
  const auto Found = FindImageWidget(Preview->GetContent());
  if (!Found) return false;
  const auto Image = StaticCastSharedPtr<SImage>(Found);
  // Public desired size is the brush size when SImage has no size override
  // (UE5.8 SImage::ComputeDesiredSize); a cleared image reports zero.
  const FVector2D ImageSize = Image->GetDesiredSize();
  if (ImageSize.IsNearlyZero()) return false;
  if (Phase == 1)
  {
   const FVector2D ParentCenter = FVector2D(Parent->GetPositionInScreen()) + FVector2D(Parent->GetSizeInScreen()) * 0.5;
   const FVector2D PreviewCenter = FVector2D(Preview->GetPositionInScreen()) + FVector2D(Preview->GetSizeInScreen()) * 0.5;
   Test->TestTrue(TEXT("Preview opens centered on its actual parent"), PreviewCenter.Equals(ParentCenter, 4.0));
   Scale = FSlateApplication::Get().GetApplicationScale() * Preview->GetDPIScaleFactor();
   Preview->Resize(FVector2D(320, 480) * Scale); Phase = 2; Changed = Now; return false;
  }
  const FVector2D Target(Phase == 2 ? 320 : 660, 480), Actual = Preview->GetContent()->GetCachedGeometry().GetLocalSize();
  if (!Actual.Equals(Target, 4.0) && !Adjusted)
  { Preview->Resize(FVector2D(Preview->GetSizeInScreen()) + (Target - Actual) * Scale); Adjusted = true; Changed = Now; return false; }
  Test->TestTrue(TEXT("Image preview reaches requested logical size"), Actual.Equals(Target, 4.0));
  Test->TestTrue(TEXT("Decoded image has expected dimensions"), ImageSize.Equals(FVector2D(320, 180), 0.1));
  TArray<FColor> Pixels; FIntVector Size;
  if (Test->TestTrue(TEXT("Capture image preview"), FSlateApplication::Get().TakeScreenshot(Preview->GetContent(), Pixels, Size)) && !Pixels.IsEmpty())
  {
   const FString Path = FPaths::ProjectSavedDir() / TEXT("NativeChat") / (Phase == 2 ? TEXT("image-preview320.png") : TEXT("image-preview660.png"));
   IFileManager::Get().MakeDirectory(*FPaths::GetPath(Path), true);
   Test->TestTrue(TEXT("Save image preview capture"), FImageUtils::SaveImageByExtension(*Path, FImageView(Pixels.GetData(), Size.X, Size.Y)));
  }
  if (Phase == 2) { Phase = 3; Adjusted = false; Preview->Resize(FVector2D(660, 480) * Scale); Changed = Now; return false; }
  return Finish();
 }
private:
 bool Finish()
 {
  ShutdownNativeImagePreviews();
  if (Preview) Test->TestTrue(TEXT("Retained image window releases module content on shutdown"), Preview->GetContent() == SNullWidget::NullWidget);
  Test->TestTrue(TEXT("Image windows detached"), GetNativeImagePreviewWindowsForTest().IsEmpty());
  FSlateApplication::Get().RequestDestroyWindow(Parent); return true;
 }
 FAutomationTestBase* Test; TSharedRef<SWindow> Parent; TSharedPtr<SWindow> Preview;
 double Started = FPlatformTime::Seconds(), Changed = Started; int32 Phase = 0; bool Adjusted = false; float Scale = 1;
};
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeImageRenderingTest, "NeoStack.NativeChat.Images.PreviewRendering", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)
bool FNativeImageRenderingTest::RunTest(const FString&)
{
	if (!NeoStackNativeChat::RequireNativeChatRendering(*this)) return false;
 if (!TestTrue(TEXT("No unrelated image preview is open"), GetNativeImagePreviewWindowsForTest().IsEmpty())) return false;
 const auto Parent = SNew(SWindow).Title(FText::FromString(TEXT("Image preview parent fixture"))).ClientSize(FVector2D(900, 650)).AutoCenter(EAutoCenter::None).ScreenPosition(FVector2D(100, 100))
  [SNew(STextBlock).Text(FText::FromString(TEXT("Synthetic image preview parent")))];
 FSlateApplication::Get().AddWindow(Parent);
 ADD_LATENT_AUTOMATION_COMMAND(FImagePreviewRenderCheck(this, Parent)); return true;
}
}
#endif
