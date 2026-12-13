// Copyright 2026 Betide Studio. All Rights Reserved.
#include "NativeChat/Tests/NativeChatRenderingRequirements.h"
#include "NativeChat/NativeChatMaintenanceSettings.h"
#if WITH_DEV_AUTOMATION_TESTS
#include "Extensions/NeoStackExtensionProjectService.h"
#include "Extensions/NeoStackIntegrationTypes.h"
#include "Framework/Application/SlateApplication.h"
#include "HAL/FileManager.h"
#include "ImageCore.h"
#include "ImageUtils.h"
#include "InputCoreTypes.h"
#include "Misc/AutomationTest.h"
#include "Misc/Paths.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SNullWidget.h"
#include "Widgets/SWindow.h"
#include "Widgets/Text/STextBlock.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeIntegrationControlsTest, "NeoStack.NativeChat.Settings.IntegrationControls", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeIntegrationControlsTest::RunTest(const FString&)
{
	using namespace NeoStackNativeChat;
	FNeoStackManagedExtension Extension; Extension.bCanToggle = true; Extension.bActiveInSession = true; Extension.bProjectPreferencesKnown = true;
	FNeoStackExtensionDependency Plugin; Plugin.Name = TEXT("FixturePlugin"); Plugin.bInstalled = true; Plugin.bEnabled = true; Plugin.bEnabledInProject = true;
	Plugin.ProjectPreferenceSource = NeoStackIntegrations::EProjectPreferenceSource::ExplicitReference;
	Extension.Dependencies.Add(Plugin);
	FNeoStackIntegrationRuntimeStatus Runtime; Runtime.State = ENeoStackIntegrationState::Active;
	auto Controls = ProjectNativeIntegrationControls(Extension, &Runtime);
	TestEqual(TEXT("Active integration needs one truthful status line"), Controls.Status.ToString(), FString(TEXT("Active in this session")));
	TestTrue(TEXT("Already enabled backing plugins offer no save action"), Controls.PluginsToEnable.IsEmpty());
	Extension.bActiveInSession = false; Extension.Dependencies[0].bEnabled = false; Extension.Dependencies[0].bEnabledInProject = false;
	Runtime.State = ENeoStackIntegrationState::BackingPluginDisabled; Runtime.FailureMessage = TEXT("Required plugin(s) disabled: FixturePlugin");
	Controls = ProjectNativeIntegrationControls(Extension, &Runtime);
	TestEqual(TEXT("Disabled plugin appears exactly once, without duplicate startup diagnostic"), Controls.Status.ToString(), FString(TEXT("Not active in this session\nDisabled in project: FixturePlugin.")));
	TestTrue(TEXT("Only disabled installed plugins are actionable"), Controls.PluginsToEnable == TArray<FString>{TEXT("FixturePlugin")});
	TestFalse(TEXT("An unsaved prerequisite is not yet a pending restart"), Controls.bRestartPending);
	Extension.Dependencies[0].bEnabledInProject = true; Controls = ProjectNativeIntegrationControls(Extension, &Runtime);
	TestTrue(TEXT("Saved enable awaits actual startup without another no-op save"), Controls.bRestartPending && Controls.PluginsToEnable.IsEmpty());
	TestEqual(TEXT("Saved enable replaces stale disabled message with restart status"), Controls.Status.ToString(), FString(TEXT("Not active in this session\nRestart the editor to activate this integration.")));
	Extension.bHasExplicitProjectEntry = true; Runtime.State = ENeoStackIntegrationState::Active; Runtime.bManuallyDisabled = false;
	Controls = ProjectNativeIntegrationControls(Extension, &Runtime);
	TestTrue(TEXT("Current user override wins over manager startup override"), Controls.bDisabledByUser);
	TestTrue(TEXT("Inactive manually disabled integration is never labeled active"), Controls.Status.ToString().StartsWith(TEXT("Not active in this session")));
	Extension.bActiveInSession = true; Extension.Dependencies[0].bEnabled = true;
	Controls = ProjectNativeIntegrationControls(Extension, &Runtime);
	TestTrue(TEXT("Active session remains active after disabling future automatic use"), Controls.Status.ToString().StartsWith(TEXT("Active in this session")) && Controls.Status.ToString().Contains(TEXT("Automatic use is disabled")) && Controls.bRestartPending);
	Extension.bHasExplicitProjectEntry = false; Extension.Dependencies[0].bEnabledInProject = false;
	Controls = ProjectNativeIntegrationControls(Extension, &Runtime);
	TestTrue(TEXT("Saved plugin disable is distinct from current enabled state"), Controls.Status.ToString().Contains(TEXT("Disabled after restart: FixturePlugin.")) && Controls.bRestartPending && Controls.PluginsToEnable.Num() == 1);
	Extension.bActiveInSession = false; Extension.Dependencies[0].bEnabled = false;
	FNeoStackExtensionDependency Missing; Missing.Name = TEXT("MissingFixture"); Extension.Dependencies.Add(Missing);
	Controls = ProjectNativeIntegrationControls(Extension, &Runtime);
	TestTrue(TEXT("Missing and disabled plugin facts are retained without offering partial setup"), Controls.Status.ToString().Contains(TEXT("Not installed: MissingFixture.")) && Controls.Status.ToString().Contains(TEXT("Disabled in project: FixturePlugin.")) && Controls.PluginsToEnable.IsEmpty());
	Extension.Dependencies.RemoveAt(1); Extension.Dependencies[0].bEnabledInProject = true; Extension.Dependencies[0].bEnabled = true;
	Runtime.State = ENeoStackIntegrationState::ModuleUnavailable; Runtime.FailureMessage = TEXT("Exact module failure containing the word disabled must not be filtered.");
	Controls = ProjectNativeIntegrationControls(Extension, &Runtime);
	TestTrue(TEXT("Typed module failure survives verbatim without arbitrary text filtering"), Controls.Status.ToString().Contains(Runtime.FailureMessage));
	TestFalse(TEXT("Unavailable module is not falsely promised repair by restart"), Controls.bRestartPending);
	Runtime.State = ENeoStackIntegrationState::DependencyUnavailable; Runtime.FailureMessage = TEXT("Required integration 'fixture-dependency' is not active.");
	Controls = ProjectNativeIntegrationControls(Extension, &Runtime);
	TestTrue(TEXT("A separate integration dependency failure stays actionable and exact"), Controls.Status.ToString().Contains(Runtime.FailureMessage) && !Controls.bRestartPending);
	Runtime.State = ENeoStackIntegrationState::Unknown; Runtime.FailureMessage.Reset();
	Controls = ProjectNativeIntegrationControls(Extension, &Runtime);
	TestTrue(TEXT("Unknown activation is reported as unchecked, not promised by restart"), Controls.Status.ToString().Contains(TEXT("has not been checked")) && !Controls.bRestartPending);
	Runtime.FailureMessage = TEXT("Waiting for the installed catalog to be checked.");
	Controls = ProjectNativeIntegrationControls(Extension, &Runtime);
	TestTrue(TEXT("Unknown manager diagnostic is preserved without inventing readiness"), Controls.Status.ToString().Contains(Runtime.FailureMessage) && !Controls.bRestartPending);
	return true;
}

namespace
{
TSharedPtr<SWidget> FindControl(const TSharedRef<SWidget>& Widget, FName WidgetTag)
{
	if (Widget->GetTag() == WidgetTag) return Widget;
	FChildren* Children = Widget->GetChildren();
	for (int32 Index = 0; Index < Children->Num(); ++Index)
		if (auto Found = FindControl(Children->GetChildAt(Index), WidgetTag)) return Found;
	return nullptr;
}
bool HasWake(const TSharedRef<SWidget>& Widget)
{
	if (Widget->HasActiveTimers()) return true;
	FChildren* Children = Widget->GetChildren();
	for (int32 Index = 0; Index < Children->Num(); ++Index) if (HasWake(Children->GetChildAt(Index))) return true;
	return false;
}
class FNativeIntegrationRefreshCheck final : public IAutomationLatentCommand
{
public:
	explicit FNativeIntegrationRefreshCheck(FAutomationTestBase* InTest) : Test(InTest)
	{
		SavedFocus = FSlateApplication::Get().GetKeyboardFocusedWidget();
		SavedScale = FSlateApplication::Get().GetApplicationScale(); FSlateApplication::Get().SetApplicationScale(1);
		for (int32 Index = 0; Index < 12; ++Index)
		{
			auto& Extension = Snapshot.AddDefaulted_GetRef(); Extension.ExtensionId = FString::Printf(TEXT("integration-fixture-%02d"), Index);
			Extension.DisplayName = FString::Printf(TEXT("Fixture integration %d"), Index + 1); Extension.bCanToggle = true;
			Extension.bProjectPreferencesKnown = true;
			Extension.bActiveInSession = Index != 0;
			Extension.UIMetadata.bHasMetadata = true;
			Extension.UIMetadata.AgentSummary = TEXT("Inspect authored project components and adjust their settings. Create related assets and connect them to existing gameplay systems. Review current component connections and understand the available options before making changes. These tools use installed project features and preserve the editor workflow.");
			Extension.UIMetadata.WhenToEnable = TEXT("Use this integration for projects with the corresponding Unreal feature enabled.");
			Extension.UIMetadata.EnablesAgentTo = {TEXT("Inspect existing components and their settings."), TEXT("Create related assets in the project."), TEXT("Connect authored components to gameplay.")};
			FNeoStackExtensionDependency Dependency; Dependency.Name = TEXT("UNREGISTERED_TEST_PLUGIN"); Dependency.bInstalled = true;
			Dependency.ProjectPreferenceSource = NeoStackIntegrations::EProjectPreferenceSource::ExplicitReference;
			Dependency.bEnabled = Index != 0; Dependency.bEnabledInProject = Index != 0; Extension.Dependencies.Add(Dependency);
		}
		Root = SNew(SBox).Padding(8); Install(false);
		Window = SNew(SWindow).Title(FText::FromString(TEXT("Integration list refresh test"))).ClientSize(FVector2D(640,620))[Root.ToSharedRef()];
		FSlateApplication::Get().AddWindow(Window.ToSharedRef()); Window->Resize(FVector2D(640,620) * Window->GetDPIScaleFactor());
	}
	~FNativeIntegrationRefreshCheck() { Cleanup(); }
	bool Update() override
	{
		const double Now = FPlatformTime::Seconds();
		if (Now - Started > 30) { Test->AddError(TEXT("Virtualized integration refresh test timed out.")); Cleanup(); return true; }
		if (Now - Changed < 0.7) return false;
		if (HasWake(Page.ToSharedRef()) && Now - Changed < 3) return false;
		switch (Stage)
		{
		case 0: ToggleFirst(); break;
		case 1: Click(Find(TEXT("NativeSettings.Maintenance.Refresh"))); break;
		case 2:
		{
			const bool bUnderfilled = !NextRowVisible();
			Test->AddInfo(FString::Printf(TEXT("Integration refresh control: viewport filled after Refresh+idle = %s"), bUnderfilled ? TEXT("false (underfill reproduced)") : TEXT("true (not reproduced)")));
			Capture(TEXT("control")); Install(true); break;
		}
		case 3: ToggleFirst(); break;
		case 4: Click(Find(TEXT("NativeSettings.Maintenance.Refresh"))); break;
		case 5:
		{
			CheckFilled(); Capture(TEXT("fixed"));
			auto First = Row(0);
			if (!Test->TestTrue(TEXT("Expanded first integration survives refresh"), First && FindControl(First.ToSharedRef(), TEXT("NativeSettings.Integration.Details")))) { Cleanup(); return true; }
			auto Enable = FindControl(First.ToSharedRef(), TEXT("NativeSettings.Integration.EnablePlugins"));
			// Simulate another settings surface saving this prerequisite after the
			// row was painted. Clicking its stale action must reread and do no I/O.
			Snapshot[0].Dependencies[0].bEnabledInProject = true;
			Click(Enable); break;
		}
		case 6:
		{
			CheckStatus(TEXT("No plugin settings changed."));
			auto First = Row(0);
			Test->TestTrue(TEXT("Already-saved enable removes the stale plugin action"), First && !FindControl(First.ToSharedRef(), TEXT("NativeSettings.Integration.EnablePlugins")));
			if (!First) { Cleanup(); return true; }
			auto Automatic = FindControl(First.ToSharedRef(), TEXT("NativeSettings.Integration.Automatic"));
			Snapshot[0].bHasExplicitProjectEntry = true;
			Click(Automatic); break;
		}
		case 7:
		{
			CheckStatus(TEXT("No integration settings changed."));
			Snapshot[0].Dependencies[0].bEnabledInProject = false;
			Click(Find(TEXT("NativeSettings.Maintenance.Refresh"))); break;
		}
		case 8:
		{
			auto First = Row(0); if (!First) { Test->AddError(TEXT("First integration disappeared.")); Cleanup(); return true; }
			auto Enable = FindControl(First.ToSharedRef(), TEXT("NativeSettings.Integration.EnablePlugins"));
			Snapshot[0].bEditorProjectDirty = true;
			Click(Enable); break;
		}
		case 9:
		{
			CheckStatus(TEXT("Plugin preferences were not changed."));
			auto First = Row(0);
			Test->TestTrue(TEXT("A dirty editor removes stale plugin writes"), First && !FindControl(First.ToSharedRef(), TEXT("NativeSettings.Integration.EnablePlugins")));
			Snapshot[0].bEditorProjectDirty = false;
			Click(Find(TEXT("NativeSettings.Maintenance.Refresh"))); break;
		}
		case 10:
		{
			auto First = Row(0); if (!First) { Test->AddError(TEXT("First integration disappeared.")); Cleanup(); return true; }
			auto Enable = FindControl(First.ToSharedRef(), TEXT("NativeSettings.Integration.EnablePlugins"));
			Snapshot[0].bProjectPreferencesKnown = false;
			Snapshot[0].ProjectPreferencesError = TEXT("Fixture preferences became unreadable. Refresh to retry.");
			Click(Enable); break;
		}
		case 11:
		{
			CheckStatus(TEXT("Plugin preferences were not changed."));
			auto First = Row(0); if (!First) { Test->AddError(TEXT("First integration disappeared.")); Cleanup(); return true; }
			Test->TestFalse(TEXT("Unknown disk state removes stale plugin writes"), FindControl(First.ToSharedRef(), TEXT("NativeSettings.Integration.EnablePlugins")).IsValid());
			auto Automatic = FindControl(First.ToSharedRef(), TEXT("NativeSettings.Integration.Automatic"));
			Snapshot.RemoveAt(0); Click(Automatic); break;
		}
		default:
		{
			CheckStatus(TEXT("This integration is no longer available."));
			Test->TestFalse(TEXT("Refresh and row settlement leave no permanent wake cycle"), HasWake(Page.ToSharedRef()));
			TWeakPtr<SWidget> WeakPage = Page; Cleanup();
			Test->TestFalse(TEXT("Closing releases the injected source and weak layout callbacks"), WeakPage.IsValid());
			return true;
		}
		}
		++Stage; Changed = Now; return false;
	}
private:
	void Install(bool bNotify)
	{
		FSlateApplication::Get().ClearKeyboardFocus(EFocusCause::Cleared);
		Page = NeoStackNativeChat::BuildNativeIntegrationsSettingsForTest([this] { ++Reads; return Snapshot; }, bNotify);
		Root->SetContent(Page.ToSharedRef());
	}
	TSharedPtr<SWidget> Find(FName WidgetTag) { return FindControl(Page.ToSharedRef(), WidgetTag); }
	TSharedPtr<SWidget> Row(int32 Index) { return Find(FName(*FString::Printf(TEXT("NativeSettings.Integration.Row.integration-fixture-%02d"), Index))); }
	void Click(TSharedPtr<SWidget> Button)
	{
		if (!Test->TestTrue(TEXT("The real settings control is available"), Button.IsValid())) return;
		FSlateApplication::Get().SetKeyboardFocus(Button);
		const FKeyEvent Event(EKeys::Enter, FModifierKeysState(), 0, false, 0, 0);
		FSlateApplication::Get().ProcessKeyDownEvent(Event); FSlateApplication::Get().ProcessKeyUpEvent(Event);
	}
	void ToggleFirst()
	{
		auto First = Row(0);
		if (!First) { Test->AddError(TEXT("The actual virtualized list did not generate its first row.")); return; }
		Click(FindControl(First.ToSharedRef(), TEXT("NativeSettings.Integration.Toggle")));
	}
	bool NextRowVisible()
	{
		const auto List = Find(TEXT("NativeSettings.MaintenanceList"));
		if (!List) return false;
		const auto& Bounds = List->GetCachedGeometry();
		const float Height = Bounds.GetLocalSize().Y; if (Height <= 0) return false;
		float Covered = 0;
		// Shared cards/fonts change how many rows fit. A fixed row index would
		// confuse legitimate wrapping with underfill. Read the actual allocation:
		// every visible interval must follow its predecessor and reach the bottom.
		for (int32 Index = 0; Index < Snapshot.Num(); ++Index)
		{
			const auto Item = Row(Index); if (!Item) return false;
			const auto& Geometry = Item->GetCachedGeometry();
			const auto Top = Bounds.AbsoluteToLocal(Geometry.LocalToAbsolute(FVector2D::ZeroVector));
			const auto Bottom = Bounds.AbsoluteToLocal(Geometry.LocalToAbsolute(Geometry.GetLocalSize()));
			if (Geometry.GetLocalSize().Y <= 0 || Top.Y > Covered + 2.f) return false;
			Covered = FMath::Max(Covered, static_cast<float>(Bottom.Y));
			if (Covered >= Height - 2.f) return true;
		}
		return false;
	}
	void CheckFilled()
	{
		Test->TestTrue(TEXT("Refresh fills the space below the expanded row without scrolling or resizing"), NextRowVisible());
		Test->TestFalse(TEXT("Fixed multi-row list settles at idle"), HasWake(Page.ToSharedRef()));
		Test->TestTrue(TEXT("Finite relayout does not continuously requery the integration source"), Reads <= 8);
	}
	void CheckStatus(const FString& Expected)
	{
		auto Status = Find(TEXT("NativeSettings.Maintenance.Status"));
		Test->TestTrue(TEXT("Stale action reports its checked no-write outcome"), Status && StaticCastSharedPtr<STextBlock>(Status)->GetText().ToString().StartsWith(Expected));
	}
	void Capture(const FString& Name)
	{
		TArray<FColor> Pixels; FIntVector Size;
		if (!FSlateApplication::Get().TakeScreenshot(Root.ToSharedRef(), Pixels, Size) || Size.X <= 0 || Size.Y <= 0 || Pixels.IsEmpty()) { Test->AddError(TEXT("Integration refresh capture failed.")); return; }
		const FString Path = FPaths::ProjectSavedDir() / TEXT("NativeChat") / (TEXT("settings-integration-refresh-") + Name + TEXT(".png"));
		IFileManager::Get().MakeDirectory(*FPaths::GetPath(Path), true);
		Test->TestTrue(TEXT("Integration refresh screenshot saved"), FImageUtils::SaveImageByExtension(*Path, FImageView(Pixels.GetData(), Size.X, Size.Y)));
	}
	void Cleanup()
	{
		if (bCleaned || !FSlateApplication::IsInitialized()) return; bCleaned = true;
		FSlateApplication::Get().ClearKeyboardFocus(EFocusCause::Cleared);
		if (Window) Window->SetContent(SNullWidget::NullWidget); Page.Reset(); Root.Reset();
		if (Window) FSlateApplication::Get().RequestDestroyWindow(Window.ToSharedRef()); Window.Reset();
		FSlateApplication::Get().SetApplicationScale(SavedScale);
		if (auto Focus = SavedFocus.Pin()) FSlateApplication::Get().SetKeyboardFocus(Focus);
	}
	FAutomationTestBase* Test;
	TArray<FNeoStackManagedExtension> Snapshot;
	TSharedPtr<SWindow> Window;
	TSharedPtr<SBox> Root;
	TSharedPtr<SWidget> Page;
	TWeakPtr<SWidget> SavedFocus;
	int32 Stage = 0, Reads = 0;
	float SavedScale = 1;
	bool bCleaned = false;
	double Started = FPlatformTime::Seconds(), Changed = Started;
};
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeIntegrationRefreshRenderTest, "NeoStack.NativeChat.IntegrationRefreshRendering", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)
bool FNativeIntegrationRefreshRenderTest::RunTest(const FString&)
{
	if (!NeoStackNativeChat::RequireNativeChatRendering(*this)) return false;
	if (!FSlateApplication::IsInitialized()) { AddError(TEXT("This test requires a rendered editor with Slate.")); return false; }
	ADD_LATENT_AUTOMATION_COMMAND(FNativeIntegrationRefreshCheck(this)); return true;
}
#endif
