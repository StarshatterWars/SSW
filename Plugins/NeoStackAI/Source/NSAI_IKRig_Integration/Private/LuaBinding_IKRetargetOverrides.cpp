#ifndef WITH_NSAI_IKRIG_INTEGRATION
#define WITH_NSAI_IKRIG_INTEGRATION 0
#endif
#if WITH_NSAI_IKRIG_INTEGRATION
// Copyright 2026 Betide Studio. All Rights Reserved.
//
// IK Retargeter override sets (UE 5.8+).
//
// An override set is a named, optionally hierarchical, sparse collection of
// "op name -> property path -> serialized value" entries stored on the
// UIKRetargeter asset (FRetargetOverrideSet, IKRig/Public/Retargeter/
// IKRetargetOverrides.h:220). At runtime FAnimNode_RetargetPoseFromMesh applies
// the sets named in OverrideSetsToApply, and batch retargeting applies
// FIKRetargetBatchOperationInputs::InOverrideSetNames. Every mutation here goes
// through UIKRetargeterController (IKRigEditor/Public/RetargetEditor/
// IKRetargeterController.h:470-627) so the engine owns unique naming, display
// ordering, parent cascades and PostEditOverrideSets (which is private).
//
// Validate before mutate: the property path is checked against the op's own
// FIKRetargetOpBase::GetOverrideableProperties tree (the exact set the editor
// UI exposes), the Lua value is applied to a staged FStructOnScope copy of the
// op settings, and only then does the controller add/update the override. The
// binding opens one outer FScopedTransaction per verb; the controller's nested
// transactions are fine, Cancel is never called.

#include "IKRetargetOverridesBinding.h"
#include "IKRigExtensionBinding.h"
#include "Lua/LuaStr.h"
#include "Lua/LuaPropertyTable.h"
#include "Misc/EngineVersionComparison.h"
#include "Retargeter/IKRetargeter.h"
#include "RetargetEditor/IKRetargeterController.h"
#include "ScopedTransaction.h"
#include "UObject/Package.h"
#include "UObject/UnrealType.h"

#if !UE_VERSION_OLDER_THAN(5,8,0)
#define NSAI_IKRETARGET_HAS_OVERRIDE_SETS 1
#else
#define NSAI_IKRETARGET_HAS_OVERRIDE_SETS 0
#endif

#if NSAI_IKRETARGET_HAS_OVERRIDE_SETS
#include "Retargeter/IKRetargetOverrides.h"
#include "Retargeter/IKRetargetOps.h"
#include "UObject/StructOnScope.h"
#endif

namespace NSAIIKRetargetOverrides
{

// ============================================================================
// Version-independent surface
// ============================================================================

bool IsSupported()
{
	return NSAI_IKRETARGET_HAS_OVERRIDE_SETS != 0;
}

FString UnsupportedReason(const TCHAR* Verb)
{
	return FString::Printf(
		TEXT("[FAIL] %s -> IK Retarget override sets require UE 5.8 (FRetargetOverrideSet / UIKRetargeterController::AddNewRetargetOverrideSet); this editor is %d.%d [error_code=unsupported_engine_version, min_version=5.8]"),
		Verb ? Verb : TEXT("override verb"), ENGINE_MAJOR_VERSION, ENGINE_MINOR_VERSION);
}

const char* GetHelpText()
{
	return
		"Override sets (UE 5.8+): sparse, named, hierarchical property overrides applied on top of the op\n"
		"stack at runtime (RetargetPoseFromMesh anim node) or by run_batch_retarget({override_sets={..}}).\n"
		"  add(\"override_set\", {name=\"Slow\", parent=\"Base\"?, active_by_default=false?}) -> unique name\n"
		"  remove(\"override_set\", \"Slow\")            -> true (direct children are re-parented to its parent)\n"
		"  list(\"override_sets\")                        -> {{name, parent, active_by_default, display_order,\n"
		"                                                  children={..}, num_overrides, ops={{op, settings_struct,\n"
		"                                                  overrides={{path, value, value_string, bound_variable,\n"
		"                                                  bound_curve, valid}}}}}}\n"
		"  list(\"override_sets\", \"Slow\")               -> single entry (nil when unknown)\n"
		"  list(\"overridable_properties\", \"Scale\")     -> {{path, display, group, type}} exact '->'/'[i]' paths\n"
		"  configure(\"override_set\", {name=\"Slow\", new_name=?, parent=?|\"\", active_by_default=?})\n"
		"  configure_override({set=\"Slow\", op=\"Scale\", property=\"SourceScaleFactor\", value=0.5})\n"
		"  configure_override(\"Slow\", \"Scale\", \"SourceScaleFactor\", 0.5)   -- positional form\n"
		"  configure_override({set=.., op=.., all_edited=true})   -- snapshot every non-default op property\n"
		"  remove_override({set=.., op=.., property=?})   -- one path, or every override of the op\n"
		"  remove(\"override\", {set=.., op=.., property=?}) -- alias of remove_override\n"
		"  clear_override_set(\"Slow\") / duplicate_override_set(\"Slow\") -> true / new unique name\n"
		"  Paths use C++ property names joined by '->' with '[i]' for array elements, e.g.\n"
		"  \"ChainsToRetarget[0]->RotationAlpha\"; discover them with list(\"overridable_properties\", op).\n"
		"  Values: numbers, booleans, enum names, strings, {x=,y=,z=} vectors, {p=,y=,r=} rotators.\n";
}

// ============================================================================
// UE 5.8+ implementation
// ============================================================================
#if NSAI_IKRETARGET_HAS_OVERRIDE_SETS

namespace
{
	struct FOverridableEntry
	{
		FString Path;
		FString Display;
		FString Group;
	};

	FString JoinNames(const TArray<FName>& Names)
	{
		TArray<FString> Strings;
		for (const FName& Name : Names)
		{
			Strings.Add(Name.ToString());
		}
		return Strings.IsEmpty() ? FString(TEXT("<none>")) : FString::Join(Strings, TEXT(", "));
	}

	/** Override set names sorted by (DisplayOrder, name) so listings are stable. */
	TArray<FName> SortedSetNames(UIKRetargeterController* Ctrl)
	{
		TArray<FName> Names;
		const TMap<FName, FRetargetOverrideSet>& Sets = Ctrl->GetAllOverrideSets();
		for (const TTuple<FName, FRetargetOverrideSet>& Entry : Sets)
		{
			Names.Add(Entry.Key);
		}
		Names.Sort([&Sets](const FName& A, const FName& B)
		{
			const FRetargetOverrideSet* SetA = Sets.Find(A);
			const FRetargetOverrideSet* SetB = Sets.Find(B);
			const int32 OrderA = SetA ? SetA->DisplayOrder : 0;
			const int32 OrderB = SetB ? SetB->DisplayOrder : 0;
			if (OrderA != OrderB)
			{
				return OrderA < OrderB;
			}
			return A.LexicalLess(B);
		});
		return Names;
	}

	FString OpNamesList(UIKRetargeterController* Ctrl)
	{
		TArray<FName> Names;
		const int32 Count = Ctrl->GetNumRetargetOps();
		for (int32 Idx = 0; Idx < Count; ++Idx)
		{
			Names.Add(Ctrl->GetOpName(Idx));
		}
		return JoinNames(Names);
	}

	FName ToName(const FString& Str)
	{
		return Str.IsEmpty() ? NAME_None : FName(*Str);
	}

	/** Read a string key; returns false when the key is present with a non-string value. */
	bool ReadStringKey(const sol::table& T, const char* Key, FString& Out, bool& bPresent)
	{
		sol::object O = T.get<sol::object>(Key);
		bPresent = O.valid() && !O.is<sol::lua_nil_t>();
		if (!bPresent)
		{
			return true;
		}
		if (!O.is<std::string>())
		{
			return false;
		}
		Out = NeoLuaStr::ToFString(O.as<std::string>());
		return true;
	}

	bool ReadBoolKey(const sol::table& T, const char* Key, bool& Out, bool& bPresent)
	{
		sol::object O = T.get<sol::object>(Key);
		bPresent = O.valid() && !O.is<sol::lua_nil_t>();
		if (!bPresent)
		{
			return true;
		}
		if (!O.is<bool>())
		{
			return false;
		}
		Out = O.as<bool>();
		return true;
	}

	sol::object MakeString(sol::state_view Lv, const FString& Str)
	{
		return sol::make_object(Lv, std::string(TCHAR_TO_UTF8(*Str)));
	}

	void FlattenOverridableNode(const TSharedPtr<FRetargetPropertyOverrideNode>& Node,
		const FString& GroupPrefix, TArray<FOverridableEntry>& Out)
	{
		if (!Node.IsValid())
		{
			return;
		}
		for (const FRetargetPropertyOverrideNode::FRetargetPropertyOverrideEntry& Leaf : Node->LeafProperties)
		{
			Out.Add({ Leaf.PropertyPath, Leaf.DisplayName.ToString(), GroupPrefix });
		}
		for (const TTuple<FName, TSharedPtr<FRetargetPropertyOverrideNode>>& Sub : Node->SubNodes)
		{
			const FString Group = GroupPrefix.IsEmpty()
				? Sub.Key.ToString()
				: GroupPrefix + TEXT("/") + Sub.Key.ToString();
			FlattenOverridableNode(Sub.Value, Group, Out);
		}
	}

	/** The exact set of property paths the retarget editor lets a user override on this op
	 *  (BlueprintVisible, not BlueprintReadOnly, not meta NotOverrideable, not Category Debug,
	 *  arrays expanded to existing elements). IKRetargetOverrides.cpp:56-231. */
	TArray<FOverridableEntry> EnumerateOverridable(const FIKRetargetOpBase* Op)
	{
		TArray<FOverridableEntry> Out;
		if (!Op)
		{
			return Out;
		}
		TSharedPtr<FRetargetPropertyOverrideNode> Root;
		Op->GetOverrideableProperties(Root);
		FlattenOverridableNode(Root, FString(), Out);
		return Out;
	}

	const FOverridableEntry* FindOverridable(const TArray<FOverridableEntry>& Entries, const FString& Path)
	{
		return Entries.FindByPredicate([&Path](const FOverridableEntry& E) { return E.Path == Path; });
	}

	/** Closest overridable paths for an unknown path: entries whose leaf name matches the
	 *  requested leaf (case-insensitive), else the whole list when it is short. */
	FString SuggestPaths(const TArray<FOverridableEntry>& Entries, const FString& Path)
	{
		FString Leaf = Path;
		int32 ArrowIdx = INDEX_NONE;
		if (Path.FindLastChar(TEXT('>'), ArrowIdx))
		{
			Leaf = Path.Mid(ArrowIdx + 1);
		}
		TArray<FString> Hits;
		for (const FOverridableEntry& E : Entries)
		{
			if (E.Path.Contains(Leaf, ESearchCase::IgnoreCase) || E.Display.Contains(Leaf, ESearchCase::IgnoreCase))
			{
				Hits.Add(E.Path);
			}
		}
		if (Hits.IsEmpty())
		{
			const int32 Max = FMath::Min(Entries.Num(), 12);
			for (int32 I = 0; I < Max; ++I)
			{
				Hits.Add(Entries[I].Path);
			}
			if (Entries.Num() > Max)
			{
				Hits.Add(FString::Printf(TEXT("... %d more, see list(\"overridable_properties\", op)"), Entries.Num() - Max));
			}
		}
		return Hits.IsEmpty() ? FString(TEXT("<none>")) : FString::Join(Hits, TEXT(", "));
	}

	bool PathEndsWithArrayIndex(const FString& Path)
	{
		return Path.EndsWith(TEXT("]"));
	}

	/** Resolve the leaf FProperty of a path on SettingsType without touching any instance.
	 *  Uses the engine's exported segment API (IKRetargetOverrides.h:111-123). */
	FProperty* ResolveLeafType(const UScriptStruct* SettingsType, const FString& Path)
	{
		if (!SettingsType || Path.IsEmpty())
		{
			return nullptr;
		}
		TArray<FRetargetOpPropertyOverride::FPropertySegment> Segments;
		if (!FRetargetOpPropertyOverride::GetSegmentsFromProperyPath(Path, SettingsType, Segments))
		{
			return nullptr;
		}
		return FRetargetOpPropertyOverride::GetLeafProperty(Segments);
	}

	/** Resolve a validated path inside struct memory of SettingsType. Array indices are never
	 *  resized, so an out-of-range element yields nullptr instead of growing the copy. */
	bool ResolveLeaf(const UScriptStruct* SettingsType, uint8* Data, const FString& Path,
		FProperty*& OutLeaf, uint8*& OutValuePtr)
	{
		OutLeaf = nullptr;
		OutValuePtr = nullptr;
		TArray<FRetargetOpPropertyOverride::FPropertySegment> Segments;
		if (!FRetargetOpPropertyOverride::GetSegmentsFromProperyPath(Path, SettingsType, Segments))
		{
			return false;
		}
		OutLeaf = FRetargetOpPropertyOverride::GetLeafProperty(Segments);
		OutValuePtr = FRetargetOpPropertyOverride::GetDataPointerFromPathSegments(Data, Segments, /*bResizeArrays=*/false);
		return OutLeaf != nullptr && OutValuePtr != nullptr;
	}

	/** Convert a leaf value to Lua: numbers, booleans, enum names, strings, {x,y,z} structs. */
	sol::object LeafValueToSol(FProperty* Prop, const void* ValuePtr, sol::state_view Lv)
	{
		if (!Prop || !ValuePtr)
		{
			return sol::lua_nil;
		}
		if (const FBoolProperty* BoolProp = CastField<FBoolProperty>(Prop))
		{
			return sol::make_object(Lv, BoolProp->GetPropertyValue(ValuePtr));
		}
		if (const FEnumProperty* EnumProp = CastField<FEnumProperty>(Prop))
		{
			const int64 Raw = EnumProp->GetUnderlyingProperty()->GetSignedIntPropertyValue(ValuePtr);
			return MakeString(Lv, EnumProp->GetEnum() ? EnumProp->GetEnum()->GetNameStringByValue(Raw) : FString::FromInt(Raw));
		}
		if (const FByteProperty* ByteProp = CastField<FByteProperty>(Prop))
		{
			const int64 Raw = ByteProp->GetSignedIntPropertyValue(ValuePtr);
			if (ByteProp->Enum)
			{
				return MakeString(Lv, ByteProp->Enum->GetNameStringByValue(Raw));
			}
			return sol::make_object(Lv, static_cast<double>(Raw));
		}
		if (const FNumericProperty* NumProp = CastField<FNumericProperty>(Prop))
		{
			if (NumProp->IsFloatingPoint())
			{
				return sol::make_object(Lv, NumProp->GetFloatingPointPropertyValue(ValuePtr));
			}
			return sol::make_object(Lv, static_cast<double>(NumProp->GetSignedIntPropertyValue(ValuePtr)));
		}
		if (const FNameProperty* NameProp = CastField<FNameProperty>(Prop))
		{
			return MakeString(Lv, NameProp->GetPropertyValue(ValuePtr).ToString());
		}
		if (const FStrProperty* StrProp = CastField<FStrProperty>(Prop))
		{
			return MakeString(Lv, StrProp->GetPropertyValue(ValuePtr));
		}
		if (const FTextProperty* TextProp = CastField<FTextProperty>(Prop))
		{
			return MakeString(Lv, TextProp->GetPropertyValue(ValuePtr).ToString());
		}
		if (const FStructProperty* StructProp = CastField<FStructProperty>(Prop))
		{
			return NeoLuaProperty::ReadStructMemoryAsSol(StructProp->Struct, ValuePtr, Lv);
		}
		FString Exported;
		Prop->ExportTextItem_Direct(Exported, ValuePtr, nullptr, nullptr, PPF_None);
		return MakeString(Lv, Exported);
	}

	/** Re-import a stored override string through its leaf property and convert to Lua. */
	sol::object ImportOverrideValue(FProperty* Leaf, const FString& ValueString, sol::state_view Lv, bool& bOutValid)
	{
		bOutValid = false;
		if (!Leaf || ValueString.IsEmpty())
		{
			return sol::lua_nil;
		}
		void* Temp = Leaf->AllocateAndInitializeValue();
		const TCHAR* End = Leaf->ImportText_Direct(*ValueString, Temp, nullptr, PPF_None, nullptr);
		sol::object Result = sol::lua_nil;
		if (End != nullptr)
		{
			bOutValid = true;
			Result = LeafValueToSol(Leaf, Temp, Lv);
		}
		Leaf->DestroyAndFreeValue(Temp);
		return Result;
	}

	/** Effective leaf for a path (the array inner property when the path ends in "[i]"). */
	FProperty* EffectiveLeaf(FProperty* Leaf, const FString& Path)
	{
		if (FArrayProperty* ArrayProp = CastField<FArrayProperty>(Leaf))
		{
			if (PathEndsWithArrayIndex(Path))
			{
				return ArrayProp->Inner;
			}
		}
		return Leaf;
	}

	const TCHAR* DescribeLuaKind(sol::type Kind)
	{
		switch (Kind)
		{
		case sol::type::boolean:  return TEXT("boolean");
		case sol::type::number:   return TEXT("number");
		case sol::type::string:   return TEXT("string");
		case sol::type::table:    return TEXT("table");
		case sol::type::function: return TEXT("function");
		case sol::type::userdata: return TEXT("userdata");
		case sol::type::lua_nil:  return TEXT("nil");
		default:                  return TEXT("value");
		}
	}

	/** Contract type gate, run before the value is staged (validate before mutate).
	 *  Lua numbers for numeric leaves, booleans for bools, enum names (strings) for
	 *  enums, strings for FString/FName/FText, {x=,y=,z=}-style tables for structs.
	 *  Without this gate the shared NeoLuaProperty::FStagedPropertyValue::Apply routes a
	 *  Lua string for a numeric leaf through the T3D importer (LuaPropertyTable.cpp:1048-1076),
	 *  which parses "not a number" as 0 and ClampMin then turns it into 0.01 instead of refusing.
	 *  Other leaf kinds (arrays, objects, delegates) defer to the shared staging rules. */
	bool CheckLuaValueKind(const FProperty* Leaf, const sol::object& Value, FString& OutError)
	{
		if (!Leaf)
		{
			return true;
		}
		const sol::type Kind = Value.get_type();
		auto Fail = [&](const TCHAR* Expected) -> bool
		{
			OutError = FString::Printf(TEXT("expected %s for '%s' (%s), got Lua %s"),
				Expected, *Leaf->GetName(), *Leaf->GetCPPType(), DescribeLuaKind(Kind));
			return false;
		};
		if (CastField<FBoolProperty>(Leaf))
		{
			return Kind == sol::type::boolean ? true : Fail(TEXT("a boolean"));
		}
		if (CastField<FEnumProperty>(Leaf))
		{
			return Kind == sol::type::string ? true : Fail(TEXT("an enum name (string)"));
		}
		if (const FByteProperty* ByteProp = CastField<FByteProperty>(Leaf))
		{
			if (ByteProp->Enum)
			{
				return Kind == sol::type::string ? true : Fail(TEXT("an enum name (string)"));
			}
			return Kind == sol::type::number ? true : Fail(TEXT("a number"));
		}
		if (CastField<FNumericProperty>(Leaf))
		{
			return Kind == sol::type::number ? true : Fail(TEXT("a number"));
		}
		if (CastField<FStrProperty>(Leaf) || CastField<FNameProperty>(Leaf) || CastField<FTextProperty>(Leaf))
		{
			return Kind == sol::type::string ? true : Fail(TEXT("a string"));
		}
		if (CastField<FStructProperty>(Leaf))
		{
			return Kind == sol::type::table ? true : Fail(TEXT("a table such as {x=,y=,z=} or {p=,y=,r=}"));
		}
		return true;
	}

	sol::table BuildSetEntry(UIKRetargeterController* Ctrl, const FName& SetName,
		const FRetargetOverrideSet& Set, sol::state_view Lv)
	{
		sol::table E = Lv.create_table();
		E["name"] = TCHAR_TO_UTF8(*SetName.ToString());
		E["parent"] = TCHAR_TO_UTF8(*Set.ParentName.ToString());
		E["has_parent"] = !Set.ParentName.IsNone();
		E["active_by_default"] = Set.bActiveByDefault;
		E["display_order"] = Set.DisplayOrder;

		sol::table Children = Lv.create_table();
		int32 ChildIdx = 0;
		for (const FName& Child : Ctrl->GetDirectChildrenOverrideSets(SetName))
		{
			Children[++ChildIdx] = TCHAR_TO_UTF8(*Child.ToString());
		}
		E["children"] = Children;

		int32 NumOverrides = 0;
		sol::table Ops = Lv.create_table();
		int32 OpIdx = 0;
		for (const FRetargetOpOverrides& OpOv : Set.OpOverrides)
		{
			sol::table OpEntry = Lv.create_table();
			OpEntry["op"] = TCHAR_TO_UTF8(*OpOv.OpName.ToString());
			const FIKRetargetOpBase* LiveOp = Ctrl->GetRetargetOpByName(OpOv.OpName);
			const UScriptStruct* SettingsType = OpOv.ScriptStruct
				? OpOv.ScriptStruct.Get()
				: (LiveOp ? LiveOp->GetSettingsType() : nullptr);
			OpEntry["settings_struct"] = SettingsType ? TCHAR_TO_UTF8(*SettingsType->GetName()) : "";
			OpEntry["op_in_stack"] = LiveOp != nullptr;
			const TArray<FOverridableEntry> Overridable = EnumerateOverridable(LiveOp);

			sol::table Overrides = Lv.create_table();
			int32 OvIdx = 0;
			for (const FRetargetOpPropertyOverride& PO : OpOv.PropertyOverrides)
			{
				sol::table OvEntry = Lv.create_table();
				const FString& Path = PO.GetPropertyPath();
				OvEntry["path"] = TCHAR_TO_UTF8(*Path);
				OvEntry["value_string"] = TCHAR_TO_UTF8(*PO.GetValueString());
				OvEntry["bound_variable"] = TCHAR_TO_UTF8(*PO.GetBoundVariableName().ToString());
				OvEntry["bound_curve"] = TCHAR_TO_UTF8(*PO.GetBoundCurveName().ToString());

				bool bValid = false;
				FString Reason;
				if (!LiveOp)
				{
					Reason = TEXT("op not in stack");
				}
				else if (!FindOverridable(Overridable, Path))
				{
					Reason = TEXT("property path no longer overridable on this op");
				}
				else if (FProperty* Leaf = ResolveLeafType(SettingsType, Path))
				{
					// Value conversion happens on a temporary allocated by the leaf property,
					// never on live op memory.
					OvEntry["value"] = ImportOverrideValue(EffectiveLeaf(Leaf, Path), PO.GetValueString(), Lv, bValid);
					if (!bValid)
					{
						Reason = TEXT("stored value does not import into the current property type");
					}
				}
				else
				{
					Reason = TEXT("property path does not resolve on the settings struct");
				}
				OvEntry["valid"] = bValid;
				if (!bValid)
				{
					OvEntry["invalid_reason"] = TCHAR_TO_UTF8(*Reason);
				}
				Overrides[++OvIdx] = OvEntry;
				++NumOverrides;
			}
			OpEntry["overrides"] = Overrides;
			OpEntry["num_overrides"] = OvIdx;
			Ops[++OpIdx] = OpEntry;
		}
		E["ops"] = Ops;
		E["num_overrides"] = NumOverrides;
		return E;
	}
}

// ---------------------------------------------------------------------------
// add("override_set", {name=, parent=?, active_by_default=?})
// ---------------------------------------------------------------------------
sol::object AddOverrideSet(UIKRetargeterController* Ctrl, UIKRetargeter* Retargeter,
	sol::optional<sol::table> Params, sol::state_view Lv, FLuaSessionData& Session)
{
	if (!Params.has_value())
	{
		Session.Log(TEXT("[FAIL] add(\"override_set\") -> params required: {name=\"Slow\", parent=?, active_by_default=?}"));
		return sol::lua_nil;
	}
	const sol::table P = Params.value();
	FString Name, Parent;
	bool bActive = false;
	bool bHasName = false, bHasParent = false, bHasActive = false;
	if (!ReadStringKey(P, "name", Name, bHasName) || !bHasName || Name.TrimStartAndEnd().IsEmpty())
	{
		Session.Log(TEXT("[FAIL] add(\"override_set\") -> 'name' (non-empty string) required"));
		return sol::lua_nil;
	}
	if (!ReadStringKey(P, "parent", Parent, bHasParent))
	{
		Session.Log(TEXT("[FAIL] add(\"override_set\") -> 'parent' must be a string (an existing override set name)"));
		return sol::lua_nil;
	}
	if (!ReadBoolKey(P, "active_by_default", bActive, bHasActive))
	{
		Session.Log(TEXT("[FAIL] add(\"override_set\") -> 'active_by_default' must be a boolean"));
		return sol::lua_nil;
	}
	const FName ParentName = ToName(Parent);
	if (!ParentName.IsNone() && !Ctrl->FindOverrideSet(ParentName))
	{
		Session.Log(FString::Printf(TEXT("[FAIL] add(\"override_set\", \"%s\") -> unknown parent '%s'. Valid: %s"),
			*Name, *Parent, *JoinNames(SortedSetNames(Ctrl))));
		return sol::lua_nil;
	}

	FScopedTransaction Txn(FText::FromString(TEXT("Add Retarget Override Set")));
	Retargeter->Modify();
	const FName Unique = Ctrl->AddNewRetargetOverrideSet(FName(*Name));
	if (Unique.IsNone())
	{
		Session.Log(FString::Printf(TEXT("[FAIL] add(\"override_set\", \"%s\") -> engine returned no name"), *Name));
		return sol::lua_nil;
	}
	if (!ParentName.IsNone() && !Ctrl->SetParentOverrideSet(Unique, ParentName))
	{
		Session.Log(FString::Printf(TEXT("[WARN] add(\"override_set\", \"%s\") -> engine refused parent '%s'; set created without a parent"),
			*Unique.ToString(), *Parent));
	}
	if (bHasActive)
	{
		Ctrl->SetOverrideSetActiveByDefault(Unique, bActive);
	}
	if (Unique.ToString() != Name)
	{
		Session.Log(FString::Printf(TEXT("[WARN] add(\"override_set\", \"%s\") -> name already in use; engine assigned '%s'"),
			*Name, *Unique.ToString()));
	}
	Session.Log(FString::Printf(TEXT("[OK] add(\"override_set\", \"%s\")%s%s"), *Unique.ToString(),
		ParentName.IsNone() ? TEXT("") : *FString::Printf(TEXT(" parent=%s"), *ParentName.ToString()),
		bHasActive ? (bActive ? TEXT(" active_by_default=true") : TEXT(" active_by_default=false")) : TEXT("")));
	return MakeString(Lv, Unique.ToString());
}

// ---------------------------------------------------------------------------
// remove("override_set", name)
// ---------------------------------------------------------------------------
sol::object RemoveOverrideSet(UIKRetargeterController* Ctrl, UIKRetargeter* Retargeter,
	sol::optional<sol::object> Id, sol::state_view Lv, FLuaSessionData& Session)
{
	if (!Id.has_value() || !Id.value().is<std::string>())
	{
		Session.Log(TEXT("[FAIL] remove(\"override_set\") -> override set name (string) required"));
		return sol::lua_nil;
	}
	const FString Name = NeoLuaStr::ToFString(Id.value().as<std::string>());
	const FName SetName = ToName(Name);
	const FRetargetOverrideSet* Set = SetName.IsNone() ? nullptr : Ctrl->FindOverrideSet(SetName);
	if (!Set)
	{
		Session.Log(FString::Printf(TEXT("[FAIL] remove(\"override_set\", \"%s\") -> unknown override set. Valid: %s"),
			*Name, *JoinNames(SortedSetNames(Ctrl))));
		return sol::lua_nil;
	}
	const FName GrandParent = Set->ParentName;
	const TArray<FName> Children = Ctrl->GetDirectChildrenOverrideSets(SetName);

	FScopedTransaction Txn(FText::FromString(TEXT("Remove Retarget Override Set")));
	Retargeter->Modify();
	// The engine only cascades parent references on rename (IKRetargeterController.cpp:1668-1674),
	// so re-parent direct children to the removed set's parent before removing it.
	for (const FName& Child : Children)
	{
		Ctrl->SetParentOverrideSet(Child, GrandParent);
	}
	if (!Ctrl->RemoveRetargetOverrideSet(SetName))
	{
		Session.Log(FString::Printf(TEXT("[FAIL] remove(\"override_set\", \"%s\") -> engine refused the removal"), *Name));
		return sol::lua_nil;
	}
	Session.Log(FString::Printf(TEXT("[OK] remove(\"override_set\", \"%s\")%s"), *Name,
		Children.IsEmpty() ? TEXT("") : *FString::Printf(TEXT(" -> %d child set(s) re-parented to '%s': %s"),
			Children.Num(), *GrandParent.ToString(), *JoinNames(Children))));
	return sol::make_object(Lv, true);
}

// ---------------------------------------------------------------------------
// list("override_sets"[, name])
// ---------------------------------------------------------------------------
sol::object ListOverrideSets(UIKRetargeterController* Ctrl, UIKRetargeter* Retargeter,
	sol::optional<std::string> SetName, sol::state_view Lv, FLuaSessionData& Session)
{
	const TMap<FName, FRetargetOverrideSet>& Sets = Ctrl->GetAllOverrideSets();
	if (SetName.has_value() && !SetName.value().empty())
	{
		const FString Wanted = NeoLuaStr::ToFString(SetName.value());
		const FName WantedName = ToName(Wanted);
		const FRetargetOverrideSet* Set = Sets.Find(WantedName);
		if (!Set)
		{
			Session.Log(FString::Printf(TEXT("[FAIL] list(\"override_sets\", \"%s\") -> unknown override set. Valid: %s"),
				*Wanted, *JoinNames(SortedSetNames(Ctrl))));
			return sol::lua_nil;
		}
		sol::table Entry = BuildSetEntry(Ctrl, WantedName, *Set, Lv);
		Session.Log(FString::Printf(TEXT("[OK] list(\"override_sets\", \"%s\") -> %d override(s)"),
			*Wanted, Entry.get_or("num_overrides", 0)));
		return Entry;
	}

	sol::table Result = Lv.create_table();
	int32 Idx = 0;
	for (const FName& Name : SortedSetNames(Ctrl))
	{
		if (const FRetargetOverrideSet* Set = Sets.Find(Name))
		{
			sol::table Entry = BuildSetEntry(Ctrl, Name, *Set, Lv);
			Entry["index"] = Idx;
			Result[++Idx] = Entry;
		}
	}
	Session.Log(FString::Printf(TEXT("[OK] list(\"override_sets\") -> %d set(s)"), Idx));
	return Result;
}

// ---------------------------------------------------------------------------
// list("overridable_properties", op)
// ---------------------------------------------------------------------------
sol::object ListOverridableProperties(UIKRetargeterController* Ctrl,
	sol::optional<std::string> OpName, sol::state_view Lv, FLuaSessionData& Session)
{
	if (!OpName.has_value() || OpName.value().empty())
	{
		Session.Log(FString::Printf(TEXT("[FAIL] list(\"overridable_properties\") -> op name required. Ops: %s"), *OpNamesList(Ctrl)));
		return sol::lua_nil;
	}
	const FString Op = NeoLuaStr::ToFString(OpName.value());
	const FIKRetargetOpBase* LiveOp = Ctrl->GetRetargetOpByName(FName(*Op));
	if (!LiveOp)
	{
		Session.Log(FString::Printf(TEXT("[FAIL] list(\"overridable_properties\", \"%s\") -> unknown op. Ops: %s"), *Op, *OpNamesList(Ctrl)));
		return sol::lua_nil;
	}
	const UScriptStruct* SettingsType = LiveOp->GetSettingsType();
	const TArray<FOverridableEntry> Entries = EnumerateOverridable(LiveOp);

	sol::table Result = Lv.create_table();
	int32 Idx = 0;
	for (const FOverridableEntry& E : Entries)
	{
		sol::table Row = Lv.create_table();
		Row["path"] = TCHAR_TO_UTF8(*E.Path);
		Row["display"] = TCHAR_TO_UTF8(*E.Display);
		Row["group"] = TCHAR_TO_UTF8(*E.Group);
		if (FProperty* Leaf = ResolveLeafType(SettingsType, E.Path))
		{
			FProperty* Effective = EffectiveLeaf(Leaf, E.Path);
			Row["type"] = TCHAR_TO_UTF8(*Effective->GetCPPType());
			Row["category"] = TCHAR_TO_UTF8(*Leaf->GetMetaData(TEXT("Category")));
			Row["numeric"] = Effective->IsA<FNumericProperty>();
		}
		Row["array_element"] = PathEndsWithArrayIndex(E.Path);
		Result[++Idx] = Row;
	}
	Session.Log(FString::Printf(TEXT("[OK] list(\"overridable_properties\", \"%s\") -> %d path(s) on %s"),
		*Op, Idx, SettingsType ? *SettingsType->GetName() : TEXT("<unknown settings>")));
	return Result;
}

// ---------------------------------------------------------------------------
// configure("override_set", {name=, new_name=?, parent=?|"", active_by_default=?})
// ---------------------------------------------------------------------------
sol::object ConfigureOverrideSet(UIKRetargeterController* Ctrl, UIKRetargeter* Retargeter,
	sol::object Param, sol::state_view Lv, FLuaSessionData& Session)
{
	if (!Param.is<sol::table>())
	{
		Session.Log(TEXT("[FAIL] configure(\"override_set\") -> params table required: {name=.., new_name=?, parent=?, active_by_default=?}"));
		return sol::lua_nil;
	}
	const sol::table P = Param.as<sol::table>();
	FString Name, NewName, Parent;
	bool bActive = false;
	bool bHasName = false, bHasNewName = false, bHasParent = false, bHasActive = false;
	if (!ReadStringKey(P, "name", Name, bHasName) || !bHasName || Name.IsEmpty())
	{
		Session.Log(TEXT("[FAIL] configure(\"override_set\") -> 'name' (string) required"));
		return sol::lua_nil;
	}
	if (!ReadStringKey(P, "new_name", NewName, bHasNewName))
	{
		Session.Log(TEXT("[FAIL] configure(\"override_set\") -> 'new_name' must be a string"));
		return sol::lua_nil;
	}
	if (!ReadStringKey(P, "parent", Parent, bHasParent))
	{
		Session.Log(TEXT("[FAIL] configure(\"override_set\") -> 'parent' must be a string (\"\" clears the parent)"));
		return sol::lua_nil;
	}
	if (!ReadBoolKey(P, "active_by_default", bActive, bHasActive))
	{
		Session.Log(TEXT("[FAIL] configure(\"override_set\") -> 'active_by_default' must be a boolean"));
		return sol::lua_nil;
	}
	if (!bHasNewName && !bHasParent && !bHasActive)
	{
		Session.Log(TEXT("[FAIL] configure(\"override_set\") -> nothing to configure; pass new_name, parent and/or active_by_default"));
		return sol::lua_nil;
	}
	const FName SetName = ToName(Name);
	if (!Ctrl->FindOverrideSet(SetName))
	{
		Session.Log(FString::Printf(TEXT("[FAIL] configure(\"override_set\", \"%s\") -> unknown override set. Valid: %s"),
			*Name, *JoinNames(SortedSetNames(Ctrl))));
		return sol::lua_nil;
	}
	if (bHasNewName)
	{
		const FString Trimmed = NewName.TrimStartAndEnd();
		if (Trimmed.IsEmpty())
		{
			Session.Log(TEXT("[FAIL] configure(\"override_set\") -> 'new_name' must not be empty"));
			return sol::lua_nil;
		}
		if (Trimmed != Name && Ctrl->FindOverrideSet(FName(*Trimmed)))
		{
			Session.Log(FString::Printf(TEXT("[FAIL] configure(\"override_set\", \"%s\") -> new_name '%s' is already in use"), *Name, *Trimmed));
			return sol::lua_nil;
		}
	}
	FName ParentName = NAME_None;
	if (bHasParent)
	{
		const FString ParentTrimmed = Parent.TrimStartAndEnd();
		const bool bClear = ParentTrimmed.IsEmpty() || ParentTrimmed.Equals(TEXT("none"), ESearchCase::IgnoreCase);
		if (!bClear)
		{
			ParentName = FName(*ParentTrimmed);
			if (ParentName == SetName)
			{
				Session.Log(FString::Printf(TEXT("[FAIL] configure(\"override_set\", \"%s\") -> a set cannot be its own parent"), *Name));
				return sol::lua_nil;
			}
			if (!Ctrl->FindOverrideSet(ParentName))
			{
				Session.Log(FString::Printf(TEXT("[FAIL] configure(\"override_set\", \"%s\") -> unknown parent '%s'. Valid: %s"),
					*Name, *ParentTrimmed, *JoinNames(SortedSetNames(Ctrl))));
				return sol::lua_nil;
			}
		}
	}

	FScopedTransaction Txn(FText::FromString(TEXT("Configure Retarget Override Set")));
	Retargeter->Modify();
	FName Current = SetName;
	if (bHasNewName)
	{
		const FString Trimmed = NewName.TrimStartAndEnd();
		if (Trimmed != Name)
		{
			// The engine slugifies and uniquifies the requested name (IKRetargeterController.cpp:1639-1678),
			// so the final name is whichever key appears after the rename.
			TSet<FName> Before;
			for (const TTuple<FName, FRetargetOverrideSet>& Entry : Ctrl->GetAllOverrideSets())
			{
				Before.Add(Entry.Key);
			}
			if (!Ctrl->RenameRetargetOverrideSet(Current, FName(*Trimmed)))
			{
				Session.Log(FString::Printf(TEXT("[FAIL] configure(\"override_set\", \"%s\") -> engine refused rename to '%s' (name slugified to an existing or empty name)"),
					*Name, *Trimmed));
				return sol::lua_nil;
			}
			Current = NAME_None;
			for (const TTuple<FName, FRetargetOverrideSet>& Entry : Ctrl->GetAllOverrideSets())
			{
				if (!Before.Contains(Entry.Key))
				{
					Current = Entry.Key;
					break;
				}
			}
			if (Current.IsNone())
			{
				Session.Log(FString::Printf(TEXT("[FAIL] configure(\"override_set\", \"%s\") -> renamed set could not be located after renaming to '%s'"), *Name, *Trimmed));
				return sol::lua_nil;
			}
			if (Current.ToString() != Trimmed)
			{
				Session.Log(FString::Printf(TEXT("[WARN] configure(\"override_set\", \"%s\") -> engine normalised new_name '%s' to '%s'"),
					*Name, *Trimmed, *Current.ToString()));
			}
		}
	}
	if (bHasParent && !Ctrl->SetParentOverrideSet(Current, ParentName))
	{
		Session.Log(FString::Printf(TEXT("[FAIL] configure(\"override_set\", \"%s\") -> engine refused parent '%s'"),
			*Current.ToString(), *ParentName.ToString()));
		return sol::lua_nil;
	}
	if (bHasActive && !Ctrl->SetOverrideSetActiveByDefault(Current, bActive))
	{
		Session.Log(FString::Printf(TEXT("[FAIL] configure(\"override_set\", \"%s\") -> engine refused active_by_default"), *Current.ToString()));
		return sol::lua_nil;
	}

	sol::table Result = Lv.create_table();
	Result["name"] = TCHAR_TO_UTF8(*Current.ToString());
	Result["parent"] = TCHAR_TO_UTF8(*Ctrl->GetParentOverrideSet(Current).ToString());
	Result["active_by_default"] = Ctrl->GetOverrideSetActiveByDefault(Current);
	Session.Log(FString::Printf(TEXT("[OK] configure(\"override_set\", \"%s\") -> name=%s parent=%s active_by_default=%s"),
		*Name, *Current.ToString(), *Ctrl->GetParentOverrideSet(Current).ToString(),
		Ctrl->GetOverrideSetActiveByDefault(Current) ? TEXT("true") : TEXT("false")));
	return Result;
}

// ---------------------------------------------------------------------------
// configure_override({set, op, property, value} | {set, op, all_edited=true|all=true})
// configure_override(set, op, property, value)
// ---------------------------------------------------------------------------
sol::object ConfigureOverride(UIKRetargeterController* Ctrl, UIKRetargeter* Retargeter,
	sol::object A, sol::optional<sol::object> B, sol::optional<sol::object> C,
	sol::optional<sol::object> D, sol::state_view Lv, FLuaSessionData& Session)
{
	FString SetName, OpName, PropertyPath;
	sol::object Value = sol::lua_nil;
	bool bAllEdited = false, bAll = false;

	if (A.is<sol::table>())
	{
		const sol::table P = A.as<sol::table>();
		bool bPresent = false;
		if (!ReadStringKey(P, "set", SetName, bPresent) || !bPresent ||
			!ReadStringKey(P, "op", OpName, bPresent) || !bPresent)
		{
			Session.Log(TEXT("[FAIL] configure_override() -> 'set' and 'op' (strings) required"));
			return sol::lua_nil;
		}
		if (!ReadStringKey(P, "property", PropertyPath, bPresent))
		{
			Session.Log(TEXT("[FAIL] configure_override() -> 'property' must be a string path like \"SourceScaleFactor\" or \"ChainsToRetarget[0]->RotationAlpha\""));
			return sol::lua_nil;
		}
		if (!ReadBoolKey(P, "all_edited", bAllEdited, bPresent) || !ReadBoolKey(P, "all", bAll, bPresent))
		{
			Session.Log(TEXT("[FAIL] configure_override() -> 'all_edited' / 'all' must be booleans"));
			return sol::lua_nil;
		}
		Value = P.get<sol::object>("value");
	}
	else if (A.is<std::string>())
	{
		SetName = NeoLuaStr::ToFString(A.as<std::string>());
		if (!B.has_value() || !B.value().is<std::string>() || !C.has_value() || !C.value().is<std::string>())
		{
			Session.Log(TEXT("[FAIL] configure_override(set, op, property, value) -> op and property must be strings"));
			return sol::lua_nil;
		}
		OpName = NeoLuaStr::ToFString(B.value().as<std::string>());
		PropertyPath = NeoLuaStr::ToFString(C.value().as<std::string>());
		if (D.has_value())
		{
			Value = D.value();
		}
	}
	else
	{
		Session.Log(TEXT("[FAIL] configure_override() -> pass {set=, op=, property=, value=} or (set, op, property, value)"));
		return sol::lua_nil;
	}

	const FName SetFName = ToName(SetName);
	if (SetFName.IsNone() || !Ctrl->FindOverrideSet(SetFName))
	{
		Session.Log(FString::Printf(TEXT("[FAIL] configure_override() -> unknown override set '%s'. Valid: %s"),
			*SetName, *JoinNames(SortedSetNames(Ctrl))));
		return sol::lua_nil;
	}
	const FName OpFName = ToName(OpName);
	FIKRetargetOpBase* Op = OpFName.IsNone() ? nullptr : Ctrl->GetRetargetOpByName(OpFName);
	if (!Op)
	{
		Session.Log(FString::Printf(TEXT("[FAIL] configure_override() -> unknown op '%s'. Ops: %s"), *OpName, *OpNamesList(Ctrl)));
		return sol::lua_nil;
	}

	if (bAllEdited || bAll)
	{
		// Validate before the transaction: OverrideAllProperties / OverrideAllEditedProperties
		// return false for an op without a settings struct or overridable root
		// (IKRetargeterController.cpp:2154-2166); refusing here keeps the undo buffer and
		// the package clean, like the single-property path below.
		if (!Op->GetSettingsType() || !Op->GetSettingsConst())
		{
			Session.Log(FString::Printf(TEXT("[FAIL] configure_override(set=\"%s\", op=\"%s\", %s=true) -> op exposes no settings struct"),
				*SetName, *OpName, bAll ? TEXT("all") : TEXT("all_edited")));
			return sol::lua_nil;
		}
		{
			TSharedPtr<FRetargetPropertyOverrideNode> Root;
			Op->GetOverrideableProperties(Root);
			if (!Root.IsValid())
			{
				Session.Log(FString::Printf(TEXT("[FAIL] configure_override(set=\"%s\", op=\"%s\", %s=true) -> op exposes no overridable properties"),
					*SetName, *OpName, bAll ? TEXT("all") : TEXT("all_edited")));
				return sol::lua_nil;
			}
		}
		FScopedTransaction Txn(FText::FromString(TEXT("Override Op Properties")));
		Retargeter->Modify();
		const bool bOk = bAll
			? Ctrl->OverrideAllProperties(SetFName, OpFName)
			: Ctrl->OverrideAllEditedProperties(SetFName, OpFName);
		if (!bOk)
		{
			Session.Log(FString::Printf(TEXT("[FAIL] configure_override(set=\"%s\", op=\"%s\", %s=true) -> engine refused"),
				*SetName, *OpName, bAll ? TEXT("all") : TEXT("all_edited")));
			return sol::lua_nil;
		}
		const FRetargetOpOverrides* OpOv = Ctrl->FindOpOverrides(SetFName, OpFName);
		const int32 Num = OpOv ? OpOv->GetNumPropertyOverrides() : 0;
		sol::table Result = Lv.create_table();
		Result["set"] = TCHAR_TO_UTF8(*SetName);
		Result["op"] = TCHAR_TO_UTF8(*OpName);
		Result["num_overrides"] = Num;
		Session.Log(FString::Printf(TEXT("[OK] configure_override(set=\"%s\", op=\"%s\", %s=true) -> %d override(s)"),
			*SetName, *OpName, bAll ? TEXT("all") : TEXT("all_edited"), Num));
		return Result;
	}

	if (PropertyPath.IsEmpty())
	{
		Session.Log(TEXT("[FAIL] configure_override() -> 'property' required (or all_edited=true)"));
		return sol::lua_nil;
	}
	if (!Value.valid() || Value.is<sol::lua_nil_t>())
	{
		Session.Log(FString::Printf(TEXT("[FAIL] configure_override(\"%s\", \"%s\", \"%s\") -> 'value' required"), *SetName, *OpName, *PropertyPath));
		return sol::lua_nil;
	}

	const TArray<FOverridableEntry> Overridable = EnumerateOverridable(Op);
	if (!FindOverridable(Overridable, PropertyPath))
	{
		Session.Log(FString::Printf(TEXT("[FAIL] configure_override(\"%s\", \"%s\", \"%s\") -> property path is not overridable on op type %s (C++ names joined by '->', arrays as Name[i]). Closest: %s"),
			*SetName, *OpName, *PropertyPath,
			Op->GetSettingsType() ? *Op->GetSettingsType()->GetName() : TEXT("<unknown>"),
			*SuggestPaths(Overridable, PropertyPath)));
		return sol::lua_nil;
	}
	if (PathEndsWithArrayIndex(PropertyPath))
	{
		Session.Log(FString::Printf(TEXT("[FAIL] configure_override(\"%s\", \"%s\", \"%s\") -> whole array elements cannot be overridden; override a field inside the element instead (e.g. \"%s->Field\")"),
			*SetName, *OpName, *PropertyPath, *PropertyPath));
		return sol::lua_nil;
	}

	const UScriptStruct* SettingsType = Op->GetSettingsType();
	const FIKRetargetOpSettingsBase* LiveSettings = Op->GetSettingsConst();
	if (!SettingsType || !LiveSettings)
	{
		Session.Log(FString::Printf(TEXT("[FAIL] configure_override() -> op '%s' exposes no settings struct"), *OpName));
		return sol::lua_nil;
	}

	// Stage: a full copy of the op settings, value applied only to the copy.
	FStructOnScope Scope(SettingsType);
	SettingsType->CopyScriptStruct(Scope.GetStructMemory(), LiveSettings);
	FProperty* Leaf = nullptr;
	uint8* ValuePtr = nullptr;
	if (!ResolveLeaf(SettingsType, Scope.GetStructMemory(), PropertyPath, Leaf, ValuePtr))
	{
		Session.Log(FString::Printf(TEXT("[FAIL] configure_override(\"%s\", \"%s\", \"%s\") -> path does not resolve on %s (array index out of range?)"),
			*SetName, *OpName, *PropertyPath, *SettingsType->GetName()));
		return sol::lua_nil;
	}
	NeoLuaProperty::FStagedPropertyValue Staged(Leaf, ValuePtr);
	FString ApplyErr;
	if (!CheckLuaValueKind(Leaf, Value, ApplyErr) || !Staged.Apply(Value, ApplyErr))
	{
		Session.Log(FString::Printf(TEXT("[FAIL] configure_override(\"%s\", \"%s\", \"%s\") -> value rejected for %s: %s"),
			*SetName, *OpName, *PropertyPath, *Leaf->GetCPPType(), *ApplyErr));
		return sol::lua_nil;
	}
	Staged.Commit(ValuePtr);

	// Mutate through the controller (nested transactions + PostEditOverrideSets).
	{
		FScopedTransaction Txn(FText::FromString(TEXT("Configure Retarget Property Override")));
		Retargeter->Modify();
		if (!Ctrl->HasPropertyOverride(SetFName, OpFName, PropertyPath) &&
			!Ctrl->AddPropertyOverrideToOp(SetFName, OpFName, PropertyPath))
		{
			Session.Log(FString::Printf(TEXT("[FAIL] configure_override(\"%s\", \"%s\", \"%s\") -> AddPropertyOverrideToOp refused"),
				*SetName, *OpName, *PropertyPath));
			return sol::lua_nil;
		}
		if (!Ctrl->UpdateOverrideValue(SetFName, OpFName, PropertyPath, Scope, /*bShouldTransact=*/true))
		{
			Session.Log(FString::Printf(TEXT("[FAIL] configure_override(\"%s\", \"%s\", \"%s\") -> UpdateOverrideValue refused"),
				*SetName, *OpName, *PropertyPath));
			return sol::lua_nil;
		}
	}

	FString ValueString;
	if (FRetargetOpOverrides* OpOv = Ctrl->FindOpOverrides(SetFName, OpFName))
	{
		if (const FRetargetOpPropertyOverride* PO = OpOv->FindPropertyOverride(PropertyPath))
		{
			ValueString = PO->GetValueString();
		}
	}
	sol::table Result = Lv.create_table();
	Result["set"] = TCHAR_TO_UTF8(*SetName);
	Result["op"] = TCHAR_TO_UTF8(*OpName);
	Result["property"] = TCHAR_TO_UTF8(*PropertyPath);
	Result["value_string"] = TCHAR_TO_UTF8(*ValueString);
	Result["value"] = LeafValueToSol(Leaf, ValuePtr, Lv);
	Result["settings_struct"] = TCHAR_TO_UTF8(*SettingsType->GetName());
	Session.Log(FString::Printf(TEXT("[OK] configure_override(\"%s\", \"%s\", \"%s\") -> %s"),
		*SetName, *OpName, *PropertyPath, *ValueString));
	return Result;
}

// ---------------------------------------------------------------------------
// remove_override({set, op, property?})
// ---------------------------------------------------------------------------
sol::object RemoveOverride(UIKRetargeterController* Ctrl, UIKRetargeter* Retargeter,
	sol::object Param, sol::state_view Lv, FLuaSessionData& Session)
{
	if (!Param.is<sol::table>())
	{
		Session.Log(TEXT("[FAIL] remove_override() -> params table required: {set=.., op=.., property=?}"));
		return sol::lua_nil;
	}
	const sol::table P = Param.as<sol::table>();
	FString SetName, OpName, PropertyPath;
	bool bPresent = false, bHasProperty = false;
	if (!ReadStringKey(P, "set", SetName, bPresent) || !bPresent ||
		!ReadStringKey(P, "op", OpName, bPresent) || !bPresent)
	{
		Session.Log(TEXT("[FAIL] remove_override() -> 'set' and 'op' (strings) required"));
		return sol::lua_nil;
	}
	if (!ReadStringKey(P, "property", PropertyPath, bHasProperty))
	{
		Session.Log(TEXT("[FAIL] remove_override() -> 'property' must be a string path"));
		return sol::lua_nil;
	}
	const FName SetFName = ToName(SetName);
	if (SetFName.IsNone() || !Ctrl->FindOverrideSet(SetFName))
	{
		Session.Log(FString::Printf(TEXT("[FAIL] remove_override() -> unknown override set '%s'. Valid: %s"),
			*SetName, *JoinNames(SortedSetNames(Ctrl))));
		return sol::lua_nil;
	}
	const FName OpFName = ToName(OpName);
	const FRetargetOpOverrides* OpOv = OpFName.IsNone() ? nullptr : Ctrl->FindOpOverrides(SetFName, OpFName);
	if (!OpOv)
	{
		Session.Log(FString::Printf(TEXT("[FAIL] remove_override() -> set '%s' has no overrides for op '%s'"), *SetName, *OpName));
		return sol::lua_nil;
	}
	if (bHasProperty && !PropertyPath.IsEmpty() && !Ctrl->HasPropertyOverride(SetFName, OpFName, PropertyPath))
	{
		TArray<FString> Paths;
		for (const FRetargetOpPropertyOverride& PO : OpOv->PropertyOverrides)
		{
			Paths.Add(PO.GetPropertyPath());
		}
		Session.Log(FString::Printf(TEXT("[FAIL] remove_override() -> set '%s' op '%s' has no override for '%s'. Present: %s"),
			*SetName, *OpName, *PropertyPath, Paths.IsEmpty() ? TEXT("<none>") : *FString::Join(Paths, TEXT(", "))));
		return sol::lua_nil;
	}

	FScopedTransaction Txn(FText::FromString(TEXT("Remove Retarget Property Override")));
	Retargeter->Modify();
	bool bOk = false;
	if (bHasProperty && !PropertyPath.IsEmpty())
	{
		bOk = Ctrl->RemovePropertyOverrideFromOp(SetFName, OpFName, PropertyPath);
	}
	else
	{
		bOk = Ctrl->RemoveOpOverrides(SetFName, OpFName);
	}
	if (!bOk)
	{
		Session.Log(FString::Printf(TEXT("[FAIL] remove_override(set=\"%s\", op=\"%s\"%s) -> engine refused"),
			*SetName, *OpName, PropertyPath.IsEmpty() ? TEXT("") : *FString::Printf(TEXT(", property=\"%s\""), *PropertyPath)));
		return sol::lua_nil;
	}
	Session.Log(FString::Printf(TEXT("[OK] remove_override(set=\"%s\", op=\"%s\"%s)"),
		*SetName, *OpName, PropertyPath.IsEmpty() ? TEXT(" -> all op overrides") : *FString::Printf(TEXT(", property=\"%s\""), *PropertyPath)));
	return sol::make_object(Lv, true);
}

// ---------------------------------------------------------------------------
// clear_override_set(name) / duplicate_override_set(name)
// ---------------------------------------------------------------------------
sol::object ClearOverrideSet(UIKRetargeterController* Ctrl, UIKRetargeter* Retargeter,
	sol::object Name, sol::state_view Lv, FLuaSessionData& Session)
{
	if (!Name.is<std::string>())
	{
		Session.Log(TEXT("[FAIL] clear_override_set() -> override set name (string) required"));
		return sol::lua_nil;
	}
	const FString SetName = NeoLuaStr::ToFString(Name.as<std::string>());
	const FName SetFName = ToName(SetName);
	if (SetFName.IsNone() || !Ctrl->FindOverrideSet(SetFName))
	{
		Session.Log(FString::Printf(TEXT("[FAIL] clear_override_set(\"%s\") -> unknown override set. Valid: %s"),
			*SetName, *JoinNames(SortedSetNames(Ctrl))));
		return sol::lua_nil;
	}
	FScopedTransaction Txn(FText::FromString(TEXT("Clear Retarget Override Set")));
	Retargeter->Modify();
	if (!Ctrl->RemoveAllPropertyOverridesFromSet(SetFName))
	{
		Session.Log(FString::Printf(TEXT("[FAIL] clear_override_set(\"%s\") -> engine refused"), *SetName));
		return sol::lua_nil;
	}
	Session.Log(FString::Printf(TEXT("[OK] clear_override_set(\"%s\")"), *SetName));
	return sol::make_object(Lv, true);
}

sol::object DuplicateOverrideSet(UIKRetargeterController* Ctrl, UIKRetargeter* Retargeter,
	sol::object Name, sol::state_view Lv, FLuaSessionData& Session)
{
	if (!Name.is<std::string>())
	{
		Session.Log(TEXT("[FAIL] duplicate_override_set() -> override set name (string) required"));
		return sol::lua_nil;
	}
	const FString SetName = NeoLuaStr::ToFString(Name.as<std::string>());
	const FName SetFName = ToName(SetName);
	if (SetFName.IsNone() || !Ctrl->FindOverrideSet(SetFName))
	{
		Session.Log(FString::Printf(TEXT("[FAIL] duplicate_override_set(\"%s\") -> unknown override set. Valid: %s"),
			*SetName, *JoinNames(SortedSetNames(Ctrl))));
		return sol::lua_nil;
	}
	FScopedTransaction Txn(FText::FromString(TEXT("Duplicate Retarget Override Set")));
	Retargeter->Modify();
	const FName NewName = Ctrl->DuplicateRetargetOverrideSet(SetFName);
	if (NewName.IsNone())
	{
		Session.Log(FString::Printf(TEXT("[FAIL] duplicate_override_set(\"%s\") -> engine refused"), *SetName));
		return sol::lua_nil;
	}
	Session.Log(FString::Printf(TEXT("[OK] duplicate_override_set(\"%s\") -> \"%s\""), *SetName, *NewName.ToString()));
	return MakeString(Lv, NewName.ToString());
}

// ---------------------------------------------------------------------------
// info() extension and batch gate
// ---------------------------------------------------------------------------
void AppendInfo(sol::table& Result, UIKRetargeterController* Ctrl, UIKRetargeter* Retargeter, sol::state_view Lv)
{
	Result["override_sets_supported"] = true;
	const TArray<FName> Names = SortedSetNames(Ctrl);
	Result["num_override_sets"] = Names.Num();
	sol::table SetNames = Lv.create_table();
	int32 Idx = 0;
	for (const FName& Name : Names)
	{
		SetNames[++Idx] = TCHAR_TO_UTF8(*Name.ToString());
	}
	Result["override_sets"] = SetNames;
	sol::table Active = Lv.create_table();
	int32 ActiveIdx = 0;
	for (const FName& Name : Retargeter->GetOverrideSetsToApply())
	{
		Active[++ActiveIdx] = TCHAR_TO_UTF8(*Name.ToString());
	}
	Result["active_override_sets"] = Active;
}

bool ValidateOverrideSetNames(UIKRetargeterController* Ctrl, const TArray<FName>& Names, FString& OutError)
{
	TArray<FString> Unknown;
	for (const FName& Name : Names)
	{
		if (Name.IsNone() || !Ctrl->FindOverrideSet(Name))
		{
			Unknown.Add(Name.ToString());
		}
	}
	if (!Unknown.IsEmpty())
	{
		OutError = FString::Printf(TEXT("unknown override set(s) %s; valid: %s [error_code=unknown_override_set]"),
			*FString::Join(Unknown, TEXT(", ")), *JoinNames(SortedSetNames(Ctrl)));
		return false;
	}
	return true;
}

#else // !NSAI_IKRETARGET_HAS_OVERRIDE_SETS

// ============================================================================
// Pre-5.8 stubs: structured refusals, never a missing symbol.
// ============================================================================
sol::object AddOverrideSet(UIKRetargeterController*, UIKRetargeter*, sol::optional<sol::table>, sol::state_view, FLuaSessionData& Session)
{
	Session.Log(UnsupportedReason(TEXT("add(\"override_set\")")));
	return sol::lua_nil;
}
sol::object RemoveOverrideSet(UIKRetargeterController*, UIKRetargeter*, sol::optional<sol::object>, sol::state_view, FLuaSessionData& Session)
{
	Session.Log(UnsupportedReason(TEXT("remove(\"override_set\")")));
	return sol::lua_nil;
}
sol::object ListOverrideSets(UIKRetargeterController*, UIKRetargeter*, sol::optional<std::string>, sol::state_view, FLuaSessionData& Session)
{
	Session.Log(UnsupportedReason(TEXT("list(\"override_sets\")")));
	return sol::lua_nil;
}
sol::object ListOverridableProperties(UIKRetargeterController*, sol::optional<std::string>, sol::state_view, FLuaSessionData& Session)
{
	Session.Log(UnsupportedReason(TEXT("list(\"overridable_properties\")")));
	return sol::lua_nil;
}
sol::object ConfigureOverrideSet(UIKRetargeterController*, UIKRetargeter*, sol::object, sol::state_view, FLuaSessionData& Session)
{
	Session.Log(UnsupportedReason(TEXT("configure(\"override_set\")")));
	return sol::lua_nil;
}
sol::object ConfigureOverride(UIKRetargeterController*, UIKRetargeter*, sol::object, sol::optional<sol::object>, sol::optional<sol::object>, sol::optional<sol::object>, sol::state_view, FLuaSessionData& Session)
{
	Session.Log(UnsupportedReason(TEXT("configure_override()")));
	return sol::lua_nil;
}
sol::object RemoveOverride(UIKRetargeterController*, UIKRetargeter*, sol::object, sol::state_view, FLuaSessionData& Session)
{
	Session.Log(UnsupportedReason(TEXT("remove_override()")));
	return sol::lua_nil;
}
sol::object ClearOverrideSet(UIKRetargeterController*, UIKRetargeter*, sol::object, sol::state_view, FLuaSessionData& Session)
{
	Session.Log(UnsupportedReason(TEXT("clear_override_set()")));
	return sol::lua_nil;
}
sol::object DuplicateOverrideSet(UIKRetargeterController*, UIKRetargeter*, sol::object, sol::state_view, FLuaSessionData& Session)
{
	Session.Log(UnsupportedReason(TEXT("duplicate_override_set()")));
	return sol::lua_nil;
}
void AppendInfo(sol::table& Result, UIKRetargeterController*, UIKRetargeter*, sol::state_view Lv)
{
	Result["override_sets_supported"] = false;
	Result["num_override_sets"] = 0;
	Result["override_sets"] = Lv.create_table();
	Result["active_override_sets"] = Lv.create_table();
	Result["override_sets_unsupported_reason"] = "requires UE 5.8";
}
bool ValidateOverrideSetNames(UIKRetargeterController*, const TArray<FName>& Names, FString& OutError)
{
	if (Names.IsEmpty())
	{
		return true;
	}
	OutError = FString::Printf(
		TEXT("override_sets require UE 5.8 (FIKRetargetBatchOperationInputs::InOverrideSetNames); this editor is %d.%d [error_code=unsupported_engine_version, min_version=5.8]"),
		ENGINE_MAJOR_VERSION, ENGINE_MINOR_VERSION);
	return false;
}

#endif // NSAI_IKRETARGET_HAS_OVERRIDE_SETS

// ============================================================================
// Handle verbs (all versions)
// ============================================================================
void BindIKRetargetOverrideVerbs(sol::table& Handle, UIKRetargeterController* Ctrl,
	UIKRetargeter* Retargeter, FLuaSessionData& Session)
{
	Handle.set_function("configure_override", [Ctrl, Retargeter, &Session](sol::table /*self*/,
		sol::object A, sol::optional<sol::object> B, sol::optional<sol::object> C,
		sol::optional<sol::object> D, sol::this_state St) -> sol::object
	{
		return ConfigureOverride(Ctrl, Retargeter, A, B, C, D, sol::state_view(St), Session);
	});
	Handle.set_function("remove_override", [Ctrl, Retargeter, &Session](sol::table /*self*/,
		sol::object Param, sol::this_state St) -> sol::object
	{
		return RemoveOverride(Ctrl, Retargeter, Param, sol::state_view(St), Session);
	});
	Handle.set_function("clear_override_set", [Ctrl, Retargeter, &Session](sol::table /*self*/,
		sol::object Name, sol::this_state St) -> sol::object
	{
		return ClearOverrideSet(Ctrl, Retargeter, Name, sol::state_view(St), Session);
	});
	Handle.set_function("duplicate_override_set", [Ctrl, Retargeter, &Session](sol::table /*self*/,
		sol::object Name, sol::this_state St) -> sol::object
	{
		return DuplicateOverrideSet(Ctrl, Retargeter, Name, sol::state_view(St), Session);
	});
}

} // namespace NSAIIKRetargetOverrides

// ============================================================================
// Docs entries (merged into the IKRetargeter binding docs; reachable through
// help("IKRetargeter") since help() resolves by binding name only, and through rtg:help())
// ============================================================================
namespace NSAIIKRigExtension
{
	const TArray<FLuaFunctionDoc>& GetIKRetargetOverrideDocs()
	{
		static const TArray<FLuaFunctionDoc> Docs = {
			{ TEXT("help(\"IKRetargeter\") / rtg:help()"),
			  TEXT("Partial list: the entries below cover override sets and batch retarget only. Call rtg:help() on an opened IKRetargeter handle for the full surface (rigs, chains, ops, poses, mapping, auto_align, op-specific verbs)."),
			  TEXT("string") },
			{ TEXT("rtg:add(\"override_set\", {name=string, parent=string?, active_by_default=bool?})"),
			  TEXT("UE 5.8+: create a named retarget override set (UIKRetargeterController::AddNewRetargetOverrideSet), optionally parented and active by default. Names are made unique by the engine."),
			  TEXT("string unique set name | nil") },
			{ TEXT("rtg:remove(\"override_set\", name)"),
			  TEXT("UE 5.8+: remove an override set; its direct children are re-parented to the removed set's parent first."),
			  TEXT("true | nil") },
			{ TEXT("rtg:list(\"override_sets\"[, name])"),
			  TEXT("UE 5.8+: every override set (sorted by display order) with parent, active_by_default, children and per-op overrides {path, value, value_string, bound_variable, bound_curve, valid}; pass a name for one entry."),
			  TEXT("array of set tables | single table | nil") },
			{ TEXT("rtg:list(\"overridable_properties\", op_name)"),
			  TEXT("UE 5.8+: exact '->'/'[i]' property paths the editor allows to be overridden on that op (FIKRetargetOpBase::GetOverrideableProperties), with display name, group, C++ type."),
			  TEXT("array of {path, display, group, type, category, numeric, array_element}") },
			{ TEXT("rtg:configure(\"override_set\", {name=string, new_name=string?, parent=string?|\"\", active_by_default=bool?})"),
			  TEXT("UE 5.8+: rename (parent references cascade), re-parent (\"\" clears) and/or toggle active_by_default. Every key is validated before the single transaction."),
			  TEXT("{name, parent, active_by_default} | nil") },
			{ TEXT("rtg:configure_override({set=, op=, property=, value=} | set, op, property, value)"),
			  TEXT("UE 5.8+: stage the value on a copy of the op settings, then AddPropertyOverrideToOp + UpdateOverrideValue. Path must be in list(\"overridable_properties\", op). Values: number, boolean, enum name, string, {x,y,z}, {p,y,r}. {set, op, all_edited=true} snapshots every non-default property; all=true every property."),
			  TEXT("{set, op, property, value, value_string, settings_struct} | {set, op, num_overrides} | nil") },
			{ TEXT("rtg:remove_override({set=, op=, property=?})"),
			  TEXT("UE 5.8+: remove one property override (RemovePropertyOverrideFromOp) or, without property, every override of the op in that set (RemoveOpOverrides). Alias: remove(\"override\", {...})."),
			  TEXT("true | nil") },
			{ TEXT("rtg:clear_override_set(name)"),
			  TEXT("UE 5.8+: remove every op override from the set, keeping the set (RemoveAllPropertyOverridesFromSet)."),
			  TEXT("true | nil") },
			{ TEXT("rtg:duplicate_override_set(name)"),
			  TEXT("UE 5.8+: duplicate a set including its overrides, parent and active flag (DuplicateRetargetOverrideSet)."),
			  TEXT("string new unique name | nil") },
			{ TEXT("rtg:run_batch_retarget({source=string | assets={...}, output=string?, target_path=string?, search=, replace=, prefix=, suffix=, use_source_path=bool, include_references=bool, overwrite=bool, retain_additive=bool, override_sets={names}?})"),
			  TEXT("Batch duplicate + retarget animation assets through the engine (UE 5.8: UIKRetargetBatchOperation::RunBatchRetarget with override sets validated against the asset; UE 5.5-5.7: RunRetarget(Context) with the same naming/path rules, override_sets refused). Saves every output. Alias: rtg:retarget_batch(params)."),
			  TEXT("{count, assets={{path, package, class, disk_path, saved, ...}}, source_mesh, target_mesh, retargeter, engine_path, override_sets} | nil") },
			{ TEXT("rtg:info()"),
			  TEXT("Asset summary; adds override_sets_supported, num_override_sets, override_sets (names) and active_override_sets (bActiveByDefault) on UE 5.8+."),
			  TEXT("table") },
		};
		return Docs;
	}
}

#endif // WITH_NSAI_IKRIG_INTEGRATION
