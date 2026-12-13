#ifndef WITH_NSAI_STATETREE_INTEGRATION
#define WITH_NSAI_STATETREE_INTEGRATION 0
#endif
#if WITH_NSAI_STATETREE_INTEGRATION
#include "Modules/ModuleManager.h"
#include "NeoStackAIModule.h"
#include "Extensions/NeoStackExtensionRegistrar.h"
#include "StateTreeExtensionBinding.h"
#include "StateTree.h"

namespace
{
	const TCHAR* StateTreeExtensionId = TEXT("neostack.statetree");

	FNeoStackExtensionDescriptor BuildStateTreeDescriptor()
	{
		FNeoStackExtensionDescriptor Descriptor;
		Descriptor.ExtensionId = StateTreeExtensionId;
		Descriptor.DisplayName = TEXT("StateTree");
		Descriptor.ModuleName = TEXT("NSAI_StateTree_Integration");
		Descriptor.Vendor = TEXT("Betide Studio");
		Descriptor.Version = TEXT("0.1.0");
		Descriptor.Category = TEXT("integration");
		Descriptor.Description = TEXT("Design hierarchical state machines for AI behavior and gameplay logic.");
		Descriptor.bIsBuiltIn = false;
		Descriptor.Tags = { TEXT("lua"), TEXT("statetree"), TEXT("ai") };
		Descriptor.State = ENeoStackExtensionState::Active;
		return Descriptor;
	}
}

class FNSAI_StateTreeModule : public IModuleInterface
{
public:
    virtual void StartupModule() override
	{
		FNeoStackExtensionRegistrar& Registrar = FNeoStackExtensionRegistrar::Get();
		Registrar.RegisterExtension(BuildStateTreeDescriptor());
		Registrar.RegisterAssetCapability(
			StateTreeExtensionId,
			TEXT("StateTree"),
			TEXT("_enrich_state_tree"),
			[](UObject* Asset) -> bool
			{
				return Asset && Asset->GetClass() == UStateTree::StaticClass();
			});
		Registrar.RegisterLuaBinding(
			StateTreeExtensionId,
			TEXT("StateTree"),
			TArray<FLuaFunctionDoc>(NSAIStateTreeExtension::GetStateTreeLuaDocs()),
			FLuaBindingFunc::CreateStatic(&NSAIStateTreeExtension::BindStateTreeLua));
	}

    virtual void ShutdownModule() override
	{
		FNeoStackExtensionRegistrar::Get().UnregisterAllForExtension(StateTreeExtensionId);
	}
};
IMPLEMENT_MODULE(FNSAI_StateTreeModule, NSAI_StateTree_Integration)

#else
#include "Modules/ModuleManager.h"
class FNSAIStateTreeIntegrationUnavailableModule : public IModuleInterface {};
IMPLEMENT_MODULE(FNSAIStateTreeIntegrationUnavailableModule, NSAI_StateTree_Integration)
#endif
