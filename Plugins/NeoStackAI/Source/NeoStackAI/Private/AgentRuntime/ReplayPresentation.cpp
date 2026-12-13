// Copyright 2026 Betide Studio. All Rights Reserved.
#include "AgentRuntime/ReplayPresentation.h"

#include "AgentRuntime/PromptPresentation.h"
#include "Containers/StringView.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Misc/SecureHash.h"
#include "NativeChat/NativeChatJson.h"
#include "Policies/CondensedJsonPrintPolicy.h"
#include "Serialization/JsonSerializer.h"

namespace NeoStackReplayPresentation
{
namespace
{
const TCHAR* DecodeError = TEXT("This journal record is malformed, unsupported, or exceeds the replay limits. Existing history has not been changed.");

// Counts the actual UTF8 JSON string representation, without normalization or a
// conversion allocation. Also refuses embedded NUL and malformed scalar values.
bool AddStringBytes(FStringView Text, int64& Bytes, int64 Limit)
{
	Bytes += 2; // Quotes.
	if (Bytes > Limit || Text.Len() > Limit - Bytes) return false;
	for (int32 Index = 0; Index < Text.Len(); ++Index)
	{
		uint32 Character = static_cast<uint32>(Text[Index]);
		if (!Character) return false;
		if (sizeof(TCHAR) == 2 && Character >= 0xd800 && Character <= 0xdbff)
		{
			if (++Index >= Text.Len()) return false;
			const uint32 Low = static_cast<uint32>(Text[Index]);
			if (Low < 0xdc00 || Low > 0xdfff) return false;
			Character = 0x10000 + ((Character - 0xd800) << 10) + Low - 0xdc00;
		}
		else if ((Character >= 0xd800 && Character <= 0xdfff) || Character > 0x10ffff) return false;
		if (Character == '"' || Character == '\\' || Character == '\b' || Character == '\f'
			|| Character == '\n' || Character == '\r' || Character == '\t') Bytes += 2;
		else if (Character < 0x20) Bytes += 6;
		else Bytes += Character < 0x80 ? 1 : Character < 0x800 ? 2 : Character < 0x10000 ? 3 : 4;
		if (Bytes > Limit) return false;
	}
	return true;
}

bool BoundedString(const FString& Value, int32 MaxBytes)
{
	int64 Bytes = 0;
	return AddStringBytes(FStringView(*Value, Value.Len()), Bytes, MaxBytes * 6LL + 2)
		&& FTCHARToUTF8(*Value).Length() <= MaxBytes;
}

bool Identifier(const FString& Value, int32 MaxBytes)
{
	return !Value.IsEmpty() && BoundedString(Value, MaxBytes)
		&& Value.Equals(Value.TrimStartAndEnd(), ESearchCase::CaseSensitive);
}

bool StringField(const FJsonObject& Object, const TCHAR* Name, int32 MaxBytes, FString& Out)
{
	const auto Value = Object.TryGetField(Name);
	return Value && Value->Type == EJson::String
		&& Value->GetMemoryFootprint() <= static_cast<SIZE_T>(MaxBytes + 1) * 4 + 256
		&& Value->TryGetString(Out) && BoundedString(Out, MaxBytes);
}

bool OptionalIdentifier(const FJsonObject& Object, const TCHAR* Name, FString& Out)
{
	if (!Object.HasField(Name)) return true;
	return StringField(Object, Name, 200, Out) && Identifier(Out, 200);
}

bool ExactInteger(const FJsonObject& Object, const TCHAR* Name, uint64& Out)
{
	const auto Value = Object.TryGetField(Name);
	double Number = 0;
	if (!Value || Value->Type != EJson::Number || !Value->TryGetNumber(Number) || !FMath::IsFinite(Number)
		|| Number < 0 || Number > static_cast<double>(MaxExactInteger) || FMath::FloorToDouble(Number) != Number) return false;
	Out = static_cast<uint64>(Number);
	return true;
}

bool ReadKind(const FString& Text, ERecordKind& Kind)
{
	if (Text.Equals(TEXT("prompt"), ESearchCase::CaseSensitive)) Kind = ERecordKind::Prompt;
	else if (Text.Equals(TEXT("update"), ESearchCase::CaseSensitive)) Kind = ERecordKind::Update;
	else if (Text.Equals(TEXT("meta"), ESearchCase::CaseSensitive)) Kind = ERecordKind::Meta;
	else if (Text.Equals(TEXT("turnEnd"), ESearchCase::CaseSensitive)) Kind = ERecordKind::TurnEnd;
	else if (Text.Equals(TEXT("turnError"), ESearchCase::CaseSensitive)) Kind = ERecordKind::TurnError;
	else if (Text.Equals(TEXT("permissionRequest"), ESearchCase::CaseSensitive)) Kind = ERecordKind::PermissionRequest;
	else if (Text.Equals(TEXT("permissionResolved"), ESearchCase::CaseSensitive)) Kind = ERecordKind::PermissionResolved;
	else return false;
	return true;
}

bool EventTime(uint64 Milliseconds, FDateTime& Out)
{
	const int64 EpochTicks = FDateTime(1970, 1, 1).GetTicks();
	const uint64 Maximum = static_cast<uint64>((FDateTime::MaxValue().GetTicks() - EpochTicks) / ETimespan::TicksPerMillisecond);
	if (Milliseconds > Maximum) return false;
	Out = FDateTime(EpochTicks + static_cast<int64>(Milliseconds) * ETimespan::TicksPerMillisecond);
	return true;
}

struct FPendingValue
{
	const FJsonValue* Value;
	int32 Depth;
};

// Never call the recursively computed object/array GetMemoryFootprint here.
// Borrowed traversal is bounded even for an accidentally cyclic in-memory DOM.
bool WithinDomBudget(const FJsonObject& Root, int32 ByteLimit = MaxRecordBytes)
{
	TArray<FPendingValue> Pending;
	Pending.Reserve(64);
	int32 Visited = 0;
	int64 Bytes = 0;
	const auto Object = [&](const FJsonObject& Value, int32 Depth)
	{
		if (Depth > MaxDepth || Value.Values.Num() > MaxNodes - Visited - Pending.Num()) return false;
		Bytes += 2 + FMath::Max(0, Value.Values.Num() - 1);
		for (const auto& Pair : Value.Values)
		{
			if (!AddStringBytes(FStringView(*Pair.Key, Pair.Key.Len()), Bytes, ByteLimit)) return false;
			++Bytes; // Colon.
			Pending.Add({Pair.Value.Get(), Depth});
		}
		return Bytes <= ByteLimit;
	};
	if (!Object(Root, 1)) return false;
	while (!Pending.IsEmpty())
	{
		const FPendingValue Current = Pending.Pop(EAllowShrinking::No);
		if (!Current.Value || ++Visited > MaxNodes) return false;
		switch (Current.Value->Type)
		{
		case EJson::String:
		{
			FString Text;
			if (Current.Value->GetMemoryFootprint() > static_cast<SIZE_T>(ByteLimit + 1) * 4 + 256
				|| !Current.Value->TryGetString(Text) || !AddStringBytes(FStringView(*Text, Text.Len()), Bytes, ByteLimit)) return false;
			break;
		}
		case EJson::Object:
		{
			const auto Child = Current.Value->AsObject();
			if (!Child || !Object(*Child, Current.Depth + 1)) return false;
			break;
		}
		case EJson::Array:
		{
			const auto& Array = Current.Value->AsArray();
			if (Current.Depth + 1 > MaxDepth || Array.Num() > MaxNodes - Visited - Pending.Num()) return false;
			Bytes += 2 + FMath::Max(0, Array.Num() - 1);
			for (const auto& Child : Array) Pending.Add({Child.Get(), Current.Depth + 1});
			break;
		}
		case EJson::Number:
		{
			double Number = 0;
			if (!Current.Value->TryGetNumber(Number) || !FMath::IsFinite(Number)) return false;
			Bytes += LexToString(Number).Len();
			break;
		}
		case EJson::Boolean: Bytes += 5; break;
		case EJson::Null: Bytes += 4; break;
		default: return false;
		}
		if (Bytes > ByteLimit) return false;
	}
	return true;
}

bool RawPreflight(const FString& Json)
{
	if (!NeoStackNativeChat::IsNativeJsonArgumentSafe(Json, MaxRecordBytes) || !BoundedString(Json, MaxRecordBytes)) return false;
	int32 Tokens = 0;
	bool InString = false, Escaped = false, InScalar = false;
	for (const TCHAR Character : Json)
	{
		if (InString)
		{
			if (Escaped) Escaped = false;
			else if (Character == TEXT('\\')) Escaped = true;
			else if (Character == TEXT('"')) InString = false;
			continue;
		}
		if (Character == TEXT('"')) { InString = true; InScalar = false; ++Tokens; }
		else if (Character == TEXT('{') || Character == TEXT('[')) { InScalar = false; ++Tokens; }
		else if (Character == TEXT(',') || Character == TEXT(':') || Character == TEXT('}') || Character == TEXT(']') || FChar::IsWhitespace(Character)) InScalar = false;
		else if (!InScalar) { InScalar = true; ++Tokens; }
		if (Tokens > MaxNodes) return false;
	}
	return true;
}

// Preserve the integer spelling before UE's DOM converts numbers to double.
// The host writes unsigned decimal seq/ts; accepting fractions/exponents here
// could turn a rounded raw number into a different, apparently valid identity.
bool ExactRawEnvelope(const FString& Json)
{
	const auto Reader = TJsonReaderFactory<>::Create(Json);
	EJsonNotation Notation;
	int32 Depth = 0;
	uint8 Seen = 0;
	while (Reader->ReadNext(Notation))
	{
		if (Notation == EJsonNotation::Error) return false;
		const bool bEnd = Notation == EJsonNotation::ObjectEnd || Notation == EJsonNotation::ArrayEnd;
		if (Depth == 1 && !bEnd)
		{
			const FString& Key = Reader->GetIdentifier();
			const uint8 Field = Key.Equals(TEXT("seq"), ESearchCase::CaseSensitive) ? 1
				: Key.Equals(TEXT("ts"), ESearchCase::CaseSensitive) ? 2
				: Key.Equals(TEXT("kind"), ESearchCase::CaseSensitive) ? 4
				: Key.Equals(TEXT("payload"), ESearchCase::CaseSensitive) ? 8 : 0;
			if (!Field || (Seen & Field)) return false;
			Seen |= Field;
			if (Field <= 2)
			{
				if (Notation != EJsonNotation::Number) return false;
				const FString Number(Reader->GetValueAsNumberString());
				if (Number.IsEmpty() || Number.Len() > 16) return false;
				uint64 Value = 0;
				for (const TCHAR Digit : Number)
				{
					if (Digit < TEXT('0') || Digit > TEXT('9')) return false;
					const uint64 Unit = Digit - TEXT('0');
					if (Value > (MaxExactInteger - Unit) / 10) return false;
					Value = Value * 10 + Unit;
				}
			}
		}
		if (bEnd) --Depth;
		else if (Notation == EJsonNotation::ObjectStart || Notation == EJsonNotation::ArrayStart) ++Depth;
	}
	return Reader->GetErrorMessage().IsEmpty() && Depth == 0 && Seen == 15;
}

bool SerializePayload(const TSharedPtr<FJsonObject>& Payload, FString& Json)
{
	const auto Writer = TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>::Create(&Json);
	return FJsonSerializer::Serialize(Payload.ToSharedRef(), Writer) && Json.Len() <= MaxPayloadBytes
		&& FTCHARToUTF8(*Json).Length() <= MaxPayloadBytes;
}

bool DecodePrompt(const TSharedPtr<FJsonObject>& Payload, FDecodedRecord& Result, FString& Error)
{
	FDecodedPrompt Prompt;
	if (!MakeLegacyMessageOrigin(Result.Journal, EACPMessageRole::User, Prompt.Origin, Error)) return false;
	if (Payload->HasField(TEXT("presentation")))
	{
		// Presentation v1 owns its command contract (128 UTF16 units, including
		// whitespace). A conservative byte preflight must not replace that contract
		// with the different legacy transport identifier rules. Parse checks the
		// exact captured command length and equality below.
		if (!StringField(*Payload, TEXT("commandId"), 128 * 4, Prompt.CommandId)) return false;
		if (Payload->HasField(TEXT("turnId")) && (!StringField(*Payload, TEXT("turnId"), 128 * 4, Prompt.TurnId)
			|| Prompt.TurnId.IsEmpty())) return false;
	}
	else if (!OptionalIdentifier(*Payload, TEXT("commandId"), Prompt.CommandId)
		|| !OptionalIdentifier(*Payload, TEXT("turnId"), Prompt.TurnId)) return false;
	if (Payload->HasField(TEXT("type")))
	{
		FString Type;
		if (!StringField(*Payload, TEXT("type"), 64, Type) || !Type.Equals(TEXT("prompt"), ESearchCase::CaseSensitive)) return false;
	}
	const TArray<TSharedPtr<FJsonValue>>* Content = nullptr;
	if (!Payload->TryGetArrayField(TEXT("content"), Content) || !Content) return false;
	bool Omitted = false;
	if (Payload->HasField(TEXT("providerContentOmitted")))
	{
		if (!Payload->HasTypedField<EJson::Boolean>(TEXT("providerContentOmitted"))) return false;
		Omitted = Payload->GetBoolField(TEXT("providerContentOmitted"));
	}
	if (Payload->HasField(TEXT("presentation")))
	{
		const TSharedPtr<FJsonObject>* Presentation = nullptr;
		if (Prompt.CommandId.IsEmpty() || !Payload->TryGetObjectField(TEXT("presentation"), Presentation) || !Presentation
			|| !NeoStackPromptPresentation::Parse(*Presentation, Prompt.CommandId, Prompt.Presentation, Error)) return false;
		Prompt.Origin.MessageId = Prompt.Presentation->MessageId;
		Prompt.Origin.Timestamp = Prompt.Presentation->Timestamp;
		Prompt.Origin.TimestampConvention = ETimestampConvention::UnrealLocalWallV1;
		Prompt.Origin.IdentitySource = EIdentitySource::CapturedPresentationV1;
		Prompt.DisplayText = Prompt.Presentation->DisplayText;
		Prompt.bStandaloneTextPrompt = Prompt.Presentation->bStandaloneTextPrompt;
		Prompt.bHasNonTextContent = !Prompt.Presentation->Attachments.IsEmpty();
	}
	else Prompt.bDisplayTextIsProviderProjection = true;
	if (Omitted)
	{
		if (!Prompt.Presentation || !Content->IsEmpty() || !Prompt.CommandId.Equals(Prompt.TurnId, ESearchCase::CaseSensitive)) return false;
		Result.Availability = EAvailability::ProviderContentOmitted;
	}
	for (const auto& Entry : *Content)
	{
		if (!Entry || Entry->Type != EJson::Object) return false;
		const auto Block = Entry->AsObject();
		FString Type;
		if (!Block || !StringField(*Block, TEXT("type"), 64, Type) || Type.IsEmpty()) return false;
		if (Type.Equals(TEXT("text"), ESearchCase::CaseSensitive))
		{
			// A captured display envelope is authoritative; do not flatten or copy
			// potentially large provider instructions into its user-facing message.
			if (!Block->HasTypedField<EJson::String>(TEXT("text"))) return false;
			if (!Prompt.Presentation)
			{
				FString Text;
				if (!StringField(*Block, TEXT("text"), MaxPayloadBytes, Text)) return false;
				if (!Text.IsEmpty())
				{
					if (Prompt.DisplayText.Len() + Text.Len() + 1 > MaxPayloadBytes) return false;
					if (!Prompt.DisplayText.IsEmpty()) Prompt.DisplayText += TEXT("\n");
					Prompt.DisplayText += Text;
				}
			}
		}
		else Prompt.bHasNonTextContent = true;
	}
	if (Prompt.bStandaloneTextPrompt && Prompt.bHasNonTextContent) return false;
	Result.Prompt = MoveTemp(Prompt);
	return true;
}
}

bool IsBoundedPayload(const FJsonObject& Payload)
{
	return WithinDomBudget(Payload, MaxPayloadBytes);
}

bool MakeLegacyMessageOrigin(const FJournalOrigin& Journal, EACPMessageRole Role, FMessageOrigin& Out, FString& Error)
{
	Out = {};
	Error = DecodeError;
	const TCHAR* RoleName = Role == EACPMessageRole::User ? TEXT("user") : Role == EACPMessageRole::Assistant ? TEXT("assistant")
		: Role == EACPMessageRole::System ? TEXT("system") : nullptr;
	FDateTime Time;
	if (!RoleName || !Identifier(Journal.SessionId, 200) || Journal.Sequence > MaxExactInteger
		|| Journal.UnixMilliseconds > MaxExactInteger || !EventTime(Journal.UnixMilliseconds, Time)) return false;
	const FTCHARToUTF8 SessionUtf8(*Journal.SessionId);
	const FString Name = FString::Printf(TEXT("neostack-replay-origin-v1\n%d:%s\n%llu\n%s"),
		SessionUtf8.Length(), *Journal.SessionId, static_cast<unsigned long long>(Journal.Sequence), RoleName);
	const FTCHARToUTF8 NameUtf8(*Name);
	// Fixed namespace bytes in RFC/network order. Never hash native FGuid memory.
	static constexpr uint8 Namespace[] = {0xd3,0x38,0x18,0xf4,0xc5,0x0e,0x59,0x19,0x9f,0x77,0x6e,0x2d,0x86,0x6b,0xad,0xe7};
	FSHA1 Hash;
	Hash.Update(Namespace, sizeof(Namespace));
	Hash.Update(reinterpret_cast<const uint8*>(NameUtf8.Get()), NameUtf8.Length());
	Hash.Final();
	uint8 Digest[FSHA1::DigestSize]; Hash.GetHash(Digest);
	Digest[6] = (Digest[6] & 0x0f) | 0x50;
	Digest[8] = (Digest[8] & 0x3f) | 0x80;
	const auto Word = [&Digest](int32 Index)
	{
		return (uint32(Digest[Index]) << 24) | (uint32(Digest[Index + 1]) << 16) | (uint32(Digest[Index + 2]) << 8) | uint32(Digest[Index + 3]);
	};
	Out.MessageId = FGuid(Word(0), Word(4), Word(8), Word(12));
	Out.Timestamp = Time;
	Error.Reset();
	return true;
}

bool DecodeRecord(const FString& SessionId, const TSharedPtr<FJsonObject>& Record, FDecodedRecord& Out, FString& Error)
{
	Out = {};
	Error = DecodeError;
	if (!Record || Record->Values.Num() != 4 || !Identifier(SessionId, 200)) return false;
	for (const auto& Pair : Record->Values)
	{
		const FStringView Key(*Pair.Key, Pair.Key.Len());
		if (!Key.Equals(TEXT("seq"), ESearchCase::CaseSensitive) && !Key.Equals(TEXT("ts"), ESearchCase::CaseSensitive)
			&& !Key.Equals(TEXT("kind"), ESearchCase::CaseSensitive) && !Key.Equals(TEXT("payload"), ESearchCase::CaseSensitive)) return false;
	}
	if (!WithinDomBudget(*Record)) return false;
	FDecodedRecord Result;
	Result.Journal.SessionId = SessionId;
	FString Kind;
	const TSharedPtr<FJsonObject>* Payload = nullptr;
	if (!ExactInteger(*Record, TEXT("seq"), Result.Journal.Sequence) || !ExactInteger(*Record, TEXT("ts"), Result.Journal.UnixMilliseconds)
		|| !EventTime(Result.Journal.UnixMilliseconds, Result.Journal.EventTime) || !StringField(*Record, TEXT("kind"), 32, Kind)
		|| !ReadKind(Kind, Result.Kind) || !Record->TryGetObjectField(TEXT("payload"), Payload) || !Payload || !*Payload) return false;
	FString PayloadJson;
	if (!SerializePayload(*Payload, PayloadJson)) return false;
	if (Result.Kind == ERecordKind::Prompt)
	{
		if (!DecodePrompt(*Payload, Result, Error)) { Error = DecodeError; return false; }
	}
	else
	{
		if (Result.Kind == ERecordKind::Meta && (*Payload)->HasField(TEXT("type")))
		{
			FString Type;
			if (!StringField(**Payload, TEXT("type"), 128, Type)) return false;
			if (Type.Equals(TEXT("neostackRecordOmitted"), ESearchCase::CaseSensitive))
			{
				FString OmittedKind;
				ERecordKind ParsedKind;
				if (!StringField(**Payload, TEXT("omittedKind"), 32, OmittedKind) || !ReadKind(OmittedKind, ParsedKind)) return false;
				Result.Availability = EAvailability::RecordOmitted;
				Result.OmittedKind = ParsedKind;
				if (ParsedKind == ERecordKind::Prompt)
				{
					FDecodedPrompt Prompt;
					if (!MakeLegacyMessageOrigin(Result.Journal, EACPMessageRole::User, Prompt.Origin, Error)) return false;
					Result.Prompt = MoveTemp(Prompt); // Explicit boundary; content cannot be reconstructed.
				}
			}
		}
		Result.OtherPayloadJson = MoveTemp(PayloadJson);
	}
	Out = MoveTemp(Result);
	Error.Reset();
	return true;
}

bool DecodeJson(const FString& SessionId, const FString& RecordJson, FDecodedRecord& Out, FString& Error)
{
	Out = {};
	Error = DecodeError;
	if (!RawPreflight(RecordJson) || !ExactRawEnvelope(RecordJson)) return false;
	TSharedPtr<FJsonObject> Record;
	return FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(RecordJson), Record) && DecodeRecord(SessionId, Record, Out, Error);
}
}
