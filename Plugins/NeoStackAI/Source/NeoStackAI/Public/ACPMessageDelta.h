// Copyright 2026 Betide Studio. All Rights Reserved.
#pragma once

#include "CoreMinimal.h"
#include "ACPTypes.h"

// A cursor identifies an exact retained version, not just an index or length.
struct FACPMessageAppendCursor
{
	FGuid MessageId;
	uint64 Revision = 0;
	int32 PartIndex = INDEX_NONE;
	int32 SourceCharacters = 0;
};

// Issued only for a proven append to an existing final Text/Thought block.
// Other content and message metadata are unchanged between these revisions.
struct FACPMessageAppend
{
	static constexpr int32 MaxCharacters = 16 * 1024;
	FACPMessageAppendCursor Base;
	uint64 Revision = 0;
	EACPContentBlockType Type = EACPContentBlockType::Text;
	FString Text;
};
