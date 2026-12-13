#ifndef WITH_NSAI_GAMEPLAYINTERACTIONS_INTEGRATION
#define WITH_NSAI_GAMEPLAYINTERACTIONS_INTEGRATION 0
#endif
#if WITH_NSAI_GAMEPLAYINTERACTIONS_INTEGRATION
#include "Modules/ModuleManager.h"
#include "Extensions/NeoStackExtensionRegistrar.h"

namespace
{
	const TCHAR* GameplayInteractionsExtensionId = TEXT("neostack.gameplay_interactions");

	FNeoStackExtensionDescriptor BuildGameplayInteractionsDescriptor()
	{
		FNeoStackExtensionDescriptor Descriptor;
		Descriptor.ExtensionId = GameplayInteractionsExtensionId;
		Descriptor.DisplayName = TEXT("Gameplay Interactions");
		Descriptor.ModuleName = TEXT("NSAI_GameplayInteractions_Integration");
		Descriptor.Vendor = TEXT("Betide Studio");
		Descriptor.Version = TEXT("0.1.0");
		Descriptor.Category = TEXT("ai");
		Descriptor.Description = TEXT("Author Gameplay Interactions SmartObject behavior definitions and their StateTree references.");
		Descriptor.bIsBuiltIn = false;
		Descriptor.Tags = { TEXT("lua"), TEXT("ai"), TEXT("smartobjects"), TEXT("statetree"), TEXT("experimental") };
		Descriptor.State = ENeoStackExtensionState::Active;
		return Descriptor;
	}
}

class FNSAI_GameplayInteractionsModule : public IModuleInterface
{
public:
	virtual void StartupModule() override
	{
		FNeoStackExtensionRegistrar::Get().RegisterExtension(BuildGameplayInteractionsDescriptor());
	}

	virtual void ShutdownModule() override
	{
		FNeoStackExtensionRegistrar::Get().UnregisterAllForExtension(GameplayInteractionsExtensionId);
	}
};

IMPLEMENT_MODULE(FNSAI_GameplayInteractionsModule, NSAI_GameplayInteractions_Integration)

#else
#include "Modules/ModuleManager.h"
class FNSAIGameplayInteractionsIntegrationUnavailableModule : public IModuleInterface {};
IMPLEMENT_MODULE(FNSAIGameplayInteractionsIntegrationUnavailableModule, NSAI_GameplayInteractions_Integration)
#endif
