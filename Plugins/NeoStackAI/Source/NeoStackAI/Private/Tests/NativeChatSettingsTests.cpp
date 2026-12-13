// Copyright 2026 Betide Studio. All Rights Reserved.
#include "Misc/AutomationTest.h"
#include "AgentRuntime/RegistryAgentSetup.h"
#include "NativeChat/NativeChatProviderSettings.h"
#include "ACPRegistryClient.h"
#include "NativeChat/NativeSettingsWake.h"
#include "Framework/Application/SlateApplication.h"
#include "Widgets/Layout/SBox.h"
#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeSettingsWakeTest, "NeoStack.NativeChat.Settings.EventOwnedWake", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeSettingsWakeTest::RunTest(const FString&)
{
	if (!FSlateApplication::IsInitialized()) { AddError(TEXT("Slate must be initialized.")); return false; }
	auto Widget = SNew(SBox);
	NeoStackNativeChat::FNativeSettingsWake Wake(*Widget);
	TestFalse(TEXT("No idle timer"), Wake.IsPending());
	Wake.Request(); Wake.Request();
	TestTrue(TEXT("Coalesced event wake is registered"), Wake.IsPending());
	Wake.Stop();
	TestFalse(TEXT("Explicit teardown unregisters wake"), Wake.IsPending());
	{ NeoStackNativeChat::FNativeSettingsWake Temporary(*Widget); Temporary.Request(); }
	return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeChatProviderEndpointTest, "NeoStack.NativeChat.Settings.ProviderEndpoint", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeChatProviderEndpointTest::RunTest(const FString&)
{
	FString Error;
	using namespace NeoStackNativeChat;
	TestTrue(TEXT("Default override is allowed"), ValidateProviderEndpoint(TEXT(""), true, Error));
	TestFalse(TEXT("Custom endpoint is required"), ValidateProviderEndpoint(TEXT(""), false, Error));
	TestTrue(TEXT("Local provider is supported"), ValidateProviderEndpoint(TEXT("http://localhost:11434/v1"), false, Error));
	TestTrue(TEXT("Remote HTTPS endpoint"), ValidateProviderEndpoint(TEXT("https://example.com/v1"), false, Error));
	for (const FString& Invalid : { FString(TEXT("http://:")), FString(TEXT("http://localhost:")), FString(TEXT("http://localhost:0")), FString(TEXT("http://localhost:65536")), FString(TEXT("http://localhost:abc")), FString(TEXT("http://999.1.2.3")), FString(TEXT("https://-bad.example")) })
		TestFalse(TEXT("Invalid authority rejected"), ValidateProviderEndpoint(Invalid, false, Error));
	for (const FString& Invalid : { FString(TEXT("file:///tmp/key")), FString(TEXT("https://")), FString(TEXT("https://user:secret@example.com")), FString(TEXT("https://example.com?api_key=secret")), FString(TEXT("https://exa mple.com")) })
		TestFalse(TEXT("Invalid endpoint rejected without echoing credentials"), ValidateProviderEndpoint(Invalid, false, Error));
	return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeChatAgentSetupSupportTest, "NeoStack.NativeChat.Settings.AgentDistribution", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeChatAgentSetupSupportTest::RunTest(const FString&)
{
	using namespace NeoStackAgentSetup;
	TestTrue(TEXT("Managed built-in works before catalog load"), IsRegistryAgentLaunchable(TEXT("claude-acp"), nullptr, TEXT("windows-x86_64")));
	TestFalse(TEXT("Unknown agent is not launchable"), IsRegistryAgentLaunchable(TEXT("unknown"), nullptr, TEXT("windows-x86_64")));
	FACPRegistryAgent Agent;
	Agent.Distribution.UvxPackage = TEXT("fixture");
	TestFalse(TEXT("uvx-only is not incorrectly advertised as supported"), IsRegistryAgentLaunchable(TEXT("fixture"), &Agent, TEXT("windows-x86_64")));
	Agent.Distribution.NpxPackage = TEXT("fixture");
	TestTrue(TEXT("npx is supported"), IsRegistryAgentLaunchable(TEXT("fixture"), &Agent, TEXT("windows-x86_64")));
	return true;
}
#endif
