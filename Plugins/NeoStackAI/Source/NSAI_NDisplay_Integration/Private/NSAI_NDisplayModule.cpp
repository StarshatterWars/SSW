#ifndef WITH_NSAI_NDISPLAY_INTEGRATION
#define WITH_NSAI_NDISPLAY_INTEGRATION 0
#endif
#if WITH_NSAI_NDISPLAY_INTEGRATION
#include "Modules/ModuleManager.h"
#include "NeoStackAIModule.h"
#include "Extensions/NeoStackExtensionRegistrar.h"
#include "NDisplayExtensionBinding.h"

namespace
{
	const TCHAR* NDisplayExtensionId = TEXT("neostack.ndisplay");

	FNeoStackExtensionDescriptor BuildNDisplayDescriptor()
	{
		FNeoStackExtensionDescriptor Descriptor;
		Descriptor.ExtensionId = NDisplayExtensionId;
		Descriptor.DisplayName = TEXT("nDisplay");
		Descriptor.ModuleName = TEXT("NSAI_NDisplay_Integration");
		Descriptor.Vendor = TEXT("Betide Studio");
		Descriptor.Version = TEXT("0.1.0");
		Descriptor.Category = TEXT("integration");
		Descriptor.Description = TEXT("Configure nDisplay clusters, viewports, and stages for LED-wall and multi-display virtual production.");
		Descriptor.bIsBuiltIn = false;
		Descriptor.Tags = { TEXT("lua"), TEXT("ndisplay"), TEXT("virtualproduction") };
#ifdef NSAI_NDISPLAY_DISABLED
		Descriptor.State = ENeoStackExtensionState::Unavailable;
		Descriptor.StatusMessage = TEXT("Compiled without nDisplay dependencies.");
#else
		Descriptor.State = ENeoStackExtensionState::Active;
#endif
		return Descriptor;
	}
}

class FNSAI_NDisplayModule : public IModuleInterface
{
public:
	virtual void StartupModule() override
	{
		FNeoStackExtensionRegistrar& Registrar = FNeoStackExtensionRegistrar::Get();
		Registrar.RegisterExtension(BuildNDisplayDescriptor());
		Registrar.RegisterLuaBinding(
			NDisplayExtensionId,
			TEXT("NDisplay"),
			TArray<FLuaFunctionDoc>(NSAINDisplayExtension::GetNDisplayLuaDocs()),
			FLuaBindingFunc::CreateStatic(&NSAINDisplayExtension::BindNDisplayLua));
	}

	virtual void ShutdownModule() override
	{
		FNeoStackExtensionRegistrar::Get().UnregisterAllForExtension(NDisplayExtensionId);
	}
};

IMPLEMENT_MODULE(FNSAI_NDisplayModule, NSAI_NDisplay_Integration)

#else
#include "Modules/ModuleManager.h"
class FNSAINDisplayIntegrationUnavailableModule : public IModuleInterface {};
IMPLEMENT_MODULE(FNSAINDisplayIntegrationUnavailableModule, NSAI_NDisplay_Integration)
#endif
