// Copyright 2026 Betide Studio. All Rights Reserved.

#if WITH_DEV_AUTOMATION_TESTS

#include "Blueprint/NodeUtils.h"
#include "BlueprintActionDatabase.h"
#include "Editor.h"
#include "Editor/Transactor.h"
#include "EditorAssetLibrary.h"
#include "EdGraph/EdGraph.h"
#include "EdGraph/EdGraphNode.h"
#include "Engine/Blueprint.h"
#include "Lua/NeoLuaState.h"
#include "Misc/AutomationTest.h"
#include "Misc/ITransaction.h"
#include "UObject/GarbageCollection.h"
#include "UObject/Package.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FNeoNodeDiscoveryTransactionSurvivalTest,
	"NeoStackAI.Blueprint.NodeDiscoveryTransactionSurvival",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNeoNodeDiscoveryTransactionSurvivalTest::RunTest(const FString& Parameters)
{
	if (!GEditor || !GEditor->Trans || GUndo)
	{
		AddError(TEXT("Run in an idle editor, outside an existing transaction"));
		return false;
	}

	// Run global discovery BEFORE creating a Blueprint/fixture that would warm
	// the template cache. A fresh test process can exercise lazy construction
	// here; do not clear or corrupt an editor-owned cache to force that state.
	const int32 InitialTxIndex = GEditor->BeginTransaction(FText::FromString(TEXT("Initial node discovery")));
	ITransaction* const InitialCallerTransaction = GUndo;
	FTransaction* const InitialTransaction = static_cast<FTransaction*>(InitialCallerTransaction);
	const int32 InitialRecords = InitialTransaction ? InitialTransaction->GetRecordCount() : -1;
	TestNotNull(TEXT("initial discovery has a caller transaction"), InitialTransaction);
	NeoNodes::EnsureStandardMacroLibrariesLoaded();
	TestTrue(TEXT("pre-fixture global discovery finds Print String"),
		!NeoNodes::FindNodes(TEXT("Print String"), nullptr, 10).IsEmpty());
	TestTrue(TEXT("initial discovery restores the exact caller transaction"), GUndo == InitialCallerTransaction);
	if (InitialTransaction)
	{
		TestEqual(TEXT("initial discovery adds no cache construction to Undo"),
			InitialTransaction->GetRecordCount(), InitialRecords);
	}
	GEditor->CancelTransaction(InitialTxIndex);

	// A unique owned fixture: never delete a user's or another test's asset.
	const FString Path = TEXT("/Game/_BindingTests/NodeDiscovery_")
		+ FGuid::NewGuid().ToString(EGuidFormats::Digits);
	const FScriptResult Fixture = FNeoLuaState::ExecuteSyncBlocking(FString::Printf(TEXT(R"LUA(
local bp = assert(create_asset("%s", "Blueprint", { parent = "Actor" }))
local hits = find_nodes("Print String", bp.path, "EventGraph", 10)
local hit
for _, h in ipairs(hits) do if h.name == "Print String" then hit = h break end end
assert(hit, "Print String fixture action missing")
local node = assert(bp.graphs["EventGraph"]:add_node(hit, 420, 840))
assert(bp:compile().success, "fixture compile failed")
assert(bp:save(), "fixture save failed")
return node.handle
)LUA"), *Path));
	TestTrue(*FString::Printf(TEXT("fixture succeeds: %s"), *Fixture.Error), Fixture.bSuccess);
	if (!Fixture.bSuccess) return false;
	const FString NodeHandle = Fixture.ReturnValue;
	FGuid NodeGuid;
	TestTrue(TEXT("fixture returns an exact node GUID"), FGuid::Parse(NodeHandle, NodeGuid));

	auto FindFixtureNode = [&]() -> UEdGraphNode*
	{
		UBlueprint* BP = Cast<UBlueprint>(UEditorAssetLibrary::LoadAsset(Path));
		if (!BP) return nullptr;
		for (UEdGraph* Graph : BP->UbergraphPages)
		{
			for (UEdGraphNode* Node : Graph->Nodes)
			{
				if (Node && Node->NodeGuid == NodeGuid) return Node;
			}
		}
		return nullptr;
	};
	UBlueprint* BP = Cast<UBlueprint>(UEditorAssetLibrary::LoadAsset(Path));
	UEdGraphNode* Node = FindFixtureNode();
	if (!TestNotNull(TEXT("fixture node loads"), Node) || !BP) return false;
	const int32 OriginalX = Node->NodePosX;
	const int32 OriginalY = Node->NodePosY;
	const int32 OriginalNodeCount = Node->GetGraph()->Nodes.Num();
	const bool bOriginalDirty = BP->GetPackage()->IsDirty();

	// The now-warm paths must also preserve the caller's transaction and graph.
	const int32 TxIndex = GEditor->BeginTransaction(FText::FromString(TEXT("Read-only node discovery")));
	ITransaction* const CallerTransaction = GUndo;
	FTransaction* const Transaction = static_cast<FTransaction*>(CallerTransaction);
	const int32 RecordsBefore = Transaction ? Transaction->GetRecordCount() : -1;
	TestTrue(TEXT("a real caller transaction is active"), Transaction != nullptr);
	NeoNodes::EnsureStandardMacroLibrariesLoaded();
	TestTrue(TEXT("global discovery returns valid actions"),
		!NeoNodes::FindNodes(TEXT("Print String"), nullptr, 10).IsEmpty());
	TestTrue(TEXT("asset discovery returns valid actions"),
		!NeoNodes::FindNodes(TEXT("Print String"), BP, 10).IsEmpty());
	TestTrue(TEXT("graph discovery returns valid actions"),
		!NeoNodes::FindNodesForGraph(TEXT("Print String"), BP, Node->GetGraph(), 10).IsEmpty());
	TestTrue(TEXT("discovery restores the exact active transaction"), GUndo == CallerTransaction);
	if (Transaction)
	{
		TestEqual(TEXT("engine discovery adds no transaction records"),
			Transaction->GetRecordCount(), RecordsBefore);
	}
	TestEqual(TEXT("discovery creates no user nodes"), Node->GetGraph()->Nodes.Num(), OriginalNodeCount);
	TestEqual(TEXT("discovery leaves fixture dirty bit unchanged"), BP->GetPackage()->IsDirty(), bOriginalDirty);
	GEditor->CancelTransaction(TxIndex);

	// Successful user edits remain ordinarily undoable after discovery.
	const FString Mutation = FString::Printf(TEXT(R"LUA(
local bp = assert(open_asset("%s"))
assert(#find_nodes("Print String", bp.path, "EventGraph", 10) > 0)
assert(move_node("%s", %d, %d))
)LUA"), *Path, *NodeHandle, OriginalX + 128, OriginalY);
	const FScriptResult Changed = FNeoLuaState::ExecuteSyncBlocking(Mutation);
	TestTrue(*FString::Printf(TEXT("real edit succeeds: %s"), *Changed.Error), Changed.bSuccess);
	if (Changed.bSuccess)
	{
		const FTransaction* LastTransaction = GEditor->Trans->GetTransaction(GEditor->Trans->GetQueueLength() - 1);
		TArray<UObject*> TransactionObjects;
		if (LastTransaction) LastTransaction->GetTransactionObjects(TransactionObjects);
		TestTrue(TEXT("real edit records user objects"), !TransactionObjects.IsEmpty());
		for (UObject* Object : TransactionObjects)
		{
			TestFalse(TEXT("user Undo contains no PROTO_BP cache construction"),
				Object && Object->GetPathName().Contains(TEXT("PROTO_BP_")));
		}
		TestTrue(TEXT("ordinary user Undo still succeeds"), GEditor->UndoTransaction(false));
		Node = FindFixtureNode();
		if (TestNotNull(TEXT("node survives ordinary Undo"), Node))
		{
			TestEqual(TEXT("Undo restores original position"), Node->NodePosX, OriginalX);
		}
		// Undo may dirty a Blueprint even when it matches its saved state.
		BP = Cast<UBlueprint>(UEditorAssetLibrary::LoadAsset(Path));
		if (BP) BP->GetPackage()->SetDirtyFlag(bOriginalDirty);
	}

	// A real mutation followed by a Lua error exercises the Undo replay path;
	// a read-only failure only cancels.
	AddExpectedError(TEXT("INTENTIONAL_DISCOVERY_ROLLBACK"), EAutomationExpectedErrorFlags::Contains, 1);
	const FScriptResult Failed = FNeoLuaState::ExecuteSyncBlocking(
		Mutation + TEXT("\nerror(\"INTENTIONAL_DISCOVERY_ROLLBACK\")"));
	TestFalse(TEXT("intentional Lua error is reported"), Failed.bSuccess);
	TestTrue(TEXT("failure is the deliberate post-mutation error"),
		Failed.Error.Contains(TEXT("INTENTIONAL_DISCOVERY_ROLLBACK")));
	Node = FindFixtureNode();
	if (TestNotNull(TEXT("node survives failed-script Undo"), Node))
	{
		TestEqual(TEXT("failed script restores original position"), Node->NodePosX, OriginalX);
		TestEqual(TEXT("failed script preserves graph node count"), Node->GetGraph()->Nodes.Num(), OriginalNodeCount);
	}
	BP = Cast<UBlueprint>(UEditorAssetLibrary::LoadAsset(Path));
	if (BP) TestEqual(TEXT("failed script restores package dirty bit"), BP->GetPackage()->IsDirty(), bOriginalDirty);

	// Exercise the delayed failure boundary after the patched normal operation,
	// not by injecting a null engine cache pointer or replaying a native fault.
	Node = nullptr;
	BP = nullptr;
	CollectGarbage(RF_NoFlags);
	for (int32 Index = 0; Index < 512; ++Index)
	{
		FBlueprintActionDatabase::Get().Tick(1.0f / 60.0f);
	}
	const FScriptResult Survived = FNeoLuaState::ExecuteSyncBlocking(FString::Printf(TEXT(R"LUA(
local bp = assert(open_asset("%s"))
assert(#find_nodes("Print String", bp.path, "EventGraph", 10) > 0)
assert(bp:compile().success, "post-rollback compile failed")
return "survived"
)LUA"), *Path));
	TestTrue(*FString::Printf(TEXT("post-GC/priming discovery and compile survive: %s"), *Survived.Error), Survived.bSuccess);
	TestTrue(TEXT("only the owned fixture is deleted"), UEditorAssetLibrary::DeleteAsset(Path));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
