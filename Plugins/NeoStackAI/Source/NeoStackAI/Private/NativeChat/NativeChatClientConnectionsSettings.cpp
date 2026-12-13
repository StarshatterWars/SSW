// Copyright 2026 Betide Studio. All Rights Reserved.
#include "NativeChat/NativeChatClientConnectionsSettings.h"
#include "NeoStackUrl.h"
#include "NativeChat/NativeChatClientConnectSettings.h"
#include "NativeChat/NativeChatClaudeDesktopSettings.h"
#include "NativeChat/NativeChatClientRecovery.h"
#include "NativeChat/NativeChatFirstUse.h"
#include "Skills/NeoStackSkillRegistry.h"
#include "AgentRuntime/ClientCandidateDiscovery.h"
#include "AgentRuntime/SidecarPaths.h"
#include "NativeChat/NativeChatStyle.h"
#include "NativeChat/NativeChatDesign.h"
#include "NativeChat/NativeSettingsWake.h"
#include "Containers/Ticker.h"
#include "DesktopPlatformModule.h"
#include "IDesktopPlatform.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "HAL/PlatformTime.h"
#include "HAL/PlatformProcess.h"
#include "Misc/Paths.h"
#include "Interfaces/IPluginManager.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SOverlay.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SComboButton.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SNullWidget.h"
#include "Widgets/Layout/SWrapBox.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "NeoStack.NativeChatClientConnectionsSettings"

namespace NeoStackNativeChat
{
namespace Readiness = NeoStackClientReadiness;

namespace
{
const FSlateBrush* ConnectionClientIcon(Readiness::EClient Client)
{
	switch (Client)
	{
	case Readiness::EClient::Claude: return NativeDesignBrandBrush(ENativeDesignBrand::Claude);
	case Readiness::EClient::Codex: return NativeDesignBrandBrush(ENativeDesignBrand::OpenAI);
	case Readiness::EClient::Copilot: return NativeDesignBrandBrush(ENativeDesignBrand::Copilot);
	default: return NativeDesignIconBrush(ENativeDesignIcon::Desktop);
	}
}
FText ClientChoiceDescription(Readiness::EClient Client, Readiness::ESurface Surface)
{
    const bool Desktop = Surface == Readiness::ESurface::Desktop;
    switch (Client)
    {
    case Readiness::EClient::Claude: return (Desktop ? LOCTEXT("GeneralChatInClaudeb52969", "General chat in Claude") : LOCTEXT("ClaudeCodingInYourTerminal62a6cd", "Claude coding in your terminal"));
    case Readiness::EClient::Codex: return (Desktop ? LOCTEXT("CodingTasksInCodex38b8ef", "Coding tasks in Codex") : LOCTEXT("CodexInYourTerminalf847b4", "Codex in your terminal"));
    case Readiness::EClient::Copilot: return (Desktop ? LOCTEXT("YourGithubCopilotWorkspace9d0035", "Your GitHub Copilot workspace") : LOCTEXT("CopilotInYourTerminale1e1a2", "Copilot in your terminal"));
    case Readiness::EClient::Antigravity: return (Desktop ? LOCTEXT("YourAntigravityWorkspace5c39e5", "Your Antigravity workspace") : LOCTEXT("AntigravityInYourTerminalaf9df9", "Antigravity in your terminal"));
    default: return FText::GetEmpty();
    }
}
TSharedPtr<SWidget> ClientChoiceFocus(const TSharedRef<SWidget>& Widget, int32& Budget)
{
	if (--Budget < 0 || !Widget->GetVisibility().IsVisible() || !Widget->IsEnabled()) return {};
	if (Widget->SupportsKeyboardFocus()) return Widget;
	for (int32 I = 0; I < Widget->GetChildren()->Num(); ++I)
		if (auto Focus = ClientChoiceFocus(Widget->GetChildren()->GetChildAt(I), Budget)) return Focus;
	return {};
}
}

FText NativeClientName(Readiness::EClient Client, Readiness::ESurface Surface)
{
	const bool Desktop = Surface == Readiness::ESurface::Desktop;
	switch (Client)
	{
	case Readiness::EClient::Claude: return Desktop ? LOCTEXT("Clientc0f8a6bc2e", "Claude Desktop") : LOCTEXT("Client61f2de21bc", "Claude Code");
	case Readiness::EClient::Codex: return Desktop ? LOCTEXT("Clientb29ed8cf27", "Codex app") : LOCTEXT("Client01a9b4e818", "Codex CLI");
	case Readiness::EClient::Copilot: return Desktop ? LOCTEXT("Clientdabc7e285c", "GitHub Copilot app") : LOCTEXT("Client58672473ee", "GitHub Copilot CLI");
	case Readiness::EClient::Antigravity: return Desktop ? LOCTEXT("Client533a045bdc", "Antigravity app") : LOCTEXT("Client156ea3c7f5", "Antigravity CLI");
	default: return LOCTEXT("Client11c2c9145f", "Choose an app");
	}
}

bool ConfigureNativeClientProjectRoute(const NeoStackClientReadiness::FKey& Key, NeoStackClientConnection::FContext& Context)
{
#if PLATFORM_WINDOWS && PLATFORM_CPU_X86_FAMILY
	if (Key.Environment != Readiness::EEnvironment::Windows || (Key.Surface != Readiness::ESurface::Desktop && Key.Surface != Readiness::ESurface::CLI)
		|| Key.CanonicalProject.IsEmpty() || Key.CanonicalProject.Len() > Readiness::MaxPathCharacters || FPaths::IsRelative(Key.CanonicalProject)) return false;
	if (!((Key.Client == Readiness::EClient::Claude && Key.Surface == Readiness::ESurface::CLI) || Key.Client == Readiness::EClient::Codex || Key.Client == Readiness::EClient::Copilot
		|| Key.Client == Readiness::EClient::Antigravity)) return false;
	Context.Route = Key.Client == Readiness::EClient::Codex ? NeoStackClientConnectionInstall::ERoute::CodexProject
		: Key.Client == Readiness::EClient::Antigravity
			? (Key.Surface == Readiness::ESurface::Desktop ? NeoStackClientConnectionInstall::ERoute::AntigravityPlugin : NeoStackClientConnectionInstall::ERoute::AntigravityProject)
			: NeoStackClientConnectionInstall::ERoute::ClaudeCodeProject;
	Context.SharedConsumer = Key.Client == Readiness::EClient::Copilot
		? (Key.Surface == Readiness::ESurface::Desktop ? NeoStackClientConnection::ESharedProjectConsumer::CopilotApp : NeoStackClientConnection::ESharedProjectConsumer::CopilotCLI)
		: NeoStackClientConnection::ESharedProjectConsumer::ClaudeCode;
	Context.ProjectDirectory = Key.CanonicalProject;
	return true;
#else
	return false;
#endif
}

FNativeClientReadinessView FormatNativeClientReadiness(const Readiness::FSnapshot& Snapshot)
{
	FNativeClientReadinessView View;
	View.bChecking = Snapshot.Status == Readiness::EStatus::Checking;
	View.Account = LOCTEXT("Client3150c453d8", "Sign-in has not been checked.");
	View.Connection = LOCTEXT("Client9c38f76c56", "Connection to this Unreal project has not been checked.");
	View.Version = LOCTEXT("Client411afdaddc", "Version has not been checked.");
	if (Snapshot.Status == Readiness::EStatus::Complete)
	{
		if (Snapshot.Installation.State == Readiness::EFileEvidence::Found)
		{
			View.Status = LOCTEXT("Client748e5acdc2", "App file found");
			View.Detail = LOCTEXT("Client9aa7b1fc8b", "The local file is available. Sign-in and the Unreal connection still need to be verified.");
			View.File = Snapshot.Installation.ExecutablePath;
			if (Snapshot.Version.State == Readiness::EVersionEvidence::Observed && !Snapshot.Version.Version.IsEmpty())
				View.Version = FText::Format(LOCTEXT("ObservedFileVersion", "File version: {Version}"), FFormatNamedArguments{{TEXT("Version"), FText::FromString(Snapshot.Version.Version)}});
		}
		else if (Snapshot.Installation.State == Readiness::EFileEvidence::NotFound)
		{
			View.Status = LOCTEXT("Clientaf6ed1c1ba", "App not found in the checked locations");
			View.Detail = LOCTEXT("Clientc156d6bc7c", "A custom installation may be elsewhere. You can recheck after installing the app, or use native chat.");
		}
		else
		{
			View.Status = LOCTEXT("Clientde49eb80af", "Installation is unknown");
			View.Detail = LOCTEXT("Client07fd0619b3", "The check did not establish whether this app is installed.");
		}
		return View;
	}
	switch (Snapshot.Status)
	{
	case Readiness::EStatus::Checking:
		View.Status = LOCTEXT("Clientc6be024fa9", "Checking this computer…");
		View.Detail = LOCTEXT("Clientbb77d196bd", "You can keep working or choose another app while this check runs."); break;
	case Readiness::EStatus::Cancelled:
		View.Status = LOCTEXT("Client925af8c6f4", "Check cancelled"); View.Detail = LOCTEXT("Clientfa3c24527b", "Recheck whenever you are ready."); break;
	case Readiness::EStatus::TimedOut:
		View.Status = LOCTEXT("Client4061f06d4c", "The local check timed out");
		View.Detail = LOCTEXT("Client71d9a5c103", "A filesystem check may still be finishing. You can keep working and retry later."); break;
	case Readiness::EStatus::UnsupportedEnvironment:
		View.Status = LOCTEXT("Client1e77e144a9", "This environment cannot be checked here");
		View.Detail = LOCTEXT("Clientec236f7224", "This editor can only inspect apps in its own local environment."); break;
	case Readiness::EStatus::NoCandidates:
		View.Status = LOCTEXT("Clientde49eb80af", "Installation is unknown");
		View.Detail = Snapshot.Key.Environment == Readiness::EEnvironment::Windows
			? LOCTEXT("Client9c5f7385ac", "Choose the app file to check this installation. Automatic discovery is not available for every app.")
			: LOCTEXT("Client0ab91623f1", "App checks for this environment are not available yet. You can still set up native chat or use advanced MCP configuration."); break;
	case Readiness::EStatus::Unavailable:
		View.Status = LOCTEXT("Client040cc0e414", "Local check unavailable");
		if (Snapshot.Reason == Readiness::EReason::DiscoveryIncomplete)
			View.Detail = LOCTEXT("Client4f2ee863d1", "Some app locations could not be checked. Choose the app file or retry.");
		else if (Snapshot.Reason == Readiness::EReason::CandidateNotExecutable)
			View.Detail = LOCTEXT("Clienta66c3697b4", "The selected file is not a supported executable for this app interface. Choose the app executable and try again.");
		else View.Detail = LOCTEXT("Client21685a2d76", "The setup worker is busy or stopped. Retry in a moment."); break;
	case Readiness::EStatus::InvalidInput:
		View.Status = LOCTEXT("Client1578152ed0", "The local check could not start"); View.Detail = Readiness::DescribeReason(Snapshot.Reason);
		if (View.Detail.IsEmpty()) View.Detail = LOCTEXT("Clientc96a5b0dfc", "Choose an app and a local project before retrying."); break;
	default:
		View.Status = LOCTEXT("Clienta852231ada", "Ready to check this computer");
		View.Detail = LOCTEXT("Clienta2dc8ea267", "Choose the app and interface you want to use."); break;
	}
	return View;
}

class SNativeClientConnectionsSettings : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SNativeClientConnectionsSettings) {}
		SLATE_ARGUMENT(FSimpleDelegate, UseNativeChat)
		SLATE_ARGUMENT(TOptional<NeoStackClientReadiness::FKey>, InitialKey)
		SLATE_ARGUMENT(FNativeClientGuidance, Guidance)
#if WITH_DEV_AUTOMATION_TESTS
		SLATE_ARGUMENT(TOptional<FNativeClientConnectionsFixture>, Fixture)
#endif
	SLATE_END_ARGS()
	void Construct(const FArguments& Args)
	{
		UseNativeChat = Args._UseNativeChat; Guidance = Args._Guidance;
		Guidance.Project.bGuided = Guidance.Desktop.bGuided = Guidance.bGuided;
		Guidance.Project.IsCurrent = Guidance.Desktop.IsCurrent = Guidance.IsCurrent;
		Guidance.Project.ReviewSkills = Guidance.ReviewSkills;
		Guidance.Project.OpenUpdates = Guidance.Desktop.OpenUpdates = Guidance.OpenUpdates;
		if (Guidance.bGuided)
			Guidance.Project.ContentWidth = Guidance.Desktop.ContentWidth = NativeGuidanceWidth(Guidance.ContentWidth, 2.f * FNativeChatDesign::CardPadding);
		// The local app check owns the pending message in both entry points.
		// Only child status copy is withheld; its actions and Cancel remain usable.
		const TWeakPtr<SNativeClientConnectionsSettings> Weak = SharedThis(this);
		if (Guidance.bGuided)
		{
			// Register one replaceable child slot, never append on route changes.
			ChildDetails = SNew(SBox);
			Guidance.Project.AddDetails = Guidance.Desktop.AddDetails = [Weak](TSharedRef<SWidget> Content)
			{
				const auto Self = Weak.Pin();
				if (Self && !Self->bStopped && Self->Guidance.IsCurrent.Get()) Self->ChildDetails->SetContent(Content);
			};
		}
		Guidance.Project.ShowStatus = Guidance.Desktop.ShowStatus = TAttribute<bool>::CreateLambda([Weak]
		{ const auto Self = Weak.Pin(); return Self && !Self->bStopped && !Self->Operation.IsPending(); });
#if WITH_DEV_AUTOMATION_TESTS
		Fixture = Args._Fixture;
		if (Fixture) { Key = Fixture->Input.Key; UseNativeChat = Fixture->UseNativeChat; }
		else
#endif
		{
			Key.Environment = Readiness::CurrentEnvironment();
			Key.CanonicalProject = FPaths::ConvertRelativePathToFull(FPaths::ProjectDir());
			FPaths::NormalizeDirectoryName(Key.CanonicalProject);
		}
		if (Args._InitialKey) Key = Args._InitialKey.GetValue();
		if (Guidance.bGuided) { BuildGuidedBody(); UpdateConnectRoute(); BeginCheck(); return; }
		const auto& Style = FNativeChatStyle::Get();
		const auto& D = FNativeChatDesign::Get();
		const auto AppControl = SAssignNew(ClientPicker, SComboButton).ComboButtonStyle(&Style.ComboButton).ButtonStyle(&D.SecondaryButton).ContentPadding(FMargin(12, 7))
					.Tag("NativeSettings.Client.App").OnGetMenuContent(this, &SNativeClientConnectionsSettings::ClientMenu)
					.ButtonContent()[SNew(SHorizontalBox)
						+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0,0,8,0)[SNew(SBox).WidthOverride(16).HeightOverride(16)
							[SNew(SImage).Tag("NativeSettings.Client.AppIcon").Image_Lambda([Weak] { const auto Self = Weak.Pin(); return ConnectionClientIcon(Self ? Self->Key.Client : Readiness::EClient::Claude); })]]
						+ SHorizontalBox::Slot().FillWidth(1).VAlign(VAlign_Center)[SAssignNew(ClientLabel, STextBlock).Tag("NativeSettings.Client.AppValue").Font(D.LabelFont).OverflowPolicy(ETextOverflowPolicy::Ellipsis)]];
		const auto SurfaceControl = SNew(SComboButton).ComboButtonStyle(&Style.ComboButton).ButtonStyle(&D.SecondaryButton).ContentPadding(FMargin(12, 7))
					.Tag("NativeSettings.Client.Surface").OnGetMenuContent(this, &SNativeClientConnectionsSettings::SurfaceMenu)
					.ButtonContent()[SNew(SHorizontalBox)
						+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0,0,8,0)[SNew(SBox).WidthOverride(16).HeightOverride(16)
							[SNew(SImage).Tag("NativeSettings.Client.SurfaceIcon").Image_Lambda([Weak] { const auto Self = Weak.Pin(); return NativeDesignIconBrush(Self && Self->Key.Surface == Readiness::ESurface::CLI ? ENativeDesignIcon::Terminal : ENativeDesignIcon::Desktop); })]]
						+ SHorizontalBox::Slot().FillWidth(1).VAlign(VAlign_Center)[SAssignNew(SurfaceLabel, STextBlock).Tag("NativeSettings.Client.SurfaceValue").Font(D.LabelFont).OverflowPolicy(ETextOverflowPolicy::Ellipsis)]];
		ChildSlot[SNew(SVerticalBox)
			+ SVerticalBox::Slot().AutoHeight().Padding(0,0,0,16)[MakeNativeDesignHeading(
				LOCTEXT("ConnectedApps8f5e8e", "Connected apps"), LOCTEXT("ManageYourUnrealConnection8b0c0b", "Manage your Unreal connection."), ENativeDesignIcon::Connect,
				0.f, ENativeDesignDescriptionRole::Supporting)]
			+ SVerticalBox::Slot().AutoHeight()[MakeNativeDesignGroup({
				MakeNativeDesignSettingRow(LOCTEXT("Appfc4a69", "App"), LOCTEXT("ChooseYourAssistantc9bf9e", "Choose your assistant."), AppControl,
					ENativeDesignIcon::None, ENativeDesignSettingLayout::CompactHorizontal),
				MakeNativeDesignSettingRow(LOCTEXT("Interface7b4db7", "Interface"), LOCTEXT("WhereYouChat8cb69f", "Where you chat."), SurfaceControl,
					ENativeDesignIcon::None, ENativeDesignSettingLayout::CompactHorizontal),
				MakeNativeDesignSettingRow(LOCTEXT("AppCheck2cb3b8", "App check"), LOCTEXT("CheckThisInstallation7cb38f", "Check this installation."),
					SNew(SOverlay)
					+ SOverlay::Slot().HAlign(HAlign_Right)[(Recheck = Action(LOCTEXT("Client1fe7b60e27", "Recheck"), TEXT("NativeSettings.Client.Recheck"), &SNativeClientConnectionsSettings::RecheckClicked, ENativeDesignIcon::Search)).ToSharedRef()]
					+ SOverlay::Slot().HAlign(HAlign_Right)[(CancelButton = Action(LOCTEXT("Client77dfd2135f", "Cancel"), TEXT("NativeSettings.Client.Cancel"), &SNativeClientConnectionsSettings::CancelClicked, ENativeDesignIcon::None)).ToSharedRef()],
					ENativeDesignIcon::None, ENativeDesignSettingLayout::CompactHorizontal)})]
			+ SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Left).Padding(0, 12)[MakeNativeDesignStatusChip(
				SAssignNew(Status, STextBlock).Font(D.HelperFont).OverflowPolicy(ETextOverflowPolicy::Ellipsis).Tag("NativeSettings.Client.Status"),
				TAttribute<ENativeDesignIcon>::CreateLambda([Weak]
				{
					const auto Self = Weak.Pin();
					if (!Self || Self->Operation.IsPending() || Self->Operation.GetSnapshot().Status == Readiness::EStatus::Cancelled) return ENativeDesignIcon::Info;
					const auto& Snapshot = Self->Operation.GetSnapshot();
					return Snapshot.Status == Readiness::EStatus::Complete && Snapshot.Installation.State == Readiness::EFileEvidence::Found
						? ENativeDesignIcon::Check : ENativeDesignIcon::Warning;
				}))]
			+ SVerticalBox::Slot().AutoHeight().Padding(0, 8, 0, 0)[SAssignNew(Chooser, SBox).Tag("NativeSettings.Client.Chooser").Visibility(EVisibility::Collapsed)[BuildChooser()]]
			+ SVerticalBox::Slot().AutoHeight()[SAssignNew(OfficialActions, SVerticalBox)
				+ SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Left)[BuildOfficialAction()]]
			+ SVerticalBox::Slot().AutoHeight()[SAssignNew(ConnectContainer, SBox)]
			+ SVerticalBox::Slot().AutoHeight().Padding(0, 8, 0, 0)[MakeNativeDesignDetails(SNew(SVerticalBox)
					+ SVerticalBox::Slot().AutoHeight().Padding(0,8,0,12)[MakeNativeDesignGroup({
						MakeNativeDesignSettingRow(LOCTEXT("AppLocation1a3c23", "App location"), LOCTEXT("ChooseACustomInstall29f469", "Choose a custom install."),
							Action(LOCTEXT("Client55a6907830", "Locate"), TEXT("NativeSettings.Client.Locate"), &SNativeClientConnectionsSettings::LocateApp, ENativeDesignIcon::Search,
								ENativeDesignEmphasis::Secondary, Key.Environment == Readiness::EEnvironment::Windows ? EVisibility::Visible : EVisibility::Collapsed), ENativeDesignIcon::None, ENativeDesignSettingLayout::CompactHorizontal),
						MakeNativeDesignSettingRow(LOCTEXT("ChatInUnrealce437a", "Chat in Unreal"), LOCTEXT("UseTheNativeWorkspacea072de", "Use the native workspace."),
							Action(LOCTEXT("Clientcf9b77061f", "Open"), TEXT("NativeSettings.Client.NativeChat"), &SNativeClientConnectionsSettings::UseNative, ENativeDesignIcon::Sparkles,
								ENativeDesignEmphasis::Secondary, UseNativeChat.IsBound() ? EVisibility::Visible : EVisibility::Collapsed), ENativeDesignIcon::None, ENativeDesignSettingLayout::CompactHorizontal),
						MakeNativeDesignSettingRow(LOCTEXT("ChooseASetup0441f7", "Choose a setup"), LOCTEXT("CompareYourOptionscd0235", "Compare your options."),
							Action(LOCTEXT("Clientc47ae15370", "Help"), TEXT("NativeSettings.Client.Choose"), &SNativeClientConnectionsSettings::ToggleChooser, ENativeDesignIcon::Help),
							ENativeDesignIcon::None, ENativeDesignSettingLayout::CompactHorizontal)})]
					+ SVerticalBox::Slot().AutoHeight().Padding(0, 8, 0, 4)[SAssignNew(Detail, STextBlock).Font(D.BodyFont).AutoWrapText(true).Tag("NativeSettings.Client.Detail")]
					+ SVerticalBox::Slot().AutoHeight().Padding(0, 4)[SAssignNew(Version, STextBlock).Font(D.HelperFont).ColorAndOpacity(D.MutedText).AutoWrapText(true).Tag("NativeSettings.Client.Version")]
					+ SVerticalBox::Slot().AutoHeight().Padding(0, 4)[SAssignNew(RecoveryText, STextBlock).Font(D.BodyFont).AutoWrapText(true).Tag("NativeSettings.Client.Recovery")]
					+ SVerticalBox::Slot().AutoHeight().Padding(0, 4)[SAssignNew(HandoffText, STextBlock).Font(D.HelperFont).ColorAndOpacity(D.MutedText).AutoWrapText(true).Tag("NativeSettings.Client.Handoff")]
					+ SVerticalBox::Slot().AutoHeight().Padding(0, 6)[SAssignNew(File, STextBlock).Font(Style.CodeFont).AutoWrapText(true).Tag("NativeSettings.Client.File")]
					+ SVerticalBox::Slot().AutoHeight()[SAssignNew(Account, STextBlock).Font(D.HelperFont).ColorAndOpacity(D.MutedText).AutoWrapText(true)]
					+ SVerticalBox::Slot().AutoHeight().Padding(0, 4)[SAssignNew(Connection, STextBlock).Font(D.HelperFont).ColorAndOpacity(D.MutedText).AutoWrapText(true)], "NativeSettings.Client.Details")]];
		UpdateConnectRoute(); BeginCheck();
	}
	~SNativeClientConnectionsSettings() { Shutdown(); }
	void Shutdown()
	{
		if (bStopped) return;
		bStopped = true; StopTicker(); Operation.Shutdown(); Wake.Stop();
		UseNativeChat.Unbind(); Guidance.ReadinessChanged = {}; Guidance.Project.Changed = {}; Guidance.Desktop.Changed = {}; SetEnabled(false);
		if (ConnectPanel) ShutdownNativeClientConnectSettings(ConnectPanel.ToSharedRef());
		ConnectPanel.Reset();
		if (DesktopChatPanel) ShutdownNativeClaudeDesktopSettings(DesktopChatPanel.ToSharedRef());
		DesktopChatPanel.Reset();
	}
	void Select(Readiness::EClient Client, Readiness::ESurface Surface)
	{
		if (bStopped || !Guidance.IsCurrent.Get() || (Key.Client == Client && Key.Surface == Surface)) return;
		Key.Client = Client; Key.Surface = Surface; ManualPath.Reset(); ++Key.ConfigurationRevision; UpdateConnectRoute(); BeginCheck();
	}
	void CancelCheck() { if (!bStopped) { StopTicker(); Operation.Cancel(); UpdateView(); } }
	bool IsPending() const { return Operation.IsPending(); }
	bool PollOnce()
	{
		if (bStopped) return false;
		const bool Changed = Operation.Poll(FPlatformTime::Seconds());
		if (Changed) UpdateView();
		return Changed;
	}
private:
	TSharedRef<SButton> Action(FText Label, const TCHAR* ActionTag, FReply (SNativeClientConnectionsSettings::*Clicked)(),
		ENativeDesignIcon Icon, ENativeDesignEmphasis Emphasis = ENativeDesignEmphasis::Secondary, EVisibility Visibility = EVisibility::Visible)
	{
		FNativeDesignAction A; A.Label = Label; A.Tag = ActionTag; A.Icon = Icon; A.Emphasis = Emphasis;
		A.OnClicked = FOnClicked::CreateSP(this, Clicked);
		const auto Button = MakeNativeDesignAction(MoveTemp(A)); Button->SetVisibility(Visibility); return Button;
	}
	FReply RecheckClicked() { BeginCheck(); return FReply::Handled(); }
	FReply CancelClicked() { CancelCheck(); return FReply::Handled(); }
	TSharedRef<SButton> BuildOfficialAction()
	{
		const auto& D = FNativeChatDesign::Get();
		FNativeDesignAction A; A.Label = LOCTEXT("OpenOfficialSetup76dc79", "Open official setup"); A.Tag = TEXT("NativeSettings.Client.Official");
		A.Emphasis = ENativeDesignEmphasis::Primary; A.OnClicked = FOnClicked::CreateSP(this, &SNativeClientConnectionsSettings::OpenOfficial);
		OfficialButton = MakeNativeDesignAction(MoveTemp(A), SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0, 0, 6, 0)
				[SNew(SBox).WidthOverride(D.IconSize).HeightOverride(D.IconSize)[SNew(SImage).Image(NativeDesignIconBrush(ENativeDesignIcon::External)).ColorAndOpacity(FSlateColor::UseForeground())]]
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)[SAssignNew(OfficialLabel, STextBlock).Font(D.LabelFont).ColorAndOpacity(FSlateColor::UseForeground())]);
		return OfficialButton.ToSharedRef();
	}
	void BuildGuidedBody()
	{
		const auto& D = FNativeChatDesign::Get();
		const auto InnerWidth = NativeGuidanceWidth(Guidance.ContentWidth, 2.f * FNativeChatDesign::CardPadding);
		const auto AutoWrap = NativeGuidanceAutoWrap(Guidance.ContentWidth);
		const auto OuterWidth = NativeGuidanceWidth(Guidance.ContentWidth);
		const bool Automatic = !Guidance.ContentWidth.IsBound() && Guidance.ContentWidth.Get(0.f) <= 0.f;
		// These labels remain part of the common publication path, but no flat
		// app/interface selectors are presented in the selected-client step.
		ClientLabel = SNew(STextBlock); SurfaceLabel = SNew(STextBlock);
		ChildSlot[SNew(SVerticalBox)
			+ SVerticalBox::Slot().AutoHeight()[MakeNativeDesignCard(
				SNew(SVerticalBox)
				+ SVerticalBox::Slot().AutoHeight()[SAssignNew(Status, STextBlock).Font(D.LabelFont).AutoWrapText(AutoWrap).WrapTextAt(InnerWidth).Tag("NativeSettings.Client.Status")]
				+ SVerticalBox::Slot().AutoHeight().Padding(0, 8)[SAssignNew(OfficialActions, SVerticalBox)
					+ SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Left)[BuildOfficialAction()]
					]
				+ SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Left).Padding(0, 6)
					[(CancelButton = Action(LOCTEXT("Client820975cac2", "Cancel check"), TEXT("NativeSettings.Client.Cancel"), &SNativeClientConnectionsSettings::CancelClicked, ENativeDesignIcon::None, ENativeDesignEmphasis::Quiet)).ToSharedRef()]
				+ SVerticalBox::Slot().AutoHeight()[SAssignNew(ConnectContainer, SBox)])]];
		const auto SupportingDetails = SNew(SVerticalBox)
				+ SVerticalBox::Slot().AutoHeight().Padding(0, 5)[SAssignNew(Detail, STextBlock).Font(D.HelperFont).ColorAndOpacity(D.MutedText).AutoWrapText(AutoWrap).WrapTextAt(OuterWidth).Tag("NativeSettings.Client.Detail")]
				+ SVerticalBox::Slot().AutoHeight()[SAssignNew(RecoveryText, STextBlock).Font(D.BodyFont).AutoWrapText(AutoWrap).WrapTextAt(OuterWidth).Tag("NativeSettings.Client.Recovery")]
					+ SVerticalBox::Slot().AutoHeight().Padding(0, 5)[SAssignNew(HandoffText, STextBlock).Font(D.HelperFont).ColorAndOpacity(D.MutedText).AutoWrapText(AutoWrap).WrapTextAt(OuterWidth).Tag("NativeSettings.Client.Handoff")]
					+ SVerticalBox::Slot().AutoHeight().Padding(0, 8)[SNew(SWrapBox).UseAllottedSize(Automatic).PreferredSize(Automatic ? TAttribute<float>(100.f) : OuterWidth).InnerSlotPadding(FVector2D(6, 4))
						+ SWrapBox::Slot()[(Recheck = Action(LOCTEXT("Clientaf63864c88", "Recheck app"), TEXT("NativeSettings.Client.Recheck"), &SNativeClientConnectionsSettings::RecheckClicked, ENativeDesignIcon::Search, ENativeDesignEmphasis::Secondary)).ToSharedRef()]
						+ SWrapBox::Slot()[Action(LOCTEXT("Client236c35f89c", "Locate app…"), TEXT("NativeSettings.Client.Locate"), &SNativeClientConnectionsSettings::LocateApp, ENativeDesignIcon::Search, ENativeDesignEmphasis::Secondary, Key.Environment == Readiness::EEnvironment::Windows ? EVisibility::Visible : EVisibility::Collapsed)]
					]
					+ SVerticalBox::Slot().AutoHeight()[SAssignNew(Version, STextBlock).Font(D.HelperFont).AutoWrapText(AutoWrap).WrapTextAt(OuterWidth).Tag("NativeSettings.Client.Version")]
					+ SVerticalBox::Slot().AutoHeight().Padding(0, 4)[SAssignNew(File, STextBlock).Font(D.HelperFont).AutoWrapText(AutoWrap).WrapTextAt(OuterWidth).Tag("NativeSettings.Client.File")]
					+ SVerticalBox::Slot().AutoHeight()[SAssignNew(Account, STextBlock).Font(D.HelperFont).AutoWrapText(AutoWrap).WrapTextAt(OuterWidth)]
					+ SVerticalBox::Slot().AutoHeight().Padding(0, 4)[SAssignNew(Connection, STextBlock).Font(D.HelperFont).AutoWrapText(AutoWrap).WrapTextAt(OuterWidth)]
			+ SVerticalBox::Slot().AutoHeight().Padding(0, 8)[ChildDetails.ToSharedRef()];
		if (Guidance.AddDetails) Guidance.AddDetails(SupportingDetails);
		else
		{
			const auto Main = ChildSlot.GetWidget(); ChildSlot[SNullWidget::NullWidget];
			ChildSlot[SNew(SVerticalBox)
				+ SVerticalBox::Slot().AutoHeight()[Main]
				+ SVerticalBox::Slot().AutoHeight().Padding(0, 12)[MakeNativeDesignDetails(SupportingDetails, "NativeSettings.Client.Details")]];
		}
	}
	TSharedRef<SWidget> BuildChooser()
	{
		return BuildNativeChatChoiceGuide(
			Action(LOCTEXT("Client1f5b93d6dc", "Chat in NeoStack"), TEXT("NativeSettings.Client.ChooseNative"), &SNativeClientConnectionsSettings::UseNative, ENativeDesignIcon::Sparkles, ENativeDesignEmphasis::Secondary, UseNativeChat.IsBound() ? EVisibility::Visible : EVisibility::Collapsed),
			Action(LOCTEXT("Client7c5508b4b9", "Use selected app"), TEXT("NativeSettings.Client.ChooseApp"), &SNativeClientConnectionsSettings::ChooseApp, ENativeDesignIcon::ArrowRight));
	}
	FReply ToggleChooser()
	{
		if (bStopped || !Guidance.IsCurrent.Get()) return FReply::Handled();
		Chooser->SetVisibility(Chooser->GetVisibility() == EVisibility::Collapsed ? EVisibility::Visible : EVisibility::Collapsed);
		Wake.Request(); return FReply::Handled();
	}
	FReply ChooseApp()
	{
		if (bStopped || !Guidance.IsCurrent.Get()) return FReply::Handled();
		Chooser->SetVisibility(EVisibility::Collapsed); Wake.Request();
		// Return to the existing selection, without starting setup or a new check.
		// SComboButton itself is not focusable; its internal SButton is.
		int32 Budget = 32;
		if (auto Focus = ClientChoiceFocus(ClientPicker.ToSharedRef(), Budget))
			return FReply::Handled().SetUserFocus(Focus.ToSharedRef(), EFocusCause::SetDirectly);
		return FReply::Handled();
	}
	FReply UseNative()
	{
		if (bStopped || !Guidance.IsCurrent.Get()) return FReply::Handled();
		const auto KeepAlive = SharedThis(this);
		CancelCheck(); const auto Navigate = UseNativeChat; Navigate.ExecuteIfBound(); return FReply::Handled();
	}
	FNativeClientRecoveryView RecoveryView() const
	{
		auto View = FormatNativeClientRecovery(Key, Operation.GetSnapshot(), bProjectSetupAvailable);
		if (Guidance.bGuided && bProjectSetupAvailable && Operation.GetSnapshot().Key == Key
			&& Operation.GetSnapshot().Status == Readiness::EStatus::Complete && Operation.GetSnapshot().Installation.State == Readiness::EFileEvidence::Found) View.NextStep = FText();
		if (DesktopChatPanel)
		{
			const auto& Snapshot = Operation.GetSnapshot();
			if (Snapshot.Key == Key && Snapshot.Status == Readiness::EStatus::Complete && Snapshot.Installation.State == Readiness::EFileEvidence::Found)
				View.NextStep = FText(); // The Desktop Chat panel supplies the current action.
		}
		return View;
	}
	FReply OpenOfficial()
	{
		if (bStopped || !Guidance.IsCurrent.Get()) return FReply::Handled();
		const auto View = RecoveryView();
		if (!View.bShowOfficialAction || View.OfficialUrl.IsEmpty()) return FReply::Handled();
		const auto KeepAlive = SharedThis(this);
#if WITH_DEV_AUTOMATION_TESTS
		if (Fixture)
		{
			const auto Open = Fixture->OpenOfficialPage; if (Open) Open(View.OfficialUrl);
			return FReply::Handled();
		}
#endif
		FString Error; NeoStackUrl::Open(View.OfficialUrl, &Error);
		if (!bStopped && !Error.IsEmpty())
		{ HandoffText->SetText(LOCTEXT("TheBrowserCouldNotOpenUseTheOfficialAddressShownInTheButtonToolt1b2911", "The browser could not open. Use the official address shown in the button tooltip.")); Wake.Request(); }
		return FReply::Handled();
	}
	void UpdateConnectRoute()
	{
		if (ConnectPanel) ShutdownNativeClientConnectSettings(ConnectPanel.ToSharedRef());
		ConnectPanel.Reset();
		if (DesktopChatPanel) ShutdownNativeClaudeDesktopSettings(DesktopChatPanel.ToSharedRef());
		DesktopChatPanel.Reset();
		bProjectSetupAvailable = false;
		ConnectContainer->SetContent(SNullWidget::NullWidget);
		if (ChildDetails) ChildDetails->SetContent(SNullWidget::NullWidget);
		NeoStackClientReadiness::FKey RouteKey = Key; if (Guidance.bClaudeCodeDesktop && Key.Client == Readiness::EClient::Claude && Key.Surface == Readiness::ESurface::Desktop) RouteKey.Surface = Readiness::ESurface::CLI;
#if WITH_DEV_AUTOMATION_TESTS
		if (Fixture)
		{
			bProjectSetupAvailable = Fixture->bProjectSetupAvailable;
			if (Key.Client == Readiness::EClient::Claude && Key.Surface == Readiness::ESurface::Desktop && Key.Environment == Readiness::EEnvironment::Windows && !Guidance.bClaudeCodeDesktop
				&& Fixture->DesktopChatSetup && Fixture->Jobs && Fixture->DesktopChatWorker)
			{
				DesktopChatPanel = BuildNativeClaudeDesktopForTest(*Fixture->DesktopChatSetup, Key.CanonicalProject, *Fixture->Jobs, Fixture->DesktopChatWorker, Guidance.Desktop);
				ConnectContainer->SetContent(DesktopChatPanel.ToSharedRef()); bProjectSetupAvailable = true;
				return;
			}
			if (Fixture->ProjectSetup && Fixture->Jobs && Fixture->SetupWorker)
			{
				auto Context = *Fixture->ProjectSetup;
				if (ConfigureNativeClientProjectRoute(RouteKey, Context))
				{
					ConnectPanel = BuildNativeClientConnectSettingsForTest(Context, *Fixture->Jobs, Fixture->SetupWorker, Guidance.Project);
					ConnectContainer->SetContent(ConnectPanel.ToSharedRef()); bProjectSetupAvailable = true;
				}
			}
			return;
		}
#endif
#if PLATFORM_WINDOWS && PLATFORM_CPU_X86_FAMILY
		if (Key.Client == Readiness::EClient::Claude && Key.Surface == Readiness::ESurface::Desktop && Key.Environment == Readiness::EEnvironment::Windows && !Guidance.bClaudeCodeDesktop)
		{
			NeoStackClaudeDesktop::FContext DesktopContext;
			DesktopContext.BundledDirectory = NeoStackSidecarPaths::ConnectBundleDirectory();
			if (const auto Plugin = IPluginManager::Get().FindPlugin(TEXT("NeoStackAI")))
			{
				DesktopContext.ResourceDirectory = FPaths::ConvertRelativePathToFull(Plugin->GetBaseDir() / TEXT("Resources/Connect"));
			}
			DesktopContext.ArtifactRoot = FPaths::ConvertRelativePathToFull(FString(FPlatformProcess::UserSettingsDir()) / TEXT("NeoStack/Connect"));
			DesktopChatPanel = BuildNativeClaudeDesktopSettings(DesktopContext, Key.CanonicalProject, Guidance.Desktop);
			ConnectContainer->SetContent(DesktopChatPanel.ToSharedRef()); bProjectSetupAvailable = true;
			return;
		}
		NeoStackClientConnection::FContext Context;
		if (ConfigureNativeClientProjectRoute(RouteKey, Context))
		{
			Context.bIncludeSkills = true;
			FNeoStackSkill Skill;
			if (FNeoStackSkillRegistry::Get().FindByName(TEXT("neostack-hello"), Skill) && Skill.SourceId == TEXT("neostack.core"))
				Context.Skills.Add({Skill, {TEXT("SKILL.md")}});
			Context.ArtifactRoot = FPaths::ConvertRelativePathToFull(FString(FPlatformProcess::UserSettingsDir()) / TEXT("NeoStack/Connect"));
			Context.BundledDirectory = NeoStackSidecarPaths::ConnectBundleDirectory();
			ConnectPanel = BuildNativeClientConnectSettings(Context, Guidance.Project); ConnectContainer->SetContent(ConnectPanel.ToSharedRef());
			bProjectSetupAvailable = true;
		}
#endif
	}
	void BeginCheck()
	{
		if (bStopped || !Guidance.IsCurrent.Get()) return;
		StopTicker(); Operation.Cancel();
#if WITH_DEV_AUTOMATION_TESTS
		if (Fixture)
		{
			Readiness::FInput Input = Fixture->Input; Input.Key = Key;
			for (auto& Candidate : Input.Candidates) { Candidate.Client = Key.Client; Candidate.Surface = Key.Surface; }
			Operation.SetInput(Input);
			if (Fixture->Jobs) Operation.Start(*Fixture->Jobs, FPlatformTime::Seconds(),
				Fixture->FileExists ? Fixture->FileExists : Readiness::FFileLookup([](const FString&) { return false; }));
		}
		else
#endif
		{
			auto Inputs = Readiness::CaptureLocalDiscoveryInputs(Key);
			Inputs.ExplicitExecutablePath = ManualPath;
			Operation.StartDiscovery(GetClientSetupJobs(), FPlatformTime::Seconds(), Inputs);
		}
		if (Operation.IsPending()) Ticker = FTSTicker::GetCoreTicker().AddTicker(
			FTickerDelegate::CreateSP(this, &SNativeClientConnectionsSettings::TickCheck), 0.05f);
		UpdateView();
	}
	bool TickCheck(float)
	{
		PollOnce();
		if (bStopped || !Operation.IsPending()) { Ticker.Reset(); return false; }
		return true;
	}
	void StopTicker() { if (Ticker.IsValid()) FTSTicker::GetCoreTicker().RemoveTicker(Ticker); Ticker.Reset(); }
	FReply LocateApp()
	{
#if WITH_DEV_AUTOMATION_TESTS
		if (Fixture) return FReply::Handled();
#endif
		if (bStopped || !Guidance.IsCurrent.Get()) return FReply::Handled();
		CancelCheck();
		const auto KeepAlive = SharedThis(this);
		if (auto* Desktop = FDesktopPlatformModule::Get())
		{
			TArray<FString> Paths;
			if (Desktop->OpenFileDialog(FSlateApplication::Get().FindBestParentWindowHandleForDialogs(AsShared()),
				LOCTEXT("ChooseExecutable", "Choose the app executable").ToString(), FString(), FString(), LOCTEXT("AllFiles", "All files").ToString() + TEXT(" (*.*)|*.*"), 0, Paths)
				&& Paths.Num() == 1)
			{
				ManualPath = FPaths::ConvertRelativePathToFull(Paths[0]);
				++Key.ConfigurationRevision; BeginCheck();
			}
		}
		else { Detail->SetText(LOCTEXT("TheFilePickerIsUnavailableInThisEditor03726c", "The file picker is unavailable in this editor.")); Wake.Request(); }
		return FReply::Handled();
	}
	void UpdateView()
	{
		const auto KeepAlive = SharedThis(this);
		const auto View = FormatNativeClientReadiness(Operation.GetSnapshot());
		const auto Recovery = RecoveryView();
		RecoveryText->SetText(Recovery.NextStep);
		RecoveryText->SetVisibility(Recovery.NextStep.IsEmpty() || (!Guidance.bGuided && View.bChecking) ? EVisibility::Collapsed : EVisibility::Visible);
		OfficialLabel->SetText(Recovery.ActionLabel);
#if WITH_ACCESSIBILITY
		OfficialButton->SetAccessibleBehavior(EAccessibleBehavior::Custom, Recovery.ActionLabel);
#endif
		OfficialButton->SetToolTipText(FText::FromString(Recovery.OfficialUrl));
		OfficialActions->SetVisibility(Recovery.bShowOfficialAction ? EVisibility::Visible : EVisibility::Collapsed);
		// Install/discover the app before presenting its project-connection action.
		const auto& Evidence = Operation.GetSnapshot();
		const bool MissingApp = !Guidance.bGuided && Evidence.Status == Readiness::EStatus::Complete && Evidence.Installation.State == Readiness::EFileEvidence::NotFound;
		ConnectContainer->SetVisibility(MissingApp ? EVisibility::Collapsed : EVisibility::Visible);
		const bool RetryCancelledCheck = !Guidance.bGuided && Evidence.Status == Readiness::EStatus::Cancelled;
		OfficialButton->SetButtonStyle((bProjectSetupAvailable && !MissingApp) || RetryCancelledCheck ? &FNativeChatDesign::Get().SecondaryButton : &FNativeChatDesign::Get().PrimaryButton);
		if (!Guidance.bGuided) Recheck->SetButtonStyle(RetryCancelledCheck ? &FNativeChatDesign::Get().PrimaryButton : &FNativeChatDesign::Get().SecondaryButton);
		HandoffText->SetText(Recovery.Handoff);
		const auto& Snapshot = Operation.GetSnapshot();
		if (ConnectPanel) SetNativeClientConnectAppLocated(ConnectPanel.ToSharedRef(),
			Snapshot.Status == Readiness::EStatus::Complete && Snapshot.Installation.State == Readiness::EFileEvidence::Found);
		if (DesktopChatPanel) SetNativeClaudeDesktopApp(DesktopChatPanel.ToSharedRef(),
			Snapshot.Key == Key && Snapshot.Status == Readiness::EStatus::Complete && Snapshot.Installation.State == Readiness::EFileEvidence::Found
				? Snapshot.Installation.ExecutablePath : FString(), Snapshot.Status == Readiness::EStatus::Checking);
		if (bStopped) return;
		// The separate interface row carries Desktop/Terminal; do not repeat it
		// in the app value and obscure even short family names at narrow widths.
		const TCHAR* Family = Key.Client == Readiness::EClient::Claude ? TEXT("Claude") : Key.Client == Readiness::EClient::Codex ? TEXT("Codex")
			: Key.Client == Readiness::EClient::Copilot ? TEXT("Copilot") : TEXT("Antigravity");
		ClientLabel->SetText(FText::FromString(Family));
		ClientLabel->SetToolTipText(NativeClientName(Key.Client, Key.Surface));
		SurfaceLabel->SetText((Key.Surface == Readiness::ESurface::Desktop ? LOCTEXT("Desktop532c67", "Desktop") : LOCTEXT("Terminala1f52c", "Terminal")));
		SurfaceLabel->SetToolTipText((Key.Surface == Readiness::ESurface::Desktop ? (Key.Client == Readiness::EClient::Claude ? LOCTEXT("DesktopChat7fb87c", "Desktop Chat") : LOCTEXT("DesktopAppf7a44c", "Desktop app")) : LOCTEXT("CommandLinef6fe35", "Command line")));
		const bool GuidedFound = Guidance.bGuided && Snapshot.Key == Key && Snapshot.Status == Readiness::EStatus::Complete && Snapshot.Installation.State == Readiness::EFileEvidence::Found;
		const FText ShortStatus = View.bChecking ? LOCTEXT("Client4897c51f56", "Checking app...")
			: Snapshot.Status == Readiness::EStatus::Complete && Snapshot.Installation.State == Readiness::EFileEvidence::Found ? LOCTEXT("Client748e5acdc2", "App file found")
			: Snapshot.Status == Readiness::EStatus::Complete && Snapshot.Installation.State == Readiness::EFileEvidence::NotFound ? LOCTEXT("Clientbac443802c", "App not found")
			: Snapshot.Status == Readiness::EStatus::Cancelled ? LOCTEXT("Client925af8c6f4", "Check cancelled") : LOCTEXT("Client96a88d81f1", "Setup needs attention");
		Status->SetText(Guidance.bGuided ? (GuidedFound ? FText::Format(LOCTEXT("AppFound", "{App} found"), FFormatNamedArguments{{TEXT("App"), NativeClientName(Key.Client, Key.Surface)}}) : View.Status) : ShortStatus);
		Status->SetToolTipText(View.Status);
		Detail->SetText(View.Detail);
		if (Guidance.bGuided)
		{
			// App presence is supporting evidence, not authentication or tool proof.
			// The page already explains account access; retain full evidence in details.
			Status->SetFont(GuidedFound ? FNativeChatDesign::Get().HelperFont : FNativeChatDesign::Get().LabelFont);
			Detail->SetVisibility(GuidedFound || View.bChecking ? EVisibility::Collapsed : EVisibility::Visible);
		}
		if (!Guidance.bGuided)
		{
			Detail->SetVisibility(View.bChecking ? EVisibility::Collapsed : EVisibility::Visible);
			Version->SetVisibility(View.bChecking ? EVisibility::Collapsed : EVisibility::Visible);
		}
		Version->SetText(View.Version);
		File->SetText((View.File.IsEmpty() ? LOCTEXT("NoAppFileHasBeenConfirmed815e29", "No app file has been confirmed.") : FText::FromString(View.File)));
		Account->SetText(View.Account); Connection->SetText(View.Connection);
		Recheck->SetEnabled(!View.bChecking);
		// Recheck and Cancel share a stable overlay footprint in standalone settings.
		if (!Guidance.bGuided) Recheck->SetVisibility(View.bChecking ? EVisibility::Hidden : EVisibility::Visible);
		CancelButton->SetVisibility(View.bChecking ? EVisibility::Visible : (Guidance.bGuided ? EVisibility::Collapsed : EVisibility::Hidden));
		Wake.Request();
		const auto Callback = Guidance.ReadinessChanged; if (Callback && Guidance.IsCurrent.Get()) Callback(Operation.GetSnapshot());
	}
	TSharedRef<SWidget> ClientMenu()
	{
		FMenuBuilder Menu(true, nullptr);
		for (const Readiness::EClient Client : {Readiness::EClient::Claude, Readiness::EClient::Codex, Readiness::EClient::Copilot, Readiness::EClient::Antigravity})
			Menu.AddMenuEntry(FUIAction(FExecuteAction::CreateSP(this, &SNativeClientConnectionsSettings::Select, Client, Key.Surface)),
				SNew(SBox).WidthOverride(248)[MakeNativeDesignOptionCopy(NativeClientName(Client, Key.Surface),
					ClientChoiceDescription(Client, Key.Surface), ConnectionClientIcon(Client))]);
		return Menu.MakeWidget();
	}
	TSharedRef<SWidget> SurfaceMenu()
	{
		FMenuBuilder Menu(true, nullptr);
		for (const Readiness::ESurface Surface : {Readiness::ESurface::Desktop, Readiness::ESurface::CLI})
			Menu.AddMenuEntry(FUIAction(FExecuteAction::CreateSP(this, &SNativeClientConnectionsSettings::Select, Key.Client, Surface)),
				SNew(SBox).WidthOverride(248)[MakeNativeDesignOptionCopy(
					(Surface == Readiness::ESurface::Desktop ? (Key.Client == Readiness::EClient::Claude ? LOCTEXT("DesktopChat7fb87c", "Desktop Chat") : LOCTEXT("DesktopAppf7a44c", "Desktop app")) : LOCTEXT("CommandLinef6fe35", "Command line")),
					(Surface == Readiness::ESurface::Desktop ? LOCTEXT("ChatInYourAppWindow45643e", "Chat in your app window") : LOCTEXT("ChatInYourTerminal0df021", "Chat in your terminal")),
					NativeDesignIconBrush(Surface == Readiness::ESurface::Desktop ? ENativeDesignIcon::Desktop : ENativeDesignIcon::Terminal))]);
		return Menu.MakeWidget();
	}
	FNativeClientGuidance Guidance;
	NeoStackClientReadiness::FKey Key;
	FString ManualPath;
	Readiness::FOperation Operation;
	FSimpleDelegate UseNativeChat;
	bool bStopped = false;
	bool bProjectSetupAvailable = false;
	FTSTicker::FDelegateHandle Ticker;
	FNativeSettingsWake Wake{*this};
	TSharedPtr<STextBlock> ClientLabel, SurfaceLabel, Status, Detail, Version, File, Account, Connection;
	TSharedPtr<SButton> Recheck, CancelButton;
	TSharedPtr<SBox> ConnectContainer, ChildDetails;
	TSharedPtr<SWidget> ConnectPanel, DesktopChatPanel;
	TSharedPtr<SComboButton> ClientPicker;
	TSharedPtr<SBox> Chooser;
	TSharedPtr<SVerticalBox> OfficialActions;
	TSharedPtr<SButton> OfficialButton;
	TSharedPtr<STextBlock> RecoveryText, OfficialLabel, HandoffText;
#if WITH_DEV_AUTOMATION_TESTS
	TOptional<FNativeClientConnectionsFixture> Fixture;
#endif
};

TSharedRef<SWidget> BuildNativeClientConnectionsSettings(FSimpleDelegate UseNativeChat, FNativeClientGuidance Guidance)
{
	return SNew(SNativeClientConnectionsSettings).UseNativeChat(MoveTemp(UseNativeChat)).Guidance(MoveTemp(Guidance)).Tag("NativeSettings.Client.Connections");
}
TSharedRef<SWidget> BuildNativeGuidedClientConnection(const NeoStackClientReadiness::FKey& Key, FNativeClientGuidance Guidance)
{
	Guidance.bGuided = true;
	return SNew(SNativeClientConnectionsSettings).InitialKey(Key).Guidance(MoveTemp(Guidance)).Tag("NativeSettings.Client.Guided");
}
void ShutdownNativeClientConnections(const TSharedRef<SWidget>& Panel)
{ StaticCastSharedRef<SNativeClientConnectionsSettings>(Panel)->Shutdown(); }
#if WITH_DEV_AUTOMATION_TESTS
TSharedRef<SWidget> BuildNativeClientConnectionsForTest(FNativeClientConnectionsFixture Fixture, FNativeClientGuidance Guidance)
{
	return SNew(SNativeClientConnectionsSettings).Fixture(MoveTemp(Fixture)).Guidance(MoveTemp(Guidance)).Tag("NativeSettings.Client.Connections");
}
void SelectNativeClientForTest(const TSharedRef<SWidget>& Panel, Readiness::EClient Client, Readiness::ESurface Surface)
{ StaticCastSharedRef<SNativeClientConnectionsSettings>(Panel)->Select(Client, Surface); }
void CancelNativeClientCheckForTest(const TSharedRef<SWidget>& Panel)
{ StaticCastSharedRef<SNativeClientConnectionsSettings>(Panel)->CancelCheck(); }
bool PollNativeClientCheckForTest(const TSharedRef<SWidget>& Panel)
{ return StaticCastSharedRef<SNativeClientConnectionsSettings>(Panel)->PollOnce(); }
bool NativeClientCheckPendingForTest(const TSharedRef<SWidget>& Panel)
{ return StaticCastSharedRef<SNativeClientConnectionsSettings>(Panel)->IsPending(); }
void ShutdownNativeClientConnectionsForTest(const TSharedRef<SWidget>& Panel)
{ StaticCastSharedRef<SNativeClientConnectionsSettings>(Panel)->Shutdown(); }
#endif
}

#undef LOCTEXT_NAMESPACE
