// Copyright 2026 Betide Studio. All Rights Reserved.

#ifndef WITH_NSAI_PIXELSTREAMING2_INTEGRATION
#define WITH_NSAI_PIXELSTREAMING2_INTEGRATION 0
#endif
#if WITH_NSAI_PIXELSTREAMING2_INTEGRATION
#include "Modules/ModuleManager.h"
#include "NeoStackAIModule.h"
#include "Extensions/NeoStackExtensionRegistrar.h"
#include "Tools/NeoStreamingTools.h"

namespace
{
	const TCHAR* PixelStreaming2ExtensionId = TEXT("neostack.pixel_streaming2");

	FNeoStackExtensionDescriptor BuildPixelStreaming2Descriptor()
	{
		FNeoStackExtensionDescriptor Descriptor;
		Descriptor.ExtensionId = PixelStreaming2ExtensionId;
		Descriptor.DisplayName = TEXT("Pixel Streaming 2");
		Descriptor.ModuleName = TEXT("NSAI_PixelStreaming2_Integration");
		Descriptor.Vendor = TEXT("Betide Studio");
		Descriptor.Version = TEXT("0.1.0");
		Descriptor.Category = TEXT("integration");
		Descriptor.Description = TEXT("Multi-stream remote playtests: one Pixel Streaming streamer per PIE client window, driven by the NeoStack desktop.");
		Descriptor.bIsBuiltIn = false;
		Descriptor.Tags = { TEXT("playtest"), TEXT("streaming"), TEXT("pixelstreaming") };
		Descriptor.State = ENeoStackExtensionState::Active;
		return Descriptor;
	}
}

class FNSAI_PixelStreaming2Module : public IModuleInterface
{
public:
	virtual void StartupModule() override
	{
		FNeoStackExtensionRegistrar& Registrar = FNeoStackExtensionRegistrar::Get();
		Registrar.RegisterExtension(BuildPixelStreaming2Descriptor());
		Registrar.RegisterTool(PixelStreaming2ExtensionId, MakeShared<FNeoStreamingStartMultiTool>());
		Registrar.RegisterTool(PixelStreaming2ExtensionId, MakeShared<FNeoStreamingStopTool>());
		Registrar.RegisterTool(PixelStreaming2ExtensionId, MakeShared<FNeoStreamingStatusTool>());
	}

	virtual void ShutdownModule() override
	{
		FNeoStackExtensionRegistrar::Get().UnregisterAllForExtension(PixelStreaming2ExtensionId);
	}
};
IMPLEMENT_MODULE(FNSAI_PixelStreaming2Module, NSAI_PixelStreaming2_Integration)

#else
#include "Modules/ModuleManager.h"
class FNSAIPixelStreaming2IntegrationUnavailableModule : public IModuleInterface {};
IMPLEMENT_MODULE(FNSAIPixelStreaming2IntegrationUnavailableModule, NSAI_PixelStreaming2_Integration)
#endif
