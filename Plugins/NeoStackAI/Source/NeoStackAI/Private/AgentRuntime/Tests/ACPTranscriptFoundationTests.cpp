// Copyright 2026 Betide Studio. All Rights Reserved.
#if WITH_DEV_AUTOMATION_TESTS
#include "AgentRuntime/ACPTranscriptReducer.h"
#include "AgentRuntime/ACPSessionUpdateProcessor.h"
#include "AgentRuntime/ReplayPresentation.h"
#include "AgentRuntime/PromptPresentation.h"
#include "ACPSessionManager.h"
#include "AgentService.h"
#include "Async/TaskGraphInterfaces.h"
#include "Dom/JsonObject.h"
#include "JsonObjectConverter.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "Serialization/JsonSerializer.h"

namespace
{
TSharedPtr<FJsonObject> ReadFixture(const TCHAR* Json)
{
	TSharedPtr<FJsonObject> Out;
	FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(FString(Json)), Out);
	return Out;
}

const TCHAR* const TranscriptFixtures[] = {
	TEXT(R"JSON({"sessionUpdate":"user_message_chunk","text":"First question"})JSON"),
	TEXT(R"JSON({"sessionId":"synthetic-provider","update":{"sessionUpdate":"agent_message_chunk","content":{"type":"text","text":"\u001b[31mcaf\u00e9 e\u0301 \ud83d\ude80\u001b[0m"}}})JSON"),
	TEXT(R"JSON({"type":"agent_message_chunk","text":" appended"})JSON"),
	TEXT(R"JSON({"sessionUpdate":"agent_thought_chunk","content":{"type":"text","text":"thinking"}})JSON"),
	TEXT(R"JSON({"sessionUpdate":"agent_thought_chunk","text":" more"})JSON"),
	TEXT(R"JSON({"sessionUpdate":"tool_call","toolCallId":"read-1","title":"Read","kind":"read","status":"pending","_meta":{"claudeCode":{"toolName":"Read","parentToolCallId":"parent-1"}},"rawInput":{},"locations":[{"path":"Source/Fixture.cpp","line":7}]})JSON"),
	TEXT(R"JSON({"sessionUpdate":"tool_call_update","toolCallId":"read-1","status":"in_progress","rawInput":{"file_path":"Source/Fixture.cpp"}})JSON"),
	TEXT(R"JSON({"sessionUpdate":"tool_call_update","toolCallId":"read-1","status":"completed","content":[{"type":"text","text":"result"},{"type":"image","data":"U3ludGhldGlj","mimeType":"image/png"},{"type":"content","content":{"type":"text","text":"nested"}},{"type":"content","content":{"type":"image","source":{"type":"base64","data":"U3ludGhldGlj","media_type":"image/png"}}}]})JSON"),
	TEXT(R"JSON({"sessionUpdate":"agent_message_chunk","content":{"type":"text","text":"Compacting context"},"_meta":{"systemStatus":"compacting"}})JSON"),
	TEXT(R"JSON({"sessionUpdate":"agent_message_chunk","text":"Answer"})JSON"),
	TEXT(R"JSON({"sessionUpdate":"user_message_chunk","text":""})JSON"),
	TEXT(R"JSON({"sessionUpdate":"tool_call","toolCallId":"edit-123","title":"{}","arguments":{"path":"Source/Other.cpp"}})JSON"),
	TEXT(R"JSON({"sessionUpdate":"tool_call_update","toolCallId":"edit-123","status":"failed","content":[{"type":"diff","path":"Source/Other.cpp","oldText":"before","newText":"after"},{"type":"terminal","terminalId":"synthetic-terminal"}]})JSON"),
	TEXT(R"JSON({"sessionUpdate":"error","code":-32000,"message":"Brief synthetic error","data":{"details":"Detailed synthetic error"}})JSON")
};

bool OldParse(const TSharedPtr<FJsonObject>& Params, FACPSessionUpdate& Out)
{
	FACPSessionModelState Models;
	FACPSessionModeState Modes;
	TArray<TSharedPtr<FJsonValue>> Options;
	TArray<FACPSlashCommand> Commands;
	FACPUsageData Usage;
	TMap<FString, bool> BooleanOptions;
	bool UsesOptions = false;
	FString ReasoningId, Reasoning;
	TArray<FString> Efforts;
	FACPSessionUpdateParseState State{Models, Modes, Options, Commands, Usage, BooleanOptions,
		UsesOptions, ReasoningId, Efforts, Reasoning};
	FACPSessionUpdateParseContext Context;
	Context.FallbackUnrealSessionId = TEXT("synthetic-transcript-foundation");
	Context.ResolveUnrealSession = [](const FString&) { return FString(TEXT("synthetic-transcript-foundation")); };
	int32 Calls = 0;
	FACPSessionUpdateSink Sink;
	Sink.OnUpdate = [&](const FACPSessionUpdate& Value) { Out = Value; ++Calls; };
	// Actual unmodified recognized production parser. Fixtures contain no settings,
	// title, provider, authentication, or other singleton side-effect branches.
	FACPSessionUpdateProcessor::Process(Params, Context, State, Sink);
	return Calls == 1;
}

FString ReflectedUpdate(const FACPSessionUpdate& Update)
{
	FString Json;
	FJsonObjectConverter::UStructToJsonObjectString(FACPSessionUpdate::StaticStruct(), &Update, Json);
	return Json;
}

FString ReflectedMessage(const FACPChatMessage& Message)
{
	FString Json;
	FJsonObjectConverter::UStructToJsonObjectString(FACPChatMessage::StaticStruct(), &Message, Json);
	return Json;
}

NeoStackReplayPresentation::FJournalOrigin Journal(uint64 Sequence)
{
	NeoStackReplayPresentation::FJournalOrigin Out;
	Out.SessionId = TEXT("synthetic-transcript-foundation"); Out.Sequence = Sequence;
	Out.UnixMilliseconds = 1700000000123ULL + Sequence;
	Out.EventTime = FDateTime(1970, 1, 1) + FTimespan(static_cast<int64>(Out.UnixMilliseconds) * ETimespan::TicksPerMillisecond);
	return Out;
}

NeoStackTranscript::FRecordFingerprint Fingerprint(uint64 Sequence)
{
	// Synthetic opaque fingerprints only; these fixtures do not certify a wire
	// canonicalization algorithm or write a durable coverage receipt.
	NeoStackTranscript::FRecordFingerprint Out; Out.bPresent = true;
	for (int32 Index = 0; Index < 8; ++Index) Out.Bytes[Index] = static_cast<uint8>(Sequence >> (Index * 8));
	return Out;
}

NeoStackTranscript::FReducerLimits Limits()
{
	NeoStackTranscript::FReducerLimits Out; Out.MaxMessages = 100; Out.MaxBlocksPerMessage = 100;
	Out.MaxOwnedContentBytes = 8 * 1024 * 1024; return Out;
}

bool TextEvent(const FString& Text, uint64 Sequence, NeoStackTranscript::FEvent& Out)
{
	NeoStackTranscript::FParsedTranscriptUpdate Parsed;
	Parsed.Update.UpdateType = EACPUpdateType::AgentMessageChunk; Parsed.Update.TextChunk = Text;
	FString Error;
	return NeoStackTranscript::MakeJournalEvent(MoveTemp(Parsed), Journal(Sequence), Fingerprint(Sequence), Out, Error);
}

bool SameReducer(const TArray<FACPChatMessage>& A, const NeoStackTranscript::FReducerState& AS,
	const TArray<FACPChatMessage>& B, const NeoStackTranscript::FReducerState& BS)
{
	if (A.Num() != B.Num() || AS.AssistantMessageIndex != BS.AssistantMessageIndex || AS.OwnedContentBytes != BS.OwnedContentBytes
		|| !AS.ExpectedJournalSession.Equals(BS.ExpectedJournalSession, ESearchCase::CaseSensitive)
		|| AS.LastAcceptedJournalSequence != BS.LastAcceptedJournalSequence
		|| AS.MessageById.Num() != BS.MessageById.Num() || AS.UserByCommand.Num() != BS.UserByCommand.Num()
		|| AS.CurrentToolBlocks.Num() != BS.CurrentToolBlocks.Num()) return false;
	for (int32 Index = 0; Index < A.Num(); ++Index)
		if (A[Index].JournalLink != B[Index].JournalLink || !ReflectedMessage(A[Index]).Equals(ReflectedMessage(B[Index]), ESearchCase::CaseSensitive)) return false;
	for (const auto& Pair : AS.MessageById)
	{
		const auto* Other = BS.MessageById.Find(Pair.Key);
		if (!Other || *Other != Pair.Value) return false;
	}
	for (const auto& Pair : AS.UserByCommand)
	{
		const auto* Other = BS.UserByCommand.Find(Pair.Key);
		if (!Other || *Other != Pair.Value) return false;
	}
	for (const auto& Pair : AS.CurrentToolBlocks)
	{
		const auto* Other = BS.CurrentToolBlocks.Find(Pair.Key);
		if (!Other || Other->Call != Pair.Value.Call || Other->Result != Pair.Value.Result) return false;
	}
	return true;
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeTranscriptParserParityTest, "NeoStack.NativeChat.TranscriptFoundation.ParserParity",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeTranscriptParserParityTest::RunTest(const FString&)
{
	using namespace NeoStackTranscript;
	for (int32 Index = 0; Index < UE_ARRAY_COUNT(TranscriptFixtures); ++Index)
	{
		const auto Params = ReadFixture(TranscriptFixtures[Index]);
		if (!TestTrue(TEXT("Synthetic fixture parses"), Params.IsValid())) return false;
		FACPSessionUpdate Legacy;
		if (!TestTrue(TEXT("Production parser emits one recognized update"), OldParse(Params, Legacy))) return false;
		FParsedTranscriptUpdate New; FString Error;
		if (!TestEqual(TEXT("Transcript-only parser recognizes fixture"), ParseTranscriptUpdate(Params, New, Error), ETranscriptParseResult::Transcript)) return false;
		const FString OldJson = ReflectedUpdate(Legacy), NewJson = ReflectedUpdate(New.Update);
		TestTrue(FString::Printf(TEXT("All reflected live fields match production, fixture %d"), Index),
			!OldJson.IsEmpty() && OldJson.Equals(NewJson, ESearchCase::CaseSensitive));
		TestFalse(TEXT("Supported fixture has no omitted content"), New.bHasUnrepresentedContent);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeTranscriptParserBoundsTest, "NeoStack.NativeChat.TranscriptFoundation.ParserBounds",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeTranscriptParserBoundsTest::RunTest(const FString&)
{
	using namespace NeoStackTranscript;
	FParsedTranscriptUpdate Parsed; FString Error;
	for (const TCHAR* Json : {
		TEXT(R"JSON({"update":false})JSON"),
		TEXT(R"JSON({"sessionUpdate":"agent_message_chunk","content":{"text":false}})JSON"),
		TEXT(R"JSON({"sessionUpdate":"agent_message_chunk","content":{"text":"x"},"_meta":{"systemStatus":3}})JSON"),
		TEXT(R"JSON({"sessionUpdate":"tool_call_update","toolCallId":"x","content":[true]})JSON"),
		TEXT(R"JSON({"sessionUpdate":"tool_call","toolCallId":"x","locations":[{"path":"synthetic","line":1.25}]})JSON"),
		TEXT(R"JSON({"sessionUpdate":"error","code":true,"message":"x"})JSON")})
	{
		TestEqual(TEXT("Malformed recognized shape rejected without unsafe field access"),
			ParseTranscriptUpdate(ReadFixture(Json), Parsed, Error), ETranscriptParseResult::Invalid);
		TestTrue(TEXT("Failed output has no carried text/images"), Parsed.Update.TextChunk.IsEmpty() && Parsed.Update.ToolResultImages.IsEmpty());
	}
	TestEqual(TEXT("Unknown update cannot become default assistant text"), ParseTranscriptUpdate(
		ReadFixture(TEXT(R"JSON({"sessionUpdate":"future_content","text":"not silently accepted"})JSON")), Parsed, Error), ETranscriptParseResult::Unsupported);
	for (const TCHAR* Type : {TEXT("plan"), TEXT("usage_update"), TEXT("config_option_update"), TEXT("session_info_update")})
	{
		const auto Object = MakeShared<FJsonObject>(); Object->SetStringField(TEXT("sessionUpdate"), Type);
		TestEqual(TEXT("Known non-transcript types require their separate cache parser"), ParseTranscriptUpdate(Object, Parsed, Error), ETranscriptParseResult::KnownNonTranscript);
	}
	const auto Media = ReadFixture(TEXT(R"JSON({"sessionUpdate":"user_message_chunk","content":{"type":"image","data":"U3ludGhldGlj","mimeType":"image/png"}})JSON"));
	TestEqual(TEXT("Imported media keeps a user boundary"), ParseTranscriptUpdate(Media, Parsed, Error), ETranscriptParseResult::Transcript);
	TestTrue(TEXT("Media-only boundary is explicitly unrepresented, not fake recovered text"), Parsed.bHasNonTextUserContent && Parsed.bHasUnrepresentedContent && Parsed.Update.TextChunk.IsEmpty());
	const auto UnknownTool = ReadFixture(TEXT(R"JSON({"sessionUpdate":"tool_call_update","toolCallId":"x","content":[{"type":"future_content"}]})JSON"));
	TestEqual(TEXT("Known tool envelope can report a representation gap"), ParseTranscriptUpdate(UnknownTool, Parsed, Error), ETranscriptParseResult::Transcript);
	TestTrue(TEXT("Unsupported inner content is not called complete"), Parsed.bHasUnrepresentedContent);
	const auto FlatStatus = ReadFixture(TEXT(R"JSON({"type":"agent_message_chunk","text":"Compaction finished","_meta":{"systemStatus":"compacted"}})JSON"));
	TestEqual(TEXT("Flat system-status envelope is represented"), ParseTranscriptUpdate(FlatStatus, Parsed, Error), ETranscriptParseResult::Transcript);
	TestTrue(TEXT("Flat status preserves both its text and status metadata"), Parsed.Update.bIsSystemStatus
		&& Parsed.Update.TextChunk.Equals(TEXT("Compaction finished"), ESearchCase::CaseSensitive)
		&& Parsed.Update.SystemStatus.Equals(TEXT("compacted"), ESearchCase::CaseSensitive));
	TSharedPtr<FJsonObject> Owned = ReadFixture(TEXT(R"JSON({"sessionUpdate":"agent_message_chunk","text":"owned output"})JSON"));
	const TWeakPtr<FJsonObject> Weak = Owned;
	TestEqual(TEXT("Owned output parses"), ParseTranscriptUpdate(Owned, Parsed, Error), ETranscriptParseResult::Transcript);
	Owned.Reset();
	TestFalse(TEXT("Parsed output retains no DOM"), Weak.IsValid());
	TestEqual(TEXT("Text survives input release"), Parsed.Update.TextChunk, FString(TEXT("owned output")));
	const auto Huge = MakeShared<FJsonObject>(); Huge->SetStringField(TEXT("sessionUpdate"), TEXT("agent_message_chunk"));
	Huge->SetStringField(TEXT("text"), FString::ChrN(NeoStackReplayPresentation::MaxPayloadBytes + 1, TEXT('x')));
	TestEqual(TEXT("Oversized payload refused"), ParseTranscriptUpdate(Huge, Parsed, Error), ETranscriptParseResult::Invalid);
	const TCHAR NulText[] = {TEXT('a'), 0, TEXT('b')}; Huge->SetStringField(TEXT("text"), FString(3, NulText));
	TestEqual(TEXT("Actual embedded NUL refused"), ParseTranscriptUpdate(Huge, Parsed, Error), ETranscriptParseResult::Invalid);
	Huge->SetObjectField(TEXT("update"), Huge);
	TestEqual(TEXT("Cyclic borrowed DOM preflight terminates"), ParseTranscriptUpdate(Huge, Parsed, Error), ETranscriptParseResult::Invalid);
	Huge->RemoveField(TEXT("update"));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeTranscriptReducerParityTest, "NeoStack.NativeChat.TranscriptFoundation.ReducerParity",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeTranscriptReducerParityTest::RunTest(const FString&)
{
	using namespace NeoStackTranscript;
	FACPSessionManager Manager(false); FAgentService Service;
	ON_SCOPE_EXIT { FTaskGraphInterface::Get().ProcessThreadUntilIdle(ENamedThreads::GameThread); };
	const FString SessionId = TEXT("synthetic-transcript-foundation");
	FACPActiveSession Legacy; Legacy.Metadata.SessionId = SessionId; Legacy.bIsLoadingHistory = true;
	Manager.ActiveSessions.Add(SessionId, MoveTemp(Legacy));
	TArray<FACPChatMessage> Candidate; FReducerState State;
	for (int32 Index = 0; Index < UE_ARRAY_COUNT(TranscriptFixtures); ++Index)
	{
		const auto Params = ReadFixture(TranscriptFixtures[Index]); FACPSessionUpdate Old;
		if (!OldParse(Params, Old)) return false;
		Service.ApplySessionUpdate(Manager, SessionId, Old);
		FParsedTranscriptUpdate Parsed; FString Error; NeoStackTranscript::FEvent Event; FChanges Changes;
		if (ParseTranscriptUpdate(Params, Parsed, Error) != ETranscriptParseResult::Transcript
			|| !MakeJournalEvent(MoveTemp(Parsed), Journal(Index), Fingerprint(Index), Event, Error)) return false;
		if (!TestEqual(TEXT("Pure reducer accepts recognized event"), ApplyEvent(Candidate, State, MoveTemp(Event), Limits(), Changes, Error), EApplyResult::Applied)) return false;
		const auto* Actual = Manager.GetActiveSession(SessionId);
		if (!TestEqual(TEXT("Reference reducer and pure candidate have equal row grouping"), Candidate.Num(), Actual->Messages.Num())) return false;
		for (int32 Row = 0; Row < Candidate.Num(); ++Row)
		{
			FACPChatMessage Comparable = Actual->Messages[Row]; const auto& Expected = Candidate[Row];
			if (!TestEqual(TEXT("Block grouping matches the reference reducer"), Comparable.ContentBlocks.Num(), Expected.ContentBlocks.Num())) return false;
			// The reference reducer assigns wall time and GUIDs; normalize only
			// those fields for the parity check. Exact identity/time is asserted
			// independently below.
			Comparable.MessageId = Expected.MessageId; Comparable.Timestamp = Expected.Timestamp;
			for (int32 Block = 0; Block < Comparable.ContentBlocks.Num(); ++Block) Comparable.ContentBlocks[Block].Timestamp = Expected.ContentBlocks[Block].Timestamp;
			TestTrue(FString::Printf(TEXT("Actual production content/flags match after event %d, row %d"), Index, Row),
				ReflectedMessage(Comparable).Equals(ReflectedMessage(Expected), ESearchCase::CaseSensitive));
		}
	}
	FGuid ExpectedUser, ExpectedAssistant;
	FGuid::Parse(TEXT("491fe91d-7f4e-5fe5-aff2-95eb81ab7ce9"), ExpectedUser);
	FGuid::Parse(TEXT("34fb436a-75ef-51cb-9c27-10ba6376f917"), ExpectedAssistant);
	TestEqual(TEXT("User has independent fixed derived ID"), Candidate[0].MessageId, ExpectedUser);
	TestEqual(TEXT("Assistant has independent first-content derived ID"), Candidate[1].MessageId, ExpectedAssistant);
	TestEqual(TEXT("Later chunks preserve assistant original timestamp ticks"), Candidate[1].Timestamp.GetTicks(), Journal(1).EventTime.GetTicks());
	TestEqual(TEXT("First text block retains original event time"), Candidate[1].ContentBlocks[0].Timestamp.GetTicks(), Journal(1).EventTime.GetTicks());
	TestTrue(TEXT("Derived clock convention is explicit"), Candidate[1].JournalLink && Candidate[1].JournalLink->Birth.TimestampConvention == ETimestampConvention::JournalUnixMilliseconds);
	TestEqual(TEXT("Empty imported user is retained"), Candidate[2].ContentBlocks[0].Text, FString());
	TestFalse(TEXT("Legacy imported user never acquires standalone provenance"), Candidate[2].bStandaloneTextPrompt);
	TestEqual(TEXT("Error closes final assistant"), State.AssistantMessageIndex, INDEX_NONE);
	NeoStackTranscript::FEvent Finish; Finish.Kind = EEventKind::EndAssistant; FChanges Changes; FString Error;
	TestEqual(TEXT("Repeated terminal event adds no empty assistant"), ApplyEvent(Candidate, State, MoveTemp(Finish), Limits(), Changes, Error), EApplyResult::Unchanged);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeTranscriptIdentityLimitsTest, "NeoStack.NativeChat.TranscriptFoundation.IdentityAndLimits",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeTranscriptIdentityLimitsTest::RunTest(const FString&)
{
	using namespace NeoStackTranscript;
	using namespace NeoStackReplayPresentation;
	TArray<FACPChatMessage> Messages; FReducerState State; FChanges Changes; FString Error;
	auto Value = MakeShared<FACPUserPromptPresentation, ESPMode::ThreadSafe>();
	Value->MessageId = FGuid(1, 2, 3, 4); Value->CommandId = TEXT("CaseCommand");
	Value->Timestamp = FDateTime(2026, 9, 7, 7, 8, 9, 123); Value->DisplayText = TEXT("Same question");
	FACPMessageContext Context; Context.Path = TEXT("/Game/NotRead.NotRead"); Context.DisplayName = TEXT("NotRead");
	Value->Contexts.Add(MoveTemp(Context));
	FACPUserPromptAttachment Attachment; Attachment.Id = FGuid(5, 6, 7, 8); Attachment.Kind = TEXT("ImageAsset");
	Attachment.Label = TEXT("Synthetic image"); Attachment.Reference = TEXT("C:/not-read/synthetic.png"); Value->Attachments.Add(MoveTemp(Attachment));
	FDecodedPrompt Prompt; Prompt.Origin.MessageId = Value->MessageId; Prompt.Origin.Timestamp = Value->Timestamp;
	Prompt.Origin.TimestampConvention = ETimestampConvention::UnrealLocalWallV1; Prompt.Origin.IdentitySource = EIdentitySource::CapturedPresentationV1;
	Prompt.CommandId = Value->CommandId; Prompt.DisplayText = Value->DisplayText; Prompt.Presentation = Value; Prompt.bHasNonTextContent = true;
	NeoStackTranscript::FEvent Local;
	if (!MakePromptEvent(Prompt, Journal(10), Fingerprint(10), Local, Error)) return false;
	Local.Record.Reset(); Local.User.ProviderText = TEXT("Synthetic provider expansion retained locally.");
	TestEqual(TEXT("Local accepted v1 row does not claim journal acceptance"), ApplyEvent(Messages, State, MoveTemp(Local), Limits(), Changes, Error), EApplyResult::Applied);
	TestFalse(TEXT("No journal link before echo"), Messages[0].JournalLink.IsValid());
	NeoStackTranscript::FEvent Answer;
	if (!TextEvent(TEXT("answer"), 11, Answer)) return false;
	TestEqual(TEXT("Assistant begins independently"), ApplyEvent(Messages, State, MoveTemp(Answer), Limits(), Changes, Error), EApplyResult::Applied);
	const FGuid AssistantId = Messages[1].MessageId;
	NeoStackTranscript::FEvent Echo;
	if (!MakePromptEvent(Prompt, Journal(10), Fingerprint(10), Echo, Error)) return false;
	TestEqual(TEXT("Exact late prompt echo attaches metadata only"), ApplyEvent(Messages, State, MoveTemp(Echo), Limits(), Changes, Error), EApplyResult::Applied);
	TestTrue(TEXT("Late echo leaves streaming assistant active"), State.AssistantMessageIndex == 1 && Messages[1].bIsStreaming && Messages[1].MessageId == AssistantId);
	TestTrue(TEXT("Echo retains richer local provider text and input descriptors"), !Messages[0].ProviderText.IsEmpty()
		&& Messages[0].PromptPresentation && Messages[0].PromptPresentation->Attachments.Num() == 1 && Messages[0].Contexts.Num() == 1);
	TestTrue(TEXT("Echo change is metadata only"), Changes.Count == 1 && Changes.Rows[0].bMetadataOnly);
	TestTrue(TEXT("Older captured echo keeps the later assistant record maximum"),
		State.LastAcceptedJournalSequence.IsSet() && State.LastAcceptedJournalSequence.GetValue() == 11);
	if (!MakePromptEvent(Prompt, Journal(10), Fingerprint(10), Echo, Error)) return false;
	TestEqual(TEXT("Repeated exact echo is idempotent"), ApplyEvent(Messages, State, MoveTemp(Echo), Limits(), Changes, Error), EApplyResult::Unchanged);
	if (!MakePromptEvent(Prompt, Journal(10), Fingerprint(999), Echo, Error)) return false;
	TestEqual(TEXT("Conflicting same-sequence fingerprint does not replace row"), ApplyEvent(Messages, State, MoveTemp(Echo), Limits(), Changes, Error), EApplyResult::Conflict);
	TestEqual(TEXT("Conflict leaves both original rows"), Messages.Num(), 2);
	TestTrue(TEXT("Conflict leaves original assistant active"), Messages[1].bIsStreaming);
	auto DifferentCase = MakeShared<FACPUserPromptPresentation, ESPMode::ThreadSafe>(*Value);
	DifferentCase->MessageId = FGuid(10, 20, 30, 40); DifferentCase->CommandId = TEXT("casecommand");
	FDecodedPrompt Next = Prompt; Next.Presentation = DifferentCase; Next.Origin.MessageId = DifferentCase->MessageId; Next.CommandId = DifferentCase->CommandId;
	NeoStackTranscript::FEvent NextEvent;
	if (!MakePromptEvent(Next, Journal(12), Fingerprint(12), NextEvent, Error)) return false;
	TestEqual(TEXT("Case-distinct command and new GUID are a new row despite identical text"), ApplyEvent(Messages, State, MoveTemp(NextEvent), Limits(), Changes, Error), EApplyResult::Applied);
	TestEqual(TEXT("Exact command index keeps both cases"), State.UserByCommand.Num(), 2);
	TestFalse(TEXT("Actual next user boundary finishes the earlier assistant"), Messages[1].bIsStreaming);
	FReducerState Reindexed; FIndexCursor Cursor; int32 Slices = 0;
	EIndexResult Indexed;
	do { Indexed = IndexExistingSlice(Messages, INDEX_NONE, Cursor, Reindexed, 1, Error); ++Slices; } while (Indexed == EIndexResult::Pending && Slices < 100);
	TestEqual(TEXT("One-item index slices complete"), Indexed, EIndexResult::Complete);
	TestEqual(TEXT("Reindexing retains case-sensitive command identities"), Reindexed.UserByCommand.Num(), State.UserByCommand.Num());
	TestTrue(TEXT("Linked rows restore one exact journal and their content maximum"),
		Reindexed.ExpectedJournalSession.Equals(Journal(12).SessionId, ESearchCase::CaseSensitive)
		&& Reindexed.LastAcceptedJournalSequence.IsSet() && Reindexed.LastAcceptedJournalSequence.GetValue() == 12);
	TestEqual(TEXT("Indexed logical payload accounting matches admitted rows"), Reindexed.OwnedContentBytes, State.OwnedContentBytes);
	Messages.Reset(); State = FReducerState();
	for (uint64 Sequence = 0; Sequence < 4; ++Sequence)
	{
		NeoStackTranscript::FEvent Chunk;
		if (!TextEvent(FString::ChrN(256 * 1024, TEXT('x')), Sequence, Chunk)) return false;
		if (ApplyEvent(Messages, State, MoveTemp(Chunk), Limits(), Changes, Error) != EApplyResult::Applied) return false;
	}
	const uint64 Before = State.OwnedContentBytes;
	NeoStackTranscript::FEvent Tiny;
	if (!TextEvent(TEXT("y"), 4, Tiny)) return false;
	TestEqual(TEXT("Tiny append to a megabyte source succeeds"), ApplyEvent(Messages, State, MoveTemp(Tiny), Limits(), Changes, Error), EApplyResult::Applied);
	TestTrue(TEXT("Tiny append retains existing append-delta proof"), Changes.Count == 1 && Changes.Rows[0].AppendedPart == 0 && Changes.Rows[0].PreviousCharacters == 1024 * 1024);
	TestEqual(TEXT("Tiny append accounts only the new character"), State.OwnedContentBytes - Before, static_cast<uint64>(sizeof(TCHAR)));
	FReducerLimits Full = Limits(); Full.MaxOwnedContentBytes = State.OwnedContentBytes;
	if (!TextEvent(TEXT("rejected"), 5, Tiny)) return false;
	TestEqual(TEXT("Over-budget event is refused before mutation"), ApplyEvent(Messages, State, MoveTemp(Tiny), Full, Changes, Error), EApplyResult::LimitExceeded);
	TestEqual(TEXT("Refused append leaves original length"), Messages[0].ContentBlocks[0].Text.Len(), 1024 * 1024 + 1);
	TestEqual(TEXT("Refused append emits no changes"), Changes.Count, 0);
	if (!TextEvent(TEXT("bad type"), 5, Tiny)) return false;
	Tiny.Content.Type = EACPContentBlockType::ToolCall;
	TestEqual(TEXT("Mismatched event/block type rejected"), ApplyEvent(Messages, State, MoveTemp(Tiny), Limits(), Changes, Error), EApplyResult::Invalid);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeTranscriptOwnershipTest, "NeoStack.NativeChat.TranscriptFoundation.OwnershipAndCursorSafety",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeTranscriptOwnershipTest::RunTest(const FString&)
{
	using namespace NeoStackTranscript;
	TArray<FACPChatMessage> Messages; FReducerState State; FChanges Changes; FString Error;
	NeoStackTranscript::FEvent Local;
	if (!TextEvent(TEXT("local answer"), 1, Local)) return false;
	Local.Record.Reset(); Local.Birth.IdentitySource = EIdentitySource::UnlinkedLocal;
	Local.Birth.MessageId = FGuid(91, 92, 93, 94); Local.Birth.Timestamp = FDateTime(2026, 9, 7, 1, 2, 3, 456);
	const FGuid LocalId = Local.Birth.MessageId; const FDateTime LocalTime = Local.Birth.Timestamp;
	if (!TestEqual(TEXT("Compatibility caller can create its owned local assistant"),
		ApplyEvent(Messages, State, MoveTemp(Local), Limits(), Changes, Error), EApplyResult::Applied)) return false;
	const uint64 LocalBytes = State.OwnedContentBytes;
	NeoStackTranscript::FEvent JournalChunk;
	if (!TextEvent(TEXT("would silently adopt a different birth"), 2, JournalChunk)) return false;
	TestEqual(TEXT("Journal content cannot guess a link for a local assistant"),
		ApplyEvent(Messages, State, MoveTemp(JournalChunk), Limits(), Changes, Error), EApplyResult::Conflict);
	TestTrue(TEXT("Rejected journal adoption retains original ID, time, text, and no link"), Messages.Num() == 1
		&& Messages[0].MessageId == LocalId && Messages[0].Timestamp == LocalTime && !Messages[0].JournalLink
		&& Messages[0].ContentBlocks[0].Text.Equals(TEXT("local answer"), ESearchCase::CaseSensitive));
	TestTrue(TEXT("Rejected adoption leaves active assistant and accounting intact"),
		State.AssistantMessageIndex == 0 && Messages[0].bIsStreaming && State.OwnedContentBytes == LocalBytes && Changes.Count == 0);

	NeoStackTranscript::FEvent UnsupportedCommand; UnsupportedCommand.Kind = EEventKind::UserBoundary;
	UnsupportedCommand.Birth.IdentitySource = EIdentitySource::UnlinkedLocal;
	UnsupportedCommand.Birth.MessageId = FGuid(101, 102, 103, 104);
	UnsupportedCommand.Birth.Timestamp = FDateTime(2026, 9, 7, 1, 2, 4, 456);
	UnsupportedCommand.User.DisplayText = TEXT("command without an owned row field");
	UnsupportedCommand.User.CommandId = TEXT("unsupported-local-command");
	TestEqual(TEXT("Unlinked command without captured presentation is refused"),
		ApplyEvent(Messages, State, MoveTemp(UnsupportedCommand), Limits(), Changes, Error), EApplyResult::Invalid);
	TestTrue(TEXT("Rejected command does not finish the assistant or leave an orphan index"), Messages.Num() == 1
		&& State.AssistantMessageIndex == 0 && Messages[0].bIsStreaming && State.UserByCommand.IsEmpty()
		&& State.OwnedContentBytes == LocalBytes && Changes.Count == 0);

	NeoStackTranscript::FEvent Finish; Finish.Kind = EEventKind::EndAssistant;
	if (ApplyEvent(Messages, State, MoveTemp(Finish), Limits(), Changes, Error) != EApplyResult::Applied) return false;
	if (!TextEvent(TEXT("journal answer"), 3, JournalChunk)) return false;
	if (!TestEqual(TEXT("A separate journal assistant retains its own birth"),
		ApplyEvent(Messages, State, MoveTemp(JournalChunk), Limits(), Changes, Error), EApplyResult::Applied)) return false;
	const uint64 JournalBytes = State.OwnedContentBytes;
	const auto OriginalLink = Messages[1].JournalLink;
	if (!TextEvent(TEXT("untracked extra content"), 4, Local)) return false;
	Local.Record.Reset(); Local.Birth.IdentitySource = EIdentitySource::UnlinkedLocal;
	TestEqual(TEXT("Untracked local content cannot extend a journal-linked assistant"),
		ApplyEvent(Messages, State, MoveTemp(Local), Limits(), Changes, Error), EApplyResult::Conflict);
	TestTrue(TEXT("Rejected local append keeps journal watermark and content unchanged"), Messages[1].JournalLink == OriginalLink
		&& Messages[1].ContentBlocks[0].Text.Equals(TEXT("journal answer"), ESearchCase::CaseSensitive)
		&& State.OwnedContentBytes == JournalBytes && Changes.Count == 0);

	// A storage adapter must validate linkage before publishing. Even if handed
	// an inconsistent owned fixture, reduction refuses to reinforce it.
	auto Inconsistent = MakeShared<FMessageJournalLink, ESPMode::ThreadSafe>(*OriginalLink);
	Inconsistent->Birth.MessageId = FGuid(201, 202, 203, 204); Messages[1].JournalLink = Inconsistent;
	if (!TextEvent(TEXT("new journal content"), 4, JournalChunk)) return false;
	TestEqual(TEXT("Conflicting saved birth fails before append"),
		ApplyEvent(Messages, State, MoveTemp(JournalChunk), Limits(), Changes, Error), EApplyResult::Conflict);
	TestTrue(TEXT("Saved-birth conflict leaves content and accounting unchanged"),
		Messages[1].ContentBlocks[0].Text.Equals(TEXT("journal answer"), ESearchCase::CaseSensitive)
		&& State.OwnedContentBytes == JournalBytes && Changes.Count == 0);
	Messages[1].JournalLink = OriginalLink;

	for (const FIndexCursor Bad : {FIndexCursor{0, -1}, FIndexCursor{0, 3}, FIndexCursor{Messages.Num(), 1}})
	{
		FIndexCursor Cursor = Bad; FReducerState Indexed;
		TestEqual(TEXT("Invalid cursor is refused before block access"),
			IndexExistingSlice(Messages, 1, Cursor, Indexed, 1, Error), EIndexResult::Invalid);
		TestTrue(TEXT("Rejected cursor leaves index and accounting empty"), Indexed.MessageById.IsEmpty()
			&& Indexed.CurrentToolBlocks.IsEmpty() && Indexed.OwnedContentBytes == 0
			&& Cursor.Message == Bad.Message && Cursor.Block == Bad.Block);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeTranscriptJournalAdmissionTest, "NeoStack.NativeChat.TranscriptFoundation.JournalAdmissionAndCoverage",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeTranscriptJournalAdmissionTest::RunTest(const FString&)
{
	using namespace NeoStackTranscript;
	TArray<FACPChatMessage> Messages; FReducerState State; FChanges Changes; FString Error;
	NeoStackTranscript::FEvent Event;
	FParsedTranscriptUpdate Parsed;
	Parsed.Update.UpdateType = EACPUpdateType::ToolCall; Parsed.Update.ToolCallId = TEXT("owned-tool"); Parsed.Update.ToolName = TEXT("Read");
	if (!MakeJournalEvent(MoveTemp(Parsed), Journal(20), Fingerprint(20), Event, Error)
		|| ApplyEvent(Messages, State, MoveTemp(Event), Limits(), Changes, Error) != EApplyResult::Applied) return false;
	const TArray<FACPChatMessage> Before = Messages; const FReducerState BeforeState = State;
	auto Refused = [&](NeoStackTranscript::FEvent&& Rejected, EApplyResult Expected, const TCHAR* Label)
	{
		TestEqual(Label, ApplyEvent(Messages, State, MoveTemp(Rejected), Limits(), Changes, Error), Expected);
		TestTrue(TEXT("Refusal preserves all rows, linkage, streaming flags, indexes, journal guard and accounting"), SameReducer(Before, BeforeState, Messages, State));
		TestEqual(TEXT("Refusal emits no changes"), Changes.Count, 0);
	};
	auto Terminal = [](uint64 Sequence)
	{
		NeoStackTranscript::FEvent Result; Result.Kind = EEventKind::EndAssistant;
		const auto Origin = Journal(Sequence);
		Result.Record = FRecordOrigin{Origin.SessionId, Origin.Sequence, Origin.UnixMilliseconds};
		Result.RecordFingerprint = Fingerprint(Sequence);
		return Result;
	};
	Event = Terminal(21); Event.Record->SessionId = TEXT("Synthetic-transcript-foundation");
	Refused(MoveTemp(Event), EApplyResult::Conflict, TEXT("Case-distinct terminal session cannot finalize current assistant"));
	for (const uint64 Sequence : {19ULL, 20ULL})
		Refused(Terminal(Sequence), EApplyResult::Conflict, TEXT("Stale supplied terminal is refused before finalization"));
	Event = Terminal(21); Event.RecordFingerprint.bPresent = false;
	Refused(MoveTemp(Event), EApplyResult::Invalid, TEXT("Supplied terminal requires validated fingerprint"));
	Event = Terminal(21); Event.Record->UnixMilliseconds = MAX_uint64;
	Refused(MoveTemp(Event), EApplyResult::Invalid, TEXT("Supplied terminal rejects invalid time before arithmetic"));
	Refused(Terminal(MAX_uint64), EApplyResult::Invalid, TEXT("Supplied terminal rejects sequence outside the journal integer range"));
	for (const bool WrongSession : {false, true})
	{
		Parsed = FParsedTranscriptUpdate(); Parsed.Update.UpdateType = EACPUpdateType::UserMessageChunk; Parsed.Update.TextChunk = TEXT("next prompt");
		auto Origin = Journal(WrongSession ? 21 : 19);
		if (WrongSession) Origin.SessionId = TEXT("another-journal");
		if (!MakeJournalEvent(MoveTemp(Parsed), Origin, Fingerprint(Origin.Sequence), Event, Error)) return false;
		Refused(MoveTemp(Event), EApplyResult::Conflict, WrongSession ? TEXT("User boundary from another journal cannot finish current answer") : TEXT("Stale new user boundary cannot finish current answer"));
	}
	TestEqual(TEXT("New supplied terminal in the same journal finalizes the assistant"),
		ApplyEvent(Messages, State, Terminal(21), Limits(), Changes, Error), EApplyResult::Applied);
	TestTrue(TEXT("Terminal advances transient guard without changing content linkage"), !Messages[0].bIsStreaming
		&& State.AssistantMessageIndex == INDEX_NONE && State.LastAcceptedJournalSequence.GetValue() == 21
		&& Messages[0].JournalLink == Before[0].JournalLink && Messages[0].JournalLink->LastContentSequence == 20);
	const TArray<FACPChatMessage> Finished = Messages; const FReducerState FinishedState = State;
	if (!TextEvent(TEXT("stale after terminal"), 21, Event)) return false;
	TestEqual(TEXT("Terminal maximum prevents reopening from a stale content record"),
		ApplyEvent(Messages, State, MoveTemp(Event), Limits(), Changes, Error), EApplyResult::Conflict);
	TestTrue(TEXT("Rejected reopen leaves finished transcript unchanged"), SameReducer(Finished, FinishedState, Messages, State));
	Event = Terminal(22); Event.Record->SessionId = TEXT("another-journal");
	TestEqual(TEXT("Wrong-session terminal is refused even with no current assistant"),
		ApplyEvent(Messages, State, MoveTemp(Event), Limits(), Changes, Error), EApplyResult::Conflict);
	TestTrue(TEXT("No-current refusal preserves journal guard"), SameReducer(Finished, FinishedState, Messages, State));
	Parsed = FParsedTranscriptUpdate(); Parsed.Update.UpdateType = EACPUpdateType::AgentMessageChunk; Parsed.Update.TextChunk = TEXT("wrong-session reopen");
	auto WrongReopen = Journal(22); WrongReopen.SessionId = TEXT("another-journal");
	if (!MakeJournalEvent(MoveTemp(Parsed), WrongReopen, Fingerprint(22), Event, Error)) return false;
	TestEqual(TEXT("First assistant after finalization cannot switch journals"), ApplyEvent(Messages, State, MoveTemp(Event), Limits(), Changes, Error), EApplyResult::Conflict);
	TestTrue(TEXT("Wrong-session first assistant leaves finished transcript unchanged"), SameReducer(Finished, FinishedState, Messages, State));
	NeoStackTranscript::FEvent Compatibility; Compatibility.Kind = EEventKind::EndAssistant;
	TestEqual(TEXT("Recordless repeated terminal retains explicit compatibility path"),
		ApplyEvent(Messages, State, MoveTemp(Compatibility), Limits(), Changes, Error), EApplyResult::Unchanged);
	TestTrue(TEXT("Compatibility finalization does not claim another journal record"), SameReducer(Finished, FinishedState, Messages, State));
	FReducerState Indexed; FIndexCursor Cursor;
	TestEqual(TEXT("Linked content can be reindexed"), IndexExistingSlice(Messages, INDEX_NONE, Cursor, Indexed, 10, Error), EIndexResult::Complete);
	TestTrue(TEXT("Reindex guard derives content only, never invents terminal coverage"), Indexed.LastAcceptedJournalSequence.IsSet()
		&& Indexed.LastAcceptedJournalSequence.GetValue() == 20 && Indexed.ExpectedJournalSession.Equals(Journal(20).SessionId, ESearchCase::CaseSensitive));
	TestEqual(TEXT("New supplied terminal with no active assistant is row-idempotent"),
		ApplyEvent(Messages, State, Terminal(22), Limits(), Changes, Error), EApplyResult::Unchanged);
	TestTrue(TEXT("Row-idempotent terminal retains transient ordering without creating content"), Messages.Num() == 1
		&& State.LastAcceptedJournalSequence.GetValue() == 22 && Messages[0].JournalLink->LastContentSequence == 20 && Changes.Count == 0);
	if (!TextEvent(TEXT("next answer"), 23, Event)) return false;
	TestEqual(TEXT("Later content after validated terminal starts a separate assistant"),
		ApplyEvent(Messages, State, MoveTemp(Event), Limits(), Changes, Error), EApplyResult::Applied);
	TestEqual(TEXT("Later content preserves finalized prior assistant"), State.AssistantMessageIndex, 1);
	// The index guard must also be restored/rejected from real linked row data,
	// independently of assigning expected-session fields inside a test.
	TArray<FACPChatMessage> OtherMessages; FReducerState OtherState;
	Parsed = FParsedTranscriptUpdate(); Parsed.Update.UpdateType = EACPUpdateType::AgentMessageChunk; Parsed.Update.TextChunk = TEXT("other session");
	auto OtherJournal = Journal(30); OtherJournal.SessionId = TEXT("another-journal");
	if (!MakeJournalEvent(MoveTemp(Parsed), OtherJournal, Fingerprint(30), Event, Error)
		|| ApplyEvent(OtherMessages, OtherState, MoveTemp(Event), Limits(), Changes, Error) != EApplyResult::Applied) return false;
	TArray<FACPChatMessage> Mixed = Messages; Mixed.Add(OtherMessages[0]);
	Indexed = FReducerState(); Cursor = FIndexCursor();
	TestEqual(TEXT("Indexing rejects linked rows from different journals"), IndexExistingSlice(Mixed, INDEX_NONE, Cursor, Indexed, 100, Error), EIndexResult::Conflict);
	TArray<FACPChatMessage> OversizedSequence = Messages;
	auto InvalidLink = MakeShared<FMessageJournalLink, ESPMode::ThreadSafe>(*OversizedSequence[0].JournalLink);
	InvalidLink->LastContentSequence = NeoStackReplayPresentation::MaxExactInteger + 1;
	OversizedSequence[0].JournalLink = MoveTemp(InvalidLink);
	Indexed = FReducerState(); Cursor = FIndexCursor();
	TestEqual(TEXT("Indexing rejects a linked content maximum outside journal range"), IndexExistingSlice(OversizedSequence, INDEX_NONE, Cursor, Indexed, 100, Error), EIndexResult::Invalid);
	TestTrue(TEXT("Invalid first link cannot establish journal admission"), Indexed.MessageById.IsEmpty()
		&& Indexed.ExpectedJournalSession.IsEmpty() && !Indexed.LastAcceptedJournalSequence.IsSet());
	// Parser retains explicit omission provenance; the event adapter refuses to
	// lose it even though the existing canonical update has a recognized type.
	for (const TCHAR* Json : {
		TEXT(R"JSON({"sessionUpdate":"user_message_chunk","content":{"type":"image","data":"U3ludGhldGlj","mimeType":"image/png"}})JSON"),
		TEXT(R"JSON({"sessionUpdate":"tool_call_update","toolCallId":"x","content":[{"type":"content","content":{"type":"future_content"}}]})JSON"),
		TEXT(R"JSON({"sessionUpdate":"tool_call","toolCallId":"x","content":[{"type":"text","text":"initial output"},{"type":"image","data":"U3ludGhldGlj","mimeType":"image/png"}]})JSON")})
	{
		TestEqual(TEXT("Partial recognized envelope stays distinguishable at parser boundary"), ParseTranscriptUpdate(ReadFixture(Json), Parsed, Error), ETranscriptParseResult::Transcript);
		if (!TestTrue(TEXT("Parser marks the representation gap"), Parsed.bHasUnrepresentedContent)) return false;
		const bool MediaBoundary = Parsed.bHasNonTextUserContent;
		const FString OriginalUpdate = ReflectedUpdate(Parsed.Update);
		Event.Kind = EEventKind::Text; Event.Content.Text = TEXT("previous output must clear");
		TestFalse(TEXT("Event adapter refuses partial content instead of claiming complete representation"),
			MakeJournalEvent(MoveTemp(Parsed), Journal(40), Fingerprint(40), Event, Error));
		TestTrue(TEXT("Refusal retains parser content and provenance for recovery owner"), Parsed.bHasUnrepresentedContent
			&& Parsed.bHasNonTextUserContent == MediaBoundary && ReflectedUpdate(Parsed.Update).Equals(OriginalUpdate, ESearchCase::CaseSensitive));
		TestTrue(TEXT("Refused adapter output carries no usable journal or content"), !Event.Record.IsSet() && !Event.Birth.MessageId.IsValid() && Event.Content.Text.IsEmpty() && !Error.IsEmpty());
		const auto RowsBeforeRejectedOutput = Messages; const FReducerState StateBeforeRejectedOutput = State;
		TestEqual(TEXT("Failed adapter output cannot finalize an assistant even if passed to the reducer"),
			ApplyEvent(Messages, State, MoveTemp(Event), Limits(), Changes, Error), EApplyResult::Invalid);
		TestTrue(TEXT("Rejected adapter output leaves active rows and guard unchanged"), SameReducer(RowsBeforeRejectedOutput, StateBeforeRejectedOutput, Messages, State) && Changes.Count == 0);
	}
	TestEqual(TEXT("Malformed initial tool content is rejected before field access"), ParseTranscriptUpdate(ReadFixture(
		TEXT(R"JSON({"sessionUpdate":"tool_call","toolCallId":"x","content":[true]})JSON")), Parsed, Error), ETranscriptParseResult::Invalid);
	TestEqual(TEXT("Empty initial tool content has no omitted payload"), ParseTranscriptUpdate(ReadFixture(
		TEXT(R"JSON({"sessionUpdate":"tool_call","toolCallId":"x","content":[]})JSON")), Parsed, Error), ETranscriptParseResult::Transcript);
	TestFalse(TEXT("Empty initial content remains representable"), Parsed.bHasUnrepresentedContent);
	TestTrue(TEXT("Fully represented initial tool still converts"), MakeJournalEvent(MoveTemp(Parsed), Journal(41), Fingerprint(41), Event, Error));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeTranscriptCodexRawOutputTest, "NeoStack.NativeChat.TranscriptFoundation.CodexRawOutput",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeTranscriptCodexRawOutputTest::RunTest(const FString&)
{
	using namespace NeoStackTranscript;
	FParsedTranscriptUpdate Parsed; FString Error;
	const auto Input = ReadFixture(TEXT(R"JSON({"sessionUpdate":"tool_call_update","toolCallId":"owned","status":"completed","rawOutput":{"result":{"content":[{"type":"text","text":"[return] {\"help_available\":true}"}],"structuredContent":null},"error":null}})JSON"));
	TestEqual(TEXT("Actual Codex MCP rawOutput recognized"), ParseTranscriptUpdate(Input, Parsed, Error), ETranscriptParseResult::Transcript);
	TestEqual(TEXT("Actual output survives for native tool row"), Parsed.Update.ToolResult, FString(TEXT("[return] {\"help_available\":true}")));
	TestTrue(TEXT("Success remains successful"), Parsed.Update.bToolSuccess);
	FACPSessionUpdate Live;
	TestTrue(TEXT("Actual live processor emits Codex rawOutput to its sink"), OldParse(Input, Live));
	TestEqual(TEXT("Live sink receives the complete actual output"), Live.ToolResult, Parsed.Update.ToolResult);
	TestEqual(TEXT("Live sink keeps exact tool identity"), Live.ToolCallId, FString(TEXT("owned")));
	TestTrue(TEXT("Live sink preserves success"), Live.bToolSuccess);

	TestFalse(TEXT("Parser does not mutate original journal envelope"), Input->HasField(TEXT("content")));
	Input->SetStringField(TEXT("result"), TEXT("legacy wins"));
	ParseTranscriptUpdate(Input, Parsed, Error);
	TestEqual(TEXT("Legacy result precedence"), Parsed.Update.ToolResult, FString(TEXT("legacy wins")));
	Input->SetArrayField(TEXT("content"), {});
	ParseTranscriptUpdate(Input, Parsed, Error);
	TestTrue(TEXT("Explicit empty content retains precedence"), Parsed.Update.ToolResult.IsEmpty());
	const auto Failed = ReadFixture(TEXT(R"JSON({"sessionUpdate":"tool_call_update","toolCallId":"owned","status":"completed","rawOutput":{"result":{"isError":true,"content":[{"type":"text","text":"failed"}]},"error":null}})JSON"));
	ParseTranscriptUpdate(Failed, Parsed, Error);
	TestFalse(TEXT("MCP isError cannot become successful completed output"), Parsed.Update.bToolSuccess);
	TestTrue(TEXT("Failed MCP output still reaches live sink"), OldParse(Failed, Live));
	TestFalse(TEXT("Live sink preserves MCP failure"), Live.bToolSuccess);
	AddExpectedError(TEXT("ACPClient: Ignored invalid tool update: The transcript update has invalid fields or exceeds its read limits."), EAutomationExpectedErrorFlags::Contains, 1);
	TestFalse(TEXT("Malformed raw content never reaches live sink"), OldParse(ReadFixture(TEXT(R"JSON({"sessionUpdate":"tool_call_update","toolCallId":"owned","rawOutput":{"result":{"content":[true]}}})JSON")), Live));

	TestEqual(TEXT("Malformed raw content uses existing validators"), ParseTranscriptUpdate(ReadFixture(TEXT(R"JSON({"sessionUpdate":"tool_call_update","toolCallId":"owned","rawOutput":{"result":{"content":[true]}}})JSON")), Parsed, Error), ETranscriptParseResult::Invalid);
	const auto Deep = MakeShared<FJsonObject>(); auto Tail = Deep;
	for (int32 Index = 0; Index < 128; ++Index) { const auto Next = MakeShared<FJsonObject>(); Tail->SetObjectField(TEXT("nested"), Next); Tail = Next; }
	Failed->SetObjectField(TEXT("ignoredExtra"), Deep);
	TestEqual(TEXT("Whole envelope bounds still apply before rawOutput normalization"), ParseTranscriptUpdate(Failed, Parsed, Error), ETranscriptParseResult::Invalid);
	return true;
}
#endif
