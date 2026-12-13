// Copyright 2026 Betide Studio. All Rights Reserved.
#if WITH_DEV_AUTOMATION_TESTS
#include "NativeChat/NativeChatAgentChoice.h"
#include "NativeChat/NativeChatFirstUse.h"
#include "NativeChat/NativeChatStyle.h"
#include "NativeChat/Tests/NativeChatOnboardingTestSupport.h"
#include "NativeChat/Tests/NativeChatRenderingRequirements.h"
#include "Framework/Application/SlateApplication.h"
#include "Widgets/SWindow.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/SNullWidget.h"
#include "Widgets/Input/SComboBox.h"
#include "Widgets/Layout/SExpandableArea.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformTime.h"
#include "ImageUtils.h"
#include "ImageCore.h"
#include "Misc/AutomationTest.h"
#include "Misc/Paths.h"
namespace
{
class FAgentChoiceRender final:public IAutomationLatentCommand
{
public:
 explicit FAgentChoiceRender(FAutomationTestBase* InTest):Test(InTest)
 {
  using namespace NeoStackNativeChat;
  SavedFocus=FSlateApplication::Get().GetKeyboardFocusedWidget();
  Root=SNew(SBorder).BorderImage(&FNativeChatStyle::Get().Panel).Padding(12);
  Mount(false);
  Window=SNew(SWindow).Title(FText::FromString(TEXT("Native agent choices"))).ClientSize(FVector2D(320,720))[Root.ToSharedRef()];
  FSlateApplication::Get().AddWindow(Window.ToSharedRef(),true);
 }
 ~FAgentChoiceRender() override { Cleanup(); }
 bool Update() override
 {
  using namespace NeoStackNativeChat;
  if (FPlatformTime::Seconds()-Started>25) { Test->AddError(FString::Printf(TEXT("Agent choice render timeout stage %d"),Stage)); Cleanup(); return true; }
  if (GFrameCounter<After) return false;
  switch(Stage)
  {
  case 0: if (!Size(320)) return false; Click(TEXT("NativeChat.FirstUse.Skip")); break;
  case 1: Click(TEXT("NativeChat.FirstUse.NativeRoute")); break;
  case 2: if (!Choice) return false; SelectNativeAgentChoiceForTest(Choice.ToSharedRef(),TEXT("fixture-package")); break;
  case 3:
   if (!MenuCaptured)
   {
    const auto Picker=StaticCastSharedPtr<SComboBox<TSharedPtr<FNativeAgentChoice>>>(OnboardingTests::Find(Front.ToSharedRef(),TEXT("NativeChat.AgentChoice.Picker")));
    if (!MenuOpened) { Picker->SetIsOpen(true,false); MenuOpened=true; After=GFrameCounter+4; return false; }
    const auto Menu=Picker->GetMenuWindow(); if (!Menu) return false;
    TArray<FColor> Pixels; FIntVector Size;
    if (Test->TestTrue(TEXT("Actual dropdown has renderer pixels"),FSlateApplication::Get().TakeScreenshot(Menu.ToSharedRef(),Pixels,Size)&&!Pixels.IsEmpty()))
    {
     const FString Path=FPaths::ProjectSavedDir()/TEXT("Automation/NativeAgentChoiceRendering/menu-320.png"); IFileManager::Get().MakeDirectory(*FPaths::GetPath(Path),true);
     Test->TestTrue(TEXT("Dropdown capture saved"),FImageUtils::SaveImageByExtension(*Path,FImageView(Pixels.GetData(),Size.X,Size.Y)));
    }
    Picker->SetIsOpen(false); MenuCaptured=true; After=GFrameCounter+4; return false;
   }
   Capture(TEXT("normal-320")); Resize(1024); break;
  case 4: if (!Size(1024)) return false; Capture(TEXT("normal-1024")); Click(TEXT("NativeChat.AgentChoice.Start")); break;
  case 5: Test->TestTrue(TEXT("Actual failed action displays inline recovery"),OnboardingTests::Find(Front.ToSharedRef(),TEXT("NativeChat.AgentChoice.Error")).IsValid()); Capture(TEXT("error-1024")); Resize(320); break;
  case 6:
   if (!Size(320)) return false; Capture(TEXT("error-320"));
   StaticCastSharedPtr<SExpandableArea>(OnboardingTests::Find(Front.ToSharedRef(),TEXT("NativeChat.AgentChoice.Details")))->SetExpanded(true); Stage=20; break;
  case 21: Capture(TEXT("error-details-320")); Mount(true); Stage=6; break;
  case 7: Click(TEXT("NativeChat.FirstUse.Skip")); break;
  case 8: Click(TEXT("NativeChat.FirstUse.NativeRoute")); break;
  case 9: Test->TestTrue(TEXT("Unavailable choices use concise shared status"),OnboardingTests::Find(Front.ToSharedRef(),TEXT("NativeChat.AgentChoice.Empty")).IsValid()); Capture(TEXT("unavailable-320")); Test->TestFalse(TEXT("No implicit preparation when no choices exist"),OnboardingTests::Button(Front.ToSharedRef(),TEXT("NativeChat.AgentChoice.Start"))->IsEnabled()); Resize(1024); break;
  case 10: if (!Size(1024)) return false; Capture(TEXT("unavailable-1024")); Cleanup(); return true;
  }
  ++Stage; After=GFrameCounter+4; return false;
 }
private:
 void Mount(bool Empty)
 {
  using namespace NeoStackNativeChat;
  if (Front) ShutdownNativeChatFirstUse(Front.ToSharedRef());
  FNativeOnboardingActions A; A.InstallationsForTest=TArray<NeoStackClientReadiness::FSnapshot>{};
  Front=BuildNativeChatFirstUse(true,520.f,[](TAttribute<bool>)->TSharedRef<SWidget>{return SNullWidget::NullWidget;},FSimpleDelegate(),CreateNativeOnboardingJourney(OnboardingTests::Key()),A,
   [this,Empty](TAttribute<bool> Current,TAttribute<float> Width)->TSharedRef<SWidget>
   {
    TArray<FNativeAgentChoice> Rows;
    if (!Empty) Rows.Add({TEXT("Example agent"),TEXT("fixture-package"),FText::FromString(TEXT("A supported catalog agent prepared automatically for Unreal.")),true});
    Choice=BuildNativeAgentChoice(MoveTemp(Rows),[](const FNativeAgentChoice&,FString& Error){Error=TEXT("Fixture installation failed; no real install was attempted.");return false;},Current,Width);
    return Choice.ToSharedRef();
   });
  Root->SetContent(Front.ToSharedRef());
 }
 void Click(FName Tag) { using namespace NeoStackNativeChat; const auto B=OnboardingTests::Button(Front.ToSharedRef(),Tag); if (Test->TestTrue(TEXT("Current production action is present"),B.IsValid())) B->SimulateClick(); }
 void Resize(float Width) { Window->Resize(Window->GetClientSizeInScreen()+(FVector2D(Width,720)-Root->GetCachedGeometry().GetLocalSize())*Window->GetDPIScaleFactor()*FSlateApplication::Get().GetApplicationScale()); }
 bool Size(float Width) { if (Root->GetCachedGeometry().GetLocalSize().Equals(FVector2D(Width,720),3)) return true; Resize(Width); return false; }
 void Capture(const TCHAR* Name)
 {
  using namespace NeoStackNativeChat;
  Test->TestFalse(TEXT("On-page form replaces nested first-use menu"),OnboardingTests::Find(Front.ToSharedRef(),TEXT("NativeChat.FirstUse.Native")).IsValid());
  for (FName Tag:{FName(TEXT("NativeChat.AgentChoice.Start")),FName(TEXT("NativeChat.AgentChoice.Picker"))})
  {
   const auto W=OnboardingTests::Find(Front.ToSharedRef(),Tag); if (!Test->TestTrue(TEXT("Current control exists"),W.IsValid())) continue;
   const auto& G=W->GetCachedGeometry(); const auto& V=Root->GetCachedGeometry();
   const auto A=V.AbsoluteToLocal(G.LocalToAbsolute(FVector2D::ZeroVector)),B=V.AbsoluteToLocal(G.LocalToAbsolute(G.GetLocalSize()));
   Test->TestTrue(TEXT("Control fits visible narrow/wide viewport"),A.X>=0 && B.X<=V.GetLocalSize().X+1 && A.Y>=0 && B.Y<=V.GetLocalSize().Y+1);
  }
  const auto Column=OnboardingTests::Find(Front.ToSharedRef(),TEXT("NativeChat.Design.ContentColumn"));
  const auto Back=OnboardingTests::Button(Front.ToSharedRef(),TEXT("NativeChat.FirstUse.Back"));
  const auto Primary=OnboardingTests::Button(Front.ToSharedRef(),TEXT("NativeChat.AgentChoice.Start"));
  if (Test->TestTrue(TEXT("Chooser uses shared bounded column"),Column.IsValid()))
  {
   const auto& V=Root->GetCachedGeometry(); const auto& G=Column->GetCachedGeometry();
   const auto Position=V.AbsoluteToLocal(G.LocalToAbsolute(FVector2D::ZeroVector));
   Test->TestTrue(TEXT("Native chooser retains shared top whitespace and 420 maximum width"),Position.Y>=V.GetLocalSize().Y*.15f && G.GetLocalSize().X<=420.5f);
  }
  if (Back && Primary) Test->TestTrue(TEXT("Back follows the primary action"),Back->GetCachedGeometry().GetAbsolutePosition().Y>Primary->GetCachedGeometry().GetAbsolutePosition().Y);
  TArray<FColor> Pixels; FIntVector Size;
  if (!Test->TestTrue(TEXT("Real native renderer capture"),FSlateApplication::Get().TakeScreenshot(Root.ToSharedRef(),Pixels,Size)&&!Pixels.IsEmpty())) return;
  const FString Path=FPaths::ProjectSavedDir()/TEXT("Automation/NativeAgentChoiceRendering")/(FString(Name)+TEXT(".png"));
  IFileManager::Get().MakeDirectory(*FPaths::GetPath(Path),true);
  Test->TestTrue(TEXT("Capture saved"),FImageUtils::SaveImageByExtension(*Path,FImageView(Pixels.GetData(),Size.X,Size.Y)));
 }
 void Cleanup()
 {
  using namespace NeoStackNativeChat;
  if (Cleaned) return; Cleaned=true; if (Front) ShutdownNativeChatFirstUse(Front.ToSharedRef());
  if (Window) { Window->SetContent(SNullWidget::NullWidget); FSlateApplication::Get().RequestDestroyWindow(Window.ToSharedRef()); }
  Front.Reset(); Choice.Reset(); Root.Reset(); Window.Reset(); if (auto Focus=SavedFocus.Pin()) FSlateApplication::Get().SetKeyboardFocus(Focus);
 }
 FAutomationTestBase* Test; TSharedPtr<SBorder> Root; TSharedPtr<SWidget> Front,Choice; TSharedPtr<SWindow> Window; TWeakPtr<SWidget> SavedFocus;
 double Started=FPlatformTime::Seconds(); uint64 After=GFrameCounter+4; int32 Stage=0; bool Cleaned=false,MenuOpened=false,MenuCaptured=false;
};
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeAgentChoiceRendering,"NeoStack.NativeChat.FirstUse.AgentChoiceRendering",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter|EAutomationTestFlags::NonNullRHI)
bool FNativeAgentChoiceRendering::RunTest(const FString&)
{ using namespace NeoStackNativeChat; if (!RequireNativeChatRendering(*this)) return false; ADD_LATENT_AUTOMATION_COMMAND(FAgentChoiceRender(this)); return true; }
#endif
