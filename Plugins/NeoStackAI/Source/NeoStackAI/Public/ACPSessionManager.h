// Copyright 2026 Betide Studio. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "ACPSessionTypes.h"
#include "ACPTypes.h"
#include "ACPMessageDelta.h"
#include "ACPTranscriptSnapshot.h"
#include "Containers/Ticker.h"

class FNeoStackChatStore;
class FNeoStackHistoryProducer;
struct FACPUserImageSaveSnapshot
{
	FACPToolImageReadToken Identity;
	EACPUserImageSaveState State = EACPUserImageSaveState::Stale;
	bool bCanRetry = false;
};
DECLARE_MULTICAST_DELEGATE_ThreeParams(FOnUserImageSaveChanged, const FString&, const FGuid&, const FGuid&);

DECLARE_MULTICAST_DELEGATE_TwoParams(FOnSessionCreated, const FString& /*SessionId*/, const FACPSessionMetadata& /*Metadata*/);
DECLARE_MULTICAST_DELEGATE_OneParam(FOnSessionClosed, const FString& /*SessionId*/);
DECLARE_MULTICAST_DELEGATE_TwoParams(FOnSessionSwitched, const FString& /*OldSessionId*/, const FString& /*NewSessionId*/);
DECLARE_MULTICAST_DELEGATE_TwoParams(FOnSessionMessageAdded, const FString& /*SessionId*/, const FACPChatMessage& /*Message*/);
DECLARE_MULTICAST_DELEGATE_ThreeParams(FOnSessionMessageUpdated, const FString& /*SessionId*/, int32 /*MessageIndex*/, const FACPChatMessage& /*Message*/);
/** Coalesced on the game thread, after the session lock is released. INDEX_NONE means the message collection was reset. */
DECLARE_MULTICAST_DELEGATE_ThreeParams(FOnSessionMessageChanged, const FString& /*SessionId*/, int32 /*MessageIndex*/, uint64 /*Revision*/);
DECLARE_MULTICAST_DELEGATE_OneParam(FOnActiveSessionsChanged, const TArray<FString>& /*SessionIds*/);

/**
 * Manages active chat sessions (runtime only, no persistence)
 * Singleton accessible throughout the editor
 */
class NEOSTACKAI_API FACPSessionManager
{
public:
	static FACPSessionManager& Get();

	// Session lifecycle
	FString CreateSession(const FString& AgentName, const FString& ModelId = TEXT(""));
	bool CloseSession(const FString& SessionId);
	/** Admission only. Completion runs on GT after a committed final checkpoint, without SessionLock. */
	bool RequestCloseSession(const FString& SessionId, TFunction<void(bool, const FString&)> Completion, FString& OutError);
	bool IsSessionClosing(const FString& SessionId) const;
	bool IsSessionPersistenceBusy(const FString& SessionId) const;
	bool BeginSessionMutation(const FString& SessionId, FString& Error);
	void EndSessionMutation(const FString& SessionId);
	FString GetSessionPersistenceError(const FString& SessionId) const;
	bool RetrySessionPersistence(const FString& SessionId);
	bool QueueProviderBinding(const FString& SessionId, const FString& ProviderId, const FString& Transport,
		const FString& AgentConfigId, const FString& ResumeCursorJson, const FString& RuntimePayloadJson, const FString& Status);
	/** Pause producer after the current ordered checkpoint; caller must release after its owned store operation. */
	bool RequestPersistenceBarrier(const FString& SessionId, TFunction<void(bool, const FString&)> Completion, FString& OutError);
	void ReleasePersistenceBarrier(const FString& SessionId, bool bStoreChanged);
	/** Authorized deletion discards retained dirty state only after durable tombstone and paused barrier. */
	bool CompletePersistenceDeletion(const FString& SessionId, FString& OutError);
	bool ShutdownPersistence();

	bool ResumeSession(const FString& SessionId, FString* OutError = nullptr);
	bool SwitchToSession(const FString& SessionId);

	// Active session access
	FACPActiveSession* GetActiveSession(const FString& SessionId);
	const FACPActiveSession* GetActiveSession(const FString& SessionId) const;
	FString GetCurrentSessionId() const { return CurrentSessionId; }
	FACPActiveSession* GetCurrentSession();
	TArray<FString> GetActiveSessionIds() const;
	int32 GetActiveSessionCount() const;

	/** Bounded, lock-protected reads for virtualized views. Existing session access remains available to legacy callers. */
	int32 GetSessionMessageCount(const FString& SessionId) const;
	uint64 GetSessionMessageRevision(const FString& SessionId, int32 MessageIndex) const;
	bool TryGetSessionMessage(const FString& SessionId, int32 MessageIndex, FACPChatMessage& OutMessage, uint64* OutRevision = nullptr) const;
	/** Reads only appended characters after an exact cursor. False requires a snapshot fallback. */
	bool TryGetSessionMessageAppend(const FString& SessionId, int32 MessageIndex,
		const FACPMessageAppendCursor& Cursor, FACPMessageAppend& OutAppend) const;
	static constexpr int32 MaxMessageAppendCharacters = FACPMessageAppend::MaxCharacters;
	/** Copies at most MaxMessageReadCount messages; returns the clamped first index, or INDEX_NONE for no results. */
	int32 GetSessionMessageRange(const FString& SessionId, int32 StartIndex, int32 MaxCount,
		TArray<FACPChatMessage>& OutMessages, TArray<uint64>* OutRevisions = nullptr) const;
	static constexpr int32 MaxMessageReadCount = 200;
	/** Fixed-size descriptors only. INDEX_NONE starts at the newest bounded window. */
	bool BeginTranscriptSnapshot(const FString& SessionId, int32 StartIndex, int32 MaxCount, FACPTranscriptSnapshotPlan& OutPlan) const;
	/** No dynamic allocation under SessionLock; caller owns the fixed output buffer. */
	EACPTranscriptSnapshotResult ReadTranscriptSnapshotSlice(const FACPTranscriptSnapshotPlan& Plan,
		FACPTranscriptSnapshotCursor& Cursor, FACPTranscriptSnapshotSlice& OutSlice,
		FACPTranscriptSnapshotLockTiming* Timing = nullptr) const;
	/** Source validation is required before preparation; publication permits later dirty revisions. */
	bool ValidateTranscriptSnapshot(const FACPTranscriptSnapshotPlan& Plan, bool bRequireUnchangedSources = false) const;
	bool BeginSessionToolImageRead(const FString& SessionId, int32 MessageIndex, const FGuid& MessageId,
		int32 PartIndex, int32 ImageIndex, int32 MaxEncodedCharacters, FACPToolImageReadToken& OutToken, FString& Error) const;
	bool BeginSessionToolImageRead(const FString& SessionId, int32 MessageIndex, const FGuid& MessageId,
		int32 PartIndex, int32 ImageIndex, int32 MaxEncodedCharacters, FACPToolImageReadToken& OutToken, FText& Error) const;
	bool ReadSessionToolImageSlice(const FACPToolImageReadToken& Token, int32 Offset,
		FACPToolImageReadChunk& OutChunk, FString& Error) const;
	bool ReadSessionToolImageSlice(const FACPToolImageReadToken& Token, int32 Offset,
		FACPToolImageReadChunk& OutChunk, FText& Error) const;
	// Metadata-only, exact accepted attachment identity. These calls never read a file.
	bool BeginUserImageSaveRead(const FString& SessionId, int32 MessageIndex, const FGuid& MessageId,
		int32 PartIndex, int32 ImageIndex, FACPUserImageSaveSnapshot& Out) const;
	FACPUserImageSaveSnapshot ReadUserImageSaveState(const FACPToolImageReadToken& Identity) const;
	// Explicit user action. Rechecks lifetime, collection, generation and attachment
	// before sharing retained bytes with the existing bounded persistence worker.
	bool RetryUserImageSave(const FACPToolImageReadToken& Identity);
	/** Game-thread completion of an admitted image write. No disk/store work. */
	void FinishImagePersistence(const FString& SessionId, int32 MessageIndex, const FGuid& MessageId, const FGuid& AttachmentId,
		const TSharedRef<FACPImageSidecarPublication, ESPMode::ThreadSafe>& Publication, bool bNotify = true, int32 PartIndex = 0);
	// Exact accepted assistant image; never a user-attachment or arbitrary file.
	void AppendAssistantImage(const FString& SessionId, int32 MessageIndex, const FACPAssistantImageSource& Source);
	void FinishAssistantImageCapture(const FACPAssistantImageIdentity& Identity,
		const TSharedRef<TAtomic<bool>, ESPMode::ThreadSafe>& Eligibility, FACPToolResultImage&& Result, bool bNotify = true);

	// Message management
	void AddUserMessage(
		const FString& SessionId,
		const FString& Message,
		const TArray<FACPMessageContext>& Contexts = TArray<FACPMessageContext>(),
		const FString& ProviderMessage = FString(),
		bool bStandaloneTextPrompt = false,
		FACPUserPromptPresentationPtr Presentation = {},
		TArray<FACPToolResultImage>&& CapturedImages = {});
	int32 StartAssistantMessage(const FString& SessionId);
	void AppendContentBlock(const FString& SessionId, int32 MessageIndex, const FACPContentBlock& Block);
	void AppendStreamingText(const FString& SessionId, int32 MessageIndex, EACPContentBlockType BlockType, const FString& TextChunk);
	void UpdateMessage(const FString& SessionId, int32 MessageIndex, const FACPChatMessage& Message);
	void FinishMessage(const FString& SessionId, int32 MessageIndex);
	void ClearSessionMessages(const FString& SessionId);
	void ResetSessionMessagesForReplay(const FString& SessionId);

	// Session metadata
	void UpdateSessionTitle(const FString& SessionId, const FString& NewTitle);
	/** Record the model a chat is running on. Persists with the metadata; never reorders history. */
	void UpdateSessionModel(const FString& SessionId, const FString& ModelId);
	void SetCustomTitle(const FString& SessionId, const FString& NewTitle);
	// Commits the targeted title write before updating active/cache state.
	bool TrySetCustomTitle(const FString& SessionId, const FString& NewTitle, FString& OutError);
	/** Publish a title after a background persistence operation succeeds; performs no I/O. */
	void ApplyPersistedCustomTitle(const FString& SessionId, const FString& NewTitle);

	/** Returns the persisted custom title for a session ID (Unreal GUID or agent ID), or nullptr if none. */
	const FString* GetPersistedCustomTitle(const FString& SessionId) const;

	// Agent coordination
	void SetSessionExternalId(const FString& SessionId, const FString& ExternalId);
	void SetSessionConnected(const FString& SessionId, bool bConnected);
	void SetSessionLoadingHistory(const FString& SessionId, bool bLoading);

	// Delegates
	FOnSessionCreated OnSessionCreated;
	FOnSessionClosed OnSessionClosed;
	FOnSessionClosed OnSessionPersistenceChanged;
	FOnSessionSwitched OnSessionSwitched;
	FOnSessionMessageAdded OnSessionMessageAdded;
	FOnSessionMessageUpdated OnSessionMessageUpdated;
	FOnSessionMessageChanged OnSessionMessageChanged;
	FOnUserImageSaveChanged OnUserImageSaveChanged;
	FOnActiveSessionsChanged OnActiveSessionsChanged;

	// Limits
	static constexpr int32 MaxActiveSessions = 8;

#if WITH_DEV_AUTOMATION_TESTS
	// Isolated diagnostic source: no title-file read, session creation event, or
	// persistence. Never use these helpers on the process-wide manager.
	static TSharedRef<FACPSessionManager, ESPMode::ThreadSafe> CreateWithoutStorageForTest();
	bool IsWithoutStorageForTest() const { return bFixtureWithoutStorage; }
	bool IsIsolatedForTest() const { return bFixtureWithoutStorage || bOwnedStorageFixture; }
	bool SeedSessionForTest(const FString& SessionId, TArray<FACPChatMessage>&& Messages);
	bool BeginMessageWithoutStorageForTest(const FString& SessionId, int32 MessageIndex);
	bool FinishMessageWithoutStorageForTest(const FString& SessionId, int32 MessageIndex);
	void FlushMessageChangesForTest() { if (bFixtureWithoutStorage) FlushMessageChanges(); }
#endif

private:
	friend class FNativePersistencePerformanceFixture;
#if WITH_DEV_AUTOMATION_TESTS
	bool bOwnedStorageFixture = false;
#endif
	explicit FACPSessionManager(bool bLoadTitles = true);
	~FACPSessionManager();
	bool bFixtureWithoutStorage = false;
	bool bOwnsPromptImageService = true;

	FACPSessionManager(const FACPSessionManager&) = delete;
	FACPSessionManager& operator=(const FACPSessionManager&) = delete;

	void BroadcastActiveSessionsChanged();
	void LoadCustomTitles();
	void SaveCustomTitles();
	FString GetCustomTitlesPath() const;
	/** Caller holds SessionLock. No message copies or persistence in this notification path. */
	void QueueMessageChange(const FString& SessionId, int32 MessageIndex, int32 AppendedPart = INDEX_NONE, int32 PreviousCharacters = 0, bool bPreserveImagePersistence = false);
	void InvalidateImagePersistence(const FString& SessionId, int32 MessageIndex = INDEX_NONE);
	const FACPToolResultImage* FindUserImageForSave(const FACPToolImageReadToken& Identity) const;
	void QueueUserImageSaveLocked(const FString& SessionId, int32 MessageIndex, const FGuid& MessageId, FACPToolResultImage& Image, int32 PartIndex = 0);
	FACPToolResultImage* FindAssistantImageLocked(const FACPAssistantImageIdentity& Identity);
	void RetireAssistantImagesLocked(const FString& SessionId, int32 MessageIndex = INDEX_NONE);
	void QueueReadyAssistantImagesLocked(const FString& SessionId, int32 MessageIndex = INDEX_NONE);
	struct FDeferredAssistantImage
	{
		FACPAssistantImageIdentity Identity;
		TSharedPtr<TAtomic<bool>, ESPMode::ThreadSafe> Eligibility;
	};
	// Bounded across all sessions, including capture jobs and images waiting for
	// turn/replay finalization. No full-history scan is needed at finalization.
	TArray<FDeferredAssistantImage> DeferredAssistantImages;
	struct FPendingImageWrite
	{
		FString SessionId; int32 MessageIndex = INDEX_NONE;
		TWeakPtr<FACPImageSidecarPublication, ESPMode::ThreadSafe> Publication;
	};
	TArray<FPendingImageWrite> PendingImageWrites;
	struct FAppendPoint { uint64 Revision = 0; int32 Characters = 0; };
	struct FAppendHistory
	{
		FGuid MessageId;
		int32 MessageIndex = INDEX_NONE, PartIndex = INDEX_NONE;
		EACPContentBlockType Type = EACPContentBlockType::Text;
		TArray<FAppendPoint> Points;
	};
	// One recent chain per active session; at most 128 revision/length points.
	// No duplicate source text, widget ownership or unbounded per-token journal.
	TMap<FString, FAppendHistory> AppendHistories;
	void FlushMessageChanges();
	void ScheduleMessageNotificationsLocked();
	void QueueImageSaveNoticeLocked(const FString& SessionId, const FGuid& MessageId, const FGuid& AttachmentId);
	struct FImageSaveNotice { FString SessionId; FGuid MessageId, AttachmentId; };
	TArray<FImageSaveNotice> PendingImageSaveNotices;
	bool bAllImageSaveNotices = false;
	TMap<FString, TArray<uint64>> MessageRevisions;
	struct FSnapshotSessionState
	{
		uint64 Lifetime = 0, Collection = 0;
		TArray<uint64> NonAppendGenerations;
	};
	TMap<FString, FSnapshotSessionState> SnapshotSessions;
	uint64 NextSnapshotLifetime = 1;
	void InitializeSnapshotSession(const FString& SessionId);
	bool ValidateSnapshotMessage(const FACPActiveSession& Session, const FSnapshotSessionState& State,
		const FACPTranscriptSnapshotPlan& Plan, int32 Index, bool bRequireUnchangedSources) const;
	TMap<FString, TMap<int32, uint64>> PendingMessageChanges;
	uint64 NextMessageRevision = 1;
	FTSTicker::FDelegateHandle MessageChangeTicker;
	friend class FNativeAssistantImageIngressTest;
	friend class FNativeChatUserImageCaptureTest;
	friend class FNativeChatUserImagePersistenceTest;
	friend class FNativeChatUserImageSaveRenderingTest;
#if WITH_DEV_AUTOMATION_TESTS
	TFunction<bool(const FACPAssistantImageIdentity&, const FACPAssistantImageSource&,
		const TSharedRef<TAtomic<bool>, ESPMode::ThreadSafe>&)> AssistantCaptureForTest;
	TFunction<TSharedPtr<FACPImageSidecarPublication, ESPMode::ThreadSafe>(const FString&, int32, const FGuid&,
		const FACPToolResultImage&, EACPUserImageSaveState*, int32)> AssistantPersistenceForTest;
	// Private fixture dependency; production always uses the module-owned service.
	TFunction<TSharedPtr<FACPImageSidecarPublication, ESPMode::ThreadSafe>(const FString&, int32, const FGuid&,
		const FACPToolResultImage&, EACPUserImageSaveState*)> ImagePersistenceQueueForTest;
	TFunction<bool()> ImagePersistencePollForTest;
#endif
	bool PollHistoryImagePersistence();
	friend class FNativeChatSessionReadTest;
	friend class FNativeChatAppendDeltaTest;
	friend class FNativeChatPresentationAppendBenchmarkTest;
	friend class FNativeChatTranscriptSnapshotTest;
	friend class FNativeChatTranscriptSnapshotLifetimeTest;
	friend class FNativeChatSnapshotRenderingFixture;
	friend class FNativeAttachmentRenderingFixture;
	friend class FNativePromptRecallRenderingFixture;
	friend class FNativeChatStreamingNotificationTest;
	friend class FNativeChatPromptProvenanceTest;
	friend class FNativePromptPresentationStoreTest;
	friend class FNativePromptPresentationReadAdmissionTest;
	bool ResumeSessionFromStore(const FString& SessionId, FNeoStackChatStore& Store, FString* OutError);
	friend class FNativeChatResumeRetryTest;
	friend class FNativeHistoryPersistenceFixture;
	friend class FRuntimeHistoryReplayOrderTest;
	friend class FNativeTranscriptReducerParityTest;
	friend class FRuntimeHistoryReplayFailureTest;

	void PersistSessionSnapshot(FACPActiveSession& Session, bool bIncludeMessages);
	void PersistMessageDelta(FACPActiveSession& Session, int32 MessageIndex);
	void EnsureHistoryProducerLocked();
	void ScheduleHistoryPersistenceLocked();
	void PumpHistoryPersistence();
	struct FPendingHistoryClose
	{
		TFunction<void(bool, const FString&)> Completion;
		double Deadline = 0;
	};
	TMap<FString, FPendingHistoryClose> PendingHistoryCloses;
	TMap<FString, TSet<FGuid>> FailedHistoryImages;
	TUniquePtr<FNeoStackHistoryProducer> HistoryProducer;
	FTSTicker::FDelegateHandle HistoryPersistenceTicker;
	TSet<FString> ClosingSessions;
	TSet<FString> PersistenceBarrierSessions;
	TSet<FString> SessionMutationReservations;
	TSet<FString> PendingPersistenceNotices;
	TMap<FString, TSet<int32>> DeferredHistoryImageRows;
	bool bHistoryPersistenceStopped = false;
	TMap<FString, FACPActiveSession> ActiveSessions;
	FString CurrentSessionId;

	/** Persisted custom titles: sessionId (Unreal GUID or agent session ID) â†’ title */
	TMap<FString, FString> PersistedCustomTitles;

	mutable FCriticalSection SessionLock;
};
