// Copyright 2026 Betide Studio. All Rights Reserved.
#pragma once
#include "CoreMinimal.h"
#include "HAL/CriticalSection.h"
#include "Serialization/Archive.h"
namespace NeoStackProjectIndex
{
// HTTP's stream contract serializes callbacks, but this mutex also makes result
// transfer and fixture races explicit. No UObject or request capture is owned.
class FEmbeddingReceiveBuffer
{
public:
	explicit FEmbeddingReceiveBuffer(int32 InLimit = 32 * 1024 * 1024) : Limit(InLimit) {}
	bool Append(const void* Data, int64 Size);
	TArray<uint8> Extract();
	bool DidOverflow() const;
private:
	mutable FCriticalSection Mutex;
	TArray<uint8> Bytes;
	int32 Limit;
	bool bOverflow = false;
};
using FEmbeddingReceiveBufferRef = TSharedRef<FEmbeddingReceiveBuffer, ESPMode::ThreadSafe>;
TSharedRef<FArchive> MakeEmbeddingReceiveArchive(FEmbeddingReceiveBufferRef Buffer);
}
