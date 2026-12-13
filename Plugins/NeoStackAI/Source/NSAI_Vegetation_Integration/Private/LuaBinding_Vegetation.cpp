#ifndef WITH_NSAI_VEGETATION_INTEGRATION
#define WITH_NSAI_VEGETATION_INTEGRATION 0
#endif
#if WITH_NSAI_VEGETATION_INTEGRATION
// Copyright 2026 Betide Studio. All Rights Reserved.
//
// Procedural Vegetation Editor (UE 5.8+) Lua surface.
//
//   open_asset('/Game/Trees/MyTree') -> vegetation handle
//     info() / help() / list(kind, opts) / configure(kind, opts) / add(kind, opts) / remove(kind, id)
//     generate({seed, inspect}) / export({mode='editor'})
//   vegetation_support() -> {ok, available, plugin_enabled, engine_version, reason, ...}
//
// The asset (UProceduralVegetation, ProceduralVegetation.h:59-74) owns an embedded
// UProceduralVegetationGraph (<asset>:ProceduralVegetationGraph, ProceduralVegetation.cpp:7,22-33)
// which is a UPCGGraph subclass. The handle builds the ordinary PCG handle through _enrich_pcg
// on that inner graph and overlays the vegetation verbs; read_graph/add_node/connect work on the
// inner graph through the registered asset capability resolver (NSAI_VegetationModule.cpp).

#include "VegetationExtensionBinding.h"
#include "VegetationGenerationJobs.h"

#include "Lua/LuaAssetResolver.h"
#include "Lua/LuaBindingRegistry.h"
#include "Lua/LuaEditorActions.h"
#include "Lua/LuaGraphResolverExtension.h"
#include "Lua/LuaPropertyHelper.h"
#include "Lua/LuaStr.h"
#include "Extensions/NeoStackExtensionRegistrar.h"
#include "NSAIPCGNodeSpawn.h"
#include "NSAIPCGStandaloneGeneration.h"
#include "NSAIPCGStandaloneLua.h"

#include "AssetRegistry/ARFilter.h"
#include "AssetRegistry/AssetData.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "Editor.h"
#include "Engine/EngineTypes.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/Commands/InputBindingManager.h"
#include "Framework/Commands/UICommandList.h"
#include "Interfaces/IPluginManager.h"
#include "Misc/App.h"
#include "Misc/EngineVersionComparison.h"
#include "PCGEditor.h"
#include "PCGGraph.h"
#include "PCGNode.h"
#include "PCGSettings.h"
#include "Params/PVExportParams.h"
#include "PVWindSettings.h"
#include "ProceduralVegetation.h"
#include "ScopedTransaction.h"
#include "Subsystems/AssetEditorSubsystem.h"
#include "Toolkits/BaseToolkit.h"
#include "Toolkits/ToolkitManager.h"
#include "UObject/UnrealType.h"

#define SOL_ALL_SAFETIES_ON 1
#include <sol/sol.hpp>

namespace
{
	const TCHAR* ExportClassPath = TEXT("/Script/ProceduralVegetation.PVExportSettings");
	const TCHAR* PVEditorCommandContext = TEXT("PVPCGEditor");
	const TCHAR* PVEditorToolkitName = TEXT("ProceduralVegetationEditor");
	const TCHAR* SampleAssetPath = TEXT("/ProceduralVegetationEditor/SampleAssets/StarterContent/Plant_01/PVE_Sample_Plant_01");

	UClass* ExportSettingsClass()
	{
		return FindObject<UClass>(nullptr, ExportClassPath);
	}

	bool IsExportNode(const UPCGNode* Node)
	{
		UClass* Class = ExportSettingsClass();
		const UPCGSettings* Settings = Node ? Node->GetSettings() : nullptr;
		return Class && Settings && Settings->GetClass()->IsChildOf(Class);
	}

	/** The reflected FPVExportParams of an export node's settings (UPVExportSettings::ExportSettings, PVExportSettings.h:41). */
	FPVExportParams* ExportParamsOf(UObject* Settings, FStructProperty** OutProperty = nullptr)
	{
		if (!Settings)
		{
			return nullptr;
		}
		FStructProperty* Prop = FindFProperty<FStructProperty>(Settings->GetClass(), TEXT("ExportSettings"));
		if (!Prop || Prop->Struct != FPVExportParams::StaticStruct())
		{
			return nullptr;
		}
		if (OutProperty)
		{
			*OutProperty = Prop;
		}
		return Prop->ContainerPtrToValuePtr<FPVExportParams>(Settings);
	}

	template <typename TEnum>
	FString EnumName(TEnum Value)
	{
		return StaticEnum<TEnum>()->GetNameStringByValue(static_cast<int64>(Value));
	}

	template <typename TEnum>
	bool ParseEnum(const TCHAR* Key, const sol::object& Obj, TEnum& Out, FString& OutError)
	{
		if (!Obj.is<std::string>())
		{
			OutError = FString::Printf(TEXT("'%s' expects an enum name"), Key);
			return false;
		}
		const UEnum* Enum = StaticEnum<TEnum>();
		const FString Name = NeoLuaStr::ToFString(Obj.as<std::string>());
		const int64 Value = Enum->GetValueByNameString(Name);
		if (Value == INDEX_NONE)
		{
			TArray<FString> Valid;
			for (int32 i = 0; i < Enum->NumEnums() - 1; ++i)
			{
				Valid.Add(Enum->GetNameStringByIndex(i));
			}
			OutError = FString::Printf(TEXT("'%s': unknown value '%s' (valid: %s)"), Key, *Name, *FString::Join(Valid, TEXT("|")));
			return false;
		}
		Out = static_cast<TEnum>(Value);
		return true;
	}

	bool ParseBool(const TCHAR* Key, const sol::object& Obj, bool& Out, FString& OutError)
	{
		if (!Obj.is<bool>())
		{
			OutError = FString::Printf(TEXT("'%s' expects a boolean"), Key);
			return false;
		}
		Out = Obj.as<bool>();
		return true;
	}

	/**
	 * Stages export options on a copy of FPVExportParams and runs the engine's own
	 * FPVExportParams::Validate (PVExportParams.cpp:15-55: asset path/name validation, skeleton
	 * name for skeletal export, conflicting-package check for Replace). Refuses on the first bad key.
	 */
	bool StageExportParams(const sol::table& Opts, FPVExportParams& Staged, FString& OutError)
	{
		static const TSet<FString> Reserved = { TEXT("index"), TEXT("name"), TEXT("handle"), TEXT("x"), TEXT("y"), TEXT("from_handle"), TEXT("from_pin"), TEXT("title") };
		for (auto& kv : Opts)
		{
			if (!kv.first.is<std::string>())
			{
				OutError = TEXT("export options must be keyed by name");
				return false;
			}
			const FString Key = NeoLuaStr::ToFString(kv.first.as<std::string>());
			const sol::object& V = kv.second;
			if (Reserved.Contains(Key))
			{
				continue;
			}
			if (Key == TEXT("mesh_name"))
			{
				if (!V.is<std::string>() || V.as<std::string>().empty())
				{
					OutError = TEXT("'mesh_name' expects a non-empty asset name");
					return false;
				}
				Staged.MeshName = FName(*NeoLuaStr::ToFString(V.as<std::string>()));
			}
			else if (Key == TEXT("folder"))
			{
				if (!V.is<std::string>())
				{
					OutError = TEXT("'folder' expects a content folder such as /Game/Vegetation");
					return false;
				}
				FString Folder = NeoLuaStr::ToFString(V.as<std::string>());
				Folder.RemoveFromEnd(TEXT("/"));
				if (!Folder.StartsWith(TEXT("/")))
				{
					OutError = FString::Printf(TEXT("'folder' must be a long package path starting with '/' (got %s)"), *Folder);
					return false;
				}
				Staged.ContentBrowserFolder.Path = Folder;
			}
			else if (Key == TEXT("replace_policy"))
			{
				if (!ParseEnum(TEXT("replace_policy"), V, Staged.ReplacePolicy, OutError)) return false;
			}
			else if (Key == TEXT("mesh_type"))
			{
				if (!ParseEnum(TEXT("mesh_type"), V, Staged.ExportMeshType, OutError)) return false;
			}
			else if (Key == TEXT("nanite_foliage"))
			{
				if (!ParseBool(TEXT("nanite_foliage"), V, Staged.bCreateNaniteFoliage, OutError)) return false;
			}
			else if (Key == TEXT("nanite_shape"))
			{
				if (!ParseEnum(TEXT("nanite_shape"), V, Staged.NaniteShapePreservation, OutError)) return false;
			}
			else if (Key == TEXT("collision"))
			{
				if (!ParseBool(TEXT("collision"), V, Staged.bCollision, OutError)) return false;
			}
			else if (Key == TEXT("collision_generation"))
			{
				if (!ParseEnum(TEXT("collision_generation"), V, Staged.CollisionGeneration, OutError)) return false;
			}
			else if (Key == TEXT("wind_settings"))
			{
				if (V.is<sol::lua_nil_t>() || (V.is<std::string>() && V.as<std::string>().empty()))
				{
					Staged.WindSettings = nullptr;
				}
				else
				{
					if (!V.is<std::string>())
					{
						OutError = TEXT("'wind_settings' expects a PVWindSettings asset path");
						return false;
					}
					const FString Path = NeoLuaStr::ToFString(V.as<std::string>());
					UPVWindSettings* Wind = NeoLuaAsset::Resolve<UPVWindSettings>(Path);
					if (!Wind)
					{
						OutError = FString::Printf(TEXT("'wind_settings': PVWindSettings asset not found: %s"), *Path);
						return false;
					}
					Staged.WindSettings = Wind;
				}
			}
			else
			{
				OutError = FString::Printf(TEXT("unknown export option '%s'. Valid: mesh_name, folder, replace_policy (Append|Replace|Ignore), mesh_type (StaticMesh|SkeletalMesh), nanite_foliage, nanite_shape (None|PreserveArea|Voxelize), collision, collision_generation (None|TrunkOnly|AllGenerations), wind_settings"), *Key);
				return false;
			}
		}
		FString ValidateError;
		if (!Staged.Validate(ValidateError))
		{
			OutError = FString::Printf(TEXT("FPVExportParams::Validate refused: %s"), *ValidateError);
			return false;
		}
		return true;
	}

	sol::table ExportParamsToTable(sol::state_view& Lua, const FPVExportParams& P)
	{
		sol::table T = Lua.create_table();
		T["mesh_name"] = TCHAR_TO_UTF8(*P.MeshName.ToString());
		T["folder"] = TCHAR_TO_UTF8(*P.ContentBrowserFolder.Path);
		T["replace_policy"] = TCHAR_TO_UTF8(*EnumName(P.ReplacePolicy));
		T["mesh_type"] = TCHAR_TO_UTF8(*EnumName(P.ExportMeshType));
		T["nanite_foliage"] = P.bCreateNaniteFoliage;
		T["nanite_shape"] = TCHAR_TO_UTF8(*EnumName(P.NaniteShapePreservation));
		T["collision"] = P.bCollision;
		T["collision_generation"] = TCHAR_TO_UTF8(*EnumName(P.CollisionGeneration));
		T["wind_settings"] = P.WindSettings ? TCHAR_TO_UTF8(*P.WindSettings->GetPathName()) : "";
		T["output_package"] = TCHAR_TO_UTF8(*P.GetOutputMeshPackagePath());
		FString Error;
		const bool bValid = P.Validate(Error);
		T["valid"] = bValid;
		T["error"] = TCHAR_TO_UTF8(*Error);
		return T;
	}

	struct FExportNodeRef
	{
		int32 Index = -1;
		UPCGNode* Node = nullptr;
		UPCGSettings* Settings = nullptr;
		FPVExportParams* Params = nullptr;
		FStructProperty* Property = nullptr;
	};

	TArray<FExportNodeRef> CollectExportNodes(UPCGGraph* Graph)
	{
		TArray<FExportNodeRef> Refs;
		if (!Graph)
		{
			return Refs;
		}
		const TArray<UPCGNode*>& Nodes = Graph->GetNodes();
		for (int32 i = 0; i < Nodes.Num(); ++i)
		{
			UPCGNode* Node = Nodes[i];
			if (!IsExportNode(Node))
			{
				continue;
			}
			FExportNodeRef Ref;
			Ref.Index = i;
			Ref.Node = Node;
			Ref.Settings = Node->GetSettings();
			Ref.Params = ExportParamsOf(Ref.Settings, &Ref.Property);
			if (Ref.Params)
			{
				Refs.Add(Ref);
			}
		}
		return Refs;
	}

	/** index= (UPCGGraph::Nodes index) or name= (node title substring); the only export node when neither is given. */
	bool ResolveExportNode(UPCGGraph* Graph, const sol::table& Opts, FExportNodeRef& OutRef, FString& OutError)
	{
		TArray<FExportNodeRef> Refs = CollectExportNodes(Graph);
		if (Refs.Num() == 0)
		{
			OutError = TEXT("the graph has no Export node; add one with add(\"export_node\", { mesh_name=..., folder=... })");
			return false;
		}
		sol::object IndexObj = Opts["index"];
		if (IndexObj.is<double>())
		{
			const int32 Index = static_cast<int32>(IndexObj.as<double>());
			for (const FExportNodeRef& Ref : Refs)
			{
				if (Ref.Index == Index)
				{
					OutRef = Ref;
					return true;
				}
			}
			OutError = FString::Printf(TEXT("node index %d is not an Export node; list(\"export_nodes\") reports the valid indexes"), Index);
			return false;
		}
		sol::object NameObj = Opts["name"];
		if (NameObj.is<std::string>())
		{
			const FString Name = NeoLuaStr::ToFString(NameObj.as<std::string>());
			for (const FExportNodeRef& Ref : Refs)
			{
				const FString Title = Ref.Node->GetNodeTitle(EPCGNodeTitleType::ListView).ToString();
				if (Title.Contains(Name, ESearchCase::IgnoreCase) || Ref.Params->MeshName.ToString().Contains(Name, ESearchCase::IgnoreCase))
				{
					OutRef = Ref;
					return true;
				}
			}
			OutError = FString::Printf(TEXT("no Export node matching '%s'"), *Name);
			return false;
		}
		if (Refs.Num() == 1)
		{
			OutRef = Refs[0];
			return true;
		}
		OutError = FString::Printf(TEXT("%d Export nodes: pass index= or name="), Refs.Num());
		return false;
	}

	void WriteExportParams(UPCGGraph* Graph, const FExportNodeRef& Ref, const FPVExportParams& Staged)
	{
		Graph->Modify();
		Ref.Node->Modify();
		Ref.Settings->Modify();
		*Ref.Params = Staged;
#if WITH_EDITOR
		FPropertyChangedEvent Event(Ref.Property);
		// UPCGSettings redeclares PostEditChangeProperty as protected (PCGSettings.h:517/541); call via the public UObject declaration.
		static_cast<UObject*>(Ref.Settings)->PostEditChangeProperty(Event);
		Graph->ForceNotificationForEditor(EPCGChangeType::Settings);
#endif
		Graph->MarkPackageDirty();
	}

	sol::table AssetsOfClass(sol::state_view& Lua, const TCHAR* ClassName, const TCHAR* ScanPath)
	{
		sol::table Items = Lua.create_table();
		IAssetRegistry* Registry = IAssetRegistry::Get();
		if (!Registry)
		{
			return Items;
		}
		FARFilter Filter;
		Filter.ClassPaths.Add(FTopLevelAssetPath(FName(TEXT("/Script/ProceduralVegetation")), FName(ClassName)));
		if (FCString::Stricmp(ClassName, TEXT("ProceduralVegetationPreset")) == 0)
		{
			// The plugin's StarterContent presets are grower presets (a sibling UDataAsset, not a subclass).
			Filter.ClassPaths.Add(FTopLevelAssetPath(FName(TEXT("/Script/ProceduralVegetation")), FName(TEXT("ProceduralVegetationGrowerPreset"))));
		}
		Filter.bRecursiveClasses = true;
		TArray<FAssetData> Assets;
		Registry->GetAssets(Filter, Assets);
		if (Assets.Num() == 0 && ScanPath)
		{
			Registry->ScanPathsSynchronous({ FString(ScanPath) }, /*bForceRescan=*/false);
			Registry->GetAssets(Filter, Assets);
		}
		Assets.Sort([](const FAssetData& A, const FAssetData& B) { return A.PackageName.LexicalLess(B.PackageName); });
		int32 Index = 1;
		for (const FAssetData& Asset : Assets)
		{
			sol::table T = Lua.create_table();
			T["name"] = TCHAR_TO_UTF8(*Asset.AssetName.ToString());
			T["path"] = TCHAR_TO_UTF8(*Asset.GetObjectPathString());
			T["package"] = TCHAR_TO_UTF8(*Asset.PackageName.ToString());
			Items[Index++] = T;
		}
		return Items;
	}

	bool ExportCommandRegistered()
	{
		return FInputBindingManager::Get().FindCommandInContext(FName(PVEditorCommandContext), FName(TEXT("Export"))).IsValid();
	}

	/**
	 * Registry-only probe for the shipped sample plant: never loads the asset (a synchronous load
	 * of PVE_Sample_Plant_01 plus its graph takes seconds), scans /ProceduralVegetationEditor once
	 * on demand like AssetsOfClass. IAssetRegistry::GetAssetsByPackageName (IAssetRegistry.h:298).
	 */
	bool SampleAssetRegistered()
	{
		IAssetRegistry* Registry = IAssetRegistry::Get();
		if (!Registry)
		{
			return false;
		}
		TArray<FAssetData> Assets;
		Registry->GetAssetsByPackageName(FName(SampleAssetPath), Assets);
		if (Assets.Num() == 0)
		{
			Registry->ScanPathsSynchronous({ FString(TEXT("/ProceduralVegetationEditor")) }, /*bForceRescan=*/false);
			Registry->GetAssetsByPackageName(FName(SampleAssetPath), Assets);
		}
		return Assets.Num() > 0;
	}

	sol::table SupportTable(sol::state_view& Lua)
	{
		sol::table T = Lua.create_table();
		FString Reason;
		const bool bSupported = NSAIVegetationJobs::IsSupported(Reason);
		const TSharedPtr<IPlugin> Plugin = IPluginManager::Get().FindPlugin(TEXT("ProceduralVegetationEditor"));
		T["ok"] = true;
		T["available"] = bSupported;
		T["plugin_enabled"] = Plugin.IsValid() && Plugin->IsEnabled();
		T["engine_version"] = TCHAR_TO_UTF8(*FString::Printf(TEXT("%d.%d"), ENGINE_MAJOR_VERSION, ENGINE_MINOR_VERSION));
		T["reason"] = TCHAR_TO_UTF8(*Reason);
		T["generation_available"] = NSAIPCGStandalone::IsSupported();
		T["export_command_registered"] = ExportCommandRegistered();
		T["export_class_loaded"] = ExportSettingsClass() != nullptr;
		T["sample_asset"] = TCHAR_TO_UTF8(SampleAssetPath);
		T["sample_asset_available"] = SampleAssetRegistered();
		T["export_mode"] = "editor_command";
		return T;
	}

	TArray<FLuaFunctionDoc> VegetationDocs = {
		{
			TEXT("vegetation_support()"),
			TEXT("Procedural Vegetation availability: {ok, available, plugin_enabled, engine_version, reason, generation_available, export_command_registered, sample_asset, sample_asset_available, export_mode='editor_command'}. Absent on UE 5.7 and older."),
			TEXT("local s = vegetation_support(); if not s.available then print(s.reason) end")
		},
		{
			TEXT("open_asset(veg_path).info()"),
			TEXT("{name, path, class='ProceduralVegetation', graph_path, is_vegetation=true, has_graph, is_embedded_subgraph, export_node_count, export_nodes_valid, generation_available, pcg={...inner PCG graph info...}}."),
			TEXT("local veg = open_asset('/Game/Trees/Oak'); print(veg:info().export_node_count)")
		},
		{
			TEXT("open_asset(veg_path).list(kind, opts?)"),
			TEXT("export_nodes -> {{index, handle, title, mesh_name, folder, replace_policy, mesh_type, nanite_foliage, nanite_shape, collision, collision_generation, wind_settings, output_package, valid, error}}; export_data {job?} -> per Export node the inspected input data after generate({inspect=true}) ({node_index, title, has_data, has_mesh_data, groups={name=count}, has_foliage}); presets -> ProceduralVegetationPreset assets; wind_settings -> PVWindSettings assets. Any other kind (nodes, edges, parameters, components, resources, interop_kinds...) is delegated to the inner PCG graph handle."),
			TEXT("for _, e in ipairs(veg:list('export_nodes')) do print(e.index, e.mesh_name, e.valid, e.error) end")
		},
		{
			TEXT("open_asset(veg_path).configure(\"export_node\", { index=|name=, mesh_name=, folder=, replace_policy=, mesh_type=, nanite_foliage=, nanite_shape=, collision=, collision_generation=, wind_settings= })"),
			TEXT("Stage FPVExportParams on a copy, run the engine's FPVExportParams::Validate (asset path/name, skeleton name, Replace conflicts) and write under one transaction with PostEditChangeProperty. Refuses on the first unknown key, bad enum name, empty mesh_name or invalid folder without touching the node. Other kinds delegate to the PCG handle (node, graph, parameter...)."),
			TEXT("assert(veg:configure('export_node', { index=e.index, mesh_name='Oak_A', folder='/Game/Trees/Exports', replace_policy='Append', mesh_type='StaticMesh' }))")
		},
		{
			TEXT("open_asset(veg_path).add(\"export_node\", { x=, y=, from_handle=, from_pin=, ...export options })"),
			TEXT("Spawn an Export node (title 'Export') on the inner graph through add_node on the owning asset path (so the ProceduralVegetation capability resolver, not a plain PCG editor, provides the editor graph), optional auto-connect, then apply the validated export options. Returns {handle, index, title, params}. Other kinds (parameter, node, terrain_writeback) delegate to the PCG handle; node spawns there also go through the owning asset path."),
			TEXT("local n = veg:add('export_node', { mesh_name='Oak_A', folder='/Game/Trees/Exports', from_handle=last.handle, from_pin='Out' })")
		},
		{
			TEXT("open_asset(veg_path).remove(kind, id)"),
			TEXT("Delegated to the inner PCG graph handle: remove('parameter', name) and the other PCG remove kinds. Export nodes are removed with delete_node(handle) (handles from list('export_nodes') or add('export_node'))."),
			TEXT("assert(veg:remove('parameter', 'Density'))")
		},
		{
			TEXT("open_asset(veg_path).generate({ seed=42, inspect=true })"),
			TEXT("Run the vegetation graph on a UPCGDefaultExecutionSource exactly as the PV editor does (bypasses the standalone-usage refusal for UProceduralVegetationGraph only). inspect=true enables execution inspection so list('export_data') can report the UPVMeshData groups at each Export node. Returns the job table; poll pcg_generation_status(id), cancel with pcg_generation_cancel(id)."),
			TEXT("local job = veg:generate({ seed = 7, inspect = true }); repeat playtest_wait(0.25) until pcg_generation_status(job.id).finished")
		},
		{
			TEXT("open_asset(veg_path).generate_standalone({ seed=42, inspect=true })"),
			TEXT("Alias of generate(): the same PVE-aware job (execution source, inspection, shared pcg_generation_* registry). Exists so scripts written against the plain PCG handle keep working on a vegetation handle."),
			TEXT("local job = veg:generate_standalone({ seed = 7 })")
		},
		{
			TEXT("open_asset(veg_path).generate_report(force?, opts?)"),
			TEXT("Delegated to the inner PCG graph handle: level components that reference the inner graph, with the structured skip reasons (no_bounds|not_activated|runtime_managed) and dry_run support. Vegetation assets are normally generated with generate(), not through level components."),
			TEXT("local rep = veg:generate_report(false, { dry_run = true }); print(rep.total, #rep.skipped)")
		},
		{
			TEXT("open_asset(veg_path).close_editor()"),
			TEXT("Close every open asset editor for this vegetation asset (UAssetEditorSubsystem::CloseAllEditorsForAsset via NeoLuaEditor::CloseAssetEditorsFor, which also drops the NeoStack-opened record). Returns {ok=true, closed=n}. Use it after read_graph/add_node opened the Procedural Vegetation editor and before delete_asset or Undo-heavy work."),
			TEXT("veg:close_editor(); delete_asset(veg_path)")
		},
		{
			TEXT("open_asset(veg_path).export({ mode='editor' })"),
			TEXT("Editor-command export: finds the open Procedural Vegetation editor for this asset and executes its 'Export' command (context PVPCGEditor), which opens Epic's export dialog and runs FPVExporter. Headless/unattended sessions and sessions without the editor open return {ok=false, reason='editor_only'|'editor_not_open'|'no_export_nodes'|'invalid_export_params', hint, invalid={...}} and never block on a modal."),
			TEXT("local r = veg:export(); if not r.ok then print(r.reason, r.hint) end")
		}
	};
}

namespace NSAIVegetationExtension
{
	const TCHAR* ExportSettingsClassPath()
	{
		return ExportClassPath;
	}

	const TArray<FLuaFunctionDoc>& GetVegetationLuaDocs()
	{
		return VegetationDocs;
	}

	void RegisterCapabilities(FNeoStackExtensionRegistrar& Registrar, const FString& ExtensionId)
	{
		// The inner graph's editor graph: FPCGEditor::GetPCGEditorGraph when the PV editor already
		// created one; otherwise open the asset editor (the PV editor initialises the graph, generates
		// and inspects; see PVEditor.cpp:85-107) and wait for the graph.
		TFunction<bool(UObject*, TArray<FResolvedGraphInfo>&)> GraphResolver =
			[](UObject* Asset, TArray<FResolvedGraphInfo>& OutGraphs) -> bool
			{
				UProceduralVegetationInterface* Veg = Cast<UProceduralVegetationInterface>(Asset);
				UPCGGraphInterface* GraphInterface = Veg ? Veg->GetGraph() : nullptr;
				UPCGGraph* Graph = GraphInterface ? GraphInterface->GetGraph() : nullptr;
				if (!Graph)
				{
					return false;
				}
				UEdGraph* EditorGraph = reinterpret_cast<UEdGraph*>(FPCGEditor::GetPCGEditorGraph(Graph));
				if (!EditorGraph)
				{
					EditorGraph = LuaGraphResolver::EnsureEditorGraphViaEditorOpen(Asset, [Graph](UObject* /*A*/) -> UEdGraph*
					{
						return reinterpret_cast<UEdGraph*>(FPCGEditor::GetPCGEditorGraph(Graph));
					});
				}
				if (EditorGraph)
				{
					OutGraphs.Add(FResolvedGraphInfo(TEXT("ProceduralVegetationGraph"), EditorGraph));
				}
				return true;
			};

		Registrar.RegisterAssetCapability(
			ExtensionId,
			TEXT("ProceduralVegetation"),
			TEXT("_enrich_vegetation"),
			[](UObject* Asset) -> bool
			{
				// UProceduralVegetation (content-browser asset) and UProceduralVegetationInstance both derive
				// from UProceduralVegetationInterface (ProceduralVegetation.h:47-57); neither is a UPCGGraphInterface,
				// so the PCG capability never claims them.
				return Cast<UProceduralVegetationInterface>(Asset) != nullptr;
			},
			MoveTemp(GraphResolver));
	}

	void BindVegetationLua(sol::state& Lua, FLuaSessionData& Session)
	{
		Lua.set_function("vegetation_support", [](sol::this_state S) -> sol::object
		{
			sol::state_view LuaView(S);
			return SupportTable(LuaView);
		});

		Lua.set_function("_enrich_vegetation", [&Session](sol::table AssetObj, sol::this_state S)
		{
			sol::state_view Lua(S);
			const FString FPath = NeoLuaStr::ToFString(AssetObj.get_or<std::string>("path", ""));
			UProceduralVegetationInterface* Veg = NeoLuaAsset::Resolve<UProceduralVegetationInterface>(FPath);
			if (!Veg)
			{
				Session.Log(FString::Printf(TEXT("[FAIL] open_asset(\"%s\") -> not a ProceduralVegetation asset"), *FPath));
				return;
			}
			TWeakObjectPtr<UProceduralVegetationInterface> WeakVeg(Veg);
			auto GetGraph = [WeakVeg]() -> UPCGGraph*
			{
				UProceduralVegetationInterface* V = WeakVeg.Get();
				UPCGGraphInterface* GI = V ? V->GetGraph() : nullptr;
				return GI ? GI->GetGraph() : nullptr;
			};

			// Inner PCG handle: the whole PCG surface (nodes, edges, parameters, components, resources,
			// interop kinds, standalone jobs) is reused on <asset>:ProceduralVegetationGraph.
			sol::table Pcg = Lua.create_table();
			UPCGGraph* Graph = GetGraph();
			if (Graph)
			{
				Pcg["path"] = TCHAR_TO_UTF8(*Graph->GetPathName());
				Pcg["type"] = TCHAR_TO_UTF8(*Graph->GetClass()->GetName());
				Pcg["class"] = TCHAR_TO_UTF8(*Graph->GetClass()->GetPathName());
				// Node spawns from the inner handle (add('node'), add('terrain_writeback')) must go through
				// add_node on the OWNING asset, not on the <asset>:ProceduralVegetationGraph subobject: the
				// subobject is a UPCGGraphInterface, so the core would let the PCG capability claim it and
				// open a plain FPCGEditor on a non-asset when no editor graph exists yet. The asset path is
				// claimed by the ProceduralVegetation capability registered in RegisterCapabilities instead.
				Pcg["add_node_path"] = TCHAR_TO_UTF8(*Veg->GetPathName());
				sol::protected_function Enrich = Lua["_enrich_pcg"];
				if (Enrich.valid())
				{
					sol::protected_function_result R = Enrich(Pcg);
					if (!R.valid())
					{
						sol::error E = R;
						Session.Log(FString::Printf(TEXT("[WARN] _enrich_vegetation -> PCG enrichment failed: %s"), UTF8_TO_TCHAR(E.what())));
					}
				}
				else
				{
					Session.Log(TEXT("[WARN] _enrich_vegetation -> _enrich_pcg is not bound (PCG integration inactive); only vegetation verbs are available"));
				}
				AssetObj["graph_path"] = TCHAR_TO_UTF8(*Graph->GetPathName());
			}
			else
			{
				Session.Log(FString::Printf(TEXT("[WARN] open_asset(\"%s\") -> the vegetation asset has no graph yet"), *FPath));
			}
			AssetObj["_pcg"] = Pcg;
			AssetObj["is_vegetation"] = true;

			AssetObj["_help_text"] =
				"Procedural Vegetation asset (UE 5.8+). The inner PCG graph is edited with the ordinary PCG verbs\n"
				"(list('nodes'), configure('node', ...), add('parameter', ...), add_node/connect/read_graph on this asset path).\n"
				"\n"
				"Vegetation verbs:\n"
				"  info()                                   — asset + inner graph summary (export_node_count, export_nodes_valid, pcg={...})\n"
				"  list('export_nodes')                     — Export nodes with their FPVExportParams and validity\n"
				"  list('export_data', {job=?})             — UPVMeshData groups at each Export node after generate({inspect=true})\n"
				"  list('presets') / list('wind_settings')  — ProceduralVegetationPreset / PVWindSettings assets\n"
				"  configure('export_node', {index=|name=, mesh_name=, folder=, replace_policy=, mesh_type=, nanite_foliage=, nanite_shape=, collision=, collision_generation=, wind_settings=})\n"
				"  add('export_node', {x=, y=, from_handle=, from_pin=, ...export options}) — spawn + configure an Export node\n"
				"  generate({seed=42, inspect=true})        — run the graph as the PV editor does; poll pcg_generation_status(job.id)\n"
				"  generate_standalone(opts)                — alias of generate()\n"
				"  generate_report(force?, opts?)           — delegated: level components referencing the inner graph, structured skip reasons\n"
				"  export({mode='editor'})                  — dispatch the PV editor's Export command (interactive); headless -> structured refusal\n"
				"  close_editor()                           — close the Procedural Vegetation editor for this asset ({ok, closed})\n"
				"Any other list/configure/add/remove kind is delegated to the inner PCG graph handle; node spawns use the asset path\n"
				"so the ProceduralVegetation capability resolver (not a plain PCG editor) owns the editor graph.\n";

			// ---- delegation to the inner PCG handle ----
			auto Delegate = [Pcg, &Session](const char* Fn, sol::variadic_args Args, sol::this_state S2) -> sol::object
			{
				sol::object FnObj = Pcg[Fn];
				if (!FnObj.valid() || FnObj.get_type() != sol::type::function)
				{
					Session.Log(FString::Printf(TEXT("[FAIL] %s -> the inner PCG graph handle is unavailable (asset has no graph or PCG integration inactive)"), UTF8_TO_TCHAR(Fn)));
					return sol::lua_nil;
				}
				sol::protected_function F = FnObj.as<sol::protected_function>();
				sol::protected_function_result R = F(Pcg, Args);
				if (!R.valid())
				{
					sol::error E = R;
					Session.Log(FString::Printf(TEXT("[FAIL] %s -> %s"), UTF8_TO_TCHAR(Fn), UTF8_TO_TCHAR(E.what())));
					return sol::lua_nil;
				}
				return R.get<sol::object>();
			};

			// ================================================================
			// info()
			// ================================================================
			AssetObj.set_function("info", [WeakVeg, GetGraph, Pcg, &Session](sol::table /*self*/, sol::this_state S2) -> sol::object
			{
				sol::state_view L(S2);
				UProceduralVegetationInterface* V = WeakVeg.Get();
				if (!V)
				{
					Session.Log(TEXT("[FAIL] info() -> vegetation asset was unloaded"));
					return sol::lua_nil;
				}
				sol::table Result = L.create_table();
				UPCGGraph* G = GetGraph();
				Result["name"] = TCHAR_TO_UTF8(*V->GetName());
				Result["path"] = TCHAR_TO_UTF8(*V->GetPathName());
				Result["class"] = TCHAR_TO_UTF8(*V->GetClass()->GetName());
				Result["is_vegetation"] = true;
				Result["has_graph"] = G != nullptr;
				Result["graph_path"] = G ? TCHAR_TO_UTF8(*G->GetPathName()) : "";
				Result["graph_class"] = G ? TCHAR_TO_UTF8(*G->GetClass()->GetName()) : "";
				if (const UProceduralVegetationGraph* VegGraph = Cast<UProceduralVegetationGraph>(G))
				{
					Result["is_embedded_subgraph"] = VegGraph->IsEmbeddedSubgraph();
				}
				const TArray<FExportNodeRef> Exports = CollectExportNodes(G);
				int32 Valid = 0;
				for (const FExportNodeRef& Ref : Exports)
				{
					FString Error;
					if (Ref.Params->Validate(Error)) ++Valid;
				}
				Result["export_node_count"] = Exports.Num();
				Result["export_nodes_valid"] = Valid;
				FString Reason;
				Result["generation_available"] = NSAIVegetationJobs::IsSupported(Reason);
				Result["export_command_registered"] = ExportCommandRegistered();
				sol::object InfoFn = Pcg["info"];
				if (InfoFn.valid() && InfoFn.get_type() == sol::type::function)
				{
					sol::protected_function_result R = InfoFn.as<sol::protected_function>()(Pcg);
					if (R.valid())
					{
						Result["pcg"] = R.get<sol::object>();
					}
				}
				Session.Log(FString::Printf(TEXT("[OK] info() -> %s: %d export node(s), %d valid"), *V->GetName(), Exports.Num(), Valid));
				return Result;
			});

			// ================================================================
			// list(kind, opts?)
			// ================================================================
			AssetObj.set_function("list", [GetGraph, Pcg, &Session](sol::table Self, sol::optional<std::string> KindOpt, sol::optional<sol::table> Opts, sol::this_state S2) -> sol::object
			{
				sol::state_view L(S2);
				const FString Kind = NeoLuaStr::ToFStringOpt(KindOpt, TEXT("all"));
				UPCGGraph* G = GetGraph();

				if (Kind.Equals(TEXT("export_nodes"), ESearchCase::IgnoreCase) || Kind.Equals(TEXT("export_node"), ESearchCase::IgnoreCase) || Kind.Equals(TEXT("exports"), ESearchCase::IgnoreCase))
				{
					sol::table Result = L.create_table();
					int32 Index = 1;
					for (const FExportNodeRef& Ref : CollectExportNodes(G))
					{
						sol::table Entry = ExportParamsToTable(L, *Ref.Params);
						Entry["index"] = Ref.Index;
						Entry["title"] = TCHAR_TO_UTF8(*Ref.Node->GetNodeTitle(EPCGNodeTitleType::ListView).ToString());
						Entry["settings_class"] = TCHAR_TO_UTF8(*Ref.Settings->GetClass()->GetName());
						Entry["node_path"] = TCHAR_TO_UTF8(*Ref.Node->GetPathName());
						const FString Handle = NSAIPCGNodeSpawn::RegisterEditorHandles(Session, G, Ref.Node);
						Entry["handle"] = TCHAR_TO_UTF8(*Handle);
						Result[Index++] = Entry;
					}
					Session.Log(FString::Printf(TEXT("[OK] list(\"export_nodes\") -> %d"), Index - 1));
					return Result;
				}

				if (Kind.Equals(TEXT("export_data"), ESearchCase::IgnoreCase))
				{
					int32 JobId = 0;
					if (Opts.has_value() && Opts.value()["job"].is<double>())
					{
						JobId = static_cast<int32>(Opts.value()["job"].get<double>());
					}
					else if (sol::object Last = Self["_last_job"]; Last.is<double>())
					{
						JobId = static_cast<int32>(Last.as<double>());
					}
					if (JobId <= 0)
					{
						Session.Log(TEXT("[FAIL] list(\"export_data\") -> no generation job; call generate({ inspect = true }) first or pass { job = id }"));
						return sol::lua_nil;
					}
					NSAIPCGStandalone::FJobSnapshot Job;
					if (!NSAIPCGStandalone::GetSnapshot(JobId, Job))
					{
						Session.Log(FString::Printf(TEXT("[FAIL] list(\"export_data\") -> unknown job %d"), JobId));
						return sol::lua_nil;
					}
					sol::table Result = L.create_table();
					Result["job"] = JobId;
					Result["status"] = TCHAR_TO_UTF8(*Job.Status);
					Result["finished"] = Job.bFinished;
					Result["inspection_enabled"] = Job.bInspectionEnabled;
					sol::table Items = L.create_table();
					int32 Index = 1;
					for (const NSAIPCGStandalone::FInspectedNodeSummary& Node : Job.InspectedNodes)
					{
						sol::table E = L.create_table();
						E["node_index"] = Node.NodeIndex;
						E["title"] = TCHAR_TO_UTF8(*Node.NodeTitle);
						E["pin"] = TCHAR_TO_UTF8(*Node.Pin);
						E["has_data"] = Node.bHasData;
						bool bMesh = false, bFoliage = false;
						sol::table Groups = L.create_table();
						FString DataClass;
						for (const TPair<FString, FString>& Pair : Node.Extra)
						{
							if (Pair.Key == TEXT("mesh_data")) bMesh = true;
							else if (Pair.Key == TEXT("has_foliage")) bFoliage = true;
							else if (Pair.Key == TEXT("data_class")) DataClass = Pair.Value;
							else if (Pair.Key.StartsWith(TEXT("group:"))) Groups[TCHAR_TO_UTF8(*Pair.Key.Mid(6))] = FCString::Atoi(*Pair.Value);
						}
						E["has_mesh_data"] = bMesh;
						E["has_foliage"] = bFoliage;
						E["data_class"] = TCHAR_TO_UTF8(*DataClass);
						E["groups"] = Groups;
						Items[Index++] = E;
					}
					Result["items"] = Items;
					Result["total"] = Index - 1;
					if (!Job.bFinished)
					{
						Result["running"] = true;
					}
					Session.Log(FString::Printf(TEXT("[OK] list(\"export_data\") -> job %d (%s), %d export node(s) inspected"), JobId, *Job.Status, Index - 1));
					return Result;
				}

				if (Kind.Equals(TEXT("presets"), ESearchCase::IgnoreCase))
				{
					sol::table Items = AssetsOfClass(L, TEXT("ProceduralVegetationPreset"), TEXT("/ProceduralVegetationEditor"));
					Session.Log(FString::Printf(TEXT("[OK] list(\"presets\") -> %d"), static_cast<int32>(Items.size())));
					return Items;
				}
				if (Kind.Equals(TEXT("wind_settings"), ESearchCase::IgnoreCase))
				{
					sol::table Items = AssetsOfClass(L, TEXT("PVWindSettings"), TEXT("/ProceduralVegetationEditor"));
					Session.Log(FString::Printf(TEXT("[OK] list(\"wind_settings\") -> %d"), static_cast<int32>(Items.size())));
					return Items;
				}

				// Everything else belongs to the inner PCG graph handle.
				if (Kind.Equals(TEXT("all"), ESearchCase::IgnoreCase))
				{
					sol::protected_function InfoFn = Self["info"];
					return InfoFn.valid() ? InfoFn(Self).get<sol::object>() : sol::object(sol::lua_nil);
				}
				sol::object KindObj = KindOpt.has_value() ? sol::make_object(L, KindOpt.value()) : sol::make_object(L, sol::lua_nil);
				sol::object OptsObj = Opts.has_value() ? sol::object(Opts.value()) : sol::make_object(L, sol::lua_nil);
				sol::protected_function ListFn = Pcg["list"];
				if (!ListFn.valid())
				{
					Session.Log(FString::Printf(TEXT("[FAIL] list(\"%s\") -> the inner PCG graph handle is unavailable"), *Kind));
					return sol::lua_nil;
				}
				sol::protected_function_result R = ListFn(Pcg, KindObj, OptsObj);
				if (!R.valid())
				{
					sol::error E = R;
					Session.Log(FString::Printf(TEXT("[FAIL] list(\"%s\") -> %s"), *Kind, UTF8_TO_TCHAR(E.what())));
					return sol::lua_nil;
				}
				return R.get<sol::object>();
			});

			// ================================================================
			// configure(kind, opts)
			// ================================================================
			AssetObj.set_function("configure", [GetGraph, Pcg, &Session](sol::table /*self*/, const std::string& KindStr, sol::optional<sol::table> Opts, sol::this_state S2) -> sol::object
			{
				sol::state_view L(S2);
				const FString Kind = NeoLuaStr::ToFString(KindStr);
				if (Kind.Equals(TEXT("export_node"), ESearchCase::IgnoreCase) || Kind.Equals(TEXT("export"), ESearchCase::IgnoreCase))
				{
					UPCGGraph* G = GetGraph();
					if (!G)
					{
						Session.Log(TEXT("[FAIL] configure(\"export_node\") -> the vegetation asset has no graph"));
						return sol::lua_nil;
					}
					if (!Opts.has_value())
					{
						Session.Log(TEXT("[FAIL] configure(\"export_node\") -> params required: { index=|name=, mesh_name=, folder=, replace_policy=, mesh_type=, ... }"));
						return sol::lua_nil;
					}
					FExportNodeRef Ref;
					FString Error;
					if (!ResolveExportNode(G, Opts.value(), Ref, Error))
					{
						Session.Log(FString::Printf(TEXT("[FAIL] configure(\"export_node\") -> %s"), *Error));
						return sol::lua_nil;
					}
					FPVExportParams Staged = *Ref.Params;
					if (!StageExportParams(Opts.value(), Staged, Error))
					{
						Session.Log(FString::Printf(TEXT("[FAIL] configure(\"export_node\", index=%d) -> %s"), Ref.Index, *Error));
						return sol::lua_nil;
					}
					const FScopedTransaction Transaction(FText::FromString(TEXT("Vegetation: Configure Export Node")));
					WriteExportParams(G, Ref, Staged);
					Session.Log(FString::Printf(TEXT("[OK] configure(\"export_node\", index=%d) -> %s in %s (%s)"),
						Ref.Index, *Staged.MeshName.ToString(), *Staged.ContentBrowserFolder.Path, *EnumName(Staged.ReplacePolicy)));
					return sol::make_object(L, true);
				}
				sol::protected_function Fn = Pcg["configure"];
				if (!Fn.valid())
				{
					Session.Log(FString::Printf(TEXT("[FAIL] configure(\"%s\") -> the inner PCG graph handle is unavailable"), *Kind));
					return sol::lua_nil;
				}
				sol::object OptsObj = Opts.has_value() ? sol::object(Opts.value()) : sol::make_object(L, sol::lua_nil);
				sol::protected_function_result R = Fn(Pcg, KindStr, OptsObj);
				if (!R.valid())
				{
					sol::error E = R;
					Session.Log(FString::Printf(TEXT("[FAIL] configure(\"%s\") -> %s"), *Kind, UTF8_TO_TCHAR(E.what())));
					return sol::lua_nil;
				}
				return R.get<sol::object>();
			});

			// ================================================================
			// add(kind, opts)
			// ================================================================
			AssetObj.set_function("add", [WeakVeg, GetGraph, Pcg, &Session](sol::table /*self*/, const std::string& KindStr, sol::optional<sol::table> Opts, sol::this_state S2) -> sol::object
			{
				sol::state_view L(S2);
				const FString Kind = NeoLuaStr::ToFString(KindStr);
				if (Kind.Equals(TEXT("export_node"), ESearchCase::IgnoreCase) || Kind.Equals(TEXT("export"), ESearchCase::IgnoreCase))
				{
					UProceduralVegetationInterface* V = WeakVeg.Get();
					UPCGGraph* G = GetGraph();
					if (!V || !G)
					{
						Session.Log(TEXT("[FAIL] add(\"export_node\") -> the vegetation asset has no graph"));
						return sol::lua_nil;
					}
					UClass* ExportClass = ExportSettingsClass();
					if (!ExportClass)
					{
						Session.Log(TEXT("[FAIL] add(\"export_node\") -> UPVExportSettings class not loaded (ProceduralVegetation module)"));
						return sol::lua_nil;
					}
					sol::table O = Opts.has_value() ? Opts.value() : L.create_table();
					// Stage on the constructor defaults of a transient export settings object
					// (UPVExportSettings(): /Game/ProceduralVegetation, 'Export', default wind settings).
					UObject* Probe = NewObject<UObject>(GetTransientPackage(), ExportClass, NAME_None, RF_Transient);
					FPVExportParams* ProbeParams = ExportParamsOf(Probe);
					if (!ProbeParams)
					{
						Session.Log(TEXT("[FAIL] add(\"export_node\") -> UPVExportSettings::ExportSettings is not an FPVExportParams (engine contract changed)"));
						return sol::lua_nil;
					}
					FPVExportParams Staged = *ProbeParams;
					Probe->MarkAsGarbage();
					FString Error;
					if (!StageExportParams(O, Staged, Error))
					{
						Session.Log(FString::Printf(TEXT("[FAIL] add(\"export_node\") -> %s"), *Error));
						return sol::lua_nil;
					}

					const FScopedTransaction Transaction(FText::FromString(TEXT("Vegetation: Add Export Node")));
					G->Modify();
					NSAIPCGNodeSpawn::FSpawnRequest Request;
					// The owning asset path, never the <asset>:ProceduralVegetationGraph subobject: add_node on
					// the asset is claimed by the ProceduralVegetation capability (RegisterCapabilities), whose
					// resolver returns the PV editor's graph. Passing the subobject would let the PCG capability
					// claim it and open a plain FPCGEditor on a non-asset when no editor graph exists yet, and
					// handles from read_graph(veg_path) and this spawn would come from two editor graphs.
					Request.AssetPath = V->GetPathName();
					Request.Title = TEXT("Export");
					Request.SettingsClass = ExportClass;
					Request.X = O.get_or("x", 0.0);
					Request.Y = O.get_or("y", 0.0);
					Request.FromHandle = NeoLuaStr::ToFString(O.get_or<std::string>("from_handle", ""));
					Request.FromPin = NeoLuaStr::ToFString(O.get_or<std::string>("from_pin", ""));
					NSAIPCGNodeSpawn::FSpawnResult Spawned;
					if (!NSAIPCGNodeSpawn::Spawn(L, Session, G, Request, Spawned, Error))
					{
						Session.Log(FString::Printf(TEXT("[FAIL] add(\"export_node\") -> %s"), *Error));
						return sol::lua_nil;
					}
					FExportNodeRef Ref;
					Ref.Index = Spawned.Index;
					Ref.Node = Spawned.Node;
					Ref.Settings = Spawned.Settings;
					Ref.Params = ExportParamsOf(Ref.Settings, &Ref.Property);
					if (!Ref.Params)
					{
						Session.Log(TEXT("[FAIL] add(\"export_node\") -> spawned node has no FPVExportParams"));
						return sol::lua_nil;
					}
					WriteExportParams(G, Ref, Staged);
					sol::table Result = L.create_table();
					Result["handle"] = TCHAR_TO_UTF8(*Spawned.Handle);
					Result["index"] = Spawned.Index;
					Result["title"] = TCHAR_TO_UTF8(*Spawned.Title);
					Result["node_path"] = TCHAR_TO_UTF8(*Spawned.Node->GetPathName());
					Result["via_schema"] = Spawned.bViaSchema;
					Result["params"] = ExportParamsToTable(L, Staged);
					Session.Log(FString::Printf(TEXT("[OK] add(\"export_node\") -> index=%d handle=%s mesh_name=%s folder=%s"),
						Spawned.Index, *Spawned.Handle, *Staged.MeshName.ToString(), *Staged.ContentBrowserFolder.Path));
					return Result;
				}
				sol::protected_function Fn = Pcg["add"];
				if (!Fn.valid())
				{
					Session.Log(FString::Printf(TEXT("[FAIL] add(\"%s\") -> the inner PCG graph handle is unavailable"), *Kind));
					return sol::lua_nil;
				}
				sol::object OptsObj = Opts.has_value() ? sol::object(Opts.value()) : sol::make_object(L, sol::lua_nil);
				sol::protected_function_result R = Fn(Pcg, KindStr, OptsObj);
				if (!R.valid())
				{
					sol::error E = R;
					Session.Log(FString::Printf(TEXT("[FAIL] add(\"%s\") -> %s"), *Kind, UTF8_TO_TCHAR(E.what())));
					return sol::lua_nil;
				}
				return R.get<sol::object>();
			});

			AssetObj.set_function("remove", [Delegate](sol::table /*self*/, sol::variadic_args Args, sol::this_state S2) -> sol::object
			{
				return Delegate("remove", Args, S2);
			});
			AssetObj.set_function("generate_report", [Delegate](sol::table /*self*/, sol::variadic_args Args, sol::this_state S2) -> sol::object
			{
				return Delegate("generate_report", Args, S2);
			});

			// ================================================================
			// generate({ seed, inspect })
			// ================================================================
			auto Generate = [WeakVeg, &Session](sol::table Self, sol::optional<sol::table> Opts, sol::this_state S2) -> sol::object
			{
				sol::state_view L(S2);
				UProceduralVegetationInterface* V = WeakVeg.Get();
				if (!V)
				{
					Session.Log(TEXT("[FAIL] generate() -> vegetation asset was unloaded"));
					return sol::lua_nil;
				}
				int32 Seed = 42;
				bool bInspect = true;
				if (Opts.has_value())
				{
					sol::object SeedObj = Opts.value()["seed"];
					if (SeedObj.is<double>())
					{
						Seed = static_cast<int32>(SeedObj.as<double>());
					}
					else if (SeedObj.valid() && !SeedObj.is<sol::lua_nil_t>())
					{
						Session.Log(TEXT("[FAIL] generate() -> 'seed' must be a number"));
						return sol::lua_nil;
					}
					sol::object InspectObj = Opts.value()["inspect"];
					if (InspectObj.is<bool>())
					{
						bInspect = InspectObj.as<bool>();
					}
					else if (InspectObj.valid() && !InspectObj.is<sol::lua_nil_t>())
					{
						Session.Log(TEXT("[FAIL] generate() -> 'inspect' must be a boolean"));
						return sol::lua_nil;
					}
				}
				FString Error;
				const int32 JobId = NSAIVegetationJobs::Start(V, Seed, bInspect, Error);
				if (JobId <= 0)
				{
					Session.Log(FString::Printf(TEXT("[FAIL] generate() -> %s"), *Error));
					return sol::lua_nil;
				}
				Self["_last_job"] = JobId;
				NSAIPCGStandalone::FJobSnapshot Job;
				NSAIPCGStandalone::GetSnapshot(JobId, Job);
				Session.Log(FString::Printf(TEXT("[OK] generate(seed=%d, inspect=%s) -> job %d (%s)"), Seed, bInspect ? TEXT("true") : TEXT("false"), JobId, *Job.Status));
				return NSAIPCGStandalone::JobSnapshotToLuaTable(L, Job);
			};
			AssetObj.set_function("generate", Generate);
			AssetObj.set_function("generate_standalone", Generate);

			// ================================================================
			// close_editor()
			// ================================================================
			// The capability resolver opens the Procedural Vegetation editor when read_graph/add_node
			// run before any editor graph exists. A rooted editor during UndoTransaction or under
			// delete_asset can crash; this is the explicit close.
			AssetObj.set_function("close_editor", [WeakVeg, &Session](sol::table /*self*/, sol::this_state S2) -> sol::object
			{
				sol::state_view L(S2);
				UProceduralVegetationInterface* V = WeakVeg.Get();
				if (!V)
				{
					Session.Log(TEXT("[FAIL] close_editor() -> vegetation asset was unloaded"));
					return sol::lua_nil;
				}
				const int32 Closed = NeoLuaEditor::CloseAssetEditorsFor(V);
				sol::table Result = L.create_table();
				Result["ok"] = true;
				Result["closed"] = Closed;
				Session.Log(FString::Printf(TEXT("[OK] close_editor() -> %d editor(s) closed for %s"), Closed, *V->GetName()));
				return Result;
			});

			// ================================================================
			// export({ mode='editor' })
			// ================================================================
			AssetObj.set_function("export", [WeakVeg, GetGraph, &Session](sol::table /*self*/, sol::optional<sol::table> Opts, sol::this_state S2) -> sol::object
			{
				sol::state_view L(S2);
				sol::table Result = L.create_table();
				auto Refuse = [&](const TCHAR* Reason, const FString& Hint) -> sol::object
				{
					Result["ok"] = false;
					Result["reason"] = TCHAR_TO_UTF8(Reason);
					Result["hint"] = TCHAR_TO_UTF8(*Hint);
					Result["mode"] = "editor";
					Session.Log(FString::Printf(TEXT("[FAIL] export() -> %s: %s"), Reason, *Hint));
					return Result;
				};
				UProceduralVegetationInterface* V = WeakVeg.Get();
				if (!V)
				{
					return Refuse(TEXT("asset_unloaded"), TEXT("re-open the vegetation asset"));
				}
				const FString Mode = Opts.has_value() ? NeoLuaStr::ToFString(Opts.value().get_or<std::string>("mode", "editor")) : TEXT("editor");
				if (!Mode.Equals(TEXT("editor"), ESearchCase::IgnoreCase))
				{
					return Refuse(TEXT("editor_only"), FString::Printf(TEXT("mode '%s' is not available: FPVExporter and PV::Export are private, unexported editor symbols (PVExporter.h:77-108, PVExportHelper.h:41-119), so only the editor-command path is supported"), *Mode));
				}
				UPCGGraph* G = GetGraph();
				const TArray<FExportNodeRef> Exports = CollectExportNodes(G);
				if (Exports.Num() == 0)
				{
					return Refuse(TEXT("no_export_nodes"), TEXT("add an Export node with add(\"export_node\", { mesh_name=, folder= }) and wire the mesh output into it"));
				}
				sol::table Invalid = L.create_table();
				int32 InvalidCount = 0;
				for (const FExportNodeRef& Ref : Exports)
				{
					FString Error;
					if (!Ref.Params->Validate(Error))
					{
						sol::table E = L.create_table();
						E["index"] = Ref.Index;
						E["error"] = TCHAR_TO_UTF8(*Error);
						Invalid[++InvalidCount] = E;
					}
				}
				if (InvalidCount > 0)
				{
					Result["invalid"] = Invalid;
					return Refuse(TEXT("invalid_export_params"), TEXT("fix the listed Export nodes with configure(\"export_node\", ...) first"));
				}
				if (!GEditor)
				{
					return Refuse(TEXT("editor_only"), TEXT("no editor"));
				}
				const TSharedPtr<FUICommandInfo> Command = FInputBindingManager::Get().FindCommandInContext(FName(PVEditorCommandContext), FName(TEXT("Export")));
				if (!Command.IsValid())
				{
					return Refuse(TEXT("command_missing"), TEXT("the ProceduralVegetationEditor module has not registered its 'Export' command (context PVPCGEditor); open a vegetation asset editor once"));
				}
				TSharedPtr<IToolkit> Toolkit = FToolkitManager::Get().FindEditorForAsset(V);
				if (!Toolkit.IsValid())
				{
					return Refuse(TEXT("editor_not_open"), TEXT("open the Procedural Vegetation editor for this asset (open_editor(path)) and retry; export runs Epic's modal export dialog inside that editor"));
				}
				if (Toolkit->GetToolkitFName() != FName(PVEditorToolkitName))
				{
					return Refuse(TEXT("editor_mismatch"), FString::Printf(TEXT("the open editor is '%s', expected ProceduralVegetationEditor"), *Toolkit->GetToolkitFName().ToString()));
				}
				const TSharedPtr<FBaseToolkit> BaseToolkit = StaticCastSharedPtr<FBaseToolkit>(Toolkit);
				const TSharedRef<FUICommandList> Commands = BaseToolkit->GetToolkitCommands();
				const bool bCanExecute = Commands->CanExecuteAction(Command.ToSharedRef());
				Result["can_execute"] = bCanExecute;
				if (FApp::IsUnattended() || IsRunningCommandlet() || !FSlateApplication::IsInitialized())
				{
					return Refuse(TEXT("editor_only"), TEXT("this session is unattended/headless; the PV export opens SPVExportSelectionDialog and the overwrite packages dialog (PVEditor.cpp:825, PVExporter.cpp:319-342), which would block. Run export() from an interactive editor session."));
				}
				if (!bCanExecute)
				{
					return Refuse(TEXT("cannot_execute"), TEXT("the editor reports the Export command as not executable right now (generation in progress?)"));
				}
				const bool bExecuted = Commands->ExecuteAction(Command.ToSharedRef());
				Result["ok"] = bExecuted;
				Result["mode"] = "editor";
				Result["message"] = bExecuted
					? "Export command dispatched to the Procedural Vegetation editor; Epic's export dialog decides the output (assets are written by FPVExporter)."
					: "the Export command was not executed";
				Session.Log(FString::Printf(TEXT("[%s] export() -> editor command %s"), bExecuted ? TEXT("OK") : TEXT("FAIL"), bExecuted ? TEXT("dispatched") : TEXT("refused")));
				return Result;
			});
		});
	}
}

#endif // WITH_NSAI_VEGETATION_INTEGRATION
