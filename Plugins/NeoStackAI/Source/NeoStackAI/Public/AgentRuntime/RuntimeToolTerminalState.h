// Copyright 2026 Betide Studio. All Rights Reserved.
#pragma once
#include "CoreMinimal.h"
#include "Dom/JsonObject.h"
#include "Misc/Crc.h"

enum class ERuntimeToolTerminalState : uint8 { Unavailable, Running, StopRequested, Exited, Completed };

// A value receipt, never a terminal ID supplied by editable UI or reconstructed
// from display text. Lease + message + call + receipt must still match on click.
struct FRuntimeToolTerminalSnapshot
{
	FString SessionId, ToolCallId, TerminalId;
	FGuid Lease, MessageId, Receipt;
	ERuntimeToolTerminalState State = ERuntimeToolTerminalState::Unavailable;
	bool bKnownTerminal = false;
	bool SameOwner(const FRuntimeToolTerminalSnapshot& Other) const
	{
		return SessionId.Equals(Other.SessionId, ESearchCase::CaseSensitive) && Lease == Other.Lease && MessageId == Other.MessageId
			&& ToolCallId.Equals(Other.ToolCallId, ESearchCase::CaseSensitive) && TerminalId.Equals(Other.TerminalId, ESearchCase::CaseSensitive) && Receipt == Other.Receipt;
	}
};

// Game-thread-only, current assistant message only. Ownership is admitted only
// from the runtime's _meta.neostack.ownedTerminal on the SAME terminal record.
class FRuntimeToolTerminalCache
{
public:
	static constexpr int32 MaxCalls = 256, MaxIdentityCharacters = 512, MaxContentBlocks = 64;
	bool Apply(const FString& SessionId, const FGuid& Lease, const FGuid& MessageId, const TSharedRef<FJsonObject>& Update);
	bool Read(const FGuid& MessageId, const FString& ToolCallId, FRuntimeToolTerminalSnapshot& Out) const;
	bool RequestStop(const FRuntimeToolTerminalSnapshot& Expected, TFunctionRef<bool(const FString&, const FString&)> Dispatch);
	bool Reset();
	int32 Num() const { return Calls.Num(); }
private:
	struct FCall
	{
		FRuntimeToolTerminalSnapshot Snapshot;
		bool bOwned = false, bRetired = false;
	};
	FString OwnerSession;
	FGuid OwnerLease, OwnerMessage;
	struct FCallKeyFuncs : TDefaultMapHashableKeyFuncs<FString, FCall, false>
	{
		static bool Matches(KeyInitType A, KeyInitType B) { return A.Equals(B, ESearchCase::CaseSensitive); }
		static uint32 GetKeyHash(KeyInitType Key) { return FCrc::MemCrc32(*Key, Key.Len() * sizeof(TCHAR)); }
	};
	TMap<FString, FCall, FDefaultSetAllocator, FCallKeyFuncs> Calls;
};
