// Copyright 2026 Betide Studio. All Rights Reserved.
#include "NativeChat/Tests/NativeChatFirstUseTestSupport.h"
#include "NativeChat/Tests/NativeChatRenderingRequirements.h"
#if WITH_DEV_AUTOMATION_TESTS
#include "Framework/Application/SlateApplication.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformTime.h"
#include "ImageCore.h"
#include "ImageUtils.h"
#include "InputCoreTypes.h"
#include "Misc/AutomationTest.h"
#include "Widgets/Layout/SExpandableArea.h"
#include "Misc/Paths.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SDPIScaler.h"
#include "Widgets/Layout/SScrollBox.h"
#include "NativeChat/NativeChatStyle.h"
#include "NativeChat/NativeChatFirstUseLayout.h"
#include "NativeChat/Tests/NativeChatOnboardingTestSupport.h"
#include "Misc/FileHelper.h"
#include "SlateGlobals.h"

namespace NeoStackNativeChat::FirstUseTests
{
namespace
{
TSharedPtr<SScrollBox> FirstUseScroll(const TSharedRef<SWidget>& Widget)
{
	if (Widget->GetType() == FName("SScrollBox")) return StaticCastSharedRef<SScrollBox>(Widget);
	for (int32 I = 0; I < Widget->GetChildren()->Num(); ++I)
		if (const auto Found = FirstUseScroll(Widget->GetChildren()->GetChildAt(I))) return Found;
	return {};
}
}
class FRendering final : public IAutomationLatentCommand
{
public:
	explicit FRendering(FAutomationTestBase* InTest) : Test(InTest)
	{
		SavedFocus = FSlateApplication::Get().GetKeyboardFocusedWidget();
		F = MakeShared<FFixture>();
		if (!Jobs.Start(1, 4)) { Test->AddError(TEXT("Owned first-use readiness worker could not start.")); return; }
		F->Jobs = &Jobs;
		F->Initialize([](const TSharedRef<SWindow>& Settings, bool bNew)
		{ if (bNew) FSlateApplication::Get().AddWindow(Settings, true); else Settings->BringToFront(); });
		Front = F->Build(); Scroll = FirstUseScroll(Front.ToSharedRef());
		Root = SNew(SDPIScaler).DPIScale(1.f)
			[SNew(SBorder).BorderImage(&FNativeChatStyle::Get().Panel).Padding(20)[Front.ToSharedRef()]];
		Window = SNew(SWindow).Title(FText::FromString(TEXT("Owned guided first-use fixture"))).ClientSize(FVector2D(320, 480))[Root.ToSharedRef()];
		FSlateApplication::Get().AddWindow(Window.ToSharedRef(), true);
	}
	~FRendering() { Cleanup(); }
	bool Update() override
	{
		if (!Window) { Cleanup(); return true; }
		if (FPlatformTime::Seconds() - Started > 25)
		{
			Test->AddError(FString::Printf(TEXT("First-use rendering deadline at stage %d, menus=%d, appRoutes=%d, scroll=%.1f."),
				Stage, F->Menus, F->AppRoutes, Scroll ? Scroll->GetScrollOffset() : -1.f));
			Capture(TEXT("failure")); return Finish();
		}
		if (GFrameCounter < SettleAfter) return false;
		switch (Stage)
		{
		case 0:
		{
			const auto Start = Control("NativeChat.FirstUse.Start"), Skip = Control("NativeChat.FirstUse.Skip");
			if (!Start || Start->GetCachedGeometry().GetLocalSize().X <= 0) return false;
			if (!Bounds(Start) || !Bounds(Skip) || !Bounds(Control("NativeChat.FirstUse.Help"))
				|| !Bounds(Control("NativeChat.Design.Heading.Title")) || !Bounds(Control("NativeChat.Design.Heading.Description"))) return Finish();
			Test->TestFalse(TEXT("Welcome keeps tutorials in Help"), Control("NativeTutorial.Overview").IsValid());
			Test->TestEqual(TEXT("Welcome does not perform external work or agent lookup"), F->ExternalOpens + F->Reads + F->Menus + F->ConnectionSteps, 0);
			if (!Focus(Skip) || !Test->TestTrue(TEXT("Workspace entry focuses current welcome action"), FocusNativeChatFirstUse(Front.ToSharedRef()))
				|| !Test->TestTrue(TEXT("Workspace entry actually transfers focus to Get started"), FSlateApplication::Get().GetKeyboardFocusedWidget() == Start)) return Finish();
			Front->SetEnabled(false);
			Test->TestFalse(TEXT("A disabled first-use surface cannot accept focus"), FocusNativeChatFirstUse(Front.ToSharedRef()));
			Front->SetEnabled(true);
			Capture(TEXT("welcome-320"));
			F->Width = 984.f; Window->Resize(FVector2D(1024, 720) * Window->GetDPIScaleFactor());
			break;
		}
		case 1:
		{
			if (Root->GetCachedGeometry().GetLocalSize().X < 1010) return false;
			const auto Start = Control("NativeChat.FirstUse.Start"), Skip = Control("NativeChat.FirstUse.Skip");
			if (!Bounds(Start) || !Bounds(Skip) || !Bounds(Control("NativeChat.FirstUse.Help"))) return Finish();
			Test->TestTrue(TEXT("Wide welcome primary remains in the compact centered column"),
				Start->GetCachedGeometry().GetLocalSize().X <= 420.1f);
			Test->TestTrue(TEXT("Welcome actions have equal width"), FMath::IsNearlyEqual(
				float(Start->GetCachedGeometry().GetLocalSize().X), float(Skip->GetCachedGeometry().GetLocalSize().X), .1f));
			Capture(TEXT("welcome-1024"));
			if (!Focus(Start)) return Finish();
			const FKeyEvent Tab(EKeys::Tab, FModifierKeysState(), 0, false, 0, 0);
			Test->TestTrue(TEXT("Tab uses native navigation"), FSlateApplication::Get().ProcessKeyDownEvent(Tab));
			FSlateApplication::Get().ProcessKeyUpEvent(Tab);
			Test->TestTrue(TEXT("Welcome keyboard order reaches Skip after primary Start"), FSlateApplication::Get().GetKeyboardFocusedWidget() == Skip);
			if (!Press(Skip)) return Finish();
			break;
		}
		case 2:
			if (!Bounds(Control("NativeChat.FirstUse.Resume")) || !Bounds(Control("NativeChat.FirstUse.NativeRoute"))) return Finish();
			Test->TestTrue(TEXT("Skip shows truthful paused state with recovery"), F->Journey->View().bPaused);
			if (!Test->TestTrue(TEXT("Returning to paused setup focuses its current recovery action"), FocusNativeChatFirstUse(Front.ToSharedRef()))
				|| !Test->TestTrue(TEXT("Resume owns real keyboard focus, not the retired welcome action"), FSlateApplication::Get().GetKeyboardFocusedWidget() == Control("NativeChat.FirstUse.Resume"))) return Finish();
			if (!Press(Control("NativeChat.FirstUse.Resume"))) return Finish();
			break;
		case 3:
			Test->TestTrue(TEXT("Resume mounts the actual guided onboarding"), Control("NativeOnboarding.Journey").IsValid());
			Test->TestTrue(TEXT("Fixture observes no actual installed apps"), F->Journey->InstalledChoices().IsEmpty());
			if (!Test->TestTrue(TEXT("The mounted guided page accepts focus through the same entry point"), FocusNativeChatFirstUse(Front.ToSharedRef()))) return Finish();
			Test->TestTrue(TEXT("Guided focus belongs to the current enabled situation control"), FSlateApplication::Get().GetKeyboardFocusedWidget() == Control("NativeOnboarding.Situation.0"));
			if (!Focus(Control("NativeOnboarding.Later"), false)) return Finish(); // real focus navigation scrolls the long choice page
			break;
		case 4:
			if (!Bounds(Control("NativeOnboarding.Later")) || !Press(Control("NativeOnboarding.Later"))) return Finish();
			break;
		case 5:
			if (!Press(Control("NativeChat.FirstUse.NativeRoute"))) return Finish();
			F->Width = 272.f; Window->Resize(FVector2D(320, 480) * Window->GetDPIScaleFactor());
			break;
		case 6:
		{
			const auto Native = Control("NativeChat.FirstUse.Native");
			if (Root->GetCachedGeometry().GetLocalSize().X > 330 || !Native || Native->GetCachedGeometry().GetLocalSize().X < 200) return false;
			if (!Bounds(Native) || !Bounds(Control("NativeChat.FirstUse.Back"))) return Finish();
			Capture(TEXT("native-picker-320"));
			if (!Press(Focusable(Native.ToSharedRef()))) return Finish();
			Test->TestEqual(TEXT("Keyboard opens the actual native agent combo"), F->Menus, 1);
			if (!Test->TestTrue(TEXT("Menu receives the exact current origin"), F->LastMenu && F->LastMenuVisit.Get())) return Finish();
			OldCloud = MenuAction(F->LastMenu.ToSharedRef(), TEXT("NeoStack Cloud"));
			Test->TestTrue(TEXT("Ready agent remains actionable in this visit"), OldCloud.CanExecute());
			Test->TestEqual(TEXT("Opening menu does not start a chat or sign in"), F->Starts + F->Setups, 0);
			FSlateApplication::Get().DismissAllMenus();
			if (!Press(Control("NativeChat.FirstUse.Back"))) return Finish();
			break;
		}
		case 7:
		{
			const int32 Reads = F->Reads;
			OldCloud.ExecuteAction.ExecuteIfBound();
			Test->TestFalse(TEXT("Native Back retires the old menu origin"), OldCloud.CanExecute());
			Test->TestEqual(TEXT("Old menu refuses before agent configuration lookup"), F->Reads, Reads);
			if (!Focus(Control("NativeOnboarding.Later"), false)) return Finish();
			break;
		}
		case 8:
			if (!Bounds(Control("NativeOnboarding.Later")) || !Press(Control("NativeOnboarding.Later"))) return Finish();
			break;
		case 9:
			if (!Press(Control("NativeChat.FirstUse.Help"))) return Finish();
			break;
		case 10:
			Test->TestTrue(TEXT("Help presents real tutorials plus the shared route guide"), Control("NativeSettings.Content.Help") && Control("NativeSettings.Client.Choices"));
			if (!Focus(Control("NativeChat.FirstUse.Back"), false)) return Finish();
			break;
		case 11:
			if (!Bounds(Control("NativeChat.FirstUse.Back"))) return Finish();
			Capture(TEXT("help-top-320"));
			if (!Focus(Control("NativeChat.FirstUse.App"), false)) return Finish();
			break;
		case 12:
			if (!Bounds(Control("NativeChat.FirstUse.App"))) return Finish();
			Test->TestTrue(TEXT("Native focus scrolls the long Help page to manage connections"), Scroll && Scroll->GetScrollOffset() > 0);
			Capture(TEXT("help-connections-320"));
			RetainedApp = StaticCastSharedPtr<SButton>(Control("NativeChat.FirstUse.App"));
			if (!Press(RetainedApp)) return Finish();
			if (!Test->TestTrue(TEXT("Manage connections opened its owned shell"), F->Shell.IsValid())) return Finish();
			Test->TestEqual(TEXT("Actual settings routing selects Apps & connections"), NativeChatSettingsSectionForTest(F->Shell.ToSharedRef()), FName("MCP"));
			break;
		case 13:
		{
			const auto Connections = F->Connections.Pin(); if (!Connections) return false;
			if (NativeClientCheckPendingForTest(Connections.ToSharedRef())) return false;
			const auto Status = StaticCastSharedPtr<STextBlock>(Find(Connections.ToSharedRef(), "NativeSettings.Client.Status"));
			const auto Details = StaticCastSharedPtr<SExpandableArea>(Find(Connections.ToSharedRef(), "NativeSettings.Client.Details"));
			if (!Test->TestTrue(TEXT("Connection diagnostics remain behind one disclosure"), Details.IsValid())) return Finish();
			if (!Details->IsExpanded()) { Details->SetExpanded(true); return false; }
			const auto Detail = StaticCastSharedPtr<STextBlock>(Find(Connections.ToSharedRef(), "NativeSettings.Client.Detail"));
			Test->TestTrue(TEXT("Only owned synthetic file evidence is shown"), Status && Status->GetText().ToString() == TEXT("App file found"));
			Test->TestTrue(TEXT("Installed file never claims sign-in or project tool-use verification"), Detail && Detail->GetText().ToString().Contains(TEXT("still need to be verified")));
			F->CloseSettings(); Window->BringToFront();
			Root->SetDPIScale(1.25f); F->Width = 344.f;
			Window->Resize(FVector2D(480, 600) * Window->GetDPIScaleFactor());
			if (!Focus(RetainedApp)) return Finish();
			break;
		}
		case 14:
			if (Root->GetCachedGeometry().GetLocalSize().X < 470 || Front->GetCachedGeometry().GetAccumulatedLayoutTransform().GetScale() < 1.2f) return false;
			if (!Bounds(RetainedApp)) return Finish();
			Capture(TEXT("help-480-dpi125"));
			Test->TestEqual(TEXT("No app handoff, provider action, verification or task was requested"), F->ExternalOpens + F->Verifications + F->Tasks + F->ConnectionSteps + F->Starts + F->Setups, 0);
			F->State.bHasSession = true;
			break;
		case 15:
			Test->TestFalse(TEXT("An empty active/resumed chat suppresses first-use controls"), Front->GetVisibility().IsVisible());
			FSlateApplication::Get().ClearKeyboardFocus(EFocusCause::Cleared);
			Test->TestFalse(TEXT("A hidden first-use owner cannot reclaim keyboard focus"), FocusNativeChatFirstUse(Front.ToSharedRef()));
			Test->TestFalse(TEXT("Hidden focus refusal leaves focus unchanged"), FSlateApplication::Get().GetKeyboardFocusedWidget().IsValid());
			RetainedApp->SimulateClick();
			Test->TestEqual(TEXT("Hidden retained action cannot replace the selected chat"), F->AppRoutes, 1);
			F->State.bHasSession = false; F->Stop(); RetainedApp->SimulateClick();
			Test->TestEqual(TEXT("Stopped retained action cannot reopen setup"), F->AppRoutes, 1);
			Test->TestFalse(TEXT("A stopped retained first-use surface cannot accept focus"), FocusNativeChatFirstUse(Front.ToSharedRef()));
			{
				TSharedPtr<SWidget> Retiring;
				const auto Current = TAttribute<bool>::CreateLambda([&Retiring]
				{ if (Retiring) ShutdownNativeChatFirstUse(Retiring.ToSharedRef()); return true; });
				Retiring = BuildNativeChatFirstUse(Current, 272.f, {}, {}, F->Journey);
				const uint64 Before = F->Journey->Target().Generation;
				Test->TestFalse(TEXT("Reentrant retirement during current-owner admission refuses focus"), FocusNativeChatFirstUse(Retiring.ToSharedRef()));
				Test->TestFalse(TEXT("Reentrant retirement never publishes focus"), FSlateApplication::Get().GetKeyboardFocusedWidget().IsValid());
				Test->TestEqual(TEXT("Only the explicit shutdown retires the journey target"), F->Journey->Target().Generation, Before + uint64(1));
			}
			Test->TestEqual(TEXT("Six real narrow/normal/help/DPI captures were saved"), Captures, 6);
			return Finish();
		}
		++Stage; SettleAfter = GFrameCounter + 2; return false;
	}
private:
	TSharedPtr<SWidget> Control(FName Tag) const { return Find(Front.ToSharedRef(), Tag); }
	bool Bounds(const TSharedPtr<SWidget>& Widget)
	{
		if (!Widget) return Test->TestTrue(TEXT("Current first-use action exists"), false);
		const auto& Outer = Root->GetCachedGeometry(); const auto& G = Widget->GetCachedGeometry();
		const auto A = Outer.AbsoluteToLocal(G.LocalToAbsolute(FVector2D::ZeroVector));
		const auto B = Outer.AbsoluteToLocal(G.LocalToAbsolute(G.GetLocalSize()));
		const bool bFits = A.X >= 0 && A.Y >= 0 && B.X <= Outer.GetLocalSize().X + 1 && B.Y <= Outer.GetLocalSize().Y + 1
			&& G.GetLocalSize().X > 0 && G.GetLocalSize().Y >= (Widget->SupportsKeyboardFocus() ? 24.f : 1.f);
		if (!bFits)
		{
			Test->AddInfo(FString::Printf(TEXT("First-use bounds stage=%d tag=%s topLeft=(%.1f,%.1f) bottomRight=(%.1f,%.1f) viewport=(%.1f,%.1f) local=(%.1f,%.1f) desired=(%.1f,%.1f) scroll=%.1f focused=%d."),
				Stage, *Widget->GetTag().ToString(), A.X, A.Y, B.X, B.Y, Outer.GetLocalSize().X, Outer.GetLocalSize().Y,
				G.GetLocalSize().X, G.GetLocalSize().Y, Widget->GetDesiredSize().X, Widget->GetDesiredSize().Y,
				Scroll ? Scroll->GetScrollOffset() : -1.f, FSlateApplication::Get().GetKeyboardFocusedWidget() == Widget));
			Capture(FString::Printf(TEXT("bounds-failure-stage-%d"), Stage));
		}
		return Test->TestTrue(TEXT("Actual action is within narrow/DPI viewport with usable height"), bFits);
	}
	bool Focus(const TSharedPtr<SWidget>& Widget, bool bRequireLayout = true)
	{
		// Off-screen descendants may not have painted yet. Seek their real native
		// focus first; the following stage requires actual scrolled geometry before
		// activating. Never fabricate layout or set a scroll offset in the fixture.
		if (!Test->TestTrue(TEXT("Exact current action is enabled and focusable"), Widget && Widget->IsEnabled() && Widget->SupportsKeyboardFocus()
			&& (!bRequireLayout || Widget->GetCachedGeometry().GetLocalSize().X > 0))) return false;
		FSlateApplication::Get().SetKeyboardFocus(Widget);
		return Test->TestTrue(TEXT("Exact current action owns keyboard focus"), FSlateApplication::Get().GetKeyboardFocusedWidget() == Widget);
	}
	bool Press(const TSharedPtr<SWidget>& Widget)
	{
		if (!Bounds(Widget) || !Focus(Widget)) return false;
		const FKeyEvent Key(EKeys::Enter, FModifierKeysState(), 0, false, 0, 0);
		const bool Down = FSlateApplication::Get().ProcessKeyDownEvent(Key), Up = FSlateApplication::Get().ProcessKeyUpEvent(Key);
		return Test->TestTrue(TEXT("Native Enter is handled"), Down && Up);
	}
	void Capture(const FString& Name)
	{
		if (!Root) return;
		TArray<FColor> Pixels; FIntVector Size;
		if (!Test->TestTrue(TEXT("First-use screenshot has actual renderer pixels"), FSlateApplication::Get().TakeScreenshot(Root.ToSharedRef(), Pixels, Size) && Size.X > 0 && Size.Y > 0 && !Pixels.IsEmpty())) return;
		const FString Path = FPaths::ProjectSavedDir() / TEXT("Automation/NativeFirstUseRendering") / (TEXT("first-use-") + Name + TEXT(".png"));
		IFileManager::Get().MakeDirectory(*FPaths::GetPath(Path), true);
		if (Test->TestTrue(TEXT("Owned first-use screenshot written"), FImageUtils::SaveImageByExtension(*Path, FImageView(Pixels.GetData(), Size.X, Size.Y)))) ++Captures;
	}
	bool Finish() { Cleanup(); return true; }
	void Cleanup()
	{
		if (bCleaned) return; bCleaned = true;
		if (FSlateApplication::IsInitialized()) { FSlateApplication::Get().DismissAllMenus(); FSlateApplication::Get().ClearKeyboardFocus(EFocusCause::Cleared); }
		if (F) F->Stop();
		if (Window) Window->SetContent(SNullWidget::NullWidget);
		RetainedApp.Reset(); Front.Reset(); Scroll.Reset(); Root.Reset(); F.Reset(); Jobs.Shutdown();
		if (Window && FSlateApplication::IsInitialized()) FSlateApplication::Get().RequestDestroyWindow(Window.ToSharedRef());
		Window.Reset();
		if (FSlateApplication::IsInitialized()) if (const auto Focused = SavedFocus.Pin())
			if (FSlateApplication::Get().FindWidgetWindow(Focused.ToSharedRef())) FSlateApplication::Get().SetKeyboardFocus(Focused);
	}
	FAutomationTestBase* Test;
	FNativeChatBackgroundJobs Jobs;
	TSharedPtr<FFixture> F;
	TSharedPtr<SWindow> Window;
	TSharedPtr<SDPIScaler> Root;
	TSharedPtr<SScrollBox> Scroll;
	TSharedPtr<SWidget> Front;
	TSharedPtr<SButton> RetainedApp;
	TWeakPtr<SWidget> SavedFocus;
	FUIAction OldCloud;
	double Started = FPlatformTime::Seconds();
	uint64 SettleAfter = GFrameCounter + 2;
	int32 Stage = 0, Captures = 0;
	bool bCleaned = false;
};
// Geometry is sampled from the first actual paint, after the production child
// tree painted. There is no fixture SlatePrepass or guessed body width. PNGs
// are captured after settling; first-paint geometry is in the log.
struct FPageGeometry
{
	bool Seen = false;
	uint64 Frame = 0, Measures = 0;
	float Width = 0, ScrollEnd = 0, ScrollOffset = 0;
	TMap<FName, FVector4> Bounds;
};
struct FPageProbeState
{
	TWeakPtr<SWidget> Front;
	FPageGeometry First;
	float ExpectedViewportWidth = 0;
};
FPageGeometry ReadPage(const TSharedRef<SWidget>& Front, TFunctionRef<FGeometry(const TSharedRef<SWidget>&)> GeometryOf)
{
	FPageGeometry Result;
	const auto State = NativeFirstUseLayoutForTest(Front);
	Result.Seen = true; Result.Frame = GFrameCounter; Result.Measures = State.WidthMeasures; Result.Width = State.ContentWidth;
	if (const auto Scroll = FirstUseScroll(Front))
	{ Result.ScrollEnd = Scroll->GetScrollOffsetOfEnd(); Result.ScrollOffset = Scroll->GetScrollOffset(); }
	for (FName Tag : {FName("NativeChat.FirstUse.Content"), FName("NativeChat.FirstUse.Scroll"), FName("NativeChat.FirstUse.ScrollbarLane"), FName("NativeChat.Design.Heading.Title"), FName("NativeChat.Design.Heading.Description"),
		FName("NativeChat.FirstUse.Start"), FName("NativeChat.FirstUse.Skip"), FName("NativeOnboarding.Progress"),
		FName("NativeOnboarding.Recommendation"), FName("NativeOnboarding.Footer"), FName("NativeChat.Design.SettingCopy"),
		FName("NativeSettings.Client.Status"), FName("NativeConnect.Status"), FName("NativeOnboarding.Continue"),
		FName("NativeOnboarding.Status"), FName("NativeOnboarding.Prompt"), FName("NativeOnboarding.Handoffs"), FName("NativeOnboarding.RestartCheck"),
		FName("NativeOnboarding.OptionalContent"), FName("NativeTutorial.ClaudeCode")})
	{
		if (const auto Widget = Find(Front, Tag))
		{
			// FindChildGeometry also resolves offscreen/footer allocations, which are
			// part of the scroll extent even when the renderer culled their painting.
			const FGeometry G = GeometryOf(Widget.ToSharedRef());
			const FVector2D A = Front->GetCachedGeometry().AbsoluteToLocal(G.LocalToAbsolute(FVector2D::ZeroVector));
			Result.Bounds.Add(Tag, FVector4(A.X, A.Y, G.GetLocalSize().X, G.GetLocalSize().Y));
		}
	}
	return Result;
}
class SWholeFirstUsePaintProbe final : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SWholeFirstUsePaintProbe) {} SLATE_DEFAULT_SLOT(FArguments, Content) SLATE_END_ARGS()
	void Construct(const FArguments& Args, TSharedRef<FPageProbeState> InState)
	{ State = InState; SetCanTick(false); ChildSlot[Args._Content.Widget]; }
	FPageGeometry Measure() const
	{
		const auto Front = State->Front.Pin();
		return Front ? ReadPage(Front.ToSharedRef(), [this](const TSharedRef<SWidget>& Widget)
			{ return FindChildGeometry(GetCachedGeometry(), Widget); }) : FPageGeometry();
	}
	int32 OnPaint(const FPaintArgs& Args, const FGeometry& Geometry, const FSlateRect& Culling,
		FSlateWindowElementList& Elements, int32 Layer, const FWidgetStyle& Style, bool Enabled) const override
	{
		const int32 Result = SCompoundWidget::OnPaint(Args, Geometry, Culling, Elements, Layer, Style, Enabled);
		if (!State->First.Seen)
			if (const auto Front = State->Front.Pin(); Front && FMath::IsNearlyEqual(
				static_cast<float>(Front->GetCachedGeometry().GetLocalSize().X), State->ExpectedViewportWidth, 1.f))
				State->First = Measure();
		return Result;
	}
private:
	TSharedPtr<FPageProbeState> State;
};
class FWholeFirstPaint final : public IAutomationLatentCommand
{
public:
	explicit FWholeFirstPaint(FAutomationTestBase* InTest) : Test(InTest) {}
	~FWholeFirstPaint() { Cleanup(); }
	bool Update() override
	{
		if (!Started)
		{
			Started = FPlatformTime::Seconds(); SavedFocus = FSlateApplication::Get().GetKeyboardFocusedWidget();
			SavedInvalidation = GSlateEnableGlobalInvalidation; Build(); return false;
		}
		if (FPlatformTime::Seconds() - Started > 60)
		{ Test->AddError(FString::Printf(TEXT("Whole first-use first-paint timeout mode=%d stage=%d first=%d."), Mode, Stage, State && State->First.Seen)); Cleanup(); return true; }
		if (!State || !State->First.Seen || GFrameCounter < State->First.Frame + 4) return false;
		if (Stage == 5)
		{
			// This first mount legitimately changes from Checking to Prepared as
			// owned jobs complete. Do not compare two different content states.
			if (!F->Journey->View().bSetupPrepared || !Connections || NativeClientCheckPendingForTest(Connections.ToSharedRef())) return false;
			Test->TestTrue(TEXT("Actual selected setup worker has settled, without proof"), !F->Journey->View().bProjectVerified);
			Reset(280.f); F->Width = 520.f; Root->SetDPIScale(1.f); Window->Resize(FVector2D(320,480) * Window->GetDPIScaleFactor());
			++Stage; return false;
		}
		Check();
		switch (Stage)
		{
		case 0:
		{
			// Same-width child replacement through the real primary action.
			const auto Start = Find(Front.ToSharedRef(), "NativeChat.FirstUse.Start");
			if (!Test->TestTrue(TEXT("First-frame primary action is actually enabled/focusable"), Start && Start->IsEnabled() && Start->SupportsKeyboardFocus())) { Cleanup(); return true; }
			Reset(State->ExpectedViewportWidth); FSlateApplication::Get().SetKeyboardFocus(Start);
			const FKeyEvent Key(EKeys::Enter, FModifierKeysState(), 0, false, 0, 0);
			Test->TestTrue(TEXT("First-frame Enter opens Choose"), FSlateApplication::Get().ProcessKeyDownEvent(Key));
			Test->TestTrue(TEXT("First-frame Enter release is handled"), FSlateApplication::Get().ProcessKeyUpEvent(Key));
			break;
		}
		case 1:
			Test->TestTrue(TEXT("Actual whole Choose page was mounted without external discovery"), Find(Front.ToSharedRef(), "NativeOnboarding.Progress").IsValid());
			Reset(600.f); Window->Resize(FVector2D(640, 720) * Window->GetDPIScaleFactor()); break;
		case 2:
			// DPI and window size change after the same page's cache is warm.
			Reset(344.f); Root->SetDPIScale(1.25f); Window->Resize(FVector2D(480, 600) * Window->GetDPIScaleFactor()); break;
		case 3:
			// Bound maximum changes with no window/DPI change. The registered
			// viewport attribute must invalidate and recompute the real subtree.
			Reset(344.f); F->Width = 300.f; break;
		case 4:
			Test->TestEqual(TEXT("No model/service work is manufactured by layout"), F->ExternalOpens + F->Reads + F->Menus + F->ConnectionSteps + F->Verifications + F->Tasks, 0);
			// Mount the real selected CLI setup panels, with purely synthetic jobs.
			Reset(State->ExpectedViewportWidth);
			Test->TestTrue(TEXT("Selected CLI route enters the real Connect page"), F->Journey->Choose(ENativeOnboardingRoute::ClaudeCodeCLI, F->Journey->Target())); break;
		case 6:
			Test->TestTrue(TEXT("Prepared guided step exposes Continue and no duplicate Connect or sign-in line"), Find(Front.ToSharedRef(), "NativeOnboarding.Continue") && !Find(Front.ToSharedRef(), "NativeConnect.Connect") && !Find(Front.ToSharedRef(), "NativeSettings.Client.Detail"));
			Reset(600.f); Window->Resize(FVector2D(640,720) * Window->GetDPIScaleFactor()); break;
		case 7:
			Reset(344.f); Root->SetDPIScale(1.25f); Window->Resize(FVector2D(480,600) * Window->GetDPIScaleFactor()); break;
		case 8:
			Reset(State->ExpectedViewportWidth);
			Test->TestTrue(TEXT("Explicit transition mounts Verify without issuing a challenge"), F->Journey->Continue(F->Journey->Target())); break;
		case 9:
			Test->TestTrue(TEXT("Whole Verify has its current handoff and no manufactured proof"), Find(Front.ToSharedRef(), "NativeOnboarding.Verify") && !F->Journey->View().bProjectVerified);
			Reset(280.f); Root->SetDPIScale(1.f); Window->Resize(FVector2D(320,480) * Window->GetDPIScaleFactor()); break;
		case 10:
			Reset(State->ExpectedViewportWidth);
			Test->TestTrue(TEXT("Explicit skip opens the honest FirstTask recovery state"), F->Journey->Skip(F->Journey->Target())); break;
		case 11:
			Test->TestTrue(TEXT("Missing proof emphasizes a usable recovery, without a disabled primary task or false success"), Find(Front.ToSharedRef(), "NativeOnboarding.RestartCheck") && !Find(Front.ToSharedRef(), "NativeOnboarding.FirstTask") && !F->Journey->View().bProjectVerified && !F->Journey->View().bFirstTaskSucceeded);
			Test->TestEqual(TEXT("Selected geometry never consults a service, copies, or opens an app"), F->ExternalOpens + F->Tasks + F->Verifications, 0);
			Test->TestEqual(TEXT("Selected page mounts exactly one owned setup panel"), F->ConnectionSteps, 1);
			Test->TestEqual(TEXT("Step transition retires that setup panel exactly once"), F->StoppedConnectionSteps, 1);
			Retire();
			if (++Mode < 2) { Stage = 0; Build(); return false; }
			Cleanup(); return true;
		}
		++Stage; return false;
	}
private:
	void Build()
	{
		// Both native/editor global-invalidation modes are exercised and restored.
		FSlateApplication::Get().ToggleGlobalInvalidation(Mode != 0);
		F = MakeShared<FFixture>(); F->Initialize(); F->Width = 520.f;
		if (!Jobs.Start(1, 4)) { Test->AddError(TEXT("Owned selected first-use worker failed to start.")); Cleanup(); return; }
		F->Jobs = &Jobs;
		F->ConnectionBuilder = [this](const FNativeOnboardingTarget& Target, FNativeClientGuidance Guidance)
		{
			FNativeClientConnectionsFixture Input; Input.Input.Key = NativeOnboardingDiscoveryKey(Target); Input.Jobs = &Jobs;
			NeoStackClientReadiness::FCandidate C; C.Client = Input.Input.Key.Client; C.Surface = Input.Input.Key.Surface;
			C.Source = NeoStackClientReadiness::ECandidateSource::ExplicitPath; C.ExecutablePath = TEXT("C:/OwnedFirstUseFixture/claude.exe"); Input.Input.Candidates.Add(C);
			Input.FileExists = [](const FString&) { return true; };
			NeoStackClientConnection::FContext Context; Context.ProjectDirectory = Target.Project.CanonicalProject; Input.ProjectSetup = Context;
			Input.SetupWorker = [](const NeoStackClientConnection::FContext&, NeoStackClientConnectionInstall::EAction, TFunctionRef<bool()>) { return OnboardingTests::Ready(); };
			Connections = BuildNativeClientConnectionsForTest(MoveTemp(Input), MoveTemp(Guidance)); return Connections.ToSharedRef();
		};
		F->StopConnection = [](const TSharedRef<SWidget>& Widget) { ShutdownNativeClientConnectionsForTest(Widget); };
		// The existing captured verification IO remains a tripwire: geometry
		// needs no service, challenge, clipboard write, or app handoff.
		Front = F->Build(); State = MakeShared<FPageProbeState>(); State->Front = Front; State->ExpectedViewportWidth = 280.f;
		Root = SNew(SDPIScaler).DPIScale(1.f)
			[SNew(SBorder).BorderImage(&FNativeChatStyle::Get().Panel).Padding(20)
				[SAssignNew(Probe, SWholeFirstUsePaintProbe, State.ToSharedRef())[Front.ToSharedRef()]]];
		Window = SNew(SWindow).Title(FText::FromString(TEXT("Owned whole first-use first paint"))).ClientSize(FVector2D(320, 480))[Root.ToSharedRef()];
		FSlateApplication::Get().AddWindow(Window.ToSharedRef(), true);
	}
	void Reset(float ViewportWidth)
	{
		State->First = {}; State->ExpectedViewportWidth = ViewportWidth;
		// Request one new observation paint. This does not request a prepass or
		// mark child layout dirty; production owns all measurement/invalidation.
		Probe->Invalidate(EInvalidateWidgetReason::Paint);
	}
	void Check()
	{
		const auto Now = Probe->Measure(); const auto& First = State->First;
		const float ExpectedWidth = FMath::Min(F->Width, State->ExpectedViewportWidth - NativeFirstUseScrollbarLane);
		Test->TestTrue(TEXT("First-paint receipt includes actual scroll and scrollbar allocations"), First.Bounds.Contains("NativeChat.FirstUse.Scroll") && First.Bounds.Contains("NativeChat.FirstUse.ScrollbarLane"));
		Test->TestTrue(TEXT("Actual allotted viewport determines first text width"), FMath::IsNearlyEqual(First.Width, ExpectedWidth, .1f));
		Test->TestTrue(TEXT("Whole scroll extent is correct on the first painted frame"), FMath::IsNearlyEqual(First.ScrollEnd, Now.ScrollEnd, .5f));
		Test->TestTrue(TEXT("Layout alone does not move scroll position"), FMath::IsNearlyEqual(First.ScrollOffset, Now.ScrollOffset, .5f));
		Test->TestEqual(TEXT("Settled idle frames perform no extra width prepasses"), Now.Measures, First.Measures);
		Test->TestTrue(TEXT("Heading and body were included in real first-paint geometry"), (Stage == 0 || Stage >= 6 ? First.Bounds.Contains("NativeChat.Design.Heading.Description") : First.Bounds.Contains("NativeOnboarding.Progress")) && First.Bounds.Contains("NativeChat.FirstUse.Content"));
		FString Receipt = FString::Printf(TEXT("globalInvalidation=%d stage=%d firstFrame=%llu settledFrame=%llu firstWidth=%.3f expectedWidth=%.3f firstEnd=%.3f settledEnd=%.3f firstMeasures=%llu settledMeasures=%llu\nPNG is settled; geometry is sampled from actual first paint.\n"),
			Mode, Stage, First.Frame, Now.Frame, First.Width, ExpectedWidth, First.ScrollEnd, Now.ScrollEnd, First.Measures, Now.Measures);
		for (const auto& Pair : First.Bounds)
		{
			const FVector4* Settled = Now.Bounds.Find(Pair.Key);
			Test->TestTrue(FString::Printf(TEXT("First allocation remains stable: %s"), *Pair.Key.ToString()), Settled && Pair.Value.Equals(*Settled, .5f));
			const auto& V = Pair.Value;
			Receipt += FString::Printf(TEXT("%s first=(%.3f,%.3f,%.3f,%.3f) settled=(%.3f,%.3f,%.3f,%.3f)\n"), *Pair.Key.ToString(), V.X,V.Y,V.Z,V.W,
				Settled ? Settled->X : -1., Settled ? Settled->Y : -1., Settled ? Settled->Z : -1., Settled ? Settled->W : -1.);
			if (Pair.Key == "NativeChat.FirstUse.ScrollbarLane")
				Test->TestTrue(TEXT("Scrollbar lane retains its actual allocation before overflow is learned"), FMath::IsNearlyEqual(static_cast<float>(V.Z), NativeFirstUseScrollbarThickness, .1f));
			if (Pair.Key == "NativeChat.FirstUse.Scroll")
				Test->TestTrue(TEXT("First scroll viewport reserves the full explicit scrollbar lane"), FMath::IsNearlyEqual(static_cast<float>(V.Z), State->ExpectedViewportWidth - NativeFirstUseScrollbarLane, .1f));
			if (Pair.Key == "NativeChat.FirstUse.Content")
				Test->TestTrue(TEXT("Content allocation equals the supplied paragraph width, with the explicit scrollbar lane"), FMath::IsNearlyEqual(static_cast<float>(V.Z), First.Width, .1f));
			if (Pair.Key == "NativeChat.Design.Heading.Description")
				Test->TestTrue(TEXT("Heading paragraph allocation equals its explicit wrap width including icon inset"), FMath::IsNearlyEqual(static_cast<float>(V.Z), FMath::Min(First.Width, 420.f) - (Stage == 0 ? 0.f : 44.f), .1f));
		}
		if (Stage >= 6)
		{
			const FVector4* Footer = First.Bounds.Find("NativeOnboarding.Footer");
			const FVector4* Optional = First.Bounds.Find("NativeOnboarding.OptionalContent");
			Test->TestTrue(TEXT("Selected-page optional video follows essential navigation in the actual scroll tree"), Footer && Optional && Optional->Y >= Footer->Y + Footer->W - .5f);
			const FName Paragraph = Stage <= 8 ? FName("NativeConnect.Status") : FName("NativeOnboarding.Status");
			const FVector4* TextBounds = First.Bounds.Find(Paragraph);
			Test->TestTrue(TEXT("Selected card paragraph receives the exact authoritative inner width"), TextBounds && FMath::IsNearlyEqual(static_cast<float>(TextBounds->Z), FMath::Min(First.Width, 420.f) - (Stage <= 8 ? 32.f : 56.f), .1f));
		}
		const FString Stem = FPaths::ProjectSavedDir() / TEXT("Automation/NativeFirstUseRendering") / FString::Printf(TEXT("whole-first-paint-mode%d-stage%d"), Mode, Stage);
		IFileManager::Get().MakeDirectory(*FPaths::GetPath(Stem), true);
		Test->TestTrue(TEXT("Whole first-paint geometry receipt saved"), FFileHelper::SaveStringToFile(Receipt, *(Stem + TEXT(".txt"))));
		TArray<FColor> Pixels; FIntVector Size;
		Test->TestTrue(TEXT("Whole settled page has actual renderer pixels"), FSlateApplication::Get().TakeScreenshot(Root.ToSharedRef(), Pixels, Size) && Size.X > 0 && Size.Y > 0);
		if (!Pixels.IsEmpty()) Test->TestTrue(TEXT("Whole settled page screenshot saved"), FImageUtils::SaveImageByExtension(*(Stem + TEXT("-settled.png")), FImageView(Pixels.GetData(), Size.X, Size.Y)));
	}
	void Retire()
	{
		if (F) F->Stop();
		if (Window) { Window->SetContent(SNullWidget::NullWidget); FSlateApplication::Get().RequestDestroyWindow(Window.ToSharedRef()); }
		Window.Reset(); Front.Reset(); Root.Reset(); Probe.Reset(); State.Reset(); Connections.Reset();
		F.Reset(); Jobs.Shutdown();
	}
	void Cleanup()
	{
		if (Cleaned || !Started) return; Cleaned = true; Retire();
		FSlateApplication::Get().ToggleGlobalInvalidation(SavedInvalidation);
		if (const auto Focus = SavedFocus.Pin()) if (FSlateApplication::Get().FindWidgetWindow(Focus.ToSharedRef())) FSlateApplication::Get().SetKeyboardFocus(Focus);
	}
	FAutomationTestBase* Test;
	TSharedPtr<FFixture> F;
	TSharedPtr<SWidget> Front;
	TSharedPtr<SWindow> Window;
	TSharedPtr<SDPIScaler> Root;
	TSharedPtr<SWholeFirstUsePaintProbe> Probe;
	TSharedPtr<SWidget> Connections;
	FNativeChatBackgroundJobs Jobs;
	TSharedPtr<FPageProbeState> State;
	TWeakPtr<SWidget> SavedFocus;
	double Started = 0;
	int32 Mode = 0, Stage = 0;
	bool SavedInvalidation = false, Cleaned = false;
};

}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeFirstUseRendering, "NeoStack.NativeChat.FirstUse.Rendering",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)
bool FNativeFirstUseRendering::RunTest(const FString&)
{
	if (!NeoStackNativeChat::RequireNativeChatRendering(*this)) return false;
	ADD_LATENT_AUTOMATION_COMMAND(NeoStackNativeChat::FirstUseTests::FRendering(this));
	ADD_LATENT_AUTOMATION_COMMAND(NeoStackNativeChat::FirstUseTests::FWholeFirstPaint(this)); return true;
}
#endif
