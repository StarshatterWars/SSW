// Copyright 2026 Betide Studio. All Rights Reserved.
#include "NativeChat/Tests/NativeChatRenderingRequirements.h"
#include "NativeChat/NativeChatSettings.h"
#include "NativeChat/NativeChatBackgroundJobs.h"
#if WITH_DEV_AUTOMATION_TESTS
#include "NeoStackAIModule.h"
#include "NeoStackAuth.h"
#include "UserPreferencesSubsystem.h"
#include "Framework/Application/SlateApplication.h"
#include "Fonts/FontMeasure.h"
#include "Rendering/SlateRenderer.h"
#include "HAL/FileManager.h"
#include "ImageCore.h"
#include "ImageUtils.h"
#include "InputCoreTypes.h"
#include "Misc/AutomationTest.h"
#include "Misc/Paths.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/Layout/SExpandableArea.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SComboButton.h"
#include "Layout/ArrangedChildren.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Views/STableViewBase.h"
#include "Widgets/SWindow.h"
#include "Widgets/SNullWidget.h"
#include "Widgets/Text/STextBlock.h"

namespace
{
TSharedPtr<SWidget> FindSettingsWidget(const TSharedRef<SWidget>& Widget, const FName Tag, const FString& Type = FString())
{
	if ((!Tag.IsNone() && Widget->GetTag() == Tag) || (!Type.IsEmpty() && Widget->GetTypeAsString() == Type)) return Widget;
	FChildren* Children = Widget->GetChildren();
	for (int32 Index = 0; Index < Children->Num(); ++Index)
		if (auto Found = FindSettingsWidget(Children->GetChildAt(Index), Tag, Type)) return Found;
	return nullptr;
}
FSlateRect SettingsBounds(const TSharedRef<SWidget>& Widget)
{
	const auto& Geometry = Widget->GetCachedGeometry();
	return FSlateRect(Geometry.LocalToAbsolute(FVector2D::ZeroVector), Geometry.LocalToAbsolute(Geometry.GetLocalSize()));
}
void SettingsHorizontalOverflow(const TSharedRef<SWidget>& Widget, const FSlateRect& Bounds, float Tolerance, TArray<FString>& Errors, const FGeometry& Geometry)
{
	if (!Widget->GetVisibility().IsVisible()) return;
	const FSlateRect Rect(Geometry.LocalToAbsolute(FVector2D::ZeroVector), Geometry.LocalToAbsolute(Geometry.GetLocalSize()));
	if (Rect.Right > Rect.Left && (Rect.Left < Bounds.Left - Tolerance || Rect.Right > Bounds.Right + Tolerance))
	{
		Errors.Add(FString::Printf(TEXT("%s [%.0f..%.0f] outside [%.0f..%.0f]"), *Widget->GetTypeAsString(), Rect.Left, Rect.Right, Bounds.Left, Bounds.Right));
		return;
	}
	// Offscreen descendants retain old paint geometry after a resize. Arrange from
	// the current root allocation instead of treating their cached paint as current.
	FArrangedChildren Children(EVisibility::Visible);
	Widget->ArrangeChildren(Geometry, Children);
	for (int32 Index = 0; Index < Children.Num(); ++Index)
		SettingsHorizontalOverflow(Children[Index].Widget, Bounds, Tolerance, Errors, Children[Index].Geometry);
}
FVector2D SettingsArrangedSize(const TSharedRef<SWidget>& Root, const FGeometry& Geometry, const FName Tag)
{
	if (Root->GetTag() == Tag) return Geometry.GetLocalSize();
	FArrangedChildren Children(EVisibility::Visible); Root->ArrangeChildren(Geometry, Children);
	for (int32 I = 0; I < Children.Num(); ++I)
	{
		const FVector2D Found = SettingsArrangedSize(Children[I].Widget, Children[I].Geometry, Tag);
		if (Found.X > 0 && Found.Y > 0) return Found;
	}
	return FVector2D::ZeroVector;
}
TSharedPtr<SWidget> LastSettingsControl(const TSharedRef<SWidget>& Widget)
{
	if (!Widget->GetVisibility().IsVisible()) return nullptr;
	const FString Type = Widget->GetTypeAsString();
	TSharedPtr<SWidget> Last = Type == TEXT("SButton") || Type == TEXT("SCheckBox") || Type == TEXT("SEditableTextBox")
		|| Type == TEXT("SNativeDesignButton") || Type == TEXT("SNativeDesignSwitch")
		? TSharedPtr<SWidget>(Widget) : nullptr;
	FChildren* Children = Widget->GetChildren();
	for (int32 Index = 0; Index < Children->Num(); ++Index)
		if (auto Found = LastSettingsControl(Children->GetChildAt(Index))) Last = Found;
	return Last;
}

class FSettingsSectionsCheck final : public IAutomationLatentCommand
{
public:
	FSettingsSectionsCheck(FAutomationTestBase* InTest, TSharedRef<SWindow> InWindow, TSharedRef<SWidget> InSettings, int32 InOnlySection = -1)
		: Test(InTest), Window(InWindow), Settings(InSettings), OnlySection(InOnlySection)
	{
		SavedFocus = FSlateApplication::Get().GetKeyboardFocusedWidget();
		SavedScale = FSlateApplication::Get().GetApplicationScale();
		FSlateApplication::Get().SetApplicationScale(1.0f); if (OnlySection >= 0) Section = OnlySection; Resize(OnlySection >= 0 ? FVector2D(320,760) : FVector2D(640, 400));
	}
	~FSettingsSectionsCheck() { Cleanup(); }
	bool Update() override
	{
		const double Now = FPlatformTime::Seconds();
		if (Now - Started > 110) { Test->AddError(TEXT("Settings sections render test timed out.")); Cleanup(); return true; }
		if (Now - Changed < 0.4) return false;
		const FVector2D Actual = Settings->GetCachedGeometry().GetLocalSize();
		if (!Actual.Equals(Target, 4.0) && Now - Changed < 2)
		{
			if (!bAdjusted && Actual.X > 0 && Actual.Y > 0)
			{
				Window->Resize(Window->GetClientSizeInScreen() + (Target - Actual) * Window->GetDPIScaleFactor());
				bAdjusted = true;
			}
			return false;
		}
		if (!Navigation)
		{
			Navigation = FindSettingsWidget(Settings.ToSharedRef(), TEXT("NativeSettings.Navigation"));
			Body = FindSettingsWidget(Settings.ToSharedRef(), TEXT("NativeSettings.Body"));
			if (!Test->TestTrue(TEXT("Real settings shell exposes navigation and content"), Navigation && Body)) { Cleanup(); return true; }
			FSlateApplication::Get().SetKeyboardFocus(Navigation); Press(EKeys::Home); for (int32 I = 0; I < OnlySection; ++I) Press(EKeys::Down); Changed = Now; return false;
		}
		const FString Case = FString::Printf(TEXT("%s-%dx%d"), Names[Section], FMath::RoundToInt(Target.X), FMath::RoundToInt(Target.Y));
		if (!bScrolled)
		{
			if (bCheckReleased) Test->TestFalse(*FString::Printf(TEXT("%s releases the previous section and its owned work"), *Case), PreviousFactory.IsValid());
			const FString Type = Types[Section];
			Factory = FindSettingsWidget(Body.ToSharedRef(), NAME_None, Type);
			if (!Test->TestTrue(*FString::Printf(TEXT("%s constructs the real selected factory"), *Case), Factory.IsValid())) { Cleanup(); return true; }
			if (FString(Names[Section]) == TEXT("Advanced") && !bExpandedDeveloper)
			{
				const auto Developer = FindSettingsWidget(Factory.ToSharedRef(), "NativePluginSettings.Developer");
				if (Test->TestTrue(TEXT("Developer overrides use progressive disclosure"), Developer.IsValid()))
					StaticCastSharedPtr<SExpandableArea>(Developer)->SetExpanded(true);
				bExpandedDeveloper = true; Changed = Now; return false;
			}
			Test->TestTrue(*FString::Printf(TEXT("%s reaches requested window geometry"), *Case), Actual.Equals(Target, 4.0));
			if (Type == TEXT("SPluginSettingsPage"))
			{
				const auto Status = FindSettingsWidget(Factory.ToSharedRef(), "NativePluginSettings.Status");
				if (Test->TestTrue(TEXT("Save progress is persistently available"), Status.IsValid()))
					CheckInside(TEXT("Save status stays visible without scrolling"), Status.ToSharedRef(), Body.ToSharedRef());
			}
			CheckInside(Case + TEXT(" content stays inside settings"), Body.ToSharedRef(), Settings.ToSharedRef());
			TArray<FString> Overflow;
			SettingsHorizontalOverflow(Body.ToSharedRef(), SettingsBounds(Body.ToSharedRef()), 2 * Window->GetDPIScaleFactor(), Overflow, Body->GetCachedGeometry());
			Test->TestTrue(*FString::Printf(TEXT("%s arranged layout fits horizontally: %s"), *Case, *FString::Join(Overflow, TEXT("; "))), Overflow.IsEmpty());
			// Preserve the entry hierarchy as well as the scroll-to-last-control
			// check below. Bottom-only captures hide titles and first actions.
			if (FString(Names[Section]) == TEXT("Account") || FString(Names[Section]) == TEXT("Notifications")) CheckMigratedControls();
			if (OnlySection == 3 && MenuPhase < 2)
			{
				const auto Menu = StaticCastSharedPtr<SComboButton>(FindSettingsWidget(Factory.ToSharedRef(), "NativeSettings.Notifications.Sound.completionSound"));
				if (!Test->TestTrue(TEXT("Compact chooser exists"), Menu.IsValid())) { Cleanup(); return true; }
				if (MenuPhase == 0) { Menu->SetIsOpen(true); MenuPhase = 1; Changed = Now; return false; }
				const auto Popup = Menu->GetMenuWindow();
				if (Test->TestTrue(TEXT("Chooser opens its native popup"), Popup.IsValid()))
				{
					Test->TestTrue(TEXT("Popup retains the full sound asset editor"), FindSettingsWidget(Popup.ToSharedRef(), "NativeSettings.Notifications.SoundEditor.completionSound").IsValid());
					TArray<FColor> Pixels; FIntVector PixelSize;
					if (FSlateApplication::Get().TakeScreenshot(Popup.ToSharedRef(), Pixels, PixelSize) && !Pixels.IsEmpty())
					{
						const FString Path = FPaths::ProjectSavedDir() / TEXT("NativeChat") / (TEXT("notification-chooser-") + Case + TEXT(".png"));
						IFileManager::Get().MakeDirectory(*FPaths::GetPath(Path), true);
						Test->TestTrue(TEXT("Save chooser capture"), FImageUtils::SaveImageByExtension(*Path, FImageView(Pixels.GetData(), PixelSize.X, PixelSize.Y)));
					}
				}
				Menu->SetIsOpen(false); MenuPhase = 2; Changed = Now; return false;
			}
			if (FString(Names[Section]) == TEXT("Providers"))
			{
				for (FName Tag : {FName("NativeSettings.Provider.Picker"), FName("NativeSettings.Provider.Endpoint"), FName("NativeSettings.Provider.Save")})
				{
					const auto Control = FindSettingsWidget(Factory.ToSharedRef(), Tag);
					if (Test->TestTrue(TEXT("Provider selection and unsaved creation fields remain available"), Control.IsValid()))
						Test->TestTrue(TEXT("Provider form controls receive usable width"), SettingsArrangedSize(Body.ToSharedRef(), Body->GetCachedGeometry(), Tag).GetMin() > 0);
				}
			}
			if (FString(Names[Section]) == TEXT("Skills") || FString(Names[Section]) == TEXT("Integrations"))
			{
				const auto Search = FindSettingsWidget(Factory.ToSharedRef(), TEXT("NativeSettings.Maintenance.Search"));
				const auto Refresh = FindSettingsWidget(Factory.ToSharedRef(), TEXT("NativeSettings.Maintenance.Refresh"));
				Test->TestTrue(TEXT("Skill/integration search and refresh remain usable alongside the list"), Search && Refresh &&
					Search->GetCachedGeometry().GetLocalSize().X > 60 && Search->GetCachedGeometry().GetLocalSize().Y > 0 && Refresh->GetCachedGeometry().GetLocalSize().X > 0);
			}
			if(FString(Names[Section]) == TEXT("Skills"))
			{
				// Actual installed cards are optional in an empty project. When one
				// exists, preserve compact inline actions in the integrated page.
				if(const auto Row=FindSettingsWidget(Factory.ToSharedRef(),TEXT("NativeSettings.Skill.Row")))
				{
					const auto Preview=FindSettingsWidget(Row.ToSharedRef(),TEXT("NativeSettings.Skill.Preview"));
					const auto Open=FindSettingsWidget(Row.ToSharedRef(),TEXT("NativeSettings.Skill.Open"));
					if(Preview && Open)
					{
						Test->TestTrue(TEXT("Actual installed skill inspection controls have positive size"),Preview->GetCachedGeometry().GetLocalSize().X>0 && Preview->GetCachedGeometry().GetLocalSize().Y>0 && Open->GetCachedGeometry().GetLocalSize().X>0 && Open->GetCachedGeometry().GetLocalSize().Y>0);
						Test->TestTrue(TEXT("Actual installed skill keeps Preview and Open on one line"),FMath::IsNearlyEqual(SettingsBounds(Preview.ToSharedRef()).Top,SettingsBounds(Open.ToSharedRef()).Top,1.f));
					}
				}
			}
			if (FString(Names[Section]) == TEXT("Account") || FString(Names[Section]) == TEXT("Preferences") || FString(Names[Section]) == TEXT("Notifications") || FString(Names[Section]) == TEXT("Providers") || FString(Names[Section]) == TEXT("MCP") || FString(Names[Section]) == TEXT("Skills") || FString(Names[Section]) == TEXT("Integrations") || FString(Names[Section]) == TEXT("Help") || Type == TEXT("SPluginSettingsPage")) Capture(Case + TEXT("-top"));
			Scroll = FindSettingsWidget(Body.ToSharedRef(), NAME_None, TEXT("SScrollBox"));
			if (Scroll)
			{
				const auto Box = StaticCastSharedPtr<SScrollBox>(Scroll);
				LastScrollEnd = Box->GetScrollOffsetOfEnd(); StableEndSamples = 0; ScrollStarted = Now;
				Box->ScrollToEnd();
			}
			if (auto List = FindSettingsWidget(Body.ToSharedRef(), TEXT("NativeSettings.MaintenanceList")); List && List->GetVisibility().IsVisible())
			{
				Test->TestTrue(*FString::Printf(TEXT("%s list receives usable remaining height"), *Case), List->GetCachedGeometry().GetLocalSize().Y > 80);
				CheckInside(Case + TEXT(" list stays inside content"), List.ToSharedRef(), Body.ToSharedRef());
				StaticCastSharedPtr<STableViewBase>(List)->ScrollToBottom();
			}
			bScrolled = true; Changed = Now; return false;
		}
		// Scrolling is the only content interaction. No auth, provider mutation,
		// skill sync, integration toggle, update or crash submission is invoked.
		if (Scroll)
		{
			const auto Box = StaticCastSharedPtr<SScrollBox>(Scroll);
			const float End = Box->GetScrollOffsetOfEnd(), Offset = Box->GetScrollOffset();
			const bool bStableAtEnd = FMath::IsNearlyEqual(End, LastScrollEnd, 0.5f) && FMath::IsNearlyEqual(Offset, End, 0.5f);
			// ScrollToEnd is consumed once in SScrollBox::Tick. Readiness text and
			// deferred wrapping can enlarge the content after that tick. Require
			// two settled observations, then keep the actual control bounds check.
			if (!bStableAtEnd || StableEndSamples < 1)
			{
				if (Now - ScrollStarted < 3.0)
				{
					StableEndSamples = bStableAtEnd ? StableEndSamples + 1 : 0; LastScrollEnd = End;
					if (!bStableAtEnd) Box->ScrollToEnd();
					Changed = Now; return false;
				}
				Test->AddError(FString::Printf(TEXT("%s scroll end did not settle: offset %.2f, end %.2f, previous end %.2f"), *Case, Offset, End, LastScrollEnd));
			}
			if (auto Last = LastSettingsControl(Factory.ToSharedRef())) CheckInside(Case + TEXT(" final control is reachable by scrolling"), Last.ToSharedRef(), Body.ToSharedRef());
		}
		Capture(Case);
		if (OnlySection >= 0 && Scroll) StaticCastSharedPtr<SScrollBox>(Scroll)->ScrollToStart();
		PreviousFactory = Factory; Factory.Reset(); Scroll.Reset(); bCheckReleased = true;
		FSlateApplication::Get().SetKeyboardFocus(Navigation);
		bScrolled = false; bExpandedDeveloper = false;
		if (OnlySection >= 0)
		{
			bCheckReleased = false;
			if (++SizeIndex == 2) { Cleanup(); return true; }
			MenuPhase = 0; Resize(FVector2D(1024,760)); Changed = Now; return false;
		}
		if (++Section == UE_ARRAY_COUNT(Names))
		{
			Section = 0;
			if (++SizeIndex == 2) { Cleanup(); return true; }
			Resize(FVector2D(800, 640)); Press(EKeys::Home);
		}
		else Press(EKeys::Down);
		Changed = Now; return false;
	}
private:
	void CheckMigratedControls()
	{
		// Read the same existing service values as the page. Never sign in/out,
		// reload account data, change preferences or play audio to measure layout.
		if (FString(Names[Section]) == TEXT("Account"))
		{
			const auto SignIn = FindSettingsWidget(Factory.ToSharedRef(), TEXT("NativeSettings.Account.SignIn"));
			const auto SignOut = FindSettingsWidget(Factory.ToSharedRef(), TEXT("NativeSettings.Account.SignOut"));
			const auto Access = FindSettingsWidget(Factory.ToSharedRef(), TEXT("NativeSettings.Account.RefreshAccess"));
			const auto Reload = FindSettingsWidget(Factory.ToSharedRef(), TEXT("NativeSettings.Account.ReloadOrganizations"));
			const auto Organizations = FindSettingsWidget(Factory.ToSharedRef(), TEXT("NativeSettings.Account.Organizations"));
			if (!Test->TestTrue(TEXT("Account retains all actions and its organization selector"), SignIn && SignOut && Access && Reload && Organizations)) return;
			const auto& Auth = FNeoStackAIModule::GetAuthManager(); const auto& State = Auth.GetState();
			Test->TestEqual(TEXT("Sign out still follows the existing account/offline state"), SignOut->IsEnabled(), State.Status != ENeoStackAuthStatus::SignedOut || State.bUnreachable);
			Test->TestEqual(TEXT("Refresh access keeps the existing signed-in and request-pending gate"), Access->IsEnabled(), State.Status == ENeoStackAuthStatus::SignedIn && !Auth.IsEntitlementPending());
			Test->TestEqual(TEXT("Organization selector and reload action share the same current busy admission"), Reload->IsEnabled(), Organizations->IsEnabled());
			if (State.Status != ENeoStackAuthStatus::SignedIn)
				Test->TestFalse(TEXT("Unavailable organization controls remain disabled"), Reload->IsEnabled() || Organizations->IsEnabled());
			if (State.Status != ENeoStackAuthStatus::SignedOut || State.bUnreachable)
				Test->TestFalse(TEXT("Sign in stays disabled while signing in, signed in or reconnecting"), SignIn->IsEnabled());
			for (const FName Tag : {FName("NativeSettings.Account.Profile"), FName("NativeSettings.Account.Status"), FName("NativeSettings.Account.Usage"), FName("NativeSettings.Account.Operation")})
				Test->TestTrue(TEXT("Account identity, access/errors, usage and operation status remain in the real page"), FindSettingsWidget(Factory.ToSharedRef(), Tag).IsValid());
		}
		else
		{
			const auto* Preferences = UUserPreferencesSubsystem::Get();
			struct FToggle { const TCHAR* Key; bool UUserPreferencesSubsystem::* Member; };
			const FToggle Toggles[] = {
				{TEXT("onlyWhenUnfocused"), &UUserPreferencesSubsystem::bOnlyNotifyWhenUnfocused},
				{TEXT("notifyOnComplete"), &UUserPreferencesSubsystem::bNotifyOnTaskComplete},
				{TEXT("flashTaskbar"), &UUserPreferencesSubsystem::bFlashTaskbarOnComplete},
				{TEXT("playSound"), &UUserPreferencesSubsystem::bPlayCompletionSound},
				{TEXT("playPermissionSound"), &UUserPreferencesSubsystem::bPlayPermissionRequestSound}
			};
			for (const auto& Toggle : Toggles)
			{
				const auto Widget = FindSettingsWidget(Factory.ToSharedRef(), FName(*(FString(TEXT("NativeSettings.Notifications.Toggle.")) + Toggle.Key)));
				if (!Test->TestTrue(TEXT("Every notification boolean is a real native switch"), Widget && Widget->GetType() == FName("SNativeDesignSwitch"))) continue;
				const auto Switch = StaticCastSharedPtr<SCheckBox>(Widget);
				Test->TestEqual(TEXT("Notification switch admission preserves preference availability"), Switch->IsEnabled(), Preferences != nullptr);
				Test->TestTrue(TEXT("Each switch displays its original notification field without changing it"),
					Switch->GetCheckedState() == (Preferences && Preferences->*Toggle.Member ? ECheckBoxState::Checked : ECheckBoxState::Unchecked));
			}
			for (const TCHAR* Key : {TEXT("soundVolume"), TEXT("permissionSoundVolume")})
				Test->TestTrue(TEXT("Both existing volume controls remain reachable"), FindSettingsWidget(Factory.ToSharedRef(), FName(*(FString(TEXT("NativeSettings.Notifications.Volume.")) + Key))).IsValid());
			for (const TCHAR* Key : {TEXT("completionSound"), TEXT("errorSound"), TEXT("permissionRequestSound")})
				Test->TestTrue(TEXT("Every existing sound picker retains its explicit preview action"),
					FindSettingsWidget(Factory.ToSharedRef(), FName(*(FString(TEXT("NativeSettings.Notifications.Sound.")) + Key))).IsValid()
					&& FindSettingsWidget(Factory.ToSharedRef(), FName(*(FString(TEXT("NativeSettings.Notifications.Preview.")) + Key))).IsValid());
			Test->TestTrue(TEXT("Reload and asynchronous preview/save status remain visible in the page"),
				FindSettingsWidget(Factory.ToSharedRef(), TEXT("NativeSettings.Notifications.Reload")).IsValid()
				&& FindSettingsWidget(Factory.ToSharedRef(), TEXT("NativeSettings.Notifications.Status")).IsValid());
		}
	}
	void Press(const FKey& Key)
	{
		FKeyEvent Event(Key, FModifierKeysState(), 0, false, 0, 0);
		FSlateApplication::Get().ProcessKeyDownEvent(Event); FSlateApplication::Get().ProcessKeyUpEvent(Event);
	}
	void Resize(FVector2D Size)
	{
		Target = Size; bAdjusted = false; Changed = FPlatformTime::Seconds();
		Window->Resize(Size * Window->GetDPIScaleFactor());
	}
	void CheckInside(const FString& Message, const TSharedRef<SWidget>& Inner, const TSharedRef<SWidget>& Outer)
	{
		const auto A = SettingsBounds(Inner), B = SettingsBounds(Outer); const float Tolerance = 2 * Window->GetDPIScaleFactor();
		const bool bInside = A.Right > A.Left && A.Bottom > A.Top && A.Left >= B.Left - Tolerance && A.Right <= B.Right + Tolerance
			&& A.Top >= B.Top - Tolerance && A.Bottom <= B.Bottom + Tolerance;
		if (!bInside) Test->AddInfo(FString::Printf(TEXT("%s: inner [%g,%g..%g,%g], outer [%g,%g..%g,%g], tolerance %g"),
			*Message, A.Left, A.Top, A.Right, A.Bottom, B.Left, B.Top, B.Right, B.Bottom, Tolerance));
		Test->TestTrue(*Message, bInside);
	}
	void Capture(const FString& Case)
	{
		TArray<FColor> Pixels; FIntVector Size;
		const bool bCaptured = FSlateApplication::Get().TakeScreenshot(Settings.ToSharedRef(), Pixels, Size);
		Test->TestTrue(*FString::Printf(TEXT("%s renders real pixels"), *Case), bCaptured && Size.X > 0 && Size.Y > 0 && !Pixels.IsEmpty());
		if (!bCaptured || Size.X <= 0 || Size.Y <= 0 || Pixels.IsEmpty()) return;
		const FString Path = FPaths::ProjectSavedDir() / TEXT("NativeChat") / (TEXT("settings-") + Case.ToLower() + TEXT(".png"));
		IFileManager::Get().MakeDirectory(*FPaths::GetPath(Path), true);
		Test->TestTrue(*FString::Printf(TEXT("%s saves its rendered evidence"), *Case), FImageUtils::SaveImageByExtension(*Path, FImageView(Pixels.GetData(), Size.X, Size.Y)));
		Test->AddInfo(TEXT("Settings layout screenshot: ") + Path);
	}
	void Cleanup()
	{
		if (bCleaned || !FSlateApplication::IsInitialized()) return;
		bCleaned = true;
		FSlateApplication::Get().ClearKeyboardFocus(EFocusCause::Cleared);
		Factory.Reset(); Scroll.Reset(); Navigation.Reset(); Body.Reset();
		if (Window) Window->SetContent(SNullWidget::NullWidget);
		Settings.Reset();
		Test->TestFalse(TEXT("Closing settings releases the last selected section"), PreviousFactory.IsValid());
		if (Window) FSlateApplication::Get().RequestDestroyWindow(Window.ToSharedRef());
		Window.Reset(); FSlateApplication::Get().SetApplicationScale(SavedScale);
		if (auto Focus = SavedFocus.Pin()) FSlateApplication::Get().SetKeyboardFocus(Focus);
	}
	FAutomationTestBase* Test;
	TSharedPtr<SWindow> Window;
	TSharedPtr<SWidget> Settings, Navigation, Body, Factory, Scroll;
	TWeakPtr<SWidget> PreviousFactory, SavedFocus;
	const TCHAR* Names[14] = {TEXT("Account"), TEXT("Preferences"), TEXT("Privacy"), TEXT("Notifications"), TEXT("Providers"), TEXT("Agents"), TEXT("MCP"), TEXT("Indexing"), TEXT("Skills"), TEXT("Integrations"), TEXT("Crashes"), TEXT("About"), TEXT("Help"), TEXT("Advanced")};
	const TCHAR* Types[14] = {TEXT("SNativeAccountSettings"), TEXT("SNativePreferencesSettings"), TEXT("SPluginSettingsPage"), TEXT("SNativeNotificationSettings"), TEXT("SNativeProviderSettings"), TEXT("SNativeAgentSettings"), TEXT("SNativeMCPSettings"), TEXT("SNativeIndexingSettings"), TEXT("SNativeMaintenanceSettings"), TEXT("SNativeMaintenanceSettings"), TEXT("SNativeMaintenanceSettings"), TEXT("SNativeMaintenanceSettings"), TEXT("SNativeTutorialHelp"), TEXT("SPluginSettingsPage")};
	FVector2D Target;
	bool bExpandedDeveloper = false;
	float SavedScale = 1, LastScrollEnd = 0;
	int32 Section = 0, SizeIndex = 0, StableEndSamples = 0;
	int32 OnlySection = -1;
	int32 MenuPhase = 0;
	bool bAdjusted = false, bScrolled = false, bCheckReleased = false, bCleaned = false;
	double Started = FPlatformTime::Seconds(), Changed = Started, ScrollStarted = Started;
};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeNotificationCompactRenderTest, "NeoStack.NativeChat.Settings.NotificationsCompactRendering",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)
bool FNativeNotificationCompactRenderTest::RunTest(const FString&)
{
	if (!NeoStackNativeChat::RequireNativeChatRendering(*this)) return false;
	auto Settings = NeoStackNativeChat::BuildNativeChatSettings();
	auto Window = SNew(SWindow).Title(FText::FromString(TEXT("Notification settings narrow layout")))
		.ClientSize(FVector2D(320,760)).MinWidth(240).MinHeight(240)[Settings];
	FSlateApplication::Get().AddWindow(Window);
	ADD_LATENT_AUTOMATION_COMMAND(FSettingsSectionsCheck(this, Window, Settings, 3));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeAboutCompactRenderTest, "NeoStack.NativeChat.Settings.AboutCompactRendering",
 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)
bool FNativeAboutCompactRenderTest::RunTest(const FString&)
{
 if (!NeoStackNativeChat::RequireNativeChatRendering(*this)) return false;
 auto Settings = NeoStackNativeChat::BuildNativeChatSettings();
 auto Window = SNew(SWindow).Title(FText::FromString(TEXT("About compact settings"))).ClientSize(FVector2D(320,760)).MinWidth(240).MinHeight(240)[Settings];
 FSlateApplication::Get().AddWindow(Window);
 ADD_LATENT_AUTOMATION_COMMAND(FSettingsSectionsCheck(this, Window, Settings, 12));
 return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeProvidersCompactRenderTest, "NeoStack.NativeChat.Settings.ProvidersCompactRendering",
 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)
bool FNativeProvidersCompactRenderTest::RunTest(const FString&)
{
 if (!NeoStackNativeChat::RequireNativeChatRendering(*this)) return false;
 auto Settings = NeoStackNativeChat::BuildNativeChatSettings();
 auto Window = SNew(SWindow).Title(FText::FromString(TEXT("Providers compact settings"))).ClientSize(FVector2D(320,760)).MinWidth(240).MinHeight(240)[Settings];
 FSlateApplication::Get().AddWindow(Window);
 ADD_LATENT_AUTOMATION_COMMAND(FSettingsSectionsCheck(this, Window, Settings, 5));
 return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeAccountCompactRenderTest, "NeoStack.NativeChat.Settings.AccountCompactRendering",
 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)
bool FNativeAccountCompactRenderTest::RunTest(const FString&)
{
 if (!NeoStackNativeChat::RequireNativeChatRendering(*this)) return false;
 auto Settings = NeoStackNativeChat::BuildNativeChatSettings();
 auto Window = SNew(SWindow).Title(FText::FromString(TEXT("Account compact settings"))).ClientSize(FVector2D(320,760)).MinWidth(240).MinHeight(240)[Settings];
 FSlateApplication::Get().AddWindow(Window);
 ADD_LATENT_AUTOMATION_COMMAND(FSettingsSectionsCheck(this, Window, Settings, 0));
 return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeSettingsSectionsRenderTest, "NeoStack.NativeChat.SettingsSectionsRendering",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)
bool FNativeSettingsSectionsRenderTest::RunTest(const FString&)
{
	if (!NeoStackNativeChat::RequireNativeChatRendering(*this)) return false;
	if (!FSlateApplication::IsInitialized()) { AddError(TEXT("This test requires a live rendered editor with Slate.")); return false; }
	if (!TestTrue(TEXT("Settings background service is running"), NeoStackNativeChat::GetBackgroundJobs().IsRunning())) return false;
	auto Settings = NeoStackNativeChat::BuildNativeChatSettings();
	auto Window = SNew(SWindow).Title(FText::FromString(TEXT("Native settings sections render test")))
		.ClientSize(FVector2D(640, 400)).MinWidth(240).MinHeight(240)[Settings];
	FSlateApplication::Get().AddWindow(Window);
	ADD_LATENT_AUTOMATION_COMMAND(FSettingsSectionsCheck(this, Window, Settings));
	return true;
}

namespace
{
// Unlike the section sweep above, this checks first-open text height before
// scrolling or resizing can accidentally repair deferred AutoWrap layout.
class FIndexingSettingsFirstOpenCheck final : public IAutomationLatentCommand
{
public:
	FIndexingSettingsFirstOpenCheck(FAutomationTestBase* InTest, TSharedRef<SWindow> InWindow,
		TSharedRef<SWidget> InSettings, TWeakPtr<SWidget> InFocus)
		: Test(InTest), Window(InWindow), Settings(InSettings), SavedFocus(InFocus) {}
	~FIndexingSettingsFirstOpenCheck() { Cleanup(); }
	bool Update() override
	{
		const double Now = FPlatformTime::Seconds();
		if (Now - Started > 10) { Test->AddError(TEXT("First-open indexing layout did not settle without user input.")); Cleanup(); return true; }
		if (Now - Changed < 0.35) return false;
		if (!bSelected)
		{
			Test->TestTrue(TEXT("Established settings shell has normal editor-dialog width"), Settings->GetCachedGeometry().GetLocalSize().X >= 730 && Settings->GetCachedGeometry().GetLocalSize().X <= 880);
			if (!Test->TestTrue(TEXT("Select indexing in an already visible real settings shell"),
				NeoStackNativeChat::SelectNativeChatSettingsSectionForTest(Settings.ToSharedRef(), TEXT("Indexing")))) { Cleanup(); return true; }
			bSelected = true; Changed = Now; return false;
		}
		Page = FindSettingsWidget(Settings.ToSharedRef(), NAME_None, TEXT("SNativeIndexingSettings"));
		if (!Test->TestTrue(TEXT("First open constructed the actual indexing page"), Page.IsValid())) { Cleanup(); return true; }
		if (Page->HasActiveTimers()) return false;
		CheckTextHeight(bCheckedOnce ? TEXT("after idle") : TEXT("first open"));
		if (!bCheckedOnce)
		{
			TArray<FColor> Pixels; FIntVector Size;
			if (Test->TestTrue(TEXT("Capture first-open indexing before scroll or resize"), FSlateApplication::Get().TakeScreenshot(Settings.ToSharedRef(), Pixels, Size)) && !Pixels.IsEmpty())
			{
				const FString Path = FPaths::ProjectSavedDir() / TEXT("NativeChat/indexing-settings-first-open.png");
				IFileManager::Get().MakeDirectory(*FPaths::GetPath(Path), true);
				Test->TestTrue(TEXT("Save first-open indexing capture"), FImageUtils::SaveImageByExtension(*Path, FImageView(Pixels.GetData(), Size.X, Size.Y)));
			}
			bCheckedOnce = true; Changed = Now; return false;
		}
		Test->TestFalse(TEXT("First-open wrapping leaves no permanent active timer"), Page->HasActiveTimers());
		Cleanup(); return true;
	}
private:
	void CheckTextHeight(const TCHAR* Phase)
	{
		const auto Scroll = StaticCastSharedPtr<SScrollBox>(FindSettingsWidget(Page.ToSharedRef(), TEXT("NativeSettings.Indexing.Scroll")));
		if (!Test->TestTrue(TEXT("First-open indexing has its scroll viewport"), Scroll.IsValid())) return;
		Test->TestTrue(TEXT("No scroll is needed to settle first-open wrapping"), FMath::IsNearlyZero(Scroll->GetScrollOffset()));
		const auto Label = FindSettingsWidget(Page.ToSharedRef(), TEXT("NativeSettings.Indexing.Intro"));
		if (!Test->TestTrue(TEXT("Retrieval limitation remains visible"), Label.IsValid())) return;
		const auto Size = Label->GetCachedGeometry().GetLocalSize();
		Test->TestTrue(FString(Phase) + TEXT(" limitation stays single-line"), Size.Y > 0 && Size.Y <= 22);
		const auto Rect = SettingsBounds(Label.ToSharedRef()), View = SettingsBounds(Scroll.ToSharedRef());
		Test->TestTrue(TEXT("Limitation fits viewport"), Rect.Left >= View.Left - 1 && Rect.Right <= View.Right + 1);
		const auto Details = StaticCastSharedPtr<SExpandableArea>(FindSettingsWidget(Page.ToSharedRef(), TEXT("NativeSettings.Indexing.Details")));
		Test->TestTrue(TEXT("Diagnostics start collapsed"), Details.IsValid() && !Details->IsExpanded());
	}
	void Cleanup()
	{
		if (bCleaned) return; bCleaned = true;
		const TWeakPtr<SWidget> ReleasedPage = Page;
		Page.Reset();
		if (Window) Window->SetContent(SNullWidget::NullWidget);
		Settings.Reset();
		Test->TestFalse(TEXT("Closing settings releases indexing page and its wrap delegates"), ReleasedPage.IsValid());
		if (Window && FSlateApplication::IsInitialized()) FSlateApplication::Get().RequestDestroyWindow(Window.ToSharedRef());
		Window.Reset();
		if (auto Focus = SavedFocus.Pin(); Focus && FSlateApplication::IsInitialized()) FSlateApplication::Get().SetKeyboardFocus(Focus);
	}
	FAutomationTestBase* Test;
	TSharedPtr<SWindow> Window;
	TSharedPtr<SWidget> Settings, Page;
	TWeakPtr<SWidget> SavedFocus;
	double Started = FPlatformTime::Seconds(), Changed = Started;
	bool bSelected = false, bCheckedOnce = false, bCleaned = false;
};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeIndexingSettingsFirstOpenRenderTest, "NeoStack.NativeChat.IndexingFirstOpenRendering",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)
bool FNativeIndexingSettingsFirstOpenRenderTest::RunTest(const FString&)
{
	if (!NeoStackNativeChat::RequireNativeChatRendering(*this)) return false;
	if (!TestTrue(TEXT("First-open test requires a rendered Slate editor"), FSlateApplication::IsInitialized())) return false;
	const auto SavedFocus = FSlateApplication::Get().GetKeyboardFocusedWidget();
	auto Settings = NeoStackNativeChat::BuildNativeChatSettings();
	auto Window = SNew(SWindow).Title(FText::FromString(TEXT("Native indexing first-open test")))
		.ClientSize(FVector2D(806, 680)).MinWidth(240).MinHeight(240)[Settings];
	FSlateApplication::Get().AddWindow(Window);
	ADD_LATENT_AUTOMATION_COMMAND(FIndexingSettingsFirstOpenCheck(this, Window, Settings, SavedFocus));
	return true;
}
#endif
