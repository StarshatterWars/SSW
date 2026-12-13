// Copyright 2026 Betide Studio. All Rights Reserved.
//
// hlod_configure_runtime_partition (LuaBinding_HLOD.cpp):
// the post-write refusal (engine failed to create the HLOD runtime partition)
// must compensate the HLODSetups array and must not cancel a caller's outer
// transaction. Needs a World Partition map whose runtime hash is a
// UWorldPartitionRuntimeHashSet; otherwise the test warns and passes.

#if WITH_DEV_AUTOMATION_TESTS

#include "AssetRegistry/AssetRegistryModule.h"
#include "Editor.h"
#include "Editor/TransBuffer.h"
#include "Engine/Level.h"
#include "Engine/World.h"
#include "Lua/LuaBindingRegistry.h"
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "Misc/ITransaction.h"
#include "Misc/ScopeExit.h"
#include "ObjectTools.h"
#include "ScopedTransaction.h"
#include "UObject/Package.h"
#include "WorldPartition/HLOD/HLODLayer.h"
#include "WorldPartition/RuntimeHashSet/WorldPartitionRuntimeHashSet.h"
#include "WorldPartition/WorldPartition.h"

#define SOL_ALL_SAFETIES_ON 1
#include <sol/sol.hpp>

// Defined in LuaBinding_HLOD.cpp (dev/test builds only).
extern int32 GHLODRuntimePartitionFailureStage;

namespace
{
	const FLuaBinding* FindHLODLuaBinding()
	{
		for (const FLuaBinding& Binding : FLuaBindingRegistry::Get().GetAll())
		{
			if (Binding.Name.Equals(TEXT("HLOD"), ESearchCase::IgnoreCase))
			{
				return &Binding;
			}
		}
		return nullptr;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FNeoStackHLODNestedRuntimePartitionRefusalTest,
	"NeoStack.HLOD.NestedRuntimePartitionRefusalPreservesOuter",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNeoStackHLODNestedRuntimePartitionRefusalTest::RunTest(const FString& Parameters)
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
	UWorld* World = GEditor->GetEditorWorldContext().World();
	if (!World || GEditor->PlayWorld)
	{
		AddWarning(TEXT("Not exercised: no idle editor world"));
		return true;
	}
	UWorldPartition* WorldPartition = World->GetWorldPartition();
	UWorldPartitionRuntimeHashSet* HashSet = WorldPartition
		? Cast<UWorldPartitionRuntimeHashSet>(WorldPartition->RuntimeHash)
		: nullptr;
	if (!HashSet)
	{
		AddWarning(TEXT("Not exercised: current map does not use WorldPartitionRuntimeHashSet (no RuntimeHashSet world fixture)"));
		return true;
	}
	const FLuaBinding* HLOD = FindHLODLuaBinding();
	if (!HLOD || !HLOD->Bind.IsBound())
	{
		AddWarning(TEXT("Not exercised: HLOD Lua binding is not registered"));
		return true;
	}

	// Fixtures: an in-memory HLOD layer asset and a probe actor for the outer edit.
	const FString Suffix = FGuid::NewGuid().ToString(EGuidFormats::Digits);
	const FString LayerName = TEXT("HLOD_NestedProbe_") + Suffix;
	UPackage* LayerPackage = CreatePackage(*(TEXT("/Game/_BindingTests/") + LayerName));
	UHLODLayer* Layer = NewObject<UHLODLayer>(LayerPackage, *LayerName, RF_Public | RF_Standalone | RF_Transactional);
	if (!TestNotNull(TEXT("HLOD layer fixture"), Layer))
	{
		return false;
	}
	FAssetRegistryModule::AssetCreated(Layer);
	LayerPackage->SetDirtyFlag(false);
	const FString LayerPath = Layer->GetPathName();

	UPackage* LevelPackage = World->PersistentLevel->GetPackage();
	const bool bLevelDirty = LevelPackage->IsDirty();
	const bool bWorldDirty = World->GetOutermost()->IsDirty();
	AActor* Actor = World->SpawnActor<AActor>();
	if (!TestNotNull(TEXT("probe actor spawns"), Actor))
	{
		return false;
	}
	const FString SetupName = TEXT("NSAI_NestedProbe_") + Suffix;
	ON_SCOPE_EXIT
	{
		GHLODRuntimePartitionFailureStage = 0;
		if (IsValid(Actor) && !Actor->IsActorBeingDestroyed())
		{
			UPackage* ActorPackage = Actor->GetPackage();
			if (World->EditorDestroyActor(Actor, true) && ActorPackage != LevelPackage)
			{
				ActorPackage->SetDirtyFlag(false);
			}
		}
		LevelPackage->SetDirtyFlag(bLevelDirty);
		World->GetOutermost()->SetDirtyFlag(bWorldDirty);
		if (UHLODLayer* Live = FindObject<UHLODLayer>(nullptr, *LayerPath))
		{
			TWeakObjectPtr<UPackage> WeakPackage = Live->GetPackage();
			ObjectTools::DeleteSingleObject(Live, false);
			if (UPackage* LivePackage = WeakPackage.Get())
			{
				LivePackage->SetDirtyFlag(false);
			}
		}
	};
	const FString OriginalLabel = Actor->GetActorLabel();

	FLuaSessionData Session;
	sol::state Lua;
	Lua.open_libraries(sol::lib::base, sol::lib::string, sol::lib::table, sol::lib::math);
	HLOD->Bind.Execute(Lua, Session);
	Lua["probe_layer"] = TCHAR_TO_UTF8(*LayerPath);
	Lua["probe_setup"] = TCHAR_TO_UTF8(*SetupName);

	auto CountSetups = [this, &Lua](int32& OutCount) -> bool
	{
		sol::protected_function_result Result = Lua.safe_script(
			"local n = 0\n"
			"for _, partition in ipairs(hlod_get_runtime_partitions() or {}) do\n"
			"  n = n + #(partition.setups or {})\n"
			"end\n"
			"return n", sol::script_pass_on_error);
		if (!Result.valid())
		{
			sol::error Error = Result;
			AddError(FString::Printf(TEXT("hlod_get_runtime_partitions failed: %s"), UTF8_TO_TCHAR(Error.what())));
			return false;
		}
		OutCount = Result.get<int32>(0);
		return true;
	};
	auto Configure = [this, &Lua](bool bRemove, bool& bOutSucceeded) -> bool
	{
		sol::protected_function_result Result = Lua.safe_script(bRemove
			? "return hlod_configure_runtime_partition({ setup_name = probe_setup, remove = true }) ~= nil"
			: "return hlod_configure_runtime_partition({ setup_name = probe_setup, layers = { probe_layer }, loading_range = 12345 }) ~= nil",
			sol::script_pass_on_error);
		if (!Result.valid())
		{
			sol::error Error = Result;
			AddError(FString::Printf(TEXT("hlod_configure_runtime_partition failed: %s"), UTF8_TO_TCHAR(Error.what())));
			return false;
		}
		bOutSucceeded = Result.get<bool>(0);
		return true;
	};

	int32 SetupsBefore = 0;
	if (!CountSetups(SetupsBefore))
	{
		return false;
	}

	const FGuid HistoryBefore = GEditor->Trans->GetUndoContext(false).TransactionId;
	{
		FScopedTransaction Outer(FText::FromString(TEXT("NeoStack outer edit before HLOD partition")));
		Actor->Modify();
		Actor->SetActorLabel(TEXT("NeoStackHLODOuterEdit"));
		const FGuid OuterId = GUndo ? GUndo->GetContext().TransactionId : FGuid();

		// Injected post-write failure: the setup was appended, the runtime
		// partition creation is skipped (injection runs before
		// CreateHLODRuntimePartition so no orphan URuntimePartition is left
		// behind), the verb must remove the setup and keep the outer
		// transaction alive.
		GHLODRuntimePartitionFailureStage = 1;
		bool bConfigured = true;
		const bool bRan = Configure(false, bConfigured);
		GHLODRuntimePartitionFailureStage = 0;
		if (!bRan)
		{
			return false;
		}
		TestFalse(TEXT("injected partition failure is refused"), bConfigured);
		int32 SetupsAfterRefusal = -1;
		if (CountSetups(SetupsAfterRefusal))
		{
			TestEqual(TEXT("refused configure leaves no HLOD setup behind"), SetupsAfterRefusal, SetupsBefore);
		}
		TestTrue(TEXT("outer transaction survives the nested refusal"), GEditor->IsTransactionActive());
		if (const UTransBuffer* Buffer = Cast<UTransBuffer>(GEditor->Trans))
		{
			TestEqual(TEXT("outer transaction is the only active one"), Buffer->ActiveCount, 1);
		}
		TestTrue(TEXT("outer transaction identity unchanged"), GUndo && GUndo->GetContext().TransactionId == OuterId);
		TestEqual(TEXT("earlier outer edit preserved"), Actor->GetActorLabel(), FString(TEXT("NeoStackHLODOuterEdit")));

		// A later nested configure + remove in the same outer transaction still works.
		bool bCreated = false;
		if (Configure(false, bCreated))
		{
			TestTrue(TEXT("later nested configure succeeds"), bCreated);
			int32 SetupsAfterCreate = -1;
			if (bCreated && CountSetups(SetupsAfterCreate))
			{
				TestEqual(TEXT("nested configure adds one HLOD setup"), SetupsAfterCreate, SetupsBefore + 1);
			}
			bool bRemoved = false;
			if (bCreated && Configure(true, bRemoved))
			{
				TestTrue(TEXT("nested remove succeeds"), bRemoved);
			}
		}
		TestTrue(TEXT("outer transaction still active after nested writes"), GEditor->IsTransactionActive());
	}
	TestFalse(TEXT("outer scope closes cleanly"), GEditor->IsTransactionActive());
	TestTrue(TEXT("outer edit produced an undo record"),
		GEditor->Trans->GetUndoContext(false).TransactionId != HistoryBefore);
	TestTrue(TEXT("outer Undo succeeds after the nested refusal"), GEditor->UndoTransaction(false));
	TestEqual(TEXT("outer Undo restores the original label"), Actor->GetActorLabel(), OriginalLabel);
	int32 SetupsAfterUndo = -1;
	if (CountSetups(SetupsAfterUndo))
	{
		TestEqual(TEXT("outer Undo leaves the HLOD setups as before"), SetupsAfterUndo, SetupsBefore);
	}
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
