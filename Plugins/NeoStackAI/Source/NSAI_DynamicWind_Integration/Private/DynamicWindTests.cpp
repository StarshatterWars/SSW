// Copyright 2026 Betide Studio. All Rights Reserved.
//
// NeoStack.DynamicWind.* automation tests. Self-seeding: every fixture input
// lives in a /Temp package created by the test (a static mesh with two UV
// channels whose channel 1 points at pixel (1,0) of a 2x1 RGBA16F pivot
// texture whose alpha half-bits are 1025, i.e. parent == self -> root), plus
// engine content that ships with every install (/Engine/BasicShapes/Cube,
// /Engine/EngineMeshes/SkeletalCube). Verb outputs (converted mesh, skeleton,
// wind data asset) go under /Game/_BindingTests/: /Temp is a read-only mount
// (PackageName.cpp:904) that FPackageName::IsValidLongPackageName rejects
// unless bIncludeReadOnlyRoots is passed (PackageName.h:227-231), so the verbs
// refuse it exactly as they would for a user. Every created object is dropped
// and its package un-dirtied on exit. Missing plugin or fixture -> AddWarning
// "Not exercised" and return true.
#ifndef WITH_NSAI_DYNAMICWIND_INTEGRATION
#define WITH_NSAI_DYNAMICWIND_INTEGRATION 0
#endif
#if WITH_NSAI_DYNAMICWIND_INTEGRATION && WITH_DEV_AUTOMATION_TESTS
#include "DynamicWindBridge.h"
#include "DynamicWindExtensionBinding.h"
#include "Lua/LuaBindingRegistry.h"
#include "Lua/LuaReflectionInvoke.h"
#include "DynamicWindData.h"
#include "DynamicWindSkeletalData.h"
#include "Animation/Skeleton.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "Components/InstancedSkinnedMeshComponent.h"
#include "Editor.h"
#include "Engine/Level.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/StaticMesh.h"
#include "Engine/Texture2D.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/Actor.h"
#include "Materials/Material.h"
#include "Math/Float16.h"
#include "MeshDescription.h"
#include "Misc/AutomationTest.h"
#include "HAL/FileManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "ReferenceSkeleton.h"
#include "StaticMeshAttributes.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UObjectGlobals.h"
#define SOL_ALL_SAFETIES_ON 1
#include <sol/sol.hpp>
#include <limits>

namespace
{
	UPackage* MakeTempPackage(const TCHAR* Prefix)
	{
		return CreatePackage(*FString::Printf(TEXT("/Temp/%s_%s"), Prefix, *FGuid::NewGuid().ToString(EGuidFormats::Digits)));
	}

	// Unique verb-output package path under a writable content root. The verbs
	// validate outputs with FPackageName::IsValidLongPackageName(Path) whose
	// default bIncludeReadOnlyRoots=false rejects /Temp (PackageName.h:231),
	// so outputs must live under /Game like a user's would; the
	// /Game/_BindingTests/ folder keeps them out of real content. Nothing is
	// saved to disk: the packages exist only in memory until DropAsset.
	FString UniqueOutputPath(const TCHAR* Prefix)
	{
		return FString::Printf(TEXT("/Game/_BindingTests/%s_%s"), Prefix, *FGuid::NewGuid().ToString(EGuidFormats::Digits));
	}

	// Drop a test-created asset: unregister, detach from its package, clear the
	// package's dirty flag (verb outputs under /Game would otherwise be offered
	// for saving), let GC collect it.
	void DropAsset(UObject* Object)
	{
		if (!Object || !IsValid(Object))
		{
			return;
		}
		UPackage* OriginalPackage = Object->GetPackage();
		FAssetRegistryModule::AssetDeleted(Object);
		Object->ClearFlags(RF_Public | RF_Standalone);
		const FName Unique = MakeUniqueObjectName(GetTransientPackage(), Object->GetClass(), TEXT("NSAI_DroppedWindTestAsset"));
		Object->Rename(*Unique.ToString(), GetTransientPackage(), REN_DontCreateRedirectors | REN_NonTransactional | REN_DoNotDirty);
		Object->MarkAsGarbage();
		if (OriginalPackage && OriginalPackage != GetTransientPackage())
		{
			OriginalPackage->SetDirtyFlag(false);
		}
	}

	// Two-triangle static mesh with two UV channels. Channel 1 is the pivot
	// channel: every corner reads (0.75, 0.5) -> pixel (1, 0) of a 2x1 texture.
	UStaticMesh* MakePivotPainterMesh(UPackage* Package, const TCHAR* Name = TEXT("SM_PivotTree"))
	{
		UStaticMesh* Asset = NewObject<UStaticMesh>(Package, Name, RF_Transactional);
		Asset->AddSourceModel();
		FStaticMeshSourceModel& Model = Asset->GetSourceModel(0);
		Model.BuildSettings.bRecomputeNormals = false;
		Model.BuildSettings.bRecomputeTangents = false;
		UMaterial* Material = NewObject<UMaterial>(Package, TEXT("M_PivotTree"));
		Asset->GetStaticMaterials().Add(FStaticMaterial(Material, FName(TEXT("Bark"))));

		FMeshDescription Mesh;
		FStaticMeshAttributes Attributes(Mesh);
		Attributes.Register();
		TVertexAttributesRef<FVector3f> Positions = Attributes.GetVertexPositions();
		TVertexInstanceAttributesRef<FVector2f> UVs = Attributes.GetVertexInstanceUVs();
		UVs.SetNumChannels(2);
		TVertexInstanceAttributesRef<FVector3f> Normals = Attributes.GetVertexInstanceNormals();
		TVertexInstanceAttributesRef<FVector3f> Tangents = Attributes.GetVertexInstanceTangents();
		TVertexInstanceAttributesRef<float> Signs = Attributes.GetVertexInstanceBinormalSigns();
		const FVector3f Points[] = { FVector3f(0, 0, 0), FVector3f(10, 0, 0), FVector3f(0, 10, 0), FVector3f(0, 0, 100) };
		FVertexID Vertices[4];
		for (int32 I = 0; I < 4; ++I)
		{
			Vertices[I] = Mesh.CreateVertex();
			Positions[Vertices[I]] = Points[I];
		}
		const FPolygonGroupID Group = Mesh.CreatePolygonGroup();
		Attributes.GetPolygonGroupMaterialSlotNames()[Group] = FName(TEXT("Bark"));
		for (int32 Face = 0; Face < 2; ++Face)
		{
			TArray<FVertexInstanceID> Corners;
			for (int32 I = 0; I < 3; ++I)
			{
				const int32 Vertex = Face == 0 ? I : (I == 0 ? 0 : (I == 1 ? 3 : 1));
				const FVertexInstanceID Instance = Mesh.CreateVertexInstance(Vertices[Vertex]);
				Corners.Add(Instance);
				UVs.Set(Instance, 0, FVector2f(I * 0.25f, Face * 0.5f));
				UVs.Set(Instance, 1, FVector2f(0.75f, 0.5f));
				Normals[Instance] = Face == 0 ? FVector3f(0, 0, 1) : FVector3f(0, 1, 0);
				Tangents[Instance] = FVector3f(1, 0, 0);
				Signs[Instance] = 1.0f;
			}
			Mesh.CreatePolygon(Group, Corners);
		}
		Asset->CreateMeshDescription(0, MoveTemp(Mesh));
		Asset->CommitMeshDescription(0);
		Asset->GetSectionInfoMap().Set(0, 0, FMeshSectionInfo(0));
		return Asset;
	}

	// 2x1 TSF_RGBA16F pivot texture. Pixel 0 is the root slot (never read by
	// the converter). Pixel 1: position (0,0,100), alpha half-bits 1025 which
	// decodes (DynamicWindBlueprintLibrary.cpp:155-163) to parent index 1 ==
	// self -> parent 0 (root) -> bone "Trunk".
	UTexture2D* MakePivotTexture(UPackage* Package, uint16 ParentHalfBits = 1025, const TCHAR* Name = TEXT("T_PivotPos"))
	{
		UTexture2D* Texture = NewObject<UTexture2D>(Package, Name, RF_Transactional);
		const uint16 Zero = FFloat16(0.0f).Encoded;
		const uint16 Pixels[8] = {
			Zero, Zero, Zero, Zero,
			Zero, Zero, FFloat16(100.0f).Encoded, ParentHalfBits,
		};
		Texture->Source.Init(2, 1, 1, 1, TSF_RGBA16F, reinterpret_cast<const uint8*>(Pixels));
		return Texture;
	}

	struct FConvertedFixture
	{
		UPackage* Package = nullptr;
		TStrongObjectPtr<UStaticMesh> StaticMesh;
		TStrongObjectPtr<UTexture2D> Texture;
		FString OutputPath;
		NSAIDynamicWind::FConvertResult Result;
		FString Error;
	};

	bool BuildConvertedFixture(FConvertedFixture& Fixture)
	{
		Fixture.Package = MakeTempPackage(TEXT("DWConvert"));
		Fixture.StaticMesh.Reset(MakePivotPainterMesh(Fixture.Package));
		Fixture.Texture.Reset(MakePivotTexture(Fixture.Package));
		Fixture.Package->SetDirtyFlag(false);
		Fixture.OutputPath = UniqueOutputPath(TEXT("SK_PivotTree"));
		NSAIDynamicWind::FConvertRequest Request;
		Request.StaticMeshPath = Fixture.StaticMesh->GetPathName();
		Request.TexturePath = Fixture.Texture->GetPathName();
		Request.UVIndex = 1;
		Request.OutputPath = Fixture.OutputPath;
		return NSAIDynamicWind::Convert(Request, Fixture.Result, Fixture.Error);
	}

	void DropConvertedFixture(FConvertedFixture& Fixture)
	{
		DropAsset(Fixture.Result.SkeletalMesh);
		DropAsset(Fixture.Result.Skeleton);
		if (Fixture.Package)
		{
			Fixture.Package->SetDirtyFlag(false);
		}
	}

	bool PluginReady(FAutomationTestBase& Test)
	{
		const NSAIDynamicWind::FStatus Status = NSAIDynamicWind::QueryStatus();
		if (!Status.bSupported)
		{
			Test.AddWarning(FString::Printf(TEXT("Not exercised: DynamicWind unavailable (%s)"), *Status.Reason));
			return false;
		}
		return true;
	}

	USkeletalMesh* LoadSkeletalCube()
	{
		return LoadObject<USkeletalMesh>(nullptr, TEXT("/Engine/EngineMeshes/SkeletalCube.SkeletalCube"));
	}

	bool RunLua(FAutomationTestBase& Test, sol::state& Lua, FLuaSessionData& Session, const char* Code)
	{
		auto Result = Lua.safe_script(Code, sol::script_pass_on_error);
		if (!Result.valid())
		{
			sol::error Error = Result;
			Test.AddError(UTF8_TO_TCHAR(Error.what()));
			for (const FString& Trace : Session.Trace)
			{
				Test.AddInfo(Trace);
			}
			return false;
		}
		return true;
	}
}

// ---------------------------------------------------------------------------
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDynamicWindReflectionContractTest, "NeoStack.DynamicWind.ReflectionContract", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FDynamicWindReflectionContractTest::RunTest(const FString& Parameters)
{
	const NSAIDynamicWind::FStatus Status = NSAIDynamicWind::QueryStatus();
	AddInfo(FString::Printf(TEXT("engine %s plugin_found=%d plugin_enabled=%d runtime_loaded=%d editor_loaded=%d cvar_found=%d cvar_enabled=%d"),
		*Status.EngineVersion, Status.bPluginFound, Status.bPluginEnabled, Status.bRuntimeModuleLoaded, Status.bEditorModuleLoaded, Status.bCVarFound, Status.bCVarEnabled));
	if (!Status.bPluginFound || !Status.bPluginEnabled)
	{
		AddWarning(FString::Printf(TEXT("Not exercised: DynamicWind plugin missing or disabled (%s)"), *Status.Reason));
		return true;
	}
	FString Error;
	UClass* Library = NSAIDynamicWind::ResolveBlueprintLibrary(Error);
	if (!TestNotNull(TEXT("/Script/DynamicWindEditor.DynamicWindBlueprintLibrary resolves"), Library))
	{
		AddError(Error);
		return false;
	}
	UFunction* Convert = NSAIDynamicWind::ResolveConvertFunction(Library, Error);
	if (!TestNotNull(TEXT("ConvertPivotPainterTreeToSkeletalMesh contract"), Convert))
	{
		AddError(Error);
		return false;
	}
	TestTrue(TEXT("TreeStaticMesh is an object parameter"), CastField<FObjectPropertyBase>(Convert->FindPropertyByName(TEXT("TreeStaticMesh"))) != nullptr);
	TestTrue(TEXT("TreePivotPosTexture is an object parameter"), CastField<FObjectPropertyBase>(Convert->FindPropertyByName(TEXT("TreePivotPosTexture"))) != nullptr);
	TestTrue(TEXT("TreePivotUVIndex is an int parameter"), CastField<FIntProperty>(Convert->FindPropertyByName(TEXT("TreePivotUVIndex"))) != nullptr);
	TestTrue(TEXT("TargetSkeletalMesh is an object parameter"), CastField<FObjectPropertyBase>(Convert->FindPropertyByName(TEXT("TargetSkeletalMesh"))) != nullptr);
	TestTrue(TEXT("TargetSkeleton is an object parameter"), CastField<FObjectPropertyBase>(Convert->FindPropertyByName(TEXT("TargetSkeleton"))) != nullptr);
	TestTrue(TEXT("ReturnValue is bool"), CastField<FBoolProperty>(Convert->FindPropertyByName(TEXT("ReturnValue"))) != nullptr);
	UFunction* ImportFromFile = NSAIDynamicWind::ResolveImportFromFileFunction(Library, Error);
	if (!TestNotNull(TEXT("ImportDynamicWindSkeletalDataFromFile exists (not bound: modal dialog)"), ImportFromFile))
	{
		AddError(Error);
	}
	TestTrue(TEXT("subsystem class resolves"), Status.bSubsystemClassResolved);
	TestTrue(TEXT("status reports supported"), Status.bSupported);

	// Wrong contract expectations must produce a structured error, never a crash.
	const NeoLuaReflection::FParamSpec Wrong[] = { { TEXT("DoesNotExist"), FBoolProperty::StaticClass() } };
	FString WrongError;
	TestNull(TEXT("missing parameter is refused"), NeoLuaReflection::FindStaticFunctionChecked(Library, TEXT("ConvertPivotPainterTreeToSkeletalMesh"), Wrong, TEXT("DynamicWind"), WrongError));
	TestTrue(TEXT("refusal names the contract"), WrongError.Contains(TEXT("reflection contract changed")));
	return true;
}

// ---------------------------------------------------------------------------
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDynamicWindConvertRefusalsTest, "NeoStack.DynamicWind.ConvertRefusals", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FDynamicWindConvertRefusalsTest::RunTest(const FString& Parameters)
{
	if (!PluginReady(*this))
	{
		return true;
	}
	UStaticMesh* Cube = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
	if (!Cube)
	{
		AddWarning(TEXT("Not exercised: /Engine/BasicShapes/Cube missing"));
		return true;
	}
	UPackage* Package = MakeTempPackage(TEXT("DWRefuse"));
	TStrongObjectPtr<UTexture2D> NoSource(NewObject<UTexture2D>(Package, TEXT("T_NoSource"), RF_Transactional));
	TStrongObjectPtr<UTexture2D> Pivot(MakePivotTexture(Package));
	TStrongObjectPtr<UStaticMesh> Tree(MakePivotPainterMesh(Package));
	Package->SetDirtyFlag(false);
	ON_SCOPE_EXIT { Package->SetDirtyFlag(false); };

	const FString Output = UniqueOutputPath(TEXT("SK_Refused"));
	auto ExpectRefusal = [&](const TCHAR* What, NSAIDynamicWind::FConvertRequest Request, const TCHAR* ExpectedFragment)
	{
		NSAIDynamicWind::FConvertResult Result;
		FString Error;
		const bool bConverted = NSAIDynamicWind::Convert(Request, Result, Error);
		TestFalse(What, bConverted);
		if (bConverted)
		{
			DropAsset(Result.SkeletalMesh);
			DropAsset(Result.Skeleton);
			return;
		}
		TestTrue(FString::Printf(TEXT("%s: error mentions '%s' (got: %s)"), What, ExpectedFragment, *Error), Error.Contains(ExpectedFragment));
		TestNull(FString::Printf(TEXT("%s: no output package created"), What), FindPackage(nullptr, *Request.OutputPath));
		TestNull(FString::Printf(TEXT("%s: no skeleton package created"), What), FindPackage(nullptr, *(Request.OutputPath + TEXT("_Skeleton"))));
		TestFalse(FString::Printf(TEXT("%s: fixture package stays clean"), What), Package->IsDirty());
	};

	NSAIDynamicWind::FConvertRequest Base;
	Base.StaticMeshPath = Cube->GetPathName();
	Base.TexturePath = Pivot->GetPathName();
	Base.UVIndex = 7; // beyond any mesh description channel count (max 8 channels, cube has far fewer)
	Base.OutputPath = Output;

	{
		NSAIDynamicWind::FConvertRequest R = Base;
		R.TexturePath = NoSource->GetPathName();
		ExpectRefusal(TEXT("texture without source refused before reflection"), R, TEXT("no editor source data"));
	}
	ExpectRefusal(TEXT("uv_index beyond cube channel count refused"), Base, TEXT("out of range"));
	{
		NSAIDynamicWind::FConvertRequest R = Base;
		R.UVIndex = -1;
		ExpectRefusal(TEXT("negative uv_index refused"), R, TEXT("uv_index"));
	}
	{
		NSAIDynamicWind::FConvertRequest R = Base;
		R.UVIndex = 1;
		R.StaticMeshPath = Tree->GetPathName();
		R.OutputPath = TEXT("Not A Package Path");
		ExpectRefusal(TEXT("invalid output path refused"), R, TEXT("valid long package name"));
	}
	{
		// A pre-existing (non-empty) skeleton at the skeleton path.
		const FString Existing = UniqueOutputPath(TEXT("SK_Existing"));
		UPackage* SkeletonPackage = CreatePackage(*(Existing + TEXT("_Skeleton")));
		TStrongObjectPtr<USkeleton> Skeleton(NewObject<USkeleton>(SkeletonPackage, *FPackageName::GetLongPackageAssetName(Existing + TEXT("_Skeleton")), RF_Public | RF_Standalone | RF_Transactional));
		ON_SCOPE_EXIT { DropAsset(Skeleton.Get()); SkeletonPackage->SetDirtyFlag(false); };
		NSAIDynamicWind::FConvertRequest R = Base;
		R.UVIndex = 1;
		R.StaticMeshPath = Tree->GetPathName();
		R.OutputPath = Existing;
		NSAIDynamicWind::FConvertResult Result;
		FString Error;
		TestFalse(TEXT("existing skeleton at output path refused"), NSAIDynamicWind::Convert(R, Result, Error));
		TestTrue(TEXT("existing skeleton error names delete_asset"), Error.Contains(TEXT("already exists")));
		TestNull(TEXT("no mesh package created next to the existing skeleton"), FindPackage(nullptr, *Existing));
	}
	{
		// Parent index pointing at an unreferenced pixel (half bits 1026 -> parent 2 of a 2-pixel texture).
		TStrongObjectPtr<UTexture2D> BadParent(MakePivotTexture(Package, 1026, TEXT("T_BadParent")));
		NSAIDynamicWind::FConvertRequest R = Base;
		R.UVIndex = 1;
		R.StaticMeshPath = Tree->GetPathName();
		R.TexturePath = BadParent->GetPathName();
		ExpectRefusal(TEXT("out-of-texture parent index refused"), R, TEXT("parent"));
	}
	{
		NSAIDynamicWind::FConvertRequest R = Base;
		R.UVIndex = 1;
		R.StaticMeshPath = Tree->GetPathName();
		R.SkeletonPath = Output;
		ExpectRefusal(TEXT("same output and skeleton path refused"), R, TEXT("must differ"));
	}
	return true;
}

// ---------------------------------------------------------------------------
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDynamicWindConvertSyntheticFixtureTest, "NeoStack.DynamicWind.ConvertSyntheticFixture", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FDynamicWindConvertSyntheticFixtureTest::RunTest(const FString& Parameters)
{
	if (!PluginReady(*this))
	{
		return true;
	}
	FConvertedFixture Fixture;
	const bool bConverted = BuildConvertedFixture(Fixture);
	ON_SCOPE_EXIT { DropConvertedFixture(Fixture); };
	if (!TestTrue(TEXT("synthetic pivot painter fixture converts"), bConverted))
	{
		AddError(Fixture.Error);
		return false;
	}
	USkeletalMesh* Mesh = Fixture.Result.SkeletalMesh;
	USkeleton* Skeleton = Fixture.Result.Skeleton;
	if (!TestNotNull(TEXT("skeletal mesh created"), Mesh) || !TestNotNull(TEXT("skeleton created"), Skeleton))
	{
		return false;
	}
	TestEqual(TEXT("two bones (Root + Trunk)"), Fixture.Result.BoneCount, 2);
	TestEqual(TEXT("one root bone"), Fixture.Result.RootBones, 1);
	TestEqual(TEXT("one trunk bone"), Fixture.Result.TrunkBones, 1);
	TestEqual(TEXT("two UV channels reported"), Fixture.Result.UVChannels, 2);
	TestEqual(TEXT("texture format reported"), Fixture.Result.TextureFormat, FString(TEXT("TSF_RGBA16F")));
	const FReferenceSkeleton& Ref = Mesh->GetRefSkeleton();
	TestNotEqual(TEXT("Root bone present"), Ref.FindRawBoneIndex(FName(TEXT("Root"))), (int32)INDEX_NONE);
	TestNotEqual(TEXT("Trunk bone present (FName('Trunk', 0) prints as 'Trunk')"), Ref.FindRawBoneIndex(FName(TEXT("Trunk"))), (int32)INDEX_NONE);
	TestEqual(TEXT("mesh references the skeleton"), Mesh->GetSkeleton(), Skeleton);
	TestEqual(TEXT("skeleton preview mesh set"), Skeleton->GetPreviewMesh(), Mesh);
	TestEqual(TEXT("skeleton bone tree merged"), Skeleton->GetReferenceSkeleton().GetRawBoneNum(), 2);
	TestEqual(TEXT("one LOD"), Mesh->GetLODNum(), 1);
	TestTrue(TEXT("mesh package dirty"), Mesh->GetPackage()->IsDirty());
	TestTrue(TEXT("mesh has skin weights (mesh description LOD0 exists)"), Mesh->HasMeshDescription(0));
	TestFalse(TEXT("source static mesh untouched"), Fixture.Package->IsDirty());
	TestFalse(TEXT("nanite copied from the (non-nanite) static mesh"), Fixture.Result.bNaniteEnabled);

	// Undo/Redo: creation happened in one transaction with Modify() on both objects.
	if (TestTrue(TEXT("Undo conversion"), GEditor->UndoTransaction()))
	{
		const bool bMeshAlive = IsValid(Mesh);
		const int32 BonesAfterUndo = bMeshAlive ? Mesh->GetRefSkeleton().GetRawBoneNum() : 0;
		AddInfo(FString::Printf(TEXT("after Undo: mesh alive=%d bones=%d skeleton bones=%d"), bMeshAlive, BonesAfterUndo,
			IsValid(Skeleton) ? Skeleton->GetReferenceSkeleton().GetRawBoneNum() : -1));
		TestTrue(TEXT("Undo reverts the converted mesh (gone or empty)"), !bMeshAlive || BonesAfterUndo == 0);
		if (TestTrue(TEXT("Redo conversion"), GEditor->RedoTransaction()))
		{
			TestTrue(TEXT("Redo restores the bones"), IsValid(Mesh) && Mesh->GetRefSkeleton().GetRawBoneNum() == 2);
		}
	}

	// Optional: the engine Pivot Painter 2 sample. Try the documented UV set 2 first.
	UStaticMesh* Sample = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/Functions/Engine_MaterialFunctions02/ExampleContent/PivotPainter2/SimplePivotPainterExample.SimplePivotPainterExample"));
	UTexture2D* SampleTexture = LoadObject<UTexture2D>(nullptr, TEXT("/Engine/Functions/Engine_MaterialFunctions02/ExampleContent/PivotPainter2/SimpExPivPos.SimpExPivPos"));
	if (!Sample || !SampleTexture)
	{
		AddInfo(TEXT("engine PivotPainter2 sample not present; synthetic fixture only"));
		return true;
	}
	bool bSampleConverted = false;
	for (const int32 UVIndex : { 2, 1, 0 })
	{
		NSAIDynamicWind::FConvertRequest Request;
		Request.StaticMeshPath = Sample->GetPathName();
		Request.TexturePath = SampleTexture->GetPathName();
		Request.UVIndex = UVIndex;
		Request.OutputPath = UniqueOutputPath(TEXT("SK_PivotSample"));
		NSAIDynamicWind::FConvertResult Result;
		FString Error;
		if (NSAIDynamicWind::Convert(Request, Result, Error))
		{
			bSampleConverted = true;
			AddInfo(FString::Printf(TEXT("engine sample converted with uv_index %d: %d bones (%d trunk, %d branch, %d leaf), texture %s"),
				UVIndex, Result.BoneCount, Result.TrunkBones, Result.BranchBones, Result.LeafBones, *Result.TextureFormat));
			TestTrue(TEXT("engine sample yields more than one bone"), Result.BoneCount > 1);
			DropAsset(Result.SkeletalMesh);
			DropAsset(Result.Skeleton);
			break;
		}
		AddInfo(FString::Printf(TEXT("engine sample uv_index %d refused: %s"), UVIndex, *Error));
	}
	if (!bSampleConverted)
	{
		AddWarning(TEXT("Not exercised: engine PivotPainter2 sample refused for uv_index 2, 1 and 0 (fixture_missing)"));
	}
	return true;
}

// ---------------------------------------------------------------------------
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDynamicWindImportSkeletalDataTest, "NeoStack.DynamicWind.ImportSkeletalData", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FDynamicWindImportSkeletalDataTest::RunTest(const FString& Parameters)
{
	if (!PluginReady(*this))
	{
		return true;
	}
	USkeletalMesh* Source = LoadSkeletalCube();
	if (!Source)
	{
		AddWarning(TEXT("Not exercised: /Engine/EngineMeshes/SkeletalCube missing"));
		return true;
	}
	UPackage* Package = MakeTempPackage(TEXT("DWImport"));
	TStrongObjectPtr<USkeletalMesh> Mesh(DuplicateObject<USkeletalMesh>(Source, Package, TEXT("SK_ImportFixture")));
	if (!TestNotNull(TEXT("SkeletalCube duplicated into /Temp"), Mesh.Get()))
	{
		return false;
	}
	Mesh->SetFlags(RF_Transactional);
	Mesh->RemoveUserDataOfClass(UDynamicWindSkeletalData::StaticClass());
	Package->SetDirtyFlag(false);
	ON_SCOPE_EXIT { DropAsset(Mesh.Get()); Package->SetDirtyFlag(false); };

	const TArray<FMeshBoneInfo>& Bones = Mesh->GetRefSkeleton().GetRawRefBoneInfo();
	if (!TestTrue(TEXT("fixture has at least one bone"), Bones.Num() >= 1))
	{
		return false;
	}
	AddInfo(FString::Printf(TEXT("fixture bones: %d (first %s)"), Bones.Num(), *Bones[0].Name.ToString()));

	// Unknown joint: refused with the name listed and no user data created.
	{
		FDynamicWindSkeletalImportData Data;
		FDynamicWindJointImportData Joint;
		Joint.JointName = FName(TEXT("NoSuchBone_NSAI"));
		Joint.SimulationGroupIndex = 0;
		Data.Joints.Add(Joint);
		NSAIDynamicWind::FImportResult Result;
		FString Error;
		TestFalse(TEXT("unknown joint refused"), NSAIDynamicWind::Import(*Mesh, Data, Result, Error));
		TestTrue(TEXT("unknown joint named"), Error.Contains(TEXT("NoSuchBone_NSAI")));
		TestNull(TEXT("no user data after refusal"), NSAIDynamicWind::FindSkeletalData(Mesh.Get()));
		TestFalse(TEXT("refusal leaves the package clean"), Package->IsDirty());
	}
	// Influence 1.5: refused.
	{
		FDynamicWindSkeletalImportData Data;
		FDynamicWindJointImportData Joint;
		Joint.JointName = Bones[0].Name;
		Data.Joints.Add(Joint);
		FDynamicWindSimulationGroupData Group;
		Group.Influence = 1.5f;
		Data.SimulationGroups.Add(Group);
		NSAIDynamicWind::FImportResult Result;
		FString Error;
		TestFalse(TEXT("influence 1.5 refused"), NSAIDynamicWind::Import(*Mesh, Data, Result, Error));
		TestTrue(TEXT("influence error names the range"), Error.Contains(TEXT("[0,1]")));
		TestNull(TEXT("no user data after influence refusal"), NSAIDynamicWind::FindSkeletalData(Mesh.Get()));
	}
	// Negative group: refused.
	{
		FDynamicWindSkeletalImportData Data;
		FDynamicWindJointImportData Joint;
		Joint.JointName = Bones[0].Name;
		Joint.SimulationGroupIndex = -1;
		Data.Joints.Add(Joint);
		NSAIDynamicWind::FImportResult Result;
		FString Error;
		TestFalse(TEXT("negative group refused"), NSAIDynamicWind::Import(*Mesh, Data, Result, Error));
	}

	// Inline spec with two groups (bone 0 -> group 0 trunk, the rest -> group 1).
	FDynamicWindSkeletalImportData Inline;
	for (int32 Index = 0; Index < Bones.Num(); ++Index)
	{
		FDynamicWindJointImportData Joint;
		Joint.JointName = Bones[Index].Name;
		Joint.SimulationGroupIndex = Index == 0 ? 0 : 1;
		Inline.Joints.Add(Joint);
	}
	FDynamicWindSimulationGroupData Trunk;
	Trunk.Influence = 1.0f;
	Trunk.bIsTrunkGroup = true;
	FDynamicWindSimulationGroupData Branch;
	Branch.bUseDualInfluence = true;
	Branch.MinInfluence = 0.2f;
	Branch.MaxInfluence = 0.9f;
	Branch.ShiftTop = 0.5f;
	Inline.SimulationGroups = { Trunk, Branch };
	Inline.GustAttenuation = 0.25f;
	NSAIDynamicWind::FImportResult Imported;
	FString Error;
	if (!TestTrue(TEXT("inline import succeeds"), NSAIDynamicWind::Import(*Mesh, Inline, Imported, Error)))
	{
		AddError(Error);
		return false;
	}
	UDynamicWindSkeletalData* Data = NSAIDynamicWind::FindSkeletalData(Mesh.Get());
	if (!TestNotNull(TEXT("user data present"), Data))
	{
		return false;
	}
	TestTrue(TEXT("bIsEnabled set"), Data->bIsEnabled);
	TestEqual(TEXT("two groups"), Data->SimulationGroups.Num(), 2);
	TestEqual(TEXT("all bones assigned"), Imported.AssignedBones, Bones.Num());
	TestTrue(TEXT("bone chains populated"), Data->BoneChains.Num() >= 1);
	TestTrue(TEXT("hash non-zero"), Data->GetSkeletalDataHash() != 0);
	TestTrue(TEXT("trunk bone classified"), Data->IsTrunkBone(0));
	TestEqual(TEXT("gust attenuation stored"), Data->GustAttenuation, 0.25f);
	TestTrue(TEXT("user data is transactional"), Data->HasAnyFlags(RF_Transactional));
	TestTrue(TEXT("import dirties the mesh package"), Package->IsDirty());
	const uint64 HashAfterImport = Data->GetSkeletalDataHash();

	// Undo removes the user data (Modify() ran before the engine mutated), Redo restores it.
	if (TestTrue(TEXT("Undo import"), GEditor->UndoTransaction()))
	{
		UDynamicWindSkeletalData* AfterUndo = NSAIDynamicWind::FindSkeletalData(Mesh.Get());
		AddInfo(FString::Printf(TEXT("after Undo: user data %s"), AfterUndo ? TEXT("present (reverted)") : TEXT("removed")));
		TestTrue(TEXT("Undo removes or reverts the user data"), AfterUndo == nullptr || AfterUndo->SimulationGroupBones.Num() == 0);
		if (TestTrue(TEXT("Redo import"), GEditor->RedoTransaction()))
		{
			UDynamicWindSkeletalData* AfterRedo = NSAIDynamicWind::FindSkeletalData(Mesh.Get());
			TestTrue(TEXT("Redo restores the user data"), AfterRedo && AfterRedo->bIsEnabled && AfterRedo->SimulationGroupBones.Num() > 0);
		}
	}

	// Edit through SetSkeletalData: toggling bIsEnabled recalculates the hash.
	{
		NSAIDynamicWind::FSkeletalDataEdit Edit;
		Edit.Enabled = false;
		Edit.GroundCover = true;
		if (TestTrue(TEXT("set skeletal data"), NSAIDynamicWind::SetSkeletalData(*Mesh, Edit, Error)))
		{
			UDynamicWindSkeletalData* Edited = NSAIDynamicWind::FindSkeletalData(Mesh.Get());
			TestTrue(TEXT("enabled toggled off"), Edited && !Edited->bIsEnabled);
			TestTrue(TEXT("ground cover set"), Edited && Edited->bIsGroundCover);
			TestTrue(TEXT("hash recalculated"), Edited && Edited->GetSkeletalDataHash() != HashAfterImport);
		}
		else
		{
			AddError(Error);
		}
		NSAIDynamicWind::FSkeletalDataEdit Bad;
		Bad.GustAttenuation = std::numeric_limits<float>::quiet_NaN();
		TestFalse(TEXT("NaN gust attenuation refused"), NSAIDynamicWind::SetSkeletalData(*Mesh, Bad, Error));
		TArray<FDynamicWindSimulationGroupData> BadGroups;
		FDynamicWindSimulationGroupData Over;
		Over.MaxInfluence = 2.0f;
		BadGroups.Add(Over);
		NSAIDynamicWind::FSkeletalDataEdit BadGroupEdit;
		BadGroupEdit.SimulationGroups = BadGroups;
		TestFalse(TEXT("max_influence 2 refused"), NSAIDynamicWind::SetSkeletalData(*Mesh, BadGroupEdit, Error));
	}

	// File variant: the engine JSON contract (Joints/JointName/SimulationGroupIndex/...).
	{
		// ProjectSavedDir() can be relative when the project sits under the
		// engine root; LoadImportDataFromFile refuses relative paths.
		const FString Directory = FPaths::ConvertRelativePathToFull(FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("NeoStackAI"), TEXT("DynamicWindTests")));
		const FString FilePath = FPaths::Combine(Directory, FString::Printf(TEXT("wind_%s.json"), *FGuid::NewGuid().ToString(EGuidFormats::Digits)));
		const FString Json = FString::Printf(
			TEXT("{\"Joints\":[{\"JointName\":\"%s\",\"SimulationGroupIndex\":0}],\"SimulationGroups\":[{\"Influence\":0.75,\"bIsTrunkGroup\":true}],\"bIsGroundCover\":true,\"GustAttenuation\":0.5}"),
			*Bones[0].Name.ToString());
		if (!TestTrue(TEXT("write JSON fixture"), FFileHelper::SaveStringToFile(Json, *FilePath)))
		{
			return false;
		}
		ON_SCOPE_EXIT { IFileManager::Get().Delete(*FilePath); };
		FDynamicWindSkeletalImportData FromFile;
		if (TestTrue(TEXT("load JSON"), NSAIDynamicWind::LoadImportDataFromFile(FilePath, FromFile, Error)))
		{
			TestEqual(TEXT("one joint parsed"), FromFile.Joints.Num(), 1);
			TestEqual(TEXT("group influence parsed"), FromFile.SimulationGroups.Num() == 1 ? FromFile.SimulationGroups[0].Influence : -1.0f, 0.75f);
			TestTrue(TEXT("ground cover parsed"), FromFile.bIsGroundCover);
			NSAIDynamicWind::FImportResult FileResult;
			if (TestTrue(TEXT("file import succeeds"), NSAIDynamicWind::Import(*Mesh, FromFile, FileResult, Error)))
			{
				TestEqual(TEXT("file import assigns one bone"), FileResult.AssignedBones, 1);
				TestTrue(TEXT("file import re-enables"), FileResult.bEnabled);
			}
			else
			{
				AddError(Error);
			}
		}
		else
		{
			AddError(Error);
		}
		TestFalse(TEXT("relative file path refused"), NSAIDynamicWind::LoadImportDataFromFile(TEXT("relative/wind.json"), FromFile, Error));
		TestFalse(TEXT("missing file refused"), NSAIDynamicWind::LoadImportDataFromFile(FPaths::Combine(Directory, TEXT("does_not_exist.json")), FromFile, Error));
	}

	// Auto groups on a mesh without Trunk/Branch/Leaf bones is refused with guidance.
	{
		FDynamicWindSkeletalImportData Auto;
		const bool bAuto = NSAIDynamicWind::BuildAutoGroups(*Mesh, Auto, Error);
		if (!bAuto)
		{
			TestTrue(TEXT("auto_groups refusal points at dynamic_wind_convert"), Error.Contains(TEXT("dynamic_wind_convert")));
		}
		else
		{
			AddInfo(TEXT("fixture happens to carry Trunk/Branch/Leaf bones; auto_groups accepted"));
		}
	}
	return true;
}

// ---------------------------------------------------------------------------
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDynamicWindSetGetTest, "NeoStack.DynamicWind.SetGet", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FDynamicWindSetGetTest::RunTest(const FString& Parameters)
{
	if (!PluginReady(*this))
	{
		return true;
	}
	UWorld* World = GEditor ? GEditor->GetEditorWorldContext().World() : nullptr;
	if (!World || !NSAIDynamicWind::HasSubsystem(World))
	{
		AddWarning(TEXT("Not exercised: DynamicWind.Enable off or no UDynamicWindSubsystem on the editor world"));
		return true;
	}
	NSAIDynamicWind::ClearWindCache();
	ON_SCOPE_EXIT
	{
		// Restore engine defaults and forget the cache so later tests start clean.
		NSAIDynamicWind::FWindEdit Reset;
		const NSAIDynamicWind::FWindState Defaults = NSAIDynamicWind::DefaultWindState();
		Reset.Direction = Defaults.WindDirection;
		Reset.Speed = Defaults.WindSpeed;
		Reset.Amplitude = Defaults.WindAmplitude;
		Reset.Center = Defaults.SimulationCenter;
		Reset.Extents = Defaults.SimulationExtents;
		Reset.Texture = FString();
		NSAIDynamicWind::FWindState Ignored;
		float IgnoredBlended = 0.0f;
		FString IgnoredError;
		NSAIDynamicWind::SetWind(World, Reset, Ignored, IgnoredBlended, IgnoredError);
		NSAIDynamicWind::ClearWindCache();
	};

	FString Error;
	NSAIDynamicWind::FWindState State;
	bool bFromCache = true;
	float Blended = 0.0f;
	if (!TestTrue(TEXT("get before set"), NSAIDynamicWind::GetWind(World, State, bFromCache, Blended, Error)))
	{
		AddError(Error);
		return false;
	}
	TestFalse(TEXT("source is default before any set"), bFromCache);
	TestEqual(TEXT("default speed 15"), State.WindSpeed, 15.0f);
	TestTrue(TEXT("default direction forward"), State.WindDirection.Equals(FVector::ForwardVector));
	AddInfo(FString::Printf(TEXT("blended amplitude before set: %g"), Blended));

	NSAIDynamicWind::FWindEdit Edit;
	Edit.Direction = FVector(2.0, 0.0, 0.0);
	Edit.Speed = 25.0f;
	Edit.Amplitude = 0.5f;
	NSAIDynamicWind::FWindState Effective;
	if (!TestTrue(TEXT("set direction/speed/amplitude"), NSAIDynamicWind::SetWind(World, Edit, Effective, Blended, Error)))
	{
		AddError(Error);
		return false;
	}
	TestTrue(TEXT("direction normalized"), Effective.WindDirection.Equals(FVector(1.0, 0.0, 0.0)));
	TestEqual(TEXT("speed applied"), Effective.WindSpeed, 25.0f);
	TestEqual(TEXT("amplitude applied"), Effective.WindAmplitude, 0.5f);
	TestEqual(TEXT("extents untouched by partial edit"), Effective.SimulationExtents, 1.0f);

	if (TestTrue(TEXT("get after set"), NSAIDynamicWind::GetWind(World, State, bFromCache, Blended, Error)))
	{
		TestTrue(TEXT("source is cached after set"), bFromCache);
		TestTrue(TEXT("get returns the applied direction"), State.WindDirection.Equals(FVector(1.0, 0.0, 0.0)));
		TestEqual(TEXT("get returns the applied speed"), State.WindSpeed, 25.0f);
		TestEqual(TEXT("get returns the applied amplitude"), State.WindAmplitude, 0.5f);
	}

	// Refusals leave the cache untouched.
	auto ExpectRefused = [&](const TCHAR* What, const NSAIDynamicWind::FWindEdit& Bad)
	{
		NSAIDynamicWind::FWindState Out;
		float OutBlended = 0.0f;
		FString BadError;
		TestFalse(What, NSAIDynamicWind::SetWind(World, Bad, Out, OutBlended, BadError));
		NSAIDynamicWind::FWindState Cached;
		bool bCached = false;
		float CachedBlended = 0.0f;
		FString CachedError;
		NSAIDynamicWind::GetWind(World, Cached, bCached, CachedBlended, CachedError);
		TestTrue(FString::Printf(TEXT("%s: cache unchanged"), What), bCached && Cached.WindSpeed == 25.0f && Cached.WindAmplitude == 0.5f);
	};
	{
		NSAIDynamicWind::FWindEdit Bad;
		Bad.Direction = FVector::ZeroVector;
		ExpectRefused(TEXT("zero direction refused"), Bad);
	}
	{
		NSAIDynamicWind::FWindEdit Bad;
		Bad.Speed = std::numeric_limits<float>::quiet_NaN();
		ExpectRefused(TEXT("NaN speed refused"), Bad);
	}
	{
		NSAIDynamicWind::FWindEdit Bad;
		Bad.Amplitude = -1.0f;
		ExpectRefused(TEXT("negative amplitude refused"), Bad);
	}
	{
		NSAIDynamicWind::FWindEdit Bad;
		Bad.Extents = 0.0f;
		ExpectRefused(TEXT("zero extents refused"), Bad);
	}
	{
		NSAIDynamicWind::FWindEdit Bad;
		Bad.Texture = FString(TEXT("/Game/_BindingTests/DoesNotExist_NSAI"));
		ExpectRefused(TEXT("missing texture refused"), Bad);
	}

	// PIE world path.
	if (!GEditor->PlayWorld)
	{
		AddInfo(TEXT("PIE world path skipped: no PlayWorld"));
		FString PieError;
		TestNull(TEXT("world='pie' without PIE reports an error"), NSAIDynamicWind::ResolveWorld(NSAIDynamicWind::EWindWorld::PIE, PieError));
		TestTrue(TEXT("PIE error mentions pie"), PieError.Contains(TEXT("pie")));
	}

	// Lua layer: parse errors are structured tables, values round-trip.
	sol::state Lua;
	Lua.open_libraries(sol::lib::base, sol::lib::string, sol::lib::math);
	FLuaSessionData Session;
	NSAIDynamicWindExtension::BindDynamicWindLua(Lua, Session);
	if (!RunLua(*this, Lua, Session,
		"local r = dynamic_wind_set({direction={x=0,y=0,z=0}})\n"
		"assert(r.ok == false and type(r.error) == 'string', 'zero direction must fail')\n"
		"r = dynamic_wind_set({speed='fast'})\n"
		"assert(r.ok == false, 'string speed must fail')\n"
		"r = dynamic_wind_set({typo=1})\n"
		"assert(r.ok == false and string.find(r.error, 'unsupported option', 1, true), 'typo must fail')\n"
		"r = dynamic_wind_set({}, {world='nowhere'})\n"
		"assert(r.ok == false, 'bad world must fail')\n"
		"r = dynamic_wind_set({direction={x=0,y=1,z=0}, speed=30})\n"
		"assert(r.ok == true and r.world == 'editor', 'set must succeed')\n"
		"assert(math.abs(r.parameters.direction.y - 1) < 1e-6 and r.parameters.speed == 30, 'effective values')\n"
		"local g = dynamic_wind_get()\n"
		"assert(g.ok == true and g.source == 'cached' and g.parameters.speed == 30, 'get round trip')\n"
		"local s = dynamic_wind_status()\n"
		"assert(s.ok == true and s.available == true and s.worlds.editor.present == true, 'status')\n"))
	{
		return false;
	}
	return true;
}

// ---------------------------------------------------------------------------
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDynamicWindPlaceUndoTest, "NeoStack.DynamicWind.PlaceUndo", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FDynamicWindPlaceUndoTest::RunTest(const FString& Parameters)
{
	if (!PluginReady(*this))
	{
		return true;
	}
	UWorld* World = GEditor ? GEditor->GetEditorWorldContext().World() : nullptr;
	if (!World || GEditor->PlayWorld)
	{
		AddWarning(TEXT("Not exercised: no editor world or PIE running"));
		return true;
	}
	USkeletalMesh* Mesh = LoadSkeletalCube();
	if (!Mesh)
	{
		AddWarning(TEXT("Not exercised: /Engine/EngineMeshes/SkeletalCube missing"));
		return true;
	}
	UPackage* LevelPackage = World->PersistentLevel->GetPackage();
	const bool bWasDirty = LevelPackage->IsDirty();
	TSet<TWeakObjectPtr<AActor>> Before;
	for (TActorIterator<AActor> It(World); It; ++It)
	{
		Before.Add(*It);
	}
	AActor* Placed = nullptr;
	UDynamicWindData* Data = nullptr;
	ON_SCOPE_EXIT
	{
		for (TActorIterator<AActor> It(World); It; ++It)
		{
			if (!Before.Contains(*It))
			{
				World->EditorDestroyActor(*It, true);
			}
		}
		DropAsset(Data);
		LevelPackage->SetDirtyFlag(bWasDirty);
	};

	const FString DataPath = UniqueOutputPath(TEXT("DW_WindData"));
	FString Error;
	// Wind data required by default: SkeletalCube has none.
	{
		NSAIDynamicWind::FPlaceRequest Strict;
		Strict.Mesh = Mesh;
		Strict.DataAssetPath = DataPath;
		NSAIDynamicWind::FPlaceResult StrictResult;
		TestFalse(TEXT("mesh without wind data refused when required"), NSAIDynamicWind::Place(Strict, StrictResult, Error));
		TestTrue(TEXT("refusal names dynamic_wind_import"), Error.Contains(TEXT("dynamic_wind_import")));
		TestNull(TEXT("no data asset created on refusal"), FindPackage(nullptr, *DataPath));
	}
	// The default data asset path (<mesh package>_WindData) is only allowed
	// under /Game; an engine mesh without data_asset must be refused before
	// any package is created.
	{
		NSAIDynamicWind::FPlaceRequest NoPath;
		NoPath.Mesh = Mesh;
		NoPath.bRequireWindData = false;
		NSAIDynamicWind::FPlaceResult NoPathResult;
		TestFalse(TEXT("engine mesh without data_asset refused"), NSAIDynamicWind::Place(NoPath, NoPathResult, Error));
		TestTrue(TEXT("refusal asks for a /Game data_asset"), Error.Contains(TEXT("/Game")));
		TestNull(TEXT("no default package created under /Engine"), FindPackage(nullptr, *(Mesh->GetPackage()->GetName() + TEXT("_WindData"))));
	}

	NSAIDynamicWind::FPlaceRequest Request;
	Request.Mesh = Mesh;
	Request.Label = TEXT("NSAI_DW_PlaceTest");
	Request.ActorTransform = FTransform(FRotator(0, 45, 0), FVector(100, 200, 300), FVector(2));
	Request.Instances = { FTransform(FVector(0, 0, 0)), FTransform(FVector(500, 0, 0)), FTransform(FVector(1000, 0, 0)) };
	Request.DataAssetPath = DataPath;
	Request.bRequireWindData = false;
	NSAIDynamicWind::FPlaceResult Result;
	if (!TestTrue(TEXT("place with require_wind_data=false"), NSAIDynamicWind::Place(Request, Result, Error)))
	{
		AddError(Error);
		return false;
	}
	Placed = Result.Actor;
	Data = Result.Data;
	TestTrue(TEXT("warning explains missing wind data"), Result.Warning.Contains(TEXT("dynamic_wind_import")));
	TestTrue(TEXT("data asset created"), Result.bCreatedDataAsset);
	TestFalse(TEXT("wind data not enabled on SkeletalCube"), Result.bWindDataEnabled);
	if (!TestNotNull(TEXT("actor spawned"), Placed))
	{
		return false;
	}
	TestEqual(TEXT("label applied"), Placed->GetActorLabel(), FString(TEXT("NSAI_DW_PlaceTest")));
	UInstancedSkinnedMeshComponent* Component = Cast<UInstancedSkinnedMeshComponent>(Placed->GetRootComponent());
	if (!TestNotNull(TEXT("root is UInstancedSkinnedMeshComponent"), Component))
	{
		return false;
	}
	TestEqual(TEXT("mesh assigned"), Cast<USkeletalMesh>(Component->GetSkinnedAsset()), Mesh);
	TestEqual(TEXT("transform provider is the DynamicWindData asset"), Cast<UDynamicWindData>(Component->GetTransformProvider()), Data);
	TestEqual(TEXT("three instances"), Component->GetInstanceCount(), 3);
	TestEqual(TEXT("result instance count"), Result.InstanceCount, 3);
	TestTrue(TEXT("actor transform applied"), Placed->GetActorTransform().Equals(Request.ActorTransform, 1e-3));
	TestTrue(TEXT("data asset lives at the requested path"), Data->GetPackage()->GetName() == DataPath);
	TestTrue(TEXT("data asset is transactional and standalone"), Data->HasAllFlags(RF_Transactional | RF_Standalone));

	auto CountLabeled = [World](const FString& Label)
	{
		int32 Count = 0;
		for (TActorIterator<AActor> It(World); It; ++It)
		{
			if (It->GetActorLabel() == Label) ++Count;
		}
		return Count;
	};

	// Second placement reuses the data asset and uniquifies the label.
	FString SecondLabel;
	{
		NSAIDynamicWind::FPlaceRequest Again = Request;
		Again.Instances.Reset();
		NSAIDynamicWind::FPlaceResult AgainResult;
		if (TestTrue(TEXT("second placement"), NSAIDynamicWind::Place(Again, AgainResult, Error)))
		{
			TestFalse(TEXT("data asset reused"), AgainResult.bCreatedDataAsset);
			TestEqual(TEXT("reused the same data asset"), AgainResult.Data, Data);
			TestEqual(TEXT("default single instance"), AgainResult.InstanceCount, 1);
			SecondLabel = AgainResult.Actor->GetActorLabel();
			TestNotEqual(TEXT("label uniquified"), SecondLabel, Placed->GetActorLabel());
		}
		else
		{
			AddError(Error);
			return false;
		}
	}

	// Undo removes the actors (creation was transactional), Redo restores the first.
	if (TestTrue(TEXT("Undo second placement"), GEditor->UndoTransaction()))
	{
		TestEqual(TEXT("second actor removed by Undo"), CountLabeled(SecondLabel), 0);
		TestEqual(TEXT("first actor survives the first Undo"), CountLabeled(TEXT("NSAI_DW_PlaceTest")), 1);
		if (TestTrue(TEXT("Undo first placement"), GEditor->UndoTransaction()))
		{
			TestEqual(TEXT("first actor removed by Undo"), CountLabeled(TEXT("NSAI_DW_PlaceTest")), 0);
			if (TestTrue(TEXT("Redo first placement"), GEditor->RedoTransaction()))
			{
				TestEqual(TEXT("actor restored by Redo"), CountLabeled(TEXT("NSAI_DW_PlaceTest")), 1);
				for (TActorIterator<AActor> It(World); It; ++It)
				{
					if (It->GetActorLabel() == TEXT("NSAI_DW_PlaceTest"))
					{
						UInstancedSkinnedMeshComponent* Restored = Cast<UInstancedSkinnedMeshComponent>(It->GetRootComponent());
						TestTrue(TEXT("Redo restores the component and instances"), Restored && Restored->GetInstanceCount() == 3);
					}
				}
			}
		}
	}
	return true;
}

// ---------------------------------------------------------------------------
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDynamicWindLuaAssetVerbsTest, "NeoStack.DynamicWind.LuaAssetVerbs", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FDynamicWindLuaAssetVerbsTest::RunTest(const FString& Parameters)
{
	if (!PluginReady(*this))
	{
		return true;
	}
	FConvertedFixture Fixture;
	const bool bConverted = BuildConvertedFixture(Fixture);
	ON_SCOPE_EXIT { DropConvertedFixture(Fixture); };
	if (!TestTrue(TEXT("synthetic fixture converts"), bConverted))
	{
		AddError(Fixture.Error);
		return false;
	}
	sol::state Lua;
	Lua.open_libraries(sol::lib::base, sol::lib::string, sol::lib::math);
	FLuaSessionData Session;
	NSAIDynamicWindExtension::BindDynamicWindLua(Lua, Session);
	Lua["mesh"] = TCHAR_TO_UTF8(*Fixture.Result.SkeletalMesh->GetPathName());
	Lua["static_mesh"] = TCHAR_TO_UTF8(*Fixture.StaticMesh->GetPathName());
	Lua["texture"] = TCHAR_TO_UTF8(*Fixture.Texture->GetPathName());
	Lua["output2"] = TCHAR_TO_UTF8(*UniqueOutputPath(TEXT("SK_LuaConvert")));
	if (!RunLua(*this, Lua, Session,
		"local d = dynamic_wind_skeletal_data(mesh)\n"
		"assert(d.ok == true and d.present == false, 'no wind data before import')\n"
		"local bad = dynamic_wind_import(mesh, {joints={{joint='Nope', group=0}}})\n"
		"assert(bad.ok == false and bad.unknown_joints[1] == 'Nope', 'unknown joint listed')\n"
		"assert(dynamic_wind_import(mesh, {}).ok == false, 'one of file/joints/auto_groups required')\n"
		"assert(dynamic_wind_import(mesh, {auto_groups=true, joints={}}).ok == false, 'exactly one source')\n"
		"local imp = dynamic_wind_import(mesh, {auto_groups=true})\n"
		"assert(imp.ok == true and imp.enabled == true and imp.group_count >= 1 and imp.assigned_bones == 1, 'auto groups import: ' .. tostring(imp.error))\n"
		"d = dynamic_wind_skeletal_data(mesh)\n"
		"assert(d.present == true and d.enabled == true and d.hash_nonzero == true, 'skeletal data read back')\n"
		"assert(d.group_bones[1].bones[1] == 'Trunk', 'trunk bone assigned to group 0: ' .. tostring(d.group_bones[1].bones[1]))\n"
		"assert(d.simulation_groups[1].is_trunk == true, 'group 0 is trunk')\n"
		"local e = dynamic_wind_set_skeletal_data(mesh, {enabled=false, gust_attenuation=0.3})\n"
		"assert(e.ok == true and e.enabled == false and math.abs(e.gust_attenuation - 0.3) < 1e-6, 'set skeletal data')\n"
		"assert(dynamic_wind_set_skeletal_data(mesh, {simulation_groups={{influence=2}}}).ok == false, 'influence 2 refused')\n"
		"assert(dynamic_wind_set_skeletal_data(mesh, {bogus=true}).ok == false, 'typo refused')\n"
		"assert(dynamic_wind_convert(static_mesh, texture, {output=output2}).ok == false, 'uv_index required')\n"
		"assert(dynamic_wind_convert(static_mesh, texture, {uv_index=1}).ok == false, 'output required')\n"
		"local c = dynamic_wind_convert(static_mesh, texture, {uv_index=1, output=output2})\n"
		"assert(c.ok == true and c.bone_count == 2 and c.bones.trunks == 1, 'lua convert: ' .. tostring(c.error))\n"
		"assert(dynamic_wind_convert(static_mesh, texture, {uv_index=1, output=output2}).ok == false, 'existing output refused')\n"))
	{
		return false;
	}
	// Drop the second conversion's objects.
	const FString Output2 = UTF8_TO_TCHAR(Lua["output2"].get<std::string>().c_str());
	DropAsset(FindObject<USkeletalMesh>(nullptr, *(Output2 + TEXT(".") + FPackageName::GetLongPackageAssetName(Output2))));
	DropAsset(FindObject<USkeleton>(nullptr, *(Output2 + TEXT("_Skeleton.") + FPackageName::GetLongPackageAssetName(Output2) + TEXT("_Skeleton"))));
	return true;
}

#endif // WITH_NSAI_DYNAMICWIND_INTEGRATION && WITH_DEV_AUTOMATION_TESTS
