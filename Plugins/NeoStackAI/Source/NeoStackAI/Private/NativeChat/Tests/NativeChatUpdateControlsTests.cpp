// Copyright 2026 Betide Studio. All Rights Reserved.
#if WITH_DEV_AUTOMATION_TESTS
#include "NativeChat/NativeChatMaintenanceSettings.h"
#include "NeoStackAIModule.h"
#include "Framework/Application/SlateApplication.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/Layout/SExpandableArea.h"
#include "Misc/AutomationTest.h"

namespace NeoStackNativeChat
{
namespace
{
TSharedPtr<SWidget> UpdateControl(const TSharedRef<SWidget>& Root, FName Tag)
{
 if (Root->GetTag() == Tag) return Root;
 auto* Children = Root->GetChildren();
 for (int32 I = 0; I < Children->Num(); ++I)
  if (auto Found = UpdateControl(Children->GetChildAt(I), Tag)) return Found;
 return {};
}
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeUpdateControlsTest, "NeoStack.NativeChat.Settings.UpdateControls",
 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeUpdateControlsTest::RunTest(const FString&)
{
 if (!TestTrue(TEXT("Slate initialized"), FSlateApplication::IsInitialized())) return false;
 auto& Live = FNeoStackAIModule::GetUpdateInfoMutable();
 if (Live.State == EPluginUpdateState::Checking || Live.State == EPluginUpdateState::Downloading || Live.State == EPluginUpdateState::Installing)
 { AddError(TEXT("Run update UI acceptance without an active real update.")); return false; }
 struct FRestore { FPluginUpdateInfo Value; ~FRestore() { FNeoStackAIModule::GetUpdateInfoMutable() = MoveTemp(Value); } } Restore{Live};
 for (auto State : {EPluginUpdateState::None, EPluginUpdateState::Checking, EPluginUpdateState::UpdateAvailable,
  EPluginUpdateState::Downloading, EPluginUpdateState::Downloaded, EPluginUpdateState::Installing, EPluginUpdateState::Failed})
 {
  Live = {}; Live.State = State; Live.bDownloadAvailable = true; Live.LatestVersion = TEXT("fixture"); Live.DownloadProgress = .42f;
  TSharedPtr<SWidget> Page = BuildNativeAboutSettings();
  auto Download = UpdateControl(Page.ToSharedRef(), "NativeSettings.Update.Download");
  auto Install = UpdateControl(Page.ToSharedRef(), "NativeSettings.Update.Install");
  auto Check = UpdateControl(Page.ToSharedRef(), "NativeSettings.Maintenance.Refresh");
  auto Status = StaticCastSharedPtr<STextBlock>(UpdateControl(Page.ToSharedRef(), "NativeSettings.Maintenance.Status"));
  if (!TestTrue(TEXT("Actual native update controls exist"), Download && Install && Check && Status)) return false;
  TestEqual(TEXT("Download action retained while downloading"), Download->GetVisibility().IsVisible(), State == EPluginUpdateState::UpdateAvailable || State == EPluginUpdateState::Downloading);
  TestEqual(TEXT("Install action retained while installing"), Install->GetVisibility().IsVisible(), State == EPluginUpdateState::Downloaded || State == EPluginUpdateState::Installing);
  const auto Details = StaticCastSharedPtr<SExpandableArea>(UpdateControl(Page.ToSharedRef(), "NativeSettings.Update.Details"));
  TestTrue(TEXT("Update diagnostics start in one collapsed disclosure"), Details && !Details->IsExpanded());
  TestFalse(TEXT("Update status is a single line"), Status->GetText().ToString().Contains(TEXT("\n")));
  TestFalse(TEXT("No dependency on finding an editor notification"), Status->GetText().ToString().Contains(TEXT("editor notification")));
  if (State == EPluginUpdateState::Downloading) TestTrue(TEXT("Real cached download progress is displayed"), Status->GetText().ToString().Contains(TEXT("42%")));
  const TWeakPtr<SWidget> Owner = Page; Page.Reset();
  TestFalse(TEXT("Retained update buttons do not retain their page or timer"), Owner.IsValid());
 }
 Live = {}; Live.State = EPluginUpdateState::UpdateAvailable; Live.bDownloadAvailable = false;
 const auto Unsupported = BuildNativeAboutSettings();
 TestFalse(TEXT("No download offered for unsupported engine/platform"), UpdateControl(Unsupported,"NativeSettings.Update.Download")->GetVisibility().IsVisible());
 Live = {}; Live.State = EPluginUpdateState::Downloaded;
 Live.ErrorMessage = TEXT("Installation postponed. Your downloaded update is ready when you are.");
 const auto Postponed = BuildNativeAboutSettings();
 const auto Recovery = StaticCastSharedPtr<STextBlock>(UpdateControl(Postponed, "NativeSettings.Update.DetailsText"));
 const auto Retry = UpdateControl(Postponed, "NativeSettings.Update.Install");
 TestTrue(TEXT("Canceled shutdown displays the actual recovery reason"), Recovery && Recovery->GetText().ToString().Contains(Live.ErrorMessage));
 TestTrue(TEXT("Canceled shutdown retains the downloaded package install action"), Retry && Retry->GetVisibility().IsVisible());
 return true;
}
}
#endif
