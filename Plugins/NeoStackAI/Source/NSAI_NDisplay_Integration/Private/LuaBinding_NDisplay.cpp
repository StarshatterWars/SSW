#ifndef WITH_NSAI_NDISPLAY_INTEGRATION
#define WITH_NSAI_NDISPLAY_INTEGRATION 0
#endif
#if WITH_NSAI_NDISPLAY_INTEGRATION
// Copyright 2025-2026 Betide Studio. All Rights Reserved.

// Shared by the enabled and stub branches: FLuaFunctionDoc / FLuaSessionData / sol::state are used by both.
#include "Lua/LuaBindingRegistry.h"
#include <sol/sol.hpp>

#if !defined(NSAI_NDISPLAY_DISABLED) || !NSAI_NDISPLAY_DISABLED

#include "Lua/LuaPropertyTable.h"
#include "Lua/LuaStr.h"
#include "Tools/NeoStackToolUtils.h"

#include "Modules/ModuleManager.h"
#include "DisplayClusterRootActor.h"
#include "DisplayClusterConfigurationTypes.h"
#include "DisplayClusterConfigurationTypes_Base.h"
#include "DisplayClusterConfigurationTypes_Viewport.h"
#include "DisplayClusterConfigurationTypes_ICVFX.h"
#include "ClusterConfiguration/DisplayClusterConfiguratorClusterUtils.h"
#include "Components/DisplayClusterICVFXCameraComponent.h"
#include "IDisplayClusterConfiguration.h"
#include "EngineUtils.h"
#include "Engine/World.h"
#include "Editor.h"
#include "ScopedTransaction.h"
#include "Misc/Paths.h"

// ─── Documentation ───

static TArray<FLuaFunctionDoc> NDisplayDocs = {
	{ TEXT("ndisplay_get_config(actor_label?)"), TEXT("Get nDisplay configuration data — returns node_count, primary_address, primary_node, custom_parameters, render_frame, stage_settings, network, diagnostics, info, booleans"), TEXT("table or nil") },
	{ TEXT("ndisplay_list_nodes(actor_label?)"), TEXT("List cluster nodes — each: id, host, is_primary, is_fullscreen, sound_enabled, headless, graphics_adapter, texture_share, window_{x,y,w,h}, viewport_count"), TEXT("table[]") },
	{ TEXT("ndisplay_list_viewports(node_id, actor_label?)"), TEXT("List viewports — each: id, enabled, region_{x,y,w,h}, gpu_index, camera, overlap_order, buffer_ratio, cross_gpu_transfer, projection_type, icvfx_enabled, icvfx_inner_frustum"), TEXT("table[]") },
	{ TEXT("ndisplay_add_node(params)"), TEXT("Add cluster node — params: name, host, window_{x,y,w,h}, fullscreen, sound_enabled, actor_label"), TEXT("string or nil") },
	{ TEXT("ndisplay_remove_node(node_id, actor_label?)"), TEXT("Remove a cluster node"), TEXT("true or nil") },
	{ TEXT("ndisplay_rename_node(node_id, new_name, actor_label?)"), TEXT("Rename a cluster node"), TEXT("true or nil") },
	{ TEXT("ndisplay_set_primary_node(node_id, actor_label?)"), TEXT("Set the specified node as the primary cluster node"), TEXT("true or nil") },
	{ TEXT("ndisplay_configure_node(node_id, params, actor_label?)"), TEXT("Configure node — flat: host, fullscreen, sound_enabled, headless, graphics_adapter, texture_share, window_{x,y,w,h}; nested: output_remap, media_settings, preview_image"), TEXT("true or nil") },
	{ TEXT("ndisplay_add_viewport(params)"), TEXT("Add a viewport — params: node_id, name, x, y, w, h, gpu_index, camera, actor_label"), TEXT("string or nil") },
	{ TEXT("ndisplay_remove_viewport(node_id, viewport_id, actor_label?)"), TEXT("Remove a viewport"), TEXT("true or nil") },
	{ TEXT("ndisplay_rename_viewport(node_id, viewport_id, new_name, actor_label?)"), TEXT("Rename a viewport"), TEXT("true or nil") },
	{ TEXT("ndisplay_configure_viewport(node_id, viewport_id, params, actor_label?)"), TEXT("Configure viewport — flat: enabled, x, y, w, h, gpu_index, camera, overlap_order, buffer_ratio, cross_gpu_transfer, icvfx_enabled, icvfx_inner_frustum, display_device, allow_preview_frustum; nested: projection_policy={type,parameters}, projection_type, projection_parameters, render_settings, viewport_remap, icvfx"), TEXT("true or nil") },
	{ TEXT("ndisplay_get_projection_policy(node_id, viewport_id, actor_label?)"), TEXT("Get projection policy — returns {type, parameters, is_custom}"), TEXT("table or nil") },
	{ TEXT("ndisplay_get_custom_params(actor_label?)"), TEXT("Get all custom key=value parameters"), TEXT("table or nil") },
	{ TEXT("ndisplay_set_custom_params(params, actor_label?)"), TEXT("Set custom parameters — params: key=value pairs, clear_existing (optional bool), actor_label"), TEXT("true or nil") },
	{ TEXT("ndisplay_configure_render_frame(params, actor_label?)"), TEXT("Configure render frame — params: rtt_multiplier, inner_rtt_multiplier, outer_rtt_multiplier, screen_pct_multiplier, inner_screen_pct_multiplier, outer_screen_pct_multiplier, warp_blend, actor_label"), TEXT("true or nil") },
	{ TEXT("ndisplay_assign_postprocess(params)"), TEXT("Assign/update a postprocess — params: node_id, postprocess_id, type, parameters (string=>string), order, actor_label"), TEXT("true or nil") },
	{ TEXT("ndisplay_get_postprocess(node_id, postprocess_id, actor_label?)"), TEXT("Get stored postprocess — returns {type, order, parameters}"), TEXT("table or nil") },
	{ TEXT("ndisplay_list_postprocesses(node_id, actor_label?)"), TEXT("List postprocesses on a node — each: {id, type, order, parameters}"), TEXT("table[] or nil") },
	{ TEXT("ndisplay_remove_postprocess(node_id, postprocess_id, actor_label?)"), TEXT("Remove a postprocess"), TEXT("true or nil") },
	{ TEXT("ndisplay_get_referenced_mesh_names(actor_label?, node_id?, viewport_id?)"), TEXT("List mesh names referenced by mesh-projection viewports; scope via optional node_id / viewport_id"), TEXT("string[] or nil") },
	{ TEXT("ndisplay_get_stage_settings(actor_label?)"), TEXT("Read StageSettings (ICVFX) as a nested table — see DisplayClusterConfigurationTypes_ICVFX.h::FDisplayClusterConfigurationICVFX_StageSettings for field names"), TEXT("table or nil") },
	{ TEXT("ndisplay_configure_stage_settings(params, actor_label?)"), TEXT("Write StageSettings (ICVFX) — keys match engine UPROPERTY names: bEnableInnerFrustums, Lightcard, GlobalChromakey, ViewportOCIO, PerViewportColorGrading, HideList, OuterViewportHideList, DefaultFrameSize, etc."), TEXT("true or nil") },
	{ TEXT("ndisplay_get_camera_settings(camera_name, actor_label?)"), TEXT("Read ICVFX CameraSettings from a UDisplayClusterICVFXCameraComponent — nested table with engine UPROPERTY names"), TEXT("table or nil") },
	{ TEXT("ndisplay_configure_camera_settings(camera_name, params, actor_label?)"), TEXT("Write ICVFX CameraSettings — keys match engine UPROPERTY names: bEnable, BufferRatio, CustomFrustum, SoftEdge, Border, CameraMotionBlur, CameraDepthOfField, RenderSettings, Chromakey, CameraOCIO, AllNodesColorGrading, PerNodeColorGrading, CameraHideList, HiddenICVFXViewports"), TEXT("true or nil") },
	{ TEXT("ndisplay_get_cluster_settings(actor_label?)"), TEXT("Read Cluster settings as lowercase Lua keys: primary_node, sync, network, failover (engine fields PrimaryNode, Sync, Network, Failover)"), TEXT("table or nil") },
	{ TEXT("ndisplay_configure_cluster_settings(params, actor_label?)"), TEXT("Write Cluster settings — accepts lowercase Lua keys or engine UPROPERTY aliases: primary_node/PrimaryNode, sync/Sync, network/Network, failover/Failover"), TEXT("true or nil") },
	{ TEXT("ndisplay_save_config(file_path, actor_label?)"), TEXT("Save configuration JSON — path must be under the project or Saved directory"), TEXT("true or nil") },
	{ TEXT("ndisplay_load_config(file_path)"), TEXT("Load configuration JSON — path must be under the project or Saved directory. Returns the JSON body as a string"), TEXT("string or nil") },
};

// ─── Helpers ───

// Convert and compare against allowed roots. `InPath` may be relative (to CWD/project)
// or absolute; we normalize both sides via ConvertRelativePathToFull to get stable
// comparisons on Windows (drive-letter case, forward/backward slashes).
static bool IsSafeNDisplayPath(const FString& InPath, FString& OutFullPath)
{
	FString Full = FPaths::ConvertRelativePathToFull(InPath);
	FPaths::NormalizeFilename(Full);

	const FString ProjectDir = FPaths::ConvertRelativePathToFull(FPaths::ProjectDir());
	const FString SavedDir = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir());

	// StartsWith is case-insensitive by default on FString — matches Windows semantics.
	if (Full.StartsWith(ProjectDir) || Full.StartsWith(SavedDir))
	{
		OutFullPath = Full;
		return true;
	}
	return false;
}

// Locate the nDisplay root actor in the editor world. Returns nullptr if none matches.
// ActorLabel empty = first root actor with config data; otherwise exact label match.
static AActor* FindNDisplayActor(const FString& ActorLabel)
{
	UWorld* World = GEditor ? GEditor->GetEditorWorldContext().World() : nullptr;
	if (!World) return nullptr;

	for (TActorIterator<ADisplayClusterRootActor> It(World); It; ++It)
	{
		ADisplayClusterRootActor* RootActor = *It;
		if (!RootActor || (!ActorLabel.IsEmpty() && RootActor->GetActorLabel() != ActorLabel))
			continue;

		if (RootActor->GetConfigData())
			return RootActor;
	}
	return nullptr;
}

static UDisplayClusterConfigurationData* FindNDisplayConfig(FLuaSessionData& Session, const std::string& ActorLabel = "")
{
	UWorld* World = GEditor ? GEditor->GetEditorWorldContext().World() : nullptr;
	if (!World) return nullptr;

	FString FilterLabel = ActorLabel.empty() ? FString() : NeoLuaStr::ToFString(ActorLabel);

	for (TActorIterator<ADisplayClusterRootActor> It(World); It; ++It)
	{
		ADisplayClusterRootActor* RootActor = *It;
		if (!RootActor || (!FilterLabel.IsEmpty() && RootActor->GetActorLabel() != FilterLabel))
			continue;

		if (UDisplayClusterConfigurationData* Config = RootActor->GetConfigData())
			return Config;
	}

	return nullptr;
}

static void NDisplay_PopulatePrimaryNode(sol::table& Result, UDisplayClusterConfigurationData* Config)
{
#if ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 6
	UDisplayClusterConfigurationClusterNode* Primary = Config->GetPrimaryNode();
	if (Primary)
	{
		Result["primary_node"] = std::string(TCHAR_TO_UTF8(*UE::DisplayClusterConfiguratorClusterUtils::GetClusterNodeName(Primary)));
	}
#endif
}

static UDisplayClusterConfigurationClusterNode* NDisplay_GetPrimaryNode(UDisplayClusterConfigurationData* Config)
{
#if ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 6
	return Config->GetPrimaryNode();
#else
	return nullptr;
#endif
}

// Build a comma-separated list of node ids for recovery hints in FAIL messages.
static FString NDisplay_JoinNodeIds(UDisplayClusterConfigurationData* Config, int32 MaxN = 8)
{
	if (!Config || !Config->Cluster) return FString();
	TArray<FString> Ids;
	for (const auto& Pair : Config->Cluster->Nodes)
	{
		Ids.Add(Pair.Key);
		if (Ids.Num() >= MaxN) break;
	}
	return FString::Join(Ids, TEXT(", "));
}

static FString NDisplay_JoinViewportIds(UDisplayClusterConfigurationClusterNode* Node, int32 MaxN = 8)
{
	if (!Node) return FString();
	TArray<FString> Ids;
	for (const auto& Pair : Node->Viewports)
	{
		Ids.Add(Pair.Key);
		if (Ids.Num() >= MaxN) break;
	}
	return FString::Join(Ids, TEXT(", "));
}

// Convert a TMap<FString,FString> to a sol::table.
static sol::table NDisplay_MapToTable(const TMap<FString, FString>& Map, sol::state_view Lua)
{
	sol::table T = Lua.create_table();
	for (const auto& Pair : Map)
	{
		T[std::string(TCHAR_TO_UTF8(*Pair.Key))] = std::string(TCHAR_TO_UTF8(*Pair.Value));
	}
	return T;
}

// Read a Lua string=>string sub-table into a TMap.
static void NDisplay_TableToStringMap(const sol::table& Src, TMap<FString, FString>& OutMap)
{
	for (const auto& Pair : Src)
	{
		if (Pair.first.is<std::string>() && Pair.second.is<std::string>())
		{
			OutMap.Add(
				NeoLuaStr::ToFString(Pair.first.as<std::string>()),
				NeoLuaStr::ToFString(Pair.second.as<std::string>()));
		}
	}
}

static sol::optional<sol::table> NDisplay_GetAliasedSubTable(const sol::table& Params, const char* LowerKey, const char* EngineKey)
{
	if (auto T = Params.get<sol::optional<sol::table>>(LowerKey))
	{
		return T;
	}
	return Params.get<sol::optional<sol::table>>(EngineKey);
}

// ApplyTableToStruct wrapper that swallows warnings, logs on outright failure.
static bool NDisplay_ApplyStructTable(UStruct* Def, void* Mem, UObject* Owner,
	const sol::table& Params, FLuaSessionData& Session, const FString& Context)
{
	FString Error;
	TArray<FString> Warnings;
	bool bOk = NeoLuaProperty::ApplyTableToStruct(Def, Mem, Owner, Params, Error, &Warnings);
	for (const FString& W : Warnings)
	{
		Session.Log(FString::Printf(TEXT("[WARN] %s -> %s"), *Context, *W));
	}
	if (!bOk && !Error.IsEmpty())
	{
		Session.Log(FString::Printf(TEXT("[FAIL] %s -> %s"), *Context, *Error));
	}
	return bOk;
}

static sol::table NDisplay_ReadPrimaryNodeAsTable(const FDisplayClusterConfigurationPrimaryNode& PrimaryNode, sol::state_view Lua)
{
	sol::table Result = Lua.create_table();
	Result["Id"] = std::string(TCHAR_TO_UTF8(*PrimaryNode.Id));
	Result["Ports"] = NeoLuaProperty::ReadStructAsTable(
		FDisplayClusterConfigurationPrimaryNodePorts::StaticStruct(),
		&PrimaryNode.Ports, Lua);
	return Result;
}

static bool NDisplay_ApplyPrimaryNodeTable(FDisplayClusterConfigurationPrimaryNode& PrimaryNode,
	UObject* Owner, const sol::table& Params, FLuaSessionData& Session, const FString& Context)
{
	bool bAny = false;

	if (auto Id = Params.get<sol::optional<std::string>>("Id"))
	{
		PrimaryNode.Id = NeoLuaStr::ToFString(*Id);
		bAny = true;
	}

	if (auto Ports = Params.get<sol::optional<sol::table>>("Ports"))
	{
		bAny = NDisplay_ApplyStructTable(
			FDisplayClusterConfigurationPrimaryNodePorts::StaticStruct(),
			&PrimaryNode.Ports, Owner, *Ports, Session,
			Context + TEXT(".Ports")) || bAny;
	}

	return bAny;
}

// ApplyTable wrapper for UObject targets (drops warnings for unknown keys — useful
// when Lua tables mix short aliases with engine UPROPERTY names).
static bool NDisplay_ApplyUObjectTable(UObject* Target, const sol::table& Params,
	FLuaSessionData& Session, const FString& Context)
{
	FString Error;
	TArray<FString> Warnings;
	bool bOk = NeoLuaProperty::ApplyTable(Target, Params, Error, &Warnings);
	// Warnings are silenced here — alias keys (e.g. "fullscreen" for bIsFullscreen)
	// would otherwise flood the log.
	if (!bOk && !Error.IsEmpty())
	{
		Session.Log(FString::Printf(TEXT("[FAIL] %s -> %s"), *Context, *Error));
	}
	return bOk;
}

// Find an ICVFX camera component by name on the nDisplay root actor.
static UDisplayClusterICVFXCameraComponent* FindICVFXCamera(AActor* Actor, const FString& CameraName)
{
	if (!Actor) return nullptr;
	TArray<UDisplayClusterICVFXCameraComponent*> Comps;
	Actor->GetComponents<UDisplayClusterICVFXCameraComponent>(Comps);
	for (UDisplayClusterICVFXCameraComponent* C : Comps)
	{
		if (!C) continue;
		if (CameraName.IsEmpty()) return C; // first match
		if (C->GetName() == CameraName) return C;
		// also match display name / camera unique id
		if (C->GetCameraUniqueId() == CameraName) return C;
	}
	return nullptr;
}

static FString NDisplay_JoinCameraNames(AActor* Actor, int32 MaxN = 8)
{
	if (!Actor) return FString();
	TArray<UDisplayClusterICVFXCameraComponent*> Comps;
	Actor->GetComponents<UDisplayClusterICVFXCameraComponent>(Comps);
	TArray<FString> Names;
	for (UDisplayClusterICVFXCameraComponent* C : Comps)
	{
		if (!C) continue;
		Names.Add(C->GetName());
		if (Names.Num() >= MaxN) break;
	}
	return FString::Join(Names, TEXT(", "));
}

// ─── Binding ───

static void BindNDisplay(sol::state& Lua, FLuaSessionData& Session)
{
	// ---- ndisplay_get_config(actor_label?) ----
	Lua.set_function("ndisplay_get_config", [&Session](sol::optional<std::string> ActorLabel, sol::this_state S) -> sol::object
	{
		sol::state_view Lua(S);
		std::string Label = ActorLabel.value_or("");

		UDisplayClusterConfigurationData* Config = FindNDisplayConfig(Session, Label);
		if (!Config || !Config->Cluster)
		{
			Session.Log(FString::Printf(TEXT("[FAIL] ndisplay_get_config(actor_label='%s') -> no nDisplay configuration found. Try passing the nDisplay root-actor label or add a DisplayClusterRootActor to the current editor world."),
				*NeoLuaStr::ToFString(Label)));
			return sol::lua_nil;
		}

		sol::table Result = Lua.create_table();
		Result["node_count"] = Config->GetNumberOfClusterNodes();
		Result["primary_address"] = std::string(TCHAR_TO_UTF8(*Config->GetPrimaryNodeAddress()));

		NDisplay_PopulatePrimaryNode(Result, Config);

		Result["follow_local_player_camera"] = Config->bFollowLocalPlayerCamera;
		Result["exit_on_esc"] = Config->bExitOnEsc;
		Result["override_viewports_from_external"] = Config->bOverrideViewportsFromExternalConfig;
		Result["override_transforms_from_external"] = Config->bOverrideTransformsFromExternalConfig;

		// Info
		sol::table InfoT = Lua.create_table();
		InfoT["description"] = std::string(TCHAR_TO_UTF8(*Config->Info.Description));
		InfoT["version"] = std::string(TCHAR_TO_UTF8(*Config->Info.Version));
		Result["info"] = InfoT;
		// Back-compat flat keys
		Result["description"] = std::string(TCHAR_TO_UTF8(*Config->Info.Description));
		Result["version"] = std::string(TCHAR_TO_UTF8(*Config->Info.Version));

		// Custom parameters
		if (Config->CustomParameters.Num() > 0)
		{
			Result["custom_parameters"] = NDisplay_MapToTable(Config->CustomParameters, Lua);
		}

		// Render frame — full struct readout
		Result["render_frame"] = NeoLuaProperty::ReadStructAsTable(
			FDisplayClusterConfigurationRenderFrame::StaticStruct(),
			&Config->RenderFrameSettings, Lua);

		// Network — flat shape via ReadStructAsTable
		if (Config->Cluster)
		{
			Result["network"] = NeoLuaProperty::ReadStructAsTable(
				FDisplayClusterConfigurationNetworkSettings::StaticStruct(),
				&Config->Cluster->Network, Lua);
		}

		// Stage settings (ICVFX) — full struct readout
		Result["stage_settings"] = NeoLuaProperty::ReadStructAsTable(
			FDisplayClusterConfigurationICVFX_StageSettings::StaticStruct(),
			&Config->StageSettings, Lua);

		// Diagnostics
		Result["diagnostics"] = NeoLuaProperty::ReadStructAsTable(
			FDisplayClusterConfigurationDiagnostics::StaticStruct(),
			&Config->Diagnostics, Lua);

		Session.Log(FString::Printf(TEXT("[OK] ndisplay_get_config -> %d nodes"), Config->GetNumberOfClusterNodes()));
		return sol::make_object(Lua, Result);
	});

	// ---- ndisplay_list_nodes(actor_label?) ----
	Lua.set_function("ndisplay_list_nodes", [&Session](sol::optional<std::string> ActorLabel, sol::this_state S) -> sol::object
	{
		sol::state_view Lua(S);
		std::string Label = ActorLabel.value_or("");
		UDisplayClusterConfigurationData* Config = FindNDisplayConfig(Session, Label);
		if (!Config || !Config->Cluster)
		{
			Session.Log(FString::Printf(TEXT("[FAIL] ndisplay_list_nodes(actor_label='%s') -> no nDisplay configuration found. Try passing the nDisplay root-actor label or add a DisplayClusterRootActor."),
				*NeoLuaStr::ToFString(Label)));
			return sol::lua_nil;
		}

		UDisplayClusterConfigurationClusterNode* PrimaryNode = NDisplay_GetPrimaryNode(Config);

		sol::table Result = Lua.create_table();
		int32 Idx = 1;
		for (const auto& Pair : Config->Cluster->Nodes)
		{
			UDisplayClusterConfigurationClusterNode* Node = Pair.Value;
			if (!Node) continue;

			sol::table Entry = Lua.create_table();
			Entry["id"] = std::string(TCHAR_TO_UTF8(*Pair.Key));
			Entry["host"] = std::string(TCHAR_TO_UTF8(*Node->Host));
			Entry["is_primary"] = (Node == PrimaryNode);
			Entry["is_fullscreen"] = Node->bIsFullscreen;
			Entry["sound_enabled"] = Node->bIsSoundEnabled;
			Entry["headless"] = Node->bRenderHeadless;
			Entry["graphics_adapter"] = Node->GraphicsAdapter;
			Entry["texture_share"] = Node->bEnableTextureShare;

			Entry["window_x"] = Node->WindowRect.X;
			Entry["window_y"] = Node->WindowRect.Y;
			Entry["window_w"] = Node->WindowRect.W;
			Entry["window_h"] = Node->WindowRect.H;

			TArray<FString> ViewportIds;
			Node->GetViewportIds(ViewportIds);
			Entry["viewport_count"] = ViewportIds.Num();

			Result[Idx++] = Entry;
		}

		Session.Log(FString::Printf(TEXT("[OK] ndisplay_list_nodes -> %d nodes"), Idx - 1));
		return sol::make_object(Lua, Result);
	});

	// ---- ndisplay_list_viewports(node_id, actor_label?) ----
	Lua.set_function("ndisplay_list_viewports", [&Session](const std::string& NodeId, sol::optional<std::string> ActorLabel, sol::this_state S) -> sol::object
	{
		sol::state_view Lua(S);
		std::string Label = ActorLabel.value_or("");
		UDisplayClusterConfigurationData* Config = FindNDisplayConfig(Session, Label);
		if (!Config || !Config->Cluster)
		{
			Session.Log(FString::Printf(TEXT("[FAIL] ndisplay_list_viewports(node_id='%s', actor_label='%s') -> no nDisplay configuration found. Try passing a valid actor_label."),
				*NeoLuaStr::ToFString(NodeId), *NeoLuaStr::ToFString(Label)));
			return sol::lua_nil;
		}

		FString FNodeId = NeoLuaStr::ToFString(NodeId);
		UDisplayClusterConfigurationClusterNode* Node = Config->Cluster->GetNode(FNodeId);
		if (!Node)
		{
			Session.Log(FString::Printf(TEXT("[FAIL] ndisplay_list_viewports(node_id='%s') -> node not found. Try ndisplay_list_nodes(actor_label) — available: [%s]."),
				*FNodeId, *NDisplay_JoinNodeIds(Config)));
			return sol::lua_nil;
		}

		sol::table Result = Lua.create_table();
		int32 Idx = 1;
		for (const auto& Pair : Node->Viewports)
		{
			UDisplayClusterConfigurationViewport* VP = Pair.Value;
			if (!VP) continue;

			sol::table Entry = Lua.create_table();
			Entry["id"] = std::string(TCHAR_TO_UTF8(*Pair.Key));
			Entry["enabled"] = VP->bAllowRendering;
			Entry["region_x"] = VP->Region.X;
			Entry["region_y"] = VP->Region.Y;
			Entry["region_w"] = VP->Region.W;
			Entry["region_h"] = VP->Region.H;
			Entry["gpu_index"] = VP->GPUIndex;
			Entry["camera"] = std::string(TCHAR_TO_UTF8(*VP->Camera));
			Entry["overlap_order"] = VP->OverlapOrder;
			Entry["buffer_ratio"] = VP->RenderSettings.BufferRatio;
			Entry["cross_gpu_transfer"] = VP->RenderSettings.bEnableCrossGPUTransfer;
			Entry["projection_type"] = std::string(TCHAR_TO_UTF8(*VP->ProjectionPolicy.Type));
			Entry["icvfx_enabled"] = VP->ICVFX.bAllowICVFX;
			Entry["icvfx_inner_frustum"] = VP->ICVFX.bAllowInnerFrustum;
			Entry["display_device"] = std::string(TCHAR_TO_UTF8(*VP->DisplayDeviceName));
			Entry["allow_preview_frustum"] = VP->bAllowPreviewFrustumRendering;

			Result[Idx++] = Entry;
		}

		Session.Log(FString::Printf(TEXT("[OK] ndisplay_list_viewports -> %d viewports on node %s"), Idx - 1, *FNodeId));
		return sol::make_object(Lua, Result);
	});

	// ---- ndisplay_add_node(params) ----
	Lua.set_function("ndisplay_add_node", [&Session](sol::table Params, sol::this_state S) -> sol::object
	{
		sol::state_view Lua(S);
		std::string Name = Params.get_or<std::string>("name", "NewNode");
		std::string Host = Params.get_or<std::string>("host", "127.0.0.1");
		std::string Label = Params.get_or<std::string>("actor_label", "");

		UDisplayClusterConfigurationData* Config = FindNDisplayConfig(Session, Label);
		if (!Config || !Config->Cluster)
		{
			Session.Log(FString::Printf(TEXT("[FAIL] ndisplay_add_node(name='%s', actor_label='%s') -> no nDisplay configuration found. Try passing a valid actor_label."),
				*NeoLuaStr::ToFString(Name), *NeoLuaStr::ToFString(Label)));
			return sol::lua_nil;
		}

		FScopedTransaction Transaction(FText::FromString(TEXT("nDisplay: Add Cluster Node")));

		UDisplayClusterConfigurationClusterNode* NewNode = NewObject<UDisplayClusterConfigurationClusterNode>(Config->Cluster);
		NewNode->Host = NeoLuaStr::ToFString(Host);
		NewNode->WindowRect.X = Params.get_or("window_x", 0);
		NewNode->WindowRect.Y = Params.get_or("window_y", 0);
		NewNode->WindowRect.W = Params.get_or("window_w", 1920);
		NewNode->WindowRect.H = Params.get_or("window_h", 1080);
		NewNode->bIsFullscreen = Params.get_or("fullscreen", false);
		NewNode->bIsSoundEnabled = Params.get_or("sound_enabled", false);

		FString NodeName = NeoLuaStr::ToFString(Name);
		UDisplayClusterConfigurationClusterNode* Added = UE::DisplayClusterConfiguratorClusterUtils::AddClusterNodeToCluster(
			NewNode, Config->Cluster, NodeName);

		if (!Added)
		{
			Session.Log(FString::Printf(TEXT("[FAIL] ndisplay_add_node(name='%s') -> engine rejected the node. Try a non-empty unique name and valid host address."),
				*NodeName));
			return sol::lua_nil;
		}

		Config->MarkPackageDirty();

		FString ActualName = UE::DisplayClusterConfiguratorClusterUtils::GetClusterNodeName(Added);
		Session.Log(FString::Printf(TEXT("[OK] ndisplay_add_node -> added node '%s' at %s"), *ActualName, *Added->Host));
		return sol::make_object(Lua, std::string(TCHAR_TO_UTF8(*ActualName)));
	});

	// ---- ndisplay_remove_node(node_id, actor_label?) ----
	Lua.set_function("ndisplay_remove_node", [&Session](const std::string& NodeId, sol::optional<std::string> ActorLabel, sol::this_state S) -> sol::object
	{
		sol::state_view Lua(S);
		UDisplayClusterConfigurationData* Config = FindNDisplayConfig(Session, ActorLabel.value_or(""));
		if (!Config || !Config->Cluster)
		{
			Session.Log(FString::Printf(TEXT("[FAIL] ndisplay_remove_node(node_id='%s') -> no nDisplay configuration found. Try passing a valid actor_label."),
				*NeoLuaStr::ToFString(NodeId)));
			return sol::lua_nil;
		}

		FString FNodeId = NeoLuaStr::ToFString(NodeId);
		UDisplayClusterConfigurationClusterNode* Node = Config->Cluster->GetNode(FNodeId);
		if (!Node)
		{
			Session.Log(FString::Printf(TEXT("[FAIL] ndisplay_remove_node(node_id='%s') -> node not found. Try ndisplay_list_nodes(actor_label) — available: [%s]."),
				*FNodeId, *NDisplay_JoinNodeIds(Config)));
			return sol::lua_nil;
		}

		FScopedTransaction Transaction(FText::FromString(TEXT("nDisplay: Remove Cluster Node")));

		bool bRemoved = UE::DisplayClusterConfiguratorClusterUtils::RemoveClusterNodeFromCluster(Node);
		if (!bRemoved)
		{
			Session.Log(FString::Printf(TEXT("[FAIL] ndisplay_remove_node(node_id='%s') -> engine refused to remove. Try clearing primary assignment or viewports first."),
				*FNodeId));
			return sol::lua_nil;
		}

		Session.Log(FString::Printf(TEXT("[OK] ndisplay_remove_node -> removed '%s'"), *FNodeId));
		return sol::make_object(Lua, true);
	});

	// ---- ndisplay_rename_node(node_id, new_name, actor_label?) ----
	Lua.set_function("ndisplay_rename_node", [&Session](const std::string& NodeId, const std::string& NewName, sol::optional<std::string> ActorLabel, sol::this_state S) -> sol::object
	{
		sol::state_view Lua(S);
		UDisplayClusterConfigurationData* Config = FindNDisplayConfig(Session, ActorLabel.value_or(""));
		if (!Config || !Config->Cluster)
		{
			Session.Log(FString::Printf(TEXT("[FAIL] ndisplay_rename_node(node_id='%s') -> no nDisplay configuration found. Try passing a valid actor_label."),
				*NeoLuaStr::ToFString(NodeId)));
			return sol::lua_nil;
		}

		FString FNodeId = NeoLuaStr::ToFString(NodeId);
		UDisplayClusterConfigurationClusterNode* Node = Config->Cluster->GetNode(FNodeId);
		if (!Node)
		{
			Session.Log(FString::Printf(TEXT("[FAIL] ndisplay_rename_node(node_id='%s') -> node not found. Try ndisplay_list_nodes(actor_label) — available: [%s]."),
				*FNodeId, *NDisplay_JoinNodeIds(Config)));
			return sol::lua_nil;
		}

		FScopedTransaction Transaction(FText::FromString(TEXT("nDisplay: Rename Cluster Node")));

		FString FNewName = NeoLuaStr::ToFString(NewName);
		bool bRenamed = UE::DisplayClusterConfiguratorClusterUtils::RenameClusterNode(Node, FNewName);
		if (!bRenamed)
		{
			Session.Log(FString::Printf(TEXT("[FAIL] ndisplay_rename_node('%s' -> '%s') -> engine refused. Try a non-empty new_name not already in use."),
				*FNodeId, *FNewName));
			return sol::lua_nil;
		}

		Session.Log(FString::Printf(TEXT("[OK] ndisplay_rename_node -> renamed '%s' to '%s'"), *FNodeId, *FNewName));
		return sol::make_object(Lua, true);
	});

	// ---- ndisplay_set_primary_node(node_id, actor_label?) ----
	Lua.set_function("ndisplay_set_primary_node", [&Session](const std::string& NodeId, sol::optional<std::string> ActorLabel, sol::this_state S) -> sol::object
	{
		sol::state_view Lua(S);
		UDisplayClusterConfigurationData* Config = FindNDisplayConfig(Session, ActorLabel.value_or(""));
		if (!Config || !Config->Cluster)
		{
			Session.Log(FString::Printf(TEXT("[FAIL] ndisplay_set_primary_node(node_id='%s') -> no nDisplay configuration found. Try passing a valid actor_label."),
				*NeoLuaStr::ToFString(NodeId)));
			return sol::lua_nil;
		}

		FString FNodeId = NeoLuaStr::ToFString(NodeId);
		UDisplayClusterConfigurationClusterNode* Node = Config->Cluster->GetNode(FNodeId);
		if (!Node)
		{
			Session.Log(FString::Printf(TEXT("[FAIL] ndisplay_set_primary_node(node_id='%s') -> node not found. Try ndisplay_list_nodes(actor_label) — available: [%s]."),
				*FNodeId, *NDisplay_JoinNodeIds(Config)));
			return sol::lua_nil;
		}

		FScopedTransaction Transaction(FText::FromString(TEXT("nDisplay: Set Primary Node")));

		bool bSet = UE::DisplayClusterConfiguratorClusterUtils::SetClusterNodeAsPrimary(Node);
		if (!bSet)
		{
			Session.Log(FString::Printf(TEXT("[FAIL] ndisplay_set_primary_node(node_id='%s') -> engine refused. Node may need a valid host address first."),
				*FNodeId));
			return sol::lua_nil;
		}

		Session.Log(FString::Printf(TEXT("[OK] ndisplay_set_primary_node -> '%s' is now primary"), *FNodeId));
		return sol::make_object(Lua, true);
	});

	// ---- ndisplay_configure_node(node_id, params, actor_label?) ----
	Lua.set_function("ndisplay_configure_node", [&Session](const std::string& NodeId, sol::table Params, sol::optional<std::string> ActorLabel, sol::this_state S) -> sol::object
	{
		sol::state_view Lua(S);
		UDisplayClusterConfigurationData* Config = FindNDisplayConfig(Session, ActorLabel.value_or(""));
		if (!Config || !Config->Cluster)
		{
			Session.Log(FString::Printf(TEXT("[FAIL] ndisplay_configure_node(node_id='%s') -> no nDisplay configuration found. Try passing a valid actor_label."),
				*NeoLuaStr::ToFString(NodeId)));
			return sol::lua_nil;
		}

		FString FNodeId = NeoLuaStr::ToFString(NodeId);
		UDisplayClusterConfigurationClusterNode* Node = Config->Cluster->GetNode(FNodeId);
		if (!Node)
		{
			Session.Log(FString::Printf(TEXT("[FAIL] ndisplay_configure_node(node_id='%s') -> node not found. Try ndisplay_list_nodes(actor_label) — available: [%s]."),
				*FNodeId, *NDisplay_JoinNodeIds(Config)));
			return sol::lua_nil;
		}

		FScopedTransaction Transaction(FText::FromString(TEXT("nDisplay: Configure Cluster Node")));
		Node->Modify();

		// Flat aliases (stable Lua API).
		if (auto V = Params.get<sol::optional<std::string>>("host"))
			Node->Host = NeoLuaStr::ToFString(*V);
		if (auto V = Params.get<sol::optional<bool>>("fullscreen"))
			Node->bIsFullscreen = *V;
		if (auto V = Params.get<sol::optional<bool>>("sound_enabled"))
			Node->bIsSoundEnabled = *V;
		if (auto V = Params.get<sol::optional<bool>>("headless"))
			Node->bRenderHeadless = *V;
		if (auto V = Params.get<sol::optional<int>>("graphics_adapter"))
			Node->GraphicsAdapter = *V;
		if (auto V = Params.get<sol::optional<bool>>("texture_share"))
			Node->bEnableTextureShare = *V;
		if (auto V = Params.get<sol::optional<int>>("window_x"))
			Node->WindowRect.X = *V;
		if (auto V = Params.get<sol::optional<int>>("window_y"))
			Node->WindowRect.Y = *V;
		if (auto V = Params.get<sol::optional<int>>("window_w"))
			Node->WindowRect.W = *V;
		if (auto V = Params.get<sol::optional<int>>("window_h"))
			Node->WindowRect.H = *V;

		// Nested struct sub-tables — delegate to the generic helper.
		if (auto T = Params.get<sol::optional<sol::table>>("output_remap"))
		{
			NDisplay_ApplyStructTable(FDisplayClusterConfigurationFramePostProcess_OutputRemap::StaticStruct(),
				&Node->OutputRemap, Node, *T, Session, TEXT("ndisplay_configure_node.output_remap"));
		}
		if (auto T = Params.get<sol::optional<sol::table>>("media_settings"))
		{
			NDisplay_ApplyStructTable(FDisplayClusterConfigurationMediaNodeBackbuffer::StaticStruct(),
				&Node->MediaSettings, Node, *T, Session, TEXT("ndisplay_configure_node.media_settings"));
		}
#if WITH_EDITORONLY_DATA
		if (auto T = Params.get<sol::optional<sol::table>>("preview_image"))
		{
			NDisplay_ApplyStructTable(FDisplayClusterConfigurationExternalImage::StaticStruct(),
				&Node->PreviewImage, Node, *T, Session, TEXT("ndisplay_configure_node.preview_image"));
		}
#endif

		Node->MarkPackageDirty();
		Session.Log(FString::Printf(TEXT("[OK] ndisplay_configure_node -> configured '%s'"), *FNodeId));
		return sol::make_object(Lua, true);
	});

	// ---- ndisplay_add_viewport(params) ----
	Lua.set_function("ndisplay_add_viewport", [&Session](sol::table Params, sol::this_state S) -> sol::object
	{
		sol::state_view Lua(S);
		std::string NodeId = Params.get_or<std::string>("node_id", "");
		std::string Name = Params.get_or<std::string>("name", "NewViewport");
		std::string Label = Params.get_or<std::string>("actor_label", "");

		if (NodeId.empty())
		{
			Session.Log(TEXT("[FAIL] ndisplay_add_viewport -> node_id required. Try ndisplay_list_nodes(actor_label) and pass params.node_id."));
			return sol::lua_nil;
		}

		UDisplayClusterConfigurationData* Config = FindNDisplayConfig(Session, Label);
		if (!Config || !Config->Cluster)
		{
			Session.Log(FString::Printf(TEXT("[FAIL] ndisplay_add_viewport(node_id='%s', actor_label='%s') -> no nDisplay configuration found."),
				*NeoLuaStr::ToFString(NodeId), *NeoLuaStr::ToFString(Label)));
			return sol::lua_nil;
		}

		FString FNodeId = NeoLuaStr::ToFString(NodeId);
		UDisplayClusterConfigurationClusterNode* Node = Config->Cluster->GetNode(FNodeId);
		if (!Node)
		{
			Session.Log(FString::Printf(TEXT("[FAIL] ndisplay_add_viewport(node_id='%s') -> node not found. Try ndisplay_list_nodes(actor_label) — available: [%s]."),
				*FNodeId, *NDisplay_JoinNodeIds(Config)));
			return sol::lua_nil;
		}

		FScopedTransaction Transaction(FText::FromString(TEXT("nDisplay: Add Viewport")));

		UDisplayClusterConfigurationViewport* NewVP = NewObject<UDisplayClusterConfigurationViewport>(Node);
		NewVP->Region.X = Params.get_or("x", 0);
		NewVP->Region.Y = Params.get_or("y", 0);
		NewVP->Region.W = Params.get_or("w", 1920);
		NewVP->Region.H = Params.get_or("h", 1080);
		NewVP->bAllowRendering = true;

		if (auto V = Params.get<sol::optional<int>>("gpu_index"))
			NewVP->GPUIndex = *V;
		if (auto V = Params.get<sol::optional<std::string>>("camera"))
			NewVP->Camera = NeoLuaStr::ToFString(*V);

		FString VPName = NeoLuaStr::ToFString(Name);
		UDisplayClusterConfigurationViewport* Added = UE::DisplayClusterConfiguratorClusterUtils::AddViewportToClusterNode(
			NewVP, Node, VPName);

		if (!Added)
		{
			Session.Log(FString::Printf(TEXT("[FAIL] ndisplay_add_viewport(node_id='%s', name='%s') -> engine rejected the viewport. Try a non-empty unique name and positive w/h."),
				*FNodeId, *VPName));
			return sol::lua_nil;
		}

		FString ActualName = UE::DisplayClusterConfiguratorClusterUtils::GetViewportName(Added);
		Session.Log(FString::Printf(TEXT("[OK] ndisplay_add_viewport -> added '%s' to node '%s'"), *ActualName, *FNodeId));
		return sol::make_object(Lua, std::string(TCHAR_TO_UTF8(*ActualName)));
	});

	// ---- ndisplay_remove_viewport(node_id, viewport_id, actor_label?) ----
	Lua.set_function("ndisplay_remove_viewport", [&Session](const std::string& NodeId, const std::string& ViewportId, sol::optional<std::string> ActorLabel, sol::this_state S) -> sol::object
	{
		sol::state_view Lua(S);
		UDisplayClusterConfigurationData* Config = FindNDisplayConfig(Session, ActorLabel.value_or(""));
		if (!Config || !Config->Cluster)
		{
			Session.Log(FString::Printf(TEXT("[FAIL] ndisplay_remove_viewport(node_id='%s', viewport_id='%s') -> no nDisplay configuration found."),
				*NeoLuaStr::ToFString(NodeId), *NeoLuaStr::ToFString(ViewportId)));
			return sol::lua_nil;
		}

		FString FNodeId = NeoLuaStr::ToFString(NodeId);
		FString FVPId = NeoLuaStr::ToFString(ViewportId);

		UDisplayClusterConfigurationViewport* VP = Config->GetViewport(FNodeId, FVPId);
		if (!VP)
		{
			UDisplayClusterConfigurationClusterNode* Node = Config->Cluster->GetNode(FNodeId);
			Session.Log(FString::Printf(TEXT("[FAIL] ndisplay_remove_viewport(node_id='%s', viewport_id='%s') -> viewport not found. Try ndisplay_list_viewports(node_id, actor_label) — available: [%s]."),
				*FNodeId, *FVPId, *NDisplay_JoinViewportIds(Node)));
			return sol::lua_nil;
		}

		FScopedTransaction Transaction(FText::FromString(TEXT("nDisplay: Remove Viewport")));

		bool bRemoved = UE::DisplayClusterConfiguratorClusterUtils::RemoveViewportFromClusterNode(VP);
		if (!bRemoved)
		{
			Session.Log(FString::Printf(TEXT("[FAIL] ndisplay_remove_viewport(node_id='%s', viewport_id='%s') -> engine refused to remove."),
				*FNodeId, *FVPId));
			return sol::lua_nil;
		}

		Session.Log(FString::Printf(TEXT("[OK] ndisplay_remove_viewport -> removed '%s' from '%s'"), *FVPId, *FNodeId));
		return sol::make_object(Lua, true);
	});

	// ---- ndisplay_rename_viewport(node_id, viewport_id, new_name, actor_label?) ----
	Lua.set_function("ndisplay_rename_viewport", [&Session](const std::string& NodeId, const std::string& ViewportId, const std::string& NewName, sol::optional<std::string> ActorLabel, sol::this_state S) -> sol::object
	{
		sol::state_view Lua(S);
		UDisplayClusterConfigurationData* Config = FindNDisplayConfig(Session, ActorLabel.value_or(""));
		if (!Config || !Config->Cluster)
		{
			Session.Log(FString::Printf(TEXT("[FAIL] ndisplay_rename_viewport(node_id='%s', viewport_id='%s') -> no nDisplay configuration found."),
				*NeoLuaStr::ToFString(NodeId), *NeoLuaStr::ToFString(ViewportId)));
			return sol::lua_nil;
		}

		FString FNodeId = NeoLuaStr::ToFString(NodeId);
		FString FVPId = NeoLuaStr::ToFString(ViewportId);

		UDisplayClusterConfigurationViewport* VP = Config->GetViewport(FNodeId, FVPId);
		if (!VP)
		{
			UDisplayClusterConfigurationClusterNode* Node = Config->Cluster->GetNode(FNodeId);
			Session.Log(FString::Printf(TEXT("[FAIL] ndisplay_rename_viewport(node_id='%s', viewport_id='%s') -> viewport not found. Try ndisplay_list_viewports(node_id, actor_label) — available: [%s]."),
				*FNodeId, *FVPId, *NDisplay_JoinViewportIds(Node)));
			return sol::lua_nil;
		}

		FScopedTransaction Transaction(FText::FromString(TEXT("nDisplay: Rename Viewport")));

		FString FNewName = NeoLuaStr::ToFString(NewName);
		bool bRenamed = UE::DisplayClusterConfiguratorClusterUtils::RenameViewport(VP, FNewName);
		if (!bRenamed)
		{
			Session.Log(FString::Printf(TEXT("[FAIL] ndisplay_rename_viewport('%s' -> '%s') -> engine refused. Try a non-empty new_name not already in use on node '%s'."),
				*FVPId, *FNewName, *FNodeId));
			return sol::lua_nil;
		}

		Session.Log(FString::Printf(TEXT("[OK] ndisplay_rename_viewport -> renamed '%s' to '%s'"), *FVPId, *FNewName));
		return sol::make_object(Lua, true);
	});

	// ---- ndisplay_configure_viewport(node_id, viewport_id, params, actor_label?) ----
	Lua.set_function("ndisplay_configure_viewport", [&Session](const std::string& NodeId, const std::string& ViewportId, sol::table Params, sol::optional<std::string> ActorLabel, sol::this_state S) -> sol::object
	{
		sol::state_view Lua(S);
		UDisplayClusterConfigurationData* Config = FindNDisplayConfig(Session, ActorLabel.value_or(""));
		if (!Config || !Config->Cluster)
		{
			Session.Log(FString::Printf(TEXT("[FAIL] ndisplay_configure_viewport(node_id='%s', viewport_id='%s') -> no nDisplay configuration found."),
				*NeoLuaStr::ToFString(NodeId), *NeoLuaStr::ToFString(ViewportId)));
			return sol::lua_nil;
		}

		FString FNodeId = NeoLuaStr::ToFString(NodeId);
		FString FVPId = NeoLuaStr::ToFString(ViewportId);

		UDisplayClusterConfigurationViewport* VP = Config->GetViewport(FNodeId, FVPId);
		if (!VP)
		{
			UDisplayClusterConfigurationClusterNode* Node = Config->Cluster->GetNode(FNodeId);
			Session.Log(FString::Printf(TEXT("[FAIL] ndisplay_configure_viewport(node_id='%s', viewport_id='%s') -> viewport not found. Try ndisplay_list_viewports(node_id, actor_label) — available: [%s]."),
				*FNodeId, *FVPId, *NDisplay_JoinViewportIds(Node)));
			return sol::lua_nil;
		}

		FScopedTransaction Transaction(FText::FromString(TEXT("nDisplay: Configure Viewport")));
		VP->Modify();

		// Flat aliases
		if (auto V = Params.get<sol::optional<bool>>("enabled"))
			VP->bAllowRendering = *V;
		if (auto V = Params.get<sol::optional<int>>("x"))
			VP->Region.X = *V;
		if (auto V = Params.get<sol::optional<int>>("y"))
			VP->Region.Y = *V;
		if (auto V = Params.get<sol::optional<int>>("w"))
			VP->Region.W = *V;
		if (auto V = Params.get<sol::optional<int>>("h"))
			VP->Region.H = *V;
		if (auto V = Params.get<sol::optional<int>>("gpu_index"))
			VP->GPUIndex = *V;
		if (auto V = Params.get<sol::optional<std::string>>("camera"))
			VP->Camera = NeoLuaStr::ToFString(*V);
		if (auto V = Params.get<sol::optional<int>>("overlap_order"))
			VP->OverlapOrder = *V;
		if (auto V = Params.get<sol::optional<double>>("buffer_ratio"))
			VP->RenderSettings.BufferRatio = static_cast<float>(*V);
		if (auto V = Params.get<sol::optional<bool>>("cross_gpu_transfer"))
			VP->RenderSettings.bEnableCrossGPUTransfer = *V;
		if (auto V = Params.get<sol::optional<bool>>("icvfx_enabled"))
			VP->ICVFX.bAllowICVFX = *V;
		if (auto V = Params.get<sol::optional<bool>>("icvfx_inner_frustum"))
			VP->ICVFX.bAllowInnerFrustum = *V;
		if (auto V = Params.get<sol::optional<std::string>>("display_device"))
			VP->DisplayDeviceName = NeoLuaStr::ToFString(*V);
		if (auto V = Params.get<sol::optional<bool>>("allow_preview_frustum"))
			VP->bAllowPreviewFrustumRendering = *V;

		// Projection policy — flat or nested form.
		if (auto V = Params.get<sol::optional<std::string>>("projection_type"))
			VP->ProjectionPolicy.Type = NeoLuaStr::ToFString(*V);

		if (auto T = Params.get<sol::optional<sol::table>>("projection_parameters"))
		{
			VP->ProjectionPolicy.Parameters.Empty();
			NDisplay_TableToStringMap(*T, VP->ProjectionPolicy.Parameters);
		}

		if (auto T = Params.get<sol::optional<sol::table>>("projection_policy"))
		{
			if (auto TypeVal = T->get<sol::optional<std::string>>("type"))
				VP->ProjectionPolicy.Type = NeoLuaStr::ToFString(*TypeVal);
			if (auto PT = T->get<sol::optional<sol::table>>("parameters"))
			{
				VP->ProjectionPolicy.Parameters.Empty();
				NDisplay_TableToStringMap(*PT, VP->ProjectionPolicy.Parameters);
			}
		}

		// Nested sub-tables — engine UPROPERTY names.
		if (auto T = Params.get<sol::optional<sol::table>>("render_settings"))
		{
			NDisplay_ApplyStructTable(FDisplayClusterConfigurationViewport_RenderSettings::StaticStruct(),
				&VP->RenderSettings, VP, *T, Session, TEXT("ndisplay_configure_viewport.render_settings"));
		}
		if (auto T = Params.get<sol::optional<sol::table>>("viewport_remap"))
		{
			NDisplay_ApplyStructTable(FDisplayClusterConfigurationViewport_Remap::StaticStruct(),
				&VP->ViewportRemap, VP, *T, Session, TEXT("ndisplay_configure_viewport.viewport_remap"));
		}
		if (auto T = Params.get<sol::optional<sol::table>>("icvfx"))
		{
			NDisplay_ApplyStructTable(FDisplayClusterConfigurationViewport_ICVFX::StaticStruct(),
				&VP->ICVFX, VP, *T, Session, TEXT("ndisplay_configure_viewport.icvfx"));
		}

		VP->MarkPackageDirty();
		Session.Log(FString::Printf(TEXT("[OK] ndisplay_configure_viewport -> configured '%s' on '%s'"), *FVPId, *FNodeId));
		return sol::make_object(Lua, true);
	});

	// ---- ndisplay_get_projection_policy(node_id, viewport_id, actor_label?) ----
	Lua.set_function("ndisplay_get_projection_policy", [&Session](const std::string& NodeId, const std::string& ViewportId, sol::optional<std::string> ActorLabel, sol::this_state S) -> sol::object
	{
		sol::state_view Lua(S);
		UDisplayClusterConfigurationData* Config = FindNDisplayConfig(Session, ActorLabel.value_or(""));
		if (!Config || !Config->Cluster)
		{
			Session.Log(FString::Printf(TEXT("[FAIL] ndisplay_get_projection_policy(node_id='%s', viewport_id='%s') -> no nDisplay configuration found."),
				*NeoLuaStr::ToFString(NodeId), *NeoLuaStr::ToFString(ViewportId)));
			return sol::lua_nil;
		}

		FString FNodeId = NeoLuaStr::ToFString(NodeId);
		FString FVPId = NeoLuaStr::ToFString(ViewportId);

		FDisplayClusterConfigurationProjection OutProjection;
		if (!Config->GetProjectionPolicy(FNodeId, FVPId, OutProjection))
		{
			UDisplayClusterConfigurationClusterNode* Node = Config->Cluster->GetNode(FNodeId);
			Session.Log(FString::Printf(TEXT("[FAIL] ndisplay_get_projection_policy(node='%s', viewport='%s') -> viewport or policy not found. Try ndisplay_list_viewports(node_id, actor_label) — available viewports: [%s]."),
				*FNodeId, *FVPId, *NDisplay_JoinViewportIds(Node)));
			return sol::lua_nil;
		}

		sol::table Result = Lua.create_table();
		Result["type"] = std::string(TCHAR_TO_UTF8(*OutProjection.Type));
		Result["parameters"] = NDisplay_MapToTable(OutProjection.Parameters, Lua);
#if WITH_EDITORONLY_DATA
		Result["is_custom"] = OutProjection.bIsCustom;
#endif

		Session.Log(FString::Printf(TEXT("[OK] ndisplay_get_projection_policy -> type='%s' for '%s'/'%s'"), *OutProjection.Type, *FNodeId, *FVPId));
		return sol::make_object(Lua, Result);
	});

	// ---- ndisplay_get_custom_params(actor_label?) ----
	Lua.set_function("ndisplay_get_custom_params", [&Session](sol::optional<std::string> ActorLabel, sol::this_state S) -> sol::object
	{
		sol::state_view Lua(S);
		std::string Label = ActorLabel.value_or("");
		UDisplayClusterConfigurationData* Config = FindNDisplayConfig(Session, Label);
		if (!Config)
		{
			Session.Log(FString::Printf(TEXT("[FAIL] ndisplay_get_custom_params(actor_label='%s') -> no nDisplay configuration found."),
				*NeoLuaStr::ToFString(Label)));
			return sol::lua_nil;
		}

		sol::table Result = NDisplay_MapToTable(Config->CustomParameters, Lua);
		Session.Log(FString::Printf(TEXT("[OK] ndisplay_get_custom_params -> %d parameters"), Config->CustomParameters.Num()));
		return sol::make_object(Lua, Result);
	});

	// ---- ndisplay_set_custom_params(params, actor_label?) ----
	Lua.set_function("ndisplay_set_custom_params", [&Session](sol::table Params, sol::optional<std::string> ActorLabel, sol::this_state S) -> sol::object
	{
		sol::state_view Lua(S);
		std::string LabelDefault = ActorLabel.value_or("");
		std::string Label = Params.get_or("actor_label", LabelDefault);

		UDisplayClusterConfigurationData* Config = FindNDisplayConfig(Session, Label);
		if (!Config)
		{
			Session.Log(FString::Printf(TEXT("[FAIL] ndisplay_set_custom_params(actor_label='%s') -> no nDisplay configuration found."),
				*NeoLuaStr::ToFString(Label)));
			return sol::lua_nil;
		}

		FScopedTransaction Transaction(FText::FromString(TEXT("nDisplay: Set Custom Parameters")));
		Config->Modify();

		bool bClearExisting = Params.get_or("clear_existing", false);
		if (bClearExisting)
		{
			Config->CustomParameters.Empty();
		}

		int32 Count = 0;
		for (const auto& Pair : Params)
		{
			if (!Pair.first.is<std::string>()) continue;
			std::string Key = Pair.first.as<std::string>();
			if (Key == "actor_label" || Key == "clear_existing") continue;
			if (!Pair.second.is<std::string>()) continue;

			Config->CustomParameters.Add(NeoLuaStr::ToFString(Key), NeoLuaStr::ToFString(Pair.second.as<std::string>()));
			Count++;
		}

		Config->MarkPackageDirty();
		Session.Log(FString::Printf(TEXT("[OK] ndisplay_set_custom_params -> set %d parameters"), Count));
		return sol::make_object(Lua, true);
	});

	// ---- ndisplay_configure_render_frame(params, actor_label?) ----
	Lua.set_function("ndisplay_configure_render_frame", [&Session](sol::table Params, sol::optional<std::string> ActorLabel, sol::this_state S) -> sol::object
	{
		sol::state_view Lua(S);
		std::string LabelDefault = ActorLabel.value_or("");
		std::string Label = Params.get_or("actor_label", LabelDefault);

		UDisplayClusterConfigurationData* Config = FindNDisplayConfig(Session, Label);
		if (!Config)
		{
			Session.Log(FString::Printf(TEXT("[FAIL] ndisplay_configure_render_frame(actor_label='%s') -> no nDisplay configuration found."),
				*NeoLuaStr::ToFString(Label)));
			return sol::lua_nil;
		}

		FScopedTransaction Transaction(FText::FromString(TEXT("nDisplay: Configure Render Frame")));
		Config->Modify();

		FDisplayClusterConfigurationRenderFrame& RF = Config->RenderFrameSettings;

		if (auto V = Params.get<sol::optional<double>>("rtt_multiplier"))
			RF.ClusterRenderTargetRatioMult = static_cast<float>(*V);
		if (auto V = Params.get<sol::optional<double>>("inner_rtt_multiplier"))
			RF.ClusterICVFXInnerViewportRenderTargetRatioMult = static_cast<float>(*V);
		if (auto V = Params.get<sol::optional<double>>("outer_rtt_multiplier"))
			RF.ClusterICVFXOuterViewportRenderTargetRatioMult = static_cast<float>(*V);
		if (auto V = Params.get<sol::optional<double>>("screen_pct_multiplier"))
			RF.ClusterBufferRatioMult = static_cast<float>(*V);
		if (auto V = Params.get<sol::optional<double>>("inner_screen_pct_multiplier"))
			RF.ClusterICVFXInnerFrustumBufferRatioMult = static_cast<float>(*V);
		if (auto V = Params.get<sol::optional<double>>("outer_screen_pct_multiplier"))
			RF.ClusterICVFXOuterViewportBufferRatioMult = static_cast<float>(*V);
		if (auto V = Params.get<sol::optional<bool>>("warp_blend"))
			RF.bAllowWarpBlend = *V;

		Config->MarkPackageDirty();
		Session.Log(TEXT("[OK] ndisplay_configure_render_frame -> updated"));
		return sol::make_object(Lua, true);
	});

	// ---- ndisplay_assign_postprocess(params) ----
	Lua.set_function("ndisplay_assign_postprocess", [&Session](sol::table Params, sol::this_state S) -> sol::object
	{
		sol::state_view Lua(S);
		std::string NodeIdStr = Params.get_or<std::string>("node_id", "");
		std::string PostprocessIdStr = Params.get_or<std::string>("postprocess_id", "");
		std::string TypeStr = Params.get_or<std::string>("type", "");
		std::string Label = Params.get_or<std::string>("actor_label", "");
		int Order = Params.get_or("order", -1);

		if (NodeIdStr.empty() || PostprocessIdStr.empty() || TypeStr.empty())
		{
			Session.Log(FString::Printf(TEXT("[FAIL] ndisplay_assign_postprocess(node_id='%s', postprocess_id='%s', type='%s') -> node_id, postprocess_id, and type are required."),
				*NeoLuaStr::ToFString(NodeIdStr), *NeoLuaStr::ToFString(PostprocessIdStr), *NeoLuaStr::ToFString(TypeStr)));
			return sol::lua_nil;
		}

		UDisplayClusterConfigurationData* Config = FindNDisplayConfig(Session, Label);
		if (!Config)
		{
			Session.Log(FString::Printf(TEXT("[FAIL] ndisplay_assign_postprocess(actor_label='%s') -> no nDisplay configuration found."),
				*NeoLuaStr::ToFString(Label)));
			return sol::lua_nil;
		}

		TMap<FString, FString> ParamMap;
		if (auto PT = Params.get<sol::optional<sol::table>>("parameters"))
		{
			NDisplay_TableToStringMap(*PT, ParamMap);
		}

		FString FNodeId = NeoLuaStr::ToFString(NodeIdStr);
		FString FPPId = NeoLuaStr::ToFString(PostprocessIdStr);
		FString FType = NeoLuaStr::ToFString(TypeStr);

#if ENGINE_MAJOR_VERSION > 5 || (ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 8)
			UDisplayClusterConfigurationClusterNode* Node = Config->GetNode(FNodeId);
#else
			UDisplayClusterConfigurationClusterNode* Node = Config->Cluster ? Config->Cluster->GetNode(FNodeId) : nullptr;
#endif
		if (!Node)
		{
			Session.Log(FString::Printf(TEXT("[FAIL] ndisplay_assign_postprocess(node='%s', postprocess='%s', type='%s') -> node not found. Try ndisplay_list_nodes(actor_label) — available: [%s]."),
				*FNodeId, *FPPId, *FType, *NDisplay_JoinNodeIds(Config)));
			return sol::lua_nil;
		}

		FScopedTransaction Transaction(FText::FromString(TEXT("nDisplay: Assign Postprocess")));
		Config->Modify();
		Node->Modify();

		bool bOk = Config->AssignPostprocess(FNodeId, FPPId, FType, ParamMap, Order);
		if (!bOk)
		{
			Session.Log(FString::Printf(TEXT("[FAIL] ndisplay_assign_postprocess(node='%s', postprocess='%s', type='%s') -> node not found or type invalid. Try ndisplay_list_nodes(actor_label) — available: [%s]."),
				*FNodeId, *FPPId, *FType, *NDisplay_JoinNodeIds(Config)));
			return sol::lua_nil;
		}

		Node->MarkPackageDirty();
		Config->MarkPackageDirty();
		Session.Log(FString::Printf(TEXT("[OK] ndisplay_assign_postprocess -> assigned '%s' type='%s' on node '%s'"), *FPPId, *FType, *FNodeId));
		return sol::make_object(Lua, true);
	});

	// ---- ndisplay_get_postprocess(node_id, postprocess_id, actor_label?) ----
	Lua.set_function("ndisplay_get_postprocess", [&Session](const std::string& NodeId, const std::string& PostprocessId, sol::optional<std::string> ActorLabel, sol::this_state S) -> sol::object
	{
		sol::state_view Lua(S);
		UDisplayClusterConfigurationData* Config = FindNDisplayConfig(Session, ActorLabel.value_or(""));
		if (!Config)
		{
			Session.Log(FString::Printf(TEXT("[FAIL] ndisplay_get_postprocess(node_id='%s', postprocess_id='%s') -> no nDisplay configuration found."),
				*NeoLuaStr::ToFString(NodeId), *NeoLuaStr::ToFString(PostprocessId)));
			return sol::lua_nil;
		}

		FString FNodeId = NeoLuaStr::ToFString(NodeId);
		FString FPPId = NeoLuaStr::ToFString(PostprocessId);

		FDisplayClusterConfigurationPostprocess Out;
		if (!Config->GetPostprocess(FNodeId, FPPId, Out))
		{
			Session.Log(FString::Printf(TEXT("[FAIL] ndisplay_get_postprocess(node='%s', postprocess='%s') -> not found. Try ndisplay_list_postprocesses(node_id, actor_label) to enumerate."),
				*FNodeId, *FPPId));
			return sol::lua_nil;
		}

		sol::table Result = Lua.create_table();
		Result["type"] = std::string(TCHAR_TO_UTF8(*Out.Type));
		Result["order"] = Out.Order;
		Result["parameters"] = NDisplay_MapToTable(Out.Parameters, Lua);

		Session.Log(FString::Printf(TEXT("[OK] ndisplay_get_postprocess -> type='%s' order=%d"), *Out.Type, Out.Order));
		return sol::make_object(Lua, Result);
	});

	// ---- ndisplay_list_postprocesses(node_id, actor_label?) ----
	Lua.set_function("ndisplay_list_postprocesses", [&Session](const std::string& NodeId, sol::optional<std::string> ActorLabel, sol::this_state S) -> sol::object
	{
		sol::state_view Lua(S);
		UDisplayClusterConfigurationData* Config = FindNDisplayConfig(Session, ActorLabel.value_or(""));
		if (!Config || !Config->Cluster)
		{
			Session.Log(FString::Printf(TEXT("[FAIL] ndisplay_list_postprocesses(node_id='%s') -> no nDisplay configuration found."),
				*NeoLuaStr::ToFString(NodeId)));
			return sol::lua_nil;
		}

		FString FNodeId = NeoLuaStr::ToFString(NodeId);
		UDisplayClusterConfigurationClusterNode* Node = Config->Cluster->GetNode(FNodeId);
		if (!Node)
		{
			Session.Log(FString::Printf(TEXT("[FAIL] ndisplay_list_postprocesses(node_id='%s') -> node not found. Try ndisplay_list_nodes(actor_label) — available: [%s]."),
				*FNodeId, *NDisplay_JoinNodeIds(Config)));
			return sol::lua_nil;
		}

		sol::table Result = Lua.create_table();
		int32 Idx = 1;
		for (const auto& Pair : Node->Postprocess)
		{
			sol::table Entry = Lua.create_table();
			Entry["id"] = std::string(TCHAR_TO_UTF8(*Pair.Key));
			Entry["type"] = std::string(TCHAR_TO_UTF8(*Pair.Value.Type));
			Entry["order"] = Pair.Value.Order;
			Entry["parameters"] = NDisplay_MapToTable(Pair.Value.Parameters, Lua);
			Result[Idx++] = Entry;
		}
		Session.Log(FString::Printf(TEXT("[OK] ndisplay_list_postprocesses -> %d on node '%s'"), Idx - 1, *FNodeId));
		return sol::make_object(Lua, Result);
	});

	// ---- ndisplay_remove_postprocess(node_id, postprocess_id, actor_label?) ----
	Lua.set_function("ndisplay_remove_postprocess", [&Session](const std::string& NodeId, const std::string& PostprocessId, sol::optional<std::string> ActorLabel, sol::this_state S) -> sol::object
	{
		sol::state_view Lua(S);
		UDisplayClusterConfigurationData* Config = FindNDisplayConfig(Session, ActorLabel.value_or(""));
		if (!Config)
		{
			Session.Log(FString::Printf(TEXT("[FAIL] ndisplay_remove_postprocess(node_id='%s', postprocess_id='%s') -> no nDisplay configuration found."),
				*NeoLuaStr::ToFString(NodeId), *NeoLuaStr::ToFString(PostprocessId)));
			return sol::lua_nil;
		}

		FString FNodeId = NeoLuaStr::ToFString(NodeId);
		FString FPPId = NeoLuaStr::ToFString(PostprocessId);

#if ENGINE_MAJOR_VERSION > 5 || (ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 8)
			UDisplayClusterConfigurationClusterNode* Node = Config->GetNode(FNodeId);
#else
			UDisplayClusterConfigurationClusterNode* Node = Config->Cluster ? Config->Cluster->GetNode(FNodeId) : nullptr;
#endif
		if (!Node || !Node->Postprocess.Contains(FPPId))
		{
			Session.Log(FString::Printf(TEXT("[FAIL] ndisplay_remove_postprocess(node='%s', postprocess='%s') -> not found. Try ndisplay_list_postprocesses(node_id, actor_label)."),
				*FNodeId, *FPPId));
			return sol::lua_nil;
		}

		FScopedTransaction Transaction(FText::FromString(TEXT("nDisplay: Remove Postprocess")));
		Config->Modify();
		Node->Modify();

		bool bOk = Config->RemovePostprocess(FNodeId, FPPId);
		if (!bOk)
		{
			Session.Log(FString::Printf(TEXT("[FAIL] ndisplay_remove_postprocess(node='%s', postprocess='%s') -> not found. Try ndisplay_list_postprocesses(node_id, actor_label)."),
				*FNodeId, *FPPId));
			return sol::lua_nil;
		}

		Node->MarkPackageDirty();
		Config->MarkPackageDirty();
		Session.Log(FString::Printf(TEXT("[OK] ndisplay_remove_postprocess -> removed '%s' from node '%s'"), *FPPId, *FNodeId));
		return sol::make_object(Lua, true);
	});

	// ---- ndisplay_get_referenced_mesh_names(actor_label?, node_id?, viewport_id?) ----
	Lua.set_function("ndisplay_get_referenced_mesh_names", [&Session](sol::optional<std::string> ActorLabel, sol::optional<std::string> NodeId, sol::optional<std::string> ViewportId, sol::this_state S) -> sol::object
	{
		sol::state_view Lua(S);
		std::string Label = ActorLabel.value_or("");
		UDisplayClusterConfigurationData* Config = FindNDisplayConfig(Session, Label);
		if (!Config || !Config->Cluster)
		{
			Session.Log(FString::Printf(TEXT("[FAIL] ndisplay_get_referenced_mesh_names(actor_label='%s') -> no nDisplay configuration found."),
				*NeoLuaStr::ToFString(Label)));
			return sol::lua_nil;
		}

		TArray<FString> MeshNames;

		if (NodeId.has_value() && ViewportId.has_value())
		{
			FString FNodeId = NeoLuaStr::ToFString(NodeId.value());
			FString FVPId = NeoLuaStr::ToFString(ViewportId.value());
			UDisplayClusterConfigurationViewport* VP = Config->GetViewport(FNodeId, FVPId);
			if (!VP)
			{
				UDisplayClusterConfigurationClusterNode* Node = Config->Cluster->GetNode(FNodeId);
				Session.Log(FString::Printf(TEXT("[FAIL] ndisplay_get_referenced_mesh_names(node='%s', viewport='%s') -> viewport not found. Try ndisplay_list_viewports(node_id, actor_label) — available: [%s]."),
					*FNodeId, *FVPId, *NDisplay_JoinViewportIds(Node)));
				return sol::lua_nil;
			}
			VP->GetReferencedMeshNames(MeshNames);
		}
		else if (NodeId.has_value())
		{
			FString FNodeId = NeoLuaStr::ToFString(NodeId.value());
			UDisplayClusterConfigurationClusterNode* Node = Config->Cluster->GetNode(FNodeId);
			if (!Node)
			{
				Session.Log(FString::Printf(TEXT("[FAIL] ndisplay_get_referenced_mesh_names(node='%s') -> node not found. Try ndisplay_list_nodes(actor_label) — available: [%s]."),
					*FNodeId, *NDisplay_JoinNodeIds(Config)));
				return sol::lua_nil;
			}
			Node->GetReferencedMeshNames(MeshNames);
		}
		else
		{
			Config->GetReferencedMeshNames(MeshNames);
		}

		sol::table Result = Lua.create_table();
		int32 Idx = 1;
		for (const FString& Name : MeshNames)
		{
			Result[Idx++] = std::string(TCHAR_TO_UTF8(*Name));
		}
		Session.Log(FString::Printf(TEXT("[OK] ndisplay_get_referenced_mesh_names -> %d meshes"), MeshNames.Num()));
		return sol::make_object(Lua, Result);
	});

	// ---- ndisplay_get_stage_settings(actor_label?) ----
	Lua.set_function("ndisplay_get_stage_settings", [&Session](sol::optional<std::string> ActorLabel, sol::this_state S) -> sol::object
	{
		sol::state_view Lua(S);
		std::string Label = ActorLabel.value_or("");
		UDisplayClusterConfigurationData* Config = FindNDisplayConfig(Session, Label);
		if (!Config)
		{
			Session.Log(FString::Printf(TEXT("[FAIL] ndisplay_get_stage_settings(actor_label='%s') -> no nDisplay configuration found."),
				*NeoLuaStr::ToFString(Label)));
			return sol::lua_nil;
		}

		sol::table Result = NeoLuaProperty::ReadStructAsTable(
			FDisplayClusterConfigurationICVFX_StageSettings::StaticStruct(),
			&Config->StageSettings, Lua);
		Session.Log(TEXT("[OK] ndisplay_get_stage_settings"));
		return sol::make_object(Lua, Result);
	});

	// ---- ndisplay_configure_stage_settings(params, actor_label?) ----
	Lua.set_function("ndisplay_configure_stage_settings", [&Session](sol::table Params, sol::optional<std::string> ActorLabel, sol::this_state S) -> sol::object
	{
		sol::state_view Lua(S);
		std::string LabelDefault = ActorLabel.value_or("");
		std::string Label = Params.get_or("actor_label", LabelDefault);
		UDisplayClusterConfigurationData* Config = FindNDisplayConfig(Session, Label);
		if (!Config)
		{
			Session.Log(FString::Printf(TEXT("[FAIL] ndisplay_configure_stage_settings(actor_label='%s') -> no nDisplay configuration found."),
				*NeoLuaStr::ToFString(Label)));
			return sol::lua_nil;
		}

		FScopedTransaction Transaction(FText::FromString(TEXT("nDisplay: Configure Stage Settings")));
		Config->Modify();

		bool bOk = NDisplay_ApplyStructTable(
			FDisplayClusterConfigurationICVFX_StageSettings::StaticStruct(),
			&Config->StageSettings, Config, Params, Session, TEXT("ndisplay_configure_stage_settings"));
		if (!bOk)
		{
			return sol::lua_nil;
		}

		Config->MarkPackageDirty();
		Session.Log(TEXT("[OK] ndisplay_configure_stage_settings"));
		return sol::make_object(Lua, true);
	});

	// ---- ndisplay_get_camera_settings(camera_name, actor_label?) ----
	Lua.set_function("ndisplay_get_camera_settings", [&Session](const std::string& CameraName, sol::optional<std::string> ActorLabel, sol::this_state S) -> sol::object
	{
		sol::state_view Lua(S);
		FString FLabel = NeoLuaStr::ToFString(ActorLabel.value_or(""));
		AActor* Actor = FindNDisplayActor(FLabel);
		if (!Actor)
		{
			Session.Log(FString::Printf(TEXT("[FAIL] ndisplay_get_camera_settings(actor_label='%s') -> no nDisplay root actor found in the editor world."),
				*FLabel));
			return sol::lua_nil;
		}

		FString FCam = NeoLuaStr::ToFString(CameraName);
		UDisplayClusterICVFXCameraComponent* Cam = FindICVFXCamera(Actor, FCam);
		if (!Cam)
		{
			Session.Log(FString::Printf(TEXT("[FAIL] ndisplay_get_camera_settings(camera='%s') -> component not found on '%s'. Available cameras: [%s]."),
				*FCam, *Actor->GetActorLabel(), *NDisplay_JoinCameraNames(Actor)));
			return sol::lua_nil;
		}

		sol::table Result = NeoLuaProperty::ReadStructAsTable(
			FDisplayClusterConfigurationICVFX_CameraSettings::StaticStruct(),
			&Cam->CameraSettings, Lua);
		Session.Log(FString::Printf(TEXT("[OK] ndisplay_get_camera_settings -> '%s'"), *Cam->GetName()));
		return sol::make_object(Lua, Result);
	});

	// ---- ndisplay_configure_camera_settings(camera_name, params, actor_label?) ----
	Lua.set_function("ndisplay_configure_camera_settings", [&Session](const std::string& CameraName, sol::table Params, sol::optional<std::string> ActorLabel, sol::this_state S) -> sol::object
	{
		sol::state_view Lua(S);
		FString FLabel = NeoLuaStr::ToFString(ActorLabel.value_or(""));
		AActor* Actor = FindNDisplayActor(FLabel);
		if (!Actor)
		{
			Session.Log(FString::Printf(TEXT("[FAIL] ndisplay_configure_camera_settings(actor_label='%s') -> no nDisplay root actor found in the editor world."),
				*FLabel));
			return sol::lua_nil;
		}

		FString FCam = NeoLuaStr::ToFString(CameraName);
		UDisplayClusterICVFXCameraComponent* Cam = FindICVFXCamera(Actor, FCam);
		if (!Cam)
		{
			Session.Log(FString::Printf(TEXT("[FAIL] ndisplay_configure_camera_settings(camera='%s') -> component not found on '%s'. Available cameras: [%s]."),
				*FCam, *Actor->GetActorLabel(), *NDisplay_JoinCameraNames(Actor)));
			return sol::lua_nil;
		}

		FScopedTransaction Transaction(FText::FromString(TEXT("nDisplay: Configure ICVFX Camera Settings")));
		Cam->Modify();

		bool bOk = NDisplay_ApplyStructTable(
			FDisplayClusterConfigurationICVFX_CameraSettings::StaticStruct(),
			&Cam->CameraSettings, Cam, Params, Session,
			FString::Printf(TEXT("ndisplay_configure_camera_settings(%s)"), *Cam->GetName()));
		if (!bOk)
		{
			return sol::lua_nil;
		}

		Cam->MarkRenderStateDirty();
		Actor->MarkPackageDirty();
		Session.Log(FString::Printf(TEXT("[OK] ndisplay_configure_camera_settings -> '%s'"), *Cam->GetName()));
		return sol::make_object(Lua, true);
	});

	// ---- ndisplay_get_cluster_settings(actor_label?) ----
	Lua.set_function("ndisplay_get_cluster_settings", [&Session](sol::optional<std::string> ActorLabel, sol::this_state S) -> sol::object
	{
		sol::state_view Lua(S);
		std::string Label = ActorLabel.value_or("");
		UDisplayClusterConfigurationData* Config = FindNDisplayConfig(Session, Label);
		if (!Config || !Config->Cluster)
		{
			Session.Log(FString::Printf(TEXT("[FAIL] ndisplay_get_cluster_settings(actor_label='%s') -> no nDisplay configuration found."),
				*NeoLuaStr::ToFString(Label)));
			return sol::lua_nil;
		}

		sol::table Result = Lua.create_table();
		Result["primary_node"] = NDisplay_ReadPrimaryNodeAsTable(Config->Cluster->PrimaryNode, Lua);
		Result["sync"] = NeoLuaProperty::ReadStructAsTable(
			FDisplayClusterConfigurationClusterSync::StaticStruct(),
			&Config->Cluster->Sync, Lua);
		Result["network"] = NeoLuaProperty::ReadStructAsTable(
			FDisplayClusterConfigurationNetworkSettings::StaticStruct(),
			&Config->Cluster->Network, Lua);
		Result["failover"] = NeoLuaProperty::ReadStructAsTable(
			FDisplayClusterConfigurationFailoverSettings::StaticStruct(),
			&Config->Cluster->Failover, Lua);

		Session.Log(TEXT("[OK] ndisplay_get_cluster_settings"));
		return sol::make_object(Lua, Result);
	});

	// ---- ndisplay_configure_cluster_settings(params, actor_label?) ----
	Lua.set_function("ndisplay_configure_cluster_settings", [&Session](sol::table Params, sol::optional<std::string> ActorLabel, sol::this_state S) -> sol::object
	{
		sol::state_view Lua(S);
		std::string LabelDefault = ActorLabel.value_or("");
		std::string Label = Params.get_or("actor_label", LabelDefault);
		UDisplayClusterConfigurationData* Config = FindNDisplayConfig(Session, Label);
		if (!Config || !Config->Cluster)
		{
			Session.Log(FString::Printf(TEXT("[FAIL] ndisplay_configure_cluster_settings(actor_label='%s') -> no nDisplay configuration found."),
				*NeoLuaStr::ToFString(Label)));
			return sol::lua_nil;
		}

		FScopedTransaction Transaction(FText::FromString(TEXT("nDisplay: Configure Cluster Settings")));
		Config->Cluster->Modify();

		bool bAny = false;
		if (auto T = NDisplay_GetAliasedSubTable(Params, "primary_node", "PrimaryNode"))
		{
			bAny = NDisplay_ApplyPrimaryNodeTable(
				Config->Cluster->PrimaryNode, Config->Cluster, *T, Session,
				TEXT("ndisplay_configure_cluster_settings.primary_node")) || bAny;
		}
		if (auto T = NDisplay_GetAliasedSubTable(Params, "sync", "Sync"))
		{
			bAny = NDisplay_ApplyStructTable(
				FDisplayClusterConfigurationClusterSync::StaticStruct(),
				&Config->Cluster->Sync, Config->Cluster, *T, Session,
				TEXT("ndisplay_configure_cluster_settings.sync")) || bAny;
		}
		if (auto T = NDisplay_GetAliasedSubTable(Params, "network", "Network"))
		{
			bAny = NDisplay_ApplyStructTable(
				FDisplayClusterConfigurationNetworkSettings::StaticStruct(),
				&Config->Cluster->Network, Config->Cluster, *T, Session,
				TEXT("ndisplay_configure_cluster_settings.network")) || bAny;
		}
		if (auto T = NDisplay_GetAliasedSubTable(Params, "failover", "Failover"))
		{
			bAny = NDisplay_ApplyStructTable(
				FDisplayClusterConfigurationFailoverSettings::StaticStruct(),
				&Config->Cluster->Failover, Config->Cluster, *T, Session,
				TEXT("ndisplay_configure_cluster_settings.failover")) || bAny;
		}

		if (!bAny)
		{
			Session.Log(TEXT("[FAIL] ndisplay_configure_cluster_settings -> no recognized sub-tables. Expected any of: primary_node/PrimaryNode, sync/Sync, network/Network, failover/Failover."));
			return sol::lua_nil;
		}

		Config->MarkPackageDirty();
		Session.Log(TEXT("[OK] ndisplay_configure_cluster_settings"));
		return sol::make_object(Lua, true);
	});

	// ---- ndisplay_save_config(file_path, actor_label?) ----
	Lua.set_function("ndisplay_save_config", [&Session](const std::string& FilePath, sol::optional<std::string> ActorLabel, sol::this_state S) -> sol::object
	{
		sol::state_view Lua(S);

		if (!IDisplayClusterConfiguration::IsAvailable())
		{
			Session.Log(TEXT("[FAIL] ndisplay_save_config -> DisplayClusterConfiguration module not available. Enable the nDisplay plugin in the editor and restart."));
			return sol::lua_nil;
		}

		FString FRawPath = NeoLuaStr::ToFString(FilePath);
		FString FFullPath;
		if (!IsSafeNDisplayPath(FRawPath, FFullPath))
		{
			const FString SavedDir = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir());
			Session.Log(FString::Printf(TEXT("[FAIL] ndisplay_save_config(%s) -> path must be under the project or Saved directory. Try a path under %s."),
				*FRawPath, *SavedDir));
			return sol::lua_nil;
		}

		UDisplayClusterConfigurationData* Config = FindNDisplayConfig(Session, ActorLabel.value_or(""));
		if (!Config)
		{
			Session.Log(FString::Printf(TEXT("[FAIL] ndisplay_save_config(%s) -> no nDisplay configuration found. Try passing a valid actor_label."),
				*FFullPath));
			return sol::lua_nil;
		}

		FString EnsureErr;
		if (!NeoStackToolUtils::EnsureDirectoryExists(FFullPath, EnsureErr))
		{
			Session.Log(FString::Printf(TEXT("[FAIL] ndisplay_save_config(%s) -> %s"), *FFullPath, *EnsureErr));
			return sol::lua_nil;
		}

		bool bSaved = IDisplayClusterConfiguration::Get().SaveConfig(Config, FFullPath);
		if (!bSaved)
		{
			Session.Log(FString::Printf(TEXT("[FAIL] ndisplay_save_config(%s) -> save failed. Try a writable .ndisplay path under Saved/ and check the Output Log for JSON errors."),
				*FFullPath));
			return sol::lua_nil;
		}

		Session.Log(FString::Printf(TEXT("[OK] ndisplay_save_config -> saved to %s"), *FFullPath));
		return sol::make_object(Lua, true);
	});

	// ---- ndisplay_load_config(file_path) ----
	Lua.set_function("ndisplay_load_config", [&Session](const std::string& FilePath, sol::this_state S) -> sol::object
	{
		sol::state_view Lua(S);

		if (!IDisplayClusterConfiguration::IsAvailable())
		{
			Session.Log(TEXT("[FAIL] ndisplay_load_config -> DisplayClusterConfiguration module not available. Enable the nDisplay plugin in the editor and restart."));
			return sol::lua_nil;
		}

		FString FRawPath = NeoLuaStr::ToFString(FilePath);
		FString FFullPath;
		if (!IsSafeNDisplayPath(FRawPath, FFullPath))
		{
			const FString ProjectDir = FPaths::ConvertRelativePathToFull(FPaths::ProjectDir());
			Session.Log(FString::Printf(TEXT("[FAIL] ndisplay_load_config(%s) -> path must be under the project or Saved directory (roots allowed: %s)."),
				*FRawPath, *ProjectDir));
			return sol::lua_nil;
		}

		UDisplayClusterConfigurationData* Config = IDisplayClusterConfiguration::Get().LoadConfig(FFullPath, GetTransientPackage());
		if (!Config)
		{
			Session.Log(FString::Printf(TEXT("[FAIL] ndisplay_load_config(%s) -> load failed. Try an existing .ndisplay JSON file and verify DisplayClusterConfiguration is enabled."),
				*FFullPath));
			return sol::lua_nil;
		}

		FString ConfigString;
		bool bOk = IDisplayClusterConfiguration::Get().ConfigAsString(Config, ConfigString);
		if (!bOk)
		{
			Session.Log(FString::Printf(TEXT("[FAIL] ndisplay_load_config(%s) -> loaded but failed to serialize to string."),
				*FFullPath));
			return sol::lua_nil;
		}

		Session.Log(FString::Printf(TEXT("[OK] ndisplay_load_config -> loaded from %s"), *FFullPath));
		return sol::make_object(Lua, std::string(TCHAR_TO_UTF8(*ConfigString)));
	});
}

namespace NSAINDisplayExtension
{
	const TArray<FLuaFunctionDoc>& GetNDisplayLuaDocs()
	{
		return NDisplayDocs;
	}

	void BindNDisplayLua(sol::state& Lua, FLuaSessionData& Session)
	{
		BindNDisplay(Lua, Session);
	}
}

#else

namespace NSAINDisplayExtension
{
	const TArray<FLuaFunctionDoc>& GetNDisplayLuaDocs()
	{
		static const TArray<FLuaFunctionDoc> EmptyDocs;
		return EmptyDocs;
	}

	void BindNDisplayLua(sol::state& /*Lua*/, FLuaSessionData& Session)
	{
		Session.Log(TEXT("[WARN] nDisplay extension is compiled without nDisplay support."));
	}
}

#endif // !NSAI_NDISPLAY_DISABLED

#endif
