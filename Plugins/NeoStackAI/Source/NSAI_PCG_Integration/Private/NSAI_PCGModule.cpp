#ifndef WITH_NSAI_PCG_INTEGRATION
#define WITH_NSAI_PCG_INTEGRATION 0
#endif
#if WITH_NSAI_PCG_INTEGRATION
#include "Modules/ModuleManager.h"
#include "NeoStackAIModule.h"
#include "Blueprint/AssetTypeAliasRegistry.h"
#include "Extensions/NeoStackExtensionRegistrar.h"
#include "Lua/LuaGraphCapabilityRegistry.h"
#include "Lua/LuaGraphResolverExtension.h"
#include "PCGExtensionBinding.h"
#include "PCGInteropsBinding.h"
#include "PCGStandaloneGeneration.h"
#include "PCGGraph.h"
#if ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 7
#include "PCGEditor.h"
#include "Schema/PCGEditorGraphSchema.h"
#endif
#include "EdGraph/EdGraph.h"
#include "EdGraph/EdGraphSchema.h"
#include "Editor.h"
#include "Subsystems/AssetEditorSubsystem.h"

namespace
{
	const TCHAR* PCGExtensionId = TEXT("neostack.pcg");

	TMap<FString, FString> BuildPCGAssetAliases()
	{
		return {
			{ TEXT("pcggraph"), TEXT("/Script/PCG.PCGGraph") },
			{ TEXT("pcggraphinstance"), TEXT("/Script/PCG.PCGGraphInstance") }
		};
	}

	TArray<FString> BuildPCGAssetAliasNames()
	{
		return { TEXT("pcggraph"), TEXT("pcggraphinstance") };
	}

	FNeoStackExtensionDescriptor BuildPCGDescriptor()
	{
		FNeoStackExtensionDescriptor Descriptor;
		Descriptor.ExtensionId = PCGExtensionId;
		Descriptor.DisplayName = TEXT("PCG");
		Descriptor.ModuleName = TEXT("NSAI_PCG_Integration");
		Descriptor.Vendor = TEXT("Betide Studio");
		Descriptor.Version = TEXT("0.1.0");
		Descriptor.Category = TEXT("integration");
		Descriptor.Description = TEXT("Author Procedural Content Generation graphs — node-based world building and runtime content generation.");
		Descriptor.bIsBuiltIn = false;
		Descriptor.Tags = { TEXT("lua"), TEXT("pcg"), TEXT("procedural") };
		Descriptor.State = ENeoStackExtensionState::Active;
		return Descriptor;
	}
}

class FNSAI_PCGModule : public IModuleInterface
{
public:
	virtual void StartupModule() override
	{
		NeoAssetTypeAliases::RegisterAliases(BuildPCGAssetAliases());

		FNeoStackExtensionRegistrar& Registrar = FNeoStackExtensionRegistrar::Get();
#if ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 7
		TFunction<bool(UObject*, TArray<FResolvedGraphInfo>&)> GraphResolver =
			[](UObject* Asset, TArray<FResolvedGraphInfo>& OutGraphs) -> bool
			{
				UPCGGraphInterface* GraphInterface = Cast<UPCGGraphInterface>(Asset);
				UPCGGraph* PCGGraph = GraphInterface ? GraphInterface->GetGraph() : nullptr;
				if (!PCGGraph)
				{
					return false;
				}

				UPCGEditorGraph* EditorGraph = FPCGEditor::GetPCGEditorGraph(PCGGraph);
				if (!EditorGraph)
				{
					UEdGraph* Graph = LuaGraphResolver::EnsureEditorGraphViaEditorOpen(PCGGraph, [](UObject* A) -> UEdGraph*
					{
						if (UPCGGraph* InnerGraph = Cast<UPCGGraph>(A))
						{
							return reinterpret_cast<UEdGraph*>(FPCGEditor::GetPCGEditorGraph(InnerGraph));
						}
						return nullptr;
					});
					if (Graph)
					{
						OutGraphs.Add(FResolvedGraphInfo(TEXT("PCGGraph"), Graph));
					}
				}
				else
				{
					OutGraphs.Add(FResolvedGraphInfo(TEXT("PCGGraph"), reinterpret_cast<UEdGraph*>(EditorGraph)));
				}
				return true;
			};
#else
		TFunction<bool(UObject*, TArray<FResolvedGraphInfo>&)> GraphResolver;
#endif

		Registrar.RegisterAssetCapability(
			PCGExtensionId,
			TEXT("PCG"),
			TEXT("_enrich_pcg"),
			[](UObject* Asset) -> bool
			{
				return Cast<UPCGGraphInterface>(Asset) != nullptr;
			},
			MoveTemp(GraphResolver)
		);

#if ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 7
		// Graph capability: tells the core delete_node / delete_nodes globals to dispatch
		// PCG editor graph node removal through our bridge, which calls UPCGGraph::RemoveNode
		// in addition to destroying the editor node. The generic fallback leaves the
		// underlying UPCGNode orphaned in UPCGGraph::Nodes (see PCGEditor.cpp:2479-2506 —
		// engine deletion always pairs DestroyNode with PCGGraph->RemoveNodes).
		FLuaGraphCapabilityBridges PCGGraphBridges;
		PCGGraphBridges.DeleteNodeFunctionName = TEXT("_pcg_delete_node");
		Registrar.RegisterGraphCapability(
			PCGExtensionId,
			TEXT("PCG"),
			[](UEdGraph* Graph) -> bool
			{
				return Graph && Graph->GetSchema() && Graph->GetSchema()->IsA<UPCGEditorGraphSchema>();
			},
			MoveTemp(PCGGraphBridges));
#endif

		Registrar.RegisterExtension(BuildPCGDescriptor());
		Registrar.RegisterLuaBinding(
			PCGExtensionId,
			TEXT("PCG"),
			TArray<FLuaFunctionDoc>(NSAIPCGExtension::GetPCGLuaDocs()),
			FLuaBindingFunc::CreateStatic(&NSAIPCGExtension::BindPCGLua));
		// Typed interop node helpers (Geometry Script, BiomeCore, external data, Python, Mesh Partition
		// writeback) and the pcg_interops_support() probe; the handle verbs are dispatched from _enrich_pcg.
		Registrar.RegisterLuaBinding(
			PCGExtensionId,
			TEXT("PCGInterops"),
			TArray<FLuaFunctionDoc>(NSAIPCGInterops::GetLuaDocs()),
			FLuaBindingFunc::CreateStatic(&NSAIPCGInterops::BindLua));
	}

	virtual void ShutdownModule() override
	{
		NSAIPCGStandalone::Shutdown();
		FNeoStackExtensionRegistrar::Get().UnregisterAllForExtension(PCGExtensionId);
		NeoAssetTypeAliases::UnregisterAliases(BuildPCGAssetAliasNames());
	}
};
IMPLEMENT_MODULE(FNSAI_PCGModule, NSAI_PCG_Integration)

#else
#include "Modules/ModuleManager.h"
class FNSAIPCGIntegrationUnavailableModule : public IModuleInterface {};
IMPLEMENT_MODULE(FNSAIPCGIntegrationUnavailableModule, NSAI_PCG_Integration)
#endif
