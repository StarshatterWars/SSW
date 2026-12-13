// Copyright 2026 Betide Studio. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "ACPSessionTypes.h"
#include "Chat/ChatStoreSnapshot.h"
#include "SQLiteDatabase.h"

class FJsonObject;
struct FNeoStackHistoryWrite;
enum class ENeoStackHistoryCommit : uint8;

enum class ENeoStackStoredMessagesRead : uint8
{
	Missing,
	Loaded,
	Error
};

struct NEOSTACKAI_API FNeoStackStoredSession
{
	FACPSessionMetadata Metadata;
	bool bIsDeleted = false;
};

struct NEOSTACKAI_API FNeoStackStoredMessage
{
	int32 MessageIndex = INDEX_NONE;
	FACPChatMessage Message;
};

struct NEOSTACKAI_API FNeoStackStoredMessagePage
{
	/** Ascending original indices, suitable for prepending without renumbering. */
	TArray<FNeoStackStoredMessage> Messages;
	int32 NextBeforeIndex = INDEX_NONE;
	int32 NextAfterIndex = INDEX_NONE;
	bool bHasOlder = false;
	bool bHasNewer = false;
	/** Legacy blobs require explicit migration; a bounded read never loads them implicitly. */
	bool bRequiresLegacyMigration = false;
};

struct NEOSTACKAI_API FNeoStackStoredSearchPage
{
	TArray<FNeoStackStoredMessage> Messages;
	int32 NextAfterIndex = INDEX_NONE;
	int32 RowsScanned = 0, SkippedLargeRows = 0;
	bool bHasMore = false, bRequiresLegacyMigration = false;
};

/** Bounded worker-owned compare-and-swap input, prepared by the store. */
struct FNeoStackPreparedImageSidecar
{
	FString SessionId, FileName, BeforeJson, AfterJson;
	int32 MessageIndex = INDEX_NONE;
	FGuid StoreGeneration;
};

/**
 * Local SQLite projection for NeoStack chat history.
 *
 * This store is a NeoStack-owned local projection: it makes session list and
 * message detail loading local and fast for WebUI, relay, and future clients,
 * while ACP/native provider IDs remain the source of truth for live continuation.
 */
class NEOSTACKAI_API FNeoStackChatStore
{
public:
	static FNeoStackChatStore& Get();

	bool Initialize();
	bool IsAvailable();

	// Closes the underlying SQLite handle. Must be called during module shutdown —
	// the Meyers-singleton destructor would otherwise run at C++ static teardown,
	// after SQLiteCore is gone, and FSQLiteDatabase's destructor asserts unless
	// Close() has been called first.
	void Shutdown();

	bool UpsertSession(const FACPSessionMetadata& Metadata);
	/** Worker-only token capture; ordinary synchronous mutations retire this epoch. */
	bool CaptureProducerWriteToken(const FString& SessionId, FGuid& OutGeneration, uint64& OutEpoch,
		const FNeoStackStoredHistoryBaseline* InitialBaseline = nullptr, bool bRequireMissing = false);
	/** Reads metadata, transcript and its initial write authority in one transaction. */
	bool LoadSessionForProducer(const FString& SessionId, FACPSessionMetadata& OutMetadata,
		TArray<FACPChatMessage>& OutMessages, FNeoStackStoredHistoryBaseline& OutBaseline, FString& Error);
	/** Checked worker sink; obsolete tokens never resurrect history or block later sessions. */
	ENeoStackHistoryCommit CommitProducerWrite(const FNeoStackHistoryWrite& Write, FString& Error);
	bool MarkSessionDeleted(const FString& SessionId);
	/** Atomic user rename. Never revives a deleted row or overwrites transcript metadata.
	 * A catalog-only chat can supply its known metadata for an initial local row. */
	bool RenameStoredSession(const FACPSessionMetadata& KnownMetadata, const FString& NewTitle);
	bool LoadSession(const FString& SessionId, FACPSessionMetadata& OutMetadata);
	TArray<FNeoStackStoredSession> ListSessions();
	/** Bounded, literal title search. Call from a worker when used by a UI. */
	bool ListSessionsPage(const FString& Search, int32 Offset, int32 Limit,
		TArray<FNeoStackStoredSession>& OutSessions, bool& bHasMore);

	/**
	 * Full-transcript rewrite (session create/clear/replay-reset/migration).
	 * Non-const: first-time image persistence stamps StoredFileName on the
	 * messages so later saves serialize sidecar references, not base64.
	 */
	bool SaveMessages(const FString& SessionId, TArray<FACPChatMessage>& Messages);

	/**
	 * Delta write of a single message row — the streaming hot path; avoids
	 * rewriting the whole transcript per event.
	 */
	bool SaveMessage(const FString& SessionId, int32 MessageIndex, FACPChatMessage& Message);
	/** Worker-only bounded preparation of an existing accepted user row. Parsing
	 * is outside Lock; Commit compares the exact original serialized row. */
	bool PrepareUserImageSidecar(const FString& SessionId, int32 MessageIndex, const FGuid& MessageId,
		const FGuid& AttachmentId, const FString& MimeType, const FString& FileName, FNeoStackPreparedImageSidecar& Out);
	// Discriminated recorded assistant image; user attachment wrappers keep their
	// original role/part0/presentation validation unchanged.
	bool PrepareAssistantImageSidecar(const FString& SessionId, int32 MessageIndex, const FGuid& MessageId,
		int32 PartIndex, const FGuid& MediaId, const FString& MimeType, const FString& FileName, FNeoStackPreparedImageSidecar& Out);
	/** Call after the exclusively created sidecar is fully written. No upsert or
	 * resurrection; publication happens under Lock before ordinary saves resume. */
	bool CommitUserImageSidecar(const FNeoStackPreparedImageSidecar& Prepared,
		const TSharedRef<FACPImageSidecarPublication, ESPMode::ThreadSafe>& Publication);

	/** Missing has no v2 or legacy rows. Loaded may be an explicitly empty
	 * legacy transcript. Errors never return a partial transcript or imply absence.
	 * The bool remains true only for Loaded for existing callers. */
	bool LoadMessages(const FString& SessionId, TArray<FACPChatMessage>& OutMessages,
		ENeoStackStoredMessagesRead* OutRead = nullptr, bool bMigrateLegacy = true);
	/** Read-only newest-first query returned in display order. INDEX_NONE starts at the tail.
	 * Limits rows (max 200) and serialized text per page (1 MiB, except one oversized
	 * message to guarantee progress). Never rewrites/migrates the transcript. */
	bool LoadMessagesBefore(const FString& SessionId, int32 BeforeIndex, int32 Limit,
		FNeoStackStoredMessagePage& OutPage);
	/** Forward seek with the same row/byte bounds. INDEX_NONE starts at the beginning. */
	bool LoadMessagesAfter(const FString& SessionId, int32 AfterIndex, int32 Limit,
		FNeoStackStoredMessagePage& OutPage);
	/** Worker-only search scan: at most 64 rows and 1 MiB UTF-16 source per page.
	 * Oversized rows are skipped before copying JSON; the count is user-visible.
	 * Does not hydrate images, migrate old blobs, or install snapshot triggers. */
	bool LoadMessageSearchPage(const FString& SessionId, int32 AfterIndex, FNeoStackStoredSearchPage& OutPage);

	/** Worker snapshot capture.
	 * First valid capture lazily installs/verifies durable tracking under the store
	 * lock. A failed activation stays Unavailable until this handle is reopened;
	 * repeated capture calls never retry DDL. Ordinary history use does not enable
	 * tracking, and already-installed triggers survive reopen. Ready can describe
	 * Missing/Deleted; it never authorizes resurrection. */
	ENeoStackStoredSnapshotResult CaptureHistoryBaseline(const FString& SessionId,
		FNeoStackStoredHistoryBaseline& OutBaseline);
	/** Read-only comparison. A later writer still needs its own transaction CAS. */
	ENeoStackStoredSnapshotResult ValidateHistoryBaseline(const FNeoStackStoredHistoryBaseline& Expected);
	/** Exact raw v2 rows at Expected, with original indices. Hard limit: 200 rows,
	 * 1 MiB bytes per page AND row. Oversized first rows refuse; legacy blobs are
	 * never migrated/read by this API. Only Ready gives a usable page. */
	ENeoStackStoredSnapshotResult ReadRawHistoryPage(const FNeoStackStoredHistoryBaseline& Expected,
		int32 AfterIndex, int32 Limit, FNeoStackStoredRawMessagePage& OutPage);

	/** Worker-only replay completion checks. Current contiguous projections avoid
	 * a transcript copy/rewrite; a persisted streaming tail requires repair too.
	 * Deleted sessions and unavailable storage return false. */
	bool NeedsReplayProjection(const FString& SessionId, int32 ExpectedCount, bool& bOutNeedsWrite);
	/** Atomically reconcile a completed replay, rechecking coverage and deletion
	 * under the store lock. The caller must block live writes until completion.
	 * MayWrite reads only a shared thread-safe eligibility token; cancellation
	 * before commit rolls back the entire replacement. */
	bool ReconcileReplayProjection(const FACPSessionMetadata& Metadata, TArray<FACPChatMessage>& CompletedMessages,
		TFunction<bool()> MayWrite = {});

	bool UpsertProviderBinding(
		const FString& SessionId,
		const FString& ProviderId,
		const FString& Transport,
		const FString& AgentConfigId,
		const FString& ResumeCursorJson,
		const FString& RuntimePayloadJson,
		const FString& Status);

	/** Sidecar image directory for a session — used by the file-local
	 *  persistence helpers in ChatStore.cpp as well as the members. */
	static FString ImageDirectory(const FString& SessionId);

private:
	friend class FChatHistoryStoreSinkTest;
	friend class FChatHistoryDurableOwnershipTest;
	friend class FNativeAssistantImageIngressTest;
	friend class FNativeChatUserImageCaptureTest;
	friend class FNativeChatUserImagePersistenceTest;
	friend class FNativeChatStoredHistoryTest;
	friend class FNativeChatHistorySearchTest;
	friend class FNativeHistorySearchInteractionFixture;
	friend class FNativeChatStoredSourceOracleTest;
	friend class FNativeChatCloseCheckpointTest;
	friend class FNativeHistoryPersistenceFixture;
	friend class FNativePersistencePerformanceFixture;
	friend class FRuntimeReplayProjectionTest;
	friend class FRuntimeReplayWorkerStoreTest;
	friend class FNativeChatSerializationOracleTest;
	friend class FNativeChatSerializationStoreTest;
	friend class FNativePromptPresentationStoreTest;
	friend class FNativePromptPresentationReadAdmissionTest;
	friend class FNativeChatSerializationBenchmarkTest;
	friend class FNativeChatSessionActionsTest;
	friend class FChatStoreSnapshotFixture;
	FNeoStackChatStore() = default;
	~FNeoStackChatStore();

	bool OpenIfNeeded();
	bool CreateSchema();
	bool CreateRevisionSchema();
	bool InstallRevisionSchemaInternal();
	bool VerifyRevisionSourceKeys();
	ESQLitePreparedStatementStepResult StepSnapshotStatement(FSQLitePreparedStatement& Statement);
	bool ExecuteSnapshotStatementDone(const TCHAR* Sql);
	ENeoStackStoredSnapshotResult CheckSnapshotCapabilitiesInternal();
	ENeoStackStoredSnapshotResult CaptureHistoryBaselineInternal(const FString& SessionId,
		FNeoStackStoredHistoryBaseline& OutBaseline);
	ENeoStackStoredSnapshotResult ValidateHistoryBaselineInternal(const FNeoStackStoredHistoryBaseline& Expected);
	/** Close and release the handle. False means it refused to close and is
	 *  still live — the caller must not destroy or overwrite it. */
	bool DiscardDatabase();
	/** Count a failed open and arm the next attempt. Returns the chosen delay. */
	double ScheduleOpenRetry();
	FString GetDatabasePath() const;

	bool PrepareRecordedImageSidecar(const FString& SessionId, int32 MessageIndex, const FGuid& MessageId,
		int32 PartIndex, const FGuid& ImageId, bool bAssistant, const FString& MimeType, const FString& FileName,
		FNeoStackPreparedImageSidecar& Out);
	// Lock must be held by callers of the *Internal methods.
	bool UpsertSessionInternal(const FACPSessionMetadata& Metadata, bool bRequireDone = false);
	bool UpsertProviderBindingInternal(const FString& SessionId, const FString& ProviderId, const FString& Transport,
		const FString& AgentConfigId, const FString& ResumeCursorJson, const FString& RuntimePayloadJson, const FString& Status, bool bRequireDone);
	bool SaveMessagesInternal(const FString& SessionId, TArray<FACPChatMessage>& Messages);
	bool SaveMessageInternal(const FString& SessionId, int32 MessageIndex, FACPChatMessage& Message, bool bRequireDone = false);
	bool NeedsReplayProjectionInternal(const FString& SessionId, int32 ExpectedCount, bool& bOutNeedsWrite);
	bool LoadMessagePage(const FString& SessionId, int32 Cursor, int32 Limit, bool bForward,
		FNeoStackStoredMessagePage& OutPage);

	static FString MessageToJson(const FString& SessionId, FACPChatMessage& Message);
	static bool ParseMessageObject(const FString& SessionId, const TSharedPtr<FJsonObject>& MessageObj, FACPChatMessage& OutMessage, bool bHydrateImages = true);
	static bool JsonToMessage(const FString& SessionId, const FString& Json, FACPChatMessage& OutMessage, bool bHydrateImages = true);
	static bool JsonToMessages(const FString& Json, TArray<FACPChatMessage>& OutMessages);

	bool bInitialized = false;
	TUniquePtr<FSQLiteDatabase> Database;
	FCriticalSection Lock;
	FGuid StoreGeneration = FGuid::NewGuid();
	TMap<FString, uint64> ProducerWriteEpochs;
	struct FProducerWriteOwnership { uint64 Epoch = 0; FNeoStackStoredHistoryBaseline Baseline; };
	TMap<FString, FProducerWriteOwnership> ProducerWriteOwnership;
	bool bSnapshotRevisionReady = false;
	bool bSnapshotActivationAttempted = false;
	FGuid SnapshotCapabilityGeneration;
	bool bSnapshotCapabilitiesSupported = false;
	// octet_length() exists from SQLite 3.43. UE 5.5 bundles 3.31.1 (UE 5.6+ bundle
	// 3.47.1), so the capability probe selects the byte-length expression instead
	// of refusing: every history write goes through the snapshot baseline, and a
	// refusal there means no chat is ever saved on that engine.
	bool bSnapshotHasOctetLength = false;
#if WITH_DEV_AUTOMATION_TESTS
	// Explicit fixture paths prevent close/reopen tests from ever selecting the
	// real project history path. Busy injection covers UE's Execute ambiguity.
	FString SnapshotTestDatabasePath;
	int32 SnapshotTestBusyAfterSteps = INDEX_NONE;
	bool bProducerTestBusyCommit = false;
	bool bSnapshotTestForceUnsupported = false;
	// Runs the SQLite 3.31-compatible byte-length expression on any engine.
	bool bSnapshotTestForcePortableByteLength = false;
	bool bSnapshotTestFailRollback = false;
#endif

	// Open-failure backoff. Every store call routes through OpenIfNeeded, so a
	// database that failed to open is not re-attempted on every call. Retry on
	// a timer instead, since the fault (a lock or a stale -wal) often clears
	// while the editor is still running.
	double NextOpenAttemptSeconds = 0.0;
	int32 ConsecutiveOpenFailures = 0;
};
