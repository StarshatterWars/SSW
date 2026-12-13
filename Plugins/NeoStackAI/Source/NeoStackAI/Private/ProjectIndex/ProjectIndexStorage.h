// Copyright 2026 Betide Studio. All Rights Reserved.
#pragma once
#include "ProjectIndexTypes.h"

namespace NeoStackProjectIndex
{
// Worker-only I/O. Current generations are immutable; the manifest is the sole
// commit point. Revision comparisons are serialized across cooperating editors.
FIndexReadResult ReadIndex(const FString& Root, TFunctionRef<bool()> IsCancelled);
FIndexWriteResult PublishIndex(const FString& Root, const FIndexData& Data, const FString& ExpectedRevision,
 TFunctionRef<bool()> IsCancelled, TFunctionRef<bool()> TryBeginCommit);
FIndexWriteResult ClearIndex(const FString& Root, const FString& ExpectedRevision, TFunctionRef<bool()> TryBeginCommit);
FEmbeddingResult ValidateEmbeddingResponse(const FString& Json, int32 ExpectedCount, int32 Dimensions);
#if WITH_DEV_AUTOMATION_TESTS
enum class EIndexStorageFailure : uint8 { None, Metadata, Vectors, Manifest, ClearFiles };
void SetIndexStorageFailureForTest(EIndexStorageFailure Failure);
#endif
}
