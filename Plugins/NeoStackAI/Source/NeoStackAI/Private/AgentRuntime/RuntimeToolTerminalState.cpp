// Copyright 2026 Betide Studio. All Rights Reserved.
#include "AgentRuntime/RuntimeToolTerminalState.h"

namespace
{
bool ValidTerminalIdentity(const FString& Id)
{
	if (Id.IsEmpty() || Id.Len() > FRuntimeToolTerminalCache::MaxIdentityCharacters) return false;
	for (TCHAR Character : Id) if (Character < 0x20 || Character == 0x7f) return false;
	return true;
}
}

bool FRuntimeToolTerminalCache::Reset()
{
	const bool Changed = !Calls.IsEmpty();
	Calls.Reset(); OwnerSession.Reset(); OwnerLease.Invalidate(); OwnerMessage.Invalidate();
	return Changed;
}

bool FRuntimeToolTerminalCache::Apply(const FString& SessionId, const FGuid& Lease, const FGuid& MessageId, const TSharedRef<FJsonObject>& Update)
{
	FString Type, CallId;
	if (!ValidTerminalIdentity(SessionId) || !Lease.IsValid() || !MessageId.IsValid()
		|| !Update->TryGetStringField(TEXT("sessionUpdate"), Type)
		|| (!Type.Equals(TEXT("tool_call"), ESearchCase::CaseSensitive) && !Type.Equals(TEXT("tool_call_update"), ESearchCase::CaseSensitive))) return false;
	Update->TryGetStringField(TEXT("toolCallId"), CallId);
	if (CallId.IsEmpty() && Type.Equals(TEXT("tool_call"), ESearchCase::CaseSensitive)) Update->TryGetStringField(TEXT("id"), CallId);
	if (!ValidTerminalIdentity(CallId)) return false;
	bool Changed = false;
	if (!OwnerSession.IsEmpty() && (!OwnerSession.Equals(SessionId, ESearchCase::CaseSensitive) || OwnerLease != Lease)) return false;
	if (OwnerMessage != MessageId)
	{
		if (!Type.Equals(TEXT("tool_call"), ESearchCase::CaseSensitive)) return false;
		Changed = Reset(); OwnerSession = SessionId; OwnerLease = Lease; OwnerMessage = MessageId;
	}
	FCall* Call = Calls.Find(CallId);
	if (!Call)
	{
		// A late delta must not invent a live call in a new turn. The accepted
		// initial tool_call establishes ownership of this exact message first.
		if (!Type.Equals(TEXT("tool_call"), ESearchCase::CaseSensitive) || Calls.Num() >= MaxCalls) return Changed;
		FCall Initial; Initial.Snapshot.SessionId = SessionId; Initial.Snapshot.Lease = Lease;
		Initial.Snapshot.MessageId = MessageId; Initial.Snapshot.ToolCallId = CallId;
		Initial.Snapshot.Receipt = FGuid::NewGuid(); Call = &Calls.Add(CallId, MoveTemp(Initial));
		Changed = true;
	}
	const auto Before = Call->Snapshot;
	FString Status; Update->TryGetStringField(TEXT("status"), Status);
	if (Status.Equals(TEXT("completed"), ESearchCase::CaseSensitive) || Status.Equals(TEXT("failed"), ESearchCase::CaseSensitive) || Status.Equals(TEXT("cancelled"), ESearchCase::CaseSensitive))
	{
		Call->bRetired = true; Call->Snapshot.State = ERuntimeToolTerminalState::Completed;
	}
	FString Terminal;
	bool Owned = false, Exited = false, Conflicting = false;
	const TSharedPtr<FJsonObject>* Meta = nullptr;
	if (Update->TryGetObjectField(TEXT("_meta"), Meta))
	{
		const TSharedPtr<FJsonObject>* Neo = nullptr;
		if ((*Meta)->TryGetObjectField(TEXT("neostack"), Neo)) (*Neo)->TryGetBoolField(TEXT("ownedTerminal"), Owned);
		for (const TCHAR* Field : {TEXT("terminal_info"), TEXT("terminal_output_delta"), TEXT("terminal_output"), TEXT("terminal_exit")})
		{
			const TSharedPtr<FJsonObject>* Record = nullptr; FString Id;
			if (!(*Meta)->TryGetObjectField(Field, Record)) continue;
			if (!(*Record)->TryGetStringField(TEXT("terminal_id"), Id) || !ValidTerminalIdentity(Id)) { Conflicting = true; continue; }
			if (!Terminal.IsEmpty() && !Terminal.Equals(Id, ESearchCase::CaseSensitive)) Conflicting = true;
			Terminal = Id;
			Exited |= FCString::Strcmp(Field, TEXT("terminal_exit")) == 0;
		}
		// Never let an owned flag with no terminal record promote an earlier ID.
		Owned &= !Terminal.IsEmpty() && !Conflicting;
	}
	const TArray<TSharedPtr<FJsonValue>>* Content = nullptr;
	if (Update->TryGetArrayField(TEXT("content"), Content))
	{
		if (Content->Num() > MaxContentBlocks) Conflicting = true;
		else for (const auto& Value : *Content)
		{
			const auto Block = Value.IsValid() && Value->Type == EJson::Object ? Value->AsObject() : nullptr;
			FString BlockType, Id;
			if (!Block || !Block->TryGetStringField(TEXT("type"), BlockType) || !BlockType.Equals(TEXT("terminal"), ESearchCase::CaseSensitive)) continue;
			if (!Block->TryGetStringField(TEXT("terminalId"), Id) || !ValidTerminalIdentity(Id)) { Conflicting = true; continue; }
			if (!Terminal.IsEmpty() && !Terminal.Equals(Id, ESearchCase::CaseSensitive)) Conflicting = true;
			Terminal = Id;
		}
	}
	if (!Terminal.IsEmpty())
	{
		Call->Snapshot.bKnownTerminal = true;
		if (!Call->Snapshot.TerminalId.IsEmpty() && !Call->Snapshot.TerminalId.Equals(Terminal, ESearchCase::CaseSensitive)) Conflicting = true;
		else Call->Snapshot.TerminalId = Terminal;
	}
	if (Conflicting)
	{
		// Ambiguous ownership cannot be repaired by a later delta. Keep the
		// bounded tombstone until this message retires; never alias/truncate IDs.
		Call->bRetired = true; Call->Snapshot.State = ERuntimeToolTerminalState::Unavailable;
	}
	else if (Exited)
	{
		Call->bRetired = true; Call->Snapshot.State = ERuntimeToolTerminalState::Exited;
	}
	else if (!Call->bRetired && Owned)
	{
		Call->bOwned = true;
		if (Call->Snapshot.State != ERuntimeToolTerminalState::StopRequested) Call->Snapshot.State = ERuntimeToolTerminalState::Running;
	}
	return Changed || Before.State != Call->Snapshot.State || Before.bKnownTerminal != Call->Snapshot.bKnownTerminal || !Before.TerminalId.Equals(Call->Snapshot.TerminalId, ESearchCase::CaseSensitive);
}

bool FRuntimeToolTerminalCache::Read(const FGuid& MessageId, const FString& ToolCallId, FRuntimeToolTerminalSnapshot& Out) const
{
	Out = {};
	if (MessageId != OwnerMessage || !ValidTerminalIdentity(ToolCallId)) return false;
	const auto* Call = Calls.Find(ToolCallId);
	if (!Call || !Call->Snapshot.bKnownTerminal) return false;
	Out = Call->Snapshot; return true;
}

bool FRuntimeToolTerminalCache::RequestStop(const FRuntimeToolTerminalSnapshot& Expected, TFunctionRef<bool(const FString&, const FString&)> Dispatch)
{
	FCall* Call = Calls.Find(Expected.ToolCallId);
	if (!Call || !Expected.SameOwner(Call->Snapshot) || !Call->bOwned || Call->bRetired
		|| Call->Snapshot.State != ERuntimeToolTerminalState::Running) return false;
	// Mark before external dispatch; reentrant listeners cannot issue duplicates.
	Call->Snapshot.State = ERuntimeToolTerminalState::StopRequested;
	const bool Sent = Dispatch(Expected.SessionId, Expected.TerminalId);
	// Dispatch may retire/replace the cache. Never retain its map pointer across it.
	Call = Calls.Find(Expected.ToolCallId);
	if (!Sent && Call && Expected.SameOwner(Call->Snapshot) && !Call->bRetired
		&& Call->Snapshot.State == ERuntimeToolTerminalState::StopRequested) Call->Snapshot.State = ERuntimeToolTerminalState::Running;
	return Sent;
}
