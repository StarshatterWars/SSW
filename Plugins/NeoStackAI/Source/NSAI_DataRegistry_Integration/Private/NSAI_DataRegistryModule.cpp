#ifndef WITH_NSAI_DATAREGISTRY_INTEGRATION
#define WITH_NSAI_DATAREGISTRY_INTEGRATION 0
#endif
#if WITH_NSAI_DATAREGISTRY_INTEGRATION
#include "Modules/ModuleManager.h"
#include "NeoStackAIModule.h"
#include "Extensions/NeoStackExtensionRegistrar.h"
#include "Blueprint/AssetTypeAliasRegistry.h"
#include "DataRegistryExtensionBinding.h"

namespace
{
	const TCHAR* DataRegistryExtensionId = TEXT("neostack.dataregistry");

	TMap<FString, FString> BuildDataRegistryAssetAliases()
	{
		return {
			{ TEXT("dataregistry"), TEXT("/Script/DataRegistry.DataRegistry") },
			{ TEXT("data_registry"), TEXT("/Script/DataRegistry.DataRegistry") }
		};
	}

	TArray<FString> BuildDataRegistryAssetAliasNames()
	{
		return { TEXT("dataregistry"), TEXT("data_registry") };
	}

	FNeoStackExtensionDescriptor BuildDataRegistryDescriptor()
	{
		FNeoStackExtensionDescriptor Descriptor;
		Descriptor.ExtensionId = DataRegistryExtensionId;
		Descriptor.DisplayName = TEXT("Data Registry");
		Descriptor.ModuleName = TEXT("NSAI_DataRegistry_Integration");
		Descriptor.Vendor = TEXT("Betide Studio");
		Descriptor.Version = TEXT("0.1.0");
		Descriptor.Category = TEXT("integration");
		Descriptor.Description = TEXT("Author Data Registry assets and DataTable-backed registry sources for gameplay data lookup.");
		Descriptor.bIsBuiltIn = false;
		Descriptor.Tags = { TEXT("lua"), TEXT("data-registry"), TEXT("ai") };
		Descriptor.State = ENeoStackExtensionState::Active;
		return Descriptor;
	}
}

class FNSAI_DataRegistryModule : public IModuleInterface
{
public:
	virtual void StartupModule() override
	{
		NeoAssetTypeAliases::RegisterAliases(BuildDataRegistryAssetAliases());

		FNeoStackExtensionRegistrar& Registrar = FNeoStackExtensionRegistrar::Get();
		Registrar.RegisterExtension(BuildDataRegistryDescriptor());
		Registrar.RegisterAssetCapability(
			DataRegistryExtensionId,
			TEXT("DataRegistry"),
			TEXT("_enrich_data_registry"),
			[](UObject* Asset) -> bool
			{
				return Asset && Asset->GetClass()->GetName() == TEXT("DataRegistry");
			});
		Registrar.RegisterLuaBinding(
			DataRegistryExtensionId,
			TEXT("DataRegistry"),
			TArray<FLuaFunctionDoc>(NSAIDataRegistryExtension::GetDataRegistryLuaDocs()),
			FLuaBindingFunc::CreateStatic(&NSAIDataRegistryExtension::BindDataRegistryLua));
	}

	virtual void ShutdownModule() override
	{
		FNeoStackExtensionRegistrar::Get().UnregisterAllForExtension(DataRegistryExtensionId);
		NeoAssetTypeAliases::UnregisterAliases(BuildDataRegistryAssetAliasNames());
	}
};

IMPLEMENT_MODULE(FNSAI_DataRegistryModule, NSAI_DataRegistry_Integration)

#else
#include "Modules/ModuleManager.h"
class FNSAIDataRegistryIntegrationUnavailableModule : public IModuleInterface {};
IMPLEMENT_MODULE(FNSAIDataRegistryIntegrationUnavailableModule, NSAI_DataRegistry_Integration)
#endif
