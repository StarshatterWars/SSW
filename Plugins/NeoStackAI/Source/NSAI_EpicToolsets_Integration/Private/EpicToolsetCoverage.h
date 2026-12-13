// Copyright 2026 Betide Studio. All Rights Reserved.
//
// Static coverage table for the 27 Experimental/Toolsets plugins (UE 5.8) and
// the merge with the live ue_tool('list') output from FUEToolsetsBridgeTool.
// Toolset names follow FFunctionLibraryToolset::GetToolsetClassName
// (FunctionLibraryToolset.cpp:211-235): "<ModuleShortName>.<ClassName>" for C++
// toolsets and a dotted Python module path for Python toolsets. The table maps
// by plugin module qualifier so the exact live names are not needed up front.

#pragma once

#ifndef WITH_NSAI_EPICTOOLSETS_INTEGRATION
#define WITH_NSAI_EPICTOOLSETS_INTEGRATION 0
#endif
#if WITH_NSAI_EPICTOOLSETS_INTEGRATION

#include "CoreMinimal.h"

class FJsonObject;

namespace NSAIEpicToolsetCoverage
{
	struct FToolMapping
	{
		/** Local tool name (case-insensitive exact match) or a wildcard pattern such as "Get*". */
		FString ToolPattern;
		/** NeoStack verb(s) that cover it; empty = no equivalent. */
		FString NeoStackEquivalent;
	};

	struct FStaticRow
	{
		/** Plugin directory name under Engine/Plugins/Experimental/Toolsets. */
		FString Plugin;
		/** Module qualifier(s) live names start with (C++ module or Python package). */
		TArray<FString> Qualifiers;
		bool bNoRedist = false;
		bool bPythonOnly = false;
		/** Declared coverage when the plugin is not live: full | partial | none. */
		FString DeclaredCoverage;
		TArray<FString> NeoStackVerbs;
		TArray<FString> NeoStackModules;
		TArray<FString> NeoStackTests;
		TArray<FToolMapping> Tools;
		/** Read-only allow patterns worth widening ACPSettings.UEToolsetAllowedCalls with (names confirmed against a live registry only). */
		TArray<FString> SuggestedAllow;
		FString Notes;
	};

	const TArray<FStaticRow>& GetStaticTable();

	/** The 27 plugin directory names (plus AllToolsets) the table must cover. */
	const TArray<FString>& GetKnownToolsetPlugins();

	/** Finds the static row for a live toolset name; nullptr when unmapped. */
	const FStaticRow* FindRowForToolsetName(const FString& ToolsetName);

	/** NeoStack equivalent for a live tool in a row; empty when none. */
	FString FindEquivalent(const FStaticRow& Row, const FString& LocalToolName);

	/** True for patterns that could match a mutating tool (Create/Update/Set/Remove/Delete/Compile/Run/Add/Execute/...). */
	bool IsMutatingPattern(const FString& Pattern);

	struct FBuildOptions
	{
		bool bIncludeTools = true;
	};

	/**
	 * Merges LiveList (the JSON returned by FUEToolsetsBridgeTool action 'list', may
	 * be null) with the static table. Result: {ok, available, generated_at, toolsets=[...],
	 * missing_plugins=[...], summary={full, partial, none, unmapped}}.
	 */
	TSharedPtr<FJsonObject> BuildMatrix(const TSharedPtr<FJsonObject>& LiveList, const FBuildOptions& Options);

	/** Markdown rendering of BuildMatrix output. */
	FString RenderMarkdown(const TSharedPtr<FJsonObject>& Matrix);

	/** Default evidence directory: <Project>/Saved/NeoStackSupportEvidence/V4/epic_toolsets */
	FString GetDefaultEvidenceDirectory();

	/** Writes matrix.json and matrix.md; returns the written paths. */
	bool WriteEvidence(const TSharedPtr<FJsonObject>& Matrix, const FString& Directory, FString& OutJsonPath, FString& OutMarkdownPath, FString& OutError);
}

#endif // WITH_NSAI_EPICTOOLSETS_INTEGRATION
