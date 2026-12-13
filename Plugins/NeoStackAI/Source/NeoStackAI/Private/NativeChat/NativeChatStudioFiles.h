// Copyright 2026 Betide Studio. All Rights Reserved.
#pragma once
#include "CoreMinimal.h"
#include "Dom/JsonObject.h"

namespace NeoStackNativeChat
{
constexpr int32 NativeStudioMaxFileBytes = 12 * 1024 * 1024;
constexpr int32 NativeStudioMaxPostBytes = 20 * 1024 * 1024;
enum class ENativeStudioFileKind : uint8 { None, Image, Audio };
struct FNativeStudioLocalFile
{
	FString Name, Mime;
	ENativeStudioFileKind Kind = ENativeStudioFileKind::None;
	TArray<uint8> Bytes;
};
using FNativeStudioFiles = TMap<FString, TSharedPtr<const FNativeStudioLocalFile, ESPMode::ThreadSafe>>;
struct FNativeStudioFileTarget
{
	FString Model, Field;
	uint64 Scope = 0, Generation = 0;
	ENativeStudioFileKind Kind = ENativeStudioFileKind::None;
};
struct FNativeStudioFileRead
{
	TSharedPtr<const FNativeStudioLocalFile, ESPMode::ThreadSafe> File;
	FText Error;
};
struct FNativeStudioPreparedUpload
{
	TArray<uint8> Utf8;
	FText Error;
};
// Only scalar fields explicitly advertising data URIs in the current gateway
// catalog are eligible. This does not infer capability from arbitrary names.
ENativeStudioFileKind NativeStudioFileKind(const FString& Model, const FString& Field, const FString& Type);
bool IsNativeStudioFilePath(const FString& Path, ENativeStudioFileKind Kind);
// Worker-only production calls; injectable cancellation also supports inert fixtures.
FNativeStudioFileRead ReadNativeStudioFile(const FString& Path, ENativeStudioFileKind Kind, TFunctionRef<bool()> Cancelled);
FNativeStudioPreparedUpload PrepareNativeStudioUpload(const FString& Model, const TSharedRef<FJsonObject>& Input,
	const FNativeStudioFiles& Files, TFunctionRef<bool()> Cancelled);
}
