// Copyright 2026 Betide Studio. All Rights Reserved.
//
// Mutable globals (mutable_*) and the Customizable Object handle
// (_enrich_customizable_object). Engine surface: UCustomizableObject
// (Mutable/Source/CustomizableObject/Public/MuCO/CustomizableObject.h),
// ICustomizableObjectEditorModule (CustomizableObject/Internal/MuCO/ICustomizableObjectEditorModule.h).

#include "MutableExtensionBinding.h"

#if WITH_NSAI_MUTABLE_INTEGRATION

#include "AssetToolsModule.h"
#include "Containers/Ticker.h"
#include "Editor.h"
#include "Editor/TransBuffer.h"
#include "Engine/SkeletalMesh.h"
#include "HAL/PlatformTime.h"
#include "Interfaces/IPluginManager.h"
#include "Lua/LuaAssetResolver.h"
#include "Lua/LuaCoroutineAwait.h"
#include "Lua/LuaEnumReflection.h"
#include "Lua/LuaPropertyHelper.h"
#include "Lua/LuaStr.h"
#include "Lua/LuaSubsystem.h"
#include "Lua/NeoLuaState.h"
#include "Misc/EngineVersionComparison.h"
#include "Misc/PackageName.h"
#include "MuCO/CustomizableObject.h"
#include "MuCO/CustomizableObjectInstance.h"
#include "MuCO/CustomizableObjectParameterTypeDefinitions.h"
#include "MuCO/CustomizableObjectSystem.h"
#include "MuCOE/CustomizableObjectFactory.h"
#include "MuCO/ICustomizableObjectEditorModule.h"
#include "Runtime/Launch/Resources/Version.h"
#include "ScopedTransaction.h"
#include "Subsystems/EditorAssetSubsystem.h"
#include "UObject/Package.h"
#include "UObject/UnrealType.h"

#define LOCTEXT_NAMESPACE "NSAIMutable"

namespace NSAIMutableExtension
{
	using NSAIMutableJobs::FJobSnapshot;

	// ---- option parsing helpers ----

	bool ReadBool(sol::table Opts, const char* Key, bool& Out, FString& Error)
	{
		sol::object V = Opts[Key];
		if (!V.valid() || V.is<sol::lua_nil_t>()) return true;
		if (!V.is<bool>()) { Error = FString::Printf(TEXT("'%s' must be a boolean"), UTF8_TO_TCHAR(Key)); return false; }
		Out = V.as<bool>();
		return true;
	}

	bool ReadNumber(sol::table Opts, const char* Key, double& Out, FString& Error)
	{
		sol::object V = Opts[Key];
		if (!V.valid() || V.is<sol::lua_nil_t>()) return true;
		if (!V.is<double>()) { Error = FString::Printf(TEXT("'%s' must be a number"), UTF8_TO_TCHAR(Key)); return false; }
		Out = V.as<double>();
		if (!FMath::IsFinite(Out)) { Error = FString::Printf(TEXT("'%s' must be finite"), UTF8_TO_TCHAR(Key)); return false; }
		return true;
	}

	bool ReadString(sol::table Opts, const char* Key, FString& Out, FString& Error)
	{
		sol::object V = Opts[Key];
		if (!V.valid() || V.is<sol::lua_nil_t>()) return true;
		if (!V.is<std::string>()) { Error = FString::Printf(TEXT("'%s' must be a string"), UTF8_TO_TCHAR(Key)); return false; }
		Out = NeoLuaStr::ToFString(V.as<std::string>());
		return true;
	}

	bool RejectUnknownKeys(sol::table Opts, const TSet<FString>& Allowed, FString& Error)
	{
		for (const auto& Pair : Opts)
		{
			if (!Pair.first.is<std::string>())
			{
				Error = TEXT("options must be keyed by name");
				return false;
			}
			const FString Key = NeoLuaStr::ToFString(Pair.first.as<std::string>());
			if (!Allowed.Contains(Key))
			{
				TArray<FString> Names = Allowed.Array();
				Names.Sort();
				Error = FString::Printf(TEXT("unknown option '%s'; expected one of %s"), *Key, *FString::Join(Names, TEXT(", ")));
				return false;
			}
		}
		return true;
	}

	/**
	 * Yield the coroutine, run StartFn on the next editor tick (outside the Lua transaction), then poll the job
	 * every 100 ms until it finishes or the timeout elapses. Resumes with the job table (timed_out=true when the
	 * deadline passed; the job keeps running) or nil when StartFn refused.
	 */
	int AwaitJob(lua_State* L, const FString& Verb, double TimeoutSeconds, TFunction<int32(FString&)> StartFn)
	{
		const TWeakPtr<FNeoLuaState> WeakRunner = FNeoLuaState::FindForState(L);
		UE::NeoStack::Lua::AwaitAsync(
			L,
			[Verb, TimeoutSeconds, StartFn, WeakRunner](UE::NeoStack::Lua::FAwaitContinuation Continuation)
			{
				const TSharedRef<UE::NeoStack::Lua::FAwaitContinuation> SharedContinuation =
					MakeShared<UE::NeoStack::Lua::FAwaitContinuation>(MoveTemp(Continuation));
				struct FState
				{
					int32 JobId = 0;
					bool bStarted = false;
					double Deadline = 0.0;
				};
				const TSharedRef<FState> State = MakeShared<FState>();
				FTSTicker::GetCoreTicker().AddTicker(
					FTickerDelegate::CreateLambda(
						[Verb, TimeoutSeconds, StartFn, WeakRunner, SharedContinuation, State](float) -> bool
						{
							auto LogLive = [&WeakRunner](const FString& Line)
							{
								if (TSharedPtr<FNeoLuaState> Runner = WeakRunner.Pin())
								{
									if (FLuaSessionData* LiveSession = Runner->GetSession())
									{
										LiveSession->Log(Line);
									}
								}
							};
							if (!State->bStarted)
							{
								State->bStarted = true;
								FString StartError;
								State->JobId = StartFn(StartError);
								if (State->JobId <= 0)
								{
									LogLive(FString::Printf(TEXT("[FAIL] %s -> %s"), *Verb, *StartError));
									(*SharedContinuation)([](lua_State* CoroL) -> int
									{
										return sol::stack::push(CoroL, sol::lua_nil);
									});
									return false;
								}
								State->Deadline = FPlatformTime::Seconds() + TimeoutSeconds;
							}
							FJobSnapshot Job;
							const bool bKnown = NSAIMutableJobs::GetSnapshot(State->JobId, Job);
							const bool bTimedOut = bKnown && !Job.bFinished && FPlatformTime::Seconds() >= State->Deadline;
							if (bKnown && !Job.bFinished && !bTimedOut)
							{
								return true;
							}
							if (!bKnown)
							{
								LogLive(FString::Printf(TEXT("[FAIL] %s -> job %d vanished (module shutdown?)"), *Verb, State->JobId));
							}
							else if (bTimedOut)
							{
								LogLive(FString::Printf(TEXT("[WARN] %s -> job %d still %s after %.0f s; it keeps running, poll mutable_job_status(%d)"),
									*Verb, Job.Id, *Job.Status, TimeoutSeconds, Job.Id));
							}
							else
							{
								LogLive(FString::Printf(TEXT("[%s] %s -> job %d %s (%.2f s)%s%s"),
									Job.Status == TEXT("completed") || Job.Status == TEXT("skipped") ? TEXT("OK") : TEXT("FAIL"),
									*Verb, Job.Id, *Job.Status, Job.ElapsedSeconds,
									Job.Error.IsEmpty() ? TEXT("") : TEXT(": "), *Job.Error));
							}
							(*SharedContinuation)([Job, bKnown, bTimedOut](lua_State* CoroL) -> int
							{
								if (!bKnown)
								{
									return sol::stack::push(CoroL, sol::lua_nil);
								}
								sol::state_view ResumeLua(CoroL);
								sol::table Table = JobToTable(ResumeLua, Job);
								if (bTimedOut)
								{
									Table["timed_out"] = true;
								}
								return sol::stack::push(CoroL, Table);
							});
							return false;
						}),
					0.1f);
			});
		return 0;
	}

}

namespace
{
	using NSAIMutableJobs::FJobSnapshot;

	const TArray<FLuaFunctionDoc> MutableDocs = {
		{ TEXT("mutable_support()"),
		  TEXT("Capability probe: {ok, available, plugin_enabled, engine_version, reason, system_active, editor_module_loaded, bake_in_flight, rooted_instances}."),
		  TEXT("table") },
		{ TEXT("mutable_new(path, opts?)"),
		  TEXT("Create a Customizable Object through UCustomizableObjectFactory (base object node only). opts: {save=false, parent=<co path>, parent_group=<string>}. parent/parent_group are validated but reported as unsupported: the engine ignores them and node classes are private."),
		  TEXT("enriched asset handle (open_asset) or nil") },
		{ TEXT("mutable_compile(co, opts?)"),
		  TEXT("Compile a Customizable Object (path string or handle) as a pollable job. opts: {async=true, wait=false, timeout=600, skip_if_compiled=false, skip_if_not_out_of_date=true, gather_references=false, optimization='FromCustomizableObject'|'None'|'Maximum', texture_compression='Fast'|'None'|'HighQuality', silent=true}. wait=true yields until the callback fires and returns the finished job; the job keeps running when the timeout elapses (timed_out=true)."),
		  TEXT("job table {id, kind='compile', status, ...} or nil") },
		{ TEXT("mutable_job_status(id)"),
		  TEXT("Snapshot of a compile/update/bake job: status running|completed|failed|skipped|cancelled, finished, elapsed_seconds, target, error; compile adds compiled/warnings/errors/request_failed/skipped, update adds update_result (EUpdateResult name), bake adds bake_success and saved_packages[{asset_path, save_type, prefix, component}]."),
		  TEXT("job table or nil for unknown ids") },
		{ TEXT("mutable_job_cancel(id, opts?)"),
		  TEXT("Cancel a running compile job through ICustomizableObjectEditorModule::CancelCompileRequests, which cancels EVERY pending compile in the editor; refused when other requests are queued unless opts.force=true. Update and bake jobs cannot be cancelled (no engine API)."),
		  TEXT("boolean") },
		{ TEXT("mutable_jobs()"),
		  TEXT("List retained jobs (bounded history)."),
		  TEXT("{items={...}, total=n, available=bool}") },
		{ TEXT("mutable_instance(id_or_path)"),
		  TEXT("Re-acquire a transient instance handle by registry id, or open a persisted CustomizableObjectInstance asset by path."),
		  TEXT("instance handle or nil") },
		{ TEXT("mutable_release(id)"),
		  TEXT("Drop a rooted transient instance from the registry so it can be garbage collected."),
		  TEXT("boolean") },
		{ TEXT("co:info()"),
		  TEXT("Customizable Object summary: path, compiled, loading, child_object, compiling, parameter_count, state_count, component_count, components[], settings{reflected CompileOptions}."),
		  TEXT("table") },
		{ TEXT("co:list(kind, opts?)"),
		  TEXT("kinds: 'parameters' {name, type, multidimensional, default, enum_values}, 'states' {name, parameters[]}, 'components' {name, reference_skeletal_mesh}, 'enum_values' (opts.parameter). Empty with a [WARN] when the object is not compiled."),
		  TEXT("array") },
		{ TEXT("co:configure('settings', {key=value, ...})"),
		  TEXT("Write reflected CompileOptions / CustomizableObject settings by engine property name (bEnableRealTimeMorphTargets, bEnable16BitBoneWeights, bEnableAltSkinWeightProfiles, bEnablePhysicsAssetMerge, bUseLegacyLayouts, bDisableTableMaterialsParentCheck, MeshCompileType=<EMutableCompileMeshType name>, bEnableMeshCache, bEnableUseRefSkeletalMeshAsPlaceholder). Every key is validated before the first write; a bad key refuses the whole call."),
		  TEXT("boolean") },
		{ TEXT("co:compile(opts?)"),
		  TEXT("Handle form of mutable_compile."),
		  TEXT("job table or nil") },
		{ TEXT("co:create_instance(opts?)"),
		  TEXT("UCustomizableObject::CreateInstance rooted in the instance registry. opts: {state=<name>, random=false, seed=<int>}."),
		  TEXT("instance handle or nil") },
		{ TEXT("co:is_compiled()"),
		  TEXT("UCustomizableObject::IsCompiled()."),
		  TEXT("boolean") },
		{ TEXT("inst:info()"),
		  TEXT("Instance summary: id, transient, path, object, state, has_any_skeletal_mesh, updating, components[], component_meshes{name=path}."),
		  TEXT("table") },
		{ TEXT("inst:list('parameters', opts?)"),
		  TEXT("Per-parameter {name, type, value, relevant, dirty, range, multidimensional} using the typed getters."),
		  TEXT("array") },
		{ TEXT("inst:get_parameter(name, opts?)"),
		  TEXT("Typed read. opts: {range_index=-1}. Bool->boolean, Int->option name, Float->number, Color/Vector (one engine type)->{r,g,b,a} with x,y,z,w aliases, Transform->{location,rotation,scale}, Texture/SkeletalMesh/Material->asset path, Projector->{position,direction,up,scale,angle,type}."),
		  TEXT("value or nil") },
		{ TEXT("inst:set_parameter(name, value, opts?)"),
		  TEXT("Typed write validated against GetParameterTypeByName and ContainsEnumParameterValue; asset paths are resolved before the write. opts: {range_index=-1}. Persisted instance assets are written inside a transaction."),
		  TEXT("boolean") },
		{ TEXT("inst:set_parameters({name=value, ...})"),
		  TEXT("Atomic form: every value is staged (type, enum membership, asset resolution) before the first write; one bad key refuses the whole call."),
		  TEXT("boolean") },
		{ TEXT("inst:set_state(name) / inst:randomize(seed?) / inst:reset_defaults(param_name?)"),
		  TEXT("SetCurrentState (validated against the object's states), SetRandomValues / SetRandomValuesFromStream, SetDefaultValue / SetDefaultValues."),
		  TEXT("boolean") },
		{ TEXT("inst:update(opts?)"),
		  TEXT("UpdateSkeletalMeshAsyncResult with the native delegate as a pollable job. opts: {wait=false, timeout=300, high_priority=true, allow_auto_compile=false}. Refused up front when the object is not compiled unless allow_auto_compile=true."),
		  TEXT("job table {id, kind='update'} or nil") },
		{ TEXT("inst:skeletal_mesh(component_name?)"),
		  TEXT("Generated skeletal mesh path for a component after an update (first component when omitted). Generated meshes are transient objects."),
		  TEXT("{path, transient, component} or nil") },
		{ TEXT("inst:bake(opts)"),
		  TEXT("Bake to disk (compile HighQuality -> update -> save packages) as a pollable job. opts: {output_path (required, e.g. '/Game/Baked/Hero'), base_name, export_all_resources=false, constant_material_instances=false, replace_restricted_characters=true (UE 5.8+), prefixes={SkeletalMeshAssetPrefix='SK_', ...}, wait=false, timeout=900}. One bake at a time; outputs are saved to disk and are NOT undoable."),
		  TEXT("job table {id, kind='bake'} or nil") },
		{ TEXT("inst:clone() / inst:save_as(path)"),
		  TEXT("Clone() for a transient copy (registered); CloneStatic(package) to persist the instance as an asset."),
		  TEXT("instance handle / asset handle or nil") },
		{ TEXT("inst:release()"),
		  TEXT("Drop this rooted transient instance from the registry (same as mutable_release(id)); false for persisted instance assets."),
		  TEXT("boolean") },
		{ TEXT("co:help() / inst:help()"),
		  TEXT("Print the verbs of the Customizable Object / instance handle (this table)."),
		  TEXT("nil") },
	};

	struct FCompileArgs
	{
		NSAIMutableJobs::FCompileOptions Options;
		bool bWait = false;
		double TimeoutSeconds = 600.0;
	};

	bool ParseCompileArgs(const sol::optional<sol::table>& OptsOpt, FCompileArgs& Out, FString& Error)
	{
		using namespace NSAIMutableExtension;
		if (!OptsOpt.has_value()) return true;
		const sol::table& Opts = OptsOpt.value();
		static const TSet<FString> Allowed = {
			TEXT("async"), TEXT("wait"), TEXT("timeout"), TEXT("skip_if_compiled"), TEXT("skip_if_not_out_of_date"),
			TEXT("gather_references"), TEXT("optimization"), TEXT("texture_compression"), TEXT("silent") };
		if (!RejectUnknownKeys(Opts, Allowed, Error)) return false;
		if (!ReadBool(Opts, "async", Out.Options.bAsync, Error)) return false;
		if (!ReadBool(Opts, "wait", Out.bWait, Error)) return false;
		if (!ReadNumber(Opts, "timeout", Out.TimeoutSeconds, Error)) return false;
		if (!ReadBool(Opts, "skip_if_compiled", Out.Options.bSkipIfCompiled, Error)) return false;
		if (!ReadBool(Opts, "skip_if_not_out_of_date", Out.Options.bSkipIfNotOutOfDate, Error)) return false;
		if (!ReadBool(Opts, "gather_references", Out.Options.bGatherReferences, Error)) return false;
		if (!ReadString(Opts, "optimization", Out.Options.Optimization, Error)) return false;
		if (!ReadString(Opts, "texture_compression", Out.Options.TextureCompression, Error)) return false;
		if (!ReadBool(Opts, "silent", Out.Options.bSilent, Error)) return false;
		if (Out.TimeoutSeconds <= 0.0) { Error = TEXT("'timeout' must be > 0 seconds"); return false; }
		if (!NeoLuaEnum::Parse<ECustomizableObjectOptimizationLevel>(Out.Options.Optimization).IsSet())
		{
			Error = FString::Printf(TEXT("unknown optimization '%s'; expected one of %s"), *Out.Options.Optimization,
				*FString::Join(NeoLuaEnum::GetValueNames<ECustomizableObjectOptimizationLevel>(), TEXT(", ")));
			return false;
		}
		if (!NeoLuaEnum::Parse<ECustomizableObjectTextureCompression>(Out.Options.TextureCompression).IsSet())
		{
			Error = FString::Printf(TEXT("unknown texture_compression '%s'; expected one of %s"), *Out.Options.TextureCompression,
				*FString::Join(NeoLuaEnum::GetValueNames<ECustomizableObjectTextureCompression>(), TEXT(", ")));
			return false;
		}
		return true;
	}

	UCustomizableObject* ResolveObjectArg(const sol::object& Arg, FString& Error)
	{
		FString Path;
		if (Arg.is<std::string>())
		{
			Path = NeoLuaStr::ToFString(Arg.as<std::string>());
		}
		else if (Arg.is<sol::table>())
		{
			sol::object PathObj = Arg.as<sol::table>()["path"];
			if (PathObj.is<std::string>())
			{
				Path = NeoLuaStr::ToFString(PathObj.as<std::string>());
			}
		}
		if (Path.IsEmpty())
		{
			Error = TEXT("expected a Customizable Object path or handle");
			return nullptr;
		}
		UCustomizableObject* Object = NeoLuaAsset::ResolveWithRegistry<UCustomizableObject>(Path);
		if (!Object)
		{
			Error = FString::Printf(TEXT("'%s' is not a Customizable Object"), *Path);
		}
		return Object;
	}

	void LogJobStart(FLuaSessionData& Session, const TCHAR* Verb, const FJobSnapshot& Job)
	{
		Session.Log(FString::Printf(TEXT("[OK] %s -> job %d (%s, %s) on %s"), Verb, Job.Id, *Job.Kind, *Job.Status, *Job.Target));
	}

	/** Runs mutable_compile / co:compile for an already resolved object. */
	sol::object CompileObject(sol::this_state S, FLuaSessionData& Session, UCustomizableObject* Object,
		const sol::optional<sol::table>& OptsOpt, const TCHAR* Verb)
	{
		using namespace NSAIMutableExtension;
		sol::state_view Lua(S);
		FCompileArgs Args;
		FString Error;
		if (!ParseCompileArgs(OptsOpt, Args, Error))
		{
			Session.Log(FString::Printf(TEXT("[FAIL] %s -> %s"), Verb, *Error));
			return sol::lua_nil;
		}
		if (Args.bWait)
		{
			const TWeakObjectPtr<UCustomizableObject> WeakObject(Object);
			const NSAIMutableJobs::FCompileOptions Options = Args.Options;
			AwaitJob(S.lua_state(), FString(Verb), Args.TimeoutSeconds, [WeakObject, Options](FString& StartError) -> int32
			{
				UCustomizableObject* LiveObject = WeakObject.Get();
				if (!LiveObject)
				{
					StartError = TEXT("the Customizable Object is no longer available");
					return 0;
				}
				return NSAIMutableJobs::StartCompile(LiveObject, Options, StartError);
			});
			return sol::lua_nil; // AwaitAsync long-jumps through lua_yield.
		}
		const int32 JobId = NSAIMutableJobs::StartCompile(Object, Args.Options, Error);
		if (JobId <= 0)
		{
			Session.Log(FString::Printf(TEXT("[FAIL] %s -> %s"), Verb, *Error));
			return sol::lua_nil;
		}
		FJobSnapshot Job;
		NSAIMutableJobs::GetSnapshot(JobId, Job);
		LogJobStart(Session, Verb, Job);
		return NSAIMutableExtension::JobToTable(Lua, Job);
	}

	// ---- reflected settings (private CompileOptions UPROPERTYs are EditAnywhere, so FProperty writes are legal) ----

	bool IsSettingProperty(const FProperty* Property)
	{
		if (!Property->HasAnyPropertyFlags(CPF_Edit) || Property->HasAnyPropertyFlags(CPF_EditConst | CPF_Transient | CPF_Deprecated))
		{
			return false;
		}
		if (CastField<FBoolProperty>(Property) || CastField<FEnumProperty>(Property) || CastField<FNumericProperty>(Property))
		{
			return true;
		}
		return false;
	}

	FString ShortEnumName(const FString& Full)
	{
		int32 Index;
		return Full.FindLastChar(TEXT(':'), Index) ? Full.Mid(Index + 1) : Full;
	}

	TArray<FString> RuntimeEnumNames(const UEnum* Enum)
	{
		TArray<FString> Names;
		if (!Enum) return Names;
		for (int32 Index = 0; Index < Enum->NumEnums() - 1; ++Index)
		{
			if (Enum->HasMetaData(TEXT("Hidden"), Index)) continue;
			Names.Add(ShortEnumName(Enum->GetNameStringByIndex(Index)));
		}
		return Names;
	}

	sol::object SettingToLua(sol::state_view Lua, const FProperty* Property, const void* Value)
	{
		if (const FBoolProperty* Bool = CastField<FBoolProperty>(Property))
		{
			return sol::make_object(Lua, Bool->GetPropertyValue(Value));
		}
		if (const FEnumProperty* Enum = CastField<FEnumProperty>(Property))
		{
			const int64 Raw = Enum->GetUnderlyingProperty()->GetSignedIntPropertyValue(Value);
			const FString EnumName = Enum->GetEnum() ? ShortEnumName(Enum->GetEnum()->GetNameStringByValue(Raw)) : FString::FromInt(static_cast<int32>(Raw));
			return sol::make_object(Lua, NeoLuaStr::ToStdString(EnumName));
		}
		if (const FByteProperty* Byte = CastField<FByteProperty>(Property); Byte && Byte->Enum)
		{
			return sol::make_object(Lua, NeoLuaStr::ToStdString(ShortEnumName(Byte->Enum->GetNameStringByValue(Byte->GetPropertyValue(Value)))));
		}
		if (const FNumericProperty* Numeric = CastField<FNumericProperty>(Property))
		{
			return sol::make_object(Lua, Numeric->IsFloatingPoint()
				? Numeric->GetFloatingPointPropertyValue(Value)
				: static_cast<double>(Numeric->GetSignedIntPropertyValue(Value)));
		}
		return sol::lua_nil;
	}

	sol::table SettingsTable(sol::state_view Lua, const UCustomizableObject* Object)
	{
		sol::table Settings = Lua.create_table();
		for (TFieldIterator<FProperty> It(UCustomizableObject::StaticClass()); It; ++It)
		{
			if (!IsSettingProperty(*It))
			{
				continue;
			}
			Settings[NeoLuaStr::ToStdString(It->GetName())] = SettingToLua(Lua, *It, It->ContainerPtrToValuePtr<void>(Object));
		}
		return Settings;
	}

	/** Property-sized scratch memory that survives until the staged edits are applied. */
	struct FScratchValue
	{
		FProperty* Property;
		void* Memory;
		explicit FScratchValue(FProperty* InProperty)
			: Property(InProperty)
			, Memory(FMemory::Malloc(InProperty->GetSize(), InProperty->GetMinAlignment()))
		{
			Property->InitializeValue(Memory);
		}
		~FScratchValue()
		{
			Property->DestroyValue(Memory);
			FMemory::Free(Memory);
		}
		FScratchValue(const FScratchValue&) = delete;
		FScratchValue& operator=(const FScratchValue&) = delete;
	};

	bool LuaSettingToText(const FProperty* Property, const sol::object& Value, FString& OutText, FString& Error)
	{
		const FString Name = Property->GetName();
		if (CastField<FBoolProperty>(Property))
		{
			if (!Value.is<bool>()) { Error = FString::Printf(TEXT("setting %s expects a boolean"), *Name); return false; }
			OutText = Value.as<bool>() ? TEXT("True") : TEXT("False");
			return true;
		}
		UEnum* RuntimeEnum = nullptr;
		if (const FEnumProperty* Enum = CastField<FEnumProperty>(Property))
		{
			RuntimeEnum = Enum->GetEnum();
		}
		else if (const FByteProperty* Byte = CastField<FByteProperty>(Property); Byte && Byte->Enum)
		{
			RuntimeEnum = Byte->Enum;
		}
		if (RuntimeEnum)
		{
			if (!Value.is<std::string>()) { Error = FString::Printf(TEXT("setting %s expects an enum name"), *Name); return false; }
			const FString Requested = NeoLuaStr::ToFString(Value.as<std::string>());
			int64 Resolved = 0;
			if (!NeoLuaEnum::ParseRuntime(RuntimeEnum, Requested, Resolved))
			{
				Error = FString::Printf(TEXT("setting %s: unknown value '%s'; expected one of %s"), *Name, *Requested,
					*FString::Join(RuntimeEnumNames(RuntimeEnum), TEXT(", ")));
				return false;
			}
			OutText = ShortEnumName(RuntimeEnum->GetNameStringByValue(Resolved));
			return true;
		}
		if (CastField<FNumericProperty>(Property))
		{
			if (!Value.is<double>() || !FMath::IsFinite(Value.as<double>())) { Error = FString::Printf(TEXT("setting %s expects a finite number"), *Name); return false; }
			OutText = FString::SanitizeFloat(Value.as<double>());
			return true;
		}
		Error = FString::Printf(TEXT("setting %s has an unsupported type"), *Name);
		return false;
	}

	struct FStagedSetting
	{
		TUniquePtr<FScratchValue> Scratch;
		FString Text;
	};

	// Every key, type and value is validated into scratch memory before the object is touched.
	bool StageSettings(const sol::table& Values, TArray<FStagedSetting>& OutStaged, FString& Error)
	{
		for (const auto& Pair : Values)
		{
			if (!Pair.first.is<std::string>())
			{
				Error = TEXT("settings must be keyed by property name");
				return false;
			}
			const FString Key = NeoLuaStr::ToFString(Pair.first.as<std::string>());
			FProperty* Property = NeoLuaProperty::FindPropertyByName(UCustomizableObject::StaticClass(), Key);
			if (!Property || !IsSettingProperty(Property))
			{
				TArray<FString> Names;
				for (TFieldIterator<FProperty> It(UCustomizableObject::StaticClass()); It; ++It)
				{
					if (IsSettingProperty(*It)) Names.Add(It->GetName());
				}
				Error = FString::Printf(TEXT("unknown or read-only setting '%s'; editable settings: %s"), *Key, *FString::Join(Names, TEXT(", ")));
				return false;
			}
			FString Text;
			if (!LuaSettingToText(Property, Pair.second, Text, Error))
			{
				return false;
			}
			FStagedSetting Staged;
			Staged.Scratch = MakeUnique<FScratchValue>(Property);
			Staged.Text = Text;
			if (!Property->ImportText_Direct(*Text, Staged.Scratch->Memory, nullptr, PPF_None))
			{
				Error = FString::Printf(TEXT("invalid value '%s' for setting %s"), *Text, *Key);
				return false;
			}
			OutStaged.Add(MoveTemp(Staged));
		}
		return true;
	}

	void ApplySettings(UCustomizableObject* Object, const TArray<FStagedSetting>& Staged)
	{
		Object->Modify();
		for (const FStagedSetting& Setting : Staged)
		{
			FProperty* Property = Setting.Scratch->Property;
			Object->PreEditChange(Property);
			Property->CopyCompleteValue(Property->ContainerPtrToValuePtr<void>(Object), Setting.Scratch->Memory);
			FPropertyChangedEvent Event(Property, EPropertyChangeType::ValueSet);
			Object->PostEditChangeProperty(Event);
		}
		Object->MarkPackageDirty();
	}

	// ---- compiled-model metadata ----

	sol::object DefaultValueToLua(sol::state_view Lua, const UCustomizableObject* Object, const FString& Name, const FString& Type)
	{
		using namespace NSAIMutableExtension;
		using namespace NSAIMutableParams;
		if (Type == TEXT("Bool")) return sol::make_object(Lua, Object->GetBoolParameterDefaultValue(Name));
		if (Type == TEXT("Float")) return sol::make_object(Lua, static_cast<double>(Object->GetFloatParameterDefaultValue(Name)));
		if (Type == TEXT("Int"))
		{
			const int32 Index = Object->GetEnumParameterDefaultValue(Name);
			if (Index >= 0 && Index < Object->GetEnumParameterNumValues(Name))
			{
				return sol::make_object(Lua, NeoLuaStr::ToStdString(Object->GetEnumParameterValue(Name, Index)));
			}
			return sol::make_object(Lua, static_cast<double>(Index));
		}
		if (Type == TEXT("Color")) return ColorToTable(Lua, Object->GetColorParameterDefaultValue(Name));
		if (Type == TEXT("Transform")) return TransformToTable(Lua, Object->GetTransformParameterDefaultValue(Name));
		if (Type == TEXT("Projector")) return ProjectorToTable(Lua, Object->GetProjectorParameterDefaultValue(Name));
		if (Type == TEXT("Texture")) return AssetToLua(Lua, Object->GetTextureParameterDefaultValue(Name));
		if (Type == TEXT("SkeletalMesh")) return AssetToLua(Lua, Object->GetSkeletalMeshParameterDefaultValue(Name));
		if (Type == TEXT("Material")) return AssetToLua(Lua, Object->GetMaterialParameterDefaultValue(Name));
		return sol::lua_nil;
	}

	sol::table ParametersTable(sol::state_view Lua, const UCustomizableObject* Object)
	{
		using namespace NSAIMutableExtension;
		sol::table Items = Lua.create_table();
		const int32 Count = Object->GetParameterCount();
		for (int32 Index = 0; Index < Count; ++Index)
		{
			const FString Name = Object->GetParameterName(Index);
			const FString Type = NSAIMutableParams::ParameterTypeName(Object, Name);
			sol::table Item = Lua.create_table();
			Item["index"] = Index;
			Item["name"] = NeoLuaStr::ToStdString(Name);
			Item["type"] = NeoLuaStr::ToStdString(Type);
			Item["multidimensional"] = Object->IsParameterMultidimensional(Name);
			Item["default"] = DefaultValueToLua(Lua, Object, Name, Type);
			if (Type == TEXT("Int"))
			{
				sol::table Values = Lua.create_table();
				const int32 NumValues = Object->GetEnumParameterNumValues(Name);
				for (int32 ValueIndex = 0; ValueIndex < NumValues; ++ValueIndex)
				{
					Values[ValueIndex + 1] = NeoLuaStr::ToStdString(Object->GetEnumParameterValue(Name, ValueIndex));
				}
				Item["enum_values"] = Values;
			}
			Items[Index + 1] = Item;
		}
		return Items;
	}

	sol::table StatesTable(sol::state_view Lua, const UCustomizableObject* Object)
	{
		sol::table Items = Lua.create_table();
		const int32 Count = Object->GetStateCount();
		for (int32 Index = 0; Index < Count; ++Index)
		{
			const FString Name = Object->GetStateName(Index);
			sol::table Item = Lua.create_table();
			Item["index"] = Index;
			Item["name"] = NeoLuaStr::ToStdString(Name);
			sol::table Params = Lua.create_table();
			const int32 ParamCount = Object->GetStateParameterCount(Name);
			for (int32 ParamIndex = 0; ParamIndex < ParamCount; ++ParamIndex)
			{
				Params[ParamIndex + 1] = NeoLuaStr::ToStdString(Object->GetStateParameterName(Name, ParamIndex));
			}
			Item["parameters"] = Params;
			Items[Index + 1] = Item;
		}
		return Items;
	}

	sol::table ComponentsTable(sol::state_view Lua, const UCustomizableObject* Object)
	{
		using namespace NSAIMutableExtension;
		sol::table Items = Lua.create_table();
		const int32 Count = Object->GetComponentCount();
		for (int32 Index = 0; Index < Count; ++Index)
		{
			const FName Name = Object->GetComponentName(Index);
			sol::table Item = Lua.create_table();
			Item["index"] = Index;
			Item["name"] = NeoLuaStr::ToStdString(Name.ToString());
			Item["reference_skeletal_mesh"] = NSAIMutableParams::AssetToLua(Lua, Object->GetSkeletalMeshComponentReferenceSkeletalMesh(Name));
			Items[Index + 1] = Item;
		}
		return Items;
	}

	bool IsObjectCompiling(const UCustomizableObject* Object)
	{
		ICustomizableObjectEditorModule* Module = ICustomizableObjectEditorModule::Get();
		return Module && Object && Module->IsCompiling(*Object);
	}
}

namespace NSAIMutableExtension
{
	TArray<FLuaFunctionDoc> GetMutableLuaDocs()
	{
		return MutableDocs;
	}

	sol::table JobToTable(sol::state_view Lua, const FJobSnapshot& Job)
	{
		sol::table T = Lua.create_table();
		T["id"] = Job.Id;
		T["kind"] = NeoLuaStr::ToStdString(Job.Kind);
		T["status"] = NeoLuaStr::ToStdString(Job.Status);
		T["finished"] = Job.bFinished;
		T["cancel_requested"] = Job.bCancelRequested;
		T["target"] = NeoLuaStr::ToStdString(Job.Target);
		T["elapsed_seconds"] = Job.ElapsedSeconds;
		T["elapsed"] = Job.ElapsedSeconds;
		if (!Job.Error.IsEmpty())
		{
			T["error"] = NeoLuaStr::ToStdString(Job.Error);
		}
		if (Job.Kind == TEXT("compile") || Job.Kind == TEXT("bake"))
		{
			T["compiled"] = Job.bCompiled;
			T["warnings"] = Job.bWarnings;
			T["errors"] = Job.bErrors;
			T["request_failed"] = Job.bRequestFailed;
			T["skipped"] = Job.bSkipped;
		}
		if (Job.Kind == TEXT("update") || Job.Kind == TEXT("bake"))
		{
			if (!Job.UpdateResult.IsEmpty())
			{
				T["update_result"] = NeoLuaStr::ToStdString(Job.UpdateResult);
			}
		}
		if (Job.Kind == TEXT("bake"))
		{
			T["bake_success"] = Job.bBakeSuccess;
			sol::table Packages = Lua.create_table();
			for (int32 Index = 0; Index < Job.SavedPackages.Num(); ++Index)
			{
				const NSAIMutableJobs::FBakedPackage& Package = Job.SavedPackages[Index];
				sol::table P = Lua.create_table();
				P["asset_path"] = NeoLuaStr::ToStdString(Package.AssetPath);
				P["save_type"] = NeoLuaStr::ToStdString(Package.SaveType);
				P["prefix"] = NeoLuaStr::ToStdString(Package.Prefix);
				P["component"] = NeoLuaStr::ToStdString(Package.Component);
				Packages[Index + 1] = P;
			}
			T["saved_packages"] = Packages;
			T["saved_package_count"] = Job.SavedPackages.Num();
		}
		return T;
	}

	void BindMutableLua(sol::state& Lua, FLuaSessionData& Session)
	{
		// ---- mutable_support() ----
		Lua.set_function("mutable_support", [](sol::this_state S) -> sol::object
		{
			sol::state_view LuaView(S);
			sol::table T = LuaView.create_table();
			FString Reason;
			const bool bAvailable = NSAIMutableJobs::IsAvailable(Reason);
			T["ok"] = true;
			T["available"] = bAvailable;
			T["plugin_enabled"] = IPluginManager::Get().FindEnabledPlugin(TEXT("Mutable")).IsValid();
			T["engine_version"] = NeoLuaStr::ToStdString(FString::Printf(TEXT("%d.%d.%d"), ENGINE_MAJOR_VERSION, ENGINE_MINOR_VERSION, ENGINE_PATCH_VERSION));
			T["reason"] = NeoLuaStr::ToStdString(bAvailable ? FString(TEXT("ok")) : Reason);
			T["system_active"] = UCustomizableObjectSystem::IsCreated() && UCustomizableObjectSystem::IsActive();
			T["editor_module_loaded"] = ICustomizableObjectEditorModule::Get() != nullptr;
			T["bake_in_flight"] = NSAIMutableJobs::IsBakeInFlight();
			T["bake_guard_stuck"] = NSAIMutableJobs::IsEngineBakeGuardStuck();
			T["rooted_instances"] = NSAIMutableJobs::ListInstanceIds().Num();
			T["max_rooted_instances"] = NSAIMutableJobs::MaxRegisteredInstances();
			return T;
		});

		// ---- mutable_new(path, opts?) ----
		Lua.set_function("mutable_new", [&Session](const std::string& Path, sol::optional<sol::table> OptsOpt, sol::this_state S) -> sol::object
		{
			sol::state_view LuaView(S);
			const FString FPath = NeoLuaAsset::NormalizePath(NeoLuaStr::ToFString(Path));
			bool bSave = false;
			FString ParentPath;
			FString ParentGroup;
			FString Error;
			if (OptsOpt.has_value())
			{
				static const TSet<FString> Allowed = { TEXT("save"), TEXT("parent"), TEXT("parent_group") };
				if (!RejectUnknownKeys(OptsOpt.value(), Allowed, Error)
					|| !ReadBool(OptsOpt.value(), "save", bSave, Error)
					|| !ReadString(OptsOpt.value(), "parent", ParentPath, Error)
					|| !ReadString(OptsOpt.value(), "parent_group", ParentGroup, Error))
				{
					Session.Log(FString::Printf(TEXT("[FAIL] mutable_new(\"%s\") -> %s"), *FPath, *Error));
					return sol::lua_nil;
				}
			}
			FText Reason;
			if (!FPackageName::IsValidLongPackageName(FPath, false, &Reason))
			{
				Session.Log(FString::Printf(TEXT("[FAIL] mutable_new(\"%s\") -> invalid package path: %s"), *FPath, *Reason.ToString()));
				return sol::lua_nil;
			}
			if (FindPackage(nullptr, *FPath) || FPackageName::DoesPackageExist(FPath))
			{
				Session.Log(FString::Printf(TEXT("[FAIL] mutable_new(\"%s\") -> a package already exists at that path; choose a new name or delete_asset it first"), *FPath));
				return sol::lua_nil;
			}
			if (!ParentPath.IsEmpty())
			{
				UCustomizableObject* Parent = NeoLuaAsset::ResolveWithRegistry<UCustomizableObject>(ParentPath);
				if (!Parent)
				{
					Session.Log(FString::Printf(TEXT("[FAIL] mutable_new(\"%s\") -> parent '%s' is not a Customizable Object"), *FPath, *ParentPath));
					return sol::lua_nil;
				}
				Session.Log(FString::Printf(TEXT("[WARN] mutable_new(\"%s\") -> parent/parent_group are recorded but unsupported: the engine's NewCustomizableObject ignores ParentObject/ParentGroupNode and the node classes are private, so the child is not attached to '%s'"), *FPath, *ParentPath));
			}

			// Keep factory construction out of the undo record.
			const bool bSuspendSerialization = GEditor && GEditor->Trans && GEditor->IsTransactionActive();
			if (bSuspendSerialization)
			{
				GEditor->Trans->DisableObjectSerialization();
			}
			// Same factory path as UCustomizableObjectEditorFunctionLibrary::NewCustomizableObject
			// (CustomizableObjectEditorFunctionLibrary.cpp:99-103) minus its unconditional UPackage::Save
			// and Content Browser sync, so the 'save' opt keeps its meaning. UCustomizableObjectFactory is
			// UCLASS(MinimalAPI) (MuCOE/CustomizableObjectFactory.h:26), so only StaticClass is needed.
			const FString PackagePath = FPackageName::GetLongPackagePath(FPath);
			const FString AssetName = FPackageName::GetShortName(FPath);
			UObject* CreatedAsset = nullptr;
			{
				UCustomizableObjectFactory* Factory = NewObject<UCustomizableObjectFactory>(GetTransientPackage());
				FAssetToolsModule& AssetToolsModule = FModuleManager::LoadModuleChecked<FAssetToolsModule>("AssetTools");
				CreatedAsset = AssetToolsModule.Get().CreateAsset(AssetName, PackagePath, UCustomizableObject::StaticClass(), Factory);
			}
			if (bSuspendSerialization)
			{
				GEditor->Trans->EnableObjectSerialization();
			}
			UCustomizableObject* Created = Cast<UCustomizableObject>(CreatedAsset);
			if (!Created)
			{
				Session.Log(FString::Printf(TEXT("[FAIL] mutable_new(\"%s\") -> IAssetTools::CreateAsset with UCustomizableObjectFactory returned %s (see LogAssetTools)"), *FPath, CreatedAsset ? *CreatedAsset->GetClass()->GetName() : TEXT("null")));
				return sol::lua_nil;
			}
			Session.CreatedAssetsThisSegment.AddUnique(Created->GetPathName());
			Session.Log(FString::Printf(TEXT("[OK] mutable_new(\"%s\") -> created %s (base object node only; graph authoring is UI-only)"), *FPath, *Created->GetClass()->GetName()));

			if (bSave)
			{
				UEditorAssetSubsystem* AssetSubsystem = NeoLuaSubsystem::GetEditor<UEditorAssetSubsystem>();
				TGuardValue<bool> UnattendedGuard(GIsRunningUnattendedScript, true);
				const bool bSaved = AssetSubsystem && AssetSubsystem->SaveLoadedAsset(Created, /*bOnlyIfIsDirty*/ false);
				Session.Log(FString::Printf(TEXT("[%s] mutable_new(\"%s\") -> save %s"), bSaved ? TEXT("OK") : TEXT("FAIL"), *FPath, bSaved ? TEXT("succeeded") : TEXT("failed (see log)")));
			}

			sol::protected_function OpenAsset = LuaView["open_asset"];
			if (OpenAsset.valid())
			{
				sol::protected_function_result Opened = OpenAsset(Path);
				if (Opened.valid() && Opened.get<sol::object>().is<sol::table>())
				{
					return Opened.get<sol::object>();
				}
			}
			sol::table Info = LuaView.create_table();
			Info["path"] = NeoLuaStr::ToStdString(FPath);
			Info["class"] = NeoLuaStr::ToStdString(Created->GetClass()->GetPathName());
			return Info;
		});

		// ---- mutable_compile(co, opts?) ----
		Lua.set_function("mutable_compile", [&Session](sol::object Target, sol::optional<sol::table> OptsOpt, sol::this_state S) -> sol::object
		{
			FString Error;
			UCustomizableObject* Object = ResolveObjectArg(Target, Error);
			if (!Object)
			{
				Session.Log(FString::Printf(TEXT("[FAIL] mutable_compile() -> %s"), *Error));
				return sol::lua_nil;
			}
			return CompileObject(S, Session, Object, OptsOpt, TEXT("mutable_compile()"));
		});

		// ---- mutable_job_status(id) ----
		Lua.set_function("mutable_job_status", [&Session](int Id, sol::this_state S) -> sol::object
		{
			sol::state_view LuaView(S);
			FJobSnapshot Job;
			if (!NSAIMutableJobs::GetSnapshot(Id, Job))
			{
				Session.Log(FString::Printf(TEXT("[FAIL] mutable_job_status(%d) -> unknown job; use an id returned by mutable_compile / update / bake"), Id));
				return sol::lua_nil;
			}
			return JobToTable(LuaView, Job);
		});

		// ---- mutable_job_cancel(id, opts?) ----
		Lua.set_function("mutable_job_cancel", [&Session](int Id, sol::optional<sol::table> OptsOpt, sol::this_state S) -> sol::object
		{
			sol::state_view LuaView(S);
			bool bForce = false;
			FString Error;
			if (OptsOpt.has_value())
			{
				static const TSet<FString> Allowed = { TEXT("force") };
				if (!RejectUnknownKeys(OptsOpt.value(), Allowed, Error) || !ReadBool(OptsOpt.value(), "force", bForce, Error))
				{
					Session.Log(FString::Printf(TEXT("[FAIL] mutable_job_cancel(%d) -> %s"), Id, *Error));
					return sol::make_object(LuaView, false);
				}
			}
			const bool bOk = NSAIMutableJobs::Cancel(Id, bForce, Error);
			if (bOk)
			{
				Session.Log(FString::Printf(TEXT("[OK] mutable_job_cancel(%d) -> cancelled (CancelCompileRequests cancels every pending compile request in the editor)"), Id));
			}
			else
			{
				Session.Log(FString::Printf(TEXT("[FAIL] mutable_job_cancel(%d) -> %s"), Id, *Error));
			}
			return sol::make_object(LuaView, bOk);
		});

		// ---- mutable_jobs() ----
		Lua.set_function("mutable_jobs", [](sol::this_state S) -> sol::object
		{
			sol::state_view LuaView(S);
			sol::table Result = LuaView.create_table();
			sol::table Items = LuaView.create_table();
			int32 Index = 1;
			for (const FJobSnapshot& Job : NSAIMutableJobs::List())
			{
				Items[Index++] = JobToTable(LuaView, Job);
			}
			Result["items"] = Items;
			Result["total"] = Index - 1;
			Result["available"] = NSAIMutableJobs::IsAvailable();
			return Result;
		});

		// ---- mutable_instance(id_or_path) ----
		Lua.set_function("mutable_instance", [&Session](sol::object IdOrPath, sol::this_state S) -> sol::object
		{
			sol::state_view LuaView(S);
			FString Error;
			UCustomizableObjectInstance* Instance = ResolveInstanceByIdOrPath(IdOrPath, Error);
			if (!Instance)
			{
				Session.Log(FString::Printf(TEXT("[FAIL] mutable_instance() -> %s"), *Error));
				return sol::lua_nil;
			}
			return MakeInstanceHandle(LuaView, Instance, Session);
		});

		// ---- mutable_release(id) ----
		Lua.set_function("mutable_release", [&Session](int Id, sol::this_state S) -> sol::object
		{
			sol::state_view LuaView(S);
			const bool bOk = NSAIMutableJobs::ReleaseInstance(Id);
			Session.Log(bOk
				? FString::Printf(TEXT("[OK] mutable_release(%d) -> instance unrooted"), Id)
				: FString::Printf(TEXT("[FAIL] mutable_release(%d) -> unknown instance id"), Id));
			return sol::make_object(LuaView, bOk);
		});

		// ---- _enrich_customizable_object(handle) ----
		Lua.set_function("_enrich_customizable_object", [&Session](sol::table AssetObj, sol::this_state S)
		{
			sol::state_view LuaView(S);
			const FString FPath = NeoLuaStr::ToFString(AssetObj.get<std::string>("path"));
			UCustomizableObject* Object = NeoLuaAsset::ResolveWithRegistry<UCustomizableObject>(FPath);
			if (!Object) return;
			const TWeakObjectPtr<UCustomizableObject> WeakObject(Object);

			AssetObj["_help_text"] =
				"CustomizableObject (Mutable) enrichment.\n"
				"  info() — compiled/loading/child_object/compiling, parameter_count, state_count, component_count, components[], settings{}\n"
				"  list('parameters'|'states'|'components'|'enum_values', opts?) — compiled-model metadata (empty with [WARN] until compiled)\n"
				"  configure('settings', {bEnableMeshCache=true, MeshCompileType='LocalAndChildren', ...}) — reflected CompileOptions, validate-before-mutate\n"
				"  compile(opts?) — pollable compile job; {wait=true} yields until it finishes (see help('Mutable'))\n"
				"  create_instance(opts?) — rooted transient instance handle {state=, random=, seed=}\n"
				"  is_compiled() — UCustomizableObject::IsCompiled()\n"
				"Graph authoring (object/material/mesh nodes) is UI-only: the node classes are private to the CustomizableObjectEditor module.\n";

			auto Resolve = [WeakObject, &Session](const TCHAR* Verb) -> UCustomizableObject*
			{
				UCustomizableObject* Live = WeakObject.Get();
				if (!Live)
				{
					Session.Log(FString::Printf(TEXT("[FAIL] %s -> the Customizable Object is no longer loaded"), Verb));
				}
				return Live;
			};

			AssetObj.set_function("info", [Resolve, FPath](sol::table /*self*/, sol::this_state S2) -> sol::object
			{
				sol::state_view L2(S2);
				UCustomizableObject* Live = Resolve(TEXT("info()"));
				if (!Live) return sol::lua_nil;
				sol::table T = L2.create_table();
				T["path"] = NeoLuaStr::ToStdString(FPath);
				T["class"] = NeoLuaStr::ToStdString(Live->GetClass()->GetName());
				T["compiled"] = Live->IsCompiled();
				T["loading"] = Live->IsLoading();
				T["child_object"] = Live->IsChildObject();
				T["compiling"] = IsObjectCompiling(Live);
				T["parameter_count"] = Live->GetParameterCount();
				T["state_count"] = Live->GetStateCount();
				T["component_count"] = Live->GetComponentCount();
				sol::table Components = L2.create_table();
				for (int32 Index = 0; Index < Live->GetComponentCount(); ++Index)
				{
					Components[Index + 1] = NeoLuaStr::ToStdString(Live->GetComponentName(Index).ToString());
				}
				T["components"] = Components;
				T["settings"] = SettingsTable(L2, Live);
				T["available"] = NSAIMutableJobs::IsAvailable();
				return T;
			});

			AssetObj.set_function("is_compiled", [Resolve](sol::table /*self*/, sol::this_state S2) -> sol::object
			{
				sol::state_view L2(S2);
				UCustomizableObject* Live = Resolve(TEXT("is_compiled()"));
				return sol::make_object(L2, Live && Live->IsCompiled());
			});

			AssetObj.set_function("list", [Resolve, &Session](sol::table /*self*/, const std::string& Kind, sol::optional<sol::table> OptsOpt, sol::this_state S2) -> sol::object
			{
				sol::state_view L2(S2);
				UCustomizableObject* Live = Resolve(TEXT("list()"));
				if (!Live) return sol::lua_nil;
				const FString FKind = NeoLuaStr::ToFString(Kind).ToLower();
				if (FKind != TEXT("parameters") && FKind != TEXT("states") && FKind != TEXT("components") && FKind != TEXT("enum_values"))
				{
					Session.Log(FString::Printf(TEXT("[FAIL] list(\"%s\") -> unknown kind; expected parameters, states, components or enum_values"), *FKind));
					return sol::lua_nil;
				}
				if (!Live->IsCompiled())
				{
					Session.Log(FString::Printf(TEXT("[WARN] list(\"%s\") -> the Customizable Object is not compiled; compile it first (mutable_compile) to populate the model"), *FKind));
					return L2.create_table();
				}
				if (FKind == TEXT("parameters")) return ParametersTable(L2, Live);
				if (FKind == TEXT("states")) return StatesTable(L2, Live);
				if (FKind == TEXT("components")) return ComponentsTable(L2, Live);
				FString Parameter;
				FString Error;
				if (!OptsOpt.has_value() || !ReadString(OptsOpt.value(), "parameter", Parameter, Error) || Parameter.IsEmpty())
				{
					Session.Log(TEXT("[FAIL] list(\"enum_values\") -> opts.parameter (an Int parameter name) is required"));
					return sol::lua_nil;
				}
				if (NSAIMutableParams::ParameterTypeName(Live, Parameter) != TEXT("Int"))
				{
					Session.Log(FString::Printf(TEXT("[FAIL] list(\"enum_values\") -> '%s' is not an Int parameter"), *Parameter));
					return sol::lua_nil;
				}
				sol::table Values = L2.create_table();
				const int32 NumValues = Live->GetEnumParameterNumValues(Parameter);
				for (int32 Index = 0; Index < NumValues; ++Index)
				{
					Values[Index + 1] = NeoLuaStr::ToStdString(Live->GetEnumParameterValue(Parameter, Index));
				}
				return Values;
			});

			AssetObj.set_function("configure", [Resolve, &Session](sol::table /*self*/, const std::string& Id, sol::optional<sol::table> ValuesOpt, sol::this_state S2) -> sol::object
			{
				sol::state_view L2(S2);
				UCustomizableObject* Live = Resolve(TEXT("configure()"));
				if (!Live) return sol::make_object(L2, false);
				const FString FId = NeoLuaStr::ToFString(Id).ToLower();
				if (FId != TEXT("settings"))
				{
					Session.Log(FString::Printf(TEXT("[FAIL] configure(\"%s\") -> only 'settings' is configurable (reflected CompileOptions)"), *FId));
					return sol::make_object(L2, false);
				}
				if (!ValuesOpt.has_value())
				{
					Session.Log(TEXT("[FAIL] configure(\"settings\") -> a table of {property=value} is required"));
					return sol::make_object(L2, false);
				}
				TArray<FStagedSetting> Staged;
				FString Error;
				if (!StageSettings(ValuesOpt.value(), Staged, Error))
				{
					Session.Log(FString::Printf(TEXT("[FAIL] configure(\"settings\") -> %s (nothing was changed)"), *Error));
					return sol::make_object(L2, false);
				}
				if (Staged.Num() == 0)
				{
					Session.Log(TEXT("[WARN] configure(\"settings\") -> empty table, nothing to change"));
					return sol::make_object(L2, true);
				}
				if (!Session.EnsureAssetEditable(Live, TEXT("configure settings")))
				{
					Session.Log(FString::Printf(TEXT("[FAIL] configure(\"settings\") -> %s"), *Session.EditAccessFailure));
					return sol::make_object(L2, false);
				}
				{
					// Validation is complete: the transaction never needs Cancel().
					FScopedTransaction Transaction(LOCTEXT("ConfigureMutableSettings", "Configure Customizable Object settings"));
					ApplySettings(Live, Staged);
				}
				TArray<FString> Keys;
				for (const FStagedSetting& Setting : Staged)
				{
					Keys.Add(FString::Printf(TEXT("%s=%s"), *Setting.Scratch->Property->GetName(), *Setting.Text));
				}
				Session.Log(FString::Printf(TEXT("[OK] configure(\"settings\") -> %s"), *FString::Join(Keys, TEXT(", "))));
				return sol::make_object(L2, true);
			});

			AssetObj.set_function("compile", [Resolve, &Session](sol::table /*self*/, sol::optional<sol::table> OptsOpt, sol::this_state S2) -> sol::object
			{
				UCustomizableObject* Live = Resolve(TEXT("compile()"));
				if (!Live) return sol::lua_nil;
				return CompileObject(S2, Session, Live, OptsOpt, TEXT("compile()"));
			});

			AssetObj.set_function("create_instance", [Resolve, &Session](sol::table /*self*/, sol::optional<sol::table> OptsOpt, sol::this_state S2) -> sol::object
			{
				sol::state_view L2(S2);
				UCustomizableObject* Live = Resolve(TEXT("create_instance()"));
				if (!Live) return sol::lua_nil;
				FString State;
				bool bRandom = false;
				double Seed = 0.0;
				bool bHasSeed = false;
				FString Error;
				if (OptsOpt.has_value())
				{
					static const TSet<FString> Allowed = { TEXT("state"), TEXT("random"), TEXT("seed") };
					if (!RejectUnknownKeys(OptsOpt.value(), Allowed, Error)
						|| !ReadString(OptsOpt.value(), "state", State, Error)
						|| !ReadBool(OptsOpt.value(), "random", bRandom, Error)
						|| !ReadNumber(OptsOpt.value(), "seed", Seed, Error))
					{
						Session.Log(FString::Printf(TEXT("[FAIL] create_instance() -> %s"), *Error));
						return sol::lua_nil;
					}
					sol::object SeedObj = OptsOpt.value()["seed"];
					bHasSeed = SeedObj.valid() && !SeedObj.is<sol::lua_nil_t>();
				}
				if (!State.IsEmpty())
				{
					bool bFound = false;
					for (int32 Index = 0; Index < Live->GetStateCount() && !bFound; ++Index)
					{
						bFound = Live->GetStateName(Index) == State;
					}
					if (!bFound)
					{
						Session.Log(FString::Printf(TEXT("[FAIL] create_instance() -> unknown state '%s' (the object %s); use list('states')"), *State,
							Live->IsCompiled() ? TEXT("has no such state") : TEXT("is not compiled, so no states are known")));
						return sol::lua_nil;
					}
				}
				UCustomizableObjectInstance* Instance = Live->CreateInstance();
				if (!Instance)
				{
					Session.Log(TEXT("[FAIL] create_instance() -> CreateInstance returned null"));
					return sol::lua_nil;
				}
				int32 Id = NSAIMutableJobs::RegisterInstance(Instance, Error);
				if (Id <= 0)
				{
					Session.Log(FString::Printf(TEXT("[FAIL] create_instance() -> %s"), *Error));
					return sol::lua_nil;
				}
				if (!State.IsEmpty())
				{
					Instance->SetCurrentState(State);
				}
				if (bRandom || bHasSeed)
				{
					if (bHasSeed)
					{
						Instance->SetRandomValuesFromStream(FRandomStream(static_cast<int32>(Seed)));
					}
					else
					{
						Instance->SetRandomValues();
					}
				}
				Session.Log(FString::Printf(TEXT("[OK] create_instance() -> instance %d (%s)%s"), Id, *Instance->GetPathName(),
					Live->IsCompiled() ? TEXT("") : TEXT(" — object not compiled: parameter writes and updates are refused until it is")));
				return MakeInstanceHandle(L2, Instance, Session);
			});
		});
	}
}

#undef LOCTEXT_NAMESPACE

#endif // WITH_NSAI_MUTABLE_INTEGRATION
