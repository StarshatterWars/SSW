// Copyright 2026 Betide Studio. All Rights Reserved.
//
// Append-only ndjson journal, one file per session, under
// <ProjectSaved>/NeoStackAI/Sessions/<sessionId>.ndjson.
//
// Write-ahead log for the cloud session mirror: records carry a monotonically
// increasing seq and a unix-ms timestamp, and the mirror uploads them above the
// server's watermark. Protocol (shared with the cloud mirror — do not change):
//
//   {"seq":0,"ts":...,"kind":"meta","meta":{schema,sessionId,agentId,acpSessionId,cwd,createdAt}}
//   {"seq":N,"ts":...,"kind":"prompt","type":"text","content":"..."} (written BEFORE sending)
//   {"seq":N,"ts":...,"kind":"update","update":{SessionUpdate}}         (verbatim ACP payload)
//   {"seq":N,"ts":...,"kind":"turnEnd","stopReason":"end_turn"}
//   {"seq":N,"ts":...,"kind":"turnError","error":{code,message}}
//   {"seq":N,"ts":...,"kind":"permissionRequest","permissionId":...,"request":{...}}
//   {"seq":N,"ts":...,"kind":"permissionResolved","permissionId":...,"outcome":{...}}
//
// A crash mid-stream loses nothing already appended; a session whose last
// records are updates with no turnEnd renders as "interrupted".

#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"
#if WITH_DEV_AUTOMATION_TESTS
#include "HAL/Event.h"
#endif

class IFileHandle;

class FNeoStackSessionJournal final
{
public:
	inline static constexpr int32 SchemaVersion = 1;
	FNeoStackSessionJournal();

	static FString SessionsDirectory();
	static FString FilePathFor(const FString& SessionId);

	~FNeoStackSessionJournal();

	/** Creates the journal file and writes the seq-0 meta record. Fails if it already exists. */
	bool Create(const FString& SessionId, const FString& AgentId, const FString& AcpSessionId, const FString& Cwd);

	/**
	 * Opens an existing journal for appending, continuing seq from the last
	 * record in the file. Used when a session with a journal becomes live again.
	 */
	bool OpenExisting(const FString& SessionId);

	/**
	 * Creates a journal for an ADOPTED session from the server's replay rows
	 * (wire shape {seq, ts, kind, payload}) — each row is flattened back to
	 * the journal line shape and written verbatim, and appends continue above
	 * the last replayed seq so uploads stay over the server's watermark.
	 * Fails if the file already exists.
	 */
	bool CreateFromServerRows(const FString& SessionId, const TArray<TSharedPtr<FJsonValue>>& Rows);

	/**
	 * Appends one record. Kind-specific payload fields must already be set on
	 * Record; seq and ts are injected here. Returns the seq assigned, or
	 * INDEX_NONE on write failure (logged — callers treat the journal as
	 * best-effort but the failure is never silent).
	 */
	int64 Append(const TSharedRef<FJsonObject>& Record);

	bool IsOpen() const;
	int64 LastSeq() const { return Seq; }

	/**
	 * Queues a coalesced OS page-cache sync on the worker pool. Append remains
	 * synchronous; platform handles conservatively serialize append and flush.
	 */
	void FlushToDisk();

	/** Durably records deletion intent, then closes and removes this journal on
	 * a worker. Returns false only when the intent could not be persisted;
	 * failed unlinks keep the marker for a later editor-start retry. Used only
	 * after the server's SESSION_DELETED tombstone is authoritative. */
	bool Delete();
	static bool DeleteClosed(const FString& SessionId);
	static FString DeletionIntentPathFor(const FString& SessionId);
	/** Retries durable deletion markers left by a prior editor process. */
	static int32 RetryPendingDeletions(const FString& Directory);

	/** Cap the sessions folder by evicting least-recently-written closed
	 * journals. Active session ids are never candidates. Returns files removed. */
	static int32 PruneDirectory(const FString& Directory,
		const TSet<FString>& ActiveSessionIds, int64 MaxBytes);
	static int32 PruneClosedSessions(const TSet<FString>& ActiveSessionIds,
		int64 MaxBytes = 500ll * 1024ll * 1024ll);

	/**
	 * Parses every complete record line of a session's journal file into
	 * OutRecords (objects). Shared-read safe against a live appender. Returns
	 * false when the file cannot be read.
	 */
	static bool ReadRecords(const FString& SessionId, TArray<TSharedPtr<FJsonValue>>& OutRecords);

#if WITH_DEV_AUTOMATION_TESTS
	struct FFlushTestGate
	{
		FEventRef Entered{EEventMode::ManualReset};
		FEventRef Release{EEventMode::ManualReset};
		FEventRef Finished{EEventMode::ManualReset};
	};
	void SetFlushGateForTest(const TSharedPtr<FFlushTestGate, ESPMode::ThreadSafe>& Gate);
	int32 ScheduledFlushCountForTest() const;
#endif

private:
	void Close(bool bScheduleFlush = true);

	struct FIoState;
	TSharedRef<FIoState, ESPMode::ThreadSafe> IoState;
	FString SessionId;
	int64 Seq = -1;
	bool bDeleteScheduled = false;
	bool bActiveRegistered = false;
	friend class FJournalFlushCoalescingTest;
};
