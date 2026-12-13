// Copyright 2026 Betide Studio. All Rights Reserved.
//
// The Lua runner refuses to start a script while any editor transaction is
// active, so a transaction left open by one script blocks every later script
// until the editor restarts. These tests pin the rules that prevent that:
//
//   * a checkpoint requested while a binding's own nested scope is open is
//     deferred, not treated as a lost scope (a verb that saves a package while
//     its FScopedTransaction is alive, or an engine call that saves internally);
//   * a nested level leaked by native code is closed once the segment's C++
//     frames have unwound;
//   * a root transaction abandoned during the segment is finalized (committed,
//     never cancelled or undone), so its edits stay in the undo history;
//   * a refusal names the transaction that is open;
//   * the user-facing recovery call finalizes a leak and nothing else.
//
// Everything runs through the real runner (FNeoLuaState::ExecuteSyncBlocking);
// the probe verbs are registered for one invocation only and never ship.

#if WITH_DEV_AUTOMATION_TESTS

#include "AssetRegistry/AssetRegistryModule.h"
#include "Containers/Ticker.h"
#include "Editor.h"
#include "Editor/TransBuffer.h"
#include "Engine/Level.h"
#include "Engine/World.h"
#include "FileHelpers.h"
#include "GameFramework/Actor.h"
#include "HAL/FileManager.h"
#include "Lua/LuaBindingRegistry.h"
#include "Lua/NeoLuaState.h"
#include "Materials/Material.h"
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "Misc/ITransaction.h"
#include "Misc/PackageName.h"
#include "Misc/ScopeExit.h"
#include "ObjectTools.h"
#include "ScopedTransaction.h"
#include "UObject/Package.h"

#define SOL_ALL_SAFETIES_ON 1
#include <sol/sol.hpp>

namespace NeoLuaRunnerRecoveryTests
{
	int32 ActiveDepth()
	{
		const UTransBuffer* Buffer = GEditor ? Cast<UTransBuffer>(GEditor->Trans) : nullptr;
		return Buffer ? Buffer->ActiveCount : -1;
	}

	FGuid ActiveTransactionId()
	{
		return GUndo ? GUndo->GetContext().TransactionId : FGuid();
	}

	/** Spawns a throwaway actor whose label is the state every probe verb mutates. */
	struct FProbe
	{
		UWorld* World = nullptr;
		UPackage* LevelPackage = nullptr;
		bool bLevelDirty = false;
		AActor* Actor = nullptr;
		FString OriginalLabel;

		bool Create(FAutomationTestBase& Test)
		{
			if (!GEditor || !GEditor->Trans)
			{
				Test.AddWarning(TEXT("Not exercised: GEditor / transaction buffer unavailable"));
				return false;
			}
			if (GEditor->IsTransactionActive() || GUndo)
			{
				Test.AddWarning(TEXT("Not exercised: another editor transaction is active"));
				return false;
			}
			World = GEditor->GetEditorWorldContext().World();
			if (!World || GEditor->PlayWorld)
			{
				Test.AddWarning(TEXT("Not exercised: no idle editor world"));
				return false;
			}
			LevelPackage = World->PersistentLevel->GetPackage();
			bLevelDirty = LevelPackage->IsDirty();
			Actor = World->SpawnActor<AActor>();
			if (!Test.TestNotNull(TEXT("probe actor spawns"), Actor))
			{
				return false;
			}
			OriginalLabel = Actor->GetActorLabel();
			return true;
		}

		~FProbe()
		{
			// A failed expectation must never leave the editor blocked for the
			// rest of the automation run.
			FString Ignored;
			FNeoLuaState::FinalizeStrandedEditorTransaction(Ignored);
			if (IsValid(Actor) && !Actor->IsActorBeingDestroyed())
			{
				UPackage* ActorPackage = Actor->GetPackage();
				if (World->EditorDestroyActor(Actor, true) && ActorPackage != LevelPackage)
				{
					ActorPackage->SetDirtyFlag(false);
				}
			}
			if (LevelPackage)
			{
				LevelPackage->SetDirtyFlag(bLevelDirty);
			}
		}

		void SetLabel(const FString& Label) const
		{
			Actor->Modify();
			Actor->SetActorLabel(Label);
		}

		FString Label() const { return Actor->GetActorLabel(); }
	};

	/** Registers probe verbs for the lifetime of this object only. */
	struct FScopedProbeVerbs
	{
		FGuid RegistrationId;

		explicit FScopedProbeVerbs(FLuaBindingFunc Bind)
		{
			const FString Owner = TEXT("NeoLuaRunnerRecoveryTest_") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
			RegistrationId = FLuaBindingRegistry::Get().RegisterOwned(Owner, Owner, {}, MoveTemp(Bind)).RegistrationId;
		}

		~FScopedProbeVerbs()
		{
			FLuaBindingRegistry::Get().Unregister(RegistrationId);
		}

		bool IsValid() const { return RegistrationId.IsValid(); }
	};

	bool ExpectRunnerUsable(FAutomationTestBase& Test, const TCHAR* Context)
	{
		bool bGood = Test.TestFalse(
			FString::Printf(TEXT("%s: no editor transaction is left open"), Context),
			GEditor->IsTransactionActive());
		bGood &= Test.TestEqual(
			FString::Printf(TEXT("%s: transaction depth is zero"), Context), ActiveDepth(), 0);
		const FScriptResult Followup = FNeoLuaState::ExecuteSyncBlocking(TEXT("return 'still-usable'"));
		bGood &= Test.TestTrue(
			FString::Printf(TEXT("%s: the next script is accepted: %s"), Context, *Followup.Error),
			Followup.bSuccess && Followup.ReturnValue == TEXT("still-usable"));
		return bGood;
	}
}

// ─────────────────────────────────────────────────────────────────────────────
// A checkpoint under a binding's nested scope is deferred, then really happens.
// ─────────────────────────────────────────────────────────────────────────────

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FNeoLuaRunnerDeferredCheckpointTest,
	"NeoStack.Lua.Runner.CheckpointUnderNestedScopeIsDeferred",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNeoLuaRunnerDeferredCheckpointTest::RunTest(const FString& Parameters)
{
	using namespace NeoLuaRunnerRecoveryTests;
	FProbe Probe;
	if (!Probe.Create(*this))
	{
		return true;
	}

	bool bCheckpointAccepted = false;
	int32 DepthInsideVerb = -1;
	bool bRootUnchangedInsideVerb = false;
	FScopedProbeVerbs Verbs(FLuaBindingFunc::CreateLambda([&](sol::state& Lua, FLuaSessionData&)
	{
		Lua.set_function("__nstest_set_label", [&](const std::string& Label)
		{
			Probe.SetLabel(UTF8_TO_TCHAR(Label.c_str()));
		});
		// The shape of a verb that saves (or compiles) while its own scope is alive.
		Lua.set_function("__nstest_checkpoint_under_nested_scope", [&](const std::string& Label, sol::this_state State)
		{
			const TSharedPtr<FNeoLuaState> Runner = FNeoLuaState::FindForState(State);
			FScopedTransaction Nested(FText::FromString(TEXT("NeoStack probe nested verb scope")));
			Probe.SetLabel(UTF8_TO_TCHAR(Label.c_str()));
			const FGuid RootBefore = ActiveTransactionId();
			bCheckpointAccepted = Runner.IsValid()
				&& Runner->CommitTransactionCheckpoint(TEXT("probe nested checkpoint"), nullptr);
			DepthInsideVerb = ActiveDepth();
			bRootUnchangedInsideVerb = RootBefore.IsValid() && ActiveTransactionId() == RootBefore;
			return bCheckpointAccepted;
		});
	}));
	if (!TestTrue(TEXT("probe verbs registered"), Verbs.IsValid()))
	{
		return false;
	}

	// (a) Success path: the script keeps running and the split really happens
	//     once the verb's scope has closed, giving two undo records.
	{
		const FScriptResult Result = FNeoLuaState::ExecuteSyncBlocking(TEXT(R"LUA(
__nstest_set_label("NeoStackDeferredA1")
assert(__nstest_checkpoint_under_nested_scope("NeoStackDeferredA2"), "checkpoint refused")
__nstest_set_label("NeoStackDeferredA3")
return "done"
)LUA"));
		bool bGood = TestTrue(
			FString::Printf(TEXT("script with a checkpoint under a nested scope completes: %s"), *Result.Error),
			Result.bSuccess && Result.ReturnValue == TEXT("done"));
		bGood &= TestTrue(TEXT("checkpoint under a nested scope is accepted"), bCheckpointAccepted);
		bGood &= TestEqual(TEXT("the root is not split while the verb's scope is open"), DepthInsideVerb, 2);
		bGood &= TestTrue(TEXT("the root record is untouched while the verb's scope is open"), bRootUnchangedInsideVerb);
		bGood &= TestEqual(TEXT("all three writes applied"), Probe.Label(), FString(TEXT("NeoStackDeferredA3")));
		bGood &= ExpectRunnerUsable(*this, TEXT("after a deferred checkpoint"));
		if (!bGood)
		{
			return false;
		}
		if (!TestTrue(TEXT("post-checkpoint window is its own undo record"), GEditor->UndoTransaction(false)))
		{
			return false;
		}
		TestEqual(TEXT("first Undo reverts only the write after the checkpoint"),
			Probe.Label(), FString(TEXT("NeoStackDeferredA2")));
		if (!TestTrue(TEXT("pre-checkpoint window is its own undo record"), GEditor->UndoTransaction(false)))
		{
			return false;
		}
		TestEqual(TEXT("second Undo reverts the writes before the checkpoint"), Probe.Label(), Probe.OriginalLabel);
	}

	// (b) Error path: only the writes after the checkpoint roll back.
	{
		AddExpectedError(TEXT("NeoStackDeferredBoom"), EAutomationExpectedErrorFlags::Contains, 0);
		const FScriptResult Result = FNeoLuaState::ExecuteSyncBlocking(TEXT(R"LUA(
__nstest_set_label("NeoStackDeferredB1")
assert(__nstest_checkpoint_under_nested_scope("NeoStackDeferredB2"), "checkpoint refused")
__nstest_set_label("NeoStackDeferredB3")
error("NeoStackDeferredBoom")
)LUA"));
		bool bGood = TestTrue(TEXT("the script error is reported"),
			!Result.bSuccess && Result.Error.Contains(TEXT("NeoStackDeferredBoom")));
		bGood &= TestEqual(TEXT("writes before the checkpoint stay committed, later ones roll back"),
			Probe.Label(), FString(TEXT("NeoStackDeferredB2")));
		bGood &= ExpectRunnerUsable(*this, TEXT("after an error following a deferred checkpoint"));
		if (!bGood)
		{
			return false;
		}
		if (!TestTrue(TEXT("committed pre-checkpoint window remains undoable"), GEditor->UndoTransaction(false)))
		{
			return false;
		}
		TestEqual(TEXT("Undo restores the original label"), Probe.Label(), Probe.OriginalLabel);
	}

	// (c) The verb is the last statement: nothing follows the checkpoint, so one
	//     commit finalizes the root and no empty second record is produced.
	{
		const FGuid HistoryBefore = GEditor->Trans->GetUndoContext(false).TransactionId;
		const FScriptResult Result = FNeoLuaState::ExecuteSyncBlocking(
			TEXT("assert(__nstest_checkpoint_under_nested_scope('NeoStackDeferredC1'), 'checkpoint refused')"));
		bool bGood = TestTrue(
			FString::Printf(TEXT("script ending on the deferred checkpoint completes: %s"), *Result.Error),
			Result.bSuccess);
		bGood &= TestEqual(TEXT("write applied"), Probe.Label(), FString(TEXT("NeoStackDeferredC1")));
		bGood &= ExpectRunnerUsable(*this, TEXT("after a script ending on a deferred checkpoint"));
		bGood &= TestTrue(TEXT("the script produced an undo record"),
			GEditor->Trans->GetUndoContext(false).TransactionId != HistoryBefore);
		if (!bGood)
		{
			return false;
		}
		if (!TestTrue(TEXT("the record is undoable"), GEditor->UndoTransaction(false)))
		{
			return false;
		}
		TestEqual(TEXT("Undo restores the original label"), Probe.Label(), Probe.OriginalLabel);
	}
	return true;
}

// ─────────────────────────────────────────────────────────────────────────────
// A split that was still pending when the hook polled inside a callback must
// happen at the first instruction after the verb returns, not a cadence later:
// any write in between would land in the already-saved record and be committed.
// ─────────────────────────────────────────────────────────────────────────────

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FNeoLuaRunnerDeferredSplitPromptnessTest,
	"NeoStack.Lua.Runner.DeferredSplitHappensRightAfterTheVerbReturns",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNeoLuaRunnerDeferredSplitPromptnessTest::RunTest(const FString& Parameters)
{
	using namespace NeoLuaRunnerRecoveryTests;
	FProbe Probe;
	if (!Probe.Create(*this))
	{
		return true;
	}

	int32 DepthDuringCallback = -1;
	bool bCallbackReturned = false;
	FScopedProbeVerbs Verbs(FLuaBindingFunc::CreateLambda([&](sol::state& Lua, FLuaSessionData&)
	{
		Lua.set_function("__nstest_set_label", [&](const std::string& Label)
		{
			Probe.SetLabel(UTF8_TO_TCHAR(Label.c_str()));
		});
		Lua.set_function("__nstest_checkpoint_then_call", [&](sol::protected_function Callback, sol::this_state State)
		{
			const TSharedPtr<FNeoLuaState> Runner = FNeoLuaState::FindForState(State);
			FScopedTransaction Nested(FText::FromString(TEXT("NeoStack probe scope held across a short callback")));
			Probe.SetLabel(TEXT("NeoStackPromptBefore"));
			if (!Runner.IsValid() || !Runner->CommitTransactionCheckpoint(TEXT("probe checkpoint before a short callback"), nullptr))
			{
				return false;
			}
			DepthDuringCallback = ActiveDepth();
			// Long enough for the hook to poll at least once while the scope is open.
			bCallbackReturned = Callback().valid();
			return true;
		});
	}));
	if (!TestTrue(TEXT("probe verbs registered"), Verbs.IsValid()))
	{
		return false;
	}

	AddExpectedError(TEXT("NeoStackPromptBoom"), EAutomationExpectedErrorFlags::Contains, 0);
	const FScriptResult Result = FNeoLuaState::ExecuteSyncBlocking(TEXT(R"LUA(
assert(__nstest_checkpoint_then_call(function() local n = 0 for i = 1, 8 do n = n + i end return n end), "checkpoint refused")
__nstest_set_label("NeoStackPromptAfter")
error("NeoStackPromptBoom")
)LUA"));
	bool bGood = TestTrue(TEXT("the script failed on its own error"),
		!Result.bSuccess && Result.Error.Contains(TEXT("NeoStackPromptBoom")));
	bGood &= TestTrue(TEXT("the callback ran under the verb's open scope"), bCallbackReturned && DepthDuringCallback == 2);
	bGood &= TestEqual(TEXT("the write right after the verb is in the fresh window and rolls back"),
		Probe.Label(), FString(TEXT("NeoStackPromptBefore")));
	bGood &= ExpectRunnerUsable(*this, TEXT("after a poll that found the scope still open"));
	if (!bGood)
	{
		return false;
	}
	if (!TestTrue(TEXT("the committed pre-checkpoint window is undoable"), GEditor->UndoTransaction(false)))
	{
		return false;
	}
	TestEqual(TEXT("Undo restores the original label"), Probe.Label(), Probe.OriginalLabel);
	return true;
}

// ─────────────────────────────────────────────────────────────────────────────
// A split that stays deferred must not switch off infinite-loop protection.
// ─────────────────────────────────────────────────────────────────────────────

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FNeoLuaRunnerDeferredLoopProtectionTest,
	"NeoStack.Lua.Runner.DeferredCheckpointKeepsLoopProtection",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNeoLuaRunnerDeferredLoopProtectionTest::RunTest(const FString& Parameters)
{
	using namespace NeoLuaRunnerRecoveryTests;
	FProbe Probe;
	if (!Probe.Create(*this))
	{
		return true;
	}

	bool bCallbackReturned = false;
	FString CallbackError;
	int32 DepthDuringCallback = -1;
	FScopedProbeVerbs Verbs(FLuaBindingFunc::CreateLambda([&](sol::state& Lua, FLuaSessionData&)
	{
		// A verb that checkpoints under its own scope and then runs a Lua callback
		// before closing it: the split stays deferred for the whole callback.
		Lua.set_function("__nstest_checkpoint_then_call", [&](sol::protected_function Callback, sol::this_state State)
		{
			const TSharedPtr<FNeoLuaState> Runner = FNeoLuaState::FindForState(State);
			FScopedTransaction Nested(FText::FromString(TEXT("NeoStack probe scope held across a callback")));
			Probe.SetLabel(TEXT("NeoStackLoopProtection"));
			if (!Runner.IsValid() || !Runner->CommitTransactionCheckpoint(TEXT("probe checkpoint before a callback"), nullptr))
			{
				return false;
			}
			DepthDuringCallback = ActiveDepth();
			const sol::protected_function_result Result = Callback();
			bCallbackReturned = Result.valid();
			if (!Result.valid())
			{
				const sol::error Error = Result;
				CallbackError = UTF8_TO_TCHAR(Error.what());
			}
			return true;
		});
	}));
	if (!TestTrue(TEXT("probe verbs registered"), Verbs.IsValid()))
	{
		return false;
	}

	AddExpectedError(TEXT("instruction limit"), EAutomationExpectedErrorFlags::Contains, 0);
	// If loop protection were off this call would never return.
	const FScriptResult Result = FNeoLuaState::ExecuteSyncBlocking(TEXT(R"LUA(
__nstest_checkpoint_then_call(function() while true do end end)
return "must not complete normally"
)LUA"));
	bool bGood = TestEqual(TEXT("the callback ran while the verb's scope was open"), DepthDuringCallback, 2);
	bGood &= TestTrue(FString::Printf(TEXT("the looping callback was stopped by the instruction limit: %s"), *CallbackError),
		!bCallbackReturned && CallbackError.Contains(TEXT("instruction limit")));
	bGood &= TestTrue(FString::Printf(TEXT("a spent budget stops the script too: %s"), *Result.Error),
		!Result.bSuccess && Result.Error.Contains(TEXT("instruction limit")));
	bGood &= TestEqual(TEXT("the write before the checkpoint is kept"), Probe.Label(), FString(TEXT("NeoStackLoopProtection")));
	bGood &= ExpectRunnerUsable(*this, TEXT("after a looping callback under a deferred checkpoint"));
	if (!bGood)
	{
		return false;
	}
	if (!TestTrue(TEXT("the committed write is undoable"), GEditor->UndoTransaction(false)))
	{
		return false;
	}
	TestEqual(TEXT("Undo restores the original label"), Probe.Label(), Probe.OriginalLabel);
	return true;
}

// ─────────────────────────────────────────────────────────────────────────────
// The production shape: a verb saves a real package while its own scope is open.
// The save reaches the runner through UPackage::PackageSavedWithContextEvent.
// ─────────────────────────────────────────────────────────────────────────────

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FNeoLuaRunnerSaveUnderNestedScopeTest,
	"NeoStack.Lua.Runner.PackageSaveUnderNestedScopeIsDeferred",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNeoLuaRunnerSaveUnderNestedScopeTest::RunTest(const FString& Parameters)
{
	using namespace NeoLuaRunnerRecoveryTests;
	FProbe Probe;
	if (!Probe.Create(*this))
	{
		return true;
	}

	const FString AssetName = TEXT("M_NeoTxnProbe_") + FGuid::NewGuid().ToString(EGuidFormats::Digits).Left(8);
	const FString PackagePath = TEXT("/Game/__NeoStackTests/") + AssetName;
	const FString ObjectPath = PackagePath + TEXT(".") + AssetName;
	FString Filename;
	FPackageName::TryConvertLongPackageNameToFilename(
		PackagePath, Filename, FPackageName::GetAssetPackageExtension());
	ON_SCOPE_EXIT
	{
		if (UObject* Asset = StaticFindObject(UMaterial::StaticClass(), nullptr, *ObjectPath))
		{
			TArray<UObject*> Objects{ Asset };
			ObjectTools::ForceDeleteObjects(Objects, /*ShowConfirmation=*/false);
		}
		IFileManager::Get().Delete(*Filename, /*RequireExists=*/false, /*EvenReadOnly=*/true, /*Quiet=*/true);
	};

	int32 DepthAtSave = -1;
	bool bSaved = false;
	FScopedProbeVerbs Verbs(FLuaBindingFunc::CreateLambda([&](sol::state& Lua, FLuaSessionData&)
	{
		Lua.set_function("__nstest_set_label", [&](const std::string& Label)
		{
			Probe.SetLabel(UTF8_TO_TCHAR(Label.c_str()));
		});
		Lua.set_function("__nstest_save_package_under_nested_scope", [&]()
		{
			FScopedTransaction Nested(FText::FromString(TEXT("NeoStack probe verb that saves in scope")));
			UPackage* Package = CreatePackage(*PackagePath);
			UMaterial* Material = NewObject<UMaterial>(Package, *AssetName, RF_Public | RF_Standalone);
			FAssetRegistryModule::AssetCreated(Material);
			Package->MarkPackageDirty();
			DepthAtSave = ActiveDepth();
			bSaved = UEditorLoadingAndSavingUtils::SavePackages({ Package }, /*bOnlyDirty=*/false);
			return bSaved;
		});
	}));
	if (!TestTrue(TEXT("probe verbs registered"), Verbs.IsValid()))
	{
		return false;
	}

	AddExpectedError(TEXT("NeoStackSaveScopeBoom"), EAutomationExpectedErrorFlags::Contains, 0);
	const FScriptResult Result = FNeoLuaState::ExecuteSyncBlocking(TEXT(R"LUA(
__nstest_set_label("NeoStackSaveScopeBefore")
assert(__nstest_save_package_under_nested_scope(), "save failed")
__nstest_set_label("NeoStackSaveScopeAfter")
error("NeoStackSaveScopeBoom")
)LUA"));
	bool bGood = TestTrue(
		FString::Printf(TEXT("the script ran past the save and failed only on its own error: %s"), *Result.Error),
		!Result.bSuccess && Result.Error.Contains(TEXT("NeoStackSaveScopeBoom"))
			&& !Result.Error.Contains(TEXT("isolation")));
	bGood &= TestTrue(TEXT("the package was saved"), bSaved && IFileManager::Get().FileExists(*Filename));
	bGood &= TestEqual(TEXT("the save happened under the verb's nested scope"), DepthAtSave, 2);
	bGood &= TestEqual(TEXT("writes before the save stay committed, the write after it rolls back"),
		Probe.Label(), FString(TEXT("NeoStackSaveScopeBefore")));
	bGood &= TestNotNull(TEXT("the saved asset is not deleted by the rollback"),
		StaticFindObject(UMaterial::StaticClass(), nullptr, *ObjectPath));
	bGood &= ExpectRunnerUsable(*this, TEXT("after a package save under a nested scope"));
	if (!bGood)
	{
		return false;
	}
	if (!TestTrue(TEXT("the committed pre-save window is undoable"), GEditor->UndoTransaction(false)))
	{
		return false;
	}
	TestEqual(TEXT("Undo restores the original label"), Probe.Label(), Probe.OriginalLabel);
	return true;
}

// ─────────────────────────────────────────────────────────────────────────────
// A nested level leaked by native code does not outlive the segment.
// ─────────────────────────────────────────────────────────────────────────────

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FNeoLuaRunnerLeakedNestedLevelTest,
	"NeoStack.Lua.Runner.LeakedNestedLevelIsClosedAtSegmentEnd",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNeoLuaRunnerLeakedNestedLevelTest::RunTest(const FString& Parameters)
{
	using namespace NeoLuaRunnerRecoveryTests;
	FProbe Probe;
	if (!Probe.Create(*this))
	{
		return true;
	}

	int32 DepthAfterLeak = -1;
	FScopedProbeVerbs Verbs(FLuaBindingFunc::CreateLambda([&](sol::state& Lua, FLuaSessionData&)
	{
		// A native path that begins a transaction and returns without ending it
		// (for example an early return between BeginTransaction and EndTransaction).
		Lua.set_function("__nstest_leak_nested_level", [&](const std::string& Label)
		{
			GEditor->BeginTransaction(FText::FromString(TEXT("NeoStack probe leaked nested level")));
			Probe.SetLabel(UTF8_TO_TCHAR(Label.c_str()));
			DepthAfterLeak = ActiveDepth();
		});
	}));
	if (!TestTrue(TEXT("probe verbs registered"), Verbs.IsValid()))
	{
		return false;
	}

	AddExpectedError(TEXT("nested editor transaction level"), EAutomationExpectedErrorFlags::Contains, 0);
	const FScriptResult Result = FNeoLuaState::ExecuteSyncBlocking(
		TEXT("__nstest_leak_nested_level('NeoStackLeakedNested') return 'ok'"));
	bool bGood = TestTrue(
		FString::Printf(TEXT("script that leaks a nested level still completes: %s"), *Result.Error),
		Result.bSuccess && Result.ReturnValue == TEXT("ok"));
	bGood &= TestEqual(TEXT("the leak really nested inside the runner's root"), DepthAfterLeak, 2);
	bGood &= TestEqual(TEXT("the write is kept"), Probe.Label(), FString(TEXT("NeoStackLeakedNested")));
	bGood &= ExpectRunnerUsable(*this, TEXT("after a leaked nested level"));
	if (!bGood)
	{
		return false;
	}
	if (!TestTrue(TEXT("the script's record is undoable"), GEditor->UndoTransaction(false)))
	{
		return false;
	}
	TestEqual(TEXT("Undo restores the original label"), Probe.Label(), Probe.OriginalLabel);
	return true;
}

// ─────────────────────────────────────────────────────────────────────────────
// A root transaction abandoned during the segment is finalized, never stranded.
// ─────────────────────────────────────────────────────────────────────────────

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FNeoLuaRunnerAbandonedRootTest,
	"NeoStack.Lua.Runner.AbandonedRootIsFinalizedAtSegmentEnd",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNeoLuaRunnerAbandonedRootTest::RunTest(const FString& Parameters)
{
	using namespace NeoLuaRunnerRecoveryTests;
	FProbe Probe;
	if (!Probe.Create(*this))
	{
		return true;
	}

	bool bOperationReached = false;
	FGuid AbandonedId;
	FString IsolationError;
	FScopedProbeVerbs Verbs(FLuaBindingFunc::CreateLambda([&](sol::state& Lua, FLuaSessionData&)
	{
		Lua.set_function("__nstest_set_label", [&](const std::string& Label)
		{
			Probe.SetLabel(UTF8_TO_TCHAR(Label.c_str()));
		});
		// An isolated operation that opens its own root and never closes it (for
		// example user Python that calls begin_transaction without end_transaction).
		Lua.set_function("__nstest_isolated_abandons_root", [&](const std::string& Label, sol::this_state State)
		{
			const TSharedPtr<FNeoLuaState> Runner = FNeoLuaState::FindForState(State);
			if (!Runner.IsValid())
			{
				return false;
			}
			return Runner->RunIsolatedTransaction(TEXT("probe abandoned root"), [&]()
			{
				bOperationReached = true;
				GEditor->BeginTransaction(FText::FromString(TEXT("NeoStack probe abandoned root")));
				AbandonedId = ActiveTransactionId();
				Probe.SetLabel(UTF8_TO_TCHAR(Label.c_str()));
				return true;
			}, IsolationError);
		});
	}));
	if (!TestTrue(TEXT("probe verbs registered"), Verbs.IsValid()))
	{
		return false;
	}

	AddExpectedError(TEXT("Transaction isolation lost"), EAutomationExpectedErrorFlags::Contains, 0);
	AddExpectedError(TEXT("left open at the end of the script segment"), EAutomationExpectedErrorFlags::Contains, 0);
	const FScriptResult Result = FNeoLuaState::ExecuteSyncBlocking(TEXT(R"LUA(
__nstest_set_label("NeoStackAbandonedBefore")
__nstest_isolated_abandons_root("NeoStackAbandonedInside")
__nstest_set_label("NeoStackAbandonedForbidden")
return "must not reach"
)LUA"));
	bool bGood = TestTrue(
		FString::Printf(TEXT("the lost scope stops the script: %s"), *Result.Error),
		!Result.bSuccess && Result.Error.Contains(TEXT("Transaction isolation lost")));
	bGood &= TestTrue(TEXT("the isolated operation ran and the loss was reported to it"),
		bOperationReached && IsolationError.Contains(TEXT("unexpected transaction active")));
	bGood &= TestEqual(TEXT("no Lua write runs after the scope is lost"),
		Probe.Label(), FString(TEXT("NeoStackAbandonedInside")));
	// The regression: this used to leave the abandoned root open for the rest of
	// the editor session, refusing every later script.
	bGood &= ExpectRunnerUsable(*this, TEXT("after an abandoned root"));
	bGood &= TestTrue(TEXT("the abandoned root was committed as the next undo record, not discarded"),
		AbandonedId.IsValid() && GEditor->Trans->GetUndoContext(false).TransactionId == AbandonedId);
	if (!bGood)
	{
		return false;
	}
	if (!TestTrue(TEXT("the abandoned root's edit is undoable"), GEditor->UndoTransaction(false)))
	{
		return false;
	}
	TestEqual(TEXT("first Undo reverts the abandoned root's write"),
		Probe.Label(), FString(TEXT("NeoStackAbandonedBefore")));
	if (!TestTrue(TEXT("the earlier checkpoint is independently undoable"), GEditor->UndoTransaction(false)))
	{
		return false;
	}
	TestEqual(TEXT("second Undo restores the original label"), Probe.Label(), Probe.OriginalLabel);
	return true;
}

// ─────────────────────────────────────────────────────────────────────────────
// While the user is driving an interaction the abandoned root is left alone,
// then finalized once input is idle, unless its owner closed it first.
// ─────────────────────────────────────────────────────────────────────────────

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FNeoLuaRunnerInteractionDeferralTest,
	"NeoStack.Lua.Runner.AbandonedRootWaitsForUserInteraction",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNeoLuaRunnerInteractionDeferralTest::RunTest(const FString& Parameters)
{
	using namespace NeoLuaRunnerRecoveryTests;
	FProbe Probe;
	if (!Probe.Create(*this))
	{
		return true;
	}

	bool bInteracting = true;
	FNeoLuaState::SetUserInteractionProbeForTests([&bInteracting]() { return bInteracting; });
	ON_SCOPE_EXIT
	{
		FNeoLuaState::SetUserInteractionProbeForTests(TFunction<bool()>());
	};

	FString IsolationError;
	FScopedProbeVerbs Verbs(FLuaBindingFunc::CreateLambda([&](sol::state& Lua, FLuaSessionData&)
	{
		Lua.set_function("__nstest_isolated_abandons_root", [&](const std::string& Label, sol::this_state State)
		{
			const TSharedPtr<FNeoLuaState> Runner = FNeoLuaState::FindForState(State);
			if (!Runner.IsValid())
			{
				return false;
			}
			return Runner->RunIsolatedTransaction(TEXT("probe abandoned root"), [&]()
			{
				GEditor->BeginTransaction(FText::FromString(TEXT("NeoStack probe abandoned during interaction")));
				Probe.SetLabel(UTF8_TO_TCHAR(Label.c_str()));
				return true;
			}, IsolationError);
		});
	}));
	if (!TestTrue(TEXT("probe verbs registered"), Verbs.IsValid()))
	{
		return false;
	}
	AddExpectedError(TEXT("Transaction isolation lost"), EAutomationExpectedErrorFlags::Contains, 0);
	AddExpectedError(TEXT("while the user is interacting"), EAutomationExpectedErrorFlags::Contains, 0);
	AddExpectedError(TEXT("after the user interaction ended"), EAutomationExpectedErrorFlags::Contains, 0);

	// (a) Abandoned while "interacting": not touched at segment end, and not
	//     touched by the watcher while the interaction continues.
	{
		const FScriptResult Result = FNeoLuaState::ExecuteSyncBlocking(
			TEXT("__nstest_isolated_abandons_root('NeoStackInteractionA') return 'must not reach'"));
		TestFalse(TEXT("the lost scope stops the script"), Result.bSuccess);
		const FGuid AbandonedId = ActiveTransactionId();
		if (!TestTrue(TEXT("the root is left to its owner while the user is interacting"),
			GEditor->IsTransactionActive() && AbandonedId.IsValid()))
		{
			return false;
		}
		FTSTicker::GetCoreTicker().Tick(1.0f);
		TestTrue(TEXT("the watcher does not finalize during the interaction"),
			GEditor->IsTransactionActive() && ActiveTransactionId() == AbandonedId);

		bInteracting = false;
		FTSTicker::GetCoreTicker().Tick(1.0f);
		bool bGood = TestFalse(TEXT("the abandoned root is finalized once input is idle"),
			GEditor->IsTransactionActive());
		bGood &= TestTrue(TEXT("it was committed as the next undo record"),
			GEditor->Trans->GetUndoContext(false).TransactionId == AbandonedId);
		bGood &= ExpectRunnerUsable(*this, TEXT("after the idle finalize"));
		if (!bGood)
		{
			return false;
		}
		if (!TestTrue(TEXT("the abandoned edit is undoable"), GEditor->UndoTransaction(false)))
		{
			return false;
		}
		TestEqual(TEXT("Undo restores the original label"), Probe.Label(), Probe.OriginalLabel);
	}

	// (b) The owner closes it during the interaction: the watcher must not touch
	//     whatever transaction is active afterwards.
	{
		bInteracting = true;
		const FScriptResult Result = FNeoLuaState::ExecuteSyncBlocking(
			TEXT("__nstest_isolated_abandons_root('NeoStackInteractionB') return 'must not reach'"));
		TestFalse(TEXT("the lost scope stops the script"), Result.bSuccess);
		if (!TestTrue(TEXT("the root is left open during the interaction"), GEditor->IsTransactionActive()))
		{
			return false;
		}
		GEditor->EndTransaction(); // the owner finishes its own interaction
		{
			FScopedTransaction Unrelated(FText::FromString(TEXT("NeoStack probe unrelated later edit")));
			const FGuid UnrelatedId = ActiveTransactionId();
			bInteracting = false;
			FTSTicker::GetCoreTicker().Tick(1.0f);
			TestTrue(TEXT("the watcher leaves an unrelated transaction alone"),
				GEditor->IsTransactionActive() && ActiveTransactionId() == UnrelatedId);
		}
		TestFalse(TEXT("the unrelated owner closed its own transaction"), GEditor->IsTransactionActive());
		if (!TestTrue(TEXT("the owner-closed edit is undoable"), GEditor->UndoTransaction(false)))
		{
			return false;
		}
		TestEqual(TEXT("Undo restores the original label"), Probe.Label(), Probe.OriginalLabel);
	}
	return true;
}

// ─────────────────────────────────────────────────────────────────────────────
// A refusal names what is open, and leaves a live external transaction alone.
// ─────────────────────────────────────────────────────────────────────────────

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FNeoLuaRunnerRefusalDiagnosticsTest,
	"NeoStack.Lua.Runner.RefusalNamesTheOpenTransaction",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNeoLuaRunnerRefusalDiagnosticsTest::RunTest(const FString& Parameters)
{
	using namespace NeoLuaRunnerRecoveryTests;
	FProbe Probe;
	if (!Probe.Create(*this))
	{
		return true;
	}

	{
		FScopedTransaction External(FText::FromString(TEXT("NeoStack probe external owner")));
		Probe.SetLabel(TEXT("NeoStackExternalEdit"));
		const FGuid ExternalId = ActiveTransactionId();

		const FScriptResult Result = FNeoLuaState::ExecuteSyncBlocking(TEXT("return 'must not run'"));
		TestTrue(TEXT("the runner refuses inside an external transaction"),
			!Result.bSuccess && Result.Error.Contains(TEXT("another editor transaction is active")));
		TestTrue(FString::Printf(TEXT("the refusal names the open transaction: %s"), *Result.Error),
			Result.Error.Contains(TEXT("NeoStack probe external owner")));
		TestTrue(TEXT("the refusal points at the recovery command"),
			Result.Error.Contains(TEXT("NSAI.EndStuckTransaction")));
		TestEqual(TEXT("the external transaction is still open"), ActiveDepth(), 1);
		TestTrue(TEXT("the external transaction is the same record"), ActiveTransactionId() == ExternalId);
		TestEqual(TEXT("the external edit is untouched"), Probe.Label(), FString(TEXT("NeoStackExternalEdit")));
	}
	TestFalse(TEXT("the external owner closed its own transaction"), GEditor->IsTransactionActive());
	if (!TestTrue(TEXT("the external edit is undoable"), GEditor->UndoTransaction(false)))
	{
		return false;
	}
	TestEqual(TEXT("Undo restores the original label"), Probe.Label(), Probe.OriginalLabel);
	return true;
}

// ─────────────────────────────────────────────────────────────────────────────
// User recovery: finalize a leak, keep its edits, do nothing when idle.
// ─────────────────────────────────────────────────────────────────────────────

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FNeoLuaRunnerStrandedRecoveryTest,
	"NeoStack.Lua.Runner.FinalizeStrandedEditorTransaction",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNeoLuaRunnerStrandedRecoveryTest::RunTest(const FString& Parameters)
{
	using namespace NeoLuaRunnerRecoveryTests;
	FProbe Probe;
	if (!Probe.Create(*this))
	{
		return true;
	}

	FString Description;
	TestEqual(TEXT("nothing is finalized when no transaction is active"),
		FNeoLuaState::FinalizeStrandedEditorTransaction(Description), 0);

	// A leak two levels deep, as left behind by a tool outside the Lua runner.
	GEditor->BeginTransaction(FText::FromString(TEXT("NeoStack probe stranded owner")));
	const FGuid StrandedId = ActiveTransactionId();
	GEditor->BeginTransaction(FText::FromString(TEXT("NeoStack probe stranded nested")));
	Probe.SetLabel(TEXT("NeoStackStrandedEdit"));

	const FScriptResult Refused = FNeoLuaState::ExecuteSyncBlocking(TEXT("return 'must not run'"));
	TestFalse(TEXT("scripts are refused while the leak is open"), Refused.bSuccess);

	TestEqual(TEXT("both leaked levels are finalized"),
		FNeoLuaState::FinalizeStrandedEditorTransaction(Description), 2);
	TestTrue(FString::Printf(TEXT("the report names the transaction: %s"), *Description),
		Description.Contains(TEXT("NeoStack probe stranded owner")));
	bool bGood = ExpectRunnerUsable(*this, TEXT("after finalizing a stranded transaction"));
	bGood &= TestEqual(TEXT("the leaked edit is kept"), Probe.Label(), FString(TEXT("NeoStackStrandedEdit")));
	bGood &= TestTrue(TEXT("the leak was committed as the next undo record"),
		GEditor->Trans->GetUndoContext(false).TransactionId == StrandedId);
	if (!bGood)
	{
		return false;
	}
	if (!TestTrue(TEXT("the leaked edit is undoable"), GEditor->UndoTransaction(false)))
	{
		return false;
	}
	TestEqual(TEXT("Undo restores the original label"), Probe.Label(), Probe.OriginalLabel);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
