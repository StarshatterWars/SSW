#ifndef WITH_NSAI_AUDIOCAPTURE_INTEGRATION
#define WITH_NSAI_AUDIOCAPTURE_INTEGRATION 0
#endif
#if WITH_NSAI_AUDIOCAPTURE_INTEGRATION
#include "Modules/ModuleManager.h"
#include "Extensions/NeoStackExtensionRegistrar.h"

namespace
{
	const TCHAR* AudioCaptureExtensionId = TEXT("neostack.audio-capture");

	FNeoStackExtensionDescriptor BuildAudioCaptureDescriptor()
	{
		FNeoStackExtensionDescriptor Descriptor;
		Descriptor.ExtensionId = AudioCaptureExtensionId;
		Descriptor.DisplayName = TEXT("Audio Capture");
		Descriptor.ModuleName = TEXT("NSAI_AudioCapture_Integration");
		Descriptor.Vendor = TEXT("Betide Studio");
		Descriptor.Version = TEXT("0.1.0");
		Descriptor.Category = TEXT("audio");
		Descriptor.Description = TEXT("Author UE Audio Capture components.");
		Descriptor.bIsBuiltIn = false;
		Descriptor.Tags = { TEXT("lua"), TEXT("audio"), TEXT("capture"), TEXT("microphone") };
		Descriptor.State = ENeoStackExtensionState::Active;
		return Descriptor;
	}
}

class FNSAI_AudioCaptureModule : public IModuleInterface
{
public:
	virtual void StartupModule() override
	{
		FNeoStackExtensionRegistrar::Get().RegisterExtension(BuildAudioCaptureDescriptor());
	}

	virtual void ShutdownModule() override
	{
		FNeoStackExtensionRegistrar::Get().UnregisterAllForExtension(AudioCaptureExtensionId);
	}
};

IMPLEMENT_MODULE(FNSAI_AudioCaptureModule, NSAI_AudioCapture_Integration)

#else
#include "Modules/ModuleManager.h"
class FNSAIAudioCaptureIntegrationUnavailableModule : public IModuleInterface {};
IMPLEMENT_MODULE(FNSAIAudioCaptureIntegrationUnavailableModule, NSAI_AudioCapture_Integration)
#endif
