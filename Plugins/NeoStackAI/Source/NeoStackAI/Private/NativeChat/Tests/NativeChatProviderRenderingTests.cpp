// Copyright 2026 Betide Studio. All Rights Reserved.
#if WITH_DEV_AUTOMATION_TESTS
#include "NativeChat/NativeChatProviderSettings.h"
#include "NativeChat/NativeChatStyle.h"
#include "NativeChat/NativeChatDesign.h"
#include "NativeChat/Tests/NativeChatRenderingRequirements.h"
#include "ACPSettings.h"
#include "Chat/ChatModelRegistry.h"
#include "Chat/Providers/UserDefinedChatProvider.h"
#include "Framework/Application/SlateApplication.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformTime.h"
#include "ImageCore.h"
#include "ImageUtils.h"
#include "Misc/AutomationTest.h"
#include "Misc/Paths.h"
#include "UObject/StrongObjectPtr.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SComboButton.h"
#include "Widgets/Input/SEditableTextBox.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/SNullWidget.h"
#include "Widgets/SWindow.h"
namespace NeoStackNativeChat
{
namespace
{
TSharedPtr<SWidget> ProviderControl(const TSharedRef<SWidget>& Root, FName ControlTag)
{
 if (Root->GetTag() == ControlTag) return Root;
 auto* Children = Root->GetChildren();
 for (int32 I = 0; I < Children->Num(); ++I)
  if (auto Found = ProviderControl(Children->GetChildAt(I), ControlTag)) return Found;
 return {};
}
int32 ModelRows(const TSharedRef<SWidget>& Root)
{
 int32 Count = Root->GetTag() == "NativeSettings.Provider.ModelRow" ? 1 : 0;
 auto* Children = Root->GetChildren();
 for (int32 I = 0; I < Children->Num(); ++I) Count += ModelRows(Children->GetChildAt(I));
 return Count;
}
int32 PrimaryActions(const TSharedRef<SWidget>& Root)
{
 int32 Count = 0;
 if (Root->GetType() == FName("SButton") || Root->GetType() == FName("SNativeDesignButton"))
 {
  const auto Button = StaticCastSharedRef<SButton>(Root); const auto* Brush = Button->GetBorderImage();
  const auto& Style = FNativeChatDesign::Get().PrimaryButton;
  Count += Brush == &Style.Normal || Brush == &Style.Hovered || Brush == &Style.Pressed || Brush == &Style.Disabled ? 1 : 0;
 }
 auto* Children = Root->GetChildren();
 for (int32 I=0; I<Children->Num(); ++I) Count += PrimaryActions(Children->GetChildAt(I));
 return Count;
}
class FProviderRender final : public IAutomationLatentCommand
{
public:
 FProviderRender(FAutomationTestBase* InTest, float InWidth) : Test(InTest), Width(InWidth), Settings(NewObject<UACPSettings>()), Registry(MakeShared<FChatModelRegistry>())
 {
  // The production widget receives isolated services. The registry is never
  // initialized, and the test only types a draft and pages static model rows.
  Settings->ChatProviders.Reset(); Settings->UserChatProviders.Reset();
  FUserChatProvider Definition; Definition.Id = TEXT("userprovider_render_fixture"); Definition.DisplayName = TEXT("Custom provider fixture");
  Definition.BaseUrl = TEXT("https://provider.invalid/v1"); Definition.bRequiresApiKey = true; Definition.bEnableDiscovery = false;
  for (int32 I = 0; I < 13; ++I) { FChatModelEntry Entry; Entry.ModelId = FString::Printf(TEXT("fixture-model-%02d"), I); Entry.DisplayName = FString::Printf(TEXT("Fixture model %d"), I); Definition.StaticModels.Add(Entry); }
  Settings->UserChatProviders.Add(Definition); Registry->RegisterProvider(MakeShared<FUserDefinedChatProvider>(Definition));
  Page = BuildNativeChatProviderSettingsForTest(Settings.Get(), Registry.ToSharedRef(), Definition.Id);
  Root = SNew(SBorder).BorderImage(&FNativeChatStyle::Get().Panel).Padding(8)
   [SAssignNew(Scroll, SScrollBox).ScrollWhenFocusChanges(EScrollWhenFocusChanges::InstantScroll) + SScrollBox::Slot()[Page.ToSharedRef()]];
  Window = SNew(SWindow).Title(FText::FromString(TEXT("Custom provider render fixture"))).ClientSize(FVector2D(Width, 540)).MinWidth(240).MinHeight(240)[Root.ToSharedRef()];
  SavedFocus = FSlateApplication::Get().GetKeyboardFocusedWidget(); FSlateApplication::Get().AddWindow(Window.ToSharedRef());
  Scale = Window->GetDPIScaleFactor() * FSlateApplication::Get().GetApplicationScale(); Window->Resize(FVector2D(Width,540) * Scale);
 }
 ~FProviderRender() { Cleanup(); }
 bool Update() override
 {
  const double Now = FPlatformTime::Seconds();
  if (Now - Started > 20) { Test->AddError(TEXT("Provider render timed out.")); Cleanup(); return true; }
  if (Now - Changed < .4) return false;
  const auto Size = Root->GetCachedGeometry().GetLocalSize();
  if (!Size.Equals(FVector2D(Width,540),4) && !Adjusted)
  { Window->Resize(Window->GetClientSizeInScreen() + (FVector2D(Width,540) - Size) * Scale); Adjusted = true; Changed = Now; return false; }
  if (MenuStage < 2)
  {
   const auto Picker = StaticCastSharedPtr<SComboButton>(ProviderControl(Page.ToSharedRef(), "NativeSettings.Provider.Picker"));
   if (!Test->TestTrue(TEXT("Provider menu trigger exists"), Picker.IsValid())) { Cleanup(); return true; }
   if (MenuStage == 0) { Picker->SetIsOpen(true, false); MenuStage = 1; Changed = Now; return false; }
   const auto MenuWindow = Picker->GetMenuWindow();
   if (Test->TestTrue(TEXT("Provider options open in a real popup"), MenuWindow.IsValid()))
   {
    const auto Option = ProviderControl(MenuWindow.ToSharedRef(), "NativeSettings.Provider.Option");
    Test->TestTrue(TEXT("Provider menu uses shared option cards"), Option.IsValid());
    TArray<FColor> MenuPixels; FIntVector MenuSize;
    if (Test->TestTrue(TEXT("Capture provider option menu"), FSlateApplication::Get().TakeScreenshot(MenuWindow.ToSharedRef(), MenuPixels, MenuSize)) && !MenuPixels.IsEmpty())
    {
     const FString Path = FPaths::ProjectSavedDir() / TEXT("Automation/NativeProviderRendering") / FString::Printf(TEXT("menu-%.0f.png"), Width);
     IFileManager::Get().MakeDirectory(*FPaths::GetPath(Path), true);
     Test->TestTrue(TEXT("Save provider menu screenshot"), FImageUtils::SaveImageByExtension(*Path, FImageView(MenuPixels.GetData(), MenuSize.X, MenuSize.Y)));
    }
   }
   Picker->SetIsOpen(false); MenuStage = 2; Changed = Now; return false;
  }
  static const FName Targets[] = {"NativeSettings.Provider.Endpoint", "NativeSettings.Provider.Key", "NativeSettings.Provider.RequiresKey", "NativeSettings.Provider.ModelId", "NativeSettings.Provider.NextModels", "NativeSettings.Provider.ModelRow"};
  auto Target = ProviderControl(Page.ToSharedRef(), Targets[Step]);
  if (!Test->TestTrue(TEXT("Selected custom provider control exists"), Target.IsValid())) { Cleanup(); return true; }
  if (!Positioned) { Scroll->ScrollDescendantIntoView(Target, false, EDescendantScrollDestination::IntoView); Positioned = true; Changed = Now; return false; }
  Test->TestTrue(TEXT("Requested logical render width reached"), Size.Equals(FVector2D(Width,540),4));
  const auto& Geometry = Target->GetCachedGeometry(); const auto& View = Root->GetCachedGeometry();
  const auto A = View.AbsoluteToLocal(Geometry.LocalToAbsolute(FVector2D::ZeroVector));
  const auto B = View.AbsoluteToLocal(Geometry.LocalToAbsolute(Geometry.GetLocalSize()));
  Test->TestTrue(TEXT("Scrolled provider control is painted within viewport"), A.X >= -1 && B.X <= Size.X + 1 && A.Y >= -1 && B.Y <= Size.Y + 1 && B.X > A.X && B.Y > A.Y);
  Test->TestEqual(TEXT("Only connection Save has primary emphasis"), PrimaryActions(Page.ToSharedRef()), 1);
  if (Step == 0 && Width >= 1024)
   Test->TestTrue(TEXT("Wide endpoint field uses available room"), Geometry.GetLocalSize().X >= 360);
  if (Step == 3 && Width >= 1024)
   Test->TestTrue(TEXT("Wide manual model field uses available room"), Geometry.GetLocalSize().X >= 360);
  const auto SaveModel = StaticCastSharedPtr<SButton>(ProviderControl(Page.ToSharedRef(), "NativeSettings.Provider.SaveModel"));
  Test->TestTrue(TEXT("Manual model save is a secondary action"), SaveModel && SaveModel->GetBorderImage() != &FNativeChatDesign::Get().PrimaryButton.Normal);
  Test->TestEqual(TEXT("Manual model catalog stays page bounded"), ModelRows(Page.ToSharedRef()), Step == 5 ? 1 : 12);
  if (Step == 1) StaticCastSharedPtr<SEditableTextBox>(Target)->SetText(FText::FromString(TEXT("synthetic-secret-draft")));
  TArray<FColor> Pixels; FIntVector Dimensions;
  if (Test->TestTrue(TEXT("Capture selected custom provider"), FSlateApplication::Get().TakeScreenshot(Root.ToSharedRef(), Pixels, Dimensions)) && !Pixels.IsEmpty())
  {
   const FString Path = FPaths::ProjectSavedDir() / TEXT("Automation/NativeProviderRendering") / FString::Printf(TEXT("custom-%.0f-step%d.png"), Width, Step);
   IFileManager::Get().MakeDirectory(*FPaths::GetPath(Path), true);
   Test->TestTrue(TEXT("Save provider screenshot"), FImageUtils::SaveImageByExtension(*Path, FImageView(Pixels.GetData(), Dimensions.X, Dimensions.Y)));
  }
  if (Step == 4) StaticCastSharedPtr<SButton>(Target)->SimulateClick();
  if (Step == 5)
  {
   const auto Key = StaticCastSharedPtr<SEditableTextBox>(ProviderControl(Page.ToSharedRef(), "NativeSettings.Provider.Key"));
   Test->TestTrue(TEXT("Paging preserves the unsaved secret draft"), Key && Key->GetText().ToString() == TEXT("synthetic-secret-draft"));
   Test->TestEqual(TEXT("Paging never mutates saved model definitions"), Settings->UserChatProviders[0].StaticModels.Num(), 13);
   const auto Discovery = Registry->GetDiscoveryStatus(Settings->UserChatProviders[0].Id);
   Test->TestFalse(TEXT("Rendering never starts model discovery"), Discovery.bPending || Discovery.bHasCompleted);
   Cleanup(); return true;
  }
  ++Step; Positioned = false; Changed = Now; return false;
 }
private:
 void Cleanup()
 {
  if (Cleaned) return; Cleaned = true;
  FSlateApplication::Get().DismissAllMenus();
  if (Window) { Window->SetContent(SNullWidget::NullWidget); FSlateApplication::Get().RequestDestroyWindow(Window.ToSharedRef()); }
  Page.Reset(); Root.Reset(); Scroll.Reset();
  if (auto Focus = SavedFocus.Pin()) FSlateApplication::Get().SetKeyboardFocus(Focus);
 }
 FAutomationTestBase* Test; float Width, Scale = 1; TStrongObjectPtr<UACPSettings> Settings; TSharedPtr<FChatModelRegistry> Registry;
 TSharedPtr<SWidget> Page, Root; TSharedPtr<SScrollBox> Scroll; TSharedPtr<SWindow> Window; TWeakPtr<SWidget> SavedFocus;
 double Started = FPlatformTime::Seconds(), Changed = Started; int32 Step = 0, MenuStage = 0; bool Positioned = false, Adjusted = false, Cleaned = false;
};
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FProviderCustomNarrowRender, "NeoStack.NativeChat.Settings.ProviderCustomNarrowRendering", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)
bool FProviderCustomNarrowRender::RunTest(const FString&)
{ if (!RequireNativeChatRendering(*this)) return false; ADD_LATENT_AUTOMATION_COMMAND(FProviderRender(this,320)); return true; }
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FProviderCustomWideRender, "NeoStack.NativeChat.Settings.ProviderCustomWideRendering", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)
bool FProviderCustomWideRender::RunTest(const FString&)
{ if (!RequireNativeChatRendering(*this)) return false; ADD_LATENT_AUTOMATION_COMMAND(FProviderRender(this,1024)); return true; }
}
#endif
