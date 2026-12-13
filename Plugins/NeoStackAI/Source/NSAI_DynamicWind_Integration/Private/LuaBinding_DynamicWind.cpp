// Copyright 2026 Betide Studio. All Rights Reserved.
//
// dynamic_wind_status / dynamic_wind_set / dynamic_wind_get / dynamic_wind_place
// plus the shared docs table for help("DynamicWind").
#include "DynamicWindExtensionBinding.h"
#ifndef WITH_NSAI_DYNAMICWIND_INTEGRATION
#define WITH_NSAI_DYNAMICWIND_INTEGRATION 0
#endif
#if WITH_NSAI_DYNAMICWIND_INTEGRATION
#include "DynamicWindBridge.h"
#include "DynamicWindLuaCommon.h"
#include "Lua/LuaAssetResolver.h"
#include "DynamicWindData.h"
#include "Components/InstancedSkinnedMeshComponent.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"

namespace NSAIDynamicWindExtension
{
namespace
{
static TArray<FLuaFunctionDoc> DynamicWindDocs = {
	{ TEXT("dynamic_wind_status()"),
	  TEXT("Capability probe for the experimental DynamicWind plugin (UE 5.7+). Never errors. Reports plugin/module state, whether the reflection contract (UDynamicWindBlueprintLibrary + both UFUNCTIONs) resolved, the DynamicWind.Enable CVar, and whether UDynamicWindSubsystem exists on the editor and PIE worlds with GetBlendedWindAmplitude (-1 until the provider simulated). Common support keys: ok, available, plugin_enabled, engine_version, reason."),
	  TEXT("{ok, available, supported, plugin_enabled, engine_version, reason, plugin_found, runtime_module_loaded, editor_module_loaded, blueprint_library_resolved, subsystem_class_resolved, cvar_found, cvar_enabled, worlds={editor={present, blended_amplitude}, pie=nil|{...}}}") },
	{ TEXT("dynamic_wind_convert(static_mesh_path, pivot_texture_path, {uv_index=int, output='/Game/.../SK_Tree', skeleton='/Game/.../SK_Tree_Skeleton'?, nanite=bool?, overwrite=false?})"),
	  TEXT("Convert a Pivot Painter 2 static mesh + pivot-position/parent-index texture into a skeletal mesh and skeleton via UDynamicWindBlueprintLibrary::ConvertPivotPainterTreeToSkeletalMesh (reflection). uv_index is the 0-based mesh UV channel holding the pivot UVs and is required. Pre-validates what the engine skips: source geometry present, uv_index in range, texture has editor source data, every referenced pivot's parent chain resolves (the engine reads unchecked). Creates an empty USkeleton and USkeletalMesh (RF_Transactional) in one transaction, registers them and marks them dirty (no save). Bone names are Root, Trunk/Trunk_0/Trunk_1..., Branch..., Leaf... . nanite=true flips NaniteSettings.bEnabled on the result (triggers a rebuild)."),
	  TEXT("{ok, skeletal_mesh, skeleton, bone_count, bones={root,trunks,branches,leaves}, uv_channels, nanite_enabled, used_hires_source, texture_format} or {ok=false, error}") },
	{ TEXT("dynamic_wind_import(skeletal_mesh_path, {file='C:/abs/wind.json'} | {joints={{joint='Trunk', group=0},...}, simulation_groups={{influence=1, is_trunk=true, dual_influence=false, min_influence=0, max_influence=1, shift_top=0},...}, ground_cover=false?, gust_attenuation=0?} | {auto_groups=true, ground_cover?, gust_attenuation?})"),
	  TEXT("Headless equivalent of ImportDynamicWindSkeletalDataFromFile (no file dialog): builds FDynamicWindSkeletalImportData from a JSON file (engine key names: Joints[{JointName,SimulationGroupIndex}], SimulationGroups[{bUseDualInfluence,Influence,MinInfluence,MaxInfluence,ShiftTop,bIsTrunkGroup}], bIsGroundCover, GustAttenuation), from the Lua table, or auto_groups (Trunk*->group 0 trunk, Branch*->1, Leaf*->2, influence 1). Refuses the whole call on the first unknown joint (listed in unknown_joints), negative group, influence outside [0,1] or non-finite gust attenuation, then Modify()s the mesh and its transactional user data and calls DynamicWind::ImportSkeletalData. Sets bIsEnabled=true."),
	  TEXT("{ok, skeletal_mesh, enabled, group_count, assigned_bones, chain_count, hash, unknown_joints={}} or {ok=false, error, unknown_joints?}") },
	{ TEXT("dynamic_wind_skeletal_data(skeletal_mesh_path)"),
	  TEXT("Read back the UDynamicWindSkeletalData asset user data on a skeletal mesh: enabled flag, ground cover, gust attenuation, simulation groups, per-group bone names, bone chains (origin bone, bone count, chain length) and the skeletal data hash. present=false when the mesh has no wind data."),
	  TEXT("{ok, skeletal_mesh, present, enabled, ground_cover, gust_attenuation, simulation_groups={{index, influence, dual_influence, min_influence, max_influence, shift_top, is_trunk}}, group_bones={{group, bones={names}}}, bone_chains={{origin_bone, num_bones, chain_length}}, hash}") },
	{ TEXT("dynamic_wind_set_skeletal_data(skeletal_mesh_path, {enabled=bool?, ground_cover=bool?, gust_attenuation=number?, simulation_groups={...}?})"),
	  TEXT("Edit existing Dynamic Wind skeletal data (toggle bIsEnabled, tune groups) with staging, Modify(), one transaction and PostEditChangeProperty so the hash recalculates. Refuses when the mesh has no wind data (run dynamic_wind_import first). simulation_groups replaces the whole array."),
	  TEXT("same shape as dynamic_wind_skeletal_data, or {ok=false, error}") },
	{ TEXT("dynamic_wind_set({direction={x,y,z}?, speed=number?, amplitude=number?, center={x,y,z}?, extents=number?, texture=path|''?, debug={x,y,z,w}?}, {world='editor'|'pie'}?)"),
	  TEXT("Update the per-world wind (UDynamicWindSubsystem::UpdateWindParameters, reflection). Stages a copy of the last parameters NeoStack applied to that world (engine defaults when never set), validates every key (finite; non-zero direction normalized; speed >= 0; amplitude >= 0; extents > 0; texture resolves to a UTexture, '' clears it) and applies. Partial tables update only the given keys. Not transactional: the engine only enqueues a render command. direction/strength/gust map to direction / speed+amplitude / texture (FDynamicWindParameters has no gust field; per-asset gust attenuation lives on the skeletal data)."),
	  TEXT("{ok, world, parameters={direction, speed, amplitude, center, extents, texture, debug}, blended_amplitude} or {ok=false, error}") },
	{ TEXT("dynamic_wind_get({world='editor'|'pie'}?)"),
	  TEXT("Return the last parameters NeoStack applied to that world (source='cached') or the engine defaults (source='default'). The engine has no parameter getter and UE 5.8 silently recreates the provider (defaults) on scene recreate, so cached values may be stale; blended_amplitude comes live from GetBlendedWindAmplitude (-1 until simulated)."),
	  TEXT("{ok, world, subsystem=true, source='cached'|'default', parameters={...}, blended_amplitude} or {ok=false, error}") },
	{ TEXT("dynamic_wind_place(skeletal_mesh_path, {label='DW_Tree'?, location={x,y,z}?, rotation={pitch,yaw,roll}?, scale=number?, instances={{location, rotation?, scale?},...}? | count=n?, spacing=number?, data_asset='/Game/.../DW_Tree_WindData'?, require_wind_data=true?})"),
	  TEXT("Level-actor helper: spawns a plain AActor in the editor world with a UInstancedSkinnedMeshComponent root (SetSkinnedAssetAndUpdate), creates or resolves a UDynamicWindData transform-provider asset (default <mesh package>_WindData, only for meshes under /Game; other mounts such as /Engine must pass data_asset=/Game/...) and SetTransformProvider()s it, then AddInstances() (component-local transforms; count+spacing lays out a line on X), all in one transaction. Refuses when the mesh has no enabled wind data unless require_wind_data=false (then warns). Only engine classes reach the level. Returns the actor label so open_level():configure/remove('actor', label) and get_component_properties work on it. Rendering of wind on a non-Nanite instanced skinned mesh is not asserted."),
	  TEXT("{ok, actor, label, component, instance_count, data_asset, created_data_asset, wind_data_enabled, warning?} or {ok=false, error}") },
};

FString WorldName(NSAIDynamicWind::EWindWorld Which)
{
	return Which == NSAIDynamicWind::EWindWorld::PIE ? TEXT("pie") : TEXT("editor");
}

bool ReadWorldOption(const sol::optional<sol::table>& Options, NSAIDynamicWind::EWindWorld& Out, FString& OutError)
{
	using namespace NSAIDynamicWindLua;
	Out = NSAIDynamicWind::EWindWorld::Editor;
	if (!Options.has_value())
	{
		return true;
	}
	if (!CheckKeys(Options.value(), { TEXT("world") }, OutError))
	{
		return false;
	}
	TOptional<FString> World;
	if (!ReadString(Options.value(), "world", World, OutError))
	{
		return false;
	}
	if (!World.IsSet() || World.GetValue().Equals(TEXT("editor"), ESearchCase::IgnoreCase))
	{
		return true;
	}
	if (World.GetValue().Equals(TEXT("pie"), ESearchCase::IgnoreCase))
	{
		Out = NSAIDynamicWind::EWindWorld::PIE;
		return true;
	}
	OutError = TEXT("world must be 'editor' or 'pie'");
	return false;
}

sol::table WindStateTable(sol::state_view Lua, const NSAIDynamicWind::FWindState& State)
{
	using namespace NSAIDynamicWindLua;
	sol::table T = Lua.create_table();
	T["direction"] = Vector(Lua, State.WindDirection);
	T["speed"] = State.WindSpeed;
	T["amplitude"] = State.WindAmplitude;
	T["center"] = Vector(Lua, State.SimulationCenter);
	T["extents"] = State.SimulationExtents;
	T["texture"] = Str(State.WindTexture.IsNull() ? FString() : State.WindTexture.ToString());
	T["debug"] = Vector4(Lua, State.DebugModulation);
	return T;
}

sol::table WorldStatusTable(sol::state_view Lua, bool bPresent, float Blended)
{
	sol::table T = Lua.create_table();
	T["present"] = bPresent;
	T["blended_amplitude"] = Blended;
	return T;
}
}

const TArray<FLuaFunctionDoc>& GetDynamicWindLuaDocs()
{
	return DynamicWindDocs;
}

void BindDynamicWindWorldLua(sol::state& Lua, FLuaSessionData& Session)
{
	using namespace NSAIDynamicWindLua;
	// ------------------------------------------------------------ status
	Lua.set_function("dynamic_wind_status", [](sol::this_state S) -> sol::table
	{
		sol::state_view L(S);
		const NSAIDynamicWind::FStatus Status = NSAIDynamicWind::QueryStatus();
		sol::table T = Ok(L);
		T["available"] = Status.bSupported;
		T["supported"] = Status.bSupported;
		T["plugin_enabled"] = Status.bPluginEnabled;
		T["plugin_found"] = Status.bPluginFound;
		T["engine_version"] = Str(Status.EngineVersion);
		T["reason"] = Str(Status.Reason);
		T["runtime_module_loaded"] = Status.bRuntimeModuleLoaded;
		T["editor_module_loaded"] = Status.bEditorModuleLoaded;
		T["blueprint_library_resolved"] = Status.bLibraryResolved;
		T["library_error"] = Str(Status.LibraryError);
		T["subsystem_class_resolved"] = Status.bSubsystemClassResolved;
		T["cvar_found"] = Status.bCVarFound;
		T["cvar_enabled"] = Status.bCVarEnabled;
		sol::table Worlds = L.create_table();
		if (Status.bEditorWorld)
		{
			Worlds["editor"] = WorldStatusTable(L, Status.bEditorSubsystem, Status.EditorBlendedAmplitude);
		}
		if (Status.bPieWorld)
		{
			Worlds["pie"] = WorldStatusTable(L, Status.bPieSubsystem, Status.PieBlendedAmplitude);
		}
		T["worlds"] = Worlds;
		return T;
	});

	// --------------------------------------------------------------- set
	Lua.set_function("dynamic_wind_set", [&Session](sol::table Params, sol::optional<sol::table> Options, sol::this_state S) -> sol::table
	{
		sol::state_view L(S);
		const TCHAR* Verb = TEXT("dynamic_wind_set");
		FString Error;
		NSAIDynamicWind::EWindWorld Which;
		if (!ReadWorldOption(Options, Which, Error))
		{
			return Fail(L, Session, Verb, Error);
		}
		static const TSet<FString> Allowed { TEXT("direction"), TEXT("speed"), TEXT("amplitude"), TEXT("center"), TEXT("extents"), TEXT("texture"), TEXT("debug") };
		if (!CheckKeys(Params, Allowed, Error))
		{
			return Fail(L, Session, Verb, Error);
		}
		NSAIDynamicWind::FWindEdit Edit;
		TOptional<double> Speed, Amplitude, Extents;
		if (!ReadVector(Params, "direction", Edit.Direction, Error)
			|| !ReadNumber(Params, "speed", Speed, Error)
			|| !ReadNumber(Params, "amplitude", Amplitude, Error)
			|| !ReadVector(Params, "center", Edit.Center, Error)
			|| !ReadNumber(Params, "extents", Extents, Error)
			|| !ReadString(Params, "texture", Edit.Texture, Error)
			|| !ReadVector4(Params, "debug", Edit.Debug, Error))
		{
			return Fail(L, Session, Verb, Error);
		}
		if (Speed.IsSet()) Edit.Speed = static_cast<float>(Speed.GetValue());
		if (Amplitude.IsSet()) Edit.Amplitude = static_cast<float>(Amplitude.GetValue());
		if (Extents.IsSet()) Edit.Extents = static_cast<float>(Extents.GetValue());
		if (!Edit.Direction.IsSet() && !Edit.Speed.IsSet() && !Edit.Amplitude.IsSet() && !Edit.Center.IsSet() && !Edit.Extents.IsSet() && !Edit.Texture.IsSet() && !Edit.Debug.IsSet())
		{
			return Fail(L, Session, Verb, TEXT("nothing to set: pass direction, speed, amplitude, center, extents, texture or debug"));
		}
		UWorld* World = NSAIDynamicWind::ResolveWorld(Which, Error);
		if (!World)
		{
			return Fail(L, Session, Verb, Error);
		}
		NSAIDynamicWind::FWindState Effective;
		float Blended = -1.0f;
		if (!NSAIDynamicWind::SetWind(World, Edit, Effective, Blended, Error))
		{
			return Fail(L, Session, Verb, Error);
		}
		sol::table T = Ok(L);
		T["world"] = Str(WorldName(Which));
		T["parameters"] = WindStateTable(L, Effective);
		T["blended_amplitude"] = Blended;
		Session.Log(FString::Printf(TEXT("[OK] dynamic_wind_set -> %s world: dir=(%s) speed=%g amplitude=%g"),
			*WorldName(Which), *Effective.WindDirection.ToString(), Effective.WindSpeed, Effective.WindAmplitude));
		return T;
	});

	// --------------------------------------------------------------- get
	Lua.set_function("dynamic_wind_get", [&Session](sol::optional<sol::table> Options, sol::this_state S) -> sol::table
	{
		sol::state_view L(S);
		const TCHAR* Verb = TEXT("dynamic_wind_get");
		FString Error;
		NSAIDynamicWind::EWindWorld Which;
		if (!ReadWorldOption(Options, Which, Error))
		{
			return Fail(L, Session, Verb, Error);
		}
		UWorld* World = NSAIDynamicWind::ResolveWorld(Which, Error);
		if (!World)
		{
			return Fail(L, Session, Verb, Error);
		}
		NSAIDynamicWind::FWindState State;
		bool bFromCache = false;
		float Blended = -1.0f;
		if (!NSAIDynamicWind::GetWind(World, State, bFromCache, Blended, Error))
		{
			return Fail(L, Session, Verb, Error);
		}
		sol::table T = Ok(L);
		T["world"] = Str(WorldName(Which));
		T["subsystem"] = true;
		T["source"] = bFromCache ? "cached" : "default";
		T["parameters"] = WindStateTable(L, State);
		T["blended_amplitude"] = Blended;
		return T;
	});

	// ------------------------------------------------------------- place
	Lua.set_function("dynamic_wind_place", [&Session](const std::string& MeshPath, sol::optional<sol::table> OptionsOpt, sol::this_state S) -> sol::table
	{
		sol::state_view L(S);
		const TCHAR* Verb = TEXT("dynamic_wind_place");
		FString Error;
		const FString MeshPathStr = NeoLuaStr::ToFString(MeshPath);
		USkeletalMesh* Mesh = NeoLuaAsset::Resolve<USkeletalMesh>(MeshPathStr);
		if (!Mesh)
		{
			return Fail(L, Session, Verb, TEXT("skeletal mesh not found: ") + MeshPathStr);
		}
		NSAIDynamicWind::FPlaceRequest Request;
		Request.Mesh = Mesh;
		if (OptionsOpt.has_value())
		{
			const sol::table& Options = OptionsOpt.value();
			static const TSet<FString> Allowed { TEXT("label"), TEXT("location"), TEXT("rotation"), TEXT("scale"), TEXT("instances"), TEXT("count"), TEXT("spacing"), TEXT("data_asset"), TEXT("require_wind_data") };
			if (!CheckKeys(Options, Allowed, Error))
			{
				return Fail(L, Session, Verb, Error);
			}
			TOptional<FString> Label, DataAsset;
			TOptional<FVector> Location;
			TOptional<FRotator> Rotation;
			TOptional<double> Scale, Count, Spacing;
			TOptional<bool> RequireWindData;
			if (!ReadString(Options, "label", Label, Error)
				|| !ReadVector(Options, "location", Location, Error)
				|| !ReadRotator(Options, "rotation", Rotation, Error)
				|| !ReadNumber(Options, "scale", Scale, Error)
				|| !ReadNumber(Options, "count", Count, Error)
				|| !ReadNumber(Options, "spacing", Spacing, Error)
				|| !ReadString(Options, "data_asset", DataAsset, Error)
				|| !ReadBool(Options, "require_wind_data", RequireWindData, Error))
			{
				return Fail(L, Session, Verb, Error);
			}
			if (Scale.IsSet() && Scale.GetValue() <= 0.0)
			{
				return Fail(L, Session, Verb, TEXT("scale must be > 0"));
			}
			Request.Label = Label.Get(FString());
			Request.DataAssetPath = DataAsset.Get(FString());
			Request.bRequireWindData = RequireWindData.Get(true);
			Request.ActorTransform = FTransform(
				Rotation.Get(FRotator::ZeroRotator),
				Location.Get(FVector::ZeroVector),
				FVector(Scale.Get(1.0)));

			sol::object InstancesObj = Options["instances"];
			if (InstancesObj.valid())
			{
				if (Count.IsSet() || Spacing.IsSet())
				{
					return Fail(L, Session, Verb, TEXT("pass either instances or count/spacing, not both"));
				}
				if (!InstancesObj.is<sol::table>())
				{
					return Fail(L, Session, Verb, TEXT("instances must be an array of {location, rotation?, scale?} tables"));
				}
				sol::table Instances = InstancesObj.as<sol::table>();
				const int32 Num = static_cast<int32>(Instances.size());
				if (Num <= 0)
				{
					return Fail(L, Session, Verb, TEXT("instances must contain at least one entry"));
				}
				for (int32 Index = 1; Index <= Num; ++Index)
				{
					sol::object Entry = Instances[Index];
					if (!Entry.is<sol::table>())
					{
						return Fail(L, Session, Verb, FString::Printf(TEXT("instances[%d] must be a table"), Index));
					}
					sol::table InstanceTable = Entry.as<sol::table>();
					static const TSet<FString> InstanceKeys { TEXT("location"), TEXT("rotation"), TEXT("scale") };
					if (!CheckKeys(InstanceTable, InstanceKeys, Error))
					{
						return Fail(L, Session, Verb, FString::Printf(TEXT("instances[%d]: %s"), Index, *Error));
					}
					TOptional<FVector> InstLocation;
					TOptional<FRotator> InstRotation;
					TOptional<double> InstScale;
					if (!ReadVector(InstanceTable, "location", InstLocation, Error)
						|| !ReadRotator(InstanceTable, "rotation", InstRotation, Error)
						|| !ReadNumber(InstanceTable, "scale", InstScale, Error))
					{
						return Fail(L, Session, Verb, FString::Printf(TEXT("instances[%d]: %s"), Index, *Error));
					}
					if (InstScale.IsSet() && InstScale.GetValue() <= 0.0)
					{
						return Fail(L, Session, Verb, FString::Printf(TEXT("instances[%d]: scale must be > 0"), Index));
					}
					Request.Instances.Add(FTransform(InstRotation.Get(FRotator::ZeroRotator), InstLocation.Get(FVector::ZeroVector), FVector(InstScale.Get(1.0))));
				}
			}
			else if (Count.IsSet())
			{
				const double CountValue = Count.GetValue();
				if (CountValue < 1.0 || CountValue > 10000.0 || CountValue != FMath::FloorToDouble(CountValue))
				{
					return Fail(L, Session, Verb, TEXT("count must be an integer in [1, 10000]"));
				}
				const double Step = Spacing.Get(500.0);
				if (Step < 0.0)
				{
					return Fail(L, Session, Verb, TEXT("spacing must be >= 0"));
				}
				for (int32 Index = 0; Index < static_cast<int32>(CountValue); ++Index)
				{
					Request.Instances.Add(FTransform(FVector(Index * Step, 0.0, 0.0)));
				}
			}
			else if (Spacing.IsSet())
			{
				return Fail(L, Session, Verb, TEXT("spacing needs count"));
			}
		}

		NSAIDynamicWind::FPlaceResult Result;
		if (!NSAIDynamicWind::Place(Request, Result, Error))
		{
			return Fail(L, Session, Verb, Error);
		}
		sol::table T = Ok(L);
		T["actor"] = Str(Result.Actor->GetPathName());
		T["label"] = Str(Result.Actor->GetActorLabel());
		T["component"] = Str(Result.Component->GetPathName());
		T["instance_count"] = Result.InstanceCount;
		T["data_asset"] = Str(Result.Data->GetPathName());
		T["created_data_asset"] = Result.bCreatedDataAsset;
		T["wind_data_enabled"] = Result.bWindDataEnabled;
		if (!Result.Warning.IsEmpty())
		{
			T["warning"] = Str(Result.Warning);
			Session.Log(TEXT("[WARN] dynamic_wind_place -> ") + Result.Warning);
		}
		Session.Log(FString::Printf(TEXT("[OK] dynamic_wind_place -> %s (%d instances, provider %s)"),
			*Result.Actor->GetActorLabel(), Result.InstanceCount, *Result.Data->GetPathName()));
		return T;
	});
}

void BindDynamicWindLua(sol::state& Lua, FLuaSessionData& Session)
{
	BindDynamicWindWorldLua(Lua, Session);
	BindDynamicWindAssetLua(Lua, Session);
}
}

#else
namespace NSAIDynamicWindExtension
{
	const TArray<FLuaFunctionDoc>& GetDynamicWindLuaDocs()
	{
		static TArray<FLuaFunctionDoc> Empty;
		return Empty;
	}
	void BindDynamicWindLua(sol::state&, FLuaSessionData&) {}
	void BindDynamicWindWorldLua(sol::state&, FLuaSessionData&) {}
	void BindDynamicWindAssetLua(sol::state&, FLuaSessionData&) {}
}
#endif
