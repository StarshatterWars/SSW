// Copyright 2026 Betide Studio. All Rights Reserved.
//
// Read-only import of Epic UAgentSkill assets into the NeoStack skill catalogue:
// one generated <Root>/<name>/SKILL.md per skill plus an index.json, where Root
// defaults to <Project>/Saved/NeoStackAI/EpicSkills. Names satisfy
// NeoStackSkillStore::ValidName (SkillInstallStore.cpp:605-610) and the
// frontmatter parses with ParseSkillMdText (NeoStackSkill.cpp:77-). The source
// id is "ue.agentskill"; the importer only writes under the catalogue root.

#pragma once

#ifndef WITH_NSAI_EPICTOOLSETS_INTEGRATION
#define WITH_NSAI_EPICTOOLSETS_INTEGRATION 0
#endif
#if WITH_NSAI_EPICTOOLSETS_INTEGRATION

#include "CoreMinimal.h"
#include "EpicAgentSkillBridge.h"

class FJsonObject;

namespace NSAIEpicSkillCatalogue
{
	extern const TCHAR* SourceId; // "ue.agentskill"

	struct FCatalogueEntry
	{
		FString Name;          // NeoStack skill name (epic-...)
		FString Path;          // Epic class path
		FString Kind;
		FString Description;
		FString SkillMdPath;   // absolute
		bool bHiddenByEpic = false;
		FString HiddenReason;
	};

	struct FImportOptions
	{
		/** Root directory; empty = <Project>/Saved/NeoStackAI/EpicSkills. */
		FString Root;
		/** Also import skills Epic hides (empty description / filtered). Off by default. */
		bool bIncludeHidden = false;
		/** Remove directories from a previous import whose skill no longer exists. */
		bool bPrune = true;
	};

	struct FImportReport
	{
		FString Root;
		TArray<FCatalogueEntry> Imported;
		TArray<TPair<FString, FString>> Skipped; // path, reason
		TArray<FString> Pruned;
		FString Error;
	};

	FString GetDefaultRoot();

	/** Deterministic, ValidName-compatible skill name for a class path (e.g. "epic-my-skill"). */
	FString SanitiseSkillName(const FString& ClassPath);

	/** Full SKILL.md text (frontmatter name/description/tags + body). */
	FString BuildSkillMdText(const NSAIEpicSkills::FSkillRecord& Record, const FString& Name);

	/** Writes the given records (tests inject synthetic ones); dedupes names, prunes stale dirs. */
	bool ImportRecords(const TArray<NSAIEpicSkills::FSkillRecord>& Records, const FImportOptions& Options, FImportReport& OutReport);

	/** Lists skills through the bridge and imports them. */
	bool ImportAll(const FImportOptions& Options, FImportReport& OutReport);

	/** Reads index.json from Root (default root when empty). Missing index = empty list, true. */
	bool ReadCatalogue(const FString& Root, TArray<FCatalogueEntry>& OutEntries, FString& OutError);

	TSharedPtr<FJsonObject> EntryToJson(const FCatalogueEntry& Entry);
}

#endif // WITH_NSAI_EPICTOOLSETS_INTEGRATION
