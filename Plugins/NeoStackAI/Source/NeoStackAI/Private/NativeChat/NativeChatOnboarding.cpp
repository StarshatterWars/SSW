// Copyright 2026 Betide Studio. All Rights Reserved.
#include "NativeChat/NativeChatOnboarding.h"
#include "NativeChat/NativeChatOnboardingVerification.h"
#include "NativeChat/NativeChatClientConnectionsSettings.h"
#include "NativeChat/NativeChatDesign.h"
#include "NativeChat/NativeChatTutorials.h"
#include "NativeChat/NativeSettingsWake.h"
#include "AgentRuntime/ClientCandidateDiscovery.h"
#include "Containers/Ticker.h"
#include "Framework/Application/SlateApplication.h"
#include "Brushes/SlateImageBrush.h"
#include "HAL/PlatformApplicationMisc.h"
#include "HAL/PlatformTime.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Input/SComboBox.h"
#include "Widgets/Input/SMultiLineEditableTextBox.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SExpandableArea.h"
#include "Widgets/Layout/SWrapBox.h"
#include "Widgets/SNullWidget.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "NeoStack.NativeChatOnboarding"

namespace NeoStackNativeChat
{
namespace OnboardingPrivate
{
FText Text(const FString& S) { return FText::FromString(S); }
FText Text(FText S) { return S; }
FName RouteFamily(ENativeOnboardingRoute Route)
{
	switch (Route)
	{
	case ENativeOnboardingRoute::ClaudeDesktopChat: case ENativeOnboardingRoute::ClaudeCodeDesktop: case ENativeOnboardingRoute::ClaudeCodeCLI: return TEXT("Claude");
	case ENativeOnboardingRoute::CodexDesktop: case ENativeOnboardingRoute::CodexCLI: return TEXT("Codex");
	case ENativeOnboardingRoute::CopilotDesktop: case ENativeOnboardingRoute::CopilotCLI: return TEXT("Copilot");
	case ENativeOnboardingRoute::AntigravityDesktop: case ENativeOnboardingRoute::AntigravityCLI: return TEXT("Antigravity");
	default: return TEXT("NeoStack");
	}
}
const FSlateBrush* ClientIcon(ENativeOnboardingRoute Route)
{
	int32 Index = INDEX_NONE;
	switch (Route)
	{
	case ENativeOnboardingRoute::ClaudeDesktopChat: case ENativeOnboardingRoute::ClaudeCodeDesktop: case ENativeOnboardingRoute::ClaudeCodeCLI: Index = 0; break;
	case ENativeOnboardingRoute::CodexDesktop: case ENativeOnboardingRoute::CodexCLI: Index = 1; break;
	case ENativeOnboardingRoute::CopilotDesktop: case ENativeOnboardingRoute::CopilotCLI: Index = 2; break;
	default: break;
	}
	return Index != INDEX_NONE ? NativeDesignBrandBrush(static_cast<ENativeDesignBrand>(Index)) : NativeDesignIconBrush(Route == ENativeOnboardingRoute::NativeChat ? ENativeDesignIcon::Sparkles : ENativeDesignIcon::Desktop);
}

class SNativeOnboarding final : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SNativeOnboarding) {} SLATE_END_ARGS()
	void Construct(const FArguments&, const TSharedRef<FNativeOnboardingJourney>& InJourney, FNativeOnboardingActions InActions)
	{
		Journey = InJourney; Actions = MoveTemp(InActions); BodyWidth = Actions.ContentWidth;
		TOptional<FNativeOnboardingVerificationIO> VerificationFixture;
#if WITH_DEV_AUTOMATION_TESTS
		FixtureStop = Actions.StopConnectionStepForTest;
		VerificationFixture = MoveTemp(Actions.VerificationForTest);
#endif
		const auto Weak = TWeakPtr<SNativeOnboarding>(SharedThis(this));
		Verification = FNativeOnboardingVerification::Create(Journey.ToSharedRef(), TAttribute<bool>::CreateLambda([Weak]
		{
			const auto Self = Weak.Pin(); if (!Self || Self->bStopped) return false;
			const auto IsCurrent = Self->Actions.IsCurrent;
			return IsCurrent.Get() && !Self->bStopped;
		}), MoveTemp(VerificationFixture));
		SetTag(TEXT("NativeOnboarding.Journey"));
		ChildSlot[MakeNativeDesignContentColumn(SNew(SVerticalBox)
			+ SVerticalBox::Slot().AutoHeight()[BuildProgress()]
			+ SVerticalBox::Slot().AutoHeight().Padding(0, 12)[SAssignNew(Body, SBox)]
			+ SVerticalBox::Slot().AutoHeight().Padding(0, 8)[SAssignNew(Footer, SBox).Tag("NativeOnboarding.Footer").HAlign(HAlign_Left)]
			+ SVerticalBox::Slot().AutoHeight()[SAssignNew(OptionalContent, SBox).Tag("NativeOnboarding.OptionalContent")]
			+ SVerticalBox::Slot().AutoHeight().Padding(0, 8)[SNew(STextBlock).Tag("NativeOnboarding.Persistence")
				.Font(FNativeChatDesign::Get().HelperFont).ColorAndOpacity(FNativeChatDesign::Get().MutedText).AutoWrapText(AutoWrap()).WrapTextAt(Width())
				.Text_Lambda([Weak = TWeakPtr<FNativeOnboardingJourney>(Journey)] { const auto J = Weak.Pin(); return J ? J->View().PersistenceNotice : FText::GetEmpty(); })
				.Visibility_Lambda([Weak = TWeakPtr<FNativeOnboardingJourney>(Journey)] { const auto J = Weak.Pin(); return J && !J->View().PersistenceNotice.IsEmpty() ? EVisibility::Visible : EVisibility::Collapsed; })])];
		Journey->Changed.AddSP(this, &SNativeOnboarding::Refresh);
		Refresh();
	}
	~SNativeOnboarding() override { Shutdown(); }
	void Shutdown()
	{
		if (bStopped) return; bStopped = true; Journey->Changed.RemoveAll(this);
		if (Verification) Verification->Shutdown(); Verification.Reset();
		RetireStep(); Wake.Stop(); Actions = {}; SetEnabled(false);
	}
private:
	TAttribute<float> Width(float Inset = 0.f) const
	{
		if (AutomaticLayout()) return 0.f;
		return TAttribute<float>::CreateLambda([Outer = BodyWidth, Inset]
		{ const float Value = Outer.Get(0.f); return Value > 0.f ? FMath::Max(1.f, FMath::Min(Value, FNativeChatDesign::JourneyWidth) - Inset) : 0.f; });
	}
	TAttribute<bool> AutoWrap() const
	{ return TAttribute<bool>::CreateLambda([Outer = BodyWidth] { return Outer.Get(0.f) <= 0.f; }); }
	bool AutomaticLayout() const { return !BodyWidth.IsBound() && BodyWidth.Get(0.f) <= 0.f; }
	bool CanResume(const FNativeOnboardingTarget& Expected) const
	{
		if (bStopped) return false; const auto IsCurrent = Actions.IsCurrent;
		if (!IsCurrent.Get() || bStopped) return false;
		const auto Current = Journey->Target();
		return Journey->View().bPaused && Current.JourneyIdentity == Expected.JourneyIdentity && Current.Generation == Expected.Generation && Current.Route == Expected.Route && Current.Project == Expected.Project;
	}
	bool Admitted(const FNativeOnboardingTarget& Expected) const
	{
		if (bStopped) return false; const auto IsCurrent = Actions.IsCurrent;
		return IsCurrent.Get() && !bStopped && Journey->IsCurrent(Expected);
	}
	// Pause broadcasts synchronously. Only the exact paused successor may leave
	// this view; a subscriber may have retired it or started a newer visit.
	void ReturnFromPaused(const FNativeOnboardingTarget& Expected, bool bCompleted = false)
	{
		if (bStopped) return; const auto IsCurrent = Actions.IsCurrent;
		if (!IsCurrent.Get() || bStopped) return;
		const auto Current = Journey->Target();
		if (!Journey->View().bPaused || Current.JourneyIdentity != Expected.JourneyIdentity
			|| Current.Generation != Expected.Generation + 1 || Current.Route != Expected.Route || !(Current.Project == Expected.Project)) return;
		const auto Callback = bCompleted && Actions.Completed.IsBound() ? Actions.Completed : Actions.ReturnLater; Callback.ExecuteIfBound();
	}
	bool TaskComplete() const
	{
		const auto V = Journey->View();
		return V.Step == ENativeOnboardingStep::FirstTask && V.Check == ENativeOnboardingCheck::Passed && V.bProjectVerified && V.bFirstTaskSucceeded;
	}
	TAttribute<bool> Guard(const FNativeOnboardingTarget& Expected, bool bChoiceListOnly = false)
	{
		return TAttribute<bool>::CreateLambda([Weak = TWeakPtr<SNativeOnboarding>(SharedThis(this)), Expected, bChoiceListOnly]
		{ const auto Self = Weak.Pin(); return Self && Self->Admitted(Expected) && (!bChoiceListOnly || !Self->bReviewingChoice); });
	}
	TSharedRef<SButton> Action(FText Label, FName ActionTag, TFunction<void()> Invoke,
		ENativeDesignEmphasis Emphasis = ENativeDesignEmphasis::Secondary, ENativeDesignIcon Icon = ENativeDesignIcon::None, bool bChoiceListOnly = false)
	{
		const auto Expected = Journey->Target();
		FNativeDesignAction A; A.Label = Text(Label); A.Tag = ActionTag; A.Emphasis = Emphasis; A.Icon = Icon; A.IsEnabled = Guard(Expected, bChoiceListOnly);
		A.OnClicked = FOnClicked::CreateSPLambda(this, [this, Expected, bChoiceListOnly, Invoke = MoveTemp(Invoke)]
		{
			if (!Admitted(Expected) || (bChoiceListOnly && bReviewingChoice)) return FReply::Handled();
			const auto KeepAlive = SharedThis(this); Invoke(); return FReply::Handled();
		});
		return MakeNativeDesignAction(MoveTemp(A));
	}
	void RetireStep()
	{
		if (Actions.SetDetailsContent) Actions.SetDetailsContent(SNullWidget::NullWidget);
		ChoiceSupportingDetails.Reset();
		StopDiscovery();
		if (Tutorial) Tutorial->Shutdown(); Tutorial.Reset();
		if (OptionalContent) OptionalContent->SetContent(SNullWidget::NullWidget);
		if (Connection)
		{
#if WITH_DEV_AUTOMATION_TESTS
			if (bFixtureConnection) { const auto Stop = FixtureStop; if (Stop) Stop(Connection.ToSharedRef()); }
			else
#endif
			ShutdownNativeClientConnections(Connection.ToSharedRef());
		}
		++ChoiceRevision; bReviewingChoice = false; bChoosingApp = false; bShowingAlternatives = false; Suggestion.Reset(); Alternatives.Reset(); FamilyPicker.Reset(); FamilyLabel.Reset(); RecommendationHint.Reset(); RecommendationIcon.Reset(); Welcome.Reset(); WelcomeHeading.Reset(); ChoiceHeading.Reset(); ChoiceList.Reset(); ChoiceButtons.Reset(); Connection.Reset(); Primary.Reset(); Status.Reset(); StatusReason.Reset(); StatusIcon.Reset(); Detail.Reset(); DiscoveryLabel.Reset(); DiscoveryActionLabel.Reset(); Recommendation.Reset(); ChoiceDetail.Reset(); ChoiceNext.Reset();
		ChoiceBadges.Reset();
		RequestButton.Reset(); RequestLabel.Reset(); OpenButton.Reset(); RestartCheck.Reset(); PromptInstruction.Reset();
		HostInstruction.Reset(); PromptSection.Reset(); HandoffSection.Reset(); Consent.Reset(); DoneButton.Reset(); SkipButton.Reset(); LaterButton.Reset();
	}
	void Refresh()
	{
		if (bStopped) return;
		if (bRefreshing) { bRefreshAgain = true; return; }
		const auto KeepAlive = SharedThis(this);
		bRefreshing = true;
		do { bRefreshAgain = false; RefreshBody(); } while (bRefreshAgain && !bStopped);
		bRefreshing = false;
	}
	void RefreshBody()
	{
		const auto V = Journey->View(); const auto Target = Journey->Target();
		if (!bHasRendered || Rendered.Generation != Target.Generation || Rendered.Route != Target.Route || RenderedStep != V.Step)
		{
			RetireStep(); Rendered = Target; RenderedStep = V.Step; bHasRendered = true;
			Footer->SetContent(SNullWidget::NullWidget);
			if (V.bPaused)
			{
				Body->SetContent(MakeNativeDesignHeading(LOCTEXT("SetupPaused62cbdf", "Setup paused"), LOCTEXT("YourRouteIsKeptForWhenYouReturn00dc20", "Your route is kept for when you return."), ENativeDesignIcon::None, Width()));
				FNativeDesignAction Resume; Resume.Label = LOCTEXT("ResumeSetupe79929", "Resume setup"); Resume.Tag = TEXT("NativeOnboarding.Resume"); Resume.Emphasis = ENativeDesignEmphasis::Primary;
				const auto Weak = TWeakPtr<SNativeOnboarding>(SharedThis(this));
				Resume.IsEnabled = TAttribute<bool>::CreateLambda([Weak, Target] { const auto Self = Weak.Pin(); return Self && Self->CanResume(Target); });
				Resume.OnClicked = FOnClicked::CreateSPLambda(this, [this, Target]
				{ const auto KeepAlive = SharedThis(this); if (CanResume(Target)) Journey->Resume(); return FReply::Handled(); });
				Footer->SetContent(SNew(SBox).MaxDesiredWidth(248)[MakeNativeDesignAction(MoveTemp(Resume))]); UpdateLabels(); if (!bStopped) Wake.Request(); return;
			}
			if (V.Step == ENativeOnboardingStep::Choose) Body->SetContent(BuildChoose());
			else Body->SetContent(BuildSelectedStep());
			if (bStopped) { RetireStep(); return; }
			if (!Admitted(Target)) return;
			TSharedPtr<SButton> Back, Skip;
			if (V.Step == ENativeOnboardingStep::Choose)
			{
				Back = Action(LOCTEXT("Backb52b36", "Back"), TEXT("NativeOnboarding.BackToWelcome"), [this]
				{
					if (bReviewingChoice) ChangeChoice(Rendered, ChoiceRevision);
					else if (bShowingAlternatives) ShowAlternatives(false);
					else ShowAppChoices(false);
				}, ENativeDesignEmphasis::Quiet, ENativeDesignIcon::ArrowLeft);
				Back->SetVisibility(TAttribute<EVisibility>::CreateLambda([Weak = TWeakPtr<SNativeOnboarding>(SharedThis(this))]
				{ const auto Self = Weak.Pin(); return Self && Self->bChoosingApp ? EVisibility::Visible : EVisibility::Collapsed; }));
			}
			else
				Back = Action(LOCTEXT("Backb52b36", "Back"), TEXT("NativeOnboarding.Back"), [this, Target] { Journey->Back(Target); }, ENativeDesignEmphasis::Quiet, ENativeDesignIcon::ArrowLeft);
			if (V.Step == ENativeOnboardingStep::Connect || V.Step == ENativeOnboardingStep::Verify)
				Skip = Action(LOCTEXT("Skip3da474", "Skip"), TEXT("NativeOnboarding.Skip"), [this, Target]
				{ if (Journey->View().Check != ENativeOnboardingCheck::Passed) Journey->Skip(Target); }, ENativeDesignEmphasis::Quiet);
			SkipButton = Skip;
			const auto Later = Action(LOCTEXT("Later56e2f5", "Later"), TEXT("NativeOnboarding.Later"), [this, Target]
				{ if (!TaskComplete() && Journey->Pause(Target)) ReturnFromPaused(Target); }, ENativeDesignEmphasis::Quiet);
			LaterButton = Later;
			if (Skip) Footer->SetContent(MakeNativeDesignActionGroup(Back.ToSharedRef(), Skip.ToSharedRef(), Later));
			else if (Back) Footer->SetContent(SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().AutoWidth()[SNew(SBox).MaxDesiredWidth(120)[Back.ToSharedRef()]]
				+ SHorizontalBox::Slot().AutoWidth().Padding(8,0,0,0)[SNew(SBox).MaxDesiredWidth(120)[Later]]);
			else Footer->SetContent(SNew(SBox).MaxDesiredWidth(248)[Later]);
			if (V.Step == ENativeOnboardingStep::Choose && Admitted(Target)) BeginDiscovery();
		}
		UpdateLabels(); if (!bStopped) Wake.Request();
	}
	void UpdateLabels()
	{
		const auto V = Journey->View();
		const bool Manual = NativeOnboardingCheckMode(V.Route) == ENativeOnboardingCheckMode::Manual;
		const bool Done[] = {V.bHasRoute, V.bSetupPrepared || V.bProjectVerified, V.bProjectVerified, V.bFirstTaskSucceeded};
		const FText Labels[] = {LOCTEXT("Choose78b7c9", "Choose"), LOCTEXT("Connectb65463", "Connect"), LOCTEXT("Verifydda6ac", "Verify"), LOCTEXT("FirstTask5a74b5", "First task")};
		for (int32 I = 0; I < 4; ++I)
		{
			ProgressIcons[I]->SetVisibility(Done[I] ? EVisibility::Visible : EVisibility::Hidden);
			ProgressLabels[I]->SetText(FText::Format(LOCTEXT("NumberedStep", "{Number}. {Label}"), FFormatNamedArguments{{TEXT("Number"), FText::AsNumber(I + 1)}, {TEXT("Label"), Labels[I]}}));
			ProgressLabels[I]->SetColorAndOpacity(static_cast<int32>(V.Step) == I ? FNativeChatDesign::Get().Text : FNativeChatDesign::Get().MutedText);
		}
		const auto Installed = Journey->InstalledChoices();

		if (DiscoveryLabel) DiscoveryLabel->SetText(Text(DiscoveryStatus));
		if (DiscoveryActionLabel) DiscoveryActionLabel->SetText((DiscoveryTicker.IsValid() ? LOCTEXT("CancelCheck820975", "Cancel check") : LOCTEXT("CheckAgaine18504", "Check again")));
		RecommendedRoute = ENativeOnboardingRoute::NativeChat;
		if (V.Situation != ENativeOnboardingSituation::NewUser)
			for (const auto Route : Installed)
				if (!DescribeNativeOnboardingRoute(Route).bCommandLine) { RecommendedRoute = Route; break; }
		const auto SuggestedRoute = DescribeNativeOnboardingRoute(RecommendedRoute);
		if (Recommendation) Recommendation->SetText(Text(SuggestedRoute.Name));
		if (RecommendationHint) { RecommendationHint->SetText(Text(SuggestedRoute.ChoiceHint)); RecommendationHint->SetToolTipText(Text(SuggestedRoute.Description)); }
		if (RecommendationIcon) RecommendationIcon->SetImage(ClientIcon(RecommendedRoute));
		for (auto& Pair : ChoiceBadges)
		{
			const bool Suggested = Pair.Key == RecommendedRoute;
			Pair.Value->SetText((Suggested ? LOCTEXT("Recommended9ef937", "Recommended") : LOCTEXT("Installed7bb440", "Installed")));
			Pair.Value->SetVisibility(Suggested || Installed.Contains(Pair.Key) ? EVisibility::Visible : EVisibility::Collapsed);
		}

		const bool ShowOperation = V.bPending || V.bNeedsRecovery || V.bConflict || V.Check != ENativeOnboardingCheck::Idle;
		const bool CopyUnavailable = Verification && !Verification->HasCopySupport();
		const bool NeedsConnection = !Manual && V.Step == ENativeOnboardingStep::FirstTask && !V.bProjectVerified;
		const bool Expired = !Manual && V.Check == ENativeOnboardingCheck::Expired;
		const bool ReadyForTask = !Manual && V.Step == ENativeOnboardingStep::FirstTask && V.bProjectVerified && V.Check == ENativeOnboardingCheck::Idle;
		const bool ShowCopyUnavailable = CopyUnavailable && !V.bProjectVerified && !ShowOperation;
		const FText DetailedStatus = (ShowCopyUnavailable ? LOCTEXT("CopyIsnTAvailableOnThisPlatformb28666", "Copy isn't available on this platform") : (Manual
			? (V.ManualCopy == ENativeOnboardingManualCopy::Copied ? LOCTEXT("ManualCheckCopied883432", "Manual check copied") : (V.ManualCopy == ENativeOnboardingManualCopy::Failed ? LOCTEXT("TheCheckCouldnTBeCopied95223a", "The check couldn't be copied") : LOCTEXT("GuidedChecksArenTAvailableForThisConnectionYet5fbc52", "Guided checks aren't available for this connection yet"))) : (NeedsConnection ? LOCTEXT("CheckTheConnectionFirst4ef0d5", "Check the connection first") : (ReadyForTask ? LOCTEXT("ReadyForYourFirstTask275067", "Ready for your first task") : (V.bProjectVerified || ShowOperation ? V.Status : LOCTEXT("ConnectionNotCheckedYet59c3fc", "Connection not checked yet"))))));
		FText ShortStatus;
		if (ShowCopyUnavailable) ShortStatus = LOCTEXT("CopyUnavailable9389d0", "Copy unavailable");
		else if (Manual) ShortStatus = V.ManualCopy == ENativeOnboardingManualCopy::Copied ? LOCTEXT("CheckCopiedc44bff", "Check copied")
			: V.ManualCopy == ENativeOnboardingManualCopy::Failed ? LOCTEXT("CopyFailedbd5acb", "Copy failed") : LOCTEXT("ManualVerificationbb2220", "Manual verification");
		else if (NeedsConnection) ShortStatus = LOCTEXT("ConnectionRequiredc34590", "Connection required");
		else if (V.Check == ENativeOnboardingCheck::Failed) ShortStatus = V.Failure == ENativeOnboardingFailure::Copy ? LOCTEXT("CopyFailedbd5acb", "Copy failed")
			: V.Failure == ENativeOnboardingFailure::OpenApp ? LOCTEXT("AppCouldNotOpen06ede3", "App could not open") : LOCTEXT("CheckFailed0ddb84", "Check failed");
		else if (Expired) ShortStatus = LOCTEXT("CheckExpireda06ddf", "Check expired");
		else if (V.Check == ENativeOnboardingCheck::Waiting) ShortStatus = LOCTEXT("WaitingForYourApp29c16f", "Waiting for your app");
		else if (V.Check == ENativeOnboardingCheck::Running) ShortStatus = V.Step == ENativeOnboardingStep::Verify ? LOCTEXT("CheckingConnectionb54edd", "Checking connection") : LOCTEXT("RunningFirstTask163dcc", "Running first task");
		else if (V.bFirstTaskSucceeded) ShortStatus = LOCTEXT("FirstTaskComplete745b64", "First task complete");
		else if (ReadyForTask) ShortStatus = LOCTEXT("ReadyForFirstTaske6b80b", "Ready for first task");
		else if (V.bProjectVerified) ShortStatus = LOCTEXT("ConnectionVerifiedd73fcc", "Connection verified");
		else ShortStatus = LOCTEXT("NotChecked22705e", "Not checked");
		if (Status) { Status->SetText(Text(ShortStatus)); Status->SetToolTipText(DetailedStatus); }
		if (StatusReason) StatusReason->SetText(DetailedStatus);
		const bool Failed = ShowCopyUnavailable || Expired || V.Check == ENativeOnboardingCheck::Failed || (Manual && V.ManualCopy == ENativeOnboardingManualCopy::Failed);
		if (StatusIcon) StatusIcon->SetImage(NativeDesignIconBrush(Failed ? ENativeDesignIcon::Warning
			: V.bFirstTaskSucceeded || (!Manual && V.Check == ENativeOnboardingCheck::Passed) ? ENativeDesignIcon::Check
			: V.Check == ENativeOnboardingCheck::Running ? ENativeDesignIcon::Search : ENativeDesignIcon::Info));
		if (Detail) Detail->SetText((ShowCopyUnavailable ? LOCTEXT("YouCanContinueInYourAppSetupStaysUnverifiedHered9e39c", "You can continue in your app; setup stays unverified here.") : (Manual
			? (V.ManualCopy == ENativeOnboardingManualCopy::Copied ? LOCTEXT("SwitchToYourAppAndSendItSetupRemainsUnverifiedHerea07322", "Switch to your app and send it. Setup remains unverified here.") : (V.ManualCopy == ENativeOnboardingManualCopy::Failed ? LOCTEXT("TryCopyingAgainOrReturnLater707b22", "Try copying again, or return later.") : LOCTEXT("RunTheReadOnlyCheckInYourAppAndReviewItsResultThere0038ab", "Run the read-only check in your app and review its result there."))) : (NeedsConnection ? LOCTEXT("CompleteTheConnectionCheckBeforeSendingYourFirstTask306441", "Complete the connection check before sending your first task.") : (Expired ? LOCTEXT("CopyANewCheckAndSendItInYourApp20570f", "Copy a new check and send it in your app.") : (V.bProjectVerified || ShowOperation ? V.Detail : LOCTEXT("OnlyASuccessfulCheckFromYourAppWillCompleteThisStep845976", "Only a successful check from your app will complete this step.")))))));
		if (Detail) Detail->SetVisibility(ReadyForTask ? EVisibility::Collapsed : EVisibility::Visible);
		const bool SettledOrRunning = !Manual && (V.Check == ENativeOnboardingCheck::Running || V.Check == ENativeOnboardingCheck::Passed);
		const bool ShowInstructions = Manual || (!NeedsConnection && !Expired && !SettledOrRunning && V.Check != ENativeOnboardingCheck::Waiting);
		if (HostInstruction) HostInstruction->SetVisibility(ShowInstructions && V.Step == ENativeOnboardingStep::Verify ? EVisibility::Visible : EVisibility::Collapsed);
		if (PromptSection) PromptSection->SetVisibility(ShowInstructions ? EVisibility::Visible : EVisibility::Collapsed);
		if (HandoffSection) HandoffSection->SetVisibility(SettledOrRunning ? EVisibility::Collapsed : EVisibility::Visible);
		if (Consent) Consent->SetVisibility(SettledOrRunning || NeedsConnection || Expired ? EVisibility::Collapsed : EVisibility::Visible);
		if (SkipButton) SkipButton->SetVisibility(V.Check == ENativeOnboardingCheck::Passed ? EVisibility::Collapsed : EVisibility::Visible);
		if (LaterButton) LaterButton->SetVisibility(TaskComplete() ? EVisibility::Collapsed : EVisibility::Visible);
		if (PromptInstruction && Verification)
		{
			PromptInstruction->SetText((CopyUnavailable ? LOCTEXT("CopyTheTextBelowIntoYourApp47f4f6", "Copy the text below into your app.") : (V.Step == ENativeOnboardingStep::FirstTask && V.bProjectVerified ? LOCTEXT("SendInTheSameAppConversation837efa", "Send in the same app conversation.") : LOCTEXT("CopyPasteAndSendInYourAppc66f08", "Copy, paste and send in your app."))));
			PromptInstruction->SetToolTipText(Text(Verification->Instruction()));
		}
		if (RequestButton && Verification)
		{
			const auto Button = RequestButton; const auto Helper = Verification;
			const bool Verify = V.Step == ENativeOnboardingStep::Verify;
			const bool Retry = V.Check == ENativeOnboardingCheck::Expired || V.Check == ENativeOnboardingCheck::Failed;
			const FText Label = (CopyUnavailable ? LOCTEXT("CopyUnavailable9389d0", "Copy unavailable") : (Manual ? LOCTEXT("CopyManualCheck55e313", "Copy manual check") : (V.Check == ENativeOnboardingCheck::Waiting ? LOCTEXT("CopyRequestAgainba1f87", "Copy request again") : (Retry ? LOCTEXT("CopyANewCheck8fcd5b", "Copy a new check") : (Verify ? LOCTEXT("CopyConnectionCheck71aa7e", "Copy connection check") : LOCTEXT("CopyFirstTask5d9278", "Copy first task"))))));
			RequestLabel->SetText(Label); RequestButton->SetToolTipText(Label);
#if WITH_ACCESSIBILITY
			RequestButton->SetAccessibleBehavior(EAccessibleBehavior::Custom, Label);
#endif
			const bool Enabled = Helper->CanCopy(Journey->Target());
			if (bStopped || Verification != Helper || RequestButton != Button) return;
			Button->SetEnabled(Enabled);
			Button->SetVisibility(SettledOrRunning || NeedsConnection ? EVisibility::Collapsed : EVisibility::Visible);
		}
		if (OpenButton && Verification)
		{
			const auto Button = OpenButton; const auto Helper = Verification;
			const bool Visible = !SettledOrRunning && Helper->CanOpen(Journey->Target());
			if (bStopped || Verification != Helper || OpenButton != Button) return;
			Button->SetVisibility(Visible ? EVisibility::Visible : EVisibility::Collapsed);
		}
		if (RestartCheck) RestartCheck->SetVisibility(!Manual && V.Step == ENativeOnboardingStep::FirstTask && !V.bProjectVerified ? EVisibility::Visible : EVisibility::Collapsed);
		if (DoneButton)
		{
			const auto Button = DoneButton; const bool Enabled = Admitted(Journey->Target()) && TaskComplete();
			if (bStopped || DoneButton != Button) return;
			Button->SetEnabled(Enabled); Button->SetVisibility(Enabled ? EVisibility::Visible : EVisibility::Collapsed);
		}
		if (Primary)
		{
			const auto Button = Primary; const bool Enabled = Admitted(Journey->Target()) && V.bCanContinue;
			if (bStopped || Primary != Button) return;
			Button->SetEnabled(Enabled);
			Button->SetVisibility(V.bCanContinue ? EVisibility::Visible : EVisibility::Collapsed);
		}
	}
	TSharedRef<SWidget> BuildProgress()
	{
		auto Row = SNew(SHorizontalBox);
		for (int32 I = 0; I < 4; ++I) Row->AddSlot().AutoWidth().Padding(0, 0, I < 3 ? 16 : 0, 0)[SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0, 0, 4, 0)[SAssignNew(ProgressIcons[I], SImage).Image(NativeDesignIconBrush(ENativeDesignIcon::Check)).DesiredSizeOverride(FVector2D(12))]
			+ SHorizontalBox::Slot().AutoWidth()[SAssignNew(ProgressLabels[I], STextBlock).Font(FNativeChatDesign::Get().HelperFont)]];
		return MakeNativeDesignProgress(Row, TAttribute<FText>::CreateLambda([Weak = TWeakPtr<FNativeOnboardingJourney>(Journey)]
		{
			const auto Current = Weak.Pin();
			return FText::Format(NSLOCTEXT("NeoStackOnboarding", "CompactProgress", "Step {0} of 4"), FText::AsNumber(Current ? static_cast<int32>(Current->View().Step) + 1 : 1));
		}), TEXT("NativeOnboarding.Progress"));
	}

	static TSharedRef<SWidget> FamilyCopy(FName Family)
	{
		const ENativeOnboardingRoute Route = Family == TEXT("Claude") ? ENativeOnboardingRoute::ClaudeDesktopChat
			: Family == TEXT("Codex") ? ENativeOnboardingRoute::CodexDesktop
			: Family == TEXT("Copilot") ? ENativeOnboardingRoute::CopilotDesktop
			: Family == TEXT("Antigravity") ? ENativeOnboardingRoute::AntigravityDesktop : ENativeOnboardingRoute::NativeChat;
		const FText Hint = Family == TEXT("Claude") ? LOCTEXT("ChatCodeOrTerminald4a906", "Chat, Code or terminal")
			: Family == TEXT("NeoStack") ? LOCTEXT("WorkInsideUnreal012f5b", "Work inside Unreal") : LOCTEXT("AppOrTerminalefaaa2", "App or terminal");
		return MakeNativeDesignOptionCopy(Text(Family.ToString()), Text(Hint), ClientIcon(Route));
	}
	void SelectFamily(FName Family)
	{
		if (!Admitted(Rendered) || !bShowingAlternatives || bReviewingChoice || !FamilyOptions->Contains(Family)) return;
		SelectedFamily = Family;
		if (FamilyLabel) FamilyLabel->SetContent(FamilyCopy(Family));
		for (auto& Pair : ChoiceButtons)
			if (const auto Button = Pair.Value.Pin()) Button->SetVisibility(RouteFamily(Pair.Key) == Family ? EVisibility::Visible : EVisibility::Collapsed);
		Wake.Request();
	}

	TSharedRef<SWidget> Choice(ENativeOnboardingRoute Route)
	{
		const auto R = DescribeNativeOnboardingRoute(Route); const auto& D = FNativeChatDesign::Get();
		TSharedPtr<STextBlock> Badge; const auto Expected = Journey->Target();
		FNativeDesignAction A; A.Label = Text(R.Name); A.ToolTip = FText::Format(LOCTEXT("RouteDetails", "{Description}\n{Account}"), FFormatNamedArguments{{TEXT("Description"), R.Description}, {TEXT("Account"), R.Account}});
		A.Tag = *FString::Printf(TEXT("NativeOnboarding.Route.%d"), static_cast<int32>(Route)); A.IsEnabled = Guard(Expected, true);
		A.OnClicked = FOnClicked::CreateSPLambda(this, [this, Route, Expected] { const auto KeepAlive = SharedThis(this); if (Admitted(Expected) && bShowingAlternatives && RouteFamily(Route) == SelectedFamily) SelectChoice(Route); return FReply::Handled(); });
		const auto Card = MakeNativeDesignCardAction(SNew(SVerticalBox)
			+ SVerticalBox::Slot().AutoHeight()[MakeNativeDesignOptionCopy(Text(R.Name), Text(R.ChoiceHint), ClientIcon(Route))]
			+ SVerticalBox::Slot().AutoHeight().Padding(30,4,0,0)[SAssignNew(Badge, STextBlock).Font(D.HelperFont).ColorAndOpacity(D.MutedText)], MoveTemp(A), FMargin(16));
		Card->SetVisibility(RouteFamily(Route) == SelectedFamily ? EVisibility::Visible : EVisibility::Collapsed);
		ChoiceButtons.Add(Route, Card); ChoiceBadges.Add(Route, Badge); return Card;
	}
	bool UsesAccountChoices() const
	{ return Actions.UseNativeAgent.IsBound() && Journey->View().Situation == ENativeOnboardingSituation::ExistingAccount; }
	void ChooseNativeAccount(const FString& RegistryId)
	{
		if (!bChoosingApp || bShowingAlternatives || bReviewingChoice || bNativeHandedOff || !UsesAccountChoices()) return;
		// This page grants one explicit handoff, never automatic installation on discovery.
		bNativeHandedOff = true; NativeAccountError = FText();
		const auto Expected = Journey->Target(); const uint64 Choice = ChoiceRevision;
		const auto Callback = Actions.UseNativeAgent; FText Error;
		const bool Accepted = Callback.IsBound() && Callback.Execute(RegistryId, Error);
		// Host callbacks can retire this page or navigate synchronously. Never
		// publish an old failure into a new account-choice visit.
		if (!Admitted(Expected) || ChoiceRevision != Choice || !bChoosingApp || bShowingAlternatives || bReviewingChoice) return;
		if (!Accepted)
		{
			bNativeHandedOff = false;
			NativeAccountError = Error.IsEmpty() ? LOCTEXT("AccountSetupFailed", "Setup could not start.") : Error;
			Wake.Request();
		}
	}
	TSharedRef<SWidget> AccountFailure()
	{
		const auto Weak = TWeakPtr<SNativeOnboarding>(SharedThis(this));
		const auto Chip = MakeNativeDesignStatusChip(SNew(STextBlock).Tag("NativeOnboarding.Account.Error").Font(FNativeChatDesign::Get().HelperFont)
			.ColorAndOpacity(FNativeChatDesign::Get().Text).OverflowPolicy(ETextOverflowPolicy::Ellipsis)
			.Text(LOCTEXT("SetupFailedTryAgainaf609d", "Setup failed. Try again."))
			.ToolTipText_Lambda([Weak] { const auto Self = Weak.Pin(); return Self ? Self->NativeAccountError : FText(); }), ENativeDesignIcon::Warning);
		Chip->SetVisibility(TAttribute<EVisibility>::CreateLambda([Weak] { const auto Self = Weak.Pin(); return Self && !Self->NativeAccountError.IsEmpty() ? EVisibility::Visible : EVisibility::Collapsed; }));
		return Chip;
	}
	void ShowAppChoices(bool Show)
	{
		if (!Admitted(Rendered) || bReviewingChoice || !Welcome || !ChoiceList) return;
		bChoosingApp = Show; bShowingAlternatives = false; bNativeHandedOff = false; NativeAccountError = FText(); ++ChoiceRevision;
		if (ChoiceHeading) { ChoiceHeading->SetText(LOCTEXT("YourWorkspace68d409", "Your workspace")); ChoiceHeading->SetVisibility(UsesAccountChoices() ? EVisibility::Collapsed : EVisibility::Visible); }
		if (Suggestion) Suggestion->SetVisibility(UsesAccountChoices() ? EVisibility::Collapsed : EVisibility::Visible);
		if (AccountChoices) AccountChoices->SetVisibility(UsesAccountChoices() ? EVisibility::Visible : EVisibility::Collapsed);
		if (Alternatives) Alternatives->SetVisibility(EVisibility::Collapsed);
		Welcome->SetVisibility(Show ? EVisibility::Collapsed : EVisibility::Visible);
		ChoiceList->SetVisibility(Show ? EVisibility::Visible : EVisibility::Collapsed);
		UpdateLabels(); const auto Reveal = Actions.Reveal; if (Reveal) Reveal(Show ? ChoiceList.ToSharedRef() : Welcome.ToSharedRef());
		if (!bStopped) Wake.Request();
	}

	void ShowAlternatives(bool Show)
	{
		if (!Admitted(Rendered) || !bChoosingApp || bReviewingChoice || !Suggestion || !Alternatives) return;
		bShowingAlternatives = Show;
		if (Show && FamilyPicker) { FamilyPicker->SetSelectedItem(RouteFamily(RecommendedRoute)); SelectFamily(RouteFamily(RecommendedRoute)); }
		Suggestion->SetVisibility(Show || UsesAccountChoices() ? EVisibility::Collapsed : EVisibility::Visible);
		if (AccountChoices) AccountChoices->SetVisibility(!Show && UsesAccountChoices() ? EVisibility::Visible : EVisibility::Collapsed);
		Alternatives->SetVisibility(Show ? EVisibility::Visible : EVisibility::Collapsed);
		ChoiceHeading->SetVisibility(Show || UsesAccountChoices() ? EVisibility::Collapsed : EVisibility::Visible);
		const auto Reveal = Actions.Reveal; if (Reveal) Reveal(Show ? StaticCastSharedRef<SWidget>(FamilyPicker.ToSharedRef()) : StaticCastSharedRef<SWidget>(ChoiceHeading.ToSharedRef()));
		if (!bStopped) Wake.Request();
	}

	TSharedRef<SWidget> BuildChoose()
	{
		const auto& D = FNativeChatDesign::Get();
		auto Situations = SNew(SVerticalBox);
		const FText Labels[] = {LOCTEXT("IHaveAnApp9b2ba7", "I have an app"), LOCTEXT("IHaveAnAccount017e9c", "I have an account"), LOCTEXT("IMNew31988b", "I'm new"), LOCTEXT("HelpMeChoosef46cf0", "Help me choose")};
		const FText Descriptions[] = {LOCTEXT("ConnectYourApp21ba99", "Connect your app"), LOCTEXT("UseYourSubscriptionae2c66", "Use your subscription"), LOCTEXT("StartWithGuidedSetup3147df", "Start with guided setup"), LOCTEXT("CompareYourOptionsc95847", "Compare your options")};
		const ENativeDesignIcon Icons[] = {ENativeDesignIcon::Desktop, ENativeDesignIcon::Person, ENativeDesignIcon::Sparkles, ENativeDesignIcon::Help};
		const auto Expected = Journey->Target(); const auto Weak = TWeakPtr<SNativeOnboarding>(SharedThis(this));
		for (uint8 I = 0; I < 4; ++I) Situations->AddSlot().AutoHeight().Padding(0, 4)[SNew(SCheckBox)
			.Style(&D.ChoiceCardStyle)
			.Tag(*FString::Printf(TEXT("NativeOnboarding.Situation.%d"), I)).IsEnabled(Guard(Expected, true))
			.IsChecked_Lambda([Weak, Expected, I] { const auto Self = Weak.Pin(); return Self && Self->Admitted(Expected) && !Self->bReviewingChoice && !Self->bChoosingApp
				&& Self->Journey->View().Situation == static_cast<ENativeOnboardingSituation>(I) ? ECheckBoxState::Checked : ECheckBoxState::Unchecked; })
			.OnCheckStateChanged(FOnCheckStateChanged::CreateSPLambda(this, [this, Expected, I](ECheckBoxState Checked)
			{ const auto KeepAlive = SharedThis(this); if (Checked == ECheckBoxState::Checked && Admitted(Expected) && !bReviewingChoice && !bChoosingApp) Journey->SetSituation(static_cast<ENativeOnboardingSituation>(I)); }))
			[SNew(SBox).MinDesiredHeight(56).VAlign(VAlign_Center).Padding(16, 8)[SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().FillWidth(1)[MakeNativeDesignOptionCopy(Text(Labels[I]), Text(Descriptions[I]), NativeDesignIconBrush(Icons[I]))]
				+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)[SNew(SBox).WidthOverride(16).HeightOverride(16)
					[SNew(SImage).Image(NativeDesignIconBrush(ENativeDesignIcon::Check)).Visibility_Lambda([Weak, I]
					{ const auto Self = Weak.Pin(); return Self && Self->Journey->View().Situation == static_cast<ENativeOnboardingSituation>(I) ? EVisibility::Visible : EVisibility::Hidden; })]]]]];
		auto Apps = SNew(SVerticalBox);
		FamilyOptions = MakeShared<TArray<FName>>(TArray<FName>{TEXT("Claude"), TEXT("Codex"), TEXT("Copilot"), TEXT("Antigravity"), TEXT("NeoStack")});
		SelectedFamily = RouteFamily(RecommendedRoute);
		FamilyPicker = SNew(SComboBox<FName>).Tag("NativeOnboarding.Family")
			.OptionsSource(FamilyOptions.Get()).InitiallySelectedItem(SelectedFamily).ButtonStyle(&D.SecondaryButton)
			.ContentPadding(FMargin(16,8)).ForegroundColor(D.Text).MaxListHeight(300)
			.IsEnabled(Guard(Expected, true))
			.OnGenerateWidget_Lambda([Options = FamilyOptions](FName Family) { return FamilyCopy(Family); })
			.OnSelectionChanged(SComboBox<FName>::FOnSelectionChanged::CreateSPLambda(this, [this, Expected, Options = FamilyOptions](FName Family, ESelectInfo::Type) { const auto KeepAlive = SharedThis(this); if (Admitted(Expected) && FamilyOptions == Options) SelectFamily(Family); }))
			[SAssignNew(FamilyLabel, SBox)[FamilyCopy(SelectedFamily)]];
		for (auto Route : {ENativeOnboardingRoute::NativeChat, ENativeOnboardingRoute::ClaudeDesktopChat, ENativeOnboardingRoute::ClaudeCodeDesktop,
			ENativeOnboardingRoute::CodexDesktop, ENativeOnboardingRoute::CopilotDesktop, ENativeOnboardingRoute::AntigravityDesktop,
			ENativeOnboardingRoute::ClaudeCodeCLI, ENativeOnboardingRoute::CodexCLI, ENativeOnboardingRoute::CopilotCLI, ENativeOnboardingRoute::AntigravityCLI})
			Apps->AddSlot().AutoHeight()[SNew(SBox).Padding(0,4)
				.Visibility_Lambda([Weak, Route] { const auto Self = Weak.Pin(); return Self && RouteFamily(Route) == Self->SelectedFamily ? EVisibility::Visible : EVisibility::Collapsed; })
				[Choice(Route)]];
		Welcome = SNew(SVerticalBox)
			+ SVerticalBox::Slot().AutoHeight()[SAssignNew(WelcomeHeading, STextBlock).Font(D.TitleFont).Text(LOCTEXT("WhatBringsYouHere0d640b", "What brings you here?")).AutoWrapText(AutoWrap()).WrapTextAt(Width()).WrappingPolicy(ETextWrappingPolicy::AllowPerCharacterWrapping)]
			+ SVerticalBox::Slot().AutoHeight().Padding(0,16,0,0)[Situations]
			+ SVerticalBox::Slot().AutoHeight().Padding(0,16,0,0)[Action(LOCTEXT("FindMySetup3736dd", "Find my setup"), TEXT("NativeOnboarding.FindSetup"), [this] { ShowAppChoices(true); }, ENativeDesignEmphasis::Primary, ENativeDesignIcon::ArrowRight, true)];
		Suggestion = SNew(SVerticalBox)
			+ SVerticalBox::Slot().AutoHeight()[MakeNativeDesignCard(SNew(SVerticalBox)
				+ SVerticalBox::Slot().AutoHeight()[SNew(STextBlock).Font(D.HelperFont).ColorAndOpacity(D.MutedText).Text(LOCTEXT("RecommendedForYoub0bf6d", "Recommended for you"))]
				+ SVerticalBox::Slot().AutoHeight().Padding(0,12)[SNew(SHorizontalBox)
					+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0,0,12,0)[SAssignNew(RecommendationIcon,SImage).DesiredSizeOverride(FVector2D(18))]
					+ SHorizontalBox::Slot().FillWidth(1)[SNew(SVerticalBox)
						+ SVerticalBox::Slot().AutoHeight()[SAssignNew(Recommendation, STextBlock).Font(D.SectionFont).Tag("NativeOnboarding.Recommendation").OverflowPolicy(ETextOverflowPolicy::Ellipsis)]
						+ SVerticalBox::Slot().AutoHeight().Padding(0,4,0,0)[SAssignNew(RecommendationHint, STextBlock).Font(D.HelperFont).ColorAndOpacity(D.MutedText).OverflowPolicy(ETextOverflowPolicy::Ellipsis)]]]
				+ SVerticalBox::Slot().AutoHeight()[Action(LOCTEXT("UseRecommendede66bad", "Use recommended"), TEXT("NativeOnboarding.UseRecommended"), [this] { if (!bShowingAlternatives) SelectChoice(RecommendedRoute); }, ENativeDesignEmphasis::Primary, ENativeDesignIcon::ArrowRight, true)] )]
			+ SVerticalBox::Slot().AutoHeight().Padding(0,12,0,0)[Action(LOCTEXT("ChooseAnotherApp593146", "Choose another app"), TEXT("NativeOnboarding.ShowAlternatives"), [this] { ShowAlternatives(true); }, ENativeDesignEmphasis::Secondary, ENativeDesignIcon::Desktop, true)];
		Alternatives = SNew(SVerticalBox).Visibility(EVisibility::Collapsed)
			+ SVerticalBox::Slot().AutoHeight().Padding(0,12,0,8)[FamilyPicker.ToSharedRef()]
			+ SVerticalBox::Slot().AutoHeight()[Apps];
		const auto AccountAction = [this, &D](FText Label, FText Description, FName ActionTag,
			const FSlateBrush* Icon, TFunction<void()> Invoke, ENativeDesignEmphasis Emphasis)
		{
			const auto Button = Action(Label, ActionTag, MoveTemp(Invoke), Emphasis, ENativeDesignIcon::None, true);
			// Keep the same owned action; shared option copy supplies brand identity
			// and a scannable purpose without introducing a second button style.
			Button->SetContent(SNew(SBox).WidthOverride_Lambda([AccountWidth = Width(24)] { return FOptionalSize(AccountWidth.Get()); }).Padding(FMargin(0,D.SettingRowGap))
				[MakeNativeDesignOptionCopy(Text(Label), Text(Description), Icon)]);
			Button->SetToolTipText(FText::Format(LOCTEXT("ChoiceDetails", "{Label}\n{Description}"), FFormatNamedArguments{{TEXT("Label"), Label}, {TEXT("Description"), Description}}));
			return Button;
		};
		AccountChoices = SNew(SVerticalBox).Visibility(EVisibility::Collapsed)
			+ SVerticalBox::Slot().AutoHeight()[MakeNativeDesignHeading(LOCTEXT("YourAccount4ab291", "Your account"),
				LOCTEXT("UseYourSubscriptionInUnrealb2dc13", "Use your subscription in Unreal."), ENativeDesignIcon::None, Width())]
			+ SVerticalBox::Slot().AutoHeight().Padding(0,D.SettingRowGap,0,0)[AccountFailure()]
			+ SVerticalBox::Slot().AutoHeight().Padding(0,D.SectionGap,0,0)[AccountAction(LOCTEXT("Chatgpt495265", "ChatGPT"), LOCTEXT("UseCodexInUnrealf3109b", "Use Codex in Unreal"), TEXT("NativeOnboarding.Account.ChatGPT"),
				ClientIcon(ENativeOnboardingRoute::CodexDesktop), [this] { ChooseNativeAccount(TEXT("codex-acp")); }, ENativeDesignEmphasis::Primary)]
			+ SVerticalBox::Slot().AutoHeight().Padding(0,D.SettingRowGap,0,0)[AccountAction(LOCTEXT("Claudef60dab", "Claude"), LOCTEXT("UseClaudeCodeInUnreal898b5a", "Use Claude Code in Unreal"), TEXT("NativeOnboarding.Account.Claude"),
				ClientIcon(ENativeOnboardingRoute::ClaudeCodeDesktop), [this] { ChooseNativeAccount(TEXT("claude-acp")); }, ENativeDesignEmphasis::Secondary)]
			+ SVerticalBox::Slot().AutoHeight().Padding(0,D.SettingRowGap,0,0)[AccountAction(LOCTEXT("UseAnotherApp7c2cb8", "Use another app"), LOCTEXT("ConnectOutsideUnreald84380", "Connect outside Unreal"), TEXT("NativeOnboarding.Account.External"),
				NativeDesignIconBrush(ENativeDesignIcon::Desktop), [this] { ShowAlternatives(true); }, ENativeDesignEmphasis::Quiet)];
		ChoiceList = SNew(SVerticalBox).Visibility(EVisibility::Collapsed)
			+ SVerticalBox::Slot().AutoHeight()[SAssignNew(ChoiceHeading, STextBlock).Font(D.TitleFont).Text(LOCTEXT("YourWorkspace68d409", "Your workspace")).OverflowPolicy(ETextOverflowPolicy::Ellipsis)]
			+ SVerticalBox::Slot().AutoHeight().Padding(0,16,0,0)[Suggestion.ToSharedRef()]
			+ SVerticalBox::Slot().AutoHeight()[AccountChoices.ToSharedRef()]
			+ SVerticalBox::Slot().AutoHeight()[Alternatives.ToSharedRef()]
			+ SVerticalBox::Slot().AutoHeight().Padding(0,12,0,0)[Details(SNew(SVerticalBox)
				+ SVerticalBox::Slot().AutoHeight()[SAssignNew(DiscoveryLabel, STextBlock).Font(D.HelperFont).AutoWrapText(AutoWrap()).WrapTextAt(Width()).Tag("NativeOnboarding.Discovery")]
				+ SVerticalBox::Slot().AutoHeight()[DiscoveryAction()], "NativeOnboarding.ChoiceDetails")];
		return SNew(SVerticalBox)
			+ SVerticalBox::Slot().AutoHeight()[Welcome.ToSharedRef()]
			+ SVerticalBox::Slot().AutoHeight()[ChoiceList.ToSharedRef()]
			+ SVerticalBox::Slot().AutoHeight()[SAssignNew(ChoiceDetail, SBox).Visibility(EVisibility::Collapsed)];
	}

	TSharedRef<SWidget> DiscoveryAction()
	{
		auto Button = Action(LOCTEXT("CancelCheck820975", "Cancel check"), TEXT("NativeOnboarding.CancelDiscovery"), [this]
		{
			if (DiscoveryTicker.IsValid()) { StopDiscovery(); DiscoveryStatus = LOCTEXT("AppCheckCancelledYouCanStillChooseAnyRoutedddfae", "App check cancelled. You can still choose any route."); }
			else BeginDiscovery();
			UpdateLabels(); Wake.Request();
		}, ENativeDesignEmphasis::Quiet, ENativeDesignIcon::None, true);
		Button->SetContent(SAssignNew(DiscoveryActionLabel, STextBlock).Font(FNativeChatDesign::Get().HelperFont));
		return Button;
	}

	TSharedRef<SWidget> RouteDetails(const FNativeOnboardingRouteInfo& Route, FName DetailsTag, TSharedPtr<SWidget> Extra = nullptr, bool IncludeHost = true)
	{
		const auto& D = FNativeChatDesign::Get(); auto Rows = SNew(SVerticalBox);
		TArray<FText> Copies = {Route.Description, Route.Where, Route.Account, FText::FromString(Journey->Target().Project.CanonicalProject)};
		if (IncludeHost) Copies.Insert(Route.HostStep, 3);
		for (const FText& Copy : Copies)
			Rows->AddSlot().AutoHeight().Padding(0, 4)[SNew(STextBlock).Font(D.HelperFont).ColorAndOpacity(D.MutedText)
				.AutoWrapText(AutoWrap()).WrapTextAt(Width()).Text(Text(Copy))];
		if (Extra) Rows->AddSlot().AutoHeight().Padding(0, 8, 0, 0)[Extra.ToSharedRef()];
		return Details(Rows, DetailsTag);
	}
	TSharedRef<SWidget> Details(TSharedRef<SWidget> Content, FName DetailsTag)
	{
		if (DetailsTag == FName("NativeOnboarding.ChoiceDetails")) ChoiceSupportingDetails = Content;
		if (Actions.SetDetailsContent) { Actions.SetDetailsContent(Content); return SNullWidget::NullWidget; }
		return MakeNativeDesignDetails(Content, DetailsTag);
	}

	void SelectChoice(ENativeOnboardingRoute Route)
	{
		if (!Admitted(Rendered) || RenderedStep != ENativeOnboardingStep::Choose || !bChoosingApp || bReviewingChoice || !ChoiceList) return;
		const auto R = DescribeNativeOnboardingRoute(Route); const auto Expected = Rendered;
		bReviewingChoice = true; ReviewedRoute = Route; ChoiceList->SetVisibility(EVisibility::Collapsed); ChoiceDetail->SetVisibility(EVisibility::Visible);
		const uint64 Selection = ++ChoiceRevision; if (ChoiceNext) ChoiceNext->SetEnabled(false);
		ChoiceNext = Action(LOCTEXT("Continue2e0262", "Continue"), TEXT("NativeOnboarding.ChooseContinue"), [this, Route, Expected, Selection] { if (bReviewingChoice && Selection == ChoiceRevision) Journey->Choose(Route, Expected); }, ENativeDesignEmphasis::Primary, ENativeDesignIcon::ArrowRight);
		ChoiceDetail->SetContent(SNew(SVerticalBox)
			+ SVerticalBox::Slot().AutoHeight()[MakeNativeDesignHeading(LOCTEXT("ReadyToConnecta75c64", "Ready to connect?"), Text(R.Name), ENativeDesignIcon::None, Width())]
			+ SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Left).Padding(0, 16)[ChoiceNext.ToSharedRef()]
			+ SVerticalBox::Slot().AutoHeight()[RouteDetails(R, TEXT("NativeOnboarding.RouteDetails"))]);

		const auto Reveal = Actions.Reveal; if (Reveal) Reveal(ChoiceDetail.ToSharedRef());
		if (Admitted(Expected) && bReviewingChoice && Selection == ChoiceRevision)
		{ FocusIfVisible(ChoiceNext); if (!bStopped) Wake.Request(); }
	}
	void FocusIfVisible(const TSharedPtr<SWidget>& Widget)
	{
		if (Widget && FSlateApplication::IsInitialized() && FSlateApplication::Get().FindWidgetWindow(Widget.ToSharedRef()))
			FSlateApplication::Get().SetKeyboardFocus(Widget, EFocusCause::Navigation);
	}
	void ChangeChoice(const FNativeOnboardingTarget& Expected, uint64 Selection)
	{
		if (!Admitted(Expected) || !bReviewingChoice || Selection != ChoiceRevision) return;
		++ChoiceRevision; bReviewingChoice = false;
		if (ChoiceNext) ChoiceNext->SetEnabled(false); ChoiceNext.Reset();
		ChoiceDetail->SetVisibility(EVisibility::Collapsed); // Keep the current button alive until this event returns.
		ChoiceList->SetVisibility(EVisibility::Visible);
		if (Actions.SetDetailsContent && ChoiceSupportingDetails) Actions.SetDetailsContent(ChoiceSupportingDetails.ToSharedRef());
		const auto Reveal = Actions.Reveal; if (Reveal) Reveal(ChoiceList.ToSharedRef());
		if (Admitted(Expected) && !bReviewingChoice && ChoiceRevision == Selection + 1)
		{ FocusIfVisible(ChoiceButtons.FindRef(ReviewedRoute).Pin()); if (!bStopped) Wake.Request(); }
	}
	TSharedRef<SWidget> BuildTutorial(ENativeTutorialTopic Topic)
	{
		Tutorial = BuildNativeTutorialCard(Topic, ENativeTutorialLayout::Compact, Guard(Journey->Target(), RenderedStep == ENativeOnboardingStep::Choose), Width());
		return Tutorial.ToSharedRef();
	}
	TSharedRef<SWidget> BuildSelectedStep()
	{
		const auto Target = Journey->Target(); const auto V = Journey->View(); const auto R = DescribeNativeOnboardingRoute(Target.Route); const auto& D = FNativeChatDesign::Get();
		const bool Manual = NativeOnboardingCheckMode(Target.Route) == ENativeOnboardingCheckMode::Manual;
		auto Panel = SNew(SVerticalBox);
		TSharedPtr<SWidget> VerificationDetails;
		const auto ConnectionDetails = SNew(SVerticalBox);
		const FText Title = V.Step == ENativeOnboardingStep::Connect ? LOCTEXT("ConnectYourApp21ba99", "Connect your app") : Manual ? LOCTEXT("CheckInYourApp868664", "Check in your app")
			: V.Step == ENativeOnboardingStep::Verify ? LOCTEXT("ConnectionCheckb3df45", "Connection check") : LOCTEXT("FirstUnrealTask5e237c", "First Unreal task");
		Panel->AddSlot().AutoHeight()[MakeNativeDesignHeading(Text(Title), Text(R.Name), ENativeDesignIcon::Connect, Width())];
		if (V.Step == ENativeOnboardingStep::Connect)
		{
			if (Target.Route == ENativeOnboardingRoute::NativeChat)
			{
				Panel->AddSlot().AutoHeight()[MakeNativeDesignCard(SNew(SVerticalBox)
					+ SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Left).Padding(0, 12)[Action(LOCTEXT("ChooseAnAgentfaaaf2", "Choose an agent"), TEXT("NativeOnboarding.NativeChat"), [this]
					{ const auto Callback = Actions.UseNativeChat; Callback.ExecuteIfBound(); }, ENativeDesignEmphasis::Primary, ENativeDesignIcon::Sparkles)])];
			}
			else
			{
				FNativeClientGuidance Guidance; Guidance.bGuided = true; Guidance.bClaudeCodeDesktop = Target.Route == ENativeOnboardingRoute::ClaudeCodeDesktop; Guidance.IsCurrent = Guard(Target); Guidance.Project.IsCurrent = Guidance.Desktop.IsCurrent = Guidance.IsCurrent;
				Guidance.ReviewSkills = Guidance.Project.ReviewSkills = Actions.ReviewSkills;
				Guidance.OpenUpdates = Guidance.Project.OpenUpdates = Guidance.Desktop.OpenUpdates = Actions.OpenUpdates;
				Guidance.Project.bGuided = Guidance.Desktop.bGuided = true; Guidance.ContentWidth = Width();
				Guidance.AddDetails = [ConnectionDetails](TSharedRef<SWidget> Content)
				{ ConnectionDetails->AddSlot().AutoHeight()[Content]; };
				VerificationDetails = ConnectionDetails;
				const TWeakPtr<SNativeOnboarding> Weak = SharedThis(this);
				Guidance.ReadinessChanged = [Weak, Target](const NeoStackClientReadiness::FSnapshot& S) { if (const auto Self = Weak.Pin(); Self && Self->Admitted(Target)) Self->Journey->ObserveReadiness(Target, S); };
				Guidance.Project.Changed = [Weak, Target](const NeoStackClientConnection::FResult& Result, bool Pending) { if (const auto Self = Weak.Pin(); Self && Self->Admitted(Target)) Self->Journey->ObserveSetup(Target, Result, Pending); };
				Guidance.Desktop.Changed = [Weak, Target](const NeoStackClaudeDesktop::FResult& Result, bool Pending) { if (const auto Self = Weak.Pin(); Self && Self->Admitted(Target)) Self->Journey->ObserveDesktopPackage(Target, Result, Pending); };
#if WITH_DEV_AUTOMATION_TESTS
				bFixtureConnection = !!Actions.ConnectionStepForTest;
				if (bFixtureConnection)
				{
					if (FixtureStop) { const auto Builder = Actions.ConnectionStepForTest; Connection = Builder(Target, MoveTemp(Guidance)); }
					else Connection = SNew(STextBlock).Text(LOCTEXT("TheOwnedSetupFixtureNeedsAShutdownHandler96fb2c", "The owned setup fixture needs a shutdown handler."));
				}
				else
#endif
				Connection = BuildNativeGuidedClientConnection(NativeOnboardingDiscoveryKey(Target), MoveTemp(Guidance));
				Panel->AddSlot().AutoHeight()[Connection.ToSharedRef()];
				Primary = Action(LOCTEXT("Continue2e0262", "Continue"), TEXT("NativeOnboarding.Continue"), [this, Target] { Journey->Continue(Target); }, ENativeDesignEmphasis::Primary, ENativeDesignIcon::ArrowRight);
				Panel->AddSlot().AutoHeight().HAlign(HAlign_Left).Padding(0, 12)[Primary.ToSharedRef()];
			}
		}
		else
		{
			auto Instructions = SNew(SVerticalBox);
			Instructions->AddSlot().AutoHeight()[SAssignNew(PromptInstruction, STextBlock).Font(D.BodyFont).AutoWrapText(AutoWrap()).WrapTextAt(Width(32)).Tag("NativeOnboarding.Prompt")];
			if (Verification && !Verification->HasCopySupport())
			{
				FString ManualPrompt;
				if (BuildNativeOnboardingManualCheck(Target, ManualPrompt))
					Instructions->AddSlot().AutoHeight().Padding(0, 8, 0, 0)[SNew(SBox).HeightOverride(144)
						[SNew(SMultiLineEditableTextBox).Text(Text(ManualPrompt)).Font(D.BodyFont).IsReadOnly(true)
						.AutoWrapText(true).SelectAllTextWhenFocused(true).ClearKeyboardFocusOnCommit(false)
						.Tag("NativeOnboarding.ManualFallback")]];
			}
			VerificationDetails = SNew(SVerticalBox)
				+ SVerticalBox::Slot().AutoHeight()[SAssignNew(StatusReason, STextBlock).Font(D.HelperFont).AutoWrapText(AutoWrap()).WrapTextAt(Width())]
				+ SVerticalBox::Slot().AutoHeight().Padding(0, 6, 0, 0)[SAssignNew(Detail, STextBlock).Font(D.HelperFont).AutoWrapText(AutoWrap()).WrapTextAt(Width())]
				+ SVerticalBox::Slot().AutoHeight()[SAssignNew(HostInstruction, SBox).Padding(0, 8, 0, 0).Tag("NativeOnboarding.HostInstruction")
					[SNew(STextBlock).Font(D.HelperFont).AutoWrapText(AutoWrap()).WrapTextAt(Width()).Text(Text(R.HostStep))]];
			Panel->AddSlot().AutoHeight().Padding(0, 6, 0, 12)[MakeNativeDesignCard(SNew(SVerticalBox)
				+ SVerticalBox::Slot().AutoHeight()[SNew(SHorizontalBox)
					+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0,0,8,0)[SNew(SBox).WidthOverride(16).HeightOverride(16)[SAssignNew(StatusIcon, SImage)]]
					+ SHorizontalBox::Slot().FillWidth(1)[SAssignNew(Status, STextBlock).Font(D.LabelFont).OverflowPolicy(ETextOverflowPolicy::Ellipsis).Tag("NativeOnboarding.Status")]]
				+ SVerticalBox::Slot().AutoHeight()[SAssignNew(PromptSection, SBox).Padding(0, 8, 0, 0)[Instructions]])];

			const bool Verify = V.Step == ENativeOnboardingStep::Verify;
			RequestButton = Action(Manual ? LOCTEXT("CopyManualCheck", "Copy manual check") : Verify ? LOCTEXT("CopyConnectionCheck", "Copy connection check") : LOCTEXT("CopyFirstTask", "Copy first task"),
				Manual ? TEXT("NativeOnboarding.ManualCheck") : Verify ? TEXT("NativeOnboarding.Verify") : TEXT("NativeOnboarding.FirstTask"),
				[this, Target] { if (Verification) Verification->Copy(Target); }, ENativeDesignEmphasis::Primary);
			RequestButton->SetContent(SNew(SBox).MinDesiredHeight(D.PrimaryHeight).VAlign(VAlign_Center)
				[SAssignNew(RequestLabel, STextBlock).Font(D.LabelFont).ColorAndOpacity(FSlateColor::UseForeground())]);
			auto Handoffs = SNew(SVerticalBox);
			Handoffs->AddSlot().AutoHeight().HAlign(HAlign_Left)[RequestButton.ToSharedRef()];
			if (Verify && !Manual)
			{
				OpenButton = Action(LOCTEXT("OpenInClaudeCode09779b", "Open in Claude Code"), TEXT("NativeOnboarding.OpenCheck"),
					[this, Target] { if (Verification) Verification->Open(Target); }, ENativeDesignEmphasis::Quiet, ENativeDesignIcon::External);
				Handoffs->AddSlot().AutoHeight().HAlign(HAlign_Left).Padding(0,8,0,0)[OpenButton.ToSharedRef()];
			}
			else if (!Manual)
			{
				RestartCheck = Action(LOCTEXT("CheckTheConnectionFirst4ef0d5", "Check the connection first"), TEXT("NativeOnboarding.RestartCheck"), [this, Target] { Journey->RestartVerification(Target); }, ENativeDesignEmphasis::Primary);
				Handoffs->AddSlot().AutoHeight().HAlign(HAlign_Left).Padding(0,8,0,0)[RestartCheck.ToSharedRef()];
			}
			Panel->AddSlot().AutoHeight()[SAssignNew(HandoffSection, SBox).Padding(0, 0, 0, 12).Tag("NativeOnboarding.Handoffs").HAlign(HAlign_Left)[Handoffs]];
			Panel->AddSlot().AutoHeight()[SAssignNew(Consent, STextBlock).Tag("NativeOnboarding.Consent").Font(D.BodyFont).ColorAndOpacity(D.Text).AutoWrapText(AutoWrap()).WrapTextAt(Width())
				.Text(LOCTEXT("ApproveNeostackInTheAppIfAsked770288", "Approve NeoStack in the app if asked."))];
			if (Manual)
			{
				Primary = Action(LOCTEXT("ContinueInApp49cea7", "Continue in app"), TEXT("NativeOnboarding.ContinueInApp"), [this, Target]
				{
					const auto Helper = Verification;
					if (Helper && Helper->Continue(Target)) ReturnFromPaused(Target);
				}, ENativeDesignEmphasis::Secondary, ENativeDesignIcon::ArrowRight);
				Panel->AddSlot().AutoHeight().HAlign(HAlign_Left).Padding(0, 8)[Primary.ToSharedRef()];
			}
			else if (Verify)
			{
				Primary = Action(LOCTEXT("Continue2e0262", "Continue"), TEXT("NativeOnboarding.Continue"), [this, Target] { if (Verification) Verification->Continue(Target); }, ENativeDesignEmphasis::Primary, ENativeDesignIcon::ArrowRight);
				Panel->AddSlot().AutoHeight().HAlign(HAlign_Left).Padding(0, 8)[Primary.ToSharedRef()];
			}
			else
			{
				DoneButton = Action(LOCTEXT("Donee9b450", "Done"), TEXT("NativeOnboarding.Done"), [this, Target]
				{ if (TaskComplete() && Journey->Pause(Target)) ReturnFromPaused(Target, true); }, ENativeDesignEmphasis::Primary, ENativeDesignIcon::Check);
				Panel->AddSlot().AutoHeight().HAlign(HAlign_Left).Padding(0, 8)[DoneButton.ToSharedRef()];
			}
		}
		Panel->AddSlot().AutoHeight().Padding(0, 12)[RouteDetails(R, TEXT("NativeOnboarding.ContextDetails"), VerificationDetails, V.Step == ENativeOnboardingStep::Connect)];
		if (V.Step != ENativeOnboardingStep::FirstTask) OptionalContent->SetContent(SNullWidget::NullWidget);
		else if (Target.Route == ENativeOnboardingRoute::ClaudeCodeDesktop || Target.Route == ENativeOnboardingRoute::ClaudeCodeCLI)
			OptionalContent->SetContent(SNew(SBox).Padding(0, 16)[BuildTutorial(ENativeTutorialTopic::ClaudeCode)]);
		else OptionalContent->SetContent(SNew(SBox).Padding(0, 16)[BuildTutorial(ENativeTutorialTopic::Overview)]);
		return Panel;
	}
	void BeginDiscovery()
	{
		StopDiscovery(); DiscoveryIndex = 0; const auto Expected = Rendered;
#if WITH_DEV_AUTOMATION_TESTS
		if (Actions.InstallationsForTest)
		{
			const auto Fixtures = Actions.InstallationsForTest.GetValue();
			for (const auto& S : Fixtures) { if (DiscoveryIndex++ >= 8 || !Admitted(Expected)) break; Journey->ObserveAvailableInstallation(S); }
			DiscoveryStatus = LOCTEXT("AppCheckCompleteSignInIsSeparateca8bde", "App check complete. Sign-in is separate."); return;
		}
#endif
		DiscoveryStatus = LOCTEXT("CheckingInstalledAppsYouCanChooseWhileThisRuns7d5952", "Checking installed apps… You can choose while this runs.");
		DiscoveryTicker = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateSP(this, &SNativeOnboarding::TickDiscovery), 0.05f);
	}
	void StopDiscovery()
	{
		if (DiscoveryTicker.IsValid()) FTSTicker::GetCoreTicker().RemoveTicker(DiscoveryTicker);
		DiscoveryTicker.Reset(); Discovery.Cancel();
	}
	bool TickDiscovery(float)
	{
		const auto KeepAlive = SharedThis(this); const auto Expected = Rendered;
		if (!Admitted(Expected) || Journey->View().Step != ENativeOnboardingStep::Choose) { Discovery.Cancel(); DiscoveryTicker.Reset(); return false; }
		if (Discovery.IsPending())
		{
			if (!Discovery.Poll(FPlatformTime::Seconds())) return true;
			Journey->ObserveAvailableInstallation(Discovery.GetSnapshot()); ++DiscoveryIndex;
			if (!Admitted(Expected) || Journey->View().Step != ENativeOnboardingStep::Choose) return false;
		}
		if (DiscoveryIndex >= 8)
		{ DiscoveryStatus = LOCTEXT("AppCheckCompleteSignInIsSeparateca8bde", "App check complete. Sign-in is separate."); DiscoveryTicker.Reset(); UpdateLabels(); Wake.Request(); return false; }
		FNativeOnboardingTarget Scan = Rendered;
		const ENativeOnboardingRoute Routes[] = {ENativeOnboardingRoute::ClaudeDesktopChat, ENativeOnboardingRoute::CodexDesktop, ENativeOnboardingRoute::CopilotDesktop, ENativeOnboardingRoute::AntigravityDesktop,
			ENativeOnboardingRoute::ClaudeCodeCLI, ENativeOnboardingRoute::CodexCLI, ENativeOnboardingRoute::CopilotCLI, ENativeOnboardingRoute::AntigravityCLI};
		Scan.Route = Routes[DiscoveryIndex];
		Discovery.StartDiscovery(GetClientSetupJobs(), FPlatformTime::Seconds(), NeoStackClientReadiness::CaptureLocalDiscoveryInputs(NativeOnboardingDiscoveryKey(Scan)));
		if (!Discovery.IsPending()) { Journey->ObserveAvailableInstallation(Discovery.GetSnapshot()); ++DiscoveryIndex; if (!Admitted(Expected)) return false; }
		DiscoveryStatus = FText::Format(LOCTEXT("CheckingInstalledApps", "Checking installed apps ({Count} of 8)… Choices stay available."), FFormatNamedArguments{{TEXT("Count"), FText::AsNumber(DiscoveryIndex)}});
		UpdateLabels(); Wake.Request(); return true;
	}
	TSharedPtr<FNativeOnboardingJourney> Journey;
	TSharedPtr<FNativeOnboardingVerification> Verification;
	FNativeOnboardingActions Actions;
	TSharedPtr<SWidget> ChoiceSupportingDetails;
	TAttribute<float> BodyWidth = 0.f;
	FNativeOnboardingTarget Rendered;
	ENativeOnboardingStep RenderedStep = ENativeOnboardingStep::Choose;
	bool bChoosingApp = false, bNativeHandedOff = false;
	FText NativeAccountError;
	ENativeOnboardingRoute RecommendedRoute = ENativeOnboardingRoute::NativeChat;
	TSharedPtr<SWidget> Welcome, Suggestion, Alternatives, AccountChoices;
	TSharedPtr<TArray<FName>> FamilyOptions;
	TSharedPtr<SComboBox<FName>> FamilyPicker;
	TSharedPtr<SBox> FamilyLabel;
	FName SelectedFamily;
	bool bShowingAlternatives = false;
	TSharedPtr<STextBlock> RecommendationHint;
	TSharedPtr<SImage> RecommendationIcon;
	TSharedPtr<STextBlock> WelcomeHeading, ChoiceHeading;
	bool bStopped = false, bHasRendered = false, bRefreshing = false, bRefreshAgain = false, bReviewingChoice = false;
	ENativeOnboardingRoute ReviewedRoute = ENativeOnboardingRoute::NativeChat;
	TSharedPtr<SBox> Body, ChoiceDetail;
	TSharedPtr<SWidget> ChoiceList;
	TMap<ENativeOnboardingRoute, TWeakPtr<SButton>> ChoiceButtons;
	TSharedPtr<STextBlock> ProgressLabels[4];
	TSharedPtr<SImage> ProgressIcons[4];
	uint64 ChoiceRevision = 0;
	TSharedPtr<SBox> Footer, OptionalContent;
	TSharedPtr<SImage> StatusIcon;
	TSharedPtr<STextBlock> StatusReason;
	TSharedPtr<STextBlock> Status, Detail, DiscoveryLabel, DiscoveryActionLabel, Recommendation;
	TSharedPtr<SButton> Primary, ChoiceNext;
	TSharedPtr<SButton> RequestButton, OpenButton, RestartCheck, DoneButton, SkipButton, LaterButton;
	TSharedPtr<SBox> HostInstruction, PromptSection, HandoffSection;
	TSharedPtr<STextBlock> Consent;
	TSharedPtr<STextBlock> RequestLabel, PromptInstruction;
	TSharedPtr<SWidget> Connection;
	TSharedPtr<SNativeTutorialCard> Tutorial;
	TMap<ENativeOnboardingRoute, TSharedPtr<STextBlock>> ChoiceBadges;
	NeoStackClientReadiness::FOperation Discovery;
	FTSTicker::FDelegateHandle DiscoveryTicker;
	int32 DiscoveryIndex = 0;
	FText DiscoveryStatus;
	FNativeSettingsWake Wake{*this};
#if WITH_DEV_AUTOMATION_TESTS
	bool bFixtureConnection = false;
	TFunction<void(const TSharedRef<SWidget>&)> FixtureStop;
#endif
};
}
TSharedRef<SWidget> BuildNativeOnboarding(const TSharedRef<FNativeOnboardingJourney>& Journey, FNativeOnboardingActions Actions)
{ return SNew(OnboardingPrivate::SNativeOnboarding, Journey, MoveTemp(Actions)); }
void ShutdownNativeOnboarding(const TSharedRef<SWidget>& Widget)
{ StaticCastSharedRef<OnboardingPrivate::SNativeOnboarding>(Widget)->Shutdown(); }
}

#undef LOCTEXT_NAMESPACE
