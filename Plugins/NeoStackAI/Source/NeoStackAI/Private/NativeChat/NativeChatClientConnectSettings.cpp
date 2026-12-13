// Copyright 2026 Betide Studio. All Rights Reserved.
#include "NativeChat/NativeChatClientConnectSettings.h"
#include "NativeChat/NativeChatStyle.h"
#include "NativeChat/NativeChatDesign.h"
#include "Styling/AppStyle.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/SNullWidget.h"
#include "NativeChat/NativeSettingsWake.h"
#include "Containers/Ticker.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "NeoStack.NativeChatClientConnectSettings"

namespace NeoStackNativeChat
{
namespace ConnectionInstall = NeoStackClientConnectionInstall;
namespace
{
// The two project actions share the primary action's height and leading inset.
// Keep their dynamic labels and ordinary native button behavior intact.
TSharedRef<SWidget> ProjectActionContent(TSharedRef<STextBlock> Label, ENativeDesignIcon Icon, FName IconTag)
{
	const auto& Design = FNativeChatDesign::Get();
	return SNew(SBox).MinDesiredHeight(Design.PrimaryHeight).VAlign(VAlign_Center)
		[SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0, 0, 7, 0)
				[SNew(SBox).WidthOverride(Design.IconSize).HeightOverride(Design.IconSize)
					[SNew(SImage).Tag(IconTag).Image(NativeDesignIconBrush(Icon)).ColorAndOpacity(FSlateColor::UseForeground())]]
			+ SHorizontalBox::Slot().FillWidth(1).VAlign(VAlign_Center)[Label]];
}
}
class SNativeClientConnectSettings final : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SNativeClientConnectSettings) : _Jobs(nullptr) {}
		SLATE_ARGUMENT(NeoStackClientConnection::FContext, Context)
		SLATE_ARGUMENT(FNativeChatBackgroundJobs*, Jobs)
		SLATE_ARGUMENT(NeoStackClientConnection::FWorker, Worker)
		SLATE_ARGUMENT(FNativeProjectSetupGuidance, Guidance)
	SLATE_END_ARGS()
	void Construct(const FArguments& Args)
	{
		SetTag(TEXT("NativeConnect.Panel"));
		Guidance = Args._Guidance;
		Context = Args._Context; Jobs = Args._Jobs ? Args._Jobs : &GetClientSetupJobs(); Worker = Args._Worker;
		const bool Codex = Context.Route == ConnectionInstall::ERoute::CodexProject;
		const bool AntigravityApp = Context.Route == ConnectionInstall::ERoute::AntigravityPlugin;
		const bool Antigravity = Context.Route == ConnectionInstall::ERoute::AntigravityProject || AntigravityApp;
		const bool SharedSkills = Codex || Antigravity;
		const auto& Design = FNativeChatDesign::Get();
		const auto TextWidth = NativeGuidanceWidth(Guidance.ContentWidth);
		const auto AutoWrap = NativeGuidanceAutoWrap(TextWidth);
		auto Action = [this](FText Label, const TCHAR* ActionTag, ConnectionInstall::EAction Kind,
			ENativeDesignEmphasis Emphasis = ENativeDesignEmphasis::Quiet, ENativeDesignIcon Icon = ENativeDesignIcon::None)
		{
			FNativeDesignAction Args;
			Args.Label = Label; Args.Tag = FName(ActionTag); Args.Emphasis = Emphasis; Args.Icon = Icon;
			Args.OnClicked = FOnClicked::CreateSPLambda(this, [this, Kind] { Start(Kind); return FReply::Handled(); });
			return MakeNativeDesignAction(MoveTemp(Args));
		};
		FNativeDesignAction ConnectArgs;
		ConnectArgs.Label = LOCTEXT("PrepareProjectSetup018a0a", "Prepare project setup"); ConnectArgs.Tag = TEXT("NativeConnect.Connect");
		ConnectArgs.Emphasis = ENativeDesignEmphasis::Primary;
		ConnectArgs.OnClicked = FOnClicked::CreateSPLambda(this, [this] { Start(ConnectionInstall::EAction::Connect); return FReply::Handled(); });
		SAssignNew(ConnectLabel, STextBlock).Font(Design.LabelFont).ColorAndOpacity(FSlateColor::UseForeground())
			.OverflowPolicy(ETextOverflowPolicy::Ellipsis).Tag("NativeConnect.ConnectLabel");
		Connect = MakeNativeDesignAction(MoveTemp(ConnectArgs), ProjectActionContent(ConnectLabel.ToSharedRef(), ENativeDesignIcon::Connect, "NativeConnect.ConnectIcon"));
		FNativeDesignAction CheckArgs;
		CheckArgs.Label = LOCTEXT("CheckSetupfade13", "Check setup"); CheckArgs.Tag = TEXT("NativeConnect.Check");
		CheckArgs.Emphasis = ENativeDesignEmphasis::Secondary;
		CheckArgs.OnClicked = FOnClicked::CreateSPLambda(this, [this] { Start(ConnectionInstall::EAction::Inspect); return FReply::Handled(); });
		const auto CheckLabel = SNew(STextBlock).Text(CheckArgs.Label).Font(Design.LabelFont).ColorAndOpacity(FSlateColor::UseForeground())
			.OverflowPolicy(ETextOverflowPolicy::Ellipsis).Tag("NativeConnect.CheckLabel");
		Check = MakeNativeDesignAction(MoveTemp(CheckArgs), ProjectActionContent(CheckLabel, ENativeDesignIcon::Search, "NativeConnect.CheckIcon"));
		Repair = Action(LOCTEXT("RecoverSetup4615b4", "Recover setup"), TEXT("NativeConnect.Repair"), ConnectionInstall::EAction::Reconcile, ENativeDesignEmphasis::Secondary);
		auto NavigationAction = [this](FText Label, const TCHAR* ActionTag, FSimpleDelegate Callback)
		{
			FNativeDesignAction Args; Args.Label = Label; Args.Tag = ActionTag; Args.Emphasis = ENativeDesignEmphasis::Primary;
			Args.OnClicked = FOnClicked::CreateSPLambda(this, [this, Callback]
			{ const auto KeepAlive = SharedThis(this); if (!bStopped && Admitted()) Callback.ExecuteIfBound(); return FReply::Handled(); });
			return MakeNativeDesignAction(MoveTemp(Args));
		};
		ReviewSkills = NavigationAction(LOCTEXT("ReviewSkillChangesad1bf7", "Review skill changes"), TEXT("NativeConnect.ReviewSkills"), Guidance.ReviewSkills);
		OpenUpdates = NavigationAction(LOCTEXT("OpenUpdates2c80d6", "Open updates"), TEXT("NativeConnect.OpenUpdates"), Guidance.OpenUpdates);
		Remove = Action(SharedSkills ? LOCTEXT("RemoveConnection", "Remove connection") : LOCTEXT("RemoveSharedSetup", "Remove shared setup"), TEXT("NativeConnect.Remove"), ConnectionInstall::EAction::Remove);
		Remove->SetVisibility(Guidance.bGuided ? EVisibility::Collapsed : EVisibility::Visible);
		Remove->SetToolTipText((SharedSkills ? LOCTEXT("RemoveThisOwnedConnectionSharedSkillsAreKeptForOtherApps62a544", "Remove this owned connection. Shared skills are kept for other apps.") : LOCTEXT("RemovesTheSharedProjectConnectionAndOwnedSkillUsedByClauf30449", "Removes the shared project connection and owned skill used by Claude Code and GitHub Copilot.")));
		FNativeDesignAction CancelArgs;
		CancelArgs.Label = LOCTEXT("CancelSetup6ab6ae", "Cancel setup"); CancelArgs.Tag = TEXT("NativeConnect.Cancel");
		CancelArgs.Emphasis = ENativeDesignEmphasis::Quiet;
		CancelArgs.OnClicked = FOnClicked::CreateSPLambda(this, [this] { Cancel(); return FReply::Handled(); });
		CancelButton = MakeNativeDesignAction(MoveTemp(CancelArgs));
		// Guided setup owns its surrounding card. Every standalone client shares
		// the same hierarchy and progressively disclosed connection details.
		if (Guidance.bGuided)
		{
		ChildSlot[SNew(SVerticalBox)
			+ SVerticalBox::Slot().AutoHeight()[SAssignNew(Status, STextBlock).Font(Design.BodyFont).ColorAndOpacity(Design.Text).AutoWrapText(AutoWrap).WrapTextAt(TextWidth).Tag("NativeConnect.Status").Visibility(TAttribute<EVisibility>::CreateLambda([Visible = Guidance.ShowStatus]
				{ return Visible.Get(true) ? EVisibility::Visible : EVisibility::Collapsed; }))]
			// Stable action groups avoid a guessed wrap width on the first frame.
			+ SVerticalBox::Slot().AutoHeight().Padding(0, 10, 0, 4).HAlign(HAlign_Left)[Connect.ToSharedRef()]
			+ SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Left)[Repair.ToSharedRef()]
			+ SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Left)[ReviewSkills.ToSharedRef()]
			+ SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Left)[OpenUpdates.ToSharedRef()]
			+ SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Left)[SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().AutoWidth()[Check.ToSharedRef()]
				+ SHorizontalBox::Slot().AutoWidth().Padding(6, 0)[CancelButton.ToSharedRef()]]];
		const auto SupportingDetails = SNew(SVerticalBox)
			+ SVerticalBox::Slot().AutoHeight().Padding(0, 6)[SAssignNew(NextStep, STextBlock).Font(Design.HelperFont).ColorAndOpacity(Design.MutedText).AutoWrapText(AutoWrap).WrapTextAt(TextWidth).Tag("NativeConnect.NextStep")]
			+ SVerticalBox::Slot().AutoHeight().Padding(0, 8)[SNew(STextBlock).Font(Design.HelperFont).ColorAndOpacity(Design.MutedText).AutoWrapText(AutoWrap).WrapTextAt(TextWidth)
				.Text((SharedSkills ? LOCTEXT("RemovingThisOwnedConnectionKeepsSharedSkillsForOtherApps14bdef", "Removing this owned connection keeps shared skills for other apps.") : LOCTEXT("ClaudeCodeAndCopilotShareThisProjectSetupRemovingItDisco555ba1", "Claude Code and Copilot share this project setup. Removing it disconnects both.")))]
			+ SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Left)[(GuidedRemove = Action(LOCTEXT("RemoveConnection7312a3", "Remove connection"), TEXT("NativeConnect.Advanced.Remove"), ConnectionInstall::EAction::Remove)).ToSharedRef()];
		if (Guidance.AddDetails) Guidance.AddDetails(SupportingDetails);
		else
		{
			const auto Main = ChildSlot.GetWidget(); ChildSlot[SNullWidget::NullWidget];
			ChildSlot[SNew(SVerticalBox)
				+ SVerticalBox::Slot().AutoHeight()[Main]
				+ SVerticalBox::Slot().AutoHeight().Padding(0, 8)[MakeNativeDesignDetails(SupportingDetails, "NativeConnect.Details")]];
		}
		}
		else BuildStandalone();
		Start(ConnectionInstall::EAction::Inspect);
	}
	~SNativeClientConnectSettings() { Shutdown(); }
	void Shutdown()
	{
		if (bStopped) return;
		bStopped = true; Operation.Shutdown();
		if (Ticker.IsValid()) FTSTicker::GetCoreTicker().RemoveTicker(Ticker);
		Ticker.Reset(); Wake.Stop(); Guidance.Changed = {};
	}
	void Start(ConnectionInstall::EAction Action)
	{
		if (!Admitted() || Operation.IsPending()) return;
		const auto& Prior = Operation.GetResult();
		if (Action == ConnectionInstall::EAction::Connect && (!Prior.bCatalogAvailable || !Prior.bBundledArtifactAvailable)) return;
		if (Action == ConnectionInstall::EAction::Remove && !Prior.Installation.bOwnedEntryUnchanged && !(Context.Route == ConnectionInstall::ERoute::ClaudeCodeProject && Prior.bSkillsOwned)) return;
		CurrentAction = Action;
		if (Operation.Start(*Jobs, Context, Action, Worker))
			Ticker = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateSP(this, &SNativeClientConnectSettings::TickWork), 0.05f);
		UpdateView();
	}
	void Cancel() { if (!bStopped) { Operation.Cancel(); UpdateView(); } }
	void SetAppLocated(bool Located) { if (!Admitted()) return; bAppLocated = Located; UpdateView(); }
	bool Poll() { if (bStopped) return false; const bool Changed = Operation.Poll(); if (Changed) UpdateView(); return Changed; }
private:
	void BuildStandalone()
	{
		const auto& D = FNativeChatDesign::Get();
		const auto Inner = NativeGuidanceWidth(Guidance.ContentWidth, 2.f * D.CardPadding);
		const auto Auto = NativeGuidanceAutoWrap(Guidance.ContentWidth);
		const bool SharedProject = Context.Route == ConnectionInstall::ERoute::ClaudeCodeProject;
		FText Scope = SharedProject
			? LOCTEXT("Connect1b23b673b4", "Claude Code and GitHub Copilot share this project connection. Removing it disconnects both.")
			: LOCTEXT("Connectcf2fb91b7a", "Includes the Unreal connection skill. Removing this connection keeps shared skills for other apps.");
		if (Context.Route == ConnectionInstall::ERoute::AntigravityPlugin) Scope = FText::Format(LOCTEXT("NoSeparateCli", "No separate CLI is required. {Scope}"), FFormatNamedArguments{{TEXT("Scope"), Scope}});
		TArray<TSharedRef<SWidget>> Details;
		Details.Add(MakeNativeDesignSettingRow(LOCTEXT("UnrealProjectd616bc", "Unreal project"), FText::FromString(Context.ProjectDirectory),
			SNullWidget::NullWidget, ENativeDesignIcon::None, ENativeDesignSettingLayout::Responsive, Guidance.ContentWidth));
		Details.Add(SNew(SBorder).BorderImage(FAppStyle::GetBrush("NoBrush")).Padding(D.CardPadding)
			[SNew(STextBlock).Font(D.HelperFont).ColorAndOpacity(D.MutedText).AutoWrapText(Auto).WrapTextAt(Inner).Tag("NativeConnect.Scope").Text(Scope)]);
		Details.Add(MakeNativeDesignSettingRow(LOCTEXT("ProjectAccess5cfa55", "Project access"), (SharedProject ? LOCTEXT("SharedByClaudeCodeAndCopilotb604f5", "Shared by Claude Code and Copilot.") : LOCTEXT("ManageThisConnectionToTheProject9a3de4", "Manage this connection to the project.")),
			Remove.ToSharedRef(), ENativeDesignIcon::None, ENativeDesignSettingLayout::Responsive, Guidance.ContentWidth));
		const auto SupportingDetails = MakeNativeDesignGroup(MoveTemp(Details));
		TSharedRef<SWidget> Disclosure = SNullWidget::NullWidget;
		if (Guidance.AddDetails) Guidance.AddDetails(SupportingDetails);
		else Disclosure = MakeNativeDesignDetails(SupportingDetails, "NativeConnect.Details");
		ChildSlot[SNew(SVerticalBox)
			+ SVerticalBox::Slot().AutoHeight().Padding(0, 12, 0, 12)
				[SNew(SHorizontalBox)
					+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0, 0, 8, 0)[SNew(SImage).Image(NativeDesignIconBrush(ENativeDesignIcon::Connect)).ColorAndOpacity(D.MutedText)]
					+ SHorizontalBox::Slot().FillWidth(1)[SNew(STextBlock).Tag("NativeConnect.Title").Font(D.SectionFont).ColorAndOpacity(D.Text).AutoWrapText(Auto).WrapTextAt(NativeGuidanceWidth(Guidance.ContentWidth, 24.f))
						.Text(FText::Format(LOCTEXT("ConsumerProjectConnection", "{App} project connection"), FFormatNamedArguments{{TEXT("App"), ConsumerName()}}))]]
			+ SVerticalBox::Slot().AutoHeight()[MakeNativeDesignCard(SNew(SVerticalBox)
				+ SVerticalBox::Slot().AutoHeight()[SAssignNew(Status, STextBlock).Font(D.LabelFont).ColorAndOpacity(D.Text)
					.AutoWrapText(Auto).WrapTextAt(Inner).Tag("NativeConnect.Status").Visibility(TAttribute<EVisibility>::CreateLambda([Visible = Guidance.ShowStatus]
					{ return Visible.Get(true) ? EVisibility::Visible : EVisibility::Collapsed; }))]
				+ SVerticalBox::Slot().AutoHeight().Padding(0, 6, 0, 12)[SAssignNew(NextStep, STextBlock).Font(D.BodyFont).ColorAndOpacity(D.Text)
					.AutoWrapText(Auto).WrapTextAt(Inner).Tag("NativeConnect.NextStep").Visibility(TAttribute<EVisibility>::CreateLambda([Visible = Guidance.ShowStatus]
					{ return Visible.Get(true) ? EVisibility::Visible : EVisibility::Collapsed; }))]
				+ SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Left)[Connect.ToSharedRef()]
				+ SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Left)[Repair.ToSharedRef()]
				+ SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Left)[ReviewSkills.ToSharedRef()]
				+ SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Left)[OpenUpdates.ToSharedRef()]
				+ SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Left).Padding(0, 4, 0, 0)[SNew(SHorizontalBox)
					+ SHorizontalBox::Slot().AutoWidth()[Check.ToSharedRef()]
					+ SHorizontalBox::Slot().AutoWidth().Padding(6, 0)[CancelButton.ToSharedRef()]]
				)]
			+ SVerticalBox::Slot().AutoHeight().Padding(0, 12, 0, 0)[Disclosure]];
	}
	bool Admitted() const
	{
		if (bStopped) return false;
		const auto IsCurrent = Guidance.IsCurrent;
		return IsCurrent.Get() && !bStopped; // The caller's predicate may close this panel.
	}
	bool IsCopilot() const
	{ return Context.Route == ConnectionInstall::ERoute::ClaudeCodeProject && Context.SharedConsumer != NeoStackClientConnection::ESharedProjectConsumer::ClaudeCode; }
	FText ConsumerName() const
	{
		if (Context.Route == ConnectionInstall::ERoute::CodexProject) return LOCTEXT("Connect2c5d5b8867", "Codex");
		if (Context.Route == ConnectionInstall::ERoute::AntigravityProject) return LOCTEXT("Connect156ea3c7f5", "Antigravity CLI");
		if (Context.Route == ConnectionInstall::ERoute::AntigravityPlugin) return LOCTEXT("Connect533a045bdc", "Antigravity app");
		if (Context.SharedConsumer == NeoStackClientConnection::ESharedProjectConsumer::CopilotApp) return LOCTEXT("Connectdabc7e285c", "GitHub Copilot app");
		if (Context.SharedConsumer == NeoStackClientConnection::ESharedProjectConsumer::CopilotCLI) return LOCTEXT("Connect58672473ee", "GitHub Copilot CLI");
		return LOCTEXT("Connect61f2de21bc", "Claude Code");
	}
	bool TickWork(float)
	{
		Poll(); if (bStopped || !Operation.IsPending()) { Ticker.Reset(); return false; } return true;
	}
	void UpdateView()
	{
		if (bStopped) return;
		const auto KeepAlive = SharedThis(this);
		const auto& Result = Operation.GetResult(); const auto& Installed = Result.Installation;
		const bool Busy = Operation.IsPending();
		const bool Intact = Installed.bOwnedEntryUnchanged && Installed.bArtifactVerified;
		const bool BridgeNeedsUpdate = Intact && Result.bBundledArtifactAvailable && !Result.bDesiredArtifactCurrent;
		const bool NeedsUpdate = BridgeNeedsUpdate || (Intact && Result.bSkillsUpdateAvailable);
		const bool BundleBlocked = !Result.bCatalogAvailable || !Result.bBundledArtifactAvailable;
		const bool SkillsNeedReview = Intact && Result.bSkillsRequired && !Result.bSkillsReady
			&& (Result.Skills.Conflicts > 0 || Result.Skills.UserEditsKept > 0 || Result.bSkillsNeedReview);
		// Same setup-only predicate as the guided Continue gate; this is not client-use proof.
		const bool Ready = Result.bBundledArtifactAvailable && Result.bDesiredArtifactCurrent && Installed.bEntryPresent && Installed.bOwnedEntryUnchanged && Installed.bArtifactVerified && Installed.bOwnershipRecorded
			&& (Installed.State == ConnectionInstall::EState::Unchanged || Installed.State == ConnectionInstall::EState::Committed) && (!Result.bSkillsRequired || Result.bSkillsReady);
		FText Message = Installed.Message;
		if (!Busy && (Installed.State == ConnectionInstall::EState::Unchanged || Installed.State == ConnectionInstall::EState::Committed))
		{
			if (Intact && (!Result.bBundledArtifactAvailable || BridgeNeedsUpdate)) Message = Result.BundleMessage;
			else if (Intact && Result.bSkillsRequired && !Result.bSkillsReady) Message = Result.SkillsMessage;
		}
		if (!Busy && CurrentAction == ConnectionInstall::EAction::Inspect && Installed.State == ConnectionInstall::EState::Unchanged && !Installed.bEntryPresent)
			Message = Result.bBundledArtifactAvailable ? LOCTEXT("Connect503f1179a0", "This project isn't connected yet.") : Result.BundleMessage;
		if (Busy) Message = Operation.IsCancelRequested() ? LOCTEXT("Connecteac2772d51", "Stopping setup after the current file operation…")
			: CurrentAction == ConnectionInstall::EAction::Inspect ? LOCTEXT("Connectd83e0f5b87", "Checking this project's setup…")
			: CurrentAction == ConnectionInstall::EAction::Remove ? LOCTEXT("Connectc836a44e71", "Removing the owned connection…")
			: CurrentAction == ConnectionInstall::EAction::Reconcile ? LOCTEXT("Connect2268798c7a", "Recovering the previous setup…") : LOCTEXT("Connectf29c99ba8e", "Preparing the connector and project settings…");
		// Keep detailed worker reasons for failures; a prepared guided step needs one
		// short current result. The next step performs the actual connection check.
		if (Guidance.bGuided && !Busy && Ready) Message = LOCTEXT("Connect46d8ba7273", "Project setup ready");
		else if (!Busy && BundleBlocked) Message = LOCTEXT("Connectde5a1740a9", "NeoStack's connector couldn't be prepared.");
		else if (!Busy && SkillsNeedReview) Message = LOCTEXT("Connect9196738fb8", "Your skill changes need review.");
		Status->SetText(Message);
		FText Next;
		if (Busy) Next = LOCTEXT("Connectfe67a0f407", "You can continue chatting or close settings. Completed changes will be kept.");
		else if (Intact && BridgeNeedsUpdate) Next = LOCTEXT("Connect450ba301e4", "Choose Update connection, then reload NeoStack in your app.");
		else if (BundleBlocked) Next = LOCTEXT("Connectd426e810d1", "The bundled connector is missing or invalid. Open updates to repair or reinstall NeoStack, then check setup again.");
		else if (SkillsNeedReview) Next = LOCTEXT("Connect21cac947b8", "NeoStack preserved your edited skill files. Review the upstream changes in Skills; setup will not overwrite your work.");
		else if (Installed.bOwnedEntryUnchanged && Installed.bArtifactVerified)
		{
			Next = (Context.Route == ConnectionInstall::ERoute::CodexProject
					? LOCTEXT("Connectd01a339efe", "Open this project in Codex and trust it if prompted, then restart or reload Codex and start a new chat. Project trust, sign-in and actual tool loading have not been verified. Other Codex settings may affect which server loads.")
					: Context.Route == ConnectionInstall::ERoute::AntigravityPlugin
						? LOCTEXT("Connect59a26a0b65", "Open this project folder as the Antigravity app workspace. Reload or reopen it, then check Settings > Customizations for NeoStack. Start a new chat and select neostack-hello; approve tools when prompted. Sign-in and tool loading have not been verified.")
					: Context.Route == ConnectionInstall::ERoute::AntigravityProject
						? LOCTEXT("Connect90192b0f32", "Open this project folder in Antigravity CLI. Use /mcp to reload servers, then start a new chat and select neostack-hello. Approve tools when prompted. Sign-in, tool loading and other settings have not been verified.")
					: IsCopilot()
						? FText::Format(LOCTEXT("OpenTrustedProject", "Open this Git repository in {App}. Trust it if prompted, then reload and start a new session. Sign-in and tool loading are unverified."), FFormatNamedArguments{{TEXT("App"), ConsumerName()}})
						: LOCTEXT("Connect90872823ac", "Open Claude Code in this project and approve NeoStack when prompted. Claude's approval, sign-in and tool connection have not been verified."));
			if (Result.bSkillsRequired && !Result.bSkillsReady) Next = FText::Format(LOCTEXT("SetupWithSkillDetails", "{Details} {Next}"), FFormatNamedArguments{{TEXT("Details"), Result.SkillsMessage}, {TEXT("Next"), Next}});
		}
		else if (Installed.State == ConnectionInstall::EState::Removed || (Result.bSkillsOwned && !Installed.bEntryPresent)) Next = Result.SkillsMessage;
		else if (Installed.State == ConnectionInstall::EState::RecoveryRequired) Next = LOCTEXT("Connect2a28e991d1", "A previous setup stopped partway through. Recover setup to check and finish its saved changes.");
		else if (!Result.bBundledArtifactAvailable) Next = LOCTEXT("Connect6271fd1984", "Update or reinstall the NeoStack plugin, then check setup again.");
		else if (Installed.State == ConnectionInstall::EState::Conflict) Next = LOCTEXT("Connect8f4d689910", "Existing settings were preserved. Resolve the reported conflict, then check setup again.");
		else Next = Context.Route == ConnectionInstall::ERoute::CodexProject
			? LOCTEXT("Connect6c64b4a262", "Prepare NeoStack's tools for this project. Codex keeps control of project trust and sign-in prompts.")
			: Context.Route == ConnectionInstall::ERoute::AntigravityPlugin
				? LOCTEXT("Connectb955839ceb", "Prepare a local NeoStack plugin for this Antigravity app workspace. The app keeps control of sign-in and tool permissions.")
			: Context.Route == ConnectionInstall::ERoute::AntigravityProject
				? LOCTEXT("Connect717924dd03", "Prepare NeoStack's tools for this Antigravity CLI workspace. Antigravity keeps control of sign-in and tool permissions.")
			: IsCopilot()
				? LOCTEXT("Connecta50fc3caa9", "Prepare tools for this Git repository, then open it in Copilot and trust it if prompted.")
				: LOCTEXT("Connectee12a878be", "Connect prepares NeoStack's tools. Claude keeps control of its trust and sign-in prompts.");
		if (!Busy && !bAppLocated) Next = FText::Format(IsCopilot() ? LOCTEXT("LocateCopilotNext", "{Next} You can locate Copilot after preparing the project.") : LOCTEXT("LocateAppNext", "{Next} Locate or install the selected app, then open this project there. You can prepare the project files first."), FFormatNamedArguments{{TEXT("Next"), Next}});
		NextStep->SetText(Next);
		const FText ConnectText = (NeedsUpdate ? LOCTEXT("UpdateConnection5e6a7f", "Update connection") : (bAppLocated ? LOCTEXT("Connectb65463", "Connect") : LOCTEXT("PrepareProjectSetup018a0a", "Prepare project setup")));
		ConnectLabel->SetText(ConnectText);
		Connect->SetToolTipText(ConnectText);
#if WITH_ACCESSIBILITY
		Connect->SetAccessibleBehavior(EAccessibleBehavior::Custom, ConnectText);
#endif
		Connect->SetEnabled(!Busy && Result.bCatalogAvailable && Result.bBundledArtifactAvailable && (!Installed.bEntryPresent || Installed.bOwnedEntryUnchanged)
			&& Installed.State != ConnectionInstall::EState::RecoveryRequired && Installed.State != ConnectionInstall::EState::Conflict);
		Check->SetEnabled(!Busy);
		Remove->SetEnabled(!Busy && (Installed.bOwnedEntryUnchanged || (Context.Route == ConnectionInstall::ERoute::ClaudeCodeProject && Result.bSkillsOwned)));
		Repair->SetVisibility(Installed.State == ConnectionInstall::EState::RecoveryRequired ? EVisibility::Visible : EVisibility::Collapsed);
		Repair->SetEnabled(!Busy);
		ReviewSkills->SetVisibility(!Busy && SkillsNeedReview ? EVisibility::Visible : EVisibility::Collapsed);
		ReviewSkills->SetEnabled(!Busy && Guidance.ReviewSkills.IsBound());
		OpenUpdates->SetVisibility(!Busy && BundleBlocked ? EVisibility::Visible : EVisibility::Collapsed);
		OpenUpdates->SetEnabled(!Busy && Guidance.OpenUpdates.IsBound());
		CancelButton->SetVisibility(Busy ? EVisibility::Visible : EVisibility::Hidden);
		CancelButton->SetEnabled(Busy && !Operation.IsCancelRequested());
		// A ready project has not verified client use. Its explicit Connect action
		// stays primary; the guided view instead hides it when setup is ready.
		Connect->SetButtonStyle(Installed.State == ConnectionInstall::EState::RecoveryRequired ? &FNativeChatDesign::Get().QuietButton
			: Guidance.bGuided && !bAppLocated ? &FNativeChatDesign::Get().SecondaryButton : &FNativeChatDesign::Get().PrimaryButton);
		Repair->SetButtonStyle(&FNativeChatDesign::Get().PrimaryButton);
		Connect->SetVisibility(!Busy && (Ready && Guidance.bGuided || BundleBlocked || SkillsNeedReview || Installed.State == ConnectionInstall::EState::RecoveryRequired) ? EVisibility::Collapsed : EVisibility::Visible);
		if (Guidance.bGuided)
		{
			if (GuidedRemove) GuidedRemove->SetEnabled(Remove->IsEnabled());
		}
		Wake.Request();
		const auto Callback = Guidance.Changed; if (Callback && Admitted()) Callback(Result, Busy);
	}
	FNativeProjectSetupGuidance Guidance;
	TSharedPtr<SButton> GuidedRemove;
	NeoStackClientConnection::FContext Context;
	NeoStackClientConnection::FOperation Operation;
	NeoStackClientConnection::FWorker Worker;
	FNativeChatBackgroundJobs* Jobs = nullptr;
	ConnectionInstall::EAction CurrentAction = ConnectionInstall::EAction::Inspect;
	bool bStopped = false, bAppLocated = false;
	FTSTicker::FDelegateHandle Ticker;
	FNativeSettingsWake Wake{*this};
	TSharedPtr<STextBlock> Status, NextStep, ConnectLabel;
	TSharedPtr<SButton> Connect, Check, Repair, ReviewSkills, OpenUpdates, Remove, CancelButton;
};

TSharedRef<SWidget> BuildNativeClientConnectSettings(const NeoStackClientConnection::FContext& Context, FNativeProjectSetupGuidance Guidance)
{ return SNew(SNativeClientConnectSettings).Context(Context).Guidance(MoveTemp(Guidance)); }
void ShutdownNativeClientConnectSettings(const TSharedRef<SWidget>& Panel)
{ StaticCastSharedRef<SNativeClientConnectSettings>(Panel)->Shutdown(); }
void SetNativeClientConnectAppLocated(const TSharedRef<SWidget>& Panel, bool Located)
{ StaticCastSharedRef<SNativeClientConnectSettings>(Panel)->SetAppLocated(Located); }
#if WITH_DEV_AUTOMATION_TESTS
TSharedRef<SWidget> BuildNativeClientConnectSettingsForTest(const NeoStackClientConnection::FContext& Context,
	FNativeChatBackgroundJobs& Jobs, NeoStackClientConnection::FWorker Worker, FNativeProjectSetupGuidance Guidance)
{ return SNew(SNativeClientConnectSettings).Context(Context).Jobs(&Jobs).Worker(MoveTemp(Worker)).Guidance(MoveTemp(Guidance)); }
void StartNativeClientConnectForTest(const TSharedRef<SWidget>& Panel, ConnectionInstall::EAction Action)
{ StaticCastSharedRef<SNativeClientConnectSettings>(Panel)->Start(Action); }
bool PollNativeClientConnectForTest(const TSharedRef<SWidget>& Panel)
{ return StaticCastSharedRef<SNativeClientConnectSettings>(Panel)->Poll(); }
void CancelNativeClientConnectForTest(const TSharedRef<SWidget>& Panel)
{ StaticCastSharedRef<SNativeClientConnectSettings>(Panel)->Cancel(); }
#endif
}

#undef LOCTEXT_NAMESPACE
