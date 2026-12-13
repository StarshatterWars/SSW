// Copyright 2026 Betide Studio. All Rights Reserved.
#pragma once

#include "CoreMinimal.h"
#include "ACPTypes.h"
#include "NativeChat/NativeChatDocument.h"

namespace NeoStackNativeChat
{
// The single fold rule for how an assistant turn folds into a receipt: a text
// part is only the standing answer while no later thought or tool exists;
// earlier texts are interim messages that live inside the receipt; the
// collapsed running body groups consecutive same-verb steps and previews
// interim messages; a settled receipt closes its body. One exception: a
// question tool still waiting on the user has not moved the turn on, so the
// text before it, the question's context, stays the standing answer until the
// question settles. Shared by the game-thread rebuild and the worker-side
// preparation.

struct FTranscriptFoldPart
{
	EACPContentBlockType Type = EACPContentBlockType::Text;
	FString ToolId, ToolKind, ToolStatus, FilePath;
	// Bounded, display-ready. Label: command/path/query…; Title line: first
	// line of a thought or of an interim message; Tail: newest output line.
	FString Label, TitleLine, ResultTail;
	FDateTime Timestamp;
	bool bSuccess = true;
	bool bStreaming = false;
	// A tool whose whole purpose is to wait for the user's answer.
	bool bAwaitsUser = false;
};

// Rows of a collapsed running receipt.
constexpr int32 TranscriptLiveActivityRows = 3;
// Interim message preview length inside a receipt body (plain text, bounded).
constexpr int32 TranscriptInterimPreviewCharacters = 600;

struct FTranscriptFoldPlan
{
	// Receipt contents in chronological order: thoughts, tool calls, orphan
	// results and interim (demoted) texts.
	TArray<int32> Steps;
	// Parts rendered as bodies below the receipt: the standing answer and any
	// error/system/image parts.
	TArray<int32> StandingBodies;
	int32 AnswerText = INDEX_NONE;
	bool bHasActivity = false;
	bool bHasText = false;
	// Collapsed running body. Empty when settled: the body closes.
	TArray<FTranscriptActivityRow> LiveRows;
	int32 SkippedRows = 0;
	// Live header verb ("Reading", "Writing"); empty when settled.
	FText LiveTitle;
	// Newest still-running tool: its last output line and start time.
	FText LiveLine;
	FDateTime LiveStarted;
	bool bLiveTool = false;
};

FTranscriptFoldPlan ComputeTranscriptFold(const TArray<FTranscriptFoldPart>& Parts, bool bRunning);
// Fills a receipt header row from the plan: live verb or "Worked for 30m 15s",
// the collapsed body rows while running, and nothing once settled or expanded.
void ApplyTranscriptActivity(FTranscriptRowPresentation& View, const FTranscriptFoldPlan& Plan, bool bRunning,
	const FDateTime& Started, const FDateTime& Finished);

// Elapsed time as a reader counts it: "42s", "30m 15s", "2h 05m". Shared by
// the receipt title, the live tool line and the running clock so a long turn
// never reads as "1800s".
FText FormatTranscriptElapsed(int32 Seconds);

// Claude's AskUserQuestion and Codex's request_user_input, by reported tool name.
bool IsTranscriptUserQuestionTool(const FString& ToolName);
// Tool-kind to verb mapping, used for grouping and the live header.
FString TranscriptActivityVerbKey(const FString& Kind);
FText TranscriptActivityVerb(const FString& VerbKey);
// Group detail: the newest title alone, or "title, read 3 files".
FText TranscriptActivityGroupDetail(const FString& VerbKey, const FString& NewestTitle, int32 Count);
// First line of a bounded source with markdown emphasis stripped.
FString TranscriptFirstLine(const FString& Text);
// Last non-empty line of a bounded source tail.
FString TranscriptLastLine(const FString& Text);
// Whether a receipt row exists for an assistant message with this plan.
inline bool TranscriptHasReceipt(const FTranscriptFoldPlan& Plan, bool bRunning)
{
	return Plan.bHasActivity || Plan.bHasText || bRunning;
}
}
