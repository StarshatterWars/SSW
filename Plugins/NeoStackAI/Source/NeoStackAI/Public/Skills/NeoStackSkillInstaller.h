// Copyright 2026 Betide Studio. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Skills/NeoStackSkill.h"

/** An explicit destination; a Claude-only selection never enrolls SharedAgents. */
enum class ENeoStackSkillTarget : uint8 { ClaudeCode, SharedAgents };

/** Reviewed package snapshot. RelativeFiles must include SKILL.md and names only
 * explicitly admitted support files beneath Skill.SkillMdAbsPath's directory.
 * No recursive discovery or implicit sibling copying occurs in the writer. */
struct NEOSTACKAI_API FNeoStackSkillPackage
{
	FNeoStackSkill Skill;
	TArray<FString> RelativeFiles;
};

/**
 * One installed copy of a skill on disk, along with how it currently stands relative
 * to what we shipped. Populated by `FNeoStackSkillInstaller::GetStatus()` for the UI.
 */
struct NEOSTACKAI_API FNeoStackSkillStatus
{
	FString Name;
	FString SourceId;
	FString SourceDisplayName;
	FString SourceVersion;
	FString Description;
	TArray<FString> Tags;

	/** Absolute paths to the installed copies (one per target dir). Only entries that
	 *  actually exist on disk are included. */
	TArray<FString> InstalledPaths;

	/** Absolute path to the fingerprinted NeoStack-owned conflict copy. Empty
	 *  when no conflict is pending. */
	FString ConflictNewPath;

	/** True when the user has locally edited at least one installed copy (digest drifted
	 *  from what we last wrote). */
	bool bUserEdited = false;

	/** True when we detected an upstream update we could not apply because the user had
	 *  edited the file — the new version is parked at `ConflictNewPath`. */
	bool bConflictPending = false;
};

/** One user-authored skill found on disk in the project skill dirs but not tracked in
 *  the install manifest. Populated by `FNeoStackSkillInstaller::GetProjectSkills()`. */
struct NEOSTACKAI_API FNeoStackProjectSkillStatus
{
	FString Name;
	/** Directory name on disk — used to locate SKILL.md for Open-in-editor. */
	FString FolderName;
	FString Description;
	TArray<FString> Tags;

	/** Absolute paths to each installed SKILL.md (.claude and/or .agents). */
	TArray<FString> Paths;

	/** Non-empty when SKILL.md exists but frontmatter parsing failed. */
	FString ParseError;
};

struct NEOSTACKAI_API FNeoStackSkillSyncReport
{
	int32 Installed = 0;       // first-time owned file writes
	int32 Updated = 0;         // upstream changes applied over a clean install
	int32 NoOp = 0;            // clean install, no upstream change
	int32 UserEditsKept = 0;   // user-edited, no upstream change, left alone
	int32 Conflicts = 0;       // upstream copies retained for review
	int32 OrphansRemoved = 0;  // unchanged owned files explicitly removed
	int32 OrphansKept = 0;     // edited files or absent-source packages retained
	TArray<FString> Errors;    // non-fatal per-skill write/delete failures
	bool bCancelled = false;
	bool bRecoveryRequired = false;
};

/** One project-owned writer for selected skill packages, startup and settings.
 * Per-target/file receipts preserve edits and recover interrupted commits.
 * Fresh projects remain read-only until an explicit client selection. */
class NEOSTACKAI_API FNeoStackSkillInstaller
{
public:
	/** Reconcile registry sources only with previously enrolled targets.
	 *  Call from owned background work when used by an interactive surface. */
	static FNeoStackSkillSyncReport SyncProject();

	/** Worker-only explicit enrollment/sync of these reviewed packages at one exact
	 * project destination. Uses the same per-project writer as startup/settings.
	 * Cancellation cannot roll back a file already committed; its receipt finishes.
	 * Other packages/destinations stay enrolled as before and are not removed here. */
	static FNeoStackSkillSyncReport SyncSelected(const FString& ProjectDirectory, ENeoStackSkillTarget Target,
		const TArray<FNeoStackSkillPackage>& Packages, TFunctionRef<bool()> IsCancelled);

	/** Resolve only this destination's pending files. keep-user never changes the
	 * written fingerprint to user bytes. take-new is an explicit replacement of the
	 * observed conflicting bytes, still guarded by baseline/readback checks. */
	static FNeoStackSkillSyncReport ResolveSelected(const FString& ProjectDirectory, ENeoStackSkillTarget Target,
		const FString& SkillName, const FString& Mode, TFunctionRef<bool()> IsCancelled);

	/** Unenroll these packages at one destination, deleting only unchanged owned
	 * files. Edited/unowned files and other targets are retained. */
	static FNeoStackSkillSyncReport RemoveSelected(const FString& ProjectDirectory, ENeoStackSkillTarget Target,
		const TArray<FString>& SkillNames, TFunctionRef<bool()> IsCancelled);

	/** One row per skill the registry knows about (including orphan-manifest entries
	 *  whose source plugin was uninstalled). Used by the Skills panel. */
	static TArray<FNeoStackSkillStatus> GetStatus();

	/** Scan `.claude/skills/` and `.agents/skills/` for user-authored skills that have
	 *  no manifest entry. Read-only — never writes or modifies files. */
	static TArray<FNeoStackProjectSkillStatus> GetProjectSkills();

	/** Load the markdown body of a skill for preview in the UI.
	 *  Reads the installed `.claude/skills/<name>/SKILL.md` — falls back to the shipped
	 *  source file if nothing is installed yet. Returns empty on miss. */
	static FString ReadSkillBody(const FString& SkillName);

	/** Load the fingerprint-checked upstream body waiting on conflict resolution.
	 *  Empty string if no conflict is pending for this skill. */
	static FString ReadConflictBody(const FString& SkillName);

	/** Resolve pending copies for this skill across enrolled targets. keep-user
	 * permanently retains user ownership; take-new explicitly replaces the current
	 * checked file with the stored upstream bytes. Unowned neighbors stay intact. */
	static bool ResolveConflict(const FString& SkillName, const FString& Mode);

	/** Absolute path of the project root manifest file, for diagnostics/logging. */
	static FString GetManifestPath();
};

