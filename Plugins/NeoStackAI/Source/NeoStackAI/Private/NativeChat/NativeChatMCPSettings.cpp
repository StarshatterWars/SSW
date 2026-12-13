// Copyright 2026 Betide Studio. All Rights Reserved.
#include "NativeChat/NativeChatMCPSettings.h"
#include "NeoStackUrl.h"
#include "NativeChat/NativeChatPreview.h"
#include "NativeChat/NativeChatClientConnectionsSettings.h"
#include "NativeChat/NativeChatStyle.h"
#include "NativeChat/NativeChatDesign.h"
#include "NativeChat/NativeChatFirstUseLayout.h"
#include "NativeChat/NativeChatOnboarding.h"
#include "NativeChat/NativeSettingsWake.h"
#include "ACPSettings.h"
#include "MCPServer.h"
#include "Dom/JsonObject.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "HAL/PlatformApplicationMisc.h"
#include "HAL/PlatformProcess.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/SNullWidget.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Input/SComboButton.h"
#include "Widgets/Input/SMultiLineEditableTextBox.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SExpandableArea.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/Layout/SScrollBar.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "NeoStack.NativeChatMCPSettings"

namespace NeoStackNativeChat
{
FNativeMCPEndpoint ResolveNativeMCPEndpoint(bool Running, int32 LivePort, int32 ConfiguredPort)
{
    FNativeMCPEndpoint Out;
    const auto ValidPort = [](int32 Port) { return Port >= 1 && Port <= 65535; };
    Out.bRunning = Running && ValidPort(LivePort);
    Out.Port = Running ? (ValidPort(LivePort) ? LivePort : 0) : (ValidPort(ConfiguredPort) ? ConfiguredPort : 0);
    if (Out.Port > 0)
    {
        Out.PrimaryUrl = FString::Printf(TEXT("http://127.0.0.1:%d/mcp"), Out.Port);
        Out.LocalhostUrl = FString::Printf(TEXT("http://localhost:%d/mcp"), Out.Port);
        Out.LegacySseUrl = FString::Printf(TEXT("http://127.0.0.1:%d/sse"), Out.Port);
    }
    if (Out.bRunning) Out.Status = FText::Format(LOCTEXT("RunningPort", "Running on port {Port}"), FFormatNamedArguments{{TEXT("Port"), FText::AsNumber(Out.Port, &FNumberFormattingOptions::DefaultNoGrouping())}});
    else if (Running) Out.Status = LOCTEXT("MCP89c3012b09", "The server has not reported a valid port. Refresh to check again.");
    else if (Out.Port > 0) Out.Status = FText::Format(LOCTEXT("StoppedPreferredPort", "Server stopped. Preferred port: {Port}. Refresh after editor tools have started."), FFormatNamedArguments{{TEXT("Port"), FText::AsNumber(Out.Port, &FNumberFormattingOptions::DefaultNoGrouping())}});
    else Out.Status = LOCTEXT("MCP499eb9471b", "Server stopped. A valid endpoint is not available.");
    return Out;
}

FNativeMCPClientInfo NativeMCPClientInfo(ENativeMCPClient Client)
{
    switch (Client)
    {
    case ENativeMCPClient::Cursor:
        return {TEXT("Cursor"), FText::Format(LOCTEXT("ConfigPathAlternatives", "{ProjectPath} or {UserPath}"), FFormatNamedArguments{{TEXT("ProjectPath"), FText::AsCultureInvariant(TEXT(".cursor/mcp.json"))}, {TEXT("UserPath"), FText::AsCultureInvariant(TEXT("~/.cursor/mcp.json"))}}), TEXT("https://docs.cursor.com/context/model-context-protocol"),
            LOCTEXT("MCPbb41586f62", "Add this server to your project configuration, or to your user configuration for all projects. Reload Cursor if it does not appear.")};
    case ENativeMCPClient::VSCode:
        return {TEXT("VS Code + GitHub Copilot"), FText::AsCultureInvariant(TEXT(".vscode/mcp.json")), TEXT("https://code.visualstudio.com/docs/copilot/customization/mcp-servers"),
            LOCTEXT("MCP12926f6834", "Add this server to .vscode/mcp.json in the workspace you want Copilot to use. Reload the workspace if needed.")};
    case ENativeMCPClient::CopilotCLI:
        return {TEXT("GitHub Copilot CLI"), FText::AsCultureInvariant(TEXT("~/.copilot/mcp-config.json")), TEXT("https://docs.github.com/en/copilot/how-tos/copilot-cli/customize-copilot/add-mcp-servers"),
            LOCTEXT("MCP103962b756", "Add this server to your Copilot CLI configuration. You can also use /mcp add, choose HTTP, paste the URL and keep Tools as *.")};
    default: return {};
    }
}

bool BuildNativeMCPClientConfig(ENativeMCPClient Client, const FNativeMCPEndpoint& Endpoint,
    const FString& BearerToken, FString& OutConfig, FString& OutError)
{
    OutConfig.Reset(); OutError.Reset();
    if (!Endpoint.bRunning || Endpoint.Port < 1 || Endpoint.Port > 65535)
    {
        OutError = LOCTEXT("TheMcpServerIsNotReadyRefreshAfterEditorToolsHaveStarted0c83fd", "The MCP server is not ready. Refresh after editor tools have started.").ToString(); return false;
    }
    if (NativeMCPClientInfo(Client).Title.IsEmpty()) { OutError = LOCTEXT("ChooseASupportedMcpClientd2876d", "Choose a supported MCP client.").ToString(); return false; }
    // Reconstruct the local URL from the checked live port. An arbitrary string
    // in a supplied snapshot cannot redirect a copied authentication header.
    auto Server = MakeShared<FJsonObject>();
    Server->SetStringField(TEXT("url"), FString::Printf(TEXT("http://127.0.0.1:%d/mcp"), Endpoint.Port));
    if (Client != ENativeMCPClient::Cursor) Server->SetStringField(TEXT("type"), TEXT("http"));
    if (Client == ENativeMCPClient::CopilotCLI)
    {
        TArray<TSharedPtr<FJsonValue>> Tools; Tools.Add(MakeShared<FJsonValueString>(TEXT("*")));
        Server->SetArrayField(TEXT("tools"), Tools);
    }
    if (!BearerToken.IsEmpty())
    {
        auto Headers = MakeShared<FJsonObject>(); Headers->SetStringField(TEXT("Authorization"), TEXT("Bearer ") + BearerToken);
        Server->SetObjectField(TEXT("headers"), Headers);
    }
    auto Servers = MakeShared<FJsonObject>(); Servers->SetObjectField(TEXT("unreal-editor"), Server);
    auto Root = MakeShared<FJsonObject>(); Root->SetObjectField(Client == ENativeMCPClient::VSCode ? TEXT("servers") : TEXT("mcpServers"), Servers);
    if (!FJsonSerializer::Serialize(Root, TJsonWriterFactory<TCHAR, TPrettyJsonPrintPolicy<TCHAR>>::Create(&OutConfig)))
    {
        OutConfig.Reset(); OutError = LOCTEXT("CouldNotPrepareTheClientConfiguration14dbc2", "Could not prepare the client configuration.").ToString(); return false;
    }
    return true;
}

bool BuildNativeMCPClientPreview(ENativeMCPClient Client, const FNativeMCPEndpoint& Endpoint,
    bool IncludeAuthentication, FString& OutConfig, FString& OutError)
{
    // This interface cannot receive a secret. Only the explicit copy action
    // obtains the token, and never assigns that output to a text widget.
    return BuildNativeMCPClientConfig(Client, Endpoint, IncludeAuthentication ? TEXT("<current editor token>") : TEXT(""), OutConfig, OutError);
}

class SNativeMCPSettings : public SCompoundWidget
{
public:
    SLATE_BEGIN_ARGS(SNativeMCPSettings) {}
        SLATE_ARGUMENT(TSharedPtr<FNativeOnboardingJourney>, Journey)
        SLATE_ARGUMENT(TOptional<FNativeMCPEndpoint>, EndpointOverride)
        SLATE_ARGUMENT(FSimpleDelegate, UseNativeChat)
        SLATE_ARGUMENT(FOnNativeOnboardingAgent, UseNativeAgent)
		SLATE_ARGUMENT(FSimpleDelegate, ReviewSkills)
		SLATE_ARGUMENT(FSimpleDelegate, OpenUpdates)
    SLATE_END_ARGS()
    void Construct(const FArguments& Args)
    {
        EndpointOverride = Args._EndpointOverride;
        UseNativeChat = Args._UseNativeChat; NativeAgentAction = Args._UseNativeAgent;
		ReviewSkills = Args._ReviewSkills;
		OpenUpdates = Args._OpenUpdates;
        Journey = Args._Journey;
        const TWeakPtr<SNativeMCPSettings> Weak = SharedThis(this);
        const auto& Style = FNativeChatStyle::Get();
        Layout = MakeShared<FNativeFirstUseLayout>();
        const auto Bar = SNew(SScrollBar).Thickness(FVector2D(NativeFirstUseScrollbarThickness));
        // The FArguments form of ScrollbarDisabledVisibility is UE 5.8-only; the setter exists on 5.5+.
        Bar->SetScrollbarDisabledVisibility(EVisibility::Hidden);
        static const FScrollBoxStyle ScrollAppearance = FScrollBoxStyle(Style.ComposerScroll)
            .SetVerticalScrolledContentPadding(FMargin(0));
        PageBody = SNew(SBox);
        JourneyDetails = SNew(SBox);
        const auto Scrolling = SAssignNew(Scroll,SScrollBox).Tag("NativeSettings.MCP.Scroll")
            .Style(&ScrollAppearance).ExternalScrollbar(Bar)
            .ScrollWhenFocusChanges(EScrollWhenFocusChanges::InstantScroll)
        + SScrollBox::Slot().HAlign(HAlign_Center)
        [SNew(SBox).WidthOverride_Lambda([State = Layout]
            { return State->ContentWidth > 0.f ? State->ContentWidth : FNativeChatDesign::JourneyWidth; })[PageBody.ToSharedRef()]];
        // This page fills NativeSettings.Body. Keep the viewport outside the
        // auto-height scroll content so the inset uses the available page height.
        ChildSlot[MakeNativeFirstUseViewport(SNew(SHorizontalBox)
            + SHorizontalBox::Slot().FillWidth(1)[Scrolling]
            + SHorizontalBox::Slot().AutoWidth().Padding(NativeFirstUseScrollbarMargin,0)
            [SNew(SBox).WidthOverride(NativeFirstUseScrollbarThickness)[Bar]],
            Layout.ToSharedRef(), FNativeChatDesign::JourneyWidth, TAttribute<float>::CreateLambda([Weak]
                { const auto Self = Weak.Pin(); return Self && Self->CurrentPage == 0 ? .2f : 0.f; }))];
        ShowPage(0);
    }
    ~SNativeMCPSettings() override { Shutdown(); }
    void Shutdown()
    {
        if (bStopped) return;
        bStopped = true; NativeAgentAction.Unbind();
        if (Onboarding) ShutdownNativeOnboarding(Onboarding.ToSharedRef());
        if (Journey) Journey->Suspend();
        Onboarding.Reset();
        if (Management) ShutdownNativeClientConnections(Management.ToSharedRef());
        Management.Reset();
        Wake.Stop();
        SetEnabled(false);
    }
private:
    TSharedRef<SWidget> PageAction(FText Label, FName ControlTag, int32 Page)
    {
        const TWeakPtr<SNativeMCPSettings> Weak = SharedThis(this);
        FNativeDesignAction A; A.Label = Label; A.Tag = ControlTag;
        A.Icon = Page == 0 ? ENativeDesignIcon::ArrowLeft : ENativeDesignIcon::ArrowRight;
        A.OnClicked = FOnClicked::CreateLambda([Weak, Page, Generation = PageGeneration]
        { if (const auto Self = Weak.Pin()) if (Self->PageGeneration == Generation) Self->ShowPage(Page); return FReply::Handled(); });
        return MakeNativeDesignAction(MoveTemp(A));
    }
    void ShowPage(int32 Page)
    {
        if (bStopped) return;
        const auto KeepAlive = SharedThis(this);
        ++PageGeneration; CurrentPage = Page;
        if (Onboarding) ShutdownNativeOnboarding(Onboarding.ToSharedRef());
        Onboarding.Reset();
        if (Management) ShutdownNativeClientConnections(Management.ToSharedRef());
        Management.Reset();
        JourneyDetails->SetContent(SNullWidget::NullWidget);
        PageBody->SetContent(SNullWidget::NullWidget);
        if (Page == 0)
        {
            PageBody->SetContent(SNew(SVerticalBox)
                + SVerticalBox::Slot().AutoHeight()[ClientSetupPanel(UseNativeChat)]
                + SVerticalBox::Slot().AutoHeight().Padding(0,24,0,0)[MakeNativeDesignDetails(SNew(SVerticalBox)
                    + SVerticalBox::Slot().AutoHeight()[JourneyDetails.ToSharedRef()]
                    + SVerticalBox::Slot().AutoHeight().Padding(0,12,0,0)[PageAction(LOCTEXT("ManageConnections223fb7", "Manage connections"), "NativeSettings.MCP.Management", 1)]
                    + SVerticalBox::Slot().AutoHeight().Padding(0,12,0,0)[PageAction(LOCTEXT("AdvancedConfigurationf7d73e", "Advanced configuration"), "NativeSettings.MCP.Advanced", 2)], "NativeSettings.MCP.Details")]);
        }
        else
        {
            TSharedRef<SWidget> Content = Page == 1 ? BuildManagement() : BuildAdvanced();
            PageBody->SetContent(SNew(SVerticalBox)
                + SVerticalBox::Slot().AutoHeight().Padding(0,0,0,16)[PageAction(LOCTEXT("Backb52b36", "Back"), "NativeSettings.MCP.Back", 0)]
                + SVerticalBox::Slot().AutoHeight()[Content]);
            if (Page == 2) Refresh();
        }
        Scroll->ScrollDescendantIntoView(nullptr, false); Scroll->ScrollToStart(); Wake.Request();
    }
    TSharedRef<SWidget> BuildAdvanced()
    {
        const TWeakPtr<SNativeMCPSettings> Weak = SharedThis(this);
        const auto& D = FNativeChatDesign::Get();
        const uint64 Generation = PageGeneration;
        const auto Current = TAttribute<bool>::CreateLambda([Weak, Generation]
        { const auto Self = Weak.Pin(); return Self && !Self->bStopped && Self->CurrentPage == 2 && Self->PageGeneration == Generation; });
        const auto Action = [this, Current](FText Label, FName ControlTag, FReply(SNativeMCPSettings::*Invoke)(), ENativeDesignEmphasis Emphasis)
        {
            FNativeDesignAction A; A.Label=Label; A.Tag=ControlTag; A.Emphasis=Emphasis; A.IsEnabled=Current;
            A.OnClicked=FOnClicked::CreateSP(this,Invoke); return MakeNativeDesignAction(MoveTemp(A));
        };
        FNativeDesignSwitch Auth; Auth.Label=LOCTEXT("IncludeToken141ea9", "Include token"); Auth.Tag="NativeSettings.MCP.IncludeAuthentication"; Auth.IsEnabled=Current;
        Auth.IsChecked=TAttribute<ECheckBoxState>::CreateLambda([Weak] { const auto Self=Weak.Pin(); return Self && Self->bIncludeAuthentication ? ECheckBoxState::Checked : ECheckBoxState::Unchecked; });
        Auth.OnChanged=FOnCheckStateChanged::CreateLambda([Weak,Current](ECheckBoxState State)
        { if (Current.Get()) if (const auto Self=Weak.Pin()) { Self->bIncludeAuthentication=State==ECheckBoxState::Checked; Self->UpdatePreview(); } });
        const auto Picker=SNew(SComboButton).ButtonStyle(&D.SecondaryButton).ContentPadding(FMargin(12,6)).IsEnabled(Current)
            .Tag("NativeSettings.MCP.Client").OnGetMenuContent(this,&SNativeMCPSettings::ClientMenu)
            .ButtonContent()[SNew(STextBlock).Font(D.BodyFont).OverflowPolicy(ETextOverflowPolicy::Ellipsis)
                .Text_Lambda([Weak] { const auto Self=Weak.Pin(); return Self ? FText::FromString(NativeMCPClientInfo(Self->Client).Title) : FText::GetEmpty(); })];
        const auto Copy=Action(LOCTEXT("CopyConfiguration70453c", "Copy configuration"), "NativeSettings.MCP.CopyConfig", &SNativeMCPSettings::CopyConfig, ENativeDesignEmphasis::Primary);
        Copy->SetEnabled(TAttribute<bool>::CreateLambda([Weak,Current] { const auto Self=Weak.Pin(); return Current.Get() && Self && Self->Endpoint.bRunning; }));
        FNativeDesignAction RefreshAction; RefreshAction.Label=LOCTEXT("Refresh56e3ba", "Refresh"); RefreshAction.Tag="NativeSettings.MCP.Refresh";
        RefreshAction.Icon=ENativeDesignIcon::Search; RefreshAction.IsEnabled=Current;
        RefreshAction.OnClicked=FOnClicked::CreateLambda([Weak,Current] { if (Current.Get()) if (const auto Self=Weak.Pin()) Self->Refresh(); return FReply::Handled(); });
        return SNew(SVerticalBox)
        + SVerticalBox::Slot().AutoHeight()[MakeNativeDesignHeading(LOCTEXT("ManualConnection21433d", "Manual connection"),LOCTEXT("UseACompatibleMcpClientb0605d", "Use a compatible MCP client."),ENativeDesignIcon::Connect)]
        + SVerticalBox::Slot().AutoHeight().Padding(0,12)[MakeNativeDesignStatusChip(
            SAssignNew(ServerStatus,STextBlock).Font(D.HelperFont).Tag("NativeSettings.MCP.ServerStatus"),
            TAttribute<ENativeDesignIcon>::CreateLambda([Weak] { const auto Self=Weak.Pin(); return Self && Self->Endpoint.bRunning ? ENativeDesignIcon::Check : ENativeDesignIcon::Warning; }))]
        + SVerticalBox::Slot().AutoHeight()[MakeNativeDesignGroup({
            MakeNativeDesignSettingRow(LOCTEXT("Client1bdd79", "Client"),LOCTEXT("ConfigurationFormatefa789", "Configuration format"),Picker,ENativeDesignIcon::Desktop,ENativeDesignSettingLayout::SingleLineHorizontal),
            MakeNativeDesignSettingRow(LOCTEXT("IncludeToken141ea9", "Include token"),LOCTEXT("OnlyIfRequired6259c9", "Only if required"),MakeNativeDesignSwitch(MoveTemp(Auth)),ENativeDesignIcon::None,ENativeDesignSettingLayout::SingleLineHorizontal)})]
        + SVerticalBox::Slot().AutoHeight().Padding(0,16,0,0)[Copy]
        + SVerticalBox::Slot().AutoHeight().Padding(0,12)[MakeNativeDesignActionGroup(MakeNativeDesignAction(MoveTemp(RefreshAction)),
            Action(LOCTEXT("ClientDocsd1e6c7", "Client docs"),"NativeSettings.MCP.Docs",&SNativeMCPSettings::OpenDocs,ENativeDesignEmphasis::Secondary),SNullWidget::NullWidget)]
        + SVerticalBox::Slot().AutoHeight()[SAssignNew(ActionStatus,STextBlock).Font(D.HelperFont).AutoWrapText(true).Tag("NativeSettings.MCP.ActionStatus")]
        + SVerticalBox::Slot().AutoHeight().Padding(0,12,0,0)[MakeNativeDesignDetails(SNew(SVerticalBox)
            + SVerticalBox::Slot().AutoHeight()[SAssignNew(ConfigPath,STextBlock).Font(D.HelperFont).AutoWrapText(true)]
            + SVerticalBox::Slot().AutoHeight().Padding(0,8)[SAssignNew(Instructions,STextBlock).Font(D.HelperFont).AutoWrapText(true)]
            + SVerticalBox::Slot().AutoHeight()[SNew(SBox).HeightOverride(220)
                [SAssignNew(Preview,SMultiLineEditableTextBox).Font(FNativeChatStyle::Get().CodeFont).IsReadOnly(true).AutoWrapText(true)
                    .SelectAllTextWhenFocused(false).ClearTextSelectionOnFocusLoss(false).Tag("NativeSettings.MCP.ConfigPreview")]]
            + SVerticalBox::Slot().AutoHeight().Padding(0,12)[EndpointRow(LOCTEXT("HttpEndpoint30080c", "HTTP endpoint"),0,"NativeSettings.MCP.CopyPrimary")]
            + SVerticalBox::Slot().AutoHeight()[EndpointRow(LOCTEXT("LocalhostAlias760f28", "Localhost alias"),1,"NativeSettings.MCP.CopyLocalhost")]
            + SVerticalBox::Slot().AutoHeight().Padding(0,12)[EndpointRow(LOCTEXT("LegacySsef0eb12", "Legacy SSE"),2,"NativeSettings.MCP.CopySSE")]
            + SVerticalBox::Slot().AutoHeight()[SNew(STextBlock).Font(D.HelperFont).AutoWrapText(true)
                .Text(LOCTEXT("MergeThisEntryToPreserveOtherServersTheOptionalTokenStaysHiddenUa002c6", "Merge this entry to preserve other servers. The optional token stays hidden until copied and changes when Unreal restarts."))],"NativeSettings.MCP.AdvancedDetails")];
    }
    TSharedRef<SWidget> ClientSetupPanel(FSimpleDelegate NativeChatAction)
    {
        if (!Journey) Journey = CreateNativeOnboardingJourney(CaptureNativeOnboardingProject());
        FNativeOnboardingActions Actions;
#if WITH_DEV_AUTOMATION_TESTS
        if (EndpointOverride) Actions.InstallationsForTest = TArray<NeoStackClientReadiness::FSnapshot>{};
#endif
        Actions.SetDetailsContent = [Weak = TWeakPtr<SNativeMCPSettings>(SharedThis(this))](TSharedRef<SWidget> Content)
        { if (const auto Self = Weak.Pin()) Self->JourneyDetails->SetContent(Content); };
        Actions.ContentWidth = TAttribute<float>::CreateLambda([State = Layout]
            { return State->ContentWidth > 0.f ? State->ContentWidth : FNativeChatDesign::JourneyWidth; });
        const TWeakPtr<SNativeMCPSettings> Weak = SharedThis(this);
        Actions.IsCurrent = TAttribute<bool>::CreateLambda([Weak]
        { const auto Self = Weak.Pin(); return Self && !Self->bStopped; });
        Actions.UseNativeChat = MoveTemp(NativeChatAction);
        Actions.UseNativeAgent = FOnNativeOnboardingAgent::CreateLambda([Weak](const FString& Id,FText& Error)
        {
            const auto Self=Weak.Pin(); if (!Self || Self->bStopped) return false;
            if (Self->NativeAgentAction.IsBound()) return Self->NativeAgentAction.Execute(Id,Error);
#if WITH_DEV_AUTOMATION_TESTS
            if (Self->EndpointOverride.IsSet()) { Error=LOCTEXT("NoFixtureAccountActionWasSupplied493617", "No fixture account action was supplied."); return false; }
#endif
            return OpenNativeAccountSetup(Id,Error,Self.ToSharedRef());
        });
		Actions.ReviewSkills = ReviewSkills;
		Actions.OpenUpdates = OpenUpdates;
        Actions.Reveal = [Weak](const TSharedRef<SWidget>& Widget)
        { if (const auto Self = Weak.Pin()) if (!Self->bStopped) Self->Scroll->ScrollDescendantIntoView(Widget, false); };
        Actions.ReturnLater = FSimpleDelegate::CreateLambda([Weak]
        {
            if (const auto Self = Weak.Pin()) if (!Self->bStopped)
            {
                Self->Journey->Pause(Self->Journey->Target());
                Self->Wake.Request();
            }
        });
        Onboarding = BuildNativeOnboarding(Journey.ToSharedRef(), MoveTemp(Actions));
        return Onboarding.ToSharedRef();
    }
    TSharedRef<SWidget> BuildManagement()
    {
#if WITH_DEV_AUTOMATION_TESTS
            if (EndpointOverride)
            {
                FNativeClientConnectionsFixture Fixture;
                Management = BuildNativeClientConnectionsForTest(MoveTemp(Fixture));
            }
            else
#endif
			{
				FNativeClientGuidance Guidance; Guidance.ReviewSkills = Guidance.Project.ReviewSkills = ReviewSkills;
				Guidance.OpenUpdates = Guidance.Project.OpenUpdates = Guidance.Desktop.OpenUpdates = OpenUpdates;
				Management = BuildNativeClientConnectionsSettings(UseNativeChat, MoveTemp(Guidance));
			}
        return Management.ToSharedRef();
    }
    FNativeMCPEndpoint ReadEndpoint() const
    {
        if (EndpointOverride) return EndpointOverride.GetValue();
        const UACPSettings* Settings = UACPSettings::Get();
        const auto& Server = FMCPServer::Get();
        return ResolveNativeMCPEndpoint(Server.IsRunning(), Server.GetPort(), Settings ? Settings->MCPServerPort : 9315);
    }
    void Refresh()
    {
        if (bStopped || CurrentPage != 2) return;
        Endpoint = ReadEndpoint(); ServerStatus->SetText((Endpoint.bRunning ? LOCTEXT("ReadyToConnect1e4a35", "Ready to connect") : LOCTEXT("ServerUnavailable533de4", "Server unavailable")));
        ServerStatus->SetToolTipText(Endpoint.Status);
        ActionStatus->SetText(FText::GetEmpty()); UpdatePreview();
    }
    FString EndpointUrl(int32 Kind) const { return Kind == 0 ? Endpoint.PrimaryUrl : Kind == 1 ? Endpoint.LocalhostUrl : Endpoint.LegacySseUrl; }
    TSharedRef<SWidget> EndpointRow(FText Label, int32 Kind, FName ControlTag)
    {
        const TWeakPtr<SNativeMCPSettings> Weak = SharedThis(this);
        const uint64 Generation=PageGeneration;
        FNativeDesignAction Copy; Copy.Label=LOCTEXT("Copyaf74f7", "Copy"); Copy.Tag=ControlTag;
        Copy.IsEnabled=TAttribute<bool>::CreateLambda([Weak,Generation] { const auto Self=Weak.Pin(); return Self && !Self->bStopped && Self->CurrentPage==2 && Self->PageGeneration==Generation && Self->Endpoint.bRunning; });
        Copy.OnClicked=FOnClicked::CreateLambda([Weak,Generation,Kind]
        { if (const auto Self=Weak.Pin()) if (!Self->bStopped && Self->CurrentPage==2 && Self->PageGeneration==Generation)
            { Self->Refresh(); if (Self->Endpoint.bRunning) { FPlatformApplicationMisc::ClipboardCopy(*Self->EndpointUrl(Kind)); Self->ActionStatus->SetText(LOCTEXT("EndpointCopied6d4f2d", "Endpoint copied.")); Self->Wake.Request(); } } return FReply::Handled(); });
        return MakeNativeDesignSettingRow(Label,FText::GetEmpty(),MakeNativeDesignAction(MoveTemp(Copy)),ENativeDesignIcon::None,ENativeDesignSettingLayout::SingleLineHorizontal);
    }
    TSharedRef<SWidget> ClientMenu()
    {
        if (bStopped || CurrentPage != 2) return SNullWidget::NullWidget;
        FMenuBuilder Menu(true, nullptr);
        for (const auto Value : {ENativeMCPClient::Cursor, ENativeMCPClient::VSCode, ENativeMCPClient::CopilotCLI})
            Menu.AddMenuEntry(FText::FromString(NativeMCPClientInfo(Value).Title), FText::GetEmpty(), FSlateIcon(),
                FUIAction(FExecuteAction::CreateSP(this, &SNativeMCPSettings::SelectClient, Value)));
        return Menu.MakeWidget();
    }
    void SelectClient(ENativeMCPClient Value) { if (bStopped || CurrentPage != 2) return; Client = Value; ActionStatus->SetText(FText::GetEmpty()); UpdatePreview(); }
    void UpdatePreview()
    {
        if (bStopped || CurrentPage != 2) return;
        const auto Info = NativeMCPClientInfo(Client);
        ConfigPath->SetText(Info.ConfigPath); Instructions->SetText(Info.Instructions);
        FString Config, Error; BuildNativeMCPClientPreview(Client, Endpoint, bIncludeAuthentication, Config, Error);
        Preview->SetText(FText::FromString(Config.IsEmpty() ? Error : Config)); Wake.Request();
    }
    FReply CopyConfig()
    {
        if (bStopped || CurrentPage != 2) return FReply::Handled();
        Refresh(); FString Config, Error;
        // Token lifetime stays inside this explicit action. Neither status nor
        // preview receives the credential-bearing clipboard payload.
        const FString Token = !bIncludeAuthentication ? FString() : EndpointOverride ? TEXT("fixture-editor-token") : FMCPServer::Get().GetAuthToken();
        if (bIncludeAuthentication && Token.IsEmpty()) Error = LOCTEXT("TheEditorTokenIsUnavailableRefreshAfterTheServerHasStart7e6d0a", "The editor token is unavailable. Refresh after the server has started.").ToString();
        else if (BuildNativeMCPClientConfig(Client, Endpoint, Token, Config, Error))
        {
            FPlatformApplicationMisc::ClipboardCopy(*Config);
            ActionStatus->SetText((bIncludeAuthentication ? LOCTEXT("ConfigurationCopiedWithThisEditorSAuthenticationTokenbc40cd", "Configuration copied with this editor's authentication token.") : LOCTEXT("ConfigurationCopied8690c1", "Configuration copied.")));
        }
        if (!Error.IsEmpty()) ActionStatus->SetText(FText::FromString(Error));
        Wake.Request(); return FReply::Handled();
    }
    FReply OpenDocs()
    {
        if (bStopped || CurrentPage != 2) return FReply::Handled();
        FString Error; NeoStackUrl::Open(NativeMCPClientInfo(Client).DocsUrl, &Error);
        ActionStatus->SetText((Error.IsEmpty() ? LOCTEXT("ClientDocumentationOpeneddf30db", "Client documentation opened.") : LOCTEXT("CouldNotOpenTheBrowserTryAgain3e1f88", "Could not open the browser. Try again.")));
        Wake.Request(); return FReply::Handled();
    }
    FNativeMCPEndpoint Endpoint;
    TOptional<FNativeMCPEndpoint> EndpointOverride;
    ENativeMCPClient Client = ENativeMCPClient::Cursor;
    bool bIncludeAuthentication = false;
    bool bStopped = false;
    FSimpleDelegate UseNativeChat;
    FOnNativeOnboardingAgent NativeAgentAction;
	FSimpleDelegate ReviewSkills, OpenUpdates;
    TSharedPtr<FNativeOnboardingJourney> Journey;
    TSharedPtr<SWidget> Onboarding, Management;
    int32 CurrentPage = 0;
    uint64 PageGeneration = 0;
    TSharedPtr<SBox> PageBody, JourneyDetails;
    TSharedPtr<SScrollBox> Scroll;
    TSharedPtr<FNativeFirstUseLayout> Layout;
    FNativeSettingsWake Wake{*this};
    TSharedPtr<STextBlock> ServerStatus, ConfigPath, Instructions, ActionStatus;
    TSharedPtr<SMultiLineEditableTextBox> Preview;
};

TSharedRef<SWidget> BuildNativeMCPSettings(FSimpleDelegate UseNativeChat, TSharedPtr<FNativeOnboardingJourney> Journey,
	FSimpleDelegate ReviewSkills, FSimpleDelegate OpenUpdates)
{ return SNew(SNativeMCPSettings).UseNativeChat(MoveTemp(UseNativeChat)).Journey(MoveTemp(Journey))
	.ReviewSkills(MoveTemp(ReviewSkills)).OpenUpdates(MoveTemp(OpenUpdates)).Tag("NativeSettings.Content.MCP"); }
void ShutdownNativeMCPSettings(const TSharedRef<SWidget>& Widget)
{ StaticCastSharedRef<SNativeMCPSettings>(Widget)->Shutdown(); }
#if WITH_DEV_AUTOMATION_TESTS
TSharedRef<SWidget> BuildNativeMCPSettingsForTest(const FNativeMCPEndpoint& Endpoint,FOnNativeOnboardingAgent UseNativeAgent)
{
    return SNew(SNativeMCPSettings).EndpointOverride(Endpoint).UseNativeAgent(MoveTemp(UseNativeAgent)).Tag("NativeSettings.Content.MCP");
}
#endif
}

#undef LOCTEXT_NAMESPACE
