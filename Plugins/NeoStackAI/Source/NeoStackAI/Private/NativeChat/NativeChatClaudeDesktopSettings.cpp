// Copyright 2026 Betide Studio. All Rights Reserved.
#include "NativeChat/NativeChatClaudeDesktopSettings.h"
#include "NativeChat/NativeChatStyle.h"
#include "NativeChat/NativeChatDesign.h"
#include "NativeChat/NativeSettingsWake.h"
#include "Containers/Ticker.h"
#include "HAL/PlatformApplicationMisc.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Text/STextBlock.h"
#include "Styling/AppStyle.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/SNullWidget.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Images/SImage.h"

#define LOCTEXT_NAMESPACE "NeoStack.NativeChatClaudeDesktopSettings"

namespace NeoStackNativeChat
{
namespace ClaudeDesktop = NeoStackClaudeDesktop;
class SNativeClaudeDesktopSettings final : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SNativeClaudeDesktopSettings) : _Jobs(nullptr) {}
		SLATE_ARGUMENT(ClaudeDesktop::FContext, Context)
		SLATE_ARGUMENT(FString, ProjectDirectory)
		SLATE_ARGUMENT(FNativeChatBackgroundJobs*, Jobs)
		SLATE_ARGUMENT(ClaudeDesktop::FWorker, Worker)
		SLATE_ARGUMENT(FNativeDesktopSetupGuidance, Guidance)
	SLATE_END_ARGS()
	void Construct(const FArguments& Args)
	{
		Context = Args._Context; Project = Args._ProjectDirectory; Guidance = Args._Guidance;
		Jobs = Args._Jobs ? Args._Jobs : &GetClientSetupJobs(); Worker = Args._Worker;
		SetTag(TEXT("NativeConnect.DesktopChat.Panel"));
		const auto& D = FNativeChatDesign::Get();
		const auto TextWidth = NativeGuidanceWidth(Guidance.ContentWidth);
		const auto AutoWrap = NativeGuidanceAutoWrap(TextWidth);
		auto Action = [this](FText Label, const TCHAR* ActionTag, FReply (SNativeClaudeDesktopSettings::*Clicked)(), ENativeDesignEmphasis Emphasis = ENativeDesignEmphasis::Secondary, ENativeDesignIcon Icon = ENativeDesignIcon::None)
		{
			FNativeDesignAction A; A.Label = Label; A.Tag = ActionTag; A.Emphasis = Emphasis; A.Icon = Icon;
			A.OnClicked = FOnClicked::CreateSP(this, Clicked); return MakeNativeDesignAction(MoveTemp(A));
		};
		Connect = Action(LOCTEXT("Connectb65463", "Connect"), TEXT("NativeConnect.DesktopChat.Connect"), &SNativeClaudeDesktopSettings::ConnectClicked, ENativeDesignEmphasis::Primary, ENativeDesignIcon::Connect);
		OpenUpdates = Action(LOCTEXT("OpenUpdates2c80d6", "Open updates"), TEXT("NativeConnect.DesktopChat.OpenUpdates"), &SNativeClaudeDesktopSettings::OpenUpdatesClicked, ENativeDesignEmphasis::Primary, ENativeDesignIcon::ArrowRight);
		Reopen = Action(LOCTEXT("OpenPackage4c862a", "Open package"), TEXT("NativeConnect.DesktopChat.Open"), &SNativeClaudeDesktopSettings::OpenClicked, ENativeDesignEmphasis::Primary, ENativeDesignIcon::External);
		ShowFile = Action(LOCTEXT("ShowFileb3f8a3", "Show file"), TEXT("NativeConnect.DesktopChat.Show"), &SNativeClaudeDesktopSettings::ShowClicked, ENativeDesignEmphasis::Primary, ENativeDesignIcon::Search);
		CancelButton = Action(LOCTEXT("Cancel77dfd2", "Cancel"), TEXT("NativeConnect.DesktopChat.Cancel"), &SNativeClaudeDesktopSettings::CancelClicked, ENativeDesignEmphasis::Quiet);
		if (Guidance.bGuided)
		{
		ChildSlot[SNew(SVerticalBox)
			+ SVerticalBox::Slot().AutoHeight().Padding(0, 8, 0, 4)[SNew(STextBlock).Visibility(Guidance.bGuided ? EVisibility::Collapsed : EVisibility::Visible).Font(D.SectionFont).AutoWrapText(AutoWrap).WrapTextAt(TextWidth)
				.Text(LOCTEXT("ConnectClaude217a5f", "Connect Claude"))]
			+ SVerticalBox::Slot().AutoHeight().Padding(0, 6)[SAssignNew(Status, STextBlock).Font(D.BodyFont).ColorAndOpacity(D.Text).AutoWrapText(AutoWrap).WrapTextAt(TextWidth)
				.Tag("NativeConnect.DesktopChat.Status").Visibility(TAttribute<EVisibility>::CreateLambda([Visible = Guidance.ShowStatus]
				{ return Visible.Get(true) ? EVisibility::Visible : EVisibility::Collapsed; }))]
			// Stable explicit rows preserve useful full labels at narrow widths.
			+ SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Left)[Connect.ToSharedRef()]
			+ SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Left)[OpenUpdates.ToSharedRef()]
			+ SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Left).Padding(0, 2)[Reopen.ToSharedRef()]
			+ SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Left).Padding(0, 2)[ShowFile.ToSharedRef()]
			+ SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Left)[CancelButton.ToSharedRef()]];
		const auto SupportingDetails = SNew(SVerticalBox)
			+ SVerticalBox::Slot().AutoHeight().Padding(0, 4, 0, 8)[SAssignNew(NextStep, STextBlock).Font(D.HelperFont).ColorAndOpacity(D.MutedText).AutoWrapText(AutoWrap).WrapTextAt(TextWidth)
				.Tag("NativeConnect.DesktopChat.NextStep")]
			+ SVerticalBox::Slot().AutoHeight()[SAssignNew(ProjectSteps, SBox).Tag("NativeConnect.DesktopChat.ProjectSteps")[SNew(SVerticalBox)
				+ SVerticalBox::Slot().AutoHeight().Padding(0, 8, 0, 2)[SNew(STextBlock).Font(D.BodyFont).ColorAndOpacity(D.Text).AutoWrapText(AutoWrap).WrapTextAt(TextWidth)
					.Text(LOCTEXT("ChooseThisProjectInClaudeSExtensionSettingsKeepUnrealOpen13865e", "Choose this project in Claude's extension settings. Keep Unreal open."))]
				+ SVerticalBox::Slot().AutoHeight()[SNew(STextBlock).Font(D.HelperFont).ColorAndOpacity(D.MutedText).AutoWrapText(AutoWrap).WrapTextAt(TextWidth).Text(FText::FromString(Project))]
				+ SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Left).Padding(0, 4)[Action(LOCTEXT("CopyProjectPathb25085", "Copy project path"), TEXT("NativeConnect.DesktopChat.CopyProject"), &SNativeClaudeDesktopSettings::CopyProject)]]]
			+ SVerticalBox::Slot().AutoHeight().Padding(0, 4)[SAssignNew(Package, STextBlock).Font(D.HelperFont).ColorAndOpacity(D.MutedText).AutoWrapText(AutoWrap).WrapTextAt(TextWidth)
				.Tag("NativeConnect.DesktopChat.Package")]
			+ SVerticalBox::Slot().AutoHeight()[SNew(STextBlock).Font(D.HelperFont).ColorAndOpacity(D.MutedText).AutoWrapText(AutoWrap).WrapTextAt(TextWidth)
				.Text(LOCTEXT("ManageOrRemoveThisExtensionInClaudebb7834", "Manage or remove this extension in Claude."))
				.ToolTipText(LOCTEXT("IfCustomExtensionsAreBlockedCheckClaudeSSettingsOrYourOrganizati4f3c19", "If custom extensions are blocked, check Claude's settings or your organization's extension policy."))];
		if (Guidance.AddDetails) Guidance.AddDetails(SupportingDetails);
		else
		{
			const auto Main = ChildSlot.GetWidget(); ChildSlot[SNullWidget::NullWidget];
			ChildSlot[SNew(SVerticalBox)
				+ SVerticalBox::Slot().AutoHeight()[Main]
				+ SVerticalBox::Slot().AutoHeight().Padding(0, 8)[MakeNativeDesignDetails(SupportingDetails, "NativeConnect.DesktopChat.Details")]];
		}
		}
		else BuildStandalone(Action(LOCTEXT("CopyProjectPathb25085", "Copy project path"), TEXT("NativeConnect.DesktopChat.CopyProject"), &SNativeClaudeDesktopSettings::CopyProject));
		Update();
	}
	~SNativeClaudeDesktopSettings() { Shutdown(); }
	void Shutdown()
	{
		if (bStopped) return; bStopped = true; Operation.Shutdown(); StopTicker(); Wake.Stop(); SetEnabled(false); Worker = {}; Guidance.Changed = {};
	}
	void SetApp(const FString& App, bool Checking)
	{
		if (bStopped || !Guidance.IsCurrent.Get() || (Context.ClaudeExecutable.Equals(App, ESearchCase::CaseSensitive) && bAppChecking == Checking)) return;
		// Changing app evidence invalidates pending handoff admission. A completed
		// OS handoff cannot be recalled; it never implies installation succeeded.
		Operation.Cancel(); Context.ClaudeExecutable = App; bAppChecking = Checking; Update();
	}
	bool Poll()
	{
		if (bStopped) return false; const bool Changed = Operation.Poll(); if (Changed) { if (!Operation.IsPending()) StopTicker(); Update(); } return Changed;
	}
	bool Pending() const { return Operation.IsPending(); }
private:
	void BuildStandalone(const TSharedRef<SButton>& CopyPath)
	{
		const auto& D = FNativeChatDesign::Get();
		const auto Inner = NativeGuidanceWidth(Guidance.ContentWidth, 2.f * D.CardPadding);
		const auto Auto = NativeGuidanceAutoWrap(Guidance.ContentWidth);
		TArray<TSharedRef<SWidget>> Details;
		Details.Add(MakeNativeDesignSettingRow(LOCTEXT("UnrealProjectd616bc", "Unreal project"), FText::FromString(Project), CopyPath,
			ENativeDesignIcon::None, ENativeDesignSettingLayout::Responsive, Guidance.ContentWidth));
		Details.Add(SNew(SBorder).BorderImage(FAppStyle::GetBrush("NoBrush")).Padding(D.CardPadding)[SNew(SVerticalBox)
			+ SVerticalBox::Slot().AutoHeight()[SNew(STextBlock).Font(D.LabelFont).Text(LOCTEXT("ExtensionFile8c5c39", "Extension file"))]
			+ SVerticalBox::Slot().AutoHeight().Padding(0, 6, 0, 0)[SAssignNew(Package, STextBlock).Font(D.HelperFont).ColorAndOpacity(D.MutedText)
				.AutoWrapText(Auto).WrapTextAt(Inner).Tag("NativeConnect.DesktopChat.Package")]]);
		Details.Add(SNew(SBorder).BorderImage(FAppStyle::GetBrush("NoBrush")).Padding(D.CardPadding)
			[SNew(STextBlock).Font(D.HelperFont).ColorAndOpacity(D.MutedText).AutoWrapText(Auto).WrapTextAt(Inner)
				.Text(LOCTEXT("ManageOrRemoveThisExtensionInClaudebb7834", "Manage or remove this extension in Claude."))
				.ToolTipText(LOCTEXT("IfCustomExtensionsAreBlockedCheckClaudeSSettingsOrYourOrganizati4f3c19", "If custom extensions are blocked, check Claude's settings or your organization's extension policy."))]);
		const auto SupportingDetails = MakeNativeDesignGroup(MoveTemp(Details));
		TSharedRef<SWidget> Disclosure = SNullWidget::NullWidget;
		if (Guidance.AddDetails) Guidance.AddDetails(SupportingDetails);
		else Disclosure = MakeNativeDesignDetails(SupportingDetails, "NativeConnect.DesktopChat.Details");
		ChildSlot[SNew(SVerticalBox)
			+ SVerticalBox::Slot().AutoHeight().Padding(0, 12, 0, 12)
				[SNew(SHorizontalBox)
					+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0, 0, 8, 0)[SNew(SImage).Image(NativeDesignIconBrush(ENativeDesignIcon::Desktop)).ColorAndOpacity(D.MutedText)]
					+ SHorizontalBox::Slot().FillWidth(1)[SNew(STextBlock).Font(D.SectionFont).ColorAndOpacity(D.Text).AutoWrapText(Auto).WrapTextAt(NativeGuidanceWidth(Guidance.ContentWidth, 24.f))
						.Text(LOCTEXT("ClaudeDesktopChat28939e", "Claude Desktop Chat"))]]
			+ SVerticalBox::Slot().AutoHeight()[MakeNativeDesignCard(SNew(SVerticalBox)
				+ SVerticalBox::Slot().AutoHeight()[SAssignNew(Status, STextBlock).Font(D.LabelFont).ColorAndOpacity(D.Text)
					.AutoWrapText(Auto).WrapTextAt(Inner).Tag("NativeConnect.DesktopChat.Status").Visibility(TAttribute<EVisibility>::CreateLambda([Visible = Guidance.ShowStatus]
					{ return Visible.Get(true) ? EVisibility::Visible : EVisibility::Collapsed; }))]
				+ SVerticalBox::Slot().AutoHeight().Padding(0, 6, 0, 12)[SAssignNew(NextStep, STextBlock).Font(D.BodyFont).ColorAndOpacity(D.Text).AutoWrapText(Auto).WrapTextAt(Inner).Tag("NativeConnect.DesktopChat.NextStep")]
				+ SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Left)[Connect.ToSharedRef()]
				+ SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Left)[OpenUpdates.ToSharedRef()]
				+ SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Left).Padding(0, 2)[Reopen.ToSharedRef()]
				+ SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Left).Padding(0, 2)[ShowFile.ToSharedRef()]
				+ SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Left)[CancelButton.ToSharedRef()] )]
			+ SVerticalBox::Slot().AutoHeight().Padding(0, 12, 0, 0)[Disclosure]];
	}
	FReply ConnectClicked() { return Start(ClaudeDesktop::EAction::Connect); }
	FReply OpenClicked() { return Start(ClaudeDesktop::EAction::Open); }
	FReply ShowClicked() { return Start(ClaudeDesktop::EAction::ShowFile); }
	FReply CancelClicked() { if (!bStopped) { Operation.Cancel(); Update(); } return FReply::Handled(); }
	FReply OpenUpdatesClicked() { const auto KeepAlive = SharedThis(this); if (!bStopped && Guidance.IsCurrent.Get()) Guidance.OpenUpdates.ExecuteIfBound(); return FReply::Handled(); }
	FReply CopyProject() { if (!bStopped && Guidance.IsCurrent.Get()) FPlatformApplicationMisc::ClipboardCopy(*Project); return FReply::Handled(); }
	FReply Start(ClaudeDesktop::EAction Action)
	{
		if (bStopped || !Guidance.IsCurrent.Get() || bAppChecking || Operation.IsPending() || (Action != ClaudeDesktop::EAction::Connect && !Operation.GetResult().bPackageVerified)) return FReply::Handled();
		if (Operation.Start(*Jobs, Context, Action, Worker))
			Ticker = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateSP(this, &SNativeClaudeDesktopSettings::TickWork), 0.05f);
		Update(); return FReply::Handled();
	}
	bool TickWork(float)
	{
		Poll(); if (bStopped || !Operation.IsPending()) { Ticker.Reset(); return false; } return true;
	}
	void StopTicker() { if (Ticker.IsValid()) FTSTicker::GetCoreTicker().RemoveTicker(Ticker); Ticker.Reset(); }
	void Update()
	{
		const auto& R = Operation.GetResult(); const bool Busy = Operation.IsPending();
		const bool BundleBlocked = !Busy && !R.bPackageVerified && R.bBundleInvalid;
		Status->SetText((Busy ? (Operation.IsCancelling() ? LOCTEXT("CancellingRemainingPackageWork36aa05", "Cancelling remaining package work…") : LOCTEXT("PreparingAndCheckingTheDesktopChatPackage02b140", "Preparing and checking the Desktop Chat package…")) : (BundleBlocked ? LOCTEXT("NeostackSDesktopChatConnectorCouldnTBePreparedfefa22", "NeoStack's Desktop Chat connector couldn't be prepared.") : (R.Message.IsEmpty() ? LOCTEXT("AddUnrealToolsToClaudec31cf6", "Add Unreal tools to Claude.") : FText::FromString(R.Message)))));
		NextStep->SetText((BundleBlocked
			? LOCTEXT("TheBundledConnectorIsMissingOrInvalidOpenUpdatesToRepaird14b9d", "The bundled connector is missing or invalid. Open updates to repair or reinstall NeoStack, then try again.") : (R.bPackageVerified ? LOCTEXT("ChooseThisProjectInClaudeSExtensionSettingsAndKeepUnreala1bc06", "Choose this project in Claude's extension settings and keep Unreal open.") : LOCTEXT("SelectConnectThenApproveTheExtensionInClaude83d3fd", "Select Connect, then approve the extension in Claude."))));
		NextStep->SetVisibility(Guidance.bGuided && R.bPackageVerified ? EVisibility::Collapsed : EVisibility::Visible);
		Package->SetText(FText::FromString(R.PackagePath));
		Connect->SetEnabled(!Busy && !bAppChecking && !BundleBlocked);
		Connect->SetVisibility((BundleBlocked || R.bPackageVerified) ? EVisibility::Collapsed : EVisibility::Visible);
		OpenUpdates->SetVisibility(BundleBlocked ? EVisibility::Visible : EVisibility::Collapsed);
		OpenUpdates->SetEnabled(BundleBlocked && Guidance.OpenUpdates.IsBound());
		Reopen->SetEnabled(!Busy && !bAppChecking && R.bPackageVerified && !Context.ClaudeExecutable.IsEmpty());
		Reopen->SetVisibility(R.bPackageVerified ? EVisibility::Visible : EVisibility::Collapsed);
		ShowFile->SetEnabled(!Busy && !bAppChecking && R.bPackageVerified); ShowFile->SetVisibility(R.bPackageVerified ? EVisibility::Visible : EVisibility::Collapsed);
		CancelButton->SetEnabled(Busy && !Operation.IsCancelling()); CancelButton->SetVisibility(Busy ? EVisibility::Visible : EVisibility::Collapsed);
		if (ProjectSteps) ProjectSteps->SetVisibility(R.bPackageVerified ? EVisibility::Visible : EVisibility::Collapsed);
		{
			// A prepared file is not installation or approval. Emphasize only the
			// next supported explicit handoff; all action admission stays above.
			const auto& D = FNativeChatDesign::Get();
			const bool OpenWasRequested = R.State == ClaudeDesktop::EState::OpenRequested && !Context.ClaudeExecutable.IsEmpty();
			Reopen->SetButtonStyle(R.bPackageVerified && OpenWasRequested && !Guidance.bGuided ? &D.PrimaryButton : &D.SecondaryButton);
			ShowFile->SetButtonStyle(R.bPackageVerified && !OpenWasRequested && !Guidance.bGuided ? &D.PrimaryButton : &D.SecondaryButton);
		}
		Wake.Request();
		const auto Callback = Guidance.Changed; if (Callback && Guidance.IsCurrent.Get()) Callback(R, Busy);
	}
	FNativeDesktopSetupGuidance Guidance;
	ClaudeDesktop::FContext Context; FString Project;
	FNativeChatBackgroundJobs* Jobs = nullptr; ClaudeDesktop::FWorker Worker; ClaudeDesktop::FOperation Operation;
	bool bStopped = false, bAppChecking = false; FTSTicker::FDelegateHandle Ticker; FNativeSettingsWake Wake{*this};
	TSharedPtr<STextBlock> Status, NextStep, Package;
	TSharedPtr<SBox> ProjectSteps;
	TSharedPtr<SButton> Connect, OpenUpdates, Reopen, ShowFile, CancelButton;
};
TSharedRef<SWidget> BuildNativeClaudeDesktopSettings(const ClaudeDesktop::FContext& C, const FString& P, FNativeDesktopSetupGuidance Guidance)
{ return SNew(SNativeClaudeDesktopSettings).Context(C).ProjectDirectory(P).Guidance(MoveTemp(Guidance)); }
void SetNativeClaudeDesktopApp(const TSharedRef<SWidget>& P, const FString& App, bool Checking)
{ StaticCastSharedRef<SNativeClaudeDesktopSettings>(P)->SetApp(App, Checking); }
void ShutdownNativeClaudeDesktopSettings(const TSharedRef<SWidget>& P)
{ StaticCastSharedRef<SNativeClaudeDesktopSettings>(P)->Shutdown(); }
#if WITH_DEV_AUTOMATION_TESTS
TSharedRef<SWidget> BuildNativeClaudeDesktopForTest(const ClaudeDesktop::FContext& C, const FString& P, FNativeChatBackgroundJobs& Jobs, ClaudeDesktop::FWorker Worker, FNativeDesktopSetupGuidance Guidance)
{ check(Worker); return SNew(SNativeClaudeDesktopSettings).Context(C).ProjectDirectory(P).Jobs(&Jobs).Worker(MoveTemp(Worker)).Guidance(MoveTemp(Guidance)); }
bool PollNativeClaudeDesktopForTest(const TSharedRef<SWidget>& P) { return StaticCastSharedRef<SNativeClaudeDesktopSettings>(P)->Poll(); }
bool NativeClaudeDesktopPendingForTest(const TSharedRef<SWidget>& P) { return StaticCastSharedRef<SNativeClaudeDesktopSettings>(P)->Pending(); }
#endif
}

#undef LOCTEXT_NAMESPACE
