// Copyright 2026 Betide Studio. All Rights Reserved.
//
// Lua surface of the Mutable integration: globals + Customizable Object handle
// (LuaBinding_Mutable.cpp) and the Customizable Object Instance handle
// (LuaBinding_MutableInstance.cpp). The parameter staging API is exposed so the
// native tests exercise the same validate-before-mutate code the verbs use.

#pragma once

#include "CoreMinimal.h"

#ifndef WITH_NSAI_MUTABLE_INTEGRATION
#define WITH_NSAI_MUTABLE_INTEGRATION 0
#endif

#if WITH_NSAI_MUTABLE_INTEGRATION

#include "Lua/LuaBindingRegistry.h"
#include "MutableJobs.h"
#include "UObject/WeakObjectPtrTemplates.h"

#define SOL_ALL_SAFETIES_ON 1
#include <sol/sol.hpp>

class UCustomizableObject;
class UCustomizableObjectInstance;
struct FCustomizableObjectProjector;

namespace NSAIMutableExtension
{
	TArray<FLuaFunctionDoc> GetMutableLuaDocs();

	/** Globals (mutable_*) and _enrich_customizable_object. */
	void BindMutableLua(sol::state& Lua, FLuaSessionData& Session);

	/** _enrich_customizable_object_instance. */
	void BindMutableInstanceLua(sol::state& Lua, FLuaSessionData& Session);

	/** Job snapshot -> Lua table {id, kind, status, finished, target, elapsed_seconds, ...}. */
	sol::table JobToTable(sol::state_view Lua, const NSAIMutableJobs::FJobSnapshot& Job);

	/**
	 * Build an instance handle. Transient instances are rooted in the registry and carry
	 * `id`; persisted instance assets carry `path`. Runs _enrich_customizable_object_instance.
	 */
	sol::object MakeInstanceHandle(sol::state_view Lua, UCustomizableObjectInstance* Instance, FLuaSessionData& Session);

	/** Resolve the instance behind a handle table: registry id first, then asset path. */
	UCustomizableObjectInstance* ResolveInstanceHandle(sol::table Self, FString& OutError);

	/** Resolve from a registry id (number) or an asset path (string). */
	UCustomizableObjectInstance* ResolveInstanceByIdOrPath(const sol::object& IdOrPath, FString& OutError);

	// Option-table readers shared by both TUs: absent keys keep Out, wrong Lua types fail with Error.
	bool ReadBool(sol::table Opts, const char* Key, bool& Out, FString& Error);
	bool ReadNumber(sol::table Opts, const char* Key, double& Out, FString& Error);
	bool ReadString(sol::table Opts, const char* Key, FString& Out, FString& Error);
	bool RejectUnknownKeys(sol::table Opts, const TSet<FString>& Allowed, FString& Error);

	/**
	 * Yield the coroutine, run StartFn on the next editor tick (outside the Lua transaction), then poll the job
	 * every 100 ms until it finishes or the timeout elapses. Resumes with the job table (timed_out=true when the
	 * deadline passed; the job keeps running) or nil when StartFn refused. Callers return sol::lua_nil afterwards.
	 */
	int AwaitJob(lua_State* L, const FString& Verb, double TimeoutSeconds, TFunction<int32(FString&)> StartFn);
}

namespace NSAIMutableParams
{
	/** One validated parameter write, staged before any descriptor mutation. */
	struct FStagedParameter
	{
		FString Name;
		/** EMutableParameterType name (Bool, Int, Float, Color, Projector, Texture, Transform, SkeletalMesh, Material). */
		FString Type;
		int32 RangeIndex = -1;

		bool bBool = false;
		/** Int (enum) option name. */
		FString Option;
		float Float = 0.0f;
		FLinearColor Color = FLinearColor::Black;
		/** Color-typed parameter written from a {x,y,z,w} table (the engine does not distinguish Color from Vector). */
		bool bIsVector = false;
		FVector4f Vector = FVector4f(0.0f, 0.0f, 0.0f, 0.0f);
		FTransform Transform = FTransform::Identity;
		/** Texture / SkeletalMesh / Material value. */
		TWeakObjectPtr<UObject> Asset;
		FVector ProjectorPosition = FVector::ZeroVector;
		FVector ProjectorDirection = FVector(1.0, 0.0, 0.0);
		FVector ProjectorUp = FVector(0.0, 1.0, 0.0);
		FVector ProjectorScale = FVector(10.0, 10.0, 100.0);
		float ProjectorAngle = 6.2831853f;
	};

	/** EMutableParameterType name for a parameter of the instance's object, empty when the parameter does not exist. */
	FString ParameterTypeName(const UCustomizableObject* Object, const FString& Name);

	/** Validate name, Lua type, enum membership and asset paths without touching the instance. */
	bool Stage(UCustomizableObjectInstance* Instance, const FString& Name, const sol::object& Value, int32 RangeIndex,
		FStagedParameter& OutStaged, FString& OutError);

	/** Write a staged value through the matching Set*ParameterSelectedOption. */
	void Apply(UCustomizableObjectInstance* Instance, const FStagedParameter& Staged);

	/** Typed read of the parameter's current value. Returns lua_nil with OutError on refusal. */
	sol::object Read(sol::state_view Lua, UCustomizableObjectInstance* Instance, const FString& Name, int32 RangeIndex, FString& OutError);

	/** Range size for multidimensional parameters, -1 for single-value parameters. */
	int32 ValueRange(UCustomizableObjectInstance* Instance, const FString& Name, const FString& Type);

	// Value shapes shared by the object (defaults) and instance (current values) handles.
	sol::table ColorToTable(sol::state_view Lua, const FLinearColor& Color);
	sol::table VectorToTable(sol::state_view Lua, const FVector& Vector);
	sol::table Vector4ToTable(sol::state_view Lua, const FVector4f& Vector);
	sol::table TransformToTable(sol::state_view Lua, const FTransform& Transform);
	sol::table ProjectorToTable(sol::state_view Lua, const FCustomizableObjectProjector& Projector);
	/** Object path for an asset value, lua_nil when null. */
	sol::object AssetToLua(sol::state_view Lua, const UObject* Asset);
}

#endif // WITH_NSAI_MUTABLE_INTEGRATION
