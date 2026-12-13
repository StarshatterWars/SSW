#ifndef WITH_NSAI_SMARTOBJECTS_INTEGRATION
#define WITH_NSAI_SMARTOBJECTS_INTEGRATION 0
#endif
#if WITH_NSAI_SMARTOBJECTS_INTEGRATION
#include "Modules/ModuleManager.h"
#include "NeoStackAIModule.h"
#include "Extensions/NeoStackExtensionRegistrar.h"
#include "SmartObjectsExtensionBinding.h"

namespace
{
	const TCHAR* SmartObjectsExtensionId = TEXT("neostack.smartobjects");

	FNeoStackExtensionDescriptor BuildSmartObjectsDescriptor()
	{
		FNeoStackExtensionDescriptor Descriptor;
		Descriptor.ExtensionId = SmartObjectsExtensionId;
		Descriptor.DisplayName = TEXT("Smart Objects");
		Descriptor.ModuleName = TEXT("NSAI_SmartObjects_Integration");
		Descriptor.Vendor = TEXT("Betide Studio");
		Descriptor.Version = TEXT("0.1.0");
		Descriptor.Category = TEXT("integration");
		Descriptor.Description = TEXT("Author Smart Objects — interactable world objects with behavior slots that AI characters can use.");
		Descriptor.bIsBuiltIn = false;
		Descriptor.Tags = { TEXT("lua"), TEXT("smartobjects"), TEXT("ai") };
		Descriptor.State = ENeoStackExtensionState::Active;
		return Descriptor;
	}
}

class FNSAI_SmartObjectsModule : public IModuleInterface
{
public:
	virtual void StartupModule() override
	{
		FNeoStackExtensionRegistrar& Registrar = FNeoStackExtensionRegistrar::Get();
		Registrar.RegisterExtension(BuildSmartObjectsDescriptor());
		Registrar.RegisterAssetCapability(
			SmartObjectsExtensionId,
			TEXT("SmartObjectDefinition"),
			TEXT("_enrich_smart_object"),
			[](UObject* Asset) -> bool
			{
				return Asset && Asset->GetClass()->GetName() == TEXT("SmartObjectDefinition");
			});
		Registrar.RegisterLuaBinding(
			SmartObjectsExtensionId,
			TEXT("SmartObject"),
			TArray<FLuaFunctionDoc>(NSAISmartObjectsExtension::GetSmartObjectsLuaDocs()),
			FLuaBindingFunc::CreateStatic(&NSAISmartObjectsExtension::BindSmartObjectsLua));
	}

	virtual void ShutdownModule() override
	{
		FNeoStackExtensionRegistrar::Get().UnregisterAllForExtension(SmartObjectsExtensionId);
	}
};

IMPLEMENT_MODULE(FNSAI_SmartObjectsModule, NSAI_SmartObjects_Integration)

#else
#include "Modules/ModuleManager.h"
class FNSAISmartObjectsIntegrationUnavailableModule : public IModuleInterface {};
IMPLEMENT_MODULE(FNSAISmartObjectsIntegrationUnavailableModule, NSAI_SmartObjects_Integration)
#endif
