#pragma once

#include "CoreMinimal.h"
#include "Modules/ModuleManager.h"

enum class ENeoStackIntegrationState : uint8
{
	Unknown,
	InvalidManifest,
	MigrationPending,
	DisabledByOverride,
	BackingPluginMissing,
	BackingPluginDisabled,
	DependencyUnavailable,
	ModuleUnavailable,
	LoadFailed,
	RestartRequired,
	Active
};

struct NEOSTACKAI_API FNeoStackIntegrationDescriptor
{
	FString ExtensionId;
	FString LegacyPluginName;
	FName LegacyModuleName;
	FName ModuleName;
	FString ModuleType;
	TArray<FString> RequiredPlugins;
	TArray<FString> RequiredIntegrations;
	FString MetadataPath;
};

struct NEOSTACKAI_API FNeoStackIntegrationRuntimeStatus
{
	FNeoStackIntegrationDescriptor Descriptor;
	ENeoStackIntegrationState State = ENeoStackIntegrationState::Unknown;
	bool bManifestValid = false;
	bool bBackingPluginsInstalled = false;
	bool bBackingPluginsEnabled = false;
	bool bModuleBinaryPresent = false;
	bool bManuallyDisabled = false;
	bool bLoadAttempted = false;
	bool bLoaded = false;
	bool bActive = false;
	bool bRestartRequired = false;
	EModuleLoadResult LoadResult = EModuleLoadResult::Success;
	FString FailureMessage;
	TMap<FString, bool> InstalledPlugins;
	TMap<FString, bool> EnabledPlugins;
};
