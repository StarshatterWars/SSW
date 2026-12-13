// Copyright 2026 Betide Studio. All Rights Reserved.
#include "Chat/ChatStore.h"
#include "SQLitePreparedStatement.h"
#include "Misc/ScopeLock.h"

bool FNeoStackChatStore::LoadMessageSearchPage(const FString& SessionId, int32 AfterIndex, FNeoStackStoredSearchPage& OutPage)
{
	OutPage = {};
	struct FRaw { int32 Index = INDEX_NONE; FString Json; };
	TArray<FRaw> Raw;
	{
		FScopeLock Guard(&Lock);
		if (SessionId.IsEmpty() || !OpenIfNeeded()) return false;
		// SQLite gates the value before Unreal copies it. UTF-16 is at most twice
		// the UTF-8 byte length; even the next lookahead value is bounded to 1 MiB.
		auto Query = Database->PrepareStatement(TEXT("SELECT message_index, length(CAST(message_json AS BLOB)), "
			"CASE WHEN length(CAST(message_json AS BLOB))<=524288 THEN message_json ELSE '' END "
			"FROM chat_messages_v2 WHERE session_id=?1 AND message_index>?2 ORDER BY message_index ASC LIMIT 65;"));
		if (!Query.IsValid()) return false;
		if (!Query.SetBindingValueByIndex(1, SessionId) || !Query.SetBindingValueByIndex(2, AfterIndex)) return false;
		int64 Characters = 0;
		bool bInvalidRow = false;
		const auto Count = Query.Execute([&](const FSQLitePreparedStatement& Row)
		{
			if (OutPage.RowsScanned == 64) { OutPage.bHasMore = true; return ESQLitePreparedStatementExecuteRowResult::Stop; }
			FRaw Entry; int64 Bytes = 0, Index = INDEX_NONE;
			ESQLiteColumnType IndexType;
			if (!Row.GetColumnTypeByIndex(0, IndexType) || IndexType != ESQLiteColumnType::Integer
				|| !Row.GetColumnValueByIndex(0, Index) || Index < 0 || Index > MAX_int32 || Index <= AfterIndex || !Row.GetColumnValueByIndex(1, Bytes) || Bytes < 0)
			{ bInvalidRow = true; return ESQLitePreparedStatementExecuteRowResult::Stop; }
			Entry.Index = static_cast<int32>(Index);
			if (Bytes <= 524288)
			{
				if (!Row.GetColumnValueByIndex(2, Entry.Json)) { bInvalidRow = true; return ESQLitePreparedStatementExecuteRowResult::Stop; }
				if (Characters + Entry.Json.Len() > 524288)
				{ OutPage.bHasMore = true; return ESQLitePreparedStatementExecuteRowResult::Stop; }
				Characters += Entry.Json.Len();
				Raw.Add(MoveTemp(Entry));
			}
			else ++OutPage.SkippedLargeRows;
			OutPage.NextAfterIndex = Bytes <= 524288 ? Raw.Last().Index : Entry.Index;
			++OutPage.RowsScanned;
			return ESQLitePreparedStatementExecuteRowResult::Continue;
		});
		if (Count < 0 || bInvalidRow) { OutPage = {}; return false; }
		if (AfterIndex == INDEX_NONE && OutPage.RowsScanned == 0)
		{
			auto Legacy = Database->PrepareStatement(TEXT("SELECT 1 FROM chat_messages WHERE session_id=?1 LIMIT 1;"));
			if (!Legacy.IsValid()) return false;
			if (!Legacy.SetBindingValueByIndex(1, SessionId)) return false;
			if (Legacy.Execute([&](const FSQLitePreparedStatement&) { OutPage.bRequiresLegacyMigration = true; return ESQLitePreparedStatementExecuteRowResult::Stop; }) < 0) return false;
		}
	}
	// Decode and discard all canonical/image metadata on the worker after releasing
	// the store lock. Only small search snippets will cross back to Slate.
	for (auto& Entry : Raw)
	{
		FNeoStackStoredMessage Message; Message.MessageIndex = Entry.Index;
		if (!JsonToMessage(SessionId, Entry.Json, Message.Message, false)) { OutPage = {}; return false; }
		Entry.Json.Empty(); OutPage.Messages.Add(MoveTemp(Message));
	}
	return true;
}
