// Copyright 2026 Betide Studio. All Rights Reserved.
#include "NativeChat/NativeChatAgentSetupSettings.h"
#include "NeoStackUrl.h"
#include "NativeChat/NativeChatRuntimeInstall.h"
#include "NativeChat/NativeChatAgentAuthSettings.h"
#include "AgentRuntime/CustomAgentConfiguration.h"
#include "AgentRuntime/RuntimeHostSessionBridge.h"
#include "AgentRuntime/SidecarPaths.h"
#include "NativeChat/NativeChatStyle.h"
#include "NativeChat/NativeChatDesign.h"
#include "NativeChat/NativeSettingsWake.h"
#include "ACPSettings.h"
#include "ACPAgentManager.h"
#include "ACPRegistryClient.h"
#include "AgentRuntime/RegistryAgentSetup.h"
#include "Chat/ChatModelRegistry.h"
#include "NeoStackAIModule.h"
#include "NeoStackAuth.h"
#include "MCPServer.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "Misc/Paths.h"
#include "Interfaces/IPluginManager.h"
#include "Modules/ModuleManager.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/UnrealType.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SComboBox.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/Layout/SWrapBox.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/SNullWidget.h"

#define LOCTEXT_NAMESPACE "NeoStack.NativeChatAgentSetupSettings"

namespace NeoStackNativeChat
{
namespace
{
constexpr int32 MaxSetupAgents = 512;
void AppendSetupParagraph(FText& Existing, const FText& Paragraph)
{
 Existing = FText::Format(LOCTEXT("SetupParagraphs", "{Existing}\n{Paragraph}"), FFormatNamedArguments{{TEXT("Existing"), Existing}, {TEXT("Paragraph"), Paragraph}});
}
FString RuntimeCandidate(const UACPSettings* Settings)
{
	// Same override precedence as RuntimeHostSessionBridge. This is a display
	// path, so it names the preferred bundle location when no file is present.
	if (Settings && !Settings->SharedRuntimeSidecarPath.FilePath.IsEmpty()) return Settings->SharedRuntimeSidecarPath.FilePath;
	const FString Override = FPlatformMisc::GetEnvironmentVariable(TEXT("NEOSTACK_HOSTD_PATH"));
	if (!Override.IsEmpty()) return Override;
#if PLATFORM_WINDOWS
	const TCHAR* Name = TEXT("neostack-agent-hostd.exe");
#else
	const TCHAR* Name = TEXT("neostack-agent-hostd");
#endif
	const FString Bundled = NeoStackSidecarPaths::FindBundledFile(Name);
	if (!Bundled.IsEmpty()) return Bundled;
	// Nothing on disk: show where a bundled runtime belongs rather than nothing.
	const TArray<FString> Directories = NeoStackSidecarPaths::CandidateDirectories();
	return Directories.Num() > 0 ? Directories[0] / Name : FString();
}
FText SetupDisplayName(const FNativeAgentSetupSnapshot& Row)
{
	if (Row.Family == ENativeAgentSetupFamily::LocalByok) return LOCTEXT("Setupf9387853fa", "Local & BYOK");
	if (Row.Name.IsEmpty() && Row.Family == ENativeAgentSetupFamily::CustomExecutable) return LOCTEXT("UnnamedCustomAgent", "Unnamed custom agent");
	return FText::FromString(Row.Name);
}
FText FamilyName(ENativeAgentSetupFamily Family)
{
	switch (Family)
	{
	case ENativeAgentSetupFamily::Cloud: return LOCTEXT("Setupb2efeaa1a7", "Cloud");
	case ENativeAgentSetupFamily::LocalByok: return LOCTEXT("Setupf9387853fa", "Local & BYOK");
	case ENativeAgentSetupFamily::CustomExecutable: return LOCTEXT("Setup49939adcaf", "Custom executable");
	default: return LOCTEXT("Setupa67f42172a", "Registry agent");
	}
}
}

bool IsNativeAgentDocumentationUrl(const FString& Url)
{
	if (Url.Len() > 2048 || (!Url.StartsWith(TEXT("https://")) && !Url.StartsWith(TEXT("http://")))) return false;
	for (TCHAR C : Url) if (C <= TEXT(' ') || C == TEXT('\\') || C == 0x7f) return false;
	const int32 Start = Url.Find(TEXT("://")) + 3;
	int32 End = Url.Len();
	for (int32 I = Start; I < Url.Len(); ++I) if (Url[I] == TEXT('/') || Url[I] == TEXT('?') || Url[I] == TEXT('#')) { End = I; break; }
	const FString Authority = Url.Mid(Start, End - Start);
	return !Authority.IsEmpty() && !Authority.Contains(TEXT("@"));
}

FNativeAgentSetupSnapshot CaptureNativeCustomAgentSetup(const FACPAgentSettingsEntry& Entry, int32 Index, const FString& RuntimePath)
{
	FNativeAgentSetupSnapshot Row;
	Row.AgentName = Entry.AgentName;
	Row.Id = FString::Printf(TEXT("custom:%d:"), Index) + Entry.AgentName.Left(160);
	Row.Name = Entry.AgentName.Left(160);
	Row.Family = ENativeAgentSetupFamily::CustomExecutable;
	Row.AuthProviderId = Entry.AgentName.IsEmpty() ? FString() : NeoStackCustomAgents::CustomProviderId(Entry.AgentName);
	Row.StoredOnlyFields = NeoStackCustomAgents::DescribeStoredOnlyFields(Entry);
	Row.bEnabled = !Entry.AgentName.IsEmpty() && !Entry.ExecutablePath.FilePath.IsEmpty();
	Row.Files.AgentId = Row.Id; Row.Files.RuntimeExecutable = RuntimePath; Row.Files.AgentExecutable = Entry.ExecutablePath.FilePath;
	return Row;
}

TArray<FNativeAgentSetupSnapshot> CaptureNativeAgentSetup()
{
	check(IsInGameThread());
	TArray<FNativeAgentSetupSnapshot> Result;
	const UACPSettings* Settings = UACPSettings::Get();
	const auto& Auth = FNeoStackAIModule::GetAuthManager().GetState();
	const FString RuntimePath = RuntimeCandidate(Settings);
	auto Base = [&](const FString& Id, const FString& Name, ENativeAgentSetupFamily Family) -> FNativeAgentSetupSnapshot&
	{
		auto& Row = Result.AddDefaulted_GetRef(); Row.Id = Id; Row.Name = Name.Left(160); Row.Family = Family;
		Row.Files.AgentId = Id; Row.bSettingsAvailable = Settings != nullptr;
		Row.bSignedIn = Auth.Status == ENeoStackAuthStatus::SignedIn; Row.bAccountUnreachable = Auth.bUnreachable;
		Row.bMcpRunning = FMCPServer::Get().IsRunning(); Row.McpPort = FMCPServer::Get().GetPort();
		Row.bRuntimeNeedsInstall = FNativeRuntimeInstallService::Get().Blocks(); return Row;
	};
	Base(TEXT("builtin:cloud"), TEXT("NeoStack Cloud"), ENativeAgentSetupFamily::Cloud).bEnabled = true;
	auto& Local = Base(TEXT("builtin:local"), FString(), ENativeAgentSetupFamily::LocalByok); Local.bEnabled = true;
	// Read configured/enabled flags only. Do not copy credentials or call
	// ValidateConfig/auth/network probes to manufacture a "ready" badge.
	if (Settings) for (const auto& Provider : FChatModelRegistry::Get().GetAllProviders())
	{
		const FString Id = Provider->GetId();
		if (Id == TEXT("neostack")) continue;
		const auto* Saved = Settings->FindChatProviderSettings(Id);
		if (!Saved || !Saved->bEnabled) continue;
		if (!Provider->RequiresApiKey() || !Saved->ApiKey.IsEmpty()) ++Local.ConfiguredProviders;
	}
	const auto& Registry = FACPRegistryClient::Get();
	const FString Platform = FACPRegistryClient::GetCurrentPlatformKey();
	TSet<FString> Seen;
	auto AddRegistry = [&](const FString& Id, const FACPRegistryAgent* Agent)
	{
		if (Result.Num() >= MaxSetupAgents || Seen.Contains(Id)) return;
		auto& Row = Base(TEXT("registry:") + Id, Agent ? Agent->Name : Id, ENativeAgentSetupFamily::Registry);
		Row.RegistryId = Id; Row.bCatalogKnown = Agent != nullptr; Row.Files.RuntimeExecutable = RuntimePath;
		Row.AuthProviderId = Id == TEXT("claude-acp") ? TEXT("claude-code") : Id == TEXT("codex-acp") ? TEXT("codex") : Id;
		Row.bEnabled = Settings && Settings->InstalledAgentIds.Contains(Id);
		Row.bSupported = NeoStackAgentSetup::IsRegistryAgentLaunchable(Id, Agent, Platform);
		if (Settings)
		{
			if (const FString* Override = Settings->AgentPathOverrides.Find(Id))
			{
				Row.bHasExecutableOverride = !Override->IsEmpty();
				if (!NeoStackCustomAgents::IsManagedProvider(Id))
				{
					Row.Files.AgentExecutable = *Override;
					Row.Files.bExactAgentFile = true;
				}
			}
		}
		if (Agent)
		{
			Row.Website = IsNativeAgentDocumentationUrl(Agent->Website) ? Agent->Website : FString();
			Row.Repository = IsNativeAgentDocumentationUrl(Agent->Repository) ? Agent->Repository : FString();
		}
		Row.Distribution = Id == TEXT("claude-acp") || Id == TEXT("codex-acp") ? LOCTEXT("Setup9238ab4325", "Managed built-in adapter")
			: Agent && Agent->Distribution.HasNpx() ? LOCTEXT("Setup170526ae42", "Managed npx adapter")
			: Agent && Agent->Distribution.HasBinaryForPlatform(Platform) ? LOCTEXT("Setup18b243a5e7", "Managed binary for this platform")
			: Agent && Agent->Distribution.HasUvx() ? LOCTEXT("Setup8db411f31d", "uvx-only distribution is not supported") : LOCTEXT("Setupaf4a476496", "No supported distribution for this platform");
		Seen.Add(Id);
	};
	// Enabled/missing catalog rows first so a failed refresh does not hide an
	// installed choice. Include disabled registry choices for setup guidance.
	if (Settings) for (const FString& Id : Settings->InstalledAgentIds)
	{
		if (Result.Num() >= MaxSetupAgents) break;
		AddRegistry(Id, Registry.FindAgent(Id));
	}
	if (Settings) for (int32 I = 0; I < Settings->CustomAgents.Num() && Result.Num() < MaxSetupAgents; ++I)
	{
		auto Snapshot = CaptureNativeCustomAgentSetup(Settings->CustomAgents[I], I, RuntimePath);
		auto& Row = Base(Snapshot.Id, Snapshot.Name, Snapshot.Family);
		Row.AgentName = MoveTemp(Snapshot.AgentName);
		Row.bEnabled = Snapshot.bEnabled; Row.Files = MoveTemp(Snapshot.Files);
		Row.AuthProviderId = MoveTemp(Snapshot.AuthProviderId);
		Row.StoredOnlyFields = MoveTemp(Snapshot.StoredOnlyFields);
	}
	for (const auto& Agent : Registry.GetAgents())
	{
		if (Result.Num() >= MaxSetupAgents) break;
		if (!Seen.Contains(Agent.Id)) AddRegistry(Agent.Id, &Agent);
	}
	return Result;
}

int32 FindNativeAgentSetupTarget(const FNativeAgentSetupTarget& Target, const TArray<FNativeAgentSetupSnapshot>& Rows)
{
	if (!Target.IsSet()) return INDEX_NONE;
	int32 Found = INDEX_NONE;
	for (int32 I = 0; I < FMath::Min(Rows.Num(), MaxSetupAgents); ++I)
	{
		const auto& Row = Rows[I];
		const bool Match = !Target.RegistryId.IsEmpty()
			? Row.Family == ENativeAgentSetupFamily::Registry && Row.RegistryId.Equals(Target.RegistryId, ESearchCase::CaseSensitive)
			: Row.Family == ENativeAgentSetupFamily::CustomExecutable && Row.AgentName.Equals(Target.AgentName, ESearchCase::CaseSensitive);
		if (Match) { if (Found != INDEX_NONE) return INDEX_NONE; Found = I; }
	}
	return Found;
}

FNativeAgentSetupView FormatNativeAgentSetup(const FNativeAgentSetupSnapshot& Row, const TOptional<FNativeAgentProbeResult>& Probe)
{
	FNativeAgentSetupView View;
	View.ProjectTools = Row.bMcpRunning ? FText::Format(LOCTEXT("McpPortStatus", "Last observed: Unreal MCP server running on port {Port}. Agent connectivity is not tested."), FFormatNamedArguments{{TEXT("Port"), FText::AsNumber(Row.McpPort, &FNumberFormattingOptions::DefaultNoGrouping())}})
		: LOCTEXT("Setupd1f956b85f", "Last observed: Unreal MCP server stopped. Open Connect apps to inspect the endpoint.");
	if (Row.Family == ENativeAgentSetupFamily::Cloud)
	{
		View.Configuration = LOCTEXT("Setupd67e93d92a", "Built-in NeoStack Cloud provider."); View.Runtime = LOCTEXT("Setup6391a7ba57", "Runs through the native chat gateway; no external agent executable is required.");
		View.Authentication = Row.bAccountUnreachable ? LOCTEXT("Setup68a2577b57", "NeoStack is unreachable; automatic account recovery may still be running.")
			: Row.bSignedIn ? LOCTEXT("Setup23a2099757", "NeoStack account is signed in. Cloud access and a completion request are not tested here.")
			: LOCTEXT("Setup1e390c153c", "NeoStack account is signed out. Open Account & usage to sign in.");
		View.RecoverySection = TEXT("Account");
	}
	else if (Row.Family == ENativeAgentSetupFamily::LocalByok)
	{
		View.Configuration = Row.ConfiguredProviders > 0
			? FText::Format(LOCTEXT("ConfiguredProviders", "Enabled provider configurations with a key or keyless endpoint: {Count}. Reachability is not tested."), FFormatNamedArguments{{TEXT("Count"), Row.ConfiguredProviders}})
			: LOCTEXT("Setup9906cecee7", "No enabled provider configuration with a key or keyless endpoint was found.");
		View.Runtime = LOCTEXT("Setupdad4634038", "Uses the native chat gateway; no external agent executable is required.");
		View.Authentication = LOCTEXT("Setup5632ffeef2", "Provider credentials and model availability are not verified by this page."); View.RecoverySection = TEXT("Providers");
	}
	else
	{
		View.bCanCheckFiles = !Row.Files.RuntimeExecutable.IsEmpty() || !Row.Files.AgentExecutable.IsEmpty();
		View.Configuration = Row.Family == ENativeAgentSetupFamily::Registry
			? FText::Format(LOCTEXT("EnabledDistribution", "{State} {Distribution}"), FFormatNamedArguments{{TEXT("State"), Row.bEnabled ? LOCTEXT("SavedEnabled", "Saved as enabled.") : LOCTEXT("SavedDisabled", "Not enabled. Return to the agent catalog to enable it.")}, {TEXT("Distribution"), Row.Distribution}})
			: Row.bEnabled ? LOCTEXT("Setupd981d2dec0", "Custom agent configuration is present. Edit its command in NeoStack settings → Advanced.")
			: LOCTEXT("Setup12c8db62cc", "Custom agent name or executable is missing. Complete its configuration in NeoStack settings → Advanced.");
		if (Row.Family == ENativeAgentSetupFamily::Registry && !Row.bCatalogKnown) AppendSetupParagraph(View.Configuration, LOCTEXT("Setup28d2012c07", "Catalog metadata is unavailable; refresh the catalog for details."));
		if (Row.Family == ENativeAgentSetupFamily::CustomExecutable)
		{
			AppendSetupParagraph(View.Configuration, LOCTEXT("Setup9198928d96", "Arguments and environment variables are passed to the adapter. NeoStack settings → Advanced edits require an editor restart or a runtime configuration refresh before new chats use them."));
			if (!Row.StoredOnlyFields.IsEmpty()) AppendSetupParagraph(View.Configuration, FText::FromString(Row.StoredOnlyFields));
		}
		// "Check the plugin installation" is a dead end for a source install:
		// nothing is wrong with it, the runtime simply is not downloaded yet.
		View.Runtime = Row.bRuntimeNeedsInstall ? LOCTEXT("SetupRuntimeNeedsInstall4b7e21", "The NeoStack runtime is not installed yet. Close settings and choose Install runtime in the chat window.")
			: Row.Files.RuntimeExecutable.IsEmpty() ? LOCTEXT("Setupb0080934f2", "No shared runtime executable path is configured.")
			: !Probe || !Probe->bRuntimeChecked ? LOCTEXT("Setupaaa787bdc5", "Shared runtime file has not been checked.")
			: Probe->bRuntimeFound ? LOCTEXT("Setup513056667c", "Shared runtime file found. Launch and adapter setup are not tested.") : LOCTEXT("Setupe31b4dc859", "Shared runtime file was not found. Check the plugin installation or runtime override in NeoStack settings → Advanced.");
		if (Row.Family == ENativeAgentSetupFamily::CustomExecutable)
			AppendSetupParagraph(View.Runtime, Row.Files.AgentExecutable.IsEmpty() ? LOCTEXT("Setupde7e0f7f7b", "No custom executable is configured.")
				: !Probe || !Probe->bAgentChecked ? LOCTEXT("Setupcbc244135f", "Custom executable has not been checked.")
				: Probe->bAgentFound ? LOCTEXT("Setupbd71fb6724", "Custom executable file found; execution is not verified.") : LOCTEXT("Setup504d36429a", "Custom executable file was not found using the editor's PATH and standard install locations."));
		if (Row.Family == ENativeAgentSetupFamily::Registry && Row.bHasExecutableOverride)
		{
			const TOptional<bool> Found = Probe && Probe->bAgentChecked ? TOptional<bool>(Probe->bAgentFound) : TOptional<bool>();
			AppendSetupParagraph(View.Runtime, FText::FromString(NeoStackCustomAgents::DescribePathOverride(Row.RegistryId, true, Found)));
		}
		View.Authentication = Row.Family == ENativeAgentSetupFamily::CustomExecutable
			? LOCTEXT("Setup80381b0f8f", "Authentication depends on this custom adapter. Login is not checked by local file checks. Sign-in options below show what the adapter reports.")
			: LOCTEXT("Setupe98c0472ca", "Login is not checked by local file checks. Sign-in options below show the methods and account information reported by this agent.");
		if (Row.Family == ENativeAgentSetupFamily::Registry && !Row.bSupported) AppendSetupParagraph(View.Authentication, LOCTEXT("Setup43d1e0d7f9", "This distribution cannot be launched by this runtime yet."));
		View.RecoverySection = TEXT("Advanced");
	}
	if (!Row.bSettingsAvailable) View.Configuration = LOCTEXT("Setupfa226e311a", "Plugin settings are unavailable; configuration could not be inspected.");
	return View;
}

class SNativeAgentSetupSettings final : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SNativeAgentSetupSettings) : _Fixture(false) {}
		SLATE_ARGUMENT(FSimpleDelegate, Back)
		SLATE_ARGUMENT(FNativeAgentSetupTarget, Target)
		SLATE_ARGUMENT(TFunction<bool()>, IsCurrent)
		SLATE_ARGUMENT(TFunction<TSharedRef<SWidget>(const FString&, TFunction<bool()>)>, BuildAuthOverride)
		SLATE_ARGUMENT(TFunction<void(FName)>, Navigate)
		SLATE_ARGUMENT(bool, Fixture)
		SLATE_ARGUMENT(TArray<FNativeAgentSetupSnapshot>, Snapshots)
	SLATE_END_ARGS()
	void Construct(const FArguments& Args)
	{
		Back = Args._Back; Navigate = Args._Navigate; bFixture = Args._Fixture;
		Target = Args._Target; IsCurrent = Args._IsCurrent; BuildAuthOverride = Args._BuildAuthOverride;
		bAuthRequested = !Target.IsSet();
		const auto& D = FNativeChatDesign::Get();
		auto Action = [](const FText& Label, FOnClicked Clicked, FName WidgetTag = NAME_None, ENativeDesignEmphasis Emphasis = ENativeDesignEmphasis::Quiet)
		{ FNativeDesignAction A; A.Label = Label; A.OnClicked = MoveTemp(Clicked); A.Tag = WidgetTag; A.Emphasis = Emphasis; return MakeNativeDesignAction(MoveTemp(A)); };
		auto Fact = [&D](FText Title, TSharedPtr<STextBlock>& Value, FName WidgetTag)
		{
			const auto Content = SNew(SVerticalBox)
				+ SVerticalBox::Slot().AutoHeight()[SNew(STextBlock).Text(Title).Font(D.LabelFont)]
				+ SVerticalBox::Slot().AutoHeight().Padding(0,6,0,0)[SAssignNew(Value, STextBlock).Tag(WidgetTag).Font(D.BodyFont).ColorAndOpacity(D.Text).AutoWrapText(true).WrappingPolicy(ETextWrappingPolicy::AllowPerCharacterWrapping)];
			const TWeakPtr<STextBlock> WeakValue = Value;
			Value->SetWrapTextAt(TAttribute<float>::CreateLambda([WeakValue]
			{
				const auto Text = WeakValue.Pin();
				return Text ? FMath::Max(0.f, static_cast<float>(Text->GetCachedGeometry().GetLocalSize().X) - 4.f) : 0.f;
			}));
			return Content;
		};
		AuthOpen = Action(LOCTEXT("ShowSignInOptions3a4ea3", "Show sign-in options"), FOnClicked::CreateSP(this, &SNativeAgentSetupSettings::OpenAuth), "NativeSettings.AgentSetup.OpenAuth", ENativeDesignEmphasis::Secondary);
		CheckButton = Action(LOCTEXT("RecheckLocalFilesa31c57", "Recheck local files"), FOnClicked::CreateSPLambda(this, [this] { BeginCheck(); return FReply::Handled(); }), "NativeSettings.AgentSetup.Check");
		CancelButton = Action(LOCTEXT("CancelCheck820975", "Cancel check"), FOnClicked::CreateSPLambda(this, [this] { Probe.Cancel(); StopTicker(); UpdateView(); return FReply::Handled(); }), "NativeSettings.AgentSetup.Cancel");
		FNativeDesignAction Recovery; Recovery.Label = LOCTEXT("OpenTheSettingsForThisAgent1d9cc1", "Open the settings for this agent"); Recovery.Tag = "NativeSettings.AgentSetup.Recovery";
		Recovery.Emphasis = ENativeDesignEmphasis::Primary; Recovery.OnClicked = FOnClicked::CreateSP(this, &SNativeAgentSetupSettings::Recover);
		RecoveryButton = MakeNativeDesignAction(MoveTemp(Recovery), SAssignNew(RecoveryText, STextBlock).Font(D.LabelFont));
		WebsiteButton = Action(LOCTEXT("AgentWebsite4299c7", "Agent website"), FOnClicked::CreateSPLambda(this, [this] { OpenDocumentation(false); return FReply::Handled(); }));
		SourceButton = Action(LOCTEXT("AgentSource6a203c", "Agent source"), FOnClicked::CreateSPLambda(this, [this] { OpenDocumentation(true); return FReply::Handled(); }));
		ChildSlot[SNew(SVerticalBox)
			+ SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Left)[Action(LOCTEXT("BackToAgentsc3c9c2", "Back to agents"), FOnClicked::CreateSP(this, &SNativeAgentSetupSettings::GoBack))]
			+ SVerticalBox::Slot().AutoHeight().Padding(0,12)[MakeNativeDesignHeading(LOCTEXT("SetupDiagnosticsab577b", "Setup & diagnostics"),
				LOCTEXT("ReviewThisAgentSLocalSetupAndChooseTheNextStepfa47c2", "Review this agent's local setup and choose the next step."), ENativeDesignIcon::Settings)]
			+ SVerticalBox::Slot().AutoHeight().Padding(0,0,0,12)[SAssignNew(Picker, SComboBox<TSharedPtr<FNativeAgentSetupSnapshot>>)
				.Tag("NativeSettings.AgentSetup.Picker").OptionsSource(&Rows).MaxListHeight(240)
				.OnGenerateWidget_Lambda([](TSharedPtr<FNativeAgentSetupSnapshot> Row)
				{ return SNew(SBox).MaxDesiredWidth(260)[SNew(STextBlock).Font(FNativeChatStyle::Get().LabelFont).Text(SetupDisplayName(*Row)).OverflowPolicy(ETextOverflowPolicy::Ellipsis)]; })
				.OnSelectionChanged_Lambda([this](TSharedPtr<FNativeAgentSetupSnapshot> Row, ESelectInfo::Type)
				{ if (!bStopped && !bRefreshing && !Target.IsSet() && Row) { SelectedId = Row->Id; ++AuthGeneration; ApplySelection(); } })
				[SAssignNew(SelectedLabel, STextBlock).Font(D.LabelFont).OverflowPolicy(ETextOverflowPolicy::Ellipsis)]]
			+ SVerticalBox::Slot().FillHeight(1)
			[SNew(SScrollBox).ScrollWhenFocusChanges(EScrollWhenFocusChanges::InstantScroll).AllowOverscroll(EAllowOverscroll::No)
				+ SScrollBox::Slot()[SNew(SVerticalBox)
					+ SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Left)[RecoveryButton.ToSharedRef()]
					+ SVerticalBox::Slot().AutoHeight().Padding(0,12)[MakeNativeDesignGroup({
						SNew(SBox).Padding(FMargin(D.CardPadding,12))[Fact(LOCTEXT("Setup754164850f", "Configuration"), Configuration, "NativeSettings.AgentSetup.Configuration")],
						SNew(SBox).Padding(FMargin(D.CardPadding,12))[Fact(LOCTEXT("Setupc4740e4ca2", "Runtime"), Runtime, "NativeSettings.AgentSetup.Runtime")]})]
					+ SVerticalBox::Slot().AutoHeight()[MakeNativeDesignCard(SNew(SVerticalBox)
						+ SVerticalBox::Slot().AutoHeight()[Fact(LOCTEXT("Setup4cd5be38c6", "Sign-in"), Authentication, "NativeSettings.AgentSetup.Authentication")]
						+ SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Left).Padding(0,8,0,0)[AuthOpen.ToSharedRef()]
						+ SVerticalBox::Slot().AutoHeight()[SAssignNew(AuthContainer, SBox).Visibility(EVisibility::Collapsed)])]
					+ SVerticalBox::Slot().AutoHeight().Padding(0,12)[MakeNativeDesignCard(Fact(LOCTEXT("Setupa696e363b7", "Project tools"), ProjectTools, "NativeSettings.AgentSetup.ProjectTools"))]
					+ SVerticalBox::Slot().AutoHeight().Padding(0,0,0,8)[SAssignNew(Operation, STextBlock).Tag("NativeSettings.AgentSetup.Status").Font(D.BodyFont).AutoWrapText(true)]
					+ SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Left)[CheckButton.ToSharedRef()]
					+ SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Left)[CancelButton.ToSharedRef()]
					+ SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Left)[Action(LOCTEXT("RefreshSettings323540", "Refresh settings"), FOnClicked::CreateSPLambda(this, [this] { Refresh(); return FReply::Handled(); }))]
					+ SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Left).Padding(0,8,0,0)[Action(LOCTEXT("ConnectApps34537f", "Connect apps"), FOnClicked::CreateSPLambda(this, [this] { return GoTo(TEXT("MCP")); }))]
					+ SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Left)[WebsiteButton.ToSharedRef()]
					+ SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Left)[SourceButton.ToSharedRef()]]]];
		SetSnapshots(bFixture ? Args._Snapshots : CaptureNativeAgentSetup());
		if (!bFixture)
		{
			FACPAgentManager::Get().OnConfigurationChanged.AddSP(this, &SNativeAgentSetupSettings::Refresh);
			FACPRegistryClient::Get().OnRegistryRefreshed.AddSP(this, &SNativeAgentSetupSettings::Refresh);
			FNeoStackAIModule::GetAuthManager().OnStateChanged.AddSP(this, &SNativeAgentSetupSettings::Refresh);
			FChatModelRegistry::Get().OnChanged.AddSP(this, &SNativeAgentSetupSettings::OnProviderChanged);
			FCoreUObjectDelegates::OnObjectPropertyChanged.AddSP(this, &SNativeAgentSetupSettings::OnPropertyChanged);
		}
	}
	~SNativeAgentSetupSettings() { Shutdown(); }
	void Shutdown()
	{
		if (bStopped) return;
		bStopped = true; ++AuthGeneration; StopTicker(); Probe.Shutdown(); Wake.Stop(); SetEnabled(false);
		if (AuthPanel) ShutdownNativeAgentAuthSettings(AuthPanel.ToSharedRef());
		AuthPanel.Reset();
		if (!bFixture)
		{
			FACPAgentManager::Get().OnConfigurationChanged.RemoveAll(this);
			FACPRegistryClient::Get().OnRegistryRefreshed.RemoveAll(this);
			FNeoStackAIModule::GetAuthManager().OnStateChanged.RemoveAll(this);
			FChatModelRegistry::Get().OnChanged.RemoveAll(this);
			FCoreUObjectDelegates::OnObjectPropertyChanged.RemoveAll(this);
		}
	}
	void SetSnapshots(TArray<FNativeAgentSetupSnapshot> Snapshots)
	{
		if (bStopped) return;
		bRefreshing = true;
		const int32 TargetIndex = Target.IsSet() && TargetIsCurrent() ? FindNativeAgentSetupTarget(Target, Snapshots) : INDEX_NONE;
		Rows.Reset();
		for (int32 I = 0; I < FMath::Min(Snapshots.Num(), MaxSetupAgents); ++I) Rows.Add(MakeShared<FNativeAgentSetupSnapshot>(MoveTemp(Snapshots[I])));
		Picker->RefreshOptions();
		TSharedPtr<FNativeAgentSetupSnapshot> Selected;
		if (Target.IsSet()) { if (Rows.IsValidIndex(TargetIndex)) Selected = Rows[TargetIndex]; }
		else
		{
			for (auto Row : Rows) if (Row->Id == SelectedId) { Selected = Row; break; }
			if (!Selected && !Rows.IsEmpty()) Selected = Rows[0];
		}
		Picker->SetEnabled(!Target.IsSet());
		SelectedId = Selected ? Selected->Id : FString(); Picker->SetSelectedItem(Selected); bRefreshing = false; ApplySelection();
	}
	bool IsPending() const { return Probe.IsPending(); }
	FString GetSelectedId() const { return SelectedId; }
	void RevalidateTarget() { if (!TargetIsCurrent()) { ++AuthGeneration; SelectedId.Reset(); ApplySelection(); } }

private:
	bool TargetIsCurrent() const { return !Target.IsSet() || !IsCurrent || IsCurrent(); }
	bool AuthIdentityIsUnique(const TSharedPtr<FNativeAgentSetupSnapshot>& Row) const
	{
		if (!Row || Row->AuthProviderId.IsEmpty()) return false;
		for (const auto& Other : Rows) if (Other != Row && Other->bEnabled
			&& Other->AuthProviderId.Equals(Row->AuthProviderId, ESearchCase::CaseSensitive)) return false;
		return true;
	}
	bool AdmitAction() { if (bStopped) return false; RevalidateTarget(); return TargetIsCurrent() && Selected().IsValid(); }
	TSharedPtr<FNativeAgentSetupSnapshot> Selected() const { for (auto Row : Rows) if (Row->Id == SelectedId) return Row; return nullptr; }
	void Refresh() { if (!bStopped && !bFixture) SetSnapshots(CaptureNativeAgentSetup()); }
	void OnProviderChanged(const FChatModelRegistryChange& Change) { if (Change.Reason != EChatModelRegistryChange::SelectionChanged) Refresh(); }
	void OnPropertyChanged(UObject* Object, FPropertyChangedEvent&) { if (Object == UACPSettings::Get()) Refresh(); }
	void ApplySelection()
	{
		if (AuthPanel && (AuthOwnerId != SelectedId || AuthOwnerGeneration != AuthGeneration || !TargetIsCurrent()))
		{ ShutdownNativeAgentAuthSettings(AuthPanel.ToSharedRef()); AuthPanel.Reset(); }
		const auto Row = Selected();
		if (Probe.SetInput(Row ? Row->Files : FNativeAgentProbeInput())) StopTicker();
		if ((!bFixture || BuildAuthOverride) && bAuthRequested && TargetIsCurrent() && Row && AuthIdentityIsUnique(Row) && (!Target.IsSet() || Row->bSupported))
		{
			NeoStackNativeAgentAuth::FContext Context;
			Context.ProjectDirectory = FPaths::ConvertRelativePathToFull(FPaths::ProjectDir());
			Context.ProviderId = Row->AuthProviderId;
			Context.ConfigurationRevision = bFixture ? TEXT("fixture") : FRuntimeHostSessionBridge::Get().GetAgentConfigurationApplyState().SavedRevision;
			if (AuthPanel) SetNativeAgentAuthContext(AuthPanel.ToSharedRef(), Context);
			else
			{
				const TWeakPtr<SNativeAgentSetupSettings> Weak = SharedThis(this);
				const FString AuthRow = Row->Id; const uint64 Generation = AuthGeneration;
				AuthOwnerId = AuthRow; AuthOwnerGeneration = Generation;
				auto Admit = [Weak, AuthRow, Generation]
				{ const auto Owner = Weak.Pin(); return Owner && !Owner->bStopped && Owner->AuthGeneration == Generation
					&& Owner->SelectedId == AuthRow && Owner->TargetIsCurrent() && Owner->AuthIdentityIsUnique(Owner->Selected()); };
				const auto NewAuth = BuildAuthOverride ? BuildAuthOverride(Context.ProviderId, Admit) : BuildNativeAgentAuthSettings(Context, nullptr, Admit);
				if (!Admit()) { ShutdownNativeAgentAuthSettings(NewAuth); return; }
				AuthPanel = NewAuth; AuthContainer->SetContent(NewAuth);
			}
			AuthContainer->SetVisibility(EVisibility::Visible);
		}
		else
		{
			if (AuthPanel) ShutdownNativeAgentAuthSettings(AuthPanel.ToSharedRef());
			AuthPanel.Reset(); AuthContainer->SetContent(SNullWidget::NullWidget); AuthContainer->SetVisibility(EVisibility::Collapsed);
		}
		UpdateView();
	}
	void UpdateView()
	{
		if (bStopped) return;
		const auto Row = Selected();
		if (!Row)
		{
			View = {}; SelectedLabel->SetText((Target.IsSet() ? FText::FromString(Target.AgentName) : LOCTEXT("NoAgentsAvailable5bd351", "No agents available")));
			for (const auto& Text : {Configuration, Runtime, Authentication, ProjectTools, Operation}) Text->SetText(FText::GetEmpty());
			for (const auto& Button : {CheckButton, CancelButton, WebsiteButton, SourceButton}) Button->SetVisibility(EVisibility::Collapsed);
			if (Target.IsSet()) Configuration->SetText(LOCTEXT("ThisExactAgentIsNoLongerAvailableInSettingsOrItsIdentityIsAmbigucd6aae", "This exact agent is no longer available in settings, or its identity is ambiguous. Return to agents or cancel setup and choose again."));
			AuthOpen->SetVisibility(EVisibility::Collapsed); RecoveryButton->SetEnabled(false); Wake.Request(); return;
		}
		View = FormatNativeAgentSetup(*Row, Probe.GetResult());
		if (Target.IsSet() && !Row->AuthProviderId.IsEmpty() && !AuthIdentityIsUnique(Row))
			AppendSetupParagraph(View.Authentication, LOCTEXT("ConflictingIdentity", "Another configured agent uses the same runtime identity. Resolve the conflicting configuration before reading sign-in options."));
		AuthOpen->SetVisibility(Target.IsSet() && !bAuthRequested && Row->bSupported && AuthIdentityIsUnique(Row) ? EVisibility::Visible : EVisibility::Collapsed);
		SelectedLabel->SetText(FText::Format(LOCTEXT("AgentFamily", "{Agent} · {Family}"), FFormatNamedArguments{{TEXT("Agent"), SetupDisplayName(*Row)}, {TEXT("Family"), FamilyName(Row->Family)}}));
		Configuration->SetText(View.Configuration); Runtime->SetText(View.Runtime);
		Authentication->SetText(View.Authentication); ProjectTools->SetText(View.ProjectTools);
		Operation->SetText(Probe.GetMessage());
		CheckButton->SetVisibility(View.bCanCheckFiles ? EVisibility::Visible : EVisibility::Collapsed); CheckButton->SetEnabled(!Probe.IsPending());
		CancelButton->SetVisibility(Probe.IsPending() ? EVisibility::Visible : EVisibility::Collapsed);
		RecoveryButton->SetEnabled(true);
		RecoveryText->SetText((View.RecoverySection == TEXT("Account") ? LOCTEXT("AccountUsage5c4630", "Account & usage") : (View.RecoverySection == TEXT("Providers") ? LOCTEXT("ChatProviders91bba0", "Chat providers") : LOCTEXT("AdvancedSettings2e8bbf", "Advanced settings"))));
		WebsiteButton->SetVisibility(IsNativeAgentDocumentationUrl(Row->Website) ? EVisibility::Visible : EVisibility::Collapsed);
		SourceButton->SetVisibility(IsNativeAgentDocumentationUrl(Row->Repository) ? EVisibility::Visible : EVisibility::Collapsed);
		Wake.Request();
	}
	void BeginCheck()
	{
		if (!AdmitAction()) return;
		Refresh();
		if (Probe.Start(GetClientSetupJobs()))
			Ticker = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateSP(this, &SNativeAgentSetupSettings::Poll), 0.05f);
		UpdateView();
	}
	bool Poll(float)
	{
		if (bStopped) return false;
		// Re-read nonsecret configuration before consuming a completed probe,
		// even if an external writer did not send an editor property event.
		if (Probe.HasCompletion()) Refresh();
		const bool Changed = Probe.Poll(FPlatformTime::Seconds());
		if (Changed) UpdateView();
		if (!Probe.IsPending()) { Ticker.Reset(); return false; }
		return true;
	}
	FReply OpenAuth()
	{
		if (!AdmitAction()) return FReply::Handled();
		const auto Row = Selected(); if (!Row || !Row->bSupported || !AuthIdentityIsUnique(Row)) return FReply::Handled();
		const auto KeepAlive = SharedThis(this);
		bAuthRequested = true; ApplySelection(); return FReply::Handled();
	}
	void StopTicker() { if (Ticker.IsValid()) FTSTicker::GetCoreTicker().RemoveTicker(Ticker); Ticker.Reset(); }
	FReply GoBack()
	{
		if (bStopped) return FReply::Handled();
		const auto KeepAlive = SharedThis(this); const auto Return = Back; Shutdown(); Return.ExecuteIfBound(); return FReply::Handled();
	}
	FReply GoTo(FName Section)
	{
		if (bStopped) return FReply::Handled();
		const auto KeepAlive = SharedThis(this); Probe.Cancel(); StopTicker();
		const auto Go = Navigate; if (Go) Go(Section); return FReply::Handled();
	}
	FReply Recover()
	{
		if (!AdmitAction()) return FReply::Handled();
		return GoTo(View.RecoverySection);
	}
	void OpenDocumentation(bool bSource)
	{
		if (!AdmitAction()) return;
		const auto Row = Selected(); if (!Row) return;
		const FString Url = bSource ? Row->Repository : Row->Website;
		if (IsNativeAgentDocumentationUrl(Url)) NeoStackUrl::Open(Url);
	}
	FSimpleDelegate Back; TFunction<void(FName)> Navigate;
	bool bFixture = false, bStopped = false, bRefreshing = false, bAuthRequested = false;
	FNativeAgentSetupTarget Target;
	TFunction<bool()> IsCurrent;
	TFunction<TSharedRef<SWidget>(const FString&, TFunction<bool()>)> BuildAuthOverride;
	uint64 AuthGeneration = 0, AuthOwnerGeneration = 0;
	FString AuthOwnerId;
	FString SelectedId;
	FNativeAgentSetupProbe Probe; FNativeAgentSetupView View;
	TArray<TSharedPtr<FNativeAgentSetupSnapshot>> Rows;
	TSharedPtr<SComboBox<TSharedPtr<FNativeAgentSetupSnapshot>>> Picker;
	TSharedPtr<STextBlock> SelectedLabel, Configuration, Runtime, Authentication, ProjectTools, Operation, RecoveryText;
	TSharedPtr<SButton> AuthOpen, CheckButton, CancelButton, RecoveryButton, WebsiteButton, SourceButton;
	TSharedPtr<SBox> AuthContainer;
	TSharedPtr<SWidget> AuthPanel;
	FTSTicker::FDelegateHandle Ticker;
	FNativeSettingsWake Wake{*this};
};

TSharedRef<SWidget> BuildNativeAgentSetupSettings(FSimpleDelegate Back, TFunction<void(FName)> NavigateSection,
	FNativeAgentSetupTarget Target, TFunction<bool()> IsCurrent)
{ return SNew(SNativeAgentSetupSettings).Back(MoveTemp(Back)).Navigate(MoveTemp(NavigateSection)).Target(MoveTemp(Target)).IsCurrent(MoveTemp(IsCurrent)); }
void ShutdownNativeAgentSetupSettings(const TSharedRef<SWidget>& Widget)
{ StaticCastSharedRef<SNativeAgentSetupSettings>(Widget)->Shutdown(); }
#if WITH_DEV_AUTOMATION_TESTS
TSharedRef<SWidget> BuildNativeAgentSetupSettingsForTest(TArray<FNativeAgentSetupSnapshot> Snapshots, FNativeAgentSetupTarget Target,
	TFunction<bool()> IsCurrent, TFunction<TSharedRef<SWidget>(const FString&, TFunction<bool()>)> BuildAuth)
{ return SNew(SNativeAgentSetupSettings).Fixture(true).Snapshots(MoveTemp(Snapshots)).Target(MoveTemp(Target)).IsCurrent(MoveTemp(IsCurrent)).BuildAuthOverride(MoveTemp(BuildAuth)); }
FString NativeAgentSetupSelectedIdForTest(const TSharedRef<SWidget>& Widget)
{ return StaticCastSharedRef<SNativeAgentSetupSettings>(Widget)->GetSelectedId(); }
void RefreshNativeAgentSetupTargetForTest(const TSharedRef<SWidget>& Widget)
{ StaticCastSharedRef<SNativeAgentSetupSettings>(Widget)->RevalidateTarget(); }
void SetNativeAgentSetupSnapshotsForTest(const TSharedRef<SWidget>& Widget, TArray<FNativeAgentSetupSnapshot> Snapshots)
{ StaticCastSharedRef<SNativeAgentSetupSettings>(Widget)->SetSnapshots(MoveTemp(Snapshots)); }
bool NativeAgentSetupPendingForTest(const TSharedRef<SWidget>& Widget)
{ return StaticCastSharedRef<SNativeAgentSetupSettings>(Widget)->IsPending(); }
void ShutdownNativeAgentSetupForTest(const TSharedRef<SWidget>& Widget)
{ StaticCastSharedRef<SNativeAgentSetupSettings>(Widget)->Shutdown(); }
#endif
}

#undef LOCTEXT_NAMESPACE
