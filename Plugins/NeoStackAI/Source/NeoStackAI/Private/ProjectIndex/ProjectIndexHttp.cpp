// Copyright 2026 Betide Studio. All Rights Reserved.
#include "ProjectIndex/ProjectIndexHttp.h"
#include "Misc/ScopeLock.h"
namespace NeoStackProjectIndex
{
bool FEmbeddingReceiveBuffer::Append(const void* Data, int64 Size)
{
	FScopeLock Lock(&Mutex);
	if (bOverflow || Size < 0 || Size > static_cast<int64>(Limit) - Bytes.Num() || (Size > 0 && !Data)) { bOverflow = true; return false; }
	if (Size) Bytes.Append(static_cast<const uint8*>(Data), static_cast<int32>(Size));
	return true;
}
TArray<uint8> FEmbeddingReceiveBuffer::Extract() { FScopeLock Lock(&Mutex); return MoveTemp(Bytes); }
bool FEmbeddingReceiveBuffer::DidOverflow() const { FScopeLock Lock(&Mutex); return bOverflow; }
namespace
{
class FEmbeddingReceiveArchive final : public FArchive
{
public:
	explicit FEmbeddingReceiveArchive(FEmbeddingReceiveBufferRef InBuffer) : Buffer(MoveTemp(InBuffer)) { SetIsSaving(true); }
	void Serialize(void* Data, int64 Length) override { if (!Buffer->Append(Data, Length)) SetError(); }
private:
	FEmbeddingReceiveBufferRef Buffer;
};
}
TSharedRef<FArchive> MakeEmbeddingReceiveArchive(FEmbeddingReceiveBufferRef Buffer) { return MakeShared<FEmbeddingReceiveArchive>(MoveTemp(Buffer)); }
}
