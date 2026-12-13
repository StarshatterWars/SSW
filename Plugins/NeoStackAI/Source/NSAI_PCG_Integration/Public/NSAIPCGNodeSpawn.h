// Copyright 2026 Betide Studio. All Rights Reserved.
//
// Node spawning shared by the typed PCG interop helpers (NSAI_PCG_Integration) and the
// vegetation export-node helper (NSAI_Vegetation_Integration). Production path: the core
// Lua global add_node (schema action by display title, editor node handle returned);
// native fallback (no add_node bound, i.e. native automation tests): UPCGGraph::AddNodeOfType.

#pragma once

#include "CoreMinimal.h"
#include "Lua/LuaBindingRegistry.h"
#include "Lua/LuaStr.h"

class UPCGGraph;
class UPCGNode;
class UPCGSettings;

namespace NSAIPCGNodeSpawn
{
	struct FSpawnRequest
	{
		/**
		 * Asset path passed to add_node. Always the path of the ASSET whose registered capability
		 * resolver owns the editor graph (a UPCGGraph asset, or the owning UProceduralVegetation for
		 * an embedded <asset>:ProceduralVegetationGraph). Never a subobject graph path: the core
		 * would resolve it, let the PCG capability claim it and open a plain PCG editor on a
		 * non-asset when no editor graph exists yet. Ignored by the native fallback.
		 */
		FString AssetPath;
		/** Display title matched against the PCG editor schema actions. */
		FString Title;
		/** Settings class used by the native fallback (and to validate the spawned node's class). */
		UClass* SettingsClass = nullptr;
		double X = 0.0;
		double Y = 0.0;
		/** Optional auto-connect source (editor node handle + pin label). */
		FString FromHandle;
		FString FromPin;
	};

	struct FSpawnResult
	{
		UPCGNode* Node = nullptr;
		UPCGSettings* Settings = nullptr;
		/** Editor node GUID (schema path) or the UPCGNode path (native fallback). */
		FString Handle;
		FString Title;
		/** Index in UPCGGraph::GetNodes(). */
		int32 Index = -1;
		/** True when the node came from the schema action (add_node) path. */
		bool bViaSchema = false;
	};

	/** Spawns one node. Fails without touching the graph when the title/class cannot be resolved. */
	NSAI_PCG_INTEGRATION_API bool Spawn(sol::state_view Lua, FLuaSessionData& Session, UPCGGraph* Graph, const FSpawnRequest& Request, FSpawnResult& OutResult, FString& OutError);

	/** Connects two spawned nodes: Lua `connect` for schema handles, UPCGGraph::AddEdge otherwise. */
	NSAI_PCG_INTEGRATION_API bool Connect(sol::state_view Lua, FLuaSessionData& Session, UPCGGraph* Graph, const FSpawnResult& From, const FName& FromPin, const FSpawnResult& To, const FName& ToPin, FString& OutError);

	/** Maps an editor node handle from the session back to its UPCGNode (nullptr when unknown). */
	NSAI_PCG_INTEGRATION_API UPCGNode* FindPCGNodeForHandle(FLuaSessionData& Session, UPCGGraph* Graph, const FString& Handle);

	/** Registers the editor-graph nodes of a PCG graph in the session so handles resolve for connect(). Returns the handle of Node when found. */
	NSAI_PCG_INTEGRATION_API FString RegisterEditorHandles(FLuaSessionData& Session, UPCGGraph* Graph, const UPCGNode* Node);
}
