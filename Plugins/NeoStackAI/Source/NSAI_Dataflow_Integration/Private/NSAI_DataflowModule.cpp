#ifndef WITH_NSAI_DATAFLOW_INTEGRATION
#define WITH_NSAI_DATAFLOW_INTEGRATION 0
#endif
#if WITH_NSAI_DATAFLOW_INTEGRATION
#include "Modules/ModuleManager.h"
#include "NeoStackAIModule.h"
#include "Extensions/NeoStackExtensionRegistrar.h"
#include "Blueprint/AssetTypeAliasRegistry.h"
#include "DataflowExtensionBinding.h"

namespace
{
	const TCHAR* DataflowExtensionId = TEXT("neostack.dataflow");

	TMap<FString, FString> BuildDataflowAssetAliases()
	{
		return {
			{ TEXT("dataflow"), TEXT("/Script/DataflowEngine.Dataflow") },
			{ TEXT("dataflow_graph"), TEXT("/Script/DataflowEngine.Dataflow") }
		};
	}

	TArray<FString> BuildDataflowAssetAliasNames()
	{
		return { TEXT("dataflow"), TEXT("dataflow_graph") };
	}

	FNeoStackExtensionDescriptor BuildDataflowDescriptor()
	{
		FNeoStackExtensionDescriptor Descriptor;
		Descriptor.ExtensionId = DataflowExtensionId;
		Descriptor.DisplayName = TEXT("Dataflow");
		Descriptor.ModuleName = TEXT("NSAI_Dataflow_Integration");
		Descriptor.Vendor = TEXT("Betide Studio");
		Descriptor.Version = TEXT("0.1.0");
		Descriptor.Category = TEXT("integration");
		Descriptor.Description = TEXT("Edit UE Dataflow graphs used for procedural geometry and asset-processing pipelines, including fracture preparation.");
		Descriptor.bIsBuiltIn = false;
		Descriptor.Tags = { TEXT("lua"), TEXT("dataflow"), TEXT("graph") };
#if ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 5
		Descriptor.State = ENeoStackExtensionState::Active;
#else
		Descriptor.State = ENeoStackExtensionState::Unavailable;
		Descriptor.StatusMessage = TEXT("Dataflow support requires UE 5.5+.");
#endif
		return Descriptor;
	}
}

class FNSAI_DataflowModule : public IModuleInterface
{
public:
	virtual void StartupModule() override
	{
		NeoAssetTypeAliases::RegisterAliases(BuildDataflowAssetAliases());

		FNeoStackExtensionRegistrar& Registrar = FNeoStackExtensionRegistrar::Get();
		Registrar.RegisterExtension(BuildDataflowDescriptor());
		Registrar.RegisterLuaBinding(
			DataflowExtensionId,
			TEXT("Dataflow"),
			TArray<FLuaFunctionDoc>(NSAIDataflowExtension::GetDataflowLuaDocs()),
			FLuaBindingFunc::CreateStatic(&NSAIDataflowExtension::BindDataflowLua));
	}

	virtual void ShutdownModule() override
	{
		FNeoStackExtensionRegistrar::Get().UnregisterAllForExtension(DataflowExtensionId);
		NeoAssetTypeAliases::UnregisterAliases(BuildDataflowAssetAliasNames());
	}
};

IMPLEMENT_MODULE(FNSAI_DataflowModule, NSAI_Dataflow_Integration)

#else
#include "Modules/ModuleManager.h"
class FNSAIDataflowIntegrationUnavailableModule : public IModuleInterface {};
IMPLEMENT_MODULE(FNSAIDataflowIntegrationUnavailableModule, NSAI_Dataflow_Integration)
#endif
