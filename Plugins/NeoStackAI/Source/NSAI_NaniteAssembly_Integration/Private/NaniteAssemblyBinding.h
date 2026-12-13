// Copyright 2026 Betide Studio. All Rights Reserved.
//
// Nanite Assembly builder. Lua verbs nanite_assembly_build /
// nanite_assembly_info / nanite_assembly_support over
// UNaniteAssemblyStaticMeshBuilder (Engine/Plugins/Experimental/
// NaniteAssemblyEditorUtils, UE 5.7+). The native staging/build API below is
// what the Lua verbs and the NeoStack.GeometryScripting.NaniteAssembly* tests
// share, so the tests never have to go through a Lua state for the mutation.

#pragma once

#ifndef WITH_NSAI_NANITEASSEMBLY_INTEGRATION
#define WITH_NSAI_NANITEASSEMBLY_INTEGRATION 0
#endif
#ifndef WITH_NSAI_NANITE_ASSEMBLY
#define WITH_NSAI_NANITE_ASSEMBLY 0
#endif

#include "CoreMinimal.h"
#include "Lua/LuaBindingRegistry.h"

namespace sol { class state; }

namespace NSAINaniteAssemblyExtension
{
	// Docs table for help("NaniteAssembly"); present in every configuration.
	const TArray<FLuaFunctionDoc>& GetNaniteAssemblyLuaDocs();
	// Binds the three globals. When WITH_NSAI_NANITE_ASSEMBLY is 0 the globals
	// are still bound and return a structured {ok=false, error=...} table.
	void BindNaniteAssemblyLua(sol::state& Lua, FLuaSessionData& Session);
}

#if WITH_NSAI_NANITEASSEMBLY_INTEGRATION && WITH_NSAI_NANITE_ASSEMBLY

#include "Math/Transform.h"
#include "NaniteAssemblyBuilder.h"

class UStaticMesh;
class UMaterialInterface;

namespace NSAINaniteAssembly
{
	// Lua enum names for ENaniteAssemblyPartMaterialMerge
	// (NaniteAssemblyBuilder.h:10-28): identical_materials | slot_names | material_indices.
	bool ParseMaterialMerge(const FString& Name, ENaniteAssemblyPartMaterialMerge& OutMerge, FString& Error);
	const TCHAR* MaterialMergeToString(ENaniteAssemblyPartMaterialMerge Merge);

	struct FPartRequest
	{
		FString MeshPath;
		TArray<FTransform> Transforms;
		ENaniteAssemblyPartMaterialMerge Merge = ENaniteAssemblyPartMaterialMerge::MergeIdenticalMaterials;
		TArray<FString> MaterialOverridePaths;
	};

	struct FBuildRequest
	{
		TArray<FPartRequest> Parts;
		FString OutputPath;
		bool bOverwrite = false;
		bool bSave = false;
		bool bWaitForCompile = true;
	};

	struct FStagedPart
	{
		UStaticMesh* Mesh = nullptr;
		TArray<FTransform> Transforms;
		FNaniteAssemblyMaterialMergeOptions MergeOptions;
	};

	struct FStagedBuild
	{
		TArray<FStagedPart> Parts;
		FString PackageName;
		FString AssetName;
		FString ObjectPath;
		// Existing UStaticMesh at ObjectPath (only when bOverwrite allowed it).
		UStaticMesh* Existing = nullptr;
	};

	struct FSupport
	{
		bool bAvailable = false;
		bool bPluginEnabled = false;
		bool bAssembliesSupported = false;
		FString EngineVersion;
		FString Reason;
	};

	struct FBuildResult
	{
		UStaticMesh* Mesh = nullptr;
		FString PackageName;
		FString ObjectPath;
		bool bCreated = false;
		bool bOverwritten = false;
		bool bSaved = false;
		bool bCompiled = false;
		bool bOwnedTransaction = false;
	};

	// Runtime capability probe: plugin enabled (IPluginManager::FindEnabledPlugin)
	// and r.Nanite.AllowAssemblies / r.Nanite.Foliage (NaniteAssembliesSupported()).
	FSupport QuerySupport();

	// Validate-before-mutate. Resolves every part mesh and material override,
	// checks transform counts, the output path and the overwrite rule. Creates
	// nothing. Returns false with a human-readable Error on the first bad entry.
	bool Stage(const FBuildRequest& Request, FStagedBuild& OutStaged, FString& Error);

	// Stage + one transaction: create (or reuse) the RF_Transactional mesh,
	// Modify(), BeginEditStaticMeshAssemblyBuild, AddAssemblyParts per part,
	// FinishAssemblyBuild, AssetCreated for new assets. Only cancels the
	// transaction it opened itself. The transaction scope is closed BEFORE the
	// optional FinishCompilation and save, so a save never fires the Lua
	// runner's checkpoint with a nested transaction open (the runner requires
	// UTransBuffer::ActiveCount == 1 at that point, NeoLuaState.cpp:960-963).
	bool Build(const FBuildRequest& Request, FLuaSessionData& Session, FBuildResult& OutResult, FString& Error);

	const TCHAR* PluginName();
}

#endif
