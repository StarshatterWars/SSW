// Copyright 2026 Betide Studio. All Rights Reserved.
#include "AgentRuntime/ACPTranscriptReducer.h"
#include "AgentRuntime/PromptPresentation.h"
#include "AgentRuntime/ReplayPresentation.h"
#include "Misc/Crc.h"

namespace NeoStackTranscript
{
bool FRecordFingerprint::Equals(const FRecordFingerprint& Other) const
{
	return bPresent == Other.bPresent && (!bPresent || FMemory::Memcmp(Bytes, Other.Bytes, sizeof(Bytes)) == 0);
}

uint32 GetTypeHash(const FExactStringKey& Key)
{
	return FCrc::MemCrc32(*Key.Value, Key.Value.Len() * sizeof(TCHAR));
}

namespace
{
constexpr uint64 MaxEventBytes = 4ULL * NeoStackReplayPresentation::MaxPayloadBytes;

uint64 Bytes(const FString& Text) { return static_cast<uint64>(Text.Len()) * sizeof(TCHAR); }

bool CountText(const FString& Text, uint64& Total)
{
	if (Bytes(Text) > MaxEventBytes - Total) return false;
	for (int32 Index = 0; Index < Text.Len(); ++Index)
	{
		uint32 Value = static_cast<uint32>(Text[Index]);
		if (!Value) return false;
		if (sizeof(TCHAR) == 2 && Value >= 0xd800 && Value <= 0xdbff)
		{
			if (++Index >= Text.Len()) return false;
			Value = static_cast<uint32>(Text[Index]);
			if (Value < 0xdc00 || Value > 0xdfff) return false;
		}
		else if ((Value >= 0xd800 && Value <= 0xdfff) || Value > 0x10ffff) return false;
	}
	Total += Bytes(Text);
	return true;
}

uint64 ImageBytes(const TArray<FACPToolResultImage>& Images)
{
	uint64 Total = 0;
	for (const auto& Image : Images) Total += Bytes(Image.Base64Data) + Bytes(Image.MimeType) + Bytes(Image.StoredFileName);
	return Total;
}

uint64 BlockBytes(const FACPContentBlock& Block)
{
	return Bytes(Block.Text) + Bytes(Block.ToolCallId) + Bytes(Block.ToolName) + Bytes(Block.ToolArguments)
		+ Bytes(Block.ToolCallKind) + Bytes(Block.ToolCallStatus) + Bytes(Block.ParentToolCallId)
		+ Bytes(Block.ToolResultContent) + ImageBytes(Block.ToolResultImages);
}

uint64 ContextBytes(const FACPMessageContext& Context)
{
	return Bytes(Context.Path) + Bytes(Context.DisplayName) + Bytes(Context.ErrorMessage);
}

bool ContextsEqual(const TArray<FACPMessageContext>& A, const TArray<FACPMessageContext>& B)
{
	if (A.Num() != B.Num()) return false;
	for (int32 Index = 0; Index < A.Num(); ++Index)
	{
		const auto& X = A[Index]; const auto& Y = B[Index];
		if (!X.Path.Equals(Y.Path, ESearchCase::CaseSensitive) || !X.DisplayName.Equals(Y.DisplayName, ESearchCase::CaseSensitive)
			|| !X.ErrorMessage.Equals(Y.ErrorMessage, ESearchCase::CaseSensitive) || X.Type != Y.Type || X.Status != Y.Status
			|| X.LineCount != Y.LineCount || X.bTruncated != Y.bTruncated) return false;
	}
	return true;
}

bool SameUser(const FACPChatMessage& Existing, const FEvent& Event)
{
	const FString ExistingCommand = Existing.PromptPresentation ? Existing.PromptPresentation->CommandId
		: Existing.JournalLink ? Existing.JournalLink->CommandId : FString();
	if (Existing.Role != EACPMessageRole::User || Existing.Timestamp != Event.Birth.Timestamp
		|| !ExistingCommand.Equals(Event.User.CommandId, ESearchCase::CaseSensitive)
		|| Existing.ContentBlocks.Num() != 1 || Existing.ContentBlocks[0].Type != EACPContentBlockType::Text
		|| !Existing.ContentBlocks[0].Text.Equals(Event.User.DisplayText, ESearchCase::CaseSensitive)
		|| (!(Event.Record && Event.User.Presentation && Event.User.ProviderText.IsEmpty())
			&& !Existing.ProviderText.Equals(Event.User.ProviderText, ESearchCase::CaseSensitive))
		|| Existing.bStandaloneTextPrompt != Event.User.bStandaloneTextPrompt
		|| !ContextsEqual(Existing.Contexts, Event.User.Contexts)
		|| static_cast<bool>(Existing.PromptPresentation) != static_cast<bool>(Event.User.Presentation)) return false;
	if (Existing.PromptPresentation)
	{
		FString A, B, Error;
		if (!NeoStackPromptPresentation::Serialize(*Existing.PromptPresentation, A, Error)
			|| !NeoStackPromptPresentation::Serialize(*Event.User.Presentation, B, Error)
			|| !A.Equals(B, ESearchCase::CaseSensitive)) return false;
	}
	return true;
}

bool EventBytes(const FEvent& Event, uint64& Total)
{
	Total = 0;
	for (const FString* Text : {&Event.Content.Text, &Event.Content.ToolCallId, &Event.Content.ToolName,
		&Event.Content.ToolArguments, &Event.Content.ToolCallKind, &Event.Content.ToolCallStatus,
		&Event.Content.ParentToolCallId, &Event.Content.ToolResultContent, &Event.User.DisplayText,
		&Event.User.ProviderText, &Event.User.CommandId})
		if (!CountText(*Text, Total)) return false;
	if (Event.Content.ToolResultImages.Num() > 65536 || Event.User.Contexts.Num() > 32) return false;
	for (const auto& Image : Event.Content.ToolResultImages)
		if (!CountText(Image.Base64Data, Total) || !CountText(Image.MimeType, Total) || !CountText(Image.StoredFileName, Total)) return false;
	for (const auto& Context : Event.User.Contexts)
		if (!CountText(Context.Path, Total) || !CountText(Context.DisplayName, Total) || !CountText(Context.ErrorMessage, Total)) return false;
	if (Event.User.Presentation)
	{
		FString Json, Error;
		if (!NeoStackPromptPresentation::Serialize(*Event.User.Presentation, Json, Error) || !CountText(Json, Total)) return false;
	}
	return true;
}

bool ReadJournalRecord(const FEvent& Event, EACPMessageRole Role,
	NeoStackReplayPresentation::FJournalOrigin& Journal, FMessageSeed& Expected)
{
	if (!Event.Record || !Event.RecordFingerprint.bPresent || Event.Record->SessionId.Len() > 200) return false;
	Journal.SessionId = Event.Record->SessionId;
	Journal.Sequence = Event.Record->Sequence;
	Journal.UnixMilliseconds = Event.Record->UnixMilliseconds;
	const uint64 Maximum = static_cast<uint64>((FDateTime::MaxValue().GetTicks() - FDateTime(1970, 1, 1).GetTicks()) / ETimespan::TicksPerMillisecond);
	if (Journal.UnixMilliseconds > Maximum) return false;
	Journal.EventTime = FDateTime(FDateTime(1970, 1, 1).GetTicks() + static_cast<int64>(Journal.UnixMilliseconds) * ETimespan::TicksPerMillisecond);
	FString Error;
	return NeoStackReplayPresentation::MakeLegacyMessageOrigin(Journal, Role, Expected, Error);
}

bool ValidSeed(const FEvent& Event, EACPMessageRole Role)
{
	if (!Event.Birth.MessageId.IsValid()) return false;
	if (Event.Birth.IdentitySource != EIdentitySource::UnlinkedLocal
		&& Event.Birth.Timestamp.GetTicks() % ETimespan::TicksPerMillisecond != 0) return false;
	if (Event.Record)
	{
		NeoStackReplayPresentation::FJournalOrigin Journal;
		FMessageSeed Expected;
		if (!ReadJournalRecord(Event, Role, Journal, Expected)) return false;
		if (Role != EACPMessageRole::User && Event.BlockTime != Expected.Timestamp) return false;
		if (Event.Birth.IdentitySource == EIdentitySource::DerivedFromRetainedJournalV1)
			return Event.Birth.MessageId == Expected.MessageId && Event.Birth.Timestamp == Expected.Timestamp
				&& Event.Birth.TimestampConvention == ETimestampConvention::JournalUnixMilliseconds;
		if (Event.Birth.IdentitySource != EIdentitySource::CapturedPresentationV1) return false;
	}
	if (Event.Birth.IdentitySource == EIdentitySource::CapturedPresentationV1)
		return Role == EACPMessageRole::User && Event.User.Presentation
			&& Event.Birth.MessageId == Event.User.Presentation->MessageId
			&& Event.Birth.Timestamp == Event.User.Presentation->Timestamp
			&& Event.Birth.TimestampConvention == ETimestampConvention::UnrealLocalWallV1;
	return !Event.Record && Event.Birth.IdentitySource == EIdentitySource::UnlinkedLocal;
}

bool ConsistentJournalBirth(const FACPChatMessage& Message)
{
	return Message.JournalLink && Message.JournalLink->Version == 1
		&& Message.MessageId == Message.JournalLink->Birth.MessageId
		&& Message.Timestamp == Message.JournalLink->Birth.Timestamp;
}

bool ValidExistingLink(const FACPChatMessage& Message)
{
	if (!ConsistentJournalBirth(Message)) return false;
	const auto& Linkage = *Message.JournalLink;
	if (Linkage.LastContentSequence < Linkage.FirstRecord.Sequence
		|| Linkage.LastContentSequence > NeoStackReplayPresentation::MaxExactInteger) return false;
	FEvent Birth;
	Birth.Record = Linkage.FirstRecord; Birth.RecordFingerprint = Linkage.FirstRecordFingerprint;
	Birth.Birth = Linkage.Birth; Birth.BlockTime = Linkage.Birth.Timestamp;
	Birth.User.Presentation = Message.PromptPresentation;
	return ValidSeed(Birth, Message.Role);
}

void ObserveJournalSequence(FReducerState& State, const FString& SessionId, uint64 Sequence)
{
	if (State.ExpectedJournalSession.IsEmpty()) State.ExpectedJournalSession = SessionId;
	State.LastAcceptedJournalSequence = State.LastAcceptedJournalSequence.IsSet()
		? FMath::Max(State.LastAcceptedJournalSequence.GetValue(), Sequence) : Sequence;
}

FRowChange& Change(FChanges& Changes, int32 Index)
{
	for (int32 I = 0; I < Changes.Count; ++I) if (Changes.Rows[I].MessageIndex == Index) return Changes.Rows[I];
	check(Changes.Count < UE_ARRAY_COUNT(Changes.Rows));
	FRowChange& Result = Changes.Rows[Changes.Count++]; Result.MessageIndex = Index; return Result;
}

void Finish(TArray<FACPChatMessage>& Messages, FReducerState& State, FChanges& Changes)
{
	if (!Messages.IsValidIndex(State.AssistantMessageIndex)) return;
	FACPChatMessage& Message = Messages[State.AssistantMessageIndex];
	Message.bIsStreaming = false;
	for (auto& Block : Message.ContentBlocks) Block.bIsStreaming = false;
	Change(Changes, State.AssistantMessageIndex).bFinalized = true;
	State.AssistantMessageIndex = INDEX_NONE;
	State.CurrentToolBlocks.Reset();
}

void Link(FACPChatMessage& Message, const FEvent& Event)
{
	if (!Event.Record) return;
	auto Value = Message.JournalLink ? MakeShared<FMessageJournalLink, ESPMode::ThreadSafe>(*Message.JournalLink)
		: MakeShared<FMessageJournalLink, ESPMode::ThreadSafe>();
	if (!Message.JournalLink)
	{
		Value->Birth = Event.Birth;
		Value->FirstRecord = *Event.Record;
		Value->FirstRecordFingerprint = Event.RecordFingerprint;
		if (Event.Kind == EEventKind::UserBoundary) Value->CommandId = Event.User.CommandId;
	}
	Value->LastContentSequence = Event.Record->Sequence;
	Message.JournalLink = MoveTemp(Value);
}

int64 TextDelta(const FString& Existing, const FString& Incoming)
{
	return Incoming.IsEmpty() ? 0 : static_cast<int64>(Bytes(Incoming)) - static_cast<int64>(Bytes(Existing));
}

int64 ToolDelta(const FACPContentBlock& Existing, const FACPContentBlock& Incoming)
{
	int64 Delta = TextDelta(Existing.ToolName, Incoming.ToolName) + TextDelta(Existing.ToolArguments, Incoming.ToolArguments)
		+ TextDelta(Existing.ToolCallKind, Incoming.ToolCallKind) + TextDelta(Existing.ToolCallStatus, Incoming.ToolCallStatus)
		+ TextDelta(Existing.ParentToolCallId, Incoming.ParentToolCallId);
	if (Incoming.Type == EACPContentBlockType::ToolResult)
	{
		Delta += TextDelta(Existing.ToolResultContent, Incoming.ToolResultContent);
		if (!Incoming.ToolResultImages.IsEmpty()) Delta += static_cast<int64>(ImageBytes(Incoming.ToolResultImages)) - static_cast<int64>(ImageBytes(Existing.ToolResultImages));
	}
	return Delta;
}

void ApplyTool(FACPContentBlock& Existing, FACPContentBlock&& Incoming)
{
	if (!Incoming.ToolName.IsEmpty()) Existing.ToolName = MoveTemp(Incoming.ToolName);
	if (!Incoming.ToolArguments.IsEmpty()) Existing.ToolArguments = MoveTemp(Incoming.ToolArguments);
	if (!Incoming.ToolCallKind.IsEmpty()) Existing.ToolCallKind = MoveTemp(Incoming.ToolCallKind);
	if (!Incoming.ToolCallStatus.IsEmpty()) Existing.ToolCallStatus = MoveTemp(Incoming.ToolCallStatus);
	if (!Incoming.ParentToolCallId.IsEmpty()) Existing.ParentToolCallId = MoveTemp(Incoming.ParentToolCallId);
	if (Incoming.Type == EACPContentBlockType::ToolResult)
	{
		if (!Incoming.ToolResultContent.IsEmpty()) Existing.ToolResultContent = MoveTemp(Incoming.ToolResultContent);
		if (!Incoming.ToolResultImages.IsEmpty()) Existing.ToolResultImages = MoveTemp(Incoming.ToolResultImages);
		Existing.bToolSuccess = Incoming.bToolSuccess;
	}
	Existing.bIsStreaming = Incoming.bIsStreaming;
	Existing.Timestamp = Incoming.Timestamp;
}
}

bool MakeJournalEvent(FParsedTranscriptUpdate&& Parsed, const NeoStackReplayPresentation::FJournalOrigin& Journal,
	const FRecordFingerprint& Fingerprint, FEvent& Out, FString& Error)
{
	Out = FEvent(); Error.Reset();
	if (Parsed.bHasUnrepresentedContent)
	{
		Error = TEXT("The transcript update contains unrepresented content and requires recovery handling.");
		return false;
	}
	FEvent Event;
	Event.Record = FRecordOrigin{Journal.SessionId, Journal.Sequence, Journal.UnixMilliseconds};
	Event.RecordFingerprint = Fingerprint;
	Event.BlockTime = Journal.EventTime;
	FACPSessionUpdate& Update = Parsed.Update;
	switch (Update.UpdateType)
	{
	case EACPUpdateType::UserMessageChunk: Event.Kind = EEventKind::UserBoundary; break;
	case EACPUpdateType::AgentMessageChunk: Event.Kind = Update.bIsSystemStatus ? EEventKind::System : EEventKind::Text; break;
	case EACPUpdateType::AgentThoughtChunk: Event.Kind = EEventKind::Thought; break;
	case EACPUpdateType::ToolCall: Event.Kind = EEventKind::ToolCall; break;
	case EACPUpdateType::ToolCallUpdate: Event.Kind = EEventKind::ToolResult; break;
	case EACPUpdateType::Error: Event.Kind = EEventKind::Error; break;
	default: Error = TEXT("The update does not contain transcript content."); return false;
	}
	if (!Fingerprint.bPresent || !NeoStackReplayPresentation::MakeLegacyMessageOrigin(Journal,
		Event.Kind == EEventKind::UserBoundary ? EACPMessageRole::User : EACPMessageRole::Assistant, Event.Birth, Error)) return false;
	if (Journal.EventTime != Event.Birth.Timestamp) { Error = TEXT("The journal event time is inconsistent."); return false; }
	if (Event.Kind == EEventKind::UserBoundary)
	{
		Event.User.DisplayText = MoveTemp(Update.TextChunk);
		Event.User.bHasNonTextContent = Parsed.bHasNonTextUserContent;
		Event.User.bDisplayTextIsProviderProjection = true;
	}
	else
	{
		Event.Content.Type = Event.Kind == EEventKind::Thought ? EACPContentBlockType::Thought
			: Event.Kind == EEventKind::System ? EACPContentBlockType::System
			: Event.Kind == EEventKind::ToolCall ? EACPContentBlockType::ToolCall
			: Event.Kind == EEventKind::ToolResult ? EACPContentBlockType::ToolResult
			: Event.Kind == EEventKind::Error ? EACPContentBlockType::Error : EACPContentBlockType::Text;
		Event.Content.Text = Event.Kind == EEventKind::Error && !Update.ErrorMessage.IsEmpty() ? MoveTemp(Update.ErrorMessage) : MoveTemp(Update.TextChunk);
		Event.Content.ToolCallId = MoveTemp(Update.ToolCallId); Event.Content.ToolName = MoveTemp(Update.ToolName);
		Event.Content.ToolArguments = MoveTemp(Update.ToolArguments); Event.Content.ToolCallKind = MoveTemp(Update.ToolCallKind);
		Event.Content.ToolCallStatus = MoveTemp(Update.ToolCallStatus); Event.Content.ParentToolCallId = MoveTemp(Update.ParentToolCallId);
		Event.Content.ToolResultContent = MoveTemp(Update.ToolResult); Event.Content.ToolResultImages = MoveTemp(Update.ToolResultImages);
		Event.Content.bToolSuccess = Update.bToolSuccess;
		Event.Content.Timestamp = Event.BlockTime;
	}
	Out = MoveTemp(Event);
	return true;
}

bool MakePromptEvent(const NeoStackReplayPresentation::FDecodedPrompt& Prompt,
	const NeoStackReplayPresentation::FJournalOrigin& Journal, const FRecordFingerprint& Fingerprint, FEvent& Out, FString& Error)
{
	Out = FEvent(); Error.Reset();
	if (!Fingerprint.bPresent) { Error = TEXT("The prompt record has no validated fingerprint."); return false; }
	FEvent Event; Event.Kind = EEventKind::UserBoundary;
	Event.Record = FRecordOrigin{Journal.SessionId, Journal.Sequence, Journal.UnixMilliseconds};
	Event.RecordFingerprint = Fingerprint;
	Event.Birth = Prompt.Origin; Event.BlockTime = Prompt.Origin.Timestamp;
	Event.User.DisplayText = Prompt.DisplayText; Event.User.CommandId = Prompt.CommandId;
	Event.User.Presentation = Prompt.Presentation;
	if (Prompt.Presentation) Event.User.Contexts = Prompt.Presentation->Contexts;
	Event.User.bStandaloneTextPrompt = Prompt.bStandaloneTextPrompt;
	Event.User.bHasNonTextContent = Prompt.bHasNonTextContent;
	Event.User.bDisplayTextIsProviderProjection = Prompt.bDisplayTextIsProviderProjection;
	Out = MoveTemp(Event);
	return true;
}

EApplyResult ApplyEvent(TArray<FACPChatMessage>& Messages, FReducerState& State, FEvent&& Event,
	const FReducerLimits& Limits, FChanges& OutChanges, FString& Error)
{
	OutChanges = FChanges(); Error.Reset();
	const auto Refuse = [&](EApplyResult Result, const TCHAR* Text) { Error = Text; return Result; };
	if (Messages.Num() != State.MessageById.Num() || (State.AssistantMessageIndex != INDEX_NONE
		&& (!Messages.IsValidIndex(State.AssistantMessageIndex) || Messages[State.AssistantMessageIndex].Role != EACPMessageRole::Assistant)))
		return Refuse(EApplyResult::Invalid, TEXT("The transcript reducer must own indexed rows."));
	if (Event.Record && !State.ExpectedJournalSession.IsEmpty()
		&& !State.ExpectedJournalSession.Equals(Event.Record->SessionId, ESearchCase::CaseSensitive))
		return Refuse(EApplyResult::Conflict, TEXT("The transcript event belongs to a different journal session."));
	if (Event.Kind == EEventKind::EndAssistant)
	{
		if (Event.Record)
		{
			NeoStackReplayPresentation::FJournalOrigin Journal; FMessageSeed Expected;
			if (!ReadJournalRecord(Event, EACPMessageRole::Assistant, Journal, Expected))
				return Refuse(EApplyResult::Invalid, TEXT("The terminal event has an invalid journal record."));
			if (State.LastAcceptedJournalSequence.IsSet() && Event.Record->Sequence <= State.LastAcceptedJournalSequence.GetValue())
				return Refuse(EApplyResult::Conflict, TEXT("The terminal event is not a new record in this journal."));
			if (State.AssistantMessageIndex != INDEX_NONE)
			{
				const auto& Current = Messages[State.AssistantMessageIndex];
				if (!ConsistentJournalBirth(Current)
					|| !Current.JournalLink->FirstRecord.SessionId.Equals(Event.Record->SessionId, ESearchCase::CaseSensitive)
					|| Event.Record->Sequence <= Current.JournalLink->LastContentSequence)
					return Refuse(EApplyResult::Conflict, TEXT("The terminal event has different assistant journal ownership."));
			}
			ObserveJournalSequence(State, Event.Record->SessionId, Event.Record->Sequence);
		}
		if (State.AssistantMessageIndex == INDEX_NONE) return EApplyResult::Unchanged;
		Finish(Messages, State, OutChanges); return EApplyResult::Applied;
	}
	const bool User = Event.Kind == EEventKind::UserBoundary;
	const bool Text = Event.Kind == EEventKind::Text || Event.Kind == EEventKind::Thought || Event.Kind == EEventKind::System;
	const EACPContentBlockType ExpectedType = Event.Kind == EEventKind::Text ? EACPContentBlockType::Text
		: Event.Kind == EEventKind::Thought ? EACPContentBlockType::Thought
		: Event.Kind == EEventKind::System ? EACPContentBlockType::System
		: Event.Kind == EEventKind::ToolCall ? EACPContentBlockType::ToolCall
		: Event.Kind == EEventKind::ToolResult ? EACPContentBlockType::ToolResult : EACPContentBlockType::Error;
	if (!User && ((!Text && Event.Kind != EEventKind::ToolCall && Event.Kind != EEventKind::ToolResult && Event.Kind != EEventKind::Error)
		|| Event.Content.Type != ExpectedType)) return Refuse(EApplyResult::Invalid, TEXT("The transcript event type is inconsistent."));
	if (Text && Event.Content.Text.IsEmpty()) return EApplyResult::Unchanged;
	uint64 IncomingBytes = 0;
	if (!EventBytes(Event, IncomingBytes) || !ValidSeed(Event, User ? EACPMessageRole::User : EACPMessageRole::Assistant))
		return Refuse(EApplyResult::Invalid, TEXT("The transcript event has invalid identity or content."));
	if (User && Event.User.bStandaloneTextPrompt && (Event.User.DisplayText.IsEmpty() || Event.User.bHasNonTextContent
		|| !Event.User.Contexts.IsEmpty() || !Event.User.ProviderText.IsEmpty() || Event.User.bDisplayTextIsProviderProjection))
		return Refuse(EApplyResult::Invalid, TEXT("The prompt has inconsistent standalone-text provenance."));
	// A command must have an owned home on the admitted row. Otherwise rebuilding
	// indexes loses its identity (and permits a duplicate optimistic prompt).
	if (User && !Event.User.CommandId.IsEmpty() && !Event.User.Presentation && !Event.Record)
		return Refuse(EApplyResult::Invalid, TEXT("A local command requires captured prompt presentation."));
	if (User && Event.User.Presentation)
	{
		FACPChatMessage Probe(Event.Birth.MessageId, Event.Birth.Timestamp);
		Probe.Contexts = Event.User.Contexts; Probe.bStandaloneTextPrompt = Event.User.bStandaloneTextPrompt;
		FACPContentBlock Block(Probe.Timestamp); Block.Text = Event.User.DisplayText;
		Probe.ContentBlocks.Add(MoveTemp(Block));
		if (!Event.User.CommandId.Equals(Event.User.Presentation->CommandId, ESearchCase::CaseSensitive)
			|| !NeoStackPromptPresentation::MatchesMessage(*Event.User.Presentation, Probe))
			return Refuse(EApplyResult::Invalid, TEXT("The prompt display does not match its captured presentation."));
	}
	const int32* ById = State.MessageById.Find(Event.Birth.MessageId);
	const int32* ByCommand = User && !Event.User.CommandId.IsEmpty() ? State.UserByCommand.Find(FExactStringKey{Event.User.CommandId}) : nullptr;
	if (User && (ById || ByCommand))
	{
		if (!ById || (ByCommand && *ByCommand != *ById) || !Messages.IsValidIndex(*ById) || !SameUser(Messages[*ById], Event))
			return Refuse(EApplyResult::Conflict, TEXT("The prompt identity already belongs to different content."));
		FACPChatMessage& Existing = Messages[*ById];
		if (Event.Record && Existing.JournalLink)
		{
			const auto& Linkage = *Existing.JournalLink;
			if (!Linkage.FirstRecord.SessionId.Equals(Event.Record->SessionId, ESearchCase::CaseSensitive)
				|| Linkage.FirstRecord.Sequence != Event.Record->Sequence || Linkage.FirstRecord.UnixMilliseconds != Event.Record->UnixMilliseconds
				|| !Linkage.FirstRecordFingerprint.Equals(Event.RecordFingerprint))
				return Refuse(EApplyResult::Conflict, TEXT("The prompt journal identity conflicts with the saved row."));
		}
		if (Event.Record && !Existing.JournalLink)
		{
			if (!Existing.PromptPresentation) return Refuse(EApplyResult::Conflict, TEXT("An unlinked legacy row cannot acquire guessed journal identity."));
			Link(Existing, Event); ObserveJournalSequence(State, Event.Record->SessionId, Event.Record->Sequence);
			Change(OutChanges, *ById).bMetadataOnly = true; return EApplyResult::Applied;
		}
		if (Event.Record) ObserveJournalSequence(State, Event.Record->SessionId, Event.Record->Sequence);
		return EApplyResult::Unchanged;
	}
	if (Event.Record && State.LastAcceptedJournalSequence.IsSet()
		&& Event.Record->Sequence <= State.LastAcceptedJournalSequence.GetValue())
		return Refuse(EApplyResult::Conflict, TEXT("The transcript event is not a new record in this journal."));
	const bool NewMessage = User || State.AssistantMessageIndex == INDEX_NONE;
	if (NewMessage && ById) return Refuse(EApplyResult::Conflict, TEXT("The new message identity is already present."));
	if (Limits.MaxMessages <= 0 || Limits.MaxBlocksPerMessage <= 0 || !Limits.MaxOwnedContentBytes
		|| (NewMessage && Messages.Num() >= Limits.MaxMessages))
		return Refuse(EApplyResult::LimitExceeded, TEXT("The transcript exceeds its configured limits."));
	FACPChatMessage* Current = NewMessage ? nullptr : &Messages[State.AssistantMessageIndex];
	// No implicit journal adoption of a random-GUID local assistant, and no
	// untracked local content inside a journal-linked assistant.
	if (Current && static_cast<bool>(Current->JournalLink) != Event.Record.IsSet())
		return Refuse(EApplyResult::Conflict, TEXT("The assistant content has a different journal ownership mode."));
	if (Current && Current->JournalLink && !ConsistentJournalBirth(*Current))
		return Refuse(EApplyResult::Conflict, TEXT("The assistant journal birth does not match its saved row."));
	if (Current && Current->JournalLink && Event.Record
		&& (!Current->JournalLink->FirstRecord.SessionId.Equals(Event.Record->SessionId, ESearchCase::CaseSensitive)
			|| Event.Record->Sequence <= Current->JournalLink->LastContentSequence))
		return Refuse(EApplyResult::Conflict, TEXT("The assistant event is not a new record in this journal."));
	int32 Target = INDEX_NONE, Call = INDEX_NONE;
	bool AppendText = false;
	const bool Tool = Event.Kind == EEventKind::ToolCall || Event.Kind == EEventKind::ToolResult;
	if (Current && Text && !Current->ContentBlocks.IsEmpty())
	{
		const auto& Last = Current->ContentBlocks.Last();
		AppendText = Last.Type == Event.Content.Type && Last.bIsStreaming;
		if (AppendText) Target = Current->ContentBlocks.Num() - 1;
	}
	if (Current && Tool && !Event.Content.ToolCallId.IsEmpty())
	{
		if (const auto* Indices = State.CurrentToolBlocks.Find(FExactStringKey{Event.Content.ToolCallId}))
		{
			Target = Event.Kind == EEventKind::ToolCall ? Indices->Call : Indices->Result;
			if (Event.Kind == EEventKind::ToolResult) Call = Indices->Call;
		}
	}
	if ((Target != INDEX_NONE && (!Current || !Current->ContentBlocks.IsValidIndex(Target)))
		|| (Call != INDEX_NONE && (!Current || !Current->ContentBlocks.IsValidIndex(Call))))
		return Refuse(EApplyResult::Invalid, TEXT("The transcript block index is stale."));
	if (Tool && Current && ((Target != INDEX_NONE && (Current->ContentBlocks[Target].Type != Event.Content.Type
		|| !Current->ContentBlocks[Target].ToolCallId.Equals(Event.Content.ToolCallId, ESearchCase::CaseSensitive)))
		|| (Call != INDEX_NONE && (Current->ContentBlocks[Call].Type != EACPContentBlockType::ToolCall
			|| !Current->ContentBlocks[Call].ToolCallId.Equals(Event.Content.ToolCallId, ESearchCase::CaseSensitive)))))
		return Refuse(EApplyResult::Invalid, TEXT("The transcript tool index is stale."));
	if (Current && Target == INDEX_NONE && Current->ContentBlocks.Num() >= Limits.MaxBlocksPerMessage)
		return Refuse(EApplyResult::LimitExceeded, TEXT("The message exceeds its block limit."));
	int64 Delta = User ? static_cast<int64>(IncomingBytes) : static_cast<int64>(BlockBytes(Event.Content));
	if (AppendText) Delta = static_cast<int64>(Bytes(Event.Content.Text));
	else if (Current && Target != INDEX_NONE) Delta = ToolDelta(Current->ContentBlocks[Target], Event.Content);
	if (Call != INDEX_NONE)
	{
		const auto& Existing = Current->ContentBlocks[Call];
		Delta += TextDelta(Existing.ToolName, Event.Content.ToolName) + TextDelta(Existing.ToolArguments, Event.Content.ToolArguments)
			+ TextDelta(Existing.ToolCallKind, Event.Content.ToolCallKind) + TextDelta(Existing.ToolCallStatus, Event.Content.ToolCallStatus);
	}
	if ((Delta < 0 && static_cast<uint64>(-Delta) > State.OwnedContentBytes)
		|| (Delta >= 0 && (State.OwnedContentBytes > Limits.MaxOwnedContentBytes || static_cast<uint64>(Delta) > Limits.MaxOwnedContentBytes - State.OwnedContentBytes)))
		return Refuse(EApplyResult::LimitExceeded, TEXT("The transcript exceeds its content limit."));
	// All recoverable admission failures are above this point.
	if (Event.Record) ObserveJournalSequence(State, Event.Record->SessionId, Event.Record->Sequence);
	if (User) Finish(Messages, State, OutChanges);
	if (NewMessage)
	{
		FACPChatMessage Message(Event.Birth.MessageId, Event.Birth.Timestamp);
		Message.Role = User ? EACPMessageRole::User : EACPMessageRole::Assistant; Message.bIsStreaming = !User;
		const int32 Index = Messages.Add(MoveTemp(Message)); State.MessageById.Add(Event.Birth.MessageId, Index);
		Change(OutChanges, Index).bAdded = true;
		if (!User) State.AssistantMessageIndex = Index;
		Current = &Messages[Index];
	}
	const int32 MessageIndex = User ? Messages.Num() - 1 : State.AssistantMessageIndex;
	FRowChange& Changed = Change(OutChanges, MessageIndex);
	if (User)
	{
		Current->Contexts = MoveTemp(Event.User.Contexts); Current->ProviderText = MoveTemp(Event.User.ProviderText);
		Current->PromptPresentation = Event.User.Presentation; Current->bStandaloneTextPrompt = Event.User.bStandaloneTextPrompt;
		FACPContentBlock Block(Current->Timestamp); Block.Type = EACPContentBlockType::Text; Block.Text = MoveTemp(Event.User.DisplayText);
		Current->ContentBlocks.Add(MoveTemp(Block));
		if (!Event.User.CommandId.IsEmpty()) State.UserByCommand.Add(FExactStringKey{Event.User.CommandId}, MessageIndex);
		OutChanges.bAddedUser = true;
	}
	else if (AppendText)
	{
		auto& Block = Current->ContentBlocks[Target];
		if (Event.Content.Type == EACPContentBlockType::Text || Event.Content.Type == EACPContentBlockType::Thought)
		{
			Changed.AppendedPart = Target; Changed.PreviousCharacters = Block.Text.Len();
		}
		Block.Text += Event.Content.Text;
	}
	else
	{
		if (Call != INDEX_NONE)
		{
			auto& Existing = Current->ContentBlocks[Call];
			if (!Event.Content.ToolName.IsEmpty()) Existing.ToolName = Event.Content.ToolName;
			if (!Event.Content.ToolArguments.IsEmpty()) Existing.ToolArguments = Event.Content.ToolArguments;
			if (!Event.Content.ToolCallKind.IsEmpty()) Existing.ToolCallKind = Event.Content.ToolCallKind;
			if (!Event.Content.ToolCallStatus.IsEmpty()) Existing.ToolCallStatus = Event.Content.ToolCallStatus;
		}
		Event.Content.Timestamp = Event.BlockTime; Event.Content.bIsStreaming = Text;
		if (Target != INDEX_NONE) ApplyTool(Current->ContentBlocks[Target], MoveTemp(Event.Content));
		else
		{
			const FString ToolId = Event.Content.ToolCallId;
			const int32 Index = Current->ContentBlocks.Add(MoveTemp(Event.Content));
			if (Tool && !ToolId.IsEmpty())
			{
				auto& Indices = State.CurrentToolBlocks.FindOrAdd(FExactStringKey{ToolId});
				if (Event.Kind == EEventKind::ToolCall) Indices.Call = Index; else Indices.Result = Index;
			}
		}
	}
	Link(*Current, Event);
	State.OwnedContentBytes = Delta >= 0 ? State.OwnedContentBytes + static_cast<uint64>(Delta) : State.OwnedContentBytes - static_cast<uint64>(-Delta);
	if (Event.Kind == EEventKind::Error) Finish(Messages, State, OutChanges);
	return EApplyResult::Applied;
}

EIndexResult IndexExistingSlice(const TArray<FACPChatMessage>& Messages, int32 ExistingAssistantIndex,
	FIndexCursor& Cursor, FReducerState& State, int32 MaxItems, FString& Error)
{
	Error.Reset();
	if (MaxItems <= 0 || Cursor.Message < 0 || Cursor.Message > Messages.Num() || Cursor.Block < 0
		|| (Cursor.Message == Messages.Num() ? Cursor.Block != 0 : Cursor.Block > Messages[Cursor.Message].ContentBlocks.Num() + 1)
		|| (ExistingAssistantIndex != INDEX_NONE && (!Messages.IsValidIndex(ExistingAssistantIndex) || Messages[ExistingAssistantIndex].Role != EACPMessageRole::Assistant)))
		return EIndexResult::Invalid;
	int32 Used = 0;
	while (Cursor.Message < Messages.Num() && Used < MaxItems)
	{
		const auto& Message = Messages[Cursor.Message];
		if (Cursor.Block == 0)
		{
			if (!Message.MessageId.IsValid() || State.MessageById.Contains(Message.MessageId)) return EIndexResult::Conflict;
			if (Message.JournalLink)
			{
				if (!ValidExistingLink(Message)) return EIndexResult::Invalid;
				const auto& Record = Message.JournalLink->FirstRecord;
				if (!State.ExpectedJournalSession.IsEmpty() && !State.ExpectedJournalSession.Equals(Record.SessionId, ESearchCase::CaseSensitive))
					return EIndexResult::Conflict;
				// Content links do not include terminal/non-transcript records. This
				// guards subsequent admission but is never a safe-restart receipt.
				ObserveJournalSequence(State, Record.SessionId, Message.JournalLink->LastContentSequence);
			}
			State.MessageById.Add(Message.MessageId, Cursor.Message);
			State.OwnedContentBytes += Bytes(Message.ProviderText);
			for (const auto& Context : Message.Contexts) State.OwnedContentBytes += ContextBytes(Context);
			const FString Command = Message.PromptPresentation ? Message.PromptPresentation->CommandId
				: Message.JournalLink ? Message.JournalLink->CommandId : FString();
			if (!Command.IsEmpty())
			{
				const FExactStringKey Key{Command};
				if (State.UserByCommand.Contains(Key)) return EIndexResult::Conflict;
				State.UserByCommand.Add(Key, Cursor.Message);
				State.OwnedContentBytes += Bytes(Command);
			}
			if (Message.PromptPresentation)
			{
				FString Json;
				if (!NeoStackPromptPresentation::Serialize(*Message.PromptPresentation, Json, Error)) return EIndexResult::Invalid;
				State.OwnedContentBytes += Bytes(Json);
			}
			++Used; Cursor.Block = 1;
		}
		while (Cursor.Block <= Message.ContentBlocks.Num() && Used < MaxItems)
		{
			const int32 Index = Cursor.Block - 1; const auto& Block = Message.ContentBlocks[Index];
			State.OwnedContentBytes += BlockBytes(Block);
			if (Cursor.Message == ExistingAssistantIndex && !Block.ToolCallId.IsEmpty())
			{
				auto& Indices = State.CurrentToolBlocks.FindOrAdd(FExactStringKey{Block.ToolCallId});
				if (Block.Type == EACPContentBlockType::ToolCall) Indices.Call = Index;
				else if (Block.Type == EACPContentBlockType::ToolResult) Indices.Result = Index;
			}
			++Used; ++Cursor.Block;
		}
		if (Cursor.Block > Message.ContentBlocks.Num()) { ++Cursor.Message; Cursor.Block = 0; }
	}
	if (Cursor.Message != Messages.Num()) return EIndexResult::Pending;
	State.AssistantMessageIndex = ExistingAssistantIndex;
	return EIndexResult::Complete;
}
}
