// Copyright 2026 Betide Studio. All Rights Reserved.
#include "NativeChat/NativeChatFirstUse.h"
#include "NativeChat/NativeChatFirstUseLayout.h"
#include "NativeChat/NativeChatStyle.h"
#include "NativeChat/NativeChatDesign.h"
#include "NativeChat/NativeChatTutorials.h"
#include "Framework/Application/SlateApplication.h"
#include "Layout/WidgetPath.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SComboButton.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/Layout/SWrapBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/SNullWidget.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "NeoStackNativeChatFirstUse"
namespace NeoStackNativeChat
{
bool ShouldShowNativeChatFirstUse(const FNativeChatFirstUseState& State)
{
	return !State.bHasSession && !State.bHasRows && !State.bDemo && !State.bLoading
		&& !State.bLoadFailed && !State.bStored && !State.bStopped && State.bWorkspaceActive;
}

TSharedRef<SWidget> BuildNativeChatChoiceGuide(TSharedPtr<SWidget> NativeAction, TSharedPtr<SWidget> AppAction, TAttribute<float> ContentWidth)
{
	const auto& Design = FNativeChatDesign::Get();
	// AutoWrap only learns an offscreen paragraph's width in OnPaint. A focus
	// scroll before that paint would measure fewer lines and stop short of its
	// action. Use the caller's layout width in prepass, without geometry feedback.
	const auto WrapWidth = TAttribute<float>::CreateLambda([ContentWidth]
	{
		const float Width = ContentWidth.Get(0.f);
		return Width > 0.f ? FMath::Max(1.f, Width - 2.f * FNativeChatDesign::CardPadding) : 0.f;
	});
	const auto AutoWrap = TAttribute<bool>::CreateLambda([ContentWidth] { return ContentWidth.Get(0.f) <= 0.f; });
	return SNew(SBorder).BorderImage(&Design.Group).Padding(Design.CardPadding).Tag("NativeSettings.Client.Choices")
		[SNew(SVerticalBox)
			+ SVerticalBox::Slot().AutoHeight()[SNew(STextBlock).Font(Design.SectionFont).Text(LOCTEXT("Unreal", "Stay in Unreal"))]
			+ SVerticalBox::Slot().AutoHeight().Padding(0, 6, 0, 10)[SNew(STextBlock).Font(Design.BodyFont).ColorAndOpacity(Design.Text).AutoWrapText(AutoWrap).WrapTextAt(WrapWidth)
				.Text(LOCTEXT("NativeDetail", "Use NeoStack chat and choose an agent there. Setup will guide you if an account or API key is needed."))]
			+ SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Left)[NativeAction ? NativeAction.ToSharedRef() : SNullWidget::NullWidget]
			+ SVerticalBox::Slot().AutoHeight().Padding(0, 20, 0, 0)[SNew(STextBlock).Font(Design.SectionFont).Text(LOCTEXT("App", "Use an app you know"))]
			+ SVerticalBox::Slot().AutoHeight().Padding(0, 6, 0, 10)[SNew(STextBlock).Font(Design.BodyFont).ColorAndOpacity(Design.Text).AutoWrapText(AutoWrap).WrapTextAt(WrapWidth)
				.Text(LOCTEXT("AppDetail", "Keep conversations in that app. Choose Desktop app for a graphical interface; a separate command-line install is optional."))]
			+ SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Left)[AppAction ? AppAction.ToSharedRef() : SNullWidget::NullWidget]];
}

class SNativeChatFirstUse final : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SNativeChatFirstUse) : _IsCurrent(false), _ContentWidth(520.f) {}
		SLATE_ATTRIBUTE(bool, IsCurrent)
		SLATE_ATTRIBUTE(float, ContentWidth)
		SLATE_ARGUMENT(TFunction<TSharedRef<SWidget>(TAttribute<bool>)>, NativeMenu)
		SLATE_ARGUMENT(FNativeFirstUseContent, NativeContent)
		SLATE_ARGUMENT(FSimpleDelegate, OpenConnections)
		SLATE_ARGUMENT(TSharedPtr<FNativeOnboardingJourney>, Journey)
		SLATE_ARGUMENT(FNativeOnboardingActions, JourneyActions)
	SLATE_END_ARGS()
	void Construct(const FArguments& Args)
	{
		IsCurrent = Args._IsCurrent; NativeMenu = Args._NativeMenu; NativeContent = Args._NativeContent; OpenConnections = Args._OpenConnections;
		Journey = Args._Journey ? Args._Journey : CreateNativeOnboardingJourney(CaptureNativeOnboardingProject());
		JourneyActions = Args._JourneyActions;
		Layout = MakeShared<FNativeFirstUseLayout>();
		BodyWidth = TAttribute<float>::CreateLambda([State = Layout] { return State->ContentWidth > 0.f ? State->ContentWidth : 520.f; });
		const TWeakPtr<SNativeChatFirstUse> Weak = SharedThis(this);
		const auto& Style = FNativeChatStyle::Get();
		SetVisibility(TAttribute<EVisibility>::CreateLambda([Weak]
		{ const auto Self = Weak.Pin(); return Self && Self->IsActive() ? EVisibility::Visible : EVisibility::Collapsed; }));
		static const FScrollBoxStyle ScrollAppearance = FScrollBoxStyle(Style.ComposerScroll).SetVerticalScrolledContentPadding(FMargin(0));
		// Hidden retains the lane before overflow is known. Collapsed would make
		// SBox ignore WidthOverride and recenter the whole page by half the lane.
		const auto Bar = SNew(SScrollBar).Thickness(FVector2D(NativeFirstUseScrollbarThickness));
		// The FArguments form of this setting is UE 5.8-only; the setter exists on 5.7 too.
		Bar->SetScrollbarDisabledVisibility(EVisibility::Hidden);
		const auto Scrolling = SAssignNew(Scroll,SScrollBox).Tag("NativeChat.FirstUse.Scroll").Style(&ScrollAppearance).ExternalScrollbar(Bar)
			.ScrollWhenFocusChanges(EScrollWhenFocusChanges::InstantScroll).NavigationScrollPadding(4)
			+ SScrollBox::Slot().HAlign(HAlign_Center)
			[SNew(SBox).Tag("NativeChat.FirstUse.Content").WidthOverride_Lambda([Width = BodyWidth] { return Width.Get(); })
				.Padding(0,8,0,16)[SNew(SVerticalBox)
					+ SVerticalBox::Slot().AutoHeight()[SAssignNew(Body,SBox)]
					+ SVerticalBox::Slot().AutoHeight().Padding(0,8)[SNew(STextBlock).Tag("NativeChat.FirstUse.Persistence")
						.Font(FNativeChatDesign::Get().HelperFont).ColorAndOpacity(FNativeChatDesign::Get().MutedText).WrapTextAt(BodyWidth)
						.Text_Lambda([Weak] { const auto Self = Weak.Pin(); return Self ? Self->Journey->View().PersistenceNotice : FText::GetEmpty(); })
						.Visibility_Lambda([Weak] { const auto Self = Weak.Pin(); return Self && !Self->bStopped && Self->Page != EPage::Journey
							&& !Self->Journey->View().PersistenceNotice.IsEmpty() ? EVisibility::Visible : EVisibility::Collapsed; })]]];
		// The explicit scrollbar slot is the same fixed lane subtracted by the viewport.
		// Its visibility never changes the text allocation or the scroll extent.
		ChildSlot[MakeNativeFirstUseViewport(SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().FillWidth(1)[Scrolling]
			+ SHorizontalBox::Slot().AutoWidth().Padding(NativeFirstUseScrollbarMargin,0)
				[SNew(SBox).Tag("NativeChat.FirstUse.ScrollbarLane").WidthOverride(NativeFirstUseScrollbarThickness)[Bar]], Layout.ToSharedRef(), Args._ContentWidth,
				TAttribute<float>::CreateLambda([Weak] { const auto Self = Weak.Pin();
					return Self && (Self->Page == EPage::Welcome || Self->Page == EPage::Journey || Self->Page == EPage::Native) ? .2f : 0.f; }))];
		Journey->Changed.AddSP(this, &SNativeChatFirstUse::OnJourneyChanged);
		Show(Journey->View().bHasResumeIntent ? EPage::Later : EPage::Welcome, false);
	}
	~SNativeChatFirstUse() override { Shutdown(); }
#if WITH_DEV_AUTOMATION_TESTS
	FNativeFirstUseLayout LayoutForTest() const { return *Layout; }
#endif
	bool FocusCurrentAction()
	{
		const auto KeepAlive = SharedThis(this);
		const uint64 Visit = Generation;
		if (!CanAct(Visit) || !Body || !FSlateApplication::IsInitialized()) return false;
		FWidgetPath Path;
		auto& Slate = FSlateApplication::Get();
		// Use the same visible/enabled descendant search as native Tab navigation.
		// Search only the mounted page, excluding retired controls and scrollbars.
		if (!Slate.GeneratePathToWidgetUnchecked(Body.ToSharedRef(), Path)
			|| !Path.MoveFocus(Path.Widgets.Num() - 1, EUINavigation::Next)) return false;
		for (int32 Index = 0; Index < Path.Widgets.Num(); ++Index)
			if (!Path.Widgets[Index].Widget->IsEnabled() || !Path.Widgets[Index].Widget->GetVisibility().IsVisible()) return false;
		if (!CanAct(Visit)) return false;
		const auto Action = Path.GetLastWidget();
		const bool bFocused = Slate.SetKeyboardFocus(Path, EFocusCause::SetDirectly);
		return bFocused && CanAct(Visit) && Slate.GetKeyboardFocusedWidget() == Action;
	}
	void Shutdown()
	{
		if (bStopped) return;
		bStopped = true; ++Generation; Journey->Changed.RemoveAll(this); RetireBody();
		// Focus changes queue a weak descendant until the next scroll Tick. Retire
		// that request before detaching a body whose action Slate may still retain.
		if (Scroll) Scroll->ScrollDescendantIntoView(nullptr, false);
		if (Journey) Journey->Suspend();
		NativeMenu = {}; NativeContent = {}; OpenConnections.Unbind();
		if (Body) Body->SetContent(SNullWidget::NullWidget);
		SetVisibility(EVisibility::Collapsed);
	}
private:
	enum class EPage : uint8 { Welcome, Journey, Native, Later, Help, Completed };
	bool IsActive() const
	{
		if (bStopped) return false;
		const auto Current = IsCurrent;
		const bool bCurrent = Current.Get(false);
		return !bStopped && bCurrent;
	}
	bool CanAct(uint64 Visit) const { return IsActive() && Visit == Generation; }
	TAttribute<bool> CurrentVisit() const
	{
		const TWeakPtr<const SNativeChatFirstUse> Weak = SharedThis(this);
		return TAttribute<bool>::CreateLambda([Weak,Visit=Generation]
		{ const auto Self = Weak.Pin(); return Self && Self->CanAct(Visit); });
	}
	TSharedRef<SButton> Navigate(FText Label, EPage Destination, ENativeDesignEmphasis Emphasis, ENativeDesignIcon Icon, FName ControlTag)
	{
		FNativeDesignAction Action;
		Action.Label = MoveTemp(Label); Action.Emphasis = Emphasis; Action.Icon = Icon; Action.Tag = ControlTag;
		Action.IsEnabled = CurrentVisit();
		Action.OnClicked = FOnClicked::CreateSP(this, &SNativeChatFirstUse::NavigateClicked, Destination, Generation);
		return MakeNativeDesignAction(MoveTemp(Action));
	}
	FReply NavigateClicked(EPage Destination, uint64 Visit)
	{
		if (CanAct(Visit)) Show(Destination); return FReply::Handled();
	}
	void RetireBody()
	{
		if (JourneyWidget) ShutdownNativeOnboarding(JourneyWidget.ToSharedRef());
		JourneyWidget.Reset();
		if (TutorialHelp) TutorialHelp->Shutdown(); TutorialHelp.Reset();
	}
	void OnJourneyChanged()
	{
		if (!bStopped && Page == EPage::Welcome && Generation == 1 && Journey->View().bHasResumeIntent)
			Show(EPage::Later, false);
	}
	void Show(EPage Next, bool bExplicitDefer = true)
	{
		++Generation; RetireBody(); Page = Next;
		// ScrollToStart alone does not cancel UE's pending focus-scroll request.
		Scroll->ScrollDescendantIntoView(nullptr, false);
		switch (Page)
		{
		case EPage::Welcome: Body->SetContent(Welcome()); break;
		case EPage::Journey: Body->SetContent(GuidedSetup()); break;
		case EPage::Native: Body->SetContent(NativeChoice()); break;
		case EPage::Later:
			if (bExplicitDefer) Journey->Pause(Journey->Target()); Body->SetContent(Later()); break;
		case EPage::Help: Body->SetContent(Help()); break;
		case EPage::Completed: Body->SetContent(CompletedVisit()); break;
		}
		Scroll->ScrollToStart();
	}
	TSharedRef<SWidget> Welcome()
	{
		const auto& Design = FNativeChatDesign::Get();
		const FText Title = LOCTEXT("WelcomeTitle", "Welcome to NeoStack");
		const FText Subtitle = LOCTEXT("WelcomeSetupDetail", "Build with AI in Unreal.");
		return MakeNativeDesignContentColumn(SNew(SVerticalBox).Tag("NativeChat.FirstUse.Welcome")
			+ SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Center)
			[SNew(SBox).WidthOverride(40).HeightOverride(40)
				[SNew(SImage).Image(NativeDesignIconBrush(ENativeDesignIcon::Sparkles)).ColorAndOpacity(Design.Text)]]
			+ SVerticalBox::Slot().AutoHeight().Padding(0,Design.SectionGap,0,0)
			[SNew(STextBlock).Tag("NativeChat.Design.Heading.Title").Text(Title).ToolTipText(Title)
				.Font(Design.TitleFont).ColorAndOpacity(Design.Text).Justification(ETextJustify::Center).OverflowPolicy(ETextOverflowPolicy::Ellipsis)]
			+ SVerticalBox::Slot().AutoHeight().Padding(0,Design.HeadingGap,0,0)
			[SNew(STextBlock).Tag("NativeChat.Design.Heading.Description").Text(Subtitle).ToolTipText(Subtitle)
				.Font(Design.BodyFont).ColorAndOpacity(Design.MutedText).Justification(ETextJustify::Center).OverflowPolicy(ETextOverflowPolicy::Ellipsis)]
			+ SVerticalBox::Slot().AutoHeight().Padding(0,Design.SectionGap,0,0)
			[Navigate(LOCTEXT("Start", "Get started"), EPage::Journey, ENativeDesignEmphasis::Primary, ENativeDesignIcon::ArrowRight, "NativeChat.FirstUse.Start")]
			+ SVerticalBox::Slot().AutoHeight().Padding(0,8,0,0)
			[Navigate(LOCTEXT("Skip", "Skip for now"), EPage::Later, ENativeDesignEmphasis::Secondary, ENativeDesignIcon::None, "NativeChat.FirstUse.Skip")]
			+ SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Center).Padding(0,Design.SectionGap,0,0)
			[Navigate(LOCTEXT("TutorialHelp", "Help and tutorials"), EPage::Help, ENativeDesignEmphasis::Quiet, ENativeDesignIcon::Help, "NativeChat.FirstUse.Help")]);
	}

	TSharedRef<SWidget> GuidedSetup()
	{
		bCompletedVisit = false; CompletedAppName.Reset(); Journey->Resume();
		auto Actions = JourneyActions;
		const TWeakPtr<SNativeChatFirstUse> Weak = SharedThis(this);
		const uint64 Visit = Generation;
		Actions.IsCurrent = CurrentVisit(); Actions.ContentWidth = BodyWidth;
		Actions.Reveal = [Weak,Visit](const TSharedRef<SWidget>& Widget)
		{ if (const auto Self = Weak.Pin()) if (Self->CanAct(Visit)) Self->Scroll->ScrollDescendantIntoView(Widget, false); };
		Actions.UseNativeChat = FSimpleDelegate::CreateLambda([Weak,Visit]
		{ if (const auto Self = Weak.Pin()) if (Self->CanAct(Visit)) Self->Show(EPage::Native); });
		if (JourneyActions.UseNativeAgent.IsBound())
			Actions.UseNativeAgent = FOnNativeOnboardingAgent::CreateLambda([Weak,Visit](const FString& RegistryId, FText& Error)
			{
				if (const auto Self = Weak.Pin()) if (Self->CanAct(Visit))
				{
					const auto Callback = Self->JourneyActions.UseNativeAgent;
					return Callback.IsBound() && Callback.Execute(RegistryId, Error);
				}
				return false;
			});
		Actions.ReturnLater = FSimpleDelegate::CreateLambda([Weak,Visit]
		{ if (const auto Self = Weak.Pin()) if (Self->CanAct(Visit)) Self->Show(EPage::Later); });
		Actions.Completed = FSimpleDelegate::CreateLambda([Weak,Visit]
		{
			if (const auto Self = Weak.Pin())
			{
				// CanAct evaluates a host attribute which may synchronously start a
				// newer journey. Keep completion local to this exact paused visit.
				const auto Paused = Self->Journey->Target();
				if (!Self->Journey->View().bPaused || !Self->CanAct(Visit)) return;
				const auto Current = Self->Journey->Target();
				if (!Self->Journey->View().bPaused || Current.JourneyIdentity != Paused.JourneyIdentity
					|| Current.Generation != Paused.Generation || Current.Route != Paused.Route || !(Current.Project == Paused.Project)) return;
				Self->CompletedAppName = DescribeNativeOnboardingRoute(Paused.Route).Name.ToString();
				Self->bCompletedVisit = true; Self->Show(EPage::Completed, false);
			}
		});
		JourneyWidget = BuildNativeOnboarding(Journey.ToSharedRef(), MoveTemp(Actions));
		return JourneyWidget.ToSharedRef();
	}
	TSharedRef<SWidget> NativeChoice()
	{
		const auto& Design = FNativeChatDesign::Get();
		const auto Current = CurrentVisit();
		const auto ChoiceWidth = TAttribute<float>::CreateLambda([Width=BodyWidth]
		{ return FMath::Min(FNativeChatDesign::JourneyWidth, Width.Get(FNativeChatDesign::JourneyWidth)); });
		return MakeNativeDesignContentColumn(SNew(SVerticalBox)
			+ SVerticalBox::Slot().AutoHeight()[MakeNativeDesignHeading(LOCTEXT("NativeTitle", "Chat here in Unreal"),
				LOCTEXT("NativeHint", "Choose an agent to begin."), ENativeDesignIcon::None, ChoiceWidth)]
			+ SVerticalBox::Slot().AutoHeight().Padding(0,Design.SectionGap,0,0)
			[NativeContent ? NativeContent(Current, ChoiceWidth) : StaticCastSharedRef<SWidget>(SNew(SComboButton).Tag("NativeChat.FirstUse.Native").ComboButtonStyle(&FNativeChatStyle::Get().ComboButton)
				.ButtonStyle(&Design.PrimaryButton).ContentPadding(FMargin(12,6)).IsEnabled(Current)
				.OnGetMenuContent(this, &SNativeChatFirstUse::BuildMenu, Generation)
				.ButtonContent()[SNew(STextBlock).Font(Design.LabelFont).Text(LOCTEXT("ChooseAgent", "Choose an agent"))])]
			+ SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Left).Padding(0,Design.SectionGap,0,0)
			[Navigate(LOCTEXT("Back", "Back"), bCompletedVisit ? EPage::Completed : EPage::Journey, ENativeDesignEmphasis::Quiet, ENativeDesignIcon::ArrowLeft, "NativeChat.FirstUse.Back")]);
	}

	TSharedRef<SWidget> Later()
	{
		return SNew(SVerticalBox)
			+ SVerticalBox::Slot().AutoHeight()[MakeNativeDesignHeading(LOCTEXT("Later", "Ready when you are"),
				LOCTEXT("LaterHint", "Return to setup whenever you like, or choose an agent to start a conversation here."), ENativeDesignIcon::None, BodyWidth)]
			+ SVerticalBox::Slot().AutoHeight().Padding(0,20,0,0)
			[SNew(SWrapBox).UseAllottedSize(false).PreferredSize(BodyWidth).InnerSlotPadding(FVector2D(8,8))
				+ SWrapBox::Slot()[Navigate(LOCTEXT("Resume", "Resume setup"), EPage::Journey, ENativeDesignEmphasis::Primary, ENativeDesignIcon::ArrowRight, "NativeChat.FirstUse.Resume")]
				+ SWrapBox::Slot()[Navigate(LOCTEXT("Native", "Chat in NeoStack"), EPage::Native, ENativeDesignEmphasis::Secondary, ENativeDesignIcon::Sparkles, "NativeChat.FirstUse.NativeRoute")]]
			+ SVerticalBox::Slot().AutoHeight().Padding(0,12,0,0).HAlign(HAlign_Left)
			[Navigate(LOCTEXT("TutorialHelp", "Help and tutorials"), EPage::Help, ENativeDesignEmphasis::Quiet, ENativeDesignIcon::Help, "NativeChat.FirstUse.Help")];
	}
	TSharedRef<SWidget> CompletedVisit()
	{
		return SNew(SVerticalBox).Tag("NativeChat.FirstUse.Completed")
			+ SVerticalBox::Slot().AutoHeight()[MakeNativeDesignHeading(FText::Format(LOCTEXT("CompletedContinueApp", "Continue in {0}"), FText::FromString(CompletedAppName)),
				LOCTEXT("CompletedVisitHint", "Your first Unreal task is complete. Keep this editor open and continue in the same project chat."), ENativeDesignIcon::Check, BodyWidth)]
			+ SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Left).Padding(0,20,0,0)
			[Navigate(LOCTEXT("CompletedNativeAlternative", "Chat here instead"), EPage::Native, ENativeDesignEmphasis::Quiet, ENativeDesignIcon::Sparkles, "NativeChat.FirstUse.NativeRoute")]
			+ SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Left).Padding(0,12,0,0)
			[Navigate(LOCTEXT("TutorialHelp", "Help and tutorials"), EPage::Help, ENativeDesignEmphasis::Quiet, ENativeDesignIcon::Help, "NativeChat.FirstUse.Help")];
	}
	TSharedRef<SWidget> Help()
	{
		FNativeDesignAction Connections;
		Connections.Label = LOCTEXT("ManageConnections", "Manage connections");
		Connections.Icon = ENativeDesignIcon::Connect; Connections.Tag = "NativeChat.FirstUse.App";
		Connections.IsEnabled = CurrentVisit();
		Connections.OnClicked = FOnClicked::CreateSP(this, &SNativeChatFirstUse::Connect, Generation);
		TutorialHelp = BuildNativeTutorialHelp(CurrentVisit(), BodyWidth);
		return SNew(SVerticalBox)
			+ SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Left).Padding(0,0,0,16)
			[Navigate(LOCTEXT("Back", "Back"), bCompletedVisit ? EPage::Completed : EPage::Welcome, ENativeDesignEmphasis::Quiet, ENativeDesignIcon::ArrowLeft, "NativeChat.FirstUse.Back")]
			+ SVerticalBox::Slot().AutoHeight()[TutorialHelp.ToSharedRef()]
			+ SVerticalBox::Slot().AutoHeight().Padding(0,24,0,0)
			[BuildNativeChatChoiceGuide(
				Navigate(LOCTEXT("Native", "Chat in NeoStack"), EPage::Native, ENativeDesignEmphasis::Secondary, ENativeDesignIcon::Sparkles, "NativeChat.FirstUse.NativeRoute"),
				MakeNativeDesignAction(MoveTemp(Connections)), BodyWidth)];
	}
	TSharedRef<SWidget> BuildMenu(uint64 Visit)
	{
		const auto KeepAlive = SharedThis(this);
		return CanAct(Visit) && Page == EPage::Native && NativeMenu ? NativeMenu(CurrentVisit()) : SNullWidget::NullWidget;
	}
	FReply Connect(uint64 Visit)
	{
		if (!CanAct(Visit)) return FReply::Handled();
		const auto KeepAlive = SharedThis(this); const auto Navigate = OpenConnections;
		Navigate.ExecuteIfBound(); return FReply::Handled();
	}
	TAttribute<bool> IsCurrent;
	TAttribute<float> BodyWidth = 520.f;
	TSharedPtr<FNativeFirstUseLayout> Layout;
	TFunction<TSharedRef<SWidget>(TAttribute<bool>)> NativeMenu;
	FNativeFirstUseContent NativeContent;
	FSimpleDelegate OpenConnections;
	TSharedPtr<SBox> Body;
	TSharedPtr<SScrollBox> Scroll;
	TSharedPtr<SWidget> JourneyWidget;
	TSharedPtr<FNativeOnboardingJourney> Journey;
	FNativeOnboardingActions JourneyActions;
	TSharedPtr<SNativeTutorialHelp> TutorialHelp;
	uint64 Generation = 0;
	EPage Page = EPage::Welcome;
	// Historical route label captured only by the admitted completed-visit callback.
	FString CompletedAppName;
	bool bStopped = false, bCompletedVisit = false;
};

TSharedRef<SWidget> BuildNativeChatFirstUse(TAttribute<bool> IsCurrent, TAttribute<float> ContentWidth,
	TFunction<TSharedRef<SWidget>(TAttribute<bool>)> NativeMenu, FSimpleDelegate OpenConnections,
	TSharedPtr<FNativeOnboardingJourney> Journey, FNativeOnboardingActions JourneyActions, FNativeFirstUseContent NativeContent)
{
	return SNew(SNativeChatFirstUse).Tag("NativeChat.FirstUse").IsCurrent(MoveTemp(IsCurrent))
		.ContentWidth(MoveTemp(ContentWidth)).NativeMenu(MoveTemp(NativeMenu)).OpenConnections(MoveTemp(OpenConnections))
		.Journey(MoveTemp(Journey)).JourneyActions(MoveTemp(JourneyActions)).NativeContent(MoveTemp(NativeContent));
}
#if WITH_DEV_AUTOMATION_TESTS
FNativeFirstUseLayout NativeFirstUseLayoutForTest(const TSharedRef<SWidget>& Widget)
{ return StaticCastSharedRef<SNativeChatFirstUse>(Widget)->LayoutForTest(); }
#endif
void ShutdownNativeChatFirstUse(const TSharedRef<SWidget>& Widget)
{ StaticCastSharedRef<SNativeChatFirstUse>(Widget)->Shutdown(); }
bool FocusNativeChatFirstUse(const TSharedRef<SWidget>& Widget)
{ return StaticCastSharedRef<SNativeChatFirstUse>(Widget)->FocusCurrentAction(); }
}
#undef LOCTEXT_NAMESPACE
