#pragma once

#include "CoreMinimal.h"
#include "BlueprintNodeSpawner.h"
#include "EdGraph/EdGraphSchema.h"
#include "Extensions/NeoStackExtensionTypes.h"
#include "Tools/NeoStackToolBase.h"
#include "UObject/StrongObjectPtr.h"

struct lua_State;
namespace sol { class state; }

class UBlueprint;
class UEdGraph;
class UEdGraphNode;
class UPackage;

/** Max trace entries per script execution — prevents runaway log() calls from exhausting memory.
 *  7341 lines ≈ 2MB at avg 280 bytes/line, which fits comfortably in a single MCP response. */
constexpr int32 LUA_MAX_TRACE_ENTRIES = 7341;

// Shared state for one script execution — all bindings can read/write this
struct NEOSTACKAI_API FLuaSessionData
{
	TArray<FString> Trace;

	// Packages which passed the transparent source-control edit gate during
	// this script. Mutation-heavy scripts pay for at most one provider refresh
	// per package. Explicit saves force a fresh verification.
	TSet<FName> EditablePackages;
	bool bEditAccessFailure = false;
	FString EditAccessFailure;

	bool EnsurePackageEditable(UPackage* Package, const TCHAR* Operation, bool bForceRefresh = false);
	bool EnsurePackageNameEditable(const FString& PackageName, const TCHAR* Operation, bool bForceRefresh = false);
	bool EnsureAssetEditable(UObject* Asset, const TCHAR* Operation, bool bForceRefresh = false);

	// Node map: add_node/read_graph store nodes here, connect/set_pin look them up.
	// Uses TWeakObjectPtr to prevent dangling pointers if nodes are deleted externally
	// (e.g., editor undo, user action, another script call).
	TMap<FString, TWeakObjectPtr<UEdGraphNode>> Nodes;

	// Spawner cache: find_nodes stores spawners here, add_node looks them up
	// Keyed by unique IDs we generate (not engine signatures, which collide for variable nodes).
	// Synthesized member-variable spawners are transient and have no action-database owner,
	// so the execute_script session must keep every discovered result alive until it ends.
	TMap<FString, TStrongObjectPtr<UBlueprintNodeSpawner>> CachedSpawners;
	int32 NextSpawnerId = 0;

	FString CacheSpawner(UBlueprintNodeSpawner* Spawner)
	{
		FString Id = FString::Printf(TEXT("spawner_%d"), NextSpawnerId++);
		CachedSpawners.Add(Id, TStrongObjectPtr<UBlueprintNodeSpawner>(Spawner));
		return Id;
	}

	UBlueprintNodeSpawner* FindCachedSpawner(const FString& Id) const
	{
		if (const TStrongObjectPtr<UBlueprintNodeSpawner>* Found = CachedSpawners.Find(Id))
		{
			return Found->Get();
		}
		return nullptr;
	}

	// Schema action cache: find_nodes stores schema actions here, add_node looks them up.
	// Used for non-Blueprint graphs (BehaviorTree, Material, SoundCue, EQS, etc.)
	// where nodes are created via FEdGraphSchemaAction::PerformAction() instead of UBlueprintNodeSpawner.
	struct FCachedSchemaAction
	{
		TSharedPtr<FEdGraphSchemaAction> Action;
		TWeakObjectPtr<UEdGraph> Graph;
	};
	TMap<FString, FCachedSchemaAction> CachedSchemaActions;
	int32 NextActionId = 0;

	FString CacheSchemaAction(TSharedPtr<FEdGraphSchemaAction> Action, UEdGraph* Graph)
	{
		FString Id = FString::Printf(TEXT("action_%d"), NextActionId++);
		CachedSchemaActions.Add(Id, { Action, Graph });
		return Id;
	}

	FCachedSchemaAction* FindCachedSchemaAction(const FString& Id)
	{
		return CachedSchemaActions.Find(Id);
	}

	// Loaded graphs for auto-resolving node handles. Weak references are
	// required because delete_asset() can force GC before this session ends.
	// UE's weak-pointer key funcs preserve index+serial identity after GC;
	// default equality collapses all stale weak pointers to nullptr.
	TSet<
		TWeakObjectPtr<UEdGraph>,
		TWeakObjectPtrSetKeyFuncs<TWeakObjectPtr<UEdGraph>>> LoadedGraphs;

	// Blueprint nodes added by add_node without explicit x/y this script run,
	// in creation order. Positioned from the final wiring at end-of-script
	// (NeoAutoPlace::PlaceAutoNodes) — after every connect() has run — or
	// earlier via the auto_place_nodes() binding. A node explicitly moved
	// off (0,0) before placement is left where the script put it.
	TArray<TWeakObjectPtr<UEdGraphNode>> AutoPlacedNodes;

	// Dirty graphs: track (Graph, Asset) pairs that need post-mutation finalization.
	// Finalized once at the end of script execution, not after every operation.
	// Both sides must be weak: ObjectTools::ForceDeleteObjects can collect a
	// graph and its owner inside the same Lua call that dirtied them.
	TMap<
		TWeakObjectPtr<UEdGraph>,
		TWeakObjectPtr<UObject>,
		FDefaultSetAllocator,
		TWeakObjectPtrMapKeyFuncs<
			TWeakObjectPtr<UEdGraph>,
			TWeakObjectPtr<UObject>>> DirtyGraphs;

	// Monotonic per-script mutation marker. Discovery can create transient UE
	// spawner/template transaction records without changing a user graph; the
	// segment runner uses this serial to distinguish those engine caches from a
	// successful NeoStack graph mutation that must be undone on later failure.
	uint64 GraphMutationSerial = 0;

	// Assets created by create_asset() during the currently executing coroutine
	// segment. A later error in that same segment uses this exact list for
	// compensation after transactional mutations are undone. Reset at every
	// ResumeSegment so successful work committed before an async yield is never
	// removed by a failure in a later segment.
	TArray<FString> CreatedAssetsThisSegment;

	void MarkGraphDirty(UEdGraph* Graph, UObject* Asset)
	{
		if (IsValid(Graph) && IsValid(Asset))
		{
			if (!EnsureAssetEditable(Asset, TEXT("graph mutation")))
			{
				return;
			}
			++GraphMutationSerial;
			DirtyGraphs.FindOrAdd(
				TWeakObjectPtr<UEdGraph>(Graph),
				TWeakObjectPtr<UObject>(Asset));
		}
	}

	// Mark a graph dirty using its owning asset (walks outer chain)
	void MarkGraphDirty(UEdGraph* Graph);

	// Finalize and remove this asset's pending graph mutations before an
	// explicit save. Later mutations re-register the graph normally.
	int32 FinalizeGraphsForAsset(UObject* Asset);

	// Image pipeline: Lua bindings add images here, pipeline copies to FScriptResult → FToolResult
	TArray<FToolResultImage> Images;

	void AddImage(const FString& Base64, const FString& MimeType, int32 Width, int32 Height)
	{
		FToolResultImage Img;
		Img.Base64Data = Base64;
		Img.MimeType = MimeType;
		Img.Width = Width;
		Img.Height = Height;
		Images.Add(MoveTemp(Img));
	}

	void AddImages(const TArray<FToolResultImage>& InImages)
	{
		Images.Append(InImages);
	}

	void Log(const FString& Entry) { if (Trace.Num() < LUA_MAX_TRACE_ENTRIES) Trace.Add(Entry); }

	// Find node by handle — if not in map, scans all loaded graphs
	UEdGraphNode* FindNode(const FString& Handle);

	// Register all nodes from a graph
	void RegisterGraphNodes(UEdGraph* Graph);
};

DECLARE_DELEGATE_TwoParams(FLuaBindingFunc, sol::state& /*Lua*/, FLuaSessionData& /*Session*/);

struct FLuaFunctionDoc
{
	FString Signature;
	FString Description;
	FString Returns;
};

struct FLuaBinding
{
	FString Name;
	TArray<FLuaFunctionDoc> Functions;
	FLuaBindingFunc Bind;
	FString OwnerExtensionId;
	FGuid RegistrationId;
};

class NEOSTACKAI_API FLuaBindingRegistry
{
public:
	static FLuaBindingRegistry& Get();

	void Register(const FString& Name, TArray<FLuaFunctionDoc> Functions, FLuaBindingFunc BindFunc);
	FNeoStackExtensionHandle RegisterOwned(
		const FString& OwnerExtensionId,
		const FString& Name,
		TArray<FLuaFunctionDoc> Functions,
		FLuaBindingFunc BindFunc);
	bool Unregister(const FGuid& RegistrationId);
	int32 UnregisterAllForOwner(const FString& OwnerExtensionId);
	const TArray<FLuaBinding>& GetAll() const { return Bindings; }

	FString BuildDescription() const;

private:
	TArray<FLuaBinding> Bindings;
};

#define REGISTER_LUA_BINDING(Name, Docs, BindLambda) \
	static struct FAutoReg_##Name { \
		FAutoReg_##Name() { \
			FLuaBindingRegistry::Get().Register(TEXT(#Name), Docs, FLuaBindingFunc::CreateLambda(BindLambda)); \
		} \
	} GAutoReg_##Name;
