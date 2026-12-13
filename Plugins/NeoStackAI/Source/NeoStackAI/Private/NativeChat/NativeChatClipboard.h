// Copyright 2026 Betide Studio. All Rights Reserved.
#pragma once
#include "CoreMinimal.h"
#include "Misc/ScopeExit.h"

namespace NeoStackNativeChat
{
// One explicit, bounded copy through the platform's checked API. No clipboard
// reads, shell processes, retries or success inferred from a void engine call.
// Windows and Mac have checked writers. Availability means an implementation
// exists, not that the OS will accept this copy or another app received it.
enum class ENativeClipboardCapability : uint8 { CheckedWriter, Unavailable };
ENativeClipboardCapability NativeClipboardCapability();
bool TryCopyNativeText(const FString& Text);

namespace ClipboardPrivate
{
constexpr int32 MaxTextCharacters = 8192;

inline bool ValidText(const FString& Text)
{
	if (Text.IsEmpty() || Text.Len() > MaxTextCharacters) return false;
	for (int32 Index = 0; Index < Text.Len(); ++Index)
	{
		const uint32 C = uint32(Text[Index]);
		if (C == 0) return false;
		if (C >= 0xd800 && C <= 0xdbff)
		{
			if (++Index >= Text.Len()) return false;
			const uint32 Low = uint32(Text[Index]);
			if (Low < 0xdc00 || Low > 0xdfff) return false;
		}
		else if (C >= 0xdc00 && C <= 0xdfff) return false;
	}
	return true;
}

// Cocoa prepares all item/string objects before claiming/clearing the shared
// pasteboard. The concrete adapter catches Objective-C exceptions at its edge.
template <typename TOps>
bool TryCopyStagedText(const FString& Text, TOps& Ops)
{
	return ValidText(Text) && Ops.Prepare(Text) && Ops.Claim() && Ops.Publish();
}

// Small injected OS boundary, shared by the production Windows adapter and
// ownership/failure tests. No timer, retries, clipboard reads or text logging.
template <typename TOps>
bool TryCopyText(const FString& Text, TOps& Ops)
{
	if (!ValidText(Text) || !Ops.HasOwner()) return false;
	const SIZE_T Bytes = SIZE_T(Text.Len() + 1) * sizeof(TCHAR);
	void* Memory = Ops.Allocate(Bytes);
	if (!Memory) return false;
	bool bTransferred = false;
	ON_SCOPE_EXIT { if (!bTransferred) Ops.Free(Memory); };
	void* Data = Ops.Lock(Memory);
	if (!Data) return false;
	FMemory::Memcpy(Data, *Text, Bytes);
	if (!Ops.Unlock(Memory)) return false;
	// Prepare all bytes before acquiring/emptying the clipboard. A busy clipboard
	// is left unchanged. EmptyClipboard/SetClipboardData cannot be made atomic;
	// a publish failure may leave it empty, and must report failure honestly.
	if (!Ops.Open()) return false;
	bool bOpened = true;
	ON_SCOPE_EXIT { if (bOpened) Ops.Close(); };
	if (!Ops.Empty() || !Ops.Publish(Memory)) return false;
	bTransferred = true; // OS owns the allocation even if Close later fails.
	bOpened = false;
	return Ops.Close();
}
}
}
