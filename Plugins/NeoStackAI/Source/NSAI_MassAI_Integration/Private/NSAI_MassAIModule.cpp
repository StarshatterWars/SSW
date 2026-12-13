#ifndef WITH_NSAI_MASSAI_INTEGRATION
#define WITH_NSAI_MASSAI_INTEGRATION 0
#endif
#if WITH_NSAI_MASSAI_INTEGRATION
#include "Modules/ModuleManager.h"
#include "NeoStackAIModule.h"
#include "Extensions/NeoStackExtensionRegistrar.h"
#include "MassAIExtensionBinding.h"

namespace
{
	const TCHAR* MassAIExtensionId = TEXT("neostack.massai");

	FNeoStackExtensionDescriptor BuildMassAIDescriptor()
	{
		FNeoStackExtensionDescriptor Descriptor;
		Descriptor.ExtensionId = MassAIExtensionId;
		Descriptor.DisplayName = TEXT("Mass AI");
		Descriptor.ModuleName = TEXT("NSAI_MassAI_Integration");
		Descriptor.Vendor = TEXT("Betide Studio");
		Descriptor.Version = TEXT("0.1.0");
		Descriptor.Category = TEXT("integration");
		Descriptor.Description = TEXT("Build large-scale agent simulations — Mass entities, Zone Graph navigation, and Mass Crowd setups.");
		Descriptor.bIsBuiltIn = false;
		Descriptor.Tags = { TEXT("lua"), TEXT("massai"), TEXT("crowd"), TEXT("zonegraph") };
		Descriptor.State = ENeoStackExtensionState::Active;
		return Descriptor;
	}
}

class FNSAI_MassAIModule : public IModuleInterface
{
public:
	virtual void StartupModule() override
	{
		FNeoStackExtensionRegistrar& Registrar = FNeoStackExtensionRegistrar::Get();
		Registrar.RegisterExtension(BuildMassAIDescriptor());
		Registrar.RegisterLuaBinding(
			MassAIExtensionId,
			TEXT("MassAI"),
			TArray<FLuaFunctionDoc>(NSAIMassAIExtension::GetMassAILuaDocs()),
			FLuaBindingFunc::CreateStatic(&NSAIMassAIExtension::BindMassAILua));
	}

	virtual void ShutdownModule() override
	{
		FNeoStackExtensionRegistrar::Get().UnregisterAllForExtension(MassAIExtensionId);
	}
};

IMPLEMENT_MODULE(FNSAI_MassAIModule, NSAI_MassAI_Integration)

#else
#include "Modules/ModuleManager.h"
class FNSAIMassAIIntegrationUnavailableModule : public IModuleInterface {};
IMPLEMENT_MODULE(FNSAIMassAIIntegrationUnavailableModule, NSAI_MassAI_Integration)
#endif
