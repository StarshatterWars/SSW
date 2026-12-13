// Copyright 2026 Betide Studio. All Rights Reserved.
//
// Nested-transaction test for fracture_append_static_mesh (LuaBinding_ChaosFracture.cpp):
// both post-Modify refusals must leave a caller's outer transaction alive and
// its earlier edit undoable. The engine conversion cannot be made to fail
// safely from a fixture (an empty UStaticMesh crashes inside
// GetMaxResMeshDescriptionWithNormalsAndTangents, GeometryCollectionEngine
// Conversion.cpp:513-538), so the branches are reached through the dev-only
// injection hook (NSAIChaosFractureExtension::TestSupport).

#ifndef WITH_NSAI_CHAOSFRACTURE_INTEGRATION
#define WITH_NSAI_CHAOSFRACTURE_INTEGRATION 0
#endif
#if WITH_NSAI_CHAOSFRACTURE_INTEGRATION && WITH_DEV_AUTOMATION_TESTS

#include "ChaosFractureExtensionBinding.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "Editor.h"
#include "Editor/TransBuffer.h"
#include "Engine/StaticMesh.h"
#include "GeometryCollection/GeometryCollection.h"
#include "GeometryCollection/GeometryCollectionObject.h"
#include "Lua/LuaBindingRegistry.h"
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "Misc/ITransaction.h"
#include "Misc/ScopeExit.h"
#include "ObjectTools.h"
#include "ScopedTransaction.h"
#include "UObject/Package.h"

#define SOL_ALL_SAFETIES_ON 1
#include <sol/sol.hpp>

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FNeoStackChaosFractureNestedRefusalTest,
	"NeoStack.ChaosFracture.NestedRefusalPreservesOuter",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNeoStackChaosFractureNestedRefusalTest::RunTest(const FString& Parameters)
{
	using namespace NSAIChaosFractureExtension;

	if (!GEditor || !GEditor->Trans)
	{
		AddWarning(TEXT("Not exercised: GEditor / transaction buffer unavailable"));
		return true;
	}
	if (GEditor->IsTransactionActive() || GUndo)
	{
		AddWarning(TEXT("Not exercised: another editor transaction is active"));
		return true;
	}
	UStaticMesh* Cube = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
	if (!Cube)
	{
		AddWarning(TEXT("Not exercised: /Engine/BasicShapes/Cube is unavailable"));
		return true;
	}

	// Self-seeding fixture: an in-memory, empty Geometry Collection asset.
	const FString Name = TEXT("GC_NestedProbe_") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
	const FString Path = TEXT("/Game/_BindingTests/") + Name;
	UPackage* Package = CreatePackage(*Path);
	UGeometryCollection* GC = NewObject<UGeometryCollection>(Package, *Name, RF_Public | RF_Standalone | RF_Transactional);
	if (!TestNotNull(TEXT("geometry collection fixture"), GC))
	{
		return false;
	}
	FAssetRegistryModule::AssetCreated(GC);
	Package->SetDirtyFlag(false);
	ON_SCOPE_EXIT
	{
		TestSupport::SetAppendFailureForTest(0);
		if (UGeometryCollection* Live = FindObject<UGeometryCollection>(nullptr, *(Path + TEXT(".") + Name)))
		{
			TWeakObjectPtr<UPackage> WeakPackage = Live->GetPackage();
			ObjectTools::DeleteSingleObject(Live, false);
			if (UPackage* LivePackage = WeakPackage.Get())
			{
				LivePackage->SetDirtyFlag(false);
			}
		}
	};

	FLuaSessionData Session;
	sol::state Lua;
	Lua.open_libraries(sol::lib::base, sol::lib::string, sol::lib::table, sol::lib::math);
	BindChaosFractureLua(Lua, Session);
	if (!Lua["fracture_append_static_mesh"].valid())
	{
		AddWarning(TEXT("Not exercised: FractureEngine module not loaded, fracture verbs unbound"));
		return true;
	}
	Lua["probe_path"] = TCHAR_TO_UTF8(*Path);

	auto Append = [this, &Lua](bool& bOutAdded) -> bool
	{
		sol::protected_function_result Result = Lua.safe_script(
			"local r = fracture_append_static_mesh(probe_path, { static_mesh = '/Engine/BasicShapes/Cube.Cube' })\n"
			"return r ~= nil and (r.added_transforms or 0) > 0", sol::script_pass_on_error);
		if (!Result.valid())
		{
			sol::error Error = Result;
			AddError(FString::Printf(TEXT("fracture_append_static_mesh failed: %s"), UTF8_TO_TCHAR(Error.what())));
			return false;
		}
		bOutAdded = Result.get<bool>(0);
		return true;
	};
	auto Transforms = [GC]() -> int32
	{
		const FGeometryCollection* Collection = GC->GetGeometryCollection().Get();
		return Collection ? Collection->NumElements(FGeometryCollection::TransformGroup) : -1;
	};

	const bool bOriginalClustering = GC->EnableClustering;
	const int32 TransformsBeforeOuter = Transforms();
	const int32 MaterialsBeforeOuter = GC->Materials.Num();
	const FGuid HistoryBefore = GEditor->Trans->GetUndoContext(false).TransactionId;
	{
		FScopedTransaction Outer(FText::FromString(TEXT("NeoStack outer geometry collection edit")));
		GC->Modify();
		GC->EnableClustering = !bOriginalClustering;
		const FGuid OuterId = GUndo ? GUndo->GetContext().TransactionId : FGuid();
		auto CheckOuter = [this, OuterId, GC, bOriginalClustering](const TCHAR* Step)
		{
			TestTrue(FString::Printf(TEXT("%s: outer transaction survives"), Step), GEditor->IsTransactionActive());
			if (const UTransBuffer* Buffer = Cast<UTransBuffer>(GEditor->Trans))
			{
				TestEqual(FString::Printf(TEXT("%s: outer is the only active transaction"), Step), Buffer->ActiveCount, 1);
			}
			TestTrue(FString::Printf(TEXT("%s: outer transaction identity unchanged"), Step),
				GUndo && GUndo->GetContext().TransactionId == OuterId);
			TestTrue(FString::Printf(TEXT("%s: earlier outer edit preserved"), Step), GC->EnableClustering == !bOriginalClustering);
		};

		// Stage 1: conversion refused before anything was written.
		bool bAdded = true;
		TestSupport::SetAppendFailureForTest(1);
		bool bRan = Append(bAdded);
		TestSupport::SetAppendFailureForTest(0);
		if (!bRan) return false;
		TestFalse(TEXT("injected conversion failure is refused"), bAdded);
		TestEqual(TEXT("refused append writes no transforms"), Transforms(), 0);
		CheckOuter(TEXT("append stage 1"));

		// Stage 2: collection lost after a successful append. The geometry is
		// retained inside the outer record (documented); the outer must survive
		// and its Undo must take the managed arrays back with it (asserted
		// after the outer scope closes).
		TestSupport::SetAppendFailureForTest(2);
		bRan = Append(bAdded);
		TestSupport::SetAppendFailureForTest(0);
		if (!bRan) return false;
		TestFalse(TEXT("injected post-append failure is refused"), bAdded);
		TestTrue(TEXT("refused post-append failure keeps the appended geometry in the outer record"), Transforms() > 0);
		CheckOuter(TEXT("append stage 2"));

		// A later nested append in the same outer transaction still works.
		if (!Append(bAdded)) return false;
		TestTrue(TEXT("later nested append succeeds"), bAdded);
		TestTrue(TEXT("nested append wrote transforms"), Transforms() > 0);
		CheckOuter(TEXT("append success"));
	}
	TestFalse(TEXT("outer scope closes cleanly"), GEditor->IsTransactionActive());
	TestTrue(TEXT("outer edit produced an undo record"),
		GEditor->Trans->GetUndoContext(false).TransactionId != HistoryBefore);
	TestTrue(TEXT("outer Undo succeeds after nested refusals"), GEditor->UndoTransaction(false));
	TestTrue(TEXT("outer Undo restores the clustering flag"), GC->EnableClustering == bOriginalClustering);
	// The managed arrays are part of the transaction record: under a
	// transacting archive UGeometryCollection::Serialize writes and reads
	// the FGeometryCollection itself (GeometryCollectionObject.cpp:1100-1128,
	// the IsSaving() && !IsTransacting() branch only skips the DDC cook), so
	// the geometry appended by the refused stage-2 call and by the later
	// nested append must both be gone after the outer Undo.
	TestEqual(TEXT("outer Undo restores the transform count (managed arrays)"), Transforms(), TransformsBeforeOuter);
	TestEqual(TEXT("outer Undo restores the material count"), GC->Materials.Num(), MaterialsBeforeOuter);
	return true;
}

#endif // WITH_NSAI_CHAOSFRACTURE_INTEGRATION && WITH_DEV_AUTOMATION_TESTS
