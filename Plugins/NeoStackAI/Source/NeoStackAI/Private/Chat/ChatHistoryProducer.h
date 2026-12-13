// Copyright 2026 Betide Studio. All Rights Reserved.
#pragma once
#include "Chat/ChatHistoryWriter.h"
#include "Containers/Deque.h"
class FNeoStackChatStore;
struct FNeoStackStoredHistoryBaseline;

/** GT-owned dirty revisions; the existing writer owns admitted snapshots and DB work. */
class FNeoStackHistoryProducer
{
public:
	using FSnapshot = TFunction<bool(const FString&, int32, FACPChatMessage&)>;
	using FCompletion = TFunction<void(bool, const FString&)>;
	explicit FNeoStackHistoryProducer(FSnapshot InSnapshot, FNeoStackChatStore* Store = nullptr);
	~FNeoStackHistoryProducer();
	void Dirty(const FACPSessionMetadata& Metadata, int32 Index);
	void AdoptLoaded(const FACPSessionMetadata& Metadata, const FNeoStackStoredHistoryBaseline& Baseline);
	void SetProviderBinding(const FACPSessionMetadata& Metadata, FNeoStackHistoryProviderBinding Binding);
	void Clear(const FACPSessionMetadata& Metadata);
	bool Barrier(const FACPSessionMetadata& Metadata, FCompletion Completion, FString& Error);
	void Retry(const FString& SessionId);
	void ReleaseBarrier(const FString& SessionId, bool bStoreChanged);
	void Pump();
	bool HasWork() const;
	bool HasPendingRow(const FString& SessionId, int32 Index) const;
	bool IsSettled(const FString& SessionId) const;
	FString GetError(const FString& SessionId) const;
	void TakeChanged(TSet<FString>& Out) { Out = MoveTemp(Changed); Changed.Reset(); }
	void Retire(const FString& SessionId);
	bool DiscardDeleted(const FString& SessionId);
	bool Shutdown(FTimespan Timeout);
	void BeginShutdownDrain();
private:
	struct FState
	{
		FACPSessionMetadata Metadata;
		FGuid Owner = FGuid::NewGuid(), InitialStoreGeneration;
		int64 InitialMutationRevision = 0;
		uint8 InitialBaselineState = 0;
		bool bHasInitialBaseline = false;
		TOptional<FNeoStackHistoryProviderBinding> ProviderBinding;
		TMap<int32, uint64> DirtyRows;
		TDeque<int32> DirtyOrder;
		TMap<int32, uint64> SubmittedRows;
		uint64 MetadataRevision = 0, ClearRevision = 0, BarrierSequence = 0;
		bool bMetadataDirty = false, bBarrierRequested = false, bPaused = false, bReadyQueued = false, bResetToken = false, bClientCheckpoint = false;
		FString Error;
		FCompletion Completion;
	};
	struct FToken { FGuid Generation; uint64 Epoch = 0; };
	FState& Touch(const FACPSessionMetadata& Metadata);
	void Ready(const FString& Id, FState& State);
	TDeque<FString> ReadyOwners;
	FSnapshot Snapshot;
	FGuid Lifetime = FGuid::NewGuid();
	TMap<FString, FState> States;
	TSet<FString> Changed;
	// Worker-only token state. Its owning writer is drained before destruction.
	TMap<FString, FToken> Tokens;
	TMap<FString, FGuid> AcquiredOwners;
	FNeoStackHistoryWriter Writer;
	uint64 NextRevision = 0;
	bool bStopped = false;
};
