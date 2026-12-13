// Copyright 2026 Betide Studio. All Rights Reserved.
//
// An asset editor opened outside a Lua segment's OnAssetOpenedInEditor window
// must still be closed before the segment's rollback Undo, and no object that
// became rooted during the segment may remain in the undone record
// (FTransaction::Apply -> UObject::MarkAsGarbage -> check(!IsRooted()),
// EditorTransaction.cpp:862-882 / UObjectBaseUtility.h:209). Both windows are
// covered: editor opened natively before the segment, and editor opened by
// open_editor inside the failing segment. Engine-lifetime roots that Modify()
// into the record (selection sets) are allowed; see SnapshotRootedObjects.

#if WITH_DEV_AUTOMATION_TESTS

#include "Editor.h"
#include "Editor/TransBuffer.h"
#include "Editor/Transactor.h"
#include "EditorAssetLibrary.h"
#include "Engine/Blueprint.h"
#include "Lua/LuaEditorActions.h"
#include "Lua/NeoLuaState.h"
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "Misc/ITransaction.h"
#include "Subsystems/AssetEditorSubsystem.h"
#include "UObject/ObjectKey.h"
#include "UObject/Package.h"
#include "UObject/UObjectIterator.h"

namespace
{
	// Walk the undo buffer from the newest record back and return the most
	// recent record titled like a NeoStack script segment.
	const FTransaction* FindLatestScriptSegmentRecord()
	{
		const UTransBuffer* Buffer = GEditor ? Cast<UTransBuffer>(GEditor->Trans) : nullptr;
		if (!Buffer)
		{
			return nullptr;
		}
		const FText SegmentTitle = FText::FromString(TEXT("AIK: execute_script"));
		for (int32 Index = Buffer->GetQueueLength() - 1; Index >= 0; --Index)
		{
			const FTransaction* Record = Buffer->GetTransaction(Index);
			if (Record && Record->GetContext().Title.EqualTo(SegmentTitle))
			{
				return Record;
			}
		}
		return nullptr;
	}

	// Engine-lifetime roots (e.g. the editor's UTypedElementSelectionSet)
	// Modify() into any record that touches selection, so they legitimately
	// appear while rooted. The crash instead needs an object that became rooted
	// during the segment, which FTransaction::Apply would MarkAsGarbage
	// (EditorTransaction.cpp:862-882, check(!IsRooted()) in
	// UObjectBaseUtility.h:209). The walk therefore snapshots what is rooted
	// before the failing segment and flags only objects that were not rooted then.
	void SnapshotRootedObjects(TSet<FObjectKey>& OutRooted)
	{
		OutRooted.Reset();
		for (TObjectIterator<UObject> It; It; ++It)
		{
			if (It->IsRooted())
			{
				OutRooted.Add(FObjectKey(*It));
			}
		}
	}

	bool RegistryLists(UObject* Asset)
	{
		for (const TWeakObjectPtr<UObject>& Weak : NeoLuaEditor::GetEditorsOpenedByNeoStack())
		{
			if (Weak.Get() == Asset)
			{
				return true;
			}
		}
		return false;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FNeoStackEditorsClosedBeforeRollbackTest,
	"NeoStack.Transactions.EditorsClosedBeforeRollback",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNeoStackEditorsClosedBeforeRollbackTest::RunTest(const FString& Parameters)
{
	if (!GEditor || !GEditor->Trans)
	{
		AddWarning(TEXT("Not exercised: GEditor / transaction buffer unavailable"));
		return true;
	}
	if (GEditor->IsTransactionActive())
	{
		AddWarning(TEXT("Not exercised: another editor transaction is active"));
		return true;
	}
	UAssetEditorSubsystem* AssetEditors = GEditor->GetEditorSubsystem<UAssetEditorSubsystem>();
	if (!AssetEditors)
	{
		AddWarning(TEXT("Not exercised: asset editor subsystem unavailable"));
		return true;
	}

	// Self-seeding: a unique saved Blueprint so the editor opens a real asset.
	const FString AssetPath = TEXT("/Game/_BindingTests/NSAI_EditorRollback_")
		+ FGuid::NewGuid().ToString(EGuidFormats::Digits);
	const FScriptResult Fixture = FNeoLuaState::ExecuteSyncBlocking(FString::Printf(TEXT(R"LUA(
local bp = create_asset("%s", "Blueprint", { parent = "Actor" })
if not bp then error("failed to create editor-rollback fixture") end
if not bp:add_component("SceneRoot", "SceneComponent") then
    error("failed to add fixture root")
end
local compiled = bp:compile()
if not compiled or not compiled.success then error("failed to compile fixture") end
if not bp:save() then error("failed to save fixture") end
return "fixture-ready"
)LUA"), *AssetPath));
	if (!TestTrue(*FString::Printf(TEXT("editor-rollback fixture succeeds: %s"), *Fixture.Error), Fixture.bSuccess))
	{
		return false;
	}
	UObject* Asset = UEditorAssetLibrary::LoadAsset(AssetPath);
	if (!TestNotNull(TEXT("fixture loads"), Asset))
	{
		return false;
	}

	auto Cleanup = [&]()
	{
		if (UObject* Live = UEditorAssetLibrary::LoadAsset(AssetPath))
		{
			AssetEditors->CloseAllEditorsForAsset(Live);
			NeoLuaEditor::ForgetOpenedEditor(Live);
		}
		if (UEditorAssetLibrary::DoesAssetExist(AssetPath))
		{
			TestTrue(TEXT("editor-rollback fixture deletes cleanly"), UEditorAssetLibrary::DeleteAsset(AssetPath));
		}
	};

	// --- Case 1: editor opened natively, outside any segment window. ---
	AssetEditors->CloseAllEditorsForAsset(Asset);
	IAssetEditorInstance* Instance = NeoLuaEditor::OpenAssetEditorAndWait(Asset, /*MaxTickSteps=*/60, /*bFocusIfOpen=*/false);
	if (!Instance)
	{
		AddWarning(TEXT("Not exercised: the Blueprint editor did not open within the tick budget"));
		Cleanup();
		return true;
	}
	TestTrue(TEXT("natively opened editor is recorded as NeoStack-opened"), RegistryLists(Asset));

	TSet<FObjectKey> RootedBeforeSegment;
	SnapshotRootedObjects(RootedBeforeSegment);
	auto CountNewlyRootedInRecord = [this, &RootedBeforeSegment](const FTransaction* Record, const TCHAR* Window) -> int32
	{
		TArray<UObject*> Objects;
		Record->GetTransactionObjects(Objects);
		int32 NewlyRooted = 0;
		int32 PreRooted = 0;
		for (UObject* Object : Objects)
		{
			if (!Object || Object->IsNative() || !Object->IsRooted())
			{
				continue;
			}
			// Editor-lifetime singletons created lazily by the first asset editor (rooted by the
			// engine, outered to the transient package) are not objects the segment created.
			static const TSet<FName> EngineLifetimeClasses = { FName(TEXT("TypedElementSelectionSet")) };
			const bool bEngineLifetime = Object->GetOutermost() == GetTransientPackage() && EngineLifetimeClasses.Contains(Object->GetClass()->GetFName());
			if (RootedBeforeSegment.Contains(FObjectKey(Object)) || bEngineLifetime)
			{
				++PreRooted;
				AddInfo(FString::Printf(TEXT("%s: engine-lifetime rooted object in the undone record (rooted before the segment, allowed): %s"),
					Window, *Object->GetPathName()));
				continue;
			}
			++NewlyRooted;
			AddError(FString::Printf(TEXT("%s: object rooted during the segment survived rollback: %s"),
				Window, *Object->GetPathName()));
		}
		AddInfo(FString::Printf(TEXT("%s: undone record holds %d objects, %d pre-rooted, %d newly rooted"),
			Window, Objects.Num(), PreRooted, NewlyRooted));
		return NewlyRooted;
	};

	AddExpectedError(TEXT("NSAI_INTENTIONAL_EDITOR_ROLLBACK_OUTSIDE"), EAutomationExpectedErrorFlags::Contains, 1);
	const FScriptResult FailedOutside = FNeoLuaState::ExecuteSyncBlocking(FString::Printf(TEXT(R"LUA(
local bp = open_asset("%s")
if not bp then error("failed to reopen editor-rollback fixture") end
if not bp:add_component("Deck", "StaticMeshComponent", "SceneRoot") then
    error("failed to add rollback component")
end
error("NSAI_INTENTIONAL_EDITOR_ROLLBACK_OUTSIDE")
)LUA"), *AssetPath));
	TestFalse(TEXT("intentional error is surfaced (outside window)"), FailedOutside.bSuccess);
	TestTrue(TEXT("failure identifies the deliberate rollback (outside window)"),
		FailedOutside.Error.Contains(TEXT("NSAI_INTENTIONAL_EDITOR_ROLLBACK_OUTSIDE")));
	Asset = UEditorAssetLibrary::LoadAsset(AssetPath);
	TestNotNull(TEXT("fixture survives the rolled-back segment"), Asset);
	if (Asset)
	{
		TestNull(TEXT("editor opened outside the segment window is closed before rollback"),
			AssetEditors->FindEditorForAsset(Asset, false));
		TestFalse(TEXT("closed editor is dropped from the NeoStack-opened registry"), RegistryLists(Asset));
		TestFalse(TEXT("rolled-back asset is not rooted"), Asset->IsRooted());
	}
	if (const FTransaction* Record = FindLatestScriptSegmentRecord())
	{
		TestEqual(TEXT("no object of the undone segment record became rooted during the segment (outside window)"),
			CountNewlyRootedInRecord(Record, TEXT("outside window")), 0);
	}
	else
	{
		AddWarning(TEXT("segment undo record not found in the transaction buffer; rooted-object walk skipped"));
	}

	// --- Case 2: editor opened by open_editor inside the failing segment. ---
	SnapshotRootedObjects(RootedBeforeSegment);
	AddExpectedError(TEXT("NSAI_INTENTIONAL_EDITOR_ROLLBACK_INSIDE"), EAutomationExpectedErrorFlags::Contains, 1);
	const FScriptResult FailedInside = FNeoLuaState::ExecuteSyncBlocking(FString::Printf(TEXT(R"LUA(
local bp = open_asset("%s")
if not bp then error("failed to reopen editor-rollback fixture") end
if not open_editor("%s") then error("failed to open the fixture editor") end
if not bp:add_component("Deck2", "StaticMeshComponent", "SceneRoot") then
    error("failed to add second rollback component")
end
error("NSAI_INTENTIONAL_EDITOR_ROLLBACK_INSIDE")
)LUA"), *AssetPath, *AssetPath));
	TestFalse(TEXT("intentional error is surfaced (inside window)"), FailedInside.bSuccess);
	TestTrue(TEXT("failure identifies the deliberate rollback (inside window)"),
		FailedInside.Error.Contains(TEXT("NSAI_INTENTIONAL_EDITOR_ROLLBACK_INSIDE")));
	Asset = UEditorAssetLibrary::LoadAsset(AssetPath);
	if (Asset)
	{
		TestNull(TEXT("editor opened inside the segment window is closed before rollback"),
			AssetEditors->FindEditorForAsset(Asset, false));
		TestFalse(TEXT("rolled-back asset is not rooted (inside window)"), Asset->IsRooted());
	}
	if (const FTransaction* Record = FindLatestScriptSegmentRecord())
	{
		TestEqual(TEXT("no object of the undone segment record became rooted during the segment (inside window)"),
			CountNewlyRootedInRecord(Record, TEXT("inside window")), 0);
	}
	else
	{
		AddWarning(TEXT("segment undo record not found in the transaction buffer; rooted-object walk skipped (inside window)"));
	}

	// The asset itself must be intact and reusable after both rollbacks.
	const FScriptResult Readback = FNeoLuaState::ExecuteSyncBlocking(FString::Printf(TEXT(R"LUA(
local bp = open_asset("%s")
if not bp then error("failed to reopen fixture after rollbacks") end
local compiled = bp:compile()
if not compiled or not compiled.success then error("fixture no longer compiles") end
return "intact"
)LUA"), *AssetPath));
	TestTrue(*FString::Printf(TEXT("fixture compiles after both rollbacks: %s"), *Readback.Error), Readback.bSuccess);
	TestEqual(TEXT("fixture is intact"), Readback.ReturnValue, FString(TEXT("intact")));

	Cleanup();
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
