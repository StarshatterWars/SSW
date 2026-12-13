// Copyright 2026 Betide Studio. All Rights Reserved.

#ifndef WITH_NSAI_EPICTOOLSETS_INTEGRATION
#define WITH_NSAI_EPICTOOLSETS_INTEGRATION 0
#endif
#if WITH_NSAI_EPICTOOLSETS_INTEGRATION
#include "Modules/ModuleManager.h"
#include "NeoStackAIModule.h"
#include "Extensions/NeoStackExtensionRegistrar.h"
#include "EpicToolsetsExtensionBinding.h"
#include "EpicSkillCatalogue.h"
#include "NSAIEpicToolsetsSettings.h"

#include "AssetRegistry/AssetRegistryModule.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "Editor.h"
#include "Misc/CoreDelegates.h"

namespace
{
	FNeoStackExtensionDescriptor BuildEpicToolsetsDescriptor()
	{
		FNeoStackExtensionDescriptor Descriptor;
		Descriptor.ExtensionId = NSAIEpicToolsetsExtension::ExtensionId;
		Descriptor.DisplayName = TEXT("Epic Toolsets");
		Descriptor.ModuleName = TEXT("NSAI_EpicToolsets_Integration");
		Descriptor.Vendor = TEXT("Betide Studio");
		Descriptor.Version = TEXT("0.1.0");
		Descriptor.Category = TEXT("integration");
		Descriptor.Description = TEXT("UE 5.8 Epic toolsets interop: import Epic AgentSkill assets into the NeoStack skill catalogue, allow-listed AgentSkill write-through, FileSandbox lifecycle verbs, and a live coverage matrix of the Experimental/Toolsets plugins versus NeoStack verbs.");
		Descriptor.bIsBuiltIn = false;
		Descriptor.Tags = { TEXT("lua"), TEXT("epic"), TEXT("toolsets"), TEXT("sandbox"), TEXT("skills"), TEXT("ai") };
		Descriptor.State = ENeoStackExtensionState::Active;
		return Descriptor;
	}
}

class FNSAI_EpicToolsetsModule : public IModuleInterface
{
public:
	virtual void StartupModule() override
	{
		FNeoStackExtensionRegistrar& Registrar = FNeoStackExtensionRegistrar::Get();
		Registrar.RegisterExtension(BuildEpicToolsetsDescriptor());
		Registrar.RegisterLuaBinding(
			NSAIEpicToolsetsExtension::ExtensionId,
			TEXT("EpicSkills"),
			TArray<FLuaFunctionDoc>(NSAIEpicToolsetsExtension::GetEpicSkillsLuaDocs()),
			FLuaBindingFunc::CreateStatic(&NSAIEpicToolsetsExtension::BindEpicSkillsLua));
		Registrar.RegisterLuaBinding(
			NSAIEpicToolsetsExtension::ExtensionId,
			TEXT("FileSandbox"),
			TArray<FLuaFunctionDoc>(NSAIEpicToolsetsExtension::GetFileSandboxLuaDocs()),
			FLuaBindingFunc::CreateStatic(&NSAIEpicToolsetsExtension::BindFileSandboxLua));
		Registrar.RegisterLuaBinding(
			NSAIEpicToolsetsExtension::ExtensionId,
			TEXT("EpicToolsetsMatrix"),
			TArray<FLuaFunctionDoc>(NSAIEpicToolsetsExtension::GetMatrixLuaDocs()),
			FLuaBindingFunc::CreateStatic(&NSAIEpicToolsetsExtension::BindMatrixLua));

		// Deferred catalogue import: wait for the asset registry so Blueprint skills are
		// discoverable, and never run in commandlets (the mirror only serves agents).
		if (GIsEditor && !IsRunningCommandlet())
		{
			if (GEditor)
			{
				// LoadingPhase None: the integration manager loads this module after engine
				// init, so OnPostEngineInit has already fired.
				OnPostEngineInit();
			}
			else
			{
				PostEngineInitHandle = FCoreDelegates::GetOnPostEngineInit().AddRaw(this, &FNSAI_EpicToolsetsModule::OnPostEngineInit);
			}
		}
	}

	virtual void ShutdownModule() override
	{
		if (PostEngineInitHandle.IsValid())
		{
			FCoreDelegates::GetOnPostEngineInit().Remove(PostEngineInitHandle);
			PostEngineInitHandle.Reset();
		}
		if (FilesLoadedHandle.IsValid() && FModuleManager::Get().IsModuleLoaded(TEXT("AssetRegistry")))
		{
			FAssetRegistryModule::GetRegistry().OnFilesLoaded().Remove(FilesLoadedHandle);
			FilesLoadedHandle.Reset();
		}
		FNeoStackExtensionRegistrar::Get().UnregisterAllForExtension(NSAIEpicToolsetsExtension::ExtensionId);
	}

private:
	void OnPostEngineInit()
	{
		const UNSAIEpicToolsetsSettings* Settings = GetDefault<UNSAIEpicToolsetsSettings>();
		if (!Settings || !Settings->bImportEpicSkillsIntoCatalogue || !FModuleManager::Get().IsModuleLoaded(TEXT("AssetRegistry")))
		{
			return;
		}
		IAssetRegistry& Registry = FAssetRegistryModule::GetRegistry();
		if (Registry.IsLoadingAssets())
		{
			FilesLoadedHandle = Registry.OnFilesLoaded().AddRaw(this, &FNSAI_EpicToolsetsModule::ImportCatalogue);
		}
		else
		{
			ImportCatalogue();
		}
	}

	void ImportCatalogue()
	{
		if (FilesLoadedHandle.IsValid() && FModuleManager::Get().IsModuleLoaded(TEXT("AssetRegistry")))
		{
			FAssetRegistryModule::GetRegistry().OnFilesLoaded().Remove(FilesLoadedHandle);
			FilesLoadedHandle.Reset();
		}
		NSAIEpicSkillCatalogue::FImportOptions Options;
		NSAIEpicSkillCatalogue::FImportReport Report;
		if (!NSAIEpicSkillCatalogue::ImportAll(Options, Report))
		{
			UE_LOG(LogNeoStackAI, Log, TEXT("EpicToolsets: catalogue import skipped (%s)"), *Report.Error);
		}
	}

	FDelegateHandle PostEngineInitHandle;
	FDelegateHandle FilesLoadedHandle;
};

IMPLEMENT_MODULE(FNSAI_EpicToolsetsModule, NSAI_EpicToolsets_Integration)

#else
#include "Modules/ModuleManager.h"
class FNSAIEpicToolsetsIntegrationUnavailableModule : public IModuleInterface {};
IMPLEMENT_MODULE(FNSAIEpicToolsetsIntegrationUnavailableModule, NSAI_EpicToolsets_Integration)
#endif
