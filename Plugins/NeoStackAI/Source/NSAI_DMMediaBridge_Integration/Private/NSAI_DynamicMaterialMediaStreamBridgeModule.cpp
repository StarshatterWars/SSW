#ifndef WITH_NSAI_DMMEDIABRIDGE_INTEGRATION
#define WITH_NSAI_DMMEDIABRIDGE_INTEGRATION 0
#endif
#if WITH_NSAI_DMMEDIABRIDGE_INTEGRATION
#include "Modules/ModuleManager.h"
#include "Containers/Ticker.h"
#include "Extensions/NeoStackExtensionRegistrar.h"
#include "Material/DynamicMaterialInstance.h"

namespace
{
	const TCHAR* DynamicMaterialMediaStreamBridgeExtensionId = TEXT("neostack.dynamic_material_media_stream_bridge");

	FNeoStackExtensionDescriptor BuildDynamicMaterialMediaStreamBridgeDescriptor()
	{
		FNeoStackExtensionDescriptor Descriptor;
		Descriptor.ExtensionId = DynamicMaterialMediaStreamBridgeExtensionId;
		Descriptor.DisplayName = TEXT("Dynamic Material Media Stream Bridge");
		Descriptor.ModuleName = TEXT("NSAI_DMMediaBridge_Integration");
		Descriptor.Vendor = TEXT("Betide Studio");
		Descriptor.Version = TEXT("0.1.0");
		Descriptor.Category = TEXT("vfx");
		Descriptor.Description = TEXT("Author Material Designer media stream layers from Lua.");
		Descriptor.bIsBuiltIn = false;
		Descriptor.Tags = { TEXT("lua"), TEXT("vfx"), TEXT("material-designer"), TEXT("media-stream"), TEXT("experimental") };
		Descriptor.State = ENeoStackExtensionState::Active;
		return Descriptor;
	}
}

class FNSAIDynamicMaterialMediaStreamBridgeModule : public IModuleInterface
{
public:
	virtual void StartupModule() override
	{
		FNeoStackExtensionRegistrar::Get().RegisterExtension(BuildDynamicMaterialMediaStreamBridgeDescriptor());
		DeferredRegisterHandle = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateRaw(
			this, &FNSAIDynamicMaterialMediaStreamBridgeModule::RegisterDeferredCapability));
	}

	bool RegisterDeferredCapability(float)
	{
		FNeoStackExtensionRegistrar::Get().RegisterAssetCapability(
			DynamicMaterialMediaStreamBridgeExtensionId,
			TEXT("DynamicMaterialMediaStreamBridge"),
			TEXT("_enrich_dynamic_material_media_stream_bridge"),
			[](UObject* Asset)
			{
				return Asset && Asset->IsA<UDynamicMaterialInstance>();
			});
		DeferredRegisterHandle.Reset();
		return false;
	}

	virtual void ShutdownModule() override
	{
		if (DeferredRegisterHandle.IsValid())
		{
			FTSTicker::GetCoreTicker().RemoveTicker(DeferredRegisterHandle);
			DeferredRegisterHandle.Reset();
		}
		FNeoStackExtensionRegistrar::Get().UnregisterAllForExtension(DynamicMaterialMediaStreamBridgeExtensionId);
	}

private:
	FTSTicker::FDelegateHandle DeferredRegisterHandle;
};

IMPLEMENT_MODULE(FNSAIDynamicMaterialMediaStreamBridgeModule, NSAI_DMMediaBridge_Integration)

#else
#include "Modules/ModuleManager.h"
class FNSAIDMMediaBridgeIntegrationUnavailableModule : public IModuleInterface {};
IMPLEMENT_MODULE(FNSAIDMMediaBridgeIntegrationUnavailableModule, NSAI_DMMediaBridge_Integration)
#endif
