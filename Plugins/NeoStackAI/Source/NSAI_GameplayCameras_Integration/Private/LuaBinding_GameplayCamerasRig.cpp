#ifndef WITH_NSAI_GAMEPLAYCAMERAS_INTEGRATION
#define WITH_NSAI_GAMEPLAYCAMERAS_INTEGRATION 0
#endif
#if WITH_NSAI_GAMEPLAYCAMERAS_INTEGRATION
// Copyright 2026 Betide Studio. All Rights Reserved.
//
// _enrich_camera_rig / _enrich_camera_shake: graph-shaped verbs on the asset handle.
// The camera rig node tree has no UEdGraph unless the asset editor is open
// (SCameraRigAssetEditor.cpp:75-77), so every verb edits the object tree directly through
// IObjectTreeGraphRootObject and reflected link properties, mirroring what the editor's
// UObjectTreeGraphSchema does (ObjectTreeGraphSchema.cpp:842-930, 1224-1234).

#include "GameplayCamerasExtensionBinding.h"
#include "GameplayCamerasLuaHelpers.h"

#include "Core/BlendCameraNode.h"
#include "Core/CameraNode.h"
#include "Core/CameraRigAsset.h"
#include "Core/CameraRigTransition.h"
#include "Core/CameraShakeAsset.h"
#include "Core/ShakeCameraNode.h"
#include "Core/CameraObjectInterfaceParameterDefinition.h"
#include "Core/CameraVariableTableFwd.h"
#include "Core/ObjectTreeGraphObject.h"
#include "Nodes/Blends/SimpleBlendCameraNode.h"

#include "Editor.h"
#include "GameplayTagContainer.h"
#include "GameplayTagsManager.h"
#include "ScopedTransaction.h"
#include "UObject/Package.h"

namespace
{

FString VariableTypeName(ECameraVariableType Type)
{
	if (const UEnum* Enum = StaticEnum<ECameraVariableType>())
	{
		return Enum->GetNameStringByValue(static_cast<int64>(Type));
	}
	return TEXT("Unknown");
}

sol::table DescribeNode(sol::state_view Lua, const NSAIGameplayCameras::FGraphContext& Ctx, UObject* Node)
{
	using namespace NSAIGameplayCameras;
	using namespace NSAIGameplayCamerasLua;
	sol::table Entry = Lua.create_table();
	Entry["id"] = Utf8(GetObjectId(Node));
	Entry["class"] = Utf8(Node->GetClass()->GetPathName());
	Entry["alias"] = Utf8(CameraNodeAlias(Node->GetClass()));
	Entry["is_root"] = (Node == Ctx.RootAsset);
	if (const UCameraNode* CameraNode = Cast<UCameraNode>(Node))
	{
		Entry["enabled"] = CameraNode->bIsEnabled;
	}
	int32 X = 0, Y = 0;
	if (GetNodePosition(Ctx, Node, X, Y))
	{
		sol::table Pos = Lua.create_table();
		Pos["x"] = X; Pos["y"] = Y;
		Entry["position"] = Pos;
	}
	const FString Comment = GetNodeComment(Ctx, Node);
	if (!Comment.IsEmpty()) Entry["comment"] = Utf8(Comment);
	UObject* Parent = nullptr;
	FChildLink Link;
	if (FindParentLink(Ctx, Node, Parent, Link))
	{
		Entry["parent_id"] = Utf8(Parent == Ctx.RootAsset ? FString(TEXT("root")) : GetObjectId(Parent));
		Entry["parent_property"] = Utf8(Link.PropertyName);
		if (Link.Index != INDEX_NONE) Entry["index"] = Link.Index;
	}
	Entry["registered"] = IsRegistered(Ctx, Node);
	return Entry;
}

sol::table DescribeTree(sol::state_view Lua, const NSAIGameplayCameras::FGraphContext& Ctx, UObject* Node, TSet<UObject*>& Visited)
{
	using namespace NSAIGameplayCameras;
	using namespace NSAIGameplayCamerasLua;
	sol::table Entry = Lua.create_table();
	if (!Node) return Entry;
	Entry["id"] = Utf8(Node == Ctx.RootAsset ? FString(TEXT("root")) : GetObjectId(Node));
	Entry["class"] = Utf8(Node->GetClass()->GetPathName());
	Entry["alias"] = Utf8(CameraNodeAlias(Node->GetClass()));
	if (const UCameraNode* CameraNode = Cast<UCameraNode>(Node))
	{
		Entry["enabled"] = CameraNode->bIsEnabled;
	}
	if (Visited.Contains(Node))
	{
		Entry["cycle"] = true;
		return Entry;
	}
	Visited.Add(Node);
	TArray<FChildLink> Children;
	GetChildLinks(Ctx, Node, Children);
	sol::table ChildList = Lua.create_table();
	int32 Index = 1;
	for (const FChildLink& Child : Children)
	{
		sol::table Slot = Lua.create_table();
		Slot["property"] = Utf8(Child.PropertyName);
		if (Child.Index != INDEX_NONE) Slot["index"] = Child.Index;
		if (Child.Child)
		{
			Slot["node"] = DescribeTree(Lua, Ctx, Child.Child, Visited);
		}
		ChildList[Index++] = Slot;
	}
	Entry["children"] = ChildList;
	Visited.Remove(Node);
	return Entry;
}

sol::table DescribeTransitions(sol::state_view Lua, const NSAIGameplayCameras::FGraphContext& Ctx, const TArray<TObjectPtr<UCameraRigTransition>>& Transitions, const TCHAR* Direction, sol::table& List, int32& Index)
{
	using namespace NSAIGameplayCameras;
	using namespace NSAIGameplayCamerasLua;
	for (const TObjectPtr<UCameraRigTransition>& Transition : Transitions)
	{
		if (!Transition) continue;
		sol::table Entry = Lua.create_table();
		Entry["id"] = Utf8(GetObjectId(Transition));
		Entry["direction"] = Utf8(Direction);
		Entry["blend_class"] = Transition->Blend ? Utf8(Transition->Blend->GetClass()->GetPathName()) : std::string();
		Entry["blend_id"] = Transition->Blend ? Utf8(GetObjectId(Transition->Blend)) : std::string();
		sol::table Conditions = Lua.create_table();
		int32 CondIndex = 1;
		for (const TObjectPtr<UCameraRigTransitionCondition>& Condition : Transition->Conditions)
		{
			if (!Condition) continue;
			sol::table C = Lua.create_table();
			C["id"] = Utf8(GetObjectId(Condition));
			C["class"] = Utf8(Condition->GetClass()->GetPathName());
			Conditions[CondIndex++] = C;
		}
		Entry["conditions"] = Conditions;
#if !UE_VERSION_OLDER_THAN(5, 8, 0)
		Entry["freeze_previous"] = Transition->bFreezePreviousCameraRigs; // 5.8: transitions can freeze the outgoing rigs
#endif
		Entry["allow_merging"] = Transition->bAllowCameraRigMerging;
		List[Index++] = Entry;
	}
	return List;
}

sol::table DescribeParameters(sol::state_view Lua, const UBaseCameraObject* Object)
{
	using namespace NSAIGameplayCamerasLua;
	sol::table List = Lua.create_table();
	if (!Object) return List;
	int32 Index = 1;
	for (const FCameraObjectInterfaceParameterDefinition& Definition : Object->GetParameterDefinitions())
	{
		sol::table Entry = Lua.create_table();
		Entry["name"] = Utf8(Definition.ParameterName.ToString());
		Entry["type"] = Utf8(VariableTypeName(Definition.VariableType));
		Entry["guid"] = Utf8(Definition.ParameterGuid.ToString());
		List[Index++] = Entry;
	}
	return List;
}

/**
 * Stages every key of a configure() table for one node. Handles enabled/comment/x/y specially,
 * {value=,variable=} sub-keys for camera parameters, and refuses the whole call on the first bad key.
 */
bool StageNodeConfigure(const NSAIGameplayCameras::FGraphContext& Ctx, UObject* Node, const sol::table& Opts, TArray<NSAIGameplayCameras::FStagedEdit>& Edits,
	TOptional<FString>& OutComment, TOptional<TPair<int32, int32>>& OutPosition, FString& Error)
{
	using namespace NSAIGameplayCameras;
	using namespace NSAIGameplayCamerasLua;
	UClass* Class = Node->GetClass();
	UObject* Probe = NewObject<UObject>(GetTransientPackage(), Class, NAME_None, RF_Transient);
	// Seed the probe with the live values so partial struct imports keep untouched members.
	for (TFieldIterator<FProperty> It(Class); It; ++It)
	{
		if (!It->HasAnyPropertyFlags(CPF_Transient))
		{
			It->CopyCompleteValue_InContainer(Probe, Node);
		}
	}
	int32 X = 0, Y = 0;
	GetNodePosition(Ctx, Node, X, Y);
	bool bPositionChanged = false;
	for (const auto& Pair : Opts)
	{
		if (!Pair.first.is<std::string>())
		{
			Error = TEXT("configure() keys must be property names");
			return false;
		}
		const FString Key = NeoLuaStr::ToFString(Pair.first.as<std::string>());
		const sol::object Value = Pair.second;
		if (Key.Equals(TEXT("enabled"), ESearchCase::IgnoreCase))
		{
			if (!Value.is<bool>()) { Error = TEXT("enabled expects a boolean"); return false; }
			FStagedEdit Edit;
			if (!StageEdit(Ctx, Class, Probe, TEXT("bIsEnabled"), FString(), Value.as<bool>() ? TEXT("True") : TEXT("False"), Edit, Error)) return false;
			Edits.Add(Edit);
			continue;
		}
		if (Key.Equals(TEXT("comment"), ESearchCase::IgnoreCase))
		{
			if (!Value.is<std::string>()) { Error = TEXT("comment expects a string"); return false; }
			OutComment = NeoLuaStr::ToFString(Value.as<std::string>());
			continue;
		}
		if (Key.Equals(TEXT("x"), ESearchCase::IgnoreCase) || Key.Equals(TEXT("y"), ESearchCase::IgnoreCase))
		{
			if (!Value.is<double>() || !FMath::IsFinite(Value.as<double>())) { Error = Key + TEXT(" expects a finite number"); return false; }
			if (Key.Equals(TEXT("x"), ESearchCase::IgnoreCase)) X = FMath::RoundToInt32(Value.as<double>());
			else Y = FMath::RoundToInt32(Value.as<double>());
			bPositionChanged = true;
			continue;
		}
		FString SubProperty;
		FString Text;
		if (Value.is<sol::table>() && (Value.as<sol::table>()["value"].valid() || Value.as<sol::table>()["variable"].valid()))
		{
			sol::table Param = Value.as<sol::table>();
			sol::object ParamValue = Param["value"];
			sol::object ParamVariable = Param["variable"];
			if (ParamVariable.valid() && !ParamVariable.is<sol::lua_nil_t>())
			{
				if (ParamValue.valid() && !ParamValue.is<sol::lua_nil_t>())
				{
					Error = FString::Printf(TEXT("'%s': pass either value or variable, not both"), *Key);
					return false;
				}
				SubProperty = TEXT("Variable");
				if (ParamVariable.is<bool>() && !ParamVariable.as<bool>())
				{
					Text = TEXT("None");
				}
				else
				{
					const FString VariablePath = AssetPathFromLua(ParamVariable);
					UObject* Variable = VariablePath.IsEmpty() ? nullptr : NeoLuaAsset::Resolve<UObject>(VariablePath);
					if (!Variable)
					{
						Error = FString::Printf(TEXT("'%s': camera variable '%s' not found"), *Key, *VariablePath);
						return false;
					}
					Text = Variable->GetPathName();
				}
			}
			else
			{
				SubProperty = TEXT("Value");
				if (!LuaValueToText(ParamValue, Text, Error)) { Error = FString::Printf(TEXT("'%s': %s"), *Key, *Error); return false; }
			}
		}
		else if (!LuaValueToText(Value, Text, Error))
		{
			Error = FString::Printf(TEXT("'%s': %s"), *Key, *Error);
			return false;
		}
		FStagedEdit Edit;
		if (!StageEdit(Ctx, Class, Probe, Key, SubProperty, Text, Edit, Error)) return false;
		Edits.Add(Edit);
	}
	if (bPositionChanged)
	{
		OutPosition = TPair<int32, int32>(X, Y);
	}
	return true;
}

bool ReadGameplayTags(const sol::object& Value, FGameplayTagContainer& Out, FString& Error)
{
	if (!Value.is<sol::table>())
	{
		Error = TEXT("tags expects a list of tag names");
		return false;
	}
	const UGameplayTagsManager& Manager = UGameplayTagsManager::Get();
	for (const auto& Pair : Value.as<sol::table>())
	{
		if (!Pair.second.is<std::string>())
		{
			Error = TEXT("tags must be strings");
			return false;
		}
		const FString TagName = NeoLuaStr::ToFString(Pair.second.as<std::string>());
		const FGameplayTag Tag = Manager.RequestGameplayTag(FName(*TagName), false);
		if (!Tag.IsValid())
		{
			Error = FString::Printf(TEXT("gameplay tag '%s' is not registered"), *TagName);
			return false;
		}
		Out.AddTag(Tag);
	}
	return true;
}

struct FHandleSpec
{
	TWeakObjectPtr<UObject> Asset;
	bool bShake = false;
	const TCHAR* Kind() const { return bShake ? TEXT("shake") : TEXT("rig"); }
};

UObject* ResolveHandleAsset(const FHandleSpec& Spec, sol::state_view Lua, FLuaSessionData& Session, const TCHAR* Verb, sol::table& OutError)
{
	using namespace NSAIGameplayCamerasLua;
	UObject* Asset = Spec.Asset.Get();
	if (!Asset)
	{
		OutError = NSAIGameplayCamerasLua::MakeError(Lua, Session, Verb, TEXT("asset no longer valid; call open_asset() again"));
	}
	return Asset;
}

FString OptString(const sol::table& Opts, const char* Key)
{
	sol::object V = Opts[Key];
	return V.is<std::string>() ? NeoLuaStr::ToFString(V.as<std::string>()) : FString();
}

TOptional<int32> OptIndex(const sol::table& Opts, const char* Key)
{
	sol::object V = Opts[Key];
	if (V.is<double>()) return FMath::RoundToInt32(V.as<double>());
	return TOptional<int32>();
}

int32 OptInt(const sol::table& Opts, const char* Key, int32 Default)
{
	sol::object V = Opts[Key];
	return V.is<double>() ? FMath::RoundToInt32(V.as<double>()) : Default;
}

/**
 * connect/disconnect take an optional slot index before the opts table. Slot 4 may therefore be a
 * number (index), a table (opts, with no index) or nil; anything else is refused instead of being
 * silently dropped.
 */
bool ReadIndexOrOpts(sol::state_view Lua, const sol::object& IndexOrOpts, const sol::optional<sol::table>& OptsOpt,
	sol::optional<int32>& OutIndex, sol::table& OutOpts, FString& Error)
{
	OutIndex = sol::nullopt;
	OutOpts = OptsOpt.value_or(Lua.create_table());
	if (!IndexOrOpts.valid() || IndexOrOpts.is<sol::lua_nil_t>()) return true;
	if (IndexOrOpts.is<double>())
	{
		const double D = IndexOrOpts.as<double>();
		if (!FMath::IsFinite(D) || D != FMath::FloorToDouble(D)) { Error = TEXT("index must be an integer"); return false; }
		OutIndex = static_cast<int32>(D);
		return true;
	}
	if (IndexOrOpts.is<sol::table>())
	{
		if (OptsOpt.has_value()) { Error = TEXT("index must be a number when an opts table follows it"); return false; }
		OutOpts = IndexOrOpts.as<sol::table>();
		return true;
	}
	Error = TEXT("index must be a number (or pass the opts table in its place)");
	return false;
}

sol::table BuildOutcomeToTable(sol::state_view Lua, const NSAIGameplayCameras::FBuildOutcome& Outcome)
{
	using namespace NSAIGameplayCameras;
	using namespace NSAIGameplayCamerasLua;
	sol::table Result = Lua.create_table();
	Result["ok"] = Outcome.bOk;
	Result["status"] = Utf8(Outcome.Status);
	if (!Outcome.Error.IsEmpty()) Result["error"] = Utf8(Outcome.Error);
	sol::table Messages = Lua.create_table();
	int32 Index = 1;
	for (const FBuildMessage& Message : Outcome.Messages)
	{
		sol::table M = Lua.create_table();
		M["severity"] = Utf8(Message.Severity);
		M["text"] = Utf8(Message.Text);
		if (!Message.ObjectPath.IsEmpty()) M["object"] = Utf8(Message.ObjectPath);
		Messages[Index++] = M;
	}
	Result["messages"] = Messages;
	return Result;
}

void BindGraphHandle(sol::table& AssetObj, const FHandleSpec Spec, FLuaSessionData& Session)
{
	using namespace NSAIGameplayCameras;
	using namespace NSAIGameplayCamerasLua;
	// ---- help ----
	AssetObj["_help_text"] = Spec.bShake
		? "CameraShakeAsset enrichment (read + write).\n"
		  "info() — root node, blend in/out, single_instance, build status, node count, parameters\n"
		  "list(\"nodes\") — flat node list {id, class, alias, enabled, parent_id, parent_property, index, position, comment}\n"
		  "list(\"tree\") — nested tree from RootNode via GetChildren links\n"
		  "list(\"parameters\") — exposed interface parameters\n"
		  "list(\"properties\", {id=}) — settable properties of a node (camera parameters show value + variable)\n"
		  "add(\"node\", {class=\"PerlinNoiseLocationShake\", parent=\"root\"|id, property=\"RootNode\"|\"Shakes\"|..., index=, x=, y=, properties={...}}) -> {ok, id, class}\n"
		  "connect(parent_id|\"root\", property, child_id, index?, {insert=bool}) / disconnect(parent_id, property, index?)\n"
		  "configure(id, {Prop=value | Prop={value=,variable=path}, enabled=, comment=, x=, y=})\n"
		  "configure(\"shake\", {single_instance=bool, <EditAnywhere property>=value})\n"
		  "remove(id) -> {ok, removed_links}\n"
		  "build() -> {ok, status, messages}\n"
		: "CameraRigAsset enrichment (read + write).\n"
		  "info() — root node, node count, build status, tags, initial orientation, transitions, parameters\n"
		  "list(\"nodes\") — flat node list {id, class, alias, enabled, parent_id, parent_property, index, position, comment}\n"
		  "list(\"tree\") — nested tree from RootNode via GetChildren links\n"
		  "list(\"transitions\") — enter/exit transitions {id, direction, blend_class, conditions}\n"
		  "list(\"parameters\") — exposed interface parameters\n"
		  "list(\"properties\", {id=}) — settable properties of a node (camera parameters show value + variable)\n"
		  "add(\"node\", {class=\"Offset\"|\"Sequence\"|\"/Script/GameplayCameras.OffsetCameraNode\", parent=\"root\"|id, property=\"RootNode\"|\"Children\"|..., index=, x=, y=, properties={...}, graph=\"nodes\"|\"transitions\"}) -> {ok, id, class}\n"
		  "add(\"transition\", {direction=\"enter\"|\"exit\", blend=\"SmoothBlend\", properties={...}, x=, y=}) -> {ok, id, blend_id}\n"
		  "connect(parent_id|\"root\", property, child_id, index?, {insert=bool, graph=}) / disconnect(parent_id, property, index?, {graph=})\n"
		  "configure(id, {Prop=value | Prop={value=,variable=path}, enabled=, comment=, x=, y=})\n"
		  "configure(\"rig\", {tags={\"Camera.Rig.X\"}, initial_orientation=\"None\"|\"ContextYawPitch\"|..., <EditAnywhere property>=value})\n"
		  "remove(id, {graph=}) -> {ok, removed_links}\n"
		  "build() -> {ok, status, messages}\n"
		  "Node ids are object names inside the rig (list(\"nodes\")[i].id); \"root\" is the asset itself.\n";

	// ---- info ----
	AssetObj.set_function("info", [Spec, &Session](sol::table /*self*/, sol::this_state S) -> sol::object
	{
		sol::state_view Lua(S);
		sol::table Err;
		UObject* Asset = ResolveHandleAsset(Spec, Lua, Session, TEXT("info"), Err);
		if (!Asset) return Err;
		FGraphContext Ctx; FString Error;
		if (!MakeGraphContext(Asset, FString(), Ctx, Error)) return NSAIGameplayCamerasLua::MakeError(Lua, Session, TEXT("info"), Error);
		sol::table Result = MakeOk(Lua);
		Result["path"] = Utf8(Asset->GetPathName());
		Result["class"] = Utf8(Asset->GetClass()->GetPathName());
		Result["build_status"] = Utf8(BuildStatusName(Asset));
		TArray<UObject*> Registered; CollectGraphObjects(Ctx, Registered);
		TArray<UObject*> Reachable; CollectReachableObjects(Ctx, Reachable);
		Result["node_count"] = Registered.Num();
		Result["reachable_count"] = Reachable.Num();
		if (UCameraRigAsset* Rig = Cast<UCameraRigAsset>(Asset))
		{
			Result["root_node"] = Rig->RootNode ? sol::make_object(Lua, Utf8(GetObjectId(Rig->RootNode))) : sol::make_object(Lua, sol::lua_nil);
			Result["guid"] = Utf8(Rig->GetGuid().ToString());
			sol::table Tags = Lua.create_table();
			int32 TagIndex = 1;
			for (auto TagIt = Rig->GameplayTags.CreateConstIterator(); TagIt; ++TagIt) Tags[TagIndex++] = Utf8(TagIt->ToString());
			Result["tags"] = Tags;
			if (const UEnum* OrientationEnum = StaticEnum<ECameraRigInitialOrientation>())
			{
				Result["initial_orientation"] = Utf8(OrientationEnum->GetNameStringByValue(static_cast<int64>(Rig->InitialOrientation)));
			}
			Result["enter_transitions"] = Rig->EnterTransitions.Num();
			Result["exit_transitions"] = Rig->ExitTransitions.Num();
			Result["parameters"] = DescribeParameters(Lua, Rig);
		}
		else if (UCameraShakeAsset* Shake = Cast<UCameraShakeAsset>(Asset))
		{
			Result["root_node"] = Shake->RootNode ? sol::make_object(Lua, Utf8(GetObjectId(Shake->RootNode))) : sol::make_object(Lua, sol::lua_nil);
			Result["blend_in"] = Shake->BlendIn ? sol::make_object(Lua, Utf8(GetObjectId(Shake->BlendIn))) : sol::make_object(Lua, sol::lua_nil);
			Result["blend_out"] = Shake->BlendOut ? sol::make_object(Lua, Utf8(GetObjectId(Shake->BlendOut))) : sol::make_object(Lua, sol::lua_nil);
			Result["single_instance"] = Shake->bIsSingleInstance;
			Result["guid"] = Utf8(Shake->GetGuid().ToString());
			Result["parameters"] = DescribeParameters(Lua, Shake);
		}
		Session.Log(FString::Printf(TEXT("[OK] %s:info -> %d nodes, build %s"), Spec.Kind(), Registered.Num(), *BuildStatusName(Asset)));
		return Result;
	});

	// ---- list ----
	AssetObj.set_function("list", [Spec, &Session](sol::table /*self*/, const std::string& KindStr, sol::optional<sol::table> OptsOpt, sol::this_state S) -> sol::object
	{
		sol::state_view Lua(S);
		sol::table Err;
		UObject* Asset = ResolveHandleAsset(Spec, Lua, Session, TEXT("list"), Err);
		if (!Asset) return Err;
		const FString Kind = NeoLuaStr::ToFString(KindStr).ToLower();
		sol::table Opts = OptsOpt.value_or(Lua.create_table());
		FString Error;
		if (Kind == TEXT("nodes") || Kind == TEXT("tree") || Kind == TEXT("properties"))
		{
			FGraphContext Ctx;
			if (!MakeGraphContext(Asset, OptString(Opts, "graph"), Ctx, Error)) return NSAIGameplayCamerasLua::MakeError(Lua, Session, TEXT("list"), Error);
			if (Kind == TEXT("nodes"))
			{
				TArray<UObject*> Objects; CollectReachableObjects(Ctx, Objects);
				sol::table List = Lua.create_table();
				int32 Index = 1;
				for (UObject* Object : Objects) List[Index++] = DescribeNode(Lua, Ctx, Object);
				Session.Log(FString::Printf(TEXT("[OK] %s:list(\"nodes\") -> %d"), Spec.Kind(), Objects.Num()));
				return List;
			}
			if (Kind == TEXT("tree"))
			{
				TSet<UObject*> Visited;
				sol::table Tree = DescribeTree(Lua, Ctx, Asset, Visited);
				Session.Log(FString::Printf(TEXT("[OK] %s:list(\"tree\")"), Spec.Kind()));
				return Tree;
			}
			const FString Id = OptString(Opts, "id");
			UObject* Node = Id.IsEmpty() ? Asset : FindGraphObject(Ctx, Id);
			if (!Node) return NSAIGameplayCamerasLua::MakeError(Lua, Session, TEXT("list"), FString::Printf(TEXT("node '%s' not found"), *Id));
			return DescribeSettableProperties(Lua, Ctx, Node);
		}
		if (Kind == TEXT("transitions"))
		{
			UCameraRigAsset* Rig = Cast<UCameraRigAsset>(Asset);
			if (!Rig) return NSAIGameplayCamerasLua::MakeError(Lua, Session, TEXT("list"), TEXT("camera shakes have no transitions"));
			FGraphContext Ctx;
			if (!MakeGraphContext(Asset, TEXT("transitions"), Ctx, Error)) return NSAIGameplayCamerasLua::MakeError(Lua, Session, TEXT("list"), Error);
			sol::table List = Lua.create_table();
			int32 Index = 1;
			DescribeTransitions(Lua, Ctx, Rig->EnterTransitions, TEXT("enter"), List, Index);
			DescribeTransitions(Lua, Ctx, Rig->ExitTransitions, TEXT("exit"), List, Index);
			Session.Log(FString::Printf(TEXT("[OK] rig:list(\"transitions\") -> %d"), Index - 1));
			return List;
		}
		if (Kind == TEXT("parameters"))
		{
			return DescribeParameters(Lua, Cast<UBaseCameraObject>(Asset));
		}
		if (Kind == TEXT("node_types"))
		{
			sol::protected_function NodeTypes = Lua["camera_node_types"];
			if (NodeTypes.valid())
			{
				sol::protected_function_result R = NodeTypes(Opts);
				if (R.valid()) return R.get<sol::object>();
			}
		}
		return NSAIGameplayCamerasLua::MakeError(Lua, Session, TEXT("list"), FString::Printf(TEXT("unknown list kind '%s' (nodes, tree, transitions, parameters, properties, node_types)"), *Kind));
	});

	// ---- add ----
	AssetObj.set_function("add", [Spec, &Session](sol::table /*self*/, const std::string& KindStr, sol::optional<sol::table> OptsOpt, sol::this_state S) -> sol::object
	{
		sol::state_view Lua(S);
		sol::table Err;
		UObject* Asset = ResolveHandleAsset(Spec, Lua, Session, TEXT("add"), Err);
		if (!Asset) return Err;
		const FString Kind = NeoLuaStr::ToFString(KindStr).ToLower();
		sol::table Opts = OptsOpt.value_or(Lua.create_table());
		FString Error;
		const int32 X = OptInt(Opts, "x", 0);
		const int32 Y = OptInt(Opts, "y", 0);

		if (Kind == TEXT("node"))
		{
			FGraphContext Ctx;
			if (!MakeGraphContext(Asset, OptString(Opts, "graph"), Ctx, Error)) return NSAIGameplayCamerasLua::MakeError(Lua, Session, TEXT("add(\"node\")"), Error);
			const FString ClassName = OptString(Opts, "class");
			if (ClassName.IsEmpty()) return NSAIGameplayCamerasLua::MakeError(Lua, Session, TEXT("add(\"node\")"), TEXT("class is required (alias like 'Offset', 'Sequence', or a /Script path)"));
			UClass* NodeClass = (Ctx.Kind == EGraphKind::RigNodeTree || Ctx.Kind == EGraphKind::ShakeNodeTree)
				? ResolveCameraNodeClass(ClassName, Error)
				: ResolveClass(ClassName, UObject::StaticClass(), TEXT("CameraNode"), Error);
			if (!NodeClass) return NSAIGameplayCamerasLua::MakeError(Lua, Session, TEXT("add(\"node\")"), Error);
			if (!IsConnectableClass(Ctx, NodeClass) || NodeClass->IsChildOf(UCameraRigAsset::StaticClass()) || NodeClass->IsChildOf(UCameraShakeAsset::StaticClass()))
			{
				return NSAIGameplayCamerasLua::MakeError(Lua, Session, TEXT("add(\"node\")"), FString::Printf(
					TEXT("%s cannot be placed in the %s graph (blend nodes belong to transitions; shake graphs accept shake nodes and fixed-time blends)"),
					*NodeClass->GetName(), GraphKindName(Ctx.Kind)));
			}
			// Parent link (optional). Default property: RootNode for the asset, first link otherwise.
			UObject* Parent = nullptr;
			FLinkProperty Link;
			const FString ParentId = OptString(Opts, "parent");
			FString PropertyName = OptString(Opts, "property");
			if (!ParentId.IsEmpty())
			{
				Parent = FindGraphObject(Ctx, ParentId);
				if (!Parent) return NSAIGameplayCamerasLua::MakeError(Lua, Session, TEXT("add(\"node\")"), FString::Printf(TEXT("parent '%s' not found"), *ParentId));
				if (PropertyName.IsEmpty())
				{
					TArray<FLinkProperty> Links;
					GetLinkProperties(Ctx, Parent->GetClass(), Links);
					for (const FLinkProperty& Candidate : Links)
					{
						if (NodeClass->IsChildOf(Candidate.TargetClass)) { Link = Candidate; PropertyName = Candidate.Property->GetName(); break; }
					}
					if (PropertyName.IsEmpty()) return NSAIGameplayCamerasLua::MakeError(Lua, Session, TEXT("add(\"node\")"), FString::Printf(TEXT("%s has no connectable property accepting %s; pass property="), *Parent->GetClass()->GetName(), *NodeClass->GetName()));
				}
				else if (!FindLinkProperty(Ctx, Parent, PropertyName, Link, Error))
				{
					return NSAIGameplayCamerasLua::MakeError(Lua, Session, TEXT("add(\"node\")"), Error);
				}
				if (!NodeClass->IsChildOf(Link.TargetClass))
				{
					return NSAIGameplayCamerasLua::MakeError(Lua, Session, TEXT("add(\"node\")"), FString::Printf(TEXT("%s.%s expects a %s, %s is not one"), *Parent->GetClass()->GetName(), *PropertyName, *Link.TargetClass->GetName(), *NodeClass->GetName()));
				}
			}
			const TOptional<int32> Index = OptIndex(Opts, "index");
			const bool bInsert = Opts["insert"].is<bool>() ? Opts["insert"].get<bool>() : false;
			if (Index.IsSet() && !Link.IsArray() && Parent)
			{
				return NSAIGameplayCamerasLua::MakeError(Lua, Session, TEXT("add(\"node\")"), FString::Printf(TEXT("%s is a single link; index only applies to array links"), *PropertyName));
			}
			// Stage properties on a transient probe before anything is created.
			TArray<FStagedEdit> Edits;
			sol::object PropertiesObj = Opts["properties"];
			if (PropertiesObj.valid() && !PropertiesObj.is<sol::lua_nil_t>())
			{
				if (!PropertiesObj.is<sol::table>()) return NSAIGameplayCamerasLua::MakeError(Lua, Session, TEXT("add(\"node\")"), TEXT("properties must be a table"));
				UObject* Probe = NewObject<UObject>(GetTransientPackage(), NodeClass, NAME_None, RF_Transient);
				TOptional<FString> Comment; TOptional<TPair<int32, int32>> Position;
				if (!StageNodeConfigure(Ctx, Probe, PropertiesObj.as<sol::table>(), Edits, Comment, Position, Error))
				{
					return NSAIGameplayCamerasLua::MakeError(Lua, Session, TEXT("add(\"node\")"), Error);
				}
			}
			if (!Session.EnsureAssetEditable(Asset, TEXT("camera add node"))) return NSAIGameplayCamerasLua::MakeError(Lua, Session, TEXT("add(\"node\")"), Session.EditAccessFailure);

			const FScopedTransaction Transaction(NSLOCTEXT("NSAI", "GCAddNode", "Gameplay Cameras: Add Node"));
			UObject* Node = CreateGraphObject(Ctx, NodeClass, X, Y);
			if (!Node) return NSAIGameplayCamerasLua::MakeError(Lua, Session, TEXT("add(\"node\")"), TEXT("failed to create the node"));
			ApplyEdits(Node, Edits);
			if (Parent && !SetLink(Parent, Link, Node, Index, bInsert, Error))
			{
				// Validation above covers every refusal SetLink can raise; keep the node registered but report.
				return NSAIGameplayCamerasLua::MakeError(Lua, Session, TEXT("add(\"node\")"), Error);
			}
			sol::table Result = MakeOk(Lua);
			Result["id"] = Utf8(GetObjectId(Node));
			Result["class"] = Utf8(NodeClass->GetPathName());
			Result["alias"] = Utf8(CameraNodeAlias(NodeClass));
			if (Parent) { Result["parent_id"] = Utf8(Parent == Asset ? FString(TEXT("root")) : GetObjectId(Parent)); Result["property"] = Utf8(PropertyName); }
			Session.Log(FString::Printf(TEXT("[OK] %s:add(\"node\") -> %s (%s)%s"), Spec.Kind(), *GetObjectId(Node), *NodeClass->GetName(),
				Parent ? *FString::Printf(TEXT(" linked to %s.%s"), *GetObjectId(Parent), *PropertyName) : TEXT("")));
			return Result;
		}

		if (Kind == TEXT("transition"))
		{
			UCameraRigAsset* Rig = Cast<UCameraRigAsset>(Asset);
			if (!Rig) return NSAIGameplayCamerasLua::MakeError(Lua, Session, TEXT("add(\"transition\")"), TEXT("camera shakes have no transitions"));
			FGraphContext Ctx;
			if (!MakeGraphContext(Asset, TEXT("transitions"), Ctx, Error)) return NSAIGameplayCamerasLua::MakeError(Lua, Session, TEXT("add(\"transition\")"), Error);
			const FString Direction = OptString(Opts, "direction").ToLower();
			if (Direction != TEXT("enter") && Direction != TEXT("exit")) return NSAIGameplayCamerasLua::MakeError(Lua, Session, TEXT("add(\"transition\")"), TEXT("direction must be 'enter' or 'exit'"));
			UClass* BlendClass = nullptr;
			const FString BlendName = OptString(Opts, "blend");
			if (!BlendName.IsEmpty())
			{
				BlendClass = ResolveClass(BlendName, UBlendCameraNode::StaticClass(), TEXT("CameraNode"), Error);
				if (!BlendClass) return NSAIGameplayCamerasLua::MakeError(Lua, Session, TEXT("add(\"transition\")"), Error);
			}
			TArray<FStagedEdit> Edits;
			sol::object PropertiesObj = Opts["properties"];
			if (PropertiesObj.is<sol::table>())
			{
				UObject* Probe = NewObject<UObject>(GetTransientPackage(), UCameraRigTransition::StaticClass(), NAME_None, RF_Transient);
				TOptional<FString> Comment; TOptional<TPair<int32, int32>> Position;
				if (!StageNodeConfigure(Ctx, Probe, PropertiesObj.as<sol::table>(), Edits, Comment, Position, Error))
				{
					return NSAIGameplayCamerasLua::MakeError(Lua, Session, TEXT("add(\"transition\")"), Error);
				}
			}
			FLinkProperty ArrayLink, BlendLink;
			if (!FindLinkProperty(Ctx, Rig, Direction == TEXT("enter") ? TEXT("EnterTransitions") : TEXT("ExitTransitions"), ArrayLink, Error))
			{
				return NSAIGameplayCamerasLua::MakeError(Lua, Session, TEXT("add(\"transition\")"), Error);
			}
			if (!Session.EnsureAssetEditable(Asset, TEXT("camera add transition"))) return NSAIGameplayCamerasLua::MakeError(Lua, Session, TEXT("add(\"transition\")"), Session.EditAccessFailure);

			const FScopedTransaction Transaction(NSLOCTEXT("NSAI", "GCAddTransition", "Gameplay Cameras: Add Transition"));
			UObject* Transition = CreateGraphObject(Ctx, UCameraRigTransition::StaticClass(), X, Y);
			ApplyEdits(Transition, Edits);
			UObject* Blend = nullptr;
			if (BlendClass)
			{
				Blend = CreateGraphObject(Ctx, BlendClass, X + 300, Y);
				if (!FindLinkProperty(Ctx, Transition, TEXT("Blend"), BlendLink, Error) || !SetLink(Transition, BlendLink, Blend, TOptional<int32>(), false, Error))
				{
					return NSAIGameplayCamerasLua::MakeError(Lua, Session, TEXT("add(\"transition\")"), Error);
				}
			}
			if (!SetLink(Rig, ArrayLink, Transition, TOptional<int32>(), false, Error)) return NSAIGameplayCamerasLua::MakeError(Lua, Session, TEXT("add(\"transition\")"), Error);
			sol::table Result = MakeOk(Lua);
			Result["id"] = Utf8(GetObjectId(Transition));
			Result["direction"] = Utf8(Direction);
			if (Blend) Result["blend_id"] = Utf8(GetObjectId(Blend));
			Session.Log(FString::Printf(TEXT("[OK] rig:add(\"transition\") -> %s (%s%s)"), *GetObjectId(Transition), *Direction, Blend ? *FString::Printf(TEXT(", blend %s"), *BlendClass->GetName()) : TEXT("")));
			return Result;
		}
		return NSAIGameplayCamerasLua::MakeError(Lua, Session, TEXT("add"), FString::Printf(TEXT("unknown add kind '%s' (node, transition)"), *Kind));
	});

	// ---- connect / disconnect ----
	AssetObj.set_function("connect", [Spec, &Session](sol::table /*self*/, const std::string& ParentStr, const std::string& PropertyStr, const std::string& ChildStr, sol::object IndexOrOpts, sol::optional<sol::table> OptsOpt, sol::this_state S) -> sol::object
	{
		sol::state_view Lua(S);
		sol::table Err;
		UObject* Asset = ResolveHandleAsset(Spec, Lua, Session, TEXT("connect"), Err);
		if (!Asset) return Err;
		// Slot 4 is the optional index; a table there is the opts table (rig:connect(p, prop, c, {graph=})).
		sol::optional<int32> IndexOpt;
		sol::table Opts;
		FString Error;
		if (!ReadIndexOrOpts(Lua, IndexOrOpts, OptsOpt, IndexOpt, Opts, Error)) return NSAIGameplayCamerasLua::MakeError(Lua, Session, TEXT("connect"), Error);
		FGraphContext Ctx;
		if (!MakeGraphContext(Asset, OptString(Opts, "graph"), Ctx, Error)) return NSAIGameplayCamerasLua::MakeError(Lua, Session, TEXT("connect"), Error);
		UObject* Parent = FindGraphObject(Ctx, NeoLuaStr::ToFString(ParentStr));
		if (!Parent) return NSAIGameplayCamerasLua::MakeError(Lua, Session, TEXT("connect"), FString::Printf(TEXT("parent '%s' not found"), UTF8_TO_TCHAR(ParentStr.c_str())));
		UObject* Child = FindGraphObject(Ctx, NeoLuaStr::ToFString(ChildStr));
		if (!Child) return NSAIGameplayCamerasLua::MakeError(Lua, Session, TEXT("connect"), FString::Printf(TEXT("child '%s' not found"), UTF8_TO_TCHAR(ChildStr.c_str())));
		if (Child == Asset) return NSAIGameplayCamerasLua::MakeError(Lua, Session, TEXT("connect"), TEXT("the asset cannot be a child"));
		if (!Child->IsIn(Asset)) return NSAIGameplayCamerasLua::MakeError(Lua, Session, TEXT("connect"), TEXT("child belongs to another asset"));
		FLinkProperty Link;
		if (!FindLinkProperty(Ctx, Parent, NeoLuaStr::ToFString(PropertyStr), Link, Error)) return NSAIGameplayCamerasLua::MakeError(Lua, Session, TEXT("connect"), Error);
		if (!Child->GetClass()->IsChildOf(Link.TargetClass)) return NSAIGameplayCamerasLua::MakeError(Lua, Session, TEXT("connect"), FString::Printf(TEXT("%s expects a %s, %s is a %s"), *Link.Property->GetName(), *Link.TargetClass->GetName(), *GetObjectId(Child), *Child->GetClass()->GetName()));
		if (WouldCreateCycle(Ctx, Parent, Child)) return NSAIGameplayCamerasLua::MakeError(Lua, Session, TEXT("connect"), TEXT("connection would create a cycle"));
		TOptional<int32> Index;
		if (IndexOpt.has_value()) Index = IndexOpt.value();
		if (Index.IsSet() && !Link.IsArray()) return NSAIGameplayCamerasLua::MakeError(Lua, Session, TEXT("connect"), FString::Printf(TEXT("%s is a single link; index only applies to array links"), *Link.Property->GetName()));
		if (Index.IsSet())
		{
			// Range check before the transaction (index == Num appends, like SetLink).
			FScriptArrayHelper Helper(Link.ArrayProperty, Link.ArrayProperty->ContainerPtrToValuePtr<void>(Parent));
			if (Index.GetValue() < 0 || Index.GetValue() > Helper.Num()) return NSAIGameplayCamerasLua::MakeError(Lua, Session, TEXT("connect"), FString::Printf(TEXT("index %d out of range for %s (size %d)"), Index.GetValue(), *Link.Property->GetName(), Helper.Num()));
		}
		const bool bInsert = Opts["insert"].is<bool>() ? Opts["insert"].get<bool>() : false;
		if (!Session.EnsureAssetEditable(Asset, TEXT("camera connect"))) return NSAIGameplayCamerasLua::MakeError(Lua, Session, TEXT("connect"), Session.EditAccessFailure);
		const FScopedTransaction Transaction(NSLOCTEXT("NSAI", "GCConnect", "Gameplay Cameras: Connect Nodes"));
		if (!IsRegistered(Ctx, Child))
		{
			// A node that only lives in the tree (older assets) is re-registered like CollectAllObjects does.
			AsRootObject(Asset)->AddConnectableObject(Ctx.GraphName, Child);
		}
		if (!SetLink(Parent, Link, Child, Index, bInsert, Error)) return NSAIGameplayCamerasLua::MakeError(Lua, Session, TEXT("connect"), Error);
		Session.Log(FString::Printf(TEXT("[OK] %s:connect -> %s.%s <- %s"), Spec.Kind(), *GetObjectId(Parent), *Link.Property->GetName(), *GetObjectId(Child)));
		return MakeOk(Lua);
	});

	AssetObj.set_function("disconnect", [Spec, &Session](sol::table /*self*/, const std::string& ParentStr, const std::string& PropertyStr, sol::object IndexOrOpts, sol::optional<sol::table> OptsOpt, sol::this_state S) -> sol::object
	{
		sol::state_view Lua(S);
		sol::table Err;
		UObject* Asset = ResolveHandleAsset(Spec, Lua, Session, TEXT("disconnect"), Err);
		if (!Asset) return Err;
		sol::optional<int32> IndexOpt;
		sol::table Opts;
		FString Error;
		if (!ReadIndexOrOpts(Lua, IndexOrOpts, OptsOpt, IndexOpt, Opts, Error)) return NSAIGameplayCamerasLua::MakeError(Lua, Session, TEXT("disconnect"), Error);
		FGraphContext Ctx;
		if (!MakeGraphContext(Asset, OptString(Opts, "graph"), Ctx, Error)) return NSAIGameplayCamerasLua::MakeError(Lua, Session, TEXT("disconnect"), Error);
		UObject* Parent = FindGraphObject(Ctx, NeoLuaStr::ToFString(ParentStr));
		if (!Parent) return NSAIGameplayCamerasLua::MakeError(Lua, Session, TEXT("disconnect"), FString::Printf(TEXT("parent '%s' not found"), UTF8_TO_TCHAR(ParentStr.c_str())));
		FLinkProperty Link;
		if (!FindLinkProperty(Ctx, Parent, NeoLuaStr::ToFString(PropertyStr), Link, Error)) return NSAIGameplayCamerasLua::MakeError(Lua, Session, TEXT("disconnect"), Error);
		TOptional<int32> Index;
		if (Link.IsArray())
		{
			if (!IndexOpt.has_value()) return NSAIGameplayCamerasLua::MakeError(Lua, Session, TEXT("disconnect"), FString::Printf(TEXT("%s is an array link; pass the slot index"), *Link.Property->GetName()));
			Index = IndexOpt.value();
			FScriptArrayHelper Helper(Link.ArrayProperty, Link.ArrayProperty->ContainerPtrToValuePtr<void>(Parent));
			if (Index.GetValue() < 0 || Index.GetValue() >= Helper.Num()) return NSAIGameplayCamerasLua::MakeError(Lua, Session, TEXT("disconnect"), FString::Printf(TEXT("index %d out of range (size %d)"), Index.GetValue(), Helper.Num()));
		}
		if (!Session.EnsureAssetEditable(Asset, TEXT("camera disconnect"))) return NSAIGameplayCamerasLua::MakeError(Lua, Session, TEXT("disconnect"), Session.EditAccessFailure);
		const FScopedTransaction Transaction(NSLOCTEXT("NSAI", "GCDisconnect", "Gameplay Cameras: Disconnect Nodes"));
		if (!SetLink(Parent, Link, nullptr, Index, false, Error)) return NSAIGameplayCamerasLua::MakeError(Lua, Session, TEXT("disconnect"), Error);
		Session.Log(FString::Printf(TEXT("[OK] %s:disconnect -> %s.%s cleared"), Spec.Kind(), *GetObjectId(Parent), *Link.Property->GetName()));
		return MakeOk(Lua);
	});

	// ---- configure ----
	AssetObj.set_function("configure", [Spec, &Session](sol::table /*self*/, const std::string& IdStr, sol::table Opts, sol::this_state S) -> sol::object
	{
		sol::state_view Lua(S);
		sol::table Err;
		UObject* Asset = ResolveHandleAsset(Spec, Lua, Session, TEXT("configure"), Err);
		if (!Asset) return Err;
		FString Error;
		const FString Id = NeoLuaStr::ToFString(IdStr);
		const bool bAssetTarget = Id.Equals(TEXT("rig"), ESearchCase::IgnoreCase) || Id.Equals(TEXT("shake"), ESearchCase::IgnoreCase) || Id.Equals(TEXT("root"), ESearchCase::IgnoreCase);
		FGraphContext Ctx;
		if (!MakeGraphContext(Asset, OptString(Opts, "graph"), Ctx, Error)) return NSAIGameplayCamerasLua::MakeError(Lua, Session, TEXT("configure"), Error);
		UObject* Target = bAssetTarget ? Asset : FindGraphObject(Ctx, Id);
		if (!Target) return NSAIGameplayCamerasLua::MakeError(Lua, Session, TEXT("configure"), FString::Printf(TEXT("node '%s' not found"), *Id));

		// Asset-level convenience keys are consumed first, everything else is staged by reflection.
		sol::table Remaining = Lua.create_table();
		TOptional<FGameplayTagContainer> Tags;
		TOptional<bool> SingleInstance;
		for (const auto& Pair : Opts)
		{
			if (!Pair.first.is<std::string>()) return NSAIGameplayCamerasLua::MakeError(Lua, Session, TEXT("configure"), TEXT("keys must be strings"));
			const FString Key = NeoLuaStr::ToFString(Pair.first.as<std::string>());
			if (Key.Equals(TEXT("graph"), ESearchCase::IgnoreCase)) continue;
			if (bAssetTarget && (Key.Equals(TEXT("tags"), ESearchCase::IgnoreCase) || Key.Equals(TEXT("gameplay_tags"), ESearchCase::IgnoreCase)))
			{
				if (!Asset->IsA<UCameraRigAsset>()) return NSAIGameplayCamerasLua::MakeError(Lua, Session, TEXT("configure"), TEXT("only camera rigs carry gameplay tags"));
				FGameplayTagContainer Container;
				if (!ReadGameplayTags(Pair.second, Container, Error)) return NSAIGameplayCamerasLua::MakeError(Lua, Session, TEXT("configure"), Error);
				Tags = Container;
				continue;
			}
			if (bAssetTarget && Key.Equals(TEXT("initial_orientation"), ESearchCase::IgnoreCase))
			{
				Remaining["InitialOrientation"] = Pair.second;
				continue;
			}
			if (bAssetTarget && Key.Equals(TEXT("single_instance"), ESearchCase::IgnoreCase))
			{
				if (!Pair.second.is<bool>()) return NSAIGameplayCamerasLua::MakeError(Lua, Session, TEXT("configure"), TEXT("single_instance expects a boolean"));
				Remaining["bIsSingleInstance"] = Pair.second;
				continue;
			}
			Remaining[Pair.first] = Pair.second;
		}
		TArray<FStagedEdit> Edits;
		TOptional<FString> Comment;
		TOptional<TPair<int32, int32>> Position;
		if (!StageNodeConfigure(Ctx, Target, Remaining, Edits, Comment, Position, Error)) return NSAIGameplayCamerasLua::MakeError(Lua, Session, TEXT("configure"), Error);
		if (Comment.IsSet())
		{
			// Comment support is a per-object flag (IObjectTreeGraphObject::HasAnySupportFlags, ObjectTreeGraphObject.h:59);
			// refuse here so the reflected writes below never run for a call that would fail on the comment.
			IObjectTreeGraphObject* GraphObject = Cast<IObjectTreeGraphObject>(Target);
			if (!GraphObject || !GraphObject->HasAnySupportFlags(Ctx.GraphName, EObjectTreeGraphObjectSupportFlags::CommentText))
			{
				return NSAIGameplayCamerasLua::MakeError(Lua, Session, TEXT("configure"), TEXT("this object does not support comments"));
			}
		}
		if (Edits.Num() == 0 && !Comment.IsSet() && !Position.IsSet() && !Tags.IsSet())
		{
			return NSAIGameplayCamerasLua::MakeError(Lua, Session, TEXT("configure"), TEXT("nothing to configure"));
		}
		if (!Session.EnsureAssetEditable(Asset, TEXT("camera configure"))) return NSAIGameplayCamerasLua::MakeError(Lua, Session, TEXT("configure"), Session.EditAccessFailure);
		const FScopedTransaction Transaction(NSLOCTEXT("NSAI", "GCConfigure", "Gameplay Cameras: Configure"));
		ApplyEdits(Target, Edits);
		if (Tags.IsSet())
		{
			UCameraRigAsset* Rig = CastChecked<UCameraRigAsset>(Asset);
			FProperty* TagsProperty = UCameraRigAsset::StaticClass()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(UCameraRigAsset, GameplayTags));
			Rig->PreEditChange(TagsProperty);
			Rig->Modify();
			Rig->GameplayTags = Tags.GetValue();
			FPropertyChangedEvent Event(TagsProperty, EPropertyChangeType::ValueSet);
			Rig->PostEditChangeProperty(Event);
		}
		if (Comment.IsSet()) SetNodeComment(Ctx, Target, Comment.GetValue());   // support checked during staging
		if (Position.IsSet()) SetNodePosition(Ctx, Target, Position.GetValue().Key, Position.GetValue().Value);
		sol::table Result = MakeOk(Lua);
		Result["properties_set"] = Edits.Num();
		Session.Log(FString::Printf(TEXT("[OK] %s:configure(\"%s\") -> %d properties"), Spec.Kind(), *Id, Edits.Num()));
		return Result;
	});

	// ---- remove ----
	AssetObj.set_function("remove", [Spec, &Session](sol::table /*self*/, const std::string& IdStr, sol::optional<sol::table> OptsOpt, sol::this_state S) -> sol::object
	{
		sol::state_view Lua(S);
		sol::table Err;
		UObject* Asset = ResolveHandleAsset(Spec, Lua, Session, TEXT("remove"), Err);
		if (!Asset) return Err;
		sol::table Opts = OptsOpt.value_or(Lua.create_table());
		FString Error;
		const FString Id = NeoLuaStr::ToFString(IdStr);
		// Transitions live in the transitions graph; look there when the node graph misses the id.
		FGraphContext Ctx;
		if (!MakeGraphContext(Asset, OptString(Opts, "graph"), Ctx, Error)) return NSAIGameplayCamerasLua::MakeError(Lua, Session, TEXT("remove"), Error);
		UObject* Node = FindGraphObject(Ctx, Id);
		if (!Node && OptString(Opts, "graph").IsEmpty() && Asset->IsA<UCameraRigAsset>())
		{
			FGraphContext TransitionsCtx;
			if (MakeGraphContext(Asset, TEXT("transitions"), TransitionsCtx, Error))
			{
				if (UObject* TransitionNode = FindGraphObject(TransitionsCtx, Id)) { Node = TransitionNode; Ctx = TransitionsCtx; }
			}
		}
		if (!Node) return NSAIGameplayCamerasLua::MakeError(Lua, Session, TEXT("remove"), FString::Printf(TEXT("node '%s' not found"), *Id));
		if (Node == Asset) return NSAIGameplayCamerasLua::MakeError(Lua, Session, TEXT("remove"), TEXT("the asset itself cannot be removed"));
		if (!Session.EnsureAssetEditable(Asset, TEXT("camera remove node"))) return NSAIGameplayCamerasLua::MakeError(Lua, Session, TEXT("remove"), Session.EditAccessFailure);
		const FScopedTransaction Transaction(NSLOCTEXT("NSAI", "GCRemoveNode", "Gameplay Cameras: Remove Node"));
		int32 Cleared = 0;
		if (!RemoveGraphObject(Ctx, Node, Cleared, Error)) return NSAIGameplayCamerasLua::MakeError(Lua, Session, TEXT("remove"), Error);
		sol::table Result = MakeOk(Lua);
		Result["removed_links"] = Cleared;
		Session.Log(FString::Printf(TEXT("[OK] %s:remove(\"%s\") -> %d links cleared"), Spec.Kind(), *Id, Cleared));
		return Result;
	});

	// ---- build ----
	AssetObj.set_function("build", [Spec, &Session](sol::table /*self*/, sol::this_state S) -> sol::object
	{
		sol::state_view Lua(S);
		sol::table Err;
		UObject* Asset = ResolveHandleAsset(Spec, Lua, Session, TEXT("build"), Err);
		if (!Asset) return Err;
		if (!Session.EnsureAssetEditable(Asset, TEXT("camera build"))) return NSAIGameplayCamerasLua::MakeError(Lua, Session, TEXT("build"), Session.EditAccessFailure);
		const FScopedTransaction Transaction(NSLOCTEXT("NSAI", "GCBuild", "Gameplay Cameras: Build"));
		const FBuildOutcome Outcome = BuildAsset(Asset);
		Session.Log(FString::Printf(TEXT("[%s] %s:build -> %s (%d messages)"), Outcome.bOk ? TEXT("OK") : TEXT("FAIL"), Spec.Kind(), *Outcome.Status, Outcome.Messages.Num()));
		return BuildOutcomeToTable(Lua, Outcome);
	});
}

} // namespace

namespace NSAIGameplayCamerasExtension
{
	void BindRigVerbs(sol::state& Lua, FLuaSessionData& Session)
	{
		using namespace NSAIGameplayCamerasLua;
		Lua.set_function("_enrich_camera_rig", [&Session](sol::table AssetObj, sol::this_state S)
		{
			UCameraRigAsset* Rig = NeoLuaAsset::Resolve<UCameraRigAsset>(HandlePath(AssetObj));
			if (!Rig) return;
			FHandleSpec Spec;
			Spec.Asset = Rig;
			Spec.bShake = false;
			BindGraphHandle(AssetObj, Spec, Session);
		});
		Lua.set_function("_enrich_camera_shake", [&Session](sol::table AssetObj, sol::this_state S)
		{
			UCameraShakeAsset* Shake = NeoLuaAsset::Resolve<UCameraShakeAsset>(HandlePath(AssetObj));
			if (!Shake) return;
			FHandleSpec Spec;
			Spec.Asset = Shake;
			Spec.bShake = true;
			BindGraphHandle(AssetObj, Spec, Session);
		});
	}
}

#endif // WITH_NSAI_GAMEPLAYCAMERAS_INTEGRATION
