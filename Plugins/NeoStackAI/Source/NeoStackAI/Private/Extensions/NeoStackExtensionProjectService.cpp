// Copyright 2026 Betide Studio. All Rights Reserved.

#include "Extensions/NeoStackExtensionProjectService.h"

#include "NeoStackAIModule.h"
#include "Extensions/NeoStackExtensionRegistry.h"
#include "Extensions/NeoStackIntegrationManager.h"
#include "Extensions/NeoStackIntegrationSettings.h"
#include "HAL/FileManager.h"
#include "Interfaces/IPluginManager.h"
#include "Interfaces/IProjectManager.h"
#include "Misc/Paths.h"
#include "ProjectDescriptor.h"

namespace
{

const FNeoStackIntegrationDescriptor* FindIntegrationByLegacyPluginName(const FString& PluginName)
{
	for (const FNeoStackIntegrationDescriptor& Descriptor :
		FNeoStackIntegrationManager::Get().GetCatalog().GetIntegrations())
	{
		if (Descriptor.LegacyPluginName.Equals(PluginName, ESearchCase::IgnoreCase))
		{
			return &Descriptor;
		}
	}
	return nullptr;
}

FString HumanizeLegacyPluginName(FString PluginName)
{
	PluginName.RemoveFromStart(TEXT("NeoStackAI_"), ESearchCase::CaseSensitive);
	FString Result;
	Result.Reserve(PluginName.Len() + 8);
	for (int32 Index = 0; Index < PluginName.Len(); ++Index)
	{
		const TCHAR Current = PluginName[Index];
		if (Current == TEXT('_') || Current == TEXT('-'))
		{
			if (!Result.IsEmpty() && !Result.EndsWith(TEXT(" ")))
			{
				Result.AppendChar(TEXT(' '));
			}
			continue;
		}

		const bool bHasPrevious = Index > 0;
		const bool bHasNext = Index + 1 < PluginName.Len();
		const bool bStartsWord = bHasPrevious && FChar::IsUpper(Current)
			&& (FChar::IsLower(PluginName[Index - 1])
				|| (bHasNext && FChar::IsUpper(PluginName[Index - 1]) && FChar::IsLower(PluginName[Index + 1])));
		if (bStartsWord && !Result.EndsWith(TEXT(" ")))
		{
			Result.AppendChar(TEXT(' '));
		}
		Result.AppendChar(Current);
	}
	return Result.TrimStartAndEnd();
}

ENeoStackExtensionState ToExtensionRuntimeState(ENeoStackIntegrationState State)
{
	switch (State)
	{
	case ENeoStackIntegrationState::Active:
		return ENeoStackExtensionState::Active;
	case ENeoStackIntegrationState::LoadFailed:
	case ENeoStackIntegrationState::InvalidManifest:
		return ENeoStackExtensionState::Failed;
	case ENeoStackIntegrationState::ModuleUnavailable:
	case ENeoStackIntegrationState::BackingPluginMissing:
		return ENeoStackExtensionState::Unavailable;
	default:
		return ENeoStackExtensionState::Registered;
	}
}

bool CanRestartResolve(ENeoStackIntegrationState State)
{
	switch (State)
	{
	case ENeoStackIntegrationState::Active:
	case ENeoStackIntegrationState::DisabledByOverride:
	case ENeoStackIntegrationState::BackingPluginDisabled:
	case ENeoStackIntegrationState::RestartRequired:
		return true;
	default:
		return false;
	}
}

} // namespace

bool FNeoStackExtensionProjectService::IsPluginManaged(const FString& PluginName)
{
	return FindIntegrationByLegacyPluginName(PluginName) != nullptr;
}

TArray<FNeoStackManagedExtension> FNeoStackExtensionProjectService::GetManagedExtensions()
{
	TArray<FNeoStackManagedExtension> Result;
	const FNeoStackIntegrationManager& Manager = FNeoStackIntegrationManager::Get();
	UNeoStackIntegrationUserSettings* UserSettings = GetMutableDefault<UNeoStackIntegrationUserSettings>();
	FString OverrideError;
	const bool bOverridesKnown = UserSettings->ReloadChecked(OverrideError);
	const TArray<FNeoStackExtensionDescriptor> RuntimeExtensions = FNeoStackExtensionRegistry::Get().GetAllExtensions();
	const TSharedPtr<IPlugin> CorePlugin = IPluginManager::Get().FindPlugin(TEXT("NeoStackAI"));
	const FString CoreBaseDir = CorePlugin.IsValid() ? CorePlugin->GetBaseDir() : FString();
	const auto DiskPreferences = NeoStackIntegrations::ReadProjectPreferences(FPaths::GetProjectFilePath());
	const bool bEditorProjectDirty = IProjectManager::Get().IsCurrentProjectDirty();
	const FProjectDescriptor* EditorPreferences = bEditorProjectDirty ? IProjectManager::Get().GetCurrentProject() : nullptr;

	for (const FNeoStackIntegrationRuntimeStatus& Status : Manager.GetStatuses())
	{
		const FNeoStackIntegrationDescriptor& Descriptor = Status.Descriptor;
		FNeoStackManagedExtension Extension;
		Extension.PluginName = Descriptor.LegacyPluginName;
		Extension.ExtensionId = Descriptor.ExtensionId;
		Extension.DisplayName = HumanizeLegacyPluginName(Descriptor.LegacyPluginName);
		Extension.Vendor = TEXT("Betide Studio");
		Extension.Category = TEXT("Integration");
		Extension.StatusMessage = Status.FailureMessage;
		Extension.BaseDir = CoreBaseDir;
		Extension.RuntimeState = ToExtensionRuntimeState(Status.State);
		Extension.bLoadedInSession = Status.bLoaded;
		Extension.bMountedInSession = Status.bLoaded;
		Extension.bActiveInSession = Status.bActive;
		Extension.bCanToggle = true;
		Extension.bIsProjectPlugin = false;
		Extension.bIsInstalledOnEngine = Status.bBackingPluginsInstalled;
		Extension.bExplicitlyLoaded = Status.bLoadAttempted;
		Extension.bEnabledByDefault = false;
		Extension.bIsBuiltIn = true;
		Extension.bProjectPreferencesKnown = DiskPreferences.bSucceeded && bOverridesKnown;
		Extension.ProjectPreferencesError = DiskPreferences.Error;
		if (!bOverridesKnown)
		{
			if (!Extension.ProjectPreferencesError.IsEmpty()) Extension.ProjectPreferencesError += TEXT("\n");
			Extension.ProjectPreferencesError += OverrideError;
		}
		Extension.bEditorProjectDirty = bEditorProjectDirty;

		const bool bManuallyDisabled = UserSettings && UserSettings->IsDisabled(Descriptor.ExtensionId);
		Extension.bHasExplicitProjectEntry = bManuallyDisabled;

		bool bAllBackingPluginsDesired = true;
		bool bAllBackingPreferencesCertain = DiskPreferences.bSucceeded;
		for (const FString& PluginName : Descriptor.RequiredPlugins)
		{
			const TSharedPtr<IPlugin> Plugin = IPluginManager::Get().FindPlugin(PluginName);
			const bool bInstalled = Plugin.IsValid();
			const bool bEnabledInSession = IPluginManager::Get().FindEnabledPlugin(PluginName).IsValid();
			const bool bDiskDefaultEnabled = bInstalled && DiskPreferences.bSucceeded
				&& Plugin->IsEnabledByDefault(!DiskPreferences.bDisableEnginePluginsByDefault);
			const bool bEditorDefaultEnabled = bInstalled && EditorPreferences
				&& Plugin->IsEnabledByDefault(!EditorPreferences->bDisableEnginePluginsByDefault);
			const auto Preference = NeoStackIntegrations::ResolveProjectPreference(DiskPreferences, PluginName,
				bDiskDefaultEnabled, EditorPreferences, bEditorProjectDirty, bEditorDefaultEnabled);
			bAllBackingPluginsDesired &= bInstalled && Preference.bEnabled;
			bAllBackingPreferencesCertain &= Preference.Source == NeoStackIntegrations::EProjectPreferenceSource::ExplicitReference
				|| (Preference.Source == NeoStackIntegrations::EProjectPreferenceSource::PluginDefault && Preference.bEnabled == bEnabledInSession);

			FNeoStackExtensionDependency& Dependency = Extension.Dependencies.AddDefaulted_GetRef();
			Dependency.Name = PluginName;
			Dependency.bOptional = false;
			Dependency.bInstalled = bInstalled;
			Dependency.bEnabled = bEnabledInSession;
			Dependency.bEnabledInProject = Preference.bEnabled;
			Dependency.ProjectPreferenceSource = Preference.Source;
			Dependency.bHasUnsavedEditorPreference = Preference.bHasUnsavedEditorChange;
			Dependency.bEditorPreferenceEnabled = Preference.bEditorEnabled;
			Dependency.EditorPreferenceSource = Preference.EditorSource;
		}

		Extension.bEnabledInProject = bAllBackingPluginsDesired && !bManuallyDisabled;
		Extension.bRestartRequired = bOverridesKnown && (Status.bRestartRequired
			|| (bManuallyDisabled && Extension.bActiveInSession)
			|| (bAllBackingPreferencesCertain && CanRestartResolve(Status.State) && Extension.bEnabledInProject != Extension.bActiveInSession));
		if (Extension.bRestartRequired && (bManuallyDisabled || bAllBackingPreferencesCertain))
		{
			Extension.StatusMessage = Extension.bEnabledInProject
				? TEXT("Restart the editor to activate this integration.")
				: TEXT("Restart the editor to unload this integration.");
		}
		else if (Extension.bRestartRequired && Extension.StatusMessage.IsEmpty())
		{
			Extension.StatusMessage = TEXT("The integration reports that an editor restart is required.");
		}
		if (!Extension.bProjectPreferencesKnown)
		{
			if (!Extension.StatusMessage.IsEmpty()) Extension.StatusMessage += TEXT("\n");
			Extension.StatusMessage += TEXT("Saved plugin preferences are unknown. ") + Extension.ProjectPreferencesError;
		}

		for (const FNeoStackExtensionDescriptor& RuntimeDescriptor : RuntimeExtensions)
		{
			if (!RuntimeDescriptor.ExtensionId.Equals(Descriptor.ExtensionId, ESearchCase::IgnoreCase))
			{
				continue;
			}
			Extension.bHasRuntimeDescriptor = true;
			Extension.DisplayName = RuntimeDescriptor.DisplayName.IsEmpty() ? Extension.DisplayName : RuntimeDescriptor.DisplayName;
			Extension.Description = RuntimeDescriptor.Description;
			Extension.Version = RuntimeDescriptor.Version;
			Extension.Vendor = RuntimeDescriptor.Vendor.IsEmpty() ? Extension.Vendor : RuntimeDescriptor.Vendor;
			Extension.Category = RuntimeDescriptor.Category.IsEmpty() ? Extension.Category : RuntimeDescriptor.Category;
			Extension.bIsThirdParty = RuntimeDescriptor.bIsThirdParty;
			break;
		}

		if (!CoreBaseDir.IsEmpty())
		{
			const FString MetadataPath = FPaths::Combine(
				CoreBaseDir,
				TEXT("Resources"),
				TEXT("Integrations"),
				Descriptor.MetadataPath);
			FNeoStackExtensionUIMetadataLoader::LoadFromFile(
				Descriptor.LegacyPluginName,
				MetadataPath,
				Extension.UIMetadata);
		}
		if (Extension.Description.IsEmpty())
		{
			Extension.Description = Extension.UIMetadata.AgentSummary;
		}

		Result.Add(MoveTemp(Extension));
	}

	Result.Sort([](const FNeoStackManagedExtension& A, const FNeoStackManagedExtension& B)
	{
		return A.DisplayName < B.DisplayName;
	});
	return Result;
}

bool FNeoStackExtensionProjectService::SetProjectExtensionEnabled(
	const FString& PluginName,
	bool bEnabled,
	FString& OutError)
{
	const FNeoStackIntegrationDescriptor* Descriptor = FindIntegrationByLegacyPluginName(PluginName.TrimStartAndEnd());
	if (!Descriptor)
	{
		OutError = FString::Printf(TEXT("Integration '%s' is not managed by NeoStackAI."), *PluginName);
		return false;
	}

	if (!FNeoStackIntegrationManager::Get().SetManualOverride(Descriptor->ExtensionId, !bEnabled))
	{
		OutError = FString::Printf(TEXT("Unable to save the override for '%s'."), *PluginName);
		return false;
	}

	UE_LOG(LogNeoStackAI, Log,
		TEXT("NeoStackIntegration: %s automatic loading for %s"),
		bEnabled ? TEXT("Restored") : TEXT("Disabled"),
		*Descriptor->ExtensionId);
	return true;
}

bool FNeoStackExtensionProjectService::SetProjectExtensionsEnabled(
	const TArray<FString>& PluginNames,
	bool bEnabled,
	FString& OutError)
{
	OutError.Reset();
	if (PluginNames.IsEmpty())
	{
		return true;
	}

	TSet<FString> AllowedPluginNames;
	for (const FNeoStackIntegrationDescriptor& Descriptor :
		FNeoStackIntegrationManager::Get().GetCatalog().GetIntegrations())
	{
		for (const FString& RequiredPlugin : Descriptor.RequiredPlugins)
		{
			AllowedPluginNames.Add(RequiredPlugin);
		}
	}

	TArray<FString> ValidatedNames;
	for (const FString& RawName : PluginNames)
	{
		const FString Name = RawName.TrimStartAndEnd();
		if (Name.IsEmpty())
		{
			continue;
		}
		if (!AllowedPluginNames.Contains(Name))
		{
			OutError = FString::Printf(TEXT("Plugin '%s' is not a declared integration dependency."), *Name);
			return false;
		}
		if (bEnabled && !IPluginManager::Get().FindPlugin(Name).IsValid())
		{
			OutError = FString::Printf(TEXT("Required plugin '%s' is not installed."), *Name);
			return false;
		}
		ValidatedNames.AddUnique(Name);
	}

	const FString ProjectFile = FPaths::GetProjectFilePath();
	if (ProjectFile.IsEmpty())
	{
		OutError = TEXT("Current project file path is not available.");
		return false;
	}

	const auto Result = NeoStackIntegrations::WriteProjectPreferences(ProjectFile, ValidatedNames, bEnabled,
		[] { return IProjectManager::Get().IsCurrentProjectDirty(); },
		[](const FString& Path) { return IProjectManager::Get().LoadProjectFile(Path); });
	OutError = Result.Error;
	if (!Result.bSucceeded)
	{
		return false;
	}
	if (Result.bChanged) IPluginManager::Get().RefreshPluginsList();
	UE_LOG(LogNeoStackAI, Log,
		TEXT("NeoStackIntegration: Marked %d backing plugin(s) %s in %s"),
		ValidatedNames.Num(),
		bEnabled ? TEXT("enabled") : TEXT("disabled"),
		*ProjectFile);
	return true;
}
