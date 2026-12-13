// Copyright 2026 Betide Studio. All Rights Reserved.
#if WITH_DEV_AUTOMATION_TESTS
#include "NativeChat/NativeChatDesign.h"
#include "NativeChat/Tests/NativeChatRenderingRequirements.h"
#include "Framework/Application/SlateApplication.h"
#include "HAL/FileManager.h"
#include "ImageCore.h"
#include "ImageUtils.h"
#include "Misc/AutomationTest.h"
#include "Misc/Paths.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/SNullWidget.h"
#include "Widgets/SWindow.h"
#include "Widgets/Text/STextBlock.h"
namespace NeoStackNativeChat
{
class FActionGroupRender final : public IAutomationLatentCommand
{
public:
 explicit FActionGroupRender(FAutomationTestBase* InTest):Test(InTest)
 {
  SavedFocus=FSlateApplication::Get().GetKeyboardFocusedWidget();
  FNativeDesignAction A; A.Label=FText::FromString(TEXT("Refresh")); A.Icon=ENativeDesignIcon::Search;
  First=MakeNativeDesignAction(A); A.Label=FText::FromString(TEXT("Client docs")); A.Icon=ENativeDesignIcon::None;
  Second=MakeNativeDesignAction(A);
  Root=SNew(SBorder).BorderImage(&FNativeChatStyle::Get().Panel).Padding(8,24).VAlign(VAlign_Top)
   [MakeNativeDesignActionGroup(First.ToSharedRef(),Second.ToSharedRef(),SNullWidget::NullWidget)];
  Window=SNew(SWindow).ClientSize(FVector2D(320,160)).Title(FText::FromString(TEXT("Action group rendering")))[Root.ToSharedRef()];
  FSlateApplication::Get().AddWindow(Window.ToSharedRef(),true);
 }
 ~FActionGroupRender() override { Cleanup(); }
 bool Update() override
 {
  if(FPlatformTime::Seconds()-Started>15){Test->AddError(TEXT("Action group rendering timed out"));Cleanup();return true;}
  if(GFrameCounter<After || !FMath::IsNearlyEqual(Root->GetCachedGeometry().GetLocalSize().X,Stage ? 1024.f:320.f,3.f))return false;
  CheckText(First.ToSharedRef());CheckText(Second.ToSharedRef());
  if(Stage)Test->TestTrue(TEXT("Resize preserves focused action identity"),FSlateApplication::Get().GetKeyboardFocusedWidget()==First);
  const auto& View=Root->GetCachedGeometry(); const auto& One=First->GetCachedGeometry(); const auto& Two=Second->GetCachedGeometry();
  const auto BeginOne=View.AbsoluteToLocal(One.LocalToAbsolute(FVector2D::ZeroVector));
  const auto EndOne=View.AbsoluteToLocal(One.LocalToAbsolute(One.GetLocalSize()));
  const auto BeginTwo=View.AbsoluteToLocal(Two.LocalToAbsolute(FVector2D::ZeroVector));
  const auto EndTwo=View.AbsoluteToLocal(Two.LocalToAbsolute(Two.GetLocalSize()));
  Test->TestTrue(TEXT("Unequal action labels retain their natural width when space is available"),
   One.GetLocalSize().X+.5f>=First->GetDesiredSize().X && Two.GetLocalSize().X+.5f>=Second->GetDesiredSize().X);
  Test->TestTrue(TEXT("Actual actions keep the shared gap and vertical alignment"),
   FMath::IsNearlyEqual(BeginTwo.X-EndOne.X,4.f,.5f) && FMath::IsNearlyEqual(BeginOne.Y,BeginTwo.Y,.5f));
  Test->TestTrue(TEXT("Both actual action controls remain inside the viewport"),
   BeginOne.X>=0 && BeginOne.Y>=0 && EndOne.X<=View.GetLocalSize().X+.5f && EndOne.Y<=View.GetLocalSize().Y+.5f
   && BeginTwo.X>=0 && BeginTwo.Y>=0 && EndTwo.X<=View.GetLocalSize().X+.5f && EndTwo.Y<=View.GetLocalSize().Y+.5f);
  TArray<FColor> Pixels;FIntVector Size;
  if(Test->TestTrue(TEXT("Action group captures real pixels"),FSlateApplication::Get().TakeScreenshot(Root.ToSharedRef(),Pixels,Size)&&!Pixels.IsEmpty()))
  {
   const FString Path=FPaths::ProjectSavedDir()/TEXT("Automation/NativeDesignRendering")/(Stage ? TEXT("action-group-1024.png"):TEXT("action-group-320.png"));
   IFileManager::Get().MakeDirectory(*FPaths::GetPath(Path),true);
   Test->TestTrue(TEXT("Action group screenshot saved"),FImageUtils::SaveImageByExtension(*Path,FImageView(Pixels.GetData(),Size.X,Size.Y)));
  }
  if(Stage){Cleanup();return true;}
  FSlateApplication::Get().SetKeyboardFocus(First); Stage=1;Window->Resize(FVector2D(1024,160));After=GFrameCounter+4;return false;
 }
private:
 void CheckText(TSharedRef<SWidget> W)
 {
  if(W->GetType()==FName("STextBlock"))Test->TestTrue(TEXT("Actual secondary action label is not ellipsized"),W->GetDesiredSize().X<=W->GetCachedGeometry().GetLocalSize().X+1);
  auto* C=W->GetChildren();for(int32 I=0;I<C->Num();++I)CheckText(C->GetChildAt(I));
 }
 void Cleanup()
 {
  if(!Window)return;Window->SetContent(SNullWidget::NullWidget);FSlateApplication::Get().RequestDestroyWindow(Window.ToSharedRef());Window.Reset();
  if(auto Focus=SavedFocus.Pin())FSlateApplication::Get().SetKeyboardFocus(Focus);
 }
 FAutomationTestBase* Test;TSharedPtr<SWidget> Root;TSharedPtr<SButton> First,Second;TSharedPtr<SWindow> Window;TWeakPtr<SWidget> SavedFocus;
 double Started=FPlatformTime::Seconds();uint64 After=GFrameCounter+4;int32 Stage=0;
};
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeActionGroupRendering,"NeoStack.NativeChat.Design.ActionGroupRendering",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter|EAutomationTestFlags::NonNullRHI)
bool FNativeActionGroupRendering::RunTest(const FString&)
{
 if(!NeoStackNativeChat::RequireNativeChatRendering(*this))return false;
 ADD_LATENT_AUTOMATION_COMMAND(NeoStackNativeChat::FActionGroupRender(this));return true;
}
#endif
