#ifndef WITH_NSAI_VIDEOENCODING_INTEGRATION
#define WITH_NSAI_VIDEOENCODING_INTEGRATION 0
#endif
#if WITH_NSAI_VIDEOENCODING_INTEGRATION
#include "AVCodecsVideoBackend.h"
#include "Extensions/NeoStackExtensionRegistrar.h"
#include "Modules/ModuleManager.h"
#include "NeoStackAIModule.h"
#include "Playtest/Recording/PlaytestVideoBackend.h"

namespace
{
	const TCHAR* VideoEncodingExtensionId = TEXT("neostack.video_encoding");
	const TCHAR* VideoEncodingBackendName = TEXT("avcodecs");

	FNeoStackExtensionDescriptor BuildVideoEncodingDescriptor()
	{
		FNeoStackExtensionDescriptor Descriptor;
		Descriptor.ExtensionId = VideoEncodingExtensionId;
		Descriptor.DisplayName = TEXT("Video Encoding");
		Descriptor.ModuleName = TEXT("NSAI_VideoEncoding_Integration");
		Descriptor.Vendor = TEXT("Betide Studio");
		Descriptor.Version = TEXT("0.1.0");
		Descriptor.Category = TEXT("integration");
		Descriptor.Description = TEXT("Hardware H.264/H.265 video for playtest recordings through the engine AVCodecs encoders.");
		Descriptor.bIsBuiltIn = false;
		Descriptor.Tags = { TEXT("playtest"), TEXT("video"), TEXT("recording") };
		Descriptor.State = ENeoStackExtensionState::Active;
		return Descriptor;
	}
}

class FNSAI_VideoEncodingModule : public IModuleInterface
{
public:
	virtual void StartupModule() override
	{
		FNeoStackExtensionRegistrar::Get().RegisterExtension(BuildVideoEncodingDescriptor());
		NeoPlaytestVideo::RegisterBackend(VideoEncodingBackendName,
			[]() -> TUniquePtr<IPlaytestVideoBackend> { return MakeUnique<FAVCodecsVideoBackend>(); }, 100);
	}

	virtual void ShutdownModule() override
	{
		NeoPlaytestVideo::UnregisterBackend(VideoEncodingBackendName);
		FNeoStackExtensionRegistrar::Get().UnregisterAllForExtension(VideoEncodingExtensionId);
	}
};
IMPLEMENT_MODULE(FNSAI_VideoEncodingModule, NSAI_VideoEncoding_Integration)

#else
#include "Modules/ModuleManager.h"
class FNSAIVideoEncodingIntegrationUnavailableModule : public IModuleInterface {};
IMPLEMENT_MODULE(FNSAIVideoEncodingIntegrationUnavailableModule, NSAI_VideoEncoding_Integration)
#endif
