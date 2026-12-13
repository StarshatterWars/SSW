#pragma once

#ifndef WITH_NSAI_INTERCHANGE_INTEGRATION
#define WITH_NSAI_INTERCHANGE_INTEGRATION 0
#endif
#if WITH_NSAI_INTERCHANGE_INTEGRATION
// Copyright 2026 Betide Studio. All Rights Reserved.
//
// Validated mesh-import aliases for the Interchange generic assets pipeline, plus the
// one factory-node summarizer shared by interchange_plan_import and get_import_data.
//
// Engine facts (UE 5.8):
//   UInterchangeGenericMeshPipeline bCollision / bImportCollisionAccordingToMeshName /
//   bOneConvexHullPerUCX / Collision / bForceCollisionPrimitiveGeneration / LodGroup /
//   bAutoComputeLODScreenSizes / LODScreenSizes / bCreatePhysicsAsset
//     Plugins/Interchange/Runtime/Source/Pipelines/Public/InterchangeGenericMeshPipeline.h:101,113,117,121,125,84,88,92,236
//   UInterchangeGenericCommonMeshesProperties::bImportLods
//     Plugins/Interchange/Runtime/Source/Pipelines/Public/InterchangeGenericAssetsPipelineSharedSettings.h:95
//   EInterchangeMeshCollision
//     Plugins/Interchange/Runtime/Source/Nodes/Public/InterchangeMeshDefinitions.h:11-38

#include "CoreMinimal.h"
#include "Misc/EngineVersionComparison.h"
#include "InterchangeMeshDefinitions.h"

#define SOL_ALL_SAFETIES_ON 1
#include <sol/sol.hpp>

class UInterchangeGenericAssetsPipeline;
class UInterchangeBaseNodeContainer;
class UFbxImportUI;

namespace NSAIInterchange
{
	/** Which importer a mesh verb should use. */
	enum class EImporterRoute : uint8
	{
		/** Default behaviour: FBX through UFbxImportUI + AssetTools (converted to
		 *  Interchange by the engine when no UFactory is forced), everything else
		 *  through the direct Interchange pipeline. Mesh aliases on an FBX upgrade
		 *  the route to Interchange (recorded in the result). */
		Auto,
		/** Direct UInterchangeManager::ImportAssetWithResult with our pipeline. */
		Interchange,
		/** UAssetImportTask with Task->Factory = UFbxFactory (FBX only). */
		Legacy,
	};

	/** Staged, fully validated option set. Nothing here has touched an engine object. */
	struct FMeshImportOptions
	{
		TOptional<bool> bCollision;                          // collision
		TOptional<bool> bCollisionByName;                    // collision_by_name
		TOptional<bool> bOneConvexHullPerUCX;                // one_convex_hull_per_ucx
		TOptional<EInterchangeMeshCollision> CollisionType;  // collision_type
		TOptional<bool> bForceCollisionPrimitives;           // force_collision_primitives (5.6+)
		TOptional<bool> bImportLods;                         // import_lods
		TOptional<FName> LodGroup;                           // lod_group
		TOptional<TArray<float>> LodScreenSizes;             // lod_screen_sizes
		TOptional<bool> bCreatePhysicsAsset;                 // create_physics_asset
		EImporterRoute Importer = EImporterRoute::Auto;      // importer
		bool bImporterExplicit = false;

		/** True when any pipeline-affecting alias (not `importer`) was supplied. */
		bool HasAnyPipelineOption() const;
	};

	/** The documented alias keys, in docs order. */
	const TArray<FString>& GetMeshOptionKeys();

	/**
	 * Read and validate every documented alias from Opts. Refuses the whole set on the
	 * first bad key type, unknown enum name, non-number LOD screen size, or an option
	 * the selected importer cannot honour. Unrelated keys are ignored (they belong to
	 * the transform/type/skeleton aliases or the properties={} passthrough).
	 */
	bool ParseAndStageMeshOptions(const sol::table& Opts, FMeshImportOptions& Out, FString& Error);

	/** Write the staged options onto the pipeline chain. Only call after a successful parse. */
	void ApplyMeshOptions(UInterchangeGenericAssetsPipeline* Pipeline, const FMeshImportOptions& Options);

	/**
	 * Legacy (UFbxImportUI) projection of the subset the FBX importer understands:
	 * collision -> bAutoGenerateCollision, import_lods -> bImportMeshLODs,
	 * lod_group -> StaticMeshLODGroup, create_physics_asset -> bCreatePhysicsAsset.
	 * ParseAndStageMeshOptions already refused the rest for importer='legacy'.
	 */
	void ApplyMeshOptionsToFbxImportUI(UFbxImportUI* FbxUI, const FMeshImportOptions& Options);

	/** Enum helpers for EInterchangeMeshCollision (accepts Box, Convex18DOP, "18DOP Simplified", none, ...). */
	bool ParseCollisionType(const FString& Input, EInterchangeMeshCollision& Out);
	FString CollisionTypeToString(EInterchangeMeshCollision Value);
	FString CollisionTypeNamesForError();

	/** importer alias helpers. */
	bool ParseImporter(const FString& Input, EImporterRoute& Out);
	const TCHAR* ImporterToString(EImporterRoute Route);

	/**
	 * Decide the effective route for a file. Returns false with Error when the
	 * combination is impossible (importer='legacy' on a non-FBX file).
	 * OutNote carries the "auto upgraded to interchange" explanation when relevant.
	 */
	bool ResolveImporter(const FString& FilePath, const FMeshImportOptions& Options, EImporterRoute& OutRoute, FString& OutNote, FString& Error);

	/**
	 * Summarize every UInterchangeMeshFactoryNode in a container:
	 *   { {uid, label, class='static'|'skeletal'|'geometry_cache'|'mesh', lod_data_count,
	 *      lods={ {index, uid, mesh_count, collision={box,sphere,capsule,convex,total},
	 *              import_collision?, collision_type?} },
	 *      collision_total, lod_group?, create_physics_asset?} }
	 * Uses GetLODMeshDataArrayCount / Get*CollisionsMeshDataArray on 5.8 and the
	 * pre-5.8 *UidsCount accessors before that (they are UE_DEPRECATED(5.8)).
	 */
	sol::table SummarizeMeshFactoryNodes(const UInterchangeBaseNodeContainer* Container, sol::state_view& Lua, int32* OutMeshFactoryNodeCount = nullptr);

	/**
	 * Post-import echo of LOD/collision counts: for each imported object
	 * path that is a UStaticMesh or USkeletalMesh,
	 *   {path, class, lod_count, has_collision, collision_shapes, nanite_enabled?, physics_asset?, physics_bodies?}
	 */
	sol::table DescribeImportedMeshes(const TArray<FString>& ImportedPaths, sol::state_view& Lua);
}
#endif
