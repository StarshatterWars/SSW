#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Extensions/NeoStackIntegrationManager.h"
#include "Extensions/NeoStackIntegrationSettings.h"
#include "Extensions/NeoStackExtensionProjectService.h"
#include "Interfaces/IPluginManager.h"
#include "ModuleDescriptor.h"
#include "Modules/ModuleManager.h"
#include "PluginDescriptor.h"

namespace
{
	int32 GetFoldedModuleDescriptorCount(FAutomationTestBase& Test)
	{
		const TSharedPtr<IPlugin> CorePlugin = IPluginManager::Get().FindPlugin(TEXT("NeoStackAI"));
		if (!CorePlugin.IsValid())
		{
			Test.AddError(TEXT("NeoStackAI plugin descriptor is unavailable."));
			return 0;
		}

		int32 Count = 0;
		for (const FModuleDescriptor& Module : CorePlugin->GetDescriptor().Modules)
		{
			Count += Module.Name.ToString().EndsWith(TEXT("_Integration")) ? 1 : 0;
		}
		return Count;
	}

	const FNeoStackIntegrationRuntimeStatus* GetWaveTableStatus(FAutomationTestBase& Test)
	{
		const FNeoStackIntegrationRuntimeStatus* Status =
			FNeoStackIntegrationManager::Get().FindStatus(TEXT("neostack.wavetable"));
		if (!Status)
		{
			Test.AddError(TEXT("WaveTable integration status was not created."));
		}
		return Status;
	}

	const FNeoStackIntegrationRuntimeStatus* GetChaosOutfitStatus(FAutomationTestBase& Test)
	{
		const FNeoStackIntegrationRuntimeStatus* Status =
			FNeoStackIntegrationManager::Get().FindStatus(TEXT("neostack.chaosoutfit"));
		if (!Status)
		{
			Test.AddError(TEXT("Chaos Outfit integration status was not created."));
		}
		return Status;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FNeoStackEnabledBackingPluginRuntimeTest,
	"NeoStack.IntegrationFold.Runtime.EnabledBackingPlugin",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNeoStackEnabledBackingPluginRuntimeTest::RunTest(const FString& Parameters)
{
	TestTrue(TEXT("WaveTable is installed"), IPluginManager::Get().FindPlugin(TEXT("WaveTable")).IsValid());
	TestTrue(TEXT("WaveTable is enabled for this session"), IPluginManager::Get().FindEnabledPlugin(TEXT("WaveTable")).IsValid());
	const FNeoStackIntegrationRuntimeStatus* Status = GetWaveTableStatus(*this);
	if (!Status)
	{
		return false;
	}
	TestEqual(TEXT("integration is active"), Status->State, ENeoStackIntegrationState::Active);
	TestTrue(TEXT("loader attempted the folded module"), Status->bLoadAttempted);
	TestTrue(TEXT("folded module loaded"), Status->bLoaded);
	TestTrue(TEXT("runtime descriptor is active"), Status->bActive);
	TestTrue(TEXT("module manager reports the folded module loaded"), FModuleManager::Get().IsModuleLoaded(Status->Descriptor.ModuleName));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FNeoStackDisabledBackingPluginRuntimeTest,
	"NeoStack.IntegrationFold.Runtime.DisabledBackingPlugin",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNeoStackDisabledBackingPluginRuntimeTest::RunTest(const FString& Parameters)
{
	TestTrue(TEXT("ChaosOutfitAsset remains installed"), IPluginManager::Get().FindPlugin(TEXT("ChaosOutfitAsset")).IsValid());
	TestTrue(TEXT("ChaosClothAsset remains installed"), IPluginManager::Get().FindPlugin(TEXT("ChaosClothAsset")).IsValid());
	TestFalse(TEXT("ChaosOutfitAsset remains disabled"), IPluginManager::Get().FindEnabledPlugin(TEXT("ChaosOutfitAsset")).IsValid());
	TestFalse(TEXT("ChaosClothAsset remains disabled"), IPluginManager::Get().FindEnabledPlugin(TEXT("ChaosClothAsset")).IsValid());
	const FNeoStackIntegrationRuntimeStatus* Status = GetChaosOutfitStatus(*this);
	if (!Status)
	{
		return false;
	}
	TestEqual(TEXT("disabled backing plugin is reported"), Status->State, ENeoStackIntegrationState::BackingPluginDisabled);
	TestFalse(TEXT("loader did not attempt the folded module"), Status->bLoadAttempted);
	TestFalse(TEXT("folded module did not load"), Status->bLoaded);
	TestFalse(TEXT("runtime descriptor is not active"), Status->bActive);
	TestFalse(TEXT("module manager reports the folded module unloaded"), FModuleManager::Get().IsModuleLoaded(Status->Descriptor.ModuleName));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FNeoStackManualOverrideRuntimeTest,
	"NeoStack.IntegrationFold.Runtime.ManualOverride",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNeoStackManualOverrideRuntimeTest::RunTest(const FString& Parameters)
{
	TestTrue(TEXT("WaveTable is enabled for the override scenario"), IPluginManager::Get().FindEnabledPlugin(TEXT("WaveTable")).IsValid());
	const UNeoStackIntegrationUserSettings* Settings = GetDefault<UNeoStackIntegrationUserSettings>();
	TestTrue(TEXT("per-user override is present"), Settings && Settings->IsDisabled(TEXT("neostack.wavetable")));
	const FNeoStackIntegrationRuntimeStatus* Status = GetWaveTableStatus(*this);
	if (!Status)
	{
		return false;
	}
	TestEqual(TEXT("manual override is reported"), Status->State, ENeoStackIntegrationState::DisabledByOverride);
	TestTrue(TEXT("runtime status records the override"), Status->bManuallyDisabled);
	TestFalse(TEXT("loader did not attempt the folded module"), Status->bLoadAttempted);
	TestFalse(TEXT("folded module did not load"), Status->bLoaded);
	TestFalse(TEXT("module manager reports the folded module unloaded"), FModuleManager::Get().IsModuleLoaded(Status->Descriptor.ModuleName));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FNeoStackRuntimeStatusInvariantTest,
	"NeoStack.IntegrationFold.Runtime.General.StatusInvariants",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNeoStackRuntimeStatusInvariantTest::RunTest(const FString& Parameters)
{
	const FNeoStackIntegrationManager& Manager = FNeoStackIntegrationManager::Get();
	const TArray<FNeoStackIntegrationRuntimeStatus>& Statuses = Manager.GetStatuses();
	const int32 FoldedDescriptorCount = GetFoldedModuleDescriptorCount(*this);
	TestTrue(TEXT("plugin descriptor declares folded integrations"), FoldedDescriptorCount > 0);
	TestEqual(TEXT("catalog covers every folded module descriptor"), Manager.GetCatalog().GetIntegrations().Num(), FoldedDescriptorCount);
	TestEqual(TEXT("all folded integrations have runtime statuses"), Statuses.Num(), FoldedDescriptorCount);

	TSet<FString> ExtensionIds;
	for (const FNeoStackIntegrationRuntimeStatus& Status : Statuses)
	{
		const FString& ExtensionId = Status.Descriptor.ExtensionId;
		TestFalse(*FString::Printf(TEXT("runtime ID is unique: %s"), *ExtensionId), ExtensionIds.Contains(ExtensionId));
		ExtensionIds.Add(ExtensionId);
		TestTrue(*FString::Printf(TEXT("manifest is valid: %s"), *ExtensionId), Status.bManifestValid);

		for (const FString& DependencyId : Status.Descriptor.RequiredIntegrations)
		{
			const FNeoStackIntegrationRuntimeStatus* Dependency = Manager.FindStatus(DependencyId);
			TestNotNull(*FString::Printf(TEXT("dependency exists: %s -> %s"), *ExtensionId, *DependencyId), Dependency);
			if (Status.State == ENeoStackIntegrationState::Active && Dependency)
			{
				TestEqual(*FString::Printf(TEXT("active dependency precedes active dependent: %s -> %s"), *ExtensionId, *DependencyId),
					Dependency->State, ENeoStackIntegrationState::Active);
			}
		}

		switch (Status.State)
		{
		case ENeoStackIntegrationState::Active:
			TestTrue(*FString::Printf(TEXT("active integration was attempted: %s"), *ExtensionId), Status.bLoadAttempted);
			TestTrue(*FString::Printf(TEXT("active integration loaded: %s"), *ExtensionId), Status.bLoaded);
			TestTrue(*FString::Printf(TEXT("active integration registered: %s"), *ExtensionId), Status.bActive);
			TestTrue(*FString::Printf(TEXT("module manager agrees: %s"), *ExtensionId),
				FModuleManager::Get().IsModuleLoaded(Status.Descriptor.ModuleName));
			break;
		case ENeoStackIntegrationState::DisabledByOverride:
		case ENeoStackIntegrationState::BackingPluginMissing:
		case ENeoStackIntegrationState::BackingPluginDisabled:
		case ENeoStackIntegrationState::DependencyUnavailable:
		case ENeoStackIntegrationState::ModuleUnavailable:
			TestFalse(*FString::Printf(TEXT("ineligible integration was not attempted: %s"), *ExtensionId), Status.bLoadAttempted);
			TestFalse(*FString::Printf(TEXT("ineligible integration is not loaded: %s"), *ExtensionId), Status.bLoaded);
			break;
		case ENeoStackIntegrationState::LoadFailed:
			TestTrue(*FString::Printf(TEXT("load failure has a message: %s"), *ExtensionId), !Status.FailureMessage.IsEmpty());
			break;
		case ENeoStackIntegrationState::RestartRequired:
			// Only reachable after an in-session override toggle that disagrees with what
			// this session loaded: disabled-but-loaded, or re-enabled-but-never-loaded.
			TestTrue(*FString::Printf(TEXT("restart-required flag is set: %s"), *ExtensionId), Status.bRestartRequired);
			TestTrue(*FString::Printf(TEXT("restart-required has a message: %s"), *ExtensionId), !Status.FailureMessage.IsEmpty());
			TestEqual(*FString::Printf(TEXT("restart-required means override disagrees with session: %s"), *ExtensionId),
				Status.bLoaded, Status.bManuallyDisabled);
			break;
		default:
			AddError(FString::Printf(TEXT("Unexpected terminal runtime state for '%s': %d"), *ExtensionId, static_cast<int32>(Status.State)));
			break;
		}
	}

	TestFalse(TEXT("ACF is not folded"), ExtensionIds.Contains(TEXT("neostack.acf")));
	TestFalse(TEXT("BlueprintAssist is not folded"), ExtensionIds.Contains(TEXT("neostack.blueprintassist")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FNeoStackCompatibilityServiceShapeTest,
	"NeoStack.IntegrationFold.Runtime.General.IntegrationServiceShape",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNeoStackCompatibilityServiceShapeTest::RunTest(const FString& Parameters)
{
	const TArray<FNeoStackManagedExtension> Extensions = FNeoStackExtensionProjectService::GetManagedExtensions();
	const int32 FoldedDescriptorCount = GetFoldedModuleDescriptorCount(*this);
	TestTrue(TEXT("plugin descriptor declares folded integrations"), FoldedDescriptorCount > 0);
	TestEqual(TEXT("integration service exposes all folded integrations"), Extensions.Num(), FoldedDescriptorCount);
	TSet<FString> LegacyPluginNames;
	for (const FNeoStackManagedExtension& Extension : Extensions)
	{
		TestFalse(*FString::Printf(TEXT("legacy plugin name is unique: %s"), *Extension.PluginName),
			LegacyPluginNames.Contains(Extension.PluginName));
		LegacyPluginNames.Add(Extension.PluginName);
		const FNeoStackIntegrationRuntimeStatus* Status = FNeoStackIntegrationManager::Get().FindStatus(Extension.ExtensionId);
		TestNotNull(*FString::Printf(TEXT("compatibility row has runtime status: %s"), *Extension.ExtensionId), Status);
		if (Status)
		{
			TestEqual(*FString::Printf(TEXT("dependency shape matches manifest: %s"), *Extension.ExtensionId),
				Extension.Dependencies.Num(), Status->Descriptor.RequiredPlugins.Num());
			TestEqual(*FString::Printf(TEXT("loaded state matches manager: %s"), *Extension.ExtensionId),
				Extension.bLoadedInSession, Status->bLoaded);
			TestEqual(*FString::Printf(TEXT("active state matches manager: %s"), *Extension.ExtensionId),
				Extension.bActiveInSession, Status->bActive);
		}
	}
	TestFalse(TEXT("ACF is not exposed as a folded integration"), LegacyPluginNames.Contains(TEXT("NeoStackAI_ACF")));
	TestFalse(TEXT("BlueprintAssist is not exposed as a folded integration"), LegacyPluginNames.Contains(TEXT("NeoStackAI_BlueprintAssist")));
	return true;
}

#endif
