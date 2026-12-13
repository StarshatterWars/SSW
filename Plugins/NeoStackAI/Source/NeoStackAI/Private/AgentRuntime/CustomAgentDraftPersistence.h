// Copyright 2026 Betide Studio. All Rights Reserved.
#pragma once

#include "CoreMinimal.h"
#include "ACPCustomAgentDraft.h"
class FConfigFile;

namespace NeoStackCustomAgents
{
struct FDraftFiles
{
	FString DefaultsPath;
	FString GeneratedPath;
	// Known source paths only; no recursive directory scanning. The production
	// callback also refuses in-memory/command-line owned overrides.
	TArray<FString> AdditionalPaths;
	TFunction<bool(TArray<FString>&, FString&)> CollectAdditionalPaths;
};

struct FDraftBaseline
{
	bool bValid = false;
	FString DefaultsRevision;
	FString GeneratedRevision;
	FString AdditionalRevision;
	FString Error;
};

struct FDraftSaveResult
{
	bool bSucceeded = false;
	bool bChanged = false;
	FDraftBaseline Baseline;
	FString Error;
};

// Limits apply before parsing or constructing exported property text. These
// settings operations are synchronous, bounded file I/O, not background jobs.
bool ValidateDraft(const FACPCustomAgentDraft& Draft, FString& Error);
bool DraftsEqual(const FACPCustomAgentDraft& Left, const FACPCustomAgentDraft& Right);
FDraftBaseline ReadDraftBaseline(const FDraftFiles& Files);
bool ReadDraftFiles(const FDraftFiles& Files, FACPCustomAgentDraft& Out, FDraftBaseline& Baseline, FString& Error);
// Updates only the two owned in-memory keys, preserving the existing dirty bit.
// Does not flush generated config or reload unrelated editor preferences.
bool RefreshDraftCache(FConfigFile& Cache, const FACPCustomAgentDraft& Draft, FString& Error);

// Replaces only the two owned keys; other lines, sections and comments survive.
// Generated overrides are read-only. A conflicting effective value refuses the
// entire save and preserves both files. Expected revisions prevent stale edits.
FDraftSaveResult SaveDraftChecked(const FDraftFiles& Files, const FDraftBaseline& Expected,
	const FACPCustomAgentDraft& Draft,
	TFunction<bool(const FString&, const FString&)> Replace = {});

// Pure helpers used by persistence and isolated reload/format regression tests.
bool BuildDraftIni(const FString& Existing, const FACPCustomAgentDraft& Draft, FString& Out, FString& Error);
bool ReadDraftIni(const FString& Contents, bool bGenerated, FACPCustomAgentDraft& Out,
	bool& bHasAgents, bool& bHasOverrides, FString& Error);
}
