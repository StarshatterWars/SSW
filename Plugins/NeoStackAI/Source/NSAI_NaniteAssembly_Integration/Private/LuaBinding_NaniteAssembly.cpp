// Copyright 2026 Betide Studio. All Rights Reserved.
//
// Nanite Assembly builder verbs.
//
//   nanite_assembly_support()           capability probe
//   nanite_assembly_build({...})        UNaniteAssemblyStaticMeshBuilder Begin/AddAssemblyParts/Finish
//   nanite_assembly_info(mesh_path)     read FMeshNaniteSettings::NaniteAssemblyData back
//
// Engine references (UE 5.8, identical public API in 5.7):
//   Engine/Plugins/Experimental/NaniteAssemblyEditorUtils/Source/NaniteAssemblyEditorUtils/Public/
//     NaniteAssemblyStaticMeshBuilder.h:32-33 BeginEditStaticMeshAssemblyBuild
//     NaniteAssemblyStaticMeshBuilder.h:41-45 AddAssemblyParts(TArrayView)
//     NaniteAssemblyStaticMeshBuilder.h:38-39 FinishAssemblyBuild
//     NaniteAssemblyBuilder.h:10-53 ENaniteAssemblyPartMaterialMerge / FNaniteAssemblyMaterialMergeOptions
//   Engine/Source/Runtime/Engine/Classes/Engine/NaniteAssemblyData.h:45-113 node/part/data structs
//   Engine/Source/Runtime/Engine/Classes/Engine/StaticMesh.h:1049,1061 IsNaniteEnabled / IsNaniteAssembly
//   Engine/Source/Runtime/RenderCore/Public/RenderUtils.h:430 NaniteAssembliesSupported
//     (RenderUtils.cpp:1370-1376 caches r.Nanite.AllowAssemblies in a function-static on first call;
//     the cvar is ECVF_ReadOnly, NaniteResources.cpp:124-128, so only DefaultEngine.ini can enable it)
//   Engine/Source/Runtime/Engine/Public/StaticMeshCompiler.h:64 FinishCompilation
//   Engine/Source/Editor/UnrealEd/Classes/Editor/TransBuffer.h:31 UTransBuffer::ActiveCount (nesting depth)
//
// Transaction/save ordering: the Lua runner treats every package save as
// a transaction checkpoint (NeoLuaState.cpp:1140-1163, UPackage::PackageSavedWithContextEvent ->
// CommitCheckpoint) and its ValidateTransactionScope requires UTransBuffer::ActiveCount == 1, i.e.
// only the runner's root transaction open (NeoLuaState.cpp:960-963). A save issued while this verb's
// nested FScopedTransaction is still open (ActiveCount == 2) marks isolation lost and leaves the
// editor transaction active for the rest of the session. Build() therefore closes its transaction
// scope before FinishCompilation/SavePackages.

#ifndef WITH_NSAI_NANITEASSEMBLY_INTEGRATION
#define WITH_NSAI_NANITEASSEMBLY_INTEGRATION 0
#endif
#ifndef WITH_NSAI_NANITE_ASSEMBLY
#define WITH_NSAI_NANITE_ASSEMBLY 0
#endif

#if WITH_NSAI_NANITEASSEMBLY_INTEGRATION

#include "NaniteAssemblyBinding.h"
#include "Lua/LuaBindingRegistry.h"
#include "Lua/LuaAssetResolver.h"
#include "Lua/LuaStr.h"
#include "Misc/EngineVersion.h"
#include "Misc/EngineVersionComparison.h"
#include "Engine/StaticMesh.h"
#include "Materials/MaterialInterface.h"
#include "UObject/Package.h"
#include "UObject/UObjectGlobals.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "Editor.h"
#include "ScopedTransaction.h"
#include "Interfaces/IPluginManager.h"
#include "FileHelpers.h"
#include "StaticMeshResources.h"
#include "StaticMeshCompiler.h"

#if WITH_NSAI_NANITE_ASSEMBLY
// AssetRegistry is only a declared module dependency when the builder plugin is linked
// (Build.cs); every use below sits inside a WITH_NSAI_NANITE_ASSEMBLY block.
#include "AssetRegistry/AssetRegistryModule.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "NaniteAssemblyStaticMeshBuilder.h"
#include "RenderUtils.h"
#endif

// FMeshNaniteSettings::NaniteAssemblyData and UStaticMesh::IsNaniteAssembly() exist from
// UE 5.6 (Engine/NaniteAssemblyData.h is absent in 5.5), independently of the builder plugin.
#if UE_VERSION_OLDER_THAN(5, 6, 0)
#define NSAI_NANITE_ASSEMBLY_DATA 0
#else
#define NSAI_NANITE_ASSEMBLY_DATA 1
#include "Engine/NaniteAssemblyData.h"
#endif

#define SOL_ALL_SAFETIES_ON 1
#include <sol/sol.hpp>

namespace
{
	const TCHAR* NaniteAssemblyPluginName = TEXT("NaniteAssemblyEditorUtils");
	constexpr int32 NaniteAssemblyInfoNodeCap = 256;

	static TArray<FLuaFunctionDoc> NaniteAssemblyDocs = {
		{ TEXT("nanite_assembly_support()"),
		  TEXT("Capability probe for the Nanite Assembly builder. Reports whether the NaniteAssemblyEditorUtils plugin (UE 5.7+) is compiled in and enabled, the engine version, and assemblies_supported (r.Nanite.AllowAssemblies or r.Nanite.Foliage). Scripts branch on .available before calling nanite_assembly_build."),
		  TEXT("table {ok, available, plugin, plugin_enabled, engine_version, min_version, assemblies_supported, reason}") },
		{ TEXT("nanite_assembly_build({ parts = { { mesh, transforms = { {location,rotation,scale}, ... }, material_merge?, material_overrides? }, ... }, output, overwrite?, save?, wait_for_compile? })"),
		  TEXT("Build a Nanite Assembly static mesh from instanced part meshes. Each part: mesh (static mesh path, must not itself be an assembly), transforms (non-empty list of {location={x,y,z}, rotation={pitch,yaw,roll} or Euler {x=roll,y=pitch,z=yaw} (not mixed), scale={x,y,z}|number}; {} is identity), material_merge (identical_materials|slot_names|material_indices, default identical_materials), material_overrides (list of material paths indexed by the part's material slot). output is the package path of the mesh to create; overwrite=true edits an existing static mesh into an assembly; save=true writes the package after the build transaction has closed (the save becomes a Lua checkpoint: earlier work stays committed, later errors roll back only later edits); wait_for_compile (default true) blocks until the async static mesh build finishes. Validates everything first, then runs Begin/AddAssemblyParts/Finish inside one transaction and reads the assembly data back from the asset. When assemblies_supported is false (r.Nanite.AllowAssemblies=0) the asset stores the parts but valid_nanite_data stays false and the result carries a warning."),
		  TEXT("table {ok, asset, object_path, created, overwritten, nanite_enabled, is_assembly, part_count, node_count, parts, material_slot_count, assemblies_supported, plugin_enabled, compiled, valid_nanite_data, render_data_available, saved, warning?} or {ok=false, error}") },
		{ TEXT("nanite_assembly_info(mesh_path)"),
		  TEXT("Read-only readback of a static mesh's Nanite Assembly data (FMeshNaniteSettings::NaniteAssemblyData): part list with node counts and material remaps, node transforms (capped at 256), Nanite enabled/assembly flags, and built-resource availability. Works on UE 5.6+ even where the builder plugin is absent."),
		  TEXT("table {ok, asset, object_path, nanite_enabled, is_assembly, part_count, node_count, parts, nodes, nodes_truncated, material_slot_count, assemblies_supported, compiling, valid_nanite_data, render_data_available} or {ok=false, error}") },
	};

	FString EngineVersionString()
	{
		return FEngineVersion::Current().ToString(EVersionComponent::Patch);
	}

	sol::table MakeErrorTable(sol::state_view& Lua, const FString& Error)
	{
		sol::table T = Lua.create_table();
		T["ok"] = false;
		T["error"] = NeoLuaStr::ToStdString(Error);
		return T;
	}

	// Shared "unsupported" payload used by every verb when the builder is unavailable.
	void FillUnsupported(sol::table& T, const FString& Reason)
	{
		T["supported"] = false;
		T["plugin"] = NeoLuaStr::ToStdString(NaniteAssemblyPluginName);
		T["min_version"] = "5.7";
		T["engine_version"] = NeoLuaStr::ToStdString(EngineVersionString());
		T["reason"] = NeoLuaStr::ToStdString(Reason);
	}

#if NSAI_NANITE_ASSEMBLY_DATA
	// Field names deliberately mirror open_asset():list("nanite") in core LuaBinding_StaticMesh.cpp
	// (enabled, valid_nanite_data, render_data_available) so both readers agree.
	void AppendAssemblyInfo(sol::state_view& Lua, sol::table& Result, UStaticMesh* Mesh, bool bIncludeNodes)
	{
		const FMeshNaniteSettings& NS = Mesh->GetNaniteSettings();
		const FNaniteAssemblyData& Data = NS.NaniteAssemblyData;

		Result["asset"] = NeoLuaStr::ToStdString(Mesh->GetOutermost()->GetName());
		Result["object_path"] = NeoLuaStr::ToStdString(Mesh->GetPathName());
		Result["nanite_enabled"] = Mesh->IsNaniteEnabled();
		Result["nanite_settings_enabled"] = static_cast<bool>(NS.bEnabled);
		Result["is_assembly"] = Mesh->IsNaniteAssembly();
		Result["assembly_data_valid"] = Data.IsValid();
		Result["part_count"] = Data.Parts.Num();
		Result["node_count"] = Data.Nodes.Num();
		Result["material_slot_count"] = Mesh->GetStaticMaterials().Num();

		sol::table Parts = Lua.create_table();
		for (int32 PartIndex = 0; PartIndex < Data.Parts.Num(); ++PartIndex)
		{
			const FNaniteAssemblyPart& Part = Data.Parts[PartIndex];
			sol::table PartTable = Lua.create_table();
			PartTable["index"] = PartIndex;
			PartTable["mesh"] = NeoLuaStr::ToStdString(Part.MeshObjectPath.ToString());
			int32 NodeCount = 0;
			for (const FNaniteAssemblyNode& Node : Data.Nodes)
			{
				if (Node.PartIndex == PartIndex)
				{
					++NodeCount;
				}
			}
			PartTable["node_count"] = NodeCount;
			sol::table Remap = Lua.create_table();
			for (int32 I = 0; I < Part.MaterialRemap.Num(); ++I)
			{
				Remap[I + 1] = Part.MaterialRemap[I];
			}
			PartTable["material_remap"] = Remap;
			Parts[PartIndex + 1] = PartTable;
		}
		Result["parts"] = Parts;

		if (bIncludeNodes)
		{
			sol::table Nodes = Lua.create_table();
			const int32 NodeLimit = FMath::Min(Data.Nodes.Num(), NaniteAssemblyInfoNodeCap);
			for (int32 NodeIndex = 0; NodeIndex < NodeLimit; ++NodeIndex)
			{
				const FNaniteAssemblyNode& Node = Data.Nodes[NodeIndex];
				sol::table NodeTable = Lua.create_table();
				NodeTable["part"] = Node.PartIndex + 1;
				NodeTable["part_index"] = Node.PartIndex;
				const FVector3f Translation = Node.Transform.GetTranslation();
				const FRotator3f Rotation = Node.Transform.Rotator();
				const FVector3f Scale = Node.Transform.GetScale3D();
				sol::table Loc = Lua.create_table();
				Loc["x"] = static_cast<double>(Translation.X);
				Loc["y"] = static_cast<double>(Translation.Y);
				Loc["z"] = static_cast<double>(Translation.Z);
				sol::table Rot = Lua.create_table();
				Rot["pitch"] = static_cast<double>(Rotation.Pitch);
				Rot["yaw"] = static_cast<double>(Rotation.Yaw);
				Rot["roll"] = static_cast<double>(Rotation.Roll);
				sol::table Scl = Lua.create_table();
				Scl["x"] = static_cast<double>(Scale.X);
				Scl["y"] = static_cast<double>(Scale.Y);
				Scl["z"] = static_cast<double>(Scale.Z);
				NodeTable["location"] = Loc;
				NodeTable["rotation"] = Rot;
				NodeTable["scale"] = Scl;
				NodeTable["transform_space"] =
					Node.TransformSpace == ENaniteAssemblyNodeTransformSpace::Local ? "local" : "bone_relative";
				Nodes[NodeIndex + 1] = NodeTable;
			}
			Result["nodes"] = Nodes;
			Result["nodes_truncated"] = Data.Nodes.Num() > NodeLimit;
		}

		Result["compiling"] = Mesh->IsCompiling();
		FStaticMeshRenderData* RenderData = Mesh->GetRenderData();
		Result["render_data_available"] = RenderData != nullptr;
		Result["valid_nanite_data"] = RenderData != nullptr && RenderData->HasValidNaniteData();
#if WITH_NSAI_NANITE_ASSEMBLY
		Result["assemblies_supported"] = NaniteAssembliesSupported();
#endif
	}
#endif // NSAI_NANITE_ASSEMBLY_DATA

	// --------------------------------------------------------------------
	// Lua table parsing (validate everything, mutate nothing)
	// --------------------------------------------------------------------
#if WITH_NSAI_NANITE_ASSEMBLY
	bool CheckAllowedKeys(const sol::table& T, std::initializer_list<const char*> Allowed, const FString& Context, FString& Error)
	{
		for (const auto& Pair : T)
		{
			if (Pair.first.get_type() != sol::type::string)
			{
				Error = FString::Printf(TEXT("%s: only string keys are accepted"), *Context);
				return false;
			}
			const std::string Key = Pair.first.as<std::string>();
			bool bKnown = false;
			for (const char* A : Allowed)
			{
				if (Key == A)
				{
					bKnown = true;
					break;
				}
			}
			if (!bKnown)
			{
				FString AllowedList;
				for (const char* A : Allowed)
				{
					if (!AllowedList.IsEmpty()) AllowedList += TEXT("|");
					AllowedList += UTF8_TO_TCHAR(A);
				}
				Error = FString::Printf(TEXT("%s: unknown key '%s' (accepted: %s)"),
					*Context, UTF8_TO_TCHAR(Key.c_str()), *AllowedList);
				return false;
			}
		}
		return true;
	}

	bool ReadNumberFields(const sol::table& T, const char* const* Keys, int32 NumKeys, double* Out, const double* Defaults, const FString& Context, FString& Error)
	{
		for (int32 I = 0; I < NumKeys; ++I)
		{
			sol::object Value = T[Keys[I]];
			if (Value.get_type() == sol::type::lua_nil)
			{
				Out[I] = Defaults[I];
				continue;
			}
			if (Value.get_type() != sol::type::number)
			{
				Error = FString::Printf(TEXT("%s: '%s' must be a number"), *Context, UTF8_TO_TCHAR(Keys[I]));
				return false;
			}
			Out[I] = Value.as<double>();
			if (!FMath::IsFinite(Out[I]))
			{
				Error = FString::Printf(TEXT("%s: '%s' must be finite"), *Context, UTF8_TO_TCHAR(Keys[I]));
				return false;
			}
		}
		return true;
	}

	bool ParseTransformTable(const sol::object& Obj, const FString& Context, FTransform& Out, FString& Error)
	{
		if (Obj.get_type() != sol::type::table)
		{
			Error = FString::Printf(TEXT("%s: each transform must be a table {location=,rotation=,scale=}"), *Context);
			return false;
		}
		sol::table T = Obj.as<sol::table>();
		if (!CheckAllowedKeys(T, { "location", "translation", "rotation", "scale" }, Context, Error))
		{
			return false;
		}

		FVector Location = FVector::ZeroVector;
		FRotator Rotation = FRotator::ZeroRotator;
		FVector Scale = FVector::OneVector;

		sol::object LocObj = T["location"];
		if (LocObj.get_type() == sol::type::lua_nil)
		{
			LocObj = T["translation"];
		}
		if (LocObj.get_type() != sol::type::lua_nil)
		{
			if (LocObj.get_type() != sol::type::table)
			{
				Error = FString::Printf(TEXT("%s: 'location' must be a table {x,y,z}"), *Context);
				return false;
			}
			sol::table LT = LocObj.as<sol::table>();
			if (!CheckAllowedKeys(LT, { "x", "y", "z" }, Context + TEXT(".location"), Error)) return false;
			static const char* const Keys[] = { "x", "y", "z" };
			static const double Defaults[] = { 0.0, 0.0, 0.0 };
			double V[3];
			if (!ReadNumberFields(LT, Keys, 3, V, Defaults, Context + TEXT(".location"), Error)) return false;
			Location = FVector(V[0], V[1], V[2]);
		}

		sol::object RotObj = T["rotation"];
		if (RotObj.get_type() != sol::type::lua_nil)
		{
			if (RotObj.get_type() != sol::type::table)
			{
				Error = FString::Printf(TEXT("%s: 'rotation' must be a table {pitch,yaw,roll} or Euler {x,y,z}"), *Context);
				return false;
			}
			sol::table RT = RotObj.as<sol::table>();
			const FString RotContext = Context + TEXT(".rotation");
			if (!CheckAllowedKeys(RT, { "pitch", "yaw", "roll", "x", "y", "z" }, RotContext, Error)) return false;
			// table_proxy::get_type() reports sol::type::none for an absent key, so presence is tested with valid().
			const bool bHasRotatorKeys = RT["pitch"].valid()
				|| RT["yaw"].valid()
				|| RT["roll"].valid();
			const bool bHasEulerKeys = RT["x"].valid()
				|| RT["y"].valid()
				|| RT["z"].valid();
			if (bHasRotatorKeys && bHasEulerKeys)
			{
				Error = FString::Printf(TEXT("%s: use either {pitch,yaw,roll} or Euler {x,y,z}, not both"), *RotContext);
				return false;
			}
			static const double Defaults[] = { 0.0, 0.0, 0.0 };
			double V[3];
			if (bHasEulerKeys)
			{
				// Euler degrees in the engine's FRotator::MakeFromEuler order (Math/Rotator.h:472):
				// X = roll, Y = pitch, Z = yaw. Same {x,y,z} shape as location/scale.
				static const char* const EulerKeys[] = { "x", "y", "z" };
				if (!ReadNumberFields(RT, EulerKeys, 3, V, Defaults, RotContext, Error)) return false;
				Rotation = FRotator::MakeFromEuler(FVector(V[0], V[1], V[2]));
			}
			else
			{
				static const char* const Keys[] = { "pitch", "yaw", "roll" };
				if (!ReadNumberFields(RT, Keys, 3, V, Defaults, RotContext, Error)) return false;
				Rotation = FRotator(V[0], V[1], V[2]);
			}
		}

		sol::object ScaleObj = T["scale"];
		if (ScaleObj.get_type() == sol::type::number)
		{
			const double S = ScaleObj.as<double>();
			if (!FMath::IsFinite(S))
			{
				Error = FString::Printf(TEXT("%s: 'scale' must be finite"), *Context);
				return false;
			}
			Scale = FVector(S);
		}
		else if (ScaleObj.get_type() == sol::type::table)
		{
			sol::table ST = ScaleObj.as<sol::table>();
			if (!CheckAllowedKeys(ST, { "x", "y", "z" }, Context + TEXT(".scale"), Error)) return false;
			static const char* const Keys[] = { "x", "y", "z" };
			static const double Defaults[] = { 1.0, 1.0, 1.0 };
			double V[3];
			if (!ReadNumberFields(ST, Keys, 3, V, Defaults, Context + TEXT(".scale"), Error)) return false;
			Scale = FVector(V[0], V[1], V[2]);
		}
		else if (ScaleObj.get_type() != sol::type::lua_nil)
		{
			Error = FString::Printf(TEXT("%s: 'scale' must be a number or a table {x,y,z}"), *Context);
			return false;
		}

		Out = FTransform(Rotation, Location, Scale);
		return true;
	}

	bool ParseBuildRequest(const sol::table& Params, NSAINaniteAssembly::FBuildRequest& Out, FString& Error)
	{
		if (!CheckAllowedKeys(Params, { "parts", "output", "overwrite", "save", "wait_for_compile" }, TEXT("nanite_assembly_build"), Error))
		{
			return false;
		}

		sol::object OutputObj = Params["output"];
		if (OutputObj.get_type() != sol::type::string)
		{
			Error = TEXT("nanite_assembly_build: 'output' (package path of the assembly mesh to create) is required");
			return false;
		}
		Out.OutputPath = NeoLuaStr::ToFString(OutputObj.as<std::string>());

		auto ReadBool = [&](const char* Key, bool& Target) -> bool
		{
			sol::object V = Params[Key];
			if (V.get_type() == sol::type::lua_nil) return true;
			if (V.get_type() != sol::type::boolean)
			{
				Error = FString::Printf(TEXT("nanite_assembly_build: '%s' must be a boolean"), UTF8_TO_TCHAR(Key));
				return false;
			}
			Target = V.as<bool>();
			return true;
		};
		if (!ReadBool("overwrite", Out.bOverwrite)) return false;
		if (!ReadBool("save", Out.bSave)) return false;
		if (!ReadBool("wait_for_compile", Out.bWaitForCompile)) return false;

		sol::object PartsObj = Params["parts"];
		if (PartsObj.get_type() != sol::type::table)
		{
			Error = TEXT("nanite_assembly_build: 'parts' must be a non-empty list of { mesh=, transforms={...} }");
			return false;
		}
		sol::table PartsTable = PartsObj.as<sol::table>();
		const int32 NumParts = static_cast<int32>(PartsTable.size());
		if (NumParts <= 0)
		{
			Error = TEXT("nanite_assembly_build: 'parts' is empty; at least one part with one transform is required");
			return false;
		}

		for (int32 PartIndex = 1; PartIndex <= NumParts; ++PartIndex)
		{
			const FString PartContext = FString::Printf(TEXT("nanite_assembly_build parts[%d]"), PartIndex);
			sol::object PartObj = PartsTable[PartIndex];
			if (PartObj.get_type() != sol::type::table)
			{
				Error = PartContext + TEXT(": must be a table { mesh=, transforms={...} }");
				return false;
			}
			sol::table PartTable = PartObj.as<sol::table>();
			if (!CheckAllowedKeys(PartTable, { "mesh", "transforms", "material_merge", "material_overrides" }, PartContext, Error))
			{
				return false;
			}

			NSAINaniteAssembly::FPartRequest Part;
			sol::object MeshObj = PartTable["mesh"];
			if (MeshObj.get_type() != sol::type::string || MeshObj.as<std::string>().empty())
			{
				Error = PartContext + TEXT(": 'mesh' (static mesh path) is required");
				return false;
			}
			Part.MeshPath = NeoLuaStr::ToFString(MeshObj.as<std::string>());

			sol::object TransformsObj = PartTable["transforms"];
			if (TransformsObj.get_type() != sol::type::table)
			{
				Error = PartContext + TEXT(": 'transforms' must be a non-empty list of transform tables");
				return false;
			}
			sol::table TransformsTable = TransformsObj.as<sol::table>();
			const int32 NumTransforms = static_cast<int32>(TransformsTable.size());
			if (NumTransforms <= 0)
			{
				Error = PartContext + TEXT(": 'transforms' is empty; every part needs at least one transform ({} is identity)");
				return false;
			}
			for (int32 TransformIndex = 1; TransformIndex <= NumTransforms; ++TransformIndex)
			{
				FTransform Transform;
				if (!ParseTransformTable(TransformsTable[TransformIndex],
					FString::Printf(TEXT("%s.transforms[%d]"), *PartContext, TransformIndex), Transform, Error))
				{
					return false;
				}
				Part.Transforms.Add(Transform);
			}

			sol::object MergeObj = PartTable["material_merge"];
			if (MergeObj.get_type() != sol::type::lua_nil)
			{
				if (MergeObj.get_type() != sol::type::string)
				{
					Error = PartContext + TEXT(": 'material_merge' must be a string (identical_materials|slot_names|material_indices)");
					return false;
				}
				FString MergeError;
				if (!NSAINaniteAssembly::ParseMaterialMerge(NeoLuaStr::ToFString(MergeObj.as<std::string>()), Part.Merge, MergeError))
				{
					Error = PartContext + TEXT(": ") + MergeError;
					return false;
				}
			}

			sol::object OverridesObj = PartTable["material_overrides"];
			if (OverridesObj.get_type() != sol::type::lua_nil)
			{
				if (OverridesObj.get_type() != sol::type::table)
				{
					Error = PartContext + TEXT(": 'material_overrides' must be a list of material paths");
					return false;
				}
				sol::table OverridesTable = OverridesObj.as<sol::table>();
				const int32 NumOverrides = static_cast<int32>(OverridesTable.size());
				for (int32 OverrideIndex = 1; OverrideIndex <= NumOverrides; ++OverrideIndex)
				{
					sol::object OverrideObj = OverridesTable[OverrideIndex];
					if (OverrideObj.get_type() != sol::type::string || OverrideObj.as<std::string>().empty())
					{
						Error = FString::Printf(TEXT("%s.material_overrides[%d]: must be a material path string"), *PartContext, OverrideIndex);
						return false;
					}
					Part.MaterialOverridePaths.Add(NeoLuaStr::ToFString(OverrideObj.as<std::string>()));
				}
			}

			Out.Parts.Add(MoveTemp(Part));
		}
		return true;
	}

	struct FDirtySnapshot
	{
		TMap<UPackage*, bool> Values;
		void Add(UObject* Object)
		{
			if (!Object) return;
			for (UPackage* P : { Object->GetPackage(), Object->GetOutermost() })
			{
				if (P && !Values.Contains(P))
				{
					Values.Add(P, P->IsDirty());
				}
			}
		}
		void Restore() const
		{
			for (const auto& Pair : Values)
			{
				Pair.Key->SetDirtyFlag(Pair.Value);
			}
		}
	};
#endif // WITH_NSAI_NANITE_ASSEMBLY
}

// ============================================================================
// Native API (shared by the Lua verbs and the automation tests)
// ============================================================================
#if WITH_NSAI_NANITE_ASSEMBLY
namespace NSAINaniteAssembly
{
	const TCHAR* PluginName()
	{
		return NaniteAssemblyPluginName;
	}

	bool ParseMaterialMerge(const FString& Name, ENaniteAssemblyPartMaterialMerge& OutMerge, FString& Error)
	{
		if (Name.Equals(TEXT("identical_materials"), ESearchCase::IgnoreCase))
		{
			OutMerge = ENaniteAssemblyPartMaterialMerge::MergeIdenticalMaterials;
			return true;
		}
		if (Name.Equals(TEXT("slot_names"), ESearchCase::IgnoreCase))
		{
			OutMerge = ENaniteAssemblyPartMaterialMerge::MergeIdenticalSlotNames;
			return true;
		}
		if (Name.Equals(TEXT("material_indices"), ESearchCase::IgnoreCase))
		{
			OutMerge = ENaniteAssemblyPartMaterialMerge::MergeMaterialIndices;
			return true;
		}
		Error = FString::Printf(TEXT("unknown material_merge '%s' (identical_materials|slot_names|material_indices)"), *Name);
		return false;
	}

	const TCHAR* MaterialMergeToString(ENaniteAssemblyPartMaterialMerge Merge)
	{
		switch (Merge)
		{
		case ENaniteAssemblyPartMaterialMerge::MergeIdenticalMaterials: return TEXT("identical_materials");
		case ENaniteAssemblyPartMaterialMerge::MergeIdenticalSlotNames: return TEXT("slot_names");
		case ENaniteAssemblyPartMaterialMerge::MergeMaterialIndices: return TEXT("material_indices");
		default: return TEXT("unknown");
		}
	}

	FSupport QuerySupport()
	{
		FSupport S;
		S.EngineVersion = EngineVersionString();
		S.bPluginEnabled = IPluginManager::Get().FindEnabledPlugin(FStringView(NaniteAssemblyPluginName)).IsValid();
		S.bAssembliesSupported = NaniteAssembliesSupported();
		if (!S.bPluginEnabled)
		{
			S.Reason = FString::Printf(
				TEXT("plugin_disabled: the %s plugin is compiled in but not enabled for this project; add {\"Name\": \"%s\", \"Enabled\": true} to the .uproject Plugins list"),
				NaniteAssemblyPluginName, NaniteAssemblyPluginName);
			return S;
		}
		S.bAvailable = true;
		S.Reason = S.bAssembliesSupported
			? TEXT("ok")
			: TEXT("ok (r.Nanite.AllowAssemblies=0: the asset stores the assembly but the built Nanite resource ignores it until the cvar is set in DefaultEngine.ini [ConsoleVariables])");
		return S;
	}

	bool Stage(const FBuildRequest& Request, FStagedBuild& Out, FString& Error)
	{
		Out = FStagedBuild();

		if (Request.Parts.Num() == 0)
		{
			Error = TEXT("no parts given; at least one part with one transform is required");
			return false;
		}

		// Output path: normalised, must be a writable long package name.
		// FPackageName::IsValidLongPackageName(bIncludeReadOnlyRoots=false) only excludes the roots the
		// engine mounts EMountFlags::ReadOnly: /Script, /Temp and /Config (UE 5.8 PackageName.cpp:903-905).
		// /Engine is mounted NotReadOnly (:900), so engine content is refused explicitly below by
		// mapping the package to its file and checking it against FPaths::EngineDir(); that also
		// covers engine-plugin content mounts (Engine/Plugins/...).
		const FString PackageName = NeoLuaAsset::ToPackagePath(Request.OutputPath);
		FText InvalidReason;
		if (PackageName.IsEmpty() || !FPackageName::IsValidLongPackageName(PackageName, /*bIncludeReadOnlyRoots=*/false, &InvalidReason))
		{
			Error = FString::Printf(TEXT("output '%s' is not a valid writable package path (%s)"),
				*Request.OutputPath, *InvalidReason.ToString());
			return false;
		}
		{
			FString PackageFilename;
			if (!FPackageName::TryConvertLongPackageNameToFilename(PackageName, PackageFilename)
				|| FPaths::IsUnderDirectory(FPaths::ConvertRelativePathToFull(PackageFilename), FPaths::ConvertRelativePathToFull(FPaths::EngineDir())))
			{
				Error = FString::Printf(TEXT("output '%s' is not a valid writable package path (engine content is read-only for this verb; use /Game/...)"),
					*Request.OutputPath);
				return false;
			}
		}
		const FString AssetName = FPackageName::GetLongPackageAssetName(PackageName);
		if (AssetName.IsEmpty())
		{
			Error = FString::Printf(TEXT("output '%s' has no asset name"), *Request.OutputPath);
			return false;
		}
		const FString ObjectPath = PackageName + TEXT(".") + AssetName;

		// Existing object at the output path.
		UObject* ExistingObject = FindObject<UObject>(nullptr, *ObjectPath);
		if (!ExistingObject && FPackageName::DoesPackageExist(PackageName))
		{
			ExistingObject = LoadObject<UObject>(nullptr, *ObjectPath);
		}
		if (ExistingObject)
		{
			UStaticMesh* ExistingMesh = Cast<UStaticMesh>(ExistingObject);
			if (!ExistingMesh)
			{
				Error = FString::Printf(TEXT("output '%s' already exists and is a %s, not a StaticMesh"),
					*ObjectPath, *ExistingObject->GetClass()->GetName());
				return false;
			}
			if (!Request.bOverwrite)
			{
				Error = FString::Printf(TEXT("output '%s' already exists; pass overwrite=true to rebuild its assembly parts"), *ObjectPath);
				return false;
			}
			Out.Existing = ExistingMesh;
		}

		for (int32 PartIndex = 0; PartIndex < Request.Parts.Num(); ++PartIndex)
		{
			const FPartRequest& Part = Request.Parts[PartIndex];
			const FString Context = FString::Printf(TEXT("parts[%d]"), PartIndex + 1);
			if (Part.MeshPath.IsEmpty())
			{
				Error = Context + TEXT(": mesh path is empty");
				return false;
			}
			if (Part.Transforms.Num() == 0)
			{
				// UNaniteAssemblyBuilder::AddParts check()s on an empty view (NaniteAssemblyBuilder.cpp:67).
				Error = Context + TEXT(": transforms is empty; every part needs at least one transform");
				return false;
			}
			for (int32 TransformIndex = 0; TransformIndex < Part.Transforms.Num(); ++TransformIndex)
			{
				if (Part.Transforms[TransformIndex].ContainsNaN())
				{
					Error = FString::Printf(TEXT("%s.transforms[%d]: contains NaN"), *Context, TransformIndex + 1);
					return false;
				}
			}

			UStaticMesh* Mesh = NeoLuaAsset::Resolve<UStaticMesh>(Part.MeshPath);
			if (!Mesh)
			{
				if (UObject* Other = NeoLuaAsset::Resolve<UObject>(Part.MeshPath))
				{
					Error = FString::Printf(TEXT("%s: '%s' is a %s, not a StaticMesh"), *Context, *Part.MeshPath, *Other->GetClass()->GetName());
				}
				else
				{
					Error = FString::Printf(TEXT("%s: static mesh not found: %s"), *Context, *Part.MeshPath);
				}
				return false;
			}
			UPackage* MeshPackage = Mesh->GetOutermost();
			if (MeshPackage == GetTransientPackage() || MeshPackage->HasAnyFlags(RF_Transient))
			{
				// Part paths are stored as FSoftObjectPath and reloaded by
				// UStaticMesh::RecacheNaniteAssemblyReferences (StaticMesh.cpp:10569-10580).
				Error = FString::Printf(TEXT("%s: '%s' lives in a transient package and could not be reloaded by the assembly build"), *Context, *Mesh->GetPathName());
				return false;
			}
			if (Mesh->IsNaniteAssembly())
			{
				// Mirrors UNaniteAssemblyBuilder::ValidateCandidatePartMesh (NaniteAssemblyBuilder.h:201-207).
				Error = FString::Printf(TEXT("%s: '%s' is itself a Nanite Assembly; assemblies of assemblies are not supported"), *Context, *Mesh->GetPathName());
				return false;
			}
			if (Mesh->GetPathName().Equals(ObjectPath, ESearchCase::IgnoreCase) || (Out.Existing && Mesh == Out.Existing))
			{
				Error = FString::Printf(TEXT("%s: '%s' is the output mesh; the target cannot be one of its own parts"), *Context, *Mesh->GetPathName());
				return false;
			}

			FStagedPart Staged;
			Staged.Mesh = Mesh;
			Staged.Transforms = Part.Transforms;
			Staged.MergeOptions.MaterialSlotGroup = 0;
			Staged.MergeOptions.MergeBehavior = Part.Merge;
			for (int32 OverrideIndex = 0; OverrideIndex < Part.MaterialOverridePaths.Num(); ++OverrideIndex)
			{
				const FString& OverridePath = Part.MaterialOverridePaths[OverrideIndex];
				UMaterialInterface* Material = NeoLuaAsset::Resolve<UMaterialInterface>(OverridePath);
				if (!Material)
				{
					Error = FString::Printf(TEXT("%s.material_overrides[%d]: material not found: %s"), *Context, OverrideIndex + 1, *OverridePath);
					return false;
				}
				Staged.MergeOptions.MaterialOverrides.Add(Material);
			}
			Out.Parts.Add(MoveTemp(Staged));
		}

		Out.PackageName = PackageName;
		Out.AssetName = AssetName;
		Out.ObjectPath = ObjectPath;
		return true;
	}

	bool Build(const FBuildRequest& Request, FLuaSessionData& Session, FBuildResult& OutResult, FString& Error)
	{
		OutResult = FBuildResult();

		const FSupport Support = QuerySupport();
		if (!Support.bAvailable)
		{
			Error = Support.Reason;
			return false;
		}
		if (!GEditor)
		{
			Error = TEXT("no editor instance (GEditor is null)");
			return false;
		}

		FStagedBuild Staged;
		if (!Stage(Request, Staged, Error))
		{
			return false;
		}

		UPackage* Package = Staged.Existing ? Staged.Existing->GetOutermost() : CreatePackage(*Staged.PackageName);
		if (!Package)
		{
			Error = FString::Printf(TEXT("cannot create package '%s'"), *Staged.PackageName);
			return false;
		}
		// Source-control gate before anything is dirtied (FinishAssemblyBuild commits with bMarkPackageDirty=true).
		if (!Session.EnsurePackageEditable(Package, TEXT("nanite_assembly_build")))
		{
			Error = FString::Printf(TEXT("package '%s' is not editable: %s"), *Staged.PackageName, *Session.EditAccessFailure);
			return false;
		}

		FDirtySnapshot Dirty;
		Dirty.Add(Package);
		if (Staged.Existing)
		{
			Dirty.Add(Staged.Existing);
		}

		UStaticMesh* Target = Staged.Existing;
		bool bCreated = false;
		{
			// One transaction for the mutation. The scope ends BEFORE FinishCompilation/SavePackages
			// below: the Lua runner turns every package save into a transaction checkpoint and
			// requires UTransBuffer::ActiveCount == 1 (only its root transaction) at that moment
			// (NeoLuaState.cpp:960-963, 1140-1163). Saving with this nested scope still open
			// (ActiveCount == 2) loses transaction isolation and leaves the editor transaction
			// active for the rest of the session.
			// Rule: only cancel a transaction this verb opened itself.
			const bool bOwnTransaction = !GEditor->IsTransactionActive();
			FScopedTransaction Transaction(NSLOCTEXT("NeoStack", "NaniteAssemblyBuild", "Build Nanite Assembly"));
			OutResult.bOwnedTransaction = bOwnTransaction;

			// Edit path: RF_Transactional is added so Modify() records the target; remembered here so a
			// failure before the engine commit can put the flag back (Transaction.Cancel only pops the
			// transaction, it does not restore object state: UE 5.8 EditorTransaction.cpp:1411-1437).
			bool bAddedTransactionalFlag = false;
			if (!Target)
			{
				Package->FullyLoad();
				// A stale in-memory package may still hold a non-mesh object with this name; Stage refused that case.
				Target = NewObject<UStaticMesh>(Package, *Staged.AssetName, RF_Public | RF_Standalone | RF_Transactional);
				if (!Target)
				{
					Dirty.Restore();
					if (bOwnTransaction) Transaction.Cancel();
					Error = FString::Printf(TEXT("failed to create StaticMesh '%s'"), *Staged.ObjectPath);
					return false;
				}
				bCreated = true;
			}
			else
			{
				bAddedTransactionalFlag = !Target->HasAnyFlags(RF_Transactional);
				Target->SetFlags(RF_Transactional);
			}
			Target->Modify();

			// No target state is written before FinishAssemblyBuild (ApplyToStaticMesh returns false only
			// before it writes, NaniteAssemblyDataBuilder.cpp:155-159), so cancelling the transaction we
			// opened plus undoing the flag/dirty bookkeeping is a full rollback.
			auto Fail = [&](const FString& Why) -> bool
			{
				if (bOwnTransaction)
				{
					if (bCreated)
					{
						Target->ClearFlags(RF_Public | RF_Standalone);
						Target->MarkAsGarbage();
					}
					else if (bAddedTransactionalFlag)
					{
						Target->ClearFlags(RF_Transactional);
					}
					Dirty.Restore();
					Transaction.Cancel();
					Error = Why;
				}
				else
				{
					Error = Why + TEXT("; ran inside an outer transaction, Undo retained");
				}
				return false;
			};

			UNaniteAssemblyStaticMeshBuilder* Builder = UNaniteAssemblyStaticMeshBuilder::BeginEditStaticMeshAssemblyBuild(Target);
			if (!Builder)
			{
				return Fail(TEXT("BeginEditStaticMeshAssemblyBuild refused the target mesh (see LogNaniteAssemblyBuilder)"));
			}

			for (int32 PartIndex = 0; PartIndex < Staged.Parts.Num(); ++PartIndex)
			{
				const FStagedPart& Part = Staged.Parts[PartIndex];
				if (!Builder->AddAssemblyParts(Part.Mesh, TArrayView<const FTransform>(Part.Transforms), Part.MergeOptions))
				{
					return Fail(FString::Printf(TEXT("AddAssemblyParts refused parts[%d] '%s' (see LogNaniteAssemblyBuilder)"),
						PartIndex + 1, *Part.Mesh->GetPathName()));
				}
			}

			UStaticMesh* Finished = nullptr;
			if (!Builder->FinishAssemblyBuild(Finished) || Finished != Target)
			{
				return Fail(TEXT("FinishAssemblyBuild failed (no assembly parts were applied)"));
			}
			// FinishAssemblyBuild already sets NaniteSettings.bEnabled and calls TargetMesh->PostEditChange(),
			// which starts the async static mesh build; no second PostEditChangeProperty is needed.

			if (bCreated)
			{
				FAssetRegistryModule::AssetCreated(Target);
			}
			Package->MarkPackageDirty();
		}
		// The nested FScopedTransaction has ended here: UTransBuffer::ActiveCount is back to the
		// caller's depth (TransBuffer.h:31), so a save below fires the runner's checkpoint legally.

		if (Request.bWaitForCompile || Request.bSave)
		{
			TArray<UStaticMesh*> Meshes;
			Meshes.Add(Target);
			FStaticMeshCompilingManager::Get().FinishCompilation(TArrayView<UStaticMesh* const>(Meshes));
		}
		OutResult.bCompiled = !Target->IsCompiling();

		if (Request.bSave)
		{
			if (!Session.EnsurePackageEditable(Package, TEXT("nanite_assembly_build save"), /*bForceRefresh=*/true))
			{
				Error = FString::Printf(TEXT("built '%s' but package is not editable for save: %s"), *Staged.ObjectPath, *Session.EditAccessFailure);
				OutResult.Mesh = Target;
				OutResult.PackageName = Staged.PackageName;
				OutResult.ObjectPath = Staged.ObjectPath;
				OutResult.bCreated = bCreated;
				OutResult.bOverwritten = !bCreated;
				return false;
			}
			if (!UEditorLoadingAndSavingUtils::SavePackages({ Package }, /*bOnlyDirty=*/false))
			{
				Error = FString::Printf(TEXT("built '%s' but failed to save package '%s' to disk"), *Staged.ObjectPath, *Staged.PackageName);
				OutResult.Mesh = Target;
				OutResult.PackageName = Staged.PackageName;
				OutResult.ObjectPath = Staged.ObjectPath;
				OutResult.bCreated = bCreated;
				OutResult.bOverwritten = !bCreated;
				return false;
			}
			OutResult.bSaved = true;
		}

		OutResult.Mesh = Target;
		OutResult.PackageName = Staged.PackageName;
		OutResult.ObjectPath = Staged.ObjectPath;
		OutResult.bCreated = bCreated;
		OutResult.bOverwritten = !bCreated;
		return true;
	}
}
#endif // WITH_NSAI_NANITE_ASSEMBLY

// ============================================================================
// Lua binding
// ============================================================================
namespace
{
	void BindNaniteAssemblyInfo(sol::state& Lua, FLuaSessionData& Session)
	{
		Lua.set_function("nanite_assembly_info", [&Session](const std::string& MeshPathStd, sol::this_state S) -> sol::object
		{
			sol::state_view LuaView(S);
			const FString MeshPath = NeoLuaStr::ToFString(MeshPathStd);
#if NSAI_NANITE_ASSEMBLY_DATA
			UStaticMesh* Mesh = NeoLuaAsset::Resolve<UStaticMesh>(MeshPath);
			if (!Mesh)
			{
				Session.Log(FString::Printf(TEXT("[FAIL] nanite_assembly_info -> static mesh not found: %s"), *MeshPath));
				return MakeErrorTable(LuaView, FString::Printf(TEXT("static mesh not found: %s"), *MeshPath));
			}
			sol::table Result = LuaView.create_table();
			Result["ok"] = true;
			AppendAssemblyInfo(LuaView, Result, Mesh, /*bIncludeNodes=*/true);
			Session.Log(FString::Printf(TEXT("[OK] nanite_assembly_info(\"%s\") -> is_assembly=%s, parts=%d, nodes=%d"),
				*MeshPath,
				Mesh->IsNaniteAssembly() ? TEXT("true") : TEXT("false"),
				Mesh->GetNaniteSettings().NaniteAssemblyData.Parts.Num(),
				Mesh->GetNaniteSettings().NaniteAssemblyData.Nodes.Num()));
			return Result;
#else
			Session.Log(FString::Printf(TEXT("[FAIL] nanite_assembly_info(\"%s\") -> Nanite Assembly data requires UE 5.6+"), *MeshPath));
			sol::table Result = MakeErrorTable(LuaView, TEXT("unsupported_version: Nanite Assembly data (FMeshNaniteSettings::NaniteAssemblyData) requires UE 5.6+"));
			FillUnsupported(Result, TEXT("unsupported_version"));
			Result["min_version"] = "5.6";
			return Result;
#endif
		});
	}

#if WITH_NSAI_NANITE_ASSEMBLY
	void BindNaniteAssemblyAvailable(sol::state& Lua, FLuaSessionData& Session)
	{
		Lua.set_function("nanite_assembly_support", [&Session](sol::this_state S) -> sol::object
		{
			sol::state_view LuaView(S);
			const NSAINaniteAssembly::FSupport Support = NSAINaniteAssembly::QuerySupport();
			sol::table Result = LuaView.create_table();
			Result["ok"] = true;
			Result["available"] = Support.bAvailable;
			Result["supported"] = Support.bAvailable;
			Result["plugin"] = NeoLuaStr::ToStdString(NaniteAssemblyPluginName);
			Result["plugin_enabled"] = Support.bPluginEnabled;
			Result["compiled_in"] = true;
			Result["engine_version"] = NeoLuaStr::ToStdString(Support.EngineVersion);
			Result["min_version"] = "5.7";
			Result["assemblies_supported"] = Support.bAssembliesSupported;
			Result["reason"] = NeoLuaStr::ToStdString(Support.Reason);
			Session.Log(FString::Printf(TEXT("[OK] nanite_assembly_support -> available=%s, plugin_enabled=%s, assemblies_supported=%s"),
				Support.bAvailable ? TEXT("true") : TEXT("false"),
				Support.bPluginEnabled ? TEXT("true") : TEXT("false"),
				Support.bAssembliesSupported ? TEXT("true") : TEXT("false")));
			return Result;
		});

		Lua.set_function("nanite_assembly_build", [&Session](sol::table Params, sol::this_state S) -> sol::object
		{
			sol::state_view LuaView(S);
			FString Error;
			NSAINaniteAssembly::FBuildRequest Request;
			if (!ParseBuildRequest(Params, Request, Error))
			{
				Session.Log(FString::Printf(TEXT("[FAIL] nanite_assembly_build -> %s"), *Error));
				return MakeErrorTable(LuaView, Error);
			}

			NSAINaniteAssembly::FBuildResult Built;
			if (!NSAINaniteAssembly::Build(Request, Session, Built, Error))
			{
				Session.Log(FString::Printf(TEXT("[FAIL] nanite_assembly_build -> %s"), *Error));
				sol::table Result = MakeErrorTable(LuaView, Error);
				if (Built.Mesh)
				{
					// Built but not saved: report what exists so the caller can retry the save.
					Result["asset"] = NeoLuaStr::ToStdString(Built.PackageName);
					Result["object_path"] = NeoLuaStr::ToStdString(Built.ObjectPath);
					Result["saved"] = false;
				}
				return Result;
			}

			sol::table Result = LuaView.create_table();
			Result["ok"] = true;
			AppendAssemblyInfo(LuaView, Result, Built.Mesh, /*bIncludeNodes=*/false);
			Result["created"] = Built.bCreated;
			Result["overwritten"] = Built.bOverwritten;
			Result["saved"] = Built.bSaved;
			Result["compiled"] = Built.bCompiled;
			Result["transaction_owned"] = Built.bOwnedTransaction;
			const NSAINaniteAssembly::FSupport Support = NSAINaniteAssembly::QuerySupport();
			Result["plugin_enabled"] = Support.bPluginEnabled;
			Result["assemblies_supported"] = Support.bAssembliesSupported;
			if (!Support.bAssembliesSupported)
			{
				// The asset stores the parts, but FStaticMeshRenderData::Cache skipped the Nanite
				// assembly build (StaticMeshBuilder.cpp:409): no valid Nanite resource until
				// r.Nanite.AllowAssemblies=1 is set in DefaultEngine.ini [ConsoleVariables] and the
				// editor restarts (ECVF_ReadOnly, cached on first NaniteAssembliesSupported() call).
				Result["warning"] = "assemblies_supported=false: the asset stores the assembly parts but the built Nanite resource ignores them (valid_nanite_data=false) until r.Nanite.AllowAssemblies=1 is set in DefaultEngine.ini [ConsoleVariables] and the editor restarts";
			}

			// Asset-registry verification: the new asset must be discoverable by path after AssetCreated.
			bool bRegistered = false;
			if (IAssetRegistry* Registry = IAssetRegistry::Get())
			{
				bRegistered = Registry->GetAssetByObjectPath(FSoftObjectPath(Built.ObjectPath)).IsValid();
			}
			Result["registered"] = bRegistered;

			Session.Log(FString::Printf(TEXT("[OK] nanite_assembly_build -> %s (%s) parts=%d nodes=%d nanite=%s assembly=%s registered=%s compiled=%s saved=%s assemblies_supported=%s"),
				*Built.ObjectPath,
				Built.bCreated ? TEXT("created") : TEXT("overwritten"),
				Built.Mesh->GetNaniteSettings().NaniteAssemblyData.Parts.Num(),
				Built.Mesh->GetNaniteSettings().NaniteAssemblyData.Nodes.Num(),
				Built.Mesh->IsNaniteEnabled() ? TEXT("true") : TEXT("false"),
				Built.Mesh->IsNaniteAssembly() ? TEXT("true") : TEXT("false"),
				bRegistered ? TEXT("true") : TEXT("false"),
				Built.bCompiled ? TEXT("true") : TEXT("false"),
				Built.bSaved ? TEXT("true") : TEXT("false"),
				Support.bAssembliesSupported ? TEXT("true") : TEXT("false")));
			return Result;
		});
	}
#else
	void BindNaniteAssemblyUnavailable(sol::state& Lua, FLuaSessionData& Session)
	{
#if UE_VERSION_OLDER_THAN(5, 7, 0)
		const FString ReasonCode = TEXT("unsupported_version");
		const FString Reason = FString::Printf(
			TEXT("unsupported_version: the Nanite Assembly builder (%s plugin) requires UE 5.7+; this editor is %s"),
			NaniteAssemblyPluginName, *EngineVersionString());
#else
		const FString ReasonCode = TEXT("unsupported_plugin");
		const FString Reason = FString::Printf(
			TEXT("unsupported_plugin: the %s plugin sources were not available when NeoStackAI was built (Engine/Plugins/Experimental/%s); rebuild with the plugin present and enabled"),
			NaniteAssemblyPluginName, NaniteAssemblyPluginName);
#endif
		Lua.set_function("nanite_assembly_support", [Reason, ReasonCode, &Session](sol::this_state S) -> sol::object
		{
			sol::state_view LuaView(S);
			sol::table Result = LuaView.create_table();
			Result["ok"] = true;
			Result["available"] = false;
			FillUnsupported(Result, Reason);
			Result["reason_code"] = NeoLuaStr::ToStdString(ReasonCode);
			Result["plugin_enabled"] = IPluginManager::Get().FindEnabledPlugin(FStringView(NaniteAssemblyPluginName)).IsValid();
			Result["compiled_in"] = false;
			Session.Log(FString::Printf(TEXT("[OK] nanite_assembly_support -> available=false (%s)"), *Reason));
			return Result;
		});
		Lua.set_function("nanite_assembly_build", [Reason, ReasonCode, &Session](sol::optional<sol::table> /*Params*/, sol::this_state S) -> sol::object
		{
			sol::state_view LuaView(S);
			Session.Log(FString::Printf(TEXT("[FAIL] nanite_assembly_build -> %s"), *Reason));
			sol::table Result = MakeErrorTable(LuaView, Reason);
			FillUnsupported(Result, Reason);
			Result["reason_code"] = NeoLuaStr::ToStdString(ReasonCode);
			return Result;
		});
	}
#endif
}

namespace NSAINaniteAssemblyExtension
{
	const TArray<FLuaFunctionDoc>& GetNaniteAssemblyLuaDocs()
	{
		return NaniteAssemblyDocs;
	}

	void BindNaniteAssemblyLua(sol::state& Lua, FLuaSessionData& Session)
	{
		BindNaniteAssemblyInfo(Lua, Session);
#if WITH_NSAI_NANITE_ASSEMBLY
		BindNaniteAssemblyAvailable(Lua, Session);
#else
		BindNaniteAssemblyUnavailable(Lua, Session);
#endif
	}
}

#endif // WITH_NSAI_NANITEASSEMBLY_INTEGRATION
