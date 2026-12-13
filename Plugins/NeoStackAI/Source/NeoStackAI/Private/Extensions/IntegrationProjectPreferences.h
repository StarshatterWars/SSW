// Copyright 2026 Betide Studio. All Rights Reserved.
#pragma once

#include "CoreMinimal.h"
#include "ProjectDescriptor.h"

namespace NeoStackIntegrations
{
enum class EProjectPreferenceSource : uint8
{
	Unknown,
	ExplicitReference,
	PluginDefault
};

struct FProjectPreferencesRead
{
	bool bSucceeded = false;
	TMap<FString, bool> Plugins;
	bool bDisableEnginePluginsByDefault = false;
	FString Error;
};

// A standalone, bounded preference read. This does not parse the full engine
// descriptor or enumerate Platforms directories, reload IProjectManager's
// descriptor, display a modal, or change unsaved editor project settings.
FProjectPreferencesRead ReadProjectPreferences(const FString& ProjectFile);

struct FResolvedProjectPreference
{
	EProjectPreferenceSource Source = EProjectPreferenceSource::Unknown;
	bool bEnabled = false;
	bool bHasUnsavedEditorChange = false;
	EProjectPreferenceSource EditorSource = EProjectPreferenceSource::Unknown;
	bool bEditorEnabled = false;
};

FResolvedProjectPreference ResolveProjectPreference(const FProjectPreferencesRead& Disk,
	const FString& PluginName, bool bDiskDefaultEnabled, const FProjectDescriptor* Editor,
	bool bEditorDirty, bool bEditorDefaultEnabled);

struct FProjectPreferencesWrite
{
	bool bSucceeded = false;
	bool bChanged = false;
	bool bCommitted = false;
	FString Error;
};

// Names must already have passed the service's catalog/installation allowlist.
// The callbacks isolate cache ownership from file I/O and allow fixtures to use
// only temporary .uproject files. No-op writes never reload the editor cache.
FProjectPreferencesWrite WriteProjectPreferences(const FString& ProjectFile,
	const TArray<FString>& PluginNames, bool bEnabled, TFunctionRef<bool()> IsEditorDirty,
	TFunctionRef<bool(const FString&)> ReloadCommittedProject);
}
