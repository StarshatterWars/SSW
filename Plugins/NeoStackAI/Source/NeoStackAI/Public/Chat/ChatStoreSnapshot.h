// Copyright 2026 Betide Studio. All Rights Reserved.
#pragma once

#include "CoreMinimal.h"

enum class ENeoStackStoredBaselineState : uint8 { Missing, Present, Deleted };

enum class ENeoStackStoredSnapshotResult : uint8
{
	Ready,
	Changed,
	Legacy,
	TooLarge,
	InvalidData,
	Unavailable
};

/** A comparison token for one durable store state. It is neither journal coverage
 * proof nor permission to replace a transcript. StoreGeneration identifies the
 * exact open handle; MutationRevision survives session deletion/recreation. */
struct NEOSTACKAI_API FNeoStackStoredHistoryBaseline
{
	FString SessionId;
	FGuid StoreGeneration;
	int64 MutationRevision = 0;
	ENeoStackStoredBaselineState State = ENeoStackStoredBaselineState::Missing;
	bool bHasProviderBinding = false;
	bool bHasLegacyBlob = false;
	FString AgentName, AgentSessionId;
	FString ProviderId, Transport, AgentConfigId;
};

struct NEOSTACKAI_API FNeoStackStoredRawMessage
{
	int32 MessageIndex = INDEX_NONE;
	/** Exact SQLite text bytes, including malformed input. Parsing and coverage
	 * validation belong to the caller; no image hydration or field loss occurs. */
	TArray<uint8> JsonUtf8;
};

struct NEOSTACKAI_API FNeoStackStoredRawMessagePage
{
	TArray<FNeoStackStoredRawMessage> Messages;
	int32 NextAfterIndex = INDEX_NONE;
	bool bHasMore = false;
};
