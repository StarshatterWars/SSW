#ifndef WITH_NSAI_COMPOSURE_INTEGRATION
#define WITH_NSAI_COMPOSURE_INTEGRATION 0
#endif
#if WITH_NSAI_COMPOSURE_INTEGRATION
#include "Modules/ModuleManager.h"
#include "NeoStackAIModule.h"
#include "Extensions/NeoStackExtensionRegistrar.h"
#include "ComposureExtensionBinding.h"

namespace
{
	const TCHAR* ComposureExtensionId = TEXT("neostack.composure");

	FNeoStackExtensionDescriptor BuildComposureDescriptor()
	{
		FNeoStackExtensionDescriptor Descriptor;
		Descriptor.ExtensionId = ComposureExtensionId;
		Descriptor.DisplayName = TEXT("Composure");
		Descriptor.ModuleName = TEXT("NSAI_Composure_Integration");
		Descriptor.Vendor = TEXT("Betide Studio");
		Descriptor.Version = TEXT("0.1.0");
		Descriptor.Category = TEXT("integration");
		Descriptor.Description = TEXT("Author real-time compositing with the legacy Composure plugin — compositing elements, parent/child layers, input/transform/output passes, render resolution, opacity and target cameras.");
		Descriptor.bIsBuiltIn = false;
		Descriptor.Tags = { TEXT("lua"), TEXT("composure"), TEXT("compositing"), TEXT("vfx") };
		Descriptor.State = ENeoStackExtensionState::Active;
		return Descriptor;
	}
}

class FNSAI_ComposureModule : public IModuleInterface
{
public:
	virtual void StartupModule() override
	{
		FNeoStackExtensionRegistrar& Registrar = FNeoStackExtensionRegistrar::Get();
		Registrar.RegisterExtension(BuildComposureDescriptor());
		Registrar.RegisterLuaBinding(
			ComposureExtensionId,
			TEXT("Composure"),
			TArray<FLuaFunctionDoc>(NSAIComposureExtension::GetComposureLuaDocs()),
			FLuaBindingFunc::CreateStatic(&NSAIComposureExtension::BindComposureLua));
	}

	virtual void ShutdownModule() override
	{
		FNeoStackExtensionRegistrar::Get().UnregisterAllForExtension(ComposureExtensionId);
	}
};

IMPLEMENT_MODULE(FNSAI_ComposureModule, NSAI_Composure_Integration)

#else
#include "Modules/ModuleManager.h"
class FNSAIComposureIntegrationUnavailableModule : public IModuleInterface {};
IMPLEMENT_MODULE(FNSAIComposureIntegrationUnavailableModule, NSAI_Composure_Integration)
#endif
