// Copyright 2026 Betide Studio. All Rights Reserved.
#include "NativeChat/NativeChatSessionExport.h"
#include "NativeChat/NativeChatSessionActions.h"
#include "Chat/ChatStore.h"
#include "SQLitePreparedStatement.h"
#include "Dom/JsonObject.h"
#include "HAL/FileManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonSerializer.h"
#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeChatSessionActionsTest, "NeoStack.NativeChat.Sessions.PersistenceAndFullExport",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeChatSessionActionsTest::RunTest(const FString&)
{
	using namespace NeoStackNativeChat;
	FNeoStackChatStore Store;
	Store.Database = MakeUnique<FSQLiteDatabase>();
	if (!TestTrue(TEXT("Open isolated store"), Store.Database->Open(TEXT(":memory:")))) return false;
	Store.bInitialized = true;
	if (!TestTrue(TEXT("Create schema"), Store.CreateSchema())) { Store.Shutdown(); return false; }
	FACPSessionMetadata Metadata;
	Metadata.SessionId = TEXT("native-action-fixture"); Metadata.AgentName = TEXT("fixture"); Metadata.Title = TEXT("Original title");
	Metadata.AgentSessionId = TEXT("provider-id"); Metadata.ModelId = TEXT("model-id");
	Metadata.CreatedAt = Metadata.LastModifiedAt = FDateTime(2026, 9, 7, 12, 0, 0); Metadata.MessageCount = 237;
	TestTrue(TEXT("Persist metadata"), Store.UpsertSession(Metadata));
	TArray<FACPChatMessage> Messages;
	for (int32 Index = 0; Index < Metadata.MessageCount; ++Index)
	{
		FACPChatMessage Message; Message.Role = Index % 2 ? EACPMessageRole::Assistant : EACPMessageRole::User;
		FACPContentBlock Block; Block.Text = FString::Printf(TEXT("Exact message %d"), Index);
		Message.ContentBlocks.Add(MoveTemp(Block)); Messages.Add(MoveTemp(Message));
	}
	FACPContentBlock Tool; Tool.Type = EACPContentBlockType::ToolResult;
	Tool.ToolResultContent = FString::ChrN(130000, TEXT('x')) + TEXT("\n````\nExact tool tail survives");
	Messages[236].ContentBlocks.Add(Tool);
	TestTrue(TEXT("Save complete long transcript"), Store.SaveMessages(Metadata.SessionId, Messages));
	FACPSessionMetadata Stale = Metadata; Stale.MessageCount = 1; Stale.ModelId = TEXT("stale-model"); Stale.LastModifiedAt = FDateTime();
	TestTrue(TEXT("Rename succeeds with stale metadata"), Store.RenameStoredSession(Stale, TEXT("  Renamed chat  ")));
	FACPSessionMetadata Renamed;
	TestTrue(TEXT("Renamed row remains available"), Store.LoadSession(Metadata.SessionId, Renamed));
	TestEqual(TEXT("Title trimmed and committed"), Renamed.Title, FString(TEXT("Renamed chat")));
	TestTrue(TEXT("Stored title is authoritative"), Renamed.bHasCustomTitle);
	TestEqual(TEXT("Rename cannot overwrite message count"), Renamed.MessageCount, Metadata.MessageCount);
	TestEqual(TEXT("Rename cannot overwrite model"), Renamed.ModelId, Metadata.ModelId);
	TestEqual(TEXT("Rename preserves provider-native resume ID"), Renamed.AgentSessionId, Metadata.AgentSessionId);
	TestTrue(TEXT("Rename preserves transcript recency"), Renamed.LastModifiedAt == Metadata.LastModifiedAt);
	TestTrue(TEXT("A stale automatic snapshot can still update ordinary metadata"), Store.UpsertSession(Metadata));
	FACPSessionMetadata AfterInterleave;
	TestTrue(TEXT("Read after automatic snapshot interleaves with pending rename completion"), Store.LoadSession(Metadata.SessionId, AfterInterleave));
	TestEqual(TEXT("Stale automatic snapshot cannot undo durable rename"), AfterInterleave.Title, Renamed.Title);
	TestTrue(TEXT("Stale automatic snapshot cannot clear custom-title ownership"), AfterInterleave.bHasCustomTitle);
	TestTrue(TEXT("A second intentional rename replaces an existing custom title"), Store.RenameStoredSession(Renamed, TEXT("Second custom title")));
	TestTrue(TEXT("An older custom-title snapshot can arrive afterward"), Store.UpsertSession(Renamed));
	TestTrue(TEXT("Read canonical title after old custom snapshot"), Store.LoadSession(Metadata.SessionId, Renamed));
	TestEqual(TEXT("Even an older custom snapshot cannot undo the second rename"), Renamed.Title, FString(TEXT("Second custom title")));

	FString Error;
	FNativeTranscriptExport Export;
	const FString TestRoot = FPaths::ProjectIntermediateDir() / TEXT("NativeSessionExportTests");
	if (TestTrue(TEXT("Prepare unique export"), StartTranscriptExport(Export, Renamed, Error, TestRoot)))
	{
		int32 After = INDEX_NONE, Pages = 0;
		for (;;)
		{
			FNeoStackStoredMessagePage Page;
			if (!TestTrue(TEXT("Read a bounded forward page"), Store.LoadMessagesAfter(Metadata.SessionId, After, 100, Page))) break;
			if (!TestTrue(TEXT("Verify original indices"), ValidateStoredExportPage(Page, After, Error))) break;
			TArray<FACPChatMessage> Owned;
			for (auto& Stored : Page.Messages) Owned.Add(MoveTemp(Stored.Message));
			if (!TestTrue(TEXT("Write exact page"), AppendStoredExportPage(Export, Metadata.SessionId, Owned, Error))) break;
			++Pages; After = Page.NextAfterIndex;
			if (!Page.bHasNewer || Pages > 10) break;
		}
		TestTrue(TEXT("Export traversed multiple windows"), Pages >= 3);
		TestEqual(TEXT("Every message exported"), Export.MessagesWritten, 237);
		TestTrue(TEXT("Complete stored coverage validates"), ValidateStoredExportCompletion(Store, Renamed, Export.MessagesWritten, Error));
		TestFalse(TEXT("A loaded preview window cannot pass full export validation"), ValidateStoredExportCompletion(Store, Renamed, 100, Error));
		FString Contents;
		TestTrue(TEXT("Read prepared Markdown"), FFileHelper::LoadFileToString(Contents, *Export.MarkdownTemporary));
		TestTrue(TEXT("Oldest message included"), Contents.Contains(TEXT("Exact message 0")));
		TestTrue(TEXT("Newest message included"), Contents.Contains(TEXT("Exact message 236")));
		TestTrue(TEXT("Long tool result is never silently truncated"), Contents.Contains(Tool.ToolResultContent));
		TestTrue(TEXT("Embedded fences are contained by a longer fence"), Contents.Contains(TEXT("`````\n")));
		TestFalse(TEXT("Partial file is not advertised as final Markdown"), IFileManager::Get().FileExists(*Export.MarkdownPath));
		DiscardTranscriptExport(Export);
		TestFalse(TEXT("Cancel removes owned partial file"), IFileManager::Get().FileExists(*Export.MarkdownTemporary));
	}
	FNeoStackStoredMessagePage Gap;
	Gap.Messages.AddDefaulted_GetRef().MessageIndex = 101;
	TestFalse(TEXT("History gap refuses incomplete export"), ValidateStoredExportPage(Gap, 99, Error));
	Gap = {}; Gap.bHasNewer = true;
	TestFalse(TEXT("Empty continuation cannot loop"), ValidateStoredExportPage(Gap, 99, Error));
	TestTrue(TEXT("Mark session deleted"), Store.MarkSessionDeleted(Metadata.SessionId));
	TestFalse(TEXT("Stale rename never resurrects a deletion"), Store.RenameStoredSession(Stale, TEXT("Must not reappear")));
	TestFalse(TEXT("Deleted chat remains hidden"), Store.LoadSession(Metadata.SessionId, Renamed));
	TestFalse(TEXT("Deleted transcript cannot be called complete"), ValidateStoredExportCompletion(Store, Metadata, 237, Error));
	FACPSessionMetadata CatalogOnly = Metadata; CatalogOnly.SessionId = TEXT("catalog-only-chat"); CatalogOnly.MessageCount = 0;
	TestTrue(TEXT("Unopened catalog chat can be renamed"), Store.RenameStoredSession(CatalogOnly, TEXT("Catalog custom title")));
	TestTrue(TEXT("Catalog custom title has a durable row"), Store.LoadSession(CatalogOnly.SessionId, Renamed));
	TestEqual(TEXT("Catalog custom title stored"), Renamed.Title, FString(TEXT("Catalog custom title")));
	TestTrue(TEXT("Committed rename receipt survives cancellation before job publication"),
		ExerciseNativeMutationReceiptCancellationForTest([&Store, CatalogOnly] { return Store.RenameStoredSession(CatalogOnly, TEXT("Committed before cancellation")); }));
	TestTrue(TEXT("Read actual rename after canceled result publication"), Store.LoadSession(CatalogOnly.SessionId, Renamed));
	TestEqual(TEXT("Worker committed the exact requested title"), Renamed.Title, FString(TEXT("Committed before cancellation")));
	TestTrue(TEXT("Committed deletion receipt survives cancellation before job publication"),
		ExerciseNativeMutationReceiptCancellationForTest([&Store, CatalogOnly] { return Store.MarkSessionDeleted(CatalogOnly.SessionId); }));
	TestFalse(TEXT("Worker committed the tombstone despite canceled publication"), Store.LoadSession(CatalogOnly.SessionId, Renamed));
	Store.Shutdown();
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeChatRuntimeExportTest, "NeoStack.NativeChat.Sessions.RuntimeExportAndTerminal",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeChatRuntimeExportTest::RunTest(const FString&)
{
	using namespace NeoStackNativeChat;
	FString Error, Command;
	TestTrue(TEXT("Claude normal resume command"), BuildNativeTerminalCommand(TEXT("claude-acp"), TEXT("Claude Agent"), TEXT("native-provider-id"), Command, Error));
	TestFalse(TEXT("Never port the old permission bypass"), Command.Contains(TEXT("skip-permissions")));
	TestTrue(TEXT("Uses provider native ID"), Command.Contains(TEXT("native-provider-id")));
	TestTrue(TEXT("Registry identity wins over a legacy display name"), BuildNativeTerminalCommand(TEXT("codex-acp"), TEXT("Claude Agent"), TEXT("id"), Command, Error) && Command.StartsWith(TEXT("codex resume ")));
	const FString Hostile = TEXT("id'; Write-Output $env:PATH; '");
	TestTrue(TEXT("Opaque session IDs remain literal"), BuildNativeTerminalCommand(TEXT("gemini"), TEXT("Gemini"), Hostile, Command, Error));
#if PLATFORM_WINDOWS
	TestEqual(TEXT("PowerShell single quotes are doubled"), Command, FString(TEXT("gemini --resume 'id''; Write-Output $env:PATH; '''")));
#endif
	TestFalse(TEXT("Newline session ID rejected"), BuildNativeTerminalCommand(TEXT("claude-acp"), TEXT("Claude Agent"), TEXT("id\nwhoami"), Command, Error));
	TestFalse(TEXT("Unsupported provider reports unavailable"), BuildNativeTerminalCommand(TEXT("custom"), TEXT("fixture"), TEXT("id"), Command, Error));
	TestTrue(TEXT("Initial cursor advances"), IsAdvancingRuntimeExportCursor(FString(), TEXT("128")));
	TestTrue(TEXT("Subsequent cursor advances"), IsAdvancingRuntimeExportCursor(TEXT("128"), TEXT("256")));
	TestFalse(TEXT("Repeated cursor cannot loop"), IsAdvancingRuntimeExportCursor(TEXT("128"), TEXT("128")));
	TestFalse(TEXT("Backward cursor rejected"), IsAdvancingRuntimeExportCursor(TEXT("128"), TEXT("127")));
	TestFalse(TEXT("Signed cursor rejected"), IsAdvancingRuntimeExportCursor(TEXT("128"), TEXT("-1")));
	TestFalse(TEXT("Non-numeric cursor rejected"), IsAdvancingRuntimeExportCursor(TEXT("128"), TEXT("256x")));
	TestFalse(TEXT("Overflow cursor rejected"), IsAdvancingRuntimeExportCursor(TEXT("128"), TEXT("18446744073709551616")));
	FACPSessionMetadata Metadata; Metadata.Title = TEXT("Runtime export fixture"); Metadata.SessionId = TEXT("fixture");
	FNativeTranscriptExport Export;
	if (TestTrue(TEXT("Start isolated runtime export"), StartTranscriptExport(Export, Metadata, Error, FPaths::ProjectIntermediateDir() / TEXT("NativeSessionExportTests"))))
	{
		TSharedPtr<FJsonObject> Page;
		const FString First = TEXT(R"({"records":[{"kind":"prompt","payload":{"content":[{"type":"text","text":"First user message"}]}},{"kind":"update","payload":{"update":{"sessionUpdate":"agent_message_chunk","content":{"type":"text","text":"Exact "}}}}],"nextCursor":"2"})");
		TestTrue(TEXT("Parse first fixture page"), FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(First), Page));
		FString Cursor;
		TestTrue(TEXT("Write first runtime page"), AppendRuntimeExportPage(Export, Page, Cursor, Error));
		TestEqual(TEXT("Forward cursor retained"), Cursor, FString(TEXT("2")));
		const FString Second = TEXT(R"({"records":[{"kind":"update","payload":{"update":{"sessionUpdate":"agent_message_chunk","content":{"type":"text","text":"answer tail"}}}},{"kind":"meta","payload":{"preserveThisUnknownProviderField":"exact metadata"}}],"nextCursor":null})");
		TestTrue(TEXT("Parse final fixture page"), FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Second), Page));
		TestTrue(TEXT("Write final runtime page"), AppendRuntimeExportPage(Export, Page, Cursor, Error));
		TestTrue(TEXT("Terminal cursor is empty"), Cursor.IsEmpty());
		TestEqual(TEXT("All canonical records included"), Export.RecordsWritten, 4);
		FString Markdown, Journal;
		TestTrue(TEXT("Read runtime Markdown"), FFileHelper::LoadFileToString(Markdown, *Export.MarkdownTemporary));
		TestTrue(TEXT("Streaming chunks join across page boundaries"), Markdown.Contains(TEXT("Exact answer tail")));
		TestTrue(TEXT("Read complete raw journal"), FFileHelper::LoadFileToString(Journal, *Export.JournalTemporary));
		TestTrue(TEXT("Unknown provider metadata is retained losslessly"), Journal.Contains(TEXT("preserveThisUnknownProviderField")));
		TArray<FString> Lines; Journal.ParseIntoArrayLines(Lines);
		TestEqual(TEXT("Exactly one line per durable record"), Lines.Num(), 4);
		Page = MakeShared<FJsonObject>(); Page->SetArrayField(TEXT("records"), TArray<TSharedPtr<FJsonValue>>());
		TestFalse(TEXT("Missing terminal cursor is not silent EOF"), AppendRuntimeExportPage(Export, Page, Cursor, Error));
		Page->SetStringField(TEXT("nextCursor"), TEXT("99"));
		TestFalse(TEXT("Malformed empty continuation rejected"), AppendRuntimeExportPage(Export, Page, Cursor, Error));
		TestTrue(TEXT("Publish complete output"), FinishTranscriptExport(Export, true, Error));
		TestTrue(TEXT("Markdown published only after completion"), IFileManager::Get().FileExists(*Export.MarkdownPath));
		TestTrue(TEXT("Companion complete journal published"), IFileManager::Get().FileExists(*Export.JournalPath));
		IFileManager::Get().Delete(*Export.MarkdownPath); IFileManager::Get().Delete(*Export.JournalPath);
		IFileManager::Get().DeleteDirectory(*Export.Directory, false, false);
	}
	FNativeTranscriptExport Empty;
	TestFalse(TEXT("Missing journal never silently exports an empty conversation"), FinishTranscriptExport(Empty, true, Error));
	return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeChatPublicationIdentityTest, "NeoStack.NativeChat.Sessions.PublicationAndCurrentIdentity",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeChatPublicationIdentityTest::RunTest(const FString&)
{
	using namespace NeoStackNativeChat;
	FACPSessionMetadata Metadata;
	Metadata.SessionId = TEXT("publication-identity-fixture"); Metadata.AgentName = TEXT("Claude Agent");
	Metadata.Title = TEXT("Isolated publication fixture"); Metadata.AgentSessionId = TEXT("fresh-stored-id");
	FString Folder = TEXT("stored-folder"), Command, Error;
	TestFalse(TEXT("Foreign chat cannot replace fresh stored identity"), ApplyNativeTerminalIdentity(Metadata, Folder,
		{TEXT("another-chat"), TEXT("Codex"), TEXT("foreign-id"), TEXT("foreign-folder")}));
	TestEqual(TEXT("Fresh stored ID remains when no current row matches"), Metadata.AgentSessionId, FString(TEXT("fresh-stored-id")));
	TestEqual(TEXT("Foreign working folder ignored"), Folder, FString(TEXT("stored-folder")));
	TestTrue(TEXT("Matching current runtime row supersedes stored identity"), ApplyNativeTerminalIdentity(Metadata, Folder,
		{Metadata.SessionId, TEXT("Claude Agent"), TEXT("reconnected-id"), TEXT("current-folder")}));
	TestEqual(TEXT("Current working folder wins"), Folder, FString(TEXT("current-folder")));
	TestTrue(TEXT("Command uses reconnected provider conversation"), BuildNativeTerminalCommand(TEXT("claude-acp"), Metadata.AgentName,
		Metadata.AgentSessionId, Command, Error) && Command.Contains(TEXT("reconnected-id")) && !Command.Contains(TEXT("fresh-stored-id")));
	TestTrue(TEXT("Current unknown ID explicitly clears obsolete identity"), ApplyNativeTerminalIdentity(Metadata, Folder,
		{Metadata.SessionId, TEXT("Claude Agent"), FString(), FString()}));
	TestFalse(TEXT("Cannot resume obsolete provider conversation"), BuildNativeTerminalCommand(TEXT("claude-acp"), Metadata.AgentName,
		Metadata.AgentSessionId, Command, Error));
	TestTrue(TEXT("Unknown runtime folder never advertises the old folder"), Folder.IsEmpty());

	auto Export = MakeShared<FNativeTranscriptExport, ESPMode::ThreadSafe>();
	if (!TestTrue(TEXT("Start isolated publication"), StartTranscriptExport(*Export, Metadata, Error,
		FPaths::ProjectIntermediateDir() / TEXT("NativeSessionExportTests")))) return false;
	FACPChatMessage Message; Message.Role = EACPMessageRole::Assistant;
	FACPContentBlock Block; Block.Text = TEXT("Published cancellation sentinel"); Message.ContentBlocks.Add(MoveTemp(Block));
	TArray<FACPChatMessage> Messages; Messages.Add(MoveTemp(Message));
	if (!TestTrue(TEXT("Write fixture"), AppendStoredExportPage(*Export, Metadata.SessionId, Messages, Error))
		|| !TestTrue(TEXT("Publish fixture atomically"), FinishTranscriptExport(*Export, false, Error))) return false;
	TestTrue(TEXT("Rejected cleanup still completes as published success"), ExerciseNativePublishedCleanupRejectionForTest(Export));
	FString Saved;
	TestTrue(TEXT("Published file survives cancellation and cleanup refusal"), FFileHelper::LoadFileToString(Saved, *Export->MarkdownPath));
	TestTrue(TEXT("Published contents retained"), Saved.Contains(TEXT("Published cancellation sentinel")));
	IFileManager::Get().Delete(*Export->MarkdownPath);
	IFileManager::Get().DeleteDirectory(*Export->Directory, false, false);
	return true;
}
#endif
