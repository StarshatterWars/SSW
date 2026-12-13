// Copyright 2026 Betide Studio. All Rights Reserved.
//
// Transaction-ownership test for configure("schema") (ApplyStateTreeSchemaProperties in
// LuaBinding_StateTree.cpp): the post-write refusal must restore the schema
// explicitly, restore the package dirty bit, and must not cancel a caller's
// outer transaction. The refusal branch is reached through the dev-only
// injection hook (NSAIStateTreeExtension::TestSupport).

#ifndef WITH_NSAI_STATETREE_INTEGRATION
#define WITH_NSAI_STATETREE_INTEGRATION 0
#endif
// Included before the gate on purpose: without it ENGINE_MAJOR_VERSION /
// ENGINE_MINOR_VERSION are only defined through the shared PCH and an
// undefined identifier would silently compile this test out.
#include "Misc/EngineVersionComparison.h"
#if WITH_NSAI_STATETREE_INTEGRATION && WITH_DEV_AUTOMATION_TESTS && !UE_VERSION_OLDER_THAN(5,5,0)

#include "StateTreeExtensionBinding.h"
#include "Components/StateTreeComponentSchema.h"
#include "Editor.h"
#include "Editor/TransBuffer.h"
#include "Engine/Level.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "GameFramework/Pawn.h"
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "Misc/ITransaction.h"
#include "Misc/ScopeExit.h"
#include "ScopedTransaction.h"
#include "UObject/Package.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FNeoStackStateTreeNestedSchemaRefusalTest,
	"NeoStack.StateTree.NestedSchemaRefusalPreservesOuter",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNeoStackStateTreeNestedSchemaRefusalTest::RunTest(const FString& Parameters)
{
	using namespace NSAIStateTreeExtension;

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

	// Self-seeding schema fixture in a unique transient package.
	UPackage* Package = CreatePackage(*(TEXT("/Temp/NeoStackStateTreeNestedSchema_")
		+ FGuid::NewGuid().ToString(EGuidFormats::Digits)));
	Package->SetDirtyFlag(false);
	UStateTreeComponentSchema* Schema = NewObject<UStateTreeComponentSchema>(
		Package, MakeUniqueObjectName(Package, UStateTreeComponentSchema::StaticClass()), RF_Transactional);
	if (!TestNotNull(TEXT("component schema fixture"), Schema))
	{
		return false;
	}
	TestEqual(TEXT("default context actor class"), Schema->GetContextActorClass(), AActor::StaticClass());

	// Probe actor for the outer edit.
	UPackage* LevelPackage = World->PersistentLevel->GetPackage();
	const bool bLevelDirty = LevelPackage->IsDirty();
	AActor* Actor = World->SpawnActor<AActor>();
	if (!TestNotNull(TEXT("probe actor spawns"), Actor))
	{
		return false;
	}
	ON_SCOPE_EXIT
	{
		TestSupport::SetSchemaApplyFailureForTest(0);
		if (IsValid(Actor) && !Actor->IsActorBeingDestroyed())
		{
			UPackage* ActorPackage = Actor->GetPackage();
			if (World->EditorDestroyActor(Actor, true) && ActorPackage != LevelPackage)
			{
				ActorPackage->SetDirtyFlag(false);
			}
		}
		LevelPackage->SetDirtyFlag(bLevelDirty);
		Package->SetDirtyFlag(false);
	};
	const FString OriginalLabel = Actor->GetActorLabel();

	const FGuid HistoryBefore = GEditor->Trans->GetUndoContext(false).TransactionId;
	{
		FScopedTransaction Outer(FText::FromString(TEXT("NeoStack outer edit before schema configure")));
		Actor->Modify();
		Actor->SetActorLabel(TEXT("NeoStackSchemaOuterEdit"));
		const FGuid OuterId = GUndo ? GUndo->GetContext().TransactionId : FGuid();
		auto CheckOuter = [this, OuterId, Actor](const TCHAR* Step)
		{
			TestTrue(FString::Printf(TEXT("%s: outer transaction survives"), Step), GEditor->IsTransactionActive());
			if (const UTransBuffer* Buffer = Cast<UTransBuffer>(GEditor->Trans))
			{
				TestEqual(FString::Printf(TEXT("%s: outer is the only active transaction"), Step), Buffer->ActiveCount, 1);
			}
			TestTrue(FString::Printf(TEXT("%s: outer transaction identity unchanged"), Step),
				GUndo && GUndo->GetContext().TransactionId == OuterId);
			TestEqual(FString::Printf(TEXT("%s: earlier outer edit preserved"), Step),
				Actor->GetActorLabel(), FString(TEXT("NeoStackSchemaOuterEdit")));
		};

		// Injected post-write refusal: the property was written, the verb must
		// restore it, restore the dirty bit and leave the outer transaction alive.
		Package->SetDirtyFlag(false);
		FString Error;
		TestSupport::SetSchemaApplyFailureForTest(1);
		const bool bApplied = TestSupport::ApplySchemaStringProperty(
			nullptr, Schema, TEXT("ContextActorClass"), TEXT("/Script/Engine.Pawn"), Error);
		TestSupport::SetSchemaApplyFailureForTest(0);
		TestFalse(TEXT("injected post-write failure is refused"), bApplied);
		TestTrue(FString::Printf(TEXT("refusal reports the injected stage; actual: %s"), *Error),
			Error.Contains(TEXT("Injected schema apply failure")));
		TestEqual(TEXT("refused configure restores the context actor class"),
			Schema->GetContextActorClass(), AActor::StaticClass());
		TestFalse(TEXT("refused configure restores the package dirty bit"), Package->IsDirty());
		CheckOuter(TEXT("schema stage 1"));

		// A later nested configure in the same outer transaction still works.
		Error.Reset();
		TestTrue(FString::Printf(TEXT("later nested configure succeeds: %s"), *Error),
			TestSupport::ApplySchemaStringProperty(
				nullptr, Schema, TEXT("ContextActorClass"), TEXT("/Script/Engine.Pawn"), Error));
		TestEqual(TEXT("nested configure applied"), Schema->GetContextActorClass(), APawn::StaticClass());
		CheckOuter(TEXT("schema success"));
	}
	TestFalse(TEXT("outer scope closes cleanly"), GEditor->IsTransactionActive());
	TestTrue(TEXT("outer edit produced an undo record"),
		GEditor->Trans->GetUndoContext(false).TransactionId != HistoryBefore);
	TestTrue(TEXT("outer Undo succeeds after the nested refusal"), GEditor->UndoTransaction(false));
	TestEqual(TEXT("outer Undo restores the original label"), Actor->GetActorLabel(), OriginalLabel);
	TestEqual(TEXT("outer Undo restores the nested schema write too"),
		Schema->GetContextActorClass(), AActor::StaticClass());
	return true;
}

#endif
