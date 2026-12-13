#ifndef WITH_NSAI_GAMEPLAYBEHAVIORS_INTEGRATION
#define WITH_NSAI_GAMEPLAYBEHAVIORS_INTEGRATION 0
#endif
#if WITH_NSAI_GAMEPLAYBEHAVIORS_INTEGRATION
#include "Extensions/NeoStackExtensionRegistrar.h"
#include "Modules/ModuleManager.h"

namespace
{
	const TCHAR* GameplayBehaviorsExtensionId = TEXT("neostack.gameplay_behaviors");

	FNeoStackExtensionDescriptor BuildGameplayBehaviorsDescriptor()
	{
		FNeoStackExtensionDescriptor Descriptor;
		Descriptor.ExtensionId = GameplayBehaviorsExtensionId;
		Descriptor.DisplayName = TEXT("Gameplay Behaviors");
		Descriptor.ModuleName = TEXT("NSAI_GameplayBehaviors_Integration");
		Descriptor.Vendor = TEXT("Betide Studio");
		Descriptor.Version = TEXT("0.1.0");
		Descriptor.Category = TEXT("ai");
		Descriptor.Description = TEXT("Author Gameplay Behavior config objects and GameplayTag blackboard keys.");
		Descriptor.bIsBuiltIn = false;
		Descriptor.Tags = { TEXT("lua"), TEXT("ai"), TEXT("gameplay-behaviors"), TEXT("blackboard"), TEXT("beta") };
		Descriptor.State = ENeoStackExtensionState::Active;
		return Descriptor;
	}
}

class FNSAI_GameplayBehaviorsModule : public IModuleInterface
{
public:
	virtual void StartupModule() override
	{
		FNeoStackExtensionRegistrar::Get().RegisterExtension(BuildGameplayBehaviorsDescriptor());
	}

	virtual void ShutdownModule() override
	{
		FNeoStackExtensionRegistrar::Get().UnregisterAllForExtension(GameplayBehaviorsExtensionId);
	}
};

IMPLEMENT_MODULE(FNSAI_GameplayBehaviorsModule, NSAI_GameplayBehaviors_Integration)

#else
#include "Modules/ModuleManager.h"
class FNSAIGameplayBehaviorsIntegrationUnavailableModule : public IModuleInterface {};
IMPLEMENT_MODULE(FNSAIGameplayBehaviorsIntegrationUnavailableModule, NSAI_GameplayBehaviors_Integration)
#endif
