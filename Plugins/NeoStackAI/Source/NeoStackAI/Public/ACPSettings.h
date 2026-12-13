// Copyright 2026 Betide Studio. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Engine/DeveloperSettings.h"
#include "ACPTypes.h"
#include "ACPSettings.generated.h"

/**
 * Agent configuration stored in settings
 */
USTRUCT(BlueprintType)
struct FACPAgentSettingsEntry
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, Category = "Agent")
	FString AgentName;

	UPROPERTY(EditAnywhere, Category = "Agent", meta = (FilePathFilter = "Executable files (*.exe)|*.exe|All files (*.*)|*.*"))
	FFilePath ExecutablePath;

	UPROPERTY(EditAnywhere, Category = "Agent")
	TArray<FString> Arguments;

	// Retained read-only: the fields keep their stored data, stay visible in any
	// details view, and the key keeps its password masking.
	UPROPERTY(VisibleAnywhere, Category = "Legacy (not used)", meta = (DisplayName = "Working Directory (stored only)",
		ToolTip = "Preserved for compatibility. The shared runtime currently starts chats in the Unreal project directory; this value is not applied."))
	FDirectoryPath WorkingDirectory;

	UPROPERTY(EditAnywhere, Category = "Agent")
	TMap<FString, FString> EnvironmentVariables;

	// Preserve existing data without promising a generic adapter-specific mapping.
	UPROPERTY(VisibleAnywhere, Category = "Legacy (not used)", meta = (PasswordField = true, DisplayName = "API Key (stored only)",
		ToolTip = "Not sent by the shared runtime. Use the adapter's documented environment variables or its own login flow."))
	FString ApiKey;

	UPROPERTY(VisibleAnywhere, Category = "Legacy (not used)", meta = (DisplayName = "Model ID (stored only)",
		ToolTip = "Not applied by the shared runtime. Choose an advertised model in the live chat composer."))
	FString ModelId;
};

// ============================================================================
// Chat provider settings (replaces legacy FCustomProviderDefinition /
// EnabledModels / ProviderApiKeys / ProviderBaseUrls / ProviderPriority).
// ============================================================================

/**
 * Per-provider configuration row used by the new chat provider layer.
 * One row per enabled provider (built-in or user-defined), keyed by
 * FChatProviderSettings::ProviderId which matches IChatProvider::GetId().
 */
USTRUCT()
struct FChatProviderSettings
{
	GENERATED_BODY()

	/** Provider id, e.g. "openrouter", "anthropic", "userprovider_<guid>". */
	UPROPERTY(config)
	FString ProviderId;

	/** API key (password-field in the UI). Empty if not yet configured. */
	UPROPERTY(config)
	FString ApiKey;

	/** Base URL override; empty = provider default. */
	UPROPERTY(config)
	FString BaseUrlOverride;

	/** Whether this provider participates in the registry and model picker. */
	UPROPERTY(config)
	bool bEnabled = true;
};

/**
 * A single model entry stored on a user-defined chat provider.
 */
USTRUCT()
struct FChatModelEntry
{
	GENERATED_BODY()

	UPROPERTY(config)
	FString ModelId;

	UPROPERTY(config)
	FString DisplayName;

	UPROPERTY(config)
	FString Description;
};

/**
 * A user-defined chat provider (any OpenAI-compatible endpoint). Each becomes
 * a first-class IChatProvider instance with its own models.
 */
USTRUCT()
struct FUserChatProvider
{
	GENERATED_BODY()

	/** Stable id, auto-generated as "userprovider_<guid>" on creation. */
	UPROPERTY(config)
	FString Id;

	/** User-facing display name shown in the picker's group header. */
	UPROPERTY(config)
	FString DisplayName;

	/** Base URL for the OpenAI-compatible API. */
	UPROPERTY(config)
	FString BaseUrl;

	/** Most endpoints need an API key; set to false for local servers. */
	UPROPERTY(config)
	bool bRequiresApiKey = true;

	/** Also attempt /models endpoint discovery in addition to the manual list. */
	UPROPERTY(config)
	bool bEnableDiscovery = false;

	/** Manually configured model list for this provider. */
	UPROPERTY(config)
	TArray<FChatModelEntry> StaticModels;
};

/**
 * Settings for the NeoStack AI plugin
 * Edited through native NeoStack settings; legacy config names remain compatible.
 */
UCLASS(config = NeoStackAI, defaultconfig, meta = (DisplayName = "NeoStack AI"))
class NEOSTACKAI_API UACPSettings : public UDeveloperSettings
{
	GENERATED_BODY()

public:
	UACPSettings();

	// UDeveloperSettings interface
	virtual bool SupportsAutoRegistration() const override { return false; }
	virtual FName GetCategoryName() const override { return FName(TEXT("Plugins")); }
	virtual FName GetSectionName() const override { return FName(TEXT("NeoStack AI")); }

#if WITH_EDITOR
	virtual FText GetSectionText() const override;
	virtual FText GetSectionDescription() const override;
	virtual void PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent) override;
#endif

	// Get singleton instance
	static UACPSettings* Get();

	// ============================================
	// General
	// ============================================

	/** Last agent used — automatically saved when creating a session, used as default next time */
	UPROPERTY(config)
	FString LastUsedAgentName;

	/** Check for newer versions of NeoStack AI when the editor starts */
	UPROPERTY(config, EditAnywhere, Category = "General", meta = (DisplayName = "Check for Updates",
		ToolTip = "Automatically check for newer versions of NeoStack AI when the editor starts. An available update is shown in Settings > Maintenance."))
	bool bCheckForUpdates = true;

	// ============================================
	// Auto-Update
	// ============================================

	/** Retained for config compatibility; unused. */
	UPROPERTY(config)
	bool bAutoDownloadUpdates = false;

	/** Opt into beta channel to receive pre-release updates before they go to stable */
	UPROPERTY(config, EditAnywhere, Category = "Auto-Update", meta = (DisplayName = "Beta Channel",
		ToolTip = "When enabled, version checks will include beta/pre-release versions. Useful for testing updates before they go live to all users."))
	bool bUseBetaChannel = false;

	// ============================================
	// Analytics (privacy-first)
	// ============================================

	/** Send privacy-safe product usage analytics to help improve the plugin.
	 *  A random ID is generated per install (no machine fingerprint); signed-in
	 *  activity may use the account's opaque id so web and plugin funnels join.
	 *  Email, name, prompts, responses, code, paths and raw tool payloads are
	 *  always excluded from the launch telemetry relay. */
	UPROPERTY(config, EditAnywhere, Category = "Analytics", meta = (DisplayName = "Share Optional Plugin Analytics",
		ToolTip = "Controls optional feature, performance, and reliability analytics. Required account, billing, security, and NeoStack Cloud usage records are always processed to operate the service and enforce plan limits. Email, name, prompts, responses, code, file paths, and raw tool payloads are not sent."))
	bool bEnableAnalytics = true;

	/** Retained for config compatibility; ignored. AI-content telemetry is disabled. */
	UPROPERTY(config)
	bool bEnableAIContentTelemetry = false;

	/** Optional full telemetry relay URL. Empty uses the configured NeoStack
	 *  gateway plus /telemetry/v1/capture. HTTPS is required except localhost. */
	UPROPERTY(config, EditAnywhere, Category = "Analytics", meta = (DisplayName = "Telemetry Relay URL", AdvancedDisplay,
		ToolTip = "Optional HTTPS telemetry relay override. Leave empty to use the NeoStack gateway. HTTP is accepted only for localhost development."))
	FString TelemetryEndpointUrl;

	// ============================================
	// Crash Reporting
	// ============================================

	/** When enabled and a crash involving NeoStack AI is detected on next launch, a basic crash
	 *  report (crash type and presence flags, without raw text) is sent automatically.
	 *  This respects the Enable Analytics toggle above — if analytics are off, no crash
	 *  data is sent either. */
	UPROPERTY(config, EditAnywhere, Category = "Crash Reporting", meta = (DisplayName = "Enable Crash Reporting",
		ToolTip = "Automatically send metadata that a NeoStack AI-related crash occurred. Error text, callstacks, log files, paths, and project content are not included."))
	bool bEnableCrashReporting = true;

	/** Retained consent key only. Full logs now always use native review and explicit send. */
	UPROPERTY(config)
	bool bAlwaysSendCrashLogs = false;

	/** Upload URL used to send crash reports.
	 *  When empty, full crash uploads are disabled. */
	UPROPERTY(config, EditAnywhere, Category = "Crash Reporting", meta = (DisplayName = "Crash Report URL",
		ToolTip = "Upload URL used to upload crash reports. When empty, full crash uploads are disabled."))
	FString CrashReportUrl;

	// ============================================
	// Agent Feedback
	// ============================================

	/** When disabled, the in-editor `report_issue()` Lua binding short-circuits before
	 *  any HTTP call and returns {accepted=false, reason="disabled_locally"} to the
	 *  agent. Default off (reports allowed) — toggle from the Settings panel. */
	UPROPERTY(config, EditAnywhere, Category = "Agent Feedback", meta = (DisplayName = "Disable Agent Issue Reports",
		ToolTip = "Block agents from submitting issue reports to neostack.dev via the report_issue() Lua binding. The plugin won't even make the HTTP call when this is on."))
	bool bDisableAgentIssueReports = false;

	// ============================================
	// ACP Agents (External CLI Agents)
	// ============================================

	/** Registry agent IDs that the user has "installed" (managed via Web UI agent registry) */
	UPROPERTY(config)
	TArray<FString> InstalledAgentIds;

	/** Custom ACP agent definitions. Each entry spawns an external process that communicates via ACP (JSON-RPC over stdio). */
	UPROPERTY(config, EditAnywhere, Category = "ACP Agents", meta = (DisplayName = "Custom Agents",
		ToolTip = "Define custom ACP-compatible agents. Each agent is an external process that communicates over stdin/stdout using the Agent Client Protocol."))
	TArray<FACPAgentSettingsEntry> CustomAgents;

	/** Generic agent executable path overrides, keyed by ACP registry ID (e.g., "claude-acp", "gemini").
	 *  Applies only to extra registry ACP adapters, not managed Claude/Codex providers. */
	UPROPERTY(config, EditAnywhere, Category = "ACP Agents", meta = (DisplayName = "Agent Path Overrides (Registry ID → Path)",
		ToolTip = "ACP-compatible executable for an extra registry agent, such as 'gemini'. Managed 'claude-acp' and 'codex-acp' overrides are not supported. Missing files fall back to the registry distribution. Changes require a runtime configuration refresh or editor restart.",
		AdvancedDisplay))
	TMap<FString, FString> AgentPathOverrides;

	// ============================================
	// MCP Server
	// ============================================

	/** Allow browser-based access to the MCP server. When disabled (default), requests with an Origin header
	 *  are rejected. Browsers always send Origin on cross-origin requests; CLI tools do not.
	 *  This prevents malicious websites from calling your MCP server while you browse the web. */
	UPROPERTY(config, EditAnywhere, Category = "MCP Server", meta = (DisplayName = "Allow Browser Requests",
		ToolTip = "When disabled, HTTP requests with an Origin header are rejected. This blocks browser-based cross-origin requests (CSRF protection). CLI agents (Claude Code, Gemini, Codex) never send Origin headers and are unaffected. Only enable if you use a browser-based MCP client."))
	bool bAllowBrowserMCPRequests = false;

	/** Require the per-editor bearer token for requests that are NOT from a trusted local
	 *  client. Local non-browser clients on the default loopback bind (Claude Code, Codex,
	 *  any CLI pointed at the raw URL) connect without a token — they run as the same OS
	 *  user and could read the token from runtime.json anyway. The token still gates every
	 *  request when the server is bound off-loopback, and browser (Origin) requests. */
	UPROPERTY(config, EditAnywhere, Category = "MCP Server", meta = (DisplayName = "Require Auth Token",
		ToolTip = "When enabled (default), 'Authorization: Bearer <token>' is required for requests that are not from a trusted local client. Local CLI agents (Claude Code, Codex, etc.) on the default loopback bind connect without a token; the token protects non-loopback binds and browser requests. The token is generated per editor session and delivered automatically to NeoStack-managed agents and the desktop app."))
	bool bRequireMCPAuth = true;

	/** Preferred MCP server port. If occupied, the server automatically tries subsequent ports. */
	UPROPERTY(config, EditAnywhere, Category = "MCP Server", meta = (DisplayName = "Server Port", ClampMin = 1, ClampMax = 65535,
		ToolTip = "Preferred local TCP port for the built-in MCP server. If this port is already in use, NeoStack AI will scan a few higher ports automatically."))
	int32 MCPServerPort = 9315;

	/**
	 * UE 5.8 ToolsetRegistry calls allowed through NeoStack. Discovery is always
	 * read-only and unaffected. An empty list denies every call. Wildcards are
	 * supported; the safe default permits only AgentSkill reads.
	 */
	UPROPERTY(config, EditAnywhere, Category = "MCP Server | UE Toolsets", meta = (
		DisplayName = "Allowed UE Toolset Calls",
		ToolTip = "Case-insensitive wildcard patterns for fully qualified UE ToolsetRegistry tools. Empty denies all execution."))
	TArray<FString> UEToolsetAllowedCalls = {
		TEXT("ToolsetRegistry.AgentSkillToolset.ListSkills"),
		TEXT("ToolsetRegistry.AgentSkillToolset.GetSkills")
	};

	/** Block always wins over the allow list. Mutation and reverse bridges stay blocked by default. */
	UPROPERTY(config, EditAnywhere, Category = "MCP Server | UE Toolsets", meta = (
		DisplayName = "Blocked UE Toolset Calls",
		ToolTip = "Case-insensitive wildcard patterns denied even when an allow pattern matches."))
	TArray<FString> UEToolsetBlockedCalls = {
		TEXT("*.CreateSkill"),
		TEXT("*.UpdateSkill"),
		TEXT("*NeoStack*"),
		TEXT("*execute_script*"),
		TEXT("*ue_toolsets*")
	};

	/** Caller timeout only; UE 5.8's public ToolsetRegistry future has no cancellation API. */
	UPROPERTY(config, EditAnywhere, Category = "MCP Server | UE Toolsets", meta = (
		DisplayName = "UE Toolset Call Timeout",
		ClampMin = 1, ClampMax = 300,
		ToolTip = "Seconds before NeoStack stops waiting. This cannot cancel work already running inside UE ToolsetRegistry."))
	float UEToolsetCallTimeoutSeconds = 30.0f;

	/** Timeout for streaming OpenAI-compatible chat requests. Large contexts can take a while, but hung transports should eventually release the UI. */
	UPROPERTY(config, EditAnywhere, Category = "Chat & Agents", meta = (DisplayName = "Chat HTTP Timeout Seconds", ClampMin = 30, ClampMax = 1800,
		ToolTip = "Timeout for streaming chat completion HTTP requests. Increase for very large contexts; decrease to fail faster on broken networks."))
	float ChatHttpTimeoutSeconds = 300.0f;

	// ============================================
	// IDE Connection
	// ============================================

	/** Automatically connect to the NeoStack desktop app when it's running locally.
	 *  The plugin discovers it via <Project>/Saved/NeoStack/ide-bridge.json. */
	UPROPERTY(config, EditAnywhere, Category = "IDE Connection", meta = (DisplayName = "Enable IDE Connection",
		ToolTip = "Automatically connect to the NeoStack desktop app when it's running on the same machine. No API key required — works offline."))
	bool bEnableIDEConnection = true;

	/** Override the default discovery file path (<Project>/Saved/NeoStack/ide-bridge.json). */
	UPROPERTY(config, EditAnywhere, Category = "IDE Connection", AdvancedDisplay, meta = (DisplayName = "Discovery File Path Override",
		ToolTip = "Override the default path to the IDE discovery file. Leave empty to use <Project>/Saved/NeoStack/ide-bridge.json."))
	FString IDEDiscoveryPathOverride;

	// ============================================
	// Shared Runtime
	// ============================================

	/** Detached runtime: agents keep working through an editor crash or
	 *  restart. Today this routes editor tools through the NeoStack bridge so
	 *  they reconnect after a restart; the runtime itself moves out of the
	 *  editor process in a later increment. Read on the next runtime
	 *  connection. */
	UPROPERTY(config, EditAnywhere, Category = "Shared Runtime", meta = (DisplayName = "Keep agents running when the editor closes",
		ToolTip = "Runs the NeoStack agent runtime so agents survive an editor crash or restart, and hands them the NeoStack bridge as their editor-tools connection so tools come back once the editor is running again. Turn off to fall back to the in-editor runtime that stops with the editor. Applies to the next runtime connection."))
	bool bDetachedRuntime = true;

	/** Developer override for the shared runtime sidecar executable. The
	 *  plugin normally uses the neostack-agent-hostd binary bundled in its
	 *  own Binaries tree; this (or NEOSTACK_HOSTD_PATH) points at a local
	 *  build instead. */
	UPROPERTY(config, EditAnywhere, Category = "Shared Runtime", AdvancedDisplay, meta = (DisplayName = "Sidecar Executable Path Override",
		ToolTip = "Developer override: absolute path to a neostack-agent-hostd build. Leave empty to use the binary bundled with the plugin (or the NEOSTACK_HOSTD_PATH environment variable).",
		FilePathFilter = "Executable files (*.exe)|*.exe|All files (*.*)|*.*"))
	FFilePath SharedRuntimeSidecarPath;

	// ============================================
	// Debug
	// ============================================

	/** Retained for config compatibility; not ACP/MCP transport logging. */
	UPROPERTY(config)
	bool bVerboseLogging = false;

	// ============================================
	// Internal (not shown in UI)
	// ============================================

	/** Per-provider settings rows for the chat layer. One entry per provider id. */
	UPROPERTY(config)
	TArray<FChatProviderSettings> ChatProviders;

	/** User-defined chat providers (any OpenAI-compatible endpoint). */
	UPROPERTY(config)
	TArray<FUserChatProvider> UserChatProviders;

	/** Selected chat model in prefixed form "<providerId>:<modelId>". Empty = use default. */
	UPROPERTY(config)
	FString SelectedChatModelId;

	/** Per-agent saved model selections (persisted across editor sessions) */
	UPROPERTY(config)
	TMap<FString, FString> SelectedModelPerAgent;

	/** Per-agent saved mode selections (persisted across editor sessions) */
	UPROPERTY(config)
	TMap<FString, FString> SelectedModePerAgent;

	/** Per-agent last-known model list (serialized picker JSON). Seeds the
	 *  picker instantly on new chats while the adapter is still starting up;
	 *  the live session config overwrites it as soon as it arrives. */
	UPROPERTY(config)
	TMap<FString, FString> CachedModelListPerAgent;

	/** Per-agent saved reasoning effort selections (persisted across editor sessions) */
	UPROPERTY(config)
	TMap<FString, FString> SelectedReasoningPerAgent;

	/** Per-agent system prompt delivery method. Key = agent name (e.g. "Open Code", "Codex CLI").
	 *  Agents not listed here default to SessionMeta. */
	UPROPERTY(config, EditAnywhere, Category = "ACP Agents", meta = (DisplayName = "System Prompt Delivery Per Agent",
		ToolTip = "How to deliver the custom system prompt to each agent. SessionMeta uses _meta.systemPrompt (Claude Code). FirstUserMessage/EveryUserMessage prepend it to user messages (for agents like Open Code that ignore _meta)."))
	TMap<FString, ESystemPromptDelivery> SystemPromptDeliveryPerAgent;

	/** Whether the first-launch onboarding wizard has been completed or skipped */
	UPROPERTY(config)
	bool bOnboardingCompleted = false;


	// Convert settings to agent configs
	TArray<FACPAgentConfig> GetAgentConfigs() const;
	// Local configuration only: no account initialization, executable probes, or provider requests.
	FACPAgentConfig GetLocalChatAgentConfig() const;

	// Model selection persistence helpers
	FString GetSavedModelForAgent(const FString& AgentName) const;
	void SaveModelForAgent(const FString& AgentName, const FString& ModelId);

	/** Last-known model list JSON for an agent ("" when never seen). */
	FString GetCachedModelListForAgent(const FString& AgentName) const;
	void SaveCachedModelListForAgent(const FString& AgentName, const FString& ModelsJson);

	// Mode selection persistence helpers
	FString GetSavedModeForAgent(const FString& AgentName) const;
	void SaveModeForAgent(const FString& AgentName, const FString& ModeId);

	// Reasoning selection persistence helpers
	FString GetSavedReasoningForAgent(const FString& AgentName) const;
	void SaveReasoningForAgent(const FString& AgentName, const FString& ReasoningLevel);

	// OpenRouter chat auth/routing helpers
	bool HasOpenRouterAuth() const;
	FString GetOpenRouterAuthToken() const;
	FString GetOpenRouterChatCompletionsUrl() const;
	FString GetOpenRouterModelsUrl() const;

	/** Returns the custom system prompt text (from UUserPreferencesSubsystem) that gets appended
	 *  to each agent's system message. Name kept for call-site compatibility. */
	FString GetProfileSystemPromptAppend() const;

	/** NeoStack's standing agent rules (licence refusal handling) followed by the user's
	 *  own append. Every delivery path uses this so the rules reach ACP agents too. */
	FString GetEffectiveSystemPromptAppend() const;

	/** Returns the system prompt delivery method for a given agent (legacy overload — name only). */
	ESystemPromptDelivery GetSystemPromptDeliveryForAgent(const FString& AgentName) const;

	/** Returns the system prompt delivery method for a given agent.
	 *  Resolution order: user per-agent override (AgentName) → agent quirks override (RegistryId) → SessionMeta.
	 *  Prefer this overload when you have the full FACPAgentConfig — it honors hard per-agent
	 *  constraints encoded in quirks (e.g. Codex doesn't read _meta.systemPrompt). */
	ESystemPromptDelivery GetSystemPromptDeliveryForAgent(const FACPAgentConfig& Config) const;

	/** Ensures built-in defaults exist in SystemPromptDeliveryPerAgent so they're visible in the UI */
	void EnsureBuiltInSystemPromptDeliveryDefaults();

	// ────────────────────────────────────────────────────────────────
	// Chat provider accessors. Read/write the ChatProviders /
	// UserChatProviders / SelectedChatModelId fields above.
	// ────────────────────────────────────────────────────────────────

	/** Get the per-provider settings row, creating a default one if missing. */
	FChatProviderSettings& GetOrCreateChatProviderSettings(const FString& ProviderId);

	/** Read-only lookup; returns nullptr if the provider has no row. */
	const FChatProviderSettings* FindChatProviderSettings(const FString& ProviderId) const;

	/** Convenience: get the API key for a provider, or empty if not configured. */
	FString GetChatProviderApiKey(const FString& ProviderId) const;

	/** Convenience: get the base URL override for a provider, or empty if none. */
	FString GetChatProviderBaseUrlOverride(const FString& ProviderId) const;

	/** Convenience: whether a provider row exists, is enabled, and has valid auth if required. */
	bool IsChatProviderConfigured(const FString& ProviderId, bool bRequiresApiKey) const;

	/** Update an API key; creates the row if missing. Saves to disk. */
	void SetChatProviderApiKey(const FString& ProviderId, const FString& ApiKey);

	/** Update the base URL override; creates the row if missing. Saves to disk. */
	void SetChatProviderBaseUrlOverride(const FString& ProviderId, const FString& BaseUrl);

	/** Update the enabled flag; creates the row if missing. Saves to disk. */
	void SetChatProviderEnabled(const FString& ProviderId, bool bEnabled);

	/** User-defined chat provider CRUD. */
	FUserChatProvider* FindUserChatProvider(const FString& ProviderId);
	const FUserChatProvider* FindUserChatProvider(const FString& ProviderId) const;
	FString CreateUserChatProvider(const FString& DisplayName, const FString& BaseUrl);
	void    DeleteUserChatProvider(const FString& ProviderId);
	void    UpdateUserChatProvider(const FString& ProviderId, TFunctionRef<void(FUserChatProvider&)> Mutator);
	void    AddUserChatProviderModel(const FString& ProviderId, const FChatModelEntry& Entry);
	void    RemoveUserChatProviderModel(const FString& ProviderId, const FString& ModelId);

	// Unified preferences persistence — writes to ~/.neostack/preferences.json
	// rather than via SaveConfig() (Saved-config precedence).
	void SavePreferences();
	bool SavePreferencesChecked(FString& Error, const FString& OverridePath = FString());
	// Provider mutation/load and notification are game-thread only. Broadcast after
	// successful persistence/reload and after releasing the file lock.
	FSimpleMulticastDelegate OnChatProviderConfigurationChanged;
	bool SaveProviderPreferencesChecked(FString& Error, const FString& OverridePath = FString());
	bool LoadProviderPreferencesChecked(FString& Error, const FString& OverridePath = FString());
	const FString& GetProviderPersistenceError() const { return ProviderPersistenceError; }
	void LoadPreferences();

	// Legacy wrappers (delegate to SavePreferences/LoadPreferences)
	void SaveInstalledAgentIds();
	void LoadInstalledAgentIds();

	// Agent status cache management
	void RefreshAgentStatus();
	void InvalidateAgentStatusCache();
	bool IsAgentStatusStale() const;

private:
	FString ProviderPersistenceError;
	bool bProviderPreferencesBlocked = false;
	friend class FNativeProviderPersistenceTest;
	friend class FNativeProviderAvailabilityTest;
	friend class FWebUIProviderMutationTest;
	FString ProviderPreferencesPathOverride;
	FString ProviderLoadedDigest;
	bool bProviderSnapshotObserved = false;
	bool bProviderSnapshotExisted = false;
	mutable TMap<FString, EACPAgentStatus> CachedAgentStatus;
	mutable FDateTime LastStatusRefresh;
	mutable FCriticalSection StatusCacheLock;
	static constexpr double StatusCacheTTLSeconds = 300.0;
};
