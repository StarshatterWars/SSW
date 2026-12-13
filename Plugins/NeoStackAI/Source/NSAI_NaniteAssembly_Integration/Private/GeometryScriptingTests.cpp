// Copyright 2026 Betide Studio. All Rights Reserved.
//
// Native automation tests for the Geometry Scripting integration module.
// Currently: the Nanite Assembly builder, NeoStack.GeometryScripting.NaniteAssembly*.
// Self-seeding: every fixture is an engine BasicShape or an in-memory package under
// /Game/_BindingTests/ that the test deletes on exit. When the NaniteAssemblyEditorUtils
// plugin is compiled in but not enabled, the mutation tests AddWarning("Not exercised") and pass.

#ifndef WITH_NSAI_NANITEASSEMBLY_INTEGRATION
#define WITH_NSAI_NANITEASSEMBLY_INTEGRATION 0
#endif
#ifndef WITH_NSAI_NANITE_ASSEMBLY
#define WITH_NSAI_NANITE_ASSEMBLY 0
#endif

#if WITH_NSAI_NANITEASSEMBLY_INTEGRATION && WITH_DEV_AUTOMATION_TESTS

#include "NaniteAssemblyBinding.h"
#include "Lua/LuaBindingRegistry.h"
#include "Lua/LuaAssetResolver.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "Editor.h"
#include "Engine/StaticMesh.h"
#include "Materials/MaterialInterface.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/WeakObjectPtr.h"
#include "StaticMeshResources.h"
#include "Misc/PackageName.h"
#include <limits>
#define SOL_ALL_SAFETIES_ON 1
#include <sol/sol.hpp>

namespace
{
	// Runs a Lua chunk against a state bound with the NaniteAssembly verbs; reports the
	// Lua error plus the last session trace lines on failure.
	bool RunLua(FAutomationTestBase& Test, sol::state& Lua, FLuaSessionData& Session, const TCHAR* Stage, const char* Code)
	{
		const int32 TraceStart = Session.Trace.Num();
		auto R = Lua.safe_script(Code, sol::script_pass_on_error);
		if (!R.valid())
		{
			sol::error E = R;
			Test.AddError(FString::Printf(TEXT("%s: %s"), Stage, UTF8_TO_TCHAR(E.what())));
			for (int32 I = FMath::Max(TraceStart, Session.Trace.Num() - 20); I < Session.Trace.Num(); ++I)
			{
				Test.AddError(Session.Trace[I]);
			}
			return false;
		}
		return true;
	}
}

#if WITH_NSAI_NANITE_ASSEMBLY

// Fixture helpers and the headers only they need live under the plugin gate so the stub
// configuration has no unreferenced internal-linkage functions (-Wunused-function on clang).
#include "Misc/Guid.h"
#include "ObjectTools.h"
#include "StaticMeshCompiler.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "Editor/TransBuffer.h"
#include "ScopedTransaction.h"
#include "UObject/ObjectSaveContext.h"
#include "HAL/FileManager.h"

namespace
{
	FString UniqueBindingTestPath(const TCHAR* Prefix)
	{
		return FString::Printf(TEXT("/Game/_BindingTests/%s_%s"), Prefix, *FGuid::NewGuid().ToString(EGuidFormats::Digits));
	}

	void DeleteBindingTestMesh(UStaticMesh* Mesh)
	{
		if (!Mesh)
		{
			return;
		}
		TArray<UStaticMesh*> Meshes;
		Meshes.Add(Mesh);
		FStaticMeshCompilingManager::Get().FinishCompilation(TArrayView<UStaticMesh* const>(Meshes));
		TWeakObjectPtr<UPackage> WeakPackage = Mesh->GetOutermost();
		ObjectTools::DeleteSingleObject(Mesh, /*bPerformReferenceCheck=*/false);
		if (UPackage* LivePackage = WeakPackage.Get())
		{
			LivePackage->SetDirtyFlag(false);
		}
	}

	const TCHAR* CubePath = TEXT("/Engine/BasicShapes/Cube");
	const TCHAR* CylinderPath = TEXT("/Engine/BasicShapes/Cylinder");
	const TCHAR* ConePath = TEXT("/Engine/BasicShapes/Cone");
	const TCHAR* BasicShapeMaterialPath = TEXT("/Engine/BasicShapes/BasicShapeMaterial");

	bool BuilderAvailable(FAutomationTestBase& Test)
	{
		const NSAINaniteAssembly::FSupport Support = NSAINaniteAssembly::QuerySupport();
		if (!Support.bAvailable)
		{
			Test.AddWarning(FString::Printf(TEXT("Not exercised: %s"), *Support.Reason));
			return false;
		}
		return true;
	}

	NSAINaniteAssembly::FPartRequest MakePart(const TCHAR* MeshPath, std::initializer_list<FVector> Locations)
	{
		NSAINaniteAssembly::FPartRequest Part;
		Part.MeshPath = MeshPath;
		for (const FVector& Location : Locations)
		{
			Part.Transforms.Add(FTransform(Location));
		}
		return Part;
	}

	bool EngineShapesPresent(FAutomationTestBase& Test)
	{
		for (const TCHAR* Path : { CubePath, CylinderPath, ConePath })
		{
			if (!NeoLuaAsset::Resolve<UStaticMesh>(Path))
			{
				Test.AddWarning(FString::Printf(TEXT("Not exercised: engine fixture missing: %s"), Path));
				return false;
			}
		}
		return true;
	}
}

// ----------------------------------------------------------------------------
// Build: 3 parts / 4 nodes from engine shapes, asset registry + render data checks.
// ----------------------------------------------------------------------------
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNaniteAssemblyBuildTest, "NeoStack.GeometryScripting.NaniteAssemblyBuild",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNaniteAssemblyBuildTest::RunTest(const FString& Parameters)
{
	if (!BuilderAvailable(*this) || !EngineShapesPresent(*this))
	{
		return true;
	}
	if (!GEditor)
	{
		AddError(TEXT("Requires GEditor"));
		return false;
	}

	NSAINaniteAssembly::FBuildRequest Request;
	Request.OutputPath = UniqueBindingTestPath(TEXT("NA_Native"));
	Request.Parts.Add(MakePart(CubePath, { FVector(0, 0, 0), FVector(200, 0, 0) }));
	Request.Parts.Add(MakePart(CylinderPath, { FVector(0, 200, 0) }));
	Request.Parts.Add(MakePart(ConePath, { FVector(0, 0, 200) }));
	Request.Parts[2].Merge = ENaniteAssemblyPartMaterialMerge::MergeIdenticalSlotNames;

	FLuaSessionData Session;
	NSAINaniteAssembly::FBuildResult Built;
	FString Error;
	if (!TestTrue(TEXT("native build succeeds"), NSAINaniteAssembly::Build(Request, Session, Built, Error)))
	{
		AddError(Error);
		return false;
	}
	TStrongObjectPtr<UStaticMesh> Keep(Built.Mesh);
	ON_SCOPE_EXIT
	{
		UStaticMesh* Mesh = Keep.Get();
		Keep.Reset();
		DeleteBindingTestMesh(Mesh);
	};

	if (!TestNotNull(TEXT("result mesh"), Built.Mesh))
	{
		return false;
	}
	TestTrue(TEXT("new asset created"), Built.bCreated);
	TestFalse(TEXT("not an overwrite"), Built.bOverwritten);
	TestTrue(TEXT("verb owned the transaction"), Built.bOwnedTransaction);
	TestEqual(TEXT("object path reported"), Built.ObjectPath, Built.Mesh->GetPathName());
	TestTrue(TEXT("mesh is RF_Transactional"), Built.Mesh->HasAnyFlags(RF_Transactional));
	TestTrue(TEXT("mesh is RF_Public|RF_Standalone"), Built.Mesh->HasAllFlags(RF_Public | RF_Standalone));

	const FMeshNaniteSettings& NS = Built.Mesh->GetNaniteSettings();
	TestTrue(TEXT("Nanite settings enabled"), static_cast<bool>(NS.bEnabled));
	TestTrue(TEXT("IsNaniteEnabled"), Built.Mesh->IsNaniteEnabled());
	TestTrue(TEXT("IsNaniteAssembly"), Built.Mesh->IsNaniteAssembly());
	TestEqual(TEXT("three parts"), NS.NaniteAssemblyData.Parts.Num(), 3);
	TestEqual(TEXT("four nodes"), NS.NaniteAssemblyData.Nodes.Num(), 4);
	if (NS.NaniteAssemblyData.Parts.Num() == 3)
	{
		TestEqual(TEXT("part 0 is the cube"), NS.NaniteAssemblyData.Parts[0].MeshObjectPath.ToString(), FString(CubePath) + TEXT(".Cube"));
		TestEqual(TEXT("part 2 is the cone"), NS.NaniteAssemblyData.Parts[2].MeshObjectPath.ToString(), FString(ConePath) + TEXT(".Cone"));
	}
	if (NS.NaniteAssemblyData.Nodes.Num() == 4)
	{
		TestEqual(TEXT("node 1 references part 0"), NS.NaniteAssemblyData.Nodes[1].PartIndex, 0);
		TestTrue(TEXT("node 1 keeps its translation"), NS.NaniteAssemblyData.Nodes[1].Transform.GetTranslation().Equals(FVector3f(200, 0, 0), 1e-3f));
		TestEqual(TEXT("node 3 references part 2"), NS.NaniteAssemblyData.Nodes[3].PartIndex, 2);
	}
	TestTrue(TEXT("material slots merged from parts"), Built.Mesh->GetStaticMaterials().Num() >= 1);

	IAssetRegistry* Registry = IAssetRegistry::Get();
	if (TestNotNull(TEXT("asset registry"), Registry))
	{
		TestTrue(TEXT("asset registry knows the new mesh after AssetCreated"),
			Registry->GetAssetByObjectPath(FSoftObjectPath(Built.ObjectPath)).IsValid());
	}

	TestTrue(TEXT("compile finished"), Built.bCompiled);
	TestFalse(TEXT("not compiling after FinishCompilation"), Built.Mesh->IsCompiling());
	TestNotNull(TEXT("render data built"), Built.Mesh->GetRenderData());
	AddInfo(FString::Printf(TEXT("assemblies_supported=%s valid_nanite_data=%s"),
		NSAINaniteAssembly::QuerySupport().bAssembliesSupported ? TEXT("true") : TEXT("false"),
		(Built.Mesh->GetRenderData() && Built.Mesh->GetRenderData()->HasValidNaniteData()) ? TEXT("true") : TEXT("false")));

	// Same output without overwrite is refused and leaves the asset untouched.
	const FNaniteAssemblyData Before = NS.NaniteAssemblyData;
	NSAINaniteAssembly::FBuildRequest Again;
	Again.OutputPath = Request.OutputPath;
	Again.Parts.Add(MakePart(CubePath, { FVector::ZeroVector }));
	NSAINaniteAssembly::FBuildResult AgainResult;
	FString AgainError;
	TestFalse(TEXT("existing output without overwrite refused"), NSAINaniteAssembly::Build(Again, Session, AgainResult, AgainError));
	TestTrue(TEXT("refusal names the overwrite option"), AgainError.Contains(TEXT("overwrite")));
	TestTrue(TEXT("assembly data unchanged by the refusal"), Before == Built.Mesh->GetNaniteSettings().NaniteAssemblyData);

	// overwrite=true rebuilds the parts of the existing mesh (edit path).
	Again.bOverwrite = true;
	if (TestTrue(TEXT("overwrite rebuild succeeds"), NSAINaniteAssembly::Build(Again, Session, AgainResult, AgainError)))
	{
		TestTrue(TEXT("rebuild reports overwritten"), AgainResult.bOverwritten);
		TestTrue(TEXT("rebuild targets the same object"), AgainResult.Mesh == Built.Mesh);
		TestEqual(TEXT("rebuilt to one part"), Built.Mesh->GetNaniteSettings().NaniteAssemblyData.Parts.Num(), 1);
		TestEqual(TEXT("rebuilt to one node"), Built.Mesh->GetNaniteSettings().NaniteAssemblyData.Nodes.Num(), 1);
	}
	else
	{
		AddError(AgainError);
	}
	return true;
}

// ----------------------------------------------------------------------------
// Refusals: every bad input is rejected before any package is created.
// ----------------------------------------------------------------------------
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNaniteAssemblyRefusalsTest, "NeoStack.GeometryScripting.NaniteAssemblyRefusals",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNaniteAssemblyRefusalsTest::RunTest(const FString& Parameters)
{
	if (!EngineShapesPresent(*this))
	{
		return true;
	}
	using namespace NSAINaniteAssembly;

	auto ExpectStageRefusal = [&](const TCHAR* Label, const FBuildRequest& Request, const TCHAR* ExpectedFragment) -> bool
	{
		FStagedBuild Staged;
		FString Error;
		const bool bRefused = !Stage(Request, Staged, Error);
		TestTrue(FString::Printf(TEXT("%s is refused"), Label), bRefused);
		if (bRefused)
		{
			TestTrue(FString::Printf(TEXT("%s error mentions '%s' (got: %s)"), Label, ExpectedFragment, *Error),
				Error.Contains(ExpectedFragment));
		}
		return bRefused;
	};

	const FString Output = UniqueBindingTestPath(TEXT("NA_Refuse"));
	auto BaseRequest = [&]()
	{
		FBuildRequest R;
		R.OutputPath = Output;
		R.Parts.Add(MakePart(CubePath, { FVector::ZeroVector }));
		return R;
	};

	{
		FBuildRequest R;
		R.OutputPath = Output;
		ExpectStageRefusal(TEXT("empty parts"), R, TEXT("no parts"));
	}
	{
		FBuildRequest R = BaseRequest();
		R.Parts[0].Transforms.Empty();
		ExpectStageRefusal(TEXT("zero transforms"), R, TEXT("transforms is empty"));
	}
	{
		FBuildRequest R = BaseRequest();
		R.Parts[0].MeshPath = TEXT("/Engine/BasicShapes/DoesNotExist_NeoStack");
		ExpectStageRefusal(TEXT("missing part mesh"), R, TEXT("not found"));
	}
	{
		FBuildRequest R = BaseRequest();
		R.Parts[0].MeshPath = BasicShapeMaterialPath;
		ExpectStageRefusal(TEXT("material as part"), R, TEXT("not a StaticMesh"));
	}
	{
		FBuildRequest R = BaseRequest();
		R.Parts[0].MaterialOverridePaths.Add(TEXT("/Engine/BasicShapes/NoSuchMaterial_NeoStack"));
		ExpectStageRefusal(TEXT("missing material override"), R, TEXT("material not found"));
	}
	{
		FBuildRequest R = BaseRequest();
		R.OutputPath = TEXT("/Temp/NeoStackNaniteAssembly");
		ExpectStageRefusal(TEXT("transient output root"), R, TEXT("not a valid writable"));
	}
	{
		FBuildRequest R = BaseRequest();
		// /Engine is mounted NotReadOnly (PackageName.cpp:900), so this refusal is the verb's own
		// engine-content check, not IsValidLongPackageName.
		R.OutputPath = TEXT("/Engine/BasicShapes/Cube");
		ExpectStageRefusal(TEXT("engine output root"), R, TEXT("not a valid writable"));
	}
	{
		FBuildRequest R = BaseRequest();
		R.OutputPath = TEXT("/Engine/BasicShapes/NA_NeoStackDoesNotExist");
		ExpectStageRefusal(TEXT("new asset under engine content"), R, TEXT("engine content"));
	}
	{
		FBuildRequest R = BaseRequest();
		R.OutputPath = TEXT("not a package path");
		ExpectStageRefusal(TEXT("malformed output"), R, TEXT("not a valid writable"));
	}
	{
		FBuildRequest R = BaseRequest();
		R.OutputPath = BasicShapeMaterialPath;
		ExpectStageRefusal(TEXT("output is an existing non-mesh"), R, TEXT("not a valid writable"));
	}
	{
		// Transient part meshes cannot be reloaded by UStaticMesh::RecacheNaniteAssemblyReferences.
		// Unique name: a fixed name would make StaticAllocateObject reuse the previous run's instance in place.
		TStrongObjectPtr<UStaticMesh> Transient(NewObject<UStaticMesh>(GetTransientPackage(),
			MakeUniqueObjectName(GetTransientPackage(), UStaticMesh::StaticClass(), TEXT("NeoStackTransientPart"))));
		FBuildRequest R = BaseRequest();
		R.Parts[0].MeshPath = Transient->GetPathName();
		ExpectStageRefusal(TEXT("transient part"), R, TEXT("transient"));
	}
	{
		FBuildRequest R = BaseRequest();
		R.Parts[0].Transforms[0].SetTranslation(FVector(std::numeric_limits<double>::quiet_NaN(), 0, 0));
		ExpectStageRefusal(TEXT("NaN transform"), R, TEXT("NaN"));
	}
	{
		FString Error;
		ENaniteAssemblyPartMaterialMerge Merge;
		TestFalse(TEXT("unknown merge enum refused"), ParseMaterialMerge(TEXT("everything"), Merge, Error));
		TestTrue(TEXT("merge error lists the names"), Error.Contains(TEXT("identical_materials")));
		TestTrue(TEXT("slot_names parses"), ParseMaterialMerge(TEXT("slot_names"), Merge, Error) && Merge == ENaniteAssemblyPartMaterialMerge::MergeIdenticalSlotNames);
		TestTrue(TEXT("material_indices parses"), ParseMaterialMerge(TEXT("material_indices"), Merge, Error) && Merge == ENaniteAssemblyPartMaterialMerge::MergeMaterialIndices);
	}
	TestNull(TEXT("no package created by refusals"), FindPackage(nullptr, *Output));

	// Lua-level parse refusals (type/key validation before Stage), no package created.
	{
		sol::state Lua;
		Lua.open_libraries(sol::lib::base, sol::lib::math, sol::lib::string, sol::lib::table);
		FLuaSessionData Session;
		NSAINaniteAssemblyExtension::BindNaniteAssemblyLua(Lua, Session);
		Lua["output"] = TCHAR_TO_UTF8(*Output);
		Lua["cube"] = TCHAR_TO_UTF8(CubePath);
		const bool bLuaOk = RunLua(*this, Lua, Session, TEXT("lua refusals"), R"lua(
			local function refused(r, fragment)
				assert(type(r) == "table", "result must be a table")
				assert(r.ok == false, "expected ok=false")
				assert(type(r.error) == "string" and r.error:find(fragment, 1, true), "expected error containing '" .. fragment .. "', got: " .. tostring(r.error))
			end
			refused(nanite_assembly_build({ output = output }), "parts")
			refused(nanite_assembly_build({ parts = {}, output = output }), "empty")
			refused(nanite_assembly_build({ parts = { { mesh = cube, transforms = {} } }, output = output }), "transforms")
			refused(nanite_assembly_build({ parts = { { mesh = cube, transforms = { {} } } }, output = output, bogus = 1 }), "unknown key")
			refused(nanite_assembly_build({ parts = { { mesh = cube, transforms = { {} }, colour = 1 } }, output = output }), "unknown key")
			refused(nanite_assembly_build({ parts = { { mesh = cube, transforms = { { position = { x = 1 } } } } }, output = output }), "unknown key")
			refused(nanite_assembly_build({ parts = { { mesh = cube, transforms = { { scale = "big" } } } }, output = output }), "scale")
			refused(nanite_assembly_build({ parts = { { mesh = cube, transforms = { { location = { x = "1" } } } } }, output = output }), "number")
			refused(nanite_assembly_build({ parts = { { mesh = cube, transforms = { {} }, material_merge = "nope" } }, output = output }), "material_merge")
			refused(nanite_assembly_build({ parts = { { mesh = cube, transforms = { {} } } }, output = output, overwrite = "yes" }), "boolean")
			refused(nanite_assembly_build({ parts = { { mesh = cube, transforms = { {} } } } }), "output")
			local info = nanite_assembly_info("/Engine/BasicShapes/NoSuchMesh_NeoStack")
			assert(type(info) == "table" and info.ok == false, "info on a missing mesh must return ok=false")
			local cube_info = nanite_assembly_info(cube)
			assert(cube_info.ok == true and cube_info.is_assembly == false and cube_info.part_count == 0, "engine cube is not an assembly")
		)lua");
		TestTrue(TEXT("lua refusals ran"), bLuaOk);
		TestNull(TEXT("no package created by lua refusals"), FindPackage(nullptr, *Output));
	}

	// Assembly-as-part and target-as-part need a real assembly, so they need the plugin enabled.
	if (!BuilderAvailable(*this) || !GEditor)
	{
		return true;
	}
	{
		FLuaSessionData Session;
		FBuildRequest First = BaseRequest();
		First.OutputPath = UniqueBindingTestPath(TEXT("NA_RefuseSource"));
		FBuildResult Built;
		FString Error;
		if (!TestTrue(TEXT("source assembly builds"), Build(First, Session, Built, Error)))
		{
			AddError(Error);
			return false;
		}
		TStrongObjectPtr<UStaticMesh> Keep(Built.Mesh);
		ON_SCOPE_EXIT
		{
			UStaticMesh* Mesh = Keep.Get();
			Keep.Reset();
			DeleteBindingTestMesh(Mesh);
		};
		const FNaniteAssemblyData Before = Built.Mesh->GetNaniteSettings().NaniteAssemblyData;

		FBuildRequest AssemblyAsPart = BaseRequest();
		AssemblyAsPart.Parts[0].MeshPath = Built.ObjectPath;
		ExpectStageRefusal(TEXT("assembly as part"), AssemblyAsPart, TEXT("itself a Nanite Assembly"));

		FBuildRequest TargetAsPart;
		TargetAsPart.OutputPath = First.OutputPath;
		TargetAsPart.bOverwrite = true;
		TargetAsPart.Parts.Add(MakePart(*Built.ObjectPath, { FVector::ZeroVector }));
		FStagedBuild Staged;
		FString TargetError;
		TestFalse(TEXT("target as its own part refused"), Stage(TargetAsPart, Staged, TargetError));

		FBuildRequest NoOverwrite = BaseRequest();
		NoOverwrite.OutputPath = First.OutputPath;
		ExpectStageRefusal(TEXT("existing output without overwrite"), NoOverwrite, TEXT("overwrite=true"));
		TestTrue(TEXT("existing mesh unchanged by refusals"), Before == Built.Mesh->GetNaniteSettings().NaniteAssemblyData);
	}
	return true;
}

// ----------------------------------------------------------------------------
// Undo/Redo on the edit-existing path (a brand-new package cannot be undone away).
// ----------------------------------------------------------------------------
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNaniteAssemblyUndoTest, "NeoStack.GeometryScripting.NaniteAssemblyUndo",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNaniteAssemblyUndoTest::RunTest(const FString& Parameters)
{
	if (!BuilderAvailable(*this) || !EngineShapesPresent(*this))
	{
		return true;
	}
	if (!GEditor || !GEditor->Trans)
	{
		AddError(TEXT("Requires GEditor with a transaction buffer"));
		return false;
	}
	if (GEditor->IsTransactionActive())
	{
		AddWarning(TEXT("Not exercised: an outer transaction is active"));
		return true;
	}

	const FString PackageName = UniqueBindingTestPath(TEXT("NA_Undo"));
	const FString AssetName = FPackageName::GetLongPackageAssetName(PackageName);
	UPackage* Package = CreatePackage(*PackageName);
	if (!TestNotNull(TEXT("fixture package"), Package))
	{
		return false;
	}
	TStrongObjectPtr<UStaticMesh> Keep(NewObject<UStaticMesh>(Package, *AssetName, RF_Public | RF_Standalone | RF_Transactional));
	ON_SCOPE_EXIT
	{
		UStaticMesh* Mesh = Keep.Get();
		Keep.Reset();
		DeleteBindingTestMesh(Mesh);
	};
	UStaticMesh* Mesh = Keep.Get();
	TestFalse(TEXT("fixture starts without Nanite"), static_cast<bool>(Mesh->GetNaniteSettings().bEnabled));
	TestEqual(TEXT("fixture starts without parts"), Mesh->GetNaniteSettings().NaniteAssemblyData.Parts.Num(), 0);

	NSAINaniteAssembly::FBuildRequest Request;
	Request.OutputPath = PackageName;
	Request.bOverwrite = true;
	Request.Parts.Add(MakePart(CubePath, { FVector::ZeroVector, FVector(150, 0, 0) }));
	Request.Parts.Add(MakePart(CylinderPath, { FVector(0, 150, 0) }));

	FLuaSessionData Session;
	NSAINaniteAssembly::FBuildResult Built;
	FString Error;
	if (!TestTrue(TEXT("edit-existing build succeeds"), NSAINaniteAssembly::Build(Request, Session, Built, Error)))
	{
		AddError(Error);
		return false;
	}
	TestTrue(TEXT("build edited the fixture in place"), Built.Mesh == Mesh);
	TestTrue(TEXT("build reports overwritten"), Built.bOverwritten);
	TestTrue(TEXT("verb owned the transaction"), Built.bOwnedTransaction);
	TestEqual(TEXT("two parts after build"), Mesh->GetNaniteSettings().NaniteAssemblyData.Parts.Num(), 2);
	TestEqual(TEXT("three nodes after build"), Mesh->GetNaniteSettings().NaniteAssemblyData.Nodes.Num(), 3);
	TestTrue(TEXT("Nanite enabled after build"), static_cast<bool>(Mesh->GetNaniteSettings().bEnabled));

	if (!TestTrue(TEXT("Undo assembly build"), GEditor->UndoTransaction()))
	{
		return false;
	}
	TestEqual(TEXT("Undo removes the parts"), Mesh->GetNaniteSettings().NaniteAssemblyData.Parts.Num(), 0);
	TestEqual(TEXT("Undo removes the nodes"), Mesh->GetNaniteSettings().NaniteAssemblyData.Nodes.Num(), 0);
	TestFalse(TEXT("Undo restores the Nanite flag"), static_cast<bool>(Mesh->GetNaniteSettings().bEnabled));
	TestFalse(TEXT("Undo: no longer an assembly"), Mesh->IsNaniteAssembly());

	if (!TestTrue(TEXT("Redo assembly build"), GEditor->RedoTransaction()))
	{
		return false;
	}
	TestEqual(TEXT("Redo restores the parts"), Mesh->GetNaniteSettings().NaniteAssemblyData.Parts.Num(), 2);
	TestEqual(TEXT("Redo restores the nodes"), Mesh->GetNaniteSettings().NaniteAssemblyData.Nodes.Num(), 3);
	TestTrue(TEXT("Redo restores the Nanite flag"), static_cast<bool>(Mesh->GetNaniteSettings().bEnabled));
	TestTrue(TEXT("Redo: assembly again"), Mesh->IsNaniteAssembly());
	return true;
}

// ----------------------------------------------------------------------------
// save=true inside a caller's transaction (the Lua runner's shape): the verb must close its
// own transaction before saving so the save event observes ActiveCount == 1.
// ----------------------------------------------------------------------------
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNaniteAssemblySaveTest, "NeoStack.GeometryScripting.NaniteAssemblySave",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNaniteAssemblySaveTest::RunTest(const FString& Parameters)
{
	if (!BuilderAvailable(*this) || !EngineShapesPresent(*this))
	{
		return true;
	}
	if (!GEditor || !GEditor->Trans)
	{
		AddError(TEXT("Requires GEditor with a transaction buffer"));
		return false;
	}
	if (GEditor->IsTransactionActive())
	{
		AddWarning(TEXT("Not exercised: an outer transaction is active"));
		return true;
	}
	UTransBuffer* Buffer = Cast<UTransBuffer>(GEditor->Trans);
	if (!Buffer)
	{
		AddWarning(TEXT("Not exercised: the editor transaction buffer is not a UTransBuffer"));
		return true;
	}

	const FString PackageName = UniqueBindingTestPath(TEXT("NA_Save"));
	TStrongObjectPtr<UStaticMesh> Keep;
	ON_SCOPE_EXIT
	{
		UStaticMesh* Mesh = Keep.Get();
		Keep.Reset();
		DeleteBindingTestMesh(Mesh);
		// DeleteSingleObject leaves the saved file behind; remove it so the test is self-cleaning.
		FString Filename;
		if (FPackageName::TryConvertLongPackageNameToFilename(PackageName, Filename, FPackageName::GetAssetPackageExtension())
			&& IFileManager::Get().FileExists(*Filename))
		{
			IFileManager::Get().Delete(*Filename, /*RequireExists=*/false, /*EvenReadOnly=*/true);
		}
	};

	NSAINaniteAssembly::FBuildRequest Request;
	Request.OutputPath = PackageName;
	Request.bSave = true;
	Request.Parts.Add(MakePart(CubePath, { FVector::ZeroVector, FVector(120, 0, 0) }));

	// Observe the transaction depth at the moment the package-saved event fires, which is exactly
	// when the Lua runner runs its checkpoint validation.
	int32 SaveEvents = 0;
	int32 ActiveCountAtSave = -1;
	FDelegateHandle SavedHandle = UPackage::PackageSavedWithContextEvent.AddLambda(
		[&](const FString&, UPackage* SavedPackage, FObjectPostSaveContext)
		{
			if (SavedPackage && SavedPackage->GetName() == PackageName)
			{
				++SaveEvents;
				ActiveCountAtSave = Buffer->ActiveCount;
			}
		});

	FLuaSessionData Session;
	NSAINaniteAssembly::FBuildResult Built;
	FString Error;
	bool bBuilt = false;
	int32 ActiveCountAfterVerb = -1;
	{
		// Mirror the runner: one root transaction is open around the verb.
		FScopedTransaction Root(NSLOCTEXT("NeoStack", "NaniteAssemblySaveRoot", "NaniteAssemblySave test root"));
		TestEqual(TEXT("root transaction is the only active one"), Buffer->ActiveCount, 1);
		bBuilt = NSAINaniteAssembly::Build(Request, Session, Built, Error);
		ActiveCountAfterVerb = Buffer->ActiveCount;
	}
	UPackage::PackageSavedWithContextEvent.Remove(SavedHandle);
	Keep.Reset(Built.Mesh);

	if (!TestTrue(TEXT("save build succeeds"), bBuilt))
	{
		AddError(Error);
		return false;
	}
	TestFalse(TEXT("no transaction remains active after the root closes"), GEditor->IsTransactionActive());
	TestFalse(TEXT("verb nested inside the root transaction"), Built.bOwnedTransaction);
	TestTrue(TEXT("result reports saved"), Built.bSaved);
	TestTrue(TEXT("result reports compiled"), Built.bCompiled);
	TestEqual(TEXT("exactly one save event for the output package"), SaveEvents, 1);
	TestEqual(TEXT("save fired with only the root transaction active (nested scope closed first)"), ActiveCountAtSave, 1);
	TestEqual(TEXT("verb returned at the caller's transaction depth"), ActiveCountAfterVerb, 1);
	if (TestNotNull(TEXT("result mesh"), Built.Mesh))
	{
		TestFalse(TEXT("package is clean after save"), Built.Mesh->GetOutermost()->IsDirty());
		TestEqual(TEXT("two nodes saved"), Built.Mesh->GetNaniteSettings().NaniteAssemblyData.Nodes.Num(), 2);
	}
	FString OnDisk;
	TestTrue(TEXT("package file exists on disk"), FPackageName::DoesPackageExist(PackageName, &OnDisk));
	return true;
}

#else // !WITH_NSAI_NANITE_ASSEMBLY

// ----------------------------------------------------------------------------
// Stub configuration: the binding still registers and refuses with a structured error.
// ----------------------------------------------------------------------------
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNaniteAssemblyUnsupportedStubTest, "NeoStack.GeometryScripting.NaniteAssemblyUnsupportedStub",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNaniteAssemblyUnsupportedStubTest::RunTest(const FString& Parameters)
{
	sol::state Lua;
	Lua.open_libraries(sol::lib::base, sol::lib::math, sol::lib::string, sol::lib::table);
	FLuaSessionData Session;
	NSAINaniteAssemblyExtension::BindNaniteAssemblyLua(Lua, Session);
	TestTrue(TEXT("docs table present"), NSAINaniteAssemblyExtension::GetNaniteAssemblyLuaDocs().Num() >= 3);
	const bool bOk = RunLua(*this, Lua, Session, TEXT("stub verbs"), R"lua(
		assert(type(nanite_assembly_support) == "function", "support probe must be bound")
		assert(type(nanite_assembly_build) == "function", "build verb must be bound")
		assert(type(nanite_assembly_info) == "function", "info verb must be bound")
		local s = nanite_assembly_support()
		assert(s.available == false, "stub reports available=false")
		assert(s.plugin == "NaniteAssemblyEditorUtils", "stub names the plugin")
		assert(type(s.reason) == "string" and #s.reason > 0, "stub carries a reason")
		local r = nanite_assembly_build({ parts = { { mesh = "/Engine/BasicShapes/Cube", transforms = { {} } } }, output = "/Game/_BindingTests/NA_Stub" })
		assert(r.ok == false, "stub build refuses")
		assert(r.error:find("NaniteAssemblyEditorUtils", 1, true), "stub error names the plugin: " .. tostring(r.error))
		assert(r.supported == false and r.min_version == "5.7", "stub carries the support payload")
	)lua");
	TestTrue(TEXT("stub verbs behave"), bOk);
	TestNull(TEXT("stub creates no package"), FindPackage(nullptr, TEXT("/Game/_BindingTests/NA_Stub")));
	return true;
}

#endif // WITH_NSAI_NANITE_ASSEMBLY

#endif // WITH_NSAI_NANITEASSEMBLY_INTEGRATION && WITH_DEV_AUTOMATION_TESTS
