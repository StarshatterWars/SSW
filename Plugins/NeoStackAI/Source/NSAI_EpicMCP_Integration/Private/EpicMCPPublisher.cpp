// Copyright 2026 Betide Studio. All Rights Reserved.

#ifndef WITH_NSAI_EPICMCP_INTEGRATION
#define WITH_NSAI_EPICMCP_INTEGRATION 0
#endif

#include "EpicMCPPublisher.h"

#if WITH_NSAI_EPICMCP_INTEGRATION

#include "Async/Async.h"
#include "EpicMCPBuiltinTools.h"
#include "EpicMCPCommon.h"
#include "EpicMCPSkillResourceProvider.h"
#include "IModelContextProtocolModule.h"
#include "ModelContextProtocol.h"
#include "ModelContextProtocolServer.h"
#include "ModelContextProtocolSession.h"
#include "NSAIEpicMCPSettings.h"
#include "Tools/ExecuteNeoStackLuaTool.h"
#include "Tools/UEToolsetsBridgePolicy.h"

// ---------------------------------------------------------------------------
// FNSAIPublishedTool
// ---------------------------------------------------------------------------

TSharedRef<FNSAIPublishedTool> FNSAIPublishedTool::MakeRegistryAdapter(
	const FString& SourceKey,
	const FString& PublishedName,
	const FString& RegistryToolName,
	const FString& Description,
	TSharedPtr<FJsonObject> InputSchema)
{
	TSharedRef<FNSAIPublishedTool> Tool = MakeShared<FNSAIPublishedTool>();
	Tool->SourceKey = SourceKey;
	Tool->Name = PublishedName;
	Tool->RegistryToolName = RegistryToolName;
	Tool->Description = Description;
	Tool->InputSchema = MoveTemp(InputSchema);
	return Tool;
}

TSharedRef<FNSAIPublishedTool> FNSAIPublishedTool::MakeNative(
	const FString& SourceKey,
	const FString& PublishedName,
	const FString& Description,
	TSharedPtr<FJsonObject> InputSchema,
	TSharedPtr<FJsonObject> OutputSchema,
	FNativeRun Run)
{
	TSharedRef<FNSAIPublishedTool> Tool = MakeShared<FNSAIPublishedTool>();
	Tool->SourceKey = SourceKey;
	Tool->Name = PublishedName;
	Tool->Description = Description;
	Tool->InputSchema = MoveTemp(InputSchema);
	Tool->OutputSchema = MoveTemp(OutputSchema);
	Tool->NativeRun = MoveTemp(Run);
	return Tool;
}

TSharedPtr<FJsonObject> FNSAIPublishedTool::GetInputJsonSchema() const
{
	if (InputSchema.IsValid())
	{
		return InputSchema;
	}
	// MCP requires an object schema; Epic's default is the same shape (IModelContextProtocolTool.h:52-57).
	TSharedPtr<FJsonObject> Schema = MakeShared<FJsonObject>();
	Schema->SetStringField(TEXT("type"), TEXT("object"));
	Schema->SetObjectField(TEXT("properties"), MakeShared<FJsonObject>());
	return Schema;
}

void FNSAIPublishedTool::RunAsync(const FModelContextProtocolToolRequestId& RequestId, const TSharedPtr<FJsonObject>& Params, const FResultCallback& OnComplete)
{
	// Epic's server invokes RunAsync from its HTTP route handler on the game thread; the hop is
	// defensive so InFlight and the NeoStack registry are only ever touched from one thread.
	if (!IsInGameThread())
	{
		TSharedRef<FNSAIPublishedTool> Self = StaticCastSharedRef<FNSAIPublishedTool>(AsShared());
		AsyncTask(ENamedThreads::GameThread, [Self, RequestId, Params, OnComplete]()
		{
			Self->RunAsync(RequestId, Params, OnComplete);
		});
		return;
	}

	const TSharedPtr<FJsonObject> SafeParams = Params.IsValid() ? Params : MakeShared<FJsonObject>();

	if (!IsRegistryAdapter())
	{
		if (!NativeRun)
		{
			OnComplete(UE::ModelContextProtocol::MakeErrorResult(TEXT("NeoStack published tool has no implementation.")));
			return;
		}
		OnComplete(NativeRun(SafeParams));
		return;
	}

	// Same single-flight guard as ue_toolsets / epic_mcp('call'): while NeoStack is waiting on an
	// Epic tool, a re-entry through call_tool -> neostack_execute_script is refused instead of looping.
	if (UE::NeoStack::ToolsetsBridge::IsExecutionGuardActive())
	{
		OnComplete(UE::ModelContextProtocol::MakeErrorResult(
			TEXT("A recursive dispatch into NeoStack was blocked: this call arrived while NeoStack was already waiting on an Epic MCP or ToolsetRegistry tool.")));
		return;
	}

	const FString Key = NSAIEpicMCP::RequestIdKey(RequestId);
	TWeakPtr<FNSAIPublishedTool> WeakSelf = StaticCastSharedRef<FNSAIPublishedTool>(AsShared());
	TSharedRef<bool> bCompleted = MakeShared<bool>(false);

	const FNeoStackToolHandle Handle = FNeoStackToolRegistry::Get().Execute(
		RegistryToolName,
		SafeParams,
		[WeakSelf, Key, bCompleted, OnComplete](const FToolResult& Result)
		{
			*bCompleted = true;
			if (TSharedPtr<FNSAIPublishedTool> Self = WeakSelf.Pin())
			{
				Self->InFlight.Remove(Key);
			}
			// The registry already marshalled onto the game thread; Epic's handler checkf's it.
			OnComplete(NSAIEpicMCP::ConvertToolResult(Result));
		});

	if (!*bCompleted)
	{
		InFlight.Add(Key, Handle);
	}
}

void FNSAIPublishedTool::CancelAsync(const FModelContextProtocolToolRequestId& RequestId)
{
	if (!IsInGameThread())
	{
		TSharedRef<FNSAIPublishedTool> Self = StaticCastSharedRef<FNSAIPublishedTool>(AsShared());
		AsyncTask(ENamedThreads::GameThread, [Self, RequestId]()
		{
			Self->CancelAsync(RequestId);
		});
		return;
	}
	const FString Key = NSAIEpicMCP::RequestIdKey(RequestId);
	if (const FNeoStackToolHandle* Handle = InFlight.Find(Key))
	{
		// The registry guarantees the pending OnComplete still fires (with Cancelled()).
		FNeoStackToolRegistry::Get().CancelExecute(*Handle);
	}
}

// ---------------------------------------------------------------------------
// FEpicMCPPublisher
// ---------------------------------------------------------------------------

FEpicMCPPublisher& FEpicMCPPublisher::Get()
{
	static FEpicMCPPublisher Instance;
	return Instance;
}

TArray<FString> FEpicMCPPublisher::GetKnownSourceKeys()
{
	return {
		TEXT("execute_script"),
		TEXT("help"),
		TEXT("list_skills"),
		TEXT("get_skill"),
		TEXT("list_integrations"),
		TEXT("status")
	};
}

FString FEpicMCPPublisher::PublishedNameForKey(const FString& SourceKey)
{
	return FString(NSAIEpicMCP::PublishedPrefix) + SourceKey.ToLower();
}

bool FEpicMCPPublisher::IsPublishEnabled() const
{
	if (SessionPublishOverride.IsSet())
	{
		return SessionPublishOverride.GetValue();
	}
	const UNSAIEpicMCPSettings* Settings = UNSAIEpicMCPSettings::Get();
	return Settings && Settings->bPublishNeoStackTools;
}

bool FEpicMCPPublisher::EnsureRefreshBinding()
{
	IModelContextProtocolModule* Module = NSAIEpicMCP::GetEpicModule();
	if (!Module)
	{
		return false;
	}
	if (!RefreshHandle.IsValid())
	{
		// RefreshTools wipes every tool (Private/ModelContextProtocolModule.cpp:144-148); providers
		// that skip this delegate vanish after the console command.
		RefreshHandle = Module->OnRefreshTools().AddRaw(this, &FEpicMCPPublisher::HandleRefreshTools);
	}
	return true;
}

void FEpicMCPPublisher::Initialize()
{
	if (bInitialized)
	{
		return;
	}
	if (!EnsureRefreshBinding())
	{
		UE_LOG(LogNSAIEpicMCP, Log, TEXT("Epic MCP publisher idle: ModelContextProtocol module is not loaded."));
		return;
	}
	bInitialized = true;

	const UNSAIEpicMCPSettings* Settings = UNSAIEpicMCPSettings::Get();
	if (IsPublishEnabled())
	{
		TArray<FEpicMCPPublishRejection> Rejected;
		const TArray<FString> Added = PublishConfigured(Rejected);
		UE_LOG(LogNSAIEpicMCP, Warning,
			TEXT("Epic MCP publishing is ENABLED: %d NeoStack tool(s) are served by Epic's MCP server without NeoStack's bearer token or confirmation prompts (%s)."),
			Added.Num(), *FString::Join(Added, TEXT(", ")));
		for (const FEpicMCPPublishRejection& Rejection : Rejected)
		{
			UE_LOG(LogNSAIEpicMCP, Warning, TEXT("Epic MCP publish rejected '%s': %s"), *Rejection.Name, *Rejection.Reason);
		}
	}
	if (Settings && Settings->bPublishSkillResources)
	{
		RegisterSkillResourceProvider();
	}
}

void FEpicMCPPublisher::Shutdown()
{
	Unpublish();
	UnregisterSkillResourceProvider();
	if (IModelContextProtocolModule* Module = NSAIEpicMCP::GetEpicModule())
	{
		if (RefreshHandle.IsValid())
		{
			Module->OnRefreshTools().Remove(RefreshHandle);
		}
	}
	RefreshHandle.Reset();
	SessionPublishOverride.Reset();
	bInitialized = false;
}

TSharedPtr<FNSAIPublishedTool> FEpicMCPPublisher::BuildTool(const FString& SourceKey, FString& OutError) const
{
	const FString Key = SourceKey.ToLower();
	if (Key == TEXT("execute_script"))
	{
		// Same schema and description as NeoStack's own MCP surface; the real tool is dispatched by name.
		FExecuteNeoStackLuaTool Template;
		return FNSAIPublishedTool::MakeRegistryAdapter(
			Key,
			PublishedNameForKey(Key),
			Template.GetName(),
			FString(TEXT("NeoStack: run a Lua script inside the Unreal Editor through the NeoStack AI plugin (same tool as NeoStack's execute_script). ")) + Template.GetDescription(),
			Template.GetInputSchema());
	}
	return NSAIEpicMCPBuiltin::MakeNativeTool(Key, OutError);
}

TArray<FString> FEpicMCPPublisher::PublishConfigured(TArray<FEpicMCPPublishRejection>& OutRejected)
{
	TArray<FString> Keys;
	if (const UNSAIEpicMCPSettings* Settings = UNSAIEpicMCPSettings::Get())
	{
		Keys = Settings->PublishedTools;
	}
	return Publish(Keys, OutRejected);
}

TArray<FString> FEpicMCPPublisher::Publish(const TArray<FString>& SourceKeys, TArray<FEpicMCPPublishRejection>& OutRejected)
{
	TArray<FString> Added;
	IModelContextProtocolModule* Module = NSAIEpicMCP::GetEpicModule();
	// Explicit list, even when empty: an empty list publishes nothing (resources-only callers).
	const TArray<FString>& Keys = SourceKeys;
	if (!Module)
	{
		for (const FString& Key : Keys)
		{
			OutRejected.Add({ PublishedNameForKey(Key), TEXT("ModelContextProtocol module is not loaded.") });
		}
		return Added;
	}
	// Tools published before Initialize() (tests, early epic_mcp('publish')) must still survive
	// ModelContextProtocol.RefreshTools, otherwise Published lists tools Epic no longer serves.
	EnsureRefreshBinding();

	for (const FString& RawKey : Keys)
	{
		const FString Key = RawKey.TrimStartAndEnd().ToLower();
		const FString Name = PublishedNameForKey(Key);
		if (Key.IsEmpty())
		{
			continue;
		}
		if (IsPublished(Name))
		{
			OutRejected.Add({ Name, TEXT("already published by NeoStack") });
			continue;
		}
		FString BuildError;
		TSharedPtr<FNSAIPublishedTool> Tool = BuildTool(Key, BuildError);
		if (!Tool.IsValid())
		{
			OutRejected.Add({ Name, BuildError.IsEmpty() ? TEXT("unknown source key") : BuildError });
			continue;
		}
		if (UE::ModelContextProtocol::ValidateToolName(Name) != UE::ModelContextProtocol::EToolNameValidation::Valid)
		{
			OutRejected.Add({ Name, TEXT("name violates MCP tool-name rules (1-128 chars of A-Z a-z 0-9 _ - .)") });
			continue;
		}
		if (!Module->AddTool(Tool.ToSharedRef()))
		{
			// AddTool is case-insensitive on names (Private/ModelContextProtocolModule.cpp:109-114).
			OutRejected.Add({ Name, TEXT("Epic's MCP server already serves a tool with this name") });
			continue;
		}
		Published.Add(Tool.ToSharedRef());
		Added.Add(Name);
	}

	if (Added.Num() > 0)
	{
		BroadcastListChanged();
	}
	return Added;
}

int32 FEpicMCPPublisher::Unpublish()
{
	int32 Removed = 0;
	if (IModelContextProtocolModule* Module = NSAIEpicMCP::GetEpicModule())
	{
		for (const TSharedRef<FNSAIPublishedTool>& Tool : Published)
		{
			if (Module->RemoveTool(Tool))
			{
				++Removed;
			}
		}
	}
	const bool bHadTools = Published.Num() > 0;
	Published.Reset();
	if (bHadTools)
	{
		BroadcastListChanged();
	}
	return Removed;
}

bool FEpicMCPPublisher::IsPublished(const FString& PublishedName) const
{
	return Published.ContainsByPredicate([&PublishedName](const TSharedRef<FNSAIPublishedTool>& Tool)
	{
		return Tool->GetName().Equals(PublishedName, ESearchCase::IgnoreCase);
	});
}

TArray<FString> FEpicMCPPublisher::GetPublishedNames() const
{
	TArray<FString> Names;
	for (const TSharedRef<FNSAIPublishedTool>& Tool : Published)
	{
		Names.Add(Tool->GetName());
	}
	return Names;
}

bool FEpicMCPPublisher::RegisterSkillResourceProvider()
{
	IModelContextProtocolModule* Module = NSAIEpicMCP::GetEpicModule();
	if (!Module)
	{
		return false;
	}
	if (!SkillProvider.IsValid())
	{
		SkillProvider = MakeShared<FEpicMCPSkillResourceProvider>();
	}
	// AddUnique on the shared ref (Private/ModelContextProtocolModule.cpp:155-158).
	Module->AddResourceProvider(SkillProvider.ToSharedRef());
	return true;
}

bool FEpicMCPPublisher::UnregisterSkillResourceProvider()
{
	bool bRemoved = false;
	if (SkillProvider.IsValid())
	{
		if (IModelContextProtocolModule* Module = NSAIEpicMCP::GetEpicModule())
		{
			bRemoved = Module->RemoveResourceProvider(SkillProvider.ToSharedRef());
		}
		SkillProvider.Reset();
	}
	return bRemoved;
}

void FEpicMCPPublisher::HandleRefreshTools()
{
	IModelContextProtocolModule* Module = NSAIEpicMCP::GetEpicModule();
	if (!Module)
	{
		return;
	}
	// Copy: AddTool appends to the live array GetTools() returns a reference to.
	const TArray<TSharedRef<FNSAIPublishedTool>> ToReAdd = Published;
	Published.Reset();
	if (ToReAdd.Num() == 0)
	{
		UE_LOG(LogNSAIEpicMCP, Verbose, TEXT("Epic MCP refresh: no NeoStack tools to re-add (publish_enabled=%s)."), IsPublishEnabled() ? TEXT("true") : TEXT("false"));
		return;
	}
	UE_LOG(LogNSAIEpicMCP, Log, TEXT("Epic MCP refresh: re-adding %d NeoStack tool(s) after ModelContextProtocol.RefreshTools."), ToReAdd.Num());
	for (const TSharedRef<FNSAIPublishedTool>& Tool : ToReAdd)
	{
		if (Module->AddTool(Tool))
		{
			Published.Add(Tool);
		}
		else
		{
			UE_LOG(LogNSAIEpicMCP, Warning, TEXT("Epic MCP refresh: could not re-add '%s'."), *Tool->GetName());
		}
	}
}

void FEpicMCPPublisher::BroadcastListChanged() const
{
	if (IModelContextProtocolModule* Module = NSAIEpicMCP::GetEpicModule())
	{
		if (FModelContextProtocolServer* Server = Module->GetServer())
		{
			if (Server->IsServerRunning())
			{
				// Deferred to the server's Tick (Private/ModelContextProtocolServer.cpp:509-517).
				Server->ScheduleToolsListChangedBroadcast();
			}
		}
	}
}

#endif // WITH_NSAI_EPICMCP_INTEGRATION
