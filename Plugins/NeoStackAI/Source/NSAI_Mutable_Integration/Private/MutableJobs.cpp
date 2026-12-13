// Copyright 2026 Betide Studio. All Rights Reserved.

#include "MutableJobs.h"

#if WITH_NSAI_MUTABLE_INTEGRATION

#include "Lua/LuaEnumReflection.h"
#include "Misc/EngineVersionComparison.h"
#include "Misc/PackageName.h"
#include "Misc/ScopeLock.h"
#include "MuCO/CustomizableObject.h"
#include "MuCO/CustomizableObjectInstance.h"
#include "MuCO/CustomizableObjectSystem.h"
#include "MuCO/ICustomizableObjectEditorModule.h"
#include "MuCOE/CustomizableObjectInstanceBakingUtils.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"

namespace
{
	NeoLuaJobs::TNeoLuaJobRegistry<NSAIMutableJobs::FJobSnapshot>& Registry()
	{
		using namespace NSAIMutableJobs;
		static NeoLuaJobs::TNeoLuaJobRegistry<FJobSnapshot> Instance(64);
		return Instance;
	}

	// Objects a running job must keep alive (transient instances, bake clones). Released by the job's release callback.
	FCriticalSection RefsLock;
	TMap<int32, TArray<TStrongObjectPtr<UObject>>> JobRefs;

	void HoldRef(int32 JobId, UObject* Object)
	{
		if (!Object)
		{
			return;
		}
		FScopeLock Lock(&RefsLock);
		JobRefs.FindOrAdd(JobId).Add(TStrongObjectPtr<UObject>(Object));
	}

	void DropRefs(int32 JobId)
	{
		TArray<TStrongObjectPtr<UObject>> Dropped;
		{
			FScopeLock Lock(&RefsLock);
			JobRefs.RemoveAndCopyValue(JobId, Dropped);
		}
		Dropped.Empty();
	}

	// Bake is single-flight: the engine guards it with a static flag
	// (CustomizableObjectInstanceBakingUtils.cpp:354-391) that only reports failure
	// through the compile callback, so refuse up front with the running job id.
	FCriticalSection BakeLock;
	int32 BakeJobId = 0;
	// The engine flag only resets inside its instance-update callback (BakingUtils.cpp:357-369). A bake that aborts
	// after the compile stage (the engine's own baker does the same, CustomizableObjectInstanceBaker.cpp:60-70)
	// therefore leaves it set until the editor restarts; remember that so later bakes fail with a clear reason.
	bool bEngineBakeGuardStuck = false;

	// Rooted transient instances handed out to Lua. Bounded so a runaway script cannot pin memory forever.
	constexpr int32 MaxInstances = 32;
	FCriticalSection InstancesLock;
	TMap<int32, TStrongObjectPtr<UCustomizableObjectInstance>> Instances;
	int32 NextInstanceId = 1;

	FString ParamsSummary(const FCompileCallbackParams& Params)
	{
		return FString::Printf(TEXT("request_failed=%s warnings=%s errors=%s skipped=%s compiled=%s"),
			Params.bRequestFailed ? TEXT("true") : TEXT("false"),
			Params.bWarnings ? TEXT("true") : TEXT("false"),
			Params.bErrors ? TEXT("true") : TEXT("false"),
			Params.bSkipped ? TEXT("true") : TEXT("false"),
			Params.bCompiled ? TEXT("true") : TEXT("false"));
	}

	void OnCompileFinished(int32 JobId, const FCompileCallbackParams& Params)
	{
		using namespace NSAIMutableJobs;
		FJobSnapshot Current;
		if (!Registry().GetSnapshot(JobId, Current) || Current.bFinished)
		{
			return;
		}
		FString Status;
		FString Error;
		if (Current.bCancelRequested)
		{
			Status = TEXT("cancelled");
		}
		else if (Params.bRequestFailed)
		{
			Status = TEXT("failed");
			Error = TEXT("compile request failed (Mutable system unavailable or request rejected; see LogMutable)");
		}
		else if (Params.bSkipped)
		{
			Status = TEXT("skipped");
		}
		else if (Params.bErrors || !Params.bCompiled)
		{
			Status = TEXT("failed");
			Error = FString::Printf(TEXT("compile finished with errors (%s); see the Output Log / Mutable message log"), *ParamsSummary(Params));
		}
		else
		{
			Status = TEXT("completed");
		}
		Registry().Finish(JobId, Status, [&](FJobSnapshot& S)
		{
			S.bCompiled = Params.bCompiled;
			S.bWarnings = Params.bWarnings;
			S.bErrors = Params.bErrors;
			S.bRequestFailed = Params.bRequestFailed;
			S.bSkipped = Params.bSkipped;
			if (!Error.IsEmpty())
			{
				S.Error = Error;
			}
		});
		DropRefs(JobId);
	}

	void OnUpdateFinished(int32 JobId, const FUpdateContext& Context)
	{
		using namespace NSAIMutableJobs;
		const bool bValid = UCustomizableObjectSystem::IsUpdateResultValid(Context.UpdateResult);
		const FString ResultName = NeoLuaEnum::ToString(Context.UpdateResult);
		Registry().Finish(JobId, bValid ? TEXT("completed") : TEXT("failed"), [&](FJobSnapshot& S)
		{
			S.UpdateResult = ResultName;
			if (!bValid)
			{
				S.Error = FString::Printf(TEXT("instance update finished with %s"), *ResultName);
			}
		});
	}

	void FinishBake(int32 JobId, const FString& Status, TFunctionRef<void(NSAIMutableJobs::FJobSnapshot&)> Mutator)
	{
		Registry().Finish(JobId, Status, Mutator);
		FScopeLock Lock(&BakeLock);
		if (BakeJobId == JobId)
		{
			BakeJobId = 0;
		}
	}

#if !UE_VERSION_OLDER_THAN(5, 8, 0)
	FString DeriveComponentSection(const UPackage* Package, const FResourceBakingData& Data, const FString& UserGivenName)
	{
		if (!Package)
		{
			return FString();
		}
		FString Name = FPackageName::GetShortName(Package->GetName());
		if (!Data.Prefix.IsEmpty() && Name.StartsWith(Data.Prefix, ESearchCase::CaseSensitive))
		{
			Name.RightChopInline(Data.Prefix.Len());
		}
		const FString Tail = (UserGivenName.IsEmpty() ? FString() : UserGivenName + TEXT("_")) + Data.ResourceName + Data.UniqueAssetNameValueSuffix;
		if (!Tail.IsEmpty() && Name.EndsWith(Tail, ESearchCase::CaseSensitive))
		{
			Name.LeftChopInline(Tail.Len());
		}
		else
		{
			// Names are rewritten during the bake (restricted characters, renames); do not guess.
			return FString();
		}
		Name.RemoveFromEnd(TEXT("_"), ESearchCase::CaseSensitive);
		return Name;
	}
#endif

	void RunSyncBake(int32 JobId, UCustomizableObjectInstance& Clone, const FBakingConfiguration& Config)
	{
		using namespace NSAIMutableJobs;
		// Mirrors UCustomizableObjectInstanceBaker::Bake (CustomizableObjectInstanceBaker.cpp:112-168):
		// unattended so no prompt can block the headless editor, packages are saved to disk.
		TGuardValue<bool> UnattendedGuard(GIsRunningUnattendedScript, true);
		TArray<FBakedPackage> Saved;
#if UE_VERSION_OLDER_THAN(5, 8, 0)
		TMap<UPackage*, EPackageSaveResolutionType> SavedPackages;
		const bool bOk = BakeCustomizableObjectInstance(Clone, Config, /*bIsUnattendedExecution*/ true, SavedPackages);
		for (const TPair<UPackage*, EPackageSaveResolutionType>& Pair : SavedPackages)
		{
			FBakedPackage& Entry = Saved.AddDefaulted_GetRef();
			Entry.AssetPath = Pair.Key ? Pair.Key->GetPathName() : FString();
			Entry.SaveType = NeoLuaEnum::ToString(Pair.Value);
		}
#else
		TMap<UPackage*, const FResourceBakingData> SavedPackages;
		const bool bOk = BakeCustomizableObjectInstance(Clone, Config, /*bIsUnattendedExecution*/ true, SavedPackages);
		for (const TPair<UPackage*, const FResourceBakingData>& Pair : SavedPackages)
		{
			FBakedPackage& Entry = Saved.AddDefaulted_GetRef();
			Entry.AssetPath = Pair.Key ? Pair.Key->GetPathName() : FString();
			Entry.SaveType = NeoLuaEnum::ToString(Pair.Value.SaveResolutionType);
			// FResourceBakingData::Get*Section() are member functions of a non-exported class
			// (MuCOE/CustomizableObjectInstanceBakingUtils.h:24,74,80; only the free functions at :17,:198,:209,:223
			// carry CUSTOMIZABLEOBJECTEDITOR_API), so read the public fields (:126-144) and derive the component
			// section from the saved name: Prefix + Component_ + UserGiven_ + ResourceName + Suffix
			// (CustomizableObjectInstanceBakingUtils.cpp:44-48).
			Entry.Prefix = Pair.Value.Prefix;
			Entry.Component = DeriveComponentSection(Pair.Key, Pair.Value, Config.OutputFilesBaseName);
		}
#endif
		FinishBake(JobId, bOk ? TEXT("completed") : TEXT("failed"), [&](FJobSnapshot& S)
		{
			S.bBakeSuccess = bOk;
			S.SavedPackages = MoveTemp(Saved);
			if (!bOk)
			{
				S.Error = TEXT("bake reported failure (see LogMutable for the resource that could not be saved)");
			}
		});
	}
}

namespace NSAIMutableJobs
{
	bool IsAvailable(FString& OutError)
	{
		// GetInstance creates the singleton on first use, exactly as any compile or update would.
		UCustomizableObjectSystem* System = UCustomizableObjectSystem::GetInstance();
		if (!System || !UCustomizableObjectSystem::IsActive())
		{
			OutError = TEXT("the Mutable system is not active (UCustomizableObjectSystem::IsActive() is false); check Project Settings > Plugins > Mutable");
			return false;
		}
		if (!ICustomizableObjectEditorModule::Get())
		{
			OutError = TEXT("the CustomizableObjectEditor module is not loaded");
			return false;
		}
		return true;
	}

	bool IsAvailable()
	{
		FString Unused;
		return IsAvailable(Unused);
	}

	int32 StartCompile(UCustomizableObject* Object, const FCompileOptions& Options, FString& OutError)
	{
		check(IsInGameThread());
		if (!Object)
		{
			OutError = TEXT("customizable object required");
			return 0;
		}
		if (!IsAvailable(OutError))
		{
			return 0;
		}
		const TOptional<ECustomizableObjectOptimizationLevel> Optimization =
			NeoLuaEnum::Parse<ECustomizableObjectOptimizationLevel>(Options.Optimization);
		if (!Optimization.IsSet())
		{
			OutError = FString::Printf(TEXT("unknown optimization '%s'; expected one of %s"), *Options.Optimization,
				*FString::Join(NeoLuaEnum::GetValueNames<ECustomizableObjectOptimizationLevel>(), TEXT(", ")));
			return 0;
		}
		const TOptional<ECustomizableObjectTextureCompression> TextureCompression =
			NeoLuaEnum::Parse<ECustomizableObjectTextureCompression>(Options.TextureCompression);
		if (!TextureCompression.IsSet())
		{
			OutError = FString::Printf(TEXT("unknown texture_compression '%s'; expected one of %s"), *Options.TextureCompression,
				*FString::Join(NeoLuaEnum::GetValueNames<ECustomizableObjectTextureCompression>(), TEXT(", ")));
			return 0;
		}
		ICustomizableObjectEditorModule* Module = ICustomizableObjectEditorModule::Get();
		if (Module->IsCompiling(*Object))
		{
			OutError = FString::Printf(TEXT("'%s' already has a compile request queued or running; poll mutable_jobs() and retry when it finishes"), *Object->GetPathName());
			return 0;
		}
		if (Object->IsLoading())
		{
			OutError = FString::Printf(TEXT("'%s' is still loading; retry in a few frames"), *Object->GetPathName());
			return 0;
		}

		const TWeakObjectPtr<UCustomizableObject> WeakObject(Object);
		const int32 JobId = Registry().Start(
			TEXT("compile"),
			Object->GetPathName(),
			[WeakObject](FString& CancelError) -> bool
			{
				ICustomizableObjectEditorModule* EditorModule = ICustomizableObjectEditorModule::Get();
				if (!EditorModule)
				{
					CancelError = TEXT("the CustomizableObjectEditor module is not loaded");
					return false;
				}
				// Engine semantics: force-finishes the current request and clears every pending one
				// (CustomizableObjectEditorModule.cpp:1532-1536). No per-object cancel exists.
				EditorModule->CancelCompileRequests();
				return true;
			},
			[]() {});
		HoldRef(JobId, Object);

		FCompileParams Params;
		Params.bAsync = Options.bAsync;
		Params.bSkipIfCompiled = Options.bSkipIfCompiled;
		Params.bSkipIfNotOutOfDate = Options.bSkipIfNotOutOfDate;
		Params.bGatherReferences = Options.bGatherReferences;
		Params.OptimizationLevel = Optimization.GetValue();
		Params.TextureCompression = TextureCompression.GetValue();
		Params.CallbackNative = FCompileNativeDelegate::CreateLambda([JobId, WeakObject](const FCompileCallbackParams& CallbackParams)
		{
			// The bSkipIfCompiled skip only sets bSkipped (CustomizableObjectCompiler.cpp:249-257), unlike the
			// out-of-date skip (:266-270); derive compiled from the object so the snapshot mirrors IsCompiled().
			FCompileCallbackParams Adjusted = CallbackParams;
			if (Adjusted.bSkipped && !Adjusted.bCompiled && WeakObject.IsValid())
			{
				Adjusted.bCompiled = WeakObject->IsCompiled();
			}
			OnCompileFinished(JobId, Adjusted);
		});

		if (Options.bSilent)
		{
			// Same call the public Compile() makes (CustomizableObject.cpp:1734-1738) minus the notifications.
			Module->CompileCustomizableObject(*Object, &Params, /*bSilent*/ true, /*bForce*/ true);
		}
		else
		{
			Object->Compile(Params);
		}

		// Synchronous compiles (and refused requests) fire the callback before returning; release refs then.
		if (Registry().IsFinished(JobId))
		{
			DropRefs(JobId);
		}
		return JobId;
	}

	int32 StartUpdate(UCustomizableObjectInstance* Instance, bool bHighPriority, bool bAllowUncompiled, FString& OutError)
	{
		check(IsInGameThread());
		if (!Instance)
		{
			OutError = TEXT("customizable object instance required");
			return 0;
		}
		UCustomizableObject* Object = Instance->GetCustomizableObject();
		if (!Object)
		{
			OutError = TEXT("the instance has no Customizable Object (SetObject first)");
			return 0;
		}
		if (!Object->IsCompiled() && !bAllowUncompiled)
		{
			OutError = FString::Printf(TEXT("Customizable Object '%s' is not compiled; run mutable_compile(...) first or pass allow_auto_compile=true to let the update report ErrorUncompiled (or auto-compile when the Mutable editor setting allows it)"), *Object->GetPathName());
			return 0;
		}
		if (!IsAvailable(OutError))
		{
			return 0;
		}

		const int32 JobId = Registry().Start(TEXT("update"), Instance->GetPathName(), nullptr, []() {});
		HoldRef(JobId, Instance);
		HoldRef(JobId, Object);

		FInstanceUpdateNativeDelegate Delegate;
		Delegate.AddLambda([JobId](const FUpdateContext& Context)
		{
			OnUpdateFinished(JobId, Context);
			DropRefs(JobId);
		});
		// C++-only overload (CustomizableObjectInstance.h:399); bIgnoreCloseDist is ignored by the engine.
		Instance->UpdateSkeletalMeshAsyncResult(Delegate, /*bIgnoreCloseDist*/ false, bHighPriority);
		return JobId;
	}

	int32 StartBake(UCustomizableObjectInstance* Instance, const FBakeOptions& Options, FString& OutError)
	{
		check(IsInGameThread());
		if (!Instance)
		{
			OutError = TEXT("customizable object instance required");
			return 0;
		}
		UCustomizableObject* Object = Instance->GetCustomizableObject();
		if (!Object)
		{
			OutError = TEXT("the instance has no Customizable Object (SetObject first)");
			return 0;
		}
		if (Options.OutputPath.IsEmpty())
		{
			OutError = TEXT("output_path is required (e.g. '/Game/Baked/MyCharacter')");
			return 0;
		}
		if (!Options.OutputPath.StartsWith(TEXT("/")) || Options.OutputPath.EndsWith(TEXT("/")))
		{
			OutError = FString::Printf(TEXT("output_path '%s' must be a package folder such as '/Game/Baked' (leading slash, no trailing slash)"), *Options.OutputPath);
			return 0;
		}
		if (!IsAvailable(OutError))
		{
			return 0;
		}
		{
			FScopeLock Lock(&BakeLock);
			if (BakeJobId != 0)
			{
				OutError = FString::Printf(TEXT("bake job %d is still running; the engine bakes one instance at a time"), BakeJobId);
				return 0;
			}
			if (bEngineBakeGuardStuck)
			{
				OutError = TEXT("a previous bake aborted after its compile stage; the engine's single-flight bake guard (CustomizableObjectInstanceBakingUtils.cpp:354-369) only resets after an instance update, so no further bake can run until the editor restarts");
				return 0;
			}
		}

		// Bake a transient clone so an instance open in an editor is never mutated (CustomizableObjectInstanceBaker.cpp:45).
		UCustomizableObjectInstance* Clone = Instance->Clone();
		if (!Clone)
		{
			OutError = TEXT("could not clone the instance for baking");
			return 0;
		}

		const TSharedRef<FBakingConfiguration> Config = MakeShared<FBakingConfiguration>();
		Config->OutputPath = Options.OutputPath;
		Config->OutputFilesBaseName = Options.BaseName;
		Config->bExportAllResourcesOnBake = Options.bExportAllResources;
		Config->bGenerateConstantMaterialInstancesOnBake = Options.bConstantMaterialInstances;
#if !UE_VERSION_OLDER_THAN(5, 8, 0)
		Config->bReplaceRestrictedCharacters = Options.bReplaceRestrictedCharacters;
#endif
		for (const TPair<FString, FString>& Prefix : Options.Prefixes)
		{
			if (Prefix.Key == TEXT("SkeletalMeshAssetPrefix")) Config->SkeletalMeshAssetPrefix = Prefix.Value;
			else if (Prefix.Key == TEXT("SkeletonAssetPrefix")) Config->SkeletonAssetPrefix = Prefix.Value;
			else if (Prefix.Key == TEXT("PhysicsAssetPrefix")) Config->PhysicsAssetPrefix = Prefix.Value;
			else if (Prefix.Key == TEXT("TextureAssetPrefix")) Config->TextureAssetPrefix = Prefix.Value;
			else if (Prefix.Key == TEXT("MaterialAssetPrefix")) Config->MaterialAssetPrefix = Prefix.Value;
			else if (Prefix.Key == TEXT("MaterialInstanceAssetPrefix")) Config->MaterialInstanceAssetPrefix = Prefix.Value;
			else if (Prefix.Key == TEXT("MaterialDynamicInstanceAssetPrefix")) Config->MaterialDynamicInstanceAssetPrefix = Prefix.Value;
			else if (Prefix.Key == TEXT("MaterialConstantInstanceAssetPrefix")) Config->MaterialConstantInstanceAssetPrefix = Prefix.Value;
		}

		const int32 JobId = Registry().Start(TEXT("bake"), Instance->GetPathName(), nullptr, []() {});
		HoldRef(JobId, Clone);
		HoldRef(JobId, Object);
		{
			FScopeLock Lock(&BakeLock);
			BakeJobId = JobId;
		}

		const TWeakObjectPtr<UCustomizableObjectInstance> WeakClone(Clone);
		FCompileNativeDelegate OnCompiled = FCompileNativeDelegate::CreateLambda(
			[JobId, WeakClone, Config](const FCompileCallbackParams& Params)
			{
				UCustomizableObjectInstance* LiveClone = WeakClone.Get();
				if (Params.bRequestFailed || Params.bErrors || !Params.bCompiled || !LiveClone)
				{
					if (!Params.bRequestFailed)
					{
						// The engine accepted the request (its guard is set) but no update will run to clear it.
						FScopeLock Lock(&BakeLock);
						bEngineBakeGuardStuck = true;
					}
					FinishBake(JobId, TEXT("failed"), [&](FJobSnapshot& S)
					{
						S.bCompiled = Params.bCompiled;
						S.bErrors = Params.bErrors;
						S.bWarnings = Params.bWarnings;
						S.bRequestFailed = Params.bRequestFailed;
						S.bSkipped = Params.bSkipped;
						S.Error = Params.bRequestFailed
							? TEXT("bake compile request failed (another bake is scheduled or the instance has no Customizable Object)")
							: FString::Printf(TEXT("bake compile finished without a usable model (%s)"), *ParamsSummary(Params));
					});
					DropRefs(JobId);
					return;
				}
				Registry().Update(JobId, [&](FJobSnapshot& S)
				{
					S.bCompiled = true;
					S.bWarnings = Params.bWarnings;
					S.bErrors = Params.bErrors;
					S.bSkipped = Params.bSkipped;
				});

				FInstanceUpdateNativeDelegate OnUpdated;
				OnUpdated.AddLambda([JobId, WeakClone, Config](const FUpdateContext& Context)
				{
					UCustomizableObjectInstance* UpdatedClone = WeakClone.Get();
					const FString ResultName = NeoLuaEnum::ToString(Context.UpdateResult);
					if (!UpdatedClone || !UCustomizableObjectSystem::IsUpdateResultValid(Context.UpdateResult))
					{
						FinishBake(JobId, TEXT("failed"), [&](FJobSnapshot& S)
						{
							S.UpdateResult = ResultName;
							S.Error = FString::Printf(TEXT("bake update finished with %s; nothing was saved"), *ResultName);
						});
						DropRefs(JobId);
						return;
					}
					Registry().Update(JobId, [&](FJobSnapshot& S) { S.UpdateResult = ResultName; });
					RunSyncBake(JobId, *UpdatedClone, *Config);
					DropRefs(JobId);
				});
				// Forces bBake/high-priority context and the Unreal pixel-format override (BakingUtils.cpp:413-441).
				ScheduleInstanceUpdateForBaking(*LiveClone, OnUpdated);
			});

		// HighQuality texture compile; recompiles unless the last compile already used HD compression (BakingUtils.cpp:393-409).
		ScheduleCOCompilationForBaking(*Clone, OnCompiled);
		return JobId;
	}

	bool GetSnapshot(int32 Id, FJobSnapshot& OutSnapshot)
	{
		return Registry().GetSnapshot(Id, OutSnapshot);
	}

	bool IsFinished(int32 Id)
	{
		return Registry().IsFinished(Id);
	}

	bool Cancel(int32 Id, bool bForce, FString& OutError)
	{
		FJobSnapshot Snapshot;
		if (!Registry().GetSnapshot(Id, Snapshot))
		{
			OutError = FString::Printf(TEXT("unknown job %d"), Id);
			return false;
		}
		if (Snapshot.bFinished)
		{
			OutError = FString::Printf(TEXT("job %d already finished (%s)"), Id, *Snapshot.Status);
			return false;
		}
		if (Snapshot.Kind != TEXT("compile"))
		{
			OutError = FString::Printf(TEXT("%s jobs cannot be cancelled: the engine exposes no cancel for instance updates or bakes; wait for job %d to finish"), *Snapshot.Kind, Id);
			return false;
		}
		ICustomizableObjectEditorModule* Module = ICustomizableObjectEditorModule::Get();
		if (!Module)
		{
			OutError = TEXT("the CustomizableObjectEditor module is not loaded");
			return false;
		}
		const int32 NumRequests = Module->GetNumCompileRequests();
		if (NumRequests > 1 && !bForce)
		{
			OutError = FString::Printf(TEXT("%d compile requests are queued in the editor and CancelCompileRequests cancels all of them; pass force=true to cancel everything"), NumRequests);
			return false;
		}
		if (!Registry().Cancel(Id, OutError))
		{
			return false;
		}
		// A pending (not yet started) request is cleared without a callback; settle the job here.
		Registry().Finish(Id, TEXT("cancelled"), [](FJobSnapshot& S)
		{
			if (S.Error.IsEmpty())
			{
				S.Error = TEXT("cancelled before the compiler produced a model");
			}
		});
		DropRefs(Id);
		return true;
	}

	TArray<FJobSnapshot> List()
	{
		return Registry().List();
	}

	bool IsBakeInFlight()
	{
		FScopeLock Lock(&BakeLock);
		return BakeJobId != 0;
	}

	bool IsEngineBakeGuardStuck()
	{
		FScopeLock Lock(&BakeLock);
		return bEngineBakeGuardStuck;
	}

	void Shutdown()
	{
		Registry().Shutdown();
		{
			FScopeLock Lock(&RefsLock);
			JobRefs.Empty();
		}
		{
			FScopeLock Lock(&BakeLock);
			BakeJobId = 0;
		}
		{
			FScopeLock Lock(&InstancesLock);
			Instances.Empty();
		}
	}

	int32 RegisterInstance(UCustomizableObjectInstance* Instance, FString& OutError)
	{
		if (!Instance)
		{
			OutError = TEXT("instance required");
			return 0;
		}
		FScopeLock Lock(&InstancesLock);
		for (const TPair<int32, TStrongObjectPtr<UCustomizableObjectInstance>>& Pair : Instances)
		{
			if (Pair.Value.Get() == Instance)
			{
				return Pair.Key;
			}
		}
		if (Instances.Num() >= MaxInstances)
		{
			OutError = FString::Printf(TEXT("the instance registry holds %d rooted instances; call mutable_release(id) on instances you no longer need"), MaxInstances);
			return 0;
		}
		const int32 Id = NextInstanceId++;
		Instances.Add(Id, TStrongObjectPtr<UCustomizableObjectInstance>(Instance));
		return Id;
	}

	UCustomizableObjectInstance* FindInstance(int32 Id)
	{
		FScopeLock Lock(&InstancesLock);
		const TStrongObjectPtr<UCustomizableObjectInstance>* Found = Instances.Find(Id);
		return Found ? Found->Get() : nullptr;
	}

	int32 FindInstanceId(const UCustomizableObjectInstance* Instance)
	{
		if (!Instance)
		{
			return 0;
		}
		FScopeLock Lock(&InstancesLock);
		for (const TPair<int32, TStrongObjectPtr<UCustomizableObjectInstance>>& Pair : Instances)
		{
			if (Pair.Value.Get() == Instance)
			{
				return Pair.Key;
			}
		}
		return 0;
	}

	bool ReleaseInstance(int32 Id)
	{
		FScopeLock Lock(&InstancesLock);
		return Instances.Remove(Id) > 0;
	}

	TArray<int32> ListInstanceIds()
	{
		FScopeLock Lock(&InstancesLock);
		TArray<int32> Ids;
		Instances.GetKeys(Ids);
		Ids.Sort();
		return Ids;
	}

	int32 MaxRegisteredInstances()
	{
		return MaxInstances;
	}
}

#endif // WITH_NSAI_MUTABLE_INTEGRATION
