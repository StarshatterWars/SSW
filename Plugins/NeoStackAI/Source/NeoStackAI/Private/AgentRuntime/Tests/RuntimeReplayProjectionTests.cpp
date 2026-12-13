// Copyright 2026 Betide Studio. All Rights Reserved.
#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "Chat/ChatStore.h"
#include "SQLitePreparedStatement.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRuntimeReplayProjectionTest, "NeoStack.Runtime.ReplayProjection",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FRuntimeReplayProjectionTest::RunTest(const FString&)
{
	FNeoStackChatStore Store;
	Store.Database = MakeUnique<FSQLiteDatabase>();
	if (!TestTrue(TEXT("Open isolated replay projection"), Store.Database->Open(TEXT(":memory:")))) return false;
	Store.bInitialized = true;
	ON_SCOPE_EXIT { Store.Shutdown(); };
	if (!TestTrue(TEXT("Create production schema"), Store.CreateSchema())) return false;
	FACPSessionMetadata Metadata;
	Metadata.SessionId = TEXT("replay-projection-fixture");
	Metadata.AgentName = TEXT("fixture");
	Metadata.Title = TEXT("Imported conversation");
	Metadata.CreatedAt = Metadata.LastModifiedAt = FDateTime::UtcNow();
	TArray<FACPChatMessage> Completed;
	for (int32 Index = 0; Index < 4; ++Index)
	{
		FACPChatMessage Message;
		Message.Role = Index % 2 ? EACPMessageRole::Assistant : EACPMessageRole::User;
		FACPContentBlock Block;
		Block.Type = EACPContentBlockType::Text;
		Block.Text = FString::Printf(TEXT("completed-%d"), Index);
		Message.ContentBlocks.Add(MoveTemp(Block));
		Completed.Add(MoveTemp(Message));
	}
	// Quoted text is escaped in JSON and must not be mistaken for a state flag.
	Completed.Last().ContentBlocks[0].Text += TEXT(" literal \"isStreaming\":true");
	Metadata.MessageCount = Completed.Num();
	bool bNeeds = false;
	TestTrue(TEXT("Missing imported projection can be checked"), Store.NeedsReplayProjection(Metadata.SessionId, Completed.Num(), bNeeds));
	TestTrue(TEXT("Missing imported projection requires reconciliation"), bNeeds);
	TestTrue(TEXT("Completed import publishes metadata and all rows"), Store.ReconcileReplayProjection(Metadata, Completed));
	TArray<FACPChatMessage> Loaded;
	TestTrue(TEXT("Imported transcript is available without a runtime"), Store.LoadMessages(Metadata.SessionId, Loaded));
	TestEqual(TEXT("All imported turns persist"), Loaded.Num(), Completed.Num());
	FACPSessionMetadata Stored;
	TestTrue(TEXT("Imported metadata persists"), Store.LoadSession(Metadata.SessionId, Stored));
	TestEqual(TEXT("Imported count is correct"), Stored.MessageCount, Completed.Num());
	const auto Changes = [&]()
	{
		int64 Count = -1;
		FSQLitePreparedStatement Query = Store.Database->PrepareStatement(TEXT("SELECT total_changes();"));
		Query.Execute([&](const FSQLitePreparedStatement& Row)
		{
			Row.GetColumnValueByIndex(0, Count);
			return ESQLitePreparedStatementExecuteRowResult::Stop;
		});
		return Count;
	};
	const int64 BeforeCurrent = Changes();
	TestTrue(TEXT("Current projection check succeeds"), Store.NeedsReplayProjection(Metadata.SessionId, Completed.Num(), bNeeds));
	TestFalse(TEXT("Current projection and quoted text require no rewrite"), bNeeds);
	TestTrue(TEXT("Concurrent check is repeated by reconciliation"), Store.ReconcileReplayProjection(Metadata, Completed));
	TestEqual(TEXT("Current projection performs zero database writes"), Changes(), BeforeCurrent);

	FACPSessionMetadata Renamed = Metadata;
	Renamed.Title = TEXT("User's newer title"); Renamed.bHasCustomTitle = true; Renamed.ModelId = TEXT("newer-model");
	TestTrue(TEXT("Rename while completion is pending"), Store.UpsertSession(Renamed));
	TestTrue(TEXT("Create a missing middle row"), Store.Database->Execute(TEXT("DELETE FROM chat_messages_v2 WHERE session_id='replay-projection-fixture' AND message_index=1;")));
	TestTrue(TEXT("Hole check succeeds"), Store.NeedsReplayProjection(Metadata.SessionId, Completed.Num(), bNeeds));
	TestTrue(TEXT("Missing middle row requires repair"), bNeeds);
	TestTrue(TEXT("Completed replay repairs the hole"), Store.ReconcileReplayProjection(Metadata, Completed));
	Store.LoadSession(Metadata.SessionId, Stored);
	TestEqual(TEXT("Repair preserves a newer custom title"), Stored.Title, Renamed.Title);
	TestEqual(TEXT("Repair preserves newer model selection"), Stored.ModelId, Renamed.ModelId);
	TestTrue(TEXT("Repair preserves custom-title status"), Stored.bHasCustomTitle);

	FACPChatMessage PartialTail = Completed.Last();
	PartialTail.bIsStreaming = true;
	PartialTail.ContentBlocks[0].Text = TEXT("partial");
	TestTrue(TEXT("Persist crash-time streaming tail"), Store.SaveMessage(Metadata.SessionId, 3, PartialTail));
	TestTrue(TEXT("Equal-count unfinished tail check succeeds"), Store.NeedsReplayProjection(Metadata.SessionId, Completed.Num(), bNeeds));
	TestTrue(TEXT("Unfinished tail requires repair despite exact row count"), bNeeds);
	TestTrue(TEXT("Completed replay repairs the unfinished tail"), Store.ReconcileReplayProjection(Metadata, Completed));
	Loaded.Reset(); Store.LoadMessages(Metadata.SessionId, Loaded);
	if (TestEqual(TEXT("Tail repair retains complete row count"), Loaded.Num(), 4))
	{
		TestFalse(TEXT("Repaired tail is finalized"), Loaded.Last().bIsStreaming);
		TestEqual(TEXT("Repaired tail contains the complete answer"), Loaded.Last().ContentBlocks[0].Text, Completed.Last().ContentBlocks[0].Text);
	}
	TestTrue(TEXT("Seed stale excess row"), Store.SaveMessage(Metadata.SessionId, 5, PartialTail));
	TestTrue(TEXT("Excess row check succeeds"), Store.NeedsReplayProjection(Metadata.SessionId, Completed.Num(), bNeeds));
	TestTrue(TEXT("Excess indices require reconciliation"), bNeeds);
	TestTrue(TEXT("Reconciliation removes stale excess indices"), Store.ReconcileReplayProjection(Metadata, Completed));
	TestTrue(TEXT("Restored projection is current"), Store.NeedsReplayProjection(Metadata.SessionId, Completed.Num(), bNeeds));
	TestFalse(TEXT("No stale excess indices remain"), bNeeds);

	// Failure after metadata update and row deletion must restore both tables.
	FACPSessionMetadata FailureMetadata = Metadata;
	FailureMetadata.SessionId = TEXT("replay-rollback-fixture"); FailureMetadata.MessageCount = 1;
	TArray<FACPChatMessage> Original = { Completed[0] };
	Original[0].ContentBlocks[0].Text = TEXT("original durable row");
	TestTrue(TEXT("Seed rollback metadata"), Store.UpsertSession(FailureMetadata));
	TestTrue(TEXT("Seed rollback row"), Store.SaveMessages(FailureMetadata.SessionId, Original));
	TestTrue(TEXT("Install deterministic row failure"), Store.Database->Execute(TEXT(
		"CREATE TRIGGER replay_fixture_fail BEFORE INSERT ON chat_messages_v2 "
		"WHEN NEW.session_id='replay-rollback-fixture' AND NEW.message_index=1 "
		"BEGIN SELECT RAISE(ABORT,'replay fixture failure'); END;")));
	AddExpectedError(TEXT("ChatStore: replay projection failed for replay-rollback-fixture"), EAutomationExpectedErrorFlags::Contains, 1);
	TestFalse(TEXT("Failed projection does not publish partial history"), Store.ReconcileReplayProjection(FailureMetadata, Completed));
	Store.LoadSession(FailureMetadata.SessionId, Stored);
	TestEqual(TEXT("Metadata count rolls back with failed rows"), Stored.MessageCount, 1);
	Loaded.Reset(); Store.LoadMessages(FailureMetadata.SessionId, Loaded);
	if (TestEqual(TEXT("Original row survives failed replacement"), Loaded.Num(), 1))
		TestEqual(TEXT("Original row content is unchanged"), Loaded[0].ContentBlocks[0].Text, Original[0].ContentBlocks[0].Text);
	TestTrue(TEXT("Remove deterministic failure"), Store.Database->Execute(TEXT("DROP TRIGGER replay_fixture_fail;")));
	TestTrue(TEXT("Failed projection can retry successfully"), Store.ReconcileReplayProjection(FailureMetadata, Completed));

	// A superseded replay must neither overwrite a newer projection nor publish
	// a replacement invalidated after the transaction has already prepared rows.
	const int64 BeforeStale = Changes();
	TestFalse(TEXT("Superseded snapshot cannot replace a newer complete projection"),
		Store.ReconcileReplayProjection(FailureMetadata, Original, [] { return false; }));
	TestEqual(TEXT("Superseded snapshot performs no database writes"), Changes(), BeforeStale);
	FACPSessionMetadata CancelMetadata = Metadata;
	CancelMetadata.SessionId = TEXT("replay-cancel-fixture"); CancelMetadata.MessageCount = 1;
	TestTrue(TEXT("Seed cancellation metadata"), Store.UpsertSession(CancelMetadata));
	TestTrue(TEXT("Seed cancellation row"), Store.SaveMessages(CancelMetadata.SessionId, Original));
	int32 EligibilityChecks = 0;
	TestFalse(TEXT("Cancellation immediately before commit rejects publication"),
		Store.ReconcileReplayProjection(CancelMetadata, Completed, [&] { return ++EligibilityChecks < 3; }));
	TestEqual(TEXT("Eligibility is checked before work, transaction and commit"), EligibilityChecks, 3);
	Store.LoadSession(CancelMetadata.SessionId, Stored);
	TestEqual(TEXT("Cancellation rolls metadata back"), Stored.MessageCount, 1);
	Loaded.Reset(); Store.LoadMessages(CancelMetadata.SessionId, Loaded);
	if (TestEqual(TEXT("Cancellation restores the original projection"), Loaded.Num(), 1))
		TestEqual(TEXT("Cancellation retains original content"), Loaded[0].ContentBlocks[0].Text, Original[0].ContentBlocks[0].Text);

	// Deletion between the first check and the queued write must win.
	TestTrue(TEXT("Delete replay projection"), Store.MarkSessionDeleted(Metadata.SessionId));
	const int64 BeforeDeleted = Changes();
	TestFalse(TEXT("Deleted projection is not eligible for reconciliation"), Store.NeedsReplayProjection(Metadata.SessionId, Completed.Num(), bNeeds));
	TestFalse(TEXT("Queued reconciliation cannot resurrect deleted chat"), Store.ReconcileReplayProjection(Metadata, Completed));
	TestFalse(TEXT("Deleted chat remains absent"), Store.LoadSession(Metadata.SessionId, Stored));
	TestEqual(TEXT("Rejected deletion race performs no writes"), Changes(), BeforeDeleted);
	return true;
}
#endif
