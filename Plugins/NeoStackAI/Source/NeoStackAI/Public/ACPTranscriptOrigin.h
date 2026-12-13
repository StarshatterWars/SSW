// Copyright 2026 Betide Studio. All Rights Reserved.
#pragma once

#include "CoreMinimal.h"

namespace NeoStackTranscript
{
enum class ETimestampConvention : uint8
{
	UnrealLocalWallV1,
	JournalUnixMilliseconds
};

enum class EIdentitySource : uint8
{
	CapturedPresentationV1,
	DerivedFromRetainedJournalV1,
	// Compatibility callers supply their existing GUID/time; never journal-linked.
	UnlinkedLocal
};

/** Stable wire fingerprint, not GetTypeHash/FString memory hashing.
 * All 32 bytes are significant. */
struct FRecordFingerprint
{
	uint8 Bytes[32] = {};
	bool bPresent = false;
	bool Equals(const FRecordFingerprint& Other) const;
};

/** Outer canonical journal identity, captured before any callback broadcasts.
 * Sequence zero and UnixMilliseconds zero are valid. Optionality belongs to the
 * containing DTO. No implicit wall-clock fallback and no claimed journal epoch. */
struct FRecordOrigin
{
	FString SessionId;
	uint64 Sequence = 0;
	uint64 UnixMilliseconds = 0;
};

/** A row birth seed. Captured user time is local-wall-v1; journal-derived row time
 * is FromUnixTimestamp(ms / 1000) + remaining milliseconds. Never convert one
 * convention to the other or replace it with completion/replay time. */
struct FMessageSeed
{
	FGuid MessageId;
	FDateTime Timestamp = FDateTime(0);
	ETimestampConvention TimestampConvention = ETimestampConvention::JournalUnixMilliseconds;
	EIdentitySource IdentitySource = EIdentitySource::DerivedFromRetainedJournalV1;
};

/** Optional additive canonical metadata, strictly decoded when present.
 * Absence denotes an unlinked legacy/local row. This is not a transcript coverage
 * receipt, and matching a GUID alone does not authorize replacing that row.
 * For captured user rows FirstRecord becomes known only when a prompt echo is
 * observed; capture/presentation before dispatch does not claim journal acceptance. */
struct FMessageJournalLink
{
	uint8 Version = 1;
	FMessageSeed Birth;
	FRecordOrigin FirstRecord;
	FRecordFingerprint FirstRecordFingerprint;
	uint64 LastContentSequence = 0;
	FString CommandId; // User command when explicitly carried by the record; never inferred.
};

using FMessageJournalLinkPtr = TSharedPtr<const FMessageJournalLink, ESPMode::ThreadSafe>;
}
