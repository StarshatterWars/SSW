// Copyright 2026 Betide Studio. All Rights Reserved.
//
// Undo / rollback coverage for the Paper 2D level-actor verbs
// (grouped_sprite_add / update / remove / clear in LuaBinding_PaperLevelActor.cpp).
// Every verb runs through the real Lua surface (one execute_script transaction
// per FNeoLuaState::ExecuteSyncBlocking call), then GEditor->UndoTransaction
// must restore the exact pre-write instance state. Also pins the partial-update
// contract: a location-only update keeps the instance's rotation and scale.
//
// Fixture: a spawned actor carrying a UPaperGroupedSpriteComponent plus an
// in-memory UPaperSprite under /Game/_BindingTests (never saved to disk).

#ifndef WITH_NSAI_PAPER2D_INTEGRATION
#define WITH_NSAI_PAPER2D_INTEGRATION 0
#endif
#if WITH_NSAI_PAPER2D_INTEGRATION && WITH_DEV_AUTOMATION_TESTS

#include "AssetRegistry/AssetRegistryModule.h"
#include "Editor.h"
#include "Editor/TransBuffer.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Lua/NeoLuaState.h"
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "Misc/ScopeExit.h"
#include "Modules/ModuleManager.h"
#include "ObjectTools.h"
#include "PaperGroupedSpriteComponent.h"
#include "PaperSprite.h"
#include "UObject/Package.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FNeoStackPaper2DGroupedSpriteUndoTest,
	"NeoStack.Paper2D.GroupedSpriteUndoAndPartialUpdate",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNeoStackPaper2DGroupedSpriteUndoTest::RunTest(const FString& Parameters)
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
	if (!FModuleManager::Get().IsModuleLoaded(TEXT("Paper2D")))
	{
		AddWarning(TEXT("Not exercised: Paper2D plugin is not loaded"));
		return true;
	}
	UWorld* World = GEditor->GetEditorWorldContext().World();
	if (!World)
	{
		AddWarning(TEXT("Not exercised: no editor world"));
		return true;
	}

	// --- Fixture: an in-memory sprite asset the Lua verbs can resolve by path. ---
	const FString Suffix = FGuid::NewGuid().ToString(EGuidFormats::Digits);
	const FString SpriteName = TEXT("PS_GroupedUndo_") + Suffix;
	const FString SpritePackagePath = TEXT("/Game/_BindingTests/") + SpriteName;
	UPackage* SpritePackage = CreatePackage(*SpritePackagePath);
	UPaperSprite* Sprite = NewObject<UPaperSprite>(SpritePackage, *SpriteName, RF_Public | RF_Standalone | RF_Transactional);
	if (!TestNotNull(TEXT("sprite fixture"), Sprite))
	{
		return false;
	}
	FAssetRegistryModule::AssetCreated(Sprite);
	SpritePackage->SetDirtyFlag(false);
	const FString SpriteObjectPath = SpritePackagePath + TEXT(".") + SpriteName;

	// --- Fixture: a transactional actor with a grouped sprite component. ---
	FActorSpawnParameters SpawnParams;
	SpawnParams.ObjectFlags = RF_Transactional;
	AActor* Actor = World->SpawnActor<AActor>(AActor::StaticClass(), FTransform::Identity, SpawnParams);
	if (!TestNotNull(TEXT("actor fixture"), Actor))
	{
		return false;
	}
	const FString Label = TEXT("NSAI_GroupedUndo_") + Suffix;
	Actor->SetActorLabel(Label);
	UPaperGroupedSpriteComponent* Grouped = NewObject<UPaperGroupedSpriteComponent>(Actor, NAME_None, RF_Transactional);
	Actor->AddInstanceComponent(Grouped);
	Actor->SetRootComponent(Grouped);
	Grouped->RegisterComponent();

	ON_SCOPE_EXIT
	{
		if (GEditor->IsTransactionActive())
		{
			AddWarning(TEXT("fixtures left in place: an editor transaction is still active"));
			return;
		}
		if (IsValid(Actor) && World)
		{
			World->DestroyActor(Actor);
		}
		if (UPaperSprite* Live = FindObject<UPaperSprite>(nullptr, *SpriteObjectPath))
		{
			TWeakObjectPtr<UPackage> WeakPackage = Live->GetPackage();
			ObjectTools::DeleteSingleObject(Live, false);
			if (UPackage* LivePackage = WeakPackage.Get())
			{
				LivePackage->SetDirtyFlag(false);
			}
		}
	};

	auto Run = [this, &Label, &SpriteObjectPath](const TCHAR* Script) -> FScriptResult
	{
		const FString Code = FString::Printf(TEXT("local label = \"%s\"\nlocal sprite = \"%s\"\n%s"), *Label, *SpriteObjectPath, Script);
		FScriptResult Result = FNeoLuaState::ExecuteSyncBlocking(Code);
		if (!Result.bSuccess)
		{
			AddError(FString::Printf(TEXT("script failed: %s\n%s"), *Result.Error, *FString::Join(Result.Trace, TEXT("\n"))));
		}
		return Result;
	};
	auto InstanceTransform = [Grouped](int32 Index, FTransform& Out) -> bool
	{
		return Grouped->GetInstanceTransform(Index, Out, /*bWorldSpace=*/ false);
	};
	auto UndoId = [this]() { return GEditor->Trans->GetUndoContext(false).TransactionId; };

	// 1. add: location 100, yaw 45, uniform scale 2.
	const FGuid BeforeAdd = UndoId();
	FScriptResult AddResult = Run(TEXT(R"LUA(
local index = grouped_sprite_add(label, { sprite = sprite, location = { x = 100 }, rotation = { yaw = 45 }, scale = { x = 2, y = 2, z = 2 } })
if index == nil then return "add-failed" end
return tostring(index)
)LUA"));
	TestEqual(TEXT("add returns instance 0"), AddResult.ReturnValue, FString(TEXT("0")));
	TestEqual(TEXT("add creates one instance"), Grouped->GetInstanceCount(), 1);
	TestTrue(TEXT("add produced an undo record"), UndoId() != BeforeAdd);
	FTransform Added;
	if (!TestTrue(TEXT("added instance is readable"), InstanceTransform(0, Added)))
	{
		return false;
	}
	TestTrue(TEXT("add applied location"), FMath::IsNearlyEqual(Added.GetLocation().X, 100.0, 0.01));
	TestTrue(TEXT("add applied rotation"), FMath::IsNearlyEqual(Added.Rotator().Yaw, 45.0, 0.01));
	TestTrue(TEXT("add applied scale"), Added.GetScale3D().Equals(FVector(2.0), 0.001));

	// 2. partial update: location.x only — rotation, scale and the other axes must survive.
	const FGuid BeforeUpdate = UndoId();
	Run(TEXT(R"LUA(
if not grouped_sprite_update(label, 0, { location = { x = 50 } }) then return "update-failed" end
return "ok"
)LUA"));
	FTransform Updated;
	if (!TestTrue(TEXT("updated instance is readable"), InstanceTransform(0, Updated)))
	{
		return false;
	}
	TestTrue(TEXT("partial update moved x"), FMath::IsNearlyEqual(Updated.GetLocation().X, 50.0, 0.01));
	TestTrue(TEXT("partial update kept y/z"), FMath::IsNearlyZero(Updated.GetLocation().Y, 0.01) && FMath::IsNearlyZero(Updated.GetLocation().Z, 0.01));
	TestTrue(TEXT("partial update kept rotation"), FMath::IsNearlyEqual(Updated.Rotator().Yaw, 45.0, 0.01));
	TestTrue(TEXT("partial update kept scale"), Updated.GetScale3D().Equals(FVector(2.0), 0.001));
	TestTrue(TEXT("update produced an undo record"), UndoId() != BeforeUpdate);

	// 3. refused update (unknown key): nothing written, no new undo record.
	const FGuid BeforeRefused = UndoId();
	FScriptResult Refused = Run(TEXT(R"LUA(
local r = grouped_sprite_update(label, 0, { locaton = { x = 999 } })
return r == nil and "refused" or "accepted"
)LUA"));
	TestEqual(TEXT("unknown key is refused"), Refused.ReturnValue, FString(TEXT("refused")));
	FTransform AfterRefused;
	InstanceTransform(0, AfterRefused);
	TestTrue(TEXT("refused update wrote nothing"), FMath::IsNearlyEqual(AfterRefused.GetLocation().X, 50.0, 0.01));
	TestTrue(TEXT("refused update left no undo record"), UndoId() == BeforeRefused);

	// 4. Undo the update: location back to 100, everything else unchanged.
	TestTrue(TEXT("undo update succeeds"), GEditor->UndoTransaction(false));
	FTransform AfterUndo;
	if (!TestTrue(TEXT("instance survives undo of update"), InstanceTransform(0, AfterUndo)))
	{
		return false;
	}
	TestTrue(TEXT("undo restores location"), FMath::IsNearlyEqual(AfterUndo.GetLocation().X, 100.0, 0.01));
	TestTrue(TEXT("undo keeps rotation"), FMath::IsNearlyEqual(AfterUndo.Rotator().Yaw, 45.0, 0.01));
	TestTrue(TEXT("undo keeps scale"), AfterUndo.GetScale3D().Equals(FVector(2.0), 0.001));

	// 5. Undo the add: back to an empty component.
	TestTrue(TEXT("undo add succeeds"), GEditor->UndoTransaction(false));
	TestEqual(TEXT("undo add removes the instance"), Grouped->GetInstanceCount(), 0);

	// 6. remove + undo, clear + undo.
	Run(TEXT(R"LUA(
if grouped_sprite_add(label, { sprite = sprite }) == nil then return "add-failed" end
if grouped_sprite_add(label, { sprite = sprite, location = { x = 10 } }) == nil then return "add-failed" end
return "ok"
)LUA"));
	TestEqual(TEXT("two instances before remove"), Grouped->GetInstanceCount(), 2);
	Run(TEXT(R"LUA(
if not grouped_sprite_remove(label, 0) then return "remove-failed" end
return "ok"
)LUA"));
	TestEqual(TEXT("remove drops one instance"), Grouped->GetInstanceCount(), 1);
	TestTrue(TEXT("undo remove succeeds"), GEditor->UndoTransaction(false));
	TestEqual(TEXT("undo remove restores the instance"), Grouped->GetInstanceCount(), 2);

	Run(TEXT(R"LUA(
if not grouped_sprite_clear(label) then return "clear-failed" end
return "ok"
)LUA"));
	TestEqual(TEXT("clear empties the component"), Grouped->GetInstanceCount(), 0);
	TestTrue(TEXT("undo clear succeeds"), GEditor->UndoTransaction(false));
	TestEqual(TEXT("undo clear restores both instances"), Grouped->GetInstanceCount(), 2);

	TestFalse(TEXT("no transaction left open"), GEditor->IsTransactionActive());
	return true;
}

#endif // WITH_NSAI_PAPER2D_INTEGRATION && WITH_DEV_AUTOMATION_TESTS
