// Copyright 2026 Betide Studio. All Rights Reserved.
#include "NativeChat/NativeChatMCPSettings.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Dom/JsonObject.h"
#include "Framework/Application/SlateApplication.h"
#include "Misc/AutomationTest.h"
#include "Layout/ArrangedChildren.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SMultiLineEditableTextBox.h"
#include "Widgets/Layout/SExpandableArea.h"
#include "Widgets/Text/SMultiLineEditableText.h"
#include "Widgets/Text/STextBlock.h"

namespace NeoStackNativeChat
{
namespace
{
TSharedPtr<SWidget> FindMCPWidget(const TSharedRef<SWidget>& Root, FName Tag, const FString& Type = FString())
{
    if ((!Tag.IsNone() && Root->GetTag() == Tag) || (!Type.IsEmpty() && Root->GetTypeAsString() == Type)) return Root;
    FChildren* Children = Root->GetChildren();
    for (int32 Index = 0; Index < Children->Num(); ++Index)
        if (auto Found = FindMCPWidget(Children->GetChildAt(Index), Tag, Type)) return Found;
    return nullptr;
}
TSharedPtr<FJsonObject> ParseMCPServer(const FString& Config, const FString& RootKey)
{
    TSharedPtr<FJsonObject> Root;
    if (!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Config), Root) || !Root) return nullptr;
    const TSharedPtr<FJsonObject>* Servers = nullptr;
    const TSharedPtr<FJsonObject>* Server = nullptr;
    if (!Root->TryGetObjectField(RootKey, Servers) || !Servers || !Servers->IsValid()
        || !(*Servers)->TryGetObjectField(TEXT("unreal-editor"), Server) || !Server) return nullptr;
    return *Server;
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeMCPConfigTest, "NeoStack.NativeChat.Settings.MCPConfig",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeMCPConfigTest::RunTest(const FString&)
{
    auto Endpoint = ResolveNativeMCPEndpoint(true, 9472, 9315);
    TestTrue(TEXT("Reported running server is usable"), Endpoint.bRunning);
    TestEqual(TEXT("Live scanned port wins over preferred port"), Endpoint.Port, 9472);
    TestEqual(TEXT("Primary endpoint uses IPv4 loopback"), Endpoint.PrimaryUrl, FString(TEXT("http://127.0.0.1:9472/mcp")));
    TestEqual(TEXT("Alternate endpoint preserves the same live port"), Endpoint.LocalhostUrl, FString(TEXT("http://localhost:9472/mcp")));
    TestEqual(TEXT("Legacy endpoint uses the actual SSE route"), Endpoint.LegacySseUrl, FString(TEXT("http://127.0.0.1:9472/sse")));
    TestTrue(TEXT("Status reports the live port"), Endpoint.Status.ToString().Contains(TEXT("9472")));
    for (const auto Client : {ENativeMCPClient::Cursor, ENativeMCPClient::VSCode, ENativeMCPClient::CopilotCLI})
    {
        FString Config, Error;
        TestTrue(TEXT("Every legacy client gets a valid copyable config"), BuildNativeMCPClientConfig(Client, Endpoint, FString(), Config, Error));
        const auto Server = ParseMCPServer(Config, Client == ENativeMCPClient::VSCode ? TEXT("servers") : TEXT("mcpServers"));
        if (!TestTrue(TEXT("Client-specific schema contains the Unreal server"), Server.IsValid())) return false;
        TestEqual(TEXT("Every client configuration uses the live endpoint"), Server->GetStringField(TEXT("url")), Endpoint.PrimaryUrl);
        TestFalse(TEXT("Default local configuration does not include credentials"), Server->HasField(TEXT("headers")));
        TestFalse(TEXT("HTTP configuration cannot launch a subprocess"), Server->HasField(TEXT("command")) || Server->HasField(TEXT("args")));
        if (Client != ENativeMCPClient::Cursor) TestEqual(TEXT("Typed HTTP clients use the HTTP transport"), Server->GetStringField(TEXT("type")), FString(TEXT("http")));
        if (Client == ENativeMCPClient::CopilotCLI)
        {
            const TArray<TSharedPtr<FJsonValue>>* Tools = nullptr;
            TestTrue(TEXT("Copilot CLI retains the required tools wildcard"), Server->TryGetArrayField(TEXT("tools"), Tools)
                && Tools && Tools->Num() == 1 && (*Tools)[0]->AsString() == TEXT("*"));
        }
        const auto Info = NativeMCPClientInfo(Client);
        TestTrue(TEXT("Every supported client has instructions and a config location"), !Info.ConfigPath.IsEmpty() && !Info.Instructions.IsEmpty());
        TestTrue(TEXT("Documentation links use HTTPS"), Info.DocsUrl.StartsWith(TEXT("https://")));
    }

    const FString DummyToken = TEXT("test-only-secret-not-from-an-editor");
    FString Config, Error;
    TestTrue(TEXT("Explicit authenticated copy is supported"), BuildNativeMCPClientConfig(ENativeMCPClient::VSCode, Endpoint, DummyToken, Config, Error));
    auto Server = ParseMCPServer(Config, TEXT("servers"));
    const TSharedPtr<FJsonObject>* Headers = nullptr;
    if (!TestTrue(TEXT("Authenticated copy includes a header object"), Server && Server->TryGetObjectField(TEXT("headers"), Headers) && Headers && Headers->IsValid())) return false;
    TestEqual(TEXT("Only the explicit copy payload includes the requested token"), (*Headers)->GetStringField(TEXT("Authorization")), TEXT("Bearer ") + DummyToken);
    TestTrue(TEXT("Authenticated preview is independently generated"), BuildNativeMCPClientPreview(ENativeMCPClient::VSCode, Endpoint, true, Config, Error));
    TestFalse(TEXT("Preview cannot contain the copied credential"), Config.Contains(DummyToken));
    TestTrue(TEXT("Preview labels the hidden current token"), Config.Contains(TEXT("<current editor token>")));
    Endpoint.PrimaryUrl = TEXT("https://untrusted.invalid/mcp");
    BuildNativeMCPClientConfig(ENativeMCPClient::VSCode, Endpoint, DummyToken, Config, Error);
    TestFalse(TEXT("A stale or edited snapshot cannot redirect authenticated config"), Config.Contains(TEXT("untrusted.invalid")));
    TestTrue(TEXT("Authenticated endpoint is reconstructed from the live port"), Config.Contains(TEXT("http://127.0.0.1:9472/mcp")));

    const auto Stopped = ResolveNativeMCPEndpoint(false, 9472, 9315);
    TestFalse(TEXT("A previous live port cannot imply the server is still running"), Stopped.bRunning);
    TestEqual(TEXT("Stopped status uses the configured preference"), Stopped.Port, 9315);
    TestFalse(TEXT("Stopped endpoint cannot generate a working-looking config"), BuildNativeMCPClientConfig(ENativeMCPClient::Cursor, Stopped, DummyToken, Config, Error));
    TestTrue(TEXT("Failed copy clears any earlier credential-bearing payload"), Config.IsEmpty() && !Error.IsEmpty());
    for (const int32 Port : {0, -1, 65536})
    {
        const auto Invalid = ResolveNativeMCPEndpoint(true, Port, 9315);
        TestFalse(TEXT("Invalid live port does not fall back to a potentially unrelated service"), Invalid.bRunning);
        TestTrue(TEXT("Invalid live port leaves endpoint unavailable"), Invalid.PrimaryUrl.IsEmpty());
    }
    const auto InvalidPreference = ResolveNativeMCPEndpoint(false, 0, 70000);
    TestTrue(TEXT("Invalid stopped configuration has no endpoint"), InvalidPreference.PrimaryUrl.IsEmpty());
    TestFalse(TEXT("Unknown client is rejected"), BuildNativeMCPClientConfig(static_cast<ENativeMCPClient>(255), ResolveNativeMCPEndpoint(true, 9472, 9315), DummyToken, Config, Error));
    TestTrue(TEXT("Unknown client failure also leaves no stale config"), Config.IsEmpty());
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeMCPPanelTest, "NeoStack.NativeChat.Settings.MCPPanel",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeMCPPanelTest::RunTest(const FString&)
{
    if (!TestTrue(TEXT("Slate is initialized"), FSlateApplication::IsInitialized())) return false;
    // The fixture never inspects actual settings/server state or invokes copy,
    // docs, client launch, connection or external configuration writes.
    auto Panel = BuildNativeMCPSettingsForTest(ResolveNativeMCPEndpoint(true, 9472, 9315));
    const auto Viewport = FindMCPWidget(Panel, TEXT("NativeChat.FirstUse.Viewport"));
    if (!TestTrue(TEXT("Connect apps uses the shared filling viewport"), Viewport.IsValid())) return false;
    for (const FVector2D Size : {FVector2D(320, 480), FVector2D(1024, 800)})
    {
        // Arrange the real root, not an isolated helper: an auto-height ancestor
        // would collapse the viewport and leave the journey with no scroll area.
        Panel->SlatePrepass(1.f);
        FArrangedChildren PageChildren(EVisibility::Visible);
        Panel->ArrangeChildren(FGeometry::MakeRoot(Size, FSlateLayoutTransform()), PageChildren);
        if (!TestEqual(TEXT("Page owns one filling viewport"), PageChildren.Num(), 1)) return false;
        TestTrue(TEXT("Viewport gets the entire page allocation"), PageChildren[0].Geometry.GetLocalSize().Equals(Size, .1f));
        FArrangedChildren ScrollChildren(EVisibility::Visible);
        Viewport->ArrangeChildren(PageChildren[0].Geometry, ScrollChildren);
        if (!TestEqual(TEXT("Viewport retains its scroll container"), ScrollChildren.Num(), 1)) return false;
        TestTrue(TEXT("Journey starts one fifth down the current viewport"),
            FMath::IsNearlyEqual(ScrollChildren[0].Geometry.GetAbsolutePosition().Y, Size.Y * .2, .1));
        TestTrue(TEXT("Remaining height stays available for scrolling"),
            FMath::IsNearlyEqual(ScrollChildren[0].Geometry.GetLocalSize().Y, Size.Y * .8, .1));
    }
    TestTrue(TEXT("Management remains reachable in the scroll content"),
        FindMCPWidget(Panel, TEXT("NativeSettings.MCP.Management")).IsValid());
    const auto Advanced = FindMCPWidget(Panel, TEXT("NativeSettings.MCP.Advanced"));
    if (!TestTrue(TEXT("Manual configuration is available under Advanced"), Advanced.IsValid())) return false;
    StaticCastSharedPtr<SButton>(Advanced)->SimulateClick();
    TestFalse(TEXT("Navigating to advanced retires the onboarding view"), FindMCPWidget(Panel, TEXT("NativeOnboarding.FindSetup")).IsValid());
    const auto Details = FindMCPWidget(Panel, TEXT("NativeSettings.MCP.AdvancedDetails"));
    if (!TestTrue(TEXT("Endpoint controls are available in the real Details disclosure"), Details.IsValid())) return false;
    StaticCastSharedPtr<SExpandableArea>(Details)->SetExpanded(true);
    // IsEnabled reads a cached TSlateAttribute in UE 5.8. This unattached
    // fixture must expose the controls before prepass evaluates their bindings.
    Panel->SlatePrepass(1.0f);
    const auto PreviewWidget = FindMCPWidget(Panel, TEXT("NativeSettings.MCP.ConfigPreview"));
    const auto IncludeWidget = FindMCPWidget(Panel, TEXT("NativeSettings.MCP.IncludeAuthentication"));
    const auto EditorWidget = FindMCPWidget(Panel, NAME_None, TEXT("SMultiLineEditableText"));
    if (!TestTrue(TEXT("Real panel exposes its preview and authentication option"), PreviewWidget && IncludeWidget && EditorWidget)) return false;
    const auto Preview = StaticCastSharedPtr<SMultiLineEditableTextBox>(PreviewWidget);
    const auto Editor = StaticCastSharedPtr<SMultiLineEditableText>(EditorWidget);
    TestTrue(TEXT("Configuration preview is selectable and read-only"), Editor->IsTextReadOnly());
    TestTrue(TEXT("Fixture displays its supplied port"), Preview->GetText().ToString().Contains(TEXT("9472")));
    StaticCastSharedPtr<SCheckBox>(IncludeWidget)->ToggleCheckedState();
    TestTrue(TEXT("Authentication option updates the preview"), Preview->GetText().ToString().Contains(TEXT("<current editor token>")));
    TestFalse(TEXT("Even the fixture secret is never assigned to the preview"), Preview->GetText().ToString().Contains(TEXT("fixture-editor-token")));
    for (const FName Tag : {FName("NativeSettings.MCP.CopyPrimary"), FName("NativeSettings.MCP.CopyLocalhost"), FName("NativeSettings.MCP.CopySSE"), FName("NativeSettings.MCP.CopyConfig")})
    {
        const auto Button = FindMCPWidget(Panel, Tag);
        TestTrue(TEXT("Running endpoint has an enabled explicit copy action"), Button && Button->IsEnabled());
    }
    auto StoppedPanel = BuildNativeMCPSettingsForTest(ResolveNativeMCPEndpoint(false, 9472, 9315));
    const auto StoppedAdvanced = FindMCPWidget(StoppedPanel, TEXT("NativeSettings.MCP.Advanced"));
    if (!TestTrue(TEXT("Advanced remains accessible while server is stopped"), StoppedAdvanced.IsValid())) return false;
    StaticCastSharedPtr<SButton>(StoppedAdvanced)->SimulateClick();
    const auto StoppedDetails = FindMCPWidget(StoppedPanel, TEXT("NativeSettings.MCP.AdvancedDetails"));
    if (!TestTrue(TEXT("Stopped endpoint retains its Details disclosure"), StoppedDetails.IsValid())) return false;
    StaticCastSharedPtr<SExpandableArea>(StoppedDetails)->SetExpanded(true);
    StoppedPanel->SlatePrepass(1.0f);
    for (const FName Tag : {FName("NativeSettings.MCP.CopyPrimary"), FName("NativeSettings.MCP.CopyLocalhost"), FName("NativeSettings.MCP.CopySSE"), FName("NativeSettings.MCP.CopyConfig")})
    {
        const auto Button = FindMCPWidget(StoppedPanel, Tag);
        TestTrue(TEXT("Stopped endpoint disables stale copy actions"), Button && !Button->IsEnabled());
    }
    const auto StatusWidget = FindMCPWidget(StoppedPanel, TEXT("NativeSettings.MCP.ServerStatus"));
    TestTrue(TEXT("Stopped state provides a concise status"), StatusWidget && StaticCastSharedPtr<STextBlock>(StatusWidget)->GetText().ToString() == TEXT("Server unavailable"));
    const auto Back = StaticCastSharedPtr<SButton>(FindMCPWidget(Panel, TEXT("NativeSettings.MCP.Back")));
    if (!TestTrue(TEXT("Advanced has an explicit return action"), Back.IsValid())) return false;
    Back->SimulateClick();
    TestTrue(TEXT("Return rebuilds the owned journey"), FindMCPWidget(Panel, TEXT("NativeOnboarding.FindSetup")).IsValid());
    StaticCastSharedPtr<SButton>(Advanced)->SimulateClick();
    TestFalse(TEXT("Retained previous-visit navigation cannot reopen advanced"), FindMCPWidget(Panel, TEXT("NativeSettings.MCP.ConfigPreview")).IsValid());
    const auto Management = StaticCastSharedPtr<SButton>(FindMCPWidget(Panel, TEXT("NativeSettings.MCP.Management")));
    Management->SimulateClick();
    const auto Recheck = FindMCPWidget(Panel, TEXT("NativeSettings.Client.Recheck"));
    const auto RetiredManagement = FindMCPWidget(Panel, TEXT("NativeSettings.Client.Connections"));
    TestTrue(TEXT("Management opens the supported connection panel"), Recheck.IsValid());
    StaticCastSharedPtr<SButton>(FindMCPWidget(Panel, TEXT("NativeSettings.MCP.Back")))->SimulateClick();
    if (RetiredManagement) TestFalse(TEXT("Leaving management shuts down the retained connection view"), RetiredManagement->IsEnabled());
    ShutdownNativeMCPSettings(Panel); ShutdownNativeMCPSettings(StoppedPanel);
    return true;
}
}
#endif
