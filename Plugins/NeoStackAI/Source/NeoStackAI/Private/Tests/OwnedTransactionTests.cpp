// Copyright 2026 Betide Studio. All Rights Reserved.
//
// Tests for the own-transaction rule (FNeoOwnedScopedTransaction) and for
// set_actor_property's post-write refusal running nested inside a caller's
// transaction (LuaBinding_LevelDesign.cpp).

#if WITH_DEV_AUTOMATION_TESTS

#include "Editor.h"
#include "Editor/TransBuffer.h"
#include "Engine/Level.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/World.h"
#include "Lua/LuaBindingRegistry.h"
#include "Lua/LuaOwnedTransaction.h"
#include "Misc/AutomationTest.h"
#include "Misc/ITransaction.h"
#include "Misc/ScopeExit.h"
#include "ScopedTransaction.h"
#include "UObject/Package.h"

#define SOL_ALL_SAFETIES_ON 1
#include <sol/sol.hpp>

namespace
{
	const FLuaBinding* FindNeoStackLuaBinding(const TCHAR* Name)
	{
		for (const FLuaBinding& Binding : FLuaBindingRegistry::Get().GetAll())
		{
			if (Binding.Name.Equals(Name, ESearchCase::IgnoreCase))
			{
				return &Binding;
			}
		}
		return nullptr;
	}

	int32 ActiveTransactionCount()
	{
		const UTransBuffer* Buffer = GEditor ? Cast<UTransBuffer>(GEditor->Trans) : nullptr;
		return Buffer ? Buffer->ActiveCount : -1;
	}

	FGuid CurrentTransactionId()
	{
		return GUndo ? GUndo->GetContext().TransactionId : FGuid();
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FNeoStackOwnedCancelPreservesOuterTest,
	"NeoStack.Transactions.OwnedCancelPreservesOuter",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNeoStackOwnedCancelPreservesOuterTest::RunTest(const FString& Parameters)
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

	UPackage* LevelPackage = World->PersistentLevel->GetPackage();
	const bool bLevelDirty = LevelPackage->IsDirty();
	AActor* Actor = World->SpawnActor<AActor>();
	if (!TestNotNull(TEXT("probe actor spawns"), Actor))
	{
		return false;
	}
	ON_SCOPE_EXIT
	{
		if (IsValid(Actor) && !Actor->IsActorBeingDestroyed())
		{
			UPackage* ActorPackage = Actor->GetPackage();
			if (World->EditorDestroyActor(Actor, true) && ActorPackage != LevelPackage)
			{
				ActorPackage->SetDirtyFlag(false);
			}
		}
		LevelPackage->SetDirtyFlag(bLevelDirty);
	};
	const FString OriginalLabel = Actor->GetActorLabel();

	// (a) Outside any transaction the helper owns its transaction, so cancelling
	//     discards the record without touching editor history.
	const FGuid HistoryBefore = GEditor->Trans->GetUndoContext(false).TransactionId;
	{
		FNeoOwnedScopedTransaction Owned(FText::FromString(TEXT("NeoStack owned probe")));
		TestTrue(TEXT("helper owns the transaction when none is active"), Owned.OwnsTransaction());
		TestTrue(TEXT("owned transaction is outstanding"), Owned.IsOutstanding());
		TestEqual(TEXT("owned transaction is the only active one"), ActiveTransactionCount(), 1);
		Actor->Modify();
		Actor->SetActorLabel(TEXT("NeoStackOwnedEdit"));
		Owned.CancelIfOwned();
		TestFalse(TEXT("owned cancel discards the scoped transaction"), Owned.IsOutstanding());
		Owned.CancelIfOwned(); // reentrant
	}
	TestFalse(TEXT("no transaction remains active after an owned cancel"), GEditor->IsTransactionActive());
	TestTrue(TEXT("owned cancel adds no undo record"),
		GEditor->Trans->GetUndoContext(false).TransactionId == HistoryBefore);
	// UE 5.8 cancellation discards the record without replaying it; restore the
	// probe label by hand exactly like a verb's explicit compensation would.
	Actor->SetActorLabel(OriginalLabel);

	// (b) Nested inside a caller's transaction the helper must not own it,
	//     CancelIfOwned must be a no-op, and the caller's earlier edit must
	//     survive and remain undoable as one record.
	{
		FScopedTransaction Outer(FText::FromString(TEXT("NeoStack outer edit")));
		Actor->Modify();
		Actor->SetActorLabel(TEXT("NeoStackOuterEdit"));
		const FGuid OuterId = CurrentTransactionId();
		TestTrue(TEXT("outer transaction has an identity"), OuterId.IsValid());
		{
			FNeoOwnedScopedTransaction Nested(FText::FromString(TEXT("NeoStack nested verb")));
			TestFalse(TEXT("nested helper does not own the transaction"), Nested.OwnsTransaction());
			TestEqual(TEXT("nested scope only increments ActiveCount"), ActiveTransactionCount(), 2);
			Actor->Modify();
			Actor->SetActorLabel(TEXT("NeoStackNestedEdit"));
			// Explicit compensation, then the (no-op) cancel.
			Actor->SetActorLabel(TEXT("NeoStackOuterEdit"));
			Nested.CancelIfOwned();
			TestTrue(TEXT("nested CancelIfOwned leaves the scope outstanding"), Nested.IsOutstanding());
		}
		TestTrue(TEXT("outer transaction survives the nested refusal"), GEditor->IsTransactionActive());
		TestEqual(TEXT("outer transaction is the only active one again"), ActiveTransactionCount(), 1);
		TestTrue(TEXT("outer transaction identity unchanged"), CurrentTransactionId() == OuterId);
		TestEqual(TEXT("earlier outer edit preserved"), Actor->GetActorLabel(), FString(TEXT("NeoStackOuterEdit")));
	}
	TestFalse(TEXT("outer scope closes cleanly"), GEditor->IsTransactionActive());
	TestTrue(TEXT("outer edit produced an undo record"),
		GEditor->Trans->GetUndoContext(false).TransactionId != HistoryBefore);
	TestTrue(TEXT("outer Undo succeeds after a nested refusal"), GEditor->UndoTransaction(false));
	TestEqual(TEXT("outer Undo restores the original label"), Actor->GetActorLabel(), OriginalLabel);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FNeoStackSetActorPropertyNestedRefusalTest,
	"NeoStack.Transactions.SetActorPropertyNestedRefusal",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNeoStackSetActorPropertyNestedRefusalTest::RunTest(const FString& Parameters)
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
	const FLuaBinding* LevelDesign = FindNeoStackLuaBinding(TEXT("LevelDesign"));
	if (!LevelDesign || !LevelDesign->Bind.IsBound())
	{
		AddWarning(TEXT("Not exercised: LevelDesign Lua binding is not registered"));
		return true;
	}

	UPackage* LevelPackage = World->PersistentLevel->GetPackage();
	const bool bLevelDirty = LevelPackage->IsDirty();
	AStaticMeshActor* Actor = World->SpawnActor<AStaticMeshActor>();
	if (!TestNotNull(TEXT("static mesh probe actor spawns"), Actor))
	{
		return false;
	}
	ON_SCOPE_EXIT
	{
		if (IsValid(Actor) && !Actor->IsActorBeingDestroyed())
		{
			UPackage* ActorPackage = Actor->GetPackage();
			if (World->EditorDestroyActor(Actor, true) && ActorPackage != LevelPackage)
			{
				ActorPackage->SetDirtyFlag(false);
			}
		}
		LevelPackage->SetDirtyFlag(bLevelDirty);
	};
	USceneComponent* Root = Actor->GetRootComponent();
	if (!TestNotNull(TEXT("probe actor has a root component"), Root))
	{
		return false;
	}
	const FString ActorName = Actor->GetName();
	const FString OriginalLabel = Actor->GetActorLabel();
	const EComponentMobility::Type OriginalMobility = Root->Mobility;

	// A bare Lua state carrying only the LevelDesign binding: the verbs run
	// directly under this test's outer FScopedTransaction, exactly like a verb
	// nested inside the execute_script segment transaction.
	FLuaSessionData Session;
	sol::state Lua;
	Lua.open_libraries(sol::lib::base, sol::lib::string, sol::lib::table, sol::lib::math);
	LevelDesign->Bind.Execute(Lua, Session);
	Lua["probe_actor"] = TCHAR_TO_UTF8(*ActorName);

	auto RunLua = [this, &Lua](const char* Code, bool& bOutOk, FString& OutStatus) -> bool
	{
		sol::protected_function_result Result = Lua.safe_script(Code, sol::script_pass_on_error);
		if (!Result.valid())
		{
			sol::error Error = Result;
			AddError(FString::Printf(TEXT("Lua failed: %s"), UTF8_TO_TCHAR(Error.what())));
			return false;
		}
		bOutOk = Result.get<bool>(0);
		OutStatus = UTF8_TO_TCHAR(Result.get<std::string>(1).c_str());
		return true;
	};

	const FGuid HistoryBefore = GEditor->Trans->GetUndoContext(false).TransactionId;
	{
		FScopedTransaction Outer(FText::FromString(TEXT("NeoStack outer edit before set_actor_property")));
		Actor->Modify();
		Actor->SetActorLabel(TEXT("NeoStackOuterEditSurvives"));
		const FGuid OuterId = CurrentTransactionId();

		bool bOk = true;
		FString Status;
		if (!RunLua(
			"local ok, details = set_actor_property(probe_actor, 'Mobility', 'DefinitelyNotAMobility')\n"
			"return ok, tostring(details and details.status)",
			bOk, Status))
		{
			return false;
		}
		TestFalse(TEXT("unparsable value is refused"), bOk);
		TestEqual(TEXT("refusal reports write_failed"), Status, FString(TEXT("write_failed")));
		TestTrue(TEXT("outer transaction survives the nested refusal"), GEditor->IsTransactionActive());
		TestEqual(TEXT("outer transaction is the only active one"), ActiveTransactionCount(), 1);
		TestTrue(TEXT("outer transaction identity unchanged"), CurrentTransactionId() == OuterId);
		TestEqual(TEXT("earlier outer edit preserved"), Actor->GetActorLabel(), FString(TEXT("NeoStackOuterEditSurvives")));
		TestTrue(TEXT("refused write leaves mobility unchanged"), Root->Mobility == OriginalMobility);

		// A later nested write in the same outer transaction must still work.
		if (!RunLua(
			"local ok, details = set_actor_property(probe_actor, 'Mobility', 'Movable')\n"
			"return ok, tostring(details and details.status)",
			bOk, Status))
		{
			return false;
		}
		TestTrue(TEXT("later nested write succeeds"), bOk);
		TestEqual(TEXT("later nested write reports updated"), Status, FString(TEXT("updated")));
		TestTrue(TEXT("later nested write applied"), Root->Mobility == EComponentMobility::Movable);
		TestTrue(TEXT("outer transaction still active after the later write"), GEditor->IsTransactionActive());
		TestTrue(TEXT("outer transaction identity still unchanged"), CurrentTransactionId() == OuterId);
	}
	TestFalse(TEXT("outer scope closes cleanly"), GEditor->IsTransactionActive());
	TestTrue(TEXT("outer edit produced an undo record"),
		GEditor->Trans->GetUndoContext(false).TransactionId != HistoryBefore);
	TestTrue(TEXT("outer Undo succeeds after a nested refusal"), GEditor->UndoTransaction(false));
	TestEqual(TEXT("outer Undo restores the original label"), Actor->GetActorLabel(), OriginalLabel);
	TestTrue(TEXT("outer Undo restores the nested mobility write too"), Root->Mobility == OriginalMobility);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
