// Copyright 2026 Betide Studio. All Rights Reserved.
//
// Native tests for the typed PCG interop helpers and the generate() bounds
// pre-check. Self-seeding: every test creates its graph in a /Temp package and
// its actors in the current editor world, and cleans both up. Missing plugins or
// fixtures warn "Not exercised" and pass.
#ifndef WITH_NSAI_PCG_INTEGRATION
#define WITH_NSAI_PCG_INTEGRATION 0
#endif
#if WITH_NSAI_PCG_INTEGRATION && WITH_DEV_AUTOMATION_TESTS

#include "PCGExtensionBinding.h"
#include "PCGInteropsBinding.h"

#include "Components/StaticMeshComponent.h"
#include "Editor.h"
#include "Engine/Level.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/Actor.h"
#include "Interfaces/IPluginManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Misc/ScopeExit.h"
#include "PCGComponent.h"
#include "PCGEdge.h"
#include "PCGGraph.h"
#include "PCGNode.h"
#include "PCGPin.h"
#include "PCGSettings.h"
#include "PCGSubgraph.h"
#include "ScopedTransaction.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UnrealType.h"

#define SOL_ALL_SAFETIES_ON 1
#include <sol/sol.hpp>

namespace
{
	bool PluginEnabled(const TCHAR* Name)
	{
		const TSharedPtr<IPlugin> Plugin = IPluginManager::Get().FindPlugin(Name);
		return Plugin.IsValid() && Plugin->IsEnabled();
	}

	struct FInteropTestHarness
	{
		TStrongObjectPtr<UPCGGraph> Graph;
		sol::state Lua;
		FLuaSessionData Session;

		bool Init(FAutomationTestBase& Test)
		{
			UPackage* Package = CreatePackage(*FString::Printf(TEXT("/Temp/NSAIPCGInteropsTest_%s"), *FGuid::NewGuid().ToString(EGuidFormats::Digits)));
			Graph = TStrongObjectPtr<UPCGGraph>(NewObject<UPCGGraph>(Package, TEXT("Graph"), RF_Transactional));
			if (!Graph.IsValid())
			{
				Test.AddError(TEXT("could not create a transient PCG graph"));
				return false;
			}
			Lua.open_libraries(sol::lib::base, sol::lib::math, sol::lib::string, sol::lib::table);
			NSAIPCGExtension::BindPCGLua(Lua, Session);
			NSAIPCGInterops::BindLua(Lua, Session);
			Lua["graph_path"] = TCHAR_TO_UTF8(*Graph->GetPathName());
			return Run(Test, TEXT("open handle"), "pcg = { path = graph_path }; _enrich_pcg(pcg); assert(type(pcg.add) == 'function', 'PCG handle not enriched')");
		}

		bool Run(FAutomationTestBase& Test, const TCHAR* Stage, const char* Code)
		{
			const int32 TraceStart = Session.Trace.Num();
			sol::protected_function_result R = Lua.safe_script(Code, sol::script_pass_on_error);
			if (!R.valid())
			{
				sol::error E = R;
				Test.AddError(FString::Printf(TEXT("%s: %s"), Stage, UTF8_TO_TCHAR(E.what())));
				for (int32 I = FMath::Max(TraceStart, Session.Trace.Num() - 20); I < Session.Trace.Num(); ++I)
				{
					Test.AddError(Session.Trace[I]);
				}
				return false;
			}
			return true;
		}

		void Cleanup()
		{
			if (Graph.IsValid())
			{
				UPackage* Package = Graph->GetOutermost();
				Graph.Reset();
				if (Package)
				{
					Package->SetDirtyFlag(false);
				}
			}
		}
	};

	FString ReadSoftObjectPath(const UObject* Object, const TCHAR* PropertyName)
	{
		if (!Object)
		{
			return FString();
		}
		if (const FSoftObjectProperty* Soft = CastField<FSoftObjectProperty>(Object->GetClass()->FindPropertyByName(PropertyName)))
		{
			return Soft->GetPropertyValue_InContainer(Object).ToSoftObjectPath().ToString();
		}
		return FString();
	}

	FString ReadEnumName(const UObject* Object, const TCHAR* PropertyName)
	{
		if (!Object)
		{
			return FString();
		}
		const FProperty* P = Object->GetClass()->FindPropertyByName(PropertyName);
		if (const FEnumProperty* EP = CastField<FEnumProperty>(P))
		{
			const int64 Value = EP->GetUnderlyingProperty()->GetSignedIntPropertyValue(EP->ContainerPtrToValuePtr<void>(Object));
			return EP->GetEnum()->GetNameStringByValue(Value);
		}
		if (const FByteProperty* BP = CastField<FByteProperty>(P); BP && BP->Enum)
		{
			return BP->Enum->GetNameStringByValue(BP->GetPropertyValue_InContainer(Object));
		}
		return FString();
	}

	int32 CountEdges(const UPCGGraph* Graph)
	{
		int32 Edges = 0;
		for (const UPCGNode* Node : Graph->GetNodes())
		{
			if (!Node) continue;
			for (const TObjectPtr<UPCGPin>& Pin : Node->GetOutputPins())
			{
				if (!Pin) continue;
				for (const TObjectPtr<UPCGEdge>& Edge : Pin->Edges)
				{
					if (Edge && Edge->IsValid()) ++Edges;
				}
			}
		}
		return Edges;
	}

	AActor* FindMeshPartitionActor(UWorld* World)
	{
		UClass* Class = FindObject<UClass>(nullptr, TEXT("/Script/MeshPartition.MeshPartition"));
		if (!World || !Class)
		{
			return nullptr;
		}
		for (TActorIterator<AActor> It(World); It; ++It)
		{
			if (It->GetClass()->IsChildOf(Class))
			{
				return *It;
			}
		}
		return nullptr;
	}
}

// ----------------------------------------------------------------------------
// NeoStack.PCG.InteropNodeSpawnAndUndo
// ----------------------------------------------------------------------------
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGInteropNodeSpawnAndUndoTest,
	"NeoStack.PCG.InteropNodeSpawnAndUndo",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FPCGInteropNodeSpawnAndUndoTest::RunTest(const FString& Parameters)
{
	if (!PluginEnabled(TEXT("PCGGeometryScriptInterop")))
	{
		AddWarning(TEXT("Not exercised: PCGGeometryScriptInterop is not enabled in this project"));
		return true;
	}
	if (!GEditor || !GEditor->Trans)
	{
		AddWarning(TEXT("Not exercised: needs the editor transaction buffer"));
		return true;
	}
	FInteropTestHarness H;
	if (!H.Init(*this)) return false;
	ON_SCOPE_EXIT { H.Cleanup(); };

	// Availability listing reports the kind.
	if (!H.Run(*this, TEXT("interop_kinds"), R"lua(
		local kinds = pcg:list('interop_kinds')
		assert(kinds and kinds.total >= 10, 'interop_kinds total')
		local found
		for _, k in ipairs(kinds.items) do if k.kind == 'mesh_sampler' then found = k end end
		assert(found and found.available == true, 'mesh_sampler must be available: ' .. tostring(found and found.reason))
		local s = pcg_interops_support()
		assert(s.ok == true and s.geometry_script == true, 'support probe')
	)lua")) return false;

	// Refusals leave the node count unchanged.
	if (!H.Run(*this, TEXT("refusals"), R"lua(
		assert(pcg:add('node', { type = 'mesh_sampler', mesh = '/Engine/BasicShapes/Cube', method = 'Bogus' }) == nil, 'bad enum must be refused')
		assert(pcg:add('node', { type = 'mesh_sampler', nope = 1 }) == nil, 'unknown option must be refused')
		assert(pcg:add('node', { type = 'mesh_sampler', mesh = '/Engine/BasicShapes/NoSuchMesh' }) == nil, 'missing mesh must be refused')
		assert(pcg:add('node', { type = 'no_such_kind' }) == nil, 'unknown kind must be refused')
		assert(#pcg:list('nodes') == 0, 'refusals must not add nodes')
	)lua")) return false;
	TestEqual(TEXT("no nodes after refusals"), H.Graph->GetNodes().Num(), 0);

	if (!H.Run(*this, TEXT("spawn mesh sampler"), R"lua(
		local r = pcg:add('node', { type = 'mesh_sampler', mesh = '/Engine/BasicShapes/Cube', method = 'OnePointPerVertex', x = 100, y = 50 })
		assert(r, 'add mesh_sampler')
		assert(r.index == 0, 'first node index')
		assert(r.class == 'PCGMeshSamplerSettings', 'settings class: ' .. tostring(r.class))
		assert(r.kind == 'mesh_sampler')
	)lua")) return false;

	if (!TestEqual(TEXT("one node spawned"), H.Graph->GetNodes().Num(), 1)) return false;
	const UPCGNode* Node = H.Graph->GetNodes()[0];
	const UPCGSettings* Settings = Node ? Node->GetSettings() : nullptr;
	if (!TestNotNull(TEXT("settings"), Settings)) return false;
	TestEqual(TEXT("settings class"), Settings->GetClass()->GetName(), FString(TEXT("PCGMeshSamplerSettings")));
	// 5.8 renamed StaticMesh -> Mesh; the helper resolves the property at runtime.
	const bool bHasMesh = Settings->GetClass()->FindPropertyByName(TEXT("Mesh")) != nullptr;
	const FString MeshPath = ReadSoftObjectPath(Settings, bHasMesh ? TEXT("Mesh") : TEXT("StaticMesh"));
	TestTrue(TEXT("mesh property set to the cube"), MeshPath.Contains(TEXT("BasicShapes/Cube")));
	TestEqual(TEXT("sampling method"), ReadEnumName(Settings, TEXT("SamplingMethod")), FString(TEXT("OnePointPerVertex")));

	if (!TestTrue(TEXT("Undo"), GEditor->UndoTransaction())) return false;
	TestEqual(TEXT("Undo removes the node"), H.Graph->GetNodes().Num(), 0);
	if (!TestTrue(TEXT("Redo"), GEditor->RedoTransaction())) return false;
	TestEqual(TEXT("Redo restores the node"), H.Graph->GetNodes().Num(), 1);
	if (H.Graph->GetNodes().Num() == 1 && H.Graph->GetNodes()[0] && H.Graph->GetNodes()[0]->GetSettings())
	{
		TestEqual(TEXT("Redo restores the method"), ReadEnumName(H.Graph->GetNodes()[0]->GetSettings(), TEXT("SamplingMethod")), FString(TEXT("OnePointPerVertex")));
	}
	return true;
}

// ----------------------------------------------------------------------------
// NeoStack.PCG.GenerateBoundsReason
// ----------------------------------------------------------------------------
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGGenerateBoundsReasonTest,
	"NeoStack.PCG.GenerateBoundsReason",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FPCGGenerateBoundsReasonTest::RunTest(const FString& Parameters)
{
	// The bare host actor is the point of this test; UPCGSubsystem logs its refusal as an error
	// ("[RegisterOrUpdateExecutionSource] Component has invalid bounds").
	AddExpectedError(TEXT("Component has invalid bounds"), EAutomationExpectedErrorFlags::Contains, 0);
	UWorld* World = GEditor ? GEditor->GetEditorWorldContext().World() : nullptr;
	if (!World || !GEditor->Trans || GEditor->PlayWorld)
	{
		AddWarning(TEXT("Not exercised: needs an editor world without PIE"));
		return true;
	}
	FInteropTestHarness H;
	if (!H.Init(*this)) return false;

	UPackage* LevelPackage = World->PersistentLevel ? World->PersistentLevel->GetOutermost() : nullptr;
	const bool bWasDirty = LevelPackage && LevelPackage->IsDirty();
	FActorSpawnParameters SpawnParams;
	SpawnParams.ObjectFlags |= RF_Transient;
	SpawnParams.bNoFail = true;
	AActor* Actor = World->SpawnActor<AActor>(AActor::StaticClass(), FTransform::Identity, SpawnParams);
	ON_SCOPE_EXIT
	{
		if (Actor)
		{
			World->EditorDestroyActor(Actor, false);
		}
		if (LevelPackage)
		{
			LevelPackage->SetDirtyFlag(bWasDirty);
		}
		H.Cleanup();
	};
	if (!TestNotNull(TEXT("host actor"), Actor)) return false;
	Actor->SetActorLabel(TEXT("NSAI_PCG_BoundsReason"));

	UPCGComponent* Comp = NewObject<UPCGComponent>(Actor, TEXT("NSAI_BoundsPCG"), RF_Transient);
	Comp->GenerationTrigger = EPCGComponentGenerationTrigger::GenerateOnDemand;
	Comp->bIsComponentPartitioned = false;
	Actor->AddInstanceComponent(Comp);
	Comp->RegisterComponent();
	Comp->SetGraph(H.Graph.Get());
	if (!TestFalse(TEXT("bare actor has no grid bounds"), Comp->GetGridBounds().IsValid != 0))
	{
		return false;
	}

	// No bounds: the report lists reason=no_bounds and triggers nothing, and generate() returns 0.
	if (!H.Run(*this, TEXT("no_bounds report"), R"lua(
		local r = pcg:generate_report(true, { dry_run = true })
		assert(r.ok == true, 'report ok')
		assert(r.total == 1, 'one matching component, got ' .. tostring(r.total))
		assert(r.triggered == 0, 'nothing triggered')
		assert(#r.skipped == 1 and r.skipped[1].reason == 'no_bounds', 'reason no_bounds, got ' .. tostring(r.skipped[1] and r.skipped[1].reason))
		assert(r.skipped[1].bounds.valid == false)
		assert(r.skipped[1].component == 'NSAI_BoundsPCG')
		assert(pcg:generate(true, { dry_run = true }) == 0, 'generate() count honours the pre-check')
		local legacy = pcg:generate_report(true, { dry_run = true, require_bounds = false })
		assert(legacy.triggered == 1 and #legacy.skipped == 0, 'require_bounds=false restores warn-and-trigger')
	)lua")) return false;

	// Not activated is its own reason.
	Comp->bActivated = false;
	if (!H.Run(*this, TEXT("not_activated report"), R"lua(
		local r = pcg:generate_report(true, { dry_run = true })
		assert(#r.skipped == 1 and r.skipped[1].reason == 'not_activated', 'reason not_activated')
	)lua")) return false;
	Comp->bActivated = true;

	// A primitive component gives the actor bounds.
	UStaticMeshComponent* Mesh = NewObject<UStaticMeshComponent>(Actor, TEXT("NSAI_BoundsMesh"), RF_Transient);
	Mesh->SetStaticMesh(LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube")));
	if (!Actor->GetRootComponent())
	{
		Actor->SetRootComponent(Mesh);
	}
	Actor->AddInstanceComponent(Mesh);
	Mesh->RegisterComponent();
	Mesh->SetWorldLocation(FVector::ZeroVector);
	if (!TestTrue(TEXT("cube gives grid bounds"), Comp->GetGridBounds().IsValid != 0))
	{
		return false;
	}

	{
		// The report never opens or cancels a transaction, so an outer transaction survives.
		FScopedTransaction Outer(FText::FromString(TEXT("NSAI test outer transaction")));
		if (!H.Run(*this, TEXT("bounded report"), R"lua(
			local r = pcg:generate_report(true, { dry_run = true })
			assert(r.total == 1 and r.triggered == 1 and #r.skipped == 0, 'bounded component triggers')
			assert(r.triggered_components[1].component == 'NSAI_BoundsPCG')
			assert(pcg:generate(true, { dry_run = true }) == 1, 'generate() count is 1 with bounds')
		)lua")) return false;
		TestTrue(TEXT("outer transaction still active"), GEditor->IsTransactionActive());
		Outer.Cancel();
	}
	return true;
}

// ----------------------------------------------------------------------------
// NeoStack.PCG.TerrainWritebackRecipeRefusals
// ----------------------------------------------------------------------------
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGTerrainWritebackRecipeRefusalsTest,
	"NeoStack.PCG.TerrainWritebackRecipeRefusals",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FPCGTerrainWritebackRecipeRefusalsTest::RunTest(const FString& Parameters)
{
	if (!GEditor || !GEditor->Trans)
	{
		AddWarning(TEXT("Not exercised: needs the editor transaction buffer"));
		return true;
	}
	FInteropTestHarness H;
	if (!H.Init(*this)) return false;
	ON_SCOPE_EXIT { H.Cleanup(); };

	// A missing terrain path is refused before anything is spawned.
	if (!H.Run(*this, TEXT("missing terrain"), R"lua(
		assert(pcg:add('terrain_writeback', { terrain = '/Game/NoSuchMap.NoSuchMap:PersistentLevel.NoSuchTerrain' }) == nil, 'missing terrain must be refused')
		assert(pcg:add('terrain_writeback', {}) == nil, 'terrain is required')
		assert(#pcg:list('nodes') == 0, 'refusals must not add nodes')
	)lua")) return false;
	TestEqual(TEXT("no nodes after refusal"), H.Graph->GetNodes().Num(), 0);

	UWorld* World = GEditor->GetEditorWorldContext().World();
	AActor* Terrain = FindMeshPartitionActor(World);
	if (!FParse::Param(FCommandLine::Get(), TEXT("NeoStackRunTerrainFixtureTests")) || !Terrain || !PluginEnabled(TEXT("PCGMeshPartitionInterop")))
	{
		AddWarning(TEXT("Not exercised: layer refusal and full recipe need -NeoStackRunTerrainFixtureTests, a Mesh Partition terrain in the editor world and PCGMeshPartitionInterop"));
		return true;
	}
	H.Lua["terrain_path"] = TCHAR_TO_UTF8(*Terrain->GetPathName());
	TArray<FString> Layers;
	{
		// Same reflection the recipe uses: terrain.MegaMeshDefinition.ModifierTypePriorities.
		const FObjectPropertyBase* DefProp = CastField<FObjectPropertyBase>(Terrain->GetClass()->FindPropertyByName(TEXT("MegaMeshDefinition")));
		UObject* Definition = DefProp ? DefProp->GetObjectPropertyValue_InContainer(Terrain) : nullptr;
		const FArrayProperty* LayersProp = Definition ? CastField<FArrayProperty>(Definition->GetClass()->FindPropertyByName(TEXT("ModifierTypePriorities"))) : nullptr;
		const FNameProperty* Inner = LayersProp ? CastField<FNameProperty>(LayersProp->Inner) : nullptr;
		if (LayersProp && Inner)
		{
			FScriptArrayHelper Helper(LayersProp, LayersProp->ContainerPtrToValuePtr<void>(Definition));
			for (int32 i = 0; i < Helper.Num(); ++i)
			{
				Layers.Add(Inner->GetPropertyValue(Helper.GetRawPtr(i)).ToString());
			}
		}
	}
	if (Layers.Num() == 0)
	{
		AddWarning(TEXT("Not exercised: the fixture terrain definition declares no modifier layers"));
		return true;
	}
	const FString LayerName = Layers.Contains(TEXT("SimpleWrite")) ? TEXT("SimpleWrite") : Layers[0];
	H.Lua["layer_name"] = TCHAR_TO_UTF8(*LayerName);

	if (!H.Run(*this, TEXT("bad layer"), R"lua(
		assert(pcg:add('terrain_writeback', { terrain = terrain_path, layer = 'NSAI_NoSuchLayer' }) == nil, 'unknown layer must be refused')
		assert(#pcg:list('nodes') == 0, 'layer refusal must not add nodes')
	)lua")) return false;
	TestEqual(TEXT("no nodes after layer refusal"), H.Graph->GetNodes().Num(), 0);

	if (!H.Run(*this, TEXT("recipe"), R"lua(
		local r = pcg:add('terrain_writeback', { terrain = terrain_path, layer = layer_name, offset = { x = 0, y = 0, z = 400 }, priority = 10 })
		assert(r, 'recipe should succeed for a declared layer')
		assert(r.layer == layer_name)
		assert(r.node_count == 5 and r.edge_count == 4, 'recipe shape: ' .. tostring(r.node_count) .. '/' .. tostring(r.edge_count))
		assert(r.query and r.to_point and r.add_attribute and r.transform and r.write, 'all five handles')
		assert(#r.layers_available >= 1)
	)lua"))
	{
		return false;
	}
	TestEqual(TEXT("5 nodes"), H.Graph->GetNodes().Num(), 5);
	TestEqual(TEXT("4 edges"), CountEdges(H.Graph.Get()), 4);
	if (!TestTrue(TEXT("Undo"), GEditor->UndoTransaction())) return false;
	TestEqual(TEXT("Undo removes the recipe"), H.Graph->GetNodes().Num(), 0);
	return true;
}

// ----------------------------------------------------------------------------
// NeoStack.PCG.BiomeCoreSubgraphPreset
// ----------------------------------------------------------------------------
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGBiomeCoreSubgraphPresetTest,
	"NeoStack.PCG.BiomeCoreSubgraphPreset",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FPCGBiomeCoreSubgraphPresetTest::RunTest(const FString& Parameters)
{
	if (!PluginEnabled(TEXT("PCGBiomeCore")))
	{
		AddWarning(TEXT("Not exercised: PCGBiomeCore is not enabled in this project"));
		return true;
	}
	if (!GEditor || !GEditor->Trans)
	{
		AddWarning(TEXT("Not exercised: needs the editor transaction buffer"));
		return true;
	}
	FInteropTestHarness H;
	if (!H.Init(*this)) return false;
	ON_SCOPE_EXIT { H.Cleanup(); };

	if (!H.Run(*this, TEXT("biome_core preset"), R"lua(
		local r = pcg:add('node', { type = 'biome_core', x = 0, y = 0 })
		assert(r, 'biome_core preset')
		assert(r.class == 'PCGSubgraphSettings', 'class: ' .. tostring(r.class))
		local local_r = pcg:add('node', { type = 'biome_core_local', x = 0, y = 200 })
		assert(local_r, 'biome_core_local preset')
	)lua")) return false;

	if (!TestEqual(TEXT("two subgraph nodes"), H.Graph->GetNodes().Num(), 2)) return false;
	const UPCGSubgraphSettings* Sub = Cast<UPCGSubgraphSettings>(H.Graph->GetNodes()[0]->GetSettings());
	if (!TestNotNull(TEXT("subgraph settings"), Sub)) return false;
	const UPCGGraph* Subgraph = Sub->GetSubgraph();
	if (!TestNotNull(TEXT("subgraph bound"), Subgraph)) return false;
	TestTrue(TEXT("BiomeCore graph"), Subgraph->GetPathName().StartsWith(TEXT("/PCGBiomeCore/BiomeCore")));
	const UPCGSubgraphSettings* LocalSub = Cast<UPCGSubgraphSettings>(H.Graph->GetNodes()[1]->GetSettings());
	if (LocalSub && LocalSub->GetSubgraph())
	{
		TestTrue(TEXT("LocalBiomeCore graph"), LocalSub->GetSubgraph()->GetPathName().StartsWith(TEXT("/PCGBiomeCore/LocalBiomeCore")));
	}
	if (!TestTrue(TEXT("Undo local"), GEditor->UndoTransaction())) return false;
	TestEqual(TEXT("Undo removes the local preset"), H.Graph->GetNodes().Num(), 1);
	return true;
}

#endif // WITH_NSAI_PCG_INTEGRATION && WITH_DEV_AUTOMATION_TESTS
