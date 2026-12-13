// Copyright 2026 Betide Studio. All Rights Reserved.
#include "NativeChat/NativeChatMatchedDigest.h"
#if WITH_DEV_AUTOMATION_TESTS
#define UI UI_ST
THIRD_PARTY_INCLUDES_START
#include <openssl/sha.h>
THIRD_PARTY_INCLUDES_END
#undef UI

namespace NeoStackNativeChat
{
namespace
{
constexpr int64 MaxDigestBytes = 32 * 1024 * 1024;
class FEncoder
{
public:
	FEncoder() { SHA256_Init(&State); }
	bool Add(const FString& Value, bool bSource = false)
	{
		if (!bValid || Value.Len() > 16 * 1024 * 1024) return bValid = false;
		// UTF-8 replacement of an unpaired surrogate would lose exact source
		// identity. Reject it rather than hashing two distinct malformed strings alike.
		for (int32 Index = 0; Index < Value.Len(); ++Index)
		{
			const uint32 Unit = uint32(Value[Index]);
			if (Unit >= 0xD800 && Unit <= 0xDBFF)
			{
				if (++Index >= Value.Len() || uint32(Value[Index]) < 0xDC00 || uint32(Value[Index]) > 0xDFFF) return bValid = false;
			}
			else if (Unit >= 0xDC00 && Unit <= 0xDFFF) return bValid = false;
		}
		FTCHARToUTF8 Bytes(*Value, Value.Len());
		const FString Length = FString::Printf(TEXT("%d:"), Bytes.Length());
		FTCHARToUTF8 Prefix(*Length);
		if (EncodedBytes + Prefix.Length() + Bytes.Length() > MaxDigestBytes) return bValid = false;
		SHA256_Update(&State, Prefix.Get(), Prefix.Length());
		SHA256_Update(&State, Bytes.Get(), Bytes.Length());
		EncodedBytes += Prefix.Length() + Bytes.Length();
		if (bSource) SourceCharacters += Value.Len();
		return true;
	}
	FString Finish()
	{
		if (!bValid) return {};
		uint8 Bytes[SHA256_DIGEST_LENGTH]; SHA256_Final(Bytes, &State);
		FString Hex; Hex.Reserve(SHA256_DIGEST_LENGTH * 2);
		for (uint8 Byte : Bytes) Hex += FString::Printf(TEXT("%02x"), Byte);
		return Hex;
	}
	bool bValid = true;
	int64 EncodedBytes = 0, SourceCharacters = 0;
private:
	SHA256_CTX State;
};
const TCHAR* BlockType(EACPContentBlockType Type)
{
	switch (Type)
	{
	case EACPContentBlockType::Text: return TEXT("text");
	case EACPContentBlockType::Thought: return TEXT("thought");
	case EACPContentBlockType::ToolCall: return TEXT("tool_call");
	case EACPContentBlockType::ToolResult: return TEXT("tool_result");
	default: return nullptr;
	}
}
}
FMatchedTranscriptDigest BuildMatchedTranscriptDigest(const TArray<FACPChatMessage>& Messages,
	bool bNormalizeStreaming, const TArray<FString>* FinalChunks)
{
	FMatchedTranscriptDigest Result;
	if (Messages.IsEmpty() || Messages.Num() > 10000 || (FinalChunks && FinalChunks->Num() != 80)) return Result;
	FEncoder Encoder;
	Encoder.Add(TEXT("neostack-transcript-digest-v1")); Encoder.Add(FString::FromInt(Messages.Num()));
	TSet<FGuid> Ids;
	for (int32 Index = 0; Index < Messages.Num(); ++Index)
	{
		const auto& Message = Messages[Index];
		if (!Message.MessageId.IsValid() || Ids.Contains(Message.MessageId) || Message.ContentBlocks.IsEmpty()
			|| Message.ContentBlocks.Num() > 32 || (Message.Role != EACPMessageRole::User && Message.Role != EACPMessageRole::Assistant)) return Result;
		Ids.Add(Message.MessageId);
		Encoder.Add(Message.MessageId.ToString(EGuidFormats::DigitsWithHyphensLower));
		Encoder.Add(Message.Role == EACPMessageRole::User ? TEXT("user") : TEXT("assistant"));
		Encoder.Add(Message.Timestamp.ToIso8601());
		Encoder.Add(!bNormalizeStreaming && Message.bIsStreaming ? TEXT("1") : TEXT("0"));
		Encoder.Add(FString::FromInt(Message.ContentBlocks.Num()));
		for (int32 Part = 0; Part < Message.ContentBlocks.Num(); ++Part)
		{
			const auto& Block = Message.ContentBlocks[Part]; const TCHAR* Type = BlockType(Block.Type);
			if (!Type) return Result;
			Encoder.Add(Type);
			if (FinalChunks && Index == Messages.Num() - 1 && Part == Message.ContentBlocks.Num() - 1)
			{
				if (Block.Type != EACPContentBlockType::Text) return Result;
				FString Final = Block.Text;
				for (const FString& Chunk : *FinalChunks)
				{
					if (Chunk.IsEmpty() || Chunk.Len() > 16384 || Final.Len() + Chunk.Len() > 16 * 1024 * 1024) return Result;
					Final += Chunk;
				}
				Encoder.Add(Final, true);
			}
			else Encoder.Add(Block.Text, true);
			Encoder.Add(!bNormalizeStreaming && Block.bIsStreaming ? TEXT("1") : TEXT("0"));
			Encoder.Add(Block.ToolCallId, true); Encoder.Add(Block.ToolName, true);
			Encoder.Add(Block.ToolArguments, true); Encoder.Add(Block.ToolResultContent, true);
			Encoder.Add(Block.bToolSuccess ? TEXT("1") : TEXT("0"));
			++Result.BlockCount;
		}
		if (!Encoder.bValid) return {};
	}
	Result.Sha256 = Encoder.Finish(); Result.bValid = !Result.Sha256.IsEmpty();
	Result.MessageCount = Messages.Num(); Result.EncodedBytes = Encoder.EncodedBytes;
	Result.SourceUtf16Characters = Encoder.SourceCharacters;
	return Result;
}
bool EqualMatchedTranscriptDigest(const FMatchedTranscriptDigest& A, const FMatchedTranscriptDigest& B)
{
	return A.bValid && B.bValid && A.MessageCount == B.MessageCount && A.BlockCount == B.BlockCount
		&& A.EncodedBytes == B.EncodedBytes && A.SourceUtf16Characters == B.SourceUtf16Characters
		&& A.Sha256.Equals(B.Sha256, ESearchCase::CaseSensitive);
}
}
#endif
