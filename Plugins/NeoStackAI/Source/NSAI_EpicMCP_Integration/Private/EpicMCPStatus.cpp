// Copyright 2026 Betide Studio. All Rights Reserved.

#ifndef WITH_NSAI_EPICMCP_INTEGRATION
#define WITH_NSAI_EPICMCP_INTEGRATION 0
#endif

#include "EpicMCPStatus.h"

#if WITH_NSAI_EPICMCP_INTEGRATION

#include "ACPSettings.h"
#include "EpicMCPCommon.h"
#include "EpicMCPPublisher.h"
#include "IModelContextProtocolModule.h"
#include "IModelContextProtocolTool.h"
#include "Interfaces/IPluginManager.h"
#include "MCPServer.h"
#include "ModelContextProtocolServer.h"
#include "ModelContextProtocolSettings.h"
#include "NSAIEpicMCPSettings.h"

namespace NSAIEpicMCPStatus
{
	const TArray<FString>& DocumentedKeys()
	{
		static const TArray<FString> Keys = {
			TEXT("ok"), TEXT("available"), TEXT("plugin_enabled"), TEXT("module_loaded"),
			TEXT("engine_version"), TEXT("reason"),
			TEXT("server_running"), TEXT("port"), TEXT("configured_port"), TEXT("url_path"),
			TEXT("auto_start"), TEXT("tool_search_enabled"), TEXT("tool_count"),
			TEXT("published_tools"), TEXT("publish_enabled"), TEXT("resource_provider_registered"),
			TEXT("neostack_port"), TEXT("neostack_running"), TEXT("port_conflict")
		};
		return Keys;
	}

	int32 ResolveEpicPort()
	{
		if (IModelContextProtocolModule* Module = NSAIEpicMCP::GetEpicModule())
		{
			if (FModelContextProtocolServer* Server = Module->GetServer())
			{
				if (Server->IsServerRunning())
				{
					return static_cast<int32>(Server->GetServerPort());
				}
			}
		}
		// Reads -ModelContextProtocolPort= first, then the setting
		// (ModelContextProtocolEngine/Private/ModelContextProtocolSettings.cpp:16-29).
		return static_cast<int32>(UE::ModelContextProtocol::GetServerPortNumber());
	}

	int32 ResolveNeoStackPort()
	{
		if (FMCPServer::Get().IsRunning())
		{
			return FMCPServer::Get().GetPort();
		}
		const UACPSettings* Settings = GetDefault<UACPSettings>();
		return Settings ? Settings->MCPServerPort : 9315;
	}

	TSharedRef<FJsonObject> BuildWithPorts(int32 EpicPort, int32 NeoStackPort)
	{
		TSharedRef<FJsonObject> Status = MakeShared<FJsonObject>();

		const TSharedPtr<IPlugin> Plugin = IPluginManager::Get().FindPlugin(TEXT("ModelContextProtocol"));
		const bool bPluginEnabled = Plugin.IsValid() && Plugin->IsEnabled();
		IModelContextProtocolModule* Module = NSAIEpicMCP::GetEpicModule();
		const bool bModuleLoaded = Module != nullptr;
		const bool bAvailable = bPluginEnabled && bModuleLoaded;

		Status->SetBoolField(TEXT("ok"), true);
		Status->SetBoolField(TEXT("available"), bAvailable);
		Status->SetBoolField(TEXT("plugin_enabled"), bPluginEnabled);
		Status->SetBoolField(TEXT("module_loaded"), bModuleLoaded);
		Status->SetStringField(TEXT("engine_version"), NSAIEpicMCP::EngineVersionString());
		Status->SetStringField(TEXT("reason"), bAvailable
			? FString()
			: (!bPluginEnabled
				? TEXT("The experimental ModelContextProtocol plugin is not enabled in this project.")
				: TEXT("The ModelContextProtocol module is not loaded yet.")));

		bool bServerRunning = false;
		int32 RunningPort = 0;
		int32 ToolCount = 0;
		if (Module)
		{
			if (FModelContextProtocolServer* Server = Module->GetServer())
			{
				// A null server is "not running", never "unavailable": the editor module creates it lazily.
				bServerRunning = Server->IsServerRunning();
				RunningPort = static_cast<int32>(Server->GetServerPort());
			}
			ToolCount = Module->GetTools().Num();
		}

		const UModelContextProtocolSettings* EpicSettings = GetDefault<UModelContextProtocolSettings>();
		Status->SetBoolField(TEXT("server_running"), bServerRunning);
		Status->SetNumberField(TEXT("port"), bServerRunning ? RunningPort : 0);
		Status->SetNumberField(TEXT("configured_port"), EpicPort);
		Status->SetStringField(TEXT("url_path"), EpicSettings ? EpicSettings->ServerUrlPath : FString(UE::ModelContextProtocol::DefaultServerUrlPath));
		Status->SetBoolField(TEXT("auto_start"), EpicSettings ? EpicSettings->bAutoStartServer : false);
		Status->SetBoolField(TEXT("tool_search_enabled"), EpicSettings ? EpicSettings->bEnableToolSearch : true);
		Status->SetNumberField(TEXT("tool_count"), ToolCount);

		TArray<TSharedPtr<FJsonValue>> PublishedNames;
		for (const FString& Name : FEpicMCPPublisher::Get().GetPublishedNames())
		{
			PublishedNames.Add(MakeShared<FJsonValueString>(Name));
		}
		Status->SetArrayField(TEXT("published_tools"), PublishedNames);
		Status->SetBoolField(TEXT("publish_enabled"), FEpicMCPPublisher::Get().IsPublishEnabled());
		Status->SetBoolField(TEXT("resource_provider_registered"), FEpicMCPPublisher::Get().IsSkillResourceProviderRegistered());

		Status->SetNumberField(TEXT("neostack_port"), NeoStackPort);
		Status->SetBoolField(TEXT("neostack_running"), FMCPServer::Get().IsRunning());
		// Both servers parse -ModelContextProtocolPort= (MCPLaunchConfig.cpp:17 and
		// ModelContextProtocolSettings.cpp:19). Equal ports mean Epic's /mcp routes silently fail
		// to bind (HttpRouter.cpp:44-46, ModelContextProtocolServer.cpp:433-443) or NeoStack
		// port-scans away. Latent until Epic's server actually starts.
		Status->SetBoolField(TEXT("port_conflict"), EpicPort > 0 && EpicPort == NeoStackPort);
		return Status;
	}

	TSharedRef<FJsonObject> Build()
	{
		return BuildWithPorts(ResolveEpicPort(), ResolveNeoStackPort());
	}
}

#endif // WITH_NSAI_EPICMCP_INTEGRATION
