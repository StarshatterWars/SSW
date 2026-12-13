// Copyright 2026 Betide Studio. All Rights Reserved.

#include "AgentRuntime/RuntimeHostSessionBridge.h"
#include "AgentRuntime/PromptPresentation.h"
#include "AgentRuntime/BridgeAuthProgress.h"
#include "AgentRuntime/ReplayProjectionWorker.h"
#include "AgentRuntime/CustomAgentConfiguration.h"
#include "AgentRuntime/AgentConfigurationApply.h"
#include "AgentRuntime/SidecarPaths.h"
#include "AgentRuntime/DaemonEndpoint.h"
#include "GenericPlatform/GenericPlatformHttp.h"
#include "ACPCustomAgentDraft.h"

#include "ACPAgentManager.h"
#include "ACPSessionManager.h"
#include "Chat/ChatStore.h"
#include "ACPSettings.h"
#include "AgentRuntime/ACPSessionUpdateProcessor.h"
#include "ACPRequests.h"
#include "ACPRegistryClient.h"
#include "MCPServer.h"
#include "NeoTelemetry.h"
#include "Async/Async.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformTime.h"
#include "Interfaces/IPluginManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#include "Policies/CondensedJsonPrintPolicy.h"
#include "NeoStackAIModule.h"

namespace
{
FString ResolveSidecarExecutable()
{
	// Developer overrides first: explicit settings path, then the env var.
	if (const UACPSettings* Settings = UACPSettings::Get())
	{
		if (!Settings->SharedRuntimeSidecarPath.FilePath.IsEmpty())
		{
			return Settings->SharedRuntimeSidecarPath.FilePath;
		}
	}
	const FString EnvPath = FPlatformMisc::GetEnvironmentVariable(TEXT("NEOSTACK_HOSTD_PATH"));
	if (!EnvPath.IsEmpty())
	{
		return EnvPath;
	}
	// Default: the hostd binary bundled with the plugin.
#if PLATFORM_WINDOWS
	const TCHAR* Executable = TEXT("neostack-agent-hostd.exe");
#else
	const TCHAR* Executable = TEXT("neostack-agent-hostd");
#endif
	const FString Bundled = NeoStackSidecarPaths::FindBundledFile(Executable);
	if (!Bundled.IsEmpty())
	{
		return Bundled;
	}
	return FString();
}

TSharedPtr<FJsonObject> EditorMcpServerEntry()
{
	const FMCPServer& Server = FMCPServer::Get();
	if (!Server.IsRunning())
	{
		return nullptr;
	}
	const TSharedPtr<FJsonObject> Entry = MakeShared<FJsonObject>();
	Entry->SetStringField(TEXT("type"), TEXT("http"));
	Entry->SetStringField(TEXT("name"), TEXT("unreal-editor"));
	Entry->SetStringField(TEXT("url"),
		FString::Printf(TEXT("http://127.0.0.1:%d/mcp"), Server.GetPort()));
	TArray<TSharedPtr<FJsonValue>> Headers;
	const TSharedPtr<FJsonObject> Header = MakeShared<FJsonObject>();
	Header->SetStringField(TEXT("name"), TEXT("Authorization"));
	Header->SetStringField(TEXT("value"),
		FString::Printf(TEXT("Bearer %s"), *Server.GetAuthToken()));
	Headers.Add(MakeShared<FJsonValueObject>(Header));
	Entry->SetArrayField(TEXT("headers"), Headers);
	return Entry;
}

/** The desktop app's global state directory, shared with the runtime installer. */
FString DesktopSharedStateRoot()
{
	return NeoStackSidecarPaths::DesktopSharedStateRoot();
}

FString RuntimeStateRoot()
{
	const FString SharedRoot = DesktopSharedStateRoot();
	return SharedRoot.IsEmpty()
		? FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("NeoStack"), TEXT("RuntimeHost"))
		: FPaths::Combine(SharedRoot, TEXT("agents"));
}

/** The managed toolchain (bun) already exists under the runtime root the
 *  sidecar uses — false means the first session start will download it. */
bool RuntimeToolchainInstalled()
{
	const FString SharedRoot = DesktopSharedStateRoot();
	return !SharedRoot.IsEmpty()
		&& FPaths::DirectoryExists(FPaths::Combine(SharedRoot, TEXT("runtimes"), TEXT("bun")));
}

/** The detached-runtime setting; read at every session start so a flip
 *  applies to the next chat without an editor restart. */
bool DetachedRuntimeEnabled()
{
	return FRuntimeHostSessionBridge::IsDetachedRuntimeEnabled();
}

/**
 * The bundled NeoStack bridge as a stdio MCP server. It discovers this
 * project's editor through Saved/NeoStackAI/runtime.json on every call, so a
 * port or token that changed across an editor restart is picked up without
 * touching the adapter, and while the editor is away it fails fast and offers
 * wait_for_editor. No "type" key: ACP's stdio entry is untagged and every
 * adapter must accept it. Null when the bridge is not bundled.
 */
TSharedPtr<FJsonObject> EditorBridgeMcpServerEntry()
{
#if PLATFORM_WINDOWS
	const TCHAR* Executable = TEXT("neostack-bridge.exe");
#else
	const TCHAR* Executable = TEXT("neostack-bridge");
#endif
	const FString Bridge = NeoStackSidecarPaths::FindBundledFile(Executable);
	if (Bridge.IsEmpty())
	{
		return nullptr;
	}
	FString ProjectDir = FPaths::ConvertRelativePathToFull(FPaths::ProjectDir());
	FPaths::NormalizeDirectoryName(ProjectDir);
	const TSharedPtr<FJsonObject> Entry = MakeShared<FJsonObject>();
	Entry->SetStringField(TEXT("name"), TEXT("unreal-editor"));
	Entry->SetStringField(TEXT("command"), FPaths::ConvertRelativePathToFull(Bridge));
	TArray<TSharedPtr<FJsonValue>> Args;
	Args.Add(MakeShared<FJsonValueString>(TEXT("--project-dir")));
	Args.Add(MakeShared<FJsonValueString>(ProjectDir));
	Entry->SetArrayField(TEXT("args"), Args);
	TArray<TSharedPtr<FJsonValue>> Env;
	const auto AddEnv = [&Env](const TCHAR* Name, const FString& Value)
	{
		const TSharedPtr<FJsonObject> Variable = MakeShared<FJsonObject>();
		Variable->SetStringField(TEXT("name"), Name);
		Variable->SetStringField(TEXT("value"), Value);
		Env.Add(MakeShared<FJsonValueObject>(Variable));
	};
	// Where the daemon publishes its manifest, so the bridge can name the
	// local chat page in its "editor unavailable" text once one exists.
	AddEnv(TEXT("NEOSTACK_DAEMON_JSON"), FPaths::Combine(RuntimeStateRoot(), TEXT("daemon.json")));
	// Upper bound on one wait_for_editor call; lowered per adapter once their
	// own MCP call timeouts are measured.
	AddEnv(TEXT("NEOSTACK_WAIT_CAP_SECS"), TEXT("540"));
	Entry->SetArrayField(TEXT("env"), Env);
	return Entry;
}

/**
 * session.start meta for the SessionMeta system-prompt delivery mode (the
 * classic default for Claude Code): the runtime forwards it into the ACP
 * session request's _meta, restoring `_meta.systemPrompt.append`.
 */
struct FCachedProgress
{
	FString Message;
	double LastUpdateSeconds = 0.0;
};

TMap<FString, FCachedProgress> GProgressByAgent;
constexpr double GProgressSeedTtlSeconds = 2.0;

FString ProgressCacheKey(const FString& Phase, const FString& AgentId)
{
	if (Phase == TEXT("runtime") || AgentId.IsEmpty())
	{
		return TEXT("runtime");
	}
	return AgentId;
}

FString FreshProgressMessageForAgent(const FString& AgentName)
{
	const double Now = FPlatformTime::Seconds();
	const FString ProviderId = FRuntimeHostSessionBridge::ProviderIdForAgent(AgentName);
	FString Best;
	double BestTime = 0.0;
	auto Consider = [&](const FString& Key)
	{
		if (const FCachedProgress* Cached = GProgressByAgent.Find(Key))
		{
			if (Now - Cached->LastUpdateSeconds <= GProgressSeedTtlSeconds
				&& Cached->LastUpdateSeconds >= BestTime
				&& !Cached->Message.IsEmpty())
			{
				Best = Cached->Message;
				BestTime = Cached->LastUpdateSeconds;
			}
		}
	};
	Consider(TEXT("runtime"));
	if (!ProviderId.IsEmpty())
	{
		Consider(ProviderId);
	}
	return Best;
}

void RememberProgress(const FString& Key, const FString& Message)
{
	FCachedProgress& Cached = GProgressByAgent.FindOrAdd(Key);
	Cached.Message = Message;
	Cached.LastUpdateSeconds = FPlatformTime::Seconds();
}

void ForgetProgressForAgent(const FString& AgentName)
{
	const FString ProviderId = FRuntimeHostSessionBridge::ProviderIdForAgent(AgentName);
	if (!ProviderId.IsEmpty())
	{
		GProgressByAgent.Remove(ProviderId);
	}
}

FString FormatByteCount(uint64 Bytes)
{
	if (Bytes < 1024)
	{
		return FString::Printf(TEXT("%llu B"), static_cast<unsigned long long>(Bytes));
	}
	if (Bytes < 1024ull * 1024ull)
	{
		return FString::Printf(TEXT("%.1f KB"), static_cast<double>(Bytes) / 1024.0);
	}
	return FString::Printf(TEXT("%.1f MB"), static_cast<double>(Bytes) / (1024.0 * 1024.0));
}

FString FormatInstallProgress(const FString& Phase, const FString& Label, uint64 Received, uint64 Total)
{
	const FString Verb = Phase == TEXT("runtime")
		? FString(TEXT("Downloading the local runtime"))
		: (Label.IsEmpty()
			? FString(TEXT("Downloading agent"))
			: FString::Printf(TEXT("Downloading %s"), *Label));
	if (Received == 0)
	{
		return Verb + TEXT("...");
	}
	if (Total > 0)
	{
		return FString::Printf(TEXT("%s... %s / %s"), *Verb, *FormatByteCount(Received), *FormatByteCount(Total));
	}
	return FString::Printf(TEXT("%s... %s"), *Verb, *FormatByteCount(Received));
}

TSharedPtr<FJsonObject> SessionStartMeta(const FString& AgentName)
{
	const UACPSettings* Settings = UACPSettings::Get();
	if (!Settings
		|| Settings->GetSystemPromptDeliveryForAgent(AgentName) != ESystemPromptDelivery::SessionMeta)
	{
		return nullptr;
	}
	const FString EffectivePrompt = Settings->GetEffectiveSystemPromptAppend();
	if (EffectivePrompt.IsEmpty())
	{
		return nullptr;
	}
	const TSharedPtr<FJsonObject> SystemPrompt = MakeShared<FJsonObject>();
	SystemPrompt->SetStringField(TEXT("append"), EffectivePrompt);
	const TSharedPtr<FJsonObject> Meta = MakeShared<FJsonObject>();
	Meta->SetObjectField(TEXT("systemPrompt"), SystemPrompt);
	return Meta;
}
}

namespace
{
FRuntimeHostClient::FResponseCallback LoggedResponse(const FString& What, const FString& SessionId)
{
	return [What, SessionId](bool bOk, TSharedPtr<FJsonObject> Payload)
	{
		if (bOk)
		{
			return;
		}
		FString Message;
		if (Payload.IsValid())
		{
			Payload->TryGetStringField(TEXT("message"), Message);
		}
		UE_LOG(LogNeoStackAI, Error, TEXT("RuntimeHostBridge: %s failed for %s: %s"),
			*What, *SessionId, *Message);
	};
}
}

FRuntimeHostSessionBridge::FRuntimeHostSessionBridge() : AgentConfigurationApply(MakeShared<FAgentConfigurationApply>()) {}
FRuntimeHostSessionBridge::~FRuntimeHostSessionBridge() = default;

FRuntimeHostSessionBridge& FRuntimeHostSessionBridge::Get()
{
	static FRuntimeHostSessionBridge Instance;
	return Instance;
}

bool FRuntimeHostSessionBridge::IsEnabled()
{
	return !ResolveSidecarExecutable().IsEmpty();
}

FString FRuntimeHostSessionBridge::ResolveSidecarExecutablePath()
{
	return ResolveSidecarExecutable();
}

FString FRuntimeHostSessionBridge::SanitizeProviderId(const FString& Value)
{
	FString Result;
	Result.Reserve(Value.Len());
	for (const TCHAR Ch : Value.ToLower())
	{
		const bool bValid = (Ch >= TEXT('a') && Ch <= TEXT('z'))
			|| (Ch >= TEXT('0') && Ch <= TEXT('9'))
			|| Ch == TEXT('-') || Ch == TEXT('_') || Ch == TEXT('.');
		Result.AppendChar(bValid ? Ch : TEXT('-'));
	}
	return Result.IsEmpty() ? TEXT("agent") : Result.Left(128);
}

bool FRuntimeHostSessionBridge::ParseElicitationRequestRecord(const TSharedRef<FJsonObject>& Payload,
	FString& OutElicitationId, TSharedPtr<FJsonObject>& OutRequest)
{
	OutElicitationId.Reset();
	OutRequest.Reset();
	Payload->TryGetStringField(TEXT("elicitationId"), OutElicitationId);
	const TSharedPtr<FJsonObject>* RequestObject = nullptr;
	if (OutElicitationId.IsEmpty() || !Payload->TryGetObjectField(TEXT("request"), RequestObject))
	{
		return false;
	}
	OutRequest = *RequestObject;
	return OutRequest.IsValid();
}

bool FRuntimeHostSessionBridge::ExtractCodexGoal(const TSharedRef<FJsonObject>& RawUpdate,
	TSharedPtr<FJsonObject>& OutGoal)
{
	OutGoal.Reset();
	const TSharedPtr<FJsonObject>* Meta = nullptr;
	if (!RawUpdate->TryGetObjectField(TEXT("_meta"), Meta))
	{
		return false;
	}
	const TSharedPtr<FJsonObject>* Codex = nullptr;
	if (!(*Meta)->TryGetObjectField(TEXT("codex"), Codex) || !(*Codex)->HasField(TEXT("goal")))
	{
		return false;
	}
	const TSharedPtr<FJsonObject>* Goal = nullptr;
	if ((*Codex)->TryGetObjectField(TEXT("goal"), Goal))
	{
		OutGoal = *Goal;
		return OutGoal.IsValid();
	}
	const auto Value = (*Codex)->TryGetField(TEXT("goal"));
	return Value && Value->Type == EJson::Null;
}

TSharedPtr<FJsonObject> FRuntimeHostSessionBridge::ParseClaudeGoalRecord(const TSharedRef<FJsonObject>& Payload)
{
	const TSharedPtr<FJsonObject>* Goal = nullptr;
	return Payload->TryGetObjectField(TEXT("goal"), Goal) ? *Goal : nullptr;
}

FString FRuntimeHostSessionBridge::ResolveChatTarget(const FString& SessionId, bool bSessionLive,
	const FString& AgentFallbackSession)
{
	if (!SessionId.IsEmpty())
	{
		return bSessionLive ? SessionId : FString();
	}
	return AgentFallbackSession;
}

FString FRuntimeHostSessionBridge::ProviderIdForAgent(const FString& AgentName)
{
	FACPAgentConfig Config;
	if (FACPAgentManager::Get().GetAgentConfig(AgentName, Config))
	{
		if (Config.RegistryId == TEXT("claude-acp"))
		{
			return TEXT("claude-code");
		}
		if (Config.RegistryId == TEXT("codex-acp"))
		{
			return TEXT("codex");
		}
		if (!Config.RegistryId.IsEmpty())
		{
			return Config.RegistryId;
		}
		if (!Config.ExecutablePath.IsEmpty())
		{
			// User-defined agent: the sanitized name is the extra-agent spec
			// id. A name that sanitizes onto a built-in provider id would
			// silently route the session to the wrong provider, so those get
			// a deterministic suffix (mirrored in WriteExtraAgentsFile).
			return NeoStackCustomAgents::CustomProviderId(AgentName);
		}
	}
	return AgentName;
}

FString FRuntimeHostSessionBridge::AgentNameForProvider(const FString& ProviderId)
{
	FACPAgentManager& AgentMgr = FACPAgentManager::Get();
	for (const FACPAgentConfig& Config : AgentMgr.GetAllAgentConfigs())
	{
		if (!AgentMgr.IsChatGatewayAgent(Config.AgentName)
			&& ProviderIdForAgent(Config.AgentName) == ProviderId)
		{
			return Config.AgentName;
		}
	}
	return ProviderId;
}

namespace
{
/**
 * The user's added agents (registry npx adapters and explicit executables)
 * handed to hostd via --extra-agents — the same mechanism the desktop's
 * added registry agents use. Built-in providers (claude-code, codex) need
 * no spec. Returns the file path, or empty when there are no extras.
 */
void WriteJsonStringArray(const TSharedPtr<FJsonObject>& Row, const TCHAR* Field, const TArray<FString>& Values)
{
	if (Values.Num() == 0)
	{
		return;
	}
	TArray<TSharedPtr<FJsonValue>> Items;
	Items.Reserve(Values.Num());
	for (const FString& Value : Values)
	{
		Items.Add(MakeShared<FJsonValueString>(Value));
	}
	Row->SetArrayField(Field, Items);
}

void WriteJsonStringMap(const TSharedPtr<FJsonObject>& Row, const TCHAR* Field, const TMap<FString, FString>& Values)
{
	if (Values.Num() == 0)
	{
		return;
	}
	const TSharedPtr<FJsonObject> Object = MakeShared<FJsonObject>();
	for (const TPair<FString, FString>& Pair : Values)
	{
		Object->SetStringField(Pair.Key, Pair.Value);
	}
	Row->SetObjectField(Field, Object);
}

FString NormalizeArchiveCommand(FString Command)
{
	Command.ReplaceInline(TEXT("\\"), TEXT("/"));
	if (Command.StartsWith(TEXT("./")))
	{
		Command.RightChopInline(2);
	}
	return Command;
}

void ApplyGrokLaunchArgs(const FString& RegistryId, TArray<FString>& Args)
{
	if (RegistryId != TEXT("grok-build"))
	{
		return;
	}
	if (Args.Num() == 0)
	{
		Args = { TEXT("agent"), TEXT("--no-leader"), TEXT("stdio") };
		return;
	}
	if (Args.Contains(TEXT("--no-leader")))
	{
		return;
	}
	const int32 AgentIdx = Args.IndexOfByKey(TEXT("agent"));
	Args.Insert(TEXT("--no-leader"), AgentIdx == INDEX_NONE ? 0 : AgentIdx + 1);
}

bool ReadExtraAgentRows(const FString& FilePath, TArray<TSharedPtr<FJsonValue>>& OutRows)
{
	OutRows.Empty();
	FString ExistingJson;
	if (!FFileHelper::LoadFileToString(ExistingJson, *FilePath))
	{
		return false;
	}
	const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(ExistingJson);
	return FJsonSerializer::Deserialize(Reader, OutRows);
}

FString WriteExtraAgentsFile(const FString& StateRoot,
	TArray<TSharedPtr<FJsonValue>>* OutRows = nullptr, bool* OutSnapshotComplete = nullptr)
{
	if (OutRows) OutRows->Empty();
	if (OutSnapshotComplete) *OutSnapshotComplete = false;
	TArray<TSharedPtr<FJsonValue>> Rows;
	FACPAgentManager& AgentMgr = FACPAgentManager::Get();
	const FACPRegistryClient& Registry = FACPRegistryClient::Get();
	const FString PlatformKey = FACPRegistryClient::GetCurrentPlatformKey();
	const UACPSettings* Settings = UACPSettings::Get();

	// Ids already claimed: the runtime's built-in providers, then every row
	// written below. A duplicate id would fail the runtime's provider
	// registry, taking every agent down with it.
	TSet<FString> UsedIds;
	UsedIds.Add(TEXT("claude-code"));
	UsedIds.Add(TEXT("codex"));

	for (const FACPAgentConfig& Config : AgentMgr.GetAllAgentConfigs())
	{
		if (AgentMgr.IsChatGatewayAgent(Config.AgentName))
		{
			continue;
		}
		if (Config.RegistryId == TEXT("claude-acp") || Config.RegistryId == TEXT("codex-acp"))
		{
			continue; // built-in runtime providers
		}

		TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
		FString RowId;
		TArray<FString> Arguments = Config.Arguments;
		TMap<FString, FString> Environment = Config.EnvironmentVariables;
		if (!Config.RegistryId.IsEmpty())
		{
			const FACPRegistryAgent* Agent = Registry.FindAgent(Config.RegistryId);
			const bool bHasNpx = Agent && Agent->Distribution.HasNpx();
			const bool bHasBinary = Agent && Agent->Distribution.HasBinaryForPlatform(PlatformKey);
			if (!Agent || (!bHasNpx && !bHasBinary))
			{
				continue;
			}

			RowId = Config.RegistryId;
			FString Version = Agent->Version;
			if (bHasNpx)
			{
				// Split a "pkg@1.2.3" pin; the registry version is the fallback.
				FString Package = Agent->Distribution.NpxPackage;
				FString NpxVersion = Agent->Version;
				int32 AtIndex = INDEX_NONE;
				if (Package.FindLastChar(TEXT('@'), AtIndex) && AtIndex > 0)
				{
					NpxVersion = Package.Mid(AtIndex + 1);
					Package = Package.Left(AtIndex);
				}
				if (Package.IsEmpty() || NpxVersion.IsEmpty() || NpxVersion == TEXT("latest"))
				{
					if (!bHasBinary)
					{
						continue; // the runtime requires an exact version pin
					}
				}
				else
				{
					Version = NpxVersion;
					Row->SetStringField(TEXT("package"), Package);
					if (Arguments.Num() == 0)
					{
						Arguments = Agent->Distribution.NpxArgs;
					}
					if (Environment.Num() == 0)
					{
						Environment = Agent->Distribution.NpxEnv;
					}
				}
			}
			if (!Row->HasField(TEXT("package")) && bHasBinary)
			{
				// The npx pin (if any) was unusable; the binary ships under
				// the registry agent's own version, not the npm tail.
				Version = Agent->Version;
				const FACPRegistryBinaryTarget& Target = Agent->Distribution.BinaryTargets[PlatformKey];
				if (Target.Archive.IsEmpty() || Target.Cmd.IsEmpty() || Version.IsEmpty() || Version == TEXT("latest"))
				{
					continue;
				}
				Row->SetStringField(TEXT("package"), FString());
				Row->SetStringField(TEXT("archive"), Target.Archive);
				Row->SetStringField(TEXT("command"), NormalizeArchiveCommand(Target.Cmd));
				if (!Target.Sha256.IsEmpty())
				{
					Row->SetStringField(TEXT("sha256"), Target.Sha256);
				}
				if (Arguments.Num() == 0)
				{
					Arguments = Target.Args;
				}
				if (Environment.Num() == 0)
				{
					Environment = Target.Env;
				}
			}
			if (Version.IsEmpty() || Version == TEXT("latest"))
			{
				continue;
			}
			Row->SetStringField(TEXT("version"), Version);
			ApplyGrokLaunchArgs(Config.RegistryId, Arguments);
			if (!Row->HasField(TEXT("package"))
				&& !Row->HasField(TEXT("archive"))
				&& !Row->HasField(TEXT("executable")))
			{
				continue;
			}
		}
		else if (!Config.ExecutablePath.IsEmpty())
		{
			RowId = FRuntimeHostSessionBridge::ProviderIdForAgent(Config.AgentName);
			Row = NeoStackCustomAgents::MakeRuntimeRow(Config, RowId);
			if (!Row) continue;
		}
		else
		{
			continue;
		}

		if (Settings)
		{
			if (const FString* Override = Settings->AgentPathOverrides.Find(RowId))
			{
				if (!Override->IsEmpty() && FPaths::FileExists(*Override))
				{
					Row->SetStringField(TEXT("executable"), *Override);
				}
			}
		}

		if (UsedIds.Contains(RowId))
		{
			UE_LOG(LogNeoStackAI, Warning,
				TEXT("RuntimeHostBridge: agent '%s' collides with provider id '%s'; skipping it — rename the agent to use it"),
				*Config.AgentName, *RowId);
			continue;
		}
		UsedIds.Add(RowId);
		Row->SetStringField(TEXT("id"), RowId);
		Row->SetStringField(TEXT("name"), Config.AgentName);
		if (!Config.RegistryId.IsEmpty())
		{
			WriteJsonStringArray(Row, TEXT("arguments"), Arguments);
			WriteJsonStringMap(Row, TEXT("environment"), Environment);
		}
		Rows.Add(MakeShared<FJsonValueObject>(Row));
	}

	const FString FilePath = FPaths::Combine(StateRoot, TEXT("extra-agents.json"));
	if (Rows.Num() == 0)
	{
		// Distinguish "user removed every extra" from "registry not loaded
		// yet, so we could not emit rows for still-installed extras".
		// Wiping the file in the latter case would drop every
		// registry-installed extra agent until the next hostd spawn.
		bool bExpectedExtras = false;
		if (Settings)
		{
			for (const FString& InstalledId : Settings->InstalledAgentIds)
			{
				if (InstalledId != TEXT("claude-acp") && InstalledId != TEXT("codex-acp"))
				{
					bExpectedExtras = true;
					break;
				}
			}
			if (!bExpectedExtras)
			{
				for (const FACPAgentSettingsEntry& Entry : Settings->CustomAgents)
				{
					if (!Entry.AgentName.IsEmpty() && !Entry.ExecutablePath.FilePath.IsEmpty())
					{
						bExpectedExtras = true;
						break;
					}
				}
			}
		}
		if (!bExpectedExtras)
		{
			IFileManager::Get().Delete(*FilePath, /*RequireExists=*/false);
			if (OutSnapshotComplete) *OutSnapshotComplete = true;
			return FString();
		}
		if (FPaths::FileExists(FilePath))
		{
			const bool bRead = !OutRows || ReadExtraAgentRows(FilePath, *OutRows);
			if (OutSnapshotComplete) *OutSnapshotComplete = bRead;
			return FilePath;
		}
		return FString();
	}

	FString Json;
	const TSharedRef<TJsonWriter<>> Writer = TJsonWriterFactory<>::Create(&Json);
	FJsonSerializer::Serialize(Rows, Writer);

	IFileManager::Get().MakeDirectory(*StateRoot, /*Tree=*/true);
	if (!FFileHelper::SaveStringToFile(Json, *FilePath,
		FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM))
	{
		if (FPaths::FileExists(FilePath))
		{
			UE_LOG(LogNeoStackAI, Warning,
				TEXT("RuntimeHostBridge: cannot rewrite %s; using the last good extra-agents file"), *FilePath);
			const bool bRead = !OutRows || ReadExtraAgentRows(FilePath, *OutRows);
			if (OutSnapshotComplete) *OutSnapshotComplete = bRead;
			return FilePath;
		}
		UE_LOG(LogNeoStackAI, Warning,
			TEXT("RuntimeHostBridge: cannot write %s; added agents will be unavailable"), *FilePath);
		return FString();
	}
	if (OutRows) *OutRows = Rows;
	if (OutSnapshotComplete) *OutSnapshotComplete = true;
	return FilePath;
}
}

TSharedPtr<FJsonObject> FRuntimeHostSessionBridge::BuildEditorMcpServerEntry()
{
	if (DetachedRuntimeEnabled())
	{
		if (TSharedPtr<FJsonObject> Bridge = EditorBridgeMcpServerEntry())
		{
			return Bridge;
		}
		UE_LOG(LogNeoStackAI, Warning,
			TEXT("RuntimeHostBridge: the NeoStack bridge is not bundled next to the plugin; editor tools will not survive an editor restart"));
	}
	return EditorMcpServerEntry();
}

#if WITH_DEV_AUTOMATION_TESTS
TOptional<bool> FRuntimeHostSessionBridge::DetachedModeOverrideForTest;
#endif

FString FRuntimeHostSessionBridge::DaemonStateRoot()
{
	return RuntimeStateRoot();
}

bool FRuntimeHostSessionBridge::IsDetachedRuntimeEnabled()
{
#if WITH_DEV_AUTOMATION_TESTS
	if (DetachedModeOverrideForTest.IsSet()) return DetachedModeOverrideForTest.GetValue();
#endif
	const UACPSettings* Settings = UACPSettings::Get();
	return Settings && Settings->bDetachedRuntime;
}

bool FRuntimeHostSessionBridge::IsDaemonAttached() const
{
	return bDaemonMode && Client.IsValid() && Client->IsReady();
}

void FRuntimeHostSessionBridge::LogRuntimeStatus()
{
	check(IsInGameThread());
	const bool bConnected = Client.IsValid() && Client->IsConnectedOrConnecting();
	UE_LOG(LogNeoStackAI, Log, TEXT("NSAI.RuntimeStatus: detached=%s mode=%s connected=%s ready=%s daemonPid=%u runtimeVersion=%s updatePending=%s page=%s"),
		IsDetachedRuntimeEnabled() ? TEXT("on") : TEXT("off"),
		bDaemonMode ? TEXT("daemon") : TEXT("child"),
		bConnected ? TEXT("yes") : TEXT("no"),
		(Client.IsValid() && Client->IsReady()) ? TEXT("yes") : TEXT("no"),
		ConnectedDaemonPid,
		Client.IsValid() ? *Client->GetRuntimeVersion() : TEXT(""),
		bRuntimeUpdatePending ? TEXT("yes") : TEXT("no"),
		DaemonPageUrl.IsEmpty() ? TEXT("none") : *DaemonPageUrl);
	for (const auto& Pair : Sessions)
	{
		const FBridgeSession& Session = Pair.Value;
		UE_LOG(LogNeoStackAI, Log, TEXT("NSAI.RuntimeStatus: session %s attached=%s prompting=%s awaitingReattach=%s lastLocalSeq=%llu"),
			*Pair.Key,
			Session.bAttached ? TEXT("yes") : TEXT("no"),
			(Session.LastState == EACPClientState::Prompting) ? TEXT("yes") : TEXT("no"),
			Session.bAwaitingReattach ? TEXT("yes") : TEXT("no"),
			Session.LastLocalSeq.IsSet() ? Session.LastLocalSeq.GetValue() : 0ull);
	}
	if (!IsDaemonAttached())
	{
		return;
	}
	Client->SendRequest(TEXT("runtime.status"), MakeShared<FJsonObject>(),
		[](bool bOk, TSharedPtr<FJsonObject> Payload)
		{
			if (!bOk || !Payload.IsValid())
			{
				UE_LOG(LogNeoStackAI, Warning, TEXT("NSAI.RuntimeStatus: runtime.status failed"));
				return;
			}
			double Connections = 0, OpenSessions = 0, ActiveTurns = 0, BusySessions = 0, IdleForMs = 0;
			FString Version;
			Payload->TryGetNumberField(TEXT("connections"), Connections);
			Payload->TryGetNumberField(TEXT("openSessions"), OpenSessions);
			Payload->TryGetNumberField(TEXT("activeTurns"), ActiveTurns);
			Payload->TryGetNumberField(TEXT("busySessions"), BusySessions);
			Payload->TryGetNumberField(TEXT("idleForMs"), IdleForMs);
			Payload->TryGetStringField(TEXT("hostdVersion"), Version);
			UE_LOG(LogNeoStackAI, Log, TEXT("NSAI.RuntimeStatus: daemon connections=%d openSessions=%d activeTurns=%d busySessions=%d idleForMs=%.0f hostdVersion=%s"),
				static_cast<int32>(Connections), static_cast<int32>(OpenSessions), static_cast<int32>(ActiveTurns), static_cast<int32>(BusySessions), IdleForMs, *Version);
		});
}

FString FRuntimeHostSessionBridge::GetDaemonPageLaunchUrl(const FString& SessionId) const
{
	if (DaemonPageUrl.IsEmpty() || DaemonPageToken.IsEmpty())
	{
		return FString();
	}
	// The page turns the token into a cookie and redirects to "/"; browsers carry
	// the fragment across that redirect, so the chat is selected on arrival.
	FString Url = DaemonPageUrl + TEXT("?token=") + DaemonPageToken;
	if (!SessionId.IsEmpty())
	{
		Url += TEXT("#session=") + FGenericPlatformHttp::UrlEncode(SessionId);
	}
	return Url;
}

int32 FRuntimeHostSessionBridge::CountActiveTurns() const
{
	int32 Count = 0;
	for (const TPair<FString, FBridgeSession>& Pair : Sessions)
	{
		if (Pair.Value.LastState == EACPClientState::Prompting) ++Count;
	}
	return Count;
}

TArray<FString> FRuntimeHostSessionBridge::GetPromptingSessions() const
{
	TArray<FString> Ids;
	for (const TPair<FString, FBridgeSession>& Pair : Sessions)
	{
		if (Pair.Value.LastState == EACPClientState::Prompting) Ids.Add(Pair.Key);
	}
	return Ids;
}

void FRuntimeHostSessionBridge::PumpClientFrames()
{
	check(IsInGameThread());
	if (Client.IsValid()) Client->PumpFrames();
}

bool FRuntimeHostSessionBridge::ConsumeReattachPending()
{
	const bool bPending = bReattachPending;
	bReattachPending = false;
	return bPending;
}

FString FRuntimeHostSessionBridge::ResolvedStateRoot() const
{
#if WITH_DEV_AUTOMATION_TESTS
	if (StateRootOverride.IsSet()) return StateRootOverride.GetValue();
#endif
	return RuntimeStateRoot();
}

void FRuntimeHostSessionBridge::WireClientDelegates()
{
	// This bridge owns the client and outlives it (Shutdown disconnects before
	// destruction), so callbacks address this instance, never the singleton.
	Client->OnSessionEvent.AddLambda([this](const FString& SessionId, TSharedPtr<FJsonObject> Record)
	{
		HandleSessionEvent(SessionId, Record);
	});
	Client->OnSessionState.AddLambda([this](const FString& SessionId, TSharedPtr<FJsonObject> Frame)
	{
		HandleSessionState(SessionId, Frame);
	});
	Client->OnFatal.AddLambda([this](const FString& Code, const FString& Message)
	{
		UE_LOG(LogNeoStackAI, Error, TEXT("RuntimeHostBridge: fatal %s: %s"), *Code, *Message);
		HandleClientLost(FString::Printf(TEXT("The shared agent runtime failed: %s"), *Message));
	});
	Client->OnDisconnected.AddLambda([this](const FString& Reason)
	{
		HandleClientLost(Reason.IsEmpty() ? TEXT("The shared agent runtime exited unexpectedly") : Reason);
	});
	Client->OnProgress.AddLambda([this](const FString& AgentId, const FString& Phase,
		const FString& Label, uint64 Received, uint64 Total)
	{
		HandleInstallProgress(AgentId, Phase, Label, Received, Total);
	});
	Client->OnConnected.AddLambda([this]
	{
		HandleDaemonConnected();
	});
}

bool FRuntimeHostSessionBridge::EnsureDaemonConnected(FString* OutError)
{
	check(IsInGameThread());
	if (Client.IsValid() && Client->IsConnectedOrConnecting())
	{
		return true;
	}
	const FString Executable = ResolveSidecarExecutable();
	if (Executable.IsEmpty())
	{
		if (OutError) *OutError = TEXT("No shared runtime sidecar executable configured");
		return false;
	}
	if (Client.IsValid())
	{
		// An errored or disconnected daemon client: its loss handler already
		// decided what happens to the sessions it carried.
		Client.Reset();
	}
	else if (!bDaemonMode && Sessions.Num() > 0)
	{
		// Switching from the child runtime: it is gone with its sessions.
		FailAllSessions(TEXT("The shared agent runtime restarted"));
	}
	bDaemonMode = true;
	const FString StateRoot = ResolvedStateRoot();
	const FString SharedRoot = DesktopSharedStateRoot();
	const FString RuntimeRoot = SharedRoot.IsEmpty() ? FString() : FPaths::Combine(SharedRoot, TEXT("runtimes"));
	const FString ExtraAgentsPath = WriteExtraAgentsFile(StateRoot);
	Client = MakeShared<FRuntimeHostClient, ESPMode::ThreadSafe>();
	bConfigurationApplyAllowed = true;
	AgentConfigurationApply->Invalidate(TEXT("The runtime connection changed. Saved configuration application must be confirmed again."));
	WireClientDelegates();

	// A published daemon whose process still runs is the one to join.
	NeoStackDaemon::FManifest Manifest;
	const bool bHasManifest = NeoStackDaemon::ReadManifest(StateRoot, Manifest);
	if (bHasManifest && NeoStackDaemon::IsManifestLive(Manifest))
	{
		FString ConnectError;
		if (Client->ConnectDaemon(Manifest.Endpoint(), TEXT("neostack-plugin"), &ConnectError))
		{
			return true;
		}
		UE_LOG(LogNeoStackAI, Warning, TEXT("RuntimeHostBridge: the published runtime daemon (pid %u) refused: %s; starting a fresh one"),
			Manifest.Pid, *ConnectError);
	}

	// Spawn one, detached from this editor, and wait for its manifest. Two
	// editors racing here both spawn; the loser exits at once without a
	// manifest and both connect to the winner's.
	FString Arguments = FString::Printf(TEXT("--listen --state-root \"%s\""), *StateRoot);
	if (!RuntimeRoot.IsEmpty())
	{
		Arguments += FString::Printf(TEXT(" --runtime-root \"%s\""), *FPaths::ConvertRelativePathToFull(RuntimeRoot));
	}
	if (!ExtraAgentsPath.IsEmpty())
	{
		Arguments += FString::Printf(TEXT(" --extra-agents \"%s\""), *ExtraAgentsPath);
	}
	uint32 SpawnedPid = 0;
	FString SpawnError;
	bool bSpawned = false;
#if WITH_DEV_AUTOMATION_TESTS
	if (SpawnOverride)
	{
		bSpawned = SpawnOverride(StateRoot, Arguments, SpawnedPid, &SpawnError);
	}
	else
#endif
	{
		bSpawned = NeoStackDaemon::SpawnDetached(Executable, Arguments, StateRoot, SpawnedPid, &SpawnError);
	}
	if (!bSpawned)
	{
		Client.Reset();
		if (OutError) *OutError = SpawnError;
		return false;
	}
	const uint32 StalePid = bHasManifest ? Manifest.Pid : 0;
	const uint64 StaleStartedAt = bHasManifest ? Manifest.StartedAtMs : 0;
	// A fresh machine downloads the managed toolchain before the daemon can
	// listen; the same window session.start already tolerates.
	const double WindowSeconds = RuntimeToolchainInstalled() ? 30.0 : 900.0;
	Client->BeginDaemonWait(
		[StateRoot, StalePid, StaleStartedAt](FRuntimeHostClient::FDaemonEndpoint& Out)
		{
			NeoStackDaemon::FManifest Fresh;
			if (!NeoStackDaemon::ReadManifest(StateRoot, Fresh)) return false;
			if (StalePid != 0 && Fresh.Pid == StalePid && Fresh.StartedAtMs == StaleStartedAt) return false;
			if (!NeoStackDaemon::IsManifestLive(Fresh)) return false;
			Out = Fresh.Endpoint();
			return true;
		},
		[SpawnedPid] { return SpawnedPid == 0 || FPlatformProcess::IsApplicationRunning(SpawnedPid); },
		WindowSeconds, TEXT("neostack-plugin"));
	return true;
}

void FRuntimeHostSessionBridge::HandleDaemonConnected()
{
	check(IsInGameThread());
	if (!bDaemonMode || !Client.IsValid())
	{
		return;
	}
	NeoStackDaemon::FManifest Manifest;
	if (NeoStackDaemon::ReadManifest(ResolvedStateRoot(), Manifest))
	{
		ConnectedDaemonPid = Manifest.Pid;
		ConnectedDaemonStartedAtMs = Manifest.StartedAtMs;
		DaemonPageUrl = Manifest.PageUrl();
		DaemonPageToken = DaemonPageUrl.IsEmpty() ? FString() : Manifest.Token;
	}
	bRuntimeUpdatePending = false;
	FString Bundled;
#if WITH_DEV_AUTOMATION_TESTS
	if (BundledIdentityOverride.IsSet()) Bundled = BundledIdentityOverride.GetValue();
	else
#endif
	{
		Bundled = NeoStackDaemon::ReadBundledIdentity(ResolveSidecarExecutable());
	}
	const FString Running = Client->GetRuntimeVersion();
	if (Bundled.IsEmpty() || Running.IsEmpty() || Bundled == Running)
	{
		ContinueDaemonConnected();
		return;
	}
	// A daemon left over from an older plugin build. Replace it now if nothing
	// is using it; otherwise keep working through it and try again later.
	UE_LOG(LogNeoStackAI, Warning, TEXT("RuntimeHostBridge: the running runtime daemon (%s) differs from the bundled build (%s)"), *Running, *Bundled);
	const TWeakPtr<FRuntimeHostClient, ESPMode::ThreadSafe> WeakClient = Client;
	Client->SendRequest(TEXT("runtime.status"), MakeShared<FJsonObject>(),
		[this, WeakClient](bool bOk, TSharedPtr<FJsonObject> Payload)
		{
			const TSharedPtr<FRuntimeHostClient, ESPMode::ThreadSafe> Pinned = WeakClient.Pin();
			if (!Pinned.IsValid() || Pinned != Client) return;
			double Connections = 0, ActiveTurns = 0, OpenSessions = 0;
			if (bOk && Payload.IsValid())
			{
				Payload->TryGetNumberField(TEXT("connections"), Connections);
				Payload->TryGetNumberField(TEXT("activeTurns"), ActiveTurns);
				Payload->TryGetNumberField(TEXT("openSessions"), OpenSessions);
			}
			if (!bOk || Connections > 1 || ActiveTurns > 0 || OpenSessions > 0 || Sessions.Num() > 0)
			{
				bRuntimeUpdatePending = true;
				UE_LOG(LogNeoStackAI, Log, TEXT("RuntimeHostBridge: runtime update pending; the daemon is busy"));
				ContinueDaemonConnected();
				return;
			}
			Client->SendRequest(TEXT("runtime.shutdown"), MakeShared<FJsonObject>(),
				[this, WeakClient](bool bStopping, TSharedPtr<FJsonObject>)
				{
					const TSharedPtr<FRuntimeHostClient, ESPMode::ThreadSafe> Stopping = WeakClient.Pin();
					if (!Stopping.IsValid() || Stopping != Client) return;
					if (!bStopping)
					{
						bRuntimeUpdatePending = true;
						ContinueDaemonConnected();
						return;
					}
					UE_LOG(LogNeoStackAI, Log, TEXT("RuntimeHostBridge: replacing the idle runtime daemon with the bundled build"));
					// This runs inside the client's own dispatcher; swap on the next tick.
					TSharedPtr<FRuntimeHostClient, ESPMode::ThreadSafe> Old = Client;
					Client.Reset();
					AsyncTask(ENamedThreads::GameThread, [this, Old]() mutable
					{
						if (Old.IsValid()) { Old->Disconnect(FRuntimeHostClient::EDisconnectMode::Detach); Old.Reset(); }
						// The old daemon releases its lock as it exits; a short grace
						// covers the race before the fresh spawn takes it.
						FPlatformProcess::Sleep(0.3f);
						FString Error;
						if (!EnsureConnected(&Error))
						{
							UE_LOG(LogNeoStackAI, Error, TEXT("RuntimeHostBridge: could not start the bundled runtime daemon: %s"), *Error);
						}
					});
				}, 15.0f);
		}, 15.0f);
}

void FRuntimeHostSessionBridge::ContinueDaemonConnected()
{
	check(IsInGameThread());
	// Sessions this bridge still tracks (a dropped socket within one editor
	// life) subscribe again from where they left off.
	TArray<FString> Reattach;
	for (TPair<FString, FBridgeSession>& Pair : Sessions)
	{
		if (Pair.Value.bAwaitingReattach) Reattach.Add(Pair.Key);
	}
	for (const FString& SessionId : Reattach)
	{
		if (const FBridgeSession* Session = Sessions.Find(SessionId))
		{
			AttachSession(SessionId, Session->LastLocalSeq);
		}
	}
	// Chats the daemon kept running for this project resume and attach after
	// the list refresh (DetachedRuntimeReattach consumes this flag).
	bReattachPending = true;
	OnRuntimeConnected.Broadcast();
	RefreshChatList();
}

void FRuntimeHostSessionBridge::AttachSession(const FString& SessionId, TOptional<uint64> AfterSeq)
{
	check(IsInGameThread());
	FBridgeSession* Session = Sessions.Find(SessionId);
	if (!Session || !Client.IsValid())
	{
		return;
	}
	const FGuid Lifetime = Session->PlanGoalLifetime;
	Session->bAttachInsteadOfStart = false;
	Session->bAwaitingReattach = false;
	Session->bAttached = false;
	Session->bRuntimeReady = false;
	const TSharedPtr<FJsonObject> Params = MakeShared<FJsonObject>();
	Params->SetStringField(TEXT("sessionId"), SessionId);
	if (AfterSeq.IsSet())
	{
		Params->SetNumberField(TEXT("afterSeq"), static_cast<double>(AfterSeq.GetValue()));
	}
	Client->SendRequest(TEXT("session.attach"), Params,
		[this, SessionId, Lifetime](bool bOk, TSharedPtr<FJsonObject> Payload)
		{
			FBridgeSession* Live = Sessions.Find(SessionId);
			if (!Live || Live->PlanGoalLifetime != Lifetime) return;
			if (bOk)
			{
				Live->bAttached = true;
				return;
			}
			FString Code, Message;
			if (Payload.IsValid())
			{
				Payload->TryGetStringField(TEXT("code"), Code);
				Payload->TryGetStringField(TEXT("message"), Message);
			}
			if (Code == TEXT("SESSION_NOT_OPEN"))
			{
				// The daemon no longer runs this chat (it finished, or the
				// daemon was replaced): an ordinary resume start it is.
				UE_LOG(LogNeoStackAI, Log, TEXT("RuntimeHostBridge: %s is no longer open in the daemon; resuming it instead"), *SessionId);
				SendResumedSessionStart(SessionId);
				return;
			}
			UE_LOG(LogNeoStackAI, Error, TEXT("RuntimeHostBridge: session.attach failed for %s: %s"), *SessionId, *Message);
			BroadcastState(SessionId, *Live, EACPClientState::Error,
				Message.IsEmpty() ? TEXT("Could not reattach to the running agent") : Message);
		}, 30.0f);
	BroadcastState(SessionId, *Session, EACPClientState::Initializing, FString());
}

bool FRuntimeHostSessionBridge::EnsureConnected(FString* OutError)
{
	check(IsInGameThread());
	if (IsDetachedRuntimeEnabled())
	{
		return EnsureDaemonConnected(OutError);
	}
	if (bDaemonMode)
	{
		// The setting was switched off: the daemon keeps running on its own;
		// this editor goes back to a child runtime of its own.
		if (Client.IsValid())
		{
			const TSharedPtr<FRuntimeHostClient, ESPMode::ThreadSafe> Closing = Client;
			Client.Reset();
			Closing->Disconnect(FRuntimeHostClient::EDisconnectMode::Detach);
		}
		bDaemonMode = false;
	}
	bool bHasRunningRuntimeSession = false;
	for (const auto& Pair : Sessions) bHasRunningRuntimeSession |= Pair.Value.bRuntimeReady;
	if (bCatalogUnavailable && Client && !bHasRunningRuntimeSession)
	{
		bCatalogUnavailable = false;
		Client->Disconnect();
		Client.Reset();
	}

	if (Client.IsValid() && Client->IsConnectedOrConnecting())
	{
		// Ready, or spawned moments ago (requests queue behind the hello).
		return true;
	}
	const FString Executable = ResolveSidecarExecutable();
	if (Executable.IsEmpty())
	{
		if (OutError) *OutError = TEXT("No shared runtime sidecar executable configured");
		return false;
	}
	// A dead/errored client is being replaced: every session it carried lives
	// in a process that is gone. Fail them over before the swap so nothing
	// routes stale ids into a runtime that never heard of them.
	if (Client.IsValid() || Sessions.Num() > 0)
	{
		FailAllSessions(TEXT("The shared agent runtime restarted"));
	}
	Client = MakeShared<FRuntimeHostClient, ESPMode::ThreadSafe>();
	bConfigurationApplyAllowed = true;
	AgentConfigurationApply->Invalidate(TEXT("The runtime connection changed. Saved configuration application must be confirmed again."));
	Client->OnSessionEvent.AddLambda([](const FString& SessionId, TSharedPtr<FJsonObject> Record)
	{
		FRuntimeHostSessionBridge::Get().HandleSessionEvent(SessionId, Record);
	});
	Client->OnSessionState.AddLambda([](const FString& SessionId, TSharedPtr<FJsonObject> Frame)
	{
		FRuntimeHostSessionBridge::Get().HandleSessionState(SessionId, Frame);
	});
	Client->OnFatal.AddLambda([](const FString& Code, const FString& Message)
	{
		UE_LOG(LogNeoStackAI, Error, TEXT("RuntimeHostBridge: fatal %s: %s"), *Code, *Message);
		FRuntimeHostSessionBridge::Get().HandleClientLost(
			FString::Printf(TEXT("The shared agent runtime failed: %s"), *Message));
	});
	Client->OnDisconnected.AddLambda([](const FString& Reason)
	{
		FRuntimeHostSessionBridge::Get().HandleClientLost(
			Reason.IsEmpty() ? TEXT("The shared agent runtime exited unexpectedly") : Reason);
	});
	Client->OnProgress.AddLambda([](const FString& AgentId, const FString& Phase,
		const FString& Label, uint64 Received, uint64 Total)
	{
		FRuntimeHostSessionBridge::Get().HandleInstallProgress(AgentId, Phase, Label, Received, Total);
	});

	FRuntimeHostClient::FLaunchConfig Config;
	Config.ExecutablePath = Executable;
	// The desktop app's global agent state: same catalog, same journals, same
	// managed toolchain. Chats made in either surface list in the other, and
	// bun/node/adapters download once per machine. Updated clients use short
	// catalog transactions and retain per-chat journal ownership. Older clients
	// may still refuse coexistence; failed startup exposes reconnect guidance.
	const FString SharedRoot = DesktopSharedStateRoot();
	if (!SharedRoot.IsEmpty())
	{
		Config.StateRoot = FPaths::Combine(SharedRoot, TEXT("agents"));
		Config.RuntimeRoot = FPaths::Combine(SharedRoot, TEXT("runtimes"));
	}
	else
	{
		Config.StateRoot = FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("NeoStack"), TEXT("RuntimeHost"));
	}
	Config.ExtraAgentsPath = WriteExtraAgentsFile(Config.StateRoot);
	Config.ClientVersion = TEXT("neostack-plugin");
	FString ConnectError;
	if (!Client->Connect(Config, &ConnectError))
	{
		if (OutError) *OutError = ConnectError;
		Client.Reset();
		return false;
	}
	// No eager session.list here: on a cold boot the catalog wait could
	// queue ahead of the user's actual session.start. The sidebar refreshes
	// via GetSessions/RequestSessionList when it needs the list.
	return true;
}

const FRuntimeHostSessionBridge::FAgentConfigurationApplyState& FRuntimeHostSessionBridge::GetAgentConfigurationApplyState() const
{
	return AgentConfigurationApply->GetState();
}

FSimpleMulticastDelegate& FRuntimeHostSessionBridge::OnAgentConfigurationApplyChanged()
{
	return AgentConfigurationApply->OnChanged;
}

void FRuntimeHostSessionBridge::NoteSavedAgentConfiguration(const FString& Revision)
{
	AgentConfigurationApply->NoteSaved(Revision);
}

bool FRuntimeHostSessionBridge::CanApplyAgentConfiguration() const
{
	return bConfigurationApplyAllowed && !IsEngineExitRequested() && !AgentConfigurationApply->GetState().IsPending()
		&& Client && Client->IsReady() && Client->SupportsProviderReloadReceipt();
}

TSharedPtr<FRuntimeHostClient, ESPMode::ThreadSafe> FRuntimeHostSessionBridge::GetCurrentReadyClient() const
{
	check(IsInGameThread());
	return !IsEngineExitRequested() && Client && Client->IsReady() ? Client : nullptr;
}

bool FRuntimeHostSessionBridge::ApplySavedAgentConfiguration(const FACPCustomAgentDraft& Draft, const FString& Revision, FString& Error)
{
	check(IsInGameThread());
	Error.Reset();
	if (AgentConfigurationApply->GetState().IsPending())
	{ Error = TEXT("A configuration apply is already awaiting confirmation. Saved settings are retained."); return false; }
	if (!CanApplyAgentConfiguration())
	{
		Error = TEXT("Live apply requires a connected runtime with verified configuration receipts. Saved settings take effect after an editor restart.");
		AgentConfigurationApply->Reject(Error, true); return false;
	}
	const UACPSettings* Settings = UACPSettings::Get();
	if (!Settings) { Error = TEXT("Plugin settings are unavailable."); AgentConfigurationApply->Reject(Error); return false; }
	FACPAgentManager& Manager = FACPAgentManager::Get();
	TArray<FACPAgentConfig> Configs;
	uint64 ManagerGeneration = 0;
	if (!Manager.PrepareCustomAgentConfigs(Draft, Configs, ManagerGeneration, Error))
	{ AgentConfigurationApply->Reject(Error); return false; }
	TArray<FACPRegistryAgent> Metadata;
	const auto& Registry = FACPRegistryClient::Get();
	for (const auto& Config : Configs)
	{
		if (!Config.RegistryId.IsEmpty())
			if (const auto* Agent = Registry.FindAgent(Config.RegistryId)) Metadata.Add(*Agent);
	}
	TArray<TSharedPtr<FJsonValue>> Rows;
	TArray<FString> Ids;
	if (!NeoStackCustomAgents::BuildApplyRows(Draft, Configs, Settings->InstalledAgentIds, Metadata,
		FACPRegistryClient::GetCurrentPlatformKey(), [](const FString& Path) { return FPaths::FileExists(Path); }, Rows, Ids, Error))
	{ AgentConfigurationApply->Reject(Error); return false; }
	TArray<FACPAgentConfig> CustomConfigs;
	for (const auto& Entry : Draft.CustomAgents)
	{
		FACPAgentConfig Config;
		NeoStackCustomAgents::BuildRuntimeConfig(Entry, FPaths::ProjectDir(), Config);
		CustomConfigs.Add(MoveTemp(Config));
	}
	AgentConfigurationApply->NoteSaved(Revision);
	return AgentConfigurationApply->Submit(Client, Revision, Rows, Ids,
		[CustomConfigs = MoveTemp(CustomConfigs), ManagerGeneration]()
		{ return FACPAgentManager::Get().PublishCustomAgentConfigs(CustomConfigs, ManagerGeneration); }, Error);
}

bool FRuntimeHostSessionBridge::ReloadAgentConfiguration(FString* OutError)
{
	check(IsInGameThread());
	FString Error;
	if (AgentConfigurationApply->GetState().IsPending())
	{ if (OutError) *OutError = TEXT("A configuration apply is already awaiting confirmation."); return false; }
	const UACPSettings* Settings = UACPSettings::Get();
	if (!Settings) { if (OutError) *OutError = TEXT("Plugin settings are unavailable."); return false; }
	const FString Revision = TEXT("registry-") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
	AgentConfigurationApply->NoteSaved(Revision);
	// InstalledAgentIds were already persisted by the caller. No sidecar is
	// launched, and no previous extra-agents file is treated as the new draft.
	if (!Client || !Client->IsReady())
	{
		AgentConfigurationApply->Reject(TEXT("Selection saved. The runtime is not connected; an editor restart will load the saved configuration."), true);
		return true;
	}
	FACPCustomAgentDraft Draft; Draft.CustomAgents = Settings->CustomAgents; Draft.AgentPathOverrides = Settings->AgentPathOverrides;
	const bool bAccepted = ApplySavedAgentConfiguration(Draft, Revision, Error);
	if (!bAccepted && OutError) *OutError = Error;
	return bAccepted;
}
bool FRuntimeHostSessionBridge::RequestAgentUpdates(bool bCheck, FString* OutError)
{
	check(IsInGameThread());
	bAgentUpdateCheckQueued |= bCheck;
	if (bAgentUpdatesPending || (!bAgentUpdateCheckQueued && FPlatformTime::Seconds() - LastAgentUpdateRequest < 2.0)) return true;
	LastAgentUpdateRequest = FPlatformTime::Seconds();
	auto PublishError = [](const FString& Error)
	{
		FRuntimeHostSessionBridge& Bridge = FRuntimeHostSessionBridge::Get();
		Bridge.CachedAgentUpdates.Empty();
		for (const TCHAR* Id : {TEXT("claude-acp"), TEXT("codex-acp")})
		{
			TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
			Row->SetStringField(TEXT("agentId"), Id);
			Row->SetStringField(TEXT("error"), Error);
			Bridge.CachedAgentUpdates.Add(MakeShared<FJsonValueObject>(Row));
		}
	};
	FString Error;
	if (!EnsureConnected(&Error))
	{
		PublishError(Error);
		if (OutError) *OutError = Error;
		return false;
	}
	TSharedPtr<FJsonObject> Params = MakeShared<FJsonObject>();
	Params->SetBoolField(TEXT("check"), bAgentUpdateCheckQueued);
	bAgentUpdateCheckQueued = false;
	bAgentUpdatesPending = true;
	const TWeakPtr<FRuntimeHostClient, ESPMode::ThreadSafe> ExpectedClient = Client;
	const bool bSent = Client->SendRequest(TEXT("runtime.agent_updates"), Params,
		[PublishError, ExpectedClient](bool bOk, TSharedPtr<FJsonObject> Payload)
		{
			FRuntimeHostSessionBridge& Bridge = FRuntimeHostSessionBridge::Get();
			if (!ExpectedClient.IsValid() || Bridge.Client != ExpectedClient.Pin()) return;
			Bridge.bAgentUpdatesPending = false;
			const TArray<TSharedPtr<FJsonValue>>* Rows = nullptr;
			if (bOk && Payload.IsValid() && Payload->TryGetArrayField(TEXT("agents"), Rows))
			{
				Bridge.CachedAgentUpdates = *Rows;
			}
			else
			{
				FString Message = TEXT("Could not read agent versions. Update the plugin and restart the editor if this runtime is too old.");
				if (Payload.IsValid()) Payload->TryGetStringField(TEXT("message"), Message);
				PublishError(Message);
			}
			if (Bridge.bAgentUpdateCheckQueued) Bridge.RequestAgentUpdates(true);
		});
	if (!bSent)
	{
		bAgentUpdatesPending = false;
		Error = TEXT("Could not contact the agent updater");
		PublishError(Error);
		if (OutError) *OutError = Error;
	}
	return bSent;
}

bool FRuntimeHostSessionBridge::CreateSession(const FString& SessionId, const FString& AgentName,
	const FString& WorkingDirectory, FString* OutError, const FString& RequestedAuthMethod)
{
	check(IsInGameThread());
	if (SessionId.IsEmpty() || AgentName.IsEmpty())
	{
		if (OutError) *OutError = TEXT("Session id and agent name are required");
		return false;
	}
	if (!EnsureConnected(OutError))
	{
		return false;
	}

	FBridgeSession Session;
	Session.AgentName = AgentName;
	Session.WorkingDirectory = WorkingDirectory;
	InvalidateReplayProjection(SessionId);
	Sessions.Add(SessionId, MoveTemp(Session));
	LatestSessionForAgent.Add(AgentName, SessionId);

	const FString Cwd = FPaths::ConvertRelativePathToFull(
		WorkingDirectory.IsEmpty() ? FPaths::ProjectDir() : WorkingDirectory);
	const TSharedPtr<FJsonObject> Params = MakeShared<FJsonObject>();
	Params->SetStringField(TEXT("sessionId"), SessionId);
	Params->SetStringField(TEXT("agentId"), ProviderIdForAgent(AgentName));
	Params->SetStringField(TEXT("cwd"), Cwd);
	if (!RequestedAuthMethod.IsEmpty()) Params->SetStringField(TEXT("requestedAuthMethod"), RequestedAuthMethod);
	if (const TSharedPtr<FJsonObject> Meta = SessionStartMeta(AgentName))
	{
		Params->SetObjectField(TEXT("meta"), Meta);
	}
	if (const TSharedPtr<FJsonObject> McpEntry = BuildEditorMcpServerEntry())
	{
		TArray<TSharedPtr<FJsonValue>> Servers;
		Servers.Add(MakeShared<FJsonValueObject>(McpEntry));
		Params->SetArrayField(TEXT("mcpServers"), Servers);
	}
	else
	{
		// The MCP registration only happens at session.start, so this session
		// runs WITHOUT editor tools for its whole life — loud warning, not a
		// silent downgrade.
		UE_LOG(LogNeoStackAI, Warning,
			TEXT("RuntimeHostBridge: editor MCP server is not running; session %s starts without Unreal editor tools"),
			*SessionId);
	}

	// A fresh machine downloads the managed toolchain before the runtime can
	// answer — give that case a long window and a download status.
	const bool bFirstRun = !RuntimeToolchainInstalled();
	const FGuid StartOwner = Sessions.FindChecked(SessionId).PlanGoalLifetime;
	const bool bSent = Client->SendRequest(RequestedAuthMethod.IsEmpty() ? TEXT("session.start") : TEXT("session.start_authenticated"), Params,
		[SessionId, StartOwner, bExplicitAccount = !RequestedAuthMethod.IsEmpty()](bool bOk, TSharedPtr<FJsonObject> Payload)
		{
			if (!bOk)
			{
				FString Message;
				if (Payload.IsValid())
				{
					Payload->TryGetStringField(TEXT("message"), Message);
				}
				UE_LOG(LogNeoStackAI, Error, TEXT("RuntimeHostBridge: session.start failed for %s: %s"),
					*SessionId, *Message);
				FString Code;
				if (Payload) Payload->TryGetStringField(TEXT("code"), Code);
				if (bExplicitAccount && Code == TEXT("UNSUPPORTED_METHOD"))
					Message = TEXT("Update NeoStack's runtime to connect this account, then retry.");
				FRuntimeHostSessionBridge& Bridge = FRuntimeHostSessionBridge::Get();
				if (Code == TEXT("SESSION_ALREADY_OPEN") && Bridge.bDaemonMode && Bridge.Client.IsValid() && Bridge.Client->SupportsAttach())
				{
					// The daemon already runs this chat (started before an
					// editor restart): subscribe to it rather than fail.
					if (FBridgeSession* Session = Bridge.Sessions.Find(SessionId); Session && Session->PlanGoalLifetime == StartOwner)
					{
						Bridge.AttachSession(SessionId, TOptional<uint64>());
					}
					return;
				}
				if (FBridgeSession* Session = Bridge.Sessions.Find(SessionId); Session && Session->PlanGoalLifetime == StartOwner)
				{
					Session->QueuedPrompts.Reset();
					Session->bStartRejected = Code == TEXT("CATALOG_UNAVAILABLE");
					Bridge.bCatalogUnavailable |= Session->bStartRejected;
					Bridge.BroadcastState(SessionId, *Session, EACPClientState::Error, Message);
				}
			}
		},
		// 300s even past first run: a toolchain version bump re-downloads
		// without the bun dir ever going missing, so first-run detection
		// cannot see it coming.
		/*TimeoutSeconds=*/bFirstRun ? 900.0f : 300.0f);
	if (!bSent)
	{
		Sessions.Remove(SessionId);
		if (OutError) *OutError = TEXT("The shared runtime rejected the session request");
		return false;
	}
	if (FBridgeSession* Tracked = Sessions.Find(SessionId))
	{
		const FString CachedMessage = FreshProgressMessageForAgent(AgentName);
		const FString InitialMessage = !CachedMessage.IsEmpty()
			? CachedMessage
			: (bFirstRun
				? TEXT("Downloading the local runtime...")
				: FString());
		BroadcastState(SessionId, *Tracked, EACPClientState::Initializing, InitialMessage);
	}
	return true;
}

bool FRuntimeHostSessionBridge::SendPrompt(const FString& SessionId, const FACPAgentPrompt& Prompt,
	FString* OutError)
{
	check(IsInGameThread());
	const FBridgeSession* ReplaySession = Sessions.Find(SessionId);
	if (ReplaySession && (ReplaySession->bReplaying || ReplaySession->bReplayProjectionPending || ReplaySession->bReplayFailed))
	{
		if (OutError) *OutError = ReplaySession->bReplayFailed
			? TEXT("The saved conversation must finish loading before you can send. Continue this chat to retry.")
			: TEXT("Wait for the saved conversation to finish loading before sending.");
		return false;
	}
	if (!Sessions.Contains(SessionId) || !Client.IsValid() || !Client->IsConnectedOrConnecting())
	{
		if (OutError) *OutError = TEXT("The shared runtime is not connected to this session.");
		return false;
	}
	if (ReplaySession && (ReplaySession->LastState == EACPClientState::Error || ReplaySession->LastState == EACPClientState::Disconnected))
	{
		if (OutError) *OutError = ReplaySession->LastStateMessage.IsEmpty()
			? TEXT("The agent did not connect. Retry the connection before sending.") : ReplaySession->LastStateMessage;
		return false;
	}
	FBridgeSession* PromptSession = Sessions.Find(SessionId);
	const bool bHasImages = Prompt.Attachments.ContainsByPredicate([](const FACPContextAttachment& Attachment)
	{
		return Attachment.Type == EACPAttachmentType::ImageAsset
			&& !Attachment.ImageAttachment.ImageBase64.IsEmpty();
	});
	if (bHasImages && PromptSession && PromptSession->bImageSupportKnown && !PromptSession->bSupportsImage)
	{
		if (OutError) *OutError = TEXT("This agent does not support image attachments.");
		return false;
	}
	const TSharedPtr<FJsonObject> Params = MakeShared<FJsonObject>();
	Params->SetStringField(TEXT("sessionId"), SessionId);
	if (Prompt.Presentation)
	{
		FString Encoded, Error;
		TSharedPtr<FJsonObject> PresentationObject;
		if (!NeoStackPromptPresentation::Serialize(*Prompt.Presentation, Encoded, Error)
			|| !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Encoded), PresentationObject))
		{
			if (OutError) *OutError = Error.IsEmpty() ? TEXT("The prompt display metadata could not be prepared.") : Error;
			return false;
		}
		Params->SetStringField(TEXT("commandId"), Prompt.Presentation->CommandId);
		// Older hosts ignore this additive field. Only the advertised capability
		// certifies retention; queued prompts retain metadata before hello arrives.
		Params->SetObjectField(TEXT("presentation"), PresentationObject);
	}
	else
	{
		Params->SetStringField(TEXT("commandId"), FString::Printf(TEXT("prompt-%s"), *FGuid::NewGuid().ToString(EGuidFormats::Short)));
	}
	// Prompt assembly: system prompt, attachments, text.
	TArray<TSharedPtr<FJsonValue>> Content = ACPRequests::BuildPromptContent(
		PromptSession ? PromptSession->AgentName : FString(),
		Prompt,
		PromptSession ? !PromptSession->bFirstPromptSent : true);
	Params->SetArrayField(TEXT("content"), Content);
	{
		TSharedPtr<FJsonObject> Props = MakeShared<FJsonObject>();
		Props->SetStringField(TEXT("chat_session_id"), SessionId);
		Props->SetStringField(TEXT("transport"), TEXT("runtime_host"));
		FNeoTelemetry::Get().Capture(TEXT("prompt_sent"), Props);
	}

	FBridgeSession* Session = Sessions.Find(SessionId);
	if (Session) Session->LastPromptParams = Params;
	bool bSent = true;
	if (Session && !Session->bRuntimeReady)
	{
		if (!Client->ValidateDeferredRequest(TEXT("session.prompt"), Params, OutError)) return false;
		// Accepted, held until the runtime reports ready; an early send would
		// bounce with a retryable RUNTIME_NOT_READY the user never sees.
		Session->QueuedPrompts.Add(Params);
	}
	else
	{
		bSent = DispatchPrompt(SessionId, Params, OutError);
	}
	if (bSent && Session)
	{
		Session->bFirstPromptSent = true;
		FACPAgentManager::Get().OnAgentPromptSent.Broadcast(SessionId, Session->AgentName, Prompt.Text);
	}
	if (!bSent && OutError && OutError->IsEmpty())
	{
		*OutError = TEXT("The shared runtime did not accept this prompt.");
	}
	return bSent;
}

bool FRuntimeHostSessionBridge::DispatchPrompt(const FString& SessionId,
	const TSharedPtr<FJsonObject>& Params, FString* OutError)
{
	return Client->SendRequest(TEXT("session.prompt"), Params,
		[SessionId](bool bOk, TSharedPtr<FJsonObject> Payload)
		{
			if (bOk)
			{
				return;
			}
			FString Message;
			if (Payload.IsValid())
			{
				Payload->TryGetStringField(TEXT("message"), Message);
			}
			UE_LOG(LogNeoStackAI, Error, TEXT("RuntimeHostBridge: prompt rejected for %s: %s"),
				*SessionId, *Message);
			FRuntimeHostSessionBridge& Bridge = FRuntimeHostSessionBridge::Get();
			if (const FBridgeSession* Session = Bridge.Sessions.Find(SessionId))
			{
				FACPAgentManager::Get().OnAgentError.Broadcast(
					SessionId, Session->AgentName, -1,
					Message.IsEmpty() ? TEXT("The shared runtime rejected the prompt") : Message);
			}
		}, 30.0f, OutError);
}

bool FRuntimeHostSessionBridge::CancelPrompt(const FString& SessionId)
{
	check(IsInGameThread());
	FBridgeSession* Session = Sessions.Find(SessionId);
	if (!Session || !Client.IsValid() || !Client->IsConnectedOrConnecting())
	{
		return false;
	}
	// A prompt still queued client-side (session not ready yet) was never
	// sent — dropping it here is the cancel; the ready-state flush must not
	// fire a prompt the user already stopped.
	if (Session->QueuedPrompts.Num() > 0)
	{
		Session->QueuedPrompts.Reset();
		BroadcastState(SessionId, *Session,
			Session->bRuntimeReady ? EACPClientState::InSession : EACPClientState::Initializing,
			FString());
		return true;
	}
	const TSharedPtr<FJsonObject> Params = MakeShared<FJsonObject>();
	Params->SetStringField(TEXT("sessionId"), SessionId);
	return Client->SendRequest(TEXT("session.cancel"), Params, LoggedResponse(TEXT("session.cancel"), SessionId));
}

bool FRuntimeHostSessionBridge::SessionNeedsAuthentication(const FString& SessionId) const
{
	check(IsInGameThread());
	const FBridgeSession* Session = Sessions.Find(SessionId);
	return Session && Session->bNeedsAuthentication;
}

TOptional<FRuntimeHostSessionBridge::FAuthProgress> FRuntimeHostSessionBridge::GetAuthProgress(const FString& SessionId) const
{
	check(IsInGameThread());
	const FBridgeSession* Session = Sessions.Find(SessionId);
	return Session ? Session->AuthProgress : TOptional<FAuthProgress>();
}

FString FRuntimeHostSessionBridge::GetAuthFailure(const FString& SessionId) const
{
	check(IsInGameThread());
	const FBridgeSession* Session = Sessions.Find(SessionId);
	return Session ? Session->AuthFailure : FString();
}

bool FRuntimeHostSessionBridge::SubmitAuthInput(const FString& SessionId, const FString& Text,
	TFunction<void(bool, const FString&)> Completion, FString* OutError)
{
	check(IsInGameThread());
	auto Refuse = [OutError](const FString& Message) { if (OutError) *OutError = Message; return false; };
	const FString Code = Text.TrimStartAndEnd();
	if (Code.IsEmpty() || Code.Len() > 4096 || Code.Contains(TEXT("\n")) || Code.Contains(TEXT("\r")))
		return Refuse(TEXT("Paste the code on a single line."));
	const FBridgeSession* Session = Sessions.Find(SessionId);
	if (!Session || !Session->AuthProgress.IsSet()) return Refuse(TEXT("No sign-in is waiting for a code in this chat."));
	if (!Client || !Client->IsReady()) return Refuse(TEXT("The runtime is disconnected."));
	if (!Client->SupportsAuthInput()) return Refuse(TEXT("Update NeoStack to paste sign-in codes here."));
	auto Params = MakeShared<FJsonObject>();
	Params->SetStringField(TEXT("sessionId"), SessionId);
	Params->SetStringField(TEXT("text"), Code);
	return Client->SendRequest(TEXT("runtime.auth_input"), Params,
		[Completion = MoveTemp(Completion)](bool bOk, TSharedPtr<FJsonObject> Reply)
		{
			FString Message;
			if (!bOk && Reply) Reply->TryGetStringField(TEXT("message"), Message);
			if (!bOk && Message.IsEmpty()) Message = TEXT("The sign-in did not accept the code.");
			if (Completion) Completion(bOk, Message);
		}, 30.f, OutError);
}

bool FRuntimeHostSessionBridge::BeginAuthenticationRetry(const FString& SessionId, const FString& RequestedAuthMethod, TFunction<bool()> IsCurrent,
	TFunction<void(bool, const FString&)> Completion, FString* OutError)
{
	check(IsInGameThread());
	auto Refuse = [OutError, &SessionId](const TCHAR* Message)
	{
		UE_LOG(LogNeoStackAI, Log, TEXT("RuntimeHostBridge: %s sign-in retry refused: %s"), *SessionId, Message);
		if (OutError) *OutError = Message; return false;
	};
	if (RequestedAuthMethod.IsEmpty()) return Refuse(TEXT("Choose a sign-in method before retrying."));
	FBridgeSession* Session = Sessions.Find(SessionId);
	if (!Session || Session->AuthenticationRetryOwner || Session->bToolActive || Session->bReplaying || Session->bReplayProjectionPending
		|| (Session->LastState != EACPClientState::Error && Session->LastState != EACPClientState::Disconnected))
		return Refuse(TEXT("Sign-in retry is available only for a failed or disconnected chat."));
	if (!Client || !Client->IsReady()) return Refuse(TEXT("The runtime is disconnected. Reconnect it before retrying sign-in."));
	const FGuid AdmissionLifetime = Session->PlanGoalLifetime;
	if (!IsCurrent || !IsCurrent()) return Refuse(TEXT("This sign-in view is no longer current."));
	// The UI owner may synchronously navigate while validating its identity.
	Session = Sessions.Find(SessionId);
	if (!Session || Session->PlanGoalLifetime != AdmissionLifetime || Session->AuthenticationRetryOwner || Session->bToolActive
		|| (Session->LastState != EACPClientState::Error && Session->LastState != EACPClientState::Disconnected))
		return Refuse(TEXT("The chat changed before sign-in retry."));
	const FGuid Lifetime = Session->PlanGoalLifetime;
	const FString Configuration = GetAgentConfigurationApplyState().SavedRevision;
	const auto ExpectedClient = Client;
	Session->AuthenticationRetryOwner = MakeShared<FAuthenticationRetry>();
	const TWeakPtr<FAuthenticationRetry> Owner = Session->AuthenticationRetryOwner;
	Session->AuthenticationRetryOwner->bTerminalObserved = Session->bRuntimeTerminalObserved;
	Session->AuthenticationRetryOwner->Deadline = FPlatformTime::Seconds() + 30.;
	Session->bAuthenticationRestartSent = false;
	Session->bRuntimeReady = false;
	const auto Current = [this, Owner, ExpectedClient, Lifetime, Configuration, SessionId, IsCurrent=MoveTemp(IsCurrent)]() -> bool
	{
		if (!Owner.IsValid()) return false;
		const auto* Live = Sessions.Find(SessionId);
		if (!Live || Live->PlanGoalLifetime != Lifetime || Live->AuthenticationRetryOwner != Owner.Pin()
			|| Client != ExpectedClient || !ExpectedClient->IsReady() || GetAgentConfigurationApplyState().SavedRevision != Configuration) return false;
		if (!IsCurrent()) return false;
		Live = Sessions.Find(SessionId);
		return Owner.IsValid() && Live && Live->PlanGoalLifetime == Lifetime && Live->AuthenticationRetryOwner == Owner.Pin()
			&& Client == ExpectedClient && ExpectedClient->IsReady() && GetAgentConfigurationApplyState().SavedRevision == Configuration;
	};
	const auto Finish = [this, Owner, SessionId, Lifetime, Completion=MoveTemp(Completion)](bool Ok, const FString& Message)
	{
		if (!Owner.IsValid()) return;
		auto* Live = Sessions.Find(SessionId);
		if (!Live || Live->PlanGoalLifetime != Lifetime || Live->AuthenticationRetryOwner != Owner.Pin()) return;
		Live->AuthenticationRetryOwner.Reset();
		if (!Ok) BroadcastState(SessionId, *Live, EACPClientState::Error, Message);
		if (Completion) Completion(Ok, Message);
	};
	const auto Retry = Session->AuthenticationRetryOwner;
	Retry->IsCurrent = Current; Retry->Finish = Finish;
	Retry->Start = [this, SessionId, RequestedAuthMethod, Current, Finish, ExpectedClient, Owner]()
	{
		const auto ActiveRetry = Owner.Pin();
		if (!ActiveRetry || !Current()) { Finish(false, TEXT("Sign-in retry expired.")); return; }
		auto* Live = Sessions.Find(SessionId);
		auto Start = MakeShared<FJsonObject>();
		Start->SetStringField(TEXT("sessionId"), SessionId);
		Start->SetStringField(TEXT("agentId"), ProviderIdForAgent(Live->AgentName));
		Start->SetStringField(TEXT("cwd"), FPaths::ConvertRelativePathToFull(Live->WorkingDirectory.IsEmpty() ? FPaths::ProjectDir() : Live->WorkingDirectory));
		// A native provider session can only be resumed onto its own chat ID.
		Start->SetStringField(TEXT("resumeSessionId"), SessionId);
		Start->SetStringField(TEXT("requestedAuthMethod"), RequestedAuthMethod);
		if (const auto Meta = SessionStartMeta(Live->AgentName)) Start->SetObjectField(TEXT("meta"), Meta);
		if (const auto Mcp = BuildEditorMcpServerEntry()) Start->SetArrayField(TEXT("mcpServers"), {MakeShared<FJsonValueObject>(Mcp)});
		if (!Current()) { Finish(false, TEXT("Sign-in retry expired.")); return; }
		Live = Sessions.Find(SessionId);
		Live->bRuntimeReady = false; Live->bAuthenticationRestartSent = true;
		ActiveRetry->bStartPending = true;
		const bool Started = ExpectedClient->SendRequest(TEXT("session.resume_authenticated"), Start,
			[this, SessionId, Current, Finish, Owner](bool StartedOk, TSharedPtr<FJsonObject> StartedReply)
			{
				if (!Owner.IsValid()) return;
				if (!Current()) { Finish(false, TEXT("Sign-in retry expired.")); return; }
				const auto RetryState = Owner.Pin();
				if (!StartedOk && StartedReply)
				{
					FString Code; StartedReply->TryGetStringField(TEXT("code"), Code);
					if (Code == TEXT("UNSUPPORTED_METHOD"))
					{ Finish(false, TEXT("Update NeoStack to retry this sign-in, then try again.")); return; }
					if (Code == TEXT("SESSION_ALREADY_OPEN"))
					{
						RetryState->bStartPending = false;
						RetryState->NextAttempt = FPlatformTime::Seconds() + .2;
						if (auto* Waiting = Sessions.Find(SessionId)) Waiting->bAuthenticationRestartSent = false;
						return;
					}
				}
				bool Accepted = false;
				if (!StartedOk || !StartedReply || !StartedReply->TryGetBoolField(TEXT("accepted"), Accepted) || !Accepted)
				{
					FString Error = TEXT("The runtime did not accept restarting sign-in.");
					if (StartedReply) StartedReply->TryGetStringField(TEXT("message"), Error);
					Finish(false, Error); return;
				}
				Finish(true, TEXT("Sign-in restart accepted. Waiting for the agent."));
			}, 120.f);
		if (!Started) { Finish(false, TEXT("The runtime rejected the sign-in restart request.")); return; }
		Live = Sessions.Find(SessionId);
		if (Live && Owner.IsValid()) BroadcastState(SessionId, *Live, EACPClientState::Initializing, TEXT("Restarting sign-in"));
	};
	auto Params = MakeShared<FJsonObject>(); Params->SetStringField(TEXT("sessionId"), SessionId);
	const bool Sent = ExpectedClient->SendRequest(TEXT("session.close"), Params,
		[this, SessionId, Current, Finish, ExpectedClient, Owner](bool Ok, TSharedPtr<FJsonObject> Reply)
		{
			if (!Owner.IsValid()) return;
			if (!Current()) { Finish(false, TEXT("Sign-in retry expired because the chat or configuration changed.")); return; }
			bool Closed = false;
			if (!Ok || !Reply || !Reply->TryGetBoolField(TEXT("closed"), Closed) || !Closed)
			{
				FString Error = TEXT("The runtime did not confirm closing this chat.");
				if (Reply) Reply->TryGetStringField(TEXT("message"), Error);
				Finish(false, Error); return;
			}
			if (const auto ClosingRetry = Owner.Pin()) ClosingRetry->bCloseAcknowledged = true;
		}, 30.f);
	if (!Sent) { Session = Sessions.Find(SessionId); if (Session) Session->AuthenticationRetryOwner.Reset(); return Refuse(TEXT("The runtime rejected the close request.")); }
	if (!AuthenticationRetryTicker.IsValid())
		AuthenticationRetryTicker = FTSTicker::GetCoreTicker().AddTicker(
			FTickerDelegate::CreateRaw(this, &FRuntimeHostSessionBridge::TickAuthenticationRetries), .1f);
	return true;
}

bool FRuntimeHostSessionBridge::TickAuthenticationRetries(float)
{
	TArray<FString> Ids; Sessions.GetKeys(Ids);
	for (const FString& Id : Ids)
	{
		const auto* Session = Sessions.Find(Id);
		const auto Retry = Session ? Session->AuthenticationRetryOwner : nullptr;
		if (!Retry) continue;
		if (!Retry->IsCurrent()) { Retry->Finish(false, TEXT("Sign-in retry expired because the chat or configuration changed.")); continue; }
		if (!Retry->bStartPending && FPlatformTime::Seconds() >= Retry->Deadline)
		{ Retry->Finish(false, TEXT("The agent did not finish closing. Retry sign-in when it has stopped.")); continue; }
		if (Retry->bCloseAcknowledged && Retry->bTerminalObserved && !Retry->bStartPending
			&& FPlatformTime::Seconds() >= Retry->NextAttempt) Retry->Start();
	}
	for (const auto& Pair : Sessions) if (Pair.Value.AuthenticationRetryOwner) return true;
	// Also safe when a diagnostic advances this method directly: resetting the
	// weak handle alone would orphan the raw callback in the core ticker.
	FTSTicker::RemoveTicker(AuthenticationRetryTicker);
	AuthenticationRetryTicker.Reset(); return false;
}

void FRuntimeHostSessionBridge::CloseSession(const FString& SessionId)
{
	check(IsInGameThread());
	if (!Sessions.Contains(SessionId))
	{
		return;
	}
	UE_LOG(LogNeoStackAI, Log, TEXT("RuntimeHostBridge: closing %s"), *SessionId);
	InvalidateReplayProjection(SessionId);
	if (Client.IsValid() && Client->IsConnectedOrConnecting())
	{
		const TSharedPtr<FJsonObject> Params = MakeShared<FJsonObject>();
		Params->SetStringField(TEXT("sessionId"), SessionId);
		Client->SendRequest(TEXT("session.close"), Params, LoggedResponse(TEXT("session.close"), SessionId));
	}
	Sessions.Remove(SessionId);
	OnToolTerminalChanged.Broadcast(SessionId);
	PendingResumeCwd.Remove(SessionId);
	DropPendingRequestsForSession(SessionId);
	RefreshGoalControlTicker();
	OnPlanGoalChanged.Broadcast(SessionId);
	for (auto It = LatestSessionForAgent.CreateIterator(); It; ++It)
	{
		if (It.Value() == SessionId)
		{
			It.RemoveCurrent();
		}
	}
	RefreshChatList();
}

void FRuntimeHostSessionBridge::DropPendingRequestsForSession(const FString& SessionId)
{
	for (auto It = PendingPermissionRequests.CreateIterator(); It; ++It)
		if (It.Value().SessionId == SessionId) It.RemoveCurrent();
	for (auto It = PendingElicitationRequests.CreateIterator(); It; ++It)
		if (It.Value().SessionId == SessionId) It.RemoveCurrent();
	// A session closed with a form/permission still open would otherwise leak
	// its pending-map entries forever (only Shutdown clears the whole maps).
	for (auto It = PendingPermissionSessions.CreateIterator(); It; ++It)
	{
		if (It.Value() == SessionId)
		{
			It.RemoveCurrent();
		}
	}
	for (auto It = PendingElicitationSessions.CreateIterator(); It; ++It)
	{
		if (It.Value() == SessionId)
		{
			It.RemoveCurrent();
		}
	}
}

bool FRuntimeHostSessionBridge::HasLiveSession(const FString& SessionId) const
{
	const FBridgeSession* Session = Sessions.Find(SessionId);
	return Session && !Session->bReplayFailed && !Session->bStartRejected;
}

bool FRuntimeHostSessionBridge::RespondToPermission(const FString& SessionId,
	const FString& PermissionId, const FString& OptionId, TSharedPtr<FJsonObject> OutcomeMeta)
{
	check(IsInGameThread());
	if (!Sessions.Contains(SessionId) || !Client.IsValid() || !Client->IsConnectedOrConnecting())
	{
		return false;
	}
	const TSharedPtr<FJsonObject> Outcome = MakeShared<FJsonObject>();
	if (OptionId.IsEmpty())
	{
		Outcome->SetStringField(TEXT("outcome"), TEXT("cancelled"));
	}
	else
	{
		Outcome->SetStringField(TEXT("outcome"), TEXT("selected"));
		Outcome->SetStringField(TEXT("optionId"), OptionId);
		// AskUserQuestion answers travel in the ACP outcome's `_meta`
		// (SelectedPermissionOutcome.meta) and must be forwarded.
		if (OutcomeMeta.IsValid() && OutcomeMeta->Values.Num() > 0)
		{
			Outcome->SetObjectField(TEXT("_meta"), OutcomeMeta);
		}
	}
	const TSharedPtr<FJsonObject> Params = MakeShared<FJsonObject>();
	Params->SetStringField(TEXT("sessionId"), SessionId);
	Params->SetStringField(TEXT("permissionId"), PermissionId);
	Params->SetObjectField(TEXT("outcome"), Outcome);
	return Client->SendRequest(TEXT("session.permission_response"), Params, InteractionResponse(TEXT("session.permission_response"), SessionId, PermissionId));
}

FRuntimeHostClient::FResponseCallback FRuntimeHostSessionBridge::InteractionResponse(const FString& What, const FString& SessionId, const FString& RequestId)
{
	// "Queued" is not "delivered". A refused answer leaves the agent waiting, so
	// the prompt that sent it has to come back to life instead of reading "sent".
	return [this, What, SessionId, RequestId](bool bOk, TSharedPtr<FJsonObject> Payload)
	{
		if (bOk) return;
		FString Message;
		if (Payload.IsValid()) Payload->TryGetStringField(TEXT("message"), Message);
		UE_LOG(LogNeoStackAI, Error, TEXT("RuntimeHostBridge: %s failed for %s: %s"), *What, *SessionId, *Message);
		OnInteractionResponseRejected.Broadcast(SessionId, RequestId, Message);
	};
}

bool FRuntimeHostSessionBridge::SetSessionConfigValue(const FString& SessionId,
	const FString& ConfigId, const FString& Value)
{
	return SendSessionConfigValue(SessionId, ConfigId, MakeShared<FJsonValueString>(Value));
}

bool FRuntimeHostSessionBridge::SetSessionConfigBoolean(const FString& SessionId,
	const FString& ConfigId, bool Value)
{
	return SendSessionConfigValue(SessionId, ConfigId, MakeShared<FJsonValueBoolean>(Value));
}

bool FRuntimeHostSessionBridge::SendSessionConfigValue(const FString& SessionId,
	const FString& ConfigId, TSharedRef<FJsonValue> Value)
{
	check(IsInGameThread());
	if (!Sessions.Contains(SessionId)) return false;
	const TSharedPtr<FJsonObject> Params = MakeShared<FJsonObject>();
	Params->SetStringField(TEXT("sessionId"), SessionId);
	Params->SetStringField(TEXT("configId"), ConfigId);
	Params->SetField(TEXT("value"), MoveTemp(Value));
#if WITH_DEV_AUTOMATION_TESTS
	if (ConfigRequestOverride) return ConfigRequestOverride(Params);
#endif
	if (!Client.IsValid() || !Client->IsConnectedOrConnecting()) return false;
	return Client->SendRequest(TEXT("session.set_config"), Params, LoggedResponse(TEXT("session.set_config"), SessionId));
}

FString FRuntimeHostSessionBridge::FindSessionForElicitation(const FString& ElicitationId) const
{
	if (const FString* SessionId = PendingElicitationSessions.Find(ElicitationId))
	{
		return *SessionId;
	}
	return FString();
}

bool FRuntimeHostSessionBridge::RespondToElicitation(const FString& SessionId,
	const FString& ElicitationId, const FString& ResponseJson)
{
	check(IsInGameThread());
	if (!Sessions.Contains(SessionId) || !Client.IsValid() || !Client->IsConnectedOrConnecting())
	{
		return false;
	}
	TSharedPtr<FJsonObject> Response;
	if (!ResponseJson.IsEmpty())
	{
		const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(ResponseJson);
		FJsonSerializer::Deserialize(Reader, Response);
	}
	if (!Response.IsValid())
	{
		// A malformed answer must still unblock the turn — decline it.
		Response = MakeShared<FJsonObject>();
		Response->SetStringField(TEXT("action"), TEXT("cancel"));
	}
	PendingElicitationSessions.Remove(ElicitationId);
	const TSharedPtr<FJsonObject> Params = MakeShared<FJsonObject>();
	Params->SetStringField(TEXT("sessionId"), SessionId);
	Params->SetStringField(TEXT("elicitationId"), ElicitationId);
	Params->SetObjectField(TEXT("response"), Response);
	return Client->SendRequest(TEXT("session.elicitation_response"), Params,
		InteractionResponse(TEXT("session.elicitation_response"), SessionId, ElicitationId));
}

bool FRuntimeHostSessionBridge::KillTerminal(const FString& SessionId, const FString& TerminalId)
{
	check(IsInGameThread());
	if (!Sessions.Contains(SessionId) || TerminalId.IsEmpty() || !Client.IsValid() || !Client->IsConnectedOrConnecting())
	{
		return false;
	}
	const TSharedPtr<FJsonObject> Params = MakeShared<FJsonObject>();
	Params->SetStringField(TEXT("sessionId"), SessionId);
	Params->SetStringField(TEXT("terminalId"), TerminalId);
	return Client->SendRequest(TEXT("session.kill_terminal"), Params,
		LoggedResponse(TEXT("session.kill_terminal"), SessionId));
}

bool FRuntimeHostSessionBridge::GetToolTerminal(const FString& SessionId, const FGuid& MessageId, const FString& ToolCallId, FRuntimeToolTerminalSnapshot& Out) const
{
	check(IsInGameThread());
	Out = {};
	const auto* Session = Sessions.Find(SessionId);
	if (!Session || Session->bReplaying || Session->bReplayFailed || Session->LastState != EACPClientState::Prompting
		|| !Client || !Client->IsReady()) return false;
	// One borrowed current-message lookup on the GT, not a transcript copy/scan.
	const auto* Active = FACPSessionManager::Get().GetActiveSession(SessionId);
	if (!Active || Active->bIsLoadingHistory || !Active->Messages.IsValidIndex(Active->CurrentStreamingMessageIndex)) return false;
	const auto& Message = Active->Messages[Active->CurrentStreamingMessageIndex];
	if (Message.MessageId != MessageId || !Message.bIsStreaming || Message.Role != EACPMessageRole::Assistant) return false;
	if (!Session->ToolTerminals.Read(MessageId, ToolCallId, Out) || !Out.SessionId.Equals(SessionId, ESearchCase::CaseSensitive)
		|| Out.Lease != Session->PlanGoalLifetime) { Out = {}; return false; }
	return true;
}

bool FRuntimeHostSessionBridge::StopToolTerminal(const FRuntimeToolTerminalSnapshot& Expected)
{
	check(IsInGameThread());
	FRuntimeToolTerminalSnapshot Current;
	if (!GetToolTerminal(Expected.SessionId, Expected.MessageId, Expected.ToolCallId, Current)
		|| !Current.SameOwner(Expected) || Current.State != ERuntimeToolTerminalState::Running) return false;
	FBridgeSession* Session = Sessions.Find(Expected.SessionId);
	const bool Sent = Session && Session->ToolTerminals.RequestStop(Expected, [this](const FString& Id, const FString& Terminal)
	{
		// Existing transport reports admission only. Its logged completion has no
		// view/cache pointer and cannot mutate a replacement lease or claim exit.
		return KillTerminal(Id, Terminal);
	});
	OnToolTerminalChanged.Broadcast(Expected.SessionId);
	return Sent;
}

bool FRuntimeHostSessionBridge::ResumeSession(const FString& SessionId, const FString& AgentName,
	const FString& WorkingDirectory, FString* OutError)
{
	check(IsInGameThread());
	if (SessionId.IsEmpty() || AgentName.IsEmpty())
	{
		if (OutError) *OutError = TEXT("Session id and agent name are required");
		return false;
	}
	if (const FBridgeSession* Failed = Sessions.Find(SessionId); Failed && Failed->bStartRejected)
	{
		// The catalog refused creation, so there is no runtime journal to resume.
		return CreateSession(SessionId, AgentName, WorkingDirectory, OutError);
	}
	if (!EnsureConnected(OutError))
	{
		return false;
	}

	FBridgeSession Session;
	Session.AgentName = AgentName;
	Session.bReplaying = true;
	if (bDaemonMode)
	{
		// A chat the daemon kept running is attached after replay, not restarted.
		const FRuntimeChatSummary* Cached = CachedChats.FindByPredicate(
			[&SessionId](const FRuntimeChatSummary& Chat) { return Chat.SessionId == SessionId; });
		Session.bAttachInsteadOfStart = Cached && Cached->bLive;
	}
	Session.ReplayGeneration = NextReplayGeneration++;
	Session.ReplayWriteAllowed = MakeShared<TAtomic<bool>, ESPMode::ThreadSafe>(true);
	InvalidateReplayProjection(SessionId);
	Sessions.Add(SessionId, MoveTemp(Session));
	LatestSessionForAgent.Add(AgentName, SessionId);
	// Working directory travels with the deferred session.start.
	PendingResumeCwd.Add(SessionId, WorkingDirectory);

	FACPSessionManager::Get().SetSessionLoadingHistory(SessionId, true);
	const FGuid PersistenceLifetime = Sessions.FindChecked(SessionId).PlanGoalLifetime;
	if (!*PersistenceCallbackLifetime) PersistenceCallbackLifetime = MakeShared<bool>(true);
	const TWeakPtr<bool> OwnerLifetime = PersistenceCallbackLifetime;
	FString PersistenceError;
	if (!FACPSessionManager::Get().RequestPersistenceBarrier(SessionId,
		[this, SessionId, PersistenceLifetime, OwnerLifetime](bool Ok, const FString& Error)
		{
			const auto Owner = OwnerLifetime.Pin();
			if (!Owner || !*Owner) { FACPSessionManager::Get().ReleasePersistenceBarrier(SessionId, false); return; }
			auto* Live = Sessions.Find(SessionId);
			if (!Live || Live->PlanGoalLifetime != PersistenceLifetime)
			{ FACPSessionManager::Get().ReleasePersistenceBarrier(SessionId, false); return; }
			if (!Ok) { FailReplay(SessionId, Error); return; }
			Live->bPersistenceBarrierHeld = true;
			RequestHistoryPage(SessionId, FString());
		}, PersistenceError))
	{ FailReplay(SessionId, PersistenceError); if (OutError) *OutError = PersistenceError; return false; }
	return true;
}

void FRuntimeHostSessionBridge::RequestHistoryPage(const FString& SessionId, const FString& Cursor)
{
	const FBridgeSession* Session = Sessions.Find(SessionId);
	if (!Session || !Session->bReplaying || Session->bReplayFailed || !Client) return;
	const FGuid Lifetime = Session->PlanGoalLifetime;
	const uint64 Generation = Session->ReplayGeneration;
	const TSharedPtr<FJsonObject> Params = MakeShared<FJsonObject>();
	Params->SetStringField(TEXT("sessionId"), SessionId);
	if (!Cursor.IsEmpty())
	{
		Params->SetStringField(TEXT("cursor"), Cursor);
	}
	// Client-owned callbacks are completed during Shutdown after Sessions is
	// cleared. Capture this bridge, never the global singleton, and gate the
	// response against the exact resume that admitted it.
	const auto SendingClient = Client;
	SendingClient->SendRequest(TEXT("session.load"), Params,
		[this, SessionId, Lifetime, Generation](bool bOk, TSharedPtr<FJsonObject> Payload)
		{ HandleHistoryPageResponse(SessionId, Lifetime, Generation, bOk, Payload); },
		/*TimeoutSeconds=*/60.0f);
}

void FRuntimeHostSessionBridge::HandleHistoryPageResponse(const FString& SessionId, const FGuid& Lifetime, uint64 Generation,
	bool bOk, const TSharedPtr<FJsonObject>& Payload)
{
	check(IsInGameThread());
	auto FindCurrent = [&]() -> FBridgeSession*
	{
		FBridgeSession* Current = Sessions.Find(SessionId);
		return Current && Current->PlanGoalLifetime == Lifetime && Current->ReplayGeneration == Generation
			&& Current->bReplaying && !Current->bReplayFailed ? Current : nullptr;
	};
	FBridgeSession* Session = FindCurrent();
	if (!Session) return;
	if (!bOk || !Payload)
	{
		FString Message;
		if (Payload) Payload->TryGetStringField(TEXT("message"), Message);
		UE_LOG(LogNeoStackAI, Error, TEXT("RuntimeHostBridge: session.load failed for %s: %s"), *SessionId, *Message);
		FailReplay(SessionId, Session->bReplayContentStarted
			? TEXT("Some saved messages could not be loaded. The displayed history is incomplete. Continue this chat to retry before sending a message.")
			: TEXT("Saved messages could not be loaded. Your cached history is unchanged. Continue this chat to retry."));
		return;
	}
	const TArray<TSharedPtr<FJsonValue>>* Records = nullptr;
	if (Payload->TryGetArrayField(TEXT("records"), Records))
	{
		for (const TSharedPtr<FJsonValue>& Value : *Records)
		{
			// A replayed goal/plan notifies listeners, which may synchronously
			// close or resume this ID. Never carry a borrowed map pointer across
			// that boundary or apply the remaining page to its replacement.
			Session = FindCurrent();
			if (!Session) return;
			if (Value && Value->Type == EJson::Object)
				ApplyReplayRecord(SessionId, *Session, Value->AsObject());
		}
	}
	Session = FindCurrent();
	if (!Session) return;
	// The last journal sequence this page scanned: an attach continues live
	// delivery exactly after it, with no gap and no duplicate.
	FString EndCursor;
	if (Payload->TryGetStringField(TEXT("endCursor"), EndCursor) && !EndCursor.IsEmpty()) Session->LastLoadEndCursor = EndCursor;
	FString NextCursor;
	if (Payload->TryGetStringField(TEXT("nextCursor"), NextCursor) && !NextCursor.IsEmpty()) RequestHistoryPage(SessionId, NextCursor);
	else FinishReplayAndStart(SessionId);
}

FString FRuntimeHostSessionBridge::ReadReplayPrompt(const TSharedPtr<FJsonObject>& Payload)
{
	const TArray<TSharedPtr<FJsonValue>>* Content = nullptr;
	FString Text;
	if (Payload.IsValid() && Payload->TryGetArrayField(TEXT("content"), Content))
	{
		for (const TSharedPtr<FJsonValue>& Value : *Content)
		{
			const TSharedPtr<FJsonObject> Block = Value.IsValid() ? Value->AsObject() : nullptr;
			FString Type, BlockText;
			if (Block.IsValid() && Block->TryGetStringField(TEXT("type"), Type) && Type == TEXT("text")
				&& Block->TryGetStringField(TEXT("text"), BlockText) && !BlockText.IsEmpty())
			{
				if (!Text.IsEmpty()) Text += TEXT("\n");
				Text += BlockText;
			}
		}
	}
	return Text;
}

void FRuntimeHostSessionBridge::DispatchReplayUpdate(FBridgeSession& Session, const FACPSessionUpdate& Update,
	TFunctionRef<void(const FACPSessionUpdate&)> Emit, TFunction<bool()> IsCurrent)
{
	const bool bText = Update.UpdateType == EACPUpdateType::UserMessageChunk
		|| Update.UpdateType == EACPUpdateType::AgentMessageChunk
		|| Update.UpdateType == EACPUpdateType::AgentThoughtChunk;
	// An imported non-text user turn may have no text but still separates two
	// assistant messages. Only empty assistant/thought chunks are ignorable.
	if (Session.bReplaying && bText && Update.UpdateType != EACPUpdateType::UserMessageChunk && Update.TextChunk.IsEmpty() && !Update.AssistantImage.IsSet()) return;
	const bool bContent = bText || Update.UpdateType == EACPUpdateType::ToolCall
		|| Update.UpdateType == EACPUpdateType::ToolCallUpdate
		|| Update.UpdateType == EACPUpdateType::Error;
	if (Session.bReplaying && bContent && !Session.bReplayContentStarted)
	{
		// An empty/failed session.load must leave the cached transcript usable.
		// Replace it once, immediately before the first accepted content update.
		Session.bReplayContentStarted = true;
		FACPSessionUpdate Started;
		Started.UpdateType = EACPUpdateType::HistoryReplayStarted;
		Emit(Started);
		if (IsCurrent && !IsCurrent()) return;
	}
	Emit(Update);
}

void FRuntimeHostSessionBridge::FinishReplayUpdates(FBridgeSession& Session,
	TFunctionRef<void(const FACPSessionUpdate&)> Emit)
{
	const bool bEmitFinished = Session.bReplaying && Session.bReplayContentStarted;
	// A subscriber can erase or replace this map entry. Publish terminal state
	// first and never touch the borrowed Session after the callback.
	Session.bReplaying = false;
	Session.bReplayContentStarted = false;
	if (bEmitFinished)
	{
		FACPSessionUpdate Finished;
		Finished.UpdateType = EACPUpdateType::HistoryReplayFinished;
		Emit(Finished); // Canonical loading still suppresses persistence here.
	}
}

void FRuntimeHostSessionBridge::FailReplayUpdates(FBridgeSession& Session, FACPSessionManager& SessionManager,
	const FString& SessionId, const FString& Message, TFunctionRef<void(const FACPSessionUpdate&)> Emit,
	TFunction<bool()> IsCurrent)
{
	const bool bEmitError = Session.bReplayContentStarted || Session.bReplayProjectionPending;
	const bool bEmitFinished = Session.bReplaying && Session.bReplayContentStarted;
	if (Session.ReplayWriteAllowed) Session.ReplayWriteAllowed->Store(false);
	Session.bReplaying = false;
	Session.bReplayContentStarted = false;
	Session.bReplayProjectionPending = false;
	Session.bReplayFailed = true;
	Session.bRuntimeReady = false;
	Session.QueuedPrompts.Reset();
	// No borrowed Session use below this point. The manager remains loading
	// through both emissions so a failed prefix cannot be persisted as complete.
	if (bEmitError)
	{
		FACPSessionUpdate Error;
		Error.UpdateType = EACPUpdateType::Error;
		Error.ErrorMessage = Message;
		Emit(Error);
		if (IsCurrent && !IsCurrent()) return;
	}
	if (bEmitFinished)
	{
		FACPSessionUpdate Finished;
		Finished.UpdateType = EACPUpdateType::HistoryReplayFinished;
		Emit(Finished);
		if (IsCurrent && !IsCurrent()) return;
	}
	SessionManager.SetSessionLoadingHistory(SessionId, false);
	SessionManager.SetSessionConnected(SessionId, false);
}

void FRuntimeHostSessionBridge::FailReplay(const FString& SessionId, const FString& Message)
{
	FBridgeSession* Session = Sessions.Find(SessionId);
	if (!Session) return;
	if (Session->bPersistenceBarrierHeld)
	{ Session->bPersistenceBarrierHeld = false; FACPSessionManager::Get().ReleasePersistenceBarrier(SessionId, false); }

	const FString AgentName = Session->AgentName;
	const FGuid Lifetime = Session->PlanGoalLifetime;
	const uint64 Generation = Session->ReplayGeneration;
	const auto IsCurrent = [this, &SessionId, Lifetime, Generation]
	{
		const FBridgeSession* Current = Sessions.Find(SessionId);
		return Current && Current->PlanGoalLifetime == Lifetime && Current->ReplayGeneration == Generation;
	};
	// Remove only this attempt's cwd before subscribers can install a new one.
	PendingResumeCwd.Remove(SessionId);
	FailReplayUpdates(*Session, FACPSessionManager::Get(), SessionId, Message,
		[&](const FACPSessionUpdate& Update)
		{
			FACPAgentManager::Get().OnAgentMessage.Broadcast(SessionId, AgentName, Update);
		}, IsCurrent);
	if (!IsCurrent()) return;
	BroadcastState(SessionId, Sessions.FindChecked(SessionId), EACPClientState::Error, Message);
}

void FRuntimeHostSessionBridge::ApplyReplayRecord(const FString& SessionId, FBridgeSession& Session,
	const TSharedPtr<FJsonObject>& Record)
{
	FString Kind;
	if (!Record->TryGetStringField(TEXT("kind"), Kind))
	{
		return;
	}
	const TSharedPtr<FJsonObject>* PayloadPtr = nullptr;
	if (!Record->TryGetObjectField(TEXT("payload"), PayloadPtr))
	{
		return;
	}
	if (Kind == TEXT("prompt"))
	{
		const FString Text = ReadReplayPrompt(*PayloadPtr);
		if (!Text.IsEmpty())
		{
			FACPSessionUpdate User;
			User.UpdateType = EACPUpdateType::UserMessageChunk;
			User.TextChunk = Text;
			// Use the same user-turn boundary as imported update-only histories:
			// appending directly would leave the previous assistant streaming.
			const FString OwnedId = SessionId;
			const FString AgentName = Session.AgentName;
			const FGuid Lifetime = Session.PlanGoalLifetime;
			const uint64 Generation = Session.ReplayGeneration;
			const uint64 DispatchSerial = ++Session.UpdateDispatchSerial;
			DispatchReplayUpdate(Session, User, [&](const FACPSessionUpdate& Update)
			{
				FACPAgentManager::Get().OnAgentMessage.Broadcast(OwnedId, AgentName, Update);
			}, [this, OwnedId, Lifetime, Generation, DispatchSerial]
			{
				const FBridgeSession* Current = Sessions.Find(OwnedId);
				return Current && Current->PlanGoalLifetime == Lifetime && Current->ReplayGeneration == Generation
					&& Current->UpdateDispatchSerial == DispatchSerial && !Current->bReplayFailed;
			});
		}
		return;
	}
	if (Kind == TEXT("update"))
	{
		// The normal live pipeline: the session manager accumulates while
		// bIsLoadingHistory keeps the mirror from re-journaling history.
		HandleUpdateRecord(SessionId, Session, *PayloadPtr);
		return;
	}
	if (Kind == TEXT("meta"))
	{
		FString Type;
		if ((*PayloadPtr)->TryGetStringField(TEXT("type"), Type) && Type == TEXT("neostackRecordOmitted"))
		{
			const auto Update = MakeShared<FJsonObject>();
			Update->SetStringField(TEXT("sessionUpdate"), TEXT("agent_message_chunk"));
			Update->SetStringField(TEXT("text"), TEXT("[One recorded message is too large to display. Its omitted content is unavailable here.]"));
			const auto Meta = MakeShared<FJsonObject>(); Meta->SetStringField(TEXT("systemStatus"), TEXT("record_omitted")); Update->SetObjectField(TEXT("_meta"), Meta);
			const auto Params = MakeShared<FJsonObject>(); Params->SetObjectField(TEXT("update"), Update);
			HandleUpdateRecord(SessionId, Session, Params); return;
		}
		// A chat the daemon kept running attaches after this replay and never
		// initializes again, so its capabilities exist only in this record.
		if ((*PayloadPtr)->TryGetStringField(TEXT("type"), Type) && Type == TEXT("acpInitialized"))
		{
			ApplyInitializeRecord(Session, *PayloadPtr);
			return;
		}
		if ((*PayloadPtr)->TryGetStringField(TEXT("type"), Type) && Type == TEXT("claudeGoalRawUpdate"))
		{
			const auto Value = (*PayloadPtr)->TryGetField(TEXT("goal"));
			const auto Goal = ParseClaudeGoalRecord(PayloadPtr->ToSharedRef());
			if (Value && (Value->Type == EJson::Null || Goal) && CacheGoal(SessionId, Session, Goal))
				OnPlanGoalChanged.Broadcast(SessionId);
		}
		return;
	}
	// meta / turnEnd / turnError / permission records are historical
	// bookkeeping: no controls, rejections, or requests to re-raise while replaying.
}

void FRuntimeHostSessionBridge::ApplyInitializeRecord(FBridgeSession& Session, const TSharedPtr<FJsonObject>& Payload)
{
	const TSharedPtr<FJsonObject>* Response = nullptr;
	const TSharedPtr<FJsonObject>* Caps = nullptr;
	const TSharedPtr<FJsonObject>* PromptCaps = nullptr;
	if (!Payload.IsValid() || !Payload->TryGetObjectField(TEXT("response"), Response)
		|| !(*Response)->TryGetObjectField(TEXT("agentCapabilities"), Caps)
		|| !(*Caps)->TryGetObjectField(TEXT("promptCapabilities"), PromptCaps)) return;
	// ACP defaults an omitted capability to false; the record itself is what makes that known.
	Session.bSupportsImage = false;
	(*PromptCaps)->TryGetBoolField(TEXT("image"), Session.bSupportsImage);
	Session.bImageSupportKnown = true;
}

void FRuntimeHostSessionBridge::FinishReplayAndStart(const FString& SessionId)
{
	FBridgeSession* Session = Sessions.Find(SessionId);
	if (!Session) return;
	const FString AgentName = Session->AgentName;
	const FGuid Lifetime = Session->PlanGoalLifetime;
	const uint64 Generation = Session->ReplayGeneration;
	const bool bHadContent = Session->bReplayContentStarted;
	// Close the send-admission gap before HistoryReplayFinished can call out.
	Session->bReplayProjectionPending = bHadContent;
	FinishReplayUpdates(*Session, [&](const FACPSessionUpdate& Update)
	{
		FACPAgentManager::Get().OnAgentMessage.Broadcast(SessionId, AgentName, Update);
	});
	Session = Sessions.Find(SessionId);
	if (!Session || Session->PlanGoalLifetime != Lifetime || Session->ReplayGeneration != Generation
		|| Session->bReplayFailed) return;
	if (bHadContent)
	{
		CheckReplayProjection(SessionId, Generation, FACPSessionManager::Get().GetSessionMessageCount(SessionId));
		return;
	}
	StartResumedSession(SessionId);
}

void FRuntimeHostSessionBridge::CheckReplayProjection(const FString& SessionId, uint64 Generation, int32 MessageCount)
{
	const FBridgeSession* Session = Sessions.Find(SessionId);
	if (!Session || Session->ReplayGeneration != Generation) return;
	if (!ReplayProjectionWorker) ReplayProjectionWorker = MakeUnique<FReplayProjectionWorker>();
	auto Job = MakeUnique<FReplayProjectionJob>();
	Job->SessionId = SessionId;
	Job->Generation = Generation;
	Job->Future = ReplayProjectionWorker->TrySubmit<FReplayProjectionResult>(Session->ReplayWriteAllowed, [&]
	{
		return [SessionId, MessageCount](const FReplayProjectionCancellation&)
		{
			FReplayProjectionResult Result;
			Result.bSucceeded = FNeoStackChatStore::Get().NeedsReplayProjection(SessionId, MessageCount, Result.bNeedsWrite);
			return Result;
		};
	});
	if (!Job->Future.IsValid())
	{
		FailReplay(SessionId, TEXT("Saved history is busy or unavailable. Continue this chat to retry before sending."));
		return;
	}
	ReplayProjectionJobs.Add(MoveTemp(Job));
	EnsureReplayProjectionTicker();
}

void FRuntimeHostSessionBridge::WriteReplayProjection(const FString& SessionId, uint64 Generation,
	const FACPSessionMetadata& Metadata, const TArray<FACPChatMessage>& Messages)
{
	const FBridgeSession* Session = Sessions.Find(SessionId);
	if (!Session || Session->ReplayGeneration != Generation) return;
	if (!ReplayProjectionWorker) ReplayProjectionWorker = MakeUnique<FReplayProjectionWorker>();
	auto Job = MakeUnique<FReplayProjectionJob>();
	Job->SessionId = SessionId;
	Job->Generation = Generation;
	Job->bWriting = true;
	Job->Future = ReplayProjectionWorker->TrySubmit<FReplayProjectionResult>(Session->ReplayWriteAllowed, [&]
	{
		// The remaining full GT copy is explicit. Admission precedes that copy,
		// so a rejected queue never owns/releases a large snapshot on the GT.
		return [Metadata, Snapshot = Messages](const FReplayProjectionCancellation& Cancellation) mutable
		{
			FReplayProjectionResult Result;
			Result.bSucceeded = FNeoStackChatStore::Get().ReconcileReplayProjection(Metadata, Snapshot,
				[Cancellation] { return !Cancellation.IsCancelled(); });
			return Result;
		};
	});
	if (!Job->Future.IsValid())
	{
		FailReplay(SessionId, TEXT("Saved history is busy or unavailable. Continue this chat to retry before sending."));
		return;
	}
	ReplayProjectionJobs.Add(MoveTemp(Job));
	EnsureReplayProjectionTicker();
}

void FRuntimeHostSessionBridge::InvalidateReplayProjection(const FString& SessionId)
{
	// Callers may still hold map entries; retirement is synchronous but does not
	// introduce a reentrant callback into their mutation path.
	if (auto* Session = Sessions.Find(SessionId)) Session->ToolTerminals.Reset();
	if (FBridgeSession* Session = Sessions.Find(SessionId))
	{
		if (Session->ReplayWriteAllowed) Session->ReplayWriteAllowed->Store(false);
		if (Session->bPersistenceBarrierHeld)
		{
			Session->bPersistenceBarrierHeld = false;
			if (ReplayProjectionJobs.ContainsByPredicate([&](const auto& Job) { return Job->SessionId == SessionId; }))
				PendingReplayBarrierReleases.Add(SessionId);
			else FACPSessionManager::Get().ReleasePersistenceBarrier(SessionId, true);
		}
	}
}

void FRuntimeHostSessionBridge::EnsureReplayProjectionTicker()
{
	if (!ReplayProjectionTicker.IsValid())
		ReplayProjectionTicker = FTSTicker::GetCoreTicker().AddTicker(
			FTickerDelegate::CreateRaw(this, &FRuntimeHostSessionBridge::TickReplayProjection), 0.01f);
}

bool FRuntimeHostSessionBridge::TickReplayProjection(float)
{
	check(IsInGameThread());
	for (int32 Index = ReplayProjectionJobs.Num() - 1; Index >= 0; --Index)
	{
		if (!ReplayProjectionJobs[Index]->Future.IsReady()) continue;
		TUniquePtr<FReplayProjectionJob> Job = MoveTemp(ReplayProjectionJobs[Index]);
		ReplayProjectionJobs.RemoveAtSwap(Index);
		const FReplayProjectionResult Result = Job->Future.Get();
		FBridgeSession* Session = Sessions.Find(Job->SessionId);
		// A close/retry can replace this session while its immutable snapshot is
		// on a worker. Never start a provider for the old resume attempt.
		if (!Session || Session->ReplayGeneration != Job->Generation
			|| Session->bReplayFailed || !Session->bReplayProjectionPending) continue;
		const FACPActiveSession* Active = FACPSessionManager::Get().GetActiveSession(Job->SessionId);
		if (!Result.bSucceeded || !Active)
		{
			FailReplay(Job->SessionId, TEXT("Saved messages could not be prepared for continuation. Continue this chat to retry before sending."));
			continue;
		}
		if (!Job->bWriting && Result.bNeedsWrite)
		{
			// Ordinary complete caches need neither this full snapshot copy nor a
			// rewrite. Missing, interrupted, or non-contiguous projections do.
			WriteReplayProjection(Job->SessionId, Job->Generation, Active->Metadata, Active->Messages);
		}
		else
		{
			Session->bReplayProjectionPending = false;
			StartResumedSession(Job->SessionId);
		}
	}
	for (auto It = PendingReplayBarrierReleases.CreateIterator(); It; ++It)
	{
		const FString Id = *It;
		if (ReplayProjectionJobs.ContainsByPredicate([&](const auto& Job) { return Job->SessionId == Id; })) continue;
		FACPSessionManager::Get().ReleasePersistenceBarrier(Id, true);
		It.RemoveCurrent();
	}
	if (ReplayProjectionJobs.IsEmpty())
	{
		ReplayProjectionTicker.Reset();
		return false;
	}
	return true;
}

void FRuntimeHostSessionBridge::StartResumedSession(const FString& SessionId)
{
	FBridgeSession* Session = Sessions.Find(SessionId);
	if (!Session || Session->bReplaying || Session->bReplayProjectionPending || Session->bReplayFailed) return;
	if (Session->bPersistenceBarrierHeld)
	{
		Session->bPersistenceBarrierHeld = false;
		FACPSessionManager::Get().ReleasePersistenceBarrier(SessionId, true);
	}
	FACPSessionManager::Get().SetSessionLoadingHistory(SessionId, false);

	FString Cwd;
	PendingResumeCwd.RemoveAndCopyValue(SessionId, Cwd);
	Session->WorkingDirectory = Cwd;
	if (Session->bAttachInsteadOfStart && bDaemonMode && Client.IsValid() && Client->SupportsAttach())
	{
		TOptional<uint64> AfterSeq;
		if (!Session->LastLoadEndCursor.IsEmpty() && Session->LastLoadEndCursor.IsNumeric())
		{
			AfterSeq = FCString::Strtoui64(*Session->LastLoadEndCursor, nullptr, 10);
		}
		AttachSession(SessionId, AfterSeq);
		return;
	}
	SendResumedSessionStart(SessionId);
}

void FRuntimeHostSessionBridge::SendResumedSessionStart(const FString& SessionId)
{
	check(IsInGameThread());
	FBridgeSession* Session = Sessions.Find(SessionId);
	if (!Session || !Client.IsValid()) return;
	const FGuid Lifetime = Session->PlanGoalLifetime;
	const FString Cwd = Session->WorkingDirectory;
	const TSharedPtr<FJsonObject> Params = MakeShared<FJsonObject>();
	Params->SetStringField(TEXT("sessionId"), SessionId);
	Params->SetStringField(TEXT("agentId"), ProviderIdForAgent(Session->AgentName));
	Params->SetStringField(TEXT("cwd"), FPaths::ConvertRelativePathToFull(
		Cwd.IsEmpty() ? FPaths::ProjectDir() : Cwd));
	Params->SetStringField(TEXT("resumeSessionId"), SessionId);
	if (const TSharedPtr<FJsonObject> Meta = SessionStartMeta(Session->AgentName))
	{
		Params->SetObjectField(TEXT("meta"), Meta);
	}
	if (const TSharedPtr<FJsonObject> McpEntry = BuildEditorMcpServerEntry())
	{
		TArray<TSharedPtr<FJsonValue>> Servers;
		Servers.Add(MakeShared<FJsonValueObject>(McpEntry));
		Params->SetArrayField(TEXT("mcpServers"), Servers);
	}
	else
	{
		// The MCP registration only happens at session.start, so this session
		// runs WITHOUT editor tools for its whole life — loud warning, not a
		// silent downgrade.
		UE_LOG(LogNeoStackAI, Warning,
			TEXT("RuntimeHostBridge: editor MCP server is not running; session %s starts without Unreal editor tools"),
			*SessionId);
	}
	Client->SendRequest(TEXT("session.start"), Params,
		[this, SessionId, Lifetime](bool bOk, TSharedPtr<FJsonObject> Payload)
		{
			if (bOk) return;
			FString Code, Message;
			if (Payload.IsValid())
			{
				Payload->TryGetStringField(TEXT("code"), Code);
				Payload->TryGetStringField(TEXT("message"), Message);
			}
			FBridgeSession* FailedSession = Sessions.Find(SessionId);
			if (!FailedSession || FailedSession->PlanGoalLifetime != Lifetime) return;
			if (Code == TEXT("SESSION_ALREADY_OPEN") && bDaemonMode && Client.IsValid() && Client->SupportsAttach())
			{
				// The daemon still runs this chat: subscribe instead.
				TOptional<uint64> AfterSeq;
				if (!FailedSession->LastLoadEndCursor.IsEmpty() && FailedSession->LastLoadEndCursor.IsNumeric())
				{
					AfterSeq = FCString::Strtoui64(*FailedSession->LastLoadEndCursor, nullptr, 10);
				}
				AttachSession(SessionId, AfterSeq);
				return;
			}
			UE_LOG(LogNeoStackAI, Error, TEXT("RuntimeHostBridge: session.start(resume) failed for %s: %s"),
				*SessionId, *Message);
			BroadcastState(SessionId, *FailedSession, EACPClientState::Error,
				Message.IsEmpty() ? TEXT("Failed to resume the session") : Message);
		},
		120.0f);
	BroadcastState(SessionId, *Session, EACPClientState::Initializing, FString());
}

void FRuntimeHostSessionBridge::RefreshChatList()
{
	check(IsInGameThread());
	FString ConnectError;
	if (!EnsureConnected(&ConnectError))
	{
		// Broadcast the failure too — a silent return here leaves the UI
		// showing an empty wall as if the user had no sessions.
		ChatListErrorCode = TEXT("NOT_CONNECTED");
		ChatListErrorMessage = ConnectError.IsEmpty()
			? TEXT("The shared agent runtime is not running")
			: ConnectError;
		OnChatListUpdated.Broadcast();
		return;
	}
	Client->SendRequest(TEXT("session.list"), MakeShared<FJsonObject>(),
		[this](bool bOk, TSharedPtr<FJsonObject> Payload)
		{
			// This bridge owns the client and outlives it; the singleton is
			// not necessarily the instance that asked (tests use their own).
			FRuntimeHostSessionBridge& Bridge = *this;
			if (!bOk)
			{
				// CATALOG_UNAVAILABLE here means another NeoStack app (the
				// desktop, or a second editor) owns the shared chat catalog.
				FString Code, Message;
				if (Payload.IsValid())
				{
					Payload->TryGetStringField(TEXT("code"), Code);
					Payload->TryGetStringField(TEXT("message"), Message);
				}
				UE_LOG(LogNeoStackAI, Warning,
					TEXT("RuntimeHostBridge: session.list failed (%s): %s"), *Code, *Message);
				Bridge.ChatListErrorCode = Code.IsEmpty() ? TEXT("LIST_FAILED") : Code;
				Bridge.ChatListErrorMessage = Message;
				Bridge.OnChatListUpdated.Broadcast();
				return;
			}
			if (!Payload.IsValid())
			{
				return;
			}
			TArray<FRuntimeChatSummary> Fresh;
			const TArray<TSharedPtr<FJsonValue>>* Rows = nullptr;
			if (Payload->TryGetArrayField(TEXT("sessions"), Rows))
			{
				for (const TSharedPtr<FJsonValue>& Value : *Rows)
				{
					const TSharedPtr<FJsonObject> Row = Value->AsObject();
					if (!Row.IsValid())
					{
						continue;
					}
					FRuntimeChatSummary Summary;
					Row->TryGetStringField(TEXT("sessionId"), Summary.SessionId);
					Row->TryGetStringField(TEXT("providerId"), Summary.ProviderId);
					Summary.AgentName = AgentNameForProvider(Summary.ProviderId);
					Row->TryGetStringField(TEXT("title"), Summary.Title);
					Row->TryGetStringField(TEXT("providerSessionId"), Summary.ProviderSessionId);
					// null cwd = unscoped (desktop-made, or predates the
					// runtime's cwd index) — kept as "" and never attributed
					// to a project.
					Row->TryGetStringField(TEXT("cwd"), Summary.Cwd);
					double UpdatedAt = 0;
					Row->TryGetNumberField(TEXT("updatedAtMs"), UpdatedAt);
					Summary.UpdatedAtMs = static_cast<uint64>(UpdatedAt);
					// `live` names chats the daemon has open right now.
					const TSharedPtr<FJsonObject>* Live = nullptr;
					if (Row->TryGetObjectField(TEXT("live"), Live) && Live && Live->IsValid())
					{
						Summary.bLive = true;
						(*Live)->TryGetStringField(TEXT("runtimeState"), Summary.LiveRuntimeState);
						(*Live)->TryGetStringField(TEXT("turnState"), Summary.LiveTurnState);
						double Attached = 0;
						(*Live)->TryGetNumberField(TEXT("attachedClients"), Attached);
						Summary.AttachedClients = static_cast<int32>(Attached);
					}
					if (!Summary.SessionId.IsEmpty())
					{
						Fresh.Add(MoveTemp(Summary));
					}
				}
			}
			Bridge.CachedChats = MoveTemp(Fresh);
			Bridge.ChatListErrorCode.Empty();
			Bridge.ChatListErrorMessage.Empty();
			Bridge.OnChatListUpdated.Broadcast();
		});
}

bool FRuntimeHostSessionBridge::DeleteSession(const FString& SessionId)
{
	return DeleteSessionAsync(SessionId, [SessionId](bool bOk, const FString& Error)
	{
		if (!bOk) { UE_LOG(LogNeoStackAI, Error, TEXT("RuntimeHostBridge: delete failed for %s: %s"), *SessionId, *Error); }
	});
}

bool FRuntimeHostSessionBridge::DeleteSessionAsync(const FString& SessionId, TFunction<void(bool, const FString&)> Completion)
{
	check(IsInGameThread());
	FString ConnectError;
	if (SessionId.IsEmpty() || !EnsureConnected(&ConnectError))
	{
		if (Completion) Completion(false, SessionId.IsEmpty() ? TEXT("No chat was selected.") : ConnectError);
		return false;
	}
	const TSharedPtr<FJsonObject> Params = MakeShared<FJsonObject>();
	Params->SetStringField(TEXT("sessionId"), SessionId);
	return Client->SendRequest(TEXT("session.delete"), Params,
		[this, SessionId, Completion = MoveTemp(Completion)](bool bOk, TSharedPtr<FJsonObject> Payload)
		{
			FString Error;
			bool bDeleted = false;
			if (bOk && (!Payload || !Payload->TryGetBoolField(TEXT("deleted"), bDeleted) || !bDeleted))
			{
				bOk = false; Error = TEXT("The runtime did not confirm the delete request.");
			}
			if (bOk)
			{
				InvalidateReplayProjection(SessionId);
				Sessions.Remove(SessionId);
				OnToolTerminalChanged.Broadcast(SessionId);
				PendingResumeCwd.Remove(SessionId);
				DropPendingRequestsForSession(SessionId);
				RefreshGoalControlTicker();
				OnPlanGoalChanged.Broadcast(SessionId);
				for (auto It = LatestSessionForAgent.CreateIterator(); It; ++It)
					if (It.Value() == SessionId) It.RemoveCurrent();
				CachedChats.RemoveAll([&SessionId](const FRuntimeChatSummary& Chat) { return Chat.SessionId == SessionId; });
				OnChatListUpdated.Broadcast();
			}
			else
			{
				if (Error.IsEmpty() && Payload) Payload->TryGetStringField(TEXT("message"), Error);
				if (Error.IsEmpty()) Error = TEXT("The runtime could not delete this chat.");
			}
			if (Completion) Completion(bOk, Error);
		}, 60.0f);
}

bool FRuntimeHostSessionBridge::LoadSessionPage(const FString& SessionId, const FString& Cursor, int32 MaxRecords,
	TFunction<void(TSharedPtr<FJsonObject>, const FString&)> Completion)
{
	check(IsInGameThread());
	FString ConnectError;
	if (SessionId.IsEmpty() || !EnsureConnected(&ConnectError))
	{
		if (Completion) Completion(nullptr, SessionId.IsEmpty() ? TEXT("No chat was selected.") : ConnectError);
		return false;
	}
	const TSharedPtr<FJsonObject> Params = MakeShared<FJsonObject>();
	Params->SetStringField(TEXT("sessionId"), SessionId);
	if (!Cursor.IsEmpty()) Params->SetStringField(TEXT("cursor"), Cursor);
	Params->SetNumberField(TEXT("maxRecords"), FMath::Clamp(MaxRecords, 1, 256));
	return Client->SendRequest(TEXT("session.load"), Params,
		[Cursor, Completion = MoveTemp(Completion)](bool bOk, TSharedPtr<FJsonObject> Payload)
		{
			FString Error;
			const TArray<TSharedPtr<FJsonValue>>* Records = nullptr;
			const TSharedPtr<FJsonValue> Next = Payload ? Payload->TryGetField(TEXT("nextCursor")) : nullptr;
			bool bValidCursor = Next && Next->Type == EJson::Null;
			if (Next && Next->Type == EJson::String)
			{
				const FString Token = Next->AsString();
				// hostd emits a decimal journal sequence or explicit null. Missing
				// cursors must never turn an incomplete export into apparent success.
				bValidCursor = !Token.IsEmpty() && Token != Cursor;
				for (TCHAR Character : Token) bValidCursor &= Character >= TEXT('0') && Character <= TEXT('9');
			}
			const bool bValidRecords = Payload && Payload->TryGetArrayField(TEXT("records"), Records)
				&& !Records->ContainsByPredicate([](const auto& Record) { return !Record || Record->Type != EJson::Object; });
			if (!bOk || !bValidRecords || !bValidCursor)
			{
				if (!bOk && Payload) Payload->TryGetStringField(TEXT("message"), Error);
				if (Error.IsEmpty()) Error = TEXT("The runtime returned an invalid history page.");
				Payload.Reset();
			}
			if (Completion) Completion(Payload, Error);
		}, 60.0f);
}

FString FRuntimeHostSessionBridge::FindSessionForPermission(const FString& PermissionId) const
{
	if (const FString* SessionId = PendingPermissionSessions.Find(PermissionId))
	{
		return *SessionId;
	}
	return FString();
}

FString FRuntimeHostSessionBridge::FindSessionForAgent(const FString& AgentName) const
{
	// Prefer the session with an open turn: with two chats on one agent, the
	// most recently created one is not necessarily the one being driven.
	for (const TPair<FString, FBridgeSession>& Pair : Sessions)
	{
		if (Pair.Value.AgentName == AgentName
			&& Pair.Value.LastState == EACPClientState::Prompting)
		{
			return Pair.Key;
		}
	}
	if (const FString* SessionId = LatestSessionForAgent.Find(AgentName))
	{
		if (Sessions.Contains(*SessionId))
		{
			return *SessionId;
		}
	}
	return FString();
}

FACPSessionModelState FRuntimeHostSessionBridge::GetModelState(const FString& SessionId) const
{
	const FBridgeSession* Session = Sessions.Find(SessionId);
	return Session ? Session->ModelState : FACPSessionModelState();
}

FACPSessionModeState FRuntimeHostSessionBridge::GetModeState(const FString& SessionId) const
{
	const FBridgeSession* Session = Sessions.Find(SessionId);
	return Session ? Session->ModeState : FACPSessionModeState();
}

TOptional<EACPClientState> FRuntimeHostSessionBridge::GetSessionState(const FString& SessionId) const
{
	const FBridgeSession* Session = Sessions.Find(SessionId);
	return Session ? TOptional<EACPClientState>(Session->LastState) : TOptional<EACPClientState>();
}

TArray<FACPSlashCommand> FRuntimeHostSessionBridge::GetCommands(const FString& SessionId) const
{
	check(IsInGameThread());
	const FBridgeSession* Session = Sessions.Find(SessionId);
	return Session ? Session->AvailableCommands : TArray<FACPSlashCommand>();
}

void FRuntimeHostSessionBridge::CachePermissionRequest(const FString& SessionId, const FString& AgentName, const FACPPermissionRequest& Request)
{
	if (SessionId.IsEmpty() || Request.RequestId.IsEmpty()) return;
	PendingPermissionSessions.Add(Request.RequestId, SessionId);
	PendingPermissionRequests.Add(Request.RequestId, {SessionId, AgentName, Request});
}

void FRuntimeHostSessionBridge::CacheElicitationRequest(const FString& SessionId, const FString& AgentName, const FString& RequestId, const TSharedPtr<FJsonObject>& Request)
{
	if (SessionId.IsEmpty() || RequestId.IsEmpty() || !Request) return;
	PendingElicitationSessions.Add(RequestId, SessionId);
	PendingElicitationRequests.Add(RequestId, {SessionId, AgentName, RequestId, Request});
}

void FRuntimeHostSessionBridge::ResolvePermissionRequest(const FString& RequestId)
{
	PendingPermissionSessions.Remove(RequestId);
	PendingPermissionRequests.Remove(RequestId);
}

void FRuntimeHostSessionBridge::ResolveElicitationRequest(const FString& RequestId)
{
	PendingElicitationSessions.Remove(RequestId);
	PendingElicitationRequests.Remove(RequestId);
}

TArray<FRuntimeHostSessionBridge::FPendingPermissionRequest> FRuntimeHostSessionBridge::GetPendingPermissionRequests(const FString& SessionId, int32 Limit) const
{
	check(IsInGameThread());
	TArray<FPendingPermissionRequest> Result;
	const int32 Bound = FMath::Clamp(Limit, 0, 256);
	if (SessionId.IsEmpty() || !Sessions.Contains(SessionId) || Bound == 0) return Result;
	for (const auto& Pair : PendingPermissionRequests)
		if (Pair.Value.SessionId == SessionId) { Result.Add(Pair.Value); if (Result.Num() >= Bound) break; }
	return Result;
}

TArray<FRuntimeHostSessionBridge::FPendingElicitationRequest> FRuntimeHostSessionBridge::GetPendingElicitationRequests(const FString& SessionId, int32 Limit) const
{
	check(IsInGameThread());
	TArray<FPendingElicitationRequest> Result;
	const int32 Bound = FMath::Clamp(Limit, 0, 256);
	if (SessionId.IsEmpty() || !Sessions.Contains(SessionId) || Bound == 0) return Result;
	for (const auto& Pair : PendingElicitationRequests)
		if (Pair.Value.SessionId == SessionId) { Result.Add(Pair.Value); if (Result.Num() >= Bound) break; }
	return Result;
}

TArray<TSharedPtr<FJsonValue>> FRuntimeHostSessionBridge::GetConfigOptions(const FString& SessionId) const
{
	const FBridgeSession* Session = Sessions.Find(SessionId);
	return Session ? Session->ConfigOptions : TArray<TSharedPtr<FJsonValue>>();
}

bool FRuntimeHostSessionBridge::SupportsReasoningControl(const FString& SessionId) const
{
	const FBridgeSession* Session = Sessions.Find(SessionId);
	return Session && !Session->ReasoningOptionId.IsEmpty() && Session->ReasoningEfforts.Num() > 0;
}

FString FRuntimeHostSessionBridge::GetReasoningEffort(const FString& SessionId) const
{
	const FBridgeSession* Session = Sessions.Find(SessionId);
	return Session ? Session->ReasoningEffort : FString();
}

TArray<FString> FRuntimeHostSessionBridge::GetReasoningEfforts(const FString& SessionId) const
{
	const FBridgeSession* Session = Sessions.Find(SessionId);
	return Session ? Session->ReasoningEfforts : TArray<FString>();
}

bool FRuntimeHostSessionBridge::SetReasoningEffort(const FString& SessionId, const FString& Value)
{
	const FBridgeSession* Session = Sessions.Find(SessionId);
	if (!Session || Session->ReasoningOptionId.IsEmpty())
	{
		return false;
	}
	return SetSessionConfigValue(SessionId, Session->ReasoningOptionId, Value);
}

void FRuntimeHostSessionBridge::Shutdown()
{
	bShutdownRequested = true;
	*PersistenceCallbackLifetime = false;
	FTSTicker::GetCoreTicker().RemoveTicker(AuthenticationRetryTicker); AuthenticationRetryTicker.Reset();
	check(IsInGameThread());
	bConfigurationApplyAllowed = false;
	AgentConfigurationApply->Invalidate(TEXT("Runtime stopped. Saved settings remain available for the next editor start."));
	ClearPlanGoals();
	if (ReplayProjectionTicker.IsValid()) FTSTicker::GetCoreTicker().RemoveTicker(ReplayProjectionTicker);
	ReplayProjectionTicker.Reset();
	for (const auto& Pair : Sessions)
		if (Pair.Value.ReplayWriteAllowed) Pair.Value.ReplayWriteAllowed->Store(false);
	// Join the lane even when the ticker already consumed every result: promise
	// readiness precedes destruction of a worker's plugin callable/snapshot.
	// No GT continuations; this barrier runs before ChatStore/SQLiteCore teardown.
	if (ReplayProjectionWorker) ReplayProjectionWorker->Shutdown();
	ReplayProjectionWorker.Reset();
	ReplayProjectionJobs.Empty();
	for (const FString& Id : PendingReplayBarrierReleases) FACPSessionManager::Get().ReleasePersistenceBarrier(Id, true);
	PendingReplayBarrierReleases.Reset();
	for (auto& Pair : Sessions) if (Pair.Value.bPersistenceBarrierHeld)
	{ Pair.Value.bPersistenceBarrierHeld = false; FACPSessionManager::Get().ReleasePersistenceBarrier(Pair.Key, true); }
	Sessions.Empty();
	OnToolTerminalChanged.Broadcast(FString());
	LatestSessionForAgent.Empty();
	PendingPermissionSessions.Empty();
	PendingElicitationSessions.Empty();
	PendingPermissionRequests.Empty();
	PendingElicitationRequests.Empty();
	PendingResumeCwd.Empty();
	if (Client.IsValid())
	{
		// Detach before disconnecting: Disconnect() broadcasts OnDisconnected
		// and the crash-failover handler must not treat an orderly shutdown
		// as a runtime loss.
		const TSharedPtr<FRuntimeHostClient, ESPMode::ThreadSafe> Closing = Client;
		Client.Reset();
		// A daemon keeps its sessions running for the next editor; only the
		// child runtime is asked to stop.
		Closing->Disconnect(bDaemonMode ? FRuntimeHostClient::EDisconnectMode::Detach
			: FRuntimeHostClient::EDisconnectMode::Shutdown);
	}
}

void FRuntimeHostSessionBridge::FailAllSessions(const FString& Reason)
{
	check(IsInGameThread());
	ClearPlanGoals();
	for (TPair<FString, FBridgeSession>& Pair : Sessions)
	{
		if (Pair.Value.ReplayWriteAllowed) Pair.Value.ReplayWriteAllowed->Store(false);
		Pair.Value.QueuedPrompts.Reset();
		BroadcastState(Pair.Key, Pair.Value, EACPClientState::Error, Reason);
	}
	Sessions.Empty();
	OnToolTerminalChanged.Broadcast(FString());
	LatestSessionForAgent.Empty();
	PendingPermissionSessions.Empty();
	PendingElicitationSessions.Empty();
	PendingPermissionRequests.Empty();
	PendingElicitationRequests.Empty();
	PendingResumeCwd.Empty();
}

void FRuntimeHostSessionBridge::HandleInstallProgress(const FString& AgentId, const FString& Phase,
	const FString& Label, uint64 Received, uint64 Total)
{
	check(IsInGameThread());
	const FString Message = FormatInstallProgress(Phase, Label, Received, Total);
	RememberProgress(ProgressCacheKey(Phase, AgentId), Message);
	const bool bRuntimeWide = Phase == TEXT("runtime") || AgentId.IsEmpty();
	TArray<FString> Ids;
	Sessions.GetKeys(Ids);
	for (const FString& Id : Ids)
	{
		FBridgeSession* Session = Sessions.Find(Id);
		if (!Session)
		{
			continue;
		}
		if (Session->LastState == EACPClientState::Ready
			|| Session->LastState == EACPClientState::InSession
			|| Session->LastState == EACPClientState::Prompting
			|| Session->LastState == EACPClientState::Error)
		{
			continue;
		}
		if (!bRuntimeWide && ProviderIdForAgent(Session->AgentName) != AgentId)
		{
			continue;
		}
		BroadcastState(Id, *Session, EACPClientState::Initializing, Message);
	}
}

void FRuntimeHostSessionBridge::HandleClientLost(const FString& Reason)
{
	bConfigurationApplyAllowed = false;
	AgentConfigurationApply->Invalidate(TEXT("Runtime disconnected. Saved configuration application is not confirmed."));
	bAgentUpdatesPending = false;
	CachedAgentUpdates.Empty();
	check(IsInGameThread());
	if (!Client.IsValid())
	{
		return; // orderly shutdown already detached the client
	}
	if (bDaemonMode && (Reason == TEXT("socket-closed") || Reason == TEXT("writer-failed")))
	{
		// The connection dropped but the same daemon still runs: its sessions
		// are alive, so subscribe to them again from where delivery stopped.
		NeoStackDaemon::FManifest Manifest;
		const bool bSameDaemon = NeoStackDaemon::ReadManifest(ResolvedStateRoot(), Manifest)
			&& Manifest.Pid == ConnectedDaemonPid && Manifest.StartedAtMs == ConnectedDaemonStartedAtMs
			&& NeoStackDaemon::IsManifestLive(Manifest);
		if (bSameDaemon)
		{
			UE_LOG(LogNeoStackAI, Warning, TEXT("RuntimeHostBridge: the runtime daemon connection dropped (%s); reattaching"), *Reason);
			for (TPair<FString, FBridgeSession>& Pair : Sessions)
			{
				Pair.Value.bAwaitingReattach = true;
				Pair.Value.bAttached = false;
				Pair.Value.bRuntimeReady = false;
				BroadcastState(Pair.Key, Pair.Value, EACPClientState::Connecting, TEXT("Reconnecting to the agent runtime"));
			}
			TSharedPtr<FRuntimeHostClient, ESPMode::ThreadSafe> Dropped = Client;
			Client.Reset();
			AsyncTask(ENamedThreads::GameThread, [this, Dropped]() mutable
			{
				if (Dropped.IsValid())
				{
					Dropped->Disconnect(FRuntimeHostClient::EDisconnectMode::Detach);
					Dropped.Reset();
				}
				FString Error;
				if (!EnsureConnected(&Error))
				{
					FailAllSessions(Error.IsEmpty() ? TEXT("The shared agent runtime is unreachable") : Error);
				}
			});
			return;
		}
	}
	UE_LOG(LogNeoStackAI, Error, TEXT("RuntimeHostBridge: runtime lost: %s"), *Reason);
	FailAllSessions(Reason);
	// This runs inside the dying client's own delegate broadcast; release the
	// reference on the next tick so the object outlives its broadcast.
	TSharedPtr<FRuntimeHostClient, ESPMode::ThreadSafe> Dying = Client;
	Client.Reset();
	const FRuntimeHostClient::EDisconnectMode Mode = bDaemonMode
		? FRuntimeHostClient::EDisconnectMode::Detach : FRuntimeHostClient::EDisconnectMode::Shutdown;
	// Only when the daemon itself is gone: a live daemon that refused this
	// client would be dialed again at once, forever.
	NeoStackDaemon::FManifest Remaining;
	const bool bDaemonStillLive = NeoStackDaemon::ReadManifest(ResolvedStateRoot(), Remaining)
		&& NeoStackDaemon::IsManifestLive(Remaining);
	const bool bRespawnDaemon = bDaemonMode && !bDaemonStillLive;
	AsyncTask(ENamedThreads::GameThread, [this, Dying, Mode, bRespawnDaemon]() mutable
	{
		if (Dying.IsValid())
		{
			Dying->Disconnect(Mode);
			Dying.Reset();
		}
		if (bRespawnDaemon && IsDetachedRuntimeEnabled() && !bShutdownRequested && !IsEngineExitRequested())
		{
			// The daemon itself is gone, and its chats with it. Bring a fresh
			// runtime up now so the chat list recovers without waiting for
			// the next user action.
			UE_LOG(LogNeoStackAI, Log, TEXT("RuntimeHostBridge: the runtime daemon is gone; starting a fresh one"));
			RefreshChatList();
		}
	});
}

void FRuntimeHostSessionBridge::BroadcastState(const FString& SessionId, FBridgeSession& Session,
	EACPClientState NewState, const FString& Message)
{
	if (Session.LastState == NewState && Session.LastStateMessage == Message)
	{
		return;
	}
	Session.LastState = NewState;
	Session.LastStateMessage = Message;
	if (NewState == EACPClientState::Ready || NewState == EACPClientState::InSession)
	{
		ForgetProgressForAgent(Session.AgentName);
	}
	const FString OwnedAgent = Session.AgentName;
	const bool RetiredTerminals = NewState != EACPClientState::Prompting;
	if (RetiredTerminals) Session.ToolTerminals.Reset();
	FACPAgentManager::Get().OnAgentStateChanged.Broadcast(SessionId, OwnedAgent, NewState, Message);
	if (RetiredTerminals) OnToolTerminalChanged.Broadcast(SessionId);
}

bool FRuntimeHostSessionBridge::GetLiveSessionIdentity(const FString& SessionId, FString& AgentName, FString& ProviderSessionId) const
{
	check(IsInGameThread());
	const FBridgeSession* Session = Sessions.Find(SessionId);
	if (!Session) return false;
	AgentName = Session->AgentName;
	ProviderSessionId = Session->ProviderSessionId;
	return true;
}

const FACPUsageData* FRuntimeHostSessionBridge::FindSessionUsage(const FString& SessionId) const
{
	check(IsInGameThread());
	const FBridgeSession* Session = Sessions.Find(SessionId);
	return Session ? &Session->Usage : nullptr;
}

void FRuntimeHostSessionBridge::HandleSessionState(const FString& SessionId, TSharedPtr<FJsonObject> Frame)
{
	check(IsInGameThread());
	FBridgeSession* Session = Sessions.Find(SessionId);
	if (!Session || Session->bReplayFailed || !Frame.IsValid())
	{
		return;
	}
	const FGuid Lifetime = Session->PlanGoalLifetime;
	const uint64 Generation = Session->ReplayGeneration;
	uint64 ExpectedDispatchSerial = Session->UpdateDispatchSerial;
	const auto FindCurrent = [&]() -> FBridgeSession*
	{
		FBridgeSession* Current = Sessions.Find(SessionId);
		return Current && Current->PlanGoalLifetime == Lifetime && Current->ReplayGeneration == Generation
			&& Current->UpdateDispatchSerial == ExpectedDispatchSerial
			&& !Current->bReplayFailed ? Current : nullptr;
	};
	FString RuntimeState, TurnState;
	Frame->TryGetStringField(TEXT("runtimeState"), RuntimeState);
	Frame->TryGetStringField(TEXT("turnState"), TurnState);
	Session->bRuntimeTerminalObserved = RuntimeState == TEXT("closed") || RuntimeState == TEXT("failed");
	if (const auto Retry = Session->AuthenticationRetryOwner; Retry && !Session->bAuthenticationRestartSent)
	{
		Retry->bTerminalObserved |= Session->bRuntimeTerminalObserved;
		// Consume the old lifecycle before issuing same-ID reopen; it must not
		// disconnect the retry or flush queued prompts while cancellation settles.
		return;
	}
	FString ProviderSessionId;
	if (Frame->TryGetStringField(TEXT("providerSessionId"), ProviderSessionId))
	{
		Session->ProviderSessionId = ProviderSessionId;
	}

	// Some adapters deliver config options only in the session/new response,
	// so this state frame is the only carrier; route it through the shared
	// parser as a synthetic update. Frames resend unchanged config on every
	// turn-state change, so dedupe on the serialized JSON.
	const TArray<TSharedPtr<FJsonValue>>* ConfigOptions = nullptr;
	if (Frame->TryGetArrayField(TEXT("configOptions"), ConfigOptions))
	{
		FString ConfigJson;
		const TSharedRef<TJsonWriter<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>> Writer =
			TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>::Create(&ConfigJson);
		FJsonSerializer::Serialize(*ConfigOptions, Writer);
		if (ConfigJson != Session->LastStateConfigJson)
		{
			Session->LastStateConfigJson = ConfigJson;
			const TSharedPtr<FJsonObject> Update = MakeShared<FJsonObject>();
			Update->SetStringField(TEXT("sessionUpdate"), TEXT("config_option_update"));
			Update->SetArrayField(TEXT("configOptions"), *ConfigOptions);
			const TSharedPtr<FJsonObject> Payload = MakeShared<FJsonObject>();
			Payload->SetObjectField(TEXT("update"), Update);
			++ExpectedDispatchSerial;
			HandleUpdateRecord(SessionId, *Session, Payload);
		}
	}

	Session = FindCurrent();
	if (!Session) return;
	EACPClientState Mapped = Session->LastState;
	FString Message;
	if (RuntimeState == TEXT("connecting"))
	{
		Mapped = EACPClientState::Connecting;
	}
	else if (RuntimeState == TEXT("reconnecting"))
	{
		Mapped = EACPClientState::Connecting;
		Message = TEXT("Reconnecting to the shared runtime");
	}
	else if (RuntimeState == TEXT("closed"))
	{
		Mapped = EACPClientState::Disconnected;
		Session->AuthProgress.Reset();
		Session->bAuthenticationInFlight = false;
	}
	else if (RuntimeState == TEXT("failed"))
	{
		Mapped = EACPClientState::Error;
		const TSharedPtr<FJsonObject>* ErrorObject = nullptr;
		if (Frame->TryGetObjectField(TEXT("error"), ErrorObject))
		{
			(*ErrorObject)->TryGetStringField(TEXT("message"), Message);
		}
		if (Session->bAuthenticationInFlight)
		{
			UE_LOG(LogNeoStackAI, Log, TEXT("RuntimeHostBridge: %s sign-in did not finish"), *SessionId);
			Session->bNeedsAuthentication = true;
			Session->AuthFailure = NeoStackBridgeAuth::FailureReason(Message);
		}
		Session->AuthProgress.Reset();
		Session->bAuthenticationInFlight = false;
	}
	else if (RuntimeState == TEXT("ready"))
	{
		if (Session->AuthenticationRetryOwner && !Session->bAuthenticationRestartSent) return;
		Session->bNeedsAuthentication = false;
		Session->AuthProgress.Reset();
		Session->bAuthenticationInFlight = false;
		Session->AuthFailure.Reset();
		if (!Session->bRuntimeReady && Session->AuthResendPrompt && Session->bSignedInSinceAuthFailure)
		{
			// The prompt that failed because the account was signed out goes out
			// once, first, now that the resumed session is signed in.
			Session->QueuedPrompts.Insert(Session->AuthResendPrompt, 0);
			Session->LastPromptParams = Session->AuthResendPrompt;
		}
		if (Session->bSignedInSinceAuthFailure) Session->AuthResendPrompt.Reset();
		// running / awaiting_permission / awaiting_elicitation are all "the
		// turn is still open" — only idle means the agent finished.
		Mapped = (TurnState == TEXT("idle")) ? EACPClientState::InSession : EACPClientState::Prompting;
		if (!Session->bRuntimeReady)
		{
			Session->bRuntimeReady = true;
			TArray<TSharedPtr<FJsonObject>> Queued = MoveTemp(Session->QueuedPrompts);
			Session->QueuedPrompts.Reset();
			for (const TSharedPtr<FJsonObject>& Pending : Queued)
			{
				if (!FindCurrent()) return;
				DispatchPrompt(SessionId, Pending);
			}
		}
	}
	Session = FindCurrent();
	if (!Session) return;
	BroadcastState(SessionId, *Session, Mapped, Message);
	Session = FindCurrent();
	if (Session && RuntimeState == TEXT("ready") && Session->bAttached && !Session->bReattachAnnounced)
	{
		// The first ready state after an attach: the agent kept working while
		// this editor was away, and the chat is live again.
		Session->bReattachAnnounced = true;
		OnSessionReattached.Broadcast(SessionId);
	}
}

void FRuntimeHostSessionBridge::HandleSessionEvent(const FString& SessionId, TSharedPtr<FJsonObject> Record)
{
	check(IsInGameThread());
	FBridgeSession* Session = Sessions.Find(SessionId);
	if (!Session || Session->bReplayFailed || !Record.IsValid())
	{
		return;
	}
	if (Client.IsValid())
	{
		if (const TOptional<uint64> LocalSeq = Client->GetCurrentEventLocalSeq(); LocalSeq.IsSet())
		{
			Session->LastLocalSeq = LocalSeq;
		}
	}
	FString Kind;
	if (!Record->TryGetStringField(TEXT("kind"), Kind))
	{
		return;
	}
	const TSharedPtr<FJsonObject>* PayloadPtr = nullptr;
	if (!Record->TryGetObjectField(TEXT("payload"), PayloadPtr))
	{
		return;
	}
	const TSharedPtr<FJsonObject>& Payload = *PayloadPtr;
	FACPAgentManager& Manager = FACPAgentManager::Get();

	if (Kind == TEXT("update"))
	{
		const FGuid Lifetime = Session->PlanGoalLifetime;
		const uint64 Generation = Session->ReplayGeneration;
		const uint64 DispatchSerial = Session->UpdateDispatchSerial;
		const FString AgentName = Session->AgentName;
		// Verbatim-update tap for the session mirror (journal + gateway
		// upload subscribe at manager level).
		const TSharedPtr<FJsonObject>* RawUpdate = nullptr;
		if (Payload->TryGetObjectField(TEXT("update"), RawUpdate))
		{
			Manager.OnAgentRawSessionUpdate.Broadcast(
				SessionId, AgentName, RawUpdate->ToSharedRef());
		}
		// A listener can close/reopen the same ID. The old frame belongs to
		// the original lifetime, not whichever session now occupies that key.
		FBridgeSession* Current = Sessions.Find(SessionId);
		if (Current && Current->PlanGoalLifetime == Lifetime && Current->ReplayGeneration == Generation
			&& Current->UpdateDispatchSerial == DispatchSerial) HandleUpdateRecord(SessionId, *Current, Payload);
		return;
	}
	if (Kind == TEXT("turnEnd"))
	{
		Session->bToolActive = false;
		const FString CompletedAgent = Session->AgentName;
		const bool RetiredTerminals = Session->ToolTerminals.Reset();
		FString StopReason;
		Payload->TryGetStringField(TEXT("stopReason"), StopReason);
		// Provider titles are usually minted at first turn end, but the wire
		// has no title push — refresh the catalog list so the sidebar picks
		// the new name up without waiting for the next manual poll.
		RefreshChatList();
		Manager.OnAgentPromptComplete.Broadcast(SessionId, CompletedAgent, StopReason);
		if (RetiredTerminals) OnToolTerminalChanged.Broadcast(SessionId);
		return;
	}
	if (Kind == TEXT("turnError"))
	{
		FString Message;
		int32 ErrorCode = -1;
		const TSharedPtr<FJsonObject>* ErrorObject = nullptr;
		if (Payload->TryGetObjectField(TEXT("error"), ErrorObject))
		{
			(*ErrorObject)->TryGetStringField(TEXT("message"), Message);
			// The wire code is either a JSON-RPC number (e.g. -32000
			// auth-required, which the UI branches on) or a runtime
			// string code — keep the string visible in the message.
			double NumericCode = 0.0;
			FString StringCode;
			if ((*ErrorObject)->TryGetNumberField(TEXT("code"), NumericCode))
			{
				ErrorCode = static_cast<int32>(NumericCode);
			}
			else if ((*ErrorObject)->TryGetStringField(TEXT("code"), StringCode)
				&& !StringCode.IsEmpty())
			{
				if (StringCode.IsNumeric() || StringCode.StartsWith(TEXT("-")))
				{
					ErrorCode = FCString::Atoi(*StringCode);
				}
				else if (!Message.Contains(StringCode))
				{
					Message = FString::Printf(TEXT("[%s] %s"), *StringCode, *Message);
				}
			}
		}
		if (Message.IsEmpty())
		{
			Payload->TryGetStringField(TEXT("message"), Message);
		}
		// The runtime marks a turn the agent refused because the account is
		// signed out (expired OAuth included). Sign-in, then resend it once.
		bool bAuthRequired = false;
		if (Payload->TryGetBoolField(TEXT("authRequired"), bAuthRequired) && bAuthRequired)
		{
			ErrorCode = -32000;
			if (!Session->bReplaying)
			{
				UE_LOG(LogNeoStackAI, Log, TEXT("RuntimeHostBridge: %s turn failed because the agent is signed out; sign-in needed"), *SessionId);
				Session->bNeedsAuthentication = true;
				Session->bSignedInSinceAuthFailure = false;
				Session->AuthResendPrompt = NeoStackBridgeAuth::CloneForResend(Session->LastPromptParams);
			}
		}
		// A failed turn can no longer answer its permission/forms. Remove them
		// before notifying surfaces, otherwise reopening a pane resurrects stale UI.
		const FString AgentName = Session->AgentName;
		TArray<FString> PermissionIds, ElicitationIds;
		for (const auto& Pair : PendingPermissionSessions) if (Pair.Value == SessionId) PermissionIds.Add(Pair.Key);
		for (const auto& Pair : PendingElicitationSessions) if (Pair.Value == SessionId) ElicitationIds.Add(Pair.Key);
		Session->bToolActive = false;
		const bool RetiredTerminals = Session->ToolTerminals.Reset();
		Session->LastState = Session->bRuntimeReady ? EACPClientState::InSession : EACPClientState::Error;
		DropPendingRequestsForSession(SessionId);
		for (const FString& Id : PermissionIds) Manager.OnAgentPermissionResolved.Broadcast(SessionId, AgentName, Id, FString());
		for (const FString& Id : ElicitationIds) Manager.OnAgentElicitationResolved.Broadcast(SessionId, AgentName, Id);
		Manager.OnAgentError.Broadcast(SessionId, AgentName, ErrorCode, Message);
		if (RetiredTerminals) OnToolTerminalChanged.Broadcast(SessionId);
		return;
	}
	if (Kind == TEXT("permissionRequest"))
	{
		FACPPermissionRequest Request;
		Request.SessionId = SessionId;
		if (!Payload->TryGetStringField(TEXT("permissionId"), Request.RequestId))
		{
			Payload->TryGetStringField(TEXT("requestId"), Request.RequestId);
		}
		const TSharedPtr<FJsonObject>* RequestObject = nullptr;
		if (Payload->TryGetObjectField(TEXT("request"), RequestObject))
		{
			const TSharedPtr<FJsonObject>* ToolCall = nullptr;
			if ((*RequestObject)->TryGetObjectField(TEXT("toolCall"), ToolCall))
			{
				(*ToolCall)->TryGetStringField(TEXT("toolCallId"), Request.ToolCall.ToolCallId);
				(*ToolCall)->TryGetStringField(TEXT("title"), Request.ToolCall.Title);
			}
			const TArray<TSharedPtr<FJsonValue>>* Options = nullptr;
			if ((*RequestObject)->TryGetArrayField(TEXT("options"), Options))
			{
				for (const TSharedPtr<FJsonValue>& OptionValue : *Options)
				{
					const TSharedPtr<FJsonObject> OptionObject = OptionValue->AsObject();
					if (!OptionObject.IsValid())
					{
						continue;
					}
					FACPPermissionOption Option;
					OptionObject->TryGetStringField(TEXT("optionId"), Option.OptionId);
					OptionObject->TryGetStringField(TEXT("name"), Option.Name);
					OptionObject->TryGetStringField(TEXT("kind"), Option.Kind);
					Request.Options.Add(MoveTemp(Option));
				}
			}
		}
		const TSharedPtr<FJsonObject>* RawRequest = nullptr;
		if (Payload->TryGetObjectField(TEXT("request"), RawRequest))
		{
			Manager.OnAgentRawPermissionRequest.Broadcast(
				SessionId, Session->AgentName, Request.RequestId, RawRequest->ToSharedRef());
		}
		if (!Request.RequestId.IsEmpty())
		{
			CachePermissionRequest(SessionId, Session->AgentName, Request);
		}
		Manager.OnAgentPermissionRequest.Broadcast(SessionId, Session->AgentName, Request);
		return;
	}
	if (Kind == TEXT("permissionResolved"))
	{
		FString RequestId;
		if (!Payload->TryGetStringField(TEXT("permissionId"), RequestId))
		{
			Payload->TryGetStringField(TEXT("requestId"), RequestId);
		}
		FString OptionId;
		const TSharedPtr<FJsonObject>* Outcome = nullptr;
		if (Payload->TryGetObjectField(TEXT("outcome"), Outcome))
		{
			(*Outcome)->TryGetStringField(TEXT("optionId"), OptionId);
		}
		ResolvePermissionRequest(RequestId);
		Manager.OnAgentPermissionResolved.Broadcast(SessionId, Session->AgentName, RequestId, OptionId);
		return;
	}
	if (Kind == TEXT("meta"))
	{
		FString MetaType;
		Payload->TryGetStringField(TEXT("type"), MetaType);
		if (MetaType == TEXT("acpAuthenticateProgress"))
		{
			if (Session->bReplaying) return;
			Session->AuthProgress = NeoStackBridgeAuth::ParseProgress(*Payload);
			Session->bAuthenticationInFlight = true;
			BroadcastState(SessionId, *Session, EACPClientState::Initializing, Session->AuthProgress->bAwaitingInput
				? TEXT("Waiting for your sign-in code") : TEXT("Waiting for sign-in in your browser"));
			return;
		}
		if (MetaType == TEXT("acpAuthenticationRequired") || MetaType == TEXT("acpAuthenticateStarted") || MetaType == TEXT("acpAuthenticateSucceeded"))
		{
			if (Session->bReplaying) return;
			UE_LOG(LogNeoStackAI, Log, TEXT("RuntimeHostBridge: %s %s"), *SessionId, *MetaType);
			Session->bNeedsAuthentication = MetaType == TEXT("acpAuthenticationRequired");
			Session->AuthProgress.Reset();
			Session->bAuthenticationInFlight = MetaType == TEXT("acpAuthenticateStarted");
			if (MetaType == TEXT("acpAuthenticateStarted")) Session->AuthFailure.Reset();
			if (MetaType == TEXT("acpAuthenticateSucceeded")) Session->bSignedInSinceAuthFailure = true;
			const FString Message = MetaType == TEXT("acpAuthenticationRequired") ? TEXT("Sign-in required")
				: MetaType == TEXT("acpAuthenticateStarted") ? TEXT("Waiting for sign-in")
				: TEXT("Signed in. Starting agent");
			BroadcastState(SessionId, *Session, EACPClientState::Initializing, Message);
			return;
		}
		if (MetaType == TEXT("neostackRecordOmitted"))
		{
			FACPSessionUpdate Update; Update.UpdateType = EACPUpdateType::AgentMessageChunk;
			Update.bIsSystemStatus = true; Update.SystemStatus = TEXT("record_omitted");
			Update.TextChunk = TEXT("[One recorded message is too large to display. Its omitted content is unavailable here.]");
			const FString OwnedId = SessionId, AgentName = Session->AgentName;
			Manager.OnAgentMessage.Broadcast(OwnedId, AgentName, Update); return;
		}
		if (MetaType == TEXT("claudeSubagentMessage"))
		{
			// Subagent narration: text a nested task's own turn streamed,
			// keyed to its parent tool call. Surface it as a message chunk
			// with ParentToolCallId so the UI nests it under the Task row
			// (desktop's Agents tab reads the same record).
			FACPSessionUpdate Update;
			Update.SessionId = SessionId;
			Update.UpdateType = EACPUpdateType::AgentMessageChunk;
			Payload->TryGetStringField(TEXT("text"), Update.TextChunk);
			Payload->TryGetStringField(TEXT("parentToolUseId"), Update.ParentToolCallId);
			if (!Update.TextChunk.IsEmpty() && !Update.ParentToolCallId.IsEmpty())
			{
				Manager.OnAgentMessage.Broadcast(SessionId, Session->AgentName, Update);
			}
			return;
		}
		if (MetaType == TEXT("claudeGoalRawUpdate"))
		{
			const auto Value = Payload->TryGetField(TEXT("goal"));
			const auto Goal = ParseClaudeGoalRecord(Payload.ToSharedRef());
			if (Value && (Value->Type == EJson::Null || Goal) && CacheGoal(SessionId, *Session, Goal))
			{
				const FString AgentName = Session->AgentName;
				const FGuid Lifetime = Session->PlanGoalLifetime;
				OnPlanGoalChanged.Broadcast(SessionId);
				const FBridgeSession* Current = Sessions.Find(SessionId);
				if (Current && Current->PlanGoalLifetime == Lifetime)
					Manager.OnAgentGoalChanged.Broadcast(SessionId, AgentName, Goal);
			}
			return;
		}
		if (MetaType == TEXT("goalControlRejected"))
		{
			HandleGoalControlRejected(SessionId, *Session, Payload);
			return;
		}
		if (MetaType == TEXT("elicitationRequest"))
		{
			// Structured form (AskUserQuestion / request_user_input / MCP form).
			// Pass the raw ACP request through for the UI to render, like
			// the raw-permission tap; without this the turn hangs with no UI.
			FString ElicitationId;
			TSharedPtr<FJsonObject> Request;
			if (ParseElicitationRequestRecord(Payload.ToSharedRef(), ElicitationId, Request))
			{
				CacheElicitationRequest(SessionId, Session->AgentName, ElicitationId, Request);
				Manager.OnAgentElicitationRequest.Broadcast(
					SessionId, Session->AgentName, ElicitationId, Request.ToSharedRef());
			}
			return;
		}
		if (MetaType == TEXT("elicitationResolved"))
		{
			FString ElicitationId;
			Payload->TryGetStringField(TEXT("elicitationId"), ElicitationId);
			ResolveElicitationRequest(ElicitationId);
			Manager.OnAgentElicitationResolved.Broadcast(SessionId, Session->AgentName, ElicitationId);
			return;
		}
		if (MetaType == TEXT("permissionStaleResponse") || MetaType == TEXT("elicitationStaleResponse"))
		{
			// The runtime no longer holds this request: it expired, its turn
			// ended, or another surface answered it. Nothing is waiting on the
			// prompt, so retire it instead of leaving a dead "Response sent."
			const bool bPermission = MetaType == TEXT("permissionStaleResponse");
			FString RequestId;
			Payload->TryGetStringField(bPermission ? TEXT("permissionId") : TEXT("elicitationId"), RequestId);
			if (Session->bReplaying || RequestId.IsEmpty()) return;
			const FString AgentName = Session->AgentName;
			if (bPermission)
			{
				ResolvePermissionRequest(RequestId);
				Manager.OnAgentPermissionResolved.Broadcast(SessionId, AgentName, RequestId, FString());
			}
			else
			{
				ResolveElicitationRequest(RequestId);
				Manager.OnAgentElicitationResolved.Broadcast(SessionId, AgentName, RequestId);
			}
			return;
		}
		if (MetaType == TEXT("permissionInvalidResponse") || MetaType == TEXT("elicitationInvalidResponse"))
		{
			// The request is still pending in the runtime; only this answer was refused.
			FString RequestId, Message;
			Payload->TryGetStringField(MetaType == TEXT("permissionInvalidResponse") ? TEXT("permissionId") : TEXT("elicitationId"), RequestId);
			Payload->TryGetStringField(TEXT("error"), Message);
			if (!Session->bReplaying && !RequestId.IsEmpty()) OnInteractionResponseRejected.Broadcast(SessionId, RequestId, Message);
			return;
		}
		if (MetaType == TEXT("acpInitialized"))
		{
			ApplyInitializeRecord(*Session, Payload);
			return;
		}
		if (MetaType == TEXT("acpSessionReady"))
		{
			Payload->TryGetStringField(TEXT("sessionId"), Session->ProviderSessionId);
			BroadcastState(SessionId, *Session, EACPClientState::InSession, FString());
		}
		return;
	}
	// prompt records echo what this host itself sent — the UI already
	// rendered it at dispatch time, so they only matter to journal replay.
}

void FRuntimeHostSessionBridge::HandleUpdateRecord(const FString& SessionId, FBridgeSession& Session,
	const TSharedPtr<FJsonObject>& Payload)
{
	const FString OwnedSessionId = SessionId;
	const FString AgentName = Session.AgentName;
	const FGuid Lifetime = Session.PlanGoalLifetime;
	const uint64 Generation = Session.ReplayGeneration;
	const uint64 DispatchSerial = ++Session.UpdateDispatchSerial;
	const auto FindCurrent = [this, OwnedSessionId, Lifetime, Generation, DispatchSerial]() -> FBridgeSession*
	{
		FBridgeSession* Current = Sessions.Find(OwnedSessionId);
		return Current && Current->PlanGoalLifetime == Lifetime && Current->ReplayGeneration == Generation
			&& Current->UpdateDispatchSerial == DispatchSerial
			&& !Current->bReplayFailed ? Current : nullptr;
	};
	// Explicit bridge admission bound, not an ACP schema limit. A config record
	// can emit one reasoning request per option plus models, modes and config.
	// Reject before mutating caches; never silently truncate provider options.
	constexpr int32 MaxConfigOptions = 128;
	const TSharedPtr<FJsonObject>* AdmissionUpdate = nullptr;
	const TArray<TSharedPtr<FJsonValue>>* AdmissionOptions = nullptr;
	FString AdmissionType;
	if (Payload && Payload->TryGetObjectField(TEXT("update"), AdmissionUpdate)
		&& (*AdmissionUpdate)->TryGetStringField(TEXT("sessionUpdate"), AdmissionType)
		&& AdmissionType == TEXT("config_option_update")
		&& (*AdmissionUpdate)->TryGetArrayField(TEXT("configOptions"), AdmissionOptions)
		&& AdmissionOptions->Num() > MaxConfigOptions)
	{
		FailReplay(OwnedSessionId, TEXT("The agent returned too many configuration options. Reconnect with a smaller configuration to continue."));
		return;
	}
	// The wire 'update' payload is the verbatim ACP session/update params —
	// exactly what the shared parser consumes.
	FACPSessionUpdateParseContext Context;
	Context.AgentName = Session.AgentName;
	Context.FallbackUnrealSessionId = SessionId;
	Context.ResolveUnrealSession = [&SessionId](const FString&) { return SessionId; };

	FACPSessionUpdateParseState State{
		Session.ModelState, Session.ModeState, Session.ConfigOptions, Session.AvailableCommands,
		Session.Usage, Session.BooleanOptions,
		Session.bUsesConfigOptions, Session.ReasoningOptionId,
		Session.ReasoningEfforts, Session.ReasoningEffort
	};

	FACPAgentManager& Manager = FACPAgentManager::Get();
	bool bPlanChanged = false;
	FACPSessionUpdateSink Sink;
	Sink.OnUpdate = [this, &Manager, &OwnedSessionId, &AgentName, &FindCurrent, &bPlanChanged](const FACPSessionUpdate& Update)
	{
		FBridgeSession* Current = FindCurrent();
		if (!Current) return;
		if (Update.UpdateType == EACPUpdateType::Plan)
		{
			CachePlan(OwnedSessionId, *Current, Update.Plan);
			bPlanChanged = true;
		}
		DispatchReplayUpdate(*Current, Update, [&](const FACPSessionUpdate& Forwarded)
		{
			Manager.OnAgentMessage.Broadcast(OwnedSessionId, AgentName, Forwarded);
		}, [&FindCurrent] { return FindCurrent() != nullptr; });
		if (!FindCurrent()) return;
		// The plan panel binds the dedicated delegate, not the message
		// stream, so plan/TODO updates must be broadcast explicitly.
		if (Update.UpdateType == EACPUpdateType::Plan)
		{
			Manager.OnAgentPlanUpdate.Broadcast(OwnedSessionId, AgentName, Update.Plan);
		}
		// Tool sub-state is derived from the journal stream; the protocol has
		// no field for it. The UI's Message heuristic renders
		// prompting_executing_tool / prompting_streaming from these.
		FBridgeSession* Live = FindCurrent();
		if (!Live || Live->bReplaying || Live->LastState != EACPClientState::Prompting)
		{
			return;
		}
		const bool bToolUpdate = Update.UpdateType == EACPUpdateType::ToolCall
			|| Update.UpdateType == EACPUpdateType::ToolCallUpdate;
		const bool bTextUpdate = Update.UpdateType == EACPUpdateType::AgentMessageChunk
			|| Update.UpdateType == EACPUpdateType::AgentThoughtChunk;
		if (bToolUpdate && !Live->bToolActive)
		{
			Live->bToolActive = true;
			Manager.OnAgentStateChanged.Broadcast(
				OwnedSessionId, AgentName, EACPClientState::Prompting, NeoStackAgentStateText::RunningTool);
		}
		else if (bTextUpdate && Live->bToolActive)
		{
			Live->bToolActive = false;
			Manager.OnAgentStateChanged.Broadcast(
				OwnedSessionId, AgentName, EACPClientState::Prompting, FString());
		}
	};
	// Replay gate: journal replay still mutates the session caches (State
	// binds them by reference above), but a replayed model/mode/config
	// snapshot is pre-crash state and must not be pushed at an open picker;
	// the live restart's emit_session_config supplies the current values.
	const bool bReplaying = Session.bReplaying;
	Sink.OnCommandsAvailable = [&Manager, &OwnedSessionId, &AgentName, bReplaying](const TArray<FACPSlashCommand>& Commands)
	{
		if (bReplaying) return;
		Manager.OnAgentCommandsAvailable.Broadcast(OwnedSessionId, AgentName, Commands);
	};
	Sink.OnModeChanged = [&Manager, &OwnedSessionId, &AgentName, bReplaying](const FString& ModeId)
	{
		if (bReplaying) return;
		Manager.OnAgentModeChanged.Broadcast(OwnedSessionId, AgentName, ModeId);
	};
	Sink.OnModelsAvailable = [&Manager, &OwnedSessionId, &AgentName, bReplaying](const FACPSessionModelState& Models)
	{
		if (bReplaying) return;
		// Record the live model on the chat itself so the history rail can
		// still name it once the runtime is gone.
		FACPSessionManager::Get().UpdateSessionModel(OwnedSessionId, Models.CurrentModelId);
		Manager.OnAgentModelsAvailable.Broadcast(OwnedSessionId, AgentName, Models);
	};
	Sink.OnModesAvailable = [&Manager, &OwnedSessionId, &AgentName, bReplaying](const FACPSessionModeState& Modes)
	{
		if (bReplaying) return;
		Manager.OnAgentModesAvailable.Broadcast(OwnedSessionId, AgentName, Modes);
	};
	Sink.OnConfigOptionsAvailable = [&Manager, &OwnedSessionId, &AgentName, bReplaying](const TArray<TSharedPtr<FJsonValue>>& Options)
	{
		if (bReplaying) return;
		Manager.OnAgentConfigOptionsAvailable.Broadcast(OwnedSessionId, AgentName, Options);
	};
	// OnSessionInfoUpdated: the parser already routes titles into
	// FACPSessionManager; the per-session broadcast is client-scoped and
	// unused by the bridge.
	Sink.RequestReasoningEffort = [this, OwnedSessionId, bReplaying](const FString& OptionId, const FString& Value)
	{
		// Never write config back while replaying history — the value came
		// from a pre-crash record, not the user.
		if (bReplaying) return;
#if WITH_DEV_AUTOMATION_TESTS
		if (ReasoningWritebackForTest)
		{
			ReasoningWritebackForTest(Value);
			return;
		}
#endif
		// Each adapter names its own reasoning option ("reasoning_effort" for
		// Codex, "effort" for Claude Code). A fixed id was silently refused by
		// every adapter, so the saved level never came back after a restart.
		// The id arrives with the request: this runs after the parse, when the
		// session cache only remembers the last descriptor of the record.
		SetSessionConfigValue(OwnedSessionId, OptionId, Value);
	};

	// No sink calls external listeners or transports while Process borrows map
	// cache fields. Only emitted values are retained; no transcript is copied.
	TArray<TFunction<void()>> Pending;
	const auto Defer = [&Pending](auto Callback)
	{
		return [&Pending, Callback](const auto& Value)
		{
			Pending.Add([Callback, Value] { Callback(Value); });
		};
	};
	FACPSessionUpdateSink Deferred;
	Deferred.OnUpdate = Defer(Sink.OnUpdate);
	Deferred.OnCommandsAvailable = Defer(Sink.OnCommandsAvailable);
	Deferred.OnModeChanged = Defer(Sink.OnModeChanged);
	Deferred.OnModelsAvailable = Defer(Sink.OnModelsAvailable);
	Deferred.OnModesAvailable = Defer(Sink.OnModesAvailable);
	Deferred.OnConfigOptionsAvailable = Defer(Sink.OnConfigOptionsAvailable);
	Deferred.RequestReasoningEffort = [&Pending, Callback = Sink.RequestReasoningEffort](const FString& OptionId, const FString& Value)
	{
		Pending.Add([Callback, OptionId, Value] { Callback(OptionId, Value); });
	};
	FACPSessionUpdateProcessor::Process(Payload, Context, State, Deferred);
	for (const TFunction<void()>& Emit : Pending)
	{
		if (!FindCurrent()) return;
		Emit();
		if (!FindCurrent()) return;
	}
	// The parser has released every map borrow and the canonical session manager
	// has accepted this record. Only live, current assistant messages can gain
	// terminal control; replayed IDs and display text are never ownership proof.
	if (FBridgeSession* Live = FindCurrent())
	{
		const TSharedPtr<FJsonObject>* TerminalUpdate = nullptr;
		const auto* Active = FACPSessionManager::Get().GetActiveSession(OwnedSessionId);
		bool Changed = false;
		if (!Live->bReplaying && Live->LastState == EACPClientState::Prompting && Active && !Active->bIsLoadingHistory
			&& Active->Messages.IsValidIndex(Active->CurrentStreamingMessageIndex)
			&& Payload->TryGetObjectField(TEXT("update"), TerminalUpdate))
		{
			const auto& Message = Active->Messages[Active->CurrentStreamingMessageIndex];
			if (Message.bIsStreaming && Message.Role == EACPMessageRole::Assistant)
				Changed = Live->ToolTerminals.Apply(OwnedSessionId, Lifetime, Message.MessageId, TerminalUpdate->ToSharedRef());
		}
		if (Changed) OnToolTerminalChanged.Broadcast(OwnedSessionId);
	}
	if (!FindCurrent()) return;
	// Cache goal metadata here so ordinary live updates and journal update
	// replay share the same selected-session snapshot. Native listeners run
	// after parsing, when the parser no longer holds references to its state.
	FBridgeSession* Current = FindCurrent();
	if (!Current) return;
	const TSharedPtr<FJsonObject>* RawUpdate = nullptr;
	TSharedPtr<FJsonObject> Goal;
	const bool bGoalChanged = Payload->TryGetObjectField(TEXT("update"), RawUpdate)
		&& ExtractCodexGoal(RawUpdate->ToSharedRef(), Goal) && CacheGoal(SessionId, *Current, Goal);
	if (bPlanChanged || bGoalChanged) OnPlanGoalChanged.Broadcast(SessionId);
	Current = FindCurrent();
	if (bGoalChanged && Current)
		Manager.OnAgentGoalChanged.Broadcast(SessionId, AgentName, Goal);
}
