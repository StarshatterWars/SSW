// Copyright 2026 Betide Studio. All Rights Reserved.
#pragma once

#include "CoreMinimal.h"

namespace NeoStackNativeChat
{
inline constexpr int32 NativePromptRecallLimit = 32;
inline constexpr int32 NativePromptRecallCharacters = 16 * 1024;
inline constexpr int32 NativePromptRecallTotalCharacters = NativePromptRecallLimit * NativePromptRecallCharacters;

struct FNativePromptRecallEntry
{
	FGuid MessageId;
	FString Text;
};

// Owned worker output, oldest first. Only exact single-text user messages are
// eligible: multipart/media prompts are not silently flattened into new prompts.
struct FNativePromptRecallSeed
{
	TArray<FNativePromptRecallEntry> Entries;
	int32 VisitedMessages = 0;
	int32 SkippedOversized = 0;
	int32 SkippedUnsupported = 0;
	int32 OmittedOlder = 0;
	int32 Characters = 0;
	bool Add(const FGuid& MessageId, const FString& Text);
};

struct FNativePromptRecallCaret
{
	int32 Line = 0;
	int32 Offset = 0;
};
enum class ENativePromptRecallDirection : uint8 { Older, Newer };

// No widgets, timers, storage or canonical history access. The caller owns
// key/IME/selection/attachment eligibility and suppresses OnTextChanged feedback
// while applying returned text. Cache limits exclude the original unsent draft,
// which is copied exactly once on entering recall and restored without truncation.
class FNativePromptRecall
{
public:
	// Restore before Reset when switching chats so temporary recalled text is
	// never saved as that chat's real draft. Reset invalidates old seed owners.
	void Reset(const FString& Session, uint64 Generation);
	// Only the caller's explicitly accepted same-chat Resume may carry recall
	// through a view-generation replacement. Ordinary selection uses Reset.
	bool RebindAfterResume(const FString& Session, uint64 PreviousGeneration, uint64 NewGeneration);
	bool ReplaceSeed(const FString& Session, uint64 Generation, FNativePromptRecallSeed&& Seed);
	// Call only after actual acceptance. A rejected send must not call this.
	bool RecordAccepted(const FString& Text);
	bool Navigate(ENativePromptRecallDirection Direction, const FString& CurrentText,
		FNativePromptRecallCaret CurrentCaret, FString& OutText, FNativePromptRecallCaret& OutCaret);
	bool Restore(FString& OutText, FNativePromptRecallCaret& OutCaret);
	const FString& PersistedText(const FString& Visible) const;
	bool HasParkedDraft() const { return bParked; }
	int32 Count() const { return Cache.Entries.Num(); }
	int32 RetainedCharacters() const { return Cache.Characters; }
	int32 SkippedOversized() const { return Cache.SkippedOversized; }
	int32 SkippedUnsupported() const { return Cache.SkippedUnsupported; }
	int32 OmittedOlder() const { return Cache.OmittedOlder; }
	uint64 Revision() const { return CacheRevision; }
	FGuid SelectedMessageId() const;

private:
	void ClearParked();
	FNativePromptRecallSeed Cache;
	FString OwnerSession;
	uint64 OwnerGeneration = 0;
	uint64 CacheRevision = 0;
	FString ParkedText;
	FNativePromptRecallCaret ParkedCaret;
	int32 Selected = INDEX_NONE;
	bool bParked = false;
};
}
