#ifndef WITH_NSAI_GAMEPLAYBEHAVIORSMARTOBJECTS_INTEGRATION
#define WITH_NSAI_GAMEPLAYBEHAVIORSMARTOBJECTS_INTEGRATION 0
#endif
#if WITH_NSAI_GAMEPLAYBEHAVIORSMARTOBJECTS_INTEGRATION
#include "Modules/ModuleManager.h"
#include "Extensions/NeoStackExtensionRegistrar.h"

namespace
{
	const TCHAR* GameplayBehaviorSmartObjectsExtensionId = TEXT("neostack.gameplay_behavior_smartobjects");

	FNeoStackExtensionDescriptor BuildGameplayBehaviorSmartObjectsDescriptor()
	{
		FNeoStackExtensionDescriptor Descriptor;
		Descriptor.ExtensionId = GameplayBehaviorSmartObjectsExtensionId;
		Descriptor.DisplayName = TEXT("Gameplay Behavior SmartObjects");
		Descriptor.ModuleName = TEXT("NSAI_GameplayBehaviorSmartObjects_Integration");
		Descriptor.Vendor = TEXT("Betide Studio");
		Descriptor.Version = TEXT("0.1.0");
		Descriptor.Category = TEXT("ai");
		Descriptor.Description = TEXT("Author GameplayBehavior-backed SmartObject behavior definitions.");
		Descriptor.bIsBuiltIn = false;
		Descriptor.Tags = { TEXT("lua"), TEXT("ai"), TEXT("smartobjects"), TEXT("gameplay-behavior"), TEXT("experimental") };
		Descriptor.State = ENeoStackExtensionState::Active;
		return Descriptor;
	}
}

class FNSAI_GameplayBehaviorSmartObjectsModule : public IModuleInterface
{
public:
	virtual void StartupModule() override
	{
		FNeoStackExtensionRegistrar::Get().RegisterExtension(BuildGameplayBehaviorSmartObjectsDescriptor());
	}

	virtual void ShutdownModule() override
	{
		FNeoStackExtensionRegistrar::Get().UnregisterAllForExtension(GameplayBehaviorSmartObjectsExtensionId);
	}
};

IMPLEMENT_MODULE(FNSAI_GameplayBehaviorSmartObjectsModule, NSAI_GameplayBehaviorSmartObjects_Integration)

#else
#include "Modules/ModuleManager.h"
class FNSAIGameplayBehaviorSmartObjectsIntegrationUnavailableModule : public IModuleInterface {};
IMPLEMENT_MODULE(FNSAIGameplayBehaviorSmartObjectsIntegrationUnavailableModule, NSAI_GameplayBehaviorSmartObjects_Integration)
#endif
