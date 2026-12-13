// Copyright 2026 Betide Studio. All Rights Reserved.
#if WITH_DEV_AUTOMATION_TESTS
#include "AgentRuntime/PromptPresentation.h"
#include "AgentRuntime/AgentRuntimeService.h"
#include "AgentRuntime/RuntimeHostClient.h"
#include "AgentRuntime/RuntimeHostSessionBridge.h"
#include "ACPRequests.h"
#include "ACPSessionManager.h"
#include "Chat/ChatStore.h"
#include "Async/TaskGraphInterfaces.h"
#include "HAL/FileManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "Serialization/JsonSerializer.h"
#include "SQLiteDatabase.h"
#include "SQLitePreparedStatement.h"

namespace
{
FACPAgentPrompt FixturePrompt()
{
	FACPAgentPrompt Prompt;
	Prompt.Text = TEXT("Synthetic provider context\nDescribe @Fixture with e\u0301 and \U0001f680.");
	FACPContextAttachment Image;
	Image.AttachmentId = FGuid(0x12345678, 0x12341234, 0x12341234, 0x12345678);
	Image.Type = EACPAttachmentType::ImageAsset;
	Image.ImageAttachment.DisplayName = TEXT("Synthetic image");
	Image.ImageAttachment.Path = TEXT("C:/fixture/not-read/image.png");
	Image.ImageAttachment.ImageBase64 = TEXT("synthetic-provider-bytes-never-in-presentation");
	Image.ImageAttachment.MimeType = TEXT("image/png");
	Image.ImageAttachment.Width = 128;
	Image.ImageAttachment.Height = 64;
	Prompt.Attachments.Add(MoveTemp(Image));
	return Prompt;
}
TArray<FACPMessageContext> FixtureContexts()
{
	FACPMessageContext Context;
	Context.Path = TEXT("/Game/Fixture/Referenced.Referenced");
	Context.DisplayName = TEXT("Fixture");
	Context.Type = EACPContextType::Blueprint;
	Context.Status = EACPContextStatus::Truncated;
	Context.LineCount = 17;
	Context.bTruncated = true;
	Context.ErrorMessage = TEXT("Synthetic bounded context");
	return {Context};
}
FACPUserPromptPresentationPtr FixturePresentation()
{
	FString Error;
	const auto Captured = NeoStackPromptPresentation::Capture(FixturePrompt(), TEXT("Describe @Fixture with e\u0301 and \U0001f680."), FixtureContexts(), false, Error);
	if (!Captured) return nullptr;
	auto Value = MakeShared<FACPUserPromptPresentation, ESPMode::ThreadSafe>(*Captured);
	Value->MessageId = FGuid(0xabcdef12, 0x34564321, 0xabcdefff, 0x12345678);
	Value->CommandId = TEXT("prompt-synthetic-presentation-v1");
	Value->Timestamp = FDateTime(2026, 9, 7, 10, 11, 12, 345);
	return Value;
}
FString JsonObjectText(const TSharedPtr<FJsonObject>& Object)
{
	FString Text;
	FJsonSerializer::Serialize(Object.ToSharedRef(), TJsonWriterFactory<>::Create(&Text));
	return Text;
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativePromptPresentationCodecTest, "NeoStack.NativeChat.PromptPresentation.Codec",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativePromptPresentationCodecTest::RunTest(const FString&)
{
	using namespace NeoStackPromptPresentation;
	const auto Value = FixturePresentation();
	if (!TestTrue(TEXT("Capture synthetic text, mention and image descriptors"), Value.IsValid())) return false;
	FString Json, Error;
	if (!TestTrue(TEXT("Actual native writer accepts the bounded fixture"), Serialize(*Value, Json, Error))) return false;
	TestFalse(TEXT("Display metadata never contains provider context"), Json.Contains(TEXT("Synthetic provider context")));
	TestFalse(TEXT("Display metadata never contains image payload"), Json.Contains(TEXT("synthetic-provider-bytes")));
	TestTrue(TEXT("Local wall timestamp keeps exact milliseconds and explicit convention"),
		Json.Contains(TEXT("2026-09-07T10:11:12.345Z")) && Json.Contains(TEXT("unreal-local-wall-v1")));
	FACPUserPromptPresentationPtr Parsed;
	if (!TestTrue(TEXT("Actual native reader accepts native writer output"), ParseJson(Json, Value->CommandId, Parsed, Error))) return false;
	TestEqual(TEXT("Identity round trips"), Parsed->MessageId, Value->MessageId);
	TestEqual(TEXT("Exact timestamp ticks round trip"), Parsed->Timestamp.GetTicks(), Value->Timestamp.GetTicks());
	TestTrue(TEXT("Context details round trip without provider expansion"), ContextsEqual(Parsed->Contexts, Value->Contexts));
	TestEqual(TEXT("Attachment reference is descriptive and preserved"), Parsed->Attachments[0].Reference.GetValue(), TEXT("C:/fixture/not-read/image.png"));
	TestFalse(TEXT("Mention or attachment submission cannot claim standalone provenance"), Parsed->bStandaloneTextPrompt);
	TestFalse(TEXT("Different outer command ID rejects presentation"), ParseJson(Json, TEXT("other-command"), Parsed, Error));
	TestFalse(TEXT("Failed parse clears previous output"), Parsed.IsValid());
	const auto Reject = [&](const TCHAR* Label, TFunctionRef<void(FJsonObject&)> Change)
	{
		TSharedPtr<FJsonObject> Object;
		if (!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Json), Object)) return false;
		Change(*Object);
		return TestFalse(Label, Parse(Object, Value->CommandId, Parsed, Error));
	};
	Reject(TEXT("Unknown field rejected"), [](FJsonObject& O) { O.SetStringField(TEXT("providerText"), TEXT("not allowed")); });
	Reject(TEXT("Numeric string version rejected"), [](FJsonObject& O) { O.SetStringField(TEXT("version"), TEXT("1")); });
	Reject(TEXT("Boolean version rejected"), [](FJsonObject& O) { O.SetBoolField(TEXT("version"), true); });
	Reject(TEXT("Nonboolean provenance rejected"), [](FJsonObject& O) { O.SetNumberField(TEXT("standaloneTextPrompt"), 1); });
	Reject(TEXT("Standalone cannot conceal attachments and mentions"), [](FJsonObject& O) { O.SetBoolField(TEXT("standaloneTextPrompt"), true); });
	Reject(TEXT("Nil message identity rejected"), [](FJsonObject& O) { O.SetStringField(TEXT("messageId"), TEXT("00000000-0000-0000-0000-000000000000")); });
	Reject(TEXT("Invalid date rejected"), [](FJsonObject& O) { O.SetStringField(TEXT("timestamp"), TEXT("2026-02-30T10:11:12.345Z")); });
	Reject(TEXT("Unsupported clock convention rejected"), [](FJsonObject& O) { O.SetStringField(TEXT("timestampConvention"), TEXT("utc")); });
	Reject(TEXT("Display field limit enforced"), [](FJsonObject& O) { O.SetStringField(TEXT("displayText"), FString::ChrN(MaxDisplayCharacters + 1, TEXT('x'))); });
	Reject(TEXT("Optional descriptor null is not an absent field"), [](FJsonObject& O)
	{
		O.GetArrayField(TEXT("attachments"))[0]->AsObject()->SetField(TEXT("reference"), MakeShared<FJsonValueNull>());
	});
	Reject(TEXT("Context integer cannot be boolean"), [](FJsonObject& O)
	{
		O.GetArrayField(TEXT("contexts"))[0]->AsObject()->SetBoolField(TEXT("lineCount"), true);
	});
	Reject(TEXT("Unsupported context type rejected"), [](FJsonObject& O)
	{
		O.GetArrayField(TEXT("contexts"))[0]->AsObject()->SetStringField(TEXT("type"), TEXT("blueprint"));
	});
	Reject(TEXT("Too many context entries rejected before walking"), [](FJsonObject& O)
	{
		TArray<TSharedPtr<FJsonValue>> Rows;
		for (int32 Index = 0; Index <= MaxContexts; ++Index) Rows.Add(MakeShared<FJsonValueNull>());
		O.SetArrayField(TEXT("contexts"), Rows);
	});
	FACPUserPromptPresentation Oversized = *Value;
	Oversized.DisplayText = FString::ChrN(MaxDisplayCharacters, TEXT('\x01'));
	TestFalse(TEXT("Escaping overhead respects aggregate 256 KiB rather than only character count"), Serialize(Oversized, Json, Error));
	TestTrue(TEXT("Failed serialization does not return partial metadata"), Json.IsEmpty());
	FACPAgentPrompt Plain; Plain.Text = TEXT("Standalone synthetic prompt");
	const auto PlainValue = Capture(Plain, Plain.Text, {}, true, Error);
	if (TestTrue(TEXT("Plain capture succeeds"), PlainValue.IsValid()))
	{
		TestTrue(TEXT("Observed plain text is standalone"), PlainValue->bStandaloneTextPrompt);
		TestEqual(TEXT("Capture quantizes once to ISO millisecond precision"), PlainValue->Timestamp.GetTicks() % 10000, int64(0));
	}
	FString InvalidUnicode; InvalidUnicode.AppendChar(static_cast<TCHAR>(0xd800));
	TestFalse(TEXT("Unpaired surrogate rejected before provider dispatch or UTF8 replacement"), Capture(Plain, InvalidUnicode, {}, false, Error).IsValid());
	// FString::AppendChar deliberately ignores NUL. Place one inside an existing
	// allocation so this fixture exercises an actual embedded NUL, including its suffix.
	FString EmbeddedNull(TEXT("axb")); EmbeddedNull[1] = TCHAR(0);
	TestTrue(TEXT("NUL fixture retains three units and its trailing suffix"), EmbeddedNull.Len() == 3 && EmbeddedNull[1] == 0 && EmbeddedNull[2] == TEXT('b'));
	TestFalse(TEXT("Embedded NUL rejected"), Capture(Plain, EmbeddedNull, {}, false, Error).IsValid());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativePromptPresentationStoreTest, "NeoStack.NativeChat.PromptPresentation.CanonicalStore",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativePromptPresentationStoreTest::RunTest(const FString&)
{
	using namespace NeoStackPromptPresentation;
	const auto Presentation = FixturePresentation();
	if (!TestTrue(TEXT("Synthetic fixture is valid"), Presentation.IsValid())) return false;
	FACPSessionManager Manager;
	const FString Id = TEXT("isolated-presentation-store");
	FACPActiveSession Session;
	Session.Metadata.SessionId = Id;
	Session.bIsLoadingHistory = true; // Never access the production chat DB.
	Manager.ActiveSessions.Add(Id, MoveTemp(Session));
	FACPUserPromptPresentationPtr Notified;
	Manager.OnSessionMessageAdded.AddLambda([&](const FString&, const FACPChatMessage& Message) { Notified = Message.PromptPresentation; });
	ON_SCOPE_EXIT { FTaskGraphInterface::Get().ProcessThreadUntilIdle(ENamedThreads::GameThread); };
	Manager.AddUserMessage(Id, Presentation->DisplayText, Presentation->Contexts, FixturePrompt().Text, false, Presentation);
	TArray<FACPChatMessage> Messages;
	Manager.GetSessionMessageRange(Id, 0, 10, Messages);
	if (!TestEqual(TEXT("Actual canonical insertion accepts one row"), Messages.Num(), 1)) return false;
	TestTrue(TEXT("Accepted row shares the immutable admitted metadata"), Messages[0].PromptPresentation == Presentation);
	TestTrue(TEXT("Canonical display, identity, exact ticks and provenance match admission"), MatchesMessage(*Presentation, Messages[0]));
	FTaskGraphInterface::Get().ProcessThreadUntilIdle(ENamedThreads::GameThread);
	TestTrue(TEXT("Deferred legacy notification retains the same presentation lifetime"), Notified == Presentation);

	const FString Directory = FPaths::ProjectSavedDir() / TEXT("NativePromptPresentationTests") / FGuid::NewGuid().ToString(EGuidFormats::Digits);
	if (!TestTrue(TEXT("Create owned isolated storage directory"), IFileManager::Get().MakeDirectory(*Directory, true))) return false;
	FNeoStackChatStore Store;
	ON_SCOPE_EXIT { Store.Shutdown(); IFileManager::Get().DeleteDirectory(*Directory, false, true); };
	Store.Database = MakeUnique<FSQLiteDatabase>();
	if (!TestTrue(TEXT("Open isolated SQLite file"), Store.Database->Open(*(Directory / TEXT("history.sqlite"))))) return false;
	Store.bInitialized = true;
	if (!TestTrue(TEXT("Create actual production schema"), Store.CreateSchema())) return false;
	FACPSessionMetadata Metadata; Metadata.SessionId = Id; Metadata.Title = TEXT("Synthetic presentation");
	if (!TestTrue(TEXT("Save isolated metadata"), Store.UpsertSession(Metadata))) return false;
	if (!TestTrue(TEXT("Actual SQLite writer persists presentation beside unchanged provider text"), Store.SaveMessage(Id, 0, Messages[0]))) return false;
	TArray<FACPChatMessage> Loaded;
	if (!TestTrue(TEXT("Actual SQLite reader accepts presentation"), Store.LoadMessages(Id, Loaded))
		|| !TestEqual(TEXT("Read exact stored row count"), Loaded.Num(), 1)) return false;
	TestTrue(TEXT("Stored presentation preserves all canonical row constraints"), Loaded[0].PromptPresentation && MatchesMessage(*Loaded[0].PromptPresentation, Loaded[0]));
	TestEqual(TEXT("Stored provider expansion remains unchanged"), Loaded[0].ProviderText, FixturePrompt().Text);
	FString BeforeJson, AfterJson, Error;
	Serialize(*Presentation, BeforeJson, Error);
	if (Loaded[0].PromptPresentation) Serialize(*Loaded[0].PromptPresentation, AfterJson, Error);
	TestTrue(TEXT("Every descriptor and field survives actual storage round trip exactly"), BeforeJson.Equals(AfterJson, ESearchCase::CaseSensitive));
	FACPChatMessage Inconsistent = Messages[0]; Inconsistent.ContentBlocks[0].Text = TEXT("different display");
	TestFalse(TEXT("Checked writer refuses mismatched metadata before SQL replacement"), Store.SaveMessageInternal(Id, 0, Inconsistent));
	Loaded.Reset(); Store.LoadMessages(Id, Loaded);
	TestTrue(TEXT("Rejected replacement preserves prior row"), Loaded.Num() == 1 && Loaded[0].ContentBlocks[0].Text.Equals(Presentation->DisplayText, ESearchCase::CaseSensitive));
	FString RowJson = FNeoStackChatStore::MessageToJson(Id, Messages[0]);
	TSharedPtr<FJsonObject> RowObject;
	FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(RowJson), RowObject);
	FACPChatMessage Legacy;
	RowObject->RemoveField(TEXT("presentation"));
	TestTrue(TEXT("Legacy rows without presentation remain readable"), FNeoStackChatStore::ParseMessageObject(Id, RowObject, Legacy));
	TestFalse(TEXT("Legacy rows do not fabricate missing metadata"), Legacy.PromptPresentation.IsValid());
	RowObject->SetField(TEXT("presentation"), MakeShared<FJsonValueNull>());
	TestFalse(TEXT("Malformed supplied metadata is rejected rather than erased"), FNeoStackChatStore::ParseMessageObject(Id, RowObject, Legacy));
	TArray<FACPChatMessage> BlobMessages = Messages;
	TestFalse(TEXT("Legacy array also rejects a malformed second row without prefix success"),
		FNeoStackChatStore::JsonToMessages(TEXT("[") + RowJson + TEXT(",") + JsonObjectText(RowObject) + TEXT("]"), BlobMessages));
	TestTrue(TEXT("Legacy malformed metadata clears prior/partial output"), BlobMessages.IsEmpty());
	TestFalse(TEXT("Legacy nonobject entry cannot be silently skipped"),
		FNeoStackChatStore::JsonToMessages(TEXT("[") + RowJson + TEXT(",null]"), BlobMessages));
	TestTrue(TEXT("Legacy invalid entry clears the valid prefix"), BlobMessages.IsEmpty());
	{
		auto Insert = Store.Database->PrepareStatement(TEXT("INSERT INTO chat_messages_v2 (session_id,message_index,message_json,updated_at) VALUES (?1,1,?2,?3);"));
		if (!TestTrue(TEXT("Prepare synthetic corrupt row beside valid stored prompt"), Insert.IsValid())) return false;
		Insert.SetBindingValueByIndex(1, Id);
		Insert.SetBindingValueByIndex(2, JsonObjectText(RowObject));
		Insert.SetBindingValueByIndex(3, TEXT("2026-09-07T10:11:12.345Z"));
		if (!TestTrue(TEXT("Insert isolated malformed presentation fixture"), Insert.Execute())) return false;
	}
	Loaded.Reset();
	TestFalse(TEXT("Full history fails rather than silently omitting malformed presentation"), Store.LoadMessages(Id, Loaded));
	TestTrue(TEXT("A failed full read does not publish a misleading valid prefix"), Loaded.IsEmpty());
	int32 RemainingRows = 0;
	{
		auto Count = Store.Database->PrepareStatement(TEXT("SELECT COUNT(*) FROM chat_messages_v2 WHERE session_id=?1;"));
		Count.SetBindingValueByIndex(1, Id);
		Count.Execute([&](const FSQLitePreparedStatement& Row) { Row.GetColumnValueByIndex(0, RemainingRows); return ESQLitePreparedStatementExecuteRowResult::Stop; });
	}
	TestEqual(TEXT("Decode failure preserves both original DB rows for recovery"), RemainingRows, 2);
	// Export only this hardcoded synthetic DTO, never provider content or settings.
	const FString ExportDirectory = FPaths::ProjectSavedDir() / TEXT("NativeChat");
	const FString ExportPath = ExportDirectory / TEXT("prompt-presentation-v1.json");
	TestTrue(TEXT("Create deterministic cross-language fixture directory"), IFileManager::Get().MakeDirectory(*ExportDirectory, true));
	TestTrue(TEXT("Export actual native writer bytes for TS/Rust contract verification"),
		FFileHelper::SaveStringToFile(BeforeJson, *ExportPath, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM));
	FString Exported;
	TestTrue(TEXT("Export is exact native metadata only"), FFileHelper::LoadFileToString(Exported, *ExportPath) && Exported.Equals(BeforeJson, ESearchCase::CaseSensitive));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativePromptPresentationRuntimeTest, "NeoStack.NativeChat.PromptPresentation.RuntimeEnvelope",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativePromptPresentationRuntimeTest::RunTest(const FString&)
{
	FRuntimeHostSessionBridge Bridge;
	Bridge.Client = MakeShared<FRuntimeHostClient, ESPMode::ThreadSafe>();
	const auto Client = Bridge.Client;
	ON_SCOPE_EXIT { Bridge.Shutdown(); };
	const auto Hello = [&](const TSharedPtr<FJsonValue>& Capability)
	{
		Client->State = FRuntimeHostClient::EState::AwaitingHello;
		auto Frame = MakeShared<FJsonObject>(); Frame->SetStringField(TEXT("t"), TEXT("hello"));
		Frame->SetNumberField(TEXT("protocolVersion"), 1); Frame->SetStringField(TEXT("runtimeVersion"), TEXT("fixture"));
		auto Capabilities = MakeShared<FJsonObject>();
		if (Capability) Capabilities->SetField(TEXT("promptPresentationV1"), Capability);
		Frame->SetObjectField(TEXT("capabilities"), Capabilities);
		Client->HandleFrameOnGameThread(Frame);
	};
	Hello(nullptr); TestFalse(TEXT("Legacy hello cannot certify presentation retention"), Client->SupportsPromptPresentation());
	Hello(MakeShared<FJsonValueString>(TEXT("true"))); TestFalse(TEXT("String true does not advertise retention"), Client->SupportsPromptPresentation());
	Hello(MakeShared<FJsonValueNumber>(1)); TestFalse(TEXT("Numeric truthiness does not advertise retention"), Client->SupportsPromptPresentation());
	Hello(MakeShared<FJsonValueBoolean>(true)); TestTrue(TEXT("Strict version-one capability is recognized"), Client->SupportsPromptPresentation());
	Hello(MakeShared<FJsonValueBoolean>(false)); TestFalse(TEXT("New hello clears prior capability"), Client->SupportsPromptPresentation());
	const FString Id = TEXT("isolated-presentation-envelope");
	FRuntimeHostSessionBridge::FBridgeSession Session;
	Session.AgentName = TEXT("SyntheticPresentationAgent");
	Session.bSupportsImage = true;
	Session.bFirstPromptSent = true;
	Bridge.Sessions.Add(Id, MoveTemp(Session));
	FACPAgentPrompt Prompt = FixturePrompt();
	// Provider data may exceed the journal projection limit. This additive DTO
	// must not introduce a 512 KiB rejection for existing image/context prompts.
	Prompt.Attachments[0].ImageAttachment.ImageBase64 = FString::ChrN(550000, TEXT('A'));
	const auto ExpectedContent = MakeShared<FJsonObject>();
	ExpectedContent->SetArrayField(TEXT("content"), ACPRequests::BuildPromptContent(TEXT("SyntheticPresentationAgent"), Prompt, false));
	Prompt.Presentation = FixturePresentation();
	FString Error;
	Client->State = FRuntimeHostClient::EState::AwaitingHello;
	{
		FACPAgentPrompt Oversized = Prompt;
		Oversized.Attachments[0].ImageAttachment.ImageBase64 = FString::ChrN(21 * 1024 * 1024, TEXT('A'));
		Bridge.Sessions.FindChecked(Id).bFirstPromptSent = false;
		TestFalse(TEXT("Oversized deferred prompt is refused before acceptance"), Bridge.SendPrompt(Id, Oversized, &Error));
		TestTrue(TEXT("Refusal retains first-prompt setup and queues nothing"), !Bridge.Sessions.FindChecked(Id).bFirstPromptSent
			&& Bridge.Sessions.FindChecked(Id).QueuedPrompts.IsEmpty() && Error.Contains(TEXT("encoded request limit")));
		Bridge.Sessions.FindChecked(Id).bFirstPromptSent = true;
	}
	if (!TestTrue(TEXT("Actual bridge queues the captured prompt before hello/session ready"), Bridge.SendPrompt(Id, Prompt, &Error))) return false;
	const auto& Pending = Bridge.Sessions.FindChecked(Id).QueuedPrompts;
	if (!TestEqual(TEXT("One actual queued envelope"), Pending.Num(), 1)) return false;
	TestEqual(TEXT("Outer command identity reuses captured identity"), Pending[0]->GetStringField(TEXT("commandId")), Prompt.Presentation->CommandId);
	FACPUserPromptPresentationPtr Decoded;
	TestTrue(TEXT("Queued metadata remains valid even when old hello lacks retention support"),
		NeoStackPromptPresentation::Parse(Pending[0]->GetObjectField(TEXT("presentation")), Prompt.Presentation->CommandId, Decoded, Error));
	const auto ActualContent = MakeShared<FJsonObject>();
	ActualContent->SetArrayField(TEXT("content"), Pending[0]->GetArrayField(TEXT("content")));
	TestTrue(TEXT("Actual ACP content bytes are identical with and without presentation; no settings or payload dumped"),
		JsonObjectText(ExpectedContent).Equals(JsonObjectText(ActualContent), ESearchCase::CaseSensitive));
	auto Invalid = MakeShared<FACPUserPromptPresentation, ESPMode::ThreadSafe>(*Prompt.Presentation);
	Invalid->CommandId.Reset(); Prompt.Presentation = Invalid;
	TestFalse(TEXT("Malformed metadata is refused before a new prompt can enter the queue"), Bridge.SendPrompt(Id, Prompt, &Error));
	TestEqual(TEXT("Rejection leaves the existing admitted envelope unchanged"), Bridge.Sessions.FindChecked(Id).QueuedPrompts.Num(), 1);
	Prompt.Presentation.Reset();
	TestTrue(TEXT("Existing callers without metadata keep their legacy contract"), Bridge.SendPrompt(Id, Prompt, &Error));
	TestFalse(TEXT("Legacy caller does not receive fabricated presentation"), Bridge.Sessions.FindChecked(Id).QueuedPrompts.Last()->HasField(TEXT("presentation")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativePromptPresentationReadAdmissionTest, "NeoStack.NativeChat.PromptPresentation.ReadAdmission",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativePromptPresentationReadAdmissionTest::RunTest(const FString&)
{
	const FString Directory = FPaths::ProjectSavedDir() / TEXT("NativePromptReadTests") / FGuid::NewGuid().ToString(EGuidFormats::Digits);
	if (!TestTrue(TEXT("Create isolated read admission directory"), IFileManager::Get().MakeDirectory(*Directory, true))) return false;
	FNeoStackChatStore Store;
	ON_SCOPE_EXIT { Store.Shutdown(); IFileManager::Get().DeleteDirectory(*Directory, false, true); };
	Store.Database = MakeUnique<FSQLiteDatabase>();
	if (!TestTrue(TEXT("Open isolated read admission SQLite"), Store.Database->Open(*(Directory / TEXT("history.sqlite"))))) return false;
	Store.bInitialized = true;
	if (!TestTrue(TEXT("Create actual read admission schema"), Store.CreateSchema())) return false;
	FACPSessionManager Manager;
	int32 Created = 0;
	Manager.OnSessionCreated.AddLambda([&](const FString&, const FACPSessionMetadata&) { ++Created; });
	ON_SCOPE_EXIT { FTaskGraphInterface::Get().ProcessThreadUntilIdle(ENamedThreads::GameThread); };
	const auto PutMetadata = [&](const FString& Id)
	{
		FACPSessionMetadata Metadata; Metadata.SessionId = Id; Metadata.Title = TEXT("Isolated read fixture");
		Metadata.MessageCount = 999; // This stale number must never decide read success/absence.
		return Store.UpsertSession(Metadata);
	};
	const auto PutLegacy = [&](const FString& Id, const FString& Json)
	{
		if (!PutMetadata(Id)) return false;
		auto Write = Store.Database->PrepareStatement(TEXT("INSERT OR REPLACE INTO chat_messages (session_id,messages_json) VALUES (?1,?2);"));
		if (!Write.IsValid()) return false;
		Write.SetBindingValueByIndex(1, Id); Write.SetBindingValueByIndex(2, Json);
		return Write.Execute();
	};
	int32 AttachCalls = 0;
	const auto Attach = [&](const FString& Id, int32 ExpectedRows)
	{
		return FNeoStackAgentRuntimeService::AttachStoredMessages(Store, Id, [&](TArray<FACPChatMessage>&& Rows)
		{
			++AttachCalls;
			TestEqual(TEXT("Production attachment admission forwards exactly the admitted rows"), Rows.Num(), ExpectedRows);
			return true;
		});
	};
	TArray<FACPChatMessage> Rows;
	ENeoStackStoredMessagesRead Read = ENeoStackStoredMessagesRead::Error;
	FString Error;
	const FString Missing = TEXT("isolated-missing-history");
	if (!TestTrue(TEXT("Seed only metadata with stale count"), PutMetadata(Missing))) return false;
	TestFalse(TEXT("Existing bool API remains false for genuinely absent rows"), Store.LoadMessages(Missing, Rows, &Read));
	TestEqual(TEXT("Absent v2 and legacy rows are explicitly Missing despite stale metadata count"), Read, ENeoStackStoredMessagesRead::Missing);
	TestTrue(TEXT("Missing history may create an empty active resume"), Manager.ResumeSessionFromStore(Missing, Store, &Error));
	TestTrue(TEXT("Missing history may enter actual gateway admission callback"), Attach(Missing, 0).bStarted);
	const FString Empty = TEXT("isolated-explicit-empty-history");
	if (!TestTrue(TEXT("Seed explicit empty legacy transcript"), PutLegacy(Empty, TEXT("[]")))) return false;
	TestTrue(TEXT("Valid empty legacy transcript is a successful load"), Store.LoadMessages(Empty, Rows, &Read));
	TestEqual(TEXT("Explicit valid empty is Loaded rather than decode failure"), Read, ENeoStackStoredMessagesRead::Loaded);
	TestTrue(TEXT("Loaded empty returns no rows"), Rows.IsEmpty());
	if (!PutLegacy(Empty, TEXT("[]"))) return false;
	TestTrue(TEXT("Valid empty history may create active resume"), Manager.ResumeSessionFromStore(Empty, Store, &Error));
	if (!PutLegacy(Empty, TEXT("[]"))) return false;
	TestTrue(TEXT("Valid empty history may attach"), Attach(Empty, 0).bStarted);
	FTaskGraphInterface::Get().ProcessThreadUntilIdle(ENamedThreads::GameThread);
	const int32 CreatedBeforeFailures = Created;
	const auto Refuse = [&](const FString& Id)
	{
		const int32 Before = AttachCalls;
		const FString SelectedBeforeFailure = Manager.GetCurrentSessionId();
		TestFalse(TEXT("Unusable saved history has false bool result"), Store.LoadMessages(Id, Rows, &Read));
		TestEqual(TEXT("Unusable saved history is Error, never Missing"), Read, ENeoStackStoredMessagesRead::Error);
		TestTrue(TEXT("Read error clears any previously returned rows"), Rows.IsEmpty());
		TestFalse(TEXT("Actual manager admission refuses unusable history"), Manager.ResumeSessionFromStore(Id, Store, &Error));
		TestTrue(TEXT("Manager supplies actionable nonsecret failure text"), Error.Contains(TEXT("Saved history could not be read")));
		TestFalse(TEXT("Failed resume installs no empty active session"), Manager.GetActiveSession(Id) != nullptr);
		TestEqual(TEXT("Failed resume preserves current selection"), Manager.GetCurrentSessionId(), SelectedBeforeFailure);
		const auto Result = Attach(Id, 0);
		TestFalse(TEXT("Gateway admission reports failure"), Result.bStarted);
		TestFalse(TEXT("Failure cannot claim asynchronous loading"), Result.bLoading);
		TestTrue(TEXT("Gateway exposes readable history error"), Result.Error.Contains(TEXT("Saved history could not be read")));
		TestEqual(TEXT("Failed read never invokes registration/binding/transport callback"), AttachCalls, Before);
	};
	const FString EmptyCorrupt = TEXT("isolated-empty-corrupt-blob");
	if (!TestTrue(TEXT("Seed present but malformed empty legacy blob"), PutLegacy(EmptyCorrupt, FString()))) return false;
	Refuse(EmptyCorrupt);
	const FString Corrupt = TEXT("isolated-corrupt-presentation");
	if (!TestTrue(TEXT("Seed valid fallback that must not replace a corrupt v2 source"), PutLegacy(Corrupt, TEXT("[]")))) return false;
	const auto Presentation = FixturePresentation();
	if (!Presentation) return false;
	FACPChatMessage Message;
	Message.MessageId = Presentation->MessageId; Message.Timestamp = Presentation->Timestamp;
	Message.Contexts = Presentation->Contexts; Message.ProviderText = FixturePrompt().Text; Message.PromptPresentation = Presentation;
	FACPContentBlock Block; Block.Text = Presentation->DisplayText; Block.Timestamp = Presentation->Timestamp;
	Message.ContentBlocks.Add(MoveTemp(Block));
	const FString ValidJson = FNeoStackChatStore::MessageToJson(Corrupt, Message);
	TSharedPtr<FJsonObject> CorruptObject;
	if (!TestTrue(TEXT("Actual writer supplies valid synthetic source for corruption"), FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(ValidJson), CorruptObject))) return false;
	CorruptObject->SetField(TEXT("presentation"), MakeShared<FJsonValueNull>());
	const FString CorruptJson = JsonObjectText(CorruptObject);
	{
		auto Write = Store.Database->PrepareStatement(TEXT("INSERT INTO chat_messages_v2 (session_id,message_index,message_json) VALUES (?1,0,?2);"));
		if (!Write.IsValid()) return false;
		Write.SetBindingValueByIndex(1, Corrupt); Write.SetBindingValueByIndex(2, CorruptJson);
		if (!TestTrue(TEXT("Seed actual corrupt presentation row"), Write.Execute())) return false;
	}
	Refuse(Corrupt);
	{
		FString Preserved;
		auto ReadBack = Store.Database->PrepareStatement(TEXT("SELECT message_json FROM chat_messages_v2 WHERE session_id=?1;"));
		ReadBack.SetBindingValueByIndex(1, Corrupt);
		ReadBack.Execute([&](const FSQLitePreparedStatement& Row) { Row.GetColumnValueByIndex(0, Preserved); return ESQLitePreparedStatementExecuteRowResult::Stop; });
		TestTrue(TEXT("Failed manager/gateway admission preserves the exact corrupt source for recovery"), Preserved.Equals(CorruptJson, ESearchCase::CaseSensitive));
	}
	const FString Valid = TEXT("isolated-valid-presentation");
	if (!PutMetadata(Valid) || !TestTrue(TEXT("Persist valid presentation"), Store.SaveMessage(Valid, 0, Message))) return false;
	TestTrue(TEXT("Valid nonempty presentation loads"), Store.LoadMessages(Valid, Rows, &Read));
	TestEqual(TEXT("Valid nonempty read is Loaded"), Read, ENeoStackStoredMessagesRead::Loaded);
	TestTrue(TEXT("Valid presentation creates an active resume with original metadata"), Manager.ResumeSessionFromStore(Valid, Store, &Error));
	TestTrue(TEXT("Actual resumed canonical row retains presentation"), Manager.GetActiveSession(Valid)
		&& Manager.GetActiveSession(Valid)->Messages.Num() == 1 && Manager.GetActiveSession(Valid)->Messages[0].PromptPresentation.IsValid());
	TestTrue(TEXT("Valid presentation enters actual gateway callback"), Attach(Valid, 1).bStarted);
	FTaskGraphInterface::Get().ProcessThreadUntilIdle(ENamedThreads::GameThread);
	TestEqual(TEXT("Only the valid resume emitted another session-created event"), Created, CreatedBeforeFailures + 1);
	// Force an actual SQL read preparation failure in this fixture only. Exactly
	// three attempted reads exercise the store and both production admission seams.
	if (!TestTrue(TEXT("Remove isolated table to force SQL read failure"), Store.Database->Execute(TEXT("DROP TABLE chat_messages_v2;")))) return false;
	AddExpectedError(TEXT("Failed to create prepared statement"), EAutomationExpectedErrorFlags::Contains, 3);
	Refuse(TEXT("isolated-query-failure"));
	return true;
}
#endif
