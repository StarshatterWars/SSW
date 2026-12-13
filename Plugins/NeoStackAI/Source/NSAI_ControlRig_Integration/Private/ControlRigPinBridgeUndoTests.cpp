// Copyright 2026 Betide Studio. All Rights Reserved.
//
// Undo coverage for the RigVM pin bridge: the generic set_pin verb reaches a
// Control Rig model pin through FLuaGraphCapabilityBridges::SetPinFunctionName
// (_cr_set_pin, LuaBinding_ControlRigGraphOps.cpp). Each
// FNeoLuaState::ExecuteSyncBlocking call is one execute_script transaction, so
// GEditor->UndoTransaction after the write must restore the model default the
// pin had before it, and delete_node's bridge route must be undoable too.
//
// Fixture: an engine Control Rig module duplicated through the Lua surface.
// Without a duplicable engine rig or the Set Transform unit the test warns
// and passes, matching ControlRigTransactionTests.cpp.

#ifndef WITH_NSAI_CONTROLRIG_INTEGRATION
#define WITH_NSAI_CONTROLRIG_INTEGRATION 0
#endif
#if WITH_NSAI_CONTROLRIG_INTEGRATION && WITH_DEV_AUTOMATION_TESTS

#include "Editor.h"
#include "Editor/TransBuffer.h"
#include "Lua/NeoLuaState.h"
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "Misc/PackageName.h"
#include "Misc/ScopeExit.h"
#include "ObjectTools.h"
#include "UObject/Package.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FNeoStackControlRigPinBridgeUndoTest,
	"NeoStack.ControlRig.PinBridgeUndo",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNeoStackControlRigPinBridgeUndoTest::RunTest(const FString& Parameters)
{
	if (!GEditor || !GEditor->Trans)
	{
		AddWarning(TEXT("Not exercised: GEditor / transaction buffer unavailable"));
		return true;
	}
	if (GEditor->IsTransactionActive() || GUndo)
	{
		AddWarning(TEXT("Not exercised: another editor transaction is active"));
		return true;
	}

	const FString Suffix = FGuid::NewGuid().ToString(EGuidFormats::Digits);
	const FString RigName = TEXT("CR_PinUndo_") + Suffix;
	const FString RigPath = TEXT("/Game/_BindingTests/") + RigName;

	auto DeleteRigFixture = [this, RigPath, RigName]()
	{
		if (GEditor->IsTransactionActive())
		{
			AddWarning(FString::Printf(TEXT("rig fixture '%s' left on disk: an editor transaction is still active"), *RigPath));
			return;
		}
		const FString RigObjectPath = RigPath + TEXT(".") + RigName;
		UObject* Rig = FindObject<UObject>(nullptr, *RigObjectPath);
		if (!Rig && FPackageName::DoesPackageExist(RigPath))
		{
			Rig = LoadObject<UObject>(nullptr, *RigObjectPath);
		}
		if (!Rig)
		{
			return;
		}
		TArray<UObject*> ToDelete;
		ToDelete.Add(Rig);
		const int32 Deleted = ObjectTools::ForceDeleteObjects(ToDelete, /*ShowConfirmation=*/false);
		if (Deleted != 1)
		{
			AddWarning(FString::Printf(TEXT("rig fixture '%s' was not deleted (ForceDeleteObjects returned %d); leftover under Content/_BindingTests"), *RigPath, Deleted));
		}
	};

	auto Run = [this, &RigPath](const FString& Script) -> FScriptResult
	{
		const FString Code = FString::Printf(TEXT("local rig_path = \"%s\"\n%s"), *RigPath, *Script);
		FScriptResult Result = FNeoLuaState::ExecuteSyncBlocking(Code);
		if (!Result.bSuccess)
		{
			AddError(FString::Printf(TEXT("script failed: %s\n%s"), *Result.Error, *FString::Join(Result.Trace, TEXT("\n"))));
		}
		return Result;
	};
	auto UndoId = [this]() { return GEditor->Trans->GetUndoContext(false).TransactionId; };

	// --- Fixture + one Set Transform unit node (its own transaction; not undone here). ---
	const FScriptResult Fixture = Run(FString::Printf(TEXT(R"LUA(
local candidates = { "/ControlRig/Modules/Modules58/Root", "/ControlRig/Modules/Root" }
local duplicated = nil
for _, source in ipairs(candidates) do
    local result = duplicate_asset(source, "%s", "/Game/_BindingTests")
    if result and result.success then duplicated = source break end
end
if not duplicated then return "missing" end
local cr = open_asset(rig_path)
if not cr then return "open-failed" end
local graphs = cr:list("graphs")
if not graphs or #graphs == 0 then return "no-graphs" end
local choices = find_nodes("Set Transform", cr.path, graphs[1], 10)
if not choices or #choices == 0 then return "no-unit" end
local node = add_node(cr.path, graphs[1], choices[1], -900, 2400)
if not node then return "add-failed" end
return graphs[1] .. "|" .. node.handle
)LUA"), *RigName));
	if (!Fixture.bSuccess || Fixture.ReturnValue == TEXT("missing") || Fixture.ReturnValue == TEXT("no-unit")
		|| Fixture.ReturnValue == TEXT("no-graphs"))
	{
		AddWarning(FString::Printf(TEXT("Not exercised: Control Rig fixture unavailable (%s %s)"), *Fixture.ReturnValue, *Fixture.Error));
		if (Fixture.ReturnValue != TEXT("missing"))
		{
			DeleteRigFixture();
		}
		return true;
	}
	ON_SCOPE_EXIT { DeleteRigFixture(); };

	FString GraphName, NodeHandle;
	if (!TestTrue(TEXT("fixture returns graph and node handle"), Fixture.ReturnValue.Split(TEXT("|"), &GraphName, &NodeHandle)))
	{
		return false;
	}

	// Handles are node GUIDs; read_graph re-registers them in a fresh session.
	const FString Prelude = FString::Printf(TEXT(R"LUA(
local graph_name = "%s"
local handle = "%s"
local cr = open_asset(rig_path)
if not cr then return "open-failed" end
if not read_graph(cr.path, graph_name) then return "read-failed" end
)LUA"), *GraphName, *NodeHandle);

	// Baseline: bPropagateToChildren defaults to True on both the current and the
	// deprecated "Set Transform" units (RigUnit_SetTransform.h / RigUnit_SetBoneTransform.h,
	// 5.5 and 5.8), which is what find_nodes("Set Transform")[1] may return.
	const FScriptResult Before = Run(Prelude + TEXT(R"LUA(
return tostring(get_pin(handle, "bPropagateToChildren"))
)LUA"));
	TestEqual(TEXT("baseline pin default"), Before.ReturnValue.ToLower(), FString(TEXT("true")));

	// Write through the bridge.
	const FGuid BeforeWrite = UndoId();
	const FScriptResult Write = Run(Prelude + TEXT(R"LUA(
if not set_pin(handle, "bPropagateToChildren", "False") then return "set-failed" end
return tostring(get_pin(handle, "bPropagateToChildren"))
)LUA"));
	TestEqual(TEXT("set_pin writes through the bridge"), Write.ReturnValue.ToLower(), FString(TEXT("false")));
	TestTrue(TEXT("set_pin produced an undo record"), UndoId() != BeforeWrite);

	// Refused write (missing pin) must not create an undo record or touch the value.
	const FGuid BeforeRefused = UndoId();
	const FScriptResult Refused = Run(Prelude + TEXT(R"LUA(
local r = set_pin(handle, "DefinitelyMissingPin", "1.0")
return (r == nil and "refused" or "accepted") .. "|" .. tostring(get_pin(handle, "bPropagateToChildren"))
)LUA"));
	TestTrue(TEXT("missing pin is refused and the real pin is untouched"),
		Refused.ReturnValue.ToLower() == TEXT("refused|false"));
	TestTrue(TEXT("refused write left no undo record"), UndoId() == BeforeRefused);

	// Undo the write: the model default returns to True.
	TestTrue(TEXT("undo set_pin succeeds"), GEditor->UndoTransaction(false));
	const FScriptResult AfterUndo = Run(Prelude + TEXT(R"LUA(
return tostring(get_pin(handle, "bPropagateToChildren"))
)LUA"));
	TestEqual(TEXT("undo restores the pre-write pin default"), AfterUndo.ReturnValue.ToLower(), FString(TEXT("true")));

	// delete_node through the bridge, then undo brings the node back. The undo
	// re-creates the RigVM ed-graph node from the restored model node, so its
	// UEdGraphNode GUID (our handle) is not stable across the round trip; count
	// nodes by title instead of looking the handle up again.
	const FString CountByTitle = FString::Printf(TEXT(R"LUA(
local function count_units()
    local g = read_graph(cr.path, "%s")
    local n = 0
    for _, node in ipairs(g and g.nodes or {}) do
        if string.find(node.name or "", "Set Transform", 1, true) then n = n + 1 end
    end
    return n
end
)LUA"), *GraphName);
	const FScriptResult BeforeDelete = Run(Prelude + CountByTitle + TEXT("return tostring(count_units())"));
	const int32 UnitsBefore = FCString::Atoi(*BeforeDelete.ReturnValue);
	TestTrue(TEXT("fixture graph holds the unit node"), UnitsBefore >= 1);

	const FScriptResult Deleted = Run(Prelude + CountByTitle + TEXT(R"LUA(
if not delete_node(handle) then return "delete-failed" end
return tostring(count_units())
)LUA"));
	TestEqual(TEXT("delete_node routes through the RigVM bridge"), FCString::Atoi(*Deleted.ReturnValue), UnitsBefore - 1);

	TestTrue(TEXT("undo delete_node succeeds"), GEditor->UndoTransaction(false));
	const FScriptResult Restored = Run(FString::Printf(TEXT(R"LUA(
local cr = open_asset(rig_path)
if not cr then return "open-failed" end
%s
return tostring(count_units())
)LUA"), *CountByTitle));
	TestEqual(TEXT("undo restores the deleted RigVM node"), FCString::Atoi(*Restored.ReturnValue), UnitsBefore);

	TestFalse(TEXT("no transaction left open"), GEditor->IsTransactionActive());
	return true;
}

#endif // WITH_NSAI_CONTROLRIG_INTEGRATION && WITH_DEV_AUTOMATION_TESTS
