// Copyright 2026 Betide Studio. All Rights Reserved.
#if WITH_DEV_AUTOMATION_TESTS
#include "NativeChat/Tests/NativeChatRenderingRequirements.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "HAL/FileManager.h"
#include "HAL/Event.h"
#include "NativeChat/NativeChatFilePreview.h"
#include "NativeChat/NativeChatRows.h"
#include "Framework/Application/SlateApplication.h"
#include "Widgets/SWindow.h"
#include "Widgets/SNullWidget.h"
#include "Widgets/Views/SListView.h"
#include "ImageUtils.h"
#include "InputCoreTypes.h"

namespace NeoStackNativeChat
{
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeFilePreviewReadTest, "NeoStack.NativeChat.Files.BoundedRead", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeFilePreviewReadTest::RunTest(const FString&)
{
 const FString Path = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / TEXT("Automation") / (FGuid::NewGuid().ToString() + TEXT("-preview.txt")));
 IFileManager::Get().MakeDirectory(*FPaths::GetPath(Path), true);
 FNativeChatBackgroundJobs Jobs; if (!TestTrue(TEXT("Isolated reader starts"), Jobs.Start(1, 4))) return false;
 FBackgroundJobScope Scope;
 auto Read = [&]()
 {
  auto Future = Jobs.Submit<FNativeFilePreviewResult>(Scope, [Path](const FBackgroundJobCancellation& Cancel) { return ReadNativeFilePreview(Path, Cancel); });
  if (!TestTrue(TEXT("Bounded read completes"), Future.WaitFor(FTimespan::FromSeconds(5)))) return TOptional<FNativeFilePreviewResult>();
  return Future.Get();
 };
 auto Write = [&](const TArray<uint8>& Bytes) { return TestTrue(TEXT("Write isolated synthetic file"), FFileHelper::SaveArrayToFile(Bytes, *Path)); };
 Write({ 'h', 'e', 'l', 'l', 'o', '\n', 0xe2, 0x82, 0xac });
 auto Result = Read();
 if (TestTrue(TEXT("Text read returns result"), Result.IsSet()))
 { TestTrue(TEXT("Valid UTF-8 succeeds"), Result->Error.IsEmpty()); TestEqual(TEXT("UTF-8 scalar preserved"), Result->Text, FString(TEXT("hello\n\u20ac"))); TestFalse(TEXT("Small file is not truncated"), Result->bTruncated); }
 TArray<uint8> Large; Large.Init('x', NativeFilePreviewByteLimit + 20); Write(Large); Result = Read();
 if (TestTrue(TEXT("Large read returns result"), Result.IsSet()))
 {
  TestTrue(TEXT("Oversize is explicitly truncated"), Result->bTruncated); TestEqual(TEXT("Only bounded prefix retained"), Result->Text.Len(), int32(NativeFilePreviewByteLimit));
  FString Joined;
  for (const auto& Chunk : Result->Chunks) { TestTrue(TEXT("Every generated text layout is bounded"), Chunk.Len() <= 2048); Joined += Chunk; }
  TestEqual(TEXT("Chunking does not change copied text"), Joined, Result->Text);
 }
 const FString Lines = FString::ChrN(1500, 'x') + TEXT("\n") + FString::ChrN(600, 'y') + TEXT("\u0061\u0301\n");
 TestTrue(TEXT("Write line/grapheme fixture"), FFileHelper::SaveStringToFile(Lines, *Path, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM));
 Result = Read();
 if (Result.IsSet())
 {
  TestTrue(TEXT("Chunk prefers complete newline"), !Result->Chunks.IsEmpty() && Result->Chunks[0].EndsWith(TEXT("\n")));
  FString Joined; for (const auto& Chunk : Result->Chunks) Joined += Chunk;
  TestEqual(TEXT("Line and combining characters remain exact"), Joined, Lines);
 }
 Write({ 'x', 0, 'y' }); Result = Read();
 if (Result.IsSet()) TestTrue(TEXT("Binary content rejected without display"), !Result->Error.IsEmpty() && Result->Text.IsEmpty());
 Write({ 0xc0, 0xaf }); Result = Read();
 if (Result.IsSet()) TestTrue(TEXT("Malformed UTF-8 rejected"), !Result->Error.IsEmpty() && Result->Text.IsEmpty());
 Write({}); Result = Read();
 if (Result.IsSet()) TestTrue(TEXT("Empty file succeeds"), Result->Error.IsEmpty() && Result->Text.IsEmpty());
 IFileManager::Get().Delete(*Path); Result = Read();
 if (Result.IsSet()) TestTrue(TEXT("Missing file returns actionable error"), !Result->Error.IsEmpty());
 // A result that finishes after its owner closes must be discarded, even if
 // the filesystem operation itself cannot be interrupted in the OS.
 const auto Entered = MakeShared<FEventRef, ESPMode::ThreadSafe>(EEventMode::ManualReset);
 const auto Release = MakeShared<FEventRef, ESPMode::ThreadSafe>(EEventMode::ManualReset);
 auto Late = Jobs.Submit<FNativeFilePreviewResult>(Scope, [Entered, Release, Path](const FBackgroundJobCancellation& Cancel)
 { (*Entered)->Trigger(); (*Release)->Wait(5000); return ReadNativeFilePreview(Path, Cancel); });
 TestTrue(TEXT("Owned worker reaches cancellation gate"), (*Entered)->Wait(5000));
 Scope.Cancel(); TestFalse(TEXT("Closing does not block on read"), Late.IsReady()); (*Release)->Trigger();
 if (TestTrue(TEXT("Late read retires"), Late.WaitFor(FTimespan::FromSeconds(5)))) TestFalse(TEXT("Closed owner cannot receive late text"), Late.Get().IsSet());
 Jobs.Shutdown();
 return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeFileTargetTest, "NeoStack.NativeChat.Files.TargetValidation", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeFileTargetTest::RunTest(const FString&)
{
#if PLATFORM_WINDOWS
 const FString Valid = TEXT("C:/synthetic/file.cpp");
#else
 const FString Valid = TEXT("/tmp/synthetic/file.cpp");
#endif
 const FString Json = FString::Printf(TEXT("{\"file_path\":\"%s\"}"), *Valid);
 TestEqual(TEXT("Read file path recognized without touching disk"), ExtractNativeToolFilePath(TEXT("read"), Json), Valid);
 TestEqual(TEXT("Edit file path recognized"), ExtractNativeToolFilePath(TEXT("edit"), Json), Valid);
 for (const auto& Kind : {TEXT("execute"), TEXT("search"), TEXT("fetch"), TEXT("")}) TestTrue(TEXT("Other tool kinds never guess files"), ExtractNativeToolFilePath(Kind, Json).IsEmpty());
 for (const auto& Input : {TEXT("{\"path\":\"relative.cpp\"}"), TEXT("{\"path\":\"https://example.test/file\"}"), TEXT("{\"command\":\"C:/test.cpp\"}"), TEXT("{\"file_path\":4}"), TEXT("[1,2]"), TEXT("{")})
  TestTrue(TEXT("Malformed/implicit targets rejected"), ExtractNativeToolFilePath(TEXT("read"), Input).IsEmpty());
 TestTrue(TEXT("Oversized arguments rejected"), ExtractNativeToolFilePath(TEXT("read"), FString::ChrN(16385, ' ')).IsEmpty());
 TestTrue(TEXT("Deep arguments rejected before parsing"), ExtractNativeToolFilePath(TEXT("read"), FString::ChrN(17, '[') + FString::ChrN(17, ']')).IsEmpty());
#if PLATFORM_WINDOWS
 TestTrue(TEXT("Alternate streams rejected"), ExtractNativeToolFilePath(TEXT("read"), TEXT("{\"path\":\"C:/file:stream\"}")).IsEmpty());
 TestTrue(TEXT("Device filename rejected"), ExtractNativeToolFilePath(TEXT("read"), TEXT("{\"path\":\"C:/NUL\"}")).IsEmpty());
 TestTrue(TEXT("Network paths rejected"), ExtractNativeToolFilePath(TEXT("read"), TEXT("{\"path\":\"//server/share/file\"}")).IsEmpty());
#endif
 return true;
}

namespace
{
TSharedPtr<SWidget> FindFileControl(const TSharedRef<SWidget>& Root, FName Tag)
{
 if (Root->GetTag() == Tag) return Root;
 auto* Children = Root->GetChildren();
 for (int32 Index = 0; Index < Children->Num(); ++Index) if (auto Found = FindFileControl(Children->GetChildAt(Index), Tag)) return Found;
 return nullptr;
}
class FFileChipRenderCheck : public IAutomationLatentCommand
{
public:
 FFileChipRenderCheck(FAutomationTestBase* InTest, TSharedRef<SWindow> InWindow, TSharedRef<SWidget> InRow, TSharedRef<int32> InToggles, FTranscriptBlockPtr InBlock)
  : Test(InTest), Window(InWindow), Row(InRow), Toggles(InToggles), Block(InBlock) {}
 bool Update() override
 {
  const double Now = FPlatformTime::Seconds();
  if (Now - Changed < 0.35) return false;
  if (Now - Started > 15) { Test->AddError(TEXT("File preview rendering timed out")); return Finish(); }
  if (Phase == 0)
  {
   auto Chip = FindFileControl(Row, TEXT("NativeChat.ToolFile")); auto Disclosure = FindFileControl(Row, TEXT("NativeChat.Tool"));
   if (!Test->TestTrue(TEXT("Separate file and disclosure controls exist"), Chip.IsValid() && Disclosure.IsValid())) return Finish();
   Test->TestTrue(TEXT("File chip has rendered geometry"), Chip->GetCachedGeometry().GetLocalSize().X > 0);
   StaticCastSharedPtr<SButton>(Chip)->SimulateClick(); Test->TestEqual(TEXT("No file target retains expansion action"), *Toggles, 1);
   Path = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / TEXT("Automation") / (FGuid::NewGuid().ToString() + TEXT("-preview-render.txt")));
   IFileManager::Get().MakeDirectory(*FPaths::GetPath(Path), true);
   FString Source;
   while (Source.Len() < NativeFilePreviewByteLimit) Source += TEXT("Synthetic read-only file preview: line content stays selectable and the mouse wheel scrolls the outer list.\n");
   if (!Test->TestTrue(TEXT("Write isolated rendered fixture"), FFileHelper::SaveStringToFile(Source, *Path, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM))) return Finish();
   Block->Presentation->FilePath = Path;
   StaticCastSharedPtr<SButton>(Chip)->SimulateClick();
   Test->TestEqual(TEXT("File action does not toggle details"), *Toggles, 1);
   const auto Open = GetNativeFilePreviewWindowsForTest();
   if (!Test->TestEqual(TEXT("File action opens one native modeless window"), Open.Num(), 1)) return Finish();
   Preview = Open[0];
   StaticCastSharedPtr<SButton>(Disclosure)->SimulateClick(); Test->TestEqual(TEXT("Disclosure remains independent"), *Toggles, 2);
   Phase = 1; Changed = Now; return false;
  }
  const auto Content = Preview->GetContent();
  const auto Text = FindFileControl(Content, TEXT("NativeChat.FileText"));
  if (!Text) return false;
  if (Phase == 1)
  {
   Scale = FSlateApplication::Get().GetApplicationScale() * Preview->GetDPIScaleFactor();
   Preview->Resize(FVector2D(320, 480) * Scale); Phase = 2; Changed = Now; return false;
  }
  const FVector2D Target(Phase == 2 ? 320 : 660, 480);
  const FVector2D Actual = Content->GetCachedGeometry().GetLocalSize();
  if (!Actual.Equals(Target, 4.0) && !Adjusted)
  {
   Preview->Resize(Preview->GetSizeInScreen() + (Target - Actual) * Scale);
   Adjusted = true; Changed = Now; return false;
  }
  Test->TestTrue(TEXT("Preview reaches requested logical viewport size"), Actual.Equals(Target, 4.0));
  auto ListWidget = FindFileControl(Content, TEXT("NativeChat.FileList"));
  if (Test->TestTrue(TEXT("Preview text and virtualized list are present"), Text.IsValid() && ListWidget.IsValid()))
  {
   auto List = StaticCastSharedPtr<SListView<TSharedPtr<FString>>>(ListWidget);
   TFunction<int32(const TSharedRef<SWidget>&)> CountText = [&](const TSharedRef<SWidget>& Widget)
   { int32 Count = Widget->GetTag() == TEXT("NativeChat.FileText") ? 1 : 0; auto* Children = Widget->GetChildren(); for (int32 I = 0; I < Children->Num(); ++I) Count += CountText(Children->GetChildAt(I)); return Count; };
   const int32 Count = CountText(Content);
   Test->TestTrue(TEXT("128KiB preview only realizes visible text chunks"), Count > 0 && Count < 32);
   Test->TestTrue(TEXT("Explicit wrapping stays within the viewport"), Text->GetCachedGeometry().GetLocalSize().X <= List->GetCachedGeometry().GetLocalSize().X + 1);
   const FVector2D Position = Text->GetCachedGeometry().GetAbsolutePosition();
   const FPointerEvent Wheel(0, Position, Position, TSet<FKey>(), FKey(), -2.0f, FModifierKeysState());
   Test->TestFalse(TEXT("Read-only text forwards wheel to its parent"), Text->OnMouseWheel(Text->GetCachedGeometry(), Wheel).IsEventHandled());
   Test->TestTrue(TEXT("Virtualized parent handles scrolling"), List->OnMouseWheel(List->GetCachedGeometry(), Wheel).IsEventHandled());
  }
  TArray<FColor> Pixels; FIntVector Size;
  if (Test->TestTrue(TEXT("Capture rendered local file preview"), FSlateApplication::Get().TakeScreenshot(Content, Pixels, Size)) && !Pixels.IsEmpty())
  {
   const FString ImagePath = FPaths::ProjectSavedDir() / TEXT("NativeChat") / (Phase == 2 ? TEXT("file-preview320.png") : TEXT("file-preview660.png"));
   IFileManager::Get().MakeDirectory(*FPaths::GetPath(ImagePath), true);
   Test->TestTrue(TEXT("Save rendered preview capture"), FImageUtils::SaveImageByExtension(*ImagePath, FImageView(Pixels.GetData(), Size.X, Size.Y)));
  }
  if (Phase == 2) { Phase = 3; Adjusted = false; Preview->Resize(FVector2D(660, 480) * Scale); Changed = Now; return false; }
  return Finish();
 }
private:
 bool Finish()
 {
  ShutdownNativeFilePreviews(); Test->TestTrue(TEXT("Closing preview detaches owned windows"), GetNativeFilePreviewWindowsForTest().IsEmpty());
  if (Preview) Test->TestTrue(TEXT("Retained window owns no module widget after shutdown"), Preview->GetContent() == SNullWidget::NullWidget);
  FSlateApplication::Get().RequestDestroyWindow(Window);
  if (!Path.IsEmpty()) IFileManager::Get().Delete(*Path);
  return true;
 }
 FAutomationTestBase* Test; TSharedRef<SWindow> Window; TSharedRef<SWidget> Row; TSharedRef<int32> Toggles; FTranscriptBlockPtr Block;
 TSharedPtr<SWindow> Preview; FString Path;
 int32 Phase = 0; bool Adjusted = false; float Scale = 1;
 double Started = FPlatformTime::Seconds(), Changed = Started;
};
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeFileChipRenderingTest, "NeoStack.NativeChat.Files.ChipRendering", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)
bool FNativeFileChipRenderingTest::RunTest(const FString&)
{
	if (!NeoStackNativeChat::RequireNativeChatRendering(*this)) return false;
 if (!TestTrue(TEXT("Slate is initialized"), FSlateApplication::IsInitialized())) return false;
 if (!TestTrue(TEXT("Fixture does not close unrelated previews"), GetNativeFilePreviewWindowsForTest().IsEmpty())) return false;
 auto Block = MakeShared<FTranscriptBlock>(); Block->Presentation = MakeShared<FTranscriptRowPresentation>();
 Block->Presentation->Kind = ETranscriptRowKind::Tool; Block->Presentation->Title = FText::FromString(TEXT("Read")); Block->Presentation->Label = FText::FromString(TEXT("synthetic file"));
 const auto Toggles = MakeShared<int32>(0);
 auto Row = MakeActivityRow(Block, FOnClicked::CreateLambda([Toggles] { ++*Toggles; return FReply::Handled(); }));
 auto Window = SNew(SWindow).Title(FText::FromString(TEXT("File chip routing fixture"))).ClientSize(FVector2D(420, 140))[Row];
 FSlateApplication::Get().AddWindow(Window);
 ADD_LATENT_AUTOMATION_COMMAND(FFileChipRenderCheck(this, Window, Row, Toggles, Block));
 return true;
}
}
#endif
