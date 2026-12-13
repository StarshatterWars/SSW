// Copyright 2026 Betide Studio. All Rights Reserved.
#include "NativeChat/NativeChatFold.h"
#include "Misc/Paths.h"

#define LOCTEXT_NAMESPACE "NeoStack.NativeChatPresentation"

namespace NeoStackNativeChat
{
namespace
{
bool IsToolRunning(const FString& Status, bool bHasResult)
{
	return Status == TEXT("pending") || Status == TEXT("in_progress") || (Status.IsEmpty() && !bHasResult);
}

// The file a read/edit step names. A relative or otherwise ineligible path
// still counts as that file here; only local preview requires the validated
// absolute target.
FString ActivityPath(const FTranscriptFoldPart& Part, const FString& VerbKey)
{
	if (VerbKey != TEXT("Reading") && VerbKey != TEXT("Editing")) return FString();
	if (!Part.FilePath.IsEmpty()) return Part.FilePath;
	const FString& Label = Part.Label;
	return Label.Contains(TEXT("/")) || Label.Contains(TEXT("\\")) ? Label : FString();
}

FString ActivityTitle(const FTranscriptFoldPart& Part, const FString& VerbKey)
{
	// Read/edit rows prefer the file name over a generic label.
	const FString Path = ActivityPath(Part, VerbKey);
	if (!Path.IsEmpty())
	{
		const FString Name = FPaths::GetCleanFilename(Path);
		if (!Name.IsEmpty()) return Name;
	}
	return Part.Label.IsEmpty() ? VerbKey : Part.Label;
}
}

FString TranscriptFirstLine(const FString& Text)
{
	FString Line = Text.Left(512).TrimStartAndEnd();
	int32 End;
	if (Line.FindChar(TEXT('\n'), End)) Line.LeftInline(End);
	return Line.Replace(TEXT("**"), TEXT("")).Replace(TEXT("`"), TEXT("")).TrimStartAndEnd();
}

FString TranscriptLastLine(const FString& Text)
{
	FString Tail = Text.Right(512).TrimStartAndEnd();
	int32 Newline;
	if (Tail.FindLastChar(TEXT('\n'), Newline)) Tail.RightChopInline(Newline + 1);
	return Tail.TrimStartAndEnd();
}

FString TranscriptActivityVerbKey(const FString& Kind)
{
	if (Kind == TEXT("search") || Kind == TEXT("fetch")) return TEXT("Searching");
	if (Kind == TEXT("read")) return TEXT("Reading");
	if (Kind == TEXT("edit") || Kind == TEXT("delete") || Kind == TEXT("move")) return TEXT("Editing");
	if (Kind == TEXT("execute")) return TEXT("Running");
	if (Kind == TEXT("think")) return TEXT("Thinking");
	return TEXT("Working");
}

FText TranscriptActivityVerb(const FString& VerbKey)
{
	if (VerbKey == TEXT("Searching")) return LOCTEXT("VerbSearching", "Searching");
	if (VerbKey == TEXT("Reading")) return LOCTEXT("VerbReading", "Reading");
	if (VerbKey == TEXT("Editing")) return LOCTEXT("VerbEditing", "Editing");
	if (VerbKey == TEXT("Running")) return LOCTEXT("VerbRunning", "Running");
	if (VerbKey == TEXT("Thinking")) return LOCTEXT("VerbThinking", "Thinking");
	if (VerbKey == TEXT("Writing")) return LOCTEXT("VerbWriting", "Writing");
	return LOCTEXT("VerbWorking", "Working");
}

FText TranscriptActivityGroupDetail(const FString& VerbKey, const FString& NewestTitle, int32 Count)
{
	const FText Title = FText::FromString(TranscriptFirstLine(NewestTitle));
	if (Count < 2) return Title;
	FFormatNamedArguments Arguments; Arguments.Add(TEXT("Title"), Title); Arguments.Add(TEXT("Count"), Count);
	if (VerbKey == TEXT("Searching")) return FText::Format(LOCTEXT("TallySearches", "{Title}, ran {Count} searches"), Arguments);
	if (VerbKey == TEXT("Reading")) return FText::Format(LOCTEXT("TallyReads", "{Title}, read {Count} files"), Arguments);
	if (VerbKey == TEXT("Editing")) return FText::Format(LOCTEXT("TallyEdits", "{Title}, made {Count} edits"), Arguments);
	if (VerbKey == TEXT("Running")) return FText::Format(LOCTEXT("TallyCommands", "{Title}, ran {Count} commands"), Arguments);
	if (VerbKey == TEXT("Thinking")) return FText::Format(LOCTEXT("TallyThoughts", "{Title}, {Count} thoughts"), Arguments);
	return FText::Format(LOCTEXT("TallySteps", "{Title}, ran {Count} steps"), Arguments);
}

void ApplyTranscriptActivity(FTranscriptRowPresentation& View, const FTranscriptFoldPlan& Plan, bool bRunning,
	const FDateTime& Started, const FDateTime& Finished)
{
	View.bRunning = bRunning; View.Started = Started; View.Finished = Finished;
	View.StepCount = Plan.Steps.Num();
	// No step tally chip; the body rows speak for the steps.
	View.Label = FText();
	if (bRunning) View.Title = Plan.LiveTitle;
	else
	{
		const int32 Seconds = FMath::Max(0, static_cast<int32>((Finished - Started).GetTotalSeconds()));
		View.Title = Seconds > 0 ? FText::Format(LOCTEXT("WorkedDuration", "Worked for {Elapsed}"), FFormatNamedArguments{{TEXT("Elapsed"), FormatTranscriptElapsed(Seconds)}}) : LOCTEXT("Worked55bd39", "Worked");
	}
	const bool bLiveBody = bRunning && !View.bExpanded;
	View.ActivityRows = bLiveBody ? Plan.LiveRows : TArray<FTranscriptActivityRow>();
	View.SkippedActivityRows = bLiveBody ? Plan.SkippedRows : 0;
	View.LiveLine = bLiveBody ? Plan.LiveLine : FText();
	View.LiveStarted = Plan.LiveStarted; View.bLiveTool = bLiveBody && Plan.bLiveTool;
}

FText FormatTranscriptElapsed(int32 Seconds)
{
	Seconds = FMath::Max(0, Seconds);
	// Digits are culture-invariant so "1800" never gains a grouping separator
	// and the clock stays the same width from one tick to the next.
	if (Seconds < 60) return FText::AsCultureInvariant(FString::Printf(TEXT("%ds"), Seconds));
	if (Seconds < 3600) return FText::AsCultureInvariant(FString::Printf(TEXT("%dm %02ds"), Seconds / 60, Seconds % 60));
	return FText::AsCultureInvariant(FString::Printf(TEXT("%dh %02dm"), Seconds / 3600, (Seconds % 3600) / 60));
}

bool IsTranscriptUserQuestionTool(const FString& ToolName)
{
	return ToolName.Equals(TEXT("AskUserQuestion"), ESearchCase::IgnoreCase) || ToolName.Equals(TEXT("request_user_input"), ESearchCase::IgnoreCase);
}

FTranscriptFoldPlan ComputeTranscriptFold(const TArray<FTranscriptFoldPart>& Parts, bool bRunning)
{
	FTranscriptFoldPlan Plan;
	TMap<FString, int32> Calls, Results;
	for (int32 Index = 0; Index < Parts.Num(); ++Index)
	{
		const auto& Part = Parts[Index];
		if (Part.Type == EACPContentBlockType::ToolCall && !Part.ToolId.IsEmpty()) Calls.Add(Part.ToolId, Index);
		if (Part.Type == EACPContentBlockType::ToolResult && !Part.ToolId.IsEmpty()) Results.Add(Part.ToolId, Index);
	}
	auto IsStep = [&](int32 Index)
	{
		const auto& Part = Parts[Index];
		return Part.Type == EACPContentBlockType::Thought || Part.Type == EACPContentBlockType::ToolCall
			|| (Part.Type == EACPContentBlockType::ToolResult && !Calls.Contains(Part.ToolId));
	};
	// Asking rule: a question tool that is still waiting means the turn is
	// blocked on the user, not that it kept working. Demoting the text before
	// it would hide the question's context the moment its form appears.
	auto IsWaitingQuestion = [&](int32 Index)
	{
		const auto& Part = Parts[Index];
		if (!bRunning || !Part.bAwaitsUser || Part.Type != EACPContentBlockType::ToolCall) return false;
		const int32* ResultIndex = Results.Find(Part.ToolId);
		const auto* Result = ResultIndex ? &Parts[*ResultIndex] : nullptr;
		const FString& Status = Result && !Result->ToolStatus.IsEmpty() ? Result->ToolStatus : Part.ToolStatus;
		return Status != TEXT("failed") && !(Result && !Result->bSuccess) && IsToolRunning(Status, Result != nullptr);
	};
	int32 LastStep = INDEX_NONE, LastText = INDEX_NONE;
	for (int32 Index = 0; Index < Parts.Num(); ++Index)
	{
		if (IsStep(Index)) { Plan.bHasActivity = true; if (!IsWaitingQuestion(Index)) LastStep = Index; }
		if (Parts[Index].Type == EACPContentBlockType::Text) { LastText = Index; Plan.bHasText = true; }
	}
	// Pending-answer rule: the newest text is the answer only while
	// nothing later proves the turn kept working. A step arriving after it
	// demotes it into the receipt as an interim message.
	Plan.AnswerText = LastText != INDEX_NONE && LastText > LastStep ? LastText : INDEX_NONE;
	for (int32 Index = 0; Index < Parts.Num(); ++Index)
	{
		const auto Type = Parts[Index].Type;
		if (IsStep(Index) || (Type == EACPContentBlockType::Text && Index < LastStep)) Plan.Steps.Add(Index);
		else if (Type == EACPContentBlockType::Text || Type == EACPContentBlockType::Error
			|| Type == EACPContentBlockType::System || Type == EACPContentBlockType::Image) Plan.StandingBodies.Add(Index);
	}
	if (!bRunning) return Plan;

	// Live header verb: the open text beats everything, then the newest tool.
	auto RunningTool = [&](int32 Index) -> bool
	{
		const auto& Part = Parts[Index];
		if (Part.Type != EACPContentBlockType::ToolCall) return false;
		const int32* ResultIndex = Results.Find(Part.ToolId);
		const auto* Result = ResultIndex ? &Parts[*ResultIndex] : nullptr;
		const FString& Status = Result && !Result->ToolStatus.IsEmpty() ? Result->ToolStatus : Part.ToolStatus;
		const bool bFailed = Status == TEXT("failed") || (Result && !Result->bSuccess);
		return !bFailed && IsToolRunning(Status, Result != nullptr);
	};
	int32 LiveTool = INDEX_NONE;
	for (int32 Position = Plan.Steps.Num() - 1; Position >= 0 && LiveTool == INDEX_NONE; --Position)
		if (RunningTool(Plan.Steps[Position])) LiveTool = Plan.Steps[Position];
	if (!Parts.IsEmpty() && Parts.Last().Type == EACPContentBlockType::Text) Plan.LiveTitle = TranscriptActivityVerb(TEXT("Writing"));
	else if (!Parts.IsEmpty() && Parts.Last().Type == EACPContentBlockType::Thought) Plan.LiveTitle = TranscriptActivityVerb(TEXT("Thinking"));
	else if (LiveTool != INDEX_NONE) Plan.LiveTitle = TranscriptActivityVerb(TranscriptActivityVerbKey(Parts[LiveTool].ToolKind));
	else Plan.LiveTitle = TranscriptActivityVerb(TEXT("Working"));
	if (LiveTool != INDEX_NONE)
	{
		Plan.bLiveTool = true; Plan.LiveStarted = Parts[LiveTool].Timestamp;
		if (const int32* ResultIndex = Results.Find(Parts[LiveTool].ToolId))
		{
			const FString Line = TranscriptLastLine(Parts[*ResultIndex].ResultTail);
			if (!Line.IsEmpty()) Plan.LiveLine = FText::FromString(Line);
		}
	}

	// Collapsed body: consecutive same-verb steps merge into one row; an
	// interim message keeps its own row because it is prose, not a step label.
	struct FGroup { FString VerbKey, Title; int32 Count = 0, First = INDEX_NONE; TArray<FString> Files; };
	TOptional<FGroup> Group;
	TArray<FTranscriptActivityRow> Rows;
	auto FlushGroup = [&]
	{
		if (!Group.IsSet()) return;
		FTranscriptActivityRow Row;
		Row.VerbKey = Group->VerbKey; Row.Verb = TranscriptActivityVerb(Group->VerbKey);
		Row.Title = Group->Title; Row.FirstStep = Group->First;
		// Reading/Editing narrate distinct files; other verbs keep step counts.
		Row.Count = (Row.VerbKey == TEXT("Reading") || Row.VerbKey == TEXT("Editing")) && !Group->Files.IsEmpty() ? Group->Files.Num() : Group->Count;
		Row.Detail = TranscriptActivityGroupDetail(Row.VerbKey, Row.Title, Row.Count);
		Rows.Add(MoveTemp(Row)); Group.Reset();
	};
	for (int32 Index : Plan.Steps)
	{
		const auto& Part = Parts[Index];
		if (Part.Type == EACPContentBlockType::Text)
		{
			FlushGroup();
			FTranscriptActivityRow Row; Row.bMessage = true; Row.FirstStep = Index;
			Row.Title = Part.TitleLine;
			Row.Detail = FText::FromString(Part.TitleLine.Left(TranscriptInterimPreviewCharacters));
			Rows.Add(MoveTemp(Row)); continue;
		}
		FString VerbKey, Title; TArray<FString> Files;
		if (Part.Type == EACPContentBlockType::Thought)
		{
			VerbKey = TEXT("Thinking"); Title = Part.TitleLine.IsEmpty() ? TEXT("Thinking") : Part.TitleLine;
		}
		else
		{
			VerbKey = TranscriptActivityVerbKey(Part.ToolKind); Title = ActivityTitle(Part, VerbKey);
			const FString Path = ActivityPath(Part, VerbKey);
			if (!Path.IsEmpty()) Files.Add(Path);
		}
		if (Group.IsSet() && Group->VerbKey == VerbKey)
		{
			Group->Title = Title; ++Group->Count;
			for (const auto& File : Files) Group->Files.AddUnique(File);
		}
		else
		{
			FlushGroup();
			FGroup Next; Next.VerbKey = VerbKey; Next.Title = Title; Next.Count = 1; Next.First = Index; Next.Files = MoveTemp(Files);
			Group = MoveTemp(Next);
		}
	}
	FlushGroup();
	Plan.SkippedRows = FMath::Max(0, Rows.Num() - TranscriptLiveActivityRows);
	for (int32 Index = Plan.SkippedRows; Index < Rows.Num(); ++Index) Plan.LiveRows.Add(MoveTemp(Rows[Index]));
	return Plan;
}
}

#undef LOCTEXT_NAMESPACE
