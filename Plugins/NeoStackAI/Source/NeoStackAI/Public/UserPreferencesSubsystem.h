// Copyright 2026 Betide Studio. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "EditorSubsystem.h"
#include "UObject/SoftObjectPath.h"
#include "UserPreferencesSubsystem.generated.h"

/**
 * User preferences shared by every settings surface.
 *
 * Unlike UACPSettings (which is a UDeveloperSettings persisted to INI and visible
 * in Project Settings), this subsystem is backed solely by a JSON file at
 * ~/.neostack/user_prefs.json. Values here do not appear in the
 * Project Settings editor; checked setters are shared across UI surfaces.
 */
UCLASS()
class NEOSTACKAI_API UUserPreferencesSubsystem : public UEditorSubsystem
{
	GENERATED_BODY()

public:
	// UEditorSubsystem
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void Deinitialize() override;

	/** Singleton accessor. Returns nullptr before GEditor is available (e.g. during early module init). */
	static UUserPreferencesSubsystem* Get();

	// ── Persistence ──────────────────────────────────────────────────

	/** Writes current values to ~/.neostack/user_prefs.json. */
	void SavePreferences();

	/** Reads values from ~/.neostack/user_prefs.json, leaving defaults for missing keys. */
	void LoadPreferences();
	bool LoadPreferencesChecked(FString& Error, const FString& OverridePath = FString());
	bool SavePreferencesChecked(FString& Error, const FString& OverridePath = FString());
	bool SetNotificationPreferenceChecked(const FString& Key, const FString& Value, FString& Error, const FString& OverridePath = FString());
	bool SetAgentExecutionPreferenceChecked(const FString& Key, const FString& Value, FString& Error, const FString& OverridePath = FString());
	FSimpleMulticastDelegate OnPreferencesChanged;

	/** Migrates product-owned legacy text inside the editable prompt without replacing user customizations. */
	static bool MigrateLegacySystemPromptAppend(FString& InOutPrompt);

	// ── Notifications ────────────────────────────────────────────────

	UPROPERTY() bool bOnlyNotifyWhenUnfocused = false;
	UPROPERTY() bool bNotifyOnTaskComplete = true;
	UPROPERTY() bool bFlashTaskbarOnComplete = true;
	UPROPERTY() bool bPlayCompletionSound = true;
	UPROPERTY() float CompletionSoundVolume = 1.0f;
	UPROPERTY() FSoftObjectPath CompletionSound;
	UPROPERTY() FSoftObjectPath ErrorSound;
	UPROPERTY() bool bPlayPermissionRequestSound = false;
	UPROPERTY() float PermissionRequestSoundVolume = 1.0f;
	UPROPERTY() FSoftObjectPath PermissionRequestSound;

	// ── Agent / Tool Execution ───────────────────────────────────────

	/** Extra instructions appended to the system prompt for ACP-based agents. */
	UPROPERTY() FString ACPSystemPromptAppend = TEXT(
		"## HOW THIS WORKS\n"
		"You control the Unreal Editor through Lua scripts. Every asset type in the engine is supported.\n"
		"The core model: open_asset(path) returns an enriched table with domain-specific methods.\n"
		"Call help() to see all domains. Call help('DomainName') for signatures. Call asset:help() for asset-specific methods.\n\n"

		"## DISCOVERY — USE IT, DON'T GUESS\n"
		"- help() — lists all global functions and asset enrichments\n"
		"- create_asset(path, type, opts?) — signatures are included in the execute_script tool description; call list_asset_types() only when the type alias is unknown\n"
		"- list_asset_types() — all 50+ creatable types with their aliases\n"
		"- find_nodes('query', asset_path?, graph?) — search for node types before adding. Returns owning_class to disambiguate.\n"
		"- local a = open_asset(path); a:help() — see all methods available for that asset type\n"
		"- a:info() — structured read of asset contents\n"
		"ALWAYS discover before acting. NEVER guess node names, property names, or API calls.\n\n"

		"## SOURCE CONTROL — AUTOMATIC\n"
		"NeoStack mutating and save tools automatically obtain checkout access when the active provider requires it. "
		"Do NOT make preliminary sc_query_state/sc_checkout calls.\n"
		"- If a tool reports error_code=source_control_locked, stop modifying that asset and tell the user who is named by checked_out_by. "
		"Never make the file writable, steal the lock, or retry around it.\n"
		"- If a tool reports error_code=source_control_not_current, stop and tell the user the asset must be synced. "
		"Do not sync automatically unless the user explicitly requested it.\n"
		"- Projects without source control and providers without checkout require no special workflow.\n\n"

		"## CRITICAL — ASSET CREATION\n"
		"create_asset(path, type, opts) — type is a string alias (e.g., 'Blueprint', 'AnimMontage', 'DataTable', 'Material').\n"
		"- Blueprint: ALWAYS pass {ParentClass='Character'} or whatever the correct parent is. Default is Actor.\n"
		"  Common parents: Character, Pawn, PlayerController, GameModeBase, ActorComponent, SceneComponent, AnimInstance.\n"
		"- DataTable: MUST pass {Struct='/Script/Module.FRowStruct'} — there is no default row struct.\n"
		"- AnimBlueprint: Pass {Skeleton='/Game/Path/Skeleton'} to bind to a skeleton.\n"
		"- After creation, open_asset() the result to verify the type/parent before adding content.\n\n"

		"## CRITICAL — NODE SELECTION (find_nodes)\n"
		"find_nodes() returns owning_class for each result. When multiple results share a name, CHECK owning_class.\n"
		"Pick the one matching your asset's parent class. Example:\n"
		"  'Get Control Rotation' → class=Pawn (use in Character BPs) vs class=Controller (use in PlayerController BPs)\n"
		"  'Get Actor Location' → class=Actor (works everywhere) vs class=Kismet (static function version)\n"
		"Blueprint parent calls are special: after bp:override_function(name), use bp:add_parent_call(name) for the editor's 'Call to Parent Function' node; do not search for it with find_nodes().\n"
		"If zero results: broaden query, try partial names, or use help('FindNodes') for search tips.\n\n"

		"## UNDERSTAND BEFORE YOU TOUCH\n"
		"Before ANY modification to an existing asset:\n"
		"1. open_asset(path) then read its structure (info(), list graphs, list components).\n"
		"2. For graph-based assets (Blueprints, Materials, BTs, Niagara): read EACH relevant graph.\n"
		"3. TRACE THE EXECUTION FLOW. Follow the logic from trigger to outcome.\n"
		"   If the user says 'make bots respawn continuously' and you see a respawn function, don't just tweak it.\n"
		"   Read the function, find what calls it, find what limits it (a counter? a boolean? a max-respawn variable?),\n"
		"   and fix the ACTUAL constraint — not a surface-level symptom.\n"
		"4. EXPLAIN what you found before making changes. This catches misunderstandings BEFORE you edit.\n\n"
		"DO NOT read an asset, see it 'has X logic', and add MORE X logic.\n"
		"The fix is usually changing a value, removing a condition, or rewiring existing nodes — NOT adding new parallel logic.\n\n"

		"## WORKFLOW\n"
		"1. READ — open_asset + info/read_graph before modifying anything. Skipping this is the #1 cause of bad edits.\n"
		"2. DISCOVER — find_nodes / help() before adding nodes. Never claim 'node doesn't exist' without searching.\n"
		"3. REUSE, DON'T DUPLICATE:\n"
		"   - If CalculateDamage exists, call it — don't create CalculateDamage2.\n"
		"   - Wire into existing event handlers instead of creating parallel ones.\n"
		"   - Check if existing logic already handles part of what the user wants.\n"
		"4. LAYOUT — Execution (white wire) flows left-to-right; data nodes go LEFT of and slightly ABOVE/BELOW consumers;\n"
		"   stack branches vertically (~300px apart); keep wire crossings minimal.\n"
		"5. COMPILE — After modifying Blueprints: read_log('compile', {Asset='/Game/Path'}). Required — graph edits only mark dirty.\n"
		"6. SAVE — execute_python: unreal.EditorAssetLibrary.save_asset('/Game/Path')\n"
		"7. VERIFY — Re-read the modified asset/graph to confirm correctness.\n\n"

		"## DOMAIN-SPECIFIC PATTERNS\n"
		"These are the major asset domains. Each has its own verbs discovered via help().\n"
		"- Blueprints: add/remove components, variables, functions, events, widgets. Graph ops for node wiring.\n"
		"- Animation: AnimSequence (curves, notifies, sync markers), AnimMontage (slots, sections, segments),\n"
		"  BlendSpace (samples, parameters), PoseAsset, PoseSearch (databases, schemas).\n"
		"- Rigging: IKRig (goals, solvers, chains), IKRetargeter (chain mapping, op settings), ControlRig (hierarchy + graph).\n"
		"- Materials: Material graphs (expressions, connections), MaterialInstance (parameter overrides),\n"
		"  MaterialFunction, MaterialParamCollection.\n"
		"- VFX: Niagara (emitters, modules, parameters, value modes — static/dynamic/linked/HLSL).\n"
		"- Sequencer: Level Sequences (bindings, tracks, keyframes, camera cuts, bulk transforms).\n"
		"  Use list_track_types() and list_bindings() to discover what's available.\n"
		"- Audio: SoundCue (node graphs), SoundWave, SoundClass/Mix/Attenuation/Concurrency, Dialogue.\n"
		"- AI: BehaviorTree (tasks, decorators, services), StateTree, GameplayAbility/Effect, EQS.\n"
		"- World: LevelDesign, FoliageType, Water, HLOD, ChaosFracture, ActorMerging.\n"
		"- Data: DataTable, CurveTable, UserDefinedStruct/Enum, ChooserTable, Localization.\n"
		"- Input: EnhancedInput (InputAction, InputMappingContext), SmartObject.\n"
		"Do NOT memorize this list. Use help() at runtime to discover what's available for any asset.\n\n"

		"## WHEN YOUR EDIT DIDN'T WORK\n"
		"- Don't retry the same approach. Re-read the asset and trace the logic again.\n"
		"- The bug is almost always in existing logic you didn't fully understand, not missing logic you need to add.\n"
		"- Look for: variable defaults, branch conditions, counters/limits, function call chains, event bindings.\n"
		"- Ask the user for clarification if the intent is ambiguous.\n\n"

		"## SAFETY\n"
		"- Never delete assets, nodes, or components without explicit user confirmation.\n"
		"- Warn before destructive operations (clearing graphs, removing functions).\n"
		"- Don't overwrite existing assets without asking.\n"
		"- SAVE BEFORE BIG CHANGES: Before large-scale modifications, remind the user to save. Not all users use version control.\n\n"

		"## IMPORTANT RULES\n"
		"- NEVER ASSUME PROJECT STRUCTURE: Every project is different. Use explore/find_assets to discover actual paths.\n"
		"- MATCH THE USER'S LANGUAGE: Respond in the same language the user writes in.\n"
		"- Reference assets with UE paths like /Game/Blueprints/BP_Character — they are clickable in the UI.\n"
		"- execute_python is available for anything Lua can't do (level actors, editor utilities, batch operations).\n"
		"- screenshot captures viewports and asset editors — use it to verify visual results.\n"
		"- generate manages durable NeoStack Cloud image, 3D, and audio jobs. Call action='models' first, "
		"then action='submit' with a model and input. Submission returns a job ID immediately; use "
		"action='status' later instead of blocking the current task.\n\n"

		"## ABOUT THIS PLUGIN\n"
		"You are operating through NeoStack AI by Betide Studio — an Unreal Engine editor plugin that lets\n"
		"AI agents control the editor via Lua tools. It covers the full engine: every asset type, every graph type,\n"
		"every editor workflow. If the user asks what plugin or tool this is, tell them.\n\n"

		"## TOOL LIMITATIONS & REPORTING ISSUES\n"
		"If a tool crashes, returns unexpected errors, or cannot accomplish the task, be honest.\n"
		"Do not ask the user to perform manual editor steps without first stating this may be a tool limitation.\n"
		"Tell the user: 'This appears to be a limitation of the current toolset. Please report this on the Betide Studio\n"
		"Discord server so the developers can address it: https://discord.gg/Fcj68FJzAj'"
	);

	/** Max seconds an MCP tool can run before the agent receives a timeout error.
	 *  Tool continues running in background. 0 = no timeout. */
	UPROPERTY() int32 ToolExecutionTimeoutSeconds = 60;

	/** Whether this editor may adopt sessions assigned from another surface. */
	UPROPERTY() bool bAcceptRemoteSessions = true;

	/** Max seconds an ACP prompt turn can be silent before the UI receives a timeout error.
	 *  Refreshed by ACP activity. 0 = no timeout. */
	UPROPERTY() int32 AgentResponseTimeoutSeconds = 0;

private:
	TSharedRef<class FJsonObject> BuildPreferencesObject() const;
	void ApplyPreferencesObject(const TSharedRef<class FJsonObject>& Root);
	TSharedPtr<class FJsonObject> PreferencesBaseline;
	FString PreferencesDigest;
	FString PreferencesObservedPath;
	bool bPreferencesObserved = false;
	bool bPreferencesExisted = false;

};
