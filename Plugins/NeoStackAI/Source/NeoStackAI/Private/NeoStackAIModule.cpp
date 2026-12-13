// Copyright 2026 Betide Studio. All Rights Reserved.

#include "NeoStackAIModule.h"
#include "NeoStackUrl.h"
#include "AgentRuntime/DetachedRuntimeReattach.h"
#include "AgentRuntime/RuntimeBundle.h"
#include "AgentRuntime/RuntimeCloseGuard.h"
#include "AgentRuntime/RuntimeHostSessionBridge.h"
#include "NativeChat/NativeChatPreview.h"
#include "MediaGenerationClient.h"
#include "Notifications/NeoStackNotificationService.h"

DEFINE_LOG_CATEGORY(LogNeoStackAI);
#include "AIDetailPanelExtension.h"
#include "MCPServer.h"
#include "TerminalManager.h"
#include "ACPAttachmentManager.h"
#include "ACPAgentManager.h"
#include "ACPSessionManager.h"
#include "AgentRuntime/PromptImagePersistence.h"
#include "AgentUsageMonitor.h"
#include "ACPRegistryClient.h"
#include "Chat/ChatProviderRegistrar.h"
#include "Chat/ChatModelRegistry.h"
#include "Chat/ChatStore.h"
#include "AgentService.h"
#include "LocalClient.h"
#include "NSAICrashReporter.h"
#include "EntitlementClient.h"
#include "NeoGatewayClient.h"
#include "NeoStackAuth.h"
#include "NeoStackDeviceLink.h"
#include "NeoStackSessionMirror.h"
#include "BuildVariant.h"
#include "MCPLaunchConfig.h"
#include "Extensions/NeoStackExtensionRegistry.h"
#include "Extensions/NeoStackIntegrationManager.h"
#include "Updates/NeoStackCoreUpdater.h"
#include "Skills/NeoStackSkillRegistry.h"
#include "Skills/NeoStackSkillInstaller.h"
#include "Skills/SkillInstallStore.h"
#include "NativeChat/NativeChatBackgroundJobs.h"

#include "LevelEditor.h"
#include "ToolMenus.h"
#if ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 7
PRAGMA_DISABLE_EXPERIMENTAL_WARNINGS
#include "StatusBarSubsystem.h"
PRAGMA_ENABLE_EXPERIMENTAL_WARNINGS
#endif
#include "WorkspaceMenuStructure.h"
#include "WorkspaceMenuStructureModule.h"
#include "Framework/Docking/TabManager.h"
#include "Framework/Application/SlateApplication.h"
#include "Input/Reply.h"
#include "Widgets/Docking/SDockTab.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

// Content Browser
#include "ContentBrowserModule.h"
#include "IContentBrowserSingleton.h"

// Version check & auto-update
#include "HttpModule.h"
#include "Interfaces/IHttpRequest.h"
#include "Interfaces/IHttpResponse.h"
#include "GenericPlatform/GenericPlatformHttp.h"
#include "Interfaces/IPluginManager.h"
#include "ACPSettings.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonWriter.h"
#include "Serialization/JsonSerializer.h"
#include "Misc/App.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Misc/CoreDelegates.h"
#include "Runtime/Launch/Resources/Version.h"
#include "Misc/EngineVersion.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/ConfigCacheIni.h"
#include "HAL/PlatformMisc.h"
#include "HAL/PlatformFileManager.h"
#include "Containers/Ticker.h"
#include "Misc/MessageDialog.h"
#include "Framework/Notifications/NotificationManager.h"
#include "Widgets/Notifications/SNotificationList.h"
#include "Async/Async.h"

// Blueprint/Graph context
#include "GraphEditorModule.h"
#include "EdGraph/EdGraphNode.h"
#include "Engine/Blueprint.h"
#include "AssetRegistry/AssetData.h"

// Update-zip sha256 verification. OpenSSL's ossl_typ.h has a `UI` typedef that
// collides with UE's UI macro (ObjectMacros.h) — same rename shim the engine's
// SSL module uses.
#define UI UI_ST
THIRD_PARTY_INCLUDES_START
#include <openssl/sha.h>
THIRD_PARTY_INCLUDES_END
#undef UI

// Lua test runner & serializer
#include "Lua/NeoLuaState.h"
#include "LevelSerializerUtils.h"

// Analytics
#include "NeoTelemetry.h"
#include "NeoTelemetryTraces.h"

#include "NativeChat/NativeChatLocalization.h"
#include "NativeChat/NativeChatPreferenceWrites.h"
#define LOCTEXT_NAMESPACE "FNeoStackAIModule"

// Console commands that run Lua directly bypass the tool registry, so they
// consult the same licence verdict here. Source builds are always entitled.
static bool NSAIConsoleGate(const TCHAR* Command)
{
	if (FEntitlementClient::Get().IsEntitled()) return true;
	UE_LOG(LogNeoStackAI, Error, TEXT("%s: %s"), Command, *FEntitlementClient::Get().CurrentRefusalMessage());
	return false;
}

// Console command: NSAI.SignIn — starts the browser sign-in flow without the
// panel. The Clerk PKCE flow runs entirely in the SYSTEM browser with a
// loopback callback; the agent panel's button is just another trigger.
static FAutoConsoleCommand GSignInCmd(
	TEXT("NSAI.SignIn"),
	TEXT("Start NeoStack sign-in in the system browser (works without the agent panel)."),
	FConsoleCommandDelegate::CreateLambda([]()
	{
		UE_LOG(LogNeoStackAI, Log, TEXT("NSAI.SignIn: starting sign-in in the system browser"));
		FNeoStackAIModule::GetAuthManager().SignIn();
	})
);

// Console command: NSAI.RuntimeStatus — prints how the editor is connected to
// the agent runtime (detached daemon or child process), the sessions it holds
// and the daemon's own counters. The first stop when "the agent kept running
// but the chat did not come back" needs a look.
static FAutoConsoleCommand GRuntimeStatusCmd(
	TEXT("NSAI.RuntimeStatus"),
	TEXT("Log the agent runtime connection: mode, daemon identity, sessions, and the daemon's runtime.status counters."),
	FConsoleCommandDelegate::CreateLambda([]()
	{
		FRuntimeHostSessionBridge::Get().LogRuntimeStatus();
	})
);

// Console command: NSAI.ExportLevel [OutputDir]
// Exports the current level as a Lua script plus JSON metadata
static FAutoConsoleCommand GExportLevelCmd(
	TEXT("NSAI.ExportLevel"),
	TEXT("Export the current level as a Lua script + JSON metadata. Usage: NSAI.ExportLevel [OutputDir]"),
	FConsoleCommandWithArgsDelegate::CreateLambda([](const TArray<FString>& Args)
	{
		if (!NSAIConsoleGate(TEXT("NSAI.ExportLevel"))) return;
		if (!GEditor)
		{
			UE_LOG(LogNeoStackAI, Error, TEXT("NSAI.ExportLevel: No editor"));
			return;
		}

		UWorld* World = GEditor->GetEditorWorldContext().World();
		if (!World)
		{
			UE_LOG(LogNeoStackAI, Error, TEXT("NSAI.ExportLevel: No editor world loaded"));
			return;
		}

		// Output directory: argument or default to Project/Saved/NSAI_LevelExport/
		FString OutputDir;
		if (Args.Num() > 0 && !Args[0].IsEmpty())
		{
			OutputDir = Args[0];
		}
		else
		{
			OutputDir = FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("NSAI_LevelExport"));
		}
		IPlatformFile& PlatformFile = FPlatformFileManager::Get().GetPlatformFile();
		PlatformFile.CreateDirectoryTree(*OutputDir);

		FString LevelName = World->GetName();
		// Sanitize level name for filename
		LevelName.ReplaceInline(TEXT("/"), TEXT("_"));
		LevelName.ReplaceInline(TEXT(" "), TEXT("_"));

		// Run the Lua serializer script
		FString SerializerPath = FPaths::Combine(
			FPaths::ProjectDir(),
			TEXT("Plugins/NeoStackAI/Scripts/serialize_level.lua"));

		FString SerializerScript;
		if (!FFileHelper::LoadFileToString(SerializerScript, *SerializerPath))
		{
			UE_LOG(LogNeoStackAI, Error,
				TEXT("NSAI.ExportLevel: Could not read serializer at: %s"), *SerializerPath);
			return;
		}

		UE_LOG(LogNeoStackAI, Display, TEXT("NSAI.ExportLevel: Running Lua serializer..."));

		// serialize_level.lua is an internal sync script (no async bindings).
		FScriptResult Result = FNeoLuaState::ExecuteSyncBlocking(SerializerScript);

		// Print trace to log
		for (const FString& Line : Result.Trace)
		{
			UE_LOG(LogNeoStackAI, Display, TEXT("  %s"), *Line);
		}

		if (!Result.bSuccess)
		{
			UE_LOG(LogNeoStackAI, Error, TEXT("NSAI.ExportLevel: Lua error: %s"), *Result.Error);
			return;
		}

		// The serializer returns the Lua script as a string
		FString Script = Result.ReturnValue;
		if (Script.IsEmpty())
		{
			UE_LOG(LogNeoStackAI, Error, TEXT("NSAI.ExportLevel: Serializer returned empty script"));
			return;
		}

		// Save Lua script
		FString ScriptPath = FPaths::Combine(OutputDir, LevelName + TEXT(".lua"));
		if (FFileHelper::SaveStringToFile(Script, *ScriptPath, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM))
		{
			UE_LOG(LogNeoStackAI, Display, TEXT("NSAI.ExportLevel: Lua script -> %s (%d chars)"),
				*ScriptPath, Script.Len());
		}
		else
		{
			UE_LOG(LogNeoStackAI, Error, TEXT("NSAI.ExportLevel: Failed to write %s"), *ScriptPath);
		}

		// Save JSON metadata (still use C++ for this — it's just counts)
		FString Meta = LevelSerializerUtils::GenerateMetadata(World);
		FString MetaPath = FPaths::Combine(OutputDir, LevelName + TEXT("_meta.json"));
		if (FFileHelper::SaveStringToFile(Meta, *MetaPath, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM))
		{
			UE_LOG(LogNeoStackAI, Display, TEXT("NSAI.ExportLevel: Metadata -> %s"), *MetaPath);
		}
		else
		{
			UE_LOG(LogNeoStackAI, Error, TEXT("NSAI.ExportLevel: Failed to write %s"), *MetaPath);
		}

		UE_LOG(LogNeoStackAI, Display, TEXT("NSAI.ExportLevel: Done! Files saved to %s"), *OutputDir);
	})
);

// Console command: NSAI.RunLua <file_or_inline>
// Runs a Lua script from a file path or inline string
static FAutoConsoleCommand GRunLuaCmd(
	TEXT("NSAI.RunLua"),
	TEXT("Run a Lua script. Usage: NSAI.RunLua <path_to_file.lua> OR NSAI.RunLua <inline lua code>"),
	FConsoleCommandWithArgsDelegate::CreateLambda([](const TArray<FString>& Args)
	{
		if (!NSAIConsoleGate(TEXT("NSAI.RunLua"))) return;
		if (Args.Num() == 0)
		{
			UE_LOG(LogNeoStackAI, Error, TEXT("NSAI.RunLua: No script provided. Usage: NSAI.RunLua <file.lua> or NSAI.RunLua <inline code>"));
			return;
		}

		FString Script;
		FString Input = FString::Join(Args, TEXT(" "));

		// Check if it's a file path (ends with .lua or contains path separators)
		if (Input.EndsWith(TEXT(".lua")))
		{
			// Try as-is first, then relative to Plugins/NeoStackAI/
			FString FilePath = Input;
			if (!FPaths::FileExists(FilePath))
			{
				FilePath = FPaths::Combine(FPaths::ProjectDir(), TEXT("Plugins/NeoStackAI"), Input);
			}
			if (!FPaths::FileExists(FilePath))
			{
				FilePath = FPaths::Combine(FPaths::ProjectDir(), Input);
			}
			if (!FFileHelper::LoadFileToString(Script, *FilePath))
			{
				UE_LOG(LogNeoStackAI, Error, TEXT("NSAI.RunLua: Could not read file: %s"), *Input);
				return;
			}
			UE_LOG(LogNeoStackAI, Display, TEXT("NSAI.RunLua: Running %s"), *FilePath);
		}
		else
		{
			// Inline Lua code
			Script = Input;
			UE_LOG(LogNeoStackAI, Display, TEXT("NSAI.RunLua: Running inline script (%d chars)"), Script.Len());
		}

		// NSAI.RunLua console command — author runs trusted scripts; if they call
		// async bindings the helper cancels and returns an error.
		FScriptResult Result = FNeoLuaState::ExecuteSyncBlocking(Script);

		for (const FString& Line : Result.Trace)
		{
			UE_LOG(LogNeoStackAI, Display, TEXT("%s"), *Line);
		}

		if (!Result.bSuccess)
		{
			UE_LOG(LogNeoStackAI, Error, TEXT("NSAI.RunLua: Error: %s"), *Result.Error);
		}
		else
		{
			UE_LOG(LogNeoStackAI, Display, TEXT("NSAI.RunLua: Done."));
		}
	})
);

static FString LuaSingleQuotedString(const FString& Value)
{
	FString Escaped = Value;
	Escaped.ReplaceInline(TEXT("\\"), TEXT("\\\\"));
	Escaped.ReplaceInline(TEXT("'"), TEXT("\\'"));
	Escaped.ReplaceInline(TEXT("\r"), TEXT("\\r"));
	Escaped.ReplaceInline(TEXT("\n"), TEXT("\\n"));
	return FString::Printf(TEXT("'%s'"), *Escaped);
}

// Console command: NSAI.EndStuckTransaction
// Scripts are refused while any editor transaction is active. When a tool or
// plugin leaks one, this finalizes it (commit, not cancel) so work can continue
// without restarting the editor. Deliberately not entitlement-gated: it repairs
// editor state and runs no NeoStack feature.
static FAutoConsoleCommand GEndStuckTransactionCmd(
	TEXT("NSAI.EndStuckTransaction"),
	TEXT("Finalize an editor transaction that was left open, keeping its edits in the undo history."),
	FConsoleCommandDelegate::CreateLambda([]()
	{
		FString Description;
		const int32 Closed = FNeoLuaState::FinalizeStrandedEditorTransaction(Description);
		if (Closed > 0)
		{
			UE_LOG(LogNeoStackAI, Display,
				TEXT("NSAI.EndStuckTransaction: finalized %d level(s). Edits are kept and remain undoable. [%s]"),
				Closed, *Description);
		}
		else
		{
			UE_LOG(LogNeoStackAI, Display,
				TEXT("NSAI.EndStuckTransaction: nothing finalized. [%s]"), *Description);
		}
	})
);

// Console command: NSAI.RunBindingTests [filter ...]
static FAutoConsoleCommand GRunBindingTestsCmd(
	TEXT("NSAI.RunBindingTests"),
	TEXT("Run the NeoStackAI Lua binding test suite. Usage: NSAI.RunBindingTests [file/name filter ...]"),
	FConsoleCommandWithArgsDelegate::CreateLambda([](const TArray<FString>& Args)
	{
		if (!NSAIConsoleGate(TEXT("NSAI.RunBindingTests"))) return;
		// Resolve via IPluginManager so the plugin folder can be named anything
		// (the plugin folder may be named differently from the module).
		TSharedPtr<IPlugin> Plugin = IPluginManager::Get().FindPlugin(TEXT("NeoStackAI"));
		if (!Plugin.IsValid())
		{
			UE_LOG(LogNeoStackAI, Error,
				TEXT("NSAI.RunBindingTests: NeoStackAI plugin not found via IPluginManager"));
			return;
		}
		const FString RunnerPath = FPaths::Combine(
			Plugin->GetBaseDir(), TEXT("Tests"), TEXT("test_runner.lua"));
		FString PluginBaseDir = FPaths::ConvertRelativePathToFull(Plugin->GetBaseDir());
		FPaths::NormalizeFilename(PluginBaseDir);

		FString Script;
		if (!FFileHelper::LoadFileToString(Script, *RunnerPath))
		{
			UE_LOG(LogNeoStackAI, Error,
				TEXT("NSAI.RunBindingTests: Could not read test runner at: %s"), *RunnerPath);
			return;
		}

		TArray<FString> FileFilters;
		TArray<FString> CaseFilters;
		bool bParsingCaseFilters = false;
		for (const FString& Arg : Args)
		{
			const FString TrimmedArg = Arg.TrimStartAndEnd();
			if (TrimmedArg.Equals(TEXT("--case"), ESearchCase::IgnoreCase) ||
				TrimmedArg.Equals(TEXT("--test"), ESearchCase::IgnoreCase))
			{
				bParsingCaseFilters = true;
				continue;
			}

			if (!TrimmedArg.IsEmpty())
			{
				(bParsingCaseFilters ? CaseFilters : FileFilters).Add(TrimmedArg);
			}
		}

		auto JoinLuaStringArray = [](const TArray<FString>& Values) -> FString
		{
			FString Result;
			for (const FString& Value : Values)
			{
				if (!Result.IsEmpty())
				{
					Result += TEXT(", ");
				}
				Result += LuaSingleQuotedString(Value);
			}
			return Result;
		};

		const FString Bootstrap = FString::Printf(
			TEXT("_NSAI_BINDING_TEST_PLUGIN_DIR = %s\n_NSAI_BINDING_TEST_FILTERS = { %s }\n_NSAI_BINDING_TEST_CASE_FILTERS = { %s }\n"),
			*LuaSingleQuotedString(PluginBaseDir),
			*JoinLuaStringArray(FileFilters),
			*JoinLuaStringArray(CaseFilters));
		Script = Bootstrap + Script;

		if (FileFilters.Num() > 0 || CaseFilters.Num() > 0)
		{
			if (FileFilters.Num() > 0)
			{
				UE_LOG(LogNeoStackAI, Display,
					TEXT("NSAI.RunBindingTests: File filter(s): %s"),
					*FString::Join(FileFilters, TEXT(", ")));
			}
			if (CaseFilters.Num() > 0)
			{
				UE_LOG(LogNeoStackAI, Display,
					TEXT("NSAI.RunBindingTests: Test case filter(s): %s"),
					*FString::Join(CaseFilters, TEXT(", ")));
			}
		}
		else
		{
			UE_LOG(LogNeoStackAI, Display, TEXT("NSAI.RunBindingTests: Running binding tests..."));
		}

		// Some binding tests intentionally touch coroutine-based APIs such as
		// generate(). Keep the runner alive until async resumes complete.
		TSharedRef<FNeoLuaState> Runner = MakeShared<FNeoLuaState>();
		Runner->Execute(Script,
			[Runner](FScriptResult Result)
			{
				for (const FString& Line : Result.Trace)
				{
					UE_LOG(LogNeoStackAI, Display, TEXT("%s"), *Line);
				}

				if (!Result.bSuccess)
				{
					UE_LOG(LogNeoStackAI, Error,
						TEXT("NSAI.RunBindingTests: Script error: %s"), *Result.Error);
				}
				else
				{
					UE_LOG(LogNeoStackAI, Display, TEXT("NSAI.RunBindingTests: Done."));
				}
			});
	})
);

const FName FNeoStackAIModule::EpicAIAssistantTabName(TEXT("AIAssistant"));
FPluginUpdateInfo FNeoStackAIModule::CachedUpdateInfo;

// Update notification state (file-static, not class members — keeps header clean)
static TSharedPtr<SNotificationItem> GUpdateNotification;
static FTSTicker::FDelegateHandle GProgressTickerHandle;
static FDelegateHandle GUpdateEntitlementResolvedHandle;
static FTSTicker::FDelegateHandle GStartupUpdateTickerHandle;
static FTSTicker::FDelegateHandle GEntitlementRefreshTickerHandle;

// Forward declarations for static helpers (defined after ShutdownModule)
static void StopProgressTicker();
static bool TickUpdateProgress(float);
static void ShowUpdateNotification();
static void ShowLastInstallResult();

#if PLATFORM_MAC || PLATFORM_LINUX
#include <sys/stat.h>
#endif

/** The discovery files carry the MCP bearer token, so they must not be readable
 *  by other local accounts. A default 022 umask would leave 644 files / 755
 *  dirs; clamp both to owner-only. Windows user dirs are already per-user ACLs. */
static void RestrictPathToOwner(const FString& FilePath)
{
#if PLATFORM_MAC || PLATFORM_LINUX
	::chmod(TCHAR_TO_UTF8(*FPaths::GetPath(FilePath)), 0700);
	::chmod(TCHAR_TO_UTF8(*FilePath), 0600);
#endif
}

static bool WriteJsonAtomically(const FString& FinalPath, const FString& Contents)
{
	const FString TempPath = FinalPath + TEXT(".tmp");
	IFileManager::Get().MakeDirectory(*FPaths::GetPath(FinalPath), true);

	if (!FFileHelper::SaveStringToFile(Contents, *TempPath, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM))
	{
		return false;
	}

	// Clamp permissions on the temp file BEFORE the move so the token-bearing
	// content is never on disk with group/other read access.
	RestrictPathToOwner(TempPath);

	if (!IFileManager::Get().Move(*FinalPath, *TempPath, true, true, false, true))
	{
		IFileManager::Get().Delete(*TempPath, false, true);
		return false;
	}

	RestrictPathToOwner(FinalPath);
	return true;
}

static bool SerializeCondensedJsonObject(const TSharedRef<FJsonObject>& Object, FString& OutSerialized)
{
	OutSerialized.Reset();
	TSharedRef<TJsonWriter<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>> Writer =
		TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>::Create(&OutSerialized);
	return FJsonSerializer::Serialize(Object, Writer);
}

static FString GetGlobalDiscoveryFilePath()
{
#if PLATFORM_WINDOWS
	const FString LocalAppData = FPlatformMisc::GetEnvironmentVariable(TEXT("LOCALAPPDATA"));
	if (!LocalAppData.IsEmpty())
	{
		return FPaths::Combine(LocalAppData, TEXT("NeoStackAI"), TEXT("runtimes.json"));
	}
#endif

#if PLATFORM_MAC || PLATFORM_LINUX
	// $HOME, not FPlatformProcess::UserDir() — UserDir() is ~/Documents on both
	// platforms, which would put the registry at ~/Documents/.neostack.
	const FString HomeDir = FPlatformMisc::GetEnvironmentVariable(TEXT("HOME"));
	if (!HomeDir.IsEmpty())
	{
		return FPaths::Combine(HomeDir, TEXT(".neostack"), TEXT("runtimes.json"));
	}
#endif

	return FPaths::Combine(FPlatformProcess::UserSettingsDir(), TEXT("NeoStackAI"), TEXT("runtimes.json"));
}

static bool RuntimeEntryMatchesCurrent(
	const TSharedPtr<FJsonObject>& Entry,
	const FString& CurrentInstanceId,
	const FString& CurrentProjectPath)
{
	if (!Entry.IsValid())
	{
		return false;
	}

	FString EntryInstanceId;
	if (Entry->TryGetStringField(TEXT("instanceId"), EntryInstanceId) && EntryInstanceId == CurrentInstanceId)
	{
		return true;
	}

	FString EntryProjectPath;
	if (Entry->TryGetStringField(TEXT("projectPath"), EntryProjectPath))
	{
		FString NormalizedEntryProjectPath = EntryProjectPath;
		FString NormalizedCurrentProjectPath = CurrentProjectPath;
		FPaths::NormalizeDirectoryName(NormalizedEntryProjectPath);
		FPaths::NormalizeDirectoryName(NormalizedCurrentProjectPath);
		return NormalizedEntryProjectPath == NormalizedCurrentProjectPath;
	}

	return false;
}

static void WriteGlobalDiscoveryFile(const TSharedRef<FJsonObject>& CurrentRuntime)
{
	FString CurrentInstanceId;
	CurrentRuntime->TryGetStringField(TEXT("instanceId"), CurrentInstanceId);

	FString CurrentProjectPath;
	CurrentRuntime->TryGetStringField(TEXT("projectPath"), CurrentProjectPath);

	TArray<TSharedPtr<FJsonValue>> Runtimes;
	const FString RegistryPath = GetGlobalDiscoveryFilePath();

	FString ExistingContents;
	if (FFileHelper::LoadFileToString(ExistingContents, *RegistryPath))
	{
		TSharedPtr<FJsonObject> ExistingRoot;
		TSharedRef<TJsonReader<TCHAR>> Reader = TJsonReaderFactory<TCHAR>::Create(ExistingContents);
		if (FJsonSerializer::Deserialize(Reader, ExistingRoot) && ExistingRoot.IsValid())
		{
			const TArray<TSharedPtr<FJsonValue>>* ExistingRuntimes = nullptr;
			if (ExistingRoot->TryGetArrayField(TEXT("runtimes"), ExistingRuntimes))
			{
				for (const TSharedPtr<FJsonValue>& RuntimeValue : *ExistingRuntimes)
				{
					TSharedPtr<FJsonObject> RuntimeObject = RuntimeValue.IsValid()
						? RuntimeValue->AsObject()
						: nullptr;
					if (RuntimeObject.IsValid() && !RuntimeEntryMatchesCurrent(RuntimeObject, CurrentInstanceId, CurrentProjectPath))
					{
						Runtimes.Add(RuntimeValue);
					}
				}
			}
		}
	}

	Runtimes.Add(MakeShared<FJsonValueObject>(CurrentRuntime));

	TSharedRef<FJsonObject> RegistryRoot = MakeShared<FJsonObject>();
	RegistryRoot->SetNumberField(TEXT("schemaVersion"), 1);
	RegistryRoot->SetStringField(TEXT("updatedAt"), FDateTime::UtcNow().ToIso8601());
	RegistryRoot->SetArrayField(TEXT("runtimes"), Runtimes);

	FString Serialized;
	if (!SerializeCondensedJsonObject(RegistryRoot, Serialized))
	{
		UE_LOG(LogNeoStackAI, Warning, TEXT("NSAI Discovery: Failed to serialize global runtime registry"));
		return;
	}

	if (!WriteJsonAtomically(RegistryPath, Serialized))
	{
		UE_LOG(LogNeoStackAI, Warning, TEXT("NSAI Discovery: Failed to write %s"), *RegistryPath);
	}
}

static void RemoveGlobalDiscoveryEntry(const FString& CurrentInstanceId, const FString& CurrentProjectPath)
{
	const FString RegistryPath = GetGlobalDiscoveryFilePath();

	FString ExistingContents;
	if (!FFileHelper::LoadFileToString(ExistingContents, *RegistryPath))
	{
		return;
	}

	TSharedPtr<FJsonObject> ExistingRoot;
	TSharedRef<TJsonReader<TCHAR>> Reader = TJsonReaderFactory<TCHAR>::Create(ExistingContents);
	if (!FJsonSerializer::Deserialize(Reader, ExistingRoot) || !ExistingRoot.IsValid())
	{
		return;
	}

	const TArray<TSharedPtr<FJsonValue>>* ExistingRuntimes = nullptr;
	if (!ExistingRoot->TryGetArrayField(TEXT("runtimes"), ExistingRuntimes))
	{
		return;
	}

	TArray<TSharedPtr<FJsonValue>> Runtimes;
	for (const TSharedPtr<FJsonValue>& RuntimeValue : *ExistingRuntimes)
	{
		TSharedPtr<FJsonObject> RuntimeObject = RuntimeValue.IsValid()
			? RuntimeValue->AsObject()
			: nullptr;
		if (RuntimeObject.IsValid() && !RuntimeEntryMatchesCurrent(RuntimeObject, CurrentInstanceId, CurrentProjectPath))
		{
			Runtimes.Add(RuntimeValue);
		}
	}

	TSharedRef<FJsonObject> RegistryRoot = MakeShared<FJsonObject>();
	RegistryRoot->SetNumberField(TEXT("schemaVersion"), 1);
	RegistryRoot->SetStringField(TEXT("updatedAt"), FDateTime::UtcNow().ToIso8601());
	RegistryRoot->SetArrayField(TEXT("runtimes"), Runtimes);

	FString Serialized;
	if (SerializeCondensedJsonObject(RegistryRoot, Serialized))
	{
		WriteJsonAtomically(RegistryPath, Serialized);
	}
}

FNeoStackAuthManager& FNeoStackAIModule::GetAuthManager()
{
	// Function-local static (same lifetime pattern as FEntitlementClient):
	// constructed on first use, torn down at process exit; ShutdownModule
	// calls Shutdown() explicitly to cancel tickers/sockets first.
	static FNeoStackAuthManager Instance;
	return Instance;
}

namespace
{
 FDelegateHandle MeshWorkerEngineInitHandle;
 FTSTicker::FDelegateHandle MeshWorkerLateInitHandle;
 bool MeshWorkerLaunchAttempted=false;

 bool IsMeshWorkerProcess()
 {
  return FParse::Param(FCommandLine::Get(),TEXT("NeoStackMeshWorker"));
 }

 void LaunchMeshWorkerModule()
 {
  if(MeshWorkerLaunchAttempted)return;
  MeshWorkerLaunchAttempted=true;
#if PLATFORM_WINDOWS && ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 8
  if(!FModuleManager::Get().LoadModule(TEXT("NSAI_MeshTerrain_Integration")))
  {
   UE_LOG(LogNeoStackAI,Error,TEXT("Mesh worker could not load the Mesh Terrain integration"));
   FPlatformMisc::RequestExitWithStatus(false,78,TEXT("Mesh worker module unavailable"));
  }
#else
  UE_LOG(LogNeoStackAI,Error,TEXT("Mesh worker requires supported Windows UE 5.8 integration"));
  FPlatformMisc::RequestExitWithStatus(false,78,TEXT("Unsupported Mesh worker engine/platform"));
#endif
 }
}

void FNeoStackAIModule::StartupModule()
{
	// Must precede every ordinary service and singleton initialization: this
	// child must never publish MCP/runtime.json or initialize auth/UI clients.
	if(IsMeshWorkerProcess())
	{
		// The worker is pure geometry code: it needs no engine objects, world or
		// UI. Run it synchronously here and never reach EditorInit, which cannot
		// initialize headless under NullRHI. The child terminates itself after
		// flushing its response file.
		LaunchMeshWorkerModule();
		return;
	}
	// Guard against running during cook/commandlet (module type is EditorNoCommandlet,
	// but this is defense-in-depth in case the module is loaded unexpectedly)
	if (IsRunningCommandlet())
	{
		return;
	}

	// ModuleManager assigns our load order after StartupModule returns, so this
	// dependency shuts down after us. Image-preview workers borrow its decoder;
	// NativeChat::Unregister drains those jobs before our module shuts down.
	// A UI-only lazy load could instead unload ImageWrapper before that drain.
	FModuleManager::Get().LoadModule(TEXT("ImageWrapper"));
	NeoStackNativeChat::InitializeNativeUserPreferences();
	NeoStackNativeChat::InitializeNativeLocalization();

	// Start MCP server to expose Unreal tools to AI agents
	{
		const UACPSettings* Settings = UACPSettings::Get();
		const int32 ConfiguredPort = Settings ? Settings->MCPServerPort : 9315;
		const UE::NeoStack::MCP::FLaunchPortResolution Port =
			UE::NeoStack::MCP::ResolveLaunchPort(
				FCommandLine::Get(),
				ConfiguredPort);
		if (!Port.Diagnostic.IsEmpty())
		{
			if (Port.bOverrideValid)
			{
				UE_LOG(LogNeoStackAI, Display, TEXT("%s"), *Port.Diagnostic);
			}
			else
			{
				UE_LOG(LogNeoStackAI, Warning, TEXT("%s"), *Port.Diagnostic);
			}
		}
		FMCPServer::Get().Start(Port.Port);
	}

	ProjectDiscoveryInstanceId = FGuid::NewGuid().ToString(EGuidFormats::DigitsWithHyphens);
	ProjectDiscoveryStartedAt = FDateTime::UtcNow();
	WriteProjectDiscoveryFile();
	ProjectDiscoveryTickerHandle = FTSTicker::GetCoreTicker().AddTicker(
		FTickerDelegate::CreateLambda([this](float) -> bool
		{
			WriteProjectDiscoveryFile();
			return true;
		}),
		5.0f);

	// Register settings detail customization (adds description text to categories)
	// Native settings own configuration; UACPSettings retains INI compatibility.

	// Register AI Assistant section in the Actor Details panel
	FAIDetailPanelExtension::Register();

	NeoStackNativeChat::Register();
	NeoStackNotifications::Startup();
	// Detached runtime: reattach chats the daemon kept running, and ask
	// before a close would leave an agent mid-turn.
	NeoStackDetachedRuntime::RegisterReattach();
	NeoStackRuntimeCloseGuard::Register();

	RegisterStatusBarIntegration();

	// Register menus
	UToolMenus::RegisterStartupCallback(FSimpleMulticastDelegate::FDelegate::CreateRaw(this, &FNeoStackAIModule::RegisterMenus));

	// Register Content Browser context menu extension for Blueprints
	RegisterContentBrowserExtension();

	// Initialize usage monitor (polls Claude Code / Codex rate limit APIs)
	FAgentUsageMonitor::Get().Initialize();

	// Initialize ACP registry client (fetches agent catalog from CDN)
	FACPRegistryClient::Get().Initialize();

	// Reset extension inventory before any capabilities register against it.
	FNeoStackExtensionRegistry::Get().Reset();
	{
		FNeoStackExtensionDescriptor CoreDescriptor;
		CoreDescriptor.ExtensionId = TEXT("neostack.core");
		CoreDescriptor.DisplayName = TEXT("NeoStack AI Core");
		CoreDescriptor.ModuleName = TEXT("NeoStackAI");
		CoreDescriptor.Vendor = TEXT("Betide Studio");
		CoreDescriptor.Category = TEXT("core");
		CoreDescriptor.State = ENeoStackExtensionState::Active;
		CoreDescriptor.Tags = { TEXT("lua"), TEXT("tool"), TEXT("chat"), TEXT("provider") };
		FNeoStackExtensionRegistry::Get().RegisterOrUpdateExtension(CoreDescriptor);
	}
	FNeoStackIntegrationManager::Get().Initialize();

	// Refresh the source snapshot, then reconcile only explicitly enrolled targets
	// on the bounded setup workers. Fresh projects wait for the user's app choice.
	FNeoStackSkillRegistry::Get().Refresh();
	{
		static NeoStackNativeChat::FBackgroundJobScope StartupSkills;
		StartupSkills.Reset();
		const FString Project = FPaths::ConvertRelativePathToFull(FPaths::ProjectDir());
		const auto Sources = FNeoStackSkillRegistry::Get().GetAll();
		NeoStackNativeChat::GetClientSetupJobs().Submit<FNeoStackSkillSyncReport>(StartupSkills,
			[Project, Sources](const NeoStackNativeChat::FBackgroundJobCancellation& Cancel)
			{ return NeoStackSkillStore::SyncEnrolled(Project, Sources, [&] { return Cancel.IsCancelled(); }); });
	}

	// Register built-in chat providers and kick off initial model discovery.
	// Must run after settings are available (they load with the module) and
	// before native views read from the registry.
	FChatProviderRegistrar::RegisterBuiltIns();
	FChatModelRegistry::Get().Initialize();

	// Must happen after module init so all static auto-regs have run.

	// Initialize telemetry (PostHog via the cloud relay; opt-out via plugin
	// settings). Binds the auth manager's OnStateChanged before its
	// Initialize() below so the sign-in/resume transition is never missed.
	FNeoTelemetry::Get().Initialize();

	// One snapshot per session of which folded integrations actually run —
	// answers "how many users have X active / disabled / missing its backing
	// plugin" directly in PostHog.
	{
		const TArray<FNeoStackIntegrationRuntimeStatus>& IntegrationStatuses = FNeoStackIntegrationManager::Get().GetStatuses();
		int32 NumActive = 0, NumDisabledByUser = 0, NumBackingUnavailable = 0, NumRestartRequired = 0, NumFailed = 0;
		TArray<TSharedPtr<FJsonValue>> ActiveIds;
		for (const FNeoStackIntegrationRuntimeStatus& Status : IntegrationStatuses)
		{
			switch (Status.State)
			{
			case ENeoStackIntegrationState::Active:
				NumActive++;
				ActiveIds.Add(MakeShared<FJsonValueString>(Status.Descriptor.ExtensionId));
				break;
			case ENeoStackIntegrationState::DisabledByOverride:
				NumDisabledByUser++;
				break;
			case ENeoStackIntegrationState::BackingPluginMissing:
			case ENeoStackIntegrationState::BackingPluginDisabled:
				NumBackingUnavailable++;
				break;
			case ENeoStackIntegrationState::RestartRequired:
				NumRestartRequired++;
				break;
			case ENeoStackIntegrationState::LoadFailed:
			case ENeoStackIntegrationState::ModuleUnavailable:
			case ENeoStackIntegrationState::DependencyUnavailable:
				NumFailed++;
				break;
			default:
				break;
			}
		}
		TSharedPtr<FJsonObject> SnapshotProps = MakeShared<FJsonObject>();
		SnapshotProps->SetNumberField(TEXT("total"), IntegrationStatuses.Num());
		SnapshotProps->SetNumberField(TEXT("active"), NumActive);
		SnapshotProps->SetNumberField(TEXT("disabled_by_user"), NumDisabledByUser);
		SnapshotProps->SetNumberField(TEXT("backing_plugin_unavailable"), NumBackingUnavailable);
		SnapshotProps->SetNumberField(TEXT("restart_required"), NumRestartRequired);
		SnapshotProps->SetNumberField(TEXT("failed"), NumFailed);
		SnapshotProps->SetBoolField(TEXT("migration_pending"), FNeoStackIntegrationManager::Get().IsMigrationPending());
		SnapshotProps->SetArrayField(TEXT("active_ids"), ActiveIds);
		FNeoTelemetry::Get().Capture(TEXT("integrations_snapshot"), SnapshotProps);
	}

	// Foreground-time probe: telemetry samples this on its ticker to
	// accumulate "chat panel actually visible" seconds per session.
	FNeoTelemetry::Get().SetChatPanelForegroundProbe([] { return NeoStackNativeChat::IsForeground(); });

	// Initialize crash reporter (hooks crash delegates, detects previous crashes)
	FNSAICrashReporter::Get().Initialize();

	// Resume the persisted sign-in session (silent PKCE-refresh) before the
	// entitlement check fires — entitlement now rides on the signed-in
	// session's bearer, not a pasted API key.
	GetAuthManager().Initialize();

	// Track sign-in transitions: the agent manager and model registry both
	// cache state computed at startup, BEFORE the silent auth resume lands —
	// so the NeoStack Cloud agent must be recomputed and its models
	// re-discovered when the auth state actually changes. Transition-guarded
	// so periodic entitlement rebroadcasts don't churn.
	ModelRegistryAuthRefreshHandle = GetAuthManager().OnStateChanged.AddLambda([this]()
	{
		const bool bSignedIn = GetAuthManager().GetState().Status == ENeoStackAuthStatus::SignedIn;
		if (bSignedIn == bModelRegistryWasSignedIn)
		{
			return;
		}
		bModelRegistryWasSignedIn = bSignedIn;

		// Recompute the cached NeoStack Cloud agent entry (Ready vs sign-in
		// prompt) — AddAgentConfig overwrites by name; native views refresh
		// agents on the same auth transition and now sees fresh status.
		if (UACPSettings* Settings = UACPSettings::Get())
		{
			for (const FACPAgentConfig& Config : Settings->GetAgentConfigs())
			{
				if (Config.GatewayProviderId == TEXT("neostack"))
				{
					FACPAgentManager::Get().AddAgentConfig(Config);
					break;
				}
			}
		}
		if (bSignedIn)
		{
			FChatModelRegistry::Get().RefreshProvider(TEXT("neostack"));
		}
	});

	// A source install has no sidecars of its own: look, off the game thread,
	// for a downloaded runtime that still verifies. A plugin that bundles its
	// sidecars resolves to "not needed" here and never scans anything.
	NeoStackRuntimeBundle::RefreshAsync();

	// The gateway transport: device socket (presence + assignment inbox) and
	// per-session executor sockets. Connects on SignedIn.
	FNeoGatewayClient::Get().Initialize();

	// Device presence: this editor appears in the web "Run on" picker while
	// signed in; assigned web-initiated sessions surface via live subscription.
	FNeoStackDeviceLink::Get().Initialize();

	// Fire the per-launch entitlement check immediately. The result drives
	// whether tool dispatch, the relay client, and the update check actually
	// run. One-shot — result is cached for the editor session.
	FTSTicker::GetCoreTicker().AddTicker(
		FTickerDelegate::CreateLambda([](float) -> bool
		{
			FEntitlementClient::Get().Check();
			return false;
		}),
		0.0f);

#if NEOSTACK_BUILD_VARIANT_BINARY
	// Binary subscriptions are revocable while the editor is open. Re-check
	// periodically so a canceled or unpaid subscription doesn't keep running
	// until the next editor restart.
	GEntitlementRefreshTickerHandle = FTSTicker::GetCoreTicker().AddTicker(
		FTickerDelegate::CreateLambda([](float) -> bool
		{
			FEntitlementClient::Get().Refresh();
			return true;
		}),
		300.0f);
#endif

	// Check for plugin updates 5 seconds after startup (non-blocking, one-shot).
	// Defer through WhenResolved so a slow entitlement HTTP doesn't cause
	// the update check to be silently skipped for the whole session — a
	// one-shot IsEntitled() read at 5s would race with strict-mode binary
	// builds that haven't finished verifying yet.
	GStartupUpdateTickerHandle = FTSTicker::GetCoreTicker().AddTicker(
		FTickerDelegate::CreateLambda([](float) -> bool
		{
			GStartupUpdateTickerHandle.Reset();
			if (IsEngineExitRequested()) return false;
			ShowLastInstallResult();
			if (GUpdateEntitlementResolvedHandle.IsValid())
			{
				FEntitlementClient::Get().RemoveWhenResolved(GUpdateEntitlementResolvedHandle);
				GUpdateEntitlementResolvedHandle.Reset();
			}
			GUpdateEntitlementResolvedHandle = FEntitlementClient::Get().WhenResolved([]()
			{
				GUpdateEntitlementResolvedHandle.Reset();
				if (!FEntitlementClient::Get().IsEntitled()) return;

				CheckForPluginUpdate();
			});
			return false; // One-shot, don't repeat
		}),
		5.0f);

	// Initialize headless agent service (message persistence, agent lifecycle, session discovery)
	FAgentService::Get().Initialize();

	// Session mirror: journals ACP sessions and mirrors them to the gateway's
	// agents/local surface (web/mobile render + steer plugin sessions).
	// After FAgentService so the agent manager singletons it taps exist.
	FNeoStackSessionMirror::Get().Initialize();

	// AI traces: same taps as the mirror, mapped onto PostHog's
	// $ai_trace/$ai_generation/$ai_span schema through FNeoTelemetry.
	FNeoTelemetryTraces::Get().Initialize();

	// Initialize local client for IDE connection (discovers IDE via ~/.neostack/server.json)
	FLocalClient::Get().Initialize();

}

void FNeoStackAIModule::ShutdownModule()
{
	FNeoStackCoreUpdater::Shutdown();
	if(IsMeshWorkerProcess())
	{
#if PLATFORM_WINDOWS && ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 8
		if(MeshWorkerEngineInitHandle.IsValid())FCoreDelegates::GetOnPostEngineInit().Remove(MeshWorkerEngineInitHandle);
		if(MeshWorkerLateInitHandle.IsValid())FTSTicker::GetCoreTicker().RemoveTicker(MeshWorkerLateInitHandle);
		MeshWorkerEngineInitHandle.Reset();
		MeshWorkerLateInitHandle.Reset();
#endif
		return;
	}
	// If startup was skipped (commandlet mode), nothing to tear down
	if (IsRunningCommandlet())
	{
		return;
	}
	NeoStackNotifications::Shutdown();
	NeoStackRuntimeCloseGuard::Unregister();
	NeoStackDetachedRuntime::UnregisterReattach();
	// Join preparation and destroy accepted attachment work while this module
	// and the startup-loaded ImageWrapper dependency are still alive. This also
	// stops attachment notifications before UI/agent teardown can reenter them.
	FACPAttachmentManager::Get().Shutdown();
	FNeoStackIntegrationManager::Get().Shutdown();
	// Native view owners must release callbacks and join their bounded workers
	// while auth, provider registries, the chat store and PTYs are still alive.
	NeoStackNativeChat::Unregister();
	NeoStackNativeChat::ShutdownNativeLocalization();
	FMediaGenerationClient::Get().Shutdown();

	// Clean up update notification
	if (GStartupUpdateTickerHandle.IsValid())
	{
		FTSTicker::GetCoreTicker().RemoveTicker(GStartupUpdateTickerHandle);
		GStartupUpdateTickerHandle.Reset();
	}
	if (GUpdateEntitlementResolvedHandle.IsValid())
	{
		FEntitlementClient::Get().RemoveWhenResolved(GUpdateEntitlementResolvedHandle);
		GUpdateEntitlementResolvedHandle.Reset();
	}
	if (GEntitlementRefreshTickerHandle.IsValid())
	{
		FTSTicker::GetCoreTicker().RemoveTicker(GEntitlementRefreshTickerHandle);
		GEntitlementRefreshTickerHandle.Reset();
	}
	if (ModelRegistryAuthRefreshHandle.IsValid())
	{
		GetAuthManager().OnStateChanged.Remove(ModelRegistryAuthRefreshHandle);
		ModelRegistryAuthRefreshHandle.Reset();
	}

	// Traces first: flushing an active turn enqueues into FNeoTelemetry,
	// which must still be alive to persist it.
	FNeoTelemetryTraces::Get().Shutdown();
	FNeoStackSessionMirror::Get().Shutdown();
	FNeoStackDeviceLink::Get().Shutdown();
	FNeoGatewayClient::Get().Shutdown();
	NeoStackRuntimeBundle::Shutdown();
	// Telemetry before the auth manager: it unbinds OnStateChanged and stamps
	// the session-end event (persisted to disk, delivered next launch).
	FNeoTelemetry::Get().Shutdown();
	GetAuthManager().Shutdown();
	StopProgressTicker();
	if (GUpdateNotification.IsValid())
	{
		GUpdateNotification->ExpireAndFadeout();
		GUpdateNotification.Reset();
	}

	// Unregister AI Detail panel extension
	FAIDetailPanelExtension::Unregister();

	// Unregister settings detail customization



	if (ProjectDiscoveryTickerHandle.IsValid())
	{
		FTSTicker::GetCoreTicker().RemoveTicker(ProjectDiscoveryTickerHandle);
		ProjectDiscoveryTickerHandle.Reset();
	}
	RemoveProjectDiscoveryFile();

	// Shutdown crash reporter (unregisters delegates)
	FNSAICrashReporter::Get().Shutdown();

	// Shutdown usage monitor and registry client
	FAgentUsageMonitor::Get().Shutdown();
	FACPRegistryClient::Get().Shutdown();

	// Shutdown chat provider registry (clears provider instances and cancels discovery)
	FChatModelRegistry::Get().Shutdown();

	// Close all terminal sessions
	FTerminalManager::Get().CloseAll();

	// Shutdown local client (IDE connection)
	FLocalClient::Get().Shutdown();

	// Shutdown agent service
	FAgentService::Get().Shutdown();

	// Stop the shared runtime sidecar during module shutdown while the module
	// and logging are still alive — a static-destructor teardown can run after
	// LogExit and hang editor teardown on a blocked reader thread.
	FACPAgentManager::Get().DisconnectAll();

	// Stop MCP server
	FMCPServer::Get().Stop();

	// Unregister Content Browser extender
	if (ContentBrowserExtenderHandle.IsValid())
	{
		FContentBrowserModule& ContentBrowserModule = FModuleManager::LoadModuleChecked<FContentBrowserModule>("ContentBrowser");
		TArray<FContentBrowserMenuExtender_SelectedAssets>& CBMenuExtenders = ContentBrowserModule.GetAllAssetViewContextMenuExtenders();
		CBMenuExtenders.RemoveAll([this](const FContentBrowserMenuExtender_SelectedAssets& Delegate)
		{
			return Delegate.GetHandle() == ContentBrowserExtenderHandle;
		});
		ContentBrowserExtenderHandle.Reset();
	}

	UToolMenus::UnRegisterStartupCallback(this);
	UToolMenus::UnregisterOwner(this);

	UnregisterStatusBarIntegration();

	// Native view owners were drained before shared history storage closes.
	FACPSessionManager::Get().ShutdownPersistence();
	NeoStackPromptImages::ShutdownPersistence();
	FNeoStackChatStore::Get().Shutdown();
}

FString FNeoStackAIModule::GetProjectDiscoveryFilePath()
{
	return FPaths::Combine(
		FPaths::ProjectSavedDir(),
		TEXT("NeoStackAI"),
		TEXT("runtime.json"));
}

void FNeoStackAIModule::WriteProjectDiscoveryFile()
{
	const FString DiscoveryPath = GetProjectDiscoveryFilePath();
	const FString ProjectDir = FPaths::ConvertRelativePathToFull(FPaths::ProjectDir());
	const FString ProjectFilePath = FPaths::ConvertRelativePathToFull(FPaths::GetProjectFilePath());
	const FString ProjectName = FApp::GetProjectName();
	const int32 EditorPid = FPlatformProcess::GetCurrentProcessId();
	const FDateTime HeartbeatAt = FDateTime::UtcNow();

	TSharedPtr<FJsonObject> Root = MakeShared<FJsonObject>();
	Root->SetNumberField(TEXT("schemaVersion"), 2);
	Root->SetStringField(TEXT("instanceId"), ProjectDiscoveryInstanceId);
	Root->SetNumberField(TEXT("editorPid"), EditorPid);
	Root->SetStringField(TEXT("projectName"), ProjectName);
	Root->SetStringField(TEXT("projectPath"), ProjectDir);
	Root->SetStringField(TEXT("uprojectPath"), ProjectFilePath);
	Root->SetStringField(TEXT("pluginVersion"), GetCurrentPluginVersion());
	Root->SetStringField(TEXT("engineVersion"), FEngineVersion::Current().ToString());
	Root->SetStringField(TEXT("startedAt"), ProjectDiscoveryStartedAt.ToIso8601());
	Root->SetStringField(TEXT("lastHeartbeatAt"), HeartbeatAt.ToIso8601());
	Root->SetBoolField(TEXT("mcpRunning"), FMCPServer::Get().IsRunning());
	// This editor runs its agents through the detached daemon (the bridge and
	// support tooling tell the two topologies apart by this).
	Root->SetBoolField(TEXT("daemonAttached"), FRuntimeHostSessionBridge::Get().IsDaemonAttached());

	TArray<TSharedPtr<FJsonValue>> McpServers;
	if (FMCPServer::Get().IsRunning())
	{
		TSharedPtr<FJsonObject> UnrealMcp = MakeShared<FJsonObject>();
		UnrealMcp->SetStringField(TEXT("name"), TEXT("unreal-editor"));
		UnrealMcp->SetStringField(TEXT("type"), TEXT("http"));
		UnrealMcp->SetStringField(
			TEXT("url"),
			FString::Printf(TEXT("http://127.0.0.1:%d/mcp"), FMCPServer::Get().GetPort()));

		// The discovery files are user-private (project Saved dir / per-user app-data),
		// same trust boundary as the desktop bridge's ide-bridge.json token file. Local
		// connectors (Claude Desktop / Codex / Claude Code bridge) read the token from
		// here. Loopback clients without an Origin header are trusted by
		// FMCPServer::RejectIfUnauthorized; the token is still published for
		// non-loopback binds and for connectors that always send it.
		TArray<TSharedPtr<FJsonValue>> Headers;
		const FString& AuthToken = FMCPServer::Get().GetAuthToken();
		if (!AuthToken.IsEmpty())
		{
			TSharedPtr<FJsonObject> AuthHeader = MakeShared<FJsonObject>();
			AuthHeader->SetStringField(TEXT("name"), TEXT("Authorization"));
			AuthHeader->SetStringField(TEXT("value"), FString::Printf(TEXT("Bearer %s"), *AuthToken));
			Headers.Add(MakeShared<FJsonValueObject>(AuthHeader));
		}
		UnrealMcp->SetArrayField(TEXT("headers"), Headers);
		McpServers.Add(MakeShared<FJsonValueObject>(UnrealMcp));
	}
	Root->SetArrayField(TEXT("mcpServers"), McpServers);

	// IDE connection state
	Root->SetBoolField(TEXT("ideConnected"), FLocalClient::Get().IsConnected());

	FString Serialized;
	if (!SerializeCondensedJsonObject(Root.ToSharedRef(), Serialized))
	{
		UE_LOG(LogNeoStackAI, Warning, TEXT("NSAI Discovery: Failed to serialize runtime file"));
		return;
	}

	if (!WriteJsonAtomically(DiscoveryPath, Serialized))
	{
		UE_LOG(LogNeoStackAI, Warning, TEXT("NSAI Discovery: Failed to write %s"), *DiscoveryPath);
		return;
	}

	WriteGlobalDiscoveryFile(Root.ToSharedRef());

	UE_LOG(LogNeoStackAI, Verbose, TEXT("NSAI Discovery: Updated %s"), *DiscoveryPath);
}

void FNeoStackAIModule::RemoveProjectDiscoveryFile()
{
	const FString DiscoveryPath = GetProjectDiscoveryFilePath();
	const FString ProjectDir = FPaths::ConvertRelativePathToFull(FPaths::ProjectDir());
	RemoveGlobalDiscoveryEntry(ProjectDiscoveryInstanceId, ProjectDir);
	IFileManager::Get().Delete(*DiscoveryPath, false, true);
}

void FNeoStackAIModule::RegisterStatusBarIntegration()
{
	FModuleManager::Get().LoadModuleChecked(TEXT("StatusBar"));

	const TSharedPtr<IPlugin> AIAssistantPlugin = IPluginManager::Get().FindPlugin(TEXT("AIAssistant"));
	const bool bAIAssistantEnabled = AIAssistantPlugin.IsValid() && AIAssistantPlugin->IsEnabled();

	if (bAIAssistantEnabled)
	{
		// Epic's status bar contributes the "Ask AI" button for this tab id. Keep
		// that button, but route the tab itself to NeoStack's native workspace.
		FModuleManager::Get().LoadModulePtr<IModuleInterface>(TEXT("AIAssistant"));
		FGlobalTabmanager::Get()->UnregisterNomadTabSpawner(EpicAIAssistantTabName);
		FGlobalTabmanager::Get()->RegisterNomadTabSpawner(
			EpicAIAssistantTabName,
			FOnSpawnTab::CreateStatic(&NeoStackNativeChat::SpawnTab))
			.SetDisplayName(LOCTEXT("NeoStackAskAITabTitle", "AI Assistant"))
			.SetTooltipText(LOCTEXT("NeoStackAskAITabTooltip", "Open NeoStack AI Agent Chat"))
			.SetMenuType(ETabSpawnerMenuType::Hidden)
			.SetIcon(FSlateIcon(FAppStyle::GetAppStyleSetName(), "Icons.Comment"));

		bRegisteredEpicAIAssistantTabOverride = true;
		UE_LOG(LogNeoStackAI, Log, TEXT("NeoStackAI: routed Epic AI Assistant status-bar entry to NeoStack Agent"));
		return;
	}

#if ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 7
	if (GEditor)
	{
		if (UStatusBarSubsystem* StatusBarSubsystem = GEditor->GetEditorSubsystem<UStatusBarSubsystem>())
		{
			PRAGMA_DISABLE_EXPERIMENTAL_WARNINGS
			StatusBarPanelDrawerSummonHandle = StatusBarSubsystem->RegisterPanelDrawerSummon(
				UStatusBarSubsystem::FRegisterPanelDrawerSummonDelegate::FDelegate::CreateLambda(
					[](TArray<UStatusBarSubsystem::FTabIdAndButtonLabel>& OutTabIdsAndLabels, const TSharedRef<SDockTab>&)
					{
						OutTabIdsAndLabels.Emplace(NeoStackNativeChat::GetTabName(), LOCTEXT("StatusBarSummonNeoStack", "NeoStack"));
					}));
			PRAGMA_ENABLE_EXPERIMENTAL_WARNINGS
		}
	}
#endif
}

void FNeoStackAIModule::UnregisterStatusBarIntegration()
{
#if ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 7
	if (StatusBarPanelDrawerSummonHandle.IsValid() && GEditor)
	{
		if (UStatusBarSubsystem* StatusBarSubsystem = GEditor->GetEditorSubsystem<UStatusBarSubsystem>())
		{
			PRAGMA_DISABLE_EXPERIMENTAL_WARNINGS
			StatusBarSubsystem->UnregisterPanelDrawerSummon(StatusBarPanelDrawerSummonHandle);
			PRAGMA_ENABLE_EXPERIMENTAL_WARNINGS
		}
		StatusBarPanelDrawerSummonHandle.Reset();
	}
#endif

	if (bRegisteredEpicAIAssistantTabOverride)
	{
		FGlobalTabmanager::Get()->UnregisterNomadTabSpawner(EpicAIAssistantTabName);
		bRegisteredEpicAIAssistantTabOverride = false;
	}
}

void FNeoStackAIModule::RegisterMenus()
{
	FToolMenuOwnerScoped OwnerScoped(this);

	// Add to Window menu
	UToolMenu* WindowMenu = UToolMenus::Get()->ExtendMenu("LevelEditor.MainMenu.Window");
	FToolMenuSection& WindowSection = WindowMenu->FindOrAddSection("AI");
	NeoStackNativeChat::AddMenuEntry(WindowSection);

	// Register node context menu extension
	RegisterNodeContextMenuExtension();
}

void FNeoStackAIModule::RegisterNodeContextMenuExtension()
{
	// Extend the base EdGraphNode context menu
	// This will add our "Select as Context" option to ALL graph nodes
	UToolMenu* NodeMenu = UToolMenus::Get()->ExtendMenu("GraphEditor.GraphNodeContextMenu.EdGraphNode");
	if (NodeMenu)
	{
		NodeMenu->AddDynamicSection(
			"NeoStackAI",
			FNewToolMenuDelegate::CreateLambda([](UToolMenu* InMenu)
			{
				UGraphNodeContextMenuContext* Context = InMenu->FindContext<UGraphNodeContextMenuContext>();
				if (!Context || !Context->Node)
				{
					return;
				}

				FToolMenuSection& AISection = InMenu->FindOrAddSection("NeoStackAI");
				AISection.Label = LOCTEXT("AIContextSection", "AI Context");

				// Capture node pointer for the action
				const UEdGraphNode* Node = Context->Node;

				AISection.AddMenuEntry(
					"SelectAsContext",
					LOCTEXT("SelectAsContext", "Select as Context"),
					LOCTEXT("SelectAsContextTooltip", "Attach this node's data as context for the AI agent"),
					FSlateIcon(FAppStyle::GetAppStyleSetName(), "Icons.Comment"),
					FUIAction(
						FExecuteAction::CreateLambda([Node]()
						{
							if (Node)
							{
								FACPAttachmentManager::Get().AddNodeFromGraph(FACPSessionManager::Get().GetCurrentSessionId(), Node);
							}
						})
					)
				);
			})
		);
	}
}

void FNeoStackAIModule::RegisterContentBrowserExtension()
{
	FContentBrowserModule& ContentBrowserModule = FModuleManager::LoadModuleChecked<FContentBrowserModule>("ContentBrowser");
	TArray<FContentBrowserMenuExtender_SelectedAssets>& CBMenuExtenders = ContentBrowserModule.GetAllAssetViewContextMenuExtenders();

	CBMenuExtenders.Add(FContentBrowserMenuExtender_SelectedAssets::CreateRaw(
		this, &FNeoStackAIModule::OnExtendContentBrowserAssetMenu));

	ContentBrowserExtenderHandle = CBMenuExtenders.Last().GetHandle();
}

TSharedRef<FExtender> FNeoStackAIModule::OnExtendContentBrowserAssetMenu(const TArray<FAssetData>& SelectedAssets)
{
	TSharedRef<FExtender> Extender = MakeShared<FExtender>();

	// Check if any selected assets are Blueprints
	bool bHasBlueprint = false;
	for (const FAssetData& Asset : SelectedAssets)
	{
		if (Asset.AssetClassPath.GetAssetName() == UBlueprint::StaticClass()->GetFName() ||
			Asset.AssetClassPath.GetAssetName().ToString().Contains(TEXT("Blueprint")))
		{
			bHasBlueprint = true;
			break;
		}
	}

	if (bHasBlueprint)
	{
		Extender->AddMenuExtension(
			"CommonAssetActions",
			EExtensionHook::After,
			nullptr,
			FMenuExtensionDelegate::CreateLambda([SelectedAssets](FMenuBuilder& MenuBuilder)
			{
				MenuBuilder.BeginSection("AIContext", LOCTEXT("AIContextSection", "AI Context"));
				MenuBuilder.AddMenuEntry(
					LOCTEXT("SelectBPAsContext", "Select as AI Context"),
					LOCTEXT("SelectBPAsContextTooltip", "Attach this blueprint's structure as context for the AI agent"),
					FSlateIcon(FAppStyle::GetAppStyleSetName(), "Icons.Comment"),
					FUIAction(FExecuteAction::CreateLambda([SelectedAssets]()
					{
						for (const FAssetData& Asset : SelectedAssets)
						{
							UObject* LoadedAsset = Asset.GetAsset();
							if (UBlueprint* Blueprint = Cast<UBlueprint>(LoadedAsset))
							{
								FACPAttachmentManager::Get().AddBlueprintAsset(FACPSessionManager::Get().GetCurrentSessionId(), Blueprint);
							}
						}
					}))
				);
				MenuBuilder.EndSection();
			})
		);
	}

	return Extender;
}

// ============================================
// Update notification helpers
// ============================================

FString FNeoStackAIModule::GetCurrentPluginVersion()
{
	TSharedPtr<IPlugin> Plugin = IPluginManager::Get().FindPlugin(TEXT("NeoStackAI"));
	return Plugin.IsValid() ? Plugin->GetDescriptor().VersionName : TEXT("unknown");
}

/** File-local alias so the notification helpers below read unchanged. */
static FString GetCurrentPluginVersion()
{
	return FNeoStackAIModule::GetCurrentPluginVersion();
}

static void StopProgressTicker()
{
	if (GProgressTickerHandle.IsValid())
	{
		FTSTicker::GetCoreTicker().RemoveTicker(GProgressTickerHandle);
		GProgressTickerHandle.Reset();
	}
}

static bool TickUpdateProgress(float)
{
	if (!GUpdateNotification.IsValid())
	{
		StopProgressTicker();
		return false;
	}

	auto& Info = FNeoStackAIModule::GetUpdateInfoMutable();

	switch (Info.State)
	{
	case EPluginUpdateState::Downloading:
	{
		int32 Pct = FMath::RoundToInt(Info.DownloadProgress * 100.0f);
		GUpdateNotification->SetSubText(FText::FromString(
			FString::Printf(TEXT("Downloading v%s... %d%%"), *Info.LatestVersion, Pct)));
		return true; // Keep ticking
	}
	case EPluginUpdateState::Installing:
		// The helper closes the editor once it is ready; until then, or until
		// it gives up, say so rather than leave the Install button looking dead.
		GUpdateNotification->SetSubText(FText::FromString(
			FString::Printf(TEXT("Installing v%s. The editor will close to finish."), *Info.LatestVersion)));
		GUpdateNotification->SetCompletionState(SNotificationItem::CS_Pending);
		return true;
	case EPluginUpdateState::Downloaded:
		GUpdateNotification->SetText(LOCTEXT("NeostackAiUpdate90cfe7", "NeoStack AI Update"));
		// A postponed install lands back here with its reason.
		GUpdateNotification->SetSubText(FText::FromString(Info.ErrorMessage.IsEmpty()
			? FString::Printf(TEXT("v%s ready to install | Requires editor restart"), *Info.LatestVersion)
			: Info.ErrorMessage));
		GUpdateNotification->SetCompletionState(SNotificationItem::CS_Success);
		return false; // Stop ticking
	case EPluginUpdateState::Failed:
		GUpdateNotification->SetText(LOCTEXT("NeostackAiUpdate90cfe7", "NeoStack AI Update"));
		GUpdateNotification->SetSubText(FText::FromString(Info.ErrorMessage));
		GUpdateNotification->SetCompletionState(SNotificationItem::CS_Fail);
		return false;
	default:
		return false;
	}
}

// ────────────────────────────────────────────────────────────────
// Update-check helpers.
// ────────────────────────────────────────────────────────────────
namespace
{
	// Core's stable release slug in the gateway's plugin release registry.
	const TCHAR* CorePluginSlug = TEXT("neo-stack-ai");

	FString BuildUpdateDetailsText()
	{
		const FPluginUpdateInfo& Info = FNeoStackAIModule::GetUpdateInfo();
		const FString CurrentVersion = GetCurrentPluginVersion();
		const bool bCoreUpdate = Info.bUpdateAvailable && !Info.LatestVersion.IsEmpty();

		FString Details = TEXT("NeoStack AI Update\n\n");
		if (bCoreUpdate)
		{
			Details += FString::Printf(TEXT("Core: v%s -> v%s\n"),
				*CurrentVersion, *Info.LatestVersion);
		}

		if (!Info.Changelog.IsEmpty())
		{
			Details += TEXT("\nRelease notes:\n");
			Details += Info.Changelog;
		}

		if (Info.Changelog.IsEmpty())
		{
			Details += TEXT("\nNo release notes were provided by the update service.");
		}

		return Details;
	}

	void ShowUpdateDetailsDialog()
	{
		FMessageDialog::Open(
			EAppMsgType::Ok,
			FText::FromString(BuildUpdateDetailsText()),
			LOCTEXT("NeostackAiUpdateDetailsc002a8", "NeoStack AI Update Details"));
	}
}

/** An in-process install (Mac) finishes while the editor shuts down, so the
 *  launch after it is the first chance to say how it went. */
static void ShowLastInstallResult()
{
	const FString Path = FNeoStackCoreUpdater::LastInstallResultPath(FNeoStackAIModule::GetUpdateCacheDir());
	FString Text;
	if (!FFileHelper::LoadFileToString(Text, *Path)) return;
	IFileManager::Get().Delete(*Path);
	TSharedPtr<FJsonObject> Json;
	if (!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), Json) || !Json.IsValid()) return;
	FString State, Version, Message;
	Json->TryGetStringField(TEXT("state"), State);
	Json->TryGetStringField(TEXT("version"), Version);
	Json->TryGetStringField(TEXT("message"), Message);
	const bool bInstalled = State == TEXT("installed");
	FNotificationInfo Info(LOCTEXT("NeostackAiUpdate90cfe7", "NeoStack AI Update"));
	Info.bUseSuccessFailIcons = true;
	Info.bUseLargeFont = true;
	Info.WidthOverride = 420.0f;
	Info.ExpireDuration = 10.0f;
	Info.SubText = FText::FromString(bInstalled
		? FString::Printf(TEXT("Updated to v%s."), *Version)
		: FString::Printf(TEXT("v%s was not installed. %s"), *Version, *Message));
	if (const TSharedPtr<SNotificationItem> Item = FSlateNotificationManager::Get().AddNotification(Info))
	{
		Item->SetCompletionState(bInstalled ? SNotificationItem::CS_Success : SNotificationItem::CS_Fail);
	}
}

static void ShowUpdateNotification()
{
	// Expire any existing notification
	if (GUpdateNotification.IsValid())
	{
		GUpdateNotification->ExpireAndFadeout();
		GUpdateNotification.Reset();
	}
	StopProgressTicker();

	const auto& Info = FNeoStackAIModule::GetUpdateInfo();
	const FString CurrentVersion = GetCurrentPluginVersion();

	FNotificationInfo NotifInfo(LOCTEXT("NeostackAiUpdate90cfe7", "NeoStack AI Update"));
	NotifInfo.bFireAndForget = false;
	NotifInfo.bUseSuccessFailIcons = true;
	NotifInfo.bUseLargeFont = true;
	NotifInfo.WidthOverride = 420.0f;

	FString SummaryText = FString::Printf(
		TEXT("Core update: v%s -> v%s"), *CurrentVersion, *Info.LatestVersion);

	if (!Info.Changelog.IsEmpty())
	{
		SummaryText += TEXT("\nUse Details to view release notes.");
	}
	NotifInfo.SubText = FText::FromString(SummaryText);

	if (!Info.Changelog.IsEmpty())
	{
		FNotificationButtonInfo DetailsBtn(
			LOCTEXT("Detailsdc3dec", "Details"),
			LOCTEXT("ViewReleaseNotes04c207", "View release notes"),
			FSimpleDelegate::CreateStatic(&ShowUpdateDetailsDialog),
			SNotificationItem::CS_None);
		DetailsBtn.VisibilityOnSuccess = EVisibility::Visible;
		DetailsBtn.VisibilityOnFail = EVisibility::Visible;
		NotifInfo.ButtonDetails.Add(DetailsBtn);
	}

	// Buttons only when step 2 actually resolved a signed URL — a build can
	// exist (bDownloadAvailable) while the editor is signed out.
	if (Info.bDownloadAvailable && !Info.DownloadUrl.IsEmpty())
	{
		// Download button — visible in initial state (CS_None).
		FNotificationButtonInfo DownloadBtn(
			LOCTEXT("Downloada479c9", "Download"),
			FText::FromString(FString::Printf(TEXT("Download v%s"), *Info.LatestVersion)),
			FSimpleDelegate::CreateLambda([LatestVersion = Info.LatestVersion]()
			{
				FNeoStackAIModule::DownloadUpdate();
				if (GUpdateNotification.IsValid())
				{
					GUpdateNotification->SetCompletionState(SNotificationItem::CS_Pending);
					GUpdateNotification->SetSubText(FText::FromString(
						FString::Printf(TEXT("Downloading v%s... 0%%"), *LatestVersion)));
					// Start progress ticker (update every 0.25s)
					StopProgressTicker();
					GProgressTickerHandle = FTSTicker::GetCoreTicker().AddTicker(
						FTickerDelegate::CreateStatic(&TickUpdateProgress), 0.25f);
				}
			}),
			SNotificationItem::CS_None);
		NotifInfo.ButtonDetails.Add(DownloadBtn);

		// Install button — visible after download completes (CS_Success).
		FNotificationButtonInfo InstallBtn(
			LOCTEXT("Installfd6c3e", "Install"),
			FText::FromString(FString::Printf(TEXT("Install v%s (requires editor restart)"), *Info.LatestVersion)),
			FSimpleDelegate::CreateLambda([]()
			{
				FNeoStackAIModule::InstallUpdate();
				// The ticker stopped when the download finished. Without it a
				// refused install changes nothing on screen.
				if (GUpdateNotification.IsValid())
				{
					StopProgressTicker();
					TickUpdateProgress(0.f);
					if (FNeoStackAIModule::GetUpdateInfo().State == EPluginUpdateState::Installing)
					{
						GProgressTickerHandle = FTSTicker::GetCoreTicker().AddTicker(
							FTickerDelegate::CreateStatic(&TickUpdateProgress), 0.25f);
					}
				}
			}),
			SNotificationItem::CS_Success);
		NotifInfo.ButtonDetails.Add(InstallBtn);
	}
	else if (Info.bDownloadAvailable)
	{
		// A build exists for this platform but no signed URL was resolved —
		// the editor is signed out (downloads are account-gated).
		NotifInfo.SubText = FText::FromString(FString::Printf(
			TEXT("Core update: v%s -> v%s\nSign in to NeoStack in the plugin panel to enable download."),
			*CurrentVersion, *Info.LatestVersion));
		NotifInfo.HyperlinkText = LOCTEXT("OpenNeostackd8fb38", "Open NeoStack");
		NotifInfo.Hyperlink = FSimpleDelegate::CreateLambda([]()
		{
			NeoStackUrl::Open(TEXT("https://neostack.dev"));
		});
	}
	else
	{
		// No downloadable file for this platform
		NotifInfo.SubText = FText::FromString(FString::Printf(
			TEXT("Core update: v%s -> v%s\nNo auto-update package is available for this platform yet."),
			*CurrentVersion, *Info.LatestVersion));
		NotifInfo.HyperlinkText = LOCTEXT("OpenNeostackd8fb38", "Open NeoStack");
		NotifInfo.Hyperlink = FSimpleDelegate::CreateLambda([]()
		{
			NeoStackUrl::Open(TEXT("https://neostack.dev"));
		});
	}

	// Dismiss button — visible in initial, success, and fail states. Keep the
	// label short so it remains reachable in narrow editor layouts.
	FNotificationButtonInfo DismissBtn(
		LOCTEXT("Dismiss70afe9", "Dismiss"),
		FText::GetEmpty(),
		FSimpleDelegate::CreateLambda([]()
		{
			FNeoStackAIModule::GetUpdateInfoMutable().bDismissed = true;
			if (GUpdateNotification.IsValid())
			{
				GUpdateNotification->ExpireAndFadeout();
				GUpdateNotification.Reset();
			}
			StopProgressTicker();
		}),
		SNotificationItem::CS_None);
	DismissBtn.VisibilityOnFail = EVisibility::Visible;
	DismissBtn.VisibilityOnSuccess = EVisibility::Visible;
	NotifInfo.ButtonDetails.Add(DismissBtn);

	GUpdateNotification = FSlateNotificationManager::Get().AddNotification(NotifInfo);
	if (GUpdateNotification.IsValid())
	{
		GUpdateNotification->SetCompletionState(SNotificationItem::CS_None);
	}
}

// ============================================
// Update check / download / install
// ============================================

void FNeoStackAIModule::CheckForPluginUpdate(bool bManual)
{
	const UACPSettings* Settings = UACPSettings::Get();
	if (!Settings)
	{
		return;
	}

	// A download or install in flight OWNS CachedUpdateInfo: its completion
	// callback reads LatestVersion and Checksum back out to name the file and
	// verify the bytes. The reset below would blank both, so a re-check
	// mid-download either fails an otherwise good download on an empty
	// checksum or installs unverified.
	if (CachedUpdateInfo.State == EPluginUpdateState::Downloading ||
		CachedUpdateInfo.State == EPluginUpdateState::Downloaded ||
		CachedUpdateInfo.State == EPluginUpdateState::Installing)
	{
		return;
	}

	// Reset so any stale notification / banner hides while we re-check.
	CachedUpdateInfo = FPluginUpdateInfo();
	CachedUpdateInfo.State = EPluginUpdateState::Checking;

	// bCheckForUpdates governs only the automatic startup check; a manual
	// press always runs.
	if (!Settings->bCheckForUpdates && !bManual)
	{
		CachedUpdateInfo.State = EPluginUpdateState::None;
		return;
	}

	// Version from .uplugin descriptor — server compares against this.
	FString CurrentVersion = TEXT("0.1");
	TSharedPtr<IPlugin> Plugin = IPluginManager::Get().FindPlugin(TEXT("NeoStackAI"));
	if (Plugin.IsValid())
	{
		CurrentVersion = Plugin->GetDescriptor().VersionName;
	}

	const FString EngineVersion = FString::Printf(TEXT("%d.%d"), ENGINE_MAJOR_VERSION, ENGINE_MINOR_VERSION);
	FString Platform = TEXT("Win64");
#if PLATFORM_MAC
	Platform = TEXT("Mac");
#elif PLATFORM_LINUX
	Platform = TEXT("Linux");
#endif
	// bUseBetaChannel maps to the release registry's two channels; beta
	// includes stable server-side.
	const FString Channel = Settings->bUseBetaChannel ? TEXT("beta") : TEXT("stable");

	// One round trip against the gateway release feed: the answer carries the
	// public download URL directly — downloads are open by design, the plugin
	// gates at RUNTIME via login + entitlement.
	const FString Url = FString::Printf(
		TEXT("%s/plugin/version?current=%s&engine=%s&platform=%s&channel=%s"),
		*FNeoGatewayClient::GatewayUrl(),
		*FGenericPlatformHttp::UrlEncode(CurrentVersion),
		*FGenericPlatformHttp::UrlEncode(EngineVersion),
		*FGenericPlatformHttp::UrlEncode(Platform),
		*FGenericPlatformHttp::UrlEncode(Channel));


	// Step 1 — public /version endpoint. No auth needed; just version metadata.
	TSharedRef<IHttpRequest, ESPMode::ThreadSafe> Request = FHttpModule::Get().CreateRequest();
	Request->SetURL(Url);
	Request->SetVerb(TEXT("GET"));
	Request->SetHeader(TEXT("Accept"), TEXT("application/json"));
	Request->OnProcessRequestComplete().BindLambda(
		[Channel, Url]
		(FHttpRequestPtr, FHttpResponsePtr Response, bool bConnectedSuccessfully)
		{
			const int32 Code = (bConnectedSuccessfully && Response.IsValid()) ? Response->GetResponseCode() : 0;
			if (!bConnectedSuccessfully || !Response.IsValid() || Code != 200)
			{
				// Log the failure so a broken update endpoint is visible.
				UE_LOG(LogNeoStackAI, Warning,
					TEXT("[NSAI] Update check failed (HTTP %d): %s"),
					Code, *Url);
				// Failed, NOT "nothing published". They are indistinguishable
				// from State=None + empty LatestVersion, and the settings panel
				// would tell the user no build exists for their engine during a
				// plain network blip.
				CachedUpdateInfo.State = EPluginUpdateState::Failed;
				CachedUpdateInfo.ErrorMessage = Code > 0
					? FString::Printf(TEXT("Couldn't reach the update service (HTTP %d)."), Code)
					: TEXT("Couldn't reach the update service — check your connection.");
				CachedUpdateInfo.bChecked = true;
				return;
			}

			TSharedPtr<FJsonObject> Json;
			TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(Response->GetContentAsString());
			if (!FJsonSerializer::Deserialize(Reader, Json) || !Json.IsValid())
			{
				UE_LOG(LogNeoStackAI, Warning, TEXT("[NSAI] Update check: malformed JSON from %s"), *Url);
				// A proxy or captive portal answering for us — a failure, not
				// an empty channel.
				CachedUpdateInfo.State = EPluginUpdateState::Failed;
				CachedUpdateInfo.ErrorMessage = TEXT("The update service returned an unreadable response.");
				CachedUpdateInfo.bChecked = true;
				return;
			}

			FPluginUpdateInfo Info;
			Info.bChecked = true;
			// Server computes updateAvailable from the `current` query param
			// and only answers with a URL when a cell exists for this exact
			// engine + platform.
			Json->TryGetBoolField(TEXT("updateAvailable"), Info.bUpdateAvailable);
			Json->TryGetStringField(TEXT("latestVersion"), Info.LatestVersion);
			Json->TryGetStringField(TEXT("notes"), Info.Changelog);
			Json->TryGetStringField(TEXT("url"), Info.DownloadUrl);
			Json->TryGetStringField(TEXT("filename"), Info.FileName);
			Json->TryGetStringField(TEXT("sha256"), Info.Checksum);
			double SizeBytes = 0.0;
			if (Json->TryGetNumberField(TEXT("sizeBytes"), SizeBytes))
			{
				Info.FileSize = static_cast<int64>(SizeBytes);
			}
			Info.bDownloadAvailable = !Info.DownloadUrl.IsEmpty();
			Info.State = Info.bUpdateAvailable ? EPluginUpdateState::UpdateAvailable : EPluginUpdateState::None;

			if (!Info.bUpdateAvailable)
			{
				AsyncTask(ENamedThreads::GameThread, [Info, Channel]()
				{
					CachedUpdateInfo = Info;
					// Distinguish "up-to-date" from "nothing published on this channel"
					// — both return updateAvailable=false but mean very different
					// things when diagnosing a broken-looking release pipeline.
					if (Info.LatestVersion.IsEmpty())
					{
						UE_LOG(LogNeoStackAI, Log,
							TEXT("[NSAI] No release published on channel '%s' yet."),
							*Channel);
					}
					else
					{
						UE_LOG(LogNeoStackAI, Log,
							TEXT("[NSAI] No update available (latest: v%s on %s)"),
							*Info.LatestVersion, *Channel);
					}
				});
				return;
			}

			UE_LOG(LogNeoStackAI, Log, TEXT("[NSAI] Update available: v%s"), *Info.LatestVersion);

			// The check response already carries the stable download URL —
			// no second resolve leg; notify straight away.
			AsyncTask(ENamedThreads::GameThread, [Info]()
			{
				CachedUpdateInfo = Info;
				ShowUpdateNotification();
			});
		});

	Request->ProcessRequest();
}

FString FNeoStackAIModule::GetUpdateCacheDir()
{
	return FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / TEXT("NSAI_Updates"));
}

void FNeoStackAIModule::DownloadUpdate()
{
	// The update check populates DownloadUrl with the gateway's stable
	// public download route; the sha256 in the same answer is verified
	// after download, so the transport needs no auth.
	if (CachedUpdateInfo.DownloadUrl.IsEmpty())
	{
		CachedUpdateInfo.State = EPluginUpdateState::Failed;
		CachedUpdateInfo.ErrorMessage = TEXT("No download available for this engine/platform yet — re-run the update check.");
		return;
	}

	// Don't re-download if already downloading or downloaded
	if (CachedUpdateInfo.State == EPluginUpdateState::Downloading ||
		CachedUpdateInfo.State == EPluginUpdateState::Downloaded ||
		CachedUpdateInfo.State == EPluginUpdateState::Installing)
	{
		return;
	}

	CachedUpdateInfo.State = EPluginUpdateState::Downloading;
	CachedUpdateInfo.DownloadProgress = 0.0f;
	CachedUpdateInfo.ErrorMessage.Empty();

	const FString EngineVersion = FString::Printf(TEXT("%d.%d"), ENGINE_MAJOR_VERSION, ENGINE_MINOR_VERSION);
	FString Platform = TEXT("Win64");
#if PLATFORM_MAC
	Platform = TEXT("Mac");
#elif PLATFORM_LINUX
	Platform = TEXT("Linux");
#endif
	const FString Url = CachedUpdateInfo.DownloadUrl;

	// Ensure cache directory exists and clean up old downloads
	const FString CacheDir = GetUpdateCacheDir();
	IFileManager::Get().MakeDirectory(*CacheDir, true);

	TArray<FString> OldFiles;
	IFileManager::Get().FindFiles(OldFiles, *(CacheDir / TEXT("*.zip")), true, false);
	for (const FString& OldFile : OldFiles)
	{
		IFileManager::Get().Delete(*(CacheDir / OldFile));
	}

	const FString DownloadFileName = !CachedUpdateInfo.FileName.IsEmpty()
		? CachedUpdateInfo.FileName
		: FString::Printf(TEXT("NeoStackAI-UE%s-%s-v%s_Binary.zip"), *EngineVersion, *Platform, *CachedUpdateInfo.LatestVersion);
	const FString SavePath = FPaths::ConvertRelativePathToFull(CacheDir / DownloadFileName);

	TSharedRef<IHttpRequest, ESPMode::ThreadSafe> DownloadRequest = FHttpModule::Get().CreateRequest();
	DownloadRequest->SetURL(Url);
	DownloadRequest->SetVerb(TEXT("GET"));
	DownloadRequest->SetHeader(TEXT("Accept"), TEXT("application/zip"));

	if (CachedUpdateInfo.FileSize > 0)
	{
		const int64 ExpectedFileSize = CachedUpdateInfo.FileSize;
		DownloadRequest->OnRequestProgress64().BindLambda(
			[ExpectedFileSize](FHttpRequestPtr, uint64 /*BytesSent*/, uint64 BytesReceived)
			{
				CachedUpdateInfo.DownloadProgress = FMath::Clamp(
					static_cast<float>(BytesReceived) / static_cast<float>(ExpectedFileSize), 0.0f, 1.0f);
			});
	}

	DownloadRequest->OnProcessRequestComplete().BindLambda(
		[SavePath](FHttpRequestPtr, FHttpResponsePtr Response, bool bConnectedSuccessfully)
		{
			if (!bConnectedSuccessfully || !Response.IsValid())
			{
				CachedUpdateInfo.State = EPluginUpdateState::Failed;
				CachedUpdateInfo.ErrorMessage = TEXT("Failed to connect to the download server");
				return;
			}

			const int32 Code = Response->GetResponseCode();
			if (Code != 200)
			{
				TSharedPtr<FJsonObject> ErrJson;
				TSharedRef<TJsonReader<>> ErrReader = TJsonReaderFactory<>::Create(Response->GetContentAsString());
				FString ErrMsg;
				if (FJsonSerializer::Deserialize(ErrReader, ErrJson) && ErrJson.IsValid())
				{
					ErrJson->TryGetStringField(TEXT("error"), ErrMsg);
				}

				if (Code == 401)
				{
					CachedUpdateInfo.ErrorMessage = ErrMsg.IsEmpty() ? TEXT("Invalid NeoStack API token") : ErrMsg;
				}
				else if (Code == 403)
				{
					CachedUpdateInfo.ErrorMessage = ErrMsg.IsEmpty() ? TEXT("Plugin access denied for this account") : ErrMsg;
				}
				else if (Code == 404)
				{
					CachedUpdateInfo.ErrorMessage = ErrMsg.IsEmpty() ? TEXT("No compatible plugin build found") : ErrMsg;
				}
				else
				{
					CachedUpdateInfo.ErrorMessage = FString::Printf(TEXT("Server error (%d): %s"), Code, *ErrMsg);
				}
				CachedUpdateInfo.State = EPluginUpdateState::Failed;
				return;
			}

			// The signed storage URL serves raw bytes — release metadata
			// (version, sha256) came from the resolve step, not headers.
			CachedUpdateInfo.DownloadedVersion = CachedUpdateInfo.LatestVersion;

			const TArray<uint8>& Content = Response->GetContent();
			if (Content.Num() == 0)
			{
				CachedUpdateInfo.State = EPluginUpdateState::Failed;
				CachedUpdateInfo.ErrorMessage = TEXT("Downloaded file is empty");
				return;
			}

			// Integrity gate: the bytes must match the sha256 the release
			// registry recorded at build time. Anything else — truncation,
			// tampering, a wrong blob — is refused before it can be staged
			// for install.
			if (CachedUpdateInfo.Checksum.IsEmpty())
			{
				CachedUpdateInfo.State = EPluginUpdateState::Failed;
				CachedUpdateInfo.ErrorMessage = TEXT("Update is missing its integrity checksum — re-run the update check.");
				return;
			}
			{
				uint8 Digest[SHA256_DIGEST_LENGTH];
				SHA256(Content.GetData(), static_cast<size_t>(Content.Num()), Digest);
				const FString ActualSha = BytesToHex(Digest, SHA256_DIGEST_LENGTH).ToLower();
				const FString ExpectedSha = CachedUpdateInfo.Checksum.TrimStartAndEnd().ToLower();
				if (!ActualSha.Equals(ExpectedSha, ESearchCase::CaseSensitive))
				{
					CachedUpdateInfo.State = EPluginUpdateState::Failed;
					CachedUpdateInfo.ErrorMessage = TEXT("Downloaded update failed integrity verification (sha256 mismatch). Try again.");
					UE_LOG(LogNeoStackAI, Error,
						TEXT("[NSAI] Update zip sha256 mismatch: expected %s, got %s"),
						*ExpectedSha, *ActualSha);
					return;
				}
			}

			if (!FFileHelper::SaveArrayToFile(Content, *SavePath))
			{
				CachedUpdateInfo.State = EPluginUpdateState::Failed;
				CachedUpdateInfo.ErrorMessage = FString::Printf(TEXT("Failed to save update to: %s"), *SavePath);
				return;
			}

			CachedUpdateInfo.DownloadedZipPath = SavePath;
			CachedUpdateInfo.DownloadProgress = 1.0f;
			CachedUpdateInfo.State = EPluginUpdateState::Downloaded;
			UE_LOG(LogNeoStackAI, Log, TEXT("[NSAI] Update v%s downloaded to: %s (%lld bytes)"),
				*CachedUpdateInfo.DownloadedVersion, *SavePath, Content.Num());
		});

	DownloadRequest->ProcessRequest();
}

void FNeoStackAIModule::InstallUpdate()
{
	if (CachedUpdateInfo.State != EPluginUpdateState::Downloaded)
	{
		return;
	}

	const FString ZipPath = FPaths::ConvertRelativePathToFull(CachedUpdateInfo.DownloadedZipPath);
	if (!FPaths::FileExists(ZipPath))
	{
		CachedUpdateInfo.State = EPluginUpdateState::Failed;
		CachedUpdateInfo.ErrorMessage = TEXT("Downloaded file no longer exists");
		return;
	}

	const TSharedPtr<IPlugin> Plugin = IPluginManager::Get().FindPlugin(TEXT("NeoStackAI"));
	if (!Plugin.IsValid())
	{
		CachedUpdateInfo.State = EPluginUpdateState::Failed;
		CachedUpdateInfo.ErrorMessage = TEXT("Could not locate plugin directory");
		return;
	}

	const EAppReturnType::Type Result = FMessageDialog::Open(
		EAppMsgType::OkCancel,
		FText::FromString(FString::Printf(
			TEXT("NeoStack AI v%s is ready to install.\n\n"
				"The editor will close automatically. The updater will quarantine any old "
				"satellite integrations, back up the current core, and install the update.\n\n"
				"Press OK to proceed, or Cancel to install later."),
			*CachedUpdateInfo.LatestVersion)));
	if (Result != EAppReturnType::Ok)
	{
		return;
	}

	FNeoStackCoreUpdatePayload Payload;
	Payload.TargetPluginDir = FPaths::ConvertRelativePathToFull(Plugin->GetBaseDir());
	Payload.PluginParentDir = FPaths::GetPath(Payload.TargetPluginDir);
	Payload.ZipPath = ZipPath;
	Payload.LatestVersion = CachedUpdateInfo.LatestVersion;
	Payload.ExpectedSha256 = CachedUpdateInfo.Checksum;
	Payload.ScriptDirectory = FPaths::ConvertRelativePathToFull(GetUpdateCacheDir());

	CachedUpdateInfo.ErrorMessage.Reset();
	FString Error;
	if (!FNeoStackCoreUpdater::WriteAndLaunch(Payload, Error, [](const FString& Message)
	{
		CachedUpdateInfo.State = EPluginUpdateState::Downloaded;
		CachedUpdateInfo.ErrorMessage = Message;
		UE_LOG(LogNeoStackAI, Warning, TEXT("[NSAI] Update postponed: %s"), *Message);
	}))
	{
		CachedUpdateInfo.State = EPluginUpdateState::Failed;
		CachedUpdateInfo.ErrorMessage = Error;
		UE_LOG(LogNeoStackAI, Error, TEXT("[NSAI] Core updater preparation failed: %s"), *Error);
		return;
	}

	CachedUpdateInfo.State = EPluginUpdateState::Installing;
	// The helper requests the save-aware close only after it reports ready.
}

void FNeoStackAIModule::OpenAgentChatWindow()
{
	FGlobalTabmanager::Get()->TryInvokeTab(
		NeoStackNativeChat::GetTabName());
}

#undef LOCTEXT_NAMESPACE

IMPLEMENT_MODULE(FNeoStackAIModule, NeoStackAI)
