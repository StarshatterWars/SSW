// Copyright 2026 Betide Studio. All Rights Reserved.
#pragma once
#include "CoreMinimal.h"

namespace NeoStackNativeChat
{
// Small value-only context at a bounded source segment's beginning. This is a
// conservative spacing classifier, not Markdown parsing or inline-style state.
// A container remains excluded through its lazy lines until a blank/block reset.
struct FNativeParagraphState
{
	bool bLineStart = true, bPlain = false, bContainer = false;
	TCHAR Fence = 0;
	int32 FenceLength = 0;
	bool operator==(const FNativeParagraphState& Other) const
	{
		return bLineStart == Other.bLineStart && bPlain == Other.bPlain && bContainer == Other.bContainer
			&& Fence == Other.Fence && FenceLength == Other.FenceLength;
	}
};
struct FNativeParagraphSegment
{
	FNativeParagraphState End;
	bool bContinuesBefore = false;
	uint64 InspectedCharacters = 0;
};
// Source is bounded by the document segment quota. The next segment determines
// whether this segment continues; no speculative lookahead/full source is held.
FNativeParagraphSegment InspectNativeParagraphSegment(FStringView Source, FNativeParagraphState Before);
}
