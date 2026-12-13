// Copyright 2026 Betide Studio. All Rights Reserved.
#pragma once
#include "CoreMinimal.h"

// Plain owned values only. Worker snapshots never borrow a UObject, widget or
// mutable manager array. Credentials belong only to explicitly admitted work.
namespace NeoStackProjectIndex
{
constexpr int32 MaxIndexDimensions = 16384;
constexpr int32 MaxIndexChunks = 65536;
constexpr int64 MaxIndexVectorValues = 64ll * 1024 * 1024;
constexpr int64 MaxIndexTextCharacters = 32ll * 1024 * 1024;
constexpr int64 MaxIndexSourceBytes = 8ll * 1024 * 1024;
constexpr int32 MaxIndexSources = 50000;
constexpr int32 EmbeddingBatchSize = 32;

struct FScope
{
	bool bBlueprints = true, bCppFiles = true, bAssets = true, bLevels = true, bConfig = false, bDocuments = true;
};
struct FSettings
{
	FString Provider = TEXT("openrouter"), EndpointUrl, ApiKey;
	FString Model = TEXT("google/gemini-embedding-001");
	int32 Dimensions = 768;
	bool bAutoIndex = false;
	FScope Scope;
};
struct FSettingsView
{
	uint64 SaveCompletionSerial = 0;
	bool bLastSaveSucceeded = false;
	FString Provider, EndpointUrl, Model, Revision, Error;
	int32 Dimensions = 768;
	bool bAutoIndex = false, bHasApiKey = false, bHasOpenRouterKey = false, bLoaded = false;
	FScope Scope;
};
enum class EKeyChange : uint8 { Keep, Replace, Clear };
struct FSettingsEdit
{
	FSettingsView Values;
	EKeyChange KeyChange = EKeyChange::Keep;
	FString NewKey;
};
struct FBreakdown
{
	int32 Blueprints = 0, CppFiles = 0, Assets = 0, Levels = 0, Config = 0, Documents = 0;
};
struct FStatus
{
	uint64 OperationSerial = 0, CompletionSerial = 0;
	bool bLastOperationSucceeded = false;
	FString State = TEXT("idle"), Phase, ErrorMessage, LastIndexedAt, EmbeddingModel;
	int32 TotalChunks = 0, IndexedChunks = 0, EmbeddingDimensions = 0, SourceCount = 0, SkippedSources = 0;
	int64 IndexSizeBytes = 0;
	bool bBusy = false, bCanCancel = false, bSettingsPending = false, bHasIndex = false;
	FBreakdown Breakdown;
};
struct FSource
{
	FString Path, Type, DiskPath;
	double Mtime = 0;
};
struct FChunk
{
	FString Id, SourcePath, SourceType, Text;
	int32 Offset = 0;
};
struct FFileRecord
{
	FString Hash, DiskPath, SourceType;
	double Mtime = 0;
	TArray<FString> ChunkIds;
};
struct FIndexData
{
	FString Generation, Model, BuiltAt, EmbeddingIdentity;
	int32 Dimensions = 0;
	TArray<FChunk> Chunks;
	TArray<float> Embeddings;
	TMap<FString, FFileRecord> Files;
};
struct FIndexReadResult
{
	bool bSuccess = false, bFound = false, bRequiresRebuild = false;
	FString Error, Revision;
	int64 SizeBytes = 0;
	FIndexData Data;
};
struct FIndexWriteResult
{
	bool bSuccess = false, bConflict = false, bCommitted = false;
	FString Error, Revision;
	int64 SizeBytes = 0;
};
struct FEmbeddingResult
{
	bool bSuccess = false;
	FString Error;
	TArray<float> Values;
};
}
