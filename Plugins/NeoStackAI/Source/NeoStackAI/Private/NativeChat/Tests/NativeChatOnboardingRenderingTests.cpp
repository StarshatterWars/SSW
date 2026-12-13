// Copyright 2026 Betide Studio. All Rights Reserved.
#include "NativeChat/Tests/NativeChatOnboardingTestSupport.h"
#include "NativeChat/Tests/NativeChatRenderingRequirements.h"
#if WITH_DEV_AUTOMATION_TESTS
#include "NativeChat/NativeChatClientConnectionsSettings.h"
#include "NativeChat/NativeChatDesign.h"
#include "NativeChat/NativeChatFirstUseLayout.h"
#include "Widgets/Layout/SScrollBar.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Input/SComboBox.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/SBoxPanel.h"
#include "Framework/Application/SlateApplication.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformTime.h"
#include "ImageCore.h"
#include "ImageUtils.h"
#include "InputCoreTypes.h"
#include "Misc/AutomationTest.h"
#include "Misc/Paths.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SDPIScaler.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/SNullWidget.h"
#include "Widgets/SWindow.h"
namespace NeoStackNativeChat::OnboardingTests
{
class FRendering final : public IAutomationLatentCommand
{
public:
	explicit FRendering(FAutomationTestBase* InTest, bool InWide = false, bool InAccount = false) : Test(InTest), Journey(CreateNativeOnboardingJourney(Key())), bWide(InWide), bAccount(InAccount)
	{
		SavedFocus = FSlateApplication::Get().GetKeyboardFocusedWidget();
		if (!Jobs.Start(1, 4)) { Test->AddError(TEXT("Owned onboarding jobs could not start.")); return; }
		const auto Layout = MakeShared<FNativeFirstUseLayout>();
		FNativeOnboardingActions A; A.ContentWidth = TAttribute<float>::CreateLambda([Layout] { return Layout->ContentWidth > 0.f ? Layout->ContentWidth : 420.f; }); A.InstallationsForTest = TArray<NeoStackClientReadiness::FSnapshot>{Found(Journey->Target(), ENativeOnboardingRoute::ClaudeDesktopChat), Found(Journey->Target(), ENativeOnboardingRoute::CodexDesktop)};
		if (bAccount)
		{
			A.InstallationsForTest = TArray<NeoStackClientReadiness::FSnapshot>{};
			A.UseNativeAgent = FOnNativeOnboardingAgent::CreateLambda([this](const FString& Id, FText& Error) { SelectedRegistryId = Id; ++NativeHandoffs; if (NativeHandoffs == 1) { Error = FText::FromString(TEXT("Fixture setup could not be saved.")); return false; } return true; });
		}
		A.ConnectionStepForTest = [this](const FNativeOnboardingTarget& T, FNativeClientGuidance Guidance)
		{
			FNativeClientConnectionsFixture F; F.Input.Key = NativeOnboardingDiscoveryKey(T); F.Jobs = &Jobs;
			NeoStackClientReadiness::FCandidate C; C.Client = F.Input.Key.Client; C.Surface = F.Input.Key.Surface;
			C.Source = NeoStackClientReadiness::ECandidateSource::ExplicitPath; C.ExecutablePath = TEXT("C:/owned-onboarding/Claude.exe"); F.Input.Candidates.Add(C);
			F.FileExists = [](const FString&) { return true; };
			NeoStackClientConnection::FContext Context; Context.ProjectDirectory = T.Project.CanonicalProject; F.ProjectSetup = Context;
			F.SetupWorker = [](const NeoStackClientConnection::FContext&, NeoStackClientConnectionInstall::EAction, TFunctionRef<bool()>) { return Ready(); };
			return BuildNativeClientConnectionsForTest(MoveTemp(F), MoveTemp(Guidance));
		};
		A.StopConnectionStepForTest = [](const TSharedRef<SWidget>& W) { ShutdownNativeClientConnections(W); };
		A.Reveal = [this](const TSharedRef<SWidget>& W) { if (Scroll) Scroll->ScrollDescendantIntoView(W, false); };
		Front = BuildNativeOnboarding(Journey, MoveTemp(A));
		const auto Bar = SNew(SScrollBar).Thickness(FVector2D(NativeFirstUseScrollbarThickness));
		// The FArguments form of ScrollbarDisabledVisibility is UE 5.8-only; the setter exists on 5.5+.
		Bar->SetScrollbarDisabledVisibility(EVisibility::Hidden);
		const auto Scrolling = SAssignNew(Scroll, SScrollBox).ExternalScrollbar(Bar)
			+ SScrollBox::Slot().HAlign(HAlign_Center)[SNew(SBox).WidthOverride_Lambda([Layout] { return Layout->ContentWidth > 0.f ? Layout->ContentWidth : 420.f; })[Front.ToSharedRef()]];
		Root = SNew(SDPIScaler).DPIScale(1.f)[SNew(SBorder).BorderImage(&FNativeChatStyle::Get().Panel).Padding(16)
			[MakeNativeFirstUseViewport(SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().FillWidth(1)[Scrolling]
				+ SHorizontalBox::Slot().AutoWidth().Padding(NativeFirstUseScrollbarMargin,0)[SNew(SBox).WidthOverride(NativeFirstUseScrollbarThickness)[Bar]], Layout, 420.f, .2f)]];
		Window = SNew(SWindow).Title(FText::FromString(TEXT("Owned guided onboarding"))).ClientSize(FVector2D(bWide ? 1024 : 640, 760))[Root.ToSharedRef()];
		FSlateApplication::Get().AddWindow(Window.ToSharedRef(), true);
	}
	~FRendering() override { Cleanup(); }
	bool Update() override
	{
		if (!Window) return Finish();
		if (FPlatformTime::Seconds() - Started > 25) { Test->AddError(FString::Printf(TEXT("Guided onboarding rendering timed out at stage %d: %s"), Stage, *ActionBounds())); Capture(TEXT("failure")); return Finish(); }
		if (GFrameCounter < After) return false;
		switch (Stage)
		{
		case 0:
			if (!SizeReady(FVector2D(bWide ? 1024 : 640, 760))) return false;
			Test->TestTrue(TEXT("Welcome exposes one next action before app choices"), Button(Front.ToSharedRef(), TEXT("NativeOnboarding.FindSetup")) && !Find(Front.ToSharedRef(), TEXT("NativeOnboarding.Recommendation")));
			Capture(TEXT("choose-640")); Resize(FVector2D(bWide ? 1024 : 320, 760)); break;
		case 1:
			if (!SizeReady(FVector2D(bWide ? 1024 : 320, 760))) return false;
			Capture(TEXT("welcome-320"));
			StaticCastSharedPtr<SCheckBox>(Find(Front.ToSharedRef(), TEXT("NativeOnboarding.Situation.1")))->OnMouseEnter(
				Find(Front.ToSharedRef(), TEXT("NativeOnboarding.Situation.1"))->GetCachedGeometry(), FPointerEvent());
			Stage = 40; break;
		case 41:
		{
			const auto Choice = StaticCastSharedPtr<SCheckBox>(Find(Front.ToSharedRef(), TEXT("NativeOnboarding.Situation.1")));
			Test->TestTrue(TEXT("Choice paints the actual hover state"), Choice->IsHovered());
			Capture(bWide ? TEXT("choice-hover-1024") : TEXT("choice-hover-320"));
			Choice->OnKeyDown(Choice->GetCachedGeometry(), FKeyEvent(EKeys::SpaceBar, FModifierKeysState(), 0, false, 0, 0));
			break;
		}
		case 42:
		{
			const auto Choice = StaticCastSharedPtr<SCheckBox>(Find(Front.ToSharedRef(), TEXT("NativeOnboarding.Situation.1")));
			Test->TestTrue(TEXT("Choice paints the actual pressed state"), Choice->IsPressed());
			Capture(bWide ? TEXT("choice-pressed-1024") : TEXT("choice-pressed-320"));
			Choice->OnKeyUp(Choice->GetCachedGeometry(), FKeyEvent(EKeys::SpaceBar, FModifierKeysState(), 0, false, 0, 0));
			break;
		}
		case 43:
		{
			const auto Choice = StaticCastSharedPtr<SCheckBox>(Find(Front.ToSharedRef(), TEXT("NativeOnboarding.Situation.1")));
			Test->TestTrue(TEXT("Choice retains checked-hover presentation after activation"), Choice->IsHovered() && Choice->IsChecked());
			Capture(bWide ? TEXT("choice-checked-hover-1024") : TEXT("choice-checked-hover-320"));
			Choice->OnMouseLeave(FPointerEvent());
			if (!bAccount) StaticCastSharedPtr<SCheckBox>(Find(Front.ToSharedRef(), TEXT("NativeOnboarding.Situation.0")))->ToggleCheckedState();
			Button(Front.ToSharedRef(), TEXT("NativeOnboarding.FindSetup"))->SimulateClick(); Stage = 10; break;
		}
		case 11:
			if (bAccount)
			{
				if (!AccountBounds()) return false;
				Capture(TEXT("account-320")); Resize(FVector2D(1024,760)); Stage = 30; break;
			}
			if (!Bounds(Button(Front.ToSharedRef(), TEXT("NativeOnboarding.UseRecommended")))) return false;
			Test->TestEqual(TEXT("Recommendation has one Details disclosure"), CountDisclosures(Front.ToSharedRef()), 1);
			Test->TestFalse(TEXT("Recommendation does not duplicate the complete route list"), Find(Front.ToSharedRef(), TEXT("NativeOnboarding.Route.2")).IsValid());
			Capture(TEXT("choose-320")); Button(Front.ToSharedRef(), TEXT("NativeOnboarding.ShowAlternatives"))->SimulateClick(); Stage = 20; break;
		case 31:
			if (!SizeReady(FVector2D(1024,760)) || !AccountBounds()) return false;
			Capture(TEXT("account-1024")); Root->SetDPIScale(1.25f); Resize(FVector2D(320,760)); Scroll->ScrollToStart(); Stage = 32; break;
		case 33:
			if (!SizeReady(FVector2D(320,760)) || !AccountBounds()) return false;
			Capture(TEXT("account-320-dpi125"));
			{
				const auto Account = Button(Front.ToSharedRef(), TEXT("NativeOnboarding.Account.ChatGPT"));
				FSlateApplication::Get().SetKeyboardFocus(Account);
				const FKeyEvent Enter(EKeys::Enter, FModifierKeysState(),0,false,0,0);
				FSlateApplication::Get().ProcessKeyDownEvent(Enter); FSlateApplication::Get().ProcessKeyUpEvent(Enter);
				Test->TestTrue(TEXT("Rendered ChatGPT choice forwards exact managed Codex identity once"), NativeHandoffs == 1 && SelectedRegistryId == TEXT("codex-acp"));
				Test->TestFalse(TEXT("Native account action does not create external connection proof"), Journey->View().bSetupPrepared || Journey->View().bProjectVerified);
			}
			break;
		case 34:
			if (!AccountBounds()) return false;
			Test->TestTrue(TEXT("Rejected handoff has inline recovery"), Find(Front.ToSharedRef(),TEXT("NativeOnboarding.Account.Error")).IsValid());
			Capture(TEXT("account-error-320-dpi125"));
			Button(Front.ToSharedRef(),TEXT("NativeOnboarding.Account.ChatGPT"))->SimulateClick();
			Test->TestEqual(TEXT("Same primary action retries without leaving account page"),NativeHandoffs,2);
			return Finish();
		case 21:
			StaticCastSharedPtr<SComboBox<FName>>(Find(Front.ToSharedRef(), TEXT("NativeOnboarding.Family")))->SetSelectedItem(TEXT("Claude")); Stage = 21; break;
		case 22:
			Capture(TEXT("alternatives-320")); Button(Front.ToSharedRef(), TEXT("NativeOnboarding.Route.2"))->SimulateClick(); Stage = 1; break;
		case 2:
			{
				const auto Choose = Button(Front.ToSharedRef(), TEXT("NativeOnboarding.ChooseContinue"));
				if (!Bounds(Choose)) return false;
				Test->TestTrue(TEXT("Selected review replaces the app list before route commitment"), !Find(Front.ToSharedRef(), TEXT("NativeOnboarding.Route.2")) && !Find(Front.ToSharedRef(), TEXT("NativeOnboarding.Recommendation")) && Find(Front.ToSharedRef(), TEXT("NativeOnboarding.BackToWelcome")) && !Journey->View().bHasRoute);
				Capture(TEXT("selected-code-320"));
				FSlateApplication::Get().SetKeyboardFocus(Choose);
				const FKeyEvent Enter(EKeys::Enter, FModifierKeysState(), 0, false, 0, 0);
				const bool Down = FSlateApplication::Get().ProcessKeyDownEvent(Enter), Up = FSlateApplication::Get().ProcessKeyUpEvent(Enter);
				Test->TestTrue(TEXT("Selected route advances through its visible native action"), Down && Up && Journey->View().Route == ENativeOnboardingRoute::ClaudeCodeDesktop && Journey->View().Step == ENativeOnboardingStep::Connect);
				Scroll->ScrollToStart();
			}
			break;
		case 3:
			if (!Journey->View().bSetupPrepared) return false;
			Test->TestFalse(TEXT("Actual guided setup wrapper has no flat client dropdown"), Find(Front.ToSharedRef(), TEXT("NativeSettings.Client.App")).IsValid());
			Test->TestEqual(TEXT("Guided connection owns one visible Details disclosure"), CountDisclosures(Front.ToSharedRef()), 1);
			Capture(TEXT("connect-code-320")); Continue = Button(Front.ToSharedRef(), TEXT("NativeOnboarding.Continue"));
			if (!Test->TestTrue(TEXT("Prepared result exposes the real next action"), Continue.IsValid())) return Finish();
			Scroll->ScrollDescendantIntoView(Continue, false); break;
		case 4:
			if (!Bounds(Continue)) return false;
			FSlateApplication::Get().SetKeyboardFocus(Continue);
			Test->TestTrue(TEXT("Current next action owns keyboard focus"), FSlateApplication::Get().GetKeyboardFocusedWidget() == Continue);
			{
				const FKeyEvent Enter(EKeys::Enter, FModifierKeysState(), 0, false, 0, 0);
				const bool Down = FSlateApplication::Get().ProcessKeyDownEvent(Enter), Up = FSlateApplication::Get().ProcessKeyUpEvent(Enter);
				Test->TestTrue(TEXT("Native Enter advances the actual journey"), Down && Up && Journey->View().Step == ENativeOnboardingStep::Verify);
			}
			Scroll->ScrollToStart(); break;
		case 5:
			Test->TestFalse(TEXT("Local project configuration never paints verification as complete"), Journey->View().bProjectVerified);
			CheckCardInset(TEXT("NativeOnboarding.Status")); CheckCardInset(TEXT("NativeOnboarding.Prompt"));
			Test->TestEqual(TEXT("Verification owns one visible Details disclosure"), CountDisclosures(Front.ToSharedRef()), 1);
			Capture(TEXT("verify-320")); Journey->Skip(Journey->Target()); Root->SetDPIScale(bWide ? 1.f : 1.25f); Resize(FVector2D(bWide ? 1024 : 480, 760)); Scroll->ScrollToStart(); break;
		case 6:
			if (!SizeReady(FVector2D(bWide ? 1024 : 480, 760))) return false;
			Test->TestTrue(TEXT("Skipped verification exposes useful task instructions without fake success"), Journey->View().Step == ENativeOnboardingStep::FirstTask && !Journey->View().bProjectVerified && !Journey->View().bFirstTaskSucceeded);
			CheckCardInset(TEXT("NativeOnboarding.Status"));
			Test->TestTrue(TEXT("Unverified first task shows the usable connection check without a disabled task action"),
				Find(Front.ToSharedRef(), TEXT("NativeOnboarding.RestartCheck")) && !Find(Front.ToSharedRef(), TEXT("NativeOnboarding.FirstTask")));
			Capture(TEXT("first-task-480-dpi125")); return Finish();
		}
		++Stage; After = GFrameCounter + 3; return false;
	}
private:
	bool AccountBounds()
	{
		for (const FName Tag : {FName(TEXT("NativeOnboarding.Account.ChatGPT")), FName(TEXT("NativeOnboarding.Account.Claude")), FName(TEXT("NativeOnboarding.Account.External"))})
		{
			const auto Control = Button(Front.ToSharedRef(),Tag);
			if (!Bounds(Control)) return false;
			int32 Icons = 0, TextLines = 0;
			CheckAccountCopy(Control.ToSharedRef(), Icons, TextLines);
			Test->TestEqual(TEXT("Account choice has one identity icon"), Icons, 1);
			Test->TestEqual(TEXT("Account choice has title and one-line purpose"), TextLines, 2);
		}
		Test->TestFalse(TEXT("Subscription choices replace generic recommendation"), Find(Front.ToSharedRef(),TEXT("NativeOnboarding.UseRecommended")).IsValid());
		Test->TestEqual(TEXT("Account choice has one optional Details disclosure"),CountDisclosures(Front.ToSharedRef()),1);
		return true;
	}
	void CheckAccountCopy(const TSharedRef<SWidget>& Widget, int32& Icons, int32& TextLines)
	{
		if (Widget->GetTypeAsString() == TEXT("SImage")) ++Icons;
		if (Widget->GetTypeAsString() == TEXT("STextBlock"))
		{
			++TextLines;
			Test->TestTrue(TEXT("Account title and purpose fit without truncation"),
				Widget->GetDesiredSize().X <= Widget->GetCachedGeometry().GetLocalSize().X + 1.f);
		}
		auto* Children = Widget->GetChildren();
		for (int32 I = 0; I < Children->Num(); ++I) CheckAccountCopy(Children->GetChildAt(I), Icons, TextLines);
	}
	int32 CountDisclosures(const TSharedRef<SWidget>& Widget) const
	{
		if (!Widget->GetVisibility().IsVisible()) return 0;
		int32 Count = Widget->GetTypeAsString() == TEXT("SExpandableArea") ? 1 : 0;
		const auto Children = Widget->GetChildren();
		for (int32 I = 0; I < Children->Num(); ++I) Count += CountDisclosures(Children->GetChildAt(I));
		return Count;
	}
	void CheckCardInset(FName WidgetTag)
	{
		const auto W = Find(Front.ToSharedRef(), WidgetTag);
		if (!Test->TestTrue(TEXT("Current card text exists"), W.IsValid())) return;
		auto Parent = W->GetParentWidget(); int32 Budget = 16;
		while (Parent && Parent->GetTag() != TEXT("NativeChat.Design.Card") && --Budget > 0) Parent = Parent->GetParentWidget();
		if (!Test->TestTrue(TEXT("Standalone text belongs to the shared padded card"), Parent.IsValid() && Budget > 0)) return;
		const auto& Outer = Parent->GetCachedGeometry(); const auto& G = W->GetCachedGeometry();
		const auto Start = Outer.AbsoluteToLocal(G.LocalToAbsolute(FVector2D::ZeroVector)), End = Outer.AbsoluteToLocal(G.LocalToAbsolute(G.GetLocalSize()));
		Test->TestTrue(TEXT("Text clears every rounded card edge at narrow and DPI widths"), Start.X >= 15 && Start.Y >= 15 && End.X <= Outer.GetLocalSize().X - 15 && End.Y <= Outer.GetLocalSize().Y - 15);
	}
	FString ActionBounds() const
	{
		const auto W = Stage == 2 ? Button(Front.ToSharedRef(), TEXT("NativeOnboarding.ChooseContinue")) : Continue;
		if (!W || !Scroll) return TEXT("Current action or viewport is absent.");
		const auto& V = Scroll->GetCachedGeometry(); const auto& G = W->GetCachedGeometry();
		const auto A = V.AbsoluteToLocal(G.LocalToAbsolute(FVector2D::ZeroVector)), B = V.AbsoluteToLocal(G.LocalToAbsolute(G.GetLocalSize()));
		return FString::Printf(TEXT("Action=(%.1f,%.1f)-(%.1f,%.1f), size=(%.1f,%.1f), viewport=(%.1f,%.1f), enabled=%d, visible=%d"),
			A.X, A.Y, B.X, B.Y, G.GetLocalSize().X, G.GetLocalSize().Y, V.GetLocalSize().X, V.GetLocalSize().Y, W->IsEnabled(), W->GetVisibility().IsVisible());
	}
	bool Bounds(const TSharedPtr<SWidget>& W)
	{
		if (!W || !W->IsEnabled()) return false;
		const auto& V = Scroll->GetCachedGeometry(); const auto& G = W->GetCachedGeometry();
		const auto A = V.AbsoluteToLocal(G.LocalToAbsolute(FVector2D::ZeroVector)), B = V.AbsoluteToLocal(G.LocalToAbsolute(G.GetLocalSize()));
		return A.X >= -1 && A.Y >= -1 && B.X <= V.GetLocalSize().X + 1 && B.Y <= V.GetLocalSize().Y + 1 && G.GetLocalSize().Y >= 28;
	}
	void Resize(FVector2D Target)
	{ Window->Resize(Window->GetClientSizeInScreen() + (Target - Root->GetCachedGeometry().GetLocalSize()) * Window->GetDPIScaleFactor() * FSlateApplication::Get().GetApplicationScale()); bAdjusted = true; }
	bool SizeReady(FVector2D Target)
	{ if (Root->GetCachedGeometry().GetLocalSize().Equals(Target, 3)) { bAdjusted = false; return true; } if (!bAdjusted) Resize(Target); return false; }
	void Capture(const TCHAR* Name)
	{
		const auto Column = Find(Front.ToSharedRef(), TEXT("NativeChat.Design.ContentColumn"));
		if (Test->TestTrue(TEXT("Journey uses the shared bounded content column"), Column.IsValid()))
		{
			const auto& Outer = Root->GetCachedGeometry(); const auto& Inner = Column->GetCachedGeometry();
			const auto Start = Outer.AbsoluteToLocal(Inner.LocalToAbsolute(FVector2D::ZeroVector));
			const auto End = Outer.AbsoluteToLocal(Inner.LocalToAbsolute(Inner.GetLocalSize()));
			Test->TestTrue(TEXT("Column remains within the viewport and never stretches beyond the design width"),
				Start.X >= 15 && End.X <= Outer.GetLocalSize().X - 15 && Inner.GetLocalSize().X <= FNativeChatDesign::JourneyWidth + .5f);
		}
		TArray<FColor> Pixels; FIntVector Size;
		if (!Test->TestTrue(TEXT("Guided capture has real renderer pixels"), FSlateApplication::Get().TakeScreenshot(Root.ToSharedRef(), Pixels, Size) && Size.X > 0 && Size.Y > 0 && !Pixels.IsEmpty())) return;
		const FString P = FPaths::ProjectSavedDir() / TEXT("Automation/NativeOnboardingRendering") / (FString(bAccount ? TEXT("subscription-") : TEXT("guided-")) + Name + (bWide ? TEXT("-wide1024.png") : TEXT(".png")));
		IFileManager::Get().MakeDirectory(*FPaths::GetPath(P), true); Test->TestTrue(TEXT("Guided capture saved"), FImageUtils::SaveImageByExtension(*P, FImageView(Pixels.GetData(), Size.X, Size.Y)));
	}
	bool Finish() { Cleanup(); return true; }
	void Cleanup()
	{
		if (bCleaned) return; bCleaned = true;
		if (Front) ShutdownNativeOnboarding(Front.ToSharedRef());
		if (Window) Window->SetContent(SNullWidget::NullWidget);
		Continue.Reset(); Front.Reset(); Scroll.Reset(); Root.Reset(); Jobs.Shutdown();
		if (FSlateApplication::IsInitialized())
		{ if (Window) FSlateApplication::Get().RequestDestroyWindow(Window.ToSharedRef()); if (auto F = SavedFocus.Pin()) FSlateApplication::Get().SetKeyboardFocus(F); }
		Window.Reset();
	}
	FAutomationTestBase* Test; TSharedRef<FNativeOnboardingJourney> Journey;
	FNativeChatBackgroundJobs Jobs; TSharedPtr<SWidget> Front; TSharedPtr<SScrollBox> Scroll;
	TSharedPtr<SDPIScaler> Root; TSharedPtr<SWindow> Window; TSharedPtr<SButton> Continue; TWeakPtr<SWidget> SavedFocus;
	double Started = FPlatformTime::Seconds(); uint64 After = GFrameCounter + 3; int32 Stage = 0; bool bCleaned = false, bAdjusted = false;
	bool bWide = false, bAccount = false;
	FString SelectedRegistryId; int32 NativeHandoffs = 0;
};
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeOnboardingRendering, "NeoStack.NativeChat.Onboarding.Rendering", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)
bool FNativeOnboardingRendering::RunTest(const FString&)
{
	if (!NeoStackNativeChat::RequireNativeChatRendering(*this)) return false;
	ADD_LATENT_AUTOMATION_COMMAND(NeoStackNativeChat::OnboardingTests::FRendering(this)); return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeOnboardingWideRendering, "NeoStack.NativeChat.Onboarding.WideRendering", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)
bool FNativeOnboardingWideRendering::RunTest(const FString&)
{
	if (!NeoStackNativeChat::RequireNativeChatRendering(*this)) return false;
	ADD_LATENT_AUTOMATION_COMMAND(NeoStackNativeChat::OnboardingTests::FRendering(this, true)); return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeOnboardingAccountRendering, "NeoStack.NativeChat.Onboarding.AccountRendering", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)
bool FNativeOnboardingAccountRendering::RunTest(const FString&)
{
	if (!NeoStackNativeChat::RequireNativeChatRendering(*this)) return false;
	ADD_LATENT_AUTOMATION_COMMAND(NeoStackNativeChat::OnboardingTests::FRendering(this, false, true)); return true;
}
#endif
