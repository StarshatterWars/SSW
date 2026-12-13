// Copyright 2026 Betide Studio. All Rights Reserved.
#include "NativeChat/NativeChatPromptRecall.h"

namespace NeoStackNativeChat
{
bool FNativePromptRecallSeed::Add(const FGuid& MessageId, const FString& Text)
{
	if (Text.Len() > NativePromptRecallCharacters)
	{
		++SkippedOversized;
		return false;
	}
	bool bHasText = false;
	for (const TCHAR Character : Text)
	{
		if (!Character) { ++SkippedUnsupported; return false; }
		bHasText |= !FChar::IsWhitespace(Character);
	}
	if (!bHasText) return false;
	// Identity, not case-insensitive FString equality: identical text from two
	// different turns remains two prompts. A repeated snapshot ID replaces itself.
	const int32 Existing = Entries.IndexOfByPredicate([&](const FNativePromptRecallEntry& Entry)
	{
		return Entry.MessageId == MessageId;
	});
	if (Existing != INDEX_NONE)
	{
		Characters -= Entries[Existing].Text.Len();
		Entries.RemoveAt(Existing);
	}
	if (Entries.Num() == NativePromptRecallLimit)
	{
		Characters -= Entries[0].Text.Len();
		Entries.RemoveAt(0);
		++OmittedOlder;
	}
	Entries.Add({MessageId, Text});
	Characters += Text.Len();
	return true;
}

void FNativePromptRecall::Reset(const FString& Session, uint64 Generation)
{
	ClearParked();
	Cache = {};
	OwnerSession = Session;
	OwnerGeneration = Generation;
	++CacheRevision;
}

bool FNativePromptRecall::ReplaceSeed(const FString& Session, uint64 Generation, FNativePromptRecallSeed&& Seed)
{
	if (bParked || OwnerSession.IsEmpty() || !OwnerSession.Equals(Session, ESearchCase::CaseSensitive)
		|| OwnerGeneration != Generation) return false;
	// Validate bounded producer output without scanning its text or any history.
	if (Seed.Entries.Num() > NativePromptRecallLimit || Seed.Characters < 0
		|| Seed.Characters > NativePromptRecallTotalCharacters) return false;
	int32 Characters = 0;
	for (const auto& Entry : Seed.Entries)
	{
		if (Entry.Text.Len() > NativePromptRecallCharacters) return false;
		Characters += Entry.Text.Len();
	}
	if (Characters != Seed.Characters) return false;
	Cache = MoveTemp(Seed);
	++CacheRevision;
	return true;
}

bool FNativePromptRecall::RebindAfterResume(const FString& Session, uint64 PreviousGeneration, uint64 NewGeneration)
{
	if (OwnerSession.IsEmpty() || !OwnerSession.Equals(Session, ESearchCase::CaseSensitive)
		|| OwnerGeneration != PreviousGeneration || NewGeneration <= PreviousGeneration) return false;
	OwnerGeneration = NewGeneration;
	return true;
}

void FNativePromptRecall::ClearParked()
{
	ParkedText.Reset();
	ParkedCaret = {};
	Selected = INDEX_NONE;
	bParked = false;
}

bool FNativePromptRecall::RecordAccepted(const FString& Text)
{
	// Text may refer to the parked draft, so consume its bounded candidate before
	// releasing the original. Synthetic identity is replaced by the next seed.
	const bool bAdded = !OwnerSession.IsEmpty() && Cache.Add(FGuid::NewGuid(), Text);
	ClearParked();
	++CacheRevision;
	return bAdded;
}

bool FNativePromptRecall::Navigate(ENativePromptRecallDirection Direction, const FString& CurrentText,
	FNativePromptRecallCaret CurrentCaret, FString& OutText, FNativePromptRecallCaret& OutCaret)
{
	if (Cache.Entries.IsEmpty() || OwnerSession.IsEmpty()) return false;
	if (Direction == ENativePromptRecallDirection::Newer)
	{
		if (!bParked) return false;
		if (Selected + 1 == Cache.Entries.Num()) return Restore(OutText, OutCaret);
		++Selected;
	}
	else
	{
		if (bParked && Selected == 0) return false;
		if (!bParked)
		{
			ParkedText = CurrentText;
			ParkedCaret = CurrentCaret;
			bParked = true;
			Selected = Cache.Entries.Num() - 1;
		}
		else --Selected;
	}
	OutText = Cache.Entries[Selected].Text;
	// Start on the first logical line, avoiding a scan/copy to locate text end.
	OutCaret = {};
	return true;
}

bool FNativePromptRecall::Restore(FString& OutText, FNativePromptRecallCaret& OutCaret)
{
	if (!bParked) return false;
	OutText = MoveTemp(ParkedText);
	OutCaret = ParkedCaret;
	ClearParked();
	return true;
}

const FString& FNativePromptRecall::PersistedText(const FString& Visible) const
{
	return bParked ? ParkedText : Visible;
}

FGuid FNativePromptRecall::SelectedMessageId() const
{
	return Cache.Entries.IsValidIndex(Selected) ? Cache.Entries[Selected].MessageId : FGuid();
}
}
