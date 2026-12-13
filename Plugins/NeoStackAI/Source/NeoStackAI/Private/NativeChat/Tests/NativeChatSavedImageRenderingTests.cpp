// Copyright 2026 Betide Studio. All Rights Reserved.
#if WITH_DEV_AUTOMATION_TESTS
#include "NativeChat/Tests/NativeChatRenderingRequirements.h"
#include "NativeChat/NativeChatImagePreview.h"
#include "NativeChat/NativeChatPreview.h"
#include "ACPSessionManager.h"
#include "Chat/ChatStore.h"
#include "IImageWrapperModule.h"
#include "ImageCore.h"
#include "ImageUtils.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "HAL/FileManager.h"
#include "Modules/ModuleManager.h"
#include "Framework/Application/SlateApplication.h"
#include "Widgets/Input/SComboButton.h"
#include "Widgets/Text/SMultiLineEditableText.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/SNullWidget.h"
#include "Widgets/SWindow.h"

namespace NeoStackNativeChat
{
namespace
{
TSharedPtr<SWidget> FindSavedImageWidget(const TSharedRef<SWidget>& Root, FName Tag, const TCHAR* Type = nullptr)
{
 // Activity headers also own a collapsed, empty Images combo. Only an action
 // reachable through visible ancestors is a candidate for user interaction.
 if (!Root->GetVisibility().IsVisible()) return nullptr;
 if ((!Tag.IsNone() && Root->GetTag() == Tag) || (Type && Root->GetTypeAsString() == Type)) return Root;
 auto* Children = Root->GetChildren();
 for (int32 I = 0; I < Children->Num(); ++I)
  if (auto Found = FindSavedImageWidget(Children->GetChildAt(I), Tag, Type)) return Found;
 return nullptr;
}
bool HasSavedImageText(const TSharedRef<SWidget>& Root, const FString& Needle)
{
 if (Root->GetTypeAsString() == TEXT("STextBlock") && StaticCastSharedRef<STextBlock>(Root)->GetText().ToString().Contains(Needle)) return true;
 auto* Children = Root->GetChildren();
 for (int32 I = 0; I < Children->Num(); ++I) if (HasSavedImageText(Children->GetChildAt(I), Needle)) return true;
 return false;
}
TSharedPtr<SWidget> FindSavedImageMenuEntry(const TSharedRef<SWidget>& Root)
{
 // UE5.8 SMenuEntryBlock constructs SMenuEntryButton, derived from SButton.
 if (Root->GetTypeAsString() == TEXT("SMenuEntryButton") && HasSavedImageText(Root, TEXT("View image 1"))) return Root;
 auto* Children = Root->GetChildren();
 for (int32 I = 0; I < Children->Num(); ++I)
  if (auto Found = FindSavedImageMenuEntry(Children->GetChildAt(I))) return Found;
 return nullptr;
}
void PressSavedImageButton(const TSharedRef<SWidget>& Button)
{
 FSlateApplication::Get().SetKeyboardFocus(Button);
 FSlateApplication::Get().ProcessKeyDownEvent(FKeyEvent(EKeys::SpaceBar, FModifierKeysState(), 0, false, 0, 0));
 FSlateApplication::Get().ProcessKeyUpEvent(FKeyEvent(EKeys::SpaceBar, FModifierKeysState(), 0, false, 0, 0));
}

class FNativeSavedImageRenderingCheck final : public IAutomationLatentCommand
{
public:
 explicit FNativeSavedImageRenderingCheck(FAutomationTestBase* InTest, bool InMessageImages = false) : Test(InTest), bMessageImages(InMessageImages)
 {
  PreviousFocus = FSlateApplication::Get().GetKeyboardFocusedWidget();
  SessionId = FGuid::NewGuid().ToString(EGuidFormats::Digits);
  Base = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / TEXT("NeoStackAI/ChatImages"));
  Directory = FPaths::ConvertRelativePathToFull(FNeoStackChatStore::ImageDirectory(SessionId));
  bOwnsDirectory = !IFileManager::Get().DirectoryExists(*Directory) && IFileManager::Get().MakeDirectory(*Directory, true);
  FirstName = FGuid::NewGuid().ToString(EGuidFormats::Digits) + TEXT(".png");
  SecondName = FGuid::NewGuid().ToString(EGuidFormats::Digits) + TEXT(".png");
  bSeeded = bOwnsDirectory && WriteImage(FirstName, 32, 16, FirstBytes) && WriteImage(SecondName, 12, 8, SecondBytes);
  Page = CreateStoredHistoryForTest(SessionId);
  Window = SNew(SWindow).Title(FText::FromString(TEXT("Saved image browsing test"))).ClientSize(FVector2D(760, 640))[Page.ToSharedRef()];
  FSlateApplication::Get().AddWindow(Window.ToSharedRef());
  QueueStoredHistoryForTest(Page.ToSharedRef(), MakePage(FirstName));
 }
 ~FNativeSavedImageRenderingCheck() { Cleanup(); }
 bool Update() override
 {
  const double Now = FPlatformTime::Seconds();
  if (ReportedStep != Step)
  { ReportedStep = Step; Test->AddInfo(FString::Printf(TEXT("Saved image rendering step %d: %s"), Step, StepName())); }
  if (Now - Started > 25) return Fail(TEXT("Saved image menu/rendering exceeded its finite deadline."));
  if (!bSeeded) return Fail(TEXT("Owned saved-image fixture could not be written."));
  if (Now - Changed < 0.15) return false;
  if (Step == 0)
  {
   Waiting = TEXT("stored page adoption and visible composer");
   if (!IsStoredHistorySettledForTest(Page.ToSharedRef())) return false;
   auto Found = FindSavedImageWidget(Page.ToSharedRef(), NAME_None, TEXT("SNativeComposerText")); if (!Found) return false;
   Composer = StaticCastSharedPtr<SMultiLineEditableText>(Found); Composer->SetText(FText::FromString(TEXT("Saved screenshot draft stays unchanged")));
   Test->TestTrue(TEXT("Fixture begins without an active agent session"), !FACPSessionManager::Get().GetActiveSession(SessionId));
   Test->TestEqual(TEXT("Stored page retains sparse first index"), WindowStartForTest(Page.ToSharedRef()), 5);
   const auto Activity = FindSavedImageWidget(Page.ToSharedRef(), TEXT("NativeChat.Activity"));
   if (Activity) PressSavedImageButton(Activity.ToSharedRef());
   Step = 1; Changed = Now; return false;
  }
  if (Step == 1 || Step == 7)
  {
   Waiting = TEXT("visible tool Images combo after Activity disclosure");
   const auto Found = FindSavedImageWidget(Page.ToSharedRef(), bMessageImages ? TEXT("NativeChat.MessageImages") : TEXT("NativeChat.ToolImages"));
   if (!Found)
   {
    if (auto Activity = FindSavedImageWidget(Page.ToSharedRef(), TEXT("NativeChat.Activity"))) PressSavedImageButton(Activity.ToSharedRef());
    Changed = Now; return false;
   }
   Combo = StaticCastSharedPtr<SComboButton>(Found); Combo->SetIsOpen(true);
   Step = Step == 1 ? 2 : 8; Changed = Now; return false;
  }
  if (Step == 2 || Step == 8)
  {
   Waiting = TEXT("Images popup window and View image 1 menu entry");
   const auto Menu = Combo->GetMenuWindow(); if (!Menu) return false;
   auto Entry = FindSavedImageMenuEntry(Menu->GetContent()); if (!Entry) return false;
   if (Step == 2) { OldEntry = Entry; OldMenuContent = Menu->GetContent(); }
   ScrollBefore = ScrollOffsetForTest(Page.ToSharedRef());
   PressSavedImageButton(Entry.ToSharedRef()); Step = Step == 2 ? 3 : 9; Changed = Now; return false;
  }
  if (Step == 3 || Step == 9)
  {
   Waiting = TEXT("one saved-image preview with decoded image geometry");
   const auto PreviewWindows = GetNativeImagePreviewWindowsForTest(); if (PreviewWindows.Num() != 1) return false;
   Preview = PreviewWindows[0]; const auto Found = FindSavedImageWidget(Preview->GetContent(), TEXT("NativeChat.ImagePreview")); if (!Found) return false;
   const FVector2D Size = StaticCastSharedPtr<SImage>(Found)->GetDesiredSize(); if (Size.IsNearlyZero()) return false;
   Test->TestTrue(TEXT("Exact stored image reaches renderer"), Size.Equals(Step == 3 ? FVector2D(32, 16) : FVector2D(12, 8), 0.1));
   Test->TestTrue(TEXT("Preview identifies saved-image provenance"), HasSavedImageText(Preview->GetContent(), TEXT("Saved image")));
   CheckPreservation();
   if (Step == 9)
   {
    // A detached menu from the first chat must not open against another selection.
    ShutdownNativeImagePreviews(); Preview.Reset();
    SwitchStoredHistoryForTest(Page.ToSharedRef(), SessionId + TEXT("-other"));
    InvokeDetachedMenu();
    Test->TestTrue(TEXT("Old chat menu cannot open after switching chats"), GetNativeImagePreviewWindowsForTest().IsEmpty());
    Cleanup(); return true;
   }
   Scale = FSlateApplication::Get().GetApplicationScale() * Preview->GetDPIScaleFactor();
   Preview->Resize(FVector2D(320, 480) * Scale); Step = 4; Changed = Now; return false;
  }
  if (Step == 4 || Step == 5)
  {
   Waiting = TEXT("narrow/wide saved-image preview geometry");
   const FVector2D Target(Step == 4 ? 320 : 660, 480), Actual = Preview->GetContent()->GetCachedGeometry().GetLocalSize();
   if (!Actual.Equals(Target, 4.0) && !bAdjusted)
   { Preview->Resize(FVector2D(Preview->GetSizeInScreen()) + (Target - Actual) * Scale); bAdjusted = true; Changed = Now; return false; }
   Test->TestTrue(TEXT("Saved-image preview fits requested narrow/wide size"), Actual.Equals(Target, 4.0));
   Capture(bMessageImages ? (Step == 4 ? TEXT("message-image-320.png") : TEXT("message-image-660.png")) : (Step == 4 ? TEXT("saved-image-320.png") : TEXT("saved-image-660.png")));
   if (Step == 4) { bAdjusted = false; Preview->Resize(FVector2D(660, 480) * Scale); Step = 5; Changed = Now; return false; }
   ShutdownNativeImagePreviews(); Preview.Reset(); Combo.Reset();
   // Same message GUID and selection lifetime; a new stored page has a different image.
   QueueStoredHistoryForTest(Page.ToSharedRef(), MakePage(bMessageImages ? FString() : SecondName));
   Step = bMessageImages ? 10 : 6; Changed = Now; return false;
  }
  if (Step == 10)
  {
   Waiting = TEXT("assistant image placeholder before sidecar readiness");
   if (!IsStoredHistorySettledForTest(Page.ToSharedRef())) return false;
   const auto Body = FindSavedImageWidget(Page.ToSharedRef(), NAME_None, TEXT("SNativeMessageText"));
   const auto Images = FindSavedImageWidget(Page.ToSharedRef(), TEXT("NativeChat.MessageImages"));
   if (!Body || !Images || Body->GetCachedGeometry().GetLocalSize().IsNearlyZero() || Images->GetCachedGeometry().GetLocalSize().IsNearlyZero()) return false;
   Test->TestTrue(TEXT("Assistant placeholder states image provenance without remote loading"), StaticCastSharedPtr<SMultiLineEditableText>(Body)->GetText().ToString().Contains(TEXT("Recorded image")));
   BeforeBody = RelativeBounds(Body.ToSharedRef()); BeforeImages = RelativeBounds(Images.ToSharedRef());
   BeforeComposer = RelativeBounds(Composer.ToSharedRef()); BeforeReadyScroll = ScrollOffsetForTest(Page.ToSharedRef());
   CaptureAssistantPage(TEXT("assistant-image-before-ready.png"));
   // Same session/message/part/media owner, only the verified stored reference
   // becomes available. CPU coverage exercises the real capture/store producer;
   // this renderer checks its DTO and the existing production menu/decoder.
   QueueStoredHistoryForTest(Page.ToSharedRef(), MakePage(SecondName)); Step = 6; Changed = Now; return false;
  }
  if (Step == 6)
  {
   Waiting = TEXT("replacement stored page adoption before stale-menu check");
   if (!IsStoredHistorySettledForTest(Page.ToSharedRef())) return false;
   if (bMessageImages)
   {
    const auto Body = FindSavedImageWidget(Page.ToSharedRef(), NAME_None, TEXT("SNativeMessageText"));
    const auto Images = FindSavedImageWidget(Page.ToSharedRef(), TEXT("NativeChat.MessageImages"));
    if (!Body || !Images) return false;
    Test->TestTrue(TEXT("Assistant source readiness preserves positive placeholder allocation"), SameBounds(BeforeBody, RelativeBounds(Body.ToSharedRef())));
    Test->TestTrue(TEXT("Assistant source readiness preserves Images control allocation"), SameBounds(BeforeImages, RelativeBounds(Images.ToSharedRef())));
    Test->TestTrue(TEXT("Assistant source readiness preserves draft allocation and scroll"), SameBounds(BeforeComposer, RelativeBounds(Composer.ToSharedRef()))
     && FMath::IsNearlyEqual(BeforeReadyScroll, ScrollOffsetForTest(Page.ToSharedRef()), .01));
    CaptureAssistantPage(TEXT("assistant-image-after-ready.png"));
   }
   InvokeDetachedMenu();
   Test->TestTrue(TEXT("Old image menu rejects replacement of the same stored message"), GetNativeImagePreviewWindowsForTest().IsEmpty());
   Test->TestTrue(TEXT("Old page action explains how to recover"), HasSavedImageText(Page.ToSharedRef(), TEXT("saved page changed")));
   Step = 7; Changed = Now; return false;
  }
  return false;
 }
private:
 bool WriteImage(const FString& Name, int32 Width, int32 Height, TArray<uint8>& Out)
 {
  auto& Module = FModuleManager::LoadModuleChecked<IImageWrapperModule>(TEXT("ImageWrapper"));
  TArray<FColor> Pixels; Pixels.Init(FColor(40, 180, 70, 255), Width * Height);
  TArray64<uint8> Compressed; Module.CompressImage(Compressed, EImageFormat::PNG, FImageView(Pixels.GetData(), Width, Height));
  Out.Append(Compressed.GetData(), static_cast<int32>(Compressed.Num()));
  return !Out.IsEmpty() && FFileHelper::SaveArrayToFile(Out, *(Directory / Name));
 }
 FNeoStackStoredMessagePage MakePage(const FString& Name) const
 {
  FNeoStackStoredMessagePage Result; FNeoStackStoredMessage Prompt, Answer;
  if (bMessageImages)
  {
   // First page is an explicitly represented user image; replacement is an
   // explicit standalone image block, with the same message/part identity.
   Prompt.MessageIndex = 5; Prompt.Message.MessageId = MessageId;
   Prompt.Message.Role = Name == FirstName ? EACPMessageRole::User : EACPMessageRole::Assistant;
   FACPContentBlock Body; Body.Type = Name == FirstName ? EACPContentBlockType::Text : EACPContentBlockType::Image;
   Body.Text = TEXT("Inspect this recorded image without reconnecting.");
   FACPToolResultImage Image; Image.StoredFileName = Name; Image.MimeType = TEXT("image/png");
   if (Name != FirstName) { Image.MediaId = MediaId; Image.bCapturePending = Name.IsEmpty(); }
   Body.ToolResultImages.Add(MoveTemp(Image)); Prompt.Message.ContentBlocks.Add(MoveTemp(Body));
   Result.Messages.Add(MoveTemp(Prompt)); Result.NextBeforeIndex = Result.NextAfterIndex = 5; return Result;
  }
  Prompt.MessageIndex = 5; Prompt.Message.Role = EACPMessageRole::User;
  FACPContentBlock Text; Text.Text = TEXT("Inspect the saved screenshot without reconnecting."); Prompt.Message.ContentBlocks.Add(MoveTemp(Text));
  Answer.MessageIndex = 42; Answer.Message.MessageId = MessageId; Answer.Message.Role = EACPMessageRole::Assistant;
  FACPContentBlock Call; Call.Type = EACPContentBlockType::ToolCall; Call.ToolCallId = TEXT("saved-screenshot"); Call.ToolName = TEXT("Screenshot"); Call.ToolCallStatus = TEXT("completed");
  Answer.Message.ContentBlocks.Add(MoveTemp(Call));
  FACPContentBlock Output; Output.Type = EACPContentBlockType::ToolResult; Output.ToolCallId = TEXT("saved-screenshot"); Output.ToolResultContent = TEXT("Existing screenshot");
  FACPToolResultImage Image; Image.StoredFileName = Name; Image.MimeType = TEXT("image/png"); Output.ToolResultImages.Add(MoveTemp(Image)); Answer.Message.ContentBlocks.Add(MoveTemp(Output));
  Result.Messages.Add(MoveTemp(Prompt)); Result.Messages.Add(MoveTemp(Answer)); Result.NextBeforeIndex = 5; Result.NextAfterIndex = 42; return Result;
 }
 void InvokeDetachedMenu()
 {
  if (!OldEntry) { Test->AddError(TEXT("No retained real menu action available.")); return; }
  // UE5.8 SButton's public key handlers execute its original action even after
  // the menu window detaches; this exercises stale callbacks without a test seam.
  const FKeyEvent Key(EKeys::SpaceBar, FModifierKeysState(), 0, false, 0, 0);
  OldEntry->OnKeyDown(OldEntry->GetCachedGeometry(), Key); OldEntry->OnKeyUp(OldEntry->GetCachedGeometry(), Key);
 }
 FVector4 RelativeBounds(const TSharedRef<SWidget>& Widget) const
 {
  const auto& Geometry = Widget->GetCachedGeometry();
  const FVector2D Position = Page->GetCachedGeometry().AbsoluteToLocal(Geometry.GetAbsolutePosition());
  const FVector2D Size = Geometry.GetLocalSize();
  return FVector4(Position.X, Position.Y, Size.X, Size.Y);
 }
 bool SameBounds(const FVector4& Before, const FVector4& After) const
 {
  return Before.Z > 0 && Before.W > 0 && After.Z > 0 && After.W > 0
   && FMath::IsNearlyEqual(Before.X, After.X, 1.) && FMath::IsNearlyEqual(Before.Y, After.Y, 1.)
   && FMath::IsNearlyEqual(Before.Z, After.Z, 1.) && FMath::IsNearlyEqual(Before.W, After.W, 1.);
 }
 void CaptureAssistantPage(const TCHAR* Name)
 {
  TArray<FColor> Pixels; FIntVector Size;
  if (!Test->TestTrue(TEXT("Capture real assistant placeholder page"), FSlateApplication::Get().TakeScreenshot(Page.ToSharedRef(), Pixels, Size)) || Pixels.IsEmpty()) return;
  const FString Path = FPaths::ProjectSavedDir() / TEXT("NativeChat") / Name;
  IFileManager::Get().MakeDirectory(*FPaths::GetPath(Path), true);
  Test->TestTrue(TEXT("Save assistant readiness geometry capture"), FImageUtils::SaveImageByExtension(*Path, FImageView(Pixels.GetData(), Size.X, Size.Y)));
 }
 void CheckPreservation()
 {
  Test->TestTrue(TEXT("Saved-image inspection does not resume the agent"), !FACPSessionManager::Get().GetActiveSession(SessionId));
  Test->TestEqual(TEXT("Draft survives image preview"), Composer->GetText().ToString(), FString(TEXT("Saved screenshot draft stays unchanged")));
  Test->TestTrue(TEXT("Image inspection preserves transcript scroll"), FMath::IsNearlyEqual(ScrollOffsetForTest(Page.ToSharedRef()), ScrollBefore, 0.01));
  TArray<uint8> Bytes; FFileHelper::LoadFileToArray(Bytes, *(Directory / FirstName)); Test->TestTrue(TEXT("First sidecar remains exact"), Bytes == FirstBytes);
  FFileHelper::LoadFileToArray(Bytes, *(Directory / SecondName)); Test->TestTrue(TEXT("Second sidecar remains exact"), Bytes == SecondBytes);
 }
 void Capture(const TCHAR* Name)
 {
  TArray<FColor> Pixels; FIntVector Size;
  if (!Test->TestTrue(TEXT("Capture real saved-image window"), FSlateApplication::Get().TakeScreenshot(Preview->GetContent(), Pixels, Size)) || Pixels.IsEmpty()) return;
  const bool Painted = Pixels.ContainsByPredicate([](const FColor& Pixel)
  { return FMath::Abs(int32(Pixel.R) - 40) <= 6 && FMath::Abs(int32(Pixel.G) - 180) <= 6 && FMath::Abs(int32(Pixel.B) - 70) <= 6; });
  Test->TestTrue(TEXT("Saved image pixels are actually painted"), Painted);
  const FString Path = FPaths::ProjectSavedDir() / TEXT("NativeChat") / Name;
  IFileManager::Get().MakeDirectory(*FPaths::GetPath(Path), true);
  Test->TestTrue(TEXT("Save narrow/wide acceptance capture"), FImageUtils::SaveImageByExtension(*Path, FImageView(Pixels.GetData(), Size.X, Size.Y)));
 }
 const TCHAR* StepName() const
 {
  static const TCHAR* Names[] = {TEXT("initial stored page"), TEXT("first Images combo"), TEXT("first menu action"),
   TEXT("first saved image"), TEXT("narrow capture"), TEXT("wide capture"), TEXT("replace stored page"),
   TEXT("replacement Images combo"), TEXT("replacement menu action"), TEXT("replacement saved image"), TEXT("assistant placeholder readiness")};
  return Step >= 0 && Step < UE_ARRAY_COUNT(Names) ? Names[Step] : TEXT("unknown");
 }
 void DiagnoseWidget(const TSharedRef<SWidget>& Root, FString& Out, int32& Remaining, int32 Depth = 0)
 {
  if (Remaining-- <= 0 || Depth > 32 || Out.Len() >= 32768) return;
  const FVector2D Size = Root->GetCachedGeometry().GetLocalSize();
  FString Text;
  if (Root->GetTypeAsString() == TEXT("STextBlock")) Text = StaticCastSharedRef<STextBlock>(Root)->GetText().ToString().Left(96).Replace(TEXT("\n"), TEXT(" "));
  Out += FString::Printf(TEXT("%*s%s tag=%s visible=%d enabled=%d size=%.1fx%.1f text=%s\n"),
   Depth, TEXT(""), *Root->GetTypeAsString(), *Root->GetTag().ToString(), Root->GetVisibility().IsVisible(), Root->IsEnabled(), Size.X, Size.Y, *Text);
  auto* Children = Root->GetChildren();
  for (int32 Index = 0; Index < Children->Num() && Remaining > 0 && Out.Len() < 32768; ++Index)
   DiagnoseWidget(Children->GetChildAt(Index), Out, Remaining, Depth + 1);
 }
 void CaptureFailure(const TSharedPtr<SWidget>& Root, const TCHAR* Label)
 {
  if (!Root) return;
  const FString Stem = FPaths::ProjectSavedDir() / TEXT("NativeChat") / FString::Printf(TEXT("saved-image-failure-step-%d-%s"), Step, Label);
  IFileManager::Get().MakeDirectory(*FPaths::GetPath(Stem), true);
  FString Tree; int32 Remaining = 512; DiagnoseWidget(Root.ToSharedRef(), Tree, Remaining);
  FFileHelper::SaveStringToFile(Tree, *(Stem + TEXT(".txt")), FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
  TArray<FColor> Pixels; FIntVector Size;
  const bool Captured = FSlateApplication::Get().TakeScreenshot(Root.ToSharedRef(), Pixels, Size) && !Pixels.IsEmpty()
   && FImageUtils::SaveImageByExtension(*(Stem + TEXT(".png")), FImageView(Pixels.GetData(), Size.X, Size.Y));
  Test->AddInfo(FString::Printf(TEXT("Saved-image failure diagnostics: %s.txt; screenshot=%d"), *Stem, Captured));
 }
 bool Fail(const TCHAR* Error)
 {
  Test->AddError(FString::Printf(TEXT("%s Step %d (%s), waiting for %s; page settled=%d, page failed=%d, preview windows=%d, combo open=%d."),
   Error, Step, StepName(), *Waiting, Page && IsStoredHistorySettledForTest(Page.ToSharedRef()),
   Page && HasStoredHistoryFailureForTest(Page.ToSharedRef()), GetNativeImagePreviewWindowsForTest().Num(), Combo && Combo->IsOpen()));
  CaptureFailure(Page, TEXT("page"));
  if (Combo) if (auto Menu = Combo->GetMenuWindow()) CaptureFailure(Menu->GetContent(), TEXT("menu"));
  if (Preview) CaptureFailure(Preview->GetContent(), TEXT("preview"));
  Cleanup(); return true;
 }
 void Cleanup()
 {
  if (bClosed) return; bClosed = true;
  if (Combo) Combo->SetIsOpen(false); Combo.Reset(); OldEntry.Reset(); OldMenuContent.Reset();
  ShutdownNativeImagePreviews(); Preview.Reset();
  if (Page) ShutdownForTest(Page.ToSharedRef()); Composer.Reset();
  if (Window) { Window->SetContent(SNullWidget::NullWidget); Window->RequestDestroyWindow(); Window.Reset(); }
  Page.Reset();
  if (bOwnsDirectory && FPaths::IsUnderDirectory(Directory, Base) && FPaths::GetCleanFilename(Directory) == SessionId && SessionId.Len() == 32)
   IFileManager::Get().DeleteDirectory(*Directory, false, true);
  if (auto Focus = PreviousFocus.Pin()) if (FSlateApplication::Get().FindWidgetWindow(Focus.ToSharedRef())) FSlateApplication::Get().SetKeyboardFocus(Focus);
 }
 FAutomationTestBase* Test;
 bool bMessageImages = false;
 FString SessionId, Base, Directory, FirstName, SecondName, Waiting;
 FGuid MessageId = FGuid::NewGuid(), MediaId = FGuid::NewGuid(); TArray<uint8> FirstBytes, SecondBytes;
 FVector4 BeforeBody{}, BeforeImages{}, BeforeComposer{}; double BeforeReadyScroll = 0;
 TSharedPtr<SWidget> Page, OldEntry, OldMenuContent; TSharedPtr<SWindow> Window, Preview;
 TSharedPtr<SComboButton> Combo; TSharedPtr<SMultiLineEditableText> Composer; TWeakPtr<SWidget> PreviousFocus;
 double Started = FPlatformTime::Seconds(), Changed = Started, ScrollBefore = 0;
 float Scale = 1; int32 Step = 0, ReportedStep = INDEX_NONE; bool bOwnsDirectory = false, bSeeded = false, bAdjusted = false, bClosed = false;
};
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeSavedImageRenderingTest, "NeoStack.NativeChat.Images.SavedHistoryRendering",
 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)
bool FNativeSavedImageRenderingTest::RunTest(const FString&)
{
	if (!NeoStackNativeChat::RequireNativeChatRendering(*this)) return false;
 if (!TestTrue(TEXT("Slate is initialized"), FSlateApplication::IsInitialized())
  || !TestTrue(TEXT("No unrelated image windows are open"), GetNativeImagePreviewWindowsForTest().IsEmpty())) return false;
 ADD_LATENT_AUTOMATION_COMMAND(FNativeSavedImageRenderingCheck(this)); return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeMessageImageRenderingTest, "NeoStack.NativeChat.Images.MessageIngressRendering",
 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)
bool FNativeMessageImageRenderingTest::RunTest(const FString&)
{
 if (!RequireNativeChatRendering(*this)) return false;
 if (!TestTrue(TEXT("No unrelated image windows are open"), GetNativeImagePreviewWindowsForTest().IsEmpty())) return false;
 ADD_LATENT_AUTOMATION_COMMAND(FNativeSavedImageRenderingCheck(this, true)); return true;
}
}
#endif
