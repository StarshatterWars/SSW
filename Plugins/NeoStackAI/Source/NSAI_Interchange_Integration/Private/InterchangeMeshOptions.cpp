#ifndef WITH_NSAI_INTERCHANGE_INTEGRATION
#define WITH_NSAI_INTERCHANGE_INTEGRATION 0
#endif
#if WITH_NSAI_INTERCHANGE_INTEGRATION
// Copyright 2026 Betide Studio. All Rights Reserved.

#include "InterchangeMeshOptions.h"

#include "Lua/LuaAssetResolver.h"
#include "Lua/LuaStr.h"

#include "InterchangeGenericAssetsPipeline.h"
#include "InterchangeGenericAssetsPipelineSharedSettings.h"
#include "InterchangeGenericMeshPipeline.h"
#include "InterchangeMeshFactoryNode.h"
#include "InterchangeStaticMeshFactoryNode.h"
#include "InterchangeSkeletalMeshFactoryNode.h"
#include "InterchangeStaticMeshLodDataNode.h"
#include "InterchangeSkeletalMeshLodDataNode.h"
#include "Nodes/InterchangeBaseNode.h"
#include "Nodes/InterchangeBaseNodeContainer.h"
#include "Nodes/InterchangeFactoryBaseNode.h"

#include "Factories/FbxImportUI.h"
#include "Factories/FbxStaticMeshImportData.h"
#include "Factories/FbxSkeletalMeshImportData.h"

#include "Engine/StaticMesh.h"
#include "Engine/SkeletalMesh.h"
#include "PhysicsEngine/BodySetup.h"
#include "StaticMeshCompiler.h"
#include "SkinnedAssetCompiler.h"
#include "PhysicsEngine/AggregateGeom.h"
#include "PhysicsEngine/PhysicsAsset.h"
#include "Misc/Paths.h"
#include "UObject/Class.h"

namespace NSAIInterchange
{

// ============================================================================
// Enum + alias helpers
// ============================================================================

static FString NormalizeToken(FString Value)
{
	Value.TrimStartAndEndInline();
	Value.ReplaceInline(TEXT("_"), TEXT(""));
	Value.ReplaceInline(TEXT("-"), TEXT(""));
	Value.ReplaceInline(TEXT(" "), TEXT(""));
	Value.ToLowerInline();
	return Value;
}

bool ParseCollisionType(const FString& Input, EInterchangeMeshCollision& Out)
{
	const UEnum* Enum = StaticEnum<EInterchangeMeshCollision>();
	if (!Enum)
	{
		return false;
	}
	const FString Normalized = NormalizeToken(Input);
	if (Normalized.IsEmpty())
	{
		return false;
	}
	// UEnum::NumEnums() includes the trailing _MAX entry; skip it by name.
	for (int32 Index = 0; Index < Enum->NumEnums(); ++Index)
	{
		const FString ShortName = Enum->GetNameStringByIndex(Index);
		if (ShortName.EndsWith(TEXT("_MAX")))
		{
			continue;
		}
		const int64 Value = Enum->GetValueByIndex(Index);
		if (Normalized == NormalizeToken(ShortName)
			|| Normalized == NormalizeToken(Enum->GetDisplayNameTextByIndex(Index).ToString()))
		{
			Out = static_cast<EInterchangeMeshCollision>(Value);
			return true;
		}
	}
	return false;
}

FString CollisionTypeToString(EInterchangeMeshCollision Value)
{
	const UEnum* Enum = StaticEnum<EInterchangeMeshCollision>();
	return Enum ? Enum->GetNameStringByValue(static_cast<int64>(Value)) : FString::Printf(TEXT("%d"), static_cast<int32>(Value));
}

FString CollisionTypeNamesForError()
{
	const UEnum* Enum = StaticEnum<EInterchangeMeshCollision>();
	if (!Enum)
	{
		return TEXT("Box, Sphere, Capsule, Convex10DOP_X, Convex10DOP_Y, Convex10DOP_Z, Convex18DOP, Convex26DOP, None");
	}
	TArray<FString> Names;
	for (int32 Index = 0; Index < Enum->NumEnums(); ++Index)
	{
		const FString ShortName = Enum->GetNameStringByIndex(Index);
		if (!ShortName.EndsWith(TEXT("_MAX")))
		{
			Names.Add(ShortName);
		}
	}
	return FString::Join(Names, TEXT(", "));
}

bool ParseImporter(const FString& Input, EImporterRoute& Out)
{
	const FString Normalized = NormalizeToken(Input);
	if (Normalized == TEXT("auto") || Normalized == TEXT("default"))
	{
		Out = EImporterRoute::Auto;
		return true;
	}
	if (Normalized == TEXT("interchange"))
	{
		Out = EImporterRoute::Interchange;
		return true;
	}
	if (Normalized == TEXT("legacy") || Normalized == TEXT("fbx") || Normalized == TEXT("fbxfactory"))
	{
		Out = EImporterRoute::Legacy;
		return true;
	}
	return false;
}

const TCHAR* ImporterToString(EImporterRoute Route)
{
	switch (Route)
	{
	case EImporterRoute::Interchange: return TEXT("interchange");
	case EImporterRoute::Legacy:      return TEXT("legacy");
	default:                          return TEXT("auto");
	}
}

const TArray<FString>& GetMeshOptionKeys()
{
	static const TArray<FString> Keys = {
		TEXT("collision"), TEXT("collision_by_name"), TEXT("one_convex_hull_per_ucx"), TEXT("collision_type"),
		TEXT("force_collision_primitives"), TEXT("import_lods"), TEXT("lod_group"), TEXT("lod_screen_sizes"),
		TEXT("create_physics_asset"), TEXT("importer")
	};
	return Keys;
}

bool FMeshImportOptions::HasAnyPipelineOption() const
{
	return bCollision.IsSet() || bCollisionByName.IsSet() || bOneConvexHullPerUCX.IsSet() || CollisionType.IsSet()
		|| bForceCollisionPrimitives.IsSet() || bImportLods.IsSet() || LodGroup.IsSet() || LodScreenSizes.IsSet()
		|| bCreatePhysicsAsset.IsSet();
}

// ============================================================================
// Parse / stage
// ============================================================================

static bool ReadBool(const sol::table& Opts, const char* Key, TOptional<bool>& Out, FString& Error)
{
	sol::object Value = Opts[Key];
	if (Value == sol::lua_nil)
	{
		return true;
	}
	if (Value.get_type() != sol::type::boolean)
	{
		Error = FString::Printf(TEXT("option '%s' expects a boolean (true/false), got %s"), UTF8_TO_TCHAR(Key), UTF8_TO_TCHAR(sol::type_name(Value.lua_state(), Value.get_type()).c_str()));
		return false;
	}
	Out = Value.as<bool>();
	return true;
}

bool ParseAndStageMeshOptions(const sol::table& Opts, FMeshImportOptions& Out, FString& Error)
{
	FMeshImportOptions Staged;

	if (!ReadBool(Opts, "collision", Staged.bCollision, Error)) return false;
	if (!ReadBool(Opts, "collision_by_name", Staged.bCollisionByName, Error)) return false;
	if (!ReadBool(Opts, "one_convex_hull_per_ucx", Staged.bOneConvexHullPerUCX, Error)) return false;
	if (!ReadBool(Opts, "force_collision_primitives", Staged.bForceCollisionPrimitives, Error)) return false;
	if (!ReadBool(Opts, "import_lods", Staged.bImportLods, Error)) return false;
	if (!ReadBool(Opts, "create_physics_asset", Staged.bCreatePhysicsAsset, Error)) return false;

	// collision_type: enum name of EInterchangeMeshCollision (the pipeline's fallback
	// collision when the file carries no UBX_/UCP_/USP_/UCX_ meshes).
	{
		sol::object Value = Opts["collision_type"];
		if (Value != sol::lua_nil)
		{
			if (Value.get_type() != sol::type::string)
			{
				Error = FString::Printf(TEXT("option 'collision_type' expects an enum name string; valid names: %s"), *CollisionTypeNamesForError());
				return false;
			}
			const FString Name = NeoLuaStr::ToFString(Value.as<std::string>());
			EInterchangeMeshCollision Parsed;
			if (!ParseCollisionType(Name, Parsed))
			{
				Error = FString::Printf(TEXT("option 'collision_type' has unknown value '%s'; valid names: %s"), *Name, *CollisionTypeNamesForError());
				return false;
			}
			Staged.CollisionType = Parsed;
		}
	}

	// force_collision_primitives exists from 5.6 (InterchangeGenericMeshPipeline.h 5.6:101, 5.7:101, 5.8:125; absent in 5.5).
#if UE_VERSION_OLDER_THAN(5, 6, 0)
	if (Staged.bForceCollisionPrimitives.IsSet())
	{
		Error = TEXT("unsupported: option 'force_collision_primitives' needs UE 5.6+ (UInterchangeGenericMeshPipeline::bForceCollisionPrimitiveGeneration does not exist on 5.5)");
		return false;
	}
#endif

	// lod_group: FName written to UInterchangeGenericMeshPipeline::LodGroup.
	{
		sol::object Value = Opts["lod_group"];
		if (Value != sol::lua_nil)
		{
			if (Value.get_type() != sol::type::string)
			{
				Error = TEXT("option 'lod_group' expects a string (a static mesh LOD group name such as 'LevelArchitecture', or '' for none)");
				return false;
			}
			const FString Name = NeoLuaStr::ToFString(Value.as<std::string>());
			Staged.LodGroup = Name.IsEmpty() ? NAME_None : FName(*Name);
		}
	}

	// lod_screen_sizes: array of finite numbers; disables auto-compute on the pipeline.
	{
		sol::object Value = Opts["lod_screen_sizes"];
		if (Value != sol::lua_nil)
		{
			if (Value.get_type() != sol::type::table)
			{
				Error = TEXT("option 'lod_screen_sizes' expects an array of numbers, e.g. {1.0, 0.5, 0.25}");
				return false;
			}
			TArray<float> Sizes;
			sol::table Table = Value.as<sol::table>();
			const int32 Count = static_cast<int32>(Table.size());
			if (Count <= 0)
			{
				Error = TEXT("option 'lod_screen_sizes' must contain at least one number");
				return false;
			}
			for (int32 Index = 1; Index <= Count; ++Index)
			{
				sol::object Entry = Table[Index];
				if (Entry.get_type() != sol::type::number)
				{
					Error = FString::Printf(TEXT("option 'lod_screen_sizes'[%d] expects a number, got %s"), Index, UTF8_TO_TCHAR(sol::type_name(Entry.lua_state(), Entry.get_type()).c_str()));
					return false;
				}
				const double Number = Entry.as<double>();
				if (!FMath::IsFinite(Number) || Number < 0.0)
				{
					Error = FString::Printf(TEXT("option 'lod_screen_sizes'[%d] must be a finite number >= 0"), Index);
					return false;
				}
				Sizes.Add(static_cast<float>(Number));
			}
			Staged.LodScreenSizes = MoveTemp(Sizes);
		}
	}

	// importer: 'auto' | 'interchange' | 'legacy'
	{
		sol::object Value = Opts["importer"];
		if (Value != sol::lua_nil)
		{
			if (Value.get_type() != sol::type::string)
			{
				Error = TEXT("option 'importer' expects one of 'auto', 'interchange', 'legacy'");
				return false;
			}
			const FString Name = NeoLuaStr::ToFString(Value.as<std::string>());
			EImporterRoute Route;
			if (!ParseImporter(Name, Route))
			{
				Error = FString::Printf(TEXT("option 'importer' has unknown value '%s'; expected 'auto', 'interchange' or 'legacy'"), *Name);
				return false;
			}
			Staged.Importer = Route;
			Staged.bImporterExplicit = true;
		}
	}

	// The legacy UFbxImportUI path only understands a subset; refuse the rest up front
	// rather than silently dropping them.
	if (Staged.Importer == EImporterRoute::Legacy)
	{
		TArray<FString> Unsupported;
		if (Staged.bCollisionByName.IsSet()) Unsupported.Add(TEXT("collision_by_name"));
		if (Staged.bOneConvexHullPerUCX.IsSet()) Unsupported.Add(TEXT("one_convex_hull_per_ucx"));
		if (Staged.CollisionType.IsSet()) Unsupported.Add(TEXT("collision_type"));
		if (Staged.bForceCollisionPrimitives.IsSet()) Unsupported.Add(TEXT("force_collision_primitives"));
		if (Staged.LodScreenSizes.IsSet()) Unsupported.Add(TEXT("lod_screen_sizes"));
		if (Unsupported.Num() > 0)
		{
			Error = FString::Printf(TEXT("unsupported: importer='legacy' (UFbxImportUI) cannot honour %s; use importer='interchange' or drop the option"), *FString::Join(Unsupported, TEXT(", ")));
			return false;
		}
	}

	Out = MoveTemp(Staged);
	return true;
}

// ============================================================================
// Apply
// ============================================================================

void ApplyMeshOptions(UInterchangeGenericAssetsPipeline* Pipeline, const FMeshImportOptions& Options)
{
	if (!Pipeline)
	{
		return;
	}

	if (UInterchangeGenericMeshPipeline* Mesh = Pipeline->MeshPipeline)
	{
		if (Options.bCollision.IsSet())              Mesh->bCollision = Options.bCollision.GetValue();
		if (Options.bCollisionByName.IsSet())        Mesh->bImportCollisionAccordingToMeshName = Options.bCollisionByName.GetValue();
		if (Options.bOneConvexHullPerUCX.IsSet())    Mesh->bOneConvexHullPerUCX = Options.bOneConvexHullPerUCX.GetValue();
		if (Options.CollisionType.IsSet())           Mesh->Collision = Options.CollisionType.GetValue();
#if !UE_VERSION_OLDER_THAN(5, 6, 0)
		if (Options.bForceCollisionPrimitives.IsSet()) Mesh->bForceCollisionPrimitiveGeneration = Options.bForceCollisionPrimitives.GetValue();
#endif
		if (Options.LodGroup.IsSet())                Mesh->LodGroup = Options.LodGroup.GetValue();
		if (Options.LodScreenSizes.IsSet())
		{
			Mesh->bAutoComputeLODScreenSizes = false;
			Mesh->LODScreenSizes = Options.LodScreenSizes.GetValue();
		}
		if (Options.bCreatePhysicsAsset.IsSet())     Mesh->bCreatePhysicsAsset = Options.bCreatePhysicsAsset.GetValue();
	}

	if (UInterchangeGenericCommonMeshesProperties* Common = Pipeline->CommonMeshesProperties)
	{
		if (Options.bImportLods.IsSet())             Common->bImportLods = Options.bImportLods.GetValue();
	}
}

void ApplyMeshOptionsToFbxImportUI(UFbxImportUI* FbxUI, const FMeshImportOptions& Options)
{
	if (!FbxUI)
	{
		return;
	}
	if (Options.bCreatePhysicsAsset.IsSet())
	{
		FbxUI->bCreatePhysicsAsset = Options.bCreatePhysicsAsset.GetValue() ? 1 : 0;
	}
	if (FbxUI->StaticMeshImportData)
	{
		if (Options.bCollision.IsSet())  FbxUI->StaticMeshImportData->bAutoGenerateCollision = Options.bCollision.GetValue() ? 1 : 0;
		if (Options.bImportLods.IsSet()) FbxUI->StaticMeshImportData->bImportMeshLODs = Options.bImportLods.GetValue() ? 1 : 0;
		if (Options.LodGroup.IsSet())    FbxUI->StaticMeshImportData->StaticMeshLODGroup = Options.LodGroup.GetValue();
	}
	if (FbxUI->SkeletalMeshImportData)
	{
		if (Options.bImportLods.IsSet()) FbxUI->SkeletalMeshImportData->bImportMeshLODs = Options.bImportLods.GetValue() ? 1 : 0;
	}
}

// ============================================================================
// Route
// ============================================================================

bool ResolveImporter(const FString& FilePath, const FMeshImportOptions& Options, EImporterRoute& OutRoute, FString& OutNote, FString& Error)
{
	const bool bIsFbx = FPaths::GetExtension(FilePath).Equals(TEXT("fbx"), ESearchCase::IgnoreCase);
	OutNote.Reset();

	switch (Options.Importer)
	{
	case EImporterRoute::Legacy:
		if (!bIsFbx)
		{
			Error = FString::Printf(TEXT("unsupported: importer='legacy' forces UFbxFactory and only applies to .fbx files (got .%s); use importer='interchange'"), *FPaths::GetExtension(FilePath));
			return false;
		}
		OutRoute = EImporterRoute::Legacy;
		return true;

	case EImporterRoute::Interchange:
		OutRoute = EImporterRoute::Interchange;
		return true;

	case EImporterRoute::Auto:
	default:
		if (!bIsFbx)
		{
			OutRoute = EImporterRoute::Interchange;
			return true;
		}
		if (Options.HasAnyPipelineOption())
		{
			// Mesh aliases target the Interchange pipeline chain; keep them honest by
			// routing the FBX directly through Interchange instead of dropping them.
			OutRoute = EImporterRoute::Interchange;
			OutNote = TEXT("importer='auto' upgraded to 'interchange' because Interchange mesh options (collision*/lod*/create_physics_asset) were supplied for an FBX; pass importer='legacy' to force UFbxFactory");
			return true;
		}
		OutRoute = EImporterRoute::Auto;
		return true;
	}
}

// ============================================================================
// Factory node summary (shared by interchange_plan_import and get_import_data)
// ============================================================================

static const char* ClassifyMeshFactoryNode(const UInterchangeMeshFactoryNode* Node)
{
	if (Cast<UInterchangeStaticMeshFactoryNode>(Node))
	{
		return "static";
	}
	if (Cast<UInterchangeSkeletalMeshFactoryNode>(Node))
	{
		return "skeletal";
	}
	// Geometry cache factory node lives in the same module; classify by the asset
	// class name so we do not have to link its header/API.
	if (const UClass* ObjectClass = Node->GetObjectClass())
	{
		if (ObjectClass->GetName() == TEXT("GeometryCache"))
		{
			return "geometry_cache";
		}
	}
	return "mesh";
}

static sol::table SummarizeStaticLod(const UInterchangeStaticMeshLodDataNode* Lod, sol::state_view& Lua, int32& OutCollisionTotal)
{
	sol::table T = Lua.create_table();
	int32 Box = 0, Sphere = 0, Capsule = 0, Convex = 0, MeshCount = 0;
#if UE_VERSION_OLDER_THAN(5, 8, 0)
	MeshCount = Lod->GetMeshUidsCount();
	Box = Lod->GetBoxCollisionMeshUidsCount();
	Sphere = Lod->GetSphereCollisionMeshUidsCount();
	Capsule = Lod->GetCapsuleCollisionMeshUidsCount();
	Convex = Lod->GetConvexCollisionMeshUidsCount();
#else
	MeshCount = Lod->GetLODMeshDataArrayCount();
	{
		TArray<FInterchangeLODMeshData> Data;
		Lod->GetBoxCollisionsMeshDataArray(Data);
		Box = Data.Num();
		Data.Reset();
		Lod->GetSphereCollisionsMeshDataArray(Data);
		Sphere = Data.Num();
		Data.Reset();
		Lod->GetCapsuleCollisionsMeshDataArray(Data);
		Capsule = Data.Num();
		Data.Reset();
		Lod->GetConvexCollisionsMeshDataArray(Data);
		Convex = Data.Num();
	}
#endif
	T["mesh_count"] = MeshCount;
	sol::table Collision = Lua.create_table();
	Collision["box"] = Box;
	Collision["sphere"] = Sphere;
	Collision["capsule"] = Capsule;
	Collision["convex"] = Convex;
	Collision["total"] = Box + Sphere + Capsule + Convex;
	T["collision"] = Collision;
	OutCollisionTotal += Box + Sphere + Capsule + Convex;

	bool bImportCollision = false;
	if (Lod->GetImportCollision(bImportCollision))
	{
		T["import_collision"] = bImportCollision;
	}
	EInterchangeMeshCollision CollisionType = EInterchangeMeshCollision::None;
	if (Lod->GetImportCollisionType(CollisionType))
	{
		T["collision_type"] = TCHAR_TO_UTF8(*CollisionTypeToString(CollisionType));
	}
	return T;
}

sol::table SummarizeMeshFactoryNodes(const UInterchangeBaseNodeContainer* Container, sol::state_view& Lua, int32* OutMeshFactoryNodeCount)
{
	sol::table Result = Lua.create_table();
	int32 Count = 0;
	if (!Container)
	{
		if (OutMeshFactoryNodeCount) *OutMeshFactoryNodeCount = 0;
		return Result;
	}

	// Deterministic order: collect then sort by uid so 5.7/5.8 outputs diff cleanly.
	TArray<TPair<FString, const UInterchangeMeshFactoryNode*>> Nodes;
	Container->IterateNodesOfType<UInterchangeMeshFactoryNode>([&Nodes](const FString& Uid, UInterchangeMeshFactoryNode* Node)
	{
		if (Node)
		{
			Nodes.Emplace(Uid, Node);
		}
	});
	Nodes.Sort([](const TPair<FString, const UInterchangeMeshFactoryNode*>& A, const TPair<FString, const UInterchangeMeshFactoryNode*>& B)
	{
		return A.Key < B.Key;
	});

	for (const TPair<FString, const UInterchangeMeshFactoryNode*>& Pair : Nodes)
	{
		const UInterchangeMeshFactoryNode* Node = Pair.Value;
		sol::table Entry = Lua.create_table();
		Entry["uid"] = TCHAR_TO_UTF8(*Pair.Key);
		Entry["label"] = TCHAR_TO_UTF8(*Node->GetDisplayLabel());
		Entry["class"] = ClassifyMeshFactoryNode(Node);
		Entry["lod_data_count"] = Node->GetLodDataCount();

		FName LodGroup;
		if (Node->GetCustomLODGroup(LodGroup))
		{
			Entry["lod_group"] = TCHAR_TO_UTF8(*LodGroup.ToString());
		}
		if (const UInterchangeSkeletalMeshFactoryNode* Skeletal = Cast<UInterchangeSkeletalMeshFactoryNode>(Node))
		{
			bool bCreatePhysicsAsset = false;
			if (Skeletal->GetCustomCreatePhysicsAsset(bCreatePhysicsAsset))
			{
				Entry["create_physics_asset"] = bCreatePhysicsAsset;
			}
		}

		TArray<FString> LodUids;
		Node->GetLodDataUniqueIds(LodUids);
		sol::table Lods = Lua.create_table();
		int32 CollisionTotal = 0;
		for (int32 Index = 0; Index < LodUids.Num(); ++Index)
		{
			const UInterchangeBaseNode* LodBase = Container->GetNode(LodUids[Index]);
			sol::table LodEntry;
			if (const UInterchangeStaticMeshLodDataNode* StaticLod = Cast<UInterchangeStaticMeshLodDataNode>(LodBase))
			{
				LodEntry = SummarizeStaticLod(StaticLod, Lua, CollisionTotal);
			}
			else if (const UInterchangeSkeletalMeshLodDataNode* SkeletalLod = Cast<UInterchangeSkeletalMeshLodDataNode>(LodBase))
			{
				LodEntry = Lua.create_table();
				LodEntry["mesh_count"] = SkeletalLod->GetMeshUidsCount();
			}
			else
			{
				LodEntry = Lua.create_table();
				LodEntry["mesh_count"] = 0;
				LodEntry["missing"] = true;
			}
			LodEntry["index"] = Index;
			LodEntry["uid"] = TCHAR_TO_UTF8(*LodUids[Index]);
			Lods[Index + 1] = LodEntry;
		}
		Entry["lods"] = Lods;
		Entry["collision_total"] = CollisionTotal;

		Result[++Count] = Entry;
	}

	if (OutMeshFactoryNodeCount)
	{
		*OutMeshFactoryNodeCount = Count;
	}
	return Result;
}

// ============================================================================
// Post-import echo
// ============================================================================

sol::table DescribeImportedMeshes(const TArray<FString>& ImportedPaths, sol::state_view& Lua)
{
	sol::table Result = Lua.create_table();
	int32 Count = 0;
	for (const FString& Path : ImportedPaths)
	{
		UObject* Object = FindObject<UObject>(nullptr, *Path);
		if (!Object)
		{
			Object = NeoLuaAsset::Resolve<UObject>(Path);
		}
		if (!Object)
		{
			continue;
		}

		if (UStaticMesh* StaticMesh = Cast<UStaticMesh>(Object))
		{
			// Interchange hands the asset back before the async mesh build has run; LOD render data and
			// generated collision only exist once compilation finished (FStaticMeshCompilingManager).
			if (StaticMesh->IsCompiling())
			{
				FStaticMeshCompilingManager::Get().FinishCompilation({ StaticMesh });
			}
			else if (StaticMesh->GetNumLODs() == 0 && StaticMesh->GetNumSourceModels() > 0)
			{
				// The build has not been scheduled yet (it lands on a later tick after an Interchange
				// import or re-import); build now so the echoed counts match what open_asset():info() sees.
				StaticMesh->Build(/*bInSilent=*/true);
				// Build() only schedules the work when async static mesh compilation is enabled.
				if (StaticMesh->IsCompiling())
				{
					FStaticMeshCompilingManager::Get().FinishCompilation({ StaticMesh });
				}
			}
			sol::table Entry = Lua.create_table();
			Entry["path"] = TCHAR_TO_UTF8(*StaticMesh->GetPathName());
			Entry["class"] = "StaticMesh";
			Entry["lod_count"] = StaticMesh->GetNumLODs() > 0 ? StaticMesh->GetNumLODs() : StaticMesh->GetNumSourceModels();
			Entry["source_lod_count"] = StaticMesh->GetNumSourceModels();
			Entry["nanite_enabled"] = StaticMesh->IsNaniteEnabled();
			UBodySetup* BodySetup = StaticMesh->GetBodySetup();
			Entry["has_collision"] = BodySetup != nullptr;
			Entry["collision_shapes"] = BodySetup ? BodySetup->AggGeom.GetElementCount() : 0;
			Result[++Count] = Entry;
		}
		else if (USkeletalMesh* SkeletalMesh = Cast<USkeletalMesh>(Object))
		{
			if (SkeletalMesh->IsCompiling())
			{
				FSkinnedAssetCompilingManager::Get().FinishCompilation({ SkeletalMesh });
			}
			sol::table Entry = Lua.create_table();
			Entry["path"] = TCHAR_TO_UTF8(*SkeletalMesh->GetPathName());
			Entry["class"] = "SkeletalMesh";
			Entry["lod_count"] = SkeletalMesh->GetLODNum();
			UPhysicsAsset* PhysicsAsset = SkeletalMesh->GetPhysicsAsset();
			Entry["has_collision"] = PhysicsAsset != nullptr;
			Entry["physics_asset"] = PhysicsAsset ? TCHAR_TO_UTF8(*PhysicsAsset->GetPathName()) : "None";
			Entry["physics_bodies"] = PhysicsAsset ? PhysicsAsset->SkeletalBodySetups.Num() : 0;
			Entry["collision_shapes"] = PhysicsAsset ? PhysicsAsset->SkeletalBodySetups.Num() : 0;
			Result[++Count] = Entry;
		}
	}
	return Result;
}

} // namespace NSAIInterchange

#endif
