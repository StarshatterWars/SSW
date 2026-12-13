// Copyright 2026 Betide Studio. All Rights Reserved.
#include "NativeChat/NativeChatMatchedPerformanceData.h"
#if WITH_DEV_AUTOMATION_TESTS
#include "NativeChat/NativeChatJson.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "HAL/PlatformFileManager.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#define UI UI_ST
THIRD_PARTY_INCLUDES_START
#include <openssl/sha.h>
THIRD_PARTY_INCLUDES_END
#undef UI

namespace NeoStackNativeChat
{
namespace MatchedPerformanceDataPrivate
{
bool String(const FJsonObject& Object, const TCHAR* Key, FString& Out, int32 Max = 65536)
{
	return Object.HasTypedField<EJson::String>(Key) && Object.TryGetStringField(Key, Out) && Out.Len() <= Max;
}
bool Boolean(const FJsonObject& Object, const TCHAR* Key, bool& Out)
{
	return Object.HasTypedField<EJson::Boolean>(Key) && Object.TryGetBoolField(Key, Out);
}
bool Integer(const FJsonObject& Object, const TCHAR* Key, int32& Out)
{
	double Value = 0;
	if (!Object.HasTypedField<EJson::Number>(Key) || !Object.TryGetNumberField(Key, Value)
		|| !FMath::IsFinite(Value) || Value < 0 || Value > MAX_int32 || FMath::FloorToDouble(Value) != Value) return false;
	Out = static_cast<int32>(Value); return true;
}

}
const FMatchedPerformanceProfile* FindMatchedPerformanceProfile(const FString& Name)
{
	static const FMatchedPerformanceProfile Profiles[] = {
		{TEXT("mixed100-v1"), TEXT("Fixtures/native-web-chat-v1.json"), TEXT("2282fbab65a2abade6e8e668c7083197978b74000ce0f0f2b1080679ca9f6701"), 100, 1024 * 1024, 65536},
		{TEXT("long1000-v1"), TEXT("GeneratedMatched/long1000-v1.json"), TEXT("359b9461b79f37939df8f62bd49601f9bf505b99e2e8f6d8ab692111fdc0a8a6"), 1000, 16 * 1024 * 1024, 65536},
		{TEXT("long10000-v1"), TEXT("GeneratedMatched/long10000-v1.json"), TEXT("72265656ff5f6eb7b1713f21a32b75d22111b036792b48e93535c4838b71976f"), 10000, 16 * 1024 * 1024, 65536},
		{TEXT("answer4mib-v1"), TEXT("GeneratedMatched/answer4mib-v1.json"), TEXT("2430c8661b6b4189c223cdd7f159fdf5632cd446ae80001d7fca74df109fff45"), 100, 16 * 1024 * 1024, 4 * 1024 * 1024},
		{TEXT("mixed100-prose-v2"), TEXT("GeneratedMatched/mixed100-prose-v2.json"), TEXT("d910702aa4041bf8f95a1c588aba6aa727e7a20bc20ff52b0b95cbc23a745a04"), 100, 16 * 1024 * 1024, 65536},
		{TEXT("long1000-prose-v2"), TEXT("GeneratedMatched/long1000-prose-v2.json"), TEXT("13f70538efb496ea7b0c9137f8aef148e581b019c71c7f0c985df002bec78030"), 1000, 16 * 1024 * 1024, 65536},
		{TEXT("long10000-prose-v2"), TEXT("GeneratedMatched/long10000-prose-v2.json"), TEXT("3cbc2b099d386839929ced612544af04f2821aa2bf6357451938b90d4eeb8f8d"), 10000, 16 * 1024 * 1024, 65536},
		{TEXT("answer4mib-prose-v2"), TEXT("GeneratedMatched/answer4mib-prose-v2.json"), TEXT("f8b24f96edc6281be23198104671b68cb1ff067658763b0c5529c97139cd56ae"), 100, 16 * 1024 * 1024, 4 * 1024 * 1024}
	};
	for (const auto& Profile : Profiles) if (Name.Equals(Profile.Name, ESearchCase::CaseSensitive)) return &Profile;
	return nullptr;
}
FString MatchedPerformanceSha256(const TArray<uint8>& Bytes)
{
	uint8 Digest[SHA256_DIGEST_LENGTH];
	SHA256(Bytes.GetData(), static_cast<size_t>(Bytes.Num()), Digest);
	return BytesToHex(Digest, SHA256_DIGEST_LENGTH).ToLower();
}
FString MatchedPerformanceTextSha256(const FString& Text)
{
	FTCHARToUTF8 Encoded(*Text); uint8 Digest[SHA256_DIGEST_LENGTH];
	SHA256(reinterpret_cast<const uint8*>(Encoded.Get()), static_cast<size_t>(Encoded.Length()), Digest);
	return BytesToHex(Digest, SHA256_DIGEST_LENGTH).ToLower();
}
bool ReadMatchedPerformanceFile(const FString& Path, int64 MaxBytes, TArray<uint8>& Out, FString& Error)
{
	Out.Reset();
	auto& Platform = FPlatformFileManager::Get().GetPlatformFile();
	TUniquePtr<IFileHandle> Handle(Platform.OpenRead(*Path));
	const int64 Size = Handle ? Handle->Size() : -1;
	if (Size <= 0 || Size > MaxBytes || Size > MAX_int32)
	{ Error = TEXT("A diagnostic input file is missing, empty, or exceeds its byte limit."); return false; }
	Out.SetNumUninitialized(static_cast<int32>(Size));
	if (!Handle->Read(Out.GetData(), Size) || Handle->Size() != Size)
	{ Out.Reset(); Error = TEXT("A diagnostic input file changed or could not be read."); return false; }
	return true;
}

bool ParseMatchedPerformanceCorpus(const FString& Json, FMatchedPerformanceCorpus& Out, FString& Error, const FString& ProfileName)
{
	using namespace MatchedPerformanceDataPrivate;
	Out = {}; Error = TEXT("The performance corpus is malformed or exceeds its limits.");
	const auto* Profile = FindMatchedPerformanceProfile(ProfileName);
	if (!Profile) return false;
	TSharedPtr<FJsonObject> Root;
	if (!IsNativeJsonArgumentSafe(Json, Profile->MaxFileBytes)
		|| !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Json), Root) || !Root) return false;
	FString Format;
	const TSharedPtr<FJsonObject> *Corpus = nullptr, *Expected = nullptr;
	const TArray<TSharedPtr<FJsonValue>> *Messages = nullptr, *Updates = nullptr;
	if (!String(*Root, TEXT("format"), Format) || Format != TEXT("neostack-matched-chat-v1")
		|| !Root->TryGetObjectField(TEXT("corpus"), Corpus) || !Corpus || !*Corpus
		|| !Root->TryGetObjectField(TEXT("expected"), Expected) || !Expected || !*Expected
		|| !Root->TryGetArrayField(TEXT("updates"), Updates) || !Updates || Updates->Num() != 80
		|| !(*Corpus)->TryGetArrayField(TEXT("messages"), Messages) || !Messages || Messages->Num() != Profile->MessageCount) return false;
	FMatchedPerformanceCorpus Parsed;
	int32 Version = 0, ExpectedCount = 0;
	if (!Integer(**Corpus, TEXT("version"), Version) || Version != 1
		|| !String(**Corpus, TEXT("corpusId"), Parsed.CorpusId, 128) || Parsed.CorpusId.IsEmpty()
		|| (ProfileName != TEXT("mixed100-v1") && !Parsed.CorpusId.Equals(ProfileName, ESearchCase::CaseSensitive))
		|| !String(**Corpus, TEXT("sessionId"), Parsed.SessionId, 128) || Parsed.SessionId.IsEmpty()
		|| !Integer(**Expected, TEXT("messageCount"), ExpectedCount) || ExpectedCount != Profile->MessageCount
		|| !Integer(**Expected, TEXT("finalTextUtf16Characters"), Parsed.FinalTextCharacters)
		|| !String(**Expected, TEXT("finalTextUtf8Sha256"), Parsed.FinalTextSha256, 64) || Parsed.FinalTextSha256.Len() != 64) return false;
	TSet<FGuid> Ids;
	for (const auto& Value : *Messages)
	{
		if (!Value || Value->Type != EJson::Object || !Value->AsObject()) return false;
		const auto Object = Value->AsObject(); FACPChatMessage Message; FString Id, Role, Timestamp;
		const TArray<TSharedPtr<FJsonValue>>* Blocks = nullptr;
		if (!String(*Object, TEXT("messageId"), Id, 64) || !FGuid::ParseExact(Id, EGuidFormats::DigitsWithHyphens, Message.MessageId)
			|| !Message.MessageId.IsValid() || Ids.Contains(Message.MessageId) || !String(*Object, TEXT("role"), Role, 16)
			|| (Role != TEXT("user") && Role != TEXT("assistant")) || !Boolean(*Object, TEXT("isStreaming"), Message.bIsStreaming)
			|| !String(*Object, TEXT("timestamp"), Timestamp, 64) || !FDateTime::ParseIso8601(*Timestamp, Message.Timestamp)
			|| !Object->TryGetArrayField(TEXT("contentBlocks"), Blocks) || !Blocks || Blocks->IsEmpty() || Blocks->Num() > 32) return false;
		Ids.Add(Message.MessageId); Message.Role = Role == TEXT("user") ? EACPMessageRole::User : EACPMessageRole::Assistant;
		for (const auto& BlockValue : *Blocks)
		{
			if (!BlockValue || BlockValue->Type != EJson::Object || !BlockValue->AsObject()) return false;
			const auto BlockObject = BlockValue->AsObject(); FACPContentBlock Block; FString Type;
			if (!String(*BlockObject, TEXT("type"), Type, 16) || !String(*BlockObject, TEXT("text"), Block.Text, Profile->MaxTextCharacters)
				|| !Boolean(*BlockObject, TEXT("isStreaming"), Block.bIsStreaming)) return false;
			if (Type == TEXT("text")) Block.Type = EACPContentBlockType::Text;
			else if (Type == TEXT("thought")) Block.Type = EACPContentBlockType::Thought;
			else if (Type == TEXT("tool_call")) Block.Type = EACPContentBlockType::ToolCall;
			else if (Type == TEXT("tool_result")) Block.Type = EACPContentBlockType::ToolResult;
			else return false;
			const TPair<const TCHAR*, FString*> Fields[] = {{TEXT("toolCallId"), &Block.ToolCallId},
				{TEXT("toolName"), &Block.ToolName}, {TEXT("toolArguments"), &Block.ToolArguments}, {TEXT("toolResult"), &Block.ToolResultContent}};
			for (const auto& Pair : Fields)
				if (BlockObject->HasField(Pair.Key) && !String(*BlockObject, Pair.Key, *Pair.Value)) return false;
			if (BlockObject->HasField(TEXT("toolSuccess")) && !Boolean(*BlockObject, TEXT("toolSuccess"), Block.bToolSuccess)) return false;
			Block.Timestamp = Message.Timestamp; Message.ContentBlocks.Add(MoveTemp(Block));
		}
		Parsed.Messages.Add(MoveTemp(Message));
	}
	FString FinalId;
	if (!String(**Expected, TEXT("finalMessageId"), FinalId, 64)
		|| Parsed.Messages.Last().MessageId.ToString(EGuidFormats::DigitsWithHyphensLower) != FinalId
		|| Parsed.Messages.Last().Role != EACPMessageRole::Assistant
		|| Parsed.Messages.Last().ContentBlocks.Last().Type != EACPContentBlockType::Text) return false;
	FString FinalText = Parsed.Messages.Last().ContentBlocks.Last().Text;
	for (int32 Index = 0; Index < Updates->Num(); ++Index)
	{
		const auto& Value = (*Updates)[Index];
		if (!Value || Value->Type != EJson::Object || !Value->AsObject()) return false;
		const auto Object = Value->AsObject(); int32 Sequence = 0; const TSharedPtr<FJsonObject>* Update = nullptr; FString Type, Text;
		if (!Integer(*Object, TEXT("sequence"), Sequence) || Sequence != Index + 1
			|| !Object->TryGetObjectField(TEXT("update"), Update) || !Update || !*Update
			|| !String(**Update, TEXT("type"), Type, 32) || Type != TEXT("text_chunk")
			|| !String(**Update, TEXT("text"), Text, 16384) || Text.IsEmpty()) return false;
		FinalText += Text; Parsed.Chunks.Add(MoveTemp(Text));
	}
	if (FinalText.Len() != Parsed.FinalTextCharacters || MatchedPerformanceTextSha256(FinalText) != Parsed.FinalTextSha256) return false;
	const auto Writer = TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>::Create(&Parsed.CorpusJson);
	FJsonSerializer::Serialize((*Corpus).ToSharedRef(), Writer);
	Out = MoveTemp(Parsed); Error.Reset(); return true;
}
}
#endif
