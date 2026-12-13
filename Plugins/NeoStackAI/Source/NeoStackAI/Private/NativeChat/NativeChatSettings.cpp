// Copyright 2026 Betide Studio. All Rights Reserved.
#include "NativeChat/NativeChatSettings.h"
#include "NativeChat/NativeChatSetupIntent.h"
#include "Widgets/SWindow.h"
#include "NativeChat/NativeChatStyle.h"
#include "NativeChat/NativeChatDesign.h"
#include "NativeChat/NativeChatTutorials.h"
#include "NativeChat/NativeChatProviderSettings.h"
#include "NativeChat/NativeChatMaintenanceSettings.h"
#include "NativeChat/NativeChatAccountSettings.h"
#include "NativeChat/NativeChatPreferencesSettings.h"
#include "NativeChat/NativeChatNotificationSettings.h"
#include "NativeChat/NativeChatMCPSettings.h"
#include "NativeChat/NativeChatOnboardingPersistence.h"
#include "NativeChat/NativeChatAgentExecutionSettings.h"
#include "NativeChat/NativeChatAgentSetupSettings.h"
#include "NativeChat/NativeChatIndexingSettings.h"
#include "UserPreferencesSubsystem.h"
#include "Widgets/Layout/SBorder.h"
#include "NativeChat/NativeSettingsWake.h"
#include "ACPRegistryClient.h"
#include "ACPSettings.h"
#include "AgentRuntime/RegistryAgentSetup.h"
#include "AgentRuntime/RuntimeHostSessionBridge.h"
#include "Containers/Ticker.h"
#include "NeoStackAIModule.h"
#include "NativeChat/NativePluginSettings.h"
#include "Modules/ModuleManager.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SSearchBox.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/Views/SListView.h"

#define LOCTEXT_NAMESPACE "NeoStackNativeSettings"
namespace NeoStackNativeChat
{
namespace
{
FText BoundAgentStatus(const FString& Text, bool bDetails = false)
{
	const int32 Limit = bDetails ? 1800 : 200;
	FString Result = Text.Left(Limit);
	if (!Result.IsEmpty() && uint32(Result[Result.Len()-1]) >= 0xd800 && uint32(Result[Result.Len()-1]) <= 0xdbff) Result.LeftChopInline(1);
	if (!bDetails) for (TCHAR& Character : Result) if (FChar::IsWhitespace(Character)) Character = TEXT(' ');
	const FText Content = FText::FromString(Result);
	if (Text.Len() <= Limit) return Content;
	return FText::Format(bDetails ? LOCTEXT("DetailsTruncated", "{Details}\n[Details truncated]") : LOCTEXT("StatusTruncated", "{Details}…"), FFormatNamedArguments{{TEXT("Details"), Content}});
}
void SetAgentStatus(const TSharedPtr<STextBlock>& Widget, const FText& Text)
{
	Widget->SetText(Text);
	Widget->SetToolTipText(Text);
}
}
FText NativeAgentUpdateSummary(const TSharedPtr<FJsonObject>& Status, bool bDetails)
{
	if (!Status) return FText();
	FString Error, Installed, Latest; bool Checking = false, Updating = false, Restart = false;
	Status->TryGetStringField(TEXT("error"), Error); Status->TryGetStringField(TEXT("installedVersion"), Installed);
	Status->TryGetStringField(TEXT("latestVersion"), Latest); Status->TryGetBoolField(TEXT("checking"), Checking);
	Status->TryGetBoolField(TEXT("updating"), Updating); Status->TryGetBoolField(TEXT("restartRecommended"), Restart);
    // Bound untrusted arguments before formatting, retaining the translated
    // template and truncation notice as live FText histories.
    const auto Value = [bDetails](const FString& Input)
    {
        const int32 Limit = bDetails ? 1800 : 160;
        FString Copy = Input.Left(Limit);
        if (!bDetails) for (TCHAR& Character : Copy) if (FChar::IsWhitespace(Character)) Character = TEXT(' ');
        const FText Text = FText::FromString(Copy);
        return Input.Len() <= Limit ? Text : FText::Format(bDetails
            ? LOCTEXT("TruncatedUpdateDetail", "{Value}\n[Details truncated]")
            : LOCTEXT("TruncatedUpdateValue", "{Value}..."), FFormatNamedArguments{{TEXT("Value"), Text}});
    };
    if (!Error.IsEmpty()) return FText::Format(LOCTEXT("AgentUpdateFailed", "Update failed: {Error}"), FFormatNamedArguments{{TEXT("Error"), Value(Error)}});
    if (Updating) return Latest.IsEmpty() ? LOCTEXT("AgentDownloading", "Downloading and verifying...") : FText::Format(LOCTEXT("AgentDownloadingVersion", "Downloading and verifying v{Version}..."), FFormatNamedArguments{{TEXT("Version"), Value(Latest)}});
    if (Checking) return LOCTEXT("AgentCheckingUpdates", "Checking for updates...");
    if (Installed.IsEmpty()) return LOCTEXT("AgentDownloadPending", "Enabled; download pending until first chat.");
    return FText::Format(Restart ? LOCTEXT("InstalledAgentNeedsChat", "Installed v{Version} · Open a new chat for the updated version.") : LOCTEXT("InstalledAgentVersion", "Installed v{Version}"), FFormatNamedArguments{{TEXT("Version"), Value(Installed)}});
}
struct FSetupAgent { FString Id, Name; FText Description, UpdateText, UpdateDetail; bool bLaunchable = false, bEnabled = false; };
class SNativeAgentSettings : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SNativeAgentSettings) : _InstructionPreferences(nullptr) {}
		SLATE_ARGUMENT(TSharedPtr<FNativeAgentInstructionDraft>, InstructionDraft)
		SLATE_ARGUMENT(UUserPreferencesSubsystem*, InstructionPreferences)
		SLATE_ARGUMENT(TFunction<void(FName)>, NavigateSection)
	SLATE_END_ARGS()
	void Construct(const FArguments& Args)
	{
		InstructionDraft = Args._InstructionDraft;
		InstructionPreferences = Args._InstructionPreferences;
		NavigateSection = Args._NavigateSection;
		const auto& Style = FNativeChatStyle::Get();
		ChildSlot[SNew(SBorder).BorderImage(&Style.Panel).Padding(12)[SAssignNew(Content, SBox)]];
		Overview = SNew(SVerticalBox)
		+ SVerticalBox::Slot().AutoHeight().Padding(0,0,0,4)[SNew(STextBlock).Text(LOCTEXT("Agents", "Available agents")).Font(Style.StrongFont)]
		+ SVerticalBox::Slot().AutoHeight()[SNew(STextBlock).AutoWrapText(true).Font(Style.LabelFont)
			.Text(LOCTEXT("SetupHint", "Enable an agent to use it in New chat. Setup runs on its first chat; CLI agents use their existing provider login."))]
		+ SVerticalBox::Slot().AutoHeight().Padding(0,6)
		[SNew(SHorizontalBox)
		+ SHorizontalBox::Slot().FillWidth(1)[SNew(SSearchBox).OnTextChanged_Lambda([this](const FText& Text) { Search = Text.ToString(); RefreshAgents(); })]
		+ SHorizontalBox::Slot().AutoWidth().Padding(4,0)[SNew(SButton).Text(LOCTEXT("Refresh", "Refresh catalog"))
			.IsEnabled_Lambda([] { return !FACPRegistryClient::Get().IsFetching(); })
			.OnClicked_Lambda([this] { FACPRegistryClient::Get().RefreshAsync(); RefreshAgents(); return FReply::Handled(); })]]
		+ SVerticalBox::Slot().AutoHeight()[SAssignNew(RegistryStatus, STextBlock).OverflowPolicy(ETextOverflowPolicy::Ellipsis).Font(Style.LabelFont)]
		+ SVerticalBox::Slot().FillHeight(1).Padding(0,8,0,0)
			[SAssignNew(List, SListView<TSharedPtr<FSetupAgent>>).Tag("NativeSettings.Agents.List").ListItemsSource(&Agents).SelectionMode(ESelectionMode::None)
			.ListViewStyle(&Style.HistoryList)
			.OnGenerateRow(this, &SNativeAgentSettings::GenerateAgent)]
		+ SVerticalBox::Slot().AutoHeight().Padding(0,8)[SAssignNew(ActionStatus, STextBlock).Tag("NativeSettings.Agents.Status").OverflowPolicy(ETextOverflowPolicy::Ellipsis).Font(Style.LabelFont)]
		+ SVerticalBox::Slot().AutoHeight()[SNew(SHorizontalBox)
		+ SHorizontalBox::Slot().FillWidth(1)[SNew(SButton).Tag("NativeSettings.Agents.Execution").Text(LOCTEXT("Execution", "Execution settings"))
			.OnClicked_Lambda([this] { OpenExecution(); return FReply::Handled(); })]
		+ SHorizontalBox::Slot().AutoWidth().Padding(6,0,0,0)[SNew(SButton).Tag("NativeSettings.Agents.CheckUpdates").Text(LOCTEXT("CheckUpdates", "Check for updates"))
			.IsEnabled_Lambda([this] { return !UpdateTicker.IsValid(); })
			.OnClicked_Lambda([this] { CheckUpdates(); return FReply::Handled(); })]]
		+ SVerticalBox::Slot().AutoHeight().Padding(0,6,0,0)
		[SNew(SButton).Tag("NativeSettings.Agents.Setup").Text(LOCTEXT("SetupDiagnostics", "Setup & diagnostics"))
			.OnClicked_Lambda([this] { OpenSetup(); return FReply::Handled(); })];
		StaticCastSharedRef<SVerticalBox>(Overview.ToSharedRef())->AddSlot().AutoHeight().Padding(0,6,0,0)
		[SNew(SButton).Tag("NativeSettings.Agents.Custom").Text(LOCTEXT("CustomAdapters", "Custom adapters & advanced settings"))
			.OnClicked_Lambda([this] { if (NavigateSection) NavigateSection("Advanced"); return FReply::Handled(); })];
		Content->SetContent(Overview.ToSharedRef());
		RegistryHandle = FACPRegistryClient::Get().OnRegistryRefreshed.AddSP(this, &SNativeAgentSettings::RefreshAgents);
		FailureHandle = FACPRegistryClient::Get().OnFetchFailed.AddSP(this, &SNativeAgentSettings::RegistryFailed);
		RefreshAgents();
		// Merely opening settings reads cached state; it does not start a
		// provider, refresh authentication or probe/download managed agents.
		if (RefreshUpdates() || FRuntimeHostSessionBridge::Get().AreAgentUpdatesPending()) BeginPolling();
	}
	~SNativeAgentSettings()
	{
		if (Setup) ShutdownNativeAgentSetupSettings(Setup.ToSharedRef());
		Wake.Stop();
		if (UpdateTicker.IsValid()) FTSTicker::GetCoreTicker().RemoveTicker(UpdateTicker);
		FACPRegistryClient::Get().OnRegistryRefreshed.Remove(RegistryHandle);
		FACPRegistryClient::Get().OnFetchFailed.Remove(FailureHandle);
	}
	void RouteTargetSetup(FNativeAgentSetupTarget Target, TFunction<bool()> IsCurrent)
	{ OpenSetup(MoveTemp(Target), MoveTemp(IsCurrent)); }
private:
	void OpenSetup(FNativeAgentSetupTarget Target = {}, TFunction<bool()> IsCurrent = {})
	{
		if (Setup) ShutdownNativeAgentSetupSettings(Setup.ToSharedRef());
		TWeakPtr<SNativeAgentSettings> Weak = SharedThis(this);
		Setup = BuildNativeAgentSetupSettings(FSimpleDelegate::CreateLambda([Weak]
		{
			if (auto Self = Weak.Pin())
			{
				Self->Content->SetContent(Self->Overview.ToSharedRef()); Self->Setup.Reset(); Self->Wake.Request();
			}
		}), NavigateSection, MoveTemp(Target), MoveTemp(IsCurrent));
		Content->SetContent(Setup.ToSharedRef()); Wake.Request();
	}
	void OpenExecution()
	{
		if (!Execution)
		{
			TWeakPtr<SNativeAgentSettings> Weak = SharedThis(this);
			Execution = BuildNativeAgentExecutionSettings(FSimpleDelegate::CreateLambda([Weak]
			{ if (auto Self = Weak.Pin()) { Self->Content->SetContent(Self->Overview.ToSharedRef()); Self->Wake.Request(); } }),
				InstructionPreferences.Get(), FString(), InstructionDraft);
		}
		Content->SetContent(Execution.ToSharedRef()); Wake.Request();
	}
	void CheckUpdates()
	{
		FString Error;
		if (!FRuntimeHostSessionBridge::Get().RequestAgentUpdates(true, &Error))
		{ SetAgentStatus(ActionStatus, BoundAgentStatus(Error, true)); RefreshUpdates(); Wake.Request(); return; }
		SetAgentStatus(ActionStatus, LOCTEXT("UpdateQueued", "Update check queued for Claude and Codex. Existing chats keep their current version."));
		BeginPolling(); Wake.Request();
	}
	void BeginPolling()
	{
		if (UpdateTicker.IsValid()) return;
		UpdateDeadline = FPlatformTime::Seconds() + 180;
		UpdateTicker = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateSP(this, &SNativeAgentSettings::PollUpdates), 2.0f);
	}
	bool RefreshUpdates()
	{
		bool Busy = false, Changed = false;
		TMap<FString, FText> Summaries, Details; UpdateError = FText();
		for (const auto& Value : FRuntimeHostSessionBridge::Get().GetCachedAgentUpdates())
		{
			const auto Row = Value.IsValid() && Value->Type == EJson::Object ? Value->AsObject() : nullptr;
			FString Id, Error; bool Checking = false, Updating = false;
			if (!Row || !Row->TryGetStringField(TEXT("agentId"), Id)) continue;
			Row->TryGetBoolField(TEXT("checking"), Checking); Row->TryGetBoolField(TEXT("updating"), Updating);
			Row->TryGetStringField(TEXT("error"), Error);
			Busy |= Checking || Updating;
			if (!Error.IsEmpty() && UpdateError.IsEmpty()) UpdateError = BoundAgentStatus(Error, true);
			Summaries.Add(Id, NativeAgentUpdateSummary(Row));
			Details.Add(Id, NativeAgentUpdateSummary(Row, true));
		}
		for (const auto& Agent : Agents)
		{
			FText Text = Summaries.FindRef(Agent->Id);
			if (!Agent->UpdateText.EqualTo(Text)) { Agent->UpdateText = MoveTemp(Text); Changed = true; }
			FText Detail = Details.FindRef(Agent->Id);
			if (!Agent->UpdateDetail.EqualTo(Detail)) { Agent->UpdateDetail = MoveTemp(Detail); Changed = true; }
		}
		if (Changed) { List->RequestListRefresh(); Wake.Request(); }
		return Busy;
	}
	bool PollUpdates(float)
	{
		auto& Runtime = FRuntimeHostSessionBridge::Get();
		const bool Busy = RefreshUpdates();
		if (FPlatformTime::Seconds() >= UpdateDeadline)
		{ SetAgentStatus(ActionStatus, LOCTEXT("UpdateLong", "The runtime is still checking or downloading. Check again for current status.")); UpdateTicker.Reset(); Wake.Request(); return false; }
		if (!Runtime.AreAgentUpdatesPending() && !Busy)
		{ SetAgentStatus(ActionStatus, UpdateError.IsEmpty() ? LOCTEXT("UpdateRead", "Update status refreshed. New chats use the installed version.") : FText::Format(LOCTEXT("UpdateFailedDetail", "Update check failed: {Error}"), FFormatNamedArguments{{TEXT("Error"), UpdateError}})); UpdateTicker.Reset(); Wake.Request(); return false; }
		if (!Runtime.AreAgentUpdatesPending()) Runtime.RequestAgentUpdates(false);
		return true;
	}
	void RegistryFailed(const FString& Error) { Wake.Request(); SetAgentStatus(RegistryStatus, FText::Format(LOCTEXT("CatalogFailedDetail", "Catalog refresh failed: {Error}"), FFormatNamedArguments{{TEXT("Error"), BoundAgentStatus(Error, true)}})); }
	void RefreshAgents()
	{
		Wake.Request();
		TMap<FString, TSharedPtr<FSetupAgent>> Previous; for (const auto& Agent : Agents) Previous.Add(Agent->Id, Agent);
		Agents.Reset(); const auto& Registry = FACPRegistryClient::Get();
		for (const auto& Agent : Registry.GetAgents())
		{
			if (!Search.IsEmpty() && !Agent.Name.Contains(Search) && !Agent.Id.Contains(Search)) continue;
			auto Row = Previous.FindRef(Agent.Id); if (!Row) Row = MakeShared<FSetupAgent>(); Row->Id = Agent.Id; Row->Name = Agent.Name; Row->Description = FText::FromString(Agent.Description.Left(2048));
			Row->bLaunchable = NeoStackAgentSetup::IsRegistryAgentLaunchable(Agent.Id, &Agent, FACPRegistryClient::GetCurrentPlatformKey()); Agents.Add(Row);
		}
		// Keep persisted selections removable even when a catalog fetch fails or
		// an entry disappears. Never confuse absence from today's catalog with removal.
		if (const UACPSettings* Settings = UACPSettings::Get())
		{
			for (const FString& Id : Settings->InstalledAgentIds)
			{
				if (Registry.FindAgent(Id) || (!Search.IsEmpty() && !Id.Contains(Search))) continue;
				auto Row = MakeShared<FSetupAgent>(); Row->Id = Id; Row->Name = Id;
				Row->Description = LOCTEXT("SavedAgentWithoutCatalog", "Saved selection; catalog details are unavailable.");
				Row->bLaunchable = NeoStackAgentSetup::IsRegistryAgentLaunchable(Id, nullptr, FACPRegistryClient::GetCurrentPlatformKey()); Agents.Add(Row);
			}
		}
		SetAgentStatus(RegistryStatus, Registry.IsFetching() ? LOCTEXT("Loading", "Refreshing catalog...") : !Registry.IsLoaded() ? LOCTEXT("Unloaded", "Catalog not loaded. Refresh the catalog to browse agents.") : Agents.IsEmpty() ? LOCTEXT("Empty", "No matching agents.") : FText::GetEmpty());
		const auto* Settings = UACPSettings::Get();
		for (const auto& Agent : Agents) Agent->bEnabled = Settings && Settings->InstalledAgentIds.Contains(Agent->Id);
		List->RequestListRefresh();
		RefreshUpdates();
	}
	TSharedRef<ITableRow> GenerateAgent(TSharedPtr<FSetupAgent> Agent, const TSharedRef<STableViewBase>& Owner)
	{
		return SNew(STableRow<TSharedPtr<FSetupAgent>>, Owner).Padding(FMargin(2,4))
		[SNew(SHorizontalBox)
		+ SHorizontalBox::Slot().FillWidth(1).VAlign(VAlign_Center)[SNew(SVerticalBox)
			+ SVerticalBox::Slot().AutoHeight()[SNew(STextBlock).Text(FText::FromString(Agent->Name))
			.Font(FNativeChatStyle::Get().BodyFont).OverflowPolicy(ETextOverflowPolicy::Ellipsis).ToolTipText(Agent->Description)]
			+ SVerticalBox::Slot().AutoHeight().Padding(0,3,6,0)[SNew(STextBlock).Font(FNativeChatStyle::Get().LabelFont).OverflowPolicy(ETextOverflowPolicy::Ellipsis)
				.Text_Lambda([Agent] { return Agent->UpdateText; })
				.ToolTipText_Lambda([Agent] { return Agent->UpdateDetail; })
				.Visibility_Lambda([Agent] { return Agent->bEnabled && !Agent->UpdateText.IsEmpty() ? EVisibility::Visible : EVisibility::Collapsed; })]]
		+ SHorizontalBox::Slot().AutoWidth()[SNew(SButton).IsEnabled_Lambda([Agent] { return Agent->bEnabled || Agent->bLaunchable; })
			.Text_Lambda([Agent] { return Agent->bEnabled ? LOCTEXT("Remove", "Remove") : Agent->bLaunchable ? LOCTEXT("Enable", "Enable") : LOCTEXT("Unsupported", "Unsupported"); })
			.ToolTipText(Agent->bLaunchable ? FText::GetEmpty() : LOCTEXT("NoDistribution", "No supported npx package or binary for this platform."))
			.OnClicked_Lambda([this, Agent] { FString Error; const bool Ok = NeoStackAgentSetup::SetRegistryAgentEnabled(Agent->Id, !Agent->bEnabled, Error);
				SetAgentStatus(ActionStatus, Ok ? LOCTEXT("Saved", "Selection saved; runtime refresh queued for new sessions.") : BoundAgentStatus(Error, true));
				RefreshAgents(); return FReply::Handled(); })]];
	}
	FString Search;
	TSharedPtr<FNativeAgentInstructionDraft> InstructionDraft;
	TWeakObjectPtr<UUserPreferencesSubsystem> InstructionPreferences;
	FNativeSettingsWake Wake{*this};
	TArray<TSharedPtr<FSetupAgent>> Agents;
	TSharedPtr<SListView<TSharedPtr<FSetupAgent>>> List;
	TSharedPtr<STextBlock> RegistryStatus, ActionStatus;
	FDelegateHandle RegistryHandle, FailureHandle;
	TSharedPtr<SBox> Content; TSharedPtr<SWidget> Overview, Execution, Setup;
	TFunction<void(FName)> NavigateSection;
	FTSTicker::FDelegateHandle UpdateTicker; double UpdateDeadline = 0; FText UpdateError;
};
// Only the current section is constructed. Leaving a section releases its
// subscriptions, cancels its owned reads and clears unsaved secret inputs.
// The shell retains only the nonsecret instruction draft, never hidden pages.
struct FNativeSettingsSection
{
	FName Id;
	FText Label;
	ENativeDesignIcon Icon = ENativeDesignIcon::None;
	TFunction<TSharedRef<SWidget>()> Build;
};
class SNativeChatSettings : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SNativeChatSettings) : _PersistOnboarding(false), _InstructionPreferences(nullptr), _ObserveSetupState(true) {}
		SLATE_ARGUMENT(bool, PersistOnboarding)
		SLATE_ARGUMENT(FOnNativeOnboardingAgent, AccountActionForTest)
		SLATE_ARGUMENT(TSharedPtr<FNativeAgentInstructionDraft>, InstructionDraft)
		SLATE_ARGUMENT(UUserPreferencesSubsystem*, InstructionPreferences)
		SLATE_ARGUMENT(FName, InitialSection)
		SLATE_ARGUMENT(TSharedPtr<FNativeChatSetupIntent>, SetupIntent)
		SLATE_ARGUMENT(bool, ObserveSetupState)
		SLATE_ARGUMENT(TFunction<TSharedRef<SWidget>(FName)>, PageBuilderOverride)
		SLATE_ARGUMENT(TFunction<TSharedRef<SWidget>(const FNativeAgentSetupTarget&, TFunction<bool()>)>, AgentSetupBuilderOverride)
	SLATE_END_ARGS()
	void Construct(const FArguments& Args)
	{
		bObserveSetupState = Args._ObserveSetupState; AgentSetupBuilderOverride = Args._AgentSetupBuilderOverride;
		InstructionDraft = Args._InstructionDraft ? Args._InstructionDraft : MakeShared<FNativeAgentInstructionDraft>();
		const auto& Style = FNativeChatStyle::Get();
		const auto& Design = FNativeChatDesign::Get();
		auto Add = [this, Override=Args._PageBuilderOverride](FName Id, FText Label, ENativeDesignIcon Icon, TFunction<TSharedRef<SWidget>()> Build)
		{
			auto Section=MakeShared<FNativeSettingsSection>(); Section->Id=Id;
			Section->Icon = Icon;
			Section->Label=MoveTemp(Label); Section->Build=Override ? TFunction<TSharedRef<SWidget>()>([Override, Id] { return Override(Id); }) : MoveTemp(Build); Sections.Add(Section);
		};
		Add("Account", LOCTEXT("AccountSection", "Account & usage"), ENativeDesignIcon::Person, [] { return BuildNativeAccountSettings(); });
		Add("Preferences", LOCTEXT("PreferencesSection", "Preferences"), ENativeDesignIcon::Settings, [this] { const auto Page = BuildNativePreferencesSettings(); PreferencesPage = Page; return Page; });
		Add("Privacy", LOCTEXT("PrivacySection", "Privacy"), ENativeDesignIcon::Person, [] { return BuildNativePluginSettings("Privacy"); });
		Add("Notifications", LOCTEXT("NotificationsSection", "Notifications"), ENativeDesignIcon::Bell, [] { return BuildNativeNotificationSettings(); });
		Add("Providers", LOCTEXT("ProviderSection", "Providers"), ENativeDesignIcon::Globe, []
		{
			return SNew(SScrollBox).ScrollWhenFocusChanges(EScrollWhenFocusChanges::InstantScroll)
				+ SScrollBox::Slot()[BuildNativeChatProviderSettings()];
		});
		Add("Agents", LOCTEXT("AgentsSection", "Agents"), ENativeDesignIcon::Sparkles, [this, Draft = InstructionDraft, Preferences = TWeakObjectPtr<UUserPreferencesSubsystem>(Args._InstructionPreferences)]
		{
			TWeakPtr<SNativeChatSettings> Weak = SharedThis(this);
			const auto Page = SNew(SNativeAgentSettings).InstructionDraft(Draft).InstructionPreferences(Preferences.Get())
				.NavigateSection([Weak](FName Section) { if (auto Self = Weak.Pin()) Self->SelectSection(Section); });
			AgentsPage = Page; return Page;
		});
		Add("MCP", LOCTEXT("MCPSection", "Connect apps"), ENativeDesignIcon::Connect, [this, Persist = Args._PersistOnboarding, AccountTest = Args._AccountActionForTest]
		{
			const TWeakPtr<SNativeChatSettings> Weak = SharedThis(this);
#if WITH_DEV_AUTOMATION_TESTS
			if (AccountTest.IsBound())
			{ const auto Page=BuildNativeMCPSettingsForTest({},AccountTest); ConnectionsPage=Page; return Page; }
#endif
			const auto Page = BuildNativeMCPSettings(FSimpleDelegate::CreateLambda([Weak]
			{ if (auto Self = Weak.Pin()) Self->SelectSection("Agents"); }), Persist ? TSharedPtr<FNativeOnboardingJourney>(OpenPersistentNativeOnboardingJourney()) : nullptr,
				FSimpleDelegate::CreateLambda([Weak] { if (auto Self = Weak.Pin()) Self->SelectSection("Skills"); }),
				FSimpleDelegate::CreateLambda([Weak] { if (auto Self = Weak.Pin()) Self->SelectSection("About"); }));
			ConnectionsPage = Page; return Page;
		});
		const auto IndexingDraft = MakeShared<FNativeIndexingDraft>();
		Add("Indexing", LOCTEXT("IndexingSection", "Project indexing"), ENativeDesignIcon::Search, [IndexingDraft] { return BuildNativeIndexingSettings(nullptr, IndexingDraft); });
		Add("Skills", LOCTEXT("SkillsSection", "Skills"), ENativeDesignIcon::Book, [] { return BuildNativeSkillsSettings(); });
		Add("Integrations", LOCTEXT("IntegrationsSection", "Integrations"), ENativeDesignIcon::Puzzle, [] { return BuildNativeIntegrationsSettings(); });
		Add("Crashes", LOCTEXT("CrashesSection", "Crash history"), ENativeDesignIcon::Warning, [] { return BuildNativeCrashesSettings(); });
		Add("About", LOCTEXT("AboutSection", "About & updates"), ENativeDesignIcon::Info, []
		{
			return SNew(SVerticalBox) + SVerticalBox::Slot().AutoHeight().Padding(0,0,0,12)[BuildNativeAboutSettings()]
				+ SVerticalBox::Slot().FillHeight(1)[BuildNativePluginSettings("Updates")];
		});
		Add("Help", LOCTEXT("HelpSection", "Help & tutorials"), ENativeDesignIcon::Help, [this]
		{
			const TWeakPtr<SNativeChatSettings> Weak = SharedThis(this);
			const auto Page = BuildNativeTutorialHelp(TAttribute<bool>::CreateLambda([Weak]
			{ const auto Self = Weak.Pin(); return Self && Self->Current == TEXT("Help"); }));
			HelpPage = Page;
			return SNew(SScrollBox).ScrollWhenFocusChanges(EScrollWhenFocusChanges::InstantScroll)
				+ SScrollBox::Slot()[Page];
		});
		Add("Advanced", LOCTEXT("AdvancedSection", "Advanced"), ENativeDesignIcon::Settings, [] { return BuildNativePluginSettings("Advanced"); });
		const auto Responsive = MakeShared<FNativeDesignResponsiveState>();
		const auto Frame = SNew(SBorder).BorderImage(&Style.Panel).Padding(0)
		[SNew(SHorizontalBox)
		+ SHorizontalBox::Slot().AutoWidth()
		[SNew(SBox).WidthOverride_Lambda([Responsive] { return Responsive->bCompact ? 56.f : 176.f; })
		[SNew(SBorder).BorderImage(&Style.Sidebar).Padding(FMargin(10,16))
		[SNew(SVerticalBox)
		+ SVerticalBox::Slot().AutoHeight().Padding(TAttribute<FMargin>::CreateLambda([Responsive] { return Responsive->bCompact ? FMargin(0) : FMargin(8,4,8,18); }))
		[SNew(STextBlock).Visibility_Lambda([Responsive] { return Responsive->bCompact ? EVisibility::Collapsed : EVisibility::Visible; }).Text(LOCTEXT("SettingsTitle", "Settings")).Font(Design.SectionFont).ColorAndOpacity(Design.Text)]
		+ SVerticalBox::Slot().FillHeight(1)
		[SAssignNew(Navigation,SListView<TSharedPtr<FNativeSettingsSection>>).Tag("NativeSettings.Navigation").ListItemsSource(&Sections)
			.ListViewStyle(&Style.HistoryList).SelectionMode(ESelectionMode::Single)
			.OnGenerateRow_Lambda([Responsive](TSharedPtr<FNativeSettingsSection> Section,const TSharedRef<STableViewBase>& Owner)
			{
				const auto& RowDesign = FNativeChatDesign::Get();
				return SNew(STableRow<TSharedPtr<FNativeSettingsSection>>,Owner).Padding(FMargin(8,7))
					.Style(&RowDesign.NavigationRow).ToolTipText(Section->Label)
					.Tag(FName(*(FString(TEXT("NativeSettings.Section."))+Section->Id.ToString())))
					[SNew(SHorizontalBox)
					+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(TAttribute<FMargin>::CreateLambda([Responsive] { return FMargin(0,0,Responsive->bCompact ? 0.f : 8.f,0); }))
					[SNew(SBox).WidthOverride(RowDesign.IconSize).HeightOverride(RowDesign.IconSize)
						[SNew(SImage).Image(NativeDesignIconBrush(Section->Icon)).ColorAndOpacity(FSlateColor::UseForeground())]]
					+ SHorizontalBox::Slot().FillWidth(1).VAlign(VAlign_Center)
					[SNew(STextBlock).Visibility_Lambda([Responsive] { return Responsive->bCompact ? EVisibility::Collapsed : EVisibility::Visible; }).Text(Section->Label).Font(RowDesign.BodyFont).ColorAndOpacity(FSlateColor::UseForeground()).AutoWrapText(true)]];
			})
			.OnSelectionChanged_Lambda([this](TSharedPtr<FNativeSettingsSection> Section,ESelectInfo::Type)
			{
				if (!Section || Current==Section->Id) return;
				RetirePage();
				Current=Section->Id; Body->SetContent(Section->Build());
			})]
		+ SVerticalBox::Slot().AutoHeight().Padding(8,4)
		[SAssignNew(NavigationStatus,STextBlock).Font(Design.HelperFont).ColorAndOpacity(Design.MutedText).AutoWrapText(true)]
		]]]
		+ SHorizontalBox::Slot().FillWidth(1).Padding(TAttribute<FMargin>::CreateLambda([Responsive] { return Responsive->bCompact ? FMargin(8,24) : FMargin(20,24); }))
		[SNew(SVerticalBox)
		+ SVerticalBox::Slot().AutoHeight().Padding(0,0,0,8)[SAssignNew(SetupBanner,SBox)
			.Visibility_Lambda([this] { return SetupIntent && SetupIntent->HasTarget() ? EVisibility::Visible : EVisibility::Collapsed; })]
		+ SVerticalBox::Slot().FillHeight(1)[SAssignNew(Body,SBox).Tag("NativeSettings.Body")]]
		];
		ChildSlot[MakeNativeDesignResponsiveViewport(Frame, Responsive)];
		if (Args._SetupIntent && Args._SetupIntent->HasTarget()) RouteSetup(Args._SetupIntent.ToSharedRef());
		else SelectSection(Args._InitialSection.IsNone() ? Sections[0]->Id : Args._InitialSection);
	}
	~SNativeChatSettings() override { RetirePage(); }
	void RetirePreferences() { if (const auto Page = PreferencesPage.Pin()) ShutdownNativePreferencesSettings(Page.ToSharedRef()); PreferencesPage.Reset(); }
	void RouteSetup(const TSharedRef<FNativeChatSetupIntent>& Intent)
	{
		if (SetupIntent != Intent || SetupSection != Intent->GetView().Section)
		{
			SetupIntent = Intent; SetupSection = Intent->GetView().Section;
			SetupBanner->SetContent(BuildNativeChatSetupBanner(Intent, bObserveSetupState));
		}
		// Selection of the current section is a no-op, preserving its unfinished provider draft.
		const auto View = Intent->GetView();
		SelectSection(View.Section);
		if (View.Section == TEXT("Agents"))
		{
			const uint64 Choice = Intent->GetGeneration();
			const TWeakPtr<FNativeChatSetupIntent> WeakIntent = Intent;
			auto IsCurrent = [WeakIntent, Choice]
			{ const auto Pending = WeakIntent.Pin(); return Pending && Pending->GetGeneration() == Choice && Pending->IsTargetCurrent(); };
			FNativeAgentSetupTarget Target{View.AgentName, View.RegistryId};
			if (AgentSetupBuilderOverride) Body->SetContent(AgentSetupBuilderOverride(Target, IsCurrent));
			else if (auto Page = AgentsPage.Pin()) Page->RouteTargetSetup(MoveTemp(Target), MoveTemp(IsCurrent));
		}
	}
	FName GetCurrentSection() const { return Current; }
	bool SelectSection(FName Id)
	{
		for (const auto& Section : Sections) if (Section->Id == Id) { Navigation->SetSelection(Section); return true; }
		return false;
	}
private:
	void RetirePage()
	{
		RetirePreferences();
		if (const auto Page = HelpPage.Pin()) Page->Shutdown();
		HelpPage.Reset();
		if (const auto Page = ConnectionsPage.Pin()) ShutdownNativeMCPSettings(Page.ToSharedRef());
		ConnectionsPage.Reset();
	}
	TSharedPtr<FNativeChatSetupIntent> SetupIntent;
	TWeakPtr<SNativeAgentSettings> AgentsPage;
	TWeakPtr<SNativeTutorialHelp> HelpPage;
	TWeakPtr<SWidget> ConnectionsPage, PreferencesPage;
	TFunction<TSharedRef<SWidget>(const FNativeAgentSetupTarget&, TFunction<bool()>)> AgentSetupBuilderOverride;
	TSharedPtr<SBox> SetupBanner;
	FName SetupSection;
	bool bObserveSetupState = true;
	TSharedPtr<FNativeAgentInstructionDraft> InstructionDraft;
	TArray<TSharedPtr<FNativeSettingsSection>> Sections;
	TSharedPtr<SListView<TSharedPtr<FNativeSettingsSection>>> Navigation;
	TSharedPtr<SBox> Body;
	TSharedPtr<STextBlock> NavigationStatus;
	FName Current;
};
TSharedRef<SWidget> BuildNativeChatSettings(TSharedPtr<FNativeChatSetupIntent> Intent, bool bPersistOnboarding)
{ return SNew(SNativeChatSettings).SetupIntent(Intent).PersistOnboarding(bPersistOnboarding); }
#if WITH_DEV_AUTOMATION_TESTS
TSharedRef<SWidget> BuildNativeAccountSettingsRouteForTest(FOnNativeOnboardingAgent Action)
{ return SNew(SNativeChatSettings).InitialSection("MCP").AccountActionForTest(MoveTemp(Action)); }
#endif
void RouteNativeChatSettingsSetup(const TSharedRef<SWidget>& Settings, const TSharedRef<FNativeChatSetupIntent>& Intent)
{
	StaticCastSharedRef<SNativeChatSettings>(Settings)->RouteSetup(Intent);
}

struct FNativeChatSettingsWindow::FWindowState
{
	TWeakPtr<SWindow> Window;
	TWeakPtr<SWidget> Shell;
	TWeakPtr<FNativeChatSetupIntent> Intent;
	uint64 IntentGeneration = 0;
	bool bSetup = false;
	bool bNativeShell = false;
};
TArray<TWeakPtr<FNativeChatSettingsWindow::FWindowState>>& FNativeChatSettingsWindow::WindowOwners()
{ static TArray<TWeakPtr<FWindowState>> Owners; return Owners; }
bool FNativeChatSettingsWindow::CloseOwningWindow(const TSharedRef<SWidget>& Source)
{
 if (!FSlateApplication::IsInitialized()) return false;
 const auto Window=FSlateApplication::Get().FindWidgetWindow(Source);
 if (!Window) return false;
 for (const auto& Weak:WindowOwners())
  if (const auto Owner=Weak.Pin()) if (Owner->Window.Pin()==Window)
  {
   // Native close dispatches the existing identity-checked ownership/cancellation
   // callback. Never close a containing editor or an unrelated popup.
   Window->RequestDestroyWindow(); return true;
  }
 return false;
}
FNativeChatSettingsWindow::FNativeChatSettingsWindow(FPresent InPresent, FBuildShell InBuild)
	: Present(MoveTemp(InPresent)), Build(MoveTemp(InBuild)), State(MakeShared<FWindowState>())
{ WindowOwners().RemoveAll([](const auto& Weak) { return !Weak.IsValid(); }); WindowOwners().Add(State); }
FNativeChatSettingsWindow::~FNativeChatSettingsWindow() { Close(); WindowOwners().RemoveAll([this](const auto& Weak) { return !Weak.IsValid() || Weak.Pin()==State; }); }
bool FNativeChatSettingsWindow::IsSetup() const { return State->bSetup; }
void FNativeChatSettingsWindow::Open(TSharedPtr<FNativeChatSetupIntent> Intent)
{
	TSharedPtr<SWindow> Existing = State->Window.Pin();
	const bool bNewWindow = !Existing;
	if (Existing)
	{
		if (Intent) if (const auto Content = State->Shell.Pin()) RouteNativeChatSettingsSetup(Content.ToSharedRef(), Intent.ToSharedRef());
	}
	else
	{
		const auto Content = Build ? Build(Intent) : BuildNativeChatSettings(Intent, true);
		Existing = SNew(SWindow).Title(LOCTEXT("SettingsWindow", "NeoStack settings")).ClientSize(FVector2D(800,640)).MinWidth(640).MinHeight(400)
			.SupportsMaximize(false).SupportsMinimize(false)[Content];
		State->Window = Existing; State->Shell = Content; State->bNativeShell = !Build;
	}
	if (Intent)
	{ State->Intent = Intent; State->IntentGeneration = Intent->GetGeneration(); State->bSetup = true; }
	Existing->SetOnWindowClosed(FOnWindowClosed::CreateLambda([Weak = TWeakPtr<FWindowState>(State)](const TSharedRef<SWindow>& Closing)
	{
		const auto Owner = Weak.Pin();
		if (!Owner || Owner->Window.Pin() != Closing) return;
		const auto Pending = Owner->Intent.Pin(); const uint64 Generation = Owner->IntentGeneration;
		// Native destruction is already underway. Forget ownership before notifying
		// the chat, whose cancel callback may call Close again.
		if (Owner->bNativeShell) if (const auto Shell = Owner->Shell.Pin()) StaticCastSharedRef<SNativeChatSettings>(Shell.ToSharedRef())->RetirePreferences();
		Owner->Window.Reset(); Owner->Shell.Reset(); Owner->Intent.Reset(); Owner->bSetup = false;
		if (Pending && Pending->GetGeneration() == Generation) Pending->Cancel();
	}));
	Present(Existing.ToSharedRef(), bNewWindow);
}
void FNativeChatSettingsWindow::OpenSection(FName Section)
{
	Open();
	if (const auto Content = State->Shell.Pin()) StaticCastSharedRef<SNativeChatSettings>(Content.ToSharedRef())->SelectSection(Section);
}
void FNativeChatSettingsWindow::Close()
{
	const auto Existing = State->Window.Pin();
	if (State->bNativeShell) if (const auto Shell = State->Shell.Pin()) StaticCastSharedRef<SNativeChatSettings>(Shell.ToSharedRef())->RetirePreferences();
	State->Window.Reset(); State->Shell.Reset(); State->Intent.Reset(); State->bSetup = false;
	if (Existing)
	{
		Existing->SetOnWindowClosed(FOnWindowClosed());
		Existing->SetContent(SNullWidget::NullWidget);
		if (Existing->GetNativeWindow()) Existing->RequestDestroyWindow();
	}
}
#if WITH_DEV_AUTOMATION_TESTS
TSharedRef<SWidget> BuildNativeChatSetupSettingsForTest(TSharedPtr<FNativeChatSetupIntent> Intent, TFunction<TSharedRef<SWidget>(FName)> BuildPage,
	TFunction<TSharedRef<SWidget>(const FNativeAgentSetupTarget&, TFunction<bool()>)> BuildAgentSetup)
{
	return SNew(SNativeChatSettings).SetupIntent(Intent).ObserveSetupState(false).PageBuilderOverride(MoveTemp(BuildPage)).AgentSetupBuilderOverride(MoveTemp(BuildAgentSetup));
}
FName NativeChatSettingsSectionForTest(const TSharedRef<SWidget>& Settings) { return StaticCastSharedRef<SNativeChatSettings>(Settings)->GetCurrentSection(); }
TSharedRef<SWidget> BuildNativeChatSettingsForTest(UUserPreferencesSubsystem* Preferences,
	TSharedPtr<FNativeAgentInstructionDraft> InstructionDraft)
{
	return SNew(SNativeChatSettings).InstructionPreferences(Preferences).InstructionDraft(InstructionDraft).InitialSection("Agents");
}
bool SelectNativeChatSettingsSectionForTest(const TSharedRef<SWidget>& Settings, FName Section)
{
	return StaticCastSharedRef<SNativeChatSettings>(Settings)->SelectSection(Section);
}
#endif
}
#undef LOCTEXT_NAMESPACE
