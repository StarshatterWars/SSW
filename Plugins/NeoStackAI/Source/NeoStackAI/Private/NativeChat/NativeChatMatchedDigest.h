// Copyright 2026 Betide Studio. All Rights Reserved.
#pragma once
#include "CoreMinimal.h"
#include "ACPTypes.h"

#if WITH_DEV_AUTOMATION_TESTS
namespace NeoStackNativeChat
{
// Post-timing source proof. Never used from Tick/Paint or a measured observer.
// Every scalar is UTF-8 encoded as decimal-byte-length ':' bytes, in fixed order.
struct FMatchedTranscriptDigest
{
	bool bValid = false;
	FString Sha256;
	int32 MessageCount = 0, BlockCount = 0;
	int64 EncodedBytes = 0, SourceUtf16Characters = 0;
};
FMatchedTranscriptDigest BuildMatchedTranscriptDigest(const TArray<FACPChatMessage>& Messages,
	bool bNormalizeStreaming = false, const TArray<FString>* FinalChunks = nullptr);
bool EqualMatchedTranscriptDigest(const FMatchedTranscriptDigest& A, const FMatchedTranscriptDigest& B);
}
#endif
