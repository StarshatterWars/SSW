#ifndef WITH_NSAI_MEDIACAPTURE_INTEGRATION
#define WITH_NSAI_MEDIACAPTURE_INTEGRATION 0
#endif
#if WITH_NSAI_MEDIACAPTURE_INTEGRATION
#include "Modules/ModuleManager.h"
#include "NeoStackAIModule.h"
#include "Extensions/NeoStackExtensionRegistrar.h"
#include "MediaCaptureExtensionBinding.h"
#include "MediaCaptureJobs.h"

namespace
{
	const TCHAR* MediaCaptureExtensionId = TEXT("neostack.media_capture");

	FNeoStackExtensionDescriptor BuildMediaCaptureDescriptor()
	{
		FNeoStackExtensionDescriptor Descriptor;
		Descriptor.ExtensionId = MediaCaptureExtensionId;
		Descriptor.DisplayName = TEXT("Media Capture");
		Descriptor.ModuleName = TEXT("NSAI_MediaCapture_Integration");
		Descriptor.Vendor = TEXT("Betide Studio");
		Descriptor.Version = TEXT("0.1.0");
		Descriptor.Category = TEXT("integration");
		Descriptor.Description = TEXT("Capture render targets, the active scene viewport or media textures to image files and other Media IO outputs through UMediaCapture, with job-style start/status/stop.");
		Descriptor.bIsBuiltIn = false;
		Descriptor.Tags = { TEXT("lua"), TEXT("media"), TEXT("capture"), TEXT("vfx") };
		Descriptor.State = ENeoStackExtensionState::Active;
		return Descriptor;
	}
}

class FNSAI_MediaCaptureModule : public IModuleInterface
{
public:
	virtual void StartupModule() override
	{
		FNeoStackExtensionRegistrar& Registrar = FNeoStackExtensionRegistrar::Get();
		Registrar.RegisterExtension(BuildMediaCaptureDescriptor());
		Registrar.RegisterLuaBinding(
			MediaCaptureExtensionId,
			TEXT("MediaCapture"),
			TArray<FLuaFunctionDoc>(NSAIMediaCaptureExtension::GetMediaCaptureLuaDocs()),
			FLuaBindingFunc::CreateStatic(&NSAIMediaCaptureExtension::BindMediaCaptureLua));
	}

	virtual void ShutdownModule() override
	{
		// Stop every running capture and drop the strong references before the module unloads.
		NSAIMediaCaptureJobs::Shutdown();
		FNeoStackExtensionRegistrar::Get().UnregisterAllForExtension(MediaCaptureExtensionId);
	}
};

IMPLEMENT_MODULE(FNSAI_MediaCaptureModule, NSAI_MediaCapture_Integration)

#else
#include "Modules/ModuleManager.h"
class FNSAIMediaCaptureIntegrationUnavailableModule : public IModuleInterface {};
IMPLEMENT_MODULE(FNSAIMediaCaptureIntegrationUnavailableModule, NSAI_MediaCapture_Integration)
#endif
