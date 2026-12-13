// Copyright 2026 Betide Studio. All Rights Reserved.
//
// Native automation tests for the UAF Layering integration. Self-seeding: every test creates
// its own UAFLayerStack under /Game/_BindingTests through the engine factory and deletes it.
#ifndef WITH_NSAI_UAFLAYERING_INTEGRATION
#define WITH_NSAI_UAFLAYERING_INTEGRATION 0
#endif
#if WITH_NSAI_UAFLAYERING_INTEGRATION && WITH_DEV_AUTOMATION_TESTS
#include "UAFLayeringExtensionBinding.h"
#include "Lua/LuaBindingRegistry.h"
#include "Component/AnimNextComponent.h"
#include "UAF/UAFAssetData.h"
#include "Editor.h"
#include "Engine/World.h"
#include "Engine/Level.h"
#include "Engine/SkeletalMesh.h"
#include "Components/SkeletalMeshComponent.h"
#include "GameFramework/Actor.h"
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "Misc/ScopeExit.h"
#include "ObjectTools.h"
#include "UObject/Package.h"
#include "UObject/UObjectGlobals.h"
#define SOL_ALL_SAFETIES_ON 1
#include <sol/sol.hpp>

namespace
{
	const TCHAR* WalkAnimPath = TEXT("/Engine/Tutorial/SubEditors/TutorialAssets/Character/Tutorial_Walk_Fwd");
	const TCHAR* IdleAnimPath = TEXT("/Engine/Tutorial/SubEditors/TutorialAssets/Character/Tutorial_Idle");
	const TCHAR* TutorialMeshPath = TEXT("/Engine/Tutorial/SubEditors/TutorialAssets/Character/TutorialTPP");

	struct FLayerStackFixture
	{
		sol::state Lua;
		FLuaSessionData Session;
		FString Path;
		TWeakObjectPtr<UObject> Asset;

		// Returns false when the test must be skipped (warning already added) or failed (error added).
		bool Create(FAutomationTestBase& Test)
		{
			if (!NSAIUAFLayeringExtension::IsLayerStackClassAvailable())
			{
				Test.AddWarning(TEXT("Not exercised: UAFLayering plugin not enabled (UAFLayerStack class missing)"));
				return false;
			}
			Lua.open_libraries(sol::lib::base, sol::lib::math, sol::lib::string, sol::lib::table);
			NSAIUAFLayeringExtension::BindUAFLayeringLua(Lua, Session);
			// UUAFLayerStack_EditorData::OnPreCompileGetProgrammaticGraphs (UAFLayerStack_EditorData.cpp:104-110)
			// reports "Failed to link final Layer and Graph Output pin" through the compiler log whenever
			// the stack compiles without an enabled content layer; the automation framework would count
			// that engine message as a failure. Any number of occurrences (including none) is accepted.
			Test.AddExpectedError(TEXT("Failed to link final Layer and Graph Output pin"), EAutomationExpectedErrorFlags::Contains, 0);
			const FString Name = FString::Printf(TEXT("UAFLS_%s"), *FGuid::NewGuid().ToString(EGuidFormats::Digits));
			FString Error;
			UObject* Created = NSAIUAFLayeringExtension::CreateLayerStackAsset(TEXT("/Game/_BindingTests"), Name, Error);
			if (!Created)
			{
				Test.AddError(FString::Printf(TEXT("factory create failed: %s"), *Error));
				return false;
			}
			Asset = Created;
			Path = Created->GetPathName();
			Lua["stack"] = TCHAR_TO_UTF8(*Path);
			Lua["walk"] = TCHAR_TO_UTF8(WalkAnimPath);
			Lua["idle"] = TCHAR_TO_UTF8(IdleAnimPath);
			return true;
		}

		bool RequireWalkFixture(FAutomationTestBase& Test)
		{
			if (!LoadObject<UObject>(nullptr, WalkAnimPath))
			{
				Test.AddWarning(FString::Printf(TEXT("Not exercised: engine fixture %s missing"), WalkAnimPath));
				return false;
			}
			return true;
		}

		void Cleanup()
		{
			if (UObject* Object = Asset.Get())
			{
				UPackage* Package = Object->GetPackage();
				ObjectTools::DeleteSingleObject(Object, /*bPerformReferenceCheck*/false);
				if (Package) { Package->SetDirtyFlag(false); }
			}
		}

		bool Run(FAutomationTestBase& Test, const TCHAR* Stage, const char* Code)
		{
			const int32 TraceStart = Session.Trace.Num();
			sol::protected_function_result R = Lua.safe_script(Code, sol::script_pass_on_error);
			if (!R.valid())
			{
				sol::error E = R;
				Test.AddError(FString::Printf(TEXT("%s: %s"), Stage, UTF8_TO_TCHAR(E.what())));
				for (int32 I = FMath::Max(TraceStart, Session.Trace.Num() - 20); I < Session.Trace.Num(); ++I) { Test.AddError(Session.Trace[I]); }
				return false;
			}
			Test.AddInfo(FString::Printf(TEXT("Completed stage: %s"), Stage));
			return true;
		}
	};

	UUAFComponent* FindUAFComponent(AActor* Actor)
	{
		if (!IsValid(Actor)) { return nullptr; }
		TArray<UUAFComponent*> Components;
		Actor->GetComponents<UUAFComponent>(Components);
		for (UUAFComponent* C : Components)
		{
			if (IsValid(C)) { return C; }
		}
		return nullptr;
	}

	UObject* BoundAssetOf(UUAFComponent* Component)
	{
		if (!Component) { return nullptr; }
		TConstStructView<FUAFSystemFactoryAsset> View = Component->GetAssetData();
		if (!View.IsValid()) { return nullptr; }
		TArray<const UObject*> Refs;
		View.Get().GetObjectReferences(Refs);
		return Refs.Num() > 0 ? const_cast<UObject*>(Refs[0]) : nullptr;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUAFLayeringFactoryCreatesStackTest, "NeoStack.UAFLayering.FactoryCreatesStack",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FUAFLayeringFactoryCreatesStackTest::RunTest(const FString& Parameters)
{
	FLayerStackFixture F;
	if (!F.Create(*this)) { return true; }
	ON_SCOPE_EXIT { F.Cleanup(); };
	TestEqual(TEXT("asset class path"), F.Asset->GetClass()->GetPathName(), FString(TEXT("/Script/UAFLayering.UAFLayerStack")));
	return F.Run(*this, TEXT("support + info on a fresh stack"), R"lua(
		local s = uaf_layerstack_support()
		assert(s.ok and s.available == true, 'support probe must report available: ' .. tostring(s.reason))
		local info = uaf_layerstack_info(stack)
		assert(info.ok, tostring(info.error))
		assert(info.class == '/Script/UAFLayering.UAFLayerStack', info.class)
		assert(info.editor_data_class == 'UAFLayerStack_EditorData', info.editor_data_class)
		assert(info.num_layers == 1, 'fresh stack has exactly the base layer, got ' .. tostring(info.num_layers))
		assert(info.layers[1].is_base == true and info.layers[1].index == 0, 'base layer must be index 0')
		assert(info.layers[1].has_blend_provider == false, 'base layer has no blend provider')
		assert(info.compilation_state == 'CompiledWithSuccess', 'factory compile state: ' .. tostring(info.compilation_state))
		local c = uaf_layerstack_compile(stack)
		assert(c.ok and c.compilation_state == 'CompiledWithSuccess', tostring(c.error))
	)lua");
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUAFLayeringAddLayerUndoRedoTest, "NeoStack.UAFLayering.AddLayerUndoRedo",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FUAFLayeringAddLayerUndoRedoTest::RunTest(const FString& Parameters)
{
	FLayerStackFixture F;
	if (!F.Create(*this)) { return true; }
	ON_SCOPE_EXIT { F.Cleanup(); };
	if (!F.RequireWalkFixture(*this)) { return true; }
	if (!GEditor || !GEditor->Trans) { AddError(TEXT("Requires the editor transaction buffer")); return false; }

	if (!F.Run(*this, TEXT("add Walk layer"), R"lua(
		local r = uaf_layerstack_add_layer(stack, { name = 'Walk', asset = walk })
		assert(r.ok, tostring(r.error))
		assert(r.index == 1 and r.name == 'Walk', 'first real layer is index 1: ' .. tostring(r.index) .. '/' .. tostring(r.name))
		assert(r.layer.asset_class == 'AnimSequence', tostring(r.layer.asset_class))
		assert(r.layer.weight == 1 and r.layer.enabled == true, 'engine defaults weight 1 / enabled')
		local info = uaf_layerstack_info(stack)
		assert(info.num_layers == 2, 'two layers after add, got ' .. tostring(info.num_layers))
		assert(info.layers[2].name == 'Walk' and info.layers[2].index == 1)
		assert(info.compilation_state == 'CompiledWithSuccess', info.compilation_state)
	)lua")) { return false; }

	if (!TestTrue(TEXT("Undo add layer"), GEditor->UndoTransaction())) { return false; }
	if (!F.Run(*this, TEXT("undo restores the single base layer"), R"lua(
		local info = uaf_layerstack_info(stack)
		assert(info.ok, tostring(info.error))
		assert(info.num_layers == 1, 'undo must remove the added layer, got ' .. tostring(info.num_layers))
	)lua")) { return false; }

	if (!TestTrue(TEXT("Redo add layer"), GEditor->RedoTransaction())) { return false; }
	if (!F.Run(*this, TEXT("redo restores the Walk layer and compiles"), R"lua(
		local info = uaf_layerstack_info(stack)
		assert(info.num_layers == 2, 'redo must restore the layer, got ' .. tostring(info.num_layers))
		assert(info.layers[2].name == 'Walk', tostring(info.layers[2].name))
		local c = uaf_layerstack_compile(stack)
		assert(c.ok and c.compilation_state == 'CompiledWithSuccess', tostring(c.compilation_state))
	)lua")) { return false; }

	// configure + remove round trip on the redone layer
	return F.Run(*this, TEXT("configure and remove"), R"lua(
		local c = uaf_layerstack_configure_layer(stack, 'Walk', { weight = 0.25, blend_in_time = 0, blend_out_time = 0, blend_mode = 'Additive', name = 'WalkAdd' })
		assert(c.ok, tostring(c.error))
		assert(c.changed >= 2, 'name and blend provider touched: ' .. tostring(c.changed))
		local info = uaf_layerstack_info(stack)
		local l = info.layers[2]
		assert(l.name == 'WalkAdd' and math.abs(l.weight - 0.25) < 1e-6 and l.blend_mode == 'Additive' and l.blend_in_time == 0, 'configured values must read back')
		local r = uaf_layerstack_remove_layer(stack, 1)
		assert(r.ok and r.removed == 'WalkAdd' and r.num_layers == 1, tostring(r.error))
	)lua");
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUAFLayeringRefusalPathsTest, "NeoStack.UAFLayering.RefusalPaths",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FUAFLayeringRefusalPathsTest::RunTest(const FString& Parameters)
{
	FLayerStackFixture F;
	if (!F.Create(*this)) { return true; }
	ON_SCOPE_EXIT { F.Cleanup(); };
	if (!F.RequireWalkFixture(*this)) { return true; }
	if (GEditor && GEditor->PlayWorld) { AddWarning(TEXT("Not exercised: PIE is active (authoring verbs refuse with pie_active)")); return true; }
	return F.Run(*this, TEXT("every refusal leaves the stack unchanged"), R"lua(
		local r = uaf_layerstack_add_layer(stack, { name = 'Walk', asset = walk })
		assert(r.ok, tostring(r.error))
		local before = uaf_layerstack_info(stack)
		local function refused(res, status, why)
			assert(type(res) == 'table' and res.ok == false, why .. ': expected refusal, got ' .. tostring(res and res.ok))
			if status then assert(res.status == status, why .. ': expected status ' .. status .. ', got ' .. tostring(res.status) .. ' (' .. tostring(res.error) .. ')') end
		end
		refused(uaf_layerstack_add_layer(stack, { name = 'Walk', asset = walk }), 'duplicate_name', 'duplicate name')
		refused(uaf_layerstack_add_layer(stack, { name = '', asset = walk }), 'invalid_request', 'empty name')
		refused(uaf_layerstack_add_layer(stack, { name = 'None', asset = walk }), 'invalid_request', 'None name')
		refused(uaf_layerstack_add_layer(stack, { name = 'Cube', asset = '/Engine/BasicShapes/Cube' }), 'invalid_request', 'static mesh as layer asset')
		refused(uaf_layerstack_add_layer(stack, { name = 'Self', asset = stack }), 'invalid_request', 'self reference')
		refused(uaf_layerstack_add_layer(stack, { name = 'NoAsset' }), 'invalid_request', 'missing asset')
		refused(uaf_layerstack_add_layer(stack, { name = 'W2', asset = walk, weight = 1.5 }), 'invalid_request', 'weight 1.5')
		refused(uaf_layerstack_add_layer(stack, { name = 'W3', asset = walk, weight = 0/0 }), 'invalid_request', 'weight NaN')
		refused(uaf_layerstack_add_layer(stack, { name = 'W4', asset = walk, blend_mode = 'Bogus' }), 'invalid_request', 'unknown blend_mode')
		refused(uaf_layerstack_add_layer(stack, { name = 'W5', asset = walk, state = 'Sometimes' }), 'invalid_request', 'unknown state')
		refused(uaf_layerstack_add_layer(stack, { name = 'W6', asset = walk, bogus = 1 }), 'invalid_request', 'unknown key')
		refused(uaf_layerstack_add_layer(stack, { name = 'W7', asset = walk, blend_in_time = -1 }), 'invalid_request', 'negative blend time')
		refused(uaf_layerstack_remove_layer(stack, 0), 'base_layer', 'remove base by index')
		refused(uaf_layerstack_remove_layer(stack, before.layers[1].name), 'base_layer', 'remove base by name')
		refused(uaf_layerstack_remove_layer(stack, 7), 'unknown_layer', 'remove out of range')
		refused(uaf_layerstack_remove_layer(stack, 'Nope'), 'unknown_layer', 'remove unknown name')
		refused(uaf_layerstack_configure_layer(stack, 0, { weight = 0.5 }), 'base_layer', 'configure base weight')
		refused(uaf_layerstack_configure_layer(stack, 'Walk', {}), 'invalid_request', 'configure with no keys')
		refused(uaf_layerstack_configure_layer(stack, 'Walk', { name = before.layers[1].name }), 'duplicate_name', 'rename onto base name')
		refused(uaf_layerstack_configure_layer(stack, 1.5, { weight = 0.5 }), 'invalid_request', 'fractional index')
		refused(uaf_layerstack_info('/Game/_BindingTests/DoesNotExist_UAFLS'), 'not_found', 'info on missing asset')
		refused(uaf_layerstack_set_weight({ label = 'Nobody' }, 'Walk', 2), 'invalid_request', 'weight 2 refused before target lookup')
		refused(uaf_layerstack_enable({ label = 'Nobody' }, 'Walk'), 'no_pie', 'enable without PIE')
		refused(uaf_layerstack_disable('Nobody', 1), 'no_pie', 'disable without PIE')
		refused(uaf_layerstack_set_weight('Nobody', 'Walk', 0.5), 'no_pie', 'set_weight without PIE')
		refused(uaf_layerstack_read_pose('Nobody'), 'no_pie', 'read_pose without PIE')
		refused(uaf_layerstack_enable(42, 'Walk'), 'invalid_request', 'bad target type')
		refused(uaf_layerstack_bind_component('Nobody_' .. tostring(math.random(1e6)), { layer_stack = stack }), 'actor_not_found', 'bind to missing actor')
		refused(uaf_layerstack_bind_component('Nobody', { layer_stack = stack, wrong = true }), 'invalid_request', 'bind unknown option')
		local after = uaf_layerstack_info(stack)
		assert(after.num_layers == before.num_layers and after.num_layers == 2, 'refusals must not change the layer count')
		assert(after.layers[2].name == 'Walk' and after.layers[2].weight == 1 and after.layers[2].blend_mode == 'Blend', 'refusals must not change the Walk layer')
		assert(after.compilation_state == before.compilation_state, 'refusals must not recompile into a different state')
	)lua");
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUAFLayeringBindComponentUndoTest, "NeoStack.UAFLayering.BindComponentUndo",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FUAFLayeringBindComponentUndoTest::RunTest(const FString& Parameters)
{
	FLayerStackFixture F;
	if (!F.Create(*this)) { return true; }
	ON_SCOPE_EXIT { F.Cleanup(); };
	if (!F.RequireWalkFixture(*this)) { return true; }
	if (!LoadObject<USkeletalMesh>(nullptr, TutorialMeshPath))
	{
		AddWarning(FString::Printf(TEXT("Not exercised: engine fixture %s missing"), TutorialMeshPath));
		return true;
	}
	UWorld* World = GEditor ? GEditor->GetEditorWorldContext().World() : nullptr;
	if (!World || !GEditor->Trans) { AddError(TEXT("Requires an editor world and transaction buffer")); return false; }
	if (GEditor->PlayWorld) { AddWarning(TEXT("Not exercised: PIE is active")); return true; }

	UPackage* LevelPackage = World->PersistentLevel->GetPackage();
	const bool bLevelDirty = LevelPackage->IsDirty();
	AActor* Actor = World->SpawnActor<AActor>();
	if (!Actor) { AddError(TEXT("SpawnActor failed")); return false; }
	const FString Label = FString::Printf(TEXT("NSAI_UAFLayering_%s"), *FGuid::NewGuid().ToString(EGuidFormats::Digits));
	Actor->SetActorLabel(Label);
	TWeakObjectPtr<AActor> WeakActor(Actor);
	ON_SCOPE_EXIT
	{
		if (AActor* Live = WeakActor.Get())
		{
			// Unbind first so the asset delete below has no live referencer.
			if (UUAFComponent* C = FindUAFComponent(Live)) { if (C->IsRegistered()) { C->UnregisterComponent(); } }
			World->EditorDestroyActor(Live, true);
		}
		LevelPackage->SetDirtyFlag(bLevelDirty);
	};
	F.Lua["actor"] = TCHAR_TO_UTF8(*Label);
	F.Lua["mesh"] = TCHAR_TO_UTF8(TutorialMeshPath);

	if (!F.Run(*this, TEXT("add layer and bind component"), R"lua(
		assert(uaf_layerstack_add_layer(stack, { name = 'Walk', asset = walk }).ok)
		local b = uaf_layerstack_bind_component(actor, { layer_stack = stack, mesh = mesh, init_method = 'InitializeAndRun' })
		assert(b.ok, tostring(b.error))
		assert(b.created_skeletal_mesh_component == true and b.created_component == true, 'fixture actor starts empty')
		assert(b.init_method == 'InitializeAndRun', tostring(b.init_method))
		bound_component = b.component
	)lua")) { return false; }

	UUAFComponent* Component = FindUAFComponent(Actor);
	if (!TestNotNull(TEXT("UAF component created"), Component)) { return false; }
	TestEqual(TEXT("component asset data references the stack"), BoundAssetOf(Component), F.Asset.Get());
	TestNotNull(TEXT("skeletal mesh component created"), Actor->FindComponentByClass<USkeletalMeshComponent>());

	if (!TestTrue(TEXT("Undo bind"), GEditor->UndoTransaction())) { return false; }
	{
		UUAFComponent* AfterUndo = FindUAFComponent(Actor);
		TestTrue(TEXT("undo removes the bound component or clears its asset"), AfterUndo == nullptr || BoundAssetOf(AfterUndo) != F.Asset.Get());
	}
	if (!TestTrue(TEXT("Redo bind"), GEditor->RedoTransaction())) { return false; }
	{
		UUAFComponent* AfterRedo = FindUAFComponent(Actor);
		if (!TestNotNull(TEXT("redo restores the component"), AfterRedo)) { return false; }
		TestEqual(TEXT("redo restores the asset data"), BoundAssetOf(AfterRedo), F.Asset.Get());
		if (!AfterRedo->IsRegistered()) { AfterRedo->RegisterComponent(); }
	}

	// Editor-world runtime path: with InitializeAndRun the system is allocated on registration and
	// keeps ticking, so the event verbs accept world='editor'. The system may not be allocated at
	// this point; a no_system status is reported, not failed.
	if (!F.Run(*this, TEXT("editor-world layer events"), R"lua(
		local t = { label = actor, world = 'editor' }
		local r = uaf_layerstack_set_weight(t, 'Walk', 0.5)
		assert(r.ok or r.status == 'no_system', tostring(r.error))
		editor_events_ok = r.ok
		if r.ok then
			assert(r.method == 'SetLayerWeight' and r.weight == 0.5 and r.layer.index == 1)
			assert(uaf_layerstack_enable(t, 1).method == 'EnableLayerByIndex')
			assert(uaf_layerstack_disable(t, 'Walk').method == 'DisableLayer')
		end
		local u = uaf_layerstack_enable(t, 'Nope')
		assert(u.ok == false and u.status == 'unknown_layer', tostring(u.status))
		local b = uaf_layerstack_enable(t, 0)
		assert(b.ok == false and b.status == 'base_layer', tostring(b.status))
		local p = uaf_layerstack_read_pose(t, { max_bones = 4 })
		assert(p.ok or p.status == 'no_pose', tostring(p.error))
	)lua")) { return false; }
	if (!F.Lua.get_or("editor_events_ok", false))
	{
		AddWarning(TEXT("Not exercised: editor-world UAF system was not running (no_system); runtime events need PIE, see the Lua suite"));
	}

	// Rebinding with the default init method re-allocates the system paused in the editor world
	// (ModuleTickFunction.cpp:89-101); editor-world events must now refuse with system_paused.
	return F.Run(*this, TEXT("editor-world events refuse a paused system"), R"lua(
		local b = uaf_layerstack_bind_component(actor, { layer_stack = stack, init_method = 'InitializeAndPauseInEditor' })
		assert(b.ok, tostring(b.error))
		assert(b.created_component == false, 'rebinding reuses the component')
		assert(b.init_method == 'InitializeAndPauseInEditor', tostring(b.init_method))
		local t = { label = actor, world = 'editor' }
		local r = uaf_layerstack_set_weight(t, 'Walk', 0.5)
		assert(r.ok == false, 'paused editor-world system must refuse events')
		assert(r.status == 'system_paused' or r.status == 'no_system', 'expected system_paused (or no_system when nothing allocated), got ' .. tostring(r.status))
		if r.status == 'system_paused' then
			assert(r.init_method == 'InitializeAndPauseInEditor', tostring(r.init_method))
			assert(uaf_layerstack_enable(t, 1).status == 'system_paused')
			assert(uaf_layerstack_disable(t, 'Walk').status == 'system_paused')
		end
	)lua");
}

#endif // WITH_NSAI_UAFLAYERING_INTEGRATION && WITH_DEV_AUTOMATION_TESTS
