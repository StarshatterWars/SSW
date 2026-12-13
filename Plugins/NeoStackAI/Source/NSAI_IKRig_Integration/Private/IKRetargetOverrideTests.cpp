#ifndef WITH_NSAI_IKRIG_INTEGRATION
#define WITH_NSAI_IKRIG_INTEGRATION 0
#endif
#if WITH_NSAI_IKRIG_INTEGRATION && WITH_DEV_AUTOMATION_TESTS
// Copyright 2026 Betide Studio. All Rights Reserved.
//
// NeoStack.IKRetarget.* native tests for retarget override sets. Self-seeding:
// every test builds a transient UIKRetargeter (RF_Transactional, /Temp package)
// through UIKRetargeterController and drives the override verbs through the
// same functions the Lua handle delegates to (IKRetargetOverridesBinding.h),
// so the controller path, refusal paths and Undo/Redo are covered without an
// asset on disk. Bodies that need FRetargetOverrideSet are gated to UE 5.8 and
// warn "Not exercised" elsewhere.

#include "IKRetargetOverridesBinding.h"
#include "IKRigExtensionBinding.h"
#include "Editor.h"
#include "Editor/Transactor.h"
#include "Misc/AutomationTest.h"
#include "Misc/EngineVersionComparison.h"
#include "Misc/ScopeExit.h"
#include "Retargeter/IKRetargeter.h"
#include "RetargetEditor/IKRetargeterController.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UnrealType.h"

#if !UE_VERSION_OLDER_THAN(5,8,0)
#include "Retargeter/IKRetargetOverrides.h"
#include "Retargeter/IKRetargetOps.h"
#define NSAI_IKRETARGET_TESTS_HAVE_OVERRIDE_SETS 1
#else
#define NSAI_IKRETARGET_TESTS_HAVE_OVERRIDE_SETS 0
#endif

namespace
{
	struct FIKRetargetOverrideFixture
	{
		UPackage* Package = nullptr;
		TStrongObjectPtr<UIKRetargeter> Retargeter;
		UIKRetargeterController* Ctrl = nullptr;
		sol::state Lua;
		FLuaSessionData Session;

		bool Build(FAutomationTestBase& Test)
		{
			if (!GEditor || !GEditor->Trans)
			{
				Test.AddError(TEXT("Requires editor Undo buffer"));
				return false;
			}
			Package = CreatePackage(*FString::Printf(TEXT("/Temp/NeoStackIKRetarget_%s"),
				*FGuid::NewGuid().ToString(EGuidFormats::Digits)));
			Retargeter = TStrongObjectPtr<UIKRetargeter>(
				NewObject<UIKRetargeter>(Package, TEXT("Retargeter"), RF_Transactional));
			if (!Retargeter)
			{
				Test.AddError(TEXT("Could not create a transient UIKRetargeter"));
				return false;
			}
			Ctrl = UIKRetargeterController::GetController(Retargeter.Get());
			if (!Ctrl)
			{
				Test.AddError(TEXT("UIKRetargeterController::GetController returned null"));
				return false;
			}
			Lua.open_libraries(sol::lib::base, sol::lib::math, sol::lib::string, sol::lib::table);
			Package->SetDirtyFlag(false);
			return true;
		}

		void Cleanup()
		{
			// Drop the strong ref, purge the transactions that reference the fixture so a
			// later Undo cannot resurrect it, then release the /Temp package to the next GC.
			Retargeter.Reset();
			Ctrl = nullptr;
			if (GEditor && GEditor->Trans)
			{
				GEditor->Trans->Reset(FText::FromString(TEXT("NeoStack IKRetarget test")));
			}
			if (Package)
			{
				Package->SetDirtyFlag(false);
				Package->ClearFlags(RF_Standalone);
				Package->MarkAsGarbage();
				Package = nullptr;
			}
		}

		FString LastTrace() const
		{
			return Session.Trace.IsEmpty() ? FString(TEXT("<no trace>")) : Session.Trace.Last();
		}

#if NSAI_IKRETARGET_TESTS_HAVE_OVERRIDE_SETS
		/** Add an op by struct path and return its name (NAME_None on failure). */
		FName AddOp(const TCHAR* StructPath, const TCHAR* DesiredName)
		{
			const int32 Idx = Ctrl->AddRetargetOp(FString(StructPath));
			if (Idx < 0)
			{
				return NAME_None;
			}
			if (DesiredName)
			{
				Ctrl->SetOpName(FName(DesiredName), Idx);
			}
			return Ctrl->GetOpName(Idx);
		}

		sol::object AddSet(const TCHAR* Name, const TCHAR* Parent = nullptr)
		{
			sol::table P = Lua.create_table();
			P["name"] = TCHAR_TO_UTF8(Name);
			if (Parent)
			{
				P["parent"] = TCHAR_TO_UTF8(Parent);
			}
			return NSAIIKRetargetOverrides::AddOverrideSet(Ctrl, Retargeter.Get(), sol::optional<sol::table>(P), sol::state_view(Lua), Session);
		}

		sol::object Configure(const TCHAR* Set, const FName& Op, const TCHAR* Path, sol::object Value)
		{
			return NSAIIKRetargetOverrides::ConfigureOverride(
				Ctrl, Retargeter.Get(),
				sol::make_object(Lua, std::string(TCHAR_TO_UTF8(Set))),
				sol::optional<sol::object>(sol::make_object(Lua, std::string(TCHAR_TO_UTF8(*Op.ToString())))),
				sol::optional<sol::object>(sol::make_object(Lua, std::string(TCHAR_TO_UTF8(Path)))),
				sol::optional<sol::object>(Value),
				sol::state_view(Lua), Session);
		}

		/** Re-import a stored override string through the op's leaf property as a double. */
		bool ReadDoubleOverride(const TCHAR* Set, const FName& Op, const TCHAR* Path, double& OutValue)
		{
			FRetargetOpOverrides* OpOv = Ctrl->FindOpOverrides(FName(Set), Op);
			const FRetargetOpPropertyOverride* PO = OpOv ? OpOv->FindPropertyOverride(FString(Path)) : nullptr;
			const FIKRetargetOpBase* LiveOp = Ctrl->GetRetargetOpByName(Op);
			if (!PO || !LiveOp || !LiveOp->GetSettingsType())
			{
				return false;
			}
			TArray<FRetargetOpPropertyOverride::FPropertySegment> Segments;
			if (!FRetargetOpPropertyOverride::GetSegmentsFromProperyPath(FString(Path), LiveOp->GetSettingsType(), Segments))
			{
				return false;
			}
			FNumericProperty* Leaf = CastField<FNumericProperty>(FRetargetOpPropertyOverride::GetLeafProperty(Segments));
			if (!Leaf || !Leaf->IsFloatingPoint())
			{
				return false;
			}
			void* Temp = Leaf->AllocateAndInitializeValue();
			const bool bOk = Leaf->ImportText_Direct(*PO->GetValueString(), Temp, nullptr, PPF_None, nullptr) != nullptr;
			if (bOk)
			{
				OutValue = Leaf->GetFloatingPointPropertyValue(Temp);
			}
			Leaf->DestroyAndFreeValue(Temp);
			return bOk;
		}

		int32 NumOverrides(const TCHAR* Set, const FName& Op) const
		{
			const FRetargetOpOverrides* OpOv = Ctrl->FindOpOverrides(FName(Set), Op);
			return OpOv ? OpOv->GetNumPropertyOverrides() : 0;
		}
#endif
	};
}

// ============================================================================
// NeoStack.IKRetarget.OverrideSetUndo
// ============================================================================
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNeoStackIKRetargetOverrideSetUndoTest,
	"NeoStack.IKRetarget.OverrideSetUndo",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNeoStackIKRetargetOverrideSetUndoTest::RunTest(const FString&)
{
#if !NSAI_IKRETARGET_TESTS_HAVE_OVERRIDE_SETS
	AddWarning(TEXT("Not exercised: override sets need UE 5.8"));
	return true;
#else
	FIKRetargetOverrideFixture F;
	if (!F.Build(*this)) { return false; }
	ON_SCOPE_EXIT { F.Cleanup(); };

	const FName ScaleOp = F.AddOp(TEXT("/Script/IKRig.IKRetargetScaleSourceOp"), TEXT("Scale"));
	if (!TestFalse(TEXT("ScaleSource op added"), ScaleOp.IsNone())) { return false; }
	F.Package->SetDirtyFlag(false);

	// add("override_set", {name="Test"})
	sol::object Added = F.AddSet(TEXT("Test"));
	if (!TestTrue(TEXT("add(override_set) returns the unique name"), Added.is<std::string>()))
	{
		AddError(F.LastTrace());
		return false;
	}
	TestEqual(TEXT("engine kept the requested name"), FString(UTF8_TO_TCHAR(Added.as<std::string>().c_str())), FString(TEXT("Test")));
	TestNotNull(TEXT("set exists on the asset"), F.Ctrl->FindOverrideSet(TEXT("Test")));
	TestTrue(TEXT("add dirties the package"), F.Package->IsDirty());

	// configure_override("Test", "Scale", "SourceScaleFactor", 2.0)
	sol::object Result = F.Configure(TEXT("Test"), ScaleOp, TEXT("SourceScaleFactor"), sol::make_object(F.Lua, 2.0));
	if (!TestTrue(TEXT("configure_override returns a table"), Result.is<sol::table>()))
	{
		AddError(F.LastTrace());
		return false;
	}
	{
		sol::table R = Result.as<sol::table>();
		TestEqual(TEXT("result echoes the property path"), FString(UTF8_TO_TCHAR(R.get_or<std::string>("property", "").c_str())), FString(TEXT("SourceScaleFactor")));
		sol::object V = R["value"];
		TestTrue(TEXT("result value is numeric"), V.is<double>());
		if (V.is<double>()) { TestEqual(TEXT("result value is 2.0"), V.as<double>(), 2.0); }
		TestFalse(TEXT("value_string populated"), R.get_or<std::string>("value_string", "").empty());
	}
	double Stored = 0.0;
	TestTrue(TEXT("stored value string re-imports"), F.ReadDoubleOverride(TEXT("Test"), ScaleOp, TEXT("SourceScaleFactor"), Stored));
	TestEqual(TEXT("stored override value is 2.0"), Stored, 2.0);
	TestEqual(TEXT("exactly one override on the op"), F.NumOverrides(TEXT("Test"), ScaleOp), 1);

	// live op settings must be untouched (override is sparse, staged on a copy)
	if (const FIKRetargetOpBase* LiveOp = F.Ctrl->GetRetargetOpByName(ScaleOp))
	{
		if (const FDoubleProperty* Prop = CastField<FDoubleProperty>(FindFProperty<FProperty>(LiveOp->GetSettingsType(), TEXT("SourceScaleFactor"))))
		{
			const double Live = Prop->GetPropertyValue(Prop->ContainerPtrToValuePtr<void>(LiveOp->GetSettingsConst()));
			TestEqual(TEXT("live op setting stays at its default"), Live, 1.0);
		}
	}

	// Undo the override, then the set
	if (!TestTrue(TEXT("Undo configure_override"), GEditor->UndoTransaction())) { return false; }
	TestEqual(TEXT("Undo removes the property override"), F.NumOverrides(TEXT("Test"), ScaleOp), 0);
	TestNotNull(TEXT("set survives the first undo"), F.Ctrl->FindOverrideSet(TEXT("Test")));
	if (!TestTrue(TEXT("Undo add(override_set)"), GEditor->UndoTransaction())) { return false; }
	TestNull(TEXT("Undo removes the override set"), F.Ctrl->FindOverrideSet(TEXT("Test")));

	// Redo both
	if (!TestTrue(TEXT("Redo add(override_set)"), GEditor->RedoTransaction())) { return false; }
	TestNotNull(TEXT("Redo restores the override set"), F.Ctrl->FindOverrideSet(TEXT("Test")));
	if (!TestTrue(TEXT("Redo configure_override"), GEditor->RedoTransaction())) { return false; }
	Stored = 0.0;
	TestTrue(TEXT("Redo restores the override value string"), F.ReadDoubleOverride(TEXT("Test"), ScaleOp, TEXT("SourceScaleFactor"), Stored));
	TestEqual(TEXT("Redo restores 2.0"), Stored, 2.0);

	// remove_override then clear + duplicate + remove
	{
		sol::table P = F.Lua.create_table();
		P["set"] = "Test";
		P["op"] = TCHAR_TO_UTF8(*ScaleOp.ToString());
		P["property"] = "SourceScaleFactor";
		sol::object Removed = NSAIIKRetargetOverrides::RemoveOverride(F.Ctrl, F.Retargeter.Get(), P, sol::state_view(F.Lua), F.Session);
		TestTrue(TEXT("remove_override returns true"), Removed.is<bool>() && Removed.as<bool>());
		TestEqual(TEXT("remove_override drops the override (and the empty op entry)"), F.NumOverrides(TEXT("Test"), ScaleOp), 0);
	}
	sol::object Dup = NSAIIKRetargetOverrides::DuplicateOverrideSet(F.Ctrl, F.Retargeter.Get(),
		sol::make_object(F.Lua, std::string("Test")), sol::state_view(F.Lua), F.Session);
	TestTrue(TEXT("duplicate_override_set returns a new name"), Dup.is<std::string>());
	if (Dup.is<std::string>())
	{
		const FName DupName(UTF8_TO_TCHAR(Dup.as<std::string>().c_str()));
		TestNotEqual(TEXT("duplicate has a distinct name"), DupName, FName(TEXT("Test")));
		TestNotNull(TEXT("duplicate exists"), F.Ctrl->FindOverrideSet(DupName));
	}
	TestEqual(TEXT("two sets after duplicate"), F.Ctrl->GetAllOverrideSets().Num(), 2);
	return true;
#endif
}

// ============================================================================
// NeoStack.IKRetarget.OverrideRefusals
// ============================================================================
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNeoStackIKRetargetOverrideRefusalsTest,
	"NeoStack.IKRetarget.OverrideRefusals",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNeoStackIKRetargetOverrideRefusalsTest::RunTest(const FString&)
{
#if !NSAI_IKRETARGET_TESTS_HAVE_OVERRIDE_SETS
	AddWarning(TEXT("Not exercised: override sets need UE 5.8"));
	return true;
#else
	FIKRetargetOverrideFixture F;
	if (!F.Build(*this)) { return false; }
	ON_SCOPE_EXIT { F.Cleanup(); };

	const FName ScaleOp = F.AddOp(TEXT("/Script/IKRig.IKRetargetScaleSourceOp"), TEXT("Scale"));
	const FName FKOp = F.AddOp(TEXT("/Script/IKRig.IKRetargetFKChainsOp"), TEXT("FK"));
	if (!TestFalse(TEXT("ScaleSource op added"), ScaleOp.IsNone())) { return false; }
	if (!TestFalse(TEXT("FKChains op added"), FKOp.IsNone())) { return false; }
	sol::object Added = F.AddSet(TEXT("Test"));
	if (!TestTrue(TEXT("fixture set added"), Added.is<std::string>())) { AddError(F.LastTrace()); return false; }
	F.Package->SetDirtyFlag(false);

	auto ExpectRefusal = [&](const TCHAR* Label, sol::object Result, const TCHAR* ExpectedFragment)
	{
		TestTrue(FString(Label) + TEXT(" returns nil"), !Result.valid() || Result.is<sol::lua_nil_t>());
		TestTrue(FString(Label) + TEXT(" explains the refusal"), F.LastTrace().StartsWith(TEXT("[FAIL]")));
		if (ExpectedFragment)
		{
			TestTrue(FString(Label) + TEXT(" names the cause: ") + ExpectedFragment, F.LastTrace().Contains(ExpectedFragment));
		}
	};

	ExpectRefusal(TEXT("unknown set"), F.Configure(TEXT("Nope"), ScaleOp, TEXT("SourceScaleFactor"), sol::make_object(F.Lua, 2.0)), TEXT("unknown override set"));
	ExpectRefusal(TEXT("unknown op"), F.Configure(TEXT("Test"), FName(TEXT("NoSuchOp")), TEXT("SourceScaleFactor"), sol::make_object(F.Lua, 2.0)), TEXT("unknown op"));
	ExpectRefusal(TEXT("bad path"), F.Configure(TEXT("Test"), ScaleOp, TEXT("Nope->X"), sol::make_object(F.Lua, 2.0)), TEXT("not overridable"));
	ExpectRefusal(TEXT("display name instead of C++ name"), F.Configure(TEXT("Test"), ScaleOp, TEXT("Source Scale Factor"), sol::make_object(F.Lua, 2.0)), TEXT("SourceScaleFactor"));
	ExpectRefusal(TEXT("array index out of range"), F.Configure(TEXT("Test"), FKOp, TEXT("ChainsToRetarget[7]->RotationAlpha"), sol::make_object(F.Lua, 0.5)), TEXT("not overridable"));
	ExpectRefusal(TEXT("NotOverrideable bone reference"), F.Configure(TEXT("Test"), ScaleOp, TEXT("ScalePivotBone"), sol::make_object(F.Lua, std::string("root"))), TEXT("not overridable"));
	ExpectRefusal(TEXT("table for a double"), F.Configure(TEXT("Test"), ScaleOp, TEXT("SourceScaleFactor"), sol::make_object(F.Lua, F.Lua.create_table())), TEXT("value rejected"));
	ExpectRefusal(TEXT("table for a bool"), F.Configure(TEXT("Test"), ScaleOp, TEXT("bProjectScalePivotToFloor"), sol::make_object(F.Lua, F.Lua.create_table())), TEXT("value rejected"));
	// A string for a numeric leaf must be refused before staging (the T3D importer would
	// otherwise coerce it to 0 / ClampMin 0.01).
	ExpectRefusal(TEXT("string for a double"), F.Configure(TEXT("Test"), ScaleOp, TEXT("SourceScaleFactor"), sol::make_object(F.Lua, std::string("not a number"))), TEXT("expected a number"));
	ExpectRefusal(TEXT("numeric string for a double"), F.Configure(TEXT("Test"), ScaleOp, TEXT("SourceScaleFactor"), sol::make_object(F.Lua, std::string("0.5"))), TEXT("expected a number"));
	ExpectRefusal(TEXT("boolean for a double"), F.Configure(TEXT("Test"), ScaleOp, TEXT("SourceScaleFactor"), sol::make_object(F.Lua, true)), TEXT("expected a number"));
	ExpectRefusal(TEXT("string for a bool"), F.Configure(TEXT("Test"), ScaleOp, TEXT("bProjectScalePivotToFloor"), sol::make_object(F.Lua, std::string("true"))), TEXT("expected a boolean"));
	ExpectRefusal(TEXT("number for a bool"), F.Configure(TEXT("Test"), ScaleOp, TEXT("bProjectScalePivotToFloor"), sol::make_object(F.Lua, 1.0)), TEXT("expected a boolean"));
	ExpectRefusal(TEXT("number for an enum"), F.Configure(TEXT("Test"), ScaleOp, TEXT("ScalePivot"), sol::make_object(F.Lua, 1.0)), TEXT("expected an enum name"));
	ExpectRefusal(TEXT("unknown enum name"), F.Configure(TEXT("Test"), ScaleOp, TEXT("ScalePivot"), sol::make_object(F.Lua, std::string("NotAPivot"))), TEXT("value rejected"));
	ExpectRefusal(TEXT("missing value"), F.Configure(TEXT("Test"), ScaleOp, TEXT("SourceScaleFactor"), sol::object(sol::lua_nil)), TEXT("'value' required"));

	TestEqual(TEXT("no override was recorded on the scale op"), F.NumOverrides(TEXT("Test"), ScaleOp), 0);
	TestEqual(TEXT("no override was recorded on the FK op"), F.NumOverrides(TEXT("Test"), FKOp), 0);
	TestFalse(TEXT("refusals leave the package clean"), F.Package->IsDirty());

	// Structural refusals on the set verbs
	{
		sol::table P = F.Lua.create_table();
		P["name"] = "Child";
		P["parent"] = "DoesNotExist";
		ExpectRefusal(TEXT("add with unknown parent"),
			NSAIIKRetargetOverrides::AddOverrideSet(F.Ctrl, F.Retargeter.Get(), sol::optional<sol::table>(P), sol::state_view(F.Lua), F.Session),
			TEXT("unknown parent"));
		TestEqual(TEXT("unknown parent adds nothing"), F.Ctrl->GetAllOverrideSets().Num(), 1);
	}
	{
		sol::table P = F.Lua.create_table();
		P["name"] = "Test";
		P["active_by_default"] = "yes";
		ExpectRefusal(TEXT("configure(override_set) with a string for a bool"),
			NSAIIKRetargetOverrides::ConfigureOverrideSet(F.Ctrl, F.Retargeter.Get(), P, sol::state_view(F.Lua), F.Session),
			TEXT("must be a boolean"));
	}
	{
		sol::table P = F.Lua.create_table();
		P["name"] = "Test";
		P["parent"] = "Test";
		ExpectRefusal(TEXT("configure(override_set) self parent"),
			NSAIIKRetargetOverrides::ConfigureOverrideSet(F.Ctrl, F.Retargeter.Get(), P, sol::state_view(F.Lua), F.Session),
			TEXT("own parent"));
	}
	ExpectRefusal(TEXT("remove unknown set"),
		NSAIIKRetargetOverrides::RemoveOverrideSet(F.Ctrl, F.Retargeter.Get(),
			sol::optional<sol::object>(sol::make_object(F.Lua, std::string("Ghost"))), sol::state_view(F.Lua), F.Session),
		TEXT("unknown override set"));
	{
		sol::table P = F.Lua.create_table();
		P["set"] = "Test";
		P["op"] = TCHAR_TO_UTF8(*ScaleOp.ToString());
		P["property"] = "SourceScaleFactor";
		ExpectRefusal(TEXT("remove_override with nothing recorded"),
			NSAIIKRetargetOverrides::RemoveOverride(F.Ctrl, F.Retargeter.Get(), P, sol::state_view(F.Lua), F.Session),
			TEXT("no overrides"));
	}
	TestFalse(TEXT("structural refusals leave the package clean"), F.Package->IsDirty());

	// The discovery verb lists the exact paths the editor allows on the scale op.
	sol::object Listed = NSAIIKRetargetOverrides::ListOverridableProperties(F.Ctrl,
		sol::optional<std::string>(std::string(TCHAR_TO_UTF8(*ScaleOp.ToString()))), sol::state_view(F.Lua), F.Session);
	if (TestTrue(TEXT("overridable_properties returns a table"), Listed.is<sol::table>()))
	{
		sol::table Rows = Listed.as<sol::table>();
		bool bSawScale = false, bSawPivotBone = false;
		for (auto& KV : Rows)
		{
			if (!KV.second.is<sol::table>()) { continue; }
			const FString Path = UTF8_TO_TCHAR(KV.second.as<sol::table>().get_or<std::string>("path", "").c_str());
			bSawScale |= Path == TEXT("SourceScaleFactor");
			bSawPivotBone |= Path == TEXT("ScalePivotBone");
		}
		TestTrue(TEXT("SourceScaleFactor is overridable"), bSawScale);
		TestFalse(TEXT("NotOverrideable ScalePivotBone is hidden"), bSawPivotBone);
	}
	return true;
#endif
}

// ============================================================================
// NeoStack.IKRetarget.OverrideSetHierarchy
// ============================================================================
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNeoStackIKRetargetOverrideSetHierarchyTest,
	"NeoStack.IKRetarget.OverrideSetHierarchy",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNeoStackIKRetargetOverrideSetHierarchyTest::RunTest(const FString&)
{
#if !NSAI_IKRETARGET_TESTS_HAVE_OVERRIDE_SETS
	AddWarning(TEXT("Not exercised: override sets need UE 5.8"));
	return true;
#else
	FIKRetargetOverrideFixture F;
	if (!F.Build(*this)) { return false; }
	ON_SCOPE_EXIT { F.Cleanup(); };

	if (!TestTrue(TEXT("add Parent"), F.AddSet(TEXT("Parent")).is<std::string>())) { AddError(F.LastTrace()); return false; }
	if (!TestTrue(TEXT("add Child under Parent"), F.AddSet(TEXT("Child"), TEXT("Parent")).is<std::string>())) { AddError(F.LastTrace()); return false; }
	if (!TestTrue(TEXT("add Grandchild under Child"), F.AddSet(TEXT("Grandchild"), TEXT("Child")).is<std::string>())) { AddError(F.LastTrace()); return false; }
	TestEqual(TEXT("Child parent is Parent"), F.Ctrl->GetParentOverrideSet(TEXT("Child")), FName(TEXT("Parent")));

	// Rename cascades to children (engine behaviour, IKRetargeterController.cpp:1668-1674)
	{
		sol::table P = F.Lua.create_table();
		P["name"] = "Parent";
		P["new_name"] = "Base";
		P["active_by_default"] = true;
		sol::object R = NSAIIKRetargetOverrides::ConfigureOverrideSet(F.Ctrl, F.Retargeter.Get(), P, sol::state_view(F.Lua), F.Session);
		if (!TestTrue(TEXT("configure(override_set) rename returns a table"), R.is<sol::table>())) { AddError(F.LastTrace()); return false; }
		TestEqual(TEXT("renamed to Base"), FString(UTF8_TO_TCHAR(R.as<sol::table>().get_or<std::string>("name", "").c_str())), FString(TEXT("Base")));
		TestTrue(TEXT("active_by_default applied"), F.Ctrl->GetOverrideSetActiveByDefault(TEXT("Base")));
	}
	TestNull(TEXT("old name gone"), F.Ctrl->FindOverrideSet(TEXT("Parent")));
	TestEqual(TEXT("rename cascades to Child"), F.Ctrl->GetParentOverrideSet(TEXT("Child")), FName(TEXT("Base")));
	TestEqual(TEXT("active sets to apply include Base"), F.Retargeter->GetOverrideSetsToApply().Num(), 1);

	// list("override_sets") reflects the hierarchy
	sol::object Listed = NSAIIKRetargetOverrides::ListOverrideSets(F.Ctrl, F.Retargeter.Get(), sol::optional<std::string>(), sol::state_view(F.Lua), F.Session);
	if (TestTrue(TEXT("list returns a table"), Listed.is<sol::table>()))
	{
		sol::table Rows = Listed.as<sol::table>();
		int32 Count = 0;
		bool bBaseHasChild = false;
		for (auto& KV : Rows)
		{
			if (!KV.second.is<sol::table>()) { continue; }
			++Count;
			sol::table Row = KV.second.as<sol::table>();
			if (Row.get_or<std::string>("name", "") == "Base")
			{
				sol::object Children = Row["children"];
				if (Children.is<sol::table>())
				{
					for (auto& C : Children.as<sol::table>())
					{
						bBaseHasChild |= C.second.is<std::string>() && C.second.as<std::string>() == "Child";
					}
				}
			}
		}
		TestEqual(TEXT("three sets listed"), Count, 3);
		TestTrue(TEXT("Base lists Child as a direct child"), bBaseHasChild);
	}

	// Re-parent Grandchild to the root and back
	{
		sol::table P = F.Lua.create_table();
		P["name"] = "Grandchild";
		P["parent"] = "";
		sol::object R = NSAIIKRetargetOverrides::ConfigureOverrideSet(F.Ctrl, F.Retargeter.Get(), P, sol::state_view(F.Lua), F.Session);
		TestTrue(TEXT("clear parent"), R.is<sol::table>());
		TestTrue(TEXT("Grandchild is a root set"), F.Ctrl->GetParentOverrideSet(TEXT("Grandchild")).IsNone());
		P["parent"] = "Child";
		R = NSAIIKRetargetOverrides::ConfigureOverrideSet(F.Ctrl, F.Retargeter.Get(), P, sol::state_view(F.Lua), F.Session);
		TestTrue(TEXT("re-parent under Child"), R.is<sol::table>());
		TestEqual(TEXT("Grandchild parent is Child"), F.Ctrl->GetParentOverrideSet(TEXT("Grandchild")), FName(TEXT("Child")));
	}

	// Removing the middle set re-parents its direct children to its parent (binding policy)
	sol::object Removed = NSAIIKRetargetOverrides::RemoveOverrideSet(F.Ctrl, F.Retargeter.Get(),
		sol::optional<sol::object>(sol::make_object(F.Lua, std::string("Child"))), sol::state_view(F.Lua), F.Session);
	TestTrue(TEXT("remove Child"), Removed.is<bool>() && Removed.as<bool>());
	TestNull(TEXT("Child gone"), F.Ctrl->FindOverrideSet(TEXT("Child")));
	TestEqual(TEXT("Grandchild re-parented to Base"), F.Ctrl->GetParentOverrideSet(TEXT("Grandchild")), FName(TEXT("Base")));
	TestEqual(TEXT("two sets remain"), F.Ctrl->GetAllOverrideSets().Num(), 2);

	// Undo the removal restores Child and the original parent link
	if (TestTrue(TEXT("Undo remove"), GEditor->UndoTransaction()))
	{
		TestNotNull(TEXT("Undo restores Child"), F.Ctrl->FindOverrideSet(TEXT("Child")));
		TestEqual(TEXT("Undo restores Grandchild parent"), F.Ctrl->GetParentOverrideSet(TEXT("Grandchild")), FName(TEXT("Child")));
	}
	return true;
#endif
}

// ============================================================================
// NeoStack.IKRetarget.BatchGate
// ============================================================================
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNeoStackIKRetargetBatchGateTest,
	"NeoStack.IKRetarget.BatchGate",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNeoStackIKRetargetBatchGateTest::RunTest(const FString&)
{
	FIKRetargetOverrideFixture F;
	if (!F.Build(*this)) { return false; }
	ON_SCOPE_EXIT { F.Cleanup(); };

	FString Error;
	TestTrue(TEXT("empty override list is always accepted"),
		NSAIIKRetargetOverrides::ValidateOverrideSetNames(F.Ctrl, TArray<FName>(), Error));

	TArray<FName> Unknown;
	Unknown.Add(TEXT("DoesNotExist"));
	Error.Reset();
	TestFalse(TEXT("unknown override set is refused"), NSAIIKRetargetOverrides::ValidateOverrideSetNames(F.Ctrl, Unknown, Error));
#if NSAI_IKRETARGET_TESTS_HAVE_OVERRIDE_SETS
	TestTrue(TEXT("5.8 refusal names the unknown set"), Error.Contains(TEXT("DoesNotExist")) && Error.Contains(TEXT("unknown_override_set")));
	if (TestTrue(TEXT("add Slow"), F.AddSet(TEXT("Slow")).is<std::string>()))
	{
		TArray<FName> Known;
		Known.Add(TEXT("Slow"));
		Error.Reset();
		TestTrue(TEXT("known override set passes the gate"), NSAIIKRetargetOverrides::ValidateOverrideSetNames(F.Ctrl, Known, Error));
	}
	TestTrue(TEXT("info reports support"), NSAIIKRetargetOverrides::IsSupported());
	AddWarning(TEXT("Not exercised here: the 5.8 RunBatchRetarget path is covered by the Lua binding tests."));
#else
	TestTrue(TEXT("pre-5.8 refusal is the structured unsupported error"),
		Error.Contains(TEXT("unsupported_engine_version")) && Error.Contains(TEXT("5.8")));
	TestFalse(TEXT("info reports no support"), NSAIIKRetargetOverrides::IsSupported());
	// The handle verbs must still exist and refuse with the same structured reason.
	sol::table Handle = F.Lua.create_table();
	NSAIIKRetargetOverrides::BindIKRetargetOverrideVerbs(Handle, F.Ctrl, F.Retargeter.Get(), F.Session);
	sol::protected_function Fn = Handle["configure_override"];
	TestTrue(TEXT("configure_override is bound on pre-5.8 engines"), Fn.valid());
	if (Fn.valid())
	{
		sol::protected_function_result R = Fn(Handle, "Slow", "Scale", "SourceScaleFactor", 0.5);
		TestTrue(TEXT("pre-5.8 configure_override returns nil"), R.valid() && (R.get<sol::object>().is<sol::lua_nil_t>() || !R.get<sol::object>().valid()));
		TestTrue(TEXT("pre-5.8 configure_override logs the structured reason"), F.LastTrace().Contains(TEXT("unsupported_engine_version")));
	}
#endif
	return true;
}

#endif // WITH_NSAI_IKRIG_INTEGRATION && WITH_DEV_AUTOMATION_TESTS
