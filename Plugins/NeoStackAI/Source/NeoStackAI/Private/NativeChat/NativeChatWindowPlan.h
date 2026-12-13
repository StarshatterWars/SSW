// Copyright 2026 Betide Studio. All Rights Reserved.
#pragma once

#include "CoreMinimal.h"

namespace NeoStackNativeChat
{
// The live transcript keeps a bounded message window. New messages arriving
// while the window already holds the tail are appended in place, so the rows
// above them never move or vanish; the window only reloads when the tail is
// somewhere else, or after a reset. Following readers keep at most
// TranscriptWindowLimit messages, trimmed from the front.
constexpr int32 TranscriptWindowPage = 100;
constexpr int32 TranscriptWindowLimit = 200;

struct FTranscriptWindowState
{
	int32 OldTotal = 0, NewTotal = 0;
	int32 WindowStart = 0, WindowCount = 0;
	bool bFollowLatest = true;
	bool bForceReload = false;
};

struct FTranscriptWindowChange
{
	enum class EAction : uint8 { Keep, Grow, Reload };
	EAction Action = EAction::Keep;
	// Grow: first message index to append (through NewTotal - 1).
	int32 GrowFrom = INDEX_NONE;
	// Reload: the new window bounds.
	int32 WindowStart = 0, WindowCount = TranscriptWindowPage;
};

inline FTranscriptWindowChange PlanTranscriptWindowChange(const FTranscriptWindowState& State)
{
	FTranscriptWindowChange Change;
	const int32 WindowEnd = State.WindowStart + State.WindowCount;
	const bool bWindowAtTail = State.WindowCount > 0 && WindowEnd >= State.OldTotal;
	auto Reload = [&]
	{
		Change.Action = FTranscriptWindowChange::EAction::Reload;
		Change.WindowStart = FMath::Max(0, State.NewTotal - TranscriptWindowPage);
		Change.WindowCount = TranscriptWindowPage;
	};
	if (State.bForceReload || State.WindowCount == 0)
	{
		// A forced reload or an empty window: a follower lands on the tail; an
		// explicit page (search hit, older page) keeps the bounds it asked for.
		if (State.bFollowLatest) Reload();
		return Change;
	}
	if (State.NewTotal < State.OldTotal)
	{
		// The collection shrank or reset. A following reader lands on the new
		// tail; a historical page keeps its rows and shows the newer pill.
		if (State.bFollowLatest) Reload();
		return Change;
	}
	if (State.NewTotal == State.OldTotal) return Change;
	if (bWindowAtTail)
	{
		// Appending in place is bounded: a historical reader who left the tail
		// only receives new rows while the window has room, and keeps the
		// rows under the cursor either way.
		if (State.bFollowLatest || State.WindowCount < TranscriptWindowLimit)
		{
			Change.Action = FTranscriptWindowChange::EAction::Grow;
			Change.GrowFrom = State.OldTotal;
		}
		return Change;
	}
	if (State.bFollowLatest) Reload();
	return Change;
}
}
