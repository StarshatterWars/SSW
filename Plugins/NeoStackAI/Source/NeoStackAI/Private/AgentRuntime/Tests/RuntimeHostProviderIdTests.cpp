// Copyright 2026 Betide Studio. All Rights Reserved.

#if WITH_DEV_AUTOMATION_TESTS

#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "ACPAgentManager.h"
#include "ACPTypes.h"
#include "AgentRuntime/RuntimeHostSessionBridge.h"

// The provider-id mapping is the plugin-side mirror of the runtime's provider
// registry: a wrong result silently launches the wrong adapter for a chat.
// These lock the built-in remap and the collision suffix that keeps a
// user-named agent from stealing a built-in provider id.

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FNeoStackRuntimeSanitizeProviderIdTest,
	"NeoStack.Runtime.ProviderId.Sanitize",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNeoStackRuntimeSanitizeProviderIdTest::RunTest(const FString& Parameters)
{
	TestEqual(TEXT("lowercases and dashes spaces"),
		FRuntimeHostSessionBridge::SanitizeProviderId(TEXT("Test Agent")), TEXT("test-agent"));
	TestEqual(TEXT("maps invalid chars to dash"),
		FRuntimeHostSessionBridge::SanitizeProviderId(TEXT("A/b\\c*d")), TEXT("a-b-c-d"));
	TestEqual(TEXT("keeps allowed punctuation"),
		FRuntimeHostSessionBridge::SanitizeProviderId(TEXT("my_agent.v2-x")), TEXT("my_agent.v2-x"));
	TestEqual(TEXT("empty falls back to 'agent'"),
		FRuntimeHostSessionBridge::SanitizeProviderId(TEXT("")), TEXT("agent"));

	// "Test Agent" and "Test-Agent" both sanitize to the same id — the caller
	// (WriteExtraAgentsFile) dedupes; here we just prove they collapse.
	TestEqual(TEXT("space and dash collapse the same"),
		FRuntimeHostSessionBridge::SanitizeProviderId(TEXT("Test Agent")),
		FRuntimeHostSessionBridge::SanitizeProviderId(TEXT("Test-Agent")));

	const FString Long = FString::ChrN(200, TEXT('a'));
	TestEqual(TEXT("truncates to 128"),
		FRuntimeHostSessionBridge::SanitizeProviderId(Long).Len(), 128);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FNeoStackRuntimeProviderIdMappingTest,
	"NeoStack.Runtime.ProviderId.Mapping",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNeoStackRuntimeProviderIdMappingTest::RunTest(const FString& Parameters)
{
	FACPAgentManager& AgentMgr = FACPAgentManager::Get();
	const FString Suffix = FGuid::NewGuid().ToString(EGuidFormats::Short);

	// Built-in registry ids remap to the runtime's provider ids.
	const FString ClaudeName = FString::Printf(TEXT("ProviderIdTest Claude %s"), *Suffix);
	{
		FACPAgentConfig Config;
		Config.AgentName = ClaudeName;
		Config.RegistryId = TEXT("claude-acp");
		AgentMgr.AddAgentConfig(Config);
	}
	const FString CodexName = FString::Printf(TEXT("ProviderIdTest Codex %s"), *Suffix);
	{
		FACPAgentConfig Config;
		Config.AgentName = CodexName;
		Config.RegistryId = TEXT("codex-acp");
		AgentMgr.AddAgentConfig(Config);
	}

	// A user-defined executable agent whose name sanitizes onto a built-in
	// provider id must be suffixed so it can't hijack that provider. The
	// candidates all sanitize to "claude-code" but no real install uses them,
	// so the preexisting-config guard cannot skip the collision assertion.
	static const TCHAR* ClashCandidates[] = {
		TEXT("Claude/Code"), TEXT("Claude\\Code"), TEXT("Claude*Code"), TEXT("Claude?Code"),
	};
	FString ClashName = ClashCandidates[0];
	bool bClashPreexisting = true;
	for (const TCHAR* Candidate : ClashCandidates)
	{
		if (!AgentMgr.HasAgentConfig(Candidate))
		{
			ClashName = Candidate;
			bClashPreexisting = false;
			break;
		}
	}
	if (bClashPreexisting)
	{
		AddWarning(TEXT("All clash-name candidates preexist; collision-suffix assertion skipped."));
	}
	else
	{
		FACPAgentConfig Config;
		Config.AgentName = ClashName;
		Config.ExecutablePath = TEXT("/usr/local/bin/my-claude");
		AgentMgr.AddAgentConfig(Config);
	}

	TestEqual(TEXT("claude-acp -> claude-code"),
		FRuntimeHostSessionBridge::ProviderIdForAgent(ClaudeName), TEXT("claude-code"));
	TestEqual(TEXT("codex-acp -> codex"),
		FRuntimeHostSessionBridge::ProviderIdForAgent(CodexName), TEXT("codex"));
	// If a real claude-acp agent is installed alongside the test's temp
	// config, the reverse map may legitimately pick either — assert it
	// resolves to SOME claude-acp config, not to a specific name.
	{
		const FString Resolved = FRuntimeHostSessionBridge::AgentNameForProvider(TEXT("claude-code"));
		FACPAgentConfig ResolvedConfig;
		TestTrue(TEXT("reverse maps claude-code to a claude-acp agent"),
			AgentMgr.GetAgentConfig(Resolved, ResolvedConfig)
				&& ResolvedConfig.RegistryId == TEXT("claude-acp"));
	}
	TestEqual(TEXT("unknown provider id passes through"),
		FRuntimeHostSessionBridge::AgentNameForProvider(TEXT("nonexistent-provider")),
		TEXT("nonexistent-provider"));

	if (!bClashPreexisting)
	{
		TestEqual(TEXT("executable agent named 'Claude Code' is suffixed off the built-in id"),
			FRuntimeHostSessionBridge::ProviderIdForAgent(ClashName), TEXT("claude-code-custom"));
		AgentMgr.RemoveAgentConfig(ClashName);
	}

	AgentMgr.RemoveAgentConfig(ClaudeName);
	AgentMgr.RemoveAgentConfig(CodexName);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
