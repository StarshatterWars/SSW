#ifndef WITH_NSAI_AUDIOWIDGETS_INTEGRATION
#define WITH_NSAI_AUDIOWIDGETS_INTEGRATION 0
#endif
#if WITH_NSAI_AUDIOWIDGETS_INTEGRATION
#include "Modules/ModuleManager.h"
#include "NeoStackAIModule.h"
#include "Extensions/NeoStackExtensionRegistrar.h"

namespace
{
	const TCHAR* AudioWidgetsExtensionId = TEXT("neostack.audio-widgets");

	FNeoStackExtensionDescriptor BuildAudioWidgetsDescriptor()
	{
		FNeoStackExtensionDescriptor Descriptor;
		Descriptor.ExtensionId = AudioWidgetsExtensionId;
		Descriptor.DisplayName = TEXT("Audio Widgets");
		Descriptor.ModuleName = TEXT("NSAI_AudioWidgets_Integration");
		Descriptor.Vendor = TEXT("Betide Studio");
		Descriptor.Version = TEXT("0.1.0");
		Descriptor.Category = TEXT("audio");
		Descriptor.Description = TEXT("Author UE AudioWidgets UMG controls through generic WidgetBlueprint tooling.");
		Descriptor.bIsBuiltIn = false;
		Descriptor.Tags = { TEXT("lua"), TEXT("audio"), TEXT("umg"), TEXT("widgets") };
		Descriptor.State = ENeoStackExtensionState::Active;
		return Descriptor;
	}
}

class FNSAI_AudioWidgetsModule : public IModuleInterface
{
public:
	virtual void StartupModule() override
	{
		FNeoStackExtensionRegistrar::Get().RegisterExtension(BuildAudioWidgetsDescriptor());
	}

	virtual void ShutdownModule() override
	{
		FNeoStackExtensionRegistrar::Get().UnregisterAllForExtension(AudioWidgetsExtensionId);
	}
};

IMPLEMENT_MODULE(FNSAI_AudioWidgetsModule, NSAI_AudioWidgets_Integration)

#else
#include "Modules/ModuleManager.h"
class FNSAIAudioWidgetsIntegrationUnavailableModule : public IModuleInterface {};
IMPLEMENT_MODULE(FNSAIAudioWidgetsIntegrationUnavailableModule, NSAI_AudioWidgets_Integration)
#endif
