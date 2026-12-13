// Copyright 2026 Betide Studio. All Rights Reserved.
#include "NativeChat/Tests/NativeChatRenderingRequirements.h"
#if WITH_DEV_AUTOMATION_TESTS
#include "NativeChat/NativeChatImageSaveStatus.h"
#include "NativeChat/NativeChatStyle.h"
#include "AgentRuntime/PromptImageCapture.h"
#include "AgentRuntime/PromptPresentation.h"
#include "Chat/ChatStore.h"
#include "Framework/Application/SlateApplication.h"
#include "HAL/FileManager.h"
#include "ImageCore.h"
#include "ImageUtils.h"
#include "InputCoreTypes.h"
#include "Misc/AutomationTest.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SDPIScaler.h"
#include "Widgets/SNullWidget.h"
#include "Widgets/SWindow.h"
#include "Widgets/Text/STextBlock.h"

namespace NeoStackNativeChat::ImageSaveTests
{
TSharedPtr<SWidget> Find(const TSharedRef<SWidget>& Widget, FName Tag)
{
 if (Widget->GetTag() == Tag) return Widget;
 if (auto* Children = Widget->GetChildren()) for (int32 Index = 0; Index < Children->Num(); ++Index)
  if (auto Match = Find(Children->GetChildAt(Index), Tag)) return Match;
 return {};
}
class FRendering final : public IAutomationLatentCommand
{
public:
 FRendering(FAutomationTestBase* InTest, TSharedRef<FACPSessionManager, ESPMode::ThreadSafe> InManager,
  FACPToolImageReadToken InIdentity, TSharedRef<int32> InCalls)
  : Test(InTest), Manager(InManager), Identity(MoveTemp(InIdentity)), Calls(InCalls)
 {
  SavedFocus = FSlateApplication::Get().GetKeyboardFocusedWidget();
  SAssignNew(Panel, SNativeImageSaveStatus).Manager(&Manager.Get()).Identity(Identity);
  Root = SNew(SDPIScaler).DPIScale(1.25f)
   [SNew(SBorder).BorderImage(&FNativeChatStyle::Get().Panel).Padding(12)[Panel.ToSharedRef()]];
  Window = SNew(SWindow).Title(FText::FromString(TEXT("Owned image save recovery fixture")))
   .ClientSize(FVector2D(420, 260)).SupportsMaximize(false).SupportsMinimize(false)[Root.ToSharedRef()];
  FSlateApplication::Get().AddWindow(Window.ToSharedRef(), true);
 }
 ~FRendering() { Cleanup(); }
 bool Update() override
 {
  if (FPlatformTime::Seconds() - Started > 15) { Test->AddError(TEXT("Image save recovery fixture timed out.")); return Finish(); }
  if (GFrameCounter < SettleAfter) return false;
  const auto Button = StaticCastSharedPtr<SButton>(Find(Panel.ToSharedRef(), "NativeChat.ImageSaveRetry"));
  const auto Label = StaticCastSharedPtr<STextBlock>(Find(Panel.ToSharedRef(), "NativeChat.ImageSaveStatus"));
  if (!Button || !Label || (Stage < 2 && Button->GetCachedGeometry().GetLocalSize().X <= 0)) return false;
  switch (Stage)
  {
  case 0:
  {
   Test->TestEqual(TEXT("Opening save status never enqueues work"), *Calls, 0);
   Test->TestTrue(TEXT("Failed save explains original remains available"), Label->GetText().ToString().Contains(TEXT("could not be saved")) && Button->IsEnabled());
   if (!Bounds(Label.ToSharedRef()) || !Bounds(Button.ToSharedRef())) return Finish();
   FSlateApplication::Get().SetKeyboardFocus(Button);
   if (!Test->TestTrue(TEXT("Save action receives real keyboard focus"), FSlateApplication::Get().GetKeyboardFocusedWidget() == Button)) return Finish();
   const FKeyEvent Enter(EKeys::Enter, FModifierKeysState(), 0, false, 0, 0);
   const bool Down = FSlateApplication::Get().ProcessKeyDownEvent(Enter), Up = FSlateApplication::Get().ProcessKeyUpEvent(Enter);
   Test->TestTrue(TEXT("Enter activates the real retry handler"), Down && Up);
   Test->TestEqual(TEXT("One explicit click reaches manager admission once"), *Calls, 1);
   break;
  }
  case 1:
  {
   Test->TestTrue(TEXT("Capacity refusal is actionable and does not pretend success"), Label->GetText().ToString().Contains(TEXT("busy")) && Button->IsEnabled());
   Test->TestEqual(TEXT("View refresh does not automatically retry"), *Calls, 1);
   if (!Bounds(Label.ToSharedRef()) || !Bounds(Button.ToSharedRef())) return Finish();
   Capture(); Retained = Button;
   FACPChatMessage Copy;
   if (!Test->TestTrue(TEXT("Read exact fixture message for nonappend retirement"), Manager->TryGetSessionMessage(Identity.SessionId, Identity.MessageIndex, Copy))) return Finish();
   Manager->UpdateMessage(Identity.SessionId, Identity.MessageIndex, Copy);
   // A storage-less fixture manager never persists (PersistMessageDelta returns
   // early for it), so the stage proves the non-append update landed on the
   // session it owns; the stale-handler refusal below is what this stage tests.
   FACPChatMessage Persisted;
   Test->TestTrue(TEXT("Actual non-append update lands on the owned fixture session"),
    Manager->TryGetSessionMessage(Identity.SessionId, Identity.MessageIndex, Persisted) && Persisted.MessageId == Copy.MessageId);
   // Even before its deferred visual refresh, the retained handler must be
   // refused by the manager's generation check.
   Retained->SimulateClick();
   Test->TestEqual(TEXT("Retained stale action cannot enqueue old image ownership"), *Calls, 1);
   Manager->FlushMessageChangesForTest();
   break;
  }
  case 2:
   Test->TestTrue(TEXT("Changed identity shows useful stale status"), Label->GetText().ToString().Contains(TEXT("changed")));
   Test->TestFalse(TEXT("Stale image cannot offer a save retry"), Button->IsEnabled());
   Panel->Stop(); Retained->SimulateClick();
   Test->TestEqual(TEXT("Stopped retained control cannot reach the manager"), *Calls, 1);
   return Finish();
  }
  ++Stage; SettleAfter = GFrameCounter + 2; return false;
 }
private:
 bool Bounds(const TSharedRef<SWidget>& Widget)
 {
  const auto& Outer = Panel->GetCachedGeometry(); const auto& Inner = Widget->GetCachedGeometry();
  const auto Min = Outer.AbsoluteToLocal(Inner.LocalToAbsolute(FVector2D::ZeroVector));
  const auto Max = Outer.AbsoluteToLocal(Inner.LocalToAbsolute(Inner.GetLocalSize()));
  return Test->TestTrue(TEXT("Recovery copy and action fit the narrow DPI panel"), Min.X >= -1 && Min.Y >= -1
   && Max.X <= Outer.GetLocalSize().X + 1 && Max.Y <= Outer.GetLocalSize().Y + 1);
 }
 void Capture()
 {
  TArray<FColor> Pixels; FIntVector Size;
  if (!Test->TestTrue(TEXT("Recovery capture contains real renderer pixels"), FSlateApplication::Get().TakeScreenshot(Root.ToSharedRef(), Pixels, Size)
   && Size.X > 0 && Size.Y > 0 && !Pixels.IsEmpty())) return;
  const FString Path = FPaths::ProjectSavedDir() / TEXT("Automation/NativeImageSaveRendering/image-save-busy-420-dpi125.png");
  IFileManager::Get().MakeDirectory(*FPaths::GetPath(Path), true);
  Test->TestTrue(TEXT("Owned recovery capture written"), FImageUtils::SaveImageByExtension(*Path, FImageView(Pixels.GetData(), Size.X, Size.Y)));
 }
 bool Finish() { Cleanup(); return true; }
 void Cleanup()
 {
  if (bCleaned) return; bCleaned = true;
  if (Panel) Panel->Stop();
  if (FSlateApplication::IsInitialized()) FSlateApplication::Get().ClearKeyboardFocus(EFocusCause::Cleared);
  if (Window) Window->SetContent(SNullWidget::NullWidget);
  Retained.Reset(); Panel.Reset(); Root.Reset();
  Test->TestTrue(TEXT("Retire only the uniquely owned fixture session"), FNeoStackChatStore::Get().MarkSessionDeleted(Identity.SessionId));
  if (Window && FSlateApplication::IsInitialized()) FSlateApplication::Get().RequestDestroyWindow(Window.ToSharedRef());
  Window.Reset();
  if (FSlateApplication::IsInitialized()) if (auto Focus = SavedFocus.Pin()) FSlateApplication::Get().SetKeyboardFocus(Focus);
 }
 FAutomationTestBase* Test;
 TSharedRef<FACPSessionManager, ESPMode::ThreadSafe> Manager;
 FACPToolImageReadToken Identity;
 TSharedRef<int32> Calls;
 TSharedPtr<SNativeImageSaveStatus> Panel;
 TSharedPtr<SWidget> Root;
 TSharedPtr<SWindow> Window;
 TSharedPtr<SButton> Retained;
 TWeakPtr<SWidget> SavedFocus;
 double Started = FPlatformTime::Seconds();
 uint64 SettleAfter = GFrameCounter + 2;
 int32 Stage = 0;
 bool bCleaned = false;
};
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeChatUserImageSaveRenderingTest, "NeoStack.NativeChat.Images.SaveRecoveryRendering",
 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)
bool FNativeChatUserImageSaveRenderingTest::RunTest(const FString&)
{
 if (!NeoStackNativeChat::RequireNativeChatRendering(*this)) return false;
 const auto Manager = FACPSessionManager::CreateWithoutStorageForTest();
 const auto Calls = MakeShared<int32>(0);
 Manager->ImagePersistenceQueueForTest = [Calls](const FString&, int32, const FGuid&, const FACPToolResultImage&, EACPUserImageSaveState* State)
 { ++*Calls; *State = EACPUserImageSaveState::Busy; return TSharedPtr<FACPImageSidecarPublication, ESPMode::ThreadSafe>(); };
 FACPAgentPrompt Prompt; Prompt.Text = TEXT("Remember this image.");
 FACPContextAttachment Attachment; Attachment.Type = EACPAttachmentType::ImageAsset;
 Attachment.ImageAttachment.ImageBase64 = TEXT("iVBORw0KGgo="); Attachment.ImageAttachment.MimeType = TEXT("image/png");
 Attachment.ImageAttachment.DisplayName = TEXT("owned.png"); Attachment.ImageAttachment.Path = TEXT("/never-read/owned.png");
 Prompt.Attachments.Add(MoveTemp(Attachment)); FString Error;
 Prompt.Presentation = NeoStackPromptPresentation::Capture(Prompt, Prompt.Text, {}, false, Error);
 if (!TestTrue(TEXT("Capture owned prompt identity without submitting it"), Prompt.Presentation.IsValid())) return false;
 FACPChatMessage Message; Message.MessageId = Prompt.Presentation->MessageId; Message.Role = EACPMessageRole::User;
 Message.PromptPresentation = Prompt.Presentation;
 FACPContentBlock Part; Part.Type = EACPContentBlockType::Text; Part.Text = Prompt.Text;
 Part.ToolResultImages = NeoStackPromptImages::TakeAcceptedImages(Prompt);
 if (!TestTrue(TEXT("Capture retained original reference for metadata-only UI"), Part.ToolResultImages.Num() == 1 && Part.ToolResultImages[0].CapturedBase64.IsValid())) return false;
 Part.ToolResultImages[0].SaveState = EACPUserImageSaveState::Failed; Message.ContentBlocks.Add(MoveTemp(Part));
 const FGuid MessageId = Message.MessageId; TArray<FACPChatMessage> Messages; Messages.Add(MoveTemp(Message));
 const FString SessionId = TEXT("image-save-fixture-") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
 if (!TestTrue(TEXT("Seed only isolated manager fixture"), Manager->SeedSessionForTest(SessionId, MoveTemp(Messages)))) return false;
 // The fixture intentionally exercises real UpdateMessage persistence below.
 // Seed its exact foreign-key parent; never replace the global store or suppress
 // its errors. The latent owner retires only this GUID-named fixture session.
 const auto* Session = Manager->GetActiveSession(SessionId);
 if (!TestTrue(TEXT("Seed owned parent before the actual persisted update"), Session
  && FNeoStackChatStore::Get().UpsertSession(Session->Metadata))) return false;
 bool bTransferred = false;
 ON_SCOPE_EXIT { if (!bTransferred) TestTrue(TEXT("Retire fixture session after failed setup"), FNeoStackChatStore::Get().MarkSessionDeleted(SessionId)); };
 FACPUserImageSaveSnapshot State;
 if (!TestTrue(TEXT("Obtain actual canonical save identity"), Manager->BeginUserImageSaveRead(SessionId, 0, MessageId, 0, 0, State))) return false;
 ADD_LATENT_AUTOMATION_COMMAND(NeoStackNativeChat::ImageSaveTests::FRendering(this, Manager, State.Identity, Calls));
 bTransferred = true; return true;
}
#endif
