// Copyright 2026 Betide Studio. All Rights Reserved.
#pragma once
#include "CoreMinimal.h"
namespace NeoStackNativeChat
{
struct FNativeSearchContext
{
	FString Text, Highlight;
	int32 HitOffset = INDEX_NONE;
};
// Bounded, read-only presentation of an already matched source range. Offsets
// continue to address the immutable source, never a decorated assistant string.
FNativeSearchContext BuildNativeSearchContext(const FString& Source, int32 Offset, int32 Length);
}
