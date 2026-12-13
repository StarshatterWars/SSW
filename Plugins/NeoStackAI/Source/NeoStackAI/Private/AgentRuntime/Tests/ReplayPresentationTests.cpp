// Copyright 2026 Betide Studio. All Rights Reserved.
#if WITH_DEV_AUTOMATION_TESTS
#include "AgentRuntime/ReplayPresentation.h"
#include "AgentRuntime/PromptPresentation.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Misc/AutomationTest.h"
#include "Policies/CondensedJsonPrintPolicy.h"
#include "Serialization/JsonSerializer.h"

namespace
{
TSharedRef<FJsonObject> ReplayRecord(const TCHAR* Kind, const TSharedRef<FJsonObject>& Payload,
	double Sequence = 42, double Timestamp = 1700000000123.0)
{
	const auto Record = MakeShared<FJsonObject>();
	Record->SetNumberField(TEXT("seq"), Sequence);
	Record->SetNumberField(TEXT("ts"), Timestamp);
	Record->SetStringField(TEXT("kind"), Kind);
	Record->SetObjectField(TEXT("payload"), Payload);
	return Record;
}

TSharedPtr<FJsonValue> ReplayText(const FString& Text)
{
	const auto Block = MakeShared<FJsonObject>();
	Block->SetStringField(TEXT("type"), TEXT("text"));
	Block->SetStringField(TEXT("text"), Text);
	return MakeShared<FJsonValueObject>(Block);
}

TSharedRef<FJsonObject> ReplayPrompt(TArray<TSharedPtr<FJsonValue>> Content = {})
{
	const auto Payload = MakeShared<FJsonObject>();
	Payload->SetStringField(TEXT("type"), TEXT("prompt"));
	Payload->SetStringField(TEXT("commandId"), TEXT("synthetic-replay-command"));
	Payload->SetStringField(TEXT("turnId"), TEXT("synthetic-replay-command"));
	Payload->SetArrayField(TEXT("content"), Content);
	return Payload;
}

FString ReplayJson(const TSharedRef<FJsonObject>& Object)
{
	FString Json;
	FJsonSerializer::Serialize(Object, TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>::Create(&Json));
	return Json;
}

FACPUserPromptPresentation ReplayPresentation()
{
	FACPUserPromptPresentation Value;
	Value.MessageId = FGuid(0x01234567, 0x89ab5def, 0x81234567, 0x89abcdef);
	Value.CommandId = TEXT("synthetic-replay-command");
	Value.Timestamp = FDateTime(2026, 9, 7, 10, 11, 12, 345);
	Value.DisplayText = TEXT("Describe @Fixture with e\u0301 and \U0001f680.");
	FACPMessageContext Context;
	Context.Path = TEXT("/Game/Fixture/Referenced.Referenced");
	Context.DisplayName = TEXT("Fixture");
	Context.Type = EACPContextType::Blueprint;
	Context.Status = EACPContextStatus::Truncated;
	Context.LineCount = 17;
	Context.bTruncated = true;
	Context.ErrorMessage = TEXT("Synthetic bounded context");
	Value.Contexts.Add(MoveTemp(Context));
	FACPUserPromptAttachment Attachment;
	Attachment.Id = FGuid(0xabcdef12, 0x34564321, 0xabcdefff, 0x12345678);
	Attachment.Kind = TEXT("ImageAsset");
	Attachment.Label = TEXT("Synthetic image");
	Attachment.Reference = TEXT("C:/fixture/not-read/image.png");
	Attachment.MimeType = TEXT("image/png");
	Attachment.Width = 128;
	Attachment.Height = 64;
	Value.Attachments.Add(MoveTemp(Attachment));
	return Value;
}

bool AddPresentation(const FACPUserPromptPresentation& Value, const TSharedRef<FJsonObject>& Payload)
{
	FString Json, Error;
	TSharedPtr<FJsonObject> Object;
	if (!NeoStackPromptPresentation::Serialize(Value, Json, Error)
		|| !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Json), Object)) return false;
	Payload->SetObjectField(TEXT("presentation"), Object);
	return true;
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeReplayPresentationCapturedTest,
	"NeoStack.NativeChat.ReplayPresentation.Captured", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeReplayPresentationCapturedTest::RunTest(const FString&)
{
	using namespace NeoStackReplayPresentation;
	const auto Presentation = ReplayPresentation();
	const auto Payload = ReplayPrompt({ReplayText(TEXT("Synthetic provider expansion must not become display text."))});
	if (!TestTrue(TEXT("Actual native presentation writer creates the wire fixture"), AddPresentation(Presentation, Payload))) return false;
	FDecodedRecord Decoded;
	FString Error;
	if (!TestTrue(TEXT("Decode actual serialized native envelope through raw JSON admission"),
		DecodeJson(TEXT("fixture-session"), ReplayJson(ReplayRecord(TEXT("prompt"), Payload)), Decoded, Error))
		|| !TestTrue(TEXT("Captured prompt is an explicit boundary"), Decoded.Prompt.IsSet())) return false;
	const auto& Prompt = Decoded.Prompt.GetValue();
	TestEqual(TEXT("Captured message identity is retained"), Prompt.Origin.MessageId, Presentation.MessageId);
	TestEqual(TEXT("Captured timestamp retains exact millisecond ticks"), Prompt.Origin.Timestamp.GetTicks(), Presentation.Timestamp.GetTicks());
	TestTrue(TEXT("Captured clock convention is distinct from journal UTC time"),
		Prompt.Origin.TimestampConvention == ETimestampConvention::UnrealLocalWallV1
		&& Prompt.Origin.IdentitySource == EIdentitySource::CapturedPresentationV1
		&& Decoded.Journal.EventTime == FDateTime(2023, 11, 14, 22, 13, 20, 123));
	TestTrue(TEXT("Clean display replaces no text by guessed suffixes"), Prompt.DisplayText.Equals(Presentation.DisplayText, ESearchCase::CaseSensitive));
	TestFalse(TEXT("Captured display is not marked as provider projection"), Prompt.bDisplayTextIsProviderProjection);
	TestFalse(TEXT("Rich prompt is not recalled as standalone text"), Prompt.bStandaloneTextPrompt);
	if (!TestTrue(TEXT("Immutable metadata survives destruction of temporary parsed DOM"), Prompt.Presentation.IsValid())) return false;
	TestTrue(TEXT("Exact mention fields retained"), NeoStackPromptPresentation::ContextsEqual(Prompt.Presentation->Contexts, Presentation.Contexts));
	TestEqual(TEXT("Attachment descriptor is informational, not opened"), Prompt.Presentation->Attachments[0].Reference.GetValue(), TEXT("C:/fixture/not-read/image.png"));
	TestTrue(TEXT("Captured media is explicit"), Prompt.bHasNonTextContent);
	TestTrue(TEXT("Provider payload is not retained twice for prompts"), Decoded.OtherPayloadJson.IsEmpty());

	FACPUserPromptPresentation Second = Presentation;
	Second.MessageId = FGuid(0x11234567, 0x89ab5def, 0x81234567, 0x89abcdef);
	Second.CommandId = TEXT("second-command");
	const auto SecondPayload = ReplayPrompt({ReplayText(TEXT("Provider text"))});
	SecondPayload->SetStringField(TEXT("commandId"), Second.CommandId);
	SecondPayload->SetStringField(TEXT("turnId"), Second.CommandId);
	if (!TestTrue(TEXT("Second presentation serializes"), AddPresentation(Second, SecondPayload))) return false;
	FDecodedRecord SecondDecoded;
	if (TestTrue(TEXT("Equal display text in another submission decodes"), DecodeRecord(TEXT("fixture-session"), ReplayRecord(TEXT("prompt"), SecondPayload), SecondDecoded, Error)))
		TestTrue(TEXT("Equal text is not deduplicated by content"), SecondDecoded.Prompt->Origin.MessageId != Prompt.Origin.MessageId);

	const auto Omitted = ReplayPrompt();
	if (!TestTrue(TEXT("Omission fixture keeps actual metadata"), AddPresentation(Presentation, Omitted))) return false;
	Omitted->SetBoolField(TEXT("providerContentOmitted"), true);
	if (TestTrue(TEXT("Bounded host projection decodes"), DecodeRecord(TEXT("fixture-session"), ReplayRecord(TEXT("prompt"), Omitted), SecondDecoded, Error)))
	{
		TestTrue(TEXT("Provider omission is explicit without dropping clean display or descriptors"),
			SecondDecoded.Availability == EAvailability::ProviderContentOmitted && SecondDecoded.Prompt->bHasNonTextContent
			&& SecondDecoded.Prompt->DisplayText.Equals(Presentation.DisplayText, ESearchCase::CaseSensitive));
	}
	const auto Reject = [&](const TCHAR* Label, TFunctionRef<void(FJsonObject&)> Change)
	{
		const auto Candidate = ReplayPrompt();
		if (!AddPresentation(Presentation, Candidate)) return false;
		Change(*Candidate);
		const bool Result = TestFalse(Label, DecodeRecord(TEXT("fixture-session"), ReplayRecord(TEXT("prompt"), Candidate), SecondDecoded, Error));
		TestTrue(TEXT("Refusal never exposes stale/partial candidate data"), !SecondDecoded.Prompt.IsSet() && SecondDecoded.OtherPayloadJson.IsEmpty() && !Error.IsEmpty());
		return Result;
	};
	Reject(TEXT("Supplied null metadata cannot fall back to legacy"), [](FJsonObject& O) { O.SetField(TEXT("presentation"), MakeShared<FJsonValueNull>()); });
	Reject(TEXT("Unknown presentation version cannot fall back to legacy"), [](FJsonObject& O) { O.GetObjectField(TEXT("presentation"))->SetNumberField(TEXT("version"), 2); });
	Reject(TEXT("Captured and outer command identities must match"), [](FJsonObject& O) { O.SetStringField(TEXT("commandId"), TEXT("other-command")); });
	Reject(TEXT("Omission marker must be boolean"), [](FJsonObject& O) { O.SetStringField(TEXT("providerContentOmitted"), TEXT("true")); });
	Reject(TEXT("Projected omission requires empty provider content"), [](FJsonObject& O) { O.SetBoolField(TEXT("providerContentOmitted"), true); O.SetArrayField(TEXT("content"), {ReplayText(TEXT("not omitted"))}); });
	Reject(TEXT("Projected omission is correlated to the same turn"), [](FJsonObject& O) { O.SetBoolField(TEXT("providerContentOmitted"), true); O.SetStringField(TEXT("turnId"), TEXT("other-turn")); });
	const auto WithoutMetadata = ReplayPrompt(); WithoutMetadata->SetBoolField(TEXT("providerContentOmitted"), true);
	TestFalse(TEXT("Omitted provider content without display metadata is not fabricated"), DecodeRecord(TEXT("fixture-session"), ReplayRecord(TEXT("prompt"), WithoutMetadata), SecondDecoded, Error));
	FACPUserPromptPresentation Plain = Presentation;
	Plain.Contexts.Reset(); Plain.Attachments.Reset(); Plain.bStandaloneTextPrompt = true;
	const auto PlainPayload = ReplayPrompt({ReplayText(Plain.DisplayText)});
	if (!TestTrue(TEXT("Standalone captured fixture serializes"), AddPresentation(Plain, PlainPayload))) return false;
	if (TestTrue(TEXT("Captured standalone provenance remains available"), DecodeRecord(TEXT("fixture-session"), ReplayRecord(TEXT("prompt"), PlainPayload), SecondDecoded, Error)))
		TestTrue(TEXT("Only proven plain text can be recalled as standalone"), SecondDecoded.Prompt->bStandaloneTextPrompt);
	const auto ConcealedImage = MakeShared<FJsonObject>(); ConcealedImage->SetStringField(TEXT("type"), TEXT("image"));
	PlainPayload->SetArrayField(TEXT("content"), {MakeShared<FJsonValueObject>(ConcealedImage)});
	TestFalse(TEXT("Standalone metadata cannot conceal actual nontext content"), DecodeRecord(TEXT("fixture-session"), ReplayRecord(TEXT("prompt"), PlainPayload), SecondDecoded, Error));
	for (const FString& Command : {FString::ChrN(128, TEXT('\u00e9')), FString(TEXT(" command with surrounding spaces "))})
	{
		FACPUserPromptPresentation ContractValue = Plain; ContractValue.CommandId = Command;
		const auto ContractPayload = ReplayPrompt({ReplayText(Plain.DisplayText)});
		ContractPayload->SetStringField(TEXT("commandId"), Command);
		ContractPayload->SetStringField(TEXT("turnId"), Command);
		if (!TestTrue(TEXT("Actual foundation writer accepts its UTF16 and whitespace command contract"), AddPresentation(ContractValue, ContractPayload))) return false;
		if (TestTrue(TEXT("Replay accepts command identifiers permitted by captured presentation v1"), DecodeJson(TEXT("fixture-session"), ReplayJson(ReplayRecord(TEXT("prompt"), ContractPayload)), SecondDecoded, Error)))
			TestTrue(TEXT("Captured command spelling is retained without trimming or UTF8-byte substitution"), SecondDecoded.Prompt->CommandId.Equals(Command, ESearchCase::CaseSensitive));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeReplayPresentationLegacyTest,
	"NeoStack.NativeChat.ReplayPresentation.LegacyOrigins", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeReplayPresentationLegacyTest::RunTest(const FString&)
{
	using namespace NeoStackReplayPresentation;
	const FString Authored = TEXT("Keep this exact heading:\n## Context Attachments\nmy own content");
	const auto Payload = ReplayPrompt({ReplayText(Authored), ReplayText(TEXT("")), ReplayText(TEXT("last text"))});
	Payload->RemoveField(TEXT("commandId")); Payload->RemoveField(TEXT("turnId"));
	FDecodedRecord Decoded;
	FString Error;
	if (!TestTrue(TEXT("Legacy record without command IDs decodes conservatively"), DecodeRecord(TEXT("fixture-session"), ReplayRecord(TEXT("prompt"), Payload), Decoded, Error))) return false;
	TestTrue(TEXT("No context-heading/suffix heuristic discards authored text"), Decoded.Prompt->DisplayText.Equals(Authored + TEXT("\nlast text"), ESearchCase::CaseSensitive));
	TestTrue(TEXT("Legacy text is explicitly only the provider projection"), Decoded.Prompt->bDisplayTextIsProviderProjection);
	TestFalse(TEXT("Legacy text cannot acquire standalone recall provenance"), Decoded.Prompt->bStandaloneTextPrompt);
	TestFalse(TEXT("Legacy metadata is not invented"), Decoded.Prompt->Presentation.IsValid());
	FGuid Expected; FGuid::Parse(TEXT("eddf694a-6575-52f3-8957-36872ddc2a48"), Expected);
	TestEqual(TEXT("Independent SHA1/network-byte fixture fixes origin format"), Decoded.Prompt->Origin.MessageId, Expected);
	TestTrue(TEXT("Derived origin discloses its clock and identity conventions"),
		Decoded.Prompt->Origin.TimestampConvention == ETimestampConvention::JournalUnixMilliseconds
		&& Decoded.Prompt->Origin.IdentitySource == EIdentitySource::DerivedFromRetainedJournalV1);
	TestEqual(TEXT("Legacy timestamp comes from original event, never current wall time"), Decoded.Prompt->Origin.Timestamp.GetTicks(), FDateTime(2023, 11, 14, 22, 13, 20, 123).GetTicks());
	FMessageOrigin Again;
	if (TestTrue(TEXT("Same retained origin regenerates deterministically"), MakeLegacyMessageOrigin(Decoded.Journal, EACPMessageRole::User, Again, Error)))
		TestEqual(TEXT("Repeated decode identity is stable"), Again.MessageId, Expected);
	FJournalOrigin Changed = Decoded.Journal; Changed.UnixMilliseconds += 1;
	MakeLegacyMessageOrigin(Changed, EACPMessageRole::User, Again, Error);
	TestEqual(TEXT("Timestamp is not part of the fixed session/sequence/role identity"), Again.MessageId, Expected);
	TestEqual(TEXT("Timestamp still retains the changed event millisecond"), Again.Timestamp.GetTicks(), Decoded.Prompt->Origin.Timestamp.GetTicks() + ETimespan::TicksPerMillisecond);
	MakeLegacyMessageOrigin(Decoded.Journal, EACPMessageRole::Assistant, Again, Error);
	FGuid AssistantExpected; FGuid::Parse(TEXT("55e49d02-c35b-5946-a273-0e92edc23d59"), AssistantExpected);
	TestEqual(TEXT("Assistant role uses a separate deterministic identity"), Again.MessageId, AssistantExpected);
	Changed.Sequence += 1; MakeLegacyMessageOrigin(Changed, EACPMessageRole::User, Again, Error);
	TestTrue(TEXT("Another sequence cannot merge equal user text"), Again.MessageId != Expected);
	Changed = Decoded.Journal; Changed.SessionId = TEXT("session-\u00e9-\U0001f680");
	MakeLegacyMessageOrigin(Changed, EACPMessageRole::User, Again, Error);
	FGuid UnicodeExpected; FGuid::Parse(TEXT("9357130c-8eaf-5c32-8711-9063f283f660"), UnicodeExpected);
	TestEqual(TEXT("Unicode identity hashes fixed UTF8 lengths rather than native TCHAR memory"), Again.MessageId, UnicodeExpected);
	Changed.SessionId = TEXT(" fixture-session");
	TestFalse(TEXT("Invalid session identity refuses origin generation"), MakeLegacyMessageOrigin(Changed, EACPMessageRole::User, Again, Error));
	TestFalse(TEXT("Origin failure clears a previous identity"), Again.MessageId.IsValid());

	const auto Image = MakeShared<FJsonObject>(); Image->SetStringField(TEXT("type"), TEXT("image"));
	Image->SetStringField(TEXT("data"), TEXT("synthetic-do-not-decode"));
	Image->SetStringField(TEXT("uri"), TEXT("C:/fixture/not-read/absent.png"));
	if (TestTrue(TEXT("Media-only legacy prompt remains a user boundary"), DecodeRecord(TEXT("fixture-session"), ReplayRecord(TEXT("prompt"), ReplayPrompt({MakeShared<FJsonValueObject>(Image)})), Decoded, Error)))
		TestTrue(TEXT("No invented label, file access or standalone provenance for unknown legacy media"), Decoded.Prompt.IsSet() && Decoded.Prompt->DisplayText.IsEmpty() && Decoded.Prompt->bHasNonTextContent && !Decoded.Prompt->bStandaloneTextPrompt);
	if (TestTrue(TEXT("Empty legacy prompt remains a boundary too"), DecodeRecord(TEXT("fixture-session"), ReplayRecord(TEXT("prompt"), ReplayPrompt()), Decoded, Error)))
		TestTrue(TEXT("Empty boundary is not silently dropped"), Decoded.Prompt.IsSet() && Decoded.Prompt->DisplayText.IsEmpty());
	const auto Omitted = MakeShared<FJsonObject>();
	Omitted->SetStringField(TEXT("type"), TEXT("neostackRecordOmitted")); Omitted->SetStringField(TEXT("omittedKind"), TEXT("prompt"));
	if (TestTrue(TEXT("Legacy oversized prompt marker decodes explicitly"), DecodeRecord(TEXT("fixture-session"), ReplayRecord(TEXT("meta"), Omitted), Decoded, Error)))
		TestTrue(TEXT("Omitted record retains only a known prompt boundary and journal origin"), Decoded.Availability == EAvailability::RecordOmitted
			&& Decoded.OmittedKind.IsSet() && Decoded.Prompt.IsSet() && Decoded.Prompt->DisplayText.IsEmpty() && !Decoded.Prompt->Presentation);
	const auto Update = MakeShared<FJsonObject>(); Update->SetStringField(TEXT("type"), TEXT("agent_message_chunk")); Update->SetStringField(TEXT("text"), TEXT("owned update"));
	if (TestTrue(TEXT("Other records retain origin and bounded reducer payload"), DecodeRecord(TEXT("fixture-session"), ReplayRecord(TEXT("update"), Update), Decoded, Error)))
	{
		Update->SetStringField(TEXT("text"), TEXT("changed later"));
		TestTrue(TEXT("Decoded payload is independently owned and no prompt is invented"), !Decoded.Prompt.IsSet() && Decoded.OtherPayloadJson.Contains(TEXT("owned update")) && !Decoded.OtherPayloadJson.Contains(TEXT("changed later")));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeReplayPresentationBoundsTest,
	"NeoStack.NativeChat.ReplayPresentation.Bounds", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeReplayPresentationBoundsTest::RunTest(const FString&)
{
	using namespace NeoStackReplayPresentation;
	FDecodedRecord Decoded;
	FString Error;
	const auto Reject = [&](const TCHAR* Label, TFunctionRef<void(FJsonObject&)> Change)
	{
		const auto Record = ReplayRecord(TEXT("prompt"), ReplayPrompt());
		Change(*Record);
		return TestFalse(Label, DecodeRecord(TEXT("fixture-session"), Record, Decoded, Error));
	};
	Reject(TEXT("String sequence is not a numeric identity"), [](FJsonObject& R) { R.SetStringField(TEXT("seq"), TEXT("42")); });
	Reject(TEXT("Boolean sequence is not coerced to an identity"), [](FJsonObject& R) { R.SetBoolField(TEXT("seq"), true); });
	Reject(TEXT("Fractional sequence cannot be rounded"), [](FJsonObject& R) { R.SetNumberField(TEXT("seq"), 42.5); });
	Reject(TEXT("Negative sequence is invalid"), [](FJsonObject& R) { R.SetNumberField(TEXT("seq"), -1); });
	Reject(TEXT("Sequence beyond exact JSON integer range is refused"), [](FJsonObject& R) { R.SetNumberField(TEXT("seq"), 9007199254740992.0); });
	Reject(TEXT("Timestamp cannot be a boolean"), [](FJsonObject& R) { R.SetBoolField(TEXT("ts"), false); });
	Reject(TEXT("Timestamp cannot be fractional"), [](FJsonObject& R) { R.SetNumberField(TEXT("ts"), 1.5); });
	Reject(TEXT("Unrepresentable FDateTime is refused before tick multiplication"), [](FJsonObject& R) { R.SetNumberField(TEXT("ts"), 253402300800000.0); });
	Reject(TEXT("Unknown envelope fields require explicit versioned support"), [](FJsonObject& R) { R.SetStringField(TEXT("turnId"), TEXT("not-envelope-data")); });
	Reject(TEXT("Nonobject payload is refused"), [](FJsonObject& R) { R.SetField(TEXT("payload"), MakeShared<FJsonValueNull>()); });
	Reject(TEXT("Kind spelling is exact"), [](FJsonObject& R) { R.SetStringField(TEXT("kind"), TEXT("Prompt")); });
	const FString RawTail = TEXT(",\"ts\":0,\"kind\":\"prompt\",\"payload\":{\"content\":[]}}");
	TestFalse(TEXT("Fractional raw sequence cannot round into a safe integer"), DecodeJson(TEXT("fixture-session"), TEXT("{\"seq\":9007199254740991.1") + RawTail, Decoded, Error));
	TestFalse(TEXT("Raw origin uses the host's exact unsigned-decimal convention"), DecodeJson(TEXT("fixture-session"), TEXT("{\"seq\":4.2e1") + RawTail, Decoded, Error));
	TestFalse(TEXT("Duplicate root sequence cannot be silently replaced by the JSON map"), DecodeJson(TEXT("fixture-session"), TEXT("{\"seq\":1,\"seq\":2") + RawTail, Decoded, Error));
	TestFalse(TEXT("Fractional raw timestamp cannot round away sub-millisecond data"), DecodeJson(TEXT("fixture-session"), TEXT("{\"seq\":1,\"ts\":1700000000123.00001,\"kind\":\"prompt\",\"payload\":{\"content\":[]}}"), Decoded, Error));
	if (TestTrue(TEXT("Epoch zero and largest exactly representable sequence are valid"), DecodeRecord(TEXT("fixture-session"), ReplayRecord(TEXT("prompt"), ReplayPrompt(), static_cast<double>(MaxExactInteger), 0), Decoded, Error)))
		TestEqual(TEXT("Timestamp zero means Unix epoch, not unknown or now"), Decoded.Journal.EventTime.GetTicks(), FDateTime(1970, 1, 1).GetTicks());

	const auto Large = MakeShared<FJsonObject>(); Large->SetStringField(TEXT("text"), FString::ChrN(MaxPayloadBytes, TEXT('x')));
	TestFalse(TEXT("Payload byte budget includes JSON field/escaping overhead"), DecodeRecord(TEXT("fixture-session"), ReplayRecord(TEXT("update"), Large), Decoded, Error));
	Large->SetStringField(TEXT("text"), FString::ChrN(MaxPayloadBytes / 2, TEXT('\u00e9')));
	TestFalse(TEXT("UTF8 bytes rather than only TCHAR count govern payload cap"), DecodeRecord(TEXT("fixture-session"), ReplayRecord(TEXT("update"), Large), Decoded, Error));
	TestFalse(TEXT("Raw byte preflight bounds data before JSON DOM allocation"), DecodeJson(TEXT("fixture-session"), FString::ChrN(MaxRecordBytes + 1, TEXT(' ')), Decoded, Error));
	FString Deep = TEXT("{\"seq\":1,\"ts\":0,\"kind\":\"update\",\"payload\":{\"value\":");
	Deep += FString::ChrN(MaxDepth, TEXT('[')); Deep += TEXT("null"); Deep += FString::ChrN(MaxDepth, TEXT(']')); Deep += TEXT("}}");
	TestFalse(TEXT("Raw nested data is refused before recursive shared DOM destruction exists"), DecodeJson(TEXT("fixture-session"), Deep, Decoded, Error));
	TArray<TSharedPtr<FJsonValue>> Many;
	const TSharedPtr<FJsonValue> Null = MakeShared<FJsonValueNull>();
	Many.Init(Null, MaxNodes + 1);
	const auto Wide = MakeShared<FJsonObject>(); Wide->SetArrayField(TEXT("values"), Many);
	TestFalse(TEXT("DOM node admission refuses wide arrays before serialization"), DecodeRecord(TEXT("fixture-session"), ReplayRecord(TEXT("update"), Wide), Decoded, Error));
	TestFalse(TEXT("Raw token admission refuses wide arrays before deserialization"), DecodeJson(TEXT("fixture-session"), ReplayJson(ReplayRecord(TEXT("update"), Wide)), Decoded, Error));
	const auto Cyclic = MakeShared<FJsonObject>(); Cyclic->SetObjectField(TEXT("self"), Cyclic);
	const bool bCycleAccepted = DecodeRecord(TEXT("fixture-session"), ReplayRecord(TEXT("update"), Cyclic), Decoded, Error);
	Cyclic->RemoveField(TEXT("self")); // Release fixture cycle even when the decoder refuses it.
	TestFalse(TEXT("In-memory cycle is bounded before recursive serialization"), bCycleAccepted);
	FString EmbeddedNull(TEXT("axb")); EmbeddedNull[1] = 0;
	const auto Invalid = MakeShared<FJsonObject>(); Invalid->SetStringField(TEXT("text"), EmbeddedNull);
	TestFalse(TEXT("Embedded NUL cannot truncate origin or reducer payload"), DecodeRecord(TEXT("fixture-session"), ReplayRecord(TEXT("update"), Invalid), Decoded, Error));
	FString InvalidUnicode; InvalidUnicode.AppendChar(static_cast<TCHAR>(0xd800)); Invalid->SetStringField(TEXT("text"), InvalidUnicode);
	TestFalse(TEXT("Malformed Unicode is not normalized into different replay content"), DecodeRecord(TEXT("fixture-session"), ReplayRecord(TEXT("update"), Invalid), Decoded, Error));
	TestTrue(TEXT("Every refusal leaves no candidate or partial payload"), !Decoded.Prompt.IsSet() && Decoded.OtherPayloadJson.IsEmpty() && !Error.IsEmpty());
	return true;
}
#endif
