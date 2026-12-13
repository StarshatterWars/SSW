// Copyright 2026 Betide Studio. All Rights Reserved.
#pragma once
#include "CoreMinimal.h"
#include "ACPTypes.h"

#if WITH_DEV_AUTOMATION_TESTS
class FJsonObject;
namespace NeoStackNativeChat
{
struct FMatchedPerformanceProfile
{
	const TCHAR* Name; const TCHAR* FileName; const TCHAR* Sha256;
	int32 MessageCount, MaxFileBytes, MaxTextCharacters;
};
const FMatchedPerformanceProfile* FindMatchedPerformanceProfile(const FString& Name);
struct FMatchedPerformanceCorpus
{
	FString CorpusId, SessionId, CorpusJson, FileSha256, FinalTextSha256;
	int32 FinalTextCharacters = 0;
	TArray<FACPChatMessage> Messages;
	TArray<FString> Chunks;
};
bool ParseMatchedPerformanceCorpus(const FString& Json, FMatchedPerformanceCorpus& Out, FString& Error,
	const FString& Profile = TEXT("mixed100-v1"));
bool ReadMatchedPerformanceFile(const FString& Path, int64 MaxBytes, TArray<uint8>& Out, FString& Error);
FString MatchedPerformanceSha256(const TArray<uint8>& Bytes);
FString MatchedPerformanceTextSha256(const FString& Text);
}
#endif
