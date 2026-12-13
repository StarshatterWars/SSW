// Copyright 2026 Betide Studio. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Engine/DeveloperSettings.h"
#include "NSAIEpicToolsetsSettings.generated.h"

/**
 * Per-user editor preferences for the Epic toolsets integration (UE 5.8+).
 *
 * Lives in EditorPerProjectUserSettings under Editor Preferences > Plugins so a
 * studio can keep AgentSkill write-through off by default and opt in per project.
 * No `defaultconfig`: with it, SaveConfig() would write the source-controlled
 * Config/DefaultEditorPerProjectUserSettings.ini (UObject::SaveConfig layer
 * write, Obj.cpp:3697-3709); without it the section saves to
 * Saved/Config/<Platform>/EditorPerProjectUserSettings.ini, per user, like
 * Epic's own UEditorPerProjectUserSettings.
 * The class compiles even when the integration is stubbed out so UHT sees one
 * unconditional UCLASS; the stub module simply never reads it.
 */
UCLASS(config = EditorPerProjectUserSettings, meta = (DisplayName = "NeoStack Epic Toolsets"))
class NSAI_EPICTOOLSETS_INTEGRATION_API UNSAIEpicToolsetsSettings : public UDeveloperSettings
{
	GENERATED_BODY()

public:
	UNSAIEpicToolsetsSettings();

	virtual FName GetCategoryName() const override { return TEXT("Plugins"); }
	virtual FName GetContainerName() const override { return TEXT("Editor"); }

	/**
	 * Allow epic_skills():add() / configure() / remove() to create, edit and delete
	 * UAgentSkill Blueprint assets natively. Off by default: Epic's own
	 * CreateSkill/UpdateSkill stay blocked in the ue_toolsets bridge regardless.
	 */
	UPROPERTY(config, EditAnywhere, Category = "Agent Skills", meta = (
		DisplayName = "Allow AgentSkill write-through",
		ToolTip = "When enabled, NeoStack agents may create, update and delete UAgentSkill Blueprint assets inside the folders listed below. Reads are always allowed."))
	bool bAllowSkillWriteThrough = false;

	/** Content folders (package paths) in which write-through may create or delete skills. */
	UPROPERTY(config, EditAnywhere, Category = "Agent Skills", meta = (
		DisplayName = "Skill write folders",
		ToolTip = "Package folders such as /Game/Skills. add() refuses any other folder; configure() and remove() refuse skills outside these folders."))
	TArray<FString> SkillWriteFolders;

	/**
	 * Regenerate <Project>/Saved/NeoStackAI/EpicSkills/<name>/SKILL.md for every
	 * visible UAgentSkill once the asset registry has finished loading.
	 */
	UPROPERTY(config, EditAnywhere, Category = "Agent Skills", meta = (
		DisplayName = "Import Epic skills into the NeoStack catalogue",
		ToolTip = "Generates read-only SKILL.md mirrors of Epic UAgentSkill assets under Saved/NeoStackAI/EpicSkills so NeoStack agents can read them. Never writes into the project's .claude or .agents folders."))
	bool bImportEpicSkillsIntoCatalogue = true;

	/** Recommended name prefix for sandboxes NeoStack creates; sandbox_list flags matching names. */
	UPROPERTY(config, EditAnywhere, Category = "File Sandbox", meta = (
		DisplayName = "Sandbox name prefix",
		ToolTip = "Names starting with this prefix are reported as NeoStack-owned by sandbox_list and sandbox_status."))
	FString SandboxNamePrefix;

	/**
	 * Reserved for the deferred NeoLuaState segment hook: automatically enter a
	 * sandbox around every Lua segment. Not yet used; sandboxes are entered
	 * explicitly with the sandbox_* verbs. Documented so the setting shape is
	 * stable when the hook lands.
	 */
	UPROPERTY(config, EditAnywhere, Category = "File Sandbox", meta = (
		DisplayName = "Auto-sandbox Lua segments (reserved)",
		ToolTip = "Not yet used; sandboxes are entered explicitly with the sandbox_* verbs."))
	bool bAutoSandboxSegments = false;

	/** Reserved with bAutoSandboxSegments: persist the sandbox when a segment commits. */
	UPROPERTY(config, EditAnywhere, Category = "File Sandbox", meta = (
		DisplayName = "Persist on commit (reserved)",
		ToolTip = "Not yet used; sandboxes are entered explicitly with the sandbox_* verbs."))
	bool bPersistOnCommit = true;

	/** Normalised copy of SkillWriteFolders (leading '/', no trailing '/'). */
	TArray<FString> GetNormalisedSkillWriteFolders() const;

	/** True when Folder (a package path) is inside one of the allowed folders. */
	bool IsSkillFolderAllowed(const FString& Folder) const;
};
