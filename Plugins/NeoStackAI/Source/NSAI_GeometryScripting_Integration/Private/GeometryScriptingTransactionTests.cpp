// Copyright 2026 Betide Studio. All Rights Reserved.
//
// geometry_create / geometry_boolean save a package from inside a Lua runner
// segment. The runner treats every save as a transaction checkpoint, so the
// save must reach it with only the runner's root transaction open. These tests
// drive the real runner (FNeoLuaState::ExecuteSyncBlocking), not a bare Lua
// state, because the bare state has no segment transaction to invalidate.

#ifndef WITH_NSAI_GEOMETRYSCRIPTING_INTEGRATION
#define WITH_NSAI_GEOMETRYSCRIPTING_INTEGRATION 0
#endif
#if WITH_NSAI_GEOMETRYSCRIPTING_INTEGRATION && WITH_DEV_AUTOMATION_TESTS

#include "Editor.h"
#include "Editor/TransBuffer.h"
#include "Engine/StaticMesh.h"
#include "HAL/FileManager.h"
#include "Lua/NeoLuaState.h"
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "Misc/PackageName.h"
#include "Misc/ScopeExit.h"
#include "ObjectTools.h"
#include "UObject/Package.h"

namespace
{
	int32 GeometryTestActiveTransactionCount()
	{
		const UTransBuffer* Buffer = GEditor ? Cast<UTransBuffer>(GEditor->Trans) : nullptr;
		return Buffer ? Buffer->ActiveCount : -1;
	}

	void GeometryTestDeleteSavedMesh(const FString& PackagePath)
	{
		const FString ObjectPath = PackagePath + TEXT(".") + FPackageName::GetLongPackageAssetName(PackagePath);
		if (UObject* Asset = StaticFindObject(UStaticMesh::StaticClass(), nullptr, *ObjectPath))
		{
			TArray<UObject*> Objects{ Asset };
			ObjectTools::ForceDeleteObjects(Objects, /*ShowConfirmation=*/false);
		}
		FString Filename;
		if (FPackageName::TryConvertLongPackageNameToFilename(
				PackagePath, Filename, FPackageName::GetAssetPackageExtension()))
		{
			IFileManager::Get().Delete(*Filename, /*RequireExists=*/false, /*EvenReadOnly=*/true, /*Quiet=*/true);
		}
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FNeoStackGeometrySaveKeepsRunnerUsableTest,
	"NeoStack.GeometryScripting.SaveInsideSegmentKeepsRunnerUsable",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNeoStackGeometrySaveKeepsRunnerUsableTest::RunTest(const FString& Parameters)
{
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

	const FString Suffix = FGuid::NewGuid().ToString(EGuidFormats::Digits).Left(8);
	const FString CreatePath = TEXT("/Game/__NeoStackTests/SM_GeoTxn_") + Suffix;
	const FString BooleanPath = TEXT("/Game/__NeoStackTests/SM_GeoTxnBool_") + Suffix;
	ON_SCOPE_EXIT
	{
		GeometryTestDeleteSavedMesh(CreatePath);
		GeometryTestDeleteSavedMesh(BooleanPath);
	};

	// A write before the save, the save, and a write after it, in one segment:
	// the save checkpoint must split the transaction and let the script finish.
	const FString Script = FString::Printf(TEXT(R"LUA(
local created = geometry_create({ type = "sphere", radius = 40, save = "%s" })
assert(created ~= nil, "geometry_create returned nil")
assert(created.saved == "%s", "geometry_create did not report the saved path")
local second = geometry_create({ type = "box", save = "%s" })
assert(second ~= nil, "second geometry_create returned nil")
return "saved"
)LUA"), *CreatePath, *CreatePath, *BooleanPath);

	const FScriptResult Result = FNeoLuaState::ExecuteSyncBlocking(Script);
	bool bGood = TestTrue(
		FString::Printf(TEXT("geometry_create with save completes inside a runner segment: %s"), *Result.Error),
		Result.bSuccess);
	bGood &= TestEqual(TEXT("script reached its return"), Result.ReturnValue, FString(TEXT("saved")));
	bGood &= TestFalse(TEXT("no editor transaction is left open after the segment"), GEditor->IsTransactionActive());
	bGood &= TestEqual(TEXT("transaction depth is back to zero"), GeometryTestActiveTransactionCount(), 0);

	// The regression: a later script must still be accepted by the runner.
	const FScriptResult Followup = FNeoLuaState::ExecuteSyncBlocking(TEXT("return 'still-usable'"));
	bGood &= TestTrue(
		FString::Printf(TEXT("the next script is accepted: %s"), *Followup.Error),
		Followup.bSuccess);
	bGood &= TestEqual(TEXT("follow-up script ran"), Followup.ReturnValue, FString(TEXT("still-usable")));
	return bGood;
}

#endif
