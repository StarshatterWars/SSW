// Copyright 2026 Betide Studio. All Rights Reserved.
#pragma once
#include "ACPTypes.h"

namespace NeoStackPromptImages
{
constexpr int32 MaxCompressedBytes = 4 * 1024 * 1024;
constexpr int32 MaxEncodedCharacters = ((MaxCompressedBytes + 2) / 3) * 4;
constexpr int64 MaxPixels = 4 * 1024 * 1024;
constexpr int64 MaxRetainedCharacters = 4ll * MaxEncodedCharacters;
// Call only after runtime admission, while the caller still owns the exact
// submitted prompt. Moves bounded image bytes; never reads a source path,
// decodes images, writes sidecars, or changes the provider/replay envelope.
TArray<FACPToolResultImage> TakeAcceptedImages(FACPAgentPrompt& Prompt);
// Common retained-byte budget. Caller has already validated the source; moves
// the string into immutable ownership and performs no encode/decode or IO.
TSharedPtr<const FString, ESPMode::ThreadSafe> RetainEncoded(FString&& Encoded);
// Metadata-only fallback for historical prompts whose image bytes were never
// retained. The attachment GUID comes from the recorded presentation.
TArray<FACPToolResultImage> DescribeImages(const FACPUserPromptPresentation& Presentation);
bool MatchesAttachment(const FACPChatMessage& Message, const FACPToolResultImage& Image);
}
