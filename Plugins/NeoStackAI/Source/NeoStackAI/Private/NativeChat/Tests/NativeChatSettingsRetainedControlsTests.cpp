// Copyright 2026 Betide Studio. All Rights Reserved.
#if WITH_DEV_AUTOMATION_TESTS
#include "NativeChat/NativeChatProviderSettings.h"
#include "NativeChat/NativeChatMaintenanceSettings.h"
#include "Framework/Application/SlateApplication.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SSearchBox.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/SNullWidget.h"
#include "Misc/AutomationTest.h"

namespace
{
TSharedPtr<SWidget> RetainedControl(const TSharedRef<SWidget>& Root, FName Tag)
{
 if (Root->GetTag()==Tag) return Root;
 auto* Children=Root->GetChildren();
 for(int32 Index=0;Index<Children->Num();++Index)
  if(auto Found=RetainedControl(Children->GetChildAt(Index),Tag))return Found;
 return {};
}
TSharedPtr<STextBlock> RetainedLabel(const TSharedRef<SWidget>& Root)
{
 if(Root->GetTypeAsString()==TEXT("STextBlock"))return StaticCastSharedRef<STextBlock>(Root);
 auto* Children=Root->GetChildren();
 for(int32 Index=0;Index<Children->Num();++Index)
  if(auto Found=RetainedLabel(Children->GetChildAt(Index)))return Found;
 return {};
}
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeSettingsRetainedControlsTest,
 "NeoStack.NativeChat.Settings.RetainedProviderMaintenanceControls",
 EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FNativeSettingsRetainedControlsTest::RunTest(const FString&)
{
 using namespace NeoStackNativeChat;
 if(!TestTrue(TEXT("Slate is available for actual native controls"),FSlateApplication::IsInitialized()))return false;
 {
  // Actual default form starts at unsaved creation. No provider choice, endpoint
  // save, auth or refresh is invoked; only expired controls are clicked.
  TSharedPtr<SWidget> Page=BuildNativeChatProviderSettings(); const TWeakPtr<SWidget> Owner=Page;
  const auto Picker=RetainedControl(Page.ToSharedRef(),TEXT("NativeSettings.Provider.Picker"));
  const auto Save=RetainedControl(Page.ToSharedRef(),TEXT("NativeSettings.Provider.Save"));
  if(!TestTrue(TEXT("Actual provider form exposes picker and save"),Picker && Save))return false;
  const auto Label=RetainedLabel(Picker.ToSharedRef());
  if(!TestTrue(TEXT("The current provider picker has its actual dynamic label"),Label && !Label->GetText().IsEmpty()))return false;
  TestTrue(TEXT("Save is admitted while its form is alive"),Save->IsEnabled());
  Page.Reset();
  if(!TestFalse(TEXT("Retained provider controls do not retain the page"),Owner.IsValid()))return false;
  // Enabled is a cached Slate attribute. Exercise its real update after owner
  // expiry before reading the cache; GetText separately updates its own binding.
  Picker->Invalidate(EInvalidateWidgetReason::Layout); Picker->SlatePrepass();
  Save->Invalidate(EInvalidateWidgetReason::Layout); Save->SlatePrepass();
  // GetText directly evaluates the real bound attribute after destruction;
  // SimulateClick also exercises the shared button's enabled-before-click guard.
  TestTrue(TEXT("Expired provider label no longer reads registry/page state"),Label->GetText().IsEmpty());
  TestFalse(TEXT("Expired provider action is disabled"),Save->IsEnabled());
  StaticCastSharedPtr<SButton>(Save)->SimulateClick();
  Picker->SlatePrepass(); Save->SlatePrepass();
 }
 {
  int32 SourceReads=0;
  TSharedPtr<SWidget> Page=BuildNativeSkillsSettingsForTest([&SourceReads] { ++SourceReads; return TArray<FNativeSkillPreviewFixture>(); });
  const TWeakPtr<SWidget> Owner=Page;
  const auto Reload=RetainedControl(Page.ToSharedRef(),TEXT("NativeSettings.Maintenance.Refresh"));
  const auto Sync=RetainedControl(Page.ToSharedRef(),TEXT("NativeSettings.Skill.Sync"));
  const auto Search=RetainedControl(Page.ToSharedRef(),TEXT("NativeSettings.Maintenance.Search"));
  if(!TestTrue(TEXT("Actual skills page exposes reload/sync/search"),Reload && Sync && Search))return false;
  TestEqual(TEXT("Fixture factory reads only its injected empty catalog"),SourceReads,1);
  TestTrue(TEXT("Idle live skills actions retain their enabled behavior"),Reload->IsEnabled() && Sync->IsEnabled());
  Page.Reset();
  if(!TestFalse(TEXT("Retained skills controls do not retain the page"),Owner.IsValid()))return false;
  Reload->Invalidate(EInvalidateWidgetReason::Layout); Reload->SlatePrepass();
  Sync->Invalidate(EInvalidateWidgetReason::Layout); Sync->SlatePrepass();
  Search->Invalidate(EInvalidateWidgetReason::Layout); Search->SlatePrepass();
  TestFalse(TEXT("Expired reload is disabled before its callback"),Reload->IsEnabled());
  TestFalse(TEXT("Expired sync is disabled before its callback"),Sync->IsEnabled());
  StaticCastSharedPtr<SButton>(Reload)->SimulateClick(); StaticCastSharedPtr<SButton>(Sync)->SimulateClick();
  StaticCastSharedPtr<SSearchBox>(Search)->SetText(FText::FromString(TEXT("retained search after retirement")));
  Reload->SlatePrepass(); Sync->SlatePrepass(); Search->SlatePrepass();
  TestEqual(TEXT("Expired actions/search do not refresh the source"),SourceReads,1);
 }
 {
  int32 Notices=0; auto State=MakeShared<FMaintenanceIntegrationViewState>();
  State->Id=TEXT("owned-retained-entry"); State->Label=TEXT("Recorded integration"); State->WhenToEnable=FText::FromString(TEXT("A bounded recorded capability."));
  TSharedPtr<SWidget> Entry=BuildNativeIntegrationEntry(State,FText::FromString(TEXT("Recorded state")),SNullWidget::NullWidget,
   FSimpleDelegate::CreateLambda([&Notices] { ++Notices; }));
  const TWeakPtr<SWidget> Owner=Entry;
  const auto Toggle=RetainedControl(Entry.ToSharedRef(),TEXT("NativeSettings.Integration.Toggle"));
  if(!TestTrue(TEXT("Actual integration entry has a capability toggle"),Toggle.IsValid()))return false;
  const auto Label=RetainedLabel(Toggle.ToSharedRef());
  if(!TestTrue(TEXT("Actual disclosure label is present"),Label.IsValid()))return false;
  StaticCastSharedPtr<SButton>(Toggle)->SimulateClick();
  TestTrue(TEXT("Live disclosure still expands and notifies exactly once"),State->bExpanded && Notices==1);
  Entry.Reset();
  if(!TestFalse(TEXT("Retained disclosure does not retain its entry"),Owner.IsValid()))return false;
  Toggle->Invalidate(EInvalidateWidgetReason::Layout); Toggle->SlatePrepass();
  TestTrue(TEXT("Expired disclosure label safely becomes empty"),Label->GetText().IsEmpty());
  TestFalse(TEXT("Expired disclosure is disabled"),Toggle->IsEnabled());
  StaticCastSharedPtr<SButton>(Toggle)->SimulateClick(); Toggle->SlatePrepass();
  TestTrue(TEXT("Expired disclosure preserves state and emits no notice"),State->bExpanded && Notices==1);
 }
 return true;
}
#endif
