#ifndef WITH_NSAI_COMPOSURE_INTEGRATION
#define WITH_NSAI_COMPOSURE_INTEGRATION 0
#endif
#if WITH_NSAI_COMPOSURE_INTEGRATION && WITH_DEV_AUTOMATION_TESTS
// Copyright 2025-2026 Betide Studio. All Rights Reserved.
//
// NeoStack.Composure.* — element lifecycle (create/rename/attach/delete with
// Undo/Redo) and pass authoring through the Lua surface. Both tests warn and
// return when the ComposureLayersEditor element manager is not available.

#include "ComposureExtensionBinding.h"
#include "Lua/LuaBindingRegistry.h"
#include "Lua/LuaStr.h"

#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "Modules/ModuleManager.h"
#include "Editor.h"
#include "Engine/World.h"
#include "Engine/Level.h"
#include "EngineUtils.h"
#include "UObject/Package.h"

#include "CompElementEditorModule.h"
#include "ICompElementManager.h"
#include "CompositingElement.h"
#include "CompositingElements/CompositingElementPasses.h"

#include <sol/sol.hpp>

namespace
{
	constexpr EAutomationTestFlags NSAIComposureTestFlags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter;

	TSharedPtr<ICompElementManager> TestGetManager()
	{
		ICompElementEditorModule* Module = FModuleManager::Get().LoadModulePtr<ICompElementEditorModule>(TEXT("ComposureLayersEditor"));
		return Module ? Module->GetCompElementManager() : nullptr;
	}

	ACompositingElement* TestFindElement(TSharedPtr<ICompElementManager> Manager, const FString& Name)
	{
		TWeakObjectPtr<ACompositingElement> Element;
		if (Manager.IsValid() && Manager->TryGetElement(FName(*Name), Element) && Element.IsValid()) return Element.Get();
		return nullptr;
	}

	struct FComposureLuaHarness
	{
		sol::state Lua;
		FLuaSessionData Session;
		FComposureLuaHarness()
		{
			Lua.open_libraries(sol::lib::base, sol::lib::math, sol::lib::string, sol::lib::table);
			NSAIComposureExtension::BindComposureLua(Lua, Session);
		}
		bool Run(FAutomationTestBase& Test, const TCHAR* Stage, const char* Code)
		{
			const int32 TraceStart = Session.Trace.Num();
			auto R = Lua.safe_script(Code, sol::script_pass_on_error);
			if (!R.valid())
			{
				sol::error E = R;
				Test.AddError(FString::Printf(TEXT("%s: %s"), Stage, UTF8_TO_TCHAR(E.what())));
				for (int32 I = FMath::Max(TraceStart, Session.Trace.Num() - 20); I < Session.Trace.Num(); ++I) Test.AddError(Session.Trace[I]);
				return false;
			}
			return true;
		}
	};

	/** Destroy any element actor whose comp-shot name starts with Prefix (cleanup that survives failed assertions). */
	void CleanupElements(TSharedPtr<ICompElementManager> Manager, const FString& Prefix)
	{
		if (!Manager.IsValid()) return;
		TArray<TWeakObjectPtr<ACompositingElement>> Elements;
		Manager->AddAllCompElementsTo(Elements);
		TArray<FName> ToDelete;
		for (const TWeakObjectPtr<ACompositingElement>& Weak : Elements)
		{
			if (Weak.IsValid() && Weak->GetCompElementName().ToString().StartsWith(Prefix)) ToDelete.Add(Weak->GetCompElementName());
		}
		for (const FName& Name : ToDelete)
		{
			if (TestFindElement(Manager, Name.ToString())) Manager->DeleteElementAndChildren(Name, /*bIsCalledFromEditor=*/false);
		}
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNSAIComposureElementLifecycleUndoTest, "NeoStack.Composure.ElementLifecycleUndo", NSAIComposureTestFlags)
bool FNSAIComposureElementLifecycleUndoTest::RunTest(const FString& Parameters)
{
	TSharedPtr<ICompElementManager> Manager = TestGetManager();
	if (!Manager.IsValid())
	{
		AddWarning(TEXT("Not exercised: ComposureLayersEditor element manager unavailable"));
		return true;
	}
	if (!GEditor || !GEditor->Trans || GEditor->PlayWorld || GEditor->IsTransactionActive())
	{
		AddWarning(TEXT("Not exercised: requires the editor transaction buffer outside PIE"));
		return true;
	}
	UWorld* World = GEditor->GetEditorWorldContext().World();
	if (!World)
	{
		AddWarning(TEXT("Not exercised: no editor world"));
		return true;
	}
	const bool bLevelWasDirty = World->PersistentLevel->GetPackage()->IsDirty();
	const FString Prefix = FString::Printf(TEXT("NSAI_Comp_%s"), *FGuid::NewGuid().ToString(EGuidFormats::Digits).Left(8));
	ON_SCOPE_EXIT
	{
		CleanupElements(Manager, Prefix);
		Manager->RefreshElementsList();
		World->PersistentLevel->GetPackage()->SetDirtyFlag(bLevelWasDirty);
	};

	FComposureLuaHarness H;
	H.Lua["prefix"] = NeoLuaStr::ToStdString(Prefix);
	if (!H.Run(*this, TEXT("create/rename/attach"), R"lua(
		parent_name = prefix .. "_Parent"
		child_name = prefix .. "_Child"
		local parent = composure_create_element(parent_name)
		assert(type(parent) == "table" and parent.name == parent_name, "parent created: " .. tostring(parent and parent.error))
		local dup = composure_create_element(parent_name)
		assert(type(dup) == "table" and dup.ok == false, "duplicate name refused")
		local bad_class = composure_create_element(prefix .. "_Bad", "NoSuchElementClass")
		assert(type(bad_class) == "table" and bad_class.ok == false, "unknown class refused")
		assert(composure_rename_element(parent_name, parent_name .. "_R") == true, "rename")
		parent_name = parent_name .. "_R"
		local child = composure_create_element(child_name, "CompositingElement", {parent = parent_name, resolution = {x = 320, y = 180}, opacity = 0.5})
		assert(type(child) == "table" and child.name == child_name, "child created: " .. tostring(child and child.error))
		local info = child:info()
		assert(info.parent == parent_name, "child parent: " .. tostring(info.parent))
		assert(info.resolution.x == 320 and info.resolution.y == 180, "child resolution")
		assert(math.abs(info.opacity - 0.5) < 0.001, "child opacity")
		local listed = composure_list_elements()
		local found = 0
		for _, e in ipairs(listed.items) do if e.name == parent_name or e.name == child_name then found = found + 1 end end
		assert(found == 2, "both listed: " .. tostring(found))
	)lua")) return false;

	const FString ParentName = NeoLuaStr::ToFString(H.Lua["parent_name"].get<std::string>());
	const FString ChildName = NeoLuaStr::ToFString(H.Lua["child_name"].get<std::string>());
	ACompositingElement* Parent = TestFindElement(Manager, ParentName);
	ACompositingElement* Child = TestFindElement(Manager, ChildName);
	if (!Parent || !Child) { AddError(TEXT("elements not registered with the manager")); return false; }
	TestTrue(TEXT("parent actor in editor world"), Parent->GetWorld() == World);
	TestTrue(TEXT("child's GetElementParent is parent"), Child->GetElementParent() == Parent);

	// Transactions recorded: create parent, rename, create child (with attach inside). Undo all three.
	GEditor->UndoTransaction();
	Manager->RefreshElementsList();
	TestTrue(TEXT("undo #1 removes the child"), TestFindElement(Manager, ChildName) == nullptr);
	GEditor->UndoTransaction();
	Manager->RefreshElementsList();
	TestTrue(TEXT("undo #2 reverts the rename"), TestFindElement(Manager, ParentName) == nullptr && TestFindElement(Manager, Prefix + TEXT("_Parent")) != nullptr);
	GEditor->UndoTransaction();
	Manager->RefreshElementsList();
	TestTrue(TEXT("undo #3 removes the parent"), TestFindElement(Manager, Prefix + TEXT("_Parent")) == nullptr);
	GEditor->RedoTransaction();
	GEditor->RedoTransaction();
	GEditor->RedoTransaction();
	Manager->RefreshElementsList();
	Parent = TestFindElement(Manager, ParentName);
	Child = TestFindElement(Manager, ChildName);
	TestNotNull(TEXT("redo restores the parent"), Parent);
	TestNotNull(TEXT("redo restores the child"), Child);

	if (!H.Run(*this, TEXT("delete parent removes child"), R"lua(
		assert(composure_delete_element(parent_name) == true, "delete parent")
		assert(composure_get_element(parent_name) == nil, "parent gone")
		assert(composure_get_element(child_name) == nil, "child gone with parent")
		local missing = composure_delete_element(parent_name)
		assert(type(missing) == "table" and missing.ok == false, "deleting a missing element is refused")
	)lua")) return false;
	TestTrue(TEXT("no fixture actors remain"), TestFindElement(Manager, ParentName) == nullptr && TestFindElement(Manager, ChildName) == nullptr);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNSAIComposurePassAuthoringTest, "NeoStack.Composure.PassAuthoring", NSAIComposureTestFlags)
bool FNSAIComposurePassAuthoringTest::RunTest(const FString& Parameters)
{
	TSharedPtr<ICompElementManager> Manager = TestGetManager();
	if (!Manager.IsValid())
	{
		AddWarning(TEXT("Not exercised: ComposureLayersEditor element manager unavailable"));
		return true;
	}
	if (!GEditor || GEditor->PlayWorld)
	{
		AddWarning(TEXT("Not exercised: requires the editor world outside PIE"));
		return true;
	}
	UWorld* World = GEditor->GetEditorWorldContext().World();
	if (!World) { AddWarning(TEXT("Not exercised: no editor world")); return true; }
	const bool bLevelWasDirty = World->PersistentLevel->GetPackage()->IsDirty();
	const FString Prefix = FString::Printf(TEXT("NSAI_Pass_%s"), *FGuid::NewGuid().ToString(EGuidFormats::Digits).Left(8));
	ON_SCOPE_EXIT
	{
		CleanupElements(Manager, Prefix);
		Manager->RefreshElementsList();
		World->PersistentLevel->GetPackage()->SetDirtyFlag(bLevelWasDirty);
	};

	FComposureLuaHarness H;
	H.Lua["prefix"] = NeoLuaStr::ToStdString(Prefix);
	if (!H.Run(*this, TEXT("pass authoring"), R"lua(
		local name = prefix .. "_E"
		local e = composure_create_element(name)
		assert(type(e) == "table" and e.name == name, "element created: " .. tostring(e and e.error))
		local classes = composure_list_pass_classes("inputs")
		assert(classes.count > 0, "input pass classes listed")
		local input = e:add("inputs", {name = "NSAIInput", class = "MediaTextureCompositingInput"})
		assert(type(input) == "table" and input.kind == "inputs" and input.name == "NSAIInput", "input pass: " .. tostring(input and input.error))
		local dup = e:add("inputs", {name = "NSAIInput", class = "MediaTextureCompositingInput"})
		assert(type(dup) == "table" and dup.ok == false, "duplicate pass name refused")
		local abstract = e:add("inputs", {name = "NSAIAbstract", class = "CompositingMediaInput"})
		assert(type(abstract) == "table" and abstract.ok == false, "abstract class refused")
		local bad_props = e:add("transforms", {name = "NSAIBad", class = "CompositingElementMaterialPass", properties = {NoSuchProperty = 1}})
		assert(type(bad_props) == "table" and bad_props.ok == false, "bad property key refused")
		assert(e:list("transforms").count == 0, "refused add left no pass behind")
		local transform = e:add("transforms", {name = "NSAITransform", class = "CompositingElementMaterialPass"})
		assert(type(transform) == "table" and transform.kind == "transforms", "transform pass: " .. tostring(transform and transform.error))
		local output = e:add("outputs", {name = "NSAIOutput", class = "RenderTargetCompositingOutput"})
		assert(type(output) == "table" and output.kind == "outputs", "output pass: " .. tostring(output and output.error))
		assert(e:list("inputs").count == 1 and e:list("transforms").count == 1 and e:list("outputs").count == 1, "lists")
		assert(e:configure("NSAITransform", {enabled = false}) == true, "disable pass")
		assert(e:list("transforms").items[1].enabled == false, "pass disabled")
		local cfg_bad = e:configure("NSAITransform", {properties = {NoSuchProperty = true}})
		assert(type(cfg_bad) == "table" and cfg_bad.ok == false, "configure bad key refused")
		assert(e:remove("NSAIInput") == true, "remove input")
		assert(e:list("inputs").count == 0, "input removed")
		local missing = e:remove("NSAIInput")
		assert(type(missing) == "table" and missing.ok == false, "removing a missing pass refused")
		assert(e:set_resolution({x = 640, y = 360}) == true, "set_resolution")
		assert(e:set_opacity(0.25) == true, "set_opacity")
		local bad_op = e:set_opacity(2)
		assert(type(bad_op) == "table" and bad_op.ok == false, "opacity range refused")
		local info = e:info()
		assert(info.resolution.x == 640 and info.resolution.y == 360, "resolution reflected")
		assert(math.abs(info.opacity - 0.25) < 0.001, "opacity reflected")
		assert(info.transforms == 1 and info.outputs == 1, "counts reflected")
		local cam = e:set_camera("/Game/_BindingTests/NoSuchCamera")
		assert(type(cam) == "table" and cam.ok == false, "missing camera refused")
		local pt = composure_create_player_target()
		assert(type(pt) == "table" and pt.ok == false and pt.supported == false, "player target unsupported outside PIE")
		assert(composure_delete_element(name) == true, "cleanup")
	)lua")) return false;
	return true;
}

#endif
