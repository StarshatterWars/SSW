// Copyright 2026 Betide Studio. All Rights Reserved.
//
// Pollable jobs for the three asynchronous Mutable operations (Customizable
// Object compile, instance update, instance bake) plus the rooted registry of
// transient Customizable Object Instances handed out to Lua.
//
// Compile binds FCompileParams::CallbackNative (CustomizableObject.h:168),
// update binds the C++-only FInstanceUpdateNativeDelegate overload of
// UpdateSkeletalMeshAsyncResult (CustomizableObjectInstance.h:399) and bake
// reproduces UCustomizableObjectInstanceBaker (compile -> update -> sync bake,
// CustomizableObjectInstanceBaker.cpp:14-200) through the exported Internal
// entry points in MuCOE/CustomizableObjectInstanceBakingUtils.h, so no UCLASS
// receiver is needed: UHT skips declarations inside unrecognised #if blocks
// (UhtHeaderFileParser.cs:550,1187-1194), which rules out a guarded UCLASS in
// an optional integration module.

#pragma once

#include "CoreMinimal.h"

#ifndef WITH_NSAI_MUTABLE_INTEGRATION
#define WITH_NSAI_MUTABLE_INTEGRATION 0
#endif

#if WITH_NSAI_MUTABLE_INTEGRATION

#include "Lua/NeoLuaJobRegistry.h"

class UCustomizableObject;
class UCustomizableObjectInstance;

namespace NSAIMutableJobs
{
	struct FBakedPackage
	{
		FString AssetPath;
		/** EPackageSaveResolutionType name (NewFile | ReusedFile | ...). */
		FString SaveType;
		FString Prefix;
		FString Component;
	};

	struct FJobSnapshot : NeoLuaJobs::FJobSnapshotBase
	{
		// compile
		bool bCompiled = false;
		bool bWarnings = false;
		bool bErrors = false;
		bool bRequestFailed = false;
		bool bSkipped = false;
		// update (and the bake's internal update)
		FString UpdateResult;
		// bake
		bool bBakeSuccess = false;
		TArray<FBakedPackage> SavedPackages;
	};

	struct FCompileOptions
	{
		bool bAsync = true;
		bool bSkipIfCompiled = false;
		bool bSkipIfNotOutOfDate = true;
		bool bGatherReferences = false;
		/** ECustomizableObjectOptimizationLevel name. */
		FString Optimization = TEXT("FromCustomizableObject");
		/** ECustomizableObjectTextureCompression name. */
		FString TextureCompression = TEXT("Fast");
		/** Route through ICustomizableObjectEditorModule::CompileCustomizableObject(bSilent=true). */
		bool bSilent = true;
	};

	struct FBakeOptions
	{
		/** Required, e.g. /Game/_BindingTests/Bake. */
		FString OutputPath;
		FString BaseName;
		bool bExportAllResources = false;
		bool bConstantMaterialInstances = false;
		/** UE 5.8+ (FBakingConfiguration::bReplaceRestrictedCharacters); ignored by older engines. */
		bool bReplaceRestrictedCharacters = true;
		/** Prefix overrides keyed by FBakingConfiguration field name (SkeletalMeshAssetPrefix, ...). */
		TMap<FString, FString> Prefixes;
	};

	/** True when the Mutable system is created and enabled; OutError names the reason otherwise. */
	bool IsAvailable(FString& OutError);
	bool IsAvailable();

	/** Start a compile job (id > 0) or return 0 with OutError set. Refuses while the object is already compiling. */
	int32 StartCompile(UCustomizableObject* Object, const FCompileOptions& Options, FString& OutError);

	/** Start an instance update job. Refuses uncompiled objects unless bAllowUncompiled. */
	int32 StartUpdate(UCustomizableObjectInstance* Instance, bool bHighPriority, bool bAllowUncompiled, FString& OutError);

	/** Start a bake job. Single-flight: refuses while another bake is running. */
	int32 StartBake(UCustomizableObjectInstance* Instance, const FBakeOptions& Options, FString& OutError);

	bool GetSnapshot(int32 Id, FJobSnapshot& OutSnapshot);
	bool IsFinished(int32 Id);

	/**
	 * Cancel a running job. Only compile jobs can be cancelled, through
	 * ICustomizableObjectEditorModule::CancelCompileRequests, which cancels EVERY
	 * pending compile request in the editor; when other requests are queued the
	 * cancel is refused unless bForce.
	 */
	bool Cancel(int32 Id, bool bForce, FString& OutError);

	TArray<FJobSnapshot> List();

	bool IsBakeInFlight();

	/** True once a bake aborted after its compile stage: the engine's static guard stays set until restart. */
	bool IsEngineBakeGuardStuck();

	/** Cancels running jobs, releases rooted instances and drops all retained state. Called at module shutdown. */
	void Shutdown();

	// ---- transient instance registry (CreateInstance returns RF_Transient objects that only survive while rooted) ----

	int32 RegisterInstance(UCustomizableObjectInstance* Instance, FString& OutError);
	UCustomizableObjectInstance* FindInstance(int32 Id);
	int32 FindInstanceId(const UCustomizableObjectInstance* Instance);
	bool ReleaseInstance(int32 Id);
	TArray<int32> ListInstanceIds();
	int32 MaxRegisteredInstances();
}

#endif // WITH_NSAI_MUTABLE_INTEGRATION
