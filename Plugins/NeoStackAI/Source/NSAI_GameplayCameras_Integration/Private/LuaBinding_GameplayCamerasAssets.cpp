#ifndef WITH_NSAI_GAMEPLAYCAMERAS_INTEGRATION
#define WITH_NSAI_GAMEPLAYCAMERAS_INTEGRATION 0
#endif
#if WITH_NSAI_GAMEPLAYCAMERAS_INTEGRATION
// Copyright 2026 Betide Studio. All Rights Reserved.
//
// Globals: camera_support, camera_create_asset, camera_node_types.
// Handles: _enrich_camera_asset, _enrich_camera_rig_proxy, _enrich_camera_variables.
// Asset packages are created through the core create_asset() global (NeoBlueprint::CreateAssetGeneric ->
// IAssetTools::CreateAsset -> UCameraAssetFactory::FactoryCreateNew), never through a second package path;
// camera_create_asset only adds the director choice by setting the factory's CameraDirectorClass.

#include "GameplayCamerasExtensionBinding.h"
#include "GameplayCamerasLuaHelpers.h"

#include "Core/BlendCameraNode.h"
#include "Core/CameraAsset.h"
#include "Core/CameraDirector.h"
#include "Core/CameraNode.h"
#include "Core/CameraRigAsset.h"
#include "Core/CameraRigProxyAsset.h"
#include "Core/CameraRigProxyRedirectTable.h"
#include "Core/CameraRigTransition.h"
#include "Core/CameraShakeAsset.h"
#include "Core/CameraVariableAssets.h"
#include "Core/CameraVariableCollection.h"
#include "Core/CameraVariableTableFwd.h"
#include "Core/CameraObjectInterfaceParameterDefinition.h"
#include "Core/ShakeCameraNode.h"
#include "Directors/SingleCameraDirector.h"
#include "Directors/StateTreeCameraDirector.h"
#include "StateTree.h"
#include "StateTreeSchema.h"

#include "Editor.h"
#include "Interfaces/IPluginManager.h"
#include "Misc/EngineVersion.h"
#include "Modules/ModuleManager.h"
#include "ScopedTransaction.h"
#include "UObject/Package.h"
#include "UObject/UObjectIterator.h"

namespace
{

static TArray<FLuaFunctionDoc> GameplayCamerasDocs = {
	{ TEXT("camera_support()"),
	  TEXT("Capability probe for the Gameplay Cameras integration: plugin state, engine version, whether the editor factory module is loaded, whether the PIE active-rig readback is exported on this engine (UE 5.7+) and whether camera variables carry the pre_blended flag (UE 5.7+)."),
	  TEXT("{ok, available, plugin_enabled, engine_version, reason, editor_module_loaded, active_rig_readback, variable_pre_blend}") },
	{ TEXT("camera_create_asset(path, opts?)"),
	  TEXT("Create a UCameraAsset through UCameraAssetFactory with an optional director: opts = {director='Single'|'StateTree'|'PriorityQueue'|'Blueprint'|class path, rig='/Game/..CameraRigAsset' (Single), state_tree='/Game/..StateTree' (StateTree)}. The factory's modal class picker is never shown. Returns the enriched camera handle (same as open_asset)."),
	  TEXT("camera handle or {ok=false, error}") },
	{ TEXT("camera_node_types(opts?)"),
	  TEXT("Enumerate concrete camera node classes: opts = {filter='Offset', base='CameraNode'|'ShakeCameraNode'|'BlendCameraNode'|class path}. Each entry lists class, alias, categories, connectable_properties (child links) and properties (settable, with camera_parameter flag) so add('node')/configure() never guess names."),
	  TEXT("{ {class, alias, categories, connectable_properties={ {name, kind='object'|'array', class} }, properties={ {name, type, camera_parameter} } } }") },
	{ TEXT("open_asset(rig_path):info()"),
	  TEXT("Camera rig summary: root_node id, node_count, reachable_count, build_status ('Clean'|'CleanWithWarnings'|'WithErrors'|'Dirty'), tags, initial_orientation, enter/exit transition counts, parameters."),
	  TEXT("table") },
	{ TEXT("open_asset(rig_path):list(kind, opts?)"),
	  TEXT("kind = 'nodes' (flat: id, class, alias, enabled, parent_id, parent_property, index, position, comment, registered), 'tree' (nested from RootNode through GetChildren links), 'transitions', 'parameters', 'properties' ({id=node}), 'node_types'. Node ids are the object names inside the rig; 'root' is the asset."),
	  TEXT("table") },
	{ TEXT("open_asset(rig_path):add('node', {class=, parent=, property=, index=, insert=, x=, y=, properties={...}, graph='nodes'|'transitions'})"),
	  TEXT("Create a camera node outered to the rig (RF_Transactional), register it with IObjectTreeGraphRootObject::AddConnectableObject and optionally link it into parent.property exactly like the editor's ApplyConnection. Blend nodes are refused in the node tree (they belong to transitions). Properties are staged on a transient probe first; any bad key refuses the whole call."),
	  TEXT("{ok, id, class, alias, parent_id, property}") },
	{ TEXT("open_asset(rig_path):add('transition', {direction='enter'|'exit', blend='SmoothBlend', properties={...}, x=, y=})"),
	  TEXT("Create a UCameraRigTransition in the rig's transitions graph, optionally with a blend node linked to Transition.Blend, and append it to EnterTransitions/ExitTransitions."),
	  TEXT("{ok, id, direction, blend_id}") },
	{ TEXT("open_asset(rig_path):connect(parent_id|'root', property, child_id, index?, {insert=bool, graph=})"),
	  TEXT("Link an existing node into parent.property (object link or array slot). Refuses non-connectable properties, class mismatches, cross-asset objects and cycles."),
	  TEXT("{ok}") },
	{ TEXT("open_asset(rig_path):disconnect(parent_id|'root', property, index?, {graph=})"),
	  TEXT("Clear parent.property (array slots are nulled, not removed, so sibling indices stay stable)."),
	  TEXT("{ok}") },
	{ TEXT("open_asset(rig_path):configure(node_id, {Prop=value | Prop={value=,variable=path}, enabled=bool, comment=, x=, y=})"),
	  TEXT("Typed writes: camera parameters take {value=} or {variable='/Game/..FloatCameraVariable'} (or a bare value), enums take names, vectors {x,y,z}, rotators {pitch,yaw,roll}. Position and comment go through IObjectTreeGraphObject. Whole call refused on the first bad key."),
	  TEXT("{ok, properties_set}") },
	{ TEXT("open_asset(rig_path):configure('rig', {tags={'Camera.Rig.X'}, initial_orientation='None'|'ContextYawPitch'|'PreviousYawPitch'|'PreviousAbsoluteTarget'|'PreviousRelativeTarget', ...})"),
	  TEXT("Asset-level settings (gameplay tags must already be registered). Shakes accept configure('shake', {single_instance=bool})."),
	  TEXT("{ok, properties_set}") },
	{ TEXT("open_asset(rig_path):remove(node_id, {graph=})"),
	  TEXT("Clear every link pointing at the node (RootNode, object links, array slots) and unregister it (RemoveConnectableObject); the object is left for GC like the editor's delete. Transition ids are found automatically."),
	  TEXT("{ok, removed_links}") },
	{ TEXT("open_asset(rig_path):build()"),
	  TEXT("BuildCameraRig with a captured FCameraBuildLog (FCameraBuildContext on 5.8). Also on camera handles (BuildCamera) and shake handles (BuildCameraShake)."),
	  TEXT("{ok, status, messages={ {severity, text, object} }}") },
	{ TEXT("open_asset(shake_path):info() / list / add('node') / connect / configure / remove / build"),
	  TEXT("Same graph verbs as the rig on a UCameraShakeAsset. Its graph accepts shake nodes and fixed-time blend nodes; root link is RootNode, BlendIn/BlendOut are object links on the asset."),
	  TEXT("table") },
	{ TEXT("open_asset(camera_path):info()"),
	  TEXT("Camera asset summary: director_class, director={rig, state_tree, proxy_redirects, run_in_editor}, rigs_in_use / proxies_in_use (GatherRigUsageInfo), build_status, transition counts, parameters."),
	  TEXT("table") },
	{ TEXT("open_asset(camera_path):configure({director_class=, rig=, state_tree=, proxy_redirects={ {proxy=, rig=} }, run_in_editor=bool, <director property>=value})"),
	  TEXT("Director assignment (NewObject + SetCameraDirector + FactoryCreateAsset scaffolding), USingleCameraDirector.CameraRig, UStateTreeCameraDirector.StateTreeReference (schema must be CameraDirectorStateTreeSchema), FCameraRigProxyRedirectTable entries, bRunInEditor (5.8) and any other EditAnywhere director property. All inputs validated before the transaction opens."),
	  TEXT("{ok, properties_set}") },
	{ TEXT("open_asset(camera_path):list('rigs'|'proxies'|'transitions'|'proxy_redirects'|'parameters')"),
	  TEXT("Read back rigs used by the director, shared enter/exit transitions, proxy redirects and exposed parameters."),
	  TEXT("table") },
	{ TEXT("open_asset(camera_path):add('transition', {direction=, blend=, properties=}) / remove(id) / build()"),
	  TEXT("Shared transitions on the camera asset (AddEnterTransition/AddExitTransition) and BuildCamera."),
	  TEXT("{ok, ...}") },
	{ TEXT("open_asset(variables_path):list('variables') / add('variable', {name=, type='Float'|'Boolean'|'Integer32'|'Double'|'Vector2d'|'Vector3d'|'Vector4d'|'Rotator3d'|'Transform3d'|..., default=, auto_reset=bool, pre_blended=bool}) / configure(name, {default=, auto_reset=, pre_blended=}) / remove(name)"),
	  TEXT("UCameraVariableAsset management inside a UCameraVariableCollection. The returned path is what rig:configure(node, {Prop={variable=path}}) accepts."),
	  TEXT("{ok, id, name, path, type}") },
	{ TEXT("open_asset(proxy_path):info()"),
	  TEXT("UCameraRigProxyAsset readback (path, guid). Map proxies to rigs with camera:configure({proxy_redirects=...})."),
	  TEXT("{ok, path, guid}") },
	{ TEXT("camera_place_actor(camera_asset, opts?) / camera_place_rig_actor(rig, opts?)"),
	  TEXT("Place AGameplayCameraActor / AGameplayCameraRigActor in the editor level through the Gameplay Cameras actor factories so CameraReference/CameraRigReference are bound with RebuildParameters. opts = {location={x,y,z}, rotation={pitch,yaw,roll}, label=, run_standalone=bool, default_player='Player0'|'Player1'|..., auto_activate=bool}."),
	  TEXT("{ok, actor, path, component, class}") },
	{ TEXT("camera_actor_info(actor, opts?)"),
	  TEXT("Read a placed camera actor's component: class, camera_asset|camera_rig, run_standalone, default_player, set_control_rotation, playback_mode, run_in_editor, editor_preview_rig_index, has_evaluation_context, parameter_overrides. opts = {pie=true, pie_instance=n} reads the PIE copy."),
	  TEXT("table") },
	{ TEXT("camera_configure_component(actor, {camera_asset=|camera_rig=, run_standalone=, default_player=, set_control_rotation=, playback_mode=, run_in_editor=, editor_preview_rig_index=, parameters={Name=value}})"),
	  TEXT("Typed edits on UGameplayCameraComponent / UGameplayCameraRigComponent. camera_asset/camera_rig go through SetCameraAsset/SetCameraRig (RebuildParameters); parameters write the reference's parameter bag and mark the entry overridden (SetParameterOverridden)."),
	  TEXT("{ok, properties_set}") },
	{ TEXT("camera_activate(actor, {player_index=0, set_view_target=true, pie_instance=n})"),
	  TEXT("PIE only: UGameplayCameraComponentBase::ActivateCameraForPlayerIndex on the PIE copy of the actor so the placed camera hosts a live evaluator."),
	  TEXT("{ok, host}") },
	{ TEXT("camera_active_rig({pie_instance=n, player_index=0, actor=name})"),
	  TEXT("PIE readback: enumerates every camera-system host (camera components, GameplayCameraSystemActor, GameplayCamerasPlayerCameraManager) and reads FRootCameraNodeEvaluator::GetActiveCameraRigInfo (UE 5.7+) plus the evaluated pose. active is nil until a rig is running; rig actors report a transient generated camera_asset."),
	  TEXT("{ok, supported, player_controller, hosts={ {host, host_type, owner, has_camera_system, active_for_player, contexts, active={rig, layer, instance_valid, camera_asset, pose}, evaluated_pose} }}") },
};

// ---------------------------------------------------------------------------
// Director helpers
// ---------------------------------------------------------------------------

sol::table DescribeCameraAssetParameters(sol::state_view Lua, const UCameraAsset* Camera)
{
	using namespace NSAIGameplayCamerasLua;
	sol::table List = Lua.create_table();
	int32 Index = 1;
	for (const FCameraObjectInterfaceParameterDefinition& Definition : Camera->GetParameterDefinitions())
	{
		sol::table Entry = Lua.create_table();
		Entry["name"] = Utf8(Definition.ParameterName.ToString());
		if (const UEnum* Enum = StaticEnum<ECameraVariableType>())
		{
			Entry["type"] = Utf8(Enum->GetNameStringByValue(static_cast<int64>(Definition.VariableType)));
		}
		Entry["guid"] = Utf8(Definition.ParameterGuid.ToString());
		List[Index++] = Entry;
	}
	return List;
}

sol::table DescribeDirector(sol::state_view Lua, UCameraDirector* Director)
{
	using namespace NSAIGameplayCamerasLua;
	sol::table Info = Lua.create_table();
	if (!Director) return Info;
	Info["class"] = Utf8(Director->GetClass()->GetPathName());
	Info["id"] = Utf8(Director->GetName());
	if (const USingleCameraDirector* Single = Cast<USingleCameraDirector>(Director))
	{
		Info["rig"] = Single->CameraRig ? Utf8(Single->CameraRig->GetPathName()) : std::string();
	}
	if (const UStateTreeCameraDirector* StateTreeDirector = Cast<UStateTreeCameraDirector>(Director))
	{
		const UStateTree* Tree = StateTreeDirector->StateTreeReference.GetStateTree();
		Info["state_tree"] = Tree ? Utf8(Tree->GetPathName()) : std::string();
	}
	sol::table Redirects = Lua.create_table();
	int32 Index = 1;
	for (const FCameraRigProxyRedirectTableEntry& Entry : Director->CameraRigProxyRedirectTable.Entries)
	{
		sol::table E = Lua.create_table();
		E["proxy"] = Entry.CameraRigProxy ? Utf8(Entry.CameraRigProxy->GetPathName()) : std::string();
		E["rig"] = Entry.CameraRig ? Utf8(Entry.CameraRig->GetPathName()) : std::string();
		Redirects[Index++] = E;
	}
	Info["proxy_redirects"] = Redirects;
	if (const FBoolProperty* RunInEditor = CastField<FBoolProperty>(UCameraDirector::StaticClass()->FindPropertyByName(TEXT("bRunInEditor"))))
	{
		Info["run_in_editor"] = RunInEditor->GetPropertyValue_InContainer(Director);
	}
	return Info;
}

struct FDirectorEdits
{
	UClass* NewDirectorClass = nullptr;
	UCameraRigAsset* Rig = nullptr;
	bool bSetRig = false;
	UStateTree* StateTree = nullptr;
	bool bSetStateTree = false;
	TArray<FCameraRigProxyRedirectTableEntry> Redirects;
	bool bSetRedirects = false;
	TArray<NSAIGameplayCameras::FStagedEdit> DirectorProperties;
};

bool StageDirectorEdits(UCameraAsset* Camera, const sol::table& Opts, FDirectorEdits& Out, FString& Error)
{
	using namespace NSAIGameplayCameras;
	using namespace NSAIGameplayCamerasLua;
	UCameraDirector* Existing = Camera->GetCameraDirector();
	UClass* EffectiveClass = Existing ? Existing->GetClass() : nullptr;
	sol::object DirectorClassObj = Opts["director_class"];
	if (!DirectorClassObj.valid() || DirectorClassObj.is<sol::lua_nil_t>()) DirectorClassObj = Opts["director"];
	if (DirectorClassObj.valid() && !DirectorClassObj.is<sol::lua_nil_t>())
	{
		if (!DirectorClassObj.is<std::string>()) { Error = TEXT("director_class expects a class name or path"); return false; }
		Out.NewDirectorClass = ResolveDirectorClass(NeoLuaStr::ToFString(DirectorClassObj.as<std::string>()), Error);
		if (!Out.NewDirectorClass) return false;
		EffectiveClass = Out.NewDirectorClass;
	}
	for (const auto& Pair : Opts)
	{
		if (!Pair.first.is<std::string>()) { Error = TEXT("configure() keys must be strings"); return false; }
		const FString Key = NeoLuaStr::ToFString(Pair.first.as<std::string>());
		const sol::object Value = Pair.second;
		if (Key.Equals(TEXT("director_class"), ESearchCase::IgnoreCase) || Key.Equals(TEXT("director"), ESearchCase::IgnoreCase)) continue;
		if (Key.Equals(TEXT("rig"), ESearchCase::IgnoreCase))
		{
			if (!EffectiveClass || !EffectiveClass->IsChildOf(USingleCameraDirector::StaticClass()))
			{
				Error = TEXT("rig requires a Single camera director (pass director_class='Single' or create the asset with director='Single')");
				return false;
			}
			Out.Rig = ResolveAssetArg<UCameraRigAsset>(Value);
			if (!Out.Rig && !(Value.is<bool>() && !Value.as<bool>())) { Error = FString::Printf(TEXT("camera rig '%s' not found"), *AssetPathFromLua(Value)); return false; }
			Out.bSetRig = true;
			continue;
		}
		if (Key.Equals(TEXT("state_tree"), ESearchCase::IgnoreCase))
		{
			if (!EffectiveClass || !EffectiveClass->IsChildOf(UStateTreeCameraDirector::StaticClass()))
			{
				Error = TEXT("state_tree requires a StateTree camera director (director_class='StateTree')");
				return false;
			}
			Out.StateTree = ResolveAssetArg<UStateTree>(Value);
			if (!Out.StateTree && !(Value.is<bool>() && !Value.as<bool>())) { Error = FString::Printf(TEXT("state tree '%s' not found"), *AssetPathFromLua(Value)); return false; }
			if (Out.StateTree)
			{
				const UStateTreeSchema* Schema = Out.StateTree->GetSchema();
				if (!Schema || Schema->GetClass()->GetName() != TEXT("CameraDirectorStateTreeSchema"))
				{
					Error = FString::Printf(TEXT("state tree '%s' must use the CameraDirectorStateTreeSchema (has %s)"),
						*Out.StateTree->GetPathName(), Schema ? *Schema->GetClass()->GetName() : TEXT("no schema"));
					return false;
				}
			}
			Out.bSetStateTree = true;
			continue;
		}
		if (Key.Equals(TEXT("proxy_redirects"), ESearchCase::IgnoreCase))
		{
			if (!Value.is<sol::table>()) { Error = TEXT("proxy_redirects expects a list of {proxy=, rig=}"); return false; }
			for (const auto& EntryPair : Value.as<sol::table>())
			{
				if (!EntryPair.second.is<sol::table>()) { Error = TEXT("proxy_redirects entries must be {proxy=, rig=} tables"); return false; }
				sol::table EntryTable = EntryPair.second.as<sol::table>();
				FCameraRigProxyRedirectTableEntry Entry;
				Entry.CameraRigProxy = ResolveAssetArg<UCameraRigProxyAsset>(EntryTable["proxy"]);
				Entry.CameraRig = ResolveAssetArg<UCameraRigAsset>(EntryTable["rig"]);
				if (!Entry.CameraRigProxy) { Error = FString::Printf(TEXT("proxy '%s' not found"), *AssetPathFromLua(EntryTable["proxy"])); return false; }
				if (!Entry.CameraRig) { Error = FString::Printf(TEXT("rig '%s' not found"), *AssetPathFromLua(EntryTable["rig"])); return false; }
				Out.Redirects.Add(Entry);
			}
			Out.bSetRedirects = true;
			continue;
		}
		// Anything else is a director property (run_in_editor -> bRunInEditor).
		if (!EffectiveClass)
		{
			Error = FString::Printf(TEXT("'%s': the camera has no director yet; pass director_class first"), *Key);
			return false;
		}
		FString PropertyName = Key;
		if (Key.Equals(TEXT("run_in_editor"), ESearchCase::IgnoreCase)) PropertyName = TEXT("bRunInEditor");
		FString Text;
		if (!LuaValueToText(Value, Text, Error)) { Error = FString::Printf(TEXT("'%s': %s"), *Key, *Error); return false; }
		FGraphContext Ctx;
		Ctx.RootAsset = Camera;
		Ctx.Kind = EGraphKind::CameraSharedTransitions;
		Ctx.GraphName = UCameraAsset::SharedTransitionsGraphName;
		UObject* Probe = NewObject<UObject>(GetTransientPackage(), EffectiveClass, NAME_None, RF_Transient);
		if (Existing && Existing->GetClass() == EffectiveClass)
		{
			for (TFieldIterator<FProperty> It(EffectiveClass); It; ++It)
			{
				if (!It->HasAnyPropertyFlags(CPF_Transient)) It->CopyCompleteValue_InContainer(Probe, Existing);
			}
		}
		FStagedEdit Edit;
		if (!StageEdit(Ctx, EffectiveClass, Probe, PropertyName, FString(), Text, Edit, Error))
		{
			if (Key.Equals(TEXT("run_in_editor"), ESearchCase::IgnoreCase) && !UCameraDirector::StaticClass()->FindPropertyByName(TEXT("bRunInEditor")))
			{
				Error = UnsupportedReason(TEXT("UCameraDirector::bRunInEditor"), TEXT("5.8"));
			}
			return false;
		}
		Out.DirectorProperties.Add(Edit);
	}
	return true;
}

void ApplyDirectorEdits(UCameraAsset* Camera, const FDirectorEdits& Edits)
{
	using namespace NSAIGameplayCameras;
	Camera->Modify();
	UCameraDirector* Director = Camera->GetCameraDirector();
	if (Edits.NewDirectorClass && (!Director || Director->GetClass() != Edits.NewDirectorClass))
	{
		// CameraAssetFactory.cpp:25-33
		Director = NewObject<UCameraDirector>(Camera, Edits.NewDirectorClass, NAME_None, RF_Transactional);
		Camera->SetCameraDirector(Director);
#if WITH_EDITOR
		FCameraDirectorFactoryCreateParams CreateParams;
		Director->FactoryCreateAsset(CreateParams);
#endif
	}
	if (!Director) return;
	Director->Modify();
	if (Edits.bSetRig)
	{
		if (USingleCameraDirector* Single = Cast<USingleCameraDirector>(Director))
		{
			FProperty* Property = USingleCameraDirector::StaticClass()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(USingleCameraDirector, CameraRig));
			Single->PreEditChange(Property);
			Single->CameraRig = Edits.Rig;
			FPropertyChangedEvent Event(Property, EPropertyChangeType::ValueSet);
			Single->PostEditChangeProperty(Event);
		}
	}
	if (Edits.bSetStateTree)
	{
		if (UStateTreeCameraDirector* StateTreeDirector = Cast<UStateTreeCameraDirector>(Director))
		{
			FProperty* Property = UStateTreeCameraDirector::StaticClass()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(UStateTreeCameraDirector, StateTreeReference));
			StateTreeDirector->PreEditChange(Property);
			StateTreeDirector->StateTreeReference.SetStateTree(Edits.StateTree);
			FPropertyChangedEvent Event(Property, EPropertyChangeType::ValueSet);
			StateTreeDirector->PostEditChangeProperty(Event);
		}
	}
	if (Edits.bSetRedirects)
	{
		FProperty* Property = UCameraDirector::StaticClass()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(UCameraDirector, CameraRigProxyRedirectTable));
		Director->PreEditChange(Property);
		Director->CameraRigProxyRedirectTable.Entries = Edits.Redirects;
		FPropertyChangedEvent Event(Property, EPropertyChangeType::ValueSet);
		Director->PostEditChangeProperty(Event);
	}
	ApplyEdits(Director, Edits.DirectorProperties);
	Camera->PostEditChange();
}

// ---------------------------------------------------------------------------
// Camera asset handle
// ---------------------------------------------------------------------------

void BindCameraAssetHandle(sol::table& AssetObj, TWeakObjectPtr<UCameraAsset> WeakCamera, FLuaSessionData& Session)
{
	using namespace NSAIGameplayCameras;
	using namespace NSAIGameplayCamerasLua;
	AssetObj["_help_text"] =
		"CameraAsset enrichment (read + write).\n"
		"info() — director_class, director={rig, state_tree, proxy_redirects, run_in_editor}, rigs_in_use, proxies_in_use, build_status, transitions, parameters\n"
		"configure({director_class='Single'|'StateTree'|'PriorityQueue'|'Blueprint'|path, rig=, state_tree=, proxy_redirects={{proxy=,rig=}}, run_in_editor=bool, <director property>=value})\n"
		"list(\"rigs\"|\"proxies\"|\"transitions\"|\"proxy_redirects\"|\"parameters\")\n"
		"add(\"transition\", {direction=\"enter\"|\"exit\", blend=\"SmoothBlend\", properties={...}}) -> {ok, id, blend_id}\n"
		"remove(transition_id) -> {ok}\n"
		"build() -> {ok, status, messages}\n";

	AssetObj.set_function("info", [WeakCamera, &Session](sol::table /*self*/, sol::this_state S) -> sol::object
	{
		sol::state_view Lua(S);
		UCameraAsset* Camera = WeakCamera.Get();
		if (!Camera) return NSAIGameplayCamerasLua::MakeError(Lua, Session, TEXT("camera:info"), TEXT("asset no longer valid; call open_asset() again"));
		sol::table Result = MakeOk(Lua);
		Result["path"] = Utf8(Camera->GetPathName());
		Result["class"] = Utf8(Camera->GetClass()->GetPathName());
		Result["build_status"] = Utf8(BuildStatusName(Camera));
		UCameraDirector* Director = Camera->GetCameraDirector();
		Result["director_class"] = Director ? Utf8(Director->GetClass()->GetPathName()) : std::string();
		Result["director"] = DescribeDirector(Lua, Director);
		sol::table Rigs = Lua.create_table();
		sol::table Proxies = Lua.create_table();
		if (Director)
		{
			FCameraDirectorRigUsageInfo Usage;
			Director->GatherRigUsageInfo(Usage);
			int32 RigIndex = 1, ProxyIndex = 1;
			for (UCameraRigAsset* Rig : Usage.CameraRigs) if (Rig) Rigs[RigIndex++] = Utf8(Rig->GetPathName());
			for (UCameraRigProxyAsset* Proxy : Usage.CameraRigProxies) if (Proxy) Proxies[ProxyIndex++] = Utf8(Proxy->GetPathName());
		}
		Result["rigs_in_use"] = Rigs;
		Result["proxies_in_use"] = Proxies;
		Result["enter_transitions"] = Camera->GetEnterTransitions().Num();
		Result["exit_transitions"] = Camera->GetExitTransitions().Num();
		Result["parameters"] = DescribeCameraAssetParameters(Lua, Camera);
		Session.Log(FString::Printf(TEXT("[OK] camera:info -> director %s, build %s"), Director ? *Director->GetClass()->GetName() : TEXT("none"), *BuildStatusName(Camera)));
		return Result;
	});

	AssetObj.set_function("list", [WeakCamera, &Session](sol::table /*self*/, const std::string& KindStr, sol::optional<sol::table> /*Opts*/, sol::this_state S) -> sol::object
	{
		sol::state_view Lua(S);
		UCameraAsset* Camera = WeakCamera.Get();
		if (!Camera) return NSAIGameplayCamerasLua::MakeError(Lua, Session, TEXT("camera:list"), TEXT("asset no longer valid; call open_asset() again"));
		const FString Kind = NeoLuaStr::ToFString(KindStr).ToLower();
		UCameraDirector* Director = Camera->GetCameraDirector();
		if (Kind == TEXT("rigs") || Kind == TEXT("proxies"))
		{
			sol::table List = Lua.create_table();
			if (Director)
			{
				FCameraDirectorRigUsageInfo Usage;
				Director->GatherRigUsageInfo(Usage);
				int32 Index = 1;
				if (Kind == TEXT("rigs")) { for (UCameraRigAsset* Rig : Usage.CameraRigs) if (Rig) List[Index++] = Utf8(Rig->GetPathName()); }
				else { for (UCameraRigProxyAsset* Proxy : Usage.CameraRigProxies) if (Proxy) List[Index++] = Utf8(Proxy->GetPathName()); }
			}
			return List;
		}
		if (Kind == TEXT("proxy_redirects"))
		{
			return Director ? DescribeDirector(Lua, Director)["proxy_redirects"].get<sol::object>() : sol::make_object(Lua, Lua.create_table());
		}
		if (Kind == TEXT("parameters"))
		{
			return DescribeCameraAssetParameters(Lua, Camera);
		}
		if (Kind == TEXT("transitions"))
		{
			sol::table List = Lua.create_table();
			int32 Index = 1;
			auto Describe = [&](TArrayView<const TObjectPtr<UCameraRigTransition>> Transitions, const TCHAR* Direction)
			{
				for (const TObjectPtr<UCameraRigTransition>& Transition : Transitions)
				{
					if (!Transition) continue;
					sol::table Entry = Lua.create_table();
					Entry["id"] = Utf8(Transition->GetName());
					Entry["direction"] = Utf8(Direction);
					Entry["blend_class"] = Transition->Blend ? Utf8(Transition->Blend->GetClass()->GetPathName()) : std::string();
					Entry["blend_id"] = Transition->Blend ? Utf8(Transition->Blend->GetName()) : std::string();
					Entry["conditions"] = Transition->Conditions.Num();
					List[Index++] = Entry;
				}
			};
			Describe(Camera->GetEnterTransitions(), TEXT("enter"));
			Describe(Camera->GetExitTransitions(), TEXT("exit"));
			return List;
		}
		return NSAIGameplayCamerasLua::MakeError(Lua, Session, TEXT("camera:list"), FString::Printf(TEXT("unknown list kind '%s' (rigs, proxies, transitions, proxy_redirects, parameters)"), *Kind));
	});

	AssetObj.set_function("configure", [WeakCamera, &Session](sol::table /*self*/, sol::table Opts, sol::this_state S) -> sol::object
	{
		sol::state_view Lua(S);
		UCameraAsset* Camera = WeakCamera.Get();
		if (!Camera) return NSAIGameplayCamerasLua::MakeError(Lua, Session, TEXT("camera:configure"), TEXT("asset no longer valid; call open_asset() again"));
		FDirectorEdits Edits;
		FString Error;
		if (!StageDirectorEdits(Camera, Opts, Edits, Error)) return NSAIGameplayCamerasLua::MakeError(Lua, Session, TEXT("camera:configure"), Error);
		if (!Edits.NewDirectorClass && !Edits.bSetRig && !Edits.bSetStateTree && !Edits.bSetRedirects && Edits.DirectorProperties.Num() == 0)
		{
			return NSAIGameplayCamerasLua::MakeError(Lua, Session, TEXT("camera:configure"), TEXT("nothing to configure"));
		}
		if (!Session.EnsureAssetEditable(Camera, TEXT("camera configure"))) return NSAIGameplayCamerasLua::MakeError(Lua, Session, TEXT("camera:configure"), Session.EditAccessFailure);
		const FScopedTransaction Transaction(NSLOCTEXT("NSAI", "GCConfigureCamera", "Gameplay Cameras: Configure Camera"));
		ApplyDirectorEdits(Camera, Edits);
		sol::table Result = MakeOk(Lua);
		Result["properties_set"] = Edits.DirectorProperties.Num() + (Edits.bSetRig ? 1 : 0) + (Edits.bSetStateTree ? 1 : 0) + (Edits.bSetRedirects ? 1 : 0) + (Edits.NewDirectorClass ? 1 : 0);
		Result["director_class"] = Camera->GetCameraDirector() ? Utf8(Camera->GetCameraDirector()->GetClass()->GetPathName()) : std::string();
		Session.Log(FString::Printf(TEXT("[OK] camera:configure -> director %s"), Camera->GetCameraDirector() ? *Camera->GetCameraDirector()->GetClass()->GetName() : TEXT("none")));
		return Result;
	});

	AssetObj.set_function("add", [WeakCamera, &Session](sol::table /*self*/, const std::string& KindStr, sol::optional<sol::table> OptsOpt, sol::this_state S) -> sol::object
	{
		sol::state_view Lua(S);
		UCameraAsset* Camera = WeakCamera.Get();
		if (!Camera) return NSAIGameplayCamerasLua::MakeError(Lua, Session, TEXT("camera:add"), TEXT("asset no longer valid; call open_asset() again"));
		const FString Kind = NeoLuaStr::ToFString(KindStr).ToLower();
		if (Kind != TEXT("transition")) return NSAIGameplayCamerasLua::MakeError(Lua, Session, TEXT("camera:add"), TEXT("camera assets only accept add('transition', ...)"));
		sol::table Opts = OptsOpt.value_or(Lua.create_table());
		FString Error;
		FGraphContext Ctx;
		if (!MakeGraphContext(Camera, TEXT("transitions"), Ctx, Error)) return NSAIGameplayCamerasLua::MakeError(Lua, Session, TEXT("camera:add"), Error);
		sol::object DirectionObj = Opts["direction"];
		const FString Direction = DirectionObj.is<std::string>() ? NeoLuaStr::ToFString(DirectionObj.as<std::string>()).ToLower() : FString();
		if (Direction != TEXT("enter") && Direction != TEXT("exit")) return NSAIGameplayCamerasLua::MakeError(Lua, Session, TEXT("camera:add"), TEXT("direction must be 'enter' or 'exit'"));
		UClass* BlendClass = nullptr;
		sol::object BlendObj = Opts["blend"];
		if (BlendObj.is<std::string>())
		{
			BlendClass = ResolveClass(NeoLuaStr::ToFString(BlendObj.as<std::string>()), UBlendCameraNode::StaticClass(), TEXT("CameraNode"), Error);
			if (!BlendClass) return NSAIGameplayCamerasLua::MakeError(Lua, Session, TEXT("camera:add"), Error);
		}
		TArray<FStagedEdit> Edits;
		sol::object PropertiesObj = Opts["properties"];
		if (PropertiesObj.is<sol::table>())
		{
			UObject* Probe = NewObject<UObject>(GetTransientPackage(), UCameraRigTransition::StaticClass(), NAME_None, RF_Transient);
			for (const auto& Pair : PropertiesObj.as<sol::table>())
			{
				if (!Pair.first.is<std::string>()) return NSAIGameplayCamerasLua::MakeError(Lua, Session, TEXT("camera:add"), TEXT("properties keys must be names"));
				FString Text;
				if (!LuaValueToText(Pair.second, Text, Error)) return NSAIGameplayCamerasLua::MakeError(Lua, Session, TEXT("camera:add"), Error);
				FStagedEdit Edit;
				if (!StageEdit(Ctx, UCameraRigTransition::StaticClass(), Probe, NeoLuaStr::ToFString(Pair.first.as<std::string>()), FString(), Text, Edit, Error))
				{
					return NSAIGameplayCamerasLua::MakeError(Lua, Session, TEXT("camera:add"), Error);
				}
				Edits.Add(Edit);
			}
		}
		if (!Session.EnsureAssetEditable(Camera, TEXT("camera add transition"))) return NSAIGameplayCamerasLua::MakeError(Lua, Session, TEXT("camera:add"), Session.EditAccessFailure);
		const FScopedTransaction Transaction(NSLOCTEXT("NSAI", "GCAddSharedTransition", "Gameplay Cameras: Add Shared Transition"));
		Camera->Modify();
		UObject* Transition = CreateGraphObject(Ctx, UCameraRigTransition::StaticClass(), 0, 0);
		ApplyEdits(Transition, Edits);
		UObject* Blend = nullptr;
		if (BlendClass)
		{
			Blend = CreateGraphObject(Ctx, BlendClass, 300, 0);
			FLinkProperty BlendLink;
			if (!FindLinkProperty(Ctx, Transition, TEXT("Blend"), BlendLink, Error) || !SetLink(Transition, BlendLink, Blend, TOptional<int32>(), false, Error))
			{
				return NSAIGameplayCamerasLua::MakeError(Lua, Session, TEXT("camera:add"), Error);
			}
		}
		UCameraRigTransition* TypedTransition = CastChecked<UCameraRigTransition>(Transition);
		if (Direction == TEXT("enter")) Camera->AddEnterTransition(TypedTransition);
		else Camera->AddExitTransition(TypedTransition);
		sol::table Result = MakeOk(Lua);
		Result["id"] = Utf8(Transition->GetName());
		Result["direction"] = Utf8(Direction);
		if (Blend) Result["blend_id"] = Utf8(Blend->GetName());
		Session.Log(FString::Printf(TEXT("[OK] camera:add(\"transition\") -> %s (%s)"), *Transition->GetName(), *Direction));
		return Result;
	});

	AssetObj.set_function("remove", [WeakCamera, &Session](sol::table /*self*/, const std::string& IdStr, sol::this_state S) -> sol::object
	{
		sol::state_view Lua(S);
		UCameraAsset* Camera = WeakCamera.Get();
		if (!Camera) return NSAIGameplayCamerasLua::MakeError(Lua, Session, TEXT("camera:remove"), TEXT("asset no longer valid; call open_asset() again"));
		FString Error;
		FGraphContext Ctx;
		if (!MakeGraphContext(Camera, TEXT("transitions"), Ctx, Error)) return NSAIGameplayCamerasLua::MakeError(Lua, Session, TEXT("camera:remove"), Error);
		UObject* Node = FindGraphObject(Ctx, NeoLuaStr::ToFString(IdStr));
		if (!Node || Node == Camera) return NSAIGameplayCamerasLua::MakeError(Lua, Session, TEXT("camera:remove"), FString::Printf(TEXT("transition '%s' not found"), UTF8_TO_TCHAR(IdStr.c_str())));
		if (!Session.EnsureAssetEditable(Camera, TEXT("camera remove transition"))) return NSAIGameplayCamerasLua::MakeError(Lua, Session, TEXT("camera:remove"), Session.EditAccessFailure);
		const FScopedTransaction Transaction(NSLOCTEXT("NSAI", "GCRemoveSharedTransition", "Gameplay Cameras: Remove Shared Transition"));
		Camera->Modify();
		if (UCameraRigTransition* Transition = Cast<UCameraRigTransition>(Node))
		{
			Camera->RemoveEnterTransition(Transition);
			Camera->RemoveExitTransition(Transition);
		}
		int32 Cleared = 0;
		if (!RemoveGraphObject(Ctx, Node, Cleared, Error)) return NSAIGameplayCamerasLua::MakeError(Lua, Session, TEXT("camera:remove"), Error);
		sol::table Result = MakeOk(Lua);
		Result["removed_links"] = Cleared;
		Session.Log(FString::Printf(TEXT("[OK] camera:remove(\"%s\")"), UTF8_TO_TCHAR(IdStr.c_str())));
		return Result;
	});

	AssetObj.set_function("build", [WeakCamera, &Session](sol::table /*self*/, sol::this_state S) -> sol::object
	{
		sol::state_view Lua(S);
		UCameraAsset* Camera = WeakCamera.Get();
		if (!Camera) return NSAIGameplayCamerasLua::MakeError(Lua, Session, TEXT("camera:build"), TEXT("asset no longer valid; call open_asset() again"));
		if (!Session.EnsureAssetEditable(Camera, TEXT("camera build"))) return NSAIGameplayCamerasLua::MakeError(Lua, Session, TEXT("camera:build"), Session.EditAccessFailure);
		const FScopedTransaction Transaction(NSLOCTEXT("NSAI", "GCBuildCamera", "Gameplay Cameras: Build Camera"));
		const FBuildOutcome Outcome = BuildAsset(Camera);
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
		Session.Log(FString::Printf(TEXT("[%s] camera:build -> %s"), Outcome.bOk ? TEXT("OK") : TEXT("FAIL"), *Outcome.Status));
		return Result;
	});
}

// ---------------------------------------------------------------------------
// Variable collection handle
// ---------------------------------------------------------------------------

FProperty* FindDefaultValueProperty(UClass* VariableClass)
{
	if (FProperty* P = VariableClass->FindPropertyByName(TEXT("DefaultValue"))) return P;
	return VariableClass->FindPropertyByName(TEXT("bDefaultValue"));
}

// UCameraVariableAsset::bIsPreBlended exists from 5.7 (UE_5.7/UE_5.8 Core/CameraVariableAssets.h:72); the
// UE_5.6 header declares only bAutoReset (:62), so the flag is reached by reflection on every gated version.
const FBoolProperty* PreBlendedProperty()
{
	return CastField<FBoolProperty>(UCameraVariableAsset::StaticClass()->FindPropertyByName(TEXT("bIsPreBlended")));
}

FString VariableTypeOf(const UCameraVariableAsset* Variable)
{
	if (const UEnum* Enum = StaticEnum<ECameraVariableType>())
	{
		return Enum->GetNameStringByValue(static_cast<int64>(Variable->GetVariableType()));
	}
	return FString();
}

FString VariableDisplayName(const UCameraVariableAsset* Variable)
{
#if WITH_EDITORONLY_DATA
	if (!Variable->DisplayName.IsEmpty()) return Variable->DisplayName;
#endif
	return Variable->GetName();
}

UCameraVariableAsset* FindVariable(UCameraVariableCollection* Collection, const FString& NameOrId)
{
	for (const TObjectPtr<UCameraVariableAsset>& Variable : Collection->Variables)
	{
		if (!Variable) continue;
		if (VariableDisplayName(Variable).Equals(NameOrId, ESearchCase::IgnoreCase) || Variable->GetName().Equals(NameOrId, ESearchCase::IgnoreCase) || Variable->GetPathName() == NameOrId)
		{
			return Variable;
		}
	}
	return nullptr;
}

sol::table DescribeVariable(sol::state_view Lua, UCameraVariableAsset* Variable)
{
	using namespace NSAIGameplayCameras;
	using namespace NSAIGameplayCamerasLua;
	sol::table Entry = Lua.create_table();
	Entry["id"] = Utf8(Variable->GetName());
	Entry["name"] = Utf8(VariableDisplayName(Variable));
	Entry["path"] = Utf8(Variable->GetPathName());
	Entry["class"] = Utf8(Variable->GetClass()->GetPathName());
	Entry["type"] = Utf8(VariableTypeOf(Variable));
	Entry["auto_reset"] = Variable->bAutoReset;
	if (const FBoolProperty* PreBlended = PreBlendedProperty())
	{
		Entry["pre_blended"] = PreBlended->GetPropertyValue_InContainer(Variable);
	}
	Entry["guid"] = Utf8(Variable->GetGuid().ToString());
	if (const FProperty* Default = FindDefaultValueProperty(Variable->GetClass()))
	{
		Entry["default"] = Utf8(ExportPropertyText(Default, Default->ContainerPtrToValuePtr<void>(Variable)));
	}
	return Entry;
}

/** Stages default/auto_reset/pre_blended edits for a variable class; refuses unknown keys. */
bool StageVariableEdits(UCameraVariableCollection* Collection, UClass* VariableClass, UObject* Probe, const sol::table& Opts, TArray<NSAIGameplayCameras::FStagedEdit>& Edits, FString& Error)
{
	using namespace NSAIGameplayCameras;
	using namespace NSAIGameplayCamerasLua;
	FGraphContext Ctx;
	Ctx.RootAsset = Collection;
	Ctx.Kind = EGraphKind::RigNodeTree;
	Ctx.GraphName = NAME_None;
	for (const auto& Pair : Opts)
	{
		if (!Pair.first.is<std::string>()) { Error = TEXT("keys must be strings"); return false; }
		const FString Key = NeoLuaStr::ToFString(Pair.first.as<std::string>());
		if (Key.Equals(TEXT("name"), ESearchCase::IgnoreCase) || Key.Equals(TEXT("type"), ESearchCase::IgnoreCase)) continue;
		FString PropertyName;
		if (Key.Equals(TEXT("default"), ESearchCase::IgnoreCase))
		{
			FProperty* Default = FindDefaultValueProperty(VariableClass);
			if (!Default) { Error = FString::Printf(TEXT("%s has no default value property"), *VariableClass->GetName()); return false; }
			PropertyName = Default->GetName();
		}
		else if (Key.Equals(TEXT("auto_reset"), ESearchCase::IgnoreCase)) PropertyName = TEXT("bAutoReset");
		else if (Key.Equals(TEXT("pre_blended"), ESearchCase::IgnoreCase))
		{
			if (!PreBlendedProperty()) { Error = UnsupportedReason(TEXT("UCameraVariableAsset::bIsPreBlended"), TEXT("5.7")); return false; }
			PropertyName = TEXT("bIsPreBlended");
		}
		else { Error = FString::Printf(TEXT("unknown variable option '%s' (name, type, default, auto_reset, pre_blended)"), *Key); return false; }
		FString Text;
		if (!LuaValueToText(Pair.second, Text, Error)) { Error = FString::Printf(TEXT("'%s': %s"), *Key, *Error); return false; }
		FStagedEdit Edit;
		if (!StageEdit(Ctx, VariableClass, Probe, PropertyName, FString(), Text, Edit, Error)) return false;
		Edits.Add(Edit);
	}
	return true;
}

void BindVariablesHandle(sol::table& AssetObj, TWeakObjectPtr<UCameraVariableCollection> WeakCollection, FLuaSessionData& Session)
{
	using namespace NSAIGameplayCameras;
	using namespace NSAIGameplayCamerasLua;
	AssetObj["_help_text"] =
		"CameraVariableCollection enrichment (read + write).\n"
		"info() — variable count and list\n"
		"list(\"variables\") — {id, name, path, class, type, default, auto_reset, pre_blended}\n"
		"add(\"variable\", {name=\"Distance\", type=\"Float\"|\"Boolean\"|\"Integer32\"|\"Double\"|\"Vector2d\"|\"Vector3d\"|\"Vector4d\"|\"Rotator3d\"|\"Transform3d\"|..., default=, auto_reset=bool, pre_blended=bool}) -> {ok, id, name, path, type}\n"
		"configure(name, {default=, auto_reset=, pre_blended=}) -> {ok}\n"
		"remove(name) -> {ok}\n"
		"Use the returned path in rig:configure(node, {Prop={variable=path}}).\n";

	AssetObj.set_function("info", [WeakCollection, &Session](sol::table /*self*/, sol::this_state S) -> sol::object
	{
		sol::state_view Lua(S);
		UCameraVariableCollection* Collection = WeakCollection.Get();
		if (!Collection) return NSAIGameplayCamerasLua::MakeError(Lua, Session, TEXT("variables:info"), TEXT("asset no longer valid; call open_asset() again"));
		sol::table Result = MakeOk(Lua);
		Result["path"] = Utf8(Collection->GetPathName());
		Result["count"] = Collection->Variables.Num();
		sol::table List = Lua.create_table();
		int32 Index = 1;
		for (const TObjectPtr<UCameraVariableAsset>& Variable : Collection->Variables) if (Variable) List[Index++] = DescribeVariable(Lua, Variable);
		Result["variables"] = List;
		return Result;
	});

	AssetObj.set_function("list", [WeakCollection, &Session](sol::table /*self*/, sol::optional<std::string> /*Kind*/, sol::optional<sol::table> /*Opts*/, sol::this_state S) -> sol::object
	{
		sol::state_view Lua(S);
		UCameraVariableCollection* Collection = WeakCollection.Get();
		if (!Collection) return NSAIGameplayCamerasLua::MakeError(Lua, Session, TEXT("variables:list"), TEXT("asset no longer valid; call open_asset() again"));
		sol::table List = Lua.create_table();
		int32 Index = 1;
		for (const TObjectPtr<UCameraVariableAsset>& Variable : Collection->Variables) if (Variable) List[Index++] = DescribeVariable(Lua, Variable);
		Session.Log(FString::Printf(TEXT("[OK] variables:list -> %d"), Index - 1));
		return List;
	});

	AssetObj.set_function("add", [WeakCollection, &Session](sol::table /*self*/, const std::string& KindStr, sol::table Opts, sol::this_state S) -> sol::object
	{
		sol::state_view Lua(S);
		UCameraVariableCollection* Collection = WeakCollection.Get();
		if (!Collection) return NSAIGameplayCamerasLua::MakeError(Lua, Session, TEXT("variables:add"), TEXT("asset no longer valid; call open_asset() again"));
		if (NeoLuaStr::ToFString(KindStr).ToLower() != TEXT("variable")) return NSAIGameplayCamerasLua::MakeError(Lua, Session, TEXT("variables:add"), TEXT("only add('variable', {...}) is supported"));
		sol::object NameObj = Opts["name"], TypeObj = Opts["type"];
		if (!NameObj.is<std::string>()) return NSAIGameplayCamerasLua::MakeError(Lua, Session, TEXT("variables:add"), TEXT("name is required"));
		if (!TypeObj.is<std::string>()) return NSAIGameplayCamerasLua::MakeError(Lua, Session, TEXT("variables:add"), TEXT("type is required (Float, Boolean, Integer32, Double, Vector2d, Vector3d, Vector4d, Rotator3d, Transform3d, ...)"));
		const FString Name = NeoLuaStr::ToFString(NameObj.as<std::string>()).TrimStartAndEnd();
		if (Name.IsEmpty()) return NSAIGameplayCamerasLua::MakeError(Lua, Session, TEXT("variables:add"), TEXT("name must not be empty"));
		if (FindVariable(Collection, Name)) return NSAIGameplayCamerasLua::MakeError(Lua, Session, TEXT("variables:add"), FString::Printf(TEXT("variable '%s' already exists"), *Name));
		FString Error;
		UClass* VariableClass = ResolveVariableClass(NeoLuaStr::ToFString(TypeObj.as<std::string>()), Error);
		if (!VariableClass) return NSAIGameplayCamerasLua::MakeError(Lua, Session, TEXT("variables:add"), Error);
		UObject* Probe = NewObject<UObject>(GetTransientPackage(), VariableClass, NAME_None, RF_Transient);
		TArray<FStagedEdit> Edits;
		if (!StageVariableEdits(Collection, VariableClass, Probe, Opts, Edits, Error)) return NSAIGameplayCamerasLua::MakeError(Lua, Session, TEXT("variables:add"), Error);
		if (!Session.EnsureAssetEditable(Collection, TEXT("camera variables add"))) return NSAIGameplayCamerasLua::MakeError(Lua, Session, TEXT("variables:add"), Session.EditAccessFailure);
		const FScopedTransaction Transaction(NSLOCTEXT("NSAI", "GCAddVariable", "Gameplay Cameras: Add Camera Variable"));
		FProperty* VariablesProperty = UCameraVariableCollection::StaticClass()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(UCameraVariableCollection, Variables));
		Collection->PreEditChange(VariablesProperty);
		Collection->Modify();
		FString ObjectName = Name;
		for (int32 i = 0; i < ObjectName.Len(); ++i) { if (!FChar::IsAlnum(ObjectName[i]) && ObjectName[i] != TEXT('_')) ObjectName[i] = TEXT('_'); }
		const FName UniqueName = MakeUniqueObjectName(Collection, VariableClass, FName(*ObjectName));
		UCameraVariableAsset* Variable = NewObject<UCameraVariableAsset>(Collection, VariableClass, UniqueName, RF_Transactional);
#if WITH_EDITORONLY_DATA
		Variable->DisplayName = Name;
#endif
		ApplyEdits(Variable, Edits);
		Collection->Variables.Add(Variable);
		FPropertyChangedEvent Event(VariablesProperty, EPropertyChangeType::ArrayAdd);
		Collection->PostEditChangeProperty(Event);
		sol::table Result = DescribeVariable(Lua, Variable);
		Result["ok"] = true;
		Session.Log(FString::Printf(TEXT("[OK] variables:add -> %s (%s)"), *Name, *VariableClass->GetName()));
		return Result;
	});

	AssetObj.set_function("configure", [WeakCollection, &Session](sol::table /*self*/, const std::string& NameStr, sol::table Opts, sol::this_state S) -> sol::object
	{
		sol::state_view Lua(S);
		UCameraVariableCollection* Collection = WeakCollection.Get();
		if (!Collection) return NSAIGameplayCamerasLua::MakeError(Lua, Session, TEXT("variables:configure"), TEXT("asset no longer valid; call open_asset() again"));
		UCameraVariableAsset* Variable = FindVariable(Collection, NeoLuaStr::ToFString(NameStr));
		if (!Variable) return NSAIGameplayCamerasLua::MakeError(Lua, Session, TEXT("variables:configure"), FString::Printf(TEXT("variable '%s' not found"), UTF8_TO_TCHAR(NameStr.c_str())));
		UObject* Probe = NewObject<UObject>(GetTransientPackage(), Variable->GetClass(), NAME_None, RF_Transient);
		for (TFieldIterator<FProperty> It(Variable->GetClass()); It; ++It) { if (!It->HasAnyPropertyFlags(CPF_Transient)) It->CopyCompleteValue_InContainer(Probe, Variable); }
		TArray<FStagedEdit> Edits;
		FString Error;
		if (!StageVariableEdits(Collection, Variable->GetClass(), Probe, Opts, Edits, Error)) return NSAIGameplayCamerasLua::MakeError(Lua, Session, TEXT("variables:configure"), Error);
		if (Edits.Num() == 0) return NSAIGameplayCamerasLua::MakeError(Lua, Session, TEXT("variables:configure"), TEXT("nothing to configure"));
		if (!Session.EnsureAssetEditable(Collection, TEXT("camera variables configure"))) return NSAIGameplayCamerasLua::MakeError(Lua, Session, TEXT("variables:configure"), Session.EditAccessFailure);
		const FScopedTransaction Transaction(NSLOCTEXT("NSAI", "GCConfigureVariable", "Gameplay Cameras: Configure Camera Variable"));
		Collection->Modify();
		ApplyEdits(Variable, Edits);
		sol::table Result = MakeOk(Lua);
		Result["properties_set"] = Edits.Num();
		Session.Log(FString::Printf(TEXT("[OK] variables:configure(\"%s\") -> %d properties"), UTF8_TO_TCHAR(NameStr.c_str()), Edits.Num()));
		return Result;
	});

	AssetObj.set_function("remove", [WeakCollection, &Session](sol::table /*self*/, const std::string& NameStr, sol::this_state S) -> sol::object
	{
		sol::state_view Lua(S);
		UCameraVariableCollection* Collection = WeakCollection.Get();
		if (!Collection) return NSAIGameplayCamerasLua::MakeError(Lua, Session, TEXT("variables:remove"), TEXT("asset no longer valid; call open_asset() again"));
		UCameraVariableAsset* Variable = FindVariable(Collection, NeoLuaStr::ToFString(NameStr));
		if (!Variable) return NSAIGameplayCamerasLua::MakeError(Lua, Session, TEXT("variables:remove"), FString::Printf(TEXT("variable '%s' not found"), UTF8_TO_TCHAR(NameStr.c_str())));
		if (!Session.EnsureAssetEditable(Collection, TEXT("camera variables remove"))) return NSAIGameplayCamerasLua::MakeError(Lua, Session, TEXT("variables:remove"), Session.EditAccessFailure);
		const FScopedTransaction Transaction(NSLOCTEXT("NSAI", "GCRemoveVariable", "Gameplay Cameras: Remove Camera Variable"));
		FProperty* VariablesProperty = UCameraVariableCollection::StaticClass()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(UCameraVariableCollection, Variables));
		Collection->PreEditChange(VariablesProperty);
		Collection->Modify();
		Variable->Modify();
		Collection->Variables.Remove(Variable);
		FPropertyChangedEvent Event(VariablesProperty, EPropertyChangeType::ArrayRemove);
		Collection->PostEditChangeProperty(Event);
		Session.Log(FString::Printf(TEXT("[OK] variables:remove(\"%s\")"), UTF8_TO_TCHAR(NameStr.c_str())));
		return MakeOk(Lua);
	});
}

// ---------------------------------------------------------------------------
// camera_node_types
// ---------------------------------------------------------------------------

sol::table DescribeNodeClass(sol::state_view Lua, UClass* Class)
{
	using namespace NSAIGameplayCameras;
	using namespace NSAIGameplayCamerasLua;
	FGraphContext Ctx;
	Ctx.RootAsset = nullptr;
	Ctx.GraphName = NAME_None;
	Ctx.Kind = Class->IsChildOf(UShakeCameraNode::StaticClass()) ? EGraphKind::ShakeNodeTree
		: Class->IsChildOf(UBlendCameraNode::StaticClass()) ? EGraphKind::RigTransitions
		: EGraphKind::RigNodeTree;
	sol::table Entry = Lua.create_table();
	Entry["class"] = Utf8(Class->GetPathName());
	Entry["name"] = Utf8(Class->GetName());
	Entry["alias"] = Utf8(CameraNodeAlias(Class));
	Entry["categories"] = Utf8(CameraNodeCategories(Class));
	Entry["graph"] = Utf8(Ctx.Kind == EGraphKind::ShakeNodeTree ? TEXT("shake") : Ctx.Kind == EGraphKind::RigTransitions ? TEXT("transitions") : TEXT("nodes"));
	sol::table Links = Lua.create_table();
	TArray<FLinkProperty> LinkProperties;
	GetLinkProperties(Ctx, Class, LinkProperties);
	int32 Index = 1;
	for (const FLinkProperty& Link : LinkProperties)
	{
		sol::table L = Lua.create_table();
		L["name"] = Utf8(Link.Property->GetName());
		L["kind"] = Link.IsArray() ? "array" : "object";
		L["class"] = Utf8(Link.TargetClass->GetPathName());
		Links[Index++] = L;
	}
	Entry["connectable_properties"] = Links;
	sol::table Props = Lua.create_table();
	Index = 1;
	for (TFieldIterator<FProperty> It(Class); It; ++It)
	{
		if (!IsSettableProperty(Ctx, *It)) continue;
		sol::table P = Lua.create_table();
		P["name"] = Utf8(It->GetName());
		P["type"] = Utf8(It->GetCPPType());
		P["camera_parameter"] = IsCameraParameterStruct(*It);
		Props[Index++] = P;
	}
	Entry["properties"] = Props;
	return Entry;
}

} // namespace

namespace NSAIGameplayCamerasExtension
{
	const TArray<FLuaFunctionDoc>& GetLuaDocs()
	{
		return GameplayCamerasDocs;
	}

	void BindLua(sol::state& Lua, FLuaSessionData& Session)
	{
		BindAssetVerbs(Lua, Session);
		BindRigVerbs(Lua, Session);
		BindActorVerbs(Lua, Session);
	}

	void BindAssetVerbs(sol::state& Lua, FLuaSessionData& Session)
	{
		using namespace NSAIGameplayCameras;
		using namespace NSAIGameplayCamerasLua;
		Lua.set_function("camera_support", [&Session](sol::this_state S) -> sol::object
		{
			sol::state_view LuaView(S);
			sol::table Result = MakeOk(LuaView);
			TSharedPtr<IPlugin> Plugin = IPluginManager::Get().FindPlugin(TEXT("GameplayCameras"));
			const bool bPluginEnabled = Plugin.IsValid() && Plugin->IsEnabled();
			Result["available"] = true;
			Result["plugin_enabled"] = bPluginEnabled;
			Result["engine_version"] = Utf8(FEngineVersion::Current().ToString(EVersionComponent::Patch));
			Result["editor_module_loaded"] = FindEditorClass(CameraRigAssetFactoryPath) != nullptr;
			Result["active_rig_readback"] = IsActiveRigReadbackSupported();
			Result["variable_pre_blend"] = PreBlendedProperty() != nullptr;
			Result["reason"] = IsActiveRigReadbackSupported() ? "" : "active-rig readback needs UE 5.7+ (FRootCameraNodeEvaluator exports)";
			return Result;
		});

		Lua.set_function("camera_create_asset", [&Session](const std::string& PathStr, sol::optional<sol::table> OptsOpt, sol::this_state S) -> sol::object
		{
			sol::state_view LuaView(S);
			const FString Path = NeoLuaStr::ToFString(PathStr);
			sol::table Opts = OptsOpt.value_or(LuaView.create_table());
			FString Error;
			UClass* DirectorClass = nullptr;
			sol::object DirectorObj = Opts["director"];
			if (DirectorObj.is<std::string>())
			{
				DirectorClass = ResolveDirectorClass(NeoLuaStr::ToFString(DirectorObj.as<std::string>()), Error);
				if (!DirectorClass) return NSAIGameplayCamerasLua::MakeError(LuaView, Session, TEXT("camera_create_asset"), Error);
			}
			// Validate the follow-up director settings before the package exists.
			sol::table Follow = LuaView.create_table();
			bool bHasFollow = false;
			for (const char* Key : { "rig", "state_tree", "proxy_redirects", "run_in_editor" })
			{
				sol::object V = Opts[Key];
				if (V.valid() && !V.is<sol::lua_nil_t>()) { Follow[Key] = V; bHasFollow = true; }
			}
			if (bHasFollow)
			{
				if (!DirectorClass) return NSAIGameplayCamerasLua::MakeError(LuaView, Session, TEXT("camera_create_asset"), TEXT("rig/state_tree/proxy_redirects need a director (pass director='Single'|'StateTree'|...)"));
				Follow["director_class"] = Utf8(DirectorClass->GetPathName());
				UCameraAsset* Probe = NewObject<UCameraAsset>(GetTransientPackage(), UCameraAsset::StaticClass(), NAME_None, RF_Transient);
				FDirectorEdits Staged;
				if (!StageDirectorEdits(Probe, Follow, Staged, Error)) return NSAIGameplayCamerasLua::MakeError(LuaView, Session, TEXT("camera_create_asset"), Error);
			}
			if (!FindEditorClass(CameraAssetFactoryPath))
			{
				return MakeUnsupported(LuaView, Session, TEXT("camera_create_asset"), UnsupportedReason(TEXT("UCameraAssetFactory"), TEXT("5.6")), TEXT("5.6"));
			}
			sol::protected_function CreateAsset = LuaView["create_asset"];
			if (!CreateAsset.valid()) return NSAIGameplayCamerasLua::MakeError(LuaView, Session, TEXT("camera_create_asset"), TEXT("core create_asset is unavailable"));
			sol::table FactoryOptions = LuaView.create_table();
			if (DirectorClass)
			{
				// UCameraAssetFactory::CameraDirectorClass is private; core CreateAssetGeneric sets factory
				// properties by reflection (BlueprintUtils.cpp factory option loop), then IAssetTools::CreateAsset
				// calls FactoryCreateNew (CameraAssetFactory.cpp:21-36) without ConfigureProperties.
				FactoryOptions["CameraDirectorClass"] = Utf8(DirectorClass->GetPathName());
			}
			sol::protected_function_result Created = CreateAsset(PathStr, std::string("/Script/GameplayCameras.CameraAsset"), FactoryOptions);
			if (!Created.valid() || Created.get<sol::object>().is<sol::lua_nil_t>())
			{
				return NSAIGameplayCamerasLua::MakeError(LuaView, Session, TEXT("camera_create_asset"), FString::Printf(TEXT("create_asset failed for %s (see trace)"), *Path));
			}
			sol::object Handle = Created.get<sol::object>();
			UCameraAsset* Camera = NeoLuaAsset::Resolve<UCameraAsset>(Path);
			if (!Camera) return NSAIGameplayCamerasLua::MakeError(LuaView, Session, TEXT("camera_create_asset"), TEXT("created asset is not a CameraAsset"));
			if (DirectorClass && (!Camera->GetCameraDirector() || !Camera->GetCameraDirector()->IsA(DirectorClass)))
			{
				// Reflection contract changed (factory property renamed): assign the director explicitly.
				FDirectorEdits Edits;
				Edits.NewDirectorClass = DirectorClass;
				const FScopedTransaction Transaction(NSLOCTEXT("NSAI", "GCCreateDirector", "Gameplay Cameras: Assign Director"));
				ApplyDirectorEdits(Camera, Edits);
				Session.Log(TEXT("[WARN] camera_create_asset -> factory did not create the director; assigned it directly"));
			}
			if (bHasFollow && Handle.is<sol::table>())
			{
				sol::protected_function Configure = Handle.as<sol::table>()["configure"];
				if (Configure.valid())
				{
					sol::protected_function_result R = Configure(Handle, Follow);
					if (R.valid() && R.get<sol::object>().is<sol::table>())
					{
						sol::table RT = R.get<sol::object>().as<sol::table>();
						if (RT["ok"].is<bool>() && !RT["ok"].get<bool>()) return RT;
					}
				}
			}
			Session.Log(FString::Printf(TEXT("[OK] camera_create_asset(\"%s\") -> director %s"), *Path, DirectorClass ? *DirectorClass->GetName() : TEXT("none")));
			return Handle;
		});

		Lua.set_function("camera_node_types", [&Session](sol::optional<sol::table> OptsOpt, sol::this_state S) -> sol::object
		{
			sol::state_view LuaView(S);
			sol::table Opts = OptsOpt.value_or(LuaView.create_table());
			FString Error;
			UClass* Base = UCameraNode::StaticClass();
			sol::object BaseObj = Opts["base"];
			if (BaseObj.is<std::string>())
			{
				Base = ResolveClass(NeoLuaStr::ToFString(BaseObj.as<std::string>()), nullptr, TEXT("CameraNode"), Error);
				if (!Base)
				{
					// Abstract bases (CameraNode, ShakeCameraNode, BlendCameraNode) are rejected by ResolveClass; find them directly.
					FString BaseName = NeoLuaStr::ToFString(BaseObj.as<std::string>());
					if (!BaseName.EndsWith(TEXT("CameraNode"))) BaseName += TEXT("CameraNode");
					Base = FindFirstObject<UClass>(*BaseName, EFindFirstObjectOptions::NativeFirst);
					if (!Base) return NSAIGameplayCamerasLua::MakeError(LuaView, Session, TEXT("camera_node_types"), FString::Printf(TEXT("base class '%s' not found"), *BaseName));
				}
			}
			sol::object FilterObj = Opts["filter"];
			const FString Filter = FilterObj.is<std::string>() ? NeoLuaStr::ToFString(FilterObj.as<std::string>()) : FString();
			sol::table List = LuaView.create_table();
			int32 Index = 1;
			for (TObjectIterator<UClass> It; It; ++It)
			{
				UClass* Class = *It;
				if (!Class->IsChildOf(Base) || !Class->IsChildOf(UCameraNode::StaticClass())) continue;
				if (Class->HasAnyClassFlags(CLASS_Abstract | CLASS_Deprecated | CLASS_NewerVersionExists)) continue;
				const FString ClassName = Class->GetName();
				if (ClassName.StartsWith(TEXT("SKEL_")) || ClassName.StartsWith(TEXT("REINST_"))) continue;
				if (!Filter.IsEmpty() && !ClassName.Contains(Filter) && !CameraNodeAlias(Class).Contains(Filter) && !CameraNodeCategories(Class).Contains(Filter)) continue;
				List[Index++] = DescribeNodeClass(LuaView, Class);
			}
			Session.Log(FString::Printf(TEXT("[OK] camera_node_types -> %d classes"), Index - 1));
			return List;
		});

		Lua.set_function("_enrich_camera_asset", [&Session](sol::table AssetObj, sol::this_state S)
		{
			UCameraAsset* Camera = NeoLuaAsset::Resolve<UCameraAsset>(HandlePath(AssetObj));
			if (!Camera) return;
			BindCameraAssetHandle(AssetObj, TWeakObjectPtr<UCameraAsset>(Camera), Session);
		});

		Lua.set_function("_enrich_camera_variables", [&Session](sol::table AssetObj, sol::this_state S)
		{
			UCameraVariableCollection* Collection = NeoLuaAsset::Resolve<UCameraVariableCollection>(HandlePath(AssetObj));
			if (!Collection) return;
			BindVariablesHandle(AssetObj, TWeakObjectPtr<UCameraVariableCollection>(Collection), Session);
		});

		Lua.set_function("_enrich_camera_rig_proxy", [&Session](sol::table AssetObj, sol::this_state S)
		{
			UCameraRigProxyAsset* Proxy = NeoLuaAsset::Resolve<UCameraRigProxyAsset>(HandlePath(AssetObj));
			if (!Proxy) return;
			TWeakObjectPtr<UCameraRigProxyAsset> WeakProxy(Proxy);
			AssetObj["_help_text"] =
				"CameraRigProxyAsset enrichment (read-only).\n"
				"info() — {ok, path, guid}. Map proxies to rigs with camera:configure({proxy_redirects={{proxy=path, rig=path}}}).\n";
			AssetObj.set_function("info", [WeakProxy, &Session](sol::table /*self*/, sol::this_state S2) -> sol::object
			{
				sol::state_view LuaView(S2);
				UCameraRigProxyAsset* P = WeakProxy.Get();
				if (!P) return NSAIGameplayCamerasLua::MakeError(LuaView, Session, TEXT("proxy:info"), TEXT("asset no longer valid; call open_asset() again"));
				sol::table Result = MakeOk(LuaView);
				Result["path"] = Utf8(P->GetPathName());
#if !UE_VERSION_OLDER_THAN(5, 8, 0)
				Result["guid"] = Utf8(P->GetGuid().ToString());
#else
				Result["guid"] = Utf8(P->Guid.ToString()); // UCameraRigProxyAsset::GetGuid() arrived in 5.8; Guid is a public UPROPERTY before that
#endif
				return Result;
			});
		});
	}
}

#endif // WITH_NSAI_GAMEPLAYCAMERAS_INTEGRATION
