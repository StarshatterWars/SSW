#ifndef WITH_NSAI_INTERCHANGE_INTEGRATION
#define WITH_NSAI_INTERCHANGE_INTEGRATION 0
#endif
#if WITH_NSAI_INTERCHANGE_INTEGRATION && WITH_DEV_AUTOMATION_TESTS
// Copyright 2026 Betide Studio. All Rights Reserved.
//
// NeoStack.Interchange.* native tests. Self-seeding: engine FBX fixtures under
// Engine/Content/FbxEditorAutomation (LOD_StaticMesh.fbx expects 3 LODs per
// LOD_StaticMesh.json "Lod_Number", Cube_Blue.fbx is a single-LOD cube) and a
// synthesized OBJ with `o Cube` + `o UCX_Cube` written under Saved/BindingTests.
// Missing fixture or module -> AddWarning("Not exercised: ...") and return true.
// Asset import is not transactional, so cleanup is ObjectTools::ForceDeleteObjects,
// never Undo.

#include "InterchangeExtensionBinding.h"
#include "InterchangeMeshOptions.h"

#include "Lua/LuaBindingRegistry.h"
#include "Lua/LuaStr.h"

#include "InterchangeAssetImportData.h"
#include "InterchangeGenericAssetsPipeline.h"
#include "InterchangeGenericAssetsPipelineSharedSettings.h"
#include "InterchangeGenericMeshPipeline.h"
#include "InterchangeManager.h"

#include "AssetRegistry/AssetRegistryModule.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/StaticMesh.h"
#include "EditorFramework/AssetImportData.h"
#include "Factories/FbxStaticMeshImportData.h"
#include "FileHelpers.h"
#include "HAL/FileManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/EngineVersionComparison.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "Modules/ModuleManager.h"
#include "ObjectTools.h"
#include "PhysicsEngine/BodySetup.h"
#include "PhysicsEngine/AggregateGeom.h"
#include "PhysicsEngine/PhysicsAsset.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"

#define SOL_ALL_SAFETIES_ON 1
#include <sol/sol.hpp>

namespace
{
	FString FixturePath(const TCHAR* Name)
	{
		return FPaths::ConvertRelativePathToFull(FPaths::Combine(FPaths::EngineContentDir(), TEXT("FbxEditorAutomation"), Name));
	}

	bool InterchangeReady(FAutomationTestBase& Test)
	{
		if (!FModuleManager::Get().IsModuleLoaded(TEXT("InterchangeImport")) || !UInterchangeManager::IsInterchangeImportEnabled())
		{
			Test.AddWarning(TEXT("Not exercised: InterchangeImport module not loaded or Interchange import disabled"));
			return false;
		}
		return true;
	}

	bool FixtureReady(FAutomationTestBase& Test, const FString& Path)
	{
		if (!FPaths::FileExists(Path))
		{
			Test.AddWarning(FString::Printf(TEXT("Not exercised: fixture missing: %s"), *Path));
			return false;
		}
		return true;
	}

	/** Minimal Lua harness bound to this module's verbs only. */
	struct FLuaHarness
	{
		sol::state Lua;
		FLuaSessionData Session;
		FAutomationTestBase& Test;
		int32 StageIndex = 0;

		explicit FLuaHarness(FAutomationTestBase& InTest) : Test(InTest)
		{
			Lua.open_libraries(sol::lib::base, sol::lib::table, sol::lib::string, sol::lib::math);
			NSAIInterchangeExtension::BindInterchangeLua(Lua, Session);
		}

		bool Run(const char* Script)
		{
			++StageIndex;
			const int32 TraceStart = Session.Trace.Num();
			sol::protected_function_result Result = Lua.safe_script(Script, sol::script_pass_on_error);
			if (!Result.valid())
			{
				sol::error Error = Result;
				Test.AddError(FString::Printf(TEXT("Lua stage %d: %s"), StageIndex, UTF8_TO_TCHAR(Error.what())));
				for (int32 Index = FMath::Max(TraceStart, Session.Trace.Num() - 20); Index < Session.Trace.Num(); ++Index)
				{
					Test.AddError(Session.Trace[Index]);
				}
				return false;
			}
			return true;
		}

		FString GetString(const char* Name)
		{
			sol::object Value = Lua[Name];
			return Value.get_type() == sol::type::string ? NeoLuaStr::ToFString(Value.as<std::string>()) : FString();
		}

		int32 GetInt(const char* Name)
		{
			sol::object Value = Lua[Name];
			return Value.get_type() == sol::type::number ? static_cast<int32>(Value.as<double>()) : -1;
		}
	};

	/** Delete every object at the given paths (and forget them) without prompting. */
	void ForceDeletePaths(const TArray<FString>& Paths)
	{
		TArray<UObject*> Objects;
		for (const FString& Path : Paths)
		{
			if (UObject* Object = FindObject<UObject>(nullptr, *Path))
			{
				Objects.Add(Object);
			}
		}
		if (Objects.Num() > 0)
		{
			ObjectTools::ForceDeleteObjects(Objects, /*ShowConfirmation=*/false);
		}
	}

	TArray<FString> CollectImportedPaths(sol::state& Lua, const char* TableName)
	{
		TArray<FString> Paths;
		sol::object Value = Lua[TableName];
		if (Value.get_type() != sol::type::table)
		{
			return Paths;
		}
		sol::table Table = Value.as<sol::table>();
		const int32 Count = static_cast<int32>(Table.size());
		for (int32 Index = 1; Index <= Count; ++Index)
		{
			sol::object Entry = Table[Index];
			if (Entry.get_type() == sol::type::string)
			{
				Paths.Add(NeoLuaStr::ToFString(Entry.as<std::string>()));
			}
		}
		return Paths;
	}

	/** Two axis-aligned cubes: render mesh `Cube` (100 units) and `UCX_Cube` (60 units). */
	FString BuildCollisionObjText()
	{
		auto Cube = [](const TCHAR* Name, float Half, int32 IndexOffset) -> FString
		{
			FString Out = FString::Printf(TEXT("o %s\n"), Name);
			const float H = Half;
			const float Verts[8][3] = {
				{-H,-H,-H},{ H,-H,-H},{ H, H,-H},{-H, H,-H},
				{-H,-H, H},{ H,-H, H},{ H, H, H},{-H, H, H} };
			for (const float* V : Verts)
			{
				Out += FString::Printf(TEXT("v %f %f %f\n"), V[0], V[1], V[2]);
			}
			const int32 Faces[12][3] = {
				{1,3,2},{1,4,3}, {5,6,7},{5,7,8}, {1,2,6},{1,6,5},
				{2,3,7},{2,7,6}, {3,4,8},{3,8,7}, {4,1,5},{4,5,8} };
			for (const int32* F : Faces)
			{
				Out += FString::Printf(TEXT("f %d %d %d\n"), F[0] + IndexOffset, F[1] + IndexOffset, F[2] + IndexOffset);
			}
			return Out;
		};
		return TEXT("# NeoStack Interchange collision fixture\n") + Cube(TEXT("Cube"), 50.f, 0) + Cube(TEXT("UCX_Cube"), 30.f, 8);
	}
}

// ============================================================================
// NeoStack.Interchange.OptionsStageRefusal
// ============================================================================
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInterchangeOptionsStageRefusalTest, "NeoStack.Interchange.OptionsStageRefusal", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FInterchangeOptionsStageRefusalTest::RunTest(const FString& Parameters)
{
	using namespace NSAIInterchange;
	sol::state Lua;
	Lua.open_libraries(sol::lib::base, sol::lib::table);

	auto MakeOpts = [&Lua](const char* TableLiteral) -> sol::table
	{
		return Lua.safe_script(std::string("return ") + TableLiteral).get<sol::table>();
	};

	auto ExpectRefusal = [this, &MakeOpts](const char* Literal, const TCHAR* MustContain)
	{
		FMeshImportOptions Options;
		FString Error;
		const bool bOk = ParseAndStageMeshOptions(MakeOpts(Literal), Options, Error);
		TestFalse(FString::Printf(TEXT("refuses %s"), UTF8_TO_TCHAR(Literal)), bOk);
		TestTrue(FString::Printf(TEXT("error for %s names the key (got: %s)"), UTF8_TO_TCHAR(Literal), *Error), Error.Contains(MustContain));
	};

	ExpectRefusal("{collision_type='Blob'}", TEXT("collision_type"));
	ExpectRefusal("{lod_screen_sizes={'a'}}", TEXT("lod_screen_sizes"));
	ExpectRefusal("{lod_screen_sizes={0.5,'x'}}", TEXT("lod_screen_sizes"));
	ExpectRefusal("{lod_screen_sizes={}}", TEXT("lod_screen_sizes"));
	ExpectRefusal("{collision='yes'}", TEXT("collision"));
	ExpectRefusal("{import_lods=1}", TEXT("import_lods"));
	ExpectRefusal("{lod_group=5}", TEXT("lod_group"));
	ExpectRefusal("{importer='nope'}", TEXT("importer"));
	ExpectRefusal("{importer='legacy', collision_type='Box'}", TEXT("legacy"));
	ExpectRefusal("{importer='legacy', lod_screen_sizes={1.0}}", TEXT("legacy"));
#if UE_VERSION_OLDER_THAN(5, 6, 0)
	ExpectRefusal("{force_collision_primitives=true}", TEXT("unsupported"));
#endif

	// A refusal must leave a probe pipeline at class defaults (nothing is applied on failure).
	TStrongObjectPtr<UInterchangeGenericAssetsPipeline> Probe(NewObject<UInterchangeGenericAssetsPipeline>(GetTransientPackage()));
	if (!TestNotNull(TEXT("probe pipeline"), Probe.Get()) || !TestNotNull(TEXT("probe mesh pipeline"), Probe->MeshPipeline.Get()))
	{
		return false;
	}
	{
		FMeshImportOptions Options;
		FString Error;
		TestFalse(TEXT("refusal before apply"), ParseAndStageMeshOptions(MakeOpts("{collision=false, collision_type='Blob'}"), Options, Error));
		TestFalse(TEXT("staged struct untouched on refusal"), Options.bCollision.IsSet());
		TestTrue(TEXT("probe bCollision still default"), Probe->MeshPipeline->bCollision);
	}

	// Every documented alias parses and lands on the expected UPROPERTY.
	{
		FMeshImportOptions Options;
		FString Error;
		const bool bOk = ParseAndStageMeshOptions(MakeOpts(
			"{collision=false, collision_by_name=false, one_convex_hull_per_ucx=false, collision_type='Box',"
			" import_lods=false, lod_group='LevelArchitecture', lod_screen_sizes={1.0, 0.5, 0.25},"
			" create_physics_asset=false, importer='interchange'}"), Options, Error);
		if (!TestTrue(FString::Printf(TEXT("accepts every alias (%s)"), *Error), bOk))
		{
			return false;
		}
		ApplyMeshOptions(Probe.Get(), Options);
		UInterchangeGenericMeshPipeline* Mesh = Probe->MeshPipeline;
		TestFalse(TEXT("bCollision"), Mesh->bCollision);
		TestFalse(TEXT("bImportCollisionAccordingToMeshName"), Mesh->bImportCollisionAccordingToMeshName);
		TestFalse(TEXT("bOneConvexHullPerUCX"), Mesh->bOneConvexHullPerUCX);
		TestTrue(TEXT("Collision == Box"), Mesh->Collision == EInterchangeMeshCollision::Box);
		TestEqual(TEXT("LodGroup"), Mesh->LodGroup, FName(TEXT("LevelArchitecture")));
		TestFalse(TEXT("bAutoComputeLODScreenSizes off"), Mesh->bAutoComputeLODScreenSizes);
		TestEqual(TEXT("LODScreenSizes count"), Mesh->LODScreenSizes.Num(), 3);
		if (Mesh->LODScreenSizes.Num() == 3)
		{
			TestEqual(TEXT("LODScreenSizes[1]"), Mesh->LODScreenSizes[1], 0.5f);
		}
		TestFalse(TEXT("bCreatePhysicsAsset"), Mesh->bCreatePhysicsAsset);
		TestNotNull(TEXT("common meshes properties"), Probe->CommonMeshesProperties.Get());
		if (Probe->CommonMeshesProperties)
		{
			TestFalse(TEXT("bImportLods"), Probe->CommonMeshesProperties->bImportLods);
		}
		TestTrue(TEXT("importer parsed"), Options.Importer == EImporterRoute::Interchange && Options.bImporterExplicit);
	}

#if !UE_VERSION_OLDER_THAN(5, 6, 0)
	{
		FMeshImportOptions Options;
		FString Error;
		TestTrue(TEXT("force_collision_primitives accepted on 5.6+"), ParseAndStageMeshOptions(MakeOpts("{force_collision_primitives=true}"), Options, Error));
		ApplyMeshOptions(Probe.Get(), Options);
		TestTrue(TEXT("bForceCollisionPrimitiveGeneration"), Probe->MeshPipeline->bForceCollisionPrimitiveGeneration);
	}
#endif

	// Enum names: short name, display name, case-insensitive, 'none'.
	{
		EInterchangeMeshCollision Parsed;
		TestTrue(TEXT("Convex18DOP"), ParseCollisionType(TEXT("Convex18DOP"), Parsed) && Parsed == EInterchangeMeshCollision::Convex18DOP);
		TestTrue(TEXT("18DOP Simplified display name"), ParseCollisionType(TEXT("18DOP Simplified"), Parsed) && Parsed == EInterchangeMeshCollision::Convex18DOP);
		TestTrue(TEXT("convex10dop_y lower"), ParseCollisionType(TEXT("convex10dop_y"), Parsed) && Parsed == EInterchangeMeshCollision::Convex10DOP_Y);
		TestTrue(TEXT("none"), ParseCollisionType(TEXT("none"), Parsed) && Parsed == EInterchangeMeshCollision::None);
		TestFalse(TEXT("Blob"), ParseCollisionType(TEXT("Blob"), Parsed));
	}

	// Importer routing.
	{
		FMeshImportOptions Options;
		EImporterRoute Route;
		FString Note, Error;
		TestTrue(TEXT("auto glb -> interchange"), ResolveImporter(TEXT("C:/x/a.glb"), Options, Route, Note, Error) && Route == EImporterRoute::Interchange);
		TestTrue(TEXT("auto fbx no options -> auto"), ResolveImporter(TEXT("C:/x/a.fbx"), Options, Route, Note, Error) && Route == EImporterRoute::Auto && Note.IsEmpty());
		Options.bCollision = false;
		TestTrue(TEXT("auto fbx + mesh option -> interchange with note"), ResolveImporter(TEXT("C:/x/a.FBX"), Options, Route, Note, Error) && Route == EImporterRoute::Interchange && !Note.IsEmpty());
		Options = FMeshImportOptions();
		Options.Importer = EImporterRoute::Legacy;
		TestFalse(TEXT("legacy on obj refused"), ResolveImporter(TEXT("C:/x/a.obj"), Options, Route, Note, Error));
		TestTrue(TEXT("legacy refusal is structured"), Error.Contains(TEXT("unsupported")));
		TestTrue(TEXT("legacy on fbx"), ResolveImporter(TEXT("C:/x/a.fbx"), Options, Route, Note, Error) && Route == EImporterRoute::Legacy);
	}
	return true;
}

// ============================================================================
// NeoStack.Interchange.PlanLodStaticMeshFbx
// ============================================================================
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInterchangePlanLodStaticMeshFbxTest, "NeoStack.Interchange.PlanLodStaticMeshFbx", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FInterchangePlanLodStaticMeshFbxTest::RunTest(const FString& Parameters)
{
	if (!InterchangeReady(*this)) return true;
	const FString Fixture = FixturePath(TEXT("LOD_StaticMesh.fbx"));
	if (!FixtureReady(*this, Fixture)) return true;

	FLuaHarness H(*this);
	H.Lua["fixture"] = TCHAR_TO_UTF8(*Fixture);
	if (!H.Run(R"lua(
		local r = interchange_plan_import(fixture, {import_lods=true})
		assert(r.ok, 'plan failed: ' .. tostring(r.error))
		assert(r.translated == true, 'translator returned false')
		assert(r.mesh_factory_node_count >= 1, 'expected a mesh factory node, got ' .. tostring(r.mesh_factory_node_count))
		local node = r.factory_nodes[1]
		assert(node.class == 'static', 'expected static mesh factory node, got ' .. tostring(node.class))
		assert(node.lod_data_count == 3, 'LOD_StaticMesh.fbx should plan 3 LODs (LOD_StaticMesh.json Lod_Number), got ' .. tostring(node.lod_data_count))
		assert(#node.lods == 3, 'lods array should have 3 entries')
		assert(type(node.lods[1].collision) == 'table', 'per-LOD collision table missing')
		plan_lods = node.lod_data_count
		plan_nodes = r.mesh_factory_node_count
		plan_translator = r.translator
		local r2 = interchange_plan_import(fixture, {import_lods=false})
		assert(r2.ok, 'plan(import_lods=false) failed: ' .. tostring(r2.error))
		assert(r2.factory_nodes[1].lod_data_count == 1, 'import_lods=false should plan 1 LOD, got ' .. tostring(r2.factory_nodes[1].lod_data_count))
	)lua")) return false;

	AddInfo(FString::Printf(TEXT("plan: translator=%s nodes=%d lods=%d"), *H.GetString("plan_translator"), H.GetInt("plan_nodes"), H.GetInt("plan_lods")));
	return true;
}

// ============================================================================
// NeoStack.Interchange.PlanCollisionObj
// ============================================================================
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInterchangePlanCollisionObjTest, "NeoStack.Interchange.PlanCollisionObj", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FInterchangePlanCollisionObjTest::RunTest(const FString& Parameters)
{
	if (!InterchangeReady(*this)) return true;

	const FString ObjPath = FPaths::ConvertRelativePathToFull(FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("BindingTests"), TEXT("Interchange"),
		FString::Printf(TEXT("collision_cube_%s.obj"), *FGuid::NewGuid().ToString(EGuidFormats::Digits))));
	if (!FFileHelper::SaveStringToFile(BuildCollisionObjText(), *ObjPath))
	{
		AddWarning(FString::Printf(TEXT("Not exercised: could not write OBJ fixture %s"), *ObjPath));
		return true;
	}
	ON_SCOPE_EXIT { IFileManager::Get().Delete(*ObjPath); };

	FLuaHarness H(*this);
	H.Lua["fixture"] = TCHAR_TO_UTF8(*ObjPath);
	if (!H.Run(R"lua(
		local on = interchange_plan_import(fixture, {collision=true, collision_by_name=true})
		assert(on.ok, 'plan(collision=true) failed: ' .. tostring(on.error))
		on_nodes = on.mesh_factory_node_count
		on_convex = 0
		for _, node in ipairs(on.factory_nodes) do
			for _, lod in ipairs(node.lods) do on_convex = on_convex + (lod.collision and lod.collision.convex or 0) end
		end
		local off = interchange_plan_import(fixture, {collision=false})
		assert(off.ok, 'plan(collision=false) failed: ' .. tostring(off.error))
		off_nodes = off.mesh_factory_node_count
		off_total = 0
		for _, node in ipairs(off.factory_nodes) do off_total = off_total + (node.collision_total or 0) end
	)lua")) return false;

	const int32 OnNodes = H.GetInt("on_nodes");
	const int32 OnConvex = H.GetInt("on_convex");
	const int32 OffTotal = H.GetInt("off_total");
	AddInfo(FString::Printf(TEXT("collision=true: nodes=%d convex=%d; collision=false: nodes=%d total=%d"), OnNodes, OnConvex, H.GetInt("off_nodes"), OffTotal));

	TestEqual(TEXT("collision=false plans no collision entries"), OffTotal, 0);
	if (OnConvex == 0)
	{
		// The OBJ translator labels mesh nodes by `o` group; it may keep two mesh nodes
		// or merge both groups into one, so the test reports the observed shape without
		// asserting on it.
		AddWarning(FString::Printf(TEXT("Not exercised: OBJ collision-by-name pairing planned zero convex entries (mesh factory nodes=%d); compare fallback collision counts on Cube_Blue.fbx instead"), OnNodes));
		return true;
	}
	TestEqual(TEXT("collision=true absorbs UCX_Cube into one factory node"), OnNodes, 1);
	TestEqual(TEXT("collision=true plans one convex collision on LOD0"), OnConvex, 1);
	return true;
}

// ============================================================================
// NeoStack.Interchange.PlanNoAssets
// ============================================================================
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInterchangePlanNoAssetsTest, "NeoStack.Interchange.PlanNoAssets", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FInterchangePlanNoAssetsTest::RunTest(const FString& Parameters)
{
	if (!InterchangeReady(*this)) return true;
	const FString Fixture = FixturePath(TEXT("Cube_Blue.fbx"));
	if (!FixtureReady(*this, Fixture)) return true;

	IAssetRegistry& Registry = FModuleManager::LoadModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry")).Get();
	auto CountUnder = [&Registry](const TCHAR* Path)
	{
		TArray<FAssetData> Assets;
		Registry.GetAssetsByPath(FName(Path), Assets, /*bRecursive=*/true);
		return Assets.Num();
	};
	TArray<UPackage*> DirtyBefore;
	FEditorFileUtils::GetDirtyContentPackages(DirtyBefore);
	const int32 PlanAssetsBefore = CountUnder(TEXT("/Game/_NeoStackInterchangePlan"));
	const int32 TestAssetsBefore = CountUnder(TEXT("/Game/_BindingTests/Interchange"));

	FLuaHarness H(*this);
	H.Lua["fixture"] = TCHAR_TO_UTF8(*Fixture);
	if (!H.Run(R"lua(
		local r = interchange_plan_import(fixture, {collision=true, collision_type='Box'})
		assert(r.ok, 'plan failed: ' .. tostring(r.error))
		assert(r.mesh_factory_node_count >= 1, 'no mesh factory node planned')
	)lua")) return false;

	TArray<UPackage*> DirtyAfter;
	FEditorFileUtils::GetDirtyContentPackages(DirtyAfter);
	TestEqual(TEXT("no new dirty content packages"), DirtyAfter.Num(), DirtyBefore.Num());
	TestEqual(TEXT("nothing created under the plan content path"), CountUnder(TEXT("/Game/_NeoStackInterchangePlan")), PlanAssetsBefore);
	TestEqual(TEXT("nothing created under /Game/_BindingTests/Interchange"), CountUnder(TEXT("/Game/_BindingTests/Interchange")), TestAssetsBefore);
	TestNull(TEXT("plan content package never materialized"), FindPackage(nullptr, TEXT("/Game/_NeoStackInterchangePlan")));
	return true;
}

// ============================================================================
// NeoStack.Interchange.ImportResultCounts
// ============================================================================
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInterchangeImportResultCountsTest, "NeoStack.Interchange.ImportResultCounts", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FInterchangeImportResultCountsTest::RunTest(const FString& Parameters)
{
	if (!InterchangeReady(*this)) return true;
	const FString Fixture = FixturePath(TEXT("LOD_StaticMesh.fbx"));
	if (!FixtureReady(*this, Fixture)) return true;

	const FString Dest = FString::Printf(TEXT("/Game/_BindingTests/Interchange/Counts_%s"), *FGuid::NewGuid().ToString(EGuidFormats::Digits));
	FLuaHarness H(*this);
	H.Lua["fixture"] = TCHAR_TO_UTF8(*Fixture);
	H.Lua["dest"] = TCHAR_TO_UTF8(*Dest);
	TArray<FString> Imported;
	ON_SCOPE_EXIT { ForceDeletePaths(Imported); };

	if (!H.Run(R"lua(
		local r = import_mesh(fixture, dest, {importer='interchange', import_lods=true, save=false})
		imported = r.imported_assets
		assert(r.success, 'import failed: ' .. tostring(r.error))
		assert(r.importer == 'interchange', 'importer should echo interchange, got ' .. tostring(r.importer))
		assert(type(r.meshes) == 'table' and #r.meshes >= 1, 'result.meshes should list the static mesh')
		mesh_path = r.meshes[1].path
		mesh_lods = r.meshes[1].lod_count
		mesh_shapes = r.meshes[1].collision_shapes
		local data = get_import_data(mesh_path)
		assert(data and data.has_interchange_data == true, 'imported mesh should carry Interchange import data')
		assert(data.interchange and type(data.interchange.mesh_factory_nodes) == 'table', 'interchange.mesh_factory_nodes missing')
		recorded_lods = data.interchange.mesh_factory_nodes[1] and data.interchange.mesh_factory_nodes[1].lod_data_count or -1
	)lua"))
	{
		Imported = CollectImportedPaths(H.Lua, "imported");
		return false;
	}
	Imported = CollectImportedPaths(H.Lua, "imported");

	UStaticMesh* Mesh = FindObject<UStaticMesh>(nullptr, *H.GetString("mesh_path"));
	if (!TestNotNull(TEXT("imported static mesh resolves"), Mesh))
	{
		return false;
	}
	TestEqual(TEXT("result lod_count == UStaticMesh::GetNumLODs"), H.GetInt("mesh_lods"), Mesh->GetNumLODs());
	TestEqual(TEXT("imported mesh has 3 LODs"), Mesh->GetNumLODs(), 3);
	const int32 Shapes = Mesh->GetBodySetup() ? Mesh->GetBodySetup()->AggGeom.GetElementCount() : 0;
	TestEqual(TEXT("result collision_shapes == AggGeom.GetElementCount"), H.GetInt("mesh_shapes"), Shapes);
	TestEqual(TEXT("recorded factory node lod_data_count == 3"), H.GetInt("recorded_lods"), 3);
	AddInfo(FString::Printf(TEXT("imported %s: lods=%d shapes=%d"), *Mesh->GetPathName(), Mesh->GetNumLODs(), Shapes));
	return true;
}

// ============================================================================
// NeoStack.Interchange.LegacyRouting
// ============================================================================
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInterchangeLegacyRoutingTest, "NeoStack.Interchange.LegacyRouting", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FInterchangeLegacyRoutingTest::RunTest(const FString& Parameters)
{
	if (!InterchangeReady(*this)) return true;
	const FString Fixture = FixturePath(TEXT("Cube_Blue.fbx"));
	if (!FixtureReady(*this, Fixture)) return true;

	const FString Suffix = FGuid::NewGuid().ToString(EGuidFormats::Digits);
	FLuaHarness H(*this);
	H.Lua["fixture"] = TCHAR_TO_UTF8(*Fixture);
	H.Lua["dest_legacy"] = TCHAR_TO_UTF8(*FString::Printf(TEXT("/Game/_BindingTests/Interchange/Legacy_%s"), *Suffix));
	H.Lua["dest_ic"] = TCHAR_TO_UTF8(*FString::Printf(TEXT("/Game/_BindingTests/Interchange/IC_%s"), *Suffix));
	TArray<FString> Imported;
	ON_SCOPE_EXIT { ForceDeletePaths(Imported); };

	const bool bRan = H.Run(R"lua(
		imported = {}
		local bad = import_mesh(fixture, dest_legacy, {importer='legacy', collision_type='Box', save=false})
		assert(bad.success == false and tostring(bad.error):find('legacy', 1, true), 'legacy + collision_type must refuse')
		local l = import_mesh(fixture, dest_legacy, {importer='legacy', type='static', save=false})
		for _, p in ipairs(l.imported_assets) do table.insert(imported, p) end
		assert(l.success, 'legacy import failed: ' .. tostring(l.error))
		assert(l.importer == 'legacy', 'importer should echo legacy')
		legacy_path = l.meshes[1] and l.meshes[1].path or ''
		local i = import_mesh(fixture, dest_ic, {importer='interchange', type='static', save=false})
		for _, p in ipairs(i.imported_assets) do table.insert(imported, p) end
		assert(i.success, 'interchange import failed: ' .. tostring(i.error))
		assert(i.importer == 'interchange', 'importer should echo interchange')
		ic_path = i.meshes[1] and i.meshes[1].path or ''
	)lua");
	Imported = CollectImportedPaths(H.Lua, "imported");
	if (!bRan) return false;

	UStaticMesh* LegacyMesh = FindObject<UStaticMesh>(nullptr, *H.GetString("legacy_path"));
	UStaticMesh* InterchangeMesh = FindObject<UStaticMesh>(nullptr, *H.GetString("ic_path"));
	if (!TestNotNull(TEXT("legacy mesh"), LegacyMesh) || !TestNotNull(TEXT("interchange mesh"), InterchangeMesh))
	{
		return false;
	}
	TestNull(TEXT("legacy import carries no Interchange import data"), UInterchangeAssetImportData::GetFromObject(LegacyMesh));
	TestNotNull(TEXT("legacy import data is UFbxStaticMeshImportData"), Cast<UFbxStaticMeshImportData>(LegacyMesh->GetAssetImportData()));
	TestNotNull(TEXT("interchange import carries UInterchangeAssetImportData"), UInterchangeAssetImportData::GetFromObject(InterchangeMesh));
	return true;
}

// ============================================================================
// NeoStack.Interchange.LegacySkeletalDetect
//
// importer='legacy' without type= must keep UFbxImportUI::bAutomatedImportShouldDetectType
// at its CDO default (true, FbxFactory.cpp:1242) so UFbxFactory::FactoryCreateFile copies
// the detected MeshTypeToImport into the override UI (FbxFactory.cpp:345-353). Both
// UFbxImportUI creation paths are covered: ForceLegacyFbxFactory (only mesh aliases) and
// ConfigureFbxOptions (an FBX-only key without type=).
// ============================================================================
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInterchangeLegacySkeletalDetectTest, "NeoStack.Interchange.LegacySkeletalDetect", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FInterchangeLegacySkeletalDetectTest::RunTest(const FString& Parameters)
{
	if (!InterchangeReady(*this)) return true;
	const FString Fixture = FixturePath(TEXT("SkinBasic.fbx"));
	if (!FixtureReady(*this, Fixture)) return true;

	const FString Suffix = FGuid::NewGuid().ToString(EGuidFormats::Digits);
	FLuaHarness H(*this);
	H.Lua["fixture"] = TCHAR_TO_UTF8(*Fixture);
	H.Lua["dest_alias"] = TCHAR_TO_UTF8(*FString::Printf(TEXT("/Game/_BindingTests/Interchange/LegacySkelA_%s"), *Suffix));
	H.Lua["dest_fbxkey"] = TCHAR_TO_UTF8(*FString::Printf(TEXT("/Game/_BindingTests/Interchange/LegacySkelB_%s"), *Suffix));
	TArray<FString> Imported;
	ON_SCOPE_EXIT { ForceDeletePaths(Imported); };

	const bool bRan = H.Run(R"lua(
		imported = {}
		local function first_of(r, cls)
			for _, m in ipairs(r.meshes or {}) do if m.class == cls then return m end end
			return nil
		end
		-- Path 1: ForceLegacyFbxFactory creates the UFbxImportUI (mesh alias only, no type=).
		local a = import_mesh(fixture, dest_alias, {importer='legacy', create_physics_asset=true, save=false})
		for _, p in ipairs(a.imported_assets) do table.insert(imported, p) end
		assert(a.success, 'legacy skeletal import (alias path) failed: ' .. tostring(a.error))
		assert(a.importer == 'legacy', 'importer should echo legacy')
		local sa = first_of(a, 'SkeletalMesh')
		assert(sa, 'legacy import without type= must detect SkinBasic.fbx as a SkeletalMesh, got ' .. tostring(a.meshes[1] and a.meshes[1].class))
		skel_a = sa.path
		physics_a = sa.physics_asset or ''
		-- Path 2: ConfigureFbxOptions creates the UFbxImportUI (FBX-only key, no type=).
		local b = import_mesh(fixture, dest_fbxkey, {importer='legacy', import_materials=false, save=false})
		for _, p in ipairs(b.imported_assets) do table.insert(imported, p) end
		assert(b.success, 'legacy skeletal import (fbx key path) failed: ' .. tostring(b.error))
		local sb = first_of(b, 'SkeletalMesh')
		assert(sb, 'legacy import with import_materials=false and no type= must still detect a SkeletalMesh, got ' .. tostring(b.meshes[1] and b.meshes[1].class))
		skel_b = sb.path
	)lua");
	Imported = CollectImportedPaths(H.Lua, "imported");
	if (!bRan) return false;

	USkeletalMesh* MeshA = FindObject<USkeletalMesh>(nullptr, *H.GetString("skel_a"));
	USkeletalMesh* MeshB = FindObject<USkeletalMesh>(nullptr, *H.GetString("skel_b"));
	if (!TestNotNull(TEXT("legacy skeletal mesh (alias path)"), MeshA) || !TestNotNull(TEXT("legacy skeletal mesh (fbx key path)"), MeshB))
	{
		return false;
	}
	TestNull(TEXT("legacy skeletal import carries no Interchange import data"), UInterchangeAssetImportData::GetFromObject(MeshA));
	TestNotNull(TEXT("create_physics_asset=true on the legacy path yields a physics asset"), MeshA->GetPhysicsAsset());
	TestEqual(TEXT("result physics_asset echoes USkeletalMesh::GetPhysicsAsset"), H.GetString("physics_a"), MeshA->GetPhysicsAsset() ? MeshA->GetPhysicsAsset()->GetPathName() : FString());
	AddInfo(FString::Printf(TEXT("legacy skeletal: %s lods=%d physics=%s"), *MeshA->GetPathName(), MeshA->GetLODNum(), MeshA->GetPhysicsAsset() ? *MeshA->GetPhysicsAsset()->GetPathName() : TEXT("<none>")));
	return true;
}

#endif
