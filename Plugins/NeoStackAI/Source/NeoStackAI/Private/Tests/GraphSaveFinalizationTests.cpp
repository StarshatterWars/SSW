// Copyright 2025-2026 Betide Studio. All Rights Reserved.

#if WITH_DEV_AUTOMATION_TESTS

#include "Editor.h"
#include "EditorAssetLibrary.h"
#include "BlueprintActionDatabase.h"
#include "Engine/Blueprint.h"
#include "Engine/StaticMesh.h"
#include "Lua/NeoLuaState.h"
#include "Lua/LuaBindingRegistry.h"
#include "Lua/LuaEditorActions.h"
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "Misc/PackageName.h"
#include "Subsystems/AssetEditorSubsystem.h"
#include "UObject/GarbageCollection.h"
#include "WidgetBlueprint.h"
#include "Blueprint/WidgetTree.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FNeoStackGraphSaveFinalizationTest,
	"NeoStackAI.Blueprint.GraphSaveFinalization",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// Self-seeding: every fixture path is unique per run so a single test can
// run in isolation, repeatedly, in one editor session without colliding with a
// previous run's asset; fixtures are deleted at the end.
static FString NeoStackUniqueBindingTestPath(const TCHAR* Stem)
{
	return FString::Printf(TEXT("/Game/_BindingTests/%s_%s"),
		Stem, *FGuid::NewGuid().ToString(EGuidFormats::Digits));
}

bool FNeoStackGraphSaveFinalizationTest::RunTest(const FString& Parameters)
{
	const FString PathA = NeoStackUniqueBindingTestPath(TEXT("BP007_SaveFinalizeA"));
	const FString PathB = NeoStackUniqueBindingTestPath(TEXT("BP007_SaveFinalizeB"));

	auto RunLua = [this](const TCHAR* Step, const FString& Script)
	{
		FScriptResult Result = FNeoLuaState::ExecuteSyncBlocking(Script);
		TestTrue(
			*FString::Printf(TEXT("%s succeeds: %s"), Step, *Result.Error),
			Result.bSuccess);
		return Result;
	};

	const FScriptResult SaveOne = RunLua(
		TEXT("mutate two assets and explicitly save only the first"),
		FString::Printf(TEXT(R"LUA(
-- The fixture paths are unique per run, so nothing exists yet: create
-- directly. open_asset() on an unloaded path yields once through AwaitAsync,
-- and ExecuteSyncBlocking cancels a yielding script.
-- Every later open_asset() in this test targets the now-loaded RF_Standalone
-- asset (FindObject hit), which is the synchronous path.
local function ensure_blueprint(path)
    local asset = create_asset(path, "Blueprint", { parent = "Actor" })
    if not asset then error("failed to create " .. path) end
    return asset
end

local function mutate(asset, delta_x)
    asset:refresh()
    local graph = asset.graphs["EventGraph"]
    local node = graph and graph.nodes and graph.nodes[1]
    if not node then error("fixture has no movable EventGraph node") end
    if not move_node(node.handle, node.x + delta_x, node.y) then
        error("failed to move fixture node")
    end
end

local path_a = "%s"
local path_b = "%s"
local asset_a = ensure_blueprint(path_a)
local asset_b = ensure_blueprint(path_b)
mutate(asset_a, 1)
mutate(asset_b, 1)
if not asset_a:compile().success then error("failed to compile asset A") end
if not asset_a:save() then error("failed to save asset A") end
return tostring(asset_a:info().package_dirty)
    .. "," .. tostring(asset_b:info().package_dirty)
)LUA"), *PathA, *PathB));
	TestEqual(
		TEXT("explicit save cleans only its target before script finalization"),
		SaveOne.ReturnValue, FString(TEXT("false,true")));

	const FScriptResult FreshRead = RunLua(
		TEXT("reopen both assets in a separate Lua state"),
		FString::Printf(TEXT(R"LUA(
local asset_a = open_asset("%s")
local asset_b = open_asset("%s")
if not asset_a or not asset_b then error("failed to reopen fixtures") end
return tostring(asset_a:info().package_dirty)
    .. "," .. tostring(asset_b:info().package_dirty)
)LUA"), *PathA, *PathB));
	TestEqual(
		TEXT("Finish does not re-dirty the explicitly saved asset and still finalizes the other"),
		FreshRead.ReturnValue, FString(TEXT("false,true")));

	const FScriptResult MutateAfterSave = RunLua(
		TEXT("mutate the target again after an explicit save"),
		FString::Printf(TEXT(R"LUA(
local path = "%s"
local asset = open_asset(path)
if not asset then error("failed to reopen asset A") end
asset:refresh()
local graph = asset.graphs["EventGraph"]
local node = graph and graph.nodes and graph.nodes[1]
if not node then error("fixture has no movable EventGraph node") end
if not move_node(node.handle, node.x + 1, node.y) then
    error("failed to perform pre-save mutation")
end
if not asset:compile().success then error("failed to compile asset A") end
if not asset:save() then error("failed to save asset A") end
asset:refresh()
graph = asset.graphs["EventGraph"]
node = graph and graph.nodes and graph.nodes[1]
if not node or not move_node(node.handle, node.x + 1, node.y) then
    error("failed to perform post-save mutation")
end
return tostring(asset:info().package_dirty)
)LUA"), *PathA));
	TestEqual(
		TEXT("a mutation after save re-registers the graph immediately"),
		MutateAfterSave.ReturnValue, FString(TEXT("true")));

	const FScriptResult FreshPostSaveMutation = RunLua(
		TEXT("observe post-save mutation from a separate Lua state"),
		FString::Printf(TEXT(R"LUA(
local asset = open_asset("%s")
if not asset then error("failed to reopen asset A") end
return tostring(asset:info().package_dirty)
)LUA"), *PathA));
	TestEqual(
		TEXT("end-of-script finalization preserves the later mutation as dirty"),
		FreshPostSaveMutation.ReturnValue, FString(TEXT("true")));

	UBlueprint* BlueprintA = Cast<UBlueprint>(UEditorAssetLibrary::LoadAsset(PathA));
	UBlueprint* BlueprintB = Cast<UBlueprint>(UEditorAssetLibrary::LoadAsset(PathB));
	TestNotNull(TEXT("fixture A loads for direct session assertions"), BlueprintA);
	TestNotNull(TEXT("fixture B loads for direct session assertions"), BlueprintB);
	UEdGraph* GraphA = BlueprintA && !BlueprintA->UbergraphPages.IsEmpty()
		? BlueprintA->UbergraphPages[0] : nullptr;
	UEdGraph* GraphB = BlueprintB && !BlueprintB->UbergraphPages.IsEmpty()
		? BlueprintB->UbergraphPages[0] : nullptr;
	TestNotNull(TEXT("fixture A has an EventGraph"), GraphA);
	TestNotNull(TEXT("fixture B has an EventGraph"), GraphB);

	if (BlueprintA && BlueprintB && GraphA && GraphB)
	{
		FLuaSessionData DirectSession;
		DirectSession.MarkGraphDirty(GraphA, BlueprintA);
		DirectSession.MarkGraphDirty(GraphB, BlueprintB);
		TestEqual(
			TEXT("direct session begins with both assets pending"),
			DirectSession.DirtyGraphs.Num(), 2);

		TestEqual(
			TEXT("target-scoped finalization drains one graph"),
			DirectSession.FinalizeGraphsForAsset(BlueprintA), 1);
		TestFalse(
			TEXT("target graph is removed from the pending map"),
			DirectSession.DirtyGraphs.Contains(TWeakObjectPtr<UEdGraph>(GraphA)));
		TestTrue(
			TEXT("unrelated graph remains pending"),
			DirectSession.DirtyGraphs.Contains(TWeakObjectPtr<UEdGraph>(GraphB)));

		DirectSession.MarkGraphDirty(GraphA, BlueprintA);
		TestTrue(
			TEXT("a later mutation re-registers the drained target graph"),
			DirectSession.DirtyGraphs.Contains(TWeakObjectPtr<UEdGraph>(GraphA)));
		TestEqual(
			TEXT("re-registration preserves the unrelated pending graph"),
			DirectSession.DirtyGraphs.Num(), 2);
	}

	{
		FLuaSessionData StaleKeySession;
		UEdGraph* TransientGraphA = NewObject<UEdGraph>();
		UEdGraph* TransientGraphB = NewObject<UEdGraph>();
		UBlueprint* TransientOwnerA = NewObject<UBlueprint>();
		UBlueprint* TransientOwnerB = NewObject<UBlueprint>();
		const TWeakObjectPtr<UEdGraph> WeakGraphA(TransientGraphA);
		const TWeakObjectPtr<UEdGraph> WeakGraphB(TransientGraphB);

		StaleKeySession.LoadedGraphs.Add(WeakGraphA);
		StaleKeySession.LoadedGraphs.Add(WeakGraphB);
		StaleKeySession.MarkGraphDirty(TransientGraphA, TransientOwnerA);
		StaleKeySession.MarkGraphDirty(TransientGraphB, TransientOwnerB);
		TestEqual(
			TEXT("weak-key fixtures begin as two distinct loaded graphs"),
			StaleKeySession.LoadedGraphs.Num(), 2);
		TestEqual(
			TEXT("weak-key fixtures begin as two distinct dirty graphs"),
			StaleKeySession.DirtyGraphs.Num(), 2);

		TransientGraphA = nullptr;
		TransientGraphB = nullptr;
		TransientOwnerA = nullptr;
		TransientOwnerB = nullptr;
		CollectGarbage(RF_NoFlags);

		TestFalse(TEXT("first weak graph becomes stale"), WeakGraphA.IsValid());
		TestFalse(TEXT("second weak graph becomes stale"), WeakGraphB.IsValid());
		TestTrue(
			TEXT("stale weak graph identities remain distinct"),
			WeakGraphA.HasSameIndexAndSerialNumber(WeakGraphB) == false);
		TestTrue(
			TEXT("first stale loaded-graph key remains addressable"),
			StaleKeySession.LoadedGraphs.Contains(WeakGraphA));
		TestTrue(
			TEXT("second stale loaded-graph key remains addressable"),
			StaleKeySession.LoadedGraphs.Contains(WeakGraphB));
		TestTrue(
			TEXT("first stale dirty-graph key remains addressable"),
			StaleKeySession.DirtyGraphs.Contains(WeakGraphA));
		TestTrue(
			TEXT("second stale dirty-graph key remains addressable"),
			StaleKeySession.DirtyGraphs.Contains(WeakGraphB));

		TestEqual(
			TEXT("removing the first stale loaded key removes only one"),
			StaleKeySession.LoadedGraphs.Remove(WeakGraphA), 1);
		TestEqual(
			TEXT("removing the first stale dirty key removes only one"),
			StaleKeySession.DirtyGraphs.Remove(WeakGraphA), 1);
		TestTrue(
			TEXT("second stale loaded key survives first-key removal"),
			StaleKeySession.LoadedGraphs.Contains(WeakGraphB));
		TestTrue(
			TEXT("second stale dirty key survives first-key removal"),
			StaleKeySession.DirtyGraphs.Contains(WeakGraphB));
	}

	const FScriptResult Cleanup = RunLua(
		TEXT("leave fixtures saved and clean before deletion"),
		FString::Printf(TEXT(R"LUA(
local asset_a = open_asset("%s")
local asset_b = open_asset("%s")
if not asset_a or not asset_b then error("failed to reopen fixtures") end
if not asset_a:save() or not asset_b:save() then error("failed to clean fixtures") end
return tostring(asset_a:info().package_dirty)
    .. "," .. tostring(asset_b:info().package_dirty)
)LUA"), *PathA, *PathB));
	TestEqual(
		TEXT("fixtures end clean before deletion"),
		Cleanup.ReturnValue, FString(TEXT("false,false")));

	for (const FString& Path : { PathA, PathB })
	{
		if (UEditorAssetLibrary::DoesAssetExist(Path))
		{
			TestTrue(
				*FString::Printf(TEXT("unique fixture %s deletes cleanly"), *Path),
				UEditorAssetLibrary::DeleteAsset(Path));
		}
	}

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FNeoStackLuaSaveCheckpointRollbackTest,
	"NeoStackAI.Lua.SaveCheckpointRollback",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNeoStackLuaSaveCheckpointRollbackTest::RunTest(
	const FString& Parameters)
{
	const FString AssetPath =
		NeoStackUniqueBindingTestPath(TEXT("NSAI_SaveCheckpointStaticMesh"));
	const FString AssetName = FPackageName::GetShortName(AssetPath);
	if (UEditorAssetLibrary::DoesAssetExist(AssetPath))
	{
		TestTrue(
			TEXT("pre-existing save-checkpoint fixture deletes cleanly"),
			UEditorAssetLibrary::DeleteAsset(AssetPath));
	}

	AddExpectedError(
		TEXT("NSAI_INTENTIONAL_AFTER_SAVE"),
		EAutomationExpectedErrorFlags::Contains,
		1);
	const FScriptResult FailedAfterSave =
		FNeoLuaState::ExecuteSyncBlocking(FString::Printf(TEXT(R"LUA(
local path = "%s"
local duplicated = duplicate_asset(
    "/Engine/BasicShapes/Sphere",
    "%s",
    "/Game/_BindingTests")
if not duplicated or duplicated.success ~= true then
    error("failed to duplicate save-checkpoint fixture")
end
local mesh = open_asset(path)
if not mesh then error("failed to open save-checkpoint fixture") end
if not mesh:save() then error("failed to save checkpoint fixture") end
error("NSAI_INTENTIONAL_AFTER_SAVE")
)LUA"), *AssetPath, *AssetName));

	TestFalse(
		TEXT("intentional post-save Lua error is surfaced"),
		FailedAfterSave.bSuccess);
	TestTrue(
		TEXT("failure identifies the deliberate post-save error"),
		FailedAfterSave.Error.Contains(
			TEXT("NSAI_INTENTIONAL_AFTER_SAVE")));
	TestTrue(
		TEXT("failure explains that the persistent checkpoint remains committed"),
		FailedAfterSave.Error.Contains(
			TEXT("saved checkpoint(s)")));

	UStaticMesh* Mesh = Cast<UStaticMesh>(
		UEditorAssetLibrary::LoadAsset(AssetPath));
	TestNotNull(
		TEXT("saved duplicated mesh remains loadable after later rollback"),
		Mesh);
	if (Mesh)
	{
		TestTrue(
			TEXT("rollback does not strip the saved mesh source models"),
			Mesh->GetNumSourceModels() > 0);
		TestFalse(
			TEXT("checkpointed package remains clean after empty later rollback"),
			Mesh->GetOutermost()->IsDirty());
	}

	TestTrue(
		TEXT("valid save-checkpoint fixture deletes cleanly"),
		UEditorAssetLibrary::DeleteAsset(AssetPath));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FNeoStackBlueprintComponentRollbackTest,
	"NeoStackAI.Blueprint.ComponentConstructionRollback",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNeoStackBlueprintComponentRollbackTest::RunTest(
	const FString& Parameters)
{
	const FString AssetPath =
		NeoStackUniqueBindingTestPath(TEXT("NSAI_ComponentRollback"));
	if (UEditorAssetLibrary::DoesAssetExist(AssetPath))
	{
		TestTrue(
			TEXT("pre-existing component rollback fixture deletes cleanly"),
			UEditorAssetLibrary::DeleteAsset(AssetPath));
	}

	AddExpectedError(
		TEXT("NSAI_INTENTIONAL_COMPONENT_ROLLBACK"),
		EAutomationExpectedErrorFlags::Contains,
		1);
	const FScriptResult FailedConstruction =
		FNeoLuaState::ExecuteSyncBlocking(FString::Printf(TEXT(R"LUA(
local path = "%s"
local bp = create_asset(path, "Blueprint", { parent = "Actor" })
if not bp then error("failed to create rollback fixture") end
if not bp:add_component("SceneRoot", "SceneComponent") then
    error("failed to add rollback root")
end
if not bp:add_component("Deck", "StaticMeshComponent", "SceneRoot") then
    error("failed to add rollback mesh")
end
error("NSAI_INTENTIONAL_COMPONENT_ROLLBACK")
)LUA"), *AssetPath));

	TestFalse(
		TEXT("intentional component-construction error is surfaced"),
		FailedConstruction.bSuccess);
	TestTrue(
		TEXT("failure identifies the deliberate rollback point"),
		FailedConstruction.Error.Contains(
			TEXT("NSAI_INTENTIONAL_COMPONENT_ROLLBACK")));
	TestFalse(
		TEXT("failed unsaved Blueprint construction leaves no asset"),
		UEditorAssetLibrary::DoesAssetExist(AssetPath));

	const FScriptResult Retry =
		FNeoLuaState::ExecuteSyncBlocking(FString::Printf(TEXT(R"LUA(
local path = "%s"
local bp = create_asset(path, "Blueprint", { parent = "Actor" })
if not bp then error("failed to recreate rollback fixture") end
if not bp:add_component("SceneRoot", "SceneComponent") then
    error("failed to add retry root")
end
if not bp:add_component("Deck", "StaticMeshComponent", "SceneRoot") then
    error("failed to add retry mesh")
end
local compiled = bp:compile()
if not compiled or not compiled.success then error("retry compile failed") end
if not bp:save() then error("retry save failed") end
return "retry-ok"
)LUA"), *AssetPath));
	TestTrue(
		*FString::Printf(TEXT("same-path retry succeeds: %s"), *Retry.Error),
		Retry.bSuccess);
	TestEqual(
		TEXT("same-path retry completes after rollback"),
		Retry.ReturnValue,
		FString(TEXT("retry-ok")));
	TestTrue(
		TEXT("valid retry fixture deletes cleanly"),
		UEditorAssetLibrary::DeleteAsset(AssetPath));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FNeoStackCreatedAssetCheckpointRollbackTest,
	"NeoStackAI.Lua.CreatedAssetCheckpointRollback",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNeoStackCreatedAssetCheckpointRollbackTest::RunTest(
	const FString& Parameters)
{
	const FString AssetPath =
		NeoStackUniqueBindingTestPath(TEXT("NSAI_CreatedCheckpointBlueprint"));
	if (UEditorAssetLibrary::DoesAssetExist(AssetPath))
	{
		TestTrue(
			TEXT("pre-existing created-checkpoint fixture deletes cleanly"),
			UEditorAssetLibrary::DeleteAsset(AssetPath));
	}

	AddExpectedError(
		TEXT("NSAI_INTENTIONAL_AFTER_CREATED_SAVE"),
		EAutomationExpectedErrorFlags::Contains,
		1);
	const FScriptResult FailedAfterSave =
		FNeoLuaState::ExecuteSyncBlocking(FString::Printf(TEXT(R"LUA(
local path = "%s"
local bp = create_asset(path, "Blueprint", { parent = "Actor" })
if not bp then error("failed to create checkpoint Blueprint") end
if not bp:add_component("SceneRoot", "/Script/Engine.SceneComponent") then
    error("failed to author checkpoint Blueprint")
end
local compiled = bp:compile()
if not compiled or not compiled.success then
    error("failed to compile checkpoint Blueprint")
end
if not bp:save() then error("failed to save checkpoint Blueprint") end
error("NSAI_INTENTIONAL_AFTER_CREATED_SAVE")
)LUA"), *AssetPath));

	TestFalse(
		TEXT("intentional post-save creation error is surfaced"),
		FailedAfterSave.bSuccess);
	TestTrue(
		TEXT("created-asset failure reports the persistent checkpoint"),
		FailedAfterSave.Error.Contains(TEXT("saved checkpoint(s)")));

	UBlueprint* Blueprint = Cast<UBlueprint>(
		UEditorAssetLibrary::LoadAsset(AssetPath));
	TestNotNull(
		TEXT("saved created Blueprint survives later segment failure"),
		Blueprint);
	if (Blueprint)
	{
		TestTrue(
			TEXT("surviving checkpoint Blueprint retains its generated class"),
			Blueprint->GeneratedClass != nullptr);
		TestFalse(
			TEXT("checkpointed created Blueprint remains clean"),
			Blueprint->GetOutermost()->IsDirty());
	}

	TestTrue(
		TEXT("created-checkpoint fixture deletes cleanly"),
		UEditorAssetLibrary::DeleteAsset(AssetPath));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FNeoStackWidgetBindRollbackSurvivalTest,
	"NeoStackAI.WidgetBlueprint.BindEventRollbackSurvival",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNeoStackWidgetBindRollbackSurvivalTest::RunTest(
	const FString& Parameters)
{
	const FString AssetPath =
		NeoStackUniqueBindingTestPath(TEXT("NSAI_WidgetBindRollback"));
	if (UEditorAssetLibrary::DoesAssetExist(AssetPath))
	{
		TestTrue(
			TEXT("pre-existing widget-bind fixture deletes cleanly"),
			UEditorAssetLibrary::DeleteAsset(AssetPath));
	}

	const FScriptResult Fixture = FNeoLuaState::ExecuteSyncBlocking(
		FString::Printf(TEXT(R"LUA(
local path = "%s"
local bp = create_asset(path, "WidgetBlueprint")
if not bp then error("failed to create widget-bind fixture") end
if not bp:add_widget("CanvasPanel", { name = "RootCanvas" }) then
    error("failed to add widget-bind root")
end
if not bp:add_widget("Button", {
    name = "RollbackButton",
    parent = "RootCanvas",
}) then
    error("failed to add widget-bind button")
end
local compiled = bp:compile()
if not compiled or not compiled.success then
    error("failed to compile widget-bind fixture")
end
if not bp:save() then error("failed to save widget-bind fixture") end
return "fixture-ready"
)LUA"), *AssetPath));
	TestTrue(
		*FString::Printf(TEXT("widget-bind fixture succeeds: %s"), *Fixture.Error),
		Fixture.bSuccess);

	UObject* FixtureAsset = UEditorAssetLibrary::LoadAsset(AssetPath);
	TestNotNull(TEXT("widget-bind fixture loads"), FixtureAsset);
	UAssetEditorSubsystem* AssetEditors = GEditor
		? GEditor->GetEditorSubsystem<UAssetEditorSubsystem>()
		: nullptr;
	TestNotNull(TEXT("asset editor subsystem is available"), AssetEditors);
	if (AssetEditors && FixtureAsset)
	{
		AssetEditors->CloseAllEditorsForAsset(FixtureAsset);
		TestNull(
			TEXT("fixture editor begins closed"),
			AssetEditors->FindEditorForAsset(FixtureAsset, false));
	}

	AddExpectedError(
		TEXT("NSAI_INTENTIONAL_WIDGET_BIND_ROLLBACK"),
		EAutomationExpectedErrorFlags::Contains,
		1);
	const FScriptResult FailedBind = FNeoLuaState::ExecuteSyncBlocking(
		FString::Printf(TEXT(R"LUA(
local bp = open_asset("%s")
if not bp then error("failed to reopen widget-bind fixture") end
if not bp:bind_event("RollbackButton", "OnClicked") then
    error("failed to bind widget event")
end
error("NSAI_INTENTIONAL_WIDGET_BIND_ROLLBACK")
)LUA"), *AssetPath));

	TestFalse(
		TEXT("intentional post-bind Lua error is surfaced"),
		FailedBind.bSuccess);
	TestTrue(
		TEXT("failure identifies the deliberate widget-bind rollback"),
		FailedBind.Error.Contains(
			TEXT("NSAI_INTENTIONAL_WIDGET_BIND_ROLLBACK")));
	if (AssetEditors && FixtureAsset)
	{
		TestNull(
			TEXT("headless bind_event does not open a Widget Blueprint editor"),
			AssetEditors->FindEditorForAsset(FixtureAsset, false));
	}

	const FScriptResult Retry = FNeoLuaState::ExecuteSyncBlocking(
		FString::Printf(TEXT(R"LUA(
local bp = open_asset("%s")
if not bp then error("failed to reopen widget-bind fixture after rollback") end
if not bp:bind_event("RollbackButton", "OnClicked") then
    error("failed to bind widget event after rollback")
end
if not bp:unbind_event("RollbackButton", "OnClicked") then
    error("failed to remove retry widget event")
end
if not bp:save() then error("failed to save retry widget-bind fixture") end
return "retry-ok"
)LUA"), *AssetPath));
	TestTrue(
		*FString::Printf(TEXT("post-rollback retry succeeds: %s"), *Retry.Error),
		Retry.bSuccess);
	TestEqual(
		TEXT("post-rollback retry proves the original event node was undone"),
		Retry.ReturnValue,
		FString(TEXT("retry-ok")));

	TestTrue(
		TEXT("widget-bind fixture deletes cleanly"),
		UEditorAssetLibrary::DeleteAsset(AssetPath));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FNeoStackWidgetDesiredFocusRollbackSurvivalTest,
	"NeoStackAI.WidgetBlueprint.DesiredFocusRollbackSurvival",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNeoStackWidgetDesiredFocusRollbackSurvivalTest::RunTest(
	const FString& Parameters)
{
	const FString AssetPath =
		NeoStackUniqueBindingTestPath(TEXT("NSAI_WidgetFocusRollback"));
	if (UEditorAssetLibrary::DoesAssetExist(AssetPath))
	{
		TestTrue(
			TEXT("pre-existing widget-focus fixture deletes cleanly"),
			UEditorAssetLibrary::DeleteAsset(AssetPath));
	}

	const FScriptResult Fixture = FNeoLuaState::ExecuteSyncBlocking(
		FString::Printf(TEXT(R"LUA(
local path = "%s"
local bp = create_asset(path, "WidgetBlueprint")
if not bp then error("failed to create widget-focus fixture") end
if not bp:add_widget("CanvasPanel", { name = "RootCanvas" }) then
    error("failed to add widget-focus root")
end
for _, name in ipairs({"FocusA", "FocusB"}) do
    if not bp:add_widget("Button", { name = name, parent = "RootCanvas" }) then
        error("failed to add " .. name)
    end
end
local compiled = bp:compile()
if not compiled or not compiled.success then
    error("failed to compile widget-focus fixture")
end
if not bp:set_desired_focus("FocusA") then
    error("failed to set initial desired focus")
end
if not bp:save() then error("failed to save widget-focus fixture") end
return "fixture-ready"
)LUA"), *AssetPath));
	TestTrue(
		*FString::Printf(TEXT("widget-focus fixture succeeds: %s"), *Fixture.Error),
		Fixture.bSuccess);

	UObject* FixtureAsset = UEditorAssetLibrary::LoadAsset(AssetPath);
	TestNotNull(TEXT("widget-focus fixture loads"), FixtureAsset);
	UAssetEditorSubsystem* AssetEditors = GEditor
		? GEditor->GetEditorSubsystem<UAssetEditorSubsystem>()
		: nullptr;
	TestNotNull(TEXT("asset editor subsystem is available"), AssetEditors);
	if (AssetEditors && FixtureAsset)
	{
		AssetEditors->CloseAllEditorsForAsset(FixtureAsset);
		TestNotNull(
			TEXT("Widget Blueprint editor opens before rollback"),
			NeoLuaEditor::OpenAssetEditorAndWait(
				FixtureAsset,
				/*MaxTickSteps=*/60,
				/*bFocusIfOpen=*/false));
	}

	AddExpectedError(
		TEXT("NSAI_INTENTIONAL_WIDGET_FOCUS_ROLLBACK"),
		EAutomationExpectedErrorFlags::Contains,
		1);
	const FScriptResult FailedFocus = FNeoLuaState::ExecuteSyncBlocking(
		FString::Printf(TEXT(R"LUA(
local bp = open_asset("%s")
if not bp then error("failed to reopen widget-focus fixture") end
if not bp:set_desired_focus("FocusB") then
    error("failed to mutate desired focus")
end
error("NSAI_INTENTIONAL_WIDGET_FOCUS_ROLLBACK")
)LUA"), *AssetPath));
	TestFalse(
		TEXT("intentional post-focus Lua error is surfaced"),
		FailedFocus.bSuccess);
	TestTrue(
		TEXT("failure identifies the deliberate focus rollback"),
		FailedFocus.Error.Contains(
			TEXT("NSAI_INTENTIONAL_WIDGET_FOCUS_ROLLBACK")));

	const FScriptResult Readback = FNeoLuaState::ExecuteSyncBlocking(
		FString::Printf(TEXT(R"LUA(
local bp = open_asset("%s")
if not bp then error("failed to reopen widget-focus fixture after rollback") end
return bp:get_desired_focus()
)LUA"), *AssetPath));
	TestTrue(
		*FString::Printf(TEXT("post-focus rollback readback succeeds: %s"), *Readback.Error),
		Readback.bSuccess);
	TestEqual(
		TEXT("Undo restores the original desired focus"),
		Readback.ReturnValue,
		FString(TEXT("FocusA")));

	// Force more than a full cold-editor priming budget through the finalization
	// path and verify the next editor tick survives.
	for (int32 Index = 0; Index < 512; ++Index)
	{
		FBlueprintActionDatabase::Get().Tick(1.0f / 60.0f);
	}

	if (AssetEditors && FixtureAsset)
	{
		AssetEditors->CloseAllEditorsForAsset(FixtureAsset);
	}
	TestTrue(
		TEXT("widget-focus fixture deletes cleanly after forced priming"),
		UEditorAssetLibrary::DeleteAsset(AssetPath));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FNeoStackWidgetCompileCheckpointRollbackTest,
	"NeoStackAI.Lua.WidgetCompileCheckpointRollback",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNeoStackWidgetCompileCheckpointRollbackTest::RunTest(
	const FString& Parameters)
{
	const FString ChildPath =
		NeoStackUniqueBindingTestPath(TEXT("WBP_NSCompileCheckpointChild"));
	const FString ParentPath =
		NeoStackUniqueBindingTestPath(TEXT("WBP_NSCompileCheckpointParent"));
	const FString ChildClassPath =
		ChildPath + TEXT(".") + FPackageName::GetShortName(ChildPath) + TEXT("_C");
	for (const FString& Path : { ParentPath, ChildPath })
	{
		if (UEditorAssetLibrary::DoesAssetExist(Path))
		{
			TestTrue(
				*FString::Printf(TEXT("stale fixture %s deletes cleanly"), *Path),
				UEditorAssetLibrary::DeleteAsset(Path));
		}
	}

	const FScriptResult Fixture = FNeoLuaState::ExecuteSyncBlocking(
		FString::Printf(TEXT(R"LUA(
local child_path = "%s"
local parent_path = "%s"
local child_class = "%s"
local child = create_asset(child_path, "WidgetBlueprint")
if not child then error("failed to create child widget") end
if not child:add_widget("/Script/UMG.Border", { name = "ChildRoot" }) then
    error("failed to add child root")
end
local child_compile = child:compile()
if not child_compile or not child_compile.success then
    error("failed to compile child widget")
end
if not child:save() then error("failed to save child widget") end

local parent = create_asset(parent_path, "WidgetBlueprint")
if not parent then error("failed to create parent widget") end
if not parent:add_widget("/Script/UMG.CanvasPanel", { name = "ParentRoot" }) then
    error("failed to add parent root")
end
if not parent:add_widget(child_class, {
    name = "NestedVariable", parent = "ParentRoot", is_variable = true
}) then
    error("failed to add variable nested child")
end
if not parent:add_widget(child_class, {
    name = "NestedPlain", parent = "ParentRoot", is_variable = false
}) then
    error("failed to add plain nested child")
end
local parent_compile = parent:compile()
if not parent_compile or not parent_compile.success then
    error("failed to compile parent widget")
end
if not parent:save() then error("failed to save parent widget") end
return "fixture-ready"
)LUA"), *ChildPath, *ParentPath, *ChildClassPath));
	TestTrue(
		*FString::Printf(TEXT("nested-widget fixture succeeds: %s"), *Fixture.Error),
		Fixture.bSuccess);

	AddExpectedError(
		TEXT("NSAI_INTENTIONAL_AFTER_WIDGET_COMPILE"),
		EAutomationExpectedErrorFlags::Contains,
		1);
	const FScriptResult FailedAfterCompile =
		FNeoLuaState::ExecuteSyncBlocking(FString::Printf(TEXT(R"LUA(
local parent = open_asset("%s")
if not parent then error("failed to reopen parent widget") end
local compiled = parent:compile()
if not compiled or not compiled.success then
    error("failed to recompile parent widget")
end
error("NSAI_INTENTIONAL_AFTER_WIDGET_COMPILE")
)LUA"), *ParentPath));
	TestFalse(
		TEXT("intentional post-compile error is surfaced"),
		FailedAfterCompile.bSuccess);
	TestTrue(
		TEXT("failure identifies the deliberate post-compile point"),
		FailedAfterCompile.Error.Contains(
			TEXT("NSAI_INTENTIONAL_AFTER_WIDGET_COMPILE")));
	TestTrue(
		TEXT("failure reports the non-undoable compile checkpoint"),
		FailedAfterCompile.Error.Contains(TEXT("in-memory checkpoint(s)")));

	UWidgetBlueprint* Parent = Cast<UWidgetBlueprint>(
		UEditorAssetLibrary::LoadAsset(ParentPath));
	TestNotNull(TEXT("parent widget survives post-compile failure"), Parent);
	if (Parent && Parent->WidgetTree)
	{
		TestNotNull(
			TEXT("variable nested child survives rollback boundary"),
			Parent->WidgetTree->FindWidget(TEXT("NestedVariable")));
		TestNotNull(
			TEXT("plain nested child survives rollback boundary"),
			Parent->WidgetTree->FindWidget(TEXT("NestedPlain")));
#if ENGINE_MAJOR_VERSION > 5 || (ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 6)
		TestTrue(
			TEXT("variable nested child retains its compiler GUID"),
			Parent->WidgetVariableNameToGuidMap.Contains(
				TEXT("NestedVariable")));
		TestTrue(
			TEXT("plain nested child retains its compiler GUID"),
			Parent->WidgetVariableNameToGuidMap.Contains(
				TEXT("NestedPlain")));
#endif
	}

	const FScriptResult Recompile = FNeoLuaState::ExecuteSyncBlocking(
		FString::Printf(TEXT(R"LUA(
local parent = open_asset("%s")
if not parent then error("failed to reopen surviving parent") end
local compiled = parent:compile()
if not compiled or not compiled.success
    or compiled.error_count ~= 0 or compiled.warning_count ~= 0 then
    error("surviving parent did not recompile cleanly")
end
local info = parent:widget_info()
if not info or info.widget_count ~= 3 then
    error("nested child count changed after post-compile failure")
end
return "survived"
)LUA"), *ParentPath));
	TestTrue(
		*FString::Printf(TEXT("survival recompile succeeds: %s"), *Recompile.Error),
		Recompile.bSuccess);
	TestEqual(
		TEXT("survival recompile preserves both hidden variants"),
		Recompile.ReturnValue,
		FString(TEXT("survived")));

	TestTrue(
		TEXT("parent compile-checkpoint fixture deletes cleanly"),
		UEditorAssetLibrary::DeleteAsset(ParentPath));
	TestTrue(
		TEXT("child compile-checkpoint fixture deletes cleanly"),
		UEditorAssetLibrary::DeleteAsset(ChildPath));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
