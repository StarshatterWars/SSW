#ifndef WITH_NSAI_INTERCHANGE_INTEGRATION
#define WITH_NSAI_INTERCHANGE_INTEGRATION 0
#endif
#if WITH_NSAI_INTERCHANGE_INTEGRATION
#include "Modules/ModuleManager.h"
#include "NeoStackAIModule.h"
#include "Extensions/NeoStackExtensionRegistrar.h"
#include "InterchangeExtensionBinding.h"

namespace
{
	const TCHAR* InterchangeExtensionId = TEXT("neostack.interchange");

	FNeoStackExtensionDescriptor BuildInterchangeDescriptor()
	{
		FNeoStackExtensionDescriptor Descriptor;
		Descriptor.ExtensionId = InterchangeExtensionId;
		Descriptor.DisplayName = TEXT("Interchange");
		Descriptor.ModuleName = TEXT("NSAI_Interchange_Integration");
		Descriptor.Vendor = TEXT("Betide Studio");
		Descriptor.Version = TEXT("0.2.0");
		Descriptor.Category = TEXT("integration");
		Descriptor.Description = TEXT("Import FBX, glTF, OBJ and USD assets through the Interchange pipeline with validated collision and LOD options, an explicit importer switch, and a translate-only plan verb that previews LOD and collision counts before importing.");
		Descriptor.bIsBuiltIn = false;
		Descriptor.Tags = { TEXT("lua"), TEXT("interchange"), TEXT("import") };
		Descriptor.State = ENeoStackExtensionState::Active;
		return Descriptor;
	}
}

class FNSAI_InterchangeModule : public IModuleInterface
{
public:
	virtual void StartupModule() override
	{
		FNeoStackExtensionRegistrar& Registrar = FNeoStackExtensionRegistrar::Get();
		Registrar.RegisterExtension(BuildInterchangeDescriptor());
		Registrar.RegisterLuaBinding(
			InterchangeExtensionId,
			TEXT("AssetImport"),
			TArray<FLuaFunctionDoc>(NSAIInterchangeExtension::GetInterchangeLuaDocs()),
			FLuaBindingFunc::CreateStatic(&NSAIInterchangeExtension::BindInterchangeLua));
	}

	virtual void ShutdownModule() override
	{
		FNeoStackExtensionRegistrar::Get().UnregisterAllForExtension(InterchangeExtensionId);
	}
};

IMPLEMENT_MODULE(FNSAI_InterchangeModule, NSAI_Interchange_Integration)

#else
#include "Modules/ModuleManager.h"
class FNSAIInterchangeIntegrationUnavailableModule : public IModuleInterface {};
IMPLEMENT_MODULE(FNSAIInterchangeIntegrationUnavailableModule, NSAI_Interchange_Integration)
#endif
