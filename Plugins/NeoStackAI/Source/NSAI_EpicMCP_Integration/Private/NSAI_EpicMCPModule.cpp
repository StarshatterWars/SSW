// Copyright 2026 Betide Studio. All Rights Reserved.

#ifndef WITH_NSAI_EPICMCP_INTEGRATION
#define WITH_NSAI_EPICMCP_INTEGRATION 0
#endif

// The stub branch must only include editor-free NeoStackAI headers (no UnrealEd/BlueprintGraph).
#include "Modules/ModuleManager.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Misc/EngineVersion.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#include "EpicMCPBridgeTool.h"
#include "MCPServer.h"
#include "MCPTypes.h"
#include "NSAIEpicMCPStatusApi.h"
#include "Tools/NeoStackToolRegistry.h"

#if WITH_NSAI_EPICMCP_INTEGRATION
#include "Editor.h"
#include "Engine/Engine.h"
#include "EpicMCPCommon.h"
#include "EpicMCPConsumer.h"
#include "EpicMCPExtensionBinding.h"
#include "EpicMCPPublisher.h"
#include "EpicMCPStatus.h"
#include "Extensions/NeoStackExtensionRegistrar.h"
#include "Misc/CoreDelegates.h"
#endif

namespace
{
	const TCHAR* EpicMCPExtensionId = TEXT("neostack.epic_mcp");

	FString SerializeCondensed(const TSharedRef<FJsonObject>& Object)
	{
		FString Out;
		const TSharedRef<TJsonWriter<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>> Writer =
			TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>::Create(&Out);
		FJsonSerializer::Serialize(Object, Writer);
		return Out;
	}

	/** Folded integrations load after FMCPServer::Start bridged the registry, so the tool self-registers. */
	void RegisterBridgeToolWithMCPServer(const FNeoStackToolBase& Tool)
	{
		FMCPToolDefinition Definition;
		Definition.Name = Tool.GetName();
		Definition.Description = Tool.GetDescription();
		Definition.bIsReadOnly = Tool.IsReadOnly();
		Definition.bRequiresConfirmation = Tool.RequiresConfirmation();
		TSharedPtr<FJsonObject> Schema = Tool.GetInputSchema();
		if (!Schema.IsValid())
		{
			Schema = MakeShared<FJsonObject>();
			Schema->SetStringField(TEXT("type"), TEXT("object"));
			Schema->SetObjectField(TEXT("properties"), MakeShared<FJsonObject>());
		}
		Definition.InputSchema = Schema;
		FMCPServer::Get().RegisterTool(Definition);
	}
}

#if WITH_NSAI_EPICMCP_INTEGRATION

namespace
{
	FNeoStackExtensionDescriptor BuildEpicMCPDescriptor()
	{
		FNeoStackExtensionDescriptor Descriptor;
		Descriptor.ExtensionId = EpicMCPExtensionId;
		Descriptor.DisplayName = TEXT("Epic MCP");
		Descriptor.ModuleName = TEXT("NSAI_EpicMCP_Integration");
		Descriptor.Vendor = TEXT("Betide Studio");
		Descriptor.Version = TEXT("0.1.0");
		Descriptor.Category = TEXT("integration");
		Descriptor.Description = TEXT("Interop with Epic's in-editor MCP server (UE 5.8): opt-in publication of NeoStack tools and skills, allow-listed use of Epic MCP tools and MCP Tool Library assets, and port coexistence reporting.");
		Descriptor.bIsBuiltIn = false;
		Descriptor.Tags = { TEXT("lua"), TEXT("tool"), TEXT("mcp"), TEXT("epic"), TEXT("experimental") };
		Descriptor.State = ENeoStackExtensionState::Active;
		return Descriptor;
	}
}

namespace NSAIEpicMCP
{
	TSharedPtr<FJsonObject> GetStatusJson()
	{
		return NSAIEpicMCPStatus::Build();
	}

	FString GetStatusJsonString()
	{
		return SerializeCondensed(NSAIEpicMCPStatus::Build());
	}

	TSharedPtr<FJsonObject> GetDiscoveryExtrasJson()
	{
		const TSharedRef<FJsonObject> Status = NSAIEpicMCPStatus::Build();
		TSharedRef<FJsonObject> Extras = MakeShared<FJsonObject>();
		bool bValue = false;
		Status->TryGetBoolField(TEXT("available"), bValue);
		Extras->SetBoolField(TEXT("available"), bValue);
		Status->TryGetBoolField(TEXT("server_running"), bValue);
		Extras->SetBoolField(TEXT("running"), bValue);
		Extras->SetNumberField(TEXT("port"), Status->GetNumberField(TEXT("port")));
		Extras->SetNumberField(TEXT("configuredPort"), Status->GetNumberField(TEXT("configured_port")));
		Extras->SetStringField(TEXT("urlPath"), Status->GetStringField(TEXT("url_path")));
		Status->TryGetBoolField(TEXT("auto_start"), bValue);
		Extras->SetBoolField(TEXT("autoStart"), bValue);
		Extras->SetArrayField(TEXT("publishedTools"), Status->GetArrayField(TEXT("published_tools")));
		Status->TryGetBoolField(TEXT("port_conflict"), bValue);
		Extras->SetBoolField(TEXT("portConflict"), bValue);
		const FString Reason = Status->GetStringField(TEXT("reason"));
		if (!Reason.IsEmpty())
		{
			Extras->SetStringField(TEXT("reason"), Reason);
		}
		return Extras;
	}
}

class FNSAI_EpicMCPModule : public IModuleInterface
{
public:
	virtual void StartupModule() override
	{
		FNeoStackExtensionRegistrar& Registrar = FNeoStackExtensionRegistrar::Get();
		Registrar.RegisterExtension(BuildEpicMCPDescriptor());
		Registrar.RegisterLuaBinding(
			EpicMCPExtensionId,
			NSAIEpicMCP::LuaBindingName,
			TArray<FLuaFunctionDoc>(NSAIEpicMCPExtension::GetEpicMCPLuaDocs()),
			FLuaBindingFunc::CreateStatic(&NSAIEpicMCPExtension::BindEpicMCPLua));

		TSharedPtr<FEpicMCPBridgeTool> BridgeTool = MakeShared<FEpicMCPBridgeTool>();
		Registrar.RegisterTool(EpicMCPExtensionId, BridgeTool);
		RegisterBridgeToolWithMCPServer(*BridgeTool);

		// Never AddTool before FModelContextProtocolModule::StartupModule (it check()s an empty
		// list, Private/ModelContextProtocolModule.cpp:237-241). Epic's modules load in the Default
		// phase (ModelContextProtocol.uplugin:21-33) and this module is loaded by the integration
		// manager from the core module's PostEngineInit startup, so Epic's module is normally
		// present already. OnPostEngineInit is broadcast BEFORE the PostEngineInit-phase modules
		// load (LaunchEngineLoop.cpp:4835 vs :4863), so binding it from here would never fire;
		// once the engine is initialized we initialize immediately (Initialize() is idempotent
		// and logs "idle" when Epic's module is absent), and every epic_mcp action also
		// initializes lazily (EpicMCPActions::Run) so a late-loaded Epic module is still picked up.
		const bool bEngineReady = (GEngine && GEngine->IsInitialized()) || IsEngineStartupModuleLoadingComplete();
		if (bEngineReady || NSAIEpicMCP::GetEpicModule())
		{
			InitializePublisher();
		}
		else
		{
			// Genuinely early load (e.g. a project that lists this module in an earlier phase).
			PostEngineInitHandle = FCoreDelegates::GetOnPostEngineInit().AddRaw(this, &FNSAI_EpicMCPModule::InitializePublisher);
		}
	}

	virtual void ShutdownModule() override
	{
		if (PostEngineInitHandle.IsValid())
		{
			FCoreDelegates::GetOnPostEngineInit().Remove(PostEngineInitHandle);
			PostEngineInitHandle.Reset();
		}
		if (IsInGameThread())
		{
			NSAIEpicMCPConsumer::CancelAll();
		}
		FEpicMCPPublisher::Get().Shutdown();
		FMCPServer::Get().UnregisterTool(TEXT("epic_mcp"));
		FNeoStackExtensionRegistrar::Get().UnregisterAllForExtension(EpicMCPExtensionId);
	}

private:
	void InitializePublisher()
	{
		if (PostEngineInitHandle.IsValid())
		{
			FCoreDelegates::GetOnPostEngineInit().Remove(PostEngineInitHandle);
			PostEngineInitHandle.Reset();
		}
		FEpicMCPPublisher::Get().Initialize();
		if (FEpicMCPPublisher::Get().IsInitialized())
		{
			UE_LOG(LogNSAIEpicMCP, Log, TEXT("Epic MCP interop ready: %s"), *NSAIEpicMCP::GetStatusJsonString());
		}
		else
		{
			UE_LOG(LogNSAIEpicMCP, Log, TEXT("Epic MCP interop idle (ModelContextProtocol module not loaded yet); epic_mcp actions retry initialization on demand: %s"), *NSAIEpicMCP::GetStatusJsonString());
		}
	}

	FDelegateHandle PostEngineInitHandle;
};

IMPLEMENT_MODULE(FNSAI_EpicMCPModule, NSAI_EpicMCP_Integration)

#else

namespace NSAIEpicMCP
{
	static TSharedRef<FJsonObject> BuildUnavailableStatus()
	{
		TSharedRef<FJsonObject> Status = MakeShared<FJsonObject>();
		Status->SetBoolField(TEXT("ok"), true);
		Status->SetBoolField(TEXT("available"), false);
		Status->SetBoolField(TEXT("plugin_enabled"), false);
		Status->SetBoolField(TEXT("module_loaded"), false);
		Status->SetStringField(TEXT("engine_version"), FEngineVersion::Current().ToString(EVersionComponent::Patch));
		Status->SetStringField(TEXT("reason"), TEXT("Epic MCP interop needs UE 5.8+ with the experimental ModelContextProtocol plugin; this build compiled without it."));
		Status->SetBoolField(TEXT("server_running"), false);
		Status->SetNumberField(TEXT("port"), 0);
		Status->SetBoolField(TEXT("port_conflict"), false);
		Status->SetArrayField(TEXT("published_tools"), {});
		return Status;
	}

	TSharedPtr<FJsonObject> GetStatusJson()
	{
		return BuildUnavailableStatus();
	}

	FString GetStatusJsonString()
	{
		return SerializeCondensed(BuildUnavailableStatus());
	}

	TSharedPtr<FJsonObject> GetDiscoveryExtrasJson()
	{
		TSharedRef<FJsonObject> Extras = MakeShared<FJsonObject>();
		Extras->SetBoolField(TEXT("available"), false);
		Extras->SetBoolField(TEXT("running"), false);
		Extras->SetNumberField(TEXT("port"), 0);
		Extras->SetBoolField(TEXT("portConflict"), false);
		Extras->SetArrayField(TEXT("publishedTools"), {});
		Extras->SetStringField(TEXT("reason"), TEXT("Epic MCP interop is not compiled into this build (needs UE 5.8+ and the ModelContextProtocol plugin)."));
		return Extras;
	}
}

/**
 * Stub: keeps the epic_mcp MCP tool answering a structured "unsupported" result on 5.5-5.7 and
 * without the plugin. Registers through FNeoStackToolRegistry directly (what the registrar's
 * RegisterTool does internally, NeoStackExtensionRegistrar.cpp:91-101) so this branch never
 * includes the registrar header and its BlueprintGraph/UnrealEd include chain.
 */
class FNSAIEpicMCPIntegrationUnavailableModule : public IModuleInterface
{
public:
	virtual void StartupModule() override
	{
		TSharedPtr<FEpicMCPBridgeTool> BridgeTool = MakeShared<FEpicMCPBridgeTool>();
		FNeoStackToolRegistry::Get().RegisterOwned(EpicMCPExtensionId, BridgeTool);
		RegisterBridgeToolWithMCPServer(*BridgeTool);
	}

	virtual void ShutdownModule() override
	{
		FMCPServer::Get().UnregisterTool(TEXT("epic_mcp"));
		FNeoStackToolRegistry::Get().UnregisterAllForOwner(EpicMCPExtensionId);
	}
};

IMPLEMENT_MODULE(FNSAIEpicMCPIntegrationUnavailableModule, NSAI_EpicMCP_Integration)

#endif // WITH_NSAI_EPICMCP_INTEGRATION
